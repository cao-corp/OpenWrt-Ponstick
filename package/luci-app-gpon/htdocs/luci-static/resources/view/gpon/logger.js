'use strict';
'require view';
'require dom';
'require poll';
'require ui';
'require fs';
'require form';
'require tools.gpon as gpon';
'require uci';

'require rpc';

/*
 * PON Logger — the page for pon_watch, the fibre-day PON diagnostics logger (package gpon-pon-watch; W427, 2026-09-24).
 *
 * Every value comes from ONE backend call, luci.gpon logger_status, which returns the daemon's own state file
 * (/var/run/pon_watch.json, rewritten atomically every tick) plus what the daemon cannot know about itself: is it alive,
 * does it start at boot, the archive on disk, free RAM. The READINESS verdict is the daemon's (pon_watch.c readiness(),
 * from port_scoping/FIBRE_DAY_RUNBOOK.md: 5 min of fibre-dark baseline; ready 20 min after first light once O5 is seen,
 * or 5 min after first light if it never is). This page only turns it into words and a countdown.
 * All times are UPTIMES: on a fibre day the unit's wall clock is often still 1970.
 *
 * LAYOUT (2026-10-28, the logger + AI agent redesign, user: "too much text and people will not read"): a hero with the readiness
 * verdict and the downloads, the capture's four moments as a stepper (dark baseline, first light, O5, ready), then two cards — the
 * Logger (run / stop, start at boot, the personal-data consent) and AI agent access (TASKS #669: the switch, the prompt to paste into
 * a CLI agent, an open trial with Keep / Undo now, the last actions) — and two disclosures (every reading; how it works). The
 * explanations live in tooltips.
 *
 * Controls: start / stop now · start at boot (the rc.d link; the backend also clears the pon_watch.main.enabled=0 master
 * switch when you start or enable, because that switch refuses even a manual start) · download the report — by default
 * re-packed first (SIGUSR1, then wait for the daemon's pack counter to move) so what you download is current. The
 * download is cgi-io's, and the ACL grants exactly one file: /tmp/pon_report.tgz.
 * Personal data (D12, TASKS #453): the "Include personal data" checkbox is the user's explicit consent — off by default.
 * D39 (user, 2026-10-18; W816): it is a SETTING (pon_watch.main.collect_personal), so it is a LuCI form field saved by LuCI's
 * own footer — Save stages it, Save & Apply commits it with the rollback timer, and the logger's procd trigger
 * (pon_watch.init reload_service) restarts a RUNNING logger with it; a stopped one stays stopped and, when consent is
 * withdrawn, has its report re-packed without the runs recorded with it.
 * Off, the logger masks MACs, IPs and host names before anything is written (pon_watch.c pd_mask()); on or off it strips the
 * credentials — the serial past its vendor code, the PLOAM password, the LOID and its password (cred_mask(), DECISIONS D38).
 * Start / Stop, start at boot (the rc.d link, which LuCI's own System → Startup also switches at once) and the downloads stay
 * buttons: actions, not settings.
 * THE OMCI LOG card (TASKS #710, #790 — W1339): the OMCI recording's three downloads and, in Expert mode only, omcid's own log
 * settings — gpon.onu.omci_record (the recording on / off; absent = on), omci_log_level (0-4, default 3) and omci_log_to_console,
 * shown while the STORED serial console (gpon.onu.asc, applied by U-Boot at the next boot) is on. One home: they left ONU
 * Configuration → Advanced. A LuCI form saved by the footer like the page's other settings (D39); a gpon commit runs config_onu's
 * procd trigger, whose one omcid reload applies all three at once (config_onu declares them live). Help texts: the option table
 * (gpon.keyText). A stored console choice with the console off is kept, not cleared: omcid writes its default file when the
 * console cannot be opened (OMCID-FIX(log target fallback)). Simple mode: the downloads alone, no form.
 */

/* the agent card's backend (TASKS #669): omci.agent `page` (gpon.callAgentPage) answers even while the API is off; confirm / revert
 * are actions — the open trial is gpon.trialBar's (W1234: one drawing of the journal's open experiment) */
/* TASKS #710: the OMCI recording's downloads (moved from the Connection page: everything that leaves the module is downloaded here) */
const callTrace = rpc.declare({ object: 'luci.gpon', method: 'trace_get', params: [ 'format', 'last', 'mask' ] });
const callPcap = rpc.declare({ object: 'luci.gpon', method: 'trace_pcap' });
/* TASKS #764 (W1274): report a problem / suggest a feature to the project on GitHub (rpcd luci.gpon GH block) */
const callGhStatus = rpc.declare({ object: 'luci.gpon', method: 'gh_status' });
const callGhPrefill = rpc.declare({ object: 'luci.gpon', method: 'gh_prefill' });
const callGhReachable = rpc.declare({ object: 'luci.gpon', method: 'gh_reachable', params: [ 'timeout_s' ] });
const callGhPreview = rpc.declare({ object: 'luci.gpon', method: 'gh_preview', params: [ 'kind', 'comment', 'details', 'report' ] });
const callGhLoginStart = rpc.declare({ object: 'luci.gpon', method: 'gh_login_start' });
const callGhLoginPoll = rpc.declare({ object: 'luci.gpon', method: 'gh_login_poll' });
const callGhLogout = rpc.declare({ object: 'luci.gpon', method: 'gh_logout' });
const callGhSend = rpc.declare({ object: 'luci.gpon', method: 'gh_send', params: [ 'action', 'kind', 'comment', 'details', 'report', 'consent' ] });

/* a rendered LuCI form's checkboxes drawn as the page's switches (gpon.switchCtl's look); the input stays LuCI's, so the footer
 * saves it as before (D39) */
function asSwitches(node) {
	node.querySelectorAll('.cbi-value-field').forEach(function(f) {
		if (f.querySelector('input[type="checkbox"]'))
			f.classList.add('gpa-switch');
	});
	return node;
}

function selectText(node) {
	const rg = document.createRange();
	rg.selectNodeContents(node);
	const sel = window.getSelection();
	sel.removeAllRanges();
	sel.addRange(rg);
}

/* a Copy button for `text`: the clipboard where the browser allows it (a secure context), else `node`'s text selected */
/* the preview's report line: gh_issue's dry run judged the report by its own bytes (r684 part RV1) — what its index says, or why it
   is left out; nothing when the owner did not ask for it */
function ghReportLine(a, r) {
	if (!a || !a.report)
		return '';
	if (r.report)
		return E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The logger report goes in the secret gist. Its index says: %s.').format(r.report.personal_data || '?') ]);
	return gpon.notice('warn', E('p', {}, [ _('The logger report is left out: %s.').format(r.report_note || _('no reason was given')) ]));
}

function copyButton(text, node, label) {
	return E('button', { 'class': 'btn gpa-btn cbi-button-action', 'click': function() {
		const done = function() { gpon.notify(true, _('Copied')); };
		if (navigator.clipboard && window.isSecureContext)
			return navigator.clipboard.writeText(text).then(done, function() { selectText(node); });
		selectText(node);
		try { if (document.execCommand('copy')) done(); } catch (e) {}
	} }, [ gpon.icon('copy', 18), label || _('Copy') ]);
}

