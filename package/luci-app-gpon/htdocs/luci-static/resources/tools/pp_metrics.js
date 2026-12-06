'use strict';
'require baseclass';
'require tools.pp_theme as ppt';

/*
 * Peter-Pon live pages — the JS METRIC REGISTRY (TASKS #498 phase 2; DESIGN_LIVE_PAGES_498.md §2.4, §12, §13).
 *
 * One entry per metric id the sampler publishes (omci_ngd `live` section, §12). The daemon sends INTEGERS only; the entry says
 * how to show one:
 *   label   translated name                      desc    one translated sentence (tooltips)
 *   unit    the DISPLAY unit after `scale`        scale   raw / scale = display value (e.g. ‰ / 10 = %)
 *   dec     decimals shown                        kind    'gauge' | 'rate' (the daemon already differentiated) | 'state'
 *   fmt     'num' | 'kib' (KiB → MiB/GiB) | 'si' (k/M above 10 000) | 'bps' (bit rates: k from 1000) | 'us' (µs → ms/s) | 'ostate' |
 *           'dbm' (raw nanowatts SHOWN in dBm = 10·log10(nW / 10⁶); raw 0 = no light: '−∞ dBm', value() null) |
 *           'enum' (enums: { raw: translated word }; a raw without a word prints as the number)
 *   bands   health: { up: true, warn: x, err: y } (raw ≥ x is warn) · { down: true, … } (raw ≤ x) · { states: { v: lvl }, other: lvl } ·
 *           { window: true, loErr, loWarn, hiWarn, hiErr } in DISPLAY units (value(), e.g. dBm; a null edge = none); for 'dbm' a
 *           raw ≤ 0 (no light) is 'err'
 *   colour  default series slot (pp_theme.tokens().series[n])       axis   chart axis group: series sharing one draw one axis
 *   min/max display-domain hints for charts and gauges (null = from the data)
 * Adding a metric = one def() line here + its row in the sampler (the harness fails when the two lists differ:
 * port_scoping/scripts/luci_live_check.py, registry vs the golden schema's `live` section).
 *
 * API: ids() · get(id) · value(id, raw) → number|null · format(id, raw) → text with unit · parts(id, raw) → { num, unit } ·
 *      health(id, raw) → 'ok'|'warn'|'err'|'unknown'|null (null = the metric has no health) · side(id, raw) → 'low'|'high'|null
 *      (which edge a window/up/down band was crossed on) · axisUnit(id, maxAbs) ·
 *      tickLabel(id, v, step) ·
 *      stateLabel(v) / stateShort(v) / stateWord(v) (everyday words: "In service") · unitOf(id)
 * The §16 ids (phase 1b: optics, UNI, IRQs, GTC error rates) and the §16b packet-engine ids (pe.*, iqm.*, tmu.*, sce.*) are defined
 * here BEFORE the sampler publishes them: until it does, every one reads null ('—') and the harness reports them PENDING against the
 * golden schema (luci_live_check.py, registry half).
 * ⚠ LIMITATIONS: the health bands are INFERENCE (see each comment) until the phase-0 census and a fibre baseline set them;
 *   numbers are formatted with '.' decimals and no locale grouping (tabular and stable, not localised); a 'dbm' metric has no
 *   linear scale, so a pp_widgets gauge on it would be wrong (charts use value(), which is dBm, and draw no light as a gap);
 *   the unit's OWN optical thresholds (goi_config) are not in the registry: no source publishes them yet.
 */

const REG = {};
const ORDER = [];

function def(id, o) {
	o.id = id;
	o.scale = o.scale || 1;
	o.dec = o.dec || 0;
	o.fmt = o.fmt || 'num';
	o.unit = o.unit || '';
	o.axis = o.axis || id;
	REG[id] = o;
	ORDER.push(id);
}

/* cpu.util_pm: busy per mille, idle+iowait counted idle (§12), over both CPUs since #535 (the mean of the two). Bands INFERENCE:
 * sustained > 80 % starves omci_ngd's drain and the rpcd answers. */
