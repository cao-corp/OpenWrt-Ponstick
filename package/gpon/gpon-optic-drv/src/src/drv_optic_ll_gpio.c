/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, GPIO Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_GPIO_INTERNAL GPIO Module - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_ll_gpio.h"

#if defined(LINUX)
#ifdef __KERNEL__
#include <linux/gpio.h>
/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W405 OR-15: optic_gpio_held_as() below */
#include <linux/gpio/driver.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/err.h>
/*@ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 */
#include <linux/mutex.h>
#endif
#endif
#ifdef OPTIC_LIBRARY
#include <gpio.h>
#endif

#ifdef OPTIC_SIMULATION
#undef OPTIC_GPIO
#define OPTIC_GPIO INACTIVE
#endif

extern struct optic_irq_table * optic_irq_tbl;

/*@ #FAITHFUL-DEVIATION(sd gpio unclaimed free) — 999zzzzzzzzzzl91, DEVIATIONS §F: the signal-detect
   line optic_ll_gpio_init claimed, or -1. 7.5.1 frees `config.omu.signal_detect_port` at teardown
   whenever signal_detect_avail != 0 (optic_context_free @0x2678, optic_ctrl_reset's OMU arm), and
   optic_context_init seeds avail = 1 (@0x2608), so in BOSA mode it frees a line nobody requested.
   On 3.10 gpio_free() tested FLAG_REQUESTED and did nothing; on 6.12 gpiod_free() drops a module
   and a gpio_device reference unconditionally (gpiolib.c:2440-2446) — a refcount underflow on the
   GPIO chip, or the theft of another driver's claim. Only this bookkeeping differs; every free
   of a line we did request is unchanged. */
static int optic_sd_gpio_claimed = -1;

/**
   Initialisate GPIO pins.

   \return
   - OPTIC_STATUS_OK - no errors,
   - OPTIC_STATUS_ERR - error occurs
*/
/*@ #FAITHFUL-PORT 7.5.1 optic_gpio_set @0x14d70 (32 B).
   ⚠ LIVES HERE, NOT IN drv_optic_calc.c, and that is the oracle's own layering too: this file
   is the one that includes <linux/gpio.h>. The first cut put it next to its caller in calc.c
   and the build failed with `implicit declaration of gpio_direction_input` — a reminder that
   'next to the caller' is not the same as 'in the right layer'. Two callees, no state:
     dir == 1 ? gpio_direction_input(pin) : gpio_direction_output(pin, 0)
   ⚠ Both `andi ...,0xff` in the oracle, i.e. the arguments are BYTES. */
void optic_gpio_set ( const uint8_t pin, const uint8_t dir )
{
	if (dir == 1)
		(void) gpio_direction_input ( pin );
	else
		(void) gpio_direction_output ( pin, 0 );
}

/*@ ══ #FAITHFUL-DEVIATION(user: lan-link-mode) #369 999zzzzzzzzzzf6 ═══════════════════════
   THE RX_LOS HOST-PIN POLICY LAYER. Rationale, the oracle addresses and the vendor's own
   byte-patch switch are all in drv_optic_common.h beside OPTIC_RX_LOS_HOST_ENABLED.
   ⭐ WHY A MODULE PARAMETER AND NOT A CLI VERB + IOCTL, decided from measurements not taste:
     · gate 2fd's ours-only allowlist for mod_optic is EMPTY since 999zzzzzzzzzzf4 — the verb
       set is EXACTLY 7.5.1's. One ours-only verb re-opens that ratchet.
     · optic_ioctl asserts _IOC_NR(id) == index, so a new ioctl must be appended and becomes
       an ours-only wire number that gates 6z / wire_layout_check then have to carry.
     · a sysfs parameter needs no ABI at all, is writable by root with one `echo`, is
       readable back for verification, and survives being set at insmod time.
   ⛔ In OPTIC_RX_LOS_HOST_ENABLED the executed call sequence at every site is the oracle's,
     instruction for instruction — this block only chooses the ARGUMENT 7.5.1 hardcodes.
   ══════════════════════════════════════════════════════════════════════════════════════ */

/*@* the policy. Default = "never assert", per the 2026-09-09 user decision. */
uint8_t optic_rx_los_host_disable = OPTIC_RX_LOS_HOST_DISABLED;

