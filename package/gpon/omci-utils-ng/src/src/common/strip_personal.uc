// SPDX-License-Identifier: GPL-2.0-only
// strip_personal.uc — the omci-ng/1 personal-data stripper in ucode (D12, task #453 residual, W509, 2026-09-25): a TEST REFERENCE.
//
//   ucode strip_personal.uc [--keep-personal] status_schema_v1.json <tool> <doc.json>
//
// NOT on the unit (#658 F16, W910): the logger strips in process with the C library (libomng_strip, W891) and a person runs
// /usr/bin/omng_strip (omng_strip.c, the same contract); nothing on the unit ran this script after W529 made the C stripper the
// logger's choice (it took 1.7-3.6 s per document on the unit, r569), and the package stopped installing it. It stays in the
// source tree as the third implementation of the rule: strip_uc_test.py (make test-common-strip-uc) holds it, the C stripper and
// status_check.py to the same output on every fixture (tool = the document's tool per port_scoping/omci_utils/STATUS_SCHEMA.md §1).
//
// THE RULE is status_check.py's strip_personal() (the reference; strip_uc_test.py proves the two agree, document by
// document, as ordered structures, in both modes): keep ONLY what the schema classes `diagnostic` (with --keep-personal,
// the user's consent: `personal` too), drop every `secret` field in EVERY mode (a credential a document keeps for LuCI,
// TASKS #521), every personal one without consent, AND every key the schema does not class (fail closed), keep the
// document's key order. Envelope keys are stripped by the envelope
// schema, the `<tool>` section by the tool's schema, any other top-level key is dropped. "$name" is defs[name]; an object
// with "__nullable__" may be null (a null object is kept: it carries nothing); ["list", item, n] is a list of item. A leaf
// ("<type>|<class>") keeps its value only when the class is diagnostic AND the value has the leaf's type (a value of the
// wrong shape under a diagnostic key — an object, a list, a string in an int field — is dropped, never copied); a list of
// scalars is kept whole only when every element has the type, a list of objects keeps each item stripped.
// TASKS #523 (W746, 2026-10-09), for mib.json: ["map", spec] is an object whose keys the producer chooses — a
// key of 1-64 characters of [A-Za-z0-9_.-] keeps its member (value stripped by spec), any other key drops it; a leaf classed
// `own` takes the class of its OBJECT: kept only when that object's "class" member is a string this mode keeps (diagnostic;
// with --keep-personal also personal) and its "secret" member is absent or false; type `scalar` = any string, number or bool;
// an "__optional__" key in an object spec is a marker (ignored, like "__nullable__"); a tool listed in the schema's top-level
// "bare" has no envelope: the whole document is stripped as its section (assist, service_map, tv, library).
// `authored` (W1334 part G1b) is a model document's free text: kept, but where an object's "__installed__" names a member path
// that is true (the document's model is installed) only with --keep-personal — unless the leaf's object's "source" is "family"
// or "module" (the shipped library's / the module's words). status_check._strip is the reference.
//
// OUTPUT: the stripped document as one line of JSON + "\n" on stdout, rc 0. ANY error — wrong arguments, an unreadable or
// invalid schema, an unknown tool, an unreadable document, a document that is not strict JSON (RFC 8259 as Python's
// json.loads reads it: NaN/Infinity/-Infinity accepted; no trailing commas, single quotes, leading zeros, raw control
// characters or trailing data) or not an object — prints NOTHING on stdout and exits non-zero (2), with one line on stderr
// that never quotes the document. The caller then stores nothing rather than the raw file.
//
// Why a parser of its own instead of json(): json-c accepts what Python refuses (trailing commas, single quotes, leading
// zeros) and re-prints numbers lossily (14 significant digits; integers past 64 bits clamp). Here every kept string and
// number is copied as its ORIGINAL TOKEN, so what survives is byte-for-byte what the producer wrote.
// LIMITS: Python refuses some inputs this accepts for implementation reasons only (nesting past its recursion limit,
// integers of more than 4300 digits); a byte >= 0x80 is kept as the producer wrote it (Python, reading latin-1, re-escapes
// it as a \u00XX escape; the text is the same); no producer emits any of these (STATUS_SCHEMA.md §2). Cost: ~0.23 s for an
// 11 KB events.json under qemu-mips on the build host, 1.7-3.6 s per document on the unit (TASKS #466) — omng_strip does the
// same in ~5 ms under qemu (strip_uc_test.py --time); pon_watch runs a stripper only when a file changed.
'use strict';

import { readfile } from 'fs';

function fail(msg) {
	warn('strip_personal: ' + msg + '\n');
	exit(2);
}

