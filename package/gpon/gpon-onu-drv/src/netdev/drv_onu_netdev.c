/*
 *  ONU ethernet driver
 *
 *  Copyright (C) 2010 Ralph Hempel <ralph.hempel@lantiq.com>
 *
 *  This program is free software; you can redistribute it and/or modify it
 *  under the terms of the GNU General Public License version 2  as published
 *  by the Free Software Foundation.
 *
 */

#if defined(LINUX) && !defined(ONU_SIMULATION)

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/ioport.h>
#include <linux/spinlock.h>
#include <linux/platform_device.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/version.h>

#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>	/*@ #FAITHFUL-PORT(999zzzzj2): ARPHRD_VOID, see onu_netdev_probe */
#include <linux/ethtool.h>	/*@ #FAITHFUL-999zzzzl9: struct ethtool_ops, ethtool_op_get_link,
				   struct kernel_ethtool_ts_info; NOT pulled in by netdevice.h
				   in 6.12 (checked: 0 hits for the include there). */

/*@ #FAITHFUL-PORT(999zzzza8): the oracle's TX static compares skb->len against the
   literal 0x40 (`sltiu $3, $2, 0x40` @0x1ac) and pads up to it. 64 = ETH_ZLEN (60)
   + ETH_FCS_LEN (4). Named rather than open-coded so the runt test and the pad
   arithmetic cannot drift apart. */
#define ONU_NETDEV_MIN_TX_FRAME 64
#include <linux/skbuff.h>
#include <linux/workqueue.h>
#include <gpon_island.h>	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the GPON drivers' CPU on SMP (TASKS #535, W707) */

#include "drv_onu_netdev.h"
#include "drv_onu_debug.h"
#include "drv_onu_types.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_lan_api_intern.h"
#include "drv_onu_resource.h"
#include "drv_onu_resource_gpe.h"

/*@ #FAITHFUL-PORT(441): no `onu_netdev_device` here any more — mod_onu's lan_netdev_os_init (`onu lannoi`) adds the
   platform device this driver binds to, as the oracle's does (@0x4db58/@0x4dc3c). */
static struct net_device *onu_netdev_devs[ONU_NET_MAX_NETDEV_PORT];
static DEFINE_SPINLOCK(tx_lock);

/*@ noipa (#535, gpon cpu0 island): called now from their *_island wrappers (and the CPU0 work items); each stays a function
   of its own, its body unchanged, for the oracle pairing (small_ko_account …) */
STATIC __attribute__((__noipa__)) int onu_netdev_if_open(struct net_device *dev);
STATIC __attribute__((__noipa__)) int onu_netdev_if_stop(struct net_device *dev);
STATIC __attribute__((__noipa__)) int onu_netdev_if_hard_start_xmit(struct sk_buff *skb,
					 struct net_device *dev);
STATIC __attribute__((__noipa__)) void onu_netdev_if_change_rx_flags(struct net_device *dev, int change);
STATIC int onu_netdev_if_do_ioctl(struct net_device *dev, struct ifreq *rq,
				  int cmd);
STATIC __attribute__((__noipa__)) int onu_netdev_if_set_mac_address(struct net_device *dev, void *p);

#  if (LINUX_VERSION_CODE >= KERNEL_VERSION(2,6,30))

#  if (LINUX_VERSION_CODE >= KERNEL_VERSION(5,15,0))
/*@ #FAITHFUL-PORT(473 netdev ioctl routing) — 999zzzzzzzzz88991, W613 §B N7. 7.5.1's ndo_do_ioctl (onu_netdev_ioctl
   .text+0x0ec) answers -ENODEV (`addiu $2,$zero,-0x13' @0x150) to EVERY command once `dev->phydev' is NULL (@0xec/0xf0),
   and on 3.10 it received SIOCDEVPRIVATE..+15, the six SIOCBOND* and SIOCWANDEV too. 6.12 (net/core/dev_ioctl.c
   dev_siocdevprivate / dev_siocbond / dev_siocwandev) sends those to three dedicated hooks and returns -EOPNOTSUPP when a
   hook is NULL, so without these stock's -ENODEV became -EOPNOTSUPP. Same answer as onu_netdev_if_do_ioctl below, for the
   same reason (no PHY on this board, DEVIATIONS §E). */
STATIC int onu_netdev_if_siocdevprivate(struct net_device *dev, struct ifreq *rq,
					void __user *data, int cmd)
{
	return -ENODEV;
}

STATIC int onu_netdev_if_siocbond(struct net_device *dev, struct ifreq *rq, int cmd)
{
	return -ENODEV;
}

STATIC int onu_netdev_if_siocwandev(struct net_device *dev, struct if_settings *ifs)
{
	return -ENODEV;
}
#  endif

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island) — DEVIATIONS §F, TASKS #535, W707. The stack calls these on any CPU; mod_onu's
   code they reach runs only on GPON_ISLAND_CPU. open/stop/set_mac (rtnl, process context, no user memory) run there
   through gpon_island_call; change_rx_flags (atomic: netif_addr_lock_bh) and start_xmit (BH off) cannot wait, so off CPU0
   they hand off to a work item on CPU0 — the frames in order, the promiscuous state as it is when the work runs. The
   ioctl hooks and the ethtool ops touch no driver state (they answer -ENODEV / -EOPNOTSUPP / strings). UP: the plain calls. */
#define ONU_NETDEV_ISLAND_TXQ_MAX	256	/* frames waiting for CPU0 before the stack is told to stop */

STATIC int onu_netdev_if_hard_start_xmit(struct sk_buff *skb, struct net_device *dev);

static void onu_netdev_island_tx(struct work_struct *w)
{
	struct onu_netdev_if_priv *priv = container_of(w, struct onu_netdev_if_priv, island_tx_work);
	struct sk_buff *skb;

	local_bh_disable();		/* the stack's own xmit context: BH off */
	while ((skb = skb_dequeue(&priv->island_txq)) != NULL)
		(void)onu_netdev_if_hard_start_xmit(skb, priv->dev);
	local_bh_enable();
	smp_mb();
	/* a port going down (__LINK_STATE_START already clear) is never woken: its stop leaves the queue stopped */
	if (netif_running(priv->dev) && netif_queue_stopped(priv->dev) &&
	    skb_queue_len(&priv->island_txq) < ONU_NETDEV_ISLAND_TXQ_MAX)
		netif_wake_queue(priv->dev);
}

STATIC netdev_tx_t onu_netdev_if_xmit_island(struct sk_buff *skb, struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	/* on CPU0 with nothing waiting: the plain call. Otherwise behind the frames already queued (order kept: the stack
	   serialises start_xmit calls on this queue, and CPU0's work drains with BH off, so a CPU0 call cannot overtake) */
	if (gpon_island_here() && skb_queue_empty(&priv->island_txq))
		return onu_netdev_if_hard_start_xmit(skb, dev);
	skb_queue_tail(&priv->island_txq, skb);
	if (skb_queue_len(&priv->island_txq) >= ONU_NETDEV_ISLAND_TXQ_MAX) {
		netif_stop_queue(dev);
		smp_mb();
		if (skb_queue_len(&priv->island_txq) < ONU_NETDEV_ISLAND_TXQ_MAX)
			netif_wake_queue(dev);
	}
	queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &priv->island_tx_work);
	return NETDEV_TX_OK;
}

STATIC void onu_netdev_if_change_rx_flags(struct net_device *dev, int change);

static void onu_netdev_island_promisc(struct work_struct *w)
{
	struct onu_netdev_if_priv *priv = container_of(w, struct onu_netdev_if_priv, island_promisc_work);

	onu_netdev_if_change_rx_flags(priv->dev, IFF_PROMISC);	/* applies dev->flags as they are now */
}

STATIC void onu_netdev_if_change_rx_flags_island(struct net_device *dev, int change)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	if (gpon_island_here())
		onu_netdev_if_change_rx_flags(dev, change);
	else if (change & IFF_PROMISC)
		queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &priv->island_promisc_work);
}

static long onu_netdev_open_on_island(void *dev)
{
	return onu_netdev_if_open(dev);
}

STATIC int onu_netdev_if_open_island(struct net_device *dev)
{
	return (int)gpon_island_call(onu_netdev_open_on_island, dev, "onu_netdev open");
}

static long onu_netdev_stop_on_island(void *dev)
{
	return onu_netdev_if_stop(dev);
}

STATIC int onu_netdev_if_stop_island(struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	/*@ ORDER (W1436 part DF item 2): the CPU0 work first, the port's stop after it. __dev_close_many has cleared
	   __LINK_STATE_START and dev_deactivate_many has waited out every start_xmit before ndo_stop runs, so nothing queues
	   a frame any more: what already waits for CPU0 is SENT while the port is still up, and only then is the port
	   stopped. Stopping first (as until r686) let the pending work write frames to a port whose receive was off and
	   whose callbacks were cleared, and wake the queue the stop had just stopped. */
	flush_work(&priv->island_tx_work);
	flush_work(&priv->island_promisc_work);
	skb_queue_purge(&priv->island_txq);
	return (int)gpon_island_call(onu_netdev_stop_on_island, dev, "onu_netdev stop");
}

struct onu_netdev_island_mac { struct net_device *dev; void *p; };

