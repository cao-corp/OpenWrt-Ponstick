/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_intent.h — the LOCAL INTENT's grammar: gpon.onu.uvlan, gpon.onu.tvlan and gpon.onu.mgmt_vlan as omcid reads them (TASKS
 * #672, W970 §1.1). ONE parser for every reader and every writer: omcid (omcid_config.c omcid_cfg_resolve, every configuration
 * load) and the option registry's validator (gpon_keys.c gk_check — config_onu's bring-up and apply, the agent API, LuCI's rpcd,
 * W1023). Until W1023 the parser lived in omcid_svc.c only, so no writer could refuse a text omcid would refuse: `omng agent try`
 * accepted uvlan=banana and refused it only after it was applied (W1022 50, 51). PURE (host + mips). */
#ifndef OMNG_INTENT_H
#define OMNG_INTENT_H
#include "base/base.h"

/*@ one VLAN mapping of the local intent: from_vid 0 = untagged; pcp -1 = any (from) / copy (to); to_pcp 15 = no tag (uvlan /
 * tvlan "u": the frame leaves untagged, to_vid 0). uvlan N = {0, N, -1, 0}: untagged in, VID N priority 0 out.
 * from_pcp OMCID_VID_DROP = a tvlan pair "x:V", the owner's "do not deliver" for operator VLAN V (to_vid V, from_vid 0, to_pcp
 * -1): no router side, so no G.988 row (omcid_place_row_tvlan refuses it) — omcid_place.c / omcid_me_vlan.c cut V at the router
 * port both ways (omcid_place.h R7).
 * outer (W1451 QQ3, TASKS #822; 0 = none): a tvlan pair "S.V:V" — the owner's OUTER TAG: operator VLAN V reaches the router
 * double-tagged, outer S (TPID 0x8100) over V kept inside, and the router's [S, V] frames reach V with S taken off (from_vid =
 * to_vid = V, from_pcp = to_pcp = -1); omcid_place_row_tvlan gives its row, omcid_me_vlan.c its downstream push (R7) */
/* nest (0 = none): a tvlan pair "R:S.R" — the router's VLAN R is carried INSIDE operator VLAN S: towards the operator the module
 * adds an outer tag S (TPID 0x8100) over the router's tag R, towards the router it removes S from the operator's [S, R]. Then
 * from_vid = R, to_vid = S (the operator VLAN the service is keyed on, as for a pair R:V), from_pcp = to_pcp = -1, outer 0. It
 * is a flag of its own so that `outer` keeps meaning an outer tag on the ROUTER's side for every reader of it */
/*@ W1451 R5 (TASKS #822 option 1, #889 (b)): omcid_place_row_tvlan gives its row, omcid_me_vlan.c its downstream removal (R7) */
struct omcid_vid_map { u16 from_vid, to_vid; s8 from_pcp, to_pcp; u16 outer; u8 nest; u16 inner; };
static inline bool omcid_vid_map_wrapped(const struct omcid_vid_map *m) { return m->inner != 0; }
#define OMCID_INTENT_OUTER_MIN 1u
static inline bool omcid_vid_map_stacked(const struct omcid_vid_map *m) { return m->outer != 0; }
static inline bool omcid_vid_map_nested(const struct omcid_vid_map *m) { return m->nest != 0; }
#define OMCID_VID_DROP (-2)
static inline bool omcid_vid_map_off(const struct omcid_vid_map *m) { return m->from_pcp == OMCID_VID_DROP; }
#define OMCID_INTENT_TR_MAX 16u
#define OMCID_INTENT_HOST_MAX 8u
/*@ the grammar's bounds (W1025: the option registry's form column — `config_onu keys` — hands them to LuCI's validator):
 * a VID 0..OMCID_INTENT_VID_MAX (mgmt_vlan from OMCID_INTENT_MGMT_MIN), a priority 0..OMCID_INTENT_PCP_MAX (the top value =
 * any / copy) */
#define OMCID_INTENT_VID_MAX 4094u
#define OMCID_INTENT_MGMT_MIN 1u
#define OMCID_INTENT_PCP_MAX 8u
/* a part of the option texts the parse did not use (the Service Map's local.refused[]): the option, the text (cut to fit)
 * and why. At most OMCID_INTENT_REF_MAX are kept (the first ones) */ /*@ W1010 */
