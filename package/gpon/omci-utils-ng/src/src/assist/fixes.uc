// SPDX-License-Identifier: GPL-2.0-only
// fixes.uc — the Connection Assistant's fixes: apply / undo one finding's fix (P3, TASKS #486). Contract: port_scoping/
// isp_compat/DESIGN_COMPAT_ASSISTANT.md §4.4-§4.5; notes, safety and tests: port_scoping/isp_compat/IMPL_P3_ASSIST.md §5.
//
// Installed as /usr/share/omci-ng/assist/fixes.uc next to diagnose.uc (loaded from this file's own directory).
// `loadfile(path)()` returns:
//   apply(id, opts)   the fix of the CURRENT finding <id> (the diagnosis is run again, or opts.doc is used). TASKS #672:
//                     every fix is a SETTING change (the rules language, its assistant rules files and the per-OLT memory
//                     are deleted, W970 §1.5):
//                     uci    -> the previous values are recorded in /etc/omci-ng/assistant.state (0600), then set,
//                               committed and announced exactly as LuCI's Save & Apply does: rpcd's `uci apply` commits
//                               and calls procd's `service event {type: config.change, data: {package}}` (rpcd uci.c
//                               rpc_uci_apply_config -> rpc_uci_trigger_event, DATA) — the procd triggers of
//                               /etc/init.d/{config_onu,monitor,omci_ngd,gpon} then run as after a Save.
//                     ask    -> the same as uci, with the values the user typed (opts.values), each judged by THE option
//                               validator (key_check below: the module's registry, which LuCI's fields read too).
//                               Every value equal to the one stored (a serial number entered again) -> `unchanged`: a
//                               success, nothing written, recorded or counted — also when the ask is applied already
//                               (other values: already-applied, undo first).
//                     tier 2 -> an attempt (a re-registration), judged and counted by THE ATTEMPT RULE below (attempt_gate,
//                               the ONE copy the agent API calls too): the OLT's verdict on each earlier attempt decides
//                               (accepted: 4 free per 24 h, the 5th needs opts.i_understand; refused: the 2nd warns, the 3rd
//                               needs it), and an automated attempt waits for the previous one's outcome (the cool-down).
//                     tier 2 with fix.counts_attempts false (nothing reaches the provider) is not counted as an attempt;
//                     nor is one the OLT cannot see (O1).
//                     IDENTITY -> a fix whose option the option table flags `olt` (part of what the OLT sees: choose_model,
//                               set_slot, set_ip_hosts, set_uni_type) writes nothing itself and keeps no record: its ONE
//                               write is the journal's trial (apply_trial below; W1334 §5.6 part R2a) — kept if the line
//                               stays up, else undone — and its undo is the journal's revert.
//                     (TASKS #672: a finding with several alternative fixes — `fixes[]`, `choice`, switching — went with the
//                     VLAN split and the emulated items; every finding offers one fix.)
//   undo(id, opts)    (an identity fix on trial: the journal's revert of it.) Else restores exactly what apply changed: every
//                     UCI option back to its recorded previous value (absent stays
//                     absent). Refused when the user changed an option since (opts.force overrides). A tier-2 undo is
//                     recorded as an attempt, never refused: the owner taking back a change from the page or the command line
//                     is the owner's own action, like LuCI's Save & Apply (no cool-down).
//   explain(id, doc)  the finding and what its fix would change, for `omci_assist explain`.
// opts: { root, values: {option: text}, i_understand, force, doc, trace, no_trace, ubus } (ubus: the caller's
//         connection — rpcd's —, else this process opens its own)
// Every result: { ok, id, code, error?, warning?, … } — `code` is stable (CODES.md "fix results"); `error` is English, and
// EVERY refusal (ok false) carries one, never empty (the page has nothing else to show; assist_test.py group `refusals`).
// ⛔ A credential value (ploam_password, LOID, LOID password) is never printed, logged or returned: only its NAME.
'use strict';

const fs = require('fs');
const uci = require('uci');
const DIR = sourcepath(0, true);
const D = loadfile(DIR + '/diagnose.uc')();

const CREDENTIAL = { ploam_password: true, omci_lpwd: true, omci_loid: true, nPassword: true };

// THE ATTEMPT RULE's numbers (TASKS #679, from the evidence of W1050: a fix took 1-2 re-registrations; no OLT on record locked a
// line out for any count; the one lockout source counts BAD attempts — "after 3 bad attempts the SLID and PON port will be
// blacklisted"; the one slow OLT punishes a return that comes too CLOSE to a leave, not a number of them)
const DAY_S = 86400;
const ACCEPTED_ACK = 5;                  // OLT-accepted re-registrations: 4 free per 24 h, the 5th needs i_understand
const REFUSED_WARN = 2, REFUSED_ACK = 3; // OLT-refused ones: the one that could be the 2nd warns, the 3rd needs i_understand
const COOLDOWN_S = 600;                  // an AUTOMATED attempt waits for the previous one's outcome, or this long
const HELD_S = 60;                       // accepted = an O5 held this long, with the OLT's OMCI in it (ag_timer.c AG_SETTLE_S)
// a credential trial reverts after this many CONSECUTIVE rejections with no acceptance between them: one more than the most a
// correct credential has met (DATA: MEO's Nokia rejected a correct password for up to 3 discovery windows after a leave of
// ours, then admitted it — ISSUE_MEO_NOKIA_REJOIN.md F1/F3); a CTC OLT rejecting a wrong one every ~10 s reaches it in ~40 s
const REJECT_K = 4;

function shown(opt, v) {
	return CREDENTIAL[opt] ? '(hidden)' : v;
}

// ---------------------------------------------------------------------------------------------- plumbing
function sh(cmd, secs) {
	const p = fs.popen(sprintf('timeout %d sh -c %s', secs ?? 10, D.shellquote(cmd)), 'r');
	if (!p)
		return { rc: -1, out: '' };
	const out = p.read('all') ?? '';
	return { rc: p.close(), out: out };
}

