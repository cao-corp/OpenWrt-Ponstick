/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_gtc.c
   This is the GPON GTC program file, used for Lantiq's FALCON GPON Modem
   driver.
*/

#include "ifxos_time.h"
#include "drv_onu_api.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_gtc_api.h"
/*@ ltq_sysctl_dgasp_cfg_set/_get, exported by kernel patch 901 */
#include <asm/mach-lantiq/falcon/lantiq_soc.h>
#include "drv_onu_register.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_event_interface.h"

/* both live in drv_onu_gpe.c. Declared here in the same local-extern style
   drv_onu_common.c already uses for onu_synce_gtc_lof_flag. */ /*@ #228 */
extern uint8_t onu_synce_gtc_lof_flag;		/*@ oracle ctrl+0x1364E */
extern void onu_los_pin_update(const uint32_t val);

#define UNUSED_PARAM_DEV (void)p_dev
#define UNUSED_PARAM (void)param

extern void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
				enum ploam_state new_state);

/** GPON power saving modes */
static enum gtc_power_saving_mode gpon_power_saving_mode;	/*@ LOCAL, as the oracle's (W410 G-07) */

/** \defgroup ONU_MAPI_REFERENCE ONU Driver Reference
   @{
*/

/** \addtogroup ONU_GTC
   @{
*/

/** The gtc_init function is called upon GPON startup to provide initial
    settings for the GTC hardware module.
*/
enum onu_errorcode gtc_init(struct onu_device *p_dev,
			    const struct gtc_init_data *param)
{
	if (gtc_ll_init(p_dev->ploam_ctx, param) != 0)
		return ONU_STATUS_ERR;

	/*@ #FAITHFUL-PORT (#228): GTC_INIT_ARMS_THE_LOS_PIN — we performed the guard and the
	   threshold seed but DROPPED the two statements between them. Oracle gtc_init @0x3d4a0,
	   decoded end to end:

	     3d4b8  jal   gtc_ll_init
	     3d4bc  lw    $17, 0x2d94($16)     ; DELAY SLOT: ctrl, loaded unconditionally
	     3d4c0  bnez  $2, 0x3d4f0          ; != 0  ->  -1   ⚠ bnez, NOT bltz
	     3d4c4  lui   $2, 0x1              ; DELAY SLOT
	     3d4c8  addu  $17, $17, $2         ; ctrl + 0x10000
	     3d4cc  addiu $2, $zero, 0x1
	     3d4d0  sb    $2, 0x364e($17)      ; ctrl+0x1364E = 1      <-- WE DROPPED THIS
	     3d4d4  jal   onu_los_pin_update
	     3d4d8  addiu $4, $zero, 0x1       ; DELAY SLOT: a0 = 1    <-- AND THIS
	     3d4dc  lw    $3, 0x2d84($16)
	     3d4e0  addiu $4, $zero, 0xa
	     3d4ec  sw    $4, 0x730($3)        ; threshold = 10 (delay slot of the j)

	   ⚠ ORDER IS LOAD-BEARING AND IT IS NOT ARBITRARY. The flag is the "LOS pin is asserted
	   because of GTC LOF" state (ctrl+0x1364E, our onu_synce_gtc_lof_flag), and it is set
	   BEFORE the pin is driven. onu_synce_gtc_lof_handle reads that flag to decide whether it
	   already owns the pin; setting it after the drive would open a window where a concurrent
	   LOF handler sees the pin asserted but the flag clear, and deasserts a pin GTC init had
	   just armed.

	   ⚠ onu_los_pin_update is a NO-OP on this bench, so a clean boot proves nothing here:
	   onu_los_pin_value is -1 without pin_cfg.sh (#111), so the function early-returns. The
	   evidence is the disassembly, and the state it arms matters on fiber. */
	onu_synce_gtc_lof_flag = 1;		/*@ oracle @0x3d4d0, ctrl+0x1364E */
	onu_los_pin_update(1);			/*@ oracle @0x3d4d4, a0 = 1 in the delay slot */

	/*@ #FAITHFUL patch 690: the oracle's gtc_init seeds this default BEFORE any gtc_cfg_set,
	   so a gtc_cfg_get issued before the first SET returns 10 rather than 0.
	   Oracle @0x3d4e0 `addiu $4,$zero,0xa` then @0x3d4ec `sw $4,0x730($3)`. */
	p_dev->ploam_ctx->serial_number_request_threshold = 10;

	return ONU_STATUS_OK;
}

/** The gtc_cfg_set function is used to provide basic configurations of the
    GTC hardware module.
*/
/** Hardware Programming Details
    - nGEM_BlockLength
      This variable defines the counting unit for GEM blocks, given in number
      of bytes. This is used, for example, to calculate the number of received
      or transmitted blocks from the number of received and transmitted bytes.
      The hardware uses this value for DBRu report generation.
      The default value is 48.
      The register that holds the GEM block size in FDMA is OCTRLG.CFG0.IBS.

    - gem_payload_size_max
      This variable defines the global limit for the GEM frames that are sent
      in upstream direction. In downstream direction, there is no hardware
      limit.
      The register that holds the global GEM frame size limit in
      the FDMA module is OCTRLG.CFG1.GEMPLSIZE.
      The hardware setting is global in the FDMA. If different values are
      configured through OMCI for different GEM-Port-IDs, the smallest
      value of all enabled GEM Port-IDs shall be selected and programmed.

   - \todo ploam_plsu_Enable, ploam_plsu_pattern, ploam_plsu_pattern_len
     If true, a PLSu-like pattern is appended to the serial number PLOAMu
     message. The pattern is programmed in GTCPMAIF.LTSDATA0...19,
     GTCPMAIF.LTSC.LEN, and the function is enabled by GTCPMAIF.LTSC.EN = 1
     Each time a serial number PLOAMu is written to the PLOAM FIFO, the pattern
     must be enabled and then disabled again once the message has been sent.
     -- this function is not available in the FPGA --

   - \todo serial_number_request_threshold
     Defines how many Serial Number responses are sent without receiving an
     ONU ID before the power level is changed (typical value: 10).
     This is not a hardware configuration but controls the PLOAM state machine.
*/
enum onu_errorcode gtc_cfg_set(struct onu_device *p_dev,
			       const struct gtc_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	/*@ #FAITHFUL D61: the oracle range-checks BOTH rogue repeat counts before doing
	   anything else, at gtc_cfg_set+0x10..0x38: `(val - 1) < 3` => {1,2,3}, and
	   returns the literal -5 (ONU751_VALUE_RANGE_ERR) on violation. Ours performed
	   no check at all. Ordered first, as in the oracle. */
	if ((param->rogue_msg_repeat_upstream_reset - 1) >= 3)
		return ONU751_VALUE_RANGE_ERR;
	if ((param->rogue_msg_repeat_device_reset - 1) >= 3)
		return ONU751_VALUE_RANGE_ERR;

	if (gtc_bip_interval_set(param->bip_error_interval) != 0) {
		/*@ #FAITHFUL-999zzzzgr oracle @0x3d73c-0x3d74c, LEVEL 1, on the ERROR arm
		   (`beqz $2,0x3d754' jumps over it when the callee returned 0).
		   🔴 THE `%d' IS THE LITERAL 1008 AND THAT IS NOT A TYPO HERE: the oracle
		   emits `addiu $6,$zero,0x3f0' in the jal's DELAY SLOT, and a2 is provably
		   the first vararg because onu_debug_print builds its va_list at
		   `addiu $2,$sp,0x28'. gtc_bip_interval_set returns only {0,-1,-2}, so the
		   printed number can never be the return despite what the format says.
		   W237: 4 of the 5 sibling `ret=%d' sites pass `move $6,$2'; this constant
		   in that position is UNIQUE in all of .text. A __LINE__ slip is a
		   hypothesis, NOT a conclusion — reproduce the constant, do not "fix" it.
		   ⚠ Level 1, so silent at the stock debug level. */
		ONU_DEBUG_WRN("GTC BIP interval set, ret=%d", 1008);
		ret = GTC_STATUS_VALUE_RANGE_WARN;
	}

	/*@ ⛔ REMOVED (patch 680, divergence D61): 4.5.0 wrote GTC_RTIME_3 here from a
	   `param->onu_response_time` field that DOES NOT EXIST on the 7.5.1 wire. The
	   oracle's gtc_cfg_set@0x3d6e8 does not touch this register at all — every one of
	   its 12 input-field reads is individually accounted for (ABI_DRIFT_COMPLETION.md
	   §D61), leaving no slot the value could arrive in.
	   THE DELETION IS SUFFICIENT, NOT JUST CORRECT:
	     1. gtc_ll_init() programs this register (drv_onu_ll_gtc.c, 0xA2) and is the only
	        writer, matching the oracle, which writes it only from gtc_ll_init @0x56a10.
	     2. ⚠ CORRECTED BY PATCH 690 — patch 680 justified this with "the live unit's
	        onu_response_time = 34991 ns / 205.7613 = 170.06, i.e. MRT = 0xAA, exactly what
	        our init writes." THAT WAS NUMEROLOGY AND IS RETRACTED: onu_response_time is not
	        a scaled read of one register (gtc_onu_resp_time_ds_bit_get @0x56b48 combines
	        rtime_3, rtime_2&3, start_offset, dsdelstat&0x1f and three mod_optic delay
	        imports), and the agreement with the value already in our tree is exactly what
	        made the error feel confirmed. Reading the register settled it:
	        `onu onurg 32 0xBDC00108` on the live stock unit -> 0xA2. Our init said 0xAA and
	        was ALSO wrong; 690 fixes it to 0xA2.
	     3. So on the clone the ONLY effect of this line was DESTRUCTIVE: init set its value,
	        then our files/etc/init.d/onu.sh ran `onu gtccs ...` whose CLI wrapper
	        hardcoded onu_response_time = 0, and this store overwrote 0xAA with ZERO on
	        every single boot. The ONU minimum response time governs upstream burst
	        alignment, so a 0 here is load-bearing the moment fiber is attached.
	   ⇒ Do not re-add a write here, and do not "helpfully" add one to gtc_init either:
	      the init write already exists and matches stock. */

	memcpy(&p_dev->ploam_ctx->password[0],
	       &param->password[0], PLOAM_FIELD_PASSWORD_LEN);

	p_dev->ploam_ctx->sf_threshold = param->sf_threshold;
	p_dev->ploam_ctx->sd_threshold = param->sd_threshold;

	gtc_threshold_set(param->sf_threshold, param->sd_threshold);

	gtc_rogue_set(param->rogue_msg_id_upstream_reset,
		      param->rogue_msg_repeat_upstream_reset,
		      param->rogue_msg_id_device_reset,
		      param->rogue_msg_repeat_device_reset,
		      param->rogue_msg_enable);

	p_dev->ploam_ctx->ploam_timeout_1 = param->ploam_timeout_1;
	p_dev->ploam_ctx->ploam_timeout_2 = param->ploam_timeout_2;

	p_dev->ploam_ctx->emergency_stop_state = param->emergency_stop_state;

	/*@ #FAITHFUL patch 690: was parsed and DROPPED (only a \todo comment existed).
	   Oracle gtc_cfg_set+0x154: `sw $3,0x730($4)` with $4 = ctx. */
	p_dev->ploam_ctx->serial_number_request_threshold =
		param->serial_number_request_threshold;

	return ONU_STATUS_OK;
}

/*@* The gtc_cfg_get function is used to read back the basic configuration of
    the GTC hardware module.
*/
/*  \remark gtc_cfg_get hardware programming details:
    See gtc_cfg_set.
*/
enum onu_errorcode gtc_cfg_get(struct onu_device *p_dev, struct gtc_cfg *param)
{
	memset(param, 0, sizeof(struct gtc_cfg));

