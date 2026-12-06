// SPDX-License-Identifier: GPL-2.0-only
// fake_omci_ngd_ubus.uc — a scripted `omci_ngd` ubus object (STATUS_SCHEMA §34) for harnesses that play omci_ngd without
// running it (W900, TASKS #657 C1 / C3: port_scoping/scripts/luci_replay.py's live feeder). It serves `live`, `inventory`,
// `events` from a STATE FILE the harness rewrites, read again at every call:
//
//   ucode fake_omci_ngd_ubus.uc DIR       DIR/state.json { pid, version, tier, period_ms, inv_seq, ids: [..], vals: {id: v},
//                                                          fast: [[seq, t_ms], …] (oldest first), slow: [[seq, t_ms], …]
//                                                          (an entry [seq, t_ms, [value per id of ids]] carries its own
//                                                          values: luci_replay --vary, W1410),
//                                                          inv_file, events_file (paths whose TEXT `inventory` / `events` hand
//                                                          out) }
//                                         DIR/want  the wall-clock second of the last `live` call that was a heartbeat (no
//                                                   `watch: false`) — the harness's tier switch reads it
//                                         DIR/ready once the object is published; DIR/calls.jsonl one line per call {m, args}
//
// Every sample of a ring holds the same values (vals: the report's one sample) unless its entry carries its own. The `live` window and paging are omci_ngd's
// (ngd_live.c ngd_live_window: no cursor or since ≥ seq − 1 = the newest only, else from since + 1, 64 FAST / 192 SLOW per call,
// oldest first, `more` / `slow_more`); documents are compact JSON in the daemon's key order. LIMITS: a MODEL of the daemon's
// reply (its own proof: omci-utils-ng live_sbx.py lv_api / lv_rpcd); no document cut to fit 64 KiB; `status` / `publish` absent.
'use strict';

import { readfile, open, rename } from 'fs';
import * as ubus from 'ubus';
import * as uloop from 'uloop';

const DIR = ARGV[0] ?? '/tmp/fake_omci_ngd';
const PAGE = [ 64, 192 ];

function state() {
	const t = readfile(DIR + '/state.json');
	try { return t ? json(t) : {}; } catch (e) { return {}; }
}

function log(m, args) {
	const f = open(DIR + '/calls.jsonl', 'a');
	if (f) {
		f.write(sprintf('%J\n', { m, args }));
		f.close();
	}
}

function put(name, text) {
	const f = open(DIR + '/' + name + '.tmp', 'w');
	if (f) {
		f.write(text);
		f.close();
		rename(DIR + '/' + name + '.tmp', DIR + '/' + name);
	}
}

// compact JSON (ucode's %J puts spaces in; rpcd reads a document's seq by its compact text)
function cj(v) {
	const t = type(v);
	if (t == 'array')
		return '[' + join(',', map(v, cj)) + ']';
	if (t == 'object')
		return '{' + join(',', map(keys(v), (k) => sprintf('%J', k) + ':' + cj(v[k]))) + '}';
	return sprintf('%J', v);
}

// -> [first index, count, more] over a ring of [seq, t] pairs (ngd_live_window)
function window(ring, have, since, page) {
	const n = length(ring);
	if (!n)
		return [ 0, 0, false ];
	const seq = ring[n - 1][0], oldest = ring[0][0];
	let first;
	if (!have || since >= seq - 1)
		first = seq;
	else
		first = (since + 1 < oldest) ? oldest : since + 1;
	let cnt = seq - first + 1;
	if (cnt > page)
		cnt = page;
	return [ first - oldest, cnt, first + cnt - 1 != seq ];
}

function doc(S, tool, ring, i0, cnt, tier, period) {
	const part = slice(ring, i0, i0 + cnt), m = {};
	const ids = S.ids ?? [];
	for (let i = 0; i < length(ids); i++) {
		const id = ids[i];
		m[id] = map(part, (x) => (length(x) > 2 && type(x[2]) == 'array') ? x[2][i] : ((S.vals ?? {})[id] ?? null));
	}
	const sec = { seq: cnt ? part[cnt - 1][0] : (length(ring) ? ring[length(ring) - 1][0] : 0),
		ring: (tool == 'live_slow') ? 'slow' : 'fast', tier, period_ms: period, inv_seq: S.inv_seq ?? 1,
		cost: { max_us: 0, mean_us: 0, ticks: 0 }, t: map(part, (x) => x[1]), m };
	const d = { schema: 'omci-ng/1', tool, version: S.version ?? 'fake', pid: S.pid ?? 1 };
	d[tool] = sec;
	d.uptime_s = 1;
	d.updated_s = time();
	return cj(d) + '\n';
}

function num(v) {
	return (type(v) == 'int' || type(v) == 'double') ? int(v) : null;
}

function live(a) {
	const S = state();
	const fast = S.fast ?? [], slow = S.slow ?? [];
	if (a.watch !== false && a.watch !== 0)
		put('want', sprintf('%d\n', time()));
	const tier = S.tier ?? 'slow', period = S.period_ms ?? 60000;
	const sv = num(a.since), have = sv != null;
	const w = window(fast, have, (sv != null && sv > 0) ? sv : 0, PAGE[0]);
	const r = { ok: true, seq: length(fast) ? fast[length(fast) - 1][0] : 0, pid: S.pid ?? 1, tier, period_ms: period,
		inv_seq: S.inv_seq ?? 1, slow_seq: length(slow) ? slow[length(slow) - 1][0] : 0,
		docs: [ doc(S, 'live', fast, w[0], w[1], tier, period) ] };
	const want_slow = a.slow === true || a.slow === 1;
	let sm = false;
	if (want_slow && length(slow)) {
		const ss = num(a.slow_since);
		const v = window(slow, true, (ss != null && ss > 0) ? ss : 0, PAGE[1]);
		push(r.docs, doc(S, 'live_slow', slow, v[0], v[1], 'slow', 60000));
		sm = v[2];
	}
	r.more = w[2];
	if (want_slow)
		r.slow_more = sm;
	return r;
}

uloop.init();
const conn = ubus.connect();
if (!conn) {
	warn('fake_omci_ngd_ubus: no ubusd\n');
	exit(2);
}

const methods = {
	live: { args: { since: 0, slow: false, slow_since: 0, watch: false }, call: function(req) {
		log('live', req.args);
		return live(req.args ?? {});
	} },
	inventory: { args: { inv_seq: 0 }, call: function(req) {
		log('inventory', req.args);
		const S = state(), seq = S.inv_seq ?? 1;
		if (req.args && req.args.inv_seq === seq)
			return { ok: true, inv_seq: seq, unchanged: true };
		const txt = S.inv_file ? readfile(S.inv_file) : null;
		return txt ? { ok: true, inv_seq: seq, doc: txt } : { ok: false, error: 'no_document' };
	} },
	events: { args: { seq: 0 }, call: function(req) {
		log('events', req.args);
		const S = state(), txt = S.events_file ? readfile(S.events_file) : null;
		return { ok: true, seq: 1, doc: txt ?? '' };
	} }
};
const obj = conn.publish('omci_ngd', methods);
if (!obj) {
	warn('fake_omci_ngd_ubus: publish failed: ' + ubus.error() + '\n');
	exit(2);
}
put('ready', '1\n');
uloop.run();
