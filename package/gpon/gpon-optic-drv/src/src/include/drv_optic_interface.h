/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_interface.h
   This file contains common definitions
   used by the FALC(tm) ON Optic Driver.
*/
#ifndef _drv_optic_interface_h
#define _drv_optic_interface_h

#include "drv_optic_std_defs.h"


#ifndef _MKSTR_1
#define _MKSTR_1(x)    #x
#define _MKSTR(x)      _MKSTR_1(x)
#endif

/** \addtogroup MAPI_REFERENCE_GOI Optical Interface API Reference
   This chapter summarizes the optical interface API function calls, separately
   for each of the hardware units that are involved.
   @{
*/

/** \defgroup OPTIC_COMMON Optic Common Driver Interface
   This chapter describes the common driver interface for the optical
   interface module software.
   @{
*/
/** Device name */
#define GPON_OPTIC_NAME          "optic"
#define GPON_OPTIC_TYPE          "GPON Optic Driver"
#define DRV_IO_GPON_OPTIC        "/dev/optic"

/** Driver version, major number */
#define OPTIC_VER_MAJOR            7
/** Driver version, minor number */
#define OPTIC_VER_MINOR            5
/** Driver version, build number */
#define OPTIC_VER_STEP             1
/** Driver version, package type */
/*
#define OPTIC_VER_TYPE             1
*/
#undef OPTIC_VER_TYPE
/** Driver version as string */
#ifdef OPTIC_VER_TYPE
#define OPTIC_VER_STR   _MKSTR(OPTIC_VER_MAJOR)"."_MKSTR(OPTIC_VER_MINOR)"." \
			_MKSTR(OPTIC_VER_STEP)"."_MKSTR(OPTIC_VER_TYPE)
#else
#define OPTIC_VER_STR   _MKSTR(OPTIC_VER_MAJOR)"."_MKSTR(OPTIC_VER_MINOR)"." \
			_MKSTR(OPTIC_VER_STEP)
#endif

/** Driver version, what string */
/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzzz7): THE DRIVER ANNOUNCED ITSELF AS 4.5.0 AND THE VERSION
   IOCTL RETURNED 4.5.0. Stock is 7.5.1.
   ⭐ MEASURED FROM THE ORACLE, BOTH FORMS, because 7.5.1 carries TWO different version
      strings and using the wrong one for the wrong consumer is the whole trap here:
        · A BARE, NUL-BOUNDED `7.5.1` (THREE components) in `.rodata.str1.4`. Its referrers were
          resolved by SYMBOL INDEX, not by immediate (~30 `$LC` names collide, so the immediate
          answers with confidence and answers wrong): in mod_optic `$LC1` @+0x0 is used by
          `optic_version_get` (.rel.text+0x1e8/+0x1ec/+0x20c) AND `$LC6` @+0x6710 by
          `optic_cli_version_info_get` (+0x2404c/+0x24064); in mod_onu `$LC30` @+0xaf5c is used by
          `onu_version_get` (+0x200a0/+0x200e0). ⇒ **THE IOCTL AND THE CLI BOTH RETURN THE
          THREE-COMPONENT FORM.**
        · The `@(#)` BANNER, which carries FOUR components — mod_optic
          `version 7.5.1.0 (c) Copyright 2015, Lantiq Beteiligungs-GmbH & Co. KG`, mod_onu
          `Version 7.5.1.0 (c) Copyright 2017, Intel Corporation - Testpatch GPONSW-3406 v H05`.
      ⇒ So VER_STR stays THREE components and the BANNER appends the `.0` itself. Making VER_STR
        four components would match the banner and silently hand userland `7.5.1.0` from the
        ioctl, which is NOT what stock returns.
   ⛔ WHY THIS IS NOT COSMETIC: we run the BYTE-IDENTICAL STOCK 7.5.1 uClibc userland (the
      "Huawei clone" strategy), so `optic version` / `onu version` / omcid were being told the
      driver is 4.x. A version a consumer may compare is ABI, not decoration.
   ⚠ SAFE TO CHANGE THE NUMBERS, and this was CHECKED rather than assumed: a grep for
      `ONU_VERSION_CODE`, `ONU_VERSION(`, and every `*_VER_MAJOR/MINOR/STEP/TYPE` across BOTH
      package trees (excluding the definition block itself) finds **ZERO** uses outside these
      headers. Nothing is version-gated, so no conditional compiles differently.
   ⚠ And no overflow: the wire field is `char version[80]` and `7.5.1` is 5 bytes.
   ⇒ OPTIC_VER_STR is now 7.5.1 (MAJOR 7, MINOR 5 unchanged, STEP 1; OPTIC_VER_TYPE stays
     UNDEFINED, which is what keeps it three components) and the banner appends ".0". */
#define OPTIC_COPYRIGHT "(c) Copyright 2015, Lantiq Beteiligungs-GmbH & Co. KG"
#define OPTIC_WHAT_STR "@(#)FALC(tm) ON Optic Driver, version " OPTIC_VER_STR ".0 " OPTIC_COPYRIGHT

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

#ifdef SWIG
#undef _IO
#define _IO(a,b) ((a)<<8 | (b))
#undef _IOW
#define _IOW(a,b,c) ((a)<<8 | (b))
#undef _IOR
#define _IOR(a,b,c) ((a)<<8 | (b))
#undef _IOWR
#define _IOWR(a,b,c) ((a)<<8 | (b))
#endif

