/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifdef HAVE_CONFIG_H
#  include "drv_onu_config.h"
#endif

/*@ #FAITHFUL-999zzzzk9 (W261, task #351(c)).  THIS FILE IS NOW EMPTY OF CODE, AND THAT IS
   THE PORT.  It used to hold, inside `#if defined(ONU_TOD_ASC1) && defined(LINUX) &&
   defined(__KERNEL__)', a SECOND ASC1 unit: its own `struct onu_reg_asc' map, its own
   `static struct onu_reg_asc *asc', `serial_divs()', `serial_setbrg()' and `onu_asc1_init()'
   -- which did its own `ltq_gpio_request(112/113)' pin claim and its own
   `ioremap(0x1E100B00, 0x100)'.  Its putc/puts pair went in 999zzzzi7; this removes the rest.

   WHY IT GOES, from the oracle and not from tidiness:
     * the oracle's `tod_init' @0x672b0 (60 B) calls NO ASC init at all -- callee set
       {onu_register_write, tod_interrupt_enable_set} -- so the `tod_init -> onu_asc1_init'
       edge this file existed to serve is 4.5.0 scaffold with no 7.5.1 counterpart;
     * 7.5.1 has exactly ONE ASC unit, `onu_asc_init' (@0x67560, ported at drv_onu_gpe.c:5131
       by 999zzzv5), whose two callers are both in `gpe_tod_pin_cfg_set', and it drives the
       `asc_cur_base' slot that the ported putc/puts write through.
   ⭐ THE LESSON THIS BODY IS THE EVIDENCE FOR, kept because the code is not:  it was never
   compiled (ONU_TOD_ASC1 is `#undef' in drv_onu_config.h:96, so the TU contributed 0 bytes)
   and it was therefore invisible to every symbol-keyed instrument -- yet defining that one
   macro would have mapped the 0x1E100B00 window a SECOND time, claimed the pins a second
   time, and given the driver two putc implementations over one UART.  A dead `#if' arm is
   not neutral; it is a defect waiting for a config change. */
