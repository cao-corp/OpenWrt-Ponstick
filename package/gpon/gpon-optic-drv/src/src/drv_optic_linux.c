/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_LINUX_INTERNAL Linux Specific Implementation - Internal
   @{
*/
#ifdef HAVE_CONFIG_H
#include "drv_optic_config.h"
#include "pp_driver_rev.h"	/* PP_DRIVER_REV: the driver build tag (package Makefile) */
#endif

#ifdef EVENT_LOGGER_DEBUG
#define IFXOS_LIBRARY_USED
#include <el_log_macros.h>
#endif /* EVENT_LOGGER_DEBUG */

#if defined(LINUX) && !defined(OPTIC_SIMULATION)

#ifdef __KERNEL__
#  include <linux/kernel.h>
#endif

#ifdef MODULE
#  include <linux/module.h>
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
#  include <linux/proc_fs.h>
#  include <linux/seq_file.h>
#endif

#include <linux/version.h>
/** \todo doxygen problem, LINUX_VERSION_CODE not found */
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,33))
#   include <linux/utsrelease.h>
#else
#   include <generated/utsrelease.h>
#endif
#include <linux/interrupt.h>
#include <linux/of.h>
#include <linux/gpio.h>	/*@ patch 690: the RX_LOS pin request in optic_init */
#include <linux/of_irq.h>
#include <linux/irqdomain.h>
#include <linux/random.h>
#include <linux/vmalloc.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/delay.h>

#include <linux/skbuff.h>
#include <linux/netlink.h>
#include <net/sock.h>
#include <linux/kobject.h>
#include <asm/uaccess.h>
#include <linux/leds.h>
#include <linux/sched.h>
#include <linux/timer.h>
#include <linux/hrtimer.h>	/*@ #FAITHFUL-DEVIATION(hrtimer slots): optic_timer[] */
#include <linux/math64.h>	/*@ #FAITHFUL-DEVIATION(hrtimer slots): div_u64_rem() in optic_timer_expiry() */
/*@ #FAITHFUL-999zzzzzzzzzze2: the OTA re-calibration work item (see optic_timer_handler) */
#include <linux/workqueue.h>
#include <gpon_island.h>	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the GPON drivers' CPU on SMP (TASKS #535, W707) */

/* for reboot notification */
#include <linux/notifier.h>
#include <linux/reboot.h>

/* for die notification */
#include <linux/kdebug.h>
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
#elif CONFIG_LANTIQ
# include <lantiq.h>
# include <falcon_irq.h>
#else
#  include <asm/ifx/ifx_regs.h>
#  include <asm/ifx/ifx_gpio.h>
#endif

#include "ifxos_device_io.h"
#include "ifxos_memory_alloc.h"
#include "ifxos_time.h"

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_calc.h"
#include "drv_optic_bosa.h"
#include "drv_optic_mpd.h"	/*@ #FAITHFUL-999zzzzzzzzzze2: optic_mpd_ota_calibration */
#include "drv_optic_cli_core.h"
#include "drv_optic_timer.h"
#include "drv_optic_register.h"
#include "drv_optic_event_interface.h"
#include "drv_optic_dcdc_apd.h"

#include "drv_optic_reg_base.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_gtc.h"	/* optic_ll_gtc_dsdly_get, exported below */
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_dcdc_core.h"
#include "drv_optic_rx.h"		/* optic_rx_pma_rx_data_reset EXPORT_SYMBOL (OD2) */
#include "drv_optic_ll_rx.h"	/*@ #FAITHFUL-DEVIATION(rx event counters): optic_rx_events */
/*@ #FAITHFUL-FIX(user-copy residual) — CONSUME the user-copy result at every site.
   ⛔ THIS DOES NOT CHANGE CONTROL FLOW, AND THAT IS THE WHOLE POINT.
   W181 settled the oracle: 7.5.1 DISCARDS the residual at 28 of 28 sites across both modules, and
   its access_ok-FAILURE arm SKIPS the copy and continues — e.g. optic_ioctl's final header
   copy-out `0x1b918 bnez $18,0x1b940` lands on `0x1b940 move $2,$zero` = return 0.
   So ignoring the result IS faithful. Inventing an error return here would be a code stock never
   emits — FINISH_PLAN §0 row 3, whose failure mode is an omcid CRASH-LOOP.
   ⇒ These macros keep stock's control flow EXACTLY and change only two things:
     (a) the result is consumed, which is what -Werror=unused-result actually requires, and
     (b) on a PARTIAL copy_from_user the un-copied TAIL of the kernel buffer is zeroed, so a short
         copy cannot leave the caller's own previous payload in bytes a handler then reads.
   ⚠ (b) is a deliberate deviation, same family as the six sanctioned bound checks: it removes
   attacker-reachable stale-data reuse without removing functionality. Every fully-successful call
   — i.e. every real call — is byte-identical to stock.
   🔴 THE BOUND IS `n`, NEVER a buffer-size constant: a whole-buffer memset here is the documented
   kernel-stack smash (patches-disabled 580 STACK-SMASH). `n` is evaluated ONCE, into _ucn, so a
   caller passing an expression cannot double-evaluate it.
   ⚠ The two sites that ALREADY test their result (the read/write file ops) are deliberately left
   alone — they are not part of the ioctl boundary and they already consume the value. */
#define OPTIC_COPY_FROM_USER(dst, src, n)				\
	do {								\
		unsigned long _ucn = (unsigned long)(n);			\
		unsigned long _ucr = copy_from_user((dst), (src), _ucn);	\
		if (unlikely(_ucr) && _ucr <= _ucn)			\
			memset((uint8_t *)(dst) + (_ucn - _ucr), 0, _ucr);\
	} while (0)

#define OPTIC_COPY_TO_USER(dst, src, n)					\
	do {								\
		unsigned long _ucr = copy_to_user((dst), (src), (n));	\
		(void)_ucr;						\
	} while (0)

#include "drv_optic_tx.h"		/* optic_tx_status_get EXPORT_SYMBOL (999g) */


typedef irqreturn_t (*irq_hndl_fct_t)(int irq, void *ctrl);

struct optic_irq_table
{
	/** IRQ line number*/
	uint32_t irq_num;
	/** IRQ name. Will be displayed under /proc/..*/
	const char *irq_name;
	/** IRQ flags */
	uint32_t irq_flag;
	/** ISR*/
	irq_hndl_fct_t irq_hndl;
};

/*@ #FAITHFUL-DEVIATION(hrtimer slots) — DEVIATIONS §F-hrtimer, TASKS #422, W415-F3, spec W426: the oracle's three
   timer_list slots (optic_timer, .bss+0x9f0, 3 x 0x1c) are hrtimers armed ABSOLUTE at the tick edge 3.10 would have
   fired them on (optic_timer_expiry()), with softirq expiry, so the callback context is unchanged. 6.12's wheel
   fires every timer_list at least one tick late (kernel/time/timer.c:579 calc_index(), `+ 1' at every level):
   the 50 ms measure tick ran every 52 ms instead of 3.10's 48, the 10 ms APD ramp step every 12 ms instead of 8,
   and the 1 s OTA re-calibration 1-8 ticks late (computed from that source, W426 §3). */
STATIC struct hrtimer optic_timer[OPTIC_TIMER_GLOBAL_MAX];
/*@ #FAITHFUL-DEVIATION(hrtimer slots), OURS: the timers may be armed. Set after hrtimer_init in optic_init, cleared by
   optic_exit BEFORE its hrtimer_cancel loop; while false optic_timer_start/_stop do nothing — the job 6.12's
   timer_shutdown_sync did for the timer_list (999zzzzzzzzzzj4), which an hrtimer has no equivalent of. */
STATIC bool optic_timers_live;

/** common timer handler */
STATIC enum hrtimer_restart optic_timer_handler ( struct hrtimer *t );

/*@ #FAITHFUL-999zzzzzzzzzze2 — the DEFERRAL half of oracle timer id 2.  The oracle runs
   optic_mpd_ota_calibration straight out of the timer callback; we cannot (see the block
   above optic_timer_handler), so the id-2 arm hands it to this work item instead.
   ⚠ A DEDICATED ORDERED QUEUE, NOT system_wq: the item can busy-wait for minutes
   (optic_ll_mpd_* udelay ladders, OPTIC_LL_MPD_CFRATIO_ORACLE_SPEC §7.3), and parking
   that on the shared queue would stall every other subsystem's work behind it.  Ordered
   also gives the deferred runs the oracle's own serialisation for free. */
STATIC struct workqueue_struct *optic_ota_recal_wq;
STATIC struct work_struct optic_ota_recal_work;
STATIC void optic_ota_recal_work_fn ( struct work_struct *work );

STATIC irqreturn_t optic_isr_pma_rx ( int irq, void *ctrl );
STATIC irqreturn_t optic_isr_pma_tx ( int irq, void *ctrl );
STATIC irqreturn_t optic_isr_tx_disable ( int irq, void *ctrl );
STATIC irqreturn_t optic_isr_gpio_sd ( int irq, void *ctrl );

struct optic_irq_table optic_irq_tbl_omu[] =
{
	{0, "gpio_sd", IRQ_TYPE_EDGE_BOTH , optic_isr_gpio_sd}
};

struct optic_irq_table optic_irq_tbl_bosa[] =
{
	{FALCON_IRQ_PMA_RX, "pma_rx", IRQ_LEVEL, optic_isr_pma_rx},
	{FALCON_IRQ_PMA_TX, "pma_tx", IRQ_LEVEL, optic_isr_pma_tx},
};

struct optic_reg_pma *pma;
struct optic_reg_dcdc *dcdc_core;
struct optic_reg_dcdc *dcdc_ddr;
struct optic_reg_dcdc *dcdc_apd;
struct optic_reg_fcsic *fcsic;
struct optic_reg_fcsi *fcsi;
struct optic_reg_gtc_pma *gtc_pma;
/*@ ⬜ NO pma_int200 AND NO octrlg POINTER — both are register blocks this driver must not
   reach on 7.5.1. pma_int200 (0xBDD00700) went with patch 999zzo (three witnesses that stock
   never maps that page); octrlg is mod_onu's block and we reach its laser-age counter through
   mod_onu's registered callback instead (patches 840 + 999zza). Removing the pointers is what
   makes that structural, rather than a mapping we happen not to use. #108 / 999zzr. */
struct optic_reg_pma_intrx *pma_intrx;
struct optic_reg_pma_inttx *pma_inttx;
struct optic_reg_status *status;
struct optic_reg_sys1 *sys1;
struct optic_reg_sys_gpon *sys_gpon;
struct optic_reg_gtc *gtc;

static struct class *optic_class;

/*@ noipa (#535, gpon cpu0 island): each is now called once, from its *_island wrapper, and GCC would fold it in or clone it (.isra) — the
   function stays a function of its own, its body unchanged, so the oracle pairing (2gu, 2ho, anon_pair …) still finds it */
STATIC __attribute__((__noipa__)) int optic_open ( struct inode *inode,
                        struct file *filp);
STATIC __attribute__((__noipa__)) int optic_release ( struct inode *inode,
                           struct file *filp );
STATIC __attribute__((__noipa__)) ssize_t optic_write ( struct file *filp,
                             const char *buf,
                             size_t count,
                             loff_t *p_pos );
STATIC __attribute__((__noipa__)) ssize_t optic_read ( struct file *filp,
                            char *buf,
                            size_t length,
                            loff_t *ppos );
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,36))
STATIC int optic_ioctl ( struct inode *inode,
                         struct file *filp,
                         unsigned int cmd,
                         unsigned long arg );
#else
STATIC __attribute__((__noipa__)) long optic_ioctl ( struct file *filp,
                         unsigned int cmd,
                         unsigned long arg );
#endif
STATIC __attribute__((__noipa__)) unsigned int optic_poll ( struct file *filp,
                                 poll_table *table );

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
STATIC void optic_proc_version_get ( struct seq_file *s );
STATIC void optic_proc_status_get ( struct seq_file *s );
STATIC int optic_proc_install ( void );
#endif

#if 0
STATIC unsigned char rw_buf[256];
#endif

#ifdef DEFINE_SEMAPHORE
STATIC DEFINE_SEMAPHORE(rw_buf_sem, 1);
#else
STATIC DECLARE_MUTEX(rw_buf_sem);
#endif

STATIC unsigned char major_number = 0;

extern u64 uevent_next_seqnum(void);

/** install parameter debug: off (4), msg (0), warn (1), err (2) */
STATIC unsigned char debug = OPTIC_DBG_ERR;

module_param(debug, byte, 0);
MODULE_PARM_DESC(debug, "off (4), msg (0), warn (1), err (2)");

/*@ ══ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 ═══════════════════════
   THE RUNTIME SWITCH. /sys/module/mod_optic/parameters/rx_los_host_disable, mode 0644:
       echo 1 > …/rx_los_host_disable   # LAN always enabled  (default)
       echo 0 > …/rx_los_host_disable   # LAN enabled only when the fibre is up = 7.5.1
   Applied by the SET CALLBACK, so it takes effect on the write — no reboot, no rmmod, and
   no writable .ko (which is how stock does it: config_onu.sh dd's a 0x00 into the module
   file at offset 79607, see drv_optic_common.h). The value is also accepted at insmod time.
   ⚠ `debug` above is `module_param(..., 0)` = NO sysfs file at all; this one needs 0644,
     which is why it is a separate declaration and not a second plain module_param.
   ⚠ kstrtou8 accepts one trailing newline, which is what `echo` writes.
   ══════════════════════════════════════════════════════════════════════════════════════ */
static long optic_rx_los_host_disable_on_island ( void *arg )
{
	return optic_rx_los_host_disable_set ( (uint8_t)(unsigned long)arg );
}

STATIC int optic_rx_los_host_disable_param_set ( const char *val,
						 const struct kernel_param *kp )
{
	uint8_t disable;
	int ret;

	if (val == NULL)
		return -EINVAL;

	ret = kstrtou8 ( val, 0, &disable );
	if (ret != 0)
		return ret;

	/*@ writes optic_rx_los_host_disable (== kp->arg) under the pin mutex and re-drives the
	   pin from the current latch, so param_get_byte reads back what was applied.
	   #FAITHFUL-DEVIATION(gpon cpu0 island): a sysfs write runs in the writer's context, on any CPU — the
	   re-drive runs on the island (gpon_island_call; it touches no user memory). */
	if (gpon_island_call ( optic_rx_los_host_disable_on_island, (void *)(unsigned long)disable,
			       "optic rx_los_host_disable" ) != OPTIC_STATUS_OK)
		return -ERANGE;

	return 0;
}

STATIC const struct kernel_param_ops optic_rx_los_host_disable_ops = {
	.set	= optic_rx_los_host_disable_param_set,
	.get	= param_get_byte,
};

module_param_cb(rx_los_host_disable, &optic_rx_los_host_disable_ops,
		&optic_rx_los_host_disable, 0644);
MODULE_PARM_DESC(rx_los_host_disable,
	"host RX_LOS pin: 1 = never assert, the LAN link survives a fibre outage (default); "
	"0 = 7.5.1 behaviour, assert RX_LOS toward the SFP host while the fibre is down");

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island) — DEVIATIONS §F, TASKS #535, W707. Every system-call entry of /dev/optic* (and
   /proc/driver/optic, below) runs on GPON_ISLAND_CPU: 7.5.1's exclusion is exact on ONE CPU. A user task reading or
   writing its own memory is pinned there by its first call (gpon_island_enter); release may come from a kworker (a
   delayed fput), so it runs through gpon_island_call. A refused entry fails with -EBUSY. UP: the plain calls. */
STATIC int optic_open_island ( struct inode *inode, struct file *filp )
{
	int r = gpon_island_enter ( "optic open" );

	return r ? r : optic_open ( inode, filp );
}

struct optic_island_release { struct inode *inode; struct file *filp; };

static long optic_release_on_island ( void *arg )
{
	struct optic_island_release *a = arg;

	return optic_release ( a->inode, a->filp );
}

STATIC int optic_release_island ( struct inode *inode, struct file *filp )
{
	struct optic_island_release a = { inode, filp };

	return (int)gpon_island_call ( optic_release_on_island, &a, "optic release" );
}

STATIC ssize_t optic_write_island ( struct file *filp, const char *buf, size_t count, loff_t *p_pos )
{
	int r = gpon_island_enter ( "optic write" );

	return r ? r : optic_write ( filp, buf, count, p_pos );
}

STATIC ssize_t optic_read_island ( struct file *filp, char *buf, size_t length, loff_t *ppos )
{
	int r = gpon_island_enter ( "optic read" );

	return r ? r : optic_read ( filp, buf, length, ppos );
}

STATIC unsigned int optic_poll_island ( struct file *filp, poll_table *table )
{
	return gpon_island_enter ( "optic poll" ) ? POLLERR : optic_poll ( filp, table );
}

STATIC long optic_ioctl_island ( struct file *filp, unsigned int cmd, unsigned long arg )
{
	int r = gpon_island_enter ( "optic ioctl" );

	return r ? r : optic_ioctl ( filp, cmd, arg );
}

STATIC struct file_operations optic_fops =
{
	owner:		THIS_MODULE,
	read:		optic_read_island,
	write:		optic_write_island,
	poll:		optic_poll_island,
	unlocked_ioctl:	optic_ioctl_island,
	open:		optic_open_island,
	release:	optic_release_island
};

