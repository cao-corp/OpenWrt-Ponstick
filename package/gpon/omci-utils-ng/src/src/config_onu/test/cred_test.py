#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cred_test.py — W523: the unit's credentials survive every config_onu verb and every env-writing sfp_i2c verb, end to end.

The W523 incident (bench, r569 RAM clone on the spare, 2026-09-26, DATA from the orchestrator): `uci set gpon.onu.omci_loid=
BENCHLOID01; uci commit gpon; /etc/init.d/config_onu reload` logged `Setting LOID: BENCHLOID01.`, then sfp_i2c's two env
writes (set-string 9, get-gpon-sn: nPassword,omci_loid,omci_lpwd), and afterwards `nPassword` was gone from both env
copies; the LOID clear that followed did the same. ident_test.py could not see it: it stands argrec in for sfp_i2c, so no
env write ever happened. Here the REAL programs run together — build/mips/config_onu (the shipped build, as `make
release` compiles it) spawning build/mips/sfp_i2c.sbx (sfp_i2c's sandbox build: the same code, W472's fake
EEPROM device linked in, MTD switch 0) — in a user-namespace chroot under qemu (binfmt), with a FILE-backed synthetic
redundant env (mkenv_ng.py: fake values only), the fake EEPROM state at /cfg/w472/state, omcidstub for omcid.sh, argrec
for /bin/ubus (TASKS #620: config_onu hands a Save & Apply over to omcid with `ubus call omcid reload`; recorded, answered
0) and a fake /proc with a running omcid whose status document declares the reload interface.

