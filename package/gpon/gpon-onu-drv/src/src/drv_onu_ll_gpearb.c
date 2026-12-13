/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_gpearb.h"

enum gpe_arb_mode arbiter_mode = ARB_MODE_NA;

enum gpe_arb_mode gpearb_mode_get(void)
{
	return arbiter_mode;
}

/*@ #FAITHFUL-520 (task #91): the GPE ingress-arbiter slot tables are ORACLE data.
   mod_onu.ko gpearb_mode_set@0x5496c writes cntr=0x3F then 16 words from
   .rodata+0x1DAE0 (mode 1 = 2.5G) or .rodata+0x1DAA0 (mode 0 = default), then
   caches the mode. Our carried 4.5.0 tables DIVERGED from the oracle in 4 words
   (2.5G) and 6 words (default) — one of them even carried client id 0x0c, outside
   the oracle's 0..11 range. These words decide which ingress client gets service
   slots, so a wrong table can starve the LAN lane.
   ALSO SPLIT: the oracle's LAN path calls the plain mode-set; only gpearb_init
   (@0x54a0c, callers gpe_arbiter_set+0x4c and @0x2b600) prepends the
   ltq_sysctl_reboot(2,0x2000) BLOCK RESET. Doing that reset from the LAN config
   path resets the arbiter under live traffic. */
void gpearb_mode_set(enum gpe_arb_mode arb_mode)
{
	uint8_t i;
	/*@ .rodata+0x1DAE0 — oracle mode 1 (2.5G) */
	static const uint32_t data_25g[16] = {
		0x05000b0a, 0x070b090a, 0x090b0a04, 0x0a060201,
		0x0a040900, 0x0904050b, 0x00090b0a, 0x000b0a07,
		0x0b0a0905, 0x00040906, 0x0105090b, 0x0509000a,
		0x0b090a06, 0x090a0502, 0x0a00070b, 0x05040b09
	};
	/*@ .rodata+0x1DAA0 — oracle mode 0 (default) */
	static const uint32_t data_default[16] = {
		0x05000b0a, 0x000a0b07, 0x090b0a08, 0x0a060201,
		0x0a040300, 0x090b050b, 0x00080b0a, 0x000b0a07,
		0x0b0a0905, 0x0a0b0506, 0x01050a0b, 0x050b000a,
		0x0b070a06, 0x080a0502, 0x0a00090b, 0x05040b03
	};

	if (arb_mode == ARB_MODE_GIG2_5) {
		gpearb_w32(63, cntr);
		for (i = 0; i < 16; i++)
			gpearb_w32(data_25g[i], pid[i]);
	} else {
		/*@ #FAITHFUL-999zzzx7: a PLAIN `else`, not `== ARB_MODE_DEFAULT`. The oracle has ONE
		   predicate here -- mode == 1 (2.5G) -- and a DEFAULT arm that ALWAYS programs the
		   arbiter (a4_specs/W139 Q1). Ours enumerated two arms and therefore programmed
		   NOTHING for any third value, leaving the arbiter at whatever it held while still
		   recording `arbiter_mode = arb_mode`.
		   ⛔ THAT PATH IS REACHABLE FROM USERLAND, which is what makes this a defect and not
		   tidying: `enum gpe_arb_mode` declares ARB_MODE_NA = -1 alongside DEFAULT = 0 and
		   GIG2_5 = 1, and `gpe_arbiter_set` applies a bound that is BYTE-IDENTICAL on both
		   sides accepting {-1, 0, 1}. So an ioctl passing -1 silently left the arbiter
		   unprogrammed on our build and programmed the default weights on stock.
		   ⭐⭐ THE MECHANISM IS WORTH MORE THAN THE FIX, and it refutes a standing prior.
		   CLAUDE.md recorded that 'being LARGER than the oracle has never once been a defect
		   on this port'; this row is +148 B AND missing an arm, and the two facts are the
		   SAME fact -- **we spent the extra bytes on enumerated arms where stock spent them
		   on one arm plus a default, so the OVERSIZE IS THE SIGNATURE OF THE MISSING CASE.**
		   ⚠ And no register-level instrument could see it: `reg_effect --diff --fn` reported
		   a PHANTOM here (it flattens two mutually-exclusive arms into a sequence) while
		   being structurally blind to the real defect, because a missing arm has no effect
		   to be missing. It took a size row plus a read. */
		gpearb_w32(63, cntr);
		for (i = 0; i < 16; i++)
			gpearb_w32(data_default[i], pid[i]);
	}

	arbiter_mode = arb_mode;
}

void gpearb_init(enum gpe_arb_mode arb_mode)
{
	/*@ #FAITHFUL-999zzzzt6 (W325 W4-§11): ORACLE gpearb_init @0x54a0c (48 B) has NO predicate -- `addiu
	   $5,$zero,0x2000` @0x54a10, `jal ltq_sysctl_reboot` @0x54a20 with `addiu $4,$zero,0x2`
	   in the delay slot, then `j gpearb_mode_set` @0x54a34 with the mode untouched. Clock
	   enable + reset release run for EVERY accepted mode, ARB_MODE_NA (-1) included. Ours
	   gated it on mode 0/1 and programmed the weight table of a possibly unclocked block for
	   -1 (reachable from FIO_GPE_ARBITER_SET and gpe_modules_init alike). The caller split is
	   real and unchanged: the LAN path calls gpearb_mode_set directly (W139 R1). */
	sys_gpe_hw_activate_or_reboot(SYS_GPE_ACT_ARB_SET);

	gpearb_mode_set(arb_mode);
}

#if defined(INCLUDE_DUMP)