	/*@ 7.5.1 gtc_cfg_get returns NO response time (D61) — the value now lives in
	   gtc_status.onu_response_time. Patch 990 (#149) also made gtc_ll_cfg_get ONE-argument
	   to match the oracle @0x575e8, so the throwaway `rtime_unused` local that used to
	   absorb its second output is gone with it. */
	gtc_ll_cfg_get(&param->bip_error_interval);

	param->sf_threshold = p_dev->ploam_ctx->sf_threshold;
	param->sd_threshold = p_dev->ploam_ctx->sd_threshold;

	memcpy(&param->password[0], &p_dev->ploam_ctx->password[0], 10);

	gtc_rogue_get(&param->rogue_msg_id_upstream_reset,
		      &param->rogue_msg_repeat_upstream_reset,
		      &param->rogue_msg_id_device_reset,
		      &param->rogue_msg_repeat_device_reset,
		      &param->rogue_msg_enable);

	param->ploam_timeout_1 = p_dev->ploam_ctx->ploam_timeout_1;
	param->ploam_timeout_2 = p_dev->ploam_ctx->ploam_timeout_2;

	param->emergency_stop_state = p_dev->ploam_ctx->emergency_stop_state;

	/*@ #FAITHFUL patch 690: oracle gtc_cfg_get @0x3d9a8 reads ctx+0x730 back to wire +0x0c. */
	param->serial_number_request_threshold =
		p_dev->ploam_ctx->serial_number_request_threshold;

	return ONU_STATUS_OK;
}

/** The gtc_us_header_cfg_get function reads back the header pattern that is
    used for upstream data transmission.
*/
enum onu_errorcode gtc_us_header_cfg_get(struct onu_device *p_dev,
					 struct gtc_us_header_cfg *param)
{
	uint32_t *data = (uint32_t *)&param->us_pattern[0];
	(void)p_dev;

	memset(param, 0, sizeof(struct gtc_us_header_cfg));

	/* Read the actual length of the header
	   us_header_len = GTC_USHL.LEN (in number of bytes) */
	param->us_header_len = gtc_ll_us_header_cfg_get(data);

	return ONU_STATUS_OK;
}

void gtc_total_berr_update(struct onu_control *ctrl)
{
	ctrl->gtc_total_berr += (uint64_t)gtc_bip_value_get();
}

	/*@ #FAITHFUL-PORT: oracle gtc_total_berr_get @0x3e8e4, 20 B.
	   a0 is the onu_control* itself: `lui $2,0x1; addu $4,$4,$2` then
	   `lw $3,-0x2a4($4)` @0x3e8ec + `lw $2,-0x2a8($4)` @0x3e8f4 (in the jr
	   delay slot) = one uint64 at ctrl+0xFD58 ($2 high, $3 low). Ours is the
	   same shape at ctrl+0x17AA8/0x17AAC - our onu_control layout, same field.
	   SOFTWARE accumulator of GTC_BERRCNT (gtc+0x07C), written only by
	   gtc_total_berr_update (oracle @0x3e890: jal gtc_bip_value_get, 64-bit add,
	   store back @0x3e8c4/0x3e8c8). No register is read here. */
uint64_t gtc_total_berr_get(struct onu_control *ctrl)
{
	return ctrl->gtc_total_berr;
}

#define GTC_COUNTER_UPDATE(name, val) \
	onu_counter_value_update( \
		&ctrl->gtc_counter[k][ONU_COUNTER_ACC].name, \
		ctrl->gtc_counter[0][ONU_COUNTER_THRESHOLD].name, \
		&ctrl->gtc_counter[1][ONU_COUNTER_THRESHOLD].name, \
		&ctrl->gtc_counter[k][ONU_COUNTER_SHADOW].name, \
		val)

/** Hardware Programming Details
   Read the counter values from the following hardware registers and add the
   difference since the last read to the counter variables:

   All HW counters are of wrap-around type, this must be taken into account
   when adding up. Check GTC_DSCNTRSTAT to find out if a counter overflow has
   happened. Report an error, if the range of a counter has been exceeded
   (counter overflow).

   \remarks There are some GEM-port related counters that are not provided by
            the GTC hardware module.
            These counters are accessed by the gpe_gem_counter_get function.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_counter_update @0x3eb24, 2044 B. Signature is
	   (ctrl, [pad], uint64 reset_mask in a2/a3, bool curr = `lbu $2,0x113($sp)`
	   @0x3eb28, bool one_second_tick = `lbu $fp,0x117($sp)` @0x3eb64,
	   void *data = `lw $2,0x118($sp)` @0x3f25c).  k*0x1F8 is built as
	   512k-8k (`sll $21,$22,3` / `sll $22,$22,9` / `subu $19,$22,$21`
	   @0x3ebd0..0x3ebdc) off current_counter (`lbu $22,-0x180c($20)`, i.e.
	   ctrl+0xE7F4); ACC=ctrl+0xE400+k*0x1F8, SHADOW=+0xE550+k*0x1F8,
	   THRESHOLD=+0xE4A8 (no k), TCA=+0xE6A0 (no k). TCA event is
	   `event_add(ctrl,5,NULL,0)` @0x3f250; returns literal 1 on TCA
	   (`addiu $19,$zero,1` @0x3f258 -> `move $2,$19` @0x3f2f0), else 0.
	   ✅ #151 DIVERGENCE 1 (fec_seconds, wire index 9) — FIXED BELOW. The oracle
	   makes 20 onu_counter_value_update calls, we made 19; the 20th is the
	   fec_seconds slot. Counted mechanically in the oracle: exactly 20
	   R_MIPS_26 relocations against onu_counter_value_update, and the ACC
	   `ori` immediates are 0xE400,08,10,18,20,28,30,38,40,**48**,68,78,90,80,
	   88,58,50,60,98,A0 — i.e. slots 0-9,13,15,18,16,17,11,10,12,19,20. Our
	   19 were that same sequence with slot 9 deleted and in the same order,
	   which is what makes "only the fec slot is missing" a measurement rather
	   than an inference.
	   🔴 THE TRAP: slot 9's ACC pointer is the ONLY one of the 20 not emitted
	   as `ori $4,$zero,0xe4xx` — it is `ori $8,$zero,0xe448` @0x3EF18 with the
	   final `addu $4,$16,$2` in the jal DELAY SLOT @0x3EF30. A grep for the
	   common shape finds 19 and misses exactly the one we lacked.
	   ⚠ Slot 14 (rx_gem_bytes_total, ACC 0xE470) is updated by NEITHER the
	   oracle nor us — 20 calls for 21 slots. Reproduced deliberately.
	   ⚠ Slots 2 and 15 both consume gem_herr_2 (oracle sp+0xc4, the 2nd
	   gtc_cnt_get out-param). Also an oracle quirk we already match.
	   ✅ #151 DIVERGENCE 2 (reset loop) — FIXED BELOW. The oracle runs the
	   21-slot reset_mask loop on BOTH paths: the !curr entry @0x3EE8C ends
	   `j 0x3f25c` and both arms of the data test fall into the loop head
	   @0x3F294, whose only exit is the epilogue @0x3F2EC. Ours gated it with
	   `if (curr)`, so reset_mask was silently ignored whenever curr==0. */
enum onu_errorcode gtc_counter_update(	struct onu_control *ctrl,
					const uint64_t reset_mask,
					const bool curr,
					const bool fec_tick,
					void *data)
{
	int ret = 0;
	struct gpe_cnt_octrlg_val octrlg_counter;
	struct gpe_cnt_ictrlg_val ictrlg_counter;
	uint64_t *dest, *tca;
	uint8_t i, k;
	uint32_t gem_herr_1, gem_herr_2, gem_bwmcerr, gem_bwmuerr,
		 gtc_frcbcnt, gtc_fcerrcnt, gtc_fuerrcnt, gtc_frcnt, gem_rxfcnt,
		 alloc_total, alloc_lost;

	if (curr)
		k = ctrl->current_counter ? 1 : 0;
	else
		k = ctrl->current_counter ? 0 : 1;

	if (curr) {
		octrlg_counter_get(&octrlg_counter);
		ictrlg_counter_get(&ictrlg_counter);

		gtc_cnt_get(&gem_herr_1,
			    &gem_herr_2,
			    &gem_bwmcerr,
			    &gem_bwmuerr,
			    &gtc_frcbcnt,
			    &gtc_fcerrcnt,
			    &gtc_fuerrcnt,
			    &gtc_frcnt,
			    &gem_rxfcnt,
			    &alloc_total,
			    &alloc_lost);

		ret |= GTC_COUNTER_UPDATE(bip, gtc_total_berr_get(ctrl));
		ret |= GTC_COUNTER_UPDATE(hec_error_corr, gem_herr_1);
		ret |= GTC_COUNTER_UPDATE(hec_error_uncorr, gem_herr_2);
		ret |= GTC_COUNTER_UPDATE(bwmap_error_corr, gem_bwmcerr);
		ret |= GTC_COUNTER_UPDATE(bwmap_error_uncorr, gem_bwmuerr);
		ret |= GTC_COUNTER_UPDATE(fec_error_corr, gtc_frcbcnt);
		ret |= GTC_COUNTER_UPDATE(fec_words_corr, gtc_fcerrcnt);
		ret |= GTC_COUNTER_UPDATE(fec_words_uncorr, gtc_fuerrcnt);
		ret |= GTC_COUNTER_UPDATE(fec_words_total, gtc_frcnt);

		/*@ #151 THE 20th CALL — slot 9 `fec_seconds`, "seconds during which
		   FEC corrected or failed to correct anything". ORACLE @0x3EEB4..
		   0x3EF6C, gated by `bnez $fp,0x3eeb4` @0x3EE7C.
		   ⚠ The gate's DELAY SLOT `sw $19,0xd0($sp)` @0x3EE80 is
		   UNCONDITIONAL: it spills the running `ret` so BOTH arms can reach
		   it (the skip arm re-derives k_off in its own delay slot @0x3EE88).
		   Nothing semantic — but it is the instruction that makes the two
		   arms look asymmetric, and it was flagged as the decode's
		   highest-risk reading, so it is re-checked here at application
		   time and confirmed from the raw opcode `af b3 00 d0`.
		   THE DEDUPE: update iff either raw FEC codeword counter moved since
		   the last tick. `bne $3,$2,0x3eed4` @0x3EEBC (raw 14 62 00 05, op
		   0x05 = BNE => DIFFER means GO) and `beq $5,$2,0x3ef48` @0x3EECC
		   (raw 10 a2 00 1e, op 0x04 = BEQ => SAME means SKIP) — a
		   short-circuit OR, both senses read off the opcode bits and not the
		   mnemonic. The two compared values are gtc_cnt_get out-params 6 and
		   7 (oracle sp+0xb4 / sp+0xb0), i.e. exactly the raw values that feed
		   slots 6 and 7 (verified: slot 6 @0x3EDB0 `lw $3,0xb4($sp)`, slot 7
		   @0x3EE0C `lw $3,0xb0($sp)`).
		   THE VALUE is a full 64-bit shadow+1 (`addiu $3,$4,1` @0x3EF08 with
		   an explicit `sltu`/`addu` carry @0x3EF10/0x3EF1C), and the same
		   address is also passed as the `shadow` argument — so each qualifying
		   tick advances the accumulator by exactly one second. */
		if (fec_tick) {
			if (ctrl->gtc_fec_corr_prev != gtc_fcerrcnt ||
			    ctrl->gtc_fec_uncorr_prev != gtc_fuerrcnt) {
				ret |= GTC_COUNTER_UPDATE(fec_seconds,
					ctrl->gtc_counter[k][ONU_COUNTER_SHADOW]
						.fec_seconds + 1);
			}
			/*@ Refresh + mirror run on BOTH arms: the skip edge @0x3EECC
			   lands on 0x3EF48, and on that path $3/$5 still hold the
			   OLD values which are equal to the fresh ones, so the two
			   stores are value-preserving no-ops. Writing them
			   unconditionally is therefore byte-faithful and avoids
			   duplicating the stores. */
			ctrl->gtc_fec_corr_prev = gtc_fcerrcnt;	  /*@ @0x3EF58 */
			ctrl->gtc_fec_uncorr_prev = gtc_fuerrcnt; /*@ @0x3EF5C */
			/*@ @0x3EF64 `lw $3,-0x1bb4($4)` reads ACC[k].fec_seconds'
			   LOW word (the load IS k-scaled), @0x3EF68 stores it to
			   CNT_CTX+0xE814. A u64->u32 truncation is the same value on
			   any endianness. */
			ctrl->gtc_fec_seconds_mirror = (uint32_t)
				ctrl->gtc_counter[k][ONU_COUNTER_ACC].fec_seconds;
		}

		ret |= GTC_COUNTER_UPDATE(rx_gem_frames_total, gem_rxfcnt);
		ret |= GTC_COUNTER_UPDATE(rx_gem_frames_dropped, gem_herr_2);
		ret |= GTC_COUNTER_UPDATE(rx_oversized_frames,
					  ictrlg_counter.rx_oversized_frames);
		ret |= GTC_COUNTER_UPDATE(omci_drop, ictrlg_counter.omci_drop);
		ret |= GTC_COUNTER_UPDATE(drop, ictrlg_counter.drop);
		ret |= GTC_COUNTER_UPDATE(tx_gem_bytes_total,
					  octrlg_counter.tx_gem_bytes_total);
		ret |= GTC_COUNTER_UPDATE(tx_gem_frames_total,
					  octrlg_counter.tx_gem_frames_total);
		ret |= GTC_COUNTER_UPDATE(tx_gem_idle_frames_total,
					  octrlg_counter.
						      tx_gem_idle_frames_total);
		ret |= GTC_COUNTER_UPDATE(allocations_total, alloc_total);
		ret |= GTC_COUNTER_UPDATE(allocations_lost, alloc_lost);
		if (ret)
			event_add(ctrl, ONU_EVENT_GTC_TCA, NULL, 0);
	}

	if (data)
		memcpy(data, &ctrl->gtc_counter[k][ONU_COUNTER_ACC],
		       sizeof(struct gtc_cnt_value));

	/*@ #151 DIVERGENCE 2 FIXED: NO `if (curr)` here. ORACLE: the !curr entry
	   @0x3EE8C computes the complement bank, sets $23 = ctrl+0xE6A0 and
	   `j 0x3f25c` @0x3EEAC — straight into the data test, both arms of which
	   fall through to the loop head @0x3F294 whose only exit is the epilogue
	   @0x3F2EC. So a reset_mask passed with curr==0 DOES clear the previous
	   interval in stock and used to be silently dropped by us.
	   The loop is 21 slots (`addiu $7,$zero,0x15` @0x3F29C) over the 64-bit
	   mask (`srlv`/`sllv` pair @0x3F2A4/0x3F2A8 with the `movn $3,$4,$5`
	   high-half select @0x3F2B8, inert for i<21), zeroing ACC[k][i] and
	   TCA[i] as two 32-bit stores each @0x3F2D0..0x3F2DC. */
	dest = (uint64_t *) &ctrl->gtc_counter[k][ONU_COUNTER_ACC];
	tca = (uint64_t *) &ctrl->gtc_counter[1][ONU_COUNTER_THRESHOLD];
	for (i = 0; i < sizeof(struct gtc_cnt_value) / sizeof(uint64_t); i++) {
		if (reset_mask & (1ULL << i)) {
			dest[i] = 0;
			tca[i] = 0;
		}
	}

	return ret ? ONU_STATUS_TCA : ONU_STATUS_OK;
}

