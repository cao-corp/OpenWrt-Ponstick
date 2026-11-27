/* SPDX-License-Identifier: GPL-2.0-only */
#include "tr069d.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void json_escape(FILE *f, const char *s)
{
	fputc('"', f);
	for (const char *p = s ? s : ""; *p; p++) {
		if (*p == '"' || *p == '\\')
			fputc('\\', f);
		else if (*p == '\n' || *p == '\r')
			continue;
		fputc(*p, f);
	}
	fputc('"', f);
}

static void write_wan_json_file(const char *path, const struct tr069_runtime *rt,
				bool full_status)
{
	char tmp[192];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return;

	if (full_status) {
		fprintf(f, "{\n");
		fprintf(f, "  \"online\": %s,\n", rt->online ? "true" : "false");
		fprintf(f, "  \"acs_url\": "); json_escape(f, rt->cfg.acs_url); fprintf(f, ",\n");
		fprintf(f, "  \"conn_req_url\": "); json_escape(f, rt->conn_req_url); fprintf(f, ",\n");
		fprintf(f, "  \"local_ip\": "); json_escape(f, rt->local_ip); fprintf(f, ",\n");
		fprintf(f, "  \"last_inform_ts\": %ld,\n", (long)rt->last_inform_ts);
		fprintf(f, "  \"next_inform_ts\": %ld,\n", (long)rt->next_inform_ts);
		fprintf(f, "  \"last_inform_event\": "); json_escape(f, rt->last_inform_event); fprintf(f, ",\n");
		fprintf(f, "  \"last_result\": "); json_escape(f, rt->last_result); fprintf(f, ",\n");
		fprintf(f, "  \"last_rpc\": "); json_escape(f, rt->last_rpc); fprintf(f, ",\n");
		fprintf(f, "  \"inform_ok\": %u,\n", rt->inform_ok_cnt);
		fprintf(f, "  \"inform_err\": %u,\n", rt->inform_err_cnt);
		fprintf(f, "  \"periodic_enable\": %s,\n", rt->cfg.periodic_enable ? "true" : "false");
		fprintf(f, "  \"periodic_interval\": %u,\n", rt->cfg.periodic_interval);
		fprintf(f, "  \"userinfo_status\": %d,\n", rt->userinfo_status);
		fprintf(f, "  \"userinfo_result\": %d,\n", rt->userinfo_result);
		fprintf(f, "  \"auto_apply_vlan\": %s,\n", rt->cfg.auto_apply_vlan ? "true" : "false");
		fprintf(f, "  \"allow_reboot\": %s,\n", rt->cfg.allow_reboot ? "true" : "false");
		fprintf(f, "  \"provisioning_code\": "); json_escape(f, rt->cfg.provisioning_code); fprintf(f, ",\n");
		fprintf(f, "  \"voip_proxy\": "); json_escape(f, rt->voip.proxy_server[0] ? rt->voip.proxy_server : rt->voip.outbound_proxy); fprintf(f, ",\n");
		fprintf(f, "  \"voip_domain\": "); json_escape(f, rt->voip.domain); fprintf(f, ",\n");
		fprintf(f, "  \"voip_user\": "); json_escape(f, rt->voip.directory_number); fprintf(f, ",\n");
		fprintf(f, "  \"wan_connections\": [\n");
	} else {
		fprintf(f, "{\"wan_connections\":[\n");
	}

	bool first = true;
	for (int i = 0; i < TR069_MAX_WAN_DEVS; i++) {
		const struct tr069_wan_dev *d = &rt->wan_devs[i];
		if (!d->in_use)
			continue;
		for (int j = 0; j < TR069_MAX_WAN_CONNS; j++) {
			const struct tr069_wan_conn *c = &d->conns[j];
			if (!c->in_use)
				continue;
			if (!first)
				fprintf(f, ",\n");
			first = false;
			int32_t vid = (c->vlan_id >= 0) ? c->vlan_id : d->link_vlan;
			int8_t pcp = (c->pcp >= 0) ? c->pcp : d->link_pcp;
			fprintf(f, "    {\"dev\":%u,\"conn\":%u,\"type\":\"%s\","
				"\"enable\":%s,\"service_list\":",
				d->inst_id, c->inst_id,
				c->is_ppp ? "PPP" : "IP",
				c->enable ? "true" : "false");
			json_escape(f, c->service_list);
			fprintf(f, ",\"conn_type\":");
			json_escape(f, c->conn_type);
			fprintf(f, ",\"vlan_mode\":");
			json_escape(f, c->vlan_mode);
			fprintf(f, ",\"vlan\":%d,\"pcp\":%d,\"mcast_vlan\":%d}",
				vid, (int)pcp, c->mcast_vlan);
		}
	}
	fprintf(f, "\n  ]\n}\n");
	fclose(f);
	rename(tmp, path);
}