static long onu_netdev_mac_on_island(void *arg)
{
	struct onu_netdev_island_mac *a = arg;

	return onu_netdev_if_set_mac_address(a->dev, a->p);
}

STATIC int onu_netdev_if_set_mac_address_island(struct net_device *dev, void *p)
{
	struct onu_netdev_island_mac a = { dev, p };

	return (int)gpon_island_call(onu_netdev_mac_on_island, &a, "onu_netdev set_mac");
}

static const struct net_device_ops onu_netdev_ops = {
	.ndo_open = onu_netdev_if_open_island,
	.ndo_stop = onu_netdev_if_stop_island,
	.ndo_start_xmit = onu_netdev_if_xmit_island,
	/*@ #FAITHFUL 999zzzq: 7.5.1 implements ndo_change_rx_flags and leaves ndo_set_rx_mode
	   NULL. Proven from mod_onu_netdev.ko's relocations, not from signatures: the
	   net_device_ops base is .rodata+0xcc (the named OBJECT onu_ethtool_ops at .rodata+0x14
	   is 184 B and ends exactly there, and .text+0x408/0x40c stores .rodata+0xcc into
	   net_device+0xe8), base+0x18 relocates to .text+0x658, and base+0x1c has NO relocation
	   at all. We had the opposite: an empty-bodied handler in the slot the oracle leaves
	   NULL, which is the decoy that hid the gap for months. */
	.ndo_change_rx_flags = onu_netdev_if_change_rx_flags_island,
	.ndo_eth_ioctl = onu_netdev_if_do_ioctl,
#  if (LINUX_VERSION_CODE >= KERNEL_VERSION(5,15,0))
	/*@ #FAITHFUL-PORT(473 netdev ioctl routing): the commands 3.10 delivered to ndo_do_ioctl, see above */
	.ndo_siocdevprivate = onu_netdev_if_siocdevprivate,
	.ndo_siocbond = onu_netdev_if_siocbond,
	.ndo_siocwandev = onu_netdev_if_siocwandev,
#  endif
	/*@ #FAITHFUL-999zzzzn1: NO .ndo_tx_timeout.  The oracle's net_device_ops base is
	   .rodata+0xcc, so ndo_tx_timeout (3.10 offset +0x38) would be .rodata+0x104 --
	   and `readelf -rW mod_onu_netdev.ko` has NO relocation anywhere in .rodata
	   0xf8..0x11f, i.e. the slot is a literal NULL, like every slot from +0x2c to
	   +0x9c (W162 SS3.2 tiles the same 24 zero words).  Method for this absence claim:
	   the whole .rel.rodata is 20 entries and every one is accounted for -- 3 ethtool
	   slots, 6 netdev_ops slots (+0x08/+0x0c/+0x10/+0x18/+0x20/+0x28), 2 cb_ops slots
	   and 8 port-name strings.
	   OURS populated it, and on 6.12 that is not cosmetic: __netdev_watchdog_up()
	   (net/sched/sch_generic.c) arms dev->watchdog_timer if and only if
	   `dev->netdev_ops->ndo_tx_timeout` is non-NULL, defaulting watchdog_timeo to 5*HZ
	   when unset -- which ours never sets.  So we ran a per-netdev 5 s watchdog, plus a
	   dev_watchdog() -> tx_errors++/netif_tx_wake_queue path, that stock never arms at
	   all.  The handler itself was an empty SW_DBG no-op (our .text+0x28: `jr $ra; nop`),
	   which is exactly why the divergence was invisible: the cost was the TIMER, not the
	   body.  Handler and forward declaration removed with the slot -- STATIC is `static'
	   in a debug build (drv_onu_debug.h:97) and an orphaned static would warn. */
	.ndo_set_mac_address = onu_netdev_if_set_mac_address_island
};

/*@ #FAITHFUL-999zzzzl9 (W267, task #355): mod_onu_netdev.ko REGISTERS AN ethtool_ops AND WE HAD
   NONE.  The table is the named LOCAL OBJECT `onu_ethtool_ops' at .rodata+0x14, size 184 =
   0xb8 = a 3.10 `struct ethtool_ops' exactly (`readelf -sW'), and `readelf -rW' gives its four
   populated slots as R_MIPS_32 relocations at .rodata section offsets 0x1c, 0x38, 0x3c, 0xb8
   — i.e. onu_ethtool_ops + 0x08, +0x24, +0x28, +0xa4:
       +0x08 get_drvinfo -> .text+0x44   (in-place addend 0x00000044)
       +0x24 nway_reset  -> .text+0x28   (in-place addend 0x00000028)
       +0x28 get_link    -> the KERNEL symbol `ethtool_op_get_link' (named reloc, addend 0)
       +0xa4 get_ts_info -> .text+0x00   (in-place addend 0)
   and onu_netdev_probe @.text+0x420 `sw $4,0xec($16)' stores &onu_ethtool_ops into
   net_device+0xec = dev->ethtool_ops (the same store pattern as netdev_ops at +0xe8, @0x40c).
   ⭐ THE `get_settings'/`set_settings' -> `get_link_ksettings'/`set_link_ksettings' RENAME DOES
     NOT APPLY HERE, and checking that saved the work: those are ethtool_ops+0x00/+0x04 and
     they have NO relocation at all in the oracle.  The four slots it DOES fill kept their
     names and signatures from 3.10 to 6.12 (include/linux/ethtool.h:992/999/1000/1070).
   ⚠ TWO KERNEL-API DIVERGENCES (FINISH_PLAN §0 row 7), both forced, neither a porting choice:
     · 3.10's `struct ethtool_ts_info' is 6.12's `struct kernel_ethtool_ts_info'
       (include/linux/ethtool.h:740) — the same four fields are written, the type is renamed.
     · `strlcpy' no longer exists in 6.12 (include/linux/string.h defines strscpy only); the
       oracle calls `strlcpy(dst, src, 0x20)' twice and we call strscpy with the same bound. */

/*@ ORACLE .text+0x000, 32 B.  `sw $2,0x4($5)' with $2 = 0x1a, `sw $2,0x8($5)' with $2 = -1,
   `sw $zero,0xc($5)', `sw $zero,0x1c($5)', `move $2,$zero' in the `jr $ra' delay slot —
   displacements 0x4/0x8/0xc/0x1c of 3.10's struct ethtool_ts_info are so_timestamping,
   phc_index, tx_types, rx_filters.  0x1a = 2|8|16 = SOF_TIMESTAMPING_TX_SOFTWARE |
   SOF_TIMESTAMPING_RX_SOFTWARE | SOF_TIMESTAMPING_SOFTWARE, i.e. the oracle hand-inlined the
   kernel's own ethtool_op_get_ts_info.  Written out here rather than delegated to that helper
   so the REPORTED VALUES stay pinned to the oracle's if the helper ever changes. */
STATIC int onu_netdev_if_get_ts_info(struct net_device *dev,
				     struct kernel_ethtool_ts_info *info)
{
	(void)dev;
	info->so_timestamping = SOF_TIMESTAMPING_TX_SOFTWARE |
				SOF_TIMESTAMPING_RX_SOFTWARE |
				SOF_TIMESTAMPING_SOFTWARE;	/*@ oracle 0x1a  @.text+0x000 */
	info->phc_index = -1;					/*@ oracle -1    @.text+0x008 */
	info->tx_types = HWTSTAMP_TX_OFF;			/*@ oracle 0     @.text+0x010 */
	info->rx_filters = HWTSTAMP_FILTER_NONE;		/*@ oracle 0     @.text+0x014 */
	return 0;						/*@ oracle @.text+0x01c */
}

/*@ ORACLE .text+0x028, 28 B: `lw $4,0x34c($4)' = dev->phydev; if non-NULL, TAIL-jump
   phy_start_aneg; else `addiu $2,$zero,-0x7a' = -EOPNOTSUPP.
   ⚠ THE PHY ARM IS DELIBERATELY NOT PORTED, and on this hardware that is not a behaviour
     difference: this SFP has no external LAN PHY (DEVIATIONS.md B9, task #71) and `phydev' is
     never assigned anywhere in this driver (grep over both netdev sources: 0 hits), so
     the oracle's own predicate is false on every call and -EOPNOTSUPP is what stock returns.
     Porting the branch would add an unreachable phy_start_aneg import — exactly the call
     W262 §3-B declined for ndo_eth_ioctl, for exactly this reason. */
STATIC int onu_netdev_if_nway_reset(struct net_device *dev)
{
	(void)dev;
	return -EOPNOTSUPP;			/*@ oracle @.text+0x040 `addiu $2,$zero,-0x7a' */
}

/*@ ORACLE .text+0x044, 68 B: `strlcpy($5+0x4, $LC0, 0x20)' then a TAIL `strlcpy($16+0x24, $LC1,
   0x20)'.  Displacements 0x4 and 0x24 of struct ethtool_drvinfo are `driver[32]' and
   `version[32]' in 3.10 AND in 6.12 (uapi/linux/ethtool.h:185); fw_version and bus_info are
   left as the ethtool core zeroed them, matching the oracle, which writes neither.
   The two literals are $LC0 = "onu_netdev" and $LC1 = "7.5.1.0" (./fn_literals.py
   port_scoping/oracle_751/ko/mod_onu_netdev.ko 0x44+0x44).
   ⚠ "7.5.1.0" is spelled out as the oracle's own $LC1 literal. It equals ONU_NETDEV_VERSION
     ("7.5.1.0" since 999zzzzm5, drv_onu_netdev.h), which the init banner prints. */
