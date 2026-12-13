/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_resource_gpe.h"	/* ONU_GPE_LLT_NIL */

#define HEAD_TAIL_SUPERVISION

#ifdef HEAD_TAIL_SUPERVISION
static uint16_t initial_tail;
static uint16_t initial_head;
/*@ #FAITHFUL-PORT(473 fsqm llt_min) — 999zzzzzzzzz879, W588: oracle .bss+0x2C090, one writer (fsqm_init
   `sh $16,-0x3f70' @0x53638 = the selected head) and one reader (fsqm_dump's "llt_min" row @0x541c8). */
static uint16_t fsqm_llt_min;
#endif

static bool fsqm_init_done=0;

STATIC void fsqm_basic_init(void);
STATIC void fsqm_llt_init(struct fsq *p_fsq);

/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — DEVIATIONS §B B40, TASKS #546 (W638 §3, W653 §3).
   FSQT4 (+0x130) has NO pause signal (FSQT0..3 do — flow control, never written here); T4U (IRNCR/IRNEN bit 4) is
   "edge-sensitive", asserted when OFSC falls below FSQT4 (drv_onu_reg_fsqm.h). 7.5.1 never enables T4U and writes FSQT4 only
   as 0 (fsqm_init) and from gpe_backpressure_cfg_set. This ratchet keeps FSQT4 one step below the lowest free count proven so
   far, so each T4U edge is a new minimum: min_free = the pool's peak occupancy since FSQM init, to within one step.
   Lock: fsqm_peak_lock — the ISR (fsqm_irq_handle, a primary hard-IRQ handler: IRQs off) takes it with spin_lock, every
   process-context user with spin_lock_irqsave; nothing under it sleeps or delays. */
#define FSQM_PEAK_STEP_MIN	32	/* segments (x ONU_GPE_BUFFER_SEGMENT_SIZE 64 B = 2 KiB) */
#define FSQM_PEAK_IRQ_CAP	64	/* > the <= 52 genuine edges one arming can produce */ /*@ W653 §3.4 */
#define FSQM_PEAK_UNCONF_MAX	4	/* consecutive edges with OFSC already back >= threshold */
/*@ IRNEN is WRITTEN, never read-modify-written: 7.5.1 never reads it, and its only value outside init is fsqm_init's final
   0x1111000 (oracle @0x53898; ours writes the same literal there) — so ARMED = that | T4U, every other state = that. */
#define FSQM_PEAK_IRNEN_BASE	0x1111000
static DEFINE_SPINLOCK(fsqm_peak_lock);
static struct fsqm_peak fsqm_peak;
static uint32_t fsqm_peak_unconf_run;

