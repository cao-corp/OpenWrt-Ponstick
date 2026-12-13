/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_event_interface.h
   This is the header file that defines the event interface.
*/
#ifndef _drv_onu_event_interface_h
#define _drv_onu_event_interface_h

#include "drv_onu_ploam_interface.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_gpe_interface.h"

#ifndef __PACKED__
#  if defined (__GNUC__) || defined (__GNUG__)
   /* GNU C or C++ compiler */
#    define __PACKED__ __attribute__ ((packed))
#  else
   /* Byte alignment adjustment */
#    pragma pack(1)
#    if !defined (_PACKED_)
#      define __PACKED__	/* nothing */
#    endif
#  endif
#  define __PACKED_DEFINED__
#endif

EXTERN_C_BEGIN
/** \addtogroup ONU_MAPI_REFERENCE
   @{
*/
/** \defgroup ONU_EVENT_API Event Interface

   This chapter describes the event interface of the driver. The event interface
   is used by the OMCI software to receive the downstream OMCI messages.
   In addition the information about PLOAM state changes and PLOAM messages
   could be recorded.

   @{
*/
/** magic number
*/
#define ONU_EVENT_MAGIC                            2
/* notification event ID's */
/** HW event received */
#define ONU_EVENT_HARDWARE                         0
/** PLOAM downstream message received */
#define ONU_EVENT_PLOAM_DS                         1
/** PLOAM upstream message received */
#define ONU_EVENT_PLOAM_US                         2
/** PLOAM final state machine - state change */
#define ONU_EVENT_STATE_CHANGE                     3
/** OMCI message received */
#define ONU_EVENT_OMCI_RECEIVE                     4
/** GTC Threshold Crossing Alarm */
#define ONU_EVENT_GTC_TCA                          5
/** GPE Threshold Crossing Alarm - GEM */
#define ONU_EVENT_GPE_TCA                          6
/** GPE Threshold Crossing Alarm - LAN */
#define ONU_EVENT_LAN_TCA                          7
/** Status change */
#define ONU_EVENT_GTC_STATUS_CHANGE                8
/** SCE FW breakpoint reached */
#define ONU_EVENT_SCE_BP_REACHED                   9
/** BWMAP trace was stopped */
#define ONU_EVENT_BWMAP_TRACE                      10
/** OMCI message sent */
#define ONU_EVENT_OMCI_SENT                        11
/** IOCTL trace */
#define ONU_EVENT_IOCTL_TRACE                      12
/** Link state change */
#define ONU_EVENT_LINK_STATE_CHANGE                13
/** 15 min interval end */
#define ONU_EVENT_15MIN_INTERVAL_END               14
/** Exception packet available */
#define ONU_EVENT_EXCEPTION_PACKET                 15
/** GPE Threshold Crossing Alarm - Bridge Counter */
#define ONU_EVENT_BRIDGE_TCA                       16
/** GPE Threshold Crossing Alarm - Bridge Port Counter */
#define ONU_EVENT_BRIDGE_PORT_TCA                  17

/*@* ONU_EVENT_ALARM -- id 18, THE ONE THE 4.5.0 HEADER SKIPPED.

    #FAITHFUL-999zzzzhp The oracle's event-name table is 22 entries at .rodata+0x185E0,
    bounded by `sltiu $2,$17,0x16' @0x21354 (ids 0..21), and resolving all 22 relocations
    gives id 18 = ALARM -- between BRIDGE_PORT_TCA (17) and TOD (19), both of which we
    already had. This header defined 0..17, 19, 20, 21: id 18 was simply missing, so no
    code of ours COULD raise an alarm event, because the constant did not exist.

    THE ORACLE'S EMITTER is at @0x21460, in the unnamed body after `onu_ploam_log'
    (32 B, ends 0x213fc -- bound it yourself):
      21450  addiu $6,$sp,0x10      a2 = &payload
      21454  addiu $5,$zero,0x12    a1 = 18            <- this constant
      21458  addiu $7,$zero,0x8     a3 = 8 (payload length, two words)
      2145c  sw    $3,0x10($sp)     payload word 0
      21460  jal   event_add
      21464    sw  $8,0x14($sp)     DELAY SLOT: payload word 1

    ⚠ THE PRODUCER IS STILL UNPORTED AND THAT IS TASK #283, NOT THIS PATCH. That body also
    keeps a per-id alarm flag at `ctrl+0x12f90' (`sb $5,0x2f90($7)' with `$5 ^= 1'), and we
    have neither the function nor the array -- `event_add' is called with 12 other ids in our
    tree and never with this one. This define is the WIRE VALUE, which is why it lands
    separately: an event id omcid may wait on is ABI, and adding it cannot break anything
    (the defines are explicit, so nothing shifts). It is not dead code being shipped to
    satisfy a check -- it is the ABI the producer will use. */