STATIC void onu_netdev_if_get_drvinfo(struct net_device *dev,
				      struct ethtool_drvinfo *info)
{
	(void)dev;
	strscpy(info->driver, ONU_NETDEV_NAME, sizeof(info->driver));	/* $LC0, "onu_netdev" */
	strscpy(info->version, "7.5.1.0", sizeof(info->version));	/* $LC1 */
}

static const struct ethtool_ops onu_ethtool_ops = {
	.get_drvinfo	= onu_netdev_if_get_drvinfo,	/*@ oracle onu_ethtool_ops+0x08 */
	.nway_reset	= onu_netdev_if_nway_reset,	/*@ oracle onu_ethtool_ops+0x24 */
	.get_link	= ethtool_op_get_link,		/*@ oracle onu_ethtool_ops+0x28, kernel generic */
	.get_ts_info	= onu_netdev_if_get_ts_info,	/*@ oracle onu_ethtool_ops+0xa4 */
	/* every other slot NULL: no relocation exists anywhere else in the oracle's 184 bytes */
};

/** \todo   dev->watchdog_timeo     = ONU_TX_TIMEOUT;*/

#endif

/*@*
   Strip one 802.1Q tag that sits immediately after the MAC header.

   #FAITHFUL-600: port of mod_onu_netdev.ko netdev_util_remove_vlan_tag @0x7b8
   (a NAMED static in the oracle, so this is its real name):

	for (i = 11; i >= 0; i--)		; 0x7b8-0x7d4, counts 11 -> 0
		p[i + 4] = p[i];		;   p = skb->data (skb+0xa8)
	skb_pull(skb, 4);			; 0x7d8/0x7dc

   i.e. shift the 12-byte destination+source MAC forward over the tag, then drop
   4 bytes off the front. The oracle re-reads skb->data every iteration and
   copies byte-by-byte backwards; memmove() is the same operation for a forward
   overlapping copy. */
STATIC void netdev_util_remove_vlan_tag(struct sk_buff *skb)
{
	memmove(skb->data + 4, skb->data, 12);
	skb_pull(skb, 4);
}

/*@*
   #FAITHFUL-600: the oracle's IP-alignment reserve.

   mod_onu_netdev.ko .text+0x53c, relocation-verified:

	if (!len)  return -1;			; 0x54c bnez $4
	if (!buf)  return -1;			; 0x55c beqz $5
	skb = __netdev_alloc_skb(NULL, len + 2, 0x20 / GFP_ATOMIC);
						; 0x568 addiu $5,$17,2 / 0x56c
	if (!skb)  return -1;			; 0x574 beqz $2
	skb->data += 2;  skb->tail += 2;	; 0x588-0x594  == skb_reserve(skb, 2)
	buf->skb  = skb;			; 0x598  +0x00
	buf->len  = len;			; 0x5a0  +0x08  (the ORIGINAL len)
	buf->off  = 0;				; 0x5a4  +0x0c
	buf->data = skb->data;			; 0x5a8  +0x04  (re-read after the +2)
	return 0;

   (skb+0xa8 is ->data and skb+0x9c is ->tail in this 3.10 layout; proven by
   netdev_util_remove_vlan_tag @0x7b8, which memmoves the 12-byte MAC header
   from skb+0xa8.)

   The +2 is NET_IP_ALIGN: the punted frame starts with a 14-byte Ethernet
   header, so a 2-byte head reserve is what leaves the IP header 4-byte aligned
   after eth_type_trans(). Without it every punted IP packet is misaligned on
   MIPS, costing an unaligned-access fixup per header field. The oracle hard-codes
   2 rather than using the NET_IP_ALIGN macro (which some configs define to 0),
   so we hard-code it too. */
#define ONU_NETDEV_IP_ALIGN	2

STATIC int onu_netdev_buf_alloc(const uint32_t len, struct net_buf *buf)
{
	struct sk_buff *skb;

	if (!len || !buf)
		return -1;

	skb = dev_alloc_skb(len + ONU_NETDEV_IP_ALIGN);
	if (skb == NULL)
		return -1;

	skb_reserve(skb, ONU_NETDEV_IP_ALIGN);

	buf->skb = (void*)skb;
	buf->len = len;
	buf->off = 0;
	buf->data = (uint8_t*)skb->data;

	return 0;
}

/*@*
   #FAITHFUL-600: the buffer-free op the port was missing entirely.

   mod_onu_netdev.ko .text+0x154, relocation-verified:

	skb = buf->skb;				; 0x164  +0x00
	if (!skb) return;			; 0x168 beqz
	dev_kfree_skb_any(skb);			; 0x170
	buf->skb = NULL;			; 0x178  makes a double free a no-op

   dev_kfree_skb_any() (not dev_kfree_skb) because the punt path can run in
   hard-IRQ context; it dispatches to dev_kfree_skb_irq() when in_hardirq(). */
STATIC void onu_netdev_buf_free(struct net_buf *buf)
{
	struct sk_buff *skb;

	if (!buf)
		return;

	skb = (struct sk_buff *)buf->skb;
	if (skb == NULL)
		return;

	dev_kfree_skb_any(skb);
	buf->skb = NULL;
}

STATIC int onu_netdev_rx(struct net_device *dev, struct net_buf *buf)
{
	struct sk_buff *skb;

	if (!dev) {
		SW_ERR("no dev\n");
		return -1;
	}

	if (!netif_running(dev)) {
		SW_ERR("netif not running\n");
		return -1;
	}

	skb = (struct sk_buff *)buf->skb;

	if (skb == NULL) {
		dev->stats.rx_errors++;
		return -3;
	}

	if (buf->len == 0) {
		/*@ #FAITHFUL-FIX(netdev rx len0 skb clear) — DEVIATIONS §C (W613 §B N18; the arm is
		   @0x858-0x87c in the oracle: kfree @0x860, the two counters, -5, no store to buf->skb).
		   #FAITHFUL-600: dev_kfree_skb_any(), matching the oracle
		   (mod_onu_netdev.ko 0x860) -- this can run in hard-IRQ context.
		   DIVERGENCE (deliberate, documented): the oracle does NOT clear
		   buf->skb here, so its caller's free op (which returns early only
		   on a NULL ->skb) would free the same skb a second time. That path
		   is unreachable in both drivers -- the allocator rejects len==0 and
		   the strip is guarded by `strip < len` -- so this is a latent oracle
		   bug on dead code, not behaviour to reproduce. We NULL it. */
		dev_kfree_skb_any(skb);
		buf->skb = NULL;
		dev->stats.rx_errors++;
		dev->stats.rx_length_errors++;
		if (0)		/** \todo add crc errors */
			dev->stats.rx_crc_errors++;
		return -5;
	}

	if (skb) {
		/*@ #FAITHFUL-600: consume the payload offset EXACTLY as the oracle
		   does. mod_onu_netdev.ko 0x888-0x8cc, relocation-verified:

			skb_put(skb, buf->len + buf->off);	; 0x888/0x890
			p = skb->data;				; 0x894 (skb+0xa8)
			if (p[12] == 0x81 && p[13] == 0x00)	; 0x89c-0x8ac
				netdev_util_remove_vlan_tag(skb);	; 0x8b4
			if (buf->off)				; 0x8bc
				skb_pull(skb, buf->off);	; 0x8c8

		   This SUPERSEDES the r41 patch-590 mechanism. 590 diagnosed the bug
		   correctly -- the 8-byte GPE exception header was being handed to
		   eth_type_trans() as if it were the Ethernet header, so skb->protocol
		   came out garbage and the kernel core dropped every frame
		   (rx_dropped == rx_packets, rx_nohandler == 0, measured on r37) -- but
		   it fixed it with skb_reserve() over an already-advanced buf->data.
		   Geometrically that is identical to the oracle's put/pull pair.

		   #FAITHFUL-FIX(netdev rx vlan probe offset) — DEVIATIONS §C (W1433 part AU7).
		   7.5.1 probes BEFORE skb_pull(off), so where off != 0 (the LAN punt to
		   lct0-3: off = 8, or 12 when mod_onu's LCT VLAN filter removed the tag)
		   skb->data still points at the exception header and p[12]/p[13] are bytes
		   4-5 of the DESTINATION MAC (0-1 after the LCT VLAN strip), not a TPID:
		   every such frame with 81:00 there lost 4 header bytes, and a unit whose
		   MAC ends in 81:00 had no unicast on lct0. Ours probes only where off == 0
		   (the WAN / host port and the FE splice of mod_onu.ko 0x68420), where
		   those bytes ARE the EtherType: byte-identical there. Not "probe after the
		   pull": stock never strips a real tag on the LAN punt (a tagged frame
		   reaches lct0 tagged; the LCT VLAN filter strips its own tag in mod_onu),
		   so skipping the probe there changes nothing but the misread frames. */
		skb_put(skb, buf->len + buf->off);

		if (buf->off == 0 && skb->data[12] == 0x81 && skb->data[13] == 0x00)
			netdev_util_remove_vlan_tag(skb);

		if (buf->off)
			skb_pull(skb, buf->off);

		skb->dev = dev;
		skb->protocol = eth_type_trans(skb, dev);
		skb->ip_summed = CHECKSUM_NONE;
		/* The oracle picks netif_rx() vs netif_rx_ni() on in_interrupt()
		   (0x8f4-0x918). Since 5.18 netif_rx() handles both contexts itself
		   and netif_rx_ni() no longer exists, so the single call IS the
		   faithful equivalent on 6.12. */
		netif_rx(skb);
		dev->stats.rx_packets++;
		/*@ oracle 0x93c: rx_bytes += buf->len -- the POST-strip length, not
		   len+off. */
		dev->stats.rx_bytes += buf->len;
	}

	return 0;
}

