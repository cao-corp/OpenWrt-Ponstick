/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, MPD Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_MPD_INTERNAL MPD Interface - Internal
   @{
*/

#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_register.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_bert.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_reg_pma.h"
#include "drv_optic_reg_pma_inttx.h"

/* dual loop default values */
#define DEFAULT_DUAL_LOOP_MIN_AZ	15
#define DEFAULT_DUAL_LOOP_MIN_DET_BITS	1
#define DEFAULT_DUAL_LOOP_CAPTURE_WIDTH 0x7
#define DEFAULT_DUAL_LOOP_CAPTURE_DELAY 0x3
#define DEFAULT_DUAL_LOOP_AZ_DELAY	0x1

#define OPTIC_BFD_DATA_DELAY_DATA_DELAY 0
#define OPTIC_BFD_DATA_DELAY_BURST_CUT_A21 6
#define OPTIC_BFD_DATA_DELAY_BURST_CUT_OFFSET_A21 2

/*@ PMA+0x1B8 / PMA+0x1C0 bit 31 — the MPD CALIBRATION enable.
   ⚠ THESE TWO DEFINES ARE OURS, NOT THE VENDOR'S.  drv_optic_reg_pma.h names
     every dual-loop field from MATCH_ALL (bit 30) downwards and leaves bit 31
     unnamed, so there is no existing symbol to reuse and the literal 0x80000000
     would otherwise appear bare in the code.  They live here rather than in the
     register header to keep the generated vendor header untouched.
   ⚠ name_source = inferred.  The ROLE is verified from three oracle sites: it is
     SET by optic_ll_mpd_calib_set and by optic_ll_set_calibration_mode's mode==2
     arm (`lui $2,0x8000` @0x1919c then two `or`s), and READ by
     optic_ll_mpd_calib_get via `bgez` (a sign-bit test).  The NAME "CALIB" is a
     description of that behaviour, not a recovered vendor identifier.
   ⚠ Both are 0x80000000 and they are declared separately on purpose: every other
     field in this register pair has independent P0_/P1_ spellings with identical
     values, and collapsing them would be the one place a future P1-only change
     could not be expressed. */
#define PMA_P0_DUAL_LOOP_P0_CALIB 0x80000000
#define PMA_P1_DUAL_LOOP_P1_CALIB 0x80000000

/*@ #FAITHFUL-PORT(473 mpd exit) — 999zzzzzzzzzzl2: optic_ll_mpd_path_cfg_set (a datapath FLIP/INV
   read-modify-write) is DELETED. 7.5.1 has no such symbol; its only caller here was the 4.5.0 body of
   optic_ll_mpd_exit, and the oracle's optic_ll_mpd_exit touches neither datapath register. */
/**
	Initilized MPD module

	Note: All MPD DAC accessing routines have to block access via dac_lock!
*/
enum optic_errorcode optic_ll_mpd_init ( const struct optic_config_monitor
					 *monitor,
					 const enum optic_bosa_loop_mode
					 loop_mode)
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/*@ #FAITHFUL-999zzzzzzzzzzc2: a SEPARATE local for the three DAC probes.
	   7.5.1's optic_ll_mpd_init returns 0 UNCONDITIONALLY (`move $2,$zero`
	   @0x16704 in the epilogue) and so do we -- `ret` is initialised to
	   OPTIC_STATUS_OK and never assigned. Folding the DAC status into `ret`
	   would make this function start reporting a failure stock never reports,
	   which is a behaviour change wearing the clothes of a logging fix. */
	enum optic_errorcode dret;
	uint32_t reg;	/* mod_thr/bias_thr removed: unused */

	pma_w32 ( 0, gpon_bfd_slice_pdi_dual_loop_mod_status );
	pma_w32 ( 0, gpon_bfd_slice_pdi_dual_loop_bias_status );

	/*@ #FAITHFUL 999zzzj — 7.5.1 HARD-CODES TWO WHOLE DUAL-LOOP PRESETS and
	   selects between them on `old_cal_dualloop_reg`. It does not compose the
	   word from fields, and it writes the SAME word to both p0 and p1.
	   optic_ll_mpd_init @0x1656c:
	     16588  bne  $4, $3(=1), 0x166c8      ; a0 = old_cal_dualloop_reg
	     166b8  lui 0x1e / addiu 0x31da       ; == 1  -> 0x001E31DA
	     166c8  lui 0x02 / addiu 0x70de       ; != 1  -> 0x000270DE
	     166bc/166d0  sw $3, 0x1b8($2)        ; p0_dual_loop
	     16598        sw $3, 0x1c0($2)        ; p1_dual_loop, the SAME $3

	   THREE defects fixed at once, and the third is the largest:
	   (a) TRACEREG_EN (bit 28, 0x10000000) is CLEAR in both presets and we set
	       it unconditionally on both registers.
	   (b) The `!= 1` arm was NOT IMPLEMENTED AT ALL — we always built the
	       0x1E31DA shape. Both presets decompose against our own field masks
	       with zero residue, and they differ in FIVE fields:
	         MIN_AZ 15 vs 1 · MIN_DET_BITS 1 vs 3 · CAPTURE_WIDTH 7 vs 3 ·
	         AZ_DELAY 1 vs 3 · (plus bit 28 from (a))
	       ⚠ The arm we never implemented is the OPTIC_DISABLE (0) case, i.e.
	       the likely live default — `drv_optic_mpd.c:100` takes the field
	       straight off the `mpd_cfg_set` wire (+0x48) and we seed no default,
	       and a stock `optic mpdcg` read recorded at
	       include/drv_optic_mpd_interface.h:68-73 shows
	       old_cal_dualloop_reg = 0. So the MPD dual-loop auto-zero/capture
	       timing the bias servo depends on was wrong on every boot.
	   (c) STORE ORDER: the oracle writes p0_dual_loop, then p1_dual_loop, THEN
	       data_delay. We wrote data_delay in between.

	   ⚠ Written as two literals ON PURPOSE. 7.5.1 removed cid_size_p0/p1 and
	   cid_match_all_p0/p1 from the wire and hard-coded these words; a field
	   composition here would re-create configurability stock does not have.
	   Our own include/drv_optic_mpd_interface.h:125-134 already documented
	   both presets and that TRACEREG_EN is clear — the code just ignored it. */
#define OPTIC_MPD_DUAL_LOOP_PRESET_OLDCAL  0x001E31DAu
#define OPTIC_MPD_DUAL_LOOP_PRESET_DEFAULT 0x000270DEu
	reg = (monitor->old_cal_dualloop_reg == OPTIC_ENABLE) ?
	       OPTIC_MPD_DUAL_LOOP_PRESET_OLDCAL :
	       OPTIC_MPD_DUAL_LOOP_PRESET_DEFAULT;

	pma_w32 ( reg, gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32 ( reg, gpon_bfd_slice_pdi_p1_dual_loop );

	/*@ program default value in BFD.
	   #FAITHFUL 999zzzj: 0x165a0 `addiu $3,$zero,0x18` / `sw $3,0x1e0($2)` is
	   UNCONDITIONAL — the oracle has no chip-variant predicate on this path.
	   Our A21 arm already computed 0 | (6 << 2) == 0x18, so only the dead
	   `else` (which wrote 0) and the is_falcon_chip_a2x() test are removed. */
	pma_w32 ( OPTIC_BFD_DATA_DELAY_DATA_DELAY |
		  (OPTIC_BFD_DATA_DELAY_BURST_CUT_A21 <<
		   OPTIC_BFD_DATA_DELAY_BURST_CUT_OFFSET_A21),
		  gpon_bfd_slice_pdi_data_delay );

        /* configure the regulation speed parameters */
	reg = /* PMA_LOOP_REGULATION_BIAS_MOD_COMP | */
	      ((256 << PMA_LOOP_REGULATION_BIAS_C_SAT_OFFSET) &
	               PMA_LOOP_REGULATION_BIAS_C_SAT_MASK) |
	      ((4 << PMA_LOOP_REGULATION_BIAS_C_ALPHA_OFFSET) &
		     PMA_LOOP_REGULATION_BIAS_C_ALPHA_MASK) |
	      ((32 << PMA_LOOP_REGULATION_BIAS_C_FAST_OFFSET) &
	              PMA_LOOP_REGULATION_BIAS_C_FAST_MASK);

	if (loop_mode == OPTIC_BOSA_DUALLOOP) {
		reg |= ((1 << PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_OFFSET) &
			      PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK);
	}

	pma_w32 ( reg, gpon_bfd_slice_pdi_loop_regulation_bias );

	reg = /* PMA_LOOP_REGULATION_MODULATION_RESERVED | */
	      ((256 << PMA_LOOP_REGULATION_MODULATION_C_SAT_OFFSET) &
	               PMA_LOOP_REGULATION_MODULATION_C_SAT_MASK) |
	      ((4 << PMA_LOOP_REGULATION_MODULATION_C_ALPHA_OFFSET) &
		     PMA_LOOP_REGULATION_MODULATION_C_ALPHA_MASK) |
	      ((32 << PMA_LOOP_REGULATION_MODULATION_C_FAST_OFFSET) &
	              PMA_LOOP_REGULATION_MODULATION_C_FAST_MASK);

	if (loop_mode == OPTIC_BOSA_DUALLOOP) {
		reg |= ((1 <<
			PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_OFFSET) &
			PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK);
	}

	pma_w32 ( reg, gpon_bfd_slice_pdi_loop_regulation_modulation );

	/*@ #FAITHFUL 999zzzj: the ours-only `comparepattern` (PMA+0x1c4) write is
	   REMOVED. The oracle's optic_ll_mpd_init performs ELEVEN writes and not
	   one of them touches 0x1c4; a whole-module attributed sweep finds
	   optic_ll_mpd_exit as its only writer (with PMA+0x184 as the positive
	   control for that sweep). cid_mask_p0/p1 are no longer read here. */

	/* force to power up 1mA bias & modulation current DAC */
	reg = ((0x0
	        << PMA_POWERSAVE_BIAS_PD_OFFSET) &
		   PMA_POWERSAVE_BIAS_PD_MASK) |
	      ((0x0
	        << PMA_POWERSAVE_MODULATION_PD_OFFSET) &
		   PMA_POWERSAVE_MODULATION_PD_MASK) |
	      ((monitor->powersave == OPTIC_ENABLE)?
	       PMA_POWERSAVE_POWER_UP_EN : PMA_POWERSAVE_POWER_UP_OVR);
	pma_w32 ( reg, gpon_bfd_slice_pdi_powersave );

	reg = ((3 << PMA_DAC_CTRL_BIAS_EN_OFFSET) &
	             PMA_DAC_CTRL_BIAS_EN_MASK) |
	      ((3 << PMA_DAC_CTRL_MODULATION_EN_OFFSET) &
	             PMA_DAC_CTRL_MODULATION_EN_MASK);
	pma_w32 ( reg, gpon_bfd_slice_pdi_dac_ctrl );

	/*@ 991 (#193) — THE OVL THRESHOLD PROGRAMMING MOVED TO optic_mpd_init, which is where
	   the oracle does it (@0xc6d8, via four optic_calc_*2reg conversions then
	   optic_ll_mpd_thresholds_set). The oracle's own optic_ll_mpd_init @0x1656c is arity 3 and
	   NEVER touches PMA+0x180/0x184/0x188 — the register-layer spec's cross-site census lists
	   optic_ll_mpd_thresholds_set as their only writer — so this whole block was ours-only.
	   It also carried the `2^11`-is-XOR defect that made the bias over-current threshold 13x
	   too low, measured on the r148 clone as PMA+0x180 = 0x00078140 (BIAS_THR 120 vs the 1575
	   this comment claimed). Do not reintroduce a threshold write at this layer. */
	/*@ 🔴 980 — TWO DIVERGENCES FIXED IN PLACE, both found by asking who else
	   writes these registers rather than whether a function was present:
	     (a) the persistency constant was 0xffff; the oracle writes 0xFFFE
	         (`ori $3,$zero,0xfffe` @0x16358);
	     (b) the STORE ORDER was ctrl -> sumctrl -> persistency; the oracle
	         writes persistency FIRST @0x1635c, then ctrl @0x16360, then
	         sumctrl @0x16364. Order only fails to matter if the persistency
	         counter does not gate the comparators, and nothing establishes
	         that, so faithful order is the only defensible choice.
	   ⚠ The call to the new primitive optic_ll_mpd_thresholds_set does NOT go
	   here — see the patch header. The oracle calls it from optic_mpd_init
	   @0xc6d8, one layer UP, and putting it here created a real
	   OURS-EXTRA-CALLEE row the gate caught. Wiring it correctly is #193. */

	/*@ #FAITHFUL 999zzzj — THE LAST ours-only threshold write AT THIS LAYER IS
	   NOW GONE, which is what patch 991's own note above asked for. The oracle
	   never writes PMA+0x184 in optic_ll_mpd_init; optic_mpd_init ->
	   optic_ll_mpd_thresholds_set (drv_optic_mpd.c:311) is the correct and only
	   writer, and it already uses the oracle's 72*B + 88*M. The line removed
	   here carried the 4.5.0 coefficient 122 instead of 88, so it programmed a
	   wrong laser over-current sum threshold — transient, because
	   thresholds_set runs afterwards and overwrites it, but a real bus event
	   with a wrong value in the window between them. */

	/*@ flip datapath P0/P1.
	   #FAITHFUL 999zzzj: the oracle writes the ABSOLUTE value 1 with no read —
	   0x165e4 `sw $3,0x1bc($2)` and 0x165ec `sw $3,0x1c8($2)` with $3 = 1 set
	   at 0x165c0. optic_ll_mpd_path_cfg_set is a read-modify-write, so it
	   PRESERVES whatever P0_PRG_EN/PRG_DATA the register already holds where
	   the oracle clears them. This is the sanctioned direction (we RMW, stock
	   writes absolute); nothing here turns an absolute write into an RMW.
	   (optic_ll_mpd_path_cfg_set was deleted by 999zzzzzzzzzzl2: the oracle's
	   optic_ll_mpd_exit, decoded whole, has no datapath access.) */
	pma_w32 ( PMA_P0_DATAPATH_P0_FLIP, gpon_bfd_slice_pdi_p0_datapath );
	pma_w32 ( PMA_P1_DATAPATH_P1_FLIP, gpon_bfd_slice_pdi_p1_datapath );
	/*@ #FAITHFUL 999zzzj — THE MISSING INIT STEP. The oracle ends
	   optic_ll_mpd_init with six optic_ll_mpd_dac_set calls, pulsing each of
	   the three DACs (1,1) then (0,0):
	     165f0 (0,1,1)  16600 (0,0,0)  checked @16608
	     16634 (2,1,1)  16644 (2,0,0)  checked @1664c
	     16678 (3,1,1)  16688 (3,0,0)  checked @16690
	   Oracle channels 0/2/3 are our OPTIC_DAC_TIA_OFFSET / _P0_LEVEL /
	   _P1_LEVEL — base-1 vs base-0 on the two LEVEL DACs, the equivalence
	   already recorded at the head of optic_ll_mpd_dac_set in this file.
	   ⭐ WHY THE PULSE MATTERS, in our own words further down this file: "DAC
	   is not triggered if value is already in register, so drive delta (avoid
	   bootup problem, when analog is floating but digital was reset)." Omitting
	   it means the three DACs may never latch at cold boot.
	   ⚠ FAITHFULNESS DETAILS, all three deliberate: only the SECOND call of
	   each pair is checked; the failure is LOGGED and NOT propagated; and
	   optic_ll_mpd_init returns 0 on every path (single `jr $ra` @0x16708
	   preceded by `move $2,$zero`), so optic_mpd_init's `bnez $2` @0xc724 is
	   dead by construction and must stay that way. Do not add propagation.
	   ⚠ Our deferred mixed-sign reject (patch 999d, currently disarmed) tests
	   the PRODUCT with `bltz`; (1,1) gives 1 and (0,0) gives 0, so neither
	   pair trips it even once it is armed. No interaction. */
	/*@ #FAITHFUL-999zzzzzzzzzzc2: SEVERITY, then text. All three of 7.5.1's
	   arms call optic_debug_print at LEVEL 1 (`addiu $4,$zero,0x1` @0x16618,
	   @0x1665c, @0x1669c), i.e. WRN. optic_debug_print emits only when
	   `level >= optic_debug_level` and that variable initialises to ERR(2) on
	   BOTH sides (ours: drv_optic_linux.c `optic_debug_level = OPTIC_DBG_ERR`;
	   the oracle's .data+0x364 seeds 2). So these three lines are SILENT on a
	   stock boot -- and ours were OPTIC_DEBUG_ERR, i.e. three error lines
	   printed during MPD init that stock never shows. Same class as the two
	   ours-only ONU_DEBUG_ERR calls removed from ssb_data_write in 999zzzzc6.
	   The text is the oracle's own, which also restores the return code we
	   were discarding -- ours named the function in prose and dropped the
	   status; 7.5.1 passes __func__ and the code.
	   ⚠ The three UNCHECKED (1,1) pulses stay unchecked: the oracle has
	   exactly three messages for six calls, so it checks the same three. */
	optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, 1, 1 );
	dret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, 0, 0 );
	if (dret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_WRN("%s: MPD offset DAC set failed! (%d)",
				__func__, dret);
	optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 1, 1 );
	dret = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 0, 0 );
	if (dret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_WRN("%s: P0 level DAC set failed! (%d)",
				__func__, dret);
	optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 1, 1 );
	dret = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 0, 0 );
	if (dret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_WRN("%s: P1 level DAC set failed! (%d)",
				__func__, dret);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_MPD == ACTIVE))
	optic_ll_mpd_dump ();
#endif

	return ret;
}

/*@ #FAITHFUL-PORT(473 mpd exit) — 999zzzzzzzzzzl2: 7.5.1's optic_ll_mpd_exit @0x16710 (212 B), whole.
   ⛔ STILL UNCALLED, AS IN THE ORACLE (0 non-debug references on either side; drv_optic_common.c's
   BOSA-to-OMU arm explains why its call was removed). Do not wire it into a teardown: the two presets
   are the mutually exclusive arms optic_ll_mpd_init selects between, not a reset sequence.
   dualloop_sel: the oracle tests a0 == 1 exactly as optic_ll_mpd_init tests old_cal_dualloop_reg
   (INFERENCE that it is the same field: no caller exists to say). */
enum optic_errorcode optic_ll_mpd_exit ( const uint32_t dualloop_sel )
{
	enum optic_errorcode ret, r;
	const uint32_t reg = (dualloop_sel == 1) ?
			     OPTIC_MPD_DUAL_LOOP_PRESET_OLDCAL :	/*@ @0x16730 */
			     OPTIC_MPD_DUAL_LOOP_PRESET_DEFAULT;	/*@ @0x1674c */

	pma_w32 ( reg, gpon_bfd_slice_pdi_p0_dual_loop );		/* +0x1b8 */
	pma_w32 ( reg, gpon_bfd_slice_pdi_p1_dual_loop );		/* +0x1c0 */
	pma_w32 ( LOOP_REGULATION_BIAS_RESET,
		  gpon_bfd_slice_pdi_loop_regulation_bias );		/* +0x1a0 */
	pma_w32 ( LOOP_REGULATION_MODULATION_RESET,
	          gpon_bfd_slice_pdi_loop_regulation_modulation );	/* +0x1a4 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_comparepattern );		/* +0x1c4 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_powersave );			/* +0x1d4 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_dac_ctrl );			/* +0x1e4 */

	/*@ raw channels 0 / 2 / 3 in the oracle; no early return — the LAST
	   non-zero status wins (@0x167a0 move, @0x167b4 movn, @0x167c0 movz) */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, 0, 0 );
	r = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 0, 0 );
	if (r != OPTIC_STATUS_OK)
		ret = r;
	r = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 0, 0 );
	if (r != OPTIC_STATUS_OK)
		ret = r;

	pma_w32 ( 1, gpon_bfd_slice_pdi_dual_loop_mod_init );		/* +0x190 */
	pma_w32 ( 1, gpon_bfd_slice_pdi_dual_loop_bias_init );		/* +0x194 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_gain_ctrl );			/* +0x1e8 */

	return ret;
}
#if 0
enum optic_errorcode optic_ll_mpd_level_get ( const enum optic_search_type type,
					      int16_t *level )
{
	uint32_t reg;
	switch (type) {
	case OPTIC_SEARCH_OFFSET_COARSE:
		reg=pma_r32 (gpon_bfd_slice_pdi_tiaoffset);
		reg=(reg&PMA_TIAOFFSET_OFFSETCOARSE_MASK)>>PMA_TIAOFFSET_OFFSETCOARSE_OFFSET;
		break;
	case OPTIC_SEARCH_OFFSET_FINE:
		reg=pma_r32 (gpon_bfd_slice_pdi_tiaoffset);
		reg=(reg&PMA_TIAOFFSET_OFFSETFINE_MASK)>>PMA_TIAOFFSET_OFFSETFINE_OFFSET;
		break;
	case OPTIC_SEARCH_P0_COARSE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p0level);
		reg=(reg&PMA_P0LEVEL_LEVELCOARSE_MASK)>>PMA_P0LEVEL_LEVELCOARSE_OFFSET;
		break;
	case OPTIC_SEARCH_P0_FINE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p0level);
		reg=(reg&PMA_P0LEVEL_LEVELFINE_MASK)>>PMA_P0LEVEL_LEVELFINE_OFFSET;
		break;
	case OPTIC_SEARCH_P1_COARSE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p1level);
		reg=(reg&PMA_P1LEVEL_LEVELCOARSE_MASK)>>PMA_P1LEVEL_LEVELCOARSE_OFFSET;
		break;
	case OPTIC_SEARCH_P1_FINE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p1level);
		reg=(reg&PMA_P1LEVEL_LEVELFINE_MASK)>>PMA_P1LEVEL_LEVELFINE_OFFSET;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}
	if (reg & 0x100)
		*level =-abs(reg & 0xff);
	else
		*level = abs(reg & 0xff);

	return OPTIC_STATUS_OK;
}
#endif