/*@* WHAT THE ORACLE LAST ASKED FOR — a mirror of optic_check_rx_alarm's own edge latch
    (oracle .bss+0x980). Seeded 1 because that IS the state optic_gpio_init leaves pin 3 in
    (gpio_direction_output(3, 1) @.init.text+0x15c), so switching policy before the first
    measure tick reproduces the oracle's insmod state rather than inventing one.
    ⚠ Deliberately a SECOND copy rather than exporting optic_check_rx_alarm's static: that
      function keeps its latch, its structure and its callee count untouched. */
static uint8_t optic_rx_los_host_want = 1;

/** false until optic_init has gpio_request()ed pin 3. Without it an insmod-time parameter
    write would touch a GPIO nobody owns — the exact defect drv_optic_linux.c's patch-920
    comment records for the open-coded request it replaced. */
static bool optic_rx_los_host_claimed;

static DEFINE_MUTEX(optic_rx_los_host_lock);

/*@* the pin is a pure function of (policy, want). `noinline` is OURS and is not cosmetic:
    it keeps exactly ONE R_MIPS_26 optic_gpio_set relocation in this group so gate 2fp can
    count it, instead of GCC scattering three inlined copies. */
static noinline void optic_rx_los_host_drive ( void )
{
	if (!optic_rx_los_host_claimed)
		return;

	optic_gpio_set ( OPTIC_GPIO_PIN_RX_LOS,
			 (optic_rx_los_host_disable == OPTIC_RX_LOS_HOST_ENABLED) ?
			 optic_rx_los_host_want : 0 );
}

void optic_rx_los_host_pin_set ( const uint8_t assert )
{
	mutex_lock ( &optic_rx_los_host_lock );
	optic_rx_los_host_want = assert;
	optic_rx_los_host_drive ();
	mutex_unlock ( &optic_rx_los_host_lock );
}

void optic_rx_los_host_pin_claimed ( void )
{
	mutex_lock ( &optic_rx_los_host_lock );
	optic_rx_los_host_claimed = true;
	/* ⛔ ORACLE-EXACT IN THE ENABLED CASE: 7.5.1 leaves the pin exactly as optic_gpio_init
	   left it until the first optic_check_rx_alarm pass, so we must NOT drive it here. */
	if (optic_rx_los_host_disable != OPTIC_RX_LOS_HOST_ENABLED)
		optic_rx_los_host_drive ();
	mutex_unlock ( &optic_rx_los_host_lock );
}

/*@* #FAITHFUL-FIX(999zzzzzzzzzzj4), W400 OPT-01: optic_exit frees pin 3 if optic_init claimed it. The oracle
    never frees it (stock never unloads); with our B24 default driving the pin LOW, the oracle's "reads high ->
    free + retry" path cannot recover it on a re-insmod, so the policy layer stayed unclaimed after a reload. */
void optic_rx_los_host_pin_release ( void )
{
	mutex_lock ( &optic_rx_los_host_lock );
	if (optic_rx_los_host_claimed) {
		optic_rx_los_host_claimed = false;
		optic_gpio_free ( OPTIC_GPIO_PIN_RX_LOS );
	}
	mutex_unlock ( &optic_rx_los_host_lock );
}

enum optic_errorcode optic_rx_los_host_disable_set ( const uint8_t disable )
{
	if (disable > OPTIC_RX_LOS_HOST_DISABLED)
		return OPTIC_STATUS_POOR;

	mutex_lock ( &optic_rx_los_host_lock );
	optic_rx_los_host_disable = disable;
	/* re-drive from the CURRENT latch, so the host sees the new policy at once: switching
	   to ENABLED with the fibre already down asserts immediately rather than waiting for
	   the next LOS edge, which fibre-less would never come. */
	optic_rx_los_host_drive ();
	mutex_unlock ( &optic_rx_los_host_lock );

	return OPTIC_STATUS_OK;
}

