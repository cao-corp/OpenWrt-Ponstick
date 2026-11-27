'use strict';
'require view';
'require form';
'require uci';
'require ui';
'require fs';
'require network';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_models as ppm';

/*
 * GPON ONU configuration — the stock2 donor's page (www/luci-static/resources/view/gpon/config_onu.js),
 * same UCI keys (/etc/config/gpon, section 'onu'), same URL, rewritten for correctness:
 *  · every field validated — by the module's own rules (gpon.vKey: its option registry's forms, luci.gpon key_forms; W1025);
 *  · the OMCID log level gets its missing value field (stock2's flag depended on itself);
 *  · the multicast-translation datatype no longer carries a stray '.' that disabled validation;
 *  · PLOAM / LOID passwords are plain text (stock2 masked them; D12 amended 2026-10-01: a page hides nothing, TASKS #521);
 *  · the PLOAM password has a Text / Hex format (OURS, gpon.onu.ploam_password_fmt, 2026-10-06): the ONU sends exactly 10 bytes,
 *    text = up to 10 printable characters padded with 0x00 (space and symbols allowed: omci-utils-ng's config_onu passes the value
 *    as one argv word), hex = all 10 bytes as 20 digits (a 0x00 inside included); the bytes are shown under the field as typed.
 *    The rules are gpon.js PLOAM-PURE = config_onu's co_pure.c, one vector file (IMPL_CONFIG_ONU.md §3 F6);
 *  · stock2's "Switch active partition" button is not here: which firmware starts is chosen on GPON › Flash (TASKS #671 — one place);
 *  · disable_rx_los_status keeps our #369 semantics ("LAN always enabled", applied without reboot);
 *  · o1_watchdog (OURS, W446, user decision 2026-09-24) switches the driver's "stuck in O1" reboot on/off —
 *    stock arms it unconditionally on calibrated units; ours defaults OFF (DEVIATIONS §G);
 *  · lan_watchdog (OURS, W448, user decision 2026-09-24) decides whether the driver's LAN traffic watchdog
 *    reboots cleanly or only logs — stock's driver hangs until the hardware watchdog resets it; ours defaults
 *    to logging only (DEVIATIONS §G);
 *  · fifo_overflow_action (OURS, TASKS #465 user decision Q7, W518): what omci-utils-ng's image monitor does when an event
 *    reader of the ONU driver stops reading (> 25 new "FIFO[device] overflow" lines) — restart omcid (default), reboot
 *    (stock) or log; IMPL_MONITOR.md §12;
 *  · every field carries a tooltip (four languages through the gpon catalogue);
 *  · only omci-utils-ng's programs ship (config_onu, monitor, sfp_i2c, and since TASKS #375 omcid itself, lib_hook's code
 *    inside it): every text describes THEM
 *    (#531, user 2026-10-03 — the two-tool-set notes, the stock-monitor comparisons and the older-backend branches are gone),
 *    and the options only the stock helpers read went with them (hook_debug, the stock lib_hook.so's hex log). los_restore,
 *    los_restore_window, cop_reboot and sfp_eeprom.default.allow_host_boot_env are omci-utils-ng's (W501);
 *  · the software version and the OMCC version are plain fields (#531): an empty field sends omcid's own. A typed software
 *    version always applies (W1189: the old switch beside it is gone; the upgrade's migration removed it).
 *    "Restore Original OMCID" is gone — it undid a binary patch only older firmware made;
 *  · WHAT THE OLT SEES (W1206, the orchestrator's design of the r681 identity pages; W1189 §1.3 / §1.5 / §1.8): the tab "What the
 *    OLT sees" (was "Identity") holds every value the OLT reads from the module, ONE home each: a summary card (luci.gpon
 *    profile_get = omcid.json persona, version 2: the base's label, how it was chosen, its evidence and lines; an open trial of
 *    an imported profile from omci.agent page's open experiment), "The operator's ONT model" (gpon.onu.persona: a picker
 *    button opening THE model chooser, tools/pp_models.js — W1229, W1225 §2: search, a maker filter, Suggested first, a row per
 *    model with its versions; the library, profile_library = omcid's library.json + the knowledge base's `makers`, is fetched
 *    when the chooser opens, not at page load; a change of model offers to remove the changes stored for the old one — staged in
 *    LuCI's uci, sent by the form's Save), the label fields (vendor_id, equipment_id, ont_version, omcid_version, omcid_version2:
 *    each empty field's placeholder says the base's own value and where it comes from — R3: an empty label option presents the
 *    base's sample; picking a model changes only those placeholders, never a stored value) and in Simple mode the one shape
 *    question (uni_type: a fibre box with a separate router / a router with the fibre box built in; a read-only line when the
 *    base decides the shape: the Connection type tab is gone). W1234 (W1228 decision 6): the changes to the profile — the model
 *    values, the port options, the answer rule, quirks and row lists, Dying Gasp, the compatibility switches — and Share
 *    (export, import as a trial, keep, the local profiles) are on GPON › ONT Profile (view/gpon/profile.js), the ONE editor of
 *    them; the summary card lists every one of them that is stored, in both modes (Expert: with a link to that page). A shape
 *    value equal to the base's is never stored (rmempty with the base's value as the default: a stored pptp would override a
 *    VEIP device). The vendor
 *    ID, equipment ID and ONT version are exactly what the OLT receives (D17, TASKS #462: there is no "Custom ONT Identity"
 *    switch); since #621 Step 3 (D37) omcid reads them from UCI itself; config_onu still keeps the vendor / equipment ID in the
 *    emulated EEPROM, the flash-surviving anchor (#559). Under each label field: what omcid presents NOW (luci.gpon identity).
 *  · the VLAN tab is "Delivery": what the ROUTER receives (uvlan, tvlan, mgmt_vlan, their status rows, the TV line); uni_type and
 *    veip_layout moved to What the OLT sees.
 *  · what Save & Apply does, per option (TASKS #465, W519, user decisions Q1-Q7 2026-09-25): the backend DECLARES it
 *    (`config_onu apply_rules` through luci.gpon apply_caps; the interface is REBOOT_ON_CONFIG_REPORT.md §6), each text
 *    says it (at once / the ONU re-registers — omcid's in-process re-registration since TASKS #620, the process keeps
 *    running / at the next boot), and when a Save & Apply will re-register the ONU the page lists the options that cause it
 *    in a notice above the form, kept current while the fields change (gpon.applyNoticeWatch; D39, W816: LuCI's own Save /
 *    Save & Apply — the W519 pre-save dialog is gone). Without a declaration (an older config_onu) the texts stay the ones true for
 *    that backend; a declared effect this page does not know says nothing (gpon.applyText). GPON SN and PLOAM password keep
 *    "reboot to register" until the in-process re-registration is confirmed on fibre (Q3; LUCI_OPTIONS_AUDIT §5). "Re-register
 *    Now" (TASKS #620; was "Restart omcid now") asks omcid for a re-registration with the saved settings; the partition switch
 *    offers "Reboot now".
 *  · every reboot / restart text says what the code does (W618, 2026-09-27; port_scoping/scripts/luci_apply_check.py
 *    texts half T1-T5 pins it against `config_onu apply_rules` and cmd_reload): the header says Save & Apply never
 *    reboots except "Reboot Once"; GPON SN / PLOAM password say the user reboots; "Reboot Once" says it needs a delay;
 *    the two "reboot loop" warnings say what really happens (no service; a reboot only through an Automatic
 *    Maintenance option).
 *  · the hidden settings (TASKS #486 P6; ISP_COMPAT_REPORT.md K11, K27, K48, K51): failsafe_delay and omci_record (the OMCI
 *    recording) on Advanced — config_onu declares failsafe_delay next_boot, omci_record live (TASKS #620); pon_slot, ip_hosts
 *    (W866), veip_layout (TASKS #517) and omci_iop_mask (six switches, W1231 C1) are GPON › ONT Profile's (W1234).
 *  · Simple / Expert mode (OURS, TASKS #518, user decision 2026-10-01; port_scoping/LUCI_SIMPLE_EXPERT_SPEC_2026-10-01.md): the
 *    switch at the top (gpon.ui.expert, written at once by luci.gpon ui_mode_set — no Save & Apply, no omcid restart; the page
 *    reloads). Expert = every tab (and the ONT Profile page in the menu). Simple = three tabs: Authentication, What the OLT sees
 *    (W1206: the shape question replaced the Connection type tab) and "Set on this unit", which holds every other option of this
 *    page whose stored value is not its default
 *    (ONU_MODE below, the ONE table of placements and defaults). ⚠ The data model does not change with the mode: EVERY option is still created and rendered,
 *    with its depends, validation and write — the hidden ones in a pane that is taken out of the tab group and not displayed
 *    (simpleHide). An option that is not rendered at all would be "inactive" to LuCI's form, and Save would DELETE it
 *    (form.js AbstractValue.parse: inactive and not retain → remove); one that is not created would break the depends of the
 *    options shown (isDependencySatisfied reads a missing option as unset). So Save & Apply writes the same thing in both modes.
 *  · THE ROUTE STRIP (W1227, W1229) above the tab menu: the operator, the fibre, Authentication, the nameplate the module carries
 *    (What the OLT sees), the services on the cable (Delivery), the router; each stage's state from the documents the page
 *    reads (omcid_state's PLOAM state, profile_get, services) and a click opening its tab (Simple mode's Delivery: the
 *    Connection page). When the line is not complete at load (registering, or registered with no service — the page reloads
 *    right after a Save & Apply that registers again) it reads those three again at +3, +6, +12, +24 and +48 s and stops at the
 *    first complete answer (gpon.followUntil); otherwise no timer at all. Not a form option: Save sees nothing of it.
 * Save & Apply: /etc/config/gpon changes reach `config_onu reload` (config_onu's procd trigger — ONE transaction: persist, the
 * driver knobs incl. o1_watchdog / lan_watchdog / the pins, omcid's reload, the VLAN recipe request; TASKS #621 Step 4), and the
 * HUP of omci_ngd and the monitor. The boot-only options are read by `config_onu boot` (/etc/init.d/gpon, TASKS #657 step B).
 */

function T(o, text) { return gpon.tip(o, text); }


/* ONU-MODE BEGIN — TASKS #518: the ONE table of this page's options for Simple mode (luci_local_render.py, luci_ui_mode_check.py
 * and gpon_keys_check.py read this block as JSON).
 * Every option the page creates has a row (a missing row is a check failure, and the page shows such an option under "Set on
 * this unit"). simple: the Simple-mode tab (basic = Authentication, ident = What the OLT sees); without it the
 * option is EXPERT: in Simple mode it is shown under "Set on this unit" exactly when its stored value is not a default.
 * def: the stored values that are the default, null = absent (an empty string counts as absent). The default is the value the
 * package's /etc/config/gpon ships, or absent when it ships none — plus the stored forms the reader treats the same (a flag
 * stored '0'; omci_log_level '3', omcid's level; failsafe_delay '0', no wait; fifo_overflow_action 'restart', the monitor's own).
 * NOT absent for disable_rx_los_status (shipped '1'): absent lets RX_LOS through, so it is shown.
 * Not '0' for disable_sigstatus / enable_txstatus: both monitors read ANY value as on. Without def: absent only. A LIST option is at
 * its default exactly when it holds no item. (W1234: the model's values, the owner's rows and the compatibility switches left this
 * page for GPON › ONT Profile; in both modes the summary card lists every one of them that is stored — absent is the only
 * "unchanged", W1231 C4 — so none is invisible in Simple mode.)
 * uci: where the option lives when it is not gpon.onu. Buttons and notes (names starting with "_") have a row only when Simple
 * shows them; the others are hidden in Simple mode. */
const ONU_MODE = {
	"nSerial": { "simple": "basic" },
	"omci_loid": { "simple": "basic" },
	"omci_lpwd": { "simple": "basic" },
	"ploam_password_fmt": { "simple": "basic" },
	"ploam_password": { "simple": "basic" },
	"_persona_now": { "simple": "ident" },
	"persona": { "simple": "ident" },
	"vendor_id": { "simple": "ident" },
	"equipment_id": { "simple": "ident" },
	"ont_version": { "simple": "ident" },
	"omcid_version": { "simple": "ident" },
	"omcid_version2": { "simple": "ident" },
	"uni_type": { "simple": "ident" },
	"uvlan": {},
	"_uvlan_status": {},
	"_vlan_probe": {},
	"auto_vlan": {},
	"tvlan": {},
	"_tvlan_status": {},
	"mcast_vlan": {},
	"_mcast_status": {},
	"igmp_version": {},
	"mgmt_vlan": {},
	"mgmt_mac": {},
	"_mgmt_status": {},
	"host_vlans": {},
	"_host_vlans_status": {},
	"lct_vlan": {},
	"lct_vlan_mode": { "def": [ null, "extra" ] },
	"lct_vlan_proto": { "def": [ null, "dhcp" ] },
	"lct_vlan_ipaddr": {},
	"lct_vlan_gateway": {},
	"_lct_vlan_status": {},
	"vlandebug": { "def": [ null, "0" ] },
	"olt_fw_download": { "def": [ null, "pretend" ] },
	"olt_fw_guard": { "def": [ null, "1" ] },
	"disable_rx_los_status": { "def": [ "1" ] },
	"ignore_rx_loss": { "def": [ null, "0" ] },
	"sn_power_cycling": { "def": [ null, "0" ] },
	"lan_policer": { "def": [ "0", null ] },
	"lan_policer_cir": {},
	"lan_policer_cbs": {},
	"host_shaper": { "def": [ "0", null ] },
	"host_shaper_rate": {},
	"host_shaper_burst": {},
	"asc": { "def": [ null, "0" ] },
	"allow_host_boot_env": { "uci": "sfp_eeprom.default", "def": [ null, "0", "no", "off", "false" ] },
	"a0_vendor_name": { "uci": "sfp_eeprom.default" },
	"a0_vendor_oui": { "uci": "sfp_eeprom.default" },
	"a0_vendor_pn": { "uci": "sfp_eeprom.default" },
	"a0_vendor_rev": { "uci": "sfp_eeprom.default" },
	"a0_vendor_sn": { "uci": "sfp_eeprom.default" },
	"a0_date_code": { "uci": "sfp_eeprom.default" },
	"a0_br_nominal": { "uci": "sfp_eeprom.default" },
	"write_protect": { "uci": "sfp_eeprom.default", "def": [ null, "0" ] },
	"a0_source": { "uci": "sfp_eeprom.default", "def": [ null, "auto" ] },
	"omci_log_to_console": { "def": [ null, "0" ] },
	"omci_log_level": { "def": [ null, "3" ] },
	"failsafe_delay": { "def": [ null, "0" ] },
	"omci_record": { "def": [ null, "1" ] },
	"o1_watchdog": { "def": [ "0", null ] },
	"lan_watchdog": { "def": [ "0", null ] },
	"tryreboot": { "def": [ null, "0" ] },
	"totalrebootwait": {},
	"totalreboottry": {},
	"lct_restart_try": { "def": [ null, "0" ] },
	"total_lct_try": {},
	"total_lct_wait": {},
	"trackip1": {},
	"trackip2": {},
	"disable_sigstatus": {},
	"los_restore": { "def": [ null, "0" ] },
	"los_restore_window": { "def": [ null, "600" ] },
	"cop_reboot": { "def": [ null, "0" ] },
	"fifo_overflow_action": { "def": [ null, "restart" ] },
	"enable_txstatus": {},
	"rebootlog": { "def": [ null, "0" ] },
	"rebootdirect": { "def": [ null, "0" ] },
	"rebootwait": {}
};
/* ONU-MODE END */

/* is the stored value of option `name` one of its defaults (ONU_MODE[name].def; absent / '' = null)? A list value is a default
 * only while it is empty; false for an option without a row */
function onuDefault(name) {
	const r = ONU_MODE[name];
	if (!r)
		return false;
	const at = (r.uci || 'gpon.onu').split('.');
	const v = uci.get(at[0], at[1], name);
	if (Array.isArray(v))
		return v.length === 0;
	return (r.def || [ null ]).indexOf((v == null || v === '') ? null : String(v)) >= 0;
}

/* the Simple-mode tab of option `name`: its own (ONU_MODE simple), 'set' for an expert option that is not at its default, or
 * '_hidden' (notes and buttons without a row, and expert options at their default) */
function simpleTab(name) {
	const r = ONU_MODE[name];
	if (r && r.simple)
		return r.simple;
	if (String(name).charAt(0) === '_')
		return '_hidden';
	return onuDefault(name) ? '_hidden' : 'set';
}

