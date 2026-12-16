/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_intent.c — the local intent's grammar (omng_intent.h). Moved verbatim from omcid_svc.c by W1023 so that the option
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

/* a part of an option text not used -> out->ref[] (the first OMCID_INTENT_REF_MAX; the text trimmed and cut to fit) */ /*@ W1010 */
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

static void wrap_conflicts(struct omcid_intent *out, int *rc)
{
	struct omcid_vid_map t[OMCID_INTENT_TR_MAX];
	u32 k = 0, n = out->n_tr;
	memcpy(t, out->tr, n * sizeof t[0]);
	for (u32 i = 0; i < n; i++) {
		const struct omcid_vid_map *m = &t[i];
		const char *why = NULL;
		char w[24];
		if (omcid_vid_map_wrapped(m)) {
			if (out->has_untag)
				why = "untagged frames also set by uvlan: this pair is not used";
			for (u32 j = 0; j < n && !why; j++)
				if (!omcid_vid_map_off(&t[j]) && !omcid_vid_map_wrapped(&t[j]) && t[j].to_pcp != 15 && t[j].to_vid == m->to_vid)
					why = "VLAN also delivered by another pair: this pair is not used";
			for (u32 j = 0; j < k && !why; j++)
				if (omcid_vid_map_wrapped(&out->tr[j]))
					why = "untagged frames named by an earlier pair: this pair is not used";
		}
		if (why) {
			*rc = -1;
			snprintf(w, sizeof w, "u:%u.%u", (unsigned)m->to_vid, (unsigned)m->inner);
			refused(out, "tvlan", w, why);
			continue;
		}
		out->tr[k++] = *m;
	}
	out->n_tr = (u8)k;
}

/* ONE form per VLAN for a pair "R:S.R" (the router's VLAN R carried inside operator VLAN S): it is left out, the other setting
 * standing, when uvlan or another pair already delivers S (plain, translated or with the router's own outer tag), when an
 * earlier "R':S.R'" names S, or when R is the router-side VLAN of another pair (the two would share one rule: the router's
 * frames of VLAN R); each said in ref[]. Run first, so the checks after it never see a pair this one gives way to */
/*@ W1451 R5 (TASKS #822 option 1) */
static void nest_conflicts(struct omcid_intent *out, int *rc)
{
	struct omcid_vid_map t[OMCID_INTENT_TR_MAX];
	u32 k = 0, n = out->n_tr;
	memcpy(t, out->tr, n * sizeof t[0]);
	for (u32 i = 0; i < n; i++) {
		const struct omcid_vid_map *m = &t[i];
		const char *why = NULL;
		char w[24];
		if (omcid_vid_map_nested(m)) {
			if (out->has_untag && out->untag.to_pcp != 15 && out->untag.to_vid == m->to_vid)
				why = "VLAN also delivered by uvlan: this pair is not used";
			for (u32 j = 0; j < n && !why; j++)
				if (!omcid_vid_map_off(&t[j]) && !omcid_vid_map_nested(&t[j]) && t[j].to_pcp != 15 && t[j].to_vid == m->to_vid)
					why = "VLAN also delivered by another pair: this pair is not used";
			for (u32 j = 0; j < k && !why; j++)
				if (omcid_vid_map_nested(&out->tr[j]) && out->tr[j].to_vid == m->to_vid)
					why = "VLAN already named by an earlier pair: this pair is not used";
			for (u32 j = 0; j < n && !why; j++)
				if (j != i && !omcid_vid_map_off(&t[j]) && !omcid_vid_map_stacked(&t[j]) && !omcid_vid_map_nested(&t[j]) &&
				    t[j].from_vid == m->from_vid)
					why = "router VLAN also used by another pair: this pair is not used";
			for (u32 j = 0; j < k && !why; j++)
				if (omcid_vid_map_nested(&out->tr[j]) && out->tr[j].from_vid == m->from_vid)
					why = "router VLAN also used by another pair: this pair is not used";
		}
		if (why) {
			*rc = -1;
			snprintf(w, sizeof w, "%u:%u.%u", (unsigned)m->from_vid, (unsigned)m->to_vid, (unsigned)m->from_vid);
			refused(out, "tvlan", w, why);
			continue;
		}
		out->tr[k++] = *m;
	}
	out->n_tr = (u8)k;
}

/*@ W1451 QQ3: ONE form per operator VLAN — an "S.V:V" whose V uvlan or a pair of another form also delivers, or an earlier "S.V:V"
 * names, is left out, the other delivery standing; each said in ref[] (the Service Map's local.refused[]). Run before
 * off_conflicts (an "x:V" is then judged against the deliveries kept) */