/*@ #FAITHFUL-999zzzzgf: rewritten against 7.5.1's gpearb_dump @0x54a3c (820 B).
   Ours printed a two-line CSV of cntr + pid0..15 and nothing else; the oracle
   prints a Mode line, EIGHT named scalars, the sixteen pids, and a graphical
   timeslot map.  Six registers were not being read at all -- dscntctrl +0x44,
   dstcnt +0x48, dscnt +0x4C, uscntctrl +0x50, ustcnt +0x54, uscnt +0x58 -- and
   every one of them is already in our drv_onu_reg_gpearb.h at exactly that
   offset, so this is a missing printer, not a missing register map.

   THE Mode LINE IS NOT A REGISTER.  7.5.1 selects its string from
   `arbiter_mode`, an int at .data+0x8d8 initialised to 0xFFFFFFFF, loaded once
   @0x54a8c; the branch chain @0x54a90-0x54ad0 is 1 -> "2.5 Gbit/s",
   0 -> "Default", -1 -> "n/a", anything else -> "unknown".  Our own
   `arbiter_mode` is that variable -- enum gpe_arb_mode, ARB_MODE_NA = -1,
   ARB_MODE_DEFAULT = 0, ARB_MODE_GIG2_5 = 1 -- so the mapping is the oracle's
   values, not a re-derivation.

   pid padding: `sltiu $3,$3,0xa` @0x54b34 then `movz $17,$2,$3` in the jal
   DELAY SLOT @0x54b48.  MIPS movz assigns when rt == 0, so i < 10 takes the
   single space and i >= 10 takes the empty string -- column alignment for one-
   vs two-digit indices.  Reading movz the other way inverts the padding.

   The timeslot map walks ts = 4*w + j over 0..63 across the SAME sixteen pid
   registers (byte lane j of pid[w]), bounded by ts <= (cntr & 0xFF)
   (`andi $23,$2,0xff` @0x54ca4, `slt`/`beqz` @0x54cd8/@0x54cf0) -- i.e. the low
   byte of the cntr register printed above, not a separate one.  The marker
   column is idx = (2*lane + 1) & 0xFF, written as '*' in the jal delay slot
   @0x54d18 and restored to ' ' afterwards @0x54d20.  The template is 13 '|'
   separated by single spaces then twelve trailing spaces (37 chars), matching
   the 12 module-ID slots of the "TS|0|..|B|" header.

   #FAITHFUL-DEVIATION(gpearb ts_row bound), ONE SITE.  The oracle's idx is
   bounded only by `& 0xFF` against a 37-byte template held in .data, so a lane
   byte >= 18 writes past its NUL and a lane byte in {20,21} (and {148,149} through
   the wrap — idx is always odd; W390 corrected the old {20,21,22}) lands on
   `arbiter_mode` itself at template+0x28.  There is no bound check anywhere in
   its 820-byte span.  Ours keeps the template on the STACK, where the same
   overrun would be a frame smash rather than a neighbouring-global write, so
   the unbounded form is strictly worse for us than for stock.  We skip the row
   when idx would leave the buffer.  IN-RANGE BEHAVIOUR IS BYTE-IDENTICAL: the
   header advertises module IDs 0..B, and every idx for a lane byte <= 11 is
   <= 23.  Do NOT remove this to "match stock". */
void gpearb_dump(struct seq_file *s)
{
	char ts_row[] = "| | | | | | | | | | | | |            ";
	const char *mode_name;
	uint32_t ts_max, val, idx;
	uint8_t i, w, j;
	int ts;

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_ARB_SET) == 0) {
		seq_printf(s, "gpearb not activated\n");
		return;
	}

	switch (arbiter_mode) {
	case ARB_MODE_GIG2_5:
		mode_name = "2.5 Gbit/s";
		break;
	case ARB_MODE_DEFAULT:
		mode_name = "Default";
		break;
	case ARB_MODE_NA:
		mode_name = "n/a";
		break;
	default:
		mode_name = "unknown";
		break;
	}
	seq_printf(s, "Mode      = %d (%s)\n\n", arbiter_mode, mode_name);

	seq_printf(s, "%-9s = 0x%08x\n", "cntr", gpearb_r32(cntr));
	for (i = 0; i < 16; i++)
		seq_printf(s, "pid%d%s     = 0x%08x\n", i,
			   i < 10 ? " " : "", gpearb_r32(pid[i]));
	seq_printf(s, "%-9s = 0x%08x\n", "dscntctrl", gpearb_r32(dscntctrl));
	seq_printf(s, "%-9s = 0x%08x\n", "dstcnt", gpearb_r32(dstcnt));
	seq_printf(s, "%-9s = 0x%08x\n", "dscnt", gpearb_r32(dscnt));
	seq_printf(s, "%-9s = 0x%08x\n", "uscntctrl", gpearb_r32(uscntctrl));
	seq_printf(s, "%-9s = 0x%08x\n", "ustcnt", gpearb_r32(ustcnt));
	seq_printf(s, "%-9s = 0x%08x\n", "uscnt", gpearb_r32(uscnt));

	seq_printf(s, "\n\n");
	seq_printf(s, "Graphical display of Timeslots\n");
	seq_printf(s, "TS|0|1|2|3|4|5|6|7|8|9|A|B| (Module-ID)\n");

	ts_max = gpearb_r32(cntr) & 0xff;
	for (w = 0; w < 16; w++) {
		val = gpearb_r32(pid[w]);
		for (j = 0; j < 4; j++) {
			ts = 4 * w + j;
			if ((uint32_t)ts > ts_max)
				break;
			idx = (2 * (val >> (8 * j)) + 1) & 0xff;
			if (idx >= sizeof(ts_row) - 1)
				continue;
			ts_row[idx] = '*';
			seq_printf(s, "%2d%s\n", ts, ts_row);
			ts_row[idx] = ' ';
		}
	}
	seq_printf(s, "\n");
}

#endif
