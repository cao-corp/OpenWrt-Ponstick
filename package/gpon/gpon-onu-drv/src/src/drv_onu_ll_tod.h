/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifndef _drv_onu_tod_h
#define _drv_onu_tod_h

/** \addtogroup ONU_LL_REFERENCE GPON Low-level Functions
   @{
*/

/** \addtogroup ONU_LL_TOD Time Of Dat Low-level Functions

   Low-level functions to control the Time Of Day (TOD).
   @{
*/

/* ***************************************************************************/

#define TOD_RLDNS_LO_FREQ	(31104UL)	/* 10kHz*/
#define TOD_RLDNS_LO_FREQ_SCALE	(100000UL)
#define TOD_RLDNS_HI_STEP	(100000UL)	/* ns*/

#define TOD_NSEC		(1000000000UL)	/* ns*/
#define TOD_USEC		(1000000UL)	/* us*/
#define TOD_MSEC		(1000UL)	/* ms*/

#define TOD_GTC_DS_DEL_SCALE	(100000UL)
#define TOD_GTC_DS_DEL_DIV	(248832UL)

/** Structure for the TOD reload
*/
struct tod_reload {
	/** Reload seconds */
	uint32_t sec;
	/** Reload nseconds High part */
	uint16_t nsec_high;
	/** Reload nseconds Low part */
	uint16_t nsec_low;
};

/*@* Structure filled by tod_reload_hw_get() — the RELOAD REGISTERS AS READ BACK.

    #FAITHFUL-PORT (task #68, patch 920): the 12-byte struct the oracle's
    tod_reload_get@0x6719c fills. Offsets are the oracle's:
        +0x00 sec        (u32) <- register tod+0x14 rlds
        +0x04 nsec_high  (u16) <- bits 16..29 of tod+0x10 rldns
        +0x06 nsec_low   (u16) <- bits  0..14 of tod+0x10 rldns
        +0x08 sfcc       (u32) <- register tod+0x18 sfcc
    Naturally aligned; the oracle uses plain sw/sh, not swl/swr, so no packing.

    ⚠ This is NOT struct tod_reload above, and the difference is not cosmetic:
    tod_reload is the input to our computation-direction tod_reload_get() and has
    no sfcc member. See the NAME COLLISION banner in drv_onu_ll_tod.c. */
struct tod_reload_hw {
	/** Reload seconds, from the RLDS register */
	uint32_t sec;
	/** Reload nanoseconds, high part: RLDNS bits 16..29 (14 bits) */
	uint16_t nsec_high;
	/** Reload nanoseconds, low part: RLDNS bits 0..14 (15 bits) */
	uint16_t nsec_low;
	/** Superframe counter, from the SFCC register */
	uint32_t sfcc;
};

/*@* The TOD sync shadow — what was last handed to gpe_tod_sync_set.

    #FAITHFUL-PORT (task #68, patch 920): the oracle's 16-byte .bss+0x2CEE0 object,
    read by tod_sync_get@0x66dbc and written ONLY by tod_reload_update@0x66e3c
    (⚠ this used to read "which we have not ported"; ✅ CORRECTED 2026-09-02: it IS ported (816 B, 3 callers — fsm_o5_rng_adj, fsm_o5_rng_time_handle, gpe_tod_sync_set).
     See the shadow comment in drv_onu_ll_tod.c).

    ⭐ FOUR words, not five: struct gpe_tod_sync has five u32 fields, but
    tod_extended_seconds is absent here because both oracle getters hardcode that
    output field to 0 instead of storing it. The size is corroborating evidence. */
struct tod_sync_shadow {
	/** Multiframe counter, as last set */
	uint32_t multiframe_count;
	/** Time of Day seconds, as last set */
	uint32_t tod_seconds;
	/** Time of Day nanoseconds, as last set */
	uint32_t tod_nano_seconds;
	/** Time of Day offset in picoseconds, as last set. SIGNED — the oracle's own
	    CLI help declares this field int32_t. */
	int32_t tod_offset_pico_seconds;
};

/** Stricture to specify TOD correction values
*/
struct tod_corr {
	/** Variable downstream synchronization delay.
	    Contains the PSYNC Delay in range from 0 to 31.
	    This value represents the Delay of the MSB Bit of the PSYNC Word in
	    the 32 Bit Data In Word. */
	uint8_t gtc_ds_delay;
};

