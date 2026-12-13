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
 * sys_eth_hw_is_activated is intentionally omitted — onu defines it in drv_onu_ll_sys.c.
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
static inline int  sys_gpe_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_activate(unsigned int mask) { ltq_sysctl_activate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_activate_or_reboot(unsigned int mask) { ltq_sysctl_reboot(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_deactivate(unsigned int mask) { ltq_sysctl_deactivate(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_clk_enable(unsigned int mask) { ltq_sysctl_clken(SYSCTL_SYSGPE, mask); }
static inline void sys_gpon_hw_clk_disable(unsigned int mask) { ltq_sysctl_clkdis(SYSCTL_SYSGPE, mask); }
static inline int  sys_gpon_hw_is_activated(unsigned int mask) { return ltq_sysctl_is_activated(SYSCTL_SYSGPE, mask); }

/*@ GPON block IRQ numbers — icu virqs from the live 3.10 device /proc/interrupts.
 * UNUSED in mod_optic: no file here references any of them (grep); mod_optic's own lines
 * are FALCON_IRQ_PMA_* (drv_optic_ll_int.h), mapped with irq_create_mapping() in drv_optic_linux.c.
 * Fixed 3.10 numbers would not map on 6.12's dynamic icu domain, so do not start using these
 * (KNOWN, DRIVER_DEBT_LEDGER; W405 C11). */
#ifndef FALCON_IRQ_GTC_DS
#define FALCON_IRQ_GTC_DS        101
#define FALCON_IRQ_GTC_US        102
#define FALCON_IRQ_IQM           85   /* TODO verify */
#define FALCON_IRQ_TMU           84
#define FALCON_IRQ_CONFIG_BREAK  92
#define FALCON_IRQ_TOD           87   /* TODO verify */
#define FALCON_IRQ_LINK1         86
#endif
#endif /* _falcon_sysctrl_compat_h */