// THE OPTION VALIDATOR (W1023: gpon_keys.c gk_check over the registry's format table — the ONE validator of config_onu's bring-up
// and apply, LuCI's fields (through the forms `config_onu keys` prints) and the agent API; `config_onu key_check` is its door for
// a writer that is not C). W1026: the assistant's asks are judged here too — the copy of the checks this file carried (VALIDATE)
// had drifted from the module (the PVID refused VLAN 0, a serial's vendor code had to be letters). Every [cfg, sec, opt, value]
// goes in ONE batch, KEY=VALUE lines on stdin (never argv: a credential), so a related option given in the batch (ploam_password's
// format) is judged with it. A LIST value (an array) goes as one KEY=ITEM line per item (W1189 package K: gk_check judges a list
// option per item). -> { refused: { 'cfg.sec.opt': why }, unknown: { … }, error } — `unknown` = an option without a row in the
// registry; `error` = the validator could not run. A credential's value is never in a reason (gk_check names it only).
function key_check(P, pairs) {
	const out = { refused: {}, unknown: {}, error: null }, lines = [];
	for (let p in pairs) {
		const k = p[0] + '.' + p[1] + '.' + p[2];
		for (let v in (type(p[3]) == 'array') ? map(p[3], (x) => '' + x) : [ (p[3] == null) ? '' : '' + p[3] ]) {
			if (index(v, '\n') >= 0) {
				out.refused[k] = 'a value holds a line break';
				continue;
			}
			push(lines, k + '=' + v + '\n');
		}
	}
	if (!length(lines))
		return out;
	const dir = fs.mkdtemp(P.tmp + '/omci_keys.XXXXXX');
	if (!dir) {
		out.error = 'no temporary directory for the option validator';
		return out;
	}
	const batch = dir + '/batch';
	fs.writefile(batch, join('', lines));
	fs.chmod(batch, 0600);
	const r = sh(sprintf('%s key_check <%s', D.shellquote(P.config_onu), D.shellquote(batch)), 30);
	fs.unlink(batch);
	fs.rmdir(dir);
	if (r.rc != 0 && r.rc != 1) {
		out.error = sprintf('the option validator could not run (config_onu key_check, exit %d)', r.rc);
		return out;
	}
	for (let l in split(r.out, '\n')) {
		const f = split(l, '\t');
		if (length(f) >= 3 && (f[0] == 'refused' || f[0] == 'unknown'))
			out[f[0]][f[1]] = join('\t', slice(f, 2));
	}
	return out;
}

// an ask's typed values ([opt, value] in gpon.onu) through key_check: the PLOAM password is typed in its TEXT notation (spaces and
// symbols included; ploam_in_notation stores it in the unit's), so the batch names that format. -> null, or { option, error }
function ask_refusal(P, vals) {
	const pairs = map(vals, (x) => [ 'gpon', 'onu', x[0], x[1] ]);
	if (length(filter(vals, (x) => x[0] == 'ploam_password')))
		unshift(pairs, [ 'gpon', 'onu', 'ploam_password_fmt', 'text' ]);
	const r = key_check(P, pairs);
	if (r.error)
		return { option: null, error: r.error };
	for (let x in vals) {
		const k = 'gpon.onu.' + x[0];
		if (r.refused[k])
			return { option: x[0], error: r.refused[k] };
		if (r.unknown[k])
			return { option: x[0], error: k + ': not an option the module knows' };
	}
	return null;
}

function logline(P, msg) {
	if (fs.stat(P.logger))
		sh(sprintf('%s -t omci_assist %s', D.shellquote(P.logger), D.shellquote(msg)), 3);
}

// omcid and procd over ubus (#658 W903 F10, W910): the process's ONE connection (diagnose.uc bus: the caller's — rpcd's opts.ubus,
// taken by every entry point below with bus_use — or one of the program's own). No `sh` + `ubus` CLI: procd's config.change
// event after a UCI fix.
function bus_use(opts) {
	D.bus_use(opts);
}
// -> { reply, status } (status 0 = answered; a reply null with status 0 = an answer without data, e.g. procd's event)
function bus_call(P, obj, method, args) {
	const c = D.bus(P);
	if (!c)
		return { reply: null, status: -1 };
	const r = c.call(obj, method, args ?? {});
	return { reply: r, status: (r == null) ? (c.error(true) ?? 0) : 0 };
}

function mkdir_p(path) {
	let cur = '';
	for (let part in split(path, '/')) {
		if (part == '') continue;
		cur += '/' + part;
		if (!fs.stat(cur))
			fs.mkdir(cur, 0755);
	}
	return fs.stat(path) != null;
}

// one assistant action at a time (the page and the CLI can both call): an atomic mkdir, taken over after 60 s
function lock(P) {
	mkdir_p(P.run);
	for (let i = 0; i < 50; i++) {
		if (fs.mkdir(P.lock, 0700))
			return true;
		const st = fs.stat(P.lock);
		if (st && time() - st.mtime > 60) {
			fs.rmdir(P.lock);
			continue;
		}
		sleep(100);
	}
	return false;
}

function unlock(P) {
	fs.rmdir(P.lock);
}

function write_atomic(path, text, mode) {
	const tmp = sprintf('%s.tmp.%d', path, time());
	const f = fs.open(tmp, 'w');
	if (!f)
		return false;
	fs.chmod(tmp, mode);
	const n = f.write(text);
	f.close();
	if (n != length(text) || !fs.rename(tmp, path)) {
		fs.unlink(tmp);
		return false;
	}
	return true;
}

// an attempt inside the last 24 h; a time AFTER now (the clock jumped back, no NTP yet) counts too — the safe side
// E5: the uptime (CLOCK_MONOTONIC s, the recording's clock) as an integer, or null
function up_now(P) {
	const u = D.read_uptime(P);
	return (u == null) ? null : int(u);
}

function in_window(t, now) {
	return type(t) == 'int' && (t > now || now - t < DAY_S);
}

function state_save(P, st) {
	st.version = 1;
	// keep the attempts of the last 24 h and never more than 20
	st.attempts = slice(filter(st.attempts, (a) => in_window(a.time_s, time())), -20);
	return mkdir_p(substr(P.state, 0, rindex(P.state, '/'))) && write_atomic(P.state, sprintf('%J\n', st), 0600);
}

function attempts_24h(st) {
	const now = time();
	return length(filter(st.attempts, (a) => in_window(a.time_s, now)));
}

