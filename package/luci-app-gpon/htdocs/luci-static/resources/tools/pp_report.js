'use strict';
'require baseclass';
'require rpc';
'require request';
'require tools.gpon as gpon';
'require tools.pp_theme as ppt';
'require tools.pp_foreign as ppf';

/*
 * pp_report — "Report to the project": THE report form (TASKS #764 W1274; TASKS #871 W1446 parts LU / LU2: its two model kinds). One
 * home: the PON Logger page draws it as a card, GPON › ONT Profile opens it in a dialog from "Help improve this model" (pp_fidelity).
 *
 *   card(o)    -> node   the form; o = { kind ('bug' | 'suggestion' | 'model_works' | 'model_data'), file (a File for model_data,
 *                        already chosen), device / label (the model in
 *                        force, its name and its words; else read from profile_get), download (the logger report's download, for the
 *                        fallback's step; none: not offered), cls (the page's card class) }
 *   open(o)    the same form in a dialog (o as card's, + opener)
 *   repo()     -> Promise(OWNER/REPO | null)   gh_status's repository (the "How to" pages)
 *   copyButton(text, node, label) -> node   a Copy button (the clipboard where the browser allows it, else node's text selected)
 *   fmtKB(kb)  PURE -> '1.5 MB' | '12 KB' | 'unknown'
 * THE KINDS, each with its own lead. A problem / A suggestion: the words, the line details, the logger report (unchanged). It works on
 *   my line (model_works): one question — is the operator's own ONT this model — and the text it posts shown before sending (gh_preview
 *   of the document `omng agent model_report --original …` prints: omci.agent model_report), led by one plain sentence the page
 *   composes from that document (worksSentence: the page's own — gh_issue posts the document alone); offered only when the document's
 *   ready.ok holds, else why is said. Data from my original ONT (model_data): a file, read HERE (pp_foreign.detect / extract) — what
 *   it recognised and that it goes without serial numbers, passwords and addresses; on Send its messages go to the module in chunks
 *   (luci.gpon foreign_put / foreign_done: the module writes them as an OMCI log and runs the logger's own export without personal
 *   data, then refuses a file that holds this module's own serial number or passwords, in its own words); a file it cannot read can
 *   be sent SEALED (a box, off by default): uploaded (cgi-upload) and encrypted by the module to the project's key (foreign_seal).
 * NOTHING IS SENT — to the module or to GitHub — BEFORE THE AGREEMENT IS TICKED. The agreement is the sentence `gh_issue consent
 * --kind` prints for the kind chosen (luci.gpon gh_consent: what that kind posts), nothing of the page's own; changing the kind
 * clears the tick, and without the module's sentence the box cannot be ticked.
 * The form's own validation (a missing text, file, sealed box, agreement, readiness) is said UNDER ITS CONTROL in the theme's error
 * colour (.ppr-err), never as a page banner.
 * Backends: luci.gpon gh_status / gh_prefill / gh_reachable / gh_consent / gh_preview / gh_login_start / gh_login_poll / gh_logout / gh_send,
 * foreign_put / foreign_done / foreign_seal (part RP), profile_get; omci.agent model_report (part RU).
 */

const callGhStatus = rpc.declare({ object: 'luci.gpon', method: 'gh_status' });
const callGhPrefill = rpc.declare({ object: 'luci.gpon', method: 'gh_prefill' });
const callGhReachable = rpc.declare({ object: 'luci.gpon', method: 'gh_reachable', params: [ 'timeout_s' ] });
const callGhPreview = rpc.declare({ object: 'luci.gpon', method: 'gh_preview',
	params: [ 'kind', 'comment', 'details', 'report', 'device', 'model_report', 'original_is_model', 'session', 'sealed' ] });
const callGhConsent = rpc.declare({ object: 'luci.gpon', method: 'gh_consent', params: [ 'kind' ] });
const callGhLoginStart = rpc.declare({ object: 'luci.gpon', method: 'gh_login_start' });
const callGhLoginPoll = rpc.declare({ object: 'luci.gpon', method: 'gh_login_poll' });
const callGhLogout = rpc.declare({ object: 'luci.gpon', method: 'gh_logout' });
const callGhSend = rpc.declare({ object: 'luci.gpon', method: 'gh_send',
	params: [ 'action', 'kind', 'comment', 'details', 'report', 'consent', 'device', 'model_report', 'original_is_model', 'session', 'sealed' ] });
