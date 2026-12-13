/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, DC/DC DDR Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_DCDC_DDR_INTERNAL DC/DC DDR Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_dcdc_ddr_interface.h"

#include "drv_optic_calc.h"
#include "drv_optic_dcdc_ddr.h"
#include "drv_optic_ll_dcdc_ddr.h"

/*@ #FAITHFUL-999zzzzzzz7 / W1393: the ours-only SoC DDR supply surface that lived here is DELETED (W1393,
   999zzzzzzzzzzzzzzz1) — dcdc_ddr_function_table (FIO_DCDC_DDR_*), its five handlers
   dcdc_ddr_cfg_set / _cfg_get / _enable / _disable / _status_get, and optic_dcdc_ddr_voltage_get.
   7.5.1 has none of it: magics 210/211 and the ten FIO_DCDC_{CORE,DDR}_* ids occur 0x in the oracle (positive
   control dcdc_apd_function_table), and no dispatcher of ours had reached the two tables since 999zzzzc2 /
   999zzzza1 (gate 2eq). 7.5.1 never touches the DDR block (W100: `dcdc_ddr' is never even ioremapped). */

/*! @} */

/*! @} */