/*@* Device-specific buffer size used for ioctl().
    #FAITHFUL-PORT(999zzzzzzzzzzg2) 4096 -> 5120: 7.5.1's own value, measured three ways in
    mod_optic.ko and NOT an ABI number we may pick.  (a) optic_cli @.text+0x16a8 tail-calls
    optic_cli_command_execute with a2 = 0x1400 (`addiu $6,$zero,0x1400' in the j's delay slot).
    (b) optic_ioctl's CLI arm (nr 0x64) bounds the user length `sltiu $3,$2,0x13ff' @0x1b6f0 on
    copy-in and @0x1b738 on copy-out, i.e. 0x1400-1.  (c) the buffer's own extent: optic_device
    is memset 0x1470 in optic_device_open @.text+0x1604 and IFXOS_MemAlloc(0x1470) in optic_open
    @0x1a4a4, with fifo_nfc at device+0x1408 (`addiu $4,$16,0x1408' @0x161c) => the buffer spans
    [+0x08,+0x1408) = 0x1400 bytes.  At 4096 a CLI line of 4095..5118 characters is rejected by
    us and accepted by stock, and a reply of 4096..5118 bytes is truncated by us and delivered by
    stock -- a userland-visible divergence on the one path whose length IS user-controlled.
    The 2026-08-23 "measured non-finding" that called this unreachable only examined the 169
    function-table rows' _IOC_SIZE/size_in/size_out (max 160 on both sides); the CLI verb does not
    take its length from those fields at all. */
#define OPTIC_IO_BUF_SIZE                5120
/** Size of the notification FIFO. */
#define OPTIC_FIFO_SIZE                  512

/* range value (16 bit): 0,00024 < value <16: 12*/
/* range value (16 bit): 0,00100 < value <64: 10*/

#define OPTIC_FLOAT2INTSHIFT_GAINFACTOR            2
#define OPTIC_FLOAT2INTSHIFT_DREF                  4

/* [K] */
#define OPTIC_FLOAT2INTSHIFT_TEMPERATURE           4
#define OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY       6
#define OPTIC_FLOAT2INTSHIFT_MPDRESPCORRGAINCORR   8
/* [mA] */
#define OPTIC_FLOAT2INTSHIFT_CURRENT               8
/* [V] */
#define OPTIC_FLOAT2INTSHIFT_VOLTAGE               9
#define OPTIC_FLOAT2INTSHIFT_EXTATT                9
#define OPTIC_FLOAT2INTSHIFT_LOG                  10
#define OPTIC_FLOAT2INTSHIFT_CORRFACTOR           11
#define OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO      11
#define OPTIC_FLOAT2INTSHIFT_PSCALREF             11
#define OPTIC_FLOAT2INTSHIFT_TSCALREF             11
/* Ohm */
#define OPTIC_FLOAT2INTSHIFT_RESISTOR_FINE        11
/* [mA] */
#define OPTIC_FLOAT2INTSHIFT_CURRENT_FINE         14
/* [V] */
#define OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE         14
/* [mW] */
#define OPTIC_FLOAT2INTSHIFT_POWER                14

#define OPTIC_USEDBITS_DREF                       18

#define OPTIC_STATE_HISTORY_DEPTH                 10
#define OPTIC_TEMPERATURE_HISTORY_DEPTH           32
/* delay in seconds, after which current system timestamp / laser age is requested by application and written into filesystem */
#define OPTIC_UPDATE_LASERAGE_TIME              3600


/*@ Table type definitions.
   #FAITHFUL-710: 7.5.1 has FIVE internal table types (wire values 2..6), not nine.
   TEMP_CORR is 2..5 and TEMP_NOM is 6..6, so:
       quality[TEMP_CORR_MAX+1-TEMP_CORR_MIN] -> 4  (was 8)
       table_read[INTERN_MAX+1-INTERN_MIN]    -> 5  (was 9)
   The 5-wide table_read is corroborated outside the .ko: the STOCK userland `optic`
   binary's own format string is `table_read=(%u %u %u %u %u)`, and the oracle's
   goi_ext_status_get usage[] declares `uint8_t table_read[5]`. */
#define OPTIC_TABLETYPE_TEMP_CORR_MIN   OPTIC_TABLETYPE_IBIASIMOD
#define OPTIC_TABLETYPE_TEMP_CORR_MAX   OPTIC_TABLETYPE_RSSI1490
#define OPTIC_TABLETYPE_TEMP_NOM_MIN    OPTIC_TABLETYPE_TEMPTRANS
#define OPTIC_TABLETYPE_TEMP_NOM_MAX    OPTIC_TABLETYPE_TEMPTRANS
#define OPTIC_TABLETYPE_INTERN_MIN      OPTIC_TABLETYPE_TEMP_CORR_MIN
#define OPTIC_TABLETYPE_INTERN_MAX      OPTIC_TABLETYPE_TEMP_NOM_MAX