// THE ATTEMPT RULE — ONE copy: the assistant's tier-2 fixes (apply_locked, undo_locked) and the agent API's trials, reverts and
// actions (agent.uc) call these (W1024, TASKS #679). It answers two questions about a re-registration: does the OLT SEE it, and
// may it go ahead now.
// SEEN: a re-registration counts only when the OLT can see it — not in O1, where the module has no downstream sync and sends
// nothing upstream (an ONU transmits only once the OLT has given it the upstream overhead, G.984.3's activation; W1022 41: a
// credential trial in O1 spent 2 of the 3 daily attempts on nothing). An apply the OLT did not see is marked on its own record
// (rec.apply_uncounted) and counted at its undo when the line has come back by then. A line state that cannot be read counts.
// GO AHEAD (attempt_gate), from the OLT's verdict on every earlier attempt of the last 24 h (attempt_outcome):
//   THE OUTCOME IS DECIDED OVER THE WHOLE WINDOW (COOLDOWN_S from the attempt), by persistence and the final result — never
//   by the first event (W1053, the orchestrator: MEO's Nokia rejects a CORRECT password for 1-3 windows, then admits it):
//   accepted  at any point in the window the module reached O5 and held it HELD_S with the OLT's OMCI in it — also after
//             rejections. 4 accepted are free; the 5th needs the acknowledgement (an anti-runaway rail: no OLT on record punished
//             any count). Known as soon as it happens
//   refused   the window ENDED with no acceptance and at least one REAL rejection in it: a Deactivate_ONU-ID /
//             Disable_Serial_Number for us within PASSWORD_WINDOW_MS after our upstream Password (the OLT read the credential and
//             turned it down: omci_ngd's PLOAM ring, diagnose.uc's own reader), the OLT's LOID verdict 2 / 3 / 4 (omcid's
//             olt_requests.json logical_id_check), or O7. The one that could be the 2nd warns; the 3rd needs the acknowledgement
//   unknown   the window ended with neither (not admitted, never rejected — or no record of the line): counted with the accepted
//   pending   the window has not ended and no acceptance yet (rejections so far decide nothing: an OLT may still admit it)
//   (the agent's credential trial does not wait for the window: it reverts after REJECT_K consecutive rejections —
//   attempt_rejections)
// THE COOL-DOWN (automated attempts only: the assistant's tier-2 fixes, the agent's trials, reverts and actions — never the owner's
// own Save & Apply, which applies at once): none until the previous attempt's outcome is known as accepted, or COOLDOWN_S has
// passed. The one exception is taking back the change the OLT refused (undo_of = that attempt's id): at once — every discovery
// window repeats a refused credential, and only taking it back stops it (W1050 §4.3). An acknowledgement passes every limit.
// An outcome once known (accepted / refused) is stored on the record (attempt_resolve) and never judged again.
// the line as the monitor reports it (its document, while its writer runs): { ploam, los }, null = not known
function line_state(P) {
	const m = D.readjson(P.monitor);
	const mon = (type(m) == 'object' && D.alive(P, m.pid) && type(m.monitor) == 'object') ? m.monitor : null;
	return { ploam: (mon && type(mon.ploam) == 'object' && type(mon.ploam.state) == 'int') ? mon.ploam.state : null,
		los: (mon && type(mon.optic) == 'object' && type(mon.optic.los) == 'bool') ? mon.optic.los : null };
}

function olt_sees(line) {
	return line.ploam == null || line.ploam != 1;
}

function boot_now(P) {
	return trim(fs.readfile(P.boot_id) ?? '');
}

// a status document's section while its writer runs (STATUS_SCHEMA §3), else null
function live_section(P, path, tool) {
	const d = D.readjson(path);
	return (type(d) == 'object' && d.schema == 'omci-ng/1' && d.tool == tool && type(d[tool]) == 'object' && D.alive(P, d.pid)) ?
		d[tool] : null;
}

// what the line did, as the judgement reads it: omci_ngd's PLOAM timeline of this boot (O-state changes, OLDEST first; null = no
// record), omcid's last downstream OMCI message (omci_stats.json down.last_s, CLOCK_MONOTONIC s; null = none), now, the boot
function line_record(P) {
	const ev = live_section(P, P.events, 'ngd_events');
	const os = live_section(P, P.omci_stats, 'omci_stats');
	const oq = live_section(P, P.oltreq, 'olt_requests');
	const la = oq ? oq.logical_id_check : null;
	let tl = null;
	if (ev && type(ev.timeline) == 'array') {
		tl = filter(ev.timeline, (t) => type(t) == 'object' && t.source == 'event' && type(t.mono_ms) == 'int' && type(t.state) == 'int');
		sort(tl, (a, b) => a.mono_ms - b.mono_ms);
	}
	const last = (os && type(os.down) == 'object' && type(os.down.last_s) == 'int' && os.down.last_s > 0) ? os.down.last_s : null;
	const up = D.read_uptime(P);
	// the OLT's rejections, oldest first, each { mono_ms }: a stop for us after our Password (diagnose.uc ploam_facts / stop_is_ours)
	let rej = null;
	if (ev) {
		const pf = D.ploam_facts(ev);
		rej = [];
		for (let st in pf.stops) {
			if (type(st.mono_ms) != 'int' || !D.stop_is_ours(st, pf.onu_id))
				continue;
			for (let pw in pf.password)
				if (type(pw.from) == 'int' && st.mono_ms >= pw.from && st.mono_ms - (pw.to ?? pw.from) <= D.PASSWORD_WINDOW_MS) {
					push(rej, { mono_ms: st.mono_ms, pw_ms: pw.from });
					break;
				}
		}
		sort(rej, (a, b) => a.mono_ms - b.mono_ms);
	}
	const loid = (type(la) == 'object' && (la.status == 2 || la.status == 3 || la.status == 4) && type(la.last_s) == 'int') ?
		la.last_s * 1000 : null;
	return { timeline: tl, rejections: rej, loid_ms: loid, omci_s: last, now_ms: (up == null) ? null : int(up * 1000),
		boot: boot_now(P) };
}

// the attempt's age in s: on this boot's monotonic clock when it was made on this boot, else the wall clock (never below 0)
function attempt_age_s(a, L) {
	if (a.boot == L.boot && type(a.up_ms) == 'int' && L.now_ms != null)
		return max(0, int((L.now_ms - a.up_ms) / 1000));
	return max(0, time() - a.time_s);
}

// the judgement's start for an attempt: { from (ms), tl (the timeline from it, oldest first) } — the attempt, or the module's own
// leave after it (down to O0 / O1): what came before is the previous session's. An attempt of an earlier boot: this whole boot
function judged_from(a, L) {
	let from = (a.boot == L.boot) ? a.up_ms : 0;
	let tl = filter(L.timeline, (t) => t.mono_ms > from);
	for (let i = 0; i < length(tl); i++)
		if (tl[i].state <= 1) {
			from = tl[i].mono_ms - 1;
			tl = slice(tl, i);
			break;
		}
	return { from: from, tl: tl };
}

