'use strict';
'require baseclass';
'require rpc';
'require fs';
'require tools.gpon as gpon';
'require tools.pp_metrics as ppm';
'require tools.pp_theme as ppt';

/*
 * Peter-Pon live pages — the building blocks the three phase-3 pages share (TASKS #498; DESIGN_LIVE_PAGES_498.md §14.3-§14.5):
 * Status → Under the hood (view/gpon/hood.js), Realtime (view/gpon/realtime.js), System → About (view/gpon/about.js).
 *
 *   livePill(P)                 -> { node, update() }   "Live · every 1 s" / "Paused" / "Waiting for data" / "No sampler": a button that
 *                                                      pauses and resumes the page's poller (tools.pp_live)
 *   chipBar(items, o)           -> { node, select(id) } a sticky row of section chips [{ id, label, icon }] that scrolls sideways on a phone;
 *                                                      a click scrolls to section #ppg-<id>; the chip of the section in view is marked
 *                                                      (aria-current) and scrolled into the bar's view
 *   section(o)                  -> node   a card: { id, icon, title, lead, rt: [ids] ("Open in Realtime"), actions: [nodes] (at the
 *                                                      header's right: "+ Add"), body: [nodes] }
 *   split(main, aside, o)       -> node   two columns (aside sticky) while the container is at least 60em wide, else one column with
 *                                                      the aside after main's child o.asideAfter (W1234; the ONT Profile page)
 *   kvDiff(rows)                -> node   kv's table comparing two states: [ label, now, then, tip? ] — "now → then" + the word "changes"
 *   folds(key, bar, sections)   -> { isFolded(id), onChange(fn) }   every section card gets a fold button in its header: a folded
 *                                                      card shows its header only (and how many readings in it are out of range),
 *                                                      its chip is dimmed (a click unfolds it), "Show all" ends the bar while one
 *                                                      is folded; the set is remembered per browser (store(key))
 *   kv(rows)                    -> node   a static details table: [ label, value (text | node | null = '—'), tip? ]
 *   barList({ live, rows: [{ id, label, sub? }], empty? }) -> { node, update() }   live horizontal bars, widths relative to the largest
 *   dbmWindow({ live, id })     -> { node, update() }   a dBm reading on the ITU-T class B+ window (−28 … −8 dBm) with its zones
 *   stack({ parts: [{ label, raw, colour }], total, fmt: id }) -> node   one stacked bar + legend (memory, the buffer pool)
 *   realtimeLink(ids, label?)   -> <a>    (this file's own: the live pill uses it) to the Realtime page (Status → Realtime Graphs, #531) with these metrics on its Custom board
 *   realtimePath()              -> Promise<'admin/status/realtime'>
 *   callSoftware                the rpcd method these pages add (luci.gpon software_get)
 *   store(key, value?)          -> the value   localStorage wrapped in try/catch (a browser that refuses storage reads null, writes nothing)
 *   readJson(path)              -> Promise<object | null>   fs.read + JSON.parse, null on any error (events.json, sfp_i2c.json)
 * Colours: every CSS colour goes through bootstrap's tokens (with the theme adapter's --pp-* text-safe ones first); canvases and SVG
 * take tools.pp_theme.tokens().
 * ⚠ LIMITATIONS: the chip bar marks the section whose top is nearest the top third of the window, so two short sections in view mark
 *   the upper one.
 */

const callSoftware = rpc.declare({ object: 'luci.gpon', method: 'software_get' });

const STORE_PREFIX = 'peterpon.';

