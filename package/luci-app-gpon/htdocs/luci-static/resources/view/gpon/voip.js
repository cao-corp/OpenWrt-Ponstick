'use strict';
'require view';
'require form';
'require fs';
'require uci';
'require ui';
'require poll';

var VOIP_PRESETS = {
	ct: {
		voip_pcp: '5',
		ims_subnets: '10.0.0.0/8',
		ims_domains: 'ctcims.cn'
	},
	cu: {
		voip_pcp: '5',
		ims_subnets: '10.0.0.0/8',
		ims_domains: 'ims.cu.cn'
	},
	cmcc: {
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
			uci.load('pon_voip').catch(function() {}),
			readJson('/var/run/omci-ng/voip.json')
		]);
	},

	render: function(data) {
		var voipData = data[1];
		var voipBox = E('div', { 'id': 'voip-status-box' }, [ renderVoipBox(voipData) ]);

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
			_('Fills typical PCP, IMS subnet, and IMS domain template. VoIP VLAN varies by region — use VLAN Discovery on ONU Configuration or enter your local VoIP VLAN.'));
		preset.value('', _('-- Custom / Keep Current --'));
		preset.value('ct', _('China Telecom (IMS)'));
		preset.value('cu', _('China Unicom (IMS)'));
		preset.value('cmcc', _('China Mobile (IMS)'));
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

		o = s.option(form.Value, 'voip_vlan', _('VoIP VLAN ID'),
			_('Local carrier VoIP VLAN (varies by province/city; can be auto-filled from ONU Configuration -> Delivery -> VLAN Discovery).'));
		o.datatype = 'range(1,4094)';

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
