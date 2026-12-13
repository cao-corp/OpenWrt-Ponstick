/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_mm_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, Measurement block.
*/
#ifndef _drv_optic_mm_interface_h_
#define _drv_optic_mm_interface_h_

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

/** \defgroup OPTIC_MM Measurement Module Interface

    This chapter describes the software interface to access and configure the
    GPON Optical Interface Measurement Module.
   @{
*/

/**
	Measurement Module configuration setting.
	Used by \ref FIO_MM_CFG_SET and \ref FIO_MM_CFG_GET.
*/
struct optic_mm_config {
	/** tscal_ref - temperature sensor characteristic (K/mV). */
	uint16_t tscal_ref;
	/** pnR - external resistance (Ohm). */
	uint16_t pn_r;
	/** RSSI 1490 measurement method */
	enum optic_rssi_1490_mode rssi_1490_mode;
	/** Iref - measurement current definition for external measurements. */
	enum optic_iref pn_iref;
	/** Correction factor, << OPTIC_FLOAT2INTSHIFT_CORRFACTOR */
	uint16_t rssi_1490_dark_corr;
	/** RSSI 1490 shunt resistor, << 0 */
	uint16_t rssi_1490_shunt_res;
	/** RSSI 1550 Vref (1/2/3) = 0.5V 1.0V 1.5V */
	enum optic_vref rssi_1550_vref;
	/** RF 1550 Vref (1/2/3) = 0.5V 1.0V 1.5V */
	enum optic_vref rf_1550_vref;
	/** RSSI 1490 scal ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF */
	uint16_t rssi_1490_scal_ref;
	/** RSSI 1550 scal ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF */
	uint16_t rssi_1550_scal_ref;
	/** RF 1550 scal ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF */
	uint16_t rf_1550_scal_ref;
	/*@* RSSI 1490 parabolic ref, << OPTIC_FLOAT2INTSHIFT_PSCALREF.
	   ⚠ SIGNED on the 7.5.1 wire (`int16_t` in the oracle's usage[]). Same width as the
	   uint16_t we had, so no field shifts -- but a negative reference used to read as
	   ~65000, which is why this is a real fix and not a cosmetic retype. */
	int16_t rssi_1490_parabolic_ref;
	/** RSSI 1490 dark current ref, << OPTIC_FLOAT2INTSHIFT_CURRENT_FINE */
	uint16_t rssi_1490_dark_ref;
	/** RSSI_autolevel switch for automatic power leveling.
	   🔴 uint32_t, NOT bool -- see the layout note at the end of this struct. */
	uint32_t RSSI_autolevel;
	/** RSSI1490 low threshold for automatic power leveling */
	uint32_t RSSI_1490threshold_low;
	/** RSSI1490 high threshold for automatic power leveling */
	uint32_t RSSI_1490threshold_high;
	/** Temperature source select. */
	uint32_t t_src;
	/** VDD scaling reference for the temperature sensor. */
	uint16_t vdd_scal;
	/** V(0K) reference temperature for the temperature sensor. */
	uint16_t v0k_tref;
} __PACKED__;

/*@* Compile-time proof that the 7.5.1 mm_cfg wire payload is 54 bytes (patch 830, #186).
   MEASURED, not inferred: the oracle's `mm_cfg_get` @.text+0x8b00 does
   `memset(param, 0, 0x36)` -- `addiu $6, $zero, 0x36` @0x8b20, with the following `jal`'s
   R_MIPS_26 relocation naming `memset`. (llvm-objdump's own label annotation on that jal reads
   `<optic_sgmii_clk_set_register>` and is MEANINGLESS in a relocatable object -- always read
   the relocation, never the label.) 0x36 = 54, which is exactly the sum of the 19 field widths
   the oracle's usage[] declares.

   🔴 WHAT WAS WRONG, AND IT IS THE PATCH-820 DEFECT AGAIN, ONE STRUCT OVER.
   `RSSI_autolevel` was declared `bool` (1 byte) against the oracle's `uint32_t` (4). We are
   BIG-ENDIAN, so our 1-byte read landed on the HIGH byte of stock's 32-bit value -- always 0
   for any value below 0x01000000, i.e. `RSSI_autolevel` read FALSE unconditionally. Worse, the
   missing 3 bytes SHIFTED EVERY FOLLOWING FIELD: `RSSI_1490threshold_low` and `_high` were
   reassembled from bytes straddling two neighbours. And `t_src`, `vdd_scal` and `v0k_tref` --
   the temperature-sensor references -- were absent from our struct entirely, so stock supplied
   them and we dropped them on the floor.
   ⭐ WHY IT MATTERS HERE SPECIFICALLY: `mm_cfg_set` is one of the ELEVEN verbs stock userland
   issues as a BINARY ioctl (measured: `strings optic.real ocal.real | grep 'ioctl access'`),
   so this payload really does arrive with the oracle's layout, and it configures the
   measurement module that patch 820 brings to life for the first time. Landing 820 without
   this would have activated the measure loop against a corrupted configuration and made the
   result of the whole experiment ambiguous. */