Scenarios (each a sequence on one root; after EVERY step the env is read back):
  bench_loid_set_clear   the orchestrator's sequence exactly: a spare-like unit (stored A2 in PLOAM-password mode with a
                         zero password field, env nPassword = ten "0x00"), reload with omci_loid=BENCHLOID01, then reload
                         with it deleted. nPassword / nSerial / goi_config / ethaddr byte-identical throughout; omci_loid
                         = BENCHLOID01 after the set, absent after the clear. (Pre-W523: nPassword deleted at step 1.)
  boot_after_loid        the same LOID reaching the EEPROM at the NEXT BOOT: S60 `config_onu init` against an UNLOADED
                         EEPROM, then S61's `sfp_i2c -g` (onu.sh ploam_config). Same invariants.
  <u>_verb_<v>           every config_onu verb on a loaded unit, then `sfp_i2c -g` (the next boot's S61), and
  <u>_sfp_<v>            every env-writing sfp_i2c verb (-s for each index 0..11, -d yes), then `sfp_i2c -g`, each on
                         two consistent units u: "pw" (stored A2 in PLOAM-password mode) and "loid" (LOID mode, with an
                         env nPassword as well — the unit the W523 bug hit at every -g):
                         the four protected variables are never ABSENT after any step, and byte-identical unless the
                         step's purpose is that variable (-i8: nSerial; -i11: nPassword; factoryreset: both — see ALLOW);
                         omci_loid / omci_lpwd byte-identical unless the step's purpose is the LOID or the auth mode
                         (-i9, -i10, -i11, factoryreset — stock's one-auth-mode rule, IMPL_SFP_I2C §3 S19).

  ploam_*                the PLOAM password's Text / Hex notation end to end (gpon.onu.ploam_password_fmt; co_pure.h): a text
                         with spaces and shell characters, a text with a space at either end, a hex value with 0x00 inside
                         (the `-X` path: an argv string ends at its first 0x00), Nokia's short "0x" hex (zero-padded, W863;
                         read back as 20 digits, or as text when printable), the vendor default, an invalid value (nothing
                         written); the reload writes exactly those 10 bytes into nPassword (ten 0xHH tokens — W922: config_onu's
                         anchors_persist; `sfp_i2c -g`'s mirror until then), `sfp_i2c -g` then writes nothing, and
                         `config_onu load` must read them back into the same notation. ploam_rt_<n>: seeded-random 10-byte
                         values, env -> load -> reload -> env BYTE-IDENTICAL (the nPassword text itself); sfp_i2c's own `-i11`
                         in between changes the EEPROM image only (W922: the anchor is config_onu's). ploam_sfp_*:
                         sfp_i2c's own `-X` (set — the EEPROM image, never the env —, refused: odd, too long, index 8, with -s,
                         without -i — exit codes and nothing written).

  w922_*                 TASKS #657 D2 step 2 (W922): config_onu is the ONE writer of the four env anchors (nSerial, nPassword,
                         omci_loid, omci_lpwd), from /etc/config/gpon, at `init` and `reload`: written when the configured value
                         differs (and only then — a second init writes nothing), a LOID kept beside a PLOAM password (the A2
                         image's single auth mode made -g delete it at every boot), a removed credential written as -g's mirror of
                         the cleared image left it, a blank one left alone (an ISP's password that lives only in the env);
                         `sfp_i2c -g` writes nothing whatever the stored image holds; (step 3) the EEPROM serial is a VIEW of the
                         configuration (a Save & Apply writes it when the STORED image's differs, never compared with the env), and
                         a HOST write of the identity fields — `config_onu host_identity <fields>`, what the EEPROM daemon runs
                         after storing the image — becomes the configuration and is applied by procd's config.change event (rpcd's
                         own), whose `reload` then writes the anchors; a field the module cannot use, or already configured, is
                         not taken (no event).

  live_*                 TASKS #465 Phase 2, moved by TASKS #620: a Save & Apply that changes the GPON serial / PLOAM
                         password, run by config_onu.sbx (--sbx: its typed driver calls would hit a file model at
                         /cfg/onu.ioctl.<id>) with the REAL sfp_i2c: -i8 / -i11 write the EEPROM, -g mirrors it into the env
                         (the next boot's values), and config_onu hands the set to omcid — ONE `ubus call omcid reload` with
                         "credentials":true (omcid sets them inside its in-process re-registration: src/omcid, t_rereg_cred).
                         config_onu itself no longer touches the driver: the model keeps its bytes, no `onules`, no
                         serial / password SET (its read-only serial GET stays: "the driver answers", else no -g). A
                         re-save of the same password in the other notation writes nothing and still hands the credentials
                         over — omcid compares them with the driver's and sets nothing (omcid_test t_rereg_cred).

  cred_test.py --co <config_onu> --sbx <config_onu.sbx> --sfp <sfp_i2c.sbx> --omcidstub <co_omcidstub> --argrec <co_argrec>
               --src <src/config_onu>
               --work <abs dir ending in /build/scratch/config_onu_cred> [--only RE] [--keep]
  (each scenario on its own <work>/root/<name>, scenarios in parallel under tools/test_slots.py's pool — TASKS #512;
   --keep keeps those roots; OMNG_TEST_SLOTS=1 runs them one by one in order)
  loaded_unit_takes_save_path / unloaded_unit_takes_patch_path   the CONTROL of the fixture (W1311): a "loaded" unit is one
                         sfp_i2c reads as loaded — the driver's per-bank flag, fakedev's loaded.bin, set here as `-d yes`'s load
                         sets it — so its -s stores the image read from the EEPROM; an unloaded one patches the stored image

rc 0 all PASS · 1 a FAIL · 2 BROKEN PROBE (a program did not run, the control saw no env write, or the fixture's load state is
not the one sfp_i2c reads)
"""
import argparse, os, random, re, shutil, struct, subprocess, sys, time, zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ident_test as it  # noqa: E402  (sfp_encode, uci_file, uci_show, omcid_doc, a2_image, run_verb, DEFAULT, RELOAD*)
import test_slots  # noqa: E402  (on the path ident_test set: omci-utils-ng/tools)

PROTECTED = ("nPassword", "nSerial", "goi_config", "ethaddr")
LOIDVARS = ("omci_loid", "omci_lpwd")
ZERO_PW = " ".join(["0x00"] * 10)                     # the spare's shape (49 characters), a fake value
ABC_PW = "0x41 0x42 0x43 0x44 0x45 0x46 0x47 0x48 0x49 0x4a"   # mkenv_ng's default nPassword ("ABCDEFGHIJ")
INST = 0x3D0                                          # struct sfp_i2c_instance (fakedev.c): data[] at offset 1
# W862: the A2 bytes the unit itself rewrites (sfp_img.c sfp_a2_volatile) and two run-time snapshots of them (DDM words,
# flags, the daemon-start bytes) — what a running unit's EEPROM holds between two Save & Applies
A2_VOLATILE = set(range(96, 106)) | {110, 111, 112, 113, 116, 117, 126, 127}
DDM_A = [(96, bytes.fromhex("2b8080e8138800960b40")), (110, bytes.fromhex("0100c000")), (116, bytes.fromhex("4000")),
         (126, bytes.fromhex("0070"))]
DDM_B = [(96, bytes.fromhex("2c1080e7138900970b41")), (110, bytes.fromhex("01000000")), (116, bytes.fromhex("0000")),
         (126, bytes.fromhex("0000"))]


def a2_img(pw=b"", sn=b"HWTC" + bytes.fromhex("12345678"), mode=2):
    img = bytearray(it.a2_image())
    img[191:227] = pw.ljust(36, b"\0")[:36]          # the password / LOID / LOID password fields
    img[232] = mode
    img[233:241] = sn
    return bytes(img)


def a0_img():
    img = bytearray(640)
    img[0:20] = bytes([3, 4, 1]) + b"\x00" * 3 + b"\x80" + bytes(13)     # a loaded-looking header (never all zero)
    img[20:36] = b"FAKEVENDOR".ljust(16, b" ")
    # the A0 vendor serial: a GPON serial in the 16-hex-digit notation ("FAKE" + 00000001), as a unit may hold it (W1036: the
    # factory serial config_onu writes back is THE env form, co_sn_config's FAKE00000001)
    img[68:84] = b"46414B4500000001"
    return bytes(img)


def a2_stored(env):
    """the stored A2 image (env sfp_a2_info) as bytes, or None (the lenient decode the property checks need)"""
    import base64
    v = env.get("sfp_a2_info")
    if not v or "@" not in v:
        return None
    try:
        return base64.b64decode(v[v.index("@"):].replace("@====@", "").replace("@", ""))
    except Exception:
        return None


def parse_env(path):
    d = open(path, "rb").read()
    best = None
    for base in (0, 0x40000):
        crc = struct.unpack(">I", d[base:base + 4])[0]
        body = d[base + 5:base + 0x10000]
        if zlib.crc32(body) & 0xffffffff != crc:
            continue
        flag = d[base + 4]
        if best is None or (((flag - best[0]) & 0xff) < 0x80 and flag != best[0]):
            best = (flag, body)
    if best is None:
        return None
    kv = {}
    for e in best[1].split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k:
            kv[k] = v
    return kv


def build_root(R, a, sc):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc/config", "etc/init.d", "dev", "proc", "tmp", "var/lock", "var/run/omci-ng", "cfg/w472/state",
              "cfg/w472/canned", "usr/sbin", "usr/libexec/omci-ng", "bin"):
        os.makedirs(os.path.join(R, d))
    co = a.envtest if sc.get("envtest") else a.sbx if sc.get("sbx") else a.co
    for src, dst in ((co, "usr/sbin/config_onu"), (a.sfp, "usr/sbin/sfp_i2c"),
                     (a.omcidstub, "etc/init.d/omcid.sh"), (a.argrec, "bin/ubus")):
        shutil.copy(src, os.path.join(R, dst))
        os.chmod(os.path.join(R, dst), 0o755)
    for f in ("dev/null", "dev/sfp_eeprom0", "dev/sfp_eeprom1"):
        open(os.path.join(R, f), "w").close()
    open(os.path.join(R, "proc/mtd"), "w").write(
        'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n')
    os.makedirs(os.path.join(R, "proc/7777"))
    os.symlink(it.OMCID, os.path.join(R, "proc/7777/exe"))
    a2, a0 = sc.get("a2", a2_img()), a0_img()
    a2text = it.sfp_encode("sfp_a2_info", a2)
    if sc.get("a2_uuencode"):                       # W862: the same image as `uuencode -m sfp_a2_info | tr '\n' '@'` writes it
        a2text = a2text.replace("begin-base64 644 sfp_a2_info @", "begin-base64 644 sfp_a2_info@", 1)
    envargs = list(sc.get("envx", [])) + ["sfp_a2_info=" + a2text,
                                          "sfp_a0_low_128=" + it.sfp_encode("sfp_a0_low_128", a0)]
    subprocess.run([sys.executable, a.mkenv, os.path.join(R, "dev/envfile")] + envargs, check=True)
    if "envalt" in sc:                              # W1368: the env another writer leaves (src/common/envtest_wrap.c `swap`)
        subprocess.run([sys.executable, a.mkenv, os.path.join(R, "dev/envfile.alt")] + list(sc["envalt"]) + envargs[
            len(sc.get("envx", [])):], check=True)
    open(os.path.join(R, "etc/fw_env.config"), "w").write("/dev/envfile 0x0 0x10000 0x10000\n"
                                                           "/dev/envfile 0x40000 0x10000 0x10000\n")
    for m, img in ((0, a0), (1, a2)):             # the EEPROM as `-d yes` left it (or zeros: the S60 boot case)
        inst = bytearray(INST)
        if sc.get("loaded", True):
            inst[1:1 + 640] = img
        open(os.path.join(R, "cfg/w472/state/inst%d.bin" % m), "wb").write(inst)
    # W1311: -d yes's load also sets the driver's per-bank `loaded` flag (fakedev keeps it in loaded.bin, sfp_io_fake.c shows
    # it in the stats view), and since W1291 that flag ALONE tells sfp_i2c a bank was loaded (sfp_region_loaded) — the bytes
    # no longer do. Without it every "loaded" scenario ran sfp_i2c's -s-before-load path (patch_stored_image); the control
    # loaded_unit_takes_save_path below fails as BROKEN PROBE when the fixture and the program disagree again
    if sc.get("loaded", True):
        open(os.path.join(R, "cfg/w472/state/loaded.bin"), "wb").write(b"\x01\x01")
    open(os.path.join(R, "etc/config/gpon"), "w").write(it.uci_file(it.DEFAULT) + sc.get("extra", ""))
    for p, data in sc.get("files", {}).items():      # W762: the driver model and the canned CLI answers (config_onu.sbx)
        open(os.path.join(R, p.lstrip("/")), "wb").write(data)
    open(os.path.join(R, "tmp/config.orig"), "w").write(it.uci_show(it.DEFAULT))
    it.write_intent_anchors(R, it.DEFAULT)           # TASKS #621 Step 4: the intent record init left (the version anchors)
    # TASKS #620: the running omcid's status document (pid 7777, the reload interface): config_onu hands over by ubus
    open(os.path.join(R, "var/run/omci-ng/omcid.json"), "w").write(it.omcid_doc({}, int(time.clock_gettime(time.CLOCK_MONOTONIC))))


def run_sfp(R, args):
    return it.run_root(R, ["/usr/sbin/sfp_i2c"] + args)


def step(R, kind, arg):
    """one step: ('uci', {opts}) rewrites /etc/config/gpon (the baseline /tmp/config.orig keeps the PREVIOUS file, as the
    init script's reload_service diffs it) · ('orig', {opts}) writes only the baseline (the file stays: "these options
    were saved from this") · ('co', verb) · ('sfp', [args])"""
    if kind == "uci":                               # arg["_extra"]: raw sections after 'onu' (W762: 'ploam')
        cur = it.read_onu(os.path.join(R, "etc/config/gpon"))
        open(os.path.join(R, "tmp/config.orig"), "w").write(it.uci_show(cur))
        opts = dict(arg)
        extra = opts.pop("_extra", "")
        open(os.path.join(R, "etc/config/gpon"), "w").write(it.uci_file(opts) + extra)
        return 0
    if kind == "orig":
        open(os.path.join(R, "tmp/config.orig"), "w").write(it.uci_show(arg))
        return 0
    if kind == "break":                             # #574: /etc/config/gpon becomes unparsable (the baseline stays)
        open(os.path.join(R, "etc/config/gpon"), "a").write("bogus line\n")
        return 0
    if kind == "ddm":                               # W862: the unit's own run-time bytes move in the live A2 (fake EEPROM)
        fp = os.path.join(R, "cfg/w472/state/inst1.bin")
        b = bytearray(open(fp, "rb").read())
        for off, val in arg:
            b[1 + off:1 + off + len(val)] = val
        open(fp, "wb").write(b)
        return 0
    p = it.run_verb(R, arg) if kind == "co" else run_sfp(R, arg)
    return p.returncode


# which variables a step may CHANGE (never delete, for the protected four) because changing them is its purpose
ALLOW = {
    "sfp_-i8": {"nSerial"}, "sfp_-i11": {"nPassword"} | set(LOIDVARS), "sfp_-i9": set(LOIDVARS),
    "sfp_-i10": set(LOIDVARS),
    # W1036 (R2 #4 / #5): factoryreset DELETES nPassword ("no PLOAM password" has one env form) and the version anchors
    "verb_factoryreset": {"nPassword", "nSerial", "del:nPassword", "nOntVersion", "nOmcidVersion"} | set(LOIDVARS),
}


def check(env0, env1, allow, label):
    why = []
    for k in PROTECTED:
        if k in env0 and k not in env1 and ("del:" + k) not in allow:   # W1036: "del:nPassword" = the step's purpose
            why.append("%s DELETED after %s" % (k, label))
        elif k not in allow and env0.get(k) != env1.get(k):
            why.append("%s changed after %s" % (k, label))
    for k in LOIDVARS:
        if k not in allow and env0.get(k) != env1.get(k):
            why.append("%s changed after %s (%r -> %r)" % (k, label, env0.get(k), env1.get(k)))
    return why


def scenarios():
    L = []
    spare = dict(a2=a2_img(pw=b"", mode=0), envx=["nPassword=" + ZERO_PW, "omci_loid=", "omci_lpwd="])   # A2[232] 0: W1044 s0
    loid = dict(it.DEFAULT, omci_loid="BENCHLOID01")
    L.append(dict(spare, name="bench_loid_set_clear", steps=[
        ("uci", loid, set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("omci_loid", "BENCHLOID01")]),
        ("uci", dict(it.DEFAULT), set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("omci_loid", None)])]))
    L.append(dict(spare, name="boot_after_loid", loaded=False, steps=[
        ("uci", loid, set(LOIDVARS), []),
        ("co", "init", set(LOIDVARS), []),
        ("sfp", ["-g"], set(LOIDVARS), [("omci_loid", "BENCHLOID01")])]))
    # two CONSISTENT units (what -g at the previous boot left): "pw" = stored A2 in PLOAM-password mode holding the env's
    # nPassword, no LOID in the env; "loid" = stored A2 in LOID mode holding the env's omci_loid/omci_lpwd, AND an env
    # nPassword (a factory/ISP password the W523 bug deleted at every -g of such a unit)
    units = {"pw": dict(a2=a2_img(pw=b"ABCDEFGHIJ"), envx=["omci_loid=", "omci_lpwd="]),
             "loid": dict(a2=a2_img(pw=b"loidA".ljust(24, b"\0") + b"lpwdA", mode=1), envx=[])}
    # W1311, the CONTROL of the fixture itself (a FAIL here = BROKEN PROBE): every scenario but the loaded=False ones claims a
    # unit whose EEPROM `-d yes` loaded, so sfp_i2c's -s must take the SAVE path (the image read from the driver, stored) and
    # never the -s-before-load path (the stored image patched). One owned byte (A2[300], nobody's run-time byte) differs
    # between the live EEPROM and the stored image: saved = it reaches the env; patched = it does not. Both sides measured, so
    # a fixture that stops modelling what sfp_region_loaded reads (W1291 moved it from the bytes to the driver's flag) shows here
    MOVED = [(300, b"\xa5")]
    L.append(dict(units["pw"], name="loaded_unit_takes_save_path", steps=[
        ("ddm", MOVED, set(), []),
        ("sfp", ["-i8", "-s", "HWTC12345678"], set(), [("_a2at", (300, 0xa5))])]))
    L.append(dict(units["pw"], name="unloaded_unit_takes_patch_path", loaded=False, steps=[
        ("ddm", MOVED, set(), []),
        ("sfp", ["-i8", "-s", "HWTC12345678"], set(), [("_a2at", (300, units["pw"]["a2"][300]))])]))
    for u, fx in units.items():
        # the shipped program's verbs; W908 (#658): stock2's ignore / disable / switchasc / initasc / rebootcause / rebootnum /
        # reboot left the product (init and reload run them) — their functions still run alone in config_onu.sbx (co_sbx_verb)
        for v in ("load", "init", "reload", "update", "switch", "factoryreset", "apply_rules",
                  "ignore", "disable", "switchasc", "initasc", "rebootcause", "rebootnum", "reboot"):
            al = ALLOW.get("verb_" + v, set())
            sbx = v in ("ignore", "disable", "switchasc", "initasc", "rebootcause", "rebootnum", "reboot")
            L.append(dict(fx, sbx=sbx, name="%s_verb_%s" % (u, v), steps=[("co", v, al, []), ("sfp", ["-g"], al, [])]))
        for i, val in ((0, "Vendor"), (1, "PartNo"), (2, "REV"), (3, "SN1"), (4, "260926"), (5, "vd"), (6, "EQUIPID"),
                       (7, "TEST"), (8, "SYNT12345678"), (9, "BENCHLOID01"), (10, "SYNTPW"), (11, "SYNTPLOAM1"),
                       (9, ""), (10, ""), (11, "")):
            al = ALLOW.get("sfp_-i%d" % i, set())
            L.append(dict(fx, name="%s_sfp_-i%d%s" % (u, i, "" if val else "_clear"), steps=[
                ("sfp", ["-i%d" % i, "-s", val], al, []), ("sfp", ["-g"], al, [])]))
        L.append(dict(fx, name="%s_sfp_-d" % u, loaded=False, steps=[
            ("sfp", ["-d", "yes"], set(), []), ("sfp", ["-g"], set(), [])]))
    L.append(dict(name="sfp_-g_mode0", a2=a2_img(pw=b"", mode=0), steps=[("sfp", ["-g"], set(LOIDVARS), [])]))
    # TASKS #586 (W751): what a LuCI LOID clear leaves in the EEPROM's auth-mode byte A2[232] (Save & Apply -> config_onu reload ->
    # sfp_i2c -i9/-i10 -s "" -> -g). stock2 leaves 1 (LOID mode, no LOID); ours goes back to PLOAM-password mode with A2[191..200]
    # = env nPassword's bytes (the image as before the set) — or 0 when the env holds no nPassword (the live unit's shape, DATA
    # W751 §2) — and stays 1 while the other half of the LOID pair is still configured. nPassword never changes (check()).
    lp = dict(it.DEFAULT, omci_loid="BENCHLOID01", omci_lpwd="SYNTLPW1")
    L.append(dict(spare, name="loid586_bench_set_clear", steps=[
        ("uci", loid, set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("_a2", (1, None))]),
        ("uci", dict(it.DEFAULT), set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("omci_loid", None), ("_a2", (0, bytes(10)))]),
        ("sfp", ["-g"], set(LOIDVARS), [("nPassword", ZERO_PW), ("_a2", (0, bytes(10)))])]))
    L.append(dict(units["pw"], name="loid586_pw_set_clear_both", steps=[
        ("uci", lp, set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("_a2", (1, None))]),
        ("uci", dict(it.DEFAULT), set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("omci_loid", None), ("omci_lpwd", None), ("_a2", (2, b"ABCDEFGHIJ"))])]))
    L.append(dict(units["pw"], name="loid586_lpwd_remains", steps=[
        ("uci", lp, set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), []),
        ("uci", dict(it.DEFAULT, omci_lpwd="SYNTLPW1"), set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("_a2", (1, None))])]))
    L.append(dict(a2=a2_img(pw=b"", mode=0), envx=["nPassword=", "omci_loid=", "omci_lpwd="], name="loid586_no_npassword",
                  steps=[("uci", loid, set(LOIDVARS), []),
                         ("co", "reload", set(LOIDVARS), [("_a2", (1, None))]),
                         ("uci", dict(it.DEFAULT), set(LOIDVARS), []),
                         ("co", "reload", set(LOIDVARS), [("_a2", (0, None))])]))
    # W1036 (W1044 O1): a stored image saying "PLOAM password" over an EMPTY field (what stock2's clear and every image before
    # W1036 left) is put right by the next reload when the configuration names no password — and kept when it names one
    L.append(dict(a2=a2_img(pw=b"", mode=2), envx=["omci_loid=", "omci_lpwd="], name="w1036_pw_mode2_empty_heals", steps=[
        ("co", "reload", set(), [("_a2", (0, bytes(10))), ("_a2dev", 0)])]))
    # a host clear of the field (`-X` of zeros, `-s ""`) on a unit with a password: the factory mode in the EEPROM and the stored image
    for nm, args in (("hex", ["-i11", "-X", "00"]), ("text", ["-i11", "-s", ""])):
        L.append(dict(units["pw"], name="w1036_host_pw_clear_%s" % nm, steps=[
            ("sfp", args, set(), [("_rc", 0), ("_a2dev", 0), ("_a2", (0, bytes(10)))])]))
    # and a password clear in LOID mode leaves the LOID and its mode alone (the bytes are the LOID's)
    L.append(dict(units["loid"], name="w1036_pw_clear_in_loid_mode", steps=[
        ("sfp", ["-i11", "-s", ""], set(), [("_a2dev", 1), ("_a2", (1, b"loidA".ljust(10, b"\0")))])]))
    # factoryreset from both units (a PLOAM password set / a LOID set): W1036 (W1044 O1) the auth-mode byte follows the cleared field
    # — the factory mode 0 with ten 0x00, in the STORED image (env sfp_a2_info) and in the EEPROM itself (_a2dev; stock2: mode 2,
    # "password set" over no password); W1036 (W1042 4a): the factory serial -g prints from the A0 in its 16-hex notation reaches
    # the env in THE form, co_sn_config's (4 characters + 8 hex digits)
    for u in ("pw", "loid"):
        L.append(dict(units[u], name="loid586_%s_factoryreset" % u, steps=[
            ("co", "factoryreset", ALLOW["verb_factoryreset"], [("_a2", (0, bytes(10))), ("_a2dev", 0),
                                                                ("nSerial", "FAKE00000001")])]))
    # TASKS #559 (c)/(d): a LuCI change of the lib_hook identity versions writes their env anchors (nOntVersion /
    # nOmcidVersion) so the boot anchor keeps them on the next fresh flash — AND never deletes a credential (the W523
    # guard / the co_env_set tripwire): the four protected vars stay byte-identical across the reload.
    L.append(dict(a2=a2_img(pw=b"ABCDEFGHIJ"), name="ver_anchor_write", steps=[
        ("uci", dict(it.DEFAULT, ont_version="NEWVER", omcid_version="V1R2C3"), set(), []),
        ("co", "reload", set(), [("nOntVersion", "NEWVER"), ("nOmcidVersion", "V1R2C3")])]))
    # TASKS #574 (W727): a Save & Apply's reload with a gpon file it cannot read, on both units, then the next boot's -g.
    # The baseline (/tmp/config.orig) holds the unit's real values, so a reload acting on the unreadable file saw every
    # credential "changed to empty" and cleared it (DATA: W727 on the r627 C1 binary). Now: rc 1, the env untouched.
    creds = {"pw": dict(it.DEFAULT, nSerial="HWTC12345678", ploam_password="ABCDEFGHIJ"),
             "loid": dict(it.DEFAULT, nSerial="HWTC12345678", omci_loid="loidA", omci_lpwd="lpwdA",
                          ploam_password="ABCDEFGHIJ")}
    for u, fx in units.items():
        L.append(dict(fx, name="%s_reload_unreadable" % u, steps=[
            ("uci", creds[u], set(), []), ("orig", creds[u], set(), []), ("break", None, set(), []),
            ("co", "reload", set(), [("_rc", 1), ("_nowrite", True)]), ("sfp", ["-g"], set(), [])]))
    L += w862_scenarios(spare, units, creds)
    L += w922_scenarios(units)
    L += ploam_scenarios()
    L += live_scenarios()
    L += w1368_scenarios()
    return L