static void stack_conflicts(struct omcid_intent *out, int *rc)
{
	struct omcid_vid_map t[OMCID_INTENT_TR_MAX];
	u32 k = 0, n = out->n_tr;
	memcpy(t, out->tr, n * sizeof t[0]);
	for (u32 i = 0; i < n; i++) {
		const struct omcid_vid_map *m = &t[i];
		const char *why = NULL;
		char w[24];
		if (omcid_vid_map_stacked(m)) {
			if (out->has_untag && out->untag.to_pcp != 15 && out->untag.to_vid == m->to_vid)
				why = "VLAN also delivered by uvlan: this pair is not used";
			for (u32 j = 0; j < n && !why; j++)
				if (!omcid_vid_map_off(&t[j]) && !omcid_vid_map_stacked(&t[j]) && t[j].to_pcp != 15 && t[j].to_vid == m->to_vid)
					why = "VLAN also delivered by another pair: this pair is not used";
			for (u32 j = 0; j < i && !why; j++)
				if (omcid_vid_map_stacked(&t[j]) && t[j].to_vid == m->to_vid)
					why = "VLAN already named by an earlier pair: this pair is not used";
		}
		if (why) {
			*rc = -1;
			snprintf(w, sizeof w, "%u.%u:%u", (unsigned)m->outer, (unsigned)m->from_vid, (unsigned)m->to_vid);
			refused(out, "tvlan", w, why);
			continue;
		}
		out->tr[k++] = *m;
	}
	out->n_tr = (u8)k;
}

/* ONE meaning per operator VLAN — an "x:V" whose V the owner also delivers (a pair R:V with a tag on the operator side, or
 * uvlan V) is left out, the delivery standing (the default: every service reaches the router), and so is a repeated "x:V"; each
 * said in ref[] (the Service Map's local.refused[]) */ /*@ W1437 */
static void off_conflicts(struct omcid_intent *out, int *rc)
{
	u32 k = 0;
	for (u32 i = 0; i < out->n_tr; i++) {
		const struct omcid_vid_map *m = &out->tr[i];
		const char *why = NULL;
		char t[24];
		if (omcid_vid_map_off(m)) {
			if (out->has_untag && out->untag.to_pcp != 15 && out->untag.to_vid == m->to_vid)
				why = "VLAN also delivered by uvlan: this pair is not used";
			for (u32 j = 0; j < out->n_tr && !why; j++)
				if (j != i && !omcid_vid_map_off(&out->tr[j]) && out->tr[j].to_pcp != 15 && out->tr[j].to_vid == m->to_vid)
					why = "VLAN also delivered by another pair: this pair is not used";
			for (u32 j = 0; j < k && !why; j++)
				if (omcid_vid_map_off(&out->tr[j]) && out->tr[j].to_vid == m->to_vid)
					why = "VLAN already named by an earlier x pair: this pair is not used";
		}
		if (why) {
			*rc = -1;
			snprintf(t, sizeof t, "x:%u", (unsigned)m->to_vid);
			refused(out, "tvlan", t, why);
			continue;
		}
		out->tr[k++] = *m;
	}
	out->n_tr = (u8)k;
}

