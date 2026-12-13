/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_alu.h — THE NOKIA ISAM'S MULTICAST TAG AS THE G-010G-R FOLLOWS IT (W1462 part A1, TASKS #862). PURE tier.
 *
 * WHAT THE ORIGINAL DOES (DATA: CIG's MecMgr 3FE49717AOCK38, the G-010G-R's OMCI daemon, read with cig_mecmgr.py; the decode:
 * port_scoping/a4_specs/W1451_parts/SD.md §1, completed in port_scoping/a4_specs/W1462_parts/A1.md):
 *   THE RELEASE    MEC_AluSpecRegister @0x4624cc, run at the daemon's start and at a mode switch, reads the OLT-G row: vendor
 *                  ALCL and version bytes 4-5 = 00 02 -> "ALU ISAM-based OLT 4.0" -> the Alu40 functions (MEC_Alu40SpecFuncReg
 *                  @0x4b32f0); bytes 4-5 = 00 01 -> FTTU 4.6 - 4.10, any other -> "Default 4.7" (the Alu46 / Alu47 functions).
 *   THE FILLER     every multicast connection's record is built from its ME 310 / ME 309 (@0x429ec0: 309.5 -> the upstream IGMP
 *                  mode, 309.4 its TCI; 309.16 control 0 / 1 / 3 / 4 -> the downstream mode 7 / 3 / 4 / 5, its TCI) and then,
 *                  in ALU mode, handed to the release's slot 0x18 (MEC_AluTransMcVlanRules @0x4613e8). Alu40's (@0x4b3ca0):
 *                  the ME 47 of the subscriber's instance -> its TP pointer -> the ME 65297 of that instance (none of either:
 *                  the record stands); then the upstream mode := 0 (309.5's "pass" code) and, when the 65305 table of that
 *                  instance holds a row for 65297's MCVid (attribute 3; MCVid 0 never matches), its tx mode decides the
 *                  downstream: 1 -> 3 (309.16's strip); 2 -> MCVid 0x1000: 7 (309.16's pass), MCPbit (attribute 4) 8: 5 with
 *                  the VID MCVid (309.16's replace-VID), else 4 with the TCI (MCPbit << 13) + MCVid (309.16's replace-TCI); 3 ->
 *                  MCPbit 8: 5 with VID 0, else 4 with the TCI MCPbit << 13. No row: 309.16's downstream stands.
 *   THE ROWS       a 65305 attribute-2 row (6 bytes: byte 1 bit 7 add / clear, bits 0-1 the tx mode, bytes 2-3 the VID) goes
 *                  into gAlu40DsRules (MEC_Alu40DsVlanModeSubtableAction @0x4b7a0c): 5 entries keyed by the 65305 instance,
 *                  32 (tx mode, VID) slots each; an add sets the VID's slot or takes a free one (that function's slot choice,
 *                  kept), a clear empties the VID's slot.
 *   WHEN           a 65297 change (MEC_AluMeAction @0x466e48-0x466e64) and a 65305 row (@0x4b7bf0) restart the connection
 *                  timer: every connection is built again from the state then (ours: every ME 310 re-run at once, as a 309
 *                  refresh runs them — so the order of the Sets never matters).
 * OURS: the same values, given to msc_update's multicast ext-VLAN as the G.988 controls whose codes they are (us 0; ds 1 / 0 / 4 /
 * 3) — ONLY while the family in force is CIG's MecMgr (a G-010G-R model) AND the kept OLT as the last MIB build took it (the
 * modes' record, omcid_olt_built — the analogue of the daemon's start-time read) is an ISAM 4.0. Any other identity, release or
 * OLT: nothing here runs. The placement reads the same through omcid_alu_mc_tags (the Service Map: igmp.us_ctrl / ds_ctrl as
 * realised, igmp.by naming the class that decided).
 * NOT FOLLOWED (the record, W1462_parts/A1.md): the filler's second downstream mode (+0xc := 0: one multicast operation here),
 * a connection with no ME 310 (the filler fills one there too: what an enabled record with modes 0 does is EthMgr's, not
 * decoded), the Alu46 / Alu47 releases (FTTU OLTs: their own fillers; no held line is shown to select one), 65305 attribute 1
 * and the unicast builder (MEC_Alu40UpdatePvidInUni: its result's consumer is not decoded), 65297 attribute 2 (EthMgr's channel
 * package), 65304 (the clock), 65296 (the save), 65302 (RF video).
 * OMCID-FIX(alu40 mc tag): stock2 has no ALU class — this follows the G-010G-R's own daemon where its model is in force. One
 * defect of that daemon NOT copied: gAlu40DsRules has no clearing site (every load of the symbol in MecMgr's text: 14, in the
 * three functions above), so the original keeps a row across a MIB reset until the OLT clears it; ours go with the MIB build
 * that held the 65305 instance (mib->gen). */
#ifndef OMCID_ALU_H
#define OMCID_ALU_H

#include "base/base.h"

struct mib;
struct me;
struct omci_ctx;

#define OMCID_ALU_US 1u   /* the upstream IGMP control was set to 0 (the UNI's 65297) */
#define OMCID_ALU_DS 2u   /* the downstream control and TCI came from the UNI's 65305 row for 65297's MCVid */

/* the multicast subscriber sub (ME 310 instance)'s controls as its profile gives them (309 attrs 5 / 16): what the G-010G-R's
 * daemon makes of them on an ISAM 4.0 — the OMCID_ALU_* bits of what it decided (0 = nothing: not in force, no ME 47 / 65297);
 * us_inst / ds_inst (NULL = not wanted) = the 65297 / 65305 instance that decided */
u8 omcid_alu_mc_tags(struct mib *mib, u16 sub, u8 *us_ctrl, u8 *ds_ctrl, u16 *ds_tci, u16 *us_inst, u16 *ds_inst);
/* the dispatcher, after an OLT Set its class carried out (mask = the Set's): a 65305 table row taken, and for a 65297 Set or a
 * 65305 row every ME 310 programmed again (the daemon's connection timer) — nothing for any other class, or not in force */
void omcid_alu_olt_set(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u16 mask);
/* in force: the family CIG's MecMgr, the build's kept OLT an ISAM 4.0 (ALCL, version bytes 4-5 = 00 02) */
bool omcid_alu40(void);
/* the tests: the tx mode the rows give VID vid on 65305 instance inst (0 = none) */
u8 omcid_alu_tx_mode(const struct mib *mib, u16 inst, u16 vid);

#endif