#define OMCID_INTENT_REF_MAX 4u
struct omcid_intent_ref { char opt[12], text[28], why[72]; };
/*@ the local intent: gpon.onu.uvlan (one untagged <-> N row), gpon.onu.tvlan (a[@p]:b[@q],… or x:V — one row each), gpon.onu.mgmt_vlan
 * (the management VID, 0 = off), gpon.onu.mc_vlan (TASKS #740, W1160: the TV at the router's port — has_mc set: mc_off = the TV
 * is not delivered (W1437, "x"), mc_untag = the router gets it untagged, else tagged with VID mc_vid, 0 = priority-tagged,
 * optional @pcp and :olt_vid; unset = as the OLT set it up),
 * gpon.onu.host_vlans (up to 8 PON VIDs bridged tagged to ME 134 for local host.<vid> virtual NICs) */
struct omcid_intent { u8 has_untag; struct omcid_vid_map untag; u8 n_tr; struct omcid_vid_map tr[OMCID_INTENT_TR_MAX];
		      u16 mgmt_vid; u8 n_host_vids; u16 host_vids[OMCID_INTENT_HOST_MAX];
		      u8 has_mc, mc_untag, mc_off; u16 mc_vid, mc_olt_vid; s8 mc_pcp; u8 igmp_version; u8 nto1_vlan;
		      u8 n_ref; struct omcid_intent_ref ref[OMCID_INTENT_REF_MAX]; };

/*@ the three option texts as read (NULL or "" = unset) -> *out (always written). The grammar is vi_core.c's (the recipe's
 * user-vlan / vlan-translation / ip-host-port steps): uvlan "u" | 0..4094; tvlan "a[@p]:b[@q],…" with a 0..4094, b 0..4094 |
 * "u", p / q 0..8 (8 = any / copy), at most OMCID_INTENT_TR_MAX groups; mgmt_vlan 1..4094. 0 = parsed; < 0 = a text it
 * refuses (*out holds what parsed: a refused tvlan group is left out, the others kept).
 * W1437 (ours, no vi_core.c counterpart): a tvlan group "x:V" (V 0..4094, no priority) = do not deliver operator VLAN V. ONE
 * meaning per VLAN: an "x:V" whose V a delivery of the owner's also names (a pair R:V, or uvlan V) is refused — the delivery
 * stands, the default — and so is a second "x:V" of the same V; both are said in ref[] like every refused group.
 * W1451 QQ3 (TASKS #822, ours): a tvlan group "S.V:V" (S 1..4094, V 0..4094, the same V on both sides, no priority, no "u") =
 * the owner's outer tag S over operator VLAN V (struct omcid_vid_map outer). ONE form per VLAN: an "S.V:V" whose V uvlan or
 * another pair also delivers, or an earlier "S.V:V" names, is refused, the other delivery standing; said in ref[] alike.
 * W1451 R5 (TASKS #822 option 1, ours): a tvlan group "R:S.R" (R 1..4094, S 1..4094, R != S, the same R on both sides, no
 * priority, no "u") = the router's VLAN R carried inside operator VLAN S (struct omcid_vid_map nest). ONE form per VLAN: an
 * "R:S.R" whose S uvlan or another pair also delivers (plain, translated or "S'.S:S"), or an earlier "R':S.R'" names, is
 * refused, and so is one whose R is the router-side VLAN of another pair (plain, translated or "R:S'.R"); the other setting
 * stands; said in ref[] alike. An "x:S" beside it is the one refused, as beside any delivery of S (off_conflicts). */
int  omcid_svc_intent_parse(const char *uvlan, const char *tvlan, const char *mgmt_vlan, struct omcid_intent *out);
/* TASKS #740 (W1160): gpon.onu.mc_vlan into an intent omcid_svc_intent_parse filled — only has_mc / mc_untag / mc_off / mc_vid /
 * mc_olt_vid / mc_pcp and, for a refused text, one ref[] entry are written. "u" = untagged, "x" = not delivered (W1437),
 * 0..4094[@0..7][:1..4094] = that VLAN (optional egress PCP and OLT source VLAN). NULL, "" or blanks = unset. 0 = parsed; < 0 = refused */
int  omcid_svc_intent_parse_mc(const char *mc_vlan, struct omcid_intent *out);
int  omcid_intent_host_vlans_parse(const char *host_vlans, struct omcid_intent *out);

#endif