void tr069_status_write(const struct tr069_runtime *rt)
{
	const char *status_path = rt->cfg.status_json[0] ?
				  rt->cfg.status_json : TR069_STATUS_JSON;
	const char *state_dir = rt->cfg.state_dir[0] ?
				rt->cfg.state_dir : TR069_STATE_DIR;
	mkdir("/var/run/omci-ng", 0755);
	mkdir(state_dir, 0755);

	write_wan_json_file(status_path, rt, true);

	char cache_path[192];
	snprintf(cache_path, sizeof(cache_path), "%s/wan_table.json", state_dir);
	write_wan_json_file(cache_path, rt, false);
}

static int run_uci_set(const char *key, const char *val)
{
	char esc[320];
	size_t o = 0;
	for (const char *p = val ? val : ""; *p && o + 5 < sizeof(esc); p++) {
		if (*p == '\'') {
			memcpy(esc + o, "'\\''", 4);
			o += 4;
		} else if (*p == '\n' || *p == '\r') {
			continue;
		} else {
			esc[o++] = *p;
		}
	}
	esc[o] = '\0';
	char cmd[512];
	snprintf(cmd, sizeof(cmd), "uci set %s='%s'", key, esc);
	return system(cmd);
}

int tr069_mgmt_persist(struct tr069_runtime *rt)
{
	if (rt->cfg.dry_run)
		return 0;
	char buf[32];
	snprintf(buf, sizeof(buf), "%u", rt->cfg.periodic_interval);
	run_uci_set("tr069.main.periodic_interval", buf);
	run_uci_set("tr069.main.periodic_enable", rt->cfg.periodic_enable ? "1" : "0");
	(void)system("uci commit tr069");
	tr069_log("INFO", "Persisted ACS heartbeat settings: enable=%d interval=%us",
		  rt->cfg.periodic_enable ? 1 : 0, rt->cfg.periodic_interval);
	return 0;
}

int tr069_voip_apply(struct tr069_runtime *rt)
{
	const char *proxy = rt->voip.proxy_server[0] ? rt->voip.proxy_server :
			    rt->voip.outbound_proxy[0] ? rt->voip.outbound_proxy :
			    rt->voip.registrar_server;
	uint16_t port = rt->voip.proxy_port ? rt->voip.proxy_port :
			rt->voip.outbound_port ? rt->voip.outbound_port :
			rt->voip.registrar_port ? rt->voip.registrar_port : 5060;

	tr069_status_write(rt);
	tr069_log("INFO",
		  "ACS TR-104 VoIP received: proxy=%s:%u domain=%s user=%s auth=%s",
		  proxy, (unsigned)port, rt->voip.domain,
		  rt->voip.directory_number, rt->voip.auth_user);

	if (rt->cfg.dry_run)
		return 0;

	bool changed = false;
	if (proxy[0]) {
		run_uci_set("pon_voip.main.sip_proxy", proxy);
		char pbuf[16];
		snprintf(pbuf, sizeof(pbuf), "%u", (unsigned)port);
		run_uci_set("pon_voip.main.sip_proxy_port", pbuf);
		changed = true;
	}
	if (rt->voip.domain[0]) {
		run_uci_set("pon_voip.main.sip_domain", rt->voip.domain);
		changed = true;
	}
	if (rt->voip.directory_number[0]) {
		run_uci_set("pon_voip.main.ims_user", rt->voip.directory_number);
		changed = true;
	}
	if (rt->voip.auth_user[0]) {
		run_uci_set("pon_voip.main.ims_auth_user", rt->voip.auth_user);
		changed = true;
	}
	if (rt->voip.auth_pass[0]) {
		run_uci_set("pon_voip.main.ims_pass", rt->voip.auth_pass);
		changed = true;
	}
	if (rt->voip.h248_dirty) {
		if (rt->voip.h248_mgc[0]) {
			run_uci_set("pon_voip.main.h248_mgc", rt->voip.h248_mgc);
			char pbuf[16];
			snprintf(pbuf, sizeof(pbuf), "%u",
				 (unsigned)(rt->voip.h248_mgc_port ? rt->voip.h248_mgc_port : 2944));
			run_uci_set("pon_voip.main.h248_mgc_port", pbuf);
			run_uci_set("pon_voip.main.gateway_mode", "h248");
			changed = true;
		}
		if (rt->voip.h248_mgc_bak[0]) {
			run_uci_set("pon_voip.main.h248_mgc_backup", rt->voip.h248_mgc_bak);
			changed = true;
		}
		if (rt->voip.h248_mid[0]) {
			run_uci_set("pon_voip.main.h248_mid", rt->voip.h248_mid);
			changed = true;
		}
		if (rt->voip.h248_term[0]) {
			run_uci_set("pon_voip.main.h248_term", rt->voip.h248_term);
			changed = true;
		}
		if (rt->voip.h248_rtp_prefix[0]) {
			run_uci_set("pon_voip.main.h248_rtp_prefix", rt->voip.h248_rtp_prefix);
			changed = true;
		}
		rt->voip.h248_dirty = false;
	}
	if (changed) {
		(void)system("uci commit pon_voip");
		(void)system("[ \"$(uci -q get pon_voip.main.enabled)\" = \"1\" ] && /etc/init.d/pon-voip reload >/dev/null 2>&1 || true");
		tr069_log("INFO", "Synced ACS TR-104 SIP/H.248 settings into pon_voip");
	}
	return 0;
}

