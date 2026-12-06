#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fake_mib.py — a scripted omcid that answers `md` and `meg` in the REAL 7.5.1 text format (P2 model tests, TASKS #486).

    fake_mib.py --dir <root>/tmp/pipe --mib <scenario.json> --log <requests.jsonl> [--desc omcid751_me.json]
    fake_mib.py --render-md  --mib <scenario.json>             (print the md reply, exit)
    fake_mib.py --render-meg C I --mib <scenario.json>          (print the meg reply, exit)
    fake_mib.py --dir … --log … --replay fixtures/real_stock2   (serve CAPTURED replies verbatim: md.txt, meg_<C>_<I>.txt;
                                                               a missing ME -> err_meg_171_1.txt (-11), a class md does
                                                               not list -> err_meg_999_0.txt (-8))

WHY NOT fake_omcid.py (src/vlan_me/sbx): its `meg` layout ("errorcode=0" first, "class C instance I", " N name = 0x..")
was INFERENCE from Wake's parser; the real reply (captured on the bench spare running stock2, fixtures/real_stock2/) is
different in every line — see IMPL_P2_MODEL.md §3. This fake reuses the same pipe protocol (lib_cli's tPipe thread,
SPEC_PIPES.md §1.2: open cmd O_RDONLY blocking, read to EOF, open ack O_WRONLY blocking, write, close) and renders:

  md   "Found %d Managed Entities in the MIB:" + the +---/| table (| %8d | %5d (0x%04x) | <class name>[ (hidden)])
       + "errorcode=0"                                                     — DATA: fixtures/real_stock2/md.txt
  meg  "Class ID    = %d (%s)" / "Instance ID = %d" / "Upload      = yes|no" / "Alarms      = -|28 bytes" / 79 dashes,
       per printed attribute "%2u %-25s %5db %-5s<props>" then "   <value>" then 79 dashes; the legend; "" ;
       "errorcode=0". Values: size 1/2/4 without P -> "0x%0*x (%u|%d)"; P (no swap) -> "0x%02x " per byte, then a line
       of the bytes as text (printable 0x20-0x7e as is, else \\x%02X); table (T) -> "0x%02x " per byte, "\\n   " after
       each row; other sizes -> "0x%02x " per byte.                          — DATA: every captured ME, re-rendered
       byte for byte by model_test.py --fidelity; the table layout is DATA(dis) of stock2's omcid @0x40495e-0x40499e
       (a row per line: `(i+1) % size == 0` -> "\\n   ") but no populated table was captured (INFERENCE for that case).
  a missing ME: "errorcode=-11" (unknown instance) / "errorcode=-8" (class not defined), then the legend and a trailing
       "errorcode=0"                                                          — DATA: captured (meg 11 5 / meg 999 0).
  anything else (mec, meads, med, rmr, …): "errorcode=-1 (unknown command)" — the model must never send them, and the
       request log (one JSON line per request) lets the test assert it.