// the O5 sessions of tl that were ACCEPTED (held HELD_S with the OLT's OMCI in them), each { from, to (null: still on) }
function accepted_sessions(L, tl) {
	const out = [];
	for (let i = 0; i < length(tl); i++) {
		const t = tl[i];
		if (t.state != 5 || t.previous == 5)
			continue;
		const end = (i + 1 < length(tl)) ? tl[i + 1].mono_ms : null;
		const held = ((end ?? L.now_ms ?? t.mono_ms) - t.mono_ms) >= HELD_S * 1000;
		const omci = L.omci_s != null && L.omci_s * 1000 + 999 >= t.mono_ms && (end == null || L.omci_s * 1000 <= end + 999);
		if (held && omci)
			push(out, { from: t.mono_ms, to: end });
	}
	return out;
}

// every real rejection in (from, to] (ms), oldest first: the OLT turning our Password down, its LOID verdict, O7
function rejections(L, from, to, tl) {
	const out = [];
	for (let r in (L.rejections ?? []))
		if (r.mono_ms > from && r.pw_ms > from && (to == null || r.mono_ms <= to))
			push(out, r.mono_ms);
	if (L.loid_ms != null && L.loid_ms > from && (to == null || L.loid_ms <= to))
		push(out, L.loid_ms);
	for (let x in tl)
		if (x.state == 7 && (to == null || x.mono_ms <= to))
			push(out, x.mono_ms);
	sort(out, (a, b) => a - b);
	return out;
}

// one attempt's outcome: accepted | refused | pending | unknown (the rule's comment above)
function attempt_outcome(a, L) {
	if (a.outcome == 'accepted' || a.outcome == 'refused')
		return a.outcome;
	const late = attempt_age_s(a, L) >= COOLDOWN_S;
	if (type(a.boot) != 'string' || type(a.up_ms) != 'int' || L.timeline == null)
		return late ? 'unknown' : 'pending';
	const j = judged_from(a, L);
	const wend = j.from + COOLDOWN_S * 1000;
	if (length(filter(accepted_sessions(L, j.tl), (x) => x.from <= wend)))
		return 'accepted';
	if (!late)
		return 'pending';
	return length(rejections(L, j.from, wend, j.tl)) ? 'refused' : 'unknown';
}

// store every outcome now known on its record -> true when one was stored
function attempt_resolve(st, L) {
	let changed = false;
	for (let a in st.attempts) {
		if (a.outcome == 'accepted' || a.outcome == 'refused')
			continue;
		const o = attempt_outcome(a, L);
		if (o == 'accepted' || o == 'refused') {
			a.outcome = o;
			a.outcome_s = time();
			changed = true;
		}
	}
	return changed;
}

// the last 24 h by outcome; accepted counts the pending and the unknown ones too (an attempt counts as accepted until the OLT
// rejects it)
function attempt_counts(st, L) {
	const now = time();
	const c = { n: 0, accepted: 0, refused: 0, pending: 0, unknown: 0 };
	for (let a in st.attempts) {
		if (!in_window(a.time_s, now))
			continue;
		c.n++;
		c[attempt_outcome(a, L)]++;
	}
	return c;
}

// seconds the next automated attempt still waits (0 = none): the newest attempt's outcome not known as accepted, younger than
// COOLDOWN_S — unless this attempt takes back that refused change (undo_of = its id)
function cooldown_left(st, L, undo_of) {
	const now = time();
	let last = null;
	for (let a in st.attempts)
		if (in_window(a.time_s, now))
			last = a;
	if (last == null)
		return 0;
	const o = attempt_outcome(last, L);
	if (o == 'accepted' || (o == 'refused' && undo_of != null && last.id == undo_of))
		return 0;
	return max(0, COOLDOWN_S - attempt_age_s(last, L));
}

// MAY THIS RE-REGISTRATION GO AHEAD NOW. o: { what: 'apply' | 'undo', automated, undo_of, ack }. The outcomes now known are stored
// (and saved: every caller holds the shared lock). -> { n, accepted, refused, pending, unknown (the counts before this one),
// limit: null | 'accepted' | 'refused' | 'cooldown' (what needs the acknowledgement; null when o.ack passed it), retry_in_s (the
// cool-down's seconds left, else null), warning }. An undo is never held back by a count, only by the cool-down
function attempt_gate(P, st, o) {
	const L = line_record(P);
	if (attempt_resolve(st, L))
		state_save(P, st);
	const c = attempt_counts(st, L);
	const acc = c.accepted + c.pending + c.unknown, ref = c.refused;
	let limit = null;
	if (o.what != 'undo' && ref + 1 >= REFUSED_ACK)
		limit = 'refused';
	else if (o.what != 'undo' && acc + 1 >= ACCEPTED_ACK)
		limit = 'accepted';
	const cd = o.automated ? cooldown_left(st, L, o.undo_of) : 0;
	if (limit == null && cd > 0)
		limit = 'cooldown';
	let warning = (ref + 1 >= REFUSED_WARN) ?
		sprintf('the OLT refused %d re-registration%s of this module in the last 24 hours; some operators block a line after %d refused attempts',
			ref, (ref == 1) ? '' : 's', REFUSED_ACK) : null;
	if (limit != null && o.ack) {
		warning = (warning ? warning + '; ' : '') + ((limit == 'cooldown') ?
			'acknowledged: the OLT had not finished with the previous re-registration' :
			sprintf('acknowledged past the limit (%d accepted, %d refused in 24 hours)', acc, ref));
		limit = null;
	}
	return { n: c.n, accepted: c.accepted, refused: c.refused, pending: c.pending, unknown: c.unknown, limit: limit,
		retry_in_s: (cd > 0) ? cd : null, warning: warning };
}

// a new attempt record: when (wall s, this boot's monotonic ms, the boot) — what the judgement needs — and, for one the journal
// writes, WHO made it (by: assistant | agent — W1334 part R4b: from the experiment's `via`, agent.uc attempt_by; a record without
// it is named by its id, attempt_list)
function attempt_record(P, id, what, by) {
	const up = D.read_uptime(P);
	const r = { time_s: time(), id: id, what: what, up_ms: (up == null) ? null : int(up * 1000), boot: boot_now(P) };
	if (by == 'assistant' || by == 'agent')
		r.by = by;
	return r;
}

// an apply (or an action) that re-registers: pushed on st.attempts when the OLT sees it (true), else rec.apply_uncounted = true
function attempt_apply(P, st, id, rec, by) {
	if (olt_sees(line_state(P))) {
		push(st.attempts, attempt_record(P, id, 'apply', by));
		return true;
	}
	if (rec)
		rec.apply_uncounted = true;
	return false;
}