static bool safe_host_str(const char *s)
{
	if (!s || !s[0] || strlen(s) > 120)
		return false;
	for (const char *p = s; *p; p++) {
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
		      (*p >= '0' && *p <= '9') || *p == '.' || *p == '-' || *p == ':'))
			return false;
	}
	return true;
}

void tr069_run_diagnostics(struct tr069_runtime *rt)
{
	if (rt->ping.pending) {
		rt->ping.pending = false;
		rt->ping.success_cnt = 0;
		rt->ping.failure_cnt = 0;
		rt->ping.min_ms = rt->ping.avg_ms = rt->ping.max_ms = 0;
		if (!safe_host_str(rt->ping.host)) {
			snprintf(rt->ping.state, sizeof(rt->ping.state), "Error_CannotResolveHostName");
			return;
		}
		uint32_t reps = (rt->ping.reps >= 1 && rt->ping.reps <= 10) ? rt->ping.reps : 4;
		uint32_t wsec = (rt->ping.timeout_ms >= 1000) ? (rt->ping.timeout_ms / 1000) : 2;
		if (wsec > 5) wsec = 5;
		char cmd[256];
		snprintf(cmd, sizeof(cmd), "ping -I %s -c %u -W %u %s 2>&1",
			 rt->cfg.ifname[0] ? rt->cfg.ifname : "pon_mgmt",
			 reps, wsec, rt->ping.host);
		FILE *p = popen(cmd, "r");
		if (p) {
			char line[256];
			while (fgets(line, sizeof(line), p)) {
				unsigned int tx = 0, rx = 0;
				double mn = 0, av = 0, mx = 0;
				if (sscanf(line, "%u packets transmitted, %u packets received", &tx, &rx) == 2 ||
				    sscanf(line, "%u packets transmitted, %u received", &tx, &rx) == 2) {
					rt->ping.success_cnt = rx;
					rt->ping.failure_cnt = (tx > rx) ? (tx - rx) : 0;
				} else if (strstr(line, "min/avg/max") &&
					   sscanf(strchr(line, '=') + 1, " %lf/%lf/%lf", &mn, &av, &mx) == 3) {
					rt->ping.min_ms = (uint32_t)(mn + 0.5);
					rt->ping.avg_ms = (uint32_t)(av + 0.5);
					rt->ping.max_ms = (uint32_t)(mx + 0.5);
				}
			}
			pclose(p);
		}
		snprintf(rt->ping.state, sizeof(rt->ping.state), "Complete");
		tr069_log("INFO", "IPPingDiagnostics(%s): ok=%u fail=%u rtt=%u/%u/%ums",
			  rt->ping.host, rt->ping.success_cnt, rt->ping.failure_cnt,
			  rt->ping.min_ms, rt->ping.avg_ms, rt->ping.max_ms);
	}

	if (rt->trace.pending) {
		rt->trace.pending = false;
		rt->trace.hop_cnt = 0;
		rt->trace.resp_ms = 0;
		if (!safe_host_str(rt->trace.host)) {
			snprintf(rt->trace.state, sizeof(rt->trace.state), "Error_CannotResolveHostName");
			return;
		}
		uint32_t mh = (rt->trace.max_hops >= 1 && rt->trace.max_hops <= 30) ? rt->trace.max_hops : 15;
		char cmd[256];
		snprintf(cmd, sizeof(cmd), "traceroute -n -i %s -m %u -w 2 -q 1 %s 2>&1",
			 rt->cfg.ifname[0] ? rt->cfg.ifname : "pon_mgmt", mh, rt->trace.host);
		FILE *p = popen(cmd, "r");
		if (p) {
			char line[256];
			while (fgets(line, sizeof(line), p)) {
				unsigned int hop = 0;
				if (sscanf(line, " %u ", &hop) == 1 && hop > rt->trace.hop_cnt)
					rt->trace.hop_cnt = hop;
			}
			pclose(p);
		}
		snprintf(rt->trace.state, sizeof(rt->trace.state), "Complete");
		tr069_log("INFO", "TraceRouteDiagnostics(%s): hops=%u", rt->trace.host, rt->trace.hop_cnt);
	}
}

