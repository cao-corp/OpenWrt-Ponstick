'use strict';
'require view';
'require uci';
'require ui';
'require tools.gpon as gpon';
'require tools.pp_pages as ppg';
'require tools.pp_models as ppmod';
'require tools.pp_theme as ppt';

/*
 * GPON › ONT Profile — an Expert page — what the module presents to the OLT, row by row, and the owner's CUSTOM PROFILES (W1345: the
 * r684 identity pages' design §3 / §6; the backend contract W1334 §5.5 "THE TABLES" and §5.6 "the custom profile", "Writers",
 * "Status and the page"). Top to bottom:
 *  · the one-time notice of the identity settings an update reset (gpon.identityNotice) and "How identity works" (gpon.identityHow,
 *    collapsed: the page's one long explanation, the same text ONU Configuration offers);
 *  · MODEL — the model in force, how it was chosen (detected / chosen on this module / a custom profile on its base), its grade and
 *    evidence; read-only: the chooser is ONU Configuration's (link). The model documents installed from a profile file are listed
 *    with "Remove" (luci.gpon profile_remove; the backend refuses one a setting names and says which);
 *  · CUSTOM PROFILES (its title and lead the tables' group `profiles`: the place a first-boot notice row names) — the unit's UCI
 *    sections `config profile 'u_NAME'` (several; the name made from the label, unique, `u_` + 1-22
 *    of a-z0-9_): label, base, "in use"; Use / Stop using it (gpon.onu.persona = the section / `auto`), Edit, Delete (asks first, lists
 *    its values; the one in use: persona back to `auto` in the same Save); "Create a custom profile" (its label, its base: the
 *    detected model or a named one);
 *  · THE ROWS — every row of the identity's tables (key_forms profile.cells[], in their order) joined by id with persona.cells[] (of
 *    omcid's profile_resolve of the page's draft while a custom profile is edited) — gpon.identityRows —, under the tables' groups
 *    (key_forms profile.groups[]; a group no row sits in is not drawn here — `profiles` is the section above), each gpon.cellRow.
 *    Its home decides: a common row's — and uni_type's (design §7.2) — is ONU Configuration › What the OLT sees (read-only here;
 *    ONE line at the top of the group links there, a single such row carries the link itself); the other shape rows'
 *    (kind shape: gpon.onu.veip_layout, pon_slot, ip_hosts, mib_file) is this page (the switch "Set on this unit"); every other
 *    row's is the custom profile being
 *    edited (the switch "Set in the custom profile": its `list cell` / `list policy` item) — with none edited, read-only, no link
 *    of their own (the table's head says to edit a custom profile; a row keeps a link only when it leads to another page). The rows whose model value is not known and that show nothing (no value in force, none
 *    set) fold, per group, into one line "N values this model does not state" at the group's foot that opens them (open or
 *    closed is the viewer's, kept across redraws, never saved); a row with a value or an owner's value is never folded. Under
 *    their groups, the profile's row lists (`list class` / `attr` / `answer`, THE row grammar of omng_prof_rows through
 *    gpon.rowParse / rowFormat) and its evidence switches (`list fact`: +LAYER.KIND applies a held fact, -LAYER.KIND sets one
 *    aside; LAYER model | family, the fact's scope); the
 *    suggestions omcid offers from what the OLT asked ("From this line") add answer rows;
 *  · "Remove every value set here" — a dialog lists every value of the owner (the six values set on this unit, every custom profile
 *    and its items) and, confirmed, deletes them (persona back to `auto` when it named a profile) — staged, saved by the footer;
 *  · WHAT THE OLT WILL SEE (the aside: the rows that differ from now, what Save & Apply does, "Try it first" — the journal's trial
 *    of the draft), SHARE (download the profile in force; upload a file: its plan — the model it installs and the values set on
 *    this unit that stay and replace that model's, overridesNote — then its trial).
 * SAVE: LuCI's footer (D39). handleSave writes the staged changes (uci.set / uci.unset / uci.add / uci.remove, then uci.save): the
 *   edited sections, the created and deleted ones, gpon.onu.persona, the shape options, the removals; Save & Apply then LuCI's apply,
 *   never after a refused save (a row switched on with nothing set, a value its form refuses).
 * THE DRAFT (profile_resolve {set}, W1334 §5.6): the shape options and removals as "gpon.onu.OPTION", the custom profile being
 *   edited as "gpon.u_NAME.OPTION" with gpon.onu.persona = that profile (omcid takes the keys of the ONE section the draft's persona
 *   names) — so while a profile is edited the rows and the aside show it IN USE, which the aside says when it is not.
 * Reads: uci gpon (+ uci changes); luci.gpon key_forms (the identity's tables, every row's form), apply_caps, profile_get,
 *   profile_preview, profile_library (the models' labels and service points), mib_templates, olt_asked, identity_notice; omci.agent
 *   page. Writes: uci gpon (the footer); luci.gpon profile_try, profile_import_try, profile_remove, identity_notice_dismiss;
 *   omci.agent confirm / revert (the trial bar).
 * ⚠ LIMITATIONS: without omcid's answer the rows carry the identity table's static half (no model value: "not known now"); without
 *   key_forms' profile tables (an older config_onu) the page has no groups to draw and says so. The entity names of a row's class
 *   come from the olt_asked ledger (a class the OLT never addressed shows its number).
 */

/* PROFILE-OPTS BEGIN — the options this page writes, by their registry key (gpon_keys_check.py K1 / K10, luci_ui_mode_check.py and
 * luci_local_render.py read this block as JSON): the shape rows' gpon.onu options whose home is this page (design §7.2: all but
 * uni_type, What the OLT sees' — the page that edited each in r682) and a custom profile's
 * options under their TYPE key (W1334 §5.6: gpon.@profile.OPTION; the page writes gpon.u_NAME.OPTION), plus gpon.onu.persona (Use /
 * Stop using it / Delete / Remove every value set here). The six common options are ONU Configuration's: written here only by
 * "Remove every value set here" (design §3.6). */
const PROFILE_OPTS = {
	"gpon.onu.persona": { "what": "choice" },
	"gpon.onu.veip_layout": { "what": "shape" },
	"gpon.onu.pon_slot": { "what": "shape" },
	"gpon.onu.ip_hosts": { "what": "shape" },
	"gpon.onu.mib_file": { "what": "shape" },
	"gpon.@profile.label": { "what": "profile" },
	"gpon.@profile.base": { "what": "profile" },
	"gpon.@profile.cell": { "what": "profile", "list": true },
	"gpon.@profile.policy": { "what": "profile", "list": true },
	"gpon.@profile.class": { "what": "profile", "list": true, "row": "class" },
	"gpon.@profile.attr": { "what": "profile", "list": true, "row": "attr" },
	"gpon.@profile.answer": { "what": "profile", "list": true, "row": "answer" },
	"gpon.@profile.fact": { "what": "profile", "list": true }
};
/* PROFILE-OPTS END */

const LISTS = [ 'cell', 'policy', 'class', 'attr', 'answer', 'fact' ];
const ROW_LISTS = [ 'class', 'attr', 'answer' ];

function str(v) { return (v == null) ? '' : String(v); }
function arr(v) { return Array.isArray(v) ? v.map(String) : (v == null || v === '') ? [] : [ String(v) ]; }
function num(s, lo, hi) {
	const t = str(s).trim();
	return (/^[0-9]{1,5}$/.test(t) && +t >= lo && +t <= hi) ? +t : null;
}
function hex4(n) { return '0x' + ('000' + (+n).toString(16)).slice(-4); }
/* the link to the home of the rows ONU Configuration › What the OLT sees edits */
function onuLink() { return { href: L.url('admin/gpon/config_onu') + '#ident', text: _('Change on ONU Configuration › What the OLT sees') }; }

/* W1334 §5.6: a profile section's name — `u_` + 1 to 22 of a-z0-9_, made from the label, unique among the unit's sections */
function sectionName(label, taken) {
	let base = String(label || '').toLowerCase().replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 22).replace(/_+$/, '');
	if (!base)
		base = 'profile';
	let name = 'u_' + base, n = 2;
	while (taken(name)) {
		const tail = '_' + n++;
		name = 'u_' + base.slice(0, 22 - tail.length).replace(/_+$/, '') + tail;
	}
	return name;
}

/* an item of `list cell` / `list policy`: KEY=VALUE (a blank inside a value is written \x20: an item holds no blank, W1334 §5.6) */
function itemKey(t) { const i = str(t).indexOf('='); return (i > 0) ? str(t).slice(0, i) : null; }
function itemValue(t) { const i = str(t).indexOf('='); return (i > 0) ? str(t).slice(i + 1).replace(/\\x20/g, ' ') : null; }
function itemOf(key, value) { return key + '=' + str(value).replace(/ /g, '\\x20'); }

function injectStyle() {
	ppt.css('gpp', [
		'.gpp-top { display:flex; flex-wrap:wrap; align-items:baseline; gap:.3em 1em; margin:0 0 .4em }',
		'.gpp-sum { font-weight:600 }',
		'.gpp-model-name { font-size:1.15em; font-weight:650; overflow-wrap:anywhere; min-width:0 }',
		'.gpp-line { margin:.45em 0; line-height:1.5 }',
		'.gpp-row { display:flex; flex-wrap:wrap; align-items:center; gap:.4em .8em; margin:.55em 0 }',
		'.gpp-row > label { font-weight:600 }',
		'.gpp-row > select { flex:0 1 22em; min-width:0; max-width:100% }',
		'.gpp-cells { display:flex; flex-direction:column; gap:1em; margin:.4em 0 .8em }',
		'.gpp-cells > .gpon-cell { padding-bottom:.8em; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.18)) }',
		'.gpp-ed { display:grid; grid-template-columns:repeat(auto-fit, minmax(min(100%, 13em), 1fr)); gap:.6em 1em; align-items:start }',
		'.gpp-f { display:flex; flex-direction:column; gap:.25em; min-width:0 }',
		'.gpp-f > label { font-weight:600; font-size:92% }',
		'.gpp-f input[type="text"], .gpp-f select { width:100% !important; max-width:100% !important; min-width:0; box-sizing:border-box }',
		'.gpp-f-wide { grid-column:1 / -1 }',
		'.gpp-bits { display:flex; flex-wrap:wrap; gap:.25em .7em; margin-top:.2em }',
		'.gpp-bits label { display:inline-flex; align-items:center; gap:.25em; font-weight:normal; cursor:pointer; min-width:2.6em }',
		'.gpp-bits label.gpp-seen { font-weight:700 }',
		'.gpp-err { color:var(--pp-err-fg, var(--error-color-high, #c62828)); font-size:92% }',
		'.gpp-err:empty { display:none }',
		'.gpp-help { font-size:92%; color:var(--pp-muted-fg, #5f6b7a); line-height:1.45 }',
		'.gpp-facts { list-style:none; margin:.2em 0 0; padding:0 } .gpp-facts > li { display:flex; flex-wrap:wrap; gap:.3em .8em; ' +
			'align-items:center; margin:.3em 0; color:inherit }',
		'.gpp-facts > li > span { flex:1 1 14em; min-width:0 }',
		'.gpp-profs { list-style:none; margin:.4em 0; padding:0; display:flex; flex-direction:column; gap:.5em }',
		'.gpp-profs > li { display:flex; flex-wrap:wrap; gap:.4em .8em; align-items:center; margin:0; padding:.5em .7em; color:inherit; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); border-radius:10px }',
		'.gpp-profs > li > div { flex:1 1 14em; min-width:0 } .gpp-profs > li[data-editing="1"] { border-width:2px }',
		'.gpp-sug { list-style:none; margin:.4em 0 0; padding:0; display:flex; flex-direction:column; gap:.55em }',
		'.gpp-sug > li { border:1px solid var(--border-color-medium, rgba(127,127,127,.3)); border-radius:12px; padding:.55em .8em; ' +
			'display:flex; flex-wrap:wrap; gap:.4em .9em; align-items:center; color:inherit; margin:0 }',
		'.gpp-sug > li > div { flex:1 1 16em; min-width:0 }',
		'.gpp-sug p { margin:.15em 0; line-height:1.45 }',
		'.gpp-acts { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:.6em 0 }',
		'.gpp-pv-sum { font-weight:600; margin:.2em 0 .5em }',
		'.gpp-pv .ppg-kv td:first-child { width:40% }',
		'.gpp-plan { margin:.6em 0 0; line-height:1.45 }',
		'.gpp-try { margin:.7em 0 .9em; padding:.7em 0; border-top:1px solid var(--border-color-low, rgba(127,127,127,.2)); ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'.gpp-dlg-f { display:flex; flex-direction:column; gap:.3em; margin:.6em 0 }',
		'.gpp-dlg-f > label { font-weight:600 }',
		'.gpp-dlg-f input[type="text"], .gpp-dlg-f select { width:100% !important; max-width:30em !important; box-sizing:border-box }',
		'.gpp-rm-list { margin:.3em 0 .3em 1.2em; padding:0 } .gpp-rm-list li { color:inherit; overflow-wrap:anywhere }'
	]);
}

