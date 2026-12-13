/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_optic_api.h"
#include "drv_optic_cli_core.h"
#include "drv_optic_timer.h"
#include "drv_optic_interface.h"
#include "drv_optic_common.h"
#include "drv_optic_calc.h"
#include "drv_optic_mpd.h"
#include "drv_optic_mm.h"
#include "drv_optic_dcdc_apd.h"
#include "drv_optic_register.h"
#include "drv_optic_event_interface.h"
#include "drv_optic_bosa.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_gpio.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_reg_base.h"

#include "drv_optic_ll_pll.h"
#include "drv_optic_ll_sys_gpon.h"
#include "drv_optic_ll_status.h"

#if defined(LINUX) && defined(__KERNEL__)
/*@ #FAITHFUL-FIX(cfactor quality unaligned): put_unaligned in optic_cfactor_table_get */
#include <linux/unaligned.h>
#endif

/** chip version, used by is_falcon_chip_a1x/a2x() */
enum optic_chip chip_version;

static enum optic_errorcode optic_increase_age (struct optic_control *p_ctrl);
static __always_inline void dualloop ( struct optic_control *p_ctrl );

#ifdef INCLUDE_DEBUG_SUPPORT
#  if defined(__GNUC__)
#     if defined(__KERNEL__)
const char *optic_dbg_str[] = { KERN_INFO, KERN_WARNING , KERN_ERR, "" };
#     else
const char *optic_dbg_str[] = { " msg - ", " wrn - ", " err - ", "" };
#     endif


int optic_debug_print ( const enum optic_debug_levels level,
                        const char *format, ... )
{
	int ret = 0;
	va_list ap;

	if ((level < OPTIC_DBG_OFF) && (level >= optic_debug_level)) {
		va_start(ap, format);
#     if defined(__KERNEL__)
		/*@ #KERNEL-API-999zzzzzzzzzzj3: 7.5.1 makes three calls here (printk prefix, vprintk,
		   printk terminator) and 3.10 merged them into one line. 6.12 continues a record only on
		   KERN_CONT, so the same calls logged "[optic]" alone at the caller's level and the message
		   on a record of its own at the DEFAULT level. One record, level first, as stock logs it. */
		{
			struct va_format vaf;

			vaf.fmt = format;
			vaf.va = &ap;
			ret = printk("%s" DEBUG_PREFIX " %pV" OPTIC_CRLF, optic_dbg_str[level], &vaf);
		}
#     else
		ret = printf(DEBUG_PREFIX "%s", optic_dbg_str[level]);
		ret = vprintf(format, ap);
		ret = printf(OPTIC_CRLF);
#     endif
		va_end(ap);
	}
	return ret;
}
#  else
int optic_debug_print_err ( const char *format, ... )
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = fprintf(stdout, DEBUG_PREFIX " err - ");
	ret = vfprintf(stdout, format, ap);
	ret = fprintf(stdout, OPTIC_CRLF);
	va_end(ap);

	return ret;
}

int optic_debug_print_wrn ( const char *format, ... )
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = fprintf(stdout, DEBUG_PREFIX " wrn - ");
	ret = vfprintf(stdout, format, ap);
	ret = fprintf(stdout, OPTIC_CRLF);
	va_end(ap);

	return ret;
}

int optic_debug_print_msg ( const char *format, ... )
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = fprintf(stdout, DEBUG_PREFIX " msg - ");
	ret = vfprintf(stdout, format, ap);
	ret = fprintf(stdout, OPTIC_CRLF);
	va_end(ap);

	return ret;
}
#  endif
#endif

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_COMMON_INTERNAL Optic Common Driver Interface - Internal
   @{
*/

/** what string support, driver version string */
const char optic_whatversion[] = OPTIC_WHAT_STR;

/** pointer to control structures. */
struct optic_control optic_ctrl[OPTIC_INSTANCES_MAX];

/*@ #FAITHFUL-710: pin the 7.5.1 table geometry at COMPILE time.
   These are ABI, recovered from the oracle (OPTIC_STATE_MACHINE_ORACLE_SPEC.md §2/§7) and
   corroborated by the stock userland binary's own `table_read=(%u %u %u %u %u)`. They are
   asserted rather than commented because the widths are DERIVED from the enum: a future
   edit that adds a type inside 2..6, or moves INTERN_MAX, silently re-sizes two arrays and
   shifts every index. The 4-wide quality[] is the one that bites -- before this patch four
   /proc reads indexed it at 5/6/7/8. */
typedef char optic710_table_read_is_5[
	(sizeof(((struct optic_state *)0)->table_read) == 5) ? 1 : -1];
typedef char optic710_corr_quality_is_4[
	(sizeof(((struct optic_table_temperature_corr *)0)->quality) == 4) ? 1 : -1];
typedef char optic710_nom_quality_is_1[
	(sizeof(((struct optic_table_temperature_nom *)0)->quality) == 1) ? 1 : -1];
/* The wire values themselves, so a renumber cannot happen silently. */
typedef char optic710_wire_values[
	(OPTIC_TABLETYPE_IBIASIMOD == 2 && OPTIC_TABLETYPE_LASERREF == 3 &&
	 OPTIC_TABLETYPE_VAPD == 4 && OPTIC_TABLETYPE_RSSI1490 == 5 &&
	 OPTIC_TABLETYPE_TEMPTRANS == 6 && OPTIC_TABLETYPE_PTH > 6 &&
	 OPTIC_TABLETYPE_MPDRESP > 6 && OPTIC_TABLETYPE_RSSI1550 > 6 &&
	 OPTIC_TABLETYPE_RF1550 > 6) ? 1 : -1];



enum optic_errorcode optic_temptrans_size_get ( const enum optic_tabletype
						type,
						uint8_t *size )
{
	switch (type) {
	/*@ #FAITHFUL-710: PTH / MPDRESP / RSSI1550 / RF1550 dropped -- they are now above
	   OPTIC_TABLETYPE_INTERN_MAX and 7.5.1 has no ioctl for them. This helper sizes the
	   ioctl layer's copy_{from,to}_user (drv_optic_linux.c set/get arms), so it must not
	   hand back a size for a type goi_table_set will then refuse: the oracle's
	   optic_temptrans_size_get @0x6b0 bounds with `sltiu $2,$4,0x7`, i.e. 7 is OUT. */
	case OPTIC_TABLETYPE_RSSI1490:		/* 7.5.1 type 5 = CORR */
		*size = sizeof(struct optic_tt_factor);
		break;
	case OPTIC_TABLETYPE_LASERREF:
		*size = sizeof(struct optic_tt_laserref);
		break;
	case OPTIC_TABLETYPE_IBIASIMOD:
		*size = sizeof(struct optic_tt_ibiasimod);
		break;
	case OPTIC_TABLETYPE_VAPD:
		*size = sizeof(struct optic_tt_vapd);
		break;
	case OPTIC_TABLETYPE_TEMPTRANS:
		*size = sizeof(struct optic_tt_temptrans);
		break;
	default:
		OPTIC_DEBUG_ERR("unsupported tabletype %d", type);
		return OPTIC_STATUS_POOR;
	}
	return OPTIC_STATUS_OK;
}


static enum optic_errorcode optic_table_completion ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t tabletemp_min, tabletemp_max;

	tabletemp_min = p_ctrl->config.range.tabletemp_extcorr_min;
	tabletemp_max = p_ctrl->config.range.tabletemp_extcorr_max;

	if (p_ctrl->state.current_state != OPTIC_STATE_TABLE_INIT)
		return OPTIC_STATUS_ERR;

	ret = optic_check_age ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;


	if (IFXOS_MutexGet(&p_ctrl->access.table_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_calc_ibiasimod ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
		IFXOS_MutexRelease(&p_ctrl->access.table_lock);
		OPTIC_DEBUG_ERR("optic_calc_ibiasimod(): %d", ret);
			return ret;
	}

	ret = optic_complete_table ( p_ctrl, OPTIC_TABLETYPE_IBIASIMOD,
					   tabletemp_min, tabletemp_max );

	IFXOS_MutexRelease(&p_ctrl->access.table_lock);

	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_complete_table(): %d", ret);
		return ret;
	}

	/* mark table as read */
	p_ctrl->state.table_read[OPTIC_TABLETYPE_IBIASIMOD -
	                         OPTIC_TABLETYPE_INTERN_MIN] = true;

	optic_state_set(p_ctrl, OPTIC_STATE_TABLE_CALC);

	return ret;
}


