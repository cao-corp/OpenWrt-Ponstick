/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_intent.h — the LOCAL INTENT's grammar: gpon.onu.uvlan, gpon.onu.tvlan, gpon.onu.mgmt_vlan and gpon.onu.mcast_vlan as omcid reads them (TASKS
 * #672, W970 §1.1). ONE parser for every reader and every writer: omcid (omcid_config.c omcid_cfg_resolve, every configuration
 * load) and the option registry's validator (gpon_keys.c gk_check — config_onu's bring-up and apply, the agent API, LuCI's rpcd,
 * W1023). Until W1023 the parser lived in omcid_svc.c only, so no writer could refuse a text omcid would refuse: `omng agent try`
 * accepted uvlan=banana and refused it only after it was applied (W1022 50, 51). PURE (host + mips). */
#ifndef OMNG_INTENT_H
#define OMNG_INTENT_H
#include "base/base.h"

/* one VLAN mapping of the local intent: from_vid 0 = untagged; pcp -1 = any (from) / copy (to); to_pcp 15 = no tag (uvlan /
 * tvlan "u": the frame leaves untagged, to_vid 0). uvlan N = {0, N, -1, 0}: untagged in, VID N priority 0 out */
struct omcid_vid_map { u16 from_vid, to_vid; s8 from_pcp, to_pcp; };
#define OMCID_INTENT_TR_MAX 16u
#define OMCID_INTENT_HOST_MAX 8u
/* the grammar's bounds (W1025: the option registry's form column — `config_onu keys` — hands them to LuCI's validator):
 * a VID 0..OMCID_INTENT_VID_MAX (mgmt_vlan from OMCID_INTENT_MGMT_MIN), a priority 0..OMCID_INTENT_PCP_MAX (the top value =
 * any / copy) */
#define OMCID_INTENT_VID_MAX 4094u
#define OMCID_INTENT_MGMT_MIN 1u
#define OMCID_INTENT_PCP_MAX 8u
/* W1010: a part of the option texts the parse did not use (the Service Map's local.refused[]): the option, the text (cut to fit)
 * and why. At most OMCID_INTENT_REF_MAX are kept (the first ones) */
#define OMCID_INTENT_REF_MAX 4u
struct omcid_intent_ref { char opt[16], text[28], why[80]; };
/* the local intent: gpon.onu.uvlan (one untagged <-> N row), gpon.onu.tvlan (a[@p]:b[@q],… — one row each), gpon.onu.mgmt_vlan
 * (the management VID, 0 = off), gpon.onu.mc_vlan (has_mc: mc_untag = untagged, else VID mc_vid), gpon.onu.mcast_vlan
 * (the VID the router gets the operator's multicast on, 0 = as the OLT set it up; mc_router_pcp -1 = keep / 0..7 = set PCP;
 * mc_olt_vid the operator's multicast VID it applies to, 0 = every one), gpon.onu.igmp_version (mc_igmp_ver 0 = follow OLT, 1..3) */
struct omcid_intent { u8 has_untag; struct omcid_vid_map untag; u8 n_tr; struct omcid_vid_map tr[OMCID_INTENT_TR_MAX];
		      u16 mgmt_vid; u8 n_host_vids; u16 host_vids[OMCID_INTENT_HOST_MAX];
		      u8 has_mc, mc_untag; u16 mc_vid; u16 mc_router_vid, mc_olt_vid; s8 mc_router_pcp; u8 mc_igmp_ver;
		      u8 n_ref; struct omcid_intent_ref ref[OMCID_INTENT_REF_MAX]; };

/* the three option texts as read (NULL or "" = unset) -> *out (always written). The grammar is vi_core.c's (the recipe's
 * user-vlan / vlan-translation / ip-host-port steps): uvlan "u" | 0..4094; tvlan "a[@p]:b[@q],…" with a 0..4094, b 0..4094 |
 * "u", p / q 0..8 (8 = any / copy), at most OMCID_INTENT_TR_MAX groups; mgmt_vlan 1..4094. 0 = parsed; < 0 = a text it
 * refuses (*out holds what parsed: a refused tvlan group is left out, the others kept). */
int  omcid_svc_intent_parse(const char *uvlan, const char *tvlan, const char *mgmt_vlan, struct omcid_intent *out);
/* TASKS #740 (W1160): gpon.onu.mc_vlan into an intent omcid_svc_intent_parse filled — only has_mc / mc_untag / mc_vid and, for a
 * refused text, one ref[] entry are written. "u" = untagged, 0..4094 = that VLAN: uvlan's grammar, so the option registry hands
 * LuCI's validator the same form. NULL, "" or blanks = unset (as the OLT set it up). 0 = parsed; < 0 = refused (left unset) */
int  omcid_svc_intent_parse_mc(const char *mc_vlan, struct omcid_intent *out);

/* gpon.onu.mcast_vlan (user 2026-11-11: the 19.07 firmware's mvlan / mvlansource, written as a tvlan pair) into *out, after
 * omcid_svc_intent_parse (it writes mc_* only and adds to out->ref): "A" = the router gets every multicast VLAN of the
 * operator's as VID A; "A:M" = the same, and the operator's multicast VID M in the profile's dynamic ACL row 0 (19.07: mvlan and mvlansource; router side first, as tvlan); A and M
 * 1..4094. NULL or "" = unset (mc_* 0). 0 = parsed; < 0 = a text it refuses (mc_* left 0). */
int  omcid_intent_mcast_parse(const char *mcast_vlan, struct omcid_intent *out);
int  omcid_intent_igmp_parse(const char *igmp_ver, struct omcid_intent *out);
int  omcid_intent_host_vlans_parse(const char *host_vlans, struct omcid_intent *out);

#endif
