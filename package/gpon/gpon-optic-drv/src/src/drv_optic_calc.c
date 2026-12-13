/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/


#include "drv_optic_calc.h"
#include "drv_optic_reg_base.h"
#include "drv_optic_dcdc_apd.h"
/*@ patch 770: optic_check_tx_alarm's callees */
#include "drv_optic_bosa.h"
#include "drv_optic_mpd.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_int.h"	/* optic_ll_int_lol_recheck */ /*@ #599 */


/* 640uA a 4 slices = 2.56 mA << OPTIC_FLOAT2INTSHIFT_CURRENT
 * -> measurement in the lab = 2.84 mA
 * */
#define LD_MOD_DAC_OFFSET 	727
/* 560uA a 4 slices = 2.24 mA << OPTIC_FLOAT2INTSHIFT_CURRENT
 * -> measurement in the lab = 2.55 mA
 * */
#define LD_BIAS_DAC_OFFSET	653


/** \addtogroup MAPI_REFERENCE_INTERNAL Management API Reference - Internals
	@{
*/

/** \addtogroup OPTIC_COMMON_INTERNAL Optic Common Driver Interface - Internal
   @{
*/


static enum optic_errorcode optic_calc_table_get ( struct optic_control *p_ctrl,
                                       	           const enum optic_tabletype
                                       	           type,
                                	     	   uint16_t *tabledepth,
                                	     	   uint8_t *type_index,
						   struct
						   optic_table_temperature_corr
						   **table_corr,
						   struct
						   optic_table_temperature_nom
						   **table_nom );

static enum optic_errorcode optic_calc_table_addr ( struct optic_control
 						    *p_ctrl,
 						    const enum optic_tabletype
 						    type,
						    const uint16_t temp_index,
						    const uint16_t offset,
					            ulong_t *addr );
static bool optic_calc_interpolation_need ( struct optic_control *p_ctrl,
					    const enum optic_tabletype type,
					    const uint16_t temp_index );
static bool optic_calc_fixsetting_need ( struct optic_control *p_ctrl,
					 const enum optic_tabletype type,
					 const uint16_t temp_index );
static enum optic_errorcode optic_calc_write ( uint8_t size,
					       ulong_t addr_dest,
					       ulong_t addr_src,
					       int32_t offset );
static enum optic_errorcode optic_calc_ipol ( uint8_t size,
					      ulong_t addr_last,
					      ulong_t addr_next,
					      uint16_t index,
					      uint16_t index_last,
					      uint16_t index_next,
					      int32_t *diff );
static enum optic_errorcode optic_fill_table_border (
					struct optic_control *p_ctrl,
					const enum optic_tabletype type,
					const uint16_t temp_index,
					const uint8_t size,
					ulong_t addr_dest,
					ulong_t addr_ref );


int optic_in_range (void *ptr, ulong_t start, ulong_t end )
{
	ulong_t addr = (ulong_t)ptr & ~KSEG1;
	start &= ~KSEG1;
	end &= ~KSEG1;

	if ((addr >= start) && (addr <= end))
		return 1;
	return 0;
}

/*@ ===========================================================================================
   #193 / patch 910 — THE 7.5.1 CHECKED-ARITHMETIC LAYER, ported from the oracle.

   WHY THIS EXISTS. 7.5.1 routes essentially every optic calculation through six checked
   helpers that take an ERROR OUT-PARAMETER. Measured oracle call sites:
       optic_div_round_u32  36     optic_div_round_i32  35     optic_mult_u32  12
       optic_shift_u32      10     optic_shift_i32       6     optic_mult_i32   7
   = 106 sites. Patch 880 ported ONE of the six (optic_mult_i32) and the other five were
   absent, so our tree reached them through two 4.5.0 two-argument spellings,
   `optic_uint_div_rounded` / `optic_int_div_rounded`, with NO error channel at all.

   🔴 AND THAT WAS A REAL DEFECT, NOT JUST MISSING PLUMBING — two of them:
     (a) NO DIVIDE-BY-ZERO GUARD. `divident / divisor` with divisor 0 is undefined; on MIPS
         `divu` does not trap, so it silently produced garbage that then propagated through
         the calibration maths. The oracle returns 0 and reports -4701.
     (b) THE 4.5.0 FORMULATION CAN OVERFLOW WHERE THE ORACLE'S CANNOT. Ours pre-added the
         round compensation — `divident += divisor / 2` — which wraps for a large dividend
         and yields a wildly wrong quotient. The oracle computes `q = a/b; rem = a%b` and
         then rounds, which is overflow-free by construction. Same family as #159
         (`onu_round_div`, where a 32-bit intermediate broke 31% of the input domain).
   ⭐ The ROUNDING ITSELF was already equivalent: `(a + floor(b/2)) / b` rounds up exactly
      when `2*rem >= b`, for both odd and even b. So this changes no correct result — it
      only stops producing incorrect ones.
   ⭐ It was found by the size axis: oracle 176 B / 356 B against our 20 B / 60 B. An 8.8x
      delta on a two-line helper is worth one dump (the #159 lesson).

   THREE ORACLE CHECKS THAT CANNOT FIRE, ported anyway for faithfulness — recorded so nobody
   later hunts for a log line that is unreachable by construction:
     * `optic_div_round_u32`'s -4703: it tests `q*b == a - a%b`, and since `q = floor(a/b)`
       the product is <= a and therefore never truncates in 32 bits. Identically true.
     * the same test in `optic_div_round_i32`, for the same reason on magnitudes.
     * `optic_shift_u32`'s -4706 sign-loss arm: its own stub already returned when a == 0,
       so the `a != 0` guard in front of it is always true.
     * `optic_mult_u32`'s -4704 arm: it fires only when exactly one operand is 0 AND the
       product is non-zero, which is impossible.
   ⇒ All four are the SIGNED template instantiated for UNSIGNED operands. That is evidence
     the vendor wrote one source body per operation and let the compiler specialise it, and
     it is why the u32/i32 pairs are byte-similar.

   =========================================================================================== */

/*@ #FAITHFUL-PORT(473 ckarith print) 999zzzzzzzzzzl9997: 7.5.1's checked-arithmetic helpers print every error as
   '<msg> in %s/%s #%d' with THREE OF THEIR OWN LITERALS -- no caller passes them:
       optic_debug_print(2, fmt, <this path>, __func__ of the helper, <line literal of the helper>)
   (oracle mod_optic.ko: $6 = .rodata.str1.4 $LC3, $7 = .rodata __func__ string, 0x10($sp) = addiu $2,$zero,<line>)
     optic_shift_i32      line 117  @0x3df4-print  shift overflow @0x3d88, shift sign loss @0x3dcc
     optic_shift_u32      line 127  @0x3ea8-print  shift overflow @0x3e38, shift sign loss @0x3e80 [arm unreachable, not transcribed]
     optic_mult_i32       line 137  @0x3f74-print  multiplication overflow @0x3f1c, mult sign loss @0x3f4c
     optic_mult_u32       line 147  @0x4010-print  multiplication overflow @0x3fbc, mult sign loss @0x3fe8
     optic_div_round_i32  line 177  @0x422c-print  division by zero @0x40fc, division overflow @0x41a8, div sign loss @0x4204
     optic_div_round_u32  line 187  @0x4338-print  division by zero @0x42cc, division overflow @0x4318
   The string below is the VENDOR'S build path, reproduced byte-for-byte because 7.5.1 prints it; it names no file of
   ours. It, the format strings and the line numbers were extracted from the oracle by the generator
   (port_scoping/patch_scripts/gen_999zzzzzzzzzzl9997_optic_473_ckarith_print.py), never typed. */
#define OPTIC_CALC_SRC_751 \
	"/home/sean/1620-00802/05/build_dir/target-mips_34kc+dsp_uClibc-0.9.33.2_falcon/gpon-optic-drv-linux/gpon_optic_drv-7.5.1/src/drv_optic_calc.c"

/* The oracle's branchless absolute value, transcribed instruction-for-instruction:
       sra  $3, $4, 0x1f      mask = v >> 31
       xor  $2, $3, $4        v ^ mask
       subu $2, $2, $3        - mask
   ⚠ WRITTEN IN UNSIGNED ARITHMETIC ON PURPOSE. The obvious C spelling `(uint32_t)(-v)` is
   UNDEFINED BEHAVIOUR for INT32_MIN (the negation happens in int), and GCC is entitled to
   assume it cannot happen. The unsigned form produces the SAME VALUE the oracle's three
   instructions produce, for every input including INT32_MIN, with no UB. This is a change of
   SPELLING, not of behaviour. */
