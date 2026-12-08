#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""uboot_hook_test.py — files/95_uboot_sf_fast (W735 + W1453 BD: the uci-defaults script that runs `config_onu uboot_defaults fast` — the 100 MHz
kernel read and the 1 s key wait, one env batch — ONCE per image),
SOURCED in a subshell exactly as OpenWrt's /etc/init.d/boot uci_apply_defaults does (`( . ./FILE ) && applied="$applied FILE"`,
then `rm -f $applied`), with $IPKG_INSTROOT pointing at a fake root (the script prefixes every path with it; it is empty on the
unit). config_onu is a stub that records its argv and answers a chosen rc and line.

Cases: flash boot (/proc/mounts has /rom) and config_onu rc 0 / 1 / 2 / 3: called ONCE with `uboot_defaults fast`, one kernel-log line
through the shared log helper (--say, /lib/functions/omng_say.sh; no /dev/log socket: before logd) — `<13>` user.notice (rc 0-1)
or `<12>` user.warning (rc 2-3) — carrying rc and config_onu's last line, and the script is APPLIED (status 0 = deleted, never re-run
at the next boot) · RAM boot (no /rom): config_onu never called, no log line, applied. (W908, W911 item 5: the hook's
`[ -x config_onu ]` presence guard went — config_onu ships in the same package, D1 — and with it the no-config_onu case.)
Plus: the file is executable by all (git mode 100755; the package installs it 0755) and sorts after 30_uboot-envtools (which writes /etc/fw_env.config on a first boot) in the C locale.
usage: uboot_hook_test.py --hook <files/95_uboot_sf_fast> --say <src/common/files/omng_say.sh> --work <abs dir ending in /build/scratch/config_onu_uboot_hook>
rc 0 all PASS · 1 a FAIL · 2 BROKEN (no sh, the work dir refused)
"""
import argparse, os, re, shutil, stat, subprocess, sys

STUB = """#!/bin/sh
echo "$@" >> "$IPKG_INSTROOT/argv.log"
echo "first line"
echo "%s"
exit %d
"""


def run(work, hook, say, flash, rc, line, stub=True):
    R = os.path.join(work, "root")
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("proc", "dev", "usr/sbin", "usr/libexec/omci-ng", "etc/uci-defaults", "lib/functions"):
        os.makedirs(os.path.join(R, d))
    shutil.copy(say, os.path.join(R, "lib/functions/omng_say.sh"))
    open(os.path.join(R, "proc/mounts"), "w").write(
        "rootfs / rootfs rw 0 0\n" + ("/dev/root /rom erofs ro,relatime 0 0\noverlayfs:/overlay / overlay rw 0 0\n" if flash else ""))
    open(os.path.join(R, "dev/kmsg"), "w").close()
    if stub:
        p = os.path.join(R, "usr/sbin/config_onu")
        open(p, "w").write(STUB % (line, rc))
        os.chmod(p, 0o755)
    shutil.copy(hook, os.path.join(R, "etc/uci-defaults/95_uboot_sf_fast"))
    sh = ('cd "$IPKG_INSTROOT/etc/uci-defaults"; applied=""; for file in $(ls); do ( . "./$(basename $file)" ) && '
          'applied="$applied $file"; done; rm -f $applied')
    p = subprocess.run(["sh", "-c", sh], env=dict(os.environ, IPKG_INSTROOT=R), capture_output=True, text=True, timeout=30)
    argv = open(os.path.join(R, "argv.log")).read().splitlines() if os.path.exists(os.path.join(R, "argv.log")) else []
    kmsg = open(os.path.join(R, "dev/kmsg")).read().splitlines()
    applied = not os.path.exists(os.path.join(R, "etc/uci-defaults/95_uboot_sf_fast"))
    return p, argv, kmsg, applied


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--hook", required=True)
    ap.add_argument("--say", required=True)
    ap.add_argument("--work", required=True)
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    if not work.endswith("/build/scratch/config_onu_uboot_hook"):
        print("uboot_hook_test: refusing work dir %r" % work)
        return 2
    if not shutil.which("sh") or not os.path.isfile(a.hook) or not os.path.isfile(a.say):
        print("uboot_hook_test: BROKEN PROBE (no sh, no hook or no log helper)")
        return 2
    os.makedirs(work, exist_ok=True)
    fails = 0

    def report(name, why):
        nonlocal fails
        fails += bool(why)
        print("%-22s %s %s" % (name, "FAIL" if why else "PASS", "; ".join(why)))

    why = []
    mode = stat.S_IMODE(os.stat(a.hook).st_mode)      # the checkout's umask decides group/other write; the package installs 0755
    if mode & 0o555 != 0o555:
        why.append("mode %o: not executable by all (git must record 100755)" % mode)
    names = sorted(["30_uboot-envtools", os.path.basename(a.hook)])
    if names[-1] != os.path.basename(a.hook):
        why.append("sorts before 30_uboot-envtools")
    report("file", why)
    for rc, line, lvl in ((0, "written kernel0_from_sf, kernel1_from_sf, bootdelay", 13),
                          (1, "nothing (bootdelay=5 kept: only the stock 3 becomes 1)", 13),
                          (2, "refused: boot_image0 is not the stock script: not rewritten", 12),
                          (3, "failed: the U-Boot environment was not written (error -5)", 12)):
        p, argv, kmsg, applied = run(work, a.hook, a.say, True, rc, line)
        why = []
        if argv != ["uboot_defaults fast"]:
            why.append("config_onu argv %r" % argv)
        if kmsg != ["<%d>uboot_sf: rc=%d %s" % (lvl, rc, line)]:
            why.append("kmsg %r" % kmsg)
        if not applied:
            why.append("the script was kept (it would run again at every boot)")
        report("flash_rc%d" % rc, why)
    p, argv, kmsg, applied = run(work, a.hook, a.say, False, 0, "written")
    report("ram_boot", [w for w in ("config_onu called: %r" % argv if argv else "", "kmsg %r" % kmsg if kmsg else "",
                                    "" if applied else "kept") if w])
    shutil.rmtree(work, ignore_errors=True)
    print("uboot_hook_test: %d FAIL" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