// ---- the tokenizer: one POSIX ERE alternation; the tokens must cover the text exactly, or it is not JSON
const CTL = chr(1) + '-' + chr(31);          // raw control bytes are refused inside strings (Python's strict mode)
const TOKEN = regexp(
	'[ \t\n\r]+' +
	'|"([^"\\\\' + CTL + ']|\\\\(["\\\\/bfnrt]|u[0-9a-fA-F]{4}))*"' +
	'|-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][-+]?[0-9]+)?' +
	'|true|false|null|NaN|Infinity|-Infinity' +
	'|[][{}:,]', 'g');

function tokens(text) {
	let m = match(text, TOKEN) ?? [], out = [], covered = 0;
	for (let x in m) {
		let t = x[0], c = ord(t, 0);
		covered += length(t);
		if (c != 32 && c != 9 && c != 10 && c != 13)
			push(out, t);
	}
	// match() skips what no alternative accepts; a skipped byte (or a NUL, where the regex stops) is a syntax error
	return (covered == length(text)) ? out : null;
}

// The key as Python sees it, for lookup only: \-escapes decoded when they give printable ASCII; any other character
// becomes \x01 + its code point in hex, which no schema key contains and which is the same for the escape u00e9 and a
// raw 0xe9 byte (Python reads the file as latin-1), so two keys compare equal here exactly when they do in Python.
const PLAIN_KEY = regexp('^"[] !#-[^-~]*"$');   // printable ASCII but '"' and '\\' (POSIX: ']' first, no escapes)
const ESC = { '"': 34, '\\': 92, '/': 47, 'b': 8, 'f': 12, 'n': 10, 'r': 13, 't': 9 };
const CANON = {};
function canon(tok) {
	let k = CANON[tok];
	if (k != null)
		return k;
	let inner = substr(tok, 1, length(tok) - 2);
	if (match(tok, PLAIN_KEY))
		k = inner;
	else {
		k = '';
		for (let i = 0; i < length(inner); i++) {
			let cp = ord(inner, i);
			if (cp == 92) {
				let e = substr(inner, i + 1, 1);
				if (e == 'u') { cp = hex(substr(inner, i + 2, 4)); i += 5; }
				else { cp = ESC[e]; i += 1; }
			}
			k += (cp >= 32 && cp < 127) ? chr(cp) : sprintf('\x01%04x', cp);
		}
	}
	CANON[tok] = k;
	return k;
}

// Strict JSON (Python's grammar) -> a tree: a JSON object is a ucode object (canonical key -> value, insertion order),
// an array a ucode array, and every scalar its ORIGINAL TOKEN as a string ('"text"', '12', '1.5e3', 'true', 'null').
// Iterative, so no depth limit of its own. Returns BAD on any syntax error.
const BAD = {};
function parse(text) {
	let T = tokens(text);
	if (T == null)
		return BAD;
	// states: 0 value · 5 value or ']' (after '[') · 1 key or '}' (after '{') · 4 key · 2 ':' · 3 ',' or close · 6 end
	let n = length(T), stack = [], kst = [], state = 0, root = BAD, val;
	for (let i = 0; i < n; i++) {
		let t = T[i], c = ord(t, 0);
		if (state == 0 || state == 5) {
			if (c == 123) { push(stack, {}); push(kst, null); state = 1; continue; }
			if (c == 91) { push(stack, []); push(kst, null); state = 5; continue; }
			if (state == 5 && c == 93) { val = pop(stack); pop(kst); }
			else if (c == 44 || c == 58 || c == 93 || c == 125) return BAD;
			else val = t;                                  // a scalar: the tokenizer admitted only valid ones
		}
		else if (state == 1 || state == 4) {
			if (state == 1 && c == 125) { val = pop(stack); pop(kst); }
			else if (c == 34) { kst[length(kst) - 1] = canon(t); state = 2; continue; }
			else return BAD;
		}
		else if (state == 2) {
			if (c != 58) return BAD;
			state = 0;
			continue;
		}
		else if (state == 3) {
			let top = stack[length(stack) - 1], obj = type(top) == 'object';
			if (c == 44) { state = obj ? 4 : 0; continue; }
			if ((c == 125 && obj) || (c == 93 && !obj)) { val = pop(stack); pop(kst); }
			else return BAD;
		}
		else
			return BAD;                                    // state 6: data after the document
		let d = length(stack);
		if (d == 0) { root = val; state = 6; continue; }
		let top = stack[d - 1];
		if (type(top) == 'object')
			top[kst[d - 1]] = val;                         // a repeated key keeps its first position, takes the last value (Python's dict)
		else
			push(top, val);
		state = 3;
	}
	return (state == 6) ? root : BAD;
}