#define ONU_EVENT_ALARM                            18
/*@* LAN port loop detected — our own loop-detection probe frame came back on a UNI.
    #FAITHFUL-999z: the oracle raises this from onu_gpe_egress_cpu_port_handle @0x683d8 as
    `event_add(ctrl, 0x15, &logical_port, 1)` — `addiu $5,$zero,0x15` @0x683d0, payload one byte
    (`sb $2,0x58($sp)` @0x685e4 = the LOGICAL port index), length 1 in the DELAY SLOT @0x683dc.
    ⚠ 0x15 == 21, and this 4.5.0 header only went up to 17 — 7.5.1 extended the event space.
    ⚠ IDs 18, 19 and 20 are still UNMAPPED: this defines only the one the oracle demonstrably
    uses. Do not invent the gap; recover each from the binary when something needs it. */
/*@* Time-of-Day / NMEA sentence, raised once per PPS by the ToD thread.
    #FAITHFUL-PORT: recovered from the binary by a4_specs/W112 §4 — the oracle's ToD thread
    (anon@0x27A30) calls `event_add(ctrl, 0x13, &payload, 0x38)` with `addiu $5,$zero,0x13`
    @0x27b9c and the length 56 in the `jal`'s DELAY SLOT @0x27bb0. Payload is 56 B:
    {gps_week_sec, gps_week_masked, quality_a, quality_b, char nmea[40]}.
    ⭐ THIS FILLS ONE OF THE THREE GAPS THE COMMENT BELOW ASKED FOR. Ids 18 and 20 remain
    unmapped — recover each from the binary when something needs it, as instructed. */
#define ONU_EVENT_TOD                              19

/*@* LAN port init/teardown TRANSITION, raised by lan_port_cfg_set when a port's mode crosses
    the OFF boundary in either direction.
    #FAITHFUL-PORT (999zzzzc4, a4_specs/W170 §5): recovered from the binary exactly as the note
    above instructs. ⭐ THE ID IS BRACKETED BY TWO ANCHORS WE ALREADY HAD, which is what makes
    20 a measurement rather than an assumption: in the oracle's own event-name array the string
    `ONU_EVENT_LAN_PORT_INIT` sits immediately between `ONU_EVENT_TOD` (which we already define
    as 19) and `ONU_EVENT_LOOP_DETECT` (21). Payload is `{uint32_t pport, uint32_t flag}`,
    length 8; flag 1 on OFF -> non-OFF, flag 0 on non-OFF -> OFF, and NOTHING on a same-state
    re-set. ⚠ Nothing in mod_onu consumes it — `event_add` writes the global FIFO and the worker
    fans it out to each open handle under a `1 << id` subscription mask, so this is purely a
    USERLAND notification. It is ported because the oracle emits it, not because omcid reads it. */
#define ONU_EVENT_LAN_PORT_INIT                    20

#define ONU_EVENT_LAN_LOOP_DETECT                  21

/** ioctl trace buffer size */
#define ONU_IOCTL_TRACE_MAX_SIZE_BYTE              1024

/** Defines a struct for notifications towards the user space.
    The event might be extended by additional data. It's ensured that
    always one event consist of at least sizeof(struct onu_fifo_header) bytes.
*/
struct onu_fifo_header {
	/** Event ID.*/
	uint32_t id;
	/** Length of additional data.*/
	uint32_t len;
} __PACKED__;

/*@* Link state.

    🔴 #FAITHFUL-FIX(link state payload 20B) — THIS STRUCT WAS 12 BYTES AND 7.5.1's PAYLOAD IS 20.
    W222 section 2 decoded the oracle's ONU_EVENT_LINK_STATE_CHANGE field by field: event id 13,
    FIVE u32 words, and ALL 20 bytes written (no stack residue). We emitted only the first three,
    so stock's own `omcid` — which we run BYTE-IDENTICAL and cannot change — was handed a short
    event on every LAN link transition.

    THE ORACLE'S LAYOUT, each field with the store that writes it:
      +0x00 u32 port    LAN port index 0..3   (`sw $17,0x10($sp)` @0x486dc; bounded `sltiu $2,$17,0x4`)
      +0x04 u32 old     OLD link state        (`sw $20,0x14($sp)` @0x486e0, from the SNAPSHOT taken
                                               at 0x4864c-0x48674 BEFORE the status handler ran)
      +0x08 u32 new     NEW link state        (`sw $8,0x18($sp)`  @0x486e4, live `lw $8,0x78($18)`)
      +0x0c u32 speed   NEW speed             (`sw $3,0x1c($sp)`  @0x486e8, live `lw $3,0x80($18)`)
      +0x10 u32 duplex  NEW duplex            (`sw $2,0x20($sp)`  @0x486f0 — the jal's DELAY SLOT,
                                               live `lw $2,0x7c($18)`)

    ⛔⛔ THE ORDER TRAP, AND IT IS WHY THESE TWO FIELDS ARE ASSIGNED INDIVIDUALLY AND NEVER COPIED.
    In memory the per-port status block is [+0x78]=link, [+0x7c]=DUPLEX, [+0x80]=SPEED — and our own
    `struct lan_link_status` is `{up, duplex, speed}`, i.e. THE SAME ORDER. But the payload emits
    link, SPEED, DUPLEX: words 3 and 4 are SWAPPED relative to the source struct. A memcpy of the
    12-byte block after the two link words yields {port, old, new, duplex, speed} — right size,
    wrong fields, and NO SIZE CHECK WOULD NOTICE. W222 flags this explicitly; do not "simplify"
    the two assignments below into a copy.
    ⚠ Only the LINK word carries an old/new pair. The oracle's snapshot also holds the OLD duplex
    (sp+0x28) and OLD speed (sp+0x2c) and deliberately does NOT put them in the payload — so do not
    add old_speed/old_duplex "for symmetry". */
