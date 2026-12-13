'use strict';
'require view';
'require poll';
'require ui';
'require rpc';
'require uci';
'require fs';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_qos as ppq';
'require tools.pp_live as live';
'require tools.pp_theme as ppt';
'require tools.pp_models as ppm';

/*
 * GPON › Connection (OURS; TASKS #486 P4, the Connection Assistant; design: port_scoping/isp_compat/DESIGN_COMPAT_ASSISTANT.md
 * §0 and §5; as built: port_scoping/isp_compat/IMPL_P4_LUCI.md).
 *
 * The one page a person who knows nothing about GPON reads top to bottom:
 *   1. the HERO: one sentence of the overall state, what to do next, and the fix button when a fix exists;
 *   2. the JOURNEY: Light · Registered · Management · Services · Traffic, a metro line of five stations
 *      (green / amber / red / grey = not yet / blue = information), the first station that does not work opened;
 *   3. SERVICES (TASKS #672): omcid's Service Map (`luci.gpon services`) — first the one line the router needs ("Router WAN:
 *      VLAN 12"), then the OLT ═ fibre ═ the module ─ cable ─ the router, one coloured lane per service named by its router VLAN
 *      (tools/gpon_svg.js serviceLanes: each side's VLAN, what the module does, delivered or why not), the local VLAN settings
 *      when set (a link to ONU Configuration), and "What the module adjusts" (collapsed): the module's overlay, one line per
 *      placement rule — the OLT never sees it;
 *   3b. WHAT THE ROUTER MUST DO (W1206 §3): shown only when the assistant raised router.advice (the device in force's
 *      router_advice rows, CODES.md) — one sentence of the page's own per row (gpon.js adviceItem), "(may not be needed)" /
 *      "(not yet confirmed)" beside a row that is not required / provisional, and "Not checked by the module." That finding is
 *      never a card: the box is its one home;
 *   4. FINDINGS: one card per problem, with its meaning, "Why we think so", a button saying what it does and its risk;
 *      identity questions open a guided form (where to find each value on the operator's equipment; the ONE picker of the
 *      device library, W1189); id.not_applied's evidence lines say where each value comes from (its fields[].from, W1189);
 *   5. PROTECTION: when the OLT tried to install its firmware (#485's guard blocked it), or when the guard is off — its state
 *      and a link to ONU Configuration, where the setting is saved (D39, W816);
 *   6. SPEEDS AND PRIORITIES (collapsed; TASKS #498 phase 5): what the OLT set up for QoS — services → GEM ports (p-bits) →
 *      queues → T-CONTs with its bandwidth limits, from the Service Map — beside what the chip was programmed with (tools/pp_qos.js panel); the
 *      chip's side (`luci.gpon qos_hw_get`, ~0.45 s on the unit) is read only when the box is opened, again at most every 30 s;
 *   7. FOR EXPERTS (collapsed): the OLT's identity, links to the module's own identity in the MIB, the Service Map decoded
 *      (per service its GEM ports, T-CONTs, queues, limits and VLAN rows; the conflicts), every finding's code and facts, the
 *      download of the assistant's report with the Service Map as JSON (the OMCI recording's downloads are on the Logger page,
 *      TASKS #710: one place for everything that leaves the module).
 *   6 and 7 are shown in expert mode only (TASKS #518, gpon.ui.expert; LUCI_SIMPLE_EXPERT_SPEC_2026-10-01.md §2): simple mode
 *      ends with one line saying what expert mode adds, and where its switch is.
 * The assistant's documents come from luci.gpon (the ASSIST block of the rpcd plugin): assist_get = omci-utils-ng's
 * diagnose.uc run in rpcd's process (cached 30 s), assist_apply / assist_undo = its fixes.uc (result codes: omci-utils-ng/
 * src/assist/CODES.md §6), services = omcid's Service Map, trace_* = `omci_trace`. The page TRANSLATES each stage, finding,
 * evidence line and button from its `code` + `facts` (CODES.md §1-§4; the tables in the CONN-PURE block) and shows the
 * assistant's English `text` / `label` only for a code it does not know. No hex, ME number or mask outside "For experts".
 * The Traffic station (TASKS #503): the assistant judges it from omci_ngd's live counters (CODES.md §1 traffic: per service when
 * the chip's GEM map is known, else the port to the router, which also carries this page's own traffic), and those are fresh
 * only while a page polls live_get — so the page subscribes to the port and GEM ids through tools/pp_live.js ({ every: 3000 }:
 * it keeps the sampler's 1 s tier running) and shows the live ↓/↑ rate under the station and per service in its panel. When the
 * assistant answered "not watched yet" / "just started", one fresh diagnosis is asked for after ~9 s of live samples.
 * traffic.unknown is drawn as INFORMATION (blue), not as a failure, and a
 * line whose other four stages are green reads "working". Polls assist_get every 10 s and redraws only when a document
 * changed; what the user opened (a station, a details box) stays open. A fix whose problem went away leaves its finding list
 * and appears under "Changes made by the assistant", with Undo. Without omci-utils-ng's assistant (assist_get: error
 * not_installed) the first two stations come from the basic status.
 */

/* why a call failed: the assistant's result CODE in words (CODES.md §6; its `error` is English, the hover-level detail), else the
 * backend's own reason, else (the call never reached it) the ubus status rpc.js resolved with */
function why(x) {
	const words = (x && typeof x === 'object') ? {
		'busy': _('another change is being made; try again in a moment'),
		'unknown-id': _('the problem it fixes is gone'),
		'no-fix': _('there is nothing to change for this'),
		'bad-value': _('the module does not accept that value'),
		'already-applied': _('it is already in place; undo it first'),
		'write-failed': _('a setting could not be saved; nothing was changed'),
		'not-applied': _('it is not in place'),
		'changed-since': _('a setting was changed since; undo would overwrite it')
	}[x.code] : null;
	if (words) return words;
	if (x && typeof x === 'object' && x.error) return x.error;
	return (typeof x === 'number') ? _('the module refused the request (status %d)').format(x) : _('unknown error');
}

const callAssist = rpc.declare({ object: 'luci.gpon', method: 'assist_get', params: [ 'refresh' ] });
const callTv = rpc.declare({ object: 'luci.gpon', method: 'tv' });   /* W1150: omcid's TV document (tv.json) */
/* TASKS #672: omcid's Service Map (service_map.json) — the services the OLT set up, how the module delivers each */
const callApply = rpc.declare({ object: 'luci.gpon', method: 'assist_apply', params: [ 'id', 'values', 'confirm' ], nobatch: true });
const callUndo = rpc.declare({ object: 'luci.gpon', method: 'assist_undo', params: [ 'id', 'force' ], nobatch: true });
const callGuard = rpc.declare({ object: 'luci.gpon', method: 'guard_set', params: [ 'enabled' ], nobatch: true });
/* W1461 LR2: the last-resort settings (omci-utils-ng src/assist/CODES.md §8): the list over the cached diagnosis, a try and an undo
 * through the fix path (fixes.uc rescue_try / rescue_undo — a try IS a fix: the journal's trial or the assistant's record) */
const callRescue = rpc.declare({ object: 'luci.gpon', method: 'rescue_get', params: [ 'refresh' ] });
const callRescueTry = rpc.declare({ object: 'luci.gpon', method: 'rescue_try', params: [ 'key', 'value', 'confirm' ], nobatch: true });
const callRescueUndo = rpc.declare({ object: 'luci.gpon', method: 'rescue_undo', params: [ 'key', 'force' ], nobatch: true });
/* D35/D36 (TASKS #622): what the OLT asked the stick to do that it never does (STATUS_SCHEMA §25) */
const callOltReq = rpc.declare({ object: 'luci.gpon', method: 'olt_requests' });
const callFwForget = rpc.declare({ object: 'luci.gpon', method: 'olt_fw_forget', params: [ 'confirm', 'restart' ], nobatch: true });
const callFwImageDelete = rpc.declare({ object: 'luci.gpon', method: 'olt_fw_image_delete', params: [ 'confirm' ], nobatch: true });

/* ---------------------------------------------------------------- pure helpers (luci_rules_check.py runs them) */
/* CONN-PURE BEGIN */
const STAGE_IDS = [ 'light', 'registered', 'omci', 'service', 'traffic' ];
const STAGE_ICONS = { light: 'light', registered: 'key', omci: 'talk', service: 'sliders', traffic: 'traffic' };
/* the OLT's brand from assist.olt / model.olt: vendor_name (omci-utils-ng's knowledge base names it — E4, W676: no table of
 * makers in this file), else the raw vendor id; null when unknown */
/* the persona (the user, 2026-11-07: "the crown jewel"), short: gpon.personaShort (W1227: one home, ONU Configuration's route strip
 * names it the same way) */

function oltName(olt) {
	const o = olt || {};
	if (o.vendor_name)
		return String(o.vendor_name);
	const id = String(o.vendor_id || '').toUpperCase();
	return id ? id : null;
}

/* -19.8 -> "−19.8 dBm" (a real minus sign); null for no reading */
function dbmText(x) {
	if (x == null || x === '' || isNaN(+x))
		return null;
	const v = +x;
	return ppt.signed(v.toFixed(1)) + ' dBm';
}

/* received optical power -> a word a person understands (GPON class B+: overload −8 dBm, sensitivity −27/−28 dBm) */
function lightQuality(x) {
	if (x == null || isNaN(+x))
		return null;
	const v = +x;
	if (v > -8) return _('very strong');
	if (v >= -24) return _('good');
	if (v >= -27) return _('weak but usable');
	return _('too weak');
}

/* the dBm figure of otop's power text ("12.34uW -19.09dBm"; "--mW --dBm" = none): the number before "dBm", never the leading
   µW / mW one; a bare number is taken as dBm */
function dbmOf(x) {
	const s = String(x == null ? '' : x), m = s.match(/(-?\d+(?:\.\d+)?)\s*dBm/);
	if (m) return parseFloat(m[1]);
	return /^\s*-?\d+(\.\d+)?\s*$/.test(s) ? parseFloat(s) : null;
}

function num(x) {
	return (x == null || x === '' || isNaN(+x)) ? null : +x;
}

/* kbit/s (the sampler's integer unit, STATUS_SCHEMA §12.1) -> "850 kbit/s" · "12.4 Mbit/s" · "1.20 Gbit/s"; null for none */
function rateText(kbps) {
	const v = num(kbps);
	if (v == null || v < 0)
		return null;
	if (v < 1000) return _('%d kbit/s').format(Math.round(v));
	if (v < 1000000) return _('%s Mbit/s').format((v / 1000).toFixed(v < 10000 ? 1 : 0));
	return _('%s Gbit/s').format((v / 1000000).toFixed(2));
}

/* "↓ 12.4 Mbit/s · ↑ 850 kbit/s" (down = towards your router); null when neither direction is known */
function ratePair(down, up) {
	const d = rateText(down), u = rateText(up);
	if (d == null && u == null)
		return null;
	return _('↓ %s · ↑ %s').format(d || '—', u || '—');
}

/* the sampler's GEM indices (gem.<i>.*_kbps, i < GEM_IDX_N: omci_ngd's live section, W974 F8) of one traffic-finding service row
 * (CODES.md §1 traffic: `gem_indices`, one per followed GEM port) */
const GEM_IDX_N = 16;
function gemIdx(r) {
	return (r && Array.isArray(r.gem_indices) ? r.gem_indices : []).filter(function(i) { return num(i) != null && i >= 0 && i < GEM_IDX_N; });
}

/* the live rates now, from a poller's latest() and the traffic stage's facts (CODES.md §1 traffic): each service the assistant
 * followed, summed over its GEM ports' indices (gem.<i>.rx_kbps = down, tx_kbps = up), and their total; else the port (uni.tx_kbps =
 * down, to the router; uni.rx_kbps = up). latest(id) -> number | null. -> { down, up, source: 'service'|'port', per: {id: {down, up}} } */
function liveRates(facts, latest) {
	const f = facts || {}, per = {};
	const followed = (f.source === 'service' && Array.isArray(f.services)) ? f.services.filter(function(r) { return gemIdx(r).length; }) : [];
	if (followed.length) {
		let down = 0, up = 0, known = false;
		followed.forEach(function(r) {
			let d = null, u = null;
			gemIdx(r).forEach(function(i) {
				const di = num(latest('gem.' + i + '.rx_kbps')), ui = num(latest('gem.' + i + '.tx_kbps'));
				if (di != null) d = (d || 0) + di;
				if (ui != null) u = (u || 0) + ui;
			});
			/* an index the sampler does not read (never counted a frame) reads null: the assistant called it idle */
			const dd = (d == null && r.idle) ? 0 : d, uu = (u == null && r.idle) ? 0 : u;
			per[r.id] = { down: dd, up: uu };
			if (dd != null) { down += dd; known = true; }
			if (uu != null) { up += uu; known = true; }
		});
		return known ? { down: down, up: up, source: 'service', per: per } : { down: null, up: null, source: 'service', per: per };
	}
	return { down: num(latest('uni.tx_kbps')), up: num(latest('uni.rx_kbps')), source: 'port', per: per };
}

/* the live ids the page subscribes to for the traffic stage */
function liveIds(facts) {
	const ids = [ 'uni.rx_kbps', 'uni.tx_kbps' ], f = facts || {};
	(Array.isArray(f.services) ? f.services : []).forEach(function(r) {
		gemIdx(r).forEach(function(i) {
			if (ids.indexOf('gem.' + i + '.rx_kbps') < 0)
				ids.push('gem.' + i + '.rx_kbps', 'gem.' + i + '.tx_kbps');
		});
	});
	return ids;
}

function stageLabel(id) {
	switch (id) {
	case 'light': return _('Light');
	case 'registered': return _('Registered');
	case 'omci': return _('Communicating with the OLT');
	case 'service': return _('Service set up');
	case 'traffic': return _('Traffic');
	}
	return String(id);
}

/* the short caption under a station, from the stage's own facts (codes and facts: omci-utils-ng/src/assist/CODES.md §1);
 * ctx: { olt, services } */
function stageCaption(st, ctx) {
	const s = st || {}, f = s.facts || {}, c = ctx || {}, code = String(s.code || '');
	const state = s.state || 'unknown';
	switch (s.id) {
	case 'light':
		if (code === 'light.none' || f.los === true) return _('no light');
		if (code === 'light.unknown') return _('not checked');
		return dbmText(f.rx_dbm) || (state === 'ok' ? _('light present') : null);
	case 'registered':
		if (state === 'ok') return _('accepted');
		if (code === 'reg.password' || code === 'reg.loid' || code === 'reg.no_id' || code === 'reg.disabled') return _('refused');
		if (code === 'reg.flap' || code === 'reg.lost') return _('keeps dropping');
		if (code === 'reg.reset_loop') return _('keeps restarting');
		if (code === 'reg.o1o2') return _('no answer yet');
		if (code === 'reg.in_progress' || code === 'reg.ranging') return _('registering…');
		break;
	case 'omci':
		if (state === 'ok') return c.olt ? (c.as ? _('%s OLT · as %s', 'the OLT\'s maker · the ONT the module answers as').format(c.olt, c.as)
			: _('%s OLT').format(c.olt)) : (c.as ? _('as %s', 'the ONT the module answers as').format(c.as) : _('talking'));
		if (code === 'omci.silent') return _('silent');
		if (code === 'omci.stalled') return _('stopped');
		if (code === 'omci.in_progress') return _('setting up…');
		/* refused_shown = the refusals the cards below account for (the actionable warnings + omci.other_refused), i.e. every
		   non-harmless refusal — so the chip and the cards reconcile (routine harmless OLT probes are not counted here). Older
		   builds without the fact fall back to facts.errors (the raw total). */
		if (code === 'omci.errors') { const rn = (num(f.refused_shown) != null) ? num(f.refused_shown) : num(f.errors);
			return (rn != null) ? N_(rn, 'one refused', '%d refused').format(rn) : _('refused'); }
		break;
	case 'service':
		if (state === 'ok') return c.services || _('set up');
		if (code === 'svc.none') return _('nothing yet');
		if (code === 'svc.not_delivered') return _('not reaching the router');
		if (code === 'svc.partial') return _('partly delivered');
		if (code === 'svc.settings') return _('check settings');
		if (code === 'svc.unclear') return _('not confirmed yet');
		break;
	case 'traffic':
		if (state === 'ok') return ratePair(f.down_kbps, f.up_kbps) || _('↓↑ flowing');
		if (code === 'traffic.down_only') return _('↓ only');
		if (code === 'traffic.up_only') return _('↑ only');
		if (code === 'traffic.none') return _('none yet');
		if (code === 'traffic.unknown') return (f.reason === 'not-watched' || f.reason === 'few-samples') ? _('counting…') : _('not counted');
		break;
	}
	if (state === 'wait') return _('not yet');
	if (state === 'unknown') return _('not checked');
	return null;
}

/* a stage in words: { text, todo } (todo = what to do, null when nothing); ctx: { olt, services }. Every code of CODES.md §1
 * has its own sentence here; a code the page does not know shows the assistant's English text. */
function stageWords(st, ctx) {
	const s = st || {}, f = s.facts || {}, c = ctx || {}, code = String(s.code || ''), state = s.state || 'unknown';
	const dbm = dbmText(f.rx_dbm), q = lightQuality(f.rx_dbm);
	const W = function(text, todo) { return { text: text, todo: todo || null }; };
	switch (code) {
	case 'light.ok':
		return W(dbm ? _('Light from the OLT reaches the module (%s, %s).').format(dbm, q) : _('Light from the OLT reaches the module.'));
	case 'light.none':
		return W(_('No light reaches the module from the fibre.'),
			_('Check that the fibre is plugged in firmly, clean and not bent.'));
	case 'light.low':
		return W(dbm ? _('The light from the fibre is too weak (%s).').format(dbm) : _('The light from the fibre is too weak.'),
			_('Clean the fibre connector and check for sharp bends. If it stays weak, the fault is further along the fibre.'));
	case 'light.high':
		return W(dbm ? _('The light from the fibre is stronger than the module is made for (%s).').format(dbm)
			: _('The light from the fibre is stronger than the module is made for.'), _('An optical attenuator between the fibre and the module brings it into range.'));
	case 'light.unknown':
	case 'reg.unknown':
	case 'omci.unknown':
		return W(_('This cannot be checked: one of the module\'s status programs is not running.'), _('Restarting the module usually fixes this.'));
	case 'reg.ok':
		return W(_('The OLT accepted this module.'));
	case 'reg.wait_light':
		return W(_('Registration starts once light reaches the module.'));
	case 'reg.in_progress':
		return W(_('The module is registering with the OLT. This normally takes less than a minute.'));
	case 'reg.o1o2':
		return W(_('The module receives light, but the OLT has not responded yet.'),
			_('Wait a minute. If this persists, check that the fibre is in the correct port.'));
	case 'reg.no_id':
		return W(_('The OLT detects this module but does not recognise its serial number.'),
			_('Set the module\'s serial number to that of the operator\'s ONT (see below).'));
	case 'reg.password':
		return W(_('The OLT refused the password this module sent.'), _('Enter the password supplied by the operator (see below).'));
	case 'reg.loid': {
		/* TASKS #656: the OLT's own LOID verdict (omcid's olt_requests.json logical_id_check) outranks the password inference;
		   facts.loid_status 2 = the LOID unknown, 3 = its password wrong, 4 = another device on the fibre uses it (W992) */
		const ls = num(f.loid_status);
		if (ls === 3)
			return W(_('The OLT refused the LOID password this module sent.'), _('Enter the LOID password supplied by the operator (see below).'));
		if (ls === 4)
			return W(_('The OLT reports that another device on this fibre already uses this LOID.'), _('Disconnect the operator\'s own device. Nothing needs to be entered here.'));
		return W(_('The OLT refused the LOID this module sent.'), _('Enter the LOID supplied by the operator (see below).'));
	}
	case 'reg.disabled':
		/* W722: the o2o3_cycle rule — the OLT knew the stick (gave it an ONU-ID or reached O4) and keeps sending it back (facts.cycles) */
		return W((num(f.cycles) > 0) ? N_(num(f.cycles), 'The OLT accepted this module, then reset its registration.',
				'The OLT accepts this module, then keeps resetting its registration (%d times).').format(num(f.cycles))
			: _('The OLT has switched this module off.'), _('Check the serial number: the OLT accepts only the device it was set up for.'));
	case 'reg.ranging':
		return W(_('The OLT started to register the module but did not finish.'), _('Check the fibre, then restart the module.'));
	case 'reg.flap':
		return W((num(f.o5_leaves_10min) != null) ? N_(num(f.o5_leaves_10min), 'The registration dropped once in 10 minutes.', 'The registration keeps dropping (%d times in 10 minutes).').format(num(f.o5_leaves_10min))
			: _('The registration keeps dropping.'), _('Check the fibre connection, and that no other device with this serial number is connected to the same OLT.'));
	case 'reg.lost':
		return W(_('The module briefly lost the operator\'s signal and is reconnecting.'), _('Check the fibre if this repeats.'));
	case 'reg.reset_loop':   /* W943: reg.flap's condition while omci.reset_loop names the answer the OLT rejects */
		return W(_('The OLT accepts this module, then keeps restarting its set-up.'), _('The finding below names the answer it rejects.'));
	case 'omci.ok':
		return W(c.olt ? _('The OLT (%s) is communicating with the module and has read its settings.').format(c.olt)
			: _('The OLT is communicating with the module and has read its settings.'));
	case 'omci.wait_reg':
		return W(_('The OLT sends the configuration once the module is registered.'));
	case 'omci.in_progress':
		return W(_('The operator is setting up this module. This can take a minute or two.'));
	case 'omci.silent':
		return W(_('The OLT accepted the module but has not started provisioning it.'),
			_('Wait a few minutes. If nothing changes, restart the module.'));
	case 'omci.stalled':
		return W(_('The OLT read the module\'s identity, then stopped.'),
			_('The OLT probably checks the ONT model. Copy the identity of the operator\'s ONT (see below).'));
	case 'omci.errors':
		return W(_('The module could not answer some OLT requests.'), _('See the findings below.'));
	case 'svc.ok':
		/* TASKS #660 (W934): two-way traffic observed on a service outranks a setting the assistant reads as not matching (facts
		   outranked = the code it replaced); the findings stay listed below */
		if (f.outranked)
			return W(c.services ? _('The OLT provisioned: %s. Traffic passes on it both ways.').format(c.services)
				: _('The OLT provisioned an internet service on this module, and traffic passes on it both ways.'));
		return W(c.services ? _('The OLT provisioned: %s.').format(c.services) : _('The OLT provisioned a service on this module.'));
	case 'svc.wait_omci':
		return W(_('The service is set up after the operator has sent its settings.'));
	case 'svc.none':
		return W(_('The operator has not set up any service on this module yet.'),
			_('The line may still be awaiting activation.'));
	case 'svc.not_delivered':
		return W(_('The OLT set up its services, but none of them reaches the router.'), _('See the findings below.'));
	case 'svc.partial':
		return W(_('Some of the services the OLT set up do not reach the router.'), _('See the findings below.'));
	case 'svc.settings':
		return W(_('The service is set up, but the module\'s own settings need attention.'), _('See the findings below.'));
	case 'svc.unclear':
		return W(_('The OLT set up a service, but the module cannot tell yet whether it reaches the router.'));
	case 'svc.unknown':
		return W(_('The module cannot tell which services the OLT provisioned yet.'));
	case 'traffic.ok':
		return W((f.source === 'port') ? _('Traffic flows between the router and the module in both directions. This page\'s own traffic counts too.')
			: _('Traffic flows in both directions.'));
	case 'traffic.wait_service':
		return W(_('Traffic can flow once the service is set up.'));
	case 'traffic.none':
		return W(_('Everything is set up, but no traffic passes yet.'),
			_('Check that the router is set to connect to the internet (PPPoE or DHCP) on this port.'));
	case 'traffic.down_only':
		return W(_('Traffic arrives from the OLT, but nothing goes back.'), _('The router\'s VLAN setting may be wrong. See the findings below.'));
	case 'traffic.up_only':
		return W(_('The router sends traffic, but nothing comes back from the OLT.'), _('Check the router\'s VLAN and login settings.'));
	case 'traffic.unknown':
		if (f.reason === 'not-watched' || f.reason === 'few-samples')
			return W(_('The module counts traffic only while a page watches it. This page does, so the result follows in a few seconds.'));
		return W(_('The module cannot count the traffic. If the router is online, the service is working.'));
	}
	if (state === 'wait')
		return W(_('Not reached yet: the step before this one has to work first.'));
	if (s.text)
		return W(String(s.text));
	return W(state === 'ok' ? _('Working') : state === 'unknown' ? _('This step could not be checked.') : stateWordPlain(state));
}

function stateWordPlain(state) {
	switch (state) {
	case 'ok': return _('Working');
	case 'warn': return _('Needs attention');
	case 'err': return _('Not working');
	}
	return _('Unknown');
}

/* W1232: facts.decided_by — the shape in force does not read the fix's option, so no change is offered (CODES.md §1) */
function decidedBy(x) {
	return (x.decided_by === 'model') ? _('The model\'s own layout decides this; choose another model to change it.')
		: (x.decided_by === 'template') ? _('The template chosen in the settings decides this; choose another template to change it.')
		: null;
}

/* a finding in words: { title, meaning, action, known } from its code + facts (CODES.md §2, §4); for a code the page does
 * not know: the assistant's English text, detail and button label */
