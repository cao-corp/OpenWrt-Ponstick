/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_bosa_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, BOSA block.
*/
#ifndef _drv_optic_bosa_interface_h_
#define _drv_optic_bosa_interface_h_

#include "drv_optic_std_defs.h"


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

/** \addtogroup MAPI_REFERENCE_GOI Optical Interface API Reference
   @{
*/

/** \defgroup GPON_BOSA BOSA Interface

    This chapter describes the software interface to access and configure the
    GPON Optical Interface for BOSA configuration.
   @{
*/

/** This enumeration defines the selectable BOSA loop control modes. */
enum optic_bosa_loop_mode {
	/** Same as open loop. */
	OPTIC_BOSA_NOLOOP,
	/** Neither bias nor modulation transmit current level are automatically
	    controlled by hardware, both values are set by software. */
	OPTIC_BOSA_OPENLOOP,
	/** Both bias and modulation transmit current level are automatically
	    controlled by hardware. */
	OPTIC_BOSA_DUALLOOP,
	/** Only the transmit modulation current level is automatically
	    controlled by hardware, the bias current is set by software. */
	OPTIC_BOSA_COMBILOOP
};

/** GPON optical layer hardware receiver configuration.
    Used by \ref FIO_BOSA_RX_CFG_SET and \ref FIO_BOSA_RX_CFG_GET.
    The parameters are application-specific and may be changed during operation.
*/
/*@ #FAITHFUL-PORT 7.5.1 wire layout, 22 bytes (0x16). CONFIRMED THREE INDEPENDENT WAYS:
     (a) the oracle's own usage[] block, which lists the fields IN WIRE ORDER with C types:
           uint32_t dead_zone_elimination · uint8_t lol_threshold_set · uint8_t lol_threshold_clear
           uint16_t los_threshold_set · uint16_t los_threshold_clear · uint32_t rx_overload_threshold
           uint32_t power_threshold_high · uint32_t power_threshold_low
     (b) a byte-offset decode of the oracle's handler: los pair at +0x6/+0x8, rx_overload from
         lwl/lwr +0xa..0xd, power_high +0xe..0x11, power_low +0x12..0x15;
     (c) ./optic_wire_check.py, which reads the size out of the oracle's OWN ioctl id:
         bosa_function_table[00] id=0x8016cf00 => 22, against our old 0x8007cf00 => 7.
   4+1+1+2+2+4+4+4 = 22, and all three agree.
   ⚠ The GET direction is 22 as well, NOT 26 — so `errorcode` in the usage text is the CLI's
     return-value pseudo-field, not a struct member. That had been the one inferred link in the
     oracle-RE chain; the ioctl size settles it.
   🔴 THREE SHAPE CHANGES, not just added fields, and each is a real ABI difference:
     · `dead_zone_elimination` is uint32_t in 7.5.1, `bool` (1 byte packed) here before;
     · the single `threshold_los` becomes a SET/CLEAR PAIR -- 7.5.1 has LOS hysteresis;
     · `threshold_rx_overload` widens 16 -> 32 bits.
   ⚠ 7.5.1 also REORDERS the words of the lol names (`threshold_lol_set` -> `lol_threshold_set`).
     Cosmetic on the wire, but `cli_usage_check` (6k) and `cli_field_parity` compare the text, so
     the usage[] block must carry the 7.5.1 spelling. */
