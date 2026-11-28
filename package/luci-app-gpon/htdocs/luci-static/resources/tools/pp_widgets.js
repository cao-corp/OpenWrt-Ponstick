'use strict';
'require baseclass';
'require tools.pp_theme as ppt';
'require tools.pp_metrics as ppm';

/*
 * Peter-Pon live pages — small live widgets (TASKS #498 phase 2; DESIGN_LIVE_PAGES_498.md §13). Every widget binds to a
 * registry id and a poller (tools.pp_live), and subscribes itself (the poller still makes ONE request per tick).
 *
 *   tile({ live, id, title?, window?: '5m', onClick? })        -> { node, update(), destroy() }
 *       label · big value + unit (tabular numerals) · health (a coloured edge AND a word, never colour alone) · sparkline
 *   sparkline({ live, id, window?: '5m', height?: 30 })       -> { node, draw(), destroy() }         (canvas, DPR-aware)
 *   gauge({ live, id, min?, max?, maxFrom?: fn(inventory) -> raw, size?: 150, title? }) -> { node, update(), destroy() }
 *       a 240° radial gauge in SVG: the health bands as a thin outer ring, the value arc in its health colour
 *   stateStrip({ live, id?: 'pon.state', window?: '24h', height?: 30 }) -> { node, draw(), runs(), destroy() }
 *       the O-states over time as coloured bands (a null = a gap, drawn hatched), a legend with the time spent in each
 * Colours come from tools.pp_theme.tokens() at draw time; health colours are its ok / warn / err.
 * ⚠ LIMITATIONS: sparklines and the strip follow the poller's history (FAST for 5 min, SLOW beyond), so a strip over 24 h shows
 *   minute resolution (the SLOW ring keeps the minute's LAST state); the gauge's maximum must come from the caller (min/max
 *   or maxFrom) when the registry has no max (memory: MemTotal from the inventory).
 */

const WIN_MS = { '5m': 300000, '1h': 3600000, '24h': 86400000 };