typedef char optic830_mm_config_is_54[
	(sizeof(struct optic_mm_config) == 54) ? 1 : -1];

/**
	Measurement Module temperature measurement result.
	Used by \ref FIO_MM_DIE_TEMPERATURE_GET and
	\ref FIO_MM_LASER_TEMPERATURE_GET.
*/
struct optic_temperature {
	/** Temperature value, given in 1 K, set to 0xFFFF if invalid.
	    Typical values are in the range from 233 (-40 deg C)
	    to 423 (+150 deg C) for the die temperature
	    and up to 363 (+90 deg C) for the external laser temperature. */
	uint16_t temperature;
} __PACKED__ ;

/**
   Set the configuration for measurement block.

   \param optic_mm_config Pointer to \ref optic_mm_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_CFG_SET _IOW(OPTIC_MM_MAGIC, 0, struct optic_mm_config)

/**
   Read back the measurement block configuration.

   \param optic_mm_config Pointer to \ref optic_mm_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_CFG_GET _IOR(OPTIC_MM_MAGIC, 1, struct optic_mm_config)

/**
   Read back the measured internal temperature.

   \param optic_temperature Pointer to \ref optic_temperature.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_DIE_TEMPERATURE_GET _IOR(OPTIC_MM_MAGIC, 2, struct optic_temperature)

/**
   Read back the measured external temperature.

   \param optic_temperature Pointer to \ref optic_temperature.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_LASER_TEMPERATURE_GET _IOR(OPTIC_MM_MAGIC, 3, struct optic_temperature)

/*@*
   Program the laser temperature: convert a nominal temperature to the corrected
   scale and store it in calibrate.temperature_ext.

   \param optic_temperature  temperature, 16-bit, in the NOMINAL scale

   \remarks 7.5.1 slot 4, and 🔴 THE SLOT THAT WAS MISSING. Its absence shifted
            EVERY later mm verb down by one, so our ioctl numbers 5..8 named the
            wrong quantity: stock asking for mm ioctl 5 (1490 optical VOLTAGE)
            reached our 1490 optical CURRENT handler. One absent row, seven wrong
            slots — the #143 class, on the live measurement path.
   \remarks _IOW, not _IOR: it is the only mm verb with an INPUT (table 2/0).
*/
#define FIO_MM_LASER_TEMPERATURE_SET _IOW(OPTIC_MM_MAGIC, 4, struct optic_temperature)

/**
   Read back the measured optical receive voltage at 1490 nm.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_1490_OPTICAL_VOLTAGE_GET _IOR(OPTIC_MM_MAGIC, 5, struct optic_voltage_fine)

/**
   Read back the measured optical receive current at 1490 nm.

   \param optic_current Pointer to \ref optic_current.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_1490_OPTICAL_CURRENT_GET _IOR(OPTIC_MM_MAGIC, 6, struct optic_current_fine)

/**
   Read back the measured optical receive power at 1490 nm.

   \param optic_current Pointer to \ref optic_current.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_1490_OPTICAL_POWER_GET _IOR(OPTIC_MM_MAGIC, 7, struct optic_power)

/**
   Read back the measured optical receive voltage at 1550 nm.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_1550_OPTICAL_VOLTAGE_GET _IOR(OPTIC_MM_MAGIC, 8, struct optic_voltage_fine)

/**
   Read back the measured electrical receive voltage at 1550 nm.

   \param optic_voltage Pointer to \ref optic_voltage.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MM_1550_ELECTRICAL_VOLTAGE_GET _IOR(OPTIC_MM_MAGIC, 9, struct optic_voltage_fine)

/**
   Read back the DDMI electrical voltage (the external temperature-sensor pad).

   \param optic_voltage_fine Pointer to \ref optic_voltage_fine.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - OPTIC_STATUS_CAL_CONFIG_INCOMPLETE while the post-init settling countdown runs
   - An error code in case of error.
*/
/*@ #FAITHFUL-W46 F5: the oracle's id is 0x4004cb0a, read out of mm_function_table slot 10
   word 0 (.rodata+0x71c + 10*28). With OPTIC_MM_MAGIC 203 == 0xcb, nr 10, and
   sizeof(struct optic_voltage_fine) == 4 after 999zzzzc6, _IOR reproduces it exactly.
   ⛔ optic_ioctl asserts _IOC_NR(id) == index, so this MUST stay slot 10 and the table row
   below must stay last -- a hole makes every slot above it return -EINVAL. */
#define FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET _IOR(OPTIC_MM_MAGIC, 10, struct optic_voltage_fine)

#define OPTIC_MM_MAX 11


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
#endif                          /* _drv_optic_mm_interface_h_ */