// ---- the schema
let SCHEMA;
const LEAF = {};                             // leaf spec -> [ base type, nullable, kept in this mode, own, authored ]
let KEEP_PERSONAL = false;                   // --keep-personal: the user consented (personal kept; secret never)
const MAPKEY = regexp('^[A-Za-z0-9_.-]{1,64}$');   // a ["map", spec] key that survives (structure, never data)
function dunder(k) { return k == '__nullable__' || k == '__optional__' || k == '__installed__'; }
function is_map(spec) { return type(spec) == 'array' && length(spec) >= 2 && spec[0] == 'map'; }

function leaf(spec) {                        // "int?|personal", as status_check._leaf (which strips every trailing '?')
	let l = LEAF[spec];
	if (l)
		return l;
	let bar = index(spec, '|');
	if (bar < 0) fail('schema leaf without a class');
	let ty = substr(spec, 0, bar), cls = substr(spec, bar + 1), base = ty;
	while (length(base) && substr(base, length(base) - 1) == '?') base = substr(base, 0, length(base) - 1);
	if (!(cls in [ 'diagnostic', 'personal', 'secret', 'own', 'authored' ]) || !(base in [ 'int', 'num', 'str', 'bool', 'scalar' ]))
		fail('schema leaf with an invalid type or class');
	let nullable = substr(ty, length(ty) - 1) == '?';
	if (nullable && substr(ty, 0, length(ty) - 1) != base)
		fail('schema: an unknown type');            // "int??": _type_ok raises on it
	let keep = cls == 'diagnostic' || (cls == 'personal' && KEEP_PERSONAL);   // secret: never; own: its object decides
	l = [ base, nullable, keep, cls == 'own', cls == 'authored' ];
	LEAF[spec] = l;
	return l;
}

function resolve(spec) {
	if (type(spec) == 'string' && ord(spec, 0) == 36) {   // "$name"
		let d = SCHEMA.defs?.[substr(spec, 1)];
		if (d == null) fail('schema: an undefined $reference');
		return d;
	}
	return spec;
}

function own_member(v) {                     // an object member that is an own leaf, or a list of own scalars
	v = resolve(v);
	if (type(v) == 'array' && !is_map(v)) v = resolve(v[1]);
	return type(v) == 'string' && leaf(v)[3];
}

function check_schema(spec) {                // status_check's import-time check: every leaf carries a valid class
	spec = resolve(spec);
	if (type(spec) == 'string')
		leaf(spec);
	else if (type(spec) == 'array') {
		if (length(spec) < 2) fail('schema: a list spec without an item');
		check_schema(spec[1]);
	}
	else if (type(spec) == 'object') {
		let own = false;
		for (let k in spec)
			if (!dunder(k)) { check_schema(spec[k]); if (own_member(spec[k])) own = true; }
		if (own && resolve(spec['class']) !== 'str|diagnostic')
			fail('schema: an object with an own leaf needs "class": "str|diagnostic"');
	}
	else
		fail('schema: a spec that is neither a leaf, a list nor an object');
}

function type_ok(l, v) {                     // status_check._type_ok, on a token
	if (type(v) != 'string')
		return false;                            // an object or a list is no leaf value
	let c = ord(v, 0);
	if (c == 110)                                // null
		return l[1];
	let base = l[0];
	if (base == 'scalar') return true;           // any string, number or bool (null handled above)
	if (base == 'str') return c == 34;
	if (base == 'bool') return c == 116 || c == 102;
	let num = c == 45 || (c >= 48 && c <= 57) || c == 78 || c == 73;
	if (base == 'num') return num;
	return num && index(v, '.') < 0 && index(v, 'e') < 0 && index(v, 'E') < 0 && index(v, 'I') < 0 && c != 78;
}

// status_check._own_ok: the object's "class" member a string this mode keeps, its "secret" member absent or false
function own_ok(v) {
	let c = v['class'];
	if (type(c) != 'string' || ord(c, 0) != 34) return false;
	let k = canon(c);
	if (!(k == 'diagnostic' || (KEEP_PERSONAL && k == 'personal'))) return false;
	return !exists(v, 'secret') || v['secret'] == 'false';
}

