/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_event_interface.h
   Event interface used by the FALC(tm) ON Optic Driver.
*/
#ifndef _drv_optic_event_interface_h
#define _drv_optic_event_interface_h

#include "drv_optic_interface.h"

#ifndef __PACKED__
#  if defined (__GNUC__) || defined (__GNUG__)
   /* GNU C or C++ compiler */
#    define __PACKED__ __attribute__ ((packed))
#  else
   /* Byte alignment adjustment */
#    pragma pack(1)
#    if !defined (_PACKED_)
#      define __PACKED__        /* nothing */
#    endif
#  endif
#  define __PACKED_DEFINED__
#endif


EXTERN_C_BEGIN


/** \addtogroup MAPI_REFERENCE_EVENT Optical Interface Event Handler
   The optical interface software provides an event interface to signal status
   information to other software modules.
   @{
*/

/** \defgroup OPTIC_EVENT_API Optical Event Interface
   Interface to signal events between the optical interface software and other
   software components.
   @{
*/

/* Message types for the notification FIFO.*/
#define OPTIC_FIFO_EXIT                 0
#define OPTIC_FIFO_STATE_CHANGE         1
#define OPTIC_FIFO_TABLE_REQUEST        2
#define OPTIC_FIFO_BOSA_DUALLOOP        3
#define OPTIC_FIFO_ALARM                4
#define OPTIC_FIFO_TIMESTAMP            5
/*@* ⛔ OURS-ONLY, AND NO LONGER POSTED BY ANYTHING (W67 F5).  It existed to carry one bit — "the
    loop mode just changed, restart the servo" — out of band, by choosing a second event id.
    7.5.1 posts only id 3 and carries that bit in `optic_control.loop_restart` (oracle
    ctrl+0x918) instead.  Kept as a `#define` because removing it renumbers nothing and the
    oracle's own meaning for id 6, if it has one, is not yet known: ids 5, 7 and 8 are
    verified, 6 is not.  ⚠ Do not wire a new producer to it. */
#define OPTIC_FIFO_BOSA_DUALLOOP_TRUE   6
/*@* TX_DISABLE pin-level notification (7.5.1; `name_source = inferred`).
    ⚠ THE ID IS VERIFIED, THE NAME IS NOT. Sole writer is optic_isr_tx_disable @0x1a670
      (`addiu $6,$zero,0x7`), payload = ONE u32 holding optic_gpio_get(tx_disable_pin), len 4,
      emitted only when a TX_DISABLE pin is configured. That gating is the evidence for the name.
    ⚠ Do not confuse it with OPTIC_FIFO_TX_FAULT (8): 7 carries the PIN LEVEL sampled in the
      hardirq, 8 carries a TX-FAULT state change. Different pins, different events, adjacent ids —
      exactly the shape that gets transcribed one off. */
#define OPTIC_FIFO_TX_DISABLE           7
/*@* TX-fault state notification (7.5.1 addition; `name_source = inferred`).
    ⚠ THE ID IS VERIFIED, THE NAME IS NOT.  The oracle writes control id **8** with a
      single u32 payload from exactly TWO sites, and BOTH are gated on
      `optic_control+0x778 != 0xFF` (= tx_fault_pin configured):
        · optic_bosa_tx_enable @0xf5b0 — payload **0** (fault cleared / TX coming up)
        · optic_bosa_tx_isr    @0x13ab8 — payload **1** (bit 15 or bit 27 just ROSE)
      That gating is the evidence for the name: the message is only ever emitted when a
      TX-FAULT pin exists to report about.
    ⚠ ids 7 and 9+ are unmapped — do not assume this is the last one. */
#define OPTIC_FIFO_TX_FAULT             8

/** Optical interface state definitions. */
enum optic_statetype {
	/** Boot in progress. */
	OPTIC_STATE_BOOT,
	/** Initialization in progress. */
	OPTIC_STATE_INIT,
	/** Configuration in progress. */
	OPTIC_STATE_CONFIG,
	/** Table initialization in progress. */
	OPTIC_STATE_TABLE_INIT,
	/** Table calculation in progress. */
	OPTIC_STATE_TABLE_CALC,
	/** No operation mode selected. */
	OPTIC_STATE_NOMODE,
	/** reset in progress. */
	OPTIC_STATE_RESET,
	/** Mode changing in progress. */
	OPTIC_STATE_MODECHANGE,
	/** Calibration in progress. */
	OPTIC_STATE_CALIBRATE,
	/** Running. */
	OPTIC_STATE_RUN,
	/** Measurement in progress. */
	OPTIC_STATE_MEASURE,
	/** RESTART because of PLL not correctly reset */
	OPTIC_STATE_PLL_ERROR,
};

/**
   Defines a structure for notifications towards the user space.
   The event might be extended by additional data. It's ensured that
   always one event consist of at least sizeof(OPTIC_fifoHeader_t) bytes.
*/
struct optic_fifo_header {
	/** Event ID
	The event ID should be one of the values listed below,
	- \ref OPTIC_FIFO_STATE_CHANGE
	- \ref OPTIC_FIFO_TABLE_REQUEST
	*/
	uint32_t id;
	/** Length of additional data */
	uint32_t len;
};

/** Event FIFO handling. */
union optic_fifo_payload {
	/** Optical interface state. */
	enum optic_statetype state;
	/** Table to request. */
	enum optic_tabletype table;
	/** Optical interface alarm. */
	enum optic_irq alarm;
	/** Time stamp. */
	uint32_t time;
	/*@* #FAITHFUL-999zzzzd6 — the TX_DISABLE pin level carried by OPTIC_FIFO_TX_DISABLE (7).
	    Our producer already writes it (drv_optic_linux.c:1691-1696, `uint32_t level =
	    optic_gpio_get(tx_disable_pin)`, len 4); until now nothing CONSUMED it.
	    ⚠ ABI-neutral: every member of this union is already 4 bytes, so adding this one
	    changes neither sizeof nor any offset. */
	uint32_t pin_level;
};