struct onu_link_state {
	/** Port number */
	uint32_t port;
	/** Old link state */
	uint32_t old;
	/** New (current) link state */
	uint32_t new;
	/** New (current) link speed — oracle payload word 3, from status +0x80 */
	uint32_t speed;
	/** New (current) duplex mode — oracle payload word 4, from status +0x7c */
	uint32_t duplex;
} __PACKED__;

/** Optional event FIFO data.
*/
union onu_fifo_opt_data {
	/** 32-bit word.*/
	uint32_t val32;
	/** PLOAM state.*/
	struct ploam_state_data_get state;
	/** GTC status.*/
	struct gtc_status status;
	/** PLOAM message.*/
	struct ploam_msg ploam_message;
	/** OMCI message.*/
	struct gpe_omci_msg omci_message;
	/** SCE breakpoint.*/
	struct sce_break_point sce_break_point;
#ifdef INCLUDE_CLI_DUMP_SUPPORT
	char onu_ioctl_trace[ONU_IOCTL_TRACE_MAX_SIZE_BYTE];
#endif
	/** Link state. */
	struct onu_link_state link_state;
} __PACKED__;

/** Defines a struct to access an complete event depending on the event ID.
*/
struct onu_fifo_data {
	/** Event header.*/
	struct onu_fifo_header header;
	/** Optional data.*/
	union onu_fifo_opt_data data;
} __PACKED__;

/** Defines event notification mask.
*/
struct onu_event_mask {
	/** Bitwise mask, see the event notification ID's.*/
	uint32_t val;
} __PACKED__;

/** Hardware event.
*/
struct onu_event {
	/** Event mask, see PLOAM_GTC_FRAME_SYNC etc.*/
	uint32_t event;
} __PACKED__;

/**
   Event FIFO access.

   This ioctl reads one element from the ONU driver event FIFO. The
   system call is non blocking.

   \param onu_fifo_header Pointer to \ref onu_fifo_header.

   \remarks The function returns an error code in case an error occurred.
            The error code is described in \ref onu_errorcode.

   \remarks Each device descriptor has his own FIFO. If the application isn't
            reading the FIFO fast enough the events might get lost.

   \code
   FD_ZERO(&rfds);
   FD_SET(fd, &rfds);

   while(1) {
      tv.tv_sec = 5;
      tv.tv_usec = 0;
      ret = select(fd + 1, &rfds, NULL, NULL, &tv);
      if (ret == -1) {
         fprintf(stderr, "ERROR: select error.\n");
         break;
      }
      if (ret == 0) {
         // no data within timeout
         continue;
      }
      if(FD_ISSET(fd, &rfds) == 0) {
         // not for us
         continue;
      }
      ret = ioctl(fd, FIO_ONU_EVENT_FIFO, (long)&ex);
      if (ret != 0) {
         fprintf(stderr, "ERROR: can't read version from device.\n");
         break;
      }
      if(ex.error == 1) {
         fprintf(stderr, "WARN: fifo overflow.\n");
      }
      if (ex.error >= 0 && ex.length >= sizeof(struct onu_fifo_header)) {
         switch(FifoData.header.id) {
            case ONU_EVENT_PLOAM_DS:
            fprintf(stdout, "PLOAM_DS: onu id - %x / %s\n",
               FifoData.ploam_message.onu_id,
			onu_msg_id2_string(FifoData.ploam_message.msg_id));
            break;
         }
      }
   }
   \endcode

   \return Return value as follows:
   - 0 if successful
   - An error code in case an error occurred.
*/
#define FIO_ONU_EVENT_FIFO   _IOR(ONU_EVENT_MAGIC, 200, struct onu_fifo_header)

/**
   Configure event FIFO handling.

   This ioctl enables the event FIFO for the given device descriptor. The
   system call is non blocking.

   \param onu_event_mask Pointer to \ref onu_event_mask.
*/
#define FIO_ONU_EVENT_ENABLE_SET   \
			_IOW(ONU_EVENT_MAGIC, 201, struct onu_event_mask)

/**
   Read event FIFO settings.

   This ioctl reads the event FIFO settings for the given device descriptor.
   The system call is non blocking.

   \param onu_event_mask Pointer to \ref onu_event_mask.
*/
#define FIO_ONU_EVENT_ENABLE_GET   \
			_IOR(ONU_EVENT_MAGIC, 202, struct onu_event_mask)

/*! @} */

/*! @} */

EXTERN_C_END
#ifdef __PACKED_DEFINED__
#  if !defined (__GNUC__) && !defined (__GNUG__)
#    pragma pack()
#  endif
#  undef __PACKED_DEFINED__
#  undef __PACKED__
#endif
#endif