STATIC int onu_netdev_irq(void *handle, struct net_buf *buf)
{
	int ret;

	ret = onu_netdev_rx(handle, buf);

	return ret;
}

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: the three setters below are the row-family split of 7.5.1's ONE
   link_set(dev, up) @.text+0x690 and now take its two arguments; mod_onu calls them as ops[1] (onu_net_status_ani for
   host/dbc, onu_net_status_uni for lct0-3). up && no carrier -> net_rx_enable(port, 1), carrier on; !up && carrier ->
   net_rx_enable(port, 0), carrier off — except the LAN setter's down arm (B23). */
STATIC int onu_netdev_lan_link_status(void *handle, const uint8_t link_up)
{
	struct onu_netdev_if_priv *priv =
					netdev_priv((struct net_device*)handle);

	if (link_up && !netif_carrier_ok((struct net_device*)handle)) {
		SW_DBG("lct%u up\n", priv->port_number - ONU_NET_NETDEV_LAN0_PORT);
		net_rx_enable(priv->port_number, true);
		netif_carrier_on((struct net_device*)handle);
	} else if (!link_up && netif_carrier_ok((struct net_device*)handle)){
		/*@ #FAITHFUL-DEVIATION(user: lan-link-always) #369 999zzzzn8 --
		   THE LAN/lct CARRIER IS NEVER DROPPED ONCE THE INTERFACE IS OPEN.
		   USER DECISION 2026-09-09, quoted verbatim: "we should always have
		   link on the lan and be able to reach the gpon irrespective of the
		   state of the fiber".
		   WHAT THE ORACLE DOES HERE.  mod_onu_netdev.ko onu_netdev_link_set
		   @.text+0x690 (156 B) is the single generic carrier setter for all
		   eight ports; its link==0 arm @0x6ec-0x6fc is
		     lw  $4,0x3c4($16) ; jal net_rx_enable ; move $5,$zero  (@0x6ec-0x6f4)
		     jal netif_carrier_off ; move $4,$16                    (@0x6f8-0x6fc)
		   i.e. RX off then carrier off, taken whenever netif_carrier_ok() and
		   the new link state disagree (the NOCARRIER bit is `ext $2,$2,0x2,0x1'
		   on net_device+0x2c @0x6a4/0x6d8/0x70c).  Ours is the ARCH split of
		   that one setter into three typed ones (W273 3.1 row 15); this is the
		   LAN/lct arm of it.
		   WHY THE PON STATE CAN REACH THIS ARM AT ALL, decoded in W276 2.1-2.3:
		   the caller chain is onu_lan_status_update -> onu_net_status_uni
		   (oracle @0x6809c) -> ops->link_set.  onu_lan_status_update
		   (@0x485f4) force-zeroes the stored link status when the per-port
		   admin flag at ctrl+0xFDF0+uni*292 is clear (`lbu $7,0x0($18)'
		   @0x48664 / `bnez $7,0x48684' @0x48670 / `sw $zero,0x78($18)'
		   @0x48678), and that flag is uni_port_en -- set and cleared ONLY by
		   lan_port_enable / lan_port_disable / lan_port_cfg_set, i.e. by
		   omcid, i.e. by the OMCI session, i.e. by the fibre.  So a fibre loss
		   that makes omcid lock the UNI arrives here as link_up == false and
		   takes the box off the network.  That is the behaviour the user has
		   ruled out.
		   WHAT WE DO INSTEAD.  Nothing: no netif_carrier_off, no
		   net_rx_enable(false).  onu_netdev_if_stop still performs the full
		   teardown on ifdown
		   (netif_stop_queue / net_rx_enable(false) / netif_carrier_off /
		   net_cb_list_register(empty)) -- an administrative `ip link set
		   lct0 down' is unaffected.
		   SCOPE.  LAN/lct ONLY.  onu_netdev_wan_link_status ("host", netdev
		   port 0) and onu_netdev_exc_link_status ("exc", port 5) are
		   UNCHANGED and stay oracle-exact, so the PON-side carrier still
		   tracks GPON state O5 (onu_gpon_link_status_get @0x4d8b0:
		   `lw $2,-0x1660(onu_control)' ; `xori $2,$2,0x5' ; `sltiu $2,$2,0x1').
		   NOT A HARDWARE CHANGE.  mod_onu_netdev performs no MMIO at all
		   (W273 2.4: 0 io accessor imports and 0 KSEG lui in every executable
		   section, instrument positive-controlled on mod_optic), and the
		   status-commit that re-applies the SGMII rate and clock-activates the
		   muxed GMAC lives in sgmii_phy_status_update's own
		   port_sts_prev != sts.up block, upstream of this callback -- so
		   #FAITHFUL-530's transition semantics are untouched by this hunk. */
		SW_DBG("lct%u down (carrier held up: lan-link-always #369)\n",
		       priv->port_number - ONU_NET_NETDEV_LAN0_PORT);
		return 0;
	} else {
		return 0;
	}

	return 0;
}

STATIC int onu_netdev_wan_link_status(void *handle, const uint8_t link_up)
{
	struct onu_netdev_if_priv *priv =
					netdev_priv((struct net_device*)handle);

	if (link_up && !netif_carrier_ok((struct net_device*)handle)) {
		SW_DBG("wan up\n");
		net_rx_enable(priv->port_number, true);
		netif_carrier_on((struct net_device*)handle);
	} else if (!link_up && netif_carrier_ok((struct net_device*)handle)){
		SW_DBG("wan down\n");
		net_rx_enable(priv->port_number, false);
		netif_carrier_off((struct net_device*)handle);
	} else {
		return 0;
	}

	return 0;
}

STATIC int onu_netdev_exc_link_status(void *handle, const uint8_t link_up)
{
	struct onu_netdev_if_priv *priv =
					netdev_priv((struct net_device*)handle);

	if (link_up && !netif_carrier_ok((struct net_device*)handle)) {
		SW_DBG("exc up\n");
		net_rx_enable(priv->port_number, true);
		netif_carrier_on((struct net_device*)handle);
	} else if (!link_up && netif_carrier_ok((struct net_device*)handle)){
		SW_DBG("exc down\n");
		net_rx_enable(priv->port_number, false);
		netif_carrier_off((struct net_device*)handle);
	} else {
		return 0;
	}

	return 0;
}

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: 7.5.1 registers ONE ops table for every row (.rodata+0x16c =
   {rx .text+0x7e0, link_set .text+0x690}); ours keeps the row-family split of link_set (the LAN setter carries B23), so
   the lct rows register their own table. mod_onu calls ops[1] only for type-2 rows (host, dbc) and type-1 rows (lct0-3),
   never for exc/dbg (type 0), which therefore share the host/dbc table. */
static const struct net_cb_ops onu_netdev_wan_ops = { onu_netdev_irq, onu_netdev_wan_link_status };
static const struct net_cb_ops onu_netdev_lan_ops = { onu_netdev_irq, onu_netdev_lan_link_status };

STATIC int onu_netdev_if_open(struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	struct net_cb cb_list;
	const struct net_cb_ops *ops = &onu_netdev_wan_ops;
	uint8_t up;

	SW_DBG("open %p on %s\n", dev, dev->name);

	/*@ #FAITHFUL-999zzzzu9 (W356 §2, W358 E2) + #FAITHFUL-PORT(473 netdev api): 7.5.1's open @0x72c is
	   link_set(dev, net_is_port_up(port)) (@0x74c/0x758, a direct call) — mod_onu's exported net_is_port_up: the GPON
	   link for host (0) and dbc (7), the UNI's MAC link for lct0-3, 1 for exc (5) and dbg (6) — then
	   net_cb_list_register(port, {dev, &ops}) (@0x764); a negative return -> -1 WITHOUT starting the queue (@0x76c). */
	up = (uint8_t)net_is_port_up((int)priv->port_number);
	switch (priv->port_number) {
	case ONU_NET_NETDEV_WAN_PORT:
	case ONU_NET_NETDEV_FE_PORT:
		onu_netdev_wan_link_status(dev, up);
		break;
	case ONU_NET_NETDEV_LAN0_PORT:
	case ONU_NET_NETDEV_LAN1_PORT:
	case ONU_NET_NETDEV_LAN2_PORT:
	case ONU_NET_NETDEV_LAN3_PORT:
		ops = &onu_netdev_lan_ops;
		onu_netdev_lan_link_status(dev, up);
		break;
	case ONU_NET_NETDEV_EXC_PORT:
	case ONU_NET_NETDEV_TAP_PORT:
		onu_netdev_exc_link_status(dev, up);
		break;
	}

	cb_list.net_dev = dev;
	cb_list.ops = ops;
	if (net_cb_list_register((uint8_t)priv->port_number, &cb_list) < 0)
		return -1;

	netif_start_queue(dev);

	return 0;
}

