#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gen_labels.py — writes labels.json, the LABEL DEVICES of the persona library (W1189 §1.2; TASKS #486 P6):
one device per provider ONT model whose identity texts a GPON stick can present — vendor id, equipment id, ONT version, software
versions — compiled from PUBLIC sources and, where a tester sent one, his own read-out of his operator's unit (source T)
and nothing else; each entry names its source (`src`, dropped from what the unit gets).
A label device carries IDENTITY CELLS only (W1334: each value at the coordinate the OLT reads it — ident_cells.py: 256.1 the
vendor id, 256.2 the ONT version, 257.1 the equipment id, 7.0.1 / 7.1.1 the software versions, 257.2 the OMCC version) plus,
where a source gives it, its service point (the UNI kind): evidence provisional, no match list — the owner picks it by name
(gpon.onu.persona), and only then do its facts apply (W1189 §1.4 R6).

    gen_labels.py [--top DIR] [--out FILE]   write the file (default: labels.json next to this script)
    gen_labels.py [--top DIR] --check        re-derive from the sources and compare with the committed file; a name that would
                                             move (the same box under another name) is named
    --top DIR    the checkout holding the sources (default: this script's; a git worktree has none — pass the main checkout)
rc 0 ok · 1 --check: a difference, or a box a devices.d device holds whose values differ from its source · 3 a source absent
(NOT a pass: nothing was re-derived)

ONE ENTRY PER BOX. A source entry whose vendor id + model is a devices.d device's (its model document's cells 256.1 + 257.1) is
that device's: it is not written here, and its texts must equal the device's cells (checked; the model keeps the cite). Two such
today: MEO's FGW6 (Altice Labs GR141IG, devices.d/fgw6.json) and Huawei's MA5671A with its own firmware
(devices.d/ma5671a_own.json).
NAMES: <vendor id>_<model> in a-z0-9_ (<= 24, never x_…); a model the source does not give is named from its label; boxes that
share that name are told apart by the first field that differs among them (software version, UNI type, ONT version, the "OLT
preset" tag). The rule is name_of() — test_library.py re-runs it over the committed file, so a rule change that would move a
name fails without the sources.
ENGINE: a label device names the engine of its maker where the library's engine is that maker's own software (HWTC huawei, ZTEG
zte, FHTT fiberhome) and cig for the CIG-made Nokia SFUs (W851); any other names none — the serial's maker code decides (W1189
§1.4 R2). INFERENCE: a maker's own boxes run its software family (each engine's evidence is that maker's images).

