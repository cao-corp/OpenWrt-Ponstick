'use strict';
'require view';
'require form';
'require fs';
'require uci';
'require ui';
'require poll';

function readStatus() {
	return Promise.all([
		fs.read_direct('/var/run/omci-ng/tr069.json').then(function(s) {
			try { return JSON.parse(s); } catch (e) { return null; }
		}).catch(function() { return null; }),
		fs.read_direct('/var/run/omci-ng/tr069_opt43_url').then(function(s) {
			return (s || '').trim();
		}).catch(function() { return ''; })
	]);
}

function fmtTs(ts) {
	if (!ts || ts <= 0)
		return '-';
	try {
		return new Date(ts * 1000).toLocaleString();
	} catch (e) {
		return String(ts);
	}
}

function renderStatusBox(st, opt43) {
	var rows = [];
	if (!st) {
		rows.push(E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td', 'colspan': '2' },
				_('TR-069 daemon is not running or has not completed an Inform session yet.'))
		]));
	} else {
		var badge = st.online
			? E('span', { 'style': 'color:#16a34a;font-weight:600' }, _('Online'))
			: E('span', { 'style': 'color:#dc2626;font-weight:600' }, _('Offline'));
		var regText = (st.userinfo_status === 0 && st.userinfo_result === 1)
			? _('Registered & Provisioned (Status=0, Result=1)')
			: 'Status=' + st.userinfo_status + ', Result=' + st.userinfo_result;
		var pairs = [
			[_('Connection Status'), badge],
			[_('ACS URL'), st.acs_url || (opt43 ? opt43 + ' (DHCP Option 43)' : '-')],
			[_('Management IP'), st.local_ip || '-'],
			[_('Connection Request URL'), st.conn_req_url || '-'],
			[_('Last Inform'), fmtTs(st.last_inform_ts) + (st.last_inform_event ? ' (' + st.last_inform_event + ')' : '')],
			[_('Periodic Heartbeat'), (st.periodic_enable === false ? _('Disabled') : (_('Every %ds').format(st.periodic_interval || 43200) + (st.next_inform_ts > 0 ? (' — ' + _('Next') + ': ' + fmtTs(st.next_inform_ts)) : '')))],
			[_('Last Result / RPC'), (st.last_result || '-') + (st.last_rpc ? ' / ' + st.last_rpc : '')],
			[_('Inform Counters'), _('OK') + ': ' + (st.inform_ok || 0) + ' / ' + _('Error') + ': ' + (st.inform_err || 0)],
			[_('ITMS Registration'), regText]
		];
		pairs.forEach(function(p) {
			rows.push(E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td left', 'style': 'width:32%;font-weight:500' }, p[0]),
				E('td', { 'class': 'td left' }, p[1])
			]));
		});
	}

	var wanRows = [
		E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Instance')),
			E('th', { 'class': 'th' }, _('Service')),
			E('th', { 'class': 'th' }, _('Connection Type')),
			E('th', { 'class': 'th' }, _('VLAN')),
			E('th', { 'class': 'th' }, _('PCP')),
			E('th', { 'class': 'th' }, _('Multicast VLAN')),
			E('th', { 'class': 'th' }, _('Enabled'))
		])
	];
	var wans = (st && Array.isArray(st.wan_connections)) ? st.wan_connections : [];
	if (wans.length === 0) {
		wanRows.push(E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td center', 'colspan': '7' }, _('No WAN/VLAN entries provisioned by ACS yet.'))
		]));
	} else {
		wans.forEach(function(w) {
			wanRows.push(E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td' }, 'WCD.' + w.dev + '.' + w.type + '.' + w.conn),
				E('td', { 'class': 'td' }, w.service_list || '-'),
				E('td', { 'class': 'td' }, w.conn_type || '-'),
				E('td', { 'class': 'td' }, w.vlan >= 0 ? String(w.vlan) : '-'),
				E('td', { 'class': 'td' }, w.pcp >= 0 ? String(w.pcp) : '-'),
				E('td', { 'class': 'td' }, w.mcast_vlan >= 0 ? String(w.mcast_vlan) : '-'),
				E('td', { 'class': 'td' }, w.enable ? _('Yes') : _('No'))
			]));
		});
	}

	return E('div', {}, [
		E('h3', {}, _('TR-069 Runtime Status')),
		E('table', { 'class': 'table' }, rows),
		E('div', { 'style': 'margin:10px 0 18px 0;display:flex;gap:8px;flex-wrap:wrap' }, [
			E('button', {
				'class': 'btn cbi-button cbi-button-action',
				'click': ui.createHandlerFn(this, function() {
					return fs.exec('/usr/sbin/tr069-ctl', ['inform']).then(function() {
						ui.addNotification(null, E('p', _('Triggered immediate TR-069 Inform.')));
					}).catch(function(e) {
						ui.addNotification(null, E('p', _('Failed to trigger Inform: %s').format(e.message || e)), 'error');
					});
				})
			}, _('Inform Now')),
			E('button', {
				'class': 'btn cbi-button cbi-button-apply',
				'click': ui.createHandlerFn(this, function() {
					return fs.exec('/usr/sbin/tr069-ctl', ['apply']).then(function() {
						ui.addNotification(null, E('p', _('Applied ACS VLAN table to ONU configuration.')));
					}).catch(function(e) {
						ui.addNotification(null, E('p', _('Failed to apply VLAN table: %s').format(e.message || e)), 'error');
					});
				})
			}, _('Apply ACS VLAN Table'))
		]),
		E('h3', {}, _('ACS Provisioned WAN / VLAN Table')),
		E('table', { 'class': 'table' }, wanRows)
	]);
}

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('tr069').catch(function() {}),
			readStatus()
		]);
	},

	render: function(data) {
		var st = data[1][0];
		var opt43 = data[1][1];
		var statusWrap = E('div', { 'class': 'cbi-section', 'id': 'tr069-status-wrap' }, [
			renderStatusBox(st, opt43)
		]);

		poll.add(function() {
			return readStatus().then(function(res) {
				var el = document.getElementById('tr069-status-wrap');
				if (el) {
					el.innerHTML = '';
					el.appendChild(renderStatusBox(res[0], res[1]));
				}
			});
		}, 5);

		var m = new form.Map('tr069', _('TR-069 (CWMP)'),
			_('Lightweight TR-069 client for ISP auto-provisioning (WAN/VLAN table), optical telemetry, and remote management (7547 ConnectionRequest / Reboot). Ensure Management VLAN (pon_mgmt) is configured on the ONU Configuration page.'));

		var s = m.section(form.NamedSection, 'main', 'tr069', _('TR-069 Settings'));
		s.addremove = false;

		var o = s.option(form.Flag, 'enabled', _('Enable TR-069'));
		o.rmempty = false;

		var PRESETS = {
			ct_js: {
				profile: 'ct',
				acs_url: 'http://devacs.edatahome.com:9090/ACS-server/ACS',
				acs_user: 'hgw',
				conn_req_port: '7547',
				conn_req_path: '/tr069',
				conn_req_user: 'itms',
				periodic_interval: '43200',
				hint: _('China Telecom (Jiangsu): Management VLAN 45 (PCP 7), DHCP IPv4. ACS/CR passwords are per-device (hgw********/itms********).')
			},
			cmcc_js: {
				profile: 'cmcc',
				acs_url: 'http://szjt.js.chinamobile.com:8012',
				acs_user: '',
				conn_req_port: '58000',
				conn_req_path: '/',
				conn_req_user: '',
				periodic_interval: '43200',
				hint: _('China Mobile (Jiangsu): Management VLAN 4015 (PCP 6), DHCP IPv4. ACS/CR usernames & passwords are per-device (cpe********/RMS********).')
			},
			cu_js: {
				profile: 'cu',
				acs_url: 'http://rms.chinaunicom.com:9090/RMS-server/RMS',
				acs_user: 'cpe',
				conn_req_port: '58000',
				conn_req_path: '/tr069',
				conn_req_user: 'rms',
				periodic_interval: '43200',
				hint: _('China Unicom (Jiangsu): Management VLAN 45, DHCP IPv4. Adjust Connection Request path/passwords from your original ONT if required.')
			}
		};

		var presetOpt = s.option(form.ListValue, '_preset', _('Quick Preset'),
			_('Select an operator preset to pre-fill common fields, or choose Custom to configure everything manually.'));
		presetOpt.value('custom', _('Custom'));
		presetOpt.value('ct_js', _('China Telecom (Jiangsu / Changzhou)'));
		presetOpt.value('cmcc_js', _('China Mobile (Jiangsu)'));
		presetOpt.value('cu_js', _('China Unicom (Jiangsu / Changzhou)'));
		presetOpt.cfgvalue = function(section_id) {
			var curUrl = uci.get('tr069', section_id, 'acs_url') || '';
			var curProf = uci.get('tr069', section_id, 'profile') || '';
			for (var k in PRESETS) {
				if (PRESETS[k].acs_url === curUrl && PRESETS[k].profile === curProf)
					return k;
			}
			return 'custom';
		};
		presetOpt.write = function() {};
		presetOpt.remove = function() {};
		presetOpt.onchange = function(ev, section_id, value) {
			var p = PRESETS[value];
			if (!p)
				return;
			var setField = function(name, val) {
				var opt = s.children.find(function(c) { return c.option === name; });
				if (!opt)
					return;
				var uiEl = opt.getUIElement(section_id);
				if (uiEl)
					uiEl.setValue(val);
			};
			setField('profile', p.profile);
			setField('acs_url', p.acs_url);
			if (p.acs_user)
				setField('acs_user', p.acs_user);
			setField('conn_req_port', p.conn_req_port);
			setField('conn_req_path', p.conn_req_path);
			if (p.conn_req_user)
				setField('conn_req_user', p.conn_req_user);
			setField('periodic_interval', p.periodic_interval);
			ui.addNotification(null, E('p', p.hint), 'info');
		};

		o = s.option(form.ListValue, 'profile', _('Operator Profile'));
		o.value('ct', _('China Telecom (X_CT-COM)'));
		o.value('cu', _('China Unicom (X_CU)'));
		o.value('cmcc', _('China Mobile (X_CMCC)'));
		o.value('generic', _('Generic TR-098'));
		o.default = 'ct';

		o = s.option(form.Value, 'ifname', _('Management Interface'),
			_('Network interface bound to the TR-069 VLAN (default: pon_mgmt).'));
		o.default = 'pon_mgmt';

		o = s.option(form.Value, 'acs_url', _('ACS URL'),
			_('Leave empty to auto-discover from DHCP Option 43 on the management interface.'));
		o.placeholder = 'http://devacs.edatahome.com:9090/ACS-server/ACS';

		o = s.option(form.Value, 'acs_user', _('ACS Username'));
		o.placeholder = 'hgw';

		o = s.option(form.Value, 'acs_pass', _('ACS Password'));
		o.password = true;

		o = s.option(form.Value, 'conn_req_port', _('Connection Request Port'));
		o.datatype = 'port';
		o.default = '7547';

		o = s.option(form.Value, 'conn_req_path', _('Connection Request Path'));
		o.default = '/tr069';

		o = s.option(form.Value, 'conn_req_user', _('Connection Request Username'));
		o.placeholder = 'itms';

		o = s.option(form.Value, 'conn_req_pass', _('Connection Request Password'));
		o.password = true;

		o = s.option(form.Value, 'periodic_interval', _('Periodic Inform Interval (s)'));
		o.datatype = 'uinteger';
		o.default = '43200';

		o = s.option(form.Flag, 'auto_apply_vlan', _('Auto-Apply ACS VLAN Table'),
			_('Automatically map ACS-provisioned WAN/IPTV multicast VLANs into ONU configuration (gpon.onu) and reload.'));
		o.default = '1';
		o.rmempty = false;

		o = s.option(form.Flag, 'allow_reboot', _('Allow Remote Reboot'),
			_('Allow the ISP management platform to remotely reboot the module via TR-069 Reboot RPC.'));
		o.default = '1';
		o.rmempty = false;

		o = s.option(form.Flag, 'tls_insecure', _('Ignore HTTPS Certificate Errors'),
			_('Skip TLS certificate verification when connecting to an HTTPS ACS with a private operator CA.'));
		o.default = '1';
		o.rmempty = false;

		return m.render().then(function(mapEl) {
			return E('div', {}, [statusWrap, mapEl]);
		});
	}
});
