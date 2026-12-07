'use strict';
'require baseclass';
'require rpc';
'require tools.gpon as gpon';
'require tools.pp_theme as ppt';

/*
 * Peter-Pon — the flash slot INSPECTOR (TASKS #498 phase 4 UI; DESIGN_LIVE_PAGES_498.md §7, §17.1 as built, §17.4): what is on each
 * firmware image of the flash, read from the flash itself (`luci.gpon slot_inspect {slot, force}` → `omng slot_inspect`, read-only,
 * 1-2 s of CPU on the unit, so ON DEMAND only: nothing is read until "Inspect" is pressed). Used by Status → Under the hood (Flash) and
 * GPON → Flash (each image's panel under the flash map, TASKS #671).
 *
 *   const I = pps.inspector({ onChange? })   one per page; holds both slots' answers across re-renders
 *   I.part(slot)   -> node   the slot card's inspector: "Inspect" (then "Read again"), a progress line with the elapsed seconds while
 *                            the unit reads, "Read at 14:02 · saved answer" for a cached one, then the kernel (uImage name, build time,
 *                            size, data checksum ✓/✗), the root filesystem (type, compression, size), the release lines (OpenWrt ·
 *                            Peter-Pon · vendor image version) and the package list (count, collapsed; a filter box). The SAME node is
 *                            returned on every call, so a page that re-renders its cards (the U-Boot page) re-attaches it unchanged.
 *   I.compare()    -> node   the "Compare the two images" switch and, when both are read, a side-by-side table (kernel, build, root
 *                            filesystem, releases, package count; differing rows marked) and the package differences: only in one
 *                            image, versions that differ. With the switch on, each slot's package list marks those rows too.
 *   I.inspect(slot, force) -> Promise    what the buttons do (a page may call it)
 *   I.state(slot)  -> { busy, reply, error, readAt }
 *   (this file's own, pure: vendorLine(text) · diff(pkgsA, pkgsB) → { onlyA, onlyB, differ, same }; a release file is parsed by
 *   gpon.releaseOf)
 * The backend caches every complete answer per slot + a key of the uImage header and the rootfs superblock (a rewritten slot is
 * read again); "Read again" asks with force: true. A document with `errors[]` is shown with what it has and the errors named.
 * ⚠ LIMITATIONS: "read at" is the browser's clock minus the answer's age_s; the package list is names and versions only (the
 *   stock firmware keeps none: its image lists no packages, and the page says so); a squashfs block of a compressor other than xz,
 *   an erofs pcluster other than lzma, and anything the decoder refuses is reported by its error code, not guessed; the running
 *   slot is read from the FLASH too, not from the mounted filesystem, so a RAM-booted unit's "running" image is not what is running.
 */

const callInspect = rpc.declare({ object: 'luci.gpon', method: 'slot_inspect', params: [ 'slot', 'force' ] });

/* the error codes a person may meet on a real flash, in words (the rest are shown by their code; IMPL_SLOT_INSPECT.md §3) */
const ERR_WORDS = {
	slot_erased: _('This image is empty (erased flash).'),
	uimage_none: _('No kernel image at the start of this slot.'),
	uimage_bad_hcrc: _('The kernel header is damaged (its checksum is wrong).'),
	uimage_bad_dcrc: _('The kernel is damaged: its checksum does not match.'),
	uimage_beyond_slot: _('The kernel is longer than the slot.'),
	rootfs_none: _('No root filesystem after the kernel.'),
	timeout: _('Reading took too long; what was read so far is shown.'),
	packages_truncated: _('The package list is longer than the reader keeps; it is cut.'),
	file_truncated: _('A release file is longer than 4 KiB; it is cut.')
};