function injectStyle() {
	ppt.css('pp_pages', [
		'.ppg-pill { display:inline-flex; align-items:center; gap:.45em; font:inherit; font-size:12.5px; font-weight:600; line-height:1.2; ' +
			'padding:.35em .8em .35em .6em; margin:0; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); cursor:pointer; color:inherit; background:transparent; min-height:0; height:auto; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); box-shadow:none; text-transform:none; letter-spacing:normal; white-space:nowrap }',
		'.ppg-pill:focus-visible, .ppg-chip:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.ppg-pill i { width:9px; height:9px; border-radius:50%; flex:none; background:var(--text-color-low, #9aa0a6) }',
		'.ppg-pill.live i { background:var(--success-color-high, #2e7d32); box-shadow:0 0 0 3px color-mix(in srgb, var(--success-color-high, #2e7d32) 22%, transparent); ' +
			'animation:ppg-beat 2s ease-in-out infinite }',
		'.ppg-pill.paused i { background:var(--warn-color-high, #ef6c00) } .ppg-pill.down i { background:var(--error-color-high, #c62828) }',
		'@keyframes ppg-beat { 0%, 100% { opacity:1 } 50% { opacity:.35 } }',
		'.ppg-bar { position:sticky; top:0; z-index:20; display:flex; gap:.4em; overflow-x:auto; overscroll-behavior-x:contain; scrollbar-width:thin; ' +
			'padding:.55em .1em; margin:0 0 1.1em; background:var(--pp-bg, var(--background-color-high, #fff)); ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		/* #531 (Daniil's r604 screenshot: a horizontal scrollbar under the top bar): in footstrap's top-bar layout the DOCUMENT scrolls
		   under the theme's own sticky bar, so this bar stuck at 0 slid BEHIND it and only its scrollbar showed. It sticks below the
		   theme's bar there (the height footstrap publishes, as its own table headings do) */
		':root[data-layout="top"] .ppg-bar, :root[data-narrow] .ppg-bar { top:var(--fs-bar-live, var(--fs-bar-h, 0px)) }',
		'.ppg-chip { display:inline-flex; align-items:center; gap:.4em; flex:none; font:inherit; font-size:13px; line-height:1.2; padding:.4em .8em .4em .6em; margin:0; ' +
			'border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); cursor:pointer; color:inherit; background:transparent; min-height:0; height:auto; white-space:nowrap; box-shadow:none; ' +
			'text-transform:none; letter-spacing:normal; border:1px solid var(--border-color-medium, rgba(127,127,127,.35)) }',
		'.ppg-chip .gpa-icon { width:15px; height:15px; opacity:.8 }',
		'.ppg-chip[aria-current="true"] { background:var(--primary-color-high, #1976d2); color:var(--on-primary-color, #fff); border-color:transparent; font-weight:600 }',
		'.ppg-chip[aria-current="true"] .gpa-icon { opacity:1 }',
		'.ppg-sec { position:relative; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); padding:1.1em 1.25em 1em; margin:0 0 1.4em; min-width:0; box-sizing:border-box; scroll-margin-top:4.2em; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); background:var(--background-color-high, transparent); ' +
			'box-shadow:0 1px 2px rgba(0,0,0,.04), 0 6px 22px rgba(0,0,0,.04) }',
		'.ppg-sec-h { display:flex; flex-wrap:wrap; align-items:center; gap:.5em .8em; margin:0 0 .35em }',
		'.ppg-sec-h h3 { display:flex; align-items:center; gap:.5em; margin:0; padding:0; font-size:1.25em; font-weight:650; line-height:1.3; flex:1 1 12em; ' +
			'border:0; background:none }',
		'.ppg-sec-h h3 .gpa-icon { color:var(--primary-color-high, #1976d2); flex:none }',
		/* folds(): the button, the folded card, the out-of-range count, the dimmed chip, "Show all" */
		'.ppg-fold { flex:none; display:inline-flex; align-items:center; justify-content:center; width:2em; height:2em; margin:0; padding:0; ' +
		'border:1px solid var(--border-color-medium, rgba(0,0,0,.2)); border-radius:50%; background:transparent; color:inherit; cursor:pointer }',
		'.ppg-fold::before { content:""; width:.45em; height:.45em; border-right:2px solid currentColor; border-bottom:2px solid currentColor; ' +
		'transform:translateY(-.12em) rotate(45deg); transition:transform .15s }',
		'.ppg-folded .ppg-fold::before { transform:translateX(-.1em) rotate(-45deg) }',
		'.ppg-fold:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.ppg-sec.ppg-folded { padding-bottom:.7em }',
		'.ppg-sec.ppg-folded > :not(.ppg-sec-h) { display:none !important }',
		'.ppg-sec.ppg-folded > .ppg-sec-h { margin:0 }',
		'.ppg-fold-alert { flex:none; font-size:13px; font-weight:600; padding:.15em .6em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); ' +
		'color:var(--pp-warn-text, var(--warn-color-high, #b45309)); border:1px solid currentColor }',
		'.ppg-chip.ppg-chip-folded { opacity:.55; text-decoration:line-through; text-decoration-thickness:1px }',
		'.ppg-chip.ppg-chip-all { font-weight:600 }',
		'.ppg-rt { display:inline-flex; align-items:center; gap:.35em; font-size:12.5px; font-weight:600; text-decoration:none; white-space:nowrap; ' +
			'padding:.3em .7em; border-radius:calc(var(--fs-radius-base, 12px) * 8 / 12); border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); color:inherit }',
		'.ppg-rt:hover { border-color:var(--primary-color-high, #1976d2) } .ppg-rt .gpa-icon { width:14px; height:14px }',
		'.ppg-lead { margin:0 0 1em; line-height:1.5; max-width:62em; color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppg-grid { display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 290px), 1fr)); gap:1em 1.4em; margin:0 0 1em; align-items:start }',
		'.ppg-box { min-width:0 } .ppg-box > h4 { margin:0 0 .5em; font-size:.98em; font-weight:650; color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppg-kv { width:100%; border-collapse:collapse; font-size:13.5px; margin:0 } .ppg-kv td { padding:.42em .6em .42em 0; vertical-align:top; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); overflow-wrap:anywhere }',
		'.ppg-kv td:first-child { width:42%; color:var(--pp-muted-fg, #5f6b7a) } .ppg-kv td:last-child { font-variant-numeric:tabular-nums }',
		'.ppg-kv tr:last-child td { border-bottom:0 } .ppg-sec .ppg-kv { margin-bottom:.4em }',
		'.ppg-kv .gpon-tip { vertical-align:middle }',
		'.ppg-bl { display:flex; flex-direction:column; gap:.35em; font-size:13px }',
		'.ppg-bl-r { display:grid; grid-template-columns:minmax(0, 12.5em) minmax(0, 1fr) minmax(4.8em, auto); gap:.6em; align-items:center }',
		'.ppg-bl-l { overflow:hidden; text-overflow:ellipsis; white-space:nowrap } .ppg-bl-l small { color:var(--pp-muted-fg, #5f6b7a); margin-left:.3em }',
		'.ppg-bl-t { height:9px; border-radius:calc(var(--fs-radius-base, 12px) * 5 / 12); background:color-mix(in srgb, currentColor 8%, transparent); overflow:hidden }',
		'.ppg-bl-f { height:100%; width:0; border-radius:calc(var(--fs-radius-base, 12px) * 5 / 12); transition:width .5s cubic-bezier(.2,.8,.2,1) }',
		'.ppg-bl-v { text-align:right; font-variant-numeric:tabular-nums; white-space:nowrap; font-weight:600 }',
		'.ppg-empty { font-size:13px; color:var(--pp-muted-fg, #5f6b7a); margin:.2em 0 }',
		'.ppg-dw { position:relative; height:48px; margin:.3em 0 .2em }',
		'.ppg-dw-t { position:absolute; left:0; right:0; top:10px; height:10px; border-radius:calc(var(--fs-radius-base, 12px) * 5 / 12); overflow:hidden; background:color-mix(in srgb, currentColor 8%, transparent) }',
		'.ppg-dw-z { position:absolute; top:0; bottom:0 }',
		'.ppg-dw-m { position:absolute; top:4px; width:6px; height:22px; margin-left:-3px; border-radius:calc(var(--fs-radius-base, 12px) * 3 / 12); background:currentColor; ' +
			'box-shadow:0 0 0 2px var(--background-color-high, #fff); transition:left .6s cubic-bezier(.2,.8,.2,1) }',
		'.ppg-dw-m[hidden] { display:none }',
		'.ppg-dw-k { position:absolute; top:31px; font-size:11px; color:var(--pp-muted-fg, #5f6b7a); transform:translateX(-50%); white-space:nowrap; font-variant-numeric:tabular-nums }',
		'.ppg-dw-v { font-size:1.6em; font-weight:650; font-variant-numeric:tabular-nums; line-height:1.2 }',
		'.ppg-stack { display:flex; height:16px; border-radius:calc(var(--fs-radius-base, 12px) * 8 / 12); overflow:hidden; margin:.3em 0 .55em; background:color-mix(in srgb, currentColor 8%, transparent) }',
		'.ppg-stack span { height:100%; min-width:0; transition:width .5s cubic-bezier(.2,.8,.2,1) }',
		'.ppg-legend { display:flex; flex-wrap:wrap; gap:.3em 1.1em; font-size:12.5px }',
		'.ppg-legend span { display:inline-flex; align-items:center; gap:.4em; font-variant-numeric:tabular-nums; min-width:0 }',
		'.ppg-legend i { width:10px; height:10px; border-radius:calc(var(--fs-radius-base, 12px) * 3 / 12); flex:none }',
		'.ppg-note { font-size:12.5px; line-height:1.45; color:var(--pp-muted-fg, #5f6b7a); margin:.4em 0 0 }',
		'.ppg-tag { display:inline-block; font-size:11.5px; font-weight:600; line-height:1.3; padding:.1em .55em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); white-space:nowrap; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); color:var(--pp-muted-fg, #5f6b7a) }',
		'.ppg-tag.ok { color:var(--pp-ok-fg, var(--success-color-high, #2e7d32)); border-color:currentColor }',
		'.ppg-tag.warn { color:var(--pp-warn-fg, #b45309); border-color:currentColor }',
		'.ppg-tag.err { color:var(--pp-err-fg, var(--error-color-high, #c62828)); border-color:currentColor }',
		/* W1234: a section header's actions, split(), kvDiff() */
		'.ppg-sec-acts { display:flex; flex-wrap:wrap; gap:.4em; align-items:center; margin-left:auto }',
		'.ppg-split { container-type:inline-size; container-name:ppg-split }',
		'.ppg-split-in { display:flex; flex-direction:column }',
		'.ppg-split-main { display:contents } .ppg-split-main > [data-ppg-late] { order:2 } .ppg-split-aside { order:1; min-width:0 }',
		'@container ppg-split (min-width: 60em) { .ppg-split-in { display:grid; grid-template-columns:minmax(0, 1fr) minmax(17em, 23em); ' +
			'column-gap:1.4em; align-items:start } .ppg-split-main { display:block; min-width:0 } ' +
			'.ppg-split-aside { position:sticky; top:4.2em; max-height:calc(100vh - 5em); overflow-y:auto; order:0 } }',
		/* (footstrap's top-bar layout scrolls the document under its own sticky bar, as the section bar's rule above says) */
		'@container ppg-split (min-width: 60em) { :root[data-layout="top"] .ppg-split-aside, :root[data-narrow] .ppg-split-aside { ' +
			'top:calc(var(--fs-bar-live, var(--fs-bar-h, 0px)) + 4.2em); max-height:calc(100vh - var(--fs-bar-live, var(--fs-bar-h, 0px)) - 5em) } }',
		'.ppg-kvd .ppg-was { text-decoration:line-through; text-decoration-thickness:1px }',
		'.ppg-kvd .ppg-tag { margin-left:.2em }',
		'@media (prefers-reduced-motion: reduce) { .ppg-pill.live i { animation:none } .ppg-bl-f, .ppg-dw-m, .ppg-stack span { transition:none } }',
		'@media (max-width: 600px) { .ppg-sec { padding:.9em .8em .8em; border-radius:calc(var(--fs-radius-base, 12px) * 14 / 12) } .ppg-bl-r { grid-template-columns:minmax(0, 7em) minmax(0, 1fr) auto } ' +
			'.ppg-kv td:first-child { width:46% } }'
	]);
}