/*@ #FAITHFUL-999zzzzzzzzzze7 (W261, task #350) — TWO MORE 4.5.0 BODIES DELETED HERE:
   `optic_ll_mpd_level_set' and `optic_ll_mpd_level_find_bfd'. Neither exists in
   port_scoping/oracle_751/ko/mod_optic.ko (`readelf -sW': absent), and after the `calmcf'
   verb went they have zero callers (`re_callees --callers' on
   port_scoping/snapshots/mod_optic.r489.ko: level_find_bfd <- optic_mpd_level_search only;
   level_set <- level_find_bfd 4x / dac_level_search 3x / level_search 1x / ratio_measure 1x,
   i.e. every one of them inside the removed chain).
   ⭐⭐ THE LESSON THIS CODE IS THE EVIDENCE FOR, KEPT BECAUSE THE CODE IS NOT (999n / #192):
   this function used to be called `optic_ll_mpd_level_find', the SAME NAME the oracle gives a
   completely different 3300-byte function (@0x17770: golden-section bisection + two walk-out
   loops + a level_search_fine sweep, median-of-3, SEVEN args, ZERO shared callees with this
   one's iterative BFD-comparator search with gain halving, SIX args). Because both sides had
   the name, `coverage_ledger' and `port_queue' — which ask "is the NAME present" — were blind
   to the divergence for months. `ko_audit' did see it (OURS-EXTRA-CALLEE + MISSING-CALLEE)
   and nothing joined those rows to the engine work they were blocking. The oracle's body now
   owns the name (below) and serves slot 41; this one is gone.
   ⚠ `optic_ll_mpd_level_set' is the other half of that story: a per-field read-modify-write
   of the PMA p0level/p1level registers plus a 4.5.0 "refresh toggle", where 7.5.1 writes the
   pair with the single `sw' in `optic_ll_mpd_dac_set'. With this deleted, dac_set is the only
   writer of those fields in either module. */

enum optic_errorcode optic_ll_mpd_disable_powersave(void) {
	/* set MPD to no power save, part of GPONSW-593,
	 * just in case via CLI powersave was enabled */
	pma_w32 ( 0, gpon_bfd_slice_pdi_p0_bfd_powersave );
	pma_w32 ( 0, gpon_bfd_slice_pdi_p1_bfd_powersave );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_loop_set ( const struct optic_config_monitor
					     *monitor,
					     enum optic_loop_mode *loopmode,
					     const enum optic_loop_mode
					     loopmode_p0,
					     const enum optic_loop_mode
					     loopmode_p1 )
{

	/*@ 999zzzzi mpd_loop_set_ctrltype_only — THIS FUNCTION WAS OVERWRITING THE DUAL-LOOP PRESET
	   THAT optic_ll_mpd_init HAD JUST ESTABLISHED, AND IT UNDID PART OF PATCH 999zzzj.
	   The oracle's optic_ll_mpd_loop_set @0x16994 is 176 bytes and does exactly ONE thing per
	   channel: update the 2-bit CONTROL_TYPE field of the loop_regulation register. Decoded in
	   full (every line DATA, llvm-objdump -d -r):
	     16994  sltiu $2, $5, 0x2        ; $5 = loopmode_p0
	     16998  bnez  $2, 0x169b4        ; p0 < 2 (INTRABURST or INTERBURST) -> clear arm
	     169a4  beq   $5, 2, 0x169d0     ; p0 == 2 (DUALLOOP)                -> set arm
	     169ac  jr    $ra / -0xfa1       ; anything else: OPTIC_STATUS_POOR
	     169b4  lw $5,0x1a0($3) / and $4,$5,-4      / sw 0x1a0   ; CONTROL_TYPE = 0
	     169d0  lw $5,0x1a0($3) / and,-4 / ori 0x1  / sw 0x1a0   ; CONTROL_TYPE = 1
	     169ec.. the SAME two arms again on 0x1a4 for loopmode_p1, then return 0
	   `and $4, $5, -4' clears bits [1:0], and PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK is
	   0x00000003 -- so our two pma_w32_mask CONTROL_TYPE writes were already oracle-exact, and
	   they are all that survives here.
	   ⛔ THE ORACLE DOES NOT TOUCH p0_dual_loop / p1_dual_loop IN THIS FUNCTION AT ALL, and its
	   a0 is dead (clobbered with -4 at 0x169a8 before any use), so it never reads
	   monitor->cid_size_p0/p1 either. Confirmed by reg_effect --root: the oracle's whole
	   loop_set has 8 effects, all on 0x1a0/0x1a4; ours had 38.
	   🔴 WHY THIS WAS A REAL DEFECT AND NOT A REFACTOR. optic_ll_mpd_init writes the dual-loop
	   word ONCE as a whole-word preset -- 0x001E31DA or 0x000270DE, selected on
	   old_cal_dualloop_reg -- to BOTH p0 and p1 (that is patch 999zzzj, whose comment above
	   documents the same decode). Every live oracle writer of pma+0x1b8/0x1c0 is mpd_init,
	   rogue_int_set, or the two calibration_mode functions; the accessor family
	   (az_delay_set, calib_set, capture_width_set, min_det_set, _exit) is DEAD -- 0 relocations
	   each, positive control optic_ll_mpd_dac_set = 31. So stock sets this word at init and
	   never rewrites it. We rewrote it on every loop_set, and the fields disagree:
	     BOTH presets have TRACEREG_EN = 0, IB_CHECK = 0, COMPARE_METHOD = 0, MIN_BITS = 8.
	     INTRABURST  set TRACEREG_EN 0 -> 1 and MIN_BITS 8 -> monitor->cid_size_p0
	     INTERBURST  set TRACEREG_EN 0 -> 1, IB_CHECK 0 -> 1, MIN_BITS 8 -> 15
	     DUALLOOP    set MIN_BITS 8 -> monitor->cid_size_p0
	     every arm   called optic_ll_mpd_az_delay_set(1,1), forcing AZ_DELAY 3 -> 1 on the
	                 DEFAULT preset (the live one -- a stock `optic mpdcg' read recorded at
	                 include/drv_optic_mpd_interface.h:68-73 has old_cal_dualloop_reg = 0)
	   ⇒ TRACEREG_EN is the sharpest part: 999zzzj cleared it deliberately because both oracle
	   presets have it clear, and this function set it straight back on two arms out of three.
	   ⚠ optic_ll_mpd_az_delay_set survives as a function (it is a real oracle symbol) and is now
	   uncalled on our side too, exactly as in 7.5.1. Do NOT delete it and do NOT "restore" these
	   calls: the AZ_DELAY field is part of the preset word mpd_init owns.
	   ⚠ ORDER AND ERROR SEMANTICS PRESERVED: the oracle validates and writes p0 FIRST, then
	   validates p1, so an invalid loopmode_p1 leaves the p0 write already applied. Ours did that
	   and still does. */
	(void) monitor;

	switch (loopmode_p0) {
	case OPTIC_LOOPMODE_INTRABURST:
	case OPTIC_LOOPMODE_INTERBURST:
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, (0 <<
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_OFFSET) &
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK,
			       gpon_bfd_slice_pdi_loop_regulation_bias );
		break;
	case OPTIC_LOOPMODE_DUALLOOP:
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, (1 <<
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_OFFSET) &
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK,
			       gpon_bfd_slice_pdi_loop_regulation_bias );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	switch (loopmode_p1) {
	case OPTIC_LOOPMODE_INTRABURST:
	case OPTIC_LOOPMODE_INTERBURST:
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		        (0 <<PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_OFFSET)
			& PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
			gpon_bfd_slice_pdi_loop_regulation_modulation );
		break;
	case OPTIC_LOOPMODE_DUALLOOP:
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
			(1 <<PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_OFFSET)
			& PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
			gpon_bfd_slice_pdi_loop_regulation_modulation );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}
	loopmode[0] = loopmode_p0;
	loopmode[1] = loopmode_p1;

    	return OPTIC_STATUS_OK;
}

/**
	Sets the integration coefficient for Bias/Modulation.
*/
enum optic_errorcode optic_ll_mpd_cint_set ( const enum optic_current_type
                                             type,
                                             const uint8_t intcoeff,
                                             const uint16_t saturation )
{
	uint32_t reg;

	/*@ #FAITHFUL-PORT(473 cint set) — 999zzzzzzzzzzl93, W609 §0x16a44: 7.5.1 has one layout —
	   `(r & 0xc001ffff) | ((intcoeff<<26) & 0x3c000000) | ((saturation<<17) & 0x3fe0000)` on pma+0x1a0
	   (type 0) / pma+0x1a4 (type 1), @0x16a64-0x16a9c / @0x16aa8-0x16adc — and no chip-version test; the
	   4.5.0 A1x arm (coefficient at bit 27, 0x7fe0000 saturation) is gone. */
	switch (type) {
	case OPTIC_BIAS:
		reg = ((intcoeff << PMA_LOOP_REGULATION_BIAS_C_INT_OFFSET_A21) &
				    PMA_LOOP_REGULATION_BIAS_C_INT_MASK_A21) |
		      ((saturation << PMA_LOOP_REGULATION_BIAS_C_SAT_OFFSET) &
		                      PMA_LOOP_REGULATION_BIAS_C_SAT_MASK_A21);

		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_C_INT_MASK_A21 |
		               PMA_LOOP_REGULATION_BIAS_C_SAT_MASK_A21, reg,
			       gpon_bfd_slice_pdi_loop_regulation_bias );
		break;
	case OPTIC_MOD:
		reg = ((intcoeff <<
				PMA_LOOP_REGULATION_MODULATION_C_INT_OFFSET_A21) &
				PMA_LOOP_REGULATION_MODULATION_C_INT_MASK_A21) |
		      ((saturation <<
		      		PMA_LOOP_REGULATION_MODULATION_C_SAT_OFFSET) &
				PMA_LOOP_REGULATION_MODULATION_C_SAT_MASK_A21);

		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_C_INT_MASK_A21 |
		               PMA_LOOP_REGULATION_MODULATION_C_SAT_MASK_A21, reg,
			       gpon_bfd_slice_pdi_loop_regulation_modulation );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	Sets the DAC values coarse/fine for TIA offset and P0 / P1 level DAC.

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!
*/
/*@*
	Pack a (coarse, fine) DAC pair into a level-DAC register code word.

	ORACLE_FAITHFUL — oracle optic_ll_mpd_cf_code @0x16370, 224 B, straight-line,
	no loops, no movz/movn, one jr $ra @0x16448.

	THE ORACLE'S 15 ARGUMENTS ARE 2 SCALARS + A 12-WORD DESCRIPTOR PASSED BY
	VALUE + AN OUT-POINTER — not 15 positional parameters.  Spec §0.3 proves it
	three independent ways: the stack-arg offset computation (frame 0x20, a2/a3
	homes at sp+0x28/0x2c pin arg15 at sp+0x58, and 0x58-0x20 = 0x38 =>
	(0x38-0x10)/4+4 = argument 15); a 16-byte block-copy forwarding loop in
	optic_ll_mpd_level_search_fine (0x175a0..0x175cc); and
	optic_ll_mpd_cfratio_p_find materialising all 12 words as locals
	(sp+0x50..sp+0x7c) and copying them 1:1 into the outgoing slots.
	Transcribing 15 positional parameters would turn every argument into a guess.

	WE PASS THE DESCRIPTOR BY POINTER, NOT BY VALUE, AND THAT IS DELIBERATE.
	The behaviour is identical: the only non-stack store in the oracle's whole
	224 B is `sw $4,0x0($5)` @0x16440 to *code, so the descriptor is read-only
	here (spec §8's store census: 5 stores, 4 to $sp, 1 to arg15).  A pointer
	removes a 48-byte stack copy from a function the sweep engine calls up to 277
	times per pass, and it keeps "args 8..14 are never read" as a fact about the
	struct rather than seven dead parameters.  Nothing about this reaches a wire
	or an ioctl payload, so there is no ABI risk.
	The ONLY members read here are coarse_shift (m1), coarse_sign_bit (m2),
	fine_shift (m3) and fine_sign_bit (m4).  The only `lw`s in the oracle's span
	are from sp+0x2c, 0x30, 0x34, 0x38 and 0x58.

	THE SIGN RULE IS NOT "one bit per field", AND THE NAIVE VERSION IS WRONG.
	Two stores land in branch delay slots and therefore execute unconditionally:
	  0x163b8 `sllv $4,$9,$6` (delay of `bnez $5,0x163c8`) sets acc = 1<<m2 on the
	          coarse<0 path even when fine != 0
	  0x163d8 `or $4,$4,$7`   (delay of `bnez $2,0x163e4`) sets the fine sign bit
	          on the fine<0 path even when coarse != 0
	and the two fall-through tails (0x163bc..0x163c4 and 0x163dc..0x163e0) add the
	OTHER field's sign bit when this field's partner is ZERO.  Full truth table,
	walked instruction by instruction over 0x163a8..0x163e0:
	    coarse   fine    sign bits set
	    >= 0     >= 0    none
	    >  0     <  0    m4
	    == 0     <  0    m4 AND m2
	    <  0     >  0    m2
	    <  0     <  0    m2 AND m4
	    <  0     == 0    m2 AND m4
	i.e. a field's sign bit is set when THAT field is negative, OR when it is zero
	and the other one is negative.  Presumably a "negative zero" encoding the DAC
	polarity chain needs; whatever the reason, an independent
	`sign_c = (c<0); sign_f = (f<0)` is a DIFFERENT function -- and it is exactly
	what our optic_ll_mpd_dac_set currently open-codes (see the RESIDUAL section
	of this patch's cf_code entry).

	The range gate is UNSIGNED on the magnitudes (`sltiu $6,$3,0x100` @0x163e4 and
	`sltiu $6,$8,0x100` @0x163ec, the second in a delay slot so both bounds are
	computed on either arm), so the accepted window is abs() <= 255 in both fields
	-- NOT [-256,255].  On failure it prints at ERR level and returns -0xfae with
	*code UNTOUCHED.
*/
enum optic_errorcode optic_ll_mpd_cf_code ( const int16_t coarse,
                                            const int16_t fine,
                                            const struct optic_ll_mpd_dac_layout
                                            *layout,
                                            uint32_t *code )
{
	int32_t c = coarse;
	int32_t f = fine;
	uint32_t mag_c = abs (c);
	uint32_t mag_f = abs (f);
	uint32_t sign = 0;

	if (c < 0) {
		sign = 1u << layout->coarse_sign_bit;
		if (f == 0)
			sign |= 1u << layout->fine_sign_bit;
	}
	if (f < 0) {
		sign |= 1u << layout->fine_sign_bit;
		if (c == 0)
			sign |= 1u << layout->coarse_sign_bit;
	}

	if ((mag_c >= 0x100) || (mag_f >= 0x100)) {
		OPTIC_DEBUG_ERR("%s: out of limits! (coarse=%d fine=%d)",
		                __func__, c, f);
		return OPTIC_STATUS_INVAL;
	}

	*code = (mag_f << layout->fine_shift) |
	        (mag_c << layout->coarse_shift) | sign;

	return OPTIC_STATUS_OK;
}