function injectStyle() {
	ppt.css('pp_slots', [
		'.pps-i { margin:.6em 0 0; padding:.6em 0 0; border-top:1px solid var(--border-color-low, rgba(127,127,127,.2)); min-width:0 }',
		'.pps-bar { display:flex; flex-wrap:wrap; align-items:center; gap:.4em .7em }',
		'.pps-bar .btn { margin:0 } .pps-st { font-size:12.5px; color:var(--pp-muted-fg, #5f6b7a); font-variant-numeric:tabular-nums }',
		'.pps-st.err { color:var(--pp-err-fg, #c62828); font-weight:600 }',
		'.pps-spin { display:inline-block; width:12px; height:12px; margin-right:.35em; vertical-align:-1px; border-radius:50%; ' +
			'border:2px solid var(--border-color-medium, rgba(127,127,127,.35)); border-top-color:var(--primary-color-high, #1976d2); animation:pps-rot .9s linear infinite }',
		'@keyframes pps-rot { to { transform:rotate(360deg) } }',
		'@media (prefers-reduced-motion: reduce) { .pps-spin { animation:none } }',
		'.pps-h { margin:.7em 0 0; font-size:12.5px; font-weight:650; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pps-kv { display:table; width:100%; border-collapse:collapse; font-size:13px; margin:.5em 0 .2em } .pps-kv td { padding:.34em .5em .34em 0; vertical-align:top; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); overflow-wrap:anywhere }',
		'.pps-kv td:first-child { width:36%; color:var(--pp-muted-fg, #5f6b7a) } .pps-kv tr:last-child td { border-bottom:0 }',
		'.pps-kv small { display:block; color:var(--pp-muted-fg, #5f6b7a); font-size:12px }',
		'.pps-ok { color:var(--pp-ok-fg, #2e7d32); font-weight:600 } .pps-bad { color:var(--pp-err-fg, #c62828); font-weight:600 }',
		'.pps-errs { font-size:12.5px; margin:.35em 0 0; padding-left:1.1em; color:var(--pp-warn-fg, #b45309) }',
		'.pps-errs code { font-size:11.5px }',
		'.pps-pk .gpa-details-body { padding-top:.4em }',
		'.pps-filter { display:flex; flex-wrap:wrap; align-items:center; gap:.4em .8em; margin:0 0 .4em }',
		'.pps-filter input { flex:1 1 10em; min-width:0; max-width:18em; margin:0 }',
		'.pps-filter span { font-size:12px; color:var(--pp-muted-fg, #5f6b7a); font-variant-numeric:tabular-nums }',
		'.pps-list { max-height:18em; overflow:auto; border-radius:calc(var(--fs-radius-base, 12px) * 8 / 12); border:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.pps-hscroll { overflow-x:auto; max-width:100% }',
		/* #531: footstrap's sticky table heading inside a scrolling box slid over the first row — it sticks to the box's top here */
		/* (each part names OUR class outside any :is(): footstrap reads a part whose only names sit inside a functional
		   pseudo-class as reaching every page, re-hosts the whole sheet and switches it off on the page that did not inject
		   it — this sheet serves Under the hood AND the Flash page: see pp_theme.js adapt()) */
		'.pps-list .th, .pps-list th, .pps-hscroll .th, .pps-hscroll th { top:0 !important }',
		'.pps-list table { display:table; width:100%; border-collapse:collapse; font-size:12.5px } .pps-list td { padding:.25em .55em; overflow-wrap:anywhere; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.14)) } .pps-list td.v { font-family:monospace; font-size:12px; white-space:nowrap; text-align:right }',
		'.pps-list tr[hidden] { display:none }',
		'.pps-list tr.only td:first-child { box-shadow:inset 3px 0 0 var(--primary-color-high, #1976d2) }',
		'.pps-list tr.differ td:first-child { box-shadow:inset 3px 0 0 var(--warn-color-high, #ef6c00) }',
		'.pps-mk { display:inline-block; margin-left:.4em; font-size:11px; font-weight:600; padding:0 .45em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); border:1px solid currentColor; white-space:nowrap }',
		'.pps-mk.only { color:var(--pp-info-fg, #1976d2) } .pps-mk.differ { color:var(--pp-warn-fg, #b45309) }',
		'.pps-cmp { margin:.9em 0 0; min-width:0 }',
		'.pps-cmp-h { display:flex; flex-wrap:wrap; align-items:center; gap:.5em 1em }',
		'.pps-cmp-h .btn { margin:0 }',
		'.pps-cmp-t { display:table; width:100%; border-collapse:collapse; font-size:13px; margin:.7em 0 .3em } .pps-cmp-t th, .pps-cmp-t td { text-align:left; ' +
			'padding:.4em .6em .4em 0; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)); vertical-align:top; overflow-wrap:anywhere }',
		'.pps-cmp-t th { font-size:12px; font-weight:600; color:var(--pp-muted-fg, #5f6b7a) } .pps-cmp-t td:first-child { color:var(--pp-muted-fg, #5f6b7a); width:22% }',
		'.pps-cmp-t tr.d td:not(:first-child) { font-weight:600 } .pps-cmp-t tr.d td:first-child::after { content:" ≠"; color:var(--pp-warn-fg, #b45309); font-weight:700 }',
		'.pps-sum { display:flex; flex-wrap:wrap; gap:.4em; margin:.3em 0 .5em } .pps-sum span { font-size:12.5px; padding:.2em .65em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); font-variant-numeric:tabular-nums }',
		'.pps-cols { display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 230px), 1fr)); gap:.7em 1.2em }',
		'.pps-cols h5 { margin:.2em 0 .3em; font-size:12.5px; font-weight:650; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pps-cols ul { margin:0; padding:0; list-style:none; font-size:12.5px; max-height:14em; overflow:auto }',
		'.pps-cols li { padding:.18em 0; color:inherit; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.14)); overflow-wrap:anywhere }',
		'.pps-cols li code { font-size:11.5px; color:var(--pp-muted-fg, #5f6b7a) }',
		'.pps-note { font-size:12.5px; line-height:1.45; color:var(--pp-muted-fg, #5f6b7a); margin:.35em 0 0 }'
	]);
}