MAC, VENDOR = "e8:68:19:00:00:01", "ac:9a:96:00:00:00"     # mkenv_ng's ethaddr; stock's restore value


def w1368_scenarios():
    """W1368 S2: factoryreset keeps a valid ethaddr whatever an EARLIER read said — the write decides it on its own read, under
    its lock (omng_env.h keep_mac). config_onu.envtest (config_onu.sbx + src/common/envtest_wrap.c): `failopen` = the
    process's first env read fails; `noeth` = a read of ethaddr gives no MAC once; `swap` = another writer puts a valid MAC in place just before the write's lock (the env had none).
    The control: no MAC anywhere -> stock's value is written."""
    fr = ALLOW["verb_factoryreset"]
    return [
        dict(name="w1368_reset_first_read_fails", envtest=True, files={"/tmp/envtest.failopen": b""}, steps=[
            ("co", "factoryreset", fr, [("ethaddr", MAC), ("_fired", "failopen")])]),
        dict(name="w1368_reset_first_read_no_mac", envtest=True, files={"/tmp/envtest.noeth": b""}, steps=[
            ("co", "factoryreset", fr, [("ethaddr", MAC), ("_fired", "noeth")])]),
        dict(name="w1368_reset_mac_written_before_the_write", envtest=True, envx=["ethaddr="], envalt=[],
             files={"/tmp/envtest.swap": b""}, steps=[
                 ("co", "factoryreset", fr | {"ethaddr"}, [("ethaddr", MAC), ("_fired", "swap")])]),
        dict(name="w1368_reset_no_mac_gets_vendor", envtest=True, envx=["ethaddr="], steps=[
            ("co", "factoryreset", fr | {"ethaddr"}, [("ethaddr", VENDOR)])]),
    ]