struct optic_bosa_rx_config {
	/** CDR dead zone elimination mode (0 = off, 1 = on). */
	uint32_t dead_zone_elimination;
	/** Loss of lock alarm threshold 1 (set alarm), in % */
	uint8_t lol_threshold_set;
	/** Loss of lock alarm threshold 2 (clear alarm), in % */
	uint8_t lol_threshold_clear;
	/*@* Loss of signal ASSERT threshold: [mW] << OPTIC_FLOAT2INTSHIFT_POWER.
	    Oracle optic_check_rx_alarm reads this as ctrl+0x740: LOS is raised when the
	    measured power falls BELOW it. */
	uint16_t los_threshold_set;
	/*@* Loss of signal DEASSERT threshold (ctrl+0x744). LOS is cleared when the measured
	    power rises ABOVE it. ⚠ The oracle does NOT validate clear >= set, and its two
	    tests are INDEPENDENT `if`s -- with an inverted config both fire in one pass. */
	uint16_t los_threshold_clear;
	/*@* Receiver overload threshold (ctrl+0x748), 32-bit in 7.5.1. */
	uint32_t rx_overload_threshold;
	/*@* RX power upper alarm threshold (ctrl+0x74c) -> alarm code 10. */
	uint32_t power_threshold_high;
	/*@* RX power lower alarm threshold (ctrl+0x750) -> alarm code 11. */
	uint32_t power_threshold_low;
} __PACKED__;

/** GPON optical layer hardware transmitter configuration.
    Used by \ref FIO_BOSA_TX_CFG_SET and \ref FIO_BOSA_TX_CFG_GET.
    The parameters are application-specific and may be changed during operation.
*/
struct optic_bosa_tx_config {
	/** Bosa loop mode */
	enum optic_bosa_loop_mode loop_mode;
	/** Bias/Modulation integration coefficient (initial value). */
	uint8_t intcoeff_init[2];
	/** Threshold for update current bias/modulation in [%]. */
	uint8_t updatethreshold[2];
	/** Threshold for learning current bias/modulation in [%]. */
	uint8_t learnthreshold[2];
	/** Threshold for stable current bias/modulation
	    in [% difference from average codeword] */
	uint8_t stablethreshold[2];
	/*@* Phase interpolator setting, controls the phase between modulation
	    output and complement output. The optimum value depends on the
	    external application, details are t.b.d.
	    #FAITHFUL-760: MOVED AHEAD of resetthreshold. 7.5.1 puts this 32-bit field
	    at payload offset 0x0c and resetthreshold[2] at 0x10 -- proven by
	    bosa_tx_cfg_set's own loads (`lwl/lwr 0xc` @0xee4c, `lbu 0x10/0x11`
	    @0xee1c/0xee44) and by the oracle usage[] field order. Ours had them the
	    other way round, so BOTH fields landed on the wrong bytes. */
	uint32_t pi_control;
	/** Threshold for reset bias/modulation
	    in [% difference from initializaiton codeword] */
	uint8_t resetthreshold[2];
	/** Low power level at reference [-3dB, -6dB] transmit power [uW]. */
	int16_t p0[3];
	/** High power level at reference [-3dB, -6dB] transmit power [uW]. */
	int16_t p1[3];
	/*@* TX current upper alarm threshold -> alarm code 8 (state bit 24).
	    #FAITHFUL-760: 7.5.1 REPLACES 4.5.0's `int16_t pth` with this pair at
	    payload 0x1e/0x20, taking the struct from 32 to 34 bytes (oracle
	    bosa_tx_cfg_set @0xee94-0xeec0 -> ctrl+0x754/+0x758). Read by
	    optic_check_tx_alarm. Live values on this unit's own stock firmware:
	    current_threshold_high=10267, current_threshold_low=458. */
	uint16_t current_threshold_high;
	/** TX current lower alarm threshold -> alarm code 9 (state bit 23). */
	uint16_t current_threshold_low;
} __PACKED__;

/** BOSA power level set/get parameter.
    Dedicated power levels can be selected through an enum variable:
    enum optic_powerlevel
	 - OPTIC_POWERLEVEL_0: Normal (highest) power level.
	 - OPTIC_POWERLEVEL_1: Normal power level - 3 dB.
	 - OPTIC_POWERLEVEL_2: Normal power level - 6 dB.

     Used by \ref FIO_BOSA_POWERLEVEL_SET.
     Used by \ref FIO_BOSA_POWERLEVEL_GET.
     */