function findingWords(fd) {
	const f = fd || {}, x = f.facts || {}, fix = f.fix || {}, code = String(f.code || '');
	const vid = num(x.vid);
	const w = { title: null, meaning: null, action: null, known: true };
	const vids = Array.isArray(x.vids) ? x.vids : [];
	switch (code) {
	case 'id.serial':
		w.title = _('The OLT does not recognise this module\'s serial number');
		w.meaning = _('Operators register the serial number of the ONT they supplied. This module must present that number.');
		w.action = _('Enter the serial number');
		break;
	case 'reg.power_stepping':
		/* TASKS #605 (W872): the O3 stall's second cause — the provider never hears the stick at its launch power. The offer
		   switches gpon.onu.sn_power_cycling on (ONU Configuration's Expert "Discovery Power Stepping"); facts.on: already on */
		w.title = _('The OLT may not receive this module at the requested power');
		w.meaning = (x.on === true) ? _('The module already alternates between full and reduced power. If the OLT still does not respond, check the fibre.')
			: _('If the serial number is correct, the module can alternate between full and reduced power until the OLT responds.');
		w.action = _('Alternate full and reduced power');
		break;
	case 'id.loid':
		/* TASKS #656: by the OLT's verdict — 2 the LOID is unknown, 3 its password is wrong, 4 another ONU uses it */
		if (num(x.status) === 4) {
			w.title = _('Another device on this fibre uses the same LOID');
			w.meaning = _('The OLT already has another device registered with this LOID. Disconnect the operator\'s ONT: the OLT accepts one device per LOID.');
		} else if (num(x.status) === 3) {
			w.title = _('The OLT rejected the LOID password');
			w.meaning = _('The OLT knows the LOID, but the password does not match. Enter the password that belongs to the LOID.');
			w.action = _('Enter the LOID password');
		} else {
			w.title = _('The OLT does not recognise this module\'s LOID');
			w.meaning = _('Operators that check a LOID register the one of the ONT they supplied. Enter that LOID, and its password if the operator uses one.');
			w.action = _('Enter the LOID');
		}
		break;
	case 'id.password':
		w.title = _('The OLT rejected the registration password');
		w.meaning = _('Some operators check a password when the module registers. Enter the one the operator supplied.');
		w.action = _('Enter the password');
		break;
	case 'id.olt_checks_identity':
		w.title = _('The OLT checks which ONT model is connected');
		w.meaning = _('The OLT read this module\'s model and versions, then stopped. Copying the operator\'s ONT identity typically fixes this.');
		w.action = _('Copy the operator\'s ONT identity');
		break;
	case 'id.not_applied':
		/* E5 (W685, FD13): what the OLT read differs from the settings (ev.identity_sent lists each value) */
		w.title = _('The OLT received a different identity than the configured one');
		w.meaning = _('The module did not send the configured values, so the OLT receives different ones. Restart the module; if this persists, report it.');
		break;
	case 'me.unknown_class': {
		if (x.maker_refuses) {   /* TASKS #664 / W1101: the device the module answers as refuses it the same way — information, nothing to do */
			if (num(x['class']) === 441) {
				w.title = _('The OLT reads the module\'s restart history');
				w.meaning = _('The OLT asked for the module\'s restart history. The operator\'s own ONT does not keep one either and answers the same way: no effect.');
			}
			else {
				w.title = _('The OLT requests an item the operator\'s own device does not have either');
				w.meaning = _('The device the module answers as does not have item %d either and answers the same way, so this has no effect.').format(num(x['class']));
			}
			break;
		}
		/* W1119 B6: the OEM rule answers everything the OLT asks about as present, so an "unknown item" answer here is the device's own
		   (own / oem) or one the module could not place (other) — never "an entity this module does not implement" */
		w.title = (x.why === 'own') ? _('The OLT requests an item this module does not have')
			: (x.why === 'oem') ? _('The OLT requests an item the operator\'s own ONT does not have either')
			: _('The module answered "unknown item" for OMCI entity %d').format(num(x['class']));
		/* facts.owner 'vendor-specific' = a vendor range whose maker is not known (diagnose.uc class_owner): no maker to name */
		const maker = (x.owner && x.owner !== 'vendor-specific') ? x.owner : null;
		/* W695: a standard class carries its G.988 name (facts.g988_name, null for a vendor class) */
		const what = (typeof x.g988_name === 'string' && x.g988_name && num(x['class']) != null)
			? _('The OLT requested "%s" (OMCI entity %d).').format(x.g988_name, num(x['class']))
			: maker ? _('The OLT requested OMCI entity %d, specific to %s.').format(num(x['class']), maker)
			: _('The OLT requested OMCI entity %d.').format(num(x['class']));
		/* W1101: facts.why — own (the module's own serial: its own firmware's answers), oem (the stock ONT's facts), other (store full …) */
		const said = (x.why === 'own') ? _('The module answers as its own firmware does: it does not have this item.')
			: (x.why === 'oem') ? _('The operator\'s own ONT, which the module answers as, does not have it either.')
			: null;
		w.meaning = what + ' ' + (said ? said + ' ' : '') + (x.harmless
			? _('The service does not depend on this item.')
			: _('If the service does not work, report it from the PON Logger page.'));
		break;
	}
	case 'omci.reset_loop': {   /* W943: the OLT restarts the set-up right after one answer it rejects */
		w.title = _('The OLT restarts the set-up over one answer');
		const cls = num(x['class']);
		const what = (typeof x.g988_name === 'string' && x.g988_name) ? _('Each time, the OLT restarted right after requesting "%s" (OMCI entity %d).').format(x.g988_name, cls)
			: (x.owner && x.owner !== 'vendor-specific') ? _('Each time, the OLT restarted right after requesting OMCI entity %d, specific to %s.').format(cls, x.owner)
			: _('Each time, the OLT restarted right after requesting OMCI entity %d.').format(cls);
		w.meaning = what + ' ' + _('Download the report from the PON Logger page and send it, so support for it can be added.');
		break;
	}
	case 'svc.vlans_passed': {
		const v = Array.isArray(x.vids) ? x.vids.filter(function(n) { return num(n) != null; }) : [];
		w.title = N_(v.length, 'The operator\'s VLAN %s reaches the router tagged, as it is', 'The operator\'s VLANs %s reach the router tagged, as they are').format(v.join(', '));
		w.meaning = _('A router that tags these VLANs itself (TV, phone) reaches them without any setting here.');
		break;
	}
	case 'svc.absent_uni_duplicate': {   /* TASKS #754 (W1180): services set up for a port the module does not have, whose VLANs the
		                                   delivered services already carry and whose GEM ports carry no frames — information */
		const n = Array.isArray(x.duplicates) && x.duplicates.length ? x.duplicates.length : 1;
		const v = vids.filter(function(k) { return num(k) != null; });
		const nv = v.length;
		w.title = N_(n, 'The OLT also set up a service for an Ethernet port this module does not have', 'The OLT also set up %d services for an Ethernet port this module does not have').format(n);
		w.meaning = nv ? N_(nv, 'VLAN %s already reaches the router through the services the module delivers. Nothing travels on the extra set-up, so no action is needed.', 'VLANs %s already reach the router through the services the module delivers. Nothing travels on the extra set-up, so no action is needed.').format(v.join(', '))
			: _('Nothing travels on the extra set-up, so no action is needed.');
		break;
	}
	case 'svc.same_vlan': {   /* r684 (part K2): services the OLT set up for another port of its ONT model whose VLANs the router
		                         already gets from the services delivered, and whose GEM ports carry no frames — information */
		const n = Array.isArray(x.duplicates) && x.duplicates.length ? x.duplicates.length : 1;
		const v = vids.filter(function(k) { return num(k) != null; });
		const nv = v.length;
		w.title = N_(n, 'The OLT also set up a service for another port of the operator\'s ONT', 'The OLT also set up %d services for another port of the operator\'s ONT').format(n);
		w.meaning = nv ? N_(nv, 'VLAN %s already reaches the router through the services the module delivers. Nothing travels on the extra set-up, so no action is needed.', 'VLANs %s already reach the router through the services the module delivers. Nothing travels on the extra set-up, so no action is needed.').format(v.join(', '))
			: _('Nothing travels on the extra set-up, so no action is needed.');
		break;
	}
	case 'me.unknown_instance':
		w.title = _('The operator expects the Ethernet port under another number');
		w.meaning = decidedBy(x) ? _('The OLT looks for the Ethernet port under a number this module does not use.') + ' ' + decidedBy(x)
			: _('The OLT looks for the Ethernet port under a number this module does not use. The module can use that number instead.');
		w.action = (num(x.slot) != null) ? _('Use port number %d').format(num(x.slot)) : _('Use the number the OLT expects');
		break;
	case 'me.uni_type':
		w.title = _('The operator expects a different kind of Ethernet port');
		w.meaning = (x.wants === 'veip') ? _('It set up a home-gateway style port (VEIP), but the module shows a plain Ethernet port.')
			: (x.wants === 'pptp') ? _('It set up a plain Ethernet port, but the module shows a home-gateway style port (VEIP).')
			: _('It set up its service on a port type the module does not show.');
		/* W681 (#526 FD10) */
		w.meaning += ' ' + _('With the fibre in, a wrong type can make the operator drop the module\'s registration.') +
			(decidedBy(x) ? ' ' + decidedBy(x) : '');
		w.action = (x.wants === 'veip') ? _('Switch to the home-gateway port type') : (x.wants === 'pptp') ? _('Switch to the plain Ethernet port type')
			: _('Switch to the port type the OLT expects');
		break;
	case 'id.host_serial':
		/* W771 (#597 FD3/IO5); W922 (#657 D2): a usable serial the router writes becomes gpon.onu.nSerial — only a refused one */
		w.title = _('The router wrote a serial number into the module that the module cannot use');
		w.meaning = _('A serial number the router writes becomes the module\'s setting when it is 4 characters followed by 8 hex digits. This one is not, so the module keeps registering with the serial number in its settings.');
		break;
	case 'omci.other_refused': {
		/* the refused requests no other finding covers, each in its evidence line (ev.other_refused). facts.harmless (#716): all of
		   them harmless = a quiet line in Services (W1119 B5); else the card the amber OMCI stage points at, with no claim that the
		   service does not depend on them. facts.reads + facts.writes = every request those lines list */
		const nr = (num(x.reads) || 0) + (num(x.writes) || 0);
		if (x.harmless === true) {
			w.title = nr ? N_(nr, 'The module refused %d request the services do not use', 'The module refused %d requests the services do not use').format(nr)
				: _('The module refused requests the services do not use');
			w.meaning = _('The internet service does not depend on them. No action is needed.');
		}
		else {
			w.title = nr ? N_(nr, 'The module refused %d other request of the OLT', 'The module refused %d other requests of the OLT').format(nr)
				: _('The module refused other requests of the OLT');
			w.meaning = _('No other finding explains them. If a service does not work, report it from the PON Logger page.');
		}
		break;
	}
	case 'svc.pbit_gap': {   /* W1460 H1 (TASKS #878): the router's upload carries a priority the OLT gave no channel */
		const v = num(x.vid), p = num(x.pbit), to = num(x.to_pbit);
		w.title = _('The OLT gave this service no channel for the priority its upload carries');
		w.meaning = ((v != null && p != null)
			? (x.router_vid === 'untagged'
				? _('The router sends VLAN %d untagged, and its upload leaves the module with priority %d.').format(v, p)
				: x.router_own
					? _('The router marks its upload on VLAN %d with priority %d.').format(v, p)
					: _('The operator\'s own rule marks the upload on VLAN %d with priority %d.').format(v, p)) + ' '
			: '') +
			_('The operator set up no channel for that priority, so the upload is lost and the service cannot work.') +
			((fix.label_code === 'fix.remark_priority' && to != null)
				? ' ' + _('The module can send it with priority %d, which has a channel. The change is tried first and undone if the line goes down.').format(to)
				: (x.router_vid === 'untagged' && v != null && to != null)
					? ' ' + _('The module cannot change that priority. A router that sends it on VLAN %d with priority %d uses a channel.').format(v, to)
					: ' ' + _('Only the operator can add a channel for it.'));
		if (fix.label_code === 'fix.remark_priority' && to != null)
			w.action = _('Send the upload with priority %d').format(to);
		break;
	}
	case 'svc.not_delivered_one': {   /* TASKS #672: one service of the Service Map that does not reach the router */
		const gems = Array.isArray(x.gems) ? x.gems.filter(function(g) { return num(g) != null; }) : [];
		w.title = _('A service the OLT set up does not reach the router');
		w.meaning = (gems.length ? N_(gems.length, 'It travels on GEM port %s.', 'It travels on GEM ports %s.').format(gems.join(', ')) + ' ' : '') +
			_('The module could not connect it to the router. The Services section shows which one; For experts has the details.');
		break;
	}
	case 'mc.tv': {   /* TASKS #727 (W1136): a TV service set up for the router whose frames have not been seen reaching it */
		const arr = num(x.arrived), ch = num(x.channels), fwd = num(x.forwarded);
		if (x.state === 'unknown') {
			w.title = _('TV is set up for the router');
			w.meaning = _('The module cannot count the TV traffic on this service, so it cannot tell whether TV reaches the router.');
		}
		else if (arr != null && arr >= 1000 && ch && fwd) {   /* TASKS #891: some frames pass — a set at rest, not a fault */
			w.title = _('TV is set up for the router. Little TV traffic has reached it so far.');
			w.meaning = N_(ch, 'The module holds %d channel for the router. Frames passed to it so far: %d, too few for a programme being watched.',
				'The module holds %d channels for the router. Frames passed to it so far: %d, too few for a programme being watched.').format(ch, fwd);
		}
		else if (arr != null && arr >= 1000 && ch) {
			w.title = _('TV is set up, but no TV traffic reaches the router');
			w.meaning = N_(ch, 'TV traffic arrives and the module holds %d channel for the router, yet none passes to it.',
				'TV traffic arrives and the module holds %d channels for the router, yet none passes to it.').format(ch);
		}
		else {
			w.title = _('TV is set up for the router. No TV traffic has reached it yet.');
			w.meaning = (arr != null && arr >= 1000)
				? _('TV traffic arrives from the operator, possibly other subscribers\' channels. The module passes a channel once the router asks for it, and it holds no such request now.')
				: _('The module passes a channel once the router asks for it.');
		}
		break;
	}
	case 'svc.conflict':   /* TASKS #672, #787: a rule the compile could not place — who set it is the Service Map's conflicts[].source
	                          (olt · module · owner; none: a map written before r684) */
		if (x.source === 'olt') {
			w.title = _('The OLT set up a VLAN rule the module cannot place exactly as sent');
			w.meaning = _('This is the OLT\'s own rule, not a setting on this module. Each service\'s own line says whether it reaches the router.');
		}
		else if (x.source === 'module') {
			w.title = _('The module cannot apply a VLAN rule of its own');
			w.meaning = _('The module adds such rules itself, beyond what the OLT sent. It is not a setting on this module. Each service\'s own line says whether it reaches the router.');
		}
		else if (x.source === 'owner') {
			w.title = _('A VLAN setting made on this module cannot be applied');
			w.meaning = _('It does not fit the services the OLT set up. The ONU Configuration page says why it is not in force.');
		}
		else {
			w.title = _('A VLAN rule cannot be placed on the OLT\'s services');
			w.meaning = _('The service overview does not say who set it.');
		}
		break;
	case 'mgmt.not_delivered':   /* TASKS #672: local.mgmt_delivered false */
		w.title = _('The management VLAN does not reach the module');
		w.meaning = (vid != null || num(x.mgmt_vlan) != null)
			? _('None of the OLT\'s services carries VLAN %d, so the module cannot receive it. Check the management VLAN on the ONU Configuration page.').format(num(x.mgmt_vlan) != null ? num(x.mgmt_vlan) : vid)
			: _('None of the OLT\'s services carries the management VLAN, so the module cannot receive it. Check it on the ONU Configuration page.');
		break;
	case 'mgmt.vlan_local':
		/* W784 (#604): information only — a management VLAN terminates on the stick */
		w.title = _('The management VLAN stays on the module');
		w.meaning = _('A management VLAN is set, so the module handles it: by default it requests an address on it. Its traffic stays on the module and does not reach the LAN.');
		break;
	case 'omcid.not_answering':
		/* TASKS #583 (W740): the model build got no answer from omcid; the monitor restarts it by itself */
		w.title = _('The GPON service does not answer');
		w.meaning = _('It handles everything the OLT sets up. The module restarts it by itself: check again in a minute. If this persists, restart the module.');
		break;
	case 'omcid.persona': {
		/* TASKS #687 (W1064): omcid answers the OLT as the operator's own device; the owner is told what that means */
		const nd = (Array.isArray(x.not_delivered) ? x.not_delivered : []).map(function(c) {
			return (c && typeof c.name === 'string' && c.name) ? c.name : _('entity %d').format(num(c && c['class']));
		});
		w.title = _('The module presents itself to the OLT as %s').format(String(x.label || x.name || ''));
		w.meaning = nd.length ? _("The OLT sees that device's equipment. It can set up %s, which this module has no hardware for: kept, not delivered.").format(nd.join(', '))
			: _("The OLT sees that device's equipment.");
		break;
	}
	case 'omcid.accepted': {
		/* TASKS #689 (W1066, W1079); W1119 B1 (#716): under the OEM rule the module answers as the operator's ONT does — a setting it
		   cannot carry out is kept as sent, and a question about an item is answered as that device would. Quiet information (the
		   Services section), never a card: it is the design, not a shortfall. No "does not reach the traffic" claim: omcid can copy a
		   kept VLAN operation onto the router port (omcid_place.c) */
		const items = (Array.isArray(x.names) ? x.names : []).map(function(c) {
			return (c && typeof c.name === 'string' && c.name) ? c.name : _('entity %d').format(num(c && c['class']));
		});
		const asked = num(x.asked) || 0, n = Math.max((num(x.accepted) || 0) - asked, 0);
		w.title = _('Answered as the operator\'s device');
		const said = [];
		if (n > 0)
			said.push(items.length ? N_(n, 'The module keeps %d setting of the OLT as sent, without carrying it out: %s.',
				'The module keeps %d settings of the OLT as sent, without carrying them out: %s.').format(n, items.join(', '))
				: N_(n, 'The module keeps %d setting of the OLT as sent, without carrying it out.',
				'The module keeps %d settings of the OLT as sent, without carrying them out.').format(n));
		if (asked > 0)
			said.push(N_(asked, '%d of the OLT\'s questions was answered as the operator\'s device answers it.',
				'%d of the OLT\'s questions were answered as the operator\'s device answers them.').format(asked));
		w.meaning = said.join(' ');
		break;
	}
	case 'omcid.refused': {
		/* W1079 (Q2): a request the module drives but could not fit (a hardware table full, memory, the MIB full) */
		const cause = { driver: _('the hardware had no room for it'), memory: _('the module was short of memory'),
			mib_full: _('the module had no room for another item') };
		const items = (Array.isArray(x.items) ? x.items : []).filter(function(i) { return i && num(i['class']) != null; });
		const n = items.length || num(x.refused) || 0;
		w.title = N_(n, 'The module could not carry out %d request from the OLT', 'The module could not carry out %d requests from the OLT').format(n);
		w.meaning = items.map(function(i) {
			return _('%s (item %d, instance %s): %s.').format(
				(typeof i.name === 'string' && i.name) ? i.name : _('entity %d').format(num(i['class'])), num(i['class']),
				'0x' + ('000' + (num(i.instance) || 0).toString(16)).slice(-4), cause[i.cause] || _('it could not be carried out'));
		}).concat([ N_(n, 'The service that needs it does not reach the router.', 'The services that need them do not reach the router.') ]).join(' ');
		break;
	}
	case 'fw.push_blocked':
		w.title = _('The operator tried to install its own firmware');
		w.meaning = _('The module blocked it. The firmware and the backup are intact.');
		break;
	case 'fw.guard_off':
		w.title = _('Firmware protection is off');
		w.meaning = _('This firmware still never installs the operator\'s firmware; only this extra safety net is off.');
		w.action = _('Turn protection back on');
		break;
	case 'reg.ranging_loop':
		/* #599 FD5 (W774): the OLT keeps starting ranging and falling back; info only, no apply (gpon.ploam.ploam_timeout_1 is Expert-only) */
		w.title = _('The OLT keeps starting this module\'s registration without completing it');
		w.meaning = _('If the serial number and the fibre are fine, each registration attempt may time out before the OLT completes it. Check the fibre and its length first.');
		break;
	case 'me.ip_hosts':
		/* #599 MT1 (W774): a ZTE OLT provisions ME 134 instances the bridging stick does not have — info only */
		w.title = _('The OLT provisions more internet connections on this module than it offers');
		w.meaning = _('This module passes the operator\'s connections through to the router, which handles them. The extra ones are not needed here.') +
			(decidedBy(x) ? ' ' + decidedBy(x) : '');
		/* W866 (TASKS #633 MT1): the offer — gpon.onu.ip_hosts = facts.offer (ONU Configuration's "IP Hosts") */
		if (fix.label_code === 'fix.set_ip_hosts' && num(x.offer) != null)
			w.action = N_(num(x.offer), 'Offer %d connection', 'Offer %d connections').format(num(x.offer));
		break;
	case 'us.header_clip':
		/* #599 (W773 §4.8): the OLT asked for an upstream burst header longer than 1024 bits; the stick clips it like 7.5.1 */
		w.title = _('The OLT requested a longer upstream burst preamble than this module sends');
		w.meaning = _('The chip sends at most 1024 bits of burst preamble; the OLT requested more. This module truncates it, exactly as the original firmware does. This is an OLT setting, not a module fault.');
		break;
	case 'ploam.alloc_reorder':
		/* #599 (W773 §5): a re-ranging re-sent the same upload channels in a new order; info only, the stick matches 7.5.1 */
		w.title = _('The OLT reordered this module\'s upstream channels after a reconnection');
		w.meaning = _('This module handles the new order the same way the original firmware does. If the upload stops working after a reconnection, report it from the PON Logger page.');
		break;
	default:
		w.known = false;
		w.title = f.text ? String(f.text) : _('Something to check');
		w.meaning = f.detail ? String(f.detail) : null;
		w.action = fix.label ? String(fix.label) : _('Make this change');
	}
	return w;
}

/* an evidence line in words (CODES.md §3); an unknown code shows the assistant's English text */
function evidenceWords(e) {
	const x = (e && e.facts) || {}, n = function(k) { return num(x[k]); };
	switch (e && e.code) {
	case 'ev.identity_sent': {
		/* E5 (W685, FD13): one value the OLT read (as sent) next to the one the module presents, the row named by the tables (its
		   `id`: a row of persona.cells[], part R2a) */
		const label = gpon.cellName(x.id);
		return label ? _('%s: the OLT read "%s", and the module presents "%s".').format(label, String(x.sent != null ? x.sent : ''),
			String(x.setting != null ? x.setting : '')) : null;
	}
	case 'ev.sn_no_id': return _('The module announced its serial number, but the OLT never gave it its number on the fibre (ONU-ID).');
	case 'ev.password_then_stop': return _('The OLT requested the password, then deregistered the module immediately after the response.');
	case 'ev.loid_verdict': return (n('status') === 4) ? _('The OLT checked the LOID and reported that another device already uses it.')
		: (n('status') === 3) ? _('The OLT checked the LOID and reported that its password is wrong.')
		: _('The OLT checked the LOID and reported that it does not know it.');
	case 'ev.stall': return _('The OLT stopped sending configuration and has been silent for over a minute.');
	case 'ev.identity_reads': return _('Just before it stopped, it read this module\'s make, model and software version.');
	case 'ev.no_recording': return _('No recording of the messages is available, so this is a likely cause, not a certain one.');
	case 'ev.reset_loop': return (n('resets') != null && n('window_s') != null)
		? _('The OLT restarted the set-up %d times in the last %d minutes.').format(n('resets'), Math.max(1, Math.round(n('window_s') / 60))) : null;
	case 'ev.reset_resent': return (n('sends') != null) ? _('The OLT sent that request %d times before giving up.').format(n('sends')) : null;
	case 'ev.reset_trigger': return (n('before_resets') != null && n('before_resets') > 1)
		? _('It came right before %d of the recorded restarts.').format(n('before_resets'))
		: _('It came right before the newest restart.');
	case 'ev.unknown_me': return (n('answers') != null) ? N_(n('answers'), 'The module answered "unknown item" once.', 'The module answered "unknown item" %d times.').format(n('answers')) : _('The module answered "unknown item".');
	case 'ev.other_refused': {
		/* one class answered as not there, by its item number (the raw OMCI name carries jargon) and a plain kind, counted by reads vs
		   set-ups so the overall count reconciles (CODES.md §3) */
		const cls = num(x['class']);
		const nm = (x.kind === 'pm') ? _('Item %d (a counter)').format(cls)
			: x.stick_item ? _('Item %d (an item this module uses for something else)').format(cls)   /* W771 FD4 */
			: _('Item %d (a feature)').format(cls);
		const r = n('reads') || 0, wr = n('writes') || 0;
		if (r && wr) return _('%s: refused — %d reads, %d set-up requests.').format(nm, r, wr);
		if (wr) return N_(wr, '%s: refused — one set-up request.', '%s: refused — %d set-up requests.').format(nm, wr);
		return N_(r, '%s: refused — one read.', '%s: refused — %d reads.').format(nm, r);
	}
	case 'ev.host_serial': return _('The serial number the router wrote is not 4 characters followed by 8 hex digits.');
	case 'ev.unknown_instance': return (n('slot') != null) ? _('The module answered "unknown port" to requests for port number %d.').format(n('slot')) : _('The module answered "unknown port".');
	case 'ev.uni_pointer': return (x.wants === 'veip') ? _('The OLT provisioned its service on a virtual port, as for a router-type ONT.')
		: _('The OLT provisioned its service on a physical Ethernet port.');
	case 'ev.service_traffic': return (ratePair(n('down_kbps'), n('up_kbps')) != null)
		? _('Traffic passes both ways on this service (%s).').format(ratePair(n('down_kbps'), n('up_kbps')))
		: _('Traffic passes both ways on this service.');
	case 'ev.guard_blocked': return guardLine(x);
	case 'ev.remote_control': return remoteControlLine(x);   /* TASKS #600 */
	case 'ev.ranging_loop': return (n('loops') != null && n('secs') != null) ? _('Registration started and stopped %d times in the last %d seconds.').format(n('loops'), n('secs')) : null;   /* #599 FD5 */
	case 'ev.ip_hosts': return (n('answers') != null) ? N_(n('answers'), 'The module answered "unknown" to %d request for another internet connection.', 'The module answered "unknown" to %d requests for another internet connection.').format(n('answers')) : null;   /* #599 MT1 */
	case 'ev.header_clip': return (n('bits') != null) ? _('The OLT requested a %d-bit upstream burst preamble; the limit is 1024.').format(n('bits')) : null;   /* #599 W773 §4.8 */
	case 'ev.alloc_reorder': return (n('count') != null) ? N_(n('count'), 'The operator re-sent %d upload channel in a new order after a reconnection.', 'The operator re-sent %d upload channels in a new order after a reconnection.').format(n('count')) : null;   /* #599 W773 §5 */
	case 'ev.guard_setting': return _('The protection setting is off.');
	case 'ev.omcid_no_answer': return _('The GPON service gave no answer within 1.5 seconds.');   /* TASKS #583 */
	/* W681 (#526) */
	case 'ev.veip_pointer': return (n('slot') != null) ? _('The module refused VLAN settings for a virtual port in slot %d (no such port here).').format(n('slot'))
		: null;
	case 'ev.mgmt_local': return _('A management VLAN is set, so the module keeps it and does not pass it to the LAN.');
	/* W1071: the default policy's stored requests, read as the set-up's refusals */
	case 'ev.veip_pointer_stored': return (n('slot') != null) ? _('The module kept, without applying, VLAN settings for a virtual port in slot %d (no such port here).').format(n('slot')) : null;
	case 'ev.unknown_instance_stored': return (n('slot') != null) ? _('The module kept, without applying, settings for a port in slot %d (no such port here).').format(n('slot')) : null;
	case 'ev.services_lost': { const l = Array.isArray(x.lost) ? x.lost.length : 0;   /* W1101: what a stored request costs */
		return l ? N_(l, '%d service the OLT set up there does not reach the router.', '%d services the OLT set up there do not reach the router.').format(l) : null; }
	case 'ev.service_map': { const g = Array.isArray(x.gems) ? x.gems.length : 0;
		return g ? N_(g, 'Its data travels on %d channel from the OLT.', 'Its data travels on %d channels from the OLT.').format(g) : null; }
	}
	return null;
}

/* the risk chip's key (CODES.md §5 fix.risk; else from tier and kind): 0 = safe · 1 = the provider can notice (tested first)
 * · 'ask' = needs your provider's box · 2 = the stick reconnects · 'down' = it changes how the provider's traffic reaches the
 * router (a 'down' risk: tier 2, nothing reaches the provider, no reconnect) · 'power' = the provider sees the stick's
 * launch power change (reg.power_stepping, W872: tier 2, no reconnect); null = no fix */
function riskKey(fix) {
	if (!fix || !fix.kind || fix.kind === 'none')
		return null;
	switch (fix.risk) {
	case 'safe': return 0;
	case 'needs_info': return 'ask';
	case 'reconnects': return 2;
	case 'launch_power': return 'power';
	case 'untested': return 'untested';   /* W1461 LR1/LR2: a last-resort setting no line of ours has shown to work */
	}
	if (fix.kind === 'ask')
		return 'ask';
	const t = num(fix.tier);
	return (t === 0 || t === 1) ? t : 2;
}

/* an identity fix on trial (CODES.md §0 applied_mode / applied_fixes[].mode `trial`: the journal keeps it while the line stays up,
 * else undoes it; Undo is the page's own) — its one line beside the applied fix */
function trialLine() {
	return E('span', { 'class': 'gpa-small gpa-muted', 'style': 'display:block', 'data-trial': '' }, [ gpon.trialText(null, true) ]);
}

/* 'open' | 'applied' — from the finding's `applied` (CODES.md §0) */
function applyState(f) {
	return (f && f.applied) ? 'applied' : 'open';
}

/* findings to show as cards: the firmware ones live in the Protection card, router.advice in "What the router must do" (W1206 §3);
 * errors first, then warnings, then information;
 * applied ones after the open ones; otherwise in the assistant's order */
function cardFindings(list) {
	const rank = { err: 0, warn: 1, info: 2 };
	return (Array.isArray(list) ? list : []).map(function(f, i) { return { f: f, i: i }; })
		/* a QUIET finding (#716, CODES.md §0 `quiet`: omcid.persona, omcid.accepted, a harmless omci.other_refused) is never a card:
		   the Services section's answer-rule line and its quiet lines say it (decision Q24: one place) */
		.filter(function(x) { return x.f && !x.f.quiet && x.f.code !== 'fw.push_blocked' && x.f.code !== 'fw.guard_off' && x.f.code !== 'olt.remote_control' &&
			x.f.code !== 'router.advice'; })   /* it lives in "What the router must do" */
		.sort(function(a, b) {
			const ap = applyState(a.f) === 'applied' ? 1 : 0, bp = applyState(b.f) === 'applied' ? 1 : 0;
			if (ap !== bp) return ap - bp;
			const ra = rank[a.f.severity] != null ? rank[a.f.severity] : 1, rb = rank[b.f.severity] != null ? rank[b.f.severity] : 1;
			return (ra - rb) || (a.i - b.i);
		}).map(function(x) { return x.f; });
}

/* can this finding be fixed (or moved from watch mode to real) from the page now? */
function fixable(f) {
	return !!(f && f.fix && f.fix.kind && f.fix.kind !== 'none' && applyState(f) !== 'applied');
}

