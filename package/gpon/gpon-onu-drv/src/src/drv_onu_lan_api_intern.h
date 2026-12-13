/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_lan_api_intern.h
*/
#ifndef _drv_onu_drv_lan_api_intern_h
#define _drv_onu_drv_lan_api_intern_h

#include "drv_onu_std_defs.h"

EXTERN_C_BEGIN

#ifndef SWIG

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_LAN_INTERNAL Ethernet Interface
   @{
*/

/** WAN Port Number*/
#define ONU_NET_NETDEV_WAN_PORT		0
/** LAN Port#0 Number*/
#define ONU_NET_NETDEV_LAN0_PORT	1
/** LAN Port#1 Number*/
#define ONU_NET_NETDEV_LAN1_PORT	2
/** LAN Port#2 Number*/
#define ONU_NET_NETDEV_LAN2_PORT	3
/** LAN Port#3 Number*/
#define ONU_NET_NETDEV_LAN3_PORT	4
/** WAN/LAN Exception Port Number*/
#define ONU_NET_NETDEV_EXC_PORT		5
/*@* Maximum netdev ports — the number of NET DEVICES the netdev module creates.
    #FAITHFUL-999zzzzp6 (#372): EIGHT, and that is now MEASURED rather than assumed. */
#define ONU_NET_MAX_NETDEV_PORT		8

/*@* #FAITHFUL-999zzzzp6 (#372) — 🔴 THIS BLOCK USED TO SAY «⛔ DO NOT RAISE THIS TO 8 … slot 6 is
    the port-70 TAP/CLONE target and slot 7 is the class-2 (pdu[2]==0xFE) sink — NEITHER IS A
    NETDEV … nothing in [the oracle] says there are 8 netdevs.» THAT ABSENCE CLAIM IS REFUTED, by
    three independent measurements, and the count IS 8:
      1. `mod_onu_netdev.ko` `.rodata+0x174` is an array of EIGHT `.rodata.str1.4` pointers
         (eight R_MIPS_32 relocations at file offsets 0x174..0x190) resolving to
         "host" "lct0" "lct1" "lct2" "lct3" "exc" "dbg" "dbc" (str1.4 +0x29c/+0x2a4/+0x2ac/
         +0x2b4/+0x2bc/+0x2c4/+0x2c8/+0x2cc). Its probe @0x370 bounds `pdev->id` with
         `sltiu $2,$17,0x8` @0x38c, indexes that array with `sll $2,$17,0x2` @0x3a0, strcpy's the
         name into `dev->name` (@0x3d0-0x3e0) and calls `register_netdev` @0x4a8. So it creates
         ONE netdev per platform-device id, for ids 0..7, ALL EIGHT NAMED.
      2. `mod_onu`'s `lan_netdev_os_init` @0x4d9a0 is what supplies those ids. Its loop runs
         `i = 0..7` (`slti $2,$20,0x8` @0x4dc74/0x4dca8 with `$20 = i + 1`) and calls
         `platform_device_alloc($LC113, i)` @0x4db58 with `move $5,$16` — id = i. The only skips
         are the FOUR LAN rows, gated on `net_lan_max_port_get()`: i==1 needs max>=1 (`beqz $4`
         @0x4dad8), i==2 needs max>=2 (`sltiu $2,$5,0x2` @0x4daf4), i==3 max>=3, i==4 max>=4.
         `bne $16,$2(=4)` @0x4db28 falls straight through to the allocation for i in {0,5,6,7} —
         **`host`, `exc`, `dbg` and `dbc` are created UNCONDITIONALLY.**
      3. `onu_net_status_ani` @0x68034 and `_uni` @0x680d0 walk the descriptor table from
         `.rodata+0x1E2A8` to `.rodata+0x1E3A8` in steps of 0x20 — exactly 8 rows — and dispatch
         through `onu_control+0xFD7C + slot*8`, the same 8-slot array `net_cb_list_register`
         @0x679c8 bounds with `slti $2,$4,0x8`. One array, one count.
    ⭐ WHAT THE OLD NOTE GOT RIGHT AND WHY THE r123 FAILURE STILL HAPPENED: raising this constant
    ALONE is still wrong. `onu_netdev_probe` creates a device per index and its name `switch` had
    no arm for 6 or 7, so the `default: err = -1` fired, `[onu_netdev] init failed`, lct0 never
    appeared and cleanup `unregister_netdev`'d a device that was never registered. The defect was
    the MISSING ARMS, not the count; 999zzzzp6 adds both arms in the same patch. The lesson
    survives verbatim — ⇒ **before widening a constant, enumerate its consumers** — only its
    example changes.
    ⚠ Slot 6 `dbg` and slot 7 `dbc` keep their existing names here because the RX side does use
    them the way the old note described: `onu_gpe_egress_cpu_port_handle` reaches slot 7 only
    through the class-2 test (`$2 = 0xfe` @0x683f0, `lbu $3,0x2($21)` / `bne` @0x683f4-0x683f8,
    then `$3 = 7` @0x68450 in the `j 0x68524` delay slot), and reaches slot 6 from nowhere at
    all — `dbg` is TX-only in 7.5.1 too. */
#define ONU_NET_NETDEV_TAP_PORT		6
#define ONU_NET_NETDEV_FE_PORT		7
#define ONU_NET_MAX_CB_SLOT		8

/*@*
   Receive buffer descriptor.

   #FAITHFUL-600: the 7.5.1 oracle's net_buf is FOUR words, not three. Verified
   against mod_onu.ko onu_gpe_egress_cpu_port_handle (0x681a8), whose stack
   net_buf lives at $sp+0x48:
       $sp+0x48 -> skb   (+0x00)
       $sp+0x4c -> data  (+0x04)
       $sp+0x50 -> len   (+0x08)
       $sp+0x54 -> off   (+0x0c)   <-- was MISSING here
   and against mod_onu_netdev.ko's allocator (.text+0x53c), which writes
   +0x00/+0x08/+0x0c/+0x04 in that order and zeroes +0x0c.

   The oracle NEVER advances ->data. Header stripping is expressed as
       len -= strip;  off += strip;
   (mod_onu.ko 0x68504-0x68514) and the netdev RX side then consumes it as
       skb_put(skb, len + off);  ...  if (off) skb_pull(skb, off);
   (mod_onu_netdev.ko 0x888 / 0x8bc). Carrying `off` instead of moving `data`
   is what makes the oracle's unconditional 802.1Q probe land where it does --
   see the comment in onu_netdev_rx(). */
struct net_buf {
	void *skb;
	uint8_t *data;
	uint32_t len;
	uint32_t off;
};

typedef int (*onu_net_rx_cb_t) (void *handle, struct net_buf *buf);
typedef int (*onu_net_status_cb_t) (void *handle, const uint8_t link_up);

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994, W597 §13/§21/§22. 7.5.1's callback registration is a TWO-word entry
   {net_dev, ops*} (net_cb_list_register @0x679c8 copies two words to ctrl+0xFD7C+8*port) whose ops TABLE holds the receive
   callback at [0] (onu_gpe_egress_cpu_port_handle @0x68548/0x68620) and the link-status callback at [1], called with TWO
   arguments (net_dev, status & 0xff) by onu_net_status_ani @0x6805c AND onu_net_status_uni @0x68104 alike. The oracle
   netdev registers one table for every row (.rodata+0x16c = {rx, link_set}). Until this patch ours flattened the table into
   a 16-byte {net_dev, cb[3]} with separate LAN (3-argument) and WAN slots, so a stock mod_onu_netdev could not work against
   our mod_onu or vice versa. */
struct net_cb_ops {
	onu_net_rx_cb_t rx;		/* ops[0] */
	onu_net_status_cb_t status;	/* ops[1] */
};

struct net_cb {
	void *net_dev;			/* +0 */
	const struct net_cb_ops *ops;	/* +4 */
};

typedef int (*onu_net_buf_alloc_t) (const uint32_t len, struct net_buf *buf);
typedef void (*onu_net_buf_free_t) (struct net_buf *buf);

/*@*
   Buffer operations the netdev module registers with the ONU driver.

   #FAITHFUL-600: the oracle registers TWO ops, not one. mod_onu_netdev.ko
   init_module builds a two-word struct on the stack --
       $sp+0x10 = .text+0x53c  (alloc)
       $sp+0x14 = .text+0x154  (free)
   -- and passes it to net_buf_ops_register(); cleanup_module calls
   net_buf_ops_register(NULL). Only `alloc` was ever ported, so EVERY
   non-delivery path in onu_gpe_egress_cpu_port_handle() leaked an skb. */
struct net_dev {
	onu_net_buf_alloc_t onu_net_buf_alloc;
	onu_net_buf_free_t onu_net_buf_free;
};

/**
   Register a callback list for the specified Netdev port number.

   \note The callback will be called in interrupt context.

   \param netdev_port   Netdev port number
   \param list       	Callback list.

   \return
   - -1 error
   - 0 success
*/
/* ⚠ FORWARD DECLARATION REQUIRED. This header never mentions `struct onu_control` otherwise, so
   without this line C scopes a NEW incomplete `struct onu_control` to the prototype below and every
   caller gets "passing argument 1 from incompatible pointer type". Measured while writing 999zzzv4.
   drv_onu_lan_api.h does not need it because it already uses the type earlier. */
struct onu_control;

/*@ #FAITHFUL-PORT lan_phy_led_c_set = the oracle's phy_led_c_set @0x42030 (W108 SS6).
   Declared HERE, not in drv_onu_lan_api.h, because this is the lan header drv_onu_gpe.c already
   includes and its only caller (lan_port_common_led_cfg_set) lives there. External linkage for
   that reason alone; the three return-0 gates and the two MMD 0x1F writes are documented at the
   definition in drv_onu_lan.c. */
/*@ #FAITHFUL-PORT: the oracle's phy_eee_status_get output, 10 bytes (W108 §7.3, confirmed by
   W110 §11.3 from the reader's side). ⛔ THE HOLE AT +5 IS DELIBERATE — it keeps every
   displacement and sizeof matching the oracle, and the two u16s are stored with an aligned `sh`,
   so this struct must NOT be packed. */
struct lan_eee_status {
	uint8_t  phy_txclk;		/* +0x00, MMD 3.0x01 bit 6  */
	uint8_t  phy_rx_ind;		/* +0x01, bit 8             */
	uint8_t  phy_tx_ind;		/* +0x02, bit 9             */
	uint8_t  phy_rx_rcvd;		/* +0x03, bit 10            */
	uint8_t  phy_tx_rcvd;		/* +0x04, bit 11            */
	uint8_t  _hole;			/* +0x05, never written, never read */
	uint16_t eee_capability;	/* +0x06, MMD 3.0x14 raw    */
	uint16_t wake_err_cnt;		/* +0x08, MMD 3.0x16 raw    */
};

enum onu_errorcode lan_phy_eee_status_get(struct onu_control *ctrl,
					  const int8_t phy_addr,
					  struct lan_eee_status *out);

/*@ #FAITHFUL-PORT lan_phy_led_i_set = the oracle's phy_led_i_set @0x4217c (W108 §7).
   ⛔ `phy_addr == -1` returns -6006 HERE and 0 in the c-variant below — deliberate in 7.5.1. */
enum onu_errorcode lan_phy_led_i_set(struct onu_control *ctrl,
				     const int8_t phy_addr,
				     const uint32_t lan_led_index,
				     const uint32_t on,
				     const uint32_t slow_blink,
				     const uint32_t fast_blink,
				     const uint32_t pulse);

enum onu_errorcode lan_phy_led_c_set(struct onu_control *ctrl,
				    const int8_t phy_addr,
				    const uint32_t scan,
				    const uint32_t nacs,
				    const uint32_t complex_blink,
				    const uint32_t slow_blink_freq,
				    const uint32_t fast_blink_freq);

int net_cb_list_register(const uint8_t netdev_port, struct net_cb *list);

/*@* 7.5.1's net_buf_ops_register @0x67b04 (exported under this name; ours was net_dev_register): registers the netdev's
    two buffer ops, NULL deregisters. */
int net_buf_ops_register(struct net_dev *dev);

/*@* 7.5.1's net_is_port_up @0x67b44 (exported; the oracle netdev's open calls it): 1 when the netdev port's link is up. */
int net_is_port_up(const int netdev_port);

/*@* 999zzzq: set the MAC of ONE LAN port — the oracle's net_mac_set @0x67ee0. Returns 0 on
    success, 0 ALSO when GPE is not initialised, and -1 on a bad port. */
int net_mac_set(uint32_t netdev_port, const uint8_t *mac);

/*@* 999zzzq: enable/disable promiscuous mode for one LAN port by setting bit 0 of exception
    profile 1's ingress mask, saving/restoring the previous mask. The oracle's
    net_lan_promisc_mode_enable @0x67a0c. Returns -1 when GPE is not initialised. */
int net_lan_promisc_mode_enable(uint32_t netdev_port, uint8_t enable);

/** \todo add description
*/
uint8_t net_lan_max_port_get(void);

/** \todo add description
*/
int net_port_get(const uint8_t uni);

/** \todo add description
*/
int net_uni_get(const uint8_t netdev_port);

/*@* #FAITHFUL-999zzzzu9: the oracle's ANI status walk (W356 §2) -- see drv_onu_lan.c. */
int onu_net_status_ani(const uint8_t status);

/*@* #FAITHFUL-999zzzzv8: the oracle's UNI status walk onu_net_status_uni @0x6809c (W379 item 2) -- see drv_onu_lan.c. */
int onu_net_status_uni(const uint8_t port, const uint8_t status);

/**
   Enable Rx interrupt for the specified Netdev port number.

   \param netdev_port   Netdev port number
   \param enable     	If true the RX interrupt will be enabled.

   \return
   - -1 error
   - 0 success
*/
int net_rx_enable(const uint8_t netdev_port, const bool enable);

/**
   Retrieve received Ethernet PDU information.

   \param cpu_egress_port	CPU egress port number
   \param info			PDU info

   \return
   - -1 error
   - 0 success
*/
int net_pdu_info_get(const uint8_t cpu_egress_port, struct onu_pdu_info *info);

/**
   Write an Ethernet frame to the specified Netdev port. This function use
   the packet engine.

   \param netdev_port   Netdev port number
   \param plen       	data length
   \param data       	Ethernet frame (not padded, no FCS)

   \return
   - -1 error
   - 0 success
*/
int net_pdu_write(const uint8_t netdev_port, const uint32_t plen,
		  const uint8_t *data);

/**
   Read an Ethernet frame. This function use the packet engine.

   \param info       PDU info
   \param data       Ethernet frame (not padded, no FCS)

   \return
   - -1 error
   - 0 success
*/
int net_pdu_read(const struct onu_pdu_info *info, uint8_t *data);

/*! @} */

/*! @} */

#endif /* SWIG */

EXTERN_C_END

#endif
