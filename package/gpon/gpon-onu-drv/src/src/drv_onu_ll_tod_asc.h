/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/*@ #FAITHFUL-999zzzzk9 (W261, task #351(c)): `onu_asc1_init' IS NO LONGER DECLARED HERE, in
   either arm.  The `#if' arm named the duplicate ASC1 unit that drv_onu_ll_tod_asc.c no
   longer contains; the `#else' arm was a `static inline ... { return 0; }' stub whose only
   caller was tod_init(), an edge the oracle's tod_init @0x672b0 does not have.  Both are
   gone, so this header now declares nothing at all -- kept as a file only so that the
   one `#include "drv_onu_ll_tod_asc.h"' that remains (drv_onu_gpe.c:98) stays valid. */

/*@ #FAITHFUL-999zzzzi7: `onu_asc1_puts` IS NO LONGER DECLARED HERE, in either arm.
   The oracle's copy (@0x678a0, 60 B, LOCAL FUNC) and the raw-MMIO putc it drives
   (anon@0x674a0, 192 B, no symbol) are ported as file-statics in drv_onu_gpe.c, beside the
   `onu_asc_init` that fills the `asc_cur_base` they write through and beside their only
   caller, the ToD thread.
   ⚠ THE `#else` ARM USED TO READ `static inline void onu_asc1_puts(const char *s) { };`.
   That empty body was not inlined away — the ToD thread takes its address as the
   ser_pin_mode 1 sink, so GCC emitted a real 8-byte no-op function. That was DEVIATIONS B18:
   a LIVE call site feeding a silent sink. */