int tr069_wan_apply(struct tr069_runtime *rt)
{
	char mcast_spec[64] = "";
	char tvlan_spec[256] = "";
	int32_t mgmt_vid = -1;
	int32_t voip_vid = -1;
	int8_t voip_pcp = -1;

	for (int i = 0; i < TR069_MAX_WAN_DEVS; i++) {
		const struct tr069_wan_dev *d = &rt->wan_devs[i];
		if (!d->in_use)
			continue;
		for (int j = 0; j < TR069_MAX_WAN_CONNS; j++) {
			const struct tr069_wan_conn *c = &d->conns[j];
			if (!c->in_use || !c->enable)
				continue;
			int32_t vid = (c->vlan_id >= 0) ? c->vlan_id : d->link_vlan;
			int8_t pcp = (c->pcp >= 0) ? c->pcp : d->link_pcp;
			if (vid < 1 || vid > 4094)
				continue;

			if (strstr(c->service_list, "TR069")) {
				mgmt_vid = vid;
			}
			if (strstr(c->service_list, "VOIP") ||
			    strstr(c->service_list, "VOICE")) {
				voip_vid = vid;
				voip_pcp = pcp;
			}
			/* IPTV / OTHER multicast VLAN mapping: <auth_vid>[@<pcp>]:<mcast_vid> */
			if (c->mcast_vlan >= 1 && c->mcast_vlan <= 4094 &&
			    !mcast_spec[0]) {
				if (pcp >= 0 && pcp <= 7)
					snprintf(mcast_spec, sizeof(mcast_spec),
						 "%d@%d:%d", vid, (int)pcp,
						 c->mcast_vlan);
				else
					snprintf(mcast_spec, sizeof(mcast_spec),
						 "%d:%d", vid, c->mcast_vlan);
			}
			/* Record non-TR069 data VLANs with explicit PCP if needed */
			if (!strstr(c->service_list, "TR069") &&
			    (strstr(c->service_list, "INTERNET") ||
			     strstr(c->service_list, "OTHER") ||
			     strstr(c->service_list, "IPTV") ||
			     strstr(c->service_list, "VOIP"))) {
				char entry[32];
				if (pcp >= 0 && pcp <= 7)
					snprintf(entry, sizeof(entry), "%d:%d@%d",
						 vid, vid, (int)pcp);
				else
					snprintf(entry, sizeof(entry), "%d:%d",
						 vid, vid);
				if (strlen(tvlan_spec) + strlen(entry) + 2 < sizeof(tvlan_spec)) {
					if (tvlan_spec[0])
						strcat(tvlan_spec, ",");
					strcat(tvlan_spec, entry);
				}
			}
		}
	}

	rt->wan_updates_cnt++;
	tr069_status_write(rt);

	tr069_log("INFO",
		  "ACS WAN table parsed: mgmt_vlan=%d mcast_vlan='%s' tvlan='%s' (auto_apply=%d)",
		  mgmt_vid, mcast_spec, tvlan_spec, rt->cfg.auto_apply_vlan);

	if (!rt->cfg.auto_apply_vlan || rt->cfg.dry_run)
		return 0;

	bool changed = false;
	if (mcast_spec[0]) {
		run_uci_set("gpon.onu.mcast_vlan", mcast_spec);
		changed = true;
	}
	if (tvlan_spec[0]) {
		run_uci_set("gpon.onu.tvlan", tvlan_spec);
		changed = true;
	}
	if (changed) {
		(void)system("uci commit gpon");
		(void)system("/usr/sbin/config_onu reload >/dev/null 2>&1");
		tr069_log("INFO", "Applied ACS VLAN table to gpon.onu and reloaded config_onu");
	}
	if (voip_vid >= 1 && voip_vid <= 4094) {
		char vbuf[16];
		snprintf(vbuf, sizeof(vbuf), "%d", voip_vid);
		run_uci_set("pon_voip.main.voip_vlan", vbuf);
		if (voip_pcp >= 0 && voip_pcp <= 7) {
			snprintf(vbuf, sizeof(vbuf), "%d", (int)voip_pcp);
			run_uci_set("pon_voip.main.voip_pcp", vbuf);
		}
		(void)system("uci commit pon_voip");
		tr069_log("INFO", "Synced ACS VoIP VLAN %d (PCP %d) into pon_voip",
			  voip_vid, (int)voip_pcp);
	}
	return 0;
}