/* the page's own layout: the two cards side by side on a wide screen, stacked on a phone; theme colours from the gpa- tokens */
let loggerStyled = false;
function injectLoggerStyle() {
	if (loggerStyled)
		return;
	loggerStyled = true;
	document.head.appendChild(E('style', {}, [ [
		'.gpl .gpl-steps { margin:1em 0 }',
		/* the cards share each row; the Monitoring card with its key and examples takes a row of its own, last (TASKS #765: in the
		 * four-card row its Home Assistant example scrolled sideways in about 300 px), and the other cards fill the row above */
		'.gpl .gpl-cards { display:flex; flex-wrap:wrap; gap:1em; margin:1em 0 }',
		'.gpl .gpl-cards > .gpl-card { flex:1 1 19em; min-width:0 }',
		'.gpl .gpl-cards > .gpl-card:has(.gpl-mon) { flex-basis:100%; order:1 }',
		'.gpl .gpl-card .cbi-section, .gpl .gpl-card .cbi-map { margin:0; padding:0; border:0; box-shadow:none; background:none }',
		'.gpl .gpl-dl { display:flex; flex-wrap:wrap; gap:.5em; margin-top:.6em }',
		/* a LuCI form field (the consent, the agent switch) laid out like the page's own switches: the control, then its label */
		'.gpl .gpl-card .cbi-value { display:flex; align-items:center; justify-content:flex-start; gap:.6em; padding:.45em 0; margin:0; border:0 }',
		'.gpl .gpl-card .cbi-value > * { flex:0 0 auto }',
		'.gpl .gpl-card .gpa-switch label { display:none !important }',
		/* footstrap (and themes like it) hide the checkbox and draw a box on its label: the switch IS the input here */
		'.gpl .gpl-card .gpa-switch input[type="checkbox"] { position:relative !important; opacity:1 !important; visibility:visible !important; display:inline-block !important; width:44px !important; height:24px !important; flex:0 0 auto }',
		'.gpl .gpl-card .cbi-value-title { width:auto !important; float:none !important; padding:0 !important; margin:0; text-align:left !important; font-weight:600; order:2 }',
		'.gpl .gpl-card .cbi-value-field { width:auto !important; float:none !important; padding:0 !important; margin:0 !important; order:1 }',
		'.gpl .gpl-card .cbi-value-description { display:none }',
		'.gpl .gpl-row { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:.55em 0 }',
		'.gpl .gpl-row-top { justify-content:space-between }',
		'.gpl .gpl-muted { opacity:.75; margin:.4em 0 }',
		'.gpl .gpl-prompt { white-space:pre-wrap; word-break:break-word; font-size:.86em; line-height:1.45; padding:.7em .85em; margin:.4em 0 .8em; border-radius:8px; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); background:var(--background-color-low, rgba(127,127,127,.08)); max-height:24em; overflow:auto }',
		'.gpl .gpl-list { margin:.3em 0 .3em 1.2em; padding:0 } .gpl .gpl-list li { margin:.2em 0 }',
		'.gpl .gpl-privacy { display:flex; align-items:center; gap:.35em; flex-wrap:wrap; margin:.3em 0 .9em }',
		'.gpl .gpa-details { margin:.8em 0 }',
		/* the monitoring card: label over value (a narrow card), the key broken anywhere rather than past the card's edge */
		'.gpl .gpl-kv { margin:.45em 0 } .gpl .gpl-kv-l { font-size:.85em; opacity:.75 }',
		'.gpl .gpl-kv-v { display:flex; flex-wrap:wrap; align-items:center; gap:.5em } .gpl .gpl-kv-v code { word-break:break-all }',
		'.gpl .gpl-prompt.gpl-nowrap { white-space:pre; word-break:normal; overflow-x:auto }'
	].join('\n') ]));
}

function fmtDur(s) {
	if (s == null || isNaN(s) || s < 0)
		return _('unknown');
	s = Math.round(s);
	if (s < 60)
		return _('%d s').format(s);
	if (s < 3600)
		return _('%d min %02d s').format(Math.floor(s / 60), s % 60);
	return _('%d h %02d min').format(Math.floor(s / 3600), Math.floor(s / 60) % 60);
}

function fmtKB(kb) {
	if (kb == null || isNaN(kb))
		return _('unknown');
	return (kb >= 1024) ? '%.1f MB'.format(kb / 1024) : '%d KB'.format(kb);
}

function badge(cls, text) {
	return E('span', { 'class': 'gpon-badge ' + cls }, [ text ]);
}

/* the readiness verdict -> [badge class, badge text, sentence] */
function verdictText(st, now) {
	const left = (st.ready_at_up >= 0) ? st.ready_at_up - now : null;
	switch (st.state) {
	case 'starting':
		return [ '', _('Starting'), _('The first snapshot is being taken.') ];
	case 'baseline':
		if (st.dark_since_up < 0)
			return [ 'warn', _('Waiting for a PON reading'),
				_('The ONU is neither dark (O1) nor lit yet, or the driver did not answer. The baseline clock starts at the first O1 reading.') ];
		return [ 'warn', _('Recording the dark baseline'),
			_('%s of the 5-minute fibre-dark baseline recorded. Keep the fibre unplugged until it is complete.').format(fmtDur(now - st.dark_since_up)) ];
	case 'wait_fibre':
		if (st.baseline_kept === 0)
			return [ 'err', _('Baseline lost, waiting for fibre'),
				_('The dark baseline was recorded, then deleted. Stop and start the logger with the fibre unplugged to record it again.') ];
		return [ 'warn', _('Baseline complete, waiting for fibre'),
			_('The dark baseline is recorded. Plug in the fibre now: the capture is ready 20 minutes after the ONU first receives light (5 minutes if it never reaches O5).') ];
	case 'ranging':
		return [ 'warn', _('Fibre lit, not yet in O5'),
			_('Light seen %s ago. If the ONU does not reach O5, the capture is complete in %s; if it does, 20 minutes after first light.').format(fmtDur(now - st.light_up), fmtDur(left)) ];
	case 'no_o5':
		return [ 'ok', _('Ready (O5 not reached)'),
			_('The ONU saw light but did not reach O5 within 5 minutes. Waiting longer adds nothing: download the report.') ];
	case 'o5_settling':
		return [ 'warn', _('In service, collecting'),
			_('O5 reached. The capture is ready in %s (20 minutes after first light).').format(fmtDur(left)) ];
	case 'ready':
		return [ 'ok', _('Ready'),
			_('O5 reached and 20 minutes have passed since first light. Download the report.') ];
	}
	return [ '', _('N/A'), '' ];
}