/* ---------------------------------------------------------------- small helpers */
function store(key, value) {
	try {
		if (arguments.length > 1) {
			window.localStorage.setItem(STORE_PREFIX + key, JSON.stringify(value));
			return value;
		}
		const v = window.localStorage.getItem(STORE_PREFIX + key);
		return v === null ? null : JSON.parse(v);
	}
	catch (e) {
		return null;                                    /* storage refused (private mode, a policy) or a foreign value */
	}
}

function readJson(path) {
	return L.resolveDefault(fs.read(path), null).then(function(t) {
		if (!t)
			return null;
		try {
			const d = JSON.parse(t);
			return (d && typeof d === 'object') ? d : null;
		}
		catch (e) {
			return null;
		}
	});
}

/* #531 (user, 2026-10-03): Peter-Pon's Realtime IS Status → Realtime Graphs (menu.d/luci-peterpon-realtime.json, shipped); the
   GPON → Realtime entry and the About page's takeover switch are gone */
const RT_PATH = 'admin/status/realtime';

function realtimePath() {
	return Promise.resolve(RT_PATH);
}

function realtimeLink(ids, label) {
	injectStyle();
	const q = (ids && ids.length) ? '#m=' + ids.join(',') : '';
	return E('a', { 'class': 'ppg-rt', 'href': L.url(RT_PATH) + q }, [ gpon.icon('traffic', 14), label || _('Open in Realtime') ]);
}

