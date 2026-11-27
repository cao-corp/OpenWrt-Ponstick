'use strict';
'require view';
'require form';
'require fs';
'require uci';
'require ui';
'require poll';

var VOIP_PRESETS = {
	ct: {
		voip_vlan: '42',
		voip_pcp: '5',
		ims_subnets: '10.0.0.0/8',
		ims_domains: 'ctcims.cn'
	},
	cu: {
		voip_vlan: '42',
		voip_pcp: '5',
		ims_subnets: '10.0.0.0/8',
		ims_domains: 'ims.cu.cn'
	},
	cmcc: {
		voip_vlan: '3951',
		voip_pcp: '5',
		ims_subnets: '10.0.0.0/8',
		ims_domains: 'ims.chinamobile.com'
	}
};

function readJson(path) {
	return fs.read_direct(path).then(function(s) {
		try { return JSON.parse(s); } catch (e) { return null; }
	}).catch(function() { return null; });
}

function roleBadge(role) {
	var colors = {
		internet: '#16a34a',
		tr069: '#2563eb',
		voip: '#9333ea',
		iptv: '#d97706'
	};
	return E('span', {
		'style': 'font-weight:600;color:' + (colors[role] || '#64748b')
	}, role || 'unknown');
}

function renderProbeBox(data) {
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
			if (v.pado)
				parts.push('BRAS: ' + (v.ac_name || 'PADO'));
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

	return E('div', {}, [
		E('table', { 'class': 'table' }, rows),
		recText ? E('div', { 'style': 'margin-top:6px;font-size:12px;color:#475569' }, recText) : ''
	]);
}