/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzzza1): OUR DEBUG THRESHOLD WAS ONE LEVEL TOO LOW, SO WE
   PRINTED A CLASS OF MESSAGES STOCK GENERATES SILENTLY.
   MEASURED ON BOTH SIDES:
     · The ORACLE keeps `optic_debug_level` at `.data+0x364` and its initial word is
       **0x00000002 = OPTIC_DBG_ERR** (read straight out of `.data`).
     · The ORACLE HAS NO INIT-TIME WRITE TO IT. Relocation census: its 6 references to
       that symbol are ALL in `.rel.text`; there is **not one** in `.rel.init.text`.
       Ours had one, and `init_module` was its owner.
     · `optic_debug_print` prints iff `level >= optic_debug_level`, so at threshold 2 a
       level-1 (WRN) call is SILENT.
   WHAT WAS PRINTING THAT SHOULD NOT: the oracle emits BOTH of these at level **1**,
   verified from the delay slots — `optic_alarm` @0x13328 `addiu $4,$zero,0x1` for
   `"signal: alarm %d,%d"` ($LC3, resolved by SYMBOL INDEX not immediate), and
   `optic_ll_int_bosa_handle` @0x1a1a0 for `"IRQ INTRX: Loss Of Lock"` ($LC2). Our port
   already used OPTIC_DEBUG_WRN for both — the LEVELS were faithful and only the
   THRESHOLD was not.
   ⭐ CORROBORATED AGAINST A FRESH STOCK CAPTURE, not just the binary: a stock boot on
     this same bench (uptime 123 s, which covers the window where ours prints them)
     yields exactly ONE optic line — the version banner — and zero alarm/LOL lines.
   ⚠ `OPTIC_DBG_ERR` (2) NOT `OPTIC_DBG_OFF` (3): OFF would silence the ERR class too,
     and the oracle prints at ERR. The definition carries the value because the oracle
     has no init write; do not re-add one.
   ⚠ THIS IS A DIAGNOSTICS CHANGE AND IT CUTS BOTH WAYS. Every OPTIC_DEBUG_WRN in this
     tree goes quiet, which is stock behaviour but also removes debugging signal. If you
     need WRN back for a bench session, raise it at RUNTIME through the debug-level
     ioctl rather than editing this line — that is what the ioctl is for, and it leaves
     the shipped default faithful. */
enum optic_debug_levels optic_debug_level = OPTIC_DBG_ERR;

/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§19): `reg_lock` is GONE. ORACLE optic_register_read/write (0x1a370..0x1a468) contain
   no di/ei/ehb and no lock relocation; the FCSI transaction they may issue is serialised INSIDE
   optic_ll_fcsi_read/write on fcsi_reg_lock (999zzzzfe), where the oracle's optic_reg_lock lives.
   Ours wrapped every MMIO access -- including a userland form=16 FCSI write of up to 4 x (100-poll +
   nested read) with a possible printk -- in an interrupts-off region stock never has. Not a
   deadlock (spin_lock_irqsave is a bare di/ei on this !SMP !PREEMPT kernel, so the nested FCSI
   lock was re-entrant), an IRQ-latency divergence. */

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

/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§20/§23): `form` is the wire's uint32_t (struct optic_register, interface.h) and the
   oracle dispatches on the FULL word -- `bne $4,0x10` @0x1a384 / `bne $4,0x20` @0x1a3c0 (read),
   0x1a404 / 0x1a448 (write) -- so 0x110 or 0x80000010 falls to the default arm (0xFFFFFFFF / -4001,
   no hardware touched). Our uint8_t parameter made GCC emit `andi 0xff` in optic_register_get/set
   and a malformed form performed the FCSI or raw KSEG1 access stock refuses. Widening, not
   narrowing: the opposite direction from every #FAITHFUL-DEVIATION(... bound). All in-tree callers
   pass literal 8/16/32 (drv_optic_register.h). */
/*@ 999zzzzzzzzzzl991, DEVIATIONS §D (W610): the form-0x20 arms of optic_register_read/_write access
   ANY `addr | KSEG1` with no bound — exactly 7.5.1 (@0x1a3c0 / @0x1a448), reproduced on purpose
   (OPTIC_CHECK_ADDRESSES stays INACTIVE). /dev/optic is root-only; an address such as 0xBE100B50
   bus-errors the board, on stock as on ours. */
uint32_t optic_register_read ( uint32_t form, void *reg)
{
	vuint32_t *addr = (vuint32_t *) ((ulong_t) reg | KSEG1);
	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz2): INITIALISED. It was a bare `uint32_t value;` and on a
	   FAILED FCSI read nothing ever wrote it, so this verb handed userland STACK GARBAGE.
	   ORACLE: its `optic_register_read` TAIL-JUMPS to `optic_ll_fcsi_read` (`j` @0x1a3b4,
	   delay slot `addiu $sp,$sp,0x18`), so a failed read returns that function's `-1`
	   sentinel = 0xFFFFFFFF; its out-of-range arm returns `addiu $2,$zero,-0x1` @0x1a3a8,
	   also 0xFFFFFFFF. ⇒ stock publishes 0xFFFFFFFF on failure and we published whatever was
	   on the stack.
	   ⭐ Our OWN other two failure arms in this same function already use 0xFFFFFFFF
	   (`value = 0xFFFFFFFF` further down), so this arm was the odd one out in our own code —
	   which is what makes it a slip rather than a design choice.
	   ⚠ FOUND BY A CONTROL, NOT BY THE TASK: it fell out of the FCSI `-4101` family sweep,
	   where it was the control function rather than one of the twelve under test. */
	uint32_t value = 0xFFFFFFFF;

	if ((form == 16) &&
	    (optic_in_range(reg, OPTIC_FCSI_BASE, OPTIC_FCSI_END))) {
		optic_ll_fcsi_read ( (vuint16_t *) ((ulong_t)reg & 0xFF),
		                            &value );
	} else
	if (form == 32) {
#if (OPTIC_CHECK_ADDRESSES == ACTIVE)
		if ((!optic_in_range(reg, OPTIC_PMA_BASE, OPTIC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_SYS_GPON_BASE,
		    		          OPTIC_SYS_GPON_END)) &&
		    (!optic_in_range(reg, OPTIC_STATUS_BASE,
		                          OPTIC_STATUS_END)) &&
		    (!optic_in_range(reg, OPTIC_GTC_PMA_BASE,
		                          OPTIC_GTC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_APD_BASE,
		    			  OPTIC_DCDC_APD_END)) &&
		    (!optic_in_range(reg, OPTIC_P0_BASE, OPTIC_P0_END)) &&
		    (!optic_in_range(reg, OPTIC_P1_BASE, OPTIC_P1_END)) &&
		    (!optic_in_range(reg, OPTIC_P2_BASE, OPTIC_P2_END)) &&
		    (!optic_in_range(reg, OPTIC_P3_BASE, OPTIC_P3_END)) &&
		    (!optic_in_range(reg, OPTIC_P4_BASE, OPTIC_P4_END))) {
		    	ret = OPTIC_STATUS_POOR;
		    	value = 0xFFFFFFFF;
		} else
#endif
			value = *addr;
	} else {
		value = 0xFFFFFFFF;
	}

#ifdef EVENT_LOGGER_DEBUG
	if (!(optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		!in_interrupt() ) {
		EL_LOG_EVENT_REG_RD (1, 0, 0,
			(uint32_t)reg, &value, form / 16);
	}
#endif
#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_REG_R == ACTIVE))
	OPTIC_DEBUG_WRN(" reg read @0x%08X: 0x%08X", (ulong_t) reg, value );
#endif

	return value;
}

enum optic_errorcode optic_register_write ( uint32_t form,
                                            void *reg,
                                            uint32_t value )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	vuint32_t *addr = (vuint32_t *) ((ulong_t) reg | KSEG1);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_REG_W == ACTIVE))
	OPTIC_DEBUG_WRN(" reg write @0x%08X: 0x%08X", (ulong_t) reg, value );
#endif

	if ((form == 16) &&
	    (optic_in_range(reg, OPTIC_FCSI_BASE, OPTIC_FCSI_END))) {

		ret = optic_ll_fcsi_write ( (vuint16_t *) ((ulong_t)reg & 0xFF),
				            value );
	} else
	if (form == 32) {
#if (OPTIC_CHECK_ADDRESSES == ACTIVE)
		if ((!optic_in_range(reg, OPTIC_PMA_BASE, OPTIC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_SYS_GPON_BASE,
		    		          OPTIC_SYS_GPON_END)) &&
		    (!optic_in_range(reg, OPTIC_STATUS_BASE,
		                          OPTIC_STATUS_END)) &&
		    (!optic_in_range(reg, OPTIC_GTC_PMA_BASE,
		                          OPTIC_GTC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_APD_BASE,
		                          OPTIC_DCDC_APD_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_CORE_BASE,
		                          OPTIC_DCDC_CORE_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_DDR_BASE,
		                          OPTIC_DCDC_DDR_END)) &&
		    (!optic_in_range(reg, OPTIC_P0_BASE, OPTIC_P0_END)) &&
		    (!optic_in_range(reg, OPTIC_P1_BASE, OPTIC_P1_END)) &&
		    (!optic_in_range(reg, OPTIC_P2_BASE, OPTIC_P2_END)) &&
		    (!optic_in_range(reg, OPTIC_P3_BASE, OPTIC_P3_END)) &&
		    (!optic_in_range(reg, OPTIC_P4_BASE, OPTIC_P4_END))) {
		    	ret = OPTIC_STATUS_POOR;
		} else
#endif
			*addr = value;
	} else {
		ret = OPTIC_STATUS_POOR;
	}

#ifdef EVENT_LOGGER_DEBUG
	if (!(optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		!in_interrupt() ) {
		EL_LOG_EVENT_REG_WR (1, 0, 0,
			(uint32_t)reg, &value, form / 16);
	}
#endif

	return ret;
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
STATIC int optic_open ( struct inode *inode,
                        struct file *filp )
{
	int result = -1, num;
	struct optic_device *p_dev = NULL;

	num = MINOR(inode->i_rdev);

	if (num >= OPTIC_INSTANCES_MAX) {
		OPTIC_DEBUG_ERR("max. device number exceeded.");
		result = -ENODEV;
		goto OPEN_ERROR;
	}
	p_dev = (struct optic_device *)
		IFXOS_MemAlloc (sizeof(struct optic_device));
	if (p_dev == NULL) {
		OPTIC_DEBUG_ERR("allocation failure.");
		result = -ENODEV;
		goto OPEN_ERROR;
	}
	if (optic_device_open ( &optic_ctrl[num], p_dev ) != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("device open failed.");
		goto OPEN_ERROR;
	}

	filp->private_data = p_dev;
	return 0;

OPEN_ERROR:
	optic_device_close ( p_dev );
	return result;
}

/**
   Release the device.

   \param inode pointer to the inode
   \param filp pointer to the file descriptor

   \return
   - 0 - on success
   - otherwise error code
*/
STATIC int optic_release ( struct inode *inode,
                           struct file *filp )
{
	struct optic_device *p_dev =
				(struct optic_device *) filp->private_data;

	if (p_dev == NULL)
		return -1;

	if (optic_devicelist_delete ( p_dev->p_ctrl,
				      p_dev) == OPTIC_STATUS_ERR )
		return -1;

	optic_device_close ( p_dev );
	return 0;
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
STATIC ssize_t optic_write ( struct file *filp,
                             const char *buf,
                             size_t count,
                             loff_t *p_pos )
{
	int total = 0;

	/* struct optic_device *p_dev = (struct optic_device *)filp->private_data; */

#if 0
	down(&rw_buf_sem);
	do {
		int c = count;

		if (c > sizeof(rw_buf))
			c = sizeof(rw_buf);

		if (copy_from_user(rw_buf, buf, c)) {
			OPTIC_DEBUG_ERR("copy_from_user() failed.");
			/* error during copy */
		if (!total)
			total = -EFAULT;
			break;
		}

		/* put data */
		/* ... */
	}
	while (count);

	up(&rw_buf_sem);
#endif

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
STATIC ssize_t optic_read ( struct file *filp,
                            char *buf,
                            size_t count,
                            loff_t *p_pos )
{
	int len = 0;

	/* struct optic_device *p_dev = (struct optic_device *)filp->private_data; */

#if 0
	down(&rw_buf_sem);

	/* get data */
	/* ... */

	if (copy_to_user(buf, rw_buf, len)) {
		OPTIC_DEBUG(OPTIC_DBG_LOW, ("copy_to_user() failed!"));
		/* error during copy */
		len = -EFAULT;
	}

	up(&rw_buf_sem);
#endif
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
STATIC unsigned int optic_poll ( struct file *filp,
                                 poll_table *wait )
{
	struct optic_device *p_dev = (struct optic_device *)
				      filp->private_data;

	poll_wait (filp, &p_dev->select_queue, wait);
	if (IFX_Var_Fifo_getCount (&p_dev->fifo_nfc.data)) {
		return POLLIN;
	}
	return 0;
}

STATIC int optic_table_check ( const char *name,
			       const struct optic_entry *tbl,
			       const uint32_t num, const uint32_t size)
{
	uint32_t i;
	int ret = 0;

	if (num != size)
		OPTIC_DEBUG_ERR("%s - size doesn't match (%d - %d)",
				name, num, size);

	for (i=0; i<num; i++) {
		if (_IOC_NR(tbl[i].id == 0))
			continue;
		if (_IOC_NR(tbl[i].id) != i) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"id not in ascending order",
					name, i, tbl[i].name, tbl[i].id);
			ret = -1;
		}
		if ((_IOC_DIR(tbl[i].id) & _IOC_READ) &&
		    (tbl[i].size_out == 0)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"read size 0",
				      	name, i, tbl[i].name, tbl[i].id);
			ret = -1;
		}
		if ((_IOC_DIR(tbl[i].id) & _IOC_WRITE) &&
		    (tbl[i].size_in == 0)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"write size 0",
					name, i, tbl[i].name, tbl[i].id);
			ret = -1;
		}
		if (((_IOC_DIR(tbl[i].id) & _IOC_READ) == 0) &&
		    (tbl[i].size_out)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"read size %d but _IOC_READ not set",
					name, i, tbl[i].name, tbl[i].id,
					tbl[i].size_out);
			ret = -1;
		}
		if (((_IOC_DIR(tbl[i].id) & _IOC_WRITE) == 0) &&
		    (tbl[i].size_in)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"write size %d but _IOC_WRITE not set",
					name, i, tbl[i].name, tbl[i].id,
					tbl[i].size_out);
			ret = -1;
		}
	}
	return ret;
}

