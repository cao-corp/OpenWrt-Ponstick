/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_LINUX_INTERNAL Linux Specific Implementation
   @{
*/

#ifdef HAVE_CONFIG_H
#include "drv_onu_config.h"
#include "pp_driver_rev.h"	/* PP_DRIVER_REV: the driver build tag (package Makefile) */
#endif

#if defined(LINUX) && !defined(ONU_SIMULATION)

#ifdef __KERNEL__
#  include <linux/kernel.h>
#  include <linux/time.h>
#endif

#ifdef MODULE
#  include <linux/module.h>
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
#  include <linux/proc_fs.h>
#  include <linux/seq_file.h>
#endif

#include <linux/version.h>
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,33))
#   include <linux/utsrelease.h>
#else
#   include <generated/utsrelease.h>
#endif
#include <linux/semaphore.h>
#include <linux/completion.h>	/*@ #124 per-timer completion (oracle slot +0x20) */
#include <linux/kthread.h>	/*@ #124 per-timer worker (oracle .text+0x4AD34) */
#include <linux/sched.h>
#include <linux/interrupt.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/irqdomain.h>
#include <linux/random.h>
#include <linux/vmalloc.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/hrtimer.h>	/*@ #FAITHFUL-DEVIATION(hrtimer slots): struct onu_timer_slot.timer */
#include <linux/math64.h>	/*@ #FAITHFUL-DEVIATION(hrtimer slots): div_u64_rem() in onu_timer_expiry() */
#include <asm/mipsregs.h>	/*@ #FAITHFUL-999zzzzv2: read_c0_count(), the CP0 Count read of every profiler */
#include <asm/time.h>		/*@ #FAITHFUL-DEVIATION(lof events): mips_hpt_frequency, the CP0 Count rate (lof_events) */

#include <linux/skbuff.h>
#include <linux/netlink.h>
#include <net/sock.h>
#include <linux/kobject.h>
#include <asm/uaccess.h>
#include <linux/leds.h>
#include <linux/firmware.h>

/* for die notification */
#include <linux/kdebug.h>
#include <gpon_island.h>	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the GPON drivers' CPU on SMP (TASKS #535, W707) */
#ifndef ST0_NMI
#define ST0_NMI                   0x00080000
#endif

#ifdef CONFIG_IFXMIPS
#  if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,30))
#     include <asm/ifxmips/ifxmips.h>
#     include <asm/ifxmips/ifxmips_irq.h>
#     include <asm/ifxmips/ifxmips_gpio.h>
#     include <gpio.h>
#  else
#     include <ifxmips.h>
#     include <ifxmips_irq.h>
#     include <ifxmips_gpio.h>
#  endif
#  ifdef CONFIG_SOC_FALCON
#     include <falcon/falcon_irq.h>
#  endif
#elif CONFIG_LANTIQ
#  include <lantiq.h>
#  include <falcon_irq.h>
#else
#  include <asm/ifx/ifx_regs.h>
#  include <asm/ifx/ifx_gpio.h>
#  define IFXMIPS_EIU_IR0 IFX_EIU_IR0
#  define IFXMIPS_EIU_EXIN_C IFX_ICU_EIU_EXIN_C
#  define IFXMIPS_EIU_INEN IFX_ICU_EIU_INEN
#  define ifxmips_w32 IFX_REG_W32
#  define ifxmips_r32 IFX_REG_R32
#endif

#include "ifxos_device_io.h"
#include "ifxos_memory_alloc.h"
#include "ifxos_time.h"

#include "drv_onu_api.h"
#include "drv_onu_reg_gtc.h"
#include "drv_onu_cli_core.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_timer.h"
#include "drv_onu_register.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_octrlg.h"

/*@ mod_optic import (#108, patch 840). Declared locally, which is this tree's convention for
   cross-module optic_* imports (cf. `void optic_rx_pma_rx_data_reset(void);` in
   drv_onu_common.c). ⚠ The out-parameter is uint32_t* — see the note on the field in
   drv_optic_common.h; a uint8_t* here would let mod_optic write 4 bytes into 1. */
void optic_register_laser_age_update ( void (*cb)(uint32_t *seconds) );
/*@ #FAITHFUL-999zzzzt6 (W325 W4-§13): the second mod_optic registration hook the oracle's onu_init uses. */
void optic_register_los_pin_update ( void (*cb)(uint32_t los) );
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_reg_ictrlc.h"
#include "drv_onu_reg_sbs0ctrl.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_tbm.h"
#include "drv_onu_ll_tod.h"
#include "drv_onu_pon_load.h"	/*@ #FAITHFUL-DEVIATION(pon shared load): its view, init and exit */

typedef irqreturn_t (*irq_hndl_fct_t)(int irq, void *ctrl);

struct onu_irq_table {
	/** IRQ line number*/
	uint32_t irq_num;
	/** IRQ name. Will be displayed under /proc/interrupts */
	char *irq_name;
	/*@* #FAITHFUL-999zzzzs7: hard-IRQ PRIMARY handler, or NULL. Oracle irq_tbl entry +0x08 —
	    non-NULL for exactly ONE of the eight entries (gtc_ds), .rel.data 0x7b8 ->
	    .text+0x4abac (W315 §1.2). */
	irq_hndl_fct_t irq_prim;
	/** ISR handler — the THREAD half when irq_prim is set (oracle entry +0x0c) */
	irq_hndl_fct_t irq_hndl;
	/** true if irq handler requested */
	bool installed;
	/** true if enabled */
	bool enabled;
	/*@* #FAITHFUL-999zzzzv2 (W361 §2): oracle entry +0x14 -- the MAXIMUM duration of this line's thread_fn in
	    CP0-Count ticks (u32), written only by that thread_fn (store iff dt > old, unsigned) and never
	    reset. It was `unsigned long duration' in jiffies, commented "msec"; offset and width are
	    unchanged (8 x 0x18 table). volatile: the status reader loads it twice per row, for the ticks
	    and for the usec column, as the oracle does (@0x4b390 and @0x4b394). */
	volatile uint32_t max_ticks;
};