STATIC int onu_netdev_if_stop(struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	struct net_cb cb_list = {0};

	SW_DBG("stop on %s\n", dev->name);

	/*@ #FAITHFUL-PORT(W439): the ORACLE's order. onu_netdev_stop @.text+0x2c8 calls
	   net_rx_enable(port, 0) FIRST (`jal net_rx_enable` @0x2e4, $5 = 0), THEN stops the queue
	   (the inlined netif_stop_queue: dev->_tx test @0x2ec, ll/sc `ins ...,0x0,0x1` = set_bit
	   __QUEUE_STATE_DRV_XOFF @0x320-0x32c), then carrier off (@0x348) and the empty cb list
	   (@0x354). Ours stopped the queue first.
	   #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: net_rx_enable(port, 0) is UNCONDITIONAL, as @0x2e4; ours skipped
	   it while a per-UNI mask still held a bit, and that mask could only hold this netdev's own bit (W613 §B N10). */
	net_rx_enable((uint8_t)priv->port_number, false);

	netif_stop_queue(dev);

	netif_carrier_off(dev);
	net_cb_list_register((uint8_t)priv->port_number, &cb_list);

	return 0;
}

STATIC int onu_netdev_if_hard_start_xmit(struct sk_buff *skb,
					 struct net_device *dev)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	int ret;

	/*@ #FAITHFUL-PORT(999zzzza8): RUNT PAD TO 64 BYTES, AND THE GUARDED TX TIMESTAMP.
	   ORACLE mod_onu_netdev TX static @0x1a4-0x24c. We handed frames to
	   net_pdu_write at their TRUE length; stock pads anything under 64 first.
	   Ethernet's minimum is 64 (60 + FCS) and ARP is 42, so this affects real
	   traffic. Stock does NOT rely on the GPE to pad.

	     1a4  lw    $2, 0x4c($4)      ; len = skb->len
	     1ac  sltiu $3, $2, 0x40      ; len < 64 ?
	     1b0  beqz  $3, 0x220         ;   no  -> transmit as-is
	     1bc  subu  $19, $19, $2      ; pad = 64 - len
	     1c8  jal   skb_copy_expand   ; ($5=2 headroom, $6=pad, $7=0x20 GFP_ATOMIC)
	     1d0  bnez  $2, 0x1e8         ; alloc ok?
	     1d8    dev+0x9c ++           ;   no  -> tx_dropped++, then the SHARED
	     1e0    j 0x2a0               ;          epilogue frees the ORIGINAL skb
	     1f8  jal   memset            ; memset(new->data + len, 0, pad)
	     210  sw    $2, 0x10($18)     ; new->sk = old->sk   (delay slot)
	     20c  jal   consume_skb       ; free the old skb
	     218  jal   skb_put           ; skb_put(new, pad) -> len is exactly 64
	     220  lw    $2, 0xa0($16)     ; skb->end == skb_shinfo
	     224  lbu   $2, 0x1($2)       ; shinfo->tx_flags (nr_frags is byte 0)
	     228  andi  $3, $2, 0x2       ; SKBTX_SW_TSTAMP set ...
	     230  andi  $2, $2, 0x4       ; ... and SKBTX_IN_PROGRESS clear
	     23c  jal   skb_tstamp_tx     ; ($5 = NULL hwtstamps)

	   ⛔ ORDER: 7.5.1 pads, then runs the timestamp guard, then net_pdu_write; ours takes the
	      timestamp before the pad (#FAITHFUL-FIX(netdev runt pad), below).
	   ⛔ THE ALLOC-FAILURE PATH FREES THE ORIGINAL AND RETURNS OK — the oracle jumps
	      to the shared `dev_kfree_skb_any($16)` epilogue with $16 still the original
	      skb ($16 only becomes the new one at 0x208, after a successful alloc) and
	      returns 0. It does NOT requeue.
	   ⚠ `skb->len` is offset 0x4c, settled by the `sltiu $2,0x40` length compare and
	      by `data + len` feeding the memset — consistent with the already-recorded
	      skb+0xa8 = ->data and skb+0x9c = ->tail for this 3.10 layout.
	   ⛔ A REFUTED READING, recorded so it is not re-derived: this is NOT a
	      segment-granular over-read guard. ONU_GPE_BUFFER_SEGMENT_SIZE is 64 and
	      SBB_SEG_GET rounds up, which makes that story attractive — but
	      ssb_data_write (drv_onu_ll_ssb.c) clamps the final copy with
	      `to_copy = (len > SEGMENT_SIZE) ? SEGMENT_SIZE : len`, so nothing reads past
	      the frame. The 64 is a FRAME-LENGTH minimum, not a buffer pad.
	   ⛔ ONLY THE STATS ARE UNDER THE IRQ-OFF BRACKET, as in the oracle -- see the
	      #FAITHFUL-PORT(W439) note at the net_pdu_write call below.
	   🔴 #FAITHFUL-FIX(netdev runt pad) — DEVIATIONS §C (W1436 part DF, found by the outside review). The listing
	      above is 7.5.1's, and its 0x210 store is a use-after-free: the copy gets the original's `sk` WITHOUT a
	      reference (mod_onu_netdev.ko imports no sock_hold / skb_set_owner_w), consume_skb then runs the original's
	      destructor (the socket's write accounting — and its last reference when the socket is closing), and
	      skb_tstamp_tx at 0x23c then dereferences that `sk`. Ours: (1) the software timestamp is taken FIRST, on the
	      frame the socket handed us, while that frame still holds its reference — same guard, same call, the same
	      socket gets it; (2) a frame we own alone (not shared, not cloned, linear) with the tailroom is padded IN
	      PLACE and keeps its owner — no second allocation; (3) any other frame is copied as 7.5.1 copies it, and the
	      copy carries NO `sk` (nothing below reads it). Same pad bytes, same length on the wire, same
	      drop-on-failure arm. */
	if ((skb_shinfo(skb)->tx_flags & SKBTX_SW_TSTAMP) &&
	    !(skb_shinfo(skb)->tx_flags & SKBTX_IN_PROGRESS))
		skb_tstamp_tx(skb, NULL);

	if (skb->len < ONU_NETDEV_MIN_TX_FRAME) {
		const unsigned int pad = ONU_NETDEV_MIN_TX_FRAME - skb->len;

		if (skb_shared(skb) || skb_cloned(skb) || skb_is_nonlinear(skb) ||
		    skb_tailroom(skb) < pad) {
			struct sk_buff *nskb = skb_copy_expand(skb, 2, pad, GFP_ATOMIC);

			if (nskb == NULL) {
				dev->stats.tx_dropped++;
				dev_kfree_skb_any(skb);
				return NETDEV_TX_OK;
			}
			consume_skb(skb);
			skb = nskb;
		}
		memset(skb->data + skb->len, 0, pad);
		skb_put(skb, pad);
	}

	SW_DBG("xmit on %s\n", dev->name);

	/*@ #FAITHFUL-PORT(W439): net_pdu_write RUNS WITH INTERRUPTS ENABLED; only the stats
	   update is bracketed. ORACLE onu_netdev_xmit:
	     24c  jal   net_pdu_write       ; ($4 = port, $5 = skb->len, $6 = skb->data in the slot)
	     254  di                        ; AFTER the write returns
	     25c  beqz  $2, 0x274           ; ret == 0 ?
	     264  dev+0x9c ++               ;   no  -> tx_dropped
	     274  tx_packets++, trans_start = jiffies, tx_bytes += len
	     298  ei
	   Ours took spin_lock_irq(&tx_lock) BEFORE the call (our .text `di` @0x474 ahead of `jal
	   net_pdu_write` @0x484 at r562), so the whole SSB/FSQM write sequence ran with IRQs off.
	   It excluded nothing: this kernel is !SMP, xmit runs with BH disabled (so no softirq can
	   enter it), and none of mod_onu's five HARDIRQ roots (irq_context_audit: onu_isr_fsqm,
	   onu_isr_fsqm_err -> fsqm_irq_handle = IRNCR read/ack only; onu_isr_gtc_ds_primary ->
	   PLOAM FIFO + LOF + imask; onu_isr_pre_wdt -> print; onu_irq_fx700_lol_isr ->
	   lan_synce_fail_handle) reaches ssb_* or fsqm_segment_* (re_callees on our mod_onu.ko). The
	   command-FIFO interleave that DOES exist is closed inside ssb_link0_write itself
	   (#FAITHFUL-FIX(ssb command exclusion), 999zzzzy5), independent of this bracket. */
	ret = net_pdu_write((uint8_t)priv->port_number, skb->len, skb->data);

	spin_lock_irq(&tx_lock);
	if (ret != 0) {
		SW_DBG("%s unable to transmit, packet dropped\n", dev->name);
		dev->stats.tx_dropped++;
	} else {
		netif_trans_update(dev);
		dev->stats.tx_packets++;
		dev->stats.tx_bytes += skb->len;
	}
	/*@ #FAITHFUL-999zzzzn0: FREE AFTER THE IRQ RE-ENABLE, AND WITH dev_kfree_skb_any().
	   ORACLE onu_netdev_xmit epilogue, verbatim and in this order:
	     294  sw    $2, 0x8c($17)        ; the last stats store (tx_bytes)
	     298  ei                         ; interrupts BACK ON
	     29c  ehb
	     2a0  jal   dev_kfree_skb_any    ; ($4 = $16 = skb, delay slot 0x2a4)
	     2bc  move  $2, $zero            ; return 0
	   Two things ours got wrong at this one site:
	   (1) THE PRIMITIVE.  Stock frees with dev_kfree_skb_any() here; this is the SHARED
	       epilogue the runt-pad alloc-failure arm also jumps to, which is why the oracle's
	       whole xmit has exactly one dev_kfree_skb_any and one consume_skb.  We used
	       dev_kfree_skb(), which on 6.12 is `#define dev_kfree_skb(a) consume_skb(a)`
	       (include/linux/skbuff.h:1451) and, with CONFIG_TRACEPOINTS unset in our kernel
	       config, becomes kfree_skb() -> sk_skb_reason_drop().  That is an immediate free,
	       not the deferred-when-atomic one stock asks for.
	   (2) THE POSITION.  The oracle frees AFTER `ei`; we freed with interrupts disabled,
	       inside spin_lock_irq(&tx_lock).  Combined with (1) that is a full skb release
	       under IRQ-off -- exactly what dev_kfree_skb_any() exists to avoid, and the
	       reason onu_netdev_buf_free already carries the same note for the punt path.
	   Moving the free out of the lock is safe: skb is a local, published to nothing.
	   The bracket itself now covers only the stats, like the oracle's di/ei
	   (#FAITHFUL-PORT(W439) above). */
	spin_unlock_irq(&tx_lock);
	dev_kfree_skb_any(skb);

	return 0;
}