def w862_scenarios(spare, units, creds):
    """W862 (r659 nosy F14): the stored A2 image changes only in bytes someone owns. Live run-time bytes (DDM, flags,
    the daemon-start bytes) moving in the EEPROM never cause an env write by themselves (S1), and a save that IS due
    stores the STORED image's run-time bytes, not the live ones — so a LOID set + clear leaves sfp_a2_info as it was,
    byte for byte (stock2 stores the live bytes: the residue nosy2 read as an unexplained env change)."""
    L = []
    loid = dict(it.DEFAULT, omci_loid="BENCHLOID01")
    # a Save & Apply that changes nothing the EEPROM holds, after the live bytes moved: no env write at all
    # each unit configured as its stored image already is (the "loid" unit without a PLOAM password: with one, the
    # stored image goes to PLOAM-password mode and -g then rightly drops the LOID pair from the env)
    same = {"pw": creds["pw"], "loid": dict(it.DEFAULT, nSerial="HWTC12345678", omci_loid="loidA", omci_lpwd="lpwdA")}
    for u in ("pw", "loid"):
        L.append(dict(units[u], name="w862_%s_reload_liveddm_nowrite" % u, steps=[
            ("uci", same[u], set(), []), ("co", "reload", set(), [("_nowrite", None)]),
            ("ddm", DDM_A, set(), []), ("orig", same[u], set(), []),
            ("co", "reload", set(), [("_nowrite", None), ("_a2vol", None)]),
            ("ddm", DDM_B, set(), []),
            ("sfp", ["-i8", "-s", "HWTC12345678"], set(), [("_nowrite", None)]),
            ("sfp", ["-g"], set(), [("_nowrite", None)])]))
    # a LOID set (owned: written, with the stored run-time bytes) and its clear (written again): the image it started from
    L.append(dict(spare, name="w862_loid_set_clear_roundtrip", steps=[
        ("ddm", DDM_A, set(LOIDVARS), []),
        ("uci", loid, set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("_spawned", None), ("_a2vol", None), ("_a2", (1, None))]),
        ("ddm", DDM_B, set(LOIDVARS), []),
        ("uci", dict(it.DEFAULT), set(LOIDVARS), []),
        ("co", "reload", set(LOIDVARS), [("_spawned", None), ("_a2same", None), ("omci_loid", None)]),
        ("sfp", ["-g"], set(LOIDVARS), [("_a2same", None)])]))
    # an identity change (vendor id) is still written — the owned field stored, the run-time bytes the stored ones
    L.append(dict(units["pw"], name="w862_vendor_id_written", steps=[
        ("ddm", DDM_A, set(), []),
        ("uci", dict(it.DEFAULT, vendor_id="ZTEG"), set(), []),
        ("co", "reload", set(), [("_spawned", None), ("_a2vol", None)])]))
    # the stored image in another valid text form (no space before the first '@', as a hand-made `uuencode -m | tr '\n' '@'`
    # value has it — sfp_i2c decodes it like its own): a re-save after the live bytes moved writes nothing. Here the masked
    # compare alone decides — the re-encoded image (stored run-time bytes kept) is textually different from the stored value
    L.append(dict(units["loid"], name="w862_sfp_resave_liveddm_uuencoded", a2_uuencode=True, steps=[
        ("ddm", DDM_B, set(), []),
        ("sfp", ["-i9", "-s", "loidA"], set(LOIDVARS), [("_nowrite", None)])]))
    # sfp_i2c's own -s with the stored value (a re-save) after the live bytes moved: nothing written (S1)
    L.append(dict(units["loid"], name="w862_sfp_resave_liveddm", steps=[
        ("ddm", DDM_B, set(), []),
        ("sfp", ["-i9", "-s", "loidA"], set(LOIDVARS), [("_nowrite", None)])]))
    return L


