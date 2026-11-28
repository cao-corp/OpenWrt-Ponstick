# SPDX-License-Identifier: GPL-2.0-only
"""xsession.py - TASKS #375: ONE daemon session under qemu for omcid_difffuzz.py / omcid_soak.py, built from the exec-diff
harness's own pieces (tools/omcid_exec_diff/omcid_exec_diff.py, imported READ-ONLY: Root, SyslogSink, tx_lines, wait_for,
the image box / netns / pty recipe of its session(): oxd.box_of, W929). The usock server is a HOST thread (oxd.UsockServer — that session() runs
the same one since 2026-10-14) and ubusd runs for BOTH daemons (OUR omcid is a ubus client since the libuci / libubus step:
interface events and netifd's ifup); unlike that session() no fake netifd is registered, so OUR ifup steps find no
"network" object and stop there (logged; the OMCI replies and driver calls compared here do not depend on them).
  => 2 qemu per session (ubusd + omcid), one session at a time (the brief caps concurrent qemu at 2).
The daemon's pid is the qemu process itself (nice, unshare and sh `exec` chroot, which execs the daemon through the box's binfmt
entry: no fork, no PID namespace),
so /proc/<pid>/status (VmRSS, VmHWM) and /proc/<pid>/fd are sampled (`sample=True`) - qemu's own memory and fds included.
"""
import os, pty, signal, socket, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "omcid_exec_diff"))
import omcid_exec_diff as oxd   # noqa: E402  (read-only reuse)


UsockServer = oxd.UsockServer   # the usock protocol on a host thread: moved into the exec-diff harness (2026-10-14)
NICE = ["nice", "-n", "15"]     # every box process of a session runs niced (the host program the image box starts under)


def guest_rss(pid):
    """the RSS (kB) of the GUEST's memory alone: qemu-user maps the 32-bit guest at guest_base (the daemon's ELF is loaded at
    guest 0x00400000, DATA readelf -l of both daemons), so every mapping inside [guest_base, guest_base + 4 GiB) is guest
    memory (text, data, bss, brk heap, mmap, stack) and the rest is qemu's own (its TB cache, its heap). None if unknown."""
    try:
        lines = open("/proc/%d/smaps" % pid).read().splitlines()
    except OSError:
        return None
    base, maps, cur = None, [], None
    for l in lines:
        f = l.split()
        if f and "-" in f[0] and len(f) >= 5 and all(c in "0123456789abcdef-" for c in f[0]):
            lo, hi = (int(x, 16) for x in f[0].split("-"))
            cur = [lo, hi, 0]
            maps.append(cur)
            if len(f) >= 6 and (f[5].endswith("/usr/sbin/omcid") or f[5].endswith("/opt/lantiq/bin/omcid")) and \
                    (base is None or lo - 0x400000 < base):
                base = lo - 0x400000
        elif f and f[0] == "Rss:" and cur is not None:
            cur[2] = int(f[1])
    if base is None:
        return None
    return sum(r for lo, hi, r in maps if base <= lo < base + (1 << 32))


def proc_sample(pid):
    """(VmRSS kB, VmHWM kB, open fds, guest RSS kB) of a process, or None"""
    try:
        st = open("/proc/%d/status" % pid).read()
        rss = int(next(l.split()[1] for l in st.splitlines() if l.startswith("VmRSS:")))
        hwm = int(next(l.split()[1] for l in st.splitlines() if l.startswith("VmHWM:")))
        fds = len(os.listdir("/proc/%d/fd" % pid))
        return rss, hwm, fds, guest_rss(pid)
    except (OSError, StopIteration, ValueError):
        return None