/* Magic numbers for the optical interface. */
#define OPTIC_MAGIC                            200
#define OPTIC_GOI_MAGIC                        201
#define OPTIC_FCSI_MAGIC                       202
#define OPTIC_MM_MAGIC                         203
#define OPTIC_MPD_MAGIC                        204
#define OPTIC_BERT_MAGIC                       205
#define OPTIC_OMU_MAGIC                        206
#define OPTIC_BOSA_MAGIC                       207
#define OPTIC_CAL_MAGIC                        208
#define OPTIC_DCDC_APD_MAGIC                   209
/*@ #FAITHFUL-999zzzzzzzzzzi2 (W381 item 1): LDO IS MAGIC 210 (0xd2) IN 7.5.1, NOT 212.
   Oracle optic_ioctl @0x1af48: `addiu $3,$zero,0xd2' @0x1b65c, `bne $2,$3' @0x1b698, `sltiu $2,$7,0x3'
   @0x1b6a0, then R_MIPS_HI16/LO16 ldo_function_table @0x1b6b4/0x1b6bc; the table's own ids
   (.rodata 0x17a0, stride 28) are 0x2000d200, 0x2000d201, 0x4004d202. There is no 0xd3 or 0xd4 compare
   anywhere in the 2600-byte dispatcher. 212 was the 4.5.0 number, which counted the two SoC-rail
   families 7.5.1 deleted, so ours ACCEPTED FIO_LDO_* at 0xd4 (stock: -EINVAL) and REJECTED them at
   0xd2 (stock: dispatched).
   ⚠ 4.5.0's OPTIC_DCDC_CORE_MAGIC (210) and OPTIC_DCDC_DDR_MAGIC (211) are deleted with the ours-only SoC
     rail ioctls they numbered (W1393): no chain had dispatched them since 999zzzza1 / 999zzzzc2.
   ⚠ Stock userland issues NO LDO id under either magic (4-byte big-endian search of omcid, onu,
     optic, ocal in device_backup/gpon_stack.tar.gz: 0 hits; positive controls 0x8010d100 and
     0x4010dc00 found), so this changes the raw ioctl surface only; the CLI verbs are unaffected.
   One define, THREE chains: drv_optic_linux.c, drv_optic_base.c and drv_optic_devio.c all test
   `type == OPTIC_LDO_MAGIC'. Slot numbering 0..2 is unchanged, so contiguity holds. */
#define OPTIC_LDO_MAGIC                        210

#define OPTIC_EVENT_MAGIC                      220

/** Activation mode. */
enum optic_activation {
	/** Disable the function. */
	OPTIC_DISABLE,
	/** Enable the function. */
	OPTIC_ENABLE
};

/* Table types in driver stored / only transferred (higher block) */
/*@* Table type definition.

    #FAITHFUL-710: these are the 7.5.1 WIRE VALUES. The stock userland `optic` binary
    issues goi_table_set with the type in the payload (`ERROR: goi_table_set ioctl access
    %d`), so this numbering is ABI, not an internal detail.

    7.5.1 implements exactly five types, 2..6; 0 and 1 are rejected with -0xfa1 and their
    names are not recoverable from the binary. Proven three ways in
    port_scoping/OPTIC_STATE_MACHINE_ORACLE_SPEC.md §7: goi_table_set @0x78e4
    `sltiu $2,$2,0x7`, goi_table_get @0x7a80 and optic_temptrans_size_get @0x6b0 the same,
    six independent 7-entry jump tables with slots 0/1 pointing at `default:`, and most
    compactly sub_39f8 @0x3a24 `andi $2,$2,0x15` applied to `1 << (type-2)` = {2,4,6}.

    🔴 THE BUG THIS FIXES. 4.5.0 numbered from 1 with four extra types, so the SHIFT
    silently mis-filed half of stock's calibration data:
        wire 3 LASERREF  -> ours 3 LASERREF   accidental match
        wire 4 VAPD      -> ours 4 VAPD       accidental match
        wire 5 CORR      -> ours 5 MPDRESP    *** RX1490 correction into the MPD table ***
        wire 6 TCORREXT  -> ours 6 RSSI1490   *** temperature translation into RSSI1490 ***
    and worse, our OPTIC_STATE_TABLE_INIT gate demanded table_read[] for PTH / MPDRESP /
    RSSI1550 / RF1550, which 7.5.1 HAS NO IOCTL FOR. The gate was unsatisfiable by
    construction, so the FSM could never leave OPTIC_STATE_CONFIG. See the patch header.

    The three ours-only correction tables keep their names because our row layout and the
    OPTIC_CFACTOR_* slots they feed are unchanged — only their wire numbers move out of
    2..6, which makes them unreachable from userland exactly as in the oracle. The two
    renamed-in-7.5.1 survivors are annotated rather than renamed, so that the ~86 existing
    switch arms stay bit-identical and this patch's diff is auditable. */