def w922_scenarios(units):
    """TASKS #657 D2 step 2 (W922): the four env anchors are config_onu's; -g writes nothing. Synthetic values only."""
    L = []
    ALL = set(LOIDVARS) | {"nSerial", "nPassword"}
    cfg = dict(it.DEFAULT, nSerial="SYNTAA000001", omci_loid="CFGLOID01", omci_lpwd="CFGLPW1", ploam_password="CFGPLOAM01")
    # init writes the anchors from the configuration — the LOID pair beside the PLOAM password included — in ONE env write;
    # the next init writes nothing; -g (the onu step's, when it runs) writes nothing
    L.append(dict(units["pw"], name="w922_init_anchors_loid_with_pw", loaded=False, steps=[
        ("uci", cfg, ALL, []),
        ("co", "init", ALL, [("nSerial", "SYNTAA000001"), ("nPassword", tokens(b"CFGPLOAM01")), ("omci_loid", "CFGLOID01"),
                             ("omci_lpwd", "CFGLPW1"), ("_a2", (2, b"CFGPLOAM01"))]),
        ("sfp", ["-g"], ALL, [("_nowrite", None), ("omci_loid", "CFGLOID01"), ("omci_lpwd", "CFGLPW1")]),
        ("co", "init", ALL, [("_nowrite", None)])]))
    # W1036: config_onu reads the LOID pair trimmed (co_uci_get; gpon_keys.h BLANKS: a blank at either end is no part of it —
    # W1165 moved the trim there from omng_loid_config) — the anchors hold the trimmed texts (ident_mutate's loid_untrimmed)
    cfgb = dict(it.DEFAULT, omci_loid=" CFGLOID01 ", omci_lpwd="\tCFGLPW1 ")
    L.append(dict(units["pw"], name="w1036_loid_blanks_trimmed", loaded=False, steps=[
        ("uci", cfgb, set(LOIDVARS), []),
        ("co", "init", set(LOIDVARS), [("omci_loid", "CFGLOID01"), ("omci_lpwd", "CFGLPW1")])]))
    # -g alone, on a stored image that disagrees with every anchor (LOID mode, another serial): nothing written
    L.append(dict(a2=a2_img(pw=b"IMGLOID".ljust(24, b"\0") + b"IMGLPW", mode=1, sn=b"IMGS" + bytes.fromhex("01020304")),
                  envx=[], name="w922_g_writes_nothing", steps=[("sfp", ["-g"], set(), [("_nowrite", None)])]))
    # a blank configuration leaves the anchors alone (an ISP's password that lives only in the env stays)
    L.append(dict(units["loid"], name="w922_blank_untouched", steps=[
        ("uci", dict(it.DEFAULT), set(), []), ("orig", dict(it.DEFAULT), set(), []),
        ("co", "reload", set(), []), ("co", "init", set(), [])]))
    # a Save & Apply changing the serial and the password writes both anchors; removing them writes the A0 vendor serial (what
    # -g's mirror of the cleared image left), DELETES nPassword (W1036, R2 #5: the one env form of "no PLOAM password" — until
    # W1036 ten 0x00, which the OLT received as a password) and removing the LOID deletes its anchors
    cfg2 = dict(it.DEFAULT, nSerial="SYNTBB000002", ploam_password="CFGPLOAM02", omci_loid="CFGLOID02")
    L.append(dict(units["pw"], name="w922_reload_set_then_remove", steps=[
        ("uci", cfg2, ALL, []),
        ("co", "reload", ALL, [("nSerial", "SYNTBB000002"), ("nPassword", tokens(b"CFGPLOAM02")), ("omci_loid", "CFGLOID02")]),
        ("uci", dict(it.DEFAULT), ALL, []),
        ("co", "reload", ALL | {"del:nPassword"}, [("nSerial", "FAKE00000001"), ("nPassword", None), ("omci_loid", None)]),
        ("co", "reload", ALL | {"del:nPassword"}, [("_nowrite", None)])]))   # (the start is compared: still deleted)
    L += w922_step3(units, ALL)
    return L


# procd's config.change event for /etc/config/gpon, as `config_onu host_identity` sends it (rpcd's uci commit sends the same)
EV_GPON = 'ubus [-t] [10] [call] [service] [event] [{"type":"config.change","data":{"package":"gpon"}}]'