struct optic_bosa_powerlevel {
	enum optic_powerlevel powerlevel;
} __PACKED__;

/** BOSA dual-loop enable switch. */
/** BOSA transmit laser dual-loop enable status.
    Used by \ref FIO_BOSA_DUALLOOP_STATUS_GET
*/
struct optic_bosa_loopmode {
   /** Bias and modulation current control loop selection. */
	enum optic_bosa_loop_mode loop_mode;
} __PACKED__;

/** GPON optical layer hardware receiver status information.
    Used by \ref FIO_BOSA_RX_STATUS_GET.
*/
/*@ #FAITHFUL-999zzzf — REBUILT to the oracle's 32-byte wire layout (was 14).
   Spec: port_scoping/a4_specs/W19_RSSI_1490_STORAGE_AND_REPLY.md §1, which gives every field with a
   proving store instruction AND a second independent site (the CLI printer's load width).

   ⭐ THE SIZE IS TRIPLY WITNESSED: bosa_function_table slot 12's raw entry at .rodata+0xddc is
      id=0x4020cf0c with size_out=32, _IOC_SIZE(id) decodes to 0x20 independently, and
      bosa_rx_status_get+0x20 is `jal memset` with `addiu $6,$zero,0x20` in its DELAY SLOT.

   WHAT CHANGED, and every one of the six is measured, not tidied:
     rx_enable            bool -> uint32_t   (+0x00, swl/swr at 0xf43c/0xf440)
     meas_power_1490_rssi u16  -> uint32_t   (+0x04, a BARE COPY of optic_ctrl+0x584 at 0xf444 —
                                             no transform; there is no 16-bit wire form of it anywhere)
     is_positive          DELETED            (ours-only; no counterpart in the oracle's usage[] list,
                                             and its presence shifted every later field by one byte)
     loss_of_signal       bool -> uint32_t   (+0x10, bit 29 of optic_ctrl+0x8f4)
     loss_of_lock         bool -> uint32_t   (+0x14, bit 28)
     power_threshold_high ADDED  uint32_t    (+0x18, bit 26) -- we were 18 bytes short
     power_threshold_low  ADDED  uint32_t    (+0x1c, bit 25)
   4+4+2+2+2+2+4+4+4+4 = 32, with NO padding: every byte is written by the handler.

   ⚠ THE TWO NEW BITS ARE CORROBORATED BY A SECOND SITE, which is why they are safe to name:
     optic_check_rx_alarm @0x13650 sets bit 26 from `sltu(ctrl[0x74c], rssi)` and bit 25 from
     `sltu(rssi, ctrl[0x750])`, each paired with optic_alarm(ctrl, 0xa/0xb, on/off). So bit 26 is the
     HIGH threshold and bit 25 the LOW one, assigned from the RSSI thresholds themselves.

   ⚠ FIELD ORDER IS NOT STORE ORDER. The oracle writes +0x0e (0xf470) BEFORE +0x0c (0xf480). Do not
     re-order these members to match a disassembly listing.

   ⚠ `errorcode` IS NOT A MEMBER. The oracle's usage[] and CLI format both start with it, but it is the
     handler's RETURN value, passed in $6 from the sprintf delay slot at 0x1f07c. It occupies no byte.

   ⛔ DO NOT GATE ON `swl`/`swr`. The oracle emits the unaligned idiom because its struct is packed, but
     every offset here is naturally aligned anyway, so an unpacked declaration produces identical BYTES
     with different instructions. W19 §1.2 flags the packed-ness as an inference from emission. */