static inline uint32_t optic_abs_u32 ( const int32_t v )
{
	const uint32_t mask = (uint32_t) (v >> 31);

	return ((uint32_t) v ^ mask) - mask;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_div_round_u32 @0x42b8 (176 B). Rounds half UP. */
uint32_t optic_div_round_u32 ( const uint32_t a, const uint32_t b,
                               enum optic_errorcode *err )
{
	uint32_t q, rem;

	/* @42bc bnez $5: the divisor test is FIRST, before the frame is even used. */
	if (b == 0) {
		*err = OPTIC_STATUS_DIV_BY_ZERO;
		OPTIC_DEBUG_ERR("division by zero in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 187);	/*@ 7.5.1 @0x42cc/@0x4338 */
		return 0;
	}
	/* @42e4 bnez $4 with `move $2,$zero` in the delay slot: a == 0 -> (0, OK). */
	if (a == 0) {
		*err = OPTIC_STATUS_OK;
		return 0;
	}

	q   = a / b;                    /* @42f4 divu ; @42f8 mflo */
	rem = a % b;                    /* @42fc mfhi              */

	/* @4304 mul $3,$2,$5 ; @4308 beq $3,$7 against a-rem. Cannot fail (see header). */
	if ((q * b) != (a - rem)) {
		*err = OPTIC_STATUS_DIV_OVERFLOW;
		OPTIC_DEBUG_ERR("division overflow in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 187);	/*@ 7.5.1 @0x4318/@0x4338 */
		return 0;
	}

	/* @4348 sll $3,$3,1 ; @434c sltu ; @4354 movz. ⚠ `movz` moves when its source register
	   is ZERO, i.e. when NOT(2*rem < b) — so the round-up condition is 2*rem >= b. */
	if ((rem << 1) >= b)
		q++;

	*err = OPTIC_STATUS_OK;                 /* @4358 sw $zero,0x0($6) */
	return q;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_div_round_i32 @0x40e8 (356 B). Magnitude divide, round half up,
   then restore the sign and catch a negation that lost it. */
int32_t optic_div_round_i32 ( const int32_t a, const int32_t b,
                              enum optic_errorcode *err )
{
	uint32_t ua, ub, q, rem;
	int32_t res;

	if (b == 0) {                           /* @40ec */
		*err = OPTIC_STATUS_DIV_BY_ZERO;
		OPTIC_DEBUG_ERR("division by zero in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 177);	/*@ 7.5.1 @0x40fc/@0x422c */
		return 0;
	}
	if (a == 0) {                           /* @4114 */
		*err = OPTIC_STATUS_OK;
		return 0;
	}

	ua = optic_abs_u32 ( a );               /* @4118-4130 sra/xor/subu       */
	ub = optic_abs_u32 ( b );               /* @4148 negu on the blez arm    */

	q   = ua / ub;                          /* @4134 or @414c divu           */
	rem = ua % ub;                          /* @4170 or @4190 mfhi           */

	/* @4160 mul $8,$8,$9 ; @4178/@4198 beq against ua-rem. Cannot fail (see header). */
	if ((q * ub) != (ua - rem)) {
		*err = OPTIC_STATUS_DIV_OVERFLOW;
		OPTIC_DEBUG_ERR("division overflow in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 177);	/*@ 7.5.1 @0x41a8/@0x422c */
		return 0;
	}

	if ((rem << 1) >= ub)                   /* @41e8-41f0, then addu @41f8 */
		q++;

	/* @41d0-41f4: slt $zero,b and slt $zero,a compared with beq — SIGNED "> 0" on both. */
	if ((b > 0) == (a > 0)) {
		*err = OPTIC_STATUS_OK;
		return (int32_t) q;
	}

	res = -(int32_t) q;                     /* @41fc negu */
	/* @4200 blez: still positive after negation => the magnitude did not fit. */
	if (res > 0) {
		*err = OPTIC_STATUS_DIV_SIGN_LOSS;
		OPTIC_DEBUG_ERR("div sign loss in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 177);	/*@ 7.5.1 @0x4204/@0x422c */
		return 0;
	}

	*err = OPTIC_STATUS_OK;
	return res;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_div_unround_i32 @0x40b0 (28 B leaf). TRUNCATING signed divide.
   ⛔⛔ BENCH_DEVIATION, DELIBERATE, DO NOT "FIX" BACK. The oracle sets the error and then
   DIVIDES ANYWAY — there is no branch over the `div`:
       40b0  bnez  $5, 0x40c0        ; divisor != 0 ?
       40b8  addiu $2, $zero, -0x125d
       40bc  sw    $2, 0x0($6)       ; *err = -4701
       40c0  div   $zero, $4, $5     ; <-- REACHED ON BOTH PATHS
       40c4  jr    $ra
       40c8  mflo  $2                ; DELAY SLOT
   On MIPS a divide by zero does not trap, so stock merely returns an unpredictable value.
   In C it is UNDEFINED BEHAVIOUR, and GCC is entitled to assume the divisor is non-zero and
   delete the guard we just wrote — which would silently remove the error report as well.
   ⇒ We return 0 instead of dividing. Same class as #171 (a verbatim port would have OOB-read
   an array) and #110's ring-full spin: bounded, documented, one clause.
   RE-EVAL TRIGGER: only if a caller is found that depends on the garbage value. Its single
   oracle call site is optic_ll_mpd_level_to_cf.
   ⚠ NOTE the oracle does NOT clear *err on the success path — the caller's variable keeps
   whatever it held. That IS faithful and is reproduced. */
int32_t optic_div_unround_i32 ( const int32_t a, const int32_t b,
                                enum optic_errorcode *err )
{
	if (b == 0) {
		*err = OPTIC_STATUS_DIV_BY_ZERO;
		return 0;               /* BENCH_DEVIATION: the oracle falls through and divides */
	}

	return a / b;                   /* no *err write on success — oracle-faithful */
}

/*@ #FAITHFUL-PORT 7.5.1 optic_mult_u32, stub @0x408c (36 B) tail-`j`ing to its body @0x3f94.
   ⚠ The stub/body split is why the oracle symbol is 36 B; compare the UNION, not the stub. */
uint32_t optic_mult_u32 ( const uint32_t a, const uint32_t b,
                          enum optic_errorcode *err )
{
	uint32_t p;

	p = a * b;                      /* @3f98 mul — computed BEFORE the zero test */

	/* @3f9c beqz $4: with a == 0 there is nothing to check. */
	if (a != 0) {
		/* @3fa4 divu ; @3fac beq $5,$3 — the magnitude round-trip. */
		if ((p / a) != b) {
			*err = OPTIC_STATUS_MULT_OVERFLOW;
			OPTIC_DEBUG_ERR("multiplication overflow in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 147);	/*@ 7.5.1 @0x3fbc/@0x4010 */
			return 0;
		}
	}

	/* @3fd4-3fe4: sltu $zero,a and sltu $zero,b — UNSIGNED, so these test "!= 0", not
	   "> 0". The arm can therefore never be taken (see the header note). Ported anyway. */
	if ((a != 0) != (b != 0)) {
		if (p != 0) {
			*err = OPTIC_STATUS_MULT_SIGN_LOSS;
			OPTIC_DEBUG_ERR("mult sign loss in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 147);	/*@ 7.5.1 @0x3fe8/@0x4010 */
			return 0;
		}
	}

	*err = OPTIC_STATUS_OK;
	return p;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_shift_u32, stub @0x404c (28 B) -> body @0x3e14.
   A ROUNDING shift: positive s shifts LEFT and checks nothing was discarded; negative s
   shifts RIGHT by -s WITH ROUNDING; s == 0 is the identity.
   ⚠ `s` IS AN int8_t: @0x4050 `seb $5,$5` sits in the stub's branch delay slot, so the
   sign-extension from a byte happens unconditionally. */
uint32_t optic_shift_u32 ( const uint32_t a, const int8_t s,
                           enum optic_errorcode *err )
{
	uint32_t r;

	/* @404c beqz $4 in the STUB: a == 0 -> (0, OK), body never entered. */
	if (a == 0) {
		*err = OPTIC_STATUS_OK;
		return 0;
	}

	if (s > 0) {                            /* @3e18 blez -> fallthrough */
		r = a << s;                     /* @3e20 sllv */
		/* @3e24-3e30: round-trip ((r >> (s-1)) + 1) >> 1 must reproduce a. */
		if ((((r >> (s - 1)) + 1) >> 1) != a) {
			*err = OPTIC_STATUS_SHIFT_OVERFLOW;
			OPTIC_DEBUG_ERR("shift overflow in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 127);	/*@ 7.5.1 @0x3e38/@0x3ea8 */
			return 0;
		}
	} else if (s == 0) {
		r = a;                          /* @3e70 move $2,$4 */
	} else {
		/* @3e5c-3e6c: `nor $2,$zero,$5` is ~s, which for s<0 is (-s)-1, then
		   ((a >> (-s-1)) + 1) >> 1 = round(a / 2^(-s)). */
		r = ((a >> (uint32_t) (~s)) + 1) >> 1;
	}

	/* @3e74 bnez $4 guards the sign-loss arm on a != 0 — always true here because the stub
	   already returned for a == 0, so that arm is unreachable. Not transcribed. */
	*err = OPTIC_STATUS_OK;
	return r;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_shift_i32, stub @0x4030 (28 B) -> body @0x3d50.
   Magnitude rounding-shift, then restore the sign and catch a lost one. */
int32_t optic_shift_i32 ( const int32_t a, const int8_t s,
                          enum optic_errorcode *err )
{
	uint32_t ua, r;
	int32_t res;

	if (a == 0) {                           /* @4030 beqz $4 in the STUB */
		*err = OPTIC_STATUS_OK;
		return 0;
	}

	ua = optic_abs_u32 ( a );               /* @3d50-3d5c sra/xor/subu */

	if (s > 0) {                            /* @3d60 blez */
		r = ua << s;                    /* @3d68 sllv */
		/* @3d6c-3d84: the round-trip uses `srav` (ARITHMETIC) and `sra`, and is compared
		   against a freshly recomputed abs(a) (@3d78-3d80). */
		if (((int32_t) ((((int32_t) r >> (s - 1)) + 1)) >> 1) != (int32_t) ua) {
			*err = OPTIC_STATUS_SHIFT_OVERFLOW;
			OPTIC_DEBUG_ERR("shift overflow in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 117);	/*@ 7.5.1 @0x3d88/@0x3df4 */
			return 0;
		}
	} else if (s == 0) {
		r = ua;                         /* @3da8 beqz $5 -> straight to the sign restore */
	} else {
		/* @3dac-3db8: nor gives ~s = (-s)-1, then srav/+1/sra — arithmetic throughout. */
		r = (uint32_t) ((((int32_t) ua >> (uint32_t) (~s)) + 1) >> 1);
	}

	/* @3dbc bgtz $4 tests the ORIGINAL a, not the shifted magnitude. */
	if (a > 0) {
		*err = OPTIC_STATUS_OK;
		return (int32_t) r;
	}

	res = -(int32_t) r;                     /* @3dc4 negu */
	if (res > 0) {                          /* @3dc8 blez */
		*err = OPTIC_STATUS_SHIFT_SIGN_LOSS;
		OPTIC_DEBUG_ERR("shift sign loss in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 117);	/*@ 7.5.1 @0x3dcc/@0x3df4 */
		return 0;
	}

	*err = OPTIC_STATUS_OK;
	return res;
}

/*@ ------------------------------------------------------------------------------------------
   The two 4.5.0 spellings, kept as thin delegations.

	   ⚠ THIS IS NOT THE FINISHED SHAPE AND THE RESIDUE IS STATED, NOT HIDDEN. The oracle has no
	   `optic_*_div_rounded`; its callers pass `&err` and most propagate it. Ours have no such
	   plumbing, and threading it through touches every remaining caller — a separate patch. Until
	   then these two DISCARD the error code, so the -4701/-4702/-4703 report is raised and then
	   dropped at the boundary. What the delegation DOES buy, at every one of those
	   sites, is the divide-by-zero guard and the overflow-free formulation.
	   ⛔ Do NOT read "discarded" as "diagnostic-only". The memory
	   `diagnostic-only-is-a-conclusion` records exactly this mistake being made in patch 870's
	   header and refuted the same hour. The ERR log still fires inside the helper.
	   ⬜ OWED: migrate the remaining call sites to the three-argument helpers and delete these
	   two. Counted 2026-09-24 (comment-stripped source, definitions excluded): 20 — calc.c 12,
	   mm.c 4, ll_dcdc_core.c 2, ll_dcdc_ddr.c 2 — some of them in functions that are dead. Since W1393
	   every caller of optic_uint_div_rounded is in this file (the ll_dcdc ones went with the SoC rail
	   surface), so it is file-static. */
static uint32_t optic_uint_div_rounded ( uint32_t divident, uint32_t divisor )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	return optic_div_round_u32 ( divident, divisor, &ret );
}

int32_t optic_int_div_rounded ( int32_t divident, int32_t divisor )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	return optic_div_round_i32 ( divident, divisor, &ret );
}

uint16_t optic_shift_temp_back ( const uint16_t temperature )
{
	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzzz1 / W169 §Q2): W169: THE ROUNDING INTERMEDIATE MUST BE 32-BIT.
	   This local was `uint16_t`, so `temperature + 8` WRAPPED and the function returned 0
	   where the oracle returns 4096.
	   The oracle @0x4398 (48 B, 12 instructions) is
	       (uint16_t) optic_div_round_i32 ( a0 & 0xFFFF, 16, &err )
	   with the divisor 16 materialised in the `jal`'s DELAY SLOT (@0x43ac
	   `addiu $5,$zero,0x10`), and `optic_div_round_i32` does its arithmetic in **int32** —
	   so `65535 + 8` is 65543 there and 7 here.
	   ⇒ MEASURED over the whole 16-bit domain: exactly **8 inputs differ**, temperature
	     65528..65535, where ours gives 0 and the oracle gives 4096.
	   ⛔ AND THE FAILURE DIRECTION IS INVERTED, which is why 8 values are worth a patch: the
	     consumers are threshold comparisons (`optic_calc_temperature_index`'s table index and
	     two `bosa_*` readers). 0 K reads as FAR TOO COLD and 4096 K as FAR TOO HOT, so a
	     garbage-high reading picked the OPPOSITE alarm arm from stock. And a raw 65535 is not
	     hypothetical here — it is the value the temperature verbs published in the r194-r198
	     brick signature.
	   ⚠ The `+8` is the ONLY additive term in this function and there is no scaling on either
	     side of it, so the `<<20`/`+64`/`<<5` mis-scaling class cannot arise — stated because
	     that class has cost this project a 64x error and the shape looks similar.
	   ⚠ NOT converted to a call to `optic_div_round_i32`: a named-callee diff shows the oracle
	     calling it here and us not, but the values agree exactly once the width is fixed, and
	     the oracle DISCARDS the error code at this site (it only zeroes the result). Widening
	     the intermediate is the minimal change that makes the two functions equal. */
	uint32_t temp = (uint32_t) temperature +
	                (1u << (OPTIC_FLOAT2INTSHIFT_TEMPERATURE-1));

	return (uint16_t) (temp >> OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
}

enum optic_errorcode optic_float2int ( int32_t float_val,
				       uint8_t shift,
                                       uint16_t dec_factor,
                                       int16_t *ib,
                                       uint16_t *fb )
{
	uint32_t temp;

	if ((ib == NULL) || (fb == NULL))
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-PORT(473 float2int magnitude) — 999zzzzzzzzzzl91, W600 §0x43c8: 7.5.1 stores
	   |v| >> shift (@0x43f4) and the carry (@0x4454) and NEVER negates *ib; the sign goes to an
	   optional 6th out-argument that all 22 oracle callers pass as NULL. Ours negated *ib for a
	   negative input (visible in /proc gainsettings). */
	temp = abs(float_val);
	*ib = (temp >> shift);

	*fb = (temp & ((1<<shift) -1));

	temp = (*fb * dec_factor) + (1<<(shift-1));
	*fb = (temp >> shift);

	if (*fb >= dec_factor) {
		(*ib) ++;
		(*fb) -= dec_factor;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_powerlevel2gainbank ( const enum optic_powerlevel
						 powerlevel,
			              		 enum optic_gainbank *gainbank )
{
	if (gainbank == NULL)
		return OPTIC_STATUS_ERR;

	switch (powerlevel) {
	case OPTIC_POWERLEVEL_0:
		*gainbank = OPTIC_GAINBANK_PL0;
		break;
	case OPTIC_POWERLEVEL_1:
		*gainbank = OPTIC_GAINBANK_PL1;
		break;
	case OPTIC_POWERLEVEL_2:
		*gainbank = OPTIC_GAINBANK_PL2;
		break;
	default:
		return OPTIC_STATUS_ERR;
		break;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_rangecheck_dcdc ( const struct optic_config_range
					     *range,
					     const enum optic_dcdc_type type,
					     const uint16_t dcdc_voltage )
{
	uint16_t min, max;

	switch (type) {
	case OPTIC_DCDC_APD:
		min = range->vapd_min;
		max = range->vapd_max;
		break;
	case OPTIC_DCDC_CORE:
		min = range->vcore_min;
		max = range->vcore_max;
		break;
	case OPTIC_DCDC_DDR:
		min = range->vddr_min;
		max = range->vddr_max;
		break;
	default:
		return OPTIC_STATUS_ERR;
	}

	if (dcdc_voltage < min)
		return OPTIC_STATUS_POOR;

	if (dcdc_voltage > max)
		return OPTIC_STATUS_POOR;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_rangecheck_itemp_nom ( const struct
						  optic_config_range *range,
					          const uint16_t itemp_nom )
{
	/* 999zzzzm rangecheck_checked_shift — see optic_rangecheck_etemp_corr above for the
	   full oracle decode. Same shape, reading the tabletemp_intnom_* pair. */
	enum optic_errorcode sret = OPTIC_STATUS_OK;
	uint16_t itemp_nom_min = 0;
	uint16_t itemp_nom_max = 0;

	if (range->tabletemp_intnom_min != 0) {
		itemp_nom_min = (uint16_t) optic_shift_u32 (
				range->tabletemp_intnom_min,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	if (range->tabletemp_intnom_max != 0) {
		itemp_nom_max = (uint16_t) optic_shift_u32 (
				range->tabletemp_intnom_max,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	if (itemp_nom < itemp_nom_min)
	     	return OPTIC_STATUS_INTTEMP_UNDERRUN;

	if (itemp_nom > itemp_nom_max)
	     	return OPTIC_STATUS_INTTEMP_OVERFLOW;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_rangecheck_itemp_corr ( const struct
						   optic_config_range *range,
					           const uint16_t itemp_corr )
{
	/* 999zzzzm rangecheck_checked_shift — see optic_rangecheck_etemp_corr above for the
	   full oracle decode. Same shape, reading the tabletemp_intcorr_* pair. */
	enum optic_errorcode sret = OPTIC_STATUS_OK;
	uint16_t itemp_corr_min = 0;
	uint16_t itemp_corr_max = 0;

	if (range->tabletemp_intcorr_min != 0) {
		itemp_corr_min = (uint16_t) optic_shift_u32 (
				range->tabletemp_intcorr_min,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	if (range->tabletemp_intcorr_max != 0) {
		itemp_corr_max = (uint16_t) optic_shift_u32 (
				range->tabletemp_intcorr_max,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	if (itemp_corr < itemp_corr_min)
	     	return OPTIC_STATUS_INTTEMP_UNDERRUN;

	if (itemp_corr > itemp_corr_max)
	     	return OPTIC_STATUS_INTTEMP_OVERFLOW;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_rangecheck_etemp_nom ( const struct
						  optic_config_range *range,
					          const uint16_t etemp_nom,
					          uint16_t *temp_index )
{
	/* 999zzzzm rangecheck_checked_shift — see optic_rangecheck_etemp_corr above for the
	   full oracle decode. Same shape, reading the tabletemp_extnom_* pair. */
	enum optic_errorcode sret = OPTIC_STATUS_OK;
	uint16_t etemp_nom_min = 0;
	uint16_t etemp_nom_max = 0;

	if (range->tabletemp_extnom_min != 0) {
		etemp_nom_min = (uint16_t) optic_shift_u32 (
				range->tabletemp_extnom_min,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	if (range->tabletemp_extnom_max != 0) {
		etemp_nom_max = (uint16_t) optic_shift_u32 (
				range->tabletemp_extnom_max,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	/*@ #FAITHFUL-999zzzb: write the out-param on the error paths, exactly as 7.5.1 does.
	   ORACLE optic_rangecheck_etemp_nom @0x45d4 — byte-for-byte the same shape as
	   optic_rangecheck_etemp_corr, reading the range pair at +0x04/+0x06 instead of
	   +0x00/+0x02. ⇒ The instruction-level evidence, and the reason this matters for one of
	   our documented deviations, is on optic_rangecheck_etemp_corr FURTHER DOWN this file. */
	if (etemp_nom < etemp_nom_min) {
		if (temp_index != NULL)
			*temp_index = 0;
		/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§15): oracle @0x46ec, level 2 ($LC10 fmt, $LC11 msg), AFTER the out-param
		   store @0x4684; the K values are optic_div_round_i32(raw, 16), which on a u16 equals our
		   (raw + 8) >> 4 helper (the oracle's div-error arm substitutes 0 and is unreachable here). */
		OPTIC_DEBUG_ERR("%s (%d --> %dK), use %d --> %dK",
				"ext temperature is too low!", etemp_nom,
				optic_shift_temp_back ( etemp_nom ), etemp_nom_min,
				optic_shift_temp_back ( etemp_nom_min ));
	     	return OPTIC_STATUS_EXTTEMP_UNDERRUN;
	}

	if (etemp_nom > etemp_nom_max) {
		if (temp_index != NULL)
			*temp_index = range->tabletemp_extnom_max -
			              range->tabletemp_extnom_min;
		/*@ #FAITHFUL-999zzzzzzzzzzh1: oracle @0x4780, $LC12, after the store @0x4718 */
		OPTIC_DEBUG_ERR("%s (%d --> %dK), use %d --> %dK",
				"ext temperature is too high!", etemp_nom,
				optic_shift_temp_back ( etemp_nom ), etemp_nom_max,
				optic_shift_temp_back ( etemp_nom_max ));
	     	return OPTIC_STATUS_EXTTEMP_OVERFLOW;
	}

	if (temp_index != NULL) {
		*temp_index = optic_shift_temp_back ( etemp_nom ) -
			      range->tabletemp_extnom_min;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_rangecheck_etemp_corr ( const struct
						   optic_config_range *range,
					           const uint16_t etemp_corr,
					           uint16_t *temp_index )
{
	/*@ 999zzzzm rangecheck_checked_shift — THE BOUND SHIFT GOES THROUGH THE CHECKED HELPER IN
	   7.5.1 AND WAS A BARE `<<' HERE (for a u16 bound the check can never fail — see below).
	   All four optic_rangecheck_*temp_* functions share one shape in the oracle, and each bound
	   goes through the CHECKED helper with its own zero-guard and its own error return. Decoded
	   from optic_rangecheck_itemp_corr @0x4524 (176 B, the smallest of the four, so the shape is
	   not obscured by the diagnostic paths the etemp pair also carries):
	     453c  lhu  $4, 0x8($4)        ; min_raw = range->[+0x8]
	     4540  bnez $4, 0x4554         ; ZERO-GUARD: skip the shift when the bound is 0
	     4548  sw   $zero, 0x10($sp)   ;   err = 0 (the guarded arm uses 0 directly)
	     4554  addiu $5, $zero, 0x4    ; shift count = 4 = OPTIC_FLOAT2INTSHIFT_TEMPERATURE
	     4558  jal  0x3e14             ; = optic_shift_u32 (the shared body behind the FUNC stub;
	                                   ;   named by CLAUDE.md's checked-arithmetic dictionary)
	     455c  addiu $6, $sp, 0x10     ; DELAY SLOT: &err
	     4568  bnez $2, 0x45c0         ; ERROR -> return it, straight to the epilogue
	     4574  lhu  $4, 0xa($16)       ; ...then the same three steps for max_raw
	     45a0  sltu $18, $17, $18      ; itemp < min  -> -0xfa6 (INTTEMP_UNDERRUN)
	     45a8  sltu $17, $2,  $17      ; itemp > max  -> -0xfa7 (INTTEMP_OVERFLOW)
	     45b4  movz $2, $zero, $17     ; otherwise 0
	   ⇒ The comparison logic and both error codes were ALREADY correct here; only the shift was
	   unchecked. optic_shift_u32 reports -4706 (shift sign loss) / -4707 (shift overflow) from the
	   oracle's own .rodata __func__ strings, but NEITHER CAN FIRE HERE: its overflow test is a
	   32-BIT round trip (@0x3e20-0x3e34, `sllv`/`srlv`/`beq`), and a u16 bound (`lhu`) << 4 always
	   fits in 32 bits (the shift count is +4, so only the left-shift arm runs). What happens to a bound above 4095 K is a SILENT 16-bit truncation of bound << 4, on
	   both sides (the (uint16_t) cast here; oracle `andi $18,$18,0xffff' @0x4570 and
	   `andi $2,$3,0xffff' @0x459c). So the checked call adds no reachable return code.
	   ⚠ THE ZERO-GUARD IS BEHAVIOURALLY REDUNDANT AND IS PORTED ANYWAY: 0 << 4 == 0, so the
	   guarded and unguarded results agree. It is kept because it is what decides whether the
	   CHECKED CALL HAPPENS AT ALL, and a helper that reports an error is not a pure function of
	   its result — dropping the guard would let a 0 bound produce a call stock never makes.
	   #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§14/§15): the etemp pair's DIAGNOSTIC paths are ported below. The oracle's
	   etemp_corr/etemp_nom are 536 B against our 112 B because each carries two level-2
	   optic_debug_print calls plus four optic_div_round_i32(x, 16) whole-Kelvin conversions for
	   their arguments. This is the family behind the r194->r198 1012-line flood -- but that flood
	   was a WRONG INPUT (the temperature_ext seed, closed by 999zzzzzzzzzzd8/d9, DEVIATIONS B14):
	   with the correct input the lines fire only on a genuinely out-of-range case temperature,
	   once per call, exactly as stock's dmesg does. Level 2 = ERR, which mod_optic prints. */
	enum optic_errorcode sret = OPTIC_STATUS_OK;
	uint16_t etemp_corr_min = 0;
	uint16_t etemp_corr_max = 0;

	if (range->tabletemp_extcorr_min != 0) {
		etemp_corr_min = (uint16_t) optic_shift_u32 (
				range->tabletemp_extcorr_min,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	if (range->tabletemp_extcorr_max != 0) {
		etemp_corr_max = (uint16_t) optic_shift_u32 (
				range->tabletemp_extcorr_max,
				OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
		if (sret != OPTIC_STATUS_OK)
			return sret;
	}

	/*@ #FAITHFUL-999zzzb: 7.5.1 WRITES THE OUT-PARAM ON BOTH ERROR PATHS. We returned without
	   touching it, leaving the caller holding whatever was already in that variable.
	       ORACLE optic_rangecheck_etemp_corr @0x47ec (range pair at +0x00/+0x02):
	         4894  beqz $18, 0x48a0      ; out == NULL -> skip the store
	         489c  sh   $zero, 0x0($18)  ; UNDERRUN: *out = 0
	         490c / 4910                 ; return -0xfa8 = -4008
	         491c  beqz $18, 0x4934      ; out == NULL -> skip
	         4924  lhu  $3, 0x2($16)     ; max_raw  (the range ptr is still live here — it is
	         4928  lhu  $2, 0x0($16)     ; min_raw   only clobbered at 0x4934, AFTER both loads)
	         492c  subu $2, $3, $2
	         4930  sh   $2, 0x0($18)     ; OVERFLOW: *out = max_raw - min_raw
	         49a0 / 49a4                 ; return -0xfa9 = -4009
	   Both stores are guarded ONLY by `out != NULL`. So stock leaves a BOUNDED table index
	   behind on every rejection: row 0 at the bottom, the LAST valid row at the top. Note the
	   subtraction is of the RAW whole-Kelvin bounds, not the shifted ones.

	   ⭐ AND THIS REFUTES THE PREMISE OF ONE OF OUR DOCUMENTED DELIBERATE DEVIATIONS.
	   `drv_optic_mpd.c`'s `uint16_t temp_index = 0;` was justified there by "…returns
	   EXTTEMP_UNDERRUN / EXTTEMP_OVERFLOW *WITHOUT WRITING* its out-parameter" — which was true
	   of OUR code (that is the divergence being fixed here) and false of the oracle.
	   ⚠ The oracle's only exits that leave *out untouched are the two early `optic_shift_u32'
	   error returns (0x4844 / 0x487c), and those cannot fire for a u16 bound (see the
	   header of this function). So every reachable path writes *out, on both sides,
	   and the `= 0' initialisers in our callers guard nothing reachable — belt and braces,
	   harmless, not a deviation. */
	if (etemp_corr < etemp_corr_min) {
		if (temp_index != NULL)
			*temp_index = 0;
		/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§14): oracle @0x4904 ($LC10/$LC11, level 2), after the store @0x489c */
		OPTIC_DEBUG_ERR("%s (%d --> %dK), use %d --> %dK",
				"ext temperature is too low!", etemp_corr,
				optic_shift_temp_back ( etemp_corr ), etemp_corr_min,
				optic_shift_temp_back ( etemp_corr_min ));
	     	return OPTIC_STATUS_EXTTEMP_UNDERRUN;
	}

	if (etemp_corr > etemp_corr_max) {
		if (temp_index != NULL)
			*temp_index = range->tabletemp_extcorr_max -
			              range->tabletemp_extcorr_min;
		/*@ #FAITHFUL-999zzzzzzzzzzh1: oracle @0x4998 ($LC12), after the store @0x4930 */
		OPTIC_DEBUG_ERR("%s (%d --> %dK), use %d --> %dK",
				"ext temperature is too high!", etemp_corr,
				optic_shift_temp_back ( etemp_corr ), etemp_corr_max,
				optic_shift_temp_back ( etemp_corr_max ));
	     	return OPTIC_STATUS_EXTTEMP_OVERFLOW;
	}

	if (temp_index != NULL) {
		*temp_index = optic_shift_temp_back ( etemp_corr ) -
			      range->tabletemp_extcorr_min;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_calc_pn_gain_sel ( struct optic_control *p_ctrl )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config *config = &(p_ctrl->config);
	struct optic_measurement *measure = &(cal->measurement);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t shift, i;
	uint32_t temp;
	int16_t um_max;

	/** Um_max [mV] = pnR[Ohm] * pnISrc[mA] + Temp_max_nom(K) / TScalref (K/mV)
                        = pnR >> OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE * pnISrc[uA]/1000
                          + Temp_max_nom / TScalref >> OPTIC_FLOAT2INTSHIFT_TSCALREF
	    Um_max [mV] = pnR * pnISrc [uA]/1000 >> OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE
	                  + Temp_max_nom << OPTIC_FLOAT2INTSHIFT_TSCALREF / TScalref

	    store Um_max[V] with << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE

	    shift: OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE - OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE
	    Um_max [V] = pnR * pnISrc [uA]/1000 << shift / 1000
	                  + Temp_max_nom << (OPTIC_FLOAT2INTSHIFT_TSCALREF+OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE)/1000 / (TScalref)

  	*/
	temp = config->measurement.pn_r;

	switch (config->measurement.pn_iref) {
	case OPTIC_IREF_20UA:
		temp *= 20;
		break;
	case OPTIC_IREF_100UA:
		temp *= 100;
		break;
	case OPTIC_IREF_400UA:
		temp *= 400;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	shift = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE -
	        OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE;

	/*@ #FAITHFUL (W52 PART 2, oracle optic_calc_pn_gain_sel @0x4a04): SEVEN checked calls,
	   alternating div_round_i32 / shift_u32, with TWO 16-BIT TRUNCATIONS between them. Ours
	   made four UNSIGNED wrapper divides, wrote every shift as `* (1 << k)`, and dropped both
	   truncations. All four shift amounts were confirmed against our own constants before
	   writing this: oracle $5 = 3 / 14 / 11 at 0x4a98 / 0x4ae0 / 0x4b24, and
	   VOLTAGE_FINE(14) - RESISTOR_FINE(11) = 3, VOLTAGE_FINE = 14, RESISTOR_FINE = 11.
	   ⚠ SIGNED, not unsigned: the oracle calls optic_div_round_i32 at all four sites (0x4a7c,
	   0x4ac0, 0x4b08, 0x4b4c). Identical on non-negative operands, but the signed helper also
	   reports -4702 `div sign loss`, which the unsigned one has no arm for.
	   🔴 THE UNFUSING IS THE POINT, NOT COSMETIC. Ours computed `div(A << 3, 1000)` in ONE
	   expression; the oracle does the shift, CHECKS it, TRUNCATES to 16 bits, and only then
	   divides. Fusing hides both the check and the truncation -- the same shape as 999zzzz9,
	   where two chains with the same total shift were not interchangeable. */

	/* -> mV.  Step 1: the multiply above is INLINE in the oracle too (W52's exhaustive
	   addiu census finds no mult helper in this function). */
	temp = optic_div_round_i32 ( (int32_t) temp, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ 🔴 TRUNCATION 1 of 2 -- oracle 4a90 `andi $4,$4,0xffff`, in the DELAY SLOT of the
	   4a8c `bnez`, so it executes on the way to the shift regardless. Without it the <<3
	   operand is the full 32-bit A. */
	temp = temp & 0xffff;

	temp = optic_shift_u32 ( temp, (int8_t) shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*  -> V */
	temp = optic_div_round_i32 ( (int32_t) temp, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ⚠ THE ORACLE STORES THIS BEFORE ITS ERROR CHECK (4ac8 `sh $2,0x170($16)` precedes the
	   4acc `lw` / 4ad0 `bnez`), so on a failure of THIS call stock has already written the
	   field. We match by storing here rather than after the check above. voltage_offset_pn is
	   uint16_t, matching the oracle's `sh` write and `lhu` read-back at 4b64. */
	measure->voltage_offset_pn = temp;

	/*  -> V.  Steps 4-5: shift THEN divide, each checked separately. */
	temp = optic_shift_u32 ( config->range.tabletemp_extnom_max,
	                         OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_i32 ( (int32_t) temp, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ 🔴 TRUNCATION 2 of 2 -- oracle 4b1c `andi $4,$3,0xffff`, again in a `bnez` delay slot.
	   W52 measured the consequence: E legitimately reaches 1,073,725 and 7.5.1 keeps 51,325.
	   ⚠ For OUR realistic inputs it is benign -- tabletemp_extnom_max is a temperature in K
	   (~350), so E is about 5,866 and no bits are lost -- but the truncation is what stock
	   does, and the input is config-supplied, so the benign case is not the only case. */
	temp = temp & 0xffff;

	temp = optic_shift_u32 ( temp, OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ Step 7: the divisor is a FIELD, not a literal (oracle 4b48 `lhu $5,0x658($16)`), so
	   this is the one site in the chain where -4701 is genuinely reachable -- tscal_ref is
	   config-supplied and an unprogrammed 0 lands here. */
	temp = optic_div_round_i32 ( (int32_t) temp,
	                             (int32_t) config->measurement.tscal_ref, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	um_max = measure->voltage_offset_pn + temp;

	/** Um_max * gain_factor < 0,5 V
            Um_max [V] * gain_factor [/4] < 2 V << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
        i = OPTIC_GAIN_SELECTOR_MAX-1;

        while ((i > 0) && ((um_max * measure->gain[i].factor) >=
                           (2 << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE))) {
		i --;
	}
	measure->gain_selector_pn = i;

	/* the oracle returns its err slot; on the success path that is 0 (W52 2.4, every one of
	   the seven calls returns the slot verbatim through the two epilogue entries). */
	return ret;
}

static enum optic_errorcode optic_calc_table_get ( struct optic_control *p_ctrl,
                                       	           const enum optic_tabletype
                                       	           type,
                                	     	   uint16_t *tabledepth,
                                	     	   uint8_t *type_index,
						   struct
						   optic_table_temperature_corr
						   **table_corr,
						   struct
						   optic_table_temperature_nom
						   **table_nom )
{
	struct optic_config_range *range = &(p_ctrl->config.range);

	if ((type >= OPTIC_TABLETYPE_TEMP_CORR_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_CORR_MAX)) {
	    	if (type_index != NULL)
	    		*type_index = type - OPTIC_TABLETYPE_TEMP_CORR_MIN;
	    	if (tabledepth != NULL)
			*tabledepth = range->tabletemp_extcorr_max + 1 -
				      range->tabletemp_extcorr_min;
	    	if (table_corr != NULL)
			*table_corr = p_ctrl->table_temperature_corr;
	    	if (table_nom != NULL)
	    		*table_nom = NULL;
	} else
	if ((type >= OPTIC_TABLETYPE_TEMP_NOM_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_NOM_MAX)) {
	    	if (type_index != NULL)
	    		*type_index = type - OPTIC_TABLETYPE_TEMP_NOM_MIN;
	    	if (tabledepth != NULL)
			*tabledepth = range->tabletemp_extnom_max + 1 -
				      range->tabletemp_extnom_min;
	    	if (table_corr != NULL)
			*table_corr = NULL;
	    	if (table_nom != NULL)
	    		*table_nom = p_ctrl->table_temperature_nom;
	} else
		return OPTIC_STATUS_POOR;

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_calc_table_addr ( struct optic_control
						    *p_ctrl,
						    const  enum optic_tabletype
						    type,
						    const uint16_t temp_index,
						    const uint16_t offset,
					            ulong_t *addr )
{
	struct optic_config_range *range = &(p_ctrl->config.range);
	if (addr == NULL)
		return OPTIC_STATUS_ERR;

	switch (type) {
	case OPTIC_TABLETYPE_IBIASIMOD:
	case OPTIC_TABLETYPE_VAPD:
	case OPTIC_TABLETYPE_MPDRESP:
		if (temp_index > (range->tabletemp_extcorr_max -
		                  range->tabletemp_extcorr_min))
			return OPTIC_STATUS_POOR;
		*addr = (ulong_t) &(p_ctrl->table_temperature_corr[temp_index])
		        + offset;
		break;
	case OPTIC_TABLETYPE_TEMPTRANS:
		if (temp_index > (range->tabletemp_extnom_max -
		                  range->tabletemp_extnom_min))
			return OPTIC_STATUS_POOR;
		*addr = (ulong_t) &(p_ctrl->table_temperature_nom[temp_index])
		        + offset;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

static bool optic_calc_interpolation_need ( struct optic_control *p_ctrl,
					    const enum optic_tabletype type,
					    const uint16_t temp_index )
{
	uint16_t tabledepth;
	uint8_t type_index;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;

	switch (type) {
	case OPTIC_TABLETYPE_IBIASIMOD:
	case OPTIC_TABLETYPE_VAPD:
	case OPTIC_TABLETYPE_TEMPTRANS:
		if (optic_calc_table_get ( p_ctrl, type, &tabledepth,
					   &type_index, &table_corr,
					   &table_nom ) != OPTIC_STATUS_OK)
			return false;

		if (temp_index >= tabledepth)
			return false;

		if (table_corr != NULL) {
			if (table_corr[temp_index].quality[type_index]
			    == OPTIC_TABLEQUAL_INITIAL)
				return true;
			if (table_corr[temp_index].quality[type_index]
			    == OPTIC_TABLEQUAL_INTERP)
				return true;
		}

		if (table_nom != NULL) {
			if (table_nom[temp_index].quality[type_index]
			    == OPTIC_TABLEQUAL_INITIAL)
				return true;
			if (table_nom[temp_index].quality[type_index]
			    == OPTIC_TABLEQUAL_INTERP)
				return true;
		}

		break;
	default:
		return false;
	}

	return false;
}

static bool optic_calc_fixsetting_need ( struct optic_control *p_ctrl,
					 const enum optic_tabletype type,
					 const uint16_t temp_index )
{
	uint16_t tabledepth;
	uint8_t type_index;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;

	/*@ #FAITHFUL-PORT(999zzzzzzzz1): THE ORACLE'S PREDICATE HAS **NO TYPE SWITCH**, and
	   ours had one whose single arm is unreachable — so this returned false for every
	   caller and GCC deleted the whole body of optic_fill_table_const (ours 208 B vs
	   the oracle's 456).

	   `OPTIC_TABLETYPE_MPDRESP` is 8, and our own enum marks everything >= 7 as having
	   NO 7.5.1 counterpart ("deliberately ABOVE OPTIC_TABLETYPE_INTERN_MAX"). The one
	   caller, optic_complete_table, never passes it. So the guard was provably false.

	   ORACLE, inlined in optic_fill_table_const @0x4E98 and decoded instruction by
	   instruction:
	     4f40  jal   anon@0x3938        ; optic_calc_table_get(...)
	     4f48  bnez  $2, next_i         ; error -> skip this index
	     4f50  sltu  $2, $16, $2        ; i < tabledepth ?
	     4f54  beqz  -> next_i
	     4f5c  beqz  corr, 0x4f80       ; corr NULL -> fall through to the NOM arm
	     4f64  sll   $4, $16, 0x5       ;   corr stride (theirs 32, ours 40 -- internal)
	     4f70  lbu   $3, 0x1c($2)       ;   corr[i].quality[type_index]
	     4f78  beq   $3, 1 -> WRITE     ;   == OPTIC_TABLEQUAL_INITIAL
	     4f80  lw    $2, nom
	     4f84  beqz  $2, next_i         ; nom NULL -> skip
	     4f8c  sll   $4, $16, 0x2       ;   nom stride 4 (ours matches exactly)
	     4f98  lbu   $3, 0x2($2)        ;   nom[i].quality[type_index]
	     4fa0  bne   $3, 1 -> next_i
	     4fa8  j     WRITE
	   ⇒ table_get OK && i < tabledepth && (corr INITIAL || nom INITIAL).

	   🔴 THE `table_nom` ARM WAS MISSING ENTIRELY, not just gated — restored here.
	   ⚠ THE STRUCT STRIDE DIFFERS AND IT IS HARMLESS, checked before unblocking this:
	   the oracle strides `optic_table_temperature_corr` by 32 with quality at +0x1c;
	   ours is 40 B with quality at +0x24. That is INTERNAL — the table is
	   optic_malloc'd at runtime from our own `sizeof` (drv_optic_goi.c), it is declared
	   in the kernel-private drv_optic_common.h and NOT in the wire header, and every
	   access in our tree goes through offsetof/sizeof. It is never parsed from
	   goi_config and never copied to userland, so nothing observes the layout but us.
	   The `nom` struct is 4 B on both sides, which is the cross-check: a systematic
	   bias would have moved it too. */
	if (optic_calc_table_get ( p_ctrl, type, &tabledepth,
				   &type_index, &table_corr,
				   &table_nom ) != OPTIC_STATUS_OK)
		return false;

	if (temp_index >= tabledepth)
		return false;

	if (table_corr != NULL &&
	    table_corr[temp_index].quality[type_index]
			== OPTIC_TABLEQUAL_INITIAL)
		return true;

	if (table_nom != NULL &&
	    table_nom[temp_index].quality[type_index]
			== OPTIC_TABLEQUAL_INITIAL)
		return true;

	return false;
}

static enum optic_errorcode optic_calc_write ( uint8_t size,
					       ulong_t addr_dest,
					       ulong_t addr_src,
					       int32_t offset )
{
	uint32_t base = 0;

	if (addr_src != 0) {
		switch (size) {
		case 1:
			base = *((uint8_t*) addr_src);
			break;
		case 2:
			base = *((uint16_t*) addr_src);
			break;
		case 4:
			base = *((uint32_t*) addr_src);
			break;
		default:
			OPTIC_DEBUG_ERR("size not supported: %d", size);
			return OPTIC_STATUS_POOR;
		}
	}

	/*@ #FAITHFUL-PORT(999zzzzzzzzzzj6), W404 CAL-12: every width writes, with or without a source — the
	   oracle's 1-byte arm with a source is `lbu $2,0x0($6)` @0x3b8c then `addu`/`sb $7,0x0($5)`
	   @0x3bbc-0x3bc0. Until r551 the 1-byte case stored only when addr_src == 0, so table completion
	   never border-filled or interpolated vapd.sat. */
	switch (size) {
	case 1:
		*((uint8_t*) addr_dest) = (uint8_t) (base + offset);
		break;
	case 2:
		*((uint16_t*) addr_dest) = (uint16_t) (base + offset);
		break;
	case 4:
		*((uint32_t*) addr_dest) = (uint32_t) (base + offset);
		break;
	default:
		OPTIC_DEBUG_ERR("size not supported: %d", size);
		return OPTIC_STATUS_POOR;
	}
	return OPTIC_STATUS_OK;
}


static enum optic_errorcode optic_calc_ipol ( uint8_t size,
					      ulong_t addr_last,
					      ulong_t addr_next,
					      uint16_t index,
					      uint16_t index_last,
					      uint16_t index_next,
					      int32_t *diff )
{
	int32_t ipol_d, ipol_r;
	uint16_t index_diff = index_next - index_last;

	if (diff == NULL)
		return OPTIC_STATUS_ERR;

	if ((addr_last == 0) || (addr_next == 0))
		return OPTIC_STATUS_ERR;

	if ((index_last >= index) || (index >= index_next)) {
		OPTIC_DEBUG_ERR("index_last=%d, index=%d, index_next=%d",
		  		index_last, index, index_next);
		return OPTIC_STATUS_POOR;
	}

	switch (size) {
	case 1:
		ipol_d = (*((uint8_t*) addr_next) -
		          *((uint8_t*) addr_last)) / (index_diff);
		ipol_r = (*((uint8_t*) addr_next) -
		          *((uint8_t*) addr_last)) % (index_diff);
		break;
	case 2:
		ipol_d = (*((uint16_t*) addr_next) -
		          *((uint16_t*) addr_last)) / (index_diff);
		ipol_r = (*((uint16_t*) addr_next) -
		          *((uint16_t*) addr_last)) % (index_diff);
		break;
	case 4:
		ipol_d = (*((uint32_t*) addr_next) -
		          *((uint32_t*) addr_last)) / (index_diff);
		ipol_r = (*((uint32_t*) addr_next) -
		          *((uint32_t*) addr_last)) % (index_diff);
		break;
	default:
		OPTIC_DEBUG_ERR("size not supported: %d", size);
		return OPTIC_STATUS_POOR;
	}

	/*@ #FAITHFUL-FIX(ipol remainder) — W404 CAL-13, user D9 2026-09-24.  Oracle anon@0x37c0,
	   0x38c4-0x38f4 / 0x3900-0x3918: falling arm k*d - (r*k)/n, then -1 when 2|r| >= n; rising arm
	   k*d + (r*k)/n, then +1 when 2r >= n (d, r = (next-last) / % n, k = index - index_last).  With C's
	   truncating divide r carries the dividend's sign, so on a FALLING segment the remainder term was
	   subtracted twice over (-7 over n=4 at k=3: true -5.25, stock -2), and on both arms the rounding keyed
	   on r instead of on the remainder of r*k (7/4 at k=3: true 5.25, stock 6).  Now both arms are
	   k*d + (r*k)/n rounded half away from zero on (r*k) % n — the oracle's own rounding convention
	   (optic_div_round_*).  Exact segments (r == 0) are unchanged; so is the 32-bit r*k product.
	   DEVIATIONS §C `ipol remainder`. */
	if ((ipol_d < 0) || (ipol_r < 0)) {
		*diff = ipol_d * (index-index_last) +
			ipol_r * (index-index_last) / (index_diff);
		if (abs(ipol_r * (index-index_last) % (index_diff)) * 2 >=
		    (index_diff))
			(*diff) --;
	} else {
		*diff = ipol_d * (index-index_last) +
		        ipol_r * (index-index_last) / (index_diff);
		if ((ipol_r * (index-index_last) % (index_diff)) * 2 >=
		    (index_diff))
			(*diff) ++;
	}

	return OPTIC_STATUS_OK;
}


static enum optic_errorcode optic_fill_table_border (
					struct optic_control *p_ctrl,
					const enum optic_tabletype type,
					const uint16_t temp_index,
					const uint8_t size,
					ulong_t addr_dest,
					ulong_t addr_ref )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t tabledepth;
	uint8_t type_index;
	struct optic_config_range *range = &(p_ctrl->config.range);
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;

	if (addr_dest == 0)
		return OPTIC_STATUS_ERR;

	ret = optic_calc_table_get ( p_ctrl, type, &tabledepth,
					   &type_index, &table_corr,
					   &table_nom );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (temp_index >= tabledepth)
		return OPTIC_STATUS_POOR;

	switch (type) {
	case OPTIC_TABLETYPE_IBIASIMOD:
	case OPTIC_TABLETYPE_VAPD:
		ret = optic_calc_write ( size, addr_dest, addr_ref, 0 );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if (table_corr != NULL)
			table_corr[temp_index].quality[type_index] =
							OPTIC_TABLEQUAL_BORDER;
		break;
	case OPTIC_TABLETYPE_TEMPTRANS:
		ret = optic_calc_write ( size, addr_dest, 0, temp_index +
					       range->tabletemp_extnom_min );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if (table_nom != NULL)
			table_nom[temp_index].quality[type_index] =
							OPTIC_TABLEQUAL_FIXSET;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return ret;
}

/**
	Fill gaps in temperature table by interpolation and
	reusing border values.

	/param ipol_lb   lower border value: lowest defined value
	/param ipol_ub   upper border value: highest defined value

*/
enum optic_errorcode optic_fill_table_ipol ( struct optic_control *p_ctrl,
                                       	     const enum optic_tabletype type,
                                	     const uint16_t offset,
                                	     const uint8_t size,
                                	     const uint16_t ipol_lb,
                                	     const uint16_t ipol_ub )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;
	uint16_t i, tabledepth, last=0, next=0;
	ulong_t addr_lb, addr_ub, addr_last = 0, addr_next = 0, addr;
	int32_t diff;
	uint8_t type_index;

	ret = optic_calc_table_get ( p_ctrl, type, &tabledepth,
					   &type_index, &table_corr,
					   &table_nom );
	if (ret != OPTIC_STATUS_OK)
		return ret;


	if (optic_calc_interpolation_need ( p_ctrl, type, ipol_lb ) == true) {
		OPTIC_DEBUG_ERR("low-temp value not measured/*polated (%d)",
				type);
		return OPTIC_STATUS_ERR;
	}

	if (optic_calc_interpolation_need (p_ctrl, type, ipol_ub ) == true) {
		/* TEXTPARITY-751-OPTIC: ONE space between the first two words; ours had
		   two. The message text itself contains a slash-star sequence, so it
		   must NOT be quoted inside a block comment -- doing that is an error
		   under -Werror=comment, which is how the first attempt at this patch
		   failed to compile. */
		OPTIC_DEBUG_ERR("high-temp value not measured/*polated (%d %d)",
				 type, ipol_ub);
		return OPTIC_STATUS_ERR;
	}

	/* ipol_lb / ipol_ub really defined? */
	ret = optic_calc_table_addr ( p_ctrl, type, ipol_lb, offset,
	                                    &addr_lb );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_calc_table_addr ( p_ctrl, type, ipol_ub, offset,
	                                    &addr_ub);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	for (i=0; i<tabledepth; i++) {
		ret = optic_calc_table_addr ( p_ctrl, type, i, offset,
	                                    	    &addr);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if (i < ipol_lb) {
			/* fill lower undefined band */
			ret = optic_fill_table_border ( p_ctrl, type, i,
							size, addr, addr_lb );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else
		if (i > ipol_ub) {
			/* fill upper undefined band */
			ret = optic_fill_table_border ( p_ctrl, type, i,
							size, addr, addr_ub );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			/* search for gaps and interpolate lineary */
			if (optic_calc_interpolation_need ( p_ctrl, type, i )) {
				/* search for next defined value */
				next = i;
				do {
					next++;
				}
				while (optic_calc_interpolation_need ( p_ctrl,
								type, next ));

				ret = optic_calc_table_addr ( p_ctrl,
						type, next, offset, &addr_next);
				if (ret != OPTIC_STATUS_OK)
					return ret;

				/* interpolate lineary */
				ret = optic_calc_ipol ( size, addr_last,
					    addr_next, i, last, next, &diff );
				if (ret != OPTIC_STATUS_OK)
					return ret;

				/* set value */
				ret = optic_calc_write ( size, addr,
							addr_last, diff );
				if (ret != OPTIC_STATUS_OK)
					return ret;

				if (table_corr != NULL)
					table_corr[i].quality[type_index] =
							OPTIC_TABLEQUAL_INTERP;
				if (table_nom != NULL)
					table_nom[i].quality[type_index] =
							OPTIC_TABLEQUAL_INTERP;
			}
			else {
				addr_last = addr;
				last = i;
			}
		}
	}
	return ret;
}

/**
	Fill gaps in temperature table with constant values.
*/
enum optic_errorcode optic_fill_table_const ( struct optic_control *p_ctrl,
                                       	      const enum optic_tabletype type,
                                	      uint16_t offset,
                                	      uint8_t size,
                                	      int32_t val )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;
	ulong_t addr;
	uint16_t i, tabledepth;
	uint8_t type_index;

	ret = optic_calc_table_get ( p_ctrl, type, &tabledepth,
					   &type_index, &table_corr,
					   &table_nom );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	for (i=0; i<tabledepth; i++) {
		ret = optic_calc_table_addr ( p_ctrl, type, i, offset,
	                                    	    &addr);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/* search for gaps and set fix value */
		if (optic_calc_fixsetting_need ( p_ctrl, type, i )) {
			/* set value */
			ret = optic_calc_write ( size, addr, 0, val );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			if (table_corr != NULL)
				table_corr[i].quality[type_index] =
							OPTIC_TABLEQUAL_FIXSET;
			if (table_nom != NULL)
				table_nom[i].quality[type_index] =
							OPTIC_TABLEQUAL_FIXSET;
		}
	}

	return ret;
}

enum optic_errorcode optic_calc_ibiasimod ( struct optic_control *p_ctrl )
{
	uint32_t p0[OPTIC_POWERLEVEL_MAX] = {0};
	uint32_t p1[OPTIC_POWERLEVEL_MAX] = {0};
	uint32_t temp;
	uint16_t i, tabletemp_min, tabletemp_max, temp_index;
	uint8_t pl;
	bool valid = true;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t shift = OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY +
	                OPTIC_FLOAT2INTSHIFT_CURRENT;
	uint8_t t = OPTIC_TABLETYPE_IBIASIMOD -
	            OPTIC_TABLETYPE_TEMP_CORR_MIN;
	struct optic_ibiasimod *p_ibiasimod;
	struct optic_laserref *p_laserref;
	struct optic_config_range *range = &(p_ctrl->config.range);
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	tabletemp_min = range->tabletemp_extcorr_min;
	tabletemp_max = range->tabletemp_extcorr_max;

	/*@ ⭐⭐ 999zzzzzzz1 (W99 re-derived from the binary) — THIS FUNCTION HAS NO `pth' TERM.
	   The formulas are, verbatim from the oracle `optic_calc_ibiasimod' @0x5060 (612 B):

	       ibias[pl] = optic_div_round_u32 ( p0[pl], se ) + ith
	       imod[pl]  = optic_div_round_u32 ( p1[pl] - p0[pl], se )

	   🔴 WE SUBTRACTED A `pth' THE ORACLE NEVER COMPUTES, and the whole
	     pth / pth_ref / p_factor / corr_factor apparatus here was 4.5.0 SCAFFOLDING
	     (METHOD 1). Established two independent mechanical ways over the full 612 B:
	       (a) NO MULTIPLY EXISTS in the function. Its only `sll' is `$18 << 5', the
	           32-byte table stride; there is no `mult'/`mul' at all, so
	           `pth = pth_ref * corr_factor' cannot happen. Its three `subu' are
	           @0x5230 (`p1 - p0', the imod numerator), @0x5264 (the ibiasimod_max
	           clamp) and @0x5288 (tail bookkeeping) -- none is `p0 - pth'.
	       (b) THE LOAD CENSUS HAS NO pth AND NO factor[]. Every memory operand in the
	           function: p0 `lh 0x76c($17)', p1 `lh 0x772($17)', se `lhu 0x6($18)',
	           ith `lhu 0x4($18)', quality `lbu 0x1d($18)'/`sb 0x1c($18)', the three
	           maxima `lhu 0x620/0x622/0x626($19)', the two tabletemp bounds
	           `lhu 0x610/0x612($4)', the table pointer `lw 0x784($4)', and the two
	           result stores `sh -0x6($16)'/`sh 0x0($16)'. `config.bosa.pth' is never
	           read and `table[].factor[]' is never touched.
	     The dividend is passed straight through: @0x51e0 `lw $21,0x0($2)' loads
	     `p0[pl]' and @0x51f0 `move $4,$21' is the DELAY SLOT of the div call.

	   ⭐ THE VALIDITY FLAG IS ONE `bool' FOR ALL THREE POWERLEVELS -- register $23,
	     seeded `addiu $23,$zero,0x1' @0x50b8 BEFORE the powerlevel loop and cleared at
	     exactly two sites, each with its own level-2 print:
	       @0x50c8  bgez $4      p0 >= 0        else print $LC15, `move $23,$zero' @0x50dc
	       @0x5120  slt  $4,$4,$2  p0 < p1      else print $LC16, `move $23,$zero' @0x5138
	     Neither failure exits: both fall through and the loop runs all three
	     powerlevels (`bne $16,$2,0x50c4' @0x5178 with $2 = 12, i.e. 3 x 4 bytes).
	     The flag is then tested ONCE PER TEMPERATURE, `bnez $23,0x51a4' @0x518c: clear
	     means `quality[t] = 0' (`sb $zero,0x1c($18)' @0x51a0, the delay slot of
	     `j 0x5274') and the ENTIRE per-temperature computation is skipped.
	   ⇒ A single bad powerlevel invalidates the whole table. We previously marked
	     quality UNKNOWN per (temperature, powerlevel) and still wrote ibias/imod for
	     the failing powerlevel -- a different, more permissive behaviour.

	   ⭐⭐ WHY THE UNSIGNED DIVIDE IS NOW THE CORRECT PAIRING, which is the part a
	     ratchet rejection forced me to work out. The oracle divides with
	     `optic_div_round_u32' at BOTH sites (@0x51ec, @0x522c) -- UNSIGNED -- and that
	     is sound only because the flag proves, for every powerlevel that reaches the
	     temperature loop, `0 <= p0[pl] < p1[pl]'. Our old per-powerlevel gate
	     (`p0[pl] > pth || p0[pl] < 0') deliberately ADMITTED a negative p0, which is
	     why our divide had to be the signed `optic_int_div_rounded'. The gate and the
	     divide are ONE decision: adopting the oracle's gate is what makes the oracle's
	     divide correct, and the `p1[pl] - p0[pl]' unsigned subtraction safe.

	   🔴🔴 AND THE p1 MASK WAS MY OWN BUG, INTRODUCED BY 999zzzzzz8 -- the same
	     "changed what a producer emits without changing the consumer that reads it"
	     shape CLAUDE.md warns about. The oracle compares the RAW sign-extended int16
	     values (`lh' @0x511c then `slt' @0x5120) and only masks p1 AFTERWARDS
	     (`andi $4,$2,0xffff' @0x513c) for the shift. 999zzzzzz8 masked p1 in the
	     pre-loop and left the comparison on the SHIFTED values, so a negative raw p1
	     became a large positive and PASSED a test the oracle FAILS -- computing a
	     garbage imod where stock invalidates the table.
	   ⭐ The mask is in fact provably a NO-OP: `p0 >= 0' and `p0 < p1' together force
	     `p1 > 0', so the masked and unmasked values are equal on every path that
	     reaches the shift. It is the oracle's own dead defensiveness, kept here for
	     shape. What mattered was never the mask -- it was doing the comparison on the
	     RAW values BEFORE it.

	   ⚠ Both shift sites and both divide sites EARLY-RETURN their checked-helper
	     status, and the oracle does the same: `bnez $4,0x5290' @0x5110 and @0x5168
	     (shift) and `bnez $4,0x5290'/`bnez $4,0x5294' @0x5204/@0x5238 (divide) all
	     land in the epilogue, which returns that status via `move $2,$4' @0x52b8. The
	     0x5294 target is not a second epilogue -- it is 0x5290 with `lw $ra,0x5c($sp)'
	     hoisted into the branch's delay slot @0x523c.
	     ⇒ This CORRECTS the note 999zzzzzz8 left here, which claimed the oracle has no
	     such early return. It has four. Our old `optic_int_div_rounded' had no error
	     out-param at all, so a zero `se' silently produced a value where stock returns
	     -4701.
	   ⚠ The arrays are zero-initialised where the oracle leaves the failing slots
	     UNWRITTEN. The flag makes them unreachable on those paths, so this changes no
	     behaviour; it removes an uninitialised-stack read rather than adding one.
	   ⚠ `OPTIC_DBG_ERR' is 2, matching `addiu $4,$zero,0x2' at both print sites, and
	     $LC16's text really does name the wrong function -- the oracle prints
	     "optic_calc_ith_se: p1 <= p0" from inside optic_calc_ibiasimod (a pooled
	     literal shared with optic_calc_ith_se). Reproduced verbatim. */

	for (pl=OPTIC_POWERLEVEL_0; pl<OPTIC_POWERLEVEL_MAX; pl++) {
		int16_t raw_p0 = p_ctrl->config.bosa.p0[pl];
		int16_t raw_p1 = p_ctrl->config.bosa.p1[pl];

		/*@ @0x50c8 bgez -- RAW, sign-extended, UNMASKED */
		if (raw_p0 < 0) {
			OPTIC_DEBUG_ERR("optic_calc_ibiasimod(): p0 < 0");
			valid = false;
		} else if (raw_p0 == 0) {
			/*@ @0x50e8 bnez / @0x50f8 sw $zero: no shift call */
			p0[pl] = 0;
		} else {
			p0[pl] = optic_shift_u32 ( (uint32_t) (int32_t) raw_p0,
						   (int8_t) shift, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}

		/*@ @0x5120 slt on the RAW values -- BEFORE the p1 mask */
		if (raw_p0 >= raw_p1) {
			OPTIC_DEBUG_ERR("optic_calc_ith_se: p1 <= p0");
			valid = false;
		} else if ((uint16_t) raw_p1 == 0) {
			/*@ @0x5140 bnez / @0x5150 sw $zero */
			p1[pl] = 0;
		} else {
			p1[pl] = optic_shift_u32 ( (uint32_t) (uint16_t) raw_p1,
						   (int8_t) shift, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
	}

	for (i=tabletemp_min; i<=tabletemp_max; i++) {
		temp_index = i - tabletemp_min;

		/*@ @0x518c bnez $23 -- one test, whole-table invalidation */
		if (!valid) {
			table[temp_index].quality[t] = OPTIC_TABLEQUAL_UNKNOWN;
			continue;
		}

		p_ibiasimod = &(table[temp_index].ibiasimod);
		p_laserref = &(table[temp_index].laserref);

		if (table[temp_index].quality[OPTIC_TABLETYPE_LASERREF -
	            OPTIC_TABLETYPE_TEMP_CORR_MIN] == OPTIC_TABLEQUAL_MEAS)
	            	table[temp_index].quality[t] = OPTIC_TABLEQUAL_MEAS;
		else
			table[temp_index].quality[t] = OPTIC_TABLEQUAL_CALC;

		for (pl=OPTIC_POWERLEVEL_0; pl<OPTIC_POWERLEVEL_MAX; pl++) {
			/*@ ibias = p0/SE + ith   (@0x51ec div, @0x5218 addu ith) */
			temp = optic_div_round_u32 ( p0[pl], p_laserref->se,
						     &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			temp += p_laserref->ith;

			/*@ @0x521c sltu / @0x5220 movz = min(ibias, ibias_max) */
			if (temp > range->ibias_max)
				temp = range->ibias_max;
			p_ibiasimod->ibias[pl] = (uint16_t) temp;

			/*@ imod = (p1-p0)/SE  (@0x5230 subu in the delay slot).
			   The flag proves p1[pl] > p0[pl] here, so the unsigned
			   subtraction cannot wrap. */
			temp = optic_div_round_u32 ( p1[pl] - p0[pl],
						     p_laserref->se, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			/*@ @0x5248 sltu / @0x524c movn = min(imod, imod_max) */
			if (temp > range->imod_max)
				temp = range->imod_max;
			p_ibiasimod->imod[pl] = (uint16_t) temp;

			/*@ @0x525c slt (SIGNED) against the STORED, clamped ibias
			   reloaded @0x5244 -- ours reads the same member. */
			if ((p_ibiasimod->ibias[pl] + p_ibiasimod->imod[pl]) >
			     range->ibiasimod_max) {
				/*@ #FAITHFUL-FIX(ibiasimod limit floor) — W404 CAL-02 (b), user D9 2026-09-24.
				   Oracle @0x5254-0x5268: `slt` then `subu $3,$4,$3` (delay slot) and `sh` — imod =
				   ibiasimod_max - ibias stored as u16, so a clamped bias above ibiasimod_max (possible
				   when ibias_max > ibiasimod_max: goi_range_cfg_set cross-checks neither) wrapped the row's
				   modulation to ~65000, bounded later only by the modulation saturation.  The total-current
				   budget leaves no modulation there: floor at 0, the oracle's own value at ibias ==
				   ibiasimod_max.  Unreachable with the vendor defaults (Ibias_Max 60 < IbiasImod_Max 120 mA).
				   DEVIATIONS §C `ibiasimod limit floor`. */
				if (p_ibiasimod->ibias[pl] > range->ibiasimod_max)
					p_ibiasimod->imod[pl] = 0;
				else
					p_ibiasimod->imod[pl] = range->ibiasimod_max -
								p_ibiasimod->ibias[pl];
			}
		}
	}

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_calc_ith_se ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index, ibias, imod;
	uint32_t p0, p1, pth, temp;
	uint8_t shift = OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY +
	                OPTIC_FLOAT2INTSHIFT_CURRENT;
	uint8_t t = OPTIC_TABLETYPE_LASERREF -
	            OPTIC_TABLETYPE_TEMP_CORR_MIN;
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_laserref *p_laserref;
	struct optic_factor *p_factor;
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	ibias = p_ctrl->calibrate.abias_average;
	imod = p_ctrl->calibrate.amod_average;

	if ((ibias == 0) || (imod == 0)) {
		OPTIC_DEBUG_WRN("optic_calc_ith_se: rangecheck "
				"(abias=%d, amod=%d)", ibias, imod);
            	return OPTIC_STATUS_POOR;
	}

	ret = optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
					    p_ctrl->calibrate.temperature_ext,
					    &temp_index );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	p_laserref = &(table[temp_index].laserref);
	p_factor = &(table[temp_index].factor[OPTIC_CFACTOR_PTH]);

	/**
		p0, p1: [<<0}
		pth = pth_ref * corr_factor [<<OPTIC_FLOAT2INTSHIFT_CORRFACTOR]
		SE: [<<OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY]
		ibias, imod, ith; [<<OPTIC_FLOAT2INTSHIFT_CURRENT]

		shift = OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY + OPTIC_FLOAT2INTSHIFT_CURRENT

	                      ((p0 << shift) - (pth << (shift - OPTIC_FLOAT2INTSHIFT_CORRFACTOR)))
		ibias = ith + --------------------------------------------------------------------
				                        SE

			(p1 << shift) - (p0 << shift)
		imod = -------------------------------
                                     SE


			(p1 << shift) - (p0 << shift)
		SE = -------------------------------
				imod

				((p0 << shift) - (pth << (shift - OPTIC_FLOAT2INTSHIFT_CORRFACTOR)))
		ith = ibias - --------------------------------------------------------------------
				                        SE


	*/

	/* pth [ << shift - OPTIC_FLOAT2INTSHIFT_CORRFACTOR] */
	pth = p_ctrl->config.bosa.pth <<
		(shift - OPTIC_FLOAT2INTSHIFT_CORRFACTOR);
	pth = pth * p_factor->corr_factor;

	/* p0, p1 [ << shift] */
	p0 = (p_ctrl->config.bosa.p0[pl] << shift);
	p1 = (p_ctrl->config.bosa.p1[pl] << shift);

	if (p1 > p0) {
		/* SE = (p1-p0)/imod */

		temp = p1 - p0;
		p_laserref->se = (uint16_t) optic_uint_div_rounded
								( temp, imod );

	} else {
		OPTIC_DEBUG_WRN("optic_calc_ith_se: p1 > p0 rangecheck");
		return OPTIC_STATUS_POOR;
	}

	if (p0 > pth) {
		/* ith = ibias - (p0-pth)/se */
		temp = p0 - pth;
		temp = optic_uint_div_rounded ( temp, p_laserref->se );

		if (ibias < temp)
			return OPTIC_STATUS_POOR;

		p_laserref->ith = (uint16_t) (ibias - temp);

	} else {
		OPTIC_DEBUG_WRN("optic_calc_ith_se: p0 > pth rangecheck");
		return OPTIC_STATUS_POOR;
	}

	p_laserref->age = p_ctrl->calibrate.timestamp;
	table[temp_index].quality[t] = OPTIC_TABLEQUAL_MEAS;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_temperature_nom2corr ( const struct
						  optic_config_range *range,
						  const struct
						  optic_table_temperature_nom
						  *table_temperature_nom,
						  const uint16_t temp_nom,
					          uint16_t *temp_corr )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index;

	if ((range == NULL) || (table_temperature_nom == NULL) ||
	    (temp_corr == NULL))
		return OPTIC_STATUS_ERR;

	ret = optic_rangecheck_etemp_nom ( range, temp_nom, &temp_index );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*temp_corr = table_temperature_nom[temp_index].temptrans.temp_corr
	             << OPTIC_FLOAT2INTSHIFT_TEMPERATURE;

      	return ret;
}

enum optic_errorcode optic_fusecorrect_temp ( struct optic_fuses *fuses,
					      uint16_t temp_nom,
					      uint16_t *temp_corr )
{
	if (temp_corr == NULL)
		return OPTIC_STATUS_ERR;

	*temp_corr = temp_nom + (fuses->temp_mm <<
				 OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
	if (fuses->temp_mm & 0x20)
		*temp_corr -= (64 << OPTIC_FLOAT2INTSHIFT_TEMPERATURE);

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_check_age ( struct optic_control *p_ctrl )
{
	uint16_t temp, temp_index, tabletemp_min, tabletemp_max;
	struct optic_laserref *p_lr;

	if (p_ctrl == NULL)
		return OPTIC_STATUS_ERR;

	tabletemp_min = p_ctrl->config.range.tabletemp_extcorr_min;
	tabletemp_max = p_ctrl->config.range.tabletemp_extcorr_max;

	for (temp=tabletemp_min; temp<=tabletemp_max; temp++) {
		temp_index = temp - tabletemp_min;
		p_lr = &(p_ctrl->table_temperature_corr[temp_index].laserref);

		if (p_lr->age > p_ctrl->calibrate.timestamp) {
		    	p_ctrl->calibrate.timestamp = p_lr->age;
		}
	}

	return OPTIC_STATUS_OK;
}
#if (OPTIC_FCSI_PREDRIVER_RANGECHECK == ACTIVE)
enum optic_errorcode optic_check_predriver ( uint8_t dd_loadn,
					     uint8_t dd_bias_en,
					     uint8_t dd_loadp,
					     uint8_t dd_cm_load,
					     uint8_t bd_loadn,
					     uint8_t bd_bias_en,
					     uint8_t bd_loadp,
					     uint8_t bd_cm_load )
{
	uint8_t i = 0;
	uint16_t loadn[2];
	uint16_t bias_en[2];
	uint16_t loadp[2];
	uint16_t cm_load[2];
	uint32_t temp;

	uint8_t *p_dd_load[2] = { &dd_loadn, &dd_loadp };
	uint8_t *p_bd_load[2] = { &bd_loadn, &bd_loadp };
	uint16_t *p_loadx_0[2] = { &(loadn[0]), &(loadp[0]) };
	uint16_t *p_loadx_1[2] = { &(loadn[1]), &(loadp[1]) };

	/* interpret dd loadn/loadp [Ohm*10] */
	for (i=0; i<2; i++) {
		switch (*p_dd_load[i]) {
			case 0x00: *(p_loadx_0[i]) = 4000; break;
			case 0x01: *(p_loadx_0[i]) = 3000; break;
			case 0x02: *(p_loadx_0[i]) = 2400; break;
			case 0x03: *(p_loadx_0[i]) = 2000; break;
			case 0x04: *(p_loadx_0[i]) = 1714; break;
			case 0x05: *(p_loadx_0[i]) = 1500; break;
			case 0x06: *(p_loadx_0[i]) = 1333; break;
			case 0x07: *(p_loadx_0[i]) = 1200; break;
			case 0x08: *(p_loadx_0[i]) = 1091; break;
			case 0x09: *(p_loadx_0[i]) = 1000; break;
			case 0x0A: *(p_loadx_0[i]) =  923; break;
			case 0x0B: *(p_loadx_0[i]) =  857; break;
			case 0x0C: *(p_loadx_0[i]) =  800; break;
			case 0x0D: *(p_loadx_0[i]) =  750; break;
			case 0x0E: *(p_loadx_0[i]) =  706; break;
			case 0x0F: *(p_loadx_0[i]) =  667; break;
			case 0x10: *(p_loadx_0[i]) =  632; break;
			case 0x11: *(p_loadx_0[i]) =  600; break;
			case 0x12: *(p_loadx_0[i]) =  571; break;
			case 0x13: *(p_loadx_0[i]) =  545; break;
			case 0x14: *(p_loadx_0[i]) =  525; break;
			case 0x15: *(p_loadx_0[i]) =  500; break;
			case 0x16: *(p_loadx_0[i]) =  480; break;
			case 0x17: *(p_loadx_0[i]) =  462; break;
			case 0x18: *(p_loadx_0[i]) =  444; break;
			case 0x19: *(p_loadx_0[i]) =  429; break;
			case 0x1A: *(p_loadx_0[i]) =  414; break;
			case 0x1B: *(p_loadx_0[i]) =  400; break;
			case 0x1C: *(p_loadx_0[i]) =  387; break;
			case 0x1D: *(p_loadx_0[i]) =  375; break;
			case 0x1E: *(p_loadx_0[i]) =  364; break;
			case 0x1F: *(p_loadx_0[i]) =  353; break;
			default: return OPTIC_STATUS_POOR;
		}
	}

	/* interpret dd bias_en [mA*10] */
	if (dd_bias_en > 0x0F)
		return OPTIC_STATUS_POOR;
	bias_en[0] = 32 * dd_bias_en;

	/* interpret dd cm_load [Ohm*10] */
	switch (dd_cm_load) {
		case 0x00: cm_load[0] = 2000; break;
		case 0x01: cm_load[0] = 1500; break;
		case 0x02: cm_load[0] = 1200; break;
		case 0x03: cm_load[0] = 1000; break;
		case 0x04: cm_load[0] =  857; break;
		case 0x05: cm_load[0] =  750; break;
		case 0x06: cm_load[0] =  667; break;
		case 0x07: cm_load[0] =  600; break;
		case 0x08: cm_load[0] =  546; break;
		case 0x09: cm_load[0] =  500; break;
		case 0x0A: cm_load[0] =  462; break;
		case 0x0B: cm_load[0] =  429; break;
		case 0x0C: cm_load[0] =  400; break;
		case 0x0D: cm_load[0] =  375; break;
		case 0x0E: cm_load[0] =  353; break;
		case 0x0F: cm_load[0] =  333; break;
		case 0x10: cm_load[0] =  316; break;
		case 0x11: cm_load[0] =  300; break;
		case 0x12: cm_load[0] =  286; break;
		case 0x13: cm_load[0] =  273; break;
		case 0x14: cm_load[0] =  261; break;
		case 0x15: cm_load[0] =  250; break;
		case 0x16: cm_load[0] =  240; break;
		case 0x17: cm_load[0] =  231; break;
		case 0x18: cm_load[0] =  222; break;
		case 0x19: cm_load[0] =  214; break;
		case 0x1A: cm_load[0] =  207; break;
		case 0x1B: cm_load[0] =  200; break;
		case 0x1C: cm_load[0] =  194; break;
		case 0x1D: cm_load[0] =  188; break;
		case 0x1E: cm_load[0] =  181; break;
		case 0x1F: cm_load[0] =  177; break;
		default: return OPTIC_STATUS_POOR;
	}

	/* interpret bd loadn/loadp [Ohm*10] */
	for (i=0; i<2; i++) {
		switch (*p_bd_load[i]) {
			case 0x00: *(p_loadx_1[i]) = 8000; break;
			case 0x01: *(p_loadx_1[i]) = 6857; break;
			case 0x02: *(p_loadx_1[i]) = 6000; break;
			case 0x03: *(p_loadx_1[i]) = 5333; break;
			case 0x04: *(p_loadx_1[i]) = 4800; break;
			case 0x05: *(p_loadx_1[i]) = 4364; break;
			case 0x06: *(p_loadx_1[i]) = 4000; break;
			case 0x07: *(p_loadx_1[i]) = 3692; break;
			case 0x08: *(p_loadx_1[i]) = 3429; break;
			case 0x09: *(p_loadx_1[i]) = 3200; break;
			case 0x0A: *(p_loadx_1[i]) = 3000; break;
			case 0x0B: *(p_loadx_1[i]) = 2824; break;
			case 0x0C: *(p_loadx_1[i]) = 2667; break;
			case 0x0D: *(p_loadx_1[i]) = 2526; break;
			case 0x0E: *(p_loadx_1[i]) = 2400; break;
			case 0x0F: *(p_loadx_1[i]) = 2286; break;
			case 0x10: *(p_loadx_1[i]) = 2182; break;
			case 0x11: *(p_loadx_1[i]) = 2087; break;
			case 0x12: *(p_loadx_1[i]) = 2000; break;
			case 0x13: *(p_loadx_1[i]) = 1920; break;
			case 0x14: *(p_loadx_1[i]) = 1846; break;
			case 0x15: *(p_loadx_1[i]) = 1778; break;
			case 0x16: *(p_loadx_1[i]) = 1714; break;
			case 0x17: *(p_loadx_1[i]) = 1655; break;
			case 0x18: *(p_loadx_1[i]) = 1600; break;
			case 0x19: *(p_loadx_1[i]) = 1548; break;
			case 0x1A: *(p_loadx_1[i]) = 1500; break;
			case 0x1B: *(p_loadx_1[i]) = 1455; break;
			case 0x1C: *(p_loadx_1[i]) = 1412; break;
			case 0x1D: *(p_loadx_1[i]) = 1371; break;
			case 0x1E: *(p_loadx_1[i]) = 1333; break;
			case 0x1F: *(p_loadx_1[i]) = 1297; break;
			default: return OPTIC_STATUS_POOR;
		}
	}

	/* interpret bd bias_en [mA*10] */
	if (bd_bias_en > 0x0F)
		return OPTIC_STATUS_POOR;
	bias_en[1] = 4 * bd_bias_en;

	/* interpret bd cm_load [Ohm*10] */
	switch (bd_cm_load) {
		case 0x00: cm_load[1] = 4000; break;
		case 0x01: cm_load[1] = 3429; break;
		case 0x02: cm_load[1] = 3000; break;
		case 0x03: cm_load[1] = 2667; break;
		case 0x04: cm_load[1] = 2400; break;
		case 0x05: cm_load[1] = 2182; break;
		case 0x06: cm_load[1] = 2000; break;
		case 0x07: cm_load[1] = 1846; break;
		case 0x08: cm_load[1] = 1714; break;
		case 0x09: cm_load[1] = 1600; break;
		case 0x0A: cm_load[1] = 1500; break;
		case 0x0B: cm_load[1] = 1412; break;
		case 0x0C: cm_load[1] = 1333; break;
		case 0x0D: cm_load[1] = 1263; break;
		case 0x0E: cm_load[1] = 1200; break;
		case 0x0F: cm_load[1] = 1143; break;
		case 0x10: cm_load[1] = 1091; break;
		case 0x11: cm_load[1] = 1043; break;
		case 0x12: cm_load[1] = 1000; break;
		case 0x13: cm_load[1] =  960; break;
		case 0x14: cm_load[1] =  923; break;
		case 0x15: cm_load[1] =  889; break;
		case 0x16: cm_load[1] =  857; break;
		case 0x17: cm_load[1] =  828; break;
		case 0x18: cm_load[1] =  800; break;
		case 0x19: cm_load[1] =  774; break;
		case 0x1A: cm_load[1] =  750; break;
		case 0x1B: cm_load[1] =  727; break;
		case 0x1C: cm_load[1] =  706; break;
		case 0x1D: cm_load[1] =  686; break;
		case 0x1E: cm_load[1] =  667; break;
		case 0x1F: cm_load[1] =  649; break;
		default: return OPTIC_STATUS_POOR;
	}

	/**
	Vgate = 3.3V ??? I(bias_en) * R(cm_load); must be equal or less than 2.0V
	Error:  200000 [mV *100] < 330000 [mV *100] - bias_en [mA * 10] * cm_load [Ohm *10]
		bias_en [mA * 100] * cm_load [Ohm *10] < 130000 [mV *100]


	Vgate = 3.3V ??? I(bias_en) * [R(cm_load) + R(loadn/p)]; must be equal or greater than 0.3V
	Error:  30000 [mV *100] > 330000 [mV *100] - bias_en [mA * 10] * (cm_load [Ohm *10] + loadx [Ohm *10])
		bias_en [mA * 100] * (cm_load [Ohm *10] + loadx [Ohm *10]) > 300000 [mV *100]

	*/

	for (i=0; i<2; i++) {
		temp = bias_en[i] * cm_load[i];
		if (temp < 130000) {
			OPTIC_DEBUG_WRN("bias_en(%d) * cm_load(%d) < 130.000",
					bias_en[i], cm_load[i]);
			return OPTIC_STATUS_POOR;
		}

		temp = cm_load[i] + loadn[i];
		temp = bias_en[i] * temp;
		if (temp > 300000) {
			OPTIC_DEBUG_WRN("bias_en(%d) * (cm_load(%d)+loadn(%d)) > 300.000",
					bias_en[i], cm_load[i], loadn[i]);
			return OPTIC_STATUS_POOR;
		}

		temp = cm_load[i] + loadp[i];
		temp = bias_en[i] * temp;
		if (temp > 300000) {
			OPTIC_DEBUG_WRN("bias_en(%d) * (cm_load(%d)+loadp(%d)) > 300.000",
					bias_en[i], cm_load[i], loadp[i]);
			return OPTIC_STATUS_POOR;
		}
	}

	return OPTIC_STATUS_OK;
}
#endif

/*@ #FAITHFUL-PORT 7.5.1 optic_check_rx_alarm @0x13650 (492 B). Callees: optic_alarm x6,
   optic_gpio_set x2, one jalr (the registered LOS-pin callback).

   REPLACES the 4.5.0 "GPONSW-588" codeword block that used to live in optic_thread_measure.
   That block compared CODEWORDS against calibrate.thresh_codeword_los/_ovl; 7.5.1 compares
   measured POWER against the configured thresholds that patch 680 put on the wire. MEASURED
   CONSEQUENCE, and it is the whole point: fiber-less, stock reports loss_of_signal=1 and
   rx_threshold_low=1 while we reported 0 — because meas_power=0 is below any sane LOS
   threshold and the codeword form did not say so. See
   port_scoping/stock_bench_baseline/stock_bosa_rx_status_fiberless.txt.

   🔴 [2] AND [3] ARE TWO INDEPENDENT `if`s, NOT if/else. The oracle's join at 0x136ec is
   reached both by the 0x13698 branch AND by falling out of block [2], so with an inverted
   config (clear < set) BOTH fire in one pass. An `else if` here would not be faithful.
   ⚠ Every comparison is UNSIGNED, and the operand order FLIPS: [2]/[5] test `meas < thr`
   while [3]/[6] test `thr < meas`. Transcribed from the raw sltu encodings, not by eye.
   ⚠ The oracle RE-READS meas_power and the state word after each call; nothing in this
   function writes meas_power, but the callback in [4] is external, so the reads after it
   are kept fresh deliberately. */
bool optic_rx_power_measured;	/*@ #FAITHFUL-FIX(rx alarm on a measured power): see drv_optic_calc.h */

void optic_check_rx_alarm ( struct optic_control *p_ctrl )
{
	/*@ oracle .bss+0x980 — an unnamed 4-byte module static, NOT part of optic_control.
	   Latches "is RX_LOS currently floated", so the pin is only driven on a CHANGE.
	   ⚠ Separate from the bit29 alarm latch and they can legitimately disagree (a state
	   reset clears bit29 without touching this). Do not merge them. */
	static uint32_t los_pin_floated;
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	uint32_t power = p_ctrl->calibrate.meas_power_1490_rssi;

	/*@ [1] LEVEL flag, announces NOTHING (oracle 0x1365c-0x1368c). */
	irq->signal_overload = (bosa->rx_overload_threshold < power) ? true : false;

	/* [2] LOS ASSERT — independent if. */
	if (power < bosa->los_threshold_set) {
		if (los_pin_floated == 0) {
			los_pin_floated = 1;
			/*@ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 —
			   the oracle materialises 1 here (`addiu $5,$zero,0x1`
			   @.text+0x136b4, feeding `jal optic_gpio_set` @.text+0x136b8),
			   which RELEASES pin 3 and therefore ASSERTS LOS toward the SFP
			   host. optic_rx_los_host_pin_set(1) IS that call whenever
			   optic_rx_los_host_disable == OPTIC_RX_LOS_HOST_ENABLED, and is a
			   pin no-op otherwise. The latch above, the signal_lost flag and the
			   optic_alarm arm below are untouched, so this function keeps its 6
			   optic_alarm calls and its two pin-drive sites (gate 2cf). */
			optic_rx_los_host_pin_set ( 1 );
		}
		if (irq->signal_lost == false) {
			irq->signal_lost = true;
			optic_alarm ( p_ctrl, OPTIC_ALARM_LOS, 1 );
		}
	}
	/* [3] LOS DEASSERT — independent if, operands swapped. */
	if (bosa->los_threshold_clear < power) {
		if (los_pin_floated != 0) {
			los_pin_floated = 0;
			/*@ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 —
			   the oracle's CLEAR arm, @.text+0x13708/0x1370c/0x13710
			   (`addiu $4,$zero,0x3` / `move $5,$zero` / `jal optic_gpio_set`).
			   It is routed through the same entry point ONLY so the policy layer
			   keeps tracking what 7.5.1 last asked for; in BOTH policies this
			   still drives the pin low, exactly as the oracle does. */
			optic_rx_los_host_pin_set ( 0 );
		}
		if (irq->signal_lost == true) {
			irq->signal_lost = false;
			optic_alarm ( p_ctrl, OPTIC_ALARM_LOS, 0 );
		}

		/*@ #FAITHFUL-FIX(lol live in bosa mode) — #599, W772 items 4+3, DEVIATIONS §C `lol live
		   in bosa mode`.  Signal is present (RSSI above the clear threshold), so the receiver
		   can re-lock: re-check the INTRX LOL capture and self-clear rx_lock_lost (INTRX enable
		   only, under irq_lock, no timer, no pma_inttx write).  7.5.1 does nothing here — its
		   BOSA LOL latch survives until bring-up (measured r565). */
		optic_ll_int_lol_recheck ( irq );
	}

	/*@ [4] registered callback, only when non-NULL (oracle lw 0x904 / beqz / jalr). */
	if (p_ctrl->los_pin_update != NULL)
		p_ctrl->los_pin_update ( irq->signal_lost ? 1 : 0 );

	/*@ #FAITHFUL-FIX(rx alarm on a measured power) — DEVIATIONS §C (TASKS #872). 7.5.1 runs the two threshold arms below on every
	   pass (optic_mm_calculate @0xa460, whatever optic_mm_power_get returned: only a negative result is even printed, `bgez`
	   @0xa3e8), and optic_mm_power_get stores the VOLTAGE on its first pass but returns 4012 BEFORE the power computation until
	   the two 1550 channels hold 20 samples each (count bytes 0x4a9 / 0x4aa, `sltiu …,0x14` @0xa0ec) — so for the first seconds
	   after a start the arms compare the thresholds with the zero optic_mm_init wrote (@0x9594), and "low received power" is
	   announced on a reading that is not one (on a line: raised about 27 s after the start, cleared about 11 s later). Ours
	   waits for the first COMPUTED power. In real darkness the alarm still rises, one computation later. Arms [1]-[4] — the
	   overload level, LOS and the RX_LOS pin — are untouched: with no reading yet the pin says "no signal", as in stock. */
	if (!optic_rx_power_measured)
		return;

	/* [5] rx power HIGH — if/else, both edges announced. */
	power = p_ctrl->calibrate.meas_power_1490_rssi;
	if (bosa->power_threshold_high < power) {
		if (irq->rx_threshold_high == false) {
			irq->rx_threshold_high = true;
			optic_alarm ( p_ctrl, OPTIC_ALARM_RX_THRESH_HIGH, 1 );
		}
	} else {
		if (irq->rx_threshold_high == true) {
			irq->rx_threshold_high = false;
			optic_alarm ( p_ctrl, OPTIC_ALARM_RX_THRESH_HIGH, 0 );
		}
	}

	/* [6] rx power LOW — if/else, operands swapped vs [5]. Oracle tail-calls optic_alarm here. */
	if (power < bosa->power_threshold_low) {
		if (irq->rx_threshold_low == false) {
			irq->rx_threshold_low = true;
			optic_alarm ( p_ctrl, OPTIC_ALARM_RX_THRESH_LOW, 1 );
		}
	} else {
		if (irq->rx_threshold_low == true) {
			irq->rx_threshold_low = false;
			optic_alarm ( p_ctrl, OPTIC_ALARM_RX_THRESH_LOW, 0 );
		}
	}
}

/*@ #FAITHFUL-PORT 7.5.1 optic_check_tx_alarm @0x1383c (332 B). Callees: optic_alarm x4,
   optic_ll_fcsi_predriver_switch_get, optic_mpd_bias_get, optic_mpd_mod_get,
   optic_bosa_ith_se_get. Sole caller: optic_mm_calculate @0xa468, immediately after
   optic_check_rx_alarm @0xa460, return value DISCARDED (hence void, like its sibling).

   ⭐⭐ WHY THIS MATTERS BEYOND PARITY: this is the TX (laser) current alarm. Until now our port
   had no equivalent at all -- the function was absent from the tree, not merely uncalled -- so
   the module drove the laser with the over/under-current supervision simply missing. Its two
   thresholds arrive on the wire with patch 760.

   X = bias + (mod >> 1) - ith, computed and compared as UNSIGNED 32-bit throughout
   (@0x138a0-0x138b0: `srl $17,$17,1` / `addu` / `subu` / `sltu`).

   TWO EARLY RETURNS skip ALL evaluation (@0x13858, @0x13864): the predriver read failing, and
   predriver_switch == 0. Neither raises nor clears anything -- an unpowered predriver leaves the
   latches exactly as they were.

   🔴 ONLY THE FIRST GETTER'S RETURN IS CHECKED. bias/mod/ith failures are ignored by the oracle,
   deliberately: bosa_tx_status_get is the function that validates them. Transcribed as-is with
   explicit (void) casts so the omission reads as intentional rather than forgotten.

   EDGE-LATCHED, both directions, against ctrl+0x8f4 bit 24 (code 8) and bit 23 (code 9): the
   alarm is announced only on a CHANGE. The two blocks are independent if/else pairs, not an
   if/else-if chain -- with an inverted config both can fire in one pass, and the oracle's join
   at 0x13914 is reached from both arms of the first block.
   ⚠ THE OPERAND ORDER FLIPS between them and it is not cosmetic: `sltu $2, $2, $17` tests
   thresh_high < X, while `sltu $17, $17, $3` tests X < thresh_low. Read off the encodings.

   ⚠ optic_mpd_bias_get/_mod_get take an extra `init` argument in our tree that 7.5.1 does not
   have (the oracle passes 2 args: $4 = ctrl, $5 = &out). false is the value bosa_tx_status_get
   already passes at the equivalent call, so it is the established mapping here, not a new guess.

   ⚠ THE LOCAL IS tx_current, NOT current, AND THAT IS NOT STYLE. `current` is a KERNEL MACRO
   (asm-generic/current.h: `#define current get_current()` -> `current_thread_info()->task`), so a
   local of that name does not shadow it -- it is textually substituted and the file stops
   compiling. The first error GCC printed was inside current.h ("expected ')' before '->'"), which
   points at the kernel header rather than at this function: the same shape as the noinline/noclone
   trap already on record, where the diagnostic surfaces far from the defect.

   MEASURED CONTEXT, so a bench reading is not misread as a defect: stock on this same spare
   reports bias_current=2263, modulation_current=7137 and thresholds 10267/458, i.e. X ~ 5831 --
   between the two, no alarm, which is why stock is quiet. A clone whose bias reads 0 gives X = 0
   and will legitimately raise alarm 9. That is this code working. */
void optic_check_tx_alarm ( struct optic_control *p_ctrl )
{
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	enum optic_activation predriver;
	/*@ #FAITHFUL-DEVIATION(tx alarm defined inputs) — DEVIATIONS A65 (999zzzzzzzzzzl991, W608
	   §0x1383c): 7.5.1 hands the getters uninitialised stack slots (@0x13870/0x1387c) and, when
	   one fails without storing, compares the residue against the thresholds; ours compares 0. */
	uint16_t bias = 0, mod = 0, ith = 0;
	uint32_t tx_current;

	if (optic_ll_fcsi_predriver_switch_get ( &predriver ) != OPTIC_STATUS_OK)
		return;
	if (predriver == OPTIC_DISABLE)
		return;

	(void) optic_mpd_bias_get ( p_ctrl, false, &bias );
	(void) optic_mpd_mod_get ( p_ctrl, false, &mod );
	optic_bosa_ith_se_get ( p_ctrl, &ith, NULL );

	tx_current = (uint32_t)bias + (uint32_t)(mod >> 1) - (uint32_t)ith;

	/* [1] code 8 / bit 24 -- current ABOVE the high threshold */
	if (bosa->current_threshold_high < tx_current) {
		if (irq->tx_threshold_high == false) {
			irq->tx_threshold_high = true;
			optic_alarm ( p_ctrl, 8, 1 );
		}
	} else {
		if (irq->tx_threshold_high == true) {
			irq->tx_threshold_high = false;
			optic_alarm ( p_ctrl, 8, 0 );
		}
	}

	/* [2] code 9 / bit 23 -- current BELOW the low threshold */
	if (tx_current < bosa->current_threshold_low) {
		if (irq->tx_threshold_low == false) {
			irq->tx_threshold_low = true;
			optic_alarm ( p_ctrl, 9, 1 );
		}
	} else {
		if (irq->tx_threshold_low == true) {
			irq->tx_threshold_low = false;
			optic_alarm ( p_ctrl, 9, 0 );
		}
	}
}

enum optic_errorcode optic_check_temperature_alarm ( struct optic_control
						     *p_ctrl )
{
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
	/*@ 🔴🔴 996 — THIS COMPARED THE WRONG SENSOR. It read `temperature_int` (the DIE
	   temperature) against thresholds that are the LASER's. The oracle's
	   optic_temperature_alarm_check reads `optic_control+0x578` @0x134f8, and 0x578 is the
	   EXTERNAL/LASER sensor — established from ABI VERB NAMES on the oracle side alone, with no
	   cross-tree offset mapping (our optic_control layout diverges wholly from the oracle's, so
	   raw-offset comparison between the modules would be invalid):
	       ctx_access 0x578 -> mm_laser_temperature_get, mm_laser_temperature_set,
	                           optic_mm_temp_ext_get x2, optic_temperature_store,
	                           optic_temperature_alarm_check      <-- THIS function
	       ctx_access 0x574 -> mm_die_temperature_get, optic_mm_temp_int_get,
	                           optic_temperature_store
	   Our side maps the same way by the same ABI names: mm_laser_temperature_get reads
	   calibrate.temperature_ext, mm_die_temperature_get reads calibrate.temperature_int.
	   ⇒ The laser over-temperature alarm was watching the die. A hot laser over a cool die is
	   exactly the case the alarm exists for, and it would not have fired. */
	uint16_t temp_laser = optic_shift_temp_back (p_ctrl->calibrate.
					             temperature_ext);
	/*@ 7.5.1 alarm id + edge flag; see optic_alarm() and
	   port_scoping/OPTIC_ALARM_ABI_FINDING_2026-08-09.md.
	   PROVEN from the oracle's optic_temperature_alarm_check @0x134c0:
	     jal @0x13548 -> (5,1)   jal @0x13588 -> (5,0)
	     jal @0x135ec -> (6,1)   jal @0x13634 -> (6,0)
	   ⚠ each `val` sits in the jal's DELAY SLOT, so it executes before the call and IS the
	   argument -- not a following statement. */
	enum optic_errorcode ret;

	/*@ #FAITHFUL-PORT(999zzzzzzzzzzg4) task #379, W302 §1.1/§4 — FOUR INDEPENDENT ARMS, EACH ITS OWN
	   EVENT, EACH RC CHECKED. The oracle @0x134e0 (368 B) is four sequential `if`s that each re-read
	   the alarm shadow (lw 0x8f4 @0x13558/0x135fc) and each call optic_alarm on their own:
	     arm 1  bit14 clear && temp >= yellow_set   -> set bit14,  optic_alarm(5,1) @0x13548, bnez rc -> return @0x13550
	     arm 2  bit14 set   && temp <= yellow_clear -> clr bit14,  optic_alarm(5,0) @0x13588, bnez rc -> return @0x13590
	     arm 3  bit13 clear && temp >= red_set      -> set bit13,  optic_alarm(6,1) @0x135ec, bnez rc -> return @0x135f4
	     arm 4  bit13 set   && temp <= red_clear    -> clr bit13,  return optic_alarm(6,0)      (tail call @0x13634)
	   Every compare is `sltu` (UNSIGNED); arms 2/4 have the operands swapped, which is what turns
	   >= into <=. No literal error constant exists in the span: the rc IS optic_alarm's (the ring
	   write's). WAS (999zzzzzzz? era): one `alarm`/`acode`/`aval` triple overwritten by each arm
	   and ONE optic_alarm at the end -- so a pass in which two arms fire (both thresholds moved
	   under the reading in one goics, or an inverted clear>=set config) posted ONE event where
	   stock posts two. MEASURED on r505 by thermal_alarm_test.sh step 9: bits 1 1, ONE `signal:
	   alarm` line (6,1), the 5,1 dropped. And the rc was discarded, making the caller's
	   `if (ret != OPTIC_STATUS_OK)` dead code and losing stock's skip-the-rest-of-the-pass on a
	   full ring. The 4.5.0-only `config.callback_isr(alarm)` branch is REMOVED from this path:
	   the oracle's callee closure here is exactly {optic_shift_temp_back, optic_alarm} — no jalr —
	   and the pointer is NULL on every build we ship (the LL ISR sites in drv_optic_ll_int.c keep
	   theirs; those are a different function). */
	if ((irq->temp_alarm_yellow == false) &&
	    (temp_laser >= p_ctrl->config.temp_alarm_yellow_set)) {
		irq->temp_alarm_yellow = true;
		ret = optic_alarm ( p_ctrl, OPTIC_ALARM_TEMP_YELLOW, 1 );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if ((irq->temp_alarm_yellow == true) &&
	    (temp_laser <= p_ctrl->config.temp_alarm_yellow_clear)) {
		irq->temp_alarm_yellow = false;
		ret = optic_alarm ( p_ctrl, OPTIC_ALARM_TEMP_YELLOW, 0 );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if ((irq->temp_alarm_red == false) &&
	    (temp_laser >= p_ctrl->config.temp_alarm_red_set)) {
		irq->temp_alarm_red = true;
		ret = optic_alarm ( p_ctrl, OPTIC_ALARM_TEMP_RED, 1 );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if ((irq->temp_alarm_red == true) &&
	    (temp_laser <= p_ctrl->config.temp_alarm_red_clear)) {
		irq->temp_alarm_red = false;
		return optic_alarm ( p_ctrl, OPTIC_ALARM_TEMP_RED, 0 );
	}

	return OPTIC_STATUS_OK;
}

/**
	calculates gain correction.
*/
enum optic_errorcode optic_calc_gain_correct ( struct optic_control *p_ctrl,
					       const bool p0,
					       const int16_t dac_coarse,
					       const int16_t dac_fine,
					       uint16_t *gain_correct )

{
	/*@ #FAITHFUL-999zzzzzzzzzzi0 (W377 item 6; W329 O1-§8) -- THE 7.5.1 BODY, oracle optic_calc_gain_correct @0x559c (316 B).
	   ⚠ LATENT: no caller in EITHER module (0 relocations of any kind to 0x559c in the oracle, section-relative
	     included; ours has only .debug_info, .debug_frame and .pdr metadata). Ported because it is in the driver.
	   Oracle shape, all DATA:
	     55c0 beqz out -> 56b8 li -1           NULL out -> OPTIC_STATUS_ERR
	     55c8 lw 0x77c (debug_mode)            ONE test picks BOTH inputs:
	        debug:  ratio lhu 0x540/0x542 (calibrate.dbg_ratio_p0/p1, written by cal_dbg_cfratio_set)
	                divisor lh 0x718/0x71a (config.debug.dcal_ref_p0/p1, cal_mpd_dbg_ref_codeword_set)
	        else:   ratio lhu 0x51a/0x520 + 2*pl, divisor lh 0x6be/0x6c4 + 2*pl (pl = lw 0x558)
	     5614 ratio == 0 -> coarse term 0;  561c shift_i32(ratio, 2) (a1 = li 2 in the beqz delay slot);
	     5634/563c coarse == 0 or shifted == 0 -> 0;  5650 mult_i32(coarse, shifted)
	     5668 fine == 0 -> 0;  5680 shift_i32(fine, 0xb), 5698 seh
	     569c addu; 56a4 div_round_i32(sum, (int16)divisor); 56ac sh -> *out UNCONDITIONALLY; return err
	   The jal targets 0x3d50/0x3ec8 are the BODIES of optic_shift_i32/optic_mult_i32 (their stubs @0x4030/
	   @0x4068 are `beqz` + tail-`j`); the caller hoisted the stubs' zero tests, which is why the zero tests
	   below are explicit -- each yields (0, OK), exactly what the stub would return.
	   WHAT THE 4.5.0 SHAPE DID INSTEAD: ratio never came from dbg_ratio_pN; the coarse term used ratio<<0
	   (CORRFACTOR - COARSEFINERATIO) where 7.5.1 uses <<2; abs() discarded both signs; an extra
	   `temp *= 1<<DREF' (x16) the oracle does not have; the divisor was read 32-bit; and the two shifts and
	   the multiply were unchecked, so -4704..-4707 could never be returned. */
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	uint16_t ratio;
	int16_t dcal_ref;
	int32_t coarse_term = 0, fine_term = 0, shifted;

	if (gain_correct == NULL)
		return OPTIC_STATUS_ERR;			/*@ -1, oracle @0x56b8 */

	if (p_ctrl->config.debug_mode == true) {
		ratio = (p0 == true) ? p_ctrl->calibrate.dbg_ratio_p0 :
					p_ctrl->calibrate.dbg_ratio_p1;
		dcal_ref = (int16_t) ((p0 == true) ? p_ctrl->config.debug.dcal_ref_p0 :
						    p_ctrl->config.debug.dcal_ref_p1);
	} else {
		ratio = (p0 == true) ? p_ctrl->calibrate.ratio_p0[pl] :
					p_ctrl->calibrate.ratio_p1[pl];
		dcal_ref = (int16_t) ((p0 == true) ? p_ctrl->config.monitor.dcal_ref_p0[pl] :
						    p_ctrl->config.monitor.dcal_ref_p1[pl]);
	}

	if (ratio != 0) {					/*@ oracle @0x5614 */
		shifted = optic_shift_i32 ( (int32_t) ratio, 2, &ret );	/*@ @0x561c */
		if (ret != OPTIC_STATUS_OK)
			return ret;
		if ((dac_coarse != 0) && (shifted != 0)) {	/*@ @0x5634 / @0x563c */
			coarse_term = optic_mult_i32 ( dac_coarse, shifted, &ret );	/*@ @0x5650 */
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
	}

	if (dac_fine != 0) {					/*@ oracle @0x5668 */
		fine_term = (int16_t) optic_shift_i32 ( dac_fine, 11, &ret );	/*@ @0x5680, seh @0x5698 */
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	/*@ @0x56a4: the checked divide; @0x56ac stores BEFORE the error is returned, as before this patch. */
	*gain_correct = (uint16_t) optic_div_round_i32 ( fine_term + coarse_term, dcal_ref, &ret );

	return ret;
}

enum optic_errorcode optic_calc_bias2reg ( const uint8_t gain_dac_bias,
                       const uint16_t ibias,
					   uint16_t *dbias )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t ibias_int;
	uint32_t temp;
	uint32_t ibias_without_offset = ibias;
	uint8_t shift = 11-OPTIC_FLOAT2INTSHIFT_CURRENT;

	if (dbias == NULL)
		return OPTIC_STATUS_ERR;

	/**

	GPONSW-802: consider offset for A21 and A22:
	===========================================================

    First of all, the biasing offset of 2.8mA (mod) or 2.5mA (bias) has to be subtracted.
    The remaining value has to be corrected and written in the register

	ibias = (ibias - offset)	//used in formula below

	ibias_int is the digital value of the current
	The fuses correspond to a deviation that has to be compensated.
	For example, if the fuses is 23d=-8.8%, we have to generate a correction factor of 1.088

		            gainbiasdac                             gainbiasdac + 64
	ibias_int = ( ----------- * 0,4 + 0,8 ) * ibias  = ( ----------------- ) * ibias
	                  32                                       80

	dbias     ibias_int >> OPTIC_FLOAT2INTSHIFT_CURRENT
	------   = -------------------------------------
	1 << 11            DEFAULT_A12_BIASMAX

	dbias = (ibias_int << (11-OPTIC_FLOAT2INTSHIFT_CURRENT)) / DEFAULT_A12_BIASMAX


	*/

	/*@ 991 (#193) — ORACLE_FAITHFUL, oracle optic_calc_bias2reg @0x5db8, 256 B:
	     reg = clamp( rnd( rnd((gain+64)*(ibias-653)/80) * 8 / 78 ), 1, 2047 )
	   and every constant below already matched it before this patch — LD_BIAS_DAC_OFFSET is
	   653, the divisor is 80, `shift` is 11 - OPTIC_FLOAT2INTSHIFT_CURRENT = 3 which IS the
	   oracle's `* 8`, and the clamp is [1, 0x7FF] = [1, 2047]. Only the SIGNATURE diverged.

	   🔴 THE A12 ARM IS REMOVED, AND IT WAS LIVE CODE, NOT DEAD. `drv_optic_common.h` defines
	   BOTH CONFIG_WITH_FALCON_A1X (:1277) and _A2X (:1278), which selects the RUNTIME
	   `chip_version` flavour of is_falcon_chip_a2x() — so both arms were emitted. The oracle
	   has no such branch, and that is PROVEN rather than assumed: the relocation census over
	   its whole 256-byte span is 8 `R_MIPS_26` and NOTHING else (zero HI16/LO16/GOT, zero
	   `lui`), so it cannot read `chip_version` at all. Same evidence shape as patch 990's
	   removal of the A12 BIASPATH arm from bert_start.

	   ⚠ The `bias_max == 0` guard goes with the parameter: the oracle's ONLY own return
	   literal is -1 for a NULL out-pointer (everything else is 0 or the checked-arithmetic
	   helper's error), so there is no max guard to be faithful to. */
	if (ibias >= LD_BIAS_DAC_OFFSET)
		ibias_without_offset = ibias - LD_BIAS_DAC_OFFSET;
	else /* we can not produce currents below bias offset value */
		ibias_without_offset = 0;

	/*@ #FAITHFUL (oracle optic_calc_bias2reg @0x5db8, 4 checked calls). The constants were
	   already confirmed by the earlier analysis above; this converts the CALL SHAPES only:
	     0x5e00 `addiu $4,$4,0x40`    -> (gain + 64) is the FIRST argument of the multiply
	     0x5e04 `jal 0x3f94`          -> optic_mult_u32(gain + 64, ibias - 653)
	     0x5e18 0x50 / 0x5e1c         -> optic_div_round_u32(., 80)
	     0x5e34 0x3  / 0x5e48 `jal 0x3e14` -> optic_shift_u32(., 3) == << (11 - CURRENT(8))
	     0x5e5c 0x4e / 0x5e60         -> optic_div_round_u32(., 78) == OPTIC_CALC_BIASMAX
	   ⭐ THE INVERSE IDENTITY WITH reg2bias HOLDS TERM FOR TERM, which is what makes both
	   conversions self-checking: reg2bias is `dbias*78/8*80/(gain+64) + 653`, this is
	   `(ibias-653)*(gain+64)/80*8/78`. Break one constant and the identity breaks.
	   ⚠ THE SHIFT IS A CHECKED CALL HERE (`optic_shift_u32`), not a bare `<<` -- the oracle
	   routes it through the helper body at 0x3e14. Its sibling reg2bias uses the SAME factor 8
	   as a DIVISOR instead; same number, different operation, different helper.
	   ⚠ oracle 0x5e74 stores the masked value in the error `bnez`'s DELAY SLOT, so *dbias is
	   written on the failure path too and the [1, 2047] clamp applies only on success. The
	   assignment below plus the return between it and the clamps reproduces that exactly. */
	temp = optic_mult_u32 ( gain_dac_bias + 64, ibias_without_offset, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ibias_int = optic_div_round_u32 ( temp, 80, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_shift_u32 ( ibias_int, (int8_t) shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*dbias = (uint16_t) optic_div_round_u32 ( temp, OPTIC_CALC_BIASMAX, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* !! never set 0 into register, this is a meta value, set by hardware
	      after DAC update !! */
	if (*dbias == 0)
		*dbias = 1;
	if (*dbias > 0x7FF)
		*dbias = 0x7FF;

	return ret;
}

enum optic_errorcode optic_calc_reg2bias ( const uint8_t gain_dac_bias,
					   const uint8_t bias_max,
                       const uint16_t dbias,
					   uint16_t *bias )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t bias_int;
	uint8_t shift = 11-OPTIC_FLOAT2INTSHIFT_CURRENT;

	if (bias == NULL)
		return OPTIC_STATUS_ERR;

	/**

	dbias       bias_c >> OPTIC_FLOAT2INTSHIFT_CURRENT
	------   = -------------------------------------
	1 << 11               DEFAULT_A12_BIASMAX

	bias_int = (dbias * DEFAULT_A12_BIASMAX) >> (11-OPTIC_FLOAT2INTSHIFT_CURRENT)

	           gainbiasdac                            gainbiasdac + 64
	bias_int = ( ----------- * 0,4 + 0,8 ) * bias  = ( ----------------- ) * bias
	               32                                       80

	bias = (bias_c * 80) / (gainbiasdac + 64)

	GPONSW-802: consider offset for A21:
	===========================================================
	bias = bias + offset 	//used in above formula

	*/

	/*@ #FAITHFUL (oracle optic_calc_reg2bias @0x5eb8, 4 checked calls). Every constant on our
	   side already matched the oracle, verified before converting:
	     0x5eec `addiu $5,$zero,0x4e` = 78  == OPTIC_CALC_BIASMAX, which is what both callers
	                                          pass as `bias_max` (drv_optic_goi.c:1058,
	                                          drv_optic_mpd.c:2884) -- the oracle takes it as a
	                                          literal, so our extra parameter is harmless
	     0x5f04 `addiu $5,$zero,0x8`  = 8   == 1 << (11 - CURRENT(8)) = 1 << 3
	     0x5f20 `addiu $5,$zero,0x50` = 80
	     0x5f48 `addiu $5,$18,0x40`   = gain_dac_bias + 64   <- a REGISTER add, which is why a
	                                     grep for `$5,$zero` literals reported it "absent"
	     0x5f64 `addiu $2,$2,0x28d`   = +653 == LD_BIAS_DAC_OFFSET
	   ⇒ The formula was already exact. This patch changes CALL SHAPES and two behaviours.
	   🔴 BEHAVIOUR 1 — THE STORE HAPPENS EVEN ON FAILURE, and that is the oracle's shape:
	   oracle 0x5f58/0x5f60 masks to 16 bits and then stores in the DELAY SLOT of the error
	   `bnez`, so *bias is written on the error path with the UN-OFFSET value; only the success
	   path adds 653 (0x5f64 + the store in the `j`'s delay slot at 0x5f6c). Do not "fix" this
	   by returning before the store.
	   ⚠ The mask lands BEFORE the +653 on both sides, so the add is on the already-truncated
	   value -- `(uint16_t)(x + 653)` and `(uint16_t)((uint16_t)x + 653)` differ whenever x
	   exceeds 65535, and the oracle does the latter.
	   🔴 BEHAVIOUR 2 — THE A12 ARM IS OURS-ONLY 4.5.0 SCAFFOLDING AND IS DELETED. Its two
	   constants, 160 (0xa0) and 152 (0x98), appear NOWHERE in the oracle's version: a full
	   both-sides `addiu`/`ori` immediate diff gives ours-only {0x0, 0x18, 0x2, 0x28e, 0x98} and
	   oracle-only {0x10, 0x28, 0x4e, 0x50, 0x8}, where the oracle-only entries are all
	   explained above or are frame arithmetic (0x28 is the frame size, 0x10 the err-slot
	   pointer). Same shape as the `a1x/`/`a2x/` firmware prefix, which was also a chip
	   predicate our 4.5.0 tree carried and the oracle did not.
	   ⚠ It was DEAD ON OUR HARDWARE ANYWAY -- `is_falcon_chip_a2x()` is
	   `chip_version >= OPTIC_CHIP_A21` and this is an A2x part -- but it was NOT compiled out
	   (0x98 is present in our .text), so deleting it removes real emitted code. */
	bias_int = optic_mult_u32 ( dbias, bias_max, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	bias_int = optic_div_round_u32 ( bias_int, 1 << shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	bias_int = optic_mult_u32 ( bias_int, 80, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	bias_int = optic_div_round_u32 ( bias_int, gain_dac_bias + 64, &ret );

	*bias = (uint16_t) bias_int;
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*bias = (uint16_t) (*bias + LD_BIAS_DAC_OFFSET);

	return ret;
}

enum optic_errorcode optic_calc_mod2reg ( const uint8_t gain_dac_drive,
					  const uint16_t scalefactor_mod,
                      const uint16_t imod,
					  uint16_t *dmod )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t imod_int;
	uint32_t temp;
	uint32_t imod_without_offset = imod;
	uint8_t shift = OPTIC_FLOAT2INTSHIFT_CORRFACTOR +
	                OPTIC_FLOAT2INTSHIFT_CURRENT - 11;

	if (dmod == NULL)
		return OPTIC_STATUS_ERR;

	/**
	            gaindrivedac                            gaindrivedac + 64
	imod_int = ( ------------- * 0,4 + 0,8 ) * imod  = ( ------------------ ) * imod
	                  32                                       80

	dmod        imod_int >> OPTIC_FLOAT2INTSHIFT_CURRENT
	------   = -------------------------------------     * scalefactor_mod[pl] >> OPTIC_FLOAT2INTSHIFT_CORRFACTOR
	1 << 11               DEFAULT_A12_MODMAX

	dmod = imod_int * scalefactor_mod[pl] / (DEFAULT_A12_MODMAX << (OPTIC_FLOAT2INTSHIFT_CORRFACTOR + OPTIC_FLOAT2INTSHIFT_CURRENT -11))

	GPONSW-777: A21 scaling adaptation:
	===========================================================
	scaling adaptation is done inherently with new max value !!!

	GPONSW-802: consider offset for A21:
	===========================================================
	imod = imod - offset	//used in above formula

	*/

	/*@ 991 (#193) — ORACLE_FAITHFUL, oracle optic_calc_mod2reg @0x5f90, 304 B:
	     reg = clamp( rnd( rnd( rnd((gain+64)*(imod-727)/80) * sf / 256 ) / 95 ), 1, 2047 )
	   LD_MOD_DAC_OFFSET is already 727 and the /80 already matches. The A12 arm is removed on
	   the same evidence as bias2reg above (9 `R_MIPS_26` and nothing else in the oracle's
	   span ⇒ no `chip_version` read ⇒ no branch), and the `mod_max == 0` guard goes with the
	   retired parameter.

	   ⭐⭐ THE DIVIDE IS DELIBERATELY *NOT* SPLIT, AND THAT WAS MEASURED RATHER THAN ASSUMED.
	   The oracle performs THREE rounding divides (/80, then /256, then /95) where the line
	   below does two — /80 and one combined /(OPTIC_CALC_MODMAX << shift) = /24320. Two
	   successive roundings are not algebraically identical to one, so this looked like a
	   divergence worth fixing. A 586,000-sample sweep over imod_int x scalefactor_mod found
	   **ZERO disagreements** between `rnd(N/24320)` and `rnd(rnd(N/256)/95)` — they agree
	   across the whole reachable domain, because losing at most half a unit at /256 becomes at
	   most 1/190 of a unit after /95 and essentially never crosses a rounding boundary.
	   ⇒ Splitting it would be churn with no observable effect. LEFT AS ONE DIVIDE. */
	if (imod >= LD_MOD_DAC_OFFSET)
		imod_without_offset = imod - LD_MOD_DAC_OFFSET;
	else
		imod_without_offset = 0;

	/*@ #FAITHFUL: call shapes only. The oracle's constants (gain+64, /80, *sf, /256, /95) were
	   already confirmed by the analysis above, and the COMBINED divide is kept deliberately --
	   see the 586,000-sample equivalence note. So this function keeps FOUR checked calls where
	   the oracle makes five, on purpose, and the missing one is a divide the sweep above proved
	   indistinguishable.
	   ⚠ DO NOT "restore" the third divide to make the sequence count match: that would be
	   churn against a measured decision, and matching a count is not the goal -- matching the
	   VALUE is, which it already does across the whole reachable domain.
	   ⚠ Same store-before-clamp shape as bias2reg: the assignment happens, then the error
	   return, then the [1, 2047] clamp. */
	temp = optic_mult_u32 ( gain_dac_drive + 64, imod_without_offset, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	imod_int = optic_div_round_u32 ( temp, 80, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_mult_u32 ( imod_int, scalefactor_mod, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*dmod = (uint16_t) optic_div_round_u32 ( temp,
						 OPTIC_CALC_MODMAX << shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* !! never set 0 into register, this is a meta value, set by hardware
	      after DAC update !! */
	if (*dmod == 0)
		*dmod = 1;
	if (*dmod > 0x7FF)
		*dmod = 0x7FF;

	return ret;
}

enum optic_errorcode optic_calc_reg2mod ( const uint8_t gain_dac_drive,
					  const uint16_t scalefactor_mod,
					  const uint8_t mod_max,
                      const uint16_t dmod,
					  uint16_t *mod )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp, mod_int;
	uint8_t shift = OPTIC_FLOAT2INTSHIFT_CORRFACTOR +
	                OPTIC_FLOAT2INTSHIFT_CURRENT - 11;

	if (mod == NULL)
		return OPTIC_STATUS_ERR;

	/**

	dmod        mod_int >> OPTIC_FLOAT2INTSHIFT_CURRENT
	------   = -----------------------------------  * scalefactor_mod[pl] >> OPTIC_FLOAT2INTSHIFT_CORRFACTOR
	1 << 11             DEFAULT_A12_MODMAX

		(dmod * DEFAULT_A12_MODMAX) << (OPTIC_FLOAT2INTSHIFT_CORRFACTOR + OPTIC_FLOAT2INTSHIFT_CURRENT -11)
	mod_int = ------------------------------------------------------------------------------------
				scalefactor_mod[pl]

		  	  gaindrivedac                           gaindrivedac + 64
	mod_c = ( ------------ * 0,4 + 0,8 ) * mod  = ( ------------------ ) * mod
	               32                                       80

	mod = (mod_c * 80) / (gaindrivedac + 64)

	GPONSW-777: A21 scaling adaptation:
	========================================================
	scaling adaptation is done inherently with new max value !!!

	GPONSW-802: consider offset for A21:
	===========================================================
	mod = mode + offset	//in above formula

	*/

	/*@ #FAITHFUL (oracle optic_calc_reg2mod @0x60c0, 5 checked calls -- one MORE than reg2bias
	   because the shift is checked too). Constants verified first, all already matching:
	     0x6104 `addiu $5,$zero,0x5f` = 95 == OPTIC_CALC_MODMAX (what both callers pass)
	     0x6120 `addiu $5,$zero,0x8`  = 8  == CORRFACTOR(11) + CURRENT(8) - 11
	     0x6158 `addiu $5,$zero,0x50` = 80
	     0x6180 `addiu $5,$19,0x40`   = gain_dac_drive + 64   (a REGISTER add)
	     0x619c `addiu $2,$2,0x2d7`   = +727 == LD_MOD_DAC_OFFSET
	   ⚠ THE SHIFT GOES THROUGH optic_shift_u32 HERE (0x6128 `jal 0x3e14`), unlike reg2bias
	   where the same factor is a DIVISOR. So `<< shift` becomes a checked call in this function
	   and must NOT be "simplified" back to a bare shift.
	   🔴 THE `scalefactor_mod == 0` GUARD IS OURS-ONLY AND IS DELETED. The oracle has no such
	   test: it passes scalefactor_mod straight to optic_div_round_u32 (0x6140, divisor in $5
	   from `move $5,$18`) and lets the helper report **-4701**. Ours returned
	   OPTIC_STATUS_ERR = **-1** for the same input, so userland saw the wrong code for a
	   zeroed calibration. Deleting the guard is what makes the helper reachable.
	   🔴 SAME TWO BEHAVIOURS AS reg2bias: the store happens even on failure (0x6190/0x6198
	   mask-then-store in the error `bnez`'s delay slot, +727 only on the success path at
	   0x619c/0x61a4), and the A12 arm is ours-only 4.5.0 scaffolding -- its 160/152 are absent
	   from the oracle (ours-only immediates {0x0, 0x18, 0x2, 0x2d8, 0x98}). */
	temp = optic_mult_u32 ( dmod, mod_max, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_shift_u32 ( temp, (int8_t) shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	mod_int = optic_div_round_u32 ( temp, scalefactor_mod, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	mod_int = optic_mult_u32 ( mod_int, 80, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	mod_int = optic_div_round_u32 ( mod_int, gain_dac_drive + 64, &ret );

	*mod = (uint16_t) mod_int;
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*mod = (uint16_t) (*mod + LD_MOD_DAC_OFFSET);

	return ret;
}

/**
	/note: OPTIC_STATUS_GAIN_SELECTOR_UPDATED ->
		+ measure->measure_index[type] = 0; / ocal->measure_index = 0;
		+ optic_mm_prepare ( p_ctrl, type );
*/
enum optic_errorcode optic_calc_voltage ( const enum optic_measure_type type,
					  const enum optic_vref vref,
					  const struct optic_table_mm_gain
					  *gain,
					  const int16_t reg_value,
					  uint8_t *gain_selector,
					  uint16_t *voltage )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t factor;
	int32_t temp;
	uint8_t shift;

	if ((gain_selector == NULL) || (voltage == NULL))
		return OPTIC_STATUS_ERR;

	*voltage = 0;

	/* automatic gain correction */
	switch (type) {
	/*@ 🔴 #FAITHFUL-999zzzzzzzzzzd7 (A) -- THE AUTORANGE SET IS ORACLE TYPES 16..19 AND OURS WAS
	   17..19, SO THE DDMI CHANNEL NEVER AUTORANGED. Two binaries, one instruction pair:
	     ORACLE optic_calc_voltage @0x61cc          OURS (r484 mod_optic.ko @0x5c5c)
	       6204 addiu $3,$4,-0x10                     5c84 addiu $2,$4,-0x11
	       6208 sltiu $3,$3,0x4    ; 16,17,18,19      5c8c sltiu $2,$2,0x3   ; 17,18,19
	       6218 beqz  $3,0x6274                       5c90 bnez  $2,0x5d24
	   Oracle type 16 IS OPTIC_MEASURE_VOLTAGE_DDMI (the TS_TR pad the SFF-8472 VCC byte is
	   derived from) -- established in this tree by the caller's gain-selector byte layout and
	   re-confirmed here; W29:88 and W48 §1.3/§5 both already state the 16..19 gate, and the
	   DDMI landing plan (W46 F0-F6) never carried it, which is why the enum, the mux word, the
	   slot map, the vref literal and the ioctl all landed correct and this one line did not.
	   ⇒ CONSEQUENCE, and it is a HOST-FACING wrong value: the gain byte for this channel is
	   ctrl+0x16e (our gain_selector_ddmi), seeded 5 by optic_mm_init, and it is ALSO bits 18:16
	   of the slot-9 M_SET word at PMA 0xBE803158 -- a HARDWARE input gain, not an arithmetic
	   scale. With this case missing it can never leave 5, so slot 9 runs permanently at the
	   highest gain bank and its ADC code is outside the linear window. Measured: 22 pristine
	   captures r340..r484 read meas_voltage_ddmi 8693..8703 (q = published - 8192 = 501..511)
	   where stock on the SAME fibre-less bench reads 26719..26769 (q = 18527..18577).
	   ⭐ WHY THE GAIN IS THE ONLY CANDIDATE LEFT, stated as an argument rather than a guess:
	   q = (raw - dark)*factor / (gaincode << 11) with factor calibrated per bank as
	   ((N*gaincode*2^20/K)+64)*32 / (ref-dark), and N tracks the bank's reference current
	   (100 uA for banks 0..4, 20 uA for bank 5) -- so gaincode CANCELS and q is BANK-INVARIANT
	   inside the linear window. If our raw at bank 5 were in that window we would publish
	   stock's number whatever the bank. We do not, so our raw is outside it, and the autorange
	   is the only mechanism either side has for getting back in.
	   ⚠ AND THE CAPTURES SAY THE CHANNEL IS LIVE, NOT SILENT: a never-sampled channel gives
	   average[16] = 0 ==> q = 0 ==> exactly 8192 every boot. The spread of 10 counts is a real
	   noisy conversion, which is what rules out "the DDMI type is never measured". */
	case OPTIC_MEASURE_VOLTAGE_DDMI:
	case OPTIC_MEASURE_POWER_RSSI_1490:
	case OPTIC_MEASURE_POWER_RF_1550:
	case OPTIC_MEASURE_POWER_RSSI_1550:
		/** automatic gain correction */
		/*@ #FAITHFUL-999zzzzzzzzzzd7 (B) -- the DECREMENT threshold is 90% of full scale, not
		   80%. ORACLE `slti $4,$3,0x7334' @0x622c = 29492 = (1<<15) - (1<<15)/10, taken with
		   `bnez $4,0x6250' @0x6230 so the step-down fires on abs(raw) >= 29492. OURS emitted
		   `sltiu $4,$2,0x6667' @0x5d34 = 26215, i.e. `> (4<<15)/5' = 26214. The INCREMENT half
		   was already exact: `slti $3,$3,0x1999' @0x6234 = 6553 = (1<<15)/5, and the selector
		   ceiling `sltiu $4,$3,0x5' @0x625c == our `< 5'.
		   ⚠ THIS CONSTANT IS SHARED WITH TYPES 17/18/19, so it is not DDMI-local: it moves the
		   settle point of the 1490/1550 RSSI and RF channels too. That is a RESTORATION (the
		   oracle's own value at the oracle's own comparison), and it is inert on this bench,
		   where those three channels sit near zero and only ever take the INCREMENT arm. */
		if ((abs(reg_value) >= ((1<<15) - ((1<<15)/10))) &&
		    (*gain_selector > 0)) {
			*gain_selector -= 1;
		} else
		if ((abs(reg_value) < ((1<<15)/5)) && (*gain_selector < 5)) {
			*gain_selector += 1;
		} else
			break;

		return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
	default:
		break;
	}

	/**
	     (read_data - offset[]) * gain_correction[]
	U = --------------------------------------------  + Vref
			2^16 * gain_factor[]

	we use scaled values (integer):
	Vref * 2 = 1, 2, 3
	gain_factor = < <<2 >      1..64    gain_factor[2] = 4
	gain_correction =  < <<OPTIC_FLOAT2INTSHIFT_CORRFACTOR > ...
				~1*2^OPTIC_FLOAT2INTSHIFT_CORRFACTOR

	     (read_data - offset[]) * gain_correction[]
	U = --------------------------------------------  + Vref
			2^16 * gain_factor[]


	  (read_data - offset[]) * gain_correction[] >> OPTIC_FLOAT2INTSHIFT_CORRFACTOR
	= ------------------------------------------------------------------------------  + Vref >> 1
				2^16 * gain_factor[] >> 2

	save voltages with << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
	shift = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE - OPTIC_FLOAT2INTSHIFT_CORRFACTOR    .. 3

	     (read_data - offset[]) * gain_correction[]
	U = ------------------------------------------- + Vref << (OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE-1)
			gain_factor[] << (14-shift)


	      (read_data - offset[2]) * gain_correction[2]
	VDD = -------------------------------------------- + Vref << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
			gain_factor[2] << (13 - shift)

		     (read_data - offset[2]) * gain_correction[2]
	VBE1, VBE2 = -------------------------------------------- + Vref << (OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE-1)
				gain_factor[2] << (14 - shift )


	          (read_data - offset[]) * gain_correction[]
	U_corr = -------------------------------------------- + Vref << (OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE-1)
			gain_factor[] << (14 - shift)

	*/
	/*if(type == OPTIC_MEASURE_VOLTAGE_PN)
		OPTIC_DEBUG_ERR("avg: %d, off: %d, corr: %d, factor: %d",
				reg_value,
				gain->offset,
				gain->correction,
				gain->factor);
	*/
	temp = (reg_value - gain->offset) * gain->correction;
	if (type == OPTIC_MEASURE_VDD_HALF) {
		shift = 13 + OPTIC_FLOAT2INTSHIFT_CORRFACTOR -
			OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE;
	} else {
		shift = 14 + OPTIC_FLOAT2INTSHIFT_CORRFACTOR -
			OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE;
	}

	/*@ 🔴 #FAITHFUL (W48 D8): THE SHIFT AND THE DIVIDE BOTH REPORT, AND BOTH ERRORS ARE
	   RETURNED. Same class as W40 D7 one function over, and found the same way -- by the
	   return-set instrument rather than by reading the code.
	     ORACLE optic_calc_voltage, the denominator chain @0x62c0-0x630c:
	       62c8  bnez  $3, 0x62dc        ; $3 = gain->factor
	       62cc  movn  $5, $2, $4        ; DELAY SLOT: $5 = 11 if (type ^ 12) != 0
	       62d0  sw    $zero, 0x10($sp)  ; [factor == 0 path] err = 0
	       62d4  j     0x62f8            ; ...and SKIP the shift entirely
	       62d8  move  $5, $zero         ; DELAY SLOT
	       62dc  move  $4, $3            ; [factor != 0 path]
	       62e0  jal   0x3e14            ; optic_shift_u32 ( factor, shift, &err )
	       62e4  move  $6, $20           ; DELAY SLOT: &err -- so it IS argument 3
	       62e8  move  $5, $2            ; the shifted factor becomes the DIVISOR
	       62ec  lw    $2, 0x10($sp)
	       62f0  bnez  $2, 0x6358        ; the shift's error is RETURNED
	       62fc  jal   optic_div_round_i32   [R_MIPS_26]
	       6300  move  $6, $20           ; DELAY SLOT: &err
	       6308  lw    $2, 0x10($sp)
	       630c  bnez  $2, 0x6358        ; the divide's error is RETURNED
	   ⭐ WHY THE factor == 0 ARM MATTERS, and it is REACHABLE not theoretical: the oracle
	   deliberately jumps PAST the shift with $5 = 0, so `optic_div_round_i32' is handed a
	   ZERO DIVISOR and answers OPTIC_STATUS_DIV_BY_ZERO (-4701), which the caller then
	   returns. `gain->factor' is one byte of the mm-gain calibration row out of mtd1, so a
	   zeroed or unwritten row takes this path. Our old code computed `0 << shift' = 0,
	   divided by it, DISCARDED the resulting -4701 and published `*voltage = abs(0) = 0'
	   while returning OPTIC_STATUS_OK -- i.e. userland was told 0 mV was a valid reading.
	   ⚠ DELIBERATELY NOT TRANSCRIBED AS A BRANCH: the oracle's skip-the-call arm is an
	   optimisation, not a semantic. `optic_shift_u32(0, shift, &err)' returns 0 with err OK,
	   so both spellings hand the divide a zero divisor and produce the same code. Asserting
	   the branch would be asserting the EMISSION (METHOD 9); the property is that the divide
	   sees a zero divisor and that its verdict is returned.
	   ⚠ THE CODE IS -4701, NOT -4700. OPTIC_STATUS_DIV_BY_ZERO = -4701,
	   _DIV_SIGN_LOSS = -4702, _DIV_OVERFLOW = -4703 (drv_optic_error.h:251-255), and the
	   shift helper adds _SHIFT_SIGN_LOSS = -4706 / _SHIFT_OVERFLOW = -4707. I had this off by
	   one from memory before reading the header -- do not re-guess it.
	   ⭐ ALREADY CORRECT AND LEFT ALONE, so a later sweep does not "tidy" it: the Vref add
	   below is ASYMMETRIC in the oracle too -- the `type == 12' add @0x6328 is UNGUARDED
	   while the other arm tests `vref != 0' @0x6314-0x6334. Our `if (vref > OPTIC_VREF_0MV)'
	   guard on the else arm and the unguarded VDD_HALF arm already match that exactly. The
	   10-vs-11 denominator shift matches too (13/14 + CORRFACTOR - VOLTAGE_FINE). */
	factor = optic_shift_u32 ( gain->factor, (int8_t) shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_i32 ( temp, (int32_t) factor, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (type == OPTIC_MEASURE_VDD_HALF) {
		temp += (vref << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE);
	}
	else {
		if (vref > OPTIC_VREF_0MV)
			temp += (vref <<
				(OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE - 1));
	}
	*voltage = (uint16_t) abs(temp);

	return ret;
}


enum optic_errorcode optic_calc_temperature_int ( const uint16_t voltage_vdd,
					          const uint16_t voltage_vbe1,
					          const uint16_t voltage_vbe2,
	                                          uint16_t *t_nom )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	int8_t shift = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE -
		       OPTIC_FLOAT2INTSHIFT_LOG -
		       OPTIC_FLOAT2INTSHIFT_TEMPERATURE;
	uint32_t z, n, diff;
	int32_t ln;

	if (t_nom == NULL)
		return OPTIC_STATUS_ERR;

	/** Temperature calculation

	      q      VBE2 - VBE1             q           VBE2 - VBE1
	T = ----- * -------------------  = ----- * -------------------------
	    n * k            VDD-VBE2      n * k                  VDD-VBE2
		    ln (80 * -------- )            ln (80) + ln ( -------- )
			     VDD-VBE1                             VDD-VBE1

	q = 1,602177 e-19
	n = 1,011
	k = 1,380658 e-23

	we use scaled values (integer):
	q / n / k =  < *100 > = 1147819
	ln (80) = < <<OPTIC_FLOAT2INTSHIFT_LOG > = 4487
	VDD, VBE1, VBE2 = < <<OPTIC_FLOAT2INTSHIFT_VOLTAGE > = int 16
	ln (x<<OPTIC_FLOAT2INTSHIFT_LOG) = < <<OPTIC_FLOAT2INTSHIFT_LOG >

		1147819 / 100 * (VBE2 - VBE1) >> OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
	T = -----------------------------------------------------------------------------------------------------------------------------------------------
					            (VDD-VBE2) >> OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE << OPTIC_FLOAT2INTSHIFT_LOG
	    4487 >> OPTIC_FLOAT2INTSHIFT_LOG + ln ( ----------------------------------------------------------------------------- ) >> OPTIC_FLOAT2INTSHIFT_LOG
						    (VDD-VBE1) >> OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE

	save T with << OPTIC_FLOAT2INTSHIFT_TEMPERATURE [K]
	shift = (OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE - OPTIC_FLOAT2INTSHIFT_LOG) - OPTIC_FLOAT2INTSHIFT_TEMPERATURE ... 0

			1147819 * (VBE2 - VBE1)
	T = -------------------------------------------------------------
			  (VDD-VBE2) << OPTIC_FLOAT2INTSHIFT_LOG
	    ( 4487 + ln ( -------------------------------------- ) )* 100 << shift
					VDD-VBE1
	*/
	/*@ #FAITHFUL: THESE TWO GUARDS ARE IN THE ORACLE AND WE HAD THEM COMMENTED OUT.
	   oracle 0x6f9c-0x6fa8, and the code is -4001 = OPTIC_STATUS_POOR, not ERR:
	     6f9c  sltu $2, $18, $16     ; $2 = (vbe1 < vbe2)
	     6fa0  beqz $2, 0x707c       ; NOT(vbe1 < vbe2)  -> 0x707c
	     6fa4  sltu $2, $17, $16     ; $2 = (vdd  < vbe2)   [delay slot of the beqz]
	     6fa8  bnez $2, 0x707c       ; (vdd < vbe2)      -> 0x707c
	     707c  addiu $2, $zero, -0xfa1                   ; = -4001
	   Register map from the prologue: $17 = vdd (arg1), $18 = vbe1 (arg2),
	   $16 = vbe2 (arg3), $19 = t_nom (arg4). The NULL check at 0x6f94 returns -0x1,
	   which is OPTIC_STATUS_ERR, so our existing NULL arm was already exact.
	   ⚠ THE COMMENTED-OUT VERSION NAMED THE WRONG CODE (OPTIC_STATUS_ERR). Restoring it
	   verbatim would have handed userland -1 where 7.5.1 sends -4001.
	   🔴 BLAST RADIUS, CHECKED BEFORE WRITING THIS BECAUSE POOR IS THE CODE THAT BRICKED
	   THE OPTIC HALF ONCE (r194-r198): the only caller is optic_mm_temp_int_get, which
	   aborts on any non-OK, so a firing guard stops the internal-temperature channel
	   updating. It is inert for sane inputs, and the inputs here are the MEASURED VDD/2,
	   VBE1, VBE2 from optic_calc_voltage -- not the always-zero MM slots 5/8/9 -- with the
	   bench computing 343 K, so they satisfy both orderings today. The failure mode is also
	   LOUD (temperature stops moving) rather than a silently wrong value, which is the
	   direction to fail in. */
	if (voltage_vbe2 <= voltage_vbe1)
		return OPTIC_STATUS_POOR;

	if (voltage_vdd < voltage_vbe2)
		return OPTIC_STATUS_POOR;

	/*@ #FAITHFUL: the <<10 is optic_shift_u32(x, OPTIC_FLOAT2INTSHIFT_LOG) -- oracle
	   0x6fbc `jal 0x3e14` (the shift_u32 body) with $5 = 0xa = 10 set at 0x6fb8, then the
	   `lw`/`bnez` error test at 0x6fc8/0x6fcc. ⚠ Do NOT hand-write a zero-operand test to
	   match the oracle's `beqz $4, 0x6fdc` at 0x6fb0: that IS shift_u32's own early-out,
	   inlined by GCC into the caller. Calling the named helper reproduces it (W54). */
	diff = voltage_vdd - voltage_vbe2;
	n = optic_shift_u32 ( diff, OPTIC_FLOAT2INTSHIFT_LOG, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	diff = voltage_vdd - voltage_vbe1;
	n = optic_div_round_u32 ( n, diff, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* 🔴 THE abs() WAS IN THE WRONG PLACE, and this is the value-changing half of the patch.
	   Oracle: ln_lookuptable takes the RAW quotient (0x6ffc, no abs -- the quotient is
	   unsigned, so ours was a no-op there anyway), then +4487 at 0x7004, and THEN the abs
	   idiom at 0x7008-0x7010 (`sra $4,$2,0x1f` / `xor` / `subu` = abs of (ln + 4487)).
	   Ours took abs of the ln INPUT and none of the sum. Since vbe2 > vbe1 the quotient is
	   below 1<<LOG, so ln_lookuptable returns a NEGATIVE value and `ln + 4487` is
	   ln(80 * ratio) << LOG -- positive only while ratio > 1/80. Below that the oracle
	   reflects and we would have fed a negative into an unsigned divisor.
	   ⚠ ln_lookuptable's -1 error sentinel is DELIBERATELY not tested: the oracle does not
	   test it either (0x7000 is a bare `nop`, no compare on $2), so -1 + 4487 = 4486 is
	   absorbed on both sides. */
	ln = optic_ln_lookuptable ( n ) + 4487;
	if (ln < 0)
		ln = -ln;

	/*@ #FAITHFUL: the *100 is INLINE (oracle 0x7014-0x7024: sll 2 / sll 4 / addu = x20, then
	   sll 2 / addu = x100 -- shifts, no helper), and only the << shift is checked (0x7038
	   `jal 0x3e14` with $5 = 0 from 0x702c). shift == VOLTAGE_FINE(14) - LOG(10) -
	   TEMPERATURE(4) == 0, so this call is a no-op TODAY; it is written as the helper call
	   the oracle makes so that a future constant change is validated rather than silently
	   truncating. */
	n = optic_shift_u32 ( (uint32_t) (ln * 100), shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #FAITHFUL: the x1147819 is a RAW `mul` in the oracle too (0x705c, constant built by
	   `lui 0x11` + `ori 0x83ab` at 0x7050/0x7054 = 0x1183ab = 1147819), so it wraps
	   identically on both sides for a large vbe2-vbe1. */
	diff = voltage_vbe2 - voltage_vbe1;
	z = diff * 1147819;

	/*@ #FAITHFUL: NO abs() on the quotient -- the oracle stores it straight (0x7068
	   `sh $2,0x0($19)`), and the arithmetic err is the return value, loaded at 0x7070 in
	   the delay slot of `j 0x7080`. Ours wrapped this in abs() and returned OK regardless. */
	*t_nom = (uint16_t) optic_div_round_u32 ( z, n, &ret );

	return ret;
}

enum optic_errorcode optic_calc_temperature_ext ( const uint16_t
						  voltage_offset_pn,
					          const uint16_t tscal_ref,
						  const uint16_t voltage,
						  const uint16_t v0k_tref,
						  uint16_t *t_nom )
{
	int32_t temp;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t shift = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE -
		        OPTIC_FLOAT2INTSHIFT_TEMPERATURE;

	if (t_nom == NULL)
		return OPTIC_STATUS_ERR;

	/**
	temperature(nominal) = (v0k_tref [mV] - (U_corr [mv] - offset[mV])) * tscal_ref [K/mV] >> OPTIC_FLOAT2INTSHIFT_TSCALREF
	V = (v0k_tref [mV] - (U_corr [mv] - offset[mV])) / 1000 << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
	temperature(nominal) = V >> OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE * tscal_ref [K/mV] *1000 >> OPTIC_FLOAT2INTSHIFT_TSCALREF

	temperature stored as << OPTIC_FLOAT2INTSHIFT_TEMPERATURE
	shift = (OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE + OPTIC_FLOAT2INTSHIFT_TSCALREF) - OPTIC_FLOAT2INTSHIFT_TEMPERATURE
	temperature(nominal) = V * tscal_ref [K/mV] * 1000 >> shift */

	/*@ 🔴🔴 THE OFFSET IS SUBTRACTED, NOT ADDED. #200, patch 999b.
	   This read `u_corr = voltage - voltage_offset_pn;` and then `(temp - u_corr)`, which
	   expands to `temp - voltage + voltage_offset_pn` — the offset ADDED BACK. The oracle
	   subtracts BOTH terms:
	       ORACLE optic_calc_temperature_ext @0x6378
	         63ac  sll   $4, $7, 0xe          ; X = a3 << 14        (a3 = Vref, ctrl+0x68e)
	         63b0  addiu $5, $zero, 0x3e8     ; /1000
	         63b4  jal   optic_div_round_i32
	         63c8  subu  $19, $2, $19         ; X - a2              (a2 = measured voltage)
	         63cc  subu  $4, $19, $18         ; (X - a2) - a0       (a0 = the OFFSET)   <<<<
	         63d0  mul   $4, $4, $17          ; * a1                (a1 = tscal_ref)
	         63d4  addiu $5, $zero, 0x800     ; /2048 = 1<<TSCALREF
	   ⇒ `X - a2 - a0`, i.e. MINUS the offset. Two `subu` in a row, no negation between them.
	   ⚠ ARGUMENT MAPPING PROVEN AT BOTH CALL SITES, not assumed — this is the whole claim:
	     the oracle's sole caller `optic_mm_temp_ext_get` @0x9f34-0x9f40 loads
	     `a0 = ctrl+0x170` · `a1 = ctrl+0x658` · `a2 = a freshly measured local (sp+0x26)` ·
	     `a3 = ctrl+0x68e`; OUR caller (drv_optic_mm.c:1445) passes `meas->voltage_offset_pn`
	     as arg 1 and the raw `u_corr` from `optic_calc_voltage(…, OPTIC_VREF_0MV, …)` as
	     arg 3. Same roles on both sides, so the sign inversion is real and not an arg
	     permutation.
	   ⭐⭐ EVERY OTHER CONSTANT ALREADY MATCHED, which is what makes the sign the whole defect:
	     14 = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE · 2048 = 1<<TSCALREF(11) ·
	     1024 = 1<<(14-4) · the /1000 · and the oracle's tail
	     `sra $4,$2,0x1f` / `xor $2,$4,$2` / `subu $4,$2,$4` is the branchless abs() our
	     `abs()` already implements.
	   ⭐ THE ERROR IS 2 * offset IN THE BRACKET, so
	     `dt = 2*offset*tscal_ref*1000 / 2^21 ~= offset*tscal_ref*9.54e-4`. That is a CONSTANT
	     additive error which leaves the temperature-dependent term intact — exactly the
	     signature measured across four boots: the reported value TRACKED temperature while
	     sitting ~+95..100 K high (324 K -> in range; 331 -> 428/431; 332 -> 424; 349 -> 449).
	     A gain error would have scaled instead, and a garbage read would not have tracked.
	   ⇒ WHY IT MATTERS BEYOND THE LOG LINE: `optic_calc_codeword` refuses the extcorr table
	     read when temp_ext_corr leaves [223..423] and returns OPTIC_STATUS_POOR;
	     `optic_mpd_codeword_calc` propagates it; and `dualloop` — a **void** function — then
	     `return`s at drv_optic_common.c:1831 WITHOUT reaching
	     `for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++)`. So the bias/modulation servo never runs its
	     regulation loop, which is why bias_current is byte-identical (2263) across a 25 K
	     spread. This one expression is at the head of that chain.
	   ⚠ THE NAMING IS WHAT HID IT, and it is left deliberately un-refactored so the diff stays
	     one expression: our CALLER computes a local `u_corr` (the measured voltage) and passes
	     it into a PARAMETER named `voltage`; this function then built a SECOND local also
	     called `u_corr` = `voltage - offset`. Two different `u_corr` one frame apart. The
	     oracle has no such variable — it subtracts both terms inline, which is now what we do.
	   ⭐ AND IT REMOVES A SECOND HAZARD FOR FREE: `u_corr` was declared `uint16_t`, so
	     `voltage - voltage_offset_pn` WRAPPED whenever the offset exceeded the measured
	     voltage — turning a small negative into ~65500 and the temperature into nonsense.
	     The oracle keeps everything in the 32-bit `subu` chain and lets the final abs() deal
	     with a negative, which is what we now do. (This is why the local is deleted rather
	     than just re-signed: there is nothing left for it to hold.)
	   ✅ #200's OPEN HALF IS NOW CLOSED -- W40 D6, and the `1200` is GONE. This block used to
	     say the arity-5 fifth argument was "a separate defect" that "needs the field identified
	     on our side"; the field is identified and it is `config.measurement.v0k_tref'.
	       ORACLE optic_calc_temperature_ext @0x6378, prologue and first step:
	         63a0  andi  $7, $7, 0xffff     ; arg 4 is SIXTEEN bits, like args 1-3
	         6380  lw    $16, 0x40($sp)     ; frame is -0x30, so 0x30+0x10 = arg 5 = the out ptr
	         63a4  beqz  $16, 0x6428        ; out == NULL -> -1
	         63ac  sll   $4, $7, 0xe        ; X = arg4 << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
	         63b0  addiu $5, $zero, 0x3e8   ; /1000
	     ⇒ ARITY IS FIVE, PROVEN BY THE FRAME, not by counting registers: with a -0x30 frame the
	     first incoming STACK argument sits at 0x40($sp), and that is the pointer the NULL check
	     tests. $4..$7 are therefore all four register arguments, none of them the output.
	       ORACLE call site, optic_mm_temp_ext_get @0x9f34-0x9f4c:
	         9f34  lhu   $4, 0x170($16)     ; voltage_offset_pn
	         9f38  lhu   $5, 0x658($16)     ; config.measurement.tscal_ref
	         9f40  lhu   $6, 0x26($sp)      ; u_corr, the freshly measured voltage
	         9f3c  lhu   $7, 0x68e($16)     ; <<< THE FIFTH ARGUMENT'S SOURCE
	         9f44  addiu $2, $sp, 0x24      ; &t_nom ...
	         9f4c  sw    $2, 0x10($sp)      ; ... DELAY SLOT of the jal -> stack arg
	     ⭐ WHY 0x68e IS `v0k_tref' AND NOT A GUESS: it is a 16-bit load at tscal_ref's anchor
	     +0x36, and struct_offset.py reads OUR OWN kernel struct (from the module's DWARF, not
	     from the header by eye) as tscal_ref+0x30 = t_src, +0x34 = vdd_scal, +0x36 = v0k_tref --
	     the SAME three relative offsets as the oracle's 0x688 / 0x68c / 0x68e from 0x658. Three
	     consecutive fields, matching widths (4/2/2), matching order. Relative and not absolute
	     because optic_control is kernel-private: our absolute offsets run +0x1f8 higher, so an
	     absolute assertion here would FAIL for a correct port.
	     ⭐ AND THE VALUE IS NOT 1200 ON THIS UNIT -- it is 1255, read back by our own clone at
	     r140 (`optic mmcg' -> `t_src=1 vdd_scal=1024 v0k_tref=1255', all 19 fields byte-identical
	     to stock: port_scoping/stock_bench_baseline/clone_r140_optic_state.txt). So the hardcoded
	     1200 was wrong by 55 mV = 901 fine-volt units on the very unit we test on, and it would
	     be wrong by a DIFFERENT amount on any other unit, because this is per-unit calibration
	     data out of mtd1. A hardcoded constant cannot be right here even in principle.
	     ⚠ Sign check, so nobody "fixes" this back: v0k_tref enters with a PLUS and the other two
	     terms with a MINUS (`X - voltage - offset', the two consecutive subu at 0x63c8/0x63cc),
	     so RAISING v0k_tref RAISES the reported temperature. 1255 vs 1200 is +901 units in the
	     bracket, which at this unit's tscal_ref == 1004 is +901 * 0.478745 = +431 in K x 16,
	     i.e. +27 K. That is the OPPOSITE direction from W40 D4's -245 K, which is why neither
	     defect could be diagnosed from the reported value alone while the other stood. */
	/*@ 🔴 #FAITHFUL (W40 D7): ALL THREE DIVISIONS GO THROUGH THE CHECKED LAYER, and each
	   one's error is TESTED IMMEDIATELY and RETURNED. We were using the 4.5.0 two-argument
	   `optic_int_div_rounded', which cannot report anything, so three failure modes the oracle
	   propagates to userland were silently swallowed here and the function returned
	   OPTIC_STATUS_OK carrying a wrong number.
	     ORACLE optic_calc_temperature_ext @0x6378, the whole body, err at sp+0x10:
	       63a8  sw    $zero, 0x10($sp)      ; err = 0 -- DELAY SLOT of the NULL-check beqz,
	                                         ;   so it runs on both sides of that branch
	       63ac  sll   $4, $7, 0xe           ; a = v0k_tref << 14
	       63b0  addiu $5, $zero, 0x3e8      ; b = 1000
	       63b4  jal   optic_div_round_i32   [R_MIPS_26]
	       63b8  addiu $6, $sp, 0x10         ; &err -- DELAY SLOT, so it IS argument 3
	       63bc  lw    $3, 0x10($sp)
	       63c0  bnez  $3, 0x6430            ; err != 0 -> return err  (NOT a fixed code)
	       63c4  lw    $ra, 0x2c($sp)        ; DELAY SLOT: the $ra restore, not an argument
	       63c8  subu  $19, $2, $19          ; X - voltage
	       63cc  subu  $4, $19, $18          ; ... - offset
	       63d0  mul   $4, $4, $17           ; * tscal_ref
	       63d4  addiu $5, $zero, 0x800      ; / 2048 = 1 << OPTIC_FLOAT2INTSHIFT_TSCALREF
	       63d8  jal   optic_div_round_i32 ; 63e0/63e4  the SAME lw/bnez err test
	       63ec  sll   $4, $2, 0x7           ; 128*t ...
	       63f0  sll   $3, $2, 0x2           ;   ... -4*t = 124*t
	       63f8  addu  $4, $3, $2            ;   ... +t   = 125*t
	       63fc  sll   $4, $4, 0x3           ;   ... <<3  = 1000*t  (strength-reduced multiply)
	       6400  addiu $5, $zero, 0x400      ; / 1024 = 1 << (VOLTAGE_FINE - TEMPERATURE)
	       6404  jal   optic_div_round_i32 ; 640c/6410  the SAME lw/bnez err test
	       6414  sra   $4, $2, 0x1f ; 6418 xor ; 641c subu   ; branchless abs()
	       6424  sh    $4, 0x0($16)          ; the store is in the SUCCESS path's j delay slot
	   ⚠ ASSERT THE PROPERTY, NOT THE EMISSION: the `(125*t)<<3' sequence is GCC's
	   strength-reduction of `1000*t' and carries no semantic content -- do not "port" the
	   shifts. What is load-bearing is the DIVISOR (1024) and the checked call.
	   ⭐ WHAT THIS ACTUALLY BUYS, and it is not cosmetic: optic_div_round_i32 can return
	   OPTIC_STATUS_DIV_BY_ZERO, _DIV_OVERFLOW and _DIV_SIGN_LOSS (-4700/-4701/-4702). The
	   SIGN_LOSS arm is the reachable one here -- the bracket `X - voltage - offset' is signed
	   and goes negative whenever the measured voltage exceeds the V(0K) reference, which is
	   exactly the regime a mis-scaled reading lands in. CLAUDE.md already records that
	   substituting a shift for optic_div_round_i32 "deletes the -4701/2/3 reporting"; using
	   the unchecked two-argument form deletes it just as completely.
	   ⚠ The error is returned RAW, not remapped: the oracle's `bnez $3' arms fall into the
	   common epilogue which does `move $2,$3', i.e. the callee's code verbatim. Do not wrap
	   these in a single OPTIC_STATUS_ERR -- gate 6u (ret_set.py) is the instrument that cares,
	   and collapsing them is how an ours-only return-code row appears. */
	temp = optic_div_round_i32 ( v0k_tref << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE,
				    1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_i32 ( (temp - voltage - voltage_offset_pn) * tscal_ref,
				    1 << OPTIC_FLOAT2INTSHIFT_TSCALREF, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_i32 ( temp * 1000, 1 << shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*t_nom = (uint16_t) abs( temp );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_search_apd_saturation ( struct optic_control *p_ctrl,
			                           const uint16_t vapd,
			                           uint8_t *sat )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t index_low, index_high, index_center;
	ulong_t p_sat_last, p_sat_next;
	uint16_t *p_vapd_last, *p_vapd_next;
	int32_t diff;
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	if (sat == NULL)
		return OPTIC_STATUS_ERR;
#ifndef OPTIC_LIBRARY
	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_VAPD-
	                             OPTIC_TABLETYPE_INTERN_MIN] == false)
		return OPTIC_STATUS_APD_TBL;
#endif
	/*@ 999g / #192 — 7.5.1 PARITY FOR THE APD RANGE FAILURE, both halves observable.
	   The oracle FACTORS this check into optic_rangecheck_apd_dcdc @0x12b64 (76 B, a
	   2-arg APD-only checker) and has NO generalised optic_rangecheck_dcdc at all; its
	   rangecheck family is {itemp_nom, itemp_corr, etemp_nom, etemp_corr, apd_dcdc}.
	   Ours is one generalised checker with a selector, used at 7 sites (APD/CORE/DDR).
	   ⭐ THAT SHAPE DIFFERENCE IS INVISIBLE TO USERLAND AND IS DELIBERATELY KEPT — the
	     generalised checker also serves CORE and DDR, and splitting it would be a
	     4-function restructure for no observable gain.  What IS observable, and what
	     this hunk fixes, is the pair the oracle emits on failure:
	       (a) the RETURN CODE.  The oracle's checker returns -4504 and its caller
	           propagates it verbatim (`jal optic_rangecheck_apd_dcdc` @0x6488 then
	           `bnez $2,0x6618` @0x6490 — no remap).  We returned -4309, a 4.5.0 number.
	           Wrong return codes are userland-visible ABI bugs; stock omcid reads the
	           7.5.1 enums.
	       (b) the MESSAGE TEXT.  The oracle prints inside the checker at level 2 (=ERR,
	           and optic_debug_level initialises to 2, so it IS emitted on a stock boot):
	           optic_debug_print(2, "APD voltage range %d < %d < %d", min, value, max).
	           The argument order is MIN, VALUE, MAX — it prints the ASSERTION, not the
	           failure — which is the order we already passed, so only the wording moves.
	   ⚠ Do NOT fold the two compares into `(unsigned)(v-min) > (max-min)`: that is
	     equivalent only if min <= max, which nothing here enforces. */
	ret = optic_rangecheck_dcdc ( &(p_ctrl->config.range),
					OPTIC_DCDC_APD, vapd );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("APD voltage range %d < %d < %d",
				p_ctrl->config.range.vapd_min,
				vapd,
				p_ctrl->config.range.vapd_max);
		return OPTIC_STATUS_DCDC_APD_RANGE;
	}

	index_low = 0;
	index_high = p_ctrl->config.range.tabletemp_extcorr_max -
	             p_ctrl->config.range.tabletemp_extcorr_min;

	/* simple cases */
	if (vapd == table[index_low].vapd.vref) {
		*sat = table[index_low].vapd.sat;
		return OPTIC_STATUS_OK;
	}
	if (vapd == table[index_high].vapd.vref) {
		*sat = table[index_high].vapd.sat;
		return OPTIC_STATUS_OK;
	}
	if (vapd == p_ctrl->config.range.vapd_min) {
		*sat = p_ctrl->config.range.sat_min;
		return OPTIC_STATUS_OK;
	}
	if (vapd == p_ctrl->config.range.vapd_max) {
		*sat = p_ctrl->config.range.sat_max;
		return OPTIC_STATUS_OK;
	}

	/* lower than measured vapds? */
	if ( vapd < table[index_low].vapd.vref ) {
		/* interpolate between minimum sat and minimal calculated sat */
		p_sat_last = (ulong_t) &(p_ctrl->config.range.sat_min);
		p_sat_next = (ulong_t) &(table[index_low].vapd.sat);
		p_vapd_last = &(p_ctrl->config.range.vapd_min);
		p_vapd_next = &(table[index_low].vapd.vref);
	} else
	/* higher than measured vapds? */
	if ( vapd > table[index_high].vapd.vref ) {
		/* interpolate between maximum sat and maximal calculated sat */
		p_sat_last = (ulong_t) &(table[index_high].vapd.sat);
		p_sat_next = (ulong_t) &(p_ctrl->config.range.sat_max);
		p_vapd_last = &(table[index_high].vapd.vref);
		p_vapd_next = &(p_ctrl->config.range.vapd_max);
	} else {
		/* binary search */
		while (index_high - index_low > 1) {
			index_center = index_low +
			               ((index_high - index_low) / 2);

			if (vapd < table[index_center].vapd.vref)
				index_high = index_center;
			else if (vapd > table[index_center].vapd.vref)
				index_low = index_center;
			else {
				*sat = table[index_center].vapd.sat;
				return OPTIC_STATUS_OK;
			}
		}

		/* interpolate between two nearest sat values */
		p_sat_last = (ulong_t) &(table[index_low].vapd.sat);
		p_sat_next = (ulong_t) &(table[index_high].vapd.sat);
		p_vapd_last = &(table[index_low].vapd.vref);
		p_vapd_next = &(table[index_high].vapd.vref);
	}

	ret = optic_calc_ipol ( 1, p_sat_last, p_sat_next, vapd,
				      *p_vapd_last, *p_vapd_next, &diff );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_calc_ipol(): %d", ret);
		return OPTIC_STATUS_IPOL_APD;
	}

	*sat = *((uint8_t *) p_sat_last) + diff;
	return ret;
}

enum optic_errorcode optic_calc_current_offset ( const uint16_t
						 rssi_1490_dark_corr,
						 const uint16_t vapd_target,
						 const uint32_t *r_diff,
						 const uint16_t
						 rssi_1490_shunt_res,
						 uint16_t *current_offset )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp, diff;
	int8_t shift = OPTIC_FLOAT2INTSHIFT_CORRFACTOR +
		       OPTIC_FLOAT2INTSHIFT_VOLTAGE -
		       OPTIC_FLOAT2INTSHIFT_CURRENT_FINE;

	if (shift < 1)
		return OPTIC_STATUS_ERR;

	if (current_offset == NULL)
		return OPTIC_STATUS_ERR;

	/**
			RSSI1490dark_corr * Vapd
	Ioffset = -----------------------------------------------
		  (R_diff_low + R_diff_high + rssi_1490_shunt_res)

	RSSI1490dark_corr [<<OPTIC_FLOAT2INTSHIFT_CORRFACTOR]
	VAPD: V [<<OPTIC_FLOAT2INTSHIFT_VOLTAGE]
	R_diff_low, R_diff_high, rssi_1490_shunt_res: Ohm
	Ioffset: mA [<<OPTIC_FLOAT2INTSHIFT_CURRENT_FINE]

	shift = OPTIC_FLOAT2INTSHIFT_CORRFACTOR + OPTIC_FLOAT2INTSHIFT_VOLTAGE
	 	- OPTIC_FLOAT2INTSHIFT_CURRENT_FINE

			RSSI1490dark_corr * Vapd * 1000
	Ioffset = --------------------------------------------------------
		  (R_diff_low + R_diff_high + rssi_1490_shunt_res) << shift
	*/

	/*@ #FAITHFUL (W51 SEQ-DIFFERS, oracle @0x6634 size 0xe8, 3 jal / 0 jalr):
	   the oracle's chain is mult_u32 -> div_round_u32 -> div_round_u32 and ours was
	   raw-mult -> wrapper -> wrapper, so this is the one row in the cluster where a
	   CALL IS ADDED rather than a report re-wired. Ordered sequence now matches 3/3.
	   ⭐ THE FORMULA WAS ALREADY EXACT and that was verified, not assumed: the oracle
	   divides by the literal 64 at 0x66dc, and ours divides by (1 << shift) with
	   shift = CORRFACTOR(11) + VOLTAGE(9) - CURRENT_FINE(14) = 6, so 1 << 6 == 64.
	   W51 §1.2 step 3 also confirms ZERO additive terms in this chain -- all the
	   rounding lives inside optic_div_round_u32 -- so there is no term to misplace
	   here, unlike optic_calc_current_1490 mode 0 (+256) next door. */
	temp = optic_mult_u32 ( rssi_1490_dark_corr, vapd_target, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	diff = r_diff[0] + r_diff[1] + rssi_1490_shunt_res;

	/* ⭐ THIS is the reachable arm and the reason the patch is worth writing.
	   diff = r_diff[0] + r_diff[1] + rssi_1490_shunt_res is entirely fuse/config
	   derived, so an unprogrammed or zeroed calibration makes it 0. The oracle then
	   returns -4701 to its caller; optic_uint_div_rounded swallowed that into a local
	   and returned 0, so we reported OPTIC_STATUS_OK with a garbage current offset. */
	temp = optic_div_round_u32 ( temp, diff, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ⚠ THE `* 1000` STAYS A MULTIPLY, NOT optic_mult_u32. The oracle computes it as
	   ((x<<7) - (x<<2) + x) << 3 -- three inline shifts and no helper call -- so
	   converting it would ADD a call 7.5.1 does not make (same trap W51 flagged for
	   every shift in optic_calc_current_1490). GCC picks its own encoding for *1000;
	   the assertable property is that no jal appears between the two divides. */
	temp = optic_div_round_u32 ( temp * 1000, (1 << shift), &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*current_offset = (uint16_t) (temp);

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_calc_current_1490 ( const enum optic_rssi_1490_mode
					       rssi_1490_mode,
                           const uint16_t voltage_1490,
					       const uint16_t ext_att,
					       const uint16_t rssi_1490_shunt_res,
					       const uint16_t current_offset,
					       struct optic_fuses *fuses,
					       uint16_t *current_1490 )
{	/*@ #FAITHFUL-PORT(446) W455: the ours-only `bool *is_positive` 8th parameter is gone -- the oracle's
	   optic_calc_current_1490 @0x671c takes 7 (stack args at sp+0x38 current_offset / 0x3c fuses / 0x40
	   current_1490, frame 0x28). */
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp;
	int8_t shift;

	if (current_1490 == NULL)
		return OPTIC_STATUS_ERR;

	switch (rssi_1490_mode) {
	case OPTIC_RSSI_1490_DIFFERENTIAL:
		/**
				      	  	  	 meas_voltage_rx1490 * ext_att
		meas_current_rx1490 = ----------------------------   - current_offset
				          	  	  rssi_1490_shunt_res

		meas_voltage_rx1490: [V] << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
		meas_current_rx1490, current_offset: [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE
		ext_att: << OPTIC_FLOAT2INTSHIFT_EXTATT

		shift = OPTIC_FLOAT2INTSHIFT_CURRENT_FINE - OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE

				       	   	   meas_voltage_rx1490 << shift * 1000 * ext_att
		meas_current_rx1490 = ---------------------------------------------------  - current_offset
				       	   	   rssi_1490_shunt_res << OPTIC_FLOAT2INTSHIFT_EXTATT
		*/

		shift = OPTIC_FLOAT2INTSHIFT_CURRENT_FINE -
		        OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE;
		temp = (voltage_1490 << shift) * ext_att;

		/*@ #FAITHFUL (W51 CONVERT-SAFE): the oracle calls optic_div_round_u32 directly here
		   and propagates. Verdict CONVERT-SAFE = our EFFECTIVE sequence already matches the
		   oracle's (div_round_u32 x2), so only the report was missing -- no reordering.
		   ⚠ THE SHIFTS IN THIS FUNCTION STAY RAW. W51 measured every shift here as an inline
		   `sll`/`srl`: optic_shift_u32 is NEVER called in optic_calc_current_1490, so
		   converting `<< shift` or `>> EXTATT` would ADD a call 7.5.1 does not make.
		   ⭐ AND THE +256 IS ALREADY IN THE RIGHT PLACE, verified rather than assumed: the
		   oracle is `sll 0x3` / `addiu +0x100` / `srl 0x9` at 0x6788-0x6790, i.e.
		   `(t*1000 + 256) >> 9`, and ours is `temp *= 1000; temp += (1 << (EXTATT-1)); temp >>=
		   EXTATT` with EXTATT == 9 -- the same term between the same two steps. W51 also gives
		   the equivalence class: `(t*125 + 32) >> 6` is faithful, `(t*1000 + 32) >> 9` and
		   `(t*125 + 256) >> 9` are NOT. Do not "simplify" this expression. */
		temp = optic_div_round_u32 ( temp, rssi_1490_shunt_res, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		temp = temp * 1000;
		temp += (1 << (OPTIC_FLOAT2INTSHIFT_EXTATT - 1));
		temp = (temp >> OPTIC_FLOAT2INTSHIFT_EXTATT);

		if (temp > current_offset) {
			*current_1490 = (uint16_t) (temp - current_offset);
		} else {
			/*@ #FAITHFUL-999zzzzzzzzzzh8 (W350 §G; W51 §2, W19 §4.4): 7.5.1 SATURATES a below-offset current at 0
			   (`sltu` @0x6794 / `sh $zero` @0x67ac) -- no magnitude, no sign. Ours returned |v - D| with
			   an ours-only sign flag, so the OCAL average and meas_current_1490_rssi were non-zero where
			   stock's are 0. (The ours-only sign flag this arm also set is deleted -- #FAITHFUL-PORT(446).) */
			*current_1490 = 0;
		}

		break;

	case OPTIC_RSSI_1490_SINGLE_ENDED:
		/**
					  meas_voltage_rx1490
		meas_current_rx1490 = --------------------------
				      (700 + RCALMM / 2^7 * 300)

		meas_voltage_rx1490: [V] << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE
		meas_current_rx1490: [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE

		shift = 7 + OPTIC_FLOAT2INTSHIFT_CURRENT_FINE - OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE

				       meas_voltage_rx1490 << shift * 1000
		meas_current_rx1490 = ------------------------------------
					(700*128 + RCALMM * 300)
		*/

		shift = 7 + OPTIC_FLOAT2INTSHIFT_CURRENT_FINE -
	                    OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE;
		temp = (voltage_1490 << shift) * 1000;

		/*@ #FAITHFUL (W51 CONVERT-SAFE), mode 1. ⚠ W51 records that this arm's
		   `sll $4,$4,0x3` WRAPS for A >= 33,555 (A*128000 vs 2^32/128000 = 33,554.4), i.e.
		   silently, across the top ~49%% of the declared u16 domain -- and the oracle does NOT
		   check it (raw `sll`, not optic_shift_u32). That is an ORACLE property to reproduce,
		   not a bug to fix here; reachability depends on writers outside this function.
		   ⭐ The divisor `300*rcal_mm + 89600` is in [89600, 166100] and can never be 0, so
		   -4701 is unreachable on THIS arm (W51); mode 0's divisor can be 0 and it is not. */
		temp = optic_div_round_u32 ( temp,
					     (700 * 128) +
					     (fuses->rcal_mm * 300), &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		*current_1490 = (uint16_t) temp;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	/note: meas_value is current for RSSI_1490
		and voltage for RF_1550 and RSSI 1550
*/
/*@ #FAITHFUL-PORT 7.5.1 optic_mult_i32 @0x4068 (36 B stub) + its body @0x3ec8.
   ⭐⭐ A STUB/BODY SPLIT, and the stub half is load-bearing. @0x4068:
       4068  beqz $4, 0x4080          a == 0 ?
       406c  move $2, $6              (DELAY SLOT) $2 = the err out-ptr
       4070  beqz $5, 0x4080          b == 0 ?
       4078  j    0x3ec8              TAIL CALL into the 476-B body
       4080  sw   $zero, 0x0($2)      *err = 0
       4088  move $2, $zero           return 0
   i.e. a ZERO operand short-circuits to (0, no error) WITHOUT entering the overflow checks.
   The body @0x3ec8 then does:
       3ec8-3ee0  p = |a| * |b|
       3ef4-3f0c  divu p/|a| ; quotient != |b|  =>  MAGNITUDE OVERFLOW
       3f14-3f28  *err = -0x1261 ; optic_debug_print(level 2 = ERR, "multiplication overflow …")
       3f34-3f3c  slt/slt/beq  — do a and b have the SAME sign?
       3f44-3f48  negu $2,$8 ; blez  — different sign: negate, and if -p > 0 the negation itself
                                       overflowed (|a|*|b| had bit31 set)
       3f4c-3f64  *err = -0x1260 ; optic_debug_print(ERR, "mult sign loss …")
       3f7c/3f80  the error paths return 0
       3f84       *err = 0 on success, and the signed product is returned
   🔴 THIS IS WHY ko_audit FAILED THE r144 BLESS, and the gate was right. Patch 870's header said
   the oracle's helper error plumbing was "abstraction, omitted rather than invented" — but the
   helper does REAL WORK: it detects two distinct overflow conditions, returns a distinct code for
   each, and logs BOTH at ERR level. Plain `*` silently wraps, so on the 1490 path we would report
   a wrong optical power where stock reports an error. `optic_mult_i32` and `optic_mult_u32` are
   both NAMED FUNC symbols in the oracle (36 B each) and were ABSENT from our tree entirely.
   ⚠ Do NOT "simplify" the zero short-circuit into the body: the oracle checks it in the stub,
   before the divide, and the divide would fault on |a| == 0. */
int32_t optic_mult_i32 ( const int32_t a, const int32_t b,
				enum optic_errorcode *err )
{
	uint32_t ua, ub, p;

	/*@ stub half @0x4068: either operand zero -> (0, no error), no overflow checks. */
	if ((a == 0) || (b == 0)) {
		*err = OPTIC_STATUS_OK;
		return 0;
	}

	ua = (a < 0) ? (uint32_t)(-a) : (uint32_t) a;
	ub = (b < 0) ? (uint32_t)(-b) : (uint32_t) b;
	p  = ua * ub;

	/*@ body @0x3efc: the divu magnitude check. */
	if ((p / ua) != ub) {
		*err = OPTIC_STATUS_MULT_OVERFLOW;
		OPTIC_DEBUG_ERR("multiplication overflow in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 137);	/*@ 7.5.1 @0x3f1c/@0x3f74 */
		return 0;
	}

	/*@ body @0x3f34-0x3f48: sign restore, and catch a negation that overflowed. */
	if ((a > 0) != (b > 0)) {
		int32_t n = -(int32_t) p;

		if (n > 0) {
			*err = OPTIC_STATUS_MULT_SIGN_LOSS;
			OPTIC_DEBUG_ERR("mult sign loss in %s/%s #%d", OPTIC_CALC_SRC_751, __func__, 137);	/*@ 7.5.1 @0x3f4c/@0x3f74 */
			return 0;
		}
		*err = OPTIC_STATUS_OK;
		return n;
	}

	*err = OPTIC_STATUS_OK;
	return (int32_t) p;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_calc_power @0x6824 (80 B). THREE arguments and no table access.
   Oracle body, complete:
       683c  beqz  $6, ...            out-ptr NULL -> -1  (OPTIC_STATUS_ERR)
       6844  mul   $4, $5, $4         a * b
       684c  jal   optic_div_round_u32
       6850  addiu $5, $zero, 0x100   DELAY SLOT: divisor = 256 = 1<<8
       6854  sw    $2, 0x0($16)       *power = round(a*b / 256)
   ⭐ 1<<8 is OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE(14) + PSCALREF(11) - POWER(14) - CORRFACTOR(11)?
   NO — do not derive it. The oracle uses a LITERAL 0x100 and that is what is transcribed. Our
   4.5.0 code computed a `shift` from named constants and got 11; the oracle's divisor here is 8.
   Writing the literal keeps the two visibly different so nobody "simplifies" it back.
   ⚠ Callers: the two 1550 arms of optic_mm_power_get, which in 7.5.1 apply NO temperature
   correction factor at all — consistent with the oracle's row having no RSSI1550/RF1550 slot. */
enum optic_errorcode optic_calc_power ( const uint16_t a,
					const uint16_t b,
					uint32_t *power )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp;

	if (power == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL (oracle optic_calc_power @0x6824, 1 jal): the multiply STAYS RAW --
	   0x6844 `mul $4,$5,$4` with no helper -- and the single divide is checked.
	   ⭐ THE RETURN SHAPE IS THE POINT AND IT IS EASY TO GET WRONG. The oracle does NOT
	   branch on the error: it stores the quotient first (0x6854 `sw $2,0x0($16)`) and only
	   then returns err, loaded in the DELAY SLOT of `j 0x6864` (0x685c `lw $2,0x10($sp)`).
	   So on an arithmetic failure stock writes 0 to *power AND reports -- it does not leave
	   the destination untouched. An `if (ret) return ret;` before the store would be a
	   different function. */
	temp = (uint32_t) a * (uint32_t) b;
	*power = optic_div_round_u32 ( temp, 0x100, &ret );

	return ret;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_calc_power_rssi1490 @0x6874 (476 B). ABSENT from our tree before
   this patch; the 4.5.0 generic optic_calc_power was doing this job with the wrong arithmetic.
   Oracle argument map ($4,$5,$6,$7 then the stack at +0x48..+0x54 of a -0x38 frame):
       $4          range              68b8 jal optic_rangecheck_etemp_corr($4,$5,&idx)
       $5          temperature_ext    6898 andi ...,0xffff
       $6          t_corr base        68b4 move $20,$6 ; 69cc addu $20,$20,idx*32
       $7          scal_ref           689c andi $19,$7,0xffff
       sp+0x4a     meas_value         68a0 lhu  $17          (u16)
       sp+0x4e     parabolic_ref      68a4 lh   $21          🔴 SIGNED — matches patch 830's int16_t
       sp+0x52     dark_ref           68a8 lhu  $16          (u16)
       sp+0x54     *power             687c lw   $18          NULL -> -1

   🔴🔴 THREE REAL DEFECTS IN WHAT THIS REPLACES, not a refactor:
   (1) NO UNDERFLOW GUARD. Ours did `temp3 = (meas_value - dark_curr)` on uint16_t with no test.
       Oracle @68c0: `sltu $3,$16,$17` = dark < meas; if NOT, it stores *power = 0 (@68d0, in the
       delay slot, so unconditionally) and returns the rangecheck status. Ours wrapped to ~65535
       and produced a huge power reading from a dark current above the measurement.
   (2) WRONG DIVISORS AND ONE DIVISION TOO MANY. Ours divided the linear term by 1<<11
       immediately, the parabolic term by 1<<11 and then by 1<<14, and summed the two quotients.
       The oracle divides the parabolic term by 1<<14, multiplies by delta, ADDS the UNDIVIDED
       linear term, and divides the SUM by 1<<8 exactly once (@691c 0x4000, @69a8 0x100).
   (3) UNSIGNED ARITHMETIC ON A SIGNED INPUT. `parabolic_ref` is int16_t, so the parabolic term
       can be negative. Ours used optic_uint_div_rounded throughout, wrapping it. The oracle uses
       optic_div_round_i32 for BOTH interior divides (@6920, @69ac), then takes an explicit
       absolute value (@6a04-6a0c `sra $2,$4,0x1f ; xor ; subu`) and only then divides unsigned
       by 1<<11 (@6a10, 0x800 = OPTIC_FLOAT2INTSHIFT_CORRFACTOR).
   ⚠ ABSTRACTION NOTE, deliberate and pre-existing: the oracle's helpers carry an error out-param
   (a shared slot at sp+0x10 that every arm tests) and ours do not. That difference is in the
   helper layer, not introduced here, so the error plumbing is omitted rather than invented. */
enum optic_errorcode optic_calc_power_rssi1490 (
					const struct optic_config_range *range,
					const uint16_t temperature_ext,
					struct optic_table_temperature_corr
					*t_corr,
					const uint16_t scal_ref,
					const uint16_t meas_value,
					const int16_t parabolic_ref,
					const uint16_t dark_ref,
					uint32_t *power )
{
	enum optic_errorcode ret;
	uint16_t temp_index;
	uint16_t delta;
	uint16_t corr_factor;
	int32_t t, p;
	enum optic_errorcode mret = OPTIC_STATUS_OK;

	if (power == NULL)
		return OPTIC_STATUS_ERR;

	ret = optic_rangecheck_etemp_corr ( range, temperature_ext,
					    &temp_index );

	/* oracle @68c0-68d0: the dark-current guard, and *power = 0 sits in the branch's DELAY SLOT
	   so it is written on this path regardless. The rangecheck's status is what propagates. */
	if (dark_ref >= meas_value) {
		*power = 0;
		return ret;
	}

	/* 🔴 THE rangecheck rc is DISCARDED ON THE MAIN PATH -- we used to abort here and
	   7.5.1 does not. VERIFIED PERSONALLY, not taken from the spec: the exhaustive list of
	   every access to the oracle's error slot 0x10($sp) in this function is
	     0x68b0 sw $zero   (err = 0, delay slot of the NULL check -- always runs)
	     0x68c8 sw $2      (the RANGECHECK RC lands in the err slot, delay slot of the
	                        `bnez $3,0x68d4` dark-current branch, so on BOTH paths)
	     0x68ec sw $zero   (err = 0 again -- the rc is OVERWRITTEN)
	     0x6910 lw         (the FIRST read)
	   There is no `lw` of that slot between 0x68c8 and 0x68ec, so the rc cannot be tested.
	   On the multiply path (0x68fc) optic_mult_i32 writes *err on every one of its exits,
	   so it is gone there too. ⇒ An out-of-range external temperature does NOT abort the
	   RSSI computation in stock; it DEGRADES it to the clamped table row.
	   ⭐ SAFE FOR US ONLY BECAUSE 999zzzb ALREADY MADE THE CLAMP REAL: our
	   optic_rangecheck_etemp_corr writes temp_index on both rejection paths (0 at the
	   bottom, max-min at the top), matching 0x489c/0x4930. Before that patch, deleting this
	   abort would have indexed t_corr[] with an uninitialised value -- so this is a pair,
	   and the order it landed in mattered.
	   ⚠ NOT BENCH-OBSERVABLE, by construction: meas_power_1490_rssi reads 0 on stock AND on
	   the clone fiber-less, because there is no 1490 light. The oracle is the only
	   instrument for this row (METHOD 14). */

	delta = meas_value - dark_ref;

	/* parabolic term: (delta * parabolic_ref) / 2^14, then * delta.  Oracle @68fc-6968.
	   Every multiply goes through optic_mult_i32 so an overflow is REPORTED, not wrapped —
	   and each call is followed by the error test the oracle does (`lw $2,0x10($sp)` + bnez
	   after every single one, @6910/@6968/@6998/@69fc). */
	t = 0;
	if ((delta != 0) && (parabolic_ref != 0)) {
		t = optic_mult_i32 ( (int32_t) delta, (int32_t) parabolic_ref,
				     &mret );
		if (mret != OPTIC_STATUS_OK)
			return mret;
		/*@ #FAITHFUL C2 @0x6920: /16384 is a POWER OF TWO AND IS NOT A SHIFT. The helper
		   rounds half AWAY FROM ZERO on the magnitude, so `>> 14` is a different function
		   for every operand whose remainder reaches half the divisor, and systematically
		   different for negatives -- and it would delete the -4701/-4702/-4703 report.
		   W53 also measured ZERO arithmetic shifts in this function, so converting any of
		   its shifts to optic_shift_u32 would ADD a call 7.5.1 does not make. */
		t = optic_div_round_i32 ( t, 0x4000, &mret );
		if (mret != OPTIC_STATUS_OK)
			return mret;
		if (t != 0) {
			t = optic_mult_i32 ( t, (int32_t) delta, &mret );
			if (mret != OPTIC_STATUS_OK)
				return mret;
		} else {
			t = 0;
		}
	}

	/* linear term ADDED UNDIVIDED, then ONE divide by 2^8. Oracle @6974-69ac. */
	p = t;
	if (scal_ref != 0) {
		int32_t lin = optic_mult_i32 ( (int32_t) delta,
					       (int32_t) scal_ref, &mret );
		if (mret != OPTIC_STATUS_OK)
			return mret;
		p += lin;
	}
	/*@ #FAITHFUL C5 @0x69ac: same power-of-two-is-not-a-shift argument as C2. Note the
	   additive term: the linear term is added UNDIVIDED and this single /256 follows it, so
	   the `+` lands after both multiplies and before the divide (oracle 0x69a0 `addu`). */
	p = optic_div_round_i32 ( p, 0x100, &mret );
	if (mret != OPTIC_STATUS_OK)
		return mret;

	/*@ the temperature-correction factor is factor[0] — the row's FIRST slot, read at a FIXED
	   offset with no index arithmetic (oracle @69d4 `lhu $5,0x0($20)` where $20 = base+idx*32).
	   ⚠ 7.5.1 has only TWO factor slots and index 0 is the one this path consumes; there is no
	   RSSI1550/RF1550 factor at all. See the spec's D2 section. */
	corr_factor = t_corr[temp_index].factor[0].corr_factor;
	if ((p != 0) && (corr_factor != 0)) {
		p = optic_mult_i32 ( p, (int32_t) corr_factor, &mret );
		if (mret != OPTIC_STATUS_OK)
			return mret;
	} else {
		p = 0;
	}

	/* explicit absolute value, THEN an unsigned divide by 1<<CORRFACTOR. Oracle @6a04-6a1c. */
	if (p < 0)
		p = -p;
	/*@ #FAITHFUL C7 @0x6a14: the abs() is what makes the UNSIGNED helper legal here -- the
	   sign of the whole chain is discarded before this divide, and the oracle switches from
	   _i32 to _u32 at exactly this point. */
	*power = optic_div_round_u32 ( (uint32_t) p, 0x800, &mret );

	/*@ ⭐ THE ARITHMETIC err IS THE RETURN VALUE, NOT the rangecheck rc: oracle 0x6a24
	   `lw $2,0x10($sp)` sits in the DELAY SLOT of `j 0x6a2c` and is taken on EVERY success
	   path, so this exit is simultaneously C7's error path and the `return 0`. Returning
	   `ret` here would re-introduce the -4008/-4009 leak that deleting the abort above
	   removed -- the two edits are ONE change and must never be split, or the caller's
	   `bltz` (optic_mm_power_get @0xa1ec) aborts on the same input as before. */
	return mret;
}

enum optic_errorcode optic_calc_thresh_current ( const uint16_t
						 rssi_1490_scal_ref,
						 const uint16_t threshold,
						 uint16_t *thresh_current )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp;
	uint8_t shift;

	/**
	I = Power_threshold / rssi_1490_scal_ref

	power_threshold: [mW] << OPTIC_FLOAT2INTSHIFT_POWER
	rssi_1490_scal_ref: [mW/mA] << OPTIC_FLOAT2INTSHIFT_PSCALREF
	I: [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE
	*/

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz2): THE SHIFT IS 8, AND OURS WAS 11 — an 8x SCALE ERROR on
	   the received-power threshold current.
	   ORACLE @0x6a50: `jal 0x3e14` @0x6a84 is `optic_shift_u32` (the shared body — a `jal` to
	   the BODY under `R_MIPS_26 .text`, not to the named stub, which is why a name-keyed
	   callee scan misses it), and its shift amount is `addiu $5,$zero,0x8` @0x6a88 **IN THE
	   jal's DELAY SLOT**. The result is checked: `lw $2,0x10($sp)` @0x6a90 reads the helper's
	   error out-param and `bnez $2,0x6ad8` @0x6a94 returns it.
	   OURS emitted `sll $5,$5,0xb` @0x6a24 — 11, from
	   `VOLTAGE_FINE(14) + PSCALREF(11) - POWER(14)`. The formula is plausible and wrong; the
	   binary says 8.
	   ⛔ THE THREE `#define`s ARE NOT TOUCHED, DELIBERATELY — they have 52 / 6 / 7 other uses
	   between them, and this tree has already been burned once by widening a constant that
	   turned out to have two meanings (the r123 incident, whose blast radius landed in a
	   DIFFERENT module and no gate saw it). The fix is a LOCAL constant at this one site,
	   exactly as the mm_cfg FLOAT2INTSHIFT defect was fixed.
	   ⚠ Sibling shifts CHECKED rather than assumed, which is what makes this discriminating:
	   `optic_calc_temperature_int` is 10 == 10 ✓ and `optic_calc_voltage` is 10/11 and 13/14
	   ✓ — so the probe distinguishes a real error from the family. */
	shift = 8;

	temp = optic_shift_u32 ( threshold, (int8_t) shift, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #FAITHFUL (checked-arith CONVERT-SAFE, checked_arith_sweep.py): the oracle calls
	   optic_div_round_u32 DIRECTLY here and propagates its error; we reached it through the
	   4.5.0 wrapper optic_uint_div_rounded, which discards the out-param. Verdict CONVERT-SAFE
	   means our EFFECTIVE helper sequence already matches the oracle's, so only the report
	   was missing -- no reordering. Oracle sequence: div_round_u32. */
	/* ⚠ this function had NO `ret' local -- one is added above. Second time in this cluster
	   (optic_mm_calibrate was the first, and the compiler caught it there). */
	temp = optic_div_round_u32 ( temp, rssi_1490_scal_ref, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (thresh_current != NULL)
		*thresh_current = (uint16_t) temp;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_calc_thresh_voltage_1490 ( const enum
						      optic_rssi_1490_mode
						      rssi_1490_mode,
						      const uint16_t
						      thresh_current,
					       	      const uint16_t ext_att,
					       	      const uint16_t
						      rssi_1490_shunt_res,
					       	      const uint16_t
					       	      current_offset,
						      struct optic_fuses *fuses,
						      const bool force,
						      uint16_t *thresh_voltage )
{
	uint32_t temp;
	uint32_t rcal;
	uint8_t shift;

	if (thresh_voltage == NULL)
		return OPTIC_STATUS_ERR;

	if ((rssi_1490_mode == OPTIC_RSSI_1490_SINGLE_ENDED) &&
	    (force == false) && (*thresh_voltage != 0))
	    	return OPTIC_STATUS_OK;

	temp = thresh_current;

	switch (rssi_1490_mode) {
	case OPTIC_RSSI_1490_DIFFERENTIAL:
		/**
				      meas_voltage_rx1490 * ext_att
		meas_current_rx1490 = ----------------------------   - current_offset
				          rssi_1490_shunt_res

				     power_threshold                         rssi_1490_shunt_res
		thresh_voltage =  ( ------------------- + current_offset ) * -------------------
				     rssi_1490_scal_ref                           ext_att

		power_threshold: [mW] << OPTIC_FLOAT2INTSHIFT_POWER
		current_offset: [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE
		rssi_1490_scal_ref: [mW/mA] << OPTIC_FLOAT2INTSHIFT_PSCALREF
		ext_att: << OPTIC_FLOAT2INTSHIFT_EXTATT
		thresh_voltage: [V] << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE

		shift_pow = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE + OPTIC_FLOAT2INTSHIFT_PSCALREF - OPTIC_FLOAT2INTSHIFT_POWER
		shift_off = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE - OPTIC_FLOAT2INTSHIFT_CURRENT_FINE

				     power_threshold << shift_pow                                   rssi_1490_shunt_res << OPTIC_FLOAT2INTSHIFT_EXTATT
		thresh_voltage =  ( ------------------------------ + current_offset << shift_off ) * ---------------------------------------------------
				         rssi_1490_scal_ref                                               1000 * ext_att
		*/


		shift = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE -
			OPTIC_FLOAT2INTSHIFT_CURRENT_FINE;

		temp += (current_offset << shift);
		temp = (temp * rssi_1490_shunt_res);

		temp = optic_uint_div_rounded ( temp, 1000 );

		temp = (temp << OPTIC_FLOAT2INTSHIFT_EXTATT);

		temp = optic_uint_div_rounded ( temp, ext_att );
		break;
	case OPTIC_RSSI_1490_SINGLE_ENDED:
		/**
					  meas_voltage_rx1490
		meas_current_rx1490 = --------------------------
				      (700 + RCALMM / 2^7 * 300)

				     power_threshold        (700 + RCALMM / 2^7 * 300)
		thresh_voltage =    -------------------  *  --------------------------
				     rssi_1490_scal_ref                1000

		power_threshold: [mW] << OPTIC_FLOAT2INTSHIFT_POWER
		rssi_1490_scal_ref: [mW/mA] << OPTIC_FLOAT2INTSHIFT_PSCALREF
		thresh_voltage: [V] << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE

		shift_pow = OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE + OPTIC_FLOAT2INTSHIFT_PSCALREF - OPTIC_FLOAT2INTSHIFT_POWER

				     power_threshold << shift_pow      (700 * 128 + RCALMM * 300)
		thresh_voltage =  ( ------------------------------  * ----------------------------
				         rssi_1490_scal_ref                  1000 << 7
		*/

		rcal = (700 * 128) + (fuses->rcal_mm * 300);

		temp = temp * rcal;

		temp = optic_uint_div_rounded ( temp, 1000 << 7 );

		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	*thresh_voltage = (uint16_t) temp;

	return OPTIC_STATUS_OK;
}

/*@*
   #FAITHFUL-PORT(473 calc offset) — 999zzzzzzzzzzl7, W602 §0x6c88: 7.5.1 optic_calc_offset @0x6c88 (120 B).
     6c98  jal optic_dcdc_apd_get(ctrl, &rb)   rc != 0 -> return it (@0x6ca0), current_offset NOT updated
     6cac  rb != 0 -> v = vapd_target (lhu 0x5ac @0x6cd0)
     6cb8  else optic_dcdc_apd_voltage_get(ctrl, &v, &e), rc != 0 -> return it
     6ce8  tail optic_calc_current_offset(dark_corr, v, r_diff, shunt, &current_offset)
   Sole caller in 7.5.1: optic_mm_calculate @0xa43c (ours: optic_thread_measure).
   ⚠ optic_dcdc_apd_get's -1 is the SHADOW-CONSISTENCY test (shadow == readback = out of step),
     not a hardware failure — see its own comment in drv_optic_dcdc_apd.c.
   🔴 THIS REPLACES optic_calc_offset_and_thresh, a 4.5.0 body that also ran
     optic_calc_thresh_voltage_1490 twice (LOS/OVL) and returned THEIR rc. 7.5.1 never calls that
     function (zero references, W601 §13) and computes no threshold voltage anywhere: its RX
     LOS/overload alarms compare measured power in optic_check_rx_alarm. Do not re-add them.
*/
enum optic_errorcode optic_calc_offset ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	enum optic_activation mode = OPTIC_DISABLE;
	uint16_t vapd;
	int16_t regulation_error;

	ret = optic_dcdc_apd_get ( p_ctrl, &mode );		/*@ oracle @0x6c98 */
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (mode == OPTIC_DISABLE) {				/*@ oracle @0x6cac `bnez` on rb */
		/* GPONSW-686: read back VAPD voltage before calculation */
		ret = optic_dcdc_apd_voltage_get ( p_ctrl, &vapd, &regulation_error);
		if (ret != OPTIC_STATUS_OK)
			return ret;
	} else {
		vapd = p_ctrl->calibrate.vapd_target;		/*@ oracle @0x6cd0 */
	}

	return optic_calc_current_offset (
				p_ctrl->config.measurement.rssi_1490_dark_corr,
				vapd,
				p_ctrl->config.dcdc_apd.r_diff,
				p_ctrl->config.measurement.rssi_1490_shunt_res,
				&(p_ctrl->calibrate.current_offset) );
}

/*
 * This function is required by
 *  - optic_ll_rx_dsm_reset()
 *  - optic_thread_measure()
 */
enum optic_errorcode optic_calc_lol_thresh ( const uint32_t base,
					     const uint8_t limit_low,
					     const uint8_t limit_high,
					     int32_t *low_tresh,
					     int32_t *high_tresh)
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	int32_t low, high, temp;

	temp = base;
	/* calculate twos complement */
	/* check for 24 bit twos complement value? */
	if (temp & 0x800000)
		temp -= (1<<24);

	low  = abs(temp) * limit_low;
	high = abs(temp) * limit_high;

	/*@ #FAITHFUL: oracle optic_calc_lol_thresh @0x6d00 makes exactly TWO checked calls, both
	   UNSIGNED (`jal optic_div_round_u32` at 0x6d38 and 0x6d60, each with
	   `addiu $5,$zero,0x64` = 100), and leaves both MULTIPLIES RAW (`mul $4,$4,$16` at 0x6d14
	   and `mul $4,$19,$16` at 0x6d58) -- so converting the multiplies would ADD calls 7.5.1
	   does not make. We used the SIGNED wrapper and discarded both errors.
	   ⭐ THE VALUES ALREADY AGREE, and that only became true earlier today: the oracle has this
	   function's `base` CONSTANT-FOLDED to -987981 (`lui 0xfff0` + `ori 0xecb3`), which is
	   `0xF0ECB3 - (1<<24)`, and 999zzzza9 corrected OPTIC_RX_DSM_CTRL_OFFS from 0xF1197C to
	   0xF0ECB3. Before that patch every threshold this function produced was 1.1% off.
	   ⚠ THE RETURN BECOMES `ret`, matching the oracle -- but note its CALLER discards it on
	   both sides (`optic_ll_rx_lolalarm_thresh_set` ends `move $2,$zero` at 0x153c8 with no
	   test of the callee's rc), so this propagation is faithful rather than useful. Do not
	   "improve" the caller to check it. */
	*low_tresh = temp - (int32_t) optic_div_round_u32 ( low, 100, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*high_tresh = temp + (int32_t) optic_div_round_u32 ( high, 100, &ret );

	return ret;
}

static uint32_t optic_ln2_arithmentic ( void )
{
	const uint32_t ln2 = 744261118 >> (30-OPTIC_LOG_GRANULARITY);

	return ln2;
}

uint32_t optic_ld_arithmentic ( uint32_t value )
{
	uint32_t border = 2 << OPTIC_LOG_GRANULARITY;
	uint8_t i = 0;
	uint32_t ld = 0;

	while (value >= border) {
		i++;
		value >>= 1;
	}

	ld = i << OPTIC_LOG_GRANULARITY;

	if (value) {
		for (i=OPTIC_LOG_GRANULARITY; i; i--) {
			value *= value;
			if (value >= border) {
				ld += (1 << (i-1));
				value >>= 1;
			}
			value >>= OPTIC_LOG_GRANULARITY;
		}
	}

	return ld;
}

uint32_t optic_ln_arithmentic (uint32_t value )
{
	uint32_t temp = optic_ld_arithmentic(value) * optic_ln2_arithmentic();

	return optic_uint_div_rounded ( temp, 1 << OPTIC_LOG_GRANULARITY );
}

/**

	\param value   input is shifted to the left by
	               OPTIC_TABLE_FLOAT2INT_SHIFT

	\return        output is shifted to the left by
	               OPTIC_TABLE_FLOAT2INT_SHIFT
*/
int32_t optic_ln_lookuptable ( uint32_t value )
{
#define OPTIC_LN_LOOKUP_MAX 6
/* for OPTIC_LN_LOOKUP_GRANULARIRY=4: 1/2^4,  steps = 0,0625 (decimal) */
#define OPTIC_LN_LOOKUP_GRANULARITY 4

#define OPTIC_LN_LOOKUP_SHIFT (OPTIC_FLOAT2INTSHIFT_LOG - OPTIC_LN_LOOKUP_GRANULARITY)
#define OPTIC_LN_LOOKUP_VALUES (OPTIC_LN_LOOKUP_MAX << OPTIC_LN_LOOKUP_GRANULARITY)

	int8_t i;
	int32_t split;
	int32_t ret;
	int32_t div;
	enum optic_errorcode err = OPTIC_STATUS_OK;
	static uint8_t step = 1 << OPTIC_LN_LOOKUP_SHIFT;

#if (OPTIC_FLOAT2INTSHIFT_LOG == 10)
	/* calculated for OPTIC_FLOAT2INTSHIFT_LOG = 10 */
	static int LN[OPTIC_LN_LOOKUP_VALUES] = {
	-2839, -2129, -1714, -1420, -1191, -1004,  -847,  -710,
	 -589,  -481,  -384,  -295,  -213,  -137,   -66,     0, /* .. 1,00 */
	   62,   121,   176,   228,   278,   326,   372,   415,
	  457,   497,   536,   573,   609,   644,   677,   710, /* .. 2,00 */
	  741,   772,   802,   830,   858,   886,   912,   938,
	  964,   988,  1012,  1036,  1059,  1081,  1103,  1125, /* .. 3,00 */
	 1146,  1167,  1187,  1207,  1226,  1246,  1264,  1283,
	 1301,  1319,  1336,  1353,  1370,  1387,  1403,  1420, /* .. 4,00 */
	 1435,  1451,  1466,  1482,  1497,  1511,  1526,  1540,
	 1554,  1568,  1582,  1596,  1609,  1622,  1635,  1648, /* .. 5,00 */
	 1661,  1673,  1686,  1698,  1710,  1722,  1734,  1746,
	 1757,  1769,  1780,  1791,  1802,  1813,  1824,  1835  /* .. 6,00 */
	};
#else
	#error RECALCULATE ln lookuptable !!!
#endif

	i = value >> OPTIC_LN_LOOKUP_SHIFT;
	if ((i) && (i < OPTIC_LN_LOOKUP_VALUES)) {
		ret = (int32_t) LN[i-1];
		split = value - (i<<OPTIC_LN_LOOKUP_SHIFT);
		/*@ #FAITHFUL (W51/W52 CONVERT-SAFE): this function returns a VALUE, not an errorcode,
		   so it cannot propagate -- and the oracle does not either. It SIGNALS with a
		   SENTINEL: `optic_ln_lookuptable` @0x6f5c materialises `addiu $3,$zero,-0x1` and
		   returns it (`move $2,$3` in the `jr`'s delay slot), and it DOES consume the error
		   (one load of its err slot at 0x10($sp)). Our out-of-range path already returns
		   0xFFFFFFFF, which is that same -1 as an int32 -- so the arithmetic failure now takes
		   the existing sentinel path instead of returning a silently wrong logarithm.
		   ⚠ Do NOT invent an errorcode out-parameter here to "improve" it: the oracle's
		   signature is a plain value return and every caller expects the sentinel. */
		div = optic_div_round_i32 (split * (LN[i] - LN[i-1]), step, &err);
		if (err != OPTIC_STATUS_OK)
			return 0xFFFFFFFF;
		return ret + div;
	}

	return 0xFFFFFFFF;
}



/*@ #FAITHFUL-PORT 7.5.1 optic_float_init @0x424c (108 B) — #192, patch 950.
   `(a << s) / b`, both steps through the checked-arithmetic layer patch 910 added.

   Oracle control flow, and the two things that are easy to get wrong:
       seb $5,$6                  ; @0x4264 — in the DELAY SLOT of `bnez $4`, so `s` is
                                  ;   sign-extended to int8_t on BOTH paths
       if (a == 0) { err = 0; v = 0; }          ; @0x4268 sw $zero, err
       else { v = optic_shift_i32 ( a, s, &err );
              if (err) return err; }            ; @0x4288/@0x428c — returns err AS THE VALUE
       v = optic_div_round_i32 ( v, b, &err );
       movn $2,$3,$3                            ; @0x42a0 — if (err) v = err
       return v;
   🔴 THE RETURN VALUE CONFLATES RESULT AND ERROR. Both failure arms put the negative
     error code in $2, which is also where the quotient lives. That is not a decompilation
     artefact — it is two separate instructions doing it deliberately (a direct return and
     a conditional move), so a caller has to test for a negative. Our signature keeps
     int32_t rather than adding an out-parameter, because changing it would make every
     call site diverge from the oracle's.
   ⚠ THIS IS A BLOCKER-REMOVER, NOT A FEATURE: it is the leaf under
     `fcsi_tia_gain_set` -> `optic_init_mpdcf` -> `optic_tiagain_to_cfratio` and under
     `mm_ddmi_electrical_voltage_get`, both of which are still absent. Porting it now is
     the DATA-FIRST ordering — the leaf lands before the callers that need it. */
int32_t optic_float_init ( const int32_t a, const int32_t b, const int8_t s )
{
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int32_t v = 0;

	if (a != 0) {
		v = optic_shift_i32 ( a, s, &err );
		if (err != OPTIC_STATUS_OK)
			return (int32_t) err;
	}

	v = optic_div_round_i32 ( v, b, &err );
	if (err != OPTIC_STATUS_OK)
		v = (int32_t) err;

	return v;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_tiagain_to_cfratio @0x85d4 (204 B) -- #192, patch 997.
   A pure function: TIA gain code (4 bits) -> coarse/fine ratio in Q11. Touches NO
   optic_control state at all -- a0 is a scalar and a1 is the out-pointer.

   🔴🔴 THE TABLE IS IN .rodata, **NOT** IN optic_control, AND A SPEC IN THIS TREE SAYS
   OTHERWISE. OPTIC_MPD_INIT_FIELD_MAP_2026-08-11.md (lines 535/542/1387) lists this
   function as a cross-site for the fuse gain bytes ctrl+0x608/0x609, reading the
   `lwl/lwr` block as `ctrl + 0x600`. The RELOCATIONS refute it outright:
       85d4: lui   $3, 0x0        ; R_MIPS_HI16 .rodata
       85d8: addiu $2, $3, 0x600  ; R_MIPS_LO16 .rodata   => $2 = .rodata + 0x600
       85dc: lwl   $13, 0x600($3) ; R_MIPS_LO16 .rodata
   There is no optic_control pointer anywhere in the span. Anyone starting from that
   spec would try to source these 32 bytes from ctrl+0x600 and produce garbage.
   ⭐ NEITHER ctx_access NOR A ctrl-DISPLACEMENT SCAN COULD HAVE CAUGHT THAT, because the
     base is a different SECTION entirely -- only the relocation says so.

   THE TABLE, read verbatim out of the oracle at .rodata+0x600 (file offset 0x25690 +
   0x600), 32 bytes, big-endian uint16_t x16.
   ⭐ A FREE TRANSCRIPTION CHECK, AND IT IS ASSERTED IN GATE 2dq: the table is SYMMETRIC
     under nibble swap, i.e. tia_cf[(hi<<2)|lo] == tia_cf[(lo<<2)|hi] for all hi,lo in
     0..3 -- so the 4-bit index is two independent 2-bit gain stages. [1]==[4]==27,
     [2]==[8]==38, [3]==[12]==57, [6]==[9]==94, [7]==[13]==140, [11]==[14]==194. A typo
     almost certainly breaks the symmetry, which is why the property is worth more than
     re-reading the digits. (Observed, verified on the binary; no physics is claimed.)
   ⚠ `lhu`, NOT `lh`: the table is UNSIGNED. Signing it would be silent for all 16
     current values (max 290) and wrong the moment the table changes.
   ⚠ `static const` where the oracle's is function-local non-`static` -- so GCC copies
     it to the stack there (lwl/lwr x8 -> sw to sp+0x10..0x2f) and we do not. That is a
     CODEGEN difference only, and it is the reason a ko_audit SIZE row here means
     nothing.

   THE ARITHMETIC, with every width, and TWO DELAY SLOTS THAT CARRY REAL WORK:
     sll $4,$4,0x1 @0x865c is the delay slot of `beqz $2,0x868c` => the index doubling
       runs even on the REJECT path. Harmless, but it does not belong inside the `if`.
     sll $4,$4,0x2 @0x8674 is the delay slot of `jal optic_float_init` => a0 is
       computed BEFORE the call. Reading straight down would place it after.
   ⭐⭐ THE SHIFT IS 2 + 9 = 11 = OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO, and our own
     struct comments already describe the stored quantity that way. So the real-world
     value is tia_cf[gain] / 10 held in Q11 -- an independent confirmation of the whole
     decode from OUR side of the tree.
   ⚠ DO NOT FOLD <<2 and <<9 INTO <<11. It breaks the link to the fixed-point constant
     and, worse, changes which argument optic_float_init sees -- its overflow check is
     computed on `a`, so folding MOVES the check.
   ⚠ ARGUMENT ORDER IS (value, DIVISOR, SHIFT) = (x, 10, 9). Swapping 10 and 9 yields
     round((x<<10)/9), which is plausible-looking and silently wrong.
   ⚠ THE NULL CHECK PRECEDES THE RANGE CHECK. Reversed, a NULL pointer with an
     out-of-range gain would return -4001 instead of -4014.

   OVERFLOW: max entry 290 => a = 1160 => a<<9 = 593,920 => /10 = 59,392. Every one of
   the 16 results (2253 5530 7782 11674 5530 13926 19251 28672 7782 19251 26624 39731
   11674 28672 39731 59392) fits uint16_t, so the store is lossless for every legal
   input and optic_float_init's -4701/-4706/-4707 arms are UNREACHABLE from here.
   ⚠ 59392 > INT16_MAX, so the destination must be uint16_t and never int16_t.
   ⚠ optic_float_init CONFLATES result and error in its return value and this caller
     does NOT test for a negative -- it stores whatever came back. That is FAITHFUL and
     it is safe only because of the analysis above. Do not "improve" it by adding a
     check the oracle lacks. */
enum optic_errorcode optic_tiagain_to_cfratio ( const uint8_t gain,
						uint16_t *cfratio )
{
	static const uint16_t tia_cf[16] = {  11,  27,  38,  57,
					     27,  68,  94, 140,
					     38,  94, 130, 194,
					     57, 140, 194, 290 };

	if (cfratio == NULL)
		return OPTIC_STATUS_INVAL;		/*@ -4014, @0x8688 */

	if (gain >= 16)
		return OPTIC_STATUS_POOR;		/*@ -4001, @0x868c */

	*cfratio = (uint16_t) optic_float_init ( (int32_t) tia_cf[gain] << 2,
						 10, 9 );

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_init_mpdcf @0x2258 (272 B) -- #192, patch 997.
   Recomputes the MPD coarse/fine ratio(s) from the FCSI gain-value selector. Zero
   locks, zero anon callees, zero jalr, one bounded 3-iteration loop.

   🔴 FOUR CONTROL-FLOW FACTS, EACH ONE A TRANSCRIBER TRAP, ALL FOUR MEASURED:
   1. `mode == 3` does BOTH -- the 3-element loop AND THEN the debug shadow if the flag
      is set. The join is the fall-through at @0x22c8 (`j 0x2338`, delay slot
      `lw $2,0x77c`).
   2. `mode < 3` WITH DEBUG ON IGNORES `mode` ENTIRELY: it writes the single scalar
      shadow using config.debug.tia_gain_selector, not mode's array slot. Easy to
      "fix" into an indexed write; that would be wrong.
   3. `mode > 3` IS NOT AN ERROR. It skips straight to the debug-shadow test and
      returns 0. Adding a range check would diverge.
   4. The callee's return code is DISCARDED at all three call sites -- no `beqz $2` /
      `bnez $2` follows any of them, and at @0x2334 $2 is immediately overwritten by
      `lw 0x77c`. FAITHFUL; do not add propagation. The only error this function
      returns is -4802, from its own config_read gate.

   ⚠ THE OUT-POINTER ARITHMETIC IS FACTORED AND NOT OBVIOUSLY EQUAL. GCC emits
     `addiu $5,$5,0x288` / `sll $5,$5,1` / `addu $5,$16,$5` / `addiu $5,$5,0x4`, i.e.
     ctrl + 2*(mode + 0x288) + 4 == ctrl + 0x514 + 2*mode. The trailing +4 is the DELAY
     SLOT of the `jal` @0x2330 -- it is part of the destination address, not of the next
     statement. Verify the identity by hand when reading the dump; it closes
     CAL_TRIMMING_CFRATIO_ORACLE_SPEC's residual-uncertainty item 7, which could not
     establish that block's live-in.
   ⚠ `srav` USES ONLY THE LOW 5 BITS OF THE SHIFT AMOUNT. 4 * tia_gain_selector with a
     uint8_t selector can reach 1020; MIPS silently takes & 31, while C's `>>` by >= 32
     is UNDEFINED. Real selectors are 2-bit so it never bites in practice -- but the
     mask below is the faithful transcription and "cleaning it up" changes behaviour on
     corrupt config. `srav` == `srlv` here because gvs arrives via `lhu`, so bit 31 is
     always 0.
   ⚠ config_read[] IS A bool[] FOR US AND A uint32_t[] FOR THE ORACLE (0x7d0 + 4*type).
     The mapping is SEMANTIC, by enum member, never by byte offset -- ctrl+0x7d8 is
     index 2 == FCSI and ctrl+0x7e0 is index 4 == MPD. This tree already uses exactly
     that mapping at drv_optic_common.c's OPTIC_STATE_TABLE_CALC gate.
   ⚠ THE `mode &= 0xFF` AT @0x227c IS A DELAY SLOT and therefore unconditional; our
     uint8_t parameter encodes it, so no explicit mask is needed.
   ⭐ FOUR OF THE FIVE ORACLE CALLERS ALREADY EXIST HERE (cal_mpd_dbg_gain_set,
     cal_mpd_gain_set, fcsi_cfg_set, mpd_cfg_set; the fifth, fcsi_tia_gain_set, is
     absent). Their call sites are NOT added by this patch -- each needs its own
     placement decided against its own oracle body, and guessing four at once is how a
     bundle acquires four silent divergences. Landing the function first is the
     DATA-FIRST half; the wiring is the next patch. */
enum optic_errorcode optic_init_mpdcf ( struct optic_control *p_ctrl,
					const uint8_t mode )
{
	enum optic_powerlevel pl;
	uint8_t sel;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_FCSI] == false)
		return OPTIC_STATUS_CAL_CONFIG_INCOMPLETE;	/*@ -4802, @0x2348 */
	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_MPD] == false)
		return OPTIC_STATUS_CAL_CONFIG_INCOMPLETE;	/*@ -4802, @0x2348 */

	if (mode == (uint8_t) OPTIC_POWERLEVEL_MAX) {
		/*@ @0x2294-0x22c4: refresh ALL power levels, then fall into the
		   debug-shadow test below (trap 1). */
		for (pl = OPTIC_POWERLEVEL_0; pl < OPTIC_POWERLEVEL_MAX; pl++) {
			sel = p_ctrl->config.monitor.tia_gain_selector[pl];
			(void) optic_tiagain_to_cfratio (
				(uint8_t) ((p_ctrl->config.fcsi.gvs >>
					    ((4 * sel) & 31)) & 0xF),
				&(p_ctrl->coarse_fine_ratio_mpd[pl]) );
		}
	} else if (mode < (uint8_t) OPTIC_POWERLEVEL_MAX) {
		if (p_ctrl->config.debug_mode == false) {
			/*@ @0x2308-0x2330: the single indexed write. Reached ONLY
			   with debug OFF, so the test below cannot fire (trap 2). */
			sel = p_ctrl->config.monitor.tia_gain_selector[mode];
			(void) optic_tiagain_to_cfratio (
				(uint8_t) ((p_ctrl->config.fcsi.gvs >>
					    ((4 * sel) & 31)) & 0xF),
				&(p_ctrl->coarse_fine_ratio_mpd[mode]) );
		}
	}
	/* mode > 3 arrives here directly, and that is not an error (trap 3). */

	if (p_ctrl->config.debug_mode == false)			/*@ @0x2334/0x2338 */
		return OPTIC_STATUS_OK;

	/*@ @0x22e4-0x22fc: the debug shadow. Indexed by config.debug's SCALAR
	   selector, never by mode. */
	sel = p_ctrl->config.debug.tia_gain_selector;
	(void) optic_tiagain_to_cfratio (
		(uint8_t) ((p_ctrl->config.fcsi.gvs >> ((4 * sel) & 31)) & 0xF),
		&(p_ctrl->dbg_coarse_fine_ratio_mpd) );

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-FIX(tx status power model) 7.5.1 optic_calc_mpd_tx_power — #599 (W772 item 1,
   DEVIATIONS §C `tx status power model`). The oracle's 7.5.1 form (@0x5c70, 328 B) divides the
   two mpd_actual readings (ctrl+0x5b4/0x5b6) by the digit codewords (ctrl+0x5b0/0x5b2). But the
   ONLY writer of the actuals, optic_calc_mpd_current_variation, has ZERO relocations naming it
   anywhere (ORACLE-DEAD, re-verified W772 §2), so the actuals are 0 for the life of the module
   and *power reads 0 on every unit — a VESTIGIAL field. Worse, on a dual-loop unit the codeword
   divisors are 0 until optic_mpd_init runs, so the oracle divides by zero once a second during
   that window (the r518 storm class).

   We REPLACE the 7.5.1 arithmetic with Nokia's model form (BGCB22 @0x5c90, re-derived W772 §2):
   it divides only by CONSTANTS (2, 1000) and agrees with ANI-G/DDM on the live unit's own logged
   inputs (+1.72 vs +1.75 dBm, W772 §2). The run-flag / target-mean arm (Nokia's other arm) is
   DECLINED (W772 §3: a consume-on-read shadow shared by >= 4 pollers) — only the model arm here.

   P = (uint16)(Ith < bias ? bias + (rnd(mod/2) & 0xffff) - Ith : rnd((bias+mod-Ith)/2)) bracket;
   raw = SE * bracket (0 when SE==0 or bracket==0); scaled = rnd(raw/1000); *power = scaled << 3.
   Computed ONLY while the predriver reads back enabled (W772 §131 risk mitigation): an off laser
   reads 0, as sfp_daemon's ddm_measure already does. bosa_tx_power_get (bosatpg) still calls this
   with the same signature, and bosa_tx_status_get now calls it too, so the two verbs AGREE.

   ⚠ The inputs are the SAME four the tx-status/tx-alarm verbs already read: bias/mod are actual
   currents (init=false, runtime path), Ith/SE from optic_bosa_ith_se_get. All arithmetic stays
   int32 and routes through optic_mult_i32/_div_round_i32/_shift_i32 (overflow/zero reporting
   preserved). optic_shift_i32(x,3) is a LEFT shift by 3 (W568). */
enum optic_errorcode optic_calc_mpd_tx_power ( struct optic_control *p_ctrl,
					       uint32_t *power )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_activation predriver;
	uint16_t bias = 0, mod = 0, ith = 0, se = 0;
	int32_t bracket, raw, scaled;

	*power = 0;

	/* model computed only while TX is enabled (mirrors optic_check_tx_alarm's gate) */
	if (optic_ll_fcsi_predriver_switch_get ( &predriver ) != OPTIC_STATUS_OK)
		return OPTIC_STATUS_OK;
	if (predriver != OPTIC_ENABLE)
		return OPTIC_STATUS_OK;

	(void) optic_mpd_bias_get ( p_ctrl, false, &bias );
	(void) optic_mpd_mod_get ( p_ctrl, false, &mod );
	optic_bosa_ith_se_get ( p_ctrl, &ith, &se );

	/*@ bracket -- Nokia's two arms (BGCB22 @0x5e70-0x5ec4) */
	if (ith < bias) {
		int32_t half = optic_div_round_i32 ( (int32_t) mod, 2, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		bracket = (int32_t) bias
			+ (int32_t) (uint16_t) half		/*@ andi 0xffff @0x5ea4 */
			- (int32_t) ith;
	} else {
		bracket = optic_div_round_i32 (
			(int32_t) bias + (int32_t) mod - (int32_t) ith, 2, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	/*@ raw = SE * bracket, 0 when either factor is 0 (BGCB22 @0x5ed4-0x5ef4) */
	if ((se != 0) && (bracket != 0)) {
		raw = optic_mult_i32 ( (int32_t) se, bracket, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	} else {
		raw = 0;
	}

	/*@ scale: rnd(raw/1000) then << 3 (BGCB22 @0x5f0c divisor 0x3e8, @0x5f38 shift 3) */
	scaled = optic_div_round_i32 ( raw, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (scaled != 0) {
		*power = (uint32_t) optic_shift_i32 ( scaled, 3, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	return ret;
}
/*@*
	Calculate a target level, applying the modulation-crosstalk correction and the gain scale.

	#FAITHFUL-PORT 7.5.1 `optic_calc_target` @0x56d8 (396 B), decoded in
	OPTIC_TARGET_LEVEL_CALC_ORACLE_SPEC_2026-08-11.md §3.  Field map from W62 (a FED
	reconcile against our own DWARF), every row re-verified here at struct_offset rc 0:

	  oracle           ours                                  our offset
	  ctrl+0x558  ->   calibrate.powerlevel                   0x748
	  ctrl+0x77c  ->   config.debug_mode                      0x9bc
	  ctrl+0x720  ->   config.debug.mpd_xt      (int16)       0x974
	  ctrl+0x708  ->   config.monitor.mpd_xt[pl]  (int16[3])  0x928
	  ctrl+0x70e  ->   config.monitor.imodref[pl] (int16[3])  0x92e
	  ctrl+0x5cc  ->   calibrate.p0_mpdxt_cal                 0x7b8

	⚠ THE ORACLE USES ONE POINTER FOR TWO ARRAYS.  It forms
	`row = ctrl + 0x708 + 2*pl` and reads `row[0]` and `row[3]`; that works only because
	`mpd_xt[3]` (0x708..0x70d) and `imodref[3]` (0x70e..0x713) are ADJACENT.  Ours are
	adjacent too (0x928 + 6 == 0x92e, verified), so indexing the two NAMED arrays is
	exactly equivalent and cannot silently walk from one into the other.

	⚠ FOUR THINGS A LITERAL TRANSCRIPTION GETS WRONG, all from the spec's own DATA:
	1. `optic_mpd_mod_get`'s RETURN IS DISCARDED (oracle 0x5744: no `beqz`/`bnez` on $2
	   before it is overwritten at 0x5758).  The spec flags the uninitialised-stack risk as
	   real and the behaviour as the oracle's; `mod` is seeded here so we do not inherit it.
	   ⚠ Ours takes an extra 4.5.0 `init` parameter (#182) -- pass **false**, the runtime
	   path, exactly as bosa_avg_current_limit does.
	2. `*out` IS WRITTEN BEFORE THE ERROR IS TESTED (oracle `sh $7,0x0($4)` @0x5810 sits in
	   the DELAY SLOT of `bnez $2,0x5844`, so it executes on BOTH sides).  A port that
	   stores only on success diverges.
	3. THE RANGE TEST IS UNSIGNED-WRAPPING, and that is what makes it a symmetric bound:
	   `(uint16_t)(r + 5355) < 10711` accepts exactly [-5355, +5355].  Both endpoints
	   checked in the spec: -5356 gives 0xFFFF (rejected), +5356 gives 10711 (rejected).
	   The identical triple appears in optic_calc_reference @0x59a0 -- a second witness.
	4. THE FAILURE LITERAL IS -1, NOT -5 and not -0xbc3/-0xbc4.  The spec grepped the span
	   for those and found zero hits.

	⛔ `optic_div_round_i32(p, 65536)` IS NOT `p >> 16`, and `(p, 2048)` is NOT `p >> 11`.
	Both divisors are powers of two so the substitution looks free, but `>>` rounds toward
	-inf on negatives while the helper rounds half-away-from-zero with the sign applied
	last -- AND the substitution deletes the -4701/-4702/-4703 reporting.
	⚠ The oracle reaches optic_mult_i32 through its shared body (anon@0x3ec8) rather than
	the named stub; per W53 a port calling the plain named helper is behaviourally
	identical, so do NOT reproduce the stub/body split.

	⬜ NO CALL SITE YET.  Its only oracle caller is optic_mpd_p_calibration (2x jal), which
	is the next patch in this chain.  Declared in the header (not static) so GCC cannot
	drop it in the meantime.

	\param p_ctrl         Pointer to the optic control structure
	\param base           the un-corrected target level
	\param apply_mod_corr apply the modulation-crosstalk correction (a 0/1 flag)
	\param scale          gain scale, Q11
	\param out            the calculated target level
	\return
	- OPTIC_STATUS_OK if the result is within +-5355
	- OPTIC_STATUS_ERR (-1) if it is not
	- a checked-arithmetic error otherwise
*/
enum optic_errorcode optic_calc_target ( struct optic_control *p_ctrl,
					 const int16_t base,
					 const uint32_t apply_mod_corr,
					 const int16_t scale,
					 int16_t *out )
{
	enum optic_errorcode err = OPTIC_STATUS_OK;
	struct optic_config *cfg = &(p_ctrl->config);
	uint32_t pl = p_ctrl->calibrate.powerlevel;
	int16_t coef;
	int32_t v, p, r;

	/*@ oracle 0x5710 (DELAY SLOT) vs 0x5720: the debug path takes the SCALAR, the
	   normal path the powerlevel-indexed cell. */
	if (cfg->debug_mode)
		coef = cfg->debug.mpd_xt;
	else
		coef = cfg->monitor.mpd_xt[pl];

	v = base;

	/*@ oracle 0x5728 / 0x5730 -- BOTH must hold. */
	if ((p_ctrl->calibrate.p0_mpdxt_cal != 0) && (apply_mod_corr != 0)) {
		/*@ #FAITHFUL-DEVIATION(calc target mod seed) — DEVIATIONS A66 (999zzzzzzzzzzl991, W601
		   §19): 7.5.1 reads sp+0x14 (`lhu` @0x574c) whether or not optic_mpd_mod_get stored it. */
		uint16_t mod = 0;
		int32_t d;

		/* return DISCARDED by 7.5.1 -- see note 1 above. */
		(void) optic_mpd_mod_get ( p_ctrl, false, &mod );

		/*@ ⚠ the reference cell is read INDEXED on both paths, even in debug
		   mode: the oracle has no `0x726' twin for it (spec §3, grepped). */
		d = (int32_t) mod - (int32_t) cfg->monitor.imodref[pl];

		if ((coef == 0) || (d == 0)) {
			p = 0;
		} else {
			p = optic_mult_i32 ( coef, d, &err );
			if (err != OPTIC_STATUS_OK)
				return err;
		}

		v = base + optic_div_round_i32 ( p, 65536, &err );
		if (err != OPTIC_STATUS_OK)
			return err;
	}

	if ((v == 0) || (scale == 0)) {
		p = 0;
	} else {
		p = optic_mult_i32 ( v, scale, &err );
		if (err != OPTIC_STATUS_OK)
			return err;
	}

	r = optic_div_round_i32 ( p, 2048, &err );

	/* UNCONDITIONAL -- see note 2 above. */
	*out = (int16_t) r;

	if (err != OPTIC_STATUS_OK)
		return err;

	/* unsigned-wrapping symmetric bound, exactly [-5355, +5355] -- note 3. */
	if ((uint16_t) ((int16_t) r + 5355) < 10711)
		return OPTIC_STATUS_OK;

	/*@ ⚠ LEVEL 2 IS *ERR*, NOT WRN.  enum optic_debug_levels is
	   MSG=0, WRN=1, ERR=2, OFF=3 (drv_optic_debug.h), so the oracle's
	   optic_debug_print(2, ...) @0x5828 is OPTIC_DEBUG_ERR.  Getting this wrong
	   would also change VISIBILITY, not just faithfulness. */
	OPTIC_DEBUG_ERR("%s: calculated target value too high! (%d)",
			"optic_calc_target", (int16_t) r);

	return OPTIC_STATUS_ERR;
}

/*! @} */

/*! @} */
