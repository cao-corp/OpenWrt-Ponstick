/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_lct.h — ME 83 PPTP LCT UNI (the local craft-terminal port, omcid -g N) and the two LAN exception helpers it drives
 * (TASKS #375, the framework branch). Implementation + every stock2 VA: omcid_me_lct.c.
 *
 * DATA vs INFERENCE: ioctl ids = OUR driver's live drv_onu_abi751_tables.c GE() rows AND the literal stock2 loads (pool VAs
 * cited); the 16-byte LAN exception struct = the 7.5.1 ABI (GE size 16 — our 4.5.0-era DWARF gpe_lan_exception_cfg is 24 B,
 * its last two words igmp_* are NOT in 7.5.1's exchange) and the four words stock2 fills (@0x433258-0x433292).
 */
#ifndef OMCID_LCT_H
#define OMCID_LCT_H
#include "omcid.h"
#include "base/base.h"

/* FIO_GPE_LAN_EXCEPTION_CFG_SET / _GET: abi751 GE nr 71 (_IOW 16) / nr 72 (_IOWR in 4, out 16); stock2 pool 0x433254 /
 * 0x433250 (and 0x43329c / 0x433298) */
#define OMCID_IOC_GPE_LAN_EXC_CFG_SET 0x80100547u
#define OMCID_IOC_GPE_LAN_EXC_CFG_GET 0xc0100548u
struct gpe_lan_exception_cfg_751 {   /* 16 B (7.5.1) */
	u32 lan_port_index;
	u32 exception_profile;
	u32 uni_except_meter_id;
	u32 uni_except_meter_enable;
};

/* the LCT port's constants (DATA) */
#define OMCID_LCT_EXC_PROFILE   1u           /*@ `li a2,1` @0x43fd24: the exception profile the LCT port uses */
#define OMCID_LCT_EXC_MASK      0x10488000u  /* pool 0x43fd7c: the ingress exception bits set while unlocked */
#define OMCID_LCT_METER_RATE    0x007a1200u  /* pool 0x43fc8c: cir = pir (8,000,000 bytes/s) */
#define OMCID_LCT_METER_BURST   0x0003a980u  /* pool 0x43fc90: cbs = pbs (240,000 bytes) */
#define OMCID_LCT_METER_MODE    2u           /*@ `li v0,2` @0x43fb3c: gpe_meter_cfg.mode */
#define OMCID_LAN_EXC_NO_PORT   0xffu        /*@ `cmpi s1,255` @0x433210: profile only, no LAN-port leg */

/* stock2 0x4331bc: the exception profile `profile` read-modify-written (ingress (|set)&~clr, egress likewise), then — unless
 * lport is 0xFF — the LAN port's exception config re-read and its profile replaced. The last ioctl's result. */
int omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set,
				 u32 eg_clr);
/* stock2 0x433258: the LAN port's exception config re-read, its meter id and enable replaced. The last ioctl's result. */
int omci_api_lan_exception_meter_setup(struct omci_ctx *ctx, u8 lport, u32 meter, u32 enable);
/* stock2 omci_api_pptp_lct_uni_create 0x43fb20 / _update 0x43fcb8 / _destroy 0x43fd84 (their names: the debug strings
 * 0x48ebc4 / 0x48eb84 / 0x48eba4) */
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state);
int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id);

#endif
