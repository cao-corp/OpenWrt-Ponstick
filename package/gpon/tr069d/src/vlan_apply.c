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
		fprintf(f, "  \"last_inform_event\": "); json_escape(f, rt->last_inform_event); fprintf(f, ",\n");
		fprintf(f, "  \"last_result\": "); json_escape(f, rt->last_result); fprintf(f, ",\n");
		fprintf(f, "  \"last_rpc\": "); json_escape(f, rt->last_rpc); fprintf(f, ",\n");
		fprintf(f, "  \"inform_ok\": %u,\n", rt->inform_ok_cnt);
		fprintf(f, "  \"inform_err\": %u,\n", rt->inform_err_cnt);
		fprintf(f, "  \"periodic_interval\": %u,\n", rt->cfg.periodic_interval);
		fprintf(f, "  \"userinfo_status\": %d,\n", rt->userinfo_status);
		fprintf(f, "  \"userinfo_result\": %d,\n", rt->userinfo_result);
		fprintf(f, "  \"auto_apply_vlan\": %s,\n", rt->cfg.auto_apply_vlan ? "true" : "false");
		fprintf(f, "  \"allow_reboot\": %s,\n", rt->cfg.allow_reboot ? "true" : "false");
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
	char cmd[384];
	snprintf(cmd, sizeof(cmd), "uci set %s='%s'", key, val);
	return system(cmd);
}

int tr069_wan_apply(struct tr069_runtime *rt)
{
	char mcast_spec[64] = "";
	char tvlan_spec[256] = "";
	int32_t mgmt_vid = -1;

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
	return 0;
}