STATIC void optic_ll_copy ( struct optic_device *p_dev,
                            const struct optic_entry *table,
                            struct optic_exchange *p_exchange,
                            uint32_t nr, uint8_t *buf )
{
	if (_IOC_DIR(table[nr].id) & _IOC_WRITE) {
		OPTIC_COPY_FROM_USER(buf, p_exchange->p_data, table[nr].size_in);
	}
	if (table[nr].p_entry0) {
		p_exchange->error = table[nr].p_entry0(p_dev);
	} else if (table[nr].p_entry1) {
		p_exchange->error = table[nr].p_entry1(p_dev, p_dev->io_buf);
	} else if (table[nr].p_entry2) {
		p_exchange->error = table[nr].p_entry2(p_dev, p_dev->io_buf, p_dev->io_buf);
	}
	if (_IOC_DIR(table[nr].id) & _IOC_READ) {
		OPTIC_COPY_TO_USER(p_exchange->p_data, buf, table[nr].size_out);
		p_exchange->length = table[nr].size_out;
	} else {
		p_exchange->length = 0;
	}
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
STATIC int optic_ioctl ( struct inode *inode,
                         struct file *filp,
                         unsigned int cmd,
                         unsigned long arg )
#else
STATIC long optic_ioctl ( struct file *filp,
                         unsigned int cmd,
                         unsigned long arg )
#endif
{
	int32_t ret = -EINVAL;
	struct optic_device *p_dev = (struct optic_device *)
				       filp->private_data;
	enum optic_errorcode errorcode;
	uint8_t *buf = &p_dev->io_buf[0];
	struct optic_exchange temp_exchange;
	struct optic_exchange *p_exchange = &temp_exchange;
	uint32_t type = _IOC_TYPE(cmd);
	uint32_t nr = _IOC_NR(cmd);
	uint32_t size = _IOC_SIZE(cmd);
	uint8_t width;
	uint8_t table_type;

	void *p_mem = NULL;
	void *p_mem_original;
	uint8_t number;
	struct optic_transfer_table_set *p_transtable_set;
	struct optic_transfer_table_get_in *p_transtable_get_in;
	struct optic_transfer_table_get_out *p_transtable_get_out;
	struct optic_measure_rssi_1490_get_in *p_measure_rssi_1490_get_in;
	struct optic_measure_rssi_1490_get_out *p_measure_rssi_1490_get_out;

   /* uint32_t dir = _IOC_DIR(cmd); */
   	if (size >= OPTIC_IO_BUF_SIZE) {
		OPTIC_DEBUG_ERR("buffer size");
		return ret;
	}

	OPTIC_COPY_FROM_USER(p_exchange, (void *)arg, sizeof(struct optic_exchange));

	if ((type == OPTIC_MAGIC) && (nr < OPTIC_MAX) &&
	    (nr == _IOC_NR(optic_function_table[nr].id))) {
		optic_ll_copy ( p_dev, optic_function_table, p_exchange, nr, buf );
	} else
	if ((type == OPTIC_GOI_MAGIC) && (nr < OPTIC_GOI_MAX) &&
	    (nr == _IOC_NR(goi_function_table[nr].id))) {
		if (nr == _IOC_NR(FIO_GOI_TABLE_SET)) {
			/* transfer parameters into kernel space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_WRITE)
				OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
						goi_function_table[nr].size_in);

			p_transtable_set = (struct optic_transfer_table_set *)
			                   buf;

			/* transfer table from user space to kernel space */
			table_type = p_transtable_set->table_type;
			errorcode = optic_temptrans_size_get ( table_type,
			                                       &width );
			if (errorcode != OPTIC_STATUS_OK)
				return ret;

			p_mem = IFXOS_MemAlloc(width *
			                       p_transtable_set->table_depth);
			/*@ #FAITHFUL-DEVIATION(goi table alloc null), W400 OPT-03 / W418: the oracle copies into
			   the allocation unchecked (IFXOS_MemAlloc @0x1b0d8 -> __copy_user @0x1b128; the bnez
			   @0x1b118 is the user-range test). Skipping the copy hands goi_table_set a NULL p_data,
			   which it already rejects -- exactly what a depth-0 request does today. */
			if (p_mem != NULL)
				OPTIC_COPY_FROM_USER ( p_mem, p_transtable_set->p_data,
					 width * p_transtable_set->table_depth);
			p_transtable_set->p_data = p_mem;

			/* call API routine */
			if (goi_function_table[nr].p_entry1) {
				p_exchange->error =
					goi_function_table[nr].p_entry1 ( p_dev,
								p_dev->io_buf );
         		} else
         		if (goi_function_table[nr].p_entry2) {
				p_exchange->error =
					goi_function_table[nr].p_entry2 ( p_dev,
						p_dev->io_buf, p_dev->io_buf );
         		}

			/* transfer return parameters back into user space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_READ) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf,
					     goi_function_table[nr].size_out);
				p_exchange->length =
						goi_function_table[nr].size_out;
			} else {
				p_exchange->length = 0;
			}

			if (p_mem != NULL)
				IFXOS_MemFree(p_mem);

		} else
		if (nr == _IOC_NR(FIO_GOI_TABLE_GET)) {
			/* transfer parameters into kernel space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_WRITE)
				OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
						goi_function_table[nr].size_in);

			p_transtable_get_in = (struct
					       optic_transfer_table_get_in *)
					       buf;
			p_transtable_get_out = (struct
					        optic_transfer_table_get_out *)
					        buf;

			/* transfer (temporarly allocated) table from kernel
			   space to user space */
			table_type = p_transtable_get_in->table_type;
			errorcode = optic_temptrans_size_get ( table_type,
			                                       &width );
			if (errorcode != OPTIC_STATUS_OK)
				return ret;

			p_mem = IFXOS_MemAlloc(width *
			                      p_transtable_get_in->table_depth);
			p_mem_original = p_transtable_get_in->p_data;
			p_transtable_get_in->p_data = p_mem;

			/* call API routine */
			if (goi_function_table[nr].p_entry1) {
				p_exchange->error =
					goi_function_table[nr].p_entry1 ( p_dev,
								p_dev->io_buf );
         		} else
         		if (goi_function_table[nr].p_entry2) {
				p_exchange->error =
					goi_function_table[nr].p_entry2 ( p_dev,
						p_dev->io_buf, p_dev->io_buf );
         		}

			OPTIC_COPY_TO_USER ( p_mem_original, p_mem, width *
			               p_transtable_get_out->table_depth);

			/* transfer return parameters back into user space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_READ) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf,
					     goi_function_table[nr].size_out);
				p_exchange->length =
						goi_function_table[nr].size_out;
			} else {
				p_exchange->length = 0;
			}

			if (p_mem != NULL)
				IFXOS_MemFree(p_mem);
		} else {
			optic_ll_copy ( p_dev, goi_function_table, p_exchange,
			                nr, buf );
		}
	} else
	if ((type == OPTIC_FCSI_MAGIC) && (nr < OPTIC_FCSI_MAX) &&
	    (nr == _IOC_NR(fcsi_function_table[nr].id))) {
		optic_ll_copy ( p_dev, fcsi_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_MM_MAGIC) && (nr < OPTIC_MM_MAX) &&
	    (nr == _IOC_NR(mm_function_table[nr].id))) {
		optic_ll_copy ( p_dev, mm_function_table, p_exchange, nr, buf );
	} else
	if ((type == OPTIC_MPD_MAGIC) && (nr < OPTIC_MPD_MAX) &&
	    (nr == _IOC_NR(mpd_function_table[nr].id))) {
		optic_ll_copy ( p_dev, mpd_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_BERT_MAGIC) && (nr < OPTIC_BERT_MAX) &&
            (nr == _IOC_NR(bert_function_table[nr].id))) {
		optic_ll_copy ( p_dev, bert_function_table, p_exchange, nr,
				buf );
	} else
	if ((type == OPTIC_OMU_MAGIC) && (nr < OPTIC_OMU_MAX) &&
	    (nr == _IOC_NR(omu_function_table[nr].id))) {
		optic_ll_copy ( p_dev, omu_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_BOSA_MAGIC) && (nr < OPTIC_BOSA_MAX) &&
	    (nr == _IOC_NR(bosa_function_table[nr].id))) {
		optic_ll_copy ( p_dev, bosa_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_CAL_MAGIC) && (nr < OPTIC_CAL_MAX) &&
	    (nr == _IOC_NR(cal_function_table[nr].id))) {
		if (nr == _IOC_NR(FIO_CAL_MEASURE_RSSI_1490_GET)) {
			/* transfer parameters into kernel space */
			if (_IOC_DIR(cal_function_table[nr].id) & _IOC_WRITE)
				OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
						cal_function_table[nr].size_in);

			p_measure_rssi_1490_get_in = (struct
					optic_measure_rssi_1490_get_in *) buf;
			p_measure_rssi_1490_get_out = (struct
					optic_measure_rssi_1490_get_out *) buf;

			number = p_measure_rssi_1490_get_in->number;
			p_mem_original = p_measure_rssi_1490_get_in->p_data;

			if (p_mem_original != NULL)
				p_mem = IFXOS_MemAlloc( sizeof(uint16_t) *
							number);
			else
				p_mem = NULL;

			p_measure_rssi_1490_get_in->p_data = p_mem;

			/* call API routine */
			if (cal_function_table[nr].p_entry1) {
				p_exchange->error =
					cal_function_table[nr].p_entry1 ( p_dev,
								p_dev->io_buf );
         		} else
         		if (cal_function_table[nr].p_entry2) {
				p_exchange->error =
					cal_function_table[nr].p_entry2 ( p_dev,
						p_dev->io_buf, p_dev->io_buf );
         		}

			if ((p_mem != NULL) && (p_mem_original != NULL))
				OPTIC_COPY_TO_USER ( p_mem_original, p_mem,
					       sizeof(uint16_t) * number);

			/* transfer return parameters back into user space */
			if (_IOC_DIR(cal_function_table[nr].id) & _IOC_READ) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf,
					     cal_function_table[nr].size_out);
				p_exchange->length =
						cal_function_table[nr].size_out;
			} else {
				p_exchange->length = 0;
			}


			if (p_mem != NULL)
				IFXOS_MemFree(p_mem);

		} else {
			optic_ll_copy ( p_dev, cal_function_table, p_exchange,
			                nr, buf );
		}
	} else
	if ((type == OPTIC_DCDC_APD_MAGIC) && (nr < OPTIC_DCDC_APD_MAX) &&
	    (nr == _IOC_NR(dcdc_apd_function_table[nr].id))) {
		optic_ll_copy ( p_dev, dcdc_apd_function_table, p_exchange, nr,
				buf );
	} else
	/*@ 🔴🔴 999zzzza1 — 999zzzzc2 CLOSED ONE OF **THREE** DISPATCHERS, AND THE ONE IT MISSED IS
	   THE LIVE ONE. Its own comment (now in drv_optic_devio.c) states it removed "two whole
	   magics", and in devio.c that is true — its chain goes DCDC_APD -> LDO with the CORE/DDR
	   blocks gone. But `drv_optic_linux.c` and `drv_optic_base.c` carry their OWN copies of the
	   same if/else chain and both still dispatched OPTIC_DCDC_CORE_MAGIC (210) and
	   OPTIC_DCDC_DDR_MAGIC (211). `drv_optic_linux.c` is the real `optic_ioctl' entry point, so
	   the userland surface the earlier patch set out to remove was still fully open.
	   ⇒ RESTATING WHY IT MATTERS, from 999zzzzc2's own words: "an IOCTL is what omcid and any
	     userland process actually issues. FIO_DCDC_CORE_CFG_SET and FIO_DCDC_DDR_CFG_SET write
	     the core and DDR voltage regulators; ENABLE/DISABLE can turn a rail off. None of it
	     exists in stock." Verified afresh here, from the oracle: magics 210/211 and the ten
	     FIO_DCDC_{CORE,DDR}_* ioctls occur ZERO times, with dcdc_apd_function_table (oracle = 1)
	     as the positive control — stock exposes the APD rail and NEITHER SoC rail.
	   ⭐ CORROBORATED INDEPENDENTLY BY W100, which decoded the oracle's own DC/DC code: 7.5.1
	     touches the core block from exactly ONE path — `optic_ll_dcdc_core_restore_hw_values'
	     @0x19eb4, called only from a KERNEL REBOOT NOTIFIER with interrupts hard-off — and it
	     never touches the DDR block at all (`dcdc_ddr' is never even ioremapped; ZERO references
	     module-wide, against positive controls `pma' 148, `dcdc_apd' 13, `dcdc_core' 9).
	   ⚠ SAFE BECAUSE EACH FAMILY OWNS ITS MAGIC, which is the check 999zzzzc2 made and I re-made:
	     CLAUDE.md's contiguity rule (`optic_ioctl' asserts `_IOC_NR(id) == index', so a HOLE makes
	     every slot above it return -EINVAL) applies WITHIN one magic's table. APD is magic 209
	     numbering 0..4, CORE 210, DDR 211. Removing two whole magics leaves APD's 0..4 untouched.
	     ⛔ Do NOT use this as precedent for dropping a single slot from a shared table.
	   ⚠ The tables themselves (`dcdc_core_function_table', `dcdc_ddr_function_table'), their
	     handlers and the ll setters behind them stayed until W1393 deleted them (999zzzzzzzzzzzzzzz1):
	     unreachable const data and code, removed under the no-dead-code rule. What made them
	     dangerous was the dispatch, not their existence — gate 2eq still guards both.
	   ⭐ THE LESSON, and it is why this comment is long: the earlier patch was RIGHT about the
	     oracle and INCOMPLETE in our tree, and its own comment asserted the completion. Nothing
	     re-checked it for months. When a fix removes a surface, grep for EVERY dispatcher of that
	     surface — `grep -rn "_MAGIC) &&" over src` lists all three in one command. */
	if ((type == OPTIC_LDO_MAGIC) && (nr < OPTIC_LDO_MAX) &&
	    (nr == _IOC_NR(ldo_function_table[nr].id))) {
		optic_ll_copy ( p_dev, ldo_function_table, p_exchange, nr,
				buf );
	} else
	/*@ 7.5.1 event magic 0xdc (220). #FAITHFUL-999zzzzzzzzzzh3 (W330 O2-§26): THIS ARM USED TO SHADOW ROWS 0/1/2
	   AND THE OPTIC EVENT FIFO WAS THEREFORE DEAD.
	   The comment that stood here said rows 0/1/2 "never arrive here — drv_optic_devio.c services
	   them inline first". They do arrive here: devio.c is a DIFFERENT dispatch chain (CLAUDE.md's
	   three-chain hazard), and the LIVE one is this function, reached through the fops
	   `unlocked_ioctl`. Rows 0/1/2 of event_function_table are TEinline() — all three handler words
	   NULL — so optic_ll_copy ran no handler, left p_exchange->error at whatever userland had put
	   there, set length = size_out = 0 and returned 0. Net effect: FIO_OPTIC_EVENT_SET never set
	   fifo_nfc.enable, so drv_optic_common.c never cloned a single event into the per-fd FIFO,
	   optic_poll never returned POLLIN, FIO_OPTIC_EVENT_FIFO always reported length 0 and
	   FIO_OPTIC_EVENT_GET could not even tell userland the channel was off. Every mod_optic event --
	   LOS/signal-detect, FSM state changes, laser/MPD events, and the temperature alarm bits 13/14
	   that only userland can act on -- was invisible.
	   ORACLE optic_ioctl @0x1af48 services nr 0/1/2 INLINE and consults the table only above that:
	     0x1b798 `sltiu $2,$7,0x5`   nr < 5, else -EINVAL
	     0x1b7a4 `bnez $7,0x1b830`   nr == 0 -> the FIFO read, under optic_spinlock_get/release
	     0x1b830 `bne $7,$2(=1),..`  nr == 1 -> length check then `sw` of the enable flag
	     0x1b88c `bne $7,$2(=2),..`  nr == 2 -> read the flag back, copy 4 bytes out
	     0x1b8e0 `sll $3,$7,0x5`     nr >= 3 ONLY: index event_function_table, `lbu +3` id check,
	                                 `jal optic_ll_copy` @0x1b908
	   The bound below is written as `> _IOC_NR(FIO_OPTIC_EVENT_GET)` rather than a literal 3 so it
	   follows the ids; rows 3 and 4 (the pin-config verbs) are what this arm exists for, and
	   optic_ll_copy's handler-less rejection still covers row 3 until it is ported. */
	if ((type == OPTIC_EVENT_MAGIC) && (nr < OPTIC_EVENT_MAX) &&
	    (nr > _IOC_NR(FIO_OPTIC_EVENT_GET)) &&
	    (nr == _IOC_NR(event_function_table[nr].id))) {
		optic_ll_copy ( p_dev, event_function_table, p_exchange, nr,
				buf );
	} else
#ifdef INCLUDE_CLI_SUPPORT
	if ((type == _IOC_TYPE(FIO_OPTIC_CLI)) &&
	    (nr == _IOC_NR(FIO_OPTIC_CLI))) {
		if (p_exchange->length<(OPTIC_IO_BUF_SIZE-1)) {
			OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
							p_exchange->length + 1);
			/*@ #FAITHFUL-DEVIATION(optic cli command terminator) — DEVIATIONS §A, the optic half of A53 (W1433 part AU7):
			   7.5.1 (@0x1b724 __copy_user, @0x1b730 optic_cli) hands the copied bytes to the parser unterminated, which
			   walks on into what an earlier reply left in io_buf. Terminate after the copied span (index <=
			   OPTIC_IO_BUF_SIZE - 1 by the guard above); a command that ends inside what the caller sent parses
			   identically. */
			buf[p_exchange->length + 1] = 0;
			size = optic_cli ( p_dev, buf );

			if (size >= 0 && size<(OPTIC_IO_BUF_SIZE-1)) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf, size + 1);
				p_exchange->length = size + 1;
				p_exchange->error = 0;
			} else {
				p_exchange->length = 0;
				p_exchange->error = -1;
			}
		} else {
			/*@ #FAITHFUL-FIX(optic cli oversize answer) — DEVIATIONS §C, the optic half of `cli oversize answer`: 7.5.1
			   (guard `sltiu …,0x13ff` @0x1b6f0, `beqz` @0x1b6f4 → the copy-back @0x1b910) stores nothing on this path
			   and returns 0; ours answers error -1, length 0, as 7.5.1 does for a reply that does not fit
			   (@0x1b780-0x1b78c). */
			p_exchange->length = 0;
			p_exchange->error = -1;
		}
	} else
