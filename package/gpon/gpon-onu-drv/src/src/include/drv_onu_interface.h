/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_interface.h
   This file holds the definitions needed for file I/O access.
*/
#ifndef _drv_onu_interface_h
#define _drv_onu_interface_h

#include "drv_onu_std_defs.h"

/** OMCI TCIX */
#define OMCI_TCIX 31

#ifndef _MKSTR_1
#define _MKSTR_1(x)    #x
#define _MKSTR(x)      _MKSTR_1(x)
#endif

/** \defgroup ONU_MAPI_REFERENCE ONU Driver Reference
    This chapter summarizes the function calls, separately for each of the
    hardware units that are involved.
   @{
*/

/** \defgroup ONU_COMMON Common Driver Interface

    This chapter describes the common driver interface.
   @{
*/

/** device name */
#define ONU_NAME               "onu"
#define DRV_IO_GPON_ONU        "/dev/onu"

/** driver version, major number */
#define ONU_VER_MAJOR            7
/** driver version, minor number */
#define ONU_VER_MINOR            5 
/** driver version, build number */
#define ONU_VER_STEP             1
/** driver version, package type */
#define ONU_VER_TYPE             0
/** driver version as string */
/*@ #FAITHFUL-PORT(999zzzzc8): THREE components, not four — `onu_version_get` returns this
   and the oracle hands userland the bare `7.5.1`. ONU_VER_TYPE stays DEFINED above:
   nothing else references it, and removing a define is a wider change than this needs. */
#define onu_ver_str        	_MKSTR(ONU_VER_MAJOR)"." \
				_MKSTR(ONU_VER_MINOR)"." \
				_MKSTR(ONU_VER_STEP)

#define ONU_VERSION(a,b,c) (((a) << 16) + ((b) << 8) + (c))
#define ONU_VERSION_CODE  \
	((ONU_VER_MAJOR << 16) + (ONU_VER_MINOR << 8) + ONU_VER_STEP)

/** driver version, what string */
/*@ 🔴 #FAITHFUL-PORT(999zzzzc8): THE DRIVER ANNOUNCED ITSELF AS 4.4.0.0 AND THE VERSION
   IOCTL RETURNED 4.4.0.0. Stock is 7.5.1.
   ⭐ MEASURED FROM THE ORACLE, BOTH FORMS, because 7.5.1 carries TWO different version strings
      and using the wrong one for the wrong consumer is the whole trap here:
        · A BARE, NUL-BOUNDED `7.5.1` (THREE components) in `.rodata.str1.4`. Referrers resolved
          by SYMBOL INDEX, not by immediate (~30 `$LC` names collide, so the immediate answers
          with confidence and answers wrong): mod_onu `$LC30` @+0xaf5c is used by
          **`onu_version_get`** (.rel.text+0x200a0/+0x200e0); in mod_optic the same form is used
          by `optic_version_get` and `optic_cli_version_info_get`.
        · The `@(#)` BANNER, which carries FOUR components:
          `Version 7.5.1.0 (c) Copyright 2017, Intel Corporation - Testpatch GPONSW-3406 v H05`.
      ⇒ VER_STR stays THREE components and the BANNER appends the `.0` itself. Making VER_STR
        four components would match the banner and silently hand userland `7.5.1.0` from the
        ioctl, which is NOT what stock returns.
   ⛔ WHY THIS IS NOT COSMETIC: we run the BYTE-IDENTICAL STOCK 7.5.1 uClibc userland (the
      "Huawei clone" strategy), so `onu version` / `optic version` / omcid were being told the
      driver is 4.x. A version a consumer may compare is ABI, not decoration.
   ⚠ SAFE TO CHANGE THE NUMBERS, and this was CHECKED rather than assumed: a grep for
      `ONU_VERSION_CODE`, `ONU_VERSION(` and every `*_VER_MAJOR/MINOR/STEP/TYPE` across BOTH
      package trees (excluding the definition block) finds **ZERO** uses outside these headers.
      Nothing is version-gated, so no conditional compiles differently.
   ⚠ And no overflow: the wire field is `char version[80]` and `7.5.1` is 5 bytes.
   ⚠ Ours also had a DOUBLED "(c)" ("Copyright (c) 2011"); the oracle has one. */
#define ONU_COPYRIGHT "(c) Copyright 2017, Intel Corporation - Testpatch GPONSW-3406 v H05"
#define ONU_WHAT_STR "@(#)FALC(tm) ON Base Driver, Version " onu_ver_str ".0" \
		     " "ONU_COPYRIGHT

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
#ifndef SWIG
int onu_init(void);
void onu_exit(void);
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