const callForeignPut = rpc.declare({ object: 'luci.gpon', method: 'foreign_put', params: [ 'id', 'seq', 'frames', 'dir' ] });
const callForeignDone = rpc.declare({ object: 'luci.gpon', method: 'foreign_done', params: [ 'id' ] });
const callForeignSeal = rpc.declare({ object: 'luci.gpon', method: 'foreign_seal' });
const callModelReport = rpc.declare({ object: 'omci.agent', method: 'model_report', params: [ 'args' ] });

const FOREIGN_UPLOAD = '/tmp/omci-ng-foreign.upload';   /* the one file the ACL lets the page write (part RP) */
const CHUNK = 256;                                        /* frames a foreign_put takes */
const SEAL_MAX = 2 * 1024 * 1024;                         /* what gh_issue seal takes */

function selectText(node) {
	const rg = document.createRange();
	rg.selectNodeContents(node);
	const sel = window.getSelection();
	sel.removeAllRanges();
	sel.addRange(rg);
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

function fmtKB(kb) {
	if (kb == null || isNaN(kb))
		return _('unknown');
	return (kb >= 1024) ? '%.1f MB'.format(kb / 1024) : '%d KB'.format(kb);
}

/* the preview's report line: gh_issue's dry run judged the report by its own bytes (r684 part RV1) — what its index says, or why it
   is left out; nothing when the owner did not ask for it */
function reportLine(a, r) {
	if (!a || !a.report)
		return '';
	if (r.report)
		return E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The logger report goes in the secret gist. Its index says: %s.').format(r.report.personal_data || '?') ]);
	return gpon.notice('warn', E('p', {}, [ _('The logger report is left out: %s.').format(r.report_note || _('no reason was given')) ]));
}

function injectStyle() {
	ppt.css('ppr', [
		'.ppr-row { display:block; margin:.3em 0 }',
		'.ppr-field { margin:.5em 0 }',
		'.ppr-pre { white-space:pre-wrap; max-height:22em; overflow:auto }',
		'.ppr-acts { margin:.6em 0 }',
		'.ppr-code { font-size:1.4em; letter-spacing:.1em }',
		/* a form's own validation, under the control it is about, in the theme's error colour (never a page banner) */
		'.ppr-err { color:var(--pp-err-fg, var(--error-color-high, #c62828)); font-size:92%; margin:.2em 0 }',
		'.ppr-err:empty { display:none }'
	]);
}

/* model_report's ready.why (omci-utils-ng ag_model.c: one of three conditions), in the page's words; another text as the module wrote it */
function notReady(why) {
	return { 'the line is not in O5': _('Now: the line is not in operation.'),
		'the line has not been in O5 for an hour yet': _('Now: the line has been in operation for less than an hour.'),
		'no internet service is delivered': _('Now: no internet service is delivered.') }[why] || String(why);
}

/* "It works on my line": the one sentence that leads the document in the preview (W1446 LU2; the page's composer — gh_issue
   posts the document alone, part RP gives no sentence): the model, the services delivered and the hours in service of
   model_report's document, the owner's answer */
function worksSentence(doc, label, ans) {
	const n = (Array.isArray(doc.services) ? doc.services : []).filter(function(x) { return x && x.delivered === 'yes'; }).length;
	const h = (doc.line && typeof doc.line.hours_o5 === 'number') ? doc.line.hours_o5 : 0;
	return _('%s works on this line: %s, %s.').format(label, N_(n, '%d service delivered', '%d services delivered').format(n),
		N_(h, '%d hour in service', '%d hours in service').format(h)) + ' ' +
		_('The operator\'s own ONT is this model: %s.').format({ yes: _('yes'), no: _('no') }[ans] || _('I don\'t know'));
}

/* the form's lead, per kind */
function leadText(k) {
	if (k === 'model_works')
		return _('Tell the project that this ONT model works on this line. The issue is public: it carries the model, the OLT\'s maker, the services and the counts shown below — no serial number, password or address.');
	if (k === 'model_data')
		return _('Send what the original ONT recorded, to improve this model. The module removes serial numbers, passwords and addresses before it is sent.');
	return _('Report a problem or suggest a feature on the project\'s GitHub page. The issue is public; the logger report and the line details go in a secret gist that only someone with its link can open. Personal data stays out.');
}

/* what pp_foreign recognised, in words: the format and its messages */
function recognised(x) {
	const c = x.frames.length + x.cut;
	const what = { pcap: _('Packet capture'), ptin_buga: _('PT Inovação log'), bcm_omcid: _('Broadcom omcid log'),
		omci_trace: _('OMCI recording'), hex: _('OMCI messages in hex') }[x.format] || x.format;
	return N_(c, '%s: %d message', '%s: %d messages').format(what, c);
}

function form(o) {
	injectStyle();
	o = o || {};
	const inp = function(ph) { return E('input', { 'type': 'text', 'class': 'cbi-input-text', 'placeholder': ph, 'maxlength': 80 }); };
	const g = {
		kind: E('select', { 'class': 'cbi-input-select' }, [
			E('option', { 'value': 'bug' }, [ _('A problem') ]), E('option', { 'value': 'suggestion' }, [ _('A suggestion') ]),
			E('option', { 'value': 'model_works', 'disabled': true }, [ _('It works on my line') ]),
			E('option', { 'value': 'model_data', 'disabled': true }, [ _('Data from my original ONT') ]) ]),
		comment: E('textarea', { 'class': 'cbi-input-textarea', 'rows': 5, 'maxlength': 4000, 'style': 'width:100%',
			'placeholder': _('What happens, and what you expected instead.') }),
		country: inp(_('Country')), isp: inp(_('Operator')), ont: inp(_('The operator\'s ONT')), olt: inp(_('OLT maker')),
		report: E('input', { 'type': 'checkbox', 'checked': true }),
		original: E('select', { 'class': 'cbi-input-select' }, [ E('option', { 'value': 'unknown' }, [ _('I don\'t know') ]),
			E('option', { 'value': 'yes' }, [ _('Yes') ]), E('option', { 'value': 'no' }, [ _('No') ]) ]),
		file: E('input', { 'type': 'file' }),
		sealed: E('input', { 'type': 'checkbox' }),
		consent: E('input', { 'type': 'checkbox', 'disabled': true, 'data-agree': '' }), consentText: E('span'),
		acct: E('p', { 'class': 'gpa-small gpa-muted' }),
		works: E('div'), data: E('div'), fileOut: E('div', { 'aria-live': 'polite' }), worksOut: E('div', { 'aria-live': 'polite' }),
		lead: E('p'), out: E('div')
	};
	/* the form's own validation messages, each under its control */
	const err = { comment: null, file: null, seal: null, consent: null, works: null };
	Object.keys(err).forEach(function(k) { err[k] = E('div', { 'class': 'ppr-err', 'data-err': k, 'aria-live': 'assertive' }); });
	const say = function(k, text) { ppt.content(err[k], text || ''); return false; };
	const quiet = function() { Object.keys(err).forEach(function(k) { say(k, ''); }); };
	const st = { device: o.device || null, label: o.label || null, doc: null, x: null, bytes: null, name: null };
	const row = function(box, text) { return E('label', { 'class': 'ppr-row' }, [ box, ' ', text ]); };
	const words = E('div', {}, [ E('div', { 'class': 'ppr-field' }, [ g.comment, err.comment ]),
		gpon.details(_('Line details (optional)'), [
			E('p', { 'class': 'gpa-small gpa-muted' }, [ _('They help find similar lines; leave a field empty if unsure. They go in the secret gist, never in the public issue.') ]),
			g.country, ' ', g.isp, ' ', g.ont, ' ', g.olt ]),
		row(g.report, _('Attach the logger report (personal data removed)')) ]);
	ppt.content(g.works, [ E('label', { 'class': 'ppr-row' }, [ _('Is the operator\'s own ONT this model?'), ' ', g.original ]), g.worksOut, err.works ]);
	ppt.content(g.data, [ E('div', { 'class': 'ppr-field' }, [ g.file, err.file ]), g.fileOut ]);
	const sealRow = row(g.sealed, _('Send it sealed'));

	const kind = function() { return g.kind.value; };
	const show = function() {
		const k = kind(), model = (k === 'model_works' || k === 'model_data');
		words.style.display = model ? 'none' : '';
		g.works.style.display = (k === 'model_works') ? '' : 'none';
		g.data.style.display = (k === 'model_data') ? '' : 'none';
		ppt.content(g.lead, leadText(k));
		ppt.content(g.out, '');
		quiet();
		agreement(k);
		if (k === 'model_works')
			works();
	};
	/* the agreement: the module's sentence for this kind (gh_issue consent --kind), re-asked and un-ticked at every kind change */
	const agreement = function(k) {
		g.consent.checked = false;
		g.consent.disabled = true;
		ppt.content(g.consentText, '');
		return L.resolveDefault(callGhConsent(k), null).then(function(r) {
			if (kind() !== k)
				return;
			const t = (r && r.ok && r.text) ? String(r.text) : '';
			if (!t)
				return say('consent', _('The module did not give the agreement for this report: %s').format((r && (r.error || r.code)) || _('unknown error')));
			ppt.content(g.consentText, t.charAt(0).toUpperCase() + t.slice(1) + '.');
			g.consent.disabled = false;
		});
	};
	g.kind.addEventListener('change', function() { g.report.checked = (this.value === 'bug'); show(); });
	g.original.addEventListener('change', function() { works(); });
	g.file.addEventListener('change', function() { readFile(); });
	g.comment.addEventListener('input', function() { say('comment', ''); });
	g.sealed.addEventListener('change', function() { say('seal', ''); });
	g.consent.addEventListener('change', function() { say('consent', ''); });

	/* the model in force (the model kinds' device): given by the page, else profile_get's persona */
	const device = function() {
		if (st.device)
			return Promise.resolve(st.device);
		return gpon.profileGet(null).then(function(r) {
			const pe = r && r.persona;
			st.device = (pe && pe.name && pe.name !== 'generic') ? String(pe.name) : null;
			st.label = st.label || (st.device ? String(pe.label || pe.oem || pe.name) : null);
			return st.device;
		});
	};
	device().then(function(d) {
		g.kind.querySelectorAll('option[value^="model_"]').forEach(function(op) { op.disabled = !d; });
		if (o.kind && (d || (o.kind !== 'model_works' && o.kind !== 'model_data')))
			g.kind.value = o.kind;
		show();
		/* (a file already read by the page — the profile editor's door 1: the same file, read again here) */
		if (o.file && g.kind.value === 'model_data')
			readFile(o.file);
	});

	/* It works on my line: the document the module would post (omci.agent model_report), its readiness, and the text shown */
	const works = function() {
		const ans = g.original.value;
		ppt.content(g.worksOut, E('p', { 'class': 'spinning' }, [ _('Reading what the module would send…') ]));
		return L.resolveDefault(callModelReport([ '--original', ans ]), null).then(function(doc) {
			if (kind() !== 'model_works' || g.original.value !== ans)
				return;
			/* (the document as `omng agent model_report --json` prints it: rpcd's exit code `rc` is not part of it) */
			st.doc = (doc && typeof doc === 'object' && doc.ready && typeof doc.ready === 'object') ? Object.assign({}, doc) : null;
			if (!st.doc)
				return ppt.content(g.worksOut, gpon.notice('warn', E('p', {}, [ _('The module could not make the report.') ])));
			delete st.doc.rc;
			if (st.doc.ready.ok !== true)
				return ppt.content(g.worksOut, gpon.notice('info', [ E('p', {}, [ _('It can be sent once the line has been in operation for an hour with an internet service delivered.') ]),
					st.doc.ready.why ? E('p', { 'class': 'gpa-small' }, [ notReady(st.doc.ready.why) ]) : '' ]));
			return preview(g.worksOut);
		});
	};

	/* Data from my original ONT: the file read here */
	const readFile = function(f0) {
		const f = f0 || (g.file.files && g.file.files[0]);
		st.x = null; st.bytes = null; st.name = null; g.sealed.checked = false;
		ppt.content(g.out, '');   /* (a result or preview of another file is not this one's) */
		say('file', ''); say('seal', '');
		if (!f)
			return ppt.content(g.fileOut, '');
		const rd = new FileReader();
		rd.onload = function() {
			st.bytes = new Uint8Array(rd.result);
			st.name = f.name;
			st.x = ppf.extract(st.bytes);
			if (st.x.format)
				return ppt.content(g.fileOut, [ E('p', {}, [ recognised(st.x) ]),
					E('p', { 'class': 'gpa-small gpa-muted' }, [ _('It is sent without serial numbers, passwords and addresses.') ]),
					st.x.cut ? E('p', { 'class': 'gpa-small gpa-muted' }, [ N_(st.x.cut, 'The last %d message is not sent: the module takes at most %d.',
						'The last %d messages are not sent: the module takes at most %d.').format(st.x.cut, ppf.MAX_FRAMES) ]) : '' ]);
			ppt.content(g.fileOut, [ E('p', {}, [ _('The module could not read this file. It can be sent sealed: only the project can open it.') ]) ].concat(
				st.bytes.length > SEAL_MAX ? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('This file is too large to be sealed (at most 2 MB).') ]) : [ sealRow, err.seal ]));
		};
		rd.readAsArrayBuffer(f);
	};

	const args = function() {
		const v = function(n) { return String(n.value || '').trim(); }, k = kind();
		if (k === 'model_works')
			return { kind: k, comment: '', device: st.device, original_is_model: g.original.value, model_report: st.doc };
		if (k === 'model_data')
			return { kind: k, comment: '', device: st.device, session: !!(st.x && st.x.format), sealed: !!(st.x && !st.x.format && g.sealed.checked) };
		return { kind: k, comment: v(g.comment), report: !!g.report.checked,
			details: { country: v(g.country), isp: v(g.isp), ont: v(g.ont), olt_maker: v(g.olt) } };
	};
	/* (each call spelled out with its arguments in the declaration's order: gate_rpc_args checks them at the call site) */
	const callPreview = function(a) {
		return L.resolveDefault(callGhPreview(a.kind, a.comment, a.details, a.report, a.device, a.model_report, a.original_is_model,
			a.session, a.sealed), null);
	};
	const callSend = function(action, a, consent) {
		return L.resolveDefault(callGhSend(action, a.kind, a.comment, a.details, a.report, consent, a.device, a.model_report,
			a.original_is_model, a.session, a.sealed), null);
	};

	const account = function() {
		return L.resolveDefault(callGhStatus(), {}).then(function(s) {
			if (!s || !s.logged_in)
				return ppt.content(g.acct, '');
			ppt.content(g.acct, [ _('Signed in to GitHub as %s.').format(s.account || '?'), ' ',
				E('a', { 'href': '#', 'click': function(ev) { ev.preventDefault(); return logout(); } }, [ _('Sign out') ]) ]);
		});
	};
	const logout = function() {
		return L.resolveDefault(callGhLogout(), {}).then(function(r) {
			ppt.content(g.out, gpon.notice('info', E('p', {}, [ _('Signed out on this module. To remove its access on GitHub too, open '),
				E('a', { 'href': (r && r.revoke_url) || 'https://github.com/settings/applications', 'target': '_blank', 'rel': 'noopener' }, [ _('GitHub\'s authorised applications') ]), '.' ])));
			return account();
		});
	};

	const preview = function(into) {
		const a = args(), out = into || g.out;
		if (a.kind !== 'model_works' && a.kind !== 'model_data' && !a.comment) return say('comment', _('Write what happens first.'));
		return callPreview(a).then(function(r) {
			if (!r || !r.ok)
				return ppt.content(out, gpon.notice('warn', E('p', {}, [ _('The preview failed: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
			ppt.content(out, [ (a.kind === 'model_works' && st.doc) ? E('p', { 'data-sentence': '' }, [ worksSentence(st.doc, st.label || st.device, a.original_is_model) ]) : '',
				E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The public issue:') ]),
				E('pre', { 'class': 'ppr-pre' }, [ (r.title || '') + '\n\n' + (r.body || '') ]),
				r.gist ? E('p', { 'class': 'gpa-small gpa-muted' }, [ _('The secret gist: %d files, %s.').format((r.gist.files || []).length, fmtKB(Math.ceil((r.gist.bytes || 0) / 1024))) ]) : '',
				reportLine(a, r) ]);
		});
	};

	/* model_data: the file's messages to the module (in order, a chunk per run of one direction), then its export; or the file
	   uploaded and sealed. -> Promise(true: ready to send | false: said why) */
	const prepare = function(a) {
		if (a.kind !== 'model_data')
			return Promise.resolve(true);
		if (a.session) {
			const id = 'p' + Date.now().toString(36), runs = [];
			st.x.frames.forEach(function(h, i) {
				const d = st.x.dirs[i] || null, last = runs[runs.length - 1];
				if (last && last.dir === d && last.frames.length < CHUNK) last.frames.push(h);
				else runs.push({ dir: d, frames: [ h ] });
			});
			ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Handing the messages to the module…') ]));
			let p = Promise.resolve({ ok: true });
			runs.forEach(function(r, seq) {
				p = p.then(function(prev) {
					return (prev && prev.ok) ? L.resolveDefault(callForeignPut(id, seq, r.frames, r.dir), null) : prev;
				});
			});
			return p.then(function(r) {
				return (r && r.ok) ? L.resolveDefault(callForeignDone(id), null) : r;
			}).then(function(r) {
				if (r && r.ok)
					return true;
				ppt.content(g.out, gpon.notice('err', E('p', {}, [ _('The module did not take the file: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
				return false;
			});
		}
		ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Sealing the file on the module…') ]));
		const fd = new FormData();
		fd.append('sessionid', rpc.getSessionID());
		fd.append('filename', FOREIGN_UPLOAD);
		fd.append('filedata', new Blob([ st.bytes ]), st.name || 'file');
		return request.post(L.env.cgi_base + '/cgi-upload', fd).then(function() {
			return L.resolveDefault(callForeignSeal(), null);
		}, function() { return null; }).then(function(r) {
			if (r && r.ok)
				return true;
			ppt.content(g.out, gpon.notice('err', E('p', {}, [ _('The module could not seal the file: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
			return false;
		});
	};

	const send = function() {
		const a = args();
		quiet();
		/* every check of the form says its word under its control, all at once (nothing is sent while one holds) */
		let bad = false;
		if (a.kind !== 'model_works' && a.kind !== 'model_data' && !a.comment) bad = !say('comment', _('Write what happens first.'));
		if (a.kind === 'model_works' && !(st.doc && st.doc.ready && st.doc.ready.ok === true))
			bad = !say('works', _('It can be sent once the line has been in operation for an hour with an internet service delivered.'));
		if (a.kind === 'model_data' && !st.x) bad = !say('file', _('Choose a file first.'));
		if (a.kind === 'model_data' && st.x && !st.x.format && !a.sealed)
			bad = !say('seal', _('Tick "Send it sealed" to send a file the module cannot read.'));
		if (!g.consent.checked) bad = !say('consent', _('Tick the agreement to publish first.'));
		if (bad)
			return;
		return prepare(a).then(function(ok) {
			if (!ok)
				return;
			ppt.content(g.out, E('p', { 'class': 'spinning' }, [ _('Checking whether the module reaches GitHub…') ]));
			return L.resolveDefault(callGhReachable(6), {}).then(function(re) {
				if (!re || !re.reachable)
					return job('fallback', a, re || {});
				return L.resolveDefault(callGhStatus(), {}).then(function(s) {
					return (s && s.logged_in) ? job('submit', a) : login(a);
				});
			});
		});
	};

	const login = function(a) {
		return L.resolveDefault(callGhLoginStart(), {}).then(function(r) {
			if (!r || r.code !== 'login-pending')
				return ppt.content(g.out, gpon.notice('err', E('p', {}, [ _('GitHub sign-in could not start: %s').format((r && (r.error || r.code)) || _('unknown error')) ])));
			const code = E('code', { 'class': 'ppr-code' }, [ r.user_code ]);
			ppt.content(g.out, gpon.notice('info', [ E('p', {}, [ _('Sign in to GitHub once so the module can post under that account: open '),
				E('a', { 'href': r.verification_uri, 'target': '_blank', 'rel': 'noopener' }, [ r.verification_uri ]), _(' and enter this code:') ]),
				E('p', {}, [ code, ' ', copyButton(r.user_code, code) ]),
				E('p', { 'class': 'gpa-small gpa-muted spinning' }, [ _('Waiting for GitHub…') ]) ]));
			const until = Date.now() + (r.expires_in_s || 900) * 1000;
			const step = function(wait) {
				window.setTimeout(function() {
					L.resolveDefault(callGhLoginPoll(), {}).then(function(p) {
						if (p && p.code === 'logged-in') { account(); return job('submit', a); }
						if (p && p.code === 'login-pending' && Date.now() < until) return step(p.wait_s || p.interval_s || 5);
						ppt.content(g.out, gpon.notice('warn', E('p', {}, [ (p && p.code === 'login-denied') ? _('GitHub sign-in was declined.') : _('GitHub sign-in expired. Press Send to try again.') ])));
					});
				}, Math.max(1, wait) * 1000);
			};
			step(r.wait_s || r.interval_s || 5);
		});
	};

	const job = function(action, a, re) {
		ppt.content(g.out, E('p', { 'class': 'spinning' }, [ action === 'submit' ? _('Sending to GitHub…') : _('Preparing the report…') ]));
		return callSend(action, a, true).then(function(r) {
			/* gh_issue refuses at once (W1281): not-logged-in (sign in, then send), busy (another send of this module, e.g. the
			   agent's), consent-missing / bad-input / not-configured */
			if (r && r.code === 'not-logged-in')
				return login(a);
			if (!r || !r.ok)
				return ppt.content(g.out, gpon.notice('err', E('p', {}, [ (r && r.code === 'busy') ? _('Another report from this module is being sent. Wait a moment, then press Send again.')
					: (r && r.error) || _('The module could not start the send.') ])));
			const wait = function() {
				return L.resolveDefault(callGhStatus(), {}).then(function(s) {
					const j = (s && s.job) || {};
					if (j.running) return new Promise(function(ok) { window.setTimeout(ok, 2000); }).then(wait);
					return result(action, j.result || {}, re, a);
				});
			};
			return wait();
		});
	};

	const result = function(action, r, re, a) {
		const out = g.out, link = function(u, t) { return E('a', { 'href': u, 'target': '_blank', 'rel': 'noopener' }, [ t ]); };
		/* the owner asked for the report and gh_issue left it out (its own judgement of the archive's bytes): said, with its reason */
		const leftOut = !!(a && a.report && !r.report);
		if (r.code === 'stopped')
			return ppt.content(out, gpon.notice('warn', E('p', {}, [ _('The send stopped before it finished. Press Send to try again.') ])));
		if (action === 'submit') {
			if (r.code === 'posted' || r.code === 'already-posted')
				return ppt.content(out, gpon.notice(r.code === 'posted' && leftOut ? 'warn' : 'ok', E('p', {}, [ r.code !== 'posted' ? _('This was already sent a moment ago. ')
					: leftOut ? _('Sent without the logger\'s report: %s. ').format(r.report_note || _('no reason was given')) : _('Sent. Thank you. '),
					r.issue ? link(r.issue.url, _('Issue #%d').format(r.issue.number)) : '',
					r.gist ? [ ' · ', link(r.gist.url, _('secret gist')) ] : '' ])));
			if (r.code === 'login-expired') { account(); return ppt.content(out, gpon.notice('warn', E('p', {}, [ _('The GitHub sign-in is no longer valid. Press Send to sign in again.') ]))); }
			return ppt.content(out, gpon.notice('err', E('p', {}, [ _('GitHub did not accept it: %s').format(r.error || r.code || _('unknown error')) ])));
		}
		if (r.code !== 'fallback')
			return ppt.content(out, gpon.notice('err', E('p', {}, [ _('The report could not be prepared: %s').format(r.error || r.code || _('unknown error')) ])));
		const det = E('pre', { 'class': 'ppr-pre' }, [ r.details_text || '' ]);
		/* the download re-reads the report file when clicked: while the logger records WITH consent (its status, not the setting) that
		   file includes personal data, and the owner is told before he attaches it to a public issue */
		return L.resolveDefault(gpon.callLoggerStatus(), {}).then(function(ls) {
			const personal = !!(ls && ls.status && +ls.status.personal === 1);
			ppt.content(out, gpon.notice('info', [
				E('p', {}, [ _('The module cannot reach GitHub itself'), (re && re.why) ? ' (' + re.why + ')' : '', _('. Finish in this browser, signed in to GitHub:') ]),
				E('ol', {}, [
					E('li', {}, [ link(r.new_issue_url, _('Open the new issue on GitHub')), r.body_cut ? ' ' + _('(the text was shortened to fit: paste the rest there)') : '' ]),
					(r.report && typeof o.download === 'function') ? E('li', {}, [ E('a', { 'href': '#', 'click': function(ev) { ev.preventDefault(); return o.download(false); } }, [ _('Download the report') ]), _(' and drag it into the issue.'),
						personal ? ' ' + _('This file includes personal data (the logger records with "Include personal data" on): do not post it publicly.') : '' ])
						: leftOut ? E('li', {}, [ _('The logger report is left out: %s.').format(r.report_note || _('no reason was given')) ]) : '',
					(r.details_text || '').trim() ? E('li', {}, [ _('Optional: paste the line details into a secret gist at '), link(r.gist_new_url || 'https://gist.github.com/', 'gist.github.com'), _(' and add its link to the issue.'), det, copyButton(r.details_text, det) ]) : ''
				]) ]));
		});
	};

	L.resolveDefault(callGhPrefill(), {}).then(function(p) {
		if (p && p.ont && !g.ont.value) g.ont.value = String(p.ont);
		if (p && p.olt_maker && !g.olt.value) g.olt.value = String(p.olt_maker);
	});
	account();
	ppt.content(g.lead, leadText(g.kind.value));
	const kids = [
		g.lead,
		g.kind, words, g.works, g.data,
		row(g.consent, g.consentText), err.consent,
		E('div', { 'class': 'ppr-acts' }, [
			E('button', { 'class': 'btn cbi-button', 'click': function() { return preview(); } }, [ _('Preview') ]), ' ',
			E('button', { 'class': 'btn cbi-button-action', 'click': function() { return send(); } }, [ _('Send') ]) ]),
		g.acct, g.out
	];
	if (o.bare)   /* (in a dialog: its title is the card's) */
		return E('div', { 'data-report-form': '' }, kids);
	return E('section', { 'class': 'gpa-card gpa-s-info' + (o.cls ? ' ' + o.cls : ''), 'data-report-form': '' }, [
		E('div', { 'class': 'gpa-card-head' }, [ gpon.icon('talk', 22), E('h3', { 'class': 'gpa-card-title' }, [ _('Report to the project') ]) ]) ].concat(kids));
}

function open(o) {
	o = o || {};
	return gpon.dialog({ title: _('Report to the project'), wide: true, opener: o.opener || null, body: [ form(Object.assign({}, o, { bare: true })) ],
		actions: [ { label: _('Close'), cancel: true } ] });
}

/* the project's repository OWNER/REPO (gh_status: the "How to" pages of pp_fidelity's asks) -> Promise(string | null) */
function repo() {
	return L.resolveDefault(callGhStatus(), null).then(function(s) {
		return (s && typeof s.repo === 'string' && /^[\w.-]+\/[\w.-]+$/.test(s.repo)) ? s.repo : null;
	});
}

return baseclass.extend({
	card: form,
	open: open,
	repo: repo,
	copyButton: copyButton,
	fmtKB: fmtKB
});