/* the overall state -> { state, icon, title, text, stage, finding } (finding = the one whose button the hero shows) */
function heroOf(doc, ctx) {
	const d = doc || {};
	const stages = Array.isArray(d.stages) ? d.stages : [];
	const cards = cardFindings(d.findings);
	/* traffic.unknown (no counters) after four green stages is the normal case of a working line, not a problem */
	const bad = stages.filter(function(s) { return s && s.state !== 'ok' && !(s.code === 'traffic.unknown'); });
	/* the worst stage leads (err > warn > wait / unknown), the first of equal ones: a red Services station outranks an amber
	   OMCI one before it */
	const RANK = { err: 3, warn: 2 };
	const first = bad.reduce(function(a, s) { return (!a || (RANK[s.state] || 1) > (RANK[a.state] || 1)) ? s : a; }, null);
	const open = cards.filter(function(f) { return applyState(f) === 'open' && (f.severity === 'err' || f.severity === 'warn'); });
	const pick = function(stageId) {
		const fx = cards.filter(fixable);
		return fx.filter(function(f) { return f.stage === stageId; })[0] || fx.filter(function(f) { return f.severity === 'err'; })[0] || fx[0] || null;
	};
	if (!stages.length)
		return { state: 'unknown', icon: 'question', title: _('The connection could not be checked'), text: _('The assistant returned no result. It runs again in 10 seconds.'), stage: null, finding: null };
	if (!first) {
		if (open.length)
			return { state: 'warn', icon: 'alert', title: _('Fibre link up, with warnings'),
				text: open.length === 1 ? _('One thing below may cause trouble later.') : _('%d things below may cause trouble later.').format(open.length),
				stage: null, finding: pick(null) };
		/* a green Traffic from the port alone also counts this page's own traffic: not proof that the internet works */
		const counted = stages.some(function(s) { return s && s.id === 'traffic' && s.state === 'ok' && !(s.facts && s.facts.source === 'port'); });
		return { state: 'ok', icon: 'check', title: _('Fibre link up'),
			text: counted ? _('All checks from the fibre to the router passed. No action is needed.')
				: _('Everything is set up. If the router is online, nothing needs to be done.'), stage: null, finding: null };
	}
	const w = stageWords(first, ctx);
	const code = String(first.code || '');
	const h = { state: first.state === 'err' ? 'err' : (first.state === 'wait' || first.state === 'unknown') ? 'info' : 'warn',
		icon: STAGE_ICONS[first.id] || 'alert', title: null, text: w.todo || w.text, stage: first.id, finding: pick(first.id) };
	const warn = function(t) { h.title = t; h.state = 'warn'; };
	if (code === 'light.none') h.title = _('No light on the fibre');
	else if (code === 'light.low') h.title = _('The fibre light is too weak');
	else if (code === 'light.high') h.title = _('The fibre light is too strong');
	else if (code === 'reg.o1o2') h.title = _('The operator does not answer');
	else if (code === 'reg.in_progress' || code === 'omci.in_progress' || code === 'reg.lost') { h.title = _('Connecting to the OLT…'); h.state = 'info'; }
	else if (code === 'reg.no_id') h.title = _('The operator does not recognise this module');
	else if (code === 'reg.password') h.title = _('The OLT rejected this module\'s password');
	else if (code === 'reg.loid') h.title = _('The OLT rejected this module\'s LOID');
	else if (code === 'reg.disabled') h.title = _('The OLT disabled this module');
	else if (code === 'reg.ranging') h.title = _('Registration did not finish');
	else if (code === 'reg.flap') h.title = _('The connection keeps dropping');
	else if (code === 'reg.reset_loop') h.title = _('The OLT keeps restarting the set-up');
	else if (code === 'omci.silent' || code === 'omci.stalled' || code === 'svc.none')
		warn(_('Not in service: the OLT has not provisioned internet on this module yet'));
	else if (code === 'omci.errors') warn(_('The module could not answer some OLT requests'));
	else if (code === 'svc.not_delivered') h.title = _('No service reaches the router');
	else if (code === 'svc.partial') warn(_('Some services do not reach the router'));
	else if (code === 'svc.settings') warn(_('One of the module\'s settings needs attention'));
	else if (code === 'svc.unclear') { h.title = _('Service set up — delivery not confirmed yet'); h.state = 'info'; }
	else if (code === 'traffic.none') { h.title = _('Connected — waiting for the router'); h.state = 'info'; }
	else if (code === 'traffic.down_only' || code === 'traffic.up_only') warn(_('Not in service: traffic flows in one direction only'));
	else if (first.state === 'unknown') h.title = _('Some checks could not run');
	else if (first.state === 'wait') h.title = _('Not connected yet');
	else h.title = (first.state === 'err') ? _('%s: not working').format(stageLabel(first.id)) : _('%s: needs attention').format(stageLabel(first.id));
	/* the stage's own finding says it better than "see below" (a fixable one, else any open one of that stage) */
	const own = (h.finding && h.finding.stage === first.id) ? h.finding
		: cards.filter(function(f) { return f.stage === first.id && applyState(f) === 'open' && (f.severity === 'err' || f.severity === 'warn'); })[0];
	if (own && findingWords(own).meaning)
		h.text = findingWords(own).meaning;
	return h;
}

/* the facts a finding's id carries in its suffix (CODES.md §2: `_<vid>`, `_<class>`, `_slot<N>`, `_veip`/`_pptp`), for a
 * fix listed in applied_fixes after its finding is gone */
function factsFromId(code, id) {
	const suf = String(id || '').substr(String(code || '').length);
	let m;
	if ((m = suf.match(/^_slot([0-9]+)$/))) return { slot: +m[1] };
	if ((m = suf.match(/^_(veip|pptp)$/))) return { wants: m[1] };
	if ((m = suf.match(/^_([0-9]+)$/))) return { 'class': +m[1] };
	return {};
}

/* ---- TV (multicast), layer 1 (W1150's tv.json; the user, 2026-11-07): the operator's set-up + the channels the router watches.
 * What the OLT set is shown as the operator set it; rates are the module's measurement and say so */
/* what makes the page redraw: the document without its counters (they move every poll) — rates in coarse steps */
/* the ledger redraws the page only when a row's answer or count moved, not on every poll (its times move on their own) */
function askKey(d) {
	const a = d && d.olt_asked;
	return (a && Array.isArray(a.asked)) ? a.asked.map(function(r) { return [ r['class'], r.action, r.answer, r.result, r.n ]; }) : null;
}
/* the assistant's answer as a redraw key: without its run stamps (rpcd's cached_up and the run's time_s move at every run, every
 * 30 s, changed or not), plus the words of the relative times the page draws against time_s (renderEarlier, renderProtection),
 * so "2 minutes ago" still becomes "3 minutes ago" when it should */
function assistKey(d) {
	if (!d || typeof d !== 'object')
		return d || null;
	const k = {}, now = d.time_s, g = d.guard || {}, words = [];
	for (const n in d)
		if (n !== 'cached_up' && n !== 'time_s')
			k[n] = d[n];
	(Array.isArray(d.applied_fixes) ? d.applied_fixes : []).forEach(function(a) { words.push(whenText(a && a.time_s, now)); });
	(Array.isArray(g.blocked) ? g.blocked : []).forEach(function(b) { words.push(whenText(b && b.time_s, now)); });
	return [ k, words ];
}
function tvKey(tv) {
	if (!tv || typeof tv !== 'object' || !Array.isArray(tv.services))
		return tv || null;
	return [ tv.present, tv.watching, tv.services.map(function(x) {
		const t = (x && x.traffic) || {};
		return [ x && x.service, x && x.profile, x && x.acl_total, x && x.subscriber, Math.round((num(t.rx_kbps) || 0) / 500) ];
	}) ];
}
function tvRate(kbps) {
	const k = num(kbps);
	if (k == null) return null;
	return (k >= 1000) ? _('%.1f Mbit/s').format(k / 1000) : _('%d kbit/s').format(Math.round(k));
}
/* a byte rate the OLT set (ME 309 imputed bandwidth, ME 310 limits: bytes per second, G.988) in Mbit/s */
function tvBytesRate(bps) {
	const b = num(bps);
	return (b == null) ? null : tvRate(b * 8 / 1000);
}
/* how the module hands TV to the router (ME 309's downstream tag control as omcid realises it) */
function tvDownWords(d) {
	d = d || {};
	const a = d.realised || d.action, v = num(d.vid);
	switch (a) {
	case 'as_sent': return _('as the operator sends it');
	case 'strip_tag': return _('without its VLAN tag');
	case 'replace_tag': return (v != null) ? _('on VLAN %d').format(v) : _('with its VLAN tag replaced');
	case 'add_tag': return (v != null) ? _('tagged with VLAN %d').format(v) : _('with a VLAN tag added');
	}
	return _('as the operator set it up');
}

/* TASKS #738 (the user, 2026-11-07: "all these automatic replies we do to OLT requests should be at the very least displayed in
   luci"): the words of omcid's ledger (STATUS_SCHEMA §42) — the request, the answer, its reason */
const ASK_ORDER = { refused: 0, agent: 1, kept: 2, as_oem: 3, carried_out: 4 };
function askAction(a) {
	switch (a) {
	case 'create': return _('Create', 'an OLT request');
	case 'delete': return _('Delete', 'an OLT request');
	case 'set': return _('Set', 'an OLT request');
	case 'get': return _('Read', 'an OLT request');
	case 'get_next': return _('Read a table', 'an OLT request');
	case 'get_current_data': return _('Read counters', 'an OLT request');
	case 'set_table': return _('Set a table', 'an OLT request');
	case 'test': return _('Test', 'an OLT request');
	case 'mib_reset': return _('Reset the MIB', 'an OLT request');
	case 'mib_upload': case 'mib_upload_next': return _('Read the whole MIB', 'an OLT request');
	case 'get_all_alarms': case 'get_all_alarms_next': return _('Read alarms', 'an OLT request');
	case 'start_download': case 'download_section': case 'end_download': return _('Send firmware', 'an OLT request');
	case 'activate_image': case 'commit_image': return _('Switch firmware', 'an OLT request');
	case 'synchronize_time': return _('Set the time', 'an OLT request');
	case 'reboot': return _('Reboot', 'an OLT request');
	}
	return _('Other', 'an OLT request');
}
function askAnswer(r) {
	switch (r.answer) {
	case 'carried_out': return [ 'ok', _('Carried out'), _('The module did it.') ];
	case 'kept': return [ 'info', _('Kept'), _('Answered as done and kept; it has no effect on the traffic.') ];
	case 'as_oem': return [ 'info', _('As the operator\'s device'), _('Answered the way the operator\'s own ONT answers it.') ];
	case 'agent': return [ 'warn', _('By an agent'), _('An agent experiment chose this answer.') ];
	}
	return [ 'err', _('Refused'), askWhy(r) ];
}
function askWhy(r) {
	switch (r.why) {
	case 'driver': return _('the hardware had no room for it');
	case 'memory': return _('the module was short of memory');
	case 'mib_full': return _('the module had no room for another item');
	case 'oem_refuses': return _('the operator\'s device refuses it too');
	case 'own_entity': return _('it concerns the module\'s own identity or firmware');
	case 'oem_lacks_class': return _('the operator\'s device has no such item either');
	case 'processing': return _('a processing error');
	case 'not_supported': return _('not supported');
	case 'parameter': return _('a value it cannot take');
	case 'unknown_class': return _('an item type it does not answer for');
	case 'unknown_instance': return _('an item that does not exist');
	case 'busy': return _('busy at the time');
	case 'exists': return _('it already exists');
	case 'attribute': return _('a setting it cannot take');
	}
	return _('another reason');
}
/* what the OLT did next, after a refusal: only what happened */
function askAfter(a) {
	if (!a)
		return null;
	const p = [];
	if (num(a.retried) > 0) p.push(N_(num(a.retried), 'asked again once', 'asked again %d times').format(num(a.retried)));
	if (num(a.moved_on) > 0) p.push(N_(num(a.moved_on), 'moved on once', 'moved on %d times').format(num(a.moved_on)));
	if (num(a.reset) > 0) p.push(N_(num(a.reset), 'reset the MIB once', 'reset the MIB %d times').format(num(a.reset)));
	return p.length ? _('Then the OLT: %s.').format(p.join(' · ')) : null;
}

/* "28 minutes ago" from an age in seconds (the assistant computes it on the unit's own clock: CODES.md ev.guard_blocked ago_s) */
function agoWords(ago) {
	const a = num(ago);
	if (a == null || a < 0)
		return null;
	if (a < 90) return _('a moment ago');
	if (a < 5400) return _('%d minutes ago').format(Math.round(a / 60));
	if (a < 172800) return _('%d hours ago').format(Math.round(a / 3600));
	return _('%d days ago').format(Math.round(a / 86400));
}

/* TASKS #600: one remote-control attempt in words — what the OLT tried on which ME, how often, when last (ev.remote_control) */
function remoteControlLine(x) {
	const c = num(x && x.class);
	let what;
	switch (c) {
	case 158: what = _('run commands on this module (ONU remote debug)'); break;
	case 245: what = _('reset this module to factory defaults'); break;
	case 65437: what = _('open a command line on this module'); break;
	default: what = (c != null) ? _('reach a remote-control item (ME %d)').format(c) : _('reach a remote-control item');
	}
	const n = num(x && x.count), ago = agoWords(num(x && x.ago_s));
	const tail = (n != null && n > 1) ? (ago ? _('%d times, last %s').format(n, ago) : _('%d times').format(n)) : ago;
	return tail ? _('Tried to %s — %s.').format(what, tail) : _('Tried to %s.').format(what);
}

/* one kind of blocked firmware change in words, with how often and when last (CODES.md §3 ev.guard_blocked: kind, count, ago_s) */
function guardLine(x) {
	let what;
	switch (x && x.kind) {
	case 'image_write': what = _('Writing new firmware to the backup copy'); break;
	case 'image_valid': what = _('Changing whether the backup copy may start'); break;
	case 'image_version': what = _('Recording a new firmware version for the backup copy'); break;
	case 'image_commit': what = _('Making the new firmware the one that starts'); break;
	case 'calibration': what = _('Replacing the module\'s saved optical calibration'); break;
	case 'other': what = _('Another firmware change'); break;
	default: return _('A firmware change was blocked.');
	}
	const n = num(x.count), ago = agoWords(x.ago_s);
	const tail = (n != null && n > 1) ? (ago ? _('%d times, last %s').format(n, ago) : _('%d times').format(n)) : ago;
	return tail ? _('%s — %s').format(what, tail) : what;
}

/* when something happened, in words. t and now in the same clock (seconds): > 1e9 = a date, else seconds since boot */
function whenText(t, now) {
	const v = num(t), n = num(now);
	if (v == null)
		return null;
	if (v > 1e9) {
		const d = new Date(v * 1000);
		return _('on %s').format(d.toLocaleString());
	}
	if (n == null || n < v)
		return null;
	const ago = n - v;
	if (ago < 90) return _('a moment ago');
	if (ago < 5400) return _('%d minutes ago').format(Math.round(ago / 60));
	if (ago < 172800) return _('%d hours ago').format(Math.round(ago / 3600));
	return _('%d days ago').format(Math.round(ago / 86400));
}

/* a size in bytes as MB with one decimal (the provider's firmware: a few MB) */
function sizeText(b) {
	const v = num(b);
	return (v == null) ? '?' : _('%s MB').format((v / 1048576).toFixed(1));
}

/* why omcid kept no copy of the provider's firmware (olt_requests sw_download.capture / capture_reason, STATUS_SCHEMA §25) */
function notKeptWords(sw) {
	const r = String((sw && sw.capture_reason) || '');
	if (r === 'memory_pressure' || sw.capture === 'dropped')
		return _('the module needed the memory back');
	if (r === 'memory_admission' || r === 'memory_unknown')
		return _('the module had too little free memory');
	return _('it could not be stored');
}

/* one placement rule of omcid's compile (TASKS #672, omcid_place.c) -> what it does, in words. R1 (the OLT's own port) and R5 (not
 * built) never make an overlay entry */
function adjWords(rule) {
	switch (rule) {
	case 'R2': return _('The OLT\'s bridge port is moved to the module\'s router side.');
	case 'R3': return _('A bridge port to the router is added: the OLT set up none.');
	case 'R4': return _('The OLT\'s VLAN rules are moved to the module\'s router side.');
	case 'R6': return _('Each VLAN rule is applied on the GEM ports of its own service only.');
	case 'R7': return _('The local VLAN settings are applied.');
	}
	return _('Another adjustment inside the module.');
}

/* CONN-PURE END */

/* where a person finds each value a question of the assistant asks for, and its validator: the module's own (gpon.vKey; the
 * password is typed as text — fixes.uc writes it in the unit's notation). W1345 (design §6.B): the values the OLT reads are NOT
 * asked here — the Connection page carries no second editor of them: the model is named (the picker, `persona`) and a typed
 * value is set on its home, ONU Configuration › What the OLT sees, whose help says where it is found on the operator's ONT */
const ASK_FIELDS = {
	nSerial: { label: _('Serial number'), where: _('On the sticker under the operator\'s ONT, next to "GPON SN" or "SN". It looks like HWTC1234ABCD.'),
		placeholder: 'HWTC1234ABCD', validate: gpon.vKey('gpon.onu.nSerial') },
	ploam_password: { label: _('Registration password'), where: _('The operator supplies it with the contract. It is also called PLOAM password, SLID or registration ID.'),
		validate: gpon.vKey('gpon.onu.ploam_password', function() { return { 'gpon.onu.ploam_password_fmt': 'text' }; }), password: true },
	omci_loid: { label: _('LOID (line ID)'), where: _('Some operators give a LOID and its password with the contract.'), validate: gpon.vKey('gpon.onu.omci_loid') },
	omci_lpwd: { label: _('LOID password'), where: _('Given together with the LOID.'), validate: gpon.vKey('gpon.onu.omci_lpwd'), password: true }
};

/* the options whose home is ONU Configuration › What the OLT sees (W1334 §5.6: the rows `common` stored on the unit — the identity's
 * own table, key_forms' profile tables, gpon.identityRows): the assistant may still ask for one (its fix path is the step-6
 * coder's), the page never draws a field for it */
function identityHomes(persona) {
	const out = {};
	gpon.identityRows(persona).forEach(function(c) {
		const u = (c.common && c.place && c.place.store === 'unit') ? /^gpon\.onu\.([A-Za-z0-9_]+)$/.exec(String(c.place.uci || '')) : null;
		if (u)
			out[u[1]] = true;
	});
	return out;
}

function injectStyle() {
	gpon.injectAssistStyle();
	ppt.css('connection', [
		'.gpc-page { max-width:1100px }',
		/* bootstrap greys every <li> (li { color:var(--text-color-medium) }, 3.95:1): our lists are body text. Inside THIS page's
		   root: a rule made of the theme's own names alone is one footstrap fences and re-hosts (see pp_theme.js adapt()) */
		'#view .gpc-page :is(ul, ol):not(.cbi-tabmenu):not(.cbi-dropdown *):not(.dropdown-menu) > li { color:inherit }',
		'.gpc-sec { margin:0 0 1.8em } .gpc-sec > h3 { margin:0 0 .6em; font-size:1.2em; display:flex; align-items:center; gap:.5em }',
		'.gpc-sec > h3 .gpa-icon { opacity:.75 }',
		'.gpc-count { display:inline-block; align-self:center; font-size:.75em; line-height:1.6; font-weight:600; padding:0 .6em; ' +
			'border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); background:var(--primary-color-high, #1976d2); color:var(--on-primary-color, #fff) }',
		'.gpc-diagram { width:100%; min-height:160px; border-radius:var(--fs-radius-base, 12px); padding:.8em .6em .4em; box-sizing:border-box; ' +
			'border:1px solid var(--border-color-medium, rgba(127,127,127,.35)); background:var(--background-color-high, transparent) }',
		'.gpc-note { margin:.5em 0 0 }',
		'.gpc-wan { display:flex; align-items:center; gap:.55em; margin:.1em 0 .8em; font-size:1.25em; font-weight:600 }',
		'.gpc-wan .gpa-icon { width:1.2em; height:1.2em; flex:none; opacity:.8 } .gpc-wan-none { font-size:1.05em; font-weight:500 }',
		'.gpc-adj { list-style:none; padding:0; margin:.4em 0 } .gpc-adj > li { margin:.3em 0 }',
		'.gpc-adj-raw { margin:.2em 0 .4em 1.2em; padding:0; list-style:disc; font-family:monospace }',
		'.gpc-kv { width:100%; border-collapse:collapse; margin:.3em 0 1em } .gpc-kv td { padding:.3em .6em .3em 0; vertical-align:top; ' +
			'border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) } .gpc-kv td:first-child { width:34%; font-weight:600; opacity:.85 }',
		'.gpc-mono { font-family:monospace; font-size:12px; overflow-wrap:anywhere }',
		'.gpc-live-rate { margin:.3em 0 } .gpc-rates { margin:.2em 0 .5em 1.2em; padding:0 }',
		'.gpc-needs { margin:.1em 0 .6em 1.2em; padding:0 } .gpc-needs li { margin:.15em 0 }',
		'.gpc-pending { font-weight:600 }',
		/* TV (W1150): the state beside its icon in the heading; one row per channel, the icon beside the group */
		/* TASKS #738: what the OLT asked — a filterable table, refusals first; stacked on a phone */
		'.gpc-oa-sum { display:inline-flex; flex-wrap:wrap; gap:.35em; margin-left:.5em; font-weight:normal }',
		'.gpc-oa-n { padding:0 .45em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); font-size:.85em; border:1px solid currentColor; white-space:nowrap }',
		'.gpc-oa-n.ok { color:var(--pp-ok-fg, #2e7d32) } .gpc-oa-n.info { color:var(--pp-info-fg, #1565c0) }',
		'.gpc-oa-n.warn { color:var(--pp-warn-fg, #b26a00) } .gpc-oa-n.err { color:var(--pp-err-fg, #c62828) }',
		'.gpc-oa-f { display:flex; flex-wrap:wrap; gap:.35em; margin:.5em 0 }',
		'.gpc-oa-f button { cursor:pointer; padding:.15em .7em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); border:1px solid var(--border-color-medium, #bbb); background:none; color:inherit }',
		'.gpc-oa-f button[aria-pressed="true"] { border-color:currentColor; font-weight:bold }',
		'.gpc-oa-t { display:grid; grid-template-columns:minmax(9em,1.3fr) minmax(7em,1fr) minmax(10em,2fr) auto auto; gap:0 .9em; align-items:baseline }',
		'.gpc-oa-t > div { padding:.3em 0; border-bottom:1px solid var(--border-color-low, #e5e5e5) }',
		'.gpc-oa-t > .h { font-weight:bold; font-size:.85em; color:var(--pp-muted-fg, #666) }',
		'.gpc-oa-t .num { text-align:right; white-space:nowrap } .gpc-oa-t .cls { color:var(--pp-muted-fg, #666); font-size:.85em }',
		'.gpc-oa-b { display:inline-block; padding:0 .45em; border-radius:calc(var(--fs-radius-base, 12px) * 4 / 12); font-size:.85em; border:1px solid currentColor }',
		'.gpc-oa-b.ok { color:var(--pp-ok-fg, #2e7d32) } .gpc-oa-b.info { color:var(--pp-info-fg, #1565c0) }',
		'.gpc-oa-b.warn { color:var(--pp-warn-fg, #b26a00) } .gpc-oa-b.err { color:var(--pp-err-fg, #c62828) }',
		'.gpc-oa-w { display:block; font-size:.85em; margin-top:.15em }',
		'.gpc-oa-t[data-f="refused"] > [data-a]:not([data-a="refused"]), .gpc-oa-t[data-f="kept"] > [data-a]:not([data-a="kept"]),',
		'.gpc-oa-t[data-f="as_oem"] > [data-a]:not([data-a="as_oem"]), .gpc-oa-t[data-f="carried_out"] > [data-a]:not([data-a="carried_out"]),',
		'.gpc-oa-t[data-f="agent"] > [data-a]:not([data-a="agent"]) { display:none }',
		'.gpc-oa-x { display:grid; grid-template-columns:minmax(9em,1.3fr) 1fr 1fr 1fr; gap:0 .9em; margin-top:.4em }',
		'.gpc-oa-x > div { padding:.25em 0; border-bottom:1px solid var(--border-color-low, #e5e5e5) } .gpc-oa-x > .h { font-weight:bold; font-size:.85em; color:var(--pp-muted-fg, #666) }',
		'@media (max-width: 640px) { .gpc-oa-t, .gpc-oa-x { grid-template-columns:1fr 1fr } .gpc-oa-t > .h, .gpc-oa-x > .h { display:none }',
		'  .gpc-oa-t > div, .gpc-oa-x > div { border-bottom:none; padding:.1em 0 } .gpc-oa-t > .ent, .gpc-oa-x > .ent { grid-column:1 / -1; padding-top:.5em; border-top:1px solid var(--border-color-low, #e5e5e5) }',
		'  .gpc-oa-t .num { text-align:left } .gpc-oa-t > [data-l]::before, .gpc-oa-x > [data-l]::before { content:attr(data-l) ": "; color:var(--pp-muted-fg, #666); font-size:.85em } }',
		'.gpc-tv-st { display:inline-flex; align-items:center; gap:.3em; margin-left:.4em; font-weight:normal }',
		'.gpc-tv-ch { list-style:none; margin:.4em 0 .6em; padding:0 } .gpc-tv-ch > li { display:flex; flex-wrap:wrap; align-items:center; gap:.35em; margin:.25em 0 }',
		'.gpc-tv-ch .gpa-icon { flex:0 0 auto; opacity:.8 }',
		'.gpc-tv-set { width:auto; margin:.2em 0 .6em } .gpc-tv-set .td { padding:.25em 1.2em .25em 0 }',
		'.gpc-choice { margin:0 0 .7em } .gpc-choice label { display:inline; font-weight:600 } .gpc-choice-note { margin:.1em 0 0 1.6em }',
		'.gpc-choice .gpc-vid { width:7em; margin:.3em 0 0 1.6em; display:block }',
		/* the delivery choices' frames: one column at the rows' end (router frame · ⇄ · operator frame), under its two heads; on a
		   narrow dialog the column goes under its row, still at the end */
		'.gpc-chline { display:flex; flex-wrap:wrap; align-items:center; column-gap:.4em; row-gap:.2em }',
		/* (a flex item: the form's own `label { display:block }` no longer puts the label under its radio) */
		'.gpc-form .gpc-chline > label { flex:0 1 auto; min-width:0; margin:0 }',
		'.gpc-frp { flex:0 1 auto; width:328px; max-width:100%; margin-inline-start:auto; display:grid; ' +
			'grid-template-columns:minmax(0, 150px) 28px minmax(0, 150px); align-items:center }',
		'.gpc-frp-o { justify-self:end; min-width:0 } .gpc-frp-r { justify-self:start; min-width:0 }',
		'.gpc-frp-x { text-align:center; color:var(--pp-muted-fg, #666) }',
		'.gpc-frh > .gpc-frp { font-size:85%; color:var(--pp-muted-fg, #666) } .gpc-frh > p { flex:0 1 auto; margin:0 0 .4em }',
		'.gpc-form .gpc-field { margin:0 0 1em } .gpc-form label { display:block; font-weight:600; margin-bottom:.2em }',
		'.gpc-form input[type=text], .gpc-form input[type=password], .gpc-form select { width:100%; max-width:26em; box-sizing:border-box }',
		'.gpc-form .gpc-where { font-size:90%; color:var(--pp-muted-fg, #666); margin:.25em 0 0; display:flex; gap:.35em; align-items:flex-start }',
		'.gpc-form .gpc-opt { font-weight:400; color:var(--pp-muted-fg, #666) }',
		'.gpc-blocked { margin:.3em 0 .2em 1.2em; padding:0 } .gpc-blocked li { margin:.15em 0 }',
		'.gpc-form .gpc-where .gpa-icon { width:1.05em; height:1.05em; margin-top:.15em; flex:none }',
		'.gpc-form .gpc-err { color:var(--pp-err-fg, #c62828); font-size:90%; margin:.25em 0 0 }',
		'.gpc-updated { font-size:85%; color:var(--pp-muted-fg, #666); margin:-.8em 0 1.2em; display:flex; align-items:center; gap:.4em; flex-wrap:wrap }',
		'.gpc-guard { margin:.6em 0 } .gpc-guard p { margin:.3em 0 }',
		'.gpc-fwbtns { margin:.6em 0 .3em; display:flex; flex-wrap:wrap; gap:.4em; align-items:center }',
		'.gpc-earlier { list-style:none; padding:0; margin:.3em 0 } .gpc-earlier li { display:flex; flex-wrap:wrap; align-items:center; gap:.5em; ' +
			'padding:.35em 0; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		/* W1461 LR2: the last-resort settings — the section folds to its title and lead (its own summary), a group per ladder step,
		   a row per setting (title, state chip, the sentence of when it helps; opened: what it changes, its control, Try / Undo) */
		'.gpc-lr > summary { list-style:none; cursor:pointer; border-radius:calc(var(--fs-radius-base, 12px) * 4 / 12) }',
		'.gpc-lr > summary::-webkit-details-marker { display:none }',
		'.gpc-lr > summary:focus-visible { outline:2px solid var(--primary-color-high, #1976d2); outline-offset:2px }',
		'.gpc-lr > summary > h3 { margin:0 0 .3em; font-size:1.2em; display:flex; align-items:center; gap:.5em }',
		'.gpc-lr > summary > h3 .gpa-icon { opacity:.75 }',
		'.gpc-lr > summary > h3::after { content:""; flex:none; width:.45em; height:.45em; border-right:2px solid currentColor; ' +
			'border-bottom:2px solid currentColor; transform:rotate(-45deg); transition:transform .15s; margin-left:.15em }',
		'.gpc-lr[open] > summary > h3::after { transform:rotate(45deg) }',
		'.gpc-lr > summary > p { margin:0 0 .7em; max-width:52em }',
		'.gpc-lr-h { margin:.6em 0 .5em; font-size:1.05em }',
		'.gpc-lr-chips { display:inline-flex; flex-wrap:wrap; gap:.35em }',
		'.gpc-lr-steps { margin:.9em 0 0 }',
		'details.gpc-lr-step { margin:.15em 0 } details.gpc-lr-step > summary .gpa-icon { opacity:.75 }',
		'details.gpc-lr-step > .gpa-details-body { padding-top:0 }',
		'details.gpc-lr-row { margin:0; padding:.45em 0; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)) }',
		'details.gpc-lr-row > summary { display:flex; flex-wrap:wrap; align-items:center; gap:.3em .6em }',
		'.gpc-lr-helps { flex-basis:100%; font-weight:normal; padding-left:1.15em; line-height:1.45 }',
		'details.gpc-lr-row > .gpa-details-body > p { margin:.2em 0 .4em; max-width:52em }',
		'.gpc-lr-ctl { display:flex; flex-wrap:wrap; align-items:center; gap:.5em; margin:.4em 0 .2em }',
		'.gpc-lr-ctl select, .gpc-lr-ctl input[type=text], .gpc-lr-ctl input[type=number] { width:auto; max-width:22em; min-width:8em }',
		'.gpc-lr-end { margin:1em 0 0 }'
	]);
}