/** The GTC_ThresholdSet function writes the counter thresholds that are related
    to the GPON TC layer.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_counter_threshold_set @0x3dc5c, 56 B.
	   onu_locked_memcpy(lock=ctrl+0xE800, dst=ctrl+0xE6A0, src=param, 0xA8) -
	   `ori $4,0xe800` @0x3dc6c, `ori $5,0xe6a0` @0x3dc70, `move $6,$5` @0x3dc68,
	   len in the jal delay slot `addiu $7,$zero,0xa8` @0x3dc80; returns 0.
	   Arg order proven from onu_locked_memcpy @0x211c4: _onu_lock_get(a0) then
	   memcpy($19=a1 dst, $18=a2 src, $17=a3 len) @0x211f8..0x21204.
	   ⚠ ORACLE QUIRK, reproduced deliberately: 0xE6A0 is gtc_counter[1]
	   [THRESHOLD] = the TCA LATCH (gtc_tca_get's source), NOT the 0xE4A8
	   threshold that gtc_counter_update tests - and onu_counter_value_update
	   skips latching while *tca != 0 (`lw $3,0x0($9)`/`bnez` @0x20c90..0x20c9c),
	   so a non-zero write here disables GTC TCAs. Ours: same 0xE6A0, same 0xA8,
	   lock = ctrl+0x17088 (our cnt_lock, the object our own
	   onu_interval_counter_update passes to _onu_lock_get, as the oracle passes
	   ctrl+0xE800 @0x20758). */
enum onu_errorcode gtc_counter_threshold_set(struct onu_device *p_dev,
					     const struct gtc_cnt_value *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	onu_locked_memcpy(&ctrl->cnt_lock,
			  &ctrl->gtc_counter[1][ONU_COUNTER_THRESHOLD], param,
			  sizeof(struct gtc_cnt_value));

	return ONU_STATUS_OK;
}

/** The GTC_ThresholdGet function read back the counter thresholds that are
    related to the GPON TC layer.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_counter_threshold_get @0x3d508, 48 B.
	   ctrl = *(p_dev+0x2d94) @0x3d510, then plain `memcpy(param, ctrl+0xE4A8,
	   0xA8)` - a1 is set in the jal delay slot (`addu $5,$2,$5` @0x3d524),
	   size `addiu $6,$zero,0xa8` @0x3d51c - and `move $2,$zero` return.
	   0xE4A8 = gtc_counter[0][THRESHOLD], the SAME words gtc_counter_update
	   loads as its trigger (`lw $6,-0x1b58($20)` @0x3ebf0, no k*0x1F8 term).
	   NOTE: the oracle takes NO lock here (set/tca_get do); ours matches, and
	   its 132 B are the same 168-byte copy inlined as lwl/lwr. */
enum onu_errorcode gtc_counter_threshold_get(struct onu_device *p_dev,
					     struct gtc_cnt_value *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(param, &ctrl->gtc_counter[0][ONU_COUNTER_THRESHOLD],
	       sizeof(struct gtc_cnt_value));

	return ONU_STATUS_OK;
}

/** The GTC_ThresholdGet function read back the counter thresholds that are
    related to the GPON TC layer.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_tca_get @0x3dc94, 52 B.
	   onu_locked_memcpy(lock=ctrl+0xE800, dst=param (a1 untouched),
	   src=ctrl+0xE6A0, 0xA8): `ori $6,0xe6a0` @0x3dca0 + `addu $6,$2,$6`
	   @0x3dcac, len in the jal delay slot `addiu $7,$zero,0xa8` @0x3dcb4;
	   `move $2,$zero` return. 0xE6A0 = gtc_counter[1][THRESHOLD] = the TCA
	   LATCH (onu_counter_value_update's arg5 write @0x20ca4), NOT raw HW and
	   NOT the 0xE4A8 threshold table. Ours: same offset/length, lock at
	   ctrl+0x17088. */
enum onu_errorcode gtc_tca_get(struct onu_device *p_dev,
			       struct gtc_cnt_value *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	onu_locked_memcpy(&ctrl->cnt_lock,
			  param, &ctrl->gtc_counter[1][ONU_COUNTER_THRESHOLD],
			  sizeof(struct gtc_cnt_value));

	return ONU_STATUS_OK;
}

/** The gtc_counter_get function read back the counter set that is related to
    the GPON TC layer.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_counter_get @0x3dd18, 124 B.
	   ACCUMULATED shadow, not raw HW: onu_interval_counter_update(ctrl, index=0
	   (`move $5,$zero` in the jal delay slot @0x3dd68), GTC_COUNTER=8 @0x3dd58,
	   [sp+0x10]=0 / [sp+0x14]=in[0] = uint64 reset_mask, [sp+0x18]=curr =
	   `sltu $3,$zero,in[1]` @0x3dd40, [sp+0x1c]=0, [sp+0x20]=out+8 `addiu
	   $5,$6,0x8` @0x3dd44), then `memmove(out, in, 8)` @0x3dd74 (a0=$17=out,
	   a1=$16=in set @0x3dd6c/0x3dd70, len 8 in the delay slot @0x3dd78);
	   `move $2,$zero`. 8 + 168 = 176 = FIO_GTC_COUNTER_GET size_out
	   (0xc0b0030e) => every declared byte is written, no stale io_buf.
	   Ours matches, with the 8-byte echo inlined as lwl/lwr+swl/swr (the whole
	   124->136 B delta).
	   ✅ #151: our onu_interval_counter_update now takes the oracle's full 9
	   args, so `data` is at [sp+0x20] and the fec_tick 0 is at [sp+0x1c] —
	   matching @0x3DD5C exactly. Field index 9 `fec_seconds` is accumulated. */
enum onu_errorcode gtc_counter_get(struct onu_device *p_dev,
				   const struct gtc_cnt_interval *in,
				   struct gtc_counters *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	onu_interval_counter_update(ctrl, 0, GTC_COUNTER,
				    (uint64_t)in->reset_mask, in->curr,
				    false,	/*@ fec_tick: ORACLE `sw $zero,0x1c($sp)` @0x3DD60 */
				    &out->val);

	memcpy(&out->interval, in, sizeof(struct gtc_cnt_interval));

	return ONU_STATUS_OK;
}

/** The gtc_counter_reset function is used to reset the GTC counters to 0.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_counter_reset @0x3dcc8, 80 B.
	   Unaligned 8-byte input read (`lwl/lwr` @0x3dcd0..0x3dce0), then
	   onu_interval_counter_update(a0=ctrl=*(p_dev+0x2d94), a1=0 in the jal
	   delay slot @0x3dd04, a2=GTC_COUNTER=8 `addiu $6,$zero,0x8` @0x3dce4,
	   a3=unused u64-alignment pad, [sp+0x10]=0 = reset_mask HIGH word,
	   [sp+0x14]=param[0] = reset_mask low, [sp+0x18]=`sltu $3,$zero,param[1]`
	   = curr, [sp+0x1c]=0, [sp+0x20]=0 = data NULL); returns `move $2,$zero`.
	   GTC_COUNTER==8 is proven from the oracle's own jump table
	   (.rodata+0x18510[8] -> 0x2093c = the gtc_counter_update case).
	   ✅ #151 BOTH HALVES OF THE OLD DIVERGENCE NOTE ARE NOW CLOSED: the
	   9-argument arity is restored (its [sp+0x1c] is the fec_seconds tick,
	   0 here per `sw $zero,0x1c($sp)` @0x3DCF8, and data moves to [sp+0x20]),
	   and gtc_counter_update no longer gates its reset loop on curr — so this
	   ioctl with curr==0 resets the previous interval instead of nothing. */
enum onu_errorcode gtc_counter_reset(struct onu_device *p_dev,
				     const struct gtc_cnt_interval *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	onu_interval_counter_update(ctrl, 0, GTC_COUNTER,
				    (uint64_t)param->reset_mask, param->curr,
				    false,	/*@ fec_tick: ORACLE @0x3DCF8 */
				    NULL);

	return ONU_STATUS_OK;
}