STATIC irqreturn_t onu_isr_gtc_ds_primary(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_gtc_ds(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_gtc_us(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_iqm(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_tmu(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_config_break(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_tod(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_link(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_sce(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_fsqm(int irq, void *dev_id);
STATIC irqreturn_t onu_isr_fsqm_err(int irq, void *dev_id);
STATIC irqreturn_t onu_isr_pre_wdt(int irq, void *dev_id);
void fsqm_irq_handle(uint32_t is_err);	/* drv_onu_ll_fsqm.c */
int sce_istat_get(uint32_t istat[4]);	/* drv_onu_ll_sce.c */

/*@ #FAITHFUL-AUDIT D (RE-AUDIT-CORRECTED) + #IRQ-TRIO (2026-07-23): the oracle onu_irq_tbl
   (@.data+0x7b0) has EXACTLY 8 entries — GTC_DS, GTC_US, IQM, TMU, CONFIG_BREAK, TOD, LINK,
   "config"(hwirq 92, the SCE-istat/PSM handler) — all registered below.
   The oracle ADDITIONALLY registers fsqm(83), fsqm_err(147) and pre_wdt(65) SEPARATELY in
   init_module (.init.text 0x234/0x24c/0x268) via an anonymous .text.unlikely helper:
   request_threaded_irq(virq, handler, NULL, flags|IRQF_ONESHOT, name, NULL) — PRIMARY-only,
   fsqm pair flags 0x2100, pre_wdt 0x2000, rc ignored, never freed (ours: freed in onu_exit,
   999zzzzx0), NOT managed by the
   onu_irq_enable/disable mask. We now register the same three in onu_init (see
   onu_aux_irq_request) — the earlier "DELIBERATE DEVIATION" that dropped them is REVERSED:
   the old pre_wdt-storm rationale dated from the datapath-incomplete era.
   ⚠ IRQF_ONESHOT does NOT make these primary-only lines storm-proof on 6.12: every ICU line
   uses handle_level_irq, whose cond_unmask_irq() unmasks the line after the handler unless a
   THREAD was woken (kernel/irq/chip.c:605-617), so a primary-only line is unmasked after every
   run. pre_wdt acks nothing, so if hwirq 65 is level-held it re-enters back-to-back (W316
   §2.6, W400 ONU-06); the oracle's handler body is the same. This also resolves the
   "fsqm IRNEN armed at source but unserviced" inconsistency (fsqm_irq_handle now ported =
   IRNCR read/decode/W1C-ack). Evidence: IRQ_WIRING_ORACLE_FINDINGS.md §1.
   #FAITHFUL-999zzzzs7 (2026-09-15) — GTC_DS IS SPLIT AGAIN, AS THE ORACLE SPLITS IT. This paragraph
   used to read: "GTC_DS stays single-handler: the oracle SPLITS it (primary
   onu_gtc_ds_ploam_handle + thread onu_gtc_ds_handle) but our onu_gtc_ds_handle is the COMBINED
   collect+FSM handler — re-audit CONFIRMED functionally equivalent, no split needed." THAT WAS
   WRONG, and the first fibre run of the port (wake_logs/bootlog_ram.txt, an outside tester's
   FTTR OLT) is the measurement: with the drain inside the thread and behind the thread's own
   0x98C0/ring-empty early-out, an RXDAT-only interrupt returned without draining or acking,
   the level line re-fired on every ONESHOT unmask, irq/101-gtc_ds stormed at SCHED_FIFO 50
   (`sched: RT throttling activated`), the FIFO overflowed, and the -3 arm tore down a working
   O5 session every ~18 s. The bench never showed it because RXDAT never sets fibre-less.
   ORACLE (W315 §1.2/§1.3/§2, re-derived from the binary): irq_tbl @.data+0x7b0, stride 0x18;
   entry 0 (gtc_ds) is the ONLY entry with a primary (.rel.data 0x7b8 -> .text+0x4abac); the
   flags immediate is 0x100 (IRQF_PROBE_SHARED, 3.10 numbering) raised to 0x2100 by
   `movz $20,$2,$21` @0x4bdb0 ONLY when the primary is NULL — i.e. IRQF_ONESHOT for the seven
   primary-less lines and NO oneshot for gtc_ds, whose primary acks RXDAT itself and narrows
   DSIMASK_1 to RXDAT for the thread window. Ours below mirrors that exactly (IRQF_PROBE_SHARED
   is a sharing-diagnostic bit with no behaviour on an unshared line and is not passed). */
struct onu_irq_table onu_irq_tbl[] = {
	{FALCON_IRQ_GTC_DS,	  "gtc_ds",  onu_isr_gtc_ds_primary,	onu_isr_gtc_ds,	   false, 0},
	{FALCON_IRQ_GTC_US,	  "gtc_us",  NULL,	onu_isr_gtc_us,	   false, 0},
	{FALCON_IRQ_IQM,	  "iqm",     NULL,	onu_isr_iqm,	   false, 0},
	{FALCON_IRQ_TMU,    	  "tmu",     NULL,	onu_isr_tmu,	   false, 0},
	{FALCON_IRQ_CONFIG_BREAK, "cfg_brk", NULL,	onu_isr_config_break, false, 0},
	{FALCON_IRQ_TOD,    	  "tod",     NULL,	onu_isr_tod,	   false, 0},
	{FALCON_IRQ_LINK1,    	  "link",    NULL,	onu_isr_link,	   false, 0},
	/*@ #FAITHFUL-AUDIT SCE (name corrected 2026-07-23): oracle onu_irq_tbl entry 8 =
	   hwirq 92, name "config" (@.rodata 0x1485c — live /proc/interrupts shows "CONFIG"),
	   thread_fn @0x4a6f4 = sce_istat_get(ack all 4 banks) -> istat2-b28 -> psm_event_set.
	   NOT dormant: the oracle unmasks ictrl2 bit28 at the end of EVERY PE fw download
	   (gpe_sce_download @0x252c4, never cleared) — SCE92_ORACLE_FINDINGS.md. */
	{FALCON_IRQ_SCE,    	  "config",  NULL,	onu_isr_sce,	   false, 0}
};

/*@ #FAITHFUL-999zzzzv2 (W361 §3): the per-PLOAM-state maximum of the gtc_ds THREAD's duration, CP0-Count ticks,
   indexed by the PLOAM state latched BEFORE onu_gtc_ds_handle runs (oracle anon@0x4ab10: ctrl+0xE9A0
   loaded in the delay slot of `jal onu_gtc_ds_handle' @0x4ab38/0x4ab3c). Module-global in the oracle
   (.bss+0x25b58, outside onu_control; writer @0x4ab74, reader @0x4b3d4), hence a file-static. Eight
   slots: the reader's row count. Zero at load, never reset. */
STATIC uint32_t onu_gtc_ds_state_max[8];

static struct class *gpon_class;
static struct device *dev[MAX_ONU_INSTANCES];

/** common callbacks used by ioctl() */
extern const struct onu_entry common_function_table[];
extern const unsigned int common_function_table_size;
extern const struct onu_entry ploam_function_table[];
extern const unsigned int ploam_function_table_size;

/*@ noipa (#535, gpon cpu0 island): each is now called once, from its *_island wrapper, and GCC would fold it in or clone it (.isra) — the
   function stays a function of its own, its body unchanged, so the oracle pairing (anon_pair, re_callees, 2gu …) still
   finds it */
STATIC __attribute__((__noipa__)) int onu_open(struct inode *inode, struct file *filp);
STATIC __attribute__((__noipa__)) int onu_release(struct inode *inode, struct file *filp);
STATIC __attribute__((__noipa__)) ssize_t onu_write(struct file *filp,
			 const char *buf, size_t count, loff_t *ppos);
STATIC __attribute__((__noipa__)) ssize_t onu_read(struct file *filp,
			char *buf, size_t length, loff_t *ppos);
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,36))
STATIC int onu_ioctl(struct inode *inode, struct file *filp, unsigned int cmd,
		     unsigned long arg);
#else
STATIC __attribute__((__noipa__)) long onu_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);
#endif
STATIC __attribute__((__noipa__)) unsigned int onu_poll(struct file *filp, poll_table *table);

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
STATIC void onu_proc_version_get(struct seq_file *s);
STATIC void onu_proc_status_get(struct seq_file *s);
STATIC int onu_proc_install(void);
#endif

/*@ ------------------------------------------------------------------------------------------
   #124 TIMER EXECUTION CONTEXT — the oracle's model, transplanted (was 4.5.0's).

   4.5.0 (what we shipped up to r60) ran the ENTIRE timer body straight out of the timer
   callback, i.e. in SOFTIRQ context, and our onu_timer_handler wrapped it in
   local_irq_save()/local_irq_restore() on top.  The 7.5.1 oracle does NOT: its
   timer_list.function (.text+0x4AE78) only complete()s a per-timer completion, and one
   kthread per timer (.text+0x4AD34) does the work in PROCESS context.

   That is not a style difference.  onu_timer_exec -> event_add -> IFXOS_MutexGet -> down()
   can SLEEP, and every timer body reaches it; a mechanical forward walk of the built .ko
   from every interrupt entry point (scratch irq_reach.py, #124) shows the timer callback is
   the ONLY context in mod_onu that reaches a sleeper illegally — the three PRIMARY-only
   hard-IRQ lines (fsqm/fsqm_err/pre_wdt) reach none, and the other eight onu_irq_tbl lines
   are request_threaded_irq() thread_fn's where sleeping is legal.  So this single change
   closes the whole class, and it is what makes the counter-lock unification below safe.
   ⚠ CONFIG_DEBUG_ATOMIC_SLEEP=n in OpenWrt release builds, so the bench never warned.

   Oracle layout, byte-verified (llvm-objdump -d -r, mod_onu.ko md5 3e31698d7b38):
     dispatch table  .rodata+0x1D064, stride 8 = { void (*fn)(struct onu_control *);
                                                   uint8_t deferred @+4; }
     per-timer slot  .bss+0x59C4, stride 0x30 = { struct timer_list   @+0x00;
                                                  uint32_t max_run   @+0x1C;
                                                  struct completion  @+0x20;
                                                  struct task_struct *@+0x2C; }
     init loop       .init.text+0x30C..0x39C — init_timer_key for all 8, then (deferred only)
                     init_completion + kthread_create_on_node(fn, i, NUMA_NO_NODE,
                     "timer/onu-%d", i) + wake_up_process
     exit loop       .exit.text+0x12C..0x154 — del_timer, then (deferred only) complete() +
                     kthread_stop(slot->task)
   Oracle table order/flags (all seven of ITS timers deferred, only PSM inline):
     0 TO0 1 · 1 TO1 1 · 2 TO2 1 · 3 COUNTER 1 · 4 AGING_TRIG 1 · 5 STUCK_WD 1 ·
     6 LAN_PORT_POLL 1 · 7 PSM 0
   #FAITHFUL-999zzzzv5: our ONU_TIMER_* ARE these ids (drv_onu_timer.h). Until then ours inserted 4.5.0's
   dead LAN_POLL at 4 and shifted everything above it, so the table below was written in OUR
   order with the oracle index annotated; it is now in the oracle's order and the annotations
   are identities.
   ------------------------------------------------------------------------------------------ */

/*@* oracle per-timer slot, .bss+0x59C4 stride 0x30 */
struct onu_timer_slot {
	/*@* oracle slot +0x00 (a 3.10 struct timer_list there)
	    #FAITHFUL-DEVIATION(hrtimer slots) — DEVIATIONS §F-hrtimer, TASKS #422, W415-F3, spec W426. OURS IS AN
	    HRTIMER, AND THE REASON IS 3.10's EXPIRY, NOT PRECISION FOR ITS OWN SAKE. 7.5.1 arms every slot with
	    add_timer(jiffies + timeout*250/1000) (onu_timer_start @0x4cbb8), and 3.10's cascading wheel runs such a
	    timer in the tick where jiffies reaches .expires (INFERENCE: the 3.10 source is not in the tree). 6.12's
	    wheel never does: calc_index() (kernel/time/timer.c:579) files every timer in the bucket AFTER its expiry,
	    rounded up to its level's granularity, so a q-jiffy timer fires +1 tick late for q < 63 and +1..+8 ticks
	    for 63 <= q < 504 (DATA). Computed from that source at HZ=250 (W426 §3): the 1 s COUNTER settles at
	    256 ticks (1.024 s) instead of 3.10's ~252 (1.008 s), LAN_PORT_POLL 512 ms instead of 500, TO0's 10 ms
	    O6 retry 12 ms instead of 8. The slot is now armed ABSOLUTE at the tick edge 3.10 would have fired it on
	    (onu_timer_expiry()), in SOFTIRQ expiry mode, so every callback — including the PSM slot's INLINE
	    psm_on_timer — still runs in softirq with interrupts on, exactly as a timer_list callback did, and its
	    edge coincides with the tick's so no extra interrupt is taken. The oracle's quantisation (whole jiffies,
	    timeout*HZ/1000, u32 wrap), its pending test, its refusal print and its non-waiting stop are kept. */
	struct hrtimer timer;
	/** oracle slot +0x1C — peak CP0-Count ticks ever spent in this timer's body */
	uint32_t max_run;
	/** oracle slot +0x20 — the timer callback complete()s this, the kthread waits on it */
	struct completion done;
	/** oracle slot +0x2C */
	struct task_struct *task;
	/** OURS, not in the oracle: see the teardown note in onu_exit() */
	bool stop;
	/*@* #FAITHFUL-DEVIATION(hrtimer slots), OURS: the slot may be armed. Set (after hrtimer_init) by onu_init,
	    cleared IRQs-off by onu_timer_threads_stop() BEFORE its hrtimer_cancel(); while it is false
	    onu_timer_start() and onu_timer_stop() do nothing. That is the job 6.12's timer_shutdown_sync() did
	    for the timer_list (999zzzzx0: a later re-arm is a no-op, whoever makes it) — an hrtimer has no
	    shut-down state — and it also keeps a call that came before onu_init's loop off an uninitialised
	    hrtimer (an hrtimer_try_to_cancel() there would dereference its NULL base; a zeroed timer_list was
	    harmless to del_timer). */
	bool live;
	/*@* #FAITHFUL-DEVIATION(hrtimer slots), OURS: onu_timer_stop() found the timer QUEUED but could not dequeue
	    it because its callback was running (hrtimer_try_to_cancel() == -1 — a case del_timer() does not have).
	    The entry is then logically deleted, as del_timer() would have left it: onu_timer_start() treats it as
	    not pending and re-programs it, and onu_timer_handler() discards the firing if nothing re-armed it. */
	bool stale;
};

STATIC struct onu_timer_slot onu_timer[ONU_MAX_TIMER];

/*@* oracle dispatch table .rodata+0x1D064 — deferred=1 means "hand it to the kthread".
    The oracle stores a per-timer function pointer here; we keep 4.5.0's merged
    onu_timer_exec(ctrl, timer_no) and dispatch on the index inside it, so only the flag
    is tabulated. Structural divergence only — the dispatch is by index either way. */
STATIC const uint8_t onu_timer_deferred[ONU_MAX_TIMER] = {
	[ONU_TIMER_TO0]		= 1,	/* oracle idx 0 */
	[ONU_TIMER_TO1]		= 1,	/* oracle idx 1 */
	[ONU_TIMER_TO2]		= 1,	/* oracle idx 2 */
	[ONU_TIMER_COUNTER]	= 1,	/* oracle idx 3 */
	[ONU_TIMER_AGING_TRIG]	= 1,	/* oracle idx 4 */
	[ONU_TIMER_STUCK_WD]	= 1,	/* oracle idx 5 */
	[ONU_TIMER_LAN_PORT_POLL] = 1,	/* oracle idx 6 */
	/*@* #FAITHFUL-PORT(999zzzzb3) — oracle idx 7, and it is the oracle's ONLY zero.
	    ⛔ THE ZERO IS THE WHOLE POINT AND IT IS NOT A DISABLE. W163 §2.6: the dispatcher at
	    `0x4ae9c beqz $5,0x4aed4` sends enable==0 to the arm that does the `jalr` ITSELF, in
	    the timer callback, and the enable!=0 arm to the one that tail-jumps to `complete()`.
	    So a 0 means "run this one INLINE, in SOFTIRQ", not "never run it" — reading it as a
	    disable is what W123 item 7 got wrong.
	    ⇒ psm_on_timer and everything it reaches must never sleep. It takes psm_lock (on both
	    sides only the CP0 hold-time profiler; the pending-word RMW inside psm_event_set runs
	    under local_irq_save since 999zzzzx8) and psm_event_set's only outward call is
	    IFXOS_EventWakeUp = wake_up_interruptible — softirq-safe. */
	[ONU_TIMER_PSM]		= 0,	/* oracle idx 7 */
};

/*@ #FAITHFUL-999zzzzv2 (W361 §4.3 row 16, §5.2): the status reader's `timer %d' rows are the ORACLE's timer ids 0..7
   (its dispatch table .rodata+0x1d064: TO0, TO1, TO2, COUNTER, AGING_TRIG, STUCK_WD, LAN_PORT_POLL, PSM)
   printing slot[id]+0x1c. Since #FAITHFUL-999zzzzv5 our ONU_TIMER_* ARE those ids, so this map is the identity; it is
   kept BY NAME, and the _Static_assert below it is what now guarantees row k == oracle timer k. */
STATIC const uint8_t onu_timer_oracle_slot[8] = {
	ONU_TIMER_TO0, ONU_TIMER_TO1, ONU_TIMER_TO2, ONU_TIMER_COUNTER,
	ONU_TIMER_AGING_TRIG, ONU_TIMER_STUCK_WD, ONU_TIMER_LAN_PORT_POLL, ONU_TIMER_PSM
};
/*@ #FAITHFUL-999zzzzv5 (W376 §1B): the oracle's ids, .rodata+0x1d064 R_MIPS_32 order -- TO0 TO1 TO2 COUNTER AGING_TRIG
   STUCK_WD LAN_PORT_POLL PSM -- and its slot count (`addiu $2,$zero,0x8' @.init.text+0x398). */
_Static_assert(ONU_TIMER_TO0 == 0 && ONU_TIMER_TO1 == 1 && ONU_TIMER_TO2 == 2 &&
	       ONU_TIMER_COUNTER == 3 && ONU_TIMER_AGING_TRIG == 4 && ONU_TIMER_STUCK_WD == 5 &&
	       ONU_TIMER_LAN_PORT_POLL == 6 && ONU_TIMER_PSM == 7 && ONU_MAX_TIMER == 8,
	       "onu timer ids must be the 7.5.1 oracle's (timer/onu-N and /proc 'timer N' name the same timer)");

static uint32_t get_cp0_count(void);

#ifdef DEFINE_SEMAPHORE
STATIC DEFINE_SEMAPHORE(RW_buf_sem, 1);
#else
STATIC DECLARE_MUTEX(RW_buf_sem);
#endif

STATIC unsigned char major_number = 0;

onu_lock_t mailbox_lock;
onu_lock_t exception_lock;
onu_lock_t cop_lock;
onu_lock_t ictrlc_lock;
onu_lock_t octrlc_lock;
onu_lock_t link_lock;
onu_lock_t sce_lock;
onu_lock_t meter_lock;
onu_lock_t tmu_lock;
onu_lock_t enqueue_lock;
/*@ #FAITHFUL-PORT (task #65, multicast engine): ipv6_reduction_lock guards the (26,27) COP-table
   pair (oracle global_onu_locks+0x150). The oracle's other multicast lock site, (ctrl+0x2d94)+0xe93c
   ($LC16 = "&ctrl->gpe_fwd_lock"), is ctrl->gpe_fwd_lock: the ours-only mc_engine_lock that stood
   here for it had no user left since 999zzzza4 and is deleted (W1393; see drv_onu_gpe.c). */
onu_lock_t ipv6_reduction_lock;
/*@ #FAITHFUL-999zzzzk0 (task #348) -- THE THREE global_onu_locks SLOTS THAT HAD NO OBJECT AT ALL.
   The oracle's lock objects are the 16 x 24 B slots of `global_onu_locks' (.bss+0x25838, W238
   §2.5).  Our port had an object for 13 of them; three had none, so 44 of the oracle's 201 spin
   sites could not be transcribed at all:
     slot  5  +0x078   6 sites  tod_sync_get / tod_reload_update / tod_reload_get   -> tod_lock
     slot  9  +0x0d8  32 sites  GPE config + LAN port: acl / vlan / ethertype /
                                lan_exception / lan_port_*                          -> gpe_cfg_lock
     slot 11  +0x108   6 sites  mac_filter_set / _use / _unuse                      -> mac_filter_lock
   ⚠ W238 §2.5's histogram says 31 for slot 9; that is the count of sites that NAME the symbol.
   §3.1 lists 32 -- the site at 0x43b10 reaches the slot through `move $4,$20' (§3.3), so no
   relocation at that instruction names it.  Both numbers are right about different questions.
   NO INITIALISER, DELIBERATELY: see the onu_init note below. */
onu_lock_t tod_lock;
onu_lock_t gpe_cfg_lock;
onu_lock_t mac_filter_lock;

/*@ #FAITHFUL-999zzzzv2 (W361 §7.1, §5.1): the oracle's 16 `global_onu_locks' slots IN SLOT ORDER (stride 0x18), for
   the status reader's "spinlocks" block (loop @0x4b22c..0x4b23c, 16 x anon@0x4b184) and for onu_init's
   naming loop (.init.text 0x3b8..0x3d8, names from .rodata+0x1d024[k]). Our slots are separate objects,
   so their order lives here. Offsets our tree already records: 5 tod +0x78, 6 mailbox +0x90, 7 cop +0xa8,
   9 lan_table +0xd8, 10 exc_table +0xf0, 11 mac_table +0x108, 12 enq_table +0x120,
   14 ipv6_reduct_table +0x150; slots 0-4 and 8 are matched by name.
   Slot 13 (napt_table, +0x138) has no object in our tree: a zero stand-in that nothing takes, so its row
   prints as an untouched slot. Slot 15 (ploam_us, +0x168) is ploam_tx_lock, ploam_msg_send's lock -- see
   the note at its definition in drv_onu_ploam.c; the identification is W366 §1e and is an INFERENCE. */
extern onu_lock_t ploam_tx_lock;
STATIC onu_lock_t onu_napt_table_lock_slot;
STATIC onu_lock_t *const onu_global_lock_tbl[16] = {
	&ictrlc_lock, &octrlc_lock, &link_lock, &sce_lock,
	&tmu_lock, &tod_lock, &mailbox_lock, &cop_lock,
	&meter_lock, &gpe_cfg_lock, &exception_lock, &mac_filter_lock,
	&enqueue_lock, &onu_napt_table_lock_slot, &ipv6_reduction_lock, &ploam_tx_lock
};
STATIC const char *const onu_global_lock_name[16] = {
	"ictrlc", "octrlc", "link0", "sce", "tmu", "tod", "mailbox", "cop",
	"meter", "lan_table", "exc_table", "mac_table", "enq_table", "napt_table",
	"ipv6_reduct_table", "ploam_us"
};

extern u64 uevent_next_seqnum(void);

/** install parameter debug: off (4), msg (0), warn (1), err (2) */
STATIC unsigned char debug = ONU_DBG_ERR;

module_param(debug, byte, 0);
MODULE_PARM_DESC(debug, "off (4), msg (0), warn (1), err (2)");

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island) — DEVIATIONS §F, TASKS #535, W707. Every system-call entry of /dev/onu* (and of
   /proc/driver/onu, below) runs on GPON_ISLAND_CPU: 7.5.1's exclusion — onu_spin_lock_get mode 1 takes no lock, ioctls
   serialise per file descriptor, process contexts interleave only where one sleeps — is exact on ONE CPU. A user task
   reading or writing its own memory is pinned there by its first call (gpon_island_enter; /proc/gpon_island counts it); release
   may come from a kworker (a delayed fput) and touches no user memory, so it runs through gpon_island_call. A refused
   entry (a task the scheduler will not move) fails with -EBUSY instead of running off the island. UP: the plain calls. */
STATIC int onu_open_island(struct inode *inode, struct file *filp)
{
	int r = gpon_island_enter("onu open");

	return r ? r : onu_open(inode, filp);
}

struct onu_island_release { struct inode *inode; struct file *filp; };

static long onu_release_on_island(void *arg)
{
	struct onu_island_release *a = arg;

	return onu_release(a->inode, a->filp);
}

STATIC int onu_release_island(struct inode *inode, struct file *filp)
{
	struct onu_island_release a = { inode, filp };

	return (int)gpon_island_call(onu_release_on_island, &a, "onu release");
}

STATIC ssize_t onu_write_island(struct file *filp, const char *buf, size_t count, loff_t *ppos)
{
	int r = gpon_island_enter("onu write");

	return r ? r : onu_write(filp, buf, count, ppos);
}

STATIC ssize_t onu_read_island(struct file *filp, char *buf, size_t length, loff_t *ppos)
{
	int r = gpon_island_enter("onu read");

	return r ? r : onu_read(filp, buf, length, ppos);
}

STATIC unsigned int onu_poll_island(struct file *filp, poll_table *table)
{
	return gpon_island_enter("onu poll") ? POLLERR : onu_poll(filp, table);
}

STATIC long onu_ioctl_island(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int r = gpon_island_enter("onu ioctl");

	return r ? r : onu_ioctl(filp, cmd, arg);
}

STATIC struct file_operations onu_fops = {
      owner:THIS_MODULE,
      read:onu_read_island,
      write:onu_write_island,
      poll:onu_poll_island,
      unlocked_ioctl:onu_ioctl_island,
      open:onu_open_island,
      release:onu_release_island
};

enum onu_debug_level onu_debug_lvl = ONU_DBG_OFF;
struct onu_reg_gtc *gtc = NULL;
struct onu_reg_gpearb *gpearb = NULL;
union onu_reg_eim *eim = NULL;
struct onu_reg_sxgmii *sxgmii = NULL;
/*@ #FAITHFUL-PORT(442): the oracle's `sgmii` (.bss+0x25824) and `sbs0red` (.bss+0x257dc) — the two
   onu_probe descriptor rows we lacked (oracle .rodata+0x1ce80 / +0x1cfa0). See onu_reg_tbl[]. */
struct onu_reg_sgmii *sgmii = NULL;
struct onu_reg_iqm *iqm = NULL;
struct onu_reg_fsqm *fsqm = NULL;
struct onu_reg_ictrlc *ictrlc = NULL;
struct onu_reg_octrlc *octrlc = NULL;
struct onu_reg_ictrll *ictrll = NULL;
struct onu_reg_ictrlg *ictrlg = NULL;
struct onu_reg_octrll *octrll = NULL;
struct onu_reg_octrlg *octrlg = NULL;
struct onu_reg_sys_eth *sys_eth = NULL;
struct onu_reg_sys_gpe *sys_gpe = NULL;
struct onu_reg_tmu *tmu = NULL;
struct onu_reg_sbs0ctrl *sbs0ctrl = NULL;
void *sbs0red = NULL;	/*@ #FAITHFUL-PORT(442) */
struct onu_reg_merge *merge = NULL;
struct onu_reg_disp *disp = NULL;
struct onu_reg_link *link = NULL;
struct onu_reg_pe *pe = NULL;
struct onu_reg_tbm *tbm = NULL;
struct onu_reg_pctrl *pctrl = NULL;
struct onu_reg_tod *tod = NULL;
struct onu_reg_status *status = NULL;
struct onu_reg_sys1 *sys1 = NULL;

struct onu_reg_table {
	/** register pointer reference */
	void **reg;
	/** base address */
	uint32_t base;
	/** register block size */
	uint32_t size;
	/** resource name. Will be displayed under /proc/iomem */
	const char *name;
	/** a window of OUR ltq_sysctl shim, owned by a mainline 6.12 driver: mapped, never claimed (999zzzzzzzzz94) */
	bool shared;
};
static const struct onu_reg_table onu_reg_tbl[] =
{
	{ (void **)&gtc, ONU_GTC_BASE, ONU_GTC_SIZE, "onu|gtc" },
	{ (void **)&gpearb, ONU_GPEARB_BASE, ONU_GPEARB_SIZE, "onu|gpearb" },
	{ (void **)&eim, ONU_EIM_BASE, ONU_EIM_SIZE, "onu|eim" },
	{ (void **)&sxgmii, ONU_SXGMII_BASE, ONU_SXGMII_SIZE, "onu|sxgmii" },
	/*@ #FAITHFUL-PORT(442), W454: 7.5.1's onu_probe table (.rodata+0x1ce40, 23 rows, walked by onu_init
	   .init.text+0x1f4..0x21c) declares `sgmii` 0xbd808c00/0x100 as row 5 and `sbs0red` 0xbf080200/0x80 as
	   row 23; eim_sgmii_* and ssb_rar_* reach them through those pointers. We had reached both by KSEG1
	   literal and declared neither. Neither range is claimed by anything else (r561 /proc/iomem), so both
	   claims succeed; ioremap of a low-512MB uncached range returns CKSEG1ADDR (6.12 ioremap.c:71), so every
	   access keeps its address, value and order. Oracle relative order kept; our 4 KAPI rows stay where they were. */
	{ (void **)&sgmii, ONU_SGMII_BASE, ONU_SGMII_SIZE, "onu|sgmii" },
	{ (void **)&iqm, ONU_IQM_BASE, ONU_IQM_SIZE, "onu|iqm" },
	{ (void **)&fsqm, ONU_FSQM_BASE, ONU_FSQM_SIZE, "onu|fsqm" },
	{ (void **)&ictrlc, ONU_ICTRLC0_BASE, 2*ONU_ICTRLC0_SIZE, "onu|ictrlc"},
	{ (void **)&octrlc, ONU_OCTRLC_BASE, ONU_OCTRLC_SIZE, "onu|octrlc"},
	{ (void **)&ictrll, ONU_ICTRLL0_BASE, 4*ONU_ICTRLL0_SIZE, "onu|ictrll"},
	{ (void **)&ictrlg, ONU_ICTRLG_BASE, ONU_ICTRLG_SIZE, "onu|ictrlg"},
	{ (void **)&octrll, ONU_OCTRLL0_BASE, 4*ONU_OCTRLL0_SIZE, "onu|octrll"},
	{ (void **)&octrlg, ONU_OCTRLG_BASE, ONU_OCTRLG_SIZE, "onu|octrlg"},
	{ (void **)&sys_eth, ONU_SYS_ETH_BASE, ONU_SYS_ETH_SIZE, "onu|sys_eth", true},
	{ (void **)&sys_gpe, ONU_SYS_GPE_BASE, ONU_SYS_GPE_SIZE, "onu|sys_gpe", true},
	{ (void **)&tmu, ONU_TMU_BASE, ONU_TMU_SIZE, "onu|tmu"},
	{ (void **)&sbs0ctrl,
			  ONU_SBS0CTRL_BASE, ONU_SBS0CTRL_SIZE, "onu|sbs0ctrl"},
	{ (void **)&merge, ONU_MERGE_BASE, ONU_MERGE_SIZE, "onu|merge"},
	{ (void **)&disp, ONU_DISP_BASE, ONU_DISP_SIZE, "onu|disp"},
	{ (void **)&link, ONU_LINK0_BASE, 3*ONU_LINK0_SIZE, "onu|link"},
	{ (void **)&pe, ONU_PE0_BASE, 6*ONU_PE0_SIZE, "onu|pe"},
	{ (void **)&tbm, ONU_TBM_BASE, ONU_TBM_SIZE, "onu|tbm"},
	{ (void **)&pctrl, ONU_PCTRL_BASE, ONU_PCTRL_SIZE, "onu|pctrl"},
	{ (void **)&tod, ONU_TOD_BASE, ONU_TOD_SIZE, "onu|tod"},
	{ (void **)&sbs0red, ONU_SBS0RED_BASE, ONU_SBS0RED_SIZE, "onu|sbs0red"},	/*@ #FAITHFUL-PORT(442), oracle row 23 */
	{ (void **)&status, ONU_STATUS_BASE, ONU_STATUS_SIZE, "onu|status", true},
	{ (void **)&sys1, ONU_SYS1_BASE, ONU_SYS1_SIZE, "onu|sys1", true}
};

int reg_dump_enable;

#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,33))
extern struct sock *uevent_sock;
int broadcast_uevent(struct sk_buff *skb, __u32 pid, __u32 group,
		     gfp_t allocation)
{
	if (!uevent_sock) {
		kfree_skb(skb);
		return -ENODEV;
	}

	return netlink_broadcast(uevent_sock, skb, pid, group, allocation);;
}
#endif

#include <asm/io.h>
/*@ #FAITHFUL-PORT(999zzzzx9), W415 F1: a bare `lw' / `sw', as the oracle's bodies (@0x4c778 `lw $16,0x0($4)',
   @0x4c7e0 `sw $17,0x0($16)'; 0 `sync' in the whole oracle module). 6.12's __raw_readl/__raw_writel put a
   `sync' before and after every read and before every write on this platform — the only three `sync' in our
   module until r551, executed ~27,000 times per 1 Hz COUNTER tick. KSEG1 accesses are uncached, and nothing in
   mod_onu hands cached RAM to a device (no dma_*, no cache maintenance, no mb/wmb), so the barriers ordered
   nothing the hardware needs. DEVIATIONS §F `register access barriers`. */
uint32_t onu_register_read(void *reg)
{
	uint32_t val = 0;
	val = *(const volatile uint32_t *)reg;
	if (reg_dump_enable)
		/*@ #FAITHFUL-PORT the LEVEL. 7.5.1 prints these three at KERN_ERR: its
		   literals carry the level in-band and read b'\x01' '3' -- exactly
		   '\x013r[0x%x]=0x%x\n', '\x013w[0x%x]=0x%x\n' and
		   '\x013timer %d is pending\n'. A BARE printk() takes the kernel's
		   CONFIG_DEFAULT_MESSAGE_LOGLEVEL instead, so ours were landing at a
		   different severity from stock's for the same event. */
		printk(KERN_ERR "r[0x%x]=0x%x\n", (uint32_t)reg, val);
	return val;
}

void onu_register_write(void *reg, uint32_t val)
{
	if (reg_dump_enable)
		printk(KERN_ERR "w[0x%x]=0x%x\n", (uint32_t)reg, val);
	*(volatile uint32_t *)reg = val;			/*@ #FAITHFUL-PORT(999zzzzx9) */
}

/**
   Open the device.

   At the first time:
   - allocating internal memory for each new device
   - initialize the device
   - set up the interrupt

   \param inode pointer to the inode
   \param filp pointer to the file descriptor

   \return
   - 0 - if no error,
   - otherwise error code
*/
/*@ #FAITHFUL-PORT(473 onu_mod_open) — 999zzzzzzzzz88994: 7.5.1's onu_mod_open @0x4b9a0 (188 B), an EXPORTED function that the
   character device's open (@0x4ba5c) wraps. `beqz $4` @0x4b9ac: any instance but 0 prints "max. device number exceeded." and
   returns NULL; IFXOS_MemAlloc(sizeof device) NULL -> "allocation failure.", NULL (no close on either arm, @0x4b9c4/0x4b9ec);
   gpe_chip_version == 0 -> onu_chip_get() (@0x4b9fc-0x4ba0c); onu_device_open(&onu_control[num], p_dev) != 0 -> "device open
   failed.", onu_device_close(p_dev), NULL (@0x4ba20-0x4ba40); else p_dev. All three prints are level 2 (ERR). */
struct onu_device *onu_mod_open(const unsigned int num)
{
	struct onu_device *p_dev;

	if (num >= MAX_ONU_INSTANCES) {
		ONU_DEBUG_ERR("max. device number exceeded.");
		return NULL;
	}
	p_dev = (struct onu_device *)IFXOS_MemAlloc(sizeof(struct onu_device));
	if (p_dev == NULL) {
		ONU_DEBUG_ERR("allocation failure.");
		return NULL;
	}

	if (gpe_chip_version == GPE_CHIP_UNKNOWN)
		gpe_chip_version = onu_chip_get();

	if (onu_device_open(&onu_control[num], p_dev) != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("device open failed.");
		onu_device_close(p_dev);
		return NULL;
	}

	return p_dev;
}

/*@ #FAITHFUL-PORT(473 onu_mod_open) — 999zzzzzzzzz88994: 7.5.1's onu_mod_close @0x4a69c (80 B, exported): NULL -> -1;
   onu_device_list_delete(p_dev->ctrl, p_dev) == -1 -> -1 (@0x4a6c8); onu_device_close(p_dev); 0. */
int onu_mod_close(struct onu_device *p_dev)
{
	if (p_dev == NULL)
		return -1;

	if (onu_device_list_delete(p_dev->ctrl, p_dev) == ONU_STATUS_ERR)
		return -1;

	onu_device_close(p_dev);
	return 0;
}

STATIC int onu_open(struct inode *inode, struct file *filp)
{
	/*@ 7.5.1 @0x4ba5c: onu_mod_open(MINOR(inode->i_rdev)); NULL -> -ENODEV (`addiu $2,$zero,-0x13` @0x4ba8c,
	   999zzzzzzzzz876 / W566), else filp->private_data = p_dev (@0x4ba80) and 0. */
	struct onu_device *p_dev = onu_mod_open(MINOR(inode->i_rdev));

	if (p_dev == NULL)
		return -ENODEV;

	filp->private_data = p_dev;
	return 0;
}

/**
   Release the device.

   \param inode pointer to the inode
   \param filp pointer to the file descriptor

   \return
   - 0 - on success
   - otherwise error code
*/
STATIC int onu_release(struct inode *inode, struct file *filp)
{
	/*@ 7.5.1 @0x4a6ec: `j onu_mod_close` with a0 = filp->private_data (`lw $4,0x70($5)` in the delay slot). */
	return onu_mod_close((struct onu_device *)filp->private_data);
}

/**
   Writes data to the device.

   \param filp pointer to the file descriptor
   \param buf source buffer
   \param count data length
   \param ppos unused

   \return
   - length or a negative error code
*/
STATIC ssize_t onu_write(struct file *filp, const char *buf, size_t count,
			 loff_t *ppos)
{
	int total = 0;

	/*struct onu_device *p_dev = (struct onu_device *)filp->private_data;*/

	return total;
}

/**
   Reads data from the device.

   \param filp pointer to the file descriptor
   \param buf destination buffer
   \param count max size of data to read
   \param ppos unused

   \return
   - len - data length
*/
STATIC ssize_t onu_read(struct file *filp, char *buf, size_t count,
			loff_t *ppos)
{
	int len = 0;

	/*struct onu_device *p_dev = (struct onu_device *)filp->private_data;*/

	return len;
}

/**
   The select function of the driver.
   A user space program may sleep until the driver it wakes up.

   \param
         filp - pointer to the file descriptor
   \param
         wait   - wait table

   \return
      - POLLIN - data available
      - 0 - no data
      - POLLERR - device pointer is zero
*/
STATIC unsigned int onu_poll(struct file *filp, poll_table *wait)
{
	struct onu_device *p_dev = (struct onu_device *)filp->private_data;

	poll_wait(filp, &p_dev->select_queue, wait);
	if (IFX_Var_Fifo_getCount(&p_dev->nfc_fifo.data))
		return POLLIN;

	return 0;
}

/*@ #FAITHFUL-999zzzzv5 (W376 §1B): onu_ioctl_check -- ORACLE .text+0x22068 (260 B) + its per-table checker
   anon@0x1f334, called from onu_init @.init.text+0x0e4. 7.5.1 DOES run it, at every load.
   ⚠ THIS SUPERSEDES the #129/#130 note that stood here, which deleted 4.5.0's onu_table_check on the
   claim that "the oracle's .text references NONE of the four format strings". REFUTED from the
   relocations: .text+0x1f344/0x1f348/0x1f34c/0x1f388/0x1f394 carry R_MIPS_HI16 $LC17/$LC16/$LC14/
   $LC15/$LC13 = the five "%s[%02d] %s - cmd 0x%08x - ..." strings, inside the checker. Stock's
   dmesg shows none of them because stock's tables PASS -- the checker SKIPS a row whose cmd is 0 or
   whose three handlers are all NULL (@0x1f39c/0x1f3a8/0x1f3b4/0x1f3c0), which is exactly the
   placeholder class 4.5.0's version complained about. Measured (W376 §1C): our r534 tables pass
   all five checks with 0 failing rows (9 without the skip, the same 9 as the oracle's).
   Row walk, per the oracle: stride = one onu_entry (0x20 there), every row checked (no early
   break), each failure printed at level 2 and the result made -1:
     (a) _IOC_NR(cmd) != row index                     "id not in ascending order"   @0x1f3c8
     (b) dir & READ  && size_out == 0                  "read size 0"                 @0x1f3fc
     (c) dir & WRITE && size_in  == 0                  "write size 0"                @0x1f440
     (d) !(dir & READ)  && size_out != 0               "read size %d but ..."        @0x1f484
     (e) !(dir & WRITE) && size_in  != 0               "write size %d but ..."       @0x1f4cc
   dir = cmd >> 29 (`srl $4,$3,0x1d'), READ = 2, WRITE = 4 (`andi 2' / `andi 4'). ⚠ (e) prints
   size_OUT (`lw $2,0xc($16)' @0x1f4ec) although it tests size_in (@0x1f4d4) -- reproduced.
   The build-time abi_wire_check.py:shape_check() stays; this is the load-time half the oracle has. */
/* psm_func_tbl is declared again further down, next to the ioctl dispatch; this compatible
   redeclaration only makes it visible here (drv_onu_abi751.h is not included by this file). */
extern const struct onu_entry psm_func_tbl[];
extern const unsigned int psm_func_tbl_size;

#ifdef INCLUDE_DEBUG_SUPPORT
#  define ONU_IOCTL_ROW_NAME(row)	((row)->name)
#else
#  define ONU_IOCTL_ROW_NAME(row)	""
#endif

STATIC int onu_ioctl_table_check(const char *tbl, const struct onu_entry *row,
				 unsigned int n)
{
	unsigned int i;
	int ret = 0;

	for (i = 0; i < n; i++, row++) {				/*@ stride @0x1f50c */
		uint32_t dir;

		if (row->id == 0)					/*@ @0x1f39c */
			continue;
		if (row->p_entry0 == NULL && row->p_entry1 == NULL &&	/*@ @0x1f3a8-0x1f3c0 */
		    row->p_entry2 == NULL)
			continue;
		if ((row->id & 0xff) != i) {				/*@ @0x1f3c8 */
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - id not in ascending order",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id);
			ret = -1;
		}
		dir = row->id >> 29;					/*@ @0x1f3f4 */
		if ((dir & 2) && row->size_out == 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - read size 0",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id);
			ret = -1;
		}
		if ((dir & 4) && row->size_in == 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - write size 0",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id);
			ret = -1;
		}
		if (!(dir & 2) && row->size_out != 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - read size %d but _IOC_READ not set",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id, row->size_out);
			ret = -1;
		}
		if (!(dir & 4) && row->size_in != 0) {
			/*@ sic: the oracle prints size_out here (@0x1f4ec) */
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - write size %d but _IOC_WRITE not set",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id, row->size_out);
			ret = -1;
		}
	}
	return ret;
}

/*@ ORACLE .text+0x22068: seven tables in this order, the first non-zero result returned. The
   oracle passes a literal 0x18 for the common table (@0x22084) -- common_function_table_size is
   24 here too (r534: 672-byte symbol / 28-byte row); the size word is used so a table edit cannot
   turn this into an out-of-bounds read. Table names: .rodata.str1.4 $LC64..$LC70. */
STATIC int onu_ioctl_check(void)
{
	int ret;

	if ((ret = onu_ioctl_table_check("common", common_function_table,
					 common_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("gtc", gtc_func_tbl, gtc_func_tbl_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("ploam", ploam_function_table,
					 ploam_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("gpe", gpe_function_table,
					 gpe_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("gpe_table", gpe_table_function_table,
					 gpe_table_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("lan", lan_function_table,
					 lan_function_table_size)) != 0)
		return ret;
	return onu_ioctl_table_check("psm", psm_func_tbl, psm_func_tbl_size);
}

/*@ #FAITHFUL-999zzzzw4: three of 7.5.1's pre-gpe_init handlers are declared only in drv_onu_abi751.h. */
enum onu_errorcode gpe_acl_layout_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_cfg_set(struct onu_device *p_dev, void *buf);

/**
   Check whether given IOCTL (with handler passed via `f`) is allowed to be
   executed. All commands are allowed after GPE init, only a subset of
   commands - \ref PRE_GPE_INIT_COMMANDS - is allowed prior to GPE init.
*/
STATIC bool is_cmd_allowed(struct onu_device *p_dev, void *f)
{
	static const void *preinit_cmds[] = { PRE_GPE_INIT_COMMANDS };
	int i;

	if (((struct onu_control*)p_dev->ctrl)->gpe_init == false) {
		for (i = 0; i < ARRAY_SIZE(preinit_cmds); i++)
			if (preinit_cmds[i] == f)
				return true;

		return false;
	} else {
		return true;
	}
}

/*@ PSM (power-save FSM) magic-8 ioctl surface (patch 310): psm_func_tbl is
   defined non-static in drv_onu_psm.c but no header here exposes it. */
#ifndef PSM_MAGIC
#define PSM_MAGIC 8
#endif
extern const struct onu_entry psm_func_tbl[];
extern const unsigned int psm_func_tbl_size;

/*@ #FAITHFUL-FIX(user-copy residual) — CONSUME the user-copy result at every site.
   ⛔ THIS DOES NOT CHANGE CONTROL FLOW, AND THAT IS THE WHOLE POINT.
   W181 settled the oracle: 7.5.1 DISCARDS the residual at 28 of 28 sites across both modules, and
   its access_ok-FAILURE arm SKIPS the copy, still fills in the reply header, and returns 0 — e.g.
   mod_onu `0x4c6d0 bnez $23,0x4c6f0` lands on IFXOS_MutexRelease and the ordinary `move $2,$16`.
   So ignoring the result IS faithful, and inventing an error return here would be a code stock
   never emits — FINISH_PLAN §0 row 3, whose failure mode is an omcid CRASH-LOOP.
   ⇒ These macros therefore keep stock's control flow EXACTLY and change only two things:
     (a) the result is consumed, which is what -Werror=unused-result actually requires, and
     (b) on a PARTIAL copy_from_user the un-copied TAIL of the kernel buffer is zeroed, so a short
         copy cannot leave the caller's own previous payload in the bytes a handler then reads.
   ⚠ (b) IS A DELIBERATE DEVIATION, in the same family as the six sanctioned bound checks: it
   removes attacker-reachable stale-data reuse without removing any functionality. In-range,
   fully-successful behaviour — every real call — is byte-identical to stock.
   🔴 THE BOUND IS `n`, NEVER `ONU_IO_BUF_SIZE`. A memset of the whole buffer here is the
   documented kernel-stack smash this tree already carries in patches-disabled (580 STACK-SMASH),
   and a CLI wrapper passing `&param` turns it into a stack wipe. `n` is the length this very call
   asked for, so the memset can never exceed what the copy targeted.
   ⚠ `n` is evaluated ONCE (into _ucn) so a caller passing an expression cannot double-evaluate. */
#define ONU_COPY_FROM_USER(dst, src, n)					\
	do {								\
		unsigned long _ucn = (unsigned long)(n);			\
		unsigned long _ucr = copy_from_user((dst), (src), _ucn);	\
		if (unlikely(_ucr) && _ucr <= _ucn)			\
			memset((uint8_t *)(dst) + (_ucn - _ucr), 0, _ucr);\
	} while (0)

#define ONU_COPY_TO_USER(dst, src, n)					\
	do {								\
		unsigned long _ucr = copy_to_user((dst), (src), (n));	\
		(void)_ucr;						\
	} while (0)

STATIC void onu_io_copy(struct onu_device *p_dev, const struct onu_entry *table,
			struct fio_exchange *exchange, uint8_t *buf)
{
#ifdef INCLUDE_CLI_DUMP_SUPPORT
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	int len;
#endif

	ONU_DEBUG_MSG("ioctl %s", table->name);

	if (_IOC_DIR(table->id) & _IOC_WRITE) {
		if(exchange->length < table->size_in)
			ONU_COPY_FROM_USER(buf, exchange->p_data, exchange->length);
		else
			ONU_COPY_FROM_USER(buf, exchange->p_data, table->size_in);
	}

#ifdef INCLUDE_CLI_DUMP_SUPPORT
	/* check if the ioctl trace was enabled and we can add a trace*/
	/*@ #FAITHFUL-PORT(ioctl trace) 999zzzzzzzzz92 — compiled in since this patch (INCLUDE_CLI_DUMP_SUPPORT is configure's default
	   now); re-read against 7.5.1 anon@0x4bee0 and unchanged: AFTER the copy-in, BEFORE the handler chain (@0x4bff4); entry->dump
	   tested first (`beqz' @0x4bfb8), then ctrl->ioctl_trace (`lbu' ctrl+0x10684 @0x4bfc4); formatter(p_dev->io_trace_buf, buf)
	   @0x4bfd4 — buf is the KERNEL copy; `blez' @0x4bfdc; event_add(ctrl, 12, io_trace_buf, len + 1) @0x4bfec. */
	if (table->p_entry_dump && ctrl->ioctl_trace) {
		len = table->p_entry_dump(p_dev->io_trace_buf, (void*)buf);

		if (len > 0)
			event_add(ctrl, ONU_EVENT_IOCTL_TRACE,
				  (void*)p_dev->io_trace_buf,
				  (uint32_t)(len+1));
	}
#endif

	if (table->p_entry0) {
		if (is_cmd_allowed(p_dev, table->p_entry0))
			exchange->error = table->p_entry0(p_dev);
		else
			exchange->error = ONU_STATUS_GPE_NOT_INITIALIZED;
	} else if (table->p_entry1) {
		if (is_cmd_allowed(p_dev, table->p_entry1))
			exchange->error = table->p_entry1(p_dev, p_dev->io_buf);
		else
			exchange->error = ONU_STATUS_GPE_NOT_INITIALIZED;
	} else if (table->p_entry2) {
		if (is_cmd_allowed(p_dev, table->p_entry2))
			exchange->error = table->p_entry2(p_dev, p_dev->io_buf,
							  p_dev->io_buf);
		else
			exchange->error = ONU_STATUS_GPE_NOT_INITIALIZED;
	} else {
		/*@ #130 — DELIBERATE, DOCUMENTED DIVERGENCE FROM STOCK.
		   A row with a declared payload size but NO handler falls through
		   every branch above. Stock 7.5.1 has nine such rows and inherits
		   both consequences; we refuse them instead:

		   (a) `exchange->error` was never written. It arrives here straight
		       from copy_from_user() of the caller's own fio_exchange, so the
		       ioctl REPORTS WHATEVER THE CALLER PUT THERE — normally 0, i.e.
		       success, while doing nothing. That is the hollow-wrapper shape
		       that gated RX for weeks (patch 570).
		   (b) the _IOC_READ tail below copy_to_user()s size_out bytes of
		       p_dev->io_buf, which is NOT zeroed per-ioctl, disclosing
		       4/40/20/8 stale kernel bytes to userland (same class as #700).

		   Verified byte-identical in the oracle at .rodata+0x1a1a8
		   ({id,name,4,44,0,0,0}), so these rows are VENDOR-INHERITED, not a
		   porting mistake, and both effects are present in stock too.

		   SAFE TO DIVERGE — measured, not assumed: the nine rows are
		   gpe_function_table[115..125] (FTTDP x8 + ROUTER_PORT_TOTAL_COUNTER_GET)
		   and NOTHING in the stock userland reaches them. All 194 files of the
		   stock rootfs were scanned for the ten ioctl ids (0x…0472-0x…047d) as
		   literals and as lui/ori pairs: the ONLY hits are inside mod_onu.ko's
		   own table. Every FTTDP path in the stock init scripts is gated on
		   /etc/config/.fttdp (absent on both stock and clone) or on board name
		   FTTDP8/easy88388 (ours is SFP). So no stock caller can observe the
		   changed return code — which is the check that patch 580 and the
		   `onu gpellme` -3009 fatality taught us to run FIRST.

		   ONU_STATUS_NOT_IMPLEMENTED is NOT usable here: the vendor defines it
		   as 0, the same value as ONU_STATUS_OK, so it would signal nothing.
		   ONU_STATUS_IOCTL_NOT_FOUND_ERR (-3) is what this same dispatcher
		   already returns when an ioctl is in no table at all, so a row that
		   dispatches to nothing now looks identical to a row that is absent. */
		exchange->error = ONU_STATUS_IOCTL_NOT_FOUND_ERR;
		exchange->length = 0;
		ONU_DEBUG_WRN("ioctl %s (0x%08x) has no handler - not dispatched",
			      table->name, table->id);
		return;
	}

	if (_IOC_DIR(table->id) & _IOC_READ) {
		ONU_COPY_TO_USER(exchange->p_data, buf, table->size_out);
		exchange->length = table->size_out;
	} else {
		exchange->length = 0;
	}
}

/*@ #FAITHFUL-999zzzzi6 ONE release helper, so that adding an early return to
   onu_ioctl cannot silently skip the release. The oracle has a single release site
   (`jal IFXOS_MutexRelease' @0x4c6f0) reached from every non-leaking exit; ours has
   two CALLS to one helper, which is the same property expressed in C. The extra one
   is the sanctioned deviation documented at its own site below. */
STATIC void onu_ioctl_lock_release(struct onu_device *p_dev)
{
	(void)IFXOS_MutexRelease(&p_dev->io_buf_lock);
}

/**
   Configuration and control interface of the device.

   \param inode pointer to the inode
   \param filp pointer to the file descriptor
   \param cmd function id's
   \param arg optional argument

   \return
   - 0 and positive values - success,
   - negative value - ioctl failed
*/
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,36))
STATIC int onu_ioctl(struct inode *inode, struct file *filp, unsigned int cmd,
		     unsigned long arg)
#else
STATIC long onu_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
#endif
{
	int32_t ret = 0;
	struct onu_device *p_dev = (struct onu_device *)filp->private_data;
	uint8_t *buf = &p_dev->io_buf[0];
	struct fio_exchange temp_exchange;
	struct fio_exchange *exchange = &temp_exchange;
	uint32_t type = _IOC_TYPE(cmd);
	uint32_t nr = _IOC_NR(cmd);
	uint32_t size = _IOC_SIZE(cmd);
	unsigned long t = jiffies, diff;

	/* uint32_t dir = _IOC_DIR(cmd); */
	if (size >= ONU_IO_BUF_SIZE) {
		ONU_DEBUG_ERR("buffer size");
		return (-EINVAL);
	}

	if (p_dev->ploam_ctx == NULL) {
		ONU_DEBUG_ERR("ONU context invalid");
		return (-EINVAL);
	}

	/*@ #FAITHFUL-999zzzzi6 (#314) THE ORACLE SERIALISES THE WHOLE ioctl BODY ON A
	   PER-FD SEMAPHORE AND WE TOOK NO LOCK AT ALL. Its unlocked_ioctl is the UNNAMED
	   1456-byte function at .text+0x4c1b0 (fops slot +0x20, from the .rel.rodata
	   addend at .rodata+0x1cfd0 — there is no onu_ioctl symbol in 7.5.1):
	     4c1dc  lw    $20,0x70($4)       $20 = filp->private_data (onu_mod_open stores
	                                     its MemAlloc there, `sw $2,0x70($16)' @0x4ba80)
	     4c200  bnez  $2,0x4c220         the ploam-ctx-valid test on +0x2d84
	     4c204  addiu $22,$20,0x2970     DELAY SLOT: the semaphore, set on BOTH arms
	     4c224  jal   IFXOS_MutexGet     a0 = $22 (delay slot @0x4c220)   ACQUIRE
	     4c22c  bnez  $2,0x4c724         acquire failed -> -5, nothing to release
	     4c6f0  jal   IFXOS_MutexRelease a0 = $22, AFTER the header copy_to_user
	                                     @0x4c6e8 and BEFORE the jiffies profiler
	   IFXOS_MutexGet in drv_ifxos.ko @0x1968 is `jal down' @0x1998 and
	   IFXOS_MutexRelease @0x19b0 is `jal up' @0x19e0 — a real, UNINTERRUPTIBLE
	   semaphore. Our own ifxos-ugw_8.5.2.10 build compiles the byte-identical bodies,
	   so this is a 1:1 primitive and not a substitution.
	   ⚠ IT IS PER-OPEN, NOT GLOBAL. IFXOS_MutexInit @0x20668 runs inside
	   onu_device_open, i.e. once per open(), so this serialises threads sharing ONE
	   fd and does NOT serialise omcid against the CLI, which hold different fds. A
	   global ioctl mutex would be strictly MORE restrictive than 7.5.1 — do not
	   "improve" it into one.
	   ⚠ -EIO, NOT -EINVAL: the oracle's acquire-failure arm is `addiu $2,$zero,-0x5'
	   @0x4c728. IFXOS_MutexGet fails only on a NULL or uninitialised object, i.e. the
	   torn-down-p_dev case.
	   ⚠ NOT down_interruptible. The oracle HAS that primitive — _onu_lock_get @0x4cdd4
	   tail-jumps it and onu_lock_release @0x4ce14 jumps `up' — and did not choose it
	   here. Substituting it would swap one oracle primitive for another. */
	if (IFXOS_MutexGet(&p_dev->io_buf_lock) != IFX_SUCCESS)
		return (-EIO);

	ONU_DEBUG_MSG("ioctl (cmd 0x%x, type 0x%x, nr 0x%x)", cmd, type, nr);
	ONU_COPY_FROM_USER(exchange, (void *)arg, sizeof(struct fio_exchange));
	if ((type == ONU_MAGIC) && (nr < common_function_table_size)
	    && (nr == _IOC_NR(common_function_table[nr].id))) {
		onu_io_copy(p_dev, &common_function_table[nr], exchange, buf);
	} else if ((type == PLOAM_MAGIC) && (nr < ploam_function_table_size)
		   && (nr == _IOC_NR(ploam_function_table[nr].id))) {
		onu_io_copy(p_dev, &ploam_function_table[nr], exchange, buf);
	} else if ((type == GTC_MAGIC) && (nr < gtc_func_tbl_size)
		   && (nr == _IOC_NR(gtc_func_tbl[nr].id))) {
		onu_io_copy(p_dev, &gtc_func_tbl[nr], exchange, buf);
	} else if ((type == GPE_MAGIC) && (nr < gpe_function_table_size)
		   && (nr == _IOC_NR(gpe_function_table[nr].id))) {
		onu_io_copy(p_dev, &gpe_function_table[nr], exchange, buf);
	} else if ((type == GPE_TABLE_MAGIC) &&
		   (nr < gpe_table_function_table_size) &&
		   (nr == _IOC_NR(gpe_table_function_table[nr].id))) {
		onu_io_copy(p_dev, &gpe_table_function_table[nr],
			    exchange, buf);
	} else if ((type == LAN_MAGIC) && (nr < lan_function_table_size) &&
		   (nr == _IOC_NR(lan_function_table[nr].id))) {
		onu_io_copy(p_dev, &lan_function_table[nr], exchange, buf);
	} else if ((type == PSM_MAGIC) && (nr < psm_func_tbl_size) &&
		   (nr == _IOC_NR(psm_func_tbl[nr].id))) {
		onu_io_copy(p_dev, &psm_func_tbl[nr], exchange, buf);
#ifdef INCLUDE_CLI_SUPPORT
	} else if ((type == _IOC_TYPE(FIO_ONU_CLI))
		   && (nr == _IOC_NR(FIO_ONU_CLI))) {
		if (exchange->length < (ONU_IO_BUF_SIZE - 1)) {
			ONU_COPY_FROM_USER(buf, exchange->p_data,
					   exchange->length + 1);
			/*@ #FAITHFUL-DEVIATION(cli command terminator) — DEVIATIONS §A (W400 ONU-15, W419): the
			   oracle (@0x4c4a4-0x4c4bc) hands the copied bytes to onu_cli unterminated; the parser
			   walks to a NUL. Terminate after the copied span (index <= ONU_IO_BUF_SIZE - 1 by the
			   guard above); a string that ends inside what the caller sent parses identically. */
			buf[exchange->length + 1] = 0;
			ONU_DEBUG_MSG("ioctl (%s)", buf);
			size = onu_cli(p_dev, buf);
			ONU_DEBUG_MSG("ioctl (%s)", buf);
			if (size >= 0 && size < (ONU_IO_BUF_SIZE - 1)) {
				ONU_COPY_TO_USER(exchange->p_data, buf, size + 1);
				exchange->length = size + 1;
				exchange->error = 0;
			} else {
				exchange->length = 0;
				exchange->error = -1;
			}
		} else {
			/*@ #FAITHFUL-FIX(cli oversize answer) — DEVIATIONS §C: 7.5.1 (guard `sltiu …,0x2967` @0x4c460, `beqz` @0x4c464
			   → the copy-back @0x4c6c8) stores nothing on this path: a command too long for the buffer goes back
			   exactly as sent, return 0 — the caller reads "no error" and its own text as the reply. Ours answers as
			   7.5.1 itself does for a reply that does not fit (@0x4c52c / @0x4c530): error -1, length 0. */
			exchange->length = 0;
			exchange->error = -1;
		}
#endif
	} else if ((type == _IOC_TYPE(FIO_ONU_EVENT_FIFO))
		   && (nr == _IOC_NR(FIO_ONU_EVENT_FIFO))) {
		uint32_t len = 0;
		struct onu_fifo_header *p_data =
		    (struct onu_fifo_header *) IFX_Var_Fifo_peekElement(
						&p_dev->nfc_fifo.data, &len);
		if (p_data) {
			ONU_COPY_TO_USER(exchange->p_data, p_data, len);
			exchange->length = len;
			if (p_dev->nfc_fifo.overflow)
				exchange->error = 1;
			else
				exchange->error = 0;

			onu_fifo_read(&p_dev->nfc_fifo, NULL, &len);
		} else {
			exchange->length = 0;
			exchange->error = -1;
		}
	} else if ((type == _IOC_TYPE(FIO_ONU_EVENT_ENABLE_SET))
		   && (nr == _IOC_NR(FIO_ONU_EVENT_ENABLE_SET))) {
		if (exchange->length == sizeof(struct onu_event_mask)) {
			ONU_COPY_FROM_USER(buf, exchange->p_data,
					   sizeof(struct onu_event_mask));
			onu_event_enable_set(p_dev,
					(struct onu_event_mask *) & buf[0]);
		} else {
			/*@ 🔴 #FAITHFUL-999zzzzi6 #FAITHFUL-DEVIATION(ioctl mutex leak) —
			   THE ORACLE LEAKS THE SEMAPHORE HERE AND WE DO NOT. This is the
			   ONLY early return past the release in all 1456 bytes of 7.5.1's
			   ioctl entry:
			     4c5ec  bne   $16,$2(=0xc9)  nr == EVENT_ENABLE_SET falls through
			     4c5f4  lw    $3,0x1c($sp)   hdr.len
			     4c5fc  bne   $3,$2(=4)      len != 4 -> 0x4c72c
			     4c72c  addiu $2,$zero,-0x16 -22, and it FALLS THROUGH into the
			     4c730  lw    $ra,0x54($sp)  epilogue — no MutexRelease between
			   METHOD + SPAN for "exactly one": every j/jal/jr/b* in
			   0x4c1b0..0x4c760 was enumerated. 0x4c72c has exactly ONE
			   predecessor (0x4c5fc) and cannot be fallen into, because 0x4c724
			   is an unconditional j. Every other terminal path reaches 0x4c6c8
			   or 0x4c6cc, and both flow into the release at 0x4c6f0. POSITIVE
			   CONTROL: the same census found the one acquire and the one
			   release, so it resolves this class of edge.
			   ⛔ DO NOT "restore faithfulness" by deleting this release. The
			   acquire is down(), which is UNINTERRUPTIBLE, so one such call
			   from an unprivileged process wedges every later ioctl on that fd
			   in permanent D state — no signal breaks it. Same family as the
			   six sanctioned bound checks: it removes an attacker-reachable
			   denial of service and removes no functionality. The residual is
			   stated, not hidden: stock leaves the semaphore down and we do
			   not; the -22 the caller sees is identical. */
			onu_ioctl_lock_release(p_dev);
			return (-EINVAL);
		}
	} else if ((type == _IOC_TYPE(FIO_ONU_EVENT_ENABLE_GET))
		   && (nr == _IOC_NR(FIO_ONU_EVENT_ENABLE_GET))) {
		struct onu_event_mask *p_data =
					(struct onu_event_mask *) & buf[0];
		onu_event_enable_get(p_dev, p_data);
		ONU_COPY_TO_USER(exchange->p_data, p_data,
				 sizeof(struct onu_event_mask));
		exchange->length = sizeof(struct onu_event_mask);
		exchange->error = 0;
	} else {
		ONU_DEBUG_ERR("onu_status_ioctl_not_found_err "
			      "(cmd 0x%x, type 0x%x, nr 0x%x)\n",
			      cmd, type, nr);
		exchange->error = (int)ONU_STATUS_IOCTL_NOT_FOUND_ERR;
		ret = (-EIO);
	}
	ONU_COPY_TO_USER((void *)arg, exchange, sizeof(struct fio_exchange));

	/*@ #FAITHFUL-999zzzzi6 release AFTER the header copy-out and BEFORE the jiffies
	   profiler, which is exactly where the oracle puts it: `jal IFXOS_MutexRelease'
	   @0x4c6f0 sits between `__copy_user(arg, sp+0x18, 12)' @0x4c6e8 and the
	   onu_control+0x688/+0x68c max-duration update @0x4c6fc..0x4c720, which runs
	   UNLOCKED on both sides. */
	onu_ioctl_lock_release(p_dev);

	diff = (long)jiffies - (long)t;
	if (diff > onu_control[0].ioctrl_duration) {
		onu_control[0].ioctrl_duration = diff;
		onu_control[0].ioctrl_cmd = cmd;
	}

	return ret;
}

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the version information from the driver.

   \param buf destination buffer

   \return
   - length of the string
*/
STATIC void onu_proc_version_get(struct seq_file *s)
{
	seq_printf(s, "%s" ONU_CRLF, &onu_whatversion[4]);
	/*@ #KERNEL-API(proc version banner) — DEVIATIONS §F F-DATE (999zzzzzzzzz88992): 7.5.1 @0x4b8dc-0x4b8f8 prints
	   "Compiled on %s, %s for Linux kernel %s" with __DATE__ ("Sep 12 2023"), __TIME__ ("17:25:27") and UTS_RELEASE
	   ("3.10.49"); 6.12's kbuild compiles modules with -Werror=date-time, so the date and time are dropped and the rest
	   of the line is the oracle's. */
	seq_printf(s, "Compiled for Linux kernel %s" ONU_CRLF, UTS_RELEASE);
	/*@ #FAITHFUL-999zzzzgw the oracle prints THREE lines here, not two. Decoded from
	   the anon after onu_mod_close+0x1240:
	     4b8cc  jal seq_printf   $LC48 '%s\n', a2 = onu_whatversion+4
	     4b8f8  jal seq_printf   $LC49 'Compiled on %s, %s for Linux kernel %s\n'
	     4b904  jal onu_device_type_string_get   a0 = onu_control
	     4b924  j   seq_printf   $LC53 'ONU Device Type, %s\n'  -- a TAIL CALL,
	     4b920    move $6,$2                     a2 = the returned name
	   The middle line embeds __DATE__/__TIME__ (its $LC50/$LC51 are the frozen
	   date and time), which -Wdate-time and reproducible builds forbid us from
	   matching; the THIRD was simply missing.
	   ⭐ Unlike the optic twin (999zzzzzzzzzzd4, which must report index 0 because
	   that module has no fuse accessor), this side reports the REAL value: our
	   onu_device_type_string_get() already decodes cap.device_type through
	   gpe_device_capability_get() and falls back to "UNKNOWN" out of range, which
	   is the oracle's own shape. ⚠ Ours takes void where the oracle passes
	   onu_control; it reads the same state internally. */
	seq_printf(s, "ONU Device Type, %s" ONU_CRLF, onu_device_type_string_get());
}

/*@ #FAITHFUL-999zzzzv2 (W361 §4.3 row L): ORACLE anon@0x4b184 -- one row per lock-profile slot: name +0x0 (%10s), max
   hold +0x4 as raw ticks and as ticks / 200 usec, the releaser that set the max +0xc or "unknown" when NULL
   (`bnez' @0x4b1a8), release count +0x10, the OR of context flags +0x14. Out of line, as in the oracle,
   which calls it from two sites (the 16-slot loop and the NFC FIFO's own slot). */
STATIC noinline void onu_proc_lock_print(struct seq_file *s, const onu_lock_t *lock)
{
	seq_printf(s, "%10s-spinlock max duration = %8u ticks (%5u usec) fname = %s count = %d flags = 0x%x"
		   ONU_CRLF, lock->name, lock->max_hold, lock->max_hold / 200,
		   lock->worst ? lock->worst : "unknown", lock->count, lock->ctx_flags);
}

/**
   Read the status information from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void onu_proc_status_get(struct seq_file *s)
{
	/*@ #FAITHFUL-999zzzzv2 (W361 §4.2/§4.3): the oracle's show fn anon@0x4b1e8 prints exactly these rows, in this
	   order, for onu_control[0] only (`PLOAM[%d]' takes a literal 0, `move $6,$zero' @0x4b258), and it
	   takes NO lock: its whole closure is seq_printf x20, IFX_Var_Fifo_getCount x1, anon@0x4b184 x2.
	   Removed as ours-only: the MAX_ONU_INSTANCES loop (MAX_ONU_INSTANCES is 1, so no text changes) and
	   the list_lock-guarded per-open-device NFC FIFO block that followed the GC dump. Added: the
	   "spinlocks" block and the NFC FIFO's lock row, and the three profiling blocks in CP0-Count ticks
	   with usec = ticks / 200 (`multu 0x51eb851f' + `srl 6' at every row). The ioctl row stays in jiffies
	   (x 1000 / HZ; HZ is 250 here, the oracle's own divisor).
	   A read racing an update can print a stale row (never a torn word: every field is an aligned u32),
	   exactly as the oracle's lock-free reader can. */
	struct onu_control *ctrl = &onu_control[0];
	uint32_t m, ticks;
	int k;

	seq_printf(s, "spinlocks" ONU_CRLF);				/*@ @0x4b224 */
	for (m = 0; m < ARRAY_SIZE(onu_global_lock_tbl); m++)		/*@ @0x4b22c..0x4b23c */
		onu_proc_lock_print(s, onu_global_lock_tbl[m]);
	seq_printf(s, "PLOAM[%d]" ONU_CRLF, 0);
	seq_printf(s, "current state = %d" ONU_CRLF, ctrl->ploam_ctx.curr_state);
	seq_printf(s, "previous state = %d" ONU_CRLF, ctrl->ploam_ctx.previous_state);
	seq_printf(s, "NFC FIFO mask = 0x%x" ONU_CRLF, ctrl->nfc_fifo.mask);
	seq_printf(s, "NFC FIFO avail = %d" ONU_CRLF,
		   IFX_Var_Fifo_getCount(&ctrl->nfc_fifo.data));
	seq_printf(s, "NFC FIFO lost = %d" ONU_CRLF, ctrl->nfc_fifo.lost);
	onu_proc_lock_print(s, &ctrl->nfc_fifo.lock);			/*@ @0x4b2d4, ctrl+0xF0DC */
#ifndef ONU_LIBRARY
	seq_printf(s, "OMCI downstream = %d" ONU_CRLF, ctrl->omci_downstream);
	seq_printf(s, "OMCI dropped downstream = %d" ONU_CRLF,
		   ctrl->omci_downstream_dropped);
	seq_printf(s, "OMCI upstream = %d" ONU_CRLF, ctrl->omci_upstream);
	seq_printf(s, "max ioctrl duration = %lu msec (cmd: 0x%lx)" ONU_CRLF,
		   ctrl->ioctrl_duration * 1000 / HZ, ctrl->ioctrl_cmd);
	for (m = 0; m < ARRAY_SIZE(onu_irq_tbl); m++)			/*@ @0x4b384..0x4b3c0 */
		seq_printf(s, "%7s-isr max duration = %8u ticks (%5u usec)" ONU_CRLF,
			   onu_irq_tbl[m].irq_name, onu_irq_tbl[m].max_ticks,
			   onu_irq_tbl[m].max_ticks / 200);
	for (k = 0; k < (int)ARRAY_SIZE(onu_gtc_ds_state_max); k++) {	/*@ @0x4b3e8..0x4b414 */
		ticks = onu_gtc_ds_state_max[k];
		seq_printf(s, "ploam-state[%d] max gtc_ds duration = %8u ticks (%5u usec)"
			   ONU_CRLF, k, ticks, ticks / 200);
	}
	for (k = 0; k < (int)ARRAY_SIZE(onu_timer_oracle_slot); k++) {	/*@ @0x4b43c..0x4b468 */
		ticks = onu_timer[onu_timer_oracle_slot[k]].max_run;
		seq_printf(s, "timer %d max duration = %8u ticks (%6u usec)" ONU_CRLF,
			   k, ticks, ticks / 200);
	}
	seq_printf(s, "GC: " ONU_CRLF);
	for (m = 0; m < ONU_GPE_MAX_EGRESS_PORT;) {
		seq_printf(s, "%010d ", ctrl->gc_count[m]);
		if ((++m % 8) == 0)
			seq_printf(s, ONU_CRLF);
	}
	seq_printf(s, ONU_CRLF);
#endif
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
typedef void (*proc_single_callback_t)(struct seq_file *);
typedef int (*proc_callback_t)(struct seq_file *, int);
typedef int (*proc_init_callback_t)(void);

struct proc_file_entry {
	proc_callback_t callback;
	int pos;
};

struct proc_entry {
	char *name;
	proc_single_callback_t single_callback;
	proc_callback_t callback;
	proc_init_callback_t init_callback;
	struct proc_ops ops;
};

STATIC void *onu_seq_start(struct seq_file *s, loff_t *pos)
{
	struct proc_file_entry *p = s->private;

	if (p->pos < 0)
		return NULL;

	return p;
}

STATIC void *onu_seq_next(struct seq_file *s, void *v, loff_t *pos)
{
	struct proc_file_entry *p = s->private;

	*pos = p->pos;

	if (p->pos >= 0)
		return p;
	else
		return NULL;
}

STATIC void onu_seq_stop(struct seq_file *s, void *v)
{
}

STATIC int onu_seq_show(struct seq_file *s, void *v)
{
	struct proc_file_entry *p = s->private;

	if (p->pos >= 0)
		p->pos = p->callback(s, p->pos);

	return 0;
}

STATIC __attribute__((__noipa__)) int onu_proc_open(struct inode *inode, struct file *file);	/* noipa: gpon cpu0 island */

static const struct seq_operations onu_seq_ops = {
	.start	= onu_seq_start,
	.next	= onu_seq_next,
	.stop	= onu_seq_stop,
	.show	= onu_seq_show
};

STATIC int onu_proc_open(struct inode *inode, struct file *file)
{
	struct seq_file *s;
	struct proc_file_entry *p;
	struct proc_entry *entry;
	int ret;

	ret = seq_open(file, &onu_seq_ops);
	if (ret)
		return ret;

	s = file->private_data;
	p = kmalloc(sizeof(*p), GFP_KERNEL);

	if (!p) {
		(void)seq_release(inode, file);
		return -ENOMEM;
	}

	entry = pde_data(inode);

	p->callback = entry->callback;
	if (entry->init_callback)
		p->pos = entry->init_callback();
	else
		p->pos = 0;

	s->private = p;

	return 0;
}

STATIC int onu_proc_release(struct inode *inode, struct file *file)
{
	struct seq_file *s;

	s = file->private_data;
	kfree(s->private);

	return seq_release(inode, file);
}

STATIC int onu_seq_single_show(struct seq_file *s, void *v)
{
	struct proc_entry *p = s->private;

	p->single_callback(s);
	return 0;
}

STATIC __attribute__((__noipa__)) int onu_proc_single_open(struct inode *inode, struct file *file)	/* noipa: gpon cpu0 island */
{
	return single_open(file, onu_seq_single_show, pde_data(inode));
}

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): /proc/driver/onu reaches the driver from open (init_callback), read (the seq
   callbacks) and lseek (seq_lseek re-walks them); the reader task is pinned like an ioctl caller. Release only frees the
   seq state and needs no island. */
STATIC int onu_proc_open_island(struct inode *inode, struct file *file)
{
	int r = gpon_island_enter("onu proc open");

	return r ? r : onu_proc_open(inode, file);
}

STATIC int onu_proc_single_open_island(struct inode *inode, struct file *file)
{
	int r = gpon_island_enter("onu proc open");

	return r ? r : onu_proc_single_open(inode, file);
}

STATIC ssize_t onu_proc_read_island(struct file *file, char __user *buf, size_t size, loff_t *ppos)
{
	int r = gpon_island_enter("onu proc read");

	return r ? r : seq_read(file, buf, size, ppos);
}

STATIC loff_t onu_proc_lseek_island(struct file *file, loff_t offset, int whence)
{
	int r = gpon_island_enter("onu proc lseek");

	return r ? r : seq_lseek(file, offset, whence);
}

/*@ #FAITHFUL-PORT(999zzzzy9): /proc/driver/onu/gpe_omci_dl_data, the reader of the OMCI
   software-download window (drv_onu_gpe.c, omci_dl_buffer). Stock omcid enables the accumulator
   ("omci_download_enable=1") and names this file beside "/tmp/image0.img" / "/tmp/image1.img"
   (stock2 omcid strings); through r555 it did not exist here. Oracle: the anonymous .text+0x4b834,
   the seq callback (+0x08) of proc row .data+0x634 {"gpe_omci_dl_data", NULL, cb, NULL}:
     0x4b854  lw   $6,0x2ed4(onu_control+0x10000)      size
     0x4b85c  slt  pos < size (SIGNED), else -1 @0x4b898
     0x4b864  n = size - pos; slti n,0x201; movn: n = n <= 0x200 ? n : 0x200
     0x4b880  seq_write(s, onu_control + 0x10ec0 + pos, n)
     0x4b88c  movz: return seq_write() == 0 ? pos + n : pos
   Raw bytes, no header or formatting, in records of at most 0x200 bytes. A failed seq_write (the
   seq buffer is full) returns pos unchanged, so onu_seq_show re-offers the same record on the
   next read and no byte is skipped. No lock, like the oracle: size is re-read on every record, so
   a concurrent window close can shorten the file but never index past the 0x2010-byte buffer
   (size <= 0x2010: the window API bounds it at 0x2010 and the state machine at < 0x2010). */
static int gpe_omci_dl_data(struct seq_file *s, int pos)
{
	int size = (int)onu_omci_download_size_get();
	int n;

	if (pos >= size)			/*@ oracle @0x4b85c/0x4b860 -> -1 @0x4b898 */
		return -1;
	n = size - pos;				/*@ @0x4b864 */
	if (n > 0x200)				/*@ @0x4b868-0x4b874 */
		n = 0x200;
	if (seq_write(s, onu_omci_download_data_get() + pos, n) == 0)	/*@ @0x4b880 */
		pos += n;			/*@ @0x4b888/0x4b88c: movz on the return */
	return pos;
}

/*@ #FAITHFUL-DEVIATION(pe live view) — DEVIATIONS §B B35, TASKS #498 (user 2026-09-30: "I would love to have some
   insight into the packet engine"), 999zzzzzzzzz96. 7.5.1 has no such view; the live pages' sampler reads it at 1 Hz
   while a page is open. READ-ONLY: no register write, no lock, no sleep, no ioctl slot.
   - PE activity: TSTAT0 (pctrl+0x10) bit 4*pe+vm = 1 "Virtual Machine is in running state", 0 = idle in its idle
     thread's SLEEP (drv_onu_reg_pctrl.h PCTRL_TSTAT0_T<pe><vm>_RUN); one read per second measures nothing (PE_INSIGHT_498
     §2: 0 in 65 of 65 samples under traffic), so this counts "running" over ONU_PE_LIVE_SAMPLES back-to-back reads, for
     the VMs TCTRL0 (pctrl+0x00, EN<pe><vm>) enables. 7.5.1 reads both words in sce_fw_status_get (@0x5e1b0), no write.
   - iqt4_<i>: IQT4 TICK, iqm + 0x30 + 0x20*i, the 32-bit per-ingress-queue "PDU sent to the dispatcher" counter that
     7.5.1's own iqm_dump prints (@0x5a4ac) and gpeiqsg truncates to 8 bits.
   - fsqm_free: OFSC.FSC (fsqm+0x2c), read by 7.5.1's fsqm_dump (@0x5422c). ⛔ Never fsqm+0x60000: that read POPS.
   Why no lock: all four are DIRECT status registers (no select/index write precedes the read, unlike the TMU tables), a
   32-bit load is single-copy atomic, and none has a documented read side effect; the view reads no software state.
   Why no yield: ~0.5-1.6 ms per read (INFERENCE, patch header); window_ticks prints the measured CP0 Count delta. */
#define ONU_PE_LIVE_SAMPLES	4096
#define ONU_PE_LIVE_VM_MASK	0x00777777	/* EN00..EN52 / T00..T52: 6 PEs x VM 0..2 (drv_onu_reg_pctrl.h) */
/*@ #FAITHFUL-DEVIATION(pe live tse sampling) — DEVIATIONS §B B38, TASKS #546 (W638 §11, W653 §1). TSESTAT (pctrl+0xE0) bits
   5:0 = TSE0..5, 1 = RUN, 0 = IDLE (drv_onu_reg_pctrl.h PCTRL_TSESTAT_S<n>); 7.5.1 never reads it (W653 §1.2). Sampled on every
   ONU_PE_LIVE_TSE_EVERY-th iteration of the TSTAT0 loop below, so both cover the same window; the lines are appended after
   every existing line of this file. Read-only: a direct status register, no documented read effect. */
#define ONU_PE_LIVE_TSE_EVERY	4	/* power of two: one TSESTAT read per 4 TSTAT0 reads => 1024 per window */
#define ONU_PE_LIVE_TSE_MASK	0x3f	/* PCTRL_TSESTAT_S0..S5 */
#define ONU_PE_LIVE_TSE_N	6

STATIC void onu_pe_live_dump(struct seq_file *s)
{
	uint16_t cnt[24] = { 0 };	/* index = TSTAT0 bit; the highest valid bit is 22 (T52) */
	uint32_t en = 0, t0 = 0, t1 = 0, n, run, i;
	/*@ #FAITHFUL-DEVIATION(pe live tse sampling) — B38: index = TSESTAT bit, __ffs of a value masked to 0x3f => 0..5 */
	uint16_t tse_idle[ONU_PE_LIVE_TSE_N] = { 0 };
	uint32_t tse_n = 0, tse_and = ONU_PE_LIVE_TSE_MASK, tse_or = 0, tse;

	if (pctrl != NULL && sys_gpe_hw_is_activated(SYS_GPE_ACT_PE0_SET)) {
		en = pctrl_r32(tctrl0) & ONU_PE_LIVE_VM_MASK;
		t0 = get_cp0_count();
		for (n = 0; n < ONU_PE_LIVE_SAMPLES; n++) {
			run = pctrl_r32(tstat0) & en;
			while (run) {
				cnt[__ffs(run)]++;
				run &= run - 1;
			}
			if ((n & (ONU_PE_LIVE_TSE_EVERY - 1)) == 0) {
				tse = pctrl_r32(tsestat) & ONU_PE_LIVE_TSE_MASK;
				tse_and &= tse;
				tse_or |= tse;
				tse_n++;
				tse ^= ONU_PE_LIVE_TSE_MASK;	/* the IDLE bits */
				while (tse) {
					tse_idle[__ffs(tse)]++;
					tse &= tse - 1;
				}
			}
		}
		t1 = get_cp0_count();
		seq_printf(s, "samples=%u\nwindow_ticks=%u\ntctrl0=0x%08x\n",
			   ONU_PE_LIVE_SAMPLES, t1 - t0, en);
		for (i = 0; i < ARRAY_SIZE(cnt); i++)
			if (en & (1U << i))
				seq_printf(s, "pe%u_vm%u=%u\n", i >> 2, i & 3, cnt[i]);
	} else {
		seq_printf(s, "samples=0\n");
	}

	if (iqm != NULL && sys_gpe_hw_is_activated(SYS_GPE_ACT_IQM_SET))
		for (i = 0; i < ARRAY_SIZE(iqm->iqt); i++)
			seq_printf(s, "iqt4_%u=%u\n", i, iqm_r32(iqt[i].iqt4));

	if (fsqm != NULL && sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET))
		seq_printf(s, "fsqm_free=%u\n",
			   (fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET);

	/*@ #FAITHFUL-DEVIATION(pe live tse sampling) — B38: appended after every existing line (W653 §1.1); absent when the
	   PCTRL loop did not run. */
	if (tse_n) {
		seq_printf(s, "tse_samples=%u\ntsestat_and=0x%02x\ntsestat_or=0x%02x\n",
			   tse_n, tse_and, tse_or);
		for (i = 0; i < ONU_PE_LIVE_TSE_N; i++)
			seq_printf(s, "tse%u_idle=%u\n", i, tse_idle[i]);
	}

	/*@ #FAITHFUL-DEVIATION(fsqm peak ratchet) — DEVIATIONS §B B40 (W653 §3.1): the FSQT4 ratchet's snapshot, taken
	   under fsqm_peak_lock; software state, so printed whenever the FSQM block is mapped */
	if (fsqm != NULL) {
		struct fsqm_peak pk;

		fsqm_peak_get(&pk);
		seq_printf(s, "fsqm_peak_state=%u\nfsqm_pool=%u\nfsqm_min_free=%u\nfsqm_peak_used=%u\n"
			   "fsqm_threshold=%u\nfsqm_t4u_irqs=%u\nfsqm_t4u_unconfirmed=%u\nfsqm_peak_arms=%u\n",
			   pk.state, pk.pool, pk.min_free, pk.pool - pk.min_free, pk.threshold, pk.irqs,
			   pk.unconfirmed, pk.arms);
	}
}

/*@ #FAITHFUL-DEVIATION(gtc alarm view) — DEVIATIONS §B B39, TASKS #546 (W638 §7, W653 §2): /proc/driver/onu/gtc_alarm.
   The PLOAM alarm word is read once, as gtc_alarm_get reads it (READ_ONCE, no lock); onu_control[0] like every view here. */
STATIC void onu_gtc_alarm_dump(struct seq_file *s)
{
	const struct ploam_context *p = &onu_control[0].ploam_ctx;

	gtc_ll_alarm_view(s, READ_ONCE(p->alarm));
	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39, TASKS #626: the start-offset scheme detector's state (oracle ploam_ctx
	   +0x6ea latch, +0x6ec/+0x6f0 early/late this COUNTER interval, +0x6f4/+0x6f8 the previous one): what the O5
	   Deactivate_ONU-ID handler will sum. Plain loads, no lock, as every view here. */
	seq_printf(s, "bwm_early_cur=%u\nbwm_late_cur=%u\nbwm_early_prev=%u\nbwm_late_prev=%u\nstart_offset_enable=%u\n",
		   READ_ONCE(p->bwm_early_cur), READ_ONCE(p->bwm_late_cur), READ_ONCE(p->bwm_early_prev),
		   READ_ONCE(p->bwm_late_prev), (uint32_t)READ_ONCE(p->start_offset_enable));
	ploam_soe_view(s, &onu_control[0]);	/*@ #FAITHFUL-DEVIATION(start offset in O5) — B64: the mode, the rule, the last change */
}

/*@ #FAITHFUL-DEVIATION(lof events) — W983, DEVIATIONS §B B53: /proc/driver/onu/lof_events, ours only, read-only. One line per
   event, oldest first, every time in seconds on CLOCK_MONOTONIC (the pon_watch step trace's clock; omci_ngd's events.json
   mono_ms / 1000). A record carries the CP0 Count and jiffies of its moment; here the Count's age is converted at its
   nominal rate (mips_hpt_frequency) and jiffies resolve its 32-bit wrap — so a record N seconds old is placed within
   N x the NTP frequency correction of the kernel's own CLOCK_MONOTONIC (at most 500 ppm). Memory only: no register,
   no driver lock; a slot a writer is inside is retried, then skipped. */
static const char *const onu_lofev_ds_name[] = {
	"unknown", "Upstream_Overhead", "Serial_Number_Mask", "Assign_ONU-ID", "Ranging_Time", "Deactivate_ONU-ID",
	"Disable_Serial_Number", "Configure_VP/VC", "Encrypted_Port-ID", "Request_Password", "Assign_Alloc-ID",
	"No_Message", "POPUP", "Request_Key", "Configure_Port-ID", "Physical_Equipment_Error", "Change_Power_Level",
	"PST", "BER_Interval", "Key_Switching_Time", "Extended_Burst_Length", "PON-ID", "Swift_POPUP",
	"Ranging_Adjustment"
};
struct onu_lofev_clk {
	u64 now_ns;		/* ktime_get_ns() */
	uint32_t cnt;		/* the CP0 Count at that moment */
	uint32_t jif;		/* jiffies at that moment */
	uint32_t hz;		/* the Count's rate */
	u64 wrap_ns;		/* the Count's period: 2^32 / hz */
};
STATIC u64 onu_lofev_ns(const struct onu_lofev_clk *k, const struct onu_lofev_t *t)
{
	const u64 fine = div_u64((u64)(uint32_t)(k->cnt - t->cnt) * NSEC_PER_SEC, k->hz);
	const int32_t dj = (int32_t)(k->jif - t->jif);	/* a record cannot be newer: a tick read apart counts as 0 */
	const u64 coarse = dj > 0 ? (u64)dj * (NSEC_PER_SEC / HZ) : 0;
	u64 age = fine;

	/* the Count wrapped (every 2^32 / hz s): jiffies say how many times */
	if (coarse > fine + k->wrap_ns / 2)
		age += div64_u64(coarse - fine + k->wrap_ns / 2, k->wrap_ns) * k->wrap_ns;
	return age < k->now_ns ? k->now_ns - age : 0;
}
STATIC void onu_lofev_put_t(struct seq_file *s, const char *pre, const u64 ns)
{
	uint32_t rem;
	const u64 sec = div_u64_rem(ns, NSEC_PER_SEC, &rem);

	seq_printf(s, "%s%llu.%06u", pre, (unsigned long long)sec, rem / 1000);
}
/* copy one slot by assignment (a constant size); false = an empty slot, or a writer kept it busy for 8 tries */
#define onu_lofev_copy(dst, src) ({                                   \
	bool ok_ = false;                                                  \
	int i_;                                                            \
	for (i_ = 0; i_ < 8; i_++) {                                       \
		const uint32_t v_ = READ_ONCE((src)->ver);                     \
		if (v_ & 1) {                                                  \
			cpu_relax();                                               \
			continue;                                                  \
		}                                                              \
		smp_rmb();                                                     \
		*(dst) = *(src);                                               \
		smp_rmb();                                                     \
		if (READ_ONCE((src)->ver) == v_) {                             \
			ok_ = (dst)->num != 0;                                     \
			break;                                                     \
		}                                                              \
	}                                                                  \
	ok_;                                                               \
})
STATIC void onu_lof_events_dump(struct seq_file *s)
{
	struct onu_lofev *x = kmalloc(sizeof(*x), GFP_KERNEL);
	struct onu_lofev_clk k;
	uint32_t ln, pn, fn, lo, i, a, b, f, c0, c1, j;
	int tries;

	if (!x) {
		seq_puts(s, "lof_events: out of memory\n");
		return;
	}
	k.hz = mips_hpt_frequency;
	if (!k.hz) {
		seq_puts(s, "lof_events: the CPU counter rate is unknown, so no time can be given\n");
		kfree(x);
		return;
	}
	k.wrap_ns = div_u64((u64)NSEC_PER_SEC << 32, k.hz);
	/* "now" on both clocks, from reads no interrupt split by more than 50 us */
	for (tries = 0; ; tries++) {
		c0 = read_c0_count();
		k.now_ns = ktime_get_ns();
		j = (uint32_t)jiffies;
		c1 = read_c0_count();
		if (c1 - c0 <= k.hz / 20000 || tries == 3)
			break;
	}
	k.cnt = c0 + (c1 - c0) / 2;
	k.jif = j;

	ln = READ_ONCE(onu_lofev.lof_n);
	lo = READ_ONCE(onu_lofev.lof_open);
	pn = READ_ONCE(onu_lofev.ploam_n);
	fn = READ_ONCE(onu_lofev.fsm_n);
	for (i = 0; i < ONU_LOFEV_LOF_N; i++)
		if (!onu_lofev_copy(&x->lof[i], &onu_lofev.lof[i]))
			x->lof[i].num = 0;
	for (i = 0; i < ONU_LOFEV_PLOAM_N; i++)
		if (!onu_lofev_copy(&x->ploam[i], &onu_lofev.ploam[i]))
			x->ploam[i].num = 0;
	for (i = 0; i < ONU_LOFEV_FSM_N; i++)
		if (!onu_lofev_copy(&x->fsm[i], &onu_lofev.fsm[i]))
			x->fsm[i].num = 0;

	onu_lofev_put_t(s, "clock=monotonic now=", k.now_ns);
	seq_printf(s, " drv_ms=%u count_hz=%u lof=%u lof_open=%u ploam=%u fsm=%u\n",
		   (uint32_t)IFXOS_ElapsedTimeMSecGet(0), k.hz, ln, lo, pn, fn);

	/* the three rings, each oldest first, merged by time */
	a = ln > ONU_LOFEV_LOF_N ? ln - ONU_LOFEV_LOF_N : 0;
	b = pn > ONU_LOFEV_PLOAM_N ? pn - ONU_LOFEV_PLOAM_N : 0;
	f = fn > ONU_LOFEV_FSM_N ? fn - ONU_LOFEV_FSM_N : 0;
	for (;;) {
		const struct onu_lofev_lof *el = NULL;
		const struct onu_lofev_ploam *ep = NULL;
		const struct onu_lofev_fsm *ef = NULL;
		u64 tl = 0, tp = 0, tf = 0;

		while (a < ln && x->lof[a & (ONU_LOFEV_LOF_N - 1)].num != a + 1)
			a++;
		while (b < pn && x->ploam[b & (ONU_LOFEV_PLOAM_N - 1)].num != b + 1)
			b++;
		while (f < fn && x->fsm[f & (ONU_LOFEV_FSM_N - 1)].num != f + 1)
			f++;
		if (a < ln) {
			el = &x->lof[a & (ONU_LOFEV_LOF_N - 1)];
			tl = onu_lofev_ns(&k, &el->first);
		}
		if (b < pn) {
			ep = &x->ploam[b & (ONU_LOFEV_PLOAM_N - 1)];
			tp = onu_lofev_ns(&k, &ep->t);
		}
		if (f < fn) {
			ef = &x->fsm[f & (ONU_LOFEV_FSM_N - 1)];
			tf = onu_lofev_ns(&k, &ef->t);
		}
		if (el && (!ep || tl <= tp) && (!ef || tl <= tf)) {
			onu_lofev_put_t(s, "", tl);
			seq_printf(s, " lof dsistat=0x%08x dsstat=0x%08x state=O%u seen=%u",
				   el->dsistat, el->dsstat, (uint32_t)el->state, (uint32_t)el->seen);
			if (el->cleared)
				onu_lofev_put_t(s, " clear=", onu_lofev_ns(&k, &el->clear));
			else
				seq_puts(s, " clear=open");
			seq_puts(s, "\n");
			a++;
		} else if (ep && (!ef || tp <= tf)) {
			onu_lofev_put_t(s, "", tp);
			if (ep->kind)
				seq_printf(s, " ploam ring_reset state=O%u\n", (uint32_t)ep->msg_id);
			else
				seq_printf(s, " ploam id=%u(%s) onu=%u rep=%u\n", (uint32_t)ep->msg_id,
					   ep->msg_id < ARRAY_SIZE(onu_lofev_ds_name) ? onu_lofev_ds_name[ep->msg_id] : "unknown",
					   (uint32_t)ep->onu_id, (uint32_t)ep->rep);
			b++;
		} else if (ef) {
			onu_lofev_put_t(s, "", tf);
			seq_printf(s, " fsm O%u>O%u drv_ms=%u pid=%d", (uint32_t)ef->prev, (uint32_t)ef->curr,
				   ef->elapsed_msec, ef->pid);
			if (ef->in_thr) {
				/* the pass began (t.cnt - thr_cnt) Count ticks before the change it made (one pass: far below a wrap) */
				const u64 back = div_u64((u64)(uint32_t)(ef->t.cnt - ef->thr_cnt) * NSEC_PER_SEC, k.hz);

				onu_lofev_put_t(s, " thread_start=", back < tf ? tf - back : 0);
			}
			else
				seq_puts(s, " thread_start=-");
			if (ef->in_ds)
				seq_printf(s, " dsistat=0x%08x dsstat=0x%08x", ef->ds_dsistat, ef->ds_dsstat);
			seq_puts(s, "\n");
			f++;
		} else {
			break;
		}
	}
	kfree(x);
}

/*@ #FAITHFUL-DEVIATION(host lane counters) — DEVIATIONS §B B56, W1338 (TASKS #784): /proc/driver/onu/host_lane, ours only, read-only, memory only
   (lan_host_lane_get, drv_onu_lan.c): the host lane's poll, rate, AN enable as last written, last sync reading, the SERDES
   poll's AN decision, and the since-load counters. One key=value per line. onu_control[0] like every view here. */
STATIC void onu_host_lane_dump(struct seq_file *s)
{
	static const char *const poll[] = { "none", "serdes", "sgmii", "fixed" };
	static const char *const dec[] = { "none", "pending", "page", "fallback" };
	struct lan_host_lane h;

	lan_host_lane_get(&onu_control[0], &h);
	seq_printf(s, "port=%d\npoll=%s\nspeed=%s\nan=%s\nin_sync=%s\ndecision=%s\n", (int)h.port,
		   h.poll < ARRAY_SIZE(poll) ? poll[h.poll] : "none",
		   h.speed == LAN_MODE_SPEED_1000 ? "1000" : h.speed == LAN_MODE_SPEED_2500 ? "2500" : "auto",
		   h.an < 0 ? "unset" : h.an ? "on" : "off",
		   h.in_sync < 0 ? "unknown" : h.in_sync ? "yes" : "no",
		   h.decision < ARRAY_SIZE(dec) ? dec[h.decision] : "none");
	seq_printf(s, "polls=%u\nsync_losses=%u\nrekicks=%u\nrate_switches=%u\nbringups=%u\nan_pages=%u\nan_fallbacks=%u\n"
		   "sgmii_swaps=%u\n", h.polls, h.sync_losses, h.rekicks, h.rate_switches, h.bringups, h.an_pages,
		   h.an_fallbacks, h.sgmii_swaps);
	/*@ #FAITHFUL-DEVIATION(host lane sync confirm) — B62 + (host lane rx errors) — B63, W1437 part SG: the committed link,
	   the look state, and how long the losses lasted — loss_gone_* = an up lane's losses over before the link was taken
	   down (by the second read, then by the look k ms after the reading), loss_down_* = the confirmed ones by how long
	   sync stayed away (loss_down_open = one still open); rx_code_errors = 8b/10b receive errors summed by the polls
	   (rx_code_errors_full = polls that found the counter saturated at 255: the sum is then a lower bound). */
	{
		static const char *const look[] = { "none", "confirming", "down" };
		unsigned int i;

		seq_printf(s, "link=%s\nlook=%s\nlooks=%u\nloss_gone_reread=%u\n",
			   h.link < 0 ? "unknown" : h.link ? "up" : "down",
			   h.look < ARRAY_SIZE(look) ? look[h.look] : "none", h.looks, h.loss_gone[0]);
		for (i = 1; i < LAN_HOST_LANE_GONE_N; i++)
			seq_printf(s, "loss_gone_%ums=%u\n", (unsigned int)h.loss_gone_ms[i], h.loss_gone[i]);
		/*@ #FAITHFUL-DEVIATION(host lane fallback resume) — B65, W1438 part LR: fallback_resumes = links given back at once
		   after a loss because the session's decision was the fallback and the partner sent no page in it.
		   (host lane counters) — B56, W1438 part LR2: an_first_try = the try that read the link session's first AN page
		   (0 none yet, 1..5), an_first_look = 1 when a look read it before that try */
		seq_printf(s, "loss_down_1s=%u\nloss_down_10s=%u\nloss_down_longer=%u\nloss_down_open=%u\n"
			   "rx_code_errors=%u\nrx_code_errors_full=%u\nfallback_resumes=%u\nan_first_try=%u\nan_first_look=%u\n",
			   h.loss_down[0], h.loss_down[1], h.loss_down[2], (unsigned int)h.loss_down_open, h.rx_code_errors,
			   h.rx_code_errors_full, h.fallback_resumes, (unsigned int)h.an_first_try, (unsigned int)h.an_first_look);
	}
}

static struct proc_entry proc_entries[] = {
	{"version",		onu_proc_version_get, NULL, NULL},
	{"status",		onu_proc_status_get, NULL, NULL},
	{"eim",			eim_dump, NULL, NULL},
	{"sys",			sys_dump, NULL, NULL},
	{"octrlg",		octrlg_dump, NULL, NULL},
	{"octrlg_table",	octrlg_table_dump, NULL, NULL},
	{"octrll",		octrll_dump, NULL, NULL},
	{"ictrlg",		ictrlg_dump, NULL, NULL},
	{"ictrlg_table",	ictrlg_table_dump, NULL, NULL},
	{"ictrll",		ictrll_dump, NULL, NULL},
	{"fsqm",		fsqm_dump, NULL, NULL},
	{"fsqm_llt",		NULL, fsqm_llt, NULL},
	{"fsqm_rcnt",		NULL, fsqm_rcnt, NULL},
	{"iqm",			iqm_dump, NULL, NULL},
	{"ssb",			ssb_dump, NULL, NULL},
	{"gpearb",		gpearb_dump, NULL, NULL},
	{"sce",			sce_dump, NULL, NULL},
	{"merge",		merge_dump, NULL, NULL},
	{"tmu",			tmu_dump, NULL, NULL},
	{"tmu_eqt",		tmu_eqt_dump, NULL, NULL},
	{"tmu_ept",		tmu_ept_dump, NULL, NULL},
	{"tmu_sbit",		tmu_sbit_dump, NULL, NULL},
	{"tmu_sbot",		tmu_sbot_dump, NULL, NULL},
	{"tmu_tbst",		tmu_tbst_dump, NULL, NULL},
	{"tmu_ppt",		NULL, tmu_ppt_dump, tmu_ppt_dump_start},
	{"tbm",			tbm_dump, NULL, NULL},
	/*@ #FAITHFUL-PORT: the oracle registers these two in its own dump registry at
	   .data+0x224 ("gpe_gem_port") and .data+0x238 ("gpe_gem_port_cnt"), immediately
	   BEFORE its "gpe_table" entry at .data+0x24c — so this is the oracle's own order. */
	{"gpe_gem_port",	gpe_gem_port_dump, NULL, NULL},
	{"gpe_gem_port_cnt",	gpe_gem_port_counters_dump, NULL, NULL},
	{"gpe_table",		gpe_table_dump, NULL, NULL},
	{"gpe_dsgem",		gpe_table_dsgem, NULL, NULL},
	{"gpe_usgem",		gpe_table_usgem, NULL, NULL},
	{"gpe_fidhash",		gpe_table_fidhash, NULL, NULL},
	{"gpe_fidass",		gpe_table_fidass, NULL, NULL},
	{"gpe_fidassmasked",	gpe_table_fidassmasked, NULL, NULL},	/* after gpe_fidass  */
	/*@ #FAITHFUL-PORT(473 proc registry order) — 999zzzzzzzzz88992, W614 §B.2 step 10: 7.5.1's rows 34-66
	   (.data+0x1c + 0x14*row), in its order; rows 0-33 above and 67-82 below already were. */
	{"gpe_tagg",		gpe_table_tagg, NULL, NULL},
	{"gpe_vlan",		gpe_table_vlan, NULL, NULL},
	{"gpe_extvlan",		gpe_table_extvlan, NULL, NULL},
	{"gpe_vlanrule",	gpe_table_vlanrule, NULL, NULL},
	{"gpe_vlantreatment",	gpe_table_vlantreatment,NULL, NULL},
	{"gpe_shortfwdhash",	gpe_table_shortfwdhash, NULL, NULL},
	{"gpe_l4filter",	gpe_table_l4filter, NULL, NULL},
	{"gpe_shortfwdmac",	gpe_table_shortfwdmac, NULL, NULL},
	{"gpe_shortfwdmacalt",	gpe_table_shortfwdmacalt, NULL, NULL},
	{"gpe_shortfwdmacmc",	gpe_table_shortfwdmacmc, NULL, NULL},
	{"gpe_shortfwdipv4",	gpe_table_shortfwdipv4, NULL, NULL},
	{"gpe_shortfwdipv4mc",	gpe_table_shortfwdipv4mc, NULL, NULL},
	{"gpe_ipv6reducthash",	gpe_table_ipv6reducthash, NULL, NULL},
	{"gpe_ipv6reduct",	gpe_table_ipv6reduct, NULL, NULL},
	{"gpe_aclfltlane0",	gpe_table_aclfltlane0, NULL, NULL},
	{"gpe_aclfltlane1",	gpe_table_aclfltlane1, NULL, NULL},
	{"gpe_aclfltlane2",	gpe_table_aclfltlane2, NULL, NULL},
	{"gpe_aclfltlane3",	gpe_table_aclfltlane3, NULL, NULL},
	{"gpe_dsmcipv4",	gpe_table_dsmcipv4, NULL, NULL},
	{"gpe_learnlim",	gpe_table_learnlim, NULL, NULL},
	{"gpe_exp",		gpe_table_exp, NULL, NULL},
	{"gpe_ethertype_exp",	gpe_table_ethertype_exp, NULL, NULL},
	{"gpe_vlan_start_id",	gpe_table_vlan_start_id, NULL, NULL},
	{"gpe_macfilter",	gpe_table_macfilter, NULL, NULL},
	{"gpe_copcounter",	gpe_table_counter, NULL, NULL},
	{"gpe_bridgeport",	gpe_table_bridgeport, NULL, NULL},
	{"gpe_pmapper",		gpe_table_pmapper, NULL, NULL},
	{"gpe_lanport",		gpe_table_lanport, NULL, NULL},
	{"gpe_lanport_general",	gpe_table_lanport_general, NULL, NULL},
	{"gpe_lanport_vlan",	gpe_table_lanport_vlan, NULL, NULL},
	{"gpe_lanport_acc_ctrl", gpe_table_lanport_acc_ctrl, NULL, NULL},
	{"gpe_lanport_tfc_mgmt", gpe_table_lanport_tfc_mgmt, NULL, NULL},
	{"gpe_lanport_oam",	gpe_table_lanport_oam, NULL, NULL},
	{"gpe_pcpdec",		gpe_table_pcpdec, NULL, NULL},
	{"gpe_dscpdec",		gpe_table_dscpdec, NULL, NULL},
	{"gpe_pcpenc",		gpe_table_pcpenc, NULL, NULL},
	{"gpe_dscpenc",		gpe_table_dscpenc, NULL, NULL},
	{"gpe_redir",		gpe_table_redir, NULL, NULL},
	/*@ #FAITHFUL-PORT(999zzzzy9): no "gpe_aclfilt" row — 7.5.1 has no such string or dump (a 4.5.0 leftover);
	   its ACL filter views are the four gpe_aclfltlane0..3 rows above. */
	{"gpe_bridge",		gpe_table_bridge, NULL, NULL},
	{"gpe_const",		gpe_table_const, NULL, NULL},
	{"gpe_status",		gpe_table_status, NULL, NULL},
	{"gpe_ethfilter",	gpe_table_ethertype_filter, NULL, NULL},
	{"gtc",			gtc_dump, NULL, NULL},
	{"gpe_enqueue",		gpe_table_enqueue, NULL, NULL},
	/*@ #FAITHFUL-PORT(999zzzzy9): oracle row .data+0x634, between gpe_enqueue (+0x620) and
	   ssb_statistics (+0x648); a seq (+0x08) callback, no single or init callback. */
	{"gpe_omci_dl_data",	NULL, gpe_omci_dl_data, NULL},
	/*@ the SSB self-test's four reporters — the LAST four rows of the oracle's dump table too
	   (.data+0x648..+0x684, right after gpe_omci_dl_data @+0x634 -- #FAITHFUL-PORT(999zzzzy9));
	   #FAITHFUL-999zzzzs2 (#376) */
	{"ssb_statistics",	ssb_statistics_dump, NULL, NULL},
	{"ssb_checked",		ssb_checked_dump, NULL, NULL},
	{"ssb_errors",		ssb_errors_dump, NULL, NULL},
	{"ssb_rar",		ssb_rar_dump, NULL, NULL},
	/*@ #FAITHFUL-DEVIATION(gtc latch shadow) — DEVIATIONS §B, user D4 (W410 G-03): the one
	   ours-only row, LAST so every oracle row keeps its registry order (the oracle has "gtc"
	   alone). "gtc" no longer consumes the clear-on-read latches or the BW-map trace; this
	   entry keeps the oracle's one-shot view. Same S_IFREG | S_IRUGO as every entry
	   (onu_proc_entry_create). */
	{"gtc_clear",		gtc_dump_clear, NULL, NULL},
	/*@ #FAITHFUL-DEVIATION(pe live view) — DEVIATIONS §B B35 (#498): ours only, a read-only sampling view; LAST so
	   every oracle row keeps its registry order. S_IFREG | S_IRUGO like every row (onu_proc_entry_create). */
	{"pe_live",		onu_pe_live_dump, NULL, NULL},
	{"cop_trace",		cop_trace_proc_dump, NULL, NULL},	/*@ #599 W773 §4.6 */
	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — DEVIATIONS §B B39 (#546): ours only, read-only; LAST so every oracle row
	   keeps its registry order. S_IFREG | S_IRUGO like every row (onu_proc_entry_create). */
	{"gtc_alarm",		onu_gtc_alarm_dump, NULL, NULL},
	/*@ #FAITHFUL-DEVIATION(tcont grant view) — DEVIATIONS §B B41 (#546): ours only, read-only, SLEEPS ~64-130 ms per read
	   (drv_onu_ll_gtc.c); LAST so every oracle row keeps its registry order. S_IFREG | S_IRUGO like every row. */
	{"tcont_grant",		gtc_ll_tcont_grant_view, NULL, NULL},
	/*@ #FAITHFUL-DEVIATION(lof events) — DEVIATIONS §B B53 (W983): ours only, read-only, memory only; LAST so every oracle row keeps
	   its registry order. S_IFREG | S_IRUGO like every row (onu_proc_entry_create). */
	{"lof_events",		onu_lof_events_dump, NULL, NULL},
	/*@ #FAITHFUL-DEVIATION(host lane counters) — DEVIATIONS §B B56 (W1338): ours only, read-only, memory only; LAST so every oracle row keeps its
	   registry order. S_IFREG | S_IRUGO like every row (onu_proc_entry_create). */
	{"host_lane",		onu_host_lane_dump, NULL, NULL},
	/*@ #FAITHFUL-DEVIATION(pon shared load) — DEVIATIONS §B: ours only, the shared fibre's load as raw cumulative counters
	   (drv_onu_pon_load.c), totals only; LAST so every oracle row keeps its registry order. S_IFREG | S_IRUGO like every row. */
	{"pon_load",		onu_pon_load_dump, NULL, NULL}
};

STATIC void onu_proc_entry_create(struct proc_dir_entry *parent_node,
				  struct proc_entry *proc_entry)
{
		memset(&proc_entry->ops, 0, sizeof(struct proc_ops));

	if (proc_entry->single_callback) {
		proc_entry->ops.proc_open = onu_proc_single_open_island;
		proc_entry->ops.proc_release = single_release;
	} else {
		proc_entry->ops.proc_open = onu_proc_open_island;
		proc_entry->ops.proc_release = onu_proc_release;
	}

	proc_entry->ops.proc_read = onu_proc_read_island;
	proc_entry->ops.proc_lseek = onu_proc_lseek_island;

	proc_create_data(proc_entry->name,
			 (S_IFREG | S_IRUGO),
			 parent_node, &proc_entry->ops, proc_entry);
}

/**
   Initialize and install the proc entry

   \return
   -1 or 0 on success

   \remarks
   Called by the kernel.
*/
STATIC int onu_proc_install(void)
{
	struct proc_dir_entry *driver_proc_node;

	driver_proc_node = proc_mkdir("driver/" ONU_NAME, NULL);
	if (driver_proc_node != NULL) {
		int i;
		for (i = 0; i < ARRAY_SIZE(proc_entries); i++)
			onu_proc_entry_create(driver_proc_node,
					      &proc_entries[i]);
	} else {
		ONU_DEBUG_ERR("cannot create proc entry");
		return -1;
	}
	return 0;
}
#endif

/* As long as the idx is different from different interrupt calls
   we may not protect this function from concurrent
   interrupts to minimize the time where interrupts are disabled. */
STATIC __always_inline uint32_t isr_statistics_update(int idx, uint32_t start)
{
	/*@ #FAITHFUL-999zzzzv2 (W361 §1): every irq_tbl thread_fn times its own work in CP0-Count ticks -- `mfc0 $x,$9'
	   at entry and after the work, `subu' (u32, modular), then `sltu old,dt' / `beqz' / `sw dt,+0x14',
	   i.e. store iff dt > old, unsigned and strict; no count, sum, min or last value is kept. Returns dt
	   so the gtc_ds thread feeds the SAME interval to its per-state slot (one subu @0x4ab58, two max
	   updates). Always inlined, so each thread_fn carries its own CP0 pair as the oracle's do. */
	const uint32_t dt = get_cp0_count() - start;

	if (dt > onu_irq_tbl[idx].max_ticks)
		onu_irq_tbl[idx].max_ticks = dt;
	return dt;
}

/*@ #FAITHFUL-DEVIATION(lof events) — W983, DEVIATIONS §B B53: the store of drv_onu_api.h, and the primary's loss-of-frame
   EPISODE record, made after its last register access (the quiesce) from the two reads the pass already made and the
   pass's stamp (pass_t, taken at the drain's entry: this function itself reads no Count — gate 2he). An
   episode opens at the first pass that reads DSISTAT_1.GTCLOF set and closes at the first pass that reads it clear again
   (the thread acknowledged it and it did not latch again); the passes in between only count. Memory only. */
struct onu_lofev onu_lofev;

static __always_inline void onu_lofev_primary_note(const struct onu_control *c)
{
	const uint32_t dsistat = onu_lofev.dsistat_rd;
	struct onu_lofev_lof *e = &onu_lofev.lof[(onu_lofev.lof_n - 1) & (ONU_LOFEV_LOF_N - 1)];

	if (dsistat & GTC_DSISTAT_1_GTCLOF) {
		if (!onu_lofev.lof_open) {
			const uint32_t n = onu_lofev.lof_n++;

			e = &onu_lofev.lof[n & (ONU_LOFEV_LOF_N - 1)];
			onu_lofev_wbegin(&e->ver);
			e->num = n + 1;
			e->first = onu_lofev.pass_t;
			e->clear.cnt = 0;
			e->clear.jif = 0;
			e->cleared = 0;
			e->dsistat = dsistat;
			e->dsstat = onu_lofev.dsstat_rd;
			e->seen = 1;
			e->state = (uint8_t)c->ploam_ctx.curr_state;
			onu_lofev_wend(&e->ver);
			onu_lofev.lof_open = 1;
		} else if (e->seen != 0xffff) {
			onu_lofev_wbegin(&e->ver);
			e->seen++;
			onu_lofev_wend(&e->ver);
		}
	} else if (onu_lofev.lof_open) {
		onu_lofev_wbegin(&e->ver);
		e->clear = onu_lofev.pass_t;
		e->cleared = 1;
		onu_lofev_wend(&e->ver);
		onu_lofev.lof_open = 0;
	}
}

/*@ #FAITHFUL-999zzzzs7 (W315 §2 / §7): THE gtc_ds HARD-IRQ PRIMARY — ORACLE anon@0x4abac (0x48 B, zero
   conditional branches, three jals, returns literal 2 = IRQ_WAKE_THREAD unconditionally):
       4abbc  jal onu_gtc_ds_ploam_handle      ; drain the FIFO into the ring, ack RXDAT
       4abc4  jal onu_synce_gtc_lof_handle     ; LOF (DSISTAT_1 bit 6)
       4abd8  jal gtc_downstream_imask_set     ; a0 = cached dsimask & 1 (andi @0x4abdc) — quiesce
   The thread half (onu_isr_gtc_ds below, oracle anon@0x4ab10) then runs onu_gtc_ds_handle and
   RESTORES the full mask. Between the two, DSIMASK_1 is RXDAT-only, so a fresh PLOAM can still
   interrupt and be drained here while every alarm source waits for the thread; that is why the
   split line is registered WITHOUT IRQF_ONESHOT (see the table header).
   ⚠ This runs in hard-IRQ context. Its closure is udelay/printk/timers/MMIO only (see
   onu_gtc_ds_ploam_handle's header); anything that sleeps belongs in onu_isr_gtc_ds. */
STATIC irqreturn_t onu_isr_gtc_ds_primary(int irq, void *ctrl)
{
	struct onu_control *c = (struct onu_control *)ctrl;

	(void)onu_gtc_ds_ploam_handle(c);			/*@ @0x4abbc */
	onu_synce_gtc_lof_handle(c);				/*@ @0x4abc4 */
	gtc_downstream_imask_set(c->ploam_ctx.dsimask &
				 GTC_DSIMASK_1_RXDAT);		/*@ @0x4abd8, andi 0x1 @0x4abdc */
	onu_lofev_primary_note(c);	/*@ #FAITHFUL-DEVIATION(lof events) — B53: memory only, after the last register access */
	return IRQ_WAKE_THREAD;					/*@ literal 2 @0x4abe8 */
}

STATIC irqreturn_t onu_isr_gtc_ds(int irq, void *ctrl)
{
	struct onu_control *c = (struct onu_control *)ctrl;
	uint32_t t, state, dt;

	/*@ #FAITHFUL-FIX(ploam loss o1 in thread) — DEVIATIONS §C (W1436 part DF item 6): the O5 → O1 change 7.5.1's primary
	   makes in hard IRQ when the PLOAM FIFO overflowed, made here, BEFORE this pass's clock and state sample: 7.5.1's
	   thread starts after its primary returned, i.e. with the change already made and its time not counted. */
	onu_gtc_ds_ploam_loss_handle(c);

	t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: @0x4ab28 */
	/*@ #FAITHFUL-999zzzzv2 (W361 §3.2): the PLOAM state AS IT WAS WHEN THE THREAD STARTED -- the oracle loads
	   ctrl+0xE9A0 in the delay slot of `jal onu_gtc_ds_handle' (@0x4ab3c) into a callee-saved register,
	   so a transition made by the handler does not move the sample. */
	state = (uint32_t)c->ploam_ctx.curr_state;

	/*@ #FAITHFUL-DEVIATION(lof events) — B53: this pass's start (the Count read above — no other clock: gate 2he) and its
	   task, memory only */
	onu_lofev.thr_task = current;
	onu_lofev.thr_cnt = t;

	/* runs as the line's thread_fn (process context) -- no local_irq_save */
	onu_gtc_ds_handle(c, ONU_MAX_TIMER);

	/*@ #FAITHFUL-PORT (patch 999g): COMMIT THE DSIMASK SHADOW AFTER THE FSM HAS RUN.
	   ORACLE, the thread half of the split DS interrupt @0x4ab10:
	       4ab38  jal onu_gtc_ds_handle          ; a1 = 8 == ONU_MAX_TIMER (@0x4ab34)
	       4ab40  jal gtc_downstream_imask_set
	       4ab44  lw  $4, -0xf8c($16)            ; DELAY SLOT: a0 = ploam_ctx->dsimask
	   ⚠⚠ WITHOUT THIS, PATCH 999g's REMOVAL OF THE PUSH FROM fsm_o5_ber_interval_handle
	   WOULD BE A SILENT REGRESSION. Every per-message handler that touches ctx+0x6d4 sets
	   the SHADOW only and relies on its caller to commit it; the oracle has that commit on
	   BOTH DS entry legs (here, and the tail call at @0x2196c in onu_timer_exec) and our
	   tree had it on only ONE. A BER_Interval message arriving on the ISR leg would have
	   updated the shadow and never reached the hardware register.
	   #FAITHFUL-999zzzzv2: the paragraph that followed here ("Our GTC_DS is deliberately a SINGLE combined handler
	   ... IRQF_ONESHOT already keeps the line masked") went stale with 999zzzzs7: the line is split as the
	   oracle splits it and registered WITHOUT IRQF_ONESHOT; the primary (onu_isr_gtc_ds_primary) narrows
	   DSIMASK_1 to RXDAT and this thread leg RESTORES the full mask, which is the oracle's @0x4ab40. */
	gtc_downstream_imask_set(c->ploam_ctx.dsimask);

	dt = isr_statistics_update(0, t);		/*@ t1 @0x4ab48, irq_tbl[0]+0x14 @0x4ab68 */
	/*@ #FAITHFUL-999zzzzv2 #FAITHFUL-DEVIATION(ploam state profile bound) (W361 §3.3/§3.4): the oracle updates
	   .bss+0x25b58 + 4*state (@0x4ab7c..0x4ab8c, store iff dt > old) with NO bound on state, and
	   ploam_state_set passes a u32 from an unprivileged ioctl() straight into ploam_fsm_state_set, so a
	   state >= 8 makes every later gtc_ds run write past the array. We skip the update for such a state;
	   for states 0..7 the behaviour is byte-for-byte the oracle's. Do NOT remove the bound to "match
	   stock" -- same family as the other #FAITHFUL-DEVIATION(... bound) sites (DEVIATIONS.md §A). */
	if (state < ARRAY_SIZE(onu_gtc_ds_state_max) && dt > onu_gtc_ds_state_max[state])
		onu_gtc_ds_state_max[state] = dt;

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_gtc_us(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */

	gtc_us_handle((struct onu_control *)ctrl);

	isr_statistics_update(1, t);

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_iqm(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */
	uint32_t irnicr = iqm_r32(irnicr);

	if (irnicr & IQM_IRNCR_QF7)
		onu_gpe_omci_handle((struct onu_control *)ctrl);
	isr_statistics_update(2, t);

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_link(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */

	onu_gpe_omci_handle((struct onu_control *)ctrl);

	isr_statistics_update(6, t);

	return IRQ_HANDLED;
}

/*@ #FAITHFUL-AUDIT SCE: oracle irq-92 thread_fn @0x4a6f4. Faithfully ACKs all four SCE
   istat sources (sce_istat_get = W1C, the interrupt-hygiene that stops a level IRQ-92 from
   storming), then detects the istat2 bit28 that the oracle forwards to the PSM FSM as
   event 1. Our PSM subsystem is entirely stubbed (drv_onu_psm.c — no worker consumes the
   event), so we log it once instead of posting to a dead queue (adding a struct onu_psm +
   IFXOS event for zero consumer would be exactly the inert scaffolding this audit removes). */
STATIC irqreturn_t onu_isr_sce(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */
	uint32_t istat[4];

	(void)irq;
	(void)ctrl;

	sce_istat_get(istat);
	/*@ #FAITHFUL-999zzzzhm FORWARD THE PSM EVENT. The oracle's thread_fn for this line is the
	   UNNAMED body @0x4a6f4 (llvm-objdump mislabels it `onu_mod_close+0x58' -- onu_mod_close
	   is 80 B and ends at 0x4a6ec, so bound it yourself):
	     4a70c  jal   sce_istat_get      $a0 = &istat[] at sp+0x10
	     4a714  lw    $2,0x18($sp)       istat[2]
	     4a718  ext   $2,$2,0x1c,0x1     bit 28
	     4a71c  beqz  $2,0x4a734         not set -> straight to the profiling tail
	     4a728  addu  $4,$17,0x13534     $a0 = ctrl + 0x13534 (the PSM sub-struct)
	     4a72c  jal   psm_event_set
	     4a730    addiu $5,$zero,0x1     DELAY SLOT: $a1 = 1
	   We log-and-dropped it instead, on a "zero consumer" ground that is now REFUTED: our
	   psm_event_set has 12 callers and wakes a real FSM thread (r319), and one of those callers
	   (gtc_us_handle) is already reached from another ISR.
	   ⚠ CONTEXT IS THE SAME AS STOCK, which is what makes this safe: our onu_irq_tbl handlers
	   are request_threaded_irq() thread_fn's, so the semaphore in psm_event_set and its
	   IFXOS_EventWakeUp are both legal here, exactly as in the oracle's thread_fn.
	   ⚠ ONE-ARG BY LEDGERED CONVENTION, not an oversight: the oracle passes
	   psm_event_set(ctrl + 0x13534, 1) and ours ORs the mask into a single file-static PSM
	   context (drv_onu_ploam.c's note: "Do NOT invent a second argument").
	   ⚠ AND THE EVENT MAY STILL BE DROPPED INSIDE THE CALLEE, faithfully: psm_event_set's own
	   `if ((ev & 1) && psm_state_store[0] < 3) ev &= ~1u' is the oracle's @0x3fd24-@0x3fd38.
	   So this is the RAISER landing, not a guarantee the FSM acts on it. */
	if (istat[2] & (1u << 28))
		(void)psm_event_set(1);

	isr_statistics_update(7, t);
	return IRQ_HANDLED;
}

/*@ #IRQ-TRIO (oracle .init.text 0x234/0x24c/0x268 registrations; primaries @.text+0x4af90
 * shared fsqm/fsqm_err and @.text+0x4af60 pre_wdt): the oracle's shared fsqm primary
 * distinguishes the two lines by comparing the RAW kernel irq number against hwirq 147
 * (`xori $4,$4,0x93` + sltiu) — a 3.10 virq==hwirq assumption that cannot survive the
 * 6.12 ICU domain, so we register two thin wrappers with the is_err flag baked in
 * (identical downstream: both funnel into fsqm_irq_handle). pre_wdt is the oracle's
 * literal body: debug-print + dump_stack + IRQ_HANDLED, no register ack. ⚠ IRQF_ONESHOT
 * without a thread does NOT keep the line masked on 6.12 (cond_unmask_irq unmasks after a
 * primary-only run), so a level-held line would re-enter; see the onu_irq_tbl comment.
 * Evidence: IRQ_WIRING_ORACLE_FINDINGS.md §1.3. */
STATIC irqreturn_t onu_isr_fsqm(int irq, void *dev_id)
{
	(void)irq;
	(void)dev_id;
	fsqm_irq_handle(0);
	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_fsqm_err(int irq, void *dev_id)
{
	(void)irq;
	(void)dev_id;
	fsqm_irq_handle(1);
	return IRQ_HANDLED;
}

/*@ #FAITHFUL-DEVIATION(pre_wdt episode) (DEVIATIONS §F F-PRE-WDT) — WHAT THIS LINE IS, measured 2026-10-06
   (port_scoping/16K_SWITCH_HANG_2026-10-06.md §2): hwirq 65 is the PRE-WARNING of the SoC watchdog that lantiq_wdt
   drives and procd pings (/dev/watchdog, 30 s timeout, a ping every 5 s) — NOT a packet-engine watchdog. lantiq_wdt
   sets CR.PWL = 1/16, so the line asserts when 4096 ticks are left (5.37 s at 200 MHz / 0x40000) and stays asserted
   until the next ping; nothing can acknowledge it. On the spare: `ubus call system watchdog '{"stop":true}'` at
   538.58 s -> this handler at 563.18 s (+24.6 s = 30 - 5.37) -> U-Boot 5.4 s later. So it means "userspace has not
   pinged for 24.6 s; a hardware reset follows in 5.4 s unless it pings".
   7.5.1's handler (@.text+0x4af60, no MMIO) prints and dumps the stack ONCE: on 3.10 a primary-only ONESHOT line stayed
   masked after its first run, for the rest of the module's life. 6.12 re-unmasks it after every run, so a held
   assertion re-entered the handler back to back — 42 dump_stack()s at 115200 baud in 5.3 s on Wacke's r616 unit, which
   ate the CPU userspace needed to recover. r617 restored the once-per-boot mask, which also hid every later episode and
   every recovery. Ours reports each EPISODE instead: its start (7.5.1's print + one stack dump, which names the task
   the CPU was running — on r616 a page fault decompressing the EROFS rootfs), then, at the first poll that finds the
   line quiet, its end ("cleared after N ms": userspace pinged in time). While an episode is open the line is masked
   and onu_pre_wdt_poll() unmasks it once a second to re-sample it: a level line with no acknowledge and no edge mode
   can only be observed that way, and the period sets nothing but the latency of the "cleared" line. If userspace never
   pings, the reset comes regardless (Last Reboot Cause: Watchdog). The poll is an hrtimer (softirq), as every timer of
   this module (F-hrtimer). Lock: onu_pre_wdt_lock, irqsave everywhere (hard-IRQ handler, softirq poll; SMP-safe).
   onu_pre_wdt_live (set by onu_init, cleared by onu_exit under the lock) stops the handler re-arming the poll and the
   poll unmasking the line, so onu_exit's hrtimer_cancel() and free_irq() cannot be undone behind them. */
#define ONU_PRE_WDT_POLL_MS 1000
static DEFINE_SPINLOCK(onu_pre_wdt_lock);
static struct hrtimer onu_pre_wdt_timer;
static bool onu_pre_wdt_live;			/* the poll may be armed and may unmask the line */
static unsigned int onu_pre_wdt_virq;		/* the line, recorded by its first run */
static bool onu_pre_wdt_open;			/* an episode is open: the line is masked by us */
static bool onu_pre_wdt_refired;		/* the line fired since the poll last unmasked it */
static unsigned long onu_pre_wdt_t0;		/* jiffies at the episode's first fire */
static unsigned int onu_pre_wdt_episodes;	/* since module load */

STATIC irqreturn_t onu_isr_pre_wdt(int irq, void *dev_id)
{
	unsigned long flags;
	unsigned int n = 0;
	bool arm;

	(void)dev_id;
	disable_irq_nosync(irq);
	spin_lock_irqsave(&onu_pre_wdt_lock, flags);
	onu_pre_wdt_virq = irq;
	onu_pre_wdt_refired = true;
	if (!onu_pre_wdt_open) {
		onu_pre_wdt_open = true;
		onu_pre_wdt_t0 = jiffies;
		n = ++onu_pre_wdt_episodes;
	}
	arm = onu_pre_wdt_live;
	if (arm)
		hrtimer_start(&onu_pre_wdt_timer, ms_to_ktime(ONU_PRE_WDT_POLL_MS), HRTIMER_MODE_REL_PINNED_SOFT);	/* gpon cpu0 island */
	spin_unlock_irqrestore(&onu_pre_wdt_lock, flags);
	if (n) {
		/* the episode's start: 7.5.1's own print and stack dump */
		ONU_DEBUG_ERR("onu_isr_pre_watchdog called");
		dump_stack();
	}
	return IRQ_HANDLED;
}

static enum hrtimer_restart onu_pre_wdt_poll(struct hrtimer *t)
{
	unsigned long flags;
	unsigned int irq = 0, n = 0, ms = 0;

	spin_lock_irqsave(&onu_pre_wdt_lock, flags);
	if (onu_pre_wdt_live && onu_pre_wdt_open) {
		if (!onu_pre_wdt_refired) {
			/* unmasked for a whole period and it did not fire: the watchdog was pinged */
			onu_pre_wdt_open = false;
			n = onu_pre_wdt_episodes;
			ms = jiffies_to_msecs(jiffies - onu_pre_wdt_t0);
		} else {
			irq = onu_pre_wdt_virq;
			onu_pre_wdt_refired = false;	/* cleared BEFORE the unmask: a fire at enable_irq() sets it again */
			hrtimer_forward_now(t, ms_to_ktime(ONU_PRE_WDT_POLL_MS));	/* before the unmask: the handler may re-arm */
		}
	}
	spin_unlock_irqrestore(&onu_pre_wdt_lock, flags);
	if (n)
		ONU_DEBUG_ERR("watchdog pre-warning #%u cleared after %u ms", n, ms);
	if (!irq)
		return HRTIMER_NORESTART;
	enable_irq(irq);	/* still asserted -> the handler runs again now, quietly */
	return HRTIMER_RESTART;
}

STATIC irqreturn_t onu_isr_tmu(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */
	uint32_t irnicr = tmu_r32(irnicr);

	onu_gpe_egress_cpu_port_handle((struct onu_control *)ctrl, irnicr);

	isr_statistics_update(3, t);

	return IRQ_HANDLED;
}

#if defined(INCLUDE_SCE_DEBUG)
STATIC irqreturn_t onu_isr_config_break(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */
	uint32_t vm_group;
	uint32_t pc;
	uint32_t tid;
	struct sce_break_point sce_break_point;
	struct onu_control *ctrl_ = (struct onu_control *)ctrl;

	sce_fw_pe_break_check(&vm_group);

	for (tid = 0; tid < ctrl_->num_pe*4; ++tid) {
		if (vm_group & (0x1 << tid)) {
			sce_fw_pe_pc_get(tid, &pc);
			sce_break_point.tid = tid;
			sce_break_point.addr = pc;
			event_add(ctrl_, ONU_EVENT_SCE_BP_REACHED,
				  &sce_break_point,
				  sizeof(sce_break_point));
		}
	}

	isr_statistics_update(4, t);

	return IRQ_HANDLED;
}
#else
STATIC irqreturn_t onu_isr_config_break(int irq, void *ctrl)
{
	(void)irq;
	(void)ctrl;

	return IRQ_HANDLED;
}
#endif

STATIC irqreturn_t onu_isr_tod(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();	/*@ #FAITHFUL-999zzzzv2: CP0 t0 at thread_fn entry (W361 §1) */

	tod_isr_handle();

	isr_statistics_update(5, t);

	tod_w32(tod_r32(irncr), irncr);
	return IRQ_HANDLED;
}

/*@ 🔴 #FAITHFUL-999zzzzr5 — BOTH HALVES OF THE TEXT THAT STOOD HERE ARE FALSE TODAY, and the
   second half is on CLAUDE.md's REFUTED list while this comment still recommended acting on it.
   It read: "#FAITHFUL-AUDIT D: onu_isr_fsqm + onu_isr_pre_watchdog DELETED. Neither exists in
   the oracle (its onu_irq_tbl has no fsqm/pre_wdt entry). onu_isr_pre_watchdog was the band-aid
   … the faithful fix is simply not to register hwirq 65/83/147 at all."
     · THE HANDLERS ARE NOT DELETED. onu_isr_fsqm / onu_isr_fsqm_err / onu_isr_pre_wdt are
       defined ~80 lines ABOVE this comment and forward-declared at the top of this file.
     · "DO NOT REGISTER 65/83/147" IS REFUTED, not merely superseded: STOCK REGISTERS ALL THREE.
       The onu_irq_tbl half was right — the oracle's table @.data+0x7b0 really does have only 8
       entries — but init_module registers fsqm(83), fsqm_err(147) and pre_wdt(65) SEPARATELY at
       .init.text 0x234/0x24c/0x268 through an anonymous .text.unlikely helper, and all three
       names are in the oracle's own string table. Ours registers the same three from onu_init
       via onu_aux_irq_request; the mechanism, the flags and the reversal of the old "DELIBERATE
       DEVIATION" are written out in full at the onu_irq_tbl definition at the top of this file
       (evidence: IRQ_WIRING_ORACLE_FINDINGS.md §1).
   ⛔ ACTING ON THE OLD SENTENCE WOULD DEREGISTER THREE IRQ LINES STOCK SERVICES. Kept as a
   correction rather than deleted so that the #FAITHFUL-AUDIT D deleted-handlers story cannot be
   re-derived from an empty space. */

/*@* Timer Handler — oracle .text+0x4AE78

   Runs in SOFTIRQ context. For a deferred timer it does nothing but hand the work to that
   timer's kthread; only a non-deferred timer runs its body here. PSM (oracle idx 7) is the one
   such entry on both sides (onu_timer_deferred[] above, 999zzzzb3), so psm_on_timer runs here,
   in softirq, and must never sleep.

   ⚠ The local_irq_save()/local_irq_restore() that used to bracket the onu_timer_exec() call
   was OURS ALONE — no such pair exists anywhere in the oracle's callback — and it is exactly
   what turned "sleeps in softirq" into "sleeps with interrupts off". Do not reinstate it.

   #FAITHFUL-DEVIATION(hrtimer slots): an hrtimer callback in HRTIMER_SOFTIRQ (was TIMER_SOFTIRQ) — still
   softirq, interrupts on; it never restarts itself, every re-arm goes through onu_timer_start().

   \param t The hrtimer embedded in this timer's slot
*/
STATIC enum hrtimer_restart onu_timer_handler(struct hrtimer *t)
{
	struct onu_timer_slot *slot = container_of(t, struct onu_timer_slot, timer);
	unsigned long timer_no = slot - onu_timer;
	uint32_t num = timer_no & 0xFFFF;
	struct onu_control *ctrl = &onu_control[timer_no >> 16];
	uint32_t t0, dt;

	/*@ #FAITHFUL-DEVIATION(hrtimer slots): a firing onu_timer_stop() could not dequeue (struct onu_timer_slot
	   .stale) is one del_timer() would have removed — discard it. */
	if (slot->stale) {
		slot->stale = false;
		return HRTIMER_NORESTART;
	}

	if (onu_timer_deferred[num]) {
		complete(&slot->done);		/*@ oracle: tail-calls complete() @0x4AECC */
		return HRTIMER_NORESTART;
	}

	/*@ oracle @0x4AED4-0x4AF4C: time the body and keep the peak */
	t0 = get_cp0_count();
	onu_timer_exec(ctrl, num);
	dt = get_cp0_count() - t0;
	if (slot->max_run < dt)
		slot->max_run = dt;
	return HRTIMER_NORESTART;
}

/*@* Per-timer worker thread — oracle .text+0x4AD34

   One of these per deferred timer. The oracle names them "timer/onu-%d" and creates them with
   kthread_create_on_node(.., NUMA_NO_NODE, ..) + wake_up_process (.init.text+0x35C..0x38C).

   \param arg (dev << 16) | timer index, same encoding the timer callback uses
*/
STATIC int onu_timer_thread(void *arg)
{
	unsigned long timer_no = (unsigned long)arg;
	uint32_t num = timer_no & 0xFFFF;
	struct onu_control *ctrl = &onu_control[timer_no >> 16];
	struct onu_timer_slot *slot = &onu_timer[num];
	uint32_t t0, dt;

	ONU_DEBUG_MSG("Timer-%d thread started...", num);

	for (;;) {
		if (wait_for_completion_interruptible(&slot->done))
			break;
		/* ⚠ slot->stop is OURS: the oracle checks only kthread_should_stop() here, and
		   its teardown does complete() BEFORE kthread_stop(). That ordering cannot
		   work — the complete() wakes us, we see should_stop still clear, run one more
		   body and go back to waiting; the subsequent kthread_stop() then wakes a task
		   that is blocked on a completion with done==0 and no signal pending, so
		   wait_for_completion_interruptible() just sleeps again and kthread_stop()
		   waits forever. The oracle would therefore HANG on rmmod. Nothing on the
		   stock unit ever unloads mod_onu, so the bug is latent there; we do unload it
		   during bring-up, so we carry one extra flag instead. */
		if (kthread_should_stop() || slot->stop)
			break;

		t0 = get_cp0_count();
		onu_timer_exec(ctrl, num);
		dt = get_cp0_count() - t0;
		if (slot->max_run < dt)
			slot->max_run = dt;	/*@ oracle slot+0x1C */
	}

	ONU_DEBUG_MSG("Timer-%d thread stopped", num);

	/*@ oracle @0x4AE38-0x4AE4C: park until kthread_stop() arrives, so the task never exits
	   behind kthread_stop()'s back. */
	while (!kthread_should_stop()) {
		set_current_state(TASK_INTERRUPTIBLE);
		schedule();
	}
	__set_current_state(TASK_RUNNING);

	return 0;
}

/*@* Stop every timer and its worker — oracle .exit.text+0x12C..0x154

   Order matters and it is NOT the oracle's: shut the timer down first so no new completion
   can be posted, then raise slot->stop, then complete() to lift the thread out of
   wait_for_completion_interruptible(), and only then kthread_stop(). See the slot->stop
   comment in onu_timer_thread() for why the oracle's complete()-then-kthread_stop() cannot
   terminate. Idempotent: safe to call from the onu_init() unwind with a partially built set.
   #FAITHFUL-FIX(999zzzzx0), W400 ONU-12: the timer is SHUT DOWN, not merely deleted. The COUNTER,
   LAN_PORT_POLL, STUCK_WD and AGING_TRIG bodies re-arm their own timer at their END, and the
   PLOAM TO1/TO2 runs can arm TO0: a body asleep (cnt_lock, lan_lock[]) when this loop ran
   resumed after complete(), re-armed a timer del_timer had already emptied, and the module
   was freed under it. 999zzzzx0 used timer_shutdown_sync(), after which the timer_list ignored every later
   add_timer. #FAITHFUL-DEVIATION(hrtimer slots) (W426): an hrtimer has no shut-down state, so the slot's
   `live' flag is cleared first, IRQs off — the same IRQ-off step onu_timer_start() tests it in, so no
   re-arm from any context can land after it — and hrtimer_cancel() then dequeues the timer and waits for a
   running callback (on this UP kernel, from process context, there is none to wait for).
*/
STATIC void onu_timer_threads_stop(void)
{
	uint32_t i;

	for (i = 0; i < ONU_MAX_TIMER; i++) {
		unsigned long irqf;

		local_irq_save(irqf);		/*@ #FAITHFUL-DEVIATION(hrtimer slots) */
		onu_timer[i].live = false;
		local_irq_restore(irqf);
		hrtimer_cancel(&onu_timer[i].timer);

		if (!onu_timer[i].task)
			continue;

		onu_timer[i].stop = true;
		complete(&onu_timer[i].done);
		kthread_stop(onu_timer[i].task);
		onu_timer[i].task = NULL;
	}
}

STATIC void onu_irq_mask_set(uint32_t mask)
{
	int res = -1;
	bool force_free = mask == 0 ? true : false;
	uint32_t i;

	/*@ #FAITHFUL-AUDIT D (corrected 2026-07-23): fsqm/fsqm_err/pre_wdt are NOT in this
	   table — the oracle registers them ONCE in init_module, unmanaged by this
	   enable/disable mask (never toggled; the oracle never frees them, ours does in onu_exit
	   since 999zzzzx0). We mirror the registration in onu_init via
	   onu_aux_irq_request, so this loop correctly ignores them. */

	/* map the table's falcon hardware IRQ numbers through the ICU
	   irqdomain once (6.12: virq != hwirq; unmapped request_irq fails) */
	{
		static bool mapped;

		if (!mapped) {
			struct device_node *np =
				of_find_compatible_node(NULL, NULL, "lantiq,icu");
			struct irq_domain *dom = np ? irq_find_host(np) : NULL;
			unsigned int v;

			for (i = 0; i < ARRAY_SIZE(onu_irq_tbl); i++) {
				v = dom ? irq_create_mapping(dom,
						onu_irq_tbl[i].irq_num) : 0;
				if (v)
					onu_irq_tbl[i].irq_num = v;
			}
			of_node_put(np);
			mapped = true;
		}
	}

	for (i = 0; i < ARRAY_SIZE(onu_irq_tbl); i++) {
		if ((1 << i) & mask) {
			if (onu_irq_tbl[i].installed == false) {
				ONU_DEBUG_MSG("request irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
				/*@ #onules-fix: threaded + ONESHOT (oracle model @0x4bd1c) — primary NULL => default
				   primary returns IRQ_WAKE_THREAD, the existing onu_isr_* runs as thread_fn
				   with the level line MASKED (IRQF_ONESHOT) until it completes. Stops the
				   fiber-less hardirq re-fire livelock and makes event_add/down() in the body
				   legal (thread ctx). request_irq(flags=0) was the port-flattening bug. */
				/*@ #FAITHFUL-999zzzzs7: oracle @0x4bde8 — a1 = entry+0x08 (primary), a2 = entry+0x0c
				   (thread_fn), flags = 0x100 | (primary ? 0 : 0x2000) via `movz` @0x4bdb0. A
				   primary-less line MUST be oneshot (the kernel refuses otherwise); the split
				   line must NOT be, or its primary could never re-run to drain a PLOAM that
				   arrives while the thread half is still running. */
				/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): + IRQF_NOBALANCING — on CPU0 (icu_map) and not
				   movable from /proc/irq; a threaded handler follows its line */
				res = request_threaded_irq(onu_irq_tbl[i].irq_num,
					     onu_irq_tbl[i].irq_prim,
					     onu_irq_tbl[i].irq_hndl,
					     (onu_irq_tbl[i].irq_prim ? 0 : IRQF_ONESHOT) | IRQF_NOBALANCING,
					     onu_irq_tbl[i].irq_name,
					     &onu_control[0]);
				if (res) {
					printk(KERN_ERR DEBUG_PREFIX
						"Failed to request %s IRQ\n",
						onu_irq_tbl[i].irq_name);
				} else {
					onu_irq_tbl[i].installed = true;
				}
			} else {
				if (onu_irq_tbl[i].enabled == false) {
					ONU_DEBUG_MSG("enable irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
					enable_irq(onu_irq_tbl[i].irq_num);
				}
			}
			onu_irq_tbl[i].enabled = true;
		} else {
			if (force_free) {
				if (onu_irq_tbl[i].installed) {
					ONU_DEBUG_MSG("free irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
					free_irq(onu_irq_tbl[i].irq_num,
							&onu_control[0]);
					onu_irq_tbl[i].installed = false;
				}
			} else {
				if (onu_irq_tbl[i].enabled) {
					ONU_DEBUG_MSG("disable irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
					disable_irq(onu_irq_tbl[i].irq_num);
				}
			}
			onu_irq_tbl[i].enabled = false;
		}
	}
}

void onu_irq_enable(struct onu_control *ctrl, uint32_t mask)
{
	if (!ctrl)
		return;

	down(&ctrl->irq_mask_sema);
	ctrl->irq_enabled_mask = mask;
	onu_irq_mask_set(ctrl->irq_enabled_mask);
	up(&ctrl->irq_mask_sema);
}

void onu_irq_add(struct onu_control *ctrl, uint32_t mask)
{
	if (!ctrl)
		return;

	down(&ctrl->irq_mask_sema);
	ctrl->irq_enabled_mask = (ctrl->irq_enabled_mask) | mask;
	onu_irq_mask_set(ctrl->irq_enabled_mask);
	up(&ctrl->irq_mask_sema);
}

void onu_irq_remove(struct onu_control *ctrl, uint32_t mask)
{
	if (!ctrl)
		return;

	down(&ctrl->irq_mask_sema);
	ctrl->irq_enabled_mask = (ctrl->irq_enabled_mask) & (~mask);
	onu_irq_mask_set(ctrl->irq_enabled_mask);
	up(&ctrl->irq_mask_sema);
}

void onu_udelay(uint32_t u_sec)
{
	udelay(u_sec);
}

/*@ #FAITHFUL-DEVIATION(hrtimer slots) — DEVIATIONS §F-hrtimer (W426, TASKS #422): the EXPIRY 7.5.1's
   add_timer(jiffies + timeout*250/1000) got from 3.10 (onu_timer_start @0x4cbb8: timeout*250 by shifts, then
   `multu 0x10624dd3' / `mfhi' / `srl 6' = /1000), as an absolute CLOCK_MONOTONIC time — the tick edge at which
   jiffies reaches that value.
   · q = timeout * HZ / 1000 is the oracle's own quantisation to whole jiffies, u32 wrap included.
   · In high-res mode 6.12 puts every tick edge on a multiple of TICK_NSEC (tick-sched.c tick_init_jiffy_update()
     aligns the first; last_jiffies_update only ever advances by TICK_NSEC), so the current jiffy began at
     now - (now mod TICK_NSEC) and the edge q jiffies on is q ticks after that.
   · q == 0 (TO0's 1 ms from onu_line_enable_set, a PSM timeout under 4 ms) is 3.10's `expires == jiffies',
     which its wheel files in the NEXT tick's slot (INFERENCE): one tick, not zero. 6.12's wheel agrees here.
   · Never early and never in the past: the result is always after `now'.
   ⚠ Residuals vs 3.10, all INFERENCE and all bounded: an arm in the few microseconds between a tick edge and the
   tick interrupt that advances jiffies lands one tick later than 3.10 would have; 3.10's apply_slack() may have
   rounded a timer of >= 256 jiffies up by at most q/256 jiffies (TO1 11 s: <= 10 ticks), where this fires on
   the edge itself; if high-res mode were ever off, edges keep their period and lose only their phase.
   Always inlined: no ours-only function symbol, and the caller computes it BEFORE its IRQ-off section. */
static __always_inline ktime_t onu_timer_expiry(uint32_t timeout)
{
	uint32_t q = timeout * HZ / 1000;
	u64 now = ktime_get_ns();
	u32 phase;

	div_u64_rem(now, TICK_NSEC, &phase);
	q += (q == 0);			/* 3.10's `expires == jiffies' fires on the next tick */
	return ns_to_ktime(now - phase + (u64)q * TICK_NSEC);
}

/**
   Start ONU timer

   \param timer_no Timer Index
   \param timeout  Timeout in mseconds.
*/
void onu_timer_start(const uint32_t timer_no, uint32_t timeout)
{
	struct onu_timer_slot *slot = &onu_timer[timer_no];
	/*@ #FAITHFUL-DEVIATION(hrtimer slots): the expiry, taken before the IRQ-off step as the oracle
	   reads jiffies before add_timer (@0x4cc10) — an interrupt in between delays nothing. */
	ktime_t expiry = onu_timer_expiry(timeout);
	unsigned long irqf;
	bool pending = false;

	/*printk("start timer %d" ONU_CRLF, timer_no); */
	/*@ #FAITHFUL-FIX(timer start exclusion) — DEVIATIONS §C (W400 ONU-11, W419): the oracle
	   (@0x4cbb8) tests timer_pending and then add_timer()s with nothing in between, and TO0 is
	   armed both from process context and from the gtc_ds HARD-IRQ primary (DS-PLOAM overflow
	   -> O1 entry). Test and add are one IRQ-off step; the refusal print is unchanged. */
	local_irq_save(irqf);
	/*@ #FAITHFUL-DEVIATION(hrtimer slots): the oracle's timer_pending() is "queued"
	   (hrtimer_is_queued — false while the callback runs, as timer_pending was), minus an entry
	   onu_timer_stop() has logically deleted (.stale). A slot that is not .live arms nothing and
	   says nothing, as a shut-down timer_list did. */
	if (slot->live) {
		pending = hrtimer_is_queued(&slot->timer) && !slot->stale;
		if (!pending) {
			slot->stale = false;
			hrtimer_start(&slot->timer, expiry, HRTIMER_MODE_ABS_PINNED_SOFT);	/* gpon cpu0 island: armed there, fires there */
		}
	}
	local_irq_restore(irqf);
	if (pending)
		printk(KERN_ERR "timer %d is pending" ONU_CRLF, timer_no);
}

/**
   Stop Timer

   \param timer_no Timer Index
*/
void onu_timer_stop(const uint32_t timer_no)
{
	struct onu_timer_slot *slot = &onu_timer[timer_no];
	unsigned long irqf;

	/*printk("stop timer %d" ONU_CRLF, timer_no); */
	/*@ #FAITHFUL-DEVIATION(hrtimer slots): the oracle's stop is a tail `j del_timer' (@0x4cc2c) —
	   dequeue if queued, never wait. hrtimer_try_to_cancel() is that, except that it refuses (-1)
	   while the timer's callback runs. On this UP kernel only a hard IRQ taken inside that callback
	   can observe it — ploam_fsm_state_set() stops and starts TO0 from the gtc_ds primary — and a
	   timer re-armed there would outlive the stop; such an entry is marked stale instead (see the
	   slot). IRQs off so the result and the mark are one step against another interrupt. */
	local_irq_save(irqf);
	if (slot->live && hrtimer_try_to_cancel(&slot->timer) < 0 &&
	    hrtimer_is_queued(&slot->timer))
		slot->stale = true;
	local_irq_restore(irqf);
}

/*
 * This helper function is required for accessing the count register.
 */
static uint32_t get_cp0_count(void)
{
	/*@ #FAITHFUL-999zzzzv2: the kernel's own accessor -- one `mfc0 $x,$9', exactly the oracle's inlined read at
	   all 25 of its sites (W361 §1). Not get_cycles(): on MIPS that adds a can_use_mips_counter()
	   test and may return 0, and the oracle reads Count unconditionally. */
	return read_c0_count();
}

/**
   Retrieve pseudo random number within a specified range

   \param range_min   lowest value
   \param range_max   highest value
*/
uint32_t onu_random_get(const uint32_t range_min,
			const uint32_t range_max)
{
	return (get_cp0_count() % range_max);
}

/*@ #FAITHFUL-DEVIATION(aes key entropy) — DEVIATIONS §B, user decision 2026-09-24 (TASKS #421 D5,
   W403 LL-02, W423). The ONU-proposed AES downstream key was four onu_random_get(0, 0xFFFFFFFF)
   calls (oracle fsm_o5_req_key_handle loop @0x68f3c-0x68f54 -> onu_random_get @0x4cc48 =
   `mfc0 $2,$9' / `divu' / `mfhi'): four CP0 Count reads a few dozen cycles apart, ~32 bits of
   entropy with near-constant deltas. This fills the key from the kernel CSPRNG instead. It is
   callable in any context (6.12 drivers/char/random.c: ChaCha under local_lock_irqsave, never
   sleeps); by O5 the pool has been seeded from interrupt timing for tens of seconds. Used for the
   key words ONLY — onu_random_get stays the oracle's for the random delay (its other callers). */
void onu_random_bytes_get(void *buf, const uint32_t len)
{
	get_random_bytes(buf, len);
}

int32_t onu_spin_lock_init(onu_lock_t *id, const char *p_name)
{
	/*@ #FAITHFUL-999zzzzi9 (task #347) -- ORACLE onu_spin_lock_init @0x4cc58, 28 B: [0x4]=0,
	   [0x0]=a1, [0xc]=0, [0x10]=0, [0x14]=0, return 0 (W238 §2.5).  The stamp (+0x8) is not
	   written by init on either side.  onu_spin_lock_delete @0x4cc74 is `jr $ra; move $2,$zero'. */
	id->max_hold = 0;
	id->name = p_name;
	id->worst = NULL;
	id->count = 0;
	id->ctx_flags = 0;
	return 0;
}

int32_t onu_spin_lock_delete(onu_lock_t *id)
{
	return 0;
}

/*@ #FAITHFUL-999zzzzi0 (task #310) -- ORACLE onu_spin_lock_get @0x4cc7c, 80 B, whole body read.

   ⛔ THE NAME LIES ON BOTH SIDES AND THE ORACLE'S IS THE HARMLESS ONE.  7.5.1 never acquires
   anything here: mode 1 (@0x4cc8c) falls straight through to `mfc0 $3,$9' + `sw $3,0x8($16)',
   a CP0-Count stamp into a 16-slot x 24-byte hold-time PROFILER (`global_onu_locks',
   .bss+0x25838).  There is no `ll'/`sc'/`sync'/`di'/`ei'/`ehb'/`mtc0' in any of the module's
   seven lock primitives, so it cannot exclude anything even in principle.  We used to
   implement it as spin_lock_irqsave -- the strongest primitive available -- at 167 sites.

   ⛔ THAT ASYMMETRY WAS A HAZARD, NOT MERE PEDANTRY.  20 of 20 tmu_* accessors wrap an
   UNBOUNDED MMIO spin-poll (`*tmu+0x270' bit 29, which nothing the driver writes can set) in
   exactly this call.  In stock that is a busy kthread with interrupts ON -- survivable and
   observable.  Under a hard-IRQ-off lock the same spin is a kernel HARD LOCKUP with no console
   and no watchdog path.  (Our TMU_POLL_MAX bound -- DEVIATIONS A11 -- STAYS: it addresses the
   poll's inability to self-terminate, which this change does not touch.)

   #FAITHFUL-999zzzzv2: THE STATISTICS BLOCK IS REPRODUCED (999zzzzi9: stamp here, max/worst/count/flags on
   release) AND IS READ. The "provably WRITE-ONLY" finding that stood here counted loads at the
   238 relocation sites naming `global_onu_locks', which are all call ARGUMENTS; the oracle's
   /proc/driver/onu/status reader receives each slot as an argument too and loads +0x0/+0x4/+0xc/
   +0x10/+0x14 through it (anon@0x4b184, W361 §4.3 row L). Ours prints them the same way since this
   patch (onu_proc_lock_print), with the oracle's slot names set in onu_init.

   ⚠ a2 (`flags') IS UNTOUCHED ON PURPOSE.  The oracle's callers still allocate and pass the
   slot (`sw $zero,0x10($sp)' at ~60 sites, read back at @0x4f32c) and the primitive still
   ignores it.  We keep the parameter for exactly that reason: it is the oracle's shape, and
   removing it would churn 157 call sites for no behaviour. */
int32_t onu_spin_lock_get(onu_lock_t *id, uint32_t mode, ulong_t *flags)
{
	(void)flags;

	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the tripwire. Mode 1 below takes no lock, which is right only because no
	   other CPU runs this driver; code reaching here off CPU0 is a missed island entry — reported (WARN once +
	   /proc/gpon_island violations), never hidden. One compare on SMP, nothing on UP. */
	gpon_island_assert("onu_spin_lock_get");

	/*@ #FAITHFUL-999zzzzi9 (task #347) -- the CP0-Count STAMP is now reproduced: both accepted
	   modes fall into the same tail @0x4cca8 `mfc0 $3,$9' / @0x4ccb4 `sw $3,0x8($16)'; the
	   unknown-mode arm @0x4ccb8 returns -1 WITHOUT stamping (W238 §2.1). */
	switch (mode) {
	case ONU_LOCK_MODE_NONE:	/*@ @0x4cc8c -> @0x4cca8, stamp + return 0 */
		id->stamp = get_cp0_count();
		return 0;
	case ONU_LOCK_MODE_BH:		/*@ @0x4cca0 jal local_bh_disable, then the same tail */
		local_bh_disable();
		id->stamp = get_cp0_count();
		return 0;
	default:			/*@ @0x4ccb8 addiu $2,$zero,-0x1 */
		return -1;
	}
}

/*@* Which execution context are we in? Returns the oracle's own flag encoding.

    #FAITHFUL-PORT of the oracle's `onu_context_flag_get` @0x4cccc (76 B) — a true leaf: no stack
    frame, no callees, no arguments, one exit. Decoded in a4_specs/W120 §B and re-checked.

    It reads Linux's `preempt_count` once (`lw $3,0x14($gp)`, proven NOT a GOT load) and tests it
    against three masks in order, each `addiu` sitting in a branch DELAY SLOT so the candidate
    return value is loaded on both arms:

        pc & 0x03FF0000  -> 2   HARDIRQ_MASK      (lui $4,0x3ff        @0x4ccd0)
        pc & 0x0000FF00  -> 4   SOFTIRQ_MASK      (andi $4,$3,0xff00   @0x4cce0)
        pc & 0x07FFFF00  -> 8   in_interrupt()    (lui 0x7ff + ori 0xff00 @0x4ccec/0x4ccf0)
        otherwise        -> 1   task/process context

    ⭐ THE THIRD ARM CAN ONLY BE NMI. By the time it is reached the hardirq and softirq bits are
    already known clear, so the only bit of 0x07FFFF00 still live is NMI_MASK (0x04000000).

    ⛔ THE ORACLE'S `0x10` RETURN IS PROVABLY DEAD AND IS DELIBERATELY NOT REPRODUCED. Reaching
    `addiu $2,$zero,0x10` @0x4cd04 requires `(pc & 0xff00) == 0`, and `0x100` is a SUBSET of
    `0xff00`, so the very next test `andi $3,$3,0x100` @0x4cd00 is necessarily zero — whereupon
    `movz $2,$4,$3` @0x4cd0c overwrites the 0x10 with 1. `$3` is loaded once and never rewritten in
    the whole 76-byte span. So the oracle can return only {1,2,4,8}, and writing the 0x10 arm here
    would add unreachable code, not fidelity.

    #FAITHFUL-999zzzzv2: ITS RESULT IS VISIBLE. The single caller (`onu_spin_lock_release`'s statistics block)
    ORs it into `lock+0x14`, which the oracle's status reader prints as each lock row's `flags = 0x%x`
    (anon@0x4b184, W361 §4.3 row L) -- the earlier "238 relocations, zero loads" census did not see
    that reader, which reaches the slot through an argument register. Ours prints it since this patch.

    #FAITHFUL-999zzzzi9 (task #347): WIRED. Since this patch `onu_lock_t` IS the oracle's 24-byte
    profiler slot and `onu_spin_lock_release` ORs this value into `lock+0x14` exactly as the oracle
    does (@0x4cd18 body, W238 §2.2). The `__maybe_unused` that used to sit here is gone with the
    reason for it. */
static uint32_t onu_context_flag_get(void)
{
	const uint32_t pc = (uint32_t)preempt_count();

	if (pc & 0x03FF0000u)		/*@ @0x4ccd0 — hard IRQ */
		return 2;
	if (pc & 0x0000FF00u)		/*@ @0x4cce0 — soft IRQ */
		return 4;
	if (pc & 0x07FFFF00u)		/*@ @0x4ccec — NMI (the only bits left) */
		return 8;
	return 1;			/*@ @0x4cd08 — task context */
}

/*@ #FAITHFUL-999zzzzi0 (task #310) -- ORACLE onu_spin_lock_release @0x4cd18, 160 B.
   The oracle updates the profiler unconditionally (max hold at +0x4, worst holder name from a3
   at +0xc, count at +0x10, `onu_context_flag_get()' OR-ed into +0x14) and only THEN dispatches
   on the mode: @0x4cd74 mode 1 -> `move $2,$zero' @0x4cd80; @0x4cd88 mode 4 -> `jal
   local_bh_enable' @0x4cd90 -> 0; anything else -> `addiu $2,$zero,-0x1' @0x4cda0.
   Ours was spin_unlock_irqrestore.
   #FAITHFUL-999zzzzr8 (#326, W300): this sentence used to end "see the note on the get side for
   why the statistics block and the a3 name argument are not reproduced" -- STALE since
   999zzzzi9 (#347): the statistics block IS reproduced twelve lines below (held/max_hold/worst
   (= the a3 name)/count/ctx_flags, W238 §2.2) and the CP0 read is real. */
int32_t (onu_spin_lock_release)(onu_lock_t *id, uint32_t mode, ulong_t flags,
				const char *name)
{
	uint32_t held;

	(void)flags;

	/*@ #FAITHFUL-999zzzzi9 (task #347) -- ORACLE onu_spin_lock_release @0x4cd18, 160 B, the
	   STATISTICS BLOCK, executed for EVERY mode including the -1 arm (W238 §2.2):
	     held = mfc0($9) - lock[0x8]            (subu)
	     if (lock[0x4] < held)  { lock[0x4] = held; lock[0xc] = a3 }   (sltu -- UNSIGNED)
	     lock[0x10]++
	     lock[0x14] |= onu_context_flag_get()
	   and only THEN the mode dispatch.  Plain stores, no atomics -- like the oracle (W238 §2.4:
	   zero ll/sc/sync in the seven primitives); the fields are a diagnostic, not exclusion. */
	held = get_cp0_count() - id->stamp;
	if (id->max_hold < held) {
		id->max_hold = held;
		id->worst = name;
	}
	id->count++;
	id->ctx_flags |= onu_context_flag_get();

	switch (mode) {
	case ONU_LOCK_MODE_NONE:	/*@ @0x4cd74 / @0x4cd80 */
		return 0;
	case ONU_LOCK_MODE_BH:		/*@ @0x4cd90 jal local_bh_enable */
		local_bh_enable();
		return 0;
	default:			/*@ @0x4cda0 addiu $2,$zero,-0x1 */
		return -1;
	}
}

STATIC inline void onu_message_add(struct sk_buff *skb, char *msg)
{
	char *scratch;
	scratch = skb_put(skb, strlen(msg) + 1);
	sprintf(scratch, msg);
}

void onu_hot_plug_state(const uint32_t state, const uint32_t old_state)
{
	struct sk_buff *skb;
	char buf[128];
	u64 seq;
	size_t len;
	char *scratch;

	len = strlen("0") + 2;
	skb = alloc_skb(len + 2048, GFP_KERNEL);
	if (!skb)
		return;

	scratch = skb_put(skb, len);
	sprintf(scratch, "%d@", state);
	onu_message_add(skb, "HOME=/");
	onu_message_add(skb, "PATH=/sbin:/bin:/usr/sbin:/usr/bin");
	onu_message_add(skb, "SUBSYSTEM=gpon");
	onu_message_add(skb, "DEVICENAME=onu0");
	/*@ #FAITHFUL-999zzzzgq oracle @0x4cf30 ($LC84), between DEVICENAME and STATE.
	   This uevent variable was MISSING on our side — it is the one hotplug and
	   udev rules key on, so its absence is functional and not cosmetic. */
	onu_message_add(skb, "DEVPATH=onu0");
	snprintf(buf, 128, "STATE=%d", state);
	onu_message_add(skb, buf);
	snprintf(buf, 128, "OLD_STATE=%d", old_state);
	onu_message_add(skb, buf);
	seq = uevent_next_seqnum();
	snprintf(buf, 128, "SEQNUM=%llu", (unsigned long long)seq);
	onu_message_add(skb, buf);

	NETLINK_CB(skb).dst_group = 1;
	broadcast_uevent(skb, 0, 1, GFP_KERNEL);
}

uint8_t *firmware_data;
uint32_t *firmware_len;

int onu_pe_fw_load(const char *name, struct onu_fw *pe_fw)
{
#ifdef PE_FW_SIMULATION
	(void) name;
	(void) pe_fw;

	return 0;
#else
	int ret = 0;
	const struct firmware *fw;
	/*@ #FAITHFUL-999zzzw7 (1 of 3): 96-byte AUTOMATIC buffer + a BOUNDED write, both read off the
	   oracle. 7.5.1 does `snprintf($sp+0x18, 0x60, $LC90, ...)`: $4 = sp+0x18 (@0x4d278) so the
	   buffer is on the STACK, and $5 = 0x60 (@0x4d274) so the write is bounded to 96 bytes. It has
	   NO name-length check and NO strlen -- an over-long name is TRUNCATED and the following
	   request_firmware simply misses, which is the -3 path this function already has.
	   WHAT THIS REPLACES, and why it was worth changing code that worked:
	     * `static char dirname[36]` -- a SHARED buffer where the oracle uses a per-call stack one,
	       so two concurrent loaders raced on it. The oracle cannot have that bug.
	     * `sprintf` -- UNBOUNDED. It stayed in bounds only because the removed `strlen > 31` check
	       kept it there, with EXACTLY ZERO margin: 4 + 31 + 1 == 36 == sizeof(dirname). Any later
	       edit to the prefix or to ONU_PE_FIRMWARE_NAME_MAX overflows it silently.
	     * `return -5` -- an OURS-ONLY rejection of a name stock ACCEPTS, and the name is userland
	       supplied (`onu_pe_fw_load(&param->fw_name[0], ...)`, drv_onu_gpe.c, an ioctl payload),
	       so the divergence was reachable from an unprivileged caller.
	   => Faithful and safe move TOGETHER here: the bounded snprintf makes the length check
	   unnecessary rather than merely deleting it. Found by `ret_set --diff --strong`, which
	   flagged the -5 as ours-only against the oracle's set {-1,-2,-3,-4,0}. */
	char dirname[96];

	if (dev[0] == NULL) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading firmware (device invalid)\n");
		return -2;
	}
	/*@ #FAITHFUL-999zzze: the 7.5.1 prefix is "sfu/", UNCONDITIONALLY. There is no chip-variant
	   branch anywhere on this path -- one inline strcpy at 0x2b6c4 of the literal at
	   .rodata.str1.4+0xd168 ("sfu/") into onu_control+0x12fb8, and onu_pe_fw_load reads it back as
	   its a0 (`move $7,$4` @0x4d270) into snprintf's "%s%s" ($LC90 @0x13d60).
	   ⭐ AND `a2x` DOES NOT APPEAR ANYWHERE IN THE ORACLE: 0 occurrences in all 1,022,908 bytes of
	   mod_onu.ko, against a working positive control (`sfu/` is found). So the a1x/a2x pair is
	   4.5.0 scaffolding, not a variant the driver selects between.
	   ⚠ IT WAS PAPERED OVER BY DUPLICATE BLOBS, which is why nine revisions never noticed: we ship
	   both lib/firmware/sfu/tse*.bin (stock's own layout) and a duplicate lib/firmware/a2x/tse*.bin,
	   so `a2x/tse0.bin` resolved and the r183 log looked healthy. Stock ships ONLY sfu/.
	   Spec: port_scoping/a4_specs/W17_FIRMWARE_REQUEST_PATHS.md. */
	snprintf(dirname, sizeof(dirname), "sfu/%s", name);

	if (request_firmware(&fw, dirname, dev[0])) {
		if (!pe_fw->bin || !pe_fw->len) {
			return -3;
		} else {
			/* use the provided firmware*/
			return 0;
		}
	} else {
		onu_fw_release(pe_fw);
	}

	if (fw->size <= PE_FW_HEADER_SIZE) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading firmware (invalid firmware binary)\n");
		/*@ #FAITHFUL-FIX(firmware reject release) — DEVIATIONS §C (W400 ONU-04, W419): the
		   oracle's -4 arm jumps past release_firmware (@0x4d2e0 -> 0x4d36c). */
		release_firmware(fw);
		return -4;
	}

	pe_fw->len = fw->size;
	pe_fw->bin = (uint8_t *)vmalloc(pe_fw->len);

	if (pe_fw->bin) {
		memcpy(pe_fw->bin, fw->data, pe_fw->len);
		strncpy(pe_fw->fw_name, name, ONU_PE_FIRMWARE_NAME_MAX);
	} else {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading firmware (allocate %d bytes)\n",
		       pe_fw->len);
		memset(pe_fw, 0, sizeof(*pe_fw));
		ret = -1;
	}

	release_firmware(fw);

	return ret;
#endif
}

int onu_pe_fw_info_load(const struct onu_fw *pe_fw, struct pe_fw_info *info)
{
	uint32_t opt_hdr_len;
	uint8_t *opt_hdr;
	unsigned long flags = 0;

	if (info->opt_hdr)
		return -1;

	strncpy(info->fw_name, pe_fw->fw_name, ONU_PE_FIRMWARE_NAME_MAX);

	info->flags[0] = ((uint32_t*)pe_fw->bin)[PE_FW_FLAG0_OFFSET_WORD];
	info->flags[1] = ((uint32_t*)pe_fw->bin)[PE_FW_FLAG1_OFFSET_WORD];

	opt_hdr_len = info->flags[0] & PE_FW_FLAG0_OPT_HEADER_MASK ?
		   ((uint32_t*)pe_fw->bin)[PE_FW_OPT_HDR_LEN_OFFSET_WORD] : 0;

	memcpy(&info->ver, pe_fw->bin, 4);

	if (!opt_hdr_len)
		return 0;

	if (opt_hdr_len % sizeof(uint32_t))
		return -1;

	/*@ #FAITHFUL-DEVIATION(pe fw bounds) — DEVIATIONS §A (W1433 part AU7): 7.5.1 checks only the alignment
	   (@0x4d0d0) and copies opt_hdr_len bytes from the file (@0x4d120), past its end when the word says more than
	   the file holds; gpe_sce_download's code length (file - 16 - opt_hdr_len) would then wrap. Refused like a
	   misaligned length. pe_fw->len > PE_FW_HEADER_SIZE: onu_pe_fw_load refuses a file of 16 bytes or less. */
	if (opt_hdr_len > pe_fw->len - PE_FW_HEADER_SIZE)
		return -1;

	opt_hdr = vmalloc(opt_hdr_len);

	if (!opt_hdr) {
		printk(KERN_ERR DEBUG_PREFIX
			" Error alloc opt header (allocate %d bytes)\n",
				opt_hdr_len);
		return -2;
	} else {
		onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);
		info->opt_hdr_len = opt_hdr_len;
		info->opt_hdr = opt_hdr;
		memcpy(info->opt_hdr, pe_fw->bin + PE_FW_HEADER_SIZE,
		       info->opt_hdr_len);
		onu_spin_lock_release(&mailbox_lock, ONU_LOCK_MODE_NONE, flags);
	}

	return 0;
}

void onu_pe_fw_info_release(struct pe_fw_info *info)
{
	unsigned long flags = 0;

	onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);

	if (info->opt_hdr && info->opt_hdr_len)
		vfree(info->opt_hdr);
	memset(info, 0, sizeof(*info));

	onu_spin_lock_release(&mailbox_lock, ONU_LOCK_MODE_NONE, flags);
}

void onu_fw_release(struct onu_fw *pe_fw)
{
	if (pe_fw->bin)
		vfree(pe_fw->bin);
	memset(pe_fw, 0, sizeof(*pe_fw));
}

int onu_microcode_load(struct onu_control *ctrl, const char *name)
{
	const struct firmware *fw;

#ifdef PE_FW_SIMULATION
	return 0;
#else
	/*@ #FAITHFUL-999zzzw7 (2 of 3): THIS ONE WAS A REACHABLE .bss OVERFLOW, not a tidy-up.
	   `static char dirname[20]` took an UNBOUNDED `sprintf(dirname, "sfu/%s", name)` with no
	   length check anywhere on the path. "sfu/" spends 4 of the 20, leaving 15 chars + NUL --
	   and `drv_onu_gpe.c` calls `onu_microcode_load(ctrl, &param->mc_name[0])` where the wire
	   field is `char mc_name[32]` (drv_onu_gpe_interface.h). So an unprivileged ioctl carrying a
	   31-character name writes 4 + 31 + 1 = 36 bytes into a 20-byte static: SIXTEEN BYTES past
	   the end, into kernel .bss, at an address fixed at link time.
	   The oracle has none of this: `snprintf(..., 0x60, ...)` @0x4d3c8 -- same 96-byte bound and
	   same automatic buffer as its sibling above.
	   🔴 THE COMMENT BELOW ASSERTED THE SAFETY PROPERTY THAT HID IT, and the wording is kept so
	   the mistake stays legible: "Its six boot names are fully determined by the binary with zero
	   userland input". That is true of the `drv_onu_ll_cop.c` caller (`tse_images[cop_id]`) and
	   FALSE of the ioctl caller -- a PER-CALL-SITE property written down as a per-function one.
	   The fix that generalises is the same one the `sfu/`-prefix bullet already records: after
	   claiming a value has no userland path, grep every caller, not the one you were reading. */
	char dirname[96];

	if (dev[0] == NULL) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading microcode (device invalid)\n");
		return -2;
	}
	/*@ #FAITHFUL-999zzze (2 of 2): same prefix, same single unconditional source. onu_microcode_load
	   takes it as its a1 (`move $7,$5` @0x4d3c0) into the SAME "%s%s" format symbol. Its six boot
	   names are fully determined by the binary with zero userland input -- `sprintf("tse%1d.bin", i)`
	   for i = 0..5 (`bne $17,6` @0x4e3d4) -- so stock unambiguously requests
	   sfu/tse0.bin .. sfu/tse5.bin, exactly the files it ships.
	   ⚠ TRUE OF THE drv_onu_ll_cop.c CALLER ONLY -- see the 999zzzw7 block above. */
	snprintf(dirname, sizeof(dirname), "sfu/%s", name);
	/*@ #FAITHFUL-DROP(999zzzze6): the microcode-load SUCCESS print was OURS-ONLY 4.5.0
	   scaffolding and is DELETED. Oracle census of mod_onu.ko, full and stated:
	   `strings -a` yields exactly FOUR strings containing "microcode", and every one is
	   an ERROR at level \003 (KERN_ERR) --
	     \003[onu] Error loading microcode (device invalid)
	     \003[onu] Error loading microcode %s (microcode not available)
	     \003[onu] Error loading microcode (invalid microcode binary)
	     \003[onu] Error microcode memory allocation failed
	   plus the symbol name `onu_microcode_load`. There is NO success print, so stock is
	   SILENT on the good path and we emitted six KERN_ERR lines per boot.
	   ⚠ THE PROBE NEEDED CARE, because the oracle's own error string CONTAINS our success
	   format as a substring ("loading microcode %s"). Keyed on DEBUG_PREFIX spacing
	   instead: DEBUG_PREFIX is "[onu]" with NO trailing space, so ours rendered
	   `[onu]loading microcode ...` (zero space) while every oracle line reads
	   `[onu] Error ...` (one space). Oracle hits for "[onu]loading" = 0, with the
	   positive control "[onu] Error loading" = 7 in the same sweep.
	   ⇒ Found by dmesg_check's DRIVER-NOVEL axis on the r372 RAM boot: 6 of its 13 rows
	   were these. The three sibling Error prints below are FAITHFUL and stay. */
	if (request_firmware(&fw, dirname, dev[0])) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading microcode %s (microcode not available)\n",
		       dirname);
		return -3;
	}
	if (fw->size < 32 || fw->size >= ONU_MAX_COP_SIZE) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading microcode (invalid microcode binary)\n");
		/*@ #FAITHFUL-FIX(firmware reject release): oracle -4 arm @0x4d42c -> 0x4d4b0, past
		   release_firmware @0x4d4a8. */
		release_firmware(fw);
		return -4;
	}

	memcpy(ctrl->cop_microcode_bin, fw->data, fw->size);
	ctrl->cop_microcode_len = fw->size;

	release_firmware(fw);

	return 0;
#endif
}

static unsigned int gphy_firmware_version_get(const uint8_t *data,
					      size_t data_len,
					      uint8_t *version,
					      size_t version_len)
{
	size_t i, version_pos;
	int begin_found = 0;

	for (i = 0; i + 2 < data_len; i++) {
		if (data[i] == 0x7E &&
		    data[i + 1] == 0x81 &&
		    data[i + 2] == 0x7E) {
			begin_found = 1;
			version_pos = 0;
			i += 2;
		} else if (data[i] == 0x81 &&
		    data[i + 1] == 0x7E &&
		    data[i + 2] == 0x81) {
			if (begin_found)
				return version_pos;
		} else {
			if (begin_found && version_pos < version_len)
				version[version_pos++] = data[i];
		}
	}

	return 0;
}

static int gphy_firmware_download(struct onu_control *ctrl,
				  const char *name,
				  int check_version)
{
	const char *error_cause = NULL;
	const struct firmware *fw;
	uint32_t load_offset = (16 << 10); /* gphy needs 16k alignment */
	uint8_t version[ONU_GPHY_FIRMWARE_VERSION_MAX];

	if (ctrl->lan_gphy_fw_ram_addr) {
		error_cause = "already loaded";
		goto error_out;
	}

	if (dev[0] == NULL) {
		error_cause = "device invalid";
		goto error_out;
	}

	if (request_firmware(&fw, name, dev[0])) {
		error_cause = "no firmware";
		goto error_out;
	}

	if (fw->size < 8) {
		error_cause = "invalid binary";
		goto error_release;
	}

	if (fw->size > (48 << 10)) {
		error_cause = "invalid binary size (too big)";
		goto error_release;
	}

	if (check_version) {
		if (gphy_firmware_version_get(fw->data, fw->size,
					      version, sizeof(version))) {
			/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzd1): OUR VERSION GATE REJECTED THE FIRMWARE WE SHIP,
			   AND STOCK SHIPS THE IDENTICAL BLOB. This used to branch on
			   `is_falcon_chip_a1x()` and accept "PHY_1V4" or "PHY_1V5"; the blob is **PHY_1V6**.
			   THE ORACLE @0x4d4cc IS A FLAT TWO-WAY OR WITH NO CHIP PREDICATE AT ALL:
			     4d608-4d618  memcmp(sp+0x10, $LC103 "PHY_1V5", 7)   ; len 7 in the DELAY SLOT
			     4d61c        beqz $2,0x4d644     -> EQUAL means ACCEPT
			     4d624-4d634  memcmp(sp+0x10, $LC104 "PHY_1V6", 7)   ; len 7 in the DELAY SLOT
			     4d638        bnez $2,0x4d744     -> NOT equal means REJECT
			   i.e. accept iff version is PHY_1V5 OR PHY_1V6. Strings resolved by relocation
			   SYMBOL INDEX ($LC103/$LC104), not by immediate.
			   ⭐ THREE DIVERGENCES IN ONE CHECK: (a) we had a CHIP PREDICATE the oracle does
			     not have, (b) we accepted "PHY_1V4", which appears NOWHERE in the oracle
			     (`strings` census: it carries PHY_1V5 and PHY_1V6, and only those), and
			     (c) we REJECTED PHY_1V6, which the oracle accepts.
			   ⛔ THIS IS THE `optic_mpd_cint_set` SHAPE AGAIN, and that precedent is why the
			     chip predicate had to go rather than just gaining a third string: there too
			     `is_falcon_chip_a1x()` was a LIVE runtime test in our build whose arm carried
			     an ours-only rejection, and there too THE ORACLE HAD NO CHIP PREDICATE.
			   ⇒ WHAT IT COST, both lines visible in every boot log: the first request_firmware
			     of the bare "phy11g.bin" was rejected here ("wrong firmware device"), and the
			     ours-only `a2x/` retry then loaded the SAME BYTES under a second name.
			     Measured: our `lib/firmware/phy11g.bin`, our `lib/firmware/a2x/phy11g.bin` and
			     STOCK's `lib/firmware/phy11g.bin` are ALL md5 `ab813fa2bcd34cc9`, 49152 B,
			     version `PHY_1V6_11G_IP_AR10_A21_R8435_A134_T002C_6vB`. Stock ships ONE file
			     and loads it silently. */
			if (memcmp(version, "PHY_1V5", 7) != 0 &&
			    memcmp(version, "PHY_1V6", 7) != 0) {
				error_cause = "wrong firmware device";
				goto error_release;
			}
			memcpy(ctrl->lan_gphy_fw_version, version, sizeof(version));
		}
	}

	/* copy firmware data*/
	memcpy((void*)(ONU_SBS0RAM_BASE | load_offset), fw->data, fw->size);
	ctrl->lan_gphy_fw_ram_addr = (ONU_SBS0RAM_BASE | load_offset);

	printk(KERN_INFO DEBUG_PREFIX " GPHY Firmware loaded into RAM (%s)\n", name);

error_release:
	release_firmware(fw);

error_out:
	if (error_cause) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading GPHY firmware '%s' (%s)\n",
		       name, error_cause);
		return -1;
	}

	return 0;
}

