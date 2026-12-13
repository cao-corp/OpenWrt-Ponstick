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
#ifndef _INCLUDE_ONU_NETDEV_H_
#define _INCLUDE_ONU_NETDEV_H_

#define ONU_NETDEV_NAME         "onu_netdev"
#define ONU_NETDEV_DESC         "FALC(tm) ON Ethernet Driver"
/*@ #FAITHFUL-999zzzzm5 (#360): the ORACLE's banner literal is
   "FALC(tm) ON Ethernet Driver, Version 7.5.1.0 (c) Copyright 2017, Intel Corporation -
   Testpatch GPONSW-3406 v H05\n" at mod_onu_netdev.ko .rodata.str1.4+0x1c4 (readelf -x, bytes
   46 41 4c 43 ... 20 48 30 35 0a 00). This macro carried 4.5.0's "0.7.0". get_drvinfo already
   spells "7.5.1.0" out (.rodata.str1.4+0xc, oracle .text+0x44) -- after this change the two are
   one literal, which is also what the oracle has (its "7.5.1.0" appears once). */
#define ONU_NETDEV_VERSION      "7.5.1.0"

#undef CONFIG_ONU_NETDEV_DEBUG

/*@ #FAITHFUL-PORT(W439): THE MESSAGE PREFIX IS THE ORACLE'S LITERAL "[onu_netdev]: ", COLON INCLUDED.
   Every message the oracle mod_onu_netdev.ko prints carries it inside ONE .rodata.str1.4 literal --
   "\x013[onu_netdev]: no dev\n" @+0x188, "\x013[onu_netdev]: netif not running\n" @+0x1a0 (both
   onu_netdev_rx), "\x016[onu_netdev]: %s register failed, error=%d\n" @+0x138 and
   "\x013[onu_netdev]: init failed\n" @+0x168 (onu_netdev_probe), and the two init_module errors
   @+0x238/+0x26c. Ours printed "[%s] " with ONU_NETDEV_NAME as an argument: the same name WITHOUT
   the colon, so every one of these lines differed from stock in dmesg (small_ko_account.py, the
   per-group string set). The levels (\x013 = KERN_ERR, \x016 = KERN_INFO) were already right.
   SW_DBG is compiled out on both sides; it takes the same prefix so a debug build stays aligned. */
#ifdef CONFIG_ONU_NETDEV_DEBUG
#define SW_DBG(f, a...)          printk(KERN_INFO "[" ONU_NETDEV_NAME "]: " f, ## a)
#else
#define SW_DBG(f, a...)          do {} while (0)
#endif
#define SW_ERR(f, a...)          printk(KERN_ERR "[" ONU_NETDEV_NAME "]: " f, ## a)
#define SW_INFO(f, a...)         printk(KERN_INFO "[" ONU_NETDEV_NAME "]: " f, ## a)

#define ONU_TX_TIMEOUT           HZ*400

/*@ #FAITHFUL-111, CORRECTED BY 999zzzzp6 (#372): the 7.5.1 oracle mod_onu_netdev.ko names this
   device "host", the live stock unit shows `host` in /proc/net/dev, and our
   files/etc/config/{network,firewall} already refer to `host`, so "wan" left those references
   dangling. Do NOT revert to "wan".
   🔴 The parenthesis used to read «proven by its only five name strings: host/lct0/lct1/lct2/
   lct3». THERE ARE EIGHT, not five: `.rodata+0x174` in that module is an EIGHT-entry pointer
   array (eight R_MIPS_32 relocations against `.rodata.str1.4` at file offsets 0x174..0x190)
   resolving to host, lct0, lct1, lct2, lct3, exc, dbg, dbc at str1.4 +0x29c, +0x2a4, +0x2ac,
   +0x2b4, +0x2bc, +0x2c4, +0x2c8, +0x2cc. The five-string reading measured the strings the
   probe's WAN/LAN arms used, not the array, and the conclusion "host" is unaffected. */
#define ONU_NETDEV_NAME_WAN	"host"
#define ONU_NETDEV_NAME_LAN	"lct"
#define ONU_NETDEV_NAME_EXC	"exc"
/*@ #FAITHFUL-999zzzzp6: `.rodata.str1.4` +0x2c8 and +0x2cc, entries 6 and 7 of the name array. */
#define ONU_NETDEV_NAME_DBG	"dbg"
#define ONU_NETDEV_NAME_DBC	"dbc"

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: no per-UNI status mask any more (the oracle's priv is {dev, port,
   list node} at dev+0x3c0); the mask could only ever hold this netdev's own UNI bit (W613 §B N10). */
struct onu_netdev_if_priv {
	struct net_device *dev;
	unsigned int port_number;
	/*@ #FAITHFUL-DEVIATION(gpon cpu0 island), TASKS #535: frames sent from CPU1 wait here for CPU0 (in order); the
	   promiscuous switch, asked for in atomic context off CPU0, is applied by a work item on CPU0 */
	struct sk_buff_head island_txq;
	struct work_struct island_tx_work;
	struct work_struct island_promisc_work;
};

#endif				/* _INCLUDE_ONU_NETDEV_H_ */