// the undo of such a change: counted when the OLT sees it, after the apply it did not see (true = something was counted)
function attempt_undo(P, st, id, rec, by) {
	if (!olt_sees(line_state(P)))
		return false;
	if (rec && rec.apply_uncounted) {
		push(st.attempts, attempt_record(P, id, 'apply', by));
		rec.apply_uncounted = false;
	}
	push(st.attempts, attempt_record(P, id, 'undo', by));
	return true;
}

// a verdict observed directly (the agent's revert timer saw the OLT refuse a trial's new credentials, from the driver): stored on
// the newest attempt of `id` whose outcome is not known yet -> true when one was marked
function attempt_mark(st, id, outcome) {
	for (let i = length(st.attempts) - 1; i >= 0; i--) {
		const a = st.attempts[i];
		if (a.id != id)
			continue;
		if (a.outcome == 'accepted' || a.outcome == 'refused')
			return false;
		a.outcome = outcome;
		a.outcome_s = time();
		return true;
	}
	return false;
}

// the CONSECUTIVE rejections of the change of `id` (its newest apply attempt): the real rejections since its judgement started
// and since its last accepted O5 session — the agent's revert timer asks this at each fall it sees, and reverts a credential trial
// at REJECT_K
function attempt_rejections(P, st, id) {
	const L = line_record(P);
	for (let i = length(st.attempts) - 1; i >= 0; i--) {
		const a = st.attempts[i];
		if (a.id != id || a.what != 'apply')
			continue;
		if (type(a.up_ms) != 'int' || L.timeline == null)
			return 0;
		const j = judged_from(a, L);
		let from = j.from;
		for (let x in accepted_sessions(L, j.tl))
			from = max(from, x.to ?? (L.now_ms ?? x.from));
		return length(rejections(L, from, null, filter(j.tl, (t) => t.mono_ms > from)));
	}
	return 0;
}

// the attempt list as a report carries it (omci_assist --json `attempts`, the logger's assist.json): every attempt of the last
// 24 h, oldest first, with its outcome judged now (read only: nothing stored)
function attempt_list(P) {
	const st = D.read_state(P);
	const L = line_record(P);
	const now = time();
	return map(filter(st.attempts, (a) => in_window(a.time_s, now)), (a) => ({ time_s: a.time_s, age_s: attempt_age_s(a, L),
		by: (a.by == 'assistant' || a.by == 'agent') ? a.by : (substr('' + a.id, 0, 6) == 'agent:') ? 'agent' : 'assistant', id: a.id, what: a.what ?? 'apply',
		outcome: attempt_outcome(a, L) }));
}

// ---------------------------------------------------------------------------------------------- uci
function uci_cursor(P) {
	// a private delta directory: only OUR changes are committed, never a change someone left uncommitted in /tmp/.uci
	const dd = fs.mkdtemp(P.tmp + '/omci_assist_uci.XXXXXX');
	return { c: uci.cursor(P.uci_dir, dd), dd: dd };
}

function uci_done(cu) {
	for (let e in (fs.lsdir(cu.dd) ?? []))
		fs.unlink(cu.dd + '/' + e);
	fs.rmdir(cu.dd);
}

function uci_get(c, cfg, sec, opt) {
	const v = c.get(cfg, sec, opt);
	return (type(v) == 'array') ? join(' ', v) : v;
}

// the typed (text) password in the notation the unit already stores it in (gpon.onu.ploam_password_fmt): hex = the same 10
// bytes as 20 hex digits (the text padded with 0x00) — so an ask never changes the notation option, and undo puts back
// exactly the value it replaced
function ploam_in_notation(P, v) {
	const cu = uci_cursor(P);
	const f = uci_get(cu.c, 'gpon', 'onu', 'ploam_password_fmt');
	uci_done(cu);
	if (f != 'hex')
		return v;
	let h = '';
	for (let i = 0; i < 10; i++)
		h += sprintf('%02x', i < length(v) ? ord(v, i) : 0);
	return h;
}

// set every [cfg, sec, opt, value] (null = delete), commit each package, then the config.change event per package
function uci_write(P, changes) {
	const cu = uci_cursor(P);
	const pkgs = {};
	let ok = true;
	for (let ch in changes) {
		if (ch[3] == null)
			cu.c.delete(ch[0], ch[1], ch[2]);
		else if (!cu.c.set(ch[0], ch[1], ch[2], ch[3]))
			ok = false;
		pkgs[ch[0]] = true;
	}
	for (let p in keys(pkgs))
		if (!cu.c.commit(p))
			ok = false;
	uci_done(cu);
	if (!ok)
		return { ok: false, error: 'a uci set or commit failed' };
	let ev = 0;
	for (let p in sort(keys(pkgs)))
		if (bus_call(P, 'service', 'event', { type: 'config.change', data: { package: p } }).status == 0)
			ev++;
	return { ok: true, announced: ev == length(keys(pkgs)) };
}

// true when every [cfg, sec, opt, value] already holds that value (a value equal to the stored one is no change)
function unchanged(P, pairs) {
	const cu = uci_cursor(P);
	let same = true;
	for (let p in pairs)
		if (uci_get(cu.c, p[0], p[1], p[2]) !== p[3])
			same = false;
	uci_done(cu);
	return same;
}

// the typed values of an ask (opts.values) against an applied ask's record: at least one, each an option the record set,
// valid, and (in the unit's notation) equal to the value the unit holds now
function same_values(P, rec, vals) {
	const mine = {};
	for (let c in (rec.uci ?? []))
		mine[c[2]] = c;
	const pairs = [], typed = [];
	for (let k, v in (vals ?? {})) {
		if (v == null || v === '')
			continue;
		if (!mine[k] || type(v) != 'string')
			return false;
		push(typed, [ k, v ]);
		push(pairs, [ mine[k][0], mine[k][1], k, (k == 'ploam_password') ? ploam_in_notation(P, v) : v ]);
	}
	return length(pairs) > 0 && ask_refusal(P, typed) == null && unchanged(P, pairs);
}