/* ---------------------------------------------------------------- words (one place each) */
function rowTitle(kind) {
	return { answer: _('Fixed answer'), attr: _('Attribute'), 'class': _('Entity class') }[kind] || kind;
}

function actionWord(a) {
	switch (a) {
	case 'create': return _('Create', 'an OLT request');
	case 'delete': return _('Delete', 'an OLT request');
	case 'set': return _('Set', 'an OLT request');
	case 'get': return _('Read', 'an OLT request');
	case 'get_next': return _('Read a table', 'an OLT request');
	case 'get_current_data': return _('Read counters', 'an OLT request');
	case 'set_table': return _('Set a table', 'an OLT request');
	case 'test': return _('Test', 'an OLT request');
	}
	return String(a);
}

function resultWord(r) {
	switch (+r) {
	case 0: return _('0: done');
	case 1: return _('1: processing error');
	case 2: return _('2: not supported');
	case 3: return _('3: parameter error');
	case 4: return _('4: unknown entity');
	case 5: return _('5: unknown instance');
	case 6: return _('6: busy');
	case 7: return _('7: instance exists');
	case 9: return _('9: attributes failed');
	}
	return String(r);
}

/* an attribute row's access in words: `absent` HIDES the attribute from the OLT (its Get, Set and upload) — the module keeps it and
 * runs on it as before */
function accessWord(a) {
	return { r: _('read only'), rw: _('writable'), absent: _('hidden from the OLT'), present: _('present') }[a] || String(a);
}

/* why the module did not apply a row of the custom profile (omcid's owner.changes[].why, fixed texts) in the page's words; another
 * text (the row parser's own words) as the module wrote it */
function rowWhy(w) {
	const t = str(w);
	return {
		'the module\'s class does not let the OLT read that attribute': _('the module\'s class does not let the OLT read that attribute'),
		'the model states that class per OLT': _('the model states that class per OLT'),
		'the model states that class itself': _('the model states that class itself'),
		'an earlier row already names it': _('an earlier row already names it'),
		'the module does not model that class': _('the module does not model that class'),
		'that class has no such attribute': _('that class has no such attribute'),
		'there are more rows than the option holds': _('there are more rows than the list holds')
	}[t] || t;
}