/* ---------------------------------------------------------------- the live pill */
function livePill(P) {
	injectStyle();
	const dot = E('i', { 'aria-hidden': 'true' });
	const txt = E('span', {}, [ _('Waiting for data…') ]);
	const node = E('button', { 'type': 'button', 'class': 'ppg-pill', 'aria-pressed': 'false', 'title': _('Pause or resume the live values') }, [ dot, txt ]);
	let err = false;
	node.addEventListener('click', function() {
		if (P.paused()) P.resume(); else P.pause();
		update();
	});
	function update() {
		const st = P.stats();
		const per = P.period();
		node.classList.remove('live', 'paused', 'down');
		node.setAttribute('aria-pressed', P.paused() ? 'true' : 'false');
		if (P.paused()) {
			node.classList.add('paused');
			txt.textContent = _('Paused — click to resume');
		}
		else if (err && !st.fast && !st.slow) {
			node.classList.add('down');
			txt.textContent = _('No live data: the module\'s status service is not running. Restart the module if this persists.');
		}
		else if (st.fast || st.slow) {
			node.classList.add('live');
			txt.textContent = _('Live · every %s').format(per >= 1000 ? _('%d s').format(Math.round(per / 1000)) : _('%d ms').format(per));
		}
		else
			txt.textContent = _('Waiting for data…');
	}
	P.subscribe([], function(p, ev) {
		if (ev.type === 'error') err = true;
		else if (ev.type === 'data') err = false;
		update();
	});
	update();
	return { node: node, update: update };
}