int onu_gphy_firmware_download(struct onu_control *ctrl, const char *name)
{
	int ret;
	/*@ #FAITHFUL-999zzzw7 (3 of 3): AUTOMATIC, not static. The writes here were already bounded
	   (`snprintf(..., sizeof(dirname), ...)` on both arms), so this is the re-entrancy half of
	   the family alone -- a file-scope buffer shared by every concurrent caller where the oracle
	   uses stack. No behavioural change on a single caller. The separate a1x/a2x retry residue
	   below is UNTOUCHED and still filed. */
	/*@ #FAITHFUL-FIX(unused locals): `dirname` is a vestige of the a2x/ firmware retry that
	   999zzzzd2 removed — nothing reads it. Codegen-neutral. */

	ret = gphy_firmware_download(ctrl, name, 1);
	/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzd2): THE `a1x/`/`a2x/` RETRY IS DELETED, AND IT WAS LOADING
	   FIRMWARE WITH THE VERSION CHECK TURNED OFF.
	   ⛔ THE PART THAT MAKES THIS MORE THAN TIDYING: the retry called
	     `gphy_firmware_download(ctrl, dirname, 0)` — last argument `check_version = 0`. So when
	     the verified request was rejected, this reloaded THE SAME BYTES under a second name with
	     the `PHY_1V5`/`PHY_1V6` gate BYPASSED. That is how it appeared to "succeed", and it is
	     why our boot logs showed `Error loading GPHY firmware … (wrong firmware device)` followed
	     immediately by `GPHY Firmware loaded into RAM (a2x/phy11g.bin)`. With `999zzzzd1` the
	     first request now passes WITH verification, so this path is dead — and deleting it
	     removes an unverified-load path rather than merely a log line.
	   ✅ THE DECODE THE OLD COMMENT ASKED FOR IS NOW DONE. It said deleting this "deserves its
	     own decode of whether the oracle retries at all". Measured: the oracle's
	     `onu_gphy_firmware_download` @0x4d4cc (688 B) calls **`request_firmware` exactly 1x**
	     (`re_callees`: memcmp 2, printk 2, release_firmware 2, request_firmware 1, memcpy 1) and
	     contains **ZERO snprintf/sprintf/scnprintf calls** in its whole span. One request, no
	     prefix, no retry. `a2x` occurs ZERO times in all 1,022,908 bytes of the oracle, with
	     `sfu/` as the positive control.
	   ⚠ `is_falcon_chip_a1x()` disappears with it — the FOURTH ours-only chip predicate this
	     tree has removed where the oracle has none (`optic_mpd_cint_set`, the GPHY version gate,
	     and now this). */

	return ret;
}