// status_check._installed: the object v says its model document is installed (its spec's __installed__ names a true member)
function installed(spec, v) {
	let p = spec['__installed__'];
	if (type(p) != 'string') return false;
	for (let k in split(p, '.')) {
		if (type(v) != 'object') return false;
		v = v[k];
	}
	return v == 'true';
}
// a leaf's keep flag: own follows its object (own), authored its object's verdict (auth), any other its class in this mode
function leaf_keeps(l, own, auth) { return l[3] ? own : l[4] ? auth : l[2]; }
// status_check._strip: the value to keep, or DROP (own: the enclosing object passed own_ok — for its own leaves; auth: the
// enclosing object's verdict on its authored leaves; inst: under a model document that says it is installed)
const DROP = {};
function strip(spec, v, own, inst, auth) {
	spec = resolve(spec);
	let ts = type(spec);
	if (ts == 'string') {
		let l = leaf(spec);
		return (leaf_keeps(l, own, auth) && type_ok(l, v)) ? v : DROP;
	}
	if (is_map(spec)) {
		if (type(v) != 'object')
			return DROP;
		let out = {};
		for (let k in v) {
			if (!match(k, MAPKEY)) continue;
			let y = strip(spec[1], v[k], false, inst, true);
			if (y !== DROP) out[k] = y;
		}
		return out;
	}
	if (ts == 'array') {
		let item = resolve(spec[1]);
		if (type(v) != 'array')
			return DROP;
		if (type(item) == 'string') {
			let l = leaf(item);
			if (!leaf_keeps(l, own, auth))
				return DROP;
			for (let x in v)
				if (!type_ok(l, x)) return DROP;
			return v;
		}
		let out = [];
		for (let x in v) {
			let y = strip(item, x, false, inst, true);
			if (y !== DROP) push(out, y);
		}
		return out;
	}
	if (v == 'null')
		return v;                                // a null object carries nothing
	if (type(v) != 'object')
		return DROP;
	let out = {}, o = own_ok(v), src = v['source'];
	inst = inst || installed(spec, v);
	let a = KEEP_PERSONAL || !inst || (type(src) == 'string' && ord(src, 0) == 34 && canon(src) in [ 'family', 'module' ]);
	for (let k in v) {
		if (!dunder(k) && exists(spec, k)) {
			let y = strip(spec[k], v[k], o, inst, a);
			if (y !== DROP) out[k] = y;
		}
	}
	return out;
}

function emit(v, out) {
	let t = type(v);
	if (t == 'object') {
		push(out, '{');
		let first = true;
		for (let k in v) {
			if (!first) push(out, ',');
			first = false;
			push(out, sprintf('%J', k), ':');      // only schema keys (printable ASCII) survive: %J prints them exactly
			emit(v[k], out);
		}
		push(out, '}');
	}
	else if (t == 'array') {
		push(out, '[');
		for (let i = 0; i < length(v); i++) {
			if (i) push(out, ',');
			emit(v[i], out);
		}
		push(out, ']');
	}
	else
		push(out, v);                            // the producer's own token
}

// ---- main
let A = ARGV;
if (length(A) == 4 && A[0] == '--keep-personal') {
	KEEP_PERSONAL = true;
	A = slice(A, 1);
}
if (length(A) != 3)
	fail('usage: ucode strip_personal.uc [--keep-personal] <schema.json> <tool> <doc.json>');

let stext = readfile(A[0]);
if (stext == null) fail('cannot read the schema');
try { SCHEMA = json(stext); } catch (e) { fail('the schema is not JSON'); }
if (type(SCHEMA) != 'object' || type(SCHEMA.envelope) != 'object' || type(SCHEMA.tools) != 'object')
	fail('the schema has no envelope or tools');
let tool = A[1];
if (type(SCHEMA.tools[tool]) != 'object')
	fail('unknown tool (want one of: ' + join(' ', keys(SCHEMA.tools)) + ')');
for (let t in SCHEMA.tools) check_schema(SCHEMA.tools[t]);
for (let k in SCHEMA.envelope) check_schema(SCHEMA.envelope[k]);
let bare = false;                            // a tool whose document IS its section (no envelope: the schema's "bare")
if (SCHEMA.bare != null) {
	if (type(SCHEMA.bare) != 'array') fail('schema: "bare" is not a list');
	for (let t in SCHEMA.bare) {
		if (type(t) != 'string' || type(SCHEMA.tools[t]) != 'object') fail('schema: a bare tool that is not a tool');
		if (t == tool) bare = true;
	}
}

let text = readfile(A[2]);
if (text == null) fail('cannot read the document');
let doc = parse(text);
if (doc === BAD) fail('the document is not strict JSON');
if (type(doc) != 'object') fail('the document is not a JSON object');

let res = {};
if (bare)
	res = strip(SCHEMA.tools[tool], doc, false, false, true);
else for (let k in doc) {
	let y;
	if (k == tool) y = strip(SCHEMA.tools[tool], doc[k], false, false, true);
	else if (exists(SCHEMA.envelope, k)) y = strip(SCHEMA.envelope[k], doc[k], false, false, true);
	else continue;
	if (y !== DROP) res[k] = y;
}
let out = [];
emit(res, out);
push(out, '\n');
print(join('', out));
exit(0);