// ---------------------------------------------------------------------------------------------- apply / undo
// the assistant's attempt-limit text (the owner reads it on the Connection page or the command line; the agent API words its own
// for an AI reader, agent.uc's door table): what the gate found, then how to go on
function attempt_refusal_text(g) {
	if (g.limit == 'cooldown')
		return sprintf('the OLT has not finished with the previous re-registration (its outcome is not known yet): wait %d s, or ' +
			'confirm with --i-understand', g.retry_in_s);
	if (g.limit == 'refused')
		return sprintf('the OLT refused %d re-registrations of this module in the last 24 hours; some operators block a line after ' +
			'%d refused attempts. Confirm with --i-understand', g.refused, REFUSED_ACK);
	return sprintf('the module re-registered %d times in the last 24 hours without the OLT rejecting it; %d are free, more look ' +
		'like a module that keeps re-registering. Confirm with --i-understand', g.accepted + g.pending + g.unknown, ACCEPTED_ACK - 1);
}

// a refusal: `error` is the English reason, never empty (CODES.md §6 — the page shows it; assist_test.py group `refusals`)
function refuse(id, code, error, extra) {
	const r = { ok: false, id: id, code: code, error: error };
	for (let k in (extra ?? {})) r[k] = extra[k];
	return r;
}

function find(doc, id) {
	for (let f in doc.findings)
		if (f.id == id)
			return f;
	return null;
}

function apply_uci(P, st, id, f, fix, pairs, opts) {
	const cu = uci_cursor(P);
	const changes = [];
	for (let p in pairs)
		push(changes, [ p[0], p[1], p[2], uci_get(cu.c, p[0], p[1], p[2]), p[3] ]);
	uci_done(cu);
	const rec = { code: f.code, kind: fix.kind, tier: fix.tier, time_s: time(), mode: 'apply', uci: changes,
		effect: fix.effect ?? 'live', up_s: up_now(P) };
	if (fix.counts_attempts === false)
		rec.counts_attempts = false;
	if (opts.apply_uncounted)
		rec.apply_uncounted = true;                 // (the attempt rule: the OLT did not see this apply; its undo counts it)
	// the record (with the previous values) is on disk BEFORE the first write: a crash leaves an undoable state
	st.fixes[id] = rec;
	if (!state_save(P, st))
		return refuse(id, 'write-failed', 'cannot write ' + P.state);
	const w = uci_write(P, map(changes, (c) => [ c[0], c[1], c[2], c[4] ]));
	if (!w.ok) {
		// back to what was there before this apply
		uci_write(P, map(changes, (c) => [ c[0], c[1], c[2], c[3] ]));
		delete st.fixes[id];
		state_save(P, st);
		return refuse(id, 'write-failed', 'cannot write /etc/config/' + changes[0][0]);
	}
	logline(P, sprintf('fix %s applied: %s', id, join(', ', map(changes, (c) => sprintf('%s.%s.%s', c[0], c[1], c[2])))));
	return { ok: true, id: id, code: 'applied', mode: 'apply', announced: w.announced, effect: rec.effect,
		changes: map(changes, (c) => ({ option: sprintf('%s.%s.%s', c[0], c[1], c[2]), from: shown(c[2], c[3]), to: shown(c[2], c[4]) })) };
}

// ---------------------------------------------------------------------------------------------- the identity fixes: the journal
// W1334 §5.6 (part R2a, the coordinator's ruling): a program writes an IDENTITY value — an option the option table flags `olt`
// (gpon_keys.h GK_OLT, "part of what the OLT sees": `config_onu keys`' flag column) — ONE way: the journal's trial, exactly as
// `omng profile import` does for gpon.onu.persona (profile.c trial): `ucode agent.uc try uci:KEY=VALUE --keep-if-held --note … --json`
// as a child, THE entry (the journal's own lock, uci transaction, attempt rule — this file's, through its rails — and its revert
// timer: kept if the line stays up, else undone). Such a fix keeps NO record here: its undo is the journal's revert, and the
// finding reads it as applied from the journal's open trial (diagnose.uc trial_of). The value lands in the unit's own option,
// as the owner's "Set on this unit" would.
// the options the table flags `olt` -> { 'cfg.sec.opt': true } | null (the table could not be read)
function identity_options(P) {
	const r = sh(D.shellquote(P.config_onu) + ' keys', 30);
	const lines = split(r.out ?? '', '\n');
	if (r.rc != 0 || !match(lines[0] ?? '', /^omng-keys [0-9]+$/))
		return null;
	const out = {};
	for (let i = 1; i < length(lines); i++) {
		const c = split(lines[i], '\t');
		if (length(c) > 5 && index(split(c[5], ','), 'olt') >= 0)
			out[c[0]] = true;
	}
	return out;
}

// the refusal's words when the journal is not installed (no-trials): an owner reads them on the Connection page and in
// omci_assist's answer — no package or mechanism name
const NO_TRIALS = 'this firmware has no trial mechanism';

// the journal's write verb as a child (the C applet's knobs: OMNG_AGENT_LIB its directory, OMNG_AGENT_UCODE its interpreter) ->
// its one-line answer | null (it is not installed: the package omci-utils-ng-assist ships it with this file)
function journal(P, args) {
	const prog = (getenv('OMNG_AGENT_LIB') ?? '/usr/share/omci-ng/agent') + '/agent.uc';
	if (!fs.stat(prog))
		return null;
	const env = 'OMCI_ASSIST_LIB=' + D.shellquote(DIR) + (P.root ? ' OMNG_AGENT_ROOT=' + D.shellquote(P.root) : '');
	const r = sh(sprintf('env %s %s %s %s --json', env, D.shellquote(getenv('OMNG_AGENT_UCODE') ?? '/usr/bin/ucode'),
		D.shellquote(prog), join(' ', map(args, (a) => D.shellquote(a)))), 120);
	let d = null;
	try { d = json(trim(r.out)); } catch (e) { d = null; }
	return (type(d) == 'object') ? d : { ok: false, code: 'trial-failed', error: sprintf('the trial gave no answer (exit %d)', r.rc) };
}

// the journal's refusal as this file's result (the page reads `code`; every one carries the journal's own reason)
const JOURNAL_CODES = { 'experiment-open': true, 'attempt-limit': true, 'busy': true };
function journal_refusal(id, j) {
	const extra = {};
	for (let k in [ 'attempts_24h', 'limit', 'retry_in_s' ])
		if (j[k] != null) extra[k] = j[k];
	return refuse(id, JOURNAL_CODES[j.code] ? j.code : 'trial-failed',
		(type(j.error) == 'string' && j.error != '') ? j.error : 'the trial did not start', extra);
}