def w922_step3(units, ALL):
    """TASKS #657 D2 step 3 (W922): the A2 identity bytes are a VIEW of the configuration; a host write is a settings change.
    The stored image here is the one the EEPROM daemon left after storing a host write. Synthetic values only."""
    L = []
    sn_cfg = dict(it.DEFAULT, nSerial="HWTC12345678")
    # a stored serial other than the configured one (a refused host write, a failed write) is written again by the next Save &
    # Apply although the env's anchor already holds the configured value (until W922 the env was what a reload compared)
    L.append(dict(a2=a2_img(pw=b"ABCDEFGHIJ", sn=b"HOST" + bytes.fromhex("0badcafe")), envx=["omci_loid=", "omci_lpwd="],
                  name="w922_view_serial_repaired", steps=[
        ("uci", sn_cfg, ALL, []), ("orig", sn_cfg, ALL, []),
        ("co", "reload", ALL, [("_spawned", None), ("_a2sn", SN0), ("nSerial", "HWTC12345678")]),
        ("co", "reload", ALL, [("_nowrite", None)])]))
    # the host wrote a serial and a PLOAM password: both become the configuration (the password in text notation), the event is
    # sent once, nothing is written to the env by host_identity itself; the reload procd then runs writes the two anchors and
    # leaves the EEPROM alone (the view already holds them); a second host_identity has nothing to take (no event)
    host = a2_img(pw=b"HOSTPLOAM1", sn=b"SYNT" + bytes.fromhex("0badcafe"))
    cfg3 = dict(it.DEFAULT, nSerial="HWTC12345678", ploam_password="ABCDEFGHIJ")
    L.append(dict(a2=host, envx=["omci_loid=", "omci_lpwd="], name="w922_host_serial_ploam", steps=[
        ("uci", cfg3, ALL, []), ("orig", cfg3, ALL, []),
        ("co", ["host_identity", "nSerial,ploam_password"], ALL,
         [("_rc", 0), ("_nowrite", None), ("uci.nSerial", "SYNT0BADCAFE"), ("uci.ploam_password", "HOSTPLOAM1"),
          ("uci.ploam_password_fmt", None), ("_stubn", (EV_GPON, 1))]),
        ("co", "reload", ALL, [("nSerial", "SYNT0BADCAFE"), ("nPassword", tokens(b"HOSTPLOAM1")), ("_a2same", None)]),
        ("co", "reload", ALL, [("_nowrite", None)]),
        ("co", ["host_identity", "nSerial,ploam_password"], ALL, [("_rc", 0), ("_nowrite", None), ("_stubn", (EV_GPON, 1))])]))
    # W1036 (W1044 O1): a HOST clear of the password field (the router wrote ten 0x00, A2[232] left at 2) is taken as no password,
    # and the reload that follows puts the auth-mode byte to the factory 0 — in the EEPROM and the stored image
    L.append(dict(a2=a2_img(pw=b"", sn=b"HWTC" + bytes.fromhex("12345678")), envx=["omci_loid=", "omci_lpwd="],
                  name="w1036_host_pw_clear", steps=[
        ("uci", cfg3, ALL, []), ("orig", cfg3, ALL, []),
        ("co", ["host_identity", "ploam_password"], ALL, [("_rc", 0), ("uci.ploam_password", None)]),
        ("co", "reload", ALL, [("_a2", (0, bytes(10))), ("_a2dev", 0)])]))
    # a password that is not printable text is taken in hex notation
    hexpw = bytes.fromhex("00112233445566778899")
    L.append(dict(a2=a2_img(pw=hexpw), envx=["omci_loid=", "omci_lpwd="], name="w922_host_ploam_hex", steps=[
        ("uci", cfg3, ALL, []), ("orig", cfg3, ALL, []),
        ("co", ["host_identity", "ploam_password"], ALL,
         [("_rc", 0), ("_nowrite", None), ("uci.ploam_password", hexpw.hex()), ("uci.ploam_password_fmt", "hex"),
          ("uci.nSerial", "HWTC12345678"), ("_stubn", (EV_GPON, 1))]),
        ("co", "reload", ALL, [("nPassword", tokens(hexpw)), ("_a2same", None)])]))
    # the LOID pair (mode 1)
    loid_img = a2_img(pw=b"HOSTLOID01".ljust(24, b"\0") + b"HOSTLPW", mode=1)
    L.append(dict(a2=loid_img, envx=[], name="w922_host_loid", steps=[
        ("co", ["host_identity", "omci_loid,omci_lpwd"], ALL,
         [("_rc", 0), ("_nowrite", None), ("uci.omci_loid", "HOSTLOID01"), ("uci.omci_lpwd", "HOSTLPW"),
          ("_stubn", (EV_GPON, 1))]),
        ("co", "reload", ALL, [("omci_loid", "HOSTLOID01"), ("omci_lpwd", "HOSTLPW"), ("_a2same", None)])]))
    # the vendor id (A2[532..535]): the configured SPGA gives way to the host's
    vimg = bytearray(a2_img(pw=b"ABCDEFGHIJ"))
    vimg[532:536] = b"HOST"
    L.append(dict(a2=bytes(vimg), envx=["omci_loid=", "omci_lpwd="], name="w922_host_vendor", steps=[
        ("co", ["host_identity", "vendor_id"], set(), [("_rc", 0), ("_nowrite", None), ("uci.vendor_id", "HOST"),
                                                        ("_stubn", (EV_GPON, 1))])]))
    # nothing to take: the stored serial and password are the configured ones — no change, no event
    L.append(dict(units["pw"], name="w922_host_same", steps=[
        ("uci", cfg3, set(), []),
        ("co", ["host_identity", "nSerial,ploam_password,vendor_id"], set(),
         [("_rc", 0), ("_nowrite", None), ("uci.nSerial", "HWTC12345678"), ("_stubn", (EV_GPON, 0))])]))
    # refused: a serial the boot cannot register (a control byte), a password field while the image is in LOID mode, a bad list
    L.append(dict(a2=a2_img(pw=b"ABCDEFGHIJ", sn=b"H\x01ST" + bytes.fromhex("01020304")), envx=[], name="w922_host_refused",
                  steps=[("uci", cfg3, set(), []),
                         ("co", ["host_identity", "nSerial"], set(), [("_rc", 1), ("_nowrite", None),
                                                                      ("uci.nSerial", "HWTC12345678"),
                                                                      ("_stubn", (EV_GPON, 0))]),
                         ("co", ["host_identity", "bogus"], set(), [("_rc", 2), ("_nowrite", None)]),
                         ("co", ["host_identity"], set(), [("_rc", 2), ("_nowrite", None)])]))
    L.append(dict(a2=loid_img, envx=[], name="w922_host_mode_refused", steps=[
        ("uci", cfg3, set(), []),
        ("co", ["host_identity", "ploam_password"], set(), [("_rc", 1), ("_nowrite", None),
                                                            ("uci.ploam_password", "ABCDEFGHIJ"), ("_stubn", (EV_GPON, 0))])]))
    # procd not answering: the settings are saved, rc 1, the next Save & Apply / start applies them
    L.append(dict(a2=host, envx=["omci_loid=", "omci_lpwd="], name="w922_host_event_fails", files={"/cfg/argrec-t.rc": b"4"},
                  steps=[("uci", cfg3, set(), []),
                         ("co", ["host_identity", "nSerial"], set(), [("_rc", 1), ("_nowrite", None),
                                                                      ("uci.nSerial", "SYNT0BADCAFE"),
                                                                      ("_stubn", (EV_GPON, 1))])]))
    return L


# ---------------------------------------------------------------------------------------- TASKS #465 Phase 2 (W762)
SN0 = b"HWTC" + bytes.fromhex("12345678")             # the "pw" unit's serial (a2_img's default) and mkenv's nSerial
PW0 = b"ABCDEFGHIJ"                                   # its password (A2[191..200], env nPassword)
LIVE_ALLOW = {"nSerial", "nPassword"} | set(LOIDVARS)


def live_scenarios():
    unit = dict(a2=a2_img(pw=PW0), envx=["omci_loid=", "omci_lpwd="], sbx=True, extra=it.PLOAM_SEC,
                files={"/cfg/onu.ioctl.40080314": SN0, "/cfg/onu.ioctl.400a0316": PW0,
                       "/cfg/onu.ioctl.400c0604": struct.pack(">III", 5, 4, 1000), "/cfg/onu.onuleg.out": it.EN1.encode()})
    D = dict(it.DEFAULT, _extra=it.PLOAM_SEC)
    sn1, pw1 = b"HWTC" + bytes.fromhex("87654321"), b"NEWPLOAM01"
    untouched = {"40080314": SN0, "400a0316": PW0}        # config_onu no longer sets the driver (TASKS #620: omcid does)
    nodrv = ["onu [onules]", "onu [ioctl] [0x80080313]", "onu [ioctl] [0x800a0315]"]
    return [
        dict(unit, name="live_sn_pw", steps=[
            ("uci", dict(D, nSerial="HWTC87654321", ploam_password="NEWPLOAM01"), LIVE_ALLOW, []),
            ("co", "reload", LIVE_ALLOW, [("nSerial", "HWTC87654321"), ("nPassword", tokens(pw1)), ("_a2", (2, pw1)),
                                          ("_drv", untouched), ("_stub", [it.RELOAD_CRED]), ("_nostub", nodrv)]),
            # the next boot's -g changes nothing more: the env holds what omcid was handed and what the boot registers
            ("sfp", ["-g"], LIVE_ALLOW, [("nSerial", "HWTC87654321"), ("nPassword", tokens(pw1))])]),
        # a hex-notation password with a 0x00 inside (the -X path): the env holds the 10 bytes; omcid is handed the set
        dict(unit, name="live_pw_hex_nul", steps=[
            ("uci", dict(D, ploam_password="31 32 00 34 00 00 00 00 FF 01", ploam_password_fmt="hex"), LIVE_ALLOW, []),
            ("co", "reload", LIVE_ALLOW, [("nPassword", tokens(bytes.fromhex("3132003400000000ff01"))),
                                          ("_drv", untouched), ("_stub", [it.RELOAD_CRED]), ("_nostub", nodrv)])]),
        # the same password saved again in the other notation: written nowhere; omcid gets the credentials and decides
        dict(unit, name="live_same_value_other_notation", steps=[
            ("uci", dict(D, ploam_password="41 42 43 44 45 46 47 48 49 4a", ploam_password_fmt="hex"), LIVE_ALLOW, []),
            ("co", "reload", LIVE_ALLOW, [("_nowrite", None), ("_drv", untouched), ("_stub", [it.RELOAD_CRED]),
                                          ("_nostub", nodrv + [it.RELOAD])])]),
    ]


# ---------------------------------------------------------------------------------------- the PLOAM password notations
PW_ALLOW = {"nPassword"} | set(LOIDVARS)          # a password step changes nPassword; -g's mode 2 deletes the LOID pair


def tokens(b):
    """the env's nPassword as sfp_i2c -g writes it (ten 0x%02x, lower case)"""
    return " ".join("0x%02x" % x for x in b)


def notation(b):
    """co_ploam_notation: printable ASCII + only 0x00 padding -> text, else 20 lower-case hex digits"""
    n = 0
    while n < 10 and 0x20 <= b[n] <= 0x7e:
        n += 1
    if all(x == 0 for x in b[n:]):
        return None, b[:n].decode()                 # fmt absent (text)
    return "hex", b.hex()


