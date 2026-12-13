/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/*@ ⬜ DELIBERATELY EMPTY — #108 / patch 999zzr, 2026-08-18.

   OCTRLG IS mod_onu's REGISTER BLOCK ON 7.5.1, NOT mod_optic's. The oracle mod_optic contains no
   `octrlg` symbol, no `optic|octrlg` resource string, and no access to that address range at all;
   it obtains the laser-age counter by calling UP into mod_onu through the callback mod_onu
   registers via optic_register_laser_age_update (patches 840 + 999zza wired that whole contract).
   What was left behind was 918 lines of 4.5.0 scaffolding for reaching OCTRLG directly —
   this file, its header, and the 808-line `struct optic_reg_octrlg` register layout.

   ⚠ THE FILE IS EMPTIED RATHER THAN DELETED ON PURPOSE. A quilt patch that removes a file relies
   on `patch -E`'s empty-file behaviour, which is a property of the applier rather than of the
   patch; emptying is unconditional and reviewable in the diff. `drv_optic_ll_octrlg.o` is dropped
   from src/Kbuild in the same patch, so nothing here is compiled either way.
   ⚠ The include guard is kept so an accidental #include still compiles rather than erroring
   somewhere confusing.
   Spec: port_scoping/OCTRLG_OWNERSHIP_ORACLE_SPEC_2026-08-17.md (its Steps 1-5). */

#ifndef _drv_optic_reg_octrlg_h
#define _drv_optic_reg_octrlg_h
#endif /* _drv_optic_reg_octrlg_h */
