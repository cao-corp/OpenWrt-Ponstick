/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_intent.c — the local intent's grammar (omng_intent.h). Moved verbatim from omcid_svc.c by W1023 so that the option
 * registry's validator (gpon_keys.c) and omcid parse ONE grammar. */
#include "omng_intent.h"
#include <stdio.h>
#include <string.h>

static void trim(char *s)
{
	char *a = s, *b;
	while (*a == ' ' || *a == '\t' || *a == '\r' || *a == '\n')
		a++;
	if (a != s)
		memmove(s, a, strlen(a) + 1);
	for (b = s + strlen(s); b > s && (b[-1] == ' ' || b[-1] == '\t' || b[-1] == '\r' || b[-1] == '\n');)
		*--b = 0;
}

/* a decimal number 0..max, the whole (trimmed) text */
static bool num(const char *s, u32 max, u32 *v)
{
	u32 x = 0;
	if (!*s)
		return false;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return false;
		x = x * 10u + (u32)(*s - '0');
		if (x > max)
			return false;
	}
	*v = x;
	return true;
}

/* "V[@P]": V 0..OMCID_INTENT_VID_MAX (or "u" when u_ok), P 0..7 (OMCID_INTENT_PCP_MAX = any / copy -> -1) */
static bool vid_pcp(char *t, bool u_ok, u16 *vid, s8 *pcp, bool *untag)
{
	char *at = strchr(t, '@');
	u32 v, p;
	*pcp = -1;
	*untag = false;
	if (at) {
		*at = 0;
		trim(at + 1);
		if (!num(at + 1, OMCID_INTENT_PCP_MAX, &p))
			return false;
		*pcp = p == OMCID_INTENT_PCP_MAX ? (s8)-1 : (s8)p;
	}
	trim(t);
	if (u_ok && !strcmp(t, "u")) {
		*untag = true;
		*vid = 0;
		return true;
	}
	if (!num(t, OMCID_INTENT_VID_MAX, &v))
		return false;
	*vid = (u16)v;
	return true;
}

/* W1010: a part of an option text not used -> out->ref[] (the first OMCID_INTENT_REF_MAX; the text trimmed and cut to fit) */
static void refused(struct omcid_intent *out, const char *opt, const char *text, const char *why)
{
	struct omcid_intent_ref *r;
	char t[sizeof r->text];
	if (out->n_ref >= OMCID_INTENT_REF_MAX)
		return;
	r = &out->ref[out->n_ref++];
	snprintf(r->opt, sizeof r->opt, "%s", opt);
	snprintf(t, sizeof t, "%s", text);
	trim(t);
	snprintf(r->text, sizeof r->text, "%s", t);
	snprintf(r->why, sizeof r->why, "%s", why);
}

int omcid_svc_intent_parse(const char *uvlan, const char *tvlan, const char *mgmt_vlan, struct omcid_intent *out)
{
	char buf[256];
	int rc = 0;
	u32 v;
	if (!out)
		return -1;
	memset(out, 0, sizeof *out);
	out->mc_router_pcp = -1;
	/* uvlan: "u" = untagged frames pass; N (0..4094) = untagged frames get VID N, priority 0 (vi_core.c uvlan_set) */
	if (uvlan && *uvlan) {
		snprintf(buf, sizeof buf, "%s", uvlan);
		trim(buf);
		if (!strcmp(buf, "u")) {
			out->has_untag = 1;
			out->untag.from_pcp = -1;
			out->untag.to_pcp = 15;
		} else if (num(buf, OMCID_INTENT_VID_MAX, &v)) {
			out->has_untag = 1;
			out->untag.to_vid = (u16)v;
			out->untag.from_pcp = -1;
			out->untag.to_pcp = 0;
		} else if (buf[0]) {
			rc = -1;
			refused(out, "uvlan", buf, "not a VLAN 0-4094 or \"u\": no PVID is set");
		}
	}
	/* tvlan: "a[@p]:b[@q],…" — a 0..4094, b 0..4094 or "u" (untag), p / q 0..8 (8 = any / copy) (vt_group, vt_row) */
	if (tvlan && *tvlan) {
		char *save = NULL, *g;
		snprintf(buf, sizeof buf, "%s", tvlan);
		for (g = strtok_r(buf, ",", &save); g; g = strtok_r(NULL, ",", &save)) {
			char *colon = strchr(g, ':');
			char grp[sizeof out->ref[0].text];
			struct omcid_vid_map m;
			bool ua, ub;
			memset(&m, 0, sizeof m);
			snprintf(grp, sizeof grp, "%s", g);   /* (as written, for a refusal: the parse below cuts it) */
			if (!colon) {
				trim(g);
				if (*g) {
					rc = -1;
					refused(out, "tvlan", grp, "not a pair router:operator: this pair is not used");
				}
				continue;
			}
			*colon = 0;
			if (!vid_pcp(g, false, &m.from_vid, &m.from_pcp, &ua) ||
			    !vid_pcp(colon + 1, true, &m.to_vid, &m.to_pcp, &ub)) {
				rc = -1;
				refused(out, "tvlan", grp, "not VLAN 0-4094 (operator side also \"u\"), priority @0-8: this pair is not used");
				continue;
			}
			if (ub)
				m.to_pcp = 15;   /* "u": no tag added (vt_row's b_prio 0xf) */
			if (out->n_tr >= OMCID_INTENT_TR_MAX) {
				/* W1010: the 17th pair and every later one are left out, the first 16 kept — said, not silent */
				rc = -1;
				refused(out, "tvlan", grp, "more than 16 pairs: this pair and every later one are not used");
				break;
			}
			out->tr[out->n_tr++] = m;
		}
	}
	/* mgmt_vlan: the management VID 1..4094 (ip_host_port) */
	if (mgmt_vlan && *mgmt_vlan) {
		snprintf(buf, sizeof buf, "%s", mgmt_vlan);
		trim(buf);
		if (num(buf, OMCID_INTENT_VID_MAX, &v) && v >= OMCID_INTENT_MGMT_MIN)
			out->mgmt_vid = (u16)v;
		else if (buf[0]) {
			rc = -1;
			refused(out, "mgmt_vlan", buf, "not a VLAN 1-4094: no management VLAN is set");
		}
	}
	return rc;
}