def session(a, build, work, frames, tag, ours=None, sample=False, on_frame=None):
    """as oxd.session (same Root, feed, lock-step release, frame-quiet attribution, records), with the usock server on a
    host thread and ubusd for both daemons. on_frame(k, res, pid) is called after each frame (the soak samples there)."""
    root = oxd.Root(a, build, os.path.join(work, tag), a.mib, None, ours=ours)
    root.feed(frames)
    opts = ["-d", str(a.debug_level), "-p", "/etc/mibs/" + a.mib, "-o", "160", "-i", "0"] + \
           (["-g1"] if a.lct else []) + ["-l", "/tmp/log/omcid_debug"]
    argv = (["/" + oxd.OURS_PATH] if ours else ["/" + oxd.OMCID]) + opts
    env = {"PATH": "/bin:/usr/bin:/opt/lantiq/bin", "QEMU_CPU": oxd.QCPU}
    so, se = open(os.path.join(work, tag + ".stdout"), "wb"), open(os.path.join(work, tag + ".stderr"), "wb")
    sink = oxd.SyslogSink(root.p("dev/log"), os.path.join(work, tag + ".syslog"))
    usock = UsockServer(root.p("tmp/omci_usock"), os.path.join(work, tag + ".usock.cmds"))
    helpers = []
    if True:   # both daemons: OUR omcid is a ubus client too since 2026-10-14 (its interface events and netifd's ifup)
        # (image_box.start_ubusd: returned once it answers — W1286)
        try:
            helpers.append(oxd.image_box.start_ubusd(oxd.box_of(root.R), sock="var/run/ubus.sock", timeout=30, wrap=NICE,
                                                     log=os.path.join(work, tag + ".ubusd.out"),
                                                     env={"PATH": "/bin:/sbin:/usr/bin", "QEMU_CPU": oxd.QCPU}))
        except oxd.image_box.BoxBroken as e:
            sink.close()
            usock.close()
            raise RuntimeError("stock2 ubusd did not start: %s" % e)
    mfd, sfd = pty.openpty()
    links = [("exc", "02:00:00:00:00:01"), ("host", "ac:9a:96:00:02:00"), ("lct0", "ac:9a:96:00:04:00")]
    setup = "; ".join("%s link add %s address %s type dummy && %s link set %s up" % (oxd.IP, n, m, oxd.IP, n) for n, m in links)
    # nice: the brief's load cap (other agents share the machine); exec keeps the pid = the daemon's qemu process
    pr = oxd.box_of(root.R, netns=True).popen(argv, wrap=NICE, pre="%s; %s link set lo up" % (setup, oxd.IP),
                                              stdin=subprocess.DEVNULL, stdout=sfd, stderr=se, env=env)
    os.close(sfd)

    def pump():
        while True:
            try:
                b = os.read(mfd, 65536)
            except OSError:
                break
            if not b:
                break
            so.write(b)
            so.flush()
    th = threading.Thread(target=pump, daemon=True)
    th.start()
    res = {"tag": tag, "side": "ours" if ours else "stock2", "argv": argv, "frames": [], "loop": False, "exit": None,
           "stopped": None, "pid": pr.pid, "samples": [],
           "logs": [os.path.join(work, tag + ".stdout"), root.p("tmp/log/omcid_debug")]}
    try:
        oxd.wait_for(lambda: b"SELECT-WAIT" in root.read("out/ioctl.log") or pr.poll() is not None, a.start_timeout)
        if b"SELECT-WAIT" not in root.read("out/ioctl.log"):
            time.sleep(0.5)
            return root, res
        last, t_last = -1, time.time()
        while time.time() - t_last < a.quiet and pr.poll() is None:
            n = len(root.read("out/ioctl.log"))
            if n != last:
                last, t_last = n, time.time()
            time.sleep(0.2)
        logs = root.read("tmp/log/omcid_debug") + open(os.path.join(work, tag + ".stdout"), "rb").read()
        res["init_failed"] = b"initialize failed" in logs or b"Segmentation fault" in logs
        res["loop"] = pr.poll() is None and not res["init_failed"]
        if not res["loop"]:
            return root, res
        if sample:
            res["samples"].append({"k": -1, "t": time.time(), "proc": proc_sample(pr.pid)})
        silent = 0
        for k, fr in enumerate(frames):
            n_tx = len(oxd.tx_lines(root))
            root.release(k + 1)
            popped = oxd.wait_for(lambda: ("EVENT pop=%d " % k).encode() in root.read("out/ioctl.log"), a.frame_timeout)
            want = fr.get("expect_reply", True)
            reply = None
            if popped:
                def got():
                    for m in oxd.tx_lines(root)[n_tx:]:
                        if len(m) >= 8 and struct.unpack(">H", m[:2])[0] == fr["tci"] and m[2] & 0x20:
                            return m
                    return None
                reply = oxd.wait_for(got, a.frame_timeout if want else a.noreply_wait)
                if a.frame_quiet > 0:
                    lp = root.p("out/ioctl.log")
                    last, t_last, t0 = -1, time.time(), time.time()
                    while time.time() - t_last < a.frame_quiet and time.time() - t0 < 3.0:
                        n = os.path.getsize(lp) if os.path.exists(lp) else 0
                        if n != last:
                            last, t_last = n, time.time()
                        time.sleep(0.02)
            extra = [m.hex() for m in oxd.tx_lines(root)[n_tx:] if m != reply]
            res["frames"].append({"k": k, "tci": fr["tci"], "label": fr.get("label", ""), "frame": fr["frame"].hex(),
                                  "popped": bool(popped), "reply": reply.hex() if reply else None, "other_tx": extra})
            if on_frame:
                on_frame(k, res, pr.pid)
            if pr.poll() is not None:
                res["stopped"] = "the daemon exited after frame %d (status %s)" % (k, pr.returncode)
                break
            if not popped:
                res["stopped"] = "frame %d was never read from the event FIFO" % k
                break
            silent = silent + 1 if (want and not reply) else 0
            if a.max_silent and silent >= a.max_silent:
                res["stopped"] = "%d consecutive requests without a reply, last k%d" % (silent, k)
                break
        time.sleep(a.settle)
        per = root.ioctls_per_frame()
        for f in res["frames"]:
            f["ioctls"] = per.get(f["k"], [])
    finally:
        if pr.poll() is None:
            pr.send_signal(signal.SIGTERM)
            try:
                pr.wait(timeout=10)
            except subprocess.TimeoutExpired:
                os.killpg(pr.pid, signal.SIGKILL)
                pr.wait()
        res["exit"] = pr.returncode
        for hp in helpers:
            if hp.poll() is None:
                hp.send_signal(signal.SIGTERM)
                try:
                    hp.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(hp.pid, signal.SIGKILL)
                    hp.wait()
        th.join(timeout=2)
        try:
            os.close(mfd)
        except OSError:
            pass
        so.close()
        se.close()
        sink.close()
        usock.close()
        res["usock_cmds"] = usock.n
    return root, res


def harness_args(**kw):
    """the attribute set oxd's helpers and this session() read, with the harness's defaults"""
    import argparse
    d = dict(debug_level=3, mib=oxd.DEFAULT_MIB, lct=True, ours_argv="stock2", strace=False, start_timeout=90.0, quiet=4.0,
             frame_timeout=8.0, noreply_wait=1.5, frame_quiet=0.3, max_silent=0, settle=1.0, stock2=None, ours_mutant="")
    d.update(kw)
    return argparse.Namespace(**d)
