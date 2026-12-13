/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_onu_debug_h
#define _drv_onu_debug_h

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_DEBUG_INTERNAL Debug Interface

   This chapter describes the internal debug interface.

   @{
*/
#ifdef EVENT_LOGGER_DEBUG
#define IFXOS_LIBRARY_USED
#include <el_log_macros.h>
#endif /* EVENT_LOGGER_DEBUG */

#if defined(WIN32)
#  define ONU_CRLF  "\r\n"
#else
#  define ONU_CRLF  "\n"
#endif

#undef IFXOS_CRLF
#define IFXOS_CRLF ONU_CRLF

#if defined(_DEBUG)
/** enable debug printouts */
#  define INCLUDE_DEBUG_SUPPORT
#endif

/** ONU Debug Levels */
enum onu_debug_level {
	/** Message */
	ONU_DBG_MSG,
	/** Warning */
	ONU_DBG_WRN,
	/** Error */
	ONU_DBG_ERR,
	/** Off */
	ONU_DBG_OFF
};

/** Debug message prefix */
#  define DEBUG_PREFIX        "[onu]"

/*@ #FAITHFUL-DEVIATION(print level info) — DEVIATIONS B44 (W684, 2026-10-04): an informational line 7.5.1 logs at ERR. Passed to
   onu_debug_print in place of ONU_DBG_ERR: GATED exactly like ERR (printed whenever an ERR line would be — the default
   onu_debug_lvl — and silent at OFF), LOGGED at KERN_INFO. Outside the enum on purpose: onu_debug_lvl (the ioctl's
   0..3) can never take this value. 0x12 = ERR | 0x10. */
#  define ONU_DBG_ERR_INFO    ((enum onu_debug_level)0x12)

#ifdef INCLUDE_DEBUG_SUPPORT
extern enum onu_debug_level onu_debug_lvl;

#  if defined(__GNUC__)
int onu_debug_print(const enum onu_debug_level level, const char *format, ...);
#  else
#    ifndef SWIG
int onu_debug_print_err(const char *format, ...);
int onu_debug_print_wrn(const char *format, ...);
int onu_debug_print_msg(const char *format, ...);
#    endif
#  endif

#  define DEBUG_ENABLE_ERR
#  define DEBUG_ENABLE_WRN
#  define DEBUG_ENABLE_MSG

#  ifdef __GNUC__
#     define ONU_DEBUG_ERR(fmt, args...) \
				onu_debug_print(ONU_DBG_ERR, fmt, ##args)
#     define ONU_DEBUG_WRN(fmt, args...) \
				onu_debug_print(ONU_DBG_WRN, fmt, ##args)
#     define ONU_DEBUG_MSG(fmt, args...) \
				onu_debug_print(ONU_DBG_MSG, fmt, ##args)
/*@ #FAITHFUL-DEVIATION(print level info): see ONU_DBG_ERR_INFO */
#     define ONU_DEBUG_ERR_INFO(fmt, args...) \
				onu_debug_print(ONU_DBG_ERR_INFO, fmt, ##args)
/*@ #FAITHFUL-PORT(W33) — 999zzzzzzzzz883, TASKS #477: 7.5.1's assertion print. Every rejected argument in the
   oracle is onu_debug_print(2, "%s [%d] : %s", "<function>", <line>, "<condition>") — e.g.
   gpe_token_bucket_shaper_cfg_set @0x24558-0x24584 ($LC1 "%s [%d] : %s", line 0xb2d, then -5); the outlined
   vlan_fid helpers 0x31078 / 0x310b8 / 0x31338 use the other unit's copy, $LC13 (same bytes). `fn' and `line'
   are the ORACLE's string and line literal (assert_print_map.py lists all 293), never __func__/__LINE__. */
#     define ONU_DEBUG_ASSERT751(fn, line, cond) \
				onu_debug_print(ONU_DBG_ERR, "%s [%d] : %s", fn, line, cond)
#  else				/* __GNUC__ */
#     ifdef DEBUG_ENABLE_ERR
#        define ONU_DEBUG_ERR   onu_debug_print_err
#     endif			/* DEBUG_ENABLE_ERR */
#     ifdef DEBUG_ENABLE_WRN
#        define ONU_DEBUG_WRN   onu_debug_print_wrn
#     endif			/* DEBUG_ENABLE_WRN */
#     ifdef DEBUG_ENABLE_MSG
#        define ONU_DEBUG_MSG   onu_debug_print_msg
#     endif			/* DEBUG_ENABLE_MSG */
#  endif			/* __GNUC__ */

#endif				/* INCLUDE_DEBUG_SUPPORT */

#ifndef STATIC
#if 1
#define STATIC static
#else
#define STATIC /**/
#endif
#endif

#ifndef ONU_DEBUG_ERR
#  if defined(__GNUC__)
#     define ONU_DEBUG_ERR(fmt, args...)   while(0){}
#  else
#     define ONU_DEBUG_ERR   {}
#  endif
#endif

#ifndef ONU_DEBUG_WRN
#  if defined(__GNUC__)
#     define ONU_DEBUG_WRN(fmt, args...)   while(0){}
#  else
#     define ONU_DEBUG_WRN   {}
#  endif
#endif

#ifndef ONU_DEBUG_ASSERT751
#  define ONU_DEBUG_ASSERT751(fn, line, cond)   while(0){}
#endif

#ifndef ONU_DEBUG_ERR_INFO
#  define ONU_DEBUG_ERR_INFO(fmt, args...)   while(0){}
#endif

#ifndef ONU_DEBUG_MSG
#  if defined(__GNUC__)
#     define ONU_DEBUG_MSG(fmt, args...)   while(0){}
#  else
#     define ONU_DEBUG_MSG   {}
#  endif
#endif

/*! @} */
/*! @} */

#endif