#else
#  warning CLI support not enabled
#endif
	if ((type == _IOC_TYPE(FIO_OPTIC_EVENT_FIFO)) &&
	    (nr == _IOC_NR(FIO_OPTIC_EVENT_FIFO))) {
		uint32_t len = 0;
		/*@ #FAITHFUL-DEVIATION(event fifo copy outside irq-off) — DEVIATIONS §F F-EVFIFO (999zzzzzzzzzzl991,
		   W611 difference 3): the user copy runs after the lock is dropped, see below. */
		/*@ #FAITHFUL-999zzzzzzzzzzh3 (W330 O2-§26): the oracle removes the element UNDER THE FIFO LOCK and copies
		   what it removed (`optic_spinlock_get` @0x1b7b0, `jal IFX_Var_Fifo_readElement` @0x1b7c0,
		   `__copy_user` @0x1b7f8, `jal optic_spinlock_release` @0x1b820). Ours PEEKED without the
		   lock, copied straight out of the FIFO buffer to userland, and only then removed the
		   element -- so a concurrent optic_fifo_write could overwrite the bytes mid-copy. This never
		   ran before now, because the table arm above swallowed the ioctl. optic_fifo_read already
		   does the lock-held readElement plus the memcpy into a kernel buffer (drv_optic_common.c),
		   so the user copy lands outside the interrupts-off region instead of inside it as stock's
		   does -- same bytes, same atomicity, no copy_to_user with interrupts disabled. */
		if (optic_fifo_read ( &p_dev->fifo_nfc, buf, &len )
		    == OPTIC_STATUS_OK) {
			OPTIC_COPY_TO_USER ( p_exchange->p_data, buf, len );
			p_exchange->length = len;
			p_exchange->error = 0;
		} else {
			p_exchange->length = 0;
			p_exchange->error = -1;
		}
	} else
	if ((type == _IOC_TYPE(FIO_OPTIC_EVENT_SET)) &&
	    (nr == _IOC_NR(FIO_OPTIC_EVENT_SET))) {
		enum optic_activation *p_data = (enum optic_activation *) &buf[0];
		OPTIC_COPY_FROM_USER ( buf, p_exchange->p_data,
		                 sizeof(enum optic_activation) );
		if (p_exchange->length == sizeof(enum optic_activation)) {
			p_dev->fifo_nfc.enable = (*p_data == OPTIC_ENABLE) ?
								true : false;
		} else {
			return ret;
		}
	} else
	if ((type == _IOC_TYPE(FIO_OPTIC_EVENT_GET)) &&
	    (nr == _IOC_NR(FIO_OPTIC_EVENT_GET))) {
		enum optic_activation *p_data = (enum optic_activation *)&buf[0];
		*p_data = (p_dev->fifo_nfc.enable == true) ?
						OPTIC_ENABLE : OPTIC_DISABLE;
		OPTIC_COPY_TO_USER ( p_exchange->p_data, p_data,
		               sizeof(enum optic_activation) );
		p_exchange->length = sizeof(enum optic_activation);
		p_exchange->error = 0;
	} else {
		return ret;
	}

	OPTIC_COPY_TO_USER((void *)arg, p_exchange, sizeof(struct optic_exchange));
	return 0;
}

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the version information from the driver.

   \param buf destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_version_get ( struct seq_file *s )
{
	seq_printf(s, "%s" OPTIC_CRLF, &optic_whatversion[4]);
	/*@ #KERNEL-API(proc version banner) — DEVIATIONS §F F-DATE (999zzzzzzzzzzl994, W600 §0x27b4):
	   7.5.1 prints "Compiled on %s, %s" with __DATE__/__TIME__ (@0x27d8-0x27f4); the 6.12 kbuild
	   compiles every module with -Werror=date-time (scripts/Makefile.extrawarn), so we print the
	   kernel release instead. */
	seq_printf(s, "Compiled for Linux kernel %s" OPTIC_CRLF, UTS_RELEASE);
	/*@ #FAITHFUL-999zzzzzzzzzzd4 the oracle prints THREE lines here, not two:
	     27d0  jal seq_printf   $LC38 '%s\n'                 optic_whatversion+4
	     27f0  jal seq_printf   $LC39 'Compiled on %s, %s\n'  __DATE__, __TIME__
	     27f8  jal <anon@0x12c>                               the part-type selector
	     2804  sll $2,$2,0x2                                  index * 4
	     280c  addu $2,$2,.rodata+0x200                       a 7-entry char* table
	           seq_printf       $LC42 'ONU Device Type, %s\n'
	   The middle line is the __DATE__/__TIME__ banner that -Wdate-time and
	   reproducible builds forbid us from matching; the THIRD was simply absent.
	   ⚠ THE INDEX IS 0, AND THE REASON IS WRITTEN OUT IN FULL ABOVE
	   optic_version_get IN drv_optic_common.c — read THAT block rather than a
	   copy of it here. It names the oracle's fuse-word selector, the accessors
	   we do have and why none of them answers this question, and why a constant
	   would be right on this board and silently wrong on every other.
	   ⭐ This line reuses the SAME table and the SAME index as that function, so
	   when a selector does land, both follow it together and cannot drift.
	   ⛔ Do NOT hardcode index 4 because this board is a FALC ON-S: the oracle
	   DECODES it. */
	/*@ 999zzzzzzzzzzl94: the oracle's selector (@0x27f8) indexes the table, as in
	   optic_version_get; the "index 0" note above is history. */
	seq_printf(s, "ONU Device Type, %s" OPTIC_CRLF,
		   optic_chip_name[optic_ll_status_part_type_get()]);
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the Temperature Table details from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_temptable_get ( struct seq_file *s )
{
	int i, temp;
	struct optic_control *p_ctrl;
	int16_t bias_high[3], mod_high[3], vapd_high,
	        ith_high, se_high, rx1490_high;
	uint16_t bias_low[3], mod_low[3], vapd_low,
	         ith_low, se_low, rx1490_low;
	struct optic_table_temperature_corr *tab;
	uint8_t *quality;
	uint8_t j;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
		*/
		p_ctrl = &optic_ctrl[i];
		if (p_ctrl->table_temperature_corr == NULL)
			continue;

		tab = p_ctrl->table_temperature_corr;

		/**
		300K:  Ibias,Imod,age (qual) ref:   1.00  1.00  12345  (1)
		       Ibias,Imod,age (qual) -3dB:  1.00  1.00  12345  (1)
		       Ibias,Imod,age (qual) +3dB:  1.00  1.00  12345  (1)
		       Vapd (qual):
		300K: Ibias/Imod[ref|-3dB|-6dB]:  11.00/11.00  11.00/11.00  11.00/11.00 (3)
		      Vapd, MPDresp_corr, age:    10.00 (1)     1.123 (2)   90000:11 (3)
		*/


		for (temp=p_ctrl->config.range.tabletemp_extcorr_min;
		     temp<=p_ctrl->config.range.tabletemp_extcorr_max; temp++) {
			i = temp - p_ctrl->config.range.tabletemp_extcorr_min;
			quality = p_ctrl->table_temperature_corr[i].quality;

			for (j=0; j<3; j++) {
				optic_float2int ( tab[i].ibiasimod.ibias[j],
		                	  	  OPTIC_FLOAT2INTSHIFT_CURRENT,
						  100, &(bias_high[j]),
						  &(bias_low[j]) );

				optic_float2int ( tab[i].ibiasimod.imod[j],
		                	  	  OPTIC_FLOAT2INTSHIFT_CURRENT,
						  100, &(mod_high[j]),
						  &(mod_low[j]) );
			}

			optic_float2int ( tab[i].laserref.ith,
					  OPTIC_FLOAT2INTSHIFT_CURRENT,
					  100, &ith_high, &ith_low );

			optic_float2int ( tab[i].laserref.se,
					  OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY,
					  100, &se_high, &se_low );

			optic_float2int ( tab[i].vapd.vref,
					  OPTIC_FLOAT2INTSHIFT_VOLTAGE,
					  100, &vapd_high, &vapd_low );

			/*@ #FAITHFUL-999zzzzzzzzzzc0: the oracle's third row is the
			   RX1490 factor and NOTHING else.  Do NOT map its row[0x00]
			   onto our factor[0]: our factor[] is indexed by
			   OPTIC_CFACTOR_*, whose slot 0 is PTH, and the LABEL is what
			   identifies the quantity.  7.5.1 scales it Q11/1000, which is
			   our OPTIC_FLOAT2INTSHIFT_CORRFACTOR.
			   ⚠ Every one of 7.5.1's four temptable formats ENDS IN "%s" and is
			   passed "
" as an argument ($LC3), rather than carrying the newline
			   in the literal.  Matching that makes the .rodata strings identical
			   instead of merely rendering the same -- string_diff reported all
			   four as OURS-ONLY when they were concatenated. */
			/*@ #FAITHFUL-999zzzzzzzzzzh5: slot 0 -- the oracle's proc dump `lhu $4,0x0($18)` @0x29a0 feeds "RX1490 factor" */
			optic_float2int ( tab[i].factor[OPTIC_CFACTOR_RX1490_751].
					  corr_factor,
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &rx1490_high, &rx1490_low );

			seq_printf(s, "%03dK: Ibias/Imod [normal|low|v.low]:  %2d.%02d/%2d.%02d   %2d.%02d/%2d.%02d   %2d.%02d/%2d.%02d (%d)%s",
					temp, bias_high[0], bias_low[0],
					mod_high[0], mod_low[0],
					bias_high[1], bias_low[1],
					mod_high[1], mod_low[1],
					bias_high[2], bias_low[2],
					mod_high[2], mod_low[2],
					quality[OPTIC_TABLETYPE_IBIASIMOD-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					OPTIC_CRLF);

			/*@ #FAITHFUL-999zzzzzzzzzzc0: 7.5.1 prints Vapd/sat, Ith/SE and
			   age on ONE row with TWO variants, chosen by ctrl+0x644
			   (`lw $3,0x644($19)` @0x2a3c, `bne $3,1` @0x2a44).  That field
			   is our config.dcdc_apd.enable -- our own header already records
			   the identity, and both sides normalise it to 0/1.  When the APD
			   rail is disabled the four Vapd/sat columns are replaced by the
			   LITERAL text "not available"; it is not a %s argument. */
			if (p_ctrl->config.dcdc_apd.enable == 1) {
				seq_printf(s, "      Vapd/sat, Ith/SE, age:          %2d.%02d/%d (%1d) %2d.%02d/%3d.%02d (%1d)   %4d:%02d:%02d%s",
					vapd_high, vapd_low,
					tab[i].vapd.sat,
					quality[OPTIC_TABLETYPE_VAPD-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					ith_high, ith_low,
					se_high, se_low,
					quality[OPTIC_TABLETYPE_LASERREF-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					tab[i].laserref.age / 3600,
					(tab[i].laserref.age / 60) % 60,
					tab[i].laserref.age % 60,
					OPTIC_CRLF);
			} else {
				seq_printf(s, "      Vapd/sat, Ith/SE, age:         not available  %2d.%02d/%3d.%02d (%1d)   %4d:%02d:%02d%s",
					ith_high, ith_low,
					se_high, se_low,
					quality[OPTIC_TABLETYPE_LASERREF-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					tab[i].laserref.age / 3600,
					(tab[i].laserref.age / 60) % 60,
					tab[i].laserref.age % 60,
					OPTIC_CRLF);
			}

			seq_printf(s, "      RX1490 factor:                   %1d.%03d (%1d)%s",
					rx1490_high, rx1490_low,
					quality[OPTIC_TABLETYPE_RSSI1490-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					OPTIC_CRLF);

		}

	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the Temperature Translation Table from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_temptrans_get ( struct seq_file *s )
{
	int i, temp;
	struct optic_control *p_ctrl;
	struct optic_temptrans *trans;
	uint8_t *quality;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
		*/
		p_ctrl = &optic_ctrl[i];
		if (p_ctrl->table_temperature_nom == NULL)
			continue;

		/**
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		*/

		for (temp=p_ctrl->config.range.tabletemp_extnom_min;
		     temp<=p_ctrl->config.range.tabletemp_extnom_max; temp++) {
			i = temp - p_ctrl->config.range.tabletemp_extnom_min;
			quality = p_ctrl->table_temperature_nom[i].quality;
			trans = &(p_ctrl->table_temperature_nom[i].temptrans);


			seq_printf(s, "%03dK -> %03dK (%1d)   ", temp,
			           trans->temp_corr,
			           quality[OPTIC_TABLETYPE_TEMPTRANS-
			            	   OPTIC_TABLETYPE_TEMP_NOM_MIN]);
			if (((i+1) % 4) == 0)
				seq_printf(s, OPTIC_CRLF);
		}
		/*@ #FAITHFUL-PORT(473 temptrans tail) — 999zzzzzzzzzzl98, W600 §0x2c14: 7.5.1 closes an
		   unfinished line after the loop (@0x2cec-0x2cfc), with `i` the reused row index — or
		   the instance index when the range is empty, which prints the newline too. */
		if (((i + 1) % 4) != 0)
			seq_printf(s, OPTIC_CRLF);
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the gain settings details from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_gainsettings_get ( struct seq_file *s )
{
	int i;
	struct optic_control *p_ctrl;
	int16_t factor_high, corr_high;
	uint16_t factor_low, corr_low;
	struct optic_measurement *measure;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
*/
		p_ctrl = &optic_ctrl[i];
		measure = &(p_ctrl->calibrate.measurement);

		/*@ 999zzzzzzzzzzl98, W600 §0x2d34: both of 7.5.1's formats ($LC48/$LC49) end WITHOUT a
		   newline — stock prints the header and the rows as one line. */
		seq_printf(s,    "gain selector   gain factor   offset   gain correction ");
		/*                     1              0,25        133        1234,993         */
		for (i=0; i<OPTIC_GAIN_SELECTOR_MAX; i++) {

			optic_float2int ( measure->gain[i].factor,
					  OPTIC_FLOAT2INTSHIFT_GAINFACTOR,
					  100, &factor_high, &factor_low );

			optic_float2int ( measure->gain[i].correction,
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &corr_high, &corr_low  );

			seq_printf(s, "     %d             %2d.%02d      %5d        %2d.%03d ",
				i, factor_high, factor_low,
				measure->gain[i].offset,
				corr_high,corr_low);
		}
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the gain settings details from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
/*@ #FAITHFUL-999zzzzzzzzzzc1: rewritten against 7.5.1's optic_proc_monitor_get
   @0x2e18 (2308 B).  Seventeen seq_printf calls, ordered here by RELOCATION
   OFFSET rather than by .rodata order (the two are not the same thing), every
   format string taken byte-for-byte out of the oracle.

   THREE THINGS OURS GOT WRONG, all of them substantive:

   (1) THE COLUMN HEADER IS OURS-ONLY.  We opened with
       "                                  ref.        -3dB        -6dB        global"
       and the oracle prints no header at all -- the string "-3dB" occurs ZERO
       times in mod_optic.ko.  Removed.

   (2) COLUMN 4 WAS READING SLOTS THE ORACLE DOES NOT USE.  We printed
       <array>[OPTIC_GAINBANK_GLOBAL]; 7.5.1 keeps the debug/manual column in a
       SEPARATE block and its arrays are exactly three wide -- the tia gain sel
       loop bound is `addiu $22,$16,0x693` @0x2ef0, i.e. it walks 0x690..0x692
       and stops.  Its fourth column comes from ctrl+0x714..0x71e, which is our
       `config.debug` block one field for one field, in order and in width:
         +0x714 tia_gain_selector  +0x715 cal_current   +0x716 scalefactor_mod
         +0x718 dcal_ref_p0        +0x71a dcal_ref_p1
         +0x71c dref_p0            +0x71e dref_p1
       and from ctrl+0x532..0x546 for the calibrate-side rows, which is our
       `calibrate.dbg_*` set (dbg_dac_offset_tia_c/_f, dbg_dac_offset_delta_p0/
       _p1_c/_f, dbg_coarse_fine_ratio_mpd, dbg_ratio_p0/_p1,
       dbg_gain_correct_p0/_p1).
       ⚠ Both slots exist on our side and they are NOT interchangeable: the
       [GAINBANK_GLOBAL] element is written by cal_*_set(gainbank = 3) off the
       ioctl, while config.debug.* is the calibration debug shadow that
       drv_optic_mpd.c and drv_optic_calc.c actually compute with.  Reading the
       wrong one is why our 4th column read 0.00 on the bench.

   (3) TWO ROWS WERE SCALED THAT STOCK PRINTS RAW.  the dcal_ref and dref rows went
       through optic_float2int(OPTIC_FLOAT2INTSHIFT_DREF, 10) as "%6d.%01d";
       7.5.1 prints them as plain "%4d", under the labels "P0 MPD current ref."
       and "P0 MPD target ref." rather than "P0 Dcal_ref:" / "P0 Dref:".

   THE tia gain sel (%2d.%1d) DECODE, taken from the disassembly rather than
   inferred -- it is a DOUBLE indirection and the obvious reading is wrong:
       2efc lbu  $4,0x0($17)     ; sel = tia_gain_selector[i]
       2f00 lhu  $2,0x63a($16)   ; gvs register  (our config.fcsi.gvs)
       2f08 sll  $4,$4,0x2       ; sel * 4
       2f0c srav $4,$2,$4        ; gvs >> (4*sel)
       2f10 jal  optic_tiagain_to_cfratio
       2f14 andi $4,$4,0xf       ; DELAY SLOT -> the `gain` argument
       2f28 addiu $5,$zero,0xb   ; then float2int shift 11
       2f2c addiu $6,$zero,0xa   ;                scale 10
   i.e. the STORED selector picks a NIBBLE of the gain register, and that nibble
   indexes the cfratio table.  We already have optic_tiagain_to_cfratio, so no
   table is duplicated here.
   ⚠ config.debug.tia_gain_selector == 0xff selects the second format, whose
   fourth column is the literal text "inval" (`beq $2,$3,0x3008` @0x2f4c).

   THE power level ROW: p0/p1 are power POINTS in uW, ctrl+0x76c/+0x772, which
   optic_calc_ibiasimod READS -- they are our config.bosa.p0[]/p1[].  The '*'
   marker follows calibrate.powerlevel (ctrl+0x558), and when config.debug_mode
   (ctrl+0x77c) is set the manual column takes the '*' and NO level is marked.

   Display-only: no register write, no ioctl, no datapath. */
STATIC void optic_proc_monitor_get ( struct seq_file *s )
{
	int i, j;
	struct optic_control *p_ctrl;
	struct optic_config_monitor *mon;
	struct optic_config_debug *dbg;
	uint16_t cfr;
	int16_t hi[4];
	uint16_t lo[4];
	char mark[OPTIC_POWERLEVEL_MAX];
	char manual;
	uint8_t sel;

	/* 7.5.1's MPD reference current table, .rodata strings referenced from
	   optic_proc_monitor_get itself; the setter accepts only indices 2 and 3. */
	static const char * const cal_current_name[4] = {
		" off ", " open", "100uA", " 1mA "
	};

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		p_ctrl = &optic_ctrl[i];
		mon = &p_ctrl->config.monitor;
		dbg = &p_ctrl->config.debug;

		manual = (p_ctrl->config.debug_mode != 0) ? '*' : ' ';
		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			mark[j] = (manual == ' ' &&
				   (int) p_ctrl->calibrate.powerlevel == j) ?
				  '*' : ' ';

		seq_printf(s, " power level:          %4d/%4duW %c %4d/%4duW %c %4d/%4duW %c    manual %c%s",
			p_ctrl->config.bosa.p0[0], p_ctrl->config.bosa.p1[0], mark[0],
			p_ctrl->config.bosa.p0[1], p_ctrl->config.bosa.p1[1], mark[1],
			p_ctrl->config.bosa.p0[2], p_ctrl->config.bosa.p1[2], mark[2],
			manual, OPTIC_CRLF);

		/* the three per-level columns, then the debug shadow */
		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++) {
			sel = mon->tia_gain_selector[j];
			cfr = 0;
			(void) optic_tiagain_to_cfratio (
				(uint8_t) ((p_ctrl->config.fcsi.gvs >> (4 * sel)) & 0xf),
				&cfr );
			optic_float2int ( cfr, 11, 10, &(hi[j]), &(lo[j]) );
		}
		if (dbg->tia_gain_selector == 0xff) {
			seq_printf(s, " tia gain sel (0x%04X):   %1d (%2d.%1d)      %1d (%2d.%1d)      %1d (%2d.%1d)        inval%s",
				p_ctrl->config.fcsi.gvs,
				mon->tia_gain_selector[0], hi[0], lo[0],
				mon->tia_gain_selector[1], hi[1], lo[1],
				mon->tia_gain_selector[2], hi[2], lo[2],
				OPTIC_CRLF);
		} else {
			sel = dbg->tia_gain_selector;
			cfr = 0;
			(void) optic_tiagain_to_cfratio (
				(uint8_t) ((p_ctrl->config.fcsi.gvs >> (4 * sel)) & 0xf),
				&cfr );
			optic_float2int ( cfr, 11, 10, &(hi[3]), &(lo[3]) );
			seq_printf(s, " tia gain sel (0x%04X):   %1d (%2d.%1d)      %1d (%2d.%1d)      %1d (%2d.%1d)      %1d (%2d.%1d)%s",
				p_ctrl->config.fcsi.gvs,
				mon->tia_gain_selector[0], hi[0], lo[0],
				mon->tia_gain_selector[1], hi[1], lo[1],
				mon->tia_gain_selector[2], hi[2], lo[2],
				dbg->tia_gain_selector, hi[3], lo[3],
				OPTIC_CRLF);
		}

		/*@ #FAITHFUL-DEVIATION(monitor cal_current index), FOUR SITES.  The
		   oracle indexes its 4-entry name table with the stored value and
		   applies no bound; the setter only ever accepts 2 or 3, but a value
		   arriving any other way would read past the table.  We clamp to the
		   table and print the value unchanged, so in-range output is
		   byte-identical. */
#define CAL_CUR_NAME(v) (cal_current_name[(unsigned)(v) & 3])
		seq_printf(s, " MPD reference current:  %s (%1d)     %s (%1d)     %s (%1d)     %s (%1d)%s",
			CAL_CUR_NAME(mon->cal_current[0]), mon->cal_current[0],
			CAL_CUR_NAME(mon->cal_current[1]), mon->cal_current[1],
			CAL_CUR_NAME(mon->cal_current[2]), mon->cal_current[2],
			CAL_CUR_NAME(dbg->cal_current), dbg->cal_current,
			OPTIC_CRLF);
#undef CAL_CUR_NAME

		/*@ ⚠ gain_correct_p0/_p1 are [OPTIC_POWERLEVEL_MAX] and indexed by
		   POWERLEVEL, never by gainbank -- OPTIC_GAINBANK_GLOBAL is 3 and
		   there is no slot 3.  Their 4th column is the dbg_ shadow, which is
		   also what the oracle does (ctrl+0x544/0x546, apart from its
		   ctrl+0x526 array). */
		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.gain_correct_p0[j],
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_gain_correct_p0,
				  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
				  1000, &(hi[3]), &(lo[3]) );
		seq_printf(s, " gain correct factor P0:   %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.gain_correct_p1[j],
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_gain_correct_p1,
				  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
				  1000, &(hi[3]), &(lo[3]) );
		seq_printf(s, " gain correct factor P1:   %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( mon->scalefactor_mod[j],
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &(hi[j]), &(lo[j]) );
		optic_float2int ( dbg->scalefactor_mod,
				  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
				  1000, &(hi[3]), &(lo[3]) );
		seq_printf(s, " scale factor Imod:        %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		seq_printf(s, " P0 MPD current ref.:       %4d          %4d          %4d          %4d%s",
			mon->dcal_ref_p0[0], mon->dcal_ref_p0[1],
			mon->dcal_ref_p0[2], dbg->dcal_ref_p0, OPTIC_CRLF);
		seq_printf(s, " P1 MPD current ref.:       %4d          %4d          %4d          %4d%s",
			mon->dcal_ref_p1[0], mon->dcal_ref_p1[1],
			mon->dcal_ref_p1[2], dbg->dcal_ref_p1, OPTIC_CRLF);
		seq_printf(s, " P0 MPD target ref.:        %4d          %4d          %4d          %4d%s",
			mon->dref_p0[0], mon->dref_p0[1],
			mon->dref_p0[2], dbg->dref_p0, OPTIC_CRLF);
		seq_printf(s, " P1 MPD target ref.:        %4d          %4d          %4d          %4d%s",
			mon->dref_p1[0], mon->dref_p1[1],
			mon->dref_p1[2], dbg->dref_p1, OPTIC_CRLF);

		seq_printf(s, " MPD offset c/f:           %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d%s",
			p_ctrl->calibrate.dac_offset_tia_c[0],
			p_ctrl->calibrate.dac_offset_tia_f[0],
			p_ctrl->calibrate.dac_offset_tia_c[1],
			p_ctrl->calibrate.dac_offset_tia_f[1],
			p_ctrl->calibrate.dac_offset_tia_c[2],
			p_ctrl->calibrate.dac_offset_tia_f[2],
			p_ctrl->calibrate.dbg_dac_offset_tia_c,
			p_ctrl->calibrate.dbg_dac_offset_tia_f, OPTIC_CRLF);
		seq_printf(s, " P0 delta offset c/f:      %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d%s",
			p_ctrl->calibrate.dac_offset_delta_p0_c[0],
			p_ctrl->calibrate.dac_offset_delta_p0_f[0],
			p_ctrl->calibrate.dac_offset_delta_p0_c[1],
			p_ctrl->calibrate.dac_offset_delta_p0_f[1],
			p_ctrl->calibrate.dac_offset_delta_p0_c[2],
			p_ctrl->calibrate.dac_offset_delta_p0_f[2],
			p_ctrl->calibrate.dbg_dac_offset_delta_p0_c,
			p_ctrl->calibrate.dbg_dac_offset_delta_p0_f, OPTIC_CRLF);
		seq_printf(s, " P1 delta offset c/f:      %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d%s",
			p_ctrl->calibrate.dac_offset_delta_p1_c[0],
			p_ctrl->calibrate.dac_offset_delta_p1_f[0],
			p_ctrl->calibrate.dac_offset_delta_p1_c[1],
			p_ctrl->calibrate.dac_offset_delta_p1_f[1],
			p_ctrl->calibrate.dac_offset_delta_p1_c[2],
			p_ctrl->calibrate.dac_offset_delta_p1_f[2],
			p_ctrl->calibrate.dbg_dac_offset_delta_p1_c,
			p_ctrl->calibrate.dbg_dac_offset_delta_p1_f, OPTIC_CRLF);

		/*@ ⚠ shift 9 / scale 100 on all three ratio rows, NOT CORRFACTOR(11) /
		   1000 -- the oracle's loop @0x3528-0x3554 sets a1 = 9 and a2 = 100 in
		   the jal delay slot, and its own format carries TWO decimals. */
		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->coarse_fine_ratio_mpd[j], 9,
					  100, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->dbg_coarse_fine_ratio_mpd, 9,
				  100, &(hi[3]), &(lo[3]) );
		seq_printf(s, " MPD coarse/fine ratio:    %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.ratio_p0[j], 9,
					  100, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_ratio_p0, 9,
				  100, &(hi[3]), &(lo[3]) );
		seq_printf(s, " P0 coarse/fine ratio:     %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.ratio_p1[j], 9,
					  100, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_ratio_p1, 9,
				  100, &(hi[3]), &(lo[3]) );
		seq_printf(s, " P1 coarse/fine ratio:     %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);
	}

}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the Temperature Translation Table from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_temperatures_get ( struct seq_file *s )
{
	uint8_t i;
	struct optic_control *p_ctrl;
	struct optic_state *stat;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
		*/
		p_ctrl = &optic_ctrl[i];
		stat = &p_ctrl->state;

		/**
		jiffies temp_int temp_ext
		*/

		i = stat->index_temperature;

		do {
			if (i >= OPTIC_TEMPERATURE_HISTORY_DEPTH)
				i = 0;

			if (stat->temperatures[i].timestamp != 0) {
				seq_printf(s, "[ %u, %d, %d ]," OPTIC_CRLF,
					stat->temperatures[i].timestamp,
					stat->temperatures[i].temp_int,
					stat->temperatures[i].temp_ext);
			}

			i++;
		} while (i != stat->index_temperature);
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the status information from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_status_get ( struct seq_file *s )
{
	int i, k;
	struct optic_device *p_dev;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);

		seq_printf(s, "OPTIC FIFO enable = %d" OPTIC_CRLF,
		           optic_ctrl[i].fifo_worker.enable);
		seq_printf(s, "OPTIC FIFO avail = %d" OPTIC_CRLF,
			IFX_Var_Fifo_getCount(&optic_ctrl[i].fifo_worker.data));
		seq_printf(s, "OPTIC FIFO lost = %d" OPTIC_CRLF,
			   optic_ctrl[i].fifo_worker.lost);
		if (IFXOS_MutexGet(&optic_ctrl[i].list_lock) == IFX_SUCCESS) {
			p_dev = optic_ctrl[i].p_dev_head;
			k = 0;
			while (p_dev) {
				seq_printf(s, "Device[%d][%d]" OPTIC_CRLF,
				           i, k);
				seq_printf(s, "NFC FIFO enable = %d" OPTIC_CRLF,
					   p_dev->fifo_nfc.enable);
				seq_printf(s, "NFC FIFO avail = %d" OPTIC_CRLF,
				  IFX_Var_Fifo_getCount(&p_dev->fifo_nfc.data));
				seq_printf(s, "NFC FIFO lost = %d" OPTIC_CRLF,
					   p_dev->fifo_nfc.lost);
				p_dev = p_dev->p_next;
				k++;
			}
			IFXOS_MutexRelease(&optic_ctrl[i].list_lock);
		}
		/*@ #FAITHFUL-999zzzzzzzzzzd5: the oracle's optic_proc_status_get @0x13aec emits
		   EIGHT lines -- `OPTIC[%d]', the three OPTIC FIFO counters, `Device[%d][%d]' and
		   the three NFC FIFO counters -- and no interrupt-counter line. Dropped, with its
		   now-unused fetch. ⚠ It also read p_int_cnt[3] TWICE, so the SIGDET column was
		   never the signal-detect count anyway. */
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/*@ #FAITHFUL-DEVIATION(rx event counters) — W954, DEVIATIONS §B B52: /proc/driver/optic/rx_events, an ours-only READ-ONLY
   view of the counters drv_optic_ll_rx.h describes. It reads memory only (no register, no driver
   lock): each kind is copied until its seqcount is stable. Times are CLOCK_MONOTONIC ms (the clock
   of omci_ngd's events.json driver_mono_ms); 0 = never. `recent` = the newest 8 events, newest
   first, as <ms>:<value>. */
STATIC void optic_proc_rx_events_get ( struct seq_file *s )
{
	static const char *const name[OPTIC_RXEV_N] = { "dsm_reset", "itemp_range", "apd_off",
		"apd_on", "intrx_lol", "lol_recheck" };
	struct optic_rx_event_data d;
	unsigned int k, i, n, sq;

	seq_printf(s, "clock=monotonic now_ms=%llu" OPTIC_CRLF,
		   (unsigned long long)div_u64(ktime_get_ns(), NSEC_PER_MSEC));
	for (k = 0; k < OPTIC_RXEV_N; k++) {
		const bool hex = k == OPTIC_RXEV_INTRX_LOL || k == OPTIC_RXEV_LOL_RECHECK;

		do {
			sq = read_seqcount_begin(&optic_rx_events[k].seq);
			d = optic_rx_events[k].d;
		} while (read_seqcount_retry(&optic_rx_events[k].seq, sq));
		seq_printf(s, "kind=%s count=%u last_ms=%llu", name[k], d.count,
			   d.count ? (unsigned long long)div_u64(d.ring_ns[(d.count - 1) % OPTIC_RXEV_RING],
								 NSEC_PER_MSEC) : 0ULL);
		switch (k) {
		case OPTIC_RXEV_DSM_RESET:
			seq_printf(s, " dsm=%d low=%d high=%d checks=%u", d.val[0], d.val[1], d.val[2], d.checks);
			if (d.seen)
				seq_printf(s, " dsm_min=%d dsm_max=%d", d.min, d.max);
			else
				seq_puts(s, " dsm_min=none dsm_max=none");
			break;
		case OPTIC_RXEV_ITEMP_RANGE:
			seq_printf(s, " rc=%d temp_int=%d min=%d max=%d", d.val[0], d.val[1], d.val[2], d.val[3]);
			break;
		case OPTIC_RXEV_APD_OFF:
		case OPTIC_RXEV_APD_ON:
			seq_printf(s, " temp_int=%d", d.val[0]);
			break;
		case OPTIC_RXEV_INTRX_LOL:
			seq_printf(s, " irncr=0x%08x latched=%u", (uint32_t)d.val[0],
				   optic_ctrl[0].state.interrupts.rx_lock_lost ? 1 : 0);
			break;
		default:
			seq_printf(s, " irncr=0x%08x", (uint32_t)d.val[0]);
			break;
		}
		seq_puts(s, " recent=");
		n = d.count < OPTIC_RXEV_RING ? d.count : OPTIC_RXEV_RING;
		if (!n)
			seq_puts(s, "none");
		for (i = 0; i < n; i++) {
			unsigned int slot = (d.count - 1 - i) % OPTIC_RXEV_RING;

			unsigned long long ms = div_u64(d.ring_ns[slot], NSEC_PER_MSEC);

			if (hex)
				seq_printf(s, "%s%llu:0x%x", i ? "," : "", ms, (uint32_t)d.ring_val[slot]);
			else
				seq_printf(s, "%s%llu:%d", i ? "," : "", ms, d.ring_val[slot]);
		}
		seq_puts(s, OPTIC_CRLF);
	}
}

typedef void (*optic_dump) (struct seq_file *s);

STATIC int optic_proc_show ( struct seq_file *s, void *p )
{
	optic_dump dump = s->private;

	if (dump != NULL)
		dump(s);

	return 0;
}

STATIC __attribute__((__noipa__)) int optic_proc_open ( struct inode *inode, struct file *file )	/* noipa: gpon cpu0 island */
{
	return single_open ( file, optic_proc_show, pde_data(inode) );
}

struct proc_entry
{
	const char *name;
	void *callback;
	struct proc_ops ops;
};

static struct proc_entry proc_entries[] =
{
	{ "version", optic_proc_version_get},
	{ "temptable", optic_proc_temptable_get},
	{ "temptrans", optic_proc_temptrans_get},
	{ "gainset", optic_proc_gainsettings_get},
	{ "monitor", optic_proc_monitor_get},
	{ "temperatures", optic_proc_temperatures_get},
	{ "status", optic_proc_status_get},
	{ "rx_events", optic_proc_rx_events_get},	/*@ #FAITHFUL-DEVIATION(rx event counters) — W954, the LAST row */
};
#define optic_permission (S_IFREG | S_IRUGO)


/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): /proc/driver/optic reaches the driver from read (the show callback) and lseek
   (seq_lseek re-walks it); the reader task is pinned like an ioctl caller */
STATIC int optic_proc_open_island ( struct inode *inode, struct file *file )
{
	int r = gpon_island_enter ( "optic proc open" );

	return r ? r : optic_proc_open ( inode, file );
}

STATIC ssize_t optic_proc_read_island ( struct file *file, char __user *buf, size_t size, loff_t *ppos )
{
	int r = gpon_island_enter ( "optic proc read" );

	return r ? r : seq_read ( file, buf, size, ppos );
}

STATIC loff_t optic_proc_lseek_island ( struct file *file, loff_t offset, int whence )
{
	int r = gpon_island_enter ( "optic proc lseek" );

	return r ? r : seq_lseek ( file, offset, whence );
}

STATIC void optic_proc_entrycreate ( struct proc_dir_entry *parent_node,
				     struct proc_entry *proc_entry)
{
	memset(&proc_entry->ops, 0, sizeof(struct proc_ops));
	proc_entry->ops.proc_open    = optic_proc_open_island;
	proc_entry->ops.proc_read    = optic_proc_read_island;
	proc_entry->ops.proc_lseek   = optic_proc_lseek_island;
	proc_entry->ops.proc_release = single_release;

	proc_create_data ( proc_entry->name, optic_permission, parent_node,
			   &proc_entry->ops, proc_entry->callback);
}


/**
   Initialize and install the proc entry

   \return
   -1 or 0 on success

   \remarks
   Called by the kernel.
*/
STATIC int optic_proc_install ( void )
{
	struct proc_dir_entry *driver_proc_node;
	int i;

	driver_proc_node = proc_mkdir("driver/" GPON_OPTIC_NAME, NULL);
	if (driver_proc_node == NULL) {
		OPTIC_DEBUG_ERR("cannot create proc entry");
		return -1;
	}

	for(i=0; i<sizeof(proc_entries)/sizeof(proc_entries[0]);i++) {
		optic_proc_entrycreate ( driver_proc_node, &proc_entries[i] );
	}

	return 0;
}
#endif

STATIC irqreturn_t optic_isr_pma_rx ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	optic_ll_int_bosa_handle ( OPTIC_IRQ_TYPE_INTRX ,
			           p_ctrl->calibrate.thresh_codeword_los,
			           p_ctrl->calibrate.thresh_codeword_ovl,
			           &(p_ctrl->state.interrupts) );

	return IRQ_HANDLED;
}

STATIC irqreturn_t optic_isr_pma_tx ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	struct optic_interrupts *live = &(p_ctrl->state.interrupts);
	struct optic_interrupts s;

	/*@ #FAITHFUL-PORT 7.5.1 optic_bosa_tx_isr @0x13988 (356 B).
	   The temp is ZEROED BEFORE the call -- oracle 0x139ac `sw $zero,0x1c($sp)` sits in the
	   jal's DELAY SLOT -- because the handler read-modify-writes it. Reading into the LIVE
	   state instead (what we did before) destroys the edge information the alarms need, so
	   every BOSA TX alarm stock reports to userland was silent here.
	   ⚠ The RX ISR is DELIBERATELY NOT like this: oracle optic_isr_pma_rx @0x1a5f8 passes
	     &ctrl+0x8f4 directly and emits no alarms. Do not unify the two. */
	memset ( &s, 0x00, sizeof(struct optic_interrupts) );

	optic_ll_int_bosa_handle ( OPTIC_IRQ_TYPE_INTTX ,
			           p_ctrl->calibrate.thresh_codeword_los,
			           p_ctrl->calibrate.thresh_codeword_ovl,
			           &s );

	/*@ bit 16 `bias_overload` -> alarm 7. BOTH EDGES: oracle 0x139c8 `ext $6,$6,0x10,0x1`
	   passes the LIVE bit as val, so a clear is announced too. */
	if (s.tx_bias_limit != live->tx_bias_limit)
		optic_alarm ( p_ctrl, OPTIC_ALARM_BIAS_OVERLOAD,
			      s.tx_bias_limit ? 1 : 0 );
	live->tx_bias_limit = s.tx_bias_limit;

	/*@ bit 22 `rogue_ont_p0` -> alarm 3. RISING ONLY: oracle 0x13a04 `addiu $6,$zero,0x1` is
	   a literal, and guard-B (0x139fc `beqz $3`) requires the NEW bit to be set. */
	if ((s.tx_p0_interburst_alarm != live->tx_p0_interburst_alarm) &&
	    (s.tx_p0_interburst_alarm == true))
		optic_alarm ( p_ctrl, OPTIC_ALARM_ROGUE_ONT_P0, 1 );
	live->tx_p0_interburst_alarm = s.tx_p0_interburst_alarm;

	/*@ bit 20 -> alarm 1. RISING ONLY, same shape (oracle 0x13a44, guard 0x13a3c). */
	if ((s.tx_p0_intraburst_alarm != live->tx_p0_intraburst_alarm) &&
	    (s.tx_p0_intraburst_alarm == true))
		optic_alarm ( p_ctrl, OPTIC_ALARM_TX_P0_INTRA, 1 );
	live->tx_p0_intraburst_alarm = s.tx_p0_intraburst_alarm;

	/*@ bits 15 `modulation_overload` and 27 `laser_overload`.
	   ✅ 992 RETIRES THE DEFERRAL THAT SAT HERE.  It said "we have no such field"; patch 940
	      added `tx_fault_pin` (ctrl+0x778) and the field has existed since.  The blocker was
	      real when written and nothing rewrote the comment when it was removed — which is why
	      the arm is landing three patches late.  Re-read a deferral's CONDITION before
	      trusting its conclusion.
	   ⚠ ONE write for EITHER rising edge, not one per bit: oracle 0x13a70-0x13ab8 funnels both
	     tests into a single `fifo:` label, so a per-bit write would double-report.
	   ⚠ Payload is **1** here and **0** in optic_bosa_tx_enable — same id, opposite sense.
	   ⚠ HARD-IRQ CONTEXT: this is the same optic_fifo_write that optic_alarm already calls
	     from this very handler, so it adds no new locking exposure (lock_audit 6d /
	     irq_context_audit 6e cover it). */
	if (((s.tx_mod_limit   != live->tx_mod_limit)   && (s.tx_mod_limit   == true)) ||
	    ((s.tx_overcurrent != live->tx_overcurrent) && (s.tx_overcurrent == true))) {
		if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED) {
			uint32_t txf_msg = 1;

			(void) optic_fifo_write ( &(p_ctrl->event_worker),
						  &(p_ctrl->fifo_worker),
						  OPTIC_FIFO_TX_FAULT,
						  (void *) &txf_msg,
						  sizeof(txf_msg) );
		}
	}

	live->tx_mod_limit   = s.tx_mod_limit;
	live->tx_overcurrent = s.tx_overcurrent;

	return IRQ_HANDLED;
}

/*@*
   Hardirq handler for the TX_DISABLE pin.
   #FAITHFUL-PORT 7.5.1 optic_isr_tx_disable @0x1a63c (88 B).

   ⚠ `irq` IS NEVER READ — the oracle overwrites $4 with the pin byte at its first instruction
     (0x1a648 `lbu $4,0x779($5)`), so the handler identifies its pin from dev_id, not from the
     IRQ number. dev_id is &optic_ctrl, proven from the registration in optic_irq_tx_disable_init.
   ⚠ EARLY-EXIT POLARITY: 0x1a650 is `beq $4,$2` against 0xFF jumping to the EPILOGUE, so
     pin == 0xFF means DO NOTHING. It still returns IRQ_HANDLED — a shared line is not the
     concern here, but returning IRQ_NONE would change how the kernel accounts for it.
   ⚠ THE LEVEL IS SAMPLED BEFORE THE FIFO WRITE, IN A DELAY SLOT: 0x1a67c
     `sw $2,0x18($sp)` sits in the `jal optic_fifo_write` delay slot, so the buffer a3 points at
     is filled with optic_gpio_get()'s return BEFORE the call runs. Writing the FIFO first and
     the value after would send a stale word.
   ⚠ optic_gpio_get returns a BOOLEAN 0/1, not the raw pin state: it masks the pin to 8 bits in
     its own delay slot and normalises with `sltu $2,$zero,$2`.
   ⬜ NOT BENCH-OBSERVABLE until optic_pin_cfg_set is issued from userland: tx_disable_pin is
     OPTIC_PIN_UNUSED at boot, so this handler is never registered and never runs. Its evidence
     is gate 2dn.
*/
STATIC irqreturn_t optic_isr_tx_disable ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	uint32_t level;

	(void) irq;

	if (p_ctrl->tx_disable_pin == OPTIC_PIN_UNUSED)
		return IRQ_HANDLED;

	level = (uint32_t) optic_gpio_get ( p_ctrl->tx_disable_pin );

	(void) optic_fifo_write ( &(p_ctrl->event_worker),
				  &(p_ctrl->fifo_worker),
				  OPTIC_FIFO_TX_DISABLE,
				  (void *) &level, sizeof(level) );

	return IRQ_HANDLED;
}

/*@*
   Register or free the TX_DISABLE GPIO interrupt.
   #FAITHFUL-PORT 7.5.1 optic_irq_tx_disable_init @0x1aca0 (144 B).

   ⚠⚠ THE ENABLE TEST IS `== 1` EXACTLY, NOT "non-zero": oracle 0x1aca4 `addiu $2,$zero,0x1` then
     0x1acb0 `bne $5,$2` — any other value takes the FREE path. A `if (enable)` port would turn
     e.g. enable==2 from a free into a request. Both call sites pass literal 0 and literal 1, so
     the difference is latent today and would surface the moment a third caller appears.
   ⚠ thread_fn is NULL (0x1acdc `move $6,$zero`) ⇒ PRIMARY-ONLY. All three request_threaded_irq
     sites in the oracle pass NULL, and every optic ISR returns literal 1 (IRQ_HANDLED); none
     returns 2 (IRQ_WAKE_THREAD). Do not add a threaded half.
   ⚠ flags is the bare literal 3 (0x1ace4, in the jal delay slot). `name_source = none` — the
     binary holds only the integer and there is no string or second use to pin its symbolic
     meaning. PORT THE RAW VALUE; do not "correct" it to an IRQF_* combination that looks tidier.
   ⚠ It returns NOTHING meaningful: the failure path is a TAIL CALL to printk and the success
     path leaves request_threaded_irq's 0 in $2. Treat as void; a caller testing its result is
     reading whatever the last call left behind.
*/
void optic_irq_tx_disable_init ( const uint8_t irq, const int enable )
{
	int ret;

	if (enable != 1) {
		free_irq ( irq, &optic_ctrl[0] );
		return;
	}

	ret = request_threaded_irq ( irq, optic_isr_tx_disable, NULL, 3,
				     "gpio_tx_disable", &optic_ctrl[0] );
	if (ret != 0)
		printk ( KERN_ERR "[optic] Failed to request IRQ %d\n", irq );
}

STATIC irqreturn_t optic_isr_gpio_sd ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;

	/*@ #FAITHFUL-999zzzzzzzzzze8: non-zero test on the widened u32 field. */
	if (p_ctrl->config.omu.signal_detect_avail != 0) {
		optic_ll_int_omu_handle ( OPTIC_IRQ_TYPE_GPIO_SD ,
				          p_ctrl->config.omu.signal_detect_port,
				          &(p_ctrl->state.interrupts) );
	}

	return IRQ_HANDLED;
}

void optic_irq_omu_init ( const uint8_t signal_detect_irq )
{
	uint8_t i;

	for (i=0; i<ARRAY_SIZE(optic_irq_tbl_omu); i++) {
		if (optic_irq_tbl_omu[i].irq_hndl == optic_isr_gpio_sd) {
			optic_irq_tbl_omu[i].irq_num = signal_detect_irq;
			break;
		}
	}
}

void optic_enable_irq (uint32_t irq)
{
	enable_irq (irq);
}

void optic_disable_irq (uint32_t irq)
{
	disable_irq (irq);
}

void optic_irq_set ( enum optic_manage_mode mode,
                     enum optic_activation act )
{
	int result = -1;
	uint8_t i, max;
	static enum optic_activation act_old = OPTIC_DISABLE;
	struct optic_irq_table *optic_irq_tbl;

	/* 6.12: request_irq() needs the ICU-mapped Linux virq, not the raw
	 * Falcon hwirq. Map the BOSA PMA hwirqs (pma_rx 57 / pma_tx 56) through
	 * the "lantiq,icu" irqdomain once, overwriting irq_num with the virq.
	 * Same technique as the onu driver onu_irq_mask_set(). */
	{
		static bool pma_mapped;

		if (!pma_mapped) {
			struct device_node *np = of_find_compatible_node(
					NULL, NULL, "lantiq,icu");
			struct irq_domain *dom = np ? irq_find_host(np) : NULL;
			unsigned int v, k;

			for (k = 0; k < ARRAY_SIZE(optic_irq_tbl_bosa); k++) {
				v = dom ? irq_create_mapping(dom,
					optic_irq_tbl_bosa[k].irq_num) : 0;
				if (v)
					optic_irq_tbl_bosa[k].irq_num = v;
			}
			of_node_put(np);
			pma_mapped = true;
		}
	}

	if (act_old == act)
		return;

	switch (mode) {
	case OPTIC_OMU:
		optic_irq_tbl = optic_irq_tbl_omu;
		max = ARRAY_SIZE(optic_irq_tbl_omu);
		break;
	case OPTIC_BOSA:
	case OPTIC_BOSA_2:
		optic_irq_tbl = optic_irq_tbl_bosa;
		max = ARRAY_SIZE(optic_irq_tbl_bosa);
		break;
	default:
		/*@ #FAITHFUL-999zzzzzzzzzzd5: the oracle's optic_irq_set @0x1ad40 (316 B) holds ONE
		   string, `[optic] Failed to request %s IRQ %d', which we already carry. Its
		   undefined-mode arm is a bare return. Ours announced through a RAW printk, i.e.
		   unconditional -- louder than anything 7.5.1 emits, from a case the enum makes
		   unreachable. */
		return;
	}

	if (act == OPTIC_ENABLE) {
		for (i=0; i<max; i++) {
			/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): + IRQF_NOBALANCING — on CPU0 (icu_map), not movable */
			result = request_irq ( optic_irq_tbl[i].irq_num,
					       optic_irq_tbl[i].irq_hndl,
					       optic_irq_tbl[i].irq_flag | IRQF_NOBALANCING,
					       optic_irq_tbl[i].irq_name,
					       &optic_ctrl[0]);

			if (result)
				printk(KERN_ERR DEBUG_PREFIX
					" Failed to request %s IRQ %d\n",
					optic_irq_tbl[i].irq_name,
					optic_irq_tbl[i].irq_num);
		}
	} else {
		for (i=0; i<max; i++)
			free_irq ( optic_irq_tbl[i].irq_num, &optic_ctrl[0] );
	}

	act_old = act;
	return;
}