/* ---------------------------------------------------------------- the chip bar */
function chipBar(items, o) {
	injectStyle();
	o = o || {};
	const chips = {};
	const bar = E('nav', { 'class': 'ppg-bar', 'aria-label': o.label || _('Sections') });
	let current = null, clicked = null;
	function mark(id, scrollChip) {
		if (id === current)
			return;
		current = id;
		for (const k in chips)
			chips[k].setAttribute('aria-current', k === id ? 'true' : 'false');
		const c = chips[id];
		if (c && scrollChip !== false) {
			/* keep the marked chip visible inside the bar (the bar scrolls sideways on a phone); never scrolls the page */
			const l = c.offsetLeft - bar.offsetLeft, r = l + c.offsetWidth;
			if (l < bar.scrollLeft + 8 || r > bar.scrollLeft + bar.clientWidth - 8)
				bar.scrollLeft = Math.max(0, l - (bar.clientWidth - c.offsetWidth) / 2);
		}
	}
	items.forEach(function(it) {
		const b = E('button', { 'type': 'button', 'class': 'ppg-chip', 'data-sec': it.id, 'aria-current': 'false' }, [ it.icon ? gpon.icon(it.icon, 15) : '', it.label ]);
		b.addEventListener('click', function() {
			const s = document.getElementById('ppg-' + it.id);
			clicked = it.id;
			mark(it.id);
			if (s) ppt.reveal(s, { behavior: ppt.reducedMotion() ? 'auto' : 'smooth', block: 'start' });
			if (o.onSelect) o.onSelect(it.id);
		});
		chips[it.id] = b;
		bar.appendChild(b);
	});
	/* the section in view: the last one whose top has passed a third of the window */
	let raf = 0;
	function spy() {
		raf = 0;
		if (!bar.isConnected)
			return;
		/* at the bottom of the page the last sections can never reach the top third: the lowest one whose top is in view wins.
		 * W1410: of the element that scrolls the page — footstrap's side-menu layout scrolls its content column, not the window */
		const sc = ppt.scroller(), top = sc ? sc.getBoundingClientRect().top : 0, vh = sc ? sc.clientHeight : window.innerHeight;
		const bottom = sc ? sc.scrollTop + sc.clientHeight >= sc.scrollHeight - 2
			: window.innerHeight + window.scrollY >= document.documentElement.scrollHeight - 2;
		const lim = top + (bottom ? vh - 40 : vh / 3);
		let best = items.length ? items[0].id : null;
		items.forEach(function(it) {
			const s = document.getElementById('ppg-' + it.id);
			if (s && s.getBoundingClientRect().top <= lim)
				best = it.id;
		});
		if (bottom && clicked && document.getElementById('ppg-' + clicked) &&
		    document.getElementById('ppg-' + clicked).getBoundingClientRect().top < top + vh)
			best = clicked;                                 /* a chip clicked near the end: keep the one the reader asked for */
		if (best) mark(best);
	}
	/* capture: a scroll of an element does not bubble, but it reaches the window's capture phase — the column's as the window's */
	ppt.on(window, 'scroll', function() { if (!raf) raf = window.requestAnimationFrame(spy); }, { passive: true, capture: true, node: bar });
	window.setTimeout(spy, 0);
	return { node: bar, select: function(id) { mark(id); }, current: function() { return current; }, spy: spy, chips: chips };
}

/* ---------------------------------------------------------------- sections, tables, gaps */
function section(o) {
	injectStyle();
	return E('section', { 'class': 'ppg-sec', 'id': 'ppg-' + o.id, 'aria-labelledby': 'ppg-' + o.id + '-h' }, [
		E('div', { 'class': 'ppg-sec-h' }, [
			E('h3', { 'id': 'ppg-' + o.id + '-h' }, [ o.icon ? gpon.icon(o.icon, 22) : '', o.title ]),
			(o.rt && o.rt.length) ? realtimeLink(o.rt) : '',
			(o.actions && o.actions.length) ? E('div', { 'class': 'ppg-sec-acts' }, o.actions) : ''
		]),
		o.lead ? E('p', { 'class': 'ppg-lead' }, [ o.lead ]) : ''
	].concat(o.body || []));
}

