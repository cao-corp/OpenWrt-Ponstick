/*@
 * falcon/sysctrl.h — SoC clock/reset control for the 4.5.0 FALC ON GPON drivers
 * on mainline Linux 6.12.
 *
 * The vendor drivers gate SoC blocks via sys_{gpe,gpon,eth,1}_hw_*() helpers.
 * These are now REAL: they call the EXPORT_SYMBOL'd ltq_sysctl_* helpers added to
 * arch/mips/lantiq/falcon/sysctrl.c by kernel patch 900-falcon-gpon-ext-sysctrl,
 * which wrap mainline's static sysctl_activate/deactivate/clken/clkdis/reboot.
 * (Ported from the Lantiq UGW ext-sysctrl source; needs hardware validation.)
 *
 * Mask args (SYS_GPE_ACT_*, SYS_ETH_ACT_*, ...) come from the drivers' own headers.
 * sys_gpe_hw_is_activated is the vendor kernel's ltq_sysctl_sys_gpe_hw_is_activated (kernel patch 923): the unit must
 * be CLOCKED and ACTIVATED. The ACTS / CLKS bits alone (sys_dump, sys_eth_mdio_is_active) are asked of
 * ltq_sysctl_is_activated / ltq_sysctl_is_clocked directly, as 7.5.1 does.
 */
#ifndef _falcon_sysctrl_compat_h
#define _falcon_sysctrl_compat_h
#include <linux/types.h>
#include <asm/mach-lantiq/falcon/lantiq_soc.h>   /* SYSCTL_SYS1 / SYSETH / SYSGPE */


static inline void sys1_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYS1, mask); }
static inline void sys1_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYS1, mask); }
static inline void sys1_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYS1, mask); }
static inline void sys1_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYS1, mask); }
static inline void sys1_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYS1, mask); }
static inline int  sys1_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYS1, mask); }
static inline void sys_eth_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSETH, mask); }
static inline void sys_eth_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSETH, mask); }
static inline void sys_gpe_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSGPE, mask); }
static inline void sys_gpe_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSGPE, mask); }
/*@ #FAITHFUL-PORT(1409 gpe clocked and activated) — W1409: 7.5.1 calls ltq_sysctl_sys_gpe_hw_is_activated(mask) at every
   one of its 25 GPE guard sites; until W1409 ours asked ltq_sysctl_is_activated(SYSCTL_SYSGPE, mask), the ACTS half alone. */
static inline int  sys_gpe_hw_is_activated(unsigned int mask) { return ltq_sysctl_sys_gpe_hw_is_activated(mask); }
static inline void sys_gpon_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSGPE, mask); }
static inline int  sys_gpon_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYSGPE, mask); }

/* GPON block IRQ numbers — icu virqs from the live 3.10 device /proc/interrupts.
 * TODO: on mainline 6.12 the icu uses a dynamic (linear) irq_domain, so these
 * fixed numbers will NOT reliably map — the driver must resolve IRQs via the icu
 * DT domain (irq_of_parse_and_map). Placeholder to compile; fix with hardware. */ /*@ F1 */
#ifndef FALCON_IRQ_GTC_DS
#define FALCON_IRQ_GTC_DS        101
#define FALCON_IRQ_GTC_US        102
#define FALCON_IRQ_IQM           82   /*@ #FAITHFUL-AUDIT D: oracle onu_irq_tbl @.data+0x7b0 entry3 hwirq=0x52=82 (was 85 "TODO verify" GUESS) */
#define FALCON_IRQ_TMU           84
#define FALCON_IRQ_CONFIG_BREAK  91   /*@ #FAITHFUL-AUDIT D: oracle entry5 hwirq=0x5b=91 (was 92 — 92 is a SEPARATE irq, the SCE-istat/PSM handler, see FALCON_IRQ_SCE below) */
#define FALCON_IRQ_TOD           54   /*@ #FAITHFUL-AUDIT D: oracle entry6 hwirq=0x36=54 (was 87 "TODO verify" GUESS) */
#define FALCON_IRQ_SCE           92   /*@ #FAITHFUL-AUDIT D: oracle entry8 hwirq=0x5c=92 (sce_istat_get -> psm_event_set); our table was MISSING this entry */
#define FALCON_IRQ_LINK1         86
#define FALCON_IRQ_FSQM          83   /* oracle init_module li a0,83  */
#define FALCON_IRQ_FSQM_ERR      147  /* oracle init_module li a0,147 */
#define FALCON_IRQ_PRE_WDT       65   /* oracle init_module li a0,65 (pre_wdt) */
#endif
#endif /* _falcon_sysctrl_compat_h */