void optic_udelay ( uint32_t u_sec )
{
	udelay(u_sec);
}

/** Timer Handler

   \param timer Indicates the timer index
*/
/*@ #FAITHFUL-PORT 7.5.1 `optic_timer_handler` @0x1a70c (64 B).  The oracle's handler is a BARE
   3-way demux on the timer id with TAIL CALLS and NO LOCKING AND NO INTERRUPT MASKING of any
   kind:  id 0 -> optic_timer_measure, id 1 -> optic_timer_dcdc_apd_adapt,
   id 2 -> optic_mpd_ota_calibration.  Decoded instruction by instruction; there is no `di`, no
   `mtc0` and no lock primitive in its 16 instructions.

   🔴🔴 THE `local_irq_save`/`local_irq_restore` PAIR IS DELETED, AND IT IS NOT TIDYING — IT IS
   THE BLOCKER FOR THE WHOLE optic_mpd_ota_calibration FAN-IN.  It was unexplained 4.5.0-lineage
   code (no comment, no ticket).  7.5.1 dispatches `optic_mpd_ota_calibration` from THIS handler
   on timer id 2, armed with 1000 ms by `optic_bosa_powerlevel_set` (`optic_timer_start(2,
   0x3e8)` @0xfd58) — and that function holds a mutex across FOUR calibrations whose
   `optic_ll_mpd_*` helpers busy-wait for MINUTES.  Adding the id-2 arm while this pair was
   here would have run a multi-minute, mutex-holding, `udelay`-chained calibration WITH
   INTERRUPTS DISABLED, which is the single combination CLAUDE.md names as forbidden.
   ⇒ The mask had to go BEFORE or WITH that arm, and it goes first so the two changes stay
   separately attributable.

   ⚠ WHY REMOVING IT IS SAFE FOR THE TWO ARMS THAT EXIST TODAY, rather than merely faithful:
   both are already softirq context (a timer callback: a timer_list in TIMER_SOFTIRQ on 3.10, an hrtimer in
   HRTIMER_SOFTIRQ here since #FAITHFUL-DEVIATION(hrtimer slots)), and the oracle runs the SAME two
   functions from the SAME context with interrupts enabled.  Neither touches a data structure
   that this handler was the only masker of — `optic_timer_measure` posts to the worker FIFO,
   which takes its own lock, and `optic_timer_dcdc_apd_adapt` is an 8-byte wrapper in the
   oracle.  Nothing else in our tree relies on this handler running atomically: `local_irq_save`
   appears here and nowhere else in drv_optic_linux.c's timer path.

   ✅ THE id-2 ARM IS NOW PORTED — DEFERRED, NOT DROPPED.  #FAITHFUL-999zzzzzzzzzze2, task #336.
   This paragraph used to read "THE id-2 ARM IS STILL DELIBERATELY ABSENT" and cited two
   reasons; the FIRST had already expired when it was written (999zzzzfc deleted
   optic_mpd_calibrate_level + optic_mpd_codeword_calc and 999zzzzf6 landed the fan-in, so the
   arm was never "one atomic change" — it was one edge), and the SECOND, the softirq hazard, is
   real and is what the mechanism below answers rather than what forbids it.
   🔴 THE HAZARD, RESTATED BECAUSE IT STILL BINDS THE SHAPE OF THE FIX.  A timer callback runs in
   softirq (TIMER_SOFTIRQ on 3.10; HRTIMER_SOFTIRQ for our hrtimer since
   #FAITHFUL-DEVIATION(hrtimer slots)).  optic_mpd_ota_calibration takes the sleepable IFXOS mutex
   access.dac_lock (oracle ctrl+0x108 / ours offsetof 0x304, `./struct_offset.py --path
   optic_control.access.dac_lock') through optic_ll_set_calibration_mode and holds it across all
   four calibrations, and IFXOS_MutexGet in the oracle's own drv_ifxos.ko TAIL-CALLS Linux `down'
   (R_MIPS_26 `down' @ ifxos .text+0x1998, W251 §2.4a).  The same path also reaches
   disable_irq(56) -> synchronize_irq and an optic_udelay ladder bounded in minutes.  Three
   independent softirq illegalities, so 7.5.1 itself sleeps in a timer softirq here.
   ⇒ FINISH_PLAN §0 ROW 7 — the ONE row that MUST differ (a kernel-API divergence).  The
   BEHAVIOUR is ported exactly: id 2 fires 1000 ms after a successful BOSA power-level change and
   runs optic_mpd_ota_calibration(&optic_ctrl[0]) — the oracle's own argument, `&optic_ctrl' via
   HI16/LO16 @0x1a738/@0x1a740, NOT the timer's `.data'.  Only the CONTEXT differs: process
   context on a dedicated ordered workqueue instead of TIMER_SOFTIRQ.  Nothing else about the
   deferral is discretionary — no extra guard, no busy flag, no state check, because W251 §2.5c
   read the oracle's whole 224-byte body and it has none.
   ⭐ AND THE DEFERRAL MOVES US TOWARD THE ORACLE ON A SECOND AXIS: optic_bosa_powerlevel_set
   already ran this same calibration SYNCHRONOUSLY three instructions earlier (@0xfd1c), in
   PROCESS context.  Stock's two runs are therefore in two different contexts; ours are in one.
   ⚠ WHAT IS *NOT* DEFERRED: ids 0 and 1.  Their closures are 4 and 19 nodes with no blocking
   primitive at all (W251 §2.4c), so they are softirq-legal in the oracle AND here.  Do not
   "fix" them onto the workqueue — that would be a divergence with nothing to buy. */