/*@ #KERNEL-API(999zzzzzzzzz94) — the four ltq_sysctl-shim windows (onu_reg_tbl rows marked `shared'). 7.5.1 has no such
   rows (it reaches those blocks through ltq_sysctl_* imports 6.12 does not export), and on 6.12 each window is already
   owned by a mainline clock-controller / status driver (onu_probe's comment, item 2), so a claim can only fail. They are
   mapped without one: no reservation was ever held, so behaviour is unchanged and the boot log loses four ours-only
   "Requesting mem reqion failed" lines. On failure it prints onu_probe's own ioremap error. */
static void *onu_map_shared(const unsigned long addr, const unsigned long size, const char *name)
{
	unsigned long phys_addr = (addr & ~KSEG1);
	void *ptr = ioremap(phys_addr, size);

	if (!ptr)
		printk(KERN_ERR DEBUG_PREFIX " Error in ioremap (%s at 0x%08lX)\n", name, phys_addr);
	return ptr;
}

/*@ #FAITHFUL-FIX(999zzzzx0), W400 ONU-21: the windows onu_probe claimed, released last in onu_exit. The oracle
   releases none; request_mem_region stores the caller's NAME pointer (kernel/resource.c), so after an rmmod
   /proc/iomem named freed module memory and a re-insmod found every window busy. Nothing reads this while loaded. */
