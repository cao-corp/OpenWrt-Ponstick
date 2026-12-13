/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_place.h — the PLACEMENT COMPILER of TASKS #672 (port_scoping/a4_specs/W970_672_core_build_plan.md §1.1, rules R1-R7):
 * (the OLT's MIB, the router point P, the local intent) -> the overlay (omcid_overlay.h) + the Service Map's model (rendered by
 * omcid_svc.c). PURE tier (host + mips). Part 1's own: Parts 2 / 3 reach it only through omcid_svc.h.
 *
 * WHAT IT READS: the OLT's view of the MIB — an attribute the overlay overrides is read as its shadow, a LOCAL instance is not
 * there (omcid_overlay.h) — and, for R5 only, the VLAN operation the default policy stored for a point the module lacks
 * (omcid_accept_created_next): a compile is a function of (the OLT's plan, the intent, the last choice) and compiling twice
 * changes nothing. Its one driver read: the GEM port counters of the chosen services, when a later plan would move the choice
 * (the hysteresis below) — never on a timer, never cleared.
 * P, THE ROUTER POINT, COMES FROM THE OLT'S PLAN (TASKS #696, W1089): every UNI-side bridge port of the OLT's (TP 1 PPTP /
 * 11 VEIP) is a point of the plan, scored by its bridge's unicast services (ANI-side ports on a mapper or GEM IW TP with a GEM
 * port behind them; a downstream broadcast GEM and multicast excluded). The chosen point, in this order: more services; a point
 * of the module's realised on P0's LAN, then another of its points, then one it lacks (R5 routes it — unless its VLAN operation
 * cannot be the LAN's, R5 below: then the best of the module's own points); P0 itself; the lower bridge-port id (DATA W1089:
 * anime4000's ALCL plan puts 3 services on its VEIP and 2 on its UNI-1; the line's internet is the VEIP's). P0, the module's OWN point, is the MIB's VEIP when it has one, else its first PPTP (the persona's class
 * first when a persona names one, omcid_persona_router): what the template presents. It only breaks a tie and is where R2 / R3 /
 * R5 realise the LAN — so gpon.onu.uni_type / veip_layout / pon_slot, which choose the template and its ids, shape what the OLT
 * sees and no longer decide where its services reach the router. DATA (unpacked/stock2/rootfs/etc/mibs): the `*v*` templates
 * carry ME 329 AND hidden PPTPs (`? 11 0x0101`: data_1v_4q.ini:49, data_1v_8q.ini:53) — both realised on LAN 0, so a VEIP
 * template's OLT bridging the hidden PPTP is R1 at that PPTP.
 * THE HYSTERESIS: a choice traffic has passed on (its GEM ports' frame counters, both ways, read when a later plan would move
 * it) is kept while its port is there and its bridge carries a service — the map says `held`. A MIB rebuild forgets it. A
 * ROUTED choice (R5) is kept only while its VLAN operation is a LOCAL copy on a free slot; one laid over the ME that holds the
 * slot for another point (R5's overlay or its ME 78 merge) is never held by traffic: while the OLT provisions, a compile may
 * route a point over the ME of the point the OLT is still building (anime4000 10-16: UNI-1 over the VEIP's own ME 171 between
 * its Create and its third service), and traffic in that window must not keep the line on the smaller point.
 * THE RULES (each an OMCID-FIX of port_scoping/omcid_build/OMCID_FIXES.md where it departs from stock2):
 *   R1 the LAN owner — the chosen port, alone, binds LAN 0 (omcid_place_lan_owner, asked by bp_uni_core; before a compile of
 *      this MIB, or when it named none, every port whose TP is P0); the compile re-runs its update when another port holds the
 *      LAN (it wrote first, or the plan moved: omcid_place_lan_bound). By the same rule its multicast subscriber (ME 310) alone
 *      programs LAN 0's multicast pair (msc_update asks omcid_place_lan_owner; the compile re-runs a subscriber whose binding no
 *      longer matches: omci_mcast_lan_owner_sync — TASKS #842, OMCID-FIX(a non-router subscriber binds nothing));
 *   R2 a port on another point of the module (another LAN, or a VEIP id the MIB lacks that resolves to its only VEIP) — realised
 *      at P0 (ME 47 attrs 3 / 4);
 *   R3 no UNI-side port at all — a LOCAL ME 47 at P0 in the bridge that carries the ANI ports;
 *   R4 ext-VLAN at P — the ME 171 associated with P; else the first ME 171 on a UNI-side point the module HAS (R2's test)
 *      realised at P (attrs 1 / 7); a VEIP id the MIB lacks resolves to P (TASKS #665: omcid_place_veip_fallback, asked by the
 *      ME 171 validate / update);
 *   R5 THE ROUTER'S BRIDGE (W1334 part K1): the module has one LAN port and the packet engine gives a LAN port ONE upstream
 *      bridge port, so every service the router gets is in ONE bridge — the bridge of the plan's choice. Its port there is the
 *      OLT's (R1), the OLT's realised at P0 (R2) or a LOCAL one (R3; ROUTED: a LOCAL ME 47 at P0 in the chosen bridge when the
 *      chosen point is one the module LACKS — its own port there names no ME). THE LAN'S VLAN OPERATION IS THE CHOSEN POINT'S,
 *      WHICHEVER ME HOLDS THE LAN'S SLOT (one key per LAN, omcid_api_vlan.c): the point's own ME 171 / 78 (R4); where the slot
 *      is free (or the overlay's own), a LOCAL ME 171 at P0 that copies the OLT's VLAN operation for that point (its TPIDs,
 *      downstream mode, DSCP map and rows; from the MIB, or from the default policy's store when the module refused its
 *      Create); where the OLT's ME 171 for another point holds it (DATA: anime4000 11-06 / 11-08 — UNI-1's ME 171 0x0101 on the
 *      module's PPTP), the point's rows and attributes 3 / 4 / 5 / 8 laid over that ME (a LOCAL overlay: the OLT's Get and MIB
 *      upload read back its own rows and values); where the OLT's ME 78 holds it, the point's rows at the head of its own table
 *      (omcid_me_vlan.c OMCID-FIX(me78 merge)). OVER A HOLDER ONLY WHERE, FOR EVERY FRAME THE ROUTER CAN SEND OR RECEIVE, THE
 *      TABLE THE LAN THEN RUNS GIVES WHAT THE POINT'S ROWS ALONE GIVE (W1334 part KF, omcid_place.c "THE JUDGE"): the two
 *      tables are compared as the programs their builder issues (omcid_ev_prog_over: the vendor arm's order and rules) — the
 *      same program is the same for every frame; otherwise every frame class (each tag count, each Ethertype class, each VID
 *      and priority any rule of either names plus two none names, both ways) is walked through both, first match. Refused,
 *      said in conflicts[] with the frame, and the choice falls back to the module's own points, where a frame leaves
 *      differently, where a rule of the holder's own takes one (a row of the point's compiled later would not reach it), where
 *      a walk cannot follow one (cannot tell = changed), where either filters a TPID or DE bit the walk does not model;
 *      behind a ME 78's own rules (a direction its mode programs) only a non-default row of the point's decides a frame. The
 *      map's model of P's rows is then the point's alone: no rule of the holder's is credited to P. A routed choice is held by
 *      traffic (THE HYSTERESIS) only while it is the copy on a free slot, never while laid over a holder. An OLT ME 171 that
 *      names a LAN whose slot one of ours holds takes it back at once (omcid_place_olt_ev: W1030 F6's class), and the next
 *      compile judges the point's rows over it. A UNI-side port of a bridge that is not the router's does not take the LAN's
 *      flooding slot (R1 takes it, from every other bridge: OMCID-FIX(a non-router port binds nothing)); its TP is written as
 *      stock2 writes it and carries nothing (no slot, nothing learned on it); a service of such a bridge is not delivered, with
 *      its reason. MERGED (another UNI-side bridge's ANI ports joined into the router's): not built (W1334 part K3, the
 *      coordinator: no recorded line needs it); listed as a conflict;
 *   R6 per-row ANI binding — a row of P's ME 171 whose G.988 padding (treatment word bits 29:20) is the port number of an
 *      ANI-side ME 47 in P's bridge: P's row keeps the tag, ONE LOCAL ME 171 (association 1) on that port's mapper does the
 *      per-GEM translation of every such row naming the port, with DISCARD defaults, and the port's ME 84 admits every kept
 *      VID (W1030 F1); not made on R5's copy (its padding is listed under `unknown`);
 *   R7 the local intent — uvlan / tvlan rows at P (a LOCAL ME 171 at P when the OLT made none, which keeps G.988 9.3.13's
 *      three default rows: no DISCARD over the untagged one, W1010) and mgmt_vlan's IP-host port (LOCAL ME 47 TP 4 + ME 84 +
 *      ME 171 association 3 + ME 79), every intent row byte-equal to vi_core.c's. The owner's settings always win over R8.
 *      A uvlan / tvlan row naming operator VLAN V is the owner's DELIVERY CHOICE for V (TASKS #717) and REPLACES the router-side
 *      treatment of V (W1187, OMCID-FIX(owner delivery first), omcid_me_vlan.c): P's ME 171 program puts the owner's rows first
 *      both ways and leaves out every other downstream rule keyed on V — the router receives V exactly in the owner's form; the
 *      OLT's other upstream forms of V still reach the OLT. Whether a setting is IN FORCE, and each service's delivery, is read
 *      off a WALK of what the program leaves in the sets (first match, as the GPE: omcid_ev_walk), never off the row written.
 *      Whether V crosses the router's own port at all is R8's exit rule, not this rule's: an entry naming V only lifts what
 *      R8 holds back (a filter that refuses V leaves the entry NOT in force, filter_refuses, its why naming the cause, carried
 *      null); a V no service of the OLT's carries is in force, not carried.
 *      DO NOT DELIVER (W1437, OMCID-FIX(owner turns a service off)): a tvlan pair "x:V" is the owner's choice that operator VLAN V
 *      does not reach the router — cut in the router port's VLAN handling only, both ways: drop rules for one tag V / an outer
 *      tag V first in P's ME 171 program (or at the head of the ME 78 merge), and every upstream action that would send V
 *      discarded (omcid_me_vlan.c); V is never admitted at the exit (R8: ip_host.kept owner_off) nor given an identity row.
 *      Nothing is a row or an attribute of an ME: what the OLT reads is its own MIB. In force when the walk discards V both ways;
 *      a service of V alone is then not delivered (decision owner_override, reason owner_off, delivery.choice none). A V R6
 *      rewrites per GEM (a port taking it behind its mapper's ME 171) is not cut: not in force, per_gem_rule. One meaning
 *      per VLAN: omng_intent.c refuses an "x:V" beside a delivery of V;
 *      THE OWNER'S OUTER TAG (W1451 QQ3, TASKS #822; the owner 2026-12-05, OMCID-FIX(owner outer tag)): a tvlan pair "S.V:V" is
 *      the owner's choice that operator VLAN V reaches the router DOUBLE-TAGGED — outer S (TPID 0x8100) over V as the operator
 *      sends it — and that the router's [S, V] frames reach V with S taken off: the "tagged" delivery of V with S outside it, so
 *      the OLT receives exactly the frames tvlan V:V gives it. ONE row, G.988 9.3.13's "two tags S and V -> remove the outer"
 *      (stock2's rule 64: its upstream action), placed and programmed first like every owner's row, its downstream action the
 *      push of S over a one-tag V (stock2's rule-17 shape, keyed on V, omcid_me_vlan.c) instead of rule 64's inverse (which
 *      pushes nothing); every other downstream rule keyed on V left out (W1187). The router's single-tagged V meets the OLT's
 *      own rows upstream (no identity row of R8's for V), as under an R:V choice; downstream V comes in the owner's form only.
 *      In force when the walk takes the OLT's V to [S, V] and the router's [S, V] to V (outer_delivers); a service of V alone
 *      is then delivery.choice `stacked`, by owner, delivery.outer S, its stacked[] led by {router_outer S, olt_outer null,
 *      inner V, tpid 0x8100}. While such a row is placed the router port's frame size limit is the OLT's + 4 (omcid_api_uni.c
 *      OMCID-FIX(owner outer tag size));
 *      THE ROUTER'S VLAN INSIDE THE OPERATOR'S (W1451 R5, TASKS #822 option 1 / #889 (b); OMCID-FIX(owner nested tag)): a tvlan
 *      pair "R:S.R" is the owner's statement that the router's VLAN R goes to the operator INSIDE operator VLAN S — the
 *      operator expects [S, R] and the router can send only [R]. ONE row, G.988 9.3.13's "one tag R -> add one tag S, priority
 *      copied, TPID 0x8100" (stock2's rule 21: its upstream action, the router's tag kept as the inner), placed and programmed
 *      first like every owner's row; its downstream action "two tags, outer S, inner R -> remove the outer" (rule 64's
 *      upstream shape, omcid_me_vlan.c) instead of rule 21's inverse, which removes S over ANY inner tag. S is an owned VID
 *      (the row's treated VID, ev_owner_rows): every other downstream rule keyed on an outer S is left out (W1187), so [S, x]
 *      with x != R meets the double-tag defaults and a single-tagged S the single-tag defaults. The router's [S, R] (a router
 *      that tags twice itself) goes up as the OLT's double-tag rows send it, and comes back as R: one form downstream. R8
 *      lays no identity row for R (owner_nested_router: it would share the row's filter) and none for S (rows_take reads the
 *      row's treated S). In force when the walk takes the router's R to [S, R] and the OLT's [S, R] to R (nested_delivers);
 *      `carried` is judged on S. A service of S alone is then delivery.choice `nested`, by owner, router.vid R, delivery.outer
 *      null, its stacked[] led by {router_outer null, olt_outer S, inner R, tpid 0x8100}. The frame size limits stay: the extra
 *      tag exists only on the fibre side (upstream it is added after the LAN port's MAXSIZE, and the GEM side's upstream
 *      payload limit is 4095; downstream the fibre carries the same [S, R] the router's own QinQ draws);
 *   R8 THE EXIT RULE — EVERY SERVICE VLAN OF THE ROUTER'S BRIDGE LEAVES AT THE ROUTER'S PORT (W1334 part V2; the user
 *      2026-11-25: "We want to deliver all services by default ... as the OLT provisions them (... we only have one lan port so it
 *      may not be possible ... when this happens we provision them the best way we can, giving the user the choice to alter
 *      that automatic provisioning)"). For every VID V a unicast service of P's bridge carries (an ANI-side port's ME 84 list):
 *      (1) P's own port, as the OLT made it, admits V: the OLT's provisioning stands;
 *      (2) it does not: V is ADMITTED at P's own port — added to its ME 84 list (place_admit: attributes 1 / 3, a LOCAL overlay;
 *      the OLT reads back its own list, its forward operation is never changed). DATA thaad 2026-11-05 / 11-21: the router's
 *      port filters VLAN 10; VLAN 20 has no port on the subscriber side at all (the operator's own gateway ends it inside
 *      itself), VLAN 30 ends at the OLT's IP-host port 0x0005. V is then an ordinary service VLAN of P's bridge — R7's rows and
 *      the identity row below apply to it — so it reaches the router TAGGED as the OLT sends it unless the owner chose another
 *      form; never an untagged mapping of the module's making (R9);
 *      (3) HELD BACK by default, admitted when the owner's uvlan / tvlan names V (a pair a later pair replaces names nothing;
 *      the owner's settings win): the management VID the module terminates (mgmt_vlan); a VID ending at an IP host the OLT
 *      addressed itself (ME 134 IP options DHCP or an address; ME 347 the enable bit with DHCPv6 or an address;
 *      OMCI_ME_F_OLT_ADDR — the operator reaches the ONT there: Wacke's TR-069, ISSUE_604 §10);
 *      (4) CANNOT BE DONE with one port, said by name (the service's reason, a conflict of the module's), never guessed: V two
 *      unicast services take (the other one would receive it), a filter of P's port that cannot take one more VID by the VID
 *      alone (not a VID-only positive list, or 12 entries: never a partial entry).
 *      Who else on the subscriber side the OLT gave V to (an IP host, nobody) decides nothing: it is reported (the service's
 *      ip_host). ONE function computes the set (exit_read: the OLT's list, the services' VIDs, the held-back set, the owner's
 *      entries), ONE place writes it (place_admit), before R9 and the rows below; every compile places it again (a MIB reset,
 *      the OLT re-creating the filter), a cause that leaves (the service, the owner's entry) undoes it, compiling twice changes
 *      nothing. The map, per service (svc_exit): decision `admitted` — the module made its exit (the OLT gave it no port at the
 *      router's point) —, `passed` / `translated` the OLT's own, `owner_override` the owner's choice; not delivered: reason
 *      `mgmt_vlan` / `module_ip_host` / `needs_phone` (held back), `duplicate_upstream` / `router_filter` (cannot be done).
 *      THE IDENTITY ROW (TASKS #692, decision Q13 — every line, not a trial): a VID a unicast service of P's bridge admits (its
 *      ME 84 list, P's own port admitting it too) that no row of P's carries there — the row a frame of that VID takes discards
 *      it (an HGU profile: the operator's ONT is a router that owns the VLANs) — gets an identity row at P (vi_core.c vt_row
 *      V:V, the priority copied). A service that admits EVERY VID (no filter) gets the row a tagged frame of an unnamed VID
 *      takes turned from DISCARD into a pass (its filter kept). Not for: a VID an explicit row of P's sends to the OLT (its
 *      downstream would meet two rows), the VID P's untagged rule maps to (the OLT's or the owner's), the management VID the
 *      module terminates (mgmt_vlan), a VID the owner's tvlan names (its row is placed first), a VID an OLT row translates on
 *      the router side, a VID two unicast services take (it would go up both), a port R6 binds — each left as it is, no
 *      conflict (the service's plan.vids and its router side say it). Only where P has a VLAN operation of ME 171 (none:
 *      frames cross unchanged already; ME 78: the OLT's rule stands, as R7);
 *   R9 THE ROUTER'S UNTAGGED FRAMES ARE REPORTED, NEVER CHOSEN (W1131; the user, 2026-11-06: "We should deliver the traffic
 *      as the OLT requests unless we cannot do it physically because the hardware is not capable. If so then we deliver as it
 *      can be delivered."): the OLT's own handling of the router point stands — its ME 171 rows, its ME 78, the router port's
 *      VLAN filter (a filter that admits VLAN 10 by VID and discards untagged frames IS the OLT's instruction: thaad's line),
 *      or, where the OLT set nothing, no VLAN operation (frames cross unchanged: a transparent bridge). The owner's uvlan is the
 *      one thing that changes it (R7). untagged.source says whose rule it is (olt / owner / none: no bridge yet), olt_vid what
 *      the OLT receives for them, why in plain words. W1090's automatic choice (one candidate VLAN -> untagged -> that VLAN;
 *      several -> a passive trial on the router's own DHCP / PPPoE requests) is gone: on r677 it gave thaad's tagged VLAN 10
 *      to the router's untagged frames and stripped the tag downstream (tester message 2026-11-06; W1131 replayed his r674
 *      recording through r677's omcid and got his map back).
 *   After the realisation the map says how P was chosen (router_point.source / why / held / plan), per setting whether it is IN
 *   FORCE (the handler's row / port, and P's own port admitting what it sends), why, and whether a service of the OLT carries
 *   what it sends (W1010: untag_st / tr_st /
 *   mgmt_st); how the router's untagged frames are handled (untagged: source / vid / why); and per service
 *   (TASKS #700) the OLT's plan for it (plan: its point, its operator VLANs, the pairs the OLT's own rows give it), what the
 *   compiler did (decision, reason: codes) and what the router gets (purpose, router: the VID or untagged to send, the
 *   priority when a row keys on one).
 * MULTICAST (TASKS #693): one rule with the multicast core (omcid_mcc.c rec_process, stock2 @0x42d3e4) — no ME 310 on the
 *   router's bridge port = the router's joins are not restricted: delivered.
 *   THE SERVICE PROFILE POINTER (TV281, TASKS #863, OMCID-FIX(mc iwtp by service profile)): an ME 281 of interworking option 1
 *   whose service profile pointer names a MAC bridge service profile (G.984.4's attachment; Huawei OLTs at OMCC 0x80 / 0x82 make
 *   no TP-6 port beside it) is a port of THAT bridge — a LOCAL ME 47 of TP type 6 on the TP, made by place_mc_attach, whose update
 *   is the TP-6 port's; entered as a service port (pl_port.own) so the TV arm and the map read it as the OLT's. Only the groups the
 *   router joins pass (the core's forwarding rows; unknown multicast is not flooded from the port). The OLT's own TP-6 port for the
 *   TP wins: omcid_place_olt_bp deletes ours before that port's update runs.
 * R7's ME 78 ARM (TASKS #730 (2), W1160): where the OLT runs P's VLAN handling with a G.988-valid ME 78 — it holds P's LAN
 *   slot, so no ME 171 of the module's can be bound there — the owner's uvlan / tvlan rows join the ME 78's OWN table at its
 *   head (omcid_me_vlan.c OMCID-FIX(me78 merge), asked by vtocd_update: omcid_place_me78_rows): one table, the OLT's operation
 *   exactly as its handler builds it and the owner's rows for what they name; in force when the ME 78 holds every row named.
 *   This replaced the refusal `olt_me78` / `lan_slot_held` for a ME 78 holder; they stay for a ME 78 at P that holds no slot
 *   and for a slot key whose ME the MIB lacks. A ME 78 with modes outside G.988 (Huawei's 15 / 15) is stored only (W1147).
 * R7's TV ARM (TASKS #740, W1160; the user 2026-11-07: the TV gets the owner's choice like every other service, both directions
 *   together): gpon.onu.mc_vlan (untagged or a VLAN) is realised on the LAN port's multicast ext-VLAN pair — the egress set the
 *   TV frames meet, the ingress set the router's IGMP / MLD joins meet — which the router's multicast subscriber (ME 310) and its
 *   profile (ME 309 / 65531 attrs 4 / 5 / 16) program: the compile names the controls (place_tv) and msc_update asks for them
 *   (omcid_place_mc_tags, as bp_uni_core asks R1), so the profile and every OLT read of it keep the OLT's values. Downstream:
 *   strip (1) or replace the VID (4); upstream: back to the tag the OLT's design gives the joins (G.988 controls 1-3, and OUR
 *   control 4 — the outer tag removed — where the OLT expects them untagged); a join's client VID equal to the owner's tag is
 *   matched as the OLT's (the service package rows). TASKS #841: where the OLT set up NO subscriber and no profile, no ME is
 *   made — the LAN port's multicast egress set alone, beside P's enabled plain egress set (read back), the joins crossing as P's
 *   plain rules send them. Refused with its code where it cannot be done (omcid_place.c's TV ARM comment lists them: no TV, a
 *   profile with no subscriber, no plain egress set at P, the joins dropped, a ZTE ME 65282, the joins' VLAN unknown or
 *   double-tagged). The map:
 *   local.tv (present only with the setting) and the multicast service's pairs / decision / delivery as realised. The checks
 *   run on every compile, a choice set or not (tv_check): tv.json `choosable` is their DRY verdict — ok, or the reason a choice
 *   would be refused with — and `now`, what the router gets as the OLT set it, so a page offers the choice only where it can be
 *   put in force (g_map.tv_can / tv_can_ok / tv_now; reads only). mc_vlan "x" (W1437, OMCID-FIX(owner turns the tv off)): the TV
 *   is not delivered — the multicast core passes none of the router's joins on and holds no group for its port (omcid_mcc.h
 *   omci_mcc_tv_block_set; no group = no forwarding entry: a channel reaches the router only through one, W1410 part TV1 §5), the
 *   TV's tags left as the OLT set them; it needs only a TV service at the router's port and that port's LAN (choosable.off), so
 *   it is offered where the tag checks refuse a delivery choice.
 */
#ifndef OMCID_PLACE_H
#define OMCID_PLACE_H
#include "base/base.h"
#include "omcid_svc.h"

struct omci_ctx;
struct mib;

/*@ R6 is realised (W966, 2026-10-29: F1 / F2 CONFIRMED on the spare, case A delivers). 0 = the Service Map reports R6's binding
 * and nothing is placed (W970 D7's fallback) */
#ifndef OMCID_PLACE_R6_REALISE
#define OMCID_PLACE_R6_REALISE 1
#endif

/* compile the overlay from the MIB in ctx->mib and the intent, realise it (omcid_overlay_apply) and keep the Service Map's
 * model: the number of entries in force, < 0 = a write was refused (the map says which in conflicts) */
int  omcid_place_compile(struct omci_ctx *ctx, const struct omcid_intent *in, u32 now_ms);
/* R1 (applied at once, inside bp_uni_core): may the bridge port (class 47, inst) bind LAN 0? After a compile of this MIB that
 * named a LAN port: true for that port only. Before one (the first provisioning burst) or when it named none: true = its TP is
 * P0, the module's own point. true also when the MIB has no point to compare with (no ME 11 / 329: stock2's behaviour) */
bool omcid_place_lan_owner(struct omci_ctx *ctx, u16 bp_inst);
/* bp_uni_core, after the LAN owner wrote the LAN port's own row: which bridge port holds the LAN now (the compile re-runs the
 * update of the port it names when another one holds it) */
void omcid_place_lan_bound(struct omci_ctx *ctx, u16 bp_inst);
/*@ msg_handle, an OLT Create / Set of an ME 171 naming its association (attributes 1 / 7), before the handler runs: a LOCAL ME 171
 * of the overlay that holds the ext-VLAN slot of the LAN the request names gives it up first (it is deleted; the next compile
 * decides again) — the OLT's own VLAN operation is never refused for the slot one of ours holds (W1030 F6's class) */
void omcid_place_olt_ev(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u8 *content, u32 len);
/* TV281, msg_handle, an OLT Create / Set of an ME 47 making it a bridge port of TP type 6 (attributes 3 / 4), before the handler
 * runs: the LOCAL TP-6 port a service profile pointer gave that ME 281 (omcid_place.c place_mc_attach) is deleted first — the
 * OLT's port wins and the GEM port is never bridged twice; the next compile names none */
void omcid_place_olt_bp(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u8 *content, u32 len);
/*@ TASKS #740 (W1160), R7's TV arm, applied inside msc_update (omcid_me_mcast.c) as R1 is inside bp_uni_core: the IGMP / multicast
 * tag controls the last compile of THIS MIB named for ME 310 `sub` (the owner's gpon.onu.mc_vlan in force) into the four
 * outputs -> true; false = none named (the profile's own controls stand, the outputs untouched) */
bool omcid_place_mc_tags(const struct mib *mib, u16 sub, u8 *us_ctrl, u16 *us_tci, u8 *ds_ctrl, u16 *ds_tci);
/*@ TASKS #730 (2) (W1160), R7's ME 78 arm, applied inside vtocd_update (omcid_me_vlan.c OMCID-FIX(me78 merge)): the owner's rows
 * (G.988 9.3.13, at most max) the last compile of THIS MIB merged into ME 78 `inst`'s own table, the LAN port it binds, and
 * (W1437) the operator VLANs the owner turned off (tvlan x:V, at most OMCID_INTENT_TR_MAX into drop[]) -> true + *n / *lan /
 * *ndrop; false = none (the ME 78's operation alone) */
bool omcid_place_me78_rows(const struct mib *mib, u16 inst, u8 (*rows)[16], u32 max, u32 *n, u32 *lan, u16 *drop, u32 *ndrop);
/*@ TASKS #717 (W1187), R7's delivery rule, applied inside the ME 171 program (omcid_me_vlan.c OMCID-FIX(owner delivery first)):
 * the owner's rows (uvlan / tvlan, G.988 9.3.13) the last compile of THIS MIB placed on ME 171 `inst` — the program puts them
 * first both ways and drops every other downstream rule keyed on a VID they own. The number of rows (at most max); 0 = none */
u32  omcid_place_owner_rows(const struct mib *mib, u16 inst, u8 (*rows)[16], u32 max);
/*@ W1437, R7's "do not deliver" (omcid_me_vlan.c OMCID-FIX(owner turns a service off)): the operator VLANs the owner turned off
 * (tvlan x:V) that the last compile of THIS MIB cuts on ME 171 `inst` — the program puts their drop rules first both ways. The
 * number (at most max); 0 = none */
u32  omcid_place_owner_drops(const struct mib *mib, u16 inst, u16 *vids, u32 max);
/*@ W1451 QQ3, R7's outer tag (OMCID-FIX(owner outer tag)): is `row` the row of an owner's tvlan "S.V:V" the last compile placed
 * (P's ME 171 or the ME 78 merge) — true + *outer S / *inner V (either may be NULL). Its upstream action is stock2's (rule 64:
 * the outer tag removed); its downstream one is the push of S over V (omcid_me_vlan.c), which rule 64's inverse lacks */
bool omcid_place_outer_row(const u8 *row, u16 *outer, u16 *inner);
/* is `row` the row of an owner's tvlan "R:S.R" (the router's VLAN R carried inside operator VLAN S) the last compile placed (P's
 * ME 171 or the ME 78 merge) — true + *outer S / *inner R (either may be NULL). Its upstream action is the vendor table's (S
 * added over the router's tag); its downstream one, S removed from [S, R], is omcid_me_vlan.c's */
/*@ W1451 R5, R7 (OMCID-FIX(owner nested tag)) */
bool omcid_place_nested_row(const u8 *row, u16 *outer, u16 *inner);
/*@ R4 / TASKS #665: an association to VEIP `ptr` the MIB lacks — the VEIP it binds to (true + *veip) when the MIB has exactly
 * one VEIP and no other ME 171 than `self` is bound to it by its own pointer; false = keep stock2's answer */
bool omcid_place_veip_fallback(struct mib *mib, u16 self, u16 ptr, u16 *veip);

/*@ OMCID-FIX(mapper forward pointer) (omcid_me_bridge.c): re-run the update of every 802.1p mapper whose interworking TP
 * pointers did not all resolve when it was written and now do (G.988: a pointer may name an ME created later). The number of
 * mappers refreshed. The compile calls it first. */
u32  omcid_bridge_pmapper_resolve(struct omci_ctx *ctx, struct mib *mib);

/*@ ---- the Service Map's model (omcid_svc.c renders it, W970 §2.2) ---- */
#define OMCID_PL_SVC_MAX  24u
#define OMCID_PL_VIDS     8u
#define OMCID_PL_CONF_MAX 8u
/* a conflict's source (conf[].src, the map's conflicts[].source "olt" / "owner" / "module"): whose intent it could not place */
enum { OMCID_PL_BY_OLT, OMCID_PL_BY_OWNER, OMCID_PL_BY_MODULE };
#define OMCID_PL_UNK_MAX  8u
#define OMCID_PL_TC_MAX   16u
#define OMCID_PL_VID_UNTAGGED (-1)    /* router_vid / olt_vid: untagged */
#define OMCID_PL_VID_NULL     (-2)    /* not established */
#define OMCID_PL_VID_ANY      (-3)    /* every VID (a multicast flow with no VID list; an IGMP join as the router sent it) */ /*@ W995 */
struct omcid_pl_vid { s32 router_vid, olt_vid; s8 pcp;    /* pcp -1 = null (the priority is copied or not set) */
		      s8 rpcp;                           /* the router-side priority the row filters on (-1 = any) */ /*@ W1090 */
		      u8 ety; };                         /* the row's Ethertype filter (G.988 9.3.13 code; 0 = none) */ /*@ W998 (G10) */
/*@ W1451 QQ2: a TWO-TAG form of a service at the router point — the walk of P's programmed sets (first match) takes a router
 * frame in it to two tags whose outer is the service's VLAN, its innermost tag kept, and the OLT's frame back to it. Read off
 * the rows' own shapes (a row that adds an outer tag over the router's, or swaps the outer of a double-tagged frame), walked
 * both ways; a form the walk cannot follow both ways is not listed */
#define OMCID_PL_STK_MAX 4u
struct omcid_pl_stk {
	s32 router_outer;                 /* the router's outer tag's VID; OMCID_PL_VID_NULL = none: the router's own tag rides inside */
	s32 olt_outer;                    /*@ the outer VID the OLT receives (and sends); OMCID_PL_VID_NULL = none: the OWNER's outer
					   * tag (W1451 QQ3, tvlan S.V:V — router_outer S, inner V, tpid 0x8100), taken off before the OLT */
	s32 inner;                        /* the inner tag, kept both ways: a VID, or OMCID_PL_VID_ANY (a VID no other row names) */
	s32 tpid;                         /* the TPID the outer tag reaches the OLT with: 0x8100, the table's output TPID (ME 171
					   * attr 4), -1 = copied from the router's own frame (not known) */
};
/* what the OLT provisioned for one GEM port of a service (its CTP, ME 268, and what its pointers name), read at the compile.
 * A pointer that names no ME reads as absent (has_* false) */ /*@ W979 */
struct omcid_pl_rate { u32 cir, pir; };            /* ME 280 attrs 1 / 2, bytes per second (G.988 9.2.12) */
#define OMCID_PL_GEMS 8u
struct omcid_pl_gem {
	u16 id, ctp;                      /* GEM port id (ME 268 attr 1), the CTP's instance */
	u8  dir;                          /* ME 268 attr 3 (G.988 9.2.3): 1 UNI-to-ANI (up), 2 ANI-to-UNI (down), 3 both */
	u8  pbits;                        /* bit p = p-bit p selects this GEM port (the service's 802.1p mapper); has_pbits */
	bool has_pbits, has_tcont, has_alloc, has_queue, has_up, has_down;
	u16 tcont, alloc;                 /* ME 262 instance (attr 2), its Alloc-ID (ME 262 attr 1; none = 0x00ff / 0xffff) */
	u16 queue, q_prio;                /* the upstream priority queue the module programs for it (omcid_gemctp_us_queue -> ME 277;
					   * has_queue false: none, or no ME 277 of that id) and its priority (attr 6 bits 15:0) */
	u8  q_weight, q_policy;           /* ME 277 attr 8; the policy serving it: its scheduler's (ME 278 attr 3), else its
					   * T-CONT's (ME 262 attr 3) — 1 strict priority, 2 weighted round robin, else unknown */
	struct omcid_pl_rate up, down;    /* ME 268 attr 5 / attr 9 -> ME 280 */
	s32 tcont_olt, queue_olt;         /*@ W1440 S4c (D12, BOTH IDS): the OLT's id of the T-CONT / queue where the model's QoS
					   * presentation binds it to the module's (omcid_present_olt_id), -1 = the same id (not bound) */
};
/* the multicast subscriber of the router's bridge port and its profile, as omcid's own handlers realise them
 * (msc_update, omcid_me_mcast.c; G.988 9.3.27 / 9.3.28) */ /*@ W995 (G1) */
struct omcid_pl_igmp {
	bool has_sub, has_prof;
	u16 sub;                          /* ME 310 instance (= the router's bridge port, G.988 9.3.28) */
	u16 prof_cls, prof_inst;          /* ME 309 / 65531: the first package row's profile, else attr 2 */
	u8  version;                      /* 309 attr 1: 1-3 IGMP, 16 / 17 MLD v1 / v2 */
	u8  us_ctrl, ds_ctrl;             /* attr 5; attr 16 byte 0 (0 when a ZTE ME 65282 of the profile's id exists) — as
					   * realised: a G-010G-R's ALU 4.0 rule over them (omcid_alu.h) */
	u16 us_tci, ds_tci;
	bool zte;                         /* a ZTE ME 65282 of the profile's id sets the downstream tags */
	u8  alu;                          /*@ W1462 A1: OMCID_ALU_* — the tag operations that rule decided (0 = the profile's) */
	u16 alu_us, alu_ds;               /* ... the 65297 / 65305 instance that decided each */
	u32 groups;                       /* the dynamic access control list's rows (309 attr 7 / 65531 attr 7) */
};
struct omcid_pl_svc {
	u16 me47, bridge, tp_cls, tp_inst;
	u8  port_num, ngem, nus, nds;
	bool mc;
	bool unbridged;                   /*@ W995 (G1): a multicast GEM IW TP no bridge port names (id mc:0x<281 inst>); W1439 FHB: a
					   * unicast GEM IW TP no bridge port names or one stored (tp:0x<266 inst>), a stored CTP no TP
					   * names (ctp:0x<268 inst>) */
	bool absent_uni;                  /* its bridge serves only UNIs (PPTP / VEIP) this module does not have */ /*@ W995 (G3) */
	bool video;                       /* an RF video UNI (PPTP video UNI, ME 82 tp_inst) the OLT set up — the
					   * module has no RF output (id video:0x<inst>, no bridge, no ANI side) */ /*@ W1090 (TASKS #700) */
	struct omcid_pl_igmp igmp;        /* multicast only */
	struct omcid_pl_gem gem[OMCID_PL_GEMS];   /* sorted by GEM port id */
	struct omcid_pl_vid us[OMCID_PL_VIDS], ds[OMCID_PL_VIDS];
	u8  nstk;
	struct omcid_pl_stk stk[OMCID_PL_STK_MAX];   /*@ W1451 QQ2: its two-tag forms (`stacked`) */
	const char *role;                 /* unicast | multicast | broadcast | rf (video) */
	const char *delivered;            /* yes | no | unknown */
	char why[144];
	u16 rules;                        /* bit n-1 = Rn (R1-R8: R9 places no row) */
	/* the three columns of the Connection page, codes for the page to translate */ /*@ TASKS #700 (W1090) */
	struct {
		bool has_point, point_present;   /* the UNI-side point of its bridge (the router point's in P's bridge) */
		u16 point_cls, point_inst;
		bool any;                        /* its ANI port admits every VID (no filter) */
		u8  nvids;
		u16 vids[12];                    /* the operator VIDs its ANI port's filter admits */
		u8  nolt;
		struct { s32 router_vid, olt_vid; } olt[OMCID_PL_VIDS];   /* the pairs the OLT's own rows at P give it */
	} plan;
	const char *decision;             /* passed | translated | routed | stored_only | owner_override | not_delivered */
	const char *reason;               /*@ not delivered: OMCID_PL_REASON_* texts (CODES-style, see STATUS_SCHEMA.md §39); NULL */
	const char *purpose;              /* internet | tv | voice | management | unknown */
	const char *purpose_src;          /* how it was decided (NULL with unknown) */
	s32 r_vid;                        /* the router side: OMCID_PL_VID_UNTAGGED, a VID, OMCID_PL_VID_ANY, NULL when not delivered */
	s8  r_pcp;                        /* the priority the router must send (a row keys on it), -1 none */
	bool stored;                      /* the OLT's Create of its bridge port was stored, not realised */ /*@ TASKS #689 */
	/* how the service reaches the router and who chose it — `delivery` in the document: the operator VID a
	 * choice of the owner's keys on (its only VID, no other unicast service of its bridge taking it; NULL = none: not choosable),
	 * the delivery in force (tagged / untagged / vlan / stacked / nested / any / none) and whose rule made it (engine / owner) */ /*@ TASKS #717 (W1123) */
	s32 d_olt_vid;
	const char *d_choice, *d_by;
	u16 d_outer;                      /*@ W1451 QQ3: choice `stacked` by the owner: the outer VID the router's frames carry over
					   * d_olt_vid (`delivery.outer`); 0 = none (the OLT's own stacking: its VID is the outer) */
	/* ... and the IP host the OLT ends one of its VLANs at (the `ip_host` member; has false = none) */
	struct {
		bool has;
		u16 port, cls, inst;              /* the OLT's IP-host bridge port (TP type 4) and the IP host it names (ME 134 / 347) */
		u16 vid;                          /* the VID (the first of the service's that the IP-host port takes) */
		bool passed;                      /* R8's IP-host arm delivers it to the router as well */
		const char *kept;                 /* not passed: mgmt_vlan · olt_address · two_services · router_filter; NULL */
		const char *address;              /* the IP host's addressing the OLT configured: dhcp · static; NULL = none */
		bool sip;                         /* the OLT set up SIP (a SIP agent / user, ME 150 / 153) */
		bool has_mac;
		u8 mac[6];                        /* the IP host's MAC as the OLT last read it (ME 134 attr 2) — personal */
	} host;
	/*@ TASKS #878 item 1 (W1460 part H1): the 802.1p mapper's p-bit gap — a service on a mapper (ME 130) whose router frames, in
	 * the form the map gives the router (router.vid; router.pcp, else the router's default 0), leave the router point's VLAN
	 * handling (the walk of its programmed sets: the OLT's rows, the owner's uvlan / tvlan) with a p-bit whose mapper slot names
	 * no GEM port with an upstream direction. The GPE has no GEM port for them: the slot is written as GPIX 0xff (the null ITP,
	 * omcid_api_bridge.c pmapper_add), a US GEM table row no GEM port ever gets (the driver reserves 254 / 255 for OMCI,
	 * drv_onu_ll_ictrlg.c ictrlg_init); G.988 9.3.10: a null pointer discards that priority's frames. has true = such a
	 * service: delivered no, reason OMCID_PL_REASON_PBIT_GAP, the map's `pbit_gap` member */
	struct {
		bool has;
		u8  pbit;                         /* the p-bit the router's frames reach the mapper with */
		u8  slots;                        /* bit p = p-bit p names a GEM port with an upstream direction (0: none does) */
		s8  to_pbit;                      /* the slot the owner's re-marking takes: a priority an OLT row of the service sets when
						   * its slot has a GEM port, else the lowest such slot; -1 = no slot has one */
		bool router_own;                  /* the p-bit is the router's own (copied or left as sent) */
		bool unmarked;                    /* the frames reach the mapper untagged: its unmarked frame option gave the p-bit */
		s32 router_vid;                   /* the router form judged (a VID, OMCID_PL_VID_UNTAGGED) */
	} gap;
};
#define OMCID_PL_REASON_PBIT_GAP "pbit_gap"   /*@ not delivered: the gap above (STATUS_SCHEMA §39 services[].reason) */
/* how the router's untagged frames are handled (untagged.source) — reported, never chosen by the module */ /*@ W1090, W1131 */
#define OMCID_PL_UT_NONE   0u   /* the router's port is on no bridge of the OLT's yet */
#define OMCID_PL_UT_OLT    1u   /* as the OLT set up the router's port: its ME 171 / ME 78 rule, its filters, or no VLAN
				 * operation at all (unchanged) — whether or not a service takes them */
#define OMCID_PL_UT_OWNER  2u   /* the owner's uvlan */
struct omcid_pl_untag {
	u8  source;
	s32 vid;                          /* what the OLT receives for them: a VID, OMCID_PL_VID_UNTAGGED, OMCID_PL_VID_NULL (dropped
					   * or not known) */
	s8  pcp;                          /* the priority added (-1 none / not known) */
	char why[160];
};
/* how the router point was chosen (router_point.source) */ /*@ TASKS #696 */
#define OMCID_PL_SRC_PLAN   1u   /* the OLT's own port whose bridge carries its services is on this point (R1) */
#define OMCID_PL_SRC_ROUTED 2u   /* the OLT put its services on another point (one the module lacks, or another LAN): they are
				  * realised at this point (R2 / R5) */
#define OMCID_PL_SRC_MODULE 3u   /* no point of the OLT's carries a service: the module's own point P0 (R1 / R2 on a port
				  * without services, R3, or no LAN yet) */
#define OMCID_PL_PLAN_MAX   8u   /* the plan's points the map lists */
struct omcid_pl_plan { u16 port, bridge, cls, inst; bool present; u8 services; };
/* where a local setting (uvlan / tvlan pair / mgmt_vlan) stands, as a code (struct omcid_pl_local.reason).
 * Not in force: */ /*@ TASKS #732 (W1147) */
#define OMCID_PL_R_OLT_ME78        "olt_me78"         /* the OLT sets the router port's VLAN handling with ME 78; its rule stands */
#define OMCID_PL_R_LAN_SLOT_HELD   "lan_slot_held"    /* the router port's VLAN handling slot is taken by another ME of the OLT's */
#define OMCID_PL_R_NO_LOCAL_ID     "no_local_id"      /* no free instance for the module's own rule / management port */
#define OMCID_PL_R_NO_BRIDGE       "no_bridge"        /* the OLT has put the router's port on no bridge yet */
#define OMCID_PL_R_NO_ROUTER_POINT "no_router_point"  /* the MIB file in use has no Ethernet UNI or VEIP for the router */
#define OMCID_PL_R_WRITE_FAILED    "write_failed"     /* the module could not write its rule (or create its management port) */
#define OMCID_PL_R_PAIR_REPLACED   "pair_replaced"    /* a later pair with the same router VLAN and priority is the one used */
#define OMCID_PL_R_NOT_RECEIVED    "not_received"     /* written, but the walk of the programmed sets (first match) says the
							* router does not receive its operator VLAN in this form, or its frames in
							* this form do not reach that VLAN (another local setting for it comes first) */ /*@ W1187 */
#define OMCID_PL_R_FILTER_REFUSES  "filter_refuses"   /* a service carries it, but the router's own bridge port's VLAN filter does
							* not admit it and cannot take it (R7's admission: why names it) */
#define OMCID_PL_R_OLT_MGMT_PORT   "olt_mgmt_port"    /* the OLT sets up the module's own management port itself */
#define OMCID_PL_R_NO_IP_HOST      "no_ip_host"       /* the MIB file in use has no IP host of the module (THE IP host, omcid_me_uni.c) to end the VLAN on */
/* the owner's TV delivery (local.tv.reason). Not in force: */ /*@ TASKS #740 (W1160) */
#define OMCID_PL_R_NO_TV           "no_tv"            /* the OLT set up no TV (multicast) service that reaches the router's port */
#define OMCID_PL_R_PROFILE_NO_SUBSCRIBER "profile_no_subscriber" /* a multicast profile of the OLT's, no subscriber
						       * (ME 310) for the router's port */ /*@ TASKS #841 */
#define OMCID_PL_R_NO_PORT_VLAN_SET "no_port_vlan_set" /* no subscriber, and the router's port has no VLAN handling of
						       * its own: the TV's tag would reach every frame */ /*@ TASKS #841 */
#define OMCID_PL_R_JOINS_DROPPED   "joins_dropped"    /* the router's channel requests on the chosen VLAN would not reach
						       * the operator (the router port's rules drop them, or no service takes them) */ /*@ TASKS #841 */
#define OMCID_PL_R_ZTE_TAGS        "zte_tags"         /* the OLT's ZTE ME 65282 sets the TV's downstream tags itself */
#define OMCID_PL_R_JOIN_VLAN_UNKNOWN "join_vlan_unknown" /* the module cannot tell which VLAN the OLT expects the joins on,
						       * or where the router port's rules send them */
#define OMCID_PL_R_TWO_TAGS        "two_tags"         /* the OLT expects the joins with two tags: the module cannot add both */
#define OMCID_PL_R_OLT_CONTROL     "olt_control"      /* the OLT's profile names a tag control the module does not realise */
/* In force (with `carried`): */
#define OMCID_PL_R_IN_FORCE        "in_force"         /* in force, and a service of the OLT carries what it sends */
#define OMCID_PL_R_NOT_CARRIED     "not_carried"      /* in force, but no port towards the OLT in the router's bridge admits it */
#define OMCID_PL_R_PER_GEM_RULE    "per_gem_rule"     /* in force; only a port behind its own per-GEM VLAN rule takes it (unknown) */
#define OMCID_PL_R_MAP_FULL        "map_full"         /* in force; the OLT set up more services than the map holds (unknown) */

struct omcid_pl_map {
	bool compiled;
	u32 mib_gen, compiled_ms;
	bool has_p, has_lan;
	u16 p_cls, p_inst, lan_bridge, lan_port;
	u8  lan_rule;
	u8  p_src;                        /* OMCID_PL_SRC_* */
	bool p_held;                      /* the choice was kept against a later plan: traffic has passed on it */
	char p_why[160];
	u32 nplan;
	struct omcid_pl_plan plan[OMCID_PL_PLAN_MAX];
	u32 nsvc;
	struct omcid_pl_svc svc[OMCID_PL_SVC_MAX];
	struct omcid_intent intent;
	bool untag_placed, mgmt_placed;   /* IN FORCE after the realisation (the handler's row / port), not only decided */ /*@ W1010 */
	u16 tr_placed;                    /* bit i = tvlan entry i in force */
	s8  mgmt_delivered;               /*@ -1 null (no mgmt_vlan, or not placed: conflicts[] says why), 0 placed but no ANI
					   * port of the router point's bridge carries the VID, 1 placed and carried (W995 G8) */
	/*@ W1010: where each local setting stands, in plain words (the Service Map's local.untag.why / tvlan[].why / mgmt_why) and,
	 * for a PVID / translation in force, whether a service of the OLT carries the VID it sends (local.*.carried: -1 not judged —
	 * not in force —, 0 no, 1 yes, 2 unknown). TASKS #732 (W1147): `reason` = the same state as a CODE (a static string, NULL
	 * while why is empty) — the Service Map's local.untag.reason / tvlan[].reason / mgmt_reason, which a page translates; why
	 * stays the plain English sentence for reports and agents. The codes: OMCID_PL_R_* below (STATUS_SCHEMA.md §39 `local`) */
	struct omcid_pl_local { char why[160]; s8 carried; const char *reason; } untag_st, tr_st[OMCID_INTENT_TR_MAX], mgmt_st;
	struct omcid_pl_untag ut;         /* the router's untagged frames (the OLT's / the owner's rule: R9 reports) */ /*@ W1090, W1131 */
	const char *dbl;                  /*@ W1451 QQ2: the router's DOUBLE-tagged frames of VLANs no row names, upstream, as the walk
					   * of P's sets leaves them — "dropped" · "passed" (both tags unchanged) · "other" (any other
					   * outcome, a third tag included); NULL = no state to walk (no router point / bridge, R5's
					   * routed point, a ME 78 whose own operation is not walked) */
	/* the owner's TV delivery (gpon.onu.mc_vlan, local.tv) — tv_st its state (carried: never judged);
	 * tv_placed = IN FORCE (the subscriber's update programmed the controls below); tv_sub the ME 310; the controls realised
	 * (G.988 9.3.27: us_ctrl attr 5 — OMCID_MC_US_STRIP ours —, us_tci attr 4, ds_ctrl / ds_tci attr 16); tv_join the VID the
	 * joins leave the module on (OMCID_PL_VID_UNTAGGED / a VID / OMCID_PL_VID_NULL not established) */ /*@ TASKS #740 (W1160) */
	struct omcid_pl_local tv_st;
	/* the router's port has NO subscriber (tv_nosub; its LAN tv_lan): a choice is the LAN port's multicast egress set
	 * alone, keyed by the router's bridge port (tv_sub), the joins crossing as its plain rules send them; tv_s the VID the TV
	 * comes with when the OLT names one (OMCID_PL_VID_UNTAGGED / a VID / OMCID_PL_VID_NULL) */ /*@ TASKS #841 */
	bool tv_nosub;
	u8 tv_lan;
	s32 tv_s;
	/*@ ... and the DRY evaluation of the same checks, a choice set or not (tv.json `choosable`, TASKS #740 follow-up): tv_can_ok =
	 * a choice could be put in force at the router's port (tv_can.reason NULL), else tv_can.reason / why say what refuses it;
	 * tv_now = what the router gets now as the OLT set it (OMCID_PL_VID_UNTAGGED / a VID; OMCID_PL_VID_NULL not known) */
	struct omcid_pl_local tv_can;
	bool tv_can_ok;
	s32 tv_now;
	bool tv_placed, tv_want;
	/* gpon.onu.mc_vlan "x" — the TV not delivered: tv_off = IN FORCE (the multicast core passes none of the router's joins
	 * on and holds none of its groups, omcid_mcc.h omci_mcc_tv_block_set, on LAN tv_off_lan); tv_can_off = the dry verdict for
	 * it (tv.json choosable.off: a TV service reaches the router's port and its LAN port is known — the tag checks above do not
	 * apply, nothing of the TV's tags is changed) */ /*@ W1437 */
	bool tv_off, tv_off_want, tv_can_off;
	u8 tv_off_lan;
	u16 tv_sub;
	u8  tv_us_ctrl, tv_ds_ctrl;
	u16 tv_us_tci, tv_ds_tci;
	s32 tv_join;
	u32 nconf;
	/* `src` = whose intent the entry could not place, set by conflict() from the rule —
	 * OMCID_PL_BY_OWNER for R7 (the owner's uvlan / tvlan / mgmt_vlan, the local intent); OMCID_PL_BY_MODULE for R8 (the module's
	 * own pass of the OLT's VLANs to the router, decision Q13) and for no rule (0: the module's own limits — the bridge ports past
	 * PL_PORTS, a refused write that names no entry); OMCID_PL_BY_OLT for R1-R6 (the OLT's provisioning, realised at the router
	 * point) */ /*@ TASKS #787 (W1338, W1399) */
	struct { u8 rule, src; char text[128]; } conf[OMCID_PL_CONF_MAX];
	u32 nunk;
	struct { u16 cls, inst; char field[24]; u32 raw; } unk[OMCID_PL_UNK_MAX];
	/* the T-CONTs with an Alloc-ID that no service's GEM port uses, with the GEM ports (outside every service) on them */ /*@ W979 */
	u32 ntc;
	struct { u16 inst, alloc; u8 ngem; u16 gems[OMCID_PL_GEMS]; } tc[OMCID_PL_TC_MAX];
};
const struct omcid_pl_map *omcid_place_map(void);
/* forget the model (every compile's start, a MIB rebuilt, the start) */
void omcid_place_reset(void);
/* forget the last choice and which port holds the LAN (a MIB rebuilt, the start: the hysteresis starts again) */
void omcid_place_forget(void);

/* the ME 171 rows the intent asks for, byte for byte vi_core.c's (uvlan_set, vt_row, ip_host_port): 0 = none */
bool omcid_place_row_untag(const struct omcid_vid_map *m, u8 row[16]);
bool omcid_place_row_tvlan(const struct omcid_vid_map *m, u8 row[16]);
void omcid_place_row_discard_untagged(u8 row[16]);

#endif