/**
   Defines a structure to access a complete event depending on the event ID.
*/
struct optic_fifo_data {
	/** Event header. */
	struct optic_fifo_header header;
	/** Event data. */
	union optic_fifo_payload data;
} __PACKED__;


/* Magic number: drv_optic_interface.h */

/**
   Event FIFO access.

   This ioctl reads one element from the optic driver event FIFO. The
   system call is non blocking.

   \param optic_fifo_data Pointer to \ref optic_fifo_data.

   \remarks The function returns an error code in case an error occurred.
            The error code is described in \ref optic_errorcode.

   \remarks Each device descriptor has his own FIFO. If the application isn't
            reading the FIFO fast enough the events might get lost.

   \example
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
      ret = ioctl(fd, FIO_OPTIC_EVENT_FIFO, (long)&ex);
      if (ret != 0) {
         fprintf(stderr, "ERROR: can't read version from device.\n");
         break;
      }
      if (ex.error == 0 && ex.length >= sizeof(OPTIC_fifoHeader_t)) {
         switch(FifoData.header.id) {
            case OPTIC_FIFO_PLOAM_DS:
            fprintf(stdout, "PLOAM_DS: onu id - %x / %s\n",
               FifoData.ploamMessage.onu_id, OPTIC_MsgId2String(FifoData.ploamMessage.msg_id));
            break;
         }
      }
   }

   \return Return value as follows:
   - 0 if successful
   - An error code in case an error occurred.
*/
#define FIO_OPTIC_EVENT_FIFO _IOR(OPTIC_EVENT_MAGIC, 0, struct optic_fifo_data)

/**
   Configure event FIFO handling.

   This ioctl enables the event FIFO for the given device descriptor.
   The system call is non-blocking.

   \param enum optic_activation Pointer to \ref optic_edable.
*/
#define FIO_OPTIC_EVENT_SET  _IOW(OPTIC_EVENT_MAGIC, 1, enum optic_activation)

/**
   Read event FIFO settings.

   This ioctl read the event FIFO settings for the given device descriptor.
   The system call is non blocking.

   \param enum optic_activation Pointer to \ref optic_edable.
*/
#define FIO_OPTIC_EVENT_GET  _IOR(OPTIC_EVENT_MAGIC, 2, enum optic_activation)

/*@* TX_DISABLE / TX_FAULT GPIO assignment (7.5.1 event slots 3 and 4).
    ⚠ THE WIRE TYPE IS uint32_t AND THE DRIVER STORAGE IS uint8_t, and that narrowing is the
      ORACLE'S OWN: optic_pin_cfg_set reads both words with `lwl/lwr` (so the payload is
      unaligned => packed) and then does `andi $19,$2,0xff` / `andi $18,$17,0xff` before
      storing with `sb`. Declaring these uint8_t here would be a wire-ABI defect; declaring
      the ctrl fields uint32_t would be the mirror one. See optic_control.tx_fault_pin.
    ⚠ ORDER IS tx_disable FIRST. Both the oracle's usage[] text and optic_pin_cfg_get's own
      stores agree: `swl/swr` of ctrl+0x779 (tx_disable) to param+0, then ctrl+0x778
      (tx_fault) to param+4. */
struct optic_pin_config {
	/** TX_DISABLE GPIO number, or OPTIC_PIN_UNUSED (255) */
	uint32_t tx_disable_pin;
	/** TX_FAULT GPIO number, or OPTIC_PIN_UNUSED (255) */
	uint32_t tx_fault_pin;
} __PACKED__;

/*@*
   Assign the TX_DISABLE and TX_FAULT GPIOs.

   \remarks 7.5.1 event slot 3, oracle id 0x8008dc03 => _IOW, 8 bytes in.
   ✅ THE HANDLER IS PORTED AND THE ROW CARRIES IT — corrected 2026-09-02.  This block used to
      read "THE HANDLER IS NOT PORTED YET, so this row carries id-only (see the table). Its
      chain is three deep and the leaf is absent … Landing it is the next patch".  That patch
      landed and nothing rewrote this.  Measured:
        · event_function_table slot 3 is `TE1in (FIO_OPTIC_PIN_CFG_SET,
          sizeof(struct optic_pin_config), optic_pin_cfg_set)` — a real handler, not id-only,
          and slot 4 likewise carries optic_pin_cfg_get.
        · All three links of the chain are DEFINED in our build: optic_pin_cfg_set (332 B),
          optic_irq_tx_disable_init (called 2x by it, the oracle's own count) and
          optic_isr_tx_disable.
      ⚠ optic_isr_tx_disable has NO R_MIPS_26 caller on EITHER side — it is installed as an
        IRQ handler through an address-taken reference, so a callee-set probe reads it as
        uncalled on the oracle too.  That symmetry is the evidence it is wired, not a gap.
*/
#define FIO_OPTIC_PIN_CFG_SET _IOW(OPTIC_EVENT_MAGIC, 3, struct optic_pin_config)

/*@*
   Read back the TX_DISABLE and TX_FAULT GPIO assignment.

   \remarks 7.5.1 event slot 4, oracle id 0x4008dc04 => _IOR, 8 bytes out.
*/
#define FIO_OPTIC_PIN_CFG_GET _IOR(OPTIC_EVENT_MAGIC, 4, struct optic_pin_config)

/*@* 7.5.1 event_function_table row count (oracle: .rodata+0x1710, 140 B = 5 x 28). */
#define OPTIC_EVENT_MAX 5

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