/*@*
   level + cfratio -> DAC code word.  The DIVIDE variant of optic_ll_mpd_cf_code:
   where cf_code is handed a (coarse, fine) pair, this one is handed a single LEVEL
   and derives the pair from it using the coarse/fine ratio.
   #FAITHFUL-PORT 7.5.1 anon@0x171d0 (260 B, 0x171d0..0x172d0, frame 0x30).

   ⚠ THE ORACLE'S NAME IS STRIPPED.  llvm-objdump labels this span
     `optic_ll_mpd_rogue_int_set+0x15c` because that symbol ends 8 bytes earlier; it
     is NOT a tail body of it — it has its own `addiu $sp,$sp,-0x30` prologue and its
     own `jr $ra` @0x172cc, and no `j` from rogue_int_set targets it.

   THE ARITHMETIC, instruction for instruction:
     @0x171f0  bgez $4            -> sign branch on the SIGNED level
     @0x17210  subu (DELAY SLOT)  -> mag = -level, taken unconditionally on that arm
     @0x17220  addiu $5,$zero,0x9 -> optic_shift_u32(mag, 9)     <-- A LITERAL 9
     @0x17238  divu $zero,$2,$16  -> q = (mag<<9) / cfratio      <-- RAW, see below
     @0x17250  movz $2,$20,$16    -> clamp q to 0xff when q >= 0x100
     @0x1725c  optic_mult_u32(q, cfratio)                        <-- the CLAMPED q
     @0x1727c  optic_div_round_u32(p, 0x200)
     @0x17284  subu (DELAY SLOT)  -> fine = mag - (r & 0xffff)
     @0x17290  movz $17,$20,$2    -> clamp fine to 0xff when fine >= 0x100
     @0x17298  *code = (q << coarse_shift) | sign | (fine << fine_shift)

   ⚠⚠ THE `9` AT @0x17220 IS A LITERAL, **NOT** layout->fine_shift, and the two are
     easy to confuse because fine_shift is ALSO 9 at both known call sites.  Verified
     directly: the instruction is `addiu $5, $zero, 0x9`, an immediate with no
     relocation and no load from the descriptor.  If a future descriptor ever carries
     a different fine_shift this must stay 9.
   ⚠ BOTH `movz` MOVE WHEN THE THIRD OPERAND IS ZERO, and in both cases that operand
     is the "in range" predicate — so the move IS the clamp, not the pass-through.
     Inverting either one silently produces a saturated code word for every in-range
     input.
   🔴 SAFETY DEVIATION, DELIBERATE AND THE ONLY ONE HERE: @0x17238 is a RAW hardware
     divide with NO zero check.  On MIPS32 `divu` by zero is architecturally
     UNPREDICTABLE and the oracle reports nothing.  Our only caller reaches this path
     with cfratio = (uint16)cfratio_sel and cfratio_sel != 0, so cfratio == 0 needs a
     caller passing a non-zero multiple of 65536 — reachable by construction, never
     reached in practice.  We return OPTIC_STATUS_ERR instead of executing the divide.
     Recorded as a divergence rather than smuggled in: it converts an undefined result
     into a defined error, and it cannot change behaviour on any input the oracle
     itself handles.
*/
static enum optic_errorcode optic_ll_mpd_cfratio_code ( const int16_t level,
                                                        const uint16_t cfratio,
                                                        const struct
                                                        optic_ll_mpd_dac_layout
                                                        *layout,
                                                        uint32_t *code )
{
	int32_t l = level;
	uint32_t mag;
	uint32_t sign = 0;
	uint32_t q, p, r, fine;
	enum optic_errorcode ret;

	if (l < 0) {
		sign = (1u << layout->fine_sign_bit) |
		       (1u << layout->coarse_sign_bit);
		mag = (uint32_t) (-l);
	} else {
		mag = (uint32_t) l;
	}

	q = optic_shift_u32 ( mag, 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* 🔴 see the SAFETY DEVIATION note above — the oracle divides unguarded. */
	if (cfratio == 0)
		return OPTIC_STATUS_ERR;

	q = q / cfratio;
	if (q >= 0x100)
		q = 0xff;

	p = optic_mult_u32 ( q, cfratio, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	r = optic_div_round_u32 ( p, 0x200, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	fine = mag - (r & 0xffff);
	if (fine >= 0x100)
		fine = 0xff;

	*code = (q << layout->coarse_shift) | sign |
	        (fine << layout->fine_shift);

	return OPTIC_STATUS_OK;
}

/*@*
   Write one DAC code word, then measure the comparator DUTY CYCLE at that code.
   #FAITHFUL-PORT 7.5.1 anon@0x172d4 (436 B, 0x172d4..0x17484, frame 0x48).

   Returns a 0..255 duty in *result: the fraction of `rounds` sample groups in which
   at least 3 of 5 consecutive hardware samples saw the comparator asserted.

   THE SHAPE:
     @0x17304  last = (*stat_reg & seq_mask) >> seq_shift        <-- BEFORE the write
     @0x17310  *code_reg = code                                  <-- THE REGISTER WRITE
     @0x17338  *result = 0
     outer  i = 0 .. rounds-1
       inner  k = 5 downto 1
         wait for the SEQUENCE field to change: at most 255 reads / 254 x optic_udelay(1)
         hits += (comparator field != 0)
       if (hits >= 3) (*result)++
     @0x17408  optic_mult_u32(*result, 0xff)
     @0x17424  optic_div_round_u32(p, rounds)
     @0x1743c  *result = v & 0xff                                <-- DELAY SLOT
     @0x1744c  if (!no_invert) *result = ~*result                <-- `nor`

   ⚠ THE `sw $3,0x0($4)` @0x17310 IS THE CODE REGISTER, NOT *result.  $4 still holds
     a0 there and is only reloaded with the result pointer at 0x17318, ONE instruction
     later; the *result zeroing is the `sb $zero,0($4)` @0x17338.  Two different
     pointers four instructions apart — misreading this makes the function look like
     it never writes hardware at all.
   ⚠ THE SEQUENCE SNAPSHOT IS TAKEN BEFORE THE WRITE and the first inner iteration
     then waits for it to CHANGE.  That ordering is what makes the first sample
     belong to the new code word; taking it after the write would race.
   ⚠ `last` is updated ONCE PER ROUND (@0x173d0, after the inner loop's back-edge @0x173a8
     falls through) from the FIFTH sample's sequence value, not from a fresh read — so only
     the round's first sample waits for a change; samples 2..5 need only differ from the
     round's starting value. #FAITHFUL-PORT(473 duty round) — 999zzzzzzzzzzl4, W568: ours
     advanced it per sample until then, making every sample wait for a new change.
   ⚠ THE INVERT IS `no_invert == 0`, i.e. m11 == 0 INVERTS.  The member name reads the
     other way round on a careless glance; DAC 2 has m11 = 1 (no invert) and DAC 3 has
     m11 = 0 (invert), so getting it backwards flips one channel only, which is the
     hardest kind of error to spot on a bench.
   ⏱ WORST CASE: rounds x 5 x 254 us.  With the caller's default rounds = 32 that is
     ~408 ms of BUSY-WAITING in one call.  Every bound is finite, so it cannot hang —
     but see the header note on optic_ll_mpd_level_search_fine: this family must never
     run under a spinlock.
*/
static enum optic_errorcode optic_ll_mpd_duty_measure ( const struct
                                                        optic_ll_mpd_dac_layout
                                                        *layout,
                                                        const int16_t rounds,
                                                        const uint32_t code,
                                                        uint8_t *result )
{
	uint32_t *code_reg = (uint32_t *) layout->code_reg;   /*@ #FAITHFUL-FIX(inert volatile) */
	uint32_t *stat_reg = (uint32_t *) layout->status_reg; /* see the patch header */
	uint32_t last, cur, reg;
	uint32_t p, v;
	int32_t i;
	uint8_t k, hits, budget;
	enum optic_errorcode ret;

	/*@ #FAITHFUL-FIX(calibration yield) — TASKS #421 D7 (user, 2026-09-24); W400 OPT-07, W404 CAL-04 and
	   CAL-15, W424 §1.  A scheduling point before every duty measurement.  The oracle's anon@0x172d4 calls only
	   optic_udelay / optic_mult_u32 / optic_div_round_u32, mod_optic imports no scheduler symbol, and both kernels
	   are non-preemptive (DEVIATIONS §D), so one OTA calibration (<= 68 level_find + 36 fine sweeps, each step one
	   call here) busy-waited for up to minutes with no other thread able to run: procd, which pets the 30 s
	   hardware watchdog, and the PLOAM FSM thread among them.
	   ⚠ IT SITS BEFORE THE SEQUENCE SNAPSHOT ON PURPOSE: snapshot -> code write -> samples below stay one
	     unbroken sequence, so a yield here is a time gap BETWEEN two self-contained measurements, which a hard
	     IRQ or a softirq on IRQ exit already inserts today.  No register, value or order inside the sweep changes.
	   ⚠ LEGAL ONLY BECAUSE OF THE CALLERS, re-verified on r555 (W424 §1.2): level_find (x10) and
	     level_search_fine (x1) run in process context holding access.dac_lock (a semaphore), never under a
	     spinlock and never with IRQs or BH off; no HARDIRQ/SOFTIRQ root reaches this family.  A caller from
	     atomic context would make this a sleep-in-atomic bug.
	   ⚠ THE OTHER HALF IS IN optic_thread_worker / optic_thread_measure: both wait out a calibration another
	     thread holds, so the servo and the measure tick still never run inside one (stock's order).
	   DEVIATIONS §C `calibration yield`. */
#ifdef __KERNEL__
	cond_resched ();
#endif

	last = ((reg_r32 ( stat_reg ) & layout->change_mask) >>
	        layout->change_shift) & 0xffff;

	reg_w32 ( code, code_reg );

	*result = 0;

	for (i = 0; i < (int32_t) rounds; i++) {
		hits = 0;
		for (k = 5; k != 0; k--) {
			/*@ #FAITHFUL-PORT(473 duty budget) 999zzzzzzzzzzl9991, R1: 7.5.1 decrements the budget after
			   EVERY read, the first included, and only then compares (`addiu $16,-1` @0x1737c before
			   `beq` @0x17384; the zero test `beqz $16` @0x1735c runs only while unchanged) — a sample
			   accepts a change on reads 1..255 and times out after 255 reads / 254 optic_udelay(1). */
			reg = reg_r32 ( stat_reg );		/*@ @0x17344 */
			budget = 0xff;				/*@ @0x17348 */
			for (;;) {
				cur = ((reg & layout->change_mask) >>
				       layout->change_shift) & 0xffff;
				budget--;			/*@ @0x1737c */
				if (cur != last)		/*@ @0x17384 */
					break;
				if (budget == 0)		/*@ @0x1735c, -0x10ce in the delay slot */
					return OPTIC_STATUS_MPD_COMPTIMEOUT;
				optic_udelay ( 1 );		/*@ @0x17364 */
				reg = reg_r32 ( stat_reg );	/*@ @0x1736c */
			}

			if ((((reg & layout->comp_mask) >>
			      layout->comp_shift) & 0xffff) != 0)
				hits++;
		}

		if (hits >= 3)
			(*result)++;

		last = cur;	/*@ #FAITHFUL-PORT(473 duty round): `move $17,$3' @0x173d0, once per round */
	}

	p = optic_mult_u32 ( *result, 0xff, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	v = optic_div_round_u32 ( p, (uint32_t) rounds, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*result = (uint8_t) (v & 0xff);

	if (layout->invert == 0)
		*result = (uint8_t) ~(*result);

	return OPTIC_STATUS_OK;
}

/*@*
   THE FINE-INDEX SWEEP — the engine the MPD coarse/fine-ratio calibration is built on.
   #FAITHFUL-PORT 7.5.1 optic_ll_mpd_level_search_fine @0x17488 (744 B, frame 0x88).

   Sweeps the fine index upward from start_index running an N-tap moving average of
   the comparator duty; latches where the average first reaches 0x66 (102), stops when
   it reaches 0x9a (154), and returns the MIDPOINT of that window minus (N+1).

   ⛔⛔ NEVER CALL THIS UNDER A SPINLOCK, AND THIS IS NOT GENERIC CAUTION.
     optic_ll_mpd_duty_measure busy-waits up to rounds x 5 x 255 us per call and this
     function calls it once per index step (up to max_index + N + 1 steps), so one
     sweep can spin for tens of seconds; its own caller optic_ll_mpd_cfratio_p_find
     runs three of them.  ⚠ OUR LOCK IS spin_lock_irqsave WHERE THE ORACLE'S IS
     local_bh_disable — BH-disabled context MAY sleep, so STOCK LEGALLY SLEEPS EXACTLY
     WHERE WE CANNOT, and a transcription that adds our lock here inherits a
     multi-second IRQs-off critical section stock never has.  The oracle takes NO lock
     in this family (re_callees lists no *lock* callee and the closure is complete);
     serialisation is the caller's IFXOS mutex.

   THE 19-ARGUMENT SIGNATURE IS A 12-WORD DESCRIPTOR PLUS 7 SCALARS (spec §0.3), and
   we pass the descriptor by const pointer — behaviourally identical, since no member
   is ever written.  Do NOT flatten it back into positional arguments: the oracle
   forwards it to optic_ll_mpd_cf_code with a 16-byte block copy, and a transcription
   of 19 positional parameters turns every one of them into a guess.

   THE TWO CODE PATHS, selected by cfratio_sel:
     cfratio_sel == 0  -> optic_ll_mpd_cf_code(coarse, index, ...)   an explicit pair
     cfratio_sel != 0  -> optic_ll_mpd_cfratio_code(index, (uint16)cfratio_sel, ...)
                          and the LOW 16 BITS of cfratio_sel ARE the ratio (@0x17530
                          `lhu $3,0xba($sp)` reads the low half of the arg13 word,
                          while @0x17584 `lw $8,0xb8($sp)` tests the FULL word).
                          One argument carrying both a selector and a value.

   ⚠ `settle == 0` MEANS 32, NOT 0.  @0x17508 `movn $23,$2,$2` moves when the source
     is non-zero, and $23 was preloaded with 32 @0x174c0 — so zero keeps the default.
     A `settle = 0` transcribed literally would make every duty measurement return an
     immediate divide-by-zero instead of sampling.
   ⚠ THE out-of-range COARSE CHECK IS A WARNING, NOT A GATE.  @0x174c4/@0x17504 print
     at ERR level and fall through; the sweep still runs.  Do not turn it into a
     return — that would refuse inputs stock accepts.
   ⚠ `max_index < index` SKIPS THE MEASUREMENT and feeds 0xff into the average
     (@0x17580, a DELAY SLOT so it is unconditional on that arm).  Those trailing
     iterations are what let the average reach 0x9a after the sweep passes max_index,
     which is how a window that opens late still closes.  Deleting them hangs the
     search at "armed but never satisfied" until the loop bound expires.
   ⚠ THE LOOP IS A REAL `while`, NOT A do/while: @0x17554 `j 0x17700` jumps to the
     test FIRST, so start_index > max_index + N + 1 runs the body ZERO times and
     returns -4317 immediately.  Verified directly, because a bottom-tested
     transcription would measure once with an out-of-range index.
   ⚠ THE MIDPOINT DIVIDE ROUNDS TOWARD ZERO (`srl 31; addu; sra 1` @0x176c8..0x176d4),
     which is C's `/ 2` on a signed value — NOT `>> 1`, which rounds toward -inf and
     differs for a negative sum.
*/
enum optic_errorcode optic_ll_mpd_level_search_fine ( const struct
                                                      optic_ll_mpd_dac_layout
                                                      *layout,
                                                      const uint32_t cfratio_sel,
                                                      const int16_t coarse,
                                                      const uint16_t weight,
                                                      const int16_t max_index,
                                                      const int16_t start_index,
                                                      const uint8_t settle,
                                                      int16_t *out_index )
{
	int32_t a = coarse;
	uint16_t n1 = (uint16_t) (weight + 1);
	int16_t eff = 32;
	uint16_t cfratio = (uint16_t) cfratio_sel;
	int32_t limit;
	int32_t idx;
	int32_t lo = 0;
	int32_t armed = 0;
	uint32_t avg = 0;
	uint32_t prod, num, v;
	uint32_t code;
	uint8_t sample;
	enum optic_errorcode ret;

	/* settle == 0 keeps the default of 32 — see the note above. */
	if (settle != 0)
		eff = (int16_t) settle;

	if (abs (a) >= 0x100)
		OPTIC_DEBUG_ERR("%s,%d: invalid coarse: %d)", __func__,
		                499, a);

	*out_index = start_index;
	limit = (int32_t) max_index + (int32_t) (int16_t) n1;
	idx = start_index;

	while (idx <= limit) {
		prod = optic_mult_u32 ( weight, avg, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		idx = *out_index;

		if (max_index < idx) {
			num = prod + 0xff;
		} else {
			if (cfratio_sel == 0)
				ret = optic_ll_mpd_cf_code ( coarse,
				                             (int16_t) idx,
				                             layout, &code );
			else
				ret = optic_ll_mpd_cfratio_code ( (int16_t) idx,
				                                  cfratio,
				                                  layout, &code );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			ret = optic_ll_mpd_duty_measure ( layout, eff, code,
			                                  &sample );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			num = prod + sample;
		}

		v = optic_div_round_u32 ( num, n1, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		avg = v & 0xff;

		if (armed == 0) {
			if (avg >= 0x66) {
				lo = *out_index;
				armed = 1;
			}
		} else {
			if (avg >= 0x9a) {
				int32_t mid = (int32_t) *out_index - 1 + lo;

				/* rounds TOWARD ZERO — not >>1, see above */
				mid = mid / 2;
				*out_index = (int16_t) (mid - (int32_t) n1);
				return OPTIC_STATUS_OK;
			}
			armed = 1;
		}

		*out_index = (int16_t) (*out_index + 1);
		idx = *out_index;
	}

	OPTIC_DEBUG_ERR("%s,%d: no level found (p_level=%d level=%d)",
	                __func__, 553, layout->cfr_sel, idx);

	return OPTIC_STATUS_MPD_LEVEL_NOT_FOUND;
}

/*@*
   Build one of the FOUR 12-word DAC register-layout descriptors.
   #FAITHFUL-PORT the channel/status dispatch at the head of 7.5.1
   optic_ll_mpd_level_find (@0x177c8..0x178d0).

   ⭐ THE FOUR INSTANCES ARE NOT A GUESS — every cell is a raw immediate or a `pma` relocation in
     the oracle, and ch=2/ch=3 reproduce OPTIC_LL_MPD_CFRATIO_ORACLE_SPEC §0.3's independently
     derived "DAC 2"/"DAC 3" columns EXACTLY.  ch=0/ch=1 are new in this decode.
   ⭐ AND THE REGISTER NAMES CONFIRM THE SEMANTICS: pma+0x1a8 is
     gpon_bfd_slice_pdi_tiaoffset, +0x1ac is p0level, +0x1b0 is p1level.  So ch 0 and 1 are the
     TIA-offset DAC and ch 2/3 are the P0/P1 level DACs — which is exactly
     optic_ll_mpd_dac_get's `ch<2 -> pma+0x1a8` rule, and it is why our own
     `enum optic_dac_type` has THREE members for FOUR channels.
   ⚠ ch 0/2 read the LOW half of the status word (cmp bits 4:0, seq bits 14:5); ch 1/3 read the
     HIGH half (cmp 19:15, seq 29:20).  The 4-way switch is written out rather than folded into a
     parity test, so no inference sits between the oracle and this table.
   ⚠⚠ `invert` (m11) IS 0 FOR CHANNELS 0 AND 3 AND 1 FOR CHANNELS 1 AND 2, AND m11 == 0 MEANS
     *INVERT* (cfratio §7.2's `nor`).  So channels 0 and 3 invert and 1 and 2 do not.  Getting
     this backwards silently inverts every threshold comparison in the search and the failure
     shows up as "the level was never found" on two channels only.
   ⚠ `cfr_sel` (m10) is 1 for ch 3 alone, and it is NOT dead here: it picks the INITIAL
     golden-section probe point (see optic_ll_mpd_level_find).  This is the first known reader.
*/
static enum optic_errorcode optic_ll_mpd_layout_build ( const uint32_t ch,
                                                        const uint32_t sel,
                                                        struct optic_ll_mpd_dac_layout
                                                        *layout )
{
	/* m1..m4 are channel-independent: 0 / 8 / 9 / 0x11.  Two unrelated oracle sites agree
	   (this function and optic_ll_mpd_cfratio_p_find's own stack-local build). */
	layout->coarse_shift   = 0;
	layout->coarse_sign_bit = 8;
	layout->fine_shift     = 9;
	layout->fine_sign_bit  = 0x11;

	switch (ch) {
	case 0:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_tiaoffset;
		layout->comp_mask    = 0x1f;
		layout->comp_shift   = 0;
		layout->change_mask  = 0x7fe0;
		layout->change_shift = 5;
		layout->cfr_sel      = 0;
		layout->invert       = 0;
		break;
	case 1:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_tiaoffset;
		layout->comp_mask    = 0xf8000;
		layout->comp_shift   = 15;
		layout->change_mask  = 0x3ff00000;
		layout->change_shift = 20;
		layout->cfr_sel      = 0;
		layout->invert       = 1;
		break;
	case 2:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_p0level;
		layout->comp_mask    = 0x1f;
		layout->comp_shift   = 0;
		layout->change_mask  = 0x7fe0;
		layout->change_shift = 5;
		layout->cfr_sel      = 0;
		layout->invert       = 1;
		break;
	case 3:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_p1level;
		layout->comp_mask    = 0xf8000;
		layout->comp_shift   = 15;
		layout->change_mask  = 0x3ff00000;
		layout->change_shift = 20;
		layout->cfr_sel      = 1;
		layout->invert       = 0;
		break;
	default:
		/*@ oracle @0x177f0: `j 0x18424` with -0xfa1 in the delay slot, NO print */
		return OPTIC_STATUS_POOR;
	}

	if (sel == 1)
		layout->status_reg =
			(void *) &pma->gpon_bfd_slice_pdi_comparator_statusib;
	else if (sel == 0)
		layout->status_reg =
			(void *) &pma->gpon_bfd_slice_pdi_comparator_status;
	else
		/*@ oracle @0x183dc: the SAME -4001, from a second site */
		return OPTIC_STATUS_POOR;

	return OPTIC_STATUS_OK;
}

/** One (encode, measure) pair — the shape all TEN oracle measurement sites share. */
static enum optic_errorcode optic_ll_mpd_probe ( const struct optic_ll_mpd_dac_layout *layout,
                                                 const int16_t level,
                                                 const uint16_t cfratio,
                                                 const int16_t rounds,
                                                 uint8_t *duty )
{
	uint32_t code;
	enum optic_errorcode ret;

	ret = optic_ll_mpd_cfratio_code ( level, cfratio, layout, &code );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return optic_ll_mpd_duty_measure ( layout, rounds, code, duty );
}

/*@*
   THE MPD THRESHOLD-LEVEL SEARCH — golden-section bisection, then a two-sided walk-out, then one
   fine sweep; all of it three times with a median-of-3.
   #FAITHFUL-PORT 7.5.1 optic_ll_mpd_level_find @0x17770 (3300 B, frame 0x110).
   Spec: port_scoping/OPTIC_LL_MPD_LEVEL_FIND_ORACLE_SPEC_2026-08-13.md

   ⛔⛔ NEVER CALL THIS FROM ATOMIC CONTEXT — NOT UNDER spin_lock_irqsave, NOT WITH IRQs OFF, NOT
     FROM A HARDIRQ OR SOFTIRQ.  It is a pure busy-wait engine: every measurement spins in
     optic_ll_mpd_duty_measure at up to rounds x 5 x 255 us, and one invocation issues ten
     measurement SITES (far more executions), two walk loops of up to ~83 iterations each, and a
     full optic_ll_mpd_level_search_fine sweep — three times over.  The emitted bounds give a
     worst case of roughly 28 MINUTES.
     ⚠ The realistic figure is orders of magnitude smaller, but the BOUND is what decides the
       locking question, and the bound is minutes.  Our lock is spin_lock_irqsave where the
       oracle's is local_bh_disable, so stock legally sleeps exactly where we cannot.  In stock
       this whole engine already runs inside an IFXOS MUTEX (optic_mpd_actual_levels holds
       ctrl+0x108 across it) — a mutex is sleepable; a spinlock is not.
   ⚠ This function takes NO lock and calls nothing that takes one; serialisation is the caller's.
   ⚠ It touches NO optic_control field and performs no MMIO of its own (the oracle does neither —
     verified by a full 347-access census).  Everything reaches hardware through the descriptor.

   🔴🔴 TWO DELIBERATE, DOCUMENTED SAFETY DEVIATIONS.  Both are BENCH_DEVIATION, not oversights,
     and the same call this project already made for the DS-PLOAM ring-full spin:

     (1) THE BISECTION IS CAPPED.  The oracle's two boundary re-check blocks re-enter themselves
         WITHOUT clearing their own request flag, and the bound they push is CLAMPED, so the
         state can become stationary and the loop NEVER EXITS.  Proven, not suspected: in
         0x17efc..0x17fe0 the flag register $19 is written NOWHERE (exhaustive scan of all 13
         writes in the function), the exit re-enters the loop head with $19 still set, and `hi`
         is clamped to +max_level — so if the duty at +max_level stays < 229 the block repeats
         forever.  The LO side mirrors it exactly.
         🔴 #FAITHFUL-999zzzzzzzzzzg1 (#326) — THE WITNESS THAT STOOD HERE IS REFUTED, and the
         correction is the load-bearing part of this comment.  It read: "⚠ THE ENTRY GATES DO
         NOT EXCLUDE THIS: duty(-max) = duty(+max) = 100 passes all three gates and satisfies
         both spin conditions."  W174 §V.2 refutes the second half from the binary: a constant
         duty of 100 reaches NEITHER re-check block.  Each block has exactly ONE entry gate and
         both are single-site (every write to $19 and $21 enumerated, 13 and 20 sites):
             HI block  needs $19 = 1, written ONLY at 0x17eb0, reached only through
                       0x17e6c `slti $2,$2,0x1b` + 0x17e70 `bnez`   =>  duty(lo) <  27
             LO block  needs $21 = 1, written ONLY at 0x17d38, reached only through
                       0x17cf4 `sltiu $2,$2,0xe5` + 0x17cf8 `beqz`  =>  duty(hi) >= 229
         100 satisfies neither, so with duty == 100 the function runs the plain bisection and
         TERMINATES on E1 or E2.  In W174's quadrant table A=B=100 is the ONE quadrant that
         provably cannot spin — the worst available witness for this bound.
         ✅ WHAT THE BOUND ACTUALLY RESTS ON — W180 §7 (the "Q7" fixpoints DEVIATIONS A15
         cites), which is a different measurement entirely: the ENTRY pre-checks compare
         duty(-max) and duty(+max) against 179 (0xb3) and 77 (0x4d), while the WALK-OUT
         fixpoints are at 229 (0xe5) and 27 (0x1b) on a different stack byte (0x94($sp) vs
         0x95/0x96).  DIFFERENT THRESHOLDS ON DIFFERENT BYTES, so the pre-checks cannot
         exclude either fixpoint:
             duty(+max) in [179, 229)  passes every entry gate and still satisfies the HI fixpoint
             duty(-max) in [ 27,  77)  passes every entry gate and still satisfies the LO fixpoint
         W180 §7 also proves there is NO "search did not converge" return code (the complete
         census of negative literals written to $2 is -4001, -4310, -4309, -1 and the propagated
         helper codes), so in stock a spin cannot even be REPORTED.  W174 adds why stock rarely
         hits it: `max_level = ((cfratio * 255) >> 9) + 255` over-ranges the comparator by 255
         counts on each side, which is a property of the hardware and the margin, NOT a check.
         ⚠ AND THE REASON THIS CORRECTION IS WORTH THE LINES: the cap's OLD explanation described
         OUR OWN bug while crediting the oracle (CLAUDE.md "DO NOT UNDO THIS" / LESSONS §A).  A
         sanctioned-deviation entry is the one place a wrong mechanism hides indefinitely, because
         the entry's whole purpose is to stop people looking.  Fixing the mechanism does not
         weaken the bound; it is the same bound with a witness that survives being checked.
         ⇒ OPTIC_LL_LEVEL_FIND_MAX_ROUNDS bounds the loop.  It is far above any legitimate path
         (a converging golden section needs ~8 steps; boundary expansion at most ~2*max_level/steps
         ~= 83 per side; stagnation adds 4), so it cannot truncate a real search — it only turns
         a hang into a reported failure.
     (2) cfratio == 0 IS REJECTED UP FRONT.  The oracle never tests it, and all ten of its
         encode calls pass it to optic_ll_mpd_cfratio_code, whose `q / cfratio` is a RAW divide.
         Unlike the sweep path (which arg13 != 0 routes to a different encoder), the ten direct
         calls have no protection at all.  Returning an error converts an architecturally
         UNPREDICTABLE result into a defined one and cannot change behaviour on any input the
         oracle itself handles.

   THE SHAPE, block for block (execution order — address order is NOT execution order):
     B1/B2   4-way channel dispatch + 2-way status dispatch          -> -4001 on either
     B3/B4   two fixed probes at -max_level and +max_level, rounds 5
     B5      both duties >= 179  -> TWO prints, return -4310
     B6      both duties <  77   -> TWO prints, return -4309
     B7      duty(-max) >= 179 && duty(+max) < 77 -> return -1, NO print
     x3 {
       bisection: probe at lo + round(K*span/2048), K in {782, 1266} (golden section)
         K <  1024 -> measure probe (rounds 3) then hi (rounds 5); K becomes 1266
         K >= 1024 -> measure probe (rounds 3) then lo (rounds 5); K toggles
         boundary re-checks (rounds 5) when a bound was expanded
         while (span > 2*steps && stagnation < 4)
       walk-down from lo by steps until duty < 27   (rounds 7)
       walk-up   from hi by steps until duty >= 229 (rounds 7)
       optic_ll_mpd_level_search_fine over [start-2*steps, end+2*steps], clamped
     }
     median of the three results -> *level, return 0

   ⚠ `max_level = (((cfratio * 255) >> 9) + 255) & 0xffff` TRUNCATES where cf_to_level ROUNDS —
     that asymmetry is the oracle's, not a transcription slip.  The `& 0xffff` then narrows, and
     max_level <= 32767 requires cfratio <= 0xFF01; producers clamp cfratio to 0xfe00, which
     leaves 127 to spare.  A port that removes that clamp re-opens a domain inversion.
   ⚠ THE 128 TEST APPEARS IN TWO ENCODINGS in the oracle (`lbu`+`slti 0x80` in one arm,
     `lb`+`bgez` in the other).  Same property, different opcodes — asserted as the property.
   ⚠ THE SEVERITY OF THE TWO ERROR PRINTS IS INVERTED RELATIVE TO INTUITION: a NON-ZERO `quiet`
     argument DOWNGRADES them to WRN.  Both prints in a block always use the same level.
   ⚠ AND THE WORDING IS COUNTER-INTUITIVE ON PURPOSE: duty >= 179 yields "level too low" and
     duty < 77 yields "level too high", because the measured byte is inversely related to level
     in the oracle's model.  Do not "fix" the strings to match the comparison.
   ⚠ `-1` IS A LITERAL MINUS ONE, NOT A MEMBER OF THE MPD ERROR BLOCK.  All 15 oracle call sites
     propagate it verbatim to userland.  Our OPTIC_STATUS_ERR is exactly -1, so returning it is
     byte-identical — but it must never be "tidied" into -4001.
   ⚠ optic_div_round_i32(product, 2048) is NOT product >> 11: it rounds half-away-from-zero on
     the magnitude, re-applies the sign, and reports -4701/-4702/-4703.
   ⚠ The out pointer is NOT NULL-checked, faithfully — the oracle dereferences it only on the
     three success paths, and so do we.
*/
enum optic_errorcode optic_ll_mpd_level_find ( const uint32_t sel,
                                               const uint32_t ch,
                                               const uint32_t cfratio,
                                               const uint32_t steps,
                                               const uint8_t settle,
                                               const uint32_t quiet,
                                               int16_t *level )
{
	struct optic_ll_mpd_dac_layout layout;
	enum optic_debug_levels lvl;
	int16_t result[3];
	int32_t max_level;
	uint16_t cfr = (uint16_t) cfratio;
	uint16_t step = (uint16_t) steps;
	uint8_t duty_neg = 0, duty_pos = 0, duty = 0;
	enum optic_errorcode ret;
	uint32_t pass;

	ret = optic_ll_mpd_layout_build ( ch, sel, &layout );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* 🔴 SAFETY DEVIATION (2) — see the header note. */
	if (cfr == 0) {
		OPTIC_DEBUG_ERR("%s: cfratio is 0 — refusing (the oracle would divide by it)",
		                __func__);
		return OPTIC_STATUS_ERR;
	}

	max_level = (int32_t) (int16_t) ((uint16_t)
	            ((((cfratio * 255) >> 9) + 255) & 0xffff));

	/* B3/B4 — the two fixed extreme probes, rounds 5 each. */
	ret = optic_ll_mpd_probe ( &layout, (int16_t) (-max_level), cfr, 5, &duty_neg );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_probe ( &layout, (int16_t) max_level, cfr, 5, &duty_pos );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* arg6 != 0 DOWNGRADES to WRN — inverted relative to intuition, see the header. */
	lvl = (quiet != 0) ? OPTIC_DBG_WRN : OPTIC_DBG_ERR;

	/* B5 */
	if ((duty_neg >= 179) && (duty_pos >= 179)) {
		optic_debug_print ( lvl, "%s: level too low for comparator", __func__ );
		optic_debug_print ( lvl, "dac_id = %d level = %d / %d",
		                    (int) ch, (int) duty_neg, (int) duty_pos );
		return OPTIC_STATUS_MPD_LEVEL_TOO_LOW;
	}
	/* B6 */
	if ((duty_neg < 77) && (duty_pos < 77)) {
		optic_debug_print ( lvl, "%s: level too high for comparator", __func__ );
		optic_debug_print ( lvl, "dac_id = %d level = %d / %d",
		                    (int) ch, (int) duty_neg, (int) duty_pos );
		return OPTIC_STATUS_MPD_LEVEL_TOO_HIGH;
	}
	/* B7 — comparator polarity inverted.  Literal -1, and NO print. */
	if ((duty_neg >= 179) && (duty_pos < 77))
		return OPTIC_STATUS_ERR;

	for (pass = 0; pass < 3; pass++) {
		int32_t lo = -max_level;
		int32_t hi = max_level;
		/* m10 == 1 (channel 3 only) starts at the LOWER golden point. */
		int32_t k = (layout.cfr_sel == 1) ? 782 : 1266;
		int32_t stagnation = 0;
		int32_t probe;
		int32_t span;
		int16_t found;
		bool recheck_hi = false, recheck_lo = false;
		bool grown_hi = false, grown_lo = false;
		uint32_t rounds_guard = 0;

		span = (int32_t) (uint16_t) (hi - lo);

		while ((span > (int32_t) (2 * step)) && (stagnation < 4)) {
			/* 🔴 SAFETY DEVIATION (1) — the oracle can spin here forever. */
			/*@ #FAITHFUL-999zzzzzzzzzzd5: THE BOUND STAYS, THE VOICE GOES. The spam this
			   print existed to surface was ROOT-CAUSED and fixed by 999zzzzzzzzzza4 (the
			   BRH block never handed off), so in correct operation the cap can no longer
			   fire -- and a bound that must never fire does not need a voice. Keeping it
			   costs an ours-only literal AND, because the print is the only cold code in
			   this arm, invites GCC to outline the hot body into a `.part' clone, which
			   is what blinded four gate clauses at once in 999zzzzg0. */
			if (++rounds_guard > OPTIC_LL_LEVEL_FIND_MAX_ROUNDS)
				break;

			if (recheck_hi) {
				/* BRH — re-measure the HI bound, rounds 5. */
				ret = optic_ll_mpd_probe ( &layout, (int16_t) hi, cfr, 5,
				                           &duty );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzzzzzzza4): THE BRH BLOCK NEVER HANDED OFF, AND
				   THAT IS THE `bisection did not converge` SPAM. ROOT-CAUSED, NOT GUESSED.
				   MEASURED ON HARDWARE (patch 999zzzzzzzzzza3, dac 3, rounds 481..512): every
				   field FROZEN for 32 consecutive rounds --
				     lo=328 hi=392 span=64 k=782 gh=1 gl=1 **rh=1 rl=1** stag=0
				   `rh` AND `rl` set at once. Our dispatch is `if (recheck_hi) ... else if
				   (recheck_lo)`, so recheck_hi PERMANENTLY SHADOWS recheck_lo: the BRL block
				   can never run, `hi += step` then `hi -= step` nets ZERO, `k` never toggles
				   (the bisection body is unreachable), and `stagnation` is pinned at 0 so
				   that exit cannot fire either. A true fixpoint, and an OURS-ONLY one.
				   ⭐ IT IS OURS-ONLY, AND W180's ORACLE DECODE IS WHY: the oracle's `$19`/`$21`
				     are a SELECTOR, so writing `$21` on the `duty >= 229` path IS the escape
				     from the HI block (W180 Q7: the oracle's HI fixpoint needs
				     `duty(+max) < 229`, and there `$21` is never written). Our two independent
				     booleans plus an if/else-if turn that handoff into a no-op.
				   ⭐⭐ AND OUR OWN BRL BLOCK ALREADY DOES IT RIGHT, which is what makes this an
				     internal inconsistency rather than a judgement call about the oracle. BRL
				     clears the opposite selector on its progress arm (`recheck_hi = false`)
				     AND breaks after arming the handoff (`if (recheck_hi) break;`). BRH had
				     NEITHER. This restores the symmetry.
				   ⛔ THE COMMENT THIS REPLACES WAS WRONG AND SAID SO CONFIDENTLY: it read
				     "recheck_hi deliberately NOT cleared -- this is the oracle's own shape".
				     That is true only of the `duty < 229` arm (the oracle's genuine HI
				     fixpoint, which our 512-round guard still bounds); it is FALSE of the
				     `else` arm, which is a handoff. A comment asserting faithfulness is not
				     evidence of it.
				   ⚠ THE 512-ROUND GUARD STAYS. It bounds the oracle's REAL fixpoint
				     (`duty(+max_level) < 229`), which this fix does not and must not remove. */
				if (duty < 229) {
					hi += step;
					if (hi > max_level)
						hi = max_level;
					grown_hi = true;
					recheck_lo = false;
				} else {
					if (grown_hi) {
						recheck_lo = true;  /* hand off to BRL */
						recheck_hi = false;
						hi += step;
						if (hi > max_level)
							hi = max_level;
					}
					hi -= step;   /* unconditional on both arms */
					if (recheck_lo)
						break;
				}
			} else if (recheck_lo) {
				/* BRL — the exact mirror, rounds 5. */
				ret = optic_ll_mpd_probe ( &layout, (int16_t) lo, cfr, 5,
				                           &duty );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				if (duty >= 27) {
					lo -= step;
					if (lo < -max_level)
						lo = -max_level;
					grown_lo = true;
					recheck_hi = false;
				} else {
					if (grown_lo) {
						recheck_hi = true;  /* leave the bisection */
						lo -= step;
						if (lo < -max_level)
							lo = -max_level;
					}
					lo += step;   /* unconditional on both arms */
					if (recheck_hi)
						break;
				}
			} else {
				/* BP — the golden-section probe point. */
				int32_t delta = optic_mult_i32 ( k, span, &ret );

				if (ret != OPTIC_STATUS_OK)
					return ret;
				delta = optic_div_round_i32 ( delta, 2048, &ret );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				probe = (int16_t) (((uint16_t) lo) + (uint16_t) delta);

				if (k < 1024) {
					/* BL — lower probe (rounds 3), then hi (rounds 5). */
					ret = optic_ll_mpd_probe ( &layout, (int16_t) probe,
					                           cfr, 3, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					stagnation++;
					if (duty < 128) {
						grown_lo = false;
						stagnation = 0;
					} else {
						probe = lo;  /* discard the probe */
					}

					ret = optic_ll_mpd_probe ( &layout, (int16_t) hi,
					                           cfr, 5, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					if (duty < 229) {
						hi += step;
						if (hi > max_level)
							hi = max_level;
						grown_hi = true;
					} else if (grown_hi) {
						recheck_lo = true;
						hi += step;
						if (hi > max_level)
							hi = max_level;
					}

					lo = probe;
					k = 1266;
					recheck_hi = false;
				} else {
					/* BU — upper probe (rounds 3), then lo (rounds 5). */
					ret = optic_ll_mpd_probe ( &layout, (int16_t) probe,
					                           cfr, 3, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					stagnation++;
					if (duty >= 128) {
						hi = probe;
						grown_hi = false;
						stagnation = 0;
					}

					ret = optic_ll_mpd_probe ( &layout, (int16_t) lo,
					                           cfr, 5, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					if (duty >= 27) {
						lo -= step;
						if (lo < -max_level)
							lo = -max_level;
						grown_lo = true;
						recheck_hi = false;
					} else if (grown_lo) {
						recheck_hi = true;
						lo -= step;
						if (lo < -max_level)
							lo = -max_level;
					}

					/* the golden toggle: 1266 <-> 782 */
					k = (k != 1266) ? 1266 : 782;
					recheck_lo = false;
				}
			}

			span = (int32_t) (uint16_t) (hi - lo);
		}

		/* ---- phase 2: walk both bounds out, rounds 7 ---- */
		while (lo > -max_level) {
			int32_t next;

			ret = optic_ll_mpd_probe ( &layout, (int16_t) lo, cfr, 7, &duty );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			next = lo - step;
			if (next < -max_level)
				next = -max_level;
			if (duty < 27)
				break;
			lo = (int16_t) next;
		}

		while (hi < max_level) {
			int32_t next;

			ret = optic_ll_mpd_probe ( &layout, (int16_t) hi, cfr, 7, &duty );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			next = hi + step;
			if (next > max_level)
				next = max_level;
			if (duty >= 229)
				break;
			hi = (int16_t) next;
		}

		/* ---- BSF: one fine sweep over the widened bracket ---- */
		{
			int32_t start = lo - (int32_t) (2 * step);
			int32_t end = hi + (int32_t) (2 * step);

			if (start < -max_level)
				start = -max_level;
			if (end > max_level)
				end = max_level;

			found = 0;
			ret = optic_ll_mpd_level_search_fine ( &layout, cfratio, 0,
			                                       step, (int16_t) end,
			                                       (int16_t) start, settle,
			                                       &found );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			result[pass] = found;
		}
	}

	/* ---- BM: median of three, all SIGNED ---- */
	{
		int16_t a = result[0], b = result[1], c = result[2];
		int16_t med;

		if (b >= a) {
			if (a >= c)
				med = a;
			else if (a < b)
				med = (b < c) ? b : c;
			else
				med = a;
		} else {
			if (c >= a)
				med = a;
			else
				med = (b < c) ? c : b;
		}
		*level = med;
	}

	return OPTIC_STATUS_OK;
}

/*@*
   Measure the coarse/fine ratio on the "P" (power) path.
   #FAITHFUL-PORT 7.5.1 optic_ll_mpd_cfratio_p_find @0x18934 (1964 B, frame 0xc8).
   Spec: port_scoping/OPTIC_LL_MPD_CFRATIO_ORACLE_SPEC_2026-08-11.md §2

   SEVEN arguments.  `p_cfratio` is IN **and** OUT: it is the ratio used for every level_find in
   the body and it is overwritten with the measured result at the end.

   ⛔⛔ THE LONGEST BUSY-WAIT IN THE DRIVER — NEVER FROM ATOMIC CONTEXT, AND NEVER UNDER OUR LOCK.
     Up to 10 secant iterations, each running optic_ll_mpd_level_find (the multi-second engine from
     999n), plus 3 optic_ll_mpd_level_search_fine sweeps.  Spec §7.3 puts the aggregate at
     ~4.5 MINUTES of pure spinning.  Every bound is finite so it cannot hang — but ours is
     spin_lock_irqsave where the oracle's is local_bh_disable, so STOCK LEGALLY SLEEPS EXACTLY WHERE
     WE CANNOT.  The oracle takes no lock in this family (re_callees lists no *lock* callee and the
     closure is complete); serialisation is the caller's IFXOS mutex.
   ⚠ NO ITERATION CAP IS ADDED HERE, and that is deliberate — unlike 999n's bisection this loop IS
     genuinely bounded: `retries` starts at 10 and decrements UNCONDITIONALLY at the top of every
     iteration (the oracle decrements in a delay slot), so it terminates in at most 10 rounds
     regardless of what the hardware reports.  Adding a cap would be redundant, not safer.

   ⭐ THIS IS THE FIRST CALLER OUR TREE HAS EVER HAD FOR optic_ll_mpd_cf_to_level.  That leaf was
     ported long ago, tagged ORACLE_FAITHFUL, and sat with ZERO callers — three reconcile docs
     recorded the dangling leaf without finding its caller.  It is used once here, to convert the
     seed (coarse, fine) pair into a starting level.  (The oracle's optic_mpd_codeword_set is its
     other caller; that one is #204's remaining half.)

   THE SHAPE:
     · descriptor from (dac, sel) — reuses optic_ll_mpd_layout_build; dac MUST be 2 or 3
     · K = optic_float_init(478, 199, 9) = round((478<<9)/199) = 1230
     · `skip_coarse` short-circuits straight to the three sweeps
     · LONG path: seed from ctrl (debug shadows, or the per-powerlevel tables), then TWO
       level_find probes to establish a secant, then up to 10 secant iterations until the derived
       coarse lands in [18, 24]
     · COMMON: coarse -= 11, start = round(11 * cfratio / 1024), THREE sweeps, median-of-3,
       then cfratio = round(((med - fine) << 9) / 11)

   ⚠ THE RETRY EXHAUSTION IS **NOT** AN ERROR.  When `retries` hits 0 the oracle prints twice at ERR
     and BREAKS — it then runs COMMON normally and returns 0.  Returning an error there would change
     the contract with optic_mpd_cfr_calibration.
   ⚠ THE RANGE TEST IS AN UNSIGNED WINDOW: `(uint16)(dac_coarse - 18) < 7`, i.e. 18..24 inclusive.
     Written as two signed comparisons it behaves differently for a negative dac_coarse.
   ⚠ `*p_cfratio` IS STORED BEFORE THE CLAMP IS TESTED (the oracle's `sh` @0x19068 is in a DELAY
     SLOT), exactly as in the mpd_find sibling.  Same 0xfe00 maximum, same UNSIGNED `>= 0xfe01`
     gate, same "written -0x200, stored 0xfe00" signed-immediate trap.
   ⚠ IT HAS NO ERROR LITERAL OF ITS OWN except -4001 for a bad `dac` (with an ERR print) or a bad
     `sel` (with NO print).  Everything else is a callee code propagated verbatim.
   ⚠ THE SEED SOURCE IS THE SAME THREE-WAY ctrl SELECTION the rest of this family uses:
     config.debug_mode picks the dbg shadows (0x53e / 0x532 / 0x534), otherwise the
     powerlevel-indexed tables (0x514 / 0x4f0 / 0x4f6).  ⬜ #206: our ratio table is de-arrayed,
     but the table this function indexes at 0x514 is coarse_fine_ratio_mpd[], which we DO have as
     a real array — as are dac_offset_tia_c/f[].  #206's de-arrayed fields are ratio_p0/p1 at
     0x51a/0x520, which this function never touches, so it needs no #206 workaround.
   ⚠ coarse_fine_ratio_mpd[] AND dbg_coarse_fine_ratio_mpd ARE DIRECT `optic_control` MEMBERS, NOT
     under `.calibrate` — I wrote `p_ctrl->calibrate.` first and the compiler caught it.  Grepping
     for a field NAME finds it; it does not tell you which struct owns it.
*/
enum optic_errorcode optic_ll_mpd_cfratio_p_find ( struct optic_control *p_ctrl,
                                                   const uint32_t sel,
                                                   const uint32_t dac,
                                                   uint16_t *p_cfratio,
                                                   int16_t *p_coarse,
                                                   int16_t *p_fine,
                                                   const uint8_t skip_coarse )
{
	struct optic_ll_mpd_dac_layout layout;
	uint8_t powerlevel = p_ctrl->calibrate.powerlevel;
	uint16_t seed_cfr;
	int16_t seed_c, seed_f;
	int16_t level_a = 0, level_b = 0, level_t = 0;
	int16_t dac_coarse = 0, dac_fine = 0;
	int16_t target, start;
	int16_t result[3];
	int32_t k, v, num, step;
	uint32_t prod;
	int32_t retries;
	enum optic_errorcode ret;

	if ((dac != OPTIC_LL_LEVEL_FIND_CH_P0) && (dac != OPTIC_LL_LEVEL_FIND_CH_P1)) {
		/*@ oracle @0x18a5c: prints, THEN returns -4001 */
		OPTIC_DEBUG_ERR("%s: wrong DAC (%d)", __func__, (int) dac);
		return OPTIC_STATUS_POOR;
	}
	/* layout_build re-validates dac and sel and returns the same -4001; the `sel`
	   path is silent on both sides. */
	ret = optic_ll_mpd_layout_build ( dac, sel, &layout );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	/*@ #FAITHFUL-PORT(473 p_find m10) — 999zzzzzzzzzzl95, W610 §0x18934: 7.5.1 builds p_find's
	   descriptor itself and stores m10 (sp+0x78) := 1 for DAC 2 (@0x18994) as for DAC 3 (@0x18a0c);
	   layout_build is level_find's table, where channel 2 has 0 (@0x17800). m10's reader on this
	   path is level_search_fine's failure print (`p_level=%d`). */
	layout.cfr_sel = 1;

	/* K = 1230 = round((478<<9)/199).  The oracle does NOT check this return — it
	   cannot fail for constant inputs — so neither do we. */
	k = (int32_t) optic_float_init ( 478, 199, 9 );

	if (skip_coarse != 0)
		goto sweeps;

	/* ---- seed ---- */
	if (p_ctrl->config.debug_mode == true) {
		seed_cfr = p_ctrl->dbg_coarse_fine_ratio_mpd;
		seed_c   = p_ctrl->calibrate.dbg_dac_offset_tia_c;
		seed_f   = p_ctrl->calibrate.dbg_dac_offset_tia_f;
	} else {
		seed_cfr = p_ctrl->coarse_fine_ratio_mpd[powerlevel];
		seed_c   = p_ctrl->calibrate.dac_offset_tia_c[powerlevel];
		seed_f   = p_ctrl->calibrate.dac_offset_tia_f[powerlevel];
	}

	/* ⭐ the first call optic_ll_mpd_cf_to_level has ever had in our tree */
	ret = optic_ll_mpd_cf_to_level ( seed_c, seed_f, seed_cfr, &level_a );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, seed_c, seed_f );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_t );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	v = optic_shift_i32 ( level_t, 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	v = optic_div_round_i32 ( v, k, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	level_a = (int16_t) ((uint16_t) level_a - (uint16_t) v);

	ret = optic_ll_mpd_level_to_cf ( level_a, seed_cfr, p_coarse, p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_b );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* step = round(21 * cfratio / 512) kept for the secant; target starts at
	   level_a + round(21 * cfratio / K) */
	num = optic_mult_i32 ( 21, *p_cfratio, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	step = optic_div_round_i32 ( num, 0x200, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	v = optic_div_round_i32 ( num, k, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	target = (int16_t) (v + (uint16_t) level_a);

	ret = optic_ll_mpd_level_to_cf ( target, seed_cfr, p_coarse, p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_t );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_to_cf ( level_t, *p_cfratio, &dac_coarse, &dac_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ---- the secant search: at most 10 rounds, decrement is UNCONDITIONAL ---- */
	retries = 10;
	for (;;) {
		retries = (retries - 1) & 0xff;

		/* UNSIGNED window: dac_coarse in [18, 24] inclusive */
		if ((uint16_t) ((uint16_t) dac_coarse - 18) < 7)
			break;

		if (retries == 0) {
			/* ⚠ NOT an error — the oracle prints and falls through to COMMON. */
			OPTIC_DEBUG_ERR("%s: coarse range not found", __func__);
			OPTIC_DEBUG_ERR("dac_coarse=%d", (int) dac_coarse);
			break;
		}

		num = optic_mult_i32 ( step - level_t, target - level_a, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		v = optic_div_round_i32 ( num, level_t - level_b, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		target = (int16_t) (v + target);

		ret = optic_ll_mpd_level_to_cf ( target, seed_cfr, p_coarse, p_fine );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode, &level_t );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_mpd_level_to_cf ( level_t, *p_cfratio, &dac_coarse,
		                                 &dac_fine );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	goto common;

sweeps:
	/* SHORT path — the caller supplied the coarse/fine pair already. */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_t );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_to_cf ( level_t, *p_cfratio, &dac_coarse, &dac_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

common:
	dac_coarse = (int16_t) ((uint16_t) dac_coarse - 0xb);

	prod = optic_mult_u32 ( 0xb, *p_cfratio, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	start = (int16_t) optic_div_round_i32 ( (int32_t) prod, 0x400, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	{
		uint8_t i;

		for (i = 0; i < 3; i++) {
			ret = optic_ll_mpd_level_search_fine ( &layout, 0, dac_coarse,
			                                       21, 0xff, start,
			                                       p_ctrl->calibrate.mpd_settle,
			                                       &(result[i]) );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
	}

	/* median of three, all SIGNED.  ⚠ The oracle emits its own copy of this here and a
	   SECOND one inside optic_ll_mpd_level_find — two independent emissions, so keeping
	   two copies is faithful rather than duplication to be factored out. */
	{
		int16_t a = result[0], b = result[1], c = result[2];

		if (b >= a) {
			if (a >= c)
				level_t = a;
			else if (a < b)
				level_t = (b < c) ? b : c;
			else
				level_t = a;
		} else {
			if (c >= a)
				level_t = a;
			else
				level_t = (b < c) ? c : b;
		}
	}

	v = (int32_t) optic_shift_u32 ( (uint32_t) (level_t - dac_fine), 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	v = (int32_t) optic_div_round_u32 ( (uint32_t) v, 0xb, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ ⚠ stored BEFORE the clamp test, unconditionally — delay slot @0x19068. */
	*p_cfratio = (uint16_t) v;

	if ((uint16_t) v >= 0xfe01) {
		OPTIC_DEBUG_ERR("%s: coarse/fine ratio limited to maximum", __func__);
		*p_cfratio = 0xfe00;
	}

	return OPTIC_STATUS_OK;
}

/*@*
   Measure the coarse/fine ratio on the MPD path.
   #FAITHFUL-PORT 7.5.1 optic_ll_mpd_cfratio_mpd_find @0x18454 (656 B, frame 0x48).
   Spec: port_scoping/OPTIC_LL_MPD_CFRATIO_ORACLE_SPEC_2026-08-11.md §3

   Four measurements, fully unrolled — no loop anywhere in the oracle's span:
     L(+8, 0) · L(-8, 0) · L(0, +255) · L(0, -255)
   then  cfratio = ((dL_coarse * 255) << 7) / (dL_fine * 8) << 2, truncated to 16 bits.

   ⭐ THE FORMULA IS EXACTLY 512 * dFine/dCoarse, i.e. Q9 — and that is worth stating because it is
     the independent check on the whole thing.  With dL_coarse measured over 16 coarse LSBs and
     dL_fine over 510 fine LSBs:
        512 * (dL_c/16) / (dL_f/510) = 512 * dL_c * 31.875 / dL_f = dL_c * 16320 / dL_f
     and the emitted arithmetic gives  dL_c * 255 * 128 * 4 / (dL_f * 8) = dL_c * 16320 / dL_f.
     Identical.  A transcription error in any of the four constants (255, 7, 8, 2) breaks that
     identity, so it is a free arithmetic self-test rather than a comment.

   ⚠ THREE ARGUMENTS, NOT FOUR.  `a3` is never read before being written (its first touch is
     `addiu $7,$zero,0x15` @0x184e4, an outgoing argument), and no stack slot at 0x48..0x54 is ever
     loaded.  It is easy to assume a 4th out-param by symmetry with cfratio_p_find, which has seven.

   ⚠ TWO DIFFERENT CHANNEL NUMBERINGS ARE IN PLAY HERE, ONE PER CALLEE — see the note on
     OPTIC_LL_LEVEL_FIND_CH_P0 in the header:
       · optic_ll_mpd_dac_set takes `enum optic_dac_type`, and the oracle passes 0 -> `ch<2` ->
         pma+0x1a8, the TIA-offset DAC = OPTIC_DAC_TIA_OFFSET.
       · optic_ll_mpd_level_find takes the ORACLE's raw id, and the oracle passes the CONSTANT 2 =
         P0 level = OPTIC_LL_LEVEL_FIND_CH_P0 (4 sites, @0x184d8/0x1852c/0x18580/0x185d4).
     Reading the spec's literals straight into our calls would send both to the wrong register.

   ⚠ `*p_cfratio` IS WRITTEN BEFORE THE CLAMP IS TESTED, and unconditionally: the oracle's
     `sh $2,0x0($20)` @0x1868c sits in a DELAY SLOT, so the raw value lands even when the clamp then
     overwrites it — and even on the paths that return a helper's error.  Reproduced by storing
     first and only then testing.
   ⚠ THE CLAMP CONSTANT IS WRITTEN `-0x200` IN THE DISASSEMBLY AND STORED AS 0xfe00.
     `addiu $2,$zero,-0x200` gives 0xfffffe00 and the `sh` keeps the low half = 65024 = 127.0 in Q9.
     That is the documented signed-immediate trap: the value is a MAXIMUM, not a negative number.
     The gate is `>= 0xfe01` (an UNSIGNED `sltu` against `ori 0xfe01`), so 0xfe00 itself passes.
   ⚠ IT HAS NO ERROR LITERAL OF ITS OWN.  Every early exit propagates a callee's code verbatim
     (dac_set, level_find, or the -4701..-4707 helper family), and success is 0 — INCLUDING after
     the max clamp, which logs at ERR but does not fail.

   ⛔ NEVER FROM ATOMIC CONTEXT: each of the four optic_ll_mpd_level_find calls is the multi-second
     busy-wait engine landed by 999n.  This function takes no lock; serialisation is the caller's
     (optic_mpd_cfr_calibration, still absent, holds the IFXOS mutex in stock).
*/
enum optic_errorcode optic_ll_mpd_cfratio_mpd_find ( struct optic_control *p_ctrl,
                                                     const uint32_t sel,
                                                     uint16_t *p_cfratio )
{
	int16_t level_cp = 0, level_cn = 0, level_fp = 0, level_fn = 0;
	uint16_t cfr;
	int32_t num, den, quot, res;
	enum optic_errorcode ret;

	/*@ ctrl+0x77c selects the DEBUG cfratio override over the per-powerlevel table.
	   ✅ 999x: ratio_p0 is now the powerlevel-indexed array the oracle has at ctrl+0x51a, so
	      this reads slot [powerlevel] rather than a scalar standing in for slot [0]. */
	if (p_ctrl->config.debug_mode == true)
		cfr = p_ctrl->calibrate.dbg_ratio_p0;
	else
		cfr = p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel];

#define OPTIC_CFR_MPD_MEASURE(coarse, fine, out)                                     \
	do {                                                                         \
		ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, (coarse), (fine) );\
		if (ret != OPTIC_STATUS_OK)                                          \
			return ret;                                                  \
		ret = optic_ll_mpd_level_find ( sel,                                 \
		                                OPTIC_LL_LEVEL_FIND_CH_P0,           \
		                                cfr, 21,                             \
		                                p_ctrl->calibrate.mpd_settle,        \
		                                p_ctrl->config.debug_mode,           \
		                                &(out) );                            \
		if (ret != OPTIC_STATUS_OK)                                          \
			return ret;                                                  \
	} while (0)

	OPTIC_CFR_MPD_MEASURE (    8,      0, level_cp );
	OPTIC_CFR_MPD_MEASURE (   -8,      0, level_cn );
	OPTIC_CFR_MPD_MEASURE (    0,  0x0ff, level_fp );
	OPTIC_CFR_MPD_MEASURE (    0, -0x0ff, level_fn );

#undef OPTIC_CFR_MPD_MEASURE

	/* num = ((L(+8) - L(-8)) * 255) << 7 */
	num = optic_mult_i32 ( (int32_t) level_cp - (int32_t) level_cn, 0xff, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	num = optic_shift_i32 ( num, 7, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* den = (L(+255) - L(-255)) * 8 */
	den = optic_mult_i32 ( (int32_t) level_fp - (int32_t) level_fn, 8, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	quot = optic_div_round_i32 ( num, den, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	res = optic_shift_i32 ( quot, 2, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ ⚠ stored BEFORE the clamp test and unconditionally — the oracle's `sh` is in a
	   delay slot (@0x1868c).  Do not fold this into the else-branch. */
	*p_cfratio = (uint16_t) (res & 0xffff);

	if ((uint16_t) res >= 0xfe01) {
		OPTIC_DEBUG_ERR("%s: coarse/fine ratio limited to maximum", __func__);
		*p_cfratio = 0xfe00;
	}

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C2b): noipa -- see the generator note; the oracle keeps this a real call from all 31 sites. */
__attribute__((noipa))
enum optic_errorcode optic_ll_mpd_dac_set ( enum optic_dac_type dac,
                                            const int16_t coarse,
					    const int16_t fine )
{
	uint16_t sign_c, sign_f;
	int16_t val_coarse = coarse, val_fine = fine;
	uint32_t reg;

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 B2/C2): ONE WRITE PER CALL, NO READ-BACK.  The 4.5.0 "refresh toggle" -- read
	   the register and, if it already held the new word, first write it with bit 9 inverted -- IS GONE.
	   The 2026-09-02 adjudication kept it because the cold-boot latch hazard it names ("DAC is not
	   triggered if value is already in register ... avoid bootup problem, when analog is floating but
	   digital was reset") looked unfalsifiable, and because 7.5.1 might "force the transition somewhere
	   else".  7.5.1 DOES, and we already port it: optic_ll_mpd_init @0x1656c drives every DAC through a
	   delta at bring-up -- dac_set(0,1,1) @0x165f0 then (0,0,0) @0x16600, (2,1,1) @0x16634 then (2,0,0)
	   @0x16644, (3,1,1) @0x16678 then (3,0,0) @0x16688 -- and ours has the same six calls
	   (optic_ll_mpd_init, this file).  On those the toggle could never fire (the register differs every
	   time); it fired only in steady state, when a caller rewrote the word already held, and then it
	   emitted a one-write excursion of the fine field's LSB that stock never emits.  The oracle's body
	   (@0x16450, 284 B) has exactly one register access, `sw $3,0x0($16)' @0x1654c, taken iff
	   optic_ll_mpd_cf_code (pure arithmetic, no MMIO relocation) returned 0.
	   ⭐ The lesson that stays: a 4.5.0 bring-up workaround can MOVE in 7.5.1 rather than vanish --
	     look for it on the init path before calling its removal unfalsifiable. */

	/*@ 🔴 THE SIGN BITS ARE NOT INDEPENDENT.
	   #200-adjacent, patch 999d. Both verified against the oracle's
	   optic_ll_mpd_dac_set @0x16448 and optic_ll_mpd_cf_code @0x16354.

	   PART 1 - THE MIXED-SIGN REJECT: 4.5.0's was dead code, deleted; the ORACLE's landed (#FAITHFUL-999zzzzzzzzzzg9,
	     W329 O1-§1, 2026-09-16) -- see the product test below the dac-id check.
	     The old predicate was
	       (sign_c != 0 && sign_f != 0) && dac != TIA && (sign_c != sign_f)
	     and each sign_* is either 0 or (1<<8). Requiring BOTH non-zero forces
	     them EQUAL, so `sign_c != sign_f` can never hold: the whole condition
	     is a contradiction and OPTIC_STATUS_DAC_SIGN_CONFLICT was DEAD CODE.
	     Stock refuses a mixed-sign pair outright; we silently programmed the
	     register. The oracle's test, twice (once per LEVEL-DAC arm):
	         16498  mul  $2, $8, $5
	         1649c  bltz $2, 0x16558        -> returns -0x10d3 = -4307
	         164b0  mul  $2, $8, $5
	         164b4  bltz $2, 0x16558
	     ⚠ IT IS A PRODUCT, NOT A SIGN COMPARISON, AND THE DIFFERENCE IS
	       LOAD-BEARING. `neg_c != neg_f` would REJECT (0, -5); the oracle's
	       product is 0, which is NOT < 0, so the oracle ACCEPTS it - and then
	       sets both sign bits (defect 2). Writing this as a boolean inequality
	       would be wrong, not merely unfaithful.
	     ⚠ Only TWO of the three arms carry the test, matching our
	       `dac != OPTIC_DAC_TIA_OFFSET`. The oracle's `which` values are 2 and
	       3 where our enum has P0_LEVEL=1 and P1_LEVEL=2 - base-1 vs base-0 for
	       the SAME two LEVEL DACs, so the predicate is already equivalent and
	       must NOT be "corrected" into a numeric comparison.
	     🔴🔴 WHY THE REJECT WAS DEFERRED from 2026-09-02 to 999zzzzzzzzzzg9: arming it REGRESSED r156.
	       `goi_init/optic_bosa_init: -4002` x3, laser UNARMED, temperature stuck
	       at the 300 K temp_ref seed, bias 653 (= the bare +653 constant at DAC
	       code 0, i.e. an unprogrammed DAC). Cause, measured afterwards:
	       `optic_ll_mpd_level_set` (this file, ~line 373) writes ONE FIELD AT A
	       TIME with `sign = (level < 0) ? (1<<8) : 0` computed from that field
	       alone, so it can leave a word with exactly ONE sign bit set.
	       `optic_ll_mpd_dac_get` (~1172) then decodes the two bits INDEPENDENTLY
	       and hands back a MIXED pair, which `optic_mpd_offset_cancel` replays
	       verbatim into dac_set - so the reject refuses the restore path its own
	       read-back and aborts bosa_init.
	       ⭐ THE CROSS-FIELD RULE BELOW IS WHAT MAKES THE REJECT SATISFIABLE, and
	         that is why this half lands first: the oracle NEVER writes a
	         single-sign-bit word (mixed pairs are rejected before encoding, and
	         if either field is negative cf_code sets BOTH bits), so every word it
	         writes has both bits or neither and can never read back as mixed.
	       ✅ RETIRED: `optic_ll_mpd_level_set` (the per-field writer) and its offset_cancel
	         chain were DELETED by 999zzzzzzzzzze7 (W261, #350) -- dac_set is the only writer
	         of these fields in either module and the cross-field rule below means every word
	         it writes has both sign bits or neither, so a read-back can never be mixed and the
	         reject cannot refuse its own restore path. (The "#200" this note used to cite is
	         the archived temperature_ext task -- the deferral was untracked until W329.)

	   DEFECT 2 - THE SIGN BITS ARE NOT INDEPENDENT.
	     The oracle sets a field's sign bit when that field is negative OR when
	     it is ZERO and the OTHER field is negative. Truth table walked over
	     0x163a8-0x163e0 in optic_ll_mpd_cf_code, delay slots included:
	       163a8  bgez $2, 0x163c8      ; A >= 0 ?
	       163ac  move $4, $zero        ; DELAY - accumulator cleared ALWAYS
	       163b4  bnez $5, 0x163c8      ; A < 0: is B non-zero ?
	       163b8  sllv $4, $9, $6       ; DELAY - A's sign bit set ALWAYS
	       163bc  sllv $7, $9, $7       ; A < 0 AND B == 0 ...
	       163c4  or   $4, $4, $7       ; DELAY - ... so B's bit TOO
	       163c8  bgez $5, 0x163e4      ; B >= 0 ?
	       163d4  bnez $2, 0x163e4      ; B < 0: is A non-zero ?
	       163d8  or   $4, $4, $7       ; DELAY - B's sign bit set ALWAYS
	       163dc  sllv $6, $9, $6       ; B < 0 AND A == 0 ...
	       163e0  or   $4, $4, $6       ; ... so A's bit TOO
	     ⇒ bit_A = (A < 0) || (A == 0 && B < 0)
	       bit_B = (B < 0) || (B == 0 && A < 0)
	     Ours computed each from its own field alone, so `dac_set(P0, 0, -5)`
	     programmed a code word stock never emits.
	     ⭐ The two rules are consistent with each other: the reject removes
	       every strictly-mixed pair, so the only way a zero field can meet a
	       negative one is the case this arm handles.

	   ⚠ SIGN-BIT POSITION IS INSIDE THE FIELD, NOT THE REGISTER. (1<<8) is bit
	     8 of the 9-bit value, OR'd in BEFORE the field shift - confirmed by our
	     own PMA_P0LEVEL_LEVELCOARSE_MASK 0x1FF / LEVELFINE_MASK 0x3FE00, which
	     put the two sign bits at register bits 8 and 17. The oracle reaches the
	     same placement with `sllv` on shifts carried in its descriptor.

	   ⚠ THIS PATCH CHANGES NO RETURN CODE. It only changes the ENCODED WORD, and
	     only for a pair where one field is 0 and the other is negative. Every
	     caller that succeeded before still succeeds. */
	/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzzzzzzz4). W173 §1.2: THE cf_code MAGNITUDE GATE WAS DROPPED
	   WHEN THE PACKER WAS INLINED, AND THE OMISSION FLIPS THE SIGN OF A LASER DAC CODE WORD.
	   This function open-codes `optic_ll_mpd_cf_code`'s PACKING half (the cross-field sign rule
	   below) but not its VALIDATING half. The oracle's @0x16370 checks BOTH magnitudes and
	   rejects before touching any register — verified personally in the binary, not taken from
	   the spec:
	       163e4  sltiu $6,$3,0x100      |coarse| < 256 ?
	       163ec  sltiu $6,$8,0x100      |fine|   < 256 ?
	       1641c  addiu $2,$zero,-0xfae  -> -4014, and `*out` is left UNTOUCHED
	   and its caller propagates that rc with a `bnez $2`, so NO register is written.
	   ⛔ WHY THIS IS WORSE THAN A MISSING REJECT: the magnitude field is 8 bits with the SIGN
	     BIT immediately above it at bit 8 (mask 0x1FF, offset 0). A magnitude in 256..511 does
	     not saturate and is not masked away — it lands INSIDE the field and SETS THE SIGN BIT.
	     `abs(300) = 0x12C`; `0x12C & 0x1FF = 0x12C`, whose bit 8 is set, so the hardware reads a
	     code word of the OPPOSITE SIGN and magnitude 44, where stock rejects and writes nothing.
	     Magnitudes >= 512 truncate mod 512.
	   ⛔ AND IT IS REACHABLE FROM AN UNPRIVILEGED ioctl: `cal_mpd_offset_set` stores the wire's
	     `int16_t mpd_offset_coarse`/`_fine` into `cal->dac_offset_tia_{c,f}[gainbank]` with NO
	     magnitude bound, then calls `optic_mpd_tia_offset_set` -> this function. (That path's
	     gainbank INDEX is separately bounded by the `#FAITHFUL-DEVIATION(gainbank bound)` work;
	     the VALUE never was.)
	   ⇒ A RESTORATION, not a new bound: the oracle has the check, we lost it, and the code
	     returned is the oracle's own -4014 (`OPTIC_STATUS_INVAL`, drv_optic_error.h:85).
	   ⚠ Placed BEFORE the sign computation and the switch so that, exactly as in the oracle, a
	     rejected request performs no read-back and no write on any arm. */
	/*@ #FAITHFUL-999zzzzzzzzzzg9 (W329 O1-§1): ORACLE optic_ll_mpd_dac_set @0x16450 tests in THIS order --
	   (1) the dac id (`beq $4,2` / `sltiu $4,2` / `beq $4,3`, else -0xfa1 @0x1647c);
	   (2) for the two LEVEL DACs only, `mul $2,$8,$5` + `bltz $2` (@0x16498/0x1649c and
	       @0x164b0/0x164b4 -> `addiu $2,$zero,-0x10d3` @0x16558 = -4307): a PRODUCT, not a sign
	       inequality -- (0, -5) has product 0 and is accepted, then handled by the cross-field
	       rule below; a genuinely mixed pair is refused with nothing read or written;
	   (3) the |coarse|, |fine| < 0x100 gate of optic_ll_mpd_cf_code (`jal` @0x1653c; -0xfae
	       @0x1641c after the ERR print @0x16410, "%s: out of limits! (coarse=%d fine=%d)" with
	       cf_code's own name), and only then the single `sw` @0x1654c.
	   Ours ran (3) first and silently, had no (2) at all -- OPTIC_STATUS_DAC_SIGN_CONFLICT was
	   unreferenced -- and so programmed a mixed-sign LEVEL word stock never emits. */
	if (dac != OPTIC_DAC_TIA_OFFSET && dac != OPTIC_DAC_P0_LEVEL &&
	    dac != OPTIC_DAC_P1_LEVEL)
		return OPTIC_STATUS_POOR;		/*@ -4001, oracle @0x1647c */
	if (dac != OPTIC_DAC_TIA_OFFSET &&
	    ((int32_t)val_coarse * (int32_t)val_fine) < 0)
		return OPTIC_STATUS_DAC_SIGN_CONFLICT;	/*@ -4307, oracle @0x16558 */

	if (((uint32_t)abs(val_coarse) >= 0x100u) ||
	    ((uint32_t)abs(val_fine)   >= 0x100u)) {
		OPTIC_DEBUG_ERR("%s: out of limits! (coarse=%d fine=%d)",
		                "optic_ll_mpd_cf_code", (int)val_coarse, (int)val_fine);
		return OPTIC_STATUS_INVAL;	/*@ -4014, oracle @0x1641c */
	}

	sign_c = ((val_coarse < 0) || ((val_coarse == 0) && (val_fine < 0)))
		 ? (1 << 8) : 0;
	sign_f = ((val_fine < 0) || ((val_fine == 0) && (val_coarse < 0)))
		 ? (1 << 8) : 0;
	switch (dac) {
	case OPTIC_DAC_TIA_OFFSET:
		reg = (((sign_f | abs(val_fine)) <<
			PMA_TIAOFFSET_OFFSETFINE_OFFSET) &
			PMA_TIAOFFSET_OFFSETFINE_MASK) |
		      (((sign_c | abs(val_coarse)) <<
		      	PMA_TIAOFFSET_OFFSETCOARSE_OFFSET) &
			PMA_TIAOFFSET_OFFSETCOARSE_MASK);
		pma_w32 ( reg, gpon_bfd_slice_pdi_tiaoffset );
		break;
	case OPTIC_DAC_P0_LEVEL:
		reg = (((sign_f | abs(val_fine)) <<
			PMA_P0LEVEL_LEVELFINE_OFFSET) &
			PMA_P0LEVEL_LEVELFINE_MASK) |
		      (((sign_c | abs(val_coarse)) <<
		      	PMA_P0LEVEL_LEVELCOARSE_OFFSET) &
			PMA_P0LEVEL_LEVELCOARSE_MASK);
		pma_w32 ( reg, gpon_bfd_slice_pdi_p0level );


		break;
	case OPTIC_DAC_P1_LEVEL:
		reg = (((sign_f | abs(val_fine)) <<
			PMA_P1LEVEL_LEVELFINE_OFFSET) &
			PMA_P1LEVEL_LEVELFINE_MASK) |
		      (((sign_c | abs(val_coarse)) <<
		      	PMA_P1LEVEL_LEVELCOARSE_OFFSET) &
			PMA_P1LEVEL_LEVELCOARSE_MASK);
		pma_w32 ( reg, gpon_bfd_slice_pdi_p1level );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back the DAC values coarse/fine of TIA offset and
	P0 / P1 level DAC.

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!
*/
/*@*
	Combine a (coarse, fine) DAC pair into a single MPD level.

	ORACLE_FAITHFUL — oracle optic_ll_mpd_cf_to_level @0x18834, 256 B, frame 0x30,
	no loops, no movz/movn, one jr $ra @0x1892c.

	    *level = round((cfratio * coarse + (fine << 9)) / 512)

	cfratio is a uint16_t in Q9 — units of 1/512, meaning "fine LSBs per coarse
	LSB".  Four independent oracle sites agree on that scale and direction
	(spec §0.4), which is why the 512 below is a SCALE and not a magic number.

	THE RANGE GATE IS ±255, NOT ±256, AND IT IS UNSIGNED ON THE MAGNITUDE.
	For a positive input the test is `sltiu x,0x100`; for a non-positive input it
	is `negu` then `sltiu`.  Both branches at 0x18850..0x188a4:
	  0x18850 blez $2,0x1886c   coarse <= 0 -> the negu branch
	  0x18858 sltiu $3,$2,0x100 coarse >  0 -> (uint)coarse   < 256
	  0x1886c negu  $3,$2 / 0x18870 sltiu   -> (uint)(-coarse) < 256
	  0x1887c blez $16,0x18894  same pair for fine
	so the accepted window is [-255, +255] in BOTH fields.  A signed
	`c < 0x100` test would accept -300.

	ONE `err` SLOT IS SHARED BY ALL THREE HELPER CALLS, AND THAT IS DELIBERATE.
	The oracle uses a single stack slot (sp+0x18) and re-reads it after each call.
	Every helper here writes *err = 0 on success (spec §0.2), so a shared slot is
	sufficient; it is initialised anyway, because the sibling
	optic_ll_mpd_level_to_cf DEPENDS on a pre-zeroed slot (see its comment) and
	the two functions should not differ in this habit.

	`*level` IS WRITTEN UNCONDITIONALLY AFTER THE DIVIDE, EVEN ON ITS ERROR.
	0x18910 `lw $3,0x18($sp)` and 0x18914 `sh $2,0x0($17)` are plain sequential
	instructions — 0x1890c is the jal's delay slot, not a branch — so the store is
	not gated by the third error test.  The function then returns that error.
	Guarding the store would be a divergence: a caller that ignores the return
	code sees a written *level in the oracle and an untouched one in ours.

	The range-gate failure path returns -0xfae with *level UNTOUCHED (`j 0x18918`
	@0x188c4 with `addiu $3,$zero,-0xfae` in the delay slot, jumping past the
	store).  The two varargs are the SIGN-EXTENDED int32 values: coarse via
	`move $7,$2` @0x188c0 (the jal's delay slot) and fine via
	`sw $16,0x10($sp)` @0x188ac.
*/
enum optic_errorcode optic_ll_mpd_cf_to_level ( const int16_t coarse,
                                                const int16_t fine,
                                                const uint16_t cfratio,
                                                int16_t *level )
{
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int32_t c = coarse;
	int32_t f = fine;
	int32_t product, shifted;
	bool in_range;

	in_range = ((c > 0) ? ((uint32_t)c < 0x100)
	                    : ((uint32_t)(-c) < 0x100)) &&
	           ((f > 0) ? ((uint32_t)f < 0x100)
	                    : ((uint32_t)(-f) < 0x100));
	if (!in_range) {
		OPTIC_DEBUG_ERR("%s: out of limits! (coarse=%d fine=%d)",
		                __func__, c, f);
		return OPTIC_STATUS_INVAL;
	}

	product = optic_mult_i32 ( cfratio, c, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	shifted = optic_shift_i32 ( f, 9, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	/* UNCONDITIONAL store, then return the divide's own error — see the header
	   comment.  optic_div_round_i32(x, 512) is NOT x >> 9. */
	*level = (int16_t) optic_div_round_i32 ( shifted + product, 0x200, &err );

	return err;
}

enum optic_errorcode optic_ll_mpd_dac_get ( enum optic_dac_type dac,
                                            int16_t *off_c,
					    int16_t *off_f )
{
	uint32_t reg;

	/*@ 999zzzzw — NO NULL GUARD, same reason as optic_ll_gtc_dsdly_get. The oracle's
	   optic_ll_mpd_dac_get @0x167e4 (312 B) returns only {-4001, 0}: -0xfa1 @0x1681c is
	   the DEFAULT arm of the dac-type dispatch, and there is no pointer test anywhere in
	   its 312 bytes. Provably dead on our side too — all five callers pass the address of
	   a local (drv_optic_mpd.c:662, :893, :1339, :1342, :2430), so neither argument can be
	   NULL by construction. */
	switch (dac) {
	case OPTIC_DAC_TIA_OFFSET:
		reg = pma_r32 ( gpon_bfd_slice_pdi_tiaoffset );

		*off_f = ((reg & PMA_TIAOFFSET_OFFSETFINE_MASK) >>
	                         PMA_TIAOFFSET_OFFSETFINE_OFFSET);
		*off_c = ((reg & PMA_TIAOFFSET_OFFSETCOARSE_MASK) >>
	                         PMA_TIAOFFSET_OFFSETCOARSE_OFFSET);
		break;
	case OPTIC_DAC_P0_LEVEL:
		reg = pma_r32 ( gpon_bfd_slice_pdi_p0level );

		*off_f = ((reg & PMA_P0LEVEL_LEVELFINE_MASK) >>
	                         PMA_P0LEVEL_LEVELFINE_OFFSET);
		*off_c = ((reg & PMA_P0LEVEL_LEVELCOARSE_MASK) >>
	                         PMA_P0LEVEL_LEVELCOARSE_OFFSET);
		/*@ #FAITHFUL-999zzzzzzzzzzc5 oracle @0xb870 (`beq $19,$18' on the two
		   ext'ed sign bits) — announce a coarse/fine sign DISAGREEMENT.  Level
		   1, so it is silent at the module's default level of 2.  ⚠ The TIA arm
		   deliberately has NO such check: @0x16848 jumps straight to the sign
		   application, and only the two LEVEL arms compare. */
		if (!!(reg & (1u << (PMA_P0LEVEL_LEVELFINE_OFFSET + 8))) !=
		    !!(reg & (1u << (PMA_P0LEVEL_LEVELCOARSE_OFFSET + 8))))
			OPTIC_DEBUG_WRN("%s: different signs in P0 DAC", __func__);
		break;
	case OPTIC_DAC_P1_LEVEL:
		reg = pma_r32 ( gpon_bfd_slice_pdi_p1level );

		*off_f = ((reg & PMA_P1LEVEL_LEVELFINE_MASK) >>
	                         PMA_P1LEVEL_LEVELFINE_OFFSET);
		*off_c = ((reg & PMA_P1LEVEL_LEVELCOARSE_MASK) >>
	                         PMA_P1LEVEL_LEVELCOARSE_OFFSET);
		/*@ #FAITHFUL-999zzzzzzzzzzc5 oracle @0x168b8, the exact mirror of the P0
		   arm above.  Same level, same shape, its own literal. */
		if (!!(reg & (1u << (PMA_P1LEVEL_LEVELFINE_OFFSET + 8))) !=
		    !!(reg & (1u << (PMA_P1LEVEL_LEVELCOARSE_OFFSET + 8))))
			OPTIC_DEBUG_WRN("%s: different signs in P1 DAC", __func__);
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	/* sign correction */
	if (*off_f & (1<<8))
		*off_f = (*off_f & 0xFF) * (-1);

	if (*off_c & (1<<8))
		*off_c = (*off_c & 0xFF) * (-1);

	return OPTIC_STATUS_OK;
}

/**
	Reads back the trace registers

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!
*/
/*@*
	Split an MPD level into a (coarse, fine) DAC pair.  The inverse of
	optic_ll_mpd_cf_to_level.

	ORACLE_FAITHFUL — oracle optic_ll_mpd_level_to_cf @0x186e4, 336 B, frame 0x30,
	no loops, no movz/movn, one jr $ra @0x1882c whose value is always the err slot.

	    *coarse = clamp(trunc((level << 9) / cfratio), -255, +255)  [SILENT]
	    *fine   = clamp(level - round(cfratio * *coarse / 512), -255, +255)
	                                                               [prints at WRN]
	It returns 0 even when either clamp fired — a clamp is not an error here.

	THE ASYMMETRY IS REAL AND IT IS NOT AN OVERSIGHT: THE COARSE CLAMP IS SILENT
	AND THE FINE CLAMP PRINTS.  Spec §4's REFUTE_ATTEMPT walked it: 0x18750
	`bnez $3,0x18768` and 0x18768 `beqz $3,0x1877c` both go straight to the
	multiply block, and the only two optic_debug_print sites in the function are
	0x187d0 and 0x18800, both inside the FINE clamp.  Adding a print to the coarse
	clamp would flood dmesg on a normal sweep.

	BOTH OUT-PARAMETERS ARE WRITTEN UNCONDITIONALLY, BEFORE THEIR ERROR TESTS,
	because both stores sit in branch delay slots:
	  0x18748 `sh $2,0x0($19)` is the delay slot of `bnez $16,0x18810`
	          => *coarse is written even when optic_div_unround_i32 failed
	  0x187bc `sh $7,0x0($20)` is the delay slot of `bnez $2,0x187e4`
	          => *fine is written before either clamp arm is chosen
	A port that guards either store diverges for any caller that ignores the
	return code.

	🔴 ONE SHARED `err` VARIABLE IS LOAD-BEARING, NOT STYLE.
	optic_div_unround_i32 does NOT write *err on success — that is true of the
	oracle (spec §0.2) and of OUR port, which says so in as many words at
	drv_optic_calc.c:268.  The oracle gets away with reading the slot afterwards
	only because the PRECEDING optic_shift_i32 already stored 0 there
	(drv_optic_calc.c:351/375/386 write OPTIC_STATUS_OK on every success path).
	So the three helper calls MUST share one slot, in this order.  Giving
	optic_div_unround_i32 its own fresh `enum optic_errorcode` would read an
	uninitialised local and could return a garbage error from a successful divide.
	The explicit initialiser below makes it safe regardless of ordering.

	`cfratio == 0` IS SAFE IN OUR TREE AND WAS NOT IN THE ORACLE'S.  This is the
	one function that can reach optic_div_unround_i32 with a zero divisor
	(spec RESIDUAL #8), and the oracle sets *err = -4701 and then FALLS THROUGH
	into `div $zero,$4,$5` with $5 == 0, so HI/LO are architecturally
	unpredictable and `mflo` returns garbage.  Our optic_div_unround_i32 already
	returns 0 instead, recorded there as a deliberate BENCH_DEVIATION
	(drv_optic_calc.c:263-266).  Nothing extra is needed here — but do not
	"restore faithfulness" in that helper without re-reading this paragraph.

	#FAITHFUL-999zzzzzzzzzze5 (W258, B8, task #345) — THE "UNINITIALISED VARARG" PREMISE IS
	REFUTED, AND SO IS THE DEVIATION IT JUSTIFIED. This paragraph used to say the oracle's
	two WRN prints "pass no vararg for their `%d`", that the first prints the right number
	"by accident" and that at the second "$7 is whatever optic_debug_print left behind", and
	it labelled our explicit `f` a BENCH_DEVIATION that "changes only the printed text".
	Every part of that is wrong, and OUR OWN BUILD IS THE DISPROOF:
	  · ORACLE, optic_ll_mpd_level_to_cf @0x186e4 (336 B). $7 is set ONCE, by
	    `seh $7,$2` @0x187b0, and holds `f`. Site 1 (@0x187c0-0x187d4) is reached by
	    `bnez $2,…` @0x187b8 NOT taken; site 2 (@0x187f0-0x18804) is reached by that branch
	    TAKEN to @0x187e4 and then `beqz $2,0x18814` @0x187e8 NOT taken. Nothing on either
	    path writes $7, and the two paths are DISJOINT — after site 1 the code goes
	    @0x187d8 / `j 0x18810` straight to the epilogue, so site 2 can never follow site 1.
	    ⇒ $7 == f at BOTH sites. The oracle prints the correct number at both.
	  · OURS, optic_ll_mpd_level_to_cf @0x1b8d0 (332 B) in mod_optic.r487.ko: we DO pass `f`
	    explicitly, and GCC emits NO $7 setup at either call (@0x1b9c4, @0x1ba00) — only
	    $4 = 1, $5 = $LC16, $6 = __func__ — because `seh $7,$7` @0x1b998 already put it there.
	  ⭐ THAT IS THE WHOLE ARGUMENT: an absent `move $7` is exactly what CORRECT source
	    compiles to here, so the oracle's absent `move $7` is not evidence of a missing
	    vararg. The old note read an artefact of register allocation as a bug, then wrote a
	    deviation row (DEVIATIONS B8) to sanction the "fix" for it.
	  ⇒ NO DEVIATION. Ours and the oracle emit the same three argument registers with the
	    same live value in $7 and print the same text with the same number. DEVIATIONS B8
	    should be CLOSED as REFUTED, not carried.
	  ⚠ B8 ALSO NAMED THE WRONG FUNCTION. Its `site` column says `optic_ll_mpd_dac_get`,
	    which has no `%d` at all: ./fn_literals.py on both modules gives the same two
	    literals ('%s: different signs in P0 DAC', '…P1 DAC') and ours has matched since
	    999zzzzzzzzzzc5. The row's subject was always this function, one definition below.
	  ⚠ mod_optic PRINTS AT WRN BY DEFAULT (measured on r144), so these lines DO
	    reach dmesg.  If the fine clamp fires on a sweep, dmesg_check will report
	    it as a DRIVER-NOVEL line — that is the instrument working, not a defect.
*/
enum optic_errorcode optic_ll_mpd_level_to_cf ( const int16_t level,
                                                const uint16_t cfratio,
                                                int16_t *coarse,
                                                int16_t *fine )
{
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int32_t l = level;
	int32_t shifted, c, clamped, product, rounded, f;

	shifted = optic_shift_i32 ( l, 9, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	/* TRUNCATING divide, and it must stay truncating — round_i32 here would move
	   the coarse step and the fine remainder would absorb the difference. */
	c = (int16_t) optic_div_unround_i32 ( shifted, cfratio, &err );
	*coarse = (int16_t) c;                  /* UNCONDITIONAL, before the test */
	if (err != OPTIC_STATUS_OK)
		return err;

	/* SILENT clamp — see the header comment on the asymmetry. */
	if (c >= 0x100) {
		*coarse = 0xff;
		clamped = 0xff;
	} else if (c < -0xff) {
		*coarse = -0xff;
		clamped = -0xff;
	} else {
		clamped = c;
	}

	product = optic_mult_i32 ( cfratio, clamped, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	rounded = optic_div_round_i32 ( product, 0x200, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	f = (int16_t) (l - rounded);
	*fine = (int16_t) f;                    /* UNCONDITIONAL */

	if (f >= 0x100) {
		OPTIC_DEBUG_WRN("%s: out of limits! (fine=%d)", __func__, f);
		*fine = 0xff;
	} else if (f < -0xff) {
		OPTIC_DEBUG_WRN("%s: out of limits! (fine=%d)", __func__, f);
		*fine = -0xff;
	}

	return err;
}

enum optic_errorcode optic_ll_mpd_trace_get ( uint16_t *correlator_trace_p0,
					      uint16_t *correlator_trace_p1,
					      uint16_t *trace_pattern_p0,
					      uint16_t *trace_pattern_p1 )
{
	uint32_t reg;

	if ((correlator_trace_p0 == NULL) || (trace_pattern_p0 == NULL))
		return OPTIC_STATUS_ERR;
	if ((correlator_trace_p0 == NULL) || (trace_pattern_p1 == NULL))
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_trace );
	*trace_pattern_p0    = (reg & PMA_P0_TRACE_TRACE_MASK) >>
				      PMA_P0_TRACE_TRACE_OFFSET;
	*correlator_trace_p0 = (reg & PMA_P0_TRACE_CORR_TRACE_MASK) >>
				      PMA_P0_TRACE_CORR_TRACE_OFFSET;


	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_trace );
	*trace_pattern_p1    = (reg & PMA_P1_TRACE_TRACE_MASK) >>
	 			      PMA_P1_TRACE_TRACE_OFFSET;
	*correlator_trace_p1 = (reg & PMA_P1_TRACE_CORR_TRACE_MASK) >>
				      PMA_P1_TRACE_CORR_TRACE_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_update_get ( const enum optic_current_type
					       type,
					       const uint8_t int_coeff,
					       bool *update )
{
	static uint16_t bfd_cnt[2] = { 0, 0 };
	uint16_t bfd_cnt_new[2];
	uint16_t diff;

	uint32_t reg = pma_r32 ( gpon_bfd_slice_pdi_comparator_status );

	switch (type) {
	case OPTIC_BIAS:
		bfd_cnt_new[OPTIC_BIAS] =
			(reg & PMA_COMPARATOR_STATUS_P0_BFD_CNT_MASK)
			    >> PMA_COMPARATOR_STATUS_P0_BFD_CNT_OFFSET;
		break;
	case OPTIC_MOD:
		bfd_cnt_new[OPTIC_MOD]  =
			(reg & PMA_COMPARATOR_STATUS_P1_BFD_CNT_MASK)
			    >> PMA_COMPARATOR_STATUS_P1_BFD_CNT_OFFSET;
		break;
	default:
		return OPTIC_STATUS_ERR;
	}

	if (bfd_cnt_new[type] >= bfd_cnt[type]) {
		diff = bfd_cnt_new[type] - bfd_cnt[type];
	} else {
		/* 10 bit counters! */
		/*@ #FAITHFUL-FIX(bfd counter wrap) — W404 CAL-16 (b), user D9 2026-09-24.  Oracle
		   @0x16b9c-0x16bb0: `addiu $7,$2,0x3ff` / `subu` = new + (0x3FF - old), one count short of the
		   modular difference of a 10-bit counter (new + 0x400 - old).  The no-wrap arm is untouched.
		   ⚠ Runs with the vendor defaults: in a wrap tick the update flag now rises one count earlier.
		   DEVIATIONS §C `bfd counter wrap`. */
		diff = bfd_cnt_new[type] + (0x400 - bfd_cnt[type]);
	}

	/*@ #FAITHFUL-FIX(bfd update at cint 10) — W404 CAL-16 (a), user D9 2026-09-24.  Oracle
	   @0x16bb4-0x16bc0: `sllv 1,int_coeff` / `slt diff`.  diff is a difference of two 10-bit counter reads,
	   at most 1023, so at int_coeff 10 (accepted by optic_mpd_cint_set, `[0..10]` in goi_defaults) the
	   threshold 1024 is unobservable, the flag never rises, and optic_mpd_regulation_get takes its 100-tick
	   stall exit every time.  The threshold is capped at the largest observable difference, 0x3FF;
	   int_coeff 0..9 is unchanged (vendor CInt_*_Max 7).  DEVIATIONS §C `bfd update at cint 10`. */
	if (diff >= ((int_coeff >= 10) ? 0x3FF : (1 << int_coeff))) {
		bfd_cnt[type] = bfd_cnt_new[type];
		*update = true;
	} else {
		*update = false;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_saturation_write ( const uint16_t bias_sat,
					             const uint16_t mod_sat )
{
	uint32_t reg;

	reg = ((bias_sat << PMA_SATURATION_BIAS_SAT_OFFSET) &
	                    PMA_SATURATION_BIAS_SAT_MASK) |
	      ((mod_sat << PMA_SATURATION_MODULATION_SAT_OFFSET) &
	                   PMA_SATURATION_MODULATION_SAT_MASK);

	pma_w32 ( reg, gpon_bfd_slice_pdi_saturation );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_saturation_read ( uint16_t *bias_sat,
					            uint16_t *mod_sat )
{
	uint32_t reg;

	if ((bias_sat == NULL) || (mod_sat == NULL))
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_saturation );

	if (bias_sat != NULL)
		*bias_sat = (reg & PMA_SATURATION_BIAS_SAT_MASK) >>
					PMA_SATURATION_BIAS_SAT_OFFSET;

	if (mod_sat != NULL)
		*mod_sat = (reg & PMA_SATURATION_MODULATION_SAT_MASK) >>
					PMA_SATURATION_MODULATION_SAT_OFFSET;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_mpd_bias_write ( const uint16_t dbias )
{
	uint32_t reg;

	reg = (dbias << PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_OFFSET) &
	                PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_MASK;
	pma_w32 ( reg, gpon_bfd_slice_pdi_dual_loop_bias_init );

	return OPTIC_STATUS_OK;
}
enum optic_errorcode optic_ll_mpd_biaslowsat_write ( const uint16_t dbias )
{
	uint32_t reg;

	reg = (dbias << PMA_DUAL_LOOP_BIASLOWSAT_CTRL_BIASLOW_SAT_OFFSET) &
					PMA_DUAL_LOOP_BIASLOWSAT_CTRL_BIASLOW_SAT_MASK;
	pma_w32 ( reg, gpon_bfd_slice_pdi_biaslowsat_ctrl );

	return OPTIC_STATUS_OK;
}

#if 0
enum optic_errorcode optic_ll_mpd_gain_toggle ()
{
	uint32_t gain_tia;
	uint32_t bfd_calib;
	uint32_t reg, reg_save;
	uint16_t a=100;
	reg_save = pma_r32 ( gpon_bfd_slice_pdi_gain_ctrl );
	reg=reg_save;
	gain_tia = (reg & PMA_GAIN_CTRL_GAIN_TIA_MASK);
	bfd_calib = (reg & PMA_GAIN_CTRL_BFD_CALIBRATION_MASK)>>PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET;
	while (a--){
		if (gain_tia==0)
			reg=(reg & ~PMA_GAIN_CTRL_GAIN_TIA_MASK)| 0x1;
		else
			reg=(reg & ~PMA_GAIN_CTRL_GAIN_TIA_MASK)| 0x1;
		if (bfd_calib==0)
			reg=(reg & ~PMA_GAIN_CTRL_BFD_CALIBRATION_MASK)| 0x1 << PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET;
		else
			reg=(reg & ~PMA_GAIN_CTRL_BFD_CALIBRATION_MASK)| 0x0 << PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET;
	}
	pma_w32 ( (reg_save & ~PMA_GAIN_CTRL_GAIN_TIA_MASK), gpon_bfd_slice_pdi_gain_ctrl );

	return OPTIC_STATUS_OK;
}
# endif
enum optic_errorcode optic_ll_mpd_bias_read ( uint16_t *dbias )
{
	uint32_t reg;

	if (dbias == NULL)
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_status );

	*dbias = (reg & PMA_DUAL_LOOP_BIAS_STATUS_ACTUAL_BIAS_MASK) >>
		        PMA_DUAL_LOOP_BIAS_STATUS_ACTUAL_BIAS_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_bias_check ( bool *update )
{
	uint32_t reg;

	*update = false;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_init );

	if (((reg & PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_MASK) >>
	            PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_OFFSET) == 0)
		*update = true;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_mod_write ( const uint16_t dmod )
{
	uint32_t reg;

	reg = (dmod << PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_OFFSET) &
		       PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_MASK;
	pma_w32 ( reg, gpon_bfd_slice_pdi_dual_loop_mod_init );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_mod_read ( uint16_t *dmod )
{
	uint32_t reg;

	if (dmod == NULL)
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_status );

	*dmod = (reg & PMA_DUAL_LOOP_MOD_STATUS_ACTUAL_MODULATION_MASK) >>
		       PMA_DUAL_LOOP_MOD_STATUS_ACTUAL_MODULATION_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_mod_check ( bool *update )
{
	uint32_t reg;

	*update = false;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_init );

	if (((reg & PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_MASK) >>
	            PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_OFFSET) == 0)
		*update = true;

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT(443) W455: optic_ll_mpd_ib_handle and optic_ll_mpd_p0cnt_get are DELETED. Both were the 4.5.0
   GPONSW-593 low-bias workaround's register helpers (PMA+0x1B8 bit 0 P0_IB_CHECK read/clear/restore, and a
   comparator_status P0 count read); 999zzzzzzzzzzh2 removed their only callers from optic_mpd_regulation_get,
   leaving them with 0 R_MIPS_26 references (r563: only their own .pdr entries), no EXPORT_SYMBOL and no oracle
   counterpart -- the oracle's optic_ll_mpd_* family has neither symbol, and every oracle `0x1b8(` access lies in
   ll_mpd_init/exit/calib/az_delay/min_det/capture_width/rogue_int_set and set/reset_calibration_mode. Gate 2gt
   still asserts optic_mpd_regulation_get calls neither name. */

/*@ #FAITHFUL-PORT(optic inline mmio): `noinline` keeps 7.5.1's call edges. The oracle's optic_ll_mpd_powersave_set @0x16d14
   (96 B, no calls) is CALLED by `jal` from optic_ll_set_calibration_mode (@0x19120, a0 = 0 in the delay slot), from
   optic_ll_reset_calibration_mode (@0x192bc, a0 = 1) and from optic_powersave_set.  Ours had inlined it into
   reset_calibration_mode already (ko_audit MISSING-CALLEE row) and, once the register accessors were inlined, GCC also
   inlined it into set_calibration_mode (W462 measured it).  Codegen only: same registers, values and order. */
noinline enum optic_errorcode optic_ll_mpd_powersave_set ( const enum optic_activation
                                                  powersave )
{
	if (powersave == OPTIC_ENABLE) {
		pma_w32_mask ( PMA_POWERSAVE_POWER_UP_OVR,
		               PMA_POWERSAVE_POWER_UP_EN,
	                       gpon_bfd_slice_pdi_powersave );

	} else {
		pma_w32_mask ( PMA_POWERSAVE_POWER_UP_EN,
		               PMA_POWERSAVE_POWER_UP_OVR,
	                       gpon_bfd_slice_pdi_powersave );

		pma_w32_mask ( PMA_GAIN_CTRL_PD_AUTO_DEMUX_ON |
		               PMA_GAIN_CTRL_PD_AUTO_P0LA_ON |
		               PMA_GAIN_CTRL_PD_AUTO_P1LA_ON, 0,
		               gpon_bfd_slice_pdi_gain_ctrl );
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_powersave_get ( enum optic_activation
						  *powerdown )
{
	uint32_t reg;

	if (powerdown == NULL)
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_powersave );

	if ((reg & PMA_POWERSAVE_POWER_UP_EN) &&
	    !(reg & PMA_POWERSAVE_POWER_UP_OVR))
		*powerdown = OPTIC_ENABLE;
	else
	if (!(reg & PMA_POWERSAVE_POWER_UP_EN) &&
	    (reg & PMA_POWERSAVE_POWER_UP_OVR))
		*powerdown = OPTIC_DISABLE;
	else {
		return OPTIC_STATUS_ERR;
	}

	return OPTIC_STATUS_OK;
}

/*@*
	Set the TIA gain selector (PMA gain_ctrl bits [2:0]).

	ORACLE_FAITHFUL — oracle optic_ll_mpd_gain_tia_set @0x16dc0, 40 B.
	VOID: the oracle leaves the PMA base in $2 and never rewrites it, so this
	function has no return value.  Do NOT "restore" an enum optic_errorcode here
	by analogy with its siblings — the mechanical test is whether any instruction
	after the base load writes $2, and here none does.
	The oracle masks with andi 0x7 @0x16dcc and clears with ~0x8 @0x16dc8, i.e.
	exactly PMA_GAIN_CTRL_GAIN_TIA_MASK at offset 0.

	Five oracle call sites want ONLY this field (optic_bosa_init,
	optic_debug_switch, optic_bosa_powerlevel_set, cal_mpd_gain_set,
	cal_mpd_dbg_gain_set) — which is why it must exist as its own primitive
	rather than only inside a combined setter.
*/
void optic_ll_mpd_gain_tia_set ( const uint32_t tia_gain_selector )
{
	pma_w32_mask ( PMA_GAIN_CTRL_GAIN_TIA_MASK,
	               (tia_gain_selector << PMA_GAIN_CTRL_GAIN_TIA_OFFSET) &
	                        PMA_GAIN_CTRL_GAIN_TIA_MASK,
	               gpon_bfd_slice_pdi_gain_ctrl );
}

/*@*
	Set the BFD calibration current (PMA gain_ctrl bits [4:3]).

	ORACLE_FAITHFUL — oracle optic_ll_mpd_bfd_calibration_set @0x16de8, 44 B.
	VOID, same evidence as optic_ll_mpd_gain_tia_set above.

	The oracle SHIFTS FIRST (sll $4,$4,0x3 @0x16df0) and masks AFTERWARDS
	(andi $4,$4,0x18 @0x16dfc), so the effective input width is TWO bits, not
	five: a caller passing 4 writes 0, not 0x20.  Emitting the mask before the
	shift would accept 5 bits and is a different function.

	Seven oracle call sites (optic_mpd_actual_levels x2,
	optic_mpd_ota_calibration x2, optic_mpd_p_calibration x3) set this field
	without touching the TIA gain.
*/
void optic_ll_mpd_bfd_calibration_set ( const uint32_t calibration_current )
{
	pma_w32_mask ( PMA_GAIN_CTRL_BFD_CALIBRATION_MASK,
	               (calibration_current <<
	                        PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET) &
	                        PMA_GAIN_CTRL_BFD_CALIBRATION_MASK,
	               gpon_bfd_slice_pdi_gain_ctrl );
}

/*@*
	Program the three OVL (over-load) threshold registers.

	ORACLE_FAITHFUL — oracle optic_ll_mpd_thresholds_set @0x16330, 64 B.
	VOID (the oracle returns the PMA base in $2).

	THREE BLIND WRITES.  The oracle never reads any of the three registers —
	there is no `lw` from 0x180/0x184/0x188 anywhere in [0x16330,0x16370) — so
	these are plain stores, not read-modify-writes.

	🔴 THE STORE ORDER IS PART OF THE CONTRACT AND IT IS NOT THE OBVIOUS ONE:
	sum_persistency (0x188) is written FIRST @0x1635c, then threshold_ctrl
	(0x180) @0x16360, then threshold_sumctrl (0x184) @0x16364.

	🔴 sum_thr IS WRITTEN UNMASKED.  The oracle emits a bare `sll $6,$6,0x1`
	@0x16354 and stores it; there is no `andi`.  Bits above the documented
	SUM_THR field are therefore written too.  Adding PMA_THRESHOLD_SUMCTRL_
	SUM_THR_MASK here would be a divergence, not a fix.
*/
void optic_ll_mpd_thresholds_set ( const uint16_t bias_thr,
                                   const uint16_t modulation_thr,
                                   const uint32_t sum_thr )
{
	/*@ constant 0xFFFE, not 0xFFFF — `ori $3,$zero,0xfffe` @0x16358 */
	pma_w32 ( 0xFFFE, gpon_bfd_slice_pdi_threshold_sum_persistency );

	pma_w32 ( ((bias_thr << PMA_THRESHOLD_CTRL_BIAS_THR_OFFSET) &
	                        PMA_THRESHOLD_CTRL_BIAS_THR_MASK) |
	          ((modulation_thr <<
	                        PMA_THRESHOLD_CTRL_MODULATION_THR_OFFSET) &
	                        PMA_THRESHOLD_CTRL_MODULATION_THR_MASK),
	          gpon_bfd_slice_pdi_threshold_ctrl );

	pma_w32 ( sum_thr << PMA_THRESHOLD_SUMCTRL_SUM_THR_OFFSET,
	          gpon_bfd_slice_pdi_threshold_sumctrl );
}

/*@*
	Trigger a DAC transfer on the bias (channel 0) or modulation (channel != 0)
	regulation loop.

	ORACLE_FAITHFUL — oracle optic_ll_mpd_force_dac_transfer @0x16938, 92 B.
	Always returns 0 (`move $2,$zero` on both arms, @0x16968 and @0x16988).

	🔴 TWO READ-MODIFY-WRITES WITH A FRESH HARDWARE READ BETWEEN THEM — this is
	a deliberate 0->1 EDGE on CONTROL_TYPE, not a redundant pair of stores:

	    lw  0x1a0($pma)   @0x16948      <- read 1
	    and                @0x1694c      <- clear bits [1:0]
	    sw  0x1a0($pma)   @0x16950      <- write 0
	    lw  0x1a0($pma)   @0x16954      <- READ AGAIN, same address just stored
	    ori 0x1            @0x1695c
	    sw  0x1a0($pma)   @0x16960      <- write 1

	Collapsing this into one `(*r & ~3) | 1` destroys the edge, and for a DAC
	transfer trigger the intermediate 0 state IS the mechanism.  The alternative
	reading — that GCC merely failed to CSE the load — is ruled out by the store
	at 0x16950 sitting BETWEEN the two loads: a compiler treating the location as
	non-volatile would have deleted the store, not kept it.

	The `addiu $3,$zero,-0x4` mask @0x16944 is in the delay slot of the channel
	branch, so it is set for BOTH arms.
*/
enum optic_errorcode optic_ll_mpd_force_dac_transfer ( const uint32_t channel )
{
	if (channel == 0) {
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, 0,
		               gpon_bfd_slice_pdi_loop_regulation_bias );
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, 1,
		               gpon_bfd_slice_pdi_loop_regulation_bias );
	} else {
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		               0,
		               gpon_bfd_slice_pdi_loop_regulation_modulation );
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		               1,
		               gpon_bfd_slice_pdi_loop_regulation_modulation );
	}

	return OPTIC_STATUS_OK;
}


void optic_ll_mpd_az_delay_set (uint8_t p0_az, uint8_t p1_az)
{
	pma_w32_mask ( PMA_P0_DUAL_LOOP_P0_AZ_DELAY_MASK,
			((p0_az << PMA_P0_DUAL_LOOP_P0_AZ_DELAY_OFFSET) &
			PMA_P0_DUAL_LOOP_P0_AZ_DELAY_MASK),
			gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32_mask ( PMA_P1_DUAL_LOOP_P1_AZ_DELAY_MASK,
			((p1_az << PMA_P1_DUAL_LOOP_P1_AZ_DELAY_OFFSET) &
			PMA_P1_DUAL_LOOP_P1_AZ_DELAY_MASK),
			gpon_bfd_slice_pdi_p1_dual_loop );
}

enum optic_errorcode optic_ll_mpd_az_delay_get (uint8_t *p0_az, uint8_t *p1_az)
{
	uint32_t reg;

	OPTIC_ASSERT_RETURN (p0_az != NULL, OPTIC_STATUS_ERR);
	OPTIC_ASSERT_RETURN (p1_az != NULL, OPTIC_STATUS_ERR);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_dual_loop );
	*p0_az = (reg & PMA_P0_DUAL_LOOP_P0_AZ_DELAY_MASK) >>
			PMA_P0_DUAL_LOOP_P0_AZ_DELAY_OFFSET;
	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_dual_loop );
	*p1_az = (reg & PMA_P1_DUAL_LOOP_P1_AZ_DELAY_MASK) >>
			PMA_P1_DUAL_LOOP_P1_AZ_DELAY_OFFSET;

	return OPTIC_STATUS_OK;
}

/*@*
	Enter an MPD calibration mode: snapshot five PMA registers into the
	optic_control shadow, reprogram the dual-loop pair, and TAKE the DAC mutex.

	ORACLE_FAITHFUL — oracle optic_ll_set_calibration_mode @0x190e0, 352 B, no
	loops, one shared epilogue at 0x19238.  All three arguments are full 32-bit
	(no andi/seb/seh narrowing on a0, a1 or a2).

	🔴 THIS FUNCTION TAKES A MUTEX AND NEVER RELEASES IT — ON ANY PATH.
	optic_ll_reset_calibration_mode is the only release site.  See its header
	comment for the whole-module measurement and for why "fixing" the leak here
	would double-release.  The three exits:
	  -1 (OPTIC_STATUS_ERR)   0x1910c, DS of `bnez $2` — MutexGet FAILED, lock NOT
	                          held, and NOTHING else has run yet
	  -4001 (OPTIC_STATUS_POOR) 0x19224 — mode not in {0,1,2}, lock STILL HELD,
	                          and PMA 0x1a0/0x1a4 have ALREADY been modified and
	                          all five shadows ALREADY written
	  0                       0x191f4 `move $2,$zero`, lock STILL HELD
	⚠ -4001 is not -5, not -0xbc3 and not -0xbc4.  mod_optic uses its own -40xx
	  space and stock userland reads those numbers.

	THE INVALID-MODE PATH IS NOT A CLEAN ABORT, AND THAT IS THE ORACLE'S SHAPE.
	Everything up to and including the CONTROL_TYPE clear on both regulation loops
	has already happened when -4001 is returned; only the two dual-loop writes and
	*state are skipped.  A port that validated `mode` up front would leave the
	hardware in a different state than stock on a bad ioctl.

	THE MIN_DET MASK IS 0xFFFE1FFF AND IT IS EXACTLY ONE FIELD.
	0x1915c `lui $4,0xfffe` + 0x19160 `addiu $4,$4,0x1fff` builds 0xFFFE1FFF,
	and ~PMA_P0_DUAL_LOOP_P0_MIN_DET_BITS_MASK (0x0001E000) is 0xFFFE1FFF exactly.
	So it clears ONLY min_det_bits — bit 31, the alarm field, min_az, min_bits,
	capture width/delay, az_delay and ib_check all survive.  Reading the mask as
	"clear the top half" would wipe the alarm configuration.

	ctrl+0x564 (the p0_datapath shadow) IS WRITTEN IN A DELAY SLOT
	(`sw $7,0x564($16)` @0x19198, delay of the 0x19194 `bne $17,2`), so the
	snapshot is taken on EVERY mode including the invalid one.  Putting it inside
	the mode==2 arm would leave the shadow stale and the resetter would restore a
	value from a previous window.

	THE FINAL TRIGGER IS GATED ON A RE-READ OF *state, NOT ON A LOCAL.
	0x19200 `lw $5,0x0($18)` reloads the out-parameter from memory before
	0x19208 `bne $5,1`.  Reproduced below by testing `*state` rather than a cached
	copy — it matters if a caller ever passes a pointer that aliases something.
	The trigger itself is PMA+0x1bc |= 0x2, i.e. PMA_P0_DATAPATH_P0_INV.

	The two mode==1 ORs (`ori 0x1` @0x191e4/0x191e8) set IB_CHECK.  0x191e4 is the
	delay slot of `bne $17,$2` so it executes on the invalid-mode arm too — which
	is harmless, because that arm returns before the dual-loop values are stored.
	Reproducing the DELAY SLOT literally is therefore NOT required here; what is
	required is that the invalid arm does not reach the two pma_w32 calls.
*/
enum optic_errorcode optic_ll_set_calibration_mode ( struct optic_control
                                                     *p_ctrl,
                                                     const uint32_t mode,
                                                     uint32_t *state )
{
	struct optic_calibration_shadow *shadow = &(p_ctrl->calib_shadow);
	uint32_t p0_dual_loop, p1_dual_loop;

	if (IFXOS_MutexGet (&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	/* from here on the mutex is HELD on every exit — see the header comment */

	if (p_ctrl->config.monitor.powersave == OPTIC_ENABLE)
		optic_ll_mpd_powersave_set ( OPTIC_DISABLE );

	optic_ll_mpd_disable_powersave ();

	if ((p_ctrl->config.monitor.rogue_interburst) ||
	    (p_ctrl->config.monitor.rogue_intraburst))
		optic_ll_mpd_rogue_int_set ( OPTIC_DISABLE, OPTIC_DISABLE );

	/* snapshot, in the ORACLE'S SAVE ORDER: 0x1a0, 0x1a4, 0x1b8, 0x1c0, 0x1bc.
	   The RESTORE order in optic_ll_reset_calibration_mode is different on
	   purpose; do not make the two match. */
	shadow->loop_regulation_bias =
		pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_bias );
	shadow->loop_regulation_modulation =
		pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_modulation );
	p0_dual_loop = pma_r32 ( gpon_bfd_slice_pdi_p0_dual_loop );
	shadow->p0_dual_loop = p0_dual_loop;
	p1_dual_loop = pma_r32 ( gpon_bfd_slice_pdi_p1_dual_loop );
	shadow->p1_dual_loop = p1_dual_loop;
	shadow->p0_datapath = pma_r32 ( gpon_bfd_slice_pdi_p0_datapath );

	/* clears ONLY min_det_bits — 0xFFFE1FFF, see the header comment */
	p0_dual_loop &= ~PMA_P0_DUAL_LOOP_P0_MIN_DET_BITS_MASK;
	p1_dual_loop &= ~PMA_P1_DUAL_LOOP_P1_MIN_DET_BITS_MASK;

	if (mode == 2) {
		p0_dual_loop |= PMA_P0_DUAL_LOOP_P0_CALIB;
		p1_dual_loop |= PMA_P1_DUAL_LOOP_P1_CALIB;
		*state = 1;
	} else {
		/* Runs for EVERY mode except 2, INCLUDING the invalid ones. */
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, 0,
		               gpon_bfd_slice_pdi_loop_regulation_bias );
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		               0,
		               gpon_bfd_slice_pdi_loop_regulation_modulation );

		if (mode == 0) {
			*state = 0;
		} else if (mode == 1) {
			p0_dual_loop |= PMA_P0_DUAL_LOOP_P0_IB_CHECK;
			p1_dual_loop |= PMA_P1_DUAL_LOOP_P1_IB_CHECK;
			*state = mode;
		} else {
			/*@ MUTEX STILL HELD — the caller must call
			   optic_ll_reset_calibration_mode on this error, exactly
			   as optic_mpd_ota_calibration @0xb5e0 does. */
			return OPTIC_STATUS_POOR;
		}
	}

	pma_w32 ( p0_dual_loop, gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32 ( p1_dual_loop, gpon_bfd_slice_pdi_p1_dual_loop );

	/*@ re-READ the out-parameter, as the oracle does @0x19200 */
	if (*state == 1)
		pma_w32_mask ( 0, PMA_P0_DATAPATH_P0_INV,
		               gpon_bfd_slice_pdi_p0_datapath );

	return OPTIC_STATUS_OK;
}

/** Enable or disable rogue alarms

\param iba_mode Inter-Burst Alarm on or off
\param ba_mode Intra-Burst Alarm on or off
\remark Calling this function assumes that power save is not set
*/
void optic_ll_mpd_rogue_int_set (
	const enum optic_activation iba_mode,
	const enum optic_activation ba_mode)
{
	uint32_t reg;

	optic_disable_irq (FALCON_IRQ_PMA_TX);
	/* reset internal state machine to clear interrupt sources */
	pma_w32_mask (PMA_P0_BFD_POWERSAVE_P0_POWER_SAVE_BFD_EN,
		PMA_P0_BFD_POWERSAVE_P0_POWER_SAVE_BFD_EN,
		gpon_bfd_slice_pdi_p0_bfd_powersave);
	/* wait at least on 311 MHz period */
	/* to reset the alarm, in A21 a 0 in the p0_alarm is sufficient
	 * That's why this is done at this position (for all chip versions)!*/
	pma_w32_mask (PMA_P0_DUAL_LOOP_P0_ALARM_MASK, 0,
		gpon_bfd_slice_pdi_p0_dual_loop);

	/*@ #FAITHFUL-PORT(473 E32) — 999zzzzzzzzzzl1, W543 §1: the armed arms write 0 into bits 27:21, as
	   7.5.1 does. Oracle: the entry AND @0x170b4-0x170bc (the statement above), then the SAME
	   `&= 0xF01FFFFF` again on the inter == 1 arm (@0x17124-0x17134) and on the
	   inter != 1 && intra == 1 arm (@0x1716c-0x17174), each before `pma+0x1d0 &= ~1`; nothing in the
	   function ORs into 27:21. This statement used to OR in DEFAULT_DUAL_LOOP_ALARM (127), the 4.5.0
	   scaffold's value, untouched by every patch before this one, so an ARMED rogue detector ran with
	   a P0_ALARM field stock never programs. One RMW per armed path is kept, as the oracle's is. */
	if (iba_mode == OPTIC_ENABLE || ba_mode == OPTIC_ENABLE)
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_ALARM_MASK, 0,
			gpon_bfd_slice_pdi_p0_dual_loop);

	/* reset power save */
	pma_w32_mask (PMA_P0_BFD_POWERSAVE_P0_POWER_SAVE_BFD_EN, 0,
		gpon_bfd_slice_pdi_p0_bfd_powersave);
	/* Inter-Burst Alarm */
	if (iba_mode == OPTIC_ENABLE) {
		/* enable the interrupt */
		pma_inttx_w32_mask ( 0, PMA_INTTX_IRNEN_BP0IBA_EN, irnen);
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_IB_CHECK,
			PMA_P0_DUAL_LOOP_P0_IB_CHECK,
			gpon_bfd_slice_pdi_p0_dual_loop);
	} else {
		pma_inttx_w32_mask ( PMA_INTTX_IRNEN_BP0IBA_EN, 0, irnen);
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_IB_CHECK, 0,
			gpon_bfd_slice_pdi_p0_dual_loop);
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_IB_CHECK, 0,
			gpon_bfd_slice_pdi_p0_dual_loop);
	}
	/* Intra-Burst Alarm */
	if (ba_mode == OPTIC_ENABLE) {
		pma_inttx_w32_mask (0, PMA_INTTX_IRNEN_BP0BA_EN, irnen);
	} else {
		pma_inttx_w32_mask ( PMA_INTTX_IRNEN_BP0BA_EN, 0, irnen);
	}
	/* acknowledge any interrupts */
	reg = pma_inttx_r32 (irncr);
	/* did we miss anything? */
	pma_inttx_w32 ( reg, irncr);
	optic_enable_irq (FALCON_IRQ_PMA_TX);
}

/*@*
	Restore the five PMA registers that optic_ll_set_calibration_mode saved, and
	RELEASE the DAC mutex that it took.

	ORACLE_FAITHFUL — oracle optic_ll_reset_calibration_mode @0x19240, 152 B,
	one argument (a0 is read at 0x19250 as `lw $3,0x564($4)` before
	`move $16,$4` @0x19258).

	THIS IS THE SECOND HALF OF A CROSS-FUNCTION LOCK PAIR.
	optic_ll_set_calibration_mode calls IFXOS_MutexGet on the same mutex and
	NEVER releases it — not on success and not on its -4001 error path.  This
	function is the ONLY release site.  Whole-module measurement:
	IFXOS_MutexGet has 14 callers and IFXOS_MutexRelease 14, and of those
	optic_ll_set_calibration_mode appears ONLY in the Get list while
	optic_ll_reset_calibration_mode appears ONLY in the Release list.
	Do NOT "fix" the asymmetry by releasing inside the setter: the oracle's
	callers already release on the setter's error path
	(optic_mpd_ota_calibration @0xb5e0 `beqz $2,0xb5f8` calls THIS function when
	the setter returned non-zero and only then propagates the error), so a
	release inside the callee would double-release.

	THE MUTEX IS access.dac_lock, MEASURED — NOT table_lock.  The oracle's
	ctrl+0x108 is taken by optic_mpd_p0_correct, optic_target_level_find,
	optic_debug_switch, optic_bosa_powerlevel_set and cal_mpd_level_set, which
	are exactly the five functions our tree already wraps in access.dac_lock;
	ctrl+0x118 is taken by optic_table_completion, goi_table_set and
	goi_table_get, which are exactly our access.table_lock.  optic_context_init
	IFXOS_MutexInit's both (`addiu $4,$16,0x108` @0x25b4, `+0x118` @0x25dc) plus
	ctrl+0x0 = list_lock: three mutexes on each side, matched by use.

	THE ORACLE HAS NO `jr $ra` HERE.  Its single exit is a TAIL CALL,
	`0x192d0 j <IFXOS_MutexRelease>` with `addiu $sp,$sp,0x18` in the delay slot,
	so the returned value IS whatever IFXOS_MutexRelease returns and there is no
	literal to quote.  IFX_SUCCESS is 0 and IFX_ERROR is -1 (ifx_types.h:210),
	and OPTIC_STATUS_OK is 0 and OPTIC_STATUS_ERR is -1, so the ternary below is
	value-identical to the oracle's tail call while keeping the declared return
	type honest.  GCC may or may not emit an actual tail jump; that is instruction
	selection, not behaviour.

	THE RESTORE ORDER IS NOT THE SAVE ORDER, AND THE DIFFERENCE IS THE POINT.
	  save order (the setter): 0x1a0, 0x1a4, 0x1b8, 0x1c0, 0x1bc
	  restore order (here):    0x1bc, 0x1b8, 0x1c0, 0x1a0, 0x1a4
	Store sites in address order: 0x1925c(0x1bc) 0x19264(0x1b8) 0x1926c(0x1c0)
	0x19274(0x1a0) 0x1927c(0x1a4) — one straight-line basic block with no branch
	between them, so here address order IS execution order (checked, because
	"address order is not execution order" is the standing trap).
	It matters because the setter's LAST MMIO action is `PMA[0x1bc] |= 0x2`, the
	calibration trigger: restoring 0x1bc FIRST retires that trigger BEFORE the
	data registers move.  Restoring in save order would leave it armed across the
	0x1b8/0x1c0 writes.

	rogue_int_set is called with the SAVED enables here, whereas the setter calls
	it with (0, 0).  a0 = `lw $4,0x6f0($4)` @0x19290 and a1 = `lw $5,0x6f4($16)`
	@0x19298 — and the a1 load is the DELAY SLOT of the 0x19294 `bnez`, so it is
	loaded on BOTH arms and both arms reach the call with the same (a0,a1).  A
	port that dropped it would make the disable/restore pair asymmetric.

	`state.current_state == OPTIC_STATE_RUN` is the oracle's `ctrl->[0x78c] == 9`.
	The compare against literal 9 is verified (`0x19284 addiu $2,$zero,0x9`), and
	so is the identification: optic_state_set is the ONLY writer of 0x78c in the
	whole module (`sw $2,0x78c($16)` @0x1910; every other one of the 33 accessors
	is a load), and OPTIC_STATE_RUN is index 9 of enum optic_statetype.

	No NULL guard, deliberately: the oracle dereferences a0 immediately with no
	test.  OPTIC_ASSERT_RETURN expands to a bare `if (!(exp)) return ret` and so
	would add no callee, but it would still be a divergence for a function whose
	every caller passes a p_ctrl that is non-NULL by construction.
*/
enum optic_errorcode optic_ll_reset_calibration_mode ( struct optic_control
                                                       *p_ctrl )
{
	struct optic_calibration_shadow *shadow = &(p_ctrl->calib_shadow);

	/* 0x1bc FIRST — it carries the calibration trigger */
	pma_w32 ( shadow->p0_datapath, gpon_bfd_slice_pdi_p0_datapath );
	pma_w32 ( shadow->p0_dual_loop, gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32 ( shadow->p1_dual_loop, gpon_bfd_slice_pdi_p1_dual_loop );
	pma_w32 ( shadow->loop_regulation_bias,
	          gpon_bfd_slice_pdi_loop_regulation_bias );
	pma_w32 ( shadow->loop_regulation_modulation,
	          gpon_bfd_slice_pdi_loop_regulation_modulation );

	if (p_ctrl->state.current_state == OPTIC_STATE_RUN) {
		if ((p_ctrl->config.monitor.rogue_interburst) ||
		    (p_ctrl->config.monitor.rogue_intraburst))
			optic_ll_mpd_rogue_int_set (
				p_ctrl->config.monitor.rogue_interburst,
				p_ctrl->config.monitor.rogue_intraburst);
	}

	if (p_ctrl->config.monitor.powersave == OPTIC_ENABLE)
		optic_ll_mpd_powersave_set ( OPTIC_ENABLE );

	return (IFXOS_MutexRelease (&p_ctrl->access.dac_lock) == IFX_SUCCESS) ?
	       OPTIC_STATUS_OK : OPTIC_STATUS_ERR;
}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_MPD == ACTIVE))
enum optic_errorcode optic_ll_mpd_dump ( void )
{
	uint32_t reg;

	reg = pma_r32 ( gpon_bfd_slice_pdi_threshold_ctrl );
	OPTIC_DEBUG_WRN("MPD THRESHOLD_CTRL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_threshold_sumctrl );
	OPTIC_DEBUG_WRN("MPD THRESHOLD_SUMCTRL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_threshold_sum_persistency );
	OPTIC_DEBUG_WRN("MPD THRESHOLD_SUM_PERSISTENCY: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_saturation );
	OPTIC_DEBUG_WRN("MPD SATURATION: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_init );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_MOD_INIT: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_init );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_BIAS_INIT: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_status );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_MOD_STATUS: 0x%08X", reg);

 	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_status );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_BIAS_STATUS: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_bias );
	OPTIC_DEBUG_WRN("MPD LOOP_REGULATION_BIAS: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_modulation );
	OPTIC_DEBUG_WRN("MPD LOOP_REGULATION_MODULATION: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_tiaoffset );
	OPTIC_DEBUG_WRN("MPD TIAOFFSET: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0level );
	OPTIC_DEBUG_WRN("MPD P0LEVEL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1level );
	OPTIC_DEBUG_WRN("MPD P1LEVEL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_comparator_status );
	OPTIC_DEBUG_WRN("MPD COMPARATOR_STATUS: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_dual_loop );
	OPTIC_DEBUG_WRN("MPD P0_DUAL_LOOP: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_datapath );
	OPTIC_DEBUG_WRN("MPD P0_DATAPATH: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_dual_loop );
	OPTIC_DEBUG_WRN("MPD P1_DUAL_LOOP: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_comparepattern );
	OPTIC_DEBUG_WRN("MPD COMPAREPATTERN: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_datapath );
	OPTIC_DEBUG_WRN("MPD P1_DATAPATH: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_bfd_powersave );
	OPTIC_DEBUG_WRN("MPD P1_BFD_POWERSAVE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_bfd_powersave );
	OPTIC_DEBUG_WRN("MPD P0_BFD_POWERSAVE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_powersave );
	OPTIC_DEBUG_WRN("MPD POWERSAVE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_trace );
	OPTIC_DEBUG_WRN("MPD P0_TRACE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_trace );
	OPTIC_DEBUG_WRN("MPD P1_TRACE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_data_delay );
	OPTIC_DEBUG_WRN("MPD DATA_DELAY: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dac_ctrl );
	OPTIC_DEBUG_WRN("MPD DAC_CTRL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_gain_ctrl );
	OPTIC_DEBUG_WRN("MPD GAIN_CTRL: 0x%08X", reg);

	return OPTIC_STATUS_OK;
}
#endif

/*! @} */
/*! @} */