/* ---------------------------------------------------------------- pure helpers */
/* /opt/lantiq/image_version: the stock one is a banner framed by lines of dashes — the words inside, on one line */
function vendorLine(text) {
	if (typeof text !== 'string')
		return null;
	const l = text.split('\n').map(function(x) { return x.trim(); }).filter(function(x) { return x && !/^[-=_*#\s]+$/.test(x); });
	return l.length ? l.join(' · ') : null;
}

/* two package lists [{name, version}] -> { onlyA: [p], onlyB: [p], differ: [{name, a, b}], same: n } (each sorted by name) */
function diff(a, b) {
	const ma = {}, mb = {};
	(a || []).forEach(function(p) { if (p && p.name) ma[p.name] = p.version; });
	(b || []).forEach(function(p) { if (p && p.name) mb[p.name] = p.version; });
	const out = { onlyA: [], onlyB: [], differ: [], same: 0 };
	Object.keys(ma).sort().forEach(function(n) {
		if (!(n in mb)) out.onlyA.push({ name: n, version: ma[n] });
		else if (ma[n] !== mb[n]) out.differ.push({ name: n, a: ma[n], b: mb[n] });
		else out.same++;
	});
	Object.keys(mb).sort().forEach(function(n) { if (!(n in ma)) out.onlyB.push({ name: n, version: mb[n] }); });
	return out;
}

function mib(n) {
	return typeof n === 'number' && n >= 0 ? (n >= 1048576 ? (n / 1048576).toFixed(2) + ' MiB' : Math.round(n / 1024) + ' KiB') : null;
}

function pad2(n) {
	return (n < 10 ? '0' : '') + n;
}

function utc(s) {
	return typeof s === 'number' && s > 0 ? new Date(s * 1000).toISOString().replace('T', ' ').slice(0, 16) + ' UTC' : null;
}

function clock(ms) {
	const d = new Date(ms);
	return pad2(d.getHours()) + ':' + pad2(d.getMinutes()) + ':' + pad2(d.getSeconds());
}

function fsName(t) {
	return t === 'erofs' ? 'EROFS' : (t === 'squashfs' ? 'SquashFS' : (t || null));
}

function imageName(slot) {
	return 'image' + slot;
}

/* the facts of one document, as the rows the card and the comparison share: [ key, label, text, sub? ] */
function facts(doc) {
	const u = doc.uimage, r = doc.rootfs || {}, f = doc.files || {};
	const osr = gpon.releaseOf(f['/etc/openwrt_release']) || {}, pp = gpon.releaseOf(f['/etc/peterpon_release']) || {};
	const pk = Array.isArray(doc.packages) ? doc.packages : null;
	const kernel = u ? [ u.name || _('(no name)'), [ utc(u.created_s), mib(u.size) ].filter(function(x) { return x; }).join(' · ') ] : [ null ];
	return [
		[ 'kernel', _('Kernel'), kernel[0], kernel[1] ],
		[ 'crc', _('Kernel checksum'), u ? (u.data_crc_ok === true ? '✓ ' + _('correct') : (u.data_crc_ok === false ? '✗ ' + _('wrong') : null)) : null, null,
			u ? (u.data_crc_ok === true ? 'pps-ok' : (u.data_crc_ok === false ? 'pps-bad' : '')) : '' ],
		[ 'rootfs', _('Root filesystem'), r.type ? [ fsName(r.type), r.compression, mib(r.bytes) ].filter(function(x) { return x; }).join(' · ') : null,
			r.type && r.block_size ? _('blocks of %s').format(mib(r.block_size)) : null ],
		/* OpenWrt's own fields: since #742 the DESCRIPTION names Peter-Pon (the row below says it) — an older slot's describes OpenWrt */
		[ 'openwrt', 'OpenWrt', [ osr.DISTRIB_ID, osr.DISTRIB_RELEASE, osr.DISTRIB_REVISION ].filter(function(x) { return x; }).join(' ') ||
			osr.DISTRIB_DESCRIPTION || null, null ],
		[ 'peterpon', 'Peter-Pon', pp.PETERPON_REVISION ? pp.PETERPON_REVISION + (pp.PETERPON_BUILD_DATE ? ' · ' + pp.PETERPON_BUILD_DATE : '') : null ],
		[ 'vendor', _('Vendor image'), vendorLine(f['/opt/lantiq/image_version']) ],
		[ 'packages', _('Packages'), pk ? String(pk.length) : null ]
	];
}

/* ---------------------------------------------------------------- the inspector */
function inspector(o) {
	injectStyle();
	o = o || {};
	const S = [ 0, 1 ].map(function() { return { busy: false, reply: null, error: null, readAt: null, t0: 0, open: false, filter: '' }; });
	const parts = [ null, null ];
	let cmpOn = false, cmpNode = null, timer = null;

	function changed() {
		[ 0, 1 ].forEach(paint);
		paintCompare();
		if (o.onChange) o.onChange();
	}

	function tick() {
		let any = false;
		[ 0, 1 ].forEach(function(s) {
			if (S[s].busy && parts[s]) {
				any = true;
				const st = parts[s].querySelector('.pps-st');
				if (st) st.lastChild.textContent = _('Reading the flash… %s s').format(((Date.now() - S[s].t0) / 1000).toFixed(1));
			}
		});
		if (!any && timer) {
			window.clearInterval(timer);
			timer = null;
		}
	}

	function inspect(slot, force) {
		const st = S[slot];
		if (st.busy)
			return Promise.resolve();
		st.busy = true;
		st.error = null;
		st.t0 = Date.now();
		if (!timer) timer = window.setInterval(tick, 200);
		changed();
		return L.resolveDefault(callInspect(slot, !!force), { error: 'rpc' }).then(function(r) {
			st.busy = false;
			if (!r || r.error || !r.doc || !r.doc.slot_inspect) {
				st.error = (r && r.error) || 'failed';
				changed();
				return;
			}
			st.reply = r;
			st.readAt = Date.now() - (typeof r.age_s === 'number' ? r.age_s * 1000 : 0);
			changed();
		});
	}

	function btn(label, fn, cls) {
		return E('button', { 'type': 'button', 'class': 'btn cbi-button ' + (cls || 'cbi-button-neutral'), 'click': fn }, [ label ]);
	}

	function errText(e) {
		switch (e) {
		case 'no_slot': return _('This image\'s partition was not found.');
		case 'timeout': return _('The flash could not be read in time.');
		case 'bad_args': return _('The page requested an image that does not exist.');
		}
		return _('The image could not be read (%s).').format(e);
	}

	function pkgList(slot, doc) {
		const pk = Array.isArray(doc.packages) ? doc.packages : null;
		if (!pk)
			return E('p', { 'class': 'pps-note' }, [ doc.package_db ? _('The package list could not be read.') : _('This image keeps no package list (the stock firmware has none).') ]);
		const other = S[1 - slot].reply && S[1 - slot].reply.doc.slot_inspect;
		const om = {};
		const marking = cmpOn && other && Array.isArray(other.packages);
		if (marking)
			other.packages.forEach(function(p) { if (p && p.name) om[p.name] = p.version; });
		const count = E('span', {}, [ '' ]);
		const rows = pk.map(function(p) {
			const kind = !marking ? '' : (!(p.name in om) ? 'only' : (om[p.name] !== p.version ? 'differ' : ''));
			return E('tr', { 'class': kind, 'data-name': String(p.name).toLowerCase() }, [
				E('td', {}, [ p.name, kind === 'only' ? E('span', { 'class': 'pps-mk only' }, [ _('only here') ]) : '',
					kind === 'differ' ? E('span', { 'class': 'pps-mk differ', 'title': _('%s has %s').format(imageName(1 - slot), om[p.name]) }, [ _('other: %s').format(om[p.name]) ]) : '' ]),
				E('td', { 'class': 'v' }, [ p.version || '' ]) ]);
		});
		const input = E('input', { 'type': 'search', 'class': 'cbi-input-text', 'placeholder': _('Filter packages'), 'aria-label': _('Filter packages'), 'value': S[slot].filter });
		const apply = function() {
			const q = String(input.value || '').trim().toLowerCase();
			S[slot].filter = input.value;
			let n = 0;
			rows.forEach(function(r) { const hit = !q || r.getAttribute('data-name').indexOf(q) >= 0; r.hidden = !hit; if (hit) n++; });
			count.textContent = q ? _('%d of %d').format(n, rows.length) : _('%d packages').format(rows.length);
		};
		input.addEventListener('input', apply);
		apply();
		const d = gpon.details(_('Package list (%d)').format(pk.length), [
			E('div', { 'class': 'pps-filter' }, [ input, count ]),
			E('div', { 'class': 'pps-list' }, [ E('table', {}, rows) ])
		], { 'class': 'pps-pk', open: S[slot].open, key: slot, onToggle: function(k, open) { S[slot].open = open; } });
		return d;
	}

	function paint(slot) {
		const node = parts[slot];
		if (!node)
			return;
		const st = S[slot], r = st.reply;
		const bar = [];
		if (st.busy) {
			bar.push(E('span', { 'class': 'pps-st', 'role': 'status' }, [ E('i', { 'class': 'pps-spin', 'aria-hidden': 'true' }), _('Reading the flash… %s s').format('0.0') ]));
		}
		else {
			bar.push(r ? btn(_('Read again'), function() { inspect(slot, true); }) : btn(_('Inspect'), function() { inspect(slot, false); }, 'cbi-button-action'));
			if (st.error)
				bar.push(E('span', { 'class': 'pps-st err', 'role': 'status' }, [ errText(st.error) ]));
			else if (r) {
				const doc = r.doc.slot_inspect;
				const took = typeof doc.cost_ms === 'number' ? _('took %s s').format((doc.cost_ms / 1000).toFixed(1)) : null;
				bar.push(E('span', { 'class': 'pps-st', 'role': 'status' }, [ [ _('read at %s').format(clock(st.readAt)), r.cached ? _('saved answer') : null, took ]
					.filter(function(x) { return x; }).join(' · ') ]));
			}
			else
				bar.push(E('span', { 'class': 'pps-st' }, [ _('Reads this image from the flash: its kernel, release and packages (1-2 s).') ]));
		}
		const kids = [ E('div', { 'class': 'pps-bar' }, bar) ];
		if (r && !st.busy) {
			const doc = r.doc.slot_inspect;
			kids.push(E('h5', { 'class': 'pps-h' }, [ _('What the image holds, read from the flash') ]));
			kids.push(E('table', { 'class': 'pps-kv' }, facts(doc).filter(function(f) { return f[0] !== 'packages'; }).map(function(f) {
				return E('tr', { 'data-k': f[0] }, [ E('td', {}, [ f[1] ]), E('td', { 'class': f[4] || '' }, [ f[2] == null ? '—' : f[2], f[3] ? E('small', {}, [ f[3] ]) : '' ]) ]);
			})));
			const errs = (doc.errors || []).filter(function(e) { return typeof e === 'string'; });
			if (errs.length)
				kids.push(E('ul', { 'class': 'pps-errs' }, errs.map(function(e) { return E('li', {}, ERR_WORDS[e] ? [ ERR_WORDS[e] ] : [ _('A part could not be read:'), ' ', E('code', {}, [ e ]) ]); })));
			kids.push(pkgList(slot, doc));
		}
		ppt.content(node, kids.filter(Boolean));
	}

	function paintCompare() {
		if (!cmpNode)
			return;
		const a = S[0].reply && S[0].reply.doc.slot_inspect, b = S[1].reply && S[1].reply.doc.slot_inspect;
		const sw = gpon.switchCtl(cmpOn, _('Compare the two images'), function(on) { cmpOn = on; changed(); }, { disabled: !(a && b) });
		const head = [ sw ];
		if (!(a && b) && !S[0].busy && !S[1].busy)
			head.push(btn(_('Read both images'), function() {
				[ 0, 1 ].forEach(function(s) { if (!S[s].reply) inspect(s, false); });
				cmpOn = true;
			}));
		const kids = [ E('div', { 'class': 'pps-cmp-h' }, head) ];
		if (!(a && b))
			kids.push(E('p', { 'class': 'pps-note' }, [ _('Inspect both images to compare them.') ]));
		else if (cmpOn) {
			const fa = facts(a), fb = facts(b);
			kids.push(E('div', { 'class': 'pps-hscroll' }, [ E('table', { 'class': 'pps-cmp-t' }, [
				E('tr', {}, [ E('th', {}, [ '' ]), E('th', {}, [ imageName(0) ]), E('th', {}, [ imageName(1) ]) ])
			].concat(fa.map(function(f, i) {
				const va = [ f[2], f[3] ].filter(function(x) { return x; }).join(' · '), vb = [ fb[i][2], fb[i][3] ].filter(function(x) { return x; }).join(' · ');
				return E('tr', { 'class': va !== vb ? 'd' : '', 'data-k': f[0] }, [ E('td', {}, [ f[1] ]), E('td', {}, [ va || '—' ]), E('td', {}, [ vb || '—' ]) ]);
			}))) ]));
			const pa = Array.isArray(a.packages) ? a.packages : null, pb = Array.isArray(b.packages) ? b.packages : null;
			if (pa && pb) {
				const d = diff(pa, pb);
				kids.push(E('div', { 'class': 'pps-sum' }, [
					E('span', {}, [ _('Only in %s: %d').format(imageName(0), d.onlyA.length) ]),
					E('span', {}, [ _('Only in %s: %d').format(imageName(1), d.onlyB.length) ]),
					E('span', {}, [ _('Different versions: %d').format(d.differ.length) ]),
					E('span', {}, [ _('The same: %d').format(d.same) ]) ]));
				const col = function(title, list, fmt) {
					return E('div', {}, [ E('h5', {}, [ title ]), list.length ? E('ul', {}, list.map(fmt)) : E('p', { 'class': 'pps-note' }, [ _('none') ]) ]);
				};
				kids.push(E('div', { 'class': 'pps-cols' }, [
					col(_('Only in %s').format(imageName(0)), d.onlyA, function(p) { return E('li', {}, [ p.name, ' ', E('code', {}, [ p.version || '' ]) ]); }),
					col(_('Only in %s').format(imageName(1)), d.onlyB, function(p) { return E('li', {}, [ p.name, ' ', E('code', {}, [ p.version || '' ]) ]); }),
					col(_('Different versions'), d.differ, function(p) { return E('li', {}, [ p.name, ' ', E('code', {}, [ p.a + ' → ' + p.b ]) ]); })
				]));
				kids.push(E('p', { 'class': 'pps-note' }, [ _('The package lists above mark the same rows.') ]));
			}
			else
				kids.push(E('p', { 'class': 'pps-note' }, [ !pa && !pb ? _('Neither image keeps a package list, so only the facts above can be compared.')
					: _('%s keeps no package list (the stock firmware has none), so the packages cannot be compared.').format(imageName(pa ? 1 : 0)) ]));
		}
		ppt.content(cmpNode, kids.filter(Boolean));
	}

	return {
		part: function(slot) {
			if (!parts[slot]) {
				parts[slot] = E('div', { 'class': 'pps-i', 'data-slot': String(slot) });
				paint(slot);
			}
			return parts[slot];
		},
		compare: function() {
			if (!cmpNode) {
				cmpNode = E('div', { 'class': 'pps-cmp' });
				paintCompare();
			}
			return cmpNode;
		},
		inspect: inspect,
		state: function(slot) { return S[slot]; }
	};
}

return baseclass.extend({
	inspector: inspector
});