function injectStyle() {
	ppt.css('pp_widgets', [
		'.ppw-tiles { display:grid; grid-template-columns:repeat(auto-fill, minmax(min(100%, 170px), 1fr)); gap:.8em; margin:0 0 1.2em }',
		'.ppw-tile { position:relative; overflow:hidden; border-radius:14px; padding:.75em .9em .5em 1.05em; min-width:0; box-sizing:border-box; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); background:var(--background-color-high, transparent); ' +
			'box-shadow:0 1px 2px rgba(0,0,0,.04); --ppw-c:var(--text-color-low, #9aa0a6); display:flex; flex-direction:column; gap:.1em }',
		'.ppw-tile::before { content:""; position:absolute; left:0; top:0; bottom:0; width:4px; background:var(--ppw-c) }',
		'.ppw-tile.ppw-click { cursor:pointer } .ppw-tile.ppw-click:hover { border-color:var(--ppw-c) }',
		'.ppw-tile:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.ppw-ok { --ppw-c:var(--success-color-high, #2e7d32) } .ppw-warn { --ppw-c:var(--warn-color-high, #ef6c00) } ' +
			'.ppw-err { --ppw-c:var(--error-color-high, #c62828) }',
		/* r659 nosy pass (NOSY-3 F6): one line cut every Portuguese and Russian label ("Ocupação do processado…") even at 1920 px —
		   two lines before the ellipsis, the full name still in the title */
		'.ppw-tile-l { font-size:12.5px; line-height:1.3; color:var(--pp-muted-fg, #5f6368); overflow:hidden; display:-webkit-box; ' +
			'-webkit-box-orient:vertical; -webkit-line-clamp:2; line-clamp:2; overflow-wrap:break-word }',
		'.ppw-tile-v { display:flex; align-items:baseline; gap:.25em; font-variant-numeric:tabular-nums; line-height:1.15; min-width:0 }',
		'.ppw-num { font-size:1.75em; font-weight:650; letter-spacing:-.01em; white-space:nowrap }',
		'.ppw-unit { font-size:.95em; color:var(--pp-muted-fg, #5f6368); white-space:nowrap }',
		'.ppw-tile-h { display:flex; align-items:center; gap:.35em; font-size:12px; min-height:1.2em; white-space:nowrap; overflow:hidden; text-overflow:ellipsis }',
		'.ppw-hdot { width:8px; height:8px; border-radius:50%; background:var(--ppw-c); flex:none }',
		'.ppw-spark { position:relative; width:100%; margin-top:.3em } .ppw-spark canvas { display:block; position:absolute; left:0; top:0 }',
		'.ppw-gauge { display:inline-flex; flex-direction:column; align-items:center; min-width:0; max-width:100%; box-sizing:border-box; ' +
			'border-radius:14px; padding:.6em .8em .5em; border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); ' +
			'background:var(--background-color-high, transparent) }',
		'.ppw-gauge svg { display:block; max-width:100%; height:auto; overflow:visible }',
		'.ppw-gauge .ppw-arc { transition:stroke-dashoffset .6s cubic-bezier(.2,.8,.2,1), stroke .3s }',
		'.ppw-gauge text { font-variant-numeric:tabular-nums }',
		'.ppw-gauge-t { font-size:12.5px; color:var(--pp-muted-fg, #5f6368); margin-top:-.2em; text-align:center }',
		'.ppw-gauges { display:flex; flex-wrap:wrap; justify-content:center; gap:4px 18px }',
		'.ppw-strip { border-radius:14px; padding:.7em .9em .6em; margin:0 0 1.2em; min-width:0; box-sizing:border-box; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.28)); background:var(--background-color-high, transparent) }',
		'.ppw-strip-h { display:flex; flex-wrap:wrap; align-items:baseline; justify-content:space-between; gap:.3em 1em; margin:0 0 .45em }',
		'.ppw-strip-h b { font-weight:600 } .ppw-strip-now { font-size:12.5px; opacity:.85 }',
		'.ppw-strip-c { position:relative; width:100%; border-radius:8px; overflow:hidden } .ppw-strip-c canvas { position:absolute; left:0; top:0; display:block }',
		'.ppw-strip-ax { display:flex; justify-content:space-between; font-size:11px; color:var(--pp-muted-fg, #5f6368); margin:.25em 0 0; font-variant-numeric:tabular-nums }',
		'.ppw-strip-lg { display:flex; flex-wrap:wrap; gap:.3em .9em; margin:.45em 0 0; font-size:12px }',
		'.ppw-strip-lg span { display:inline-flex; align-items:center; gap:.35em; white-space:nowrap; font-variant-numeric:tabular-nums }',
		'.ppw-sw { width:10px; height:10px; border-radius:3px; flex:none }',
		'.ppw-strip-tip { position:absolute; z-index:5; pointer-events:none; padding:.4em .6em; border-radius:8px; font-size:12px; white-space:nowrap; ' +
			'background:var(--background-color-high, #fff); color:var(--text-color-highest, #1f2328); border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); ' +
			'box-shadow:0 6px 18px rgba(0,0,0,.14); font-variant-numeric:tabular-nums }',
		'.ppw-strip-tip[hidden] { display:none }',
		'@media (prefers-reduced-motion: reduce) { .ppw-gauge .ppw-arc { transition:none } }'
	]);
}

function healthWord(id, lvl, raw) {
	const m = ppm.get(id) || {};
	if (m.fmt === 'ostate')
		return ppm.stateLabel(raw);
	if (m.kind === 'state')
		return lvl === 'unknown' ? _('No data') : '';     /* the value itself is the word (an enum) */
	if (m.fmt === 'dbm' && lvl === 'err' && typeof raw === 'number' && raw <= 0)
		return _('No light');
	const low = ppm.side(id, raw) === 'low';
	switch (lvl) {
	case 'ok': return _('Normal', 'reading level');
	case 'warn': return low ? _('Low', 'reading level') : _('High', 'reading level');
	case 'err': return low ? _('Very low') : _('Very high');
	case 'unknown': return _('No data');
	}
	return '';
}

function healthColour(tok, lvl, fallback) {
	return lvl === 'ok' ? tok.ok : lvl === 'warn' ? tok.warn : lvl === 'err' ? tok.err : fallback;
}

function sizeCanvas(c, W, H) {
	const dpr = window.devicePixelRatio || 1;
	const w = Math.round(W * dpr), h = Math.round(H * dpr);
	if (c.width !== w || c.height !== h) {
		c.width = w;
		c.height = h;
	}
	c.style.width = W + 'px';
	c.style.height = H + 'px';
	const ctx = c.getContext('2d');
	ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
	ctx.clearRect(0, 0, W, H);
	return ctx;
}

