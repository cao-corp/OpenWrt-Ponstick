#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""status_check.py — the omci-ng/1 status-document validator (task #452, W481) and personal-data stripper (D12, W484;
secrets: TASKS #521).

    status_check.py --tool <one of TOOLS> [--canary TEXT]... [--canaries-file F] <doc.json>
    status_check.py --all <dir> [--newer-than F] [--selftest]   every <dir>/<tool>/<tool>.json with its <tool>.canaries
                                                   (test-status-json); a document older than F is BROKEN PROBE. A producer
                                                   may add VARIANTS beside it, <tool>.<variant>.json (e.g. boot.incomplete
                                                   .json): each is validated the same way, with the same canaries; the
                                                   <tool>.json itself stays required (the strip tests read only it)
    status_check.py --selftest-synthetic             for each tool, a document built from the schema itself (every field
                                                   present, nullable ones non-null): it must validate, and the stripper
                                                   self-test must pass on it (test-common-status; no producer needed)
    status_check.py --strip-personal [--keep-personal] --tool <tool> <doc.json>
                                                   print the document with every field that is NOT classed `diagnostic`
                                                   removed (personal AND secret fields AND keys the schema does not know:
                                                   fail closed); --keep-personal (the user CONSENTED) keeps the `personal`
                                                   fields too — `secret` ones go in BOTH modes. rc 0 printed · 2 the input is
                                                   not a JSON object (nothing printed). For the logger (task #453) and every
                                                   other path that takes a document OFF the unit.

Checks, per document (each failure is one line; rc 0 = none, 1 = a failure, 2 = BROKEN PROBE: a file missing):
  · it parses with python's json, is one object ending in a newline;
  · the envelope: exactly schema/tool/version/pid/<tool>/uptime_s/updated_s at top level, schema "omci-ng/1", tool
    as expected, and the LAST two keys are uptime_s, updated_s (the producers' unchanged-bytes rule relies on it);
  · the section conforms to status_schema_v1.json: every key present with its type (null only where declared),
    no key the schema does not know (an addition goes into the schema file AND STATUS_SCHEMA.md together);
  · no secret OUTSIDE a `secret` field: with every value of a field the schema classes `secret` removed (D12 as amended
    2026-10-01, TASKS #521: a document may KEEP a credential for LuCI, marked — class `secret`, and the producer's
    "secret": true beside it), no key matching FORBIDDEN_KEY anywhere (the bool marker key "secret" excepted), no string
    that looks like a raw byte dump (>= 32 hex digits), and none of the canaries (LOID/passwords planted in the
    producer's inputs) in the text — verbatim or as hex.
The schema itself is checked at import: every leaf must read "<type>|<class>" with class diagnostic, personal or secret
(D12); a leaf without one is a BROKEN schema (rc 2), so no field can be added unclassed.
--selftest also proves the stripper on each passing document, in BOTH modes, through the CLI (--strip-personal [--keep-
personal]), not the function: a marker planted in every personal field must be gone (kept with --keep-personal), one
planted in every secret field must be gone in both, every diagnostic value must be kept, an unknown key must be dropped.
Library use: validate_text(text, tool, canaries) / validate_doc(obj, tool, canaries) -> list of error strings;
persona_of_dir(dir) -> (persona, pid, file): THE host reader of a status directory's identity in force (persona.json; an older
image's omcid.json member); persona_of_doc(doc) -> the member of ONE such document (a report's line), by the same rule;
owner_of_dir(dir) -> (owner, pid, file) / owner_of_doc(doc) -> owner: THE host reader of the owner's settings as read
(owner.json's member `owner` {changes, changes_n}; an older image's: the members inside its persona — W1419 P1);
strip_personal(doc, tool, keep_personal=False) -> a new document; remove_secrets(doc, tool) -> a copy without the values
of the `secret` fields (everything else, unknown keys included, kept: what the leak checks then scan);
field_paths(tool, cls) -> the schema paths of one class.
SCHEMA FORMS (TASKS #523, W746, 2026-10-09 — for mib.json; every stripper implements each one):
  ["map", spec]       an object whose KEYS the producer chooses (class numbers, attribute numbers): each value is spec; a key
                      that is not 1-64 characters of [A-Za-z0-9_.-] is dropped by the stripper and reported by the validator
                      (keys are structure, never data — a map must not be keyed by a personal value). Paths read `x{}`.
  "<type>|own"        the leaf's class is its OBJECT's own: kept only when the object's `class` member is a string the mode
                      keeps (diagnostic; with --keep-personal also personal) AND the object has no `secret` member other
                      than false (a `secret: true` object loses every own value in BOTH modes). The object must class its
                      `class` member diagnostic. mib.json carries the class on every value (STATUS_SCHEMA.md §17).
  "<type>|authored"   (W1334 part G1b, W1432 §8) a free text of a MODEL DOCUMENT: kept as diagnostic, but WHERE THE DOCUMENT SAYS
                      ITS MODEL IS INSTALLED (an enclosing object's "__installed__": "PATH" names a member path of that object
                      that is true: persona's base.local, a library entry's installed) only with --keep-personal — text of
                      whoever made the file — unless the leaf's own object's `source` is "family" or "module" (the shipped
                      library's / the module's words under an installed model stay)
  type "scalar"       any JSON string, number or bool (with ? also null) — a value whose type the producer varies (mib `v`)
  "__optional__": true  an object whose members may be absent (the validator does not report a missing one); the strippers
                      ignore the key, as they ignore "__nullable__"
  top-level "bare"    tools whose document IS the section, with no envelope (assist, service_map, tv, library, model_report: status_check
                      validates and strips it as the section itself)
  top-level "hex_ok"  schema paths whose strings are bytes as hex BY DESIGN (mib raw values, alarm bitmaps, md5 key parts):
                      the validator's >= 32-hex heuristic skips them (validator only; the strippers do not read it)
LIMITS: a canary is found only in the forms listed (verbatim, lowercase/uppercase hex of its bytes); a secret
re-encoded otherwise (base64, reversed) is not detected — the FORBIDDEN_KEY rule and code review cover that. The class of
a field is what the schema says: a personal value published under a key classed diagnostic is not stripped (review
the class when adding a field). A list of scalars is kept whole or dropped whole (dropped when any element has the
wrong type: dropping one element would shift the meaning of every index after it).
The unit carries the same rule as omng_strip (C, what pon_watch runs on our image since TASKS #466) and strip_personal.uc
(ucode, its fallback); strip_uc_test.py proves each equal to this one on every fixture, planted and edge-case document.
"""
import argparse, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCHEMA = json.load(open(os.path.join(HERE, "status_schema_v1.json")))
FORBIDDEN_KEY = re.compile(r"loid|passw|pwd|goi|secret|frame|payload|psk", re.I)
HEXDUMP = re.compile(r"^[0-9a-fA-F]{32,}$")
TOOLS = ("monitor", "sfp_i2c", "omci_ngd", "ngd_events", "live", "live_slow", "live_inv", "qos_hw",
         "slot_inspect", "uboot_inspect", "vlan_hw", "mib", "cred_change", "qos_prov", "us_grant",
         "mgmt_probe", "flash_health", "omcid",      # omcid = omcid.json (TASKS #619); olt_requests = olt_requests.json (#622)
         "persona",                                  # persona = OUR omcid's persona.json: the identity in force, the member
                                                     # `persona` (W1408 ruling 8, STATUS_SCHEMA §24.1; its envelope's tool is
                                                     # its writer's, omcid: the schema's "writer")
         "owner",                                    # owner = OUR omcid's owner.json: the owner's settings as read, the
                                                     # member `owner` {changes[], changes_n} (W1419 P1, STATUS_SCHEMA §24.3;
                                                     # its envelope's tool omcid too)
         "olt_requests", "omci_stats",
         "olt_asked",                                # olt_asked = OUR omcid's olt_asked.json: every OLT request and how the
                                                     # module answered it, the OLT's expectations per class (TASKS #738, W1158,
                                                     # STATUS_SCHEMA §42; all diagnostic: service structure, never a value)
         "unit_env", "unit_env_vars",                # unit_env = `omng unit_env plan|restore` (stdout, restore_report.json),
                                                     # unit_env_vars = `omng unit_env plan` without an archive (W841, #639)
         "unit_env_reset",                           # unit_env_reset = `omng unit_env reset` (stdout, unit_env_reset.json; W844)
         "boot",                                     # boot = config_onu boot's boot.json (TASKS #657 step B, W888 / W898 N9)
         "unit_env_envtest", "unit_env_calgate",     # unit_env_envtest = `omng unit_env envtest|rebuild` (stdout,
                                                     # unit_env_envtest.json); unit_env_calgate = `omng unit_env calgate`
                                                     # (stdout) — the env test + rebuild and its calibration gate (W846, #638)
         "flash_test", "slot_verify",                # W840 (TASKS #638): `omng flash_test` / `omng slot_verify` on stdout
                                                     # (STATUS_SCHEMA §31 / §32: the free slot's test, a slot's read-only check)
         "stick_id",                                 # stick_id = `omng stick_id` on stdout (W847, #640, STATUS_SCHEMA §33)
         "assist",                                   # assist = `omci_assist --json` / rpcd assist_get (a BARE document; the
                                                     # logger packs it stripped — W948, STATUS_SCHEMA §36)
         "agent",                                    # agent = the agent API's agent.json (TASKS #669, STATUS_SCHEMA §37)
         "service_map",                              # service_map = omcid's service_map.json, the Service Map of TASKS #672
                                                     # (a BARE document; STATUS_SCHEMA §39, W970 §2.2)
         "drops",                                    # drops = omci_ngd's drops.json: the frozen drop records (TASKS #701,
                                                     # W1097, STATUS_SCHEMA §40; every field diagnostic: no serial, no
                                                     # credential is ever copied into a record)
         "library",                                  # library = omcid's library.json: the persona library's devices and
                                                     # stacks for the picker (W1189 §1.5, a BARE document; STATUS_SCHEMA
                                                     # §24.2: a device's label personal, the rest diagnostic)
         "model_report",                             # model_report = `omng agent model_report --json`: the "this model works
                                                     # on my line" document (TASKS #871, a BARE document; STATUS_SCHEMA §43:
                                                     # all diagnostic, nothing of the unit's identity is read into it)
         "tv")                                       # tv = omcid's tv.json, the TV / multicast overview (W1150, a BARE
                                                     # document; STATUS_SCHEMA §41): the OLT's set-up, the router's
                                                     # groups (personal: group / source / client addresses), measured
                                                     # mgmt_probe = `omng mgmt_probe`'s document: does the mgmt-VLAN
                                                     # ngd_events = omci_ngd's events.json (step 2d); live =
                                                     # omci_ngd's live_now.json and its `live`
                                                     # method's FAST documents, live_slow = that method's SLOW ones (W900:
                                                     # no file), live_inv = its live_inv.json (TASKS #498, STATUS_SCHEMA
                                                     # §12, §34); mib = omci_mib's mib.json (TASKS #523)
                                                     # cred_change = config_onu's cred_change.json: did a GPON credential
                                                     # change since the previous boot — booleans only (TASKS #572, W747)
                                                     # us_grant = `omng us_grant` on stdout: the upstream the OLT
                                                     # grants, from OCTRLG's counters (TASKS #593, W769)
                                                     # flash_health = `omng flash_health` on stdout: the flash
                                                     # part's own ECC status / error latches / unique ID (TASKS #607)
                                                     # omcid = OUR omcid's omcid.json: the configuration it read (UCI /
                                                     # env / argv) and the MIB it built from it (TASKS #619, §24)
                                                     # omci_stats = OUR omcid's omci_stats.json: the OMCI message
                                                     # counters, refusals and refusal tally (TASKS #632 N2.7, §27)
                                                     # stick_id = `omng stick_id --json` on stdout: which stick this is —
                                                     # board, EEPROM, maker history (TASKS #640, W847, §33)
CLASSES = ("diagnostic", "personal", "secret", "own", "authored")   # secret: a credential a document keeps for LuCI
                                                    # (TASKS #521) — removed by every stripper in every mode, masked by every
                                                    # exporter; own: the class is the value's OBJECT's `class` member (TASKS
                                                    # #523); authored (W1334 part G1b, W1432 §8): a free text of a MODEL
                                                    # DOCUMENT — diagnostic, but personal where the document says its model is
                                                    # INSTALLED (an object's `__installed__` names the bool member that says it:
                                                    # persona.base.local, a library entry's installed): text of whoever made
                                                    # the file — unless the leaf's object's `source` is "family" or "module"
                                                    # (the shipped library's / the module's own words)
TYPES = ("int", "num", "str", "bool", "scalar")
BARE = tuple(SCHEMA.get("bare", []))                # tools whose document is the section itself (no envelope)
WRITER = dict(SCHEMA.get("writer", {}))             # W1408: a document whose envelope `tool` names its WRITER (persona -> omcid)
HEX_OK = tuple(SCHEMA.get("hex_ok", []))            # schema paths of hex-by-design strings (the validator's hex rule skips)
MAP_KEY = re.compile(r"^[A-Za-z0-9_.-]{1,64}$")     # a ["map", spec] key the strippers keep (structure, never data)
DUNDER = ("__nullable__", "__optional__", "__installed__")   # schema markers, never document keys
SHIPPED_SOURCES = ("family", "module")              # an `authored` leaf's object whose words are not the document's own


def _leaf(spec):
    """"int?|personal" -> ("int?", "personal"); a leaf without a valid class raises (the schema is broken)"""
    ty, sep, cls = spec.partition("|")
    if not sep or cls not in CLASSES or ty.rstrip("?") not in TYPES:
        raise ValueError("schema leaf %r: want \"<type>|<class>\", type in %s, class in %s" % (spec, TYPES, CLASSES))
    return ty, cls


def _resolve(spec):
    if isinstance(spec, str) and spec.startswith("$"):
        return SCHEMA["defs"][spec[1:]]
    return spec


def _is_map(spec):
    return isinstance(spec, list) and len(spec) >= 2 and spec[0] == "map"


def _walk_schema(spec, path, out):
    """(path, class) of every leaf under spec; list items appear as path[], map values as path{}"""
    spec = _resolve(spec)
    if isinstance(spec, str):
        out.append((path, _leaf(spec)[1]))
    elif isinstance(spec, list):
        _walk_schema(spec[1], path + ("{}" if _is_map(spec) else "[]"), out)
    else:
        for k, v in spec.items():
            if k not in DUNDER:
                _walk_schema(v, path + "." + k if path else k, out)
    return out


def _check_own(spec, seen=None):
    """an object holding an `own` leaf (or a list of own scalars) must class its `class` member "str|diagnostic" — else the
    rule has no class to read and every own value would be dropped silently (a schema error, raised at import)"""
    seen = set() if seen is None else seen
    spec = _resolve(spec)
    if id(spec) in seen:
        return
    seen.add(id(spec))
    if isinstance(spec, list):
        _check_own(spec[1], seen)
    elif isinstance(spec, dict):
        own = False
        for k, v in spec.items():
            if k in DUNDER:
                continue
            r = _resolve(v)
            item = _resolve(r[1]) if isinstance(r, list) and not _is_map(r) else None
            if (isinstance(r, str) and _leaf(r)[1] == "own") or (isinstance(item, str) and _leaf(item)[1] == "own"):
                own = True
            _check_own(v, seen)
        if own and _resolve(spec.get("class")) != "str|diagnostic":
            raise ValueError("schema: an object with an `own` leaf needs \"class\": \"str|diagnostic\"")


def field_paths(tool, cls=None):
    """the schema paths of a tool's document (envelope keys bare, the section under its tool name; a BARE tool's paths are
    relative to the document itself), optionally one class"""
    if tool in BARE:
        rows = _walk_schema(SCHEMA["tools"][tool], "", [])
    else:
        rows = _walk_schema(SCHEMA["envelope"], "", []) + _walk_schema(SCHEMA["tools"][tool], tool, [])
    return [p for p, c in rows if cls is None or c == cls]


for _t in TOOLS:                       # import-time schema check: every leaf of every document carries a class
    field_paths(_t)
    _check_own(SCHEMA["tools"][_t])
for _t in BARE:
    if _t not in TOOLS:
        raise ValueError("schema: bare tool %r is not a tool" % _t)


def _type_ok(spec, v):
    spec = _leaf(spec)[0]
    base, nullable = (spec[:-1], True) if spec.endswith("?") else (spec, False)
    if v is None:
        return nullable
    if base == "int":
        return isinstance(v, int) and not isinstance(v, bool)
    if base == "num":
        return isinstance(v, (int, float)) and not isinstance(v, bool)
    if base == "str":
        return isinstance(v, str)
    if base == "bool":
        return isinstance(v, bool)
    if base == "scalar":
        return isinstance(v, (str, int, float, bool))
    raise ValueError("schema: unknown type %r" % spec)


def _conform(spec, v, path, errs):
    spec = _resolve(spec)
    if isinstance(spec, str):
        if not _type_ok(spec, v):
            errs.append("%s: %r is not %s" % (path, v, spec))
        return
    if _is_map(spec):
        if not isinstance(v, dict):
            errs.append("%s: not an object (a map)" % path)
            return
        for k, x in v.items():
            if not MAP_KEY.match(k):
                errs.append("%s: map key %r is not 1-64 characters of [A-Za-z0-9_.-] (the strippers drop it)" % (path, k))
            _conform(spec[1], x, "%s{%s}" % (path, k), errs)
        return
    if isinstance(spec, list):
        _, item, n = spec[:3]
        if v is None and spec[3:] == ["nullable"]:        # ["list", item, n, "nullable"]: the list may be null
            return
        if not isinstance(v, list):
            errs.append("%s: not a list" % path)
            return
        if n is not None and len(v) != n:
            errs.append("%s: %d entries, want %d" % (path, len(v), n))
        for i, x in enumerate(v):
            _conform(item, x, "%s[%d]" % (path, i), errs)
        return
    if v is None:
        if not spec.get("__nullable__"):
            errs.append("%s: null, but the object is not nullable" % path)
        return
    if not isinstance(v, dict):
        errs.append("%s: not an object" % path)
        return
    keys = [k for k in spec if k not in DUNDER]
    for k in keys:
        if k not in v:
            if not spec.get("__optional__"):
                errs.append("%s.%s: missing (every key of the schema is always present: STATUS_SCHEMA §2 rule 3)" % (path, k))
        else:
            _conform(spec[k], v[k], path + "." + k, errs)
    for k in v:
        if k not in keys:
            errs.append("%s.%s: not in the v1 schema (add it to status_schema_v1.json AND STATUS_SCHEMA.md)" % (path, k))


def _ints_only(v):
    """v holds no string at any depth (numbers, bools, null, containers of them) — mib.json's `secret_rule` (TASKS #523:
    the credential RULE, class and attribute numbers, carries no credential; its name merely matches FORBIDDEN_KEY)"""
    if isinstance(v, dict):
        return all(_ints_only(x) for x in v.values())
    if isinstance(v, list):
        return all(_ints_only(x) for x in v)
    return not isinstance(v, str)


def _walk_secrets(v, path, errs):
    if isinstance(v, dict):
        for k, x in v.items():
            if FORBIDDEN_KEY.search(k) and not (k == "secret" and isinstance(x, bool)) and \
                    not (k == "secret_rule" and _ints_only(x)):   # the marker itself / the rule's numbers are allowed
                errs.append("%s.%s: forbidden key (secret-bearing name)" % (path, k))
            _walk_secrets(x, path + "." + k, errs)
    elif isinstance(v, list):
        for i, x in enumerate(v):
            _walk_secrets(x, "%s[%d]" % (path, i), errs)
    elif isinstance(v, str) and HEXDUMP.match(v):
        errs.append("%s: %d hex digits, looks like raw bytes" % (path, len(v)))


def validate_doc(doc, tool, canaries=()):
    errs = []
    if not isinstance(doc, dict):
        return ["not a JSON object"]
    if tool in BARE:                   # a bare document IS the section (no envelope, no key order rule)
        _conform(SCHEMA["tools"][tool], doc, tool, errs)
        clean = remove_secrets(doc, tool)
        _walk_secrets(_hex_ok_nulled(clean, tool), "", errs)
        return errs + _canary_hits(json.dumps(clean), canaries)
    want = ["schema", "tool", "version", "pid", tool, "uptime_s", "updated_s"]
    if sorted(doc) != sorted(want):
        errs.append("top-level keys %s, want %s" % (sorted(doc), sorted(want)))
    if list(doc)[-2:] != ["uptime_s", "updated_s"]:
        errs.append("uptime_s, updated_s must be the last two keys (got %s)" % list(doc)[-2:])
    if doc.get("schema") != "omci-ng/1":
        errs.append("schema %r" % doc.get("schema"))
    if doc.get("tool") != WRITER.get(tool, tool):
        errs.append("tool %r, want %r" % (doc.get("tool"), WRITER.get(tool, tool)))
    for k, spec in SCHEMA["envelope"].items():
        if k in doc and not _type_ok(spec, doc[k]):
            errs.append("envelope %s: %r is not %s" % (k, doc[k], spec))
    if isinstance(doc.get("pid"), int) and doc["pid"] <= 0:
        errs.append("pid %r" % doc["pid"])
    if tool in doc:
        _conform(SCHEMA["tools"][tool], doc[tool], tool, errs)
    clean = remove_secrets(doc, tool)
    _walk_secrets(_hex_ok_nulled(clean, tool), "", errs)
    text = json.dumps(clean)
    errs += _canary_hits(text, canaries)
    return errs


def _hex_ok_nulled(doc, tool):
    """a copy of doc with every value at a HEX_OK schema path of this tool replaced by None (the >= 32-hex heuristic only)"""
    d = json.loads(json.dumps(doc))
    pre = "" if tool in BARE else tool + "."
    for p in HEX_OK:
        if p.startswith(pre) or (not pre and not any(p.startswith(t + ".") for t in TOOLS if t not in BARE)):
            _set_all(d, p, lambda old: None)
    return d


def _secret_obj(v):
    """an object marked `"secret": true` (its own leaves are credentials)"""
    return isinstance(v, dict) and v.get("secret") is True


def _drop_secret(spec, v, sec=False):
    """v without the values of the leaves spec classes `secret` (a secret leaf's value becomes None) — and of the `own`
    leaves of an object marked "secret": true; every other value and every key the schema does not know are kept as is"""
    spec = _resolve(spec)
    if isinstance(spec, str):
        c = _leaf(spec)[1]
        return None if c == "secret" or (c == "own" and sec) else v
    if _is_map(spec):
        if not isinstance(v, dict):
            return v
        return {k: _drop_secret(spec[1], x) for k, x in v.items()}
    if isinstance(spec, list):
        if not isinstance(v, list):
            return v
        return [_drop_secret(spec[1], x, sec) for x in v]
    if not isinstance(v, dict):
        return v
    s2 = _secret_obj(v)
    return {k: (_drop_secret(spec[k], x, s2) if k in spec and k not in DUNDER else x) for k, x in v.items()}


def remove_secrets(doc, tool):
    """a copy of doc with every value of a `secret` field replaced by None (everything else, unknown keys included, kept)"""
    if not isinstance(doc, dict):
        return doc
    if tool in BARE:
        return _drop_secret(SCHEMA["tools"][tool], doc)
    out = {}
    for k, v in doc.items():
        if k == tool and tool in SCHEMA["tools"]:
            out[k] = _drop_secret(SCHEMA["tools"][tool], v)
        elif k in SCHEMA["envelope"]:
            out[k] = _drop_secret(SCHEMA["envelope"][k], v)
        else:
            out[k] = v
    return out


def _own_ok(v, keep_cls):
    """the `own` rule for object v: its `class` member is a string this mode keeps and it has no `secret` member but false"""
    return isinstance(v.get("class"), str) and v["class"] in keep_cls and v.get("secret", False) is False


def _leaf_keeps(spec, keep_cls, own, auth=True):
    c = _leaf(spec)[1]
    return own if c == "own" else auth if c == "authored" else c in keep_cls


def _installed(spec, v):
    """the object v says its model document is installed: its spec's `__installed__` names a member path of v that is true"""
    p = spec.get("__installed__") if isinstance(spec, dict) else None
    for k in (p.split(".") if isinstance(p, str) else []):
        v = v.get(k) if isinstance(v, dict) else None
    return p is not None and v is True


def _strip(spec, v, keep_cls=("diagnostic",), own=False, inst=False, auth=True):
    """(keep, value): only fields of a class in keep_cls survive (never `secret`: no mode keeps it); an `own` leaf survives
    when its OBJECT passes _own_ok (own, decided by the caller); an `authored` leaf when auth (decided by its object: not under
    an installed model document, or its object's source the shipped library's, or this mode keeps personal; inst = under an
    installed one); a value of the wrong shape is dropped (fail closed) — at a leaf too: a kept leaf keeps its value only when
    the value has the leaf's type (W509: until then an object or a string under a diagnostic int leaf was copied whole,
    personal data inside it included)"""
    spec = _resolve(spec)
    if isinstance(spec, str):
        return (True, v) if _leaf_keeps(spec, keep_cls, own, auth) and _type_ok(spec, v) else (False, None)
    if _is_map(spec):
        if not isinstance(v, dict):
            return False, None
        out = {}
        for k, x in v.items():
            if MAP_KEY.match(k):
                keep, y = _strip(spec[1], x, keep_cls, inst=inst)
                if keep:
                    out[k] = y
        return True, out
    if isinstance(spec, list):
        item = _resolve(spec[1])
        if not isinstance(v, list):
            return False, None
        if isinstance(item, str):
            return (True, v) if _leaf_keeps(item, keep_cls, own, auth) and all(_type_ok(item, x) for x in v) else (False, None)
        out = []
        for x in v:
            keep, y = _strip(item, x, keep_cls, inst=inst)
            if keep:
                out.append(y)
        return True, out
    if v is None:
        return True, None                  # a null object carries nothing
    if not isinstance(v, dict):
        return False, None
    out = {}
    o = _own_ok(v, keep_cls)
    inst = inst or _installed(spec, v)
    a = "personal" in keep_cls or not inst or v.get("source") in SHIPPED_SOURCES
    for k, x in v.items():
        if k in spec and k not in DUNDER:
            keep, y = _strip(spec[k], x, keep_cls, o, inst, a)
            if keep:
                out[k] = y
    return True, out


def strip_personal(doc, tool, keep_personal=False):
    """a copy of doc with every personal field (unless keep_personal: the user consented) and every secret field (always)
    removed, and every key the schema does not class dropped; key order kept. A BARE tool's document is stripped as its
    section (no envelope)"""
    if not isinstance(doc, dict):
        raise ValueError("not a JSON object")
    keep_cls = ("diagnostic", "personal") if keep_personal else ("diagnostic",)
    if tool in BARE:
        return _strip(SCHEMA["tools"][tool], doc, keep_cls)[1]
    out = {}
    for k, v in doc.items():
        if k == tool:
            keep, y = _strip(SCHEMA["tools"][tool], v, keep_cls)
        elif k in SCHEMA["envelope"]:
            keep, y = _strip(SCHEMA["envelope"][k], v, keep_cls)
        else:
            keep = False
        if keep:
            out[k] = y
    return out


def _split_part(part):
    """'a[]{}' -> ('a', ['[]', '{}']): a key and the expansions after it (list items, map values)"""
    exp = []
    while part.endswith("[]") or part.endswith("{}"):
        exp.insert(0, part[-2:])
        part = part[:-2]
    return part, exp


def _expand(vals, exp):
    for e in exp:
        nxt = []
        for v in vals:
            if e == "[]" and isinstance(v, list):
                nxt.extend(v)
            elif e == "{}" and isinstance(v, dict):
                nxt.extend(v.values())
        vals = nxt
    return vals


def _get(doc, path):
    """every value at a schema path (list items expand, map values expand); missing -> []"""
    cur = [doc]
    for part in path.split("."):
        nxt = []
        key, exp = _split_part(part)
        for c in cur:
            if isinstance(c, dict) and key in c:
                nxt.extend(_expand([c[key]], exp))
        cur = nxt
    return cur


def _set_all(doc, path, fn):
    """replace every value at a schema path with fn(old); returns how many were replaced"""
    parts = path.split(".")
    n = 0
    def setin(holder, k, exp):
        """replace holder[k] (after expanding exp) with fn; returns the number replaced"""
        if not exp:
            holder[k] = fn(holder[k])
            return 1
        v, m = holder[k], 0
        if exp[0] == "[]" and isinstance(v, list):
            for j in range(len(v)):
                m += setin(v, j, exp[1:])
        elif exp[0] == "{}" and isinstance(v, dict):
            for j in list(v):
                m += setin(v, j, exp[1:])
        return m
    def rec(c, i):
        nonlocal n
        if not isinstance(c, dict):
            return
        key, exp = _split_part(parts[i])
        if key not in c:
            return
        if i == len(parts) - 1:
            n += setin(c, key, exp)
            return
        for x in _expand([c[key]], exp):
            rec(x, i + 1)
    rec(doc, 0)
    return n


def _canary_hits(text, canaries):
    errs = []
    for c in canaries:
        if not c:
            continue
        forms = {c, c.encode("latin1").hex(), c.encode("latin1").hex().upper()}
        for f in forms:
            if f and f in text:
                errs.append("canary %r present (as %r)" % (c, f))
    return errs


def _secret_values(spec, v, out, sec=False):
    """every value of a `secret` leaf in v, and of an `own` leaf of a "secret": true object (the schema walk of _drop_secret)"""
    spec = _resolve(spec)
    if isinstance(spec, str):
        c = _leaf(spec)[1]
        if (c == "secret" or (c == "own" and sec)) and v is not None:
            out.extend(v if isinstance(v, list) else [v])
    elif _is_map(spec):
        for x in (v.values() if isinstance(v, dict) else []):
            _secret_values(spec[1], x, out)
    elif isinstance(spec, list):
        it = _resolve(spec[1])
        if isinstance(it, str):                     # a list of scalars: the leaf decides for the whole list
            _secret_values(it, v, out, sec)
        else:
            for x in (v if isinstance(v, list) else []):
                _secret_values(spec[1], x, out)
    elif isinstance(v, dict):
        s2 = _secret_obj(v)
        for k, x in v.items():
            if k in spec and k not in DUNDER:
                _secret_values(spec[k], x, out, s2)
    return out


def persona_of_doc(doc):
    """the identity in force held by ONE of omcid's documents (W1408): persona.json's member `persona`, or — an older image's
    report — the member inside omcid.json's omcid section; None for a document that is not omcid's (envelope tool) or holds
    none. persona_of_dir's rule for a document already parsed (a pon_watch file's line)"""
    if not isinstance(doc, dict) or doc.get("tool") != "omcid":
        return None
    for path in (("persona",), ("omcid", "persona")):
        v = doc
        for k in path:
            v = v.get(k) if isinstance(v, dict) else None
        if isinstance(v, dict):
            return v
    return None


def persona_of_dir(d):
    """THE ONE host reader of a status directory's identity in force (W1334 §5.6 THE STATUS DOCUMENTS, ruling 5; W1408): the
    member `persona` of <d>/persona.json — omcid's identity document since r684 (STATUS_SCHEMA §24.1) —, else, for an older
    image's report or tree, the member inside <d>/omcid.json's omcid section, where it lived until then (recorded data keeps
    its shape). -> (persona, pid, file): the member (a dict), the envelope's pid of the document it came from, that document's
    file name — (None, None, None) when neither document holds one. A document that does not parse, or is not omcid's
    (envelope tool), counts as absent."""
    for name in ("persona.json", "omcid.json"):
        try:
            with open(os.path.join(d, name), encoding="utf-8") as f:
                doc = json.load(f)
        except (OSError, ValueError):
            continue
        v = persona_of_doc(doc)
        if v is not None:
            return v, doc.get("pid"), name
    return None, None, None


def owner_of_doc(doc):
    """THE ONE host reader of THE OWNER'S SETTINGS AS READ in one document or answer (W1334 §5.6 THE STATUS DOCUMENTS (2),
    W1419 P1; STATUS_SCHEMA §24.3): its member `owner` {changes[], changes_n} — owner.json's (envelope tool omcid), and the
    member of the same name of `ubus call omcid status` / `profile_resolve` and of a host tool's resolve line (profile_rt: no
    envelope) —; where it holds none, an older image's report or tree: the members changes[] / changes_n of the `persona` it
    holds (persona_of_doc's rule for a document with an envelope; the member `persona` of an answer or a line), where they
    lived until r684 (recorded data keeps its shape). -> {"changes": [...], "changes_n": N} or None (none held; a document of
    another tool)"""
    if not isinstance(doc, dict) or doc.get("tool", "omcid") != "omcid":
        return None
    if isinstance(doc.get("owner"), dict):
        return doc["owner"]
    pe = persona_of_doc(doc) if "tool" in doc else doc.get("persona")
    if isinstance(pe, dict) and isinstance(pe.get("changes"), list):
        return {"changes": pe["changes"], "changes_n": pe.get("changes_n")}
    return None


def owner_of_dir(d):
    """THE ONE host reader of a status directory's owner's settings as read (W1419 P1): the member `owner` of <d>/owner.json,
    else — an older image's report or tree — the changes inside its persona (persona.json's, else omcid.json's: owner_of_doc's
    rule). -> (owner, pid, file) as persona_of_dir; (None, None, None) when no document holds them"""
    for name in ("owner.json", "persona.json", "omcid.json"):
        try:
            with open(os.path.join(d, name), encoding="utf-8") as f:
                doc = json.load(f)
        except (OSError, ValueError):
            continue
        v = owner_of_doc(doc)
        if v is not None:
            return v, doc.get("pid"), name
    return None, None, None


def validate_text(text, tool, canaries=()):
    try:
        doc = json.loads(text)
    except ValueError as e:
        return ["not valid JSON: %s" % e]
    errs = [] if text.endswith("\n") else ["no trailing newline"]
    # the raw text, with every `secret` value's token cut out (as json.dumps spells it: a producer that escapes it
    # otherwise leaves it in, and the check then fails closed)
    raw = text
    if isinstance(doc, dict) and tool in SCHEMA["tools"]:
        # the STRING values only (a canary is text; cutting a number's token "1" out of the whole text mangled every other
        # value — mib.json keeps whole secret MEs, TASKS #523), the longest first (one may contain another)
        vals = {v for v in _secret_values(SCHEMA["tools"][tool], doc if tool in BARE else doc.get(tool), []) if isinstance(v, str) and v}
        for v in sorted(vals, key=lambda x: (-len(x), x)):
            raw = raw.replace(json.dumps(v), '""')
    return errs + _canary_hits(raw, canaries) + validate_doc(doc, tool, canaries)


def selftest(path, tool, canaries, per_tool=False):
    """positive controls on a document that passes: each planted defect must be reported (a validator that cannot
    fail measures nothing). Returns the number of controls that were NOT caught."""
    base = json.loads(open(path, encoding="latin1").read())
    bare = tool in BARE
    sec_of = (lambda d: d) if bare else (lambda d: d[tool])
    sec = sec_of(base)
    first = next(iter(sec))
    def planted(fn):
        d = json.loads(json.dumps(base))
        fn(d)
        return d
    c = canaries[0]
    cases = [
        ("canary verbatim", planted(lambda d: sec_of(d).__setitem__(first, "x" + c + "x"))),
        ("canary as hex", planted(lambda d: sec_of(d).__setitem__(first, c.encode("latin1").hex()))),
        ("forbidden key", planted(lambda d: sec_of(d).__setitem__("loid", "1"))),
        ("raw byte dump", planted(lambda d: sec_of(d).__setitem__(first, "ab" * 20))),
        ("unknown field", planted(lambda d: sec_of(d).__setitem__("zz_new", 1))),
    ]
    if not _resolve(SCHEMA["tools"][tool]).get("__optional__"):     # an __optional__ section may lack a member
        cases.append(("field removed", planted(lambda d: sec_of(d).pop(first))))
    if bare:                                                         # no envelope: a section leaf changes type
        tk = next(k for k, v in SCHEMA["tools"][tool].items() if isinstance(v, str) and v.startswith("int|"))
        cases.append(("type changed", planted(lambda d: d.__setitem__(tk, "12"))))
    else:
        cases += [
            ("type changed", planted(lambda d: d.__setitem__("pid", "12"))),
            ("times not last", {k: base[k] for k in ["uptime_s", "updated_s"] + [k for k in base if k not in ("uptime_s", "updated_s")]}),
            ("wrong schema", planted(lambda d: d.__setitem__("schema", "omci-ng/2"))),
        ]
    missed = 0
    for name, d in cases:
        errs = validate_doc(d, tool, canaries)
        print("status_check: selftest %-16s %s" % (name, "caught" if errs else "MISSED"))
        missed += not errs
    return missed + strip_selftest(base, tool, per_tool)


PERSONAL_MARK = "ZZPERSONAL7Q"
SECRET_MARK = "ZZSECRET7Q"
OWN_MARK = "ZZOWN7Q"


def _cli_strip(d, tool, keep=False):
    """status_check.py --strip-personal [--keep-personal] on d, through the CLI: (rc, stdout, stderr)"""
    import subprocess, tempfile
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        f.write(json.dumps(d) + "\n")
        src = f.name
    try:
        r = subprocess.run([sys.executable, os.path.abspath(__file__), "--strip-personal"] + (["--keep-personal"] if keep else [])
                           + ["--tool", tool, src], capture_output=True, text=True)
    finally:
        os.unlink(src)
    return r.returncode, r.stdout, r.stderr


def _own_parents(tool):
    """[(parent path, leaf key)] of every `own` leaf of a tool (a list of own scalars: its list key)"""
    out = []
    for p in field_paths(tool, "own"):
        par, _, leaf = p.rpartition(".")
        out.append((par, _split_part(leaf)[0], p))
    return out


def _own_variant(base, tool, cls, secret, mark):
    """a copy of base with every object holding own leaves classed `cls` (secret: marked "secret": true) and every own leaf
    set to mark (an int leaf keeps its type); returns (doc, number of own values planted)"""
    d = json.loads(json.dumps(base))
    n = 0
    for par, _, path in _own_parents(tool):
        def setp(o):
            if isinstance(o, dict):
                o["class"] = cls
                if secret:
                    o["secret"] = True
                else:
                    o.pop("secret", None)
            return o
        _set_all(d, par, setp)
        n += _set_all(d, path, lambda old: mark)
    return d, n


def field_types(tool):
    """path -> the leaf's type without its '?' ("int", "str", ...) over the paths field_paths walks"""
    def walk(spec, path, out):
        spec = _resolve(spec)
        if isinstance(spec, str):
            out[path] = _leaf(spec)[0].rstrip("?")
        elif isinstance(spec, list):
            walk(spec[1], path + ("{}" if _is_map(spec) else "[]"), out)
        else:
            for k, v in spec.items():
                if k not in DUNDER:
                    walk(v, path + "." + k if path else k, out)
        return out
    if tool in BARE:
        return walk(SCHEMA["tools"][tool], "", {})
    return dict(walk(SCHEMA["envelope"], "", {}), **walk(SCHEMA["tools"][tool], tool, {}))


def _plant(old, mark, num, ty=None):
    """the planted value: the number in an int field (a null one too: the schema's type decides — a string marker in a null
    int field is the wrong shape, which the stripper drops rightly), the marker in any other non-bool / non-num field"""
    if old is None:
        return num if ty == "int" else mark if ty not in ("bool", "num") else old
    return mark if not isinstance(old, (bool, int, float)) else (num if isinstance(old, int) and not isinstance(old, bool) else old)


# --all: the personal fields each tool's documents planted, summed over its documents (W1123, r678: a schema whose personal
# member is optional — the Service Map's ip_host.mac — is present in one of the producer's documents, not in every one; the
# strip test is non-vacuous when SOME document of the tool plants it, checked once per tool after the loop)
TOOL_PLANTED = {}


def strip_selftest(base, tool, per_tool=False):
    """the stripper through the CLI, on a real document, in both modes: a marker in every personal field (present in this
    document) must be gone (kept with --keep-personal), one in every secret field gone in both, every diagnostic value
    kept byte-for-byte, an unknown key dropped. Returns the number of failed checks."""
    import subprocess, tempfile
    d = json.loads(json.dumps(base))
    planted = secrets = 0
    types = field_types(tool)
    for p in field_paths(tool, "personal"):
        planted += _set_all(d, p, lambda old, ty=types.get(p): _plant(old, PERSONAL_MARK, 987654321, ty))
    for p in field_paths(tool, "secret"):
        secrets += _set_all(d, p, lambda old, ty=types.get(p): _plant(old, SECRET_MARK, 876543219, ty))
    bare = tool in BARE
    (d if bare else d[tool])["zz_unknown"] = "ZZUNKNOWN7Q"
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        f.write(json.dumps(d) + "\n")
        src = f.name
    try:
        r = subprocess.run([sys.executable, os.path.abspath(__file__), "--strip-personal", "--tool", tool, src],
                           capture_output=True, text=True)
        rk = subprocess.run([sys.executable, os.path.abspath(__file__), "--strip-personal", "--keep-personal", "--tool", tool,
                             src], capture_output=True, text=True)
    finally:
        os.unlink(src)
    fails = 0
    def ok(name, cond, detail=""):
        nonlocal fails
        print("status_check: selftest strip %s %s%s" % ("ok  " if cond else "FAIL", name, "" if cond else "  " + detail))
        fails += not cond
        return cond
    if not ok("cli_rc0", r.returncode == 0 and r.stdout.endswith("\n"), r.stderr[-200:]):
        return fails
    out = json.loads(r.stdout)
    # a tool whose schema classes NO field personal (live: numbers only) has nothing to plant; for every other tool a
    # document without a planted personal field makes the strip test vacuous — per document, or (--all, per_tool) per tool
    TOOL_PLANTED[tool] = TOOL_PLANTED.get(tool, 0) + planted
    if not per_tool:
        ok("planted", planted > 0 or not field_paths(tool, "personal"),
           "no personal field present in this document: the strip test would be vacuous")
    ok("personal_removed", PERSONAL_MARK not in r.stdout and "987654321" not in r.stdout and
       not any(_get(out, p) for p in field_paths(tool, "personal")), r.stdout[:300])
    diag = [p for p in field_paths(tool, "diagnostic")]
    lost = [p for p in diag if _get(base, p) != _get(out, p)]
    ok("diagnostic_kept", not lost, ", ".join(lost[:5]))
    ok("unknown_dropped", "zz_unknown" not in r.stdout and "ZZUNKNOWN7Q" not in r.stdout)
    ok("secret_planted", secrets > 0 or not field_paths(tool, "secret"),
       "no secret field present in this document: the secret strip test would be vacuous")
    ok("secret_removed", SECRET_MARK not in r.stdout and "876543219" not in r.stdout, r.stdout[:300])
    if ok("keep_personal_cli_rc0", rk.returncode == 0 and rk.stdout.endswith("\n"), rk.stderr[-200:]):
        ko = json.loads(rk.stdout)
        ok("keep_personal_secret_removed", SECRET_MARK not in rk.stdout and "876543219" not in rk.stdout and
           not any(x is not None for p in field_paths(tool, "secret") for x in _get(ko, p)), rk.stdout[:300])
        ok("keep_personal_personal_kept", all(_get(ko, p) == _get(d, p) for p in field_paths(tool, "personal")),
           str([p for p in field_paths(tool, "personal") if _get(ko, p) != _get(d, p)][:5]))
        ok("keep_personal_unknown_dropped", "ZZUNKNOWN7Q" not in rk.stdout)
    # the leak checks look past a secret field (remove_secrets) and at everything else
    if secrets:
        errs = validate_doc(d, tool, [SECRET_MARK])
        ok("validator_skips_secret_fields", not any(SECRET_MARK in e for e in errs), str([e for e in errs if SECRET_MARK in e][:2]))
        # the same marker in a DIAGNOSTIC string leaf (not a secret field) must still be reported
        w2 = json.loads(json.dumps(d))
        spot = next((p for p in field_paths(tool, "diagnostic") if p.startswith(tool + ".") and
                     any(isinstance(x, str) for x in _get(w2, p))), None)
        if ok("validator_control_spot", spot is not None, "no diagnostic string field to plant in"):
            _set_all(w2, spot, lambda old: SECRET_MARK if isinstance(old, str) else old)
            ok("validator_sees_a_secret_elsewhere", any("canary" in e for e in validate_doc(w2, tool, [SECRET_MARK])), spot)
    # a value of the wrong shape under a DIAGNOSTIC leaf (the envelope's pid; a bare document's first int leaf): an object
    # carrying the marker must go
    w = json.loads(json.dumps(base))
    wk = next(k for k, v in SCHEMA["tools"][tool].items() if isinstance(v, str) and v.startswith("int|")) if bare else "pid"
    w[wk] = {"serial": PERSONAL_MARK}
    wo = strip_personal(w, tool)
    ok("wrong_shape_dropped", wk not in wo and PERSONAL_MARK not in json.dumps(wo), json.dumps(wo)[:200])
    if not bare:
        ok("times_last", list(out)[-2:] == ["uptime_s", "updated_s"], str(list(out)[-2:]))
    # TASKS #523: `own` leaves take their OBJECT's class — personal: gone without consent, kept with it; diagnostic: kept in
    # both; "secret": true: gone in both (and legal for the validator's canary scan, which still sees one elsewhere)
    if _own_parents(tool):
        dp, n = _own_variant(base, tool, "personal", False, OWN_MARK)
        if ok("own_planted", n > 0, "no own value present in this document: the own test would be vacuous"):
            r0, o0, _ = _cli_strip(dp, tool)
            r1, o1, _ = _cli_strip(dp, tool, True)
            ok("own_personal_removed", r0 == 0 and OWN_MARK not in o0, o0[:300])
            ok("own_personal_kept_with_consent", r1 == 0 and o1.count(OWN_MARK) == n, "%d of %d" % (o1.count(OWN_MARK), n))
            dd, _ = _own_variant(base, tool, "diagnostic", False, OWN_MARK)
            r2, o2, _ = _cli_strip(dd, tool)
            ok("own_diagnostic_kept", r2 == 0 and o2.count(OWN_MARK) == n, "%d of %d" % (o2.count(OWN_MARK), n))
            ds, _ = _own_variant(base, tool, "diagnostic", True, SECRET_MARK)
            r3, o3, _ = _cli_strip(ds, tool)
            r4, o4, _ = _cli_strip(ds, tool, True)
            ok("own_secret_removed_both", r3 == 0 and r4 == 0 and SECRET_MARK not in o3 + o4, (o3 + o4)[:300])
            ok("validator_skips_secret_own", not any(SECRET_MARK in e for e in validate_doc(ds, tool, [SECRET_MARK])))
            dn, _ = _own_variant(base, tool, "diagnostic", False, SECRET_MARK)
            ok("validator_sees_an_own_canary", any("canary" in e for e in validate_doc(dn, tool, [SECRET_MARK])))
            # the object's class member spelled otherwise (a number, an unknown word): fail closed
            dx, _ = _own_variant(base, tool, "Diagnostic", False, OWN_MARK)
            r5, o5, _ = _cli_strip(dx, tool, True)
            ok("own_unknown_class_dropped", r5 == 0 and OWN_MARK not in o5, o5[:300])
    unclassed = []
    for bad in ("int", "int|", "int|credential", "str?|Personal", "str|Secret"):
        try:
            _leaf(bad)
            unclassed.append(bad)
        except ValueError:
            pass
    ok("schema_leaf_needs_class", not unclassed, "accepted: %s" % unclassed)
    return fails


# D12 as amended again (user, 2026-10-01, "Keep structure"): the provider's SERVICE STRUCTURE is diagnostic (kept in a
# report without consent), identity strings stay personal. Pinned here so a schema edit cannot quietly move either way:
# (tool, schema path, class it must have). selftest_synthetic checks the class AND the stripper's behaviour on it.
D12_PINS = [
    # W1189 / W1197: the library document — a device's label is personal (an installed model's is the owner's own text, and
    # the list has one class per member); what the library offers (names, families, the cells the shipped models state — an
    # installed model lists none: W1334 §5.6, part O6a) diagnostic
    ("library", "devices[].label", "personal"),
    ("library", "devices[].name", "diagnostic"),
    ("library", "devices[].cells[].value", "diagnostic"),
    ("library", "families[].label", "diagnostic"),
    # W1150: the TV document — what the household WATCHES (its joined groups, the router's address) is personal; the operator's
    # CONFIGURATION (the allowed channel ranges, their servers, the querier) is service structure, diagnostic — the same class
    # the MIB's ME 309 ACL attributes have (one rule, 2026-11-07); counts and measured rates stay in a report without consent
    ("tv", "watching.groups[].group", "personal"),
    ("tv", "watching.groups[].clients[]", "personal"),
    ("tv", "watching.groups[].not_tv", "diagnostic"),   # TASKS #750: why a joined group is not TV (a code, never an address)
    ("tv", "watching.channels", "diagnostic"),
    ("tv", "services[].acl[].first", "diagnostic"),
    ("tv", "services[].ranges[].last", "diagnostic"),
    ("tv", "services[].traffic.rx_kbps", "diagnostic"),
    ("tv", "watching.total", "diagnostic"),
    # TASKS #572 (W747): the credential-change document is BOOLEANS about the credentials (never a value, never a digest) —
    # diagnostic, so a report without consent keeps them (that is the point: "was the password the same as last boot?")
    ("cred_change", "cred_change.ploam.changed", "diagnostic"),
    ("cred_change", "cred_change.ploam.vendor_default", "diagnostic"),
    ("cred_change", "cred_change.serial.changed", "diagnostic"),
    ("cred_change", "cred_change.logical_id.set", "diagnostic"),
    ("cred_change", "cred_change.logical_id_auth.was_set", "diagnostic"),
    # mib.json: the structure fixed, every VALUE classed by its own `class` member (mib.uc DIAG)
    ("mib", "mib.mes[].class", "diagnostic"),
    ("mib", "mib.mes[].inst", "diagnostic"),
    ("mib", "mib.links[][]", "diagnostic"),
    ("mib", "mib.mes[].attrs{}.raw", "own"),
    ("mib", "mib.mes[].attrs{}.v", "own"),
    ("mib", "mib.mes[].attrs{}.rows[]", "own"),
    ("mib", "mib.mes[].history[].attrs[].text", "own"),
    ("mib", "mib.mes[].template.diff{}.raw", "own"),
    # TASKS #607: the flash part's factory unique ID identifies the unit (personal: never off the unit without consent); the
    # ECC health and the part's model are diagnostic
    ("flash_health", "flash_health.unique_id", "personal"),
    ("flash_health", "flash_health.scan.eeccd", "diagnostic"),
    ("flash_health", "flash_health.part", "diagnostic"),
    # W840 (TASKS #638): the partition tools' documents hold no identity — the slot map, counts, verdicts, flash_bad's block list
    ("flash_test", "flash_test.env.flash_bad", "diagnostic"),
    ("slot_verify", "slot_verify.rootfs.unreadable_paths[]", "diagnostic"),
    # TASKS #640 (W847): stick_id — the verdicts and the reduced codes (a maker's vendor code, a MAC's OUI) are diagnostic;
    # the user-set values it shows (the EEPROM text, image names) personal; the nSerial's 4-letter vendor code diagnostic (D40)
    ("stick_id", "stick_id.maker.verdict", "diagnostic"),
    ("stick_id", "stick_id.maker.gserial_vendor", "diagnostic"),
    ("stick_id", "stick_id.user_set.mac_oui", "diagnostic"),
    ("stick_id", "stick_id.user_set.nserial_vendor", "diagnostic"),
    ("stick_id", "stick_id.user_set.eeprom_vendor", "personal"),
    ("stick_id", "stick_id.user_set.chip_pn", "personal"),           # TASKS #783: the chip's own text, user class too
    ("stick_id", "stick_id.user_set.chip_sn", "personal"),           # TASKS #886: the chip's serial, as sfp_i2c.identity.vendor_sn
    ("stick_id", "stick_id.user_set.image0_version", "personal"),
    # TASKS #619: omcid.json — the identity texts (and the identity bytes the MIB build wrote) personal; the MIB's structure
    # (template, slot, ids moved) diagnostic
    ("omcid", "omcid.identity.ont_version", "personal"),
    ("omcid", "omcid.mib.edits.identity[].hex", "personal"),
    ("omcid", "omcid.mib.edits.moved[].to", "diagnostic"),
    ("omcid", "omcid.mib.template", "diagnostic"),
    # TASKS #734 (W1189, the version-2 `persona`): a label value is identity (personal), a model value service structure
    # (diagnostic) — each half of a cells[] row and a change carry their class themselves (the `own` form; W1418 B1: a row's
    # halves, model / owner / in_force); the key covers the label values, model_key leaves them out; the serial stays a
    # credential: only its maker code is there, and that is personal
    ("persona", "persona.key", "personal"),
    ("persona", "persona.model_key", "diagnostic"),
    ("persona", "persona.cells[].model.value", "own"),
    ("persona", "persona.cells[].model.hex", "own"),
    ("persona", "persona.cells[].owner.value", "own"),
    ("persona", "persona.cells[].in_force.value", "own"),
    ("persona", "persona.cells[].in_force.hex", "own"),
    ("persona", "persona.cells[].in_force.from", "diagnostic"),
    ("persona", "persona.cells[].id", "diagnostic"),
    # W1419 P1: the owner's settings as read, owner.json — a change carries its value's class itself (`own`: the row's report
    # class; personal where it names no row); the rows' structure diagnostic
    ("owner", "owner.changes[].value", "own"),
    ("owner", "owner.changes[].state", "diagnostic"),
    ("owner", "owner.changes[].n", "diagnostic"),
    ("owner", "owner.changes[].uci", "diagnostic"),
    ("persona", "persona.base.matched.vendor_id", "diagnostic"),   # D40: a maker code (the configured vendor id)
    ("persona", "persona.base.matched.equipment_id_prefix", "personal"),
    ("persona", "persona.serial_maker_code", "diagnostic"),  # D40: the serial's first four
    # W1189 package C2 (version 2 alone): the base's label is personal (a local profile's is the owner's own text); the family
    # in force is a library name, not the serial; a fact's rows and a row option's state are service structure
    ("persona", "persona.label", "personal"),
    ("persona", "persona.name", "diagnostic"),
    ("persona", "persona.family.name", "diagnostic"),
    ("persona", "persona.facts[].rows[].class", "diagnostic"),
    ("qos_hw", "qos_hw.tconts[].alloc_id", "diagnostic"),       # structure: the provider's Alloc-ID
    ("qos_hw", "qos_hw.gem_ports[].id", "diagnostic"),           # structure: the provider's GEM port ID
    ("sfp_i2c", "sfp_i2c.identity.gpon_sn", "secret"),           # D38 (W815): the GPON serial is a CREDENTIAL — never in a report
    ("omcid", "omcid.identity.presented.logical[]", "secret"),   # D38 (W815): the LOID pair omcid presents, in clear on the unit
    ("sfp_i2c", "sfp_i2c.identity.vendor_sn", "personal"),       # identity: the A0h vendor serial (IO4 W680: user-settable)
    ("sfp_i2c", "sfp_i2c.identity_original.vendor_sn", "personal"),   # IO4: the A0h serial before the first change
    ("omci_ngd", "omci_ngd.olt.equipment_id", "personal"),       # identity: OLT-G
    ("omci_ngd", "omci_ngd.olt.vendor_id", "diagnostic"),        # D40: the OLT's maker code
    ("omcid", "omcid.olt.vendor_id", "diagnostic"),              # D40
    ("omcid", "omcid.olt.equipment_id", "personal"),
    ("omcid", "omcid.identity.vendor_id", "diagnostic"),         # D40: the vendor id the module sends
    ("omcid", "omcid.identity.equipment_id", "personal"),
    ("monitor", "monitor.olt_vendor", "diagnostic"),             # D40: the OLT's maker code as hex
    ("ngd_events", "ngd_events.ploam[].credential.hex", "secret"),
    ("ngd_events", "ngd_events.ploam_kept[].credential.hex", "secret"),   # #538 b: the kept ring, the same rule
    ("ngd_events", "ngd_events.ploam_kept[].ident", "personal"),
    # TASKS #701 (W1097): a drop record keeps a serial's MAKER CODE only (the 4 letters the logger's cred_mask keeps in both
    # consent modes; diagnostic, D40) and the decode's target=self|other — never a serial, an ident or a credential; another
    # module is named by its pseudonym (neighbour=A …, TASKS #786), never by its ONU-ID: all diagnostic
    ("drops", "drops.records[].ploam[].maker", "diagnostic"),
    ("drops", "drops.records[].ploam[].info", "diagnostic"),
    ("drops", "drops.records[].omci[].mask", "diagnostic"),
    ("live_slow", "live_slow.shaper_state.shapers[].cir", "diagnostic"),   # W650: structure: the provider's upload shaper rate
    ("qos_prov", "qos_prov.descriptors[].cir", "diagnostic"),            # W764: structure: the provider's traffic descriptor
    ("qos_prov", "qos_prov.objects[].via.gem_port", "diagnostic"),       # W764: structure: the GEM port it limits
    # TASKS #622 (D35 / D36): what an OLT asked for — the ME 158 command text and the pushed image's identity (its version,
    # name, digest) identify the operator's systems: personal; the counts, states and outcomes are diagnostic
    ("olt_requests", "olt_requests.recent[].command", "personal"),
    ("olt_requests", "olt_requests.sw_download.version", "personal"),
    ("olt_requests", "olt_requests.sw_download.sha256", "personal"),
    ("olt_requests", "olt_requests.sw_download.outcome", "diagnostic"),
    ("olt_requests", "olt_requests.sw_download.capture_reason", "diagnostic"),
    ("olt_requests", "olt_requests.sw_download.capture_mem_kb", "diagnostic"),
    ("olt_requests", "olt_requests.counts.remote_debug_commands", "diagnostic"),
    # TASKS #632 N2.3 (W821): the remote-control writes (ngd.json olt_remote until N2.3): the OLT's vendor id personal, as it
    # was there
    ("olt_requests", "olt_requests.remote_control.items[].olt", "personal"),
    ("olt_requests", "olt_requests.remote_control.items[].class", "diagnostic"),
    # TASKS #738 (W1158): what the OLT asked and how the module answered — classes, actions, answers, result codes, counts, the
    # attribute NUMBERS the OLT read / wrote and the test it asked for: service structure, never an attribute value (diagnostic)
    ("olt_asked", "olt_asked.asked[].why", "diagnostic"),
    ("olt_asked", "olt_asked.asked[].instances[]", "diagnostic"),
    ("olt_asked", "olt_asked.expects[].read{}", "diagnostic"),
    ("olt_asked", "olt_asked.expects[].test_select[]", "diagnostic"),
]


def d12_pin_selftest():
    """each pinned path has its class, and the CLI stripper (no consent) keeps a diagnostic one / drops a personal or
    secret one. Returns the number of failures."""
    import subprocess, tempfile
    bad = 0
    for tool, path, want in D12_PINS:
        cls = dict(field_paths_cls(tool)).get(path)
        mark = "ZZPIN7Q"
        def strip_marked(objcls):
            d = synthetic_doc(tool)
            if objcls:                               # an own leaf: its object's class decides
                par = path.rpartition(".")[0]
                _set_all(d, par, lambda o: (o.__setitem__("class", objcls), o.pop("secret", None), o)[2] if isinstance(o, dict) else o)
            kinds = []
            def plant(old):
                kinds.append(isinstance(old, bool))
                if isinstance(old, bool):            # TASKS #572: a bool carries no marker — plant False (synthetic = True)
                    return False
                return 4242424 if isinstance(old, int) else mark
            n = _set_all(d, path, plant)
            rc, out, _ = _cli_strip(d, tool)
            if kinds and all(kinds):                 # a bool leaf: kept = the path is in the output with the planted value
                seen = []
                try:
                    _set_all(json.loads(out), path, lambda v: seen.append(v) or v)
                except ValueError:
                    pass
                return n, rc, rc == 0 and len(seen) == n and all(v is False for v in seen)
            return n, rc, rc == 0 and (mark in out or "4242424" in out)
        if want == "own":
            n, rc, kept = strip_marked("diagnostic")
            n2, rc2, kept2 = strip_marked("personal")
            ok = cls == want and n > 0 and n2 > 0 and rc == 0 and rc2 == 0 and kept and not kept2
            how = "keeps a diagnostic value, drops a personal one" if (kept and not kept2) else "kept=%s/%s" % (kept, kept2)
        else:
            n, rc, kept = strip_marked(None)
            ok = cls == want and n > 0 and rc == 0 and kept == (want == "diagnostic")
            how = "keeps it" if kept else "drops it"
        print("status_check: d12 pin %s %s (%s, want %s; no-consent strip %s)" % ("ok  " if ok else "FAIL", path, cls, want, how))
        bad += not ok
    return bad


def field_paths_cls(tool):
    """[(path, class)] of a tool's section (a bare tool's relative to the document, else under the tool's name)"""
    return _walk_schema(SCHEMA["tools"][tool], "" if tool in BARE else tool, [])


def synthetic_doc(tool):
    """a document that conforms to the schema with every field present and every nullable one non-null (a map: two keys;
    an object holding `own` leaves: classed diagnostic, not secret — so its own values are kept)"""
    def val(spec):
        spec = _resolve(spec)
        if isinstance(spec, str):
            ty = _leaf(spec)[0].rstrip("?")
            return {"int": 7, "num": 1.5, "str": "syn", "bool": True, "scalar": "syn"}[ty]
        if _is_map(spec):
            return {"1": val(spec[1]), "2": val(spec[1])}
        if isinstance(spec, list):
            return [val(spec[1]) for _ in range(spec[2] if spec[2] is not None else 2)]
        o = {k: val(v) for k, v in spec.items() if k not in DUNDER}
        def own_leaf(v):
            r = _resolve(v)
            if isinstance(r, list) and not _is_map(r):
                r = _resolve(r[1])
            return isinstance(r, str) and _leaf(r)[1] == "own"
        if any(own_leaf(v) for k, v in spec.items() if k not in DUNDER):
            o["class"] = "diagnostic"
            if "secret" in o:
                o["secret"] = False
        return o
    if tool in BARE:
        return val(SCHEMA["tools"][tool])
    return {"schema": "omci-ng/1", "tool": WRITER.get(tool, tool), "version": "synthetic", "pid": 1, tool: val(SCHEMA["tools"][tool]),
            "uptime_s": 0, "updated_s": 0}


def selftest_synthetic():
    bad = 0
    for tool in TOOLS:
        d = synthetic_doc(tool)
        errs = validate_doc(d, tool, ["NOCANARYHERE"])
        print("status_check: synthetic %-9s %s" % (tool, "OK" if not errs else "FAIL: " + "; ".join(errs[:3])))
        bad += bool(errs) + strip_selftest(d, tool)
    return bad + d12_pin_selftest() + persona_reader_selftest() + owner_reader_selftest()


def persona_reader_selftest():
    """persona_of_dir / persona_of_doc on known answers (W1408): persona.json read; an older image's omcid.json member read;
    persona.json wins over the older member; another tool's document, a document without the member, and an empty directory
    give nothing"""
    import tempfile
    env = {"schema": "omci-ng/1", "tool": "omcid", "uptime_s": 0, "updated_s": 0}
    cases = [("persona.json", {"persona.json": dict(env, pid=7, persona={"v": 2, "name": "new"})}, ("new", 7, "persona.json")),
             ("an older image's omcid.json", {"omcid.json": dict(env, pid=8, omcid={"persona": {"v": 2, "name": "old"}})},
              ("old", 8, "omcid.json")),
             ("persona.json beside an older member", {"persona.json": dict(env, pid=7, persona={"v": 2, "name": "new"}),
                                                      "omcid.json": dict(env, pid=8, omcid={"persona": {"name": "old"}})},
              ("new", 7, "persona.json")),
             ("today's omcid.json alone (no member)", {"omcid.json": dict(env, pid=8, omcid={"olt": {}})}, (None, None, None)),
             ("another tool's document", {"persona.json": dict(env, tool="monitor", pid=9, persona={"name": "x"})},
              (None, None, None)),
             ("an empty directory", {}, (None, None, None))]
    bad = 0
    for what, files, want in cases:
        with tempfile.TemporaryDirectory() as d:
            for n, doc in files.items():
                with open(os.path.join(d, n), "w", encoding="utf-8") as f:
                    json.dump(doc, f)
            pe, pid, name = persona_of_dir(d)
        got = ((pe or {}).get("name"), pid, name)
        ok = got == want
        bad += not ok
        print("status_check: persona reader %-38s %s" % (what, "OK" if ok else "FAIL: got %r, want %r" % (got, want)))
    return bad


def owner_reader_selftest():
    """owner_of_dir / owner_of_doc on known answers (W1419 P1): owner.json read; an older image's persona.json changes read, and
    an older one's omcid.json member's; owner.json wins over an older persona's rows; a host tool's line (no envelope) by its
    `owner`, an older tree's line by its persona's rows; another tool's document, a persona without rows, an empty directory
    give nothing"""
    import tempfile
    env = {"schema": "omci-ng/1", "tool": "omcid", "uptime_s": 0, "updated_s": 0}
    new = {"changes": [{"uci": "gpon.onu.vendor_id", "n": None}], "changes_n": 1}
    oldp = {"v": 2, "changes": [{"uci": "gpon.onu.pon_slot"}], "changes_n": 0}
    cases = [("owner.json", {"owner.json": dict(env, pid=7, owner=new)}, ("gpon.onu.vendor_id", 7, "owner.json")),
             ("an older image's persona.json rows", {"persona.json": dict(env, pid=8, persona=oldp)},
              ("gpon.onu.pon_slot", 8, "persona.json")),
             ("an older image's omcid.json member", {"omcid.json": dict(env, pid=9, omcid={"persona": oldp})},
              ("gpon.onu.pon_slot", 9, "omcid.json")),
             ("owner.json beside an older persona's rows", {"owner.json": dict(env, pid=7, owner=new),
                                                            "persona.json": dict(env, pid=8, persona=oldp)},
              ("gpon.onu.vendor_id", 7, "owner.json")),
             ("today's persona.json alone (no rows)", {"persona.json": dict(env, pid=8, persona={"v": 2})}, (None, None, None)),
             ("another tool's document", {"owner.json": dict(env, tool="monitor", pid=9, owner=new)}, (None, None, None)),
             ("an empty directory", {}, (None, None, None))]
    bad = 0
    for what, files, want in cases:
        with tempfile.TemporaryDirectory() as d:
            for n, doc in files.items():
                with open(os.path.join(d, n), "w", encoding="utf-8") as f:
                    json.dump(doc, f)
            ow, pid, name = owner_of_dir(d)
        got = ((((ow or {}).get("changes") or [{}])[0]).get("uci"), pid, name)
        ok = got == want
        bad += not ok
        print("status_check: owner reader %-40s %s" % (what, "OK" if ok else "FAIL: got %r, want %r" % (got, want)))
    for what, line, want in (("a host tool's line", {"persona": {"v": 2}, "owner": new}, "gpon.onu.vendor_id"),
                             ("an older tree's line", {"persona": oldp}, "gpon.onu.pon_slot"),
                             ("a line with neither", {"persona": {"v": 2}}, None)):
        ow = owner_of_doc(line)
        got = (((ow or {}).get("changes") or [{}])[0]).get("uci")
        ok = got == want
        bad += not ok
        print("status_check: owner reader %-40s %s" % (what, "OK" if ok else "FAIL: got %r, want %r" % (got, want)))
    return bad


# ---- the schema's leaf paths (persona_fixtures.py: every leaf of persona.json carried by one of its fixtures) -----------
def _deref(spec, defs):
    return defs.get(spec[1:], spec) if isinstance(spec, str) and spec.startswith("$") else spec


def _leaf_paths(spec, path, defs, opt_only=False):
    """the leaf paths of a section; opt_only: only those inside an `__optional__` object (another kind's member of a union
    list, rule 6: a fixture set need not carry each)"""
    out = []
    def walk(s, p, opt):
        s = _deref(s, defs)
        if isinstance(s, str):
            if opt or not opt_only:
                out.append(p)
        elif isinstance(s, list):
            walk(s[1], p + ("{}" if _is_map(s) else "[]"), opt)
        elif isinstance(s, dict):
            o2 = opt or bool(s.get("__optional__"))
            for k, v in s.items():
                if k not in DUNDER:
                    walk(v, p + "." + k if p else k, o2)
    walk(spec, path, False)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", choices=TOOLS)
    ap.add_argument("--canary", action="append", default=[])
    ap.add_argument("--canaries-file")
    ap.add_argument("--all")
    ap.add_argument("--newer-than")
    ap.add_argument("--selftest", action="store_true", help="also plant defects in each passing document")
    ap.add_argument("--strip-personal", action="store_true", help="print the document without its personal fields")
    ap.add_argument("--keep-personal", action="store_true", help="with --strip-personal: keep the personal fields (the user "
                    "consented); the secret ones are removed in both modes")
    ap.add_argument("--selftest-synthetic", action="store_true", help="validate + strip-test a schema-built document per tool")
    ap.add_argument("doc", nargs="?")
    a = ap.parse_args()
    if a.selftest_synthetic:
        n = selftest_synthetic()
        print("status_check: synthetic selftest %s" % ("PASSED" if not n else "FAILED (%d)" % n))
        return 1 if n else 0
    if a.strip_personal:
        if not (a.tool and a.doc):
            ap.error("--strip-personal needs --tool T DOC")
        try:
            doc = json.loads(open(a.doc, encoding="latin1").read())
            out = strip_personal(doc, a.tool, a.keep_personal)
        except (ValueError, OSError) as e:
            print("status_check: cannot strip %s: %s" % (a.doc, e), file=sys.stderr)
            return 2
        sys.stdout.write(json.dumps(out, separators=(",", ":")) + "\n")
        return 0
    jobs = []
    if a.all:
        for t in TOOLS:
            jobs.append((t, os.path.join(a.all, t, t + ".json"), os.path.join(a.all, t, t + ".canaries"), []))
            d = os.path.join(a.all, t)
            for n in sorted(os.listdir(d)) if os.path.isdir(d) else []:
                if n.startswith(t + ".") and n.endswith(".json") and n != t + ".json":
                    jobs.append((t, os.path.join(d, n), os.path.join(d, t + ".canaries"), []))
    elif a.tool and a.doc:
        jobs.append((a.tool, a.doc, a.canaries_file, a.canary))
    else:
        ap.error("--all DIR, or --tool T DOC")
    bad = broken = 0
    for tool, path, cfile, extra in jobs:
        if not os.path.isfile(path):
            print("status_check: BROKEN PROBE: %s missing (its producer's scenario did not run)" % path)
            broken += 1
            continue
        if a.newer_than and os.path.getmtime(path) < os.path.getmtime(a.newer_than):
            print("status_check: BROKEN PROBE: %s is older than %s (not produced by this run)" % (path, a.newer_than))
            broken += 1
            continue
        can = list(extra)
        if cfile:
            if not os.path.isfile(cfile):
                print("status_check: BROKEN PROBE: %s missing" % cfile)
                broken += 1
                continue
            can += [l.strip() for l in open(cfile) if l.strip()]
        if not can:
            print("status_check: BROKEN PROBE: %s has no canary: a leak check without a planted secret measures nothing" % path)
            broken += 1
            continue
        errs = validate_text(open(path, encoding="latin1").read(), tool, can)
        print("status_check: %-9s %s  %s (%d canaries)" % (tool, "OK  " if not errs else "FAIL", path, len(can)))
        for e in errs:
            print("    " + e)
        bad += bool(errs)
        if a.selftest and not errs and selftest(path, tool, can, per_tool=bool(a.all)):
            print("status_check: BROKEN PROBE: a planted defect was not reported")
            broken += 1
    if a.selftest and a.all:
        # each tool with personal fields: at least one of its documents planted one (else its strip test was vacuous)
        for tool in sorted(TOOL_PLANTED):
            if field_paths(tool, "personal") and TOOL_PLANTED[tool] == 0:
                print("status_check: selftest strip FAIL planted  %s: no document of this tool carries a personal field: the "
                      "strip test would be vacuous" % tool)
                broken += 1
            elif field_paths(tool, "personal"):
                print("status_check: selftest strip ok   planted  %s (%d personal value(s) over its documents)" % (tool, TOOL_PLANTED[tool]))
    return 2 if broken else (1 if bad else 0)


if __name__ == "__main__":
    sys.exit(main())
