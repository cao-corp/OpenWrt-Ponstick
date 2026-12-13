/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_resource_gpe.h"
#include "drv_onu_ll_tod.h"

/*@ #FAITHFUL-PORT (patch 999l, #153): the three GTC helpers tod_reload_update calls.
   Declared here rather than by including drv_onu_ll_gtc.h, which is how this tree already
   handles a cross-layer call (see the mod_optic import block at the top of
   drv_onu_ll_gtc.c). The GTC *register* map needs no import: drv_onu_register.h, already
   included above, pulls in drv_onu_reg_gtc.h and declares `extern struct onu_reg_gtc *gtc`. */
uint32_t gtc_preassigned_delay_get(void);
uint32_t gtc_onu_resp_time_ds_bit_get(void);
int gtc_pma_dsdly_get(void);

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_TOD_INTERNAL GPE - TOD Interface
   @{
*/

void tod_init(const uint16_t intdel, const uint16_t pw)
{
	uint32_t reg = 0;

	set_val(reg, intdel, TOD_CFG_INTDEL_MASK, TOD_CFG_INTDEL_OFFSET);
	set_val(reg, pw, TOD_CFG_PW_MASK, TOD_CFG_PW_OFFSET);

	tod_w32(reg, cfg);

	/* Enable delayed PPS interrupt */
	tod_interrupt_enable_set(TOD_IRNEN_PPS | TOD_IRNEN_PPSDEL,
				 TOD_IRNEN_PPSDEL);

	/*@ #FAITHFUL-999zzzzk9 (W261, task #351(c)).  THE `onu_asc1_init()' CALL THAT USED TO
	   CLOSE THIS FUNCTION IS DELETED: it is a 4.5.0 edge the oracle does not have.
	   ORACLE tod_init @0x672b0, 60 B, callee set {onu_register_write, tod_interrupt_
	   enable_set} (./re_callees.py --ko port_scoping/oracle_751/ko/mod_onu.ko tod_init) --
	   NO ASC init of any kind.  7.5.1 initialises the ASC from gpe_tod_pin_cfg_set, the
	   only two callers of its onu_asc_init, i.e. when a ToD pin mode is SELECTED, not
	   unconditionally at tod_init.  Ours was inert anyway (the header stub returned 0 and
	   GCC folded the branch away, which is why our tod_init's callee set never showed it),
	   so this removes a landmine rather than a behaviour: see drv_onu_ll_tod_asc.c. */
}

void tod_frm_enable(const bool enable)
{
	tod_w32_mask(TOD_CFG_FRM_EN, enable ? TOD_CFG_FRM_EN : 0, cfg);
}

void tod_sfcc_set(const uint32_t val)
{
	tod_w32(val, sfcc);
}

uint32_t tod_sfcc_get(void)
{
	return tod_r32(sfcc);
}

void tod_rlds_set(const uint32_t val)
{
	tod_w32(val, rlds);
}

uint32_t tod_rlds_get(void)
{
	return tod_r32(rlds);
}

void tod_rldns_set(const uint16_t high, const uint16_t low)
{
	tod_w32((((uint32_t)high << TOD_RLDNS_RLDNSHI_OFFSET) | (uint32_t)low),
		rldns);
}

uint32_t tod_rldns_get(void)
{
	return tod_r32(rldns);
}

/*@* #FAITHFUL-PORT tod_tcns_get — oracle @0x66d40, 16 B (W106 §2, checklist item 2).
 *  #FAITHFUL-PORT tod_tcs_get  — oracle @0x66d30, 16 B (W106 §2, checklist item 1).
 *
 * ⭐ WHY THESE TWO EXIST AT ALL: they were two of the six registers `reg_effect --diff --union`
 * found that 7.5.1 reads and our port read NOWHERE — tod+0x20 (tcns) and tod+0x24 (tcs).
 *
 * Each oracle body is FOUR instructions: load the `tod` base, tail-`j` onu_register_read with the
 * offset added in the jump's DELAY SLOT. So:
 *   - ZERO arguments.
 *   - the value comes back through the RETURN VALUE, not an out-pointer (W106 measured zero
 *     stores in either 16-byte span, and asked the question explicitly because an out-pointer is
 *     the other plausible shape).
 *   - one 32-bit read and nothing else: no lock, no mask, no re-read, no capture trigger, and
 *     NO ERROR RETURN is even possible.
 *
 * ⛔ DO NOT ADD A CAPTURE TRIGGER, A DOUBLE READ, OR A LATCH DANCE. W106 gives a SPLIT verdict on
 * latching and refused to guess the half it could not settle: tod+0x30 (wcns) is provably
 * free-running and non-destructive, but **tod+0x20 and tod+0x24 are UNKNOWN** — zero in-module
 * readers and zero capture-trigger writes anywhere in the oracle, so the binary cannot say whether
 * they latch or clear on read. Its instruction to a porter is exactly this: emit one bare read and
 * add nothing. Adding a speculative trigger would be inventing hardware behaviour.
 *
 * ⚠ THEY HAVE NO CALLER, AND THAT IS THE ORACLE'S SHAPE TOO — they are `EXPORT_SYMBOL`s
 * (`__ksymtab+0x138`/`+0x140`, the last two of 41) with NO consumer in ANY of the five stock
 * modules. That is a class `re_callees --callers` structurally cannot see, which is why it reports
 * them as 0-caller. Exporting them is what makes ours match: it is also what stops GCC discarding
 * a non-static function nothing references.
 */
uint32_t tod_tcns_get(void)
{
	return tod_r32(tcns);			/*@ tod+0x20 */
}

uint32_t tod_tcs_get(void)
{
	return tod_r32(tcs);			/*@ tod+0x24 */
}

/*@ #FAITHFUL-PORT (task #68, patch 920): oracle tod_hilo2nsec@0x66d50 (108 B).
   Personally disassembled; every constant below is derived from the instruction
   stream, then cross-checked THREE independent ways (see below).

   The oracle body, annotated:
       66d50  andi  $5,$5,0xffff            ; lo &= 0xffff
       66d54..66d70  sll/subu/addu chain    ; lo *= 125 -> *625 -> *3125
       66d78  sll   $5,$5,0x5               ; lo *= 32     => lo *= 100000
       66d74/66d7c  lui 0x86d9 / addiu 0x545 ; M = 0x86D90545
       66d80  multu $5,$2                   ; 64-bit product
       66d84..66da8  the SAME x100000 chain on $4 (hi), result in $2
       66dac  mfhi  $5                      ; high word of the product
       66db0  srl   $5,$5,0xe               ; >> 14   => total shift 32+14 = 46
       66db8  addu  $2,$5,$2                ; return lo_part + hi_part

   ⭐ THE MAGIC MULTIPLY IS EXACT, NOT APPROXIMATE:
       0x86D90545 = 2,262,369,605 = ceil(2^46 / 31104)
   so `(x * M) >> 46` is textbook unsigned magic division by 31104. Hence the
   whole function is, in closed form:

       tod_hilo2nsec(hi, lo) = (hi & 0xffff) * 100000
                             + ((lo & 0xffff) * 100000) / 31104

   ⭐ WHY 31104 AND 100000 ARE THE RIGHT NUMBERS — three agreeing sources, which is
   what makes this a derivation rather than a guess:
     (1) PHYSICS: 100000 ns at the GPON line rate of 2.48832 Gbit/s is exactly
         248832 bits = 31104 bytes, so `lo` counts BYTE-TIMES and one byte-time is
         8 / 2.48832e9 s = 3.21502057613 ns = 100000/31104. `hi` is in 100 us units.
     (2) OUR OWN 4.5.0 HEADER, written independently of this decode, already carries
         both constants with exactly these values and meanings:
             TOD_RLDNS_LO_FREQ       31104   (drv_onu_ll_tod.h:26)
             TOD_RLDNS_LO_FREQ_SCALE 100000  (drv_onu_ll_tod.h:27)
             TOD_RLDNS_HI_STEP       100000  (drv_onu_ll_tod.h:28)
             TOD_GTC_DS_DEL_DIV      248832  (drv_onu_ll_tod.h:35) <- the line rate
     (3) FIELD WIDTHS: the 15-bit RLDNSLO field (max 32767) comfortably holds 31104
         and nothing larger, which is only consistent with (1).
   The named constants are therefore used below rather than bare literals: they are
   the oracle's values, verified, and already defined in this very header.

   ⚠ THE 0xffff MASK IS THE ORACLE'S, AND IS DELIBERATELY REPRODUCED even though
   both hardware fields are NARROWER (RLDNSHI 14 bits, RLDNSLO 15 bits). It is a
   no-op for any value that came out of tod_reload_hw_get, which already extracted
   14/15 bits; keeping it means a caller passing a wider value behaves exactly as
   stock does instead of diverging.
   ⚠ NO OVERFLOW for real inputs: 32767 * 100000 = 3,276,700,000 < 2^32. The oracle
   truncates to 32 bits at the same point (it is a 32-bit `sll`), so C `uint32_t`
   arithmetic reproduces its behaviour bit-for-bit, including at the edges.
   ⚠ TRUNCATING division, not rounding. The forward direction (tod_reload_get,
   below) uses onu_round_div; this reverse direction does NOT. That asymmetry is
   the oracle's, and a round-trip therefore loses sub-byte-time precision on stock
   exactly as it does here. Do not "fix" it into a round. */
uint32_t tod_hilo2nsec(const uint32_t hi, const uint32_t lo)
{
	return (hi & 0xffff) * TOD_RLDNS_HI_STEP
	     + ((lo & 0xffff) * TOD_RLDNS_LO_FREQ_SCALE) / TOD_RLDNS_LO_FREQ;
}

void tod_reload_get(const uint32_t sec, const uint32_t nsec,
		    const struct tod_corr *corr, struct tod_reload *rld)
{
	uint32_t sec_val, nsec_val = nsec, nsec_l_val, nsec_h_val, nsec_corr;

	nsec_corr = onu_round_div((uint32_t)((31 - corr->gtc_ds_delay) *
							  TOD_GTC_DS_DEL_SCALE),
				   TOD_GTC_DS_DEL_DIV);

	nsec_val += nsec_corr;

	sec_val   = sec + nsec_val/TOD_NSEC;
	nsec_val %= TOD_NSEC;

	nsec_h_val = nsec_val / TOD_RLDNS_HI_STEP;
	nsec_l_val = nsec_val % TOD_RLDNS_HI_STEP;

	nsec_l_val = onu_round_div((uint32_t)(nsec_l_val * TOD_RLDNS_LO_FREQ),
				   TOD_RLDNS_LO_FREQ_SCALE);

	rld->sec	= sec_val;
	rld->nsec_high	= nsec_h_val;
	rld->nsec_low	= nsec_l_val;
}

/*@ ===== #FAITHFUL-PORT (task #68, patch 920): the oracle's TOD read-back layer =====

   ⚠⚠ NAME COLLISION, READ THIS FIRST. The oracle has a function literally named
   `tod_reload_get` (@0x6719c, 172 B) and it is NOT the function of that name
   directly above. They are near-opposites:

       ours   tod_reload_get(sec, nsec, corr, rld)  4 args, PURE COMPUTATION,
              touches no register: encodes a time value INTO reload fields.
       oracle tod_reload_get(rld)                   1 arg, READS THE HARDWARE
              (tod+0x10/0x14/0x18) and decodes it OUT into a struct.

   The 4.5.0 name was already taken by the inverse direction, so the oracle's
   version is transcribed here as `tod_reload_hw_get`. The `_hw_` is load-bearing:
   it is the only thing stopping a future reader from "reusing" one for the other.
   (The compiler would catch the 4-vs-1 arity today, but it would not catch someone
   deleting one as a duplicate of the other.)
   ⬜ The oracle's counterpart of OUR computation-direction function lives inside
   `tod_reload_update` (@0x66e3c, 864 B).  ⚠ This used to read "which we do not have";
   ✅ CORRECTED 2026-09-02: it IS ported (816 B, 3 callers — fsm_o5_rng_adj, fsm_o5_rng_time_handle, gpe_tod_sync_set).  See the shadow note
   below and task #118. */


/*@ #FAITHFUL-999zzzzk7 (task #348): the oracle's global_onu_locks SLOT 5 (+0x78), 6 sites, all three of
   them in this file -- tod_sync_get, tod_reload_update, tod_reload_get.  Our port had no object
   for this slot at ALL, which is why every one of the six sites was missing; 999zzzzk0 adds
   `tod_lock' in drv_onu_linux.c, uninitialised, like every other global slot (the oracle calls
   onu_spin_lock_init on exactly two objects and neither is a global slot -- W238 §1).
   ⚠ W244 §2.2 lists only slots 9 and 11 as having no counterpart object; slot 5 is a THIRD, and
   this file is where it lives.  Mode 1 acquires nothing (7.5.1 @0x4cc8c), so nothing below
   changes what runs. */
extern onu_lock_t tod_lock;			/*@ oracle global_onu_locks+0x78 */

/*@* Read the TOD reload registers.

    #FAITHFUL-PORT: oracle tod_reload_get@0x6719c (172 B). Fills a 12-byte struct:
        rld+0x00 (u32) = register tod+0x14 (rlds)   -> sec
        rld+0x04 (u16) = bits 16..29 of tod+0x10    -> nsec_high  (ext $2,$19,0x10,0xe)
        rld+0x06 (u16) = bits  0..14 of tod+0x10    -> nsec_low   (andi $19,0x7fff)
        rld+0x08 (u32) = register tod+0x18 (sfcc)   -> sfcc
    Register offsets confirmed against our own map: drv_onu_reg_tod.h gives
    rldns=0x10, rlds=0x14, sfcc=0x18 — so the oracle's three raw reads are exactly
    our tod_rldns_get() / tod_rlds_get() / tod_sfcc_get().

    ⚠ THE READ ORDER IS THE ORACLE'S AND IS PRESERVED: rldns, then rlds, then sfcc
    (jal sites @0x671d8, @0x671e8, @0x67208). None of these three is documented
    clear-on-read, so the order should not matter — but "should not" is not a reason
    to reorder a hardware access sequence, and keeping it costs nothing.

    #FAITHFUL-999zzzzk7 (task #348): THE LOCK IS TAKEN NOW, AND THE PARAGRAPH THAT USED TO SIT HERE
    IS RETIRED.  It read "NO LOCK IS TAKEN, and that IS the faithful choice … OUR
    onu_spin_lock_get(id, flags) is a real spin_lock_irqsave with a different signature, so
    calling it would be STRICTLY STRONGER than stock".  Its premise was true when written and
    stopped being true at 999zzzzi0/999zzzzi1: our primitive now takes the oracle's MODE, and at
    ONU_LOCK_MODE_NONE (the oracle's 1, which is what all six slot-5 sites pass) it disables
    nothing and acquires nothing — it stamps CP0-Count into the profiler slot and returns 0.
    So the call is transcribable verbatim and its absence was a call-graph gap, not a safety
    margin.  ORACLE tod_reload_get @0x6719c: get @0x671cc, release @0x67224, a3 "tod_reload_get"
    (.rodata+0x1e210) — passed as an explicit literal because OUR symbol is tod_reload_hw_get
    (our `tod_reload_get' is a different, 4-argument pure-computation helper, as the note above
    this function already says). */
void tod_reload_hw_get(struct tod_reload_hw *rld)
{
	uint32_t rldns;
	unsigned long flags = 0;

	onu_spin_lock_get(&tod_lock, ONU_LOCK_MODE_NONE, &flags);
	rldns		= tod_rldns_get();	/*@ oracle @0x671d8: tod+0x10 read FIRST */
	rld->sec	= tod_rlds_get();	/*@ oracle @0x671e8 -> sw rld+0x00 @0x671f0 */
	/*@ oracle @0x671f8 ext $2,$19,0x10,0xe = bits 16..29 -> sh rld+0x04 @0x6720c */
	rld->nsec_high	= (rldns & TOD_RLDNS_RLDNSHI_MASK) >> TOD_RLDNS_RLDNSHI_OFFSET;
	/*@ oracle @0x671fc andi $19,0x7fff = bits 0..14 -> sh rld+0x06 @0x67200 */
	rld->nsec_low	= (rldns & TOD_RLDNS_RLDNSLO_MASK) >> TOD_RLDNS_RLDNSLO_OFFSET;
	rld->sfcc	= tod_sfcc_get();	/*@ oracle @0x67208 -> sw rld+0x08 @0x67218 */
	(onu_spin_lock_release)(&tod_lock, ONU_LOCK_MODE_NONE, flags,
				"tod_reload_get");
}

/*@* The TOD sync shadow: what was last handed to gpe_tod_sync_set.

    #FAITHFUL-PORT: oracle .bss+0x2CEE0, 16 bytes, reached as `lui 0x3` +
    `-0x3120(reg)` with .bss HI16/LO16 relocations.

    ⭐ ITS SIZE IS ITSELF EVIDENCE THE DECODE IS RIGHT. The wire struct
    (struct gpe_tod_sync) has FIVE u32 fields = 20 bytes, but this shadow is only
    FOUR words = 16. The missing one is tod_extended_seconds, and both oracle
    getters hardcode that field to 0 rather than reading it from anywhere
    (swl/swr $zero at 0x24c44 and 0x24cb0). A 16-byte shadow is consistent with
    exactly one reading of the code, which is the one transcribed here.

    ✅ THE PRODUCER NOW EXISTS (patch 999l, #153). Until then this shadow was
    deliberately write-free, and the old comment here said so; tod_reload_update
    below is the writer, exactly as in the oracle. The access set was enumerated
    EXHAUSTIVELY rather than spot-checked — every instruction in the whole module
    carrying a .bss LO16 relocation with operand -0x3120, which is 4 sites total,
    and ALL FOUR are now ported:
        tod_sync_get       @0x66dec, @0x66df4   (reads)
        tod_reload_update  @0x66e80, @0x67140   (read-as-source, and the memmove writer)
    So "these are all of them" is a complete claim about every addressing form, not
    an absence of evidence.
    ⚠ CONSEQUENCE FOR TOOLING, NOW INVERTED: while there was no writer the compiler
    could prove this object constant and place it in .rodata, and task #137's
    detector was told to expect exactly that. With the producer landed it must be
    in .bss again — so a .rodata placement here is now a REAL finding (it would
    mean the memmove below was optimised away), not a ledgered exemption. */
static struct tod_sync_shadow tod_sync_state;

/*@* Read back the TOD sync shadow.

    #FAITHFUL-PORT: oracle tod_sync_get@0x66dbc (128 B). A straight 16-byte copy of
    the static above into the caller's struct (oracle stores at 0x66dfc/0x66e0c/
    0x66e18/0x66e1c; the four stores are independent so their order carries no
    meaning).

    #FAITHFUL-999zzzzk7 (task #348): the lock is taken, for the reason spelled out on
    tod_reload_hw_get above (this paragraph used to say "Same no-lock reasoning … the oracle's
    lock call is the type-1 no-op" — true about the oracle, no longer a reason to omit the call).
    ORACLE tod_sync_get @0x66dbc: get @0x66de0, release @0x66e20, a3 "tod_sync_get"
    (.rodata+0x1e234) = __func__ here, so no explicit literal is needed.

    ⚠ The oracle leaves $2 holding the last word it loaded rather than setting a
    return value, and BOTH its callers ignore the result, so this is void. */
void tod_sync_get(struct tod_sync_shadow *out)
{
	unsigned long flags = 0;

	onu_spin_lock_get(&tod_lock, ONU_LOCK_MODE_NONE, &flags);
	*out = tod_sync_state;
	onu_spin_lock_release(&tod_lock, ONU_LOCK_MODE_NONE, flags);
}

/*@ ===== #FAITHFUL-PORT (patch 999l, #153): ORACLE tod_reload_update @0x66E3C, 864 B =====

   The last missing piece of the equalisation-delay -> Time-of-Day chain, and the reason
   PLOAM 0x17 Ranging_Adjustment could not be ported (see fsm_o5_rng_adj in drv_onu_ploam.c).
   Three oracle call sites, all now wired: gpe_tod_sync_set @0x27D08, the O5 Ranging_Time
   handler @0x688D0, and the O5 Ranging_Adjustment handler @0x695CC. That set is complete —
   it is every R_MIPS_26 relocation in the module naming this symbol.

   \param src            MAY BE NULL. NULL selects the module-private shadow above as the
                         SOURCE of the four values (oracle @0x66E74 `bnez $4`); non-NULL is
                         also copied INTO the shadow on the way out (@0x67148 memmove, len
                         0x10 — which is what proves the shadow is 16 bytes and not 20).
   \param eqd_us_bits    Equalisation delay in UPSTREAM bits.
   \return 0  registers programmed
   \return 1  "Skip ToD reload" — the computed second count came out negative (@0x67084).
              THERE IS NO ERROR RETURN. Absence proven by scanning the whole 0x66E3C-0x67198
              span for `addiu $2,$zero,-` / `addiu $18,$zero,-`: zero hits. Do not invent a
              -5 path here to look consistent with the ABI layer; the oracle has none.

   THE ARITHMETIC, taken from the instruction stream and cross-checked against the oracle's
   OWN debug strings, which name every intermediate (.rodata.str1.4+0x173E4 onward):

     SUM_ps       = ((u64)eqd_us_bits + (u64)(pre << 8)) * 2 + resp        @0x66EB8-0x66EDC
     dlt_ds_bits  = SUM_ps * 500065 / 1000000                             @0x66F08-0x66F2C
     dlt_ds_bits2 = dlt_ds_bits - 2 * gtc_pma_dsdly_get()   (sign-extended) @0x66F58-0x66F6C
     dlt_ds_bits3 = dlt_ds_bits2 + ((DSDELSTAT & 0x1F) - 32)              @0x66F9C-0x66FA0
     dlt_ns       = dlt_ds_bits3 * 100000 / 248832
                    + tod_offset_pico_seconds / 1000
                    - 19711                                              @0x66FCC-0x67018

   TRAP -- A DELAY SLOT THAT SWAPS TWO INPUTS OF THE WHOLE FORMULA. `move $22,$2` @0x66EB0 is
   the delay slot of `jal gtc_onu_resp_time_ds_bit_get` @0x66EAC, so $22 holds
   gtc_preassigned_delay_get()'s result, NOT the response time; the response time lands in $3
   at @0x66EB4. Reading these in address order swaps `pre` and `resp` and the formula is then
   wrong in both terms at once.

   ⬜ STILL UNDETERMINED, and deliberately not papered over. Both constants are byte-verified
   and neither is traceable to any other site in either module:
     - 500065 (`lui $2,0x7` + `ori $2,$2,0xa161` = 0x0007A161, read from the raw encodings
       3c020007/3442a161 after two agents disagreed about its value). It is 1/2 trimmed by
       ~130 ppm, so it reads like a clock-ratio correction, but nothing in the binary says so.
     - the -19711 ns bias (`addiu $18,$18,-0x4cff` @0x67014).
     - whether `RTIME_3 << 5` can overflow unmasked inside gtc_onu_resp_time_ds_bit_get.
   Ported verbatim because the oracle is truth; flagged because "it is 0.5-ish" is not a
   derivation.

   LOCKING: the oracle brackets this body with onu_spin_lock_get(&global_onu_locks+0x78, 1,
   &hold) (@0x66e84-0x66e90) / onu_spin_lock_release, and mode 1 acquires NO mutual exclusion:
   it only reads CP0-Count to measure hold time. Ours takes the same mode on the same slot
   (tod_lock, ONU_LOCK_MODE_NONE, 999zzzzk7 — see the note in the body).
   ⚠ THE REGISTER WRITE ORDER IS THE ORACLE'S: RLDNS (tod+0x10) @0x6710C, then RLDS
   (tod+0x14) @0x67120, then SFCC (tod+0x18) @0x67130, all after tod_frm_enable(false)
   @0x670F4. Note this is NOT the order gpe_tod_sync_set used to write them in (it did SFCC
   first); the oracle's order is preserved because reordering a hardware sequence needs a
   reason and "it looks tidier" is not one. */
#define TOD_DLT_PS_NUM		(500065UL)	/*@ @0x66F08, origin UNDETERMINED */
#define TOD_DLT_PS_DEN		(1000000UL)	/*@ @0x66F14, == TOD_USEC */
#define TOD_DLT_NS_BIAS		(19711L)	/*@ @0x67014, origin UNDETERMINED */
#define TOD_PICO_PER_NANO	(1000L)		/*@ @0x66FEC signed magic 0x10624DD3 >> 6 */

int tod_reload_update(const struct tod_sync_shadow *src, const uint32_t eqd_us_bits)
{
	struct tod_sync_shadow s;
	uint32_t pre, resp, psdel, nsec_h, nsec_l;
	uint64_t sum_ps;
	int64_t dlt;
	int32_t dlt_ns, nsec_val, sec_val, q, rem;
	int ret = 0;
	unsigned long flags = 0;

	/*@ oracle @0x66E74: a NULL source means "reuse the last values" */
	s = src ? *src : tod_sync_state;

	/*@ #FAITHFUL-999zzzzk7 (task #348): ORACLE get @0x66e90 -- AFTER the shadow read @0x66e80 and
	   BEFORE gtc_preassigned_delay_get @0x66EA4, which is exactly this position -- and a single
	   release @0x67160, a3 "tod_reload_update" (.rodata+0x1e220) = __func__.  One release for
	   one exit on both sides. */
	onu_spin_lock_get(&tod_lock, ONU_LOCK_MODE_NONE, &flags);
	pre  = gtc_preassigned_delay_get();		/*@ oracle @0x66EA4 -> $22 (delay slot) */
	resp = gtc_onu_resp_time_ds_bit_get();		/*@ oracle @0x66EAC -> $3  */

	sum_ps = ((uint64_t)eqd_us_bits + (uint64_t)(pre << 8)) * 2 + resp;
	ONU_DEBUG_WRN("eqd_us_bits %llu, resp_ds_bits %llu, SUM_ps(%llu)",
		      (unsigned long long)eqd_us_bits,
		      (unsigned long long)resp,
		      (unsigned long long)sum_ps);

	dlt = onu_i64div((int64_t)(sum_ps * TOD_DLT_PS_NUM), TOD_DLT_PS_DEN);
	ONU_DEBUG_WRN("dlt_ds_bits %lld", (long long)dlt);

	/*@ oracle @0x66F50-@0x66F6C: subtract twice the PMA downstream delay, SIGN-EXTENDED
	   (`sra $2,$2,0x1f` @0x66F60) -- gtc_pma_dsdly_get legitimately returns -4. */
	dlt -= 2 * (int64_t)gtc_pma_dsdly_get();
	ONU_DEBUG_WRN("dlt_ds_bits2 %lld", (long long)dlt);

	/*@ oracle @0x66F8C-@0x66FA0: + ((gtc+0x004 & 0x1f) - 32), i.e. always in [-32,-1] */
	psdel = gtc_r32(downstr_gtc_dsdelstat) & GTC_DSDELSTAT_PSDEL_MASK;
	dlt += (int32_t)psdel - 32;
	ONU_DEBUG_WRN("dlt_ds_bits3 %lld", (long long)dlt);

	/*@ oracle @0x66FCC-@0x66FE8: downstream bits -> ns, then @0x66FEC-@0x67018 the
	   picosecond offset and the fixed bias, both folded in 32-BIT (`$18 = $3 + $18`
	   @0x67018 uses only the LOW word of the quotient). */
	dlt = onu_i64div(dlt * TOD_GTC_DS_DEL_SCALE, TOD_GTC_DS_DEL_DIV);
	dlt_ns = (int32_t)dlt
	       + s.tod_offset_pico_seconds / TOD_PICO_PER_NANO
	       - TOD_DLT_NS_BIAS;
	ONU_DEBUG_WRN("dlt_ns %d (after adding offset)", dlt_ns);

	/*@ oracle @0x67028-@0x67060. SIGNED division by 1e9 with the negative-remainder
	   correction; `addu $19,$19,$2` @0x67058 sits in the DELAY SLOT of `bgez $7`, so the
	   seconds carry is applied UNCONDITIONALLY and only the -1 fixup is conditional. */
	nsec_val = (int32_t)s.tod_nano_seconds - dlt_ns;
	q        = nsec_val / (int32_t)TOD_NSEC;
	rem      = nsec_val - q * (int32_t)TOD_NSEC;
	sec_val  = (int32_t)s.tod_seconds + q;
	if (rem < 0) {
		sec_val -= 1;
		rem += (int32_t)TOD_NSEC;
	}

	if (sec_val < 0) {
		/*@ oracle @0x67064 `bgez $19` -> @0x67078. ⚠ THE SECOND ARGUMENT IS NOT SET
		   BY THIS BLOCK: $7 already holds the remainder, so the oracle passes it
		   without a `move`. A reader counting explicit argument setups sees one
		   argument for a two-%d format and concludes the print is malformed. */
		ONU_DEBUG_WRN("Skip ToD reload, sec=%d, nsec=%d", sec_val, rem);
		ret = 1;				/*@ oracle @0x67084 */
	} else {
		/*@ oracle @0x67068-@0x670EC: the same ns -> (hi, lo) split our 4.5.0
		   tod_reload_get() does, constant for constant. */
		nsec_h = (uint32_t)rem / TOD_RLDNS_HI_STEP;
		nsec_l = onu_round_div(((uint32_t)rem % TOD_RLDNS_HI_STEP)
						* TOD_RLDNS_LO_FREQ,
				       TOD_RLDNS_LO_FREQ_SCALE);

		tod_frm_enable(false);			/*@ oracle @0x670F4 */
		tod_rldns_set((uint16_t)nsec_h, (uint16_t)nsec_l);	/*@ @0x6710C */
		tod_rlds_set((uint32_t)sec_val);			/*@ @0x67120 */
		tod_sfcc_set(s.multiframe_count);			/*@ @0x67130 */
	}

	/*@ oracle @0x67138: the shadow is refreshed on BOTH exits, skip-reload included. */
	if (src)
		memmove(&tod_sync_state, src, sizeof(tod_sync_state));

	onu_spin_lock_release(&tod_lock, ONU_LOCK_MODE_NONE, flags);	/*@ oracle @0x67160 */
	return ret;
}

/*@ ===== #FAITHFUL-PORT: the four ToD conversion leaves =====
   Oracle addresses and semantics from a4_specs/W106 §3/§4/§5 (full decodes) and §15 (the compact
   spec list), with W112 §4 confirming every call site and argument. Each is called exactly once,
   from the ToD/NMEA thread. */

/*@* #FAITHFUL-PORT: oracle `tod_tai_get` @0x672ec, 52 B, 13 instructions.
    ⚠ IT STORES **AND** RETURNS. Both are used: the thread passes `&tai` and ignores the return,
    but `gpe_tod_get` uses the returned value, so dropping either half diverges one caller.
    ⚠ NO NULL CHECK — the oracle has none and adding one would change the fault behaviour.
    ⚠ ONE register, ONE read, so there is NO roll-over or re-read handling of any kind; W106 §3.2
    REFUTED the idea that a seconds/nanoseconds pair is combined here (that lives in
    `tod_reload_get` + `tod_hilo2nsec`). ⭐ It reads `ppssec` (tod+0x40) — the SAME register as
    `tod_pps_get` above; do not invent a second offset. */
uint32_t tod_tai_get(uint32_t *out)
{
	const uint32_t v = tod_r32(ppssec);

	*out = v;
	return v;
}

/*@* #FAITHFUL-PORT: oracle `tod_tai2gps` @0x67320, 128 B, 32 instructions.
    GPS epoch conversion. ⚠ THE THRESHOLD AND THE SUBTRAHEND DIFFER BY ONE (315964782 vs
    315964781) and that is the oracle's own arithmetic — keep both literals. Unsigned compare.
    ⚠ ALL FOUR WORDS ARE ALWAYS STORED and `out[3]` is the LAST store on both paths, which is why
    it is hoisted out of the branch here rather than duplicated. No return value, no error code. */
void tod_tai2gps(const uint32_t *tai, uint32_t out[4])
{
	const uint32_t t = *tai;
	uint32_t rem = 0;

	if (t < 315964782u) {
		out[0] = 0;
		out[1] = 0;
		out[2] = 0;
	} else {
		const uint32_t n = t - 315964781u;
		const uint32_t w = n / 604800u;

		out[0] = n;
		out[1] = w;
		out[2] = w & 0x3ffu;
		rem = n % 604800u;
	}
	out[3] = rem;
}

/*@* #FAITHFUL-PORT: oracle `tod_tai2nmea` @0x673a0, 220 B, 55 instructions.

    ⚠ NO VALIDATION AND NO ERROR CODE (W106's own epilogue census: the single `jr $ra` returns
    snprintf's count). In particular **there is NO bounds check on `format`** — the oracle indexes
    both tables with it unchecked, and adding a check would diverge. The ioctl that sets it is the
    place a bound belongs.
    ⚠ THE CHECKSUM LOOP STARTS AT i = 1, skipping the leading '$' — that is the NMEA rule and the
    oracle encodes it, so an off-by-one here silently produces sentences a GPS parser rejects.
    ⚠ KEEP THE TWO MAGIC SIZES: 40 for the sentence and `39 - len` for the checksum tail. They are
    what stop the second snprintf running past the 40-byte buffer.
    ⚠ `time_offset` is SIGNED and SUBTRACTED, via an explicit `(int32_t)` cast — W106 records the
    oracle's own sign handling here. */
int tod_tai2nmea(const uint32_t *tai, struct onu_tod_nmea_ctx *ctx)
{
	static const char * const fmt[2] = {
		"$GPZDA,%02d%02d%02d.00,%02d,%02d,%04d,00,00*",
		"$GPZDG,%02d%02d%02d.0,%02d,%02d,%04d,00.00,2*"
	};
	static const uint8_t len_tbl[2] = { 33, 34 };
	struct onu_tm tm;
	uint32_t i, len;
	uint8_t csum = 0;

	onu_time_to_tm(*tai - (uint32_t)(int32_t)ctx->time_offset, 0, &tm);

	/*@ ⚠⚠ NO +1 ON THE MONTH AND NO +1900 ON THE YEAR. W106 describes the ORACLE's compact
	   struct as holding `mon = tm_mon+1` and `year = tm_year+1900`, which reads like a bias this
	   caller must apply — it is not. OUR compiled onu_time_to_tm (drv_onu_linux.c) already
	   applies both, matching the oracle's own `addiu $2,$2,0x76c` @0x4dd24, and task #68 records
	   that applying +1900 here a second time was a REAL BUG that had to be fixed once already.
	   ⚠ The field comments on `struct onu_tm` in drv_onu_api.h still describe the RAW tm
	   conventions (0-11, since-1900) and are stale; the compiled converter is the authority. */
	snprintf(ctx->buf, 40, fmt[ctx->format],
		 tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_mday, tm.tm_mon, tm.tm_year);

	len = len_tbl[ctx->format];
	for (i = 1; i < len; i++)			/* i = 1 skips the '$' */
		csum ^= (uint8_t)ctx->buf[i];

	return snprintf(&ctx->buf[len + 1], 39 - len, "%02X\r\n", csum);
}

/*@* #FAITHFUL-PORT: oracle `tod_asc_handle` @0x6747c, 24 B, no stack frame.
    The whole body is `if (fn) fn((char *)p + 4);`.
    ⚠ THE `+4` IS IN THE `jr $25` DELAY SLOT, so it applies ONLY when fn != NULL — and `p + 4` is
    `&ctx->buf[0]`, i.e. the sink never sees `format`/`time_offset`.
    ⚠ ON THE NULL PATH THE ORACLE DOES NOT SET `$2` at all, so its return value there is the
    caller's stale register. Ours is `void`, which is the only honest way to express that; the one
    caller ignores it either way. */
void tod_asc_handle(void *p, void (*fn)(const char *))
{
	if (fn)
		fn((char *)p + 4);
}

uint32_t tod_pps_get(void)
{
	return tod_r32(ppssec);
}

void tod_interrupt_enable_set(const uint32_t clear, const uint32_t set)
{
	tod_w32_mask(clear, set, irnen);
}

#define SEC_PER_DAY	(60 * 60 * 24)
#define SEC_PER_WEEK	(SEC_PER_DAY * 7)

static int is_leap(unsigned long year)
{
	return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static unsigned long sec_per_year(unsigned long year)
{
	return (is_leap(year) ? 366 : 365) * SEC_PER_DAY;
}

/*@ TOD-ISR-NO-ASC1: its only caller was the ASC1 debug block removed below, so it is
   unreferenced today. KEPT, not deleted: it is the TAI->GPS epoch conversion the W115 body
   will need, and CLAUDE.md is explicit that deleting a function to silence
   -Wunused-function erases the evidence of an unported edge. __maybe_unused keeps it
   compiled and warning-free until that caller lands. */
static unsigned long __maybe_unused to_gps_sec(unsigned long tai_sec)
{
	return tai_sec -
		sec_per_year(1970) -
		sec_per_year(1971) -
		sec_per_year(1972) -
		sec_per_year(1973) -
		sec_per_year(1974) -
		sec_per_year(1975) -
		sec_per_year(1976) -
		sec_per_year(1977) -
		sec_per_year(1978) -
		sec_per_year(1979) -
		SEC_PER_DAY * 5 +
		19;
}

void tod_isr_handle(void)
{
	/*@ #FAITHFUL-PORT: WAKE THE ToD THREAD FIRST. The oracle's ToD interrupt handler
	   (anon@0x4a860, decoded in a4_specs/W115) opens with
	   `IFXOS_EventWakeUp(ctrl + 0x12F54)` @0x4a884 — before it touches anything else — and the
	   thread body waits on exactly that object (W112 §3.3). Without this the thread only ever
	   times out at 2 s and no ONU_EVENT_TOD is ever raised.
	   ⚠ THIS FUNCTION IS STILL NOT THE ORACLE'S HANDLER, and that row stays open: the oracle's
	   calls the registered PTP callback with `tod_pps_get()` and keeps a max-latency high-water
	   mark. See W115. (The acknowledge it also does — read `tod+0xF0` and write it back — is
	   already performed by our caller `onu_isr_tod`, so that half is not missing.)

	   🔴 TOD-ISR-NO-ASC1 (TASKS #279): THE 4.5.0 BODY THAT USED TO LIVE HERE PRINTED SIX LINES
	     TO ASC1 FROM HARD IRQ CONTEXT, AND IT IS GONE. `onu_asc1_putc` busy-waits UNBOUNDED on
	     the TX FIFO free level — `do { txFl = ... } while (txFl == 0);` — once PER CHARACTER,
	     so ~120 characters at 115200 baud was on the order of 10 ms of busy-wait inside an
	     `irqreturn_t` handler, once per PPS interrupt. With no cap on that wait, an unclocked or
	     disabled TX path turns it into a HANG in interrupt context rather than a slow ISR.
	   ⭐ REMOVING IT MOVES US TOWARD THE ORACLE, which is why it is safe to do ahead of the W115
	     port: all six literals occur ZERO times in mod_onu.ko, and `onu_asc1_puts` (defined
	     there @0x678a0, 60 B) has ZERO R_MIPS_26 callers — stock emits nothing on ASC1 from this
	     path. The TAI/GPS arithmetic went with the prints because it had no other consumer;
	     `to_gps_sec()` and the SEC_PER_* helpers are kept for the W115 body. */
	tod_thread_wakeup();
}


#if defined(LINUX) && defined(__KERNEL__)



void tod_dump(struct seq_file *s)
{
	seq_printf(s, "TOD Init Version 1.0\n");
}

#endif

/*! @} */

/*! @} */