/* W739 (2026-10-09): ONE animation frame for every widget. Under the hood draws ~59 widgets after each poll answer; with one
 * requestAnimationFrame per widget, the microtask checkpoint after EACH callback ran the theme's MutationObserver work
 * (footstrap's fs-fit re-measures on every DOM change) once per widget — 100-450 ms of main thread per poll on the bench, the
 * page's animations frozen meanwhile. Queued callbacks now run in one native frame callback, so that work happens once. */
let frameQ = [], frameH = null;
function onFrame(fn) {
	frameQ.push(fn);
	if (frameH === null)
		frameH = window.requestAnimationFrame(function() {
			const run = frameQ;
			frameQ = [];
			frameH = null;
			for (let i = 0; i < run.length; i++) {
				try { run[i](); } catch (e) { window.setTimeout(function() { throw e; }); }
			}
		});
}

/* draw helper shared by the tile: at most one queued draw per widget, all widgets in one frame (onFrame) */
function rafDraw(fn, node) {
	let queued = false;
	return function() {
		if (queued)
			return;
		queued = true;
		onFrame(function() { queued = false; if (!node || node.isConnected) fn(); });
	};
}

/* W739: a drawing's width without a forced layout. Reading clientWidth right after the previous widget wrote its texts made the
 * browser lay the page out again, once per widget per poll; a ResizeObserver keeps each width (read in its callback, where the
 * layout is clean) and the draw takes it from there. The first read of an element is a real one. No ResizeObserver: a read. */
const widths = new WeakMap();
let widthRo = null;
function widthOf(el) {
	if (typeof ResizeObserver === 'undefined')
		return el.clientWidth;
	if (!widthRo)
		widthRo = new ResizeObserver(function(es) {
			es.forEach(function(e) {
				if (!e.target.isConnected) {             /* removed (a page left by footstrap's SPA navigation): let it go */
					widthRo.unobserve(e.target);
					widths.delete(e.target);
				} else {
					widths.set(e.target, e.target.clientWidth);
				}
			});
		});
	if (!el.isConnected)
		return el.clientWidth;
	if (!widths.has(el)) {
		widths.set(el, el.clientWidth);
		widthRo.observe(el);
	}
	return widths.get(el);
}

function sparkline(o) {
	injectStyle();
	const H = o.height || 30;
	const cv = E('canvas', { 'aria-hidden': 'true' });
	const node = E('div', { 'class': 'ppw-spark', 'style': 'height:' + H + 'px' }, [ cv ]);
	const win = WIN_MS[o.window || '5m'] || o.window;

	function draw() {
		const W = Math.max(20, widthOf(node));
		const ctx = sizeCanvas(cv, W, H);
		const h = o.live.history(o.id, win);
		const tok = ppt.tokens(node);
		const m = ppm.get(o.id) || {};
		const last = o.live.latest(o.id);
		const c = healthColour(tok, ppm.health(o.id, last ? last.v : null), tok.series[(m.colour || 0) % 8]);
		let lo = Infinity, hi = -Infinity;
		h.v.forEach(function(v) { if (v !== null) { lo = Math.min(lo, v); hi = Math.max(hi, v); } });
		if (lo === Infinity || h.start === null)
			return;
		if (m.min != null && m.min * m.scale <= lo && m.kind === 'state') lo = m.min * m.scale;
		if (hi === lo) { hi += 1; lo -= 1; }
		const pad = 3;
		const x = function(t) { return (t - h.start) / (h.end - h.start) * (W - 4) + 1; };
		const y = function(v) { return H - pad - (v - lo) / (hi - lo) * (H - 2 * pad); };
		const segs = [];
		let cur = null;
		for (let i = 0; i < h.t.length; i++) {
			if (h.v[i] === null) { cur = null; continue; }
			if (!cur) { cur = []; segs.push(cur); }
			cur.push([ x(h.t[i]), y(h.v[i]) ]);
		}
		const g = ctx.createLinearGradient(0, 0, 0, H);
		g.addColorStop(0, tok.alpha(c, 0.28));
		g.addColorStop(1, tok.alpha(c, 0));
		ctx.lineWidth = 1.6;
		ctx.lineJoin = 'round';
		ctx.lineCap = 'round';
		segs.forEach(function(p) {
			ctx.beginPath();
			ctx.moveTo(p[0][0], p[0][1]);
			for (let i = 1; i < p.length; i++) {
				if (m.kind === 'state') ctx.lineTo(p[i][0], p[i - 1][1]);
				ctx.lineTo(p[i][0], p[i][1]);
			}
			ctx.strokeStyle = c;
			ctx.stroke();
			ctx.lineTo(p[p.length - 1][0], H);
			ctx.lineTo(p[0][0], H);
			ctx.closePath();
			ctx.fillStyle = g;
			ctx.fill();
		});
		const lp = segs.length ? segs[segs.length - 1] : null;
		if (lp) {
			ctx.beginPath();
			ctx.arc(lp[lp.length - 1][0], lp[lp.length - 1][1], 2.4, 0, Math.PI * 2);
			ctx.fillStyle = c;
			ctx.fill();
		}
	}

	const later = rafDraw(draw, node);
	const ro = window.ResizeObserver ? new ResizeObserver(later) : null;
	if (ro) ro.observe(node);
	const unsub = o.passive ? function() {} : o.live.subscribe([ o.id ], function(P, ev) { if (ev.type === 'data') later(); }, { slow: win > 300000 });
	const unwatch = ppt.watch(later);
	later();
	return { node: node, draw: draw, update: later, destroy: function() { if (ro) ro.disconnect(); unsub(); unwatch(); } };
}