/** The gtc_status_get function provides a summary of status information that
    is available for the GPON TC layer hardware.
*/
enum onu_errorcode gtc_status_get(struct onu_device *p_dev,
				  struct gtc_status *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct ploam_context *ploam_ctx =
	    (struct ploam_context *)&ctrl->ploam_ctx;

	/*@ 🔴 KERNEL-POINTER LEAK FIX (patch 700). gtc_status_get was the ONLY getter in this
	   file without an entry memset — gtc_cfg_get, gtc_us_header_cfg_get and
	   gtc_alarm_get all have one, and the oracle's gtc_cfg_get memsets its 58 bytes
	   explicitly (`addiu $6,$zero,0x3a` @0x3d8e0). struct gtc_status was widened to the
	   oracle's 44-byte size_out by D65a, which added onu_response_time (+36) and
	   start_offset_enable (+40); gtc_ll_status_get does not write the latter, and at patch
	   700 nothing else did either (it is filled below since patch 730).
	   ⚠ PATCH 690 IS WHAT MADE THIS EXPLOITABLE: it added start_offset_enable to
	   cli_gtc_status_get's output, so an unwritten stack word started reaching userspace.
	   MEASURED on r54: `onu gtcsg` printed start_offset_enable=3227246600 = 0xC05BE008, a
	   kernel-space (kseg2/vmalloc) address. Zeroing the payload closed it.
	   ⇒ Do not remove this memset to "match the oracle": it is what guarantees that any field
	   no writer below fills reads 0, and printing uninitialised kernel stack is not a
	   faithfulness win. */
	memset(param, 0, sizeof(struct gtc_status));

	gtc_ll_status_get(param);

	/*@ ⭐ NOW GENUINELY POPULATED (patch 730). The oracle reads this field from
	   ploam_ctx+0x6EA (== onu_control+0xF08A) at 0x3DDCC — which is precisely how 0x6EA was
	   IDENTIFIED as the adaptive start-offset latch. Until 730, nothing in our tree wrote it,
	   which is exactly why patch 700 had to add the memset above: printing an unwritten
	   struct field leaked a kernel pointer to userspace (0xC05BE008, measured on r54).
	   ⚠ The memset STAYS — it is what keeps every OTHER still-unpopulated field reading 0. */
	param->start_offset_enable = ploam_ctx->start_offset_enable;

	/* Physical Equipment Error (PEE) received from OLT through PLOAMd */
	param->ds_physical_equipment_error = ploam_ctx->ds_pee;

	return ONU_STATUS_OK;
}

/** The gtc_alarm_get function provides a summary of alarm information that
    is available for the GPON TC layer hardware.
*/
enum onu_errorcode gtc_alarm_get(struct onu_device *p_dev,
				 struct gtc_alarm *param)
{
	uint32_t dsstat, dsistat, usistat, alarm;
	/*@ #FAITHFUL-PORT (#152): the oracle reaches ploam_ctx from p_dev here
	   too — `lw $2,0x2d84($17)` @0x3df0c, then `lw $2,0x734($2)`. */
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;

	gtc_ll_alarm_get(&dsstat, &dsistat, NULL, &usistat);

	memset(param, 0, sizeof(struct gtc_alarm));

	param->sig_fail = (dsstat & GTC_DSSTAT_1_SF) ? true : false;
	param->sig_degrade = (dsstat & GTC_DSSTAT_1_SD) ? true : false;
	param->loss_of_signal = (dsstat & GTC_DSSTAT_1_DLOS) ? true : false;
	param->loss_of_gtc_frame =
	    (dsstat & GTC_DSSTAT_1_STATE_MASK) == 0 ? true : false;
	param->loss_of_gtc_superframe =
	    (dsstat & GTC_DSSTAT_1_SFSTATE_MASK) == 0 ? true : false;
	param->ploam_rx_error = (dsstat & GTC_DSSTAT_1_RXCRCE) ? true : false;
	param->ploam_rx_buffer_error =
	    (dsstat & GTC_DSSTAT_1_RXOFL) ? true : false;
	param->plen_warning =
	    (dsstat & GTC_DSSTAT_1_PLSTAT_MASK) == GTC_DSSTAT_1_PLSTAT_WARN ?
	    true : false;
	param->plen_error =
	    (dsstat & GTC_DSSTAT_1_PLSTAT_MASK) == GTC_DSSTAT_1_PLSTAT_ERR ?
	    true : false;

	/** \todo check for register to indicate upstream counter
	    overflow indication in GPE */
	param->counter_overflow =
			(dsistat & GTC_DSISTAT_1_CNTOFL) ? true : false;
	param->loss_of_gem_frame =
			(dsistat & GTC_DSISTAT_1_GEMLOF) ? true : false;
	param->gem_frame_starvation =
			(dsistat & GTC_DSISTAT_1_GEMSTV) ? true : false;
	/* clear GTC DS interrupt status register */
	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39 (W653 §2.2): count what each of gtcag's three acks clears */
	gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_DSISTAT, dsistat & (GTC_DSISTAT_1_CNTOFL |
								  GTC_DSISTAT_1_GEMLOF |
								  GTC_DSISTAT_1_GEMSTV));
	gtc_ll_dsistat_set(dsistat & (GTC_DSISTAT_1_CNTOFL |
				      GTC_DSISTAT_1_GEMLOF |
				      GTC_DSISTAT_1_GEMSTV));

	param->ploam_tx_buffer_error =
	    (usistat & GTC_USISTAT_TXOFL) ? true : false;

	/* clear GTC US interrupt status register */
	gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_USISTAT, usistat & GTC_USISTAT_TXOFL);	/* B39 */
	gtc_ll_usistat_set(usistat & GTC_USISTAT_TXOFL);

	/* Get GTC BW-Map Interrupt Status Register */
	param->loss_of_allocation = gtc_ll_bwmstat_get();
	/** \note  we either use the bwm trace (with interrupt cleraring
	the bits) or we just observe the alarm status by calling this
	function
	*/
	/* ... and clear it */
	gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_BWMSTAT, param->loss_of_allocation);	/* B39 */
	gtc_ll_bwmstat_set(param->loss_of_allocation);

	/*@ #FAITHFUL-PORT (#152, patch 991): THE FIVE SOFTWARE PLOAM ALARMS.

	   The oracle reads ploam_ctx+0x734 @0x3df10 and `ext`racts one bit each
	   into the output — @0x3df14 bit 9, @0x3df20 bit 8, @0x3df2c bit 10,
	   @0x3df38 bit 7, @0x3df44 bit 6, landing at param+0x40/0x44/0x48/
	   0x4c/0x50 respectively.

	   ⚠ These five fields already existed in `struct gtc_alarm` (added for
	   wire-size parity, with the oracle bit numbers in their comments) but
	   had ZERO writers anywhere in our tree, so all five reported 0
	   unconditionally — `onu gtcag` could never show a PLOAM alarm. The
	   producers live in ploam_fsm and the O4/O5/O6 handlers; the msg_id
	   range check added by this patch is one of them (ploam_mem). */
	/*@ ONE load of the alarm word, as 7.5.1 (`lw $2,0x734($2)` @0x3df10 feeds all five `ext`s). */
	alarm = READ_ONCE(ploam_ctx->alarm);
	param->ploam_dis  = (alarm & PLOAM_ALARM_DIS)  ? 1 : 0;
	param->ploam_dact = (alarm & PLOAM_ALARM_DACT) ? 1 : 0;
	param->ploam_mis  = (alarm & PLOAM_ALARM_MIS)  ? 1 : 0;
	param->ploam_mem  = (alarm & PLOAM_ALARM_MEM)  ? 1 : 0;
	param->ploam_suf  = (alarm & PLOAM_ALARM_SUF)  ? 1 : 0;

	/*@ this flag is set if any of the below flags is set

	   🔴 BUG FIX (#152): both arms of this if/else assigned `true`, so the
	   summary flag reported an alarm on every single call — a permanently
	   stuck top-level alarm indication. The oracle really does branch:
	   `beqz $2` @0x3e008 selects between storing 1 (@0x3e010) and storing
	   0 (@0x3e01c).
	   #FAITHFUL-PORT(473 alarm summary) — 999zzzzzzzzz879, W581 / V2 §1: THE SUMMARY ALSO ORs THE FIVE
	   SOFTWARE PLOAM ALARMS. The chain re-LOADS the 14 hardware words param+0x04..0x3c (0x38,
	   physical_equipment_error, has no writer and is in neither build's chain) @0x3df50-0x3dfec, and
	   then keeps going in registers: `or $6,$7,$6` @0x3dff4, `or $5,$6,$5` @0x3dff8, `or $4,$5,$4`
	   @0x3dffc, `or $3,$4,$3` @0x3e000, `or $2,$3,$2` @0x3e004 — $6..$2 still hold the five `ext`
	   results of @0x3df14-0x3df44 (nothing writes them in the straight-line block between). The
	   previous comment here read the chain's last MEMORY load as its end and told the reader not to
	   add these five; that was wrong, so a PLOAM alarm (DIS/DACT/MIS/MEM/SUF) alone left alarm = 0. */
	if (param->sig_fail | param->sig_degrade | param->loss_of_signal |
	    param->loss_of_gtc_frame | param->loss_of_gtc_superframe |
	    param->ploam_rx_error | param->ploam_rx_buffer_error |
	    param->plen_warning | param->plen_error | param->counter_overflow |
	    param->loss_of_gem_frame | param->gem_frame_starvation |
	    param->ploam_tx_buffer_error | param->loss_of_allocation |
	    param->ploam_dis | param->ploam_dact | param->ploam_mis |
	    param->ploam_mem | param->ploam_suf) {
		param->alarm = true;
	} else {
		param->alarm = false;
	}

	return ONU_STATUS_OK;
}

/*@* The gtc_ranging_get function is used to read back the equalization delay
    values that are negotiated between OLT and ONU during ONU startup.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_ranging_get @0x3e03c, 84 B (ours 84 B, instruction-for-instruction).
	   Four ll_gtc leaves scattered into the 16-B payload in 7.5.1 wire order: ranged_delay_enable@+0x0
	   (swl @0x3e074), random_delay@+0x4 (@0x3e050), preassigned_delay@+0x8 (@0x3e05c),
	   ranged_delay@+0xc (@0x3e068). The oracle captures param with `move $16,$5` in the DELAY SLOT of
	   the first jal (0x3e04c). All 4 leaves read GTC_RTIME_1 (gtc+0x100) / RTIME_2 (gtc+0x104) — never
	   the clear-on-read 0x10c/0x110. 16 of 16 size_out bytes written; no io_buf leak. Returns 0. */
enum onu_errorcode gtc_ranging_get(struct onu_device *p_dev,
				   struct gtc_ranging_val *param)
{
	(void)p_dev;

	param->random_delay = gtc_random_delay_get();
	param->preassigned_delay = gtc_preassigned_delay_get();
	param->ranged_delay = gtc_ranged_delay_get();
	param->ranged_delay_enable = gtc_ranged_delay_is_enable();

	return ONU_STATUS_OK;
}