static struct { unsigned long start, size; } onu_region[40];
static unsigned int onu_region_n;

void * onu_probe(const unsigned long addr, const unsigned long size,
		 const char *name)
{
	struct resource *ioarea;
	void *ptr;
	unsigned long phys_addr = (addr & ~KSEG1);

	/*@ ⛔⛔ WHY THE FOUR SHIM WINDOWS (sys_eth / sys_gpe / status / sys1) ARE NOT CLAIMED HERE — they go through
	   onu_map_shared() since 999zzzzzzzzz94 (user, 2026-09-27: option (c) of item 6 taken). Until then this function
	   claimed them and printed "Requesting mem reqion failed … try anyway" four times per boot.
	   #FINDING(2026-09-03, user-reported for the 2nd time). The history below is kept for its FACTS (items 2-5).

	   1. THE MESSAGE IS THE ORACLE'S OWN, NOT A PORT ARTEFACT.
	      · The string, TYPO INCLUDED, is in 7.5.1 `mod_onu.ko` at file offset 0x9f5c4.
	      · `onu_probe`'s callee set matches the oracle function-for-function and
	        count-for-count, modulo two kernel-API renames:
	          ORACLE @0x4d77c (308 B): printk 3x · __request_region 1x · __release_region 1x
	                                   · __ioremap 2x
	          OURS         (260 B):   _printk 3x · __request_region 1x · __release_region 1x
	                                   · ioremap_prot 2x
	      · Both sides print through a BARE printk, so this is NOT debug-level gated on either
	        side — unlike the alarm/LOL/SyncE messages, which WERE ours-only level divergences
	        (the optic debug-threshold fix and the SyncE level fix). ⇒ If stock hit this condition it would print the
	        identical line.
	      🔴 CORRECTED 2026-09-27 (999zzzzzzzzz88992, W614 §B.2 step 8): this comment used to say "stock's CLAIM
	        SUCCEEDS and ours FAILS". Stock NEVER MAKES these four claims. 7.5.1's onu_probe table (.rodata+0x1ce40)
	        has 23 rows, gtc … sbs0red; it has no sys_eth / sys_gpe / status / sys1 symbol at all and 0 relocations
	        to such names — it reaches those blocks through its 18 ltq_sysctl_* imports, which 6.12 does not export.
	        The four rows are OURS (the ltq_sysctl shim's windows, onu_reg_tbl's "4 KAPI rows"), so the four lines
	        are ours-only prints of ours-only claims, exactly like mod_optic's `optic|sys1` (DEVIATIONS §D).

	   2. WHY OURS FAILS — measured from /proc/iomem on the running clone. Each of the four
	      regions is already owned by a MAINLINE 6.12 DTS node that did not exist as a separate
	      driver in stock's 3.10 lantiq tree:
	        onu|sys_gpe @0x1D700000 -> clock-controller@700000 (0x1d700000-0x1d7000ff)
	        onu|sys_eth @0x1DB00000 -> clock-controller@b00000 (0x1db00000-0x1db000ff)
	        onu|status  @0x1E802000 -> status@802000           (0x1e802000-0x1e80207f)
	        onu|sys1    @0x1EF00000 -> clock-controller@f00000 (0x1ef00000-0x1ef000ff)
	      ⇒ This is FINISH_PLAN §0 row 7, the one row that MUST differ, and it is now measured
	        with the exact owner of each page rather than asserted.

	   3. ⛔ THE ADDRESSES CANNOT BE CHANGED — THEY ARE THE SILICON'S, AND MAINLINE PROVES IT
	      INDEPENDENTLY. `target/linux/lantiq/dts/falcon.dtsi` labels those very nodes
	      `clock_sysgpe` (:61), `clock_syseth` (:101) and `clock_sys1` (:251) — the SAME NAMES
	      this driver uses for `sys_gpe`/`sys_eth`/`sys1`, at the SAME addresses. Two codebases
	      written by different people years apart identify the same registers by the same names.
	      ⚠ AND `request_mem_region` IS NOT AN ALLOCATOR: it hands out nothing, it is a
	        bookkeeping CLAIM whose entire purpose is to detect exactly this double-use. There is
	        no alternative address to pick; a different address would be different silicon.

	   4. 🔴 IT IS NOT PURELY COSMETIC. The windows do not merely touch, they COINCIDE — the
	      highest register offset in each of our reg headers vs the claimed size:
	        sys_gpe 0x0FC vs 0x100 · sys_eth 0x0C8 vs 0x100 · sys1 0x0FC vs 0x100
	      and we WRITE three of the four (call-site census over our own .c files):
	        sys_eth 7 writes / 7 reads · sys_gpe 4 / 6 · sys1 1 / 0 · status 0 / 4 (read-only)
	      ⇒ Every register we write on those three pages lies inside a window a mainline
	        clock-controller driver claims. They are the lantiq SYSCON clock-gate/reset bits, so
	        two drivers can write the same bits.

	   5. ⚠ WHY IT IS NOT BITING TODAY, AND THE ORDERING IS ACCIDENTAL: `clk_disable_unused` is a
	      late_initcall (~1-2 s) and this module loads at t~24 s, so the kernel's gate-off pass
	      runs BEFORE we enable anything by MMIO. That is luck of module load time, not design.
	      ⛔ THE RESIDUAL RISK IS ANY LATER clk OPERATION — a runtime clk_disable, or
	        suspend/resume — which could gate off clocks this driver enabled by direct MMIO.
	        Nothing on this port exercises that today (there is no PM story), which is precisely
	        why it is written down instead of remembered.
	      ⚠ UNMEASURED, do not assume either way: CONFIG_COMMON_CLK debugfs is OFF on the clone,
	        so `clk_summary` does not exist and whether those clocks have any clk-API consumer
	        could not be checked.

	   6. ⇒ (c) TAKEN 2026-09-27 (999zzzzzzzzz94). Its old objection — "a divergence from the oracle, which claims" —
	      was refuted by the correction under item 1: 7.5.1 makes no such claim, so not claiming is the closer port.
	      The options as first written:
	      (a) acquire those clocks through the kernel clk API instead of MMIO — the "correct
	          Linux" answer and the one that removes the message properly, but a substantial
	          integration change and a deliberate divergence from the oracle;
	      (b) drop the DTS clock-controller nodes so nothing else claims the pages — risky,
	          they may supply clocks other drivers need;
	      (c) skip request_mem_region for just these four and ioremap directly — identical
	          observable behaviour and 4 fewer log lines, but a divergence from the oracle,
	          which claims and falls through exactly as below.
	      ⭐ IF A SUSPEND/RESUME OR PM STORY IS EVER WANTED ON THIS PORT, (a) STOPS BEING
	        OPTIONAL. That is the trigger to revisit this comment. */
	ioarea = request_mem_region(phys_addr, size, name);
	if (!ioarea) {
		/*@ #FAITHFUL-PORT 7.5.1 severity. The oracle prints this one at KERN_WARNING and only
		   the ioremap failure below at KERN_ERR; we had both at KERN_ERR. Measured from the
		   binaries rather than inferred -- a printk level is the two bytes in front of the
		   format string, and they differ: oracle b'\x01' '4' (KERN_WARNING) against ours
		   b'\x01' '3' (KERN_ERR) at the same literal, while the `Error in ioremap` literal
		   two blocks down reads b'\x01' '3' on BOTH sides.
		   ⭐ The oracle's split is also the semantically right one, which is why it is worth
		     matching rather than merely copying: request_mem_region failing is SOFT -- the
		     very next statement remaps anyway and the function carries on -- while ioremap
		     failing is terminal. We had escalated a warning into an error.
		   ⚠ THE COMMENT ABOVE USED TO CLAIM THESE LINES WERE BYTE-IDENTICAL TO STOCK'S ("If
		     stock hit this condition it would print the identical line"). That was right about
		     the TEXT and wrong about the LEVEL, and nothing had ever compared the level. The
		     rest of that comment stands, with the 2026-09-27 correction above: stock makes no
		     such claim — the four are ours-only (FINISH_PLAN section 0 row 7, kernel API). */
		printk(KERN_WARNING DEBUG_PREFIX
			" Requesting mem reqion failed (%s at 0x%08lX), "
			"try anyway\n", name, phys_addr);

		/* WORKAROUND: try to remap even if request has failed! */
		ptr = ioremap(phys_addr, size);
		if (!ptr) {
			printk(KERN_ERR DEBUG_PREFIX
				" Error in ioremap (%s at 0x%08lX)\n",
				name, phys_addr);
			return NULL;
		} else
			return ptr;
	}
	ptr = ioremap(ioarea->start, resource_size(ioarea));
	if (!ptr)
		goto err_release_mem_region;
	if (onu_region_n < ARRAY_SIZE(onu_region)) {
		onu_region[onu_region_n].start = phys_addr;
		onu_region[onu_region_n].size = size;
		onu_region_n++;
	}
	return ptr;

err_release_mem_region:
	printk(KERN_ERR DEBUG_PREFIX " Error probing mem reqion (%s)\n", name);
	release_mem_region(phys_addr, size);
	return NULL;
}