/*@ ==========================================================================================
   THE 7.5.1 GPIO LAYER (#192, patch 920) — four wrappers, transcribed instruction by
   instruction. See drv_optic_common.h for why this is a restructure and not four additions.

   ⭐ optic_gpio_set (above) was ALREADY oracle-correct and this was checked, not assumed:
   ours is 68 B against the oracle's 32 B, an alarming 2x on a two-branch function, but the
   semantics match exactly — dir==1 -> gpio_direction_input (release to high-Z), anything
   else -> gpio_direction_output(pin, 0) (actively drive low). That is OPEN-DRAIN emulation,
   and implementing it as gpio_set_value() would INVERT the electrical behaviour of TX_FAULT
   and TX_DISABLE. The size delta is purely 6.12's kernel API: gpio_direction_input() is now
   a static inline expanding to gpio_to_desc() + gpiod_direction_input(), two calls where
   3.10 had one. Confirmed by the emitted relocations.
   ========================================================================================== */

/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W405 OR-15 / W418. True when `pin' is currently requested under
   `label'. On 6.12 gpio_free -> gpiod_free drops module + gpio_device references
   UNCONDITIONALLY (drivers/gpio/gpiolib.c gpiod_free), so freeing a pin another live owner
   requested steals it and leaves that owner's later free one put too many. Only a line held
   under OUR label (a previous mod_optic instance's leaked request -- the case the oracle's
   retry exists for) is balanced to free. */