STATIC void optic_ota_recal_work_fn ( struct work_struct *work )
{
	(void) work;

	/*@ #FAITHFUL-999zzzzzzzzzze2 — the oracle's id-2 arm is `j optic_mpd_ota_calibration'
	   with a0 = &optic_ctrl (@0x1a73c).  A TAIL jump from a void handler discards the
	   return, so discarding it here is the faithful reading, not laziness. */
	(void) optic_mpd_ota_calibration ( &optic_ctrl[0] );
}

/*@ #FAITHFUL-DEVIATION(hrtimer slots): an hrtimer callback in HRTIMER_SOFTIRQ — still softirq, interrupts on; it
   never restarts itself, every re-arm goes through optic_timer_start(). */
STATIC enum hrtimer_restart optic_timer_handler(struct hrtimer *t)
{
	struct optic_control *ctrl = &optic_ctrl[0];
	unsigned long timer_no = t - optic_timer;

	if (timer_no == OPTIC_TIMER_ID_MEASURE)
		optic_timer_measure (ctrl);
	if (timer_no == OPTIC_TIMER_ID_APD_ADAPT)
		optic_timer_dcdc_apd_adapt (ctrl);
	/*@ #FAITHFUL-999zzzzzzzzzze2 — oracle arm 2 @0x1a734..0x1a740.  queue_work() is legal from
	   softirq and never sleeps; the NULL test covers an alloc_ordered_workqueue() failure at
	   init, where losing the DEFERRED re-calibration is degradation, not breakage — the
	   SYNCHRONOUS run at optic_bosa_powerlevel_set has already happened. */
	if (timer_no == OPTIC_TIMER_ID_OTA_RECAL && optic_ota_recal_wq != NULL)
		queue_work_on (GPON_ISLAND_CPU, optic_ota_recal_wq, &optic_ota_recal_work);	/* gpon cpu0 island */
	return HRTIMER_NORESTART;
}