function tile(o) {
	injectStyle();
	const m = ppm.get(o.id) || { label: o.id };
	const num = E('span', { 'class': 'ppw-num' }, [ '—' ]);
	const unit = E('span', { 'class': 'ppw-unit' });
	const hdot = E('span', { 'class': 'ppw-hdot', 'aria-hidden': 'true' });
	const hword = E('span', {});
	const spark = sparkline({ live: o.live, id: o.id, window: o.window || '5m', passive: true });
	const node = E('div', { 'class': 'ppw-tile', 'data-id': o.id, 'title': m.desc || '' }, [
		E('div', { 'class': 'ppw-tile-l' }, [ o.title || m.label ]),
		E('div', { 'class': 'ppw-tile-v' }, [ num, unit ]),
		E('div', { 'class': 'ppw-tile-h' }, [ hdot, hword ]),
		spark.node
	]);
	if (o.onClick) {
		node.classList.add('ppw-click');
		node.setAttribute('role', 'button');
		node.setAttribute('tabindex', '0');
		node.addEventListener('click', function() { o.onClick(o.id); });
		node.addEventListener('keydown', function(ev) { if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); o.onClick(o.id); } });
	}

	function update() {
		const l = o.live.latest(o.id);
		const raw = l ? l.v : null;
		const p = ppm.parts(o.id, raw);
		num.textContent = p.num;
		unit.textContent = p.unit;
		const lvl = ppm.health(o.id, raw);
		node.classList.remove('ppw-ok', 'ppw-warn', 'ppw-err');
		if (lvl === 'ok' || lvl === 'warn' || lvl === 'err')
			node.classList.add('ppw-' + lvl);
		hdot.style.display = lvl ? '' : 'none';
		hword.textContent = healthWord(o.id, lvl, raw);
		node.setAttribute('aria-label', (o.title || m.label) + ': ' + ppm.format(o.id, raw) + (hword.textContent ? ', ' + hword.textContent : ''));
		spark.draw();
	}

	const later = rafDraw(update, node);
	const unsub = o.live.subscribe([ o.id ], function(P, ev) { if (ev.type === 'data') later(); }, { slow: (WIN_MS[o.window] || 0) > 300000 });
	const unwatch = ppt.watch(later);
	later();
	return { node: node, update: update, destroy: function() { unsub(); unwatch(); spark.destroy(); } };
}

/* 240° arc from 150° to 390° (clockwise, 0° = 3 o'clock) */
function arcPath(cx, cy, r, a0, a1) {
	const p = function(a) { const t = a * Math.PI / 180; return [ cx + r * Math.cos(t), cy + r * Math.sin(t) ]; };
	const s = p(a0), e = p(a1);
	return 'M' + s[0].toFixed(2) + ' ' + s[1].toFixed(2) + ' A' + r + ' ' + r + ' 0 ' + (a1 - a0 > 180 ? 1 : 0) + ' 1 ' + e[0].toFixed(2) + ' ' + e[1].toFixed(2);
}