struct optic_bosa_rx_status {
	/** Receiver enable,
	    indicates if the optical transmitter has been enabled by
	    \ref FIO_BOSA_RX_ENABLE. */
	uint32_t rx_enable;
	/*@* Measured RSSI 1490 receive power ->  [mW]
	    << OPTIC_FLOAT2INTSHIFT_POWER
	    ⚠ 32-bit, copied verbatim from optic_ctrl+0x584. NOT narrowed anywhere. */
	uint32_t meas_power_1490_rssi;
	/** Measured RSSI 1490 voltage -> for receive power calculation [V]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t meas_voltage_1490_rssi;
	/** Measured RSSI 1490 current -> for receive power calculation [mA]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t meas_current_1490_rssi;
	/** Measured RF 1550 voltage -> for receive power calculation [V]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t meas_voltage_1550_rf;
	/** Measured RSSI 1550 voltage -> for receive power calculation [V]
	    << OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t meas_voltage_1550_rssi;
	/*@* Loss of signal,
	    the optical signal is insufficient, detected by the on-chip
	    optical receiver.  (bit 29 of optic_ctrl+0x8f4) */
	uint32_t loss_of_signal;
	/** Receive CDR status (Clock and Data Recovery),
		- 0: The CDR is locked.
		- non-zero:  The CDR is unlocked.  (bit 28) */
	uint32_t loss_of_lock;
	/*@* RSSI receive power above the HIGH threshold (bit 26 of optic_ctrl+0x8f4).
	    Set by optic_check_rx_alarm from sltu(ctrl[0x74c], rssi), alarm id 0xa. */
	uint32_t power_threshold_high;
	/** RSSI receive power below the LOW threshold (bit 25).
	    Set by optic_check_rx_alarm from sltu(rssi, ctrl[0x750]), alarm id 0xb. */
	uint32_t power_threshold_low;
} __PACKED__;

/** GPON optical layer hardware transmit status information.
    Used by \ref FIO_BOSA_TX_STATUS_GET.
*/
struct optic_bosa_tx_status {
	/** Transmitter enable,
	    indicates if the optical transmitter has been enabled by
	    \ref FIO_BOSA_TX_ENABLE. */
	uint32_t tx_enable;
	/** Actual transmit laser bias current,
	    [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT.
	    This status information is also available in
	    \ref FIO_GOI_STATUS_GET. */
	uint16_t bias_current;
	/** Actual transmit laser modulation current,
	    [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT.
	    This status information is also available in
	    \ref FIO_GOI_STATUS_GET. */
	uint16_t modulation_current;
	/*@* Transmit optical power.
	    7.5.1 declares this and never writes it (wire +0x08..0x0b absent from the
	    oracle's 308-byte store list, W74 SS12 / W772 §2) -- stock userland reads 0.
	    #599 (W772 item 1, DEVIATIONS §C `tx status power model`) fills it from the
	    laser model (bosa_tx_status_get -> optic_calc_mpd_tx_power), so it now agrees
	    with ANI-G and DDM.  This is a DELIBERATE deviation from the oracle, accounted
	    for in DEVIATIONS; it is NOT the 7.5.1 divide-by-codeword formula. */
	uint32_t power;
	/** Transmit laser threshold current (Ith),
	    [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT. */
	uint16_t laser_threshold;
	/** Transmit laser Slope Efficiency,
	    [uW/mA] << OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY. */
	uint16_t slope_efficiency;
	/*@* Transmit power threshold alarm, high -- optic_control+0x8f4 bit 24.
	    SAME BIT, DIFFERENT ABI NAME than bosa_alarm_status_get's
	    tx_threshold_high (W73/W74): both names are abi_string DATA, for two
	    different wire structs, and 7.5.1 itself reuses the identifier a third
	    and fourth time in optic_bosa_rx_config (ctrl+0x74c, a config VALUE)
	    and optic_bosa_rx_status (bits 26/25).  Do not unify them. */
	uint32_t power_threshold_high;
	/*@* Transmit power threshold alarm, low -- optic_control+0x8f4 bit 23. */
	uint32_t power_threshold_low;
} __PACKED__;

/** BOSA alarm status information. Used by \ref FIO_BOSA_ALARM_STATUS_GET.
    Alarm indications are set true if alarm has been detected since the
    last call to \ref FIO_BOSA_ALARM_STATUS_CLEAR. */