enum optic_tabletype {
	/*@* Rejected by 7.5.1 (-0xfa1); name not recoverable from the oracle. */
	OPTIC_TABLETYPE_INVALID0 = 0,
	/*@* Rejected by 7.5.1 (-0xfa1). 4.5.0 called this "unknown". */
	OPTIC_TABLETYPE_UNKNOWN = 1,
	/** Bias/modulation current table. 7.5.1 type 2, cal_ibiasimod_table_{set,get}.
	    Set by the DRIVER, never by userland -- the TABLE_INIT gate skips it. */
	OPTIC_TABLETYPE_IBIASIMOD = 2,
	/** Laser reference correction table (ith/se/age). 7.5.1 type 3,
	    cal_laserref_table_{set,get}, goi_table_laser_ref.csv. */
	OPTIC_TABLETYPE_LASERREF = 3,
	/** APD voltage correction table. 7.5.1 type 4, cal_vapd_table_{set,get},
	    goi_table_vapd_bd.csv. */
	OPTIC_TABLETYPE_VAPD = 4,
	/** 1490 nm optical receive power correction table. 7.5.1 type 5, named CORR there
	    (cal_corr_table_{set,get}); its config file is goi_table_rssi1490_corr.csv, which
	    is what identifies the two as the same table. Feeds OPTIC_CFACTOR_RSSI1490. */
	OPTIC_TABLETYPE_RSSI1490 = 5,
	/** Temperature correction table. 7.5.1 type 6, named TCORREXT there
	    (cal_tcorrext_table_{set,get}), goi_table_text_corr.csv. 4-byte rows in
	    table_temperature_nom, which is exactly what our TEMPTRANS path already writes. */
	OPTIC_TABLETYPE_TEMPTRANS = 6,
	/*@ --- no 7.5.1 counterpart: deliberately ABOVE OPTIC_TABLETYPE_INTERN_MAX, so every
	   range check in the driver rejects them and userland can no longer reach them.
	   Verified against a complete FIO_* census of the oracle (spec §7): the only table
	   ioctls are LASERREF / IBIASIMOD / VAPD / CORR / TCORREXT plus GOI_TABLE_{SET,GET}.
	   Their OPTIC_CFACTOR_* slots keep their seeded defaults, which is already what
	   happens today -- stock has never sent any of these tables. */
	/** Laser threshold correction table. 7.5.1 folds this into LASERREF's `ith`. */
	OPTIC_TABLETYPE_PTH = 7,
	/** Monitor photo diode responsivity correction table. 7.5.1: MPD cal is scalars. */
	OPTIC_TABLETYPE_MPDRESP = 8,
	/** 1550 nm optical receive power correction table. */
	OPTIC_TABLETYPE_RSSI1550 = 9,
	/** 1550 nm electrical receive power correction table. */
	OPTIC_TABLETYPE_RF1550 = 10,
	/** Transmit power correction table. */
	OPTIC_TABLETYPE_POWER = 11,
};

/** Table value quality indication. */
enum optic_tableval_quality {
	/** Unknown table quality. */
	OPTIC_TABLEQUAL_UNKNOWN = 0,
	/** Initial value. */
	OPTIC_TABLEQUAL_INITIAL = 1,
	/** Fixed value. */
	OPTIC_TABLEQUAL_FIXSET = 2,
	/** Limit value. */
	OPTIC_TABLEQUAL_BORDER = 3,
	/** Extrapolated value. */
	OPTIC_TABLEQUAL_EXTRAP = 4,
	/** Interpolated value. */
	OPTIC_TABLEQUAL_INTERP = 5,
	/** Calculated value. */
	OPTIC_TABLEQUAL_CALC = 6,
	/** Stored value. */
	OPTIC_TABLEQUAL_STORE = 7,
	/** Measured value. */
	OPTIC_TABLEQUAL_MEAS = 8
};

/** Optical interface configuration type. */
/*@*
   #FAITHFUL-620: the 7.5.1 `config_read[]` SLOT MAP, taken from the oracle.

   This enum exists ONLY to index `optic_control.state.config_read[]` (verified: no
   other use anywhere in the driver, and it is never an ioctl parameter), so it is
   safe to renumber it to the oracle's slot assignment.

   4.5.0 had ELEVEN slots and the INIT->CONFIG gate required ALL of them true. But we
   run the byte-identical STOCK 7.5.1 userland, which only ever issues the 7.5.1 set of
   `*_cfg_set` ioctls -- so the surplus slots stayed false FOREVER, the gate always
   returned refusal, the optic state machine never left INIT, `goi_init_ctrl` never
   reached its tail, and `optic_irq_set(mode, OPTIC_ENABLE)` -- its ONLY ENABLE call
   site -- never ran. Net symptom: pma_tx(56)/pma_rx(57) never registered, while stock
   registers both fiber-less.

   The oracle's 8 slots and their exclusive owners (mod_optic.ko, each `sw 1` verified):
       0 GOI       goi_cfg_set        @0x70cc  (sw 0x7d0 @0x71c4)
       1 RANGE     goi_range_cfg_set  @0x7498  (sw 0x7d4 @0x77e0)
       2 FCSI      fcsi_cfg_set       @0x84d4  (sw 0x7d8 @0x8534)
       3 MM        mm_cfg_set         @0x86a0  (sw 0x7dc @0x885c)
       4 MPD       mpd_cfg_set        @0xc824  (sw 0x7e0 @0xc990)
       5 BOSA_RX   bosa_rx_cfg_set    @0xec1c  (sw 0x7e4 @0xecb4)
       6 BOSA_TX   bosa_tx_cfg_set    @0xed94  (sw 0x7e8 @0xeec4)
       7 DCDC_APD  dcdc_apd_cfg_set   @0x12570 (sw 0x7ec @0x1260c)
   Gate @0x16fc: `li $4,0x20; lw $3,0x7d0($3); bnez; addiu $2,$2,4; bne $2,$4`
   => exactly indices 0..7, no skips, and NO check of the current state.

   ⛔ THREE 4.5.0 SLOTS ARE GONE, AND **OMU CAME OUT OF THE MIDDLE** -- this is NOT a
   truncation. `omu_cfg_set` @0xe800 (size 0x6c, fully disassembled) stores only to
   0x724/0x728/0x72a/0x72b/0x72c: it sets NO flag and never calls optic_state_set, even
   though it IS still a live ioctl. DCDC_CORE and DCDC_DDR have no 7.5.1 handler at all.
   So BOSA_RX/BOSA_TX/DCDC_APD shift DOWN by one; only indices 0..4 coincide with 4.5.0.
   Deleting "the last three" would leave slot 5 permanently 0 and keep the machine stuck.
   (⚠ DCDC was NOT deleted wholesale in 7.5.1 -- the oracle still has 27 `dcdc` symbols
   and a live `dcdc_apd_cfg_set`. Do not "simplify" by ripping the DCDC code out.)

   Full evidence + the state chain: port_scoping/OPTIC_STATE_MACHINE_ORACLE_SPEC.md
*/
enum optic_configtype {
	/** Global optical interface configuration. */
	OPTIC_CONFIGTYPE_GOI,
	/** Value range configuration. */
	OPTIC_CONFIGTYPE_RANGE,
	/** Register configuration. */
	OPTIC_CONFIGTYPE_FCSI,
	/** Measurement module configuration. */
	OPTIC_CONFIGTYPE_MM,
	/** Monitor photo diode configuration. */
	OPTIC_CONFIGTYPE_MPD,
	/** BOSA receive path configuration. */
	OPTIC_CONFIGTYPE_BOSA_RX,
	/** BOSA transmit path configuration. */
	OPTIC_CONFIGTYPE_BOSA_TX,
	/** APD supply DC/DC converter configuration. */
	OPTIC_CONFIGTYPE_DCDC_APD,
	/** Maximum value for configuration type. 7.5.1 = 8 (was 11 in 4.5.0). */
	OPTIC_CONFIGTYPE_MAX
};