/** Initialize TOD (write CFG register)

    \param intdel	Selects the delay of the delayable interrupt with
			respect to the rising edge of the pps signal in
			multiples of 100us.
    \param pw		Selects the pulsewidth of the pps-signal in multiples
			of 100us.
*/
void tod_init(const uint16_t intdel, const uint16_t pw);

/** Enable/disable the Free Running mode

    \param enable	enable/disable Free Running Mode
*/
void tod_frm_enable(const bool enable);

/** Set the Superframe Counter Compare register

    \param val		counter value
*/
void tod_sfcc_set(const uint32_t val);

/** Get the Superframe Counter Compare register

    \return counter value
*/
uint32_t tod_sfcc_get(void);

/** Set Seconds Reload Register

    \param val		reload value
*/
void tod_rlds_set(const uint32_t val);

/** Get Seconds Reload Register

    \return reload value
*/
uint32_t tod_rlds_get(void);

/** Set Nanoseconds Reload Register

    \param high		high part value, bits 29:16
    \param low		high part value, bits 14:0
*/
void tod_rldns_set(const uint16_t high, const uint16_t low);

/** Get Nanoseconds Reload Register

    \return Nanoseconds Reload Register
*/
uint32_t tod_rldns_get(void);

/*@ #FAITHFUL-PORT: tod+0x20 / tod+0x24 raw counter reads. No arguments, no error return,
   value through the return register. EXPORT_SYMBOL'd to match 7.5.1, which exports both and
   has no in-tree consumer for either. See drv_onu_ll_tod.c for the do-not-add-a-trigger note. */
uint32_t tod_tcns_get(void);
uint32_t tod_tcs_get(void);

/*@* Convert an already-split (RLDNSHI, RLDNSLO) pair to nanoseconds.

    #FAITHFUL-PORT (task #68, patch 920): oracle tod_hilo2nsec@0x66d50 (108 B).
    Computes  (hi & 0xffff) * 100000 + ((lo & 0xffff) * 100000) / 31104,
    i.e. hi in units of 100 us plus lo in GPON byte-times (100000/31104 =
    3.21502057613 ns each, which is 8 bits at 2.48832 Gbit/s). Full derivation of
    the oracle's magic multiply, and the three independent confirmations of both
    constants, are in the function's header comment.

    ⚠ ARGUMENT ORDER IS (hi, lo) AND GETTING IT BACKWARDS SILENTLY CORRUPTS EVERY
    TIMESTAMP. A banked draft of this port had (lo, hi). Settled from the oracle's
    own register usage: gpe_tod_sync_status_get loads a0 from reload+0x04 (the HI
    halfword, lhu @0x24c88) and a1 from reload+0x06 (the LO halfword, lhu @0x24c94)
    — and the semantics agree, since it is `hi` that carries the larger scale.

    \param hi		RLDNSHI, bits 16..29 of the RLDNS register
    \param lo		RLDNSLO, bits  0..14 of the RLDNS register

    \return Nanoseconds
*/
uint32_t tod_hilo2nsec(const uint32_t hi, const uint32_t lo);

/*@* Read the TOD reload registers back out of the hardware.

    #FAITHFUL-PORT (task #68, patch 920): oracle tod_reload_get@0x6719c (172 B).
    ⚠⚠ DO NOT CONFUSE WITH tod_reload_get() BELOW, WHICH IS A DIFFERENT FUNCTION
    ENTIRELY — ours computes reload fields FROM a time value and reads no register;
    this one READS THE REGISTERS. The oracle calls this one `tod_reload_get`; the
    4.5.0 name was already taken, hence `_hw_`. See drv_onu_ll_tod.c.

    \param rld		pointer to the reload-readback struct to fill
*/
void tod_reload_hw_get(struct tod_reload_hw *rld);

/*@* Read back the TOD sync shadow (the parameters of the last gpe_tod_sync_set).

    #FAITHFUL-PORT (task #68, patch 920): oracle tod_sync_get@0x66dbc (128 B).
    ⚠ Returns all zeros until tod_reload_update is ported (task #118): that is the
    shadow's only writer in the oracle, established by an exhaustive enumeration of
    every addressing form. Faithful, and documented in drv_onu_ll_tod.c.

    \param out		pointer to the shadow struct to fill
*/
void tod_sync_get(struct tod_sync_shadow *out);