/*@ 🔴🔴 #FAITHFUL-PORT — THIS STRUCT WAS 8 BYTES AND 7.5.1's IS 56, A 48-BYTE SHORT WRITE.
   `bosa_function_table[14] FIO_BOSA_ALARM_STATUS_GET` declares `size_out = sizeof(this struct)`,
   and optic_table_dump measured the ORACLE at **56** against our **8**.  `copy_to_user` uses the
   TABLE's size_out, so stock userland's 56-byte buffer got 8 bytes and kept 48 bytes of whatever
   it had there.  Two independent errors made the 8:
     (a) SIX OF THE FOURTEEN FIELDS WERE MISSING — rogue_onu_p0/p1 and the four threshold flags;
     (b) the six that existed were `bool` (1 byte) where the oracle stores **u32** per field.
   ⚠ (b) alone would have been the #186 defect on its own: a `bool` at offset 0 read by userland
   as a u32 on BIG-ENDIAN lands in the HIGH byte, so every field would have read 0 or 2^24.

   THE FIELD ORDER IS THE ORACLE'S STORE-DISPLACEMENT ORDER, from W73 §A2, which paired the 14
   `ext` bits to the 14 out displacements in `bosa_alarm_status_get` @0xf064 and cross-checked
   them against that verb's own CLI help text at .rodata file offset 0x2f294:
     0x00 loss_of_signal(29)  0x04 loss_of_lock(28)  0x08 rx_overload(31)
     0x0c bias_overload(16)   0x10 modulation_overload(15)  0x14 laser_overload(27)
     0x18 rogue_ont_p0(22)    0x1c rogue_ont_p1(21)
     0x20 rogue_onu_p0(18)    0x24 rogue_onu_p1(17)
     0x28 rx_threshold_high(26)  0x2c rx_threshold_low(25)
     0x30 tx_threshold_high(24)  0x34 tx_threshold_low(23)
   14 x 4 = 56, which is exactly the oracle's declared size_out — the layout and the size agree
   from two directions.
   ⭐ OUR EXISTING EIGHT WERE ALREADY IN THE RIGHT ORDER (0x00..0x1c), and our own
   `bosa_alarm_status_get` already paired them to the same `optic_interrupts` members W73 derived
   independently.  That is an eight-way pre-existing confirmation of the bit map, not a
   coincidence — it is why only the tail needed adding.
   ⚠ `rogue_p0`/`rogue_p1` are RENAMED to the oracle's `rogue_ont_p0`/`rogue_ont_p1` because the
   struct now also carries `rogue_onu_p0`/`rogue_onu_p1`: ONT and ONU differ by one letter and
   sit adjacent, which is exactly the shape that gets transcribed one off.  The two internal
   users (drv_optic_bosa.c, drv_optic_cli.c) are updated in this patch. */
struct optic_bosa_alarm {
	/*@* LOS (loss of signal). Oracle ctrl+0x8f4 bit 29. */
	uint32_t loss_of_signal;
	/** LOL (loss of lock). Bit 28. */
	uint32_t loss_of_lock;
	/** Receiver overload. Bit 31. */
	uint32_t rx_overload;
	/** Bias over-current. Bit 16. */
	uint32_t bias_overload;
	/** Modulation over-current. Bit 15. */
	uint32_t modulation_overload;
	/** Laser current over-current (sum of bias and modulation current). Bit 27. */
	uint32_t laser_overload;
	/** Rogue ONT P0 alarm (invalid signal during level 0 transmission). Bit 22. */
	uint32_t rogue_ont_p0;
	/** Rogue ONT P1 alarm (invalid signal during level 1 transmission). Bit 21. */
	uint32_t rogue_ont_p1;
	/** Rogue ONU P0 alarm. Bit 18. */
	uint32_t rogue_onu_p0;
	/** Rogue ONU P1 alarm. Bit 17. */
	uint32_t rogue_onu_p1;
	/** RX optical power above the high threshold. Bit 26. */
	uint32_t rx_threshold_high;
	/** RX optical power below the low threshold. Bit 25. */
	uint32_t rx_threshold_low;
	/** TX current above the high threshold. Bit 24. */
	uint32_t tx_threshold_high;
	/** TX current below the low threshold. Bit 23. */
	uint32_t tx_threshold_low;
} __PACKED__;