/* Simple mode, after every render of the map (the first one and the one after each Save): the '_hidden' pane leaves the tab
 * group (its menu entry is removed; the pane moves into an undisplayed box INSIDE the map, so LuCI's form still finds,
 * validates and saves its fields), and a tab is active. */
function simpleHide(mapEl) {
	const pane = mapEl.querySelector('[data-tab="_hidden"][data-tab-title]');
	if (!pane)
		return;
	const group = pane.parentNode;
	const menu = group.previousElementSibling;
	const li = menu ? menu.querySelector('li[data-tab="_hidden"]') : null;
	if (li)
		li.remove();
	pane.removeAttribute('data-tab-title');
	pane.setAttribute('data-tab-active', 'false');
	const box = E('div', { 'class': 'gpon-simple-hidden', 'style': 'display:none', 'aria-hidden': 'true' });
	group.parentNode.insertBefore(box, group.nextSibling);
	box.appendChild(pane);
	if (menu && !menu.querySelector('li.cbi-tab')) {
		const first = Array.prototype.filter.call(menu.querySelectorAll('li[data-tab]'), function(l) { return l.style.display !== 'none'; })[0];
		if (first) {
			first.classList.add('cbi-tab');
			first.classList.remove('cbi-tab-disabled');
			group.querySelectorAll(':scope > [data-tab]').forEach(function(p) {
				p.setAttribute('data-tab-active', p.getAttribute('data-tab') === first.getAttribute('data-tab') ? 'true' : 'false');
			});
		}
	}
}