The class/attribute tables (names, sizes, formats, props, which attributes meg prints) come from omcid751_me.json
(medesc.py over stock2's omcid). SCENARIO (JSON): {"mib": [[class, inst, {"<attr>": "hex bytes" | ["row hex", ...]}],
...], "hang_after": N, "hang_read_after": N}; an attribute not given is all zero bytes; a table not given is empty.
hang_after N: after N requests the fake stops OPENING the cmd FIFO (a client meets no reader: omci_pipe fails at once);
hang_read_after N (TASKS #583): request N+1 is READ and never answered (the ack FIFO is never opened) — a stuck omcid as the
live unit had it on 2026-10-08 (its pipe thread took the request and hung): a client waits its first-byte limit.
mib_reset_after N (W760): while request N+1 is being answered, the OLT resets the MIB — the fake writes <dir>/../last_mib_reset
(omci_ngd's file: CLOCK_MONOTONIC s) before its reply, so omci_pipe's MIB-quiet gate refuses every later request for 15 s.
"""
import argparse, json, os, re, signal, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
DASH = '-' * 79
LEGEND = ('R - Readable          O - Not supported (optional)\n'
          'W - Writable          E - Excluded from MIB upload (template)\n'
          'S - set-by-create     T - Table\n'
          'A - Send AVC          V - Volatile\n'
          'U - No upload         P - No swap\n'
          'N - Not suported      Y - Partly supported\n'
          'N - No swap\n')
MD_RULE = '+----------+----------------+--------------------------------------------------'
PRINTED_BIT = 0x4          # medesc.py: an attribute is printed when its OMCC mask has bit 2 (INFERENCE, proven on captures)


def hexbytes(s):
    s = s.replace('0x', ' ').split()
    out = []
    for t in s:
        if len(t) % 2: t = '0' + t
        out += [int(t[i:i + 2], 16) for i in range(0, len(t), 2)]
    return out


# ------------------------------------------------------------------ the renderers (shared with src/vlan_me/sbx/fake_omcid.py)
def render_md(desc, keys):
    """the md reply for the MEs `keys` ((class, instance) pairs); desc = omcid751_me.json's "classes" """
    rows = sorted(keys)
    s = ['Found %d Managed Entities in the MIB:' % len(rows), MD_RULE, '| Class id |  Instance id   | Class name', MD_RULE]
    for c, i in rows:
        d = desc.get(str(c))
        nm = d['name'] if d else 'Managed entity %d' % c
        if d and d['flags'] & 1: nm += ' (hidden)'
        s.append('| %8d | %5d (0x%04x) | %s' % (c, i, i, nm))
    s.append(MD_RULE)
    return '\n'.join(s) + '\nerrorcode=0\n'


def render_value(a, v):
    """one attribute's value lines; v = "hex bytes" (None: all zero) or, for a table, a list of row "hex bytes" """
    size, prop, fmt = a['size'], a['prop'], a['fmt']
    if 'T' in prop:
        rows = v if isinstance(v, list) else []
        out = '   '
        for r in rows:
            b = hexbytes(r)
            if len(b) != size: raise ValueError('row width %d != %d' % (len(b), size))
            out += ''.join('0x%02x ' % x for x in b) + '\n   '
        return out + '\n'
    b = hexbytes(v) if isinstance(v, str) else [0] * size
    if len(b) != size: raise ValueError('attr %d width %d != %d' % (a['n'], len(b), size))
    if 'P' in prop:
        txt = ''.join(chr(x) if 0x20 <= x < 0x7f else '\\x%02X' % x for x in b)
        return '   ' + ''.join('0x%02x ' % x for x in b) + '\n   ' + txt + '\n'
    if size in (1, 2, 4):
        n = 0
        for x in b: n = (n << 8) | x
        dec = n - (1 << (8 * size)) if fmt == 'SINT' and n >= (1 << (8 * size - 1)) else n
        return '   0x%0*x (%d)\n' % (2 * size, n, dec)
    return '   ' + ''.join('0x%02x ' % x for x in b) + '\n'


def render_meg(desc, c, i, vals):
    """the meg reply; vals = {attr number: value as render_value takes it}, None = no such instance"""
    d = desc.get(str(c))
    if d is None: return 'errorcode=-8\n' + LEGEND + '\nerrorcode=0\n'
    if vals is None: return 'errorcode=-11\n' + LEGEND + '\nerrorcode=0\n'
    s = 'Class ID    = %d (%s)\nInstance ID = %d\nUpload      = %s\nAlarms      = ' % (
        c, d['name'], i, 'no' if d['flags'] & 1 else 'yes')
    if d['flags'] & 2:
        s += ''.join('0x00 ' + ('\n              ' if k == 13 else '') for k in range(28)) + '\n'
    else:
        s += '-\n'
    s += DASH + '\n'
    for a in d['attrs']:
        if not a['omcc_mask'] & PRINTED_BIT: continue
        s += '%2u %-25s %5db %-5s%s\n' % (a['n'] - 1, a['name'], a['size'], a['fmt'], a['prop'])
        s += render_value(a, vals.get(a['n'])) + DASH + '\n'
    return s + LEGEND + '\nerrorcode=0\n'


# ------------------------------------------------------------------ the STRUCTURED renderer (TASKS #632 N1.2 / N1.3)
# OUR omcid's ubus API answers mib.dump with the SAME record the text above prints (one collector, omcid_cli.h "THE SHARED CORE";
# proven equal on the real daemon by tools/omcid_exec_diff/api_xdiff.py A2). These build that dump (STATUS_SCHEMA §26) from the
# same ME data the text renderers print, so a consumer can be run on BOTH paths from one scenario (the "dual fake",
# DESIGN_N1 §4 N1.2 (i)); tools/fake_omcid_ubus.uc serves it on the image's ubusd.
# D38 (W815): the daemon marks nothing — every value in clear, no "secret" / "masked" member (until W815 a credential
# carried "secret": true here too, from a copy of the rule, api_secret)


def api_dump(desc, items, hidden=()):
    """items: [(class, inst, vals)] (vals as render_meg takes them) -> the mib.dump reply's data {gen, seq, data_sync, omcc,
    me_count, mes, classes}; a class desc does not know is left out (omcid's MIB cannot hold one)"""
    mes, classes = [], {}
    for c, i, vals in sorted(items, key=lambda x: (x[0], x[1])):
        d = desc.get(str(c))
        if d is None:
            continue
        attrs, meta = {}, []
        for a in d['attrs']:
            if not a['omcc_mask'] & PRINTED_BIT:
                continue
            v = vals.get(a['n'])
            if 'T' in a['prop']:
                o = {'rows': [bytes(hexbytes(r)).hex() for r in (v if isinstance(v, list) else [])]}
            else:
                o = {'raw': bytes(hexbytes(v) if isinstance(v, str) else [0] * a['size']).hex()}
            attrs[str(a['n'])] = o
            meta.append({'n': a['n'], 'name': a['name'], 'size': a['size'], 'fmt': a['fmt'], 'props': a['prop']})
        upload = 'no' if (d['flags'] & 1 or (c, i) in hidden) else 'yes'
        mes.append({'class': c, 'inst': i, 'upload': upload, 'origin': 'template',
                    'alarms': '00' * 28 if d['flags'] & 2 else None, 'attrs': attrs})
        # r684 part MB2: whose the layout is (omcid_cli.c omcid_mer_collect): omcid's first unless the scenario states otherwise
        classes[str(c)] = {'name': d['name'], 'flags': d['flags'], 'layout': d.get('layout', 1),
                           'added': list(d.get('added', [])), 'attrs': meta}
    ds = 0
    for m in mes:
        if m['class'] == 2 and m['inst'] == 0 and '1' in m['attrs']:
            ds = int(m['attrs']['1']['raw'], 16)
    return {'gen': 1, 'seq': 0, 'data_sync': ds, 'omcc': 160, 'me_count': len(mes), 'mes': mes, 'classes': classes}


def meg_to_api(text):
    """one CAPTURED meg reply -> (ME, class meta) as mib.dump gives it, or None for an error reply (a reference parser of the
    text, independent of model.uc's)"""
    if text.startswith('errorcode='):
        return None
    lines = text.split('\n')
    m = re.match(r'Class ID    = (\d+) \((.*)\)$', lines[0])
    cls, name = int(m.group(1)), m.group(2)
    inst = int(lines[1][14:])
    upload = lines[2][14:]
    ap = text.index('\nAlarms      = ') + 15
    al = text[ap:text.index('\n' + DASH, ap)]
    alarms = None if al.strip() == '-' else ''.join(re.findall(r'0x([0-9a-f]{2})', al))
    blocks = text.split('\n' + DASH + '\n')
    attrs, meta = {}, []
    for b in blocks[1:-1]:
        hdr, _, val = b.partition('\n')
        ln = len(hdr)
        n = int(hdr[:2]) + 1
        size, fmt, props, aname = int(hdr[ln - 23:ln - 18]), hdr[ln - 16:ln - 11].strip(), hdr[ln - 11:], hdr[3:ln - 24].strip()
        if 'T' in props or fmt == 'TBL':
            if 'table get error' in val:
                o = {'error': val.strip()}
            else:
                t = ''.join(re.findall(r'0x([0-9a-f]{2})', val))
                o = {'rows': [t[k:k + 2 * size] for k in range(0, len(t), 2 * size)]}
        elif 'P' not in props and size in (1, 2, 4):
            o = {'raw': re.match(r'   0x([0-9a-f]+) \(', val).group(1)}
        else:
            o = {'raw': ''.join(re.findall(r'0x([0-9a-f]{2})', val.split('\n')[0]))}
        attrs[str(n)] = o
        meta.append({'n': n, 'name': aname, 'size': size, 'fmt': fmt, 'props': props})
    return ({'class': cls, 'inst': inst, 'upload': upload, 'origin': 'template', 'alarms': alarms, 'attrs': attrs},
            {'name': name, 'flags': 0, 'layout': 1, 'added': [], 'attrs': meta})   # (stock2: one layout, no identity)


def api_dump_from_texts(md_text, meg_of):
    """the captured replies (md + meg_of(class, inst) -> text) -> the mib.dump data; an ME md lists whose meg answers an error
    (the capture's 65530/0) is not in it: one snapshot cannot list an ME it does not hold"""
    rows = []
    for l in md_text.split('\n'):
        mm = re.match(r'\|\s+(\d+) \|\s+(\d+) \(0x', l)
        if mm:
            rows.append((int(mm.group(1)), int(mm.group(2))))
    mes, classes = [], {}
    for c, i in rows:
        x = meg_to_api(meg_of(c, i))
        if x is None:
            continue
        mes.append(x[0])
        classes.setdefault(str(c), x[1])
    ds = 0
    for m in mes:
        if m['class'] == 2 and m['inst'] == 0:
            ds = int(m['attrs']['1']['raw'], 16)
    return {'gen': 1, 'seq': 0, 'data_sync': ds, 'omcc': 160, 'me_count': len(mes), 'mes': mes, 'classes': classes}


class Mib:
    def __init__(self, spec, desc):
        self.desc = json.loads(json.dumps(desc['classes']))
        # a scenario may change an attribute's width ({"desc_override": {"262": {"1": 4}}}) to test the model's refusal
        # of an unknown layout; the value given for that attribute must then have the new width
        for c, over in spec.get('desc_override', {}).items():
            for a in self.desc[c]['attrs']:
                if str(a['n']) in over: a['size'] = over[str(a['n'])]
        # a class printed in another layout ({"desc_attrs": {"336": [rows]}}, the omcc a4 check) — or one omcid's table lacks
        # (a class of the identity's own: an entry is made) — and (r684 part MB2) whose layout the dump states it is
        # ({"stated": {"336": {"layout": 2}, "7": {"added": [5, 6]}}}: omcid_cli.c omcid_mer_collect's layout / added)
        for c, rows in (spec.get('desc_attrs') or {}).items():
            self.desc.setdefault(c, {'name': 'Class %s' % c, 'flags': 0})['attrs'] = rows
        for c, st in (spec.get('stated') or {}).items():
            self.desc[c].update(st)
        self.me = {}
        for c, i, attrs in spec.get('mib', []):
            self.me[(int(c), int(i))] = {int(a): v for a, v in attrs.items()}

    def md(self):
        return render_md(self.desc, self.me)

    def value(self, a, v):
        return render_value(a, v)

    def meg(self, c, i):
        return render_meg(self.desc, c, i, self.me.get((c, i)))

    def api(self, hidden=()):
        """this MIB as OUR omcid's mib.dump gives it (the structured renderer above)"""
        return api_dump(self.desc, [(c, i, v) for (c, i), v in self.me.items()], hidden)

    def run(self, line):
        w = line.split()
        if not w: return ''
        try:
            if w[0] == 'md' and len(w) == 1: return self.md()
            if w[0] == 'meg' and len(w) == 3: return self.meg(int(w[1], 0), int(w[2], 0))
        except ValueError:
            return 'errorcode=-1\n'
        return 'errorcode=-1 (unknown command)\n'


class Replay:
    """the captured stock2 replies, byte for byte"""
    def __init__(self, d):
        self.d = d
        self.md_txt = open(os.path.join(d, 'md.txt')).read()
        self.classes = set()
        for l in self.md_txt.split('\n'):
            if l.startswith('|') and l[1:10].strip().isdigit(): self.classes.add(int(l[1:10]))

    def api(self, hidden=()):
        """the capture as mib.dump would give it (the text parsed by the reference parser above)"""
        return api_dump_from_texts(self.md_txt, lambda c, i: self.run('meg %d %d' % (c, i)))

    def run(self, line):
        w = line.split()
        if w == ['md']: return self.md_txt
        if len(w) == 3 and w[0] == 'meg' and w[1].isdigit() and w[2].isdigit():
            f = os.path.join(self.d, 'meg_%d_%d.txt' % (int(w[1]), int(w[2])))
            if os.path.exists(f): return open(f).read()
            e = 'err_meg_171_1.txt' if int(w[1]) in self.classes or int(w[1]) == 171 else 'err_meg_999_0.txt'
            return open(os.path.join(self.d, e)).read()
        return 'errorcode=-1 (unknown command)\n'


def serve(a, mib, hang, hang_read=None, reset_after=None):
    signal.signal(signal.SIGPIPE, signal.SIG_IGN)            # omcid ignores SIGPIPE (SPEC_PIPES §1.5)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    os.makedirs(a.dir, exist_ok=True)
    cmd, ack = os.path.join(a.dir, 'omci_0_cmd'), os.path.join(a.dir, 'omci_0_ack')
    for p in (cmd, ack):
        try: os.mkfifo(p, 0o666)
        except FileExistsError: pass
    log = open(a.log, 'w')
    t0, n = time.monotonic(), 0
    while True:
        if hang is not None and n >= hang:
            time.sleep(3600); continue
        fd = os.open(cmd, os.O_RDONLY)
        buf = b''
        while len(buf) < 64000:
            b = os.read(fd, 64000 - len(buf))
            if not b: break
            buf += b
        os.close(fd)
        if not buf:
            time.sleep(0.05); continue
        text = buf.decode('latin1')
        lines = [x for x in text.split('\n') if x.strip()]
        for line in lines:
            log.write(json.dumps({'i': n, 't': round(time.monotonic() - t0, 3), 'req': line}) + '\n')
        log.flush()
        n += 1
        if hang_read is not None and n - 1 >= hang_read:
            while True: time.sleep(3600)                          # read, never answered (ack never opened)
        reply = ''.join(mib.run(x) for x in lines)
        if reset_after is not None and n - 1 == reset_after:     # W760: the OLT's MIB reset arrives during this request
            rf = os.path.join(a.dir, '..', 'last_mib_reset')
            with open(rf + '.tmp', 'w') as fh: fh.write('%d\n' % int(time.monotonic()))
            os.rename(rf + '.tmp', rf)
        fd = os.open(ack, os.O_WRONLY)
        try:
            v = reply.encode('latin1'); off = 0
            while off < len(v): off += os.write(fd, v[off:])
        except BrokenPipeError:
            pass
        os.close(fd)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dir'); ap.add_argument('--log')
    ap.add_argument('--mib')
    ap.add_argument('--replay')
    ap.add_argument('--desc', default=os.path.join(HERE, '..', '..', 'omcid', 'me_desc', 'omcid751_me.json'))
    ap.add_argument('--render-md', action='store_true')
    ap.add_argument('--render-meg', nargs=2, type=int)
    a = ap.parse_args()
    if a.replay:
        spec, mib = {}, Replay(a.replay)
    else:
        if not a.mib: ap.error('--mib or --replay')
        spec = json.load(open(a.mib))
        mib = Mib(spec, json.load(open(a.desc)))
    if a.render_md:
        sys.stdout.write(mib.md()); return 0
    if a.render_meg:
        sys.stdout.write(mib.meg(*a.render_meg)); return 0
    if not a.dir or not a.log:
        ap.error('--dir and --log are required to serve')
    try:
        serve(a, mib, spec.get('hang_after'), spec.get('hang_read_after'), spec.get('mib_reset_after'))
    except SystemExit:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