/** Integration coefficient for bias and modulation current integration.
    Used by \ref FIO_BOSA_INT_COEFF_GET.
*/
struct optic_int_coeff {
	/** Bias/Modulation integration coefficient (current value). */
	uint8_t intcoeff[2];
} __PACKED__;

/** Stability attribute of the bias and modulation current control.
    Used by \ref FIO_BOSA_STABLE_GET.
*/
struct optic_stable {
	/** Bias/Modulation stable attribute. */
	uint32_t stable[2];
	/*@* Bias/Modulation instability event counter.
	    7.5.1 source: optic_control+0x5a0 / +0x5a4, read-modify-written by
	    optic_mpd_stable_get when the deviation exceeds ctrl+0x764
	    (lw 0x5a0 / addiu 1 / sw 0x5a0 at oracle 0xc070-0xc07c, and the
	    companion sw $zero,0x598 that clears stable[] on the same arm).
	    NOT YET FILLED on our side -- the wire size is correct either way,
	    and the producer half is 999zzzzf3. */
	uint32_t err_cnt[2];
} __PACKED__;

/**
   Set the BOSA receiver configuration.

   \param optic_bosa_rx_config Pointer to \ref optic_bosa_rx_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_RX_CFG_SET _IOW(OPTIC_BOSA_MAGIC, 0, struct optic_bosa_rx_config)

/**
   Read back the BOSA receiver configuration.

   \param optic_bosa_rx_config Pointer to \ref optic_bosa_rx_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_RX_CFG_GET _IOR(OPTIC_BOSA_MAGIC, 1, struct optic_bosa_rx_config)

/**
   Set the BOSA transmitter configuration.

   \param optic_bosa_tx_config Pointer to \ref optic_bosa_tx_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_TX_CFG_SET _IOW(OPTIC_BOSA_MAGIC, 2, struct optic_bosa_tx_config)

/**
   Read back the BOSA transmitter configuration.

   \param optic_bosa_tx_config Pointer to \ref optic_bosa_tx_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_TX_CFG_GET _IOR(OPTIC_BOSA_MAGIC, 3, struct optic_bosa_tx_config)

/**
   Enable the BOSA receiver input.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_RX_ENABLE _IO(OPTIC_BOSA_MAGIC, 4)

/**
   Disable the BOSA laser receiver input.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_RX_DISABLE _IO(OPTIC_BOSA_MAGIC, 5)

/**
   Enable the BOSA laser transmitter output.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_TX_ENABLE _IO(OPTIC_BOSA_MAGIC, 6)

/**
   Disable the BOSA laser transmitter output.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_TX_DISABLE _IO(OPTIC_BOSA_MAGIC, 7)

/**
   Set the power level.

   \param optic_bosa_powerlevel Pointer to \ref optic_bosa_powerlevel.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_POWERLEVEL_SET _IOW(OPTIC_BOSA_MAGIC, 8, struct optic_bosa_powerlevel)

/**
   Read the power level.

   \param optic_bosa_powerlevel Pointer to \ref optic_bosa_powerlevel.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_POWERLEVEL_GET _IOR(OPTIC_BOSA_MAGIC, 9, struct optic_bosa_powerlevel)

/**
   Sets the bosa loop mode.

   \param optic_bosa_loopmode Pointer to \ref optic_bosa_loopmode.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_LOOPMODE_SET _IOW(OPTIC_BOSA_MAGIC, 10, struct optic_bosa_loopmode)

/**
  Reads the BOSA loop mode.

   \param optic_bosa_loopmode Pointer to \ref optic_bosa_loopmode.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_LOOPMODE_GET _IOR(OPTIC_BOSA_MAGIC, 11, struct optic_bosa_loopmode)


/**
   Read the BOSA's receiver status.

   \param optic_bosa_rx_status Pointer to \ref optic_bosa_rx_status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_RX_STATUS_GET _IOR(OPTIC_BOSA_MAGIC, 12, struct optic_bosa_rx_status)

/**
   Read the BOSA's transmitter status.

   \param optic_bosa_tx_status Pointer to \ref optic_bosa_tx_status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_TX_STATUS_GET _IOR(OPTIC_BOSA_MAGIC, 13, struct optic_bosa_tx_status)

/**
   Read the BOSA's alarm status.

   \param optic_bosa_alarm Pointer to \ref optic_bosa_alarm.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_ALARM_STATUS_GET _IOR(OPTIC_BOSA_MAGIC, 14, struct optic_bosa_alarm)

/**
   Clear the BOSA's alarm status.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_ALARM_STATUS_CLEAR _IO(OPTIC_BOSA_MAGIC, 15)


/**
   Reads BOSA integration coefficients for Bias and Modulation.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_INT_COEFF_GET _IOR(OPTIC_BOSA_MAGIC, 16, struct optic_int_coeff)

/**
   Reads stable attribute for Bias and Modulation.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_BOSA_STABLE_GET _IOR(OPTIC_BOSA_MAGIC, 17, struct optic_stable)

/*@*
   Read the TX optical power derived from the two MPD loops.

   \param uint32_t power  TX power, scale 2^13/125 (see optic_calc_mpd_tx_power)

   \remarks 7.5.1 slot 18, oracle id 0x4004cf12 -- decoded with the MIPS ioctl
            encoding (dir bits at 29 where READ==2, 13 size bits at 16), which gives
            _IOR(0xcf, 18, 4 bytes). Do NOT re-derive this with the asm-generic
            layout; that mistake once produced 489 phantom violations.
   \remarks The payload is a bare uint32_t, not a struct: the oracle's usage[] text
            lists a single unnamed 4-byte output and size_out is 4.
*/
#define FIO_BOSA_TX_POWER_GET _IOR(OPTIC_BOSA_MAGIC, 18, uint32_t)