/*@* Recompute and reprogram the TOD reload registers from an equalisation delay.

    #FAITHFUL-PORT (patch 999l, #153): oracle tod_reload_update@0x66E3C (864 B).

    \param src          Sync values to use. MAY BE NULL, which means "reuse the last ones"
                        (the module-private shadow). A non-NULL src is ALSO stored into that
                        shadow before returning, so tod_sync_get() sees it afterwards.
    \param eqd_us_bits  Equalisation delay in upstream bits.
    \return 0 registers programmed, 1 "Skip ToD reload" (computed seconds went negative).
            There is no error return -- see the body. */
int tod_reload_update(const struct tod_sync_shadow *src, const uint32_t eqd_us_bits);

/** Get Reload structure

    \param sec		input seconds
    \param nsec		input nseconds
    \param corr		nseconds correction
    \param rld		pointer to the reload data to fill
*/
void tod_reload_get(const uint32_t sec, const uint32_t nsec,
		    const struct tod_corr *corr, struct tod_reload *rld);

/** Get the seconds part of the ToD counter
    \return seconds part of the ToD counter
*/
/*@* The 44-byte ToD/NMEA context the oracle keeps at `onu_control + 0x12F64`.

    #FAITHFUL-PORT, layout from a4_specs/W106 §15 item 6 and cross-checked against W112 §4.3:
    the thread copies **40 bytes from ctrl+0x12F68** into the event payload, and
    `tod_asc_handle` hands its sink `(char *)ctx + 4` — both of which put `buf` at offset 4 and
    make the whole object 44 B. ⚠ `format` and `time_offset` are the two words the
    `nmea_cfg_set`/`_get` ioctl pair carries; `time_offset` is SIGNED and is SUBTRACTED. */
struct onu_tod_nmea_ctx {
	uint16_t format;	/* 0 = $GPZDA, 1 = $GPZDG */
	int16_t  time_offset;	/* seconds, subtracted from TAI before formatting */
	char     buf[40];	/* the assembled sentence, incl. checksum and CRLF */
};

/*@* Read the ToD TAI seconds register. Stores AND returns it (oracle @0x672ec, 52 B). */
uint32_t tod_tai_get(uint32_t *out);

/*@* TAI seconds -> GPS {week_sec, week, week & 0x3ff, week_rem} (oracle @0x67320, 128 B). */
void tod_tai2gps(const uint32_t *tai, uint32_t out[4]);

/*@* Format an NMEA ZDA/ZDG sentence into ctx->buf and append its checksum.
    Returns the second snprintf's count (oracle @0x673a0, 220 B). */
int tod_tai2nmea(const uint32_t *tai, struct onu_tod_nmea_ctx *ctx);

/*@* Hand ctx->buf to a sink, if there is one (oracle @0x6747c, 24 B). */
void tod_asc_handle(void *p, void (*fn)(const char *));

uint32_t tod_pps_get(void);

/** Control the IRNEN register

    \param clear	interupt clear mask
    \param set		interrupt set mask
*/
void tod_interrupt_enable_set(const uint32_t clear, const uint32_t set);

/** ToD ISR
*/
/*@* Wake the ToD/NMEA thread. Defined in drv_onu_gpe.c, beside the thread and its state
    (which are file-static there because the oracle keeps them above onu_control+0x10000).
    Called from tod_isr_handle, mirroring the oracle's own first action in its ToD handler. */
void tod_thread_wakeup(void);

/*@* Register a PPS callback. #FAITHFUL-PORT of the oracle's EXPORTED onu_ptp_event_set
    @0x4a650; the signature is settled by its consumer (W115 §2), not by the setter. */
int onu_ptp_event_set(void (*cb)(uint32_t sec_tai));

void tod_isr_handle(void);

#if defined(INCLUDE_DUMP)

/**
   Dump the TOD register block.
*/
void tod_dump(struct seq_file *s);

#endif

/*! @} */

/*! @} */

#endif