/*@ #FAITHFUL-DEVIATION(hrtimer slots) — the EXPIRY 7.5.1's add_timer(jiffies + timeout*250/1000) (optic_timer_start
   @0x1ae84: timeout*250 by shifts, `multu 0x10624dd3' / `mfhi' / `srl 6') got from 3.10, as an absolute
   CLOCK_MONOTONIC time: the tick edge at which jiffies reaches it. q is the oracle's whole-jiffy quantisation (u32
   wrap included); 6.12's high-res tick edges sit on multiples of TICK_NSEC (tick-sched.c tick_init_jiffy_update(),
   last_jiffies_update advances only by TICK_NSEC), so the current jiffy began at now - (now mod TICK_NSEC); q == 0
   is 3.10's `expires == jiffies', filed in the NEXT tick (INFERENCE). Never early, never in the past. Residuals and
   their bounds: mod_onu's onu_timer_expiry(), the same function. */
static __always_inline ktime_t optic_timer_expiry(uint32_t timeout)
{
	uint32_t q = timeout * HZ / 1000;
	u64 now = ktime_get_ns();
	u32 phase;

	div_u64_rem(now, TICK_NSEC, &phase);
	q += (q == 0);			/* 3.10's `expires == jiffies' fires on the next tick */
	return ns_to_ktime(now - phase + (u64)q * TICK_NSEC);
}

/**
   Start optic timer

   \param timer Timer Reference
   \param timeout  Timeout in mseconds.
*/
void optic_timer_start(const uint32_t timer_no, uint32_t timeout)
{
	/*printk("start timer %d" OPTIC_CRLF, timer_no); */
	/*@ #FAITHFUL-DEVIATION(hrtimer slots): the oracle's timer_pending() test (@0x1aea0 `bnez` -> silent return) is
	   hrtimer_is_queued(); the expiry is optic_timer_expiry(). No IRQ exclusion, as in the oracle: no optic hard-IRQ
	   handler reaches this function (measured, W426 §4) and on this UP kernel the one softirq caller, the timer's
	   own callback, cannot interleave with a process-context caller of the same timer. */
	if (READ_ONCE(optic_timers_live) && !hrtimer_is_queued(&optic_timer[timer_no]))
		hrtimer_start(&optic_timer[timer_no], optic_timer_expiry(timeout),
			      HRTIMER_MODE_ABS_PINNED_SOFT);	/* gpon cpu0 island: armed there, fires there */
}

/**
   Stop Timer

   \param timer_no Timer Index
*/
void optic_timer_stop(const uint32_t timer_no)
{
	/*printk("stop timer %d" OPTIC_CRLF, timer_no); */
	/*@ #FAITHFUL-DEVIATION(hrtimer slots): the oracle's tail `j del_timer' (@0x1af00) — dequeue, never wait.
	   hrtimer_try_to_cancel() refuses only while the callback runs, which on this UP kernel only that callback
	   or a hard IRQ on top of it could observe; neither reaches optic_timer_stop (callers: optic_ctrl_reset,
	   optic_context_free, cal_mm_disable, optic_mm_init, goi_init_ctrl — process context; W426 §4). */
	if (READ_ONCE(optic_timers_live))
		(void) hrtimer_try_to_cancel(&optic_timer[timer_no]);
}

int32_t optic_spinlock_init ( optic_lock *id, const char *name )
{
	spin_lock_init(id);
	return 0;
}

int32_t optic_spinlock_delete ( optic_lock *id)
{
	return 0;
}

int32_t optic_spinlock_get ( optic_lock *id, ulong_t *flags )
{
	spin_lock_irqsave ( id, *flags );
	return 0;
}

int32_t optic_spinlock_release ( optic_lock *id, ulong_t flags )
{
	spin_unlock_irqrestore(id, flags);
	return 0;
}

/*@ #FAITHFUL-FIX(999zzzzzzzzzzj4), W400 ONU-21 (optic half): the windows optic_probe claimed, released last in
   optic_exit. request_mem_region keeps the caller's NAME pointer, so after an rmmod /proc/iomem named freed module
   memory, and a re-insmod found every window busy. Nothing reads this while the module is loaded. */
static struct { unsigned long start, size; } optic_region[16];
static unsigned int optic_region_n;

void * optic_probe(const unsigned long addr, const unsigned long size,
		 const char *name)
{
	const unsigned long phys = addr & ~KSEG1;
	struct resource *ioarea;
	void *ptr;

	/*@ #FAITHFUL-999zzzzzzzzzzd1 — 7.5.1 DOES NOT GIVE UP WHEN THE REGION IS
	   ALREADY CLAIMED, and ours did.  optic_probe @0x1b970 (284 B):
	     1b978  lui/ori $17,0x5fffffff      the KSEG1 mask, applied ONCE
	     1b994  and   $17,$4,$17            $17 = addr & ~KSEG1, used EVERYWHERE
	     1b9b4  jal   __request_region      a1 = $17
	     1b9bc  bnez  $2,0x1ba08            success -> ioremap(ioarea->start, len)
	     1b9d0  jal   printk                FAIL -> $LC17, a1 = name, a2 = $17
	     1b9f8  jal   __ioremap             ... AND MAPS IT ANYWAY, a0 = $17, a1 = size
	     1ba40  bnez  $16,0x1ba6c           both paths join here on the mapping
	   ⇒ a request_mem_region collision cost us the WHOLE register window where
	   stock warns once and carries on. */
	ioarea = request_mem_region(phys, size, name);
	if (ioarea == NULL) {
		printk(KERN_ERR DEBUG_PREFIX " Requesting mem reqion failed"
		       " (%s at 0x%08lX), try anyway\n", name, phys);
		ptr = ioremap(phys, size);
	} else {
		ptr = ioremap(ioarea->start, resource_size(ioarea));
	}
	if (ptr == NULL) {
		/*@ 🔴 #FAITHFUL-DEVIATION(probe release) — TWO BUGS FIXED IN ONE LINE, and
		   the second is why this is a deviation rather than a correction.
		   (a) Ours released `addr', UNMASKED, while it had requested
		       `addr & ~KSEG1' — so the release could never match its own request.
		       Using `phys' is a pure fix and matches the oracle's single $17.
		   (b) The oracle reaches __release_region @0x1ba50 on BOTH joins, so on the
		       collision path it releases a range it never acquired. __release_region
		       matches on (start, n): the range is by definition owned by ANOTHER
		       driver there, and 6.12 would either warn "Trying to free nonexistent
		       resource" or, if the extents match exactly, FREE THAT DRIVER'S REGION.
		       We therefore release only what we actually took.
		   ⛔ Do NOT "restore faithfulness" by dropping the guard: in-range behaviour
		   is identical (a successful request always releases), and the only change is
		   that we no longer free a resource belonging to someone else. */
		if (ioarea != NULL)
			release_mem_region(phys, size);
		printk(KERN_ERR DEBUG_PREFIX " Error probing mem reqion (%s)\n", name);
		return NULL;
	}
	if (ioarea != NULL && optic_region_n < ARRAY_SIZE(optic_region)) {
		optic_region[optic_region_n].start = phys;
		optic_region[optic_region_n].size = size;
		optic_region_n++;
	}
	return ptr;
}

/*@ #KERNEL-API(999zzzzzzzzzzl9999) — the ours-only SYS1 window (open-coded ltq_sysctl_ldo1v5_cfg_*, W405 OR-05). 7.5.1
   claims no such region, and on 6.12 clock-controller@f00000 owns it, so a claim can only fail: mapped without one (no
   reservation was ever held), which drops one ours-only "Requesting mem reqion failed" line per boot. */
static void *optic_map_shared(const unsigned long addr, const unsigned long size, const char *name)
{
	void *ptr = ioremap(addr & ~KSEG1, size);

	if (ptr == NULL)
		printk(KERN_ERR DEBUG_PREFIX " Error probing mem reqion (%s)\n", name);
	return ptr;
}

STATIC inline void optic_message_add ( struct sk_buff *skb, char *msg )
{
	char *scratch;
	scratch = skb_put(skb, strlen(msg) + 1);
	sprintf(scratch, msg);
}

#ifdef OPTIC_STATE_HOTPLUG_EVENT
void optic_hotplug_state ( const enum optic_statetype state )
{
	struct sk_buff *skb;
	char buf[128];
	static uint16_t cnt = 0;
	static enum optic_statetype old_state = 0;
	u64 seq;

	skb = alloc_skb(1024, GFP_KERNEL);
	if (skb == NULL)
		return;

	snprintf(buf, 128, "%d@", state);
	optic_message_add(skb, buf);
	optic_message_add(skb, "HOME=/");
	optic_message_add(skb, "PATH=/sbin:/bin:/usr/sbin:/usr/bin");
	optic_message_add(skb, "SUBSYSTEM=gpon");
	optic_message_add(skb, "DEVICENAME=optic");
	snprintf(buf, 128, "STATE=%d", state);
	optic_message_add(skb, buf);
	snprintf(buf, 128, "OLD_STATE=%d", old_state);
	optic_message_add(skb, buf);
	snprintf(buf, 128, "COUNTER=%d", cnt++);
	optic_message_add(skb, buf);
	seq = uevent_next_seqnum();
	snprintf(buf, 128, "SEQNUM=%llu", (unsigned long long)seq);
	optic_message_add(skb, buf);

	NETLINK_CB(skb).dst_group = 1;
	broadcast_uevent(skb, 0, 1, GFP_KERNEL);

	old_state = state;
}
#endif

void optic_hotplug_timestamp ( const uint32_t timestamp )
{
	struct sk_buff *skb;
	char buf[128];
	u64 seq;

	skb = alloc_skb(1024, GFP_KERNEL);
	if (skb == NULL)
		return;

	snprintf(buf, 128, "%u@", timestamp);
	optic_message_add(skb, buf);
	optic_message_add(skb, "HOME=/");
	optic_message_add(skb, "PATH=/sbin:/bin:/usr/sbin:/usr/bin");
	optic_message_add(skb, "SUBSYSTEM=gpon");
	optic_message_add(skb, "DEVICENAME=optic");
	/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§17): oracle $LC24 @0x3678 "DEVPATH=optic", the 6th of its EIGHT skb_put/sprintf
	   pairs (@0x1bb98/0x1bba4). Ours broadcast seven, so a hotplug rule keyed on DEVPATH never saw the
	   OPTIC_FIFO_TIMESTAMP event. */
	optic_message_add(skb, "DEVPATH=optic");
	snprintf(buf, 128, "TIMESTAMP=%u", timestamp);
	optic_message_add(skb, buf);
	seq = uevent_next_seqnum();
	snprintf(buf, 128, "SEQNUM=%llu", (unsigned long long)seq);
	optic_message_add(skb, buf);

	NETLINK_CB(skb).dst_group = 1;
	broadcast_uevent(skb, 0, 1, GFP_KERNEL);
}

int optic_signal_pending(void *sig)
{
	return signal_pending((struct task_struct*)sig);
}


#if (OPTIC_DYING_GASP_SHUTDOWN == ACTIVE)
static int optic_die_notify(struct notifier_block *self, unsigned long cmd,
			void *ptr)
{
	struct die_args *args = (struct die_args *)ptr;
	struct pt_regs *regs = args->regs;
	enum optic_errorcode ret;

	if (regs->cp0_status & ST0_NMI) {
		ret = optic_ll_dcdc_apd_set ( OPTIC_DISABLE );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		printk(KERN_ERR DEBUG_PREFIX " DCDC APD disabled\n");
	}

	/* return NOTIFY_STOP to don't call further notifiers */
	return NOTIFY_DONE;
}

static struct notifier_block optic_die_notifier = {
	.notifier_call = optic_die_notify,
};
#endif


static long optic_reboot_on_island(void *arg)
{
	unsigned long irqflags;

	local_irq_save(irqflags);
	optic_ll_dcdc_core_restore_hw_values();
	local_irq_restore(irqflags);
	return 0;
}

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the reboot notifier runs in the rebooting task, on any CPU; the DCDC restore
   runs on the island (its local_irq_save excludes the driver only there) */
static int optic_reboot_notify(struct notifier_block *self, unsigned long event,
			void *ptr)
{
	gpon_island_call(optic_reboot_on_island, NULL, "optic reboot notifier");
	printk(KERN_ERR DEBUG_PREFIX " DCDC Core: restored HW values\n");
	return NOTIFY_OK;
}

static struct notifier_block optic_reboot_notifier = {
	.notifier_call = optic_reboot_notify,
};

/**
   Initialize the driver module.

   \return
   - 0 on success
   - Error code

   \remarks
   Called by the kernel.
*/
/*@ #FAITHFUL-PORT 7.5.1 optic_register_los_pin_update. The oracle stores the callback at
   ctrl+0x904 and EXPORTS the setter; mod_onu imports it. Until patch 690 we had neither the
   field nor the setter, and #108 recorded it as one of "3 missing optic_* imports" — but the
   real reason it was absent is that its ONLY READER, optic_check_rx_alarm, was unported.
   ⭐ An absent import can mean nothing REACHES the code, not that the API was never mapped. */
void optic_register_los_pin_update ( void (*cb)(uint32_t los) )
{
	optic_ctrl[0].los_pin_update = cb;
}
EXPORT_SYMBOL(optic_register_los_pin_update);

/*@ #FAITHFUL-PORT 7.5.1 optic_register_laser_age_update @0x12da0 (12 B, three instructions:
   `lui $2,HI16 optic_ctrl` / `jr $ra` / `sw $4,0x900($2)` in the delay slot). The sibling of
   optic_register_los_pin_update, one slot lower.
   ⭐ WHY IT IS NOT A HOLLOW WRAPPER — the check that #96 taught this project to make BEFORE
   shipping a registration API: the reader EXISTS and was decoded first. optic_thread_measure
   loads it at .text+0x49c and `jalr`s it, so a registered callback really fires. Registering a
   setter whose reader is unported is the exact shape that cost weeks in #96, and it is why the
   sibling los_pin setter was deliberately withheld until patch 690 landed optic_check_rx_alarm. */
void optic_register_laser_age_update ( void (*cb)(uint32_t *seconds) )
{
	optic_ctrl[0].laser_age_update = cb;
}
EXPORT_SYMBOL(optic_register_laser_age_update);

/*@ #FAITHFUL-PORT(473 sgmii clk callback) 999zzzzzzzzzzl9994 — 7.5.1 optic_sgmii_clk_set_register @0x0 (12 B, three
   instructions: `lui $2,HI16 optic_ctrl` / `jr $ra` / `sw $4,0x908($2)` in the delay slot), EXPORTED (__ksymtab+0xa0).
   The third sibling of the two setters above: instance 0 only, no lock, no validation, NULL unregisters.
   Its reader is ported (optic_thread_measure @0x554-0x568 -> optic_ll_pll_read_dsm @0x1506c, 999zzzzzzzzzzl9995), so this
   is not a hollow wrapper. No module of the shipped set imports it, on stock or here. */
void optic_sgmii_clk_set_register ( void (*cb)(int32_t *word) )
{
	optic_ctrl[0].sgmii_clk_set = cb;
}
EXPORT_SYMBOL(optic_sgmii_clk_set_register);