def('cpu.util_pm', { label: _('CPU utilisation'), desc: _('Share of time Linux kept the processors busy: the mean of CPU0 and CPU1.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 0, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
/* per CPU (#535; user 2026-10-07: "show cpu utilization per core"): the cpu0 / cpu1 lines of /proc/stat. CPU0 is the GPON island
 * (W707): the drivers, their interrupts and omcid run only there, so CPU0 is the one to watch. A one-CPU kernel reads null for
 * CPU1. Bands as cpu.util_pm. */
def('cpu.util0_pm', { label: _('CPU0 utilisation'), desc: _('Share of time CPU0 was busy. The GPON drivers, their interrupts and omcid run only on CPU0.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 3, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
def('cpu.util1_pm', { label: _('CPU1 utilisation'), desc: _('Share of time CPU1 was busy. The rest of Linux runs on both CPUs.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 5, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
/* load average × 100. Bands INFERENCE: Linux runs on TWO CPUs since #535 (the two VPEs of one core, sharing its pipeline), so
 * a load of 2 already means both run queues full; the bands are doubled from the one-VPE ones (200/400). */
def('cpu.load1_x100', { label: _('Load (1 min)'), desc: _('Average number of tasks running or waiting over the last minute.'),
	scale: 100, dec: 2, kind: 'gauge', colour: 4, axis: 'load', min: 0, bands: { up: true, warn: 400, err: 800 } });
def('cpu.ctxt_hz', { label: _('Context switches'), desc: _('How often per second the processor switched between tasks.'),
	unit: '/s', fmt: 'si', kind: 'rate', colour: 2, axis: 'hz', min: 0 });
def('cpu.irq_hz', { label: _('Interrupts'), desc: _('Hardware interrupts per second, all sources together.'),
	unit: '/s', fmt: 'si', kind: 'rate', colour: 1, axis: 'hz', min: 0 });
/* W638 §2: /proc/stat irq + softirq over the total, per mille (tick-sampled) */
def('cpu.irq_pm', { label: _('Time in interrupts'), desc: _('Share of the processor\'s time spent handling interrupts.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 6, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 300, err: 600 } });
/* MemAvailable. Bands INFERENCE: 63 MiB for Linux (mem=63M); below ~12 MiB the page cache is being squeezed. */
def('mem.avail_kb', { label: _('Memory available'), desc: _('Memory that programs can still get without swapping (MemAvailable).'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 5, axis: 'kib', min: 0, bands: { down: true, warn: 12288, err: 6144 } });
def('mem.free_kb', { label: _('Free memory'), desc: _('Memory not used for anything (MemFree).'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 6, axis: 'kib', min: 0 });
def('mem.cached_kb', { label: _('Cached files'), desc: _('Memory holding file contents, freed when programs need it (Cached).'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 3, axis: 'kib', min: 0 });
def('mem.shmem_kb', { label: _('Shared memory and tmpfs'), desc: _('Memory used by /tmp and shared memory (Shmem); it cannot be freed.'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 7, axis: 'kib', min: 0 });
def('net.conntrack', { label: _('Tracked connections'), desc: _('Connections the module\'s own firewall is tracking (its management traffic, not the router\'s).'),
	kind: 'gauge', colour: 6, axis: 'count', min: 0 });
/* O5 = in service; O6 / O7 = lost / stopped; O1-O4 = on the way (ITU-T G.984.3 §10) */
def('pon.state', { label: _('PON state now'), desc: _('The activation state of the ONU (O1 to O7; O5 = in service).'),
	fmt: 'ostate', kind: 'state', colour: 5, axis: 'ostate', min: 0, max: 7,
	bands: { states: { 5: 'ok', 6: 'err', 7: 'err' }, other: 'warn' } });
def('pon.prev_state', { label: _('Previous PON state'), desc: _('The state the ONU was in before the current one.'),
	fmt: 'ostate', kind: 'state', colour: 4, axis: 'ostate', min: 0, max: 7 });
/* #771 (W1263, W1269): the fibre tree's UPSTREAM ALLOCATION — how far into each frame the OLT's grants to ALL modules reach
 * (FRM_RANGE max SSTOP over the frame, per mille). Aggregate only (user 2026-11-14): never a count of modules or one module's share.
 * It is what the OLT hands out, not traffic. On OLTs that schedule the whole frame every period it is pinned at the end and says
 * nothing: tree_us_class 2, and the page shows no figure for it. */
def('pon.tree_us_pm', { label: _('Upstream allocated on the fibre'), desc: _('Share of the upstream the OLT hands out to all modules on this fibre, in the last reading. It is allocation, not traffic.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 2, axis: 'pct', min: 0, max: 100 });
def('pon.tree_us_max_pm', { label: _('Upstream allocated on the fibre (peak, 1 min)'), desc: _('The highest share of the upstream the OLT handed out to all modules on this fibre in the last minute. It is allocation, not traffic.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 3, axis: 'pct', min: 0, max: 100 });
def('pon.tree_us_class', { label: _('Fibre load measurable'), desc: _('Whether the OLT\'s upstream allocation follows demand on this line, so the figure shows how busy the fibre is.'),
	fmt: 'enum', enums: { 0: _('Not yet known'), 1: _('Yes'), 2: _('Not on this line: the OLT schedules the full upstream every second, busy or idle') },
	kind: 'state', colour: 4, axis: 'bool', min: 0, max: 2 });
/* The shared fibre in use (the user, 2026-11-30: a bar, not a sentence): upstream as the MEAN of short samples of what the OLT hands
 * out (the one-second figure above is a maximum and reads flat); downstream as counted traffic of every module, measured only
 * while the owner's "Measure the whole fibre" is on. Totals only: nothing per home. */
def('pon.tree_us_mean_pm', { label: _('Fibre upstream in use'), desc: _('Share of the upstream the OLT hands out to all modules on this fibre, averaged over short samples. It is allocation, not traffic.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 3, axis: 'pct', min: 0, max: 100 });
def('pon.tree_ds_pm', { label: _('Fibre downstream in use'), desc: _('Share of the downstream that carries traffic for all modules on this fibre. Measured only while "Measure the whole fibre" is on.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 6, axis: 'pct', min: 0, max: 100 });
def('pon.tree_ds_max_pm', { label: _('Fibre downstream in use (peak, 1 min)'), desc: _('The highest share of the downstream in use in the last minute.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 7, axis: 'pct', min: 0, max: 100 });
def('pon.own_ds_kbps', { label: _('This module\'s downstream'), desc: _('What this module receives for itself, without the TV channels every home on the fibre receives.'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 6, axis: 'bps', min: 0 });
def('pon.mc_ds_kbps', { label: _('TV shared on the fibre'), desc: _('Multicast traffic every module on this fibre receives (TV channels).'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 4, axis: 'bps', min: 0 });
def('pon.sweep_state', { label: _('Whole-fibre measurement'), desc: _('Whether the module is measuring the downstream of the whole fibre.'),
	fmt: 'enum', enums: { 0: _('Off'), 1: _('Measuring'), 2: _('Switched off by its safety check') },
	kind: 'state', colour: 5, axis: 'bool', min: 0, max: 2 });
/* W1437 (part YL): the module's own downstream data ports (the OMCI channel and the multicast TV port excluded) and how many of
 * them the OLT encrypts (AES, set per port by the OLT; the chip's Port-ID filter holds it). Counts only, read once a minute. */
def('pon.ds_ports', { label: _('Downstream data ports'), desc: _('The ports the OLT set up to carry this home\'s own downstream data (TV excluded).'),
	kind: 'state', colour: 3, axis: 'count', min: 0 });
def('pon.ds_ports_enc', { label: _('Encrypted data ports'), desc: _('How many of this home\'s downstream data ports the OLT encrypts.'),
	kind: 'state', colour: 2, axis: 'count', min: 0 });
/* the sampler's own cost per tick. Bands from §9's budget: ≤ 2 % CPU at 1 Hz = 20 ms per second for sampler + rpcd + uhttpd. */
def('live.sample_us', { label: _('Sampler cost per tick'), desc: _('Time the live sampler spent collecting one sample.'),
	unit: 'µs', fmt: 'us', kind: 'gauge', colour: 3, axis: 'us', min: 0, bands: { up: true, warn: 20000, err: 100000 } });

/* ---------------- phase 1b (DESIGN §16). Every value is an integer; the unit is in the id or in `scale`. */
const ONOFF = { 0: _('Off'), 1: _('On') };
/* pon.los / pon.lol: 0/1 from bosa_rx_status_get */
def('pon.los', { label: _('Loss of signal'), desc: _('Whether the receiver has lost the light from the fibre.'),
	fmt: 'enum', enums: { 0: _('Light detected'), 1: _('No light') }, kind: 'state', colour: 7, axis: 'bool', min: 0, max: 1,
	bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
def('pon.lol', { label: _('Loss of lock'), desc: _('Whether the receiver has lost the rhythm of the downstream signal.'),
	fmt: 'enum', enums: { 0: _('Locked'), 1: _('Lock lost') }, kind: 'state', colour: 1, axis: 'bool', min: 0, max: 1,
	bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
/* #546 (W653 §2 + W659): the GTC alarm set of `gtcag`, read from /proc/driver/onu/gtc_alarm WITHOUT its acknowledge: the level
 * now (0/1) and, for the 14 hardware alarms, how many times the chip latched it since the GTC started (`<f>.sets`). Labels: the
 * gtcag field each one is; four ids are the DSISTAT_1 latch names (status_check refuses "frame" in a key). */
const GTC_ALARMS = [
	[ 'sig_fail', _('Signal fail'), _('Downstream bit errors above the signal-fail threshold the OLT set.') ],
	[ 'sig_degrade', _('Signal degrade'), _('Downstream bit errors above the signal-degrade threshold the OLT set.') ],
	[ 'loss_of_signal', _('Loss of signal'), _('The receiver has no downstream signal.') ],
	[ 'gem_lof', _('GEM loss of frame'), _('The GEM layer lost track of where a frame starts.') ],
	[ 'gem_stv', _('GEM frame starvation'), _('The chip reported GEM frame starvation.') ],
	[ 'gtc_lof', _('GTC loss of frame'), _('The receiver lost the downstream frame alignment.') ],
	[ 'gtc_lsf', _('GTC loss of superframe'), _('The receiver lost the downstream superframe alignment.') ],
	[ 'ploam_rx_error', _('PLOAM receive error'), _('A downstream PLOAM message failed its check.') ],
	[ 'ploam_rx_buffer_error', _('PLOAM receive overflow'), _('Downstream PLOAM messages arrived faster than they were read.') ],
	[ 'ploam_tx_buffer_error', _('PLOAM send overflow'), _('Upstream PLOAM messages queued faster than they were sent.') ],
	[ 'counter_overflow', _('Counter overflow'), _('One of the GTC\'s hardware counters wrapped around.') ],
	[ 'plen_warning', _('Payload length warning'), _('A downstream frame\'s payload-length field needed correcting.') ],
	[ 'plen_error', _('Payload length error'), _('A downstream frame\'s payload-length field could not be read.') ],
	[ 'loss_of_allocation', _('Bandwidth map alarm'), _('The chip flagged an event in the upstream bandwidth map the OLT sends.') ],
	[ 'ploam_dis', _('Disabled by the operator'), _('The operator\'s OLT disabled this module (PLOAM: disable serial number).') ],
	[ 'ploam_dact', _('Deactivated by the operator'), _('The operator\'s OLT took this module\'s ONU ID away (PLOAM: deactivate ONU-ID).') ],
	[ 'ploam_mis', _('Link mismatch'), _('The PLOAM layer reported a link mismatch.') ],
	[ 'ploam_mem', _('PLOAM message error'), _('The module received a PLOAM message it could not use.') ],
	[ 'ploam_suf', _('Start-up failure'), _('Registration with the OLT did not complete.') ]
];
const ALARM_ENUM = { 0: _('Clear', 'alarm state'), 1: _('Active', 'alarm state') };
def('alarm.any', { label: _('Any GTC alarm'), desc: _('Whether any of the GTC alarms is active now.'),
	fmt: 'enum', enums: ALARM_ENUM, kind: 'state', colour: 7, axis: 'bool', min: 0, max: 1, bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
GTC_ALARMS.forEach(function(a, i) {
	def('alarm.' + a[0], { label: a[1], desc: a[2], fmt: 'enum', enums: ALARM_ENUM, kind: 'state', colour: i % 8, axis: 'bool', min: 0, max: 1,
		bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
});
GTC_ALARMS.slice(0, 14).forEach(function(a, i) {
	def('alarm.' + a[0] + '.sets', { label: _('%s: times latched').format(a[1]),
		desc: _('How many times the chip latched this alarm since the GTC started.'), kind: 'state', colour: i % 8, axis: 'count', min: 0 });
});
def('alarm.sets', { label: _('GTC alarms latched'), desc: _('All latched GTC alarms added up, since the GTC started.'),
	kind: 'state', colour: 1, axis: 'count', min: 0 });
def('alarm.latch_resets', { label: _('Alarm latch resets'), desc: _('How many times the driver cleared every alarm latch at once (each GTC start, each return to service).'),
	kind: 'state', colour: 4, axis: 'count', min: 0 });
/* RX power, nW (raw × 10⁶ / 2¹⁷ in the sampler). Bands INFERENCE, the ITU-T G.984.2 class B+ receiver window: sensitivity
 * −28 dBm, overload −8 dBm; "warn" below −24 dBm as the Connection page's lightQuality() calls it weak. */
def('optic.rx_nw', { label: _('Light in'), desc: _('Optical power arriving from the fibre (1490 nm, downstream).'),
	unit: 'dBm', fmt: 'dbm', dec: 1, kind: 'gauge', colour: 6, axis: 'dbm', min: -32, max: 0,
	bands: { window: true, loErr: -28, loWarn: -24, hiWarn: null, hiErr: -8 } });
/* TX power, nW by the SFF formula of sfp_daemon.c ddm_measure; null while tx_enable = 0. Bands INFERENCE: class B+ ONU
 * transmitter +0.5 … +5 dBm (warn outside), err beyond −1 / +7 dBm. */
def('optic.tx_nw', { label: _('Laser out'), desc: _('Optical power the laser sends up the fibre (1310 nm, upstream).'),
	unit: 'dBm', fmt: 'dbm', dec: 1, kind: 'gauge', colour: 3, axis: 'dbm', min: -4, max: 8,
	bands: { window: true, loErr: -1, loWarn: 0.5, hiWarn: 5, hiErr: 7 } });
def('optic.tx_on', { label: _('Laser'), desc: _('Whether the laser is enabled (off before registration and when the router disables it).'),
	fmt: 'enum', enums: ONOFF, kind: 'state', colour: 3, axis: 'bool', min: 0, max: 1 });
/* bias / modulation current, µA shown in mA. No bands: the limits are the unit's own calibration (goi_config). */
def('optic.bias_ua', { label: _('Laser bias current'), desc: _('The steady current that keeps the laser lit.'),
	unit: 'mA', scale: 1000, dec: 2, kind: 'gauge', colour: 4, axis: 'ma', min: 0 });
def('optic.mod_ua', { label: _('Laser modulation current'), desc: _('The extra current that turns the laser\'s light into bits.'),
	unit: 'mA', scale: 1000, dec: 2, kind: 'gauge', colour: 1, axis: 'ma', min: 0 });
/* °C × 100 from Kelvin (ddm_measure's decode). Bands INFERENCE: SFP commercial range 0-70 °C for the laser (warn 70, err 85);
 * the SoC die 90 / 105 °C. W302: the driver's own over-temperature alarm only ANNOUNCES. */
def('optic.laser_c100', { label: _('Laser temperature'), desc: _('Temperature of the laser package.'),
	unit: '°C', scale: 100, dec: 1, kind: 'gauge', colour: 3, axis: 'degc', bands: { up: true, warn: 7000, err: 8500 } });
def('soc.die_c100', { label: _('Chip temperature'), desc: _('Temperature inside the FALC ON chip.'),
	unit: '°C', scale: 100, dec: 1, kind: 'gauge', colour: 7, axis: 'degc', bands: { up: true, warn: 9000, err: 10500 } });
/* supply, mV. Bands INFERENCE: SFF-8472 3.3 V ± 5 % (warn), ± 9 % (err). */
def('optic.vcc_mv', { label: _('Supply voltage'), desc: _('The 3.3 V supply the router gives the module.'),
	unit: 'V', scale: 1000, dec: 2, kind: 'gauge', colour: 5, axis: 'volt',
	bands: { window: true, loErr: 3.0, loWarn: 3.135, hiWarn: 3.465, hiErr: 3.6 } });
/* lanpsg 0: the MODE (§15: the resolved lane speed is not measurable), its words (Off / Link Down / the speed) */
def('uni.link', { label: _('Link to the router'), desc: _('The state of the module\'s electrical link to the router.'),
	fmt: 'enum', enums: { 0: _('Off'), 1: _('Link Down'), 2: '10M', 3: '100M', 4: '1000M', 5: '2500M' }, kind: 'state', colour: 5,
	axis: 'link', min: 0, max: 5, bands: { states: { 0: 'warn', 1: 'err' }, other: 'ok' } });
/* W638 §8: lanpsg link_status decoded (2/3/4/5 = 10/100/1000/2500; off / down = 0) — the speed the lane really runs at */
def('uni.speed_mbps', { label: _('Lane speed'), desc: _('The speed the link to the router runs at.'),
	unit: 'Mbit/s', kind: 'gauge', colour: 5, axis: 'mbps', min: 0 });
/* W1437 (part YL): the router lane (/proc/driver/onu/host_lane): its code errors, and the losses of sync since the driver
 * loaded — absorbed (over before the link was taken down) or taken down. Bands INFERENCE: a clean lane counts no error (the
 * bench spare's reading, W1437 part SG), so any is a warning and one a second an error */
def('lane.rx_err_ps', { label: _('Code errors on the router link'), desc: _('Errors per second in the signal the module receives from the router.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('lane.loss_absorbed', { label: _('Link interruptions absorbed'), desc: _('Short losses of the link to the router that ended before the module took the link down.'),
	kind: 'state', colour: 4, axis: 'count', min: 0 });
def('lane.loss_down', { label: _('Link outages'), desc: _('Losses of the link to the router that took the link down.'),
	kind: 'state', colour: 1, axis: 'count', min: 0 });
def('uni.duplex', { label: _('Duplex'), desc: _('Whether the link to the router sends both ways at once.'),
	fmt: 'enum', enums: { 0: _('Half Duplex', 'link duplex'), 1: _('Full Duplex') }, kind: 'state', colour: 6, axis: 'bool', min: 0, max: 1 });
/* lantcg 0, differenced by the sampler. INFERENCE (a port's own view): the UNI port RECEIVES what your router sends, so
 * rx = upstream and tx = downstream. The sampler publishes kbit/s (DESIGN §16, amended 2026-09-30: its values are s32, and
 * bit/s overflows above 2.147 Gbit/s while GPON downstream is 2.488 Gbit/s); scale 0.001 makes the display value bit/s again, so
 * the formatter still says kbit/s / Mbit/s / Gbit/s. */
/* W638 §6: gtctcg tx_gem_bytes_total = every byte the stick sends in the upstream time your provider grants (its data, the idle
 * fill, the bandwidth reports) — the upstream your provider gives, short of the burst overhead. Its since-boot PEAK is the ceiling. */
def('pon.us_grant_kbps', { label: _('Upstream granted by the OLT'), desc: _('Everything the module sends in the upstream time the OLT grants it: user data and the idle fill. At its peak, the most the OLT allows this module to send.'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 1, axis: 'bps', min: 0 });
def('pon.us_alloc_ps', { label: _('Upstream grants'), desc: _('Upstream time slots the OLT grants the module per second.'),
	unit: '/s', scale: 1000, dec: 0, kind: 'rate', colour: 2, axis: 'hz', min: 0 });
/* W1437 (part YL): upstream allocations the module's GTC rejected (GTC REJ_TC, the same gtctcg read as pon.us_alloc_ps) */
def('pon.us_refused_ps', { label: _('Upstream grants refused'), desc: _('Upstream time slots the OLT granted that the module could not use, per second.'),
	unit: '/s', scale: 1000, dec: 1, kind: 'rate', colour: 7, axis: 'hz', min: 0 });
def('uni.rx_kbps', { label: _('Traffic up'), desc: _('Data the router sends out through the module (upstream).'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 3, axis: 'bps', min: 0 });
def('uni.tx_kbps', { label: _('Traffic down'), desc: _('Data the module delivers to the router (downstream).'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 6, axis: 'bps', min: 0 });
def('uni.rx_pps', { label: _('Packets up'), desc: _('Packets per second the router sends out through the module.'),
	unit: 'pkt/s', fmt: 'si', kind: 'rate', colour: 3, axis: 'pps', min: 0 });
def('uni.tx_pps', { label: _('Packets down'), desc: _('Packets per second the module delivers to the router.'),
	unit: 'pkt/s', fmt: 'si', kind: 'rate', colour: 6, axis: 'pps', min: 0 });
/* /proc/interrupts, by name */
[ [ 'gtc_ds', _('Interrupts: GTC downstream') ], [ 'gtc_us', _('Interrupts: GTC upstream') ], [ 'fsqm', _('Interrupts: buffer manager (FSQM)') ],
  [ 'tmu', _('Interrupts: traffic manager (TMU)') ], [ 'link', _('Interrupts: link') ], [ 'config', _('Interrupts: configuration') ],
  [ 'pma_rx', _('Interrupts: optical receiver (PMA RX)') ], [ 'pma_tx', _('Interrupts: optical transmitter (PMA TX)') ],
  [ 'timer', _('Interrupts: timer') ] ].forEach(function(r, i) {
	def('irq.' + r[0] + '_hz', { label: r[1], desc: _('Interrupts per second from this source.'),
		unit: '/s', fmt: 'si', kind: 'rate', colour: i % 8, axis: 'hz', min: 0 });
});
/* W638 §2: the GPON driver's own instruments for its five threaded interrupts — the worst run of each handler since the module
 * loaded (/proc/driver/onu/status, µs) and the CPU its thread uses (/proc/<pid>/stat, per mille) */
[ [ 'gtc_ds', _('GTC downstream') ], [ 'gtc_us', _('GTC upstream') ], [ 'tmu', _('traffic manager (TMU)') ], [ 'link', _('link') ],
  [ 'config', _('configuration') ] ].forEach(function(r, i) {
	def('irq.' + r[0] + '.max_us', { label: _('Longest interrupt: %s').format(r[1]), desc: _('The longest this interrupt\'s handler ever ran since the driver started.'),
		unit: 'µs', kind: 'gauge', colour: i % 8, axis: 'us', min: 0 });
	def('irq.' + r[0] + '.cpu_pm', { label: _('Interrupt time: %s').format(r[1]), desc: _('Share of the processor this interrupt\'s thread uses.'),
		unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: i % 8, axis: 'pct', min: 0, max: 100 });
});
/* gtctcg totals differenced: milli-events per second (SLOW). Bands INFERENCE: an uncorrectable error or a drop is never
 * normal on a clean line (warn from 0.001/s = one every ~17 min, err from 1/s); corrected ones are the FEC doing its job. */
def('gtc.hec_corr_ps', { label: _('Header errors corrected'), desc: _('GEM header errors the receiver corrected, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 0, axis: 'eps', min: 0 });
def('gtc.hec_uncorr_ps', { label: _('Header errors not corrected'), desc: _('GEM header errors the receiver could not correct, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('gtc.bip_ps', { label: _('Bit errors (BIP)'), desc: _('Bit errors in the downstream frames, per second (BIP-8).'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 1, axis: 'eps', min: 0, bands: { up: true, warn: 1000, err: 100000 } });
def('gtc.fec_corr_ps', { label: _('FEC corrections'), desc: _('Errors that forward error correction repaired, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 2, axis: 'eps', min: 0 });
def('gtc.fec_uncorr_ps', { label: _('FEC failures'), desc: _('Code words forward error correction could not repair, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('gtc.drop_ps', { label: _('Frames dropped'), desc: _('Downstream frames the GTC dropped, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 4, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
/* gtcrg ranged_delay, in the GTC's own units (OPEN: not decoded to bits or ns yet) */
def('gtc.eqd', { label: _('Equalisation delay'), desc: _('The delay the operator assigned when it measured the distance (as the GTC reports it).'),
	kind: 'gauge', colour: 5, axis: 'eqd', min: 0 });
def('psm.state', { label: _('Power saving state'), desc: _('The state of the power-saving state machine.'),
	kind: 'state', colour: 2, axis: 'psm', min: 0 });

/* ---------------- the packet engine (DESIGN §16b, from PE_INSIGHT_498.md). Integers like the rest.
 * pe.busy_pm / pe.<p>.busy_pm: /proc/driver/onu/pe_live's TSTAT0 sampling — ‰ of N tight reads in which a VM was out of its idle
 * thread (the mean of the enabled VMs; per PE the max of its three). Bands INFERENCE (same as the CPU's): a packet engine that is
 * busy most of the time is at its limit. */
def('pe.busy_pm', { label: _('Packet engine busy'), desc: _('Share of samples in which the packet engine\'s processors were working (all of them).'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 1, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
[ 0, 1, 2, 3, 4, 5 ].forEach(function(p) {
	def('pe.' + p + '.busy_pm', { label: _('Packet processor %d busy').format(p),
		desc: _('Share of samples in which this packet processor was working (its busiest virtual machine).'),
		unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: (p + 2) % 8, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
});
def('pe.view_us', { label: _('Packet engine view cost'), desc: _('Kernel time one read of the packet engine\'s live view took (4096 samples of the processors\' run bits).'),
	unit: 'µs', fmt: 'us', kind: 'gauge', colour: 3, axis: 'us', min: 0, bands: { up: true, warn: 3000, err: 10000 } });
/* FSQM OFSC: free 64-byte segments of the 18,432 (gpesg ssb_size). Bands INFERENCE: below 10 % the queues are deep, below 1 % the
 * pool is about to run out (the fsqm interrupt then counts NIL allocations). */
def('pe.pool_free', { label: _('Free buffer segments'), desc: _('Free 64-byte segments in the packet buffer that every stage shares (FSQM).'),
	kind: 'gauge', colour: 5, axis: 'seg', min: 0, bands: { down: true, warn: 1843, err: 184 } });
/* #546 (W653 §3 + W659): the FSQM pool's PEAK occupancy since the ratchet was armed — FSQT4 re-armed below each new low (no
 * pause signal on FSQT4; FSQT0-3 untouched). Segments of 64 bytes, shown in KiB (÷ 16). peak_used is a LOWER bound of the true
 * peak, min_free an UPPER bound of the true minimum (W653 §3.1); null while never armed. */
def('fsqm.peak_used', { label: _('Buffer peak'), desc: _('The most of the shared packet buffer in use at once since the module started (at least this much).'),
	unit: 'KiB', scale: 16, fmt: 'kib', kind: 'state', colour: 7, axis: 'kib', min: 0 });
def('fsqm.min_free', { label: _('Least buffer free'), desc: _('The least of the shared packet buffer that was free at once since the module started.'),
	unit: 'KiB', scale: 16, fmt: 'kib', kind: 'state', colour: 5, axis: 'kib', min: 0 });
def('fsqm.pool', { label: _('Buffer size'), desc: _('The size of the shared packet buffer.'),
	unit: 'KiB', scale: 16, fmt: 'kib', kind: 'state', colour: 6, axis: 'kib', min: 0 });
def('fsqm.peak_state', { label: _('Buffer peak tracking'), desc: _('Whether the driver is still following the buffer\'s peak.'),
	fmt: 'enum', enums: { 0: _('Not started'), 1: _('Following'), 2: _('Buffer was full'), 3: _('Stopped (too many interrupts)'), 4: _('Left to the settings') },
	kind: 'state', colour: 3, axis: 'fsqmstate', min: 0, max: 4, bands: { states: { 1: 'ok', 2: 'err', 3: 'warn' }, other: 'unknown' } });
def('fsqm.t4u_irqs', { label: _('Buffer peak interrupts'), desc: _('How many interrupts following the buffer\'s peak took since it started.'),
	kind: 'state', colour: 2, axis: 'count', min: 0 });
/* W653 §1 (W659): PCTRL TSESTAT sampled with the PE loop — ‰ of samples in which the table search engine was NOT idle. An
 * EXPERIMENT (W638 §11): the bench read 0x3f (all running) in every sample, so a constant 100 % means "not an activity signal". */
[ 0, 1, 2, 3, 4, 5 ].forEach(function(t) {
	def('tse.' + t + '.busy_pm', { label: _('Table search engine %d busy').format(t),
		desc: _('Share of samples in which this table search engine was not idle.'),
		unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: (t + 1) % 8, axis: 'pct', min: 0, max: 100 });
});
/* IQT4 (the nine ingress queues' 32-bit packet counters), differenced: PDUs per second handed to the packet engine */
[ 0, 1, 2, 3, 4, 5, 6, 7, 8 ].forEach(function(i) {
	def('iqm.q' + i + '_pps', { label: _('Into the engine: queue %d').format(i), desc: _('Packets per second this ingress queue handed to the packet engine.'),
		unit: 'pkt/s', fmt: 'si', kind: 'rate', colour: i % 8, axis: 'pps', min: 0 });
});
/* gpeigsg gocc / gpdc and gpetgsg gocc / fpcr / Σ gpdc (every 5 s). Occupancy is the instant of the read (no hardware maximum). */
def('iqm.occ', { label: _('Ingress buffer in use'), desc: _('Segments the ingress queues hold at the moment of the reading.'),
	kind: 'gauge', colour: 2, axis: 'seg', min: 0 });
def('iqm.drop_ps', { label: _('Ingress drops'), desc: _('Packets the ingress queues dropped because the buffer was full, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('tmu.occ', { label: _('Egress buffer in use'), desc: _('Segments the egress queues hold at the moment of the reading.'),
	kind: 'gauge', colour: 4, axis: 'seg', min: 0 });
/* fpcr of the 9,216 PDU pointers tmu_init sets. Bands INFERENCE, as the pool's. */
def('tmu.free_pdu', { label: _('Free egress packet slots'), desc: _('Free packet pointers of the traffic manager (of 9,216).'),
	kind: 'gauge', colour: 6, axis: 'pdu', min: 0, bands: { down: true, warn: 922, err: 92 } });
def('tmu.drop_ps', { label: _('Egress drops'), desc: _('Packets the traffic manager dropped (all colours), per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 1, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
/* scesg: 0 = healthy; bit 0 terr (a thread error), bit 1 bstat0 (a breakpoint hit), bit 2 tdebug0 (a thread in debug mode) */
def('pe.health', { label: _('Packet engine health'), desc: _('Whether any packet processor reports a thread error, a breakpoint or debug mode.'),
	fmt: 'enum', enums: { 0: _('Healthy') }, kind: 'state', colour: 5, axis: 'pehealth', min: 0, max: 7,
	bands: { states: { 0: 'ok' }, other: 'err' } });
/* the COP counters through the PE mailbox, SLOW (60 s): milli-events per second */
def('sce.exc_lost_ps', { label: _('Exceptions lost'), desc: _('Packets for the processor that the engine could not hand over, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('sce.discard_ps', { label: _('Engine discards'), desc: _('Packets the packet engine\'s rules discarded, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 3, axis: 'eps', min: 0 });
/* DESIGN §17.2 (phase 5): gpegtcg <i> (64-bit ictrlg / octrlg totals) differenced, per GEM port INDEX 0..GEM_IDX_N-1 (omci_ngd's
 * live section, W974 F8: 16) — the driver's index, not the port ID the OLT assigned (qos_hw_get maps one to the other). kbit/s like
 * uni.* (scale 0.001: shown as bit/s). rx = the ingress side, i.e. from the fibre (downstream); tx = upstream (INFERENCE from the
 * counter blocks' names). null while the index carries no traffic (live_inv gem_in_use). */
const GEM_IDX_N = 16;
for (let i = 0; i < GEM_IDX_N; i++) {
	def('gem.' + i + '.rx_kbps', { label: _('GEM index %d down').format(i), desc: _('Data arriving from the fibre on this GEM port (downstream).'),
		unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: i % 8, axis: 'bps', min: 0 });
	def('gem.' + i + '.tx_kbps', { label: _('GEM index %d up').format(i), desc: _('Data the module sends up the fibre on this GEM port (upstream).'),
		unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: (i + 4) % 8, axis: 'bps', min: 0 });
}

const OSTATE = {
	0: _('O0, Power-up state'), 1: _('O1, Initial state'), 2: _('O2, Standby state'), 3: _('O3, Serial Number state'),
	4: _('O4, Ranging state'), 5: _('O5, Operation state'), 6: _('O6, Intermittent LOS state'), 7: _('O7, Emergency Stop state')
};

/* the O-state in everyday words (the Overview card, the stick diagram) */
const OWORD = {
	0: _('Starting up'), 1: _('Looking for the signal'), 2: _('Waiting for the operator'), 3: _('Introducing itself'),
	4: _('Measuring the distance'), 5: _('In service'), 6: _('Signal lost, recovering'), 7: _('Stopped by the operator')
};

function isNum(v) {
	return typeof v === 'number' && isFinite(v);
}

function fixed(v, d) {
	const s = v.toFixed(d);
	return (s === '-0' || /^-0\.0*$/.test(s)) ? s.substring(1) : s;
}

function value(id, raw) {
	const m = REG[id];
	if (!m || !isNum(raw))
		return null;
	if (m.fmt === 'dbm') {
		const d = dbm(raw);
		return isFinite(d) ? d : null;       /* no light: a gap on a chart */
	}
	return raw / m.scale;
}

/* nanowatts -> dBm; null for no reading, -Infinity for no light */
function dbm(raw) {
	if (!isNum(raw))
		return null;
	return raw > 0 ? 10 * Math.log10(raw / 1e6) : -Infinity;
}

/* a typographic minus, as the Connection page prints dBm (ppt.signed: right-to-left safe) */
function signed(v, d) {
	return ppt.signed(fixed(v, d));
}

function si(v, dec) {
	const a = Math.abs(v);
	if (a >= 1e9) return [ fixed(v / 1e9, a >= 1e10 ? 1 : 2), 'G' ];
	if (a >= 1e6) return [ fixed(v / 1e6, a >= 1e7 ? 1 : 2), 'M' ];
	if (a >= 1e4) return [ fixed(v / 1e3, a >= 1e5 ? 0 : 1), 'k' ];
	return [ fixed(v, dec), '' ];
}

/* r659 nosy pass (NOSY-3 F8): a unit in the page's language — every unit the formatters below compose, each as its own msgid
 * (a unit the table lacks is shown as composed) */
const UNIT_T = {
	'/s': _('/s'), 'k/s': _('k/s'), 'M/s': _('M/s'), 'G/s': _('G/s'),
	'bit/s': _('bit/s'), 'kbit/s': _('kbit/s'), 'Mbit/s': _('Mbit/s'), 'Gbit/s': _('Gbit/s'),
	'pkt/s': _('pkt/s'), 'kpkt/s': _('kpkt/s'), 'Mpkt/s': _('Mpkt/s'), 'Gpkt/s': _('Gpkt/s'),
	'KiB': _('KiB'), 'MiB': _('MiB'), 'GiB': _('GiB'),
	's': _('s'), 'ms': _('ms'), 'µs': _('µs'), 'mA': _('mA'), 'V': _('V'), 'dBm': _('dBm'), '°C': _('°C')
};
function unitT(u) {
	return (u && UNIT_T[u] != null) ? UNIT_T[u] : u;
}

/* -> { num: '41.2', unit: 'MiB' } (num '—' when there is no reading), the unit in the page's language */
function parts(id, raw) {
	const p = rawParts(id, raw);
	p.unit = unitT(p.unit);
	return p;
}

function rawParts(id, raw) {
	const m = REG[id];
	if (!m || !isNum(raw))
		return { num: '—', unit: m ? m.unit : '' };
	if (m.fmt === 'dbm') {
		const d = dbm(raw);
		return { num: isFinite(d) ? signed(d, m.dec) : ppt.minus() + '\u221e', unit: m.unit };
	}
	if (m.fmt === 'enum')
		return { num: (m.enums && m.enums[raw] != null) ? m.enums[raw] : String(raw), unit: '' };
	const v = raw / m.scale;
	switch (m.fmt) {
	case 'kib':
		if (Math.abs(v) >= 1048576) return { num: fixed(v / 1048576, 2), unit: 'GiB' };
		if (Math.abs(v) >= 1024) return { num: fixed(v / 1024, 1), unit: 'MiB' };
		return { num: fixed(v, 0), unit: 'KiB' };
	case 'us':
		if (Math.abs(v) >= 1e6) return { num: fixed(v / 1e6, 2), unit: 's' };
		if (Math.abs(v) >= 1000) return { num: fixed(v / 1000, 1), unit: 'ms' };
		return { num: fixed(v, 0), unit: 'µs' };
	case 'si': {
		const s = si(v, m.dec);
		return { num: s[0], unit: (s[1] ? s[1] : '') + m.unit };
	}
	case 'bps': {                                  /* bit rates: kbit/s from 1000 up ("1.0 kbit/s", not "1000 bit/s") */
		const a = Math.abs(v);
		if (a >= 1e9) return { num: fixed(v / 1e9, a >= 1e10 ? 1 : 2), unit: 'G' + m.unit };
		if (a >= 1e6) return { num: fixed(v / 1e6, a >= 1e7 ? 1 : 2), unit: 'M' + m.unit };
		if (a >= 1e3) return { num: fixed(v / 1e3, a >= 1e5 ? 0 : 1), unit: 'k' + m.unit };
		return { num: fixed(v, 0), unit: m.unit };
	}
	case 'ostate':
		return { num: 'O' + Math.round(v), unit: '' };
	}
	return { num: fixed(v, m.dec), unit: m.unit };
}

function format(id, raw) {
	const p = parts(id, raw);
	if (!p.unit || p.num === '—')
		return p.num;
	return p.num + (p.unit === '%' ? '' : ' ') + p.unit;     /* narrow no-break space, '37.5%' stays glued */
}

function health(id, raw) {
	const m = REG[id];
	if (!m || !m.bands)
		return null;
	if (!isNum(raw))
		return 'unknown';
	const b = m.bands;
	if (b.states)
		return b.states[raw] || b.other || 'ok';
	if (b.window) {
		if (m.fmt === 'dbm' && raw <= 0)
			return 'err';                               /* no light */
		const v = value(id, raw);
		if (v === null)
			return 'unknown';
		if ((b.loErr != null && v < b.loErr) || (b.hiErr != null && v > b.hiErr))
			return 'err';
		if ((b.loWarn != null && v < b.loWarn) || (b.hiWarn != null && v > b.hiWarn))
			return 'warn';
		return 'ok';
	}
	if (b.up)
		return raw >= b.err ? 'err' : (raw >= b.warn ? 'warn' : 'ok');
	if (b.down)
		return raw <= b.err ? 'err' : (raw <= b.warn ? 'warn' : 'ok');
	return null;
}

/* which edge of its band a reading is past: 'low' | 'high' | null (inside, no bands, a state band, or no reading) */
function side(id, raw) {
	const m = REG[id];
	const lvl = health(id, raw);
	if (!m || !m.bands || m.bands.states || lvl === null || lvl === 'ok' || lvl === 'unknown')
		return null;
	if (m.bands.up)
		return 'high';
	if (m.bands.down)
		return 'low';
	const b = m.bands, v = value(id, raw);
	if (v === null)
		return 'low';                                   /* dBm: no light */
	return (b.hiWarn != null && v > b.hiWarn) || (b.hiErr != null && v > b.hiErr) ? 'high' : 'low';
}

/* the unit an AXIS is drawn in, for display values up to maxAbs: { div, unit } — ticks are computed on value / div, so a
 * KiB axis ticks in whole MiB and a µs axis in ms */
function axisUnit(id, maxAbs) {
	const r = rawAxisUnit(id, maxAbs);
	r.unit = unitT(r.unit);
	return r;
}

function rawAxisUnit(id, maxAbs) {
	const m = REG[id];
	if (!m)
		return { div: 1, unit: '' };
	switch (m.fmt) {
	case 'kib':
		return maxAbs >= 1048576 * 2 ? { div: 1048576, unit: 'GiB' } : (maxAbs >= 2048 ? { div: 1024, unit: 'MiB' } : { div: 1, unit: 'KiB' });
	case 'us':
		return maxAbs >= 2e6 ? { div: 1e6, unit: 's' } : (maxAbs >= 2000 ? { div: 1000, unit: 'ms' } : { div: 1, unit: 'µs' });
	case 'si':
		return maxAbs >= 2e6 ? { div: 1e6, unit: 'M' + m.unit } : (maxAbs >= 2e4 ? { div: 1000, unit: 'k' + m.unit } : { div: 1, unit: m.unit });
	case 'bps':
		return maxAbs >= 2e9 ? { div: 1e9, unit: 'G' + m.unit } : (maxAbs >= 2e6 ? { div: 1e6, unit: 'M' + m.unit } :
			(maxAbs >= 2e3 ? { div: 1000, unit: 'k' + m.unit } : { div: 1, unit: m.unit }));
	case 'ostate':
		return { div: 1, unit: '' };
	}
	return { div: 1, unit: m.unit };
}

/* one axis tick: v in the axis unit (value / div), step the tick step in the same unit */
function tickLabel(id, v, step) {
	const m = REG[id];
	if (m && m.fmt === 'ostate')
		return 'O' + Math.round(v);
	const dec = step > 0 ? Math.max(0, Math.min(3, -Math.floor(Math.log10(step) + 1e-9))) : 0;
	return fixed(v, dec);
}

function stateLabel(v) {
	return isNum(v) && OSTATE[v] ? OSTATE[v] : _('N/A');
}

function stateWord(v) {
	return isNum(v) && OWORD[v] ? OWORD[v] : _('No data');
}

function stateShort(v) {
	return isNum(v) ? 'O' + v : '—';
}

return baseclass.extend({
	GEM_IDX_N: GEM_IDX_N,
	ids: function() { return ORDER.slice(); },
	get: function(id) { return REG[id] || null; },
	unitOf: function(id) { return REG[id] ? REG[id].unit : ''; },
	value: value,
	parts: parts,
	format: format,
	health: health,
	side: side,
	dbm: dbm,
	axisUnit: axisUnit,
	tickLabel: tickLabel,
	stateLabel: stateLabel,
	stateShort: stateShort,
	stateWord: stateWord
});