THE SOURCES (paths relative to --top; all local copies, git-ignored — see port_scoping/FIRMWARE_RESOURCES.md):
  R  the Realtek M110 240408 web UI, unpacked/fw_compat/rtl/M110-M110_sfp_ODI_240408/fs/bin/boa: formConfigParam runs one
     block of `flash set` commands per built-in model. The blocks are read FROM THE CODE (each `system()` argument, in
     call order, found by disassembling the function with capstone), never from the string table: the strings are
     de-duplicated by the linker, so a model that shares a value with an earlier one has no string of its own there.
  S  anime4000 RTL960x Docs/Stock_ONU.md (the table: model, vendor, hardware and software version, ISP).
  F  anime4000 RTL960x Docs/FlashSetTable.md (model, vendor, OMCC, hardware and software versions).
  N  the Nijika mod (M110 240408 rel250326) web/omci_info.asp: the "Compatibility Mode" presets (oltModeSelection).
  U  rel250925 (NijikaWRT, Lantiq) etc/mibs/unifi_{pptp,veip}.ini: ONU-G / ONU2-G of the Unifi MIB profiles.
  W  (#526 W681) the Huawei / Nokia / Ziza / Zaram / T&W / Tenda firmware named in from_w681().
  Z  (#526 W766) ZTE's own F601 / F670L upgrade images, firmware_stash/zte/: the software version of their image headers.
  P  (#595 W770) port_scoping/MEO_PTIN_OMCI_COMPATIBILITY_2026-10-02.txt (tracked): the brief's §6 "ptin-gs0100gh-v3" block,
     cross-checked with its §4 — UNVERIFIED (a compiled summary of public posts, no OLT capture), and the entry says so.
  C  (#642 W851) CIG's firmware for Nokia/ALU-branded SFUs, 3FE49717AOCK38 (the image a Nokia OLT pushed to a tester's stick):
     unpacked/fw_compat/cig_nokia_3FE49717AOCK38_complete/fs — the ONT types its libvos.so picks a provider by
     (VOS_is_<provider>_*: the unit's own ONU-G version compared with a 12-character part number, read FROM THE CODE as
     this script reads boa), the software version of its etc/sys.cfg (SWVER) and libmib's ONU2-G default OMCC (Ont2g_Init).
     UNVERIFIED (one image read statically, never an OLT session with these boxes), and every entry says so.
  M  (W1062) firmware_stash/ptin/captures/omci_dump.pcapng (sha256-pinned): MEO's own FGW6's MIB upload — the box
     devices.d/fgw6.json is, so it is checked against that device and never written here.
  T  (W1439 part PM4) firmware_stash/incoming_2026-12-01_pavel_hg8245h/hg8245h_omci_dumps.txt (sha256-pinned): a tester's
     hand-typed read-out of his operator's Huawei HG8245H — selected entities, values as hex with his reading beside them;
     not an upload, not a recording. The cells are read from the HEX (ONU-G 1 / 2, ONU2-G 1 / 2, both software images' 1),
     never from his comments; the serial he masked himself is not read.
  E  (W1460 part H2, TASKS #878 item 3) the community Nijika mod's later release for the Realtek RTL9601D ("M110_sfp_ODI_260129
     (rel260606)", a contributor's delivery of 2026-12-06): its rootfs's bin/emulate, the shell script whose emulate_<model>()
     functions are its "emulation table" — one `flash set KEY VALUE` block per ONT (sha256-pinned; read as text, never run).
     Only the three models our library lacked are read (EMULATE_MODELS): Huawei HG8140H5 and HG8145X6, Nokia G-240G-E — the
     values the table states and nothing inferred (no OMCC: the block sets none; its OUI and vendor product code are not read).
     UNVERIFIED: a third party's preset table, never an OLT session or a dump of these boxes, and every entry says so.

⛔ NEVER copied: a serial number, a password, a MAC, an OUI, a key, a LOID. Several sources carry contributors' REAL serials
(Stock_ONU.md's GPON_SN column) and a mod's own serial (N, mode 0) — they are not read. test_library.py fails on any
serial-, MAC- or key-shaped value anywhere in the file.
Left out on purpose: F's DFP-34X-2C2 (the ODI stick itself, not a provider's box) and N's modes 0 (the mod's own "NIJK"
identity, with a serial) and 21 (the user's own values).
"""
import argparse, json, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, '..', '..', '..'))     # --top replaces it
OUT = os.path.join(HERE, 'labels.json')

SRC_R = 'unpacked/fw_compat/rtl/M110-M110_sfp_ODI_240408/fs/bin/boa'
SRC_S = 'external_repos/Anime4000_RTL960x/Docs/Stock_ONU.md'
SRC_F = 'external_repos/Anime4000_RTL960x/Docs/FlashSetTable.md'
SRC_N = 'unpacked/fw_compat/rtl/M110-M110_sfp_ODI_240408-rel250326/fs/home/httpd/web/omci_info.asp'
SRC_U = 'unpacked/fw_compat/rel250925/fs/etc/mibs/unifi_%s.ini'

# vendor ids whose company is well known (INFERENCE: the common GPON vendor-code assignments; used only for the label a
# person reads — the value sent to the OLT is always vendor_id itself)
BRANDS = {'HWTC': 'Huawei', 'ZTEG': 'ZTE', 'ALCL': 'Nokia', 'FHTT': 'FiberHome', 'DSNW': 'DASAN', 'DLNK': 'D-Link',
          'ZYXE': 'Zyxel', 'ASKY': 'Askey', 'TPLG': 'TP-Link', 'GMTK': 'Gemtek', 'SCOM': 'Sercomm',
          'PTIN': 'Altice Labs'}


class SourceMissing(Exception):
    pass


def path(rel):
    p = os.path.join(TOP, rel)
    if not os.path.exists(p):
        raise SourceMissing(rel)
    return p


# ------------------------------------------------------------------------------------------------ R: boa formConfigParam
BOA_FUNC = 0x43374C          # formConfigParam's first instruction (DATA: the function holding the 'G-97CM' form key)
BOA_END = 0x43C100           # past the last block (DATA: I-240W-A's last flash set is at 0x43c074)
BOA_SHA256 = '7b36c74a388e1ed47767e297d510dfcdf3f1cf1ea8eb5cd01e79a33da87949ad'   # the addresses above are of THIS file


def boa_blocks():
    import capstone, hashlib
    b = open(path(SRC_R), 'rb').read()
    if hashlib.sha256(b).hexdigest() != BOA_SHA256:
        raise SystemExit('%s is not the boa these addresses were read from (sha256 differs)' % SRC_R)
    # the executable's two PT_LOADs (DATA: readelf -lW): text at file 0 -> 0x400000, data at 0x68144 -> 0x478144
    txt_end, dat_off, dat_va, dat_sz = 0x68144, 0x68144, 0x478144, 0x83d0
    gp = struct.unpack('>I', b[0x148 + 20:0x148 + 24])[0]          # REGINFO ri_gp_value

    def word(va):
        if 0x400000 <= va < 0x400000 + txt_end:
            o = va - 0x400000
        elif dat_va <= va < dat_va + dat_sz:
            o = va - dat_va + dat_off
        else:
            return None
        return struct.unpack('>I', b[o:o + 4])[0]

    def cstr(va):
        if va is None or not 0x400000 <= va < 0x400000 + txt_end:
            return None
        o = va - 0x400000
        s = b[o:b.index(b'\0', o)]
        return s.decode('ascii') if all(32 <= c < 127 for c in s) else None

    md = capstone.Cs(capstone.CS_ARCH_MIPS, capstone.CS_MODE_MIPS32 + capstone.CS_MODE_BIG_ENDIAN)
    regs, blocks, cur = {}, [], None
    for ins in md.disasm(b[BOA_FUNC - 0x400000:BOA_END - 0x400000], BOA_FUNC):
        m, ops = ins.mnemonic, ins.op_str.split(', ')
        if m == 'lw' and len(ops) == 2 and ops[1].endswith('($gp)'):
            regs[ops[0]] = word(gp + int(ops[1][:-5], 0))
        elif m == 'addiu' and len(ops) == 3 and regs.get(ops[1]) is not None:
            va = (regs[ops[1]] + int(ops[2], 0)) & 0xffffffff
            s = cstr(va)
            regs[ops[0]] = va
            if s is None:
                continue
            if ops[0] == '$a1' and not s.startswith(('flash', 'nv', '<', '%')) and len(s) < 20:
                cur = {'key': s, 'at': ins.address, 'set': {}}           # websGetVar(wp, "<form key>", "")
                blocks.append(cur)
            elif ops[0] == '$a0' and cur is not None and s.startswith(('flash set ', 'nv setenv ')):
                w = s.split()                                            # the shell splits the command the same way
                cur['set'][w[2]] = ' '.join(w[3:])
        elif ops and ops[0] in regs and m not in ('sw', 'sb', 'sh', 'jalr', 'jr', 'beqz', 'bnez', 'beq', 'bne'):
            regs.pop(ops[0], None)
    need = ('GPON_ONU_MODEL', 'PON_VENDOR_ID', 'HW_HWVER', 'OMCI_SW_VER1', 'OMCI_SW_VER2', 'OMCC_VER')
    if len(blocks) != 24 or any(k not in blk['set'] for blk in blocks for k in need):
        raise SystemExit('boa: %d blocks (24 expected, each setting %s) — the extractor is wrong' % (len(blocks), need))
    return blocks


def from_boa():
    out = []
    for blk in boa_blocks():
        s = blk['set']
        if s.get('OMCI_SW_VER1') != s.get('sw_version0') or s.get('OMCI_SW_VER2') != s.get('sw_version1'):
            raise SystemExit('boa block %s: OMCI_SW_VER and nv sw_version disagree — the extractor is wrong' % blk['key'])
        e = {'model': s['GPON_ONU_MODEL'], 'vendor_id': s['PON_VENDOR_ID'], 'ont_version': s['HW_HWVER'],
             'sw_version': s['OMCI_SW_VER1'], 'omcc': int(s['OMCC_VER'])}
        if s['OMCI_SW_VER2'] != s['OMCI_SW_VER1']:
            e['sw_version2'] = s['OMCI_SW_VER2']
        e['source'] = 'Realtek M110 240408 web UI (bin/boa formConfigParam), model "%s" @0x%x' % (blk['key'], blk['at'])
        e['_key'] = blk['key']
        out.append(e)
    return out


# ------------------------------------------------------------------------------------------------ S: Stock_ONU.md
def md_rows(rel, header_has):
    """the rows of the first Markdown table whose header contains every name in header_has: [(line, {col: cell})]"""
    lines = open(path(rel), encoding='utf-8').read().split('\n')
    rows, cols = [], None
    for i, ln in enumerate(lines, 1):
        if not ln.startswith('|'):
            if cols and rows:
                break
            cols = None
            continue
        cells = [c.strip() for c in ln.strip().strip('|').split('|')]
        if cols is None:
            names = [c.strip('`') for c in cells]
            if all(h in names for h in header_has):
                cols = names
            continue
        if set(''.join(cells)) <= set('-: '):
            continue
        rows.append((i, dict(zip(cols, cells))))
    if not rows:
        raise SystemExit('%s: no table with %s' % (rel, header_has))
    return rows


def isp_name(cell):
    m = re.match(r'\[([^\]]+)\]', cell)
    return (m.group(1) if m else cell).strip()


def from_stock_onu():
    out = []
    for line, r in md_rows(SRC_S, ['GPON_ONU_MODEL', 'PON_VENDOR_ID', 'HW_HWVER', 'OMCI_SW_VER#']):
        e = {'model': r['GPON_ONU_MODEL'], 'vendor_id': r['PON_VENDOR_ID'], 'ont_version': r['HW_HWVER'],
             'sw_version': r['OMCI_SW_VER#']}
        isp = isp_name(r['ISP'])
        if isp:
            e['isps'] = [isp]
        e['source'] = 'anime4000 RTL960x Docs/Stock_ONU.md:%d' % line           # the GPON_SN and Owner columns: not read
        out.append(e)
    return out


# ------------------------------------------------------------------------------------------------ F: FlashSetTable.md
def from_flash_table():
    auth = {r['Model']: (ln, r) for ln, r in md_rows(SRC_F, ['Model', 'PON_VENDOR_ID', 'OMCC_VER'])}
    ident = {r['Model']: (ln, r) for ln, r in md_rows(SRC_F, ['Model', 'GPON_ONU_MODEL', 'HW_HWVER'])}
    out = []
    for name, (ln, r) in ident.items():
        if name == 'DFP-34X-2C2':
            continue                                    # the ODI stick itself, not a provider's box
        la, a = auth[name]
        e = {'model': r['GPON_ONU_MODEL'].strip('`'), 'vendor_id': a['PON_VENDOR_ID'], 'ont_version': r['HW_HWVER'],
             'sw_version': r['OMCI_SW_VER1'], 'omcc': int(a['OMCC_VER'])}
        if r['OMCI_SW_VER2'] != r['OMCI_SW_VER1']:
            e['sw_version2'] = r['OMCI_SW_VER2']
        e['source'] = 'anime4000 RTL960x Docs/FlashSetTable.md:%d,%d' % (la, ln)   # the GPON_SN column: not read
        out.append(e)
    return out


# ------------------------------------------------------------------------------------------------ N: Nijika omci_info.asp
NIJIKA_MODES = {1: 'Huawei', 2: 'ZTE', 3: 'D-Link', 4: 'Fiberhome'}         # 0 (the mod's own identity) and 21: not read


def from_nijika():
    lines = open(path(SRC_N), encoding='utf-8', errors='replace').read().split('\n')
    out, mode, cur = [], None, None
    for i, ln in enumerate(lines, 1):
        m = re.search(r'if \(mode == (\d+)\)', ln)
        if m:
            mode = int(m.group(1))
            cur = {'_line': i} if mode in NIJIKA_MODES else None
            if cur is not None:
                out.append((mode, cur))
            continue
        if re.search(r'}\s*else\s*{', ln):
            mode, cur = None, None
            continue
        if cur is None:
            continue
        m = re.match(r'\s*(\w+)\.value\s*=\s*"?([^";]*)"?;', ln)
        if m:
            cur[m.group(1)] = m.group(2)
    res = []
    for mode, v in out:
        # formOmciInfo stores cwmp_productclass into GPON_ONU_MODEL and cwmp_hw_ver into HW_HWVER (DATA: boa 0x425a08-
        # 0x425d24, the "Save gpon onu model" / "Save hw version" error paths)
        e = {'model': v['cwmpProductClass'], 'vendor_id': v['omciVendorId'], 'ont_version': v['cwmpHwVer'],
             'sw_version': v['omciSwVer1'], 'omcc': int(v['omccVer'])}
        if v['omciSwVer2'] != v['omciSwVer1']:
            e['sw_version2'] = v['omciSwVer2']
        e['source'] = 'Nijika mod (M110 240408 rel250326) omci_info.asp:%d, "%s Mode"' % (v['_line'], NIJIKA_MODES[mode])
        e['_nijika'] = NIJIKA_MODES[mode]
        if len(e['ont_version'].encode()) > 14:
            # ONU-G's version is 14 bytes; what the Realtek stack sends of a longer value is not known here, so the field
            # is left for the user rather than guessed (FiberHome: "WKE2.094.325A01" is 15)
            e['notes'] = ['the source\'s hardware version is %d characters; ONU-G carries 14, so it is not filled in'
                          % len(e['ont_version'])]
            del e['ont_version']
        res.append(e)
    return res


# ------------------------------------------------------------------------------------------------ U: rel250925 unifi MIBs
def ident_text(tok):
    """a MIB-file string (\\0 padding) -> its text"""
    return tok.split('\\0')[0]


def from_unifi():
    res = []
    for kind in ('pptp', 'veip'):
        rel = SRC_U % kind
        lines = open(path(rel), encoding='ascii').read().split('\n')
        g = g2 = None
        for i, ln in enumerate(lines, 1):
            w = ln.split()
            if len(w) > 3 and w[0] == '256' and w[1] == '0':
                g = (i, w)
            if len(w) > 3 and w[0] == '257' and w[1] == '0':
                g2 = (i, w)
        # ONU-G a1 vendor id, a2 version; ONU2-G a1 equipment id, a2 OMCC version (G.988 9.1.1 / 9.1.2)
        e = {'model': ident_text(g2[1][2]), 'vendor_id': ident_text(g[1][2]), 'ont_version': ident_text(g[1][3]),
             'omcc': int(g2[1][3], 0), 'uni_type': kind, 'isps': ['Unifi'],
             'source': 'rel250925 (NijikaWRT) etc/mibs/unifi_%s.ini:%d,%d (ONU-G, ONU2-G)' % (kind, g[0], g2[0])}
        # no software version: the profile sets none for ME 7 (its V1.0.0.3A is ME 6's circuit-pack version, not ME 7)
        e['notes'] = ['the profile sets no software version (V1.0.0.3A in it is the circuit pack\'s version, ME 6)']
        res.append(e)
    return res


# ------------------------------------------------------------------------------------------------ W681 (#526 PS1-PS8)
# Each reads ONE firmware's own identity text (DATA: the file and line the entry's `source` names). An entry may lack a field
# the source does not give (the page then leaves that field to the user): its `notes` say which and why.
SRC_HW = 'unpacked/fw_compat/huawei/official'                       # Huawei's own MA5671A firmware (omcid 846f202e)
SRC_NOKIA = 'unpacked/fw_compat/nokia/g010sa'                        # Nokia G-010S-A images (usr/etc/buildinfo)
SRC_ZIZA = 'unpacked/fw_compat/nokia/ziza/%s/fs/version'             # the Ziza OP151S (T&W TW2362H) ISP builds
SRC_CAR = 'unpacked/fw_compat/huawei/carlitoxx/etc/init.d/sys.sh'    # Zaram PONSTICK "target" profiles
SRC_TW = 'unpacked/fw_compat/zyxel/new_des_rootfs/usr/local/bin/omci'  # T&W omci (= Zyxel PMG3000 V2.50 b1f's)
SRC_TWRC = 'unpacked/fw_compat/zyxel/new_des_rootfs/etc/rc.local'     # the community mod's HG8120H persona
SRC_TENDA = 'unpacked/fw_compat/oem/tenda_US_G103V1.0la_V1.0.0.5_TDC01/rootfs/etc/mibs/sfu_tenda.ini'


def mib_identity(rel):
    """ONU-G (256 0: vendor id, version) and ONU2-G (257 0: equipment id, OMCC) of a Lantiq MIB file, with their lines"""
    g = g2 = None
    for i, ln in enumerate(open(path(rel), encoding='latin1').read().split('\n'), 1):
        w = ln.split()
        if len(w) > 3 and w[0] == '256' and w[1] == '0': g = (i, w)
        if len(w) > 3 and w[0] == '257' and w[1] == '0': g2 = (i, w)
    if not g or not g2:
        raise SystemExit('%s: no ONU-G / ONU2-G line' % rel)
    return g, g2


def from_w681():
    res = []
    # PS1: Huawei MA5671A, Huawei's own firmware — the MIB file's identity + the ME 7 version compiled into its omcid
    g, g2 = mib_identity(SRC_HW + '/etc/mibs/data_1g_8q.ini')
    b = open(path(SRC_HW + '/opt/lantiq/bin/omcid'), 'rb').read()
    at = 334008                                     # DATA (ISPC10 C10-12): the ME 7 version string of omcid 846f202e
    sw = b[at:b.index(b'\0', at)].decode('ascii')
    if not re.match(r'^V\d+R\d+C\d+S\d+$', sw):
        raise SystemExit('%s: no software version at %d (%r)' % (SRC_HW + '/opt/lantiq/bin/omcid', at, sw))
    res.append({'_label': 'Huawei MA5671A (Huawei\'s own firmware)', 'model': ident_text(g2[1][2]),
                'vendor_id': ident_text(g[1][2]), 'ont_version': ident_text(g[1][3]), 'sw_version': sw,
                'omcc': int(g2[1][3], 0),
                'source': 'Huawei MA5671A official firmware: etc/mibs/data_1g_8q.ini:%d,%d (ONU-G, ONU2-G) + omcid @%d (ME 7)'
                          % (g[0], g2[0], at)})
    # PS2: Nokia G-010S-A, one entry per IMAGEVERSION (the OLT may check it); the ONT-G version is the unit's own
    # hardware version + ICS (ISPC8 N02): per unit, not in any image — left to the user
    vers = {}
    root = path(SRC_NOKIA)
    for d in sorted(os.listdir(root)):
        bi = os.path.join(root, d, 'fs', 'usr', 'etc', 'buildinfo')
        if not os.path.isfile(bi): continue
        kv = dict(l.split('=', 1) for l in open(bi, encoding='ascii').read().split('\n') if '=' in l)
        vers.setdefault(kv['IMAGEVERSION'], d)
    for v, d in sorted(vers.items()):
        res.append({'_label': 'Nokia G-010S-A — %s' % v, 'model': 'G-010S-A', 'vendor_id': 'ALCL', 'sw_version': v,
                    'source': '%s/%s/fs/usr/etc/buildinfo IMAGEVERSION' % (SRC_NOKIA, d),
                    'notes': ['the ONT version is the unit\'s own hardware version and ICS (on its label); it is not in the firmware',
                              'model: the firmware\'s product mnemonic (lib/libsal_misc.so); that the ONT sends it as its equipment '
                              'id is not shown by the firmware']})
    # PS3 + PS7: the Ziza OP151S builds (T&W TW2362H): the base presents as Alcatel; the ISP builds as ZTE
    for d, lab, isp in (('3FE45464AOCK21', 'Alcatel-style SFP (Ziza OP151S)', None),
                        ('Telia_V2.11.00P5T2', 'Telia Lithuania (ZTE) — V2.11.00P5T2', 'Telia'),
                        ('Telia_V6.0.10P1T15', 'Telia Lithuania (ZTE) — V6.0.10P1T15', 'Telia'),
                        ('ByFly_V2.30.20P6T14S', 'ByFly Belarus (ZTE) — V2.30.20P6T14S', 'ByFly')):
        rel = SRC_ZIZA % d
        kv = {}
        for i, l in enumerate(open(path(rel), encoding='ascii').read().split('\n'), 1):
            if ':' in l and not l.startswith('#'):
                k, v = l.split(':', 1)
                kv[k.strip()] = (v.strip(), i)
        e = {'_label': lab, 'ont_version': kv['Hardware Version'][0], 'sw_version': kv['Client Version'][0],
             'source': '%s:%d,%d,%d' % (rel, kv['VENDOR ID'][1], kv['Hardware Version'][1], kv['Client Version'][1])}
        if kv['VENDOR ID'][0] == 'ZTE':
            # the file's "ZTE" is a label: the four characters on the wire are ZTEG (INFERENCE, ISPC8 Z01); the equipment
            # id of the ISP's ZTE box is not in the build (its ONU MODEL is the stick's own, GTO100I_SFP)
            e['vendor_id'] = 'ZTEG'
            e['isps'] = [isp]
            e['notes'] = ['vendor ZTEG: the build says "ZTE" (that ZTEG is what goes on the wire is an inference)',
                          'the equipment id of the provider\'s ZTE box is not in the build: enter it from the box']
        else:
            e['vendor_id'] = kv['VENDOR ID'][0]
            e['model'] = kv['ONU MODEL'][0]
        res.append(e)
    # PS4: BDCOM OLTs — Zaram's PONSTICK "bdcom-generic" target
    lines = open(path(SRC_CAR), encoding='latin1').read().split('\n')
    blk = next(i for i, l in enumerate(lines) if l.strip() == 'bdcom-generic)')
    want = {}
    for i in range(blk, blk + 20):
        m = re.search(r"uci set sys\.mib\.(vendor_id|ont_version|equipment_id)='([^']*)'", lines[i])
        if m: want[m.group(1)] = (ident_text(m.group(2)), i + 1)
    res.append({'_label': 'BDCOM OLTs (Zaram PONSTICK profile)', 'model': want['equipment_id'][0],
                'vendor_id': want['vendor_id'][0], 'ont_version': want['ont_version'][0],
                'source': '%s:%d-%d (target bdcom-generic)' % (SRC_CAR, min(x[1] for x in want.values()),
                                                                max(x[1] for x in want.values()))})
    # PS5: Nokia I-240E-T — T&W's Nokia persona (MeOntGCreate / MeOnt2GCreate strings, ISPC7 Z7-02)
    b = open(path(SRC_TW), 'rb').read()
    eq, hw = b.find(b'__________I-240E-T\0'), b.find(b'3FE52959DEAA__\0')
    if eq < 0 or hw < 0:
        raise SystemExit('%s: the I-240E-T persona strings are not there' % SRC_TW)
    res.append({'_label': 'Nokia I-240E-T', 'model': b[eq + 10:eq + 18].decode('ascii'), 'vendor_id': 'ALCL',
                'ont_version': b[hw:hw + 12].decode('ascii'),
                'source': '%s @%d,%d (T&W MeOnt2GCreate / MeOntGCreate)' % (SRC_TW, eq + 10, hw),
                'notes': ['the firmware fills the last two of the 14 version characters at run time (Nokia\'s ICS: "00" when absent)',
                          'the firmware\'s equipment id has 10 leading "_" bytes whose use is not known']})
    # PS6: Huawei HG8120H — the identity a community mod of the T&W firmware set (rc.local)
    rc = open(path(SRC_TWRC), encoding='latin1').read().split('\n')
    got = {}
    for i, l in enumerate(rc, 1):
        m = re.search(r"uci set omci\.advanced\.(vendor_id|sw_version|equip_id)='([^']*)'", l)
        if m: got[m.group(1)] = (m.group(2), i)
    res.append({'_label': 'Huawei HG8120H', 'model': got['equip_id'][0], 'vendor_id': got['vendor_id'][0],
                'sw_version': got['sw_version'][0],
                'source': '%s:%s (a community mod\'s persona)' % (SRC_TWRC, ','.join(str(got[k][1]) for k in ('vendor_id', 'equip_id', 'sw_version'))),
                'notes': ['the ONT version of an HG8120H is not in the source: enter it from the box']})
    # PS8: Tenda G103 — its MIB file's ONU-G / ONU2-G
    g, g2 = mib_identity(SRC_TENDA)
    res.append({'_label': 'Tenda G103', 'model': ident_text(g2[1][2]), 'vendor_id': ident_text(g[1][2]),
                'ont_version': ident_text(g[1][3]), 'omcc': int(g2[1][3], 0),
                'source': '%s:%d,%d (ONU-G, ONU2-G)' % (SRC_TENDA, g[0], g2[0])})
    return res


# ------------------------------------------------------------------------------------------------ W766: ZTE's own ONTs
# #526 ISPC12 Z12-13 (W766): ZTE's own F601 (SFU) and F670L (HGU) firmware. The software version each ONT sends in BOTH ME 7
# instances is the 12 characters of its upgrade image's header (DATA, ISPC12 §4.4: "ME 7 x2, versions like V6.0.10P1T12 (the image
# header's 12 characters)"); the header's product string repeats it. The vendor id is ZTE's flash default VENDOR_ID "ZTEG" and the
# F601's ONU2-G OMCC version is 0xA2 (DATA, ISPC12 §4.4: cspd strings 0x169560-0x169584; gpon_omci `mvn r3,#93` @0x10a2c) — both
# in the compressed initramfs, so they are cited, not re-read; the F670L's OMCC was not decoded and is left out. The equipment id
# (ONU2-G = ME 247 attribute 3) and the ONT version come from the unit's own flash (devinfo): per unit, in no image.
# (file, header version offset, product offset, product prefix, OMCC, label). The F670L label is NOT "ZTE F670L": that label is
# anime4000's IndiHome F670L (V9.0, another hardware), which profiles/files/30-surveys.rules names — two entries with one label
# would both be renamed by build()'s disambiguation and the profile's `identity` would find neither.
SRC_ZTE = (('firmware_stash/zte/f601/F601_V6.0.1P1T10_UPGRADE_BOOTLDR.bin', 0x24, 0x80, 'ZXHN F601 ', 162, 'ZTE F601'),
           ('firmware_stash/zte/f601/F601_V6.0.1P1T11_UPGRADE_BOOTLDR.bin', 0x24, 0x80, 'ZXHN F601 ', 162, 'ZTE F601'),
           ('firmware_stash/zte/f601/F601_V6.0.10P1T12_UPGRADE_BOOTLDR.bin', 0x24, 0x80, 'ZXHN F601 ', 162, 'ZTE F601'),
           ('firmware_stash/zte/f670l/multilasermap2_F670L_V1.1.20P3N6B_UPGRADE_BOOTLDR-without-downgrade.bin', 0x4c, 0xa8,
            'ZXHN F670L ', None, 'ZTE F670L v1 (Multilaser, Brazil)'))
ZTE_MAGIC = bytes.fromhex('999999994444444455555555aaaaaaaa')


def from_w766():
    res = []
    for rel, at_ver, at_prod, prod, omcc, lab in SRC_ZTE:
        b = open(path(rel), 'rb').read(0x200)
        ver = b[at_ver:b.index(b'\0', at_ver)].decode('ascii')
        name = b[at_prod:b.index(b'\0', at_prod)].decode('ascii')
        # the header must be ZTE's, the version a ZTE version, and the product string must name the model and repeat the
        # version (a moved field fails here instead of shipping garbage)
        if (b[:16] != ZTE_MAGIC or not re.match(r'^V\d+(\.\d+)+P\d+[A-Z]\d+[A-Z0-9]*$', ver) or len(ver) > 14
                or not name.startswith(prod) or not name.endswith(' ' + ver)):
            raise SystemExit('%s: not the ZTE upgrade header W766 read (version %r, product %r)' % (rel, ver, name))
        e = {'_label': lab, 'vendor_id': 'ZTEG', 'sw_version': ver,
             # W814: the source names the upgrade image and its header fields — no internal path or research index
             # (the evidence is ISPC12 §4.4)
             'source': '%s: header version @0x%x, product "%s" @0x%x; vendor ZTEG%s'
                       % (os.path.basename(rel), at_ver, name, at_prod, ', OMCC 0xA2' if omcc else ''),
             'notes': ['the equipment id and the ONT version are the box\'s own (ZTE reads them from the unit\'s flash): not in '
                       'the firmware — enter them from the box']}
        if omcc is not None:                        # the F601: both facts are ISPC12's DATA for it (not decoded on the F670L)
            e['omcc'] = omcc
            e['notes'].append('ZTE\'s ONU sends this version in both software images')
        res.append(e)
    return res


# ------------------------------------------------------------------------------------------------ W770: PTIN (MEO / SFR ISAM)
# TASKS #595 (W770, user 2026-10-09: "#595 now with what we already have plus … an unverified preset"): the ONE complete identity
# set of the MEO/PTIN brief — its §6 "profile ptin-gs0100gh-v3" (Altice Labs / PT Inovação GS0100GH, the Falcon "ONT7-SFU v3" SFR
# issues as its black mini-ONT). ⚠ UNVERIFIED: the brief is a compiled summary of public posts (LaFibre, about SFR's ISAM), never a
# capture of an OLT session — the label, the source and the notes say so. Its other generation (GS0110GG, the 2013 "Lilac" board MEO's
# white ONT7 with an RF port is) has NO published identity: no preset for it (W770 §3). The Altice Labs OLT1T* shelves match an
# equipment model created on the shelf, not a fixed identity: nothing to preset for them either.
SRC_PTIN = 'port_scoping/MEO_PTIN_OMCI_COMPATIBILITY_2026-10-02.txt'


def from_w770():
    lines = open(path(SRC_PTIN), encoding='utf-8').read().split('\n')

    def find(pat, start=0):
        for i in range(start, len(lines)):
            if re.search(pat, lines[i]):
                return i
        raise SystemExit('%s: no line matching %r — the brief moved; re-read it (W770)' % (SRC_PTIN, pat))
    # §6: the block's "key value" lines, up to the paragraph after it (the block spans a page break)
    b0 = find(r'^\s*profile ptin-gs0100gh-v3\s*$')
    b1 = find(r'OLT1T0 profile is the opposite shape', b0)
    kv = {}
    for i in range(b0 + 1, b1):
        m = re.match(r'^\s+([a-z_]+(?:\[\d\]\.[a-z]+)?)\s+(\S+)\s*$', lines[i])
        if m:
            kv[m.group(1)] = (m.group(2), i + 1)
    need = ('vendor_id', 'equipment_id', 'hw_version', 'omcc_version', 'sw_image[0].version', 'sw_image[1].version',
            'uni_count', 'pots_count', 'rf_count', 'bridge')
    if any(k not in kv for k in need):
        raise SystemExit('%s: the ptin-gs0100gh-v3 block lacks %s' % (SRC_PTIN, [k for k in need if k not in kv]))
    v = {k: kv[k][0] for k in need}
    # §4's prose about the unit that was read must say the same (two places of the brief, one value each)
    h = find(r'Hardware string on the unit that was read')
    prose = ' '.join(' '.join(lines[h:h + 3]).split())          # the sentence wraps (a PDF extract)
    if ('hwModel %s, hwVersion %s.' % (v['equipment_id'], v['hw_version']) not in prose
            or 'Both image banks on that unit were %s.' % v['sw_image[0].version'] not in prose):
        raise SystemExit('%s:%d: §4 and the §6 block disagree — re-read the brief (W770)' % (SRC_PTIN, h + 1))
    if v['sw_image[1].version'] != v['sw_image[0].version']:
        raise SystemExit('%s: the two images differ — this entry assumes one version for both (W770)' % SRC_PTIN)
    if (v['vendor_id'] != 'PTIN' or not re.match(r'^0x[0-9A-Fa-f]{2}$', v['omcc_version'])
            or (v['uni_count'], v['pots_count'], v['rf_count'], v['bridge']) != ('1', '0', '0', '1')):
        raise SystemExit('%s: the block is not the one W770 read (vendor %s, omcc %s, ports %s)' % (
            SRC_PTIN, v['vendor_id'], v['omcc_version'], (v['uni_count'], v['pots_count'], v['rf_count'], v['bridge'])))
    # one Ethernet UNI, bridged, no POTS / RF = an SFU's PPTP Ethernet UNI (ME 11): §5's row says "One instance for the GS0100GH"
    u = find(r'One instance for the GS0100GH')
    s = find(r'SFR as the black mini-ONT')
    pad = find(r'Space-padded to 20')
    return [{
        '_label': 'Altice Labs (PT Inovação) GS0100GH — UNVERIFIED', 'model': v['equipment_id'], 'vendor_id': v['vendor_id'],
        'ont_version': v['hw_version'], 'sw_version': v['sw_image[0].version'], 'omcc': int(v['omcc_version'], 16),
        'uni_type': 'pptp', 'isps': ['SFR'],
        # W814: the brief's file name and lines (its §6 block, §4 prose, §5 row) — no internal path or section references
        'source': 'UNVERIFIED (a compiled public brief, never an OLT capture): %s lines %d-%d (profile ptin-gs0100gh-v3), '
                  '%d-%d (the unit read), %d (ME 11), %d (SFR)' % (os.path.basename(SRC_PTIN), b0 + 1, b1 - 1, h + 1, h + 2,
                                                                   u + 1, s + 1),
        'notes': ['UNVERIFIED: the values are a compiled brief\'s (Grok, 2026-10-02) from public posts about SFR\'s Nokia ISAM plant; '
                  'no OLT session with this box was ever captured',
                  'the vendor id must be the serial number\'s first four letters (PTIN): the ISAM binds the identity to the serial',
                  'the brief pads the version and the equipment id with spaces (line %d): the SFR / MEO ISAM profiles set '
                  'ident_pad = space' % (pad + 1),
                  'both software images carry this version (the brief; one sw_version fills both ME 7 instances)',
                  'an ONT7 with an RF (TV) port — MEO\'s white ONT7-SFU — is another model (the brief: GS0110GG, 2013, or a '
                  'GS0110G variant): its identity was never published, and this one may not match an OLT profile built for it']}]


# ------------------------------------------------------------------------------------------------ W1064: MEO's own FGW6
# TASKS #687 / #536 (W1062, W1064): the operator's own ONT (MEO's FGW6, Altice Labs GR141IG) on a PTIN OLT — the identity its MIB
# upload gives the OLT, read from the capture (an OLT session, the first PTIN one), never its serial (ONU-G attr 3, the circuit
# packs' attr 3 — not read). This box IS devices.d/fgw6.json: the entry is not written, its texts are checked against the
# device's label_values (ONE ENTRY PER BOX, above).
SRC_FGW6 = 'firmware_stash/ptin/captures/omci_dump.pcapng'
SRC_FGW6_SHA256 = '687410a5d1dc2d64ba657b96d781bf2ef4029d398dfd50730464ab50e3c92b23'


def from_w1062():
    import hashlib, importlib.util
    data = open(path(SRC_FGW6), 'rb').read()
    if hashlib.sha256(data).hexdigest() != SRC_FGW6_SHA256:
        raise SystemExit('%s is not the capture W1062 read (sha256 differs)' % SRC_FGW6)
    spec = importlib.util.spec_from_file_location('pcap2rec', os.path.join(HERE, '..', '..', 'tools', 'corpus', 'pcap2rec.py'))
    p2r = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(p2r)
    lines, _summ = p2r.convert(data)
    got = {}
    for l in lines:
        w = l.split()
        if l.startswith('#') or len(w) < 6 or w[2] != 'up':
            continue
        b = bytes.fromhex(w[5])
        if b[2] & 0x1f != 14:                                 # MIB upload next answers
            continue
        cls, inst, mask = int.from_bytes(b[8:10], 'big'), int.from_bytes(b[10:12], 'big'), int.from_bytes(b[12:14], 'big')
        v = b[14:40]
        if cls == 256 and inst == 0 and mask & 0xc000 == 0xc000:
            got['vendor_id'], got['ont_version'] = v[0:4], v[4:18]
        elif cls == 257 and inst == 0 and mask & 0xc000 == 0xc000:
            got['model'], got['omcc'] = v[0:20], v[20]
        elif cls == 7 and mask & 0xf000 == 0xf000 and v[14] == 1 and v[15] == 1:   # committed + active
            got['sw_version'] = v[0:14]
    if set(got) != {'vendor_id', 'ont_version', 'model', 'omcc', 'sw_version'}:
        raise SystemExit('%s: the upload lacks %s' % (SRC_FGW6, sorted({'vendor_id', 'ont_version', 'model', 'omcc',
                                                                         'sw_version'} - set(got))))
    txt = {k: got[k].rstrip(b'\0').decode('ascii') for k in ('vendor_id', 'ont_version', 'model', 'sw_version')}
    if (txt['vendor_id'], txt['model'], got['omcc']) != ('PTIN', 'GR141IG', 0x86) or got['model'][7:] != bytes(13):
        raise SystemExit('%s: not the FGW6 W1062 read (%s %s 0x%02x)' % (SRC_FGW6, txt['vendor_id'], txt['model'], got['omcc']))
    return [{'model': txt['model'], 'vendor_id': txt['vendor_id'], 'ont_version': txt['ont_version'],
             'sw_version': txt['sw_version'], 'isps': ['MEO'],
             'source': 'an OLT session: MEO\'s own FGW6 on a PTIN OLT, its MIB upload (ONU-G, ONU2-G, the committed software '
                       'image) in %s' % os.path.basename(SRC_FGW6),
             'notes': ['with this vendor id and model the module answers the OLT as the FGW6 does (its persona): its MIB, '
                       'OMCC version 0x86 and traffic-management option 1 are presented without being set here',
                       'the FGW6 pads the model with zero bytes, not spaces (ident_pad off)',
                       'the serial number must be the FGW6\'s own (PTIN…): the PTIN OLT registers the ONT by it']}]


# ------------------------------------------------------------------------------------------------ W851: CIG / Nokia SFU types
# TASKS #642 (W851; port_scoping/isp_compat/CIG_HARVEST_2026-10-22.md): one CIG SFU software line (3FE49717…) serves the
# Nokia/ALU-branded ONTs of several providers; libvos.so picks the provider from the unit's OWN ONU-G version (its EEPROM's
# EepEqVersionID), compared with 12-character part numbers (strncmp 12; the last two characters of the 14, the ICS, are the
# unit's). The vendor id, the equipment id and the ICS are each unit's (EEPROM): the vendor id ALCL is an INFERENCE (Nokia's
# 3FE part numbers; the image's ALU mode), the equipment id is not in the image (the entries say so).
SRC_CIG = 'unpacked/fw_compat/cig_nokia_3FE49717AOCK38_complete/fs'
CIG_SHA256 = {'usr/lib/libvos.so.0.0.0': '3b8433f8d945b67e359a53f25f4644ae5edefd599233250dcd7bc9b9d14d6dba',
              'usr/lib/libmib.so.0.0.0': '66975ac450c47909b09ca65b9bfc5a11599eca9ef0862bec2d11427b81b01ca0',
              'etc/sys.cfg': 'd786aef8d8ade74ba3df4c63961eae3e6bad34149ab503a30d801e1b6461b83a'}
# (libvos function, provider (the isps name), country words for the label) — the function names ARE the evidence of the
# provider (DATA); "BT" is BT Openreach's FTTP (MecMgr's fttp_md_openreach_2), "Movistar" Telefónica Spain (MecMgr "EepEqVersionID
# is TDE" for the same part number, WebMgr's movistar.png logo for it)
CIG_FUNCS = (('VOS_is_cox_config', 'Cox'), ('VOS_is_bouygues_version', 'Bouygues Telecom'), ('VOS_is_bt_version', 'BT Openreach'),
             ('VOS_is_97cl_au_config', None))
CIG_TDE = '3FE45458AFAA'     # MecMgr @0x4181a8 strncasecmp(EepEqVersionID, …, 12) -> "EepEqVersionID is TDE" (not in libvos)


def elf_sections(b):
    """{name: (addr, offset, size)} and {symbol: (value, size)} of a big-endian ELF32 with section headers"""
    shoff, = struct.unpack('>I', b[0x20:0x24])
    shentsize, shnum, shstrndx = struct.unpack('>HHH', b[0x2e:0x34])
    sh = [struct.unpack('>10I', b[shoff + i * shentsize:shoff + i * shentsize + 40]) for i in range(shnum)]
    st = sh[shstrndx]
    nm = lambda o: b[st[4] + o:b.index(b'\0', st[4] + o)].decode()
    secs = {nm(h[0]): (h[3], h[4], h[5], h) for h in sh}
    syms = {}
    h = secs['.dynsym'][3]
    strt = sh[h[6]]
    for i in range(h[5] // 16):
        n, v, sz = struct.unpack('>III', b[h[4] + i * 16:h[4] + i * 16 + 12])
        name = b[strt[4] + n:b.index(b'\0', strt[4] + n)].decode('latin-1')
        if name and v:
            syms[name] = (v, sz)
    return secs, syms


def cig_bytes(rel):
    import hashlib
    b = open(path(SRC_CIG + '/' + rel), 'rb').read()
    if hashlib.sha256(b).hexdigest() != CIG_SHA256[rel]:
        raise SystemExit('%s/%s is not the file W851 read (sha256 differs)' % (SRC_CIG, rel))
    return b


def cig_function_strings(b, fn):
    """the strings a libvos function passes as strncmp's second argument ($a1 = GOT local + low half), in call order"""
    import capstone
    secs, syms = elf_sections(b)
    va, sz = syms[fn]
    tva, toff, tsz, _ = secs['.text']
    got = secs['.got'][0]
    gp = got + 0x7ff0

    def word(a):
        for sva, soff, ssz, h in secs.values():
            if h[1] != 8 and sva and sva <= a < sva + ssz:
                return struct.unpack('>I', b[soff + a - sva:soff + a - sva + 4])[0]
        return None
    md = capstone.Cs(capstone.CS_ARCH_MIPS, capstone.CS_MODE_MIPS32 + capstone.CS_MODE_BIG_ENDIAN)
    regs, out = {}, []
    for ins in md.disasm(b[toff + va - tva:toff + va - tva + sz], va):
        m, ops = ins.mnemonic, ins.op_str.split(', ')
        if m == 'lw' and len(ops) == 2 and ops[1].endswith('($gp)'):
            regs[ops[0]] = word(gp + int(ops[1][:-5], 0))
        elif m == 'addiu' and len(ops) == 3 and ops[0] == '$a1' and regs.get(ops[1]) is not None:
            a = (regs[ops[1]] + int(ops[2], 0)) & 0xffffffff
            for sva, soff, ssz, h in secs.values():
                if h[1] != 8 and sva and sva <= a < sva + ssz:
                    o = soff + a - sva
                    t = b[o:b.index(b'\0', o)].decode('ascii')
                    if re.match(r'^3FE[0-9]{5}[A-Z]{2,4}$', t):
                        out.append(t)
                    break
    return out


def cig_omcc():
    """libmib's ONU2-G default row: OMCC version (row offset 23, Ont2g_Init's `sb` of an immediate into gMibOnt2gDefRow+0x17)"""
    import capstone
    b = cig_bytes('usr/lib/libmib.so.0.0.0')
    secs, syms = elf_sections(b)
    va, sz = syms['Ont2g_Init']
    tva, toff = secs['.text'][0], secs['.text'][1]
    md = capstone.Cs(capstone.CS_ARCH_MIPS, capstone.CS_MODE_MIPS32 + capstone.CS_MODE_BIG_ENDIAN)
    imm, got = {}, []
    for ins in md.disasm(b[toff + va - tva:toff + va - tva + sz], va):
        m, ops = ins.mnemonic, ins.op_str.split(', ')
        if m == 'addiu' and len(ops) == 3 and ops[1] == '$zero':
            imm[ops[0]] = int(ops[2], 0) & 0xff
        elif m == 'sb' and len(ops) == 2 and ops[1].startswith('0x17(') and ops[0] in imm:
            got.append(imm[ops[0]])
        elif ops and ops[0] in imm and m not in ('sb', 'sh', 'sw'):
            imm.pop(ops[0], None)
    if got != [0xa0]:
        raise SystemExit('libmib Ont2g_Init: the OMCC stores read %r (one 0xa0 expected) — the extractor is wrong' % got)
    return got[0]


def from_w851():
    vos = cig_bytes('usr/lib/libvos.so.0.0.0')
    cfg = cig_bytes('etc/sys.cfg').decode('latin-1').split('\n')
    sw = [(i + 1, l.split('=', 1)[1].strip()) for i, l in enumerate(cfg) if l.startswith('SWVER=')]
    if len(sw) != 1 or not re.match(r'^3FE[0-9]{5}[A-Z]{4}[0-9]{2}$', sw[0][1]):
        raise SystemExit('%s/etc/sys.cfg: SWVER %r — not one 14-character Nokia software version' % (SRC_CIG, sw))
    swl, swv = sw[0]
    omcc = cig_omcc()
    mec = open(path(SRC_CIG + '/bin/MecMgr'), 'rb').read()
    if (CIG_TDE.encode() + b'\0') not in mec or b'EepEqVersionID is TDE\0' not in mec:
        raise SystemExit('%s/bin/MecMgr: the TDE part number / log line moved (W851)' % SRC_CIG)
    types = []                                       # (part number, provider or None, the evidence)
    for fn, isp in CIG_FUNCS:
        parts = cig_function_strings(vos, fn)
        if not parts:
            raise SystemExit('libvos %s: no part number read — the extractor is wrong' % fn)
        for t in parts:
            if len(t) == 12:                         # a 10-character prefix (3FE49715AF…) names no whole type: left out
                types.append((t, isp, 'libvos.so %s @0x%x' % (fn, elf_sections(vos)[1][fn][0])))
    types.append((CIG_TDE, 'Movistar', 'MecMgr "EepEqVersionID is TDE" (strncasecmp 12)'))
    want = {('3FE49715ACAA', 'Cox'), ('3FE49715ACAB', 'Cox'), ('3FE47211DHAA', 'Bouygues Telecom'),
            ('3FE49165BAAA', 'Bouygues Telecom'), ('3FE47211AFAA', 'BT Openreach'), ('3FE47211BFAA', 'BT Openreach'),
            ('3FE49165CBAA', 'BT Openreach'), ('3FE47211BFAB', 'BT Openreach'), ('3FE49165ACAA', None),
            ('3FE45458AFAA', 'Movistar')}
    if {(t, i) for t, i, _ in types} != want:
        raise SystemExit('libvos: the ONT types read %r are not the ten W851 read — re-read the image' % sorted(types))
    res = []
    for t, isp, ev in types:
        dash = '%s-%s-%s' % (t[:3], t[3:8], t[8:])  # Nokia's own way of writing a part number (MecMgr: '3FE-52959-DBAA')
        who = isp if isp else 'its 97CL AU variant'
        e = {'_label': 'Nokia SFU %s (CIG), %s — UNVERIFIED' % (dash, who), '_stack': 'cig', 'vendor_id': 'ALCL',
             'ont_version': t,
             'sw_version': swv, 'omcc': omcc,
             'source': 'UNVERIFIED (one vendor firmware image read statically, never an OLT session with this box): CIG '
                       'firmware for Nokia-branded SFUs, %s: %s (the ONT type), etc/sys.cfg:%d SWVER, libmib.so Ont2g_Init '
                       '(OMCC 0x%02X)' % (swv, ev, swl, omcc),
             'notes': ['UNVERIFIED: the firmware picks its %s behaviour when the unit\'s own ONT version starts with these 12 '
                       'characters; the last two (the ICS, e.g. 01) are on the box\'s label' % (isp or 'variant'),
                       'the vendor id ALCL is an inference (Nokia\'s 3FE part numbers); the equipment id is the box\'s own and '
                       'not in the firmware: enter it from the box',
                       'the software version is the one this image carries (a Nokia OLT pushed it as its planned version to '
                       'one tester); the operator may plan another']}
        if isp:
            e['isps'] = [isp]
        else:
            e['notes'].append('the firmware also requires its hardware function code 242 for this variant (a CIG G-97CL board; '
                              '"AU": INFERENCE, Australia)')
        res.append(e)
    return res


# ------------------------------------------------------------------------------------------------ W1439 PM4: a tester's HG8245H
# A tester's (label pavel) own read-out of his operator's Huawei HG8245H, typed by hand from the unit's `omcicmd mib show`
# (2026-12-01): no upload, no recording — the identity cells only, from the hex values he copied (his own readings beside them
# are not used). He masked the serial himself; it is not read. The equipment id is the four characters his hex gives ("245H"),
# not the box's marketing name.
SRC_PAVEL = 'firmware_stash/incoming_2026-12-01_pavel_hg8245h/hg8245h_omci_dumps.txt'
SRC_PAVEL_SHA256 = '29baee4be8cf9e0eb15b11afc7dbaf25d6b6994e1a40f4d0867d5f8bd86f7bda'


def from_w1439():
    import hashlib
    data = open(path(SRC_PAVEL), 'rb').read()
    if hashlib.sha256(data).hexdigest() != SRC_PAVEL_SHA256:
        raise SystemExit('%s is not the read-out W1439 read (sha256 differs)' % SRC_PAVEL)
    lines = data.decode('utf-8', 'replace').split('\n')

    def block(head):
        """the lines of the entity block that starts at `head` (a regular expression), up to the next block"""
        for i, l in enumerate(lines):
            if re.search(head, l):
                out = []
                for m in lines[i + 1:]:
                    if re.match(r'^(ME \d+ \(|SU_WAP>|U_WAP>)', m):
                        break
                    out.append(m)
                return i + 1, out
        raise SystemExit('%s: no block %r — the read-out moved; re-read it (W1439)' % (SRC_PAVEL, head))

    def att(blk, n, pat):
        """the hex of attribute n in a hand-typed block ("AttN <name>: <hex> …"), its bytes"""
        for l in blk[1]:
            m = re.match(r'^Att%d\b[^:]*:\s*([0-9a-fA-F ]+?)(?:\s*(?:=|\(|\.\.\.|$))' % n, l.strip())
            if m:
                h = m.group(1).replace(' ', '')
                if re.fullmatch(pat, h):
                    return bytes.fromhex(h)
        raise SystemExit('%s:%d: no attribute %d of the shape expected (W1439)' % (SRC_PAVEL, blk[0], n))

    def att_show(blk, n):
        """the hex of attribute n in an `omcicmd mib show` block ("AttN, AttSize = …, AttContent: <hex>")"""
        for l in blk[1]:
            m = re.match(r'^\s*Att%d, AttSize = 0x[0-9a-f]+, AttContent: ([0-9a-f ]+)$' % n, l)
            if m:
                return bytes.fromhex(m.group(1).replace(' ', ''))
        raise SystemExit('%s:%d: no attribute %d (W1439)' % (SRC_PAVEL, blk[0], n))
    onug, onu2g = block(r'^ME 256 \(ONU-G\):'), block(r'^ME 257 \(ONU2-G\):')
    img0, img1 = block(r'^ME 7 \(Software Image, instance 0\):'), block(r'omcicmd mib show meid 7 instid 1\s*$')
    vendor = att(onug, 1, r'[0-9a-f]{8}').decode('ascii')
    version = att(onug, 2, r'[0-9a-f]{2,28}').rstrip(b'\0').decode('ascii')
    model = att(onu2g, 1, r'[0-9a-f]{2,40}').rstrip(b'\0').decode('ascii')
    omcc = att(onu2g, 2, r'[0-9a-f]{2}')[0]
    sw0 = att(img0, 1, r'[0-9a-f]{2,28}').rstrip(b'\0').decode('ascii')
    sw1 = att_show(img1, 1).rstrip(b'\0').decode('ascii')
    if (vendor, model, omcc) != ('HWTC', '245H', 0xb0) or sw0 != sw1 or not re.fullmatch(r'V\dR\d{3}C\d{2}S\d{3}', sw0):
        raise SystemExit('%s: not the read-out W1439 read (%s %s 0x%02x %s / %s)' % (SRC_PAVEL, vendor, model, omcc, sw0, sw1))
    return [{
        '_label': 'Huawei HG8245H (a tester\'s read-out)', 'model': model, 'vendor_id': vendor, 'ont_version': version,
        'sw_version': sw0, 'sw_version2': sw1, 'omcc': omcc,
        'source': 'a tester\'s hand-typed read-out of his operator\'s unit (2026-12-01; no upload, no recording): %s lines %d '
                  '(ONU-G), %d (ONU2-G), %d and %d (the software images)' % (os.path.basename(SRC_PAVEL), onug[0], onu2g[0],
                                                                            img0[0], img1[0]),
        'notes': ['UNVERIFIED: typed by hand from the unit, selected entities only; no OLT session with this box was captured',
                  'the equipment id is the four characters "245H" the unit\'s ONU2-G holds (his hex), not "HG8245H"',
                  'both software images carry this version (his read-out of instances 0 and 1)']}]


# ------------------------------------------------------------------------------------------------ E: Nijika rel260606 bin/emulate
# W1460 part H2 (TASKS #878 item 3; IN10's evaluation §6 rank 6). The script's blocks are `flash set KEY VALUE` lines inside
# `emulate_<name>() { … }`; the keys are the Realtek stack's own, read as source R reads boa's (GPON_ONU_MODEL = the equipment id,
# HW_HWVER = the ONT version, OMCI_SW_VER1 / 2 = the software versions, PON_VENDOR_ID = the vendor id). Its other models are
# boxes the library already holds (the HG8240H5 under source N, whose software version this script contradicts — V5R019C00S105
# here, V5R019C00S125 there: left as N has it; the
# "EG8010Gv6" is source S's EG8010Hv6 with the same ONT and software versions — INFERENCE: a typo in the script) or no OEM ONT
# of a provider (the mod's own default, Skyworth / D-Link boxes from the earlier table); they are not read.
SRC_EMULATE = 'firmware_stash/incoming_2026-12-06_daniil_m110_odi/fw1_root/bin/emulate'
SRC_EMULATE_SHA256 = '6a0b4d17c7b2c0ce488c242223ab19e010ef6967a8c1cbf8f4725705a4156bed'
EMULATE_MODELS = ('hg8140h5', 'hg8145x6', 'g_240g_e')    # the functions read: emulate_<name>


def from_w1460():
    import hashlib
    data = open(path(SRC_EMULATE), 'rb').read()
    if hashlib.sha256(data).hexdigest() != SRC_EMULATE_SHA256:
        raise SystemExit('%s is not the script W1460 read (sha256 differs)' % SRC_EMULATE)
    lines = data.decode('utf-8', 'replace').split('\n')
    blocks, cur = {}, None
    for i, ln in enumerate(lines, 1):
        m = re.match(r'^emulate_([a-z0-9_]+)\(\)\s*\{', ln)
        if m:
            cur = blocks.setdefault(m.group(1), {'_line': i})
            continue
        if re.match(r'^\}', ln):
            cur = None
            continue
        m = re.match(r"^\s*flash set (\w+) '?([^']*?)'?\s*$", ln)
        if m and cur is not None:
            cur[m.group(1)] = m.group(2)
    out = []
    for name in EMULATE_MODELS:
        b = blocks.get(name)
        if not b or any(k not in b for k in ('PON_VENDOR_ID', 'GPON_ONU_MODEL', 'HW_HWVER', 'OMCI_SW_VER1', 'OMCI_SW_VER2')):
            raise SystemExit('%s: no complete emulate_%s block — the script moved; re-read it (W1460 H2)' % (SRC_EMULATE, name))
        e = {'model': b['GPON_ONU_MODEL'], 'vendor_id': b['PON_VENDOR_ID'], 'ont_version': b['HW_HWVER'],
             'sw_version': b['OMCI_SW_VER1']}
        if b['OMCI_SW_VER2'] != b['OMCI_SW_VER1']:
            e['sw_version2'] = b['OMCI_SW_VER2']
        e['source'] = 'Nijika mod (M110_sfp_ODI_260129 rel260606) bin/emulate:%d, emulate_%s' % (b['_line'], name)
        e['notes'] = ['UNVERIFIED: a third party\'s emulation table, never an OLT session or a dump of this box; no OMCC version '
                      'stated']
        out.append(e)
    return out


# ------------------------------------------------------------------------------------------------ assembly
FIELD_ORDER = ['label', 'model', 'vendor_id', 'ont_version', 'sw_version', 'sw_version2', 'omcc', 'uni_type', 'isps',
               'source', 'notes']
NAME_MAX = 24                                       # a library entry's name: a-z0-9_, at most 24 (omcid_library.c name_ok)
# W1189 §1.2: the stack a label device names — the maker's own software family where the library has it (INFERENCE: a maker's
# boxes run its stack; each stack's evidence is that maker's images); the CIG SFUs set `_stack` themselves (from_w851)
STACK_OF_VENDOR = {'HWTC': 'huawei', 'ZTEG': 'zte', 'FHTT': 'fiberhome'}
LABELS_ABOUT = ('The LABEL DEVICES of the persona library (W1189 §1.2; TASKS #486 P6; W1334: identity cells): the identity '
                'texts of operators\' ONT boxes, from public sources and testers\' own read-outs of their operators\' units '
                '(each entry\'s src says which) — the cells a source gives, by the coordinate the OLT reads '
                '(ident_cells.py: 256.1 ONU-G vendor id, 256.2 its version, 257.1 ONU2-G equipment id, 7.0.1 / 7.1.1 the software '
                'images\' versions, 257.2 the OMCC version) and, where a source gives it, the service point (the UNI kind). '
                'Evidence provisional, no match list: only the owner\'s pick (gpon.onu.persona) chooses one, and only then do '
                'its facts apply (W1189 §1.4 R6). Never a serial, password, MAC, key or LOID. WRITTEN ONLY BY gen_labels.py '
                '(never by hand); checked by test_library.py (make test-library); compiled into the one library by '
                'lib_dist.py.')


def label(e):
    if '_label' in e:                               # W681: the entry names itself (a model the source does not give)
        return e['_label']
    brand = BRANDS.get(e['vendor_id'])
    lab = e['model'] if not brand or e['model'].lower().startswith(brand.lower()) else '%s %s' % (brand, e['model'])
    if '_nijika' in e:
        lab += ' (%s OLT preset)' % e['_nijika']
    if e.get('uni_type'):
        lab += ' (%s)' % e['uni_type'].upper()
    return lab


def ident_key(e):
    return tuple(e.get(k) for k in ('model', 'vendor_id', 'ont_version', 'sw_version', 'sw_version2', 'omcc', 'uni_type',
                                     '_label'))


def source_entries():
    """every source's entries, one per identity, labelled and ordered (the OLT makers' boxes first)"""
    entries = from_boa() + from_stock_onu() + from_flash_table() + from_nijika() + from_unifi() + from_w681() + from_w766() + \
        from_w770() + from_w851() + from_w1062() + from_w1439() + from_w1460()
    # the same identity from two sources is ONE entry naming both; a different version is its own entry
    merged = {}
    for e in entries:
        k = ident_key(e)
        if k in merged:
            m = merged[k]
            m['source'] = m['source'] + ' + ' + e['source']
            for isp in e.get('isps', []):
                m.setdefault('isps', [])
                if isp not in m['isps']:
                    m['isps'].append(isp)
            continue
        merged[k] = dict(e)
    out = list(merged.values())
    for e in out:
        e['label'] = label(e)
    # two entries with the same label: tell them apart by what differs (the provider first, then the software version)
    by = {}
    for e in out:
        by.setdefault(e['label'], []).append(e)
    for lab, group in by.items():
        if len(group) < 2:
            continue
        for e in group:
            e['label'] = '%s — %s' % (lab, e.get('sw_version') or e.get('ont_version'))
    first = ['HWTC', 'ZTEG', 'ALCL', 'FHTT']
    out.sort(key=lambda e: (first.index(e['vendor_id']) if e['vendor_id'] in first else len(first),
                            BRANDS.get(e['vendor_id'], '~' + e['vendor_id']).lower(), e.get('model', '').lower(), e['label']))
    return out


# ---- names (test_library.py re-runs name_of over the committed file: a rule change that moves a name fails there)
def cell_version(cell):
    """a version cell's text — its own, or its exact bytes' up to the padding (None: no value)"""
    cell = cell or {}
    if isinstance(cell.get('text'), str):
        return cell['text']
    h = cell.get('hex')
    if isinstance(h, str) and len(h) % 2 == 0 and all(ch in '0123456789abcdefABCDEF' for ch in h):
        return bytes.fromhex(h).rstrip(b'\0 ').decode('latin-1')
    return None


def cell_text(x, coord):
    """a label device's cell as its text (None = it states none)"""
    return (x['identity'].get(coord) or {}).get('text')


def uni_of(x):
    """a label device's UNI kind (pptp | veip | None) from its service point"""
    return {11: 'pptp', 329: 'veip'}.get((x.get('service_point') or {}).get('class'))


def view(x):
    """the naming view of a source entry, or of a label device — as labels.json holds it (identity cells) or as the library
    does (lib_dist's compiled entry: its `cells`, uni_type). The compiled form's one user: test_library.py's naming
    check on the label devices its data mutants take from the COMPILED document (mutants(); W1334 §5.1 C6 — the branch stays,
    its clean control in test_library ends at BROKEN PROBE without it)"""
    if 'identity' in x:
        return {'vendor_id': cell_text(x, '256.1'), 'model': cell_text(x, '257.1'), 'ont_version': cell_text(x, '256.2'),
                'sw_version': cell_text(x, '7.0.1'), 'uni_type': uni_of(x), 'label': x['label']}
    if 'cells' in x:
        c = {k: v for k, v in x['cells'].items() if isinstance(v, dict)}
        return {'vendor_id': (c.get('256.1') or {}).get('text'), 'model': (c.get('257.1') or {}).get('text'),
                'ont_version': (c.get('256.2') or {}).get('text'), 'sw_version': cell_version(c.get('7.0.1')),
                'uni_type': x.get('uni_type'), 'label': x['label']}
    return {'vendor_id': x['vendor_id'], 'model': x.get('model'), 'ont_version': x.get('ont_version'),
            'sw_version': x.get('sw_version'), 'uni_type': x.get('uni_type'), 'label': x['label']}


def slug(s):
    return re.sub(r'[^a-z0-9]+', '_', s.lower()).strip('_')


def base_name(v):
    if v['model']:
        b = slug(v['model'])
    else:                                           # the source gives no model: the label's head, its brand word dropped
        head = re.split(r' — | \(|, ', v['label'])[0]
        brand = BRANDS.get(v['vendor_id'])
        if brand and head.lower().startswith(brand.lower() + ' '):
            head = head[len(brand) + 1:]
        b = slug(head)
    return (v['vendor_id'].lower() + '_' + b)[:NAME_MAX].rstrip('_')


def _suffixes(vals, room):
    """the whole values (alnum) when they all fit, else the shortest tails that tell them apart — None if none does"""
    t = [re.sub(r'[^a-z0-9]', '', x.lower()) for x in vals]
    if all(len(x) <= room for x in t) and len(set(t)) == len(t):
        return t
    for n in range(4, room + 1):
        c = [x[-n:] for x in t]
        if len(set(c)) == len(c):
            return c
    return None


def name_of(views):
    """the name of each view, in order — ValueError when a group of boxes cannot be told apart within NAME_MAX"""
    base = [base_name(v) for v in views]
    names = list(base)
    groups = {}
    for i, b in enumerate(base):
        groups.setdefault(b, []).append(i)
    for b, idx in groups.items():
        if len(idx) < 2:
            continue
        room = NAME_MAX - len(b) - 1
        done = False
        for f in ('sw_version', 'uni_type', 'ont_version'):          # a field every member has, all different: all suffixed
            vals = [views[i][f] for i in idx]
            if all(vals) and len(set(vals)) == len(vals):
                sfx = _suffixes(vals, room)
                if sfx:
                    for i, s in zip(idx, sfx):
                        names[i] = b + '_' + s
                    done = True
                    break
        if done:
            continue
        rest = idx[1:]                              # else the first keeps the name, each other one by what differs from it
        tags = []
        for i in rest:
            v0, v = views[idx[0]], views[i]
            tag = next((v[f] for f in ('sw_version', 'uni_type', 'ont_version') if v[f] and v[f] != v0[f]), None)
            tags.append(tag or ('olt' if 'OLT preset' in v['label'] and 'OLT preset' not in v0['label'] else None))
        sfx = _suffixes(tags, room) if all(tags) else None
        if not sfx:
            raise ValueError('boxes named %s cannot be told apart: %s' % (b, [views[i]['label'] for i in idx]))
        for i, s in zip(rest, sfx):
            names[i] = b + '_' + s
    if len(set(names)) != len(names):
        raise ValueError('two label devices would share a name: %s' % sorted(n for n in names if names.count(n) > 1))
    return names


# ---- the label devices
def device_of(e, name):
    """a source entry as a label device: its values as identity cells, by the coordinate the OLT reads (ident_cells.py)"""
    ident = {'256.1': {'text': e['vendor_id']}}
    for coord, src in (('256.2', 'ont_version'), ('257.1', 'model')):
        if e.get(src):
            ident[coord] = {'text': e[src]}
    if 'omcc' in e:
        ident['257.2'] = {'v': e['omcc']}
    for coord, src in (('7.0.1', 'sw_version'), ('7.1.1', 'sw_version2')):
        if e.get(src):
            ident[coord] = {'text': e[src]}
    d = {'name': name, 'label': e['label'], 'evidence': 'provisional'}
    st = e.get('_stack') or STACK_OF_VENDOR.get(e['vendor_id'])
    if st:
        d['engine'] = st
    d['identity'] = ident
    if 'uni_type' in e:
        d['service_point'] = {'class': {'pptp': 11, 'veip': 329}[e['uni_type']]}
    if e.get('isps'):
        d['operators'] = list(e['isps'])
    d['src'] = e['source']
    if e.get('notes'):
        d['note'] = ' · '.join(e['notes'])
    return d


def boxes_of_devices():
    """{(vendor id, equipment id): (name, cells)} of devices.d — the boxes a device already is, each as the library holds it
    (lib_dist.device_views: the device with its model document's cells)"""
    import lib_dist
    out = {}
    for d in lib_dist.device_views(HERE):
        c = d.get('cells') or {}
        v, q = (c.get('256.1') or {}).get('text'), (c.get('257.1') or {}).get('text')
        if v and q:
            out[(v, q)] = (d['name'], c)
    return out


def same_box(e, cells):
    """[text] — where a source entry's texts differ from the device's (its label cells; its software images: with an ME 7
    picture the committed + active image's version stands for sw_version, without one image 0's and image 1's own)"""
    import ident_cells
    sw = {}
    if ident_cells.picture(cells):
        ca = [i for i in (0, 1) if cells['7.%d.2' % i]['v'] and cells['7.%d.3' % i]['v']]
        if ca:
            sw['sw_version'] = cell_version(cells.get('7.%d.1' % ca[0]))
    else:
        for i, k in ((0, 'sw_version'), (1, 'sw_version2')):
            if cell_version(cells.get('7.%d.1' % i)) is not None:
                sw[k] = cell_version(cells.get('7.%d.1' % i))
    bad = []
    for k in ('ont_version', 'sw_version', 'sw_version2'):
        have = (cells.get('256.2') or {}).get('text') if k == 'ont_version' else sw.get(k)
        if e.get(k) and have is not None and e[k] != have:
            bad.append('%s %r, the device %r' % (k, e[k], have))
        elif e.get(k) and have is None:
            bad.append('%s %r, the device has none' % (k, e[k]))
    return bad


def build():
    """-> (the labels.json document, [superseded text], [problem text])"""
    boxes = boxes_of_devices()
    kept, sup, bad = [], [], []
    for e in source_entries():
        k = (e['vendor_id'], e.get('model'))
        if k in boxes:
            name, cells = boxes[k]
            diff = same_box(e, cells)
            sup.append('%s = device %s (%s)' % (e['label'], name, 'its texts equal' if not diff else '; '.join(diff)))
            if diff:
                bad.append('device %s: its identity cells differ from its source %s: %s' % (name, e['source'], '; '.join(diff)))
            continue
        kept.append(e)
    names = name_of([view(e) for e in kept])
    return {'about': LABELS_ABOUT, 'devices': [device_of(e, n) for e, n in zip(kept, names)]}, sup, bad


def dump(doc):
    return json.dumps(doc, indent=1, ensure_ascii=False) + '\n'


def moved(old, new):
    """[text]: the boxes whose name differs between two labels.json documents, and the ones only one holds"""
    def key(d):
        v = view(d)
        return (v['vendor_id'], v['model'], v['ont_version'], v['sw_version'], cell_text(d, '7.1.1'), uni_of(d),
                (d['identity'].get('257.2') or {}).get('v'))
    a = {key(d): d['name'] for d in old.get('devices', [])}
    b = {key(d): d['name'] for d in new.get('devices', [])}
    out = ['name would move: %s -> %s (%s)' % (a[k], b[k], k) for k in a if k in b and a[k] != b[k]]
    out += ['gone: %s %s' % (a[k], k) for k in a if k not in b]
    out += ['new: %s %s' % (b[k], k) for k in b if k not in a]
    return out


def main():
    global TOP
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--top', default=None, help='the checkout holding the sources')
    ap.add_argument('--out', default=OUT)
    ap.add_argument('--check', action='store_true', help='re-derive and compare with the committed file')
    a = ap.parse_args()
    if a.top:
        TOP = os.path.abspath(a.top)
    try:
        doc, sup, bad = build()
    except SourceMissing as e:
        print('gen_labels: SOURCE ABSENT %s under %s — the label devices are NOT re-derived (this is not a pass)' % (e, TOP),
              file=sys.stderr)
        return 3
    except ImportError as e:
        print('gen_labels: %s — the label devices are NOT re-derived (this is not a pass)' % e, file=sys.stderr)
        return 3
    except ValueError as e:
        print('gen_labels: %s' % e, file=sys.stderr)
        return 1
    for s in sup:
        print('gen_labels: one entry per box: %s' % s)
    for b in bad:
        print('gen_labels: FAIL %s' % b, file=sys.stderr)
    text = dump(doc)
    if a.check:
        try:
            old_text = open(a.out, encoding='utf-8').read()
        except OSError as e:
            print('gen_labels --check: %s: %s' % (a.out, e), file=sys.stderr)
            return 1
        if old_text != text:
            for m in moved(json.loads(old_text), doc):
                print('gen_labels --check: %s' % m, file=sys.stderr)
            print('gen_labels --check: %s differs from what the sources give — re-run gen_labels.py and read the diff'
                  % a.out, file=sys.stderr)
            return 1
        print('gen_labels --check: %s = the sources (%d label devices, %d box(es) a device holds)' % (
            os.path.relpath(a.out, HERE), len(doc['devices']), len(sup)))
        return 1 if bad else 0
    if bad:
        return 1
    open(a.out, 'w', encoding='utf-8').write(text)
    print('wrote %s: %d label devices' % (a.out, len(doc['devices'])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