/** Conversion factor. */
enum optic_cfactor {
	/** Laser threshold conversion factor. */
	OPTIC_CFACTOR_PTH,
	/** MPD responsivity conversion factor. */
	OPTIC_CFACTOR_MPDRESP,
	/** 1490 nm optical receive power conversion factor. */
	OPTIC_CFACTOR_RSSI1490,
	/** 1550 nm optical receive power conversion factor. */
	OPTIC_CFACTOR_RSSI1550,
	/** 1550 nm electrical receive power conversion factor. */
	OPTIC_CFACTOR_RF1550,
	/** Maximum conversion factor. */
	OPTIC_CFACTOR_MAX
};
/*@ #FAITHFUL-999zzzzzzzzzzh5 (W338, TASKS #411): 7.5.1's temperature-correction row (32 B at optic_control+0x784) holds
   ONE correction factor, at byte 0 (u16 Q11, quality byte at 0x1F), and the oracle's own proc
   string names it "RX1490 factor". The five-slot factor[] above is 4.5.0's layout; the oracle's
   cfactor_table_set/get accept type 0 only and every reader of the factor -- optic_calc_power_rssi1490
   @0x69d4 first -- loads row+0. Ours wrote the RSSI1490 CSV into slot 2 and read slot 0 (zero) => the
   1490 nm power was 0 on fibre and LOS asserted. This is the slot the RX1490 table lands in and is read
   from; slots 1..4 stay as padding (row stride 32). */
#define OPTIC_CFACTOR_RX1490_751 OPTIC_CFACTOR_PTH

/** Optical transmit power level. */
enum optic_powerlevel {
	/** Transmit power level 0 dB. */
	OPTIC_POWERLEVEL_0,
	/** Transmit power level -3 dB. */
	OPTIC_POWERLEVEL_1,
	/** Transmit power level -6 dB. */
	OPTIC_POWERLEVEL_2,
	/** Maximum transmit power level. */
	OPTIC_POWERLEVEL_MAX
};

/** Optical interface gain bank selection. */
enum optic_gainbank {
	/** Gain bank selection for transmit power level 0 dB. */
	OPTIC_GAINBANK_PL0,
	/** Gain bank selection for transmit power level -3 dB. */
	OPTIC_GAINBANK_PL1,
	/** Gain bank selection for transmit power level -6 dB. */
	OPTIC_GAINBANK_PL2,
	/** Global gain bank selection. */
	OPTIC_GAINBANK_GLOBAL,
	/** Maximum gain bank selection. */
	OPTIC_GAINBANK_MAX
};

/** Reference current selection for measurements. */
enum optic_iref {
	/** 20 uA */
	OPTIC_IREF_20UA  = 0,
	/** 100 uA */
	OPTIC_IREF_100UA = 1,
	/** 400 uA */
	OPTIC_IREF_400UA = 2
};

/** Calibration current selection. */
enum optic_cal_current {
	/** Calibration current switched off. */
	OPTIC_CAL_OFF    = 0,
	/** Calibration current switch is open. */
	OPTIC_CAL_OPEN   = 1,
	/** 100 uA calibration current. */
	OPTIC_CAL_100UA  = 2,
	/** 1 mA calibration current. */
	OPTIC_CAL_1MA    = 3,
	/** Calibration current configuration. */
	OPTIC_CAL_CONFIG = 0xFF
};

/** Reference voltage selection. */
enum optic_vref {
	/** 0.0 V */
	OPTIC_VREF_0MV    = 0,
	/** 0.5 V */
	OPTIC_VREF_500MV  = 1,
	/** 1.0 V */
	OPTIC_VREF_1000MV = 2,
	/** 1.5 V */
	OPTIC_VREF_1500MV = 3
};