/*@ #FAITHFUL 999zzzq — oracle mod_onu_netdev.ko .text+0x658, a TAIL `j` so it is void:
	 658  andi  $5,$5,0x100      ; the CHANGED-flags ARGUMENT & IFF_PROMISC
	 65c  beqz  $5,0x688         ; not a promisc change -> return
	 664  lw    $2,0x3c4($4)     ; netdev_priv(dev)->port_number
	 668  addiu $3,$2,-1
	 66c  sltiu $3,$3,4          ; (port - 1) < 4  =>  ports 1..4 only
	 670  beqz  $3,0x688
	 678  lw    $5,0xf4($4)      ; dev->flags, RE-READ
	 67c  move  $4,$2            ; arg0 = port_number
	 680  j     net_lan_promisc_mode_enable      ; TAIL CALL
	 684  ext   $5,$5,0x8,0x1    ; DELAY SLOT: arg1 = bit 8 of dev->flags
   ⭐ THE ARGUMENT AND THE FIELD ARE DIFFERENT VALUES and the C must keep both: 0x658 tests
   the CHANGE mask the kernel passes, and 0x678 RE-READS dev->flags for the new state. Folding
   them into one test would be wrong even though both use the 0x100 bit.
   ⚠ dev+0xf4 = dev->flags was established from six in-module layout anchors (name@0,
   state@0x2c, netdev_ops@0xe8, ethtool_ops@0xec, type@0x108, addr_len@0x131) and NOT from a
   remembered 3.10 struct; dev+0x3c4 = netdev_priv(dev) likewise, corroborated by the probe's
   own `sw $17,0x3c4($16)` writing priv->port_number.
   ⚠ The (port-1) < 4 guard is REDUNDANT with net_lan_promisc_mode_enable's own reject, but it
   IS emitted, so it is kept. ndo_change_rx_flags still exists in 6.12
   (linux-6.12.94/include/linux/netdevice.h:1377), so this is not a KAPI row. */
STATIC void onu_netdev_if_change_rx_flags(struct net_device *dev, int change)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	if (!(change & IFF_PROMISC))
		return;

	if ((uint32_t)(priv->port_number - 1) >= 4)
		return;

	SW_DBG("promisc change on %s -> %d\n", dev->name,
	       (dev->flags & IFF_PROMISC) ? 1 : 0);

	(void)net_lan_promisc_mode_enable(priv->port_number,
					  (dev->flags & IFF_PROMISC) ? 1 : 0);
}

STATIC int onu_netdev_if_set_mac_address(struct net_device *dev, void *p)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);
	struct sockaddr *addr = p;

	SW_DBG("set mac address\n");

	/*@ 🔴 #FAITHFUL-PORT(999zzzzb8): TWO VALIDITY EARLY-OUTS WE NEVER HAD, both of which
	   REJECT SILENTLY — they return SUCCESS without programming anything.  Decoded from
	   mod_onu_netdev.ko .text+0x5c0 (a4_specs/W162 §set_mac_address; re-derived here).
	   Without them we programmed ANY address the caller handed us — a multicast or an
	   all-zero MAC included — into `dev->dev_addr` AND into the SCE filter via net_mac_set.
	     · 0x5c0 `lbu $3,0x2($5)` — sockaddr is {u16 sa_family; char sa_data[14]}, so
	       displacement 2 IS sa_data[0]; 0x5c4 `andi $6,$3,0x1` / 0x5c8 `bnez $6,0x650`
	       is the MULTICAST bit, and 0x650 is a bare `jr $ra`.
	     · 0x5e0-0x60c OR all six address bytes ($3 already holds sa_data[0], then [1]..[5]
	       are ORed in) and 0x610 `beqz $3,0x644` takes the epilogue — the ALL-ZERO MAC.
	   ⛔ THE RETURN VALUE COMES FROM A DELAY SLOT AND THAT IS THE WHOLE SUBTLETY: 0x5cc
	     `move $2,$zero` sits in the `bnez`'s delay slot, so it executes on BOTH paths and
	     seeds $2 = 0 for the entire function.  Both rejections therefore report SUCCESS.
	     Returning -EINVAL here would be the intuitive fix and it is NOT what stock does.
	   ⚠ The OR is written out byte-wise rather than as is_zero_ether_addr() to match the
	     emission exactly and to sidestep that helper's alignment expectations. */
	if (addr->sa_data[0] & 0x01)			/*@ oracle @0x5c4/@0x5c8 */
		return 0;				/*@ oracle @0x5cc, delay slot */

	if (((uint8_t)addr->sa_data[0] | (uint8_t)addr->sa_data[1] |
	     (uint8_t)addr->sa_data[2] | (uint8_t)addr->sa_data[3] |
	     (uint8_t)addr->sa_data[4] | (uint8_t)addr->sa_data[5]) == 0)
		return 0;				/*@ oracle @0x610 -> @0x644 */

	/*@ ⚠ KERNEL-API DIVERGENCE (FINISH_PLAN §0 row 7), not a porting choice: the oracle
	   does `memcpy(dev+0x18c, sa_data, dev+0x131)` @0x624, but 6.12 makes dev->dev_addr
	   const and eth_hw_addr_set() is the only supported writer. */
	eth_hw_addr_set(dev, addr->sa_data);

	/*@ #FAITHFUL 999zzzq: the PORT FILTER BELONGS INSIDE net_mac_set, not here — the oracle
	   applies it as `(1 << port) & 0xe1` there, and moving it is what makes the return codes
	   come out right (a filtered port is a SILENT SUCCESS, not a skipped call). Our old
	   net_lan_mac_set took no port at all and wrote one global SCE MAC. */
	if (net_mac_set(priv->port_number, addr->sa_data) != 0)
		return -1;

	return 0;
}

STATIC int onu_netdev_if_do_ioctl(struct net_device *dev, struct ifreq *rq,
				  int cmd)
{
	struct onu_netdev_if_priv *priv = netdev_priv(dev);

	(void)priv;

	SW_DBG("ioctl on %s\n", dev->name);

	/*@ #FAITHFUL-999zzzzm9: THE NO-PHY RETURN IS -ENODEV, NOT -EOPNOTSUPP.
	   ORACLE onu_netdev_ioctl @.text+0x0ec, 104 B.  Its FIRST instruction is
	     0ec  lw    $4, 0x34c($4)      ; dev->phydev
	     0f0  beqz  $4, 0x14c          ; no phydev -> the -19 exit, for EVERY cmd
	     14c  jr    $ra
	     150  addiu $2, $zero, -0x13   ; -19 = -ENODEV
	   i.e. the phydev test happens BEFORE any cmd comparison, so on hardware where
	   dev->phydev is NULL stock returns -ENODEV to every ioctl that reaches this slot.
	   The -0x7a (-EOPNOTSUPP) exits at 0x120/0x124 and 0x134/0x138 are reachable ONLY
	   with a phydev attached (an unrecognised cmd on a PHY-bearing netdev).
	   This SFP has no external LAN PHY (DEVIATIONS.md B9, task #71) and this driver
	   never assigns dev->phydev (grep over netdev/: 0 hits), so the oracle's own
	   predicate is statically false here and -ENODEV is the ONLY code stock can emit.
	   We were returning -EOPNOTSUPP: a code stock cannot produce on this hardware.
	   ⚠ The PHY dispatch arms (phy_ethtool_ioctl @0x13c, phy_mii_ioctl @0x144) stay
	     unported deliberately — porting them would add two unreachable imports for a
	     branch whose guard can never be true.  Same reasoning already applied to
	     onu_netdev_if_nway_reset, whose oracle no-phy exit IS -0x7a and where ours
	     therefore already matches (oracle @.text+0x03c/0x040).  The two functions
	     disagreeing on the literal is the oracle's own asymmetry, not ours. */
	switch (cmd) {
	default:
		return -ENODEV;
	}
	return 0;
}