int __init optic_init ( void )
{
	int result=0, i;
	struct device *dev;

	/*@ #FAITHFUL-DEVIATION(print level info) (W684, DEVIATIONS B44): 7.5.1 prints this banner at KERN_DEFAULT ($LC27 = "\x01" "d%s\n"),
	   the default level — WARNING on 6.12. A version banner is not a warning: KERN_INFO, same text. */
	printk(KERN_INFO "%s" OPTIC_CRLF, &optic_whatversion[4]);
	/*@ #FAITHFUL-DEVIATION(driver build tag) (DEVIATIONS §B, user 2026-10-07): which Peter-Pon build this is — the banner above and
	   OPTIC_VER_STR (the version ioctl) stay 7.5.1.0; a boot log could not tell ours from stock2's without this line. */
	printk(KERN_INFO "Peter-Pon driver " PP_DRIVER_REV " (a port of the 7.5.1.0 driver above)" OPTIC_CRLF);

	/*@ #FAITHFUL-PORT(999zzzzzzzzzza1): the init-time `optic_debug_level = OPTIC_DBG_WRN`
	   that used to sit here is REMOVED. The oracle has no `.rel.init.text` reference to
	   this symbol at all — see the census above the definition. */

	result = optic_table_check ( "common", &optic_function_table[0],
				     ARRAY_SIZE(optic_function_table),
				     OPTIC_MAX);
	result = optic_table_check ( "goi", &goi_function_table[0],
				     ARRAY_SIZE(goi_function_table),
				     OPTIC_GOI_MAX);
	result = optic_table_check ( "fcsi", &fcsi_function_table[0],
				     ARRAY_SIZE(fcsi_function_table),
				     OPTIC_FCSI_MAX);
	result = optic_table_check ( "mm", &mm_function_table[0],
				     ARRAY_SIZE(mm_function_table),
				     OPTIC_MM_MAX);
	result = optic_table_check ( "mpd", &mpd_function_table[0],
				     ARRAY_SIZE(mpd_function_table),
				     OPTIC_MPD_MAX);
	result = optic_table_check ( "bert", &bert_function_table[0],
				     ARRAY_SIZE(bert_function_table),
				     OPTIC_BERT_MAX);
	result = optic_table_check ( "omu", &omu_function_table[0],
				     ARRAY_SIZE(omu_function_table),
				     OPTIC_OMU_MAX);
	result = optic_table_check ( "bosa", &bosa_function_table[0],
				     ARRAY_SIZE(bosa_function_table),
				     OPTIC_BOSA_MAX);
	result = optic_table_check ( "cal", &cal_function_table[0],
				     ARRAY_SIZE(cal_function_table),
				     OPTIC_CAL_MAX);
	result = optic_table_check ( "dcdc_apd", &dcdc_apd_function_table[0],
				     ARRAY_SIZE(dcdc_apd_function_table),
				     OPTIC_DCDC_APD_MAX);

	/*@ #FAITHFUL-PORT(473 RX_LOS claim at the oracle position) — 999zzzzzzzzzzl990, W614 §B.4 (a):
	   7.5.1 claims GPIO 3 HERE, right after the ten table checks and before __register_chrdev
	   (.init.text+0x15c); ours did it after optic_context_init and the pma probe, i.e. after the
	   measure/worker threads could already run optic_check_rx_alarm on an unclaimed pin. */
	/*@ #FAITHFUL-PORT 7.5.1 optic_init @0x14c: optic_gpio_init(3, 1, NULL, "RX_LOS"), i.e.
	   gpio_request(3, "RX_LOS") then gpio_direction_output(3, 1). The label is the oracle's
	   own string ($LC38 = .rodata.str1.4+0x36ec) and its failure path prints
	   "[los]gpio3 request failed" ($LC39).
	   ⚠ MEASURED SAFE BEFORE LANDING, because this is the one change that could have cost the
	   bench: STOCK on this very unit shows `gpio-3 (RX_LOS) in hi` fiber-less — requested,
	   floated, LOS asserted — and the host lane works; the stock baseline capture was taken
	   over that link. The fear that driving RX_LOS would drop lct0 was refuted by measurement,
	   not argued away. Without the request, optic_check_rx_alarm would drive an unclaimed pin. */
	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzz9 / W168): CALL THE HELPER, DO NOT OPEN-CODE A WEAKER
	   COPY OF IT. This was an inline `gpio_request()` + `gpio_direction_output()` pair, and
	   the oracle calls `optic_gpio_init(3, 1, NULL, "RX_LOS")` — relocation
	   `.rel.init.text` offset 0x15c, `R_MIPS_26 optic_gpio_init`, well inside
	   `.init.text`'s 0x428 bytes.
	   ⇒ WHAT THE OPEN-CODED VERSION LACKED IS THE RECOVERY PATH, and it is the whole
	     reason the helper exists: on a failed request `optic_gpio_init` frees the pin if it
	     reads asserted, logs the oracle's own "gpio port %d made free", and RETRIES ONCE.
	     Ours printed and gave up, so a pin left claimed by a previous load stayed claimed
	     and `optic_check_rx_alarm` then drove an unclaimed GPIO. That is the same class as
	     the mod_sfp_i2c finding where GPIO 34 was never freed and a second insmod failed (fixed
	     there in r545; here optic_exit frees pin 3 since 999zzzzzzzzzzj4, W400 OPT-01).
	   ⚠ AND THE ARGUMENT THAT LOOKS LIKE A LEVEL IS NOT ONE (W168 §Q3): `as_output = 1`
	     selects "configure as a driven output", and the helper then drives the pin HIGH
	     unconditionally. `optic_gpio_init` has ZERO `gpio_direction_input` in its span, so
	     it carries NONE of the open-drain inversion that `optic_gpio_set` does — there,
	     value 1 RELEASES to high-Z and value != 1 drives LOW. Do not unify the two.
	   ⚠ The bench safety argument for claiming this pin at all is unchanged and was
	     measured, not argued: STOCK on this unit shows `gpio-3 (RX_LOS) in hi` fiber-less
	     and its host lane works, so requesting it does not drop lct0.
	   ⚠ The rc is DISCARDED deliberately — the oracle's failure path only prints
	     ("[los]gpio3 request failed", $LC39) and does not abort `optic_init`. */
	if (optic_gpio_init ( OPTIC_GPIO_PIN_RX_LOS, 1, NULL, "RX_LOS" )
	    != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("[los]gpio%d request failed", OPTIC_GPIO_PIN_RX_LOS);
	} else {
		/*@ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 — hand the
		   claimed pin to the policy layer. It drives pin 3 LOW right here when the
		   policy is DISABLED (the default), because optic_gpio_init has just driven
		   it HIGH = asserted; when the policy is ENABLED it does NOTHING, so the
		   oracle's own insmod state survives untouched.
		   ⚠ ORDER IS LOAD-BEARING and so is the `else`: the pin must be CLAIMED
		     first. Passing as_output = 0 above is NOT an alternative (W168) — that
		     argument selects "configure as a driven output", not a level, and 0
		     skips gpio_direction_output entirely, leaving the line high-Z, i.e.
		     pulled up, i.e. asserted. Only optic_gpio_set can drive it low. */
		optic_rx_los_host_pin_claimed ();
	}
	major_number = register_chrdev(0, GPON_OPTIC_NAME, &optic_fops);
	if (!major_number) {
		OPTIC_DEBUG_ERR("can't get major number");
		result = -ENODEV;
		goto out;
	}

	optic_class = class_create("gpon-optic");
	if (IS_ERR(optic_class)) {
		result = PTR_ERR(optic_class);
		OPTIC_DEBUG_ERR("can't get major number");
		goto out_unreg_chrdev;
	}

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		dev = device_create ( optic_class, NULL,
				      MKDEV(major_number, i),
				      NULL, "optic%d", i);
		if (IS_ERR(dev)) {
			/*@ #FAITHFUL-FIX(optic init unwind) — DEVIATIONS §C (W1436 part DF item 4, found by the outside review).
			   7.5.1 (.init.text 0x224 → 0x3e8) destroys the class, unregisters the chrdev and returns $18 — which on
			   this path still holds optic_gpio_init's result, i.e. 0 when pin 3 was claimed: the module stays loaded
			   with no device, no context and no timers, pin 3 held, and its exit later destroys a freed class. Ours
			   returned 0 the same way (the last optic_table_check's result). Now: the error, the nodes already made
			   removed, and pin 3 released (at `out', on every failure exit). */
			result = PTR_ERR(dev);
			while (i-- > 0)
				device_destroy ( optic_class, MKDEV(major_number, i) );
			goto out_unreg_class;
		}
	}

	memset(optic_ctrl, 0x00, sizeof(optic_ctrl));

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	optic_proc_install();
#endif

	/*@ #FAITHFUL-999zzzzzzzzzze2 — the loop now runs THREE times, which is the oracle's own
	   count (`addiu $18,$zero,0x3' at .init.text+0x260); it ran twice before because
	   OPTIC_TIMER_GLOBAL_MAX was 2 and timer id 2 was unported.  The work item is set up
	   BEFORE the timers so no callback can find it uninitialised. */
	INIT_WORK(&optic_ota_recal_work, optic_ota_recal_work_fn);
	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): a per-CPU (bound) queue with max_active 1, always queued on CPU0 — an
	   ordered queue is UNBOUND, and its work could run on CPU1; one item at a time on one CPU keeps it ordered */
	optic_ota_recal_wq = alloc_workqueue("optic_ota_recal", 0, 1);
	if (optic_ota_recal_wq == NULL)
		OPTIC_DEBUG_ERR("can't create the OTA re-calibration workqueue");

	/*@ #FAITHFUL-DEVIATION(hrtimer slots): the oracle's init_timer_key x3 (.init.text loop, `addiu $18,$zero,0x3'
	   @0x260) become ABSOLUTE, softirq-expiry hrtimers (see optic_timer[]). */
	for (i = 0; i < OPTIC_TIMER_GLOBAL_MAX; i++) {
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6,15,0))
		hrtimer_setup(&optic_timer[i], optic_timer_handler, CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
#else
		hrtimer_init(&optic_timer[i], CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
		optic_timer[i].function = optic_timer_handler;
#endif
	}
	WRITE_ONCE(optic_timers_live, true);

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		if (optic_context_init(&optic_ctrl[i], i) != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("can't init context %d", i);
			continue;
		}
	}
	pma = optic_probe(OPTIC_PMA_BASE, OPTIC_PMA_SIZE, "optic|pma");

	if (!pma)
		result = -ENODEV;
	dcdc_core = (struct optic_reg_dcdc *) optic_probe (OPTIC_DCDC_CORE_BASE,
		OPTIC_DCDC_CORE_SIZE, "optic|dcdc_core");
	/*@ 999zzzzzzzzzzl990, W614 §B.4 (b): no `optic|dcdc_ddr' probe — 7.5.1 never maps the DDR
	   DC-DC window (its `dcdc_ddr' object has zero relocations) and nothing in ours reads it. */
	dcdc_apd = (struct optic_reg_dcdc *)optic_probe (OPTIC_DCDC_APD_BASE,
		OPTIC_DCDC_APD_SIZE, "optic|dcdc_apd");
	fcsic = (struct optic_reg_fcsic *)optic_probe (OPTIC_FCSIC_BASE,
		OPTIC_FCSIC_SIZE, "optic|fcsic");
	gtc_pma = (struct optic_reg_gtc_pma *)optic_probe (OPTIC_GTC_PMA_BASE,
		OPTIC_GTC_PMA_SIZE, "optic|gtc_pma");
	pma_intrx = (struct optic_reg_pma_intrx *) optic_probe (OPTIC_PMA_INTRX_BASE,
		OPTIC_PMA_INTRX_SIZE, "optic|pma_intrx");
	pma_inttx =(struct optic_reg_pma_inttx *) optic_probe (OPTIC_PMA_INTTX_BASE,
		OPTIC_PMA_INTTX_SIZE, "optic|pma_inttx");
	status = (struct optic_reg_status *)OPTIC_STATUS_BASE;
	/*@ ⚠ THE `status` LINES BELOW STAY. They are a DIFFERENT register block and out of scope:
	   #108 removes only the octrlg half of this disabled pair, surgically, so the diff cannot
	   be misread as also deciding anything about OPTIC_STATUS_BASE (which #243 owns). */
	/*
	status = (struct optic_reg_status *)optic_probe (OPTIC_STATUS_BASE,
		OPTIC_STATUS_SIZE, "optic|status");
	*/
	sys1 = (struct optic_reg_sys1 *)optic_map_shared (OPTIC_SYS1_BASE,
		OPTIC_SYS1_SIZE, "optic|sys1");	/*@ #KERNEL-API(999zzzzzzzzzzl9999): mapped, not claimed */
	sys_gpon = (struct optic_reg_sys_gpon *) optic_probe (OPTIC_SYS_GPON_BASE,
		OPTIC_SYS_GPON_SIZE, "optic|sys_gpon");
	gtc = (struct optic_reg_gtc *)OPTIC_GTC_BASE;
#ifdef INCLUDE_CLI_SUPPORT
	optic_cli_init();
#endif
#ifdef EVENT_LOGGER_DEBUG
	EL_REG_Register ("optic", 1, 0, NULL);
#endif

	register_die_notifier(&optic_die_notifier);
	register_reboot_notifier(&optic_reboot_notifier);

	return 0;

out_unreg_class:
	class_destroy ( optic_class );
out_unreg_chrdev:
	unregister_chrdev(major_number, GPON_OPTIC_NAME);
out:
	/*@ #FAITHFUL-FIX(optic init unwind): a failed load gives pin 3 back (a no-op when it was not claimed); 7.5.1 keeps it */
	optic_rx_los_host_pin_release ();

	return result;
}

/**
   Clean up the module if unloaded.

   \remarks
   Called by the kernel.
*/
void __exit optic_exit ( void )
{
	int i;
#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	char buf[64];
#endif

	unregister_reboot_notifier(&optic_reboot_notifier);
	unregister_die_notifier (&optic_die_notifier);

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		device_destroy (optic_class, MKDEV(major_number, i));
	}
	unregister_chrdev (major_number, GPON_OPTIC_NAME);
	class_destroy (optic_class);

	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj4), W400 OPT-02: the timers are SHUT DOWN, not the oracle's plain del_timer.
	   The worker and measure threads stay alive until optic_context_free below and CAN re-arm a timer
	   (optic_timer_measure re-arms timer 0; a queued STATE_CHANGE runs goi_init_ctrl).
	   999zzzzzzzzzzj4 used timer_shutdown_sync; since #FAITHFUL-DEVIATION(hrtimer slots) (W426) — an hrtimer
	   has no shut-down state — optic_timers_live is cleared FIRST, so every later optic_timer_start is a
	   no-op whoever calls it, and hrtimer_cancel then dequeues each timer and waits for a running callback.
	   None survives the module, and timer 2 can no longer queue OTA work after the drain below. */
	WRITE_ONCE(optic_timers_live, false);
	for (i = 0; i < OPTIC_TIMER_GLOBAL_MAX; i++) {
		hrtimer_cancel (&optic_timer[i]);
	}

	/*@ #FAITHFUL-999zzzzzzzzzze2 — A KERNEL-API NECESSITY OF THE DEFERRAL, STATED AS SUCH.
	   The oracle has nothing to cancel because it has no work item; we do, and a work item
	   whose function lives in module text MUST NOT outlive the module.  Ordering: the
	   timer loop above first (no new kicks — since 999zzzzzzzzzzj4 not even from a thread that
	   re-arms, because the timers are shut down), then the drain.
	   ⚠ The oracle's optic_timer_stop and its three .exit.text calls are plain `del_timer'
	   (W251 §2.5e); optic_timer_stop keeps that (hrtimer_try_to_cancel). Only this exit loop shuts the
	   timers down (W400 OPT-02; the live flag + hrtimer_cancel since
	   #FAITHFUL-DEVIATION(hrtimer slots)), which also makes the SMP concern this note used to record moot.
	   ⛔ AND NOT IN optic_timer_stop: cancel_work_sync() SLEEPS, and optic_timer_stop is
	   called from optic_ctrl_reset / optic_context_free / cal_mm_disable / optic_mm_init /
	   goi_init_ctrl for ids 0 and 1 only.  Putting a sleeper there would invent a hazard
	   the oracle does not have, and the oracle cancels id 2 nowhere but here. */
	cancel_work_sync (&optic_ota_recal_work);
	if (optic_ota_recal_wq != NULL) {
		destroy_workqueue (optic_ota_recal_wq);
		optic_ota_recal_wq = NULL;
	}

#ifdef INCLUDE_CLI_SUPPORT
	optic_cli_shutdown();
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	for(i=0;i<sizeof(proc_entries)/sizeof(proc_entries[0]);i++) {
		sprintf(buf, "driver/" GPON_OPTIC_NAME "/%s",
			proc_entries[i].name);
		remove_proc_entry (buf, 0);
	}
	remove_proc_entry ("driver/" GPON_OPTIC_NAME, 0);
#endif

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		optic_context_free ( &optic_ctrl[i] );
	}

	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj4): after the threads are gone — the measure thread drives pin 3. */
	optic_rx_los_host_pin_release ();
	while (optic_region_n) {
		optic_region_n--;
		release_mem_region(optic_region[optic_region_n].start, optic_region[optic_region_n].size);
	}

	OPTIC_DEBUG_MSG("cleanup successful");
}

EXPORT_SYMBOL(optic_register_read);
EXPORT_SYMBOL(optic_register_write);
/* 7.5.1 parity (992): the oracle exports both and calls NEITHER in-module — the single
   relocation on each is its own __ksymtab entry.  Consumer = mod_sfp_i2c (#6). */
EXPORT_SYMBOL(optic_rx_enable);
EXPORT_SYMBOL(optic_rx_status_get);
/* 999g: the TX twin. The oracle exports it with a LOCAL ELF binding (EXPORT_SYMBOL
   on a `static`), which is legal but not expressible here — a non-static definition
   plus EXPORT_SYMBOL is the same observable ABI. Consumer is mod_onu. */ /*@ #108 */
EXPORT_SYMBOL(optic_tx_status_get);
/*@ #FAITHFUL-PORT(473 export set) 999zzzzzzzzzzl9996: EXPORT_SYMBOL(optic_isr_register) removed -- 7.5.1 exports no
   such name (its __ksymtab_strings has 23 names, this is not one; W611/W617) and nothing we build imports it. */
EXPORT_SYMBOL(optic_ll_tx_fifo_set);
EXPORT_SYMBOL(optic_ll_tx_fifo_get);
EXPORT_SYMBOL(optic_ll_tx_laserdelay_set);
EXPORT_SYMBOL(optic_ll_tx_laserdelay_get);
/*@ 7.5.1 parity: mod_onu's gtc_delay_adjust() needs the GTC_PMA DRC DSDLY field
   (oracle mod_optic.ko @0x19760). Sixth of the oracle's 16 mod_onu<-mod_optic
   imports; see task #108. */
EXPORT_SYMBOL(optic_ll_gtc_dsdly_get);
/*@ 7.5.1 parity: the NTR / DLL clock-control quartet. mod_onu's TOD/NTR/SyncE paths
   (gpe_ntr_pin_cfg_set, gpe_tod_pin_cfg_set, lan_synce_cfg_set) call these across
   the module boundary; the oracle has ZERO intra-mod_optic callers for any of them.
   Imports 7-10 of the oracle's 16; see task #108 and PORT_SPEC_68_TOD_SYNCE.md §6. */
EXPORT_SYMBOL(optic_ntr_enable);
EXPORT_SYMBOL(optic_ntr8k_enable);
EXPORT_SYMBOL(optic_ntr_freq_set);
EXPORT_SYMBOL(optic_dll_enable);
EXPORT_SYMBOL(optic_powerlevel_set);
EXPORT_SYMBOL(optic_powerlevel_get);
EXPORT_SYMBOL(goi_lts_trigger);
EXPORT_SYMBOL(optic_tx_enable);
EXPORT_SYMBOL(optic_rx_pma_rx_data_reset);	/* OD2: cross-module callee of mod_onu's onu_gtc_ds_handle */ /*@ D7 */

MODULE_AUTHOR("lantiq.com");
MODULE_DESCRIPTION("GPON optic driver - www.lantiq.com");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_VERSION(OPTIC_VER_STR);
MODULE_INFO(peterpon, PP_DRIVER_REV);	/*@ #FAITHFUL-DEVIATION(driver build tag) */


/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): init and exit run on GPON_ISLAND_CPU (CPU0's kworker unless the loader already
   lives there) — they arm the IRQs, threads and timers whose CPU the island fixes */
static long __init optic_init_on_island(void *arg)
{
	return optic_init();
}

static int __init optic_init_island(void)
{
	return (int)gpon_island_call(optic_init_on_island, NULL, "mod_optic init");
}

static long __exit optic_exit_on_island(void *arg)
{
	optic_exit();
	return 0;
}

static void __exit optic_exit_island(void)
{
	gpon_island_call(optic_exit_on_island, NULL, "mod_optic exit");
}

module_init(optic_init_island);
module_exit(optic_exit_island);

#endif /* LINUX */

/*! @} */

/*! @} */