/* mc_vlan (TASKS #740): "u" = the TV reaches the router untagged; N (0..4094) = tagged with VID N */
int omcid_svc_intent_parse_mc(const char *mc_vlan, struct omcid_intent *out)
{
	char buf[64];
	u32 v;
	if (!out)
		return -1;
	out->has_mc = out->mc_untag = 0;
	out->mc_vid = 0;
	if (!mc_vlan || !*mc_vlan)
		return 0;
	snprintf(buf, sizeof buf, "%s", mc_vlan);
	trim(buf);
	if (!buf[0])
		return 0;
	if (!strcmp(buf, "u")) {
		out->has_mc = out->mc_untag = 1;
		return 0;
	}
	if (num(buf, OMCID_INTENT_VID_MAX, &v)) {
		out->has_mc = 1;
		out->mc_vid = (u16)v;
		return 0;
	}
	refused(out, "mc_vlan", buf, "not a VLAN 0-4094 or \"u\": the TV stays as the OLT set it up");
	return -1;
}

int omcid_intent_mcast_parse(const char *mcast_vlan, struct omcid_intent *out)
{
	char buf[64], raw[64], *colon, *at;
	u32 a, m = 0, pv = 0;
	s8 p = -1;
	if (!out)
		return -1;
	out->mc_router_vid = out->mc_olt_vid = 0;
	out->mc_router_pcp = -1;
	if (!mcast_vlan || !*mcast_vlan)
		return 0;
	snprintf(buf, sizeof buf, "%s", mcast_vlan);
	trim(buf);
	if (!buf[0])
		return 0;
	snprintf(raw, sizeof raw, "%s", buf);
	colon = strchr(buf, ':');
	if (colon) {
		*colon = 0;
		trim(colon + 1);
		if (!num(colon + 1, OMCID_INTENT_VID_MAX, &m) || m < OMCID_INTENT_MGMT_MIN)
			goto bad;
	}
	at = strchr(buf, '@');
	if (at) {
		*at = 0;
		trim(at + 1);
		if (!num(at + 1, 7u, &pv))
			goto bad;
		p = (s8)pv;
	}
	trim(buf);
	if (!num(buf, OMCID_INTENT_VID_MAX, &a) || a < OMCID_INTENT_MGMT_MIN)
		goto bad;
	out->mc_router_vid = (u16)a;
	out->mc_router_pcp = p;
	out->mc_olt_vid = (u16)m;
	return 0;
bad:
	refused(out, "mcast_vlan", raw, "not VLAN[@0-7] or router[@0-7]:operator (VLAN 1-4094): multicast keeps the OLT's VLAN");
	return -1;
}

int omcid_intent_igmp_parse(const char *igmp_ver, struct omcid_intent *out)
{
	char buf[32];
	if (!out)
		return -1;
	out->mc_igmp_ver = 0;
	if (!igmp_ver || !*igmp_ver)
		return 0;
	snprintf(buf, sizeof buf, "%s", igmp_ver);
	trim(buf);
	if (!buf[0])
		return 0;
	if ((buf[0] == '1' || buf[0] == '2' || buf[0] == '3') && buf[1] == 0) {
		out->mc_igmp_ver = (u8)(buf[0] - '0');
		return 0;
	}
	refused(out, "igmp_version", buf, "not 1, 2 or 3: IGMP version keeps the OLT's setting");
	return -1;
}

int omcid_intent_host_vlans_parse(const char *host_vlans, struct omcid_intent *out)
{
	char buf[128], *save = NULL, *g;
	int rc = 0;
	if (!out)
		return -1;
	out->n_host_vids = 0;
	if (!host_vlans || !*host_vlans)
		return 0;
	snprintf(buf, sizeof buf, "%s", host_vlans);
	for (g = strtok_r(buf, ",", &save); g; g = strtok_r(NULL, ",", &save)) {
		u32 v = 0;
		bool dup = false;
		trim(g);
		if (!*g)
			continue;
		if (!num(g, OMCID_INTENT_VID_MAX, &v) || v < OMCID_INTENT_MGMT_MIN) {
			rc = -1;
			refused(out, "host_vlans", g, "not a VLAN 1-4094: this VLAN is not used");
			continue;
		}
		if (out->mgmt_vid && (u16)v == out->mgmt_vid)
			continue; /* already terminated untagged on host via mgmt_vlan */
		for (u8 i = 0; i < out->n_host_vids; i++)
			if (out->host_vids[i] == (u16)v) dup = true;
		if (dup)
			continue;
		if (out->n_host_vids >= OMCID_INTENT_HOST_MAX) {
			rc = -1;
			refused(out, "host_vlans", g, "more than 8 VLANs: this VLAN and later ones are not used");
			break;
		}
		out->host_vids[out->n_host_vids++] = (u16)v;
	}
	return rc;
}