/* a persona in words */
function modelLabel(pe) {
	if (!pe)
		return null;
	if (pe.name)
		return String(pe.label || pe.name);
	return (pe.family && pe.family.maker) ? _('a generic %s ONT').format(String(pe.family.maker)) : _('a generic ONT');
}

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('gpon'),
			gpon.loadKeyForms(),
			L.resolveDefault(gpon.callApplyCaps(), {}),
			gpon.profileGet(null),
			L.resolveDefault(gpon.callAgentPage(), null),
			L.resolveDefault(gpon.callMibTemplates(), null),
			L.resolveDefault(gpon.callOltAsked(), null),
			L.resolveDefault(uci.changes(), {}),
			L.resolveDefault(gpon.callIdentityNotice(), null)      /* W1345: the one-time notice of the identity settings an update reset */
		]);
	},

	/* ---------------------------------------------------------------- the page's state: the saved settings and what is staged */
	setNow: function(pg) {
		this.now = (pg && pg.running && pg.persona) ? pg.persona : null;
		this.running = !!this.now;
	},

	/* the unit's custom profiles as the page holds them: { name, label, base, lists {cell, policy, class, attr, answer, fact}, isNew,
	 * deleted }, from UCI; the persona option; the shape options; the six common options' removal (Remove every value set here) */
	loadFromUci: function() {
		const self = this;
		this.profiles = uci.sections('gpon', 'profile').map(function(x) {
			const p = { name: x['.name'], label: str(x.label != null ? x.label : x['.name']), base: str(x.base || 'auto'), lists: {} };
			LISTS.forEach(function(l) { p.lists[l] = arr(x[l]); });
			return p;
		});
		this.persona = str(uci.get('gpon', 'onu', 'persona'));
		this.shape = {};
		this.shapeOpts().forEach(function(o) { self.shape[o] = str(uci.get('gpon', 'onu', o)); });
		this.dropCommon = false;
		this.editing = null;
		this.saved = this.snapshot();
	},

	shapeOpts: function() {
		return Object.keys(PROFILE_OPTS).filter(function(k) { return PROFILE_OPTS[k].what === 'shape'; }).map(function(k) { return k.split('.')[2]; });
	},

	commonOpts: function() {
		const t = this.tables;
		return ((t && t.cells) || []).filter(function(c) { return c && c.common && c.place && c.place.store === 'unit'; })
			.map(function(c) { return str(c.place.uci).split('.')[2]; }).filter(function(o) { return o; });
	},

	snapshot: function() {
		return JSON.stringify({ p: this.profiles.map(function(p) { return [ p.name, p.label, p.base, p.lists, !!p.deleted ]; }), persona: this.persona,
			shape: this.shape, drop: this.dropCommon });
	},
	dirty: function() { return this.snapshot() !== this.saved; },

	profile: function(name) { return this.profiles.filter(function(p) { return p.name === name && !p.deleted; })[0] || null; },
	live: function() { return this.profiles.filter(function(p) { return !p.deleted; }); },

	/* ---------------------------------------------------------------- the draft (W1334 §5.6) and omcid's resolve of it */
	draftSet: function() {
		const self = this, set = {}, saved = JSON.parse(this.saved);
		const ed = this.editing ? this.profile(this.editing) : null;
		const persona = ed ? ed.name : this.persona;
		if (persona !== str(uci.get('gpon', 'onu', 'persona')))
			set['gpon.onu.persona'] = persona;
		this.shapeOpts().forEach(function(o) {
			if (self.shape[o] !== saved.shape[o])
				set['gpon.onu.' + o] = self.shape[o];
		});
		if (this.dropCommon)
			this.commonOpts().forEach(function(o) { set['gpon.onu.' + o] = ''; });
		if (ed) {
			set['gpon.' + ed.name + '.label'] = ed.label;
			set['gpon.' + ed.name + '.base'] = ed.base;
			LISTS.forEach(function(l) { set['gpon.' + ed.name + '.' + l] = ed.lists[l].slice(); });
		}
		return set;
	},

	refreshPreview: function(immediate) {
		const self = this;
		this.drawTop();
		if (!this.running) {
			this.mode = 'down';
			this.drawAside();
			return;
		}
		const set = this.draftSet(), key = JSON.stringify(set);
		this.wantKey = key;
		if (this.cache[key])
			return this.gotPreview(key, this.cache[key]);
		this.mode = 'wait';
		this.drawAside();
		const fb = { ok: false, code: 'failed', error: _('no answer') };
		const p = immediate ? L.resolveDefault(gpon.callProfilePreview(set), fb) : this.ask(set);
		return p.then(function(r) {
			if (r && r.ok === true)
				self.cache[key] = r;
			if (self.wantKey === key)
				self.gotPreview(key, r);
		});
	},

	gotPreview: function(key, r) {
		this.preview = r || null;
		if (r && r.ok === true) {
			this.mode = 'ok';
			this.then = r.persona || null;
		}
		else if (r && r.code === 'not_running') {
			this.mode = 'down';
			this.running = false;
		}
		else
			this.mode = 'error';
		/* the rows are drawn again only when what they show changed (another profile edited, its base, the model): never while
		 * the owner types — the focus stays where it is */
		const tk = this.tableKey();
		if (tk !== this.drawnKey)
			this.drawRows();
		else
			this.rowStates();
		this.drawAside();
		this.drawLine();
	},

	/* the persona the rows show: the draft's resolve while it answers, else the one in force */
	pe: function() { return (this.mode === 'ok' && this.then) ? this.then : this.now; },

	tableKey: function() {
		const ed = this.editing ? this.profile(this.editing) : null;
		return JSON.stringify([ this.editing, ed ? ed.base : null, this.persona, (this.pe() || {}).name || null, this.mode === 'ok' ]);
	},

	changed: function() {
		this.drawTop();
		this.drawProfiles();
		this.refreshPreview(false);
	},

	/* ---------------------------------------------------------------- the rows (design §3.5) */
	/* every row: the identity's tables joined by id with the resolve's / the status' cells[] (gpon.identityRows; omcid down: the
	 * static half alone) */
	rows: function() {
		return gpon.identityRows(this.pe());
	},

	/* a row's choices: mib_file's shipped templates, else cellRow's (a policy row's words, else its form's) */
	choicesOf: function(c) {
		if (c.id === 'shape.template' && this.mt && Array.isArray(this.mt.templates))
			return this.mt.templates.map(function(t) {
				const port = t.veip ? 'VEIP' : t.pptp_uni ? (t.pptp_uni > 1 ? _('%d Ethernet ports').format(t.pptp_uni) : _('1 Ethernet port')) : '—';
				return [ String(t.file), String(t.file) + ' (' + port + ')' ];
			});
		return null;
	},

	/* a number's switches: the row's bits in the identity tables (iop_mask: GPON_KEY_BITS' rows) */
	bitsOf: function(c) {
		const st = ((this.tables && this.tables.cells) || []).filter(function(x) { return x.id === c.id; })[0];
		return (st && st.bits.length) ? st.bits : null;
	},

	/* a row's help: the text of the option the table names as its home (W1334 §5.5: a row's own help is none where that option
	 * has its guide text), else the identity table's own */
	helpOf: function(c) {
		const u = /^gpon\.onu\.[a-z0-9_]+$/.test(str(c.home)) ? str(c.home) : null;
		return (u && gpon.keyText(u)) || c.help || '';
	},

	/* the value stored at a row's home as the page holds it (null: none) */
	homeValue: function(c) {
		const h = c.place || {};
		if (h.store === 'unit') {
			const o = str(h.uci).split('.')[2];
			if (this.shape[o] != null)
				return this.shape[o] !== '' ? this.shape[o] : null;
			return null;
		}
		const ed = this.editing ? this.profile(this.editing) : null;
		if (!ed || !h.list)
			return null;
		const it = (ed.lists[h.list] || []).filter(function(t) { return itemKey(t) === str(h.key); })[0];
		return it != null ? itemValue(it) : null;
	},

	/* a row's widget changed: its value to its home (the shape option, or the edited profile's item) */
	setHome: function(c, v) {
		const h = c.place || {};
		if (h.store === 'unit') {
			this.shape[str(h.uci).split('.')[2]] = str(v);
		}
		else {
			const ed = this.editing ? this.profile(this.editing) : null;
			if (!ed || !h.list)
				return;
			const key = str(h.key), list = ed.lists[h.list] || [];
			const at = list.map(itemKey).indexOf(key);
			if (v === '' || v == null) {
				if (at >= 0)
					list.splice(at, 1);
			}
			else if (at >= 0)
				list[at] = itemOf(key, v);
			else
				list.push(itemOf(key, v));
			ed.lists[h.list] = list;
		}
		this.changed();
	},

	/* a row folded under "N values this model does not state" (the coordinator's review, 2026-11-18): the model's value not known
	 * and nothing shown — no value in force, no owner's value, none stored at its home on this page */
	foldable: function(c) {
		const m = c.model, f = c.in_force;
		if (!m || m.state !== 'not known' || c.owner)
			return false;
		if (f && (f.from === 'unit' || f.from === 'profile' || (f.value != null && f.value !== '')))
			return false;
		const h = c.place || {}, o = str(h.uci).split('.')[2];
		if (h.store === 'unit' && this.shape[o] == null && str(uci.get('gpon', 'onu', o)) !== '')
			return false;                    /* (a common option set on this unit: never hidden, whatever the status says) */
		return this.homeValue(c) == null;
	},

	/* o.noLink: the group's one line carries the link to the row's home (rows homed on ONU Configuration) */
	rowNode: function(c, o) {
		const self = this, h = c.place || {};
		const expert = true;
		const there = gpon.onuDraws(c);
		const editable = !there && ((h.store === 'unit') || (h.store === 'profile' && !!this.editing));
		if (there)
			return gpon.cellRow(c, { home: false, expert: expert, help: this.helpOf(c), choices: this.choicesOf(c),
				link: (o && o.noLink) ? null : onuLink() });
		if (!editable)
			return gpon.cellRow(c, { home: false, expert: expert, help: this.helpOf(c), choices: this.choicesOf(c) });
		/* (no validator passed: cellRow judges a value by the row's own form — the identity table's, key_forms') */
		const node = gpon.cellRow(c, { home: true, expert: expert, help: this.helpOf(c), value: this.homeValue(c), choices: this.choicesOf(c),
			bits: this.bitsOf(c) });
		const w = L.dom.findClassInstance(node);
		const sync = function() { self.setHome(c, w.getValue()); };
		node.addEventListener('widget-change', sync);
		node.addEventListener('input', function() { if (w.sw && w.sw.checked) sync(); });
		node.addEventListener('change', function() { if (w.sw && w.sw.checked) sync(); });
		this.widgets.push(w);
		return node;
	},

	/* the groups and their rows */
	drawRows: function() {
		const self = this;
		if (!this.rowsBox)
			return;
		this.drawnKey = this.tableKey();
		this.widgets = [];
		const all = (this.tables && this.tables.groups) || [];
		if (!all.length) {
			L.dom.content(this.rowsBox, [ gpon.notice('warn', [ E('p', {}, [ _('The module did not give the identity\'s tables: the rows cannot be drawn. Reload the page; if it stays so, the firmware is older than this page.') ]) ]) ]);
			return;
		}
		const rows = this.rows();
		const groups = all.filter(function(g) { return rows.some(function(c) { return c && c.group === g.id; }); });
		const ed = this.editing ? this.profile(this.editing) : null;
		const head = ed ? E('p', { 'class': 'gpp-line' }, [ _('Editing the custom profile %s.').format(ed.label) ])
			: this.live().length ? E('p', { 'class': 'gpp-line' }, [ _('Edit a custom profile to change these.') ])
			: E('p', { 'class': 'gpp-line' }, [ _('Create a custom profile to change these.') ]);
		/* per group: the rows in the tables' order — those homed on ONU Configuration under ONE line linking there (when more than
		 * one; a single such row keeps its own link) —, then the rows the model does not state folded into one line that opens
		 * them. The fold's state is the viewer's (this.folds, kept across redraws of this view, never saved) */
		const secs = groups.map(function(g) {
			const mine = rows.filter(function(c) { return c && c.group === g.id; });
			const fold = mine.filter(function(c) { return self.foldable(c); });
			const shown = mine.filter(function(c) { return fold.indexOf(c) < 0; });
			const onu = shown.filter(function(c) { return gpon.onuDraws(c); }).length > 1;
			const cells = [];
			let linked = false;
			shown.forEach(function(c) {
				if (onu && gpon.onuDraws(c) && !linked) {
					linked = true;
					const l = onuLink();
					cells.push(E('p', { 'class': 'gpon-cell-src gpp-home-link', 'data-home-link': 'onu' }, [ E('a', { 'href': l.href }, [ l.text ]) ]));
				}
				cells.push(self.rowNode(c, { noLink: onu }));
			});
			if (fold.length)
				cells.push(gpon.details(N_(fold.length, '%d value this model does not state', '%d values this model does not state').format(fold.length),
					[ E('div', { 'class': 'gpp-cells' }, fold.map(function(c) { return self.rowNode(c, { noLink: false }); })) ],
					{ 'class': 'gpp-fold', open: !!self.folds[g.id], key: g.id, onToggle: function(k, open) { self.folds[k] = open; } }));
			const kids = [ E('div', { 'class': 'gpp-cells' }, cells) ];
			if (g.id === 'answers')
				kids.push(self.factsBox(), self.listsBox());
			return ppg.section({ id: g.id, title: g.title, lead: g.lead, body: kids });
		});
		L.dom.content(this.rowsBox, [ head ].concat(secs, [ this.removeAllBox() ]));
	},

	/* ---------------------------------------------------------------- the evidence switches (`list fact`, design §3.5) */
	factsBox: function() {
		const self = this, pe = this.pe(), ed = this.editing ? this.profile(this.editing) : null;
		const names = {};
		((this.tables && this.tables.facts) || []).forEach(function(f) { names[f.kind] = f.name || f.kind; });
		const facts = ((pe && pe.facts) || []).filter(function(f) { return f && f.kind && names[f.kind]; });
		if (!facts.length)
			return '';
		const items = facts.map(function(f) {
			/* the switch names the layer that states the fact and its kind (W1334 §5.6 `list fact`: +LAYER.KIND applies a held
			 * statement, -LAYER.KIND sets one aside; LAYER model | family) */
			const key = str(f.scope || 'model') + '.' + str(f.kind);
			const item = ed ? (ed.lists.fact || []).filter(function(t) { return t.slice(1) === key; })[0] : null;
			const state = item ? ((item.charAt(0) === '+') ? _('applied by the custom profile') : _('set aside by the custom profile'))
				: gpon.factHeld(f) ? _('held: not confirmed for this model') : _('in force');
			let b = '';
			const put = function(v) {
				ed.lists.fact = (ed.lists.fact || []).filter(function(t) { return t.slice(1) !== key; }).concat(v ? [ v ] : []);
				self.changed();
				self.drawRows();
			};
			if (ed && item)
				b = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-neutral', 'click': function() { put(null); } }, [ _('Back to the model\'s') ]);
			else if (ed && gpon.factHeld(f))
				b = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-neutral', 'click': function() { put('+' + key); } }, [ _('Apply') ]);
			else if (ed)
				b = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-neutral', 'click': function() { put('-' + key); } }, [ _('Set aside') ]);
			const lw = (f.scope === 'family') ? gpon.layerWords('family', pe) : null;
			return E('li', { 'data-fact': key }, [ E('span', {}, [ names[f.kind], lw ? ' (' + lw.tag + ')' : '', ' · ', state ]), b ]);
		});
		return E('div', {}, [ E('h4', {}, [ _('Evidence switches') ]), E('ul', { 'class': 'gpp-facts' }, items) ]);
	},

	/* ---------------------------------------------------------------- the row lists (`list class` / `attr` / `answer`) */
	/* the edited profile's rows; with none edited, the profile in use's, read-only */
	listsBox: function() {
		const self = this, ed = this.editing ? this.profile(this.editing) : null;
		const src = ed || this.profile(this.persona);
		/* with no profile edited, ONE line for the three lists (the coordinator's review 2026-11-18, E), not one under each */
		const box = E('div', {}, ed ? [] : [ E('p', { 'class': 'gpp-line', 'data-rows-note': '' }, [
			_('Edit a custom profile to add an entity class, an attribute or a fixed answer.') ]) ]);
		ROW_LISTS.forEach(function(kind) {
			const items = src ? src.lists[kind] : [];
			const list = ppg.itemList({ label: rowTitle(kind), empty: ed ? _('None: the model\'s apply.') : null,
				add: ed ? { label: _('Add'), kinds: function() { return (ed.lists[kind].length < 32) ? [ { id: kind, label: rowTitle(kind) } ] : []; },
					onAdd: function() { self.addRow(kind, null, true, null); } } : null });
			self.lists[kind] = list;
			items.forEach(function(t) { list.add(self.cardOf({ kind: kind, text: t, parts: gpon.rowParse(kind, t), edited: false }), false); });
			box.appendChild(E('div', { 'data-rows': kind }, [ E('div', { 'class': 'gpp-row' }, [ E('strong', {}, [ rowTitle(kind) ]),
				list.addButton || '' ]), list.node ]));
		});
		return box;
	},

	defaultParts: function(kind) {
		switch (kind) {
		case 'answer': return { kind: kind, cls: null, action: 'get', inst: null, mask: 0, result: null };
		case 'attr': return { kind: kind, cls: null, attr: 1, access: 'r' };
		case 'class': return { kind: kind, cls: null, access: 'absent' };
		}
		return null;
	},

	/* a row block: { kind, text (the stored or formatted item), parts, edited, from } — the item list is the edited profile's */
	addRow: function(kind, parts, focus, from) {
		const ed = this.editing ? this.profile(this.editing) : null;
		if (!ed)
			return null;
		const b = { kind: kind, text: '', parts: parts || this.defaultParts(kind), edited: true, fresh: true, from: from };
		const card = this.cardOf(b);
		this.lists[kind].add(card, !!focus);
		this.syncRows(kind);
		return b;
	},

	rowComplete: function(b) {
		return !!(b.parts && gpon.rowFormat(b.parts) && (b.kind !== 'answer' || b.parts.result != null));
	},

	/* the edited profile's items of a list, from its cards (an incomplete row is left out: Save refuses while one is) */
	syncRows: function(kind) {
		const ed = this.editing ? this.profile(this.editing) : null;
		const l = this.lists[kind];
		if (!ed || !l)
			return;
		const self = this;
		ed.lists[kind] = l.cards().map(function(c) { return c.block; }).filter(function(b) { return b && self.rowComplete(b); })
			.map(function(b) { return b.edited ? gpon.rowFormat(b.parts) : b.text; });
		this.changed();
	},

	faceOf: function(b) {
		const p = b.parts || {}, self = this;
		const ent = function(cls) {
			if (cls == null) return null;
			const n = self.names[cls];
			return n ? '%d %s'.format(cls, n) : String(cls);
		};
		const parts = [];
		if (b.kind === 'answer') {
			parts.push([ _('Request:'), p.action ? actionWord(p.action) : null ], [ _('Entity:'), ent(p.cls) ],
				[ _('Instance:'), (p.cls == null) ? null : (p.inst == null) ? _('every instance') : String(p.inst) ],
				[ _('Attributes:'), (p.cls == null) ? null : !p.mask ? _('any') : this.maskAttrs(p.mask) + ' (' + hex4(p.mask) + ')' ],
				[ _('Answer:'), (p.result == null) ? _('not chosen') : resultWord(p.result) ]);
			if (b.from)
				parts.push([ _('Offered from:'), b.from ]);
		}
		else if (b.kind === 'attr')
			parts.push([ _('Entity:'), ent(p.cls) ], [ _('Attribute:'), p.attr != null ? String(p.attr) : null ], [ _('Access:'), p.access ? accessWord(p.access) : null ]);
		else if (b.kind === 'class')
			parts.push([ _('Entity:'), ent(p.cls) ], [ _('The model:'), p.access === 'absent' ? _('does not have it') : p.access === 'present' ? _('has it') : null ]);
		return { title: rowTitle(b.kind), code: b.edited ? (gpon.rowFormat(b.parts) || '') : b.text, parts: parts };
	},

	stateOf: function(b) {
		if (!b.parts)
			return { st: 'err', text: _('Not a valid row: correct it or remove it') };
		if (!this.rowComplete(b))
			return { st: 'warn', text: (b.kind === 'answer' && b.parts.result == null) ? _('Not complete: choose the answer') : _('Not complete') };
		const v = b.edited ? gpon.rowFormat(b.parts) : b.text;
		const chk = (this.mode === 'ok' && this.preview) ? (this.preview.checks || []).filter(function(c) { return c && c.ok === false && c.item === v; })[0] : null;
		if (chk)
			return { st: 'err', text: _('Refused: %s').format(str(chk.why)) };
		/* what the resolver made of the row (the draft's owner.changes[]: { uci, n, value, state, why }), by its list and its text */
		const name = this.editing || this.persona, items = (this.profile(name) || { lists: {} }).lists[b.kind] || [];
		const own = (this.mode === 'ok' && this.preview && this.preview.owner && Array.isArray(this.preview.owner.changes)) ?
			this.preview.owner.changes.filter(function(c) { return c && c.uci === 'gpon.' + name + '.' + b.kind &&
				(c.value === v || (c.value == null && items[c.n] === v)); })[0] : null;
		if (own && own.state === 'refused')
			return { st: 'err', text: _('Refused: %s').format(rowWhy(own.why)) };
		if (own && own.state === 'same')
			return { st: 'ok', text: _('It is so already') };
		if (own && own.state === 'unused')
			return { st: 'warn', text: _('Not used with the settings in force') };
		return { st: 'ok', text: _('In the custom profile') };
	},

	/* every row card's state again (a preview answered) */
	rowStates: function() {
		const self = this;
		Object.keys(this.lists || {}).forEach(function(k) {
			const l = self.lists[k];
			(l && l.cards ? l.cards() : []).forEach(function(c) { if (c && c.block && c.setState) c.setState(self.stateOf(c.block)); });
		});
	},

	maskAttrs: function(mask) {
		const out = [];
		for (let n = 1; n <= 16; n++)
			if (mask & (0x8000 >> (n - 1)))
				out.push(String(n));
		return out.join(', ');
	},

	cardOf: function(b) {
		const self = this, ed = this.editing ? this.profile(this.editing) : null;
		const f = this.faceOf(b);
		const card = ppg.itemCard({ kind: b.kind, icon: 'talk', title: f.title, code: f.code, parts: f.parts, state: this.stateOf(b), locked: !ed,
			onRemove: ed ? function() {
				self.lists[b.kind].remove(card, f.title + ' ' + (f.code || ''), function() { self.lists[b.kind].add(card, true); self.syncRows(b.kind); });
				self.syncRows(b.kind);
			} : null,
			editor: ed ? function(c) { return self.rowEditor(b, c); } : null });
		card.block = b;
		card.node.setAttribute('data-row', b.kind);
		b.card = card;
		if (b.fresh)
			card.open();
		return card;
	},

	edited: function(b) {
		if (b.card) {
			b.card.setFace(this.faceOf(b));
			b.card.setState(this.stateOf(b));
		}
		this.syncRows(b.kind);
	},

	field: function(label, ctl, o) {
		o = o || {};
		const id = 'gpp-f' + (++this.seq);
		ctl.id = id;
		return E('div', { 'class': 'gpp-f' + (o.wide ? ' gpp-f-wide' : '') }, [ E('label', { 'for': id }, [ label ]), ctl ].concat(o.extra || []));
	},

	select: function(list, value, onChange) {
		const s = E('select', { 'class': 'cbi-input-select' }, list.map(function(c) {
			return E('option', { 'value': c[0], 'selected': (String(c[0]) === String(value)) ? '' : null }, [ c[1] ]);
		}));
		s.addEventListener('change', function() { onChange(s.value); });
		return s;
	},

	/* the attributes the OLT read or wrote for a class (the ledger's expects[]: numbers, never values) */
	seenAttrs: function(cls, action) {
		const out = {};
		const ex = (this.asked && Array.isArray(this.asked.expects)) ? this.asked.expects : [];
		ex.forEach(function(c) {
			if (!c || +c['class'] !== +cls) return;
			const m = (action === 'set' || action === 'set_table') ? c.written : c.read;
			Object.keys(m || {}).forEach(function(n) { out[+n] = true; });
		});
		return out;
	},

	rowEditor: function(b, card) {
		const self = this, kind = b.kind;
		if (!b.parts)
			b.parts = this.defaultParts(kind);
		const p = b.parts;
		const err = E('div', { 'class': 'gpp-err', 'aria-live': 'polite' });
		const text = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': (b.edited ? gpon.rowFormat(p) : b.text) || '',
			'spellcheck': 'false', 'autocomplete': 'off' });
		const fields = [];
		let sync = function() {};
		const done = function() {
			b.edited = true;
			b.fresh = false;
			text.value = gpon.rowFormat(b.parts) || '';
			text.setAttribute('aria-invalid', 'false');
			L.dom.content(err, []);
			self.edited(b);
		};
		const clsIn = function() {
			const dl = 'gpp-dl' + (++self.seq);
			const i = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'inputmode': 'numeric', 'list': dl, 'value': p.cls == null ? '' : String(p.cls),
				'placeholder': _('a number, 0-65535') });
			const opts = Object.keys(self.names).map(Number).sort(function(x, y) { return x - y; }).map(function(c) {
				return E('option', { 'value': String(c) }, [ '%d %s'.format(c, self.names[c]) ]);
			});
			i.addEventListener('input', function() { b.parts.cls = num(i.value, 0, 65535); done(); sync(); });
			return [ i, E('datalist', { 'id': dl }, opts) ];
		};
		const takeText = function(apply) {
			text.addEventListener('input', function() {
				const q = gpon.rowParse(kind, text.value.trim());
				if (!q) { text.setAttribute('aria-invalid', 'true'); return; }
				b.parts = q;
				apply(q);
				done();
				sync();
			});
		};
		if (kind === 'answer') {
			const ci = clsIn();
			const act = this.select(gpon.rowWords('answer').map(function(a) { return [ a, actionWord(a) ]; }), p.action, function(v) {
				b.parts.action = v;
				if (!['set', 'get', 'get_next', 'get_current_data', 'set_table'].includes(v))
					b.parts.mask = 0;
				done();
				sync();
			});
			const instIn = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'inputmode': 'numeric', 'value': p.inst == null ? '' : String(p.inst),
				'placeholder': _('a number, 0-65535') });
			const instSel = this.select([ [ 'every', _('Every instance') ], [ 'one', _('One instance') ] ], p.inst == null ? 'every' : 'one', function(v) {
				b.parts.inst = (v === 'every') ? null : num(instIn.value, 0, 65535);
				instIn.hidden = (v === 'every');
				if (v !== 'every' && b.parts.inst == null) { instIn.focus(); b.parts.inst = 0; instIn.value = '0'; }
				done();
			});
			instIn.hidden = (p.inst == null);
			instIn.addEventListener('input', function() { const n = num(instIn.value, 0, 65535); if (n != null) { b.parts.inst = n; done(); } });
			const bitsBox = E('div', { 'class': 'gpp-bits' });
			const maskSel = this.select([ [ 'any', _('Any attributes') ], [ 'these', _('These attributes only') ] ], p.mask ? 'these' : 'any', function(v) {
				bitsBox.hidden = (v === 'any');
				if (v === 'any') b.parts.mask = 0;
				done();
			});
			const drawBits = function() {
				const seen = self.seenAttrs(b.parts.cls, b.parts.action);
				L.dom.content(bitsBox, Array.from({ length: 16 }, function(_x, k) {
					const n = k + 1, bit = 0x8000 >> k;
					const cb = E('input', { 'type': 'checkbox', 'value': String(n) });
					cb.checked = !!(b.parts.mask & bit);
					cb.addEventListener('change', function() { b.parts.mask = cb.checked ? (b.parts.mask | bit) : (b.parts.mask & ~bit); done(); });
					return E('label', { 'class': seen[n] ? 'gpp-seen' : null, 'title': seen[n] ? _('The OLT used this attribute') : '' }, [ cb, String(n) ]);
				}));
			};
			drawBits();
			bitsBox.hidden = !p.mask;
			const masked = function() { return ['set', 'get', 'get_next', 'get_current_data', 'set_table'].includes(b.parts.action); };
			const res = this.select([ [ '', _('Choose the answer') ] ].concat([ 0, 1, 2, 3, 4, 5, 6, 7, 9 ].map(function(r) { return [ String(r), resultWord(r) ]; })),
				p.result == null ? '' : String(p.result), function(v) { b.parts.result = (v === '') ? null : +v; done(); });
			sync = function() {
				maskSel.disabled = !masked();
				if (!masked()) { maskSel.value = 'any'; bitsBox.hidden = true; }
				drawBits();
			};
			sync();
			fields.push(this.field(_('Entity class'), ci[0], { extra: [ ci[1] ] }), this.field(_('Request'), act),
				this.field(_('Instance'), instSel, { extra: [ instIn ] }), this.field(_('Attributes'), maskSel, { extra: [ bitsBox ] }),
				this.field(_('Answer'), res));
			takeText(function(q) {
				ci[0].value = String(q.cls); act.value = q.action;
				instSel.value = (q.inst == null) ? 'every' : 'one'; instIn.hidden = (q.inst == null); instIn.value = (q.inst == null) ? '' : String(q.inst);
				maskSel.value = q.mask ? 'these' : 'any'; bitsBox.hidden = !q.mask; res.value = String(q.result);
			});
		}
		else if (kind === 'attr') {
			const ci = clsIn();
			const at = this.select(Array.from({ length: 16 }, function(_x, k) { return [ String(k + 1), String(k + 1) ]; }), String(p.attr || 1),
				function(v) { b.parts.attr = +v; done(); });
			const ac = this.select(gpon.rowWords('attr').map(function(a) { return [ a, accessWord(a) ]; }), p.access, function(v) { b.parts.access = v; done(); });
			fields.push(this.field(_('Entity class'), ci[0], { extra: [ ci[1] ] }), this.field(_('Attribute'), at), this.field(_('Access'), ac));
			takeText(function(q) { ci[0].value = String(q.cls); at.value = String(q.attr); ac.value = q.access; });
		}
		else if (kind === 'class') {
			const ci = clsIn();
			const ac = this.select([ [ 'absent', _('The model does not have it') ], [ 'present', _('The model has it') ] ], p.access, function(v) { b.parts.access = v; done(); });
			fields.push(this.field(_('Entity class'), ci[0], { extra: [ ci[1] ] }), this.field(_('The model'), ac));
			takeText(function(q) { ci[0].value = String(q.cls); ac.value = q.access; });
		}
		const help = gpon.keyText('gpon.@profile.' + kind);
		fields.push(this.field(_('As a row'), text, { wide: true, extra: [ err, E('div', { 'class': 'gpp-help' }, [ _('What a guide or an agent writes. Paste a row here to fill in the fields.') ]) ] }));
		if (help)
			fields.push(E('div', { 'class': 'gpp-f gpp-f-wide' }, [ gpon.details(_('What it does'), E('div', { 'class': 'gpp-help', 'style': 'white-space:pre-line' }, [ help ])) ]));
		if (!b.parts && !b.edited)
			L.dom.content(err, [ _('The stored row "%s" is not one the module takes.').format(str(b.text)) ]);
		return E('div', { 'class': 'gpp-ed' }, fields);
	},

	/* ---------------------------------------------------------------- remove every value set here (design §3.6, §6.D) */
	removeAllBox: function() {
		const self = this;
		const btn = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-remove', 'data-act': 'remove-all' }, [ _('Remove every value set here') ]);
		btn.addEventListener('click', function() { self.removeAllDialog(btn); });
		return E('div', { 'class': 'gpp-acts', 'id': 'gpp-remove-all' }, [ btn ]);
	},

	/* every value of the owner: the six values set on this unit, every custom profile with its items */
	ownerValues: function() {
		const out = [];
		const t = (this.tables && this.tables.cells) || [];
		const self = this;
		if (!this.dropCommon)
			this.commonOpts().forEach(function(o) {
				const v = str(uci.get('gpon', 'onu', o));
				if (v !== '') {
					const row = t.filter(function(c) { return c.place && c.place.uci === 'gpon.onu.' + o; })[0];
					out.push(_('%s on this unit: %s').format(row ? row.name : o, v));
				}
			});
		this.live().forEach(function(p) {
			const n = LISTS.reduce(function(a, l) { return a + (p.lists[l] || []).length; }, 0);
			out.push(N_(n, 'The custom profile %s, %d value', 'The custom profile %s, %d values').format(p.label, n));
			LISTS.forEach(function(l) { (p.lists[l] || []).forEach(function(it) { out.push('  ' + it); }); });
		});
		return out;
	},

	removeAllDialog: function(btn) {
		const self = this, vals = this.ownerValues();
		if (!vals.length) {
			gpon.notify(true, _('No value is set here: the model\'s apply.'));
			return;
		}
		gpon.dialog({ title: _('Remove every value set here'), opener: btn, body: [
			E('p', {}, [ _('These values are removed, and the model\'s values apply again once the changes are saved and applied:') ]),
			E('ul', { 'class': 'gpp-rm-list' }, vals.map(function(v) { return E('li', {}, [ v ]); })) ],
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Remove'), cls: 'cbi-button-remove important', fn: function(d) {
					self.dropCommon = true;
					self.profiles.forEach(function(p) { p.deleted = true; });
					if (/^u_/.test(self.persona))
						self.persona = 'auto';
					self.editing = null;
					d.close();
					self.renderAll();
					self.changed();
					gpon.announce(_('Every value set here is removed from the page: Save & Apply to apply.'));
				} } ] });
	},

	/* ---------------------------------------------------------------- the model (design §3.3, §6.E) */
	modelSection: function() {
		this.modelBox = E('div', {});
		this.drawModel();
		return ppg.section({ id: 'model', icon: 'plate', title: _('Model'), body: [ this.modelBox ] });
	},

	libDevice: function(name) {
		return (this.lib && Array.isArray(this.lib.devices)) ? this.lib.devices.filter(function(d) { return d && d.name === name; })[0] || null : null;
	},

	baseText: function(base) {
		if (!base || base === 'auto')
			return _('the detected model');
		if (base === 'generic')
			return _('a generic ONT of the serial number\'s maker');
		const d = this.libDevice(base);
		const sp = d ? ppmod.spOf(d) : null;
		return (d ? String(d.label || d.name) : String(base)) + (sp ? ' (' + sp + ')' : '');
	},

	drawModel: function() {
		const self = this;
		if (!this.modelBox)
			return;
		const pe = this.now, kids = [];
		kids.push(E('div', { 'class': 'gpp-model-name' }, [ pe ? modelLabel(pe) : _('Not known: the GPON service is not running.') ]));
		const b = (pe && pe.base) || {};
		if (b.profile && b.profile.name)
			kids.push(E('p', { 'class': 'gpp-line' }, [ _('The custom profile %s, on %s.').format(str(b.profile.label || b.profile.name), this.baseText(b.profile.base)) ]));
		else if (b.by === 'identity' && pe && pe.name)
			kids.push(E('p', { 'class': 'gpp-line' }, [ _('Detected from the Vendor ID and Equipment ID.') ]));
		else if (b.by === 'owner')
			kids.push(E('p', { 'class': 'gpp-line' }, [ _('Chosen on this module.') ]));
		/* the family (W1334 §5.6 persona.family: a layer under the model) — chosen by the serial number's maker code when the model
		 * names none */
		const fam = (pe && pe.family && typeof pe.family === 'object') ? pe.family : null;
		if (fam && (fam.label || fam.name))
			kids.push(E('p', { 'class': 'gpp-line', 'data-family': String(fam.name || '') }, [ (fam.by === 'serial')
				? _('Family: %s, from the serial number\'s maker code %s.').format(String(fam.label || fam.name), str(pe.serial_maker_code) || '?')
				: _('Family: %s.').format(String(fam.label || fam.name)) ]));
		if (pe && pe.name) {
			const ev = pe.evidence || {};
			const chips = gpon.evidenceChips({ match: ev.match, from: ev.from, lines: ev.lines });
			if (chips.length)
				kids.push(E('div', { 'class': 'gpa-chips' }, chips));
			/* whose instances the OLT is shown (persona.base.instances, §5.6) — said only where they are not the model's own */
			const ins = b.instances || null;
			if (ins && ins.source === 'module')
				kids.push(E('p', { 'class': 'gpp-line gpp-help', 'data-instances': ins.held ? 'held' : str(ins.known) }, [ ins.held
					? _('Instances: read from the firmware, not confirmed on a line; the module\'s own are presented until it is switched on.')
					: _('Instances: not known for this model; the module\'s own are presented.') ]));
		}
		if (this.trial)
			kids.push(E('p', { 'class': 'gpp-line gpa-muted' }, [ _('On trial — it is kept if the line stays up, else undone.') ]));
		kids.push(E('p', { 'class': 'gpp-line' }, [ E('a', { 'href': L.url('admin/gpon/config_onu') + '#ident', 'data-link': 'chooser' }, [
			_('Change the model on ONU Configuration ›') ]) ]));
		/* the model documents installed from a profile file (library.json installed entries): Remove (the backend refuses one a
		 * setting names, and says which) */
		const inst = (this.lib && Array.isArray(this.lib.devices)) ? this.lib.devices.filter(function(d) { return d && d.installed === true; }) : [];
		if (inst.length) {
			kids.push(E('h4', {}, [ _('Installed from a profile file') ]));
			inst.forEach(function(d) {
				const out = E('span', { 'class': 'gpp-help', 'aria-live': 'polite' });
				const rm = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-remove', 'data-remove': d.name }, [ _('Remove') ]);
				rm.addEventListener('click', function() {
					rm.disabled = true;
					L.resolveDefault(gpon.callProfileRemove(d.name), null).then(function(r) {
						if (r && r.ok === true) {
							ppmod.forget();
							rm.parentNode.remove();
							gpon.announce(_('Removed: %s').format(String(d.label || d.name)));
							return;
						}
						rm.disabled = false;
						L.dom.content(out, [ self.removeRefusal(r) ]);
					});
				});
				kids.push(E('div', { 'class': 'gpp-row' }, [ E('span', {}, [ String(d.label || d.name) ]), rm, out ]));
			});
		}
		L.dom.content(this.modelBox, kids);
	},

	/* the tables' group `id` (its title and lead), or {} without the tables */
	group: function(id) {
		return ((this.tables && this.tables.groups) || []).filter(function(g) { return g.id === id; })[0] || {};
	},

	/* ---------------------------------------------------------------- the custom profiles (design §3.4, §6.C) */
	customSection: function() {
		const self = this, g = this.group('profiles');
		this.profBox = E('div', {});
		const add = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-add gpa-btn', 'data-act': 'create' }, [ gpon.icon('plus', 16), _('Create a custom profile') ]);
		add.addEventListener('click', function() { self.createDialog(add); });
		this.drawProfiles();
		return ppg.section({ id: 'custom', icon: 'sliders', title: g.title || '', lead: g.lead || '', actions: [ add ], body: [ this.profBox ] });
	},

	drawProfiles: function() {
		const self = this;
		if (!this.profBox)
			return;
		const live = this.live();
		if (!live.length) {
			L.dom.content(this.profBox, [ E('p', { 'class': 'ppg-empty' }, [ _('None yet: the module answers with the model\'s values.') ]) ]);
			return;
		}
		L.dom.content(this.profBox, [ E('ul', { 'class': 'gpp-profs' }, live.map(function(p) {
			const inUse = (self.persona === p.name);
			const btn = function(label, act, fn, cls) {
				return E('button', { 'type': 'button', 'class': 'btn cbi-button ' + (cls || 'cbi-button-neutral'), 'data-act': act, 'click': fn }, [ label ]);
			};
			const acts = [ inUse ? btn(_('Stop using it'), 'stop', function() { self.persona = 'auto'; self.changed(); })
				: btn(_('Use this profile'), 'use', function() { self.persona = p.name; self.changed(); }, 'cbi-button-action'),
				(self.editing === p.name) ? btn(_('Close the editor'), 'close', function() { self.editing = null; self.renderAll(); self.changed(); })
					: btn(_('Edit'), 'edit', function() { self.editing = p.name; self.renderAll(); self.changed(); }),
				btn(_('Delete this profile'), 'delete', function(ev) { self.deleteDialog(p, ev.currentTarget); }, 'cbi-button-remove') ];
			const meta = [ E('strong', {}, [ p.label ]), ' ', E('span', { 'class': 'gpp-help' }, [ _('on %s').format(self.baseText(p.base)) ]),
				inUse ? E('span', { 'class': 'ppg-tag' }, [ _('in use') ]) : '' ];
			const kids = [ E('div', {}, meta) ].concat(acts);
			if (self.editing === p.name) {
				/* the base (changeable) and the label of the profile being edited */
				const base = E('select', { 'class': 'cbi-input-select', 'id': 'gpp-ed-base' }, self.baseChoices(p.base).map(function(c) {
					return E('option', { 'value': c[0] }, [ c[1] ]); }));
				base.value = p.base;
				base.addEventListener('change', function() { p.base = base.value; self.changed(); });
				const label = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': 'gpp-ed-label', 'maxlength': '64', 'value': p.label });
				const err = E('span', { 'class': 'gpp-err', 'aria-live': 'polite' });
				label.addEventListener('input', function() {
					const r = gpon.vKey('gpon.@profile.label')(null, label.value);
					L.dom.content(err, (r === true) ? [] : [ String(r) ]);
					if (r === true && label.value !== '') { p.label = label.value; self.drawTop(); self.refreshPreview(false); }
				});
				kids.push(E('div', { 'class': 'gpp-row', 'style': 'flex-basis:100%' }, [ E('label', { 'for': 'gpp-ed-label' }, [ _('Name') ]), label, err,
					E('label', { 'for': 'gpp-ed-base' }, [ _('Base') ]), base ]));
			}
			return E('li', { 'data-profile': p.name, 'data-editing': (self.editing === p.name) ? '1' : null, 'data-in-use': inUse ? '1' : null }, kids);
		})) ]);
	},

	/* a base: the detected model, or a model of the library (never another profile section, W1334 §5.6) */
	baseChoices: function(cur) {
		const out = [ [ 'auto', _('Follow the detected model') ] ];
		((this.lib && Array.isArray(this.lib.devices)) ? this.lib.devices : []).forEach(function(d) {
			if (d && d.name)
				out.push([ String(d.name), String(d.label || d.name) + (ppmod.spOf(d) ? ' (' + ppmod.spOf(d) + ')' : '') ]);
		});
		if (cur && !out.some(function(x) { return x[0] === cur; }))
			out.push([ cur, cur ]);
		return out;
	},

	createDialog: function(btn) {
		const self = this;
		const input = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'maxlength': '64', 'id': 'gpp-new-label', 'placeholder': _('e.g. FGW6 at home') });
		const base = E('select', { 'class': 'cbi-input-select', 'id': 'gpp-new-base' }, this.baseChoices('auto').map(function(c) {
			return E('option', { 'value': c[0] }, [ c[1] ]); }));
		const err = E('div', { 'class': 'gpp-err', 'aria-live': 'polite' });
		const check = function() {
			const r = (input.value === '') ? _('Type a name.') : gpon.vKey('gpon.@profile.label')(null, input.value);
			L.dom.content(err, (r === true) ? [] : [ String(r) ]);
			return r === true;
		};
		input.addEventListener('input', check);
		gpon.dialog({ title: _('Create a custom profile'), focus: input, opener: btn, body: [
			E('p', {}, [ _('The profile starts with the model\'s values; each value set in it replaces the model\'s.') ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-new-label' }, [ _('Name') ]), input, err ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-new-base' }, [ _('Base') ]), base ]) ],
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Create'), cls: 'cbi-button-action important', fn: function(d) {
					if (!check())
						return;
					const name = sectionName(input.value, function(n) { return self.profiles.some(function(p) { return p.name === n; }); });
					const lists = {};
					LISTS.forEach(function(l) { lists[l] = []; });
					self.profiles.push({ name: name, label: input.value, base: base.value, lists: lists, isNew: true });
					self.editing = name;
					d.close();
					self.renderAll();
					self.changed();
					gpon.announce(_('Created: %s').format(input.value));
				} } ] });
	},

	deleteDialog: function(p, btn) {
		const self = this;
		const items = [];
		LISTS.forEach(function(l) { (p.lists[l] || []).forEach(function(it) { items.push(it); }); });
		gpon.dialog({ title: _('Delete this profile'), opener: btn, body: [
			E('p', {}, [ _('The custom profile %s is deleted with its values:').format(p.label) ]),
			items.length ? E('ul', { 'class': 'gpp-rm-list' }, items.map(function(it) { return E('li', {}, [ E('code', {}, [ it ]) ]); }))
				: E('p', {}, [ _('It holds no value.') ]),
			(self.persona === p.name) ? E('p', {}, [ _('It is in use: the module then answers with the detected model.') ]) : '' ],
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Delete'), cls: 'cbi-button-remove important', fn: function(d) {
					p.deleted = true;
					if (self.persona === p.name)
						self.persona = 'auto';
					if (self.editing === p.name)
						self.editing = null;
					d.close();
					self.renderAll();
					self.changed();
					gpon.announce(_('Deleted: %s').format(p.label));
				} } ] });
	},

	/* ---------------------------------------------------------------- from this line (omcid's suggestions: answer rows) */
	lineSection: function() {
		this.lineBox = E('div', {});
		return ppg.section({ id: 'line', icon: 'talk', title: _('From this line'),
			lead: _('The OLT requested these and the module did not carry them out. If the operator\'s ONT answers one another way, add that answer to the custom profile.'),
			body: [ this.lineBox ] });
	},

	sugSource: function(s) {
		const pe = this.pe();
		const who = (pe && pe.name) ? modelLabel(pe) : _('The model');
		const ev = { model: _('confirmed'), maker: _('from the maker\'s firmware'), provisional: _('not yet confirmed') }[s.evidence] || str(s.evidence);
		return _('%s answers %s (%s).').format(who, resultWord(s.result), ev);
	},

	drawLine: function() {
		const self = this;
		if (!this.lineBox)
			return;
		if (this.mode === 'down') {
			L.dom.content(this.lineBox, [ E('p', { 'class': 'ppg-empty' }, [ _('The module\'s GPON service is not running: the requests are shown once it runs.') ]) ]);
			return;
		}
		if (this.mode !== 'ok' || !this.preview) {
			L.dom.content(this.lineBox, [ E('p', { 'class': 'ppg-empty' }, [ _('Not checked yet') ]) ]);
			return;
		}
		const sg = Array.isArray(this.preview.suggest) ? this.preview.suggest : [];
		const more = +this.preview.suggest_more || 0;
		const conn = E('a', { 'href': L.url('admin/gpon/connection') }, [ _('All requests: Connection ›') ]);
		if (!sg.length) {
			L.dom.content(this.lineBox, [ E('p', { 'class': 'ppg-empty' }, [ _('Nothing to answer: every request of the OLT was carried out or is answered by the profile.') ]),
				E('p', {}, [ conn ]) ]);
			return;
		}
		const ed = this.editing ? this.profile(this.editing) : null;
		const items = sg.map(function(s) {
			const cls = +s['class'];
			const name = s.name ? '%s (%d)'.format(s.name, cls) : _('item %d').format(cls);
			const what = [ actionWord(s.action) ].concat(s.inst != null ? [ _('instance %d').format(+s.inst) ] : []).join(' · ');
			const how = (s.answer === 'refused') ? _('refused') : _('answered done, without effect');
			const after = [];
			if (+s.reset > 0) after.push(N_(+s.reset, 'the OLT then reset the MIB once', 'the OLT then reset the MIB %d times').format(+s.reset));
			if (+s.retried > 0) after.push(N_(+s.retried, 'the OLT asked again once', 'the OLT asked again %d times').format(+s.retried));
			const line1 = E('p', {}, [ E('strong', {}, [ name ]), ' · ', what ]);
			const line2 = E('p', { 'class': 'gpa-small' }, [ N_(+s.n || 1, '%s, once', '%s, %d times').format(how, +s.n || 1) + (after.length ? '; ' + after.join('; ') : '') + '.' ]);
			const line3 = (s.evidence != null) ? E('p', { 'class': 'gpa-small' }, [ self.sugSource(s), s.not_in_force ? ' ' + _('Not in force: %s.').format(String(s.not_in_force)) : '' ])
				: E('p', { 'class': 'gpa-small gpa-muted' }, [ _('No record says how the operator\'s ONT answers it: choose the answer when its block opens.') ]);
			const add = ed ? E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-add gpa-btn', 'click': function() { self.addFromSuggestion(s); } },
				[ gpon.icon('plus', 16), _('Add an answer') ]) : E('span', { 'class': 'gpp-help' }, [ _('Edit a custom profile to add an answer.') ]);
			return E('li', { 'data-row': str(s.row) }, [ E('div', {}, [ line1, line2, line3 ]), add ]);
		});
		L.dom.content(this.lineBox, [ E('ul', { 'class': 'gpp-sug' }, items),
			E('p', {}, [ more ? N_(more, '%d more request.', '%d more requests.').format(more) + ' ' : '', conn ]) ]);
	},

	addFromSuggestion: function(s) {
		const parts = { kind: 'answer', cls: +s['class'], action: String(s.action), inst: (s.inst == null) ? null : +s.inst, mask: 0,
			result: (s.evidence != null && s.result != null) ? +s.result : null };
		return this.addRow('answer', parts, true, (s.evidence != null) ? this.sugSource(s) : null);
	},

	/* #add=answer:CLASS.ACTION[.INSTANCE] (the Connection page's ledger): an answer row in the custom profile being edited — or in
	 * the one in use, which is then opened for editing */
	fromHash: function() {
		const h = String(window.location.hash || '');
		/* #ppg-SECTION (gpon.identityPlace: where a setting is set now): that section, once drawn */
		const sec = /^#(ppg-[a-z_]+)$/.exec(h);
		if (sec) {
			const el = document.getElementById(sec[1]);
			if (el)
				el.scrollIntoView({ block: 'start' });
			return;
		}
		const m = /^#add=answer:([0-9]{1,5})\.([a-z_]+)(?:\.([0-9]{1,5}))?$/.exec(h);
		if (!m || gpon.rowWords('answer').indexOf(m[2]) < 0 || +m[1] > 65535)
			return;
		if (!this.editing && this.profile(this.persona)) {
			this.editing = this.persona;
			this.renderAll();
		}
		if (this.editing) {
			const sg = (this.preview && Array.isArray(this.preview.suggest)) ? this.preview.suggest : [];
			const s = sg.filter(function(x) { return x && +x['class'] === +m[1] && x.action === m[2] && (m[3] == null || +x.inst === +m[3]); })[0];
			if (s)
				this.addFromSuggestion(s);
			else
				this.addRow('answer', { kind: 'answer', cls: +m[1], action: m[2], inst: (m[3] == null) ? null : +m[3], mask: 0, result: null }, true);
		}
		try { history.replaceState(null, '', window.location.pathname + window.location.search); } catch (e) {}
	},

	/* ---------------------------------------------------------------- share: download, upload (design §3.7) */
	shareSection: function() {
		const self = this;
		this.shareOut = E('div', { 'class': 'gpp-share-out', 'aria-live': 'polite' });
		const dl = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-action gpa-btn' }, [ gpon.icon('download', 16), _('Download…') ]);
		dl.addEventListener('click', function() { self.downloadDialog(dl); });
		const file = E('input', { 'type': 'file', 'accept': '.json,application/json', 'style': 'display:none' });
		file.addEventListener('change', function(ev) {
			const f = ev.target.files && ev.target.files[0];
			if (!f)
				return;
			/* uhttpd takes at most 64 KiB in one request (UH_UBUS_MAX_POST_SIZE) and the file travels JSON-escaped (+~20 %): past
			 * 48 KiB it would fail there with no word on why — a bound of the browser's path, not of a profile (the module's own
			 * bound is `omng profile import`'s, which takes a larger file on the module) */
			if (f.size > 49152) {
				ev.target.value = '';
				self.say('err', _('This file is too large to send from the browser (%d KB, at most 48 KB). Copy it to the module and run: omng profile import FILE').format(Math.ceil(f.size / 1024)));
				return;
			}
			const rd = new FileReader();
			rd.onload = function() { ev.target.value = ''; self.planDialog(String(rd.result || '')); };
			rd.readAsText(f);
		});
		const ul = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-action gpa-btn' }, [ gpon.icon('upload', 16), _('Upload a profile…') ]);
		ul.addEventListener('click', function() { file.click(); });
		return ppg.section({ id: 'share', icon: 'download', title: _('Share'), body: [
			E('div', { 'class': 'gpp-acts' }, [ dl, ul, file ]),
			E('p', { 'class': 'gpp-help' }, [ _('A downloaded identity never carries the serial number, passwords, LOID or addresses.') ]),
			this.shareOut ] });
	},

	say: function(kind, text, more) {
		L.dom.content(this.shareOut, text ? gpon.notice(kind, [ E('p', {}, [ text ]) ].concat(more || [])) : '');
	},

	downloadDialog: function(btn) {
		const self = this;
		const op = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': 'gpp-dl-op', 'maxlength': '40', 'placeholder': _('e.g. MEO') });
		const co = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'id': 'gpp-dl-co', 'maxlength': '2', 'placeholder': _('e.g. PT') });
		const err = E('div', { 'class': 'gpp-err', 'aria-live': 'polite' });
		gpon.dialog({ title: _('Download this identity'), focus: op, opener: btn, body: [
			E('p', {}, [ _('The profile in force, as a file another module can upload. Both fields are optional: they help others find it.') ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-dl-op' }, [ _('Operator') ]), op ]),
			E('div', { 'class': 'gpp-dlg-f' }, [ E('label', { 'for': 'gpp-dl-co' }, [ _('Country (two capital letters)') ]), co ]), err ],
			actions: [ { label: _('Cancel'), cancel: true }, { label: _('Download'), icon: 'download', cls: 'cbi-button-action important', fn: function(d) {
				const o = op.value.trim(), c = co.value.trim().toUpperCase();
				if (o !== '' && !/^[A-Za-z0-9.,&()'\/+-]([A-Za-z0-9 .,&()'\/+-]{0,38}[A-Za-z0-9.,&()'\/+-])?$/.test(o)) {
					L.dom.content(err, [ _('Operator: 1 to 40 letters, digits, blanks and . , - & ( ) \' / +') ]);
					return;
				}
				if (c !== '' && !/^[A-Z][A-Z]$/.test(c)) {
					L.dom.content(err, [ _('Country: two capital letters.') ]);
					return;
				}
				d.busy(true);
				return self.exportIt(o || undefined, c || undefined).then(function() { d.close(); });
			} } ] });
	},

	/* THE SCAN'S ANSWERS in the page's words (omng profile, src/profile/pf_scan.c + profile.c: the export's own scan, and an upload's,
	 * which scans first). Its texts are fixed — the place a path, "the file" or "the name of a member in PATH" (a key is never
	 * named by its text); `why` this unit's own value (by its name), a shape, or "a text that cannot be read whole[: reason]";
	 * `advice` one of two — so each is read here by its text. A text this table does not know is shown as the module wrote it */
	valueWord: function(name) {
		const w = str(name);
		if (/LOID password/.test(w)) return _('LOID password', 'what an export holds');
		if (/PLOAM password/.test(w)) return _('PLOAM password', 'what an export holds');
		if (/LOID/.test(w)) return _('LOID', 'what an export holds');
		if (/factory serial/.test(w)) return _('factory serial number', 'what an export holds');
		if (/serial/i.test(w)) return _('serial number', 'what an export holds');
		if (/MAC/.test(w)) return _('MAC address', 'what an export holds');
		if (/address/i.test(w)) return _('IP address', 'what an export holds');
		return w;
	},

	/* refused { field, why, advice } -> one sentence and the advice */
	scanRefusal: function(r) {
		const f = str(r && r.field), w = str(r && r.why), a = str(r && r.advice);
		const key = /^the name of a member in (.+)$/.exec(f);
		const at = key ? ((key[1] === 'the file') ? _('the name of a member at the top of the file') : _('the name of a member in %s').format(key[1]))
			: (f === 'the file' || f === '') ? _('the file') : f;
		const own = /^this unit's own value: (.+)$/.exec(w), cut = /^a text that cannot be read whole(?:: (.+))?$/.exec(w);
		const UNREAD = {
			'it is nested more than 32 levels deep': _('%s cannot be read whole: it is nested more than 32 levels deep.'),
			'its escapes are escaped again more than 32 times': _('%s cannot be read whole: its escapes are escaped again more than 32 times.'),
			'a template value with an escape the template loader does not know, or of 255 characters or more':
				_('%s cannot be read whole: a MIB template value in it has an escape the module does not know, or is 255 characters or longer.')
		};
		const s = own ? _('%s holds this module\'s own %s.').format(at, this.valueWord(own[1]))
			: cut ? (cut[1] == null ? _('%s cannot be read whole.').format(at) : UNREAD[cut[1]] ? UNREAD[cut[1]].format(at)
				: _('%s cannot be read whole: %s.').format(at, cut[1]))
			: /^what looks like a GPON serial number/.test(w) ? _('%s holds what looks like a GPON serial number.').format(at)
			: /^what looks like a MAC address/.test(w) ? _('%s holds what looks like a MAC address.').format(at)
			: /^a long run of encoded data/.test(w) ? _('%s holds a long run of encoded data.').format(at)
			: _('%s holds %s.').format(at, w);
		const ADVICE = {
			'change that value and try again': _('Change that value and try again.'),
			'change that value and try again; if you did not type that text, it is the model\'s own word, equal to that value, and this profile cannot be exported while the value is set':
				_('Change that value and try again. If you did not type that text, it is a word of the model that equals that value: this profile cannot be exported while the value is set.')
		};
		return s + (a ? ' ' + (ADVICE[a] || a) : '');
	},

	/* the values the scan did not search for (not_scannable[] { value, why }): each one the owner must look for himself — never the
	 * vendor default's (nothing secret in it) */
	unsearched: function(list) {
		const self = this;
		const why = function(t) {
			return /^shorter than 6 characters/.test(t) ? _('shorter than 6 characters') : /^too many values/.test(t) ? _('too many values') : t;
		};
		return (Array.isArray(list) ? list : []).filter(function(x) { return x && !/vendor default/.test(str(x.why)); })
			.map(function(x) { return _('The file was not searched for this module\'s own %s (%s): check it before you share it.').format(self.valueWord(x.value), why(str(x.why))); });
	},

	/* why an upload was refused: the scan's refusal (scanRefusal), the loader's refusal of a file whose model's rows do not say which
	 * of them apply (omcid_library.c WHY_ROWS_ON_MISSING), else the module's own words */
	importWhy: function(r) {
		if (r && r.refused && r.refused.field)
			return this.scanRefusal(r.refused);
		const e = String((r && r.error) || _('no answer'));
		return /does not say which of its rows apply/.test(e)
			? _('the file does not say which rows of its model apply. Export the profile again on the module it came from.') : e;
	},

	exportIt: function(op, co) {
		const self = this;
		const slug = function(t) { return String(t || '').toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '').slice(0, 40) || 'module'; };
		return L.resolveDefault(gpon.callProfileExport(op, co), null).then(function(r) {
			if (r && r.ok === true && typeof r.text === 'string') {
				let label = modelLabel(self.now);
				try { const d = JSON.parse(r.text); if (d && d.device && d.device.label) label = d.device.label; } catch (e) { /* the file as it is */ }
				gpon.saveFile('identity-' + slug(label) + '.json', r.text, 'application/json');
				const un = self.unsearched(r.not_scannable);
				if (un.length)
					self.say('warn', un[0], un.slice(1).map(function(t) { return E('p', {}, [ t ]); }));
				else
					self.say(null, null);
			}
			else if (r && r.refused && r.refused.field)
				self.say('warn', _('Not exported: %s').format(self.scanRefusal(r.refused)));
			else
				self.say('err', _('Not exported: %s').format(String((r && r.error) || _('no answer'))));
		});
	},

	/* the import's plan (W1334 §5.6: { ok, name, label, base, grade, checks[], overrides[] }): the model it installs, the values set
	 * on this unit that stay and replace that model's (design §2.3 / §3.7: nothing of the owner's is removed), then the trial */
	planDialog: function(text) {
		const self = this;
		return L.resolveDefault(gpon.callProfileImportPlan(text), null).then(function(p) {
			if (!p || p.ok !== true) {
				self.say('err', _('Not imported: %s').format(self.importWhy(p)));
				return;
			}
			const kids = [ E('p', {}, [ E('strong', {}, [ _('Model:') ]), ' ', String(p.label || p.name || ''),
				p.base ? ' ' + _('(based on %s)').format(self.baseText(String(p.base))) : '' ]) ];
			if (p.grade)
				kids.push(E('div', { 'class': 'gpa-chips' }, gpon.evidenceChips({ match: p.grade })));
			/* the values set on this unit that replace the file's model (the plan's overrides[], gpon.overridesNote's count and rows) and
			 * the settings the module refuses — each by its option's name and the reason, never the refused text */
			const ov = gpon.overridesNote({ plan: Array.isArray(p.overrides) ? p.overrides : [] });
			if (ov)
				kids.push(ov);
			const bad = (Array.isArray(p.checks) ? p.checks : []).filter(function(c) { return c && c.ok === false; });
			if (bad.length)
				kids.push(E('h5', {}, [ _('Refused, not applied') ]), E('ul', { 'data-checks': 'refused' }, bad.map(function(c) {
					return E('li', { 'style': 'color:inherit' }, [ E('strong', {}, [ self.optionLabel(c.uci) ]), ': ', String(c.why || '') ]); })));
			kids.push(E('p', {}, [ _('On trial — it is kept if the line stays up, else undone.') ]));
			gpon.dialog({ title: _('Upload a profile'), body: kids,
				actions: [ { label: _('Cancel'), cancel: true },
					{ label: _('Try it'), cls: 'cbi-button-action important', fn: function(d) { d.busy(true); return self.importTry(text, d); } } ] });
		});
	},

	/* a refused removal in the page's words, from the applet's `named_by` (the settings naming the document: gpon.onu.persona, a
	 * custom profile's gpon.u_NAME.base — W1334_handover/O_applet.md); the applet's own sentence is the command line's */
	removeRefusal: function(r) {
		const by = (r && Array.isArray(r.named_by)) ? r.named_by.map(str) : [];
		if (by.indexOf('gpon.onu.persona') >= 0)
			return _('Not removed: it is the model in use.');
		const labels = by.map(function(k) { const m = /^gpon\.(u_[a-z0-9_]+)\.base$/.exec(k); return m ? str(uci.get('gpon', m[1], 'label') || m[1]) : null; })
			.filter(function(x) { return x; });
		if (labels.length)
			return N_(labels.length, 'Not removed: the custom profile %s is based on it.', 'Not removed: the custom profiles %s are based on it.').format(labels.join(', '));
		return _('Not removed: %s').format(String((r && r.error) || _('no answer')));
	},

	/* a setting's name as the pages show it: its row of the identity's tables (by its home option), else gpon.optionName, else the key */
	optionLabel: function(key) {
		const k = str(key), rows = (this.tables && this.tables.cells) || [];
		const r = rows.filter(function(c) { return c && c.home === k; })[0];
		return r ? String(r.name || k) : (gpon.optionName(k.split('.').slice(2).join('.')) || k);
	},

	importTry: function(text, dlg) {
		const self = this;
		return L.resolveDefault(gpon.callProfileImportTry(text), null).then(function(r) {
			dlg.close();
			if (r && r.ok === true)
				return self.reload().then(function() { self.say('info', _('On trial — it is kept if the line stays up, else undone.')); });
			if (r && r.code === 'pending')
				self.say('info', _('The trial is starting. Reload the page in a minute to see it.'));
			else if (r && r.code === 'no-trials')
				self.say('err', _('Trials are not available on this module.'));
			/* the journal's own refusals, by their code (profile.c journal_code passes it on): the pages' words, never the command
			 * line's (gpon.trialBusyText names the open trial from the journal: this reply carries no id) */
			else if (r && r.code === 'experiment-open')
				return gpon.trialBusyText(null).then(function(t) { self.say('err', t); });
			else if (r && r.code === 'attempt-limit')
				self.say('err', _('Not tried: the module re-registered too often recently. Try again later.'));
			else if (r && r.code === 'busy')
				self.say('err', _('Not tried: another change is being applied. Try again in a moment.'));
			else
				self.say('err', _('Not tried: %s').format(self.importWhy(r)));
		});
	},

	/* ---------------------------------------------------------------- what the OLT will see (the aside) */
	asideSection: function() {
		this.pvBox = E('div', { 'class': 'gpp-pv' });
		return ppg.section({ id: 'preview', icon: 'plate', title: _('What the OLT will see'), body: [ this.pvBox ] });
	},

	/* the rows whose value in force differs, now -> then */
	diffRows: function(a, b) {
		const rows = [ [ _('Model'), modelLabel(a), modelLabel(b) ] ];
		const was = {};
		((a && a.cells) || []).forEach(function(c) { was[c.id] = c; });
		((b && b.cells) || []).forEach(function(c) {
			const x = was[c.id] || {};
			const v0 = (x.in_force || {}).value, v1 = (c.in_force || {}).value;
			rows.push([ String(c.name || c.id), (v0 == null || v0 === '') ? null : String(v0), (v1 == null || v1 === '') ? null : String(v1) ]);
		});
		return rows;
	},

	drawAside: function() {
		const self = this;
		if (!this.pvBox)
			return;
		const kids = [];
		const set = this.draftSet();
		const sum = E('p', { 'class': 'gpp-pv-sum', 'aria-live': 'polite' });
		kids.push(sum);
		const ed = this.editing ? this.profile(this.editing) : null;
		if (ed && this.persona !== ed.name)
			kids.push(E('p', { 'class': 'gpp-help' }, [ _('Shown with the custom profile %s in use (it is not: "Use this profile" makes it so).').format(ed.label) ]));
		let table = null;
		if (this.mode === 'down') {
			kids.push(gpon.notice('wait', [ E('p', {}, [ _('The module\'s GPON service is not running: the changes are checked when it starts.') ]) ]));
			sum.textContent = _('Not checked');
		}
		else if (this.mode === 'error')
			sum.textContent = _('Not checked: %s').format(str((this.preview && this.preview.error) || _('no answer')));
		else if (this.mode !== 'ok' || !this.preview)
			sum.textContent = _('Checking…');
		else {
			const rows = this.diffRows(this.now, this.then);
			const n = rows.filter(function(r) { return str(r[1]) !== str(r[2]); }).length;
			sum.textContent = n ? N_(n, '%d difference from now.', '%d differences from now.').format(n) : _('The OLT sees no difference from now.');
			table = ppg.kvDiff(rows.filter(function(r, i) { return i === 0 || str(r[1]) !== str(r[2]); }));
			const pl = this.preview.plan || {};
			if ((pl.reregister || []).length)
				kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Save & Apply makes the module re-register with the OLT.') ]));
			else if ((pl.live || []).length)
				kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Save & Apply applies the changes at once.') ]));
			(pl.refused || []).forEach(function(r) { if (r && r.key) kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Not applied: %s — %s').format(String(r.key), str(r.why)) ])); });
			(this.preview.checks || []).filter(function(c) { return c && c.ok === false; }).forEach(function(c) {
				kids.push(E('p', { 'class': 'gpp-plan' }, [ _('Refused: %s').format(str(c.why)) ]));
			});
		}
		const can = this.running && !this.trial && Object.keys(set).length > 0;
		const tb = E('button', { 'type': 'button', 'id': 'gpp-try-btn', 'class': 'btn cbi-button cbi-button-action gpa-btn', 'disabled': can ? null : '' },
			[ gpon.icon('flask', 16), _('Try it first') ]);
		tb.addEventListener('click', function() { self.tryFirst(tb); });
		const tryBox = E('div', { 'class': 'gpp-try' }, [ tb, E('p', { 'class': 'gpp-help' }, [ this.trial ? _('A trial is open: keep it or undo it first.')
			: !Object.keys(set).length ? _('Change something first: the trial tries the changes of this page.') : _('Kept if the line stays up, else undone. The page\'s changes are tried without saving them.') ]) ]);
		if (this.trial)
			tryBox.appendChild(gpon.trialBar(this.trial, { held: true, title: _('Changes on trial'), onDone: function() { return self.reload(); } }));
		kids.push(tryBox);
		if (table)
			kids.push(table);
		L.dom.content(this.pvBox, kids);
	},

	tryFirst: function(btn) {
		const self = this, set = this.draftSet();
		if (!Object.keys(set).length)
			return;
		const body = E('div', {}, [ E('p', { 'class': 'spinning' }, [ _('Checking what the trial means…') ]) ]);
		let iu = null, ok = false;
		const dlg = gpon.dialog({ title: _('Try the changes first'), body: body, opener: btn,
			actions: [ { label: _('Cancel'), cancel: true },
				{ label: _('Try it'), icon: 'flask', cls: 'cbi-button-action important gpp-try-go', disabled: true, fn: function(dl) {
					if (!ok || (iu && !iu.checked)) return;
					dl.busy(true);
					return L.resolveDefault(gpon.callProfileTry(set, false, (iu && iu.checked) ? true : undefined), null).then(function(r) {
						dl.close();
						if (r && r.ok === true && r.code === 'unchanged')
							gpon.notify(true, _('Nothing to try: the settings already hold these values.'));
						else if (r && r.ok === true)
							return self.reload();
						else if (r && r.code === 'pending')
							gpon.notify(true, _('The trial is starting. Reload the page in a minute to see it.'));
						else if (r && r.code === 'experiment-open')
							return gpon.trialBusyText(r.experiment).then(function(t) { gpon.notify(false, t); });
						else
							gpon.notify(false, _('Not tried: %s').format(String((r && r.error) || _('no answer'))));
					});
				} } ] });
		const go = function() { return dlg.node ? dlg.node.querySelector('.gpp-try-go') : null; };
		L.resolveDefault(gpon.callProfileTry(set, true, undefined), null).then(function(r) {
			const kids = [];
			if (!r || r.ok !== true) {
				const say = function(why) { L.dom.content(body, [ gpon.notice('err', [ E('p', {}, [ why ]) ]) ]); };
				if (r && r.code === 'experiment-open')
					return gpon.trialBusyText(r.experiment).then(say);
				say((r && r.code === 'no-trials') ? _('Trials are not available on this module: save the changes instead.')
					: _('Not tried: %s').format(String((r && r.error) || _('no answer'))));
				return;
			}
			const needs = Array.isArray(r.needs) ? r.needs : [];
			const costs = r.costs || {};
			kids.push(E('p', {}, [ (+costs.reregistrations > 0) ? _('The module re-registers with the OLT: the internet stops for up to a minute.')
				: _('The changes apply at once; the module does not re-register.') ]));
			kids.push(E('p', {}, [ _('Kept if the line stays up, else undone.') ]));
			if (costs.verdict === 'not-possible')
				kids.push(gpon.notice('warn', [ E('p', {}, [ _('No light reaches the module: the trial cannot be decided, and its changes are undone when it ends.') ]) ]));
			if (needs.some(function(n) { return /^--accept-one-way/.test(n); })) {
				kids.push(gpon.notice('err', [ E('p', {}, [ _('These changes cannot be tried: save them instead.') ]) ]));
				L.dom.content(body, kids);
				return;
			}
			if (needs.indexOf('--i-understand') >= 0) {
				iu = E('input', { 'type': 'checkbox', 'id': 'gpp-try-iu' });
				iu.addEventListener('change', function() { const b = go(); if (b) b.disabled = !iu.checked; });
				kids.push(E('div', { 'class': 'gpp-row' }, [ iu, E('label', { 'for': 'gpp-try-iu' }, [
					N_(+r.attempts_24h || 0, 'The module re-registered once in the last 24 hours. Try it anyway: the OLT counts another attempt.',
						'The module re-registered %d times in the last 24 hours. Try it anyway: the OLT counts another attempt.').format(+r.attempts_24h || 0) ]) ]));
			}
			L.dom.content(body, kids);
			ok = true;
			const b = go();
			if (b)
				b.disabled = !!(iu && !iu.checked);
		});
	},

	/* ---------------------------------------------------------------- the page */
	drawTop: function() {
		if (!this.topBox)
			return;
		const ed = this.editing ? this.profile(this.editing) : null;
		L.dom.content(this.topBox, [ E('span', { 'class': 'gpp-sum' }, [ ed ? _('Editing %s').format(ed.label) : (modelLabel(this.now) || '') ]),
			this.dirty() ? E('span', { 'class': 'ppg-tag warn' }, [ _('not saved') ]) : this.stagedAny ? E('span', { 'class': 'ppg-tag warn' }, [ _('saved, not applied') ]) : '' ]);
	},

	renderAll: function() {
		this.lists = {};
		this.rowsBox = E('div', { 'class': 'gpp-rows' });
		const model = this.modelSection();
		const custom = this.customSection();
		const rows = ppg.section({ id: 'rows', icon: 'sliders', title: _('Values'), body: [ this.rowsBox ] });
		const line = this.lineSection();
		const share = this.shareSection();
		const aside = this.asideSection();
		const bar = ppg.chipBar([ { id: 'model', label: _('Model'), icon: 'plate' }, { id: 'custom', label: this.group('profiles').title || '', icon: 'sliders' },
			{ id: 'rows', label: _('Values'), icon: 'sliders' }, { id: 'line', label: _('From this line'), icon: 'talk' },
			{ id: 'share', label: _('Share'), icon: 'download' } ], { label: _('Sections') });
		L.dom.content(this.root, [ bar.node, ppg.split([ model, custom, rows, line, share ], aside, { asideAfter: model }) ]);
		this.drawRows();
		this.drawAside();
		this.drawLine();
		this.drawTop();
	},

	reload: function() {
		const self = this;
		uci.unload('gpon');
		return Promise.all([ uci.load('gpon'), gpon.profileGet(null), L.resolveDefault(gpon.callAgentPage(), null),
			L.resolveDefault(uci.changes(), {}) ]).then(function(r) {
			self.setNow(r[1]);
			self.trial = gpon.trialOf(r[2]);
			self.stagedAny = !!(r[3] && r[3].gpon && r[3].gpon.length);
			self.loadFromUci();
			self.cache = {};
			self.preview = null;
			self.then = null;
			self.mode = self.running ? 'wait' : 'down';
			self.renderAll();
			self.refreshPreview(true);
		});
	},

	render: function(data) {
		const self = this;
		injectStyle();
		gpon.injectStyle();
		this.seq = 0;
		this.cache = {};
		this.widgets = [];
		this.folds = {};
		this.tables = gpon.profileTables();
		this.caps = data[2] || {};
		this.setNow(data[3]);
		this.trial = gpon.trialOf(data[4]);
		this.mt = data[5];
		this.asked = (data[6] && data[6].olt_asked) || null;
		this.names = {};
		((this.asked && this.asked.asked) || []).concat((this.asked && this.asked.expects) || []).forEach(function(r) {
			if (r && r['class'] != null && r.name)
				self.names[+r['class']] = String(r.name);
		});
		this.stagedAny = !!(data[7] && data[7].gpon && data[7].gpon.length);
		this.loadFromUci();
		this.mode = this.running ? 'wait' : 'down';
		this.ask = gpon.latest(function(set) {
			return L.resolveDefault(gpon.callProfilePreview(set), { ok: false, code: 'failed', error: _('no answer') });
		}, 800);
		this.root = E('div', { 'class': 'gpp-page' });
		this.topBox = E('div', { 'class': 'gpp-top' });
		const modeNote = E('div');
		gpon.loadMode().then(function(x) { if (!x) L.dom.content(modeNote, gpon.expertNote()); });
		this.renderAll();
		const first = this.running ? this.refreshPreview(true) : Promise.resolve();
		Promise.resolve(first).then(function() { window.setTimeout(function() { self.fromHash(); }, 0); });
		/* the library (the models' labels and service points, the installed model documents) after the page */
		ppmod.library(this.now).then(function(lib) {
			if (lib && Array.isArray(lib.devices)) {
				self.lib = lib;
				self.drawModel();
				self.drawProfiles();
			}
		});
		return E('div', {}, [
			E('h2', {}, [ _('ONT Profile') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ _('What the module presents to the OLT, value by value, and the custom profiles that change the model\'s values. Save & Apply applies them.') ]),
			modeNote, gpon.identityNotice(data[8]) || '', gpon.identityHow(), this.topBox, this.root ]);
	},

	/* D39: LuCI's own footer — Save writes the staged changes (uci.set / uci.unset / uci.add / uci.remove, LuCI's uci.save); Save &
	 * Apply then applies with LuCI's apply, never after a refused save */
	handleSave: function(ev) {
		const self = this;
		const bad = this.widgets.filter(function(w) { w.triggerValidation(); return !w.isValid(); });
		const incomplete = ROW_LISTS.some(function(k) { const l = self.lists[k]; return l && l.cards().some(function(c) { return c.block && !self.rowComplete(c.block); }); });
		if (bad.length || incomplete) {
			ui.addNotification(null, E('p', {}, [ bad.length ? String(bad[0].getValidationError() || _('A value is refused.'))
				: _('Complete or remove the rows marked "Not complete", then save again.') ]), 'danger');
			return Promise.resolve(false);
		}
		if (!this.dirty())
			return Promise.resolve(true);
		const saved = JSON.parse(this.saved);
		if (this.persona !== str(uci.get('gpon', 'onu', 'persona'))) {
			if (this.persona === '')
				uci.unset('gpon', 'onu', 'persona');
			else
				uci.set('gpon', 'onu', 'persona', this.persona);
		}
		this.shapeOpts().forEach(function(o) {
			if (self.shape[o] === saved.shape[o])
				return;
			if (self.shape[o] === '')
				uci.unset('gpon', 'onu', o);
			else
				uci.set('gpon', 'onu', o, self.shape[o]);
		});
		if (this.dropCommon)
			this.commonOpts().forEach(function(o) { uci.unset('gpon', 'onu', o); });
		this.profiles.forEach(function(p) {
			if (p.deleted) {
				if (!p.isNew)
					uci.remove('gpon', p.name);
				return;
			}
			if (p.isNew)
				uci.add('gpon', 'profile', p.name);
			uci.set('gpon', p.name, 'label', p.label);
			uci.set('gpon', p.name, 'base', p.base);
			LISTS.forEach(function(l) {
				if ((p.lists[l] || []).length)
					uci.set('gpon', p.name, l, p.lists[l].slice());
				else
					uci.unset('gpon', p.name, l);
			});
		});
		return uci.save().then(function() {
			self.stagedAny = true;
			const ed = self.editing;
			self.loadFromUci();
			self.editing = (ed && self.profile(ed)) ? ed : null;
			self.cache = {};
			self.renderAll();
			self.refreshPreview(true);
			return true;
		});
	},

	handleSaveApply: function(ev, mode) {
		return this.handleSave(ev).then(function(ok) {
			if (ok !== false)
				ui.changes.apply(mode == '0');
		});
	},

	handleReset: function(ev) {
		this.loadFromUci();
		this.cache = {};
		this.renderAll();
		this.refreshPreview(true);
		return Promise.resolve();
	}
});