int omcid_svc_intent_parse(const char *uvlan, const char *tvlan, const char *mgmt_vlan, struct omcid_intent *out)
{
	char buf[256];
	int rc = 0;
	u32 v;
	if (!out)
		return -1;
	memset(out, 0, sizeof *out);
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
	/*@ tvlan: "a[@p]:b[@q],…" — a 0..4094, b 0..4094 or "u" (untag), p / q 0..8 (8 = any / copy) (vt_group, vt_row);
	 * "x:V" (W1437) and "S.V:V" (W1451 QQ3, the owner's outer tag) are ours */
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
			trim(g);
			if (!strcmp(g, "x")) {   /* "x:V" — operator VLAN V not delivered (no priority on either side) */ /*@ W1437 */
				u32 dv;
				trim(colon + 1);
				if (!num(colon + 1, OMCID_INTENT_VID_MAX, &dv)) {
					rc = -1;
					refused(out, "tvlan", grp, "not x:VLAN with a VLAN 0-4094: this pair is not used");
					continue;
				}
				m.to_vid = (u16)dv;
				m.from_pcp = OMCID_VID_DROP;
				m.to_pcp = -1;
			} else if (strchr(g, '.')) {   /*@ W1451 QQ3: "S.V:V" — the owner's outer tag S over operator VLAN V */
				char *dot = strchr(g, '.');
				u32 so, vi, vo;
				*dot = 0;
				trim(g);
				trim(dot + 1);
				trim(colon + 1);
				if (!num(g, OMCID_INTENT_VID_MAX, &so) || so < OMCID_INTENT_OUTER_MIN || !num(dot + 1, OMCID_INTENT_VID_MAX, &vi) ||
				    !num(colon + 1, OMCID_INTENT_VID_MAX, &vo) || vi != vo) {
					rc = -1;
					refused(out, "tvlan", grp, "not outer.VLAN:VLAN, outer 1-4094, no priority: this pair is not used");
					continue;
				}
				m.from_vid = m.to_vid = (u16)vo;
				m.from_pcp = m.to_pcp = -1;
				m.outer = (u16)so;
			} else if (!strcmp(g, "u") && strchr(colon + 1, '.')) {
				char *dot = strchr(colon + 1, '.');
				u32 vo, ri;
				*dot = 0;
				trim(colon + 1);
				trim(dot + 1);
				if (!num(colon + 1, OMCID_INTENT_VID_MAX, &vo) || vo < 1u || !num(dot + 1, OMCID_INTENT_VID_MAX, &ri) || ri < 1u) {
					rc = -1;
					refused(out, "tvlan", grp, "not u:outer.VLAN, both 1-4094, no priority: this pair is not used");
					continue;
				}
				m.to_vid = (u16)vo;
				m.inner = (u16)ri;
				m.from_pcp = -1;
				m.to_pcp = 0;
			} else if (strchr(colon + 1, '.')) {
				/* "R:S.R": the router's VLAN R carried inside operator VLAN S (the module adds S towards the operator and
				 * removes it towards the router) */ /*@ W1451 R5 (TASKS #822 option 1) */
				char *dot = strchr(colon + 1, '.');
				u32 ri, so, ro;
				*dot = 0;
				trim(colon + 1);
				trim(dot + 1);
				if (!num(g, OMCID_INTENT_VID_MAX, &ri) || ri < 1u || !num(colon + 1, OMCID_INTENT_VID_MAX, &so) || so < 1u ||
				    !num(dot + 1, OMCID_INTENT_VID_MAX, &ro) || ri != ro || so == ri) {
					rc = -1;
					refused(out, "tvlan", grp, "not VLAN:outer.VLAN, both 1-4094 and different: this pair is not used");
					continue;
				}
				m.from_vid = (u16)ri;
				m.to_vid = (u16)so;
				m.from_pcp = m.to_pcp = -1;
				m.nest = 1;
			} else if (!vid_pcp(g, false, &m.from_vid, &m.from_pcp, &ua) ||
			    !vid_pcp(colon + 1, true, &m.to_vid, &m.to_pcp, &ub)) {
				rc = -1;
				refused(out, "tvlan", grp, "not VLAN 0-4094 (operator side also \"u\"), priority @0-8: this pair is not used");
				continue;
			} else if (ub) {
				m.to_pcp = 15;   /* "u": no tag added (vt_row's b_prio 0xf) */
			}
			if (out->n_tr >= OMCID_INTENT_TR_MAX) {
				/* the 17th pair and every later one are left out, the first 16 kept — said, not silent */ /*@ W1010 */
				rc = -1;
				refused(out, "tvlan", grp, "more than 16 pairs: this pair and every later one are not used");
				break;
			}
			out->tr[out->n_tr++] = m;
		}
		wrap_conflicts(out, &rc);
		nest_conflicts(out, &rc);
		stack_conflicts(out, &rc);
		off_conflicts(out, &rc);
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

/* mc_vlan (TASKS #740 + A[@P]:M mvlansource + W1437): "u" = untagged; "x" = not delivered;
 * N[@P][:M] = router auth VLAN N (0..4094), optional egress PCP @0..7, optional OLT multicast source VLAN :M (1..4094, writes ME 309 DACL row 0) */
int omcid_svc_intent_parse_mc(const char *mc_vlan, struct omcid_intent *out)
{
	char buf[64];
	u32 v, m = 0;
	if (!out)
		return -1;
	out->has_mc = out->mc_untag = out->mc_off = 0;
	out->mc_vid = 0;
	out->mc_olt_vid = 0;
	out->mc_pcp = -1;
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
	if (!strcmp(buf, "x")) {
		out->has_mc = out->mc_off = 1;
		return 0;
	}
	char *colon = strchr(buf, ':');
	if (colon) {
		*colon = '\0';
		char *ms = colon + 1;
		trim(ms);
		if (!num(ms, OMCID_INTENT_VID_MAX, &m) || m < 1u) {
			*colon = ':';
			refused(out, "mc_vlan", buf, "source VLAN after : must be 1-4094: the TV stays as the OLT set it up");
			return -1;
		}
	}
	trim(buf);
	char *at = strchr(buf, '@');
	if (at) {
		*at = '\0';
		u32 p = 0;
		if (!num(at + 1, 7u, &p)) {
			*at = '@';
			refused(out, "mc_vlan", buf, "PCP after @ must be 0-7: the TV stays as the OLT set it up");
			return -1;
		}
		out->mc_pcp = (s8)p;
	}
	if (num(buf, OMCID_INTENT_VID_MAX, &v)) {
		out->has_mc = 1;
		out->mc_vid = (u16)v;
		out->mc_olt_vid = (u16)m;
		return 0;
	}
	out->mc_pcp = -1;
	refused(out, "mc_vlan", buf, "not a VLAN 0-4094[@0-7][:1-4094], \"u\" or \"x\": the TV stays as the OLT set it up");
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