/*@*
   Claim the TX_FAULT pin as an OUTPUT and drive it low.

   \remarks 7.5.1 slot 19, oracle id 0x2000cf13 => dir NONE => _IO. No payload.
*/
#define FIO_BOSA_TX_FAULT_PIN_OUTPUT _IO(OPTIC_BOSA_MAGIC, 19)

/*@*
   Claim the TX_FAULT pin as an INPUT (release it to high-Z).

   \remarks 7.5.1 slot 20, oracle id 0x2000cf14 => _IO. No payload.
*/
#define FIO_BOSA_TX_FAULT_PIN_INPUT _IO(OPTIC_BOSA_MAGIC, 20)

/*@*
   Release the TX_FAULT pin.

   \remarks 7.5.1 slot 21, oracle id 0x2000cf15 => _IO. No payload.
   \remarks ⚠ THE ORACLE'S HANDLER FREES NOTHING -- @0xebf0 is 8 bytes,
            `jr $ra ; move $2,$zero`, and it does not even dereference p_dev.
            An empty body is the FAITHFUL port, not an omission.
*/
#define FIO_BOSA_TX_FAULT_PIN_FREE _IO(OPTIC_BOSA_MAGIC, 21)

/* ⚠ 18 -> 22. Slots MUST be filled CONTIGUOUSLY: optic_ioctl asserts
   _IOC_NR(id) == index, so bumping the bound without adding all four rows leaves
   zero slots whose assertion fails on the first ioctl at that index. That is why
   these four land together even though only slot 18 does real work today. */
#define OPTIC_BOSA_MAX                              22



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
#endif                          /* _drv_optic_bosa_interface_h_ */