def ploam_scenarios():
    L = []
    spare = dict(a2=a2_img(pw=b"", mode=0), envx=["nPassword=" + ZERO_PW, "omci_loid=", "omci_lpwd="])   # A2[232] 0: W1044 s0
    D = dict(it.DEFAULT)

    def set_then_g(name, opts, want_b, extra=(), unit=spare):
        """the user saves opts (reload: the EEPROM and, W922, the env anchor nPassword) -> -g writes nothing -> `load` reads
        them back (an empty text is stored as no option at all)"""
        fmt, val = notation(want_b)
        val = val or None
        L.append(dict(unit, name=name, steps=[
            ("uci", dict(D, **opts), PW_ALLOW, []),
            ("co", "reload", PW_ALLOW, [("_spawned", None), ("nPassword", tokens(want_b)), ("_a2", (2 if any(want_b) else 0, want_b))]),
            ("sfp", ["-g"], PW_ALLOW, [("_nowrite", None), ("nPassword", tokens(want_b))]),
            ("co", "load", PW_ALLOW, [("uci.ploam_password", val), ("uci.ploam_password_fmt", fmt)]),
            *extra]))

    set_then_g("ploam_text_symbols", {"ploam_password": "a b!#$'\"`;"}, b"a b!#$'\"`;".ljust(10, b"\0"))
    set_then_g("ploam_text_short_padded", {"ploam_password": "abc", "ploam_password_fmt": "text"}, b"abc".ljust(10, b"\0"))
    set_then_g("ploam_text_edge_spaces", {"ploam_password": " ab "}, b" ab ".ljust(10, b"\0"))
    set_then_g("ploam_vendor_default", {"ploam_password": "0000000000"}, b"0" * 10)
    hexb = bytes.fromhex("3132003400000000ff01")
    set_then_g("ploam_hex_nul_inside", {"ploam_password": "31 32 00 34 00 00 00 00 FF 01", "ploam_password_fmt": "hex"},
               hexb, extra=[
                   # `load` rewrote the typed spelling into its own (20 digits): the next Save sees the option changed, and the
                   # bytes it names are the env's — nothing is written
                   ("orig", dict(D, ploam_password="31 32 00 34 00 00 00 00 FF 01", ploam_password_fmt="hex"), PW_ALLOW, []),
                   ("co", "reload", PW_ALLOW, [("_nowrite", None), ("nPassword", tokens(hexb))])])
    # W863 (TASKS #642 (3)): Nokia's short SLID in Hex, zero-padded; `load` reads it back as the 20 digits — or as TEXT when the
    # padded bytes are printable characters ("0x414" = 41 40 = "A@"): the same 10 bytes, in the notation that holds them
    set_then_g("ploam_hex_short_nokia", {"ploam_password": "0x1234", "ploam_password_fmt": "hex"}, bytes.fromhex("1234").ljust(10, b"\0"))
    set_then_g("ploam_hex_short_odd_reads_as_text", {"ploam_password": "0x414", "ploam_password_fmt": "hex"}, b"A@".ljust(10, b"\0"))
    # ten 0x00 in hex is a value; on a unit whose env holds another password it is written (and reads back as no password: the
    # field holds no password, so W1036's rule gives the auth-mode byte the factory 0)
    set_then_g("ploam_hex_all_zero", {"ploam_password": "0" * 20, "ploam_password_fmt": "hex"}, bytes(10),
               unit=dict(a2=a2_img(pw=b"ABCDEFGHIJ"), envx=["omci_loid=", "omci_lpwd="]))
    # an invalid configuration writes nothing (and the reload still runs: nPassword / the field untouched)
    L.append(dict(spare, name="ploam_invalid_nowrite", steps=[
        ("uci", dict(D, ploam_password="3132", ploam_password_fmt="hex"), set(), []),
        ("co", "reload", set(), [("_nowrite", None)]),
        ("uci", dict(D, ploam_password="SYNTPW01234"), set(), []),
        ("co", "reload", set(), [("_nowrite", None)])]))
    # seeded-random values: the env (as -g writes it) -> load (uci) -> another password reaches the EEPROM and the env -> a
    # Save of the loaded notation (reload) -> -g -> the SAME env text, byte for byte
    r = random.Random(0x10)
    for n in range(8):
        k = n % 3
        if k == 0:
            cut = r.randrange(1, 11)
            b = bytes(r.randrange(0x20, 0x7f) for _ in range(cut)).ljust(10, b"\0")
        elif k == 1:
            b = bytes((0 if r.random() < 0.4 else r.randrange(256)) for _ in range(10))
        else:
            b = bytes(r.randrange(256) for _ in range(10))
        fmt, val = notation(b)
        other = b"SYNTPLOAMX"
        L.append(dict(a2=a2_img(pw=b), envx=["nPassword=" + tokens(b), "omci_loid=", "omci_lpwd="],
                      name="ploam_rt_%d" % n, steps=[
            ("co", "load", PW_ALLOW, [("uci.ploam_password", val), ("uci.ploam_password_fmt", fmt)]),
            ("sfp", ["-i11", "-s", other.decode()], PW_ALLOW, [("_a2", (2, other))]),
            # W922: -g writes nothing — the anchor keeps the configured password, the image holds the other one
            ("sfp", ["-g"], PW_ALLOW, [("_nowrite", None), ("nPassword", tokens(b))]),
            ("orig", D, PW_ALLOW, []),                 # the Save of the loaded notation
            ("co", "reload", PW_ALLOW, [("_spawned", None), ("_a2", (2, b)), ("nPassword", tokens(b))]),
            ("sfp", ["-g"], PW_ALLOW, [("_nowrite", None), ("nPassword", tokens(b))])]))
    # sfp_i2c's own -X (X1)
    L.append(dict(spare, name="ploam_sfp_X_set", steps=[
        ("sfp", ["-i11", "-X", hexb.hex()], PW_ALLOW, [("_rc", 0), ("_a2", (2, hexb))]),
        ("sfp", ["-g"], PW_ALLOW, [("_nowrite", None), ("nPassword", ZERO_PW)])]))       # W922: the image only
    L.append(dict(spare, name="ploam_sfp_X_short_padded", steps=[
        ("sfp", ["-i11", "-X", "4142"], PW_ALLOW, [("_rc", 0), ("_a2", (2, b"AB".ljust(10, b"\0")))]),
        ("sfp", ["-g"], PW_ALLOW, [("_nowrite", None), ("nPassword", ZERO_PW)])]))
    for nm, args, rc in (("odd", ["-i11", "-X", "3132003"], 1), ("long", ["-i11", "-X", "31" * 11], 1),
                         ("sep", ["-i11", "-X", "31 32"], 1), ("idx8", ["-i8", "-X", "4857544312345678"], 1),
                         ("idx12", ["-i12", "-X", "41"], 1), ("noidx", ["-X", "41"], 1),
                         ("with_s", ["-i11", "-s", "abc", "-X", "41"], 255), ("twice", ["-i11", "-X", "41", "-X", "42"], 255)):
        L.append(dict(spare, name="ploam_sfp_X_refused_" + nm, steps=[
            ("sfp", args, set(), [("_rc", rc), ("_nowrite", None)]),
            ("sfp", ["-g"], set(LOIDVARS), [("nPassword", ZERO_PW)])]))
    return L