function gauge(o) {
	injectStyle();
	const m = ppm.get(o.id) || { label: o.id, scale: 1 };
	const S = o.size || 150, cx = S / 2, cy = S / 2, r = S / 2 - 12, A0 = 150, A1 = 390;
	const NS = 'http://www.w3.org/2000/svg';
	const svg = document.createElementNS(NS, 'svg');
	svg.setAttribute('viewBox', '0 0 ' + S + ' ' + Math.round(S * 0.86));
	svg.setAttribute('width', S);
	svg.setAttribute('role', 'img');
	const mk = function(tag, at) { const e = document.createElementNS(NS, tag); for (const k in at) e.setAttribute(k, at[k]); svg.appendChild(e); return e; };
	const track = mk('path', { d: arcPath(cx, cy, r, A0, A1), fill: 'none', 'stroke-width': 10, 'stroke-linecap': 'round' });
	const bandG = document.createElementNS(NS, 'g');
	svg.appendChild(bandG);
	const L = Math.PI * r * (A1 - A0) / 180;
	const arc = mk('path', { 'class': 'ppw-arc', d: arcPath(cx, cy, r, A0, A1), fill: 'none', 'stroke-width': 10, 'stroke-linecap': 'round',
		'stroke-dasharray': L.toFixed(2) + ' ' + (L + 20).toFixed(2), 'stroke-dashoffset': L.toFixed(2) });
	const vt = mk('text', { x: cx, y: cy + 4, 'text-anchor': 'middle', 'font-size': Math.round(S * 0.19), 'font-weight': 650 });
	const ut = mk('text', { x: cx, y: cy + 4 + Math.round(S * 0.14), 'text-anchor': 'middle', 'font-size': Math.round(S * 0.085) });
	const lo = mk('text', { x: cx - r * Math.cos(Math.PI / 6), y: cy + r * 0.5 + 16, 'text-anchor': 'middle', 'font-size': 10 });
	const hi = mk('text', { x: cx + r * Math.cos(Math.PI / 6), y: cy + r * 0.5 + 16, 'text-anchor': 'middle', 'font-size': 10 });
	const node = E('div', { 'class': 'ppw-gauge', 'data-id': o.id, 'title': m.desc || '' }, [ svg, E('div', { 'class': 'ppw-gauge-t' }, [ o.title || m.label ]) ]);

	function range() {
		const mn = o.min != null ? o.min : (m.min != null ? m.min * m.scale : 0);
		let mx = o.max != null ? o.max : (o.maxFrom ? o.maxFrom(o.live.inventory()) : (m.max != null ? m.max * m.scale : null));
		return [ mn, (typeof mx === 'number' && mx > mn) ? mx : null ];
	}

	function update() {
		const tok = ppt.tokens(node);
		const l = o.live.latest(o.id);
		const raw = l ? l.v : null;
		const rg = range();
		const lvl = ppm.health(o.id, raw);
		track.setAttribute('stroke', tok.alpha(tok.fg, tok.dark ? 0.12 : 0.08));
		vt.setAttribute('fill', tok.fg);
		ut.setAttribute('fill', tok.muted);
		lo.setAttribute('fill', tok.muted);
		hi.setAttribute('fill', tok.muted);
		const p = ppm.parts(o.id, raw);
		vt.textContent = p.num;
		ut.textContent = p.unit;
		lo.textContent = rg[1] === null ? '' : endLabel(o.id, rg[0]);
		hi.textContent = rg[1] === null ? '' : endLabel(o.id, rg[1]);
		/* the bands as a thin outer ring */
		while (bandG.firstChild) bandG.removeChild(bandG.firstChild);
		const b = m.bands;
		if (b && rg[1] !== null && (b.up || b.down)) {
			const ang = function(v) { return A0 + Math.max(0, Math.min(1, (v - rg[0]) / (rg[1] - rg[0]))) * (A1 - A0); };
			const zones = b.up ? [ [ rg[0], b.warn, tok.ok ], [ b.warn, b.err, tok.warn ], [ b.err, rg[1], tok.err ] ] :
				[ [ rg[0], b.err, tok.err ], [ b.err, b.warn, tok.warn ], [ b.warn, rg[1], tok.ok ] ];
			zones.forEach(function(z) {
				const a0 = ang(z[0]), a1 = ang(z[1]);
				if (a1 - a0 < 0.5) return;
				const e = document.createElementNS(NS, 'path');
				e.setAttribute('d', arcPath(cx, cy, r + 9, a0, a1));
				e.setAttribute('fill', 'none');
				e.setAttribute('stroke', tok.alpha(z[2], 0.7));
				e.setAttribute('stroke-width', 3);
				bandG.appendChild(e);
			});
		}
		const f = (raw === null || rg[1] === null) ? 0 : Math.max(0, Math.min(1, (raw - rg[0]) / (rg[1] - rg[0])));
		arc.setAttribute('stroke', healthColour(tok, lvl, tok.series[(m.colour || 0) % 8]));
		arc.setAttribute('stroke-dashoffset', (L * (1 - f)).toFixed(2));
		arc.style.opacity = raw === null ? '0' : '1';
		svg.setAttribute('aria-label', (o.title || m.label) + ': ' + ppm.format(o.id, raw) +
			(rg[1] !== null ? ' ' + _('of %s').format(ppm.format(o.id, rg[1])) : ''));
	}

	const later = rafDraw(update, node);
	const unsub = o.live.subscribe([ o.id ], function(P, ev) { if (ev.type === 'data' || ev.type === 'inventory') later(); });
	const unwatch = ppt.watch(later);
	later();
	return { node: node, update: update, fraction: function() { return 1 - (+arc.getAttribute('stroke-dashoffset')) / L; }, destroy: function() { unsub(); unwatch(); } };
}

