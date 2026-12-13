/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, DC/DC CORE Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_DCDC_CORE_INTERNAL DC/DC CORE Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_dcdc_core_interface.h"

#include "drv_optic_calc.h"
#include "drv_optic_dcdc_core.h"
#include "drv_optic_ll_dcdc_core.h"

/*@ #FAITHFUL-999zzzzzzz7 / W1393: the ours-only SoC CORE supply surface that lived here is DELETED (W1393,
   999zzzzzzzzzzzzzzz1) — dcdc_core_function_table (FIO_DCDC_CORE_*), its five handlers
   dcdc_core_cfg_set / _cfg_get / _enable / _disable / _status_get, and optic_dcdc_core_voltage_get.
   7.5.1 has none of it: magics 210/211 and the ten FIO_DCDC_{CORE,DDR}_* ids occur 0x in the oracle (positive
   control dcdc_apd_function_table), and no dispatcher of ours had reached the two tables since 999zzzzc2 /
   999zzzza1 (gate 2eq). The one core-rail action 7.5.1 performs, optic_ll_dcdc_core_restore_hw_values (its reboot
   notifier), stays in drv_optic_ll_dcdc_core.c. */

/*! @} */

/*! @} */