def one(sc, a, R):
    build_root(R, a, sc)
    envf = os.path.join(R, "dev/envfile")
    start = parse_env(envf)
    if start is None:
        return "BROKEN", "the synthetic env does not parse", 0
    why, prev, writes, unfired = [], start, 0, []
    raw_prev = open(envf, "rb").read()
    for kind, arg, allow, want in sc["steps"]:
        rc = step(R, kind, arg)
        if rc in (90, 124, 137):
            return "BROKEN", "step %s %r could not run (rc %d)" % (kind, arg, rc), writes
        cur = parse_env(envf)
        if cur is None:
            return "FAIL", "the env does not parse after %s %r" % (kind, arg), writes
        raw = open(envf, "rb").read()
        wrote = raw != raw_prev
        writes += wrote
        raw_prev = raw
        label = "%s %s" % (kind, arg if isinstance(arg, str) else " ".join(arg)) if kind not in ("uci", "orig", "break", "ddm") else kind + " edit"
        why += check(start, cur, allow, label)      # against the START: a protected value never drifts across steps
        onu = None
        for k, v in want:
            if k == "_rc":
                if rc != v:
                    why.append("rc %d after %s (want %d)" % (rc, label, v))
            elif k == "_fired":                     # W1368: envtest_wrap.c's trigger must have fired (checked below)
                lp = os.path.join(R, "tmp/envtest.log")
                if v not in (open(lp).read().split() if os.path.exists(lp) else []):
                    unfired.append("the %s trigger never fired after %s" % (v, label))
            elif k == "_nowrite":
                if wrote:
                    why.append("%s wrote the env (want no write)" % label)
            elif k == "_spawned":
                if not wrote:
                    why.append("%s did not write the env (sfp_i2c never stored the password?)" % label)
            elif k == "_a2":                         # #586: (auth mode A2[232], A2[191..200] or None) in the STORED A2
                a2 = a2_stored(cur)
                got = None if a2 is None or len(a2) < 233 else (a2[232], a2[191:201] if v[1] is not None else None)
                if got != v:
                    why.append("stored A2 (mode, A2[191..200]) = %r after %s (want %r)" % (got, label, v))
            elif k == "_a2at":                       # W1311: (offset, value) of one byte of the STORED A2
                a2 = a2_stored(cur)
                got = None if a2 is None or len(a2) <= v[0] else a2[v[0]]
                if got != v[1]:
                    why.append("stored A2[%d] = %r after %s (want %r)" % (v[0], got, label, v[1]))
            elif k == "_a2dev":                    # W1036 (W1044 O1): the auth-mode byte A2[232] in the EEPROM itself (the fake driver)
                ip = os.path.join(R, "cfg/w472/state/inst1.bin")
                dv = open(ip, "rb").read() if os.path.exists(ip) else b""
                got = dv[1 + 232] if len(dv) > 1 + 232 else None
                if got != v:
                    why.append("EEPROM A2[232] = %r after %s (want %r)" % (got, label, v))
            elif k == "_a2sn":                       # W922 step 3: the STORED A2 serial bytes A2[233..240]
                a2 = a2_stored(cur)
                got = None if a2 is None or len(a2) < 241 else a2[233:241]
                if got != v:
                    why.append("stored A2 serial = %r after %s (want %r)" % (got, label, v))
            elif k == "_stubn":                      # W922 step 3: (line, n) — the stub log holds that line exactly n times
                sp = os.path.join(R, "cfg/stub.log")
                lines = [re.sub(r"^\d+ ", "", ln) for ln in (open(sp, encoding="latin-1").read().splitlines()
                                                           if os.path.exists(sp) else [])]
                if lines.count(v[0]) != v[1]:
                    why.append("stub log after %s holds %r %d time(s) (want %d)" % (label, v[0], lines.count(v[0]), v[1]))
            elif k in ("_a2same", "_a2vol"):         # W862: the stored A2 vs the START's — whole / its volatile bytes only
                a2, a20 = a2_stored(cur), a2_stored(start)
                if a2 is None or a20 is None or len(a2) < 640 or len(a20) < 640:
                    why.append("stored A2 missing or short after %s" % label)
                elif k == "_a2same" and a2[:640] != a20[:640]:
                    why.append("stored A2 differs from the start's after %s at %s" % (
                        label, [i for i in range(640) if a2[i] != a20[i]][:12]))
                elif k == "_a2vol" and any(a2[i] != a20[i] for i in A2_VOLATILE):
                    why.append("stored A2 volatile bytes moved after %s: %s" % (
                        label, [i for i in sorted(A2_VOLATILE) if a2[i] != a20[i]]))
            elif k == "_drv":                        # W762: the driver model's shadows
                for idh, b in v.items():
                    fp = os.path.join(R, "cfg/onu.ioctl." + idh)
                    gb = open(fp, "rb").read() if os.path.exists(fp) else None
                    if gb != b:
                        why.append("driver %s holds %r after %s (want %r)" % (idh, gb, label, b))
            elif k in ("_stub", "_nostub"):           # W762: lines that must (not) be in the stub log, in this order
                sp = os.path.join(R, "cfg/stub.log")
                lines = [re.sub(r"^\d+ ", "", ln) for ln in (open(sp, encoding="latin-1").read().splitlines()
                                                           if os.path.exists(sp) else [])]
                if k == "_nostub":
                    bad = [ln for ln in lines if any(ln.startswith(x) for x in v)]
                    if bad:
                        why.append("stub log after %s holds %r" % (label, bad))
                else:
                    i = 0
                    for ln in lines:
                        if i < len(v) and ln == v[i]:
                            i += 1
                    if i < len(v):
                        why.append("stub log after %s lacks %r in order (got %r)" % (label, v[i], lines))
            elif k.startswith("uci."):
                onu = onu if onu is not None else it.read_onu(os.path.join(R, "etc/config/gpon"))
                if onu.get(k[4:]) != v:
                    why.append("%s = %r after %s (want %r)" % (k, onu.get(k[4:]), label, v))
            elif cur.get(k) != v:
                why.append("%s = %r after %s (want %r)" % (k, cur.get(k), label, v))
        prev = cur
    if not a.keep:
        shutil.rmtree(R, ignore_errors=True)
    if unfired and not why:                         # a PASS its trigger never reached proves nothing
        return "BROKEN", "; ".join(unfired), writes
    return ("FAIL" if why else "PASS"), "; ".join(why + unfired), writes


def main():
    ap = argparse.ArgumentParser()
    for k in ("co", "sbx", "sfp", "omcidstub", "argrec", "src", "work"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--envtest", default="", help="config_onu.envtest (W1368's w1368_* scenarios need it)")
    ap.add_argument("--only", default="")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if not a.work.endswith("/build/scratch/config_onu_cred"):
        print("cred_test: refusing work dir %r (must end in /build/scratch/config_onu_cred)" % a.work)
        return 2
    a.mkenv = os.path.join(a.src, "sandbox", "mkenv_ng.py")
    for f in (a.co, a.sbx, a.sfp, a.omcidstub, a.argrec, a.mkenv):
        if not os.path.isfile(f):
            print("cred_test: BROKEN PROBE: missing %s" % f)
            return 2
    os.makedirs(a.work, exist_ok=True)
    sel = [sc for sc in scenarios() if not (a.only and not re.search(a.only, sc["name"]))]
    if any(sc.get("envtest") for sc in sel) and not os.path.isfile(a.envtest):
        print("cred_test: BROKEN PROBE: --envtest (build/mips/config_onu.envtest) is needed by %s" % ", ".join(
            sc["name"] for sc in sel if sc.get("envtest")))
        return 2
    # TASKS #512: every scenario on its own root (<work>/root/<name>: the env FILE, the fake EEPROM state, /proc and the
    # stub log live in it), at most the pool's size at once; printed afterwards in scenario order, stopping where the
    # serial loop stopped (a BROKEN scenario, the control)
    rootd = os.path.join(a.work, "root")
    if os.path.lexists(rootd):
        shutil.rmtree(rootd)
    os.makedirs(rootd)
    res = test_slots.pmap(lambda sc: one(sc, a, os.path.join(rootd, sc["name"])), sel, rss_mb=150, label="co_cred")
    fails = n = 0
    for sc, (v, why, writes) in zip(sel, res):
        n += 1
        print("%-24s %s (env writes %d) %s" % (sc["name"], v, writes, why))
        if v == "BROKEN":
            print("cred_test: BROKEN PROBE")
            return 2
        # the control: the bench sequence must WRITE the env (the LOID reached it), else "nothing deleted" is vacuous
        if sc["name"] == "bench_loid_set_clear" and writes < 2:
            print("cred_test: BROKEN PROBE (the bench sequence wrote the env %d times: sfp_i2c never ran?)" % writes)
            return 2
        # W1311: the fixture's loaded / unloaded units must be what sfp_i2c sees (sfp_region_loaded), else every loaded
        # scenario measures the -s-before-load path instead
        if sc["name"] in ("loaded_unit_takes_save_path", "unloaded_unit_takes_patch_path") and v != "PASS":
            print("cred_test: BROKEN PROBE (the fixture's EEPROM load state is not the one sfp_i2c reads: %s)" % why)
            return 2
        fails += v != "PASS"
    if not a.keep:
        shutil.rmtree(rootd, ignore_errors=True)
    print("cred_test: %d scenarios, %d FAIL" % (n, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