enum optic_errorcode optic_init_temptable ( struct optic_control *p_ctrl,
                                            const enum optic_tabletype type )
{
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;
	uint16_t i, tabletemp_min, tabletemp_max, fkt, ith, se, age,
	         ibias, imod, vapd, sat;
	uint8_t pl, t;
	enum optic_tableval_quality init;
	struct optic_factor *tfact;

/** \todo cleanup start without tables */
#ifndef OPTIC_LIBRARY
	fkt = 0;
	ith = 0;
	se = 0;
	age = 0;
	ibias = 0;
	imod = 0;
	vapd = 0;
	sat = 0;
	init = OPTIC_TABLEQUAL_INITIAL;
#else
	/*330K: Ibias/Imod [ref|-3dB|-6dB]:    5.69/29.79    5.11/14.69    4.70/ 6.85 (6)
      	Pth factor, Ith/SE, age:       1.000 (2)     4.17/121.17 (4)     0:00:00
      	MPDrespCorr factor, Vapd/sat:  1.000 (2)    45.10/112 (6)
      	factor [RX1490|RX1550|RF1550]: 1.000 (2)     1.000 (2)     1.000 (2) */
	fkt = 1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR;
	ith = 4 << OPTIC_FLOAT2INTSHIFT_CURRENT;
	se = 121 << OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY;
	age = 0;
	ibias = 6 << OPTIC_FLOAT2INTSHIFT_CURRENT;
	imod = 30 << OPTIC_FLOAT2INTSHIFT_CURRENT;
	vapd = 45 << OPTIC_FLOAT2INTSHIFT_VOLTAGE;
	sat = 112;
	init = OPTIC_TABLEQUAL_FIXSET;
#endif

	if ((type >= OPTIC_TABLETYPE_TEMP_CORR_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_CORR_MAX)) {
	    	t = type - OPTIC_TABLETYPE_TEMP_CORR_MIN;
	    	tabletemp_min = p_ctrl->config.range.tabletemp_extcorr_min;
	    	tabletemp_max = p_ctrl->config.range.tabletemp_extcorr_max;
	    	table_corr = p_ctrl->table_temperature_corr;
	} else
	if ((type >= OPTIC_TABLETYPE_TEMP_NOM_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_NOM_MAX)) {
	    	t = type - OPTIC_TABLETYPE_TEMP_NOM_MIN;
	    	tabletemp_min = p_ctrl->config.range.tabletemp_extnom_min;
	    	tabletemp_max = p_ctrl->config.range.tabletemp_extnom_max;
	    	table_nom = p_ctrl->table_temperature_nom;
	} else
		return OPTIC_STATUS_POOR;

	if (tabletemp_min >= tabletemp_max)
		return OPTIC_STATUS_ERR;

	for (i=0; i<=tabletemp_max-tabletemp_min; i++) {
		switch (type) {
		case OPTIC_TABLETYPE_PTH:
		case OPTIC_TABLETYPE_MPDRESP:
		case OPTIC_TABLETYPE_RSSI1490:
		case OPTIC_TABLETYPE_RSSI1550:
		case OPTIC_TABLETYPE_RF1550:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			tfact = table_corr[i].factor;
			switch (type) {
			case OPTIC_TABLETYPE_PTH:
				tfact[OPTIC_CFACTOR_PTH].corr_factor = fkt;
				break;
			case OPTIC_TABLETYPE_MPDRESP:
				tfact[OPTIC_CFACTOR_MPDRESP].corr_factor = fkt;
				break;
			case OPTIC_TABLETYPE_RSSI1490:
				/*@ #FAITHFUL-999zzzzzzzzzzh5: slot 0 -- oracle optic_init_temptable `sh $zero,0x0($3)` @0x7d0 */
				tfact[OPTIC_CFACTOR_RX1490_751].corr_factor = fkt;
				break;
			case OPTIC_TABLETYPE_RSSI1550:
				tfact[OPTIC_CFACTOR_RSSI1550].corr_factor = fkt;
				break;
			case OPTIC_TABLETYPE_RF1550:
				tfact[OPTIC_CFACTOR_RF1550].corr_factor = fkt;
				break;
			default:
				break;
			}
			break;
		case OPTIC_TABLETYPE_LASERREF:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			table_corr[i].laserref.ith = ith;
			table_corr[i].laserref.se = se;
			table_corr[i].laserref.age = age;
			break;
		case OPTIC_TABLETYPE_IBIASIMOD:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			for (pl = OPTIC_POWERLEVEL_0;
			     pl <= OPTIC_POWERLEVEL_2; pl++) {
				table_corr[i].ibiasimod.ibias[pl] = ibias;
				table_corr[i].ibiasimod.imod[pl] = imod;
			}
			break;
		case OPTIC_TABLETYPE_VAPD:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			table_corr[i].vapd.vref = vapd;
			table_corr[i].vapd.sat = sat;
			break;
		case OPTIC_TABLETYPE_TEMPTRANS:
			if (table_nom == NULL)
				return OPTIC_STATUS_ERR;
/** \todo cleanup start without tables */
#ifndef OPTIC_LIBRARY
			table_nom[i].temptrans.temp_corr = 0;
#else
			table_nom[i].temptrans.temp_corr = tabletemp_min + i;
#endif
			break;
		default:
			OPTIC_DEBUG_ERR("unsupported tabletype %d", type);
			return OPTIC_STATUS_POOR;
		}

		if (table_corr != NULL)
			table_corr[i].quality[t] = init;

		if (table_nom != NULL)
			table_nom[i].quality[t] = init;
	}

	p_ctrl->state.table_read[t] = false;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_write_temptable ( struct optic_control *p_ctrl,
                                             const enum optic_tabletype type,
                                             const uint16_t tabledepth,
                                             const void *p_transfertable,
                                             uint16_t *valuetemp_min,
                                             uint16_t *valuetemp_max,
                                             bool *complete )
{
	uint16_t pl;
	uint16_t i;
	uint8_t t;
	uint16_t temp, tabletemp_min, tabletemp_max;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;
	struct optic_tt_factor *p_factor = NULL;
	struct optic_tt_laserref *p_laserref = NULL;
	struct optic_tt_ibiasimod *p_ibiasimod = NULL;
	struct optic_tt_vapd *p_vapd = NULL;
	struct optic_tt_temptrans *p_temptrans = NULL;
	struct optic_factor *tfact;

	if ((valuetemp_min == NULL) || (valuetemp_max == NULL) ||
	    (complete == NULL))
		return OPTIC_STATUS_ERR;

	if (p_transfertable == NULL)
		return OPTIC_STATUS_ERR;

	if ((type >= OPTIC_TABLETYPE_TEMP_CORR_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_CORR_MAX)) {
	    	t = type - OPTIC_TABLETYPE_TEMP_CORR_MIN;
		tabletemp_min = p_ctrl->config.range.tabletemp_extcorr_min;
		tabletemp_max = p_ctrl->config.range.tabletemp_extcorr_max;
	    	table_corr = p_ctrl->table_temperature_corr;
	} else
	if ((type >= OPTIC_TABLETYPE_TEMP_NOM_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_NOM_MAX)) {
	    	t = type - OPTIC_TABLETYPE_TEMP_NOM_MIN;
		tabletemp_min = p_ctrl->config.range.tabletemp_extnom_min;
		tabletemp_max = p_ctrl->config.range.tabletemp_extnom_max;
	    	table_nom = p_ctrl->table_temperature_nom;
	} else
		return OPTIC_STATUS_POOR;

	switch (type) {
	case OPTIC_TABLETYPE_PTH:
	case OPTIC_TABLETYPE_MPDRESP:
	case OPTIC_TABLETYPE_RSSI1490:
	case OPTIC_TABLETYPE_RSSI1550:
	case OPTIC_TABLETYPE_RF1550:
		p_factor = (struct optic_tt_factor *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_LASERREF:
		p_laserref = (struct optic_tt_laserref *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_IBIASIMOD:
		p_ibiasimod = (struct optic_tt_ibiasimod *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_VAPD:
		p_vapd = (struct optic_tt_vapd *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_TEMPTRANS:
		p_temptrans = (struct optic_tt_temptrans *) p_transfertable;
		break;
	default:
		OPTIC_DEBUG_ERR("unsupported tabletype %d", type);
		return OPTIC_STATUS_POOR;
	}

	/*@ #FAITHFUL-DEVIATION(temp table null), W404 CAL-11 / W418: the store loop below writes
	   through the selected table with no NULL test (oracle `lw 0x784'/`lw 0x788' @0x94c/@0x998;
	   the only beqz on them, @0xc2c/@0xc54, are in the gap scan). Before the first range set the
	   range is 0..0, so a GOI_TABLE_SET entry at temperature 0 stores through NULL. -1 is this
	   function's own argument-error code (@0x918). Exactly one of the two is selected above. */
	if ((table_corr == NULL) && (table_nom == NULL))
		return OPTIC_STATUS_ERR;

	*valuetemp_min = tabletemp_max;
	*valuetemp_max = tabletemp_min;

	for (i=0; i<tabledepth; i++) {
		switch (type) {
		case OPTIC_TABLETYPE_PTH:
		case OPTIC_TABLETYPE_MPDRESP:
		case OPTIC_TABLETYPE_RSSI1490:
		case OPTIC_TABLETYPE_RSSI1550:
		case OPTIC_TABLETYPE_RF1550:
			temp = p_factor[i].temp;
			break;
		case OPTIC_TABLETYPE_LASERREF:
			temp = p_laserref[i].temp;
			break;
		case OPTIC_TABLETYPE_IBIASIMOD:
			temp = p_ibiasimod[i].temp;
			break;
		case OPTIC_TABLETYPE_VAPD:
			temp = p_vapd[i].temp;
			break;
		case OPTIC_TABLETYPE_TEMPTRANS:
			temp = p_temptrans[i].temp;
			break;
		default:
			OPTIC_DEBUG_ERR("unsupported tabletype %d", type);
			return OPTIC_STATUS_POOR;
		}

		/* ignore all temp values outside the temperature table */
		if ((temp < tabletemp_min) || (temp > tabletemp_max))
			continue;

		/* note min/max defined temperature for upper/lower gap */
		if (temp < *valuetemp_min)
			*valuetemp_min = temp;
		if (temp > *valuetemp_max)
			*valuetemp_max = temp;

		temp -= tabletemp_min;
		/* set value and note quality */
		switch (type) {
		case OPTIC_TABLETYPE_PTH:
		case OPTIC_TABLETYPE_MPDRESP:
		case OPTIC_TABLETYPE_RSSI1490:
		case OPTIC_TABLETYPE_RSSI1550:
		case OPTIC_TABLETYPE_RF1550:
			tfact = table_corr[temp].factor;
			switch (type) {
			case OPTIC_TABLETYPE_PTH:
				tfact[OPTIC_CFACTOR_PTH].corr_factor =
							p_factor[i].corr_factor;
				break;
			case OPTIC_TABLETYPE_MPDRESP:
				tfact[OPTIC_CFACTOR_MPDRESP].corr_factor =
							p_factor[i].corr_factor;
				break;
			case OPTIC_TABLETYPE_RSSI1490:
				/*@ #FAITHFUL-999zzzzzzzzzzh5: slot 0 -- oracle optic_write_temptable `sh $5,0x0($3)` @0xafc */
				tfact[OPTIC_CFACTOR_RX1490_751].corr_factor =
							p_factor[i].corr_factor;
				break;
			case OPTIC_TABLETYPE_RSSI1550:
				tfact[OPTIC_CFACTOR_RSSI1550].corr_factor =
							p_factor[i].corr_factor;
				break;
			case OPTIC_TABLETYPE_RF1550:
				tfact[OPTIC_CFACTOR_RF1550].corr_factor =
							p_factor[i].corr_factor;
				break;
			default:
				break;
			}
			table_corr[temp].quality[t] = p_factor[i].quality;
			break;
		case OPTIC_TABLETYPE_LASERREF:
			table_corr[temp].laserref.ith = p_laserref[i].ith;
			table_corr[temp].laserref.se = p_laserref[i].se;
			table_corr[temp].laserref.age = p_laserref[i].age;
			table_corr[temp].quality[t] = p_laserref[i].quality;
			break;
		case OPTIC_TABLETYPE_IBIASIMOD:
			for (pl=0; pl<3; pl++) {
				table_corr[temp].ibiasimod.ibias[pl] =
						p_ibiasimod[i].ibias[pl];
				table_corr[temp].ibiasimod.imod[pl] =
						p_ibiasimod[i].imod[pl];
			}
			/* old measured value? mark as "old" stored one -
			   to differ from new measurement */
			if (p_ibiasimod[i].quality == OPTIC_TABLEQUAL_MEAS)
			     	table_corr[temp].quality[t] =
			     				OPTIC_TABLEQUAL_STORE;
			else
				table_corr[temp].quality[t] =
							p_ibiasimod[i].quality;
			break;
		case OPTIC_TABLETYPE_VAPD:
			table_corr[temp].vapd.vref = p_vapd[i].vref;
			table_corr[temp].vapd.sat = p_vapd[i].sat;
			table_corr[temp].quality[t] = p_vapd[i].quality;;
			break;
		case OPTIC_TABLETYPE_TEMPTRANS:
			table_nom[temp].temptrans.temp_corr =
						p_temptrans[i].temp_corr;
			table_nom[temp].quality[t] = p_temptrans[i].quality;
			break;
		default:
			OPTIC_DEBUG_ERR("unsupported type %d", type);
			return OPTIC_STATUS_POOR;
		}
	}

	/* search for gaps, if table is filled completly */
	*complete = true;
	for (i=0; i<=tabletemp_max-tabletemp_min; i++) {
		if ((table_corr != NULL) &&
		    (table_corr[i].quality[t] == OPTIC_TABLEQUAL_INITIAL)) {
		    	*complete = false;
		    	break;
		}
		if ((table_nom != NULL) &&
		    (table_nom[i].quality[t] == OPTIC_TABLEQUAL_INITIAL)) {
		    	*complete = false;
		    	break;
		}
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_read_temptable ( struct optic_control *p_ctrl,
                                            const enum optic_tabletype type,
                                            const uint16_t tabledepth_max,
                                            void *p_transfertable,
                                            enum optic_tableval_quality quality,
                                            uint16_t *tabledepth )
{
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	uint8_t t;
	uint16_t temp, temp_index, tabletemp_min, tabletemp_max;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;
	struct optic_tt_factor *p_factor = NULL;
	struct optic_tt_laserref *p_laserref = NULL;
	struct optic_tt_ibiasimod *p_ibiasimod = NULL;
	struct optic_tt_vapd *p_vapd = NULL;
	struct optic_tt_temptrans *p_temptrans = NULL;
	struct optic_factor *tfact;

	if ((p_transfertable == NULL) || (tabledepth == NULL))
		return OPTIC_STATUS_ERR;

	*tabledepth = 0;

	if ((type >= OPTIC_TABLETYPE_TEMP_CORR_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_CORR_MAX)) {
	    	t = type - OPTIC_TABLETYPE_TEMP_CORR_MIN;
		tabletemp_min = p_ctrl->config.range.tabletemp_extcorr_min;
		tabletemp_max = p_ctrl->config.range.tabletemp_extcorr_max;
	    	table_corr = p_ctrl->table_temperature_corr;
	} else
	if ((type >= OPTIC_TABLETYPE_TEMP_NOM_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_NOM_MAX)) {
	    	t = type - OPTIC_TABLETYPE_TEMP_NOM_MIN;
		tabletemp_min = p_ctrl->config.range.tabletemp_extnom_min;
		tabletemp_max = p_ctrl->config.range.tabletemp_extnom_max;
	    	table_nom = p_ctrl->table_temperature_nom;
	} else
		return OPTIC_STATUS_POOR;

	switch (type) {
	case OPTIC_TABLETYPE_PTH:
	case OPTIC_TABLETYPE_MPDRESP:
	case OPTIC_TABLETYPE_RSSI1490:
	case OPTIC_TABLETYPE_RSSI1550:
	case OPTIC_TABLETYPE_RF1550:
		p_factor = (struct optic_tt_factor *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_LASERREF:
		p_laserref = (struct optic_tt_laserref *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_IBIASIMOD:
		p_ibiasimod = (struct optic_tt_ibiasimod *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_VAPD:
		p_vapd = (struct optic_tt_vapd *) p_transfertable;
		break;
	case OPTIC_TABLETYPE_TEMPTRANS:
		p_temptrans = (struct optic_tt_temptrans *) p_transfertable;
		break;
	default:
		OPTIC_DEBUG_ERR("unsupported tabletype %d", type);
		return OPTIC_STATUS_POOR;
	}

	for (temp=tabletemp_min; temp<=tabletemp_max; temp++) {

		if (*tabledepth >= tabledepth_max)
			return OPTIC_STATUS_MORE_ENTRIES;

		temp_index = temp - tabletemp_min;

/* /todo: < quality ! */
		if ((table_corr != NULL) &&
		    (table_corr[temp_index].quality[t] != quality))
			continue;
		if ((table_nom != NULL) &&
		    (table_nom[temp_index].quality[t] != quality))
			continue;

		switch (type) {
		case OPTIC_TABLETYPE_PTH:
		case OPTIC_TABLETYPE_MPDRESP:
		case OPTIC_TABLETYPE_RSSI1490:
		case OPTIC_TABLETYPE_RSSI1550:
		case OPTIC_TABLETYPE_RF1550:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;

			tfact = table_corr[temp_index].factor;
			p_factor[*tabledepth].temp = temp;

			switch (type) {
			case OPTIC_TABLETYPE_PTH:
				p_factor[*tabledepth].corr_factor =
					tfact[OPTIC_CFACTOR_PTH].corr_factor;
				break;
			case OPTIC_TABLETYPE_MPDRESP:
				p_factor[*tabledepth].corr_factor =
				    tfact[OPTIC_CFACTOR_MPDRESP].corr_factor;
				break;
			case OPTIC_TABLETYPE_RSSI1490:
				/*@ #FAITHFUL-999zzzzzzzzzzh5: slot 0 -- oracle optic_read_temptable @0xe90 */
				p_factor[*tabledepth].corr_factor =
				   tfact[OPTIC_CFACTOR_RX1490_751].corr_factor;
				break;
			case OPTIC_TABLETYPE_RSSI1550:
				p_factor[*tabledepth].corr_factor =
				   tfact[OPTIC_CFACTOR_RSSI1550].corr_factor;
				break;
			case OPTIC_TABLETYPE_RF1550:
				p_factor[*tabledepth].corr_factor =
				     tfact[OPTIC_CFACTOR_RF1550].corr_factor;
				break;
			default:
				break;
			}

			p_factor[*tabledepth].quality =
					table_corr[temp_index].quality[t];
			break;
		case OPTIC_TABLETYPE_LASERREF:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			p_laserref[*tabledepth].temp = temp;
			p_laserref[*tabledepth].ith =
					table_corr[temp_index].laserref.ith;
			p_laserref[*tabledepth].se =
					table_corr[temp_index].laserref.se;
			p_laserref[*tabledepth].age =
					table_corr[temp_index].laserref.age;
			p_laserref[*tabledepth].quality =
					table_corr[temp_index].quality[t];
			break;
		case OPTIC_TABLETYPE_IBIASIMOD:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			p_ibiasimod[*tabledepth].temp = temp;
			for (pl=0; pl<3; pl++) {
				p_ibiasimod[*tabledepth].ibias[pl] =
				    table_corr[temp_index].ibiasimod.ibias[pl];
				p_ibiasimod[*tabledepth].imod[pl] =
				    table_corr[temp_index].ibiasimod.imod[pl];
			}
			p_ibiasimod[*tabledepth].quality =
					table_corr[temp_index].quality[t];
			break;
		case OPTIC_TABLETYPE_VAPD:
			if (table_corr == NULL)
				return OPTIC_STATUS_ERR;
			p_vapd[*tabledepth].temp = temp;
			p_vapd[*tabledepth].vref =
					table_corr[temp_index].vapd.vref;
			p_vapd[*tabledepth].sat =
					table_corr[temp_index].vapd.sat;
			p_vapd[*tabledepth].quality =
					table_corr[temp_index].quality[t];
			break;
		case OPTIC_TABLETYPE_TEMPTRANS:
			if (table_nom == NULL)
				return OPTIC_STATUS_ERR;
			p_temptrans[*tabledepth].temp = temp;
			p_temptrans[*tabledepth].temp_corr =
				table_nom[temp_index].temptrans.temp_corr;
			p_temptrans[*tabledepth].quality =
					table_nom[temp_index].quality[t];
			break;
		default:
			OPTIC_DEBUG_ERR("unsupported tabletype %d", type);
			return OPTIC_STATUS_POOR;
		}

		(*tabledepth) ++;
	}
	return OPTIC_STATUS_OK;
}



enum optic_errorcode optic_complete_table ( struct optic_control *p_ctrl,
                                            const enum optic_tabletype type,
                                            const uint16_t valuetemp_min,
                                            const uint16_t valuetemp_max )
{
	enum optic_errorcode ret;
	struct optic_table_temperature_corr *table_corr = NULL;
	struct optic_table_temperature_nom *table_nom = NULL;
	uint16_t tabletemp_min, tabletemp_max, min, max;
	struct optic_factor *t_factor;

	uint16_t offset;
	uint8_t size, pl;

	if ((type >= OPTIC_TABLETYPE_TEMP_CORR_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_CORR_MAX)) {
		tabletemp_min = p_ctrl->config.range.tabletemp_extcorr_min;
		tabletemp_max = p_ctrl->config.range.tabletemp_extcorr_max;
	    	table_corr = p_ctrl->table_temperature_corr;
	} else
	if ((type >= OPTIC_TABLETYPE_TEMP_NOM_MIN) &&
	    (type <= OPTIC_TABLETYPE_TEMP_NOM_MAX)) {
		tabletemp_min = p_ctrl->config.range.tabletemp_extnom_min;
		tabletemp_max = p_ctrl->config.range.tabletemp_extnom_max;
	    	table_nom = p_ctrl->table_temperature_nom;
	} else
		return OPTIC_STATUS_POOR;


	if ((tabletemp_min > tabletemp_max) ||
	     (valuetemp_min > valuetemp_max)) {
		OPTIC_DEBUG_ERR("min > max temperature error");
		return OPTIC_STATUS_POOR;
	}
	if ((valuetemp_min < tabletemp_min) ||
	    (valuetemp_max > tabletemp_max)) {
		OPTIC_DEBUG_ERR("interpol block is out of temp table range");
		return OPTIC_STATUS_POOR;
	}

	min = valuetemp_min - tabletemp_min;
	max = valuetemp_max - tabletemp_min;

	switch (type) {
	case OPTIC_TABLETYPE_PTH:
	case OPTIC_TABLETYPE_MPDRESP:
	case OPTIC_TABLETYPE_RSSI1490:
	case OPTIC_TABLETYPE_RSSI1550:
	case OPTIC_TABLETYPE_RF1550:
		t_factor = table_corr[0].factor;
		switch (type) {
		case OPTIC_TABLETYPE_PTH:
			offset = offsetof ( struct optic_table_temperature_corr,
				     factor[OPTIC_CFACTOR_PTH].corr_factor );
			size = sizeof (t_factor[OPTIC_CFACTOR_PTH].corr_factor);
			break;
		case OPTIC_TABLETYPE_MPDRESP:
			offset = offsetof ( struct optic_table_temperature_corr,
				 factor[OPTIC_CFACTOR_MPDRESP].corr_factor );
			size =
			   sizeof (t_factor[OPTIC_CFACTOR_MPDRESP].corr_factor);
			break;
		case OPTIC_TABLETYPE_RSSI1490:
			/*@ #FAITHFUL-999zzzzzzzzzzh5: slot 0, the same word the CSV arm stores and the power path reads */
			offset = offsetof ( struct optic_table_temperature_corr,
				 factor[OPTIC_CFACTOR_RX1490_751].corr_factor );
			size =
			  sizeof (t_factor[OPTIC_CFACTOR_RX1490_751].corr_factor);
			break;
		case OPTIC_TABLETYPE_RSSI1550:
			offset = offsetof ( struct optic_table_temperature_corr,
				 factor[OPTIC_CFACTOR_RSSI1550].corr_factor );
			size =
			  sizeof (t_factor[OPTIC_CFACTOR_RSSI1550].corr_factor);
			break;
		case OPTIC_TABLETYPE_RF1550:
			offset = offsetof ( struct optic_table_temperature_corr,
				 factor[OPTIC_CFACTOR_RF1550].corr_factor );
			size =
			  sizeof (t_factor[OPTIC_CFACTOR_RF1550].corr_factor);
			break;
		default:
			return OPTIC_STATUS_ERR;
		}
		ret = optic_fill_table_const ( p_ctrl, type, offset, size,
					1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	case OPTIC_TABLETYPE_LASERREF:
		/* Ith */
		offset = offsetof ( struct optic_table_temperature_corr,
				    laserref.ith );
		size = sizeof(table_corr[0].laserref.ith);
		ret = optic_fill_table_ipol ( p_ctrl, type, offset, size,
						    min, max );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/* SE */
		offset = offsetof ( struct optic_table_temperature_corr,
				    laserref.se );
		size = sizeof(table_corr[0].laserref.se);
		ret = optic_fill_table_ipol ( p_ctrl, type, offset, size,
						    min, max );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	case OPTIC_TABLETYPE_IBIASIMOD:
		for (pl = OPTIC_POWERLEVEL_0; pl <= OPTIC_POWERLEVEL_2;
		     pl ++)  {
			/* Ibias */
			offset = offsetof ( struct optic_table_temperature_corr,
					    ibiasimod.ibias[pl] );
			size = sizeof(table_corr[0].ibiasimod.ibias[pl]);
			ret = optic_fill_table_ipol ( p_ctrl, type,
							    offset, size,
							    min, max );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			/* Imod */
			offset = offsetof ( struct optic_table_temperature_corr,
					    ibiasimod.imod[pl] );
			size = sizeof(table_corr[0].ibiasimod.imod[pl]);
			ret = optic_fill_table_ipol ( p_ctrl, type,
							    offset, size,
							    min, max );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		break;
	case OPTIC_TABLETYPE_VAPD:
		/* vref */
		offset = offsetof ( struct optic_table_temperature_corr,
				    vapd.vref );
		size = sizeof(table_corr[0].vapd.vref);
		ret = optic_fill_table_ipol ( p_ctrl, type, offset, size,
					            min, max );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/* sat */
		offset = offsetof ( struct optic_table_temperature_corr,
				    vapd.sat );
		size = sizeof(table_corr[0].vapd.sat);
		ret = optic_fill_table_ipol ( p_ctrl, type, offset, size,
					            min, max );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	case OPTIC_TABLETYPE_TEMPTRANS:
		offset = offsetof ( struct optic_table_temperature_nom,
				    temptrans.temp_corr );
		size = sizeof(table_nom[0].temptrans.temp_corr);
		ret = optic_fill_table_ipol ( p_ctrl, type, offset, size,
						    min, max );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		break;
	default:
		OPTIC_DEBUG_ERR("table type not supported %d", type);
		return OPTIC_STATUS_ERR;
	}

   return ret;
}

enum optic_errorcode optic_cfactor_table_set ( struct optic_control *p_ctrl,
					       const enum optic_cfactor type,
					       const uint16_t temperature,
					       const uint16_t corr_factor )
{
	uint16_t temp;
	struct optic_table_temperature_corr *tcorr;
	struct optic_config_range *range;
	uint16_t min = (1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR) / 10;   /* 0.1 */
	uint16_t max = (1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR) * 10;   /* 10. */
	uint8_t t;

	if (p_ctrl == NULL)
		return OPTIC_STATUS_ERR;

	tcorr = p_ctrl->table_temperature_corr;
	range = &(p_ctrl->config.range);

	if ((temperature < range->tabletemp_extcorr_min) ||
	    (temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	if ((corr_factor < min) || (corr_factor > max))
	    	return OPTIC_STATUS_POOR;

	temp = temperature - range->tabletemp_extcorr_min;
	/*@ The store is UNCONDITIONAL and stays here, ABOVE the type gate. Oracle @0x13d0:
	   `sh $7,0x0($3)` sits in the DELAY SLOT of `bnez $5,0x13ec`, so a rejected type still
	   writes factor[type] before the -4001 return. Moving this inside the accepted branch
	   would be tidier C and NOT faithful. */
	/*@ 🔴🔴 #187b, patch 900 -- BOUNDED ON PURPOSE. THE ORACLE'S STORE HERE IS AN
	   UNBOUNDED KERNEL WRITE REACHABLE FROM AN IOCTL, and we do not reproduce that.
	   optic_cfactor_table_set @0x1380 range-checks EXACTLY four things -- NULL ctrl (@0x1384),
	   temperature < extcorr_min (@0x1390), temperature > extcorr_max (@0x13a0) and corr_factor
	   outside 204..20480 (@0x13a8/0x13ac) -- and then does:
	       13b4  sll  $3, $5, 0x1      ; $3 = 2 * type      <-- $5 IS NEVER RANGE-CHECKED
	       13c0  sll  $2, $2, 0x5      ; row = 32 * (temperature - extcorr_min)
	       13c8  addu $3, $2, $3       ; $3 = row + 2*type
	       13cc  bnez $5, 0x13ec       ; type != 0 -> return -0xfa1 (-4001)
	       13d0  sh   $7, 0x0($3)      ; DELAY SLOT => the store happens ANYWAY
	   `type` arrives from the ioctl payload (struct optic_corr_set.type, a 32-bit enum), so a
	   caller passing type = 0x10000000 makes the oracle write at row + 0x20000000. That is an
	   arbitrary-offset kernel write, not a table update.
	   ⚠ THE UNCONDITIONAL-STORE SEMANTICS ARE KEPT, because they are real and observable: a
	   REJECTED but IN-RANGE type still writes factor[type] before returning -4001. That was
	   confirmed on hardware on r144 (write 4096 via type 1 -> -4001, read back 4096; then 8192)
	   AND on stock itself (6000, then 7000). Only the OUT-OF-RANGE case diverges.
	   ⭐ This is a DELIBERATE non-faithfulness of the same class as the #110 ring-full arm (the
	   oracle spins, we bound) and #171 (the oracle OOB-reads, we omit). Do NOT "fix" it back.
	   ⭐ It also makes the pending OPTIC_CFACTOR_MAX 5->2 shrink safe BY CONSTRUCTION: the bound
	   is written against OPTIC_CFACTOR_MAX itself, so narrowing the array narrows the accepted
	   window in the same edit rather than opening a new hole.
	   Evidence + the full row map: port_scoping/TEMP_CORR_ROW_ORACLE_SPEC_2026-08-10.md
	   #FAITHFUL-DEVIATION(cfactor type bound) — DEVIATIONS A64 (999zzzzzzzzzzl991 names it). ⚠ The
	   in-range residual is recorded there too: 7.5.1's corr row is 32 B and ours 40 B, so a
	   rejected type 2..4 lands on laserref ith/se/age-high on stock and on factor[2..4] here. */
	if ((unsigned int) type >= (unsigned int) OPTIC_CFACTOR_MAX)
		return OPTIC_STATUS_POOR;

	/*@ #FAITHFUL-DEVIATION(temp table null), W418 (CC-03 sibling): oracle @0x1398 loads 0x784
	   into $8 and stores through it @0x13d0 with no test; before any range set 0..0 admits
	   temperature 0. -1 is this function's NULL code (@0x13e8). Every earlier reject unchanged. */
	if (tcorr == NULL)
		return OPTIC_STATUS_ERR;
	tcorr[temp].factor[type].corr_factor = corr_factor;

	/*@ 🔴🔴 #183/#188, patch 860 — THE ACCEPT LOGIC WAS EXACTLY INVERTED, AND IT CAUSED AN
	   OUT-OF-BOUNDS WRITE. What was here: a `switch (type)` with cases MPDRESP / RSSI1490 /
	   RSSI1550 / RF1550 and `default: return OPTIC_STATUS_POOR`.
	     * 7.5.1 accepts ONLY type 0. Oracle @0x13cc is a single `bnez $5, 0x13ec` -> -0xfa1
	       (= OPTIC_STATUS_POOR, -4001) for every non-zero type. So PTH(0) — the one type the
	       oracle takes — fell to our `default` and was REJECTED, while 1..4 — which the oracle
	       rejects — were accepted.
	     * and the accepted path computed `t = tabletype - TEMP_CORR_MIN(2)` into quality[4]:
	       MPDRESP(8) -> 6, RSSI1550(9) -> 7, RF1550(10) -> 8. On our 40-byte row quality[4]
	       ends at +38, so index 6 is row+41 and index 8 is row+43 — INSIDE THE NEXT
	       TEMPERATURE ROW'S factor[], the very field optic_calc_pth() and
	       optic_calc_ibias_imod() read (drv_optic_calc.c:902, :993). A reachable,
	       ioctl-triggered corruption of the laser-threshold input.
	   ⇒ Restoring the oracle's gate fixes the ABI *and* removes the OOB, because every
	     out-of-bounds type is now rejected before the quality store is reached.
	   Full derivation, every offset anchored to an instruction:
	   port_scoping/TEMP_CORR_ROW_ORACLE_SPEC_2026-08-10.md */
	if (type != OPTIC_CFACTOR_PTH)
		return OPTIC_STATUS_POOR;

	/*@ Oracle @0x13d8: `sb $3(=2), 0x1f($2)` — the row's LAST quality byte, at a FIXED offset
	   with no index arithmetic. The oracle's 4-slot quality space is
	   {IBIASIMOD, LASERREF, VAPD, CFACTOR}; ours is indexed `tabletype - TEMP_CORR_MIN`, so the
	   last slot is what the conversion factor gets. Expressed as the last index rather than a
	   literal 3 so it tracks the array if the tabletype range is ever renumbered again (710). */
	t = OPTIC_TABLETYPE_TEMP_CORR_MAX - OPTIC_TABLETYPE_TEMP_CORR_MIN;
	tcorr[temp].quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_cfactor_table_get ( struct optic_control *p_ctrl,
					       const enum optic_cfactor type,
					       const uint16_t temperature,
					       uint16_t *corr_factor,
					       enum optic_tableval_quality
					       *quality )
{
	uint16_t temp;
	struct optic_table_temperature_corr *tcorr;
	struct optic_config_range *range;
	uint8_t t;

	if ((p_ctrl == NULL) || (corr_factor == NULL))
		return OPTIC_STATUS_ERR;

	tcorr = p_ctrl->table_temperature_corr;
	range = &(p_ctrl->config.range);

	if ((temperature < range->tabletemp_extcorr_min) ||
	    (temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = temperature - range->tabletemp_extcorr_min;
	/*@ 🔴🔴 #187b, patch 900 -- BOUNDED ON PURPOSE, and on this side the oracle's defect is
	   an INFORMATION LEAK rather than a write. optic_cfactor_table_get @0x13f4 loads
	   `row + 2*type` and PUBLISHES it to the caller BEFORE any type check:
	       1424  sll  $4, $5, 0x1      ; 2 * type, again UNCHECKED
	       1438  addu $4, $2, $4
	       143c  lhu  $4, 0x0($4)      ; read row + 2*type
	       1440  beqz $3, 0x1468       ; quality out-ptr NULL -> return 0
	       1444  sh   $4, 0x0($7)      ; DELAY SLOT => *corr_factor written UNCONDITIONALLY
	       1448  bnez $5, 0x1470       ; only NOW is type rejected -> -4001
	   So an out-of-range type returns -4001 while having already copied two bytes of whatever
	   lies at row + 2*type into a userland-visible output field. Bounded here for the same
	   reason as the setter, and the in-range unconditional publish is preserved.
	   #FAITHFUL-DEVIATION(cfactor type bound) — DEVIATIONS A64. */
	if ((unsigned int) type >= (unsigned int) OPTIC_CFACTOR_MAX)
		return OPTIC_STATUS_POOR;

	/*@ #FAITHFUL-DEVIATION(temp table null), W418: oracle @0x1414 loads 0x784, reads @0x143c. */
	if (tcorr == NULL)
		return OPTIC_STATUS_ERR;
	*corr_factor = tcorr[temp].factor[type].corr_factor;

	/*@ #183/#188, patch 860 — the getter's gate, and note WHERE it sits. Oracle @0x1440-0x145c:
	       1440  beqz $3, 0x1468     quality out-ptr NULL -> return 0
	       1444  sh   $4, 0x0($7)    DELAY SLOT: *corr_factor written UNCONDITIONALLY
	       1448  bnez $5, 0x1470     type != 0 -> -4001
	       1450  lbu  $4, 0x1f($2)   the row's last quality byte
	   ⚠ THE TYPE GATE APPLIES ONLY ON THE QUALITY PATH. With a NULL quality pointer the oracle
	   returns 0 for ANY type, having already written *corr_factor — so this must stay INSIDE the
	   `quality != NULL` block, not hoisted next to the temperature checks. Same inverted-accept
	   defect as the setter; see its comment and the spec for the derivation. */
	if (quality != NULL) {
		if (type != OPTIC_CFACTOR_PTH)
			return OPTIC_STATUS_POOR;

		t = OPTIC_TABLETYPE_TEMP_CORR_MAX - OPTIC_TABLETYPE_TEMP_CORR_MIN;
		/*@ #FAITHFUL-FIX(cfactor quality unaligned) — DEVIATIONS §C, W620 §3,
		   999zzzzzzzzzzl9999z2. cal_corr_table_get hands us `&param_out->quality`, a
		   2-mod-4 member of the packed 6-byte reply (7.5.1 @0x11810: out + 2), and 7.5.1
		   stores through it with a 32-bit `sw` (@0x145c) — an AdES the kernel emulates and,
		   under the vendor's unaligned_action SHOW, prints a trace for, every call. Same four
		   bytes, alignment-safe store (swl/swr): the reply is byte-identical. */
		put_unaligned ( tcorr[temp].quality[t], quality );
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_powersave_set ( struct optic_control *p_ctrl )
{
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	enum optic_errorcode ret;

	ret = optic_ll_mpd_powersave_set ( monitor->powersave );
	if (ret !=  OPTIC_STATUS_OK)
		return ret;

	optic_ll_tx_powersave_set (monitor->powersave);

	ret = optic_ll_fcsi_powersave_set ( monitor->powersave );
	if (ret !=  OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/*@ #FAITHFUL-PORT(999zzzzzzzzzzg3) DEVIATIONS B11: the ring is HEAP-ALLOCATED, and the SIZE is
   an argument.  Oracle `optic_fifo_init' @.text+0x12f4c, in emission order:
     12f74..12f84  strcpy(p_fifo + 0x2c, name)          the name copy comes FIRST
     12f88         sw    $zero,0x0($4)                  p_fifo->enable = false
     12f8c         jal   IFXOS_MemAlloc                 delay slot: addiu $4,$6,0x4  => size + 4
     12f94         beqz  $2,0x12fe8                     NULL -> addiu $2,$zero,-0xfa3 = -4003,
                                                        and NO print on that arm
     12f98         sw    $2,0x24($16)                   p_fifo->buf = <the allocation>
     12fa8         jal   IFX_Var_Fifo_Init($16+4, buf, buf + size, size)
     12fb0         beqz  -> 0x12fd4 (ok) ; else optic_debug_print(2,$LC2,name) then -1 @0x12fd0
     12fd4         jal   optic_spinlock_init($16, name) ; sltu/negu => 0 or -1
   Both callers pass size = 0x200 in the jal's delay slot (`addiu $6,$zero,0x200' @0x1628 in
   optic_device_open and @0x251c in optic_context_init), which is OPTIC_FIFO_SIZE.
   ⚠ The allocation is size + 4 and only `size' bytes are handed to the VFIFO — the four extra
   bytes are never used.  Reproduced because it is the oracle's own allocation length. */
enum optic_errorcode optic_fifo_init ( struct optic_fifo *p_fifo,
				       const char *name,
				       const uint32_t size )
{
#ifndef OPTIC_LIBRARY
	strcpy ( p_fifo->name, name );
	p_fifo->enable = false;

	p_fifo->buf = IFXOS_MemAlloc ( size + 4 );
	if (p_fifo->buf == NULL)
		return OPTIC_STATUS_ALLOC_ERR;

	if (IFX_Var_Fifo_Init ( &p_fifo->data, (ulong_t *) & p_fifo->buf[0],
				(ulong_t *) & (p_fifo->buf[size]),
			        size) != IFX_SUCCESS) {
		OPTIC_DEBUG_ERR("Can't initialize fifo %s.", name);
		return OPTIC_STATUS_ERR;
	}

	if (optic_spinlock_init(&p_fifo->lock, name) != 0) {
		return OPTIC_STATUS_ERR;
	}
#endif
	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_fifo_delete ( struct optic_fifo *p_fifo )
{
#ifndef OPTIC_LIBRARY
	/*@ #FAITHFUL-PORT(999zzzzzzzzzzg3) oracle @0x13004: IFXOS_MemFree(p_fifo->buf) runs
	   FIRST (`lw $4,0x24($4)' in the jal's delay slot @0x13018), THEN
	   optic_spinlock_delete(p_fifo) @0x1301c, and the return is -(rc != 0).  There is no
	   NULL test on the pointer in stock and none is added here. */
	IFXOS_MemFree ( p_fifo->buf );

	if (optic_spinlock_delete ( &p_fifo->lock ) != 0) {
		return OPTIC_STATUS_ERR;
	}
#endif
	return OPTIC_STATUS_OK;
}

/*@ #OPTIC-STATIC(999zzzzzzzzzzb4): functions marked `static` here had no prototype
   anywhere (GCC 15 -Wmissing-prototypes) and are referenced from exactly ONE
   translation unit -- every apparent cross-file reference was a COMMENT. The oracle
   binds them LOCAL or has no symbol at all, so static moves us toward 7.5.1. */
static enum optic_errorcode optic_fifo_cloneentry ( struct optic_fifo *p_fifo,
					     const void *buf,
					     const uint32_t len )
{
#ifndef OPTIC_LIBRARY
	void *p_data;
	unsigned long flags = 0;

	optic_spinlock_get ( &p_fifo->lock, &flags );
	p_data = IFX_Var_Fifo_writeElement ( &p_fifo->data, len );
	if (p_data) {
		memcpy(p_data, buf, len);
	} else {
		p_fifo->lost++;
	}
	optic_spinlock_release ( &p_fifo->lock, flags );
	return p_data ? OPTIC_STATUS_OK : OPTIC_STATUS_ERR;
#else
	return OPTIC_STATUS_ERR;
#endif
}

enum optic_errorcode optic_fifo_write ( IFXOS_event_t *wakeup_event,
					struct optic_fifo *p_fifo,
				        const uint32_t control,
				        const void *buf,
				        const uint32_t len )
{
#ifndef OPTIC_LIBRARY
	uint8_t *p_data, *p_buffer;
	unsigned long flags = 0;

	optic_spinlock_get ( &p_fifo->lock, &flags );
	p_data = (uint8_t *) IFX_Var_Fifo_writeElement(&p_fifo->data,
					sizeof(struct optic_fifo_header) + len);
	if (p_data) {
		((struct optic_fifo_header *)p_data)->id = control;
		((struct optic_fifo_header *)p_data)->len = len;
		if (len) {
			p_buffer = p_data + sizeof(struct optic_fifo_header);
			memcpy(&p_buffer[0], buf, len);
		}
	} else {
		p_fifo->lost++;
	}
	optic_spinlock_release ( &p_fifo->lock, flags );
	IFXOS_EventWakeUp ( wakeup_event );

	return p_data ? OPTIC_STATUS_OK : OPTIC_STATUS_ERR;
#else
	return OPTIC_STATUS_ERR;
#endif
}

enum optic_errorcode optic_fifo_writevalue ( IFXOS_event_t *wakeup_event,
					     struct optic_fifo *p_fifo,
					     const uint32_t control,
					     const uint32_t value )
{
#ifndef OPTIC_LIBRARY
	uint8_t *p_data, *p_buffer;
	unsigned long flags = 0;

	optic_spinlock_get ( &p_fifo->lock, &flags );
	p_data = (uint8_t *)IFX_Var_Fifo_writeElement(&p_fifo->data,
					sizeof(struct optic_fifo_header) + 4);
	if (p_data) {
		((struct optic_fifo_header *)p_data)->id = control;
		((struct optic_fifo_header *)p_data)->len = 4;
		p_buffer = p_data + sizeof(struct optic_fifo_header);
		*((uint32_t *)p_buffer) = value;
	} else {
		p_fifo->lost++;
	}
	optic_spinlock_release ( &p_fifo->lock, flags );
	IFXOS_EventWakeUp ( wakeup_event );

	return p_data ? OPTIC_STATUS_OK : OPTIC_STATUS_ERR;
#else
	return OPTIC_STATUS_ERR;
#endif
}

enum optic_errorcode optic_fifo_read ( struct optic_fifo *p_fifo,
				       void *buf,
				       uint32_t *len )
{
#ifndef OPTIC_LIBRARY
	void *ptr;
	unsigned long flags = 0;

	optic_spinlock_get ( &p_fifo->lock, &flags );
	ptr = (struct optic_fifo_header *)
		IFX_Var_Fifo_readElement(&p_fifo->data, len);
	if ((ptr != NULL) && (buf != NULL) && (*len != 0)) {
		memcpy(buf, ptr, *len);
	}
	optic_spinlock_release ( &p_fifo->lock, flags );

	return ptr ? OPTIC_STATUS_OK : OPTIC_STATUS_ERR;
#else
	return OPTIC_STATUS_ERR;
#endif
}

/*@*
   Announce ONE alarm on the worker FIFO.

   #FAITHFUL-PORT of 7.5.1 oracle mod_optic.ko `optic_alarm` @0x132f4 (116 B), decoded in full:

       optic_debug_print(1 [OPTIC_DBG_WRN], "signal: alarm %d,%d", code, val);
       sp+0x18 = code;  sp+0x1c = val;              -- two 32-bit words
       optic_fifo_write(ctrl+0x18 [event_worker], ctrl+0x68 [fifo_worker],
                        4 [OPTIC_FIFO_ALARM], sp+0x18, 8 [bytes]);

   ⭐ WHY THIS FUNCTION HAS TO EXIST, rather than being open-coded per site as 4.5.0 does:
   the oracle's alarm FIFO record is **8 bytes, {code, val}** — an alarm id PLUS a set/clear
   edge flag (val = 1 SET, 0 CLEAR). 4.5.0 instead encodes the edge INTO the id (four separate
   enum values for temperature alone) and writes a single 4-byte word. So the two builds put
   DIFFERENT-WIDTH, DIFFERENTLY-ENCODED records on the same userland-visible FIFO.
   Map decoded from all 18 `optic_alarm` call sites in the oracle
   (port_scoping/OPTIC_ALARM_ABI_FINDING_2026-08-09.md): codes 1,3,5,6,7,8,9,10,11,12 —
   **5 = temperature YELLOW, 6 = temperature RED** are the two PROVEN by their emitting function.

   ⚠ The code space is 7.5.1's own and matches NEITHER our `enum optic_irq` (where 5 is
   OPTIC_IRQ_OV and temperature lives at 12-15) NOR our `struct optic_interrupts` field order
   (temperature would be 12/13). Do NOT "simplify" by passing an `enum optic_irq` here — that
   silently emits OPTIC_IRQ_OV where stock means temperature-yellow.

   ⚠ Level is **WRN**, not MSG: the oracle passes literal 1 and OPTIC_DBG_WRN == 1
   (OPTIC_DBG_MSG == 0). Our previous open-coded site used OPTIC_DEBUG_MSG.
*/
enum optic_errorcode optic_alarm ( struct optic_control *p_ctrl,
				   const uint32_t code,
				   const uint8_t val )
{
	uint32_t msg[2];

	OPTIC_DEBUG_WRN ( "signal: alarm %d,%d", (int) code, (int) val );

	msg[0] = code;
	msg[1] = val;

#ifndef OPTIC_LIBRARY
	/*@ #FAITHFUL-PORT the RETURN, oracle @0x13348-0x13350: the `jal optic_fifo_write' is the last
	   call and its `$2' is never touched again, so this function's status IS the ring write's.
	   Everything else here was already byte-faithful — same "signal: alarm %d,%d" string, same
	   level 1 (WRN, silent at the default), same FIFO id 4, same 8-byte {code, val} payload with
	   `val' truncated to 8 bits.  ONLY the discarded return diverged. */
	return optic_fifo_write ( &(p_ctrl->event_worker),
				  &(p_ctrl->fifo_worker),
				  OPTIC_FIFO_ALARM,
				  (void *) msg, sizeof(msg) );
#else
	(void) p_ctrl;
	return OPTIC_STATUS_OK;
#endif
}

static enum optic_errorcode optic_increase_age ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	static uint8_t cycle_cnt = 0;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config *conf = &(p_ctrl->config);
	/*@ 🔴 uint32_t, NOT uint8_t (patch 840). The 7.5.1 out-parameter is FOUR bytes: the oracle
	   passes `&sp+0x18` and reads the result back with `lw $3,0x18($sp)` @.text+0x4b8. Handing
	   a `uint8_t`'s address to the registered callback would overwrite 3 bytes of stack. */
	uint32_t sec = 0;

	/*@ 🔴 #FAITHFUL-DEVIATION(laserage divisor) — A DIVISION BY ZERO REACHABLE FROM AN
	   UNPRIVILEGED ioctl, and it is the FIFTH sanctioned bound deviation in this tree.
	   `conf->temperature_check_time` is assigned STRAIGHT off the wire in `goi_cfg_set`
	   (`config->temperature_check_time = param->temp_monitor_interval;`) with no validation,
	   and the ORACLE does not bound it either — `goi_cfg_set` @0x70cc contains **zero**
	   `sltiu`/`sltu` in its 300 bytes.
	   ⇒ Stock's protection is not a bound, it is the CHECKED DIVIDE. `optic_thread_measure`
	     performs its two interval divisions through `optic_div_round_i32` and applies a
	     LITERAL FALLBACK when the helper reports failure:
	       3d8  jal optic_div_round_i32   (a0 = ctrl+0x5d0, a1 = ctrl+0x8f8, a2 = &sp+0x1c)
	       3e8  beqz $2,0x3fc            err == 0 -> keep the quotient
	       3f0  addiu $2,$zero,0x32      else FALLBACK 50
	       40c  jal optic_div_round_i32   (a0 = ctrl+0x5f8, same divisor)
	       424  addiu $2,$zero,0x64      FALLBACK 100
	     `optic_div_round_i32` returns -4701 "division by zero", which is exactly what makes
	     those fallbacks reachable.
	   ⚠ WHAT IS **NOT** CLAIMED HERE: that this site is the oracle's counterpart of either of
	     those two. Both oracle divides take their divisor from `ctrl+0x8f8`, whose only
	     writers are @0x24a4 and @0x70c0, and our `mm_interval` — the field bounded to >= 10 by
	     `goi_mm_interval_cfg_set` — is the better match for it. Our divisor here is a
	     DIFFERENT, unbounded field, which makes this divide look like 4.5.0 scaffolding rather
	     than a ported line. Resolving that mapping needs another decode; guarding the divisor
	     does not.
	   ⇒ So this is the minimal deviation: bound the divisor, reusing stock's own fallback
	     constant for this second site (100) rather than inventing one. In-range behaviour is
	     byte-identical — the guard fires only on 0, where the alternative is a MIPS `div` with
	     a zero divisor leaving an unpredictable quotient in a cycle counter.
	   ⛔ Do NOT "restore faithfulness" by removing the guard: that reinstates a kernel
	     division by zero driven by an unprivileged `ioctl()` payload. Same standing as the
	     four `sfp_i2c`/`gainbank` bound deviations, and stated rather than hidden.
	   ✅ #PHASE2-VERIFIED(2026-09-05) — W214 RE-DERIVED THIS ENTRY FROM THE BINARY AND THE
	     CAUTIOUS PARAGRAPH ABOVE IS CONFIRMED, INDEPENDENTLY AND IN FULL. The checked divide
	     protects `ctrl+0x8f8`, its only setter `goi_mm_interval_cfg_set` @0x70a0 DOES bound it
	     (`sltiu $2,$3,0xa` @0x70a8, rejecting < 10 with -0xfae) and init seeds it to 50 ⇒ the
	     -4701 / fallback-50 arm is UNREACHABLE from userland there. So "stock's protection is
	     the checked divide" would have been the WRONG mechanism to claim, and this entry
	     correctly declined to claim it. ⭐ Worth keeping as the worked example: a deviation
	     entry that says what it does NOT claim survives re-derivation; the three entries that
	     asserted a mechanism did not.
	   ⚠ Two figures above are CORRECTED by that re-derivation: the second divide's numerator is
	     `ctrl+0x5f8` (not `0x5d0`) and its fallback is 100 (not 50) — the text already says 100,
	     the `same divisor` note is the imprecise part; and a0/a1 at 0x3d0/0x3d4 are `lhu`-loaded
	     VALUES, not addresses.
	   🔴🔴 AND THE HAZARD W214 FOUND THAT THIS ENTRY DID NOT KNOW ABOUT — IT IS THE SAME FIELD,
	     UNGUARDED, IN A BARE DIVIDE:
	         470  lhu   $3,0x5d0($16)     ; sole writer is goi_cfg_set @0x70f0, wire[0..3],
	         474  addiu $4,$zero,0x2710   ;   UNVALIDATED
	         47c  div   $zero,$4,$3       ; BARE divide — NO branch between the load and it
	     and the whole module has **0 `teq`/`break` against 22 `div`/`divu`** across all 0x25060
	     bytes of `.text`, i.e. no hardware zero-divisor trap anywhere. ⇒ 7.5.1 really does take
	     an unprivileged wire value straight into a divisor, which is the strongest evidence yet
	     that this guard belongs. Filed for a port decision, not fixed here. */
	{
		uint16_t _chk = conf->temperature_check_time;
		uint16_t _cyc = (_chk != 0) ? (uint16_t)(OPTIC_LASERAGE_UPDATE / _chk)
					    : (uint16_t) 100;

		if (++cycle_cnt < _cyc)
			return ret;
	}

	cycle_cnt = 0;

	/*@ #FAITHFUL-PORT 7.5.1 (patch 840): the laser-age counter lives in OCTRLG, which on 7.5.1
	   is mod_onu's register block — so mod_optic calls UP into mod_onu through the callback
	   mod_onu registered, instead of reading OCTRLG itself.
	   Oracle: `lw $2,0x900($16)` @0x49c · `beqz $2, +0x284` (NULL => skip, no fallback) ·
	   `jalr $2` with a0 = &4-byte slot.
	   ⚠ NO FALLBACK TO THE 4.5.0 OPTIC-LOCAL LL, deliberately: the oracle has none, and adding
	   one would let a missing registration pass silently as "working".
	   🔴 #FAITHFUL-999zzzzzzzzzzc8 — THIS BLOCK'S OWN COMMENT USED TO END "the age simply does
	   not advance — which is what stock does", AND THE SECOND HALF WAS WRONG. Stock does not
	   skip SILENTLY: the NULL arm is the one and only optic_debug_print in
	   optic_thread_measure, at LEVEL 2, which prints at the module default.
	       49c  lw    $2,0x900($16)      ctrl->laser_age_update
	       4a0  beqz  $2,0x584           NULL -> announce
	       4a4    sb  $zero,0x938($21)   DELAY SLOT: the unconditional cycle_cnt clear
	       584  addiu $4,$zero,0x2       LEVEL 2
	       594  jal   optic_debug_print  $LC4 '%s: age increase failed!', a2 = __func__
	       59c  j     0x570              rejoin the loop test, PAST the age advance
	   ⇒ Our version returned OPTIC_STATUS_OK on this path, so the caller's failure arm was
	   provably dead and GCC folded it away — MEASURED: the literal has ZERO occurrences in the
	   built mod_optic.ko while five siblings from the same function each have one. That is why
	   999zzzzzzzzzzc7's literal fix alone did not close the row: there was no basic block for
	   it to live in.
	   ⚠ The RETURN CODE is unobservable — the caller tests only `!= OPTIC_STATUS_OK` and
	   discards the value, and the oracle has no separate return here at all because it inlines
	   this function. OPTIC_STATUS_ERR is the neutral choice, not a decoded one.
	   ⚠ `cycle_cnt = 0` above is UNCONDITIONAL and stays that way: in the oracle the counter
	   clear (`sb $zero,0x938`) sits in the beqz DELAY SLOT, so it executes whether or not the
	   callback is registered. A MIPS delay-slot store is not part of the branch. */
	if (p_ctrl->laser_age_update == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl->laser_age_update ( &sec );

	cal->timestamp += sec;

	/*@ #FAITHFUL-DEVIATION(laser age cycle divisor) — DEVIATIONS A76, TASKS #526, W763 §2.
	   7.5.1 (optic_thread_measure @0x4b4-0x4d4) divides by `lhu ctrl+0x5d4` = update_laser_age with two bare
	   `divu` and no zero test (mod_optic carries no `teq`); goi_cfg_set stores it straight off the ioctl
	   (wire 8..11 truncated to 16 bits, @0x7108) with no validation. A zero cycle gives an UNPREDICTABLE
	   quotient, so OPTIC_FIFO_TIMESTAMP (hotplug: /etc/optic/goi_age + `optic config_save`) would fire or not
	   at random on every age tick. Nokia G-010S-A BFIB36+ skips the event when the divisor is 0 (`beqz` @0x4c0
	   into the no-event path, the accumulator store in its delay slot): taken as is. The age above still
	   accumulates; every non-zero cycle is unchanged. Same family as A9 `laserage divisor` and A34. */
	if (conf->update_laser_age != 0 &&
	    ((cal->timestamp - sec) / conf->update_laser_age) <
	     (cal->timestamp / conf->update_laser_age)) {
#ifndef OPTIC_LIBRARY
		optic_fifo_write ( &(p_ctrl->event_worker),
				   &p_ctrl->fifo_worker,
			   	   OPTIC_FIFO_TIMESTAMP,
			   	   (void*) &(cal->timestamp),
			   	   sizeof(cal->timestamp));
#endif
	}

	return ret;
}

int32_t optic_thread_measure ( IFXOS_ThreadParams_t *param )
{
	struct optic_control *p_ctrl = (struct optic_control *) param->nArg1;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/*@ #FAITHFUL-999zzzzzzzzzzh2 (W329 O1-§15): the oracle's three measure-cadence statics -- tick (.bss+0x940, u32),
	   periodA (.bss+0x93c, u16) and periodB (.bss+0x93a, u16). `cnt_temp` is gone: it recomputed a
	   TRUNCATED period every pass and had no second period at all. */
	static uint32_t tick = 0;
	static uint16_t periodA = 0, periodB = 0;
	/*@ #FAITHFUL-999zzzzzzzzzzh7: the eTemp one-shot latch (.bss+0x950) moved into optic_mm_temp_ext_get, where the oracle has it. */
	uint8_t i;
	uint16_t check_time = p_ctrl->config.temperature_check_time;


#ifdef OPTIC_LIBRARY
	do {
#else
	while (p_ctrl->measure_run == true) {
		if (optic_signal_pending ( current ))
			break;

		/* wait for Activating */
		if (IFXOS_EventWait ( &p_ctrl->event_measure, 10000, NULL )
		    != IFX_SUCCESS)
		    	continue;

		/* waked up by event */

		/* easiest way to kill the measurement thread */
		if (p_ctrl->measure_run == false)
			return 0;

		/*@ #FAITHFUL-FIX(calibration yield) — the kthread half (W424 §1.3), same as optic_thread_worker:
		   this tick writes the MPD saturation (bosa_avg_current_limit), the rogue-interrupt enables
		   (optic_mm_control) and the DSM below, and posts the servo tick; none of that may land inside a
		   calibration another thread holds, now that the calibration yields.  Uncontended: no sleep, no
		   change.  DEVIATIONS §C `calibration yield`. */
		if (IFXOS_MutexGet (&p_ctrl->access.dac_lock) == IFX_SUCCESS)
			IFXOS_MutexRelease (&p_ctrl->access.dac_lock);

		/* recover PLL in case of LOL, required in BOSA and OMU mode */
		optic_ll_rx_dsm_reset (p_ctrl->config.bosa.threshold_lol_set,
				p_ctrl->config.bosa.threshold_lol_clear);
#endif

		check_time = p_ctrl->config.temperature_check_time;

		/*@ #FAITHFUL-999zzzzzzzzzzh2 (W329 O1-§15): ORACLE optic_thread_measure @0x300, block 0x3a4-0x554.
		   Outside RUN it runs one plain measurement round and nothing else (`bne $3,9` @0x3a4 ->
		   `jal optic_mm_ctrl` @0x450). Inside RUN it keeps a tick counter and TWO periods, each
		   latched ONCE (`bnez` @0x3c8 / @0x3fc skip the computation when the static is already set):
		     periodA = optic_div_round_i32(temperature_check_time, mm_interval)  -- 50 on error @0x3f0
		     periodB = optic_div_round_i32(tx_level_check_interval, mm_interval) -- 100 on error @0x424
		     if (periodA == periodB) periodB++      @0x434-0x440, so the two never coincide
		     tick = periodA - 1 on the first pass   @0x444, else tick++ @0x3b4
		   and then dispatches on TWO moduli: `tick % periodA` @0x460 selects the temperature/age
		   round, and when that is non-zero `tick % periodB` @0x538 decides whether the ordinary
		   measurement round happens AT ALL -- stock leaves one tick idle every periodB.
		   Ours ran optic_mm_control on every non-temperature tick, recomputed a truncated period
		   each pass, and never read tx_level_check_interval anywhere in the tree: with the vendor
		   defaults (both intervals 1000, mm_interval 50) stock issues 380 measurement rounds per 420
		   ticks and we issued 399, and `optic goics ... tx_level_check_interval` had no effect. */
		if (p_ctrl->state.current_state != OPTIC_STATE_RUN) {
			(void) optic_mm_control ( p_ctrl );
			continue;	/*@ oracle `j 0x56c` @0x458 -- straight to the loop tail */
		}

		if (tick == 0) {
			if (periodA == 0) {
				periodA = (uint16_t) optic_div_round_i32 ( check_time,
						p_ctrl->mm_interval, &ret );
				if (ret != OPTIC_STATUS_OK)
					periodA = 50;
			}
			if (periodB == 0) {
				periodB = (uint16_t) optic_div_round_i32 (
						p_ctrl->config.tx_level_check_interval,
						p_ctrl->mm_interval, &ret );
				if (ret != OPTIC_STATUS_OK)
					periodB = 100;
			}
			/*@ #FAITHFUL-DEVIATION(measure period divisor): the oracle divides by these with a
			   bare `divu` (@0x460, @0x538) and no `teq` anywhere in the module, so a configured
			   interval below half of mm_interval rounds to 0 and divides by zero. Same class and
			   same treatment as DEVIATIONS §A9 `laserage divisor`; the defaults are the oracle's
			   own error values, so in-range configuration is byte-identical. */
			if (periodA == 0)
				periodA = 50;
			if (periodB == 0)
				periodB = 100;
			if (periodA == periodB)
				periodB++;
			tick = periodA - 1;
		} else {
			tick++;
		}

		/* temperature measurement ? */
		if (tick % periodA) {
			if (tick % periodB) {
				/* no temperature calculation -> measure all channels */
				/*@ #FAITHFUL-PORT(473 pll read dsm) 999zzzzzzzzzzl9995: `jal optic_mm_ctrl` @0x548, `sw $2,0x1c`
				   @0x550, then straight on to the DSM tail @0x554 -- 7.5.1 does not branch on this return, so
				   the `continue` that stood here (which would now skip the tail) is gone. */
				ret = optic_mm_control ( p_ctrl );
			}
		} else {
			/* temperature calculation (default all second) */

			ret = optic_increase_age ( p_ctrl );
			if (ret != OPTIC_STATUS_OK) {
				/*@ #FAITHFUL-999zzzzzzzzzzc7 oracle $LC4, printed @0x594 at
				   level 2 with a2 = .rodata+0xec = __func__.  Level was
				   already right; the literal was ours. */
				OPTIC_DEBUG_ERR("%s: age increase failed!", __func__);
				continue;	/*@ oracle `j 0x570` @0x59c: past the DSM tail too */
			}

			/*@ #FAITHFUL-PORT(473 pll read dsm) 999zzzzzzzzzzl9995 — FROM HERE TO THE MATCHING `} while (0);`
			   IS 7.5.1's optic_mm_calculate (called @0x5a8), which our source inlines. Each `continue;`
			   below is one of its early RETURNS: inside this do/while(0) it leaves the block, i.e. it
			   returns to optic_thread_measure, which then reaches the DSM tail (@0x5b8 `j 0x558` on a
			   non-zero return, @0x500-0x530 / 0x508 `bne` on zero). Before this block existed a
			   `continue;` restarted the whole loop, which skipped the tail. The body is not re-indented
			   so that every earlier patch's anchor, and gates 2ck/2cl/2cg, still see the same lines. */
			do {

			/*@ #FAITHFUL-740: BOTH temperature arms below were wrong in the same
			   three ways, and the third one STALLS THE MEASURE CYCLE.
			   Oracle optic_mm_calculate, int arm @0xa28c-0xa2ec and ext arm
			   @0xa344-0xa380:
			     (1) CONDITION — `addiu $2,$2,0xfa7 / sltiu $2,$2,0x2` accepts
			         ret in {-4007,-4006} = INTTEMP {OVERFLOW,UNDERRUN}; the ext
			         arm's 0xfa9 accepts {-4009,-4008} = EXTTEMP {OVER,UNDER}.
			         We tested OVERFLOW only, so an UNDERRUN fell through unhandled.
			     (2) LEVEL — the oracle passes `$4 = 0` = OPTIC_DBG_MSG, which is
			         SILENT at the default onu_debug_lvl (ERR). We used
			         OPTIC_DEBUG_ERR, which always prints. On this bench the ext arm
			         fires every measure tick, so dmesg took ~16 lines/second.
			         🔴 The spam was a LEVEL MISMATCH, not a real error — and fixing
			         it by lowering the level is the FAITHFUL fix, not a suppression.
			     (3) 🔴 CONTROL FLOW, the one that matters — the oracle's `beqz`
			         skips only the LOGGING. The ext arm falls straight into
			         `optic_temperature_store` @0xa380: BOTH paths arrive there. Our
			         `continue` restarted the whole while-loop, abandoning
			         temperature_store, the alarm check and everything after it — so
			         with a cold/uncalibrated temperature the measure cycle could
			         never complete even once. Prime suspect for #182 (the FSM
			         cycling 2->3->4->8 instead of settling at 9=RUN).
			   Message text is the oracle's own ($LC at @0xa374 / @0xa2b4), with both
			   bounds shifted <<4 to match the fixed-point temperature — note the
			   `sll $6,$6,0x4` sits in the jal's DELAY SLOT, so it applies to arg3.
			   #FAITHFUL-999zzzzzzzzzzi0 (W377 item 8) — THE ctrl+0x688 GATE IS NOW PORTED. This
			   paragraph used to say it was not, because the offset was "unmapped in
			   our struct"; it is config.measurement.t_src (W47 §4.2: 9 references,
			   ONE writer, mm_cfg_set @0x883c, raw from wire +0x2e, no bound), and our
			   goi_ext_status_get, mm_ddmi_electrical_voltage_get and optic_mm_power_get
			   already read it. The gate itself is at the ext step below. The
			   optic_dcdc_apd_set abort (`bnez $2, 0xa4d0`) is reproduced as the
			   `continue` in both APD arms below, because our optic_mm_calculate
			   CONTAINS the loop the oracle's is called from. */
			/* get (new) internal temperature */
			ret = optic_mm_temp_int_get ( p_ctrl );
#if (OPTIC_INT_TEMP_REACTION == ACTIVE)
			/*@ #190 / patch 850: the DISABLE arm's condition is UNCHANGED, and
			   the reason is worth recording because I got it wrong first.
			   🔴 THE ORACLE'S `beqz $2, 0xa2f4` @0xa29c IS NOT "ret != 0" — the
			   predicate is computed TWO INSTRUCTIONS EARLIER:
			       a294  addiu $2, $2, 0xfa7   ; ret + 4007
			       a298  sltiu $2, $2, 0x2     ; (ret+4007) < 2  <=> ret in
			                                   ;   {-4007, -4006}
			       a29c  beqz  $2, ok_arm
			   i.e. EXACTLY OPTIC_STATUS_INTTEMP_UNDERRUN || _OVERFLOW, which is
			   what this code already tested. I dumped from the branch instead of
			   the function entry, read the `beqz` as a test on the return value,
			   and "corrected" this to `ret != OPTIC_STATUS_OK` — a real
			   faithfulness regression that gate 2ck caught on the same day.
			   ⇒ A `beqz` acts on whatever was last written to that register.
			     Dump from the SYMBOL START, never from the branch. */
			if ((ret == OPTIC_STATUS_INTTEMP_OVERFLOW) ||
			    (ret == OPTIC_STATUS_INTTEMP_UNDERRUN)) {
				/*@ oracle @0xa2a4-0xa2cc, print level $4 = 0 = MSG */
				OPTIC_DEBUG_MSG("iTemp range error (%d < %d < %d)",
					p_ctrl->config.range.tabletemp_intnom_min <<
						OPTIC_FLOAT2INTSHIFT_TEMPERATURE,
					p_ctrl->calibrate.temperature_int,
					p_ctrl->config.range.tabletemp_intnom_max <<
						OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
				/*@ 🔴🔴 #FAITHFUL-PORT(999zzzzzzzzz8): THE THERMAL ARMS CALLED THE WRONG LEVEL (W164).
				   This was `optic_ll_dcdc_apd_set(OPTIC_DISABLE)` — the raw LL leaf —
				   where the oracle calls the HIGH-LEVEL verb
				   `optic_dcdc_apd_set(p_ctrl, 0)` at @0xa2cc (a1 = 0 from
				   `move $5,$zero` in the jal's DELAY SLOT). The two are NOT
				   interchangeable, and the difference is the shadow:
				     · `optic_dcdc_apd_set` acts IFF `dcdc_apd_shadow == req`, and on
				       success writes `shadow := !req` (oracle `sw $18,0x5d8($17)`
				       @0x12d1c, itself in a delay slot).
				     · `optic_ll_dcdc_apd_set` programs the converter and NEVER TOUCHES
				       THE SHADOW.
				   ⇒ Two real consequences, both invisible until a temperature excursion:
				     (1) THE SHADOW DESYNCHRONISES. `dcdc_apd_shadow` holds the INVERSE
				         of the hardware state, so after an LL-only disable the pair goes
				         out of step and `optic_dcdc_apd_voltage_get`'s consistency test
				         (`shadow == readback` -> -1) starts FAILING on a healthy
				         converter. That -1 propagates through
				         `optic_calc_offset_and_thresh`.
				     (2) NO IDEMPOTENCE. The shadow is what stops a repeat request from
				         re-programming the rail; without it we reprogrammed the
				         converter on EVERY tick for as long as the reading stayed out
				         of range, where stock programs it exactly once.
				   ⛔ AND THE LANDMINE NEXT DOOR, from W164 §Q8: `optic_ll_dcdc_apd_set`
				     takes ONE argument, and the oracle passes it the LATCH VALUE, not
				     `p_ctrl`. Writing `optic_ll_dcdc_apd_set(p_ctrl, mode)` compiles and
				     makes every call take the `!= 1` arm — always DISABLE, silently,
				     with rc 0. The verb below takes (p_ctrl, mode); the leaf takes
				     (mode). Do not "unify" them.
				   ⚠ The 10-cycle warm-up that disarms THIS arm is already ours: the
				     oracle gates the DISABLE on `ctrl->u32@0x8fc >= 10` inside
				     `optic_mm_temp_int_get`, and our equivalent is the
				     `temp_measure < OPTIC_MIN_TEMP_MEASURES` early return in
				     drv_optic_mm.c. Nothing to add here.
				   ⬜ NOT DONE HERE, deliberately: the oracle ABORTS THE WHOLE TICK on a
				     non-zero return from either APD call (two staggered epilogue entries,
				     @0xa4d0 / @0xa4d4). Ours assigns `ret` and falls through to the eTemp
				     read. That is a control-flow change inside a merged function and it is
				     split out rather than smuggled in with a call-level fix — the same
				     discipline that split F5 from G2/G3. Realistic return set is {0,
				     -4001}, and -4001 only when the shadow is corrupt, so the practical
				     exposure is small. */
				/*@ #FAITHFUL-DEVIATION(rx event counters) — W954: count the range error and, when the call below
				   switches the converter (it acts only while the shadow says ON = 0), the APD-off
				   event. Memory reads/stores only; the call and its abort are 7.5.1's (@0xa2cc). */
				{
					const uint32_t rxev_apd_was = p_ctrl->dcdc_apd_shadow;

					optic_rx_event_note ( OPTIC_RXEV_ITEMP_RANGE, (int32_t)ret,
						p_ctrl->calibrate.temperature_int,
						p_ctrl->config.range.tabletemp_intnom_min <<
							OPTIC_FLOAT2INTSHIFT_TEMPERATURE,
						p_ctrl->config.range.tabletemp_intnom_max <<
							OPTIC_FLOAT2INTSHIFT_TEMPERATURE );
					ret = optic_dcdc_apd_set (p_ctrl, OPTIC_DISABLE);
					if (ret == OPTIC_STATUS_OK && rxev_apd_was == 0)
						optic_rx_event_note ( OPTIC_RXEV_APD_OFF,
							p_ctrl->calibrate.temperature_int, 0, 0, 0 );
				}
				/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzz9 / W164 §Q5): W164 TICK-ABORT: the oracle returns here
				   on a non-zero rc and abandons the rest of the measurement cycle.
				   Verified in the binary personally, not taken from the spec:
				     a2cc  jal  optic_dcdc_apd_set
				     a2d0  move $5,$zero          DELAY SLOT: a1 = 0 = DISABLE
				     a2d4  bnez $2,0xa4d0         <- non-zero: jump to the EPILOGUE
				     a2d8  lw   $ra,0x2c($sp)     DELAY SLOT of that branch
				   and 0xa4d0 lands INSIDE the register-restore run, which means it
				   skips `move $2,$18` @0xa4c8 — the normal path's return-value setup.
				   ⇒ the abort returns the APD error VERBATIM, and everything after this
				   point in the cycle (the ctrl+0x688 branch, temp_ext, temperature_store,
				   the alarm check, the power/RSSI chain and every bias/codeword call) is
				   skipped for that tick.
				   ⛔⛔ `continue` IS THE RIGHT TRANSLATION HERE, AND #182 IS THE REASON TO
				     SAY SO EXPLICITLY RATHER THAN QUIETLY. Patch 740 had to REMOVE a
				     `continue` from the temperature arms a few lines above, because there
				     the oracle's `beqz` skips only the LOGGING and both paths fall through
				     to `optic_temperature_store`. Our `continue` abandoned the cycle and
				     the FSM could never reach RUN. The distinction is not the idiom, it is
				     what the ORACLE does: there it falls through, here it genuinely
				     returns. Three sibling sites in this same block already use `continue`
				     for exactly this (temperature_store, the alarm check, the mode gate).
				   ⚠ EXPOSURE IS SMALL AND STATED, so this is not sold as a big fix:
				     `optic_dcdc_apd_set`'s reachable set is {0, -1, -4001} — -4001 only
				     when `dcdc_apd_shadow` is neither 0 nor 1 (corrupt), -1 only when the
				     LL write-back check fails, and a no-change request returns 0. So this
				     arm almost never fires. It is ported because the oracle does it, not
				     because it was observed. */
				if (ret != OPTIC_STATUS_OK)
					continue;
			} else {
				/*@ 🔴🔴 THE ARM THAT WAS MISSING (oracle
				   @0xa2f4-0xa334). Without it the FIRST excursion
				   LATCHES the APD supply off for the whole boot,
				   because nothing else ever re-enables it. Measured on
				   r140/r141: optic_bosa_init enabled it at 64.8 s, the
				   settling transient disabled it 88.8-116.4 s, and
				   `optic dcdc_apd_status_get` still read enable=0
				   minutes later -- while this same unit's own stock
				   firmware reads enable=1 target=20752 voltage=20703.

				   ⭐ THE ±1 K IS A HYSTERESIS BAND, NOT A ROUNDING
				   FUDGE. BOTH edges of temperature_int must be inside
				   the window before the supply comes back, so a reading
				   parked exactly on the limit cannot chatter the APD at
				   the measure-tick rate. The oracle spends two whole
				   rangecheck calls on this (@0xa304 with temp+1 and
				   @0xa31c with temp-1); reproducing only one of them
				   would silently remove the guard. */
				uint16_t t_int = p_ctrl->calibrate.temperature_int;

				if ((optic_rangecheck_itemp_nom (
						&(p_ctrl->config.range),
						(uint16_t)(t_int + 1))
				     == OPTIC_STATUS_OK) &&
				    (optic_rangecheck_itemp_nom (
						&(p_ctrl->config.range),
						(uint16_t)(t_int - 1))
				     == OPTIC_STATUS_OK)) {
					/*@ ⚠ NO LOG HERE, deliberately. The oracle's OK arm is
					   `beqz $2, 0xa2dc` @0xa334 — it checks the return and
					   branches, with no debug_print anywhere in the arm. An
					   OPTIC_DEBUG_ERR here would also trip gate 2ck, which
					   forbids ERR-level logging in either temperature arm
					   for the reason patch 740 exists: stock is SILENT here
					   and we flooded dmesg at ~16 lines/s. */
					/*@ Same level correction as the DISABLE arm above — oracle
					   @0xa32c, a1 = 1 from `addiu $5,$zero,0x1` in the jal's
					   DELAY SLOT. The re-enable MUST also go through the verb,
					   or the shadow it maintains is only half-updated, which is
					   worse than not updating it at all. */
					/*@ #FAITHFUL-DEVIATION(rx event counters) — W954: count the APD-on event when the call below
					   switches the converter (it acts only while the shadow says OFF = 1). */
					{
						const uint32_t rxev_apd_was = p_ctrl->dcdc_apd_shadow;

						ret = optic_dcdc_apd_set (p_ctrl, OPTIC_ENABLE);
						if (ret == OPTIC_STATUS_OK && rxev_apd_was == 1)
							optic_rx_event_note ( OPTIC_RXEV_APD_ON,
								t_int, 0, 0, 0 );
					}
					/*@ Same abort as the DISABLE arm, reached the other way round —
					   the oracle's test here is INVERTED and the fall-through is
					   the error path, which is easy to read backwards:
					     a32c  jal  optic_dcdc_apd_set
					     a330  addiu $5,$zero,0x1   DELAY SLOT: a1 = 1 = ENABLE
					     a334  beqz $2,0xa2dc       <- ZERO: rejoin the normal path
					     a338  lw   $ra,0x2c($sp)   DELAY SLOT
					     a33c  j    0xa4d4          non-zero: EPILOGUE
					   i.e. `beqz` branches AWAY to success, so the straight-line
					   continuation is the ABORT. Reading @0xa334 as "branch on
					   error" inverts the whole arm. */
					if (ret != OPTIC_STATUS_OK)
						continue;
				}
				/* else: inside the window but ON an edge -> leave the
				   supply in whatever state it is in. The oracle's
				   `bnez $2, 0xa2dc` on BOTH checks falls through to the
				   common tail without touching the APD, which is what
				   makes the band a band. */
			}
#endif
			/*@ get external temperature
			   #FAITHFUL-999zzzzzzzzzzi0 (W377 item 8): ONLY WHEN t_src < 2, as 7.5.1's optic_mm_calculate:
			       a2dc  lw    $2, 0x688($16)      config.measurement.t_src, 32-bit
			       a2e0  sltiu $2, $2, 0x2
			       a2e4  beqz  $2, 0xa380          >= 2 -> optic_temperature_store, SKIPPING
			       a2ec  j     0xa344              <  2 -> optic_mm_temp_ext_get + its print
			   With the step skipped, temperature_ext / temperature_ext_nom keep their last
			   values (0 after optic_mm_init / optic_ctrl_reset) and no type-15 measurement
			   is started. mm_cfg_set stores t_src RAW (no bound, oracle @0x883c), so >= 2
			   is a state userland can select on stock too.
			   ⚠ THE PREDICATE IS SITE-SPECIFIC, do not normalise it: this site is `< 2';
			     goi_ext_status_get, mm_ddmi_electrical_voltage_get and optic_mm_power_get
			     test `!= 0'; the calc_voltage selectors test `== 1'. `ret' is not read on
			     the skip path: optic_temperature_store overwrites it next, and the
			     oracle never returns the ext step's rc either. */
			if (p_ctrl->config.measurement.t_src < 2) {
				ret = optic_mm_temp_ext_get ( p_ctrl );
#if (OPTIC_EXT_TEMP_REACTION == ACTIVE)
				/*@ #FAITHFUL-999zzzzzzzzzzh7 (W339 §A.6, W349 A4): optic_mm_calculate's ext arm @0xa344-0xa380 prints its OWN line,
				   LEVEL 0 and UNLATCHED, for exactly {-4009,-4008} (`addiu $2,$2,0xfa9; sltiu $2,$2,0x2`, gate 2ck):
				   'eTemp range error (%d < %d < %d)' with min<<4, the filtered temperature, max<<4. The latched
				   LEVEL-1 line with the errorcode is optic_mm_temp_ext_get's, for any nom2corr failure. */
				if ((ret == OPTIC_STATUS_EXTTEMP_OVERFLOW) ||
				    (ret == OPTIC_STATUS_EXTTEMP_UNDERRUN)) {
					OPTIC_DEBUG_MSG("eTemp range error (%d < %d < %d)",
						p_ctrl->config.range.tabletemp_extnom_min <<
							OPTIC_FLOAT2INTSHIFT_TEMPERATURE,
						p_ctrl->calibrate.temperature_ext,
						p_ctrl->config.range.tabletemp_extnom_max <<
							OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
				}
#endif
			}	/*@ t_src < 2 -- oracle @0xa2e4 */
			/*@ ⭐⭐ 999zzzzzzz9 — FOUND BY THE r270 BOOT TEST, WHICH NO STATIC GATE COULD
			     HAVE CAUGHT: a debug print is neither a register write nor a return code,
			     so reg_effect, ret_set, ko_audit and byte_account are all blind to it.
			   THE OBSERVATION: the r270 clone logged `power measurement: -4802' 8x at 1 s
			     intervals (t=136..144) and STOCK LOGS NOTHING THERE (user, measured).
			   THE MEASUREMENT: the oracle's `optic_thread_measure' makes **exactly ONE**
			     `optic_debug_print' (`re_callees --callers', both sides) -- @0x594, level 2,
			     "%s: age increase failed!". OURS MADE SEVEN. Six were ours-only.
			   🔴 AND THIS IS THE SAME DEFECT PATCH 740 / #182 ALREADY FIXED, ONE SITE ALONG.
			     Gate 2ck exists because two temperature arms in this same loop logged at
			     OPTIC_DEBUG_ERR where the oracle passes level 0 = OPTIC_DBG_MSG, which is
			     SILENT at the default `optic_debug_level' of 2 -- "that is why stock prints
			     nothing here and we flooded dmesg at ~16 lines/s". Patch 740 converted the two
			     arms it knew about; these THREE were never swept. So the fix here is the
			     ESTABLISHED one -- demote the level, do NOT delete the diagnostic, so it is
			     still available when someone raises optic_debug_level.
			   ⚠ THE `-4802' RETURN ITSELF IS FAITHFUL AND STAYS. `optic_mm_power_get' returns
			     OPTIC_STATUS_CAL_CONFIG_INCOMPLETE while `calibrate.measurement.ddmi_settle'
			     is non-zero, and the oracle has that exact arm (@0xa1a4-0xa1b0: `lbu 0x4ee' /
			     `beqz' -> continue, else -4802). It is a startup SETTLE window and it clears
			     itself: re-measured on the live clone at 10 min uptime, still exactly 8
			     occurrences, last at t=144.7, with every meas_* channel then populated. What
			     was wrong was printing it at ERR, not returning it.
			   ⚠ The `continue' control flow is UNCHANGED on all three arms -- 2ck's own note
			     says the continue clause is the one that matters, and a level change must not
			     become a control-flow change. */
			ret = optic_temperature_store ( p_ctrl );
			if (ret != OPTIC_STATUS_OK) {
				/*@ #FAITHFUL-PORT(999zzzzzzzzzzg4) W302 §4.3: the oracle passes level 2
				   here (`addiu $4,$zero,0x2' @0xa394 before $LC5) — ERR, not MSG. The
				   opposite direction from the patch-740 demotions (2ck), which is why it
				   was mistaken for an already-swept case. */
				OPTIC_DEBUG_ERR("temperature store error" );
				continue;
			}

#if (OPTIC_TEMPERATURE_ALARM == ACTIVE)
			ret = optic_check_temperature_alarm ( p_ctrl );
			if (ret != OPTIC_STATUS_OK) {
				/*@ level 2 as well: `addiu $4,$zero,0x2' @0xa3bc before $LC6. Reachable
				   again now that optic_check_temperature_alarm returns the ring's rc. */
				OPTIC_DEBUG_ERR("temperature alarm check" );
				continue;
			}
#endif
			/* ⭐ FIFTH "OPTIC_BOSA_2 IS NOT OPTIC_BOSA" INSTANCE (after 999zzzzz8 and
			   999zzzzzzz3's two and 999zzzzzzz5's one). The oracle's own gate here is
			   `mode == 2' ONLY:
			       500  lw    $3, 0x5fc($16)      config.mode
			       504  addiu $2, $zero, 0x2
			       508  bne   $3, $2, 0x554       mode != BOSA -> skip the power half
			   We admitted BOSA_2 as well, so in that mode we would run the power/RSSI chain
			   7.5.1 skips. Harmless on this boot (mode == 2) but wrong, and after
			   999zzzzzzz4's validation `config.mode' can no longer BE 3 anyway. */
			if (p_ctrl->config.mode != OPTIC_BOSA)
				continue;

			/* following functions are not applicable
			   without external temperature */
			ret = optic_mm_power_get ( p_ctrl );
			if (ret < OPTIC_STATUS_OK) {
				/*@ #FAITHFUL-999zzzzzzzzzzj1 D3 (W392): level 1 (`li $4,1' @0xa3f4 in the oracle's
				   optic_mm_calculate). 999zzzzzzz9 demoted it to 0 from a bench observation ("stock logs
				   nothing here") read against the wrong function; level 1 is ALSO silent at the default
				   optic_debug_level (ERR, .data+0x364 = 2), which is why stock logs nothing. */
				OPTIC_DEBUG_WRN("power measurement: %d", ret);
			}

			/*@ #FAITHFUL-750 -- the post-power tail of optic_mm_calculate, made oracle-exact.
			   Oracle @0xa404-0xa468, decoded instruction by instruction:

			     a404  lw    $2, 0x77c($16)       ; config.debug_mode
			     a408  bnez  $2, 0xa460           ; debug mode -> SKIP the pair
			     a410  lw    $3, 0x644($16)       ; config.dcdc_apd.enable
			     a414  bne   $3, $2(=1), 0xa460   ; not enabled -> SKIP the pair
			     a41c  jal   optic_dcdc_apd_update
			     a424  beqz  $2, 0xa43c           ; ok -> skip the LOGGING only
			     a42c  addiu $4, $zero, 0x1       ; LEVEL 1 = OPTIC_DBG_WRN
			     a434  jal   optic_debug_print    ; $LC8 "optic_dcdc_apd_update(): %d"
			     a43c  jal   optic_calc_offset    ; <-- FALLS THROUGH, unconditionally
			     a444  beqz  $2, 0xa460
			     a450  addiu $4, $zero, 0x1       ; LEVEL 1 = WRN again
			     a458  jal   optic_debug_print    ; $LC9 "optic_calc_offset(): %d"
			     a460  jal   optic_check_rx_alarm ; <-- FALLS THROUGH, unconditionally

			   FOUR DEFECTS. The first two are #182's dmesg storm and its stalled cycle:

			   1. CONTROL FLOW -- the oracle's `beqz` skips only the LOGGING; both arms fall
			      into the next call. Our `continue` restarted the whole while-loop. With
			      calibrate.temperature_ext pinned at 0 (#106 residue) the dcdc step fails
			      EVERY tick with -4008 = EXTTEMP_UNDERRUN, so the cycle was abandoned at
			      exactly that point every single time and nothing after it ever ran -- not
			      calc_offset, not the alarm checks, not biasmod_average.
			      This is the SAME defect patch 740 fixed one step earlier. 740 made the
			      cycle reach here; here it stopped again, which is why the r133 dmesg storm
			      MOVED from "eTemp overflow" to "optic_dcdc_apd_update(): -4008" instead of
			      going away. Two instances of one bug, one step apart.
			   2. LEVEL -- the oracle passes `$4 = 1` = OPTIC_DBG_WRN, silent at the default
			      onu_debug_lvl (ERR). We used OPTIC_DEBUG_ERR => 1365 lines in ~90 s on
			      r133 (~16/s). Lowering it is the FAITHFUL fix, not a suppression: WRN is
			      the level stock prints this at.
			   3. THE TWO GATES -- the oracle runs the dcdc/offset pair only when
			      debug_mode == 0 AND config.dcdc_apd.enable == 1; we ran it unconditionally.
			      `enable` had no field on our side at all until this patch (7.5.1's
			      dcdc_apd_cfg_set payload leads with `uint32_t enable`).
			      MEASURED, not assumed: the spare's own stock firmware reports
			      `optic dcdcacg` -> enable=1, so adding the gate does NOT switch the block
			      off on this unit. Capture:
			      port_scoping/stock_bench_baseline/stock_dcdc_bosa_tx_cfg_2026-08-09.txt
			      ctrl+0x77c == config.debug_mode is proven by correspondence, not guessed:
			      the oracle's own loop-tail tests `lhu 0x578 == 0` then `lw 0x77c != 0`, and
			      ours tests `temperature_ext == 0 || debug_mode == true` -- same two tests,
			      same order, right below.
			   4. CALL ORDER -- patch 700 had MOVED optic_check_rx_alarm UP above this block
			      because the `continue`s made it unreachable. With the cause fixed that
			      workaround is itself a divergence, so it is undone and the call sits where
			      the oracle puts it (@0xa460, after calc_offset, ungated).
			      KEEPING 700'S LESSON, which was correct and is durable: "leaf-correct is
			      not init-complete, from the other end -- the function was verified and not
			      what stands between the loop head and it." 700 diagnosed the reachability
			      right; it treated the symptom (move the call) instead of the cause (the
			      `continue`).

			   #FAITHFUL-999zzzzzzzzzzj1 D4 (W392 §2 7b): optic_mm_thresh_calc is NOT called here any more.
			   The oracle's optic_mm_calculate has 13 callees and none is a thresh call; the module has no
			   optic_mm_thresh_calc / optic_calc_digitword / optic_mm_thresh_set symbol at all; and the
			   values it produced (calibrate.thresh_codeword_los/_ovl) are read only as arguments of
			   optic_ll_int_bosa_handle, whose body never uses them. (The comment that stood here said the
			   call was "recorded as a ledger item"; no such item existed.) */
#if (OPTIC_DCDC_APD_UPDATE == ACTIVE)
			if ((p_ctrl->config.debug_mode == false) &&
			    (p_ctrl->config.dcdc_apd.enable == 1)) {
				/* temp -> VAPD, duty cycle saturation -> config apd */
				ret = optic_dcdc_apd_update ( p_ctrl );
				if (ret != OPTIC_STATUS_OK)
					OPTIC_DEBUG_WRN("optic_dcdc_apd_update(): %d",
							ret);

				ret = optic_calc_offset ( p_ctrl );	/*@ @0xa43c, 999zzzzzzzzzzl7 */
				if (ret != OPTIC_STATUS_OK)
					OPTIC_DEBUG_WRN("optic_calc_offset(): %d",
							ret);
			}
#endif
			optic_check_rx_alarm ( p_ctrl );
			/*@ patch 770 -- oracle @0xa468, adjacent and in this order,
			   both returns discarded. */
			optic_check_tx_alarm ( p_ctrl );

			/*@ #FAITHFUL-999zzzzzzzzzzj1 D1+D2 (W392 §2): the tail of 7.5.1's optic_mm_calculate
			   (@0xa470-0xa4c8): with temperature_ext == 0 (`lhu 0x578') or debug mode (`lw 0x77c') it
			   RETURNS its running rc (power_get's, or calc_offset's when the APD block ran); otherwise it
			   returns biasmod_average(ctrl, 1)'s rc, printing each failure at level 1 ($LC10 @0xa4ac).
			   optic_thread_measure then posts the servo only if that rc is 0 (`beqz $2' @0x5b0). Ours
			   used to `continue' in both skip cases (never posting) and to post even after a failed
			   average. `ret' here is still power_get's / calc_offset's rc: nothing after them writes it. */
			if ((p_ctrl->calibrate.temperature_ext != 0) &&
			    (p_ctrl->config.debug_mode == false)) {
				/** read abias / amod for average */
				for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
					ret = optic_mpd_biasmod_average( p_ctrl, i );
					if (ret != OPTIC_STATUS_OK)
						OPTIC_DEBUG_WRN("optic_mpd_biasmod_average(%d): %d",
								i, ret);
				}
			}
			if (ret != OPTIC_STATUS_OK)
				continue;

			/*@ 999j: the average-current limiter, oracle @0x500-0x514 -- it sits
			   exactly here, after the biasmod average and BEFORE the loop-mode
			   demux, and it runs on the MEASURE thread (the servo runs on the
			   worker), so it is independent of the loop-control dispatch.
			   ⚠⚠ THE GATE IS `== OPTIC_BOSA` EXACTLY.  The oracle tests
			     `ctrl+0x5fc == 2` (`lw $3,0x5fc($16)` / `addiu $2,$zero,0x2` /
			     `bne $3,$2` @0x500-0x508) and our enum is NOMODE=0, OMU=1,
			     BOSA=2, BOSA_2=3 -- so BOSA_2 is EXCLUDED.  The measure thread's
			     own earlier gate accepts BOTH modes; copying that idiom here
			     would be a real divergence, so the single-value test is
			     deliberate. */
			/*@ ⚠ #FAITHFUL-999zzzzzzzzzzj1: the fifo post below moved INSIDE this gate — the oracle's
			   `bne' @0x508 skips bosa_avg_current_limit AND the post together. (Unchanged on a BOSA unit;
			   mode != BOSA already left the cycle above.) */
			if (p_ctrl->config.mode == OPTIC_BOSA) {
				(void) bosa_avg_current_limit ( p_ctrl );

			/*@ #FAITHFUL-W67 F1-F5.  What stood here was, in order:
			     F1  the OPENLOOP servo, INLINE, on the MEASURE thread — the one
			         genuine two-thread exposure, since the dualloop servo runs on
			         the worker.  It is now bosa_openloop_ctrl(), dispatched by the
			         worker, which is where 7.5.1 runs it.
			     F2  `if (loop_mode != DUALLOOP) continue;' — which meant COMBILOOP
			         reached NO servo at all and NOLOOP/OPENLOOP never reached the
			         worker.  The oracle posts id 3 UNCONDITIONALLY and lets the
			         worker select on ctrl+0x730.
			     F3  an `#ifdef OPTIC_LIBRARY' fork calling dualloop() directly from
			         this thread.  NOT COMPILED here, and almost certainly the origin
			         of the filed "the servo runs from two threads" claim.
			     F4  `loop_mode_old', the file-static that signalled a mode change.
			     F5  a TWO-WAY post that used a second fifo id (6) to carry the
			         restart bit.  That bit is now the ctrl+0x918 latch (A2), so one
			         id suffices and id 6 has no writer left.
			   ⚠ The GPONSW-998 "ocalodi left the integrator wrong" block inside F1 is
			     deleted too, and that is oracle-sourced rather than tidying: it
			     hand-inlined optic_mpd_cint_set with the A1x shift base (7) on an A2x
			     part — our own optic_mpd_cint_set selects 10 — and the ORACLE's
			     openloop is 136 B with three callees, none of them cint.  7.5.1 sets
			     the coefficients at MODE-CHANGE time in optic_mpd_loopmode (3 call
			     sites, which ours matches exactly), reached from bosa_loopmode_set.
			     So the producer survives; only the wrong-base duplicate goes. */
			(void) optic_fifo_write ( &(p_ctrl->event_worker),
						  &(p_ctrl->fifo_worker),
						  OPTIC_FIFO_BOSA_DUALLOOP,
						  NULL, 0 );
			}
			} while (0);	/* end of the inlined optic_mm_calculate (999zzzzzzzzzzl9995) */
		}

		/*@ #FAITHFUL-PORT(473 pll read dsm) 999zzzzzzzzzzl9995 — 7.5.1 optic_thread_measure @0x554-0x568:
		   `lw $2,0x908($16)` / `beqz $2,0x570` / `jal optic_ll_pll_read_dsm` (a0 = ctrl) / `sw $2,0x1c($sp)`.
		   Every RUN-state pass reaches it except the age-callback NULL print; the state != RUN pass does
		   not (`j 0x56c` @0x458). The callback is registered by optic_sgmii_clk_set_register (999zzzzzzzzzzl9994),
		   which nothing in the shipped module set calls, so on stock and here this test fails. */
		if (p_ctrl->sgmii_clk_set != NULL)
			ret = (enum optic_errorcode) optic_ll_pll_read_dsm ( p_ctrl );
	}
#ifdef OPTIC_LIBRARY
	while (0);
#endif
	return 0;
}

/*@ ===================== #FAITHFUL-PORT: the three loop-mode servos =====================
   7.5.1 runs the BOSA servo on the WORKER thread, selected from `config.bosa.loop_mode`
   (`ctrl+0x730`) inside `optic_thread_worker`'s fifo-id-3 arm.  Ours ran the OPENLOOP arm
   INLINE ON THE MEASURE THREAD and dropped COMBILOOP entirely.  Restoring the oracle's shape
   is what this block does; see the patch header for the full disposition table.

   B1-B4 — the oracle's four PRIVATE `.bss` statics, one per servo.
   ⛔ FOUR SEPARATE STATICS, NOT ONE SHARED.  Dispatch spec §0.1 measured every access to each
   offset as lying inside exactly one function; folding them together would couple the modes.
   ⭐ And dualloop deliberately has NO last-temperature static — it runs its regulation on every
   invocation.  Do not add a fifth by symmetry. */
static uint16_t s_openloop_last;	/*@ oracle .bss+0x978, u16 (`lhu`/`sh`) */
static uint16_t s_singleloop_last;	/*@ oracle .bss+0x970, u16 (`lhu`/`sh`) */
static uint32_t s_singleloop_restart;	/*@ oracle .bss+0x974, u32 (`lw`/`sw`)  */
static uint32_t s_dualloop_restart;	/*@ oracle .bss+0x97c, u32 (`lw`/`sw`)  */

/*@*
	The shared RX-power hysteresis check.

	#FAITHFUL-PORT 7.5.1 `anon@0xfdc8` (144 B, no FUNC symbol — llvm-objdump mis-annotates it
	as `optic_powerlevel_set+0x24`, but that function is only 36 B and ends exactly at 0xfdc8).
	All three servos call it as `if (ctrl->[0x67c]) helper(ctrl);` — openloop @0x10160,
	singleloop @0x101fc, dualloop @0xfee0, all three with `$4` still holding `ctrl`.

	FIELD MAP, each confirmed by a CONSISTENT BIAS rather than by one reading (W65: never
	compute `ours = oracle + K` from a single row):
	  rssi        ctrl+0x584 -> calibrate.meas_power_1490_rssi
	  autolevel   ctrl+0x67c -> config.measurement.RSSI_autolevel        (ours 0x8a0)
	  low  TH     ctrl+0x680 -> config.measurement.RSSI_1490threshold_low  (ours 0x8a4)
	  high TH     ctrl+0x684 -> config.measurement.RSSI_1490threshold_high (ours 0x8a8)
	  powerlevel  ctrl+0x558 -> calibrate.powerlevel                     (ours 0x748)
	The middle three land on one bias (0x224) across three adjacent u32 members — three
	witnesses, which is what makes the mapping DATA and not an inference.

	⚠ FOUR WAYS OUR OLD INLINE VERSION DIVERGED, all fixed here:
	1. IF / ELSE-IF, not two independent tests.  With a sane `low <= high` the two agree; with
	   `low > high` (a wire value nothing validates) ours called set(P0) and THEN set(P1).
	2. THE IN-BAND ARM IS THE HYSTERESIS and returns having touched nothing.  Ours fell through
	   both tests, which happened to do nothing — the same outcome by accident, not by design.
	3. The equality guard on the CURRENT powerlevel, which ours had no counterpart for.
	4. The MSG-level print, reproduced verbatim from the oracle's own `.rodata` so a later audit
	   does not read its absence as a defect.  Silent at the default level (ERR).

	⬜ RESIDUAL, filed not fixed: the oracle's `optic_bosa_powerlevel_set` writes `ctrl+0x558`
	UNCONDITIONALLY (@0xfca8, in a delay slot) and has NO internal equality guard, so a
	same-value set from the IOCTL path redoes the whole gainbank/calibration sequence in stock
	and is skipped in ours.  That is a divergence in THAT function, not here; on this path the
	two are equivalent because the oracle guards at this level instead.
	✅ Width note, CLOSED by 999zzzzj (r243): `meas_power_1490_rssi` is now `uint32_t`, matching
	the oracle. This note used to say it was a `uint16_t` and that the cast below made the
	comparison 'identical for every value our field can hold' — which was true, and was exactly
	the problem: the field could not hold the top 255/256ths of the domain. The cast is retained
	and is now a no-op. Held by gate 2ef.
*/
static void optic_bosa_powerlevel_hysteresis ( struct optic_control *p_ctrl )
{
	uint32_t rssi = (uint32_t) p_ctrl->calibrate.meas_power_1490_rssi;
	uint32_t low  = p_ctrl->config.measurement.RSSI_1490threshold_low;
	uint32_t high = p_ctrl->config.measurement.RSSI_1490threshold_high;
	enum optic_powerlevel newlevel;

	if (rssi < low)
		newlevel = (high < rssi) ? OPTIC_POWERLEVEL_1 : OPTIC_POWERLEVEL_0;
	else if (high < rssi)
		newlevel = OPTIC_POWERLEVEL_1;
	else
		return;				/* in band — this IS the hysteresis */

	if (p_ctrl->calibrate.powerlevel == newlevel)
		return;

	OPTIC_DEBUG_MSG("auto %d, RSSI: %d, low TH: %d, high TH: %d",
			p_ctrl->config.measurement.RSSI_autolevel, rssi, low, high);

	(void) optic_bosa_powerlevel_set ( p_ctrl, newlevel );
}

/*@*
	Open-loop servo.

	#FAITHFUL-PORT 7.5.1 `bosa_openloop_ctrl` @0x10120 (136 B), decoded instruction by
	instruction.  Return value is never set on any path and its only caller discards `$2`, so
	`void`.

	🔴 THE CHANGE-DETECT GUARD IS NEW AND IS A REAL FIX, not tidying.  Our inline version called
	`optic_mpd_biasmod_update` on EVERY measure tick; the oracle calls it only when
	`calibrate.temperature_int` (`ctrl+0x574`) has moved since the last commit (@0x10168-0x10170
	against `.bss+0x978`).
	⚠ The oracle RE-READS `ctrl+0x574` after the two updates (@0x1018c) rather than storing the
	value it compared, so a `biasmod_update` that moved the temperature is not missed.  The read
	below is a fresh one for the same reason — do not hoist it into a local above the calls.
	⚠ The oracle tests `ctrl+0x77c == 1`, not `!= 0`; our field is a `_Bool` so the distinction
	is unobservable, and it is written as the oracle's equality anyway.
*/
void bosa_openloop_ctrl ( struct optic_control *p_ctrl )
{
	enum optic_current_type i;

	if (p_ctrl->loop_restart) {		/* path A — read and clear */
		p_ctrl->loop_restart = 0;
		return;
	}
	if (p_ctrl->config.debug_mode == true)	/* path B */
		return;
	if (p_ctrl->config.measurement.RSSI_autolevel)
		optic_bosa_powerlevel_hysteresis ( p_ctrl );

	if (p_ctrl->calibrate.temperature_int == s_openloop_last)
		return;				/* path D — nothing moved */

	for (i = OPTIC_BIAS; i <= OPTIC_MOD; i++)
		(void) optic_mpd_biasmod_update ( p_ctrl, i );

	s_openloop_last = p_ctrl->calibrate.temperature_int;
}

/*@*
	Single-loop (COMBILOOP) servo.

	#FAITHFUL-PORT 7.5.1 `bosa_singleloop_ctrl` @0x101a8 (500 B), decoded instruction by
	instruction.  ⭐ Nothing in our tree ran this mode AT ALL before now: the measure thread
	dropped it with `if (loop_mode != OPTIC_BOSA_DUALLOOP) continue;`, so there is no
	double-drive hazard to resolve here — only absent behaviour.

	⛔ `0x10d0` AND `0x10d2` ARE PROGRESS CODES, NOT ERRORS.  @0x102ac-0x102b8 the oracle ANDs
	the return with `~2` and compares against `0x10d0`, which accepts BOTH — they are
	OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE and OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT.  A port that
	writes `if (ret) return;` here ABORTS THE SERVO on a normal in-progress return.
	⚠ `0x10d1` (UPDATE_THRES_NOT_REACHED) is deliberately NOT accepted: clearing bit 1 of
	0x10d2 gives 0x10d0, clearing it from 0x10d1 leaves 0x10d1.

	⚠ THE DRIFT THRESHOLD IS A BYTE LOAD.  @0x10250 `lbu $4,0x5d2($16)` then `sll $4,$4,4`.
	Our `config.temperature_thres_mpdcorr` IS a `uint8_t` since 999zzzzzzzzzzg5 (#378), so no mask
	is needed here any more and the `& 0xFF` that used to stand in for the narrowing is gone.
	(This comment used to say the member could not be narrowed because it "sits inside our largest
	sub-struct".  That was wrong twice: it is a direct member of `struct optic_config`, not of a
	sub-struct, and the 820/830 hazard is not a reason never to narrow — it is a reason to pin the
	neighbours first, which W308 §2 did with struct_offset.py --expect.)  The shift is the existing
	`OPTIC_FLOAT2INTSHIFT_TEMPERATURE` (== 4), which is what `dualloop()` already uses for the
	same field, so this is one constant with one meaning.

	⚠ ARITY, SETTLED #FAITHFUL-999zzzzzzzzzzh2 (W329 O1-§16): the oracle's `optic_mpd_regulation_get` takes FOUR
	arguments — frame 0x30, `sp+0x40` (where an incoming 5th would live) never read.  Ours carried a
	4.5.0 `bool *reset_bias_low` for the GPONSW-593 low-bias workaround, which 7.5.1 does not have at
	all; the parameter, the workaround and the `optic_mpd_p0_correct` call it gated are deleted, so
	both servos now call the oracle's own four-argument function.
*/
void bosa_singleloop_ctrl ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	bool update = false, reset = false, learn[2] = { false, false };
	uint16_t average = 0;
	int32_t drift, thresh;

	if (p_ctrl->loop_restart) {
		s_singleloop_restart = 1;
		p_ctrl->loop_restart = 0;
		return;
	}
	if (p_ctrl->config.measurement.RSSI_autolevel)
		optic_bosa_powerlevel_hysteresis ( p_ctrl );

	if (p_ctrl->calibrate.temperature_int == s_singleloop_last)
		return;

	if (s_singleloop_restart) {
		/*@ @0x10220-0x10248: re-transfer the MOD DAC and only clear the restart once the
		   hardware confirms the transfer took.  ⚠ The `return' here reaches 0x10388, which
		   SKIPS the `.bss+0x970' update — so a failed re-transfer leaves the servo
		   re-entering on the next tick rather than latching the temperature. */
		(void) optic_mpd_biasmod_update ( p_ctrl, OPTIC_MOD );
		(void) optic_ll_mpd_force_dac_transfer ( 1 );
		(void) optic_ll_mpd_mod_check ( &update );
		if (update == false)
			return;
		s_singleloop_restart = 0;
	}

	drift  = (int32_t) p_ctrl->calibrate.temperature_int
		 - (int32_t) p_ctrl->calibrate.temperature_int_ota;
	if (drift < 0)
		drift = -drift;
	thresh = (int32_t) (p_ctrl->config.temperature_thres_mpdcorr
			    << OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
	/*@ #FAITHFUL-FIX(mpd corr threshold 0) — W404 CAL-08, user D9 2026-09-24.  Oracle @0xff40-0xff64
	   (dualloop) and @0x10250 (singleloop): `lbu 0x5d2` / `sll 4` / `slt` — calibrate when drift >= thresh, and
	   goi_cfg_set stores the threshold unvalidated.  With TempMonitorThreshold_MPDcorrection 0 that is
	   0 >= 0 on every tick: the OTA calibration (minutes of busy-wait) ran every tick and the regulation
	   below never ran.  A calibration now needs a temperature CHANGE (drift != 0), so 0 means "recalibrate on
	   any change"; for every threshold >= 1 K the added term is implied and nothing changes (vendor
	   default 3 K).  DEVIATIONS §C `mpd corr threshold 0`. */
	if ((drift >= thresh) && (drift != 0)) {
		(void) optic_mpd_ota_calibration ( p_ctrl );
		return;				/* also skips the 0x970 update */
	}

	(void) optic_mpd_biasmod_update ( p_ctrl, OPTIC_BIAS );

	if (p_ctrl->calibrate.temperature_ext == 0)
		return;

	ret = optic_mpd_regulation_get ( p_ctrl, OPTIC_MOD, &update,
					 &average );
	if (((ret & ~2) != OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE) &&
	    (ret != OPTIC_STATUS_OK)) {
		OPTIC_DEBUG_ERR("%s/optic_mpd_regulation_get()=%d",
				"bosa_singleloop_ctrl", ret);
		return;
	}
	if (update == true) {
		ret = optic_mpd_stable_get ( p_ctrl, OPTIC_MOD, average, &reset );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s/optic_mpd_stable_get()=%d",
					"bosa_singleloop_ctrl", ret);
			return;
		}
	}
	if ((update == true) && (reset == false)) {
		ret = optic_mpd_integration ( p_ctrl, OPTIC_MOD,
					      &learn[OPTIC_MOD] );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s/optic_mpd_integration()=%d",
					"bosa_singleloop_ctrl", ret);
			return;
		}
	}

	s_singleloop_last = p_ctrl->calibrate.temperature_int;
}

/*@*
	Dual-loop servo.

	#FAITHFUL-PORT 7.5.1 `bosa_dualloop_ctrl` @0xfe58 (712 B).  The PRELUDE is here (@0xfe84-0xfeec);
	the body is `dualloop()` below, which GCC folds back into this symbol (its only caller).
	#FAITHFUL-999zzzzzzzzzzi1 (W380 B4/C4): the body now matches the oracle's in BOTH directions, so the
	"RESIDUAL (W67 6.4)" this comment used to carry is closed:
	  @0xfe84  ctrl+0x918 latch (our loop_restart) -> arm .bss+0x97c (our s_dualloop_restart), clear it,
	           RETURN.  optic_ctrl_reset reaches exactly this arm (it sets the latch and calls us), so a
	           reset PRIMES the servo and does not run it.
	  @0xfec4  ctrl+0x8f4 bit 22 (our state.interrupts.tx_p0_interburst_alarm: the P0 interburst / rogue-ONT
	           TX-disabled level mirror, written only by optic_bosa_tx_isr @0x13a20) -> RETURN.  Tested
	           ONCE, here, before the hysteresis; the second test the body used to repeat is gone.
	  @0xfed4  ctrl+0x67c (our RSSI_autolevel) -> anon@0xfdc8, which IS optic_bosa_powerlevel_hysteresis
	           (same lo/hi/value fields 0x680/0x684/0x584, same in-band early return).
	  then dualloop(): restart block, drift arm, temperature_ext gate, biaslowsat, channel loop.
*/
/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C4b): noipa -- one body, as the oracle's @0xfe58; see the generator note. */
__attribute__((noipa))
void bosa_dualloop_ctrl ( struct optic_control *p_ctrl )
{
	if (p_ctrl->loop_restart) {
		s_dualloop_restart = 1;
		p_ctrl->loop_restart = 0;
		return;
	}
	if (p_ctrl->state.interrupts.tx_p0_interburst_alarm)
		return;
	if (p_ctrl->config.measurement.RSSI_autolevel)
		optic_bosa_powerlevel_hysteresis ( p_ctrl );

	dualloop ( p_ctrl );
}

/*@ __always_inline: the oracle has ONE 712-byte bosa_dualloop_ctrl body (@0xfe58). The first r535 build left
   this helper out of line (124 B + 644 B), which split every callee, the 0x10dc sentinel and the restart
   block out of the symbol gates 2ec/2hn and ko_audit key on. */
static __always_inline void dualloop ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C4 D1): every per-call array is a ZEROED LOCAL, as the oracle's frame is
	   (@0xfe8c-0xfeac clear sp+0x10..0x2a on entry).  `average' used to be a function static and
	   `first_entry' a second restart flag; both are gone -- the restart state is s_dualloop_restart. */
	bool update[2] = { false, false };
	bool learn[2] = {false, false};
	bool reset[2] = { false, false };
	uint8_t i;
	enum optic_current_type type;
	uint16_t average[2] = {0, 0};
	/*@ #FAITHFUL-999zzzzfa (D3+D4) -- the drift gate's two locals, same shape and same
	   types as the ALREADY-PORTED one in bosa_singleloop_ctrl.  The old
	   `temp_thresh'/`temp_int'/`temp_int_old' trio is GONE: `temp_int_old' was a
	   FILE-STATIC where 7.5.1 keeps the reference in the STRUCT (ctrl+0x576), which is the
	   whole D3 defect -- see the arm below. */
	int32_t drift, thresh;

	/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C4 D1/D2): THE ORACLE'S RESTART BLOCK, on the tick that finds the word set
	   (@0xfee8 `lw .bss+0x97c', `beqz' -> 0xff40).  Ours used to spend an extra tick: the latch tick set
	   s_dualloop_restart, the next call only copied it into a second static (`first_entry', initialised
	   TRUE, so it also ran this block at insmod, where the oracle's .bss word is 0) and returned, and only
	   the third call re-transferred the DACs.  The 999zzzzfa note that stood in that arm still holds: the
	   oracle zeroes no temperature reference here -- its reference is ctrl+0x576, re-latched by
	   optic_mpd_ota_calibration (W79 SS3.2).  The GPONSW-663 bit-22 re-test is gone as well:
	   bosa_dualloop_ctrl tests it once, @0xfec4. */
	/** init Ibias/Imod with the first "regular" temperature */
	if (s_dualloop_restart != 0) {
		for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
			type = (enum optic_current_type) i;
			/* Abias/Amod <-> LUT
			(update -> Ibias/Imod) */
			ret = optic_mpd_biasmod_update ( p_ctrl, type );

			/*@ 🔴🔴 FORCE THE DAC TRANSFER, PER CHANNEL, RIGHT HERE.
			   #200, patch 999c. This call was ABSENT and it is the
			   reason the bias/mod servo never started.

			   THE MECHANISM, end to end:
			     1. optic_mpd_biasmod_update() -> optic_mpd_bias_set()
			        WRITES the INIT_BIAS field (PMA dual_loop_bias_init,
			        mask 0x7FF at offset 0).
			     2. THE HARDWARE ONLY CONSUMES THAT VALUE ON A DAC-TRANSFER
			        TRIGGER, which is a deliberate 0->1 EDGE on CONTROL_TYPE
			        emitted by optic_ll_mpd_force_dac_transfer().
			     3. optic_ll_mpd_bias_check() reports update==true IFF the
			        INIT field has gone back to ZERO, i.e. iff the transfer
			        happened. Oracle @0x16c9c, verified:
			          lw $3,0x194($3) ; andi $3,$3,0x7ff
			          sltiu $3,$3,0x1 ; sw $3,0x0($4)   <- delay slot
			        i.e. *update = (field == 0). OUR POLARITY ALREADY
			        MATCHED; the missing piece was never the check.
			     4. So with no force: the field keeps the value we just
			        wrote, both checks return false, `first_entry` NEVER
			        clears, and dualloop returns every tick WITHOUT
			        reaching its regulation loop below.

			   ⭐ IT IS SELF-SUSTAINING, which is why it looked like a
			     dead servo rather than a stall: each tick rewrites the
			     same LUT value, so the field is non-zero again and the
			     next check fails identically. bias/mod are therefore
			     programmed ONCE from the LUT and never regulated -
			     exactly the measured symptom (2263/7137 byte-identical
			     across a 25 K spread, r150-r154).

			   ORACLE EVIDENCE (bosa_dualloop_ctrl @0xfe58, the oracle's
			   counterpart of this function - ours runs inline in
			   optic_thread_measure, theirs is dispatched from
			   optic_thread_worker on event id 3):
			     0xfef4 optic_mpd_biasmod_update(ctrl, 0)
			     0xfefc optic_ll_mpd_force_dac_transfer(0)   <- a0=0 in DELAY
			     0xff08 optic_mpd_biasmod_update(ctrl, 1)
			     0xff10 optic_ll_mpd_force_dac_transfer(1)   <- a0=1 in DELAY
			     0xff18 optic_ll_mpd_bias_check(&L20)
			     0xff20 optic_ll_mpd_mod_check (&L24)
			   INTERLEAVED PER CHANNEL - update(0),force(0),update(1),
			   force(1) - which is what putting the call INSIDE this loop
			   reproduces, since OPTIC_BIAS==0 and OPTIC_MOD==1 and the
			   channel argument is 0=bias / non-0=mod. Appending both
			   forces after the loop would NOT be faithful.

			   ⚠ THE CALLER COUNTS ARE THE PROOF, and they were measured
			     on both sides rather than assumed:
			       oracle: bosa_dualloop_ctrl 2x [jal] + bosa_singleloop_ctrl
			               1x [jal]  (./re_callees.py --callers)
			       ours:   ZERO call sites. The only relocation naming it
			               was an R_MIPS_32 in __ksymtab - i.e. the symbol
			               was EXPORTED and never called.
			     🔴 A raw `readelf -rW | grep -c` returns 1 for it and 2 for
			       bias_check, and reading those as call counts is wrong:
			       one of each is the ksymtab entry. Only R_MIPS_26 in an
			       executable section is a call. Gate 2du filters on that.

			   ⚠ THE RETURN IS DISCARDED ON PURPOSE. The oracle checks
			     nothing between the force and the next call, and our own
			     ORACLE_FAITHFUL implementation is documented as always
			     returning 0 (`move $2,$zero` on both arms). Adding an
			     error check here would be a divergence, not a hardening.

			   ✅ THE THREE ITEMS ONCE FILED HERE AS "NOT FIXED" ARE CLOSED:
			     (a) bosa_singleloop_ctrl carries its own re-transfer
			         (W67 F6, @0x10220-0x10248);
			     (b) `++cnt_first_entry > 1' was removed by e3 (D8, below);
			     (c) the ctrl+0x918 latch and the bit-22 return live in
			         bosa_dualloop_ctrl, and this block runs on the oracle's
			         own .bss+0x97c word (#FAITHFUL-999zzzzzzzzzzi1). */
			(void) optic_ll_mpd_force_dac_transfer ( i );
		}

		/* bias/mod is set after few time: this loop is for avoiding
		   "reset" bias/mod */
		ret = optic_ll_mpd_bias_check ( &update[OPTIC_BIAS] );
		ret = optic_ll_mpd_mod_check ( &update[OPTIC_MOD] );

		/*@ #FAITHFUL-e3 (D8): the `++cnt_first_entry > 1' third term is GONE.  The
		   oracle's restart block clears .bss+0x97c as soon as BOTH checks pass
		   (`beqz` @0xff2c on L20, `beqz` @0xff34 on L24, then `sw $zero,0x97c'
		   @0xff3c — no counter anywhere in the 178-instruction span).  Ours cost one
		   extra 60 ms tick before the servo could start regulating.  It was filed
		   twice as "must not ride along with the force_dac_transfer fix" so that boot
		   stayed attributable to one change; that reason has expired. */
		if ((update[OPTIC_BIAS] == true) &&
		    (update[OPTIC_MOD] == true)) {
			s_dualloop_restart = 0;	/*@ @0xff3c, only once BOTH transfers verified */
		} else {
			return;
		}
	}

	/*@ #FAITHFUL-999zzzzfa (D3+D4) -- THE DRIFT TRIGGER AND ITS ARM, REPLACED AS ONE PIECE.
	   Decode: port_scoping/a4_specs/W79_BOSA_DUALLOOP_BODY.md SS3 (the arm, both directions,
	   confirmed instruction-for-instruction) and SS10 (the C reconstruction).

	   WHAT WAS WRONG, and it was wrong on BOTH halves of the same conditional:
	     TRIGGER: ours compared `temp_int' against a FILE-STATIC `temp_int_old' and ORed in
	              `dualloop_control == 0'.  The oracle compares ctrl+0x574 against the STRUCT
	              MEMBER ctrl+0x576 and has NO second term.
	     ARM:     ours used the drift to ENTER a block (P0/P1 toggle + our 4.5.0 two-call
	              decomposition) and fell out; the oracle uses it to LEAVE -- the whole taken
	              side is THREE INSTRUCTIONS: `jal optic_mpd_ota_calibration' and `j' to the
	              epilogue (0xff68..0xff74).  It does NOT read ctrl+0x578, NOT call
	              biaslowsat_update, NOT enter the loop, and takes NO lock.  The two sides never
	              rejoin.
	   Half-applying those two is what CLAUDE.md calls the r194->r198 shape: a servo driven by a
	   trigger whose halves disagree.  That is why they land together.

	   ⭐ THE GATE IS COPIED FROM OUR OWN bosa_singleloop_ctrl, NOT RE-DERIVED.  W78 SS16.5 proves
	   the predicate is byte-for-byte identical in the two servos (differing only in register
	   allocation), and e2 already ported it there.  The oracle loads the threshold with `lbu'
	   (u8 at ctrl+0x5d2); our config.temperature_thres_mpdcorr is now a `uint8_t' too
	   (999zzzzzzzzzzg5, #378), so the `& 0xFF' that used to compensate here has been removed.
	   ⚠ The 820/830 defect class (narrowing a member silently moves every following field) is
	   still real — it is why W308 §2 pinned the six neighbours with struct_offset.py --expect
	   before and after, and why gate 2gi pins them permanently.  It is not a reason to leave a
	   member wider than the binary it is being ported from.
	   ⛔ WHAT IS **NOT** COPIED FROM singleloop IS ITS OTHER ARM.  W78 SS16.5 warns that the two
	   servos share the gate and DIFFER in the non-drift path -- singleloop does
	   `biasmod_update(BIAS)' then the temp_ext check, dualloop does the temp_ext check then
	   `biaslowsat_update'.  That is exactly where a copy-paste port goes wrong, so only the
	   predicate was taken.

	   FIELD IDENTITY, established by READER/WRITER SET rather than by offset (our optic_control
	   is not a uniform shift of the oracle's, so an absolute offset proves nothing):
	     ctrl+0x5d2 <-> config.temperature_thres_mpdcorr : both written by goi_cfg_set, both read
	                    by goi_cfg_get and by BOTH servo workers.  Identical sets.
	     ctrl+0x574 <-> calibrate.temperature_int      (ours optic_control+0x55c in r534 DWARF)
	     ctrl+0x576 <-> calibrate.temperature_int_ota  (ours +0x55e; the old "+0x1e4 delta" is
	                    stale -- #FAITHFUL-999zzzzzzzzzzh9 re-measured it, and it was never the proof anyway)

	   🔴 THE GATE SELF-CLEARS THROUGH THE CALLEE, AND THAT IS LOAD-BEARING.  ctrl+0x576's only
	   non-zero writer in the whole module is optic_mpd_ota_calibration+0xb4/+0xbc
	   (`lhu 0x574' -> `sh 0x576').  Ours does it as
	   `cal->temperature_int_ota = cal->temperature_int' and gate 2dy guards it.  Drop or reorder
	   that write and this one-shot becomes a LEVEL trigger: calibration every tick and the servo
	   loop below never runs again -- no crash, just a dead servo (W79 SS3.2).

	   ⚠ `dualloop_control' AND THE P0/P1 TOGGLE ARE GONE, and nothing consumed them.  A
	   whole-tree grep finds the field used ONLY here (four sites, all inside the block this patch
	   replaces) plus one initialiser and its declaration.  In particular cal_mpd_level_find does
	   NOT read it -- the ledger's "the handshake cal_mpd_level_find uses" was stale, and 999zzzzf6
	   gave that function the oracle's own DIRECT call to the calibration, which is what the
	   toggle had been standing in for.  The member and its initialiser are left in place: removing
	   a struct member shifts every following field for no behavioural gain.

	   ⬜ TWO RESIDUALS FROM W79 SS12, recorded because they belong with this code and neither
	   blocks it: (2) optic_thread_worker's outer `$2 == 3' gate is UNTRACED, so which FSM state
	   actually runs this worker is not established; (8) the "self-clearing" conclusion above rests
	   on a single delay slot (0x139ac). */
	drift  = (int32_t) p_ctrl->calibrate.temperature_int
		 - (int32_t) p_ctrl->calibrate.temperature_int_ota;
	if (drift < 0)
		drift = -drift;
	thresh = (int32_t) (p_ctrl->config.temperature_thres_mpdcorr
			    << OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
	/*@ #FAITHFUL-FIX(mpd corr threshold 0): same predicate fix as bosa_singleloop_ctrl — see there. */
	if ((drift >= thresh) && (drift != 0)) {
		(void) optic_mpd_ota_calibration ( p_ctrl );
		return;				/* AND NOTHING ELSE -- never fall through */
	}

	if (p_ctrl->calibrate.temperature_ext == 0)
		return;

	/*@ #FAITHFUL-e3 (D2) — THE PLACEMENT WAS WRONG, NOT THE CALL.  999k had already
	   replaced the 4.5.0 `optic_mpd_biaslowsat_set(p_ctrl, 0)' with the oracle's
	   `optic_mpd_biaslowsat_update(p_ctrl)'; what remained was that ours ran it INSIDE
	   the temperature-drift arm, so it only ever fired on a temperature step, and only
	   LOGGED a failure.  The oracle runs it on the NON-drift path, after the
	   `u16_578 == 0' gate and immediately before the channel loop (@0xff88, a0 in the
	   DELAY slot @0xff8c), and a non-zero return ABORTS THE WHOLE TICK — both channels,
	   before any regulation.  The message is the oracle's own `.rodata':
	   "%s/optic_mpd_biaslowsat_update()=%d".
	   ⚠ Running it every tick rather than per temperature step is the oracle's
	     behaviour and is self-limiting: the function owns a .bss temperature cache and
	     returns early when the row has not changed.
	   #FAITHFUL-999zzzzzzzzzzi1 (W380 C4 D3): the `is_falcon_chip_a2x()' guard that wrapped this call is
	     GONE.  The oracle's 712-byte span has no chip test (no chip_version relocation anywhere in it);
	     the old note kept the guard so as not to "newly ENABLE" saturation programming on parts where
	     it was false -- i.e. A1x, which this port does not run on: on this A2x-only hardware the guard
	     was always true (W329), so nothing changes here. */
	ret = optic_mpd_biaslowsat_update ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("%s/optic_mpd_biaslowsat_update()=%d",
				"bosa_dualloop_ctrl", ret);
		return;
	}

	/** dual loop regulation - independent of external temperature */
	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		type = (enum optic_current_type) i;

		/* for Bias/Mod: read CID counters, read Abias/Amod -> average */
		/* note, optic_mpd_regulation_get can throw
			OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED */
		ret = optic_mpd_regulation_get ( p_ctrl, type,
						 &(update[i]),
						 &(average[i]) );
		/*@ #FAITHFUL-e3 — the oracle's acceptance test, not a sign test.  @0xfff0-0xfff8
		   it clears bit 1 (`and $2,$22' with $22 = ~2 preloaded @0xffc8) and compares
		   against 0x10d0 ($21 @0xffcc), so BOTH 0x10d0 AVERAGE_NOT_COMPLETE and 0x10d2
		   NOUPDATE_TIMEOUT are accepted as normal in-progress returns, 0 is accepted,
		   and EVERYTHING ELSE prints ERR and ABORTS THE WHOLE TICK — it does not skip a
		   channel.  ⚠ `ret < OPTIC_STATUS_OK' was wrong in BOTH directions: it silently
		   accepted 0x10d1 UPDATE_THRES_NOT_REACHED (which the oracle rejects, since
		   clearing bit 1 of 0x10d1 leaves 0x10d1) and it turned every negative into a
		   per-channel `continue' where the oracle stops. */
		if (((ret & ~2) != OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE) &&
		    (ret != OPTIC_STATUS_OK)) {
			OPTIC_DEBUG_ERR("%s/optic_mpd_regulation_get()=%d",
					"bosa_dualloop_ctrl", ret);
			return;
		}

		/** bias/mod average update */
		if (update[i] == true) {
			ret = optic_mpd_stable_get ( p_ctrl, type,
						     average[i],
						     &(reset[i]));
			/*@ #FAITHFUL-e3 — oracle @0x10308: a non-zero return prints ERR and
			   RETURNS; it does not continue to the next channel. */
			if (ret != OPTIC_STATUS_OK) {
				OPTIC_DEBUG_ERR("%s/optic_mpd_stable_get()=%d",
						"bosa_dualloop_ctrl", ret);
				return;
			}
		}

		/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C4 D4): THE 4.5.0 RESET ARM IS GONE.  What stood here re-ran
		   optic_mpd_biasmod_update and optic_mpd_cint_set(intcoeff_init) whenever the regulation
		   stalled (update == false with 0x10d2 NOUPDATE_TIMEOUT) or optic_mpd_stable_get asked for a
		   reset.  The oracle's loop body (@0xffd8-0x100ec) has no such arm: regulation_get, then
		   stable_get iff update == 1, then integration iff update && !stable, nothing else.  And
		   optic_mpd_cint_set @0xccf4 has ZERO references of ANY relocation type in 7.5.1 (the
		   integration path reaches the shared body @0xa7ac directly), so stock never resets the
		   integration coefficient from the servo.
		   ⚠ COUPLED with optic_mpd_regulation_get, rewritten in the same patch: its stall code is
		     now reachable as in stock, and keeping this arm would have fired it on every stall. */
		if ((update[i] == true) && (reset[i] == false)) {
			/*@ #FAITHFUL-W67 E4: this block WAS the body of the oracle's
			   optic_mpd_integration, inline.  Extracted so bosa_singleloop_ctrl can
			   reach it too — 7.5.1 calls the one function from both servos.
			   ⚠ #FAITHFUL-e3 — THE OUT-PARAM IS `&learn[0]' FOR BOTH CHANNELS, and
			     that is deliberate: `addiu $6,$sp,0x10' @0x100a0 is a CONSTANT while
			     the oracle advances its three OTHER per-channel pointers ($19 += 4,
			     $18 += 2, $20 += 4).  So channel 1 overwrites channel 0's slot and
			     the second element is never touched.  It is harmless on both sides
			     because NOTHING READS IT BACK — which is exactly why the 4.5.0
			     post-loop learning block that DID read it had to go (see the patch
			     header).  Indexing it per channel would be the unfaithful choice. */
			ret = optic_mpd_integration ( p_ctrl, type, &learn[OPTIC_BIAS] );
			/*@ oracle @0x100a4 `beq $2,$23' with $23 = 0x10dc: the LEARN_REPORTED
			   sentinel means "skip this channel", anything else non-zero prints ERR
			   and aborts the tick. ⛔ bosa_singleloop_ctrl does NOT have this
			   special case — do not "unify" the two. */
			if (ret == OPTIC_STATUS_MPD_LEARN_REPORTED)
				continue;
			if (ret != OPTIC_STATUS_OK) {
				OPTIC_DEBUG_ERR("%s/optic_mpd_integration()=%d",
						"bosa_dualloop_ctrl", ret);
				return;
			}
		}
	} /* end for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) */
	/*@ #FAITHFUL-e3 (D6) — THE 4.5.0 POST-LOOP "MPD LEARNING" PATH IS DELETED.  The
	   oracle has NOTHING after its channel loop: the back-edge `bne $17,$2,0xffd8' at
	   0x100e8 falls straight into the epilogue (0x100f0-0x1011c is register restore +
	   `jr $ra'), read instruction by instruction over the whole 0xfe58..0x10120 span.
	   What stood here was a `config.bosa.stablethreshold[]' gate, optic_calc_ith_se,
	   optic_calc_ibiasimod and an OPTIC_FIFO_TIMESTAMP post, all under
	   `#if (OPTIC_MPD_LEARNING == ACTIVE)' — which IS active, so it was compiled and
	   live, not dead code.
	   ⭐ THE DECIDING MEASUREMENT: `optic_calc_ith_se' is ORACLE-DEAD.  `readelf -rW'
	     over the WHOLE oracle names it in ZERO relocations of any type, and no `j'/`jal'
	     targets its 0x52c4..0x548c span (the six annotation hits are its own internal
	     branches).  Positive controls on the same two probes: optic_calc_ibiasimod 2,
	     optic_mpd_biasmod_learn 1, optic_mpd_integration 2.  So 7.5.1 COMPILES the
	     Ith/SE backcalculation and never runs it — and our tree's ONLY caller was this
	     block.  Deleting it leaves the function uncalled on our side too, exactly as in
	     stock.
	   ⭐ AND IT DELETES THE CONSUMER OF A PRODUCER WE KEEP, WHICH IS THE POINT: the
	     `learn[]' array is written by optic_mpd_integration and, in the oracle, NEVER
	     READ BACK.  Keeping a reader is what forced the unfaithful per-channel
	     `&learn[i]' above.  Producer and consumer are settled in one patch, in the
	     direction the oracle sets.
	   ⚠ optic_calc_ibiasimod keeps two other callers (drv_optic_common.c:207,
	     drv_optic_cal.c:424) and the oracle calls it from cal_laserref_table_set and
	     optic_table_completion, so nothing is orphaned there.  OPTIC_FIFO_TIMESTAMP is
	     still posted from drv_optic_cal.c:3047, which cites the oracle's own a2 = 5
	     call site, so the event survives too. */
	return;
}

#ifndef OPTIC_LIBRARY
int32_t optic_thread_worker ( IFXOS_ThreadParams_t *param )
{
	struct optic_control *p_ctrl = (struct optic_control *) param->nArg1;
	struct optic_device *p_dev;
	struct optic_fifo_data *p_src;
	uint32_t len = 0;

	while (p_ctrl->worker_run == true) {
		if (optic_signal_pending ( current ))
			break;
		/* wait for Activating */
		if (IFX_Var_Fifo_isEmpty (&p_ctrl->fifo_worker.data))
			if (IFXOS_EventWait (&p_ctrl->event_worker, 1000, NULL)
							!= IFX_SUCCESS) {
				continue;
			}
		len = 0;
		p_src = (struct optic_fifo_data *)
			IFX_Var_Fifo_peekElement ( &p_ctrl->fifo_worker.data,
						   &len );
		if (p_src == NULL)
			continue;

		if ((p_src->header.id == OPTIC_FIFO_EXIT) &&
		    (p_ctrl->worker_run == false))
		    	return 0;

		/*@ #FAITHFUL-FIX(calibration yield) — the kthread half (W424 §1.3).  optic_ll_mpd_duty_measure
		   yields, so while ANOTHER thread (the gtc_ds IRQ thread's power-level change, the OTA work item, an
		   ioctl, the measure thread) holds access.dac_lock for a calibration, this thread could otherwise run a
		   servo tick (bias/mod DAC writes, a forced DAC transfer) in the middle of the level search, an
		   interleaving stock (non-preemptive UP, no yield) never produces.  Take and drop the lock first:
		   uncontended it cannot sleep and nothing changes; contended it waits until the calibration ends,
		   which is where stock runs this element.  No dac_lock holder waits on this thread (W424 §1.3).
		   DEVIATIONS §C `calibration yield`. */
		if (IFXOS_MutexGet (&p_ctrl->access.dac_lock) == IFX_SUCCESS)
			IFXOS_MutexRelease (&p_ctrl->access.dac_lock);

		/*@ #FAITHFUL-W67 F6 — the oracle's fifo-id-3 arm reads ctrl+0x730 and runs ONE
		   of three servos; mode 0 (NOLOOP) runs none.
		   ⛔ IT MUST STAY ABOVE THE `p_dev_head == NULL' GATE below: the oracle's three
		      BOSA arms jump past both that check and the whole per-context fan-out.
		   🔴 #FAITHFUL-PORT(473 bosa no fan-out) — 999zzzzzzzzzzl1: and until this patch ours
		      did NOT skip the fan-out. Each servo call ends in `j 0x1d58' (@0x1b8c, @0x1b9c,
		      @0x1bac) and an unknown mode in `bne ...,0x1d54' (@0x1b74): both land on
		      optic_fifo_read, i.e. the element is CONSUMED here and never cloned to a handle.
		      Ours fell through to the fan-out, so every servo tick reached the event FIFO of
		      each handle with events on (stock2's omcid, sfp_i2c and optic all enable them).
		   ⚠ The oracle emits an if-chain testing 2, then 3, then 1.  A switch is the same
		     behaviour because the cases are disjoint — assert the property, not the
		     emission (METHOD 9).
		   ⚠ OPTIC_BOSA_COMBILOOP *IS* the oracle's "singleloop": same value 3, different
		     name.  The mapping belongs here and nowhere else; do NOT add a SINGLELOOP
		     enumerator, which would renumber nothing but would imply a fifth mode. */
		if (p_src->header.id == OPTIC_FIFO_BOSA_DUALLOOP) {
			switch (p_ctrl->config.bosa.loop_mode) {
			case OPTIC_BOSA_OPENLOOP:
				bosa_openloop_ctrl ( p_ctrl );
				break;
			case OPTIC_BOSA_DUALLOOP:
				bosa_dualloop_ctrl ( p_ctrl );
				break;
			case OPTIC_BOSA_COMBILOOP:
				bosa_singleloop_ctrl ( p_ctrl );
				break;
			default:
				break;		/* incl. OPTIC_BOSA_NOLOOP */
			}
			optic_fifo_read ( &p_ctrl->fifo_worker, NULL, &len );	/*@ @0x1d58 */
			continue;
		}
		/* special handling for OPTIC_FIFO_STATE_CHANGE: HotPlug/LED */
		if (p_src->header.id == OPTIC_FIFO_STATE_CHANGE) {
#ifdef OPTIC_STATE_HOTPLUG_EVENT
			optic_hotplug_state ( p_src->data.state );
#endif
			/* state machine */
			switch (p_src->data.state) {
			case OPTIC_STATE_CONFIG:
/** \todo cleanup start without tables */
#ifndef OPTIC_LIBRARY
				optic_state_set ( p_ctrl, OPTIC_STATE_TABLE_INIT );
				break;
			case OPTIC_STATE_TABLE_INIT:
				optic_table_completion ( p_ctrl );
#else
				optic_state_set ( p_ctrl,
						  OPTIC_STATE_TABLE_CALC);
#endif
				break;
			case OPTIC_STATE_TABLE_CALC:
				goi_init_ctrl ( p_ctrl );
				break;
			default:
				break;
			}
		}
		/* special handling for OPTIC_FIFO_TIMESTAMP: HotPlug/LED */
		if (p_src->header.id == OPTIC_FIFO_TIMESTAMP) {
			optic_hotplug_timestamp ( p_src->data.time );
		}

		if (p_ctrl->p_dev_head == NULL) {
			optic_fifo_read ( &p_ctrl->fifo_worker, NULL, &len );
			continue;
		}
		/*@ #FAITHFUL-PORT(473 worker gate) — 999zzzzzzzzzzl1, W543 Q18b (SB-2 settled 2026-09-27):
		   THE THREE ARMS BELOW (ids 7, 8, 4) RUN ONLY WITH A /dev/optic HANDLE OPEN, as in 7.5.1.
		   optic_thread_worker `lw $16,0x10($18)' @0x1c34 / `beqz $16,0x1d54' @0x1c38 precede
		   the compares @0x1c48 (7), @0x1c6c (8) and @0x1ca0 (4); every branch whose target lies
		   in 0x1c3c-0x1d08 starts inside that same block, and the arms above reach it only
		   through 0x1c34 (from 0x1b48, 0x1bd8, 0x1c20). With no handle open stock discards the
		   element at 0x1d54: a host TX_DISABLE edge is not acted on, TX_FAULT is not driven, no
		   alarm is bridged. They used to sit ABOVE the gate on the strength of a note (999zzzzd6)
		   saying the oracle's arms "jump past" the check; no such branch exists (W95 §4, W538).
		   Order 7 -> 8 -> 4, then the list lock and the fan-out, as the oracle's chain.

		   The TX_DISABLE arm: `bne $2,$3' against 7 @0x1c48 selects optic_event_tx_disable,
		   with the payload word as a1 (loaded UNALIGNED, `lwl/lwr` @0x1c50/0x1c5c). */
		if (p_src->header.id == OPTIC_FIFO_TX_DISABLE) {
			(void) optic_event_tx_disable ( p_ctrl,
							p_src->data.pin_level );
		}

		/*@ ⭐⭐ 999zzzzz3 (W95 §4.8) — THE TX_FAULT ACTUATOR. Until now BOTH PRODUCERS OF
		   id 8 EXISTED IN OUR TREE AND NOTHING CONSUMED THEM, so TX_FAULT was never once
		   asserted to the host. Oracle `optic_thread_worker` @0x1c6c:
		       1c74  lbu   $4, 0x778($18)     the "tx_fault" pin — an 8-BIT field
		       1c7c  beq   $4, $2, 0x1d08     $2 = 0xff -> unconfigured, do nothing
		       1c84  lwl/lwr $5, 0x8/0xb($17) data[0], unaligned 32-bit
		       1c8c  jal   optic_gpio_set
		       1c90  sltu  $5, $zero, $5      DELAY SLOT: a1 = (data[0] != 0) -> 0 or 1
		   ⚠ `ctrl+0x778' is `abi_string'-grade, not a name inference: TWO independent sites
		     pass the literal "tx_fault" to optic_gpio_init for this pin
		     (optic_pin_cfg_set @0x12e98 and bosa_tx_fault_pin_output @0xf378), resolved
		     through the R_MIPS_LO16 symbol index rather than a `strings' guess. Our
		     `tx_fault_pin' is that field; the sibling `ctrl+0x779' is "tx_disable".
		   🔴🔴 AND THE ONE THING A PORT GETS CATASTROPHICALLY WRONG HERE — `optic_gpio_set'
		     IS NOT A LEVEL WRITE. Its whole body (oracle @0x14d70, 32 B) tail-jumps:
		       value == 1 -> gpio_direction_input   (RELEASE to high-Z)
		       value != 1 -> gpio_direction_output(pin, 0)  (actively drive LOW)
		     That is the open-drain idiom: with the host's pull-up on TX_FAULT, releasing
		     ASSERTS the fault and driving low DE-ASSERTS it. Implementing this as
		     `gpio_set_value(pin, 1)' would drive push-pull and FIGHT THE HOST — different
		     hardware behaviour, not a style difference. ✅ Our optic_gpio_set already has
		     the oracle's semantics exactly (drv_optic_ll_gpio.c), so this arm just calls it. */
		if (p_src->header.id == OPTIC_FIFO_TX_FAULT) {
			if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED) {
				const uint32_t *w = (const uint32_t *) &(p_src->data);
				optic_gpio_set ( p_ctrl->tx_fault_pin,
						 (w[0] != 0) ? 1 : 0 );
			}
		}

		/*@ ⭐⭐ 999zzzzz3 (W95 §4.4) — THE ALARM -> TX_FAULT BRIDGE. id 4 does not touch the
		   GPIO itself; it INJECTS a fresh id-8 element carrying the constant 1, which a
		   LATER loop iteration consumes in the arm above. Oracle @0x1ca0:
		       1ca8  lbu   $3, 0x778($18)     same unconfigured-pin gate, same 0xff sentinel
		       1cb4  lwl/lwr $2, 0x8/0xb($17) data[0] = the ALARM CODE
		       1cbc  beq   $2, $3(=3),  0x1cec   code 3 -> INJECT
		       1cc4  beq   $2, $3(=7),  0x1cdc   code 7 -> test data[1] first
		       1ccc  bne   $2, $3(=1),  0x1d08   code != 1 -> nothing
		       1cdc  lwl/lwr $2, 0xc/0xf($17) data[1] = the SET/CLEAR flag (code 7 ONLY)
		       1ce4  beqz  $2, 0x1d08           clearing -> nothing
		       1cfc  addiu $6, $zero, 0x8       a2 = the NEW event id
		       1d04  addiu $7, $sp, 0x18        DELAY SLOT: payload = the CONSTANT 1
		   The injected payload is unconditionally 1 — `sp+0x18' is written once in the
		   prologue (@0x1ac4) and never again, verified by grepping the whole bounded dump
		   for `0x18($sp)': exactly one store.
		   🔴 #FAITHFUL-FIX(tx fault clear events) — 999zzzzzzzzzzl9999z3, user 2026-09-27, DEVIATIONS §C:
		     7.5.1's codes 1 and 3 never consult data[1], so the CLEAR events optic_alarm_state_reset
		     posts (val 0, @0x13464) re-assert TX_FAULT right after optic_bosa_tx_enable's deassert —
		     the host's first TX_DISABLE toggle after a rogue/intraburst alarm did not clear the latch.
		     Ours gives codes 1 and 3 code 7's test. Their raises carry val 1 (@0x13a04/@0x13a44), so
		     a real fault still asserts; one still present re-raises on the next TX interrupt.
		   ⚠ ONE DELIBERATE DEVIATION — the `len' guard. The oracle reads data[1]
		     unconditionally on code 7, which is safe for ITS producer (optic_alarm always
		     writes len 8, and so does ours). But W95 §5 shows `optic_cli_autogen_register'
		     can inject an arbitrary {id, len, data} triple from the CLI, so a SHORT id-4
		     element is reachable and an unguarded data[1] reads past the fifo element.
		     We require len >= 8 before touching data[1]. In-range behaviour is identical. */
		if (p_src->header.id == OPTIC_FIFO_ALARM) {
			if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED) {
				const uint32_t *w = (const uint32_t *) &(p_src->data);
				bool inject = false;

				if ((w[0] == 1) || (w[0] == 3) || (w[0] == 7))
					/*@ oracle: 1/3 @0x1cbc/@0x1ccc unconditional; 7 @0x1cdc-@0x1ce4 tests data[1].
					   #FAITHFUL-FIX(tx fault clear events): all three test it. */
					inject = (len >= 8) && (w[1] != 0);

				if (inject) {
					uint32_t msg = 1;	/*@ the constant at sp+0x18 */
					(void) optic_fifo_write (
						&(p_ctrl->event_worker),
						&(p_ctrl->fifo_worker),
						OPTIC_FIFO_TX_FAULT,
						(void *) &msg, sizeof(msg) );
				}
			}
		}

		if (IFXOS_MutexGet(&p_ctrl->list_lock) != IFX_SUCCESS)
			continue;

		p_dev = p_ctrl->p_dev_head;
		while (p_dev) {
			if ((p_dev->fifo_nfc.enable) && (optic_fifo_cloneentry
			    (&p_dev->fifo_nfc, p_src, len )
			     == OPTIC_STATUS_OK)) {
				IFXOS_DrvSelectQueueWakeUp(&p_dev->select_queue,
						IFXOS_DRV_SEL_WAKEUP_TYPE_RD);
			}
			p_dev = p_dev->p_next;
		}
		IFXOS_MutexRelease(&p_ctrl->list_lock);

		optic_fifo_read ( &p_ctrl->fifo_worker, NULL, &len );
	}
	return 0;
}
#endif

enum optic_errorcode optic_devicelist_add ( struct optic_control *p_ctrl,
                                            struct optic_device *p_dev )
{
	struct optic_device *p_old;

	if (IFXOS_MutexGet(&p_ctrl->list_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

   	if (p_ctrl->p_dev_head == NULL) {
		p_ctrl->p_dev_head = p_dev;
	} else {
		p_old = p_ctrl->p_dev_head;

		while (p_old->p_next != NULL) {
			p_old = p_old->p_next;
		}
		p_old->p_next = p_dev;
		p_dev->p_prev = p_old;
	}
	IFXOS_MutexRelease(&p_ctrl->list_lock);
	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_devicelist_delete ( struct optic_control *p_ctrl,
                                               struct optic_device *p_dev )
{
	if (IFXOS_MutexGet(&p_ctrl->list_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	if ((p_dev->p_prev != NULL) && (p_dev->p_next != NULL)) {
		p_dev->p_prev->p_next = p_dev->p_next;
		p_dev->p_next->p_prev = p_dev->p_prev;
	} else
	if ((p_dev->p_prev != NULL) && (p_dev->p_next == NULL)) {
		p_dev->p_prev->p_next = NULL;
	} else
	if ((p_dev->p_prev == NULL) && (p_dev->p_next != NULL)) {
		p_dev->p_next->p_prev = NULL;
		p_ctrl->p_dev_head = p_dev->p_next;
	} else {
		p_ctrl->p_dev_head = NULL;
	}

	IFXOS_MutexRelease(&p_ctrl->list_lock);
	return OPTIC_STATUS_OK;
}



enum optic_errorcode optic_device_open ( struct optic_control *p_ctrl,
                                         struct optic_device *p_dev )
{
	if (p_dev == NULL)
		return OPTIC_STATUS_ERR;

	memset(p_dev, 0x00, sizeof(struct optic_device));
#ifndef OPTIC_LIBRARY
	if (optic_fifo_init ( &p_dev->fifo_nfc, "device", OPTIC_FIFO_SIZE ) != OPTIC_STATUS_OK)
		return OPTIC_STATUS_ERR;

	IFXOS_DrvSelectQueueInit ( &p_dev->select_queue );

	p_dev->p_ctrl = p_ctrl;

	if (optic_devicelist_add ( p_ctrl, p_dev ) != OPTIC_STATUS_OK)
		return OPTIC_STATUS_ERR;
#else
	p_dev->p_ctrl = p_ctrl;
	p_ctrl->p_dev_head = p_dev;
#endif
	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_device_close ( struct optic_device *p_dev )
{
	if (p_dev == NULL)
		return OPTIC_STATUS_ERR;
#ifndef OPTIC_LIBRARY
	optic_fifo_delete ( &p_dev->fifo_nfc );
	IFXOS_MemFree ( p_dev );
#endif
	return OPTIC_STATUS_OK;
}

#ifdef INCLUDE_DEBUG_SUPPORT
enum optic_errorcode optic_debuglevel_set ( struct optic_device *p_dev,
                                            const struct optic_debuglevel
                                            *param )
{
	(void) p_dev;

	optic_debug_level = param->level;

	/*@ #FAITHFUL-PORT 7.5.1 optic_debuglevel_set @0x5f0 (84 B; ours was 20 B).  After the store
	   the oracle emits ONE ANNOUNCEMENT PER LEVEL, so whichever levels the new setting makes
	   visible say so on the console — a self-describing verb, and the only observable this
	   ioctl has besides the store itself.
	   The three strings are the oracle's own, resolved BY RELOCATION SYMBOL INDEX and then by
	   the symbol's st_value ($LC5 @0x34, $LC6 @0x50, $LC7 @0x6c in .rodata.str1.4) — NOT by
	   grepping for a `$LC' name, which repeats once per translation unit and had already given
	   a wrong answer (all three resolved to '7.5.1' when read as section addends, because the
	   addends are 0 and the target is carried by the local label SYMBOL).
	   ⚠ ORDER IS ERR, WRN, MSG — levels 2, 1, 0 (`$4` = 2 @0x600, 1 @0x618, 0 @0x628).  The
	     store itself sits in the FIRST print's delay slot @0x610, so it lands before any of
	     them; assigning after the prints would announce the OLD level's visibility. */
	OPTIC_DEBUG_ERR("OPTIC_DEBUG_ERR now visible");
	OPTIC_DEBUG_WRN("OPTIC_DEBUG_WRN now visible");
	OPTIC_DEBUG_MSG("OPTIC_DEBUG_MSG now visible");

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_debuglevel_get ( struct optic_device *p_dev,
                                            struct optic_debuglevel *param )
{
	(void) p_dev;

	param->level = optic_debug_level;

	return OPTIC_STATUS_OK;
}
#endif

/*@* The chip-variant names, verbatim from the oracle's own `.rodata`.

    #FAITHFUL-PORT 7.5.1 keeps a 7-entry pointer table at `.rodata+0x200` (seven `R_MIPS_32`
    relocations into `.rodata.str1.4`), indexed by a small part-type code and used by
    `optic_version_get` @0x1e0 to fill the second string.  The strings below were extracted from
    the oracle binary by reading those seven addends, NOT typed from a datasheet:
      0x0c58 0x0c60 0x0c7c 0x0c98 0x0cb4 0x0cd0 0x0cec.
    ⚠ The index is a PART TYPE (D / V / M / S / D2 / SR), NOT a silicon stepping.  Our
    `enum optic_chip` is the stepping axis (0xA11/0xA12/0xA21/...), so it cannot select a row
    here — that mismatch is why the field is not yet populated for real. */
/*@ #FAITHFUL-999zzzzzzzzzzd4 no longer file-static: optic_proc_version_get needs the same
   table for the oracle's third /proc line. Declared in drv_optic_common.h. */
const char * const optic_chip_name[7] = {
	"UNKNOWN",
	"PEB/PEF 98010, FALC ON-D",
	"PEB/PEF 98020, FALC ON-V",
	"PEB/PEF 98030, FALC ON-M",
	"PEB/PEF 98035, FALC ON-S",
	"PEB/PEF 98011, FALC ON-D2",
	"PEB/PEF 98036, FALC ON-SR",
};

/*@*
	Report the driver version and the chip-variant name.

	#FAITHFUL-PORT 7.5.1 `optic_version_get` @0x1e0 (152 B): `strlen($LC1)` then
	`memcpy(out, $LC1, len + 1)` for the version at offset 0, then — guarded on a non-NULL
	`out` — a part-type decode and a 0x50-BOUNDED byte copy of the selected name into
	`out + 0x50`.  Ours was 48 B and wrote only the first string, which is what made the
	table's `size_out` 80 instead of 160.

	⬜ THE PART-TYPE INPUT IS THE ONE THING WE CANNOT READ YET, and it is stated rather than
	faked.  The oracle decodes it from the FUSE words: `ltq_sysctl_fuse_get(0, &w0)` and
	`ltq_sysctl_fuse_get(2, &w2)` @0x138/@0x144, then `w2 >> 29` and a range test on
	`w0 & 0x3c000000` (bits 29..26).  **We have no fuse accessor at all** —
	`ltq_sysctl_fuse_get` resolves in ZERO symbols of our module, and our
	`optic_ll_fuse_format_get()` reads STATUS.analog[31:29], a REGISTER, not fuse word 0.  Our
	`optic_ll_status_chip_get()` returns the silicon STEPPING (0xA11..0xA23), a different axis
	that cannot index this table.
	⇒ Until a fuse-word accessor exists, index 0 is reported.  **That is still strictly better
	than the previous behaviour**: the wire SIZE is now stock's 160, so stock userland's second
	80 bytes are a defined "UNKNOWN" instead of whatever was on its stack.  A short write leaves
	uninitialised caller memory; this does not.
	⚠ Do NOT hardcode index 4 to make it read "FALC ON-S" because that is what this board is.
	The oracle DECODES it, and a constant would be right on one board and silently wrong on
	every other — the same class as a bench value baked into a driver.
*/
enum optic_errorcode optic_version_get ( struct optic_device *p_dev,
                                         struct optic_versionstring *param )
{
	const char *name;
	unsigned int i;

	(void) p_dev;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (memcpy((char *)param->version, OPTIC_VER_STR,
	    strlen(OPTIC_VER_STR) +1) == NULL)
		return OPTIC_STATUS_ERR;

	/*@ oracle @0x218-0x230: the part-type selector (anon@0x12c) indexes the name table
	   (999zzzzzzzzzzl94; it was the constant row 0, "UNKNOWN").
	   oracle @0x234-0x254: a byte copy bounded at 0x50, stopping at the NUL */
	name = optic_chip_name[optic_ll_status_part_type_get()];
	for (i = 0; i < sizeof(param->chip); i++) {
		param->chip[i] = name[i];
		if (name[i] == '\0')
			break;
	}
	/*@ 999zzzzzzzzzzl995, W599 §0x1e0: no forced NUL at chip[79] (out+0x9f) — 7.5.1 stores only
	   the bytes its bounded copy moves (@0x23c-0x254); every table name is <= 25 characters, so
	   the copy always carries its own NUL. */

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzzzzzzzh3 (W330 O2-§16): ORACLE optic_reset @0x644 (104 B, .rodata ioctl table slot 5 =
   FIO_OPTIC_RESET _IO(0xc8,5)) IS A PLL RELOCK THAT ALWAYS RETURNS 0:
     0x650  jal optic_ll_pll_calibrate          (void; DS `lw $16,0x1460($4)` = p_dev->p_ctrl)
     0x65c  beq $2,0x106a -> 0x674             rc == OPTIC_STATUS_PLL_LOCKED (4202) -> no print
     0x66c  jal optic_debug_print              level 2, $LC8 " PLL not locked, error code = %d"
     0x674  jal optic_ll_pll_start             DS `lw $4,0x5fc($16)` = config.mode
     0x67c  beqz $2 -> 0x69c                   rc 0 -> no print
     0x690  jal optic_debug_print              level 2, $LC9 "optic_ll_pll_start: %d"
     0x6a0  move $2,$zero                      return OPTIC_STATUS_OK, unconditionally
   Ours tail-called optic_ctrl_reset(p_ctrl, false): a FULL controller teardown and re-init --
   optic_state_set(6), GPIOs freed, optic IRQs disabled, FCSI re-inited twice (~22 ms), DCDC APD
   turned off, ~76 fields cleared -- and it returned that chain's arbitrary error code. So `optic
   opticr` or any userland FIO_OPTIC_RESET (a diagnostic, a fibre-day probe, an omcid/ocal recovery
   path) knocked our laser out of RUN where stock's call is near-inert. optic_reconfig is NOT
   touched: the oracle's @0x2134 is the same 16-byte tail-call to optic_ctrl_reset that ours is.
   ⚠ Use the symbolic field: our config.mode is at ctrl+0x608, not the oracle's 0x5fc. */
enum optic_errorcode optic_reset ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;

	ret = optic_ll_pll_calibrate ();
	if (ret != OPTIC_STATUS_PLL_LOCKED)
		OPTIC_DEBUG_ERR(" PLL not locked, error code = %d", ret);

	ret = optic_ll_pll_start ( p_ctrl->config.mode );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("optic_ll_pll_start: %d", ret);

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_reconfig ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	/*OPTIC_DEBUG_ERR("optic_reconfig calls optic_ctrl_reset !");*/

	/*@ oracle @0x2134: optic_ctrl_reset(ctrl, 1, config.mode) — 999zzzzzzzzzzl993 */
	ret = optic_ctrl_reset ( p_ctrl, true, p_ctrl->config.mode );

	return ret;
}

/**
   Write to hardware register.

   \param p_dev     device structure
   \param param_in  register structure

   \return
   OPTIC_STATUS_OK    Success
   OPTIC_STATUS_ERR   in case of error
*/
enum optic_errorcode optic_register_set ( struct optic_device *p_dev,
                                          const struct optic_reg_set
                                          *param_in )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	(void) p_dev;

	ret = optic_register_write ( param_in->form,
				     (uint32_t *) param_in->address,
				     param_in->value );
	return ret;
}

/**
   Read hardware register.

   \param p_dev     device structure
   \param param_in  register structure
   \param param_out register structure

   \return
   OPTIC_STATUS_OK    Success
   OPTIC_STATUS_ERR   in case of error
*/
enum optic_errorcode optic_register_get ( struct optic_device *p_dev,
                                          const struct optic_reg_get_in
                                          *param_in,
                                          struct optic_reg_get_out *param_out)
{
	(void) p_dev;

	param_out->form = param_in->form;
	param_out->value = optic_register_read ( param_in->form,
				    (uint32_t*)param_in->address);
	return OPTIC_STATUS_OK;
}

#ifdef INCLUDE_CLI_SUPPORT
enum optic_errorcode optic_cli ( struct optic_device *p_dev,
                                 char *param )
{
	return optic_cli_command_execute ( p_dev, param, OPTIC_IO_BUF_SIZE );
}
#endif


enum optic_errorcode optic_state_set ( struct optic_control *p_ctrl,
                                       const enum optic_statetype state )
{
	uint8_t i;

	/*@ #FAITHFUL-620: the 4.5.0 PLL_ERROR latch is NOT in 7.5.1 -- REMOVED.
	   Oracle optic_state_set @0x16b0 (size 0x2d4) was read end to end: its body is a
	   10-entry jump table at .rodata+0xa8 plus the per-state gates, and the COMPLETE
	   reloc set inside 0x16b0..0x1983 is 9 named callees + $LC16/17/18 + .rodata +
	   .text locals. There is no PLL field read, no *pll* reloc, no mutex, and no
	   range error (state >= 10 simply commits). A latch that refuses every transition
	   except ->INIT is exactly the kind of extra gate that can wedge the machine, so
	   keeping it while fixing the config gate would risk trading one stall for another.
	   See port_scoping/OPTIC_STATE_MACHINE_ORACLE_SPEC.md §3. */

	/* state change allowed? */
	switch (state) {
	case OPTIC_STATE_CONFIG:
		for (i=0; i<OPTIC_CONFIGTYPE_MAX; i++)
			if (p_ctrl->state.config_read[i] == false)
				return OPTIC_STATUS_NO_STATECHANGE;
		break;
	case OPTIC_STATE_TABLE_INIT:
		/*@ #FAITHFUL-999zzzzzzzzzzh1 (W329 O1-§14): ORACLE optic_state_set @0x175c-0x178c skips the table_read[VAPD]
		   requirement when config.dcdc_apd.enable == 0 (the APD converter disabled means no VAPD
		   table is ever pushed -- our own cal_vapd_table_set refuses with +4505 in that case). Ours
		   demanded it unconditionally, so such a configuration parked the FSM at CONFIG forever and
		   goi_init_ctrl then rejected with -0xfa2. This unit runs with APD enabled and all five
		   tables loaded (stock and clone goiesg both read table_read = 1 1 1 1 1), so the arm is
		   not exercised here; it is the oracle's gate nonetheless. */
		for (i=OPTIC_TABLETYPE_INTERN_MIN;
		     i<=OPTIC_TABLETYPE_INTERN_MAX; i++) {
			if (i == OPTIC_TABLETYPE_IBIASIMOD)
				continue;
			if ((i == OPTIC_TABLETYPE_VAPD) &&
			    (p_ctrl->config.dcdc_apd.enable == 0))
				continue;
			if (p_ctrl->state.table_read[i -
			    OPTIC_TABLETYPE_INTERN_MIN] == false)
				return OPTIC_STATUS_NO_STATECHANGE;
		}
		break;
	case OPTIC_STATE_TABLE_CALC:
		/*@ #FAITHFUL-620: this indexed config_read[] with a TABLETYPE constant --
		   OPTIC_TABLETYPE_IBIASIMOD (=1) -- which is a different enum entirely, so it
		   was really testing config_read[1] = the RANGE slot, by coincidence of
		   numbering. The oracle's gate for this transition is config_read[2] = FCSI:
		       @0x17a8  lw $2, 0x7d8($4)      ; config_read[2]
		       @0x17ac  beqz $2, commit / else return +0xfa5
		   (0x7d8 = config_read base 0x7d0 + 2*4, and slot 2's exclusive owner is
		   fcsi_cfg_set @0x84d4 `sw $2,0x7d8($16)` @0x8534.)
		   Semantically corroborated: oracle optic_init_mpdcf @0x2270/@0x2280 reads
		   BOTH 0x7d8 (FCSI) and 0x7e0 (MPD), i.e. the table-calc path genuinely needs
		   the FCSI register config, not a table flag.
		   See port_scoping/OPTIC_STATE_MACHINE_ORACLE_SPEC.md §3. */
		if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_FCSI] == false)
			return OPTIC_STATUS_NO_STATECHANGE;
		break;
	case OPTIC_STATE_MODECHANGE:
		if ((p_ctrl->state.current_state != OPTIC_STATE_NOMODE) &&
		    (p_ctrl->state.current_state != OPTIC_STATE_RESET) &&
		    (p_ctrl->state.current_state != OPTIC_STATE_CALIBRATE) &&
		    (p_ctrl->state.current_state != OPTIC_STATE_RUN))
			return OPTIC_STATUS_NO_STATECHANGE;
		break;
	case OPTIC_STATE_RESET:
		/*@ #FAITHFUL (W45): 7.5.1 optic_state_set's state-6 arm @0x18cc/0x18d0. It is the
		   only a1 == 6 site among all 21 state_set calls and it is unconditional. */
		p_ctrl->calibrate.measurement.mode = OPTIC_MEASUREMODE_NONE;
		break;
	case OPTIC_STATE_CALIBRATE:
		/* initialize the measurement */
		p_ctrl->calibrate.measurement.mode = OPTIC_MEASUREMODE_INIT;
		break;
	case OPTIC_STATE_RUN: {
		/*@ 999zzzzn state_run_mpd_guard — THE STATE-9 ARM WAS MISSING ENTIRELY. It is the
		   largest block in the oracle's optic_state_set and the only one we had no case for.
		   Its absence meant we entered RUN without ever checking that the MPD is producing
		   anything, and without resetting the alarm state on the way in.
		   ⭐⭐ THE ORACLE'S OWN STRING IS THE PROOF OF THE DECODE. $LC16, recovered verbatim
		   from the oracle's .rodata, reads:
		       \"bias/mod=0 -> call 2nd goi_init() before switching into RUN mode\"
		   which describes this arm exactly, and is reproduced below so a later audit does not
		   read its absence as a defect.
		   ORACLE optic_state_set state-9 block @0x17f8..0x18b8, every line DATA:
		     17f8  lw   $3, 0x78c($4)          ; current_state
		     1800  bne  $3, 8, 0x18b0          ; cur != CALIBRATE -> straight to alarm reset
		     1808  lbu  $4, 0x779($4)          ; tx_disable_pin  (ctx_access: written only by
		                                       ;   optic_pin_cfg_set; read here + 5 others)
		     180c  bne  $4, 0xff, 0x1824       ; pin used -> read it; else switch unconditionally
		     1814  jal  optic_ll_fcsi_predriver_switch   ; a0 = 1 (OPTIC_ENABLE)
		     1824  jal  optic_gpio_get         ; a0 = the pin
		     182c  beqz $2, 0x1814             ; pin LOW -> predriver on; pin HIGH -> skip
		     1838  addiu $17, $zero, 0x3       ; THREE rounds
		     1844  jal  optic_mpd_bias_get     ; a1 = &bias   (sp+0x38)
		     184c  bnez $2, ...                ; any error -> return it
		     1854  jal  optic_mpd_mod_get      ; a1 = &mod    (sp+0x36)
		     1868  bnez (bias) -> 0x18b0       ; either non-zero -> done, go to alarm reset
		     1870  bnez (mod)  -> 0x18b0
		     1878  jal  optic_debug_print      ; a0 = 2 = OPTIC_DBG_ERR, a1 = $LC16
		     1880  jal  goi_init_ctrl          ; a0 = ctrl -- the '2nd goi_init'
		     18a0  bnez $17, 0x1840            ; loop while rounds remain
		     18a4  addiu $2, $zero, 0xfa5      ; exhausted -> return +4005, NO alarm reset
		     18b0  jal  optic_alarm_state_reset; every OTHER path, then commit
		   ⚠ THE ORACLE RE-TESTS bias/mod AFTER goi_init_ctrl (@0x1888/0x1894) AND THAT TEST
		   CANNOT FIRE, so it is deliberately not reproduced. It re-loads the same two STACK
		   slots that were just tested and found zero, and goi_init_ctrl receives only
		   `$4 = $16` (ctrl) -- never their addresses (verified at 0x1880/0x1884). GCC reloads
		   conservatively because the addresses escaped to optic_mpd_bias_get/_mod_get earlier;
		   it is a compiler artefact, not a semantic re-check. Asserting the PROPERTY, not the
		   emission (METHOD 9). The NEXT round re-reads through the getters, which is the real
		   re-check and is preserved.
		   ⚠ WHY THIS IS INERT ON HEALTHY HARDWARE, which is what makes it safe to add: the
		   retry fires only when BOTH bias and modulation read zero. Stock reports
		   bias_current 2263 and our own images report the same quantised ladder, so on a
		   working optic the loop breaks on its first iteration and the only new behaviour is
		   the alarm-state reset. It is a GUARD against entering RUN with a dead MPD.
		   ⚠ AND IT IS BOUNDED: at most 3 prints per RUN transition, not per measurement tick.
		   That distinction is the whole difference from the r194->r198 1012-line flood, which
		   came from an ungated print on the ~1 Hz measure thread.
		   ⛔ Do NOT hoist optic_alarm_state_reset above the retry: the exhaustion path returns
		   +4005 WITHOUT calling it, and that asymmetry is the oracle's (0x18a8 jumps past
		   0x18b0).
		   ⚠ `init = false' IS THE ORACLE'S TWO-ARGUMENT FORM. 7.5.1 calls
		   optic_mpd_bias_get(ctrl, &bias) with only a0/a1 (0x1844/0x1848, and again at
		   0xfa28 which drv_optic_bosa.c already records); our port carries an extra
		   `const bool init' that 7.5.1 does not have. The tree's own census settles which
		   value maps to it: `init = true' has exactly TWO callers, both cal_init_* ioctl
		   verbs, while `init = false' has fourteen and is every runtime path. So false is
		   the oracle's behaviour here. ⛔ Do not "simplify" by dropping the parameter --
		   that is a separate, pre-existing ARITY row with its own two callers to reconcile. */
		enum optic_errorcode rret;

		if (p_ctrl->state.current_state == OPTIC_STATE_CALIBRATE) {
			uint16_t bias = 0;
			uint16_t mod = 0;
			uint8_t rounds = 3;

			if ((p_ctrl->tx_disable_pin == OPTIC_PIN_UNUSED) ||
			    (optic_gpio_get ( p_ctrl->tx_disable_pin ) == 0))
				(void) optic_ll_fcsi_predriver_switch (
								OPTIC_ENABLE );

			while (rounds != 0) {
				rret = optic_mpd_bias_get ( p_ctrl, false,
							   &bias );
				if (rret != OPTIC_STATUS_OK)
					return rret;
				rret = optic_mpd_mod_get ( p_ctrl, false,
							  &mod );
				if (rret != OPTIC_STATUS_OK)
					return rret;
				if ((bias != 0) || (mod != 0))
					break;
				OPTIC_DEBUG_ERR("bias/mod=0 -> call 2nd goi_init() "
						"before switching into RUN mode");
				(void) goi_init_ctrl ( p_ctrl );
				rounds--;
			}

			if (rounds == 0)
				return OPTIC_STATUS_NO_STATECHANGE;
		}

		rret = optic_alarm_state_reset ( p_ctrl );
		if (rret != OPTIC_STATUS_OK)
			return rret;
		break;
	}
	default:
		break;
	}

	/*@ #FAITHFUL-999zzzzzzzzzzi2 (W381 item 2): 7.5.1 ANNOUNCES EVERY COMMITTED TRANSITION, AT LEVEL 0.
	   Oracle optic_state_set, the common commit block every successful arm jumps to:
	     18e4  lui   $5, HI16 $LC17        'optic_state_set: %d -> %d'
	     18e8  addiu $4, $sp, 0x18         the buffer (next stack object: u16 at sp+0x36 = 30 bytes)
	     18ec  jal   sprintf               $6 = ctrl+0x78c current_state (each arm's delay slot),
	                                        $7 = the requested state (move $7,$5 @0x16b8 or the arm's li)
	     18f8  move  $4, $zero             LEVEL 0 = OPTIC_DBG_MSG
	     1900  jal   optic_debug_print     $5 = $LC18 '%s', $6 = sp+0x18 in the delay slot @0x1904
	   ... and only THEN commits (`sw $2,0x78c($16)' @0x1910). The early returns (+4005 gates, rc of
	   optic_mpd_bias_get / _mod_get / optic_alarm_state_reset) never reach it, and neither do ours.
	   ⚠ SILENT AT THE DEFAULT LEVEL on both sides: optic_debug_level is 2 (ERR) in the oracle's .data
	     (+0x364) and in ours, so it prints only after the level is lowered to 0.
	   ⚠ 30 bytes is enough by construction: all 22 in-tree callers pass an OPTIC_STATE_* constant
	     (0..9), so the longest message is 23 characters plus the NUL.
	   The EVENT_LOGGER_DEBUG block below is 4.5.0 scaffolding and is not compiled; it is left alone.
	   ⚠ PRINTED DIRECTLY, NOT VIA sprintf INTO A STACK BUFFER: the first r535 build did the oracle's
	     sprintf-then-print and 6.12's -fstack-protector-strong instrumented the 30-byte array, adding a
	     __stack_chk_fail callee to a function gate 2eh pins to the oracle's callee set (sprintf is the
	     callee 2eh already sanctions as missing). Same text, same level, same point in the flow. */
	OPTIC_DEBUG_MSG("optic_state_set: %d -> %d", p_ctrl->state.current_state, state);

#ifdef EVENT_LOGGER_DEBUG
	{
		char s[30];
		sprintf(s, "optic_state_set: %d -> %d",
			p_ctrl->state.current_state,
			state);
		EL_LOG_EVENT_USER_STR(1, 0, 0, s);
	}
#endif

#ifdef OPTIC_LIBRARY
	if (state == OPTIC_STATE_CONFIG) {
		/** \todo come up without tables as workaround now,
		should be programmed from host once the
		network is available */
		p_ctrl->state.current_state = OPTIC_STATE_TABLE_CALC;
	}
	else
	/* call to goi_init must be done manually later */
#endif
	p_ctrl->state.current_state = state;

	if ((state == OPTIC_STATE_BOOT) ||
	    ((p_ctrl->state.index_buffer +1) == OPTIC_STATE_HISTORY_DEPTH))
		p_ctrl->state.index_buffer = 0;
	else
		p_ctrl->state.index_buffer ++;

	p_ctrl->state.buffer[p_ctrl->state.index_buffer] =
						p_ctrl->state.current_state;


#ifndef OPTIC_LIBRARY
	/* state machine logic in worker thread */
	optic_fifo_write ( &(p_ctrl->event_worker), &p_ctrl->fifo_worker,
			   OPTIC_FIFO_STATE_CHANGE, (void*) &state,
			   sizeof(enum optic_statetype));
#endif

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_state_get ( struct optic_control *p_ctrl,
                                       enum optic_statetype
                                       state[OPTIC_STATE_HISTORY_DEPTH] )
{
	uint8_t i, j;

	if (state == NULL)
		return OPTIC_STATUS_ERR;

	i = 0;
	j = p_ctrl->state.index_buffer;
	do {
		state[i] = p_ctrl->state.buffer[j];
		if (j!=0) {
			j--;
		} else {
			if (state[i] != OPTIC_STATE_BOOT)
				j = OPTIC_STATE_HISTORY_DEPTH-1;
		}
	} while (++i < OPTIC_STATE_HISTORY_DEPTH);

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_mode_set ( struct optic_device *p_dev,
	                              const struct optic_mode *param )
{
	enum optic_errorcode ret;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	bool mode_was_unset;
#ifdef INCLUDE_DEBUG_SUPPORT
	/*@ #FAITHFUL-PORT(999zzzzzzzzzza2): `temp` is gone with the threshold bracket it
	   existed to restore. Keeping it would be -Wunused-but-set-variable, and gate 4c
	   admits no bug-class warnings. */
#endif/* INCLUDE_DEBUG_SUPPORT */

	/*@ ⭐⭐ 999zzzzzzz4 — decoded from the oracle `optic_mode_set' @0x2144 (276 B).
	   (G) THE STATE-GUARD MESSAGE IS **TWO** PRINTS, AND THE FIRST ENDS IN A COLON.
	     @0x2174 prints $LC26 = "optic driver not in switchable mode:" and @0x2184 prints
	     $LC27 = "-OPTIC_STATE_RUN-", both at level 2, sequentially -- two dmesg lines. We
	     emitted ONE concatenated line with a SPACE where the oracle has a colon. The strings
	     were resolved through the relocation SYMBOL VALUES (0x268 / 0x290 in
	     .rodata.str1.4), not by name: `$LC26'/`$LC27' are reused local labels.
	   ⚠ The return code was ALREADY right: `addiu $2,$zero,-0xfad' @0x2190 is -4013 =
	     OPTIC_STATUS_MODESET_FAIL, and it lives in the DELAY SLOT of `j 0x2244'. The guarded
	     states are BOOT(0) @0x215c and RUN(9) @0x2168 -- also already ours. */
	if ((p_ctrl->state.current_state != OPTIC_STATE_BOOT) &&
	    (p_ctrl->state.current_state != OPTIC_STATE_RUN)) {
		OPTIC_DEBUG_ERR("optic driver not in switchable mode:");
		OPTIC_DEBUG_ERR("-OPTIC_STATE_RUN-");
		return OPTIC_STATUS_MODESET_FAIL;
	}

	/*@ (E) ONLY OMU AND BOSA MAY BE SET; EVERYTHING ELSE IS -4000, SILENTLY. @0x2194:
	       2194  lwl/lwr $6, param->mode      (unaligned -- it is a wire field)
	       219c  addiu   $2, $6, -0x1
	       21a0  sltiu   $2, $2, 0x2          (unsigned)(mode-1) < 2  ==  mode in {1,2}
	       21a4  beqz    $2, 0x2244           reject -> epilogue
	       21a8  addiu   $2, $zero, -0xfa0    DELAY SLOT: -4000 = NOT_IMPLEMENTED
	     There is NO debug print on the reject path, so the refusal is silent.
	   🔴 WE HAD NO VALIDATION AT ALL: a NOMODE or BOSA_2 request fell straight through to
	     optic_ctrl_reset, tearing the controller down for a mode stock refuses outright.
	   ⚠⚠ THE -4000 IS IN A DELAY SLOT AND I FIRST READ THIS FUNCTION AS RETURNING **OK**
	     here -- reading the `beqz' and the epilogue at 0x2244 without the instruction
	     between them. The slot ALWAYS executes, so it sets the return value. That is
	     METHOD 10, and it inverts the verdict from "silent no-op" to "hard refusal". */
	if ((param->mode != OPTIC_OMU) && (param->mode != OPTIC_BOSA))
		return OPTIC_STATUS_NOT_IMPLEMENTED;

	/*@ (F) ctrl_reset's 2nd argument is (OLD config.mode == NOMODE), NOT a constant. @0x21ac:
	       21ac  lw    $2, 0x5fc($17)     the mode ALREADY in config
	       21b0  bnez  $2, 0x21c8         already set -> reset(ctrl, 0)
	       21b8  jal   optic_ctrl_reset   not set   -> reset(ctrl, 1)
	       21bc  addiu $5, $zero, 0x1     DELAY SLOT = the 1
	       21c8  jal   optic_ctrl_reset
	       21cc  move  $5, $zero          DELAY SLOT = the 0
	     We passed a hardcoded `false', so the FIRST mode set of a boot -- the bring-up path,
	     where config.mode is still NOMODE -- called ctrl_reset with 0 where stock passes 1.
	   ⚠⚠ ORDER IS LOAD-BEARING: the oracle reads 0x5fc BEFORE any store, and loads
	     `param->mode' only later @0x21d8.
	   ⭐ 999zzzzzzzzzzl993 (W600): and optic_mode_set does NOT store the new mode at all —
	     it hands it to optic_ctrl_reset as the third argument, which commits it @0x20cc
	     after pll_start/fcsi_init and only on success. We used to assign `config.mode =
	     param->mode' here, before the reset. */
	mode_was_unset = (p_ctrl->config.mode == OPTIC_NOMODE) ? true : false;

	ret = optic_ctrl_reset ( p_ctrl, mode_was_unset, param->mode );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ 999zzzzzzzzzzl993, W600 §0x2144: the print comes AFTER the reset's rc test (@0x21d0 →
	   @0x2200), so a failed reset prints nothing; ours printed before the reset. */
#ifdef INCLUDE_DEBUG_SUPPORT
	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzzza2): THE "force printout" BRACKET IS OURS-ONLY AND IS
	   REMOVED. It used to read `optic_debug_level = OPTIC_DBG_MSG;` ... print ... `= temp;`,
	   which made these two messages appear regardless of the threshold — the ONLY reason
	   `BOSA mode activated` showed up in our dmesg where stock has no such line.
	   MEASURED IN THE ORACLE, both halves:
	     · The print itself is level **0 (MSG)**: `optic_mode_set` @0x21fc is
	       `move $4,$zero` immediately before `jal optic_debug_print` @0x2200, with
	       `$LC28` = `"%s mode activated"` and `$LC24`/`$LC25` = `"OMU"`/`"BOSA"`
	       (resolved by relocation SYMBOL INDEX, not by immediate).
	     · `optic_mode_set` spans 0x2144..0x2258 and **NONE** of the oracle's three
	       `optic_debug_level` reference pairs lands in it (`.rel.text` 0x0c/0x10,
	       0x298/0x29c, 0x608/0x610). So it never lowers the threshold — there is no
	       bracket to port.
	   ⇒ At the oracle's threshold of 2 a level-0 call is SILENT, and stock is silent. A
	     FRESH stock capture on this bench confirms it: exactly one optic line, the version
	     banner, and no "mode activated".
	   ⚠ The MESSAGES STAY, at their faithful level 0 — only the threshold override goes.
	     Raise the level at runtime through the debug-level ioctl if you want them on a
	     bench session; do not re-add a compile-time override. */
	/*@ #FAITHFUL-999zzzzzzzzzzd5: `%s mode activated' + `OMU'/`BOSA' ARE the oracle's
	   ($LC28/$LC24/$LC25 in optic_mode_set @0x2144) and stay. The else arm is NOT: the
	   oracle's five strings there are `optic driver not in switchable mode:',
	   `-OPTIC_STATE_RUN-', `OMU', `BOSA' and `%s mode activated' -- it says nothing when
	   no mode is selected. */
	if (param->mode != OPTIC_NOMODE)
		OPTIC_DEBUG_MSG ("%s mode activated",
		                 (param->mode == OPTIC_OMU)? "OMU" : "BOSA");
#endif/* INCLUDE_DEBUG_SUPPORT */

	if (p_ctrl->state.current_state != OPTIC_STATE_BOOT) {
		/*@ (I) NO_STATECHANGE IS SUCCESS HERE, NOT AN ERROR. @0x2224:
		       221c  jal   optic_state_set
		       2220  addiu $5, $zero, 0x7        DELAY SLOT: MODECHANGE
		       2224  addiu $3, $zero, 0xfa5      +4005 = OPTIC_STATUS_NO_STATECHANGE
		       2228  beq   $2, $3, 0x2214        equal -> return 0
		     `optic_state_set' reporting "already in that state" is benign, and the oracle
		     converts it to OK rather than handing it to userland. We returned it verbatim.
		   ⚠ +4005 is POSITIVE, so a caller testing `< 0' never noticed; a caller testing
		     `!= OPTIC_STATUS_OK' -- which is what this driver does everywhere -- treats it
		     as a hard failure and aborts the mode change. */
		/*@ ⭐ 999zzzzzzz6 — THE ONLY THING THE ORACLE DOES WITH THIS STATUS IS THE +4005
		     SPECIAL CASE. Every OTHER value, including a genuine failure, is DISCARDED and
		     the mode change proceeds. @0x2208:
		       2208  lw    $2, 0x78c($17)      current_state
		       220c  bnez  $2, 0x221c          state != BOOT -> do the state change
		       2210  move  $4, $17             DELAY SLOT
		       2214  j     0x2244              state == BOOT -> return ...
		       2218  move  $2, $zero           DELAY SLOT: ... 0
		       221c  jal   optic_state_set
		       2220  addiu $5, $zero, 0x7      DELAY SLOT: MODECHANGE
		       2224  addiu $3, $zero, 0xfa5    +4005 = NO_STATECHANGE
		       2228  beq   $2, $3, 0x2214      +4005 -> reuse the `j 0x2244' above, so the
		                                       `move $2,$zero' slot runs and it returns 0
		       222c- restore, then
		       223c  j     goi_init_ctrl       TAIL CALL -- reached with $2 UNTESTED
		     There is no `bnez $2' between 0x2228 and the tail call: the status is simply not
		     looked at again.
		   🔴 999zzzzzzz4 ADDED THE +4005 ARM BUT LEFT OUR PROPAGATION IN PLACE, and
		     `ret_set.py --fn optic_mode_set' is what caught it -- ours carried
		     `prop:optic_state_set' where the oracle's set has no such entry, and the oracle
		     had a `const:0' we lacked. That is the tool doing exactly its job: a
		     return-code set difference on a userland-reachable path (FINISH_PLAN §0 row 3).
		   ⚠ Yes, this means a real state_set failure is swallowed and goi_init_ctrl runs
		     anyway. That IS stock's behaviour and rule 2 governs; goi_init_ctrl's own status
		     becomes the function's return value, so the caller is not left without a code.
		   ⚠ KEEP THE ASSIGNMENT: the +4005 test needs THIS call's status. Writing
		     `(void) optic_state_set(...)' and then testing `ret' would test the STALE
		     value left by optic_ctrl_reset above -- I wrote exactly that first. */
		ret = optic_state_set ( p_ctrl, OPTIC_STATE_MODECHANGE );
		if (ret == OPTIC_STATUS_NO_STATECHANGE)
			return OPTIC_STATUS_OK;
		/*@ every other status is deliberately DISCARDED -- oracle @0x2228 onward */

		/*@ #FAITHFUL-999zzzzzzzzzzd5: ours-only literal, 0 in the oracle. */
		ret = goi_init_ctrl ( p_ctrl );
	}

	return ret;
}

/*@ #FAITHFUL-PORT(646 write-only removed) — TASKS #646: optic_isr_register (4.5.0's FIO_OPTIC_ISR_REGISTER handler) is gone.
   Nothing called it (no R_MIPS_26, no table slot — ioctl slot 8 is FIO_OPTIC_UNITTEST since
   999zzzzzzzzzzl9996 — not exported; .rel.pdr was its only reference) and 7.5.1 has no such
   function: config.callback_isr was therefore always NULL. */

/*@ #FAITHFUL-PORT 7.5.1 optic_pin_cfg_get @0x12f04 (72 B) — #192, patch 960.
   Report the TX_DISABLE / TX_FAULT GPIO assignment. Event table slot 4, 0 in / 8 out.

   Oracle body, all 18 instructions:
       ctrl = p_dev->p_ctrl                       ; lw 0x1460($4)
       memset ( param, 0xFF, 8 )                  ; sb $2(=-1) x8, param+0..7
       param->tx_disable_pin = ctrl->tx_disable_pin  ; lbu 0x779, then swl/swr to param+0
       param->tx_fault_pin   = ctrl->tx_fault_pin    ; lbu 0x778, then swl/swr to param+4
       return 0                                   ; move $2,$zero @0x12f30
   ⚠ THE 0xFF PRE-FILL IS DEAD and is reproduced anyway. Both `swl/swr` pairs overwrite all
     eight bytes, so no 0xFF survives — but it is what the oracle emits (a defensive
     `memset(param, 0xFF, sizeof)` GCC could not prove redundant), it costs nothing, and
     removing it would be an unforced divergence. It also documents the intent: an
     unconfigured pin should read as "no pin", and because the field is a uint8_t 0xFF that
     surfaces on the wire as 255, not as -1.
   ⚠ `lbu`, NOT `lb` — zero-extended. An unconfigured pin therefore reads back as 255 in a
     uint32_t, which is OPTIC_PIN_UNUSED widened, not a negative number.
   ⭐⭐ THIS IS THE BENCH PROBE PATCH 940 DID NOT HAVE. 940 seeded tx_fault_pin /
     tx_disable_pin / tx_disable_irq to 0xFF in optic_ctrl_reset and had NO way to observe it
     — every reader early-returns on the sentinel, so the reset value was gate-verified only.
     With this row in, `optic opticpcg` on a booted clone must print
     `tx_disable_pin=255 tx_fault_pin=255`, which reads 940's initialiser out of live ctrl.
     ⇒ Pre-register exactly that for the bundle boot: any other pair means the reset seeding
       did not take, and a 0/0 pair specifically means the fields were zero-initialised. */
/*@*
   Assign or release the TX_DISABLE and TX_FAULT GPIOs.
   #FAITHFUL-PORT 7.5.1 optic_pin_cfg_set @0x12dc0 (332 B) — event_function_table slot 3,
   FIO_OPTIC_PIN_CFG_SET, 8 bytes in / 0 out.
   Spec: port_scoping/OPTIC_PIN_CFG_SET_ORACLE_SPEC_2026-08-12.md

   ⚠⚠ THE WIRE FIELDS ARE uint32_t AND ONLY THEIR LOW BYTE IS USED. The oracle reads them with
     `lwl/lwr` (unaligned) and then `andi ...,0xff`. On BIG-ENDIAN the low byte of a u32 at +0 is
     payload byte **3**, and of the one at +4 is byte **7** — so declaring either field uint8_t
     would read byte 0/4 and yield a constant 0. Our struct is already correct
     (`uint32_t tx_disable_pin; uint32_t tx_fault_pin;` __PACKED__) and must stay that way.

   ⚠ ORDER, and three parts of it are counter-intuitive (all from the spec's decoded table):
     · TX_DISABLE is processed FIRST and COMPLETELY; if it fails, TX_FAULT is skipped entirely.
     · On REMOVE the IRQ is freed BEFORE its GPIO (straight line 0x12e00 -> 0x12e20). Releasing
       the pin first would leave a live IRQ on a freed GPIO.
     · UNCHANGED (old == new) does NOTHING for tx_disable — not even a store — while tx_fault
       performs a redundant store. That asymmetry is the oracle's, not a transcription slip.

   🔴 #FAITHFUL-FIX(pin replace release) — DEVIATIONS §C, W620 §2, 999zzzzzzzzzzl9999z1.
     7.5.1's REPLACE arms (TX_DISABLE @0x12e34-0x12e5c, TX_FAULT @0x12e88-0x12eb4) free nothing:
     both optic_gpio_free sites and the only free-direction optic_irq_tx_disable_init call are in
     the `new == 0xFF` arms, so the old GPIO stayed requested and the old TX_DISABLE IRQ stayed
     live (same handler, same dev_id), posting event 7 with the NEW pin's level on an old-pin
     edge. Ours releases the old pin with exactly the 0xFF arm's calls and order (IRQ, then GPIO)
     — but only AFTER the new claim succeeded, so a failed claim returns the oracle's code and
     leaves exactly what 7.5.1's failure arm leaves (old pin, old IRQ, old record; on -4020 the
     irq byte is already overwritten, as optic_gpio_init stores it @0x14cb0 before failing).

   ⚠ NO VALIDATION OF ANY KIND — the oracle range-checks nothing (verified by enumerating all 8
     `$2`-writing instructions in its span). Adding a check would make us reject payloads stock
     accepts.

   ⚠ optic_gpio_set's SECOND ARGUMENT IS A DIRECTION, not a level: ==1 selects input, so the
     oracle's `optic_gpio_set(new, 0)` on the tx_fault claim path selects OUTPUT.

   RETURNS: 0, or optic_gpio_init's value verbatim. Reachable literals are -4018 and -4020;
   -4019 is unreachable because both call sites pass as_output = 0.
*/
/*@ #FAITHFUL-999zzzzzzzzzzf0: the `static` is dropped because 7.5.1's CLI wrapper @0x1c2a8
   calls this directly (`jal optic_pin_cfg_set` @0x1c330).  In the oracle EVERY optic function
   is LOCAL -- including the 8 siblings that are GLOBAL here -- so this makes us consistent
   with our own tree, not divergent from it (task B9: symbol binding is 33/33 divergent and
   unmeasured).  Behaviour is unchanged; only linkage moves.
   #FAITHFUL-FIX(optic exit pin release) (W1436 part DF item 4): the body works on the CONTROL, so the module's teardown
   (optic_context_free) releases the pins through it with no device open — see there. The ioctl/CLI entry below hands it
   p_dev->p_ctrl, the first load 7.5.1 makes (@0x12de4). */
static enum optic_errorcode optic_pin_cfg_ctrl_set ( struct optic_control *p_ctrl,
						     const struct optic_pin_config *param )
{
	uint8_t newd, newf;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/* low byte only — see the big-endian note above */
	newd = (uint8_t) (param->tx_disable_pin & 0xFF);
	newf = (uint8_t) (param->tx_fault_pin   & 0xFF);

	/* ---- TX_DISABLE, first and completely ---- */
	if (newd == OPTIC_PIN_UNUSED) {
		if (p_ctrl->tx_disable_irq != OPTIC_PIN_UNUSED) {
			optic_irq_tx_disable_init ( p_ctrl->tx_disable_irq, 0 );
			p_ctrl->tx_disable_irq = OPTIC_PIN_UNUSED;
		}
		if (p_ctrl->tx_disable_pin != OPTIC_PIN_UNUSED)
			optic_gpio_free ( p_ctrl->tx_disable_pin );
		p_ctrl->tx_disable_pin = OPTIC_PIN_UNUSED;
	} else if (newd != p_ctrl->tx_disable_pin) {
		/*@ #FAITHFUL-FIX(pin replace release): the old pair, read before the claim
		   overwrites the irq byte through the pointer. */
		const uint8_t old_irq = p_ctrl->tx_disable_irq;
		const uint8_t old_pin = p_ctrl->tx_disable_pin;

		ret = optic_gpio_init ( newd, 0, &(p_ctrl->tx_disable_irq),
					"tx_disable" );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		/* release the old pin exactly as the 0xFF arm above does, IRQ first */
		if (old_irq != OPTIC_PIN_UNUSED)
			optic_irq_tx_disable_init ( old_irq, 0 );
		if (old_pin != OPTIC_PIN_UNUSED)
			optic_gpio_free ( old_pin );
		p_ctrl->tx_disable_pin = newd;
		optic_irq_tx_disable_init ( p_ctrl->tx_disable_irq, 1 );
	}
	/* old == new: the oracle does nothing at all here, deliberately. */

	/* ---- TX_FAULT ---- */
	if (newf == OPTIC_PIN_UNUSED) {
		if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED)
			optic_gpio_free ( p_ctrl->tx_fault_pin );
		p_ctrl->tx_fault_pin = OPTIC_PIN_UNUSED;
	} else if (newf != p_ctrl->tx_fault_pin) {
		ret = optic_gpio_init ( newf, 0, NULL, "tx_fault" );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		optic_gpio_set ( newf, 0 );
		/*@ #FAITHFUL-FIX(pin replace release): release the old pin as the 0xFF arm does */
		if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED)
			optic_gpio_free ( p_ctrl->tx_fault_pin );
		p_ctrl->tx_fault_pin = newf;
	} else {
		p_ctrl->tx_fault_pin = newf;   /* redundant store, oracle-exact */
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_pin_cfg_set ( struct optic_device *p_dev,
					 const struct optic_pin_config *param )
{
	return optic_pin_cfg_ctrl_set ( p_dev->p_ctrl, param );
}

enum optic_errorcode optic_pin_cfg_get ( struct optic_device *p_dev,
					 struct optic_pin_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0xFF, sizeof(struct optic_pin_config) );

	param->tx_disable_pin = (uint32_t) p_ctrl->tx_disable_pin;
	param->tx_fault_pin   = (uint32_t) p_ctrl->tx_fault_pin;

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 event_function_table @ .rodata+0x1710, 140 B = 5 rows — patch 960.
   🔴 THIS TABLE WAS ABSENT FROM OUR MODULE ENTIRELY, the only one optic_wire_check (6c)
   reported as MISSING rather than SHORT — and it took a spec nobody was pointing at to find
   out why it mattered: it holds optic_pin_cfg_set/_get, i.e. the WRITERS and READER for the
   three pin bytes patch 940 added. Patch 940's own header asserted these two verbs were "in
   NO dispatch table ... CLI-only", which is FALSE; that claim came from a table sweep whose
   list did not include `event`.
   ⚠ ROWS 0/1/2 ARE id-ONLY BY DESIGN, matching the oracle byte-for-byte: FIO_OPTIC_EVENT_
   FIFO/_SET/_GET are serviced inline in drv_optic_devio.c (as optic_ioctl does @0x1b7a4..
   0x1b8e0), so the dispatcher never reaches these rows for them. Verified in the oracle by a
   relocation scan: the ONLY two `.rel.rodata` entries inside 0x1710..0x179b point at
   optic_pin_cfg_set (+0x1778) and optic_pin_cfg_get (+0x1794), both at row offset +0x14 =
   p_entry1.
   ⚠ optic_table_check does NOT validate this table (it walks ten tables and `event` and `ldo`
   are not among them), so the _IOC_NR(id) == index invariant is not self-checked here. We
   keep the numbering exact anyway, because our own optic_ioctl arm tests it. */
const struct optic_entry event_function_table[OPTIC_EVENT_MAX] =
{
/*  0 */  TEinline (FIO_OPTIC_EVENT_FIFO),
/*  1 */  TEinline (FIO_OPTIC_EVENT_SET),
/*  2 */  TEinline (FIO_OPTIC_EVENT_GET),
/*  3 */  TE1in    (FIO_OPTIC_PIN_CFG_SET, sizeof(struct optic_pin_config),
						optic_pin_cfg_set),
/*  4 */  TE1out   (FIO_OPTIC_PIN_CFG_GET, sizeof(struct optic_pin_config),
						optic_pin_cfg_get),
};

enum optic_errorcode optic_ctrl_reset ( struct optic_control *p_ctrl,
					const bool init,
					const enum optic_manage_mode new_mode )
{
	uint8_t i;
	enum optic_errorcode ret;
	uint32_t ratio_seed;
	/*@ #FAITHFUL-PORT(473 ctrl reset mode protocol) — 999zzzzzzzzzzl993, W600 §0x2144 / W599 §0x1df4.
	   7.5.1 passes the NEW mode in (a2 → $17 @0x1e10) and reads the OLD one from config.mode, which
	   it commits only at @0x20cc (after fcsi_init, never on an early return). The deep block is
	   keyed on `init' (a1 → $18) alone. Ours kept a file-static `mode_old', a `first_start' latch,
	   and let optic_mode_set commit the new mode before calling here. */

	/*@ #FAITHFUL-999zzzzzzzzzzj1 C3 (W388/W394): 7.5.1's FIRST call is optic_state_set(ctrl, 6 = RESET)
	   (a1 @0x1e00, jal @0x1e14, rc unread), before optic_timer_stop. Its RESET arm (ours @0x2288 = oracle
	   @0x18cc) sets measurement mode NONE and records the state; a deep reset then adds INIT at the end. */
	(void) optic_state_set ( p_ctrl, OPTIC_STATE_RESET );

	optic_timer_stop (OPTIC_TIMER_ID_MEASURE);
	if (p_ctrl->config.mode == OPTIC_OMU) {		/*@ the OLD mode, @0x1e24 */
		/* cleanup omu stuff */
		/*@ #FAITHFUL-999zzzzzzzzzze8: non-zero test on the widened u32 field. */
		if (p_ctrl->config.omu.signal_detect_avail != 0) {
			i = p_ctrl->config.omu.signal_detect_port;
#ifndef OPTIC_LIBRARY
			ret = optic_ll_gpio_exit ( i );
			if (ret != OPTIC_STATUS_OK) {
				OPTIC_DEBUG_ERR("optic_ll_gpio_exit: %d",
						ret);
			}
#endif
			/*@ #FAITHFUL-999zzzzzzzzzzj1 C5: `sb $zero,0x729' @0x1e4c, right after the GPIO free,
			   so a later omu_init cannot re-register the freed line's IRQ. */
			p_ctrl->config.omu.signal_detect_irq = 0;
		}
	}

	/*@ ⭐ 999zzzzzzz5 — BOSA ONLY, NOT BOSA_2. This closes the ⬜ item filed ~60 lines below
	     ("the oracle tests `config.mode == 2' (current mode, BOSA only) where ours tests
	     `mode_old' for BOSA or BOSA_2. Filed, not fixed."), now verified in the binary.
	   ORACLE `optic_ctrl_reset' @0x1df4, the two-arm mode dispatch:
	       1e24  lw    $2, 0x5fc($16)     config.mode
	       1e28  addiu $3, $zero, 0x1
	       1e2c  bne   $2, $3, 0x1e54     mode != OMU -> the BOSA test
	       1e30  addiu $3, $zero, 0x2     DELAY SLOT: $3 = 2, the BOSA arm's comparand
	       ...   OMU arm frees the signal-detect GPIO, then FALLS INTO 0x1e54
	       1e48  lw    $2, 0x5fc($16)     reloaded
	       1e54  bne   $2, $3, 0x1e9c     mode != 2 -> skip the bosa cleanup entirely
	       1e58  addiu $2, $zero, 0x1     DELAY SLOT
	       1e5c  jal   optic_ll_int_all_set
	     So mode 3 (BOSA_2) takes 0x1e2c to 0x1e54, fails `bne $2,$3' against 2, and lands at
	     0x1e9c having run NEITHER arm. We ran the whole BOSA teardown for it.
	   ⇒ FOURTH occurrence of "OPTIC_BOSA_2 is not OPTIC_BOSA" (with 999zzzzz8 in
	     goi_ext_status_get and 999zzzzzzz3's two in goi_status_get). In every one of them the
	     oracle enumerates the two literals it supports and lets mode 3 fall to the default;
	     we had grouped it with BOSA on the assumption that a "_2" suffix means "a variant of".
	   ⚠ config.mode still holds the PREVIOUS mode here, exactly as the oracle's does at 0x1e24:
	     since 999zzzzzzzzzzl993 the new mode is committed at the end of this function (@0x20cc),
	     not by optic_mode_set before the call (the file-static `mode_old' that used to stand in
	     for it is gone). */
	if (p_ctrl->config.mode == OPTIC_BOSA) {
		/* cleanup bosa stuff */
		/*@ 🔴 999zzzzz — REMOVED THE `optic_ll_mpd_exit()' CALL: ITS ORACLE COPY IS DEAD CODE,
		   so every register write underneath it was OURS-ONLY, on the laser dual-loop path.
		   DEADNESS, measured on the oracle with a POSITIVE CONTROL (both halves required, per
		   the sym_refs false-absence lesson — a FUNC symbol's referrers hide in .rel.rodata
		   and .rel.init.text, so the callers probe alone is not enough):
		     · `./re_callees.py --ko mod_optic --callers optic_ll_mpd_exit' -> NONE
		     · `readelf -rW mod_optic.ko | grep -cw optic_ll_mpd_exit'      -> 0
		       (no address-taken, no dispatch-table entry, no init-time callback)
		     · CONTROL `--callers optic_ll_mpd_dac_set' -> 9 callers, so the probe works.
		   ⇒ 7.5.1 COMPILES this function and never runs it. Its constants are therefore values
		   stock NEVER writes.
		   ⛔ DO NOT "FIX" THIS BY PORTING THE ORACLE BODY'S `0x1E31DA'/`0x270DE' INTO OUR
		     TEARDOWN — that is the trap CLAUDE.md records, and it would write two mutually
		     exclusive branch constants in sequence as if they were a two-phase reset.
		   ⭐ THE ORACLE'S REAL TEARDOWN IS ALREADY HERE: `optic_ctrl_reset' reaches it through
		     `bosa_dualloop_ctrl' below. We HAVE that function (GLOBAL, defined earlier in this
		     file) — a claim CLAUDE.md got wrong in both halves until
		     2026-08-25, because GCC constant-propagated `loop_restart = 1' and folded the callee,
		     leaving no relocation for a callee-set probe to find.
		   ⚠ `optic_ll_mpd_exit' ITSELF IS KEPT, not deleted, and that is the faithful state: the
		     oracle also carries the compiled body with no caller. Since 999zzzzzzzzzzl2 it is the
		     oracle's body (it was 4.5.0's), and `optic_ll_mpd_path_cfg_set', which only it called,
		     is gone.
		   ⚠ `ret' is not read between here and the next statement — and since 999zzzzzzzzzzi1
		     nothing in this arm reads it at all (both rcs are discarded) — so removing the assignment cannot
		     change any subsequent test. */

		/*@ #FAITHFUL-999zzzzzzzzzzi1 (W380 C1): BOTH return codes in this arm are DISCARDED and NOT PRINTED, as in
		   the oracle -- @0x1e5c-0x1e98 contains no optic_debug_print; optic_ll_int_all_set's $2 is
		   overwritten by optic_dcdc_apd_set's, which lands in the ret local and is overwritten by
		   optic_shift_u32 @0x1fbc before anything reads it. Neither ERR string exists in 7.5.1.
		   (The r534 reading "ours ABORTS on these errors" was a misread: our print branches jump
		   straight back into the arm.) */
		(void) optic_ll_int_all_set ( OPTIC_DISABLE );

		/*@ 993: route through the shadow layer, exactly as the oracle's
		   optic_ctrl_reset does @0x1e68 (`move $5,$zero` in the delay slot ⇒ mode 0).
		   ⚠ THIS CALL IS WHAT PRIMES THE SHADOW AND IT IS NOT OPTIONAL. The struct is
		     .bss so dcdc_apd_shadow starts 0; this call matches (0 == 0), drives the
		     converter DISABLED and leaves the shadow at 1 — which is the only reason a
		     later dcdc_apd_enable reaches the hardware at all. Reverting it to the bare
		     optic_ll_dcdc_apd_set would leave the shadow at 0 forever, and every
		     FIO_DCDC_APD_ENABLE would return success having done nothing. */
		(void) optic_dcdc_apd_set ( p_ctrl, OPTIC_DISABLE );

		/*@ #FAITHFUL-999zzzzzzzzzzh9 (W359 §2.2): the oracle's mode-2 arm clears the MPD regulation scratch next --
		   memset(ctrl+0x91c, 0, 0x18) after optic_dcdc_apd_set(ctrl, 0) and before the 0x918 store.
		   Ours is optic_mpd_regulation_reset() (999zzzzzzzzzzh0), already called at the other three
		   sites of the same idiom (bosa_tx_cfg_set, bosa_loopmode_set, optic_bosa_init); this was the
		   fourth, filed at drv_optic_mpd.c as not landed. */
		optic_mpd_regulation_reset ();
		/*@ #FAITHFUL-999zzzzzzzzzzj1 C2: the oracle's memset(ctrl+0x91c, 0, 0x18) (@0x1e70/0x1e78) also
		   covers mod_sat_limit (ctrl+0x930); the three other memset sites already clear it
		   (drv_optic_bosa.c), this one did not. */
		p_ctrl->mod_sat_limit = 0;

		/*@ #FAITHFUL-W67 F10 — oracle optic_ctrl_reset @0x1e88-0x1e94: it sets the
		   ctrl+0x918 latch and then calls bosa_dualloop_ctrl, which therefore takes
		   PATH A — arm .bss+0x97c, clear the latch, RETURN.  It PRIMES the servo; it
		   does not run it.  Ours called dualloop(p_ctrl, true) directly, which executes
		   a full reset-and-return of the servo statics from inside a control reset.
		   #FAITHFUL-999zzzzzzzzzzh9 (W359 §2.2): between the latch and the call the oracle also stores
		     `sh $zero,0x576' @0x1e8c = calibrate.temperature_int_ota (its only non-zero writer is
		     optic_mpd_ota_calibration, drv_optic_mpd.c).  Restored here.  It is redundant on both
		     sides -- path A does not read 0x576, and the unconditional run below clears it again
		     (@0x1eec) -- so GCC may drop it as a dead store; it is written for the source to match.
		     ⚠ The comment that stood here said "not repeated because optic_ctrl_reset clears the
		       same field again 24 instructions later" -- true of the oracle, FALSE of ours, which
		       cleared temperature_int_ota nowhere until this patch.  It also mapped the field by a
		       +0x1e4 delta that no longer holds (r534 DWARF: 0x55c/0x55e/0x560 for 0x574/0x576/0x578);
		       the identity rests on the reader/writer set, not on an offset.
		   (The `config.mode == 2' vs `mode_old' gate question this comment used to file is closed
		   by 999zzzzzzz5 at the top of this function.) */
		p_ctrl->loop_restart = 1;
		p_ctrl->calibrate.temperature_int_ota = 0;	/*@ 0x576 @0x1e8c */
		bosa_dualloop_ctrl ( p_ctrl );
	}

	/*@ (the measurement mode is set to NONE by the unconditional optic_state_set(RESET) at the top,
	   as in 7.5.1 — #FAITHFUL-999zzzzzzzzzzj1 C3 replaced the inline W45 store that stood here) */
	/*@ #FAITHFUL-999zzzzzzzzzze4 (B13): the macro is gone; the enum member is the same
	   value (0) and the same emitted store. Kept only so the surviving field is
	   deterministic — nothing reads it any more. */
	p_ctrl->config.run_mode = OPTIC_RUNMODE_STANDARD;
	p_ctrl->config.debug_mode = false;

	p_ctrl->calibrate.powerlevel = OPTIC_POWERLEVEL_0;
	p_ctrl->calibrate.auto_powerlevel = OPTIC_POWERLEVEL_0;

	p_ctrl->calibrate.stable[0]              = false;
	p_ctrl->calibrate.stable[1]              = false;
	/*@ (the gain_correct seeds moved into the first_start ratio loop below — #FAITHFUL-999zzzzzzzzzzj1 C1) */
	p_ctrl->calibrate.digit_codeword_p0      = 0;
	p_ctrl->calibrate.digit_codeword_p1      = 0;
	/*@ 999y — THE FIVE MPD TRIMMING FLAGS SEED TO **1**, NOT 0, AND UNCONDITIONALLY.
	   Three of the five are read as booleans in the oracle (`beqz` @0xb534 on 0x5b8,
	   @0xae14 on 0x5c8, @0x5728 on 0x5cc), so a .bss 0 would invert three live gates —
	   i.e. it would silently select the NEW calibration behaviour everywhere stock selects
	   the OLD one.  Placed here, outside any `first_start` arm, because optic_ctrl_reset
	   ALWAYS runs while the init paths that could seed them can abort early (#194/r156
	   proved optic_bosa_init aborts and returns -4002). */
	p_ctrl->calibrate.p0_gain_cal            = 1;
	p_ctrl->calibrate.p1_gain_cal            = 1;
	p_ctrl->calibrate.tia_offset_cal         = 1;
	p_ctrl->calibrate.p1_delta_offset        = 1;
	p_ctrl->calibrate.p0_mpdxt_cal           = 1;
	/*@ 7.5.1 optic_ctrl_reset zeroes 0x5b0/0x5b2/0x5b4/0x5b6/0x548/0x54a as SIX
	   consecutive `sh $zero` (@0x1eb0-0x1ec4) — which is also what proves they are
	   [2]-element arrays. The first two are digit_codeword_p0/p1 above. */
	p_ctrl->calibrate.mpd_actual_p0          = 0;
	p_ctrl->calibrate.mpd_actual_p1          = 0;
	p_ctrl->calibrate.variation_p0           = 0;
	p_ctrl->calibrate.variation_p1           = 0;
	p_ctrl->calibrate.dbias                  = 0;
	p_ctrl->calibrate.dmod                   = 0;
	p_ctrl->calibrate.vapd_target            = 0;
	/*@ #FAITHFUL-PORT(999zzzzzzzz7 / F6): oracle @0x1f20 `sh $zero,0x90e($16)` — 33
	   instructions after the @0x1ed0 that zeroes 0x5ac just above. Both belong to the DC/DC
	   APD adaptation loop's reset, and ours could not be reset at all while it was a
	   function static. */
	p_ctrl->vapd_regulation_strikes          = 0;
	/*@ 999zzzzzzzzzzl92: oracle @0x1f24 `sh $zero,0x910($16)`, right after the strike clear */
	p_ctrl->apd_temp_index_old               = 0;
	p_ctrl->calibrate.thresh_current_los     = 0;
	p_ctrl->calibrate.thresh_current_ovl     = 0;
	p_ctrl->calibrate.thresh_voltage_los     = 0;
	p_ctrl->calibrate.thresh_voltage_ovl     = 0;

	p_ctrl->calibrate.abias_average          = 0;
	p_ctrl->calibrate.amod_average           = 0;

	/*@ #FAITHFUL-999zzzzzzzzzzd9: 7.5.1 optic_ctrl_reset @0x1ee4 `sh $zero,0x578($16)' --
	   calibrate.temperature_ext is cleared on EVERY reset, and we never cleared it at all.
	   ⚠ THE PLACEMENT IS THE POINT, and it is the same argument as the @0x1ea0 debug-mode flag
	   two blocks up: @0x1ee4 sits ABOVE the first_start test at @0x1f30 (`beqz $18,0x2064'), so
	   the store is UNCONDITIONAL. Personally re-verified over 0x1ed4..0x1f44 -- the oracle zeroes
	   0x570/0x572/0x574/0x576/0x578/0x57a/0x57c/0x57e/0x580/0x582 (`sh') and 0x584 (`sw') as one
	   straight run, and only THEN branches on first_start.
	   #FAITHFUL-999zzzzzzzzzzh9 (W359 §2.2, §5; TASKS #413) closes the residual this paragraph used to state: the
	   rest of the run -- 0x570 (temperature_int_nom), 0x572, 0x574, 0x576 and 0x582 -- is cleared
	   below, in the oracle's order.  The servo decode it waited for is W359 §5: no reader of
	   0x574 or 0x576 tests either for 0 (both are plain values); with 0x576 = 0 the first
	   dual/single-loop pass after the reset runs optic_mpd_ota_calibration once and re-latches it,
	   which the oracle arms deliberately (its mode-2 arm above clears 0x576 too).  NOT in the run,
	   and therefore NOT here: temp_measure (0x8fc -- optic_mm_init only) and the *_prev pair
	   (0x592 / 0x596). */
	p_ctrl->calibrate.temperature_int_nom    = 0;	/*@ 0x570 @0x1edc */
	p_ctrl->calibrate.temperature_ext_nom    = 0;	/*@ 0x572 @0x1ee0 */
	p_ctrl->calibrate.temperature_ext        = 0;	/*@ 0x578 @0x1ee4 */
	p_ctrl->calibrate.temperature_int        = 0;	/*@ 0x574 @0x1ee8 */
	p_ctrl->calibrate.temperature_int_ota    = 0;	/*@ 0x576 @0x1eec */

	p_ctrl->calibrate.meas_voltage_1490_rssi = 0;
	p_ctrl->calibrate.meas_current_1490_rssi = 0;
	p_ctrl->calibrate.meas_voltage_1550_rf   = 0;
	p_ctrl->calibrate.meas_voltage_1550_rssi = 0;

	p_ctrl->calibrate.meas_power_1490_rssi   = 0;	/*@ 0x584 @0x1f00 (sw) */
	optic_rx_power_measured                  = false;	/*@ #FAITHFUL-FIX(rx alarm on a measured power) */
	p_ctrl->calibrate.meas_voltage_ddmi      = 0;	/*@ 0x582 @0x1f04 */

	p_ctrl->calibrate.dualloop_control =       2; /* P0 + P1 in parallel */

	/*@ 7.5.1 optic_ctrl_reset @0x1ea0 `sw $zero, 0x77c($16)` -- the calibration
	   DEBUG-MODE flag, cleared on EVERY reset. #192, patch 997.
	   ⚠ THE PLACEMENT IS THE POINT: @0x1ea0 sits BELOW the first_start test at
	     @0x1f30 (`beqz $18,0x2064`, $18 = the a1 first_start argument saved at
	     @0x1dfc), so this store is UNCONDITIONAL -- unlike temp_ref @0x1f38, which really
	     is deep-only. Putting it in the deep block would leave debug mode latched across
	     a re-init. (This used to say the three pin bytes @0x1f28 are first-start-only too;
	     they are NOT — see #FAITHFUL-FIX(tx pins survive shallow reset) below.)
	   ⭐ AND THAT REQUIREMENT WAS ALREADY MET, which is why patch 998 removed the store
	     997 added here: `p_ctrl->config.debug_mode = false` above is the same flag, and it
	     already sits ABOVE the first_start test -- so the oracle's unconditional @0x1ea0
	     semantics were correct before either patch. See the note at the tail of
	     struct optic_control in drv_optic_common.h. */

	if (init == true) {		/*@ `beqz $18' @0x1f30 — a1 itself, no latch */
		for (i=0; i<OPTIC_CONFIGTYPE_MAX; i++)
			p_ctrl->state.config_read[i] = false;
		for (i=OPTIC_TABLETYPE_INTERN_MIN;
		     i<=OPTIC_TABLETYPE_INTERN_MAX; i++)
			p_ctrl->state.table_read[i-OPTIC_TABLETYPE_INTERN_MIN] =
									false;
		for (i=0; i<OPTIC_TEMPERATURE_HISTORY_DEPTH; i++) {
			p_ctrl->state.temperatures[i].timestamp = 0;
		}
		p_ctrl->state.index_temperature = 0;

		/* timestamp offset configured by goi_cfg_set and doublechecked
		   against ibias/imod table age values */
		p_ctrl->calibrate.timestamp = 0;

		/*@ #190 / patch 850 -- oracle `optic_ctrl_reset` @0x1f38:
		       addiu $2, $zero, 0x12c   ; 300
		       sh    $2, 0x5e2($16)     ; optic_control+0x5e2 == config.temp_ref
		   300 K = 27 C, the room-temperature reference every pre-RUN path uses in
		   place of a measurement that has not been taken yet.
		   ⭐⭐ THREE COMMENTS IN THIS TREE SAY temp_ref "HAS NO 7.5.1 WRITER", AND
		   THAT IS TRUE ONLY OF THE WIRE. goi_cfg_set's usage[] has 15 inputs and
		   temp_ref is not one of them -- but optic_ctrl_reset writes it
		   INTERNALLY, and optic_bosa_init (@0xf660), optic_mpd_loopmode (@0xce84)
		   and optic_dcdc_apd_update (@0x12be0) all read it. Four accessors total,
		   enumerated with `./ctx_access.py 0x5e2 --optic`.
		   Leaving it 0 is what made goi_init_ctrl's
		   `temperature_ext = temp_ref << SHIFT` seed 0, which is the direct cause
		   of `optic_bosa_init/optic_dcdc_apd_update: -4008` at 64.8 s and of the
		   r131 `temp_ext_corr=0 outside extcorr range [223..423]` line.
		   ⇒ AN ABSENT WIRE FIELD IS NOT AN ABSENT FIELD. Look for an internal
		     writer before concluding a config field is dead. */
		p_ctrl->config.temp_ref = 300;

		/*@ #FAITHFUL-FIX(tx pins survive shallow reset) — DEVIATIONS §C (999zzzzzzzzzzl993,
		   V1 item 3, W599 §0x1df4 difference 1). 7.5.1 stores 0xFF (`addiu $3,$zero,-0x1`
		   @0x1e9c) to tx_fault_pin 0x778 @0x1f28 and tx_disable_pin 0x779 @0x1f2c ABOVE the
		   deep test, and to tx_disable_irq 0x77a @0x1f34 in the DELAY SLOT of `beqz $18`
		   @0x1f30 — i.e. on EVERY reset, deep or shallow. After a shallow reset (goi_init_ctrl
		   in states 8/9; optic_mode_set with a mode already set) stock therefore IGNORES the
		   host's TX_DISABLE until userland re-issues optic_pin_cfg_set: optic_isr_tx_disable
		   drops every edge (pin 0xff), optic_bosa_tx_enable skips its gpio check and
		   optic_state_set(9) switches the predriver on unconditionally — while the GPIO and its
		   IRQ stay requested. That is an SFP-MSA laser-control bug (orchestrator decision
		   2026-09-27): ours forgets the pins on a DEEP reset only. (This comment used to call
		   the oracle's stores first-start-only; V1 refuted that.)
		   THE VALUE IS THE POINT: 0 would mean "GPIO 0" and every reader would try to claim it. */
		p_ctrl->tx_fault_pin   = OPTIC_PIN_UNUSED;
		p_ctrl->tx_disable_pin = OPTIC_PIN_UNUSED;
		p_ctrl->tx_disable_irq = OPTIC_PIN_UNUSED;

		p_ctrl->config.fcsi.gvs = 0;               /* use reset value */
		p_ctrl->calibrate.rx_offset = 0;

		for (i=OPTIC_POWERLEVEL_0; i<OPTIC_POWERLEVEL_MAX; i++) {
			/* set to 0 to use reset value -
			   if no fcsi config follows */
			p_ctrl->config.fcsi.dd_loadn[i] = 0;
			p_ctrl->config.fcsi.dd_bias_en[i] = 0;
			p_ctrl->config.fcsi.dd_loadp[i] = 0;
			p_ctrl->config.fcsi.dd_cm_load[i] = 0;
			p_ctrl->config.fcsi.bd_loadn[i] = 0;
			p_ctrl->config.fcsi.bd_bias_en[i] = 0;
			p_ctrl->config.fcsi.bd_loadp[i] = 0;
			p_ctrl->config.fcsi.bd_cm_load[i] = 0;
		}

		/*@ 7.5.1 optic_ctrl_reset @0x1fb4-0x2000 -- seed the coarse/fine ratio
		   arrays. #192, patch 997.
		       addiu $4,$zero,0x14 ; addiu $5,$zero,0x9
		       jal   optic_shift_u32          ; @0x1fbc
		       addiu $6,$sp,0x10              ; delay slot: the err out-param
		       move  $3,$2 ; lw $2,0x10($sp) ; bnez $2,0x211c   <- early return
		       andi  $2,$3,0xffff             ; the seed, 16-bit
		   then a 3-iteration loop storing that seed to 0x514/0x51a/0x520 and 0x800
		   to 0x526/0x52c.
		   ⭐ 0x211c IS THE FUNCTION EPILOGUE and $2 still holds the out-param at
		     that point, so the oracle RETURNS the helper's error verbatim. Ours does
		     the same rather than swallowing it -- 20 << 9 = 10240 cannot overflow, so
		     the arm is unreachable, but the propagation is free and the next reader
		     should not have to re-derive that it was deliberate.
		   ⭐ ALL THREE ARRAYS ARE SEEDED, which is what the oracle does: the loop
		     stores the SAME 10240 to 0x514[i], 0x51a[i] AND 0x520[i].  0x51a/0x520 are
		     calibrate.ratio_p0 / ratio_p1 on our side, and since 999x they are REAL
		     uint16_t[OPTIC_POWERLEVEL_MAX] arrays seeded by the same loop -- so all three
		     of the oracle's 3 stores are now reproduced literally, not approximated by one
		     assignment each.
		     0x526/0x52c (seeded to 0x800 = 1.0) are a different pair -- the
		     gain-correction factors (cal_gain_correction_get, optic_target_level_find).
		     999w gave them their real shape: calibrate.gain_correct_p0/p1 are now
		     uint16_t[OPTIC_POWERLEVEL_MAX], indexed by calibrate.powerlevel exactly as
		     the oracle indexes them, and ALL THREE slots of each are seeded above.
		     ⚠ This comment previously said they had "no counterpart in this struct".
		       That was false from the moment the scalars existed 260 lines above; the
		       true statement had always been the narrower one -- no ARRAY counterpart,
		       and only slot [0] seeded.  Reading the broad claim as "we do not have this
		       state" is the same trap as temp_ref's "no wire writer" being read as "no
		       writer" (#190).
		   🔴 #198, patch 999h.  THE SEED IS THE ORACLE'S: optic_ctrl_reset computes
		     optic_shift_u32(0x14, 9) (@0x1fb4-0x1fbc) and stores it to 0x514[i], 0x51a[i] and
		     0x520[i] (@0x1fe8-0x1ff0), i.e. coarse_fine_ratio_mpd / ratio_p0 / ratio_p1.
		     The reason first written here was a live 0/0 divide TRAP in optic_mpd_offset_cancel,
		     with the two optic_bosa_init writers as the path an early abort skipped. All three
		     premises have expired: optic_mpd_offset_cancel is deleted (999zzzzzzzzzze7; no
		     oracle symbol), the two optic_bosa_init writers are deleted (999i), and the kernel
		     builds with -mno-check-zero-division (arch/mips/Makefile:65; our mod_optic.ko has no
		     `teq'), so a 0 divisor would give an unpredictable quotient, not a trap. What stays
		     true: a ratio read before any calibration writes one sees this seed, not 0.
		     ⚠ Checked before changing it: NOTHING treats 0 as a "not yet calibrated"
		       sentinel -- there is no `ratio_p0/ratio_p1 == 0` test anywhere in the
		       tree -- so a non-zero default cannot flip an existing branch.  And the
		       writers still overwrite it, so 10240 is a DEFAULT, not a new constant. */
		ratio_seed = optic_shift_u32 ( 0x14, 9, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		/*@ 999x — ONE loop over all three arrays, which is what the oracle emits: the
		   same computed seed to 0x514[i], 0x51a[i] and 0x520[i] (`sh $2,0x51a($3)`
		   @0x1fec, `sh $2,0x520($3)` @0x1ff0).  ratio_p0/ratio_p1 used to be scalars, so
		   only slot [0] was ever seeded and a powerlevel change would have read an
		   uninitialised 0 straight into a DIVISOR (drv_optic_mpd.c:726 divides by it) —
		   the #198 failure mode exactly, one array along. */
		for (i=OPTIC_POWERLEVEL_0; i<OPTIC_POWERLEVEL_MAX; i++) {
			p_ctrl->coarse_fine_ratio_mpd[i] =
						(uint16_t) ratio_seed;
			p_ctrl->calibrate.ratio_p0[i] = (uint16_t) ratio_seed;
			p_ctrl->calibrate.ratio_p1[i] = (uint16_t) ratio_seed;
			/*@ 999w + #FAITHFUL-999zzzzzzzzzzj1 C1 (W388/W394): the same 0x800 to 0x526[i] and 0x52c[i]
			   (`sh $5,0x526/0x52c($3)' @0x1ff4/0x1ff8) — IN THIS DEEP-reset loop, behind `beqz $18'
			   @0x1f30, not on every reset. All three slots, so a powerlevel change never reads an
			   unseeded 0 into optic_calc_codeword's gain term (the first reset is always deep). */
			p_ctrl->calibrate.gain_correct_p0[i] =
				(1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR);
			p_ctrl->calibrate.gain_correct_p1[i] =
				(1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR);
		}

		/** pre init */

		/* deactivate clocks, debug why this does stall!! */
		/*
		ret = optic_ll_sys_gpon_clockdisable();
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_sys_gpon_clockenable: %d",
					ret);
		}
		*/
		/* start pll */
		ret = optic_ll_pll_calibrate();
		if (ret != OPTIC_STATUS_PLL_LOCKED) {
			OPTIC_DEBUG_ERR(" PLL not locked, error code = %d",
					ret);
		}

		/* read chip version */
		ret = optic_ll_status_chip_get ( &chip_version );
		if (ret != OPTIC_STATUS_OK) {
			/*@ 999zzzzzzzzzzl993, W599 §0x1df4 (3): 7.5.1's format and argument ($LC21 +
			   .rodata "optic_ctrl_reset", @0x2040-0x2058) — ours lacked the "()". Returns
			   before the mode commit, as @0x205c/0x2060 does. */
		 	OPTIC_DEBUG_ERR("%s/optic_ll_status_chip_get(): %d",
		 			"optic_ctrl_reset", ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	}

	/*@ #FAITHFUL-999zzzzzzzzzzj1 C4 (W388/W394): 7.5.1's tail is irq_set(old, 0) when a mode was set
	   (@0x2070), pll_start(new) (@0x2078), then fcsi_init(new) ONLY IF THE MODE CHANGED (`beq 0x5fc,$17'
	   @0x20a0 skips it) — no fcsi_init(NOMODE) at all. Ours used to rewrite the whole FCSI analog table
	   (NOMODE, then the mode's) on every reset, same-mode ones included. */
	if (p_ctrl->config.mode != OPTIC_NOMODE)		/*@ old mode, @0x2064-0x2070 */
		optic_irq_set ( p_ctrl->config.mode, OPTIC_DISABLE );

	/* activate PLL OMU/BOSA */
	ret = optic_ll_pll_start( new_mode );			/*@ @0x2078 */
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_pll_start: %d",
				ret);
	}

	/* init FCSI */
	if (p_ctrl->config.mode != new_mode) {			/*@ @0x209c/0x20a0 */
		ret = optic_ll_fcsi_init ( new_mode );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_fcsi_init: %d",
					ret);
		}
	}

	/*@ 999zzzzzzzzzzl993: the mode commit, at 7.5.1's position (`sw $17,0x5fc` @0x20cc) */
	p_ctrl->config.mode = new_mode;

	/* deep reset */
	if (init == true) {					/*@ `beqz $18' @0x20d0 */
		/*@ #FAITHFUL-999zzzzzzzzzzh1 (W329 O1-§10): ORACLE optic_ctrl_reset @0x1df4, first_start arm -- `jal optic_udelay`
		   @0x20d8 with `addiu $4,$zero,0x1f4` (500 us) BEFORE optic_ll_sys_gpon_clockenable @0x20e0, and
		   again @0x2104 (a0 = 0x1f4) AFTER it, before optic_state_set(INIT) @0x2110; the error print sits
		   between the two delays, not around them. Ours enabled the GPON clock domain straight after the
		   FCSI init burst and entered STATE_INIT with no settle at all. Process context, no lock held. */
		optic_udelay(500);
		/* activate clocks */
		ret = optic_ll_sys_gpon_clockenable();
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_sys_gpon_clockenable: %d",
					ret);
		}
		optic_udelay(500);

		ret = optic_state_set ( p_ctrl, OPTIC_STATE_INIT );
		if (ret != OPTIC_STATUS_OK)
			OPTIC_DEBUG_ERR("optic_state_set: %d", ret);
	}
	/*@ (no state_set on the shallow path: RESET was recorded at the top — #FAITHFUL-999zzzzzzzzzzj1 C3) */

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_temperature_store ( struct optic_control *p_ctrl )
{
	uint8_t index = p_ctrl->state.index_temperature;

	if (index >= OPTIC_TEMPERATURE_HISTORY_DEPTH)
		index = 0;

#if defined(LINUX) && defined (__KERNEL__) && !defined(OPTIC_SIMULATION)
	p_ctrl->state.temperatures[index].timestamp = jiffies;
#else
	p_ctrl->state.temperatures[index].timestamp =
						p_ctrl->calibrate.timestamp;
#endif
	p_ctrl->state.temperatures[index].temp_int =
		optic_shift_temp_back (p_ctrl->calibrate.temperature_int);
	p_ctrl->state.temperatures[index].temp_ext =
		optic_shift_temp_back (p_ctrl->calibrate.temperature_ext);

	p_ctrl->state.index_temperature = index+1;

	return OPTIC_STATUS_OK;
}

void optic_timer_measure ( struct optic_control *p_ctrl )
{
#ifdef OPTIC_LIBRARY
	IFXOS_ThreadParams_t param;

	/* poll measurements threads */
	param.nArg1 = (int)p_ctrl;
	optic_thread_measure (&param);
#else
	IFXOS_EventWakeUp ( &p_ctrl->event_measure );
#endif
	/* reload timer */
	if (p_ctrl->state.current_state == OPTIC_STATE_CALIBRATE)
		optic_timer_start ( OPTIC_TIMER_ID_MEASURE,
				    OPTIC_TIMER_MEASURE_CALIBRATION);
	else
		optic_timer_start ( OPTIC_TIMER_ID_MEASURE,
				    p_ctrl->mm_interval);
}

int optic_context_init ( void *ctrl, uint8_t nr )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	char buffer[8];

	/*@ #FAITHFUL-FIX(optic exit pin release) — DEVIATIONS §C (W1436 part DF item 4): no pin and no interrupt held from
	   the start. 7.5.1 leaves the three bytes 0 (optic_init's memset @0x240; neither optic_init nor this function stores
	   ctrl+0x778/0x779/0x77a) until the first DEEP optic_ctrl_reset — and 0 reads as "GPIO 0 / IRQ 0 held". The module's
	   teardown now always releases what these bytes name, so they must name nothing until a pin is claimed. */
	p_ctrl->tx_fault_pin   = OPTIC_PIN_UNUSED;
	p_ctrl->tx_disable_pin = OPTIC_PIN_UNUSED;
	p_ctrl->tx_disable_irq = OPTIC_PIN_UNUSED;

	if (IFXOS_MutexInit ( &p_ctrl->list_lock ) != IFX_SUCCESS) {
		OPTIC_DEBUG_ERR("can't init list_lock mutex %d", nr);
		return -1;
	}

	/* init worker thread */
	sprintf(buffer, "ow/%d",nr);
	p_ctrl->worker_run = true;
	p_ctrl->config.mode = OPTIC_NOMODE;
	p_ctrl->mm_interval = OPTIC_TIMER_MEASURE;
#ifndef OPTIC_LIBRARY
	if ((IFXOS_EventInit ( &p_ctrl->event_worker) != IFX_SUCCESS ) ||
	    (IFXOS_ThreadInit ( &p_ctrl->thread_ctx_worker, buffer,
			        optic_thread_worker,
				OPTIC_WORKER_THREAD_STACK_SIZE,
				OPTIC_WORKER_THREAD_PRIO,
				(ulong_t) p_ctrl, 0 ) != IFX_SUCCESS)) {
		OPTIC_DEBUG_ERR("can't start worker thread %s", buffer);
		return -1;
	}

	/* init worker thread message fifo */
	sprintf(buffer, "of/%d", nr);
	if (optic_fifo_init ( &p_ctrl->fifo_worker, buffer, OPTIC_FIFO_SIZE ) != 0) {
		OPTIC_DEBUG_ERR("can't init fifo %s", buffer);
		return -1;
	}
	p_ctrl->fifo_worker.enable = true;

	/* init measurement wake up event and measure thread */
	sprintf(buffer, "om/%d", nr);
	p_ctrl->measure_run = true;

	if ((IFXOS_EventInit ( &p_ctrl->event_measure ) != IFX_SUCCESS ) ||
	    (IFXOS_ThreadInit ( &p_ctrl->thread_ctx_measure, buffer,
				optic_thread_measure,
				OPTIC_MEASURE_THREAD_STACK_SIZE,
				OPTIC_MEASURE_THREAD_PRIO,
				(ulong_t) p_ctrl, 0 ) != IFX_SUCCESS)) {
		OPTIC_DEBUG_ERR("can't start measurement thread %s", buffer);
		return -1;
	}
	if (IFXOS_MutexInit ( &p_ctrl->access.dac_lock ) != IFX_SUCCESS) {
		OPTIC_DEBUG_ERR("can't init dac_lock mutex %d", nr);
		return -1;
	}
	if (IFXOS_MutexInit ( &p_ctrl->access.table_lock ) != IFX_SUCCESS) {
		OPTIC_DEBUG_ERR("can't init table_lock mutex %d", nr);
		return -1;
	}
#endif
	/*@ #FAITHFUL-PORT(473 omu defaults) — 999zzzzzzzzzzl91, W600 §0x243c: 7.5.1's successful tail
	   seeds the OMU configuration @0x2604-0x2618 (`sw 1,0x724` · `sb 2,0x728` · `sb 20,0x72a` ·
	   `sb 20,0x72b` · `sw 1,0x72c`), so omu_cfg_get reads {1,2,20,20,1} and optic_omu_init
	   programs these until userland sets its own. Ours left them 0 (.bss).
	   ⚠ avail = 1 means the teardown paths free GPIO 2 in BOSA mode too — see
	   #FAITHFUL-DEVIATION(sd gpio unclaimed free) in optic_ll_gpio_exit. */
	p_ctrl->config.omu.signal_detect_avail = 1;
	p_ctrl->config.omu.signal_detect_port = 2;
	p_ctrl->config.omu.threshold_lol_set = 20;
	p_ctrl->config.omu.threshold_lol_clear = 20;
	p_ctrl->config.omu.laser_enable_single_ended = 1;
	return 0;
}

/*
   see header
*/
int optic_context_free ( void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
#ifndef OPTIC_LIBRARY
	struct optic_device *p_dev, *p_delete;
	/*@ #FAITHFUL-999zzzzzzzzzze8: non-zero test on the widened u32 field. */
	if (p_ctrl->config.omu.signal_detect_avail != 0)
		optic_ll_gpio_exit ( p_ctrl->config.omu.signal_detect_port );

	/*@ 🔴 999zzzzzz6 (b) — THE TX_DISABLE IRQ AND THE TX_DISABLE/TX_FAULT GPIOs WERE NEVER
	   RELEASED AT TEARDOWN. `optic_pin_cfg_set' is the ONLY thing in either module that frees
	   them, and we called it from nowhere but ioctl slot 3; this teardown released only the OMU
	   signal-detect pin above.
	   ORACLE, `optic_context_free' @0x2638 — the call and BOTH its arguments:
	       2638  lui   $3, %hi(.rodata)  / 263c addiu $2, $3, 0xd0
	       2640  lwl   $5, 0x4($2)       / 2664 lwr $5, 0x7($2)
	       2644  lwl   $6, 0xd0($3)      / 2660 lwr $6, 0x3($2)
	       2670  sw    $6, 0x18($sp)     / 2674 sw $5, 0x1c($sp)   the param, ON THE STACK
	       2678  beqz  $2, 0x2688        ctrl->u32@0x724 == 0 -> skip the OMU gpio_free
	       267c  lw    $16, 0x10($4)     DELAY SLOT, so it runs on BOTH paths
	       268c  jal   optic_pin_cfg_set
	       2690  move  $4, $16           DELAY SLOT: a0
	   ⭐ BOTH ARGUMENTS ARE NOW DATA, WHICH IS WHAT UNBLOCKED THIS ROW:
	     · a1 is a SYNTHESISED `{UNUSED, UNUSED}' release — `.rodata+0xd0' reads
	       `00 00 00 ff 00 00 00 ff', i.e. two big-endian u32 `OPTIC_PIN_UNUSED' (255), read
	       through `lwl`/`lwr` because `struct optic_pin_config' is `__PACKED__'.
	     · a0 is `ctrl->p_dev_head' (`lw 0x10($4)'), and `p_dev_head' sits at offset 0x10 in OUR
	       `optic_control' too — checked against our own DWARF, not assumed.
	   ⚠ ORDER IS LOAD-BEARING AND THIS IS THE ORACLE'S: gpio_free (conditional) →
	     pin_cfg_set → `optic_ll_int_all_set' → `optic_irq_set'. Inside `optic_pin_cfg_set' the
	     REMOVE path frees the IRQ BEFORE its GPIO on purpose; the reverse order leaves a live IRQ
	     on a freed GPIO.
	   🔴 #FAITHFUL-FIX(optic exit pin release) — DEVIATIONS §C (W1436 part DF item 4, found by the outside review).
	     7.5.1's a0 is the device-list HEAD, passed unconditionally, and optic_pin_cfg_set's first load is
	     p_dev->p_ctrl (@0x12de4 `lw $16,0x1460($4)'). At an rmmod the list is EMPTY — optic_fops.owner is the
	     module, so the module cannot go while a /dev/optic file is open, and every release unlinks its device —
	     so stock loads from NULL+0x1460 there and never reaches its pin release. Ours guarded on the head until
	     r686, which skipped the release in exactly that case: the TX_DISABLE / TX_FAULT GPIOs stayed claimed
	     and the TX_DISABLE interrupt stayed requested with its handler in the freed module (our bring-up
	     configures both pins). Ours now releases through the CONTROL itself — the same `{UNUSED, UNUSED}' arms,
	     the IRQ before its GPIO, in 7.5.1's position. */
	{
		struct optic_pin_config release;

		release.tx_disable_pin = OPTIC_PIN_UNUSED;
		release.tx_fault_pin   = OPTIC_PIN_UNUSED;
		(void) optic_pin_cfg_ctrl_set ( p_ctrl, &release );
	}

	optic_ll_int_all_set ( OPTIC_DISABLE );

	optic_irq_set ( p_ctrl->config.mode, OPTIC_DISABLE );
#endif

	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj7), W404 CAL-19: the temperature tables are freed at the END now. The
	   oracle frees them here (`jal IFXOS_MemFree' @0x26b4/0x26c8), before optic_timer_stop and both
	   IFXOS_ThreadDelete calls — while the worker is still draining queued servo / state-change requests
	   that index them. DEVIATIONS §C `optic reload safety`. */

#ifndef OPTIC_LIBRARY
	/* delete measurement timer */
	optic_timer_stop (OPTIC_TIMER_ID_MEASURE);
	/* delete apd adaption timer */
	optic_timer_stop (OPTIC_TIMER_ID_APD_ADAPT);

	/* delete worker thread */
	p_ctrl->worker_run = false;
	optic_fifo_write ( &(p_ctrl->event_worker), &(p_ctrl->fifo_worker),
	                   OPTIC_FIFO_EXIT, NULL, 0 );
	IFXOS_ThreadDelete ( &p_ctrl->thread_ctx_worker, 1000 );
	IFXOS_EventDelete ( &p_ctrl->event_worker );

	/* delete worker thread message fifo */
	optic_fifo_delete ( &p_ctrl->fifo_worker );

	/* delete measurement wake up event and measure thread */
	p_ctrl->measure_run = false;
	IFXOS_EventWakeUp ( &p_ctrl->event_measure );
	IFXOS_ThreadDelete ( &p_ctrl->thread_ctx_measure, 1000 );
	IFXOS_EventDelete ( &p_ctrl->event_measure );

	IFXOS_EventDelete ( &p_ctrl->calibrate.measurement.ocal.event_measure );

	if (IFXOS_MutexGet(&p_ctrl->list_lock) == IFX_SUCCESS) {
		p_dev = p_ctrl->p_dev_head;
		while (p_dev) {
			p_delete = p_dev;
			p_dev = p_dev->p_next;
			optic_device_close ( p_delete );
		}
		IFXOS_MutexRelease ( &p_ctrl->list_lock );
	}

	IFXOS_MutexDelete ( &p_ctrl->list_lock );
	IFXOS_MutexDelete ( &p_ctrl->access.dac_lock );
	IFXOS_MutexDelete ( &p_ctrl->access.table_lock );
#endif
	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj7): nothing that reads them runs any more. */
	if (p_ctrl->table_temperature_corr != NULL)
		IFXOS_MemFree(p_ctrl->table_temperature_corr);
	p_ctrl->table_temperature_corr = NULL;
	if (p_ctrl->table_temperature_nom != NULL)
		IFXOS_MemFree(p_ctrl->table_temperature_nom);
	p_ctrl->table_temperature_nom = NULL;
	return 0;
}

/******************************************************************************/

const struct optic_entry optic_function_table[OPTIC_MAX] = {
/*  0 */  TE1in  (FIO_OPTIC_REGISTER_SET,       sizeof(struct optic_reg_set),
						optic_register_set),
/*  1 */  TE2    (FIO_OPTIC_REGISTER_GET,       sizeof(struct optic_reg_get_in),
					        sizeof(struct optic_reg_get_out),
					    	optic_register_get),
#ifdef INCLUDE_DEBUG_SUPPORT
/*  2 */  TE1in  (FIO_OPTIC_DEBUGLEVEL_SET,     sizeof(struct optic_debuglevel),
						optic_debuglevel_set),
/*  3 */  TE1out (FIO_OPTIC_DEBUGLEVEL_GET,     sizeof(struct optic_debuglevel),
						optic_debuglevel_get),
#else
/*  2 */  TE0    (FIO_OPTIC_DEBUGLEVEL_SET,     NULL),
/*  3 */  TE0    (FIO_OPTIC_DEBUGLEVEL_GET,     NULL),
#endif
/*  4 */  TE1out (FIO_OPTIC_VERSION_GET,        sizeof(struct optic_versionstring),
 						optic_version_get),
/*  5 */  TE0    (FIO_OPTIC_RESET,              optic_reset),
/*  6 */  TE0    (FIO_OPTIC_RECONFIG,           optic_reconfig),
/*  7 */  TE1in  (FIO_OPTIC_MODE_SET,           sizeof(struct optic_mode),
						optic_mode_set),
/*  8 */  TE1in  (FIO_OPTIC_UNITTEST,           sizeof(struct optic_register),
						NULL)
};

/*@ ===================================================================
   7.5.1 NTR / DLL cross-module API (task #108, spec #68 §6)

   These four exist in the oracle SOLELY to be called from mod_onu: a jal-relocation
   sweep of the whole of mod_optic.ko finds ZERO intra-module callers for any of
   them, while each of their five LL helpers has exactly one caller (its own
   wrapper). So adding them cannot perturb mod_optic's own behaviour — the only
   thing they can change is what mod_onu is able to do, and mod_onu does not call
   them yet. Consumers land with the #68 onu-side wave.

   ✅ BOTH REGISTRATION SETTERS ARE NOW IN: optic_register_los_pin_update (oracle @0x12dac,
   `optic_ctrl[0x904] = fn`, landed with patch 690) and optic_register_laser_age_update
   (@0x12da0, `optic_ctrl[0x900] = fn`, patch 840). Their readers exist too —
   optic_check_rx_alarm @0x13650 `jalr`s the LOS one, optic_thread_measure @.text+0x49c `jalr`s
   the laser-age one — so neither is a hollow API.
   ⭐⭐ THE RULE THAT GOVERNED THE WAIT, AND IT IS THE DURABLE PART: a registration setter must
   not ship before its READER. Until patch 690 optic_check_rx_alarm was unported, so shipping
   the LOS setter would have given an API that silently never fires — the exact hollow-wrapper
   shape that cost this project weeks in #96. Decode the reader FIRST, every time.
   ⚠ And the converse trap, measured on 2026-08-10: once the reader landed, #108 still listed
   these as "missing optic_* imports" for weeks, because the missing piece had moved to the
   CONSUMER side (mod_onu never called the setter). An absent import can mean nothing REACHES
   the code rather than that the API was never mapped.
   =================================================================== */

/*@*
   Enable/disable the NTR clock output pin.

   7.5.1 ORACLE optic_ntr_enable @0x40 (32 B): tail-calls
   optic_ll_sys_gpon_ntr_output_enable(enable) and returns 0 unconditionally
   (`move $2, $zero` @0x54) — the LL return value is DISCARDED.
*/
enum optic_errorcode optic_ntr_enable ( const uint32_t enable )
{
	(void) optic_ll_sys_gpon_ntr_output_enable ( enable );

	return OPTIC_STATUS_OK;
}

/*@*
   Enable/disable the 8 kHz NTR clock output pin.

   7.5.1 ORACLE optic_ntr8k_enable @0x20 (32 B): same shape, ll_..._ntr8k_...,
   return 0 unconditionally (`move $2, $zero` @0x34).
*/
enum optic_errorcode optic_ntr8k_enable ( const uint32_t enable )
{
	(void) optic_ll_sys_gpon_ntr8k_output_enable ( enable );

	return OPTIC_STATUS_OK;
}

/*@*
   Select the NTR output frequency.

   7.5.1 ORACLE optic_ntr_freq_set @0x60 (36 B). ⚠ Unlike its two siblings this one
   DOES propagate failure, but it NORMALISES it rather than passing it through:
      74  sltu $2, $zero, $2   ; $2 = (ll_ret != 0)
      78  negu $2, $2          ; -> 0 or -1
   so the caller sees -1, never the LL's own -4014. Reproduced exactly; do not
   "improve" this into returning the real errorcode.
*/
enum optic_errorcode optic_ntr_freq_set ( const uint32_t freq )
{
	enum optic_errorcode ret;

	ret = optic_ll_sys_gpon_ntr_freq_set ( freq );

	return ( ret != OPTIC_STATUS_OK ) ? (enum optic_errorcode) -1
					  : OPTIC_STATUS_OK;
}

/*@*
   Enable/disable the DLL.

   7.5.1 ORACLE optic_dll_enable @0x84 (52 B):
      8c  sltiu $16, $4, 0x1        ; $16 = (enable == 0) = !enable
      94  jal   optic_ll_pll_dll_pd_enable   ; delay 98: move $4, $16
      9c  jal   optic_ll_pll_dll_rstn_enable ; delay a0: move $4, $16
      ac  move  $2, $zero
   BOTH helpers receive !enable (the `move $4,$16` sits in each jal's DELAY SLOT,
   so it is the argument, not a leftover). Combined with rstn_enable's own inverted
   polarity the net effect is:
      optic_dll_enable(1) -> DLL_PD cleared, DLL_RSTN set   (DLL running)
      optic_dll_enable(0) -> DLL_PD set,     DLL_RSTN clear (DLL held in reset)
   Both LL return values are discarded.
*/
enum optic_errorcode optic_dll_enable ( const uint32_t enable )
{
	uint32_t inv = ( enable == 0 ) ? 1 : 0;
#ifdef __KERNEL__
	unsigned long flags;

	/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W405 OR-03 / W418: both callees are bare lw/and|or/sw RMWs of
	   PMA+0x280 (oracle @0x15240/0x1525c, @0x15270/0x1528c). The pma_tx HARD IRQ clears
	   TX_RSTN|TX_PD|BFD_RSTN|BFD_PD in the same word (optic_ll_pll_rogue / _module_set(TX,
	   DISABLE)); an interrupt between the lw and the sw is undone by the stale sw, re-enabling
	   the transmitter the rogue-ONU arm just shut off. Same two writes, same order. */
	local_irq_save ( flags );
#endif

	(void) optic_ll_pll_dll_pd_enable ( inv );
	(void) optic_ll_pll_dll_rstn_enable ( inv );
#ifdef __KERNEL__
	local_irq_restore ( flags );
#endif

	return OPTIC_STATUS_OK;
}

/*! @} */

/*! @} */