/** The gtc_dying_gasp_cfg_set function is used to define the contents of the
    "Dying Gasp" PLOAMu message that is automatically generated by hardware and
    to enable the hardware-controlled message generation.
*/
enum onu_errorcode gtc_dying_gasp_cfg_set(struct onu_device *p_dev,
					  const struct gtc_dgasp_msg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/*@ #FAITHFUL patch 690: the oracle validates the hysteresis FIRST and rejects the whole
	   call with the literal -5 if it is out of range. gtc_dying_gasp_cfg_set @0x3e590:
	   `sltiu $3,$3,0x4` / 0x3e594 `bnez` -> else onu_debug_print(... "param->dying_gasp_hyst >
	   ONU_GTC_DYING_GASP_HYST_0MV") and 0x3e5c8 `addiu $2,$zero,-0x5`.
	   ⇒ valid range is 0..3, and ONU_GTC_DYING_GASP_HYST_0MV == 3 is the largest enum member.
	   We had no check at all. */
	if (param->dying_gasp_hyst >= 4) {
		/*@ #FAITHFUL-PORT(999zzzzy2), W410 K-1: the oracle's level-2 line @0x3e59c-0x3e5bc
		   ("%s [%d] : %s", line 0x239) before the -5 @0x3e5c8. */
		ONU_DEBUG_ASSERT751("gtc_dying_gasp_cfg_set", 569, "param->dying_gasp_hyst > ONU_GTC_DYING_GASP_HYST_0MV");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ #FAITHFUL 999zzzi: the oracle's ORDER is message_set -> sysctl -> cache,
	   and the cache write is on the SUCCESS path only. gtc_dying_gasp_cfg_set
	   @0x3e5dc `jal gtc_dying_gasp_message_set`, 0x3e5e4 `bnez $2` -> return
	   -1 WITHOUT touching ctrl, 0x3e5f8 `jal ltq_sysctl_dgasp_cfg_set`, then
	   0x3e620..0x3e634 the 12-byte copy into ctrl+0xfd6c. We cached FIRST, so
	   a failed message_set left the cache updated and a later GET reported a
	   message the hardware never received. */
	if (gtc_dying_gasp_message_set(param) != 0)
		return ONU_STATUS_ERR;

	/*@ The hysteresis and the platform-side enable live in SYS1_INFRAC
	   (DGASPEN / DGASPHYS), not in any GTC register -- which is why hyst has
	   no GTC bit and why the range check above is `< 4` (a 2-bit field).
	   Exported by kernel patch 901-falcon-gpon-dgasp-cfg. */
	ltq_sysctl_dgasp_cfg_set(param->dying_gasp_enable,
				 param->dying_gasp_hyst);

	memcpy(&ctrl->dying_gasp_msg[0], &param->dying_gasp_msg[0], 12);

	return ONU_STATUS_OK;
}

/*@* The gtc_dying_gasp_cfg_get function is used to read back the "Dying Gasp"
    message configuration. It delivers the information, if the automatic mode is
    selected and the message contents.
*/
enum onu_errorcode gtc_dying_gasp_cfg_get(struct onu_device *p_dev,
					  struct gtc_dgasp_msg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/*@ #FAITHFUL 999zzzi -- gtc_dying_gasp_cfg_get@0x3e1ac, decoded:
	     0x3e1d4 `jal onu_register_read` on gtc+0x114 (GTC_USCON)
	     0x3e1d8 delay slot `sw $zero,0x10($sp)` -- the local is PRE-ZEROED
	     0x3e1e4 `jal ltq_sysctl_dgasp_cfg_get($4=&local, $5=&param->hyst)`
	     0x3e1e8 delay slot `move $18,$2` -- USCON saved BEFORE the call
	     0x3e1f0 `ext $18,$18,0xa,0x1`  -- bit 10 == GTC_USCON_EN_DG_EN
	     0x3e1f8 `movz $18,$zero,$2`    -- ANDed with the platform flag
	   So the reported enable is the platform DGASPEN **and** the GTC upstream
	   enable, and it is the extracted BIT (0/1), not a `bool` cast. hyst comes
	   straight out of the platform accessor's 2nd out-param; we used to report
	   a hardcoded 0. Kernel patch 901 exports both accessors.
	   ⚠ `param->dying_gasp_hyst` is a member of a __PACKED__ struct, so we do
	   NOT take its address (that trips -Waddress-of-packed-member); the local
	   copy is observably identical because 901's getter always writes it. */
	uint32_t uscon = gtc_r32(upstr_gtc_uscon);
	unsigned int dgasp_en = 0, dgasp_hyst = 0;

	ltq_sysctl_dgasp_cfg_get(&dgasp_en, &dgasp_hyst);

	param->dying_gasp_enable =
	    dgasp_en ? ((uscon & GTC_USCON_EN_DG_EN) ? 1 : 0) : 0;
	param->dying_gasp_hyst = dgasp_hyst;

	memcpy(&param->dying_gasp_msg[0], &ctrl->dying_gasp_msg[0], 12);

	return ONU_STATUS_OK;
}

/** The gtc_no_message_cfg_set function is used to define the contents of the
    "No Message" PLOAMu message that is automatically generated by hardware.
    By default, an all-zero message text is sent.
*/
enum onu_errorcode gtc_no_message_cfg_set(struct onu_device *p_dev,
					  const struct gtc_no_msg_msg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(&ctrl->no_msg, &param->no_msg[0], 12);

	/* unscrambled message option */
	if (param->no_msg_is_scrambled == false) {
		/* xor the message payload bytes with the scrambling pattern
		   (no change for byte 0 and 1). See ITU-T G.984.3,
		   chapter A4. */
		ctrl->no_msg[2] ^= 0xFE;
		ctrl->no_msg[3] ^= 0x04;
		ctrl->no_msg[4] ^= 0x18;
		ctrl->no_msg[5] ^= 0x51;
		ctrl->no_msg[6] ^= 0xE4;
		ctrl->no_msg[7] ^= 0x59;
		ctrl->no_msg[8] ^= 0xD4;
		ctrl->no_msg[9] ^= 0xFA;
		ctrl->no_msg[10] ^= 0x1C;
		ctrl->no_msg[11] ^= 0x49;
	}

	if (gtc_no_message_set((union ploam_up_msg *)&ctrl->no_msg[0]) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

/*@* The gtc_no_message_cfg_get function is used to read back the "No Message"
    message configuration.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_no_message_cfg_get @0x3d538, 92 B (ours 88 B; the 4 B is the oracle's
	   extra `addiu $2,$5,0x4` base @0x3d56c, not a missing store). No MMIO. One-byte scrambled flag at
	   ctrl+0xFD78 (`lbu $4,-0x288($3)`, $3=ctrl+0x10000, @0x3d544) widened into the u32 at param+0x0;
	   12-B No-Message shadow at ctrl+0xFD60 (`ori $3,$zero,0xfd60` @0x3d548) copied to param+0x4..0xf.
	   16 of 16 size_out bytes written. ⚠ The flag has NO writer anywhere in 7.5.1 (exhaustive 2-form
	   search: 1 access = this read; the setter @0x3e258 only tests param+0), so stock reports
	   no_msg_is_scrambled=0 even after a SET with 1. Our omission is faithful — do not add a store. */
enum onu_errorcode gtc_no_message_cfg_get(struct onu_device *p_dev,
					  struct gtc_no_msg_msg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	param->no_msg_is_scrambled = ctrl->no_msg_is_scrambled;
	memcpy(&param->no_msg[0], &ctrl->no_msg, 12);

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzq9 (#318, gate 6o): THIS SETTER RECORDS ONLY THE MODE WORD, AND THAT IS THE
   ORACLE'S OWN BEHAVIOUR. The nine interval fields 999zzzzp8 added to the payload -- the ones
   stock's ten-token `gtcpsms' parses -- are DELIBERATELY DROPPED on every arm: gtc_power_saving_
   mode_set @0x3e65c (size 132 from readelf -sW) loads the param pointer at offset 0 and nowhere
   else in its whole span (`lwl/lwr $2,0x0($5)' @0x3e668/0x3e670 and `lwl/lwr $2,0x0($16)'
   @0x3e6b0/0x3e6b8 -- offset 0 twice, NOTHING at +4..+0x27), and its only non-frame stores are
   the two `sw $2,0x0($3)' @0x3e6c0/0x3e6c8 into a 4-byte file-static.
   NO PSM-FSM SIDE EFFECT EITHER: the oracle's callee set here is {gtc_dozing_enable,
   gtc_tx_control}; psm_cfg_set @0x411ec is NOT among them, so this setter does not perform
   psm_cfg_set's disable-then-enable restart (W263 item 15). Adding either the storage or the
   restart would be an ours-only behaviour. See the census on the getter below. */
/** The gtc_power_saving_mode_set function is used to select one of multiple
    power saving modes.
*/
enum onu_errorcode gtc_power_saving_mode_set(struct onu_device *p_dev,
					     const struct gtc_op_mode *param)
{
	UNUSED_PARAM_DEV;

	/*@ #FAITHFUL-PORT (#150): oracle gtc_power_saving_mode_set @0x3e65c, 128 B. Decoded branch
	   by branch — note how little it does, which is the surprising part:
	     mode 0 OFF            -> gtc_dozing_enable(0) then gtc_tx_control(1, 0), then STORE
	                              (@0x3e67c beqz -> 0x3e69c; a0=0 in the jal delay slot @0x3e6a0)
	     mode 1 DOZE           -> STORE ONLY, return 0   (@0x3e674 beq vs 1  -> 0x3e6c4)
	     mode 2 CYCLIC_SLEEP   -> STORE ONLY, return 0   (@0x3e684 beq vs 2  -> 0x3e6c4)
	     mode 4 WATCHFUL_SLEEP -> STORE ONLY, return 0   (@0x3e68c beq vs 4  -> 0x3e6c8)
	     anything else         -> NO store, return 0     (@0x3e694 j -> the epilogue)
	   Every path returns literal 0 (`move $2,$zero` @0x3e6d4) — there is NO error return at all.
	   ⇒ FOUR of our six branches were wrong: we returned GTC_STATUS_NO_SUPPORT for two modes the
	   oracle simply accepts and records, we ran hardware actions for a value 3 the oracle does
	   not test, and we mapped 1 to a transmitter-off path. Details in the enum comment.
	   ⚠ NOTE, from the binary and worth keeping: the oracle NEVER calls gtc_dozing_enable(TRUE)
	   from this function — only (0), on the OFF path. Enabling dozing is not this setter's job in
	   7.5.1.
	   ⚠ TWO CALL-SET DIVERGENCES REMAIN, both deliberate and both narrower than what they replace:
	    · ✅ BOTH OF THESE ARE NOW CLOSED by patch 999n (#158): gtc_tx_control(1, 0) EXISTS in
	      our tree and is called directly below. The two notes are kept because the reasoning
	      is what stopped a second mistake later.
	    · the oracle calls **gtc_tx_control(1, 0)** — a 192-B function (@0x56e3c) that did not
	      exist in our tree when this was written (we had only the 220-B gtc_tx_enable), so we
	      called gtc_tx_enable(true) plus a hand-written request-only forward.
	    · 🔴 CORRECTION, caught by ko_audit and NOT by my reading: I first REMOVED our direct
	      gtc_ploam_request_only_enable(false) call on the grounds that the oracle's callee set here
	      is just {gtc_dozing_enable, gtc_tx_control}. That was WRONG — the oracle's gtc_tx_control
	      ITSELF calls gtc_ploam_request_only_enable (1 R_MIPS_26 in its body), and OUR
	      gtc_tx_enable did NOT. So our direct call was standing in for gtc_tx_control's
	      internals, and deleting it removed the only path by which we reached that function at
	      all. It was restored, and 999n folds it back inside gtc_tx_control where it belongs.
	      ⇒ A callee set must be compared TRANSITIVELY when the two sides wrap differently;
	      ko_audit's explain() does exactly that and is why this surfaced. ⭐ THE SAME RULE, RUN
	      THE OTHER WAY, IS WHAT REFUTED #158's OWN TEXT — see gtc_tx_control's body comment. */
	switch (param->gpon_power_saving_mode) {
	case GPON_POWER_SAVING_MODE_OFF:
		gtc_dozing_enable(false);
		gtc_tx_control(true, 0);	/*@ ORACLE @0x3E6A8: a0=1 @0x3E6A4, a1=0 @0x3E6AC */
		gpon_power_saving_mode = param->gpon_power_saving_mode;
		break;

	case GPON_POWER_SAVING_DOZE:
	case GPON_POWER_SAVING_CYCLIC_SLEEP:
	case GPON_POWER_SAVING_WATCHFUL_SLEEP:
		/* Oracle: record the mode and return 0. No hardware action, no error. */
		gpon_power_saving_mode = param->gpon_power_saving_mode;
		break;

	default:
		/*@ Oracle @0x3e694: unknown value -> return 0 WITHOUT storing. Deliberately not an
		   error: this handler has no error return in 7.5.1. */
		break;
	}

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzq9 (#318, gate 6o): THE NINE INTERVAL FIELDS ARE **ORACLE ZEROS**, AND THAT
   IS NOT A GAP IN OUR PORT. 999zzzzp8 gave them names, which is what made 6o
   (getter_field_check) able to see them at all; the answer to the question it raised is that
   7.5.1 does not populate them either, so DO NOT "FIX" THIS GETTER. Exhaustive census of the
   oracle, method stated so it is falsifiable:
     · gtc_power_saving_mode_get @0x3d858, size 68 from `readelf -sW` (span 0x3d858..0x3d89b,
       contiguous, prefix-resolved -- no .part/.isra/.constprop/.cold clone). EVERY store in
       the full span, all four of them: `sw $16,0x10($sp)` and `sw $ra,0x14($sp)` (frame), then
       `swl $3,0x0($16)` @0x3d884 + `swr $3,0x3($16)` @0x3d888 -- ONE unaligned 4-byte write at
       param+0. Callee set = {memset} ONLY (`./re_callees.py --ko mod_onu`), called as
       memset(param, 0, 0x28) @0x3d870. Argument aliasing is therefore covered: the sole
       param-derived pointer handed to a callee is that memset, which writes +4..+0x27 with ZERO.
     · gtc_power_saving_mode_set @0x3e65c, size 132. EVERY load off the param pointer in the
       full span: `lwl/lwr $2,0x0($5)` @0x3e668/0x3e670 and `lwl/lwr $2,0x0($16)` @0x3e6b0/
       0x3e6b8 -- offset 0 twice, and NOTHING at +4..+0x27. Its only stores are the two
       `sw $2,0x0($3)` @0x3e6c0/0x3e6c8 into the 4-byte file-static gpon_power_saving_mode
       (OBJECT @.bss+0x25790). So the nine values stock's own ten-token `gtcpsms` parses are
       READ BY NOBODY and STORED NOWHERE.
     · That global has exactly SEVEN relocations in the whole module, all inside these two
       functions -- nothing else in 7.5.1 reads it, so it drives no behaviour either.
     · Each handler has exactly ONE R_MIPS_26 (its CLI wrapper) and exactly ONE R_MIPS_32 in
       .rodata (its ioctl function-table row), so no marshalling wrapper interposes on either
       path and there is no second body that could be storing them.
   ⚠ AND THEY ARE **NOT** psm_cfg's FIELDS UNDER ANOTHER NAME, which is the tempting wrong fix:
   psm_cfg_get @0x3f580 copies 40 REAL bytes from ctrl->[0x2d94] + 0x13538, a different function
   (136 B) reading different storage. Wiring gtcpsmg to psm_cfg's store would make `onu gtcpsmg`
   report values stock never reports -- a fabricated reading, which is worse than an honest zero.
   ⇒ The reply is byte-identical AND value-identical to stock. Verdict recorded HERE rather than
   only in port_scoping/getter_field_baseline_onu.txt because that file's writer rewrites it from
   scratch and DELETES every comment (measured: 35 comment lines -> 4). */
/*@* The gtc_power_saving_mode_get function is used to read back the selected
    power saving mode.
*/
enum onu_errorcode gtc_power_saving_mode_get(struct onu_device *p_dev,
					     struct gtc_op_mode *param)
{
	UNUSED_PARAM_DEV;

	/*@ #FAITHFUL D-wave5: oracle memsets param before writing gpon_power_saving_mode
	   (kernel info-leak -- struct is larger than the one field we set). */
	memset(param, 0, sizeof(*param));
	param->gpon_power_saving_mode = gpon_power_saving_mode;

	return ONU_STATUS_OK;
}

/** The gtc_ploam_send function accepts the contents of a PLOAM upstream
    message and places it in the send buffer. A repetition factor can be
    assigned to send the message multiple times. If the send buffer is already
    full, an error is reported.

    \todo this ioctl makes problems: PLOAM state machine will send own messages
          --> this function is intended to be used either by the PLOAM SM itself
              or for debugging purposes, no collision should occur during normal
              operation

*/
enum onu_errorcode gtc_ploam_send(struct onu_device *p_dev,
				  const struct gtc_ploamu *param)
{
	union ploam_up_msg m;

	UNUSED_PARAM_DEV;

	m.message.msg_id = param->msg_id;
	m.message.onu_id = param->onu_id;
	memcpy(&m.message.content[0], &param->data[0], 10);

	/* ORACLE: every PLOAM transmission goes through the ploam_msg_send wrapper (the only
	   caller of gtc_ploam_wr). This one is the FIO_GTC_PLOAM_SEND ioctl - PROCESS context,
	   i.e. omcid. The wrapper's lock is ONU_LOCK_MODE_NONE, a hold-time stamp that excludes
	   nothing, on stock as here; see ploam_msg_send for what serialises the senders. Patch 740. */
	if (ploam_msg_send(NULL, &m, param->repeat) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_serial_number_set @0x3d594, 48 B.
	   8-byte copy from the ioctl payload into the PLOAM shadow at ploam_ctx+0x15
	   (= onu_control+0xE9B5; ploam_ctx is p_dev+0x2d84, seeded to ctrl+0xE9A0 by
	   `ori $2,$zero,0xe9a0; addu $2,$17,$2; sw $2,0x2d84($16)` @0x20658-0x20660).
	   Byte-order-preserving unaligned copy: lwl/lwr 0x0/0x3 + 0x4/0x7 off the param
	   @0x3d594-0x3d5a8, swl/swr to +0x15/+0x18/+0x19/+0x1c @0x3d5ac-0x3d5b8.
	   No length check, no lock, no GTC register, zero callees; the only exit is
	   `move $2,$zero` in the `jr $ra` delay slot @0x3d5c0. */
enum onu_errorcode gtc_serial_number_set(struct onu_device *p_dev,
					 const struct gtc_serial_num *param)
{
	struct ploam_context *ploam_ctx = p_dev->ploam_ctx;

	memcpy(&ploam_ctx->vendor_sn[0],
	       &param->serial_number[0], PLOAM_FIELD_SN_LEN);

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_serial_number_get @0x3d5c4, 48 B.
	   Reads the 8-byte shadow at ploam_ctx+0x15 (lwl/lwr @0x3d5d0-0x3d5dc off
	   `addiu $3,$3,0x15` @0x3d5cc) and stores all 8 bytes to the payload
	   @0x3d5e0-0x3d5f0 => it fills 8 of the 8 declared output bytes (ABI nr20
	   id 0x40080314, size_out=8), so no stale io_buf is exposed. Touches no GTC
	   register, takes no lock, has zero callees; the only return is
	   `move $2,$zero` @0x3d5c8. */
enum onu_errorcode gtc_serial_number_get(struct onu_device *p_dev,
					 struct gtc_serial_num *param)
{
	struct ploam_context *ploam_ctx = p_dev->ploam_ctx;

	memcpy(&param->serial_number[0],
	       &ploam_ctx->vendor_sn[0], PLOAM_FIELD_SN_LEN);

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_password_set @0x3d5f4, 64 B.
	   10-byte PLOAM password copy from the ioctl payload into the PLOAM shadow:
	   8 bytes by swl/swr @0x3d60c-0x3d618 off `addiu $3,$6,0x6bd` @0x3d604, then
	   bytes 8 and 9 by `sb $4,0x8($3)` @0x3d624 and `sb $4,0x9($3)` @0x3d630 (the
	   latter in the `jr $ra` delay slot). No length check, no lock, no GTC
	   register, zero callees; returns literal 0 (`move $2,$zero` @0x3d620).
	   ⚠ DIVERGENCE (struct layout only, not behaviour): the field is
	   ploam_ctx+0x6BD in 7.5.1 (= onu_control+0xF05D) but ploam_ctx+0x5B here.
	   ploam_context never crosses the ABI, and every writer/reader agrees inside
	   each module (oracle gtc_cfg_set @0x3d76c, gtc_cfg_get @0x3d934, PLOAM
	   Password sender @0x68b3c; ours drv_onu_gtc.c:139/185 and
	   drv_onu_ploam.c:862), so the numeric offset must NOT be "corrected". */
enum onu_errorcode gtc_password_set(struct onu_device *p_dev,
				    const struct gtc_password *param)
{
	struct ploam_context *ploam_ctx = p_dev->ploam_ctx;

	memcpy(&ploam_ctx->password[0],
	       &param->password[0], PLOAM_FIELD_PASSWORD_LEN);

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_password_get @0x3d634, 64 B.
	   Reads the 10-byte PLOAM password shadow (base `addiu $3,$3,0x6bd` @0x3d63c)
	   and writes ALL 10 declared output bytes (ABI nr22 id 0x400a0316,
	   size_out=10): 8 by swl/swr @0x3d650-0x3d65c, then bytes 8 and 9 by
	   `lbu 0x8($3)`/`sb 0x8($5)` @0x3d660/0x3d664 and `lbu 0x9($3)`/`sb 0x9($5)`
	   @0x3d668/0x3d670 (the last in the `jr $ra` delay slot) => no stale io_buf
	   exposure. No GTC register, no lock, zero callees; return `move $2,$zero`
	   @0x3d638.
	   ⚠ Same layout-only note as gtc_password_set: the shadow is ploam_ctx+0x6BD
	   in 7.5.1 and ploam_ctx+0x5B here; do not renumber it. */
enum onu_errorcode gtc_password_get(struct onu_device *p_dev,
				    struct gtc_password *param)
{
	struct ploam_context *ploam_ctx = p_dev->ploam_ctx;

	memcpy(&param->password[0],
	       &ploam_ctx->password[0], PLOAM_FIELD_PASSWORD_LEN);

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_forced_alloc_set @0x3e6e0, 216 B.
	   Writes GTC_BWMAPWL (gtc+0x150) = start_time<<16 | (stop_time & 0xffff) -- oracle
	   `sll $5,$5,0x10` @0x3e74c over `lhu $2,0xa($16)` @0x3e744 -- and GTC_BWMAPWH
	   (gtc+0x154) = ((alloc_id<<12) & 0x00fff000) | (flags & 0xfff) (`lui $3,0xff`/
	   `ori $3,$3,0xf000` @0x3e768-6c). Bounds: start_time and stop_time < 0x4bef
	   (`sltiu $3,$2,0x4bef` @0x3e6f4 / @0x3e70c = the 19440-byte US frame), stop_time >=
	   start_time (`sltu $2,$3,$2` @0x3e704), alloc_id < 0x1000 (@0x3e71c); ALL FOUR return
	   LITERAL -1 (@0x3e714, @0x3e724, @0x3e7a0) -- NOT -5, do not "fix" these to
	   ONU751_VALUE_RANGE_ERR. GTC_USTEST.BWMOD_SW (gtc+0x144 b20) is toggled through the
	   out-of-line helper gtc_ll_sw_bwmode_enable @0x57588 (a0=1 in the delay slot @0x3e738,
	   a0=0 @0x3e794); we open-code the identical RMW (set lui 0x10 / clear 0xffefffff). */
enum onu_errorcode gtc_forced_alloc_set(struct onu_device *p_dev,
					const struct gtc_forced_alloc *param)
{
	uint32_t val;

	UNUSED_PARAM_DEV;

	if (param->start_time > 19438)
		return ONU_STATUS_ERR;

	if ((param->stop_time < param->start_time) ||
	    (param->stop_time > 19438))
		return ONU_STATUS_ERR;

	if (param->alloc_id > 4095)
		return ONU_STATUS_ERR;

	if (param->enable) {
		gtc_w32_mask(0, GTC_USTEST_BWMOD_SW, upstr_gtc_ustest);

		val = param->stop_time & GTC_BWMAPWL_SSTOP_MASK;
		val |= ((param->start_time << GTC_BWMAPWL_SSTART_OFFSET) &
			GTC_BWMAPWL_SSTART_MASK);
		gtc_w32(val, upstr_gtc_bwmapwl);

		val = param->flags & GTC_BWMAPWH_FLAGS_MASK;
		val |= ((param->alloc_id << GTC_BWMAPWH_ALLOCID_OFFSET) &
			GTC_BWMAPWH_ALLOCID_MASK);
		gtc_w32(val, upstr_gtc_bwmapwh);
	} else {
		gtc_w32_mask(GTC_USTEST_BWMOD_SW, 0, upstr_gtc_ustest);
	}

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_forced_alloc_get @0x3e090, 124 B -- ours is 124 B and
	   instruction-for-instruction identical. enable <- GTC_USTEST (gtc+0x144) bit 20 via
	   `ext $2,$2,0x14,0x1` @0x3e0b4; GTC_BWMAPWL (gtc+0x150) -> stop_time = val & 0xffff,
	   start_time = val >> 16 (`srl $2,$2,0x10` @0x3e0d0, no pre-mask needed);
	   GTC_BWMAPWH (gtc+0x154) -> flags = val & 0xfff, alloc_id = `ext $2,$2,0xc,0xc`
	   @0x3e0e8 = bits [23:12]. Writes exactly 5 words (+0x00..+0x10) = the full 20 B
	   size_out of FIO_GTC_FORCED_ALLOC_GET (0x40140318) -> no io_buf leak.
	   Returns `move $2,$zero` @0x3e100; reads no clear-on-read register. */
enum onu_errorcode gtc_forced_alloc_get(struct onu_device *p_dev,
					struct gtc_forced_alloc *param)
{
	uint32_t val;

	UNUSED_PARAM_DEV;

	param->enable = gtc_r32(upstr_gtc_ustest) &
	    GTC_USTEST_BWMOD_SW ? true : false;

	val = gtc_r32(upstr_gtc_bwmapwl);
	param->stop_time = val & GTC_BWMAPWL_SSTOP_MASK;
	param->start_time = ((val & GTC_BWMAPWL_SSTART_MASK) >>
			     GTC_BWMAPWL_SSTART_OFFSET);

	val = gtc_r32(upstr_gtc_bwmapwh);
	param->flags = val & GTC_BWMAPWH_FLAGS_MASK;
	param->alloc_id = ((val & GTC_BWMAPWH_ALLOCID_MASK) >>
			   GTC_BWMAPWH_ALLOCID_OFFSET);

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_bwmt_cfg_set @0x3e3c8, 308 B.
	   GTC_BWMMASK (gtc+0x2e4) = the BW-Map INTERRUPT-ENABLE mask; bit N = (param word N+1
	   != 0) for N=0..9, i.e. +0x04->b0 OVH_SZ (`sltu $2,$zero,$2` @0x3e3e8) .. +0x28->b9 SWT
	   (`ori $5,$2,0x200` @0x3e454 + `movz $5,$2,$6` @0x3e458); written @0x3e460.
	   trace_enable is param+0x00 (`lw $2,0x0($16)` @0x3e468) and RMWs GTC_BWMT_CTRL
	   (gtc+0x2dc) bit 0 TRACE: |1 @0x3e484 vs & ~1 (`addiu $5,$zero,-0x2` @0x3e4bc);
	   then GTC_USIMASK (gtc+0x13c) = ploam_ctx->usimask [| 0x00010000 TRACE, `lui $2,0x1`
	   @0x3e49c]. ploam_ctx = *(p_dev+0x2d84), usimask at +0x6d8 (base proven by
	   gtc_password_get @0x3d634); ours is *(p_dev+0x303c)/+0x74 -- same semantic field,
	   different ploam_context layout. Neither side writes the shadow back. */
enum onu_errorcode gtc_bwmt_cfg_set(struct onu_device *p_dev,
				    const struct gtc_bwmt_cfg *param)
{
	uint32_t mask = 0;

	if (param->overhead_size_enable)
		mask |= GTC_BWMMASK_OVH_SZ;
	if (param->data_size_enable)
		mask |= GTC_BWMMASK_DAT_SZ;
	if (param->parity_size_enable)
		mask |= GTC_BWMMASK_PAR_SZ;
	if (param->start_time_enable)
		mask |= GTC_BWMMASK_START;
	if (param->stop_time_enable)
		mask |= GTC_BWMMASK_STOP;
	if (param->start_stop_enable)
		mask |= GTC_BWMMASK_MIN_TC;
	if (param->plou_enable)
		mask |= GTC_BWMMASK_PLOGAP;
	if (param->overlap_enable)
		mask |= GTC_BWMMASK_TCOVLP;
	if (param->no_gem_enable)
		mask |= GTC_BWMMASK_NO_GEM;
	if (param->sw_trigger)
		mask |= GTC_BWMMASK_SWT;

	gtc_w32(mask, upstr_gtc_bwmmask);

	if (param->trace_enable) {
		gtc_w32_mask(0, GTC_BWMT_CTRL_TRACE_EN, upstr_gtc_bwmt_ctrl);
		gtc_w32(p_dev->ploam_ctx->usimask | GTC_USIMASK_TRACE,
			upstr_gtc_usimask);
	} else {
		gtc_w32_mask(GTC_BWMT_CTRL_TRACE_EN, 0, upstr_gtc_bwmt_ctrl);
		gtc_w32(p_dev->ploam_ctx->usimask, upstr_gtc_usimask);
	}

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_bwmt_cfg_get @0x3e10c, 160 B -- ours is 160 B and
	   instruction-for-instruction identical. trace_enable <- GTC_BWMT_CTRL (gtc+0x2dc)
	   `andi $2,$2,0x1` @0x3e130; the ten trigger flags <- GTC_BWMMASK (gtc+0x2e4) bits
	   0..9 by ten 1-bit extracts @0x3e144-0x3e168 (`andi 0x1` then `ext $r,$2,N,0x1`),
	   stored to +0x04..+0x28 in bit order @0x3e16c-0x3e190.
	   Writes all 11 words = the full 44 B size_out of FIO_GTC_BWMT_CFG_GET (0x402c031a)
	   -> no io_buf leak. Returns `move $2,$zero` @0x3e1a0; no clear-on-read register. */
enum onu_errorcode gtc_bwmt_cfg_get(struct onu_device *p_dev,
				    struct gtc_bwmt_cfg *param)
{
	uint32_t mask = 0;

	UNUSED_PARAM_DEV;

	mask = gtc_r32(upstr_gtc_bwmt_ctrl);
	param->trace_enable = (mask & GTC_BWMT_CTRL_TRACE_EN) ? true : false;

	mask = gtc_r32(upstr_gtc_bwmmask);
	param->overhead_size_enable =
	    (mask & GTC_BWMMASK_OVH_SZ) ? true : false;
	param->data_size_enable = (mask & GTC_BWMMASK_DAT_SZ) ? true : false;
	param->parity_size_enable = (mask & GTC_BWMMASK_PAR_SZ) ? true : false;
	param->start_time_enable = (mask & GTC_BWMMASK_START) ? true : false;
	param->stop_time_enable = (mask & GTC_BWMMASK_STOP) ? true : false;
	param->start_stop_enable = (mask & GTC_BWMMASK_MIN_TC) ? true : false;
	param->plou_enable = (mask & GTC_BWMMASK_PLOGAP) ? true : false;
	param->overlap_enable = (mask & GTC_BWMMASK_TCOVLP) ? true : false;
	param->no_gem_enable = (mask & GTC_BWMMASK_NO_GEM) ? true : false;
	param->sw_trigger = (mask & GTC_BWMMASK_SWT) ? true : false;

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_bwmt_next @0x3e7b8, 216 B. NOT an indexed iterator: it
	   carries no index, no bounds check and no end-of-table test -- it only pulses
	   GTC_BWMT_CTRL (gtc+0x2dc). trace_start is compared to EXACTLY 1
	   (`addiu $2,$zero,0x1` @0x3e7cc + `bne $3,$2` @0x3e7d0), so 2 takes the else path;
	   keep `== true`, never `if (trace_start)`. ==1 path: & ~0x9 TRACE|SWT
	   (`addiu $5,$zero,-0xa` @0x3e7ec) -> |0x2 REL @0x3e80c -> & ~0x2 (`-0x3` @0x3e828)
	   -> |0x1 TRACE @0x3e848. else: |0x8 SWT @0x3e86c. Across the whole 216 B span the
	   only register touched is gtc+0x2dc (six LO16 `gtc` relocs, every one addiu 0x2dc):
	   the clear-on-read usstat/usestat (gtc+0x10c/+0x110) are NOT read. Returns 0 @0x3e884. */
enum onu_errorcode gtc_bwmt_next(struct onu_device *p_dev,
				 const struct gtc_bwmt_next_data *param)
{
	UNUSED_PARAM_DEV;

	if (param->trace_start == true) {
		/* trace off */
		gtc_w32_mask(GTC_BWMT_CTRL_TRACE_EN | GTC_BWMT_CTRL_SWT_YES, 0,
			     upstr_gtc_bwmt_ctrl);
		/* release trace buffer */
		gtc_w32_mask(0, GTC_BWMT_CTRL_REL, upstr_gtc_bwmt_ctrl);
		gtc_w32_mask(GTC_BWMT_CTRL_REL, 0, upstr_gtc_bwmt_ctrl);
		/* trace on */
		gtc_w32_mask(0, GTC_BWMT_CTRL_TRACE_EN, upstr_gtc_bwmt_ctrl);
	} else {
		/* software triggered stop */
		gtc_w32_mask(0, GTC_BWMT_CTRL_SWT_YES, upstr_gtc_bwmt_ctrl);
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gtc_us_handle(struct onu_control *ctrl)
{
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	vuint32_t upstr_gtc_usistat;

	/*@ ORACLE @0x3F338-0x3F350 reads ONLY usistat (gtc+0x138) at entry. 4.5.0 also read
	   GTC_FRM_RANGE and derived sstop_max/sstart_min from it, but those fed nothing except
	   the offset_o5 / sstart_min machinery that patches 720 and 730 removed — and the oracle
	   never reads frm_range in this function at all. Dropped with them. */
	upstr_gtc_usistat = gtc_r32(upstr_gtc_usistat);

	if (upstr_gtc_usistat & GTC_USISTAT_REQE) {
		if(ploam_ctx->sn_mode) {
			if(ploam_ctx->onu_id == ONU_ID_VALUE_BROADCAST) {
				ploam_ctx->rand_delay = onu_random_get(0, 0xF3);
				gtc_random_delay_set(ploam_ctx->rand_delay);
				/*@ ORACLE @0x3F39C-0x3F3B4: count Serial_Number_request
				   events while the ONU-ID is still broadcast, unless the
				   threshold is 255. (The oracle codes that test as
				   `beq threshold, onu_id` — reusing the register that
				   already holds 0xFF on this path, so it literally means
				   "threshold == 255 disables counting".) */
				if (ploam_ctx->serial_number_request_threshold !=
				    ONU_ID_VALUE_BROADCAST)
					ploam_ctx->sn_request_count++;
			} else {
				ploam_ctx->rand_delay = 0;
				gtc_random_delay_set(0);
			}
			onu_serial_number_send(ploam_ctx, 1);
			/*@ ORACLE @0x3F3D0-0x3F3EC: wrap the counter at the threshold.
			   Reached from BOTH arms above (0x3F3C8 is the merge point).
			   ⚠ The SN is sent UNCONDITIONALLY — this counter gates
			   nothing in the oracle and has no other reader anywhere; it
			   is ported for fidelity and because it is the sole consumer
			   of serial_number_request_threshold. Do not mistake it for
			   SN-request throttling. */
			if (!(ploam_ctx->sn_request_count <
			      ploam_ctx->serial_number_request_threshold))
				ploam_ctx->sn_request_count = 0;
		}
	}

	if (upstr_gtc_usistat & GTC_USISTAT_TRACE) {
		ploam_ctx->bwmstat = gtc_r32(upstr_gtc_bwmstat);

		/*@ #FAITHFUL-999zzzzhf: the oracle's gtc_us_handle references exactly THREE
		   strings -- GTC_USISTAT_TXFUL_INT, GTC_USISTAT_TXOFL and
		   'GTC_USISTAT_MINSST (OFFSET does not match SSTART)' -- and none of them is a
		   BWMSTAT dump. The register is still read and still handed to event_add below;
		   only the ours-only trace goes. */
		if (gtc_trace_enabled()) {
			event_add(ctrl, ONU_EVENT_BWMAP_TRACE,
					&ploam_ctx->bwmstat, sizeof(uint32_t));
		} else {
			/*@ ORACLE @0x3F440-0x3F490. Stock does NOT force a state change
			   from here: it only ACCUMULATES two classes of burst-timing
			   complaint while in O5. The decision is taken later, in the O5
			   Deactivate_ONU-ID handler, from a two-interval sliding sum
			   (see fsm_o5_deact_onu_id_handle and
			   port_scoping/PLOAM_RANGING_ORACLE_SPEC.md, task #117).

			   4.5.0 instead derived an offset inline from sstop_max and
			   re-ranged immediately. The oracle's gtc_us_handle calls NEITHER
			   ploam_fsm_state_set NOR onu_ploam_state_change anywhere — that
			   was caught by ko_audit.py's OURS-EXTRA-CALLEE direction, the one
			   ko_diff.py was structurally blind to. */
			if (ploam_ctx->curr_state == PLOAM_STATE_O5) {
				/*@ burst ran PAST the allocated stop time (oracle 0x3F44C) */
				if (ploam_ctx->bwmstat & GTC_BWMSTAT_STOP)
					ploam_ctx->bwm_late_cur++;
				/*@ burst too EARLY: overlaps the neighbouring T-CONT AND leaves
				   a PLOu gap. The oracle tests `(x & 0xC0) == 0xC0`, i.e. BOTH
				   bits, not either one (oracle 0x3F464-0x3F46C). */
				if ((ploam_ctx->bwmstat &
				     (GTC_BWMSTAT_TCOVLP | GTC_BWMSTAT_PLOGAP)) ==
				    (GTC_BWMSTAT_TCOVLP | GTC_BWMSTAT_PLOGAP))
					ploam_ctx->bwm_early_cur++;
			}
			/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39: the word just read is what this all-ones ack clears */
			gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_BWMSTAT, ploam_ctx->bwmstat);
			gtc_w32(0xFFFFFFFF, upstr_gtc_bwmstat);
		}
	}

#ifdef INCLUDE_DEBUG_SUPPORT
	if (upstr_gtc_usistat & GTC_USISTAT_TXFUL_INT)
		ONU_DEBUG_MSG(
			"GTC_USISTAT_TXFUL_INT");

	if (upstr_gtc_usistat & GTC_USISTAT_TXOFL)
		ONU_DEBUG_MSG(
			"GTC_USISTAT_TXOFL");

	if (upstr_gtc_usistat & GTC_USISTAT_MINSST)
		ONU_DEBUG_MSG(
			"GTC_USISTAT_MINSST (OFFSET does not match SSTART)");
#endif

	if (upstr_gtc_usistat & GTC_USISTAT_EMPTY)
		/*@ ORACLE @0x3F4EC: ploam_msg_send(ploam_ctx, NULL, 0) - the idle/empty push. With
		   msg == NULL the wrapper skips the log and only takes the lock. Patch 740. */
		ploam_msg_send(ploam_ctx, NULL, 0);

	/*@ ⛔ GTC_USISTAT_RANGE (0x200) — 4.5.0 used this interrupt to maintain a running
	   `sstart_min` minimum feeding the offset_o5 machinery. Both are gone: patch 720 removed
	   sstart_min's only consumer (gtc_offset_set), and patch 730 removed offset_o5, so the
	   tracking was pure dead computation. Deleted rather than carried.

	   ⭐ THE ORACLE USES THE SAME BIT FOR SOMETHING COMPLETELY DIFFERENT (@0x3F508-0x3F534):
	       if (usistat & GTC_USISTAT_RANGE) {
	               flags = gtc_ll_bwmap_flags_get();
	               if (flags & 0x40)
	                       psm_event_set(<psm ctx>, 0x10);   // a POWER-SAVING event
	       }
	   which is strong independent evidence that the sstart_min/offset_o5 mechanism was a
	   4.5.0 invention: stock spends this interrupt on PSM, not on offset bookkeeping.

	   ✅ NOW PORTED (patch 750). gtc_ll_bwmap_flags_get() was added to drv_onu_ll_gtc.c and
	   psm_event_set() de-static'd so it can be called from here, exactly as the oracle calls
	   psm_event_set() straight out of gtc_us_handle @0x3F530. */
	if (upstr_gtc_usistat & GTC_USISTAT_RANGE) {
		/*@ ORACLE @0x3F508-0x3F534: entry 0's flag bit 6 raises PSM event 0x10.
		   The oracle passes its PSM context as a0; ours keeps the PSM state
		   file-static in drv_onu_gpe.c, so psm_event_set() takes the mask
		   alone. psm_event_set writes NO hardware register (it ORs into the
		   pending mask and wakes the FSM) — see the retracted IRQ-92-storm
		   theory in CLAUDE.md. gtc_us_handle runs in the gtc_us IRQ THREAD
		   (thread-only line, onu_irq_tbl in drv_onu_linux.c), i.e. process
		   context. */
		if (gtc_ll_bwmap_flags_get(0) & 0x40)
			psm_event_set(0x10);
	}
	/*@ ORACLE @0x3F538-0x3F54C: acknowledge only the bits that are unmasked, i.e.
	   write(usistat, usistat & usimask). Ours already matched byte-for-byte. */
	{
		/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39 (W653 §2.2): count, then the same ack (USIMASK read once, as before) */
		const uint32_t ack = upstr_gtc_usistat & gtc_r32(upstr_gtc_usimask);

		gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_USISTAT, ack);
		gtc_w32(ack, upstr_gtc_usistat);
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gtc_bwmt_status_get(struct onu_device *p_dev,
				       struct gtc_bwmt_status *param)
{
	uint32_t mask = p_dev->ploam_ctx->bwmstat;

	param->overhead_size_enable =
	    (mask & GTC_BWMSTAT_OVH_SZ) ? true : false;
	param->data_size_enable = (mask & GTC_BWMSTAT_DAT_SZ) ? true : false;
	param->parity_size_enable = (mask & GTC_BWMSTAT_PAR_SZ) ? true : false;
	param->start_time_enable = (mask & GTC_BWMSTAT_START) ? true : false;
	param->stop_time_enable = (mask & GTC_BWMSTAT_STOP) ? true : false;
	param->start_stop_enable = (mask & GTC_BWMSTAT_MIN_TC) ? true : false;
	param->plou_enable = (mask & GTC_BWMSTAT_PLOGAP) ? true : false;
	param->overlap_enable = (mask & GTC_BWMSTAT_TCOVLP) ? true : false;
	param->no_gem_enable = (mask & GTC_BWMSTAT_NO_GEM) ? true : false;
	param->sw_trigger = (mask & GTC_BWMMASK_SWT) ? true : false;

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_last_change_time_get @0x3e4fc, 72 B (ours 92 B — inverted branch
	   polarity + duplicated epilogue, same semantics). No MMIO. Tests ploam_context+0x4 (PREVIOUS
	   PLOAM state) at `lw $4,-0x165c($3)` @0x3e518, $3=ctrl+0x10000; zero => time=0 (`move $2,$zero`
	   in the beqz DELAY SLOT @0x3e520). Otherwise onu_elapsed_time_sec_get(ploam_context+0xc), and the
	   argument is set IN THE DELAY SLOT: 0x3e528 `lw $4,-0x1654($3)`. Both fields are proven by their
	   writer ploam_fsm_state_set: +0x4 = old state (`sw $6,0x4($16)` @0x69fb8), +0xc = second-count
	   refreshed only on entry/exit of state 5 = O5 (`sw $2,0xc($16)` @0x69ffc). 4 of 4 size_out bytes
	   written; returns 0. */
enum onu_errorcode gtc_last_change_time_get(struct onu_device *p_dev,
					    struct gtc_last_change_time *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct ploam_context *ploam_ctx =
				(struct ploam_context *)&ctrl->ploam_ctx;

	param->time =
		ploam_ctx->previous_state != PLOAM_STATE_O0 ?
		   onu_elapsed_time_sec_get(ploam_ctx->o5_change_elapsed_sec) :
		   0;

	return ONU_STATUS_OK;
}

	/*@ #FAITHFUL-PORT: oracle gtc_pon_id_get @0x3d674, 116 B (ours 112 B). No MMIO. Unpacks the 10-byte
	   G.984.3 PON-ID PLOAMd payload at onu_control+0xF0A0 (== ploam_context+0x700): flags byte read
	   twice — `srl $2,$4,0x7` @0x3d68c gives reach_extender_present (bit 7) and `ext $2,$2,0x4,0x3`
	   @0x3d6a0 gives odn_class (a 3-bit field at bit 4, i.e. bits [6:4]). olt_tx_power is two BYTES,
	   MSB first: `lbu 0x708($6)`->param+2 @0x3d6a8, `lbu 0x709($6)`->param+3 @0x3d6b4. pon_id[7] comes
	   from ploam_context+0x701 (`addiu $4,$6,0x701` @0x3d698) into param+4..+0x0a. Returns 0.
	   🔴🔴 RETRACTED 2026-08-05 (#152) — THE PREVIOUS PARAGRAPH HERE WAS WRONG, and it is worth
	   keeping the correction visible because of HOW it was wrong. It claimed: "that 10-byte buffer
	   has NO WRITER anywhere in 7.5.1 ... so stock always answers all-zero, while we populate it".
	   ⭐ THE ORACLE DOES CAPTURE THE PON-ID. `ploam_fsm` @0x69b64 tests `msg_id == 0x15` and
	   swl/swr-copies the full 12-byte message to ploam_ctx+0x6FE..0x709 (@0x69b88-0x69ba0); this
	   getter reads 0x700..0x709, i.e. the payload at message offset +2, which is INSIDE that copy.
	   Both sides special-case PON-ID inside ploam_fsm itself, and both report real data on fiber.
	   ⚠⚠ WHY THE SWEEP MISSED IT — the reusable lesson: GCC biased a base register to +0x6FE
	   (`addiu $2,$16,0x6fe`) and addressed the stores as `0x4($2)`/`0x8($2)`, so NO INSTRUCTION
	   ANYWHERE CARRIES 0x700. A search over displacement forms returned "2 accesses, both reads"
	   and that absence was read as proof. ⇒ "N found" is not "N exist". ctx_access.py now flags
	   nearby biased bases and labels its total *direct-displacement*; gate 6g pins this exact case.
	   ⚠ Both modules do still leave param+0x0b (the u16 alignment pad of the 12-B size_out)
	   unwritten = 1 stale io_buf byte, inherited from the oracle. That part was correct. */
enum onu_errorcode gtc_pon_id_get(struct onu_device *p_dev,
				  struct gtc_pon_id *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct ploam_context *ploam_ctx =
				(struct ploam_context *)&ctrl->ploam_ctx;

	param->reach_extender_present =
	  ploam_ctx->pon_id.type & 0x80 ? 1 : 0;
	param->odn_class =
	  (ploam_ctx->pon_id.type >> 4) & 0x07;
	memcpy(&param->olt_tx_power, &ploam_ctx->pon_id.olt_tx_power, 2);
	memcpy(&param->pon_id[0], &ploam_ctx->pon_id.id[0], 7);

	return ONU_STATUS_OK;
}

/*! @} */

/*! @} */