static uint32_t fsqm_peak_ofsc(void)
{
	return (fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET;
}

/* locked: T4U off and FSQT4 back to 7.5.1's 0 */
static void fsqm_peak_off_locked(const uint32_t state)
{
	fsqm_w32(FSQM_PEAK_IRNEN_BASE, irnen);
	fsqm_w32(0, fsqt4);
	fsqm_peak.threshold = 0;
	fsqm_peak.state = state;
}

/* locked: FSQT4 = one step below min_free, such that OFSC is at or above it when written (else no edge would ever come for
   that level: take the level read and go lower). Each round lowers min_free by >= FSQM_PEAK_STEP_MIN, so the loop ends at
   FLOOR at the latest; the round cap is a second bound. */
static void fsqm_peak_rearm_locked(void)
{
	uint32_t round, step, thr, ofsc;

	for (round = 0; round < FSQM_PEAK_IRQ_CAP; round++) {
		if (fsqm_peak.min_free == 0) {
			fsqm_peak_off_locked(FSQM_PEAK_FLOOR);
			return;
		}
		step = (fsqm_peak.pool - fsqm_peak.min_free) >> 3;
		if (step < FSQM_PEAK_STEP_MIN)
			step = FSQM_PEAK_STEP_MIN;
		thr = fsqm_peak.min_free > step ? fsqm_peak.min_free - step + 1 : 1;
		fsqm_w32(thr & FSQM_FSQT4_FSQT_MASK, fsqt4);
		fsqm_peak.threshold = thr;
		ofsc = fsqm_peak_ofsc();
		if (ofsc >= thr)
			return;
		fsqm_peak.min_free = ofsc;
	}
	fsqm_peak_off_locked(FSQM_PEAK_STOPPED);
}

/*@ the LAST step of fsqm_init: the free list is built, OFSC = the pool, 7.5.1's IRNEN = 0x1111000 is written.
   noinline (as fsqm_peak_t4u / fsqm_peak_user): the ratchet's register accesses stay in OURS-ONLY functions, so the
   oracle-named callers keep 7.5.1's register-effect sequence and only gain a call. */
static noinline void fsqm_peak_arm(void)
{
	unsigned long flags;

	spin_lock_irqsave(&fsqm_peak_lock, flags);
	if (fsqm_peak.state != FSQM_PEAK_USER) {
		fsqm_peak.pool = fsqm_peak_ofsc();
		fsqm_peak.min_free = fsqm_peak.pool;
		fsqm_peak.irqs = 0;
		fsqm_peak.unconfirmed = 0;
		fsqm_peak_unconf_run = 0;
		fsqm_peak.arms++;
		fsqm_peak.state = FSQM_PEAK_ARMED;
		fsqm_peak_rearm_locked();
		if (fsqm_peak.state == FSQM_PEAK_ARMED)
			fsqm_w32(FSQM_PEAK_IRNEN_BASE | FSQM_IRNEN_T4U, irnen);
	}
	spin_unlock_irqrestore(&fsqm_peak_lock, flags);
}

/* fsqm_irq_handle, T4U set (hard IRQ, before the acknowledge) */
static noinline void fsqm_peak_t4u(void)
{
	uint32_t ofsc;

	spin_lock(&fsqm_peak_lock);
	if (fsqm_peak.state == FSQM_PEAK_ARMED) {
		fsqm_peak.irqs++;
		ofsc = fsqm_peak_ofsc();
		if (ofsc >= fsqm_peak.threshold) {
			fsqm_peak.unconfirmed++;
			fsqm_peak_unconf_run++;
			ofsc = fsqm_peak.threshold - 1;	/* the edge proves OFSC <= threshold - 1 (threshold >= 1 while armed) */
		} else {
			fsqm_peak_unconf_run = 0;
		}
		if (ofsc < fsqm_peak.min_free)
			fsqm_peak.min_free = ofsc;
		if (fsqm_peak.irqs > FSQM_PEAK_IRQ_CAP || fsqm_peak_unconf_run >= FSQM_PEAK_UNCONF_MAX)
			fsqm_peak_off_locked(FSQM_PEAK_STOPPED);
		else
			fsqm_peak_rearm_locked();
	}
	spin_unlock(&fsqm_peak_lock);
}

/* fsqm_free_segment_threshold_set (gpe_backpressure_cfg_set): FSQT4 becomes userland's, for the module's lifetime */
static noinline void fsqm_peak_user(void)
{
	unsigned long flags;

	spin_lock_irqsave(&fsqm_peak_lock, flags);
	if (fsqm_peak.state == FSQM_PEAK_ARMED)
		fsqm_w32(FSQM_PEAK_IRNEN_BASE, irnen);
	fsqm_peak.threshold = 0;
	fsqm_peak.state = FSQM_PEAK_USER;
	spin_unlock_irqrestore(&fsqm_peak_lock, flags);
}

void fsqm_peak_get(struct fsqm_peak *out)
{
	unsigned long flags;

	spin_lock_irqsave(&fsqm_peak_lock, flags);
	*out = fsqm_peak;
	spin_unlock_irqrestore(&fsqm_peak_lock, flags);
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_ifsq_read(struct fsq *fsq)
{
	uint32_t reg = 0;

	if (is_falcon_chip_a1x())
		reg = fsqm_r32(ifsq_a1x);

	fsq->head = (reg & FSQM_IFSQ_A1X_HEAD_MASK) >> FSQM_IFSQ_A1X_HEAD_OFFSET;
	fsq->tail = (reg & FSQM_IFSQ_A1X_TAIL_MASK) >> FSQM_IFSQ_A1X_TAIL_OFFSET;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

/*@ #B9-STATIC(999zzzzf1): the functions marked `static` in this file were GLOBAL and
   had no prototype anywhere (GCC 15 -Wmissing-prototypes). The ORACLE binds them
   LOCAL (or has no symbol at all), so `static` moves our symbol table TOWARD 7.5.1,
   it does not diverge from it. Each was measured to be referenced from exactly ONE
   translation unit before conversion. */
static void fsqm_ofsq_read(struct fsq *fsq)
{
	uint32_t reg;

	reg = fsqm_r32(ofsq);
	fsq->head = (reg & FSQM_OFSQ_HEAD_MASK) >> FSQM_OFSQ_HEAD_OFFSET;
	fsq->tail = (reg & FSQM_OFSQ_TAIL_MASK) >> FSQM_OFSQ_TAIL_OFFSET;
#ifdef HEAD_TAIL_SUPERVISION
	if (fsq->head > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_ofsq_read: head %x exceeds "
				"(initial head %x)", fsq->head, initial_tail);
	}
	if (fsq->tail < initial_head) {
		ONU_DEBUG_ERR(	"fsqm_ofsq_read: tail %x underrun "
				"(initial tail %x)", fsq->tail, initial_head);
	}
#endif
}

void fsqm_enable(bool act)
{
	fsqm_w32_mask(FSQM_CTRL_ACT_EN, act ? FSQM_CTRL_ACT_EN : 0, ctrl);
}

bool fsqm_is_enabled(void)
{
	if (fsqm_init_done == 0)
		return false;
	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0)
		return false;
	return fsqm_r32(ctrl) & FSQM_CTRL_ACT_EN ? true : false;
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_reset_set(bool res)
{
	fsqm_w32_mask(FSQM_CTRL_RES, res ? FSQM_CTRL_RES : 0, ctrl);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_reset_get(bool *res)
{
	*res = fsqm_r32(ctrl) & FSQM_CTRL_RES ? true : false;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_prio_set(struct fsqm_prio * prio)
{
	uint32_t reg_val;

	if (is_falcon_chip_a1x()) {
		/* Get PRIO register */
		reg_val = fsqm_r32(prio_a1x);

		/* Set Priority number for CPU */
		set_val(reg_val, prio->pcpu, FSQM_PRIO_A1X_PCPU_MASK,
			FSQM_PRIO_A1X_PCPU_OFFSET);
		/* Set Priority number for ICTRL (GPE_IN) */
		set_val(reg_val, prio->pictrl, FSQM_PRIO_A1X_PICTRL_MASK,
			FSQM_PRIO_A1X_PICTRL_OFFSET);
		/* Set Priority number for PCTRL (GPE_KERNEL) */
		set_val(reg_val, prio->ppctrl, FSQM_PRIO_A1X_PPCTRL_MASK,
			FSQM_PRIO_A1X_PPCTRL_OFFSET);
		/* Set Priority number for OCTRL (GPE_OUT) */
		set_val(reg_val, prio->poctrl, FSQM_PRIO_A1X_POCTRL_MASK,
			FSQM_PRIO_A1X_POCTRL_OFFSET);
		/* Set Priority number for IQM (GPE_KERNEL) */
		set_val(reg_val, prio->piqm, FSQM_PRIO_A1X_PIQM_MASK,
			FSQM_PRIO_A1X_PIQM_OFFSET);

		/* Enable/disable round-robin of priorities */
		reg_val |= prio->rr ? FSQM_PRIO_A1X_RR_EN : 0;

		/* Set PRIO register */
		fsqm_w32(reg_val, prio_a1x);
	}
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_prio_get(struct fsqm_prio * prio)
{
	uint32_t reg_val;

	/* Get PRIO register */
	if (is_falcon_chip_a1x())
		reg_val = fsqm_r32(prio_a1x);
	else
		reg_val = 0;

	prio->pcpu = get_val(reg_val, FSQM_PRIO_A1X_PCPU_MASK,
			     FSQM_PRIO_A1X_PCPU_OFFSET);
	prio->pictrl = get_val(reg_val, FSQM_PRIO_A1X_PICTRL_MASK,
			       FSQM_PRIO_A1X_PICTRL_OFFSET);
	prio->ppctrl = get_val(reg_val, FSQM_PRIO_A1X_PPCTRL_MASK,
			       FSQM_PRIO_A1X_PPCTRL_OFFSET);
	prio->poctrl = get_val(reg_val, FSQM_PRIO_A1X_POCTRL_MASK,
			       FSQM_PRIO_A1X_POCTRL_OFFSET);
	prio->piqm = get_val(reg_val, FSQM_PRIO_A1X_PIQM_MASK,
			     FSQM_PRIO_A1X_PIQM_OFFSET);

	prio->rr = reg_val & FSQM_PRIO_A1X_RR ? 1 : 0;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

/**
   Init FSQM
*/
void fsqm_init(struct fsq *p_fsq)
{
	uint32_t tail_max;

	tail_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE);
	tail_max -= (sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
			ONU_GPE_BUFFER_SEGMENT_SIZE;
	if (p_fsq->tail > tail_max)
		p_fsq->tail = tail_max;

	if (p_fsq->head == 0 && p_fsq->tail == 0) {
		ONU_DEBUG_MSG("fsqm_init: Max. values used");
		p_fsq->head = 0;
		p_fsq->tail = tail_max;
	} else {
		ONU_DEBUG_MSG(	"fsqm_init: User values used "
				"(head=0x%04x, tail=0x%04x)",
					p_fsq->head, p_fsq->tail);
	}

	fsqm_llt_min = p_fsq->head;	/*@ @0x53638, delay slot of ltq_sysctl_reboot */

	/*
	  Enable module clock, release reset. This is mandatory before
	  accessing module's registers.
	*/
	sys_gpe_hw_activate_or_reboot(SYS_GPE_ACT_FSQM_SET);

	if ((p_fsq->tail > ONU_GPE_LLT_MAX) || (p_fsq->tail > tail_max)) {
		p_fsq->tail = tail_max;
		ONU_DEBUG_WRN("fsqm_init: tail reduced to max val (0x%04x)",
			p_fsq->tail);
	}

	/* point to the last usable entry */
	p_fsq->tail--;

	/*
	   - SW reset brings module into defined HW state
	   - initializes all registers
	   - builds linked list
	   - and then activates FSQM
	 */
	fsqm_w32_mask(0, FSQM_CTRL_RES_EN, ctrl);
	fsqm_w32_mask(FSQM_CTRL_RES_EN, 0, ctrl);

	fsqm_basic_init();
	fsqm_llt_init(p_fsq);

	/*@ #FAITHFUL-AUDIT B-io_buf: oracle fsqm_init sets io_buf_rd BUF_EN bit0 (rd|0x1 @0x53864);
	   ours was a no-op. io_buf_wr stays a preserve/no-op (matches oracle read-write @0x53870). */
	fsqm_w32_mask(0, 0x1, io_buf_rd);
	fsqm_w32_mask(0, 0x0, io_buf_wr);

	/*@ #132/patch 780 — ARM THE FSQM ERROR INTERRUPTS **LAST**, exactly where the oracle does.
	   🔴 THE CAUSAL CLAIM THIS PATCH ORIGINALLY MADE WAS **FALSIFIED**. It shipped as r63 and
	   the `FSQM Error (0x00001000): ACCMEM` pair is UNCHANGED, IRQ 147 still 2. 780 is kept
	   as a **FIDELITY** fix only — our arming order really was wrong versus the oracle — but
	   it is NOT the cause and #132 stays OPEN. The r64 probe later placed the violation
	   ~204 ms AFTER the second fsqm_init arm, i.e. downstream of init entirely, coinciding
	   with the first allocation (OFSQ head 0x20 -> 0x24). The ORDER described below is an
	   accurate reading of the oracle; only the "this is why the error happens" part is
	   retracted. See AUDIT_FIX_LOG §RESUME HERE.

	   ACCMEM (bit 12, drv_onu_reg_fsqm.h:393) = "RAM Access Violation - a memory access was
	   done either with an ADDRESS OR DATA outside the allowed address range [MINLSA...MAXLSA]",
	   edge-sensitive. fsqm_llt_init() writes `wdata = i + 1` into ram[i] for the whole free
	   list; those DATA values are LSAs, and they are range-checked against LSARNG. LSARNG is
	   only programmed at the END of fsqm_llt_init (drv_onu_ll_fsqm.c, `fsqm_w32(wdata, lsarng)`),
	   so during the population loop it still holds its reset value and every entry looks
	   out-of-range. With IRNEN armed beforehand the very first such write latched ACCMEM =>
	   one logged error per boot, plus one duplicate ISR entry that found IRNCR already acked
	   (hence the 0x00000000 line).

	   ⭐ The oracle does the SAME loop with the SAME un-programmed LSARNG and logs NOTHING,
	   because it runs the whole thing with IRNEN = 0 and arms only at the very end. Order,
	   decoded instruction by instruction from oracle fsqm_init (@0x53588, 840 B):
	     IRNEN = 0            @0x536c8/0x536d0   (in the "disable all interrupts" phase)
	     irnicr = 0           @0x536e0
	     ofsc, fsqt0..4       @0x536f0 .. 0x53740
	     LLT population loop  @0x53760 .. 0x5379c  (`bnez $2, 0x53760`)
	     ofsq  = +0x24        @0x537f4
	     ofsc  = +0x2c        @0x53808
	     LSARNG= +0x180       @0x5382c
	     ofsq  = +0x24        @0x53838
	     io_buf_rd/+0x8, io_buf_wr/+0xc  @0x5383c .. 0x53888
	     IRNEN = 0x1111000    @0x53890-0x5389c  <=== LAST WRITE, then epilogue @0x538a0
	   Our IRNEN VALUE was already oracle-exact (bits 12/16/20/24 = ACCMEM/FRMEM/FROVLO/ALLNIL),
	   so this was never a masking difference: stock arms the same four bits and still logs zero
	   purely because its exposure window is zero-length.

	   ⚠ Benign before the fix, MEASURED on r62 rather than assumed: ctrl=0x1 so ALLOC_FRZ
	   (bit 1) was CLEAR, and the datasheet only stops allocation on a violation when that bit
	   is set. Pool was healthy (ofsc=0x47c7 = 18375 free of an 18400 range, lsarng=0x47ff0020
	   => MINLSA=32/MAXLSA=18431, ofsq=0x427b427f both pointers in range, irncr=irnicr=0).
	   The reason to fix it anyway: an armed error interrupt across a knowingly-inconsistent
	   window is a false-alarm generator, and these are the bits that must mean something once
	   fiber brings real segment churn.

	   The tail order is already the oracle's: fsqm_llt_init() writes ofsq -> ofsc -> LSARNG and
	   then, under HEAD_TAIL_SUPERVISION (#defined at the top of this file), READS ofsq back into
	   initial_head/initial_tail — the oracle's fourth access is that same read (`jal
	   onu_register_read`, a0 = fsqm+0x24 @0x53838 delay slot, results stored to .bss
	   @0x53850/0x53860), not a write. */
	fsqm_w32(0x1111000, irnen);

	/*fsqm_w32_mask(0, FSQM_CTRL_ACT_EN, ctrl);*/

	fsqm_init_done = true;

	fsqm_peak_arm();	/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — B40: after 7.5.1's last write (W653 §3.3) */
}

/*
- FSQM deactivated
- IO buffer disabled
- all pause thresholds deasserted
- all interrupts disabled
- same prio for all masters, except CPU (highest prio)
- enable round robin
*/
STATIC void fsqm_basic_init(void)
{
	fsqm_w32(0, ctrl);

	if (is_falcon_chip_a1x()) {
		uint32_t reg;
		reg = 0x0;
		reg |= FSQM_PRIO_A1X_RR_EN;
		reg |= (4 << FSQM_PRIO_A1X_PIQM_OFFSET);
		reg |= (3 << FSQM_PRIO_A1X_POCTRL_OFFSET);
		reg |= (2 << FSQM_PRIO_A1X_PPCTRL_OFFSET);
		reg |= (1 << FSQM_PRIO_A1X_PICTRL_OFFSET);
		reg |= (5 << FSQM_PRIO_A1X_PCPU_OFFSET);
		fsqm_w32(reg, prio_a1x);

		fsqm_w32(0, imq_a1x);
		fsqm_w32(0, ifsc_a1x);
	}

	/* Disable all interrupts */
	/*@ #132/patch 780: this MUST be 0 here, and the 0x1111000 arm belongs at the END of
	   fsqm_init() — see the block comment there. The earlier note claimed "the oracle writes
	   0x1111000 to IRNEN [here]; we wrote 0 ... restore the oracle value", which was HALF
	   right and produced the boot-time `FSQM Error (0x00001000): ACCMEM`: the oracle writes
	   IRNEN **TWICE**, and this early one is a ZERO.
	   Disassembled, both writes: @0x536c8 `move $5, $zero` then `jal reg_w32` with
	   $4 = fsqm+0x18 (delay slot @0x536d0) => IRNEN = 0 here, matching this function's own
	   "- all interrupts disabled" contract above. The ARM is @0x53890-0x5389c
	   (`lui $5, 0x111; addiu $5, $5, 0x1000` => 0x1111000, $4 = fsqm+0x18), which is the LAST
	   register write in the oracle's fsqm_init before its epilogue at 0x538a0.
	   ⛔ Do NOT "restore the oracle value" here again — arming before fsqm_llt_init() populates
	   the LLT is exactly the defect. */
	fsqm_w32(0, irnen);
	/*@ #FAITHFUL-PORT(init order) W440 §3 — ORACLE fsqm_init writes, after ctrl = 0 @0x536bc:
	   IRNEN(+0x18) = 0 @0x536cc, THEN IRNICR(+0x14) = 0 @0x536dc, then OFSC @0x536ec — and
	   NO IRNCR(+0x10) write at all (fsqm+0x10 is written only by fsqm_irq_handle's
	   acknowledge, W175 §offset map). We wrote IRNCR = 0 and IRNICR before IRNEN. */
	fsqm_w32(0, irnicr);

	fsqm_w32(0, ofsc);
	fsqm_w32(0, fsqt0);
	fsqm_w32(0, fsqt1);
	fsqm_w32(0, fsqt2);
	fsqm_w32(0, fsqt3);
	fsqm_w32(0, fsqt4);
	fsqm_w32(0, omq);
}

/*
   \param nb_of_elements   Number of memory elements that will be put into
                           the initial Free Segment Queue (FSQ).
                           A Linked List Table (LLT) will be built up starting
                           from first_element to last_element.
*/
STATIC void fsqm_llt_init(struct fsq *p_fsq)
{
	uint32_t i = p_fsq->head;
	int wdata;

	while (i < (p_fsq->tail)) {
		wdata = i + 1;
		fsqm_w32(wdata, ram[i]);
		fsqm_w32(RCNT_INIT, rcnt[i]);
		i++;
	}

	fsqm_w32(ONU_GPE_LLT_NIL, ram[i]);
	fsqm_w32(RCNT_INIT, rcnt[i]);

	/* ofsq - is used */
	/* init in queue head & tail */
	wdata = p_fsq->head << FSQM_OFSQ_HEAD_OFFSET;
	wdata |= p_fsq->tail << FSQM_OFSQ_TAIL_OFFSET;
	fsqm_w32(wdata, ofsq);

	/* init in queue counter */
	fsqm_w32((p_fsq->tail - p_fsq->head) + 1, ofsc);

	/*@ #FAITHFUL-AUDIT (CHIP_VERSION_GATE_SWEEP.md §3): the 7.5.1 oracle
	   fsqm_init writes the OFSQ Logical Segment Address Range register
	   (lsarng, +0x180, A2x-only) with the SAME (tail<<16)|head value as ofsq,
	   immediately after ofsc (oracle 0x53814-0x5382c, personally .ko-verified).
	   New-in-7.5.1: neither arm of the 4.5.0 source ever wrote it. This bounds
	   the OFSQ free-segment address range (MINLSA..MAXLSA) — directly the
	   FSQM/free-segment-pool subsystem tied to prior RX/TX segment bugs. */
	wdata = p_fsq->head << FSQM_OFSQ_HEAD_OFFSET;
	wdata |= p_fsq->tail << FSQM_OFSQ_TAIL_OFFSET;
	fsqm_w32(wdata, lsarng);

	if (is_falcon_chip_a1x()) {
		/* ifsq - is not used */
		/* init out queue head & tail */
		wdata = ONU_GPE_LLT_NIL << FSQM_IFSQ_A1X_HEAD_OFFSET;
		wdata |= ONU_GPE_LLT_NIL << FSQM_IFSQ_A1X_TAIL_OFFSET;
		fsqm_w32(wdata, ifsq_a1x);

		/* init out queue counter */
		fsqm_w32(0, ifsc_a1x);
	}

#ifdef HEAD_TAIL_SUPERVISION
	i = fsqm_r32(ofsq);
	initial_head = (i & FSQM_OFSQ_HEAD_MASK) >> FSQM_OFSQ_HEAD_OFFSET;
	initial_tail = (i & FSQM_OFSQ_TAIL_MASK) >> FSQM_OFSQ_TAIL_OFFSET;
#endif
}

uint16_t fsqm_llt_read(const uint16_t idx)
{
	return fsqm_r32(ram[idx]);
}

void fsqm_llt_write(const uint16_t idx, const uint32_t val)
{
	fsqm_w32(val, ram[idx]);
}

void fsqm_free_segment_threshold_set(const uint32_t threshold[5])
{
	fsqm_peak_user();	/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — B40: FSQT4 is userland's from now on */
	fsqm_w32(threshold[0] & FSQM_FSQT0_FSQT_MASK, fsqt0);
	fsqm_w32(threshold[1] & FSQM_FSQT1_FSQT_MASK, fsqt1);
	fsqm_w32(threshold[2] & FSQM_FSQT2_FSQT_MASK, fsqt2);
	fsqm_w32(threshold[3] & FSQM_FSQT3_FSQT_MASK, fsqt3);
	fsqm_w32(threshold[4] & FSQM_FSQT4_FSQT_MASK, fsqt4);
}

void fsqm_free_segment_threshold_get(uint32_t threshold[5])
{
	threshold[0] = fsqm_r32(fsqt0);
	threshold[1] = fsqm_r32(fsqt1);
	threshold[2] = fsqm_r32(fsqt2);
	threshold[3] = fsqm_r32(fsqt3);
	threshold[4] = fsqm_r32(fsqt4);
	/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — B40: while the ratchet owns FSQT4 its value is not configuration;
	   report 7.5.1's 0 (a gpebcg -> gpebcs round trip then writes 0, as on stock) */
	if (READ_ONCE(fsqm_peak.state) == FSQM_PEAK_ARMED)
		threshold[4] = 0;
}

uint16_t fsqm_segment_alloc(void)
{
	uint16_t hlsa;

	/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzc5): THE ORACLE POLLS 100 TIMES; WE READ ONCE — a MISSING
	   RETRY LOOP. ⚠⚠ ITS ORIGINAL HEADLINE READ "and it is why our dmesg carries this
	   where STOCK's does not", AND THE r334 BOOT REFUTED THAT — corrected 2026-09-02
	   rather than left standing, because a comment asserting a cause becomes the next
	   session's plan. The loop below IS byte-faithful and STAYS; only the causal story
	   was wrong. See the ⇒ paragraph below for what was actually measured.
	   ⭐ FOUND BY THE USER off the r333 boot log, on the parity principle: the string IS present
	     in the oracle (`strings mod_onu.ko` finds it), so stock CAN print it and simply never
	     reaches the condition. That makes "stock is silent, we are not" a real divergence rather
	     than cosmetic noise.
	   ⛔ AND IT IS NOT A PRINT-LEVEL MISMATCH — I checked that first, because this tree has the
	     patch-740 precedent where an identical condition differed only in level. It does not
	     apply: the oracle passes `addiu $4,$zero,0x2` @0x53b70 = level 2 = `ONU_DBG_ERR`, which
	     is exactly what our `ONU_DEBUG_ERR` uses. Same level, so stock would print too — it just
	     never gets there.
	   THE ORACLE'S `fsqm_segment_alloc` @0x53b14 (248 B), decoded in full:
	       53b44  addiu $21,$zero,0x64   retry limit = 100
	       53b4c  jal   onu_register_read        <- LOOP TOP
	       53b50  addu  $4,$4,$20        DELAY SLOT: a0 = fsqm base + 0x60000 (= omq[0])
	       53b54  andi  $17,$2,0x7fff    hlsa = read & 0x7FFF
	       53b58  bne   $17,$19,0x53b84  hlsa != NIL(0x7FFF) -> SUCCESS, leave the loop
	       53b64  bne   $16,$21,0x53b4c  i != 100 -> LOOP BACK
	       53b74  jal   onu_debug_print  print ONLY after 100 consecutive NIL reads
	     Exactly 100 reads: `i` runs 0..99, and the 100th failure makes `i == 100` and falls
	     through. Our `for` reproduces that count.
	   ⇒ 🔴🔴 WHAT THIS FIX DID NOT DO, MEASURED ON r334 (2026-09-02). The count did NOT
	     fall: 12 occurrences before the loop landed, 14 after. So the retry is faithful
	     AND the divergence survives it, which REFUTES the causal story this comment used
	     to assert ("transiently empty, the hardware refills it, stock polls and
	     SUCCEEDS ... this one fix closes all three occurrences"). 100 tight MMIO reads
	     take microseconds; the dry window is milliseconds long, so the bound the oracle
	     itself chose cannot span it. STOCK WOULD PRINT TOO IF IT REACHED THIS.
	   ⇒ WHAT WAS ACTUALLY MEASURED, all four on the running r334 clone:
	     · THE POOL IS HEALTHY, NOT EXHAUSTED — fsqm+0x02c (ofsc) reads 0x47fc = 18428
	       free segments against the 18432 that fsqm+0x180 (lsarng = 0x47ff0000,
	       MAXLSA 0x47ff) defines. Four in use. "Can't get enough segments" is NOT a
	       drained pool, and sizing this as pool exhaustion would have been wrong.
	     · IT DOES NOT REPRODUCE AT STEADY STATE. `ip link set exc down; ... up` yields
	       ZERO new messages and drops ofsc 0x47f4 -> 0x47e2, i.e. 18 SUCCESSFUL
	       allocations. Every occurrence sits in one ~2 s window at the FIRST `exc up`
	       (t=120.44 .. 122.35 on r334), so this is a bring-up-window transient.
	     · ⛔ READING fsqm+0x60000 IS A MUTATION — it POPS. Five consecutive reads
	       returned five different incrementing values (0x58f, 0x5a0, 0x5ab, 0x5b9,
	       0x5c7), so a probe here CONSUMES segments, exactly like `10c usstat` is
	       clear-on-read. Never poll it on the live unit, and expect ofsc to move.
	     · ⛔⛔ THE SENTINEL IS INDISTINGUISHABLE FROM A FAILED BUS READ:
	       0xFFFFFFFF & 0x7FFF == 0x7FFF == ONU_GPE_LLT_NIL. So "queue empty" and
	       "this MMIO read did not reach the FSQM" produce the SAME value, and no
	       amount of retrying can tell them apart. That is the leading remaining
	       hypothesis for the window and it needs an instrument this tree does not have
	       yet — do NOT re-file it as pool exhaustion.
	   ⇒ WHAT DID CLOSE HALF OF IT: patch 999zzzzc6. The messages arrived in PAIRS 6 ms
	     apart because our `ssb_data_write` carried TWO OURS-ONLY `ONU_DEBUG_ERR` calls
	     that 7.5.1 does not have (its 416-byte body has ZERO onu_debug_print
	     relocations; both its error exits are bare returns). One of each pair was ours.
	   ⚠ Our mask and offset were already right, and I verified them rather than assuming:
	     `FSQM_OMQ_HLSA_MASK == 0x7FFF` with `OFFSET == 0` is the oracle's bare `andi 0x7fff`,
	     `omq[32768]` sits at `0x00060000` matching its `lui $20,0x6`, and `ONU_GPE_LLT_NIL` is
	     0x7FFF. The loop was the whole of the difference.
	   ⚠ A TIGHT POLL WITH NO DELAY IS THE ORACLE'S OWN SHAPE — its loop body is the register
	     read and the counter, with no `udelay` and no sleep. Worst case is 100 MMIO reads. Do
	     NOT add a delay to make it look safer; that changes the timing of a datapath allocator.
	     ⛔ And do not make it unbounded: 100 is the oracle's limit and the bound is what keeps
	     this out of the DS-PLOAM ring-full class, where the oracle genuinely spins and we
	     deliberately bounded it. */
	{
		unsigned int tries;

		hlsa = ONU_GPE_LLT_NIL;
		for (tries = 0; tries < 100u; tries++) {
			hlsa = (fsqm_r32(omq[0]) >> FSQM_OMQ_HLSA_OFFSET)
			    & FSQM_OMQ_HLSA_MASK;
			if (hlsa != ONU_GPE_LLT_NIL)
				break;
		}

		/*@ #FAITHFUL-999zzzzgo: the loop above was ported by 999zzzzc5; its
		   SUCCESS-side announcement was not. 7.5.1 reports how many retries an
		   allocation needed, and only when it needed any:
		     53b58  bne  $17,$19,0x53b84   success leaves the loop
		     53b84  beqz $16,0x53ba4       retries == 0 -> say nothing
		     53b90  addiu $4,$zero,0x2     level 2
		     53b98  jal  onu_debug_print   $LC12
		     53b9c  move $6,$16            DELAY SLOT: a2 = the retry count
		   ⭐ LEVEL 2, so this is VISIBLE on a stock boot — and it is the signal
		   that distinguishes "the pool was momentarily dry and recovered" from
		   "the pool is fine", which is exactly the question the long note above
		   could not answer from the failure print alone. The failure arm
		   ("ooops, can't get enough segments") only fires after all 100 reads
		   return NIL; without this one, a partial dry spell is invisible.
		   ⚠ Placed inside this block because `tries` is scoped to it, and
		   guarded on success because the oracle's is reached only from the
		   loop's success exit. */
		if (hlsa != ONU_GPE_LLT_NIL && tries > 0)
			ONU_DEBUG_ERR("segment allocated with %u retry(ies)",
				      tries);
	}

	if (hlsa == ONU_GPE_LLT_NIL) {
		ONU_DEBUG_ERR("ooops, can't get enough segments");
		return hlsa;
	}

#ifdef HEAD_TAIL_SUPERVISION
	if (hlsa > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_segment_alloc: head %x exceeds "
				"(initial tail %x)", hlsa, initial_tail);
	}
#endif

	fsqm_w32(1, rcnt[hlsa]);

	return hlsa;
}

void fsqm_segment_free(const uint16_t tlsa, const uint16_t hlsa,
						const uint16_t seg_len, const uint16_t hdr_seg_len)
{
	uint16_t header_tlsa = ONU_GPE_LLT_NIL;
	uint16_t body_hlsa = ONU_GPE_LLT_NIL;
	uint16_t body_seg_len = seg_len - hdr_seg_len;
	uint16_t cnt;

	if (tlsa == ONU_GPE_LLT_NIL || hlsa == ONU_GPE_LLT_NIL ||
			seg_len == 0 || body_seg_len == 0)
		return;

#ifdef HEAD_TAIL_SUPERVISION
	if (hlsa > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_segment_free: head %x exceeds "
				"(initial tail %x)", hlsa, initial_tail);
	}
	if (tlsa > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_segment_free: tail %x exceeds "
				"(initial tail %x)", tlsa, initial_tail);
	}
#endif

	switch (hdr_seg_len) {
		case 0:
		break;
		case 1:
		header_tlsa = hlsa;
		break;
		case 2:
		header_tlsa = fsqm_llt_read(hlsa);
		break;
		default:
		/*@ #FAITHFUL-999zzzzt3: ORACLE default arm @0x53cfc-0x53d08 -- onu_debug_print(2, $LC16, ...) with the
		   literal below; ours fell through silently.
		   #FAITHFUL-PORT(473 fsqm hdr print) — 999zzzzzzzzz879, W588: the %d ARGUMENT is `addiu $6,$zero,0x7fff'
		   in the jal's DELAY SLOT @0x53d08 — header_tlsa, still ONU_GPE_LLT_NIL here — not hdr_seg_len
		   (999zzzzt3 read the delay slot as belonging to the next block). */
		ONU_DEBUG_ERR("fsqm_segment_free: invalid header length %d", header_tlsa);
		break;
	}

	if (header_tlsa != ONU_GPE_LLT_NIL) {
		body_hlsa = fsqm_llt_read(header_tlsa);
		if (body_hlsa != ONU_GPE_LLT_NIL) {
			cnt = fsqm_r32(rcnt_incdec[body_hlsa]) & 0x7;
			if(cnt == 1) {
				/*@ #FAITHFUL-999zzzzt3 (W325 salvage wave): ORACLE @0x53d6c `sltiu $2,$21,0x4801' /
				   @0x53d78 `addiu $21,$zero,0x4800' -- the body length is CLAMPED to the
				   FSQM pool size (18432 segments, lsarng MAXLSA 0x47ff) before it indexes
				   omq[]. omq[] has 0x8000 entries at fsqm+0x60000; an unclamped
				   body_seg_len >= 0x8000 wrote past it into rcnt[] (fsqm+0x80000) -- a
				   repeat-counter write instead of a segment FREE. hdr_seg_len and
				   seg_len below are NOT clamped by the oracle (@0x53dac, @0x53dcc). */
				if (body_seg_len > 0x4800)
					body_seg_len = 0x4800;
				fsqm_w32((tlsa << FSQM_OMQ_TLSA_OFFSET) | body_hlsa, omq[body_seg_len]);
			}
		}
		fsqm_w32((header_tlsa << FSQM_OMQ_TLSA_OFFSET) | hlsa, omq[hdr_seg_len]);
	} else {
		fsqm_w32((tlsa << FSQM_OMQ_TLSA_OFFSET) | hlsa, omq[seg_len]);
	}
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_enable_set(const uint32_t mask)
{
	fsqm_w32(mask, irnen);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_enable_get(uint32_t *mask)
{
	*mask = fsqm_r32(irnen);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_control_set(const uint32_t ctrl)
{
	fsqm_w32(ctrl, irnicr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_control_get(uint32_t *ctrl)
{
	*ctrl = fsqm_r32(irnicr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_fsqm_interrupt_capture_set(const uint32_t capt)
{
	fsqm_w32(capt, irncr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_fsqm_interrupt_capture_get(uint32_t *capt)
{
	*capt = fsqm_r32(irncr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#if !defined(ONU_LIBRARY)
static bool touched[ONU_GPE_LLT_MAX];

bool fsqm_check(uint32_t len_arg)
{
	uint16_t len = (uint16_t)(len_arg & 0xffffU);	/*@ #FAITHFUL-999zzzzt2: `andi $18,$4,0xffff' @0x53e50 */
	bool pass;
	uint16_t reg;
	uint16_t cnt;
	struct fsq fsq;
	uint16_t head, tail, next;

	pass = true;

	memset(&touched[0], 0x00, sizeof(touched));

	/*@ 🔴 #FAITHFUL-PORT(999zzzzc2 / W144 ROW 5): FREEZE THE ALLOCATOR ACROSS THE WALK.
	   The oracle brackets this whole function by SETTING and then CLEARING bit 2 of the FSQM
	   control register, and I verified both halves in the binary rather than taking the spec's
	   word:
	       53e7c  jal onu_register_read
	       53e84  ori $5,$2,0x4          <- SET bit 2
	       53e88  jal onu_register_write
	       ...
	       540e8  jal onu_register_read
	       540f8  jal onu_register_write
	       540fc  and $5,$2,$5           <- CLEAR, in the WRITE's DELAY SLOT ($5 = ~0x4)
	   ⭐ Bit 2 is `FSQM_CTRL_ALLOC_DIS` in our own register header, which is what makes the
	     omission a real defect rather than a cosmetic one: without the freeze this whole
	     free-segment-queue walk runs against a LIVE allocator, so OFSC, the list head/tail and
	     every `llt` link can move under us and every count reported is a torn read. Bit 2 also
	     never got set and never got cleared, so any hardware behaviour gated on it differed
	     from stock for the duration.
	   ⚠ THE EXIT VALUE IS `old & ~0x4`, read-modify-write — NOT a literal. The oracle computes
	     it in a delay slot from a freshly re-read value, so anything else in that register that
	     changed during the walk is preserved. `fsqm_w32_mask(clear, set, ctrl)` is exactly that
	     read-modify-write, and it is already the idiom used by `fsqm_*_enable` in this file.
	   ⚠ Keep W144's own caveat: this does NOT explain the known `ooops, can't get enough
	     segments` message, which is on the REFUTED list. */
	fsqm_w32_mask(0, FSQM_CTRL_ALLOC_DIS, ctrl);

	/*@ check: free segment queue is back at its original length.
	   #FAITHFUL-999zzzzt2 (W325 wave 2): ORACLE @0x53ea4 `beqz $18,0x53ee0' -- a ZERO length means "walk
	   whatever OFSC says": no print, pass stays true, and $17 (the walk length) is left at
	   the OFSC value read @0x53ea0. Only a non-zero length is compared (`bne $17,$18'
	   @0x53eac). Ours compared 0 against OFSC, printed the error, cleared pass and skipped
	   the walk -- `onu gpefc 0' returned 1 where stock returns 0. */
	reg = fsqm_r32(ofsc);
	if (len == 0) {
		len = reg;					/*@ @0x53ee0: $17 = OFSC */
	} else if (reg == len) {
		ONU_DEBUG_WRN("pass: OFSC is back at its expected value");
	} else {
		ONU_DEBUG_WRN(	"error: OFSC is NOT back "
				"at its original length = %d", reg);
		pass = false;
	}

	/* check: free segment queue is not corrupt
	step through the free segment queue, starting from the head LSA,
	and follow the next pointers until the tail LSA is reached.
	In an array, mark all LSAs which were touched while stepping through.
	If the FSQ touches the same LSA twice, the FSQ is corrupt. */
	for (cnt = 0; cnt < ONU_GPE_LLT_MAX; cnt++)
		touched[cnt] = false;

	fsqm_ofsq_read(&fsq);	/* get head LSA */
	head = fsq.head;
	tail = fsq.tail;
	ONU_DEBUG_WRN("start with head: 0x%x tail: 0x%x", head, tail);
	/*@ #FAITHFUL-DEVIATION(fsqm_check head bound) — DEVIATIONS §A (W403 LL-08): the oracle stores
	   `touched[head] = 1' unguarded (`lhu $16' @0x53f04, `sb' @0x53f38), and head is the 15-bit OFSQ
	   field — NIL 0x7FFF on an empty queue — against a 0x4800-entry array. In range: identical. */
	if (head < ONU_GPE_LLT_MAX)
		touched[head] = true;

	for (cnt = 0; cnt < (len-1); cnt++) {
		next =  fsqm_llt_read(head);
		ONU_DEBUG_WRN("[%5d] llt addr: 0x%04x llt data: 0x%04x",
				cnt, head, next);
		/* ONU_DEBUG_MSG("info: cnt: %d", cnt); */

		if (next == ONU_GPE_LLT_NIL) {
			/*@ #FAITHFUL-PORT(print level): this and the four fsqm_check prints below are LEVEL 2 = ERR
			   in the oracle (`addiu $4,$zero,0x2` before each `jal onu_debug_print`: @0x53f94 NIL-early,
			   @0x53fd4 TAIL-early, @0x54000 out-of-range, @0x54034 touched-twice, @0x540d8 tail mismatch),
			   i.e. VISIBLE at the default onu_debug_lvl; ours had WRN.
			   #FAITHFUL-PORT(444): and the TEXT + ARGUMENTS are the oracle's (W456). Four of the five
			   carry the oracle's "[%5d] " hop-index prefix ($LC21/$LC22/$LC23/$LC26); the touched-twice
			   text ($LC24) has none, in the oracle too. The prefix value is the walk counter `cnt`, the
			   same quantity the oracle passes: @0x53f8c `move $6,$17` (NIL), @0x53fc4 `move $6,$17`
			   (TAIL), @0x53ff8 `move $6,$19` (range), where $17 = $19 = hop index (set by `move $17,$19`
			   in the back edge's delay slot @0x54060); and @0x540dc `move $6,$17` (mismatch), where $17
			   is hop+1 on the three break arms (@0x53f9c/@0x53fd8/@0x54004) and the final counter on a
			   normal loop exit -- exactly our `cnt` after the `cnt++; break;` / the for-exit. */
			ONU_DEBUG_ERR(	"[%5d] warning: LLT end received too early "
					"(NIL value detected)", cnt);
			head = next;
			pass = false;
			cnt++;
			break;
		}

		if (next == tail && cnt != (len-2)) {
			ONU_DEBUG_ERR(	"[%5d] warning: TAIL received (too early) "	/*@ @0x53fd4, level 2; #FAITHFUL-PORT(444) $6=$17 $7=$20 */
					"(tail = 0x%04x)", cnt, next);
			head = next;
			pass = false;
			cnt++;
			break;
		}

		if (next >= ONU_GPE_LLT_MAX) {
			ONU_DEBUG_ERR(	"[%5d] warning: LLT next pointer out of "	/*@ @0x54000, level 2; #FAITHFUL-PORT(444) $6=$19 $7=$20 */
					"range 0x0..0x47ff is 0x04%x", cnt, next);
			head = next;
			pass = false;
			cnt++;
			break;
		}

		if (touched[next] == false) {
			/*ONU_DEBUG_WRN("pass: FSQ check next LSA: 0x%x", next);*/
			touched[next] = true;
		} else {
			ONU_DEBUG_ERR("error: FSQ touches the same LSA twice, "	/*@ @0x54034, level 2 */
				      "the FSQ is corrupt");
			pass = false;
		}

		head = next;
	}

	next =  fsqm_llt_read(head);
	ONU_DEBUG_WRN("[%5d] llt addr: 0x%04x llt data: 0x%04x", cnt, head,
								 next);

	tail = fsq.tail;
	if (tail == head) {
		ONU_DEBUG_WRN("pass: FSQ tail LSA is equal to last next LSA!");
	} else {
		ONU_DEBUG_ERR("[%5d] error: FSQ tail LSA: 0x%x does not match last "	/*@ @0x540d8, level 2; #FAITHFUL-PORT(444) $6=$17 $7=tail 0x10($sp)=0x24($sp) */
			      "next LSA: 0x%x", cnt, tail, head);
		pass =false;
	}

	/*@ ORACLE @0x540e8-@0x540fc — the matching CLEAR; see the SET at the top of this
	   function. Read-modify-write, so bits other than 2 are preserved. */
	fsqm_w32_mask(FSQM_CTRL_ALLOC_DIS, 0, ctrl);

	return pass;
}
#endif /* ONU_LIBRARY */

#if defined(INCLUDE_DUMP)

void fsqm_dump(struct seq_file *s)
{
	uint32_t llt_max;

	llt_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE) -
			((sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
						   ONU_GPE_BUFFER_SEGMENT_SIZE);

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0) {
		seq_printf(s, "fsqm not activated\n");
		return;
	}

#define dump_reg(reg) \
	seq_printf(s, "%-14s = 0x%08x\n", # reg, fsqm_r32(reg))

	dump_reg(ctrl);
	/*@ #FAITHFUL-PORT(473 fsqm llt_min): the row 7.5.1 prints between ctrl and llt_max (@0x541c8, $LC30). */
	seq_printf(s, "%-14s = 0x%08x\n", "llt_min", (uint32_t)fsqm_llt_min);
	seq_printf(s, "%-14s = 0x%08x\n", "llt_max", llt_max);
	if (is_falcon_chip_a1x()) {
		dump_reg(prio_a1x);
	}
	dump_reg(ofsq);
	dump_reg(ofsc);
	dump_reg(fsqt0);
	dump_reg(fsqt1);
	dump_reg(fsqt2);
	dump_reg(fsqt3);
	dump_reg(fsqt4);
	dump_reg(irnicr);
#undef dump_reg
}

int fsqm_llt(struct seq_file *s, int pos)
{
	uint32_t llt_max;
	int ret;

	llt_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE) -
			((sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
						   ONU_GPE_BUFFER_SEGMENT_SIZE);

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0) {
		seq_printf(s, "fsqm not activated\n");
		return -1;
	}

	/*@ #FAITHFUL-999zzzzgx the oracle prints the INDEX as a second field and the two
	   dumps do NOT share a format. fsqm_llt @0x54338:
	     545bc  move $6,$20   a2 = the address (fsqm + (pos + 0x30000) * 4 @0x543c8)
	     545c0  move $7,$16   a3 = pos -- the INDEX, which ours omitted entirely
	     545f4  jal  seq_printf  $LC40 '0x%08x (0x%04x): 0x%08x ...x16'
	   Ours wrote "0x%08x :  " with two spaces and no index, in BOTH dumps. */
	ret = 0; seq_printf(s, "0x%08x (0x%04x): "
			 "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x "
			 "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x "
			 "0x%08x 0x%08x\n",
				 (unsigned int)&fsqm->ram[pos],
				 (unsigned int)pos,
				 fsqm_r32(ram[pos +  0]),
				 fsqm_r32(ram[pos +  1]),
				 fsqm_r32(ram[pos +  2]),
				 fsqm_r32(ram[pos +  3]),
				 fsqm_r32(ram[pos +  4]),
				 fsqm_r32(ram[pos +  5]),
				 fsqm_r32(ram[pos +  6]),
				 fsqm_r32(ram[pos +  7]),
				 fsqm_r32(ram[pos +  8]),
				 fsqm_r32(ram[pos +  9]),
				 fsqm_r32(ram[pos + 10]),
				 fsqm_r32(ram[pos + 11]),
				 fsqm_r32(ram[pos + 12]),
				 fsqm_r32(ram[pos + 13]),
				 fsqm_r32(ram[pos + 14]),
				 fsqm_r32(ram[pos + 15]));
	if (ret != 0)
		return pos;

	if (pos + 16 >= (int)llt_max)
		return -1;
	else
		return pos + 16;
}

int fsqm_rcnt(struct seq_file *s, int pos)
{
	uint32_t llt_max;
	int ret;

	llt_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE) -
			((sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
						  ONU_GPE_BUFFER_SEGMENT_SIZE);

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0) {
		seq_printf(s, "fsqm not activated\n");
		return -1;
	}

	/*@ #FAITHFUL-999zzzzgx the rcnt dump is a DIFFERENT format from the llt one, and
	   ours used a single shared format for both. The oracle prints these as DECIMAL
	   `%2d' -- they are reference COUNTS, not addresses -- against `0x%08x' for the
	   link-list words. Same `(0x%04x)' index field as fsqm_llt above. */
	ret = 0; seq_printf(s, "0x%08x (0x%04x): "
			 "%2d %2d %2d %2d %2d %2d %2d "
			 "%2d %2d %2d %2d %2d %2d %2d "
			 "%2d %2d\n",
				 (unsigned int)&fsqm->rcnt[pos],
				 (unsigned int)pos,
				 fsqm_r32(rcnt[pos +  0]),
				 fsqm_r32(rcnt[pos +  1]),
				 fsqm_r32(rcnt[pos +  2]),
				 fsqm_r32(rcnt[pos +  3]),
				 fsqm_r32(rcnt[pos +  4]),
				 fsqm_r32(rcnt[pos +  5]),
				 fsqm_r32(rcnt[pos +  6]),
				 fsqm_r32(rcnt[pos +  7]),
				 fsqm_r32(rcnt[pos +  8]),
				 fsqm_r32(rcnt[pos +  9]),
				 fsqm_r32(rcnt[pos + 10]),
				 fsqm_r32(rcnt[pos + 11]),
				 fsqm_r32(rcnt[pos + 12]),
				 fsqm_r32(rcnt[pos + 13]),
				 fsqm_r32(rcnt[pos + 14]),
				 fsqm_r32(rcnt[pos + 15]));
	if (ret != 0)
		return pos;

	if (pos + 16 >= (int)llt_max)
		return -1;
	else
		return pos + 16;
}

#endif

/*@ #IRQ-TRIO (oracle fsqm_irq_handle @.text+0x53a30, 0xe4B; sole caller = the shared
 * fsqm/fsqm_err primary ISR thunk @0x4af90): read IRNCR (fsqm+0x10), on the fsqm_err
 * line decode+log the error bits (24=ALLNIL, 20=FROVLO, 16=FRMEM, 12=ACCMEM), then
 * write the read value back = W1C ack. Log + ack ONLY — the oracle has no segment
 * recycling here. Evidence: IRQ_WIRING_ORACLE_FINDINGS.md §1.3. */
void fsqm_irq_handle(uint32_t is_err)
{
	uint32_t val = fsqm_r32(irncr);

	/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — B40: a value that is T4U ALONE is the ratchet's, not an error (7.5.1
	   never enables T4U, so its IRNCR never holds it; a 0 value still prints as before) */
	if (is_err && val != FSQM_IRNCR_T4U)
		ONU_DEBUG_ERR("FSQM Error (0x%08X): %s%s%s%s", val,
			      (val & (1u << 24)) ? "ALLNIL " : "",
			      (val & (1u << 20)) ? "FROVLO " : "",
			      (val & (1u << 16)) ? "FRMEM " : "",
			      (val & (1u << 12)) ? "ACCMEM " : "");

	/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — B40: BEFORE the acknowledge, so a capture that turned out level-sensitive
	   could only re-set under the new, lower threshold (W653 §3.3) */
	if (val & FSQM_IRNCR_T4U)
		fsqm_peak_t4u();

	fsqm_w32(val, irncr);
}