return view.extend({
	load: function() {
		const sfpJson = L.resolveDefault(fs.read('/var/run/omci-ng/sfp_i2c.json').then(JSON.parse), null);
		return Promise.all([
			uci.load('gpon'),
			L.resolveDefault(gpon.callIdentity(), {}),
			L.resolveDefault(gpon.callApplyCaps(), {}),
			sfpJson,                                                    /* IO4: what the router reads */
			L.resolveDefault(network.getNetwork('mgmt'), null),   /* #604: the managed mgmt interface, to show its live address */
			L.resolveDefault(gpon.callServices(), null),               /* W1010: whether each local VLAN setting is in force */
			gpon.loadKeyForms(),                                        /* W1025: the registry's forms every field validates by */
			L.resolveDefault(gpon.callProfileGet(), null),              /* W1189: what the OLT sees — omcid.json persona, version 2 */
			L.resolveDefault(gpon.callOmcidState(), null),              /* W1227: the PLOAM state (the route strip's Authentication) */
			L.resolveDefault(gpon.callAgentPage(), null),               /* W1206: an imported profile on trial (the journal's open one) */
			sfpJson.then(function(j) { return (j && j.sfp_i2c && Array.isArray(j.sfp_i2c.eeprom_addr)) ? null : gpon.stickId(); }),
			gpon.board(),
			L.resolveDefault(network.getNetwork('lct_vlan'), null),
			L.resolveDefault(network.getNetwork('lct'), null)
		]);
	},

	render: function(data) {
		const caps = data[2] || {};
		const eff = function(key, trigger) { return gpon.applyEffect(caps, key, trigger); };
		const restarts = function(key) { return eff(key) === 'reregister'; };   /* TASKS #620: omcid re-registers in-process */
		const omcidRunning = !!(caps.omcid && caps.omcid.running);
		/* #559: the serial the module presents (sfp_i2c.json identity.gpon_sn = the decoded A2 EEPROM — W922, TASKS #657 D2: a
		   view of gpon.onu.nSerial, and the boot's source only when neither the setting nor the U-Boot env's nSerial holds one).
		   Shown as the GPON SN field placeholder so the blank-by-design input reads "currently this, leave empty to keep", not
		   "unset". null when the module derives one from its MAC at boot (the onu step's last resort). */
		const effSerial = (data[3] && data[3].identity && data[3].identity.gpon_sn) || null;
		/* W1189 (§1.4 R3 / R4, §1.5), W1206: what the OLT sees — luci.gpon profile_get (omcid.json persona, version 2; null while
		 * omcid does not run: then no value says where it comes from), the journal's open experiment (an imported profile on
		 * trial). W1229: the library itself is not read here (the chooser fetches it when it opens) — what the tab needs at load
		 * is omcid's document: the base's label, its samples (presented[].base), identity_match, its own template (shape) */
		const pers = (data[7] && data[7].persona) || null;
		const persStack = (pers && pers.stack) || {};
		const persBase = (pers && pers.base) || {};
		const shape = (pers && pers.shape) || {};
		/* the base's label (else its name); the family (the stack) in owner-facing words */
		const persName = (pers && pers.name) ? String(pers.label || pers.name) : null;
		/* the devices the chooser handed back on this page (a model picked and not saved yet: its samples are the placeholders) */
		const picked = {};
		const presented = function(id) {
			return ((pers && Array.isArray(pers.presented)) ? pers.presented : []).filter(function(r) { return r && r.id === id; })[0] || null;
		};
		const unusedOpt = {};
		(Array.isArray(shape.unused) ? shape.unused : []).forEach(function(u) { if (u && u.uci) unusedOpt[u.uci] = true; });
		/* the shape question under a MIB template that sets the port type (omcid's shape.unused[]): read-only, and said why (under the
		 * base's own template the question is a read-only line naming the model, below) */
		const notUsed = function(o, opt) {
			if (!unusedOpt['gpon.onu.' + opt]) return;
			o.readonly = true;
			o.description = (o.description ? o.description + ' ' : '') + _('Not used now: the MIB template in force sets it.');
		};
		/* the options of the model, the family and the owner's changes (PROFILE_FIELDS' homes but the base: agent.uc PROFILE_RESET) —
		 * edited on GPON › ONT Profile (W1234); the card lists the stored ones, the chooser's "Remove the N changes" unsets them */
		const CHANGE_OPTS = [ 'omcc_version', 'tm_option', 'ident_pad', 'cp_hw_ver_sync', 'omci_iop_mask', 'mib_file', 'uni_type', 'veip_layout',
			'pon_slot', 'ip_hosts', 'persona_accept', 'persona_quirk', 'persona_class', 'persona_attr', 'persona_answer', 'persona_dying_gasp',
			'persona_stack', 'persona_fact' ];
		const storedOf = function(opt) {
			const v = uci.get('gpon', 'onu', opt);
			return Array.isArray(v) ? v.filter(function(x) { return x != null && x !== ''; }).map(String) : (v != null && v !== '') ? [ String(v) ] : [];
		};
		/* the chooser's removal: the stored change options. Simple mode's shape question stays (it is this tab's own field there) */
		const removable = function() { return CHANGE_OPTS.filter(function(k) { return !(k === 'uni_type' && !expert) && storedOf(k).length; }); };
		/* W1242 (W1241 S4): "Remove the N changes" is a pending intent of the model field, carried out by ITS parse (the form's Save,
		 * Save & Apply and the apply notice's dry run) — never written into LuCI's uci at the click, so Reset, which re-renders the
		 * field and clears the intent, discards it with the pick */
		let dropChanges = false;
		let m, s, o;

		/* W1010: what the Service Map says about each local VLAN setting — in force or not, and whether an operator service carries
		 * it. The words come from the structured fields (placed / carried), in the page's language; omcid's own sentence (`why`,
		 * English) is the hover detail. Only the icon is coloured: the text keeps the theme's colour (the contrast gate). */
		const svcMap = data[5];
		const svcLocal = (svcMap && !svcMap.error && svcMap.local) ? svcMap.local : null;
		const ICON_OF = { ok: [ 'check', 'var(--success-color-high,#2e7d32)' ], warn: [ 'alert', 'var(--warn-color-high,#ef6c00)' ],
			err: [ 'cross', 'var(--error-color-high,#c62828)' ], wait: [ 'clock', 'currentColor' ] };
		const stLine = function(kind, text, detail, lead) {
			const ic = ICON_OF[kind] || ICON_OF.wait;
			return E('div', { 'style': 'display:flex; gap:.45em; align-items:flex-start; margin:.15em 0', 'title': detail || '' }, [
				E('span', { 'style': 'color:' + ic[1] + '; flex:0 0 auto; line-height:0; padding-top:.15em' }, [ gpon.icon(ic[0], 16) ]),
				E('span', {}, lead ? [ E('strong', {}, [ lead ]), ' ', text ] : [ text ]) ]);
		};
		const placedLine = function(st, lead) {
			if (!st)
				return stLine('wait', _('Takes effect once the OLT has set up the services.'), null, lead);
			if (st.placed !== true)
				return /^waiting/.test(st.why || '') ? stLine('wait', _('Waiting for the OLT to set up the line.'), st.why, lead)
					: stLine('err', _('Not in force.'), st.why, lead);
			if (st.carried === 'yes')
				return stLine('ok', _('In force: an operator service carries it.'), st.why, lead);
			if (st.carried === 'no')
				return stLine('warn', _('In force, but no operator service carries this VLAN: its frames reach no service.'), st.why, lead);
			return stLine('ok', _('In force.'), st.why, lead);
		};
		const refusedLines = function(opt) {
			return ((svcLocal && Array.isArray(svcLocal.refused)) ? svcLocal.refused : []).filter(function(r) { return r && r.option === opt; })
				.map(function(r) { return stLine('err', _('Not used: "%s".').format(r.text || ''), r.why); });
		};
		const vidWord = function(v) { return (v === 'untagged' || v === 'u') ? _('untagged') : _('VLAN %d').format(+v); };

		/* disable_sigstatus / enable_txstatus: the monitor treats ANY value as on, '0' included (omci-utils-ng README §7), so
		   a '0' left by hand or by another UI must show as checked. Unchecked still deletes. */
		const anyValue = function(section_id) {
			const v = uci.get('gpon', section_id, this.option);
			return (v != null && v !== '') ? '1' : '0';
		};

		/* r659 nosy pass: Simple mode has no Automatic Maintenance tab, so its description does not point there */
		m = new form.Map('gpon', _('GPON ONU Configuration'), gpon.isExpert()
			? _('Identity, VLAN and interoperability settings for the OLT. "Save & Apply" does not reboot the module; only "Reboot Once" (Automatic Maintenance tab) does. Each setting\'s description says when a change takes effect: at once, when Save & Apply makes the ONU register with the OLT again (a note above the form says so before saving), or only after a manual reboot.')
			: _('What the operator needs to let this module connect. "Save & Apply" does not reboot the module. Each setting says when a change takes effect.'));
		m.chain('sfp_eeprom');   /* allow_host_boot_env (Advanced tab) is sfp_eeprom.default, not gpon.onu */
		this.map = m;

		/* TASKS #518: the mode switch above the tabs, and in Simple mode the hidden pane taken out — after EVERY render of the
		   map (Save re-renders it, form.js Map.save → renderContents) */
		const expert = gpon.isExpert();
		const rc = m.renderContents;
		/* D39 (W816): what Save & Apply will do — a re-registration, a "Reboot Once" reboot — said above the form while the
		   fields change (the W519 pre-save dialog is gone; LuCI's own footer and apply path save the page) */
		const effects = E('div', { 'class': 'gpon-apply-notice', 'aria-live': 'polite' });
		let redraw = null;
		/* W1227: the route strip — created once, put back after each re-render (as the notice); its stages open LuCI's own tabs */
		let mapEl = null, tabbed = false;
		const strip = gpon.route({ simple: !expert, onStage: function(id) { if (mapEl) gpon.openTab(mapEl, id); } });
		m.renderContents = function() {
			return rc.apply(this, arguments).then(function(el) {
				if (!expert)
					simpleHide(el);
				const descr = el.querySelector(':scope > .cbi-map-descr');
				const sw = gpon.modeSwitch(expert, function() { return !!el.querySelector('[data-changed="true"]'); });
				el.insertBefore(sw, descr ? descr.nextSibling : el.firstChild);
				el.insertBefore(strip.node, sw.nextSibling);
				el.insertBefore(effects, strip.node.nextSibling);
				mapEl = el;
				if (!tabbed) {
					tabbed = true;
					strip.current(gpon.onTab(el, function(name) { strip.current(name); }));
				}
				else {
					const li = el.querySelector('.cbi-tabmenu > li.cbi-tab[data-tab]');
					strip.current(li ? li.getAttribute('data-tab') : null);
				}
				if (redraw)
					redraw();
				else
					redraw = gpon.applyNoticeWatch(m, caps, el, effects);
				return el;
			});
		};

		s = m.section(form.NamedSection, 'onu', 'gpon');
		s.anonymous = true;
		s.addremove = false;

		/* W1206 §1: "What the OLT sees" (was "Identity") — every value the OLT reads, in both modes; its description is the tab's one
		 * line. (No "Connection type" tab any more: Simple mode's shape question is on this tab.) */
		const identDescr = _('What the OLT reads from this module. It decides which services the OLT sets up.');
		if (expert) {
			s.tab('basic', _('Authentication'));
			s.tab('ident', _('What the OLT sees'), identDescr);
			/* W1206 §2: "Delivery" (was "VLAN") — what the ROUTER receives. TASKS #740: the TV delivery choice is made on the Connection
			 * page (gpon.onu.mc_vlan); while one is set the tab's text says so, read only, so it never hides that TV reaches the router
			 * another way than its fields say (a tab text, not an option; its own line, .gpon-tv-line) */
			const mcv = String(uci.get('gpon', 'onu', 'mc_vlan') || '').trim();
			const mcWhat = (mcv === 'u') ? _('untagged (no VLAN)') : /^[0-9]+$/.test(mcv) ? _('VLAN %d').format(+mcv) : null;
			s.tab('vlan', _('Delivery'), E('span', {}, [ _('What the router receives. The OLT does not see these settings.'),
				mcWhat ? E('span', { 'class': 'gpon-tv-line', 'style': 'display:block; margin-top:.3em' }, [ _('TV reaches the router %s.').format(mcWhat) + ' ',
					E('a', { 'href': L.url('admin/gpon/connection') }, _('Change it on the Connection page')) ]) : '' ]));
			s.tab('advanced', _('Advanced'));
			s.tab('sfp', _('Module EEPROM'));
			s.tab('maint', _('Automatic Maintenance'));
		}
		else {
			/* Simple: every taboption() below lands in the tab simpleTab() picks; the calls themselves are unchanged */
			s.tab('basic', _('Authentication'));
			s.tab('ident', _('What the OLT sees'), identDescr);
			s.tab('set', _('Set on this unit'), _('Settings that differ from their defaults. Expert mode shows each one on its own tab.'));
			s.tab('_hidden', '-');
			const taboption = s.taboption;
			s.taboption = function(tab, cls, name) {
				const args = Array.prototype.slice.call(arguments);
				args[0] = simpleTab(name);
				return taboption.apply(this, args);
			};
		}

		/* ---------------------------------------------------------------- authentication */
		o = s.taboption('basic', form.Value, 'nSerial', _('GPON SN'), _('The serial number this ONU presents to the OLT.'));
		o.placeholder = effSerial || 'HWTC1234ABCD';
		o.validate = gpon.vKey('gpon.onu.nSerial');
		T(o, _('The GPON serial number the ONU announces to the OLT during activation. Most OLTs authorise ONUs by this SN, so it must match what the operator registered — usually the SN on the label of the operator\'s original ONT.\nFormat: 4-letter vendor code + 8 hex digits (HWTC1234ABCD), or the 16-hex-digit form (485754431234ABCD), which is converted automatically.\nLeave empty to keep the SN already stored in this module. Save & Apply also writes it to the emulated SFP EEPROM and the U-Boot environment.\nA serial number the router writes into the module replaces this setting.\nWarning: two ONUs with the same SN on one OLT conflict.') + '\n' +
			gpon.applyText(caps, 'gpon.onu.nSerial'));

		/* LOID: omcid sends the saved pair itself (D37, #621 Step 3); a change re-registers (gpon_keys.h). The old "after the next
		   reboot" text for a backend that declared nothing is gone: this page ships with a backend that declares it */
		const loidEffect = (restarts('gpon.onu.omci_loid') || restarts('gpon.onu.omci_lpwd')) ? gpon.omcidRestartText() : '';
		o = s.taboption('basic', form.Value, 'omci_loid', _('LOID'), _('Logical ONU ID, for OLTs that authenticate by LOID.'));
		o.validate = gpon.vKey('gpon.onu.omci_loid');
		T(o, _('The Logical ONU ID, used by OLTs that authenticate by LOID instead of (or in addition to) the SN — common with some operators in Asia. Copy it from the operator\'s original ONT or provisioning data.\nLeave empty if the operator authenticates by SN or PLOAM password: a LOID set here is always sent to the OLT. Up to 24 characters.') + '\n' + loidEffect);

		o = s.taboption('basic', form.Value, 'omci_lpwd', _('LOID Password'), _('The password (check code) that belongs to the LOID.'));
		/* plain text, not a masked input: nothing on a page is hidden from the unit's own user (D12 amended, TASKS #521) */
		o.validate = gpon.vKey('gpon.onu.omci_lpwd');
		T(o, _('The LOID password (also called check code). Only used together with LOID authentication. Up to 12 characters.') + '\n' + loidEffect);

		/* the PLOAM password and its notation (OURS: gpon.onu.ploam_password_fmt — absent = text, 'hex'; config_onu co_pure.h). The
		   ONU sends exactly 10 bytes; the line under the field shows them as the user types (gpon.js PLOAM-PURE = config_onu's
		   rules, one vector file). The format is stored as the option's absence for text (rmempty), so an older file reads the
		   same, and a stored value the selector does not offer is saved as text. */
		o = s.taboption('basic', form.ListValue, 'ploam_password_fmt', _('PLOAM Password Format'), _('How the PLOAM password below is written.'));
		const pwFmt = o;
		o.value('', _('Text (up to 10 characters)'));
		o.value('hex', _('Hex (20 hex digits)'));
		T(o, _('Text: the password as you type it, up to 10 printable characters (letters, digits, space and symbols). A shorter password is padded with 0x00 bytes to 10.\nHex: all 10 bytes as 20 hex digits, for a password the operator supplies in hex or one with bytes that are not printable characters (0x00 included). Spaces or colons between the pairs are allowed. Written as 0x followed by fewer than 20 digits (as Nokia ONTs take it, for example 0x1234), it is padded with zeros to 10 bytes.\nChanging the format rewrites the password in the new format when it can, so the bytes stay the same. The line under the password shows the 10 bytes the ONU will send.') + '\n' +
			gpon.applyText(caps, 'gpon.onu.ploam_password_fmt'));

		o = s.taboption('basic', form.Value, 'ploam_password', _('PLOAM Password'), _('Registration password checked by some OLTs during activation.'));
		const pwOpt = o;
		/* plain text, not a masked input: nothing on a page is hidden from the unit's own user (D12 amended, TASKS #521) */
		o.validate = gpon.vKey('gpon.onu.ploam_password', function(section_id) {
			return { 'gpon.onu.ploam_password_fmt': pwFmt.formvalue(section_id) };
		});
		/* the 10 bytes under the field, from the two widgets' current values */
		const ploamPreview = function(section_id, fmt, value) {
			const r = gpon.ploamBytes(fmt === 'hex' ? 'hex' : 'text', value);
			if (r.bytes)
				return [ _('Bytes sent to the OLT:') + ' ', E('code', {}, [ gpon.ploamHex(r.bytes, ' ') ]) ];
			return [ r.empty ? _('No password: 10 bytes of 0x00.') : '\u2014' ];   /* invalid: the field says why */
		};
		const ploamRefresh = function(section_id) {
			const el = document.querySelector('[data-ploam-preview="' + section_id + '"]');
			if (!el)
				return;
			while (el.firstChild)
				el.removeChild(el.firstChild);
			ploamPreview(section_id, pwFmt.formvalue(section_id), pwOpt.formvalue(section_id)).forEach(function(n) {
				el.appendChild(typeof n === 'string' ? document.createTextNode(n) : n);
			});
		};
		o.renderWidget = function(section_id, option_index, cfgvalue) {
			const w = form.Value.prototype.renderWidget.apply(this, arguments);
			/* a readout, not help text: no description class (bootstrap gives that a '?' icon); the theme's own colour, dimmed */
			const line = E('div', { 'data-ploam-preview': section_id, 'aria-live': 'polite',
				'style': 'margin:.35em 0 0; font-size:90%; opacity:.85; overflow-wrap:anywhere' },
				ploamPreview(section_id, uci.get('gpon', section_id, 'ploam_password_fmt'), cfgvalue));
			const box = E('div', {}, [ w, line ]);
			box.addEventListener('input', function() { ploamRefresh(section_id); });
			box.addEventListener('widget-change', function() { ploamRefresh(section_id); });
			return box;
		};
		/* a change of format keeps the password: the 10 bytes of the old notation are written in the new one (to hex always, to
		   text when they are printable characters + 0x00 padding; hex bytes that are not, typed short enough to pass as text, as
		   the 20 digits, which Text refuses); any other value stays as typed, and the field says why */
		const fmtWas = {};
		pwFmt.onchange = function(ev, section_id, value) {
			const was = (section_id in fmtWas) ? fmtWas[section_id] : (this.cfgvalue(section_id) || '');
			fmtWas[section_id] = value;
			const el = pwOpt.getUIElement(section_id);
			if (el) {
				const r = gpon.ploamBytes(was === 'hex' ? 'hex' : 'text', el.getValue());
				if (r.bytes && value === 'hex')
					el.setValue(gpon.ploamHex(r.bytes, ''));
				else if (r.bytes && gpon.ploamNotation(r.bytes).fmt === 'text')
					el.setValue(gpon.ploamNotation(r.bytes).value);
				else if (r.bytes && !gpon.ploamBytes('text', el.getValue()).error)
					el.setValue(gpon.ploamHex(r.bytes, ''));   /* W863: hex bytes Text cannot hold, typed short ("0x1234") — kept as typed,
					                                              Text would take its 6 characters: the 20 digits instead, which Text refuses */
				el.triggerValidation();
			}
			ploamRefresh(section_id);
		};
		T(o, _('The PLOAM password (registration ID) that the OLT may request during activation. Needed only when the operator authenticates by password.\nThe ONU always sends exactly 10 bytes. Text format: up to 10 printable characters (letters, digits, space and symbols), padded with 0x00 bytes. Hex format: 20 hex digits, all 10 bytes, or 0x followed by fewer, padded with zeros. The line under the field shows the bytes that will be sent.\nSave & Apply also stores it in the emulated SFP EEPROM and the U-Boot environment (nPassword). A password the router writes into the module replaces this setting.') + '\n' +
			gpon.applyText(caps, 'gpon.onu.ploam_password') + '\n' +
			/* #526 IO7 (#597): the conventions for "no password" */
			_('No password from the operator: leave the field empty, and the ONU sends 10 bytes of 0x00. Some OLTs expect ten "0" characters instead (0x30, this module\'s factory value) or ten spaces (0x20): if registration fails with an empty password, try those.'));

		/* ---------------------------------------------------------------- What the OLT sees (W1206 §1; W1189 §1.5 / §1.8)
		 * ONE home per value the OLT reads. The summary card says what the module answers as and why; the model picker writes
		 * gpon.onu.persona and nothing else; the label fields keep their storage (D17, TASKS #462: they ARE what the OLT receives, and
		 * an empty one presents the base's own sample — R3); Expert mode adds the changes to the profile and its sharing. Under each
		 * label field: what omcid presents NOW (luci.gpon identity, from omcid.json). No o.default on a label field: an absent value
		 * is shown empty (it means the base's or omcid's own), never as a value that is not stored. */
		const idr = data[1] || {};
		const idOmcid = idr.omcid || {};
		const idLib = idr.library || {};
		const ID_DEFAULT = { vendor_id: 'SPGA', equipment_id: 'SPGMAC' };   /* omcid's own over an empty EEPROM field */
		const ID_LEN = { vendor_id: 4, equipment_id: 20, ont_version: 14 };
		const idNow = function(key) {
			if (!idOmcid.running)
				return '<br />' + _('The module\'s GPON service is not running: nothing is sent to the OLT now.');
			let hex = (key === 'ont_version') ? idOmcid.version : idOmcid[key];
			let how = null;
			if (key === 'ont_version') {
				if (idLib.loaded && idLib.ont_version && /[1-9a-f]/.test(idLib.ont_version)) {
					hex = idLib.ont_version;
					/* W1189 (R3): with the field empty, the base device's own version (luci.gpon identity ont_version_from) */
					how = (idLib.ont_version_from === 'device') ? _('the value of the device the module answers as') : _('the saved value');
				}
				else {
					how = idLib.loaded ? _('this module\'s default') : _('this module\'s default: the saved settings are not loaded yet');
				}
			}
			if (hex == null)
				return '<br />' + _('What the OLT receives now is unknown: the GPON service did not answer.');
			const now = gpon.hexBytes(hex, ID_LEN[key]);
			let want = gpon.identDecode(uci.get('gpon', 'onu', key) || '', ID_LEN[key]).bytes;
			/* W1206 (W1189 R3): an empty vendor / equipment ID presents the base device's sample (its presented row's `base`, the
			   field's placeholder), else the module's own */
			const prow = (key !== 'ont_version') ? presented(key) : null;
			const devSample = !!(prow && prow.from === 'device' && prow.base != null && prow.base !== '');
			if (!want.some(function(b) { return b; })) {
				want = (key === 'ont_version') ? gpon.hexBytes(idOmcid.version || '', ID_LEN[key])
					: devSample ? gpon.identDecode(String(prow.base), ID_LEN[key]).bytes
					: gpon.identDecode(ID_DEFAULT[key], ID_LEN[key]).bytes;
				if (devSample)
					how = _('the value of the device the module answers as');
			}
			const same = now.every(function(b, i) { return b === want[i]; });
			const shown = gpon.identRender(now);
			return '<br />' + _('The OLT receives now: %s').format('<code>%h</code>'.format(shown !== '' ? shown : _('(empty)'))) +
				(how ? ' (' + how + ')' : '') +
				(same ? '' : '<br /><strong>' + _('This is not the saved value yet: Save & Apply sends it (and makes the ONU register with the OLT again). If it stays different, the system log (config_onu) says why.') + '</strong>');
		};

		/* 1. the summary card (W1206 §1.1): line 1 what the module answers as, line 2 how it was chosen (an imported profile on
		 * trial: until when — omci.agent page's open experiment, its note "import x_…" or a change of gpon.onu.persona), the evidence
		 * badges (persona.evidence: match = model | maker | provisional, lines; a local profile), and in Expert mode the number of
		 * changes (persona.changes_n) as a link to them; a model's evidence names its sources (persona.evidence.from, W1208:
		 * firmware and / or a recording — one badge each) */
		const trial = gpon.trialOf(data[9]);
		const hhmm = function(d) { return d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }); };
		/* W1227: the route strip's three stages from what the page read (omcid_state, services, profile_get), and — only while the
		 * line is not complete — the same three read again at +3, +6, +12, +24 and +48 s, stopping at the first complete answer */
		const lineOf = function(st, svc, pg) {
			return gpon.lineStages({ ploam: st ? st.ploam_state : null, running: pg ? !!pg.running : !!(st && st.running), persona: pg ? pg.persona : null,
				brief: gsvg.laneBrief(svc), expert: expert, trial: !!trial,
				creds: { password: !!uci.get('gpon', 'onu', 'ploam_password'), loid: !!uci.get('gpon', 'onu', 'omci_loid') } });
		};
		const line0 = lineOf(data[8], data[5], data[7]);
		strip.update(line0);
		if (line0.follow) {
			strip.watching(true);
			gpon.followUntil(function() {
				return Promise.all([ L.resolveDefault(gpon.callOmcidState(), null), L.resolveDefault(gpon.callServices(), null),
					L.resolveDefault(gpon.callProfileGet(), null) ]).then(function(r) {
					const ln = lineOf(r[0], r[1], r[2]);
					strip.update(ln);
					return ln;
				});
			}, function(ln) { return !ln.follow; }, { node: strip.node, onEnd: function() { strip.watching(false); } });
		}
		/* every value stored on this module that is part of what the OLT sees (the user, 2026-11-11: a bare "4 changes" said nothing),
		 * in BOTH modes (W1228 decision 6: a set value is never invisible; W1231 C4: only an absent option is "unchanged"): the label
		 * values typed here (a link to the field) and the options of GPON › ONT Profile (Expert: a link to it), each with what it
		 * replaces where the base presents a value of its own, and its state when it is not in force (persona.changes[]) */
		const chOf = function(opt, val) {
			return ((pers && Array.isArray(pers.changes)) ? pers.changes : []).filter(function(c) {
				return c && c.uci === 'gpon.onu.' + opt && (val == null || String(c.value) === val); })[0] || null;
		};
		const stateNote = function(c) {
			if (!c || c.state === 'applied') return '';
			return ' ' + ((c.state === 'same') ? _('(same as the model: no effect)') : (c.state === 'refused') ? _('(refused: %s)').format(String(c.why || ''))
				: (c.state === 'unused') ? _('(not used now: %s)').format(String(c.why || '')) : '');
		};
		const storedList = function() {
			const items = [], kids = [];
			[ 'vendor_id', 'equipment_id', 'ont_version', 'omcid_version', 'omcid_version2' ].concat(CHANGE_OPTS).forEach(function(opt) {
				const vals = storedOf(opt);
				if (!vals.length)
					return;
				const onPage = CHANGE_OPTS.indexOf(opt) < 0;
				const name = gpon.optionName(opt) || opt;      /* the pages' one table (the apply notice reads it too) */
				const link = onPage ? E('a', { 'href': '#cbi-gpon-onu-' + opt, 'click': function(ev2) {
					ev2.preventDefault();
					const t = document.getElementById('cbi-gpon-onu-' + opt);
					if (t) t.scrollIntoView({ block: 'center' });
				} }, [ name ]) : expert ? E('a', { 'href': L.url('admin/gpon/profile') + '#opt=' + opt }, [ name ]) : name;
				const c = (vals.length === 1) ? chOf(opt, vals[0]) : null;
				const r = c ? presented(String(c.field || '')) : null;
				const base = (persName && r && r.base != null && r.base !== '' && String(r.base) !== vals[0]) ? String(r.base) : null;
				items.push(E('li', {}, [ link, ' ', (vals.length === 1) ? E('code', {}, [ vals[0] ]) : N_(vals.length, '%d row', '%d rows').format(vals.length),
					base ? E('span', { 'class': 'gpon-src' }, [ ' ' + _('(the model\'s: %s)').format(base) ]) : '', E('span', { 'class': 'gpon-src' }, [ stateNote(c) ]) ]));
			});
			if (items.length)
				kids.push(E('div', { 'class': 'gpon-set-here', 'style': 'margin-top:.6em' }, [ E('strong', {}, [ _('Set on this module:') ]),
					E('ul', { 'style': 'margin:.2em 0 0 1.2em; padding:0' }, items) ]));
			if (expert)
				kids.push(E('p', { 'class': 'gpon-builder-link', 'style': 'margin:.6em 0 0' }, [ E('a', { 'href': L.url('admin/gpon/profile') }, [
					_('Change the model\'s values and answers on the ONT Profile page ›') ]) ]));
			return kids;
		};
		const cardBody = function() {
			if (!pers)
				return gpon.notice('wait', [ E('p', {}, [ _('The module\'s GPON service is not running: nothing is sent to the OLT now.') ]) ].concat(storedList()));
			const who = persName ? persName : persStack.maker ? _('a generic %s ONT').format(String(persStack.maker)) : _('a generic ONT');
			const optv = String((persBase.option && persBase.option.value) || uci.get('gpon', 'onu', 'persona') || '');
			const how = trial ? (trial.until ? _('On trial until %s.').format(hhmm(trial.until)) : _('On trial — it is kept if the line stays up, else undone.'))
				: (persBase.by === 'owner' || optv === 'generic') ? _('Chosen on this page.')
				: (persBase.by === 'identity') ? _('Chosen from the Vendor ID and Equipment ID.')
				: (persStack.by === 'serial') ? _('No model matches the Vendor ID and Equipment ID; the maker comes from the serial number.')
				: null;
			const kids = [];
			if (how)
				kids.push(E('p', { 'class': 'gpon-persona-how' }, [ how ]));
			/* (a saved name the library lacks: said under the model's button, W1229) evidence.from (W1208): the sources the model was
			 * confirmed from — its firmware, a recording, or both; one chip helper for the card and the chooser (gpon.evidenceChips) */
			const ev = pers.evidence || {};
			const chips = persName ? gpon.evidenceChips({ match: ev.match, from: ev.from, lines: ev.lines, local: persBase.local }) : [];
			if (chips.length)
				kids.push(E('div', { 'class': 'gpon-badges', 'style': 'display:flex; flex-wrap:wrap; gap:.4em; margin-top:.5em' }, chips));
			return gpon.notice('info', kids.concat(storedList()), { title: _('The module answers the OLT as %s.').format(who), icon: 'plate' });
		};
		o = s.taboption('ident', form.DummyValue, '_persona_now');
		o.renderWidget = function(section_id) {
			return E('div', { 'id': this.cbid(section_id), 'class': 'gpon-persona-card', 'style': 'flex:1 1 auto; min-width:0' }, [ cardBody() ]);
		};

		/* 2. the operator's ONT model (gpon.onu.persona; W1153, W1206 §1.2; W1229 = W1225 §2): a button in the theme's field look
		 * that shows the SAVED choice and opens THE model chooser (tools/pp_models.js: search, a maker filter, Suggested first, a row
		 * per model with its versions in the detail pane, "Use this model"); the value lives in a hidden input LuCI's form reads
		 * (ui.Hiddenfield), so the dirty state, Save, Save & Apply and Reset are LuCI's own (D39). A pick changes only the
		 * placeholders of the empty label fields below (§3) unless the owner ticks "Clear the typed …", and — ticked by default
		 * when there are any — unsets the changes stored for the old model (CHANGE_OPTS above; GPON › ONT Profile edits them, W1234)
		 * when the form is saved: this option's parse carries it out (dropChanges), so Reset discards it. The mismatch warning: at load omcid's base.identity_match; after a pick, a device the identity
		 * would choose (library.json `auto`) whose vendor / equipment ID differ from the typed ones (an empty field presents the
		 * device's own: no mismatch). Without library.json the chooser offers Automatic, the generic ONT and the names of the
		 * option's key form */
		const keyNames = String((data[6] && data[6]['gpon.onu.persona']) || '').replace(/^enum:/, '').split('|')
			.filter(function(n) { return n && n !== 'auto' && n !== 'generic'; });
		const genText = persStack.maker ? _('A generic %s ONT', 'the serial number\'s maker').format(String(persStack.maker))
			: _('A generic ONT of the serial number\'s maker');
		const this_vid = function(sid) { const v = s.formvalue(sid, 'vendor_id'); return v != null ? v : (uci.get('gpon', sid, 'vendor_id') || ''); };
		const this_eid = function(sid) { const v = s.formvalue(sid, 'equipment_id'); return v != null ? v : (uci.get('gpon', sid, 'equipment_id') || ''); };
		const this_val = function(sid, k) { const v = s.formvalue(sid, k); return v != null ? String(v) : String(uci.get('gpon', sid, k) || ''); };
		const persMismatch = function(sid, dev) {
			const d = picked[dev];
			const lv = d ? d.label_values : null;
			if (!d || d.auto !== true || !lv || (!lv.vendor_id && !lv.equipment_id))
				return false;
			const vid = String(this_vid(sid)), eid = String(this_eid(sid));
			return !((!lv.vendor_id || vid === '' || lv.vendor_id === vid) && (!lv.equipment_id || eid === '' || eid.indexOf(lv.equipment_id) === 0));
		};
		const persWarn = E('div', { 'class': 'alert-message warning', 'style': 'display:none' },
			_('The Vendor ID and Equipment ID below are not those of the chosen device: the OLT may refuse the module.'));
		const persWarnShow = function(sid, val) {
			const saved = String(uci.get('gpon', sid, 'persona') || '');
			const bad = (val && val !== 'auto' && val !== 'generic') &&
				((val === saved && !picked[val]) ? persBase.identity_match === false : persMismatch(sid, val));
			persWarn.style.display = bad ? '' : 'none';
		};
		/* the closed state: the saved choice's name, and one quiet line — its evidence, a trial, or a name the library lacks */
		const persText = function(v) {
			if (!v)
				return _('Automatic (recommended)');
			if (v === 'generic')
				return genText;
			if (picked[v])
				return String(picked[v].label || v);
			return (pers && pers.name === v && persName) ? persName : String(v);
		};
		const persSub = function(v) {
			if (!v || v === 'generic')
				return null;
			if (persBase.option && persBase.option.rejected && String(persBase.option.value || '') === v)
				return _('Not a model this firmware has: the module chooses from the identity.');
			const inForce = !picked[v] && pers && pers.name === v;
			if (inForce && trial)
				return trial.until ? _('On trial until %s.').format(hhmm(trial.until)) : _('On trial — it is kept if the line stays up, else undone.');
			const e = inForce ? { match: (pers.evidence || {}).match, from: (pers.evidence || {}).from, local: persBase.local }
				: picked[v] ? { match: picked[v].evidence, from: picked[v].evidence_from, local: picked[v].local === true } : null;
			if (!e)
				return null;
			if (e.local)
				return _('Made on this module');
			if (e.match === 'model')
				return (Array.isArray(e.from) && e.from.indexOf('firmware') < 0 && e.from.indexOf('recording') >= 0)
					? _('Confirmed from a recording') : _('Confirmed from its firmware');
			return (e.match === 'maker') ? _('From the maker\'s firmware') : (e.match === 'provisional') ? _('Not yet confirmed on a line') : null;
		};
		/* the chooser's "Clear the typed …": a label field emptied through its own widget (its placeholder then says the model's) */
		const clearField = function(sid, k) {
			const opt = s.children.filter(function(c) { return c.option === k; })[0];
			const w = opt ? opt.getUIElement(sid) : null;
			if (!w || w.getValue() === '')
				return;
			w.setValue('');
			if (w.node) {
				w.node.setAttribute('data-changed', 'true');
				w.node.dispatchEvent(new CustomEvent('widget-change', { bubbles: true }));
			}
		};
		const presentedValue = function(id) { const r = presented(id); return (r && r.value != null) ? String(r.value) : ''; };
		o = s.taboption('ident', form.Value, 'persona', _('The operator\'s ONT model'),
			_('Automatic picks the model from the Vendor ID and Equipment ID below.'));
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.persona');
		o.parse = function(sid) {
			return form.Value.prototype.parse.apply(this, arguments).then(function() {
				if (dropChanges)
					removable().forEach(function(k) { uci.unset('gpon', sid, k); });
			});
		};
		o.renderWidget = function(sid, option_index, cfgvalue) {
			dropChanges = false;             /* a render (load, Reset, the re-render after Save) starts with no removal pending */
			const hf = new ui.Hiddenfield((cfgvalue == null) ? '' : String(cfgvalue), { id: this.cbid(sid) });
			const input = hf.render();
			let pb = null;
			const draw = function() { pb.set(persText(input.value), persSub(input.value)); };
			pb = gpon.pickButton({ label: _('The operator\'s ONT model'), onOpen: function(button) {
				const saved = String(input.value || '');
				const n = removable().reduce(function(a, k) { return a + storedOf(k).length; }, 0);
				ppm.open({ mode: 'choose', value: saved, persona: pers, names: keyNames, opener: button,
					ctx: { vid: String(this_vid(sid)) || presentedValue('vendor_id'), eid: String(this_eid(sid)) || presentedValue('equipment_id'),
						stack: (persStack.by === 'serial') ? persStack.name : null },
					typed: { vendor_id: String(this_vid(sid)), equipment_id: String(this_eid(sid)), ont_version: this_val(sid, 'ont_version'),
						sw_version: this_val(sid, 'omcid_version'), sw_version2: this_val(sid, 'omcid_version2') },
					changes: { n: n, from: saved ? persText(saved) : (persName || genText) },
					onUse: function(r) {
						if (r.device)
							picked[r.value] = r.device;
						/* the choice made with this pick (offered only when the model changes; a pick of the same model keeps it) */
						if (r.value != null && String(r.value) !== String(input.value))
							dropChanges = !!r.remove;
						if (r.clear)
							[ 'vendor_id', 'equipment_id', 'ont_version', 'omcid_version', 'omcid_version2' ].forEach(function(k) { clearField(sid, k); });
						if (r.value != null && String(r.value) !== String(input.value)) {
							input.value = String(r.value);
							input.setAttribute('data-changed', 'true');
							input.dispatchEvent(new CustomEvent('widget-change', { bubbles: true }));
						}
						draw();
					} });
			} });
			pb.node.setAttribute('data-pick', 'gpon.onu.persona');
			pb.node.appendChild(input);
			/* the warning goes after the widget inside the field, never around it (a wrapper broke openwrt-2020's width rule) */
			pb.node.appendChild(persWarn);
			draw();
			persWarnShow(sid, input.value);
			return pb.node;
		};
		T(o, _('The engine chooses the device from the identity, and the OLT gets that device\'s answers. Choose another one only if the operator refuses the module with the automatic choice.\nA device whose Vendor ID and Equipment ID are not the ones on this tab may make the OLT refuse the module.') + '\n' +
			gpon.applyText(caps, 'gpon.onu.persona'));

		/* 3. the label fields (W1206 §1.3): unchanged storage; an empty field's placeholder is the base's own value — for the base in force its presented row's `base` (persona.presented[], the field's notation), for a model
		 * picked above and not saved yet its library.json label_values; with no base value the field's own placeholder */
		const LABEL_OF = { vendor_id: [ 'vendor_id', 'vendor_id' ], equipment_id: [ 'equipment_id', 'equipment_id' ],
			ont_version: [ 'ont_version', 'ont_version' ], omcid_version: [ 'sw_version_0', 'sw_version' ],
			omcid_version2: [ 'sw_version_1', 'sw_version2' ] };
		const swOwn = (idOmcid.sw_version != null) ? gpon.identRender(gpon.hexBytes(idOmcid.sw_version, 14)) : '';
		const OWN_PH = { vendor_id: _('empty: SPGA, the module\'s default'), equipment_id: _('empty: SPGMAC, the module\'s default'),
			ont_version: _('empty: the module\'s own version'),
			omcid_version: (swOwn !== '') ? _('empty: the module\'s own (%s)').format(swOwn) : _('empty: the module\'s own version'),
			omcid_version2: _('empty: the same as Software Version') };
		const labelPh = function(opt, dev) {
			const ids = LABEL_OF[opt];
			const name = (dev === 'generic') ? null : (dev == null || dev === '' || dev === 'auto')
				? ((pers && persBase.by === 'identity') ? pers.name : null) : dev;
			let v = null;
			if (name && pers && name === pers.name) {
				const r = presented(ids[0]);
				v = (r && r.base != null && r.base !== '') ? String(r.base) : null;
			}
			else if (name && picked[name]) {
				const lv = picked[name].label_values;
				v = (lv && lv[ids[1]] != null && lv[ids[1]] !== '') ? String(lv[ids[1]]) : null;
			}
			/* the value alone: the field is narrow, and the line under it names the device the value comes from. A value the
			 * device presents as BYTES (an escape left once its zero padding is cut, e.g. the FGW6's image 0) is not text to
			 * show: "the model's own" */
			if (v == null)
				return OWN_PH[opt];
			return /\\(x[0-9a-fA-F]{2}|0)/.test(v.replace(/(\\0)+$/, '')) ? _('empty: the model\'s own') : _('empty: %s').format(v);
		};
		const persSaved = uci.get('gpon', 'onu', 'persona') || '';
		o.onchange = function(ev, sid, val) {
			persWarnShow(sid, val);
			Object.keys(LABEL_OF).forEach(function(k) {
				const i = document.getElementById('widget.cbid.gpon.' + sid + '.' + k);
				if (i)
					i.placeholder = labelPh(k, val);
			});
		};

		o = s.taboption('ident', form.Value, 'vendor_id', _('Vendor ID'), _('The 4-character maker code sent to the OLT, e.g. HWTC.') + idNow('vendor_id'));
		o.placeholder = labelPh('vendor_id', persSaved);
		o.validate = gpon.vKey('gpon.onu.vendor_id');
		T(o, _('The vendor code the OLT reads from this ONU (OMCI ME 256 ONU-G, 4 bytes), e.g. HWTC for Huawei, ALCL for Nokia/Alcatel, ZTEG for ZTE. Default SPGA: what omcid sends when none is set, and what an empty field sends.\nomcid sends the saved value; Save & Apply makes the ONU register with the OLT again.\n"\\0" is a zero byte (padding at the end), "\\xHH" any byte.'));

		o = s.taboption('ident', form.Value, 'equipment_id', _('Equipment ID'), _('The model name sent to the OLT (up to 20 characters).') + idNow('equipment_id'));
		o.placeholder = labelPh('equipment_id', persSaved);
		o.validate = gpon.vKey('gpon.onu.equipment_id');
		T(o, _('The equipment ID (model) the OLT reads from this ONU (OMCI ME 257 ONU2-G), e.g. the model of the operator\'s original ONT; a model the module knows also decides how it answers the OLT. Up to 20 bytes, padded with zero bytes. Default SPGMAC: what omcid sends when none is set, and what an empty field sends.\nomcid sends the saved value; Save & Apply makes the ONU register with the OLT again.\n"\\0" is a zero byte (only as padding at the end), "\\xHH" any byte.'));

		o = s.taboption('ident', form.Value, 'ont_version', _('ONT Version'), _('The hardware version sent to the OLT (up to 14 characters).') + idNow('ont_version'));
		o.placeholder = labelPh('ont_version', persSaved);
		o.validate = gpon.vKey('gpon.onu.ont_version');
		T(o, _('The hardware version the OLT reads from this ONU (OMCI ME 256 ONU-G), copied from the original ONT. Up to 14 bytes, padded with zero bytes. Default CC4.A: the version in omcid\'s MIB file. An empty field sends omcid\'s own version from its MIB file.\nomcid sends the saved value; Save & Apply makes the ONU register with the OLT again so that the OLT reads it.\n"\\0" is a zero byte (padding at the end), "\\xHH" any byte.'));

		/* #531 (user, 2026-10-03): the software version is a plain field like the three above — no switch ("whatever we send
		 * is not what the OLT will be expecting" is true of every field here) and no "Restore Original OMCID" (it undid a binary
		 * patch only older firmware made). W1189 (§1.4 R3 note, §2 G4): omcid presents a typed gpon.onu.omcid_version in ME 7
		 * whenever its first byte is not 0 — the old switch beside it is gone (the upgrade's migration removed it, and a version
		 * stored while it was off), so the field is LuCI's plain one: load, write and remove its own option. */
		const swNow = function() {
			if (!idOmcid.running)
				return '<br />' + _('The module\'s GPON service is not running: nothing is sent to the OLT now.');
			const want = uci.get('gpon', 'onu', 'omcid_version') || '';
			if (want !== '' && idLib.loaded)
				return '<br />' + _('The OLT receives now: %s').format('<code>%h</code>'.format(gpon.identRender(gpon.identDecode(want, 14).bytes))) +
					' (' + _('the saved value') + ')';
			const own = (swOwn !== '') ? _('The OLT receives now: %s').format('<code>%h</code>'.format(swOwn)) + ' (' + _('the module\'s own') + ')'
				: _('What the OLT receives now is unknown: the GPON service did not answer.');
			return '<br />' + own + ((want !== '') ? '<br /><strong>' + _('The GPON service has not read the saved settings yet, so the saved version is not sent.') + '</strong>' : '');
		};
		o = s.taboption('ident', form.Value, 'omcid_version', _('Software Version'), _('The software version sent to the OLT (up to 14 characters).') + swNow());
		o.placeholder = labelPh('omcid_version', persSaved);
		o.validate = gpon.vKey('gpon.onu.omcid_version');
		/* (W1189: image 1's version below is its own option — an empty image 0 field no longer takes it along) */
		T(o, _('The software version the OLT reads from this ONU (OMCI ME 7, software image), copied from the original ONT, for OLTs that accept only the versions of their own ONTs. Up to 14 bytes. An empty field sends omcid\'s own version.\nomcid sends the saved value.\n"\\0" is a zero byte (padding at the end), "\\xHH" any byte.') + '\n' + gpon.applyText(caps, 'gpon.onu.omcid_version'));

		/* 2026-10-17 (a tester's provider wants image 0 = the current version and image 1 = the previous one — Realtek's
		 * OMCI_SW_VER1 / OMCI_SW_VER2): image 1's own version. omcid presents it in ME 7 instance 1 (W1189: a plain option, no
		 * switch; empty = image 0's version above, else omcid's own). W1206 §1.3: a label field of both modes */
		o = s.taboption('ident', form.Value, 'omcid_version2', _('Software Version (Image 1)'), _('Sent to the OLT as the version of the second software image (OMCI ME 7 instance 1, 14 bytes).'));
		o.placeholder = labelPh('omcid_version2', persSaved);
		o.validate = gpon.vKey('gpon.onu.omcid_version2');
		T(o, _('Some operators check both images: the running one (image 0) and the one before it (image 1). Set this to the second version the original ONT reported. An empty field sends the Software Version above in both images, or omcid\'s own versions when that is empty too.\n"\\0" is a zero byte (padding at the end), "\\xHH" any byte.') + '\n' + gpon.applyText(caps, 'gpon.onu.omcid_version2'));

		/* 5. the shape question (W1206 §1.4) — SIMPLE mode's: Expert mode edits the port type on GPON › ONT Profile (W1234: one editor in
		 * each mode), so there this option is created but neither drawn nor parsed (an option that is not drawn is "inactive" to LuCI's
		 * form, whose Save would DELETE it). When the base decides the shape (persona.shape.from 'device') a read-only line instead,
		 * which never changes the stored value. NEVER stored when equal to the base's value — rmempty, and the default is the value in
		 * force without this option (the module's pptp, or a device's own uni_type; the owner's stored value's base from
		 * persona.changes[]: 'same' = it, 'applied' = the other one) — so a stored pptp never overrides a VEIP device */
		const uniChange = ((pers && Array.isArray(pers.changes)) ? pers.changes : []).filter(function(c) { return c && c.uci === 'gpon.onu.uni_type'; })[0] || null;
		const uniStored = uci.get('gpon', 'onu', 'uni_type');
		const uniBase = (uniStored !== 'pptp' && uniStored !== 'veip') ? ((shape.uni_type === 'veip') ? 'veip' : 'pptp')
			: (uniChange && uniChange.state === 'same') ? uniStored
			: (uniChange && uniChange.state === 'applied') ? ((uniStored === 'veip') ? 'pptp' : 'veip') : 'pptp';
		o = s.taboption('ident', form.ListValue, 'uni_type', _('The operator\'s ONT is:'));
		o.widget = 'radio';
		o.orientation = 'vertical';
		o.value('pptp', _('a fibre box with a separate router'));
		o.value('veip', _('a router with the fibre box built in'));
		o.default = uniBase;
		o.rmempty = true;
		if (expert) {
			o.render = function() { return E('div', { 'hidden': '', 'data-name': 'uni_type' }); };
			o.parse = function() { return Promise.resolve(); };
		}
		else if (shape.from === 'device' && persName) {
			o.renderWidget = function(section_id) {
				return E('div', { 'id': this.cbid(section_id) }, [ _('The port type comes from %s.').format(persName) ]);
			};
			o.parse = function() { return Promise.resolve(); };
		}
		else
			notUsed(o, 'uni_type');
		T(o, _('The OMCI model of this ONU\'s Ethernet port.\nPPTP: a physical Ethernet UNI (ME 11) — the classic bridged SFU model most OLTs expect.\nVEIP: a virtual Ethernet interface point (ME 329) — the router/HGU model some OLTs require.\nPick the type the operator\'s original ONT used. Each type has one MIB template that omcid loads when it starts.\nOther shipped templates (some operators\' variants number the Ethernet port in another slot or use another set of upstream schedulers) are chosen with "MIB Template" on the ONT Profile page (Expert mode). The MIB page shows which template is in use.') + '\n' +
			/* TASKS #696 (W1089): the router point follows the OLT's plan — the type is what the OLT sees, not where services go */
			_('It changes only what the OLT sees: the module delivers the OLT\'s services to the router on either type.') + '\n' +
			gpon.applyText(caps, 'gpon.onu.uni_type'));

		/* form.js renders only a STRING description, so a line with a link is added after the option renders */
		const below = function(o, make) {
			const prev = o.render;
			o.render = function() {
				return Promise.resolve(prev.apply(this, arguments)).then(function(el) {
					const f = (el && el.querySelector) ? (el.querySelector('.cbi-value-field') || el) : null;
					if (f)
						f.appendChild(make());
					return el;
				});
			};
		};

		/* ---------------------------------------------------------------- Delivery (was VLAN; W1206 §2) */
		o = s.taboption('vlan', form.DummyValue, '_vlan_probe', _('OMCI + Active VLAN Discovery'),
			_('Reads candidate VLANs from OMCI and sends a 2-second PPPoE PADI + DHCP probe to identify Internet, TR-069, VoIP, and IPTV VLANs without disrupting active traffic.'));
		o.renderWidget = function(section_id) {
			var box = E('div', { 'id': this.cbid(section_id) });
			var tableWrap = E('div', {});

			function roleBadge(role) {
				var colors = { internet: '#16a34a', tr069: '#2563eb', voip: '#9333ea', iptv: '#d97706' };
				return E('span', { 'style': 'font-weight:600;color:' + (colors[role] || '#64748b') }, role || 'unknown');
			}

			function drawProbe(data) {
				var rows = [
					E('tr', { 'class': 'tr table-titles' }, [
						E('th', { 'class': 'th' }, _('GEM')),
						E('th', { 'class': 'th' }, _('VLAN')),
						E('th', { 'class': 'th' }, _('Detected Role')),
						E('th', { 'class': 'th' }, _('Protocol')),
						E('th', { 'class': 'th' }, _('Details (BRAS / DHCP IP / DNS / SIP)'))
					])
				];
				var vlans = (data && Array.isArray(data.vlans)) ? data.vlans : [];
				if (vlans.length === 0) {
					rows.push(E('tr', { 'class': 'tr' }, [
						E('td', { 'class': 'td center', 'colspan': '5' },
							_('No probe results yet. Click "Probe VLANs Now" after PON reaches O5.'))
					]));
				} else {
					vlans.forEach(function(v) {
						var parts = [];
						if (v.pado) parts.push('BRAS: ' + (v.ac_name || 'PADO'));
						if (v.dhcp) {
							parts.push('IP: ' + (v.offer_ip || '-'));
							if (v.dns) parts.push('DNS: ' + v.dns);
							if (v.opt43) parts.push('Opt43');
							if (v.opt120) parts.push('SIP: ' + v.opt120);
						}
						if (parts.length === 0)
							parts.push(v.omci_purpose ? ('OMCI: ' + v.omci_purpose) : '-');
						rows.push(E('tr', { 'class': 'tr' }, [
							E('td', { 'class': 'td' }, String(v.gem)),
							E('td', { 'class': 'td' }, E('strong', {}, String(v.vid))),
							E('td', { 'class': 'td' }, roleBadge(v.role)),
							E('td', { 'class': 'td' }, v.proto || '-'),
							E('td', { 'class': 'td' }, parts.join(' | '))
						]));
					});
				}
				var rec = (data && data.recommended) ? data.recommended : null;
				var recText = rec
					? (_('Recommended') + ': ' +
					   'Internet=' + (rec.internet_vlan > 0 ? rec.internet_vlan : '-') + ', ' +
					   'TR-069=' + (rec.mgmt_vlan > 0 ? rec.mgmt_vlan : '-') + ', ' +
					   'VoIP=' + (rec.voip_vlan > 0 ? rec.voip_vlan : '-') +
					   (data.has_multicast ? ' (+ Multicast IPTV)' : ''))
					: '';
				tableWrap.innerHTML = '';
				tableWrap.appendChild(E('table', { 'class': 'table' }, rows));
				if (recText)
					tableWrap.appendChild(E('div', { 'style': 'margin-top:4px;font-size:12px;color:#475569' }, recText));
			}

			function loadSaved() {
				return fs.read_direct('/var/run/omci-ng/vlan_probe.json').then(function(s) {
					try { drawProbe(JSON.parse(s)); } catch (e) { drawProbe(null); }
				}).catch(function() { drawProbe(null); });
			}

			function runProbe(args, okMsg) {
				return fs.exec('/usr/sbin/vlan-probe', args).then(function(res) {
					if (res.code !== 0) {
						ui.addNotification(null, E('p', _('vlan-probe failed: ') + (res.stderr || res.stdout || res.code)), 'error');
						return;
					}
					return loadSaved().then(function() {
						ui.addNotification(null, E('p', okMsg));
					});
				});
			}

			var btns = E('div', { 'style': 'margin-top:8px;display:flex;flex-wrap:wrap;gap:6px' }, [
				E('button', {
					'type': 'button',
					'class': 'btn cbi-button-action',
					'click': ui.createHandlerFn(this, function() {
						return runProbe(['--json'], _('VLAN probe completed.'));
					})
				}, _('Probe VLANs Now')),
				E('button', {
					'type': 'button',
					'class': 'btn cbi-button-positive',
					'click': ui.createHandlerFn(this, function() {
						return runProbe(['--apply', '--mode', 'untag', '--force'],
							_('Applied Internet (Untag), TR-069, and VoIP VLANs.'));
					})
				}, _('Apply (Untag Internet)')),
				E('button', {
					'type': 'button',
					'class': 'btn cbi-button-apply',
					'click': ui.createHandlerFn(this, function() {
						return runProbe(['--apply', '--mode', 'tvlan', '--force'],
							_('Applied Internet (Tagged), TR-069, and VoIP VLANs.'));
					})
				}, _('Apply (Tagged Internet)'))
			]);

			box.appendChild(tableWrap);
			box.appendChild(btns);
			loadSaved();
			return box;
		};

		o = s.taboption('vlan', form.Flag, 'auto_vlan', _('Auto-Probe VLAN on First O5'),
			_('Auto-probe and apply VLANs on first O5 (only when no Internet VLAN is configured)'));
		o.rmempty = false;

		o = s.taboption('vlan', form.Value, 'uvlan', _('PVID'), _('VLAN tag added to untagged frames from the router (0-4094, or "u").'));
		o.validate = gpon.vKey('gpon.onu.uvlan');
		/* TASKS #692 (W1090): with the field empty the module decides — the OLT's rule when it reaches a service, else R9 */
		T(o, _('Frames arriving untagged from the router are tagged with this VLAN towards the operator, and the tag is removed on the way back.\nLeave empty and the module decides: it keeps the operator\'s own rule when that reaches a service, and otherwise finds the VLAN itself (the Connection page shows which). Set a value only to override it.\nEnter "u" to forward them without a tag.') +
			((eff('gpon.onu.uvlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* W1010: whether the saved PVID is in force (the Service Map's local.untag) — shown only while one is saved */
		o = s.taboption('vlan', form.DummyValue, '_uvlan_status', _('PVID status'));
		o.depends({ uvlan: /./ });
		o.renderWidget = function(section_id) {
			return E('div', { 'id': this.cbid(section_id) }, [ placedLine(svcLocal ? svcLocal.untag : null) ].concat(refusedLines('uvlan')));
		};

		o = s.taboption('vlan', form.Value, 'tvlan', _('VLAN Translation'), _('Map router-side VLANs to operator VLANs, e.g. 2:41,3:43,4:u,5:44@5'));
		/* the same setting per service on the Connection page (the user, 2026-11-11): said, with the link */
		below(o, function() {
			return E('div', { 'class': 'cbi-value-description gpon-also' }, [ _('Also set per service on GPON › Connection, from the ✎ at each service\'s router end.') + ' ',
				E('a', { 'href': L.url('admin/gpon/connection') }, [ _('Open the Connection page') ]) ]);
		});
		o.placeholder = '2:41,3:43,4:u,5:44@5';
		o.validate = gpon.vKey('gpon.onu.tvlan');
		T(o, _('Maps VLANs on the router side to VLANs on the operator side, as comma-separated pairs "router:operator".\nExample 2:41,3:43,4:u,5:44@5 — router VLAN 2 goes out as operator VLAN 41, 3 as 43, 4 untagged, and 5 as 44 with 802.1p priority 5.\nVLAN 0-4094, "u" = untagged, "@0-7" = priority, "@8" = the router\'s priority. At most 16 pairs.\nUntagged frames from the router pass unchanged unless a PVID is set.') +
			((eff('gpon.onu.tvlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* W1010: each saved pair, in force or not (local.tvlan[]), and the text that was not used (local.refused[]) */
		o = s.taboption('vlan', form.DummyValue, '_tvlan_status', _('VLAN Translation status'));
		o.depends({ tvlan: /./ });
		o.renderWidget = function(section_id) {
			const pairs = (svcLocal && Array.isArray(svcLocal.tvlan)) ? svcLocal.tvlan : null;
			const rows = pairs ? pairs.map(function(t) {
				return placedLine(t, '%s → %s'.format(vidWord(t.router_vid), vidWord(t.olt_vid)) + ':');
			}) : [ placedLine(null) ];
			return E('div', { 'id': this.cbid(section_id) }, rows.concat(refusedLines('tvlan')));
		};

		/* user 2026-11-11 (the 19.07 firmware's mvlan / mvlansource, "组播 vlan 转换为 认证vlan"; one option in tvlan's form):
		 * the VLAN the router gets the operator's multicast (TV) on — omcid sets it on the router port's multicast subscriber
		 * (omcid_me_mcast.c msc_update); the migration table carries an older firmware's two options into it */
		o = s.taboption('vlan', form.Value, 'mcast_vlan', _('Multicast VLAN'), _('The VLAN the router receives the operator\'s multicast (TV) on, e.g. 43@5:40 or 45:4000'));
		o.placeholder = '43@5:40';
		o.validate = gpon.vKey('gpon.onu.mcast_vlan');
		T(o, _('Changes the VLAN of the operator\'s multicast (TV) on its way to the router, as the 19.07 firmware\'s "Multicast VLAN Translation" did. Typical use: the set-top box expects TV on its IPTV (authentication) VLAN while the operator sends it on a separate multicast VLAN.\nA single VLAN, e.g. 43 or 43@5: all multicast reaches the router on VLAN 43 (with optional 802.1p priority 0-7).\nA pair router[@0-7]:operator, e.g. 43@5:40 or 43@7:40: the same, and the module also admits the operator\'s multicast on VLAN 40 (row 0 of its multicast access list), as the 19.07 firmware\'s mvlan with mvlansource did.\nVLAN 1-4094, priority 0-7. Unicast traffic and the channel requests (IGMP) are not changed. Leave empty to keep the OLT\'s multicast VLAN.') +
			((eff('gpon.onu.mcast_vlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* whether it is in force: a multicast subscriber of the router's port carries it (the Service Map's local.mcast) */
		o = s.taboption('vlan', form.DummyValue, '_mcast_status', _('Multicast VLAN status'));
		o.depends({ mcast_vlan: /./ });
		o.renderWidget = function(section_id) {
			const mc = svcLocal ? svcLocal.mcast : null;
			const line = !mc ? placedLine(null)
				: (mc.placed === true) ? stLine('ok', _('In force.'))
				: stLine('wait', _('Takes effect once the OLT sets up multicast (TV) for the router.'));
			return E('div', { 'id': this.cbid(section_id) }, [ line ].concat(refusedLines('mcast_vlan')));
		};

		o = s.taboption('vlan', form.ListValue, 'igmp_version', _('IGMP version'),
			_('Override the IGMP version used for multicast (IPTV). Leave automatic to follow the OLT.'));
		o.value('', _('Automatic (OLT)'));
		o.value('1', 'IGMPv1');
		o.value('2', 'IGMPv2');
		o.value('3', 'IGMPv3');
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.igmp_version');
		T(o, _('Sets the IGMP protocol version enforced for multicast channel joins (ME 309 / MCC). Leave on Automatic to follow the OLT\'s multicast profile.') +
			((eff('gpon.onu.igmp_version') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* #604 (W779/W780): terminate the operator management VLAN on the module and DHCP an address on it (the mgmt-vlan
		 * recipe + the ip-host-port step build the CPU/IP-host bridge port; config_onu runs DHCP on a managed network.mgmt
		 * interface on the host netdev). A DIFFERENT VID from the internet PVID. Declared live (RK_DECL). */
		o = s.taboption('vlan', form.Value, 'mgmt_vlan', _('Management VLAN (terminate on module)'),
			_('Terminate the operator\'s management VLAN on the module and get it a DHCP address (1-4094). Some operators withhold internet until this VLAN has an IP.'));
		o.validate = gpon.vKey('gpon.onu.mgmt_vlan');
		T(o, _('Some operators put a separate "management" VLAN on the line (for their TR-069 / ACS management) and will not grant internet service until the module obtains an IP address on it. Enter that VLAN here — a DIFFERENT VLAN from the internet PVID above — and the module terminates it itself: it adds a CPU bridge port on the GPON chip for this VLAN and runs a DHCP client on it, so the operator sees the VLAN get an address and opens service. The internet VLAN on the Ethernet port is not affected.\nThe module creates and manages its own "mgmt" network interface for this — set the VLAN here, not on the Network → Interfaces page; changes made there are reverted. Leave empty to turn it off.') +
			((eff('gpon.onu.mgmt_vlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* #604: the live state of the managed mgmt interface (data[4]) — so "enabled but no IP" (the operator may then
		 * withhold internet) is visible where the VLAN is set, not a silent dead link. Shown only when a VID is set. */
		o = s.taboption('vlan', form.Value, 'mgmt_mac', _('Management Interface MAC'),
			_('Custom MAC address for the module\'s PON-side host/mgmt interface (xx:xx:xx:xx:xx:xx). Leave empty to keep the default host MAC.'));
		o.depends({ mgmt_vlan: /[0-9]/ });
		o.depends({ host_vlans: /[0-9]/ });
		o.placeholder = 'aa:bb:cc:dd:ee:ff';
		o.validate = gpon.vKey('gpon.onu.mgmt_mac');
		T(o, _('Sets the MAC address used by the module\'s PON-side host interface (and host.<vid> virtual NICs) as well as OMCI IP Host ME 134 without altering U-Boot ethaddr.\nApplied at once on Save & Apply.'));

		o = s.taboption('vlan', form.DummyValue, '_mgmt_status', _('Management VLAN status'));
		o.depends({ mgmt_vlan: /[0-9]/ });
		o.renderWidget = function(section_id) {
			const net = data[4];
			const addr = net ? net.getIPAddr() : null;
			const dev = (net && net.getDevice) ? net.getDevice() : null;
			const devMac = (dev && dev.getMAC) ? dev.getMAC() : null;
			const kids = [];
			/* W1010: in force or not (local.mgmt_placed / mgmt_why), then the DHCP address on it */
			if (svcLocal && svcLocal.mgmt_placed === false)
				kids.push(/^waiting/.test(svcLocal.mgmt_why || '') ? stLine('wait', _('Waiting for the OLT to set up the line.'), svcLocal.mgmt_why)
					: stLine('err', _('Not in force.'), svcLocal.mgmt_why));
			kids.push(addr ? stLine('ok', _('Has address %s — the management VLAN is up.').format(addr.split('/')[0]))
				: stLine('err', _('No address yet. The operator may withhold internet until this VLAN gets one. Check the line is up and the VLAN is correct.')));
			if (devMac)
				kids.push(stLine('ok', _('Active MAC address: %s').format(devMac)));
			return E('div', { 'id': this.cbid(section_id) }, kids.concat(refusedLines('mgmt_vlan')));
		};

		o = s.taboption('vlan', form.Value, 'host_vlans', _('PON Virtual NIC VLANs (host.<vid>)'),
			_('Comma-separated PON VLAN IDs (1-4094, up to 8, e.g. 41,45) exposed as 802.1Q virtual NICs host.<vid> on the module for local PPPoE / DHCP / IPTV / TR-069.'));
		o.placeholder = '41,45';
		o.validate = function(section_id, value) {
			const sVal = String(value == null ? '' : value).trim();
			if (sVal === '') return true;
			const parts = sVal.split(',');
			if (parts.length > 8)
				return _('At most 8 VLAN IDs allowed.');
			for (let i = 0; i < parts.length; i++) {
				const t = parts[i].trim();
				if (!/^[0-9]+$/.test(t))
					return _('Invalid VLAN ID "%s". Use comma-separated numbers from 1 to 4094, e.g. 41,45.').format(t);
				const v = parseInt(t, 10);
				if (v < 1 || v > 4094)
					return _('VLAN ID %d is out of range (1-4094).').format(v);
			}
			return true;
		};
		T(o, _('Bridges the specified PON VLANs to the module\'s CPU host port (ME 134 0) with 802.1Q tags preserved and creates host.<vid> devices in Network → Interfaces → Devices.\nYou can then attach PPPoE, DHCP, or static interfaces to host.<vid> on the module while keeping native GPE hardware forwarding to the router unaffected.\nApplied at once on Save & Apply.'));

		o = s.taboption('vlan', form.DummyValue, '_host_vlans_status', _('PON Virtual NIC Status'));
		o.depends({ host_vlans: /[0-9]/ });
		o.renderWidget = function(section_id) {
			const saved = String(uci.get('gpon', section_id, 'host_vlans') || '').trim();
			const kids = [];
			if (!saved) {
				kids.push(stLine('wait', _('Not saved yet. Click Save & Apply to create host.<vid> virtual NIC devices.')));
				return E('div', { 'id': this.cbid(section_id) }, kids);
			}
			const devs = saved.split(',').map(function(x) { return x.trim(); }).filter(function(x) { return /^[0-9]+$/.test(x); }).map(function(x) { return 'host.' + x; });
			if (devs.length)
				kids.push(stLine('ok', _('Configured virtual NIC devices: %s — bind them in Network → Interfaces.').format(devs.join(', '))));
			return E('div', { 'id': this.cbid(section_id) }, kids.concat(refusedLines('host_vlans')));
		};

		o = s.taboption('vlan', form.Value, 'lct_vlan', _('LCT Management VLAN (Router SFP Port)'),
			_('Dedicated VLAN ID (1-4094) on lct0 to access this module\'s Web UI / SSH from the router\'s SFP trunk port. Leave empty for untagged LCT only.'));
		const lctVlanOpt = o;
		o.placeholder = '100';
		o.validate = gpon.vKey('gpon.onu.lct_vlan');
		T(o, _('Creates a router-side management VLAN subinterface lct.<vid> on lct0 so you can reach LuCI / SSH over a dedicated VLAN while keeping GPON data traffic isolated on other VLANs.\nThis is local LAN management on lct0 (different from the operator TR-069 Management VLAN above). Do not reuse a PON service VLAN ID.\nApplied at once on Save & Apply without interrupting internet services.'));

		o = s.taboption('vlan', form.ListValue, 'lct_vlan_mode', _('LCT VLAN Mode'),
			_('Choose whether to add a separate VLAN management interface or enforce tagged-only VLAN on lct0.'));
		const lctModeOpt = o;
		o.depends({ lct_vlan: /[0-9]/ });
		o.value('extra', _('Additional interface (keep untagged LCT)'));
		o.value('replace', _('Replace LCT port (tagged VLAN only)'));
		o.default = 'extra';
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.lct_vlan_mode');
		T(o, _('Additional interface (default): adds an independent "lct_vlan" interface on lct.<vid> (lct0) in the LAN firewall zone while keeping untagged lct0 (fallback IP) reachable.\nReplace LCT port: enforces tagged-only VLAN <vid> in hardware on lct0, disabling untagged management access immediately on Save & Apply (configure the router\'s matching VLAN first so you do not lose access).'));

		o = s.taboption('vlan', form.ListValue, 'lct_vlan_proto', _('LCT VLAN Protocol'),
			_('IP addressing mode for the additional lct_vlan interface.'));
		const lctProtoOpt = o;
		o.depends({ lct_vlan: /[0-9]/, lct_vlan_mode: 'extra' });
		o.value('dhcp', _('DHCP client'));
		o.value('static', _('Static address'));
		o.default = 'dhcp';
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.lct_vlan_proto');
		T(o, _('DHCP client (default): requests an IPv4 address from the host router on the LCT management VLAN.\nStatic address: assigns a fixed management IPv4 address configured below.'));

		o = s.taboption('vlan', form.Value, 'lct_vlan_ipaddr', _('LCT VLAN IPv4 Address'),
			_('Static IPv4 address with prefix length, e.g. 192.168.100.2/24 (defaults to /24 if omitted).'));
		o.depends({ lct_vlan: /[0-9]/, lct_vlan_mode: 'extra', lct_vlan_proto: 'static' });
		o.placeholder = '192.168.100.2/24';
		o.validate = function(section_id, value) {
			const vidVal = String(lctVlanOpt.formvalue(section_id) || '').trim();
			const modeVal = lctModeOpt.formvalue(section_id) || 'extra';
			const protoVal = lctProtoOpt.formvalue(section_id) || 'dhcp';
			if (vidVal !== '' && modeVal === 'extra' && protoVal === 'static' && (value == null || String(value).trim() === ''))
				return _('Enter a static IPv4 address for the LCT VLAN interface, e.g. 192.168.100.2/24.');
			return gpon.vKey('gpon.onu.lct_vlan_ipaddr')(section_id, value);
		};
		T(o, _('Static IPv4 address assigned to the lct_vlan interface (lct.<vid> on lct0). Use a subnet different from the untagged LCT interface (lct0) to avoid routing conflicts.'));

		o = s.taboption('vlan', form.Value, 'lct_vlan_gateway', _('LCT VLAN IPv4 Gateway'),
			_('Optional IPv4 gateway for the static lct_vlan interface, e.g. 192.168.100.1.'));
		o.depends({ lct_vlan: /[0-9]/, lct_vlan_mode: 'extra', lct_vlan_proto: 'static' });
		o.placeholder = '192.168.100.1';
		o.validate = gpon.vKey('gpon.onu.lct_vlan_gateway');
		T(o, _('Optional default gateway IPv4 address for the static lct_vlan interface. Leave empty if accessing the module from the same VLAN subnet only.'));

		o = s.taboption('vlan', form.DummyValue, '_lct_vlan_status', _('LCT VLAN Status'));
		o.depends({ lct_vlan: /[0-9]/ });
		o.renderWidget = function(section_id) {
			const savedVidStr = String(uci.get('gpon', section_id, 'lct_vlan') || '').trim();
			const savedVid = /^[0-9]+$/.test(savedVidStr) ? parseInt(savedVidStr, 10) : 0;
			const mode = uci.get('gpon', section_id, 'lct_vlan_mode') || 'extra';
			const kids = [];

			if (savedVid < 1 || savedVid > 4094) {
				kids.push(stLine('wait', _('Not saved yet. Click Save & Apply to activate the LCT VLAN interface.')));
				return E('div', { 'id': this.cbid(section_id) }, kids);
			}

			const wantIf = 'lct.' + savedVid;
			const mgmtVidStr = String(uci.get('gpon', section_id, 'mgmt_vlan') || '').trim();
			const mgmtVid = /^[0-9]+$/.test(mgmtVidStr) ? parseInt(mgmtVidStr, 10) : 0;
			let conflict = (mgmtVid === savedVid);
			if (!conflict && svcMap && Array.isArray(svcMap.services)) {
				conflict = svcMap.services.some(function(sv) {
					const rv = sv && sv.router ? sv.router.vid : null;
					return rv != null && /^[0-9]+$/.test(String(rv)) && parseInt(rv, 10) === savedVid;
				});
			}
			if (conflict)
				kids.push(stLine('err', _('Conflicts with PON service VLAN %d — GPE will forward VLAN %d frames to PON instead of LCT. Choose an unused VLAN ID.').format(savedVid, savedVid)));

			if (mode === 'replace') {
				const lctBase = data[13];
				const addr = lctBase ? lctBase.getIPAddr() : null;
				const dev = (lctBase && lctBase.getDevice) ? lctBase.getDevice() : null;
				const devMac = (dev && dev.getMAC) ? dev.getMAC() : null;

				if (lctBase && lctBase.isUp && lctBase.isUp())
					kids.push(stLine('ok', _('LCT hardware VLAN filter is active for VLAN %d on lct0 (untagged LCT disabled).').format(savedVid)));
				else
					kids.push(stLine('wait', _('Waiting for LCT interface on lct0 to come up with VLAN %d.').format(savedVid)));
				if (addr)
					kids.push(stLine('ok', _('Active IPv4 address on LCT: %s').format(addr)));
				if (devMac)
					kids.push(stLine('ok', _('Active MAC address: %s').format(devMac)));
			} else {
				const lctNet = data[12];
				const addr = lctNet ? lctNet.getIPAddr() : null;
				const dev = (lctNet && lctNet.getL2Device) ? (lctNet.getL2Device() || lctNet.getDevice()) : null;
				const devName = dev ? dev.getName() : wantIf;
				const devMac = (dev && dev.getMAC) ? dev.getMAC() : null;

				if (addr)
					kids.push(stLine('ok', _('Interface %s is up with IPv4 address %s (untagged LCT remains active).').format(devName, addr)));
				else if (lctNet && lctNet.isUp && lctNet.isUp())
					kids.push(stLine('wait', _('Interface %s is up, no IPv4 address assigned yet (untagged LCT remains active).').format(devName)));
				else
					kids.push(stLine('wait', _('Waiting for interface %s to come up (untagged LCT remains active).').format(wantIf)));
				if (devMac)
					kids.push(stLine('ok', _('Active MAC address: %s').format(devMac)));
			}

			return E('div', { 'id': this.cbid(section_id) }, kids);
		};

		/* ---------------------------------------------------------------- advanced */
		/* D35 (TASKS #622, user 2026-10-15): ME 158 "ONU remote debug" is always in omcid's MIB, answered, never run and logged
		 * (Connection page) — no option. D36: what omcid does with a firmware the OLT pushes (ME 7 software download); omcid
		 * reads gpon.onu.olt_fw_download at its start and reload; config_onu declares it reregister. Nothing is ever installed. */
		o = s.taboption('advanced', form.ListValue, 'olt_fw_download', _('Firmware From the Operator'), _('What the module does when the OLT sends a firmware update. It is never installed.'));
		o.value('pretend', _('Download and keep it, never install it'));
		o.value('refuse', _('Refuse the download'));
		o.default = 'pretend';
		o.retain = true;
		T(o, _('Some operators push their own firmware to the ONU. This firmware never installs it: the current firmware and settings are kept.\nDownload and keep it (the default): the module accepts the download, checks it and keeps a copy in memory, available for download on the Connection page, when there is enough free memory. When the operator then asks the module to start the new firmware, the module connects again and reports the operator\'s version, so the operator does not send it again. Nothing is written to flash.\nRefuse: the module answers that the download failed. Some operators then send it again and again.') + '\n' +
			gpon.applyText(caps, 'gpon.onu.olt_fw_download'));

		/* D36 / #485: the firmware guard — omcid's PATH wrappers refuse its flash and boot-loader writes while gpon.onu.olt_fw_guard
		 * is not '0' (omci-utils-ng src/fwguard/files/common.sh, read at every call: effect live). D39 (W816): a setting, so it is
		 * saved here by Save & Apply; the Connection page shows its state and links here (it was a switch there that wrote at
		 * once, through luci.gpon guard_set). Stored absent = on (the default), '0' = off. */
		o = s.taboption('advanced', form.Flag, 'olt_fw_guard', _('Firmware protection'), _('Extra safety net against firmware from the operator'));
		o.enabled = '1';
		o.disabled = '0';
		o.default = '1';
		o.rmempty = true;
		T(o, _('This firmware never installs the operator\'s firmware, with or without the safety net. The safety net also stops any other program on the module from writing firmware to flash. Turning it off removes that second line of defence.') + '\n' +
			_('On: no program on the module can write firmware to its flash or choose which firmware starts.') + '\n' +
			_('Off: only the safety net is off. This firmware still never installs the operator\'s firmware.'));

		/* (W1234, W1231 C1: the compatibility switches — gpon.onu.omci_iop_mask — are on GPON › ONT Profile, the one editor of what
		 * the OLT sees beyond the label values; failsafe_delay and omci_record, the other hidden settings of TASKS #486 P6, stay below) */

		o = s.taboption('advanced', form.Flag, 'disable_rx_los_status', _('LAN Always Enabled'), _('Keep the LAN link up whatever the fibre state. Applied immediately, no reboot.'));
		T(o, _('Checked (default): the module never reports RX_LOS (loss of optical signal) to the host, so the LAN link stays up and this web page stays reachable even without fibre.\nUnchecked: stock 7.5.1 behaviour — RX_LOS follows the fibre, and many hosts (e.g. some switches) drop the port while the fibre is down.\nApplied immediately on Save & Apply.'));

		/* OURS (TASKS #567, user 2026-10-07): read by config_onu's driver-knob phase (co_knobs.c), at boot and on Save & Apply
		   (#621 Step 4's one transaction), which writes mod_onu's lan_exc_policer parameter
		   (#FAITHFUL-DEVIATION(lan exception policer), DEVIATIONS B45). Only '1' switches the limit on; absent or '0' = off. */
		o = s.taboption('advanced', form.Flag, 'lan_policer', _('Limit LAN Traffic to the Module'), _('Limit what the LAN sends to the module itself (this web page, SSH). Off by default; applied immediately.'));
		T(o, _('Everything the router or computer sends to the module itself — this web page, SSH, the craft terminal — reaches the module\'s processor through a separate path in the packet engine. The stock firmware limits that path with a meter that omcid sets up (8000000 / 240000); on this module it lets about 1,000 frames per second through, so a page load could lose up to half of its frames and stall for a second now and then.\nOff (default): that path is not limited.\nOn: the ONU driver limits it with the two values below, whatever omcid sets.\nYour internet traffic between the fibre and the LAN never takes this path and is not affected either way. Applied immediately on Save & Apply.'));

		o = s.taboption('advanced', form.Value, 'lan_policer_cir', _('Limit: Committed Rate'), _('In the meter\'s own units. Empty = 8000000, omcid\'s value (about 1,000 frames per second).'));
		o.depends('lan_policer', '1');
		o.placeholder = '8000000';
		o.validate = gpon.vKey('gpon.onu.lan_policer_cir');
		T(o, _('The sustained rate of the limit, in the units of the packet engine\'s meter (omcid uses 8000000; measured on this module, that passes about 1,000 frames per second whatever their size). Higher lets more through. From 3 to 312500000.'));

		o = s.taboption('advanced', form.Value, 'lan_policer_cbs', _('Limit: Burst Size'), _('In the meter\'s own units. Empty = 240000, omcid\'s value.'));
		o.depends('lan_policer', '1');
		o.placeholder = '240000';
		o.validate = gpon.vKey('gpon.onu.lan_policer_cbs');
		T(o, _('How much may arrive at once above the committed rate before the limit drops frames, in the meter\'s units (omcid uses 240000). From 1 to 1048575.'));

		/* OURS (W1154, the user 2026-11-07: "we don't want the management lan to be capped at all"): read by config_onu's driver-knob
		   phase (co_knobs.c co_knob_host_shaper), at boot and on Save & Apply, which writes mod_onu's host_shaper parameter
		   (#FAITHFUL-DEVIATION(host path shaper), DEVIATIONS B54: 7.5.1 caps this path at 512 kbit/s). Only '1' sets a limit. */
		o = s.taboption('advanced', form.Flag, 'host_shaper', _('Limit Operator Traffic to the Module'), _('Limit what the operator sends to the module\'s own address (its management, e.g. TR-069). Off by default; applied immediately.'));
		T(o, _('An operator can reach the module itself over the fibre, on a management VLAN (for example for TR-069). The stock firmware limits that path to 512 kbit/s; this module does not by default.\nOn: the ONU driver limits it with the two values below.\nThe internet, TV and voice reaching the router never take this path, nor do this web page and SSH from the router. Applied immediately on Save & Apply.'));

		o = s.taboption('advanced', form.Value, 'host_shaper_rate', _('Limit: Rate (kbit/s)'), _('Empty = 512, the stock firmware\'s limit.'));
		o.depends('host_shaper', '1');
		o.placeholder = '512';
		o.validate = gpon.vKey('gpon.onu.host_shaper_rate');
		T(o, _('The sustained rate of the limit, in kbit/s. From 20 to 2500000.'));

		o = s.taboption('advanced', form.Value, 'host_shaper_burst', _('Limit: Burst (bytes)'), _('Empty = 2048, the stock firmware\'s value.'));
		o.depends('host_shaper', '1');
		o.placeholder = '2048';
		o.validate = gpon.vKey('gpon.onu.host_shaper_burst');
		T(o, _('How many bytes may arrive at once above the rate before the limit holds them back. From 1 to 16777215.'));

		o = s.taboption('advanced', form.Flag, 'ignore_rx_loss', _('Ignore PLOAM RX Loss'), _('Only if the log shows "PLOAM Rx - message lost" with short drops.'));
		T(o, _('Tells the ONU driver to ignore "PLOAM Rx - message lost" events instead of restarting the link. Enable only if the system log shows that message together with short disconnections.'));

		/* OURS (TASKS #605, W872): read by config_onu's driver-knob phase (co_knobs.c co_knob_sn_power_cycling), at boot and on
		   Save & Apply (#621 Step 4's one transaction), which writes mod_onu's sn_power_cycling parameter
		   (#FAITHFUL-DEVIATION(sn power cycling), DEVIATIONS B51). Only '1' switches it on; absent or '0' = off. The Connection
		   page offers it (reg.power_stepping) when the stick sends its serial number and gets no ONU-ID. */
		o = s.taboption('advanced', form.Flag, 'sn_power_cycling', _('Discovery Power Stepping'), _('Until the OLT assigns an ONU-ID, try full, -3 dB and -6 dB launch power in turn. Off by default; applied immediately.'));
		T(o, _('For an OLT that requests serial numbers but never registers this module: its burst may reach the OLT too weak or too strong.\nOn: while the module has no ONU-ID, the ONU driver steps its launch power full, -3 dB, -6 dB, full again, every 10 serial number responses, starting from the level the OLT requested, until the OLT assigns an ONU-ID. The OLT\'s later power commands are obeyed as usual.\nOff (default): the launch power stays at the level the OLT requested, as in the stock firmware.\nOff by default because, on an OLT that already receives the module, it only slows registration and changes the power while the OLT measures it. Applied immediately on Save & Apply.'));

		/* Q5: config_onu writes env asc0, which U-Boot reads at boot; off (1) also has `config_onu boot ocal` drive the console
		 * pads low once Linux runs, as the 19.07 firmware's load_ocal.sh did (cb_steps.c cb_step_ocal_env). A Nokia's off is 3,
		 * which that arm never acted on (2026-11-11). */
		o = s.taboption('advanced', form.Flag, 'asc', _('Serial Console (ASC0)'), _('Warning: the console pins can trigger TX_FAULT on some hosts. Applies after a reboot.'));
		T(o, _('The serial console of the module (3.3 V TTL UART on the SFP edge pins). Some hosts read those pins as TX_FAULT.\nIt is stored in the U-Boot environment (asc0) and applies from the next boot. Off silences U-Boot, and once the system has started the console pins become plain outputs held low, as on the 19.07 firmware, so the serial console stops answering. On a Nokia G-010S-A off is stored as 3, which only U-Boot acts on, as on 19.07.'));

		/* sfp_eeprom.default.allow_host_boot_env (omci-utils-ng sfp_i2c, DECISIONS.md D6): 1/true/on/yes = allowed */
		o = s.taboption('advanced', form.Flag, 'allow_host_boot_env', _('Host May Change Boot Settings'), (eff('sfp_eeprom.default.allow_host_boot_env') === 'live')
			? _('Let the host router\'s EEPROM commands change U-Boot settings. Off by default; applied at once.')
			: _('Let the host router\'s EEPROM commands change U-Boot settings. Off by default; reboot to apply.'));
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.load = function(section_id) {   /* sfp_i2c also accepts true/on/yes: show those as checked */
			const v = uci.get('sfp_eeprom', 'default', 'allow_host_boot_env');
			return (v === '1' || v === 'true' || v === 'on' || v === 'yes') ? '1' : '0';
		};
		T(o, _('A host router can write command bytes into the module\'s emulated SFP EEPROM (A2 byte 230: time of day / 1PPS; byte 245: serial console). Besides the driver settings, those commands would change U-Boot variables that decide how the module boots (preboot, asc0 and related).\nThe module always applies the driver part; the boot-environment part only when this is on — otherwise it refuses it and logs that it did. Off by default.') + '\n' +
			((eff('sfp_eeprom.default.allow_host_boot_env') === 'live') ? _('Applied at once on Save & Apply.') : _('Read when the sfp_i2c daemon starts: reboot to apply.')));

		/* ---------------------------------------------------------------- the module's SFP EEPROM vendor fields (IO4, W680)
		 * What the HOST router reads from the module (SFF-8472 page A0h). omci-utils-ng's sfp_i2c applies
		 * sfp_eeprom.default.a0_* at boot and on Save & Apply (SIGHUP), writing a field only when it differs, and stores it in the
		 * U-Boot environment; empty = keep what the module presents (IMPL_EEPROM_VENDOR_FIELDS.md). The vendor's
		 * vendor_name / vendor_partno / serial_no / … keys are dead config (nothing reads them) and are NOT bound here.
		 * Under each field: what the router reads now and the value before the first change (sfp_i2c.json identity /
		 * identity_original). Validation = the backend's sfp_a0v_parse. */
		const sfpDoc = (data[3] && data[3].sfp_i2c) || {};
		const stickIdRes = data[10] || null;
		const boardData = data[11] || {};
		const stickModel = gpon.stickModel(stickIdRes, boardData) || '';
		const eepromVerdict = gpon.stickEeprom(stickIdRes);
		const isPhysical = (eepromVerdict === 'chip') ||
			(sfpDoc.eeprom_addr && sfpDoc.eeprom_addr[0] === 255) ||
			(stickModel.indexOf('Alcatel') >= 0 || stickModel.indexOf('G-010S-P') >= 0 || stickModel.indexOf('G-010S-A') >= 0) ||
			(boardData.hostname === 'Alcatel-Lucent' || boardData.hostname === 'NOKIA');
		const a0ByChip = isPhysical;
		const a0Now = sfpDoc.identity || null;
		const a0Orig = sfpDoc.identity_original || null;
		const a0Apply = (eff('sfp_eeprom.default.a0_vendor_name') === 'live')
			? _('Saved into the module immediately; the router reads the new value the next time it reads the module (unplug and re-insert it, or restart the router\'s SFP port).')
			: _('This module\'s sfp_i2c does not apply these fields.');
		const a0Keep = _('Empty keeps what the module presents now. Clearing a field does not bring back the original: type the original value to go back.');
		const a0Desc = function(key) {
			if (!a0Now)
				return _('What the router reads now is unknown: the sfp_i2c daemon has not read the module yet.');
			const now = a0Now[key];
			let d = _('The router reads now: %s').format('<code>%h</code>'.format((now != null && now !== '') ? now : _('(empty)')));
			if (a0Orig && a0Orig[key] != null && a0Orig[key] !== now)
				d += '<br />' + _('Original: %s').format('<code>%h</code>'.format(a0Orig[key] !== '' ? a0Orig[key] : _('(empty)')));
			return d;
		};
		const A0_KEY = { a0_vendor_name: 'vendor', a0_vendor_oui: 'vendor_oui', a0_vendor_pn: 'part_number', a0_vendor_rev: 'revision',
			a0_vendor_sn: 'vendor_sn', a0_date_code: 'date_code' };
		/* each field validates as the EEPROM monitor reads it (the registry's a0 forms: sfp_img.c sfp_a0v_parse, W1025) */
		const a0Field = function(f, tip) {
			const cur = a0Now ? a0Now[A0_KEY[f.option]] : null;
			f.uciconfig = 'sfp_eeprom';
			f.ucisection = 'default';
			f.rmempty = true;
			/* empty keeps the module's value: show that value greyed (what an empty field means), else say so */
			f.placeholder = a0ByChip ? '' : (cur != null && cur !== '') ? cur : _('empty: keep what the module presents');
			f.validate = gpon.vKey('sfp_eeprom.default.' + f.option);
			f.readonly = a0ByChip;
			T(f, tip + '\n' + a0Keep + '\n' + a0Apply);
			if (isPhysical) {
				f.readonly = true;
				f.disabled = true;
				if (cur != null && cur !== '')
					f.cfgvalue = function() { return cur; };
			}
			return f;
		};

		o = s.taboption('sfp', form.DummyValue, '_sfp_note');
		o.rawhtml = true;
		if (isPhysical) {
			o.default = '<div class="alert-message warning">' +
				_('A physical EEPROM chip answers the router.') + ' ' +
				_('On Alcatel and Nokia modules with a physical EEPROM chip, SFP A0h parameters are read directly from the hardware chip and cannot be modified by software.') +
				'</div>';
		} else {
			o.default = '<div class="alert-message notice">' +
				_('What the router reads from the module (SFF-8472 page A0h). Some routers and switches accept only certain SFP vendors or part numbers; these fields let the module present other values. Wrong values can make a router refuse the module. The OLT never reads these fields: they do not change the GPON serial or the ONU identity.') +
				'</div>';
		}

		o = s.taboption('sfp', form.Value, 'a0_vendor_name', _('Vendor Name'), a0Desc('vendor'));
		a0Field(o, _('The SFP vendor name the router shows for the module (up to 16 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_oui', _('Vendor OUI'), a0Desc('vendor_oui'));
		a0Field(o, _('The vendor\'s IEEE company ID (3 bytes, e.g. 00:E0:4C).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_pn', _('Part Number'), a0Desc('part_number'));
		a0Field(o, _('The part number the router shows (up to 16 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_rev', _('Revision', 'SFP part revision'), a0Desc('revision'));
		a0Field(o, _('The part revision (up to 4 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_sn', _('Serial Number'), a0Desc('vendor_sn'));
		a0Field(o, _('The module serial number the router shows (up to 16 characters). It identifies this unit: reports leave it out unless you allow personal data.'));
		o = s.taboption('sfp', form.Value, 'a0_date_code', _('Date Code'), a0Desc('date_code'));
		a0Field(o, _('The manufacturing date code: YYMMDD, optionally followed by a 1-2 character lot code.'));

		/* TASKS #623 (user 2026-10-15): A0h byte 12, the nominal bit rate the host reads (units of 100 MBd). Empty = follow the lane
		 * (sgmii_mode: 25 for every 2.5G / auto arm, the stored byte for a 1G-only lane), 'factory' = the stored byte, 1..255 = that
		 * value; live (the daemon rewrites the EEPROM, never flash). sfp_i2c.json br_nominal = what the router reads now. */
		const brNow = a0ByChip ? null : (sfpDoc.br_nominal || null);
		const brWords = function(v) { return _('%s Gbit/s (%d)').format((v / 10).toFixed(1), v); };
		let brDesc = _('The link speed the module tells the router.');
		if (brNow && brNow.value != null) {
			brDesc += '<br />' + _('The router reads now: %s').format('<code>%h</code>'.format(brWords(brNow.value)));
			if (brNow.stored != null && brNow.stored !== brNow.value)
				brDesc += '<br />' + _('Original: %s').format('<code>%h</code>'.format(brWords(brNow.stored)));
		}
		o = s.taboption('sfp', form.Value, 'a0_br_nominal', _('Speed Shown to the Router'), brDesc);
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.rmempty = true;
		o.placeholder = _('Automatic: follow the link');
		o.value('factory', _('Factory: what the module was made with'));
		o.value('25', brWords(25));
		o.value('12', brWords(12));
		o.validate = gpon.vKey('sfp_eeprom.default.a0_br_nominal');
		o.readonly = a0ByChip;
		T(o, _('The bit rate the module tells the router (EEPROM page A0h, in units of 100 Mbit/s). This module was made saying 1.2 Gbit/s although it runs at 2.5 Gbit/s, so a router that trusts that value links at 1 Gbit/s.\nAutomatic (empty, the default): 2.5 Gbit/s, unless the U-Boot setting sgmii_mode makes the link 1 Gbit/s.\nFactory: what the module was made with.\nIf the router does not link after a change, choose Factory.') + '\n' + a0Apply);
		if (isPhysical) {
			o.readonly = true;
			o.disabled = true;
			o.cfgvalue = function() {
				if (brNow && brNow.value != null)
					return String(brNow.value);
				return '25';
			};
		}

		/* TASKS #624 (user 2026-10-15): the Lantiq SDK's write-protect set (A0h 0-127, A2h 0-127 except A2h 110's control bits;
		 * the user area A2h 128-247 stays writable), enforced by our TC2 engine; '1' = on, absent / '0' = off (Huawei stock); live
		 * (the daemon on an sfp_eeprom commit), never flash. sfp_i2c.json write_protect = what the driver holds now. */
		const wpNow = sfpDoc.write_protect || null;
		let wpDesc = _('Stop the router from changing what the module tells it.');
		if (wpNow && wpNow.host_writes_refused != null)
			wpDesc += '<br />' + _('Router writes refused so far: %d').format(wpNow.host_writes_refused);
		o = s.taboption('sfp', form.Flag, 'write_protect', _('Write Protection'), wpDesc);
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.default = '0';
		o.rmempty = true;
		T(o, _('A router can write into the module\'s EEPROM and so change the identity and settings it reads back. With protection on, the module refuses those writes. The router can still use the user area and switch the laser off. Huawei\'s firmware leaves this off.') + '\n' + a0Apply);
		if (isPhysical) {
			o.readonly = true;
			o.disabled = true;
			o.cfgvalue = function() { return '0'; };
		}

		/* W1244 (SFP-A0-SRC; DEVIATIONS §G): sfp_eeprom.default.a0_source — who answers the router at A0h: auto (absent, the
		 * default: the module's EEPROM check at start), chip (the emulated A0h off: a G-010S-P / G-010S-A whose chip the check
		 * misses; sfp_i2c ignores it on a module stick_id knows has no chip) or emulated (ignored on a board known to carry one).
		 * Applied at once: the EEPROM monitor's reload moves the A0h address on Save & Apply (config_onu declares it live; an
		 * older backend without the declaration gets applyText's words). Expert only (ONU_MODE: no simple tab) */
		const srcApply = (eff('sfp_eeprom.default.a0_source') === 'live')
			? _('Applied at once on Save & Apply; the router reads the identity from the new source the next time it reads the module (unplug and re-insert it, or restart the router\'s SFP port).')
			: gpon.applyText(caps, 'sfp_eeprom.default.a0_source');
		o = s.taboption('sfp', form.ListValue, 'a0_source', _('Identity Source'), _('Who gives the router the module\'s identity (EEPROM page A0h).'));
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.value('auto', _('Automatic'));
		o.value('chip', _('The module\'s own EEPROM chip'));
		o.value('emulated', _('Emulated'));
		o.default = 'auto';
		o.retain = true;
		o.validate = gpon.vKey('sfp_eeprom.default.a0_source');
		T(o, _('Automatic (the default): when it starts, the module looks for an EEPROM chip of its own. When one answers, the router reads the identity from that chip; otherwise from the emulated EEPROM.\nThe module\'s own EEPROM chip: for a module whose chip the check does not find. The emulated identity is switched off, and the fields above no longer reach the router. A module known to have no chip ignores this choice.\nEmulated: the router always reads the emulated identity. A module known to have its own chip ignores this choice.') + '\n' + srcApply);

		/* TASKS #620: omcid applies both at once on its reload (omci_log_level = omcid_dbg_level_set, the pipe's `dls`; the log
		 * target reopened) — config_onu declares them live. The switch "Custom OMCI Log Level" (mod_omci_log_level) is gone: omcid
		 * never read it (the migration table /usr/libexec/omci-ng/gpon_config_migrate removes it, and a stored level it had
		 * disabled — at an upgrade and after a restore, W927). */
		const liveText = function(key) { return (eff(key) === 'live') ? '\n' + _('Applied at once, without interrupting service.') : ''; };
		o = s.taboption('advanced', form.Flag, 'omci_log_to_console', _('OMCI Log to Console'), _('Send omcid\'s log to the serial console.'));
		o.depends('asc', '1');
		T(o, _('Sends omcid\'s log to the serial console instead of /tmp/log/omcid_debug. Requires the serial console.') + liveText('gpon.onu.omci_log_to_console'));

		/* omcid's levels (7.5.1, ours the same): 0 MSG … 3 ERR (default) … 4 OFF; 5-7 are refused by omcid (the field offered 1-7 as
		   "1 = errors only … 7 = everything" until 2026-10-15 — inverted, DESIGN_NATIVE_CONFIG F1; the migration table
		   gpon_config_migrate moves a stored 5-7 to 0) */
		o = s.taboption('advanced', form.ListValue, 'omci_log_level', _('OMCI Log Level'), _('0 = everything … 4 = off.'));
		o.value('0', _('0 — everything'));
		o.value('1', _('1 — details'));
		o.value('2', _('2 — warnings and errors'));
		o.value('3', _('3 — errors only (default)'));
		o.value('4', _('4 — off'));
		o.default = '3';
		T(o, _('Verbosity of omcid\'s log: 0 = everything, 3 = errors only (the default), 4 = off. Lower levels fill the log in RAM; use 0-1 only while debugging.') + liveText('gpon.onu.omci_log_level'));

		/* TASKS #620: "Re-register Now" (was "Restart omcid Now"): omcid re-registers in-process with the SAVED settings */
		o = s.taboption('advanced', form.Button, '_omcid_restart', _('Re-register Now'),
			omcidRunning ? _('The ONU registers with the OLT again; omcid keeps running. Service stops until the OLT has set it up again (usually within a minute; it depends on the OLT).') : _('omcid is not running: it uses the saved settings when it starts.'));
		o.inputtitle = _('Re-register');
		o.inputstyle = 'apply';
		o.readonly = !omcidRunning;
		o.onclick = function() {
			return gpon.omcidRestartNow();
		};

		/* gpon.onu.failsafe_delay (TASKS #486 P6, K48): omcid.sh sleeps this long before the boot's FIRST omcid only (no
		 * /var/run/omci-ng/omcid.json yet, TASKS #620) — a later start (the monitor's process restart) does not wait; declared
		 * next_boot */
		o = s.taboption('advanced', form.Value, 'failsafe_delay', _('Delay Before OMCI Starts'), _('Seconds the module waits at boot before it starts communicating with the OLT. Empty or 0 = no wait.'));
		o.placeholder = '0';
		o.validate = gpon.vKey('gpon.onu.failsafe_delay');
		T(o, _('A recovery window: during these seconds after boot the module stays off the operator\'s network, so this web page can be reached to undo a setting that made the OLT reject or disconnect the module.\nIt applies from the next boot.'));

		/* gpon.onu.omci_record (TASKS #486 P1): absent = on; OUR omcid follows it (TASKS #632 N2.6: its own log's `enabled`,
		 * from its policy stage's read of /etc/config/gpon — within 2 s, and at every reload; config_onu declares it live).
		 * LuCI's Flag with default '1': checked REMOVES the option (absent = on), unchecked writes '0' — the stored form the parse
		 * reads as off (ngd_trace_enabled). The log: 128 KiB of RAM, about 1,900 baseline messages, whole, with the answer as
		 * omcid made it before a rule changed it (TASKS #632 N2.6). */
		o = s.taboption('advanced', form.Flag, 'omci_record', _('Record OMCI Messages'), _('Keeps roughly the last 1900 messages exchanged with the OLT in memory, in full, for the Connection and MIB pages and the PON logger. On by default.'));
		o.default = '1';
		o.load = function(section_id) {   /* omcid's reading: 0/no/off/false/disabled = off, anything else = on */
			const v = uci.get('gpon', section_id, 'omci_record');
			return (v == null) ? null : (/^(0|no|off|false|disabled)$/.test(String(v)) ? '0' : '1');
		};
		T(o, _('Each OMCI message is kept in full, with its time, in a 128 KiB log in RAM that is lost at every reboot. The Connection and MIB pages read it.\nOnly what leaves the module is masked: the PON logger\'s report and the Connection page\'s recordings "for sharing" always leave out the serial number, the LOID and the passwords; without consent to personal data the report also masks identity and address values, keeping the service structure.') +
			((eff('gpon.onu.omci_record') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));



		/* ---------------------------------------------------------------- automatic maintenance */
		/* gpon.onu.vlandebug: the monitor logs each command it runs (its first few runs after start-up), stock2's switch */
		o = s.taboption('maint', form.Flag, 'vlandebug', _('Command Log'), _('Log the commands config_onu and the GPON monitor run, and their failures, to the system log.'));
		T(o, _('For troubleshooting: config_onu\'s commands and their failures appear in the system log (Status → System Log) each time it runs, and the monitor\'s commands during its first five rounds after start-up. omcid does not read it. Leave off otherwise.'));

		/* OURS (W446): read by config_onu's driver-knob phase (co_knobs.c co_knob_o1_watchdog), at boot and on
		   Save & Apply (#621 Step 4's one transaction). Only '1' arms it: an absent key and '0' both mean off. */
		o = s.taboption('maint', form.Flag, 'o1_watchdog', _('Reboot When Stuck in O1'), _('Reboot cleanly if fibre light is present but the ONU cannot synchronise with the OLT for about 2 minutes. Off by default; applied immediately.'));
		T(o, _('Arms the ONU driver\'s "stuck in O1" watchdog. It fires when an optical signal is present but the ONU stays in the O1 (initial) state — it cannot lock onto the OLT\'s downstream signal — for about 2 minutes. The module then logs "Reboot forced due GTC stuck in O1" and reboots cleanly.\nIt does not fire on a plain fibre loss (no light), nor while the ONU is registering or registered (O2-O5).\nOff by default: if the cause persists after the restart (for example a degraded or incompatible fibre signal), the module keeps rebooting every few minutes. Only calibrated modules can arm it. Applied immediately on Save & Apply.'));

		/* OURS (W448): read by config_onu's driver-knob phase (co_knobs.c), at boot and on Save & Apply (#621
		   Step 4's one transaction). Only '1' switches the reboot on: an absent key and '0' both mean log only. */
		o = s.taboption('maint', form.Flag, 'lan_watchdog', _('Reboot When LAN Upstream Is Stuck'), _('Reboot cleanly if the path from the LAN port towards the fibre stops passing packets after receive errors. Off by default (the event is only logged); applied immediately.'));
		T(o, _('Decides what the ONU driver\'s LAN traffic watchdog does. The watchdog is always running: every second it checks the LAN port, and when the Ethernet receiver has reported both an oversized frame and an input overflow and, one second later, the upstream packet counter has not moved at all, it logs "LAN upstream traffic stuck!".\nOn: the module then reboots cleanly (once).\nOff (default): the event is only logged, at most once a minute, and the module keeps running. The stock firmware instead freezes the driver until the hardware watchdog resets the module.\nOff by default because the check can also trip when a burst of bad frames is followed by one quiet second, and a reboot would then take a working link down. Applied immediately on Save & Apply.'));

		o = s.taboption('maint', form.Flag, 'tryreboot', _('Reboot When Not Registered'), _('Reboot if the ONU stays out of O5 after the fibre is connected.'));
		T(o, _('Reboots the module when it stays out of the O5 (operation) state after the fibre is connected, up to the attempt limit below. Off by default. A check that cannot read the driver does not count. Read by the monitor service.'));

		o = s.taboption('maint', form.Value, 'totalrebootwait', _('Checks Before Reboot'), _('5-10 recommended.'));
		o.depends('tryreboot', '1');
		o.validate = gpon.vKey('gpon.onu.totalrebootwait');
		T(o, _('How many consecutive checks must find the ONU out of O5 before it reboots. 5-10 is recommended.'));

		o = s.taboption('maint', form.Value, 'totalreboottry', _('Reboot Attempts'), _('5-10 recommended.'));
		o.depends('tryreboot', '1');
		o.validate = gpon.vKey('gpon.onu.totalreboottry');
		T(o, _('Maximum number of automatic reboots while the ONU cannot reach O5, after which it stops trying. 5-10 is recommended.'));

		o = s.taboption('maint', form.Flag, 'lct_restart_try', _('Restart LCT Interface on Loss'), _('Restart the LCT interface when both track IPs stop answering.'));
		T(o, _('When both track IPs below stop answering ping, switches the module\'s LAN port (its link to the host) off for 5 seconds and on again. Needs both track IPs, and "Checks Before LCT Restart" and "LCT Restart Attempts" of at least 1. Off by default. Read by the monitor service.'));

		o = s.taboption('maint', form.Value, 'total_lct_try', _('LCT Restart Attempts'), _('5-10 recommended.'));
		o.depends('lct_restart_try', '1');
		o.validate = gpon.vKey('gpon.onu.total_lct_try');
		T(o, _('Maximum number of LAN port restarts until the monitor itself restarts; after that the failures are only logged. 0 or empty: never restarted. 5-10 is recommended.'));

		o = s.taboption('maint', form.Value, 'total_lct_wait', _('Checks Before LCT Restart'), _('5-10 recommended.'));
		o.depends('lct_restart_try', '1');
		o.validate = gpon.vKey('gpon.onu.total_lct_wait');
		T(o, _('How many consecutive failed checks are tolerated; the next one restarts the LAN port. 0 or empty switches the check off. 5-10 is recommended.'));

		o = s.taboption('maint', form.Value, 'trackip1', _('Track IP 1'), _('An always-reachable LAN address, e.g. the router.'));
		o.validate = gpon.vKey('gpon.onu.trackip1');
		o.depends('lct_restart_try', '1');
		T(o, _('An IPv4 address to ping — use one that is always reachable, such as the router\'s LAN address. If both track IPs are unreachable the LAN port is restarted, so a wrong address causes restarts. Without leading zeros: the monitor skips the check for an address such as 010.0.0.1.'));

		o = s.taboption('maint', form.Value, 'trackip2', _('Track IP 2'), _('A second always-reachable address.'));
		o.validate = gpon.vKey('gpon.onu.trackip2');
		o.depends('lct_restart_try', '1');
		T(o, _('A second IPv4 address to ping. The LAN port is restarted only when BOTH track IPs fail.'));

		o = s.taboption('maint', form.Flag, 'disable_sigstatus', _('Disable Fibre Re-plug Reset'), _('Switch off the loss-of-signal check and the reset it can trigger.'));
		o.load = anyValue;
		T(o, _('Switches off the monitor service\'s loss-of-signal check, and with it the restore of default settings that "Restore Defaults After 5 Signal Losses" can trigger; switching the check off cancels a restore that is waiting. Off by default (the check runs). Read by the monitor service.'));

		/* DECISIONS.md D1; only '1' switches it on */
		o = s.taboption('maint', form.Flag, 'los_restore', _('Restore Defaults After 5 Signal Losses'), _('Restore the default settings and reboot after 5 fibre losses within the window below. Off by default.'));
		T(o, _('When on, the monitor restores the default settings and reboots after 5 losses of the fibre signal within the window below, once the signal has been back for 10 seconds. The restore resets the address variables in the U-Boot environment (ipaddr 192.168.1.10, netmask, gateway) and removes the root password; the module keeps its own MAC address. A new loss during those 10 seconds, or disabling the loss-of-signal check, cancels it. Off by default. Read by the monitor service.'));

		o = s.taboption('maint', form.Value, 'los_restore_window', _('Signal-Loss Window'), _('Seconds, 10-86400; default 600.'));
		o.depends('los_restore', '1');
		o.retain = true;
		o.placeholder = '600';
		o.validate = gpon.vKey('gpon.onu.los_restore_window');
		T(o, _('The 5 losses must fall within this many seconds, and the signal must be back before this time, counted from the first of them, has passed. 10-86400; default 600 (10 minutes). Read by the monitor service.'));

		o = s.taboption('maint', form.Flag, 'cop_reboot', _('Reboot on COP Error'), _('Reboot when the packet engine\'s COP check reports an error. Off by default.'));
		T(o, _('Reboots the module when the ONU driver\'s packet-engine coprocessor (COP) check (onu gpetr 10 1) returns an error code below -4000. Off by default: the error is only logged. Read by the monitor service.'));

		/* OURS (TASKS #465, user decision Q7): gpon.onu.fifo_overflow_action, read by the monitor; absent = restart
		   (IMPL_MONITOR.md §12). The stock firmware always rebooted. */
		o = s.taboption('maint', form.ListValue, 'fifo_overflow_action', _('On Event Queue Overflow'), _('What the monitor does when omcid stops reading the ONU driver\'s event queue. Default: restart omcid.'));
		o.value('restart', _('Restart omcid (default)'));
		o.value('reboot', _('Reboot the module'));
		o.value('log', _('Only log it'));
		o.default = 'restart';
		T(o, _('The ONU driver hands its events (PLOAM, alarms, link changes) to each program that reads them through a queue; when a reader stops reading, its queue overflows and the kernel log shows "FIFO[device] overflow". This option decides what happens when more than 25 NEW such lines appear.\nRestart omcid (default): omcid, the reader that has no guard of its own (omci-utils-ng\'s omci_ngd suspends its own queue), is restarted. The ONU registers with the OLT again, and service stops until the OLT has set it up again; at most once every 5 minutes.\nReboot the module: the whole module restarts (about 75 seconds), as the stock firmware always did.\nOnly log it: one log line per episode, nothing else.\nApplied within a second on Save & Apply.'));

		o = s.taboption('maint', form.Flag, 'enable_txstatus', _('Laser Auto Re-enable'), _('The monitor service switches the laser back on when it finds it off.'));
		o.load = anyValue;
		T(o, _('Not a display setting: the monitor service switches the laser transmitter back on when the OLT\'s emergency stop (O7) or power saving switched it off and it stayed off after that ended. A laser switched off on purpose, or already off when the monitor started, stays off. Leave this off unless the laser is known to switch itself off: it emits invisible infrared light. Read by the monitor service.'));

		o = s.taboption('maint', form.Flag, 'rebootlog', _('Save Debug Log Before Reboot'), _('Keep a debug log in /root/ across automatic reboots.'));
		T(o, _('Saves a debug log to /root/ before an automatic reboot, so the cause can be read afterwards. It is written to flash, so enable it only while investigating.'));

		o = s.taboption('maint', form.Flag, 'rebootdirect', _('Reboot Once'), _('Save & Apply reboots the module once, after the delay below (a delay must be set).'));
		T(o, _('A one-shot action: when a delay is set below, Save & Apply reboots the module after that many seconds; without a delay nothing happens. The setting clears itself at the next boot.'));

		o = s.taboption('maint', form.Value, 'rebootwait', _('Reboot Delay'), _('Seconds; 60-300 recommended.'));
		o.depends('rebootdirect', '1');
		o.validate = gpon.vKey('gpon.onu.rebootwait');
		T(o, _('Seconds to wait before the one-shot reboot. 60-300 is recommended.'));

		return m.render();
	}
});