STATIC struct net_device *onu_netdev_if_alloc(void)
{
	struct net_device *dev;
	struct onu_netdev_if_priv *priv;

	SW_DBG("alloc\n");

	dev = alloc_etherdev(sizeof(*priv));
	if (!dev)
		return NULL;

	priv = netdev_priv(dev);
	priv->dev = dev;
	skb_queue_head_init(&priv->island_txq);			/* gpon cpu0 island */
	INIT_WORK(&priv->island_tx_work, onu_netdev_island_tx);
	INIT_WORK(&priv->island_promisc_work, onu_netdev_island_promisc);

#  if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,30))
	/** \todo crosscheck irq
	*/
	/* dev->irq          = 42; */
	dev->open = onu_netdev_if_open;
	dev->hard_start_xmit = onu_netdev_if_hard_start_xmit;
	dev->stop = onu_netdev_if_stop;
	dev->set_multicast_list = NULL;	/* 999zzzq: the oracle leaves ndo_set_rx_mode NULL */
	dev->do_ioctl = onu_netdev_if_do_ioctl;
	dev->tx_timeout = onu_netdev_if_tx_timeout;
	dev->watchdog_timeo = ONU_TX_TIMEOUT;
	dev->set_mac_address = onu_netdev_if_set_mac_address;
#  else
	dev->netdev_ops = &onu_netdev_ops;
	dev->ethtool_ops = &onu_ethtool_ops;	/*@ #FAITHFUL-999zzzzl9: oracle onu_netdev_probe
						   @.text+0x420 `sw $4,0xec($16)', one store
						   after netdev_ops at +0xe8 @0x40c */
#  endif

	return dev;
}

STATIC void onu_netdev_cleanup(void)
{
	int i;

	SW_DBG("cleanup\n");

	for (i = 0; i < ONU_NET_MAX_NETDEV_PORT; i++) {
		struct net_device *dev = onu_netdev_devs[i];
		if (dev) {
			struct onu_netdev_if_priv *priv = netdev_priv(dev);

			unregister_netdev(dev);
			/*@ gpon cpu0 island (W1436 part DF item 2): a promiscuity change made while the port was DOWN queues its
			   CPU0 work with no stop to flush it; it must not run on the freed device */
			cancel_work_sync(&priv->island_promisc_work);
			cancel_work_sync(&priv->island_tx_work);
			skb_queue_purge(&priv->island_txq);
			free_netdev(dev);
		}
		onu_netdev_devs[i] = NULL;
	}
}

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: 7.5.1's name table, .rodata+0x174 = eight pointers to "host" "lct0"
   "lct1" "lct2" "lct3" "exc" "dbg" "dbc" (.rodata.str1.4 +0x29c..+0x2cc), indexed by the port (`sll $2,$17,0x2` @0x3a0) and
   strcpy'd into dev->name (@0x3d0-0x3e0). Ours built "lct%u" from mod_onu's net_uni_get(i) (0..3 for rows 1..4 — the same
   four strings), which needed two ours-only imports (net_uni_get, sprintf). Fixed IFNAMSIZ rows copied with a constant-size
   memcpy, so 6.12's FORTIFY_SOURCE checks the copy at compile time (a strcpy from a table pointer imports strlen and
   __fortify_panic); the bytes that land in dev->name are strcpy's plus zero padding. */
static const char onu_netdev_names[ONU_NET_MAX_NETDEV_PORT][IFNAMSIZ] = {
	ONU_NETDEV_NAME_WAN, "lct0", "lct1", "lct2", "lct3",
	ONU_NETDEV_NAME_EXC, ONU_NETDEV_NAME_DBG, ONU_NETDEV_NAME_DBC
};

STATIC int onu_netdev_probe(struct platform_device *pdev)
{
	int i, err;
	uint8_t max_lan_port;

	/*@ get available LAN ports number. #FAITHFUL-PORT(441): this probe now runs INSIDE `onu lannoi`
	   (mod_onu lan_netdev_os_init -> platform_device_add -> synchronous bind), so the value is read at the moment
	   the oracle reads it (`jal net_lan_max_port_get` @0x4d9f0). It is a pure function of the chip id and the
	   fuses (gpe_device_capability_get @0x2a510: onu_chip_get + status_fuses_get, no driver state), so a later
	   bind (driver loaded after lannoi) reads the same number. */
	max_lan_port = net_lan_max_port_get();

	for (i = 0; i < ONU_NET_MAX_NETDEV_PORT; i++) {
		struct net_device *dev;
		struct onu_netdev_if_priv *priv;

		/* skip unavailable LAN ports */
		if ((i == ONU_NET_NETDEV_LAN0_PORT && max_lan_port < 1) ||
		    (i == ONU_NET_NETDEV_LAN1_PORT && max_lan_port < 2) ||
		    (i == ONU_NET_NETDEV_LAN2_PORT && max_lan_port < 3) ||
		    (i == ONU_NET_NETDEV_LAN3_PORT && max_lan_port < 4))
			continue;

		dev = onu_netdev_if_alloc();
		if (!dev) {
			err = -ENOMEM;
			goto err;
		}

		onu_netdev_devs[i] = dev;
		priv = netdev_priv(dev);

		memcpy(dev->name, onu_netdev_names[i], IFNAMSIZ);
		switch (i) {
		case ONU_NET_NETDEV_EXC_PORT:
		case ONU_NET_NETDEV_TAP_PORT:
			/*@ #FAITHFUL-PORT(999zzzzj2), COMPLETED BY 999zzzzp6 (#372): mod_onu_netdev.ko
			   .text+0x3f8 `sh $2,0x108($16)` with $2 = -1 (`addiu $2,$zero,-1` @0x3f4),
			   guarded by `sltiu (id-5),2` @0x3e4-0x3ec -- i.e. dev->type = ARPHRD_VOID
			   (0xFFFF) for oracle pdev->id IN {5,6}, "exc" AND "dbg". 999zzzzj2 could only
			   apply the "exc" half because we created no "dbg" netdev; we do now, so the
			   guard is whole and the two arms share one store, which is also what the
			   oracle emits (one `sh`, reached by both ids).
			   🔴 The reason j2 gave -- «#171, DO-NOT-PORT: cbidx 7 is never registered» --
			   was about the RX CALLBACK SLOT, and it does not carry to the NETDEV: slot 7
			   `dbc` is in fact reached by onu_gpe_egress_cpu_port_handle's class-2 arm
			   (`$3 = 7` @0x68450), and `lan_netdev_os_init` @0x4d9a0 creates the platform
			   devices for ids 5, 6 AND 7 unconditionally (`bne $16,$2(=4)` @0x4db28 falls
			   through to the allocation for i in {0,5,6,7}).
			   a4_specs/W162 fact 11 names this ARPHRD_VOID as a single-site INFERENCE (no
			   second site to cross-check the displacement's name against) -- the OFFSET and
			   the VALUE -1 are DATA either way. */
			dev->type = ARPHRD_VOID;
			break;
		default:
			/* host, lct0-3: alloc_etherdev's ARPHRD_ETHER.
			   dbc (ONU_NET_NETDEV_FE_PORT): */
			/*@ #FAITHFUL-999zzzzp6 (#372): `dbc`, the GPON debug channel. The oracle's
			   `sltiu (id-5),2` guard @0x3e4-0x3ec EXCLUDES id 7, so this one keeps
			   alloc_etherdev's ARPHRD_ETHER -- it is an ordinary Ethernet device, which is
			   what userland needs: our own files/etc/init.d/dbc.sh (START=66, byte-identical
			   to the spare's unpacked/device_gpon_stack/etc/init.d/dbc.sh) does
			   `ifconfig dbc 192.168.2.2 / netmask / hw ether / up` and adds a static ARP
			   entry for the OLT. That script is gated on falcon_olt_type_get() in {1,2}
			   (files/lib/falcon.sh:174), so it stays inert with the default olt_type 0. */
			break;
		}

		priv->port_number = i;

		/*@ #FAITHFUL-999zzzzl9 (W267, task #355): NO MAC IS ASSIGNED HERE, AND THAT IS THE
		   ORACLE'S BEHAVIOUR, NOT AN OMISSION.  This line used to be
		   `eth_hw_addr_random(dev);'.  Three independent negative probes on
		   mod_onu_netdev.ko: (1) its UND import list (readelf -sW, 42 symbols) contains no
		   eth_hw_addr_random, eth_hw_addr_set, get_random_bytes, dev_addr_mod,
		   of_get_mac_address or eth_random_addr; (2) its whole string table contains no
		   "ethaddr" and no MAC-ish literal (the only "addr"-ish name is its own export
		   net_mac_set); (3) onu_netdev_probe @0x370-0x53c, disassembled in full, stores
		   only name/priv/type/netdev_ops/ethtool_ops before register_netdev — there is no
		   write to net_device+0x18c (3.10's dev_addr) anywhere in it.  Stock leaves every
		   netdev's MAC as alloc_etherdev left it and lets userland set one through
		   ndo_set_mac_address, whose two silent validity early-outs 999zzzzb8 already
		   ported.
		   ⚠ CONSEQUENCE: until userland writes a MAC, every netdev here carries
		     00:00:00:00:00:00, as on stock. The MAC is userland's job on both sides:
		     files/etc/init.d/lct.sh (START=65, after onu.sh's 61) derives the lct MAC from
		     uci or the U-Boot `ethaddr=' cmdline, as stock's own opt/lantiq/bin/config_onu.sh
		     does. The ours-only eth_hw_addr_random() call is gone, so no DEVIATIONS.md row is
		     needed. */
		/*@ #FAITHFUL-999zzzzm0 -- ONE registration per device. 999zzzzl9's hunk left this call in
		   TWICE; the second one trips register_netdevice()'s BUG_ON(reg_state != UNINITIALIZED)
		   and panicked r491 at +27 s (kmodloader, mod_onu_netdev). The oracle's onu_netdev_probe
		   @0x370-0x53c calls register_netdev once per port; gate 2fg pins that count two-binary. */
		err = register_netdev(dev);
		if (err) {
			/*@ #FAITHFUL-PORT(W439): oracle onu_netdev_probe @.text+0x4b8-0x4dc prints $LC6
			   "\x016[onu_netdev]: %s register failed, error=%d\n" with %s = 3.10's inline
			   netdev_name(dev): `lbu $3,0x210($16)` (dev->reg_state) == 1 (NETREG_REGISTERED)
			   ? dev->name : $LC4 = "(unregistered net_device)" (.rodata.str1.4+0xf0). After a
			   failed register_netdev the state is never REGISTERED, so stock prints the
			   placeholder; ours printed dev->name. 6.12's netdev_name() no longer tests
			   reg_state, hence the open-coded test. */
			SW_INFO("%s register failed, error=%d\n",
				READ_ONCE(dev->reg_state) == NETREG_REGISTERED ?
					dev->name : "(unregistered net_device)",
				err);
			goto err;
		}
		netif_carrier_off(dev);
	}

	return 0;

err:
	/*@ #FAITHFUL-DEVIATION(B9 netdev re-home) — DEVIATIONS B9 residual (W613 §B N11): ONE probe builds every row, so a
	   failed alloc or register_netdev tears down the rows already registered and fails the whole bind; 7.5.1 probes one
	   platform device per row (onu_netdev_probe .text+0x370) and fails only that one. Its alloc-failure arm also calls
	   destroy(NULL) — unregister_netdev(NULL), an oops — which this path cannot reach. Same print, same return code. */
	onu_netdev_cleanup();

	SW_ERR("init failed\n");
	return err;
}