// an identity fix's ONE write, on trial
function apply_trial(P, id, f, fix, pairs, warning) {
	const words = map(pairs, (p) => sprintf('uci:%s.%s.%s=%s', p[0], p[1], p[2], p[3]));
	// (--i-understand: the attempt rule passed in apply_locked a moment ago — with the owner's confirmation where it asked for one)
	const j = journal(P, [ 'try', ...words, '--keep-if-held', '--note', D.trial_note(id, f.code), '--i-understand' ]);
	if (!j)
		return refuse(id, 'no-trials', NO_TRIALS + ': nothing was changed');
	if (j.ok !== true)
		return journal_refusal(id, j);
	const changes = map(j.changes ?? [], (c) => ({ option: substr('' + c.target, 4), from: c.from, to: c.to }));
	if (j.code == 'unchanged')
		return { ok: true, id: id, code: 'unchanged', mode: 'trial', effect: null, changes: [], tier: fix.tier,
			attempts_24h: j.attempts_24h ?? 0 };
	logline(P, sprintf('fix %s on trial as %s: %s', id, j.id, join(', ', map(changes, (c) => c.option))));
	const res = { ok: true, id: id, code: 'applied', mode: 'trial', experiment: j.id, revert_in_s: j.trial?.revert_in_s ?? null,
		effect: fix.effect ?? 'live', changes: changes, tier: fix.tier, attempts_24h: j.attempts_24h ?? 0 };
	if (warning ?? j.warning)
		res.warning = warning ?? j.warning;
	return res;
}

// the undo of an identity fix on trial: the journal's revert of it — the owner's own action, counted and never held back, as this
// file's undo always was (--i-understand: the journal's cool-down holds an automated revert, never the owner's)
function undo_trial(P, id, t, opts) {
	const j = journal(P, [ 'revert', t.experiment, ...(opts.force ? [ '--force' ] : []), '--i-understand' ]);
	if (!j)
		return refuse(id, 'no-trials', NO_TRIALS);
	if (j.ok !== true)
		return journal_refusal(id, j);
	logline(P, sprintf('fix %s undone: the trial %s reverted', id, t.experiment));
	return { ok: true, id: id, code: 'undone', experiment: t.experiment,
		changes: map(j.restored ?? [], (c) => ({ option: substr('' + c.target, 4), from: c.from, to: c.to })),
		kept: map(j.kept ?? [], (c) => ({ option: substr('' + c.target, 4), why: c.why })) };
}

function apply_locked(P, id, opts) {
	bus_use(opts);
	const st = D.read_state(P);
	const rec = st.fixes[id];
	// W_sn_same: an applied ask fix given again exactly the values the unit holds is no change (a success); other values
	// still need an undo first
	if (rec && rec.kind == 'ask' && same_values(P, rec, opts.values))
		return { ok: true, id: id, code: 'unchanged', mode: 'apply', effect: null, changes: [], tier: rec.tier,
			attempts_24h: attempts_24h(st) };
	if (rec)
		return refuse(id, 'already-applied', 'this fix is already applied; undo it first');
	const tr = D.trial_of(P);
	if (tr && tr.id == id)
		return refuse(id, 'already-applied', sprintf('this fix is on trial (%s); undo it first', tr.experiment));
	const doc = opts.doc ?? D.run({ root: P.root, service_map: opts.service_map, trace: opts.trace, no_trace: opts.no_trace });
	const f = find(doc, id);
	if (!f)
		return refuse(id, 'unknown-id', 'no current finding has this id');
	const fix = f.fix;
	if (fix.kind == 'none')
		return refuse(id, 'no-fix', 'this finding has no fix to apply');
	let pairs = null, warning = null;
	if (fix.kind == 'ask') {
		pairs = [];
		const typed = [];
		const vals = opts.values ?? {};
		const optional = {};
		for (let k in (fix.optional ?? [])) optional[k] = true;
		// (only the asked options are written: a value the caller gives for any other is not read — the identity fix asks for
		// the model alone, `persona`, W1334 §5.6)
		for (let k in fix.ask) {
			const v = vals[k];
			if ((v == null || v === '') && optional[k])
				continue;                           // an optional field left empty: not changed
			if (type(v) != 'string' || v == '')
				return refuse(id, 'needs-values', sprintf('this fix needs a value for %s', k), { ask: fix.ask });
			push(typed, [ k, v ]);
			push(pairs, [ 'gpon', 'onu', k, (k == 'ploam_password') ? ploam_in_notation(P, v) : v ]);
		}
		// every typed value through THE option validator, in one batch (the first refused one, in the ask's order, is named)
		const bad = length(typed) ? ask_refusal(P, typed) : null;
		if (bad)
			return bad.option ? refuse(id, 'bad-value', bad.error, { option: bad.option }) : refuse(id, 'internal', bad.error);
		// W_sn_same (2026-10-15): every value the person typed is the one the unit already holds (a serial number entered
		// again): nothing is written, no attempt is counted (the provider sees nothing), nothing is recorded to undo
		if (length(pairs) && unchanged(P, pairs))
			return { ok: true, id: id, code: 'unchanged', mode: 'apply', effect: null, changes: [], tier: fix.tier,
				attempts_24h: attempts_24h(st) };
	}
	else if (fix.kind == 'uci') {
		pairs = fix.uci;
		if (!length(pairs))
			return refuse(id, 'no-fix', 'nothing to change');
	}
	else
		return refuse(id, 'bad-fix', 'unknown fix kind ' + fix.kind);
	// whether the fix writes an identity value (the journal's trial, below) — read before anything is judged or written
	const idn = identity_options(P);
	if (idn == null)
		return refuse(id, 'keys-unreadable', 'the option table could not be read, so this change cannot be judged: nothing was changed');
	const ident = length(filter(pairs, (p) => idn[p[0] + '.' + p[1] + '.' + p[2]])) > 0;
	// tier 2: identity / re-ranging. Every apply is an attempt the provider sees — unless the fix says nothing reaches the
	// provider (counts_attempts false: reg.power_stepping)
	const rereg = fix.tier == 2 && fix.counts_attempts !== false;
	// (the attempt rule above: counted only where the OLT sees it — then the gate applies; an assistant fix is AUTOMATED: the
	// cool-down holds it too)
	const counted = rereg && olt_sees(line_state(P));
	if (counted) {
		const g = attempt_gate(P, st, { what: 'apply', automated: true, undo_of: null, ack: !!opts.i_understand });
		if (g.limit)
			return refuse(id, 'attempt-limit', attempt_refusal_text(g), { attempts_24h: g.n, limit: g.limit, retry_in_s: g.retry_in_s });
		warning = g.warning;
	}
	// an identity value: the journal's trial, after the lock is given back (the journal takes the same lock). The attempt rule
	// was judged here, in the assistant's words (the journal's refusal is worded for an AI agent); the journal records the
	// attempt itself
	if (ident)
		return { trial: { f: f, fix: fix, pairs: pairs, warning: warning } };
	const mark = {};
	const pushed = rereg && attempt_apply(P, st, id, mark);
	const res = apply_uci(P, st, id, f, fix, pairs, { ...opts, apply_uncounted: !!mark.apply_uncounted });
	if (!res.ok && pushed) {
		// nothing reached the provider: the attempt is taken back
		const s2 = D.read_state(P);
		s2.attempts = filter(s2.attempts, (a) => !(a.id == id && a.what == 'apply' && a.time_s == st.attempts[length(st.attempts) - 1].time_s));
		state_save(P, s2);
	}
	res.tier = fix.tier;
	res.attempts_24h = attempts_24h(D.read_state(P));
	if (warning && res.ok)
		res.warning = warning;
	return res;
}