/* ---------------------------------------------------------------- two columns, a details table that compares (W1234)
 * split(main, aside, { asideAfter }): main = [nodes], aside = node. Two columns with the aside sticky while the CONTAINER is at
 * least 60em wide (a container query: footstrap's side menu changes the room, so the window's width is not the measure — and a
 * container query takes no variable, so the width is this one); one column under it, the aside placed after main's child
 * `asideAfter` (a node of main; default: after the first) */
function split(main, aside, o) {
	injectStyle();
	o = o || {};
	const kids = (main || []).filter(function(x) { return x; });
	const at = (o.asideAfter && kids.indexOf(o.asideAfter) >= 0) ? kids.indexOf(o.asideAfter) : 0;
	kids.forEach(function(k, i) { if (i > at && k.setAttribute) k.setAttribute('data-ppg-late', ''); });
	return E('div', { 'class': 'ppg-split' }, [ E('div', { 'class': 'ppg-split-in' }, [
		E('div', { 'class': 'ppg-split-main' }, kids), E('div', { 'class': 'ppg-split-aside' }, [ aside ]) ]) ]);
}

/* kvDiff(rows): kv's table with a value that changes — rows [ label, now, then, tip ]: equal (or no `then`) = the value; else
 * "now → then" and a mark that is a word ("changes"), never colour alone */
function kvDiff(rows) {
	injectStyle();
	const txt = function(v) { return (v == null || v === '') ? '—' : v; };
	return E('table', { 'class': 'ppg-kv ppg-kvd' }, rows.filter(function(r) { return r; }).map(function(r) {
		const now = r[1], then = (r.length > 2) ? r[2] : r[1];
		const same = (then === undefined) || String(now == null ? '' : (now.textContent != null ? now.textContent : now)) ===
			String(then == null ? '' : (then.textContent != null ? then.textContent : then));
		return E('tr', { 'data-changed': same ? null : 'true' }, [
			E('td', {}, [ r[0], r[3] ? ' ' : '', r[3] ? gpon.tipBadge(r[3]) : '' ]),
			E('td', {}, same ? [ txt(now) ] : [ E('span', { 'class': 'ppg-was' }, [ txt(now) ]), ' → ', E('strong', {}, [ txt(then) ]), ' ',
				E('span', { 'class': 'ppg-tag warn' }, [ _('changes') ]) ])
		]);
	}));
}

/* folds(key, bar, sections): the reader hides the sections he does not follow (the user, 2026-11-11). Each card's header gets
 * a fold button; the folded set is store(key) — a per-browser convenience, so it starts empty wherever storage is refused. A
 * folded card keeps its header and says how many readings in it are out of range (its tiles' ppw-warn / ppw-err: health is
 * never hidden by a fold). bar = chipBar()'s result or null. */
function folds(key, bar, sections) {
	injectStyle();
	const byId = {}, listeners = [];
	let folded = {};
	(store(key) || []).forEach(function(id) { if (typeof id === 'string') folded[id] = true; });
	const all = bar ? E('button', { 'type': 'button', 'class': 'ppg-chip ppg-chip-all', 'hidden': '' }, [ _('Show all') ]) : null;
	function save() { store(key, Object.keys(folded).filter(function(k) { return folded[k]; })); }
	function alerts(sec) {
		if (!folded[sec.id]) { sec.alert.hidden = true; return; }
		const n = sec.node.querySelectorAll('.ppw-warn, .ppw-err').length;
		sec.alert.hidden = !n;
		sec.alert.textContent = n ? _('Out of range: %d').format(n) : '';
	}
	function apply(id) {
		const sec = byId[id], f = !!folded[id];
		if (!sec) return;
		sec.node.classList.toggle('ppg-folded', f);
		sec.btn.setAttribute('aria-expanded', f ? 'false' : 'true');
		sec.btn.setAttribute('title', f ? _('Show this section') : _('Hide this section'));
		sec.btn.setAttribute('aria-label', (f ? _('Show this section') : _('Hide this section')) + ': ' + sec.title);
		if (bar && bar.chips && bar.chips[id])
			bar.chips[id].classList.toggle('ppg-chip-folded', f);
		alerts(sec);
	}
	function set(id, f) {
		if (!!folded[id] === f) return;
		folded[id] = f;
		apply(id);
		save();
		if (all) all.hidden = !Object.keys(folded).some(function(k) { return folded[k]; });
		listeners.forEach(function(fn) { fn(id, f); });
	}
	sections.forEach(function(node) {
		const id = (node.id || '').replace(/^ppg-/, ''), h = node.querySelector('.ppg-sec-h');
		if (!id || !h) return;
		const t = node.querySelector('.ppg-sec-h h3');
		const btn = E('button', { 'type': 'button', 'class': 'ppg-fold', 'aria-controls': node.id });
		const alert = E('span', { 'class': 'ppg-fold-alert', 'hidden': '' });
		h.appendChild(alert);
		h.appendChild(btn);
		byId[id] = { id: id, node: node, btn: btn, alert: alert, title: t ? t.textContent : id };
		btn.addEventListener('click', function() { set(id, !folded[id]); });
		apply(id);
	});
	if (bar && bar.chips)
		Object.keys(bar.chips).forEach(function(id) {
			bar.chips[id].addEventListener('click', function() { if (folded[id]) set(id, false); });
		});
	if (all) {
		all.hidden = !Object.keys(folded).some(function(k) { return folded[k] && byId[k]; });
		all.addEventListener('click', function() { Object.keys(byId).forEach(function(id) { set(id, false); }); });
		bar.node.appendChild(all);
	}
	/* the out-of-range count follows the tiles while a card is folded (the tiles keep painting: one request per tick either way) */
	const tick = window.setInterval(function() {
		if (sections.length && !sections[0].isConnected) { window.clearInterval(tick); return; }   /* the page was left (an SPA theme) */
		Object.keys(byId).forEach(function(id) { if (folded[id]) alerts(byId[id]); });
	}, 2000);
	return {
		isFolded: function(id) { return !!folded[id]; },
		onChange: function(fn) { listeners.push(fn); }
	};
}