STATIC void onu_netdev_remove(struct platform_device *dev)
{
	SW_DBG("remove %s\n", dev->name);
	onu_netdev_cleanup();
}

static struct platform_driver onu_netdev_driver = {
	.probe = onu_netdev_probe,
	.remove = onu_netdev_remove,
	.driver = {
		   .name = ONU_NETDEV_NAME,
		   },
};

STATIC __attribute__((__noipa__)) int __init onu_netdev_mod_init(void)	/* noipa: gpon cpu0 island */
{
	int ret;
	/*@ #FAITHFUL-600: register BOTH ops. The oracle's init_module builds
	   {alloc = .text+0x53c, free = .text+0x154} and passes it to
	   net_buf_ops_register(); only alloc was ever ported, so every
	   non-delivery path in the punt handler leaked its skb. */
	struct net_dev dev  = { onu_netdev_buf_alloc, onu_netdev_buf_free };

	/*@ #FAITHFUL-999zzzzm5 (#360): the oracle's init_module @.init.text+0x2c calls plain
	   `printk($LC10)` -- NOT a KERN_-prefixed one: the literal at .rodata.str1.4+0x1c4 starts
	   with 'F' (0x46) where every other message in that section carries a leading \x01<level>
	   byte, e.g. "\x013[onu_netdev]: no dev". So stock emits this banner at the default
	   loglevel, and pr_info forced it to <6>. Text and level both come from the binary.
	   #FAITHFUL-DEVIATION(print level info) (W684, DEVIATIONS B44): the level is ours again — KERN_INFO. The default level is WARNING on
	   6.12, and a version banner is not a warning. The text stays the oracle's. */
	printk(KERN_INFO ONU_NETDEV_DESC ", Version " ONU_NETDEV_VERSION
	       " (c) Copyright 2017, Intel Corporation - Testpatch GPONSW-3406 v H05\n");
	ret = platform_driver_register(&onu_netdev_driver);
	if (ret) {
		/*@ #FAITHFUL-PORT(W439): oracle init_module @.init.text+0x44 prints $LC11 =
		   "\x013[onu_netdev]: Error registering platform driver\n" (.rodata.str1.4+0x238) and
		   carries on, as we do. Ours printed "FALC(tm) ON Ethernet DriverError registering
		   platfom driver" -- no separator, and "platfom". */
		SW_ERR("Error registering platform driver\n");
	}
	/*@ #FAITHFUL-PORT(441): the oracle's init_module (.init.text, 132 B) is printk, platform_driver_register
	   (@0x34, failure logged @0x44 and NOT fatal) and net_buf_ops_register (@0x4c) — no platform device. The
	   platform_device_alloc/add that stood here moved to mod_onu's lan_netdev_os_init, i.e. to `onu lannoi`, where
	   the oracle creates the devices; with it went the W400 NET-05 "netdev init unwind" fix arm, whose
	   device no longer exists in this module. */
	ret =  net_buf_ops_register(&dev);	/*@ #FAITHFUL-PORT(473 netdev api): the oracle's name, @.init.text+0x4c */
	if (ret != 0) {
		/*@ #FAITHFUL-PORT(W439): oracle init_module, net_buf_ops_register's failure arm
		   @.init.text+0x54-0x70: `printk($LC12)` = "\x013[onu_netdev]: Error registering
		   net_buf_ops\n" (.rodata.str1.4+0x26c), platform_driver_unregister, and a LITERAL
		   `addiu $2,$zero,-0x13` -- -ENODEV, not the callee's code. Unreachable today
		   (net_buf_ops_register returns 0 on every path). */
		SW_ERR("Error registering net_buf_ops\n");
		platform_driver_unregister(&onu_netdev_driver);	/*@ @0x68 */
		return -ENODEV;					/*@ @0x70 */
	}

	return 0;
}

STATIC __attribute__((__noipa__)) void __exit onu_netdev_mod_exit(void)	/* noipa: gpon cpu0 island */
{
	SW_DBG("exit\n");

	/*@ #FAITHFUL-PORT (#219): drop our buffer ops out of mod_onu BEFORE anything else, so its
	   RX path cannot `jalr` into text that is about to be unloaded.
	   VERIFIED against the STOCK mod_onu_netdev.ko (unpacked/device_gpon_stack/.../3.10.49):
	   cleanup_module @0x08 is `jal net_buf_ops_register` with `move $4,$zero` in the DELAY
	   SLOT — a NULL argument, and it is the FIRST thing cleanup_module does, ahead of
	   platform_driver_unregister @0x1c.
	   ⚠ ORDER IS THE POINT. Unregistering the platform driver first would leave mod_onu
	   holding onu_netdev_buf_alloc/free for the whole teardown window. */
	net_buf_ops_register(NULL);

	/*@ #FAITHFUL-PORT(441): the device is mod_onu's now (onu_exit drops it); the oracle's cleanup_module is exactly
	   these two calls (@0x08, then the tail-jump to platform_driver_unregister @0x1c). Unbinding runs our remove(),
	   which unregisters and frees the netdevs. */
	platform_driver_unregister(&onu_netdev_driver);
}

/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): init and exit run on GPON_ISLAND_CPU — they register with mod_onu */
static long __init onu_netdev_init_on_island(void *arg)
{
	return onu_netdev_mod_init();
}

static int __init onu_netdev_mod_init_island(void)
{
	return (int)gpon_island_call(onu_netdev_init_on_island, NULL, "mod_onu_netdev init");
}

static long __exit onu_netdev_exit_on_island(void *arg)
{
	onu_netdev_mod_exit();
	return 0;
}

static void __exit onu_netdev_mod_exit_island(void)
{
	gpon_island_call(onu_netdev_exit_on_island, NULL, "mod_onu_netdev exit");
}

module_init(onu_netdev_mod_init_island);
module_exit(onu_netdev_mod_exit_island);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("Ralph Hempel <ralph.hempel@lantiq.com>");
MODULE_DESCRIPTION(ONU_NETDEV_DESC);
MODULE_VERSION(ONU_NETDEV_VERSION);

#endif				/* defined(LINUX) && !defined(ONU_SIMULATION) */