function undo_locked(P, id, opts) {
	bus_use(opts);
	const st = D.read_state(P);
	const rec = st.fixes[id];
	if (!rec) {
		const tr = D.trial_of(P);
		return (tr && tr.id == id) ? { trial: tr } : refuse(id, 'not-applied', 'this fix is not applied');
	}
	let warning = null;
	if (rec.tier == 2 && rec.counts_attempts !== false && olt_sees(line_state(P))) {
		// the owner's own undo: counted, never held back (no cool-down: automated: false); its warning is the gate's
		warning = attempt_gate(P, st, { what: 'undo', automated: false, undo_of: id, ack: false }).warning;
		attempt_undo(P, st, id, rec);
	}
	const cu = uci_cursor(P);
	const changed = [];
	for (let c in rec.uci)
		if (uci_get(cu.c, c[0], c[1], c[2]) != c[4])
			push(changed, sprintf('%s.%s.%s', c[0], c[1], c[2]));
	uci_done(cu);
	if (length(changed) && !opts.force)
		return refuse(id, 'changed-since', sprintf('changed since the fix was applied: %s (use --force to restore anyway)', join(', ', changed)),
			{ options: changed });
	const w = uci_write(P, map(rec.uci, (c) => [ c[0], c[1], c[2], c[3] ]));
	if (!w.ok)
		return refuse(id, 'write-failed', 'cannot write /etc/config/' + rec.uci[0][0]);
	delete st.fixes[id];
	state_save(P, st);
	logline(P, sprintf('fix %s undone: %s', id, join(', ', map(rec.uci, (c) => sprintf('%s.%s.%s', c[0], c[1], c[2])))));
	return { ok: true, id: id, code: 'undone', announced: w.announced, effect: rec.effect, warning: warning,
		changes: map(rec.uci, (c) => ({ option: sprintf('%s.%s.%s', c[0], c[1], c[2]), from: shown(c[2], c[4]), to: shown(c[2], c[3]) })) };
}

function apply(id, opts) {
	opts = opts ?? {};
	bus_use(opts);
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	if (type(id) != 'string' || !match(id, /^[a-z0-9_.-]{1,44}$/))
		return refuse(id, 'bad-id', 'not a finding id');
	if (!lock(P))
		return refuse(id, 'busy', 'another assistant action is running');
	let res = null;
	try {
		res = apply_locked(P, id, opts);
	} catch (e) {
		res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
	}
	unlock(P);
	if (res && res.trial)
		try {
			res = apply_trial(P, id, res.trial.f, res.trial.fix, res.trial.pairs, res.trial.warning);
		} catch (e) {
			res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
		}
	return res;
}

function undo(id, opts) {
	opts = opts ?? {};
	bus_use(opts);
	const P = D.paths(opts.root ?? getenv('OMCI_ASSIST_ROOT') ?? '');
	if (type(id) != 'string' || !match(id, /^[a-z0-9_.-]{1,44}$/))
		return refuse(id, 'bad-id', 'not a finding id');
	if (!lock(P))
		return refuse(id, 'busy', 'another assistant action is running');
	let res = null;
	try {
		res = undo_locked(P, id, opts);
	} catch (e) {
		res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
	}
	unlock(P);
	if (res && res.trial)
		try {
			res = undo_trial(P, id, res.trial, opts);
		} catch (e) {
			res = refuse(id, 'internal', 'the assistant failed: ' + e.message);
		}
	return res;
}

function explain(id, doc) {
	const f = find(doc, id);
	if (!f)
		return null;
	const fix = f.fix;
	const out = { finding: f, changes: [] };
	const uci_text = (p) => (p[3] == null) ? sprintf('delete %s.%s.%s', p[0], p[1], p[2])
		: sprintf('set %s.%s.%s = %s', p[0], p[1], p[2], shown(p[2], p[3]));
	if (fix.kind == 'uci')
		for (let p in fix.uci)
			push(out.changes, uci_text(p));
	else if (fix.kind == 'ask') {
		for (let k in fix.ask)
			push(out.changes, sprintf('set gpon.onu.%s = <value>%s', k, index(fix.optional ?? [], k) >= 0 ? ' (optional)' : ''));
	}
	return out;
}

// the API (omci_assist, luci.gpon's assist_apply / assist_undo, the tests)
return { apply: apply, undo: undo, explain: explain, key_check: key_check, D: D, lock: lock, unlock: unlock, state_save: state_save,
	write_atomic: write_atomic, mkdir_p: mkdir_p, logline: logline, bus_use: bus_use, bus_call: bus_call, uci_write: uci_write,
	shown: shown, CREDENTIAL: CREDENTIAL,
	// the agent API (src/agent/agent.uc) acts through the same rails
	uci_cursor: uci_cursor, uci_done: uci_done, attempts_24h: attempts_24h,
	// the attempt rule (one copy, above): its numbers, the gate, the records, the list a report carries
	ACCEPTED_ACK: ACCEPTED_ACK, REFUSED_WARN: REFUSED_WARN, REFUSED_ACK: REFUSED_ACK, COOLDOWN_S: COOLDOWN_S, HELD_S: HELD_S, REJECT_K: REJECT_K,
	line_state: line_state, olt_sees: olt_sees, attempt_gate: attempt_gate, attempt_apply: attempt_apply,
	attempt_undo: attempt_undo, attempt_mark: attempt_mark, attempt_rejections: attempt_rejections, attempt_list: attempt_list };