/** Receive power measurement mode at 1490 nm. */
enum optic_rssi_1490_mode {
	/** Differential power measurement at 1490 nm receive wavelength,
	    using an external shunt resistor. */
	OPTIC_RSSI_1490_DIFFERENTIAL,
	/** Single-ended power measurement at 1490 nm receive wavelength,
	    using an internal shunt resistor. */
	OPTIC_RSSI_1490_SINGLE_ENDED
};

/** Laser current selection. */
enum optic_current_type {
	/** Laser bias current. */
	OPTIC_BIAS,
	/** Laser modulation current. */
	OPTIC_MOD
};

/** Optical interface operation mode. */
enum optic_manage_mode {
	/** No operation mode selected. */
	OPTIC_NOMODE,
	/** Optical module interface (OMU). */
	OPTIC_OMU,
	/** BOSA interface. */
	OPTIC_BOSA,
	/** BOSA interface, using OMU receive input. */
	OPTIC_BOSA_2
};

/** Optical interface interrupts. */
enum optic_irq {
	/** No interrupt. */
	OPTIC_IRQ_NONE,

	/** Interrupt on "signal detect" (SD).*/
	OPTIC_IRQ_SD,
	/** Interrupt on "loss of signal" (LOS). */
	OPTIC_IRQ_LOS,
	/** Interrupt on overload condition (OVL). */
	OPTIC_IRQ_OVL,
	/** Interrupt on CDR "loss of lock" (LOL). */
	OPTIC_IRQ_LOL,

	/** Interrupt on overcurrent condition. */
	OPTIC_IRQ_OV,
	/** Interrupt on P0 Interburst Alarm. */
	OPTIC_IRQ_BP0IBA,
	/** Interrupt on P1 Interburst Alarm. */
	OPTIC_IRQ_BP1IBA,
	/** Interrupt on P0 Intraburst Alarm. */
	OPTIC_IRQ_BP0BA,
	/** Interrupt on P1 Intraburst Alarm. */
	OPTIC_IRQ_BP1BA,
	/** Interrupt on bias current limit violation. */
	OPTIC_IRQ_BIASL,
	/** Interrupt on modulation current limit violation. */
	OPTIC_IRQ_MODL,

	/** Interrupt on yellow temperature alarm set. */
	OPTIC_IRQ_TEMPALARM_YELLOW_SET,
	/** Interrupt on yellow temperature alarm clear. */
	OPTIC_IRQ_TEMPALARM_YELLOW_CLEAR,
	/** Interrupt on red temperature alarm set. */
	OPTIC_IRQ_TEMPALARM_RED_SET,
	/** Interrupt on red temperature alarm clear. */
	OPTIC_IRQ_TEMPALARM_RED_CLEAR
};

/** Interrupt definition. */
typedef void (*optic_isr) (enum optic_irq);
/*@ #FAITHFUL-PORT(473 tx enable status) — 999zzzzzzzzzzl5: returns the backend's status (7.5.1 @0xe3e0 tail-jumps). */
extern int optic_tx_enable (bool enable);

/** Data exchange structure for all ioctl() calls. */
struct optic_exchange {
	/** Error code. */
	int error;
	/** Length of data in bytes.
            The caller has to provide the length of p_data.
            The ioctl call will return the size or zero in case of failure. */
	uint32_t length;
	/** Pointer to source/destination data. */
	void *p_data;
};

/** Structure for direct register access. */
struct optic_reg_set {
	/** Select 8-, 16-, or 32-bit access. */
	uint32_t form;
	/** Register address. */
	ulong_t address;
	/** Register value. */
	uint32_t value;
} __PACKED__;

/** Input structure for register access. */
struct optic_reg_get_in {
	/** Select 8-, 16-, or 32-bit access. */
	uint32_t form;
	/** Register address. */
	ulong_t address;
} __PACKED__;

/** Output structure to access the registers directly. */
struct optic_reg_get_out {
	/** Select 8-, 16-, or 32-bit access.
	- 8: 8-bit access.
	- 16: 16-bit access.
	- 32: 32-bit access.
	- other values: Invalid. */
	uint32_t form;
	/** Register value. */
	uint32_t value;
} __PACKED__;

/** Union to access the registers directly. */
union optic_reg_get {
	/** Input value. */
	struct optic_reg_get_in in;
	/** Output value. */
	struct optic_reg_get_out out;
};

/** Structure for debug level manipulation. */
struct optic_debuglevel {
	/** Debug level selection.
	    Use only values as defined by \ref optic_debug_levels. */
	uint8_t level;
} __PACKED__;

/** Structure to read the version string.
    The string is available as 'what string' within the binary. */
struct optic_versionstring {
	/** Version string. */
	char version[80];
	/*@* Chip-variant name string.
	    🔴 #FAITHFUL-PORT — THIS FIELD WAS MISSING AND ITS ABSENCE WAS A WIRE DEFECT, not a
	    cosmetic gap.  `optic_function_table[4] FIO_OPTIC_VERSION_GET` declares
	    `size_out = sizeof(struct optic_versionstring)`, and `optic_table_dump` measured the
	    ORACLE at **160** against our **80** — so `copy_to_user` wrote 80 bytes into stock
	    userland's 160-byte buffer and left the other 80 as whatever the caller had there.
	    That matters directly for the Huawei-clone strategy, which runs the byte-identical
	    stock `optic`/`ocal` binaries against our driver.
	    The oracle writes the driver version at offset 0 and the chip name at offset **0x50**
	    (`addiu $5,$17,0x50` @0x234, then a 0x50-bounded byte copy) — i.e. two 80-byte
	    strings, which is exactly 160. */
	char chip[80];
} __PACKED__;