return view.extend({
	load: function() {
		return Promise.all([
			L.resolveDefault(gpon.callLoggerStatus(), {}),
			L.resolveDefault(gpon.callAgentPage(window.location.hostname, 5), null),
			gpon.loadMode(),          /* the OMCI log card's settings: Expert mode only (gpon.ui.expert; gpon loaded) */
			gpon.loadKeyForms()       /* their help texts (gpon.keyText) */
		]);
	},

	/* ---------------------------------------------------------------- status rows */
	statusRows: function(r) {
		const st = r.status || null, now = +r.now_up || 0, rows = [];

		rows.push([ _('Logger'),
			E('span', {}, [
				(r.running && this.stopping) ? badge('warn', _('Stopping: packing the report…'))
					: r.running ? badge('ok', _('Running')) : badge('err', _('Stopped')), ' ',
				r.boot_enabled ? _('starts at boot') : _('does not start at boot'),
				(!r.uci_enabled) ? E('em', {}, [ ' — ', _('switched off in its settings') ]) : ''
			]),
			_('Running = the logger process is alive now. "Starts at boot" = it is enabled in the init system (System → Startup shows the same switch).') ]);

		if (!r.installed) {
			rows.push([ _('Capture'), badge('err', _('Not installed')), null ]);
			return rows;
		}
		if (!st) {
			rows.push([ _('Capture'), _('No state yet: the logger has not run since boot.'), null ]);
			return rows;
		}

		const v = verdictText(st, now);
		rows.push([ _('Capture'),
			E('span', {}, [ badge(v[0], v[1]), ' ', v[2], st.stale ? E('em', {}, [ ' ', _('(last state before the logger stopped)') ]) : '' ]),
			_('Whether the log holds enough to diagnose a fibre attempt. Ready = 5 minutes of fibre-dark baseline, then 20 minutes after the ONU first receives light if it reaches O5 (5 minutes if it does not).') ]);

		const left = (st.ready_at_up >= 0) ? Math.max(0, st.ready_at_up - now) : null;
		rows.push([ _('Time until ready'),
			st.ready ? _('none, it is ready') :
			st.stale ? _('the logger is stopped: start it to continue the capture') :
			(left != null) ? fmtDur(left) :
			(st.baseline_at_up >= 0 && now < st.baseline_at_up) ? _('baseline complete in %s, then it waits for the fibre').format(fmtDur(st.baseline_at_up - now)) :
			_('starts when the fibre is plugged in'),
			_('Counts down from the event that decides it (first light). Before the fibre is plugged in there is no countdown: the dark baseline is complete after 5 minutes and then the log waits for light.') ]);

		const dk = [];
		/* W854: "recorded" and "still in the log" are two facts — baseline_kept 0 = recorded, then deleted (baseline_lost says why) */
		const lost = st.dark_ok && st.baseline_kept === 0;
		const okBadge = function() { return lost ? badge('err', _('lost')) : badge('ok', _('complete')); };
		if (st.light_up >= 0)
			dk.push(st.dark_ok ? okBadge() : badge('warn', _('missing')), ' ',
				_('%s of dark recorded before first light (5 min needed).').format(fmtDur(st.dark_before_s)));
		else if (st.dark_since_up >= 0)
			dk.push(st.dark_ok ? okBadge() : badge('warn', _('recording')), ' ',
				_('%s of dark so far.').format(fmtDur(now - st.dark_since_up)));
		else
			dk.push(_('not started'));
		if (lost)
			dk.push(E('br'), E('em', {}, [ st.baseline_lost === 'memory' ? _('It was recorded, then deleted because the module ran out of memory. Download the report now if you need it, then stop and start the logger with the fibre unplugged to record it again.')
				: st.baseline_lost === 'cap' ? _('It was recorded, then deleted to keep the log within its size limit.')
				: _('It was recorded, then deleted from the log by hand.') ]));
		if (st.light_up >= 0 && !st.dark_ok)
			dk.push(E('br'), E('em', {}, [ _('The fibre was already lit when logging started, or was plugged in too soon. For a baseline: unplug the fibre, stop and start the logger, wait 5 minutes, plug it in.') ]));
		rows.push([ _('Dark baseline'), E('span', {}, dk),
			_('Readings with the fibre unplugged (ONU in O1). Without them, every reading taken on fibre has two possible causes and cannot be attributed.') ]);

		rows.push([ _('PON state now'),
			E('span', {}, [ (st.ploam >= 0) ? gpon.ponBadge(st.ploam) : badge('', _('N/A')), ' ', st.lit ? _('light') : ((st.ploam == 1) ? _('dark') : '') ]),
			_('The ONU activation state in the latest snapshot. Light is judged from the PLOAM state and downstream sync, not from the LOS flag.') ]);

		if (st.light_up >= 0) {
			const tl = [ _('first light %s ago').format(fmtDur(now - st.light_up)) ];
			if (st.o5_first_up >= 0)
				tl.push(_('O5 reached %s after light').format(fmtDur(st.o5_first_up - st.light_up)),
					_('%s in O5').format(fmtDur(st.o5_total_s)),
					_('O5 lost: %d').format(st.o5_losses || 0));
			else
				tl.push(_('O5 not reached; highest state O%d').format(st.max_ploam >= 0 ? st.max_ploam : 1));
			if (st.attempts > 1)
				tl.push(_('attempt %d (the fibre was unplugged for 5 minutes or more before this one)').format(st.attempts));
			rows.push([ _('Fibre attempt'), tl.join(' · '),
				_('Counted from the first light after the logger started (or after 5 minutes of darkness). A short drop out of O5 stays in the same attempt and is counted as "O5 lost".') ]);
		}

		/* the full set (the slow tier): every Nth snapshot when slow_every > 0; with it off (slow_every 0), once per dark stretch, 5 minutes
		 * into it (the dark baseline; never while the fibre is lit) */
		const slow = +st.slow_every || 0;
		const ranFor = fmtDur((st.stale ? st.now_up : now) - st.started_up), snaps = (st.tick || 0) + 1;
		rows.push([ st.stale ? _('Ran for') : _('Running for'),
			slow ? _('%s, %d snapshots, one every %d s (full set every %d s)').format(ranFor, snaps, st.interval, st.interval * slow)
				: _('%s, %d snapshots, one every %d s (full set only while the fibre is dark)').format(ranFor, snaps, st.interval),
			slow ? _('Every snapshot records the PLOAM/GTC state, optics, alarms, IRQs and the new kernel and system log lines; once every %d snapshots the full set adds counters, configuration and /proc dumps.').format(slow)
				: _('Every snapshot records the PLOAM/GTC state, optics, alarms, IRQs and the new kernel and system log lines. The full set (counters, configuration, /proc dumps) is taken once per dark stretch, 5 minutes in, and never while the fibre is lit.') ]);

		const cap = +st.cap_kb || 0, used = +st.tree_kb || 0;
		const run_s = now - st.started_up, grown = used - (+st.tree_kb0 || 0);
		let sz = _('%s of %s').format(fmtKB(used), fmtKB(cap));
		if (!st.evicted && cap > 0 && grown > 0 && run_s > 60)
			sz += ' · ' + _('full in about %s').format(fmtDur((cap - used) / (grown / run_s)));
		rows.push([ _('Log size'), sz,
			_('The snapshots live in RAM (/tmp). At the size cap the oldest are deleted first, so a long run keeps its most recent part.') ]);

		let hist;
		if (!st.evicted)
			hist = _('everything since the logger started');
		else
			hist = _('the last %s continuously').format(fmtDur(st.history_from_up >= 0 ? now - st.history_from_up : null));
		const hn = [ hist ];
		if (st.pins > 0)
			hn.push(' · ', (st.pins_present < st.pins) ? badge('warn', _('pinned: %d of %d kept').format(st.pins_present, st.pins))
			                                           : _('pinned: %d of %d kept').format(st.pins_present, st.pins));
		rows.push([ _('History kept'), E('span', {}, hn),
			_('Snapshots that fibre analysis needs are PINNED and survive the size limit: the first snapshot, the last dark ones before the fibre was lit, the first minute after light and the first O5 snapshot.') ]);

		const pk = r.pack || {};
		let arch;
		if (!pk.exists)
			arch = _('not written yet');
		else if (pk.age_s == null)
			arch = _('%s, packed at an unknown time (the clock changed since)').format(fmtKB(Math.ceil((pk.size || 0) / 1024)));
		else
			arch = _('%s, packed %s ago').format(fmtKB(Math.ceil((pk.size || 0) / 1024)), fmtDur(pk.age_s));
		arch += ' · ' + ((+st.slow_every || 0) ? _('refreshed every %s while running').format(fmtDur(st.interval * st.slow_every * (st.pack_every || 1)))
			: _('refreshed at each download and when the logger stops'));
		rows.push([ _('Report archive'), E('span', {}, [ arch,
				(st.pack_fail && !st.stale) ? E('span', {}, [ ' ', badge('err', _('the last write failed: is /tmp full?')) ]) : '' ]),
			_('The whole log packed into one file (%s). "Download report" re-packs it first, so the download is current.').format(pk.path || '?') ]);

		/* #570 (W712/W724): how the last pack was made — segment reuse, the whole-archive check, the pack off the GPON island */
		if (st.pack_incremental != null && !st.stale) {
			const pn = [];
			if (+st.pack_incremental === 0)
				pn.push(badge('warn', _('segment reuse is off for this run after two failed checks')));
			else
				pn.push((+st.pack_copied_kb > 0) ? _('%s reused unchanged from the previous archive').format(fmtKB(+st.pack_copied_kb)) : _('written in full'));
			pn.push(' · ', (+st.pack_verify_fail > 0) ? badge('warn', _('archive checks failed: %d').format(+st.pack_verify_fail)) : badge('ok', _('every archive verified')));
			if (st.pack_island_released != null && +st.pack_seq > 0)
				pn.push(' · ', _('%d of %d packs ran off the GPON CPU').format(+st.pack_island_released, +st.pack_seq));
			rows.push([ _('How it packs'), E('span', {}, pn),
				_('Each pack reuses the compressed parts of the previous archive that did not change and checks the whole new archive before it replaces the old one.') ]);
		}

		rows.push([ _('Free memory'),
			_('/tmp: %s free · RAM available: %s').format(fmtKB(r.tmp_free_kb), fmtKB(r.mem_available_kb)),
			_('/tmp is RAM on this 64 MB module: every byte the log uses is a byte the driver cannot allocate.') ]);

		const warn = [];
		if (+st.latch)
			warn.push(badge('err', _('alarm latch polling is ON')), ' ',
				_('This setting clears alarms before the GPON service reports them to the OLT. Set pon_watch.main.alarm_latch back to 0.'));
		else
			warn.push(badge('ok', _('read-only')), ' ', _('clear-on-read registers, passwords and keys are never read'));
		rows.push([ _('Safety'), E('span', {}, warn),
			_('The logger only reads. It refuses the clear-on-read GTC registers and /proc files, the PLOAM password and the AES keys in every plan, and masks passwords in log lines.') ]);

		rows.push([ _('Personal data'),
			(st.personal == 1) ? badge('warn', _('included (consent given)')) : badge('ok', _('masked (no consent)')),
			_('Whether this capture keeps MAC and IP addresses and host names as they are, or masked. Set it under Control.') ]);

		if (!st.stale && st.missing > 0)
			rows.push([ _('Missing readings'), badge('warn', _('%d of the last snapshot\'s readings returned no data').format(st.missing)),
				_('A reading that returns nothing is recorded as MISSING. A few are normal before the drivers are fully up; many mean a driver is not answering.') ]);

		if (r.running && !st.stale && now - st.now_up > 3 * st.interval + 15)
			rows.push([ _('Warning'), badge('err', _('no update for %s: the logger may be stuck').format(fmtDur(now - st.now_up))), null ]);

		return rows;
	},

	/* ---------------------------------------------------------------- actions */
	/* agentNow: ask omci.agent `page` on this call (after an action on the agent card). Otherwise the card is asked every sixth
	 * call (30 s on the 5 s poll) — each `page` starts three processes on the module — and on every call while a trial is open,
	 * whose countdown the card shows */
	refresh: function(agentNow) {
		this.agentTick = ((this.agentTick || 0) + 1) % 6;
		const askAgent = agentNow === true || this.agentOpen || this.agentTick === 0;
		return Promise.all([
			L.resolveDefault(gpon.callLoggerStatus(), {}),
			askAgent ? L.resolveDefault(gpon.callAgentPage(window.location.hostname, 5), null) : null
		]).then(L.bind(function(res) {
			const r = res[0], a = res[1];
			this.data = r;
			if (a)
				this.agentOpen = !!(a.open && a.open.id);
			dom.content(this.statusNode, gpon.kvTable(this.statusRows(r)));
			/* never swap the buttons under an action in flight: its spinner would vanish and it could be clicked twice */
			if (!this.busy) {
				dom.content(this.heroBox, this.heroNode(r));
				dom.content(this.controlNode, this.controls(r));
			}
			/* the stepper keeps the station the user opened unless the progress moved */
			const sig = r.status ? [ r.status.state, r.status.dark_ok, r.status.light_up, r.status.o5_first_up, r.status.ready ].join() : '';
			if (sig !== this.stepSig) {
				this.stepSig = sig;
				dom.content(this.stepBox, this.stepNode(r));
			}
			if (a && !this.busy)
				dom.content(this.agentNode, this.agentBody(a));
			/* the monitoring card only when its state or key changed: a poll must not close its examples or drop a selection */
			const ms = (a && a.monitor) ? [ a.monitor.enabled, a.monitor.ready, a.monitor.token, a.monitor.url ].join() : '';
			if (a && ms !== this.monSig) {
				this.monSig = ms;
				dom.content(this.monitorNode, this.monitorBody(a));
			}
		}, this));
	},

	/* after Stop: refresh every 1.5 s until the process is gone (procd allows it 20 s to pack), then once more */
	waitStopped: function() {
		const self = this;
		const tick = function() {
			return self.refresh().then(function() {
				if (self.data && self.data.running && Date.now() - self.stopping < 35000)
					return new Promise(function(res) { window.setTimeout(res, 1500); }).then(tick);
				self.stopping = 0;
				return self.refresh();
			});
		};
		return tick();
	},

	control: function(action) {
		this.busy = true;
		return gpon.callLoggerControl(action).then(L.bind(function(res) {
			this.busy = false;
			if (!res || !res.ok)
				gpon.notify(false, _('The logger action failed: %s').format((res && res.error) || _('unknown error')));
			else if (res.uci_reenabled)
				gpon.notify(true, _('The logger was switched off in its settings; it has been switched back on.'));
			if (action === 'stop' && res && res.ok) {
				this.stopping = Date.now();
				return this.waitStopped();
			}
			/* start takes effect asynchronously (procd): refresh now and again shortly */
			window.setTimeout(L.bind(this.refresh, this), 2500);
			return this.refresh();
		}, this), L.bind(function(err) {
			this.busy = false;
			gpon.notify(false, _('The logger action failed: %s').format(err.message || err));
			return this.refresh();
		}, this));
	},

	waitPacked: function(before, started) {
		return L.resolveDefault(gpon.callLoggerStatus(), {}).then(L.bind(function(r) {
			const st = r.status || {}, pk = r.pack || {};
			const elapsed = (Date.now() - started) / 1000;
			const done = (before != null) ? (+st.pack_seq > before && !st.stale)
			                              : (pk.age_s != null && pk.age_s < elapsed);
			if (done)
				return r;
			if (elapsed > 90)
				throw new Error(_('the logger did not write a new archive within 90 s'));
			return new Promise(function(resolve) { window.setTimeout(resolve, 1000); })
				.then(L.bind(this.waitPacked, this, before, started));
		}, this));
	},

	download: function(fresh) {
		const r0 = this.data || {};
		const pk0 = r0.pack || {};
		if (pk0.path && pk0.path != '/tmp/pon_report.tgz') {
			gpon.notify(false, _('The report is written to %s, which this page is not allowed to download. Copy it with scp, or set pon_watch.main.pack_file back to /tmp/pon_report.tgz.').format(pk0.path));
			return Promise.resolve();
		}
		this.busy = true;
		const wait = gpon.dialog({ title: _('Preparing the report'), body: E('p', { 'class': 'spinning' }, [ fresh ? _('Packing the current log…') : _('Reading the archive…') ]) });

		const started = Date.now();
		let p = Promise.resolve(r0);
		if (fresh)
			p = gpon.callLoggerPack().then(L.bind(function(res) {
				if (!res || !res.ok)
					throw new Error((res && res.error) || _('unknown error'));
				return (res.mode == 'signal') ? this.waitPacked(res.pack_seq, started) : gpon.callLoggerStatus();
			}, this));

		return p.then(function(r) {
			const pk = (r && r.pack) || {};
			if (!pk.exists)
				throw new Error(_('there is no report archive yet'));
			const st = (r && r.status) || {};
			const tag = st.run_dir ? String(st.run_dir).replace(/^.*\//, '') : '';
			return fs.read_direct('/tmp/pon_report.tgz', 'blob').then(function(blob) {
				const url = URL.createObjectURL(blob);
				const a = E('a', { 'href': url, 'download': tag ? 'pon_report_' + tag + '.tgz' : 'pon_report.tgz', 'style': 'display:none' });
				document.body.appendChild(a);
				a.click();
				a.remove();
				window.setTimeout(function() { URL.revokeObjectURL(url); }, 10000);
			});
		}).then(function() {
			wait.close();
		}).catch(function(err) {
			wait.close();
			gpon.notify(false, _('The report could not be downloaded: %s').format(err.message || err));
		}).then(L.bind(function() {
			this.busy = false;
			return this.refresh();
		}, this));
	},

	/* ---------------------------------------------------------------- the capture's progress (hero + stepper) */
	heroNode: function(r) {
		const self = this, st = r.status || null, now = +r.now_up || 0, running = !!r.running;
		const dl = E('button', { 'class': 'btn gpa-btn cbi-button-action important', 'click': ui.createHandlerFn(this, 'download', true) },
			[ gpon.icon('download', 18), _('Download report') ]);
		const dlOld = E('button', { 'class': 'btn gpa-btn cbi-button-neutral', 'click': ui.createHandlerFn(this, 'download', false) },
			[ _('Download without re-packing') ]);
		if (!(r.pack && r.pack.exists))
			dlOld.disabled = true;
		if (!running && !(st && st.run_dir))
			dl.disabled = true;
		if (!r.installed)
			return gpon.hero({ state: 'err', title: _('Not installed'), text: _('The logger package (gpon-pon-watch) is not installed on this module.') });
		if (!st)
			return gpon.hero({ state: 'info', icon: 'clock', title: _('No state yet: the logger has not run since boot.'),
				actions: running ? [] : [ this.runButton(r) ] });
		const v = verdictText(st, now);
		const map = { ok: 'ok', warn: 'warn', err: 'err', '': 'info' };
		if (!running)
			return gpon.hero({ state: 'info', icon: 'stop', title: _('The logger is stopped.'),
				text: v[1] + ' — ' + v[2], actions: [ this.runButton(r), dl, dlOld ] });
		return gpon.hero({ state: map[v[0]] || 'info', icon: st.ready ? 'check' : 'clock', title: v[1], text: v[2], actions: [ dl, dlOld ] });
	},

	/* TASKS #710 (moved from the Connection page): the recording in full for the owner, or with the serial, the LOID and the
	 * passwords left out (omci_trace --mask) to hand to someone else; the pcap is always the shareable one */
	dlTrace: function(share) {
		return callTrace('text', undefined, share === true).then(function(r) {
			if (!r || r.error)
				return gpon.notify(false, _('The recording could not be read: %s').format((r && (r.detail || r.error)) || '?'));
			gpon.saveFile(share === true ? 'omci_recording_for_sharing.txt' : 'omci_recording.txt', r.text || '', 'text/plain');
		}, function(e) {
			gpon.notify(false, _('The recording could not be read: %s').format((e && e.message) || String(e)));
		});
	},

	dlPcap: function() {
		return callPcap().then(function(r) {
			if (!r || r.error)
				return gpon.notify(false, _('The recording could not be read: %s').format((r && (r.detail || r.error)) || '?'));
			const bin = atob(r.pcap || ''), out = new Uint8Array(bin.length);
			for (let i = 0; i < bin.length; i++)
				out[i] = bin.charCodeAt(i);
			gpon.saveFile('omci_recording.pcap', out, 'application/vnd.tcpdump.pcap');
		}, function(e) {
			gpon.notify(false, _('The recording could not be read: %s').format((e && e.message) || String(e)));
		});
	},

	/* the OMCI log card: the recording's downloads, then (Expert mode) its settings form `map` */
	omciLogCard: function(map) {
		const b = function(label, fn) {
			return E('button', { 'class': 'btn gpa-btn cbi-button-action', 'click': fn }, [ gpon.icon('download', 18), label ]);
		};
		return E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
			E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('download', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('OMCI log') ]) ]),
			E('p', {}, [ _('The OMCI messages between the operator and the module, as the module recorded them. The files "for sharing" leave out the serial number, the LOID and the passwords.') ]),
			E('div', { 'class': 'gpl-dl' }, [
				b(_('Recording (text, in full)'), ui.createHandlerFn(this, 'dlTrace', false)),
				b(_('Recording for sharing (text)'), ui.createHandlerFn(this, 'dlTrace', true)),
				b(_('Recording for Wireshark, for sharing (pcap)'), ui.createHandlerFn(this, 'dlPcap'))
			]),
			map || ''
		]);
	},

	/* the OMCI log settings (Expert mode; THE OMCI LOG card in the header): gpon.onu, saved by the footer (D39) */
	omciLogSettings: function() {
		const m = new form.Map('gpon', null, null);
		const s = m.section(form.NamedSection, 'onu', 'gpon');
		s.anonymous = true;
		s.addremove = false;
		/* LuCI's Flag with default '1': checked REMOVES the option (absent = on), unchecked writes '0' */
		let o = s.option(form.Flag, 'omci_record', _('Record OMCI messages'));
		o.default = '1';
		o.load = function(section_id) {   /* omcid's reading: 0/no/off/false/disabled = off, anything else = on */
			const v = uci.get('gpon', section_id, 'omci_record');
			return (v == null) ? null : (/^(0|no|off|false|disabled)$/.test(String(v)) ? '0' : '1');
		};
		gpon.tip(o, gpon.keyText('gpon.onu.omci_record'));
		/* omcid's levels (7.5.1, ours the same): 0 MSG … 3 ERR (default) … 4 OFF; omcid refuses 5-7 */
		o = s.option(form.ListValue, 'omci_log_level', _('OMCI log level'));
		o.value('0', _('0 — everything'));
		o.value('1', _('1 — details'));
		o.value('2', _('2 — warnings and errors'));
		o.value('3', _('3 — errors only (default)'));
		o.value('4', _('4 — off'));
		o.default = '3';
		gpon.tip(o, gpon.keyText('gpon.onu.omci_log_level'));
		/* only while the stored serial console is on (the ONU Configuration page's switch: '1' = on); a stored choice is kept
		 * while it is off — the option is then not on the form, so a Save leaves it as it is */
		if (uci.get('gpon', 'onu', 'asc') === '1') {
			o = s.option(form.Flag, 'omci_log_to_console', _('OMCI log to the serial console'));
			gpon.tip(o, gpon.keyText('gpon.onu.omci_log_to_console'));
		}
		this.omciMap = m;
		return m.render().then(asSwitches);
	},

	/* the four moments the readiness verdict is made of (pon_watch.c readiness()): dark baseline, first light, O5, ready */
	stepNode: function(r) {
		const st = r.status || null, now = +r.now_up || 0;
		if (!r.installed || !st)
			return E('div');
		const lost = st.dark_ok && st.baseline_kept === 0;
		const left = (st.ready_at_up >= 0) ? Math.max(0, st.ready_at_up - now) : null;
		const lit = st.light_up >= 0, o5 = st.o5_first_up >= 0;
		const base = {
			id: 'base', icon: 'shield', label: _('Dark baseline'),
			state: lost ? 'err' : st.dark_ok ? 'ok' : (lit ? 'err' : (st.dark_since_up >= 0 ? 'wait' : 'unknown')),
			caption: lost ? _('lost') : st.dark_ok ? _('complete')
				: (st.dark_since_up >= 0 && !lit) ? _('%s of 5 min').format(fmtDur(now - st.dark_since_up)) : lit ? _('missing') : _('not started'),
			panel: E('p', {}, [ _('5 minutes with the fibre unplugged: what the module reports without any light. Every reading on fibre is compared with it.') ])
		};
		const fibre = {
			id: 'fibre', icon: 'light', label: _('Fibre lit'),
			state: lit ? 'ok' : (st.dark_ok ? 'wait' : 'unknown'),
			caption: lit ? _('%s ago').format(fmtDur(now - st.light_up)) : (st.dark_ok ? _('plug it in now') : _('waiting')),
			panel: E('p', {}, [ _('The capture counts from the first light the ONU receives.') ])
		};
		const svc = {
			id: 'o5', icon: 'globe', label: _('In service (O5)'),
			state: o5 ? 'ok' : (st.state === 'no_o5' ? 'err' : (lit ? 'wait' : 'unknown')),
			caption: o5 ? _('after %s').format(fmtDur(st.o5_first_up - st.light_up)) : (st.state === 'no_o5' ? _('not reached') : _('waiting')),
			panel: E('p', {}, [ o5 ? _('O5 lost: %d').format(st.o5_losses || 0) : _('The OLT has not registered the module yet.') ])
		};
		const ready = {
			id: 'ready', icon: 'download', label: _('Ready'),
			state: st.ready ? 'ok' : (left != null ? 'wait' : 'unknown'),
			caption: st.ready ? _('download it') : (left != null ? _('in %s').format(fmtDur(left)) : _('waiting')),
			panel: E('p', {}, [ verdictText(st, now)[2] ])
		};
		const steps = [ base, fibre, svc, ready ];
		const cur = steps.filter(function(s) { return s.state !== 'ok'; })[0] || ready;
		return gpon.stepper(steps, { label: _('Capture progress'), selected: cur.id }).node;
	},

	/* ---------------------------------------------------------------- the Logger card (actions; the consent is a LuCI form field) */
	runButton: function(r) {
		const running = !!r.running;
		if (running && this.stopping)
			return E('button', { 'class': 'btn gpa-btn cbi-button-negative', 'disabled': 'disabled' }, [ gpon.icon('stop', 18), _('Stopping…') ]);
		if (!running)
			return E('button', { 'class': 'btn gpa-btn cbi-button-positive', 'click': ui.createHandlerFn(this, 'control', 'start') },
				[ gpon.icon('play', 18), _('Start now') ]);
		const self = this;
		/* #533(3), Daniil: "Stop needs two presses" — procd answers at once and the daemon packs the report on SIGTERM for up to
		   20 s, so the page saw it still running and offered Stop again. While it stops, the button says so and waits */
		return E('button', { 'class': 'btn gpa-btn cbi-button-negative', 'click': ui.createHandlerFn(this, function() {
			return new Promise(function(resolve) {
				gpon.dialog({ title: _('Stop the logger?'), onClose: function() { resolve(); },
					body: E('p', {}, [ _('It packs the report one last time; no more snapshots are taken until it is started again.') ]),
					actions: [ { label: _('Cancel'), cancel: true },
						{ label: _('Stop now'), cls: 'cbi-button-negative important', fn: function(d) { resolve(self.control('stop')); d.close(); } } ] });
			});
		}) }, [ gpon.icon('stop', 18), _('Stop now') ]);
	},

	controls: function(r) {
		const st = r.status || null, running = !!r.running;
		const boot = gpon.switchCtl(!!r.boot_enabled, _('Start at boot'), L.bind(function(on) {
			return this.control(on ? 'enable' : 'disable');
		}, this));
		const state = (running && this.stopping) ? badge('warn', _('Stopping: packing the report…'))
			: running ? badge('ok', _('Running')) : badge('err', _('Stopped'));
		const meta = [];
		if (st) {
			meta.push(_('%s of %s').format(fmtKB(+st.tree_kb || 0), fmtKB(+st.cap_kb || 0)));
			const pk = r.pack || {};
			if (pk.exists && pk.age_s != null)
				meta.push(_('%s, packed %s ago').format(fmtKB(Math.ceil((pk.size || 0) / 1024)), fmtDur(pk.age_s)));
		}
		return E('div', {}, [
			E('div', { 'class': 'gpl-row' }, [ state, ' ', this.runButton(r) ]),
			E('div', { 'class': 'gpl-row' }, [ boot, gpon.tipBadge(_('Whether the logger starts by itself when the module boots. The default is yes, so that a fibre attempt is always recorded without anyone having to type a command.')) ]),
			(!r.uci_enabled) ? E('p', { 'class': 'gpl-muted' }, [ _('switched off in its settings') ]) : '',
			meta.length ? E('p', { 'class': 'gpl-muted' }, [ meta.join(' · ') ]) : ''
		]);
	},

	/* ---------------------------------------------------------------- the settings (D39): LuCI's own form, saved by the footer */
	settings: function() {
		const m = new form.Map('pon_watch', null, null);
		const s = m.section(form.NamedSection, 'main', 'pon_watch');
		s.anonymous = true;
		s.addremove = false;
		const o = s.option(form.Flag, 'collect_personal', _('Include personal data'));
		o.default = '0';
		o.rmempty = false;
		gpon.tip(o, _('adds MAC and IP addresses and host names to the log. The GPON serial number, the passwords and the LOID stay out even then: they would allow the subscription to be cloned.'));
		this.map = m;
		return m.render().then(asSwitches);
	},

	/* ---------------------------------------------------------------- the AI agent card (TASKS #669, W947; user 2026-10-28)
	 * The switch is a SETTING (omci_agent.main.enabled, D39: a LuCI form field saved by the footer; the agent API's own init
	 * reverts the agent's own open trial when it goes off — never one the module's assistant opened: that one is left to its
	 * timer). The rest comes from rpcd omci.agent `page` (answers even while off): the prompt to
	 * paste into a CLI agent (the module's address filled in), the open experiment and the last actions. Keep / Undo now are
	 * actions (buttons): omci.agent confirm / revert. */
	agentSettings: function() {
		const m = new form.Map('omci_agent', null, null);
		const s = m.section(form.NamedSection, 'main', 'omci_agent');
		s.anonymous = true;
		s.addremove = false;
		const o = s.option(form.Flag, 'enabled', _('Allow an AI agent to use this module'));
		o.default = '0';
		o.rmempty = false;
		gpon.tip(o, _('An AI agent on a computer in this network (Claude Code, Gemini CLI, Codex …) can then read the module\'s state and try changes. Every change undoes itself unless the agent confirms it. What the agent reads, the GPON serial and the passwords included, goes to its AI provider.'));
		this.agentMap = m;
		return m.render().then(asSwitches);
	},

	agentBody: function(a) {
		const kids = [];
		if (!a || a.enabled == null)
			return E('p', { 'class': 'gpl-muted' }, [ _('The agent API is not installed on this module.') ]);
		if (!a.enabled) {
			kids.push(E('p', { 'class': 'gpl-muted' }, [ _('Off. Switch it on and press Save & Apply: the text for the agent then appears here.') ]));
			return E('div', {}, kids);
		}
		const pre = E('pre', { 'class': 'gpl-prompt' }, [ a.prompt || '' ]);
		kids.push(E('div', { 'class': 'gpl-row gpl-row-top' }, [ E('span', {}, [ _('Paste this into the AI agent:') ]), copyButton(a.prompt || '', pre) ]), pre);
		/* W1007: the prompt carries the agent's own login (it reaches only this API); access switches itself off after idle_off_s
		 * without an agent call — off_in_s is what is left of it now */
		const lg = a.login || {};
		if (lg.ready === true && lg.off_in_s != null)
			kids.push(E('p', { 'class': 'gpl-muted', 'title': _('The password in the text above works only for this module\'s agent access, and stops working when access is switched off.') },
				[ _('Switches itself off in %s if the agent stops using it.').format(fmtDur(+lg.off_in_s)) ]));
		const op = a.open;
		if (op && op.id) {
			const ch = (op.changes || []).map(function(c) {
				return E('li', {}, [ E('code', {}, [ String(c.target || '?') ]),
					(c.old != null || c.new != null) ? ' ' + String(c.old == null ? '—' : c.old) + ' → ' + String(c['new'] == null ? '—' : c['new']) : '',
					/* an option no program reads (the module's option registry): the trial changes nothing */
					(c.effect === 'none') ? ' — ' + _('no program reads this option') : '' ]);
			});
			/* W1234: the journal's open experiment drawn by THE trial bar (gpon.trialBar: until when, Keep now / Undo now) */
			kids.push(gpon.trialBar(gpon.trialOf(op, function() { return true; }), { title: _('Change on trial') + ' ' + op.id, list: ch,
				onDone: L.bind(function() { return this.refresh(true); }, this) }));
		}
		const hist = (a.history || []).slice(-5).reverse();
		if (hist.length)
			kids.push(gpon.details(_('Recent agent actions'), E('ul', { 'class': 'gpl-list' }, hist.map(function(h) {
				const n = (h.changes || []).length;
				const what = (h.kind === 'run') ? _('command') : (h.kind === 'action') ? String(h.action || _('action'))
					: N_(n, '%d change', '%d changes').format(n);
				/* how it ended, who closed it (by_close: timer / boot / switch; a person's own Keep / Undo needs no words) and what the
				 * timer saw meanwhile */
				const end = { kept: _('kept'), reverted: _('undone'), done: _('done'), failed: _('failed') }[h.outcome] || String(h.outcome || '');
				const by = { timer: _('by its timer'), boot: _('at boot'), 'switch': _('when agent access was switched off') }[h.by_close] || '';
				/* better (W1090): the line held, and for a router-side change the router's own DHCP / PPPoE request was answered */
				const seen = { held: _('the connection held'), better: _('the connection held and the router got its address answer'), worse: _('the connection got worse'),
					'no-effect': _('no program reads this option') }[h.verdict] || '';
				return E('li', {}, [ [ String(h.id || ''), what, [ end, by ].filter(Boolean).join(' '), seen ].filter(Boolean).join(' · ')
					+ (h.why ? ' — ' + h.why : '') ]);
			}))));
		return E('div', {}, kids);
	},

	/* ---------------------------------------------------------------- the monitoring key (TASKS #739 item 7, W1162; user 2026-11-07)
	 * A read-only login for Home Assistant, Prometheus or a script: ONE method, omci.monitor telemetry, and nothing it can change.
	 * Its switch is a SETTING (omci_agent.main.monitor, D39: saved by the footer; the agent's init makes or removes the login), apart
	 * from the agent's; the key, the address and the examples come from omci.agent `page` while it is on and its login is ready.
	 * A new key: off, then on (the old one stops at once). */
	monitorSettings: function() {
		const m = new form.Map('omci_agent', null, null);
		const s = m.section(form.NamedSection, 'main', 'omci_agent');
		s.anonymous = true;
		s.addremove = false;
		const o = s.option(form.Flag, 'monitor', _('Allow read-only monitoring'));
		o.default = '0';
		o.rmempty = false;
		gpon.tip(o, _('For Home Assistant, Prometheus or a script on a computer in this network: a key that can only read the module\'s status (the PON state, the optical levels, the router link, the services). It cannot change anything.'));
		this.monMap = m;
		return m.render().then(asSwitches);
	},

	monitorBody: function(a) {
		const mo = a && a.monitor;
		if (!mo || mo.enabled == null)
			return E('p', { 'class': 'gpl-muted' }, [ _('This module\'s agent API has no monitoring key.') ]);
		if (!mo.enabled)
			return E('p', { 'class': 'gpl-muted' }, [ _('Off. Switch it on and press Save & Apply: the key then appears here.') ]);
		if (!mo.ready || !mo.token)
			return E('p', { 'class': 'gpl-muted' }, [ _('The key is being made: it appears here in a few seconds.') ]);
		/* the two calls of `omng agent help monitor` with this module's values: log in (the key), then read */
		const url = String(mo.url || ''), user = String(mo.user || ''), key = String(mo.token);
		/* a space after the JSON's commas (an unescaped '","' is always between two members): the Home Assistant example can fold there */
		const login = JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'call',
			params: [ '00000000000000000000000000000000', 'session', 'login', { username: user, password: key } ] }).split('","').join('", "');
		const call = '{"jsonrpc":"2.0", "id":2, "method":"call", "params":["\'"$S"\'", "' + String(mo.object || 'omci.monitor') + '", "' +
			String(mo.method || 'telemetry') + '", {}]}';
		const curl = 'S=$(curl -s ' + url + ' -d \'' + login + '\' | sed -n \'s/.*"ubus_rpc_session": *"\\([0-9a-f]*\\)".*/\\1/p\'); ' +
			'curl -s ' + url + ' -d \'' + call + '\'';
		/* W1184: the error counters (errors: totals since the module booted — total_increasing takes the restart at a reboot) and
		 * the laser temperature as template sensors over the one reading's attributes: still one login and one call a minute */
		const attr = function(sec, key) {
			return '(state_attr(\'sensor.gpon_receive_power\', \'' + sec + '\') or {}).get(\'' + key + '\')';
		};
		const tsensor = function(name, sec, key, extra) {
			return [ '      - name: "' + name + '"', '        state: "{{ ' + attr(sec, key) + ' }}"',
				'        availability: "{{ ' + attr(sec, key) + ' is number }}"' ].concat(extra);
		};
		const counter = [ '        state_class: total_increasing' ];
		/* the command folded at lone spaces (YAML's >- joins its lines with one space again): no line to scroll sideways (#765) */
		const fold = function(s, ind, w) {
			const out = [];
			let from = 0, cut = -1;                 /* the line starts at `from`; `cut` = the last lone space seen */
			const at = function(i) {                /* the line has grown past w at i: end it at the space before, if it has one */
				if (i - from > w && cut > from) {
					out.push(ind + s.slice(from, cut));
					from = cut + 1;
				}
			};
			for (let i = s.indexOf(' '); i >= 0; i = s.indexOf(' ', i + 1)) {
				if (s[i - 1] === ' ' || s[i + 1] === ' ')
					continue;
				at(i);
				cut = i;
			}
			at(s.length);
			return out.concat([ ind + s.slice(from) ]);
		};
		const yaml = [ 'command_line:', '  - sensor:', '      name: "GPON receive power"', '      command: >-' ].concat(fold(curl, '        ', 100), [
			'      scan_interval: 60', '      unit_of_measurement: "dBm"', '      value_template: "{{ value_json.result[1].optic.rx_dbm }}"',
			'      json_attributes_path: "$.result[1]"',
			'      json_attributes: [unit, pon, optic, link, errors, services, omcid, persona]',
			'template:', '  - sensor:',
			'      # downstream errors since the module started: they only go up, and start again from 0 after a reboot' ].concat(
			tsensor('GPON BIP errors', 'errors', 'bip', counter),
			tsensor('GPON FEC corrected codewords', 'errors', 'fec_corrected_codewords', counter),
			tsensor('GPON FEC uncorrectable codewords', 'errors', 'fec_uncorrectable_codewords', counter),
			tsensor('GPON HEC uncorrected frames', 'errors', 'hec_uncorrected', counter),
			tsensor('GPON laser temperature', 'optic', 'laser_temp_c', [ '        unit_of_measurement: "°C"',
				'        device_class: temperature', '        state_class: measurement' ]))).join('\n');
		const keyNode = E('code', { 'class': 'gpl-key' }, [ key ]);
		const curlPre = E('pre', { 'class': 'gpl-prompt' }, [ curl ]);
		const yamlPre = E('pre', { 'class': 'gpl-prompt gpl-nowrap' }, [ yaml ]);   /* YAML's indentation is its meaning: never wrapped */
		const row = function(label, value, extra) {
			return E('div', { 'class': 'gpl-kv' }, [ E('div', { 'class': 'gpl-kv-l' }, [ label ]), E('div', { 'class': 'gpl-kv-v' }, [ value, extra || '' ]) ]);
		};
		return E('div', { 'class': 'gpl-mon' }, [   /* (the card then spans the row: its examples need the width, #765) */
			row(_('Address'), E('code', {}, [ url ])),
			row(_('User'), E('code', {}, [ user ])),
			row(_('Key'), keyNode, copyButton(key, keyNode)),
			gpon.details(_('Examples'), [
				E('div', { 'class': 'gpl-row gpl-row-top' }, [ E('span', {}, [ _('One reading, from a shell:') ]), copyButton(curl, curlPre) ]), curlPre,
				E('div', { 'class': 'gpl-row gpl-row-top' }, [ E('strong', {}, [ _('Home Assistant') ]), copyButton(yaml, yamlPre) ]),
				E('p', { 'class': 'gpl-muted' }, [ _('A command-line sensor in configuration.yaml: the receive power, with the rest of the reading as its attributes.') ]),
				yamlPre
			]),
			E('p', { 'class': 'gpl-muted' }, [ _('Once a minute is often enough. For a new key, switch it off, press Save & Apply, then switch it on again.') ])
		]);
	},

	/* ---------------------------------------------------------------- page */
	/* ---------------------------------------------------------------- report to the project on GitHub (TASKS #764, W1274)
	 * The issue is public (kind, words, firmware, board); the no-consent report and the line details go in a SECRET gist. The module
	 * posts itself when it reaches GitHub (device-flow login, once); otherwise GitHub's new-issue form opens in this browser, filled. */
	ghCard: function() {
		const self = this, inp = function(ph) { return E('input', { 'type': 'text', 'class': 'cbi-input-text', 'placeholder': ph, 'maxlength': 80 }); };
		this.gh = {
			kind: E('select', { 'class': 'cbi-input-select', 'change': function() { self.gh.report.checked = (this.value === 'bug'); } }, [
				E('option', { 'value': 'bug' }, [ _('A problem') ]), E('option', { 'value': 'suggestion' }, [ _('A suggestion') ]) ]),
			comment: E('textarea', { 'class': 'cbi-input-textarea', 'rows': 5, 'maxlength': 4000, 'style': 'width:100%',
				'placeholder': _('What happens, and what you expected instead.') }),
			country: inp(_('Country')), isp: inp(_('Operator')), ont: inp(_('The operator\'s ONT')), olt: inp(_('OLT maker')),
			report: E('input', { 'type': 'checkbox', 'checked': true }),
			consent: E('input', { 'type': 'checkbox' }),
			acct: E('p', { 'class': 'gpa-small gpa-muted' }),
			out: E('div')
		};
		const g = this.gh, row = function(box, text) { return E('label', { 'style': 'display:block;margin:.3em 0' }, [ box, ' ', text ]); };
		L.resolveDefault(callGhPrefill(), {}).then(function(p) {
			if (p && p.ont && !g.ont.value) g.ont.value = String(p.ont);
			if (p && p.olt_maker && !g.olt.value) g.olt.value = String(p.olt_maker);
		});
		this.ghAccount();
		return E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
			E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('talk', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Report to the project') ]) ]),
			E('p', {}, [ _('Report a problem or suggest a feature on the project\'s GitHub page. The issue is public; the logger report and the line details go in a secret gist that only someone with its link can open. Personal data stays out.') ]),
			g.kind, E('div', { 'style': 'margin:.5em 0' }, [ g.comment ]),
			gpon.details(_('Line details (optional)'), [
				E('p', { 'class': 'gpa-small gpa-muted' }, [ _('They help find similar lines; leave a field empty if unsure. They go in the secret gist, never in the public issue.') ]),
				g.country, ' ', g.isp, ' ', g.ont, ' ', g.olt ]),
			row(g.report, _('Attach the logger report (personal data removed)')),
			row(g.consent, _('I agree that this is published: the issue publicly, the report and details in a secret gist.')),
			E('div', { 'style': 'margin:.6em 0' }, [
				E('button', { 'class': 'btn cbi-button', 'click': function() { return self.ghPreview(); } }, [ _('Preview') ]), ' ',
				E('button', { 'class': 'btn cbi-button-action', 'click': function() { return self.ghSend(); } }, [ _('Send') ]) ]),
			g.acct, g.out
		]);
	},

	ghArgs: function() {
		const g = this.gh, v = function(n) { return String(n.value || '').trim(); };
		return { kind: g.kind.value, comment: v(g.comment), report: !!g.report.checked,
			details: { country: v(g.country), isp: v(g.isp), ont: v(g.ont), olt_maker: v(g.olt) } };
	},

	ghAccount: function() {
		const self = this, g = this.gh;
		return L.resolveDefault(callGhStatus(), {}).then(function(st) {
			if (!st || !st.logged_in)
				return dom.content(g.acct, '');
			dom.content(g.acct, [ _('Signed in to GitHub as %s.').format(st.account || '?'), ' ',
				E('a', { 'href': '#', 'click': function(ev) { ev.preventDefault(); return self.ghLogout(); } }, [ _('Sign out') ]) ]);
		});
	},

	ghLogout: function() {
		const self = this;
		return L.resolveDefault(callGhLogout(), {}).then(function(r) {
			dom.content(self.gh.out, gpon.notice('info', E('p', {}, [ _('Signed out on this module. To remove its access on GitHub too, open '),
				E('a', { 'href': (r && r.revoke_url) || 'https://github.com/settings/applications', 'target': '_blank', 'rel': 'noopener' }, [ _('GitHub\'s authorised applications') ]), '.' ])));
			return self.ghAccount();
		});
	},

	ghPreview: function() {
		const a = this.ghArgs(), out = this.gh.out;
		if (!a.comment) return gpon.notify(false, _('Write what happens first.'));
		return L.resolveDefault(callGhPreview(a.kind, a.comment, a.details, a.report), null).then(function(r) {
			if (!r || !r.ok) return gpon.notify(false, _('The preview failed: %s').format((r && (r.error || r.code)) || _('unknown error')));
			dom.content(out, [ E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The public issue:') ]),
				E('pre', { 'style': 'white-space:pre-wrap;max-height:22em;overflow:auto' }, [ (r.title || '') + '\n\n' + (r.body || '') ]),
				r.gist ? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The secret gist: %d files, %s.').format((r.gist.files || []).length, fmtKB(Math.ceil((r.gist.bytes || 0) / 1024))) ]) : '',
				ghReportLine(a, r) ]);
		});
	},

	ghSend: function() {
		const self = this, a = this.ghArgs();
		if (!a.comment) return gpon.notify(false, _('Write what happens first.'));
		if (!this.gh.consent.checked) return gpon.notify(false, _('Tick the agreement to publish first.'));
		dom.content(this.gh.out, E('p', { 'class': 'spinning' }, [ _('Checking whether the module reaches GitHub…') ]));
		return L.resolveDefault(callGhReachable(6), {}).then(function(re) {
			if (!re || !re.reachable)
				return self.ghJob('fallback', a, re || {});
			return L.resolveDefault(callGhStatus(), {}).then(function(st) {
				return (st && st.logged_in) ? self.ghJob('submit', a) : self.ghLogin(a);
			});
		});
	},

	ghLogin: function(a) {
		const self = this, out = this.gh.out;
		return L.resolveDefault(callGhLoginStart(), {}).then(function(r) {
			if (!r || r.code !== 'login-pending')
				return dom.content(out, gpon.notice('err', E('p', {}, [ _('GitHub sign-in could not start: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
			const code = E('code', { 'style': 'font-size:1.4em;letter-spacing:.1em' }, [ r.user_code ]);
			dom.content(out, gpon.notice('info', [ E('p', {}, [ _('Sign in to GitHub once so the module can post under that account: open '),
				E('a', { 'href': r.verification_uri, 'target': '_blank', 'rel': 'noopener' }, [ r.verification_uri ]), _(' and enter this code:') ]),
				E('p', {}, [ code, ' ', copyButton(r.user_code, code) ]),
				E('p', { 'class': 'gpa-small gpa-muted spinning' }, [ _('Waiting for GitHub…') ]) ]));
			const until = Date.now() + (r.expires_in_s || 900) * 1000;
			const step = function(wait) {
				window.setTimeout(function() {
					L.resolveDefault(callGhLoginPoll(), {}).then(function(p) {
						if (p && p.code === 'logged-in') { self.ghAccount(); return self.ghJob('submit', a); }
						if (p && p.code === 'login-pending' && Date.now() < until) return step(p.wait_s || p.interval_s || 5);
						dom.content(out, gpon.notice('warn', E('p', {}, [ (p && p.code === 'login-denied') ? _('GitHub sign-in was declined.') : _('GitHub sign-in expired. Press Send to try again.') ])));
					});
				}, Math.max(1, wait) * 1000);
			};
			step(r.wait_s || r.interval_s || 5);
		});
	},

	ghJob: function(action, a, re) {
		const self = this, out = this.gh.out;
		dom.content(out, E('p', { 'class': 'spinning' }, [ action === 'submit' ? _('Sending to GitHub…') : _('Preparing the report…') ]));
		return L.resolveDefault(callGhSend(action, a.kind, a.comment, a.details, a.report, true), {}).then(function(r) {
			/* gh_issue refuses at once (W1281): not-logged-in (sign in, then send), busy (another send of this module, e.g. the
			   agent's), consent-missing / bad-input / not-configured */
			if (r && r.code === 'not-logged-in')
				return self.ghLogin(a);
			if (!r || !r.ok)
				return dom.content(out, gpon.notice('err', E('p', {}, [ (r && r.code === 'busy') ? _('Another report from this module is being sent. Wait a moment, then press Send again.')
					: (r && r.error) || _('The module could not start the send.') ])));
			const wait = function() {
				return L.resolveDefault(callGhStatus(), {}).then(function(st) {
					const j = (st && st.job) || {};
					if (j.running) return new Promise(function(ok) { window.setTimeout(ok, 2000); }).then(wait);
					return self.ghResult(action, j.result || {}, re, a);
				});
			};
			return wait();
		});
	},

	ghResult: function(action, r, re, a) {
		const self = this, out = this.gh.out, link = function(u, t) { return E('a', { 'href': u, 'target': '_blank', 'rel': 'noopener' }, [ t ]); };
		/* the owner asked for the report and gh_issue left it out (its own judgement of the archive's bytes): said, with its reason */
		const leftOut = !!(a && a.report && !r.report);
		if (r.code === 'stopped')
			return dom.content(out, gpon.notice('warn', E('p', {}, [ _('The send stopped before it finished. Press Send to try again.') ])));
		if (action === 'submit') {
			if (r.code === 'posted' || r.code === 'already-posted')
				return dom.content(out, gpon.notice(r.code === 'posted' && leftOut ? 'warn' : 'ok', E('p', {}, [ r.code !== 'posted' ? _('This was already sent a moment ago. ')
					: leftOut ? _('Sent without the logger\'s report: %s. ').format(r.report_note || _('no reason was given')) : _('Sent. Thank you. '),
					r.issue ? link(r.issue.url, _('Issue #%d').format(r.issue.number)) : '',
					r.gist ? [ ' · ', link(r.gist.url, _('secret gist')) ] : '' ])));
			if (r.code === 'login-expired') { self.ghAccount(); return dom.content(out, gpon.notice('warn', E('p', {}, [ _('The GitHub sign-in is no longer valid. Press Send to sign in again.') ]))); }
			return dom.content(out, gpon.notice('err', E('p', {}, [ _('GitHub did not accept it: %s').format(r.error || r.code || _('unknown error')) ])));
		}
		if (r.code !== 'fallback')
			return dom.content(out, gpon.notice('err', E('p', {}, [ _('The report could not be prepared: %s').format(r.error || r.code || _('unknown error')) ])));
		const det = E('pre', { 'style': 'white-space:pre-wrap' }, [ r.details_text || '' ]);
		/* the download re-reads the report file when clicked: while the logger records WITH consent (its status, not the setting) that
		   file includes personal data, and the owner is told before he attaches it to a public issue */
		return L.resolveDefault(gpon.callLoggerStatus(), {}).then(function(ls) {
			const personal = !!(ls && ls.status && +ls.status.personal === 1);
			dom.content(out, gpon.notice('info', [
				E('p', {}, [ _('The module cannot reach GitHub itself'), (re && re.why) ? ' (' + re.why + ')' : '', _('. Finish in this browser, signed in to GitHub:') ]),
				E('ol', {}, [
					E('li', {}, [ link(r.new_issue_url, _('Open the new issue on GitHub')), r.body_cut ? ' ' + _('(the text was shortened to fit: paste the rest there)') : '' ]),
					r.report ? E('li', {}, [ E('a', { 'href': '#', 'click': function(ev) { ev.preventDefault(); return self.download(false); } }, [ _('Download the report') ]), _(' and drag it into the issue.'),
						personal ? ' ' + _('This file includes personal data (the logger records with "Include personal data" on): do not post it publicly.') : '' ])
						: leftOut ? E('li', {}, [ _('The logger report is left out: %s.').format(r.report_note || _('no reason was given')) ]) : '',
					(r.details_text || '').trim() ? E('li', {}, [ _('Optional: paste the line details into a secret gist at '), link(r.gist_new_url || 'https://gist.github.com/', 'gist.github.com'), _(' and add its link to the issue.'), det, copyButton(r.details_text, det) ]) : ''
				]) ]));
		});
	},

	render: function(data) {
		gpon.injectStyle();
		gpon.injectAssistStyle();
		injectLoggerStyle();
		const r = data[0] || {}, a = data[1] || {}, expert = data[2] === true;
		this.data = r;
		this.agentOpen = !!(a.open && a.open.id);
		this.heroBox = E('div', {}, [ this.heroNode(r) ]);
		this.stepBox = E('div', { 'class': 'gpl-steps' }, [ this.stepNode(r) ]);
		this.controlNode = E('div', {}, this.controls(r));
		this.agentNode = E('div', {}, [ this.agentBody(a) ]);
		this.monitorNode = E('div', {}, [ this.monitorBody(a) ]);
		this.monSig = (a && a.monitor) ? [ a.monitor.enabled, a.monitor.ready, a.monitor.token, a.monitor.url ].join() : '';
		this.statusNode = E('div', {}, gpon.kvTable(this.statusRows(r)));
		poll.add(L.bind(this.refresh, this), 5);

		const P = function(text) { return E('p', {}, [ text ]); };

		/* the forms: the installed logger's config, the agent's switches, the OMCI log settings (Expert); no form, no footer */
		return Promise.all([
			(r && r.installed) ? this.settings() : Promise.resolve(''),
			(a && a.enabled != null) ? this.agentSettings() : Promise.resolve(''),
			(a && a.monitor && a.monitor.enabled != null) ? this.monitorSettings() : Promise.resolve(''),
			expert ? this.omciLogSettings() : Promise.resolve('')
		]).then(L.bind(function(maps) {
			if (!maps.some(Boolean))
				this.handleSave = this.handleSaveApply = this.handleReset = null;
			return E('div', { 'class': 'cbi-map gpl' }, [
				E('h2', {}, [ _('PON Logger') ]),
				E('div', { 'class': 'cbi-map-descr' }, [ _('Records what the GPON side does, so that a connection problem can be diagnosed afterwards.') ]),
				E('p', { 'class': 'gpl-privacy' }, [
					/* D12 (user, 2026-09-25): the default stated at the top — the details in the tooltip */
					gpon.icon('shield', 18), ' ', E('strong', {}, [ _('All personal information is removed or anonymized by default.') ]), ' ',
					gpon.tipBadge(_('MAC addresses keep only their manufacturer part and IP addresses are replaced by placeholders, unless you enable "Include personal data" below. The identity the OLT reads that names no unit — the model, its Vendor ID, versions and port layout — is kept as entered. The GPON serial number (except its maker code), the passwords, the LOID and the encryption keys are never recorded, even then.'))
				]),
				this.heroBox,
				this.stepBox,
				E('div', { 'class': 'gpl-cards' }, [
					E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
						E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('code', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Logger') ]) ]),
						this.controlNode,
						maps[0]
					]),
					E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
						E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('agent', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('AI agent access') ]) ]),
						maps[1],
						this.agentNode
					]),
					(a && a.enabled != null) ? E('section', { 'class': 'gpa-card gpa-s-info gpl-card' }, [
						E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('graph', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Monitoring') ]) ]),
						maps[2],
						this.monitorNode
					]) : '',
					this.omciLogCard(maps[3]),
					this.ghCard()
				]),
				gpon.details(_('All readings'), this.statusNode),
				/* W693 (user, 2026-10-04): the report explains itself (README.md + INDEX.txt at the archive root) */
				gpon.details(_('How the logger works'), [
					P(_('Every 5 seconds the logger records the fibre state, the optical levels, alarms and the new log lines; once a minute also counters, settings, the driver tables and the OLT\'s OMCI messages (without "Include personal data", only the kind of each message).')),
					P(_('Every report starts with README.md, a guide to its contents written for a person and for an AI assistant, and INDEX.txt, a summary of the runs and of the fibre timeline. To get help, give the whole downloaded file to an AI assistant, or attach it to a forum post, and ask what is wrong. Say what you did and when, the operator and connection type, and the router.')),
					P(_('It only reads. It never changes a driver setting, never reads the registers or files whose reading clears an alarm, and never collects the GPON serial number (except its maker code), the passwords, the LOID or the encryption keys. Everything is lost when the module loses power: download the report before unplugging it.'))
				])
			]);
		}, this));
	}
});