u32 onu_gpon_link_status_get(void)
{
	return onu_control[0].ploam_ctx.curr_state == PLOAM_STATE_O5 ? 1 : 0;
}

u32 onu_gpon_packet_count_get(const u8 rx)
{
	if(rx) {
		struct gpe_cnt_ictrlg_val rx;
		ictrlg_counter_get(&rx);
		return rx.rx_gem_frames_total;
	} else {
		struct gpe_cnt_octrlg_val tx;
		octrlg_counter_get(&tx);
		return tx.tx_gem_frames_total;
	}
	return 0;
}

u32 onu_mac_link_status_get(const u8 idx)
{
	/*@ #FAITHFUL-999zzzzt7 (W325 W4-§19): ORACLE @0x4d900-0x4d90c `andi $4,$4,0xff; sltiu $3,$4,0x4; beqz` ->
	   `move $2,$zero`: idx >= 4 returns 0. Ours read lan_link_status[idx] unbounded -- up to
	   ctrl+0x17CB0, into lan_force_link / lan_wol_cfg -- on an EXPORTED symbol. ⚠ Do NOT add
	   the same bound to onu_mac_packet_count_get below: the oracle @0x4d944 has the `andi`
	   and no `sltiu` there, so bounding it would be a new divergence. */
	if (idx >= ONU_GPE_MAX_ETH_UNI)
		return 0;
	return onu_control[0].lan_link_status[idx].up;
}