/** Structure to set/get the optical interface mode. */
struct optic_mode {
	/** OMU or BOSA mode */
	enum optic_manage_mode mode;
} __PACKED__;

/** Structure to register the isr callback. */
struct optic_register {
	optic_isr callback_isr;
} __PACKED__;

/** Optical receiver voltage level. */
struct optic_voltage {
	/** Voltage, [V] << OPTIC_FLOAT2INTSHIFT_VOLTAGE */
	uint16_t voltage_val;
} __PACKED__;

/** Optical transmit laser current value. */
struct optic_current {
	/** Current, [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT */
	uint16_t current_val;
} __PACKED__;

/** Optical receiver voltage level. */
struct optic_voltage_fine {
	/** Voltage, [V] << OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE */
	/*@ #FAITHFUL-W46 F1 -- 7.5.1 makes this uint32_t, and the oracle SAYS SO IN ITS OWN
	   .rodata: its CLI help text contains the literal "- uint32_t voltage_fine_val" and
	   its printer is "voltage_fine_val=%u", not %hu. Independently, EVERY mm ioctl id
	   carrying this payload encodes _IOC_SIZE 4 (nr 5, 8, 9, 10 are all 0x4004cb0N),
	   while ours emitted 2.
	   ⛔ WIDENING THIS DOES **NOT** MEAN WIDENING THE TABLE ROWS -- see the long comment
	   at mm_function_table slots 5/8/9. The oracle keeps size_out = 2 there, on purpose
	   as far as we can tell, and that is what makes those three verbs report 0. */
	uint32_t voltage_fine_val;
} __PACKED__;

/** Optical transmit laser current value. */
/*@ #FAITHFUL-999zzzg (cal slot 48) — the ours-only `is_positive` byte is DELETED, taking the payload
   from 3 bytes to the oracle's 2.

   THE ORACLE'S REPLY IS ONE unsigned uint16_t, BIG-ENDIAN, AT OFFSET 0, and nothing else:
     0x115cc  sb $4, 0x0($5)      high byte   ($4 = $3 >> 8 @0x115c8)
     0x115d4  sb $3, 0x1($5)      low byte    (in the DELAY SLOT of `jr $ra`)
   Name and unsignedness from the oracle's own usage[] at .rodata+0xd000, whose conversion is `%hu`.
   ⚠ NO TRANSFORM in the getter — `lhu $3, 0x5ae($2)` is copied out verbatim. Returns are exactly
     {0 @0x115c4, -1 @0x115dc}; no callees and no lock.

   ⛔ THE SCALING LIVES ON THE WRITE SIDE AND MUST NOT BE SIMPLIFIED. optic_calc_current_offset
      @0x66c4-0x66dc computes `optic_div_round_u32(x * 1000, 64)` (its shifts compose x125 then x8).
      Do NOT substitute `>> 6`: that discards the round-half-up and changes the reported value.

   ⭐ SAFE TO NARROW BECAUSE THIS STRUCT BACKS EXACTLY ONE WIRE PAYLOAD, which was checked rather
      than assumed: `sizeof(struct optic_current_fine)` appears in ONE table row (cal slot 48). The
      two other functions that mention an `is_positive` take DIFFERENT structs with their own such
      member (`mm_laser_temperature_get` takes optic_temperature, `cal_tscalref_get` takes
      optic_tscalref) — a shared field NAME, not a shared struct.
   ⚠ It is also used as a local by cli_mm_1490_optical_current_get, whose table row already declares
      `sizeof(struct optic_current)` = 2. So this change makes that verb's local type AGREE with its
      row instead of overrunning it by a byte — an incidental repair, and the reason both of its CLI
      printers are updated in the same patch. */
struct optic_current_fine {
	/** Current, [mA] << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE
	    ⚠ big-endian uint16 at offset 0, and the ENTIRE payload. */
	uint16_t current_fine_val;
} __PACKED__;