static bool optic_gpio_held_as ( const uint8_t pin, const char *label )
{
	struct gpio_desc *desc = gpio_to_desc ( pin );
	struct gpio_device *gdev;
	struct gpio_chip *gc;
	char *owner;
	bool ours;

	if ((desc == NULL) || (label == NULL))
		return false;
	gdev = gpiod_to_gpio_device ( desc );
	gc = gpiod_to_chip ( desc );
	if ((gdev == NULL) || (gc == NULL))
		return false;
	/*@ #FAITHFUL-DEVIATION(gpio base) (TASKS #550, DEVIATIONS F-GPIO-BASE): `pin' is the SoC number and the bank registers at a
	   dynamic base, so the line offset is the DESCRIPTOR's gpiolib number minus that base (gpon_gpio.h translated the lookup
	   above); on a fixed-base kernel the two expressions are equal */
	owner = gpiochip_dup_line_label ( gc, desc_to_gpio ( desc ) - gpio_device_get_base ( gdev ) );
	if (IS_ERR_OR_NULL ( owner ))
		return false;
	ours = (strcmp ( owner, label ) == 0);
	kfree ( owner );
	return ours;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_gpio_init @0x14c00 (260 B). Four arguments.
   Oracle control flow, including the retry that is easy to read past:
       14c34  bltz  $2, ...              gpio_request failed
       14c54  bnez  ...                  ... and the pin currently reads HIGH
              -> gpio_free(pin) ; optic_debug_print(2, ...) ; gpio_request AGAIN, once
       14c6c  addiu $2, $zero, -0xfb2    still failing -> -4018      (DELAY SLOT)
       14c9c  addiu $2, $zero, -0xfb3    direction_output failed -> -4019 (DELAY SLOT)
       14c7c  move  $2, $zero            p_irq == NULL -> 0         (DELAY SLOT)
       14cb8  movn  $2, $zero, $3        irq nibble != 0 -> 0, else -0xfb4 = -4020
   ⚠⚠ `movn rd,rs,rt` MOVES WHEN rt IS NON-ZERO, so a NON-ZERO irq is the SUCCESS case.
     Reading movn/movz the wrong way round has silently inverted logic on this project
     before (PSM sleep semantics), which is why it is spelled out here.
   ⚠ The p_irq == NULL early-out is checked AFTER the direction step, not before it. */
enum optic_errorcode optic_gpio_init ( const uint8_t pin, const uint8_t as_output,
				       uint8_t *p_irq, const char *label )
{
	int irq;

	if (gpio_request ( pin, label ) < 0) {
		/* @14c54: only clean up if the pin is actually asserted. */
		/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W405 OR-15: free only a line held under OUR label. */
		if ((gpio_get_value ( pin ) != 0) && optic_gpio_held_as ( pin, label )) {
			gpio_free ( pin );
			/*@ 999zzzzw — THE ORACLE'S OWN STRING, RESOLVED THROUGH THE RELOCATION,
			   NOT read off a `strings` dump. `optic_debug_print(2, $LC0, pin)` at
			   0x14cd8 takes $LC0 from the HI16/LO16 pair @0x14ccc/@0x14cd4; there are
			   **24 LOCAL `$LC0` symbols** in mod_optic.ko (one per TU), so the name
			   alone is ambiguous and the first `readelf -sW` match is the WRONG one
			   (it resolves to "index_last=%d, index=%d, index_next=%d"). Parsing
			   .rel.text for the two relocations gives symbol #224 =
			   .rodata.str1.4+0x2f2c = "gpio port %d made free".
			   ⚠ A `strings -a` grep would have produced the right answer here by luck;
			   the relocation is what makes it evidence. */
			OPTIC_DEBUG_ERR("gpio port %d made free", pin);
		}
		/* ONE retry, then give up. */
		if (gpio_request ( pin, label ) < 0)
			return OPTIC_STATUS_GPIO_REQUEST_FAIL;	/*@ -4018, oracle @0x14c6c */
	}

	if (as_output != 0) {
		if (gpio_direction_output ( pin, 1 ) != 0)
			return OPTIC_STATUS_GPIO_DIRECTION_FAIL;	/*@ -4019, oracle @0x14c9c */
	}

	if (p_irq == NULL)
		return OPTIC_STATUS_OK;

	irq = gpio_to_irq ( pin ) & 0xff;   /* @14cac andi 0xff — the store is ONE byte */
	*p_irq = (uint8_t) irq;

	return (irq != 0) ? OPTIC_STATUS_OK
			  : OPTIC_STATUS_GPIO_IRQ_FAIL;	/*@ -4020, oracle @0x14cac+movn @0x14cb8 */
}

/*@ #FAITHFUL-PORT 7.5.1 optic_gpio_free @0x14d04 (8 B):
       14d04  j    gpio_free            TAIL CALL
       14d08  andi $4, $4, 0xff         DELAY SLOT: pin masked to 8 bits
   Returns nothing usable — see the header note. */
void optic_gpio_free ( const uint8_t pin )
{
	gpio_free ( pin );
}

/*@ #FAITHFUL-PORT 7.5.1 optic_gpio_set_input @0x14d2c (68 B).
       14d44  bltz  $2, 0x14d5c            gpio_request < 0
       14d58  move  $2, $zero              DELAY SLOT: return 0, DISCARDING direction's rc
       14d5c  addiu $2, $zero, -0xfb2      = -4018 */
enum optic_errorcode optic_gpio_set_input ( const uint8_t pin, const char *label )
{
	if (gpio_request ( pin, label ) < 0)
		return OPTIC_STATUS_GPIO_REQUEST_FAIL;	/*@ -4018, oracle @0x14d5c */

	(void) gpio_direction_input ( pin );

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 optic_gpio_get @0x14d0c (32 B).
   @14d20 `sltu $2,$zero,$2` NORMALISES the raw __gpio_get_value result to 0/1. Its five
   oracle callers compare against 1, so returning the raw value would break them on any
   platform where gpio_get_value returns something other than 0 or 1. */
int optic_gpio_get ( const uint8_t pin )
{
	return (gpio_get_value ( pin ) != 0) ? 1 : 0;
}

/*@ #FAITHFUL-DEVIATION(sd gpio unclaimed free) — 999zzzzzzzzzzl96: omu_init now claims the SD
   line with optic_gpio_init as 7.5.1 does (@0xea68), so the 4.5.0 optic_ll_gpio_init (and its
   optic_ll_gpio_check port table — 7.5.1 has neither) is gone; this records the claim for
   optic_ll_gpio_exit, see optic_sd_gpio_claimed above. */
void optic_ll_gpio_sd_claimed ( const uint8_t signal_detect_port )
{
	optic_sd_gpio_claimed = signal_detect_port;
}

enum optic_errorcode optic_ll_gpio_exit ( const uint8_t signal_detect_port )
{
#if (OPTIC_GPIO == ACTIVE)
	/*@ #FAITHFUL-DEVIATION(sd gpio unclaimed free): see optic_sd_gpio_claimed above. */
	if (optic_sd_gpio_claimed == (int) signal_detect_port) {
		gpio_free ( signal_detect_port );
		optic_sd_gpio_claimed = -1;
	}
#else
	(void)signal_detect_port;
#endif

	return OPTIC_STATUS_OK;
}

/*@ 999zzzzzzzzzzl95: optic_ll_gpio_signaldetect_get is gone — its only caller,
   optic_ll_int_omu_handle, now samples the pin with optic_gpio_get as 7.5.1 does (@0x1a0c0),
   and 7.5.1 has no such function. */


/*! @} */
/*! @} */