/* W1461 LR2 — THE LAST-RESORT SETTINGS (the coordinator's design LR §6): the ladder's steps the list groups by (the registry's `stage`
 * words, CODES.md §8) -> the Connection ladder's station (null: the link to the router, no station of the ladder) */
const LR_STEPS = [ 'light', 'registered', 'olt', 'service', 'traffic', 'router' ];
const LR_STATION = { light: 'light', registered: 'registered', olt: 'omci', service: 'service', traffic: 'traffic', router: null };

function lrStepLabel(st) {
	return (st === 'router') ? _('The link to the router') : stageLabel(LR_STATION[st] || st);
}

/* a value of a setting in the page's words: a switch on / off, a choice's label, else the value itself; nothing stored = off */
function lrValueText(r, v) {
	const c = (r && r.control) || {};
	if (c.type === 'flag')
		return (v === true || v === 1 || v === '1') ? _('on') : _('off');
	if (v == null || v === '')
		return _('off');
	const ch = (Array.isArray(c.choices) ? c.choices : []).filter(function(x) { return x && String(x.value) === String(v); })[0];
	return ch ? String(ch.label) : String(v);
}

/* who set a value that is not the default: the owner (on this module — by hand, or by a Try / a fix here) or the module (the model in
 * force; W1462 AO: or its own repair — state.by `auto`, the ONE setting the module changes by itself); null = the default */
function lrWho(r) {
	const st = (r && r.state) || {};
	if (st.by === 'you' || (st.by === 'module' && st.set))
		return 'you';
	return (st.by === 'model' || st.by === 'module' || st.by === 'auto') ? 'module' : null;
}

/* Undo where it was set HERE: an assistant's record or an open trial of this list (state.by `module` with a stored value), or the
 * module's own repair (`auto`: its Undo also makes the module forget it for this line) */
function lrUndoable(r) {
	const st = (r && r.state) || {};
	return (st.by === 'module' && !!st.set) || st.by === 'auto';
}

/* W1462 AO: the module's own choice in words — "OMCC version 128 — chosen by the module: the OLT kept switching the module off at
 * version 160." (the list's row state.chosen, the assistant's applied_fixes entry of mode `auto`) */
function autoText(to, was) {
	return (num(was) != null) ? _('OMCC version %s — chosen by the module: the OLT kept switching the module off at version %d.').format(String(to), num(was))
		: _('OMCC version %s — chosen by the module: the OLT kept switching the module off.').format(String(to));
}

/* a last-resort row's element id (the upload-limit block's link points at the IOP 0x10 row) */
function lrRowId(key) {
	return 'gpc-lr-row-' + String(key).replace(/[^A-Za-z0-9_-]/g, '_');
}

/* W1462 AO (part B): the line keeps being switched off — the registered stage keeps dropping (reg.flap) or a deactivation loop is
 * named (reg.deact_omcc / reg.deact_loop) — so what the OLT sets up lasts seconds at a time */
function lineFlaps(doc) {
	const d = doc || {};
	const reg = (Array.isArray(d.stages) ? d.stages : []).filter(function(s) { return s && s.id === 'registered'; })[0];
	if (reg && reg.code === 'reg.flap')
		return true;
	return (Array.isArray(d.findings) ? d.findings : []).some(function(f) {
		return f && (f.code === 'reg.deact_loop' || (f.code === 'reg.deact_omcc' && !f.applied)); });
}

/* the list's document, for the redraw key: the settings' keys, values, who, suggestions — not their texts */
function rescueKey(d) {
	if (!d || typeof d !== 'object' || !Array.isArray(d.settings))
		return d ? (d.error || 'other') : null;
	return [ d.stuck ].concat(d.settings.map(function(r) {
		return [ r.key, r.state || null, r.suggested || null ];
	}));
}

function P(t, cls) { return E('p', cls ? { 'class': cls } : {}, [ t ]); }

function btn(cls, iconName, label, fn) {
	return E('button', { 'class': 'btn gpa-btn ' + cls, 'click': fn }, [ iconName ? gpon.icon(iconName, 18) : '', label ]);
}

/* TASKS #717 — the owner's delivery choice per service. omcid keys it on services[].delivery.olt_vid (W1123) and reads it from the
 * settings that already exist, so there is one way: untagged = gpon.onu.uvlan V · tagged as the operator sends it = tvlan "V:V" ·
 * another VLAN R = tvlan "R:V"; double-tagged = tvlan "S.V:V" (outer VLAN S over the operator's V kept inside, TASKS #822); the router's
 * own VLAN R carried inside V = tvlan "R:V.R" (the module adds V around R); automatic = neither names V. A choice is staged in LuCI's
 * changes and used on Save & Apply (D39) */
function tvItems(tv) {
	return String(tv == null ? '' : tv).split(',').map(function(x) { return x.trim(); }).filter(function(x) { return x !== ''; });
}
/* one side of a tvlan pair ("41", "u", "x", "44@5", " 2 ") -> '41' | 'u' | 'x' | null */
function tvSide(t) {
	const m = /^\s*([0-9]+|u|x)\s*(?:@\s*[0-9]+\s*)?$/.exec(t == null ? '' : String(t));
	return m ? String((m[1] === 'u' || m[1] === 'x') ? m[1] : +m[1]) : null;
}
function tvPair(item) {
	const p = String(item).split(':');
	if (p.length !== 2)
		return { r: null, o: null, outer: null, nest: false };
	/* TASKS #822: a router side "S.V" = the owner's outer VLAN S over the operator's VLAN V, kept inside */
	const st = /^\s*([0-9]+)\s*\.\s*([0-9]+)\s*$/.exec(p[0]);
	if (st)
		return { r: String(+st[2]), o: tvSide(p[1]), outer: +st[1], nest: false };
	/* an operator side "S.R" = the router's own VLAN R carried inside the operator's VLAN S ("R:S.R": the module adds S) */
	const ns = /^\s*([0-9]+)\s*\.\s*([0-9]+)\s*$/.exec(p[1]);
	if (ns)
		return { r: tvSide(p[0]), o: String(+ns[1]), outer: null, nest: true };
	return { r: tvSide(p[0]), o: tvSide(p[1]), outer: null, nest: false };
}
/* the owner's choice for operator VLAN v in the (staged) settings: null = automatic */
/* W1147: why a local VLAN setting is not in force — omcid's reason CODE (service_map local.*.reason), in the page's language;
 * omcid's English why only for a code this page does not know yet */
function notInForceWhy(rec) {
	switch (rec && rec.reason) {
	case 'olt_me78': return _('The OLT sets the VLAN handling of the router\'s port with its own older rule, and the module keeps it.');
	case 'lan_slot_held': return _('The VLAN handling of the router\'s port is already taken by a rule of the OLT\'s.');
	case 'no_local_id': return _('The module has no room left for another VLAN rule.');
	case 'no_bridge': return _('The OLT has not connected the router\'s port to any service yet.');
	case 'no_router_point': return _('The MIB file in use has no port for the router.');
	case 'write_failed': return _('The module could not write its VLAN rule.');
	case 'pair_replaced': return _('A later translation with the same router VLAN is the one in use.');
	/* TASKS #740 (W1160): why the owner's TV choice cannot be in force (tv.json choosable / choice reason) */
	case 'no_tv': return _('The OLT has set up no TV for the router\'s port.');
	/* TASKS #841: the choice on a line with no TV settings of the OLT's (the LAN port's own TV tag rule) */
	case 'profile_no_subscriber': return _('The OLT\'s TV settings are not attached to the router\'s port.');
	case 'no_port_vlan_set': return _('The router\'s port has no VLAN handling of its own on this line, so the module cannot change the TV\'s tag alone.');
	case 'joins_dropped': return _('On this line the router\'s channel requests would not reach the OLT on that VLAN.');
	case 'zte_tags': return _('The OLT sets the TV VLANs with its maker\'s own rule, and the module keeps it.');
	case 'join_vlan_unknown': return _('The module cannot tell on which VLAN the OLT expects the channel requests.');
	case 'two_tags': return _('The OLT expects the channel requests with two VLAN tags, and the module cannot add both.');
	case 'olt_control': return _('The OLT\'s TV settings use a VLAN rule the module does not support.');
	/* TASKS #757 (W1187): held, but the router would not receive the VLAN in the chosen form (omcid's walk of the rules) */
	case 'not_received': return _('With the VLAN rules now in place, the router would not receive this service in the chosen way.');
	/* r684 (part V1): the router's own port cannot admit the VLAN the entry names */
	case 'filter_refuses': return _('The VLAN filter of the router\'s port cannot take this VLAN.');
	case 'per_gem_rule': return _('On this line the operator changes this VLAN for each channel before it reaches the router\'s port, so the module cannot turn the service off there.');
	}
	return (rec && rec.why) || '';
}

/* the owner's TV choice from gpon.onu.mc_vlan (TASKS #740): null = automatic · 'x' = not delivered · 'u' = untagged · N = VLAN N */
function tvChoiceOf(v) {
	const t = (v == null) ? '' : String(v).trim();
	return (t === '') ? null : (t === 'x') ? { choice: 'none' } : (t === 'u') ? { choice: 'untagged' } : /^[0-9]+$/.test(t) ? { choice: 'vlan', vid: +t } : null;
}

function ownerDelivery(uv, tv, v) {
	const V = String(v);
	const hit = tvItems(tv).map(tvPair).filter(function(x) { return x.o === V && x.r != null; })[0];
	if (hit && hit.r === 'x')
		return { choice: 'none' };   /* (one meaning per VLAN: the module refuses an x:V beside a delivery of V) */
	if (uv != null && String(uv).trim() === V)
		return { choice: 'untagged' };
	return !hit ? null : (hit.outer != null) ? { choice: 'stacked', outer: hit.outer } : hit.nest ? { choice: 'nested', vid: +hit.r }
		: (hit.r === V) ? { choice: 'tagged' } : (hit.r === 'u') ? { choice: 'untagged' } : { choice: 'vlan', vid: +hit.r };
}
/* the uvlan / tvlan that give operator VLAN v the choice c ('auto' | 'none' | 'untagged' | 'tagged' | 'vlan' / 'nested' with c.vid |
 * 'stacked' with c.outer); every other setting kept as written, one form per VLAN. -> { uvlan, tvlan } (null = the option removed) */
function deliveryEdit(uv, tv, v, c) {
	const V = String(v), u0 = (uv == null) ? '' : String(uv).trim();
	let u = (u0 === '' || u0 === V) ? null : u0;
	const keep = tvItems(tv).filter(function(x) { return tvPair(x).o !== V; });
	if (c.choice === 'none')
		keep.push('x:' + V);
	else if (c.choice === 'untagged')
		u = V;
	else if (c.choice === 'tagged')
		keep.push(V + ':' + V);
	else if (c.choice === 'vlan')
		keep.push(String(c.vid) + ':' + V);
	else if (c.choice === 'stacked')
		keep.push(String(c.outer) + '.' + V + ':' + V);
	else if (c.choice === 'nested')
		keep.push(String(c.vid) + ':' + V + '.' + c.vid);
	return { uvlan: u, tvlan: keep.length ? keep.join(',') : null };
}
/* the owner's two double-tag forms in words — the one home of every line of this page that names them:
 *   form 'nested'  the router's VLAN <inner> carried inside the operator's VLAN <outer> (the module adds <outer>)
 *   form 'stacked' the router's outer VLAN <outer> around the operator's VLAN <inner> (the module removes <outer>)
 *   use 'wan'   what the router's WAN sends, an item of "Router WAN: VLANs …": "100" · "200 around 41"
 *       'got'   what the router gets (the legend line, a staged choice): "VLAN 100, inside the operator's VLAN 1001" · "VLAN 41 inside outer VLAN 200"
 *       'local' the setting itself (the local VLAN settings line): "VLAN 100 inside VLAN 1001 (the module adds it)" ·
 *               "outer VLAN 200 around VLAN 41 (the module removes it)" */
function qinqWords(form, inner, outer, use) {
	if (form === 'nested')
		return (use === 'wan') ? String(inner) : (use === 'local') ? _('VLAN %d inside VLAN %d (the module adds it)').format(inner, outer)
			: _('VLAN %d, inside the operator\'s VLAN %d').format(inner, outer);
	return (use === 'wan') ? _('%d around %d').format(outer, inner) : (use === 'local') ? _('outer VLAN %d around VLAN %d (the module removes it)').format(outer, inner)
		: _('VLAN %d inside outer VLAN %d').format(inner, outer);
}
/* a choice in words (what the router gets) */
function deliveryWords(c, v) {
	return !c ? _('automatic') : (c.choice === 'none') ? _('not delivered') : (c.choice === 'untagged') ? _('untagged (no VLAN)')
		: (c.choice === 'tagged') ? _('VLAN %d').format(v)
		: (c.choice === 'stacked') ? qinqWords('stacked', v, c.outer, 'got')
		: (c.choice === 'nested') ? qinqWords('nested', c.vid, v, 'got') : _('VLAN %d').format(c.vid);
}