/** Optical receiver power level. */
struct optic_power {
	/*@* Power, [mW] << OPTIC_FLOAT2INTSHIFT_POWER

	    999m / #195 — WAS `uint16_t`, AND THAT WAS A LIVE WIRE-ABI DEFECT of the #186
	    class (a uint16 where the oracle has a uint32, which on BIG-ENDIAN hands
	    userland the HIGH half).

	    ⭐ THE ORACLE IS UNAMBIGUOUS — mm_1490_optical_power_get @0x8a74, all 12
	      instructions read:
	        8a7c-8a88  sb $zero,0x0($5) .. sb $zero,0x3($5)   <- zeroes FOUR bytes
	        8a8c       lw $3,0x584($2)                        <- a 32-BIT load
	        8a94/8a9c  swl $3,0x0($5) / swr $3,0x3($5)        <- a 32-BIT unaligned store
	      `swl`/`swr` exist only for unaligned access and they move FOUR bytes; a
	      16-bit payload would have been a single `sh`.  Corroborated twice over: the
	      oracle's own CLI help says `- uint32_t power_val`, and its ioctl table row
	      carries size_out = 4 against our 2.

	    🔴 WHY IT MATTERED, and why the bug was invisible: `optic_ioctl` asserts
	      `_IOC_NR(id) == index`, and the NR is 7 on both sides — only the SIZE field
	      of the ioctl number differed.  So stock's request passed every structural
	      check we have and then copied 2 bytes into userland's 4-byte buffer.  On
	      MIPS big-endian those 2 bytes land in the HIGH half, so a real reading of
	      N arrives as N<<16 (or as stale stack, unwritten).  Both `optic_wire_check`
	      (6c) and the table dump saw the size drift; nothing else could.

	    ⚠ THE STRUCT IS USED BY EXACTLY ONE IOCTL — verified before widening, because
	      widening a SHARED payload type changes every verb that uses it (the
	      documented "a constant with TWO meanings" trap).  Its only references are
	      FIO_MM_1490_OPTICAL_POWER_GET, the handler mm_1490_optical_power_get, its
	      drv_optic_api.h declaration and one CLI local.  Nothing else moves.

	    ✅ THE RESIDUE THIS NOTE FILED IS CLOSED by 999zzzzj (r243) — rewritten here rather
	      than appended to, because a note describing a FIXED condition as open is how a row
	      gets re-filed and re-measured. What it said: the oracle's SOURCE field is 32-bit
	      (`lw $3,0x584($2)`, and ctx_access shows optic_check_rx_alarm reading ctrl+0x584
	      with `lw` at 13 sites) while `calibrate.meas_power_1490_rssi` was a `uint16_t`.
	      ⚠ ITS STATED REASON FOR DEFERRING NO LONGER HELD, and that is the part worth
	      keeping: it warned that widening 'cascades into struct optic_bosa_rx_status, which
	      is itself a payload'. By the time anyone looked again, ALL FOUR wire members were
	      already uint32_t (drv_optic_bosa_interface.h:221, goi_interface.h:475/477/479), so
	      widening the internal members moved NO payload byte — the cascade had been fixed by
	      an earlier patch and nothing revisited this half.
	      ⇒ A DEFERRAL IS ONLY VALID WHILE ITS REASON IS: re-check the reason, not just the
	      row. All three internal members (1490_rssi, 1550_rssi, 1550_rf) are now uint32_t;
	      gate 2ef holds the width by comparing optic_calc_power's store mnemonic against the
	      oracle's and asserting the members are 4 bytes apart in our own DWARF. */
	uint32_t power_val;
} __PACKED__;

/** BFD/MPD feedback scaling selection. */
struct optic_bfd {
	/** FCSI gain scaling register */
	uint16_t gvs;
	/** FCSI CTRL0 register */
	uint16_t ctrl0;
} __PACKED__;


/**
   Register Set
   \param optic_reg_set Pointer to \ref optic_reg_set.
*/
#define FIO_OPTIC_REGISTER_SET                 _IOW(OPTIC_MAGIC, 0, struct optic_reg_set)

/** Register Get
   \param optic_reg_get Pointer to \ref optic_reg_get.
*/
#define FIO_OPTIC_REGISTER_GET                 _IOWR(OPTIC_MAGIC, 1, union optic_reg_get)

/**
   Specify the level of debug outputs
   \param optic_debuglevel Pointer to \ref optic_debuglevel.
*/
#define FIO_OPTIC_DEBUGLEVEL_SET               _IOW(OPTIC_MAGIC, 2, struct optic_debuglevel)

/**
   Changes the level of debug outputs
   \param optic_debuglevel Pointer to \ref optic_debuglevel.
*/
#define FIO_OPTIC_DEBUGLEVEL_GET               _IOR(OPTIC_MAGIC, 3, struct optic_debuglevel)

/**
   Return the version information
   \param optic_versionstring Pointer to \ref optic_versionstring.
*/
#define FIO_OPTIC_VERSION_GET                  _IOR(OPTIC_MAGIC, 4, struct optic_versionstring)

/**
   Reset optic module
*/
#define FIO_OPTIC_RESET                        _IO(OPTIC_MAGIC, 5)

/**
   Reset optic module
*/
#define FIO_OPTIC_RECONFIG                     _IO(OPTIC_MAGIC, 6)

/**
   Specify the optic mode BOSA or OMU. Mandatory configuration before
   system startup.
   \param optic_manage_mode Pointer to \ref optic_manage_mode.
*/
#define FIO_OPTIC_MODE_SET                     _IOW(OPTIC_MAGIC, 7, struct optic_mode)

/**
   Register a Interrupt Service Callback Routine.
   \param optic_manage_mode Pointer to \ref optic_manage_mode.
*/
#define FIO_OPTIC_ISR_REGISTER                 _IOW(OPTIC_MAGIC, 8, struct optic_register )
/** 7.5.1 slot 8. The ORACLE's optic_function_table row 8 is named FIO_OPTIC_UNITTEST and carries
    NO handler in any of its three function-pointer words (optic_table_dump: `- / - / -`), with
    sizes 4/0. Same magic, same _IOC_NR, same payload size as the 4.5.0 FIO_OPTIC_ISR_REGISTER
    above, so the WIRE NUMBER is unchanged at 0x8004c808 and slot contiguity is untouched — only
    the name and the handler differ, which is exactly what this patch restores. */
#define FIO_OPTIC_UNITTEST                     _IOW(OPTIC_MAGIC, 8, struct optic_register )

#define OPTIC_MAX                              9

/**
   CLI access
*/
#define FIO_OPTIC_CLI                          _IO(OPTIC_MAGIC, 100)


#ifndef SWIG
int optic_init ( void );
void optic_exit ( void );
#endif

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