function kv(rows) {
	injectStyle();
	return E('table', { 'class': 'ppg-kv' }, rows.filter(function(r) { return r; }).map(function(r) {
		const v = r[1];
		return E('tr', {}, [
			E('td', {}, [ r[0], r[2] ? ' ' : '', r[2] ? gpon.tipBadge(r[2]) : '' ]),
			E('td', {}, [ (v == null || v === '') ? '—' : v ])
		]);
	}));
}

/* the values of the same rows written into a kv() table in place (a live page's next reading; each value text or empty) */
function kvUpdate(table, rows) {
	rows.filter(function(r) { return r; }).forEach(function(r, i) {
		const tr = table.rows[i], v = r[1];
		if (tr && tr.cells[1])
			tr.cells[1].textContent = (v == null || v === '') ? '—' : String(v);
	});
}

function box(title, kids) {
	injectStyle();
	return E('div', { 'class': 'ppg-box' }, [ title ? E('h4', {}, [ title ]) : '' ].concat(kids || []));
}

/* ---------------------------------------------------------------- live bar list (IRQ sources, ingress queues) */
function barList(o) {
	injectStyle();
	const node = E('div', { 'class': 'ppg-bl' });
	const rows = o.rows.map(function(r) {
		const f = E('div', { 'class': 'ppg-bl-f' });
		const v = E('span', { 'class': 'ppg-bl-v' }, [ '—' ]);
		const el = E('div', { 'class': 'ppg-bl-r', 'data-id': r.id, 'title': (ppm.get(r.id) || {}).desc || '' }, [
			E('span', { 'class': 'ppg-bl-l' }, [ r.label || (ppm.get(r.id) || {}).label || r.id, r.sub ? E('small', {}, [ r.sub ]) : '' ]),
			E('div', { 'class': 'ppg-bl-t' }, [ f ]), v ]);
		node.appendChild(el);
		return { id: r.id, f: f, v: v, el: el };
	});
	function update() {
		const t = ppt.tokens(node);
		const vals = rows.map(function(r) { const l = o.live.latest(r.id); return l ? l.v : null; });
		const mx = Math.max.apply(null, vals.map(function(v) { return typeof v === 'number' ? v : 0; }).concat([ 0 ]));
		rows.forEach(function(r, i) {
			const v = vals[i];
			r.v.textContent = ppm.format(r.id, v);
			r.f.style.width = (typeof v === 'number' && mx > 0 ? Math.max(v > 0 ? 2 : 0, v / mx * 100) : 0).toFixed(1) + '%';
			r.f.style.background = t.series[((ppm.get(r.id) || {}).colour || i) % 8];
		});
	}
	o.live.subscribe(o.rows.map(function(r) { return r.id; }), function(P, ev) { if (ev.type === 'data') update(); });
	ppt.watch(update);
	update();
	return { node: node, update: update, rows: rows };
}

/* ---------------------------------------------------------------- a dBm reading on the receiver window */
const DW_LO = -36, DW_HI = -4;   /* −36: the stick's own loss-of-signal level fits (#545) */