return view.extend({
	load: function() {
		/* the "What the OLT asked" ledger (the largest document of the poll) is drawn in Expert mode only: asked for there only */
		const mode = gpon.loadMode();
		return Promise.all([ L.resolveDefault(callAssist(false), { error: 'failed' }), L.resolveDefault(gpon.callServices(), { error: 'failed' }),
			mode, L.resolveDefault(callOltReq(), null), gpon.loadKeyForms(), gpon.profileGet(null),
			L.resolveDefault(uci.load('gpon').then(function() { return true; }), false), L.resolveDefault(callTv(), null),
			mode.then(function(expert) { return (expert === true) ? L.resolveDefault(gpon.callOltAsked(), null) : null; }),
			L.resolveDefault(callRescue(false), null) ]);
	},

	/* ---------------------------------------------------------------- state */
	ok: function() { return this.doc && !this.doc.error && Array.isArray(this.doc.stages); },

	ctx: function() {
		const d = this.doc || {};
		/* the services' names: gpon_svg's laneBrief (one reduction of the lanes, shared with ONU Configuration's route strip) */
		const services = (this.map && !this.map.error && Array.isArray(this.map.services)) ? gsvg.laneBrief(this.map).text : null;
		return { olt: oltName(d.olt), services: services, as: gpon.personaShort(this.persona) };
	},

	stages: function() {
		if (this.ok()) {
			const byId = {};
			this.doc.stages.forEach(function(s) { if (s && s.id) byId[s.id] = s; });
			/* traffic.unknown = nothing publishes GEM counters yet (IMPL_P3_ASSIST §9): information, not a failure — blue, "not counted" */
			return STAGE_IDS.map(function(id) {
				const s = byId[id] || { id: id, state: 'unknown' };
				return (s.code === 'traffic.unknown') ? Object.assign({}, s, { state: 'info' }) : s;
			});
		}
		/* no assistant: Light and Registered from the basic status (luci.gpon status, included by assist_get) */
		const b = (this.doc && this.doc.basic) || {};
		const rx = dbmOf(b.rx_power);
		const light = (b.signal === 'false') ? { id: 'light', state: 'err', code: 'light.none' }
			: (b.signal === 'true') ? { id: 'light', state: (rx != null && rx < -27) ? 'warn' : 'ok', code: (rx != null && rx < -27) ? 'light.low' : null,
				facts: { rx_dbm: rx } }
			: { id: 'light', state: 'unknown' };
		const ps = num(b.ploam_state);
		const reg = (ps === 5) ? { id: 'registered', state: 'ok' }
			: (ps === 6 || ps === 7) ? { id: 'registered', state: 'err', text: gpon.ponState(ps) }
			: (ps != null && ps >= 1) ? { id: 'registered', state: 'warn', code: (ps <= 2) ? 'reg.o1o2' : null, text: gpon.ponState(ps) }
			: { id: 'registered', state: 'unknown' };
		return [ light, reg ].concat(STAGE_IDS.slice(2).map(function(id) { return { id: id, state: 'unknown', text: _('This check needs the connection assistant.') }; }));
	},

	/* ---------------------------------------------------------------- hero */
	renderHero: function() {
		if (!this.ok()) {
			const ni = this.doc && this.doc.error === 'not_installed';
			return gpon.hero({ state: 'info', icon: 'info',
				title: ni ? _('The connection assistant is not installed') : _('The connection assistant did not answer'),
				text: ni ? _('This firmware lacks it, so only the first checks are shown below.') : _('It runs again in 10 seconds. The first checks are shown below.') });
		}
		const h = heroOf(this.doc, this.ctx());
		const acts = [];
		if (h.finding) {
			acts.push(this.fixButton(h.finding, 'cbi-button-action important'));
			acts.push(btn('cbi-button-neutral', null, _('Details'), L.bind(this.showCard, this, h.finding.id)));
		}
		return gpon.hero({ state: h.state, icon: h.icon, title: h.title, text: h.text, actions: acts });
	},

	/* the button of a finding's fix: what it does, a person icon when it asks for values */
	fixButton: function(f, cls) {
		return btn(cls, f.fix.kind === 'ask' ? 'person' : 'wrench', findingWords(f).action, ui.createHandlerFn(this, 'applyFinding', f));
	},

	/* the ONU-ID the provider assigned (the assistant's registration stage facts), for the QoS panel: a chip-only T-CONT with
	   Alloc-ID = ONU-ID is the OMCI channel's default one, not a difference (#531) */
	onuId: function() {
		const st = (this.doc && Array.isArray(this.doc.stages)) ? this.doc.stages : [];
		for (let i = 0; i < st.length; i++) {
			const v = st[i] && st[i].facts ? st[i].facts.onu_id : null;
			if (typeof v === 'number' && v >= 0 && v < 255)
				return v;
		}
		return null;
	},

	/* "Details" / "Show what we found": the card answers visibly even when it is already on screen (#531) */
	showCard: function(id) {
		gpon.revealCard(document.getElementById('gpa-f-' + String(id).replace(/[^A-Za-z0-9_-]/g, '_')));
	},

	/* ---------------------------------------------------------------- journey */
	renderJourney: function() {
		const ctx = this.ctx(), self = this;
		const stages = this.stages();
		const firstBad = stages.filter(function(s) { return s.state !== 'ok'; })[0];
		const sel = this.sel || (firstBad ? firstBad.id : 'traffic');
		const stations = stages.map(function(s) {
			return {
				id: s.id, label: stageLabel(s.id), state: s.state || 'unknown', icon: STAGE_ICONS[s.id], caption: stageCaption(s, ctx),
				panel: function() { return self.stationPanel(s, ctx); }
			};
		});
		const st = gpon.stepper(stations, { selected: sel, label: _('Connection, step by step'),
			onSelect: function(id) { self.sel = id; } });
		return st.node;
	},

	stationPanel: function(s, ctx) {
		const w = stageWords(s, ctx);
		const kids = [ E('h4', {}, [ gpon.icon(STAGE_ICONS[s.id], 20), stageLabel(s.id) + ' — ' + gpon.stateWord(s.state || 'unknown') ]) ];
		if (w.text) kids.push(P(w.text));
		/* the hero already says what to do for the station it is about. W1462 AO (the coordinator's review): a finding of this station
		 * that explains it (open, a problem) says its own sentence here instead of the generic "what to do" — which stays for a
		 * state no finding explains */
		const hh = this.ok() ? heroOf(this.doc, ctx) : {};
		const fs = cardFindings(this.doc && this.doc.findings).filter(function(f) { return f.stage === s.id; });
		const own = fs.filter(function(f) { return applyState(f) === 'open' && (f.severity === 'err' || f.severity === 'warn'); })[0] || null;
		if (own)
			kids.push(E('p', {}, [ E('strong', {}, [ _('What we found:') ]), ' ', findingWords(own).title || '' ]));
		else if (w.todo && !(s.id === hh.stage && hh.text === w.todo)) kids.push(E('p', {}, [ E('strong', {}, [ _('What to do:') ]), ' ', w.todo ]));
		if (s.id === 'traffic')
			kids.push.apply(kids, this.trafficRows(s));
		/* #545: the reading on the ITU window, with the levels this unit and your router act on */
		if (s.id === 'light')
			kids.push(gpon.lightBar({ dbm: s.code === 'light.none' ? null : (s.facts || {}).rx_dbm }));
		if (fs.length) {
			const f = own || fs[0];
			kids.push(E('div', { 'class': 'gpa-card-actions' }, [
				fixable(f) ? this.fixButton(f, 'cbi-button-action') : '',
				btn('cbi-button-neutral', null, _('Show what we found'), L.bind(this.showCard, this, f.id))
			]));
		}
		return kids;
	},

	/* ---------------------------------------------------------------- the live traffic (TASKS #503) */
	trafficStage: function() {
		return this.ok() ? (this.doc.stages.filter(function(s) { return s && s.id === 'traffic'; })[0] || null) : null;
	},

	/* the Traffic panel's rates: "Right now" (live, updated in place by liveUpdate) and, when the assistant followed the
	 * services, one row per service (the lane's name from the picture) */
	trafficRows: function(s) {
		const f = s.facts || {}, rows = [];
		if (f.source !== 'service' && f.source !== 'port' && f.reason !== 'not-watched' && f.reason !== 'few-samples')
			return rows;
		rows.push(E('p', { 'class': 'gpc-live-rate' }, [ E('strong', {}, [ _('Right now:') ]), ' ',
			E('span', { 'data-gpc-rate': 'total' }, [ ratePair(f.down_kbps, f.up_kbps) || '—' ]),
			(f.source === 'port') ? E('span', { 'class': 'gpa-small gpa-muted' }, [ ' ', _('(the port to the router, this page included)') ]) : '' ]));
		if (f.source === 'service' && Array.isArray(f.services) && f.services.length) {
			/* every service by the name the Services lanes give it (the Service Map's ids) */
			const titles = (this.map && !this.map.error) ? gsvg.serviceLanes(this.map).titles : {};
			rows.push(E('ul', { 'class': 'gpc-rates' }, f.services.map(function(r) {
				return E('li', {}, [ E('span', {}, [ (titles[r.id] || String(r.id)) + ': ' ]),
					E('span', { 'data-gpc-rate': String(r.id) }, [ (r.down_kbps == null && r.up_kbps == null) ? _('not counted') : ratePair(r.down_kbps, r.up_kbps) ]) ]);
			})));
		}
		return rows;
	},

	/* subscribe the page to the live ids the traffic stage needs (again when that set changes); { every: 3000 } keeps the
	 * sampler's 1 s tier running (its heartbeat lapses after 10 s) at one live_get per 3 s */
	liveSubscribe: function() {
		const ids = liveIds((this.trafficStage() || {}).facts);
		const key = ids.join(',');
		if (key === this.liveKey)
			return;
		if (this.liveOff)
			this.liveOff();
		this.liveKey = key;
		this.liveOff = this.P.subscribe(ids, L.bind(function(P, ev) {
			if (ev && ev.type === 'data')
				this.liveUpdate(true);
		}, this), { every: 3000 });
	},

	/* the station's subtitle and the panel's rates from the newest live sample; ask the assistant again once when it said
	 * "not watched yet" and ~9 s of live samples have arrived since */
	liveUpdate: function(fresh) {
		const P = this.P, st = this.trafficStage();
		if (!P || !this.root)
			return;
		const lat = function(id) { const x = P.latest(id); return (x && x.tier === 'fast') ? x.v : null; };
		const r = liveRates(st && st.facts, lat);
		const now = ratePair(r.down, r.up);
		const i = STAGE_IDS.indexOf('traffic');
		const btn = this.root.querySelectorAll('.gpa-st')[i];
		const cap = btn ? btn.querySelector('.gpa-st-cap') : null;
		const waiting = st && st.code === 'traffic.unknown' && st.facts && (st.facts.reason === 'not-watched' || st.facts.reason === 'few-samples');
		/* the live rate replaces the subtitle where it agrees with the verdict: moving traffic, or the assistant still waiting
		 * for samples — never under "none yet" (a verdict up to 30 s old) or a stage that cannot count */
		if (cap && now != null && st && (st.state === 'ok' || st.state === 'warn' || waiting))
			cap.textContent = now;
		const tot = this.root.querySelector('[data-gpc-rate="total"]');
		if (tot && now != null)
			tot.textContent = now;
		Object.keys(r.per).forEach(L.bind(function(id) {
			const e = this.root.querySelector('[data-gpc-rate="' + String(id).replace(/["\\]/g, '') + '"]');
			const t = ratePair(r.per[id].down, r.per[id].up);
			if (e && t)
				e.textContent = t;
		}, this));
		/* TASKS #700: the same rates run the dots along each lane of the Services diagram and fill its router-side caption */
		gsvg.laneFlow(this.root, r.per, ratePair);
		if (fresh && now != null && waiting && !this.liveKicked) {
			this.liveTicks = (this.liveTicks || 0) + 1;
			if (this.liveTicks >= 3) {
				this.liveKicked = true;
				this.refresh(true);
			}
		}
	},

	/* ---------------------------------------------------------------- your connection */
	/* ---------------------------------------------------------------- SERVICES (TASKS #672): omcid's Service Map — what the OLT set
	 * up, the VLAN the router uses for each service, what the module does in between, and what it adjusts inside itself */
	renderServices: function() {
		const m = this.map, self = this;
		const sec = E('div', { 'class': 'gpc-sec' }, [ E('h3', {}, [ gpon.icon('globe', 22), _('Services', 'operator services') ]) ]);
		/* decision Q24 (TASKS #700): ONE neutral line saying how the module answers the OLT (omcid.json persona via profile_get) —
		 * first, so it shows also before the OLT has set up any service, where it matters most */
		const pa = this.persona;
		if (pa && typeof pa === 'object') {
			const pmk = (pa.family && pa.family.maker) || null;
			const who = (pa.name && (pa.label || pa.oem)) ?_('The module answers the OLT as %s does.').format(String(pa.label || pa.oem))
				: pmk ? _('The module answers the OLT as an ONT made by %s does: everything the OLT asks for is assumed present unless that maker\'s ONTs lack it.').format(String(pmk))
				: _('The module answers the OLT as the operator\'s own device would: everything the OLT asks for is assumed present.');
			/* W1153: the owner's choice (gpon.onu.persona) is said as such, and a device that is not the identity's is flagged */
			const pb = pa.base || {};     /* W1189: persona version 2 — who chose the base, and whether the identity names it */
			const own = (pb.by === 'owner') ? ' ' + _('Chosen on the ONU Configuration page.') +
				((pb.identity_match === false) ? ' ' + _('It is not the device of the module\'s Vendor ID and Equipment ID: the OLT may refuse the module.') : '') : '';
			sec.appendChild(P(who + own, 'gpa-muted gpa-small gpc-note'));
		}
		/* not_available: omcid has compiled no Service Map yet — no OLT has provisioned anything (the empty map's sentence below) */
		if (!m || (m.error && m.error !== 'not_available')) {
			sec.appendChild(P(!m ? _('Reading the services…') : _('The services could not be read.'), 'gpa-muted'));
			return this.quietLines(sec);
		}
		const svcs = (!m.error && Array.isArray(m.services)) ? m.services : [];
		if (!svcs.length) {
			sec.appendChild(P(_('The OLT has not set up a service yet.'), 'gpa-muted'));
			return this.quietLines(sec);
		}
		/* THE ACTION: the router-side VLAN of every unicast service the module delivers */
		const wan = [], outer = [];
		svcs.forEach(function(sv) {
			if (!sv || sv.mc || sv.role === 'multicast' || sv.role === 'broadcast' || sv.delivered !== 'yes')
				return;
			/* the owner's outer VLAN S around the operator's V (delivery.choice stacked): the router sends "S around V", not V */
			const so = (sv.delivery && sv.delivery.choice === 'stacked') ? num(sv.delivery.outer) : null, sv0 = num(sv.delivery && sv.delivery.olt_vid);
			if (so != null && sv0 != null) {
				if (!outer.some(function(o) { return o[0] === so && o[1] === sv0; }))
					outer.push([ so, sv0 ]);
				return;
			}
			(Array.isArray(sv.us) ? sv.us : []).forEach(function(r) {
				const k = gsvg.vidKey(r ? r.router_vid : null);
				if (k != null && wan.indexOf(k) < 0)
					wan.push(k);
			});
		});
		/* untagged first, then the VLANs in order ('p' = priority-tagged, 'any' = the module passes or sets every VLAN) */
		wan.sort(function(a, b) { const r = function(x) { return (x === 'u') ? -2 : (x === 'p') ? -1 : (x === 'any') ? 1e5 : +x; }; return r(a) - r(b); });
		/* with double-tagged ones: every item by its first VLAN when the others are plain VLANs, else after them */
		const wanWords = function() {
			if (!outer.length)
				return gsvg.vlanText(wan);
			const qw = function(o) { return qinqWords('stacked', o[1], o[0], 'wan'); };
			if (wan.every(function(k) { return /^[0-9]+$/.test(k); })) {
				const items = wan.map(function(k) { return [ +k, k ]; }).concat(outer.map(function(o) { return [ o[0], qw(o) ]; }))
					.sort(function(a, b) { return a[0] - b[0]; }).map(function(x) { return x[1]; });
				return ((items.length === 1) ? _('VLAN %s') : _('VLANs %s')).format(items.join(', '));
			}
			return gsvg.vlanText(wan) + ', ' + outer.map(qw).join(', ');
		};
		const wanText = (wan.length || outer.length) ? _('Router WAN: %s').format(wanWords()) : null;
		sec.appendChild(E('div', { 'class': 'gpc-wan' + (wanText ? '' : ' gpc-wan-none'),
			'title': wanText ? _('What the router\'s WAN interface uses for the services the module delivers. The module handles the operator\'s side.')
				: _('No unicast service reaches the router both ways yet. The findings below name what is missing.') }, [
			gpon.icon(wanText ? 'router' : 'info', 20), E('span', {}, [ wanText || _('No service reaches the router yet.') ]) ]));
		/* W1457 UC (TASKS #835): THE UPLOAD LIMIT the OLT sent, the unit it is read in, who chose it and what a wrong unit does */
		const lim = this.uploadLimit(m, svcs);
		if (lim)
			sec.appendChild(lim);
		/* TASKS #700: WHAT YOUR ROUTER NEEDS — per delivered service its purpose and what the router sends / receives (omcid's
		 * services[].purpose / router, W1090); then whether the last local VLAN change works (service_check). Finding the router's
		 * untagged VLAN is the OLT's or the owner's (W1131: the module picks none) */
		const needWord = function(r) {
			const v = r ? r.vid : null;
			const base = (v === 'untagged') ? _('untagged (no VLAN)') : (v === 'any') ? _('any VLAN') : (num(v) != null) ? _('VLAN %d').format(num(v)) : null;
			return (base && num(r.pcp) != null) ? _('%s, priority %d').format(base, num(r.pcp)) : base;
		};
		/* (W1440 TI: omcid also arms the check at its start and after a re-registration — armed_by start / reregistration; these
		 * lines speak of a VLAN change, so they show only the check a VLAN change armed) */
		const sc = (m.service_check && typeof m.service_check === 'object' &&
			(m.service_check.armed_by == null || m.service_check.armed_by === 'router_setting')) ? m.service_check : null;
		const scLine = !sc ? null
			: (sc.state === 'watching') ? _('Checking the last VLAN change: waiting for the router to ask for an address.')
			: (sc.state === 'answered') ? _('The last VLAN change works: the router\'s address request was answered.')
			: (sc.state === 'unanswered') ? _('The last VLAN change gets no answer: the router asked for an address and nothing replied.')
			: (sc.state === 'unavailable') ? _('The last VLAN change cannot be checked.') + ' ' + _('The module cannot watch the router\'s requests on this image.')
			: null;
		if (scLine)
			sec.appendChild(P(scLine, 'gpc-note'));
		/* the lanes. W1462 AO (part B): while the OLT keeps switching the module off, ONE sentence above the picture and every lane
		 * that would read delivered drawn as set up only (gsvg serviceLanes o.flaps) */
		const flaps = this.ok() && lineFlaps(this.doc);
		if (flaps)
			sec.appendChild(gpon.notice('warn', [ P(_('The operator keeps disconnecting the module: the services below are set up only for seconds at a time.')) ],
				{ code: 'line_flaps' }));
		const by = {};
		this.stages().forEach(function(st) { by[st.id] = st.state; });
		const olt = this.ctx().olt;
		const spec = gsvg.serviceLanes(m, { flaps: flaps,
			olt: { title: olt || _('The operator'), subtitle: olt ? _('the operator') : _('operator equipment'),
				status: by.registered === 'ok' ? 'ok' : (by.registered === 'err' ? 'err' : null) },
			fibre: { label: _('fibre'), style: 'fibre', status: by.light === 'err' ? 'err' : (by.light === 'warn' ? 'warn' : null) }
		});
		/* the TV lane opens the TV section (W1150) — only where the OLT set up multicast */
		if (this.tv && this.tv.present === true)
			spec.ontv = function() { self.openTv(); };
		const box = E('div', { 'class': 'gpc-diagram' });
		sec.appendChild(box);
		this.mounts.push([ box, spec ]);
		sec.appendChild(P(_('One coloured line per service: the operator\'s VLAN on the left, the router\'s on the right, what the module does in between. Point at a line for its fibre channels (GEM ports) and its state.'), 'gpa-muted gpa-small gpc-note'));
		/* TASKS #700 / #717: WHAT THE ROUTER GETS, per service, under its line — what the router sends / receives (W1090 `router`);
		 * a service with a VLAN of its own (delivery.olt_vid, W1123) says who chose that (the module or the owner) and offers
		 * Change…, which stages the owner's choice for Save & Apply. A delivered service without a choice is listed only when it says
		 * more than the router WAN line: a purpose omcid could tell, or a priority */
		/* a VLAN of its own (W1123 olt_vid) on a service that reaches the router — or one the owner chose for, so it can be undone; a
		 * service not delivered for another reason (no port for it here) is not one a VLAN choice can bring */
		const choosable = function(sv) {
			return num(sv.delivery && sv.delivery.olt_vid) != null && (sv.delivered === 'yes' || sv.delivery.by === 'owner');
		};
		const titleOf = {};
		(spec.lanes || []).forEach(function(l) { titleOf[l.id] = l.title; });
		const uv = this.uciOk ? uci.get('gpon', 'onu', 'uvlan') : null, tv = this.uciOk ? uci.get('gpon', 'onu', 'tvlan') : null;
		const rows = svcs.filter(function(sv) {
			if (!sv || sv.mc || sv.role === 'multicast' || sv.role === 'broadcast')
				return false;
			return choosable(sv) ||
				(sv.delivered === 'yes' && needWord(sv.router) && (gsvg.purposeName(sv.purpose) || num(sv.router && sv.router.pcp) != null));
		});
		if (rows.length)
			sec.appendChild(E('ul', { 'class': 'gpc-needs' }, rows.map(function(sv) {
				const title = titleOf[String(sv.id)] || gsvg.purposeName(sv.purpose) || _('Service', 'operator service');
				const v = num(sv.delivery && sv.delivery.olt_vid);
				/* TASKS #822: the owner's outer tag in force (delivery.choice stacked, delivery.outer) */
				const outerNow = (sv.delivery && sv.delivery.choice === 'stacked') ? num(sv.delivery.outer) : null;
				/* the router's own VLAN carried inside the operator's (delivery.choice nested, router.vid) */
				const nestNow = (sv.delivery && sv.delivery.choice === 'nested') ? num(sv.router && sv.router.vid) : null;
				const now = (outerNow != null && v != null) ? qinqWords('stacked', v, outerNow, 'got')
					: (nestNow != null && v != null) ? qinqWords('nested', nestNow, v, 'got')
					: needWord(sv.router) || ((sv.delivered === 'no') ? _('not delivered') : _('not known yet'));
				const li = E('li', {}, [ E('strong', {}, [ title + ':' ]), ' ', now ]);
				if (!choosable(sv))
					return li;
				const owner = sv.delivery.by === 'owner';
				li.appendChild(E('span', { 'class': 'gpa-muted gpa-small' }, [ ' · ', owner ? _('local setting') : _('as the OLT set it up') ]));
				if (!self.uciOk)
					return li;
				/* staged but not applied yet: what the settings say differs from what omcid shows in force */
				const st = ownerDelivery(uv, tv, v);
				const inForce = owner ? { choice: sv.delivery.choice, vid: num(sv.router && sv.router.vid), outer: num(sv.delivery.outer) } : null;
				const same = (!st && !inForce) || (st && inForce && st.choice === inForce.choice &&
					((st.choice !== 'vlan' && st.choice !== 'nested') || st.vid === inForce.vid) && (st.choice !== 'stacked' || st.outer === inForce.outer));
				/* W1140 F1: applied (omcid lists the setting in local) but not in force (placed false) is not "after Save & Apply":
				 * it says so, omcid's reason on hover */
				const lo = m.local || {};
				const rec = !st ? null : (st.choice === 'untagged') ? ((lo.untag && num(lo.untag.olt_vid) === v) ? lo.untag : null)
					: (Array.isArray(lo.tvlan) ? lo.tvlan.filter(function(t) {
						/* a nested pair's row: olt_outer the operator's VLAN, olt_vid and router_vid the router's */
						if (st.choice === 'nested')
							return num(t.olt_outer) === v && num(t.router_vid) === st.vid;
						return num(t.olt_vid) === v && num(t.olt_outer) == null && ((st.choice === 'none') ? t.router_vid === 'none'
							: (st.choice === 'stacked') ? num(t.router_outer) === st.outer
							: (num(t.router_outer) == null && num(t.router_vid) === (st.choice === 'tagged' ? v : st.vid)));
					})[0] : null);
				if (!same && rec && rec.placed === false)
					li.appendChild(E('span', { 'class': 'gpc-pending', 'title': notInForceWhy(rec) }, [ ' → ', deliveryWords(st, v), ' ',
						E('span', { 'class': 'gpa-small' }, [ _('(not in force)') ]) ]));
				else if (!same)
					li.appendChild(E('span', { 'class': 'gpc-pending' }, [ ' → ', st ? deliveryWords(st, v) : _('as the OLT set it up'), ' ',
						E('span', { 'class': 'gpa-muted gpa-small' }, [ _('(after Save & Apply)') ]) ]));
				return li;
			})));
		/* the change is made on the diagram itself (the user, 2026-11-07): each changeable service's router-side label opens Change… */
		if (this.uciOk) {
			spec.change = {};
			svcs.forEach(function(sv) {
				if (sv && !sv.mc && sv.role !== 'multicast' && sv.role !== 'broadcast' && choosable(sv))
					spec.change[String(sv.id)] = _('Change how this service reaches the router: %s').format(titleOf[String(sv.id)] || gsvg.purposeName(sv.purpose) || _('Service', 'operator service'));
			});
			/* TASKS #740: TV's own choice (gpon.onu.mc_vlan), on its lane too — where omcid says one can be in force, or one is set */
			const tvId = this.tvChoiceId();
			if (tvId != null)
				spec.change[tvId] = _('Change how TV reaches the router');
			spec.onchange = function(id) {
				if (id === tvId)
					return self.chooseTv();
				const sv = svcs.filter(function(x) { return x && String(x.id) === id; })[0];
				if (sv)
					self.chooseDelivery(sv, titleOf[id] || gsvg.purposeName(sv.purpose) || _('Service', 'operator service'));
			};
			if (Object.keys(spec.change).length)
				sec.appendChild(P(_('To change how a service reaches the router, click its router side (✎).'), 'gpa-muted gpa-small gpc-note'));
		}
		/* TASKS #696 (W1089, decision Q24): one neutral line when the OLT put its services on another point and omcid routes them */
		if (m.router_point && m.router_point.source === 'routed')
			sec.appendChild(P(_('The OLT set up these services on another port. The module delivers them to the router.'), 'gpa-muted gpa-small gpc-note'));
		/* the local VLAN settings (ONU Configuration), only when set */
		const lo = m.local || {}, local = [];
		const vidOf = function(v) { return (v === 'untagged') ? _('untagged') : (v === 'none') ? _('off') : String(v); };
		/* W1140: a setting omcid could not put in force says so here too (placed false) */
		const nif = function(o) { return (o && o.placed === false) ? ' ' + _('(not in force)') : ''; };
		if (lo.untag && lo.untag.olt_vid != null)
			local.push(_('PVID %s').format(vidOf(lo.untag.olt_vid)) + nif(lo.untag));
		if (Array.isArray(lo.tvlan) && lo.tvlan.length) {
			/* a double-tag pair is named for what it is (olt_outer: the router's VLAN inside the operator's; router_outer: the router's
			 * outer VLAN around the operator's), beside the plain translations */
			const qq = function(t) { return num(t.olt_outer) != null || num(t.router_outer) != null; };
			const plain = lo.tvlan.filter(function(t) { return !qq(t); });
			if (plain.length)
				local.push(_('VLAN translation %s').format(plain.map(function(t) { return vidOf(t.router_vid) + '→' + vidOf(t.olt_vid) + nif(t); }).join(', ')));
			lo.tvlan.filter(qq).forEach(function(t) {
				local.push(((num(t.olt_outer) != null) ? qinqWords('nested', num(t.router_vid), num(t.olt_outer), 'local')
					: qinqWords('stacked', num(t.olt_vid), num(t.router_outer), 'local')) + nif(t));
			});
		}
		if (lo.mgmt_vid != null)
			local.push((lo.mgmt_delivered === false) ? _('management VLAN %d (not reaching the module)').format(lo.mgmt_vid) : _('management VLAN %d').format(lo.mgmt_vid));
		/* the route to the VLAN settings is always there: the local line when one is set, else one hint */
		if (local.length)
			sec.appendChild(E('p', { 'class': 'gpa-small gpc-local', 'title': _('Settings on this module that change VLANs between the router and the operator. They apply at once on Save & Apply.') }, [
				_('Local VLAN settings: %s.').format(local.join(' · ')), ' ',
				E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('Change ›') ]) ]));
		else
			sec.appendChild(E('p', { 'class': 'gpa-small gpa-muted gpc-vlan-hint', 'title': _('PVID and VLAN translation change the VLANs between the router and the module; the OLT keeps its own. They apply at once on Save & Apply.') }, [
				_('The router can use other VLANs than the OLT\'s:'), ' ',
				E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('VLAN settings ›') ]) ]));
		/* what the module adjusts inside itself (the overlay): one line per rule, the entries themselves in expert mode */
		const ov = Array.isArray(m.overlay) ? m.overlay : [];
		if (ov.length) {
			const byRule = {}, order = [];
			ov.forEach(function(x) {
				const r = (x && x.rule) || '?';
				if (!byRule[r]) { byRule[r] = []; order.push(r); }
				byRule[r].push(x);
			});
			const items = order.map(function(r) {
				/* expert mode: each entry as the OMCI item it touches (the notes are omcid's, for reports) */
				const raw = self.expert ? E('ul', { 'class': 'gpc-adj-raw gpa-small gpa-muted' }, byRule[r].map(function(x) {
					return E('li', {}, [ (x.op === 'local') ? _('ME %d 0x%04x · added by the module').format(x['class'], x.inst)
						: (x.op === 'row') ? _('ME %d 0x%04x · one table row').format(x['class'], x.inst)
						: _('ME %d 0x%04x · attribute %d').format(x['class'], x.inst, x.attr) ]); })) : '';
				return E('li', { 'title': _('Inside the module only: the OLT does not see this change.') }, [
					E('span', {}, [ adjWords(r) ]), ' ', E('span', { 'class': 'gpa-muted gpa-small' }, [ '×' + byRule[r].length ]), raw ]);
			});
			sec.appendChild(gpon.details([ gpon.icon('sliders', 18), _('What the module adjusts (%d)').format(ov.length) ], [
				P(_('The OLT still sees exactly what it set up. These adjustments stay inside the module, so that each service reaches the router.'), 'gpa-small gpa-muted'),
				E('ul', { 'class': 'gpc-adj' }, items) ], { open: !!this.open.adj, key: 'adj', onToggle: function(k, o) { self.open[k] = o; } }));
		}
		return this.quietLines(sec);
	},

	/* W1206 §3: "What the router must do" — the assistant's router.advice (CODES.md: facts.advice[], the device in force's rows), one
	 * sentence per row of a kind this page knows (gpon.js adviceItem; an unknown kind is left out, as the assistant counts it);
	 * nothing without that finding */
	renderRouterAdvice: function() {
		/* TASKS #777 R1 (W1279): ONE finding — the device's rows (what the operator checks outside the fibre) and this line's rows (from
		   the OLT's own set-up, evidence 'olt'), already merged by kind on one precedence; a row that overrode the device's says so */
		const f = (this.ok() && Array.isArray(this.doc.findings) ? this.doc.findings : []).filter(function(x) { return x && x.code === 'router.advice'; })[0];
		const rows = (f && f.facts && Array.isArray(f.facts.advice)) ? f.facts.advice : [];
		const item = function(a) { return gpon.adviceItem(a); };
		const dev = rows.filter(function(a) { return a && a.evidence !== 'olt'; }).map(item).filter(function(x) { return x; });
		const line = rows.filter(function(a) { return a && a.evidence === 'olt'; }).map(item).filter(function(x) { return x; });
		if (!dev.length && !line.length)
			return '';
		return E('div', { 'class': 'gpc-sec', 'data-sec': 'router' }, [
			E('h3', {}, [ gpon.icon('router', 22), _('What the router must do') ]),
			dev.length ? P(_('The operator checks these outside the fibre link. The module cannot do them: set them on the router.')) : '',
			dev.length ? E('ul', { 'class': 'gpc-advice', 'data-advice-group': 'device' }, dev) : '',
			line.length ? P(_('From the OLT\'s set-up of this line, the router also needs:')) : '',
			line.length ? E('ul', { 'class': 'gpc-advice', 'data-advice-group': 'line' }, line) : '',
			P(_('Not checked by the module.'), 'gpa-small gpa-muted') ]);
	},


	/* W1119 B1/B5 (#716): what answering as the operator's device means here, quietly at the end of Services — the settings kept as
	 * sent (omcid.accepted) and the refused requests no service uses (omci.other_refused, its evidence lines one click away). By
	 * design, so never a card */
	/* W1457 UC (TASKS #835, the owner's design 2026-12-06): one block above the service picture for the services that reach the
	 * router with an upload limit (services[].gem_ports[].rate_up.pir > 0): the limit as programmed (pir_kbps, in Mbit/s), the unit
	 * the OLT's numbers are read in and who chose it (the map's td_unit), the consequence of a wrong unit — always — and where it
	 * is changed. Below 20 Mbit/s it is the page's warning notice (gpon.notice 'warn'); else plain lines. The numbers as the OLT
	 * sent them, in both readings, follow in small type: what lets an owner check the unit against his plan */
	uploadLimit: function(m, svcs) {
		const td = (m && m.td_unit && typeof m.td_unit === 'object') ? m.td_unit : null;
		const mbit = function(k) { const v = Math.round(k / 100) / 10; return (v >= 100) ? String(Math.round(v)) : String(v); };
		const lims = [], sent = [];
		svcs.forEach(function(sv) {
			if (!sv || sv.mc || sv.role === 'multicast' || sv.role === 'broadcast' || sv.delivered !== 'yes')
				return;
			(Array.isArray(sv.gem_ports) ? sv.gem_ports : []).forEach(function(g) {
				const r = g && g.rate_up;
				if (!r || !(num(r.pir) > 0) || num(r.pir_kbps) == null)
					return;
				if (lims.indexOf(num(r.pir_kbps)) < 0)
					lims.push(num(r.pir_kbps));
				if (sent.indexOf(num(r.pir)) < 0)
					sent.push(num(r.pir));
			});
		});
		if (!lims.length)
			return null;
		lims.sort(function(a, b) { return a - b; });
		sent.sort(function(a, b) { return a - b; });
		const head = _('Upload limit from the OLT: %s').format(lims.map(function(k) { return _('%s Mbit/s').format(mbit(k)); }).join(', '));
		const unit = (td && td.unit === 'kbit') ? _('The OLT\'s speed limits are read in kbit/s') : _('The OLT\'s speed limits are read in bytes per second');
		const pa = this.persona || {};
		const who = !td ? _('chosen by the module: the OLT has not named itself yet')
			: (td.by === 'owner') ? _('set by you')
			: (td.by === 'model') ? _('stated by the model %s').format(String(pa.label || pa.name || pa.oem || '?'))
			: _('chosen by the module: %s').format(String(td.text || ''));
		const kids = [
			E('div', {}, [ unit + ', ' + who + '.' ]),
			E('div', {}, [ _('If this is wrong, the upload is held to 1/125 of the real limit, or is not limited at all.'), ' ',
				E('a', { 'href': '#' + lrRowId('iop:0x10'), 'click': ui.createHandlerFn(this, function(ev) {
					if (ev && ev.preventDefault) ev.preventDefault();
					this.openRescueRow('iop:0x10');
				}) }, [ _('Change it: Last-resort settings ›') ]) ]),
			E('div', { 'class': 'gpa-muted gpa-small' }, [ _('As the OLT sent it: %s — %s Mbit/s if it counts bytes per second, %s Mbit/s if it counts kbit/s.').format(
				sent.join(', '), sent.map(function(v) { return mbit(v * 8 / 1000); }).join(', '), sent.map(function(v) { return mbit(v); }).join(', ')) ])
		];
		if (lims[0] < 20000)
			return gpon.notice('warn', kids, { title: head, icon: 'alert', code: 'upload_limit' });
		return E('div', { 'class': 'gpc-note', 'data-code': 'upload_limit' }, [ E('strong', {}, [ head ]) ].concat(kids));
	},

	quietLines: function(sec) {
		const self = this;
		(this.ok() && Array.isArray(this.doc.findings) ? this.doc.findings : []).forEach(function(f) {
			if (!f || !f.quiet || (f.code !== 'omcid.accepted' && f.code !== 'omci.other_refused'))
				return;
			const w = findingWords(f);
			if (f.code === 'omcid.accepted') {
				if (w.meaning)
					sec.appendChild(P(w.meaning, 'gpa-muted gpa-small gpc-note'));
				return;
			}
			const why = (Array.isArray(f.evidence) ? f.evidence : []).map(function(e) {
				return evidenceWords(e) || ((e && e.text) ? String(e.text) : null); }).filter(function(t) { return t; });
			sec.appendChild(gpon.details([ E('span', { 'class': 'gpa-muted gpa-small' }, [ w.title ]) ], [
				P(w.meaning, 'gpa-small gpa-muted'),
				why.length ? E('ul', { 'class': 'gpa-small gpa-muted' }, why.map(function(t) { return E('li', {}, [ t ]); })) : ''
			], { open: !!self.open.refused, key: 'refused', onToggle: function(k, o) { self.open[k] = o; } }));
		});
		return sec;
	},

	/* TASKS #717: how one service reaches the router — automatic, tagged as the operator sends it, untagged, another VLAN, the router's
	 * VLAN carried inside the operator's (the module adds the operator's around it), or with an outer VLAN of the router's. It
	 * stages gpon.onu uvlan / tvlan (deliveryEdit) through LuCI's changes; LuCI's Save & Apply uses it (D39: no save of its own) */
	chooseDelivery: function(sv, title) {
		const self = this, v = num(sv.delivery && sv.delivery.olt_vid);
		const svcs = (this.map && Array.isArray(this.map.services)) ? this.map.services : [];
		const uv = uci.get('gpon', 'onu', 'uvlan'), tv = uci.get('gpon', 'onu', 'tvlan');
		const cur = ownerDelivery(uv, tv, v);
		const engine = (sv.delivery.by !== 'owner') ? (sv.delivery.choice === 'untagged' ? _('untagged') : sv.delivery.choice === 'tagged'
			? _('VLAN %d').format(v) : sv.delivery.choice === 'vlan' && num(sv.router && sv.router.vid) != null ? _('VLAN %d').format(num(sv.router.vid)) : null) : null;
		/* another service the owner made untagged: choosing untagged here gives it back to the module (one untagged service) */
		const u0 = (uv == null) ? '' : String(uv).trim();
		const otherU = (/^[0-9]+$/.test(u0) && +u0 !== v) ? (svcs.filter(function(x) { return x && num(x.delivery && x.delivery.olt_vid) === +u0; })[0] || null) : null;
		const name = 'gpc-dlv';
		/* each choice's two frames on its label's line, at the row's end (gsvg.deliveryFrames), in the page's one orientation: the
		 * operator's right-aligned against the ⇄, the router's after it, in one column down the list; a row with a VLAN to type
		 * follows its input as it is typed. The service's lane colour is set once, on the form (gsvg.laneClass): the chips inherit it */
		const lane = gsvg.serviceLanes(this.map || {}).lanes.filter(function(l) { return l.id === String(sv.id); })[0] || {};
		const pairOf = function(choice, x) {
			const f = gsvg.deliveryFrames(choice, v, x);
			const kids = !f ? [] : [
				E('div', { 'class': 'gpc-frp-o' }, [ gsvg.frameSvg(f.operator) ]),
				E('div', { 'class': 'gpc-frp-x', 'aria-hidden': 'true' }, [ '⇄' ]),
				E('div', { 'class': 'gpc-frp-r' }, [ gsvg.frameSvg(f.router) ]) ];
			return E('div', f ? { 'class': 'gpc-frp', 'data-choice': choice, 'role': 'group',
				'aria-label': _('operator: %s · router: %s').format(gsvg.frameWords(f.operator), gsvg.frameWords(f.router)) } : { 'class': 'gpc-frp' }, kids);
		};
		/* automatic: the frames of what is in force now, where the Service Map says it is the module's choice */
		const autoPair = (sv.delivery.by !== 'owner' && (sv.delivery.choice === 'tagged' || sv.delivery.choice === 'untagged' ||
			(sv.delivery.choice === 'vlan' && num(sv.router && sv.router.vid) != null))) ? pairOf(sv.delivery.choice, num(sv.router && sv.router.vid)) : pairOf(null);
		const radio = function(val, label, note, extra, pair) {
			const r = E('input', { 'type': 'radio', 'name': name, 'value': val, 'id': name + '-' + val });
			if ((cur ? cur.choice : 'auto') === val)
				r.checked = true;
			/* the radio, its label and the frames on one line; the note and the input under the label */
			return E('div', { 'class': 'gpc-choice gpc-chrow' }, [ E('div', { 'class': 'gpc-chline' }, [ r, E('label', { 'for': name + '-' + val }, [ label ]),
				pair || pairOf(null) ]), note ? E('div', { 'class': 'gpa-small gpa-muted gpc-choice-note' }, [ note ]) : '', extra || '' ]);
		};
		/* a typed VLAN's input: it selects its row on focus, and its row's frames follow it */
		const vlanInput = function(val, aria, now) {
			const i = E('input', { 'type': 'number', 'min': '1', 'max': '4094', 'class': 'cbi-input-text gpc-vid', 'aria-label': aria });
			if (now != null)
				i.value = String(now);
			i.addEventListener('focus', function() { const r = document.getElementById(name + '-' + val); if (r) r.checked = true; });
			i.addEventListener('input', function() {
				const row = i.closest('.gpc-chrow'), old = row ? row.querySelector('.gpc-chline > .gpc-frp') : null;
				if (old)
					old.parentNode.replaceChild(pairOf(val, i.value), old);
			});
			return i;
		};
		const vid = vlanInput('vlan', _('Router VLAN'), (cur && cur.choice === 'vlan') ? cur.vid : null);
		/* the router's own VLAN, carried inside the operator's VLAN (the module adds it around it) */
		const nest = vlanInput('nested', _('Router VLAN'), (cur && cur.choice === 'nested') ? cur.vid : null);
		/* TASKS #822: the owner's outer VLAN (the router gets the service double-tagged: outer S, the operator's VLAN inside) */
		const outer = vlanInput('stacked', _('Outer VLAN'), (cur && cur.choice === 'stacked') ? cur.outer : null);
		const err = E('div', { 'class': 'gpc-err', 'aria-live': 'polite' });
		const body = E('div', { 'class': 'gpc-form ' + gsvg.laneClass(lane) }, [
			E('div', { 'class': 'gpc-chline gpc-frh' }, [ P(_('The operator sends it on VLAN %d. Choose what the router gets.').format(v)),
				E('div', { 'class': 'gpc-frp', 'aria-hidden': 'true' }, [ E('div', { 'class': 'gpc-frp-o' }, [ _('operator') ]), E('div', { 'class': 'gpc-frp-x' }),
					E('div', { 'class': 'gpc-frp-r' }, [ _('router') ]) ]) ]),
			radio('auto', _('Automatic', 'delivery choice'), engine ? _('As the OLT set up the router\'s port. Now: %s.').format(engine) : _('As the OLT set up the router\'s port.'), null, autoPair),
			radio('tagged', _('Tagged, VLAN %d').format(v), _('As the operator sends it. The router uses VLAN %d.').format(v), null, pairOf('tagged')),
			radio('untagged', _('Untagged', 'delivery choice'), otherU
				? _('For a router port without VLANs. Only one service can be untagged: %s goes back to automatic.').format(
					(gsvg.serviceLanes({ services: [ otherU ] }).lanes[0] || {}).title || _('VLAN %d').format(+u0))
				: _('For a router port without VLANs.'), null, pairOf('untagged')),
			radio('vlan', _('Another VLAN'), _('The router uses this VLAN; the module changes it to VLAN %d for the operator.').format(v), vid, pairOf('vlan', vid.value)),
			radio('nested', _('QinQ: the module adds VLAN %d around the router\'s VLAN').format(v),
				_('The router sends this VLAN alone. The module puts VLAN %d around it for the operator and takes it off on the way back.').format(v), nest, pairOf('nested', nest.value)),
			radio('stacked', _('QinQ: the router adds an outer VLAN around VLAN %d').format(v),
				_('The router sends two tags: this VLAN outside, VLAN %d inside. The module removes the outer one before the operator.').format(v), outer, pairOf('stacked', outer.value)),
			radio('none', _('Do not deliver'), _('The module drops this service, both ways, so none of its traffic reaches the router.')),
			err
		]);
		const pick = function() {
			const r = body.querySelector('input[name="' + name + '"]:checked');
			return r ? r.value : 'auto';
		};
		/* the router's VLAN n must not already carry another service */
		const taken = function(n) {
			return svcs.some(function(x) { return x && x !== sv && num(x.router && x.router.vid) === n; }) ||
				tvItems(tv).map(tvPair).some(function(x) { return x.r === String(n) && x.o !== String(v); });
		};
		const save = function() {
			const c = { choice: pick() };
			if (c.choice === 'vlan') {
				const n = +vid.value;
				if (!/^[0-9]+$/.test(String(vid.value).trim()) || n < 1 || n > 4094) {
					ppt.content(err, _('Enter a VLAN from 1 to 4094.'));
					return;
				}
				if (n === v)
					c.choice = 'tagged';
				else {
					if (taken(n)) {
						ppt.content(err, _('VLAN %d already carries another service to the router.').format(n));
						return;
					}
					c.vid = n;
				}
			}
			if (c.choice === 'nested') {
				const n = +nest.value;
				if (!/^[0-9]+$/.test(String(nest.value).trim()) || n < 1 || n > 4094) {
					ppt.content(err, _('Enter a VLAN from 1 to 4094.'));
					return;
				}
				if (n === v) {
					ppt.content(err, _('The router\'s VLAN must differ from VLAN %d.').format(v));
					return;
				}
				if (taken(n)) {
					ppt.content(err, _('VLAN %d already carries another service to the router.').format(n));
					return;
				}
				c.vid = n;
			}
			if (c.choice === 'stacked') {
				const n = +outer.value;
				if (!/^[0-9]+$/.test(String(outer.value).trim()) || n < 1 || n > 4094) {
					ppt.content(err, _('Enter an outer VLAN from 1 to 4094.'));
					return;
				}
				c.outer = n;
			}
			const ed = deliveryEdit(uv, tv, v, c);
			const bad = [ [ 'gpon.onu.uvlan', ed.uvlan ], [ 'gpon.onu.tvlan', ed.tvlan ] ].map(function(k) {
				const r = gpon.vKey(k[0])('onu', k[1] == null ? '' : k[1]);
				return (r === true) ? null : r;
			}).filter(function(x) { return x; })[0];
			if (bad) {
				ppt.content(err, String(bad));
				return;
			}
			[ [ 'uvlan', ed.uvlan ], [ 'tvlan', ed.tvlan ] ].forEach(function(k) {
				if (k[1] == null)
					uci.unset('gpon', 'onu', k[0]);
				else
					uci.set('gpon', 'onu', k[0], k[1]);
			});
			return uci.save().then(function() {
				dlg.close();
				self.renderAll();
			}).catch(function(e) {
				ppt.content(err, _('The choice could not be kept: %s').format(e && e.message ? e.message : String(e)));
			});
		};
		let dlg = null;
		/* the same two settings are on ONU Configuration › Delivery (Expert mode): said, with the link (the user, 2026-11-11) */
		const also = gpon.isExpert() ? E('p', { 'class': 'gpon-also', 'style': 'margin:.6em 0 0; font-size:.92em' }, [
			_('The same settings are on ONU Configuration › Delivery, as PVID and VLAN Translation.') + ' ',
			E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('Open ONU Configuration') ]) ]) : '';
		dlg = gpon.dialog({ title: _('%s: what the router gets').format(title), body: [ body, also ], wide: true,
			actions: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' }, { label: _('Use this choice'), icon: 'check', cls: 'cbi-button-action', fn: function() { return save(); } } ] });
	},

	/* TASKS #740 (W1160): TV's delivery to the router — automatic (as the OLT set it up), untagged, or a VLAN of the owner's, both
	 * directions (the TV and the router's channel requests). One setting, gpon.onu.mc_vlan: absent = automatic, 'u' = untagged,
	 * N = VLAN N. Offered where omcid's dry check says a choice can be in force (tv.json choosable), and wherever one is set so it
	 * can be undone; staged in LuCI's changes, used on Save & Apply (D39) */
	tvChoiceId: function() {
		const tv = this.tv;
		if (!this.uciOk || !tv || tv.present !== true || !Array.isArray(tv.services) || !tv.services.length || tv.services[0].service == null)
			return null;
		const set = uci.get('gpon', 'onu', 'mc_vlan') != null;
		return ((tv.choosable && (tv.choosable.ok === true || tv.choosable.off === true)) || set || tv.choice) ? String(tv.services[0].service) : null;
	},

	chooseTv: function() {
		const self = this, tv = this.tv || {}, now = (tv.choosable && tv.choosable.now) || null;
		const vlanOk = !!(tv.choosable && tv.choosable.ok === true), offOk = !!(tv.choosable && tv.choosable.off === true);
		const svcs = (this.map && Array.isArray(this.map.services)) ? this.map.services : [];
		const tvSvc = String((tv.services && tv.services[0] && tv.services[0].service) || '');
		const cur = tvChoiceOf(uci.get('gpon', 'onu', 'mc_vlan'));
		const name = 'gpc-tvd';
		const radio = function(val, label, note, extra, dis) {
			const r = E('input', { 'type': 'radio', 'name': name, 'value': val, 'id': name + '-' + val });
			if (dis)
				r.disabled = true;
			if ((cur ? cur.choice : 'auto') === val)
				r.checked = true;
			return E('div', { 'class': 'gpc-choice' }, [ r, ' ', E('label', { 'for': name + '-' + val }, [ label ]),
				note ? E('div', { 'class': 'gpa-small gpa-muted gpc-choice-note' }, [ note ]) : '', extra || '' ]);
		};
		const vid = E('input', { 'type': 'number', 'min': '1', 'max': '4094', 'class': 'cbi-input-text gpc-vid', 'aria-label': _('Router VLAN') });
		if (!vlanOk && !(cur && cur.choice === 'vlan'))
			vid.disabled = true;
		if (cur && cur.choice === 'vlan')
			vid.value = String(cur.vid);
		vid.addEventListener('focus', function() { const r = document.getElementById(name + '-vlan'); if (r && !r.disabled) r.checked = true; });
		const err = E('div', { 'class': 'gpc-err', 'aria-live': 'polite' });
		const engine = !now ? null : now.untagged ? _('untagged') : (num(now.vid) != null) ? _('VLAN %d').format(num(now.vid)) : null;
		const whyNoVlan = !vlanOk ? (notInForceWhy(tv.choosable) || '') : '';
		const body = E('div', { 'class': 'gpc-form' }, [
			P(_('Choose how the router receives TV and asks for channels.')),
			radio('auto', _('Automatic', 'delivery choice'), engine ? _('As the OLT set up the router\'s port. Now: %s.').format(engine) : _('As the OLT set up the router\'s port.')),
			radio('untagged', _('Untagged', 'delivery choice'), vlanOk ? _('For a router port without VLANs.') : whyNoVlan, null,
				!vlanOk && !(cur && cur.choice === 'untagged')),
			radio('vlan', _('Another VLAN'), vlanOk ? _('The router receives TV and asks for channels on this VLAN; the module changes it to the VLAN the OLT uses.') : whyNoVlan, vid,
				!vlanOk && !(cur && cur.choice === 'vlan')),
			radio('none', _('Do not deliver'), _('The router does not receive TV; its channel requests are not passed on.'), null,
				!offOk && !(cur && cur.choice === 'none')),
			err
		]);
		const save = function() {
			const r = body.querySelector('input[name="' + name + '"]:checked');
			const c = r ? r.value : 'auto';
			let val = null;
			if (c === 'none')
				val = 'x';
			else if (c === 'untagged')
				val = 'u';
			else if (c === 'vlan') {
				const n = +vid.value;
				if (!/^[0-9]+$/.test(String(vid.value).trim()) || n < 1 || n > 4094) {
					ppt.content(err, _('Enter a VLAN from 1 to 4094.'));
					return;
				}
				/* the router's VLAN must not already carry another service */
				if (svcs.some(function(x) { return x && String(x.id) !== tvSvc && num(x.router && x.router.vid) === n; })) {
					ppt.content(err, _('VLAN %d already carries another service to the router.').format(n));
					return;
				}
				val = String(n);
			}
			const bad = gpon.vKey('gpon.onu.mc_vlan')('onu', val == null ? '' : val);
			if (bad !== true) {
				ppt.content(err, String(bad));
				return;
			}
			if (val == null)
				uci.unset('gpon', 'onu', 'mc_vlan');
			else
				uci.set('gpon', 'onu', 'mc_vlan', val);
			return uci.save().then(function() {
				dlg.close();
				self.renderAll();
			}).catch(function(e) {
				ppt.content(err, _('The choice could not be kept: %s').format(e && e.message ? e.message : String(e)));
			});
		};
		const dlg = gpon.dialog({ title: _('TV: what the router gets'), body: body,
			actions: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' }, { label: _('Use this choice'), icon: 'check', cls: 'cbi-button-action', fn: function() { return save(); } } ] });
	},

	/* the owner's TV choice in the TV section, only when there is one (set, staged or refused): in force, after Save & Apply, or
	 * not in force with omcid's reason — how TV reaches the router otherwise is the lane's to say */
	tvChoiceLine: function() {
		const tv = this.tv || {}, ch = tv.choice || null;
		const staged = this.uciOk ? tvChoiceOf(uci.get('gpon', 'onu', 'mc_vlan')) : null;
		const applied = !ch ? null : (ch.router_vid === 'none') ? { choice: 'none' }
			: (ch.router_vid === 'untagged' || ch.router_vid === 'u') ? { choice: 'untagged' }
			: (num(ch.router_vid) != null) ? { choice: 'vlan', vid: num(ch.router_vid) } : null;
		const words = function(c) { return !c ? _('automatic') : (c.choice === 'none') ? _('not delivered') : (c.choice === 'untagged') ? _('untagged (no VLAN)') : _('VLAN %d').format(c.vid); };
		const same = (!staged && !applied) || (staged && applied && staged.choice === applied.choice && staged.vid === applied.vid);
		if (!same)
			return E('p', { 'class': 'gpa-small gpc-pending', 'data-tv-choice': 'staged' }, [ _('TV to the router: %s').format(words(staged)), ' ',
				E('span', { 'class': 'gpa-muted gpa-small' }, [ _('(after Save & Apply)') ]) ]);
		if (!applied)
			return '';
		if (ch.in_force === false)
			return E('p', { 'class': 'gpa-small gpc-pending', 'data-tv-choice': 'refused', 'data-reason': ch.reason || null }, [ _('The TV choice (%s) is not in force: %s').format(words(applied),
				notInForceWhy(ch) || _('the module could not put it in force.')) ]);
		return E('p', { 'class': 'gpa-small', 'data-tv-choice': 'in-force' }, [ _('TV to the router: %s').format(words(applied)), ' ',
			E('span', { 'class': 'gpa-muted gpa-small' }, [ _('(local setting)') ]) ]);
	},

	/* ---------------------------------------------------------------- findings */
	renderFindings: function() {
		if (!this.ok())
			return '';
		const list = cardFindings(this.doc.findings);
		const sec = E('div', { 'class': 'gpc-sec' }, [ E('h3', {}, [ gpon.icon('alert', 22), _('What we found'),
			list.length ? E('span', { 'class': 'gpc-count' }, [ String(list.length) ]) : '' ]) ]);
		if (!list.length) {
			const allOk = heroOf(this.doc, this.ctx()).state === 'ok';
			sec.appendChild(allOk
				? gpon.notice('ok', [ P(_('Nothing to fix. The page checks again every 10 seconds.')) ], { title: _('No problems found') })
				: gpon.notice('info', [ P(_('The later steps are checked once the step above works. The page checks again every 10 seconds.')) ],
					{ title: _('Nothing more to fix here yet') }));
			return sec;
		}
		sec.appendChild(E('div', { 'class': 'gpa-cards' }, list.map(L.bind(this.card, this))));
		return sec;
	},

	/* fixes applied whose finding is gone (the problem went away): shown, with Undo, right under the findings
	   (CODES.md §0 applied_fixes) — a fix that worked must stay undoable where the user just pressed it */
	renderEarlier: function() {
		if (!this.ok() || !Array.isArray(this.doc.applied_fixes))
			return '';
		const shown = {}, now = this.doc.time_s, self = this;
		(this.doc.findings || []).forEach(function(f) { if (f) shown[f.id] = true; });
		const list = this.doc.applied_fixes.filter(function(a) { return a && a.id && !shown[a.id]; });
		if (!list.length)
			return '';
		const epoch = Math.floor(Date.now() / 1000);
		return E('div', { 'class': 'gpc-sec' }, [
			E('h3', {}, [ gpon.icon('check', 22), _('Changes made by the assistant') ]),
			P(_('The problem each change fixed is gone. Undo one if something stopped working since.'), 'gpa-small gpa-muted'),
			E('ul', { 'class': 'gpc-earlier' }, list.map(function(a) {
				const fx = factsFromId(a.code, a.id);
				const w = findingWords({ code: a.code, facts: fx, fix: {} });
				const when = whenText(a.time_s, (+a.time_s > 1e9) ? epoch : now);
				return E('li', {}, [
					E('span', { 'class': 'gpa-done' }, [ gpon.icon('check', 18) ]),
					E('span', { 'style': 'flex:1 1 12em' }, [ (a.mode === 'auto') ? autoText(a.to, a.was) : w.known ? (w.action || w.title) : a.id,
						/* #559: the Undo says WHAT the change answered — the OMCI item (ME class) when the id carries it */
						(typeof fx['class'] === 'number') ? E('span', { 'class': 'gpa-small gpa-muted' }, [ ' · ', _('item %d').format(fx['class']) ]) : '',
						when ? E('span', { 'class': 'gpa-small gpa-muted' }, [ ' · ', when ]) : '',
						(a.mode === 'trial') ? trialLine() : '' ]),
					btn('cbi-button-neutral', 'undo', _('Undo'), ui.createHandlerFn(self, 'undoFinding', { id: a.id, code: a.code, facts: fx }))
				]);
			}))
		]);
	},

	card: function(f) {
		const w = findingWords(f), self = this;
		const fix = f.fix || null, rk = riskKey(fix);
		const fromOf = {};
		if (f.code === 'id.not_applied' && f.facts && Array.isArray(f.facts.fields))
			f.facts.fields.forEach(function(x) { if (x && x.id) fromOf[x.id] = x.from; });
		const why = (Array.isArray(f.evidence) ? f.evidence : []).map(function(e) {
			const t = evidenceWords(e) || ((e && e.text) ? String(e.text) : null);
			/* where the value in force comes from (id.not_applied facts.fields[].from, joined to the evidence by the row's `id`), in the
			 * identity's ONE set of words (gpon.layerWords: "(set on ONU Configuration)", "(from MODEL)", "(from the FAMILY family)";
			 * none for the module's) */
			const lw = (t && e && e.code === 'ev.identity_sent' && e.facts) ? gpon.layerWords(fromOf[e.facts.id], self.persona || null) : null;
			const src = lw ? lw.note : '';
			return (t && src) ? t + ' ' + src : t; }).filter(function(x) { return x; });
		const status = applyState(f);
		const action = fixable(f) ? { label: w.action, icon: (fix.kind === 'ask') ? 'person' : 'wrench', run: ui.createHandlerFn(this, 'applyFinding', f) } : null;
		const undo = (status === 'applied') ? { label: _('Undo'), run: ui.createHandlerFn(this, 'undoFinding', f) } : null;
		return gpon.findingCard({
			id: f.id, code: f.code, severity: f.severity, title: w.title, meaning: w.meaning, why: why,
			risk: (rk != null && status !== 'applied') ? this.riskChip(fix) : null,
			status: status, statusText: (status === 'applied') ? _('Applied') : null, action: action, undo: undo,
			extra: (status === 'applied' && f.applied_mode === 'trial') ? [ trialLine() ]
				/* W1461 LR2 (design §4): a fix of an untested last-resort setting says in one sentence that it is a last-resort try */
				: (status !== 'applied' && fix && fix.untested) ? [ P(_('This is a last-resort try: no line has shown yet that it helps.'), 'gpa-small') ]
				: null
		});
	},

	/* a fix's risk chip — and, for a fix of a setting no line of ours has shown to work (fix.untested), "Untested on our lines"
	 * BESIDE it: the fix's own warning stays (the launch power changes, the module re-registers: worth more than the generic one);
	 * a fix with no risk of its own has `untested` as its risk and shows that chip alone (diagnose.uc risk_of, the one resolution) */
	riskChip: function(fix) {
		const rk = riskKey(fix);
		if (rk == null)
			return '';
		const untested = gpon.chip('warn', 'flask', _('Untested on our lines'));
		if (rk === 'untested')
			return untested;
		const own = (rk === 'power') ? gpon.chip('warn', 'light', _('Launch power change visible to the OLT'))
			: gpon.riskBadge(rk === 'ask' ? 2 : rk, rk === 'ask' ? 'ask' : fix.kind);
		return (fix && fix.untested) ? E('span', { 'class': 'gpc-lr-chips' }, [ own, untested ]) : own;
	},

	/* ---------------------------------------------------------------- last-resort settings (W1461 LR2, design LR §6)
	 * Every setting that exists to reach O5 or deliver a service where the automation did not, ONE home (rpc rescue_get): folded to its
	 * title and lead while the ladder is all green and nothing is suggested; a group per ladder step (the stuck step's open, with the
	 * ladder's own state marker; W1462 AO: also a group holding a row a finding proposes — that row first, open, "Worth trying now",
	 * its Try the finding's own fix); a row per setting: title · state chip · when it may help; opened: what it changes, its control, Try (the restart
	 * sentence where the line restarts) and Undo where the owner set it here; the closing line. Every text is the registry's
	 * (translated at run time: msgids/gpon_keytext.js) or one of the design's. */
	renderRescue: function() {
		const d = this.rescue, self = this;
		if (!this.ok() || !d || typeof d !== 'object' || d.error || !Array.isArray(d.settings) || !d.settings.length)
			return '';
		const rows = d.settings.filter(function(r) { return r && r.key && LR_STEPS.indexOf(r.stage) >= 0; });
		const sug = rows.filter(function(r) { return r.suggested && r.suggested.id; });
		/* the step the line is stuck at, as the ladder above draws it: a station the page shows as information (traffic.unknown — "not
		 * counted", the line reads working) is no stuck step, whatever the assistant's state word */
		const stages = this.stages();
		const at = (d.stuck && LR_STATION[d.stuck]) ? stages.filter(function(x) { return x.id === LR_STATION[d.stuck]; })[0] : null;
		const stuckStep = (d.stuck && !(at && (at.state === 'ok' || at.state === 'info'))) ? d.stuck : null;
		const folded = stuckStep == null && !sug.length;
		const open = (this.open.lr != null) ? this.open.lr : !folded;
		const body = [];
		/* W1462 AO (the coordinator's review): no separate "Worth trying now" cards — the same suggestion is the hero's, the station's
		 * and the finding's card; here it is highlighted IN PLACE: first in its group, the group and the row drawn open, the chip */
		const groups = LR_STEPS.map(function(st) {
			const mine = rows.filter(function(r) { return r.stage === st; });
			if (!mine.length)
				return '';
			mine.sort(function(a, b) { return (b.suggested ? 1 : 0) - (a.suggested ? 1 : 0); });
			const id = LR_STATION[st];
			const ladder = id ? stages.filter(function(x) { return x.id === id; })[0] : null;
			const stuck = (stuckStep === st) || mine.some(function(r) { return r.suggested; });
			const k = 'lr.' + st;
			return gpon.details([ gpon.icon(id ? STAGE_ICONS[id] : 'router', 18), lrStepLabel(st),
				/* the stuck step carries the ladder's own marker: its station's state, in the ladder's colour and word */
				(stuck && ladder) ? gpon.chip(ladder.state || 'unknown', null, gpon.stateWord(ladder.state || 'unknown')) : '' ],
				mine.map(L.bind(self.rescueRow, self)),
				{ 'class': 'gpc-lr-step', open: (self.open[k] != null) ? self.open[k] : stuck, key: k, onToggle: L.bind(self.toggled, self) });
		});
		body.push(E('div', { 'class': 'gpc-lr-steps' }, groups),
			P(_('If one of these was needed on this line, send a PON Logger report: the module should have found it by itself.'), 'gpc-lr-end'));
		const sec = E('details', { 'class': 'gpc-sec gpc-lr', 'id': 'gpc-lr', 'data-stuck': stuckStep || '' }, [
			E('summary', {}, [ E('h3', {}, [ gpon.icon('wrench', 22), _('Last-resort settings') ]),
				P(_('The module is meant to bring the line up and deliver every service by itself. These settings are for when it does not. Each one says when it may help.'), 'gpa-muted') ])
		].concat(body));
		sec.open = !!open;
		sec.addEventListener('toggle', function() { self.toggled('lr', sec.open); });
		return sec;
	},

	/* a row: title · state chip · when it may help; opened: what it changes, the control, Try, Undo. A row a current finding
	 * proposes (r.suggested) is drawn open with the proposed value and the chip "Worth trying now"; its Try with that value is the
	 * finding's own fix (the same dialog, record and Undo as its card) */
	rescueRow: function(r) {
		const st = r.state || {}, who = lrWho(r), s = r.suggested || null;
		const chip = gpon.chip(who ? 'info' : 'wait', 'sliders', lrValueText(r, st.value) +
			(who === 'you' ? ' · ' + _('set by you') : who === 'module' ? ' · ' + _('chosen by the module') : ''));
		const f = s ? (cardFindings(this.doc && this.doc.findings).filter(function(x) { return x.id === s.id; })[0] || null) : null;
		const ctl = this.rescueControl(r, s ? String(s.value) : null);
		/* RESCUE-HELP: the owner's own explanation of the setting (the registry's page help, gpon.keyText) as the control's tooltip — the
		   one ONU Configuration showed beside its field; an IOP bit has none (its sentence is its row's) */
		const help = /^[a-z_]+\.[a-z_]+\.[a-z0-9_]+$/.test(r.key) ? gpon.keyText(r.key) : '';
		const acts = [ ctl.node, help ? gpon.tipBadge(help) : '',
			btn('cbi-button-action', 'wrench', _('Try'), ui.createHandlerFn(this, function() {
				const v = ctl.value();
				return (f && s && v === String(s.value) && applyState(f) !== 'applied') ? this.applyFinding(f) : this.rescueTry(r, v);
			})) ];
		if (lrUndoable(r))
			acts.push(btn('cbi-button-neutral', 'undo', _('Undo'), ui.createHandlerFn(this, 'rescueUndo', r)));
		const k = 'lr.row.' + r.key;
		const ch = st.chosen || null;
		const d = gpon.details([ E('span', {}, [ _(r.title) ]), chip,
			s ? gpon.chip('info', 'sliders', lrValueText(r, s.value)) : '',
			s ? gpon.chip('warn', 'wrench', _('Worth trying now')) : '',
			/* a row a finding proposes carries that fix's risk chip (its own warning, "Untested" beside it where so: riskChip); any
			 * other row (design §1): a borrowed behaviour no line of ours has shown to work carries the chip on its row too */
			(s && f && f.fix) ? this.riskChip(f.fix) : r.untested ? gpon.chip('warn', 'flask', _('Untested on our lines')) : '',
			E('span', { 'class': 'gpc-lr-helps' }, [ _(r.helps) ]) ], [
			/* W1462 AO: the module's own choice says what it replaced and why (its Undo below also makes the module forget it) */
			(st.by === 'auto' && ch) ? P(autoText(st.value, ch.was), 'gpc-note') : '',
			r.detail ? P(_(r.detail), 'gpa-small') : '',
			E('div', { 'class': 'gpc-lr-ctl' }, acts),
			r.restarts_line ? P(_('The line restarts. If it is not back within 2 minutes the setting is undone.'), 'gpa-small gpa-muted') : ''
		], { 'class': 'gpc-lr-row', open: (this.open[k] != null) ? !!this.open[k] : !!s, key: k, onToggle: L.bind(this.toggled, this) });
		d.id = lrRowId(r.key);
		return d;
	},

	/* the upload-limit block's link (W1462 AO, the coordinator's review): unfold the last-resort section, the row's group and the
	 * row, and bring it into view — the open state kept across the 10-s redraws */
	openRescueRow: function(key) {
		const row = (this.rescue && Array.isArray(this.rescue.settings)) ? this.rescue.settings.filter(function(r) { return r && r.key === key; })[0] : null;
		this.open.lr = true;
		if (row)
			this.open['lr.' + row.stage] = true;
		this.open['lr.row.' + key] = true;
		const sec = document.getElementById('gpc-lr'), el = document.getElementById(lrRowId(key));
		if (sec)
			sec.open = true;
		for (let p = el ? el.parentNode : null; p && p !== sec; p = p.parentNode)
			if (p.tagName === 'DETAILS')
				p.open = true;
		if (el) {
			el.open = true;
			gpon.revealCard(el, { open: false });
		}
	},

	/* a row's control (the contract's `control`): a switch, a choice, a number, a text — and the value a Try sends: a switch on '1',
	 * off '' (the option removed) or '0' where the default is on; '' everywhere = off (the module decides) */
	rescueControl: function(r, preset) {
		const c = r.control || {}, st = r.state || {}, label = _(r.title);
		if (c.type === 'flag') {
			/* (a row a finding proposes starts at the proposed value — its Try with it is the finding's fix — as a choice does) */
			const sw = gpon.switchCtl((preset != null) ? preset === '1' : (st.value === true || st.value === 1 || st.value === '1'), '', function() {});
			const inp = sw.querySelector('input');
			inp.setAttribute('aria-label', label);
			const offWord = (st['default'] === '1') ? '0' : '';
			return { node: sw, value: function() { return inp.checked ? '1' : offWord; } };
		}
		const cur = (preset != null) ? preset : (st.value == null) ? '' : String(st.value);
		if (c.type === 'choice') {
			const sel = E('select', { 'class': 'cbi-input-select', 'aria-label': label },
				[ E('option', { 'value': '' }, [ _('off') ]) ].concat((Array.isArray(c.choices) ? c.choices : []).map(function(x) {
					return E('option', { 'value': String(x.value) }, [ String(x.label) ]); })));
			sel.value = cur;
			return { node: sel, value: function() { return sel.value; } };
		}
		const inp = E('input', { 'type': (c.type === 'number') ? 'number' : 'text', 'class': 'cbi-input-text', 'aria-label': label,
			'value': cur, 'min': (c.type === 'number' && c.min != null) ? String(c.min) : null,
			'max': (c.type === 'number' && c.max != null) ? String(c.max) : null });
		return { node: inp, value: function() { return String(inp.value).trim(); } };
	},

	/* a Try: the fix path's apply (rescue_try) — the journal's trial for what the OLT sees, else the assistant's record; its answers in
	 * the words of a finding's fix (runApply's) */
	rescueTry: function(r, value, confirm, retried) {
		const self = this, title = _(r.title);
		const dlg = gpon.dialog({ title: title, body: E('p', { 'class': 'spinning' }, [ _('Making the change…') ]) });
		return callRescueTry(r.key, String(value == null ? '' : value), !!confirm).then(function(res) {
			dlg.close();
			if (res && res.code === 'busy' && !retried)
				return new Promise(function(resolve) { window.setTimeout(function() { resolve(self.rescueTry(r, value, confirm, true)); }, 4000); });
			if (res && res.error === 'not_installed')
				return gpon.notify(false, _('The connection assistant is not installed in this firmware.'));
			if (res && res.code === 'attempt-limit')
				return self.attemptLimit(null, null, res.result || res, function() { return self.rescueTry(r, value, true); });
			if (res && res.code === 'experiment-open')
				return gpon.trialBusyText(null).then(function(t) { gpon.notify(false, t); });
			if (res && res.code === 'pending')
				return gpon.notify(true, _('The change is still being made: this page shows it when it is done.'));
			if (!res || !res.ok)
				return gpon.notify(false, _('The change was not made: %s').format(why(res)));
			if (res.code === 'unchanged')
				return gpon.notify(true, _('Nothing to change: the module already uses these values.'));
			gpon.notify(true, _('Done: %s').format(title));
			if (res.warning)
				gpon.notify(false, _('Note from the assistant: %s').format(res.warning));
			return self.refresh(true);
		}, function(err) {
			dlg.close();
			gpon.notify(false, _('The change was not made: %s').format(err.message || err));
		});
	},

	/* an Undo: the fix's undo (rescue_undo) — the recorded value back, or the journal's revert of the trial */
	rescueUndo: function(r, force, retried) {
		force = (force === true);
		const self = this, title = _(r.title);
		return callRescueUndo(r.key, force).then(function(res) {
			if (res && res.code === 'busy' && retried !== true)
				return new Promise(function(resolve) { window.setTimeout(function() { resolve(self.rescueUndo(r, force, true)); }, 4000); });
			if (res && res.code === 'changed-since' && !force)
				return new Promise(function(resolve) {
					gpon.dialog({ title: _('Undo'), onClose: function() { resolve(); },
						body: P(_('This setting was changed again after the assistant changed it. Undo restores the value from before the fix.')),
						actions: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' },
							{ label: _('Undo anyway'), icon: 'undo', cls: 'cbi-button-action important', fn: function() { resolve(self.rescueUndo(r, true)); } } ] });
				});
			if (res && res.code === 'pending')
				return gpon.notify(true, _('Still undoing: this page shows it when it is done.'));
			if (!res || !res.ok)
				return gpon.notify(false, _('Undo failed: %s').format(why(res)));
			gpon.notify(true, _('Undone: %s').format(title));
			return self.refresh(true);
		});
	},

	/* ---------------------------------------------------------------- fixes */
	applyFinding: function(f) {
		if (!f || !f.fix)
			return;
		if (f.fix.kind === 'ask')
			return this.askForm(f);
		if (f.code === 'fw.guard_off')
			return this.setGuard();
		const w = findingWords(f), rk = riskKey(f.fix), self = this;
		const body = [ P(w.meaning || '') ];
		const effect = f.fix.effect;
		if (rk === 2 || effect === 'reregister')
			body.push(P(_('The module re-registers with the OLT: the internet stops for up to a minute. This can be undone.')));
		else if (rk === 'power')
			body.push(P(_('While the module is not yet registered, the OLT sees its transmit power change. Nothing else changes. This can be undone.')));
		else if (effect === 'reboot')
			body.push(P(_('The change takes effect after the next restart of the module. It can be undone.')));
		else
			body.push(P(_('This changes a setting on this module only. It can be undone at any time.')));
		body.push(E('div', {}, [ this.riskChip(f.fix) ]));
		return new Promise(function(resolve) {
			gpon.dialog({ title: w.action, body: body, onClose: function() { resolve(); },
				actions: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' },
					{ label: w.action, icon: 'wrench', cls: 'cbi-button-action important', fn: function() { resolve(self.runApply(f, null, false)); } } ] });
		});
	},

	runApply: function(f, values, confirm, retried) {
		const self = this, w = findingWords(f);
		const dlg = gpon.dialog({ title: w.action, body: E('p', { 'class': 'spinning' }, [ _('Making the change…') ]) });
		return callApply(f.id, values || {}, !!confirm).then(function(r) {
			dlg.close();
			/* another change was being made: try once more */
			if (r && r.code === 'busy' && !retried)
				return new Promise(function(resolve) { window.setTimeout(function() { resolve(self.runApply(f, values, confirm, true)); }, 4000); });
			if (r && r.error === 'not_installed')
				return gpon.notify(false, _('The connection assistant is not installed in this firmware.'));
			if (r && r.code === 'attempt-limit')
				return self.attemptLimit(f, values, r.result || {});
			/* the journal's own reason is the command line's (--join): the page's words, the open trial named */
			if (r && r.code === 'experiment-open')
				return gpon.trialBusyText(null).then(function(t) { gpon.notify(false, t); });
			if (r && r.code === 'needs-values' && f.fix.kind === 'ask')
				return self.askForm(f);
			/* still running after the backend's wait (an identity fix's trial): the page's 10-s refresh shows how it ended */
			if (r && r.code === 'pending')
				return gpon.notify(true, _('The change is still being made: this page shows it when it is done.'));
			if (!r || !r.ok)
				return gpon.notify(false, _('The change was not made: %s').format(why(r)));
			if (r.code === 'unchanged')
				return gpon.notify(true, _('Nothing to change: the module already uses these values.'));
			gpon.notify(true, _('Done: %s').format(w.action));
			if (r.warning)
				gpon.notify(false, _('Note from the assistant: %s').format(r.warning));
			return self.refresh(true);
		}, function(err) {
			dlg.close();
			gpon.notify(false, _('The change was not made: %s').format(err.message || err));
		});
	},

	/* a re-registering fix past one of the assistant's limits (fixes.uc attempt_gate, TASKS #679): it is refused unless confirmed —
	   `limit` says which: the operator rejected it twice today, it re-registered 4 times today, or the last change is still settling */
	attemptLimit: function(f, values, res, retry) {
		const self = this;
		const left = Math.max(1, Math.round(+res.retry_in_s || 0));
		const why = (res.limit === 'accepted')
			? [ P(_('The module re-registered 4 times today. Each time cuts the connection for a moment.')) ]
			: (res.limit === 'cooldown')
				? [ P(_('The operator has not finished with the last change yet (%d s left). Changing again now can make it hold the line for several minutes.').format(left)) ]
				: [ P(_('The operator rejected this module twice today. Some operators block a line after 3 rejected attempts.')),
				    P(_('Try again only when the values are certain.')) ];
		return new Promise(function(resolve) {
			gpon.dialog({ title: _('Try again?'), body: why, onClose: function() { resolve(); },
				actions: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' },
					{ label: _('Confirm and retry'), cls: 'gpa-btn cbi-button-negative important', fn: function() { resolve(retry ? retry() : self.runApply(f, values, true)); } } ] });
		});
	},

	undoFinding: function(f, force, retried) {
		force = (force === true);            /* ui.createHandlerFn passes the click event here: only a real true forces */
		const self = this, w = findingWords(f);
		return callUndo(f.id, force).then(function(r) {
			if (r && r.code === 'busy' && retried !== true)
				return new Promise(function(resolve) { window.setTimeout(function() { resolve(self.undoFinding(f, force, true)); }, 4000); });
			if (r && r.code === 'changed-since' && !force)
				return new Promise(function(resolve) {
					gpon.dialog({ title: _('Undo'), onClose: function() { resolve(); },
						body: P(_('This setting was changed again after the assistant changed it. Undo restores the value from before the fix.')),
						actions: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' },
							{ label: _('Undo anyway'), icon: 'undo', cls: 'cbi-button-action important', fn: function() { resolve(self.undoFinding(f, true)); } } ] });
				});
			if (r && r.code === 'pending')
				return gpon.notify(true, _('Still undoing: this page shows it when it is done.'));
			if (!r || !r.ok)
				return gpon.notify(false, _('Undo failed: %s').format(why(r)));
			gpon.notify(true, _('Undone: %s').format(w.action || w.title));
			return self.refresh(true);
		});
	},

	/* the guided identity form: each value with where to find it on the provider's box; the device library's picker (W1189) */
	askForm: function(f) {
		const self = this, w = findingWords(f);
		const fix = f.fix, title = w.action;
		/* W1345 (design §6.B): a value the OLT reads is never a field here; the model is named (`persona`) */
		const homes = identityHomes(this.persona);
		const asked = (Array.isArray(fix.ask) ? fix.ask : []);
		const idAsked = asked.filter(function(n) { return homes[n]; });
		const names = asked.filter(function(n) { return ASK_FIELDS[n]; });
		const unknown = asked.filter(function(n) { return !ASK_FIELDS[n] && !homes[n] && n !== 'persona' && /^[A-Za-z_]{1,32}$/.test(n); });
		/* fix.optional (P5): a field that may stay empty — empty = that value is not changed; every other field is required
		 * (P3 fixes.uc answers needs-values without it) */
		const optional = {};
		(Array.isArray(fix.optional) ? fix.optional : []).forEach(function(n) { optional[n] = true; });
		const inputs = {};
		const field = function(n, spec) {
			const inp = E('input', { 'type': spec.password ? 'password' : 'text', 'id': 'gpc-ask-' + n, 'placeholder': spec.placeholder || '',
				'autocomplete': 'off', 'spellcheck': 'false', 'class': 'cbi-input-text' });
			const err = E('div', { 'class': 'gpc-err', 'aria-live': 'polite' });
			const optMark = E('span', { 'class': 'gpc-opt' }, [ optional[n] ? ' ' + _('(optional)') : '' ]);
			inputs[n] = { input: inp, err: err, spec: spec, optional: !!optional[n], optMark: optMark };
			return E('div', { 'class': 'gpc-field' }, [
				E('label', { 'for': 'gpc-ask-' + n }, [ spec.label, optMark ]), inp,
				E('div', { 'class': 'gpc-where', 'id': 'gpc-ask-' + n + '-w' }, [ gpon.icon('info', 16), spec.where ]), err
			]);
		};
		const form = E('div', { 'class': 'gpc-form' });
		form.appendChild(P(w.meaning || ''));
		if (names.some(function(n) { return n !== 'tvlan'; }))
			form.appendChild(P(_('Find these values on the operator\'s ONT, or on its web page.'), 'gpa-muted'));
		const presetBox = E('div', { 'class': 'gpc-field' });
		form.appendChild(presetBox);
		names.forEach(function(n) { form.appendChild(field(n, ASK_FIELDS[n])); });
		unknown.forEach(function(n) { form.appendChild(field(n, { label: n, where: _('The assistant requires this value.'), validate: gpon.vSafe(64) })); });
		/* THE model chooser (tools/pp_models.js) in its fill mode — it opens OVER this form (gpon.dialog stack) and "Use this model"
		 * hands the model back: the fix receives its NAME (`persona`, the one identity value this step sets: a base choice) */
		const takesModel = asked.indexOf('persona') >= 0 || (Array.isArray(fix.device_fields) && fix.device_fields.indexOf('persona') >= 0);
		const modelErr = E('div', { 'class': 'gpc-err', 'aria-live': 'polite' });
		let chosen = null;
		if (takesModel) {
			const pb = gpon.pickButton({ id: 'gpc-ask-preset', label: _('The operator\'s ONT model'), text: _('— choose a model —'),
				onOpen: function(button) {
					const fam = (self.persona && self.persona.family) || {};
					const inForce = function(id) {
						const r = (self.persona && Array.isArray(self.persona.cells)) ? self.persona.cells.filter(function(x) { return x && x.id === id; })[0] : null;
						return (r && r.in_force && r.in_force.value != null) ? String(r.in_force.value) : '';
					};
					ppm.open({ mode: 'fill', stack: true, opener: button, value: chosen ? String(chosen.name) : '', persona: self.persona,
						ctx: { vid: inForce('vendor_id'), eid: inForce('equipment_id'), family: (fam.by === 'serial') ? fam.name : null },
						onUse: function(r) {
							if (!r.device)
								return;
							chosen = r.device;
							modelErr.textContent = '';
							pb.set(String(r.device.label || r.device.name), null);
						} });
				} });
			ppt.content(presetBox, [ E('label', { 'for': 'gpc-ask-preset' }, [ _('The operator\'s ONT model') ]), pb.node,
				E('div', { 'class': 'gpc-where' }, [ gpon.icon('info', 16), _('The module then answers the OLT as this model.') ]), modelErr ]);
		}
		/* the values the OLT reads: set on their one home (its help says where each is found on the operator's ONT) */
		if (takesModel || idAsked.length)
			form.appendChild(E('div', { 'class': 'gpc-where gpc-id-home' }, [ gpon.icon('info', 16), E('span', {}, [
				_('A value no listed model gives (Vendor ID, Equipment ID, versions) is set on ONU Configuration › What the OLT sees.') + ' ',
				E('a', { 'href': L.url('admin/gpon/config_onu') + '#ident' }, [ _('Open What the OLT sees') ]) ]) ]));
		const submit = function() {
			const values = {};
			let bad = false;
			Object.keys(inputs).forEach(function(n) {
				const x = inputs[n], v = String(x.input.value || '').trim();
				const ok = (v === '' && !x.optional && names.length + unknown.length > 1) ? _('Enter this value.')
					: x.spec.validate ? x.spec.validate(null, v) : true;
				if (ok !== true) { x.err.textContent = ok; bad = true; }
				else x.err.textContent = '';
				if (v !== '') values[n] = v;
			});
			/* the chosen model's name */
			if (chosen)
				values.persona = String(chosen.name);
			if (!bad && !Object.keys(values).length) {
				const first = inputs[Object.keys(inputs)[0]];
				if (first)
					first.err.textContent = _('Enter at least one value.');
				else
					modelErr.textContent = _('Choose a model.');
				bad = true;
			}
			if (bad)
				return;
			/* (the progress step replaces this form: one flow, gpon.dialog) */
			self.runApply(f, values, false);
		};
		const effect = fix.effect;
		/* nothing to enter: every value asked is one the OLT reads and no model is asked — the form only points at the values'
		 * one home, so it has nothing to apply and says nothing about applying: one button, Close (an Apply here did nothing
		 * the owner could see) */
		const nothing = !takesModel && !Object.keys(inputs).length;
		if (!nothing) {
			form.appendChild(E('div', {}, [ this.riskChip(fix) ]));
			if (effect === 'reregister')
				form.appendChild(P(_('Applying makes the module re-register with the OLT: the internet stops for up to a minute.'), 'gpa-small'));
			else if (effect === 'reboot')
				form.appendChild(P(_('The change takes effect after the next restart of the module. It can be undone.'), 'gpa-small'));
		}
		/* D39 (W816): an assistant fix is an ACTION, so its button is not labelled like LuCI's footer Save */
		gpon.dialog({ title: title, body: form,
			actions: nothing ? [ { label: _('Close'), cancel: true, cls: 'gpa-btn cbi-button-neutral' } ]
				: [ { label: _('Cancel'), cancel: true, cls: 'gpa-btn cbi-button-neutral' },
				    { label: (effect === 'reregister') ? _('Apply and reconnect') : _('Apply'), icon: 'check', cls: 'cbi-button-action important', fn: function() { submit(); } } ] });
	},

	/* -------------------------------------------------------- remote control (#600) */
	/* the back-door card: shown only when an OLT addressed a remote-control ME (olt.remote_control). It names what was
	 * tried and states plainly that the stick answered but ran nothing — the reassurance the user needs about a back door. */
	renderRemoteControl: function() {
		if (!this.ok())
			return '';
		const f = (Array.isArray(this.doc.findings) ? this.doc.findings : [])
			.filter(function(f) { return f && f.code === 'olt.remote_control'; })[0];
		if (!f)
			return '';
		const ev = Array.isArray(f.evidence) ? f.evidence.filter(function(e) { return e && e.code === 'ev.remote_control'; }) : [];
		const ages = ev.map(function(e) { return num((e.facts || {}).ago_s); }).filter(function(a) { return a != null; });
		const when = ages.length ? agoWords(Math.min.apply(null, ages)) : null;
		const title = when ? _('The OLT tried to take remote control of this module %s.').format(when)
			: _('The OLT tried to take remote control of this module.');
		const kids = [ P(_('The module answered so the OLT detects no error, but it executed nothing and changed nothing.')) ];
		if (ev.length)
			kids.push(E('div', { 'class': 'gpa-small' }, [ _('What was attempted:'),
				E('ul', { 'class': 'gpc-blocked' }, ev.map(function(e) { return E('li', {}, [ evidenceWords(e) ]); })) ]));
		const cmds = this.remoteCommands();
		if (cmds.length)
			kids.push(E('div', { 'class': 'gpa-small' }, [ _('Commands the OLT requested (none was executed):'),
				E('ul', { 'class': 'gpc-blocked gpc-mono' }, cmds.map(function(c) { return E('li', {}, [ (c.when ? c.when + ': ' : '') + c.text ]); })) ]));
		kids.push(P(_('This type of request can run commands on the module. It is logged here for reference; nothing was executed.'), 'gpa-small gpa-muted'));
		return E('div', { 'class': 'gpc-sec' }, [ gpon.notice('warn', kids, { title: title, icon: 'shieldoff' }) ]);
	},

	/* -------------------------------------------- the provider's requests (D35 / D36, TASKS #622) */
	oltDoc: function() {
		const r = this.oltreq;
		return (r && r.document && typeof r.document === 'object') ? r.document : null;
	},

	/* when an entry happened: its wall clock when the stick's clock was set, else its monotonic second against the document's */
	oltWhen: function(wall, up) {
		if (num(wall) != null)
			return whenText(wall, null);
		return whenText(up, (this.oltreq || {}).updated_s);
	},

	/* the ME 158 commands of omcid's ring (newest last), shown as the provider wrote them — never run (D35) */
	remoteCommands: function() {
		const d = this.oltDoc(), self = this;
		return ((d && Array.isArray(d.recent)) ? d.recent : []).filter(function(e) {
			return e && e.kind === 'remote_debug' && e.command != null && e.command !== '';
		}).map(function(e) { return { text: String(e.command), when: self.oltWhen(e.wall_s, e.up_s) }; });
	},

	/* a firmware the provider pushed (ME 7 software download, D36): downloaded into RAM and kept for the user when memory allows,
	 * never installed; after the OLT's Activate the stick REPORTS the provider's version (the pretence) so the OLT stops pushing.
	 * Shown only when something happened: a download since omcid's start, a pretence in force, or a kept copy. */
	renderProviderFirmware: function() {
		const r = this.oltreq;
		if (!r)
			return '';
		const d = this.oltDoc() || {}, sw = d.sw_download || {}, pr = d.pretend || {};
		const started = sw.started === true;
		const pretending = d.pretend ? pr.active === true : r.pretence_file === true;
		const realSlot = pretending && d.pretend && !(Array.isArray(pr.images) && pr.images.length);
		if (!started && !pretending && !r.image)
			return '';
		const kids = [], ver = String(sw.version || '').trim();
		let title;
		if (started && sw.state === 'downloading') {
			title = _('The operator is sending its own firmware to this module');
			kids.push(P(_('Received %s of %s so far.').format(sizeText(sw.received), sizeText(sw.declared_size))));
		}
		else if (started) {
			const when = this.oltWhen(sw.end_wall_s, sw.end_up_s) || this.oltWhen(sw.start_wall_s, sw.start_up_s);
			title = when ? _('The OLT pushed a firmware image to this module %s').format(when) : _('The OLT pushed a firmware image to this module');
			switch (sw.outcome) {
			case 'stored':
				/* W1451 FWB: stored whatever the format; the version is read from the image (version_source names the reader), the
				 * owner's (gpon.onu.olt_fw_version), or unknown (version_source null): the image slot then keeps its previous one */
				kids.push(P((ver && sw.version_source === 'owner') ? _('It arrived complete and checked (%s). The module reports version %s, as set in ONU Configuration.').format(sizeText(sw.received), ver)
					: (ver && sw.version_source) ? _('It arrived complete and checked: version %s, %s.').format(ver, sizeText(sw.received))
					: _('It arrived complete and checked (%s). The module could not read its version, so it reports the previous one. If the OLT sends the firmware again, enter its version in ONU Configuration (Firmware Version to Report).').format(sizeText(sw.received))));
				break;
			case 'crc_mismatch': case 'size_mismatch':
				kids.push(P(_('It arrived damaged or incomplete, so it was discarded. The operator may send it again.')));
				break;
			case 'timeout': case 'aborted':
				kids.push(P(_('The download did not finish. The operator may send it again.')));
				break;
			case 'rejected':
				kids.push(P(_('It is too short to be a firmware image, so the module reported the download as failed.')));
				break;
			case 'refused':
				kids.push(P(_('The module refused it, as set in ONU Configuration (Firmware From the Operator).')));
				break;
			}
		}
		else
			title = realSlot ? _('The OLT switched this module to its other firmware')
				: _('The OLT considers its firmware active on this module');
		kids.push(P(_('Nothing was installed: the current firmware and settings are kept.'), 'gpa-small'));
		/* W1451 FWC: the copy that left the module while it arrived — the sink (gpon.onu.olt_image_sink) or a reader of the stream
		 * (omng olt_image follow) — beside the copy kept in memory */
		const sink = (sw.sink && typeof sw.sink === 'object') ? sw.sink : null, stream = (sw.stream && typeof sw.stream === 'object') ? sw.stream : null;
		const sent = !!(sink && (sink.state === 'done' || sink.state === 'sending')) || !!(stream && stream.state === 'complete');
		if (started && sink && sink.state === 'done')
			kids.push(P(_('A copy was sent to %s (%s).').format(String(sink.target || ''), sizeText(sink.bytes)), 'gpa-small'));
		else if (started && sink && sink.state === 'sending')
			kids.push(P(_('Sending a copy to %s: %s so far.').format(String(sink.target || ''), sizeText(sink.bytes)), 'gpa-small'));
		else if (started && sink && sink.state === 'failed')
			kids.push(P(_('Sending a copy to %s failed: %s').format(String(sink.target || ''), String(sink.error || '?')), 'gpa-small gpa-warn'));
		else if (started && stream && stream.state === 'truncated')
			kids.push(P(_('The copy fetched while it arrived is incomplete: the receiver fell behind.'), 'gpa-small gpa-warn'));
		if (started && sw.kept === false && sw.outcome !== 'refused' && (sw.capture === 'not_kept' || sw.capture === 'dropped'))
			kids.push(P(sent ? _('No copy was kept in the module\'s memory: %s.').format(notKeptWords(sw))
				: _('No copy was kept: %s. To receive the next one on a computer, set "Send Firmware Copy To" in ONU Configuration.').format(notKeptWords(sw)), 'gpa-small gpa-muted'));
		if (realSlot)
			/* W868 (TASKS #648 (3)): an Activate of a slot the stick already had — no download, pretend.images empty */
			kids.push(P(_('The OLT requested activation of the firmware in the other slot. The module reports it as active, as the operator\'s ONT would after restarting.')));
		else if (pretending) {
			const im = Array.isArray(pr.images) && pr.images.length ? pr.images[pr.images.length - 1] : null;
			const v = im ? String(im.version || '').trim() : '';
			kids.push(P(v ? _('The OLT now considers firmware %s active on this module and does not resend it.').format(v)
				: _('The OLT now considers its firmware active on this module and does not resend it.')));
		}
		const btns = [];
		if (r.image)
			btns.push(btn('cbi-button-action', 'download', _('Save the firmware (%s)').format(sizeText(r.image.size)), ui.createHandlerFn(this, 'dlOltImage', ver)),
				btn('cbi-button-neutral', null, _('Delete the copy'), ui.createHandlerFn(this, 'delOltImage')));
		if (pretending)
			btns.push(btn('cbi-button-neutral', null, _('Stop simulating…'), ui.createHandlerFn(this, 'forgetPretence', realSlot)));
		if (btns.length)
			kids.push(E('div', { 'class': 'gpc-fwbtns' }, btns));
		if (r.image)
			kids.push(P(_('The copy is kept in memory: it is gone after a restart.'), 'gpa-small gpa-muted'));
		return E('div', { 'class': 'gpc-sec' }, [ gpon.notice('info', kids, { title: title, icon: 'download' }) ]);
	},

	dlOltImage: function(ver) {
		const img = (this.oltreq || {}).image;
		if (!img)
			return;
		const tag = String(ver || '').replace(/[^A-Za-z0-9._-]+/g, '_').replace(/^_+|_+$/g, '');
		return fs.read_direct(img.path, 'blob').then(function(blob) {
			gpon.saveFile('provider_firmware' + (tag ? '_' + tag : '') + '.bin', blob, 'application/octet-stream');
		}).catch(function(e) {
			gpon.notify(false, _('The firmware could not be read: %s').format(e.message || e));
		});
	},

	delOltImage: function() {
		const self = this;
		return callFwImageDelete('delete').then(function(r) {
			if (!r || !r.ok)
				return gpon.notify(false, _('The copy was not deleted: %s').format(why(r)));
			gpon.notify(true, _('The copy of the operator\'s firmware was deleted.'));
			return self.refresh(true);
		});
	},

	forgetPretence: function(realSlot) {
		const self = this;
		return new Promise(function(resolve) {
			gpon.dialog({ title: _('Stop simulating?'), onClose: function() { resolve(); }, body: [
				P(realSlot === true
					? _('The module reports its actual firmware again. The OLT may then request activation of the other slot again; the module would respond as before.')
					: _('The module reports its actual firmware to the OLT again. The OLT may then push its firmware again; it would be downloaded again and never installed.')),
				P(_('The module re-registers with the OLT. Service stops until the OLT has provisioned it again, typically within a minute.')) ],
				actions: [ { label: _('Keep simulating'), cancel: true, cls: 'gpa-btn cbi-button-neutral' },
					{ label: _('Stop simulating'), cls: 'gpa-btn cbi-button-negative important', fn: function(d) {
						resolve(callFwForget('forget', true).then(function(r) {
							if (!r || !r.ok)
								return gpon.notify(false, _('Nothing was changed: %s').format(why(r)));
							gpon.notify(true, r.restarted ? _('The module now reports its real firmware and connects again.')
								: _('The module reports its real firmware after its next start.'));
							return self.refresh(true);
						}));
						d.close();
					} } ] });
		});
	},

	/* ---------------------------------------------------------------- protection */
	guard: function() {
		const g = (this.doc && this.doc.guard) || {};
		return { enabled: g.enabled !== false, blocked: Array.isArray(g.blocked) ? g.blocked : [] };
	},

	/* D39 (user, 2026-10-18; W816): the guard is a SETTING (gpon.onu.olt_fw_guard), so it is changed on ONU Configuration with
	 * LuCI's own Save & Apply; this page shows its state and links there (it was a switch here that wrote at once). The
	 * fw.guard_off finding's one-click fix ("Turn protection back on", setGuard) stays: an assistant fix is an ACTION. */
	guardState: function() {
		const g = this.guard();
		return E('div', { 'class': 'gpc-guard' }, [
			E('p', {}, [ E('strong', {}, [ _('Extra safety net against firmware from the operator') ]) ]),
			P(g.enabled ? _('On: the GPON service cannot write firmware to flash or choose which firmware starts.')
				: _('Off: only the safety net is off. The module still never installs the operator\'s firmware.'), 'gpa-small gpa-muted'),
			E('p', {}, [ E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('Change it on GPON → ONU Configuration ›') ]) ])
		]);
	},

	setGuard: function() {
		const self = this;
		return callGuard(true).then(function(r) {
			if (!r || !r.ok)
				return gpon.notify(false, _('The protection setting was not changed: %s').format(why(r)));
			gpon.notify(true, _('The firmware safety net is on.'));
			return self.refresh(true);
		});
	},

	renderProtection: function() {
		if (!this.ok())
			return '';
		const g = this.guard(), now = this.doc.time_s;
		if (g.blocked.length) {
			/* the finding's evidence says WHAT was blocked, one line per kind with its count and age (CODES.md §3); its ages
			 * are on the unit's own clock, so the page never compares the unit's date with the browser's */
			const pf = (Array.isArray(this.doc.findings) ? this.doc.findings : []).filter(function(f) { return f && f.code === 'fw.push_blocked'; })[0];
			const ev = (pf && Array.isArray(pf.evidence)) ? pf.evidence.filter(function(e) { return e && e.code === 'ev.guard_blocked'; }) : [];
			const ages = ev.map(function(e) { return num((e.facts || {}).ago_s); }).filter(function(a) { return a != null; });
			const last = g.blocked[g.blocked.length - 1];
			const when = ages.length ? agoWords(Math.min.apply(null, ages)) : whenText(last && last.time_s, now);
			const title = when ? _('The operator tried to install its own firmware on this module %s — blocked.').format(when)
				: _('The operator tried to install its own firmware on this module — blocked.');
			const kids = [ P(_('Firmware, settings and backup are intact. No action is needed.')) ];
			if (ev.length)
				kids.push(E('div', { 'class': 'gpa-small' }, [ _('What was blocked:'),
					E('ul', { 'class': 'gpc-blocked' }, ev.map(function(e) { return E('li', {}, [ evidenceWords(e) ]); })) ]));
			else if (g.blocked.length > 1)
				kids.push(P(_('The module blocked %d changes.').format(g.blocked.length), 'gpa-small'));
			kids.push(gpon.details(_('Protection settings'), [
				this.guardState(),
				E('div', { 'class': 'gpa-small gpa-muted' }, [ _('The blocked calls, as recorded:') ]),
				E('ul', { 'class': 'gpc-mono' }, g.blocked.slice(-10).map(function(b) {
					return E('li', {}, [ (whenText(b.time_s, now) || '?') + ': ' + String(b.what || '') ]);
				}))
			], { open: !!this.open.guard, key: 'guard', onToggle: L.bind(this.toggled, this) }));
			return E('div', { 'class': 'gpc-sec' }, [ gpon.notice(g.enabled ? 'shield' : 'warn', kids, { title: title, icon: 'shield' }) ]);
		}
		if (!g.enabled)
			return E('div', { 'class': 'gpc-sec' }, [ gpon.notice('warn', [
				P(_('The module still never installs the operator\'s firmware; only the second line of defence is off.')),
				this.guardState()
			], { title: _('The firmware safety net is off'), icon: 'shieldoff', code: 'fw_guard_off' }) ]);
		return '';
	},

	toggled: function(key, isOpen) {
		this.open[key] = isOpen;
	},

	/* ---------------------------------------------------------------- TV (multicast) */
	/* layer 1 (W1150, the user 2026-11-07): one section, opened from the TV lane or its own heading; a line with no multicast has
	 * none (tv.present false: nothing drawn, nothing said) */
	renderTv: function() {
		const tv = this.tv, self = this;
		if (!tv || typeof tv !== 'object' || tv.present !== true || !Array.isArray(tv.services) || !tv.services.length)
			return '';
		const sv = tv.services[0] || {}, p = sv.profile || {}, tr = sv.traffic || {}, sub = sv.subscriber || null;
		const msvc = (this.map && Array.isArray(this.map.services))
			? this.map.services.filter(function(x) { return x && String(x.id) === String(sv.service); })[0] : null;
		const ev = (msvc && msvc.traffic) || {};
		/* the router's joins that are TV channels (TASKS #750: tv false = its own IPv6 / discovery groups, or outside the OLT's
		 * channel list — they stay in tv.json, never on this page as a channel) */
		const wt = tv.watching || {};
		const ch = (Array.isArray(wt.groups) ? wt.groups : []).filter(function(c) { return c && c.tv === true; });
		const nW = (num(wt.channels) != null) ? num(wt.channels) : ch.length;
		const now = num(tv.updated_s);
		/* the state, also in the heading: TV passing (counted frames to the router, W1136) / asked for, nothing passing / no channel */
		const st = (ev.state === 'seen') ? [ 'ok', _('TV is reaching the router.') ]
			: (nW > 0) ? [ 'warn', N_(nW, 'The router asked for a channel, but no TV is passing to it yet.', 'The router asked for %d channels, but no TV is passing to it yet.').format(nW) ]
			: [ 'info', _('No channel is being watched. TV passes to the router once it asks for a channel.') ];
		const col = { ok: 'var(--success-color-high,#2e7d32)', warn: 'var(--warn-color-high,#ef6c00)', info: 'currentColor' }[st[0]];
		/* how TV reaches the router (tagged / untagged) is the lane's to say, one fact one place: here the channel requests */
		const kids = [ this.tvChoiceLine(), P(_('The router asks for channels with %s.').format(p.protocol || 'IGMP'), 'gpa-small') ];
		/* watching now */
		if (ch.length)
			kids.push(E('ul', { 'class': 'gpc-tv-ch' }, ch.map(function(c) {
				const src = Array.isArray(c.sources) && c.sources.length ? _('from %s').format(c.sources.join(', ') + ((num(c.sources_total) || 0) > c.sources.length ? ' …' : '')) : null;
				const since = (now != null && num(c.since_s) != null) ? agoWords(now - num(c.since_s)) : null;
				return E('li', {}, [ gpon.icon('tv', 16), E('strong', {}, [ String(c.group) ]),
					src ? E('span', { 'class': 'gpa-muted' }, [ '· ', src ]) : '', since ? E('span', { 'class': 'gpa-muted' }, [ '· ', _('asked for %s').format(since) ]) : '' ]);
			})));
		/* the module's measurement, said so */
		if (num(tr.rx_kbps) != null)
			kids.push(P(_('Measured by the module: %s of TV arrives on the fibre (the channels every subscriber on it watches), %d packets a second go to the router.')
				.format(tvRate(tr.rx_kbps), num(tr.to_router_pps) || 0), 'gpa-muted gpa-small'));
		/* expert: the operator's whole set-up */
		if (this.expert) {
			const yes = function(b) { return b ? _('yes') : _('no'); };
			const rows = [
				[ _('Channel requests'), [ p.protocol, p.function ].filter(function(x) { return x; }).join(', ') ],
				[ _('Downstream, as the operator set it'), tvDownWords(p.down) ],
				[ _('Leave at once when the router leaves'), yes(p.immediate_leave) ],
				[ _('Channels outside the list'), (p.unauth_join === 'forward') ? _('passed to the operator') : (p.unauth_join ? _('dropped') : null) ],
				[ _('Query interval'), (num(p.query_interval_s) != null) ? _('%d s').format(num(p.query_interval_s)) : null ],
				[ _('Channel limit'), sub ? ((num(sub.max_groups) ? String(num(sub.max_groups)) : _('none')) + (sub.enforce ? ' · ' + _('enforced') : '')) : null ],
				[ _('Bandwidth limit'), sub ? (num(sub.max_bw) ? tvBytesRate(sub.max_bw) : _('none')) : null ]
			].filter(function(r) { return r[1] != null && r[1] !== ''; });
			const acl = Array.isArray(sv.acl) ? sv.acl : [], aclN = num(sv.acl_total) || acl.length;
			const box = [ E('table', { 'class': 'table gpc-tv-set' }, rows.map(function(r) {
				return E('tr', { 'class': 'tr' }, [ E('td', { 'class': 'td' }, [ r[0] ]), E('td', { 'class': 'td' }, [ r[1] ]) ]);
			})) ];
			if (aclN) {
				box.push(P(N_(aclN, 'The operator allows %d channel range:', 'The operator allows %d channel ranges:').format(aclN), 'gpa-small'));
				box.push(E('ul', { 'class': 'gpa-small gpc-tv-acl' }, acl.slice(0, 8).map(function(a) {
					const r = (a.first === a.last) ? String(a.first) : String(a.first) + ' – ' + String(a.last);
					const bits = [ r, (num(a.vid) ? _('VLAN %d').format(num(a.vid)) : null), (a.source ? _('from %s').format(a.source) : null),
						(num(a.imputed_bw) ? _('%s each').format(tvBytesRate(a.imputed_bw)) : null) ].filter(function(x) { return x; });
					return E('li', {}, [ bits.join(' · ') ]);
				}).concat((aclN > 8) ? [ E('li', { 'class': 'gpa-muted' }, [ _('… and %d more').format(aclN - 8) ]) ] : [])));
			}
			else
				box.push(P(_('The operator lists no channels: any channel the router asks for is passed on.'), 'gpa-small'));
			kids.push(gpon.details(_('As the operator set it up'), box, { open: !!this.open.tv_setup, key: 'tv_setup', onToggle: function(k, o) { self.open[k] = o; } }));
		}
		const stIc = E('span', { 'style': 'color:' + col + '; line-height:0' }, [ gpon.icon(st[0] === 'ok' ? 'check' : st[0] === 'warn' ? 'alert' : 'info', 16) ]);
		return E('div', { 'class': 'gpc-sec', 'data-sec': 'tv' }, [ gpon.details([ gpon.icon('tv', 18), _('TV'), E('span', { 'class': 'gpc-tv-st gpa-small' }, [ stIc, st[1] ]) ], kids,
			{ open: !!this.open.tv, key: 'tv', onToggle: function(k, o) { self.open[k] = o; } }) ]);
	},

	/* the TV lane on the diagram opens the TV section */
	openTv: function() {
		this.open.tv = true;
		this.renderAll();
		const sec = this.root && this.root.querySelector('[data-sec="tv"]');
		if (sec && sec.scrollIntoView)
			ppt.reveal(sec, { behavior: 'smooth', block: 'start' });
	},

	/* ---------------------------------------------------------------- speeds and priorities (QoS) */
	/* TASKS #738: what the OLT asked and how the module answered (omcid's ledger, STATUS_SCHEMA §42) — Expert mode; a table whose
	   rows come refusals first, each answer said in words with its reason, what the OLT did after a refusal, and what the OLT checks */
	renderAsked: function() {
		const self = this, d = this.asked, a = d && d.olt_asked;
		if (!a || !Array.isArray(a.asked) || !a.asked.length)
			return E('div');
		const now = num(d.now_s) != null ? num(d.now_s) : num(d.uptime_s);
		const t = a.totals || {};
		const chip = function(cls, n, txt) { return num(n) > 0 ? E('span', { 'class': 'gpc-oa-n ' + cls }, [ txt.format(num(n)) ]) : ''; };
		const sum = E('span', { 'class': 'gpc-oa-sum' }, [
			E('span', { 'class': 'gpc-oa-n' }, [ N_(num(a.requests) || 0, '%d request', '%d requests').format(num(a.requests) || 0) ]),
			chip('err', t.refused, _('%d refused')), chip('warn', t.agent, _('%d by an agent')),
			chip('info', t.kept, _('%d kept')), chip('info', t.as_oem, _('%d as the operator\'s device')) ]);
		const rows = a.asked.slice().sort(function(x, y) {
			return ((ASK_ORDER[x.answer] != null ? ASK_ORDER[x.answer] : 5) - (ASK_ORDER[y.answer] != null ? ASK_ORDER[y.answer] : 5)) ||
				((num(y.n) || 0) - (num(x.n) || 0));
		});
		const tbl = E('div', { 'class': 'gpc-oa-t', 'data-f': this.askFilter || 'all' }, [
			E('div', { 'class': 'h' }, [ _('Item', 'an OMCI managed entity') ]), E('div', { 'class': 'h' }, [ _('Request') ]),
			E('div', { 'class': 'h' }, [ _('Answer') ]), E('div', { 'class': 'h num' }, [ _('Times') ]), E('div', { 'class': 'h num' }, [ _('Last') ]) ]);
		rows.forEach(function(r) {
			const ans = askAnswer(r), inst = Array.isArray(r.instances) ? r.instances : [];
			const name = r.name || _('item %d').format(num(r['class']));
			const ent = E('div', { 'class': 'ent', 'data-a': r.answer }, [ inst.length ? gpon.mibLink(num(r['class']), inst[0], name) : name ].concat(
				r.name ? [ ' ', E('span', { 'class': 'cls' }, [ '%d'.format(num(r['class'])) ]) ] : []));
			const why = (r.answer === 'refused') ? [ E('span', { 'class': 'gpc-oa-w' }, [ ans[2] + (num(r.result) ? ' (%d)'.format(num(r.result)) : '') ]),
				askAfter(r.after) ? E('span', { 'class': 'gpc-oa-w gpa-muted' }, [ askAfter(r.after) ]) : '' ] : [];
			/* W1234 (W1225 §3.8): a request the module refused or kept without effect -> GPON › ONT Profile with an answer for it,
			 * class and action filled in (#add=answer:CLASS.ACTION); the answer is chosen there — by a fact the profile holds, else by
			 * the owner. Only for the requests an answer row can name (the row grammar's actions) */
			if ((r.answer === 'refused' || r.answer === 'kept') && gpon.rowWords('answer').indexOf(String(r.action)) >= 0 && num(r['class']) != null)
				why.push(E('a', { 'class': 'gpc-oa-w', 'href': L.url('admin/gpon/profile') + '#add=answer:' + num(r['class']) + '.' + String(r.action) },
					[ _('Add an answer') ]));
			const ago = (now != null && num(r.last_s) != null) ? agoWords(now - num(r.last_s)) : null;
			tbl.appendChild(ent);
			tbl.appendChild(E('div', { 'data-a': r.answer, 'data-l': _('Request') }, [ askAction(r.action) ]));
			tbl.appendChild(E('div', { 'data-a': r.answer }, [ E('span', { 'class': 'gpc-oa-b ' + ans[0], 'title': ans[2] }, [ ans[1] ]) ].concat(why)));
			tbl.appendChild(E('div', { 'class': 'num', 'data-a': r.answer, 'data-l': _('Times'), 'title': inst.length > 1 ? N_(inst.length, 'on %d item', 'on %d items').format(inst.length) +
				(r.instances_more ? '+' : '') : '' }, [ '%d'.format(num(r.n) || 0) ]));
			tbl.appendChild(E('div', { 'class': 'num gpa-muted', 'data-a': r.answer, 'data-l': _('Last') }, [ ago || '—' ]));
		});
		const btns = [ [ 'all', _('All') ], [ 'refused', _('Refused') ], [ 'agent', _('By an agent') ], [ 'kept', _('Kept') ],
			[ 'as_oem', _('As the operator\'s device') ], [ 'carried_out', _('Carried out') ] ].filter(function(b) {
			return b[0] === 'all' || num(t[b[0]]) > 0;
		});
		const bar = E('div', { 'class': 'gpc-oa-f', 'role': 'group', 'aria-label': _('Show') }, btns.map(function(b) {
			return E('button', { 'type': 'button', 'aria-pressed': String((self.askFilter || 'all') === b[0]), 'click': function(ev) {
				self.askFilter = b[0];
				tbl.setAttribute('data-f', b[0]);
				bar.querySelectorAll('button').forEach(function(x) { x.setAttribute('aria-pressed', String(x === ev.currentTarget)); });
			} }, [ b[1] ]);
		}));
		const kids = [ P(_('Every request the OLT has sent since the GPON service started, and how the module answered it. Answers kept, or given as the operator\'s ONT gives them, are deliberate, not faults.'), 'gpa-small gpa-muted'),
			bar, tbl ];
		/* what the OLT checks: per item, the settings it reads and writes and the tests it runs (numbers: the MIB page names them) */
		const ex = Array.isArray(a.expects) ? a.expects.filter(function(c) {
			return Object.keys(c.read || {}).length || Object.keys(c.written || {}).length || num(c.tests) > 0;
		}) : [];
		if (ex.length) {
			const keys = function(m) { return Object.keys(m || {}).map(Number).sort(function(x, y) { return x - y; }).join(', ') || '—'; };
			const x = E('div', { 'class': 'gpc-oa-x' }, [ E('div', { 'class': 'h' }, [ _('Item', 'an OMCI managed entity') ]),
				E('div', { 'class': 'h' }, [ _('Settings it reads') ]), E('div', { 'class': 'h' }, [ _('Settings it writes') ]), E('div', { 'class': 'h' }, [ _('Tests') ]) ]);
			ex.forEach(function(c) {
				const sel = Array.isArray(c.test_select) ? c.test_select.map(function(v) { return num(v) === 7 ? _('self test') : '%d'.format(num(v)); }) : [];
				x.appendChild(E('div', { 'class': 'ent' }, [ c.name || _('item %d').format(num(c['class'])) ].concat(
					c.name ? [ ' ', E('span', { 'class': 'cls' }, [ '%d'.format(num(c['class'])) ]) ] : [])));
				x.appendChild(E('div', { 'data-l': _('Settings it reads') }, [ keys(c.read) ]));
				x.appendChild(E('div', { 'data-l': _('Settings it writes') }, [ keys(c.written) ]));
				x.appendChild(E('div', { 'data-l': _('Tests') }, [ num(c.tests) > 0 ? N_(num(c.tests), '%d test', '%d tests').format(num(c.tests)) + (sel.length ? ' (' + sel.join(', ') + ')' : '') : '—' ]));
			});
			kids.push(gpon.details([ _('What the OLT checks') ], [ P(_('Per item, the settings the OLT reads and writes (numbered as on the MIB page) and the tests it runs.'), 'gpa-small gpa-muted'), x ],
				{ open: !!self.open.asked_x, key: 'asked_x', onToggle: L.bind(self.toggled, self) }));
		}
		return E('div', { 'class': 'gpc-sec', 'data-sec': 'asked' }, [ gpon.details([ gpon.icon('talk', 18), _('What the OLT asked'), sum ], kids,
			{ open: !!this.open.asked, key: 'asked', onToggle: L.bind(this.toggled, this) }) ]);
	},

	renderQos: function() {
		const self = this;
		this.qosPanel.update(this.map, this.hw, { onuId: this.onuId(), peaks: this.P ? this.P.peaks() : null });
		if (this.open.qos)
			this.readHw();
		return E('div', { 'class': 'gpc-sec', 'data-sec': 'qos' }, [ gpon.details([ gpon.icon('sliders', 18), _('Speeds and priorities (QoS)') ], [ this.qosPanel.node ],
			{ open: !!this.open.qos, key: 'qos', onToggle: function(k, o) { self.open[k] = o; if (o) self.readHw(); } }) ]);
	},

	/* the chip's side, on demand: when the QoS box is open, at most every 30 s */
	readHw: function() {
		const self = this;
		if (this.hwBusy || (this.hwAt && Date.now() - this.hwAt < 30000))
			return;
		this.hwBusy = true;
		L.resolveDefault(ppq.callHw(), { error: 'rpc' }).then(function(h) {
			self.hwBusy = false;
			self.hwAt = Date.now();
			self.hw = h || { error: 'rpc' };
			self.qosPanel.update(self.map, self.hw, { onuId: self.onuId(), peaks: self.P ? self.P.peaks() : null });
		});
	},

	/* ---------------------------------------------------------------- for experts */
	renderExperts: function() {
		const d = this.doc || {}, m = (this.map && !this.map.error) ? this.map : null, kids = [];
		const kv = function(rows) {
			return E('table', { 'class': 'gpc-kv' }, rows.filter(function(r) { return r[1] != null && r[1] !== ''; }).map(function(r) {
				return E('tr', {}, [ E('td', {}, [ r[0] ]), E('td', { 'class': r[2] ? 'gpc-mono' : '' }, [ String(r[1]) ]) ]);
			}));
		};
		const join = function(a) { return a.reduce(function(acc, x) { if (acc.length) acc.push(' · '); acc.push(x); return acc; }, []); };
		const olt = (this.ok() && d.olt) || null;
		kids.push(E('h4', {}, [ _('The OLT') ]));
		kids.push(olt ? kv([ [ _('Brand'), oltName(olt) ], [ _('Vendor id'), olt.vendor_id, true ], [ _('Model'), olt.equipment_id, true ],
			[ _('Version'), olt.version, true ] ]) : P(_('Not identified yet.'), 'gpa-muted'));
		/* what the module tells the OLT about itself: the MIB holds it (ONU-G, ONU2-G, the software images) */
		kids.push(E('p', { 'class': 'gpc-mib' }, join([ gpon.mibLink(256, 0, _('This module\'s identity (ONU-G)')),
			gpon.mibLink(257, 0, _('ONU2-G')), gpon.mibLink(7, 0, _('Software image 0')), gpon.mibLink(7, 1, _('Software image 1')) ])));
		/* the Service Map, decoded: per service its bridge, GEM ports (T-CONT, p-bits, queue, rates) and VLAN rows */
		const vidText = function(v) { const k = gsvg.vidKey(v); return (k == null) ? '-' : (k === 'u' || k === 'p' || k === 'any') ? gsvg.vlanText([ k ]) : k; };
		const rate = function(r) { return (r && (r.cir != null || r.pir != null)) ? 'CIR %s · PIR %s'.format(r.cir != null ? r.cir : '-', r.pir != null ? r.pir : '-') : null; };
		if (m && Array.isArray(m.services) && m.services.length) {
			kids.push(E('h4', {}, [ _('Services, decoded') ]));
			const titles = gsvg.serviceLanes(m).titles;
			m.services.forEach(function(sv) {
				const gp = Array.isArray(sv.gem_ports) ? sv.gem_ports : [];
				const rows = function(list, a, b) {
					return (Array.isArray(list) && list.length) ? list.map(function(r) { return vidText(r[a]) + ' → ' + vidText(r[b]) + (r.pcp != null ? ' (p-bit %d)'.format(r.pcp) : '')
						+ (r.ethertype ? ' [%s]'.format(r.ethertype) : ''); }).join(', ') : null;
				};
				kids.push(E('h5', {}, [ titles[sv.id] || String(sv.id) ]));
				kids.push(kv([ [ _('Service id'), sv.id, true ], [ _('Kind'), sv.role, true ], [ _('Bridge'), sv.bridge, true ],
					[ _('Upstream VLAN (router → OLT)'), rows(sv.us, 'router_vid', 'olt_vid'), true ],
					[ _('Downstream VLAN (OLT → router)'), rows(sv.ds, 'olt_vid', 'router_vid'), true ],
					[ _('Delivery'), sv.delivered + (sv.why ? ' — ' + sv.why : ''), true ],
					/* TASKS #727: a multicast service's frames toward the router (services[].traffic; delivered is the structure's) */
					[ _('Multicast frames to the router'), (sv.mc && sv.traffic && typeof sv.traffic === 'object')
						? '%s · passed %s · arrived %s · channels %s'.format(sv.traffic.state, sv.traffic.forwarded != null ? sv.traffic.forwarded : '-',
							sv.traffic.arrived != null ? sv.traffic.arrived : '-', sv.traffic.channels != null ? sv.traffic.channels : '-')
							+ (sv.traffic.reason ? ' (%s)'.format(sv.traffic.reason) : '') : null, true ],
					/* W1180 (TASKS #754): a unicast service placed nowhere (absent_uni) — the frames on its GEM ports (services[].traffic) */
					[ _('Frames on its GEM ports'), (!sv.mc && sv.traffic && typeof sv.traffic === 'object')
						? '%s · arrived %s · sent %s'.format(sv.traffic.state, sv.traffic.arrived != null ? sv.traffic.arrived : '-',
							sv.traffic.sent != null ? sv.traffic.sent : '-') + (sv.traffic.reason ? ' (%s)'.format(sv.traffic.reason) : '') : null, true ],
					[ _('GEM ports'), gp.length ? gp.map(function(g) {
						return [ 'GEM %d'.format(g.id), g.direction, g.tcont ? 'T-CONT 0x%04x alloc %s'.format(g.tcont.inst, g.tcont.alloc_id != null ? g.tcont.alloc_id : '-') : null,
							Array.isArray(g.pbits) && g.pbits.length ? 'p-bits %s'.format(g.pbits.join(',')) : null,
							g.queue ? 'queue 0x%04x %s prio %s w %s'.format(g.queue.inst, g.queue.policy || '', g.queue.priority, g.queue.weight) : null,
							rate(g.rate_up) ? 'up ' + rate(g.rate_up) : null, rate(g.rate_down) ? 'down ' + rate(g.rate_down) : null
						].filter(function(x) { return x; }).join(' · ');
					}).join('\n') : (Array.isArray(sv.gems) && sv.gems.length ? sv.gems.join(', ') : null), true ] ]));
				/* TASKS #520: the service's managed entities in GPON → MIB */
				const ml = gp.filter(function(g) { return g.ctp != null; }).map(function(g) { return gpon.mibLink(268, g.ctp, _('GEM port %d in the MIB').format(g.id)); });
				if (sv.ani && sv.ani.me47 != null)
					ml.push(gpon.mibLink(47, sv.ani.me47, _('its bridge port in the MIB')));
				if (ml.length)
					kids.push(E('p', { 'class': 'gpc-mib' }, join(ml)));
			});
			if (Array.isArray(m.tconts) && m.tconts.length)
				kids.push(kv([ [ _('T-CONTs no service uses'), m.tconts.map(function(t) { return 'T-CONT 0x%04x alloc %s'.format(t.inst, t.alloc_id != null ? t.alloc_id : '-'); }).join(', '), true ] ]));
			if (m.lan)
				kids.push(kv([ [ _('Router side (bridge / bridge port)'), '%s / %s (%s)'.format(m.lan.bridge, m.lan.port, m.lan.rule || '-'), true ] ]));
		}
		if (m && Array.isArray(m.conflicts) && m.conflicts.length)
			kids.push(E('ul', { 'class': 'gpc-mono gpa-small' }, m.conflicts.map(function(c) { return E('li', {}, [ (c.rule ? c.rule + ': ' : '') + String(c.text || '') ]); })));
		if (this.doc && this.doc.error)
			kids.push(P(_('Assistant: %s (%s)').format(this.doc.error, this.doc.what || '?'), 'gpa-small gpa-muted gpc-mono'));
		if (this.map && this.map.error)
			kids.push(P(_('Service Map: %s (%s)').format(this.map.error, this.map.what || '?'), 'gpa-small gpa-muted gpc-mono'));

		/* TASKS #741 (the user, 2026-11-07): no download here — the PON Logger's report carries the assistant's document and the
		   Service Map, and the agent API serves both (one way); the raw findings list went with it (the cards above read them) */
		if (this.ok())
			kids.push(E('div', { 'class': 'gpc-guard' }, [ E('h4', {}, [ _('Firmware protection') ]), this.guardState() ]));
		return E('div', { 'class': 'gpc-sec', 'data-sec': 'experts' }, [ gpon.details([ gpon.icon('wrench', 18), _('For experts') ], kids,
			{ open: !!this.open.experts, key: 'experts', onToggle: L.bind(this.toggled, this) }) ]);
	},

	/* ---------------------------------------------------------------- page */
	renderAll: function() {
		this.mounts = [];
		const d = this.doc || {};
		const kids = [ this.renderHero() ];
		if (this.ok() && d.stale)
			kids.push(E('div', { 'class': 'gpc-updated' }, [ gpon.icon('clock', 14), _('The assistant did not answer the last check; this is its previous result.') ]));
		kids.push(this.renderJourney(), this.renderRemoteControl(), this.renderProviderFirmware(), this.renderProtection(), this.renderServices(),
			this.renderRouterAdvice(), this.renderTv(), this.renderFindings(), this.renderEarlier(), this.renderRescue());
		/* TASKS #518: the T-CONT / GEM / queue detail (QoS) and the raw OMCI disclosure ("For experts") are expert mode's */
		if (this.expert)
			kids.push(this.renderAsked(), this.renderQos(), this.renderExperts());
		else
			kids.push(E('p', { 'class': 'gpa-small gpa-muted gpc-more' }, [ _('Expert mode adds the speeds and priorities (QoS) and the details for experts to this page.'), ' ',
				E('a', { 'href': L.url('admin/gpon/config_onu') }, [ _('Open the switch ›') ]) ]));
		/* TASKS #765 / W1410: the reader stays where he was — ppt.content() holds him once the diagrams are drawn too (gsvg.mount
		 * reads its box after the swap, in this same task: until then the page is short and the browser clamps its scroll) */
		ppt.content(this.root, kids);
		this.mounts.forEach(function(x) { gsvg.mount(x[0], x[1]); });
		if (this.P) {
			this.liveSubscribe();
			this.liveUpdate(false);
		}
	},

	refresh: function(force) {
		const self = this;
		return Promise.all([ L.resolveDefault(callAssist(!!force), { error: 'failed' }), L.resolveDefault(gpon.callServices(), { error: 'failed' }),
			L.resolveDefault(callOltReq(), null), gpon.profileGet(self.pg), L.resolveDefault(callTv(), null),
			self.expert ? L.resolveDefault(gpon.callOltAsked(), null) : null, L.resolveDefault(callRescue(false), null) ]).then(function(r) {
			/* profile_get (W1189): the persona omcid answers the OLT as — what this page draws of it; the page's held answer goes with
			 * the ask, and an unchanged document comes back as that same answer, unread (gpon.profileGet) */
			self.pg = r[3];
			const key = JSON.stringify([ assistKey(r[0]), r[1], r[2], (r[3] && r[3].persona) || null, tvKey(r[4]), askKey(r[5]), rescueKey(r[6]) ]);
			if (!force && key === self.key)
				return;
			self.key = key;
			self.doc = r[0];
			self.map = r[1];
			self.oltreq = r[2];
			self.persona = (r[3] && r[3].persona) || null;
			self.tv = r[4];
			self.asked = r[5];
			self.rescue = r[6];
			self.renderAll();
		});
	},

	render: function(data) {
		injectStyle();
		this.doc = data[0];
		this.map = data[1];
		this.expert = data[2] === true;
		this.oltreq = data[3];
		this.pg = data[5];
		this.persona = (data[5] && data[5].persona) || null;
		this.tv = data[7];
		this.asked = data[8];
		this.rescue = data[9];
		this.uciOk = data[6] === true;   /* TASKS #717: the delivery choices read and stage gpon.onu uvlan / tvlan */
		this.key = JSON.stringify([ assistKey(data[0]), data[1], data[3], this.persona, tvKey(data[7]), askKey(data[8]), rescueKey(data[9]) ]);
		this.open = {};
		this.sel = null;
		this.hw = null;
		this.qosPanel = ppq.panel();
		this.P = live.page();
		this.liveOff = null;
		this.liveKey = null;
		this.root = E('div', { 'class': 'gpc-page' });
		/* a diagram that redraws itself (its box changed width) starts from its spec: the live rates this page painted on its
		 * lanes are painted again at once from the newest sample (gsvg.mount's 'gsvg:drawn'; TASKS #839) */
		this.root.addEventListener('gsvg:drawn', L.bind(function() {
			if (this.P)
				this.liveUpdate(false);
		}, this));
		const page = E('div', {}, [
			E('h2', {}, [ _('Connection') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ _('The state of the fibre link, step by step, and what to do when something is wrong.') ]),
			this.root
		]);
		this.renderAll();
		poll.add(L.bind(this.refresh, this, false), 10);
		return page;
	},

	/* TASKS #717 (D39): the delivery choices are settings — LuCI's own Save / Save & Apply use what the Change… dialogs staged (the
	 * default handlers: no form map here, so Save keeps the staged changes and Save & Apply applies them); Reset drops them */
	handleReset: function() {
		return ui.changes.revert();
	}
});