u32 onu_mac_packet_count_get(const u8 idx, const u8 rx)
{
	if (onu_control[0].lan_link_status[idx].up)
		/*@ 7.5.1 oracle (@0x4d944): enable-check on logical idx, but the
		 * counter read uses the physical LAN-port 3-idx (Option-B
		 * logical-UNI->physical-GMAC inversion). Verified vs mod_onu.ko. */
		return rx ? ictrll_pcnt_get(3 - idx) : octrll_pcnt_get(3 - idx);
	else
		return 0;
}

void onu_time_to_tm(uint32_t totalsecs, int offset, struct onu_tm *result)
{
	struct tm tm_time;

	time64_to_tm((time64_t)totalsecs, offset, &tm_time);

	result->tm_sec 	= (uint8_t)tm_time.tm_sec;
	result->tm_min 	= (uint8_t)tm_time.tm_min;
	result->tm_hour = (uint8_t)tm_time.tm_hour;
	result->tm_mday = (uint8_t)tm_time.tm_mday;
	/*@ 7.5.1 oracle @0x4dcf8: tm_mon 0-11 -> 1-12 (+1 @0x4dd38); tm_year is years-since-1900
	 * -> full year (+1900/0x76c @0x4dd24). Both time_to_tm (3.10) and time64_to_tm (6.12) use
	 * the standard struct tm conventions, so the raw copies were off by 1 month and 1900 years. */
	result->tm_mon 	= (uint8_t)(tm_time.tm_mon + 1);
	result->tm_year = (uint16_t)(tm_time.tm_year + 1900);
	result->tm_wday = (uint8_t)tm_time.tm_wday;
	result->tm_yday = (uint16_t)tm_time.tm_yday;
}

unsigned long onu_elapsed_time_sec_get(unsigned long ref)
{
	unsigned long time_sec = jiffies / HZ;

	return time_sec >= ref ? time_sec - ref :
				 (ULONG_MAX/HZ - ref) + time_sec;
}

#ifdef INCLUDE_CLI_SUPPORT
char *onu_strsep(char **stringp, const char *delim)
{
	return strsep(stringp, delim);
}
#endif

static int onu_die_notify(struct notifier_block *self, unsigned long cmd,
			  void *ptr)
{
	struct die_args *args = (struct die_args *)ptr;
	struct pt_regs *regs = args->regs;

	if (regs->cp0_status & ST0_NMI)
		printk(KERN_ERR DEBUG_PREFIX " NMI!\n");

	/* return NOTIFY_STOP to don't call further notifiers */
	return NOTIFY_DONE;
}

static struct notifier_block onu_die_notifier = {
	.notifier_call = onu_die_notify,
};

/**
   Initialize the driver module.

   \return
   - 0 on success
   - Error code

   \remarks
   Called by the kernel.
*/
/*@ #IRQ-TRIO: mirror of the oracle's anonymous request helper (.text.unlikely+0x148):
 * irq_create_mapping(hwirq) then request_threaded_irq(virq, handler, NULL,
 * flags|IRQF_ONESHOT, name, NULL) — PRIMARY-only, dev_id NULL. The oracle never frees them
 * (it frees only the 8 onu_irq_tbl lines in onu_exit); ours records each virq it got and
 * onu_exit frees them (#FAITHFUL-FIX(999zzzzx0), W400 ONU-01 — after an rmmod their handlers
 * pointed into freed text and a re-insmod got -EBUSY). 6.12 delta: the mapping needs the
 * ICU domain (the oracle's NULL-host call works only on 3.10 where virq==hwirq).
 * #FAITHFUL-PORT(473 aux irq mapping) — 999zzzzzzzzz88992, W614 §B.1: a 0 mapping requests NOTHING (`beqz $2' @0x178
 * -> the -1 exit @0x1a0), and neither arm prints — the oracle's helper has no print and onu_init ignores its rc. Ours
 * used to fall back to virq = hwirq and request anyway, and to log a failed request at KERN_ERR. */
static unsigned int onu_aux_virq[3];
static unsigned int onu_aux_virq_n;

static void __init onu_aux_irq_request(unsigned int hwirq, irq_handler_t handler,
				       unsigned long flags, const char *name)
{
	struct device_node *np = of_find_compatible_node(NULL, NULL, "lantiq,icu");
	struct irq_domain *dom = np ? irq_find_host(np) : NULL;
	unsigned int virq = dom ? irq_create_mapping(dom, hwirq) : 0;

	of_node_put(np);
	if (!virq)
		return;
	if (request_threaded_irq(virq, handler, NULL, flags | IRQF_ONESHOT | IRQF_NOBALANCING,	/* gpon cpu0 island */
				 name, NULL) == 0 &&
	    onu_aux_virq_n < ARRAY_SIZE(onu_aux_virq))
		onu_aux_virq[onu_aux_virq_n++] = virq;
}

/* #68/950: the pin-select platform drivers live with the rest of the pinctrl layer in
   drv_onu_gpe.c, next to its consumers (onu_gpio005_mode_set / onu_asc1_pin_enable /
   onu_asc0_pin_function_set). Declared here in the extern style this file already uses for
   cross-TU symbols (cf. common_function_table, psm_func_tbl). */
extern int onu_pinctrl_drivers_register(void);
extern void onu_pinctrl_drivers_unregister(void);
extern void lan_netdev_os_exit(void);	/*@ #FAITHFUL-PORT(441): drv_onu_gpe.c, called from onu_exit */

int __init onu_init(void)
{
	int res = 0, i, j;

	/*@ #FAITHFUL-999zzzzw3: 7.5.1 prints the banner at KERN_ERR ($LC116 = "\x01" "3%s\n", .init.text+0x3c).
	   #FAITHFUL-DEVIATION(print level info) (W684, DEVIATIONS B44): ours at KERN_INFO — a version banner is not an error. Same text. */
	printk(KERN_INFO "%s" ONU_CRLF, &onu_whatversion[4]);
	/*@ #FAITHFUL-DEVIATION(driver build tag) (DEVIATIONS §B, user 2026-10-07): which Peter-Pon build this is — the banner above and
	   onu_ver_str (the version ioctl) stay 7.5.1.0; a boot log could not tell ours from stock2's without this line. */
	printk(KERN_INFO "Peter-Pon driver " PP_DRIVER_REV " (a port of the 7.5.1.0 driver above)" ONU_CRLF);

	onu_debug_lvl = ONU_DBG_ERR;

	/*@ #68/950 + #FAITHFUL-999zzzzw3 (W385 §6): the three platform_driver_probe calls come HERE in 7.5.1
	   (.init.text+0x58/+0x88/+0xb8), before reg_dump_enable, onu_ioctl_check and __register_chrdev. They bind
	   the three pin-select DT nodes so the driver can mux the io5/PPS/NTR and ASC0/ASC1 pads. Not fatal if a
	   node is absent — the oracle ignores all three return values and its pinctrl selector answers -2 on a
	   NULL handle. The probes store only file-statics, so the onu_control memset below cannot undo them; every
	   error exit leaves through `out:', which unregisters them. Bodies + evidence: drv_onu_gpe.c and
	   port_scoping/TOD_PIN_CFG_SET_ORACLE_SPEC.md §3. */
	(void)onu_pinctrl_drivers_register();

	reg_dump_enable = 0;

	/*@ #FAITHFUL-999zzzzv5 (W376 §1B): ORACLE onu_init @0x0e4 `jal onu_ioctl_check' (the reg_dump_enable := 0
	   store above is that jal's DELAY SLOT @0x0e8); non-zero -> onu_debug_print(2, "IOCTL consistency
	   check failed") @0x0fc and return -5 (`addiu $2,$zero,-0x5' @0x108, delay slot of `j 0x48c'),
	   before __register_chrdev, so there is nothing to unwind. Replaces the #130 note that stood
	   here: 4.5.0's six calls were logging only, 7.5.1's one call is a gate. */
	if (onu_ioctl_check() != 0) {
		ONU_DEBUG_ERR("IOCTL consistency check failed");
		res = -5;
		goto out;
	}

	major_number = register_chrdev(0, ONU_NAME, &onu_fops);
	if (!major_number) {
		ONU_DEBUG_ERR("can't get major number");
		res = -ENODEV;
		goto out;
	}

	gpon_class = class_create("gpondev");
	if (IS_ERR(gpon_class)) {
		res = PTR_ERR(gpon_class);
		ONU_DEBUG_ERR("can't create class");
		goto out_unreg_chrdev;
	}

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		dev[i] = device_create(gpon_class, NULL, MKDEV(major_number, i),
				       NULL, "onu%d", i);
		if (IS_ERR(dev[i])) {
			/*@ #FAITHFUL-FIX(onu init unwind) — DEVIATIONS §C (W400 ONU-05, W419): the
			   oracle returns 0 here (@0x1d0 -> 0x46c, $16 = 0 from @0xf0) and leaves a
			   loaded module with no chrdev/class, which onu_exit then frees again. */
			res = PTR_ERR(dev[i]);
			goto out_destroy_devices;
		}
	}

	memset(onu_control, 0x00, sizeof(onu_control));

	/*@ 🔴🔴 #999zzzza5 — THE BRACES ARE LOAD-BEARING AND THEIR ABSENCE PANICKED THE BOX.
	   r306 appended the gpe_fwd_lock line to a BRACELESS `for`, so it ran ONCE after the
	   loop with i == MAX_ONU_INSTANCES: an out-of-bounds write past onu_control, and NO
	   real instance ever had gpe_fwd_lock initialised. The memset above then left every
	   instance's semaphore at count==0 (permanently held) with wait_list.next == NULL.
	   Measured on the r311 RAM boot: `omcid.real` issued the FIO that reaches
	   gpe_fwd_tables_cleanup at t=134 s, `down_interruptible` dereferenced
	   sem->wait_list.next, and the box took `CPU 0 Unable to handle kernel paging request
	   at virtual address 00000000, epc == ___down_common+0x2c` -> Kernel panic.
	   ⚠ THE COMMENT BELOW ALREADY WARNED ABOUT EXACTLY THIS FAILURE and the added line
	   defeated it by sitting outside the loop -- a warning cannot protect code that does
	   not execute.
	   ⚠ AND GCC SAID SO, in every build since r306:
	     drv_onu_linux.c:2369: warning: this 'for' clause does not guard...
	       [-Wmisleading-indentation]
	     drv_onu_linux.c:2371: note: ...this statement, but the latter is misleadingly
	       indented as if it were guarded by the 'for'
	   Eleven blessed images and seven green oracle-fidelity axes did not read it. Gate 4c
	   now does.
	   ⛔ Do NOT drop the braces again to "match the original one-liner". */
	/*@ #124: cnt_lock is a SEMAPHORE, and the memset above leaves a semaphore at count==0
	   -- i.e. permanently held. A zeroed spinlock reads as "unlocked", so the old code got
	   away with initialising it much further down (after device_create had already
	   published /dev/onu0). Initialise both here, at the earliest correct point, so no
	   ioctl or timer thread can ever meet an uninitialised-and-therefore-locked
	   semaphore.
	   #FAITHFUL-FIX(onu init sema order) — DEVIATIONS §C (W614 §B.2 step 7): 7.5.1 initialises its semaphores
	   inside onu_device_init (+0x3dc), after device_create has published /dev/onu0, so an ioctl racing insmod
	   meets a memset-zero semaphore (the r311 panic shape above). Ours initialises them here, first. */
	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		sema_init(&onu_control[i].cnt_lock, 1);
		sema_init(&onu_control[i].gpe_fwd_lock, 1);	/*@ #FAITHFUL D-wave8g */
	}

	for (i = 0; i < ARRAY_SIZE(onu_reg_tbl); i++) {
		*onu_reg_tbl[i].reg = onu_reg_tbl[i].shared
			? onu_map_shared(onu_reg_tbl[i].base, onu_reg_tbl[i].size, onu_reg_tbl[i].name)
			: onu_probe(onu_reg_tbl[i].base, onu_reg_tbl[i].size, onu_reg_tbl[i].name);
		if (*onu_reg_tbl[i].reg == NULL) {
			/*@ #FAITHFUL-FIX(onu init unwind): release what the earlier probes claimed */
			res = -ENOMEM;
			goto out_release_regions;
		}
	}

	/*@ #IRQ-TRIO (oracle .init.text 0x234/0x24c/0x268, same sequence position: right
	   after the device/probe loop): fsqm(83)+fsqm_err(147) flags 0x100|ONESHOT,
	   pre_wdt(65) ONESHOT-only. See onu_aux_irq_request + the handler comments. */
	onu_aux_irq_request(FALCON_IRQ_FSQM, onu_isr_fsqm,
			    IRQF_PROBE_SHARED, "fsqm");
	onu_aux_irq_request(FALCON_IRQ_FSQM_ERR, onu_isr_fsqm_err,
			    IRQF_PROBE_SHARED, "fsqm_err");
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6,15,0))
	hrtimer_setup(&onu_pre_wdt_timer, onu_pre_wdt_poll, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);	/*@ #FAITHFUL-DEVIATION(pre_wdt episode) */