function dbmWindow(o) {
	injectStyle();
	const b = (ppm.get(o.id) || {}).bands || {};
	const pos = function(d) { return ((Math.max(DW_LO, Math.min(DW_HI, d)) - DW_LO) / (DW_HI - DW_LO) * 100).toFixed(2) + '%'; };
	const zones = [ [ DW_LO, b.loErr, 'err' ], [ b.loErr, b.loWarn, 'warn' ], [ b.loWarn, b.hiErr, 'ok' ], [ b.hiErr, DW_HI, 'err' ] ].filter(function(z) { return z[0] != null && z[1] != null; });
	const zEls = zones.map(function(z) { return E('span', { 'class': 'ppg-dw-z', 'style': 'left:' + pos(z[0]) + ';right:calc(100% - ' + pos(z[1]) + ')' }); });
	const mk = E('span', { 'class': 'ppg-dw-m', 'hidden': 'hidden' });
	const val = E('div', { 'class': 'ppg-dw-v' }, [ '—' ]);
	const ticks = [ b.loErr, b.loWarn, b.hiErr ].filter(function(x) { return x != null; }).map(function(x, i, a) {
		return E('span', { 'class': 'ppg-dw-k', 'style': 'left:' + pos(x) }, [ ppt.signed(String(x)) + (i === a.length - 1 ? ' dBm' : '') ]);
	});
	const node = E('div', { 'class': 'ppg-dwin', 'data-id': o.id }, [ val, E('div', { 'class': 'ppg-dw', 'title': o.title || '' }, [ E('div', { 'class': 'ppg-dw-t' }, zEls), mk ].concat(ticks)) ]);
	function update() {
		const t = ppt.tokens(node), a = t.alpha;
		const col = { ok: t.ok, warn: t.warn, err: t.err };
		zEls.forEach(function(e, i) { e.style.background = a(col[zones[i][2]], t.dark ? 0.45 : 0.32); });
		const l = o.live.latest(o.id), raw = l ? l.v : null, d = ppm.dbm(raw), lvl = ppm.health(o.id, raw);
		val.textContent = raw === 0 ? _('No light') : ppm.format(o.id, raw);
		if (d === null) mk.setAttribute('hidden', 'hidden');
		else {
			mk.removeAttribute('hidden');
			mk.style.left = pos(isFinite(d) ? d : DW_LO);
			mk.style.color = col[lvl] || t.fg;
		}
	}
	o.live.subscribe([ o.id ], function(P, ev) { if (ev.type === 'data') update(); });
	ppt.watch(update);
	update();
	/* bar/pos/geo: for a caller that adds marks (hood.js: the unit's own levels, gpon.lightMarks, #545) */
	return { node: node, update: update, bar: node.querySelector('.ppg-dw'), pos: pos, geo: { lo: DW_LO, hi: DW_HI, top: 10, h: 10 } };
}

/* ---------------------------------------------------------------- a stacked bar
 * -> { node, update(o) }: built for o's parts; update() writes another reading of the SAME parts (count and order) into the bar
 * in place, so a live page does not re-draw it every tick (and the segments' width transition runs) */
function stack(o) {
	injectStyle();
	const bar = E('div', { 'class': 'ppg-stack', 'role': 'img' });
	const lg = E('div', { 'class': 'ppg-legend' });
	const segs = o.parts.map(function() {
		const seg = E('span'), sw = E('i'), tx = document.createTextNode('');
		bar.appendChild(seg);
		lg.appendChild(E('span', {}, [ sw, tx ]));
		return { seg: seg, sw: sw, tx: tx };
	});
	function update(q) {
		const t = ppt.tokens();
		const total = q.total > 0 ? q.total : q.parts.reduce(function(s, p) { return s + (p.raw > 0 ? p.raw : 0); }, 0);
		bar.setAttribute('aria-label', q.parts.map(function(p) { return p.label + ' ' + ppm.format(q.fmt, p.raw); }).join(', '));
		q.parts.forEach(function(p, i) {
			const g = segs[i], c = p.colour || t.series[i % 8];
			const w = (total > 0 && p.raw > 0) ? p.raw / total * 100 : 0;
			g.seg.style.width = w.toFixed(2) + '%';
			g.seg.style.background = c;
			g.seg.title = p.label;
			g.sw.style.background = c;
			g.tx.data = p.label + ' · ' + ppm.format(q.fmt, p.raw) + (total > 0 && p.raw != null ? ' (' + Math.round(w) + '%)' : '');
		});
	}
	update(o);
	return { node: E('div', { 'class': 'ppg-stackw' }, [ bar, lg ]), update: update };
}

return baseclass.extend({
	injectStyle: injectStyle,
	store: store,
	readJson: readJson,
	realtimePath: realtimePath,
	livePill: livePill,
	chipBar: chipBar,
	section: section,
	folds: folds,
	kv: kv,
	kvUpdate: kvUpdate,
	kvDiff: kvDiff,
	split: split,
	box: box,
	barList: barList,
	dbmWindow: dbmWindow,
	stack: stack,
	callSoftware: callSoftware
});