/* a range end: the formatted value without a zero fraction (0%, 100%, 57.3 MiB) */
function endLabel(id, raw) {
	return ppm.format(id, raw).replace(/\.0+(?=\D|$)/, '');
}

function dur(ms) {
	const s = Math.round(ms / 1000);
	if (s < 90) return _('%d s').format(s);
	const mnt = Math.round(s / 60);
	if (mnt < 90) return _('%d min').format(mnt);
	const h = Math.floor(mnt / 60);
	return _('%d h %d min').format(h, mnt % 60);
}

function pad2(n) {
	return (n < 10 ? '0' : '') + n;
}

function hm(t, withDay) {
	const d = new Date(t);
	return (withDay ? pad2(d.getMonth() + 1) + '-' + pad2(d.getDate()) + ' ' : '') + pad2(d.getHours()) + ':' + pad2(d.getMinutes());
}

function stateStrip(o) {
	injectStyle();
	const id = o.id || 'pon.state';
	const H = o.height || 30;
	const winKey = o.window || '24h';
	const win = WIN_MS[winKey] || winKey;
	const cv = E('canvas', { 'aria-hidden': 'true' });
	const tip = E('div', { 'class': 'ppw-strip-tip', 'hidden': '' });
	const box = E('div', { 'class': 'ppw-strip-c', 'style': 'height:' + H + 'px' }, [ cv, tip ]);
	const now = E('span', { 'class': 'ppw-strip-now' });
	const axL = E('span', {}), axR = E('span', {});
	const lg = E('div', { 'class': 'ppw-strip-lg' });
	const node = E('div', { 'class': 'ppw-strip', 'role': 'group' }, [
		E('div', { 'class': 'ppw-strip-h' }, [ E('b', {}, [ o.title || _('PON state over time') ]), now ]),
		box, E('div', { 'class': 'ppw-strip-ax' }, [ axL, axR ]), lg
	]);
	let cur = [];

	/* -> [ { from, to, v } ] (v null = no data) */
	function runs() {
		const h = o.live.history(id, win);
		const out = [];
		if (h.start === null)
			return out;
		for (let i = 0; i < h.t.length; i++) {
			const v = h.v[i];
			const t0 = Math.max(h.start, i === 0 ? h.t[i] : h.t[i]);
			const t1 = i + 1 < h.t.length ? h.t[i + 1] : h.end;
			if (out.length && out[out.length - 1].v === v)
				out[out.length - 1].to = t1;
			else
				out.push({ from: t0, to: t1, v: v });
		}
		if (out.length && out[0].from > h.start)
			out.unshift({ from: h.start, to: out[0].from, v: null });
		return out;
	}

	function draw() {
		const W = Math.max(20, widthOf(box));
		const ctx = sizeCanvas(cv, W, H);
		const tok = ppt.tokens(node);
		cur = runs();
		const h0 = cur.length ? cur[0].from : null, h1 = cur.length ? cur[cur.length - 1].to : null;
		const x = function(t) { return (t - h0) / ((h1 - h0) || 1) * W; };
		const spent = {};
		cur.forEach(function(r) {
			const a = x(r.from), b = x(r.to);
			if (r.v === null) {
				ctx.fillStyle = tok.alpha(tok.fg, 0.05);
				ctx.fillRect(a, 0, b - a, H);
				ctx.save();
				ctx.beginPath();
				ctx.rect(a, 0, b - a, H);
				ctx.clip();
				ctx.strokeStyle = tok.alpha(tok.fg, 0.12);
				ctx.lineWidth = 1;
				for (let k = a - H; k < b; k += 6) { ctx.beginPath(); ctx.moveTo(k, H); ctx.lineTo(k + H, 0); ctx.stroke(); }
				ctx.restore();
				return;
			}
			ctx.fillStyle = tok.state[r.v] || tok.faint;
			ctx.fillRect(a, 0, Math.max(1, b - a), H);
			spent[r.v] = (spent[r.v] || 0) + (r.to - r.from);
			if (b - a > 34) {
				ctx.fillStyle = tok.ink(tok.state[r.v] || tok.faint, tok.bg);
				ctx.font = '600 11.5px ' + (getComputedStyle(node).fontFamily || 'sans-serif');
				ctx.textAlign = 'center';
				ctx.textBaseline = 'middle';
				ctx.fillText('O' + r.v, (a + b) / 2, H / 2 + 0.5);
			}
		});
		const l = o.live.latest(id);
		now.textContent = _('Now: %s').format(ppm.stateLabel(l ? l.v : null));
		const day = h0 !== null && h1 - h0 > 43200000;
		axL.textContent = h0 === null ? '' : hm(h0, day);
		axR.textContent = h1 === null ? '' : hm(h1, day);
		lg.replaceChildren.apply(lg, Object.keys(spent).map(Number).sort().map(function(v) {
			return E('span', {}, [ E('span', { 'class': 'ppw-sw', 'style': 'background:' + (tok.state[v] || tok.faint) }), ppm.stateShort(v) + ' ' + dur(spent[v]) ]);
		}));
		const changes = cur.filter(function(r) { return r.v !== null; }).length - 1;
		node.setAttribute('aria-label', (o.title || _('PON state over time')) + ': ' + now.textContent + '. ' +
			_('%d state changes in the window.').format(Math.max(0, changes)));
	}

	box.addEventListener('pointermove', function(ev) {
		const rc = box.getBoundingClientRect(), xx = ev.clientX - rc.left;
		if (!cur.length) return;
		const h0 = cur[0].from, h1 = cur[cur.length - 1].to, t = h0 + xx / rc.width * (h1 - h0);
		const r = cur.filter(function(q) { return t >= q.from && t <= q.to; })[0];
		if (!r) { tip.hidden = true; return; }
		tip.textContent = (r.v === null ? _('no data') : ppm.stateLabel(r.v)) + ' · ' + hm(r.from) + '–' + hm(r.to) + ' (' + dur(r.to - r.from) + ')';
		tip.hidden = false;
		tip.style.left = Math.max(0, Math.min(rc.width - tip.offsetWidth, xx - tip.offsetWidth / 2)) + 'px';
		tip.style.top = (H + 4) + 'px';
	});
	box.addEventListener('pointerleave', function() { tip.hidden = true; });

	const later = rafDraw(draw, node);
	const ro = window.ResizeObserver ? new ResizeObserver(later) : null;
	if (ro) ro.observe(box);
	const unsub = o.live.subscribe([ id ], function(P, ev) { if (ev.type === 'data') later(); }, { slow: win > 300000 });
	const unwatch = ppt.watch(later);
	later();
	return { node: node, draw: draw, runs: runs, destroy: function() { if (ro) ro.disconnect(); unsub(); unwatch(); } };
}

function tiles(list) {
	injectStyle();
	return E('div', { 'class': 'ppw-tiles' }, list.map(function(t) { return t.node; }));
}

return baseclass.extend({
	tile: tile,
	tiles: tiles,
	gauge: gauge,
	stateStrip: stateStrip,
	healthWord: healthWord
});