#else
	hrtimer_init(&onu_pre_wdt_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);	/*@ #FAITHFUL-DEVIATION(pre_wdt episode) */
	onu_pre_wdt_timer.function = onu_pre_wdt_poll;
#endif
	onu_pre_wdt_live = true;
	onu_aux_irq_request(FALCON_IRQ_PRE_WDT, onu_isr_pre_wdt, 0, "pre_wdt");
	/*@ (the pinctrl drivers are registered at the top, where 7.5.1 registers them — #FAITHFUL-999zzzzw3) */

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	onu_proc_install();
#endif

	/*@ #124 oracle .init.text+0x30C..0x39C: arm every timer, then give each DEFERRED timer
	   its own completion + kthread so its body runs in process context. */
	for (i = 0; i < ONU_MAX_TIMER; i++) {
		/*@ #FAITHFUL-DEVIATION(hrtimer slots): the oracle's init_timer_key (.init.text+0x318) becomes an
		   ABSOLUTE, softirq-expiry hrtimer (struct onu_timer_slot, onu_timer_expiry()). */
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6,15,0))
		hrtimer_setup(&onu_timer[i].timer, onu_timer_handler, CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
#else
		hrtimer_init(&onu_timer[i].timer, CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
		onu_timer[i].timer.function = onu_timer_handler;
#endif
		onu_timer[i].stale = false;
		onu_timer[i].live = true;
		onu_timer[i].max_run = 0;
		onu_timer[i].stop = false;
		onu_timer[i].task = NULL;

		if (!onu_timer_deferred[i])
			continue;

		init_completion(&onu_timer[i].done);
		onu_timer[i].task = kthread_create(onu_timer_thread,
						   (void *)(unsigned long)i,
						   "timer/onu-%d", i);
		if (IS_ERR(onu_timer[i].task)) {
			/*@ #FAITHFUL-999zzzzv5 (W376 §1B): ORACLE onu_init @0x378-0x390 -- `sltiu $2,$2,-0xfff' @0x37c,
			   `beqz $2,0x390' @0x380 skips ONLY wake_up_process; `sw $20,0x8($16)' @0x390 stores the
			   result either way and the loop goes on: no print, no abort, no return code. The timer
			   then never runs its body (its callback only complete()s) -- on stock as here. We had an
			   ERR print and `return -ENOMEM', i.e. the whole module refused to load.
			   ⚠ The ONE difference kept: we store NULL where the oracle stores the ERR_PTR, because
			   the oracle's onu_exit then hands that ERR_PTR to kthread_stop (.exit.text @0x148, no
			   IS_ERR test) and oopses on rmmod; onu_timer_threads_stop() skips a NULL task.
			   Observable only at unload after a failed kthread_create. */
			onu_timer[i].task = NULL;
			continue;
		}
		gpon_island_kthread_bind(onu_timer[i].task);	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island) */
		wake_up_process(onu_timer[i].task);
	}

	/*@ #FAITHFUL-999zzzzv2 (W361 §5.1; SUPERSEDES the 999zzzzk0 note that stood here, which said the oracle never
	   names or initialises a global slot): ORACLE onu_init .init.text 0x3a4..0x3d8 -- after the timer
	   kthreads (@0x2f4..0x3a0) and before onu_device_init (@0x3dc) -- walks all 16 global_onu_locks
	   slots (`addiu $2,$2,0x18' @0x3d8) storing +0x0 = the slot's name from .rodata+0x1d024[k] and 0 into
	   +0x4/+0xc/+0x10/+0x14 (+0x8, the stamp, is not written). These are INLINE STORES, not
	   onu_spin_lock_init calls, so 999zzzzk0's census ("onu_spin_lock_init has exactly TWO call sites:
	   onu_fifo_init and psm_init") was right about CALLS and wrong to conclude the slots stay unnamed.
	   Open-coded for the same reason: a call would add an onu_init -> onu_spin_lock_init edge the oracle
	   does not have. ⚠ W366 §1e asks for this range to be re-read in the oracle. */
	for (i = 0; i < ARRAY_SIZE(onu_global_lock_tbl); i++) {
		onu_lock_t *slot = onu_global_lock_tbl[i];

		slot->name = onu_global_lock_name[i];
		slot->max_hold = 0;
		slot->worst = NULL;
		slot->count = 0;
		slot->ctx_flags = 0;
	}

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		/* cnt_lock is sema_init()ed above, right after the onu_control memset */ /*@ #124 */
		/*@ #FAITHFUL D-wave8d: mdio_lock is an onu_sema_t now -- sema_init like
		   cnt_lock. sema_init() cannot fail, so the old error/continue arm is gone;
		   note that `continue` used to SKIP the per-UNI lan_lock init below it. */
		sema_init(&onu_control[i].mdio_lock, 1);

		/*@ #FAITHFUL D-wave8d: lan_lock[] is an onu_sema_t array now; the oracle's
		   own init prints "can't init lan %u lock" on failure, but sema_init()
		   cannot fail, so there is no error arm to reproduce. */
		for (j = 0; j < ONU_GPE_MAX_ETH_UNI; j++)
			sema_init(&onu_control[i].lan_lock[j], 1);

		if (IFXOS_MutexInit(&onu_control[i].list_lock) != IFX_SUCCESS) {
			ONU_DEBUG_ERR("can't init list_lock mutex %d", i);
			continue;
		}
		if (IFXOS_MutexInit(&onu_control[i].omci_lock) != IFX_SUCCESS) {
			ONU_DEBUG_ERR("can't init omci_lock mutex %d", i);
			continue;
		}

		sema_init(&onu_control[i].irq_mask_sema, 1);
	}

	/*@ #FAITHFUL-999zzzzw3 (W385 §6): NO IRQ-mask write here. 7.5.1's onu_init never touches the mask (its writers
	   are onu_irq_enable/add/remove @0x4c834/0x4c8c4/0x4c950); hwirq 92 "config" first arrives with
	   onu_line_enable_set's onu_irq_enable(0xcb). An `onu_irq_add(FSQM|FSQM_ERR|PRE_WDT)' stood here from before
	   onu_aux_irq_request existed: FSQM's bit IS the SCE bit (1<<7), so it requested hwirq 92 at load. fsqm,
	   fsqm_err and pre_wdt are requested above by onu_aux_irq_request, outside the mask, as in the oracle. */

	/*@ #FAITHFUL-999zzzzu4 (r531 boot panic; supersedes 999zzzzt9's placement, W328 §4.4): ORACLE onu_device_init
	   @0x20364-0x203a0 opens with gpe_device_capability_get(ctrl + 0xF134); a non-zero rc prints
	   'GPE capability get failed, ret=%d' at level 2 and propagates, and onu_init (.init.text+0x3e4)
	   prints 'device %u init failed' and aborts with -ENODEV (`addiu $16,$zero,-0x13` @+0x404).
	   WHERE in onu_init: the oracle's .init.text order is __register_chrdev @0x128, __class_create
	   @0x16c, device_create @0x1c0, onu_probe @0x20c (the register bases), ..., kthread_create_on_node
	   @0x370, onu_device_init @0x3dc, onu_cli_init @0x428 -- so the capability read runs AFTER the
	   register mapping and the timer threads, right before the CLI init. That is here. 999zzzzt9
	   placed it after the onu_control memset, before the onu_reg_tbl probe loop, from W328 §4.4's
	   inference about the device_init BODY order; the first act of the module was then
	   status_chipid_get through a NULL base: r531 `CPU 0 Unable to handle kernel paging request at
	   virtual address 0000000c, epc onu_register_read+0x10, ra status_chipid_get+0x2c` ->
	   gpe_device_capability_get+0xbc -> init_module+0x144, Kernel panic at +27.8 s, eight blessed
	   images (r528-r531) carried it unbooted. The cache itself is the file-static in drv_onu_gpe.c. */
	res = (int)gpe_capability_cache_init();
	if (res != 0) {
		ONU_DEBUG_ERR("GPE capability get failed, ret=%d", res);
		/*@ #FAITHFUL-999zzzzw3: onu_init's own line after onu_device_init fails ($LC131, level 2, @0x3f4) */
		ONU_DEBUG_ERR("device %u init failed", 0);
		res = -ENODEV;
		goto out_stop_timer_threads;	/* the cache read the STATUS block through the mapped base */
	}

	/*@ #FAITHFUL-PORT(999zzzzb3) + #FAITHFUL-999zzzzw3 (W385 §6): the oracle calls psm_init from onu_device_init,
	   directly between the second IFXOS_MutexInit and the gpio_request that opens the GPIO5 probe (@0x20514), and
	   onu_device_init returns BEFORE onu_cli_init / onu_hot_plug_state / register_die_notifier / optic_register_*.
	   Our onu_device_init is merged into this function, so both belong right here (they used to run last).
	   Init ORDER is FINISH_PLAN §0 row 6 — the axis a callee-SET diff is structurally blind to.
	   #FAITHFUL-PORT(473 psm init fatal) — 999zzzzzzzzz876, W572: psm_init's failure IS fatal in the oracle:
	   @0x20514 `jal psm_init`, rc != 0 -> level 2 $LC44 "PSM init failed, ret=%d" @0x20530 and onu_device_init
	   RETURNS rc (@0x20538/0x2053c), so onu_init prints "device %u init failed" and unwinds to -ENODEV — the path
	   the capability failure above already takes. (This comment used to say @0x204f0 only printed; @0x204f0 is
	   the second IFXOS_MutexInit.)
	   #FAITHFUL-PORT (#223): the GPIO5 stuck-pin probe is the very TAIL of onu_device_init (@0x2053c-0x205c0) and
	   stores its result in ctrl+0x1364C. Without it the latch stays 0 and gpe_tod_pin_cfg_set takes the
	   OPPOSITE branch from stock — it accepts a pin configuration stock refuses. */
	res = psm_init(&onu_control[0]);
	if (res != 0) {
		ONU_DEBUG_ERR("PSM init failed, ret=%d", res);	/*@ $LC44 @0x2052c, a2 = rc */
		ONU_DEBUG_ERR("device %u init failed", 0);	/*@ onu_init $LC131 @0x3f4 */
		res = -ENODEV;
		goto out_stop_timer_threads;
	}

	onu_tod_pin_latch_probe();

	/*@ #FAITHFUL-DEVIATION(pon shared load) — DEVIATIONS §B, ours only: the shared-fibre engine's tick (a soft hrtimer armed
	   PINNED here, on the island). After every step that can fail, so no unwind path has to stop it; the PSM thread may
	   already call onu_pon_load_take_frm_period, whose state is statically initialised. */
	onu_pon_load_init();

#ifdef INCLUDE_CLI_SUPPORT
	onu_cli_init();
#endif

	onu_hot_plug_state(0, 0);

	/*@ #FAITHFUL-PORT 7.5.1 onu_init (#108, patch 840): hand mod_optic our OCTRLG laser-age
	   reader. Oracle @0x450: `R_MIPS_LO16 octrlg_laser_ageupdate` into a0, then
	   `jal optic_register_laser_age_update`.
	   ⭐ THIS IS THE CONSUMER HALF OF A CROSS-MODULE API WE ALREADY HAD ON BOTH SIDES BUT NEVER
	   CONNECTED. `octrlg_laser_ageupdate` has existed in drv_onu_ll_octrlg.c since the LL port;
	   mod_optic exported nothing to receive it until patch 840. The import showed as one of
	   #108's "3 missing optic_* imports" — but an absent import can mean the CONSUMER is
	   missing, not that the API was never mapped.
	   ⚠ Registered here and NOT in onu_hw_init, because the oracle registers from module init:
	   mod_optic's measure thread can fire before any ONU hardware bring-up. */
	/*@ ⭐ ORDER IS THE ORACLE'S, AND IT IS THE OPPOSITE OF WHAT WE HAD (#108 Step 6, patch
	   999zzm-onu). Verified from bytes in oracle mod_onu `onu_init`:
	     .init.text+0x440  jal register_die_notifier          (a0 = .data+0x10 in the DELAY SLOT
	                                                           at +0x444, i.e. &onu_die_notifier)
	     .init.text+0x44c  jal optic_register_laser_age_update (a0 = octrlg_laser_ageupdate+0 in
	                                                           the DELAY SLOT at +0x450)
	   So the die notifier goes in FIRST. We had the two statements the other way round.
	   ⚠ SEVERITY, STATED HONESTLY: practically null. Both calls are unconditional and touch
	   unrelated subsystems (a kernel panic/die notifier vs. a callback pointer read by
	   mod_optic's measure thread), and no realistic interleaving distinguishes them. This is
	   binding-rule-2 faithfulness on an init ORDER — exactly the observable FINISH_PLAN §0
	   row 6 exists for, and the row every gate we have is blind to, because `ko_audit`
	   compares callee SETS and sets have no order.
	   ⚠ onu_exit's order was ALREADY correct (unregister_die_notifier, then
	   optic_register_laser_age_update(NULL)) — do not "make it symmetric" with this change. */
	register_die_notifier(&onu_die_notifier);

	optic_register_laser_age_update(octrlg_laser_ageupdate);
	/*@ #FAITHFUL-999zzzzt6 (W325 W4-§13): ORACLE onu_init .init.text+0x458 `jal optic_register_los_pin_update`
	   with a0 = onu_rssi_los_handle (LO16 @+0x45c), immediately after the laser-age hook above.
	   The oracle's onu_exit does NOT unregister it (its relocs carry only optic_register_laser_age_update);
	   ours does since 999zzzzx0 (W400 ONU-02: mod_optic called it after rmmod mod_onu). */
	optic_register_los_pin_update(onu_rssi_los_handle);

	return 0;

out_stop_timer_threads:
	/*@ #FAITHFUL-FIX(onu init unwind): undo, in onu_exit's order, everything onu_init set up
	   before gpe_capability_cache_init (the oracle's ladder @0x46c is class + chrdev only). */
	while (onu_aux_virq_n)
		free_irq(onu_aux_virq[--onu_aux_virq_n], NULL);
	onu_timer_threads_stop();
#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	remove_proc_subtree("driver/" ONU_NAME, NULL);
#endif
out_release_regions:
	while (onu_region_n) {
		onu_region_n--;
		release_mem_region(onu_region[onu_region_n].start,
				   onu_region[onu_region_n].size);
	}
out_destroy_devices:
	for (i = 0; i < MAX_ONU_INSTANCES; i++)
		if (!IS_ERR_OR_NULL(dev[i]))
			device_destroy(gpon_class, MKDEV(major_number, i));
	class_destroy(gpon_class);
out_unreg_chrdev:
	unregister_chrdev(major_number, ONU_NAME);
out:
	/*@ #FAITHFUL-FIX(onu init unwind): 7.5.1's ioctl-check / chrdev / class failure exits (e.g. `return -5' @0x108)
	   leave the three pin-select platform drivers registered with their callbacks in the module being freed. */
	onu_pinctrl_drivers_unregister();	/*@ #FAITHFUL-999zzzzw3: registered first, so undone on every exit */
	return res;
}

/**
   Clean up the module if unloaded.

   \remarks
   Called by the kernel.
*/
void __exit onu_exit(void)
{
	int i, j;
	char buf[64];
	struct onu_device *p_dev, *pDelete;

	unregister_die_notifier(&onu_die_notifier);

	/*@ #FAITHFUL-PORT 7.5.1 onu_exit (#108, patch 840): drop the laser-age callback so
	   mod_optic's measure thread cannot `jalr` into an unloading module.
	   Oracle @0x30: `jal optic_register_laser_age_update` with `move $4, $zero` in the DELAY
	   SLOT ⇒ the argument is NULL, and the delay slot lands it before the call. Placed here,
	   immediately after unregister_die_notifier, because that is the oracle's order (0x28
	   then 0x30). */
	optic_register_laser_age_update(NULL);
	/*@ #FAITHFUL-FIX(999zzzzx0), W400 ONU-02: ...and the LOS hook onu_init registers right after it. The
	   oracle's exit drops only the laser-age hook, so after rmmod mod_onu the next mod_optic RX-alarm
	   pass (drv_optic_calc.c `p_ctrl->los_pin_update(...)`) jumped into freed text. */
	optic_register_los_pin_update(NULL);

	/*@ #FAITHFUL-PORT(441): the oracle's next step (@.exit.text+0x3c): drop the netdev platform device(s) that
	   lan_netdev_os_init (`lannoi`) created. drv_onu_gpe.c. */
	lan_netdev_os_exit();

	onu_irq_mask_set(0);
	/*@ #FAITHFUL-DEVIATION(pon shared load) — DEVIATIONS §B, ours only: stop the shared-fibre engine (its tick, then a running
	   pass, which finishes before this returns) while every register window is still mapped. */
	onu_pon_load_exit();
	/*@ #FAITHFUL-FIX(999zzzzx0), W400 ONU-01: the three aux lines onu_aux_irq_request took.
	   #FAITHFUL-DEVIATION(pre_wdt episode): first stop the episode poll — not live, so neither the handler re-arms it nor
	   the poll unmasks the line, then cancel it (waits for a running poll) — and only then free the line. An episode
	   still open leaves the line masked; free_irq() shuts it down either way, and a later request_irq() starts it
	   afresh (depth 0). */
	{
		unsigned long flags;

		spin_lock_irqsave(&onu_pre_wdt_lock, flags);
		onu_pre_wdt_live = false;
		spin_unlock_irqrestore(&onu_pre_wdt_lock, flags);
		hrtimer_cancel(&onu_pre_wdt_timer);
	}
	while (onu_aux_virq_n)
		free_irq(onu_aux_virq[--onu_aux_virq_n], NULL);

	/*@ #FAITHFUL-FIX(999zzzzx0) — DEVIATIONS §C `onu reload safety' (W614 §B.3): 7.5.1's exit has no PSM-thread
	   teardown (psm_exit @0x41764 is 8 B); after an rmmod its thread would run in freed text.
	   #999zzzzb5: stop the PSM FSM thread HERE, not next to tod_thread_stop() below.
	   OURS-ONLY (the oracle never stops it), and the POSITION IS FORCED rather than chosen:
	   the FSM handlers reach psm_timer_arm -> onu_timer_start -> hrtimer_start, so the thread must
	   be joined BEFORE onu_timer_threads_stop(), or an FSM iteration can re-arm ONU_TIMER_PSM
	   after it and the timer fires into freed text. (Since 999zzzzx0 that loop shuts every
	   timer down, which turns any later re-arm into a no-op — since
	   #FAITHFUL-DEVIATION(hrtimer slots) by clearing slot->live before hrtimer_cancel(); the order
	   stays.)
	   ⚠ Every interrupt-side producer of psm_event_set is already gone by here:
	   onu_irq_mask_set(0) above force-frees every entry of onu_irq_tbl. */
	psm_thread_stop();

	for (i = 0; i < MAX_ONU_INSTANCES; i++)
		device_destroy(gpon_class, MKDEV(major_number, i));

	unregister_chrdev(major_number, ONU_NAME);
	class_destroy(gpon_class);

	onu_timer_threads_stop();

	/*@ #68/950 — OURS, and a defect we decline to inherit: the oracle's complete
	   platform_driver_* import set is `platform_driver_probe` alone, so it never unregisters
	   and unloading it leaves three registered drivers pointing at freed text. Same class as
	   #124, where the oracle's own timer teardown could not terminate. */
	onu_pinctrl_drivers_unregister();

#ifdef INCLUDE_CLI_SUPPORT
	onu_cli_shutdown();
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	for (i = 0; i < ARRAY_SIZE(proc_entries); i++) {
		sprintf(buf, "driver/" ONU_NAME "/%s", proc_entries[i].name);
		remove_proc_entry(buf, 0);
	}
	remove_proc_entry("driver/" ONU_NAME, 0);
#endif

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		onu_control[i].run_worker = false;
		/*@ #FAITHFUL-FIX(999zzzzx0), W400 ONU-03: pe_fw[j]. The oracle (@0x1c0-0x1e4) releases
		   pe_fw[instance] num_pe times, leaking slots 1..num_pe-1's optional headers per rmmod. */
		for (j = 0; j < onu_control[i].num_pe; j++)
			onu_pe_fw_info_release(&(onu_control[i].pe_fw[j]));
	}
	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		IFXOS_ThreadDelete(&onu_control[i].worker_ctx, 2000);
		if (IFXOS_MutexGet(&onu_control[i].list_lock) == IFX_SUCCESS) {
			p_dev = onu_control[i].p_dev_head;
			while (p_dev) {
				pDelete = p_dev;
				p_dev = p_dev->p_next;
				onu_device_close(pDelete);
			}
			IFXOS_MutexRelease(&onu_control[i].list_lock);
		}
		IFXOS_MutexDelete(&onu_control[i].list_lock);
		/*@ #FAITHFUL-FIX(999zzzzx0): ours-only (the oracle deletes list_lock alone); a bValid clear, reload safety */
		IFXOS_MutexDelete(&onu_control[i].omci_lock);
		ploam_context_free(&onu_control[i]);
	}
	/*@ #FAITHFUL-PORT(999zzzzb5): THE ORACLE'S onu_exit TEARS THE ToD THREAD DOWN HERE, and we
	   had every one of its neighbours but this pair. Its ordered callee list runs
	   `... IFXOS_MutexDelete, ploam_context_free, IFXOS_ThreadDelete(ctrl+0x12F14, 2000),
	   IFXOS_EventDelete(ctrl+0x12F54), onu_device_exit, ...` — so this sits between callees 26
	   and 29. Init/exit ORDER is FINISH_PLAN §0 row 6, the axis a callee-SET diff is
	   structurally blind to, so the position is asserted, not chosen.
	   ⚠ Safe this late: the only waker is tod_isr_handle(), and onu_irq_mask_set(0) above has
	   already free_irq()'d "tod", so the thread can only be timing out by now; its body's
	   event_add() touches ctrl->nfc_fifo, which is static and not freed. */
	tod_thread_stop();
	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		/*@ cnt_lock is a semaphore now (#124) — nothing to destroy.
		   #FAITHFUL D-wave8d: mdio_lock and lan_lock[] are semaphores too. */
		(void)i;
	}

	/*@ #FAITHFUL-FIX(999zzzzx0), W400 ONU-21: last, after every user of the windows is gone. */
	while (onu_region_n) {
		onu_region_n--;
		release_mem_region(onu_region[onu_region_n].start, onu_region[onu_region_n].size);
	}

	cop_trace_cleanup();	/*@ #599 W773 §4.6: free the COP trace ring (reload safety) */
	ploam_sn_pl_exit();	/*@ #FAITHFUL-DEVIATION(sn power cycling) — B51: no power-level step left queued (reload safety) */

	ONU_DEBUG_MSG("cleanup successful");
}

void event_queue_init(struct onu_control *ctrl)
{
	init_completion(&ctrl->worker_completion);
}

int event_queue_wait(struct onu_control *ctrl)
{
	int ret;

	if (IFX_Var_Fifo_isEmpty(&ctrl->nfc_fifo.data)) {
		ret = wait_for_completion_interruptible_timeout(
			&ctrl->worker_completion, HZ);

		if (ret < 0)
			return ret;
	}

	return 0;
}

void event_queue_wakeup(struct onu_control *ctrl)
{
	/*@ #FAITHFUL-FIX(ploam_init wakeup race): before ploam_init the completion is uninitialized (run_worker off).
	   The oracle's wakeup @0x4e030 is an unguarded `j complete` on ctrl+0x106a0; complete() on the zeroed struct
	   walks a NULL wait list. ploam_init raises run_worker only AFTER event_queue_init (drv_onu_ploam.c). */
	if (!ctrl->run_worker)
		return;
	complete(&ctrl->worker_completion);
}

/*@ #FAITHFUL-PORT(473 export set) — 999zzzzzzzzz88994 (W617 §7 item 4, ./export_diff.py): THE 41 NAMES 7.5.1 EXPORTS
   (its __ksymtab_strings, in that order below), no more. onu_ptp_event_set is exported beside its definition in
   drv_onu_gpe.c and onu_get_stats / onu_carrier_ok / onu_get_flags / onu_get_by_name in drv_onu_notifier.c. The 4.5.0
   ONU_DBG_EXPORTS block that held most of these was compiled out here, and it also listed gpe_tagging_filter_set/_get/_do,
   which 7.5.1 does not export. tod_tcns_get / tod_tcs_get have no consumer in any of the five stock modules; exporting
   them reproduces that and keeps GCC from discarding two functions nothing in-tree calls.
   ⚠ ONE ours-only export stays: net_lan_max_port_get — our ONE-device mod_onu_netdev probe gates the LAN rows itself
   (DEVIATIONS B9); 7.5.1 gates them in lan_netdev_os_init and exports nothing for it. net_dev_register (now
   net_buf_ops_register), net_uni_get, net_pdu_info_get, net_pdu_read, onu_gpon/mac_link_status_get and
   onu_gpon/mac_packet_count_get are no longer exported (no module imports them); net_lan_mac_set is gone. */
EXPORT_SYMBOL(gpe_iqueue_write_debug);
EXPORT_SYMBOL(gpe_ethertype_filter_cfg_get);
EXPORT_SYMBOL(gpe_ethertype_filter_cfg_set);
EXPORT_SYMBOL(gpe_long_fwd_add);
EXPORT_SYMBOL(gpe_short_fwd_relearn);
EXPORT_SYMBOL(gpe_short_fwd_delete);
EXPORT_SYMBOL(gpe_ext_vlan_custom_get);
EXPORT_SYMBOL(gpe_ext_vlan_custom_set);
EXPORT_SYMBOL(gpe_ext_vlan_do);
EXPORT_SYMBOL(gpe_ext_vlan_get);
EXPORT_SYMBOL(gpe_ext_vlan_set);
EXPORT_SYMBOL(gpe_fid_add);
EXPORT_SYMBOL(gpe_table_entry_get);
EXPORT_SYMBOL(gpe_table_entry_read);
EXPORT_SYMBOL(gpe_table_entry_write);
EXPORT_SYMBOL(gpe_table_entry_delete);
EXPORT_SYMBOL(gpe_table_reinit);
EXPORT_SYMBOL(gpe_table_entry_add);
EXPORT_SYMBOL(gpe_table_entry_set);
EXPORT_SYMBOL(tod_tcns_get);
EXPORT_SYMBOL(tod_tcs_get);
EXPORT_SYMBOL(onu_mod_close);
EXPORT_SYMBOL(onu_mod_open);
EXPORT_SYMBOL(cop_message);
#ifdef INCLUDE_COP_DEBUG
EXPORT_SYMBOL(cop_debug_get);
EXPORT_SYMBOL(cop_debug_set);
#endif
EXPORT_SYMBOL(tmu_low_power_idle_status_get);
EXPORT_SYMBOL(tmu_low_power_idle_cfg_get);
EXPORT_SYMBOL(tmu_low_power_idle_cfg_set);
EXPORT_SYMBOL(net_lan_promisc_mode_enable);
EXPORT_SYMBOL(net_mac_set);
EXPORT_SYMBOL(net_buf_ops_register);
EXPORT_SYMBOL(net_cb_list_register);
EXPORT_SYMBOL(net_rx_enable);
EXPORT_SYMBOL(net_pdu_write);
EXPORT_SYMBOL(net_is_port_up);
/*@ #FAITHFUL-DEVIATION(B9 netdev re-home): ours-only, see above */
EXPORT_SYMBOL(net_lan_max_port_get);

MODULE_AUTHOR("ralph.hempel@lantiq.com");
MODULE_DESCRIPTION("GPON ONU Driver - www.lantiq.com");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_VERSION(onu_ver_str);
MODULE_INFO(peterpon, PP_DRIVER_REV);	/*@ #FAITHFUL-DEVIATION(driver build tag) */

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): init and exit run on GPON_ISLAND_CPU (CPU0's kworker unless the loader already
   lives there) — they arm the IRQs, threads and timers whose CPU the island fixes, and neither touches user memory. */
static long __init onu_init_on_island(void *arg)
{
	return onu_init();
}

static int __init onu_init_island(void)
{
	return (int)gpon_island_call(onu_init_on_island, NULL, "mod_onu init");
}

static long __exit onu_exit_on_island(void *arg)
{
	onu_exit();
	return 0;
}

static void __exit onu_exit_island(void)
{
	gpon_island_call(onu_exit_on_island, NULL, "mod_onu exit");
}

module_init(onu_init_island);
module_exit(onu_exit_island);

#endif				/* LINUX */

/*! @} */

/*! @} */
