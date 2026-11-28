#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cli_xdiff.py - omcid's EXTERNAL interfaces, stock2's omcid vs OURS, in the omcid_exec_diff chroot (TASKS #375).

The OMCI side is compared by tools/omcid_exec_diff/ (phase 2). This tool drives what the REST of the system uses: the
command line (stock2: the lib_cli pipe /tmp/pipe/omci_0_{cmd,ack}; OURS since W914, TASKS #658 D3 — omcid has ONE transport
— the ubus method `cli`, the same requests and reply text: omci_pipe, omci_simulate, the monitor), the ubus
"network.interface" events, ME 134 / 347's UCI writes and netifd calls, and the SIGTERM shutdown. It imports the harness as a
module: the same chroot, fake driver, ubusd, host usock server and fake netifd, one daemon per session, NO OMCI feed
(frames = []), and while the daemon idles in its loop it runs a SCRIPT and records, per step, the reply bytes, the OMCI
frames the daemon sent upstream (out/omci_tx.log) and the driver calls it made (out/ioctl.log). OUR side runs on the IMAGE's
ubusd and `ubus` CLI (R6, as api_xdiff.py: build_dir/.../root-lantiq), stock2's on its own.

    cli_xdiff.py --script S [--ours build/mips/omcid_xdiff] [--golden-out G | --golden G] [--mib T] [--no-lct]
                 [--work DIR] [--json OUT] [--ioctl] [--teardown]
    cli_xdiff.py --selftest          the expected-difference classifiers (below) on known answers

  stock2 only (no --ours)         run stock2's omcid; print each reply; --golden-out G writes them as the golden file
  --ours ELF                      run stock2 AND ours on the same script; compare every step byte for byte
  --ours ELF --golden G           run ONLY ours and compare with a golden file (no stock2 run)
  --ioctl                         also compare each step's normalised driver-call list (default: counts only)
  --teardown                      also compare the driver calls each daemon made after SIGTERM (its shutdown)
  --show-state                    print OUR side's UCI delta and netifd calls after every step
  --recording R [--snapshot M]    FIRST feed a recorded OLT session (omcid_exec_diff's phase-3 encoder: R = a tester's
                                  run-omci_trace.scrubbed.txt, M its MIB snapshot, default run-mib.scrubbed.txt beside it),
                                  THEN run the script: what a vlan_injector sequence does to a daemon that has the tester's
                                  provisioning (#604, 2026-10-15). The feed's own replies / ioctls are not compared here
                                  (that is omcid_exec_diff's job); the script's steps are, as without a feed.
  --ext-vlan-state                the fake driver keeps the ext-VLAN entries (FIO_GPE_EXT_VLAN_SET/GET round trip, opt-in):
                                  without it a session's SECOND ME 171 fails on the model, not on the daemon (#604)

UCI AND NETIFD (the libuci / libubus step, 2026-10-14; live runs, never a golden file): after the start-up (a pseudo-step
"@startup": ME 134 / 347's init) and after every step, both sides' /tmp/.uci/network (the libuci delta, never committed)
and the netifd calls the step caused are compared. OURS reaches netifd over libubus — the harness's fake netifd on the
chroot's ubusd records each call (omcid_exec_diff.FakeNetifd); STOCK2 sends `ifup <if> > /dev/null [&]` to its usock shell,
which is expanded by /sbin/ifup's own definition (omcid_exec_diff.ifup_calls: network reload; the interface's object looked
up; network.interface down + up {interface}). OUR requests are asynchronous: each step waits until the fake netifd is quiet.
Since TASKS #675 ours writes NO UCI: it asks netifd for the dynamic interface omci_host (add_dynamic / remove). The `uci` and
`netifd` axes are then EXPECTED (named, not failed) exactly when ours' delta is empty and its omci_host means what stock2's
network.host delta means (iphost_state: proto, address options; None = no OLT addressing) — OMCID-FIX(ip host via netifd).
AT THE EXIT (W1035): every `--ours` run folds ALL of ours' netifd calls, the SIGTERM's included, and fails when a dynamic
interface is still added (dyn_left; `netifd at exit:` — stock2 has no such interface to compare: the rule is ours). Script
src/omcid/test/fixtures/cli/script_iphost_exit.txt leaves ME 134's static address in force at the SIGTERM.

SCRIPT (one step per line; '#' comments):
  <request>                       one request: the bytes "<request>\\n" (stock2: one FIFO transaction; ours: `cli {line}`,
                                  every page of its reply joined)
  @raw <python bytes literal>     one request with exactly these bytes (several lines, odd whitespace, no newline)
  @ubus <event-id> <json object>  publish a ubus event through the chroot's ubusd (as netifd's `ubus send` does)
  @netns <command ...>            run a host command inside the daemon's network namespace (nsenter): ip addr add ...
  @run <host MIPS ELF> [args ...] run one of OUR client programs INSIDE the daemon's chroot (copied to /xbin, run through
                                  the image box on qemu's 34Kf, omcid_exec_diff.run_in) against the REAL daemon. W914: a
                                  program stock2 SHIPS (omci_pipe, omci_simulate) runs as stock2's own ELF on stock2's side
                                  (ours speaks `cli`, stock2's omcid only its FIFO): the comparison is then the client AND the
                                  daemon, the vendor's command line against ours. Its reply = "#rc N\n" + stdout (+
                                  "#stderr\n" + stderr); the OMCI frames / driver calls the daemon made meanwhile are recorded
                                  as for any step. Not written to a golden file (the unit test replays pipe requests only).
  @put <chroot path> <python bytes literal>   write a file into the chroot (an input for a @run: a replay log ...)
  @sleep <seconds>
  @label <text>                   names the next step in the output

GOLDEN FILE: per step `### <len> <request hex> <request as python repr>` then exactly len reply bytes then "\\n"; a step
without a reply (timeout) is `### -1 …`; the TX frames it caused as `#tx <hex>` lines after it. Read with read_golden()
(and test/omcid_test_cli.c's reader).

EXIT: 0 every compared step equal; 1 a difference; 2 BROKEN PROBE (a daemon never reached its loop, its command line (the
FIFO, or the `cli` method) never answered, nothing compared).
"""
import argparse, ast, errno, json, os, re, select, shlex, shutil, signal, socket, struct, subprocess, sys, tempfile, time, types

HERE = os.path.dirname(os.path.abspath(__file__))


def _repo_with(rel):
    """the first parent of this file holding rel (a git worktree under .claude/worktrees has no unpacked/ or
    openwrt-build/: those live in the main checkout above it)"""
    d = HERE
    while True:
        if os.path.exists(os.path.join(d, rel)):
            return d
        up = os.path.dirname(d)
        if up == d:
            return os.path.realpath(os.path.join(HERE, '..', '..', '..', '..'))
        d = up


ROOT_REPO = _repo_with('unpacked/stock2/rootfs')
sys.path.insert(0, os.path.join(HERE, '..', '..', '..', 'tools', 'omcid_exec_diff'))
import omcid_exec_diff as ox  # noqa: E402
import ubus_wire as uw  # noqa: E402  (W914: OUR omcid's `cli` method)
# W914: OUR side's ubusd and `ubus` CLI are the image's (R6, as api_xdiff.py): omci_pipe / omci_simulate call /bin/ubus
IMAGE_ROOT = os.path.join(ROOT_REPO, 'openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq')
# W914: the clients stock2 SHIPS — on stock2's side a @run of one of these runs stock2's own ELF
STOCK2_CLIENTS = {'omci_pipe': 'opt/lantiq/bin/omci_pipe', 'omci_simulate': 'opt/lantiq/bin/omci_simulate'}

SENT = 4242.4242                     # the settle value that marks "the daemon idles in its loop: run the script now"


def broken(msg):
    print('cli_xdiff: BROKEN PROBE: ' + msg)
    sys.exit(2)


# ------------------------------------------------------------------------------------------------- the command line
def cli_call(root, req, total_ms=120000):
    """W914: one request through OUR omcid's ubus method `cli` on the chroot's ubusd (src/common/omci_cli.h): the line = the
    request's bytes as the pipe took them, every page of the reply (`more`) joined; "busy" asked again. Returns the reply's
    bytes, or None (no ubusd, no object / method, a refusal, the time ran out)."""
    sock = os.path.join(root, 'var', 'run', 'ubus.sock')
    end = time.monotonic() + total_ms / 1000
    try:
        c = uw.Client(sock, timeout=max(total_ms / 1000, 1))
    except OSError:
        return None
    out, arg = b'', {'line': bytes(req)}
    try:
        while True:
            left = end - time.monotonic()
            if left <= 0:
                return None
            st, rep = c.call('omcid', 'cli', arg, timeout=left, raw=True)
            if st != 0 or not isinstance(rep, dict):
                return None
            if rep.get('error') == b'busy':
                time.sleep(0.1)
                continue
            if rep.get('ok') is not True or 'text' not in rep:
                return None
            out += rep['text']
            if 'more' not in rep:
                return out
            arg = {'more': rep['more']}
    except (OSError, KeyError, socket.timeout):
        return None
    finally:
        c.close()


def has_cli(root):
    """W914: does the chroot's ubusd list the method `cli` on the object omcid? (its LOOKUP signature: nothing runs in omcid)"""
    try:
        c = uw.Client(os.path.join(root, 'var', 'run', 'ubus.sock'), timeout=5)
    except OSError:
        return False
    try:
        return 'cli' in c.methods('omcid')
    except (OSError, socket.timeout):
        return False
    finally:
        c.close()


def transport_of(root, wait_s=20):
    """W914: which command line this chroot's daemon serves, once it serves one — 'fifo' (stock2, or an omcid older than W914:
    /tmp/pipe/omci_0_cmd exists) or 'cli' (ours: its object lists the method); None if neither within wait_s"""
    t0 = time.monotonic()
    while time.monotonic() - t0 < wait_s:
        if os.path.exists(os.path.join(root, 'tmp', 'pipe', 'omci_0_cmd')):
            return 'fifo'
        if has_cli(root):
            return 'cli'
        time.sleep(0.2)
    return None


def transact(root, req, first_ms=10000, total_ms=120000, via=None):
    """one request to the daemon's command line -> the reply's bytes, or None when nothing arrived. via 'cli' (W914: OUR omcid's
    ubus method, cli_call) or 'fifo' — one lib_cli pipe transaction (SPEC_PIPES §1.2-1.3): open cmd for writing (O_NONBLOCK
    until a reader exists), open ack for reading BEFORE sending (POLLHUP stays suppressed until the server's writer came),
    write, close (= end of request), read the ack to EOF (= end of reply); None = the FIFO when it exists, else `cli`."""
    if via is None:
        via = 'fifo' if os.path.exists(os.path.join(root, 'tmp', 'pipe', 'omci_0_cmd')) else 'cli'
    if via == 'cli':
        return cli_call(root, req, total_ms)
    d = os.path.join(root, 'tmp', 'pipe')
    cmd, ack = os.path.join(d, 'omci_0_cmd'), os.path.join(d, 'omci_0_ack')
    t0 = time.monotonic()
    while True:
        try:
            c = os.open(cmd, os.O_WRONLY | os.O_NONBLOCK)
            break
        except OSError as e:
            if e.errno not in (errno.ENXIO, errno.ENOENT) or time.monotonic() - t0 > 15:
                return None
            time.sleep(0.01)
    a = os.open(ack, os.O_RDONLY | os.O_NONBLOCK)
    os.set_blocking(c, True)
    if req:
        os.write(c, req)
    os.close(c)
    out = b''
    t1 = time.monotonic()
    p = select.poll()
    p.register(a, select.POLLIN)
    while time.monotonic() - t1 < total_ms / 1000:
        if not p.poll(100):
            if not out and time.monotonic() - t1 > first_ms / 1000:
                break
            continue
        b = os.read(a, 65536)
        if b:
            out += b
            continue
        if out or not req.strip():
            break
        time.sleep(0.005)            # EOF before the server's writer came (6.x suppresses that HUP; be kernel-agnostic)
    os.close(a)
    return out if (out or not req.strip()) else None


# ------------------------------------------------------------------------------------------------- a ubus publisher
def _blob(aid, payload, ext=False):
    n = 4 + len(payload)
    return struct.pack('>I', (0x80000000 if ext else 0) | (aid << 24) | n) + payload + b'\0' * ((4 - n % 4) % 4)


def _bm(typ, name, payload):
    nm = name.encode() + b'\0'
    hdr = struct.pack('>H', len(name)) + nm
    hdr += b'\0' * ((4 - len(hdr) % 4) % 4)
    return _blob(typ, hdr + payload, ext=True)


def _bm_table(obj):
    out = b''
    for k, v in obj.items():
        if isinstance(v, str):
            out += _bm(3, k, v.encode() + b'\0')
        elif isinstance(v, bool):
            out += _bm(7, k, bytes([1 if v else 0]))
        elif isinstance(v, int):
            out += _bm(5, k, struct.pack('>I', v & 0xffffffff))
        elif isinstance(v, dict):
            out += _bm(2, k, _bm_table(v))
        else:
            raise ValueError('ubus value type %r' % type(v))
    return out


def ubus_send_event(sock_path, event, data):
    """libubus ubus_send_event(): INVOKE to UBUS_SYSTEM_OBJECT_EVENT (1), method "send", data {id, data}"""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    cwd = os.getcwd()
    os.chdir(os.path.dirname(sock_path))       # sun_path is 108 bytes: connect by a relative name
    try:
        s.connect(os.path.basename(sock_path))
    finally:
        os.chdir(cwd)
    s.settimeout(5)
    hello = s.recv(4096)
    if len(hello) < 12 or hello[1] != 0:
        raise OSError('no ubus HELLO')
    inner = _blob(3, struct.pack('>I', 1)) + _blob(4, b'send\0') + \
        _blob(7, _bm(3, 'id', event.encode() + b'\0') + _bm(2, 'data', _bm_table(data)))
    msg = struct.pack('>BBHI', 0, 5, 1, 1) + _blob(0, inner)
    s.sendall(msg)
    try:
        s.recv(4096)                           # the STATUS reply (ignored)
    except socket.timeout:
        pass
    s.close()


# ------------------------------------------------------------------------------------------------- the session driver
def daemon_pid():
    """the daemon's host pid: the session's box process (omcid_exec_diff LIVE.pr: unshare, which execs on into the daemon — measured,
    logs/N5_dbg_pid.log) or the first process under it whose argv names omcid. (Until N5 this matched /proc/<pid>/root against
    the chroot's host path; since the image box (W919) a box process's root is its own mount namespace's path, so nothing matched
    and every @netns step answered "(no daemon pid)" — measured 2026-11-25, logs/N5_iphost_follow_run1.log.)"""
    pr = getattr(ox.LIVE, 'pr', None)
    if pr is None or pr.poll() is not None:
        return None
    todo, seen = [pr.pid], set()
    while todo:
        p = todo.pop()
        if p in seen:
            continue
        seen.add(p)
        try:
            cmd = open('/proc/%d/cmdline' % p, 'rb').read().split(b'\0')
            kids = []
            for t in os.listdir('/proc/%d/task' % p):
                kids += [int(k) for k in open('/proc/%d/task/%s/children' % (p, t)).read().split()]
        except OSError:
            continue
        if any(b'omcid' in c for c in cmd[:3]):   # (qemu-mips-static -0 /usr/sbin/omcid …: the binfmt interpreter's argv)
            return p
        todo += kids
    return None


def read_rel(root):
    return types.SimpleNamespace(read=lambda rel: open(os.path.join(root, rel), 'rb').read()
                                 if os.path.exists(os.path.join(root, rel)) else b'')


def parse_script(path):
    steps, label = [], None
    for ln in open(path, encoding='utf-8'):
        ln = ln.rstrip('\n')
        if not ln.strip() or ln.lstrip().startswith('#'):
            continue
        if ln.startswith('@label '):
            label = ln[7:]
            continue
        if ln.startswith('@raw '):
            st = {'kind': 'pipe', 'req': ast.literal_eval(ln[5:].strip())}
        elif ln.startswith('@ubus '):
            ev, js = ln[6:].split(None, 1)
            st = {'kind': 'ubus', 'event': ev, 'data': json.loads(js), 'req': ln.encode()}
        elif ln.startswith('@netns '):
            st = {'kind': 'netns', 'argv': ln[7:].split(), 'req': ln.encode()}
        elif ln.startswith('@sleep '):
            st = {'kind': 'sleep', 's': float(ln[7:]), 'req': ln.encode()}
        elif ln.startswith('@run '):
            st = {'kind': 'run', 'argv': shlex.split(ln[5:]), 'req': ln.encode()}
        elif ln.startswith('@put '):
            path, lit = ln[5:].split(None, 1)
            st = {'kind': 'put', 'path': path, 'data': ast.literal_eval(lit), 'req': ln.encode()}
        else:
            st = {'kind': 'pipe', 'req': (ln + '\n').encode()}
        st['label'] = label
        label = None
        steps.append(st)
    return steps


def run_client(root, argv, timeout=180, stock2=None):
    """@run: one of our MIPS client programs inside the daemon's chroot (the FIFOs / the ubusd socket it talks to are the
    chroot's: an AF_UNIX path or FIFO is found by inode, across the mount namespaces). stock2 = stock2's rootfs on stock2's side:
    a client stock2 ships runs as stock2's ELF there (W914: ours speaks `cli`, stock2's omcid only its FIFO)"""
    host = os.path.abspath(argv[0])
    if stock2 and os.path.basename(host) in STOCK2_CLIENTS:
        host = os.path.realpath(os.path.join(stock2, STOCK2_CLIENTS[os.path.basename(host)]))
        # stock2's clients open /var/pipe/omci_0_* (its /var is /tmp); this chroot's /var is a directory (ubusd's socket)
        vp = os.path.join(root, 'var', 'pipe')
        if not os.path.lexists(vp):
            os.makedirs(os.path.dirname(vp), exist_ok=True)
            os.symlink('/tmp/pipe', vp)
    if not os.path.isfile(host):
        return ('(no such program %s)' % argv[0]).encode()
    xbin = os.path.join(root, 'xbin')
    os.makedirs(xbin, exist_ok=True)
    if not os.path.realpath(xbin).startswith(os.path.realpath(root) + os.sep):
        broken('%s escapes the chroot' % xbin)
    dest = os.path.join(xbin, os.path.basename(host))
    shutil.copyfile(host, dest)
    os.chmod(dest, 0o755)
    try:
        r = ox.run_in(root, ['/xbin/' + os.path.basename(host)] + argv[1:], timeout=timeout,
                      env={'PATH': '/xbin:/bin:/sbin:/usr/bin:/usr/sbin:/opt/lantiq/bin', 'QEMU_CPU': ox.QCPU})
    except subprocess.TimeoutExpired:
        return b'#timeout\n'
    return b'#rc %d\n' % r.returncode + r.stdout + (b'#stderr\n' + r.stderr if r.stderr else b'')


IFUP_CMD = re.compile(r'^ifup (\S+) > /dev/null ?&?\s*$')


# TASKS #675, OMCID-FIX(ip host via netifd): stock2 stages the OLT's ME 134 addressing in network.host (an uncommitted
# /tmp/.uci delta netifd loads) and runs ifup; ours asks netifd for the dynamic interface omci_host. The two are the SAME
# RESULT when the OLT state each leaves is the same: stock2's = the chroot's network.host (stock2's own file, DATA:
# unpacked/stock2/rootfs/etc/config/network — proto static, ipaddr / netmask 0.0.0.0) with its delta on top; ours = the last
# add_dynamic / remove of omci_host. iphost_state() reduces each to {proto, address options} or None (no OLT addressing).
STOCK2_HOST_BASE = {'proto': 'static', 'ipaddr': '0.0.0.0', 'netmask': '0.0.0.0'}
_DELTA = re.compile(r"^(-?)network\.host\.(\w+)(?:='(.*)')?$")


def iphost_state(fields):
    """the OLT addressing a set of interface options means: None (none) or the options netifd would apply"""
    if fields is None:
        return None
    if fields.get('proto') == 'dhcp':
        out = {'proto': 'dhcp'}
        if fields.get('clientid'):
            out['clientid'] = fields['clientid']
        return out
    if fields.get('proto') == 'static' and fields.get('ipaddr', '0.0.0.0') != '0.0.0.0':
        out = {k: fields[k] for k in ('proto', 'ipaddr', 'netmask') if k in fields}
        if fields.get('gateway', '0.0.0.0') != '0.0.0.0':
            out['gateway'] = fields['gateway']
        return out
    return None


def stock2_iphost(delta):
    """stock2's network.host = its base with the /tmp/.uci delta applied, line by line (a later line wins; '-' deletes)"""
    f = dict(STOCK2_HOST_BASE)
    for l in (delta or '').splitlines():
        m = _DELTA.match(l.strip())
        if not m:
            continue
        if m.group(1) or m.group(3) == '':
            f.pop(m.group(2), None)
        elif m.group(3) is not None:
            f[m.group(2)] = m.group(3)
    return iphost_state(f)


def ours_meaning(args):
    """ours' add_dynamic options in stock2's UCI terms (r684 IH3): netifd's static proto reads ipaddr as a LIST — ours sends one
    item, stock2's network.host.ipaddr is that string; the DHCP client id goes as netifd's hex text, type 0 + the ONT
    identifier's bytes (OMCID-FIX(ip host dhcp client id)) — stock2 wrote the identifier's text. Any other form is left as it is
    (and then differs)."""
    out = {}
    for k, v in args.items():
        if k in ('name', 'device'):
            continue
        if k == 'ipaddr' and isinstance(v, list) and len(v) == 1:
            v = v[0]
        elif k == 'clientid' and isinstance(v, str) and re.fullmatch(r'00(?:[0-9a-f]{2})+', v):
            v = bytes.fromhex(v[2:]).decode('latin-1')
        out[k] = v
    return out


def ours_iphost(calls, state):
    """fold one step's fake-netifd calls into ours' omci_host state (a dict holder: state['v'])"""
    for c in calls or []:
        path, meth, args = c[0], c[1], c[2] if len(c) > 2 else {}
        if path == 'network' and meth == 'add_dynamic' and args.get('name') == 'omci_host':
            state['v'] = iphost_state(ours_meaning(args))
        elif path == 'network.interface.omci_host' and meth == 'remove':
            state['v'] = None
    return state['v']


def dyn_left(calls):
    """the dynamic interfaces a list of fake-netifd calls leaves in netifd (added and not removed since), sorted — at OUR
    omcid's exit there must be none: ME 134 / 347's shutdowns remove omci_host / omci_host6 and the exit sends them
    (OMCID-FIX(ip host via netifd); W1030 F5: the exit queued the removes and never sent them)"""
    up = set()
    for c in calls or []:
        path, meth, args = c[0], c[1], c[2] if len(c) > 2 else {}
        if path == 'network' and meth == 'add_dynamic' and args.get('name'):
            up.add(args['name'])
        elif path.startswith('network.interface.') and meth == 'remove':
            up.discard(path[len('network.interface.'):])
    return sorted(up)


def netifd_since(ours, n_usock, n_netifd):
    """the netifd calls a step caused, as (object, method, args) — OURS: what the fake netifd received (libubus); STOCK2:
    its usock `ifup <if> > /dev/null [&]` commands expanded by /sbin/ifup's own definition (ox.ifup_calls). Other usock
    commands (stock2's "ifconfig exc up", env writes) are not netifd calls and are left out."""
    if ours:
        return [list(c[1:]) for c in ox.LIVE.netifd.calls[n_netifd:]]
    out = []
    for _t, cmd in ox.LIVE.usock.cmds[n_usock:]:
        m = IFUP_CMD.match(cmd)
        if m:
            out += [list(c) for c in ox.ifup_calls(m.group(1), ox.LIVE.ifaces)]
    return out


def settle_netifd(ours, quiet=0.8, cap=8.0):
    """OUR ifup runs asynchronously from the daemon's loop (a step per answer): wait until the fake netifd has been quiet"""
    if not ours:
        return
    t0, last, n = time.monotonic(), time.monotonic(), len(ox.LIVE.netifd.calls)
    while time.monotonic() - t0 < cap and time.monotonic() - last < quiet:
        time.sleep(0.05)
        if len(ox.LIVE.netifd.calls) != n:
            n, last = len(ox.LIVE.netifd.calls), time.monotonic()


def run_side(a, build, work, steps, ours):
    tag = 'ours' if ours else 'vendor'
    root = os.path.join(work, tag)
    results = []
    real_sleep = time.sleep

    def run_steps():
        rr = read_rel(root)
        via = transport_of(root, 20)              # W914: stock2's FIFO, or OUR `cli` method
        if via is None:
            print('cli_xdiff: %s: the command line (FIFO or `cli`) never answered' % tag)
        pid = daemon_pid()
        # what the start-up left (ME 134 / 347 init: the UCI delta and the netifd calls) — a pseudo-step of its own
        settle_netifd(ours)
        results.append({'req': b'@startup', 'label': 'startup', 'kind': 'startup', 'reply': b'', 'tx': [], 'io': [],
                        'uci': rr.read('tmp/.uci/network').decode('latin-1'),
                        'netifd': netifd_since(ours, 0, 0)})
        for st in steps:
            n_tx = len(ox.tx_lines(rr))
            n_io = len(rr.read('out/ioctl.log').decode('latin-1').splitlines())
            n_us, n_nd = len(ox.LIVE.usock.cmds), len(ox.LIVE.netifd.calls)
            rep = None
            if st['kind'] == 'pipe':
                rep = transact(root, st['req'], via=via)
            elif st['kind'] == 'ubus':
                try:
                    ubus_send_event(os.path.join(root, 'var/run/ubus.sock'), st['event'], st['data'])
                    rep = b'(published)'
                except OSError as e:
                    rep = ('(ubus error %s)' % e).encode()
            elif st['kind'] == 'netns':
                if pid:
                    r = subprocess.run(['nsenter', '-t', str(pid), '-U', '-n', '--preserve-credentials'] + st['argv'],
                                       capture_output=True)
                    rep = ('(rc %d)' % r.returncode).encode()
                else:
                    rep = b'(no daemon pid)'
            elif st['kind'] == 'sleep':
                real_sleep(st['s'])
                rep = b''
            elif st['kind'] == 'run':
                rep = run_client(root, st['argv'], stock2=None if ours else a.stock2)
            elif st['kind'] == 'put':
                dest = os.path.join(root, st['path'].lstrip('/'))
                if not os.path.realpath(os.path.dirname(dest)).startswith(os.path.realpath(root) + os.sep):
                    broken('@put %s escapes the chroot' % st['path'])
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                with open(dest, 'wb') as f:
                    f.write(st['data'])
                rep = b'(written)'
            real_sleep(0.6 if st['kind'] != 'sleep' else 0)
            settle_netifd(ours)
            tx = [t.hex() for t in ox.tx_lines(rr)[n_tx:]]
            io = rr.read('out/ioctl.log').decode('latin-1').splitlines()[n_io:]
            results.append({'req': st['req'], 'label': st['label'], 'kind': st['kind'], 'reply': rep, 'tx': tx, 'io': io,
                            'uci': rr.read('tmp/.uci/network').decode('latin-1'),
                            'netifd': netifd_since(ours, n_us, n_nd)})
            print('  %-6s %-40.40r -> %s, %d tx, %d ioctl' % (tag, st['req'], 'none' if rep is None else '%d B' % len(rep),
                                                           len(tx), len(io)), flush=True)
        results.append({'io_before_term': len(rr.read('out/ioctl.log').decode('latin-1').splitlines()),
                        'netifd_before_term': len(ox.LIVE.netifd.calls) if ours and ox.LIVE.netifd else 0})

    def sl(s):
        if s != SENT:
            return real_sleep(s)
        run_steps()

    saved = ox.time
    ox.time = types.SimpleNamespace(sleep=sl, time=time.time, monotonic=time.monotonic)
    saved_iu = getattr(a, 'image_ubus', '')
    a.image_ubus = IMAGE_ROOT if ours else ''      # W914: OUR side on the image's ubusd + `ubus` CLI (omci_pipe calls it)
    if ours and not os.path.isdir(IMAGE_ROOT):
        broken('the image rootfs %s is missing (OUR side runs the image\'s ubusd and ubus CLI)' % IMAGE_ROOT)
    try:
        r, info = ox.session(a, build, work, getattr(a, 'frames', None) or [], tag, ours=ours)
    finally:
        ox.time = saved
        a.image_ubus = saved_iu
    if not info.get('loop'):
        broken('%s never reached its loop (exit %s, init_failed %s)' % (tag, info.get('exit'), info.get('init_failed')))
    rr = read_rel(root)
    allio = rr.read('out/ioctl.log').decode('latin-1').splitlines()
    last = results.pop() if results and 'io_before_term' in results[-1] else {}
    mark = last.get('io_before_term', len(allio))
    calls = [list(c) for c in info.get('netifd_calls') or []]
    nmark = last.get('netifd_before_term', len(calls))
    return {'steps': results, 'exit': info.get('exit'), 'teardown': allio[mark:], 'root': root,
            'netifd_all': calls, 'teardown_netifd': calls[nmark:]}


def write_golden(path, steps):
    with open(path, 'wb') as f:
        for st in steps:
            if st['kind'] != 'pipe':
                continue
            rep = st['reply']
            f.write(b'### %d %s %s\n' % (-1 if rep is None else len(rep), st['req'].hex().encode(), repr(st['req']).encode()))
            if rep is not None:
                f.write(rep + b'\n')
            for t in st['tx']:
                f.write(b'#tx ' + t.encode() + b'\n')


def read_golden(path):
    """[(request bytes, reply bytes or None, [tx hex])] from a golden file"""
    d = open(path, 'rb').read()
    out, i = [], 0
    while i < len(d):
        e = d.index(b'\n', i)
        m = re.match(rb'### (-?\d+) ([0-9a-f]+) (.*)$', d[i:e])
        if not m:
            raise ValueError('golden: bad header at byte %d' % i)
        n, req = int(m.group(1)), bytes.fromhex(m.group(2).decode())
        i = e + 1
        rep = None
        if n >= 0:
            rep = d[i:i + n]
            i += n + 1
        tx = []
        while d.startswith(b'#tx ', i):
            e = d.index(b'\n', i)
            tx.append(d[i + 4:e].decode())
            i = e + 1
        out.append((req, rep, tx))
    return out


GET_IN = re.compile(r'^(\S+ FIO_GPE_TABLE_ENTRY_GET len=\d+ in=[0-9a-f]{16})[0-9a-f]*')


def norm_io(lines, abi):
    """the harness's normalisation (ox.norm_line), plus: a FIO_GPE_TABLE_ENTRY_GET keeps only its table id and index —
    the rest of its request is the reply buffer, which stock2 hands over UNINITIALISED (DATA: words like 0x00434ed7 /
    0x004a7b34, addresses in its .text / .data, varying run to run; INFERENCE: the driver's table get reads id + index)"""
    out = []
    led = ox.ledger_new()   # the harness's oracle-backed noise masks (bytes 7.5.1 never reads: a table SET's nil word, ...)
    for l in lines:
        n = ox.norm_line(l, abi, led)
        if n:
            out.append(GET_IN.sub(r'\1..', n[0]))
    return out


# ------------------------------------------------------------------------------------------------- expected differences
# These differences are KNOWN and named (each check is narrow: anything else in the same step still fails):
#   K40   rmr's answers: OUR omcid holds the answer to an `rmr` frame whose transaction id is an injection id (0xB3DD-0xB3DF,
#         0xFE00-0xFEFF) — since TASKS #632 N2.4 in its own core, on the frame's origin (omcid_core.c core_send,
#         OMCID-FIX(rmr injection answers held)); until then lib_hook's K40 §3 did it in-process (TASKS #608) — the harness
#         runs stock2 with a STUB lib_hook, so stock2's answers go out. Stock2 with the shipped lib_hook.so dropped them too.
#         Classified only when every frame ours did not send is an AK answer: for an rmr / raw_message_recv request, with
#         its TCI; for a @run client (vlan_injector's ME 171 replay goes through rmr), any AK answer — cli_xdiff feeds NO
#         OLT frame, so every answer either daemon sends answers an rmr-injected request.
#   MDGET md's driver reads: stock2 reads every ME through its getters for the hidden flag (OMCID-FIX(md no getter reads));
#         classified only for an md / mib_dump request (or `@run …/omci_pipe md`), ours issuing nothing and every stock2
#         call a *_GET; and for `@run …/vlan_injector` (its replay reads the MIB through `md`, src/vlan_me/vi_mibdump.c):
#         every call ours makes is one stock2 makes (as a multiset) and every stock2 call ours lacks is a *_GET (a SEND line
#         is the tx axis, K40's).
#   MSCLAN a failed `mec 310` (no bridge port): stock2's init returns before it sets the ME's malloc'd LAN word and its
#         shutdown hands that garbage to the MC ext-VLAN clears — table-67 (LAN port) GET / SET pairs at an index no LAN
#         port has (OMCID-FIX(msc lan uninit); 0x6030 in the 2026-10-15 run); ours starts at "no LAN port" and writes
#         nothing. Classified only for a `mec 310` step both daemons answered with the same errorcode, ours issuing nothing
#         and every stock2 call a TABLE_ENTRY GET / SET of table 0x43 whose SET index is >= 4.
#   MEAGA a failed meag: stock2 prints its uninitialised stack byte as "active=" (OMCID-FIX(meag active uninit): 43 in the
#         2026-10-15 run); ours prints 0. Classified only for a meag / managed_entity_alarm_get request whose two replies
#         are "errorcode=<the same non-zero> active=<n> \n" with ours n = 0.
#   ASYNC omci_simulate's drain dots: stock2 queues each rmr frame for its action thread, so the client's first msg_num_get
#         poll may read a non-empty queue and print '.'; ours handles a frame before the pipe answers (msg_num_get = 0).
#         Classified only for `@run …/omci_simulate`, the two replies equal once the dots after "…are handled" are dropped.
#   MDXTBL the XML MIB dump's table close (OMCID-FIX(mdx table close), 2026-10-15): stock2's 0x4044c8 closes an empty or
#         unreadable table attribute's element two or three times; ours once. Classified only for a pipe `mdx` /
#         `mib_dump_xml` whose two replies are equal once stock2's repeated `"/>\n` runs are collapsed (expected_reply).
#   READOUT the owner's read-out asks the OLT path's attribute-validity rule (omcid_attr_valid, W1135): at -o 160 ours's
#         meg / mda / mdx print ONU-G 10-12 (OMCID-FIX(onu-g logical at any omcc)) and ME 310 attribute 6 (OMCID-FIX(me310 a6
#         at any omcc)), and meadg answers them, where stock2 printed nothing / -14. Classified only when removing exactly
#         those attribute blocks from ours's reply gives stock2's (meadg: stock2 -14, ours a value) — expected_readout.
def _verb(req):
    w = req.split()
    return w[0].decode('latin-1') if w else ''


def expected_tx(s, o):
    tci = None
    if _verb(s['req']) in ('rmr', 'raw_message_recv'):
        w = s['req'].split()[1:3]
        if len(w) != 2:
            return False
        tci = (w[0] + w[1]).decode('latin-1').lower().rjust(4, '0')
    elif _verb(s['req']) != '@run':
        return False
    missing = list(s['tx'])
    for t in o['tx']:
        if t not in missing:
            return False
        missing.remove(t)
    return bool(missing) and all(len(t) >= 6 and (tci is None or t[:4] == tci) and int(t[4:6], 16) & 0x20 for t in missing)


def _run_words(req):
    """a @run step: [program basename, arg, ...]; else []. omci_pipe's vendor pipe number 0 (`omci_pipe 0 md`) is dropped, as
    the client drops it (W914)"""
    w = req.split()
    if not w or w[0] != b'@run' or len(w) < 2:
        return []
    rw = [os.path.basename(w[1]).decode('latin-1')] + [x.decode('latin-1') for x in w[2:]]
    if rw[0] == 'omci_pipe' and rw[1:2] == ['0']:
        del rw[1]
    return rw


def expected_io(req, st, ours):
    """st / ours: the step's NORMALISED driver calls (norm_io)"""
    rw = _run_words(req)
    if rw[:1] == ['vlan_injector']:
        from collections import Counter
        a = Counter(l for l in st if ' SEND ' not in l)
        b = Counter(l for l in ours if ' SEND ' not in l)
        extra = a - b
        return not (b - a) and bool(extra) and all(len(l.split()) > 1 and l.split()[1].endswith('_GET') for l in extra)
    if _verb(req) not in ('md', 'mib_dump') and not (rw[:1] == ['omci_pipe'] and rw[1:2] in (['md'], ['mib_dump'])):
        return False
    return not ours and bool(st) and all(len(l.split()) > 1 and l.split()[1].endswith('_GET') for l in st)


def expected_io_msc(s, o, st, ours):
    """MSCLAN: st / ours = the step's NORMALISED driver calls"""
    w = s['req'].split()
    if w[:2] != [b'mec', b'310'] or not s.get('reply') or s.get('reply') != o.get('reply') \
            or not re.match(rb'errorcode=-[1-9]', s['reply']) or ours or not st:
        return False
    for l in st:
        f = l.split()
        m = re.search(r'in=([0-9a-f.~]+)', l)
        if len(f) < 2 or f[1] not in ('FIO_GPE_TABLE_ENTRY_GET', 'FIO_GPE_TABLE_ENTRY_SET') or not m \
                or not m.group(1).startswith('00000043'):
            return False
        if f[1].endswith('_SET'):
            idx = m.group(1)[16:24]
            if not re.fullmatch(r'[0-9a-f]{8}', idx) or int(idx, 16) < 4:
                return False
    return True


def _call_is(c, name, prefix):
    w = c.split()
    return w[:2] == ['onu', name] and any(x.startswith('in=' + prefix) for x in w[2:])


# OMCID-FIX(lct punt kept) (W1035, W1028 F1): the tail of stock2's ME 83 shutdown — the locked update clearing profile 1's
# management punt bits, then the LCT port's LAN exception config (lport 0 = the LCT's, -g1 on PPTP 0x0101)
# (the SET's profile word is the one the GET handed back — the harness's fake driver answers 0: any, after the GET of 1)
LCT_PUNT_CLEAR = (('FIO_GPE_EXCEPTION_PROFILE_CFG_GET', '00000001'), ('FIO_GPE_EXCEPTION_PROFILE_CFG_SET', ''),
                  ('FIO_GPE_LAN_EXCEPTION_CFG_GET', '00000000'), ('FIO_GPE_LAN_EXCEPTION_CFG_SET', '0000000000000001'))


def expected_teardown(ts, to):
    """the SIGTERM teardowns (NORMALISED driver calls) differ only by our fixes of the module's own access: OMCID-FIX(host link
    kept) (W1023, W1035) — stock2's ME 11 shutdown reads and writes back the host link's GPE LAN-port row (table 67, row 0)
    with its valid bit cleared (lct0's rx frozen, W1042 F1), then reads and writes port 0's configuration with uni_port_en 0
    (the router's link goes down); ours makes none of the four calls —, OMCID-FIX(lct punt kept) (W1035) — stock2's ME 83 shutdown
    ends with the four calls of LCT_PUNT_CLEAR (lct0's management punt cleared); ours makes none of them there, the exception
    meter's disable and delete before them stay — and OMCID-FIX(host link at exit) (TASKS #620): ours ends with ONE
    FIO_LAN_PORT_ENABLE of port 0. Every other call is the same, in the same order (W802, 2026-10-18). A teardown without an
    LCT (no ME 83) carries none of the four on either side: the rule then is the host link's alone"""
    def is_get0(c):
        return c.split()[:2] == ['onu', 'FIO_LAN_PORT_CFG_GET'] and c.endswith('in=00000000')
    def is_set0(c):
        w = c.split()
        return w[:2] == ['onu', 'FIO_LAN_PORT_CFG_SET'] and len(w) > 3 and w[3].startswith('in=00000000')
    def is_tget67(c):
        return _call_is(c, 'FIO_GPE_TABLE_ENTRY_GET', '00000043')
    def is_tset67_0(c):
        # table 67, row 0 (the host link's) written with its valid bit (data word 0, bit 31 — after the masked nil word) CLEAR
        w = c.split()
        x = next((t[3:] for t in w[2:] if t.startswith('in=')), '')
        return _call_is(c, 'FIO_GPE_TABLE_ENTRY_SET', '000000430000003f00000000') and len(x) > 32 and x[32] in '01234567'
    pairs = [i for i in range(len(ts) - 3)
             if is_tget67(ts[i]) and is_tset67_0(ts[i + 1]) and is_get0(ts[i + 2]) and is_set0(ts[i + 3])]
    if len(pairs) != 1 or any(is_tset67_0(c) for c in to):
        return False   # not stock2's block exactly once, or ours invalidating the host link's row (the clear back)
    kept = ts[:pairs[0]] + ts[pairs[0] + 4:]
    k = len(LCT_PUNT_CLEAR)
    lct = [i for i in range(len(kept) - k + 1) if all(_call_is(kept[i + j], n, p) for j, (n, p) in enumerate(LCT_PUNT_CLEAR))]
    if len(lct) > 1 or any(_call_is(c, *LCT_PUNT_CLEAR[0]) for c in to):
        return False   # the clear twice, or ours reading profile 1 to clear it at all (the fix lost)
    if lct:
        kept = kept[:lct[0]] + kept[lct[0] + k:]
    elif any(_call_is(c, *LCT_PUNT_CLEAR[0]) for c in kept):
        return False   # stock2 clearing profile 1 in another shape: not this rule
    return len(to) == len(kept) + 1 and to[:-1] == kept and to[-1].split()[:2] == ['onu', 'FIO_LAN_PORT_ENABLE'] and \
        to[-1].endswith('in=00000000')


DOTS = re.compile(rb'(Wait until all messages are handled)\.+')
# W914, MDA: the whole-MIB dump (`mda` / `mib_dump_all`, or `@run …/omci_pipe mda`) reads every ME through its getters, so two
# values differ by the daemons themselves, never by the command line: SysUpTime (printed index 9: a clock, each daemon's own
# start) and ANI-G's Transmit optical level (attribute 14 of ME 263, printed 13) when the fake BOSA reports no TX power —
# OMCID-FIX(tx level no power): stock2 0x0000 (0), ours 0x8000 (-32768), omcid_exec_diff's ledger row ani-g-tx-level-no-power
MDA_UPTIME = re.compile(rb'( 9 SysUpTime +4b UINT R---O------\n   )0x[0-9a-f]{8} \(\d+\)')
MDA_TXLVL = re.compile(rb'(13 Transmit optical level +2b SINT R---O------\n   )0x(?:0000 \(0\)|8000 \(-32768\))')


def mda_step(req):
    """a whole-MIB dump: the pipe's `mda` / `mib_dump_all`, or a client's `omci_pipe mda`"""
    w, rw = req.split(), _run_words(req)
    return (bool(w) and w[0] in (b'mda', b'mib_dump_all')) or (rw[:1] == ['omci_pipe'] and rw[1:2] in (['mda'], ['mib_dump_all']))


def mda_norm(b):
    return MDA_TXLVL.sub(rb'\1<tx level>', MDA_UPTIME.sub(rb'\1<uptime>', b))


# CDALATER (W914 found it unclassified here; the unit test's golden replay has carried it since TASKS #629, omcid_test_cli.c
# later_attr_lines): ours's classes 268, 310 and 341 carry one attribute more than stock2's (8.19.3's records,
# OMCID-FIX(gem ctp key ring) / (msc preview table) / (gem ctp pmhd key errors)), and 347 (G.988's attribute 15), so a class dump (`cda` /
# `class_dump_all`) prints one line more right after each class's last stock2 line — and nothing else differs
CDA_LATER = ((b'\n 8 Traffic desc prof ptr DS      2b PTR  RWS-O------\nClass ID    = 272',
              b' 9 Encryption key ring           1b UINT RWS-O------\n'),
             (b'\n 5 Service package table        20b TBL  RW--OUTP-E-\nClass ID    = 311',
              b' 6 Allowed preview Gr.          22b TBL  RW--OUTP-E-\n'),
             (b'\n 5 Transmitted payload bytes     8b UINT R----------\nClass ID    = 343',
              b' 6 Encryption key errors         4b UINT R----------\n'),
             # TASKS #736 (W1163, OMCID-FIX(ipv6 host relay options)): ME 347's G.988 attribute 15
             (b'\n13 Curr on-link prfx tbl        26b TBL  R----UTP-E-\nClass ID    = 349',
              b'14 Relay agent options           2b UINT RW--O------\n'))


def cda_later(b):
    """stock2's class dump with ours's four later attribute lines inserted, or None when an anchor is missing"""
    for after, line in CDA_LATER:
        i = b.find(after)
        if i < 0:
            return None
        at = b.index(b'\nClass ID', i + 1) + 1
        b = b[:at] + line + b[at:]
    return b


# the XML class dump (`cdx` / `class_dump_xml`): the same four attributes, one element each, after the class's last stock2 one
CDX_LATER = (b'\t<attribute attr_name="Encryption key ring" size="1" pos="9" type="UINT"  r="x" w="x" sbc="x" optional="x"/>\n',
             b'\t<attribute attr_name="Allowed preview Gr." size="22" pos="6" type="TBL"  r="x" w="x" optional="x" upload="x" '
             b'table="x" no_swap="x" template="x"/>\n',
             b'\t<attribute attr_name="Encryption key errors" size="4" pos="6" type="UINT"  r="x"/>\n',
             b'\t<attribute attr_name="Relay agent options" size="2" pos="14" type="UINT"  r="x" w="x" optional="x"/>\n')


def cdx_less(b):
    """ours's XML class dump without its four later attribute elements (each exactly once, each the last of its class), or
    None"""
    for line in CDX_LATER:
        i = b.find(line)
        if i < 0 or b.find(line, i + 1) >= 0 or not b.startswith(b'</class>', i + len(line)):
            return None
        b = b[:i] + b[i + len(line):]
    return b


# the XML MIB dump's two daemon-own values (MDA's): SysUpTime (a clock) and ANI-G's Transmit optical level (stock2 0x0000, ours
# 0x8000: OMCID-FIX(tx level no power))
MDX_UPTIME = re.compile(rb'(<attribute name="SysUpTime" size="4" [^\n]*values=")0x[0-9a-f]{8}"')
MDX_TXLVL = re.compile(rb'(<attribute name="Transmit optical level" size="2" [^\n]*values=")0x(?:0000|8000)"')


def mdx_norm(b):
    return MDX_TXLVL.sub(rb'\1<tx level>"', MDX_UPTIME.sub(rb'\1<uptime>"', b))
MEAG = re.compile(rb'^errorcode=(-[1-9][0-9]*) active=([0-9]+) \n$')


def expected_meag(s, o):
    """MEAGA: a failed meag, the replies equal but for stock2's stack byte"""
    if _verb(s['req']) not in ('meag', 'managed_entity_alarm_get') or s['reply'] is None or o['reply'] is None:
        return False
    a, b = MEAG.match(s['reply']), MEAG.match(o['reply'])
    return bool(a and b and a.group(1) == b.group(1) and b.group(2) == b'0' and a.group(2) != b'0')


XML_CLOSE = re.compile(rb'("/>\n)(?:"/>\n)+')


def mdx_step(req):
    """a pipe `mdx` / `mib_dump_xml` request (the XML MIB dump), not a client run"""
    w = req.split()
    return bool(w) and w[0] in (b'mdx', b'mib_dump_xml')


def quit_step(req):
    w = req.split()
    return w in ([b'quit'], [b'quit_cli'])


# READOUT (W1135, TASKS #726 A1): ONE attribute-validity rule (omcid_attr_valid) for the OLT path and the owner's read-out. The
# attributes an OMCID-FIX opens for the OLT at the harness's -o 160 — ONU-G 10-12 (OMCID-FIX(onu-g logical at any omcc)) and
# ME 310 attribute 6 (OMCID-FIX(me310 a6 at any omcc)) — are in ours's ME dumps (meg / mda / mdx) and answered by meadg; stock2's
# pipe printed nothing / -14 for them. Classified only when removing exactly those attributes from ours gives stock2's reply.
READOUT = {256: ((10, b'Logical ONU ID'), (11, b'Logical password'), (12, b'Credentials status')),
           310: ((6, b'Service package table'),)}
READOUT_VAL = re.compile(rb'^errorcode=0 attr_data=(?:[0-9a-f]{2} )+\n$')
SEP79 = b'-' * 79 + b'\n'


def readout_less(b):
    """ours's ME dump (meg / mda text, mdx XML) without the READOUT attributes; None when it holds none of them"""
    out, hit, pos = [], False, 0
    for m in re.finditer(rb'(?:^Class ID    = (\d+) |^<me class_id="(\d+)" )', b, re.M):
        cls = int(m.group(1) or m.group(2))
        end = b.find(b'\nClass ID    = ', m.end()) if m.group(1) else b.find(b'</me>\n', m.end())
        end = len(b) if end < 0 else end
        sec = b[m.start():end]
        for n, name in READOUT.get(cls, ()):
            if m.group(1):
                pat = rb'(?m)^%2d %s +\d+b [^\n]*\n(?:(?!-{79}\n)[^\n]*\n)*-{79}\n' % (n - 1, re.escape(name))
            else:
                pat = rb'\t<attribute name="%s" size="\d+" pos="%d" [^\n]*\n' % (re.escape(name), n - 1)
            sec, k = re.subn(pat, b'', sec, count=1)
            hit |= k == 1
        out.append(b[pos:m.start()] + sec)
        pos = end
    out.append(b[pos:])
    return b''.join(out) if hit else None


def expected_readout(s, o):
    """READOUT: stock2's reply = ours's without the attributes the one validity rule opens (meadg: -14 vs a value)"""
    if s['reply'] is None or o['reply'] is None or s['reply'] == o['reply']:
        return False
    v, w = _verb(s['req']), s['req'].split()
    if v in ('meadg', 'managed_entity_attr_data_get'):
        try:
            cls, attr = int(w[1], 0), int(w[3], 0)
        except (IndexError, ValueError):
            return False
        return (attr in [n for n, _x in READOUT.get(cls, ())] and s['reply'] == b'errorcode=-14\n' and
                bool(READOUT_VAL.match(o['reply'])))
    if v not in ('meg', 'managed_entity_get', 'mda', 'mib_dump_all', 'mdx', 'mib_dump_xml'):
        return False
    less = readout_less(o['reply'])
    if less is None:
        return False
    if mdx_step(s['req']):
        return mdx_norm(XML_CLOSE.sub(rb'\1', s['reply'])) == mdx_norm(less)
    if mda_step(s['req']):
        return mda_norm(s['reply']) == mda_norm(less)
    return s['reply'] == less


def expected_reply(s, o):
    if expected_meag(s, o):
        return True
    if expected_readout(s, o):
        return True
    if quit_step(s['req']):
        # QUIT (W914): the command line's `quit` ends the daemon; stock2's FIFO closed with no reply byte (the client reads None),
        # OUR `cli` method answers the empty text first, then the loop ends (b'')
        return s['reply'] is None and o['reply'] == b''
    if s['reply'] is None or o['reply'] is None:
        return False
    if mdx_step(s['req']):
        # OMCID-FIX(mdx table close): stock2 closes an empty (or unreadable) table attribute's XML element two or three
        # times (0x4044c8 @0x404932 / @0x40494a / @0x404b6c); ours once. Only those repeated closes may differ.
        return s['reply'] != o['reply'] and mdx_norm(XML_CLOSE.sub(rb'\1', s['reply'])) == mdx_norm(o['reply'])
    if mda_step(s['req']):
        return s['reply'] != o['reply'] and mda_norm(s['reply']) == mda_norm(o['reply'])
    if _verb(s['req']) in ('cda', 'class_dump_all'):
        return s['reply'] != o['reply'] and cda_later(s['reply']) == o['reply']
    if _verb(s['req']) in ('cdx', 'class_dump_xml'):
        return s['reply'] != o['reply'] and cdx_less(o['reply']) == s['reply']
    if _run_words(s['req'])[:1] != ['omci_simulate']:
        return False
    return DOTS.sub(rb'\1', s['reply']) == DOTS.sub(rb'\1', o['reply'])


MDA_S = (b' 9 SysUpTime                     4b UINT R---O------\n   0x00000368 (872)\n---\n 1 x 2b UINT R----------\n   0x0004 (4)\n'
         b'13 Transmit optical level        2b SINT R---O------\n   0x0000 (0)\n')
MDA_O = (b' 9 SysUpTime                     4b UINT R---O------\n   0x00000702 (1794)\n---\n 1 x 2b UINT R----------\n   0x0004 (4)\n'
         b'13 Transmit optical level        2b SINT R---O------\n   0x8000 (-32768)\n')


CDA_S = b''.join(a + b'x\n' for a, _l in CDA_LATER)
CDX_S = b''.join(b'<class>\n\t<attribute attr_name="a"/>\n</class>\n' for _ in CDX_LATER)
CDX_O = b''.join(b'<class>\n\t<attribute attr_name="a"/>\n' + l + b'</class>\n' for l in CDX_LATER)
MDX_S = (b'\t<attribute name="Reply table" size="1" pos="2" type="TBL"  r="x" values=""/>\n"/>\n'
         b'\t<attribute name="Total GEM port-ID number" size="2" pos="8" type="UINT"  r="x" values="0x0040"/>\n'
         b'\t<attribute name="SysUpTime" size="4" pos="9" type="UINT"  r="x" optional="x" values="0x00000221"/>\n'
         b'\t<attribute name="Transmit optical level" size="2" pos="13" type="SINT"  r="x" optional="x" values="0x0000"/>\n')
MDX_O = (b'\t<attribute name="Reply table" size="1" pos="2" type="TBL"  r="x" values=""/>\n'
         b'\t<attribute name="Total GEM port-ID number" size="2" pos="8" type="UINT"  r="x" values="0x0040"/>\n'
         b'\t<attribute name="SysUpTime" size="4" pos="9" type="UINT"  r="x" optional="x" values="0x00000302"/>\n'
         b'\t<attribute name="Transmit optical level" size="2" pos="13" type="SINT"  r="x" optional="x" values="0x8000"/>\n')


def selftest():
    """the expected-difference classifiers on known answers (each rule's removal must flip one)"""
    ans = 'b3dd240a00ab0001' + '00' * 36
    req = b'rmr b3 dd 44 0a 00 ab 00 01 02\n'
    rd = ['onu FIO_GTC_SERIAL_NUMBER_GET len=8', 'optic FIO_BOSA_RX_STATUS_GET len=32']
    wr = ['onu FIO_GPE_EXT_VLAN_SET len=60', 'onu FIO_GPE_TABLE_ENTRY_SET len=48 in=000000430000003f00000001']
    msc = {'req': b'mec 310 5 0 5 64 0 1\n', 'reply': b'errorcode=-11\n'}
    mst = ['onu FIO_GPE_TABLE_ENTRY_GET len=48 in=0000004300000001..~~~~',
           'onu FIO_GPE_TABLE_ENTRY_SET len=48 in=000000430000003f00006030~~~~~~~~0000']
    TD_PAIR = ['onu FIO_GPE_TABLE_ENTRY_GET len=48 in=0000004300000001..',
               'onu FIO_GPE_TABLE_ENTRY_SET len=48 in=000000430000003f00000000~~~~~~~~00000000',
               'onu FIO_LAN_PORT_CFG_GET len=4 in=00000000',
               'onu FIO_LAN_PORT_CFG_SET len=52 in=0000000000000000ffffffff0000000400000000']
    LCT_TD = ['onu FIO_GPE_EXCEPTION_PROFILE_CFG_GET len=4 in=00000001',
              'onu FIO_GPE_EXCEPTION_PROFILE_CFG_SET len=12 in=000000010000000000000000',
              'onu FIO_GPE_LAN_EXCEPTION_CFG_GET len=4 in=00000000',
              'onu FIO_GPE_LAN_EXCEPTION_CFG_SET len=16 in=00000000000000010000000900000000']
    cases = [
        (expected_tx({'req': req, 'tx': [ans]}, {'tx': []}), True, 'rmr answer dropped'),
        # TASKS #675: stock2's network.host delta vs ours' omci_host (OMCID-FIX(ip host via netifd))
        (stock2_iphost("network.host.ipaddr='192.168.7.2'\nnetwork.host.netmask='255.255.255.0'\n"
                       "network.host.gateway='192.168.7.1'\n") ==
         ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'device': '@host', 'proto': 'static',
                                                   'ipaddr': ['192.168.7.2'], 'netmask': '255.255.255.0',
                                                   'gateway': '192.168.7.1'}]], {'v': None}), True, 'iphost static same'),
        (stock2_iphost("network.host.ipaddr='192.168.7.2'\n") ==
         ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'static', 'ipaddr': ['192.168.7.9'],
                                                   'netmask': '0.0.0.0'}]], {'v': None}), False, 'iphost another address'),
        # r684 IH4: a changed addressing goes as remove + add_dynamic (netifd drops a live dynamic interface whose config
        # changes): the fold ends at the last add — stock2's one delta write of the new address
        (stock2_iphost("network.host.ipaddr='192.168.7.9'\nnetwork.host.netmask='255.255.255.0'\n") ==
         ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'static', 'ipaddr': ['192.168.7.2'],
                                                   'netmask': '255.255.255.0'}],
                      ['network.interface.omci_host', 'remove', {}],
                      ['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'static', 'ipaddr': ['192.168.7.9'],
                                                   'netmask': '255.255.255.0'}]], {'v': None}),
         True, 'iphost changed: remove then add folds to the new address'),
        # r684 IH3 (OMCID-FIX(ip host dhcp client id)): ours' hex client id (type 0 + the identifier) means stock2's text
        (stock2_iphost("network.host.proto='dhcp'\nnetwork.host.clientid='omci-client-0001'\n") ==
         ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp',
                                                   'clientid': '006f6d63692d636c69656e742d30303031'}]], {'v': None}),
         True, 'iphost client id: hex of the same identifier'),
        (stock2_iphost("network.host.proto='dhcp'\nnetwork.host.clientid='omci-client-0001'\n") ==
         ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp',
                                                   'clientid': '006f6d63692d636c69656e742d30303032'}]], {'v': None}),
         False, 'iphost client id: another identifier'),
        (stock2_iphost("network.host.proto='dhcp'\n") ==
         ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp'}],
                      ['network.interface.omci_host', 'remove', {}]], {'v': None}), False, 'iphost removed vs dhcp'),
        (stock2_iphost('') == ours_iphost([], {'v': None}), True, 'iphost none on both'),
        (stock2_iphost('') == ours_iphost([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp'}]], {'v': None}),
         False, 'iphost ours added, stock2 none'),
        # W1030 F5: nothing of the OLT's addressing outlives ours in netifd
        (dyn_left([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp'}],
                   ['network.interface.omci_host', 'remove', {}]]) == [], True, 'exit: omci_host removed'),
        (dyn_left([['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp'}],
                   ['network', 'add_dynamic', {'name': 'omci_host6', 'proto': 'dhcpv6'}],
                   ['network.interface.omci_host', 'remove', {}]]) == [], False, 'exit: omci_host6 left'),
        (dyn_left([['network.interface.omci_host', 'remove', {}],
                   ['network', 'add_dynamic', {'name': 'omci_host', 'proto': 'dhcp'}]]) == [], False,
         'exit: added after its remove'),
        (expected_tx({'req': req, 'tx': [ans]}, {'tx': [ans]}), False, 'nothing missing'),
        (expected_tx({'req': b'meads b3 dd 1 05\n', 'tx': [ans]}, {'tx': []}), False, 'not an rmr (same words)'),
        (expected_tx({'req': b'rmr b3 de 44\n', 'tx': [ans]}, {'tx': []}), False, 'another TCI'),
        (expected_tx({'req': req, 'tx': ['b3dd040a00ab0001' + '00' * 36]}, {'tx': []}), False, 'not an answer (no AK)'),
        (expected_tx({'req': req, 'tx': [ans]}, {'tx': ['ffff']}), False, 'ours sent another frame'),
        (expected_tx({'req': b'@run build/mips/vlan_injector --type HWTC', 'tx': [ans, 'c0de240a']}, {'tx': []}), True,
         'a client\'s rmr answers'),
        (expected_tx({'req': b'@run build/mips/vlan_injector', 'tx': [ans, 'c0de0e0a']}, {'tx': []}), False,
         'a client step: an AVC (no AK) missing'),
        (expected_io(b'md\n', rd, []), True, 'md reads'),
        (expected_io(b'md\n', rd + ['onu FIO_GPE_TABLE_ENTRY_SET len=32'], []), False, 'a write'),
        (expected_io(b'md\n', rd, rd[:1]), False, 'ours read too'),
        (expected_io(b'meg 2 0\n', rd, []), False, 'not md'),
        (expected_io(b'@run build/mips/omci_pipe md', rd, []), True, 'a client\'s md'),
        (expected_io(b'@run build/mips/omci_pipe meg 2 0', rd, []), False, 'a client\'s meg'),
        (expected_reply({'req': b'@run build/mips/omci_simulate /tmp/x', 'reply': b'#rc 0\nWait until all messages are handled.\n'},
                        {'reply': b'#rc 0\nWait until all messages are handled\n'}), True, 'drain dots'),
        (expected_reply({'req': b'@run build/mips/omci_simulate /tmp/x', 'reply': b'#rc 1\nWait until all messages are handled.\n'},
                        {'reply': b'#rc 0\nWait until all messages are handled\n'}), False, 'another rc'),
        (expected_reply({'req': b'@run build/mips/omci_simulate_sh /tmp/x', 'reply': b'Wait until all messages are handled.'},
                        {'reply': b'Wait until all messages are handled'}), False, 'not omci_simulate'),
        (expected_reply({'req': b'meag 11 257 224\n', 'reply': b'errorcode=-2 active=43 \n'},
                        {'reply': b'errorcode=-2 active=0 \n'}), True, 'meag: stack byte'),
        (expected_reply({'req': b'meag 11 257 224\n', 'reply': b'errorcode=-2 active=43 \n'},
                        {'reply': b'errorcode=-3 active=0 \n'}), False, 'meag: another code'),
        (expected_reply({'req': b'meag 11 257 0\n', 'reply': b'errorcode=0 active=1 \n'},
                        {'reply': b'errorcode=0 active=0 \n'}), False, 'meag: a success differs'),
        (expected_reply({'req': b'meadg 11 257 224\n', 'reply': b'errorcode=-2 active=43 \n'},
                        {'reply': b'errorcode=-2 active=0 \n'}), False, 'meag: another verb'),
        (expected_reply({'req': b'mdx\n', 'reply': b'<mib><me>\t<a values=""/>\n"/>\n</me>\n</mib>'},
                        {'reply': b'<mib><me>\t<a values=""/>\n</me>\n</mib>'}), True, 'mdx: a repeated table close'),
        (expected_reply({'req': b'mdx\n', 'reply': b'<mib><me>\t<a values="0x01"/>\n</me>\n</mib>'},
                        {'reply': b'<mib><me>\t<a values="0x02"/>\n</me>\n</mib>'}), False, 'mdx: another value'),
        (expected_reply({'req': b'meg 2 0\n', 'reply': b'"/>\n"/>\n'}, {'reply': b'"/>\n'}), False, 'mdx rule: not mdx'),
        (expected_reply({'req': b'@run build/mips/omci_pipe mda', 'reply': MDA_S}, {'reply': MDA_O}), True,
         'mda: the clock and the tx level'),
        (expected_reply({'req': b'mda\n', 'reply': MDA_S}, {'reply': MDA_O}), True, 'mda: the pipe request too'),
        (expected_reply({'req': b'@run build/mips/omci_pipe mda', 'reply': MDA_S},
                        {'reply': MDA_O.replace(b'0x0004', b'0x0005')}), False, 'mda: another value differs'),
        (expected_reply({'req': b'@run build/mips/omci_pipe md', 'reply': MDA_S}, {'reply': MDA_O}), False, 'mda rule: not mda'),
        (expected_io(b'@run build/mips/omci_pipe 0 md', rd, []), True, 'a client\'s md with the pipe number 0'),
        (expected_reply({'req': b'cda\n', 'reply': CDA_S}, {'reply': cda_later(CDA_S)}), True, 'cda: the four later lines'),
        (expected_reply({'req': b'cda\n', 'reply': CDA_S}, {'reply': cda_later(CDA_S).replace(b'RWS-O', b'R---O', 1)}), False,
         'cda: another line differs too'),
        (expected_reply({'req': b'cda\n', 'reply': CDA_S}, {'reply': CDA_S + b'x'}), False, 'cda: not the four lines'),
        (expected_reply({'req': b'cdx\n', 'reply': CDX_S}, {'reply': CDX_O}), True, 'cdx: the four later elements'),
        (expected_reply({'req': b'cdx\n', 'reply': CDX_S}, {'reply': CDX_O.replace(b'pos="9"', b'pos="8"')}), False,
         'cdx: a later element changed'),
        (expected_reply({'req': b'quit\n', 'reply': None}, {'reply': b''}), True, 'quit: answered empty before the end'),
        (expected_reply({'req': b'quit\n', 'reply': None}, {'reply': b'x'}), False, 'quit: a reply with text'),
        (expected_reply({'req': b'mdx\n', 'reply': MDX_S}, {'reply': MDX_O}), True, 'mdx: close + clock + tx level'),
        (expected_reply({'req': b'mdx\n', 'reply': MDX_S}, {'reply': MDX_O.replace(b'0x0040', b'0x0041')}), False,
         'mdx: another value'),
        (expected_io(b'@run build/mips/vlan_injector --type HWTC', rd + wr, wr), True, 'vlan_injector: md\'s extra reads'),
        (expected_io(b'@run build/mips/vlan_injector --type HWTC', rd + wr, wr[:1]), False, 'vlan_injector: a write missing'),
        (expected_io(b'@run build/mips/vlan_injector --type HWTC', rd + wr, wr + rd[:1] + rd[:1]), False,
         'vlan_injector: ours reads more'),
        (expected_io(b'@run build/mips/omci_simulate /tmp/x', rd + wr, wr), False, 'another client'),
        (expected_io_msc(msc, {'reply': b'errorcode=-11\n'}, mst, []), True, 'msc: garbage-index LAN port rows'),
        (expected_io_msc(msc, {'reply': b'errorcode=-11\n'}, [mst[0], mst[1].replace('00006030', '00000001')], []), False,
         'msc: a SET at LAN port 1'),
        (expected_io_msc(msc, {'reply': b'errorcode=-11\n'}, mst, mst[:1]), False, 'msc: ours read too'),
        (expected_io_msc(dict(msc, req=b'mec 311 5 0\n'), {'reply': b'errorcode=-11\n'}, mst, []), False, 'msc: another class'),
        (expected_io_msc(dict(msc, reply=b'errorcode=0\n'), {'reply': b'errorcode=0\n'}, mst, []), False,
         'msc: the create succeeded'),
        (expected_io_msc(msc, {'reply': b'errorcode=-11\n'}, mst + ['onu FIO_GPE_TABLE_ENTRY_SET len=48 in=0000004400000001'],
                         []), False, 'msc: another table'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4', 'onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), True,
         'teardown: the host link kept (no port-0 clear) and enabled at exit'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4'] + TD_PAIR + ['onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: ours clears the host link\'s port as stock2 does (OMCID-FIX(host link kept) lost)'),
        (expected_teardown(['onu FIO_A len=4', 'onu FIO_B len=4'], ['onu FIO_A len=4', 'onu FIO_B len=4',
                                                                    'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: stock2 without its port-0 clear (not the stream this rule describes)'),
        (expected_teardown(['onu FIO_A len=4'], ['onu FIO_LAN_PORT_ENABLE len=4 in=00000000', 'onu FIO_A len=4']), False,
         'teardown: the enable not last'),
        (expected_teardown(['onu FIO_A len=4'], ['onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: another call differs too'),
        (expected_teardown(['onu FIO_A len=4'], ['onu FIO_A len=4', 'onu FIO_LAN_PORT_DISABLE len=4 in=00000000']), False,
         'teardown: another extra call'),
        # W1035 (W1042 F1): ours keeps the host link's GPE row valid too — W1023's ours (the valid RMW still made) now fails
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4'] + TD_PAIR[:2] + ['onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']),
         False, 'teardown: ours still makes the host link\'s row invalid (W1023\'s half of the fix only)'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR[2:] + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4', 'onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: stock2 without the row clear before its port-0 pair (not the block this rule describes)'),
        # W1035 OMCID-FIX(lct punt kept): stock2's ME 83 shutdown ends with the four calls clearing lct0's punt; ours lacks them
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + LCT_TD + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4', 'onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), True,
         'teardown: the LCT punt kept (no profile 1 clear) + the host link'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + LCT_TD + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4'] + LCT_TD + ['onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: ours clears lct0\'s punt as stock2 does (OMCID-FIX(lct punt kept) lost)'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + LCT_TD[:2] + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4', 'onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: stock2 with half the LCT clear (not the shape this rule describes)'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + LCT_TD + LCT_TD + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4', 'onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']), False,
         'teardown: the LCT clear twice'),
        (expected_teardown(['onu FIO_A len=4'] + TD_PAIR + LCT_TD + ['onu FIO_B len=4'],
                           ['onu FIO_A len=4', 'onu FIO_C len=4', 'onu FIO_B len=4', 'onu FIO_LAN_PORT_ENABLE len=4 in=00000000']),
         False, 'teardown: the LCT rule and an undeclared call on ours'),
    ]
    # W1135 READOUT: ONU-G 10-12 / ME 310 attr 6 in ours's read-out, nothing else
    blk = lambda i, name, val: b'%2d %s 1b UINT R----------\n   %s\n' % (i, name, val) + SEP79
    meg_s = b'Class ID    = 256 (ONU-G)\n' + SEP79 + blk(8, b'ONU survival time', b'0x00 (0)') + b'R - Readable\n'
    meg_o = (b'Class ID    = 256 (ONU-G)\n' + SEP79 + blk(8, b'ONU survival time', b'0x00 (0)') +
             blk(9, b'Logical ONU ID', b'0x00') + blk(10, b'Logical password', b'0x00') +
             blk(11, b'Credentials status', b'0x00 (0)') + b'R - Readable\n')
    xml_s = (b'<me class_id="310" name="x" instance_id="1" upload="yes" alarms="">\n'
             b'\t<attribute name="Max simultaneous groups" size="2" pos="2" type="UINT"  r="x" values="0x0000"/>\n</me>\n')
    xml_o = (b'<me class_id="310" name="x" instance_id="1" upload="yes" alarms="">\n'
             b'\t<attribute name="Max simultaneous groups" size="2" pos="2" type="UINT"  r="x" values="0x0000"/>\n'
             b'\t<attribute name="Service package table" size="20" pos="5" type="TBL"  r="x" values=""/>\n</me>\n')
    cases += [
        (expected_reply({'req': b'meadg 256 0 10\n', 'reply': b'errorcode=-14\n'},
                        {'reply': b'errorcode=0 attr_data=00 00 \n'}), True, 'readout: meadg 256 0 10 -14 vs a value'),
        (expected_reply({'req': b'meadg 256 0 13\n', 'reply': b'errorcode=-14\n'},
                        {'reply': b'errorcode=0 attr_data=00 \n'}), False, 'readout: attr 13 is not opened'),
        (expected_reply({'req': b'meadg 310 1 7\n', 'reply': b'errorcode=-14\n'},
                        {'reply': b'errorcode=0 attr_data=00 \n'}), False, 'readout: ME 310 attr 7 is not opened'),
        (expected_reply({'req': b'meg 256 0\n', 'reply': meg_s}, {'reply': meg_o}), True, 'readout: meg 256 0 with 10-12'),
        (expected_reply({'req': b'meg 256 0\n', 'reply': meg_s}, {'reply': meg_o.replace(b'survival time 1b', b'survival time 2b')}),
         False, 'readout: another line differs too'),
        (expected_reply({'req': b'meg 2 0\n', 'reply': meg_s.replace(b'= 256', b'= 2  ')},
                        {'reply': meg_o.replace(b'= 256', b'= 2  ')}), False, 'readout: the blocks in another class'),
        (expected_reply({'req': b'mdx\n', 'reply': xml_s}, {'reply': xml_o}), True, 'readout: mdx 310 with attr 6'),
        (expected_reply({'req': b'mdx\n', 'reply': xml_s}, {'reply': xml_o.replace(b'pos="5"', b'pos="6"')}), False,
         'readout: mdx 310 with attr 7 (pos 6)'),
    ]
    bad = [n for got, want, n in cases if got != want]
    for n in bad:
        print('cli_xdiff selftest: FAIL %s' % n)
    print('cli_xdiff selftest: %d of %d cases right' % (len(cases) - len(bad), len(cases)))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--script', default='')
    ap.add_argument('--selftest', action='store_true', help='the expected-difference classifiers on known answers')
    ap.add_argument('--ours', default='')
    ap.add_argument('--golden-out', default='')
    ap.add_argument('--golden', default='')
    ap.add_argument('--stock2', default=os.path.join(ROOT_REPO, 'unpacked/stock2/rootfs'))
    ap.add_argument('--cc', default=os.path.join(ROOT_REPO, 'openwrt-build/openwrt/staging_dir/'
                                                 'toolchain-mips_24kc_gcc-15.3.0_musl/bin/mips-openwrt-linux-gcc'))
    ap.add_argument('--mib', default=ox.DEFAULT_MIB)
    ap.add_argument('--no-lct', action='store_true')
    ap.add_argument('--ioctl', action='store_true')
    ap.add_argument('--teardown', action='store_true')
    ap.add_argument('--show-state', action='store_true', help='print each step\'s UCI delta and netifd calls (ours)')
    ap.add_argument('--abi-dir', default=os.path.join(ROOT_REPO, 'port_scoping', 'oracle_751'))
    ap.add_argument('--work', default='')
    ap.add_argument('--json', default='')
    ap.add_argument('--recording', default='', help='feed this recorded OLT session first, then run the script')
    ap.add_argument('--snapshot', default='', help="the recording's MIB snapshot (default: beside it)")
    ap.add_argument('--ext-vlan-state', action='store_true', help='the fake driver keeps the ext-VLAN entries (opt-in; '
                    'without it every ME 171 after the first fails on a harness artefact - omcidev_core.h EXT-VLAN STATE)')
    x = ap.parse_args()
    if x.selftest:
        return selftest()
    if not x.script:
        ap.error('--script is required')
    if not os.path.isfile(os.path.join(x.stock2, ox.OMCID)):
        broken('no stock2 omcid under %s' % x.stock2)
    if x.ours:
        ox.check_ours_elf(x.ours)
    a = types.SimpleNamespace(stock2=x.stock2, debug_level=3, mib=x.mib, lct=not x.no_lct, ours_argv='stock2', strace=False,
                              start_timeout=120.0, frame_timeout=20.0, noreply_wait=3.0, max_silent=3, settle=SENT,
                              quiet=4.0, omcc=160)   # omcc: omcid_exec_diff.session's -o (its default, 160) since 2026-10-15
    a.ext_vlan_state = x.ext_vlan_state
    steps = parse_script(x.script)
    work = os.path.realpath(x.work) if x.work else tempfile.mkdtemp(prefix='clixd.', dir='/tmp')
    os.makedirs(work, exist_ok=True)
    if x.recording:
        if not os.path.isfile(x.recording):
            broken('recording not found: %s' % x.recording)
        a.recording, a.snapshot, a.no_snapshot, a.host_cc = x.recording, x.snapshot, False, 'gcc'
        a.model = os.path.join(HERE, '..', 'me_desc', 'omcid751_me.json')
        a.trace_dec = os.path.join(HERE, '..', '..', 'trace', 'trace_dec.c')
        a.selftest_rc2, a.start, a.feed, a.readback, a.mibcompare, a.then_reset, a.max_frames = '', 'auto', 'all', False, \
            False, False, 0
        a.frame_quiet, a.action_timeout, a.term_timeout = 0.3, 30000, 30.0
        ox.ME_MODEL = a.model
        ox.TT = ox.TraceTable(a.trace_dec)
        recs = ox.parse_recording(x.recording)
        a.frames, skipped, _meta = ox.frames_from_encoder(a, recs, work)
        if not a.frames:
            broken('no feedable request in %s (%s)' % (x.recording, skipped))
        print('feed: %d frame(s) of %s before the script%s' % (len(a.frames), x.recording,
                                                               ' (stopped: %s)' % skipped if skipped else ''))
    build = ox.Build(x.cc, os.path.join(work, 'build'))
    res = {}
    if not (x.ours and x.golden):
        res['stock2'] = run_side(a, build, work, steps, None)
        if x.golden_out:
            write_golden(x.golden_out, res['stock2']['steps'])
            print('golden written: %s' % x.golden_out)
    if x.ours:
        res['ours'] = run_side(a, build, work, steps, x.ours)
    fails, compared, expected = [], 0, 0
    if x.ours:
        if x.golden:
            ref = [{'req': r, 'reply': rep, 'tx': tx} for r, rep, tx in read_golden(x.golden)]
            mine = [s for s in res['ours']['steps'] if s['kind'] == 'pipe']
        else:
            ref = res['stock2']['steps']
            mine = res['ours']['steps']
        abi = ox.load_abi(x.abi_dir) if (x.ioctl or x.teardown) else None
        if len(ref) != len(mine):
            fails.append('step count %d vs %d' % (len(ref), len(mine)))
        dyn = {'v': None}                                  # ours' omci_host, folded step by step (OMCID-FIX(ip host via netifd))
        for s, o in zip(ref, mine):
            if s['req'] != o['req']:
                fails.append('script mismatch %r vs %r' % (s['req'], o['req']))
                break
            compared += 1
            what, known = [], []
            if s['reply'] != o['reply']:
                (known if expected_reply(s, o) else what).append('reply')
            if s['tx'] != o['tx']:
                (known if expected_tx(s, o) else what).append('tx')
            msclan = False
            if x.ioctl and 'io' in s and norm_io(s['io'], abi) != norm_io(o['io'], abi):
                a_io, b_io = norm_io(s['io'], abi), norm_io(o['io'], abi)
                msclan = expected_io_msc(s, o, a_io, b_io)
                # a `quit` step's calls ARE the shutdown: the teardown rule (OMCID-FIX(host link at exit))
                quitio = quit_step(s['req']) and expected_teardown(a_io, b_io)
                (known if expected_io(s['req'], a_io, b_io) or msclan or quitio else what).append('ioctl')
            # the libuci / libubus step (2026-10-14): the /tmp/.uci/network delta after the step and the netifd calls it
            # caused (live runs only: a golden file carries neither)
            iph_same = False
            if 'uci' in s and 'uci' in o:
                ours_now = ours_iphost(o.get('netifd'), dyn)
                # ours writes NO UCI at all, and its omci_host means what stock2's network.host delta means
                iph_same = o['uci'] == '' and ours_now == stock2_iphost(s['uci'])
            if 'uci' in s and 'uci' in o and s['uci'] != o['uci']:
                (known if iph_same else what).append('uci')
            if 'netifd' in s and 'netifd' in o and s['netifd'] != o['netifd']:
                (known if iph_same else what).append('netifd')
            tag = ' [%s]' % s.get('label') if s.get('label') else ''
            if known:
                expected += 1
                why = {'uci': 'OMCID-FIX(ip host via netifd): ours stages no UCI; its omci_host = stock2\'s network.host delta',
                       'netifd': 'OMCID-FIX(ip host via netifd): add_dynamic / remove of omci_host for stock2\'s ifup',
                       'tx': 'K40: omcid holds an rmr injection answer (OMCID-FIX(rmr injection answers held); '
                             'lib_hook\'s K40 until N2.4)',
                       'ioctl': 'OMCID-FIX(msc lan uninit)' if msclan else
                                'the shutdown: OMCID-FIX(host link kept) + (lct punt kept) + (host link at exit)'
                                if quit_step(s['req']) else
                                'OMCID-FIX(md no getter reads)',
                       'reply': 'READOUT: one validity rule, ONU-G 10-12 / ME 310 attr 6 in the read-out (W1135)'
                                if expected_readout(s, o) else
                                'OMCID-FIX(meag active uninit)' if expected_meag(s, o) else
                                'QUIT: `cli` answers before the loop ends (W914)' if quit_step(s['req']) else
                                'OMCID-FIX(mdx table close) (+ the MDA values: SysUpTime, a clock; OMCID-FIX(tx level no power))'
                                if mdx_step(s['req']) else
                                'MDA: SysUpTime (a clock) + OMCID-FIX(tx level no power)' if mda_step(s['req']) else
                                'CDALATER: TASKS #629 / #736, four later-G.988 attributes' if _verb(s['req']) in
                                ('cda', 'class_dump_all', 'cdx', 'class_dump_xml') else
                                'ASYNC: stock2 queued the frames (drain dots)'}
                print('EXPECTED %r%s (%s)' % (s['req'], tag, '; '.join('%s: %s' % (k, why[k]) for k in known)))
            if what:
                fails.append('%r%s: %s' % (s['req'], tag, '+'.join(what)))
                print('DIFF %r%s (%s)' % (s['req'], tag, ', '.join(what)))
                if 'reply' in what:
                    import difflib
                    for l in difflib.unified_diff((s['reply'] or b'<none>').decode('latin-1').splitlines(),
                                                  (o['reply'] or b'<none>').decode('latin-1').splitlines(),
                                                  'stock2', 'ours', lineterm='', n=1):
                        print('    ' + l)
                    if s['reply'] and o['reply'] and s['reply'].rstrip(b'\n') == o['reply'].rstrip(b'\n'):
                        print('    (trailing newlines differ: %r vs %r)' % (s['reply'][-3:], o['reply'][-3:]))
                if 'tx' in what:
                    print('    tx stock2 %s' % s['tx'])
                    print('    tx ours   %s' % o['tx'])
                if 'ioctl' in what:
                    print('    ioctl stock2 %s' % norm_io(s['io'], abi)[:12])
                    print('    ioctl ours   %s' % norm_io(o['io'], abi)[:12])
                if 'uci' in what:
                    import difflib
                    for l in difflib.unified_diff(s['uci'].splitlines(), o['uci'].splitlines(), 'stock2 /tmp/.uci/network',
                                                  'ours /tmp/.uci/network', lineterm='', n=1):
                        print('    ' + l)
                if 'netifd' in what:
                    print('    netifd stock2 %s' % s['netifd'])
                    print('    netifd ours   %s' % o['netifd'])
            elif not known:
                print('same %r%s' % (s['req'], tag))
            if x.show_state and ('uci' in s or 'netifd' in s):
                print('    state: uci %r netifd %s' % (o.get('uci', ''), o.get('netifd')))
        # OMCID-FIX(ip host via netifd): whatever the OLT left in netifd, ours' exit takes it back
        left = dyn_left(res['ours'].get('netifd_all'))
        print('netifd at exit: ours removed %s; left %s' % (
            [c[0] for c in res['ours'].get('teardown_netifd') or [] if c[1] == 'remove'] or 'nothing', left or 'nothing'))
        if left:
            fails.append('netifd at exit: %s left in netifd' % ', '.join(left))
        if x.teardown and not x.golden:
            ts, to = norm_io(res['stock2']['teardown'], abi), norm_io(res['ours']['teardown'], abi)
            print('teardown: stock2 %d driver calls, ours %d; exit stock2 %s ours %s'
                  % (len(ts), len(to), res['stock2']['exit'], res['ours']['exit']))
            if ts != to and expected_teardown(ts, to):
                print('EXPECTED teardown: ours keeps port 0 on (OMCID-FIX(host link kept)) and lct0\'s punt (OMCID-FIX(lct punt kept)), '
                      'and ends with %s (OMCID-FIX(host link at exit))' % to[-1])
            elif ts != to:
                import difflib
                fails.append('teardown')
                for l in list(difflib.unified_diff(ts, to, 'stock2', 'ours', lineterm='', n=0))[:60]:
                    print('    ' + l)
        if compared == 0:
            broken('nothing compared')
    else:
        for s in res['stock2']['steps']:
            print('=== %r' % s['req'])
            print((s['reply'] or b'<none>').decode('latin-1'))
            if s['tx']:
                print('    tx %s' % s['tx'])
            if s.get('netifd'):
                print('    netifd %s' % s['netifd'])
            if 'uci' in s:
                print('    /tmp/.uci/network %r' % s['uci'])
    if x.json:
        def enc(v):
            return v.decode('latin-1') if isinstance(v, bytes) else v
        json.dump({k: {'exit': v['exit'], 'steps': [{kk: enc(vv) for kk, vv in s.items()} for s in v['steps']],
                       'teardown': v['teardown']} for k, v in res.items()}, open(x.json, 'w'), indent=1)
    if not x.work:
        shutil.rmtree(work, ignore_errors=True)
    if x.ours:
        print('cli_xdiff: %d steps compared, %d differ%s%s' % (compared, len(fails),
                                                              ' (+ %d EXPECTED, named above)' % expected if expected else '',
                                                              (': ' + '; '.join(fails[:20])) if fails else ''))
        return 1 if fails else 0
    return 0


if __name__ == '__main__':
    sys.exit(main())