function renderVoipBox(st) {
	var badge = (st && st.up)
		? E('span', { 'style': 'color:#16a34a;font-weight:600' }, _('Online'))
		: E('span', { 'style': 'color:#64748b;font-weight:600' }, _('Offline'));

	var pairs = [
		[_('VoIP Interface'), badge],
		[_('Active SIP Gateway'), (st && st.gateway) ? st.gateway : 'auto'],
		[_('VLAN / Device'), (st && st.vlan > 0) ? ('VLAN ' + st.vlan + ' (' + (st.ifname || 'pon_voip') + ')') : '-'],
		[_('VoIP IPv4 / Gateway'), (st && st.ip) ? (st.ip + ' / ' + (st.router || '-')) : '-'],
		[_('VoIP DNS'), (st && st.dns) ? st.dns : '-'],
		[_('DHCP Option 120 (SIP)'), (st && st.opt120) ? st.opt120 : '-']
	];
	var rows = pairs.map(function(p) {
		return E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td left', 'style': 'width:32%;font-weight:500' }, p[0]),
			E('td', { 'class': 'td left' }, p[1])
		]);
	});
	return E('table', { 'class': 'table' }, rows);
}

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('gpon'),
			uci.load('pon_voip').catch(function() {}),
			readJson('/var/run/omci-ng/vlan_probe.json'),
			readJson('/var/run/omci-ng/voip.json')
		]);
	},

	render: function(data) {
		var probeData = data[2];
		var voipData = data[3];

		var probeBox = E('div', { 'id': 'vlan-probe-box' }, [ renderProbeBox(probeData) ]);
		var voipBox = E('div', { 'id': 'voip-status-box' }, [ renderVoipBox(voipData) ]);

		var autoVlanCur = uci.get('gpon', 'onu', 'auto_vlan') === '1';
		var autoChk = E('input', {
			'type': 'checkbox',
			'checked': autoVlanCur ? '' : null,
			'style': 'margin-right:6px',
			'change': function(ev) {
				var v = ev.target.checked ? '1' : '0';
				uci.set('gpon', 'onu', 'auto_vlan', v);
				uci.save().then(function() { return uci.apply(); }).then(function() {
					ui.addNotification(null, E('p', _('Auto-VLAN on first O5: ') + (v === '1' ? _('Enabled') : _('Disabled'))));
				});
			}
		});

		function runProbe(args, okMsg) {
			return fs.exec('/usr/sbin/vlan-probe', args).then(function(res) {
				if (res.code !== 0) {
					ui.addNotification(null, E('p', _('vlan-probe failed: ') + (res.stderr || res.stdout || res.code)), 'error');
					return;
				}
				return readJson('/var/run/omci-ng/vlan_probe.json').then(function(fresh) {
					probeBox.innerHTML = '';
					probeBox.appendChild(renderProbeBox(fresh));
					ui.addNotification(null, E('p', okMsg));
				});
			});
		}

		var probeBtn = E('button', {
			'class': 'btn cbi-button-action',
			'click': ui.createHandlerFn(this, function() {
				return runProbe(['--json'], _('VLAN probe completed.'));
			})
		}, _('Probe VLANs Now'));

		var applyUntagBtn = E('button', {
			'class': 'btn cbi-button-positive',
			'style': 'margin-left:8px',
			'click': ui.createHandlerFn(this, function() {
				return runProbe(['--apply', '--mode', 'untag', '--force'],
					_('Applied Internet (Untag), TR-069, and VoIP VLANs.'));
			})
		}, _('Apply (Untag Internet)'));

		var applyTagBtn = E('button', {
			'class': 'btn cbi-button-apply',
			'style': 'margin-left:8px',
			'click': ui.createHandlerFn(this, function() {
				return runProbe(['--apply', '--mode', 'tvlan', '--force'],
					_('Applied Internet (Tagged), TR-069, and VoIP VLANs.'));
			})
		}, _('Apply (Tagged Internet)'));

		/* VoIP UCI Form */
		var m = new form.Map('pon_voip', _('VoIP / IMS Voice Gateway'),
			_('Creates an isolated pon_voip VLAN interface with DHCP, IMS static routing, domain-scoped DNS, and LAN-to-VoIP NAT so LAN SIP phones, softphones, or ATA boxes can register directly to the ISP IMS network.'));

		var s = m.section(form.NamedSection, 'main', 'pon_voip', _('VoIP Gateway Configuration'));
		s.anonymous = true;
		s.addremove = false;

		var o = s.option(form.Flag, 'enabled', _('Enable VoIP Gateway'));
		o.rmempty = false;

		o = s.option(form.ListValue, 'gateway_mode', _('SIP Gateway Mode'),
			_('Auto selects Asterisk mini-PBX on PRX126 or siproxd SIP/RTP proxy on Lantiq FALCON.'));
		o.value('auto', _('Auto (Platform Default)'));
		o.value('asterisk', _('Asterisk Mini-PBX (IMS Trunk + Extensions 1001/1002)'));
		o.value('siproxd', _('siproxd (Lightweight SIP + RTP Proxy)'));
		o.value('nat', _('NAT Only (L3 Routing + Masquerade)'));
		o.default = 'auto';

		var preset = s.option(form.ListValue, '_voip_preset', _('Carrier Quick Preset'),
			_('Selecting a preset fills typical VLAN, PCP, IMS subnet, and IMS domain for that carrier.'));
		preset.value('', _('-- Custom / Keep Current --'));
		preset.value('ct', _('China Telecom (VLAN 42, PCP 5)'));
		preset.value('cu', _('China Unicom (VLAN 42, PCP 5)'));
		preset.value('cmcc', _('China Mobile (VLAN 3951, PCP 5)'));
		preset.cfgvalue = function() { return ''; };
		preset.write = function() {};
		preset.onchange = function(ev, section_id, value) {
			var p = VOIP_PRESETS[value];
			if (!p) return;
			Object.keys(p).forEach(function(k) {
				var opt = s.getOption(k);
				if (opt) {
					var el = opt.getUIElement(section_id);
					if (el) el.setValue(p[k]);
				}
			});
		};

		o = s.option(form.Value, 'voip_vlan', _('VoIP VLAN ID'));
		o.datatype = 'range(1,4094)';
		o.placeholder = '42';

		o = s.option(form.Value, 'voip_pcp', _('VoIP 802.1p Priority (PCP)'));
		o.datatype = 'range(0,7)';
		o.default = '5';

		o = s.option(form.Value, 'ims_subnets', _('IMS Subnets (Route via pon_voip)'),
			_('Space or comma-separated CIDRs routed through pon_voip (e.g. 10.0.0.0/8 or IMS proxy IP).'));
		o.placeholder = '10.0.0.0/8';

		o = s.option(form.Value, 'ims_domains', _('IMS Domains (VoIP DNS Forwarding)'),
			_('Space or comma-separated domains resolved via VoIP DHCP DNS without polluting internet DNS.'));
		o.placeholder = 'ctcims.cn ims.cu.cn';

		o = s.option(form.Value, 'sip_port', _('Local SIP Listen Port'));
		o.datatype = 'port';
		o.default = '5060';

		o = s.option(form.Value, 'sip_proxy', _('ISP SIP Proxy IP / Host'));
		o.optional = true;

		o = s.option(form.Value, 'sip_proxy_port', _('ISP SIP Proxy Port'));
		o.datatype = 'port';
		o.default = '5060';

		o = s.option(form.Value, 'sip_domain', _('ISP IMS Domain'));
		o.optional = true;

		o = s.option(form.Value, 'ims_user', _('IMS Phone Number / User (Asterisk Trunk)'));
		o.placeholder = '+86519xxxxxxxx';
		o.optional = true;

		o = s.option(form.Value, 'ims_auth_user', _('IMS Auth Username (Optional)'));
		o.placeholder = '+86519xxxxxxxx@ims.cu.cn';
		o.optional = true;

		o = s.option(form.Value, 'ims_pass', _('IMS SIP Password'));
		o.password = true;
		o.optional = true;

		o = s.option(form.Value, 'ext_pass', _('Local Extension Password (1001 / 1002)'));
		o.password = true;
		o.default = '123456';
		o.optional = true;

		o = s.option(form.Value, 'gem_ifname', _('Backing GEM Interface (Optional)'),
			_('Leave empty to auto-resolve from OMCI service_map.json.'));
		o.placeholder = 'auto';
		o.optional = true;

		o = s.option(form.Value, 'macaddr', _('Custom VoIP MAC (Optional)'));
		o.datatype = 'macaddr';
		o.optional = true;

		poll.add(function() {
			return readJson('/var/run/omci-ng/voip.json').then(function(st) {
				voipBox.innerHTML = '';
				voipBox.appendChild(renderVoipBox(st));
			});
		}, 5);

		return m.render().then(function(mapEl) {
			return E('div', {}, [
				E('h2', {}, _('VLAN Auto-Probe & VoIP Gateway')),
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('OMCI + Active VLAN Discovery')),
					E('div', { 'class': 'cbi-section-descr' },
						_('Reads candidate VLANs from OMCI and sends a 2-second PPPoE PADI + DHCP probe to identify Internet, TR-069, VoIP, and IPTV VLANs without disrupting active traffic.')),
					probeBox,
					E('div', { 'style': 'margin-top:10px;display:flex;flex-wrap:wrap;align-items:center;gap:6px' }, [
						probeBtn, applyUntagBtn, applyTagBtn
					]),
					E('div', { 'style': 'margin-top:10px' }, [
						E('label', { 'style': 'cursor:pointer' }, [
							autoChk,
							_('Auto-probe and apply VLANs on first O5 (only when no Internet VLAN is configured)')
						])
					])
				]),
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('VoIP / IMS Live Status')),
					voipBox
				]),
				mapEl
			]);
		});
	},

	handleSaveApply: function(ev, mode) {
		return this.handleSave(ev).then(function() {
			return ui.changes.apply(mode == '0');
		}).then(function() {
			return fs.exec('/etc/init.d/pon-voip', ['reload']);
		});
	}
});
