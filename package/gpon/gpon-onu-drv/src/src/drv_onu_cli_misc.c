/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_std_defs.h"
#include "drv_onu_error.h"
#include "drv_onu_interface.h"
#include "drv_onu_api.h"
#include "drv_onu_cli_core.h"
#include "drv_onu_common_interface.h"
#include "drv_onu_ploam_interface.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_tse_config.h"
#include "drv_onu_ll_sce.h"
/*@ #FAITHFUL-999zzzzm4: onu_dbg_event_add's oracle handler @0x1dfb0 allocates its 1992-byte
   input off the heap (jal IFXOS_MemAlloc @0x1dfe4) instead of putting it on the stack. */
#include "ifxos_memory_alloc.h"
/* the 8 CLI verbs stock's init scripts call are declared here, not in
   the per-subsystem *_api.h headers this file already pulls in. Without it every wrapper
   compiles as an implicit declaration -- which on this toolchain is a hard error, and on a
   permissive one would silently assume int-returning and pass the args unchecked. */ /*@ #164 (patch 999t) */
#include "drv_onu_abi751.h"

#ifdef INCLUDE_CLI_SUPPORT

extern int onu_cli_check_help(
	const char *p_cmd,
	const char *p_usage,
	const uint32_t bufsize_max,
	char *p_out);

/** \addtogroup ONU_CLI_COMMANDS
   @{
*/

/** Generic handler for table set/get/read/write/add/delete commands

   \param[in] usage     Command help information
   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
   \param[in] set       Hander intended for set-like (set/write/add/delete)
                        operations
   \param[in] get       Hander intended for get-like (get/read) operations
*/
/*@ #FAITHFUL-999zzzzo7 (task #367, W269 residual): the ORACLE routes ALL FIVE hand-parsed wrappers through
   its empty-token-rejecting helper @0x1cca8 (25 `jal 0x1cca8` sites: 5 from cli_gpe_table_op @0x1ccf4,
   4 from cli_gpe_tr181_counter_get @0x1dcd0, 16 from onudea/gpevtfc/gpevtfs). Ours called onu_strsep
   directly at these nine sites and so read an EMPTY token ("1  2") as a zero where stock reads END OF
   INPUT and prints the usage text. The helper is defined further down this file (999zzzzm4). */
static char *cli_next_token(char **pp);
/*@ #FAITHFUL-PORT(hollow cli) (W457 §4, W402 CLI-05/CLI-07/CLI-08): the ORACLE's table-op helper, instruction for
   instruction.  7.5.1 splits it into a head anon@0x1d174 (onu_cli_check_help on the usage buffer, then `j 0x1ccf4')
   and a body anon@0x1ccf4 (1152 B, frame 0x198); each of its 15 wrappers first renders its usage text into a 256-byte
   .bss buffer (.bss+0x10, bounded by gpe_chip_version @.bss+0x110): sprintf(head) + the builder anon@0x1c0d8 with
   the wrapper's own (key, data, in-mask, out-mask) tuple (15 `jal 0x1c0d8' sites @0x1d2ac..0x1dc78).  Ours builds
   the same text here, before the same check_help, from the tuple each wrapper now passes.  What changed against the
   4.5.0 helper this replaces (every item DATA, oracle addresses):
     - COP ids (< 0x40): the input words are reversed in place, gpe_table_raw_swap(data, data, count) @0x1cf30, and the
       output words before printing @0x1d0c0 (count = max(entry_width >> 5, 1))           [CLI-05 D1/D2]
     - set path without an instance token: instance = 0x3f (`addiu $2,$zero,0x3f' @0x1cf48), not 255   [D3]
     - the index token is parsed with base 0 (`move $6,$zero' @0x1cdf4) and nil = (index == ~0) @0x1cdf8 [D4/D5]
     - data[0..7] are copied into hashdata before `set' (@0x1cf50-0x1cf98)                              [D6]
     - set reply "errorcode=%d \n" ($LC28, with the space); gpe_table_entry_search appends "index:%u\n"  [D7]
     - set == gpe_fid_add / gpe_fid_delete: no id/index/data_count tokens, a FIXED 2 / 1 data words
       (@0x1cda4 -> 0x1d128 / 0x1d130)                                                                 [D8]
     - the usage text is rendered at run time: Input/Output Parameter sections from the tuple            [CLI-08]
   Unchanged: the 255-byte copy (strncpy; the oracle's inline loop also leaves it unterminated at 255, W402 CLI-09),
   cli_next_token (999zzzzo7), the data_count <= 8 bound (`sltiu $2,$2,0x9' @0x1ce38), the "Key data is not specified!"
   gate (get == gpe_table_entry_get, COP id, no data, key_len != 0), the `get' instance default (0 COP / 1 PE,
   @0x1cff0-0x1d008) and the "errorcode=%d data=" / "%08x " / "\n" reply (@0x1d040-0x1d104). */
typedef enum onu_errorcode (*cli_gpe_table_set_fct)(struct onu_device *p_dev,
						    struct gpe_table_entry *param);

/*@ 7.5.1 .bss+0x10 [0x10,0x110): the rendered usage of the last table-op verb. The longest text the 15 tuples
   produce is gpeptg's, 231 B + NUL (W457 §4.3), so the oracle's own sprintf chain never reaches the end. */
static char cli_table_op_usage[256];

/*@ ORACLE anon@0x1c0d8 (628 B): the parameter sections of a table-op usage.  One `opt' pointer is shared by bits 3
   and 5 (`movn $22,$2,$3' @0x1c1e0 and @0x1c22c update ONE register), so once bit 7 made data_count optional, the
   data line is optional too even when bit 8 is clear — reproduced, not "fixed": no tuple has 7 without 8. */
static void cli_table_op_usage_build(char *p, const uint32_t key_count,
				     const uint32_t data_count, const uint32_t in_mask,
				     const uint32_t out_mask)
{
	static const char type[] = "- uint32_t";		/*@ .rodata+0x184ec */
	const char *opt = "";					/*@ .rodata+0x184f8 */
	uint32_t bit;

	p += sprintf(p, "\nInput Parameter\n");			/*@ $LC7 @0x1c11c */
	for (bit = 0; bit < 16; bit++) {			/*@ @0x1c154-0x1c27c */
		if (!((in_mask >> bit) & 1))
			continue;
		switch (bit) {					/*@ jump table .rodata+0x17810, 7 rows */
		case 0:
			p += sprintf(p, "%s instance\n", type);
			break;
		case 1:
			p += sprintf(p, "%s id\n", type);
			break;
		case 2:
			p += sprintf(p, "%s index\n", type);
			break;
		case 3:
			if ((in_mask >> 7) & 1)			/*@ `ext $2,$18,0x7,0x1' @0x1c12c */
				opt = "\t(optional)";
			p += sprintf(p, "%s data_count %s\n", type, opt);
			break;
		case 4:
			p += sprintf(p, "%s key[%u]\n", type, key_count);
			break;
		case 5:
			if ((in_mask >> 8) & 1)			/*@ `ext $3,$18,0x8,0x1' @0x1c128 */
				opt = "\t(optional)";
			p += sprintf(p, "%s data[%u] %s\n", type, data_count, opt);
			break;
		case 6:
			p += sprintf(p, "%s table_id\n", type);
			break;
		default:
			break;
		}
	}
	p += sprintf(p, "\nOutput Parameter\n");		/*@ $LC15 @0x1c288 */
	for (bit = 0; bit < 16; bit++) {			/*@ @0x1c2ac-0x1c308 */
		if (!((out_mask >> bit) & 1))
			continue;
		if (bit == 0)
			p += sprintf(p, "- enum onu_errorcode errorcode\n");
		else if (bit == 3)
			p += sprintf(p, "%s index\n", type);
	}
	sprintf(p, "\n");					/*@ tail `j sprintf' @0x1c344 */
}

static int cli_gpe_table_op(
	const char *usage,
	const uint32_t usage_key_count,
	const uint32_t usage_data_count,
	const uint32_t usage_in_mask,
	const uint32_t usage_out_mask,
	struct onu_device *p_dev,
	bool get_instance,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out,
	cli_gpe_table_set_fct set,
	enum onu_errorcode (*get)(struct onu_device *p_dev,
				  const struct gpe_table *in,
				  struct gpe_table_entry *out),
	bool input_data)
{
	int ret = 0;
	uint32_t i;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t data_count = 0;
	uint32_t *data;
	union gpe_table_entry_u entry;
	/*@ 🔴 #FAITHFUL-DEVIATION(cli table-op copy bound) — DEVIATIONS §A A59, 999zzzzzzzzz81 (W564 §16, W402 CLI-09).
	   256 bytes, the last one always NUL. 7.5.1 @0x1ccf4 copies at most 255 bytes into a 256-byte frame slot
	   (sp+0x10..0x10f; its `entry` memset starts at sp+0x110 @0x1cd60) and never terminates a >= 255-byte copy, so
	   its token scan ends in its own zeroed struct; our 255-byte array sat directly below the stack-protector canary,
	   and onu_strsep writes '\0' over the first space it meets. The first 255 bytes are identical to stock's. */
	char copybuf[256];
	char *str;
	char *tok;

	/*@ the wrapper half: sprintf(.bss+0x10, head) + anon@0x1c0d8(.bss+0x10+len, tuple) */
	ret = sprintf(cli_table_op_usage, "%s", usage);
	cli_table_op_usage_build(cli_table_op_usage + ret, usage_key_count,
				 usage_data_count, usage_in_mask, usage_out_mask);

	/*@ head anon@0x1d174 */
	if ((ret = onu_cli_check_help(p_cmd, cli_table_op_usage, bufsize_max, p_out)) >= 0)
		return ret;

	strncpy(copybuf, p_cmd, sizeof(copybuf) - 1);		/*@ @0x1cd3c-0x1cd54 (255 B) */
	copybuf[sizeof(copybuf) - 1] = '\0';		/*@ #FAITHFUL-DEVIATION(cli table-op copy bound) */
	str = copybuf;

	memset(&entry, 0, sizeof(entry));			/*@ 0x54 B @0x1cd68 */
	data = (uint32_t *)&entry.out.data;

	if (get_instance) {
		/* instance */
		tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
		if (!tok)
			goto usage_err;
		entry.out.instance = onu_strtoul(tok, NULL, 10);
	}

	if (set == gpe_fid_add || set == (cli_gpe_table_set_fct)gpe_fid_delete) {
		/*@ @0x1cda4 / @0x1cdb4 -> 0x1d128 (2 words) / 0x1d130 (1 word): no id, index or data_count token */
		data_count = (set == gpe_fid_add) ? 2 : 1;
		if (input_data) {
			for (i = 0; i < data_count; i++) {
				tok = cli_next_token(&str);
				if (!tok)
					goto usage_err;
				data[i] = onu_strtoul(tok, NULL, 10);
			}
		}
	} else {
		/* id */
		tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
		if (!tok)
			goto usage_err;
		entry.out.id = onu_strtoul(tok, NULL, 10);

		/*@ index: base 0 (`move $6,$zero' @0x1cdf4); nil = (index == 0xFFFFFFFF) @0x1cdf8-0x1ce0c */
		tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
		if (!tok)
			goto usage_err;
		entry.out.index = onu_strtoul(tok, NULL, 0);
		entry.out.nil = (entry.out.index == 0xFFFFFFFF) ? 1 : 0;

		tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */

		if (input_data && tok) {
			/* data_count */
			data_count = onu_strtoul(tok, NULL, 10);
			if (data_count > sizeof(union gpe_table_data) / 4)	/*@ `sltiu $2,$2,0x9' @0x1ce38 */
				goto usage_err;

			/* data */
			for (i = 0; i < data_count; i++) {
				tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
				if (!tok)
					goto usage_err;
				data[i] = onu_strtoul(tok, NULL, 10);
			}
		}
	}

	if (!GPE_IS_PE_TABLE(entry.out.id)) {
		/*@ COP tables require key for GET command; ensure that we get it (@0x1cec4-0x1cf14) */
		if (get == gpe_table_entry_get && data_count == 0 &&
		    cop_tbl_cfg[entry.out.id].key_len)
			return sprintf(p_out, "Key data is not specified!");
		gpe_table_raw_swap(data, data, (uint8_t)data_count);	/*@ @0x1cf30, a2 = count & 0xff */
	}

	if (set) {
		if (get_instance == false)
			entry.out.instance = 0x3f;			/*@ @0x1cf48 */
		memcpy(&entry.out.hashdata, &entry.out.data,
		       sizeof(entry.out.hashdata));			/*@ @0x1cf50-0x1cf98 */

		fct_ret = set(p_dev, &entry.out);			/*@ jalr $18 @0x1cf94 */

		ret = sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);	/* $LC28 */
		if (set == gpe_table_entry_search)			/*@ @0x1cfbc */
			ret += sprintf(p_out + ret, "index:%u" ONU_CRLF, entry.out.index);	/* $LC33 */
		return ret;
	} else if (get) {
		if (get_instance == false) {
			if (GPE_IS_PE_TABLE(entry.out.id))
				entry.out.instance = 1;
			else
				entry.out.instance = 0;
		}

		fct_ret = get(p_dev, &entry.in, &entry.out);		/*@ jalr $3 @0x1d018, a1 == a2 */

		if (fct_ret)
			return sprintf(p_out, "errorcode=%d" ONU_CRLF,
				       (int)fct_ret);

		ret = sprintf(p_out, "errorcode=%d data=", 0);	/*@ `move $6,$zero' @0x1d04c */

		if (GPE_IS_PE_TABLE(entry.out.id))
			data_count = pe_tbl_cfg[GPE_TABLE_ID(entry.out.id)].
				entry_width / 32;
		else
			data_count = cop_tbl_cfg[entry.out.id].entry_width / 32;

		/*@ workaround for bit fields and other small PE tables (`movz' @0x1d0ac) */
		if (data_count == 0)
			data_count = 1;

		if (!GPE_IS_PE_TABLE(entry.out.id))
			gpe_table_raw_swap(data, data, (uint8_t)data_count);	/*@ @0x1d0c0 */

		for (i = 0; i < data_count; i++)
			ret += sprintf(ret + p_out, "%08x ", data[i]);

		return ret + sprintf(ret + p_out, ONU_CRLF);
	} else {
		return sprintf(p_out, "errorcode=%d" ONU_CRLF, (int)-1);
	}

usage_err:
	return onu_cli_check_help("-h", cli_table_op_usage, bufsize_max, p_out);	/*@ @0x1ce74-0x1ce88 */
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
/*@ #FAITHFUL-999zzzzr22 (W297 §4) + #FAITHFUL-PORT(hollow cli) (W457 §4): the static part of the fifteen
   gpe-table-op usage texts is TWO LINES in 7.5.1 and its label carries a space — `Long Form : '; exactly 15
   .rodata strings in mod_onu.ko start "Long Form : " and they are these verbs' heads.  ⚠ W297's "the helper does
   not print the missing section — REFUTED" was itself REFUTED (W402 CLI-08, re-derived by W457): each 7.5.1
   wrapper renders the Input/Output Parameter sections at run time with the builder anon@0x1c0d8 (its strings are
   W228 rows 16-22), so the head stays two lines here and cli_gpe_table_op appends the sections from the tuple each
   wrapper passes.  ⚠ gpe_long_fwd_forward does NOT go through this helper in 7.5.1 (its wrapper @0x84f0 is an
   ordinary sscanf wrapper, W457 §3.4). */
		"Long Form : gpe_table_set" ONU_CRLF
		"Short Form: gpets" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 1) = the oracle gpets wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_set,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_get" ONU_CRLF
		"Short Form: gpetg" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x1ae, out 1) = the oracle gpetg wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x1ae, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				NULL,
				gpe_table_entry_get,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_pe_table_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_pe_table_set" ONU_CRLF
		"Short Form: gpepts" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2f, out 1) = the oracle gpepts wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2f, 1, p_dev, true, p_cmd, bufsize_max, p_out,
				gpe_table_entry_set,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_pe_table_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	/*@ #FAITHFUL-999zzzzq4 (W294, task #356): this usage[] was a copy-paste of
	   cli_gpe_table_get's and named the WRONG verb, so `gpeptg -?' printed
	   gpe_table_get/gpetg.  7.5.1 .rodata carries "Long Form : gpe_pe_table_get"
	   immediately followed by "Short Form: gpeptg" (the last pair of the 15-block
	   gpe-table-op family run).  It is also why the strings-keyed verb census read
	   `gpeptg' as ORACLE-ONLY while the registration-keyed one read parity: we DO
	   register it (onu_cli_misc_register), we just never printed its name.
	   The family's "Long Form : " spelling landed with 999zzzzr22, and its run-time
	   Input/Output Parameter sections with W457 (#FAITHFUL-PORT(hollow cli), see
	   cli_gpe_table_op). */
	static const char usage[] =
		"Long Form : gpe_pe_table_get" ONU_CRLF
		"Short Form: gpeptg" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x1af, out 1) = the oracle gpeptg wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x1af, 1, p_dev, true, p_cmd, bufsize_max, p_out,
				NULL,
				gpe_table_entry_get,
				true);
}
/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_write(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_write" ONU_CRLF
		"Short Form: gpetw" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 1) = the oracle gpetw wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_write,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_read(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_read" ONU_CRLF
		"Short Form: gpetr" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x6, out 1) = the oracle gpetr wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x6, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				NULL,
				gpe_table_entry_read,
				false);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_add" ONU_CRLF
		"Short Form: gpeta" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 1) = the oracle gpeta wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_add,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_delete" ONU_CRLF
		"Short Form: gpetd" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 1) = the oracle gpetd wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_delete,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_search(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_search" ONU_CRLF
		"Short Form: gpetsrch" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 9) = the oracle gpetsrch wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 9, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_search,
				NULL,
				true);
}


/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_add" ONU_CRLF
		"Short Form: gpesfwda" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 2, data 2, in 0x3e, out 1) = the oracle gpesfwda wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 2, 2, 0x3e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_add,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_relearn(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_relearn" ONU_CRLF
		"Short Form: gpesfwdr" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 1) = the oracle gpesfwdr wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_relearn,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_forward(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_forward" ONU_CRLF
		"Short Form: gpesfwdfwd" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 0, data 8, in 0x2e, out 1) = the oracle gpesfwdfwd wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_forward,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_delete" ONU_CRLF
		"Short Form: gpesfwdd" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	/*@ #FAITHFUL-PORT(hollow cli): builder tuple (key 2, data 0, in 0x1e, out 1) = the oracle gpesfwdd wrapper's anon@0x1c0d8 arguments */
	return cli_gpe_table_op(usage, 2, 0, 0x1e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_delete,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_age_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_table_entry in;
	struct sce_mac_entry_age out;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_age_get" ONU_CRLF
		"Short Form: gpeageg" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t key_word[0]" ONU_CRLF
		"- uint32_t key_word[1]" ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint16_t age" ONU_CRLF
		"- uint16_t ticks" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}

	ret = onu_cli_sscanf(p_cmd, "%u %u %u", &in.index, &in.data.message.data[0], &in.data.message.data[1]);
	if (ret != 3) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	in.id = 10;

	memset(&out, 0, sizeof(out));	/*@ #FAITHFUL-DEVIATION(cli out zero) — DEVIATIONS A68, W623 */
	fct_ret = gpe_age_get(p_dev, &in, &out);
	return sprintf(p_out, "errorcode=%d age=%u sec. (ticks=%u)" ONU_CRLF, (int)fct_ret, out.age, out.ticks);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_age(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_table_entry in;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_age" ONU_CRLF
		"Short Form: gpeage" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}

	ret = onu_cli_sscanf(p_cmd, "%u", &in.index);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	in.id = 10;

	fct_ret = gpe_age(p_dev, &in);
	return sprintf(p_out, "errorcode=%d" ONU_CRLF, (int)fct_ret);
}


/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_fid_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_fid_add" ONU_CRLF
		"Short Form: gpefa" ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	/*@ #FAITHFUL-PORT(hollow cli) (W457 §4, W402 CLI-07): 7.5.1's gpefa wrapper @0x1da00
	   is a table-op wrapper — builder tuple (key 1, data 1, in 0x30, out 1), then the head anon@0x1d174
	   with get_instance 0, set = gpe_fid_add, get NULL, input_data 1 — and the helper reads a FIXED 2
	   data word(s), word-reverses them (COP id 0) and sends instance 0x3f and hashdata = data.  Ours was a 4.5.0
	   `"%u %u"' sscanf into an UN-memset entry, no swap. */
	return cli_gpe_table_op(usage, 1, 1, 0x30, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_fid_add,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_fid_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_fid_delete" ONU_CRLF
		"Short Form: gpefd" ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	/*@ #FAITHFUL-PORT(hollow cli) (W457 §4, W402 CLI-07): 7.5.1's gpefd wrapper @0x1dab4
	   is a table-op wrapper — builder tuple (key 1, data 0, in 0x10, out 1), then the head anon@0x1d174
	   with get_instance 0, set = gpe_fid_delete, get NULL, input_data 1 — and the helper reads a FIXED 1
	   data word(s), word-reverses them (COP id 0) and sends instance 0x3f and hashdata = data.  Ours was a 4.5.0
	   `"%u"' sscanf into an UN-memset entry, no swap. */
	return cli_gpe_table_op(usage, 1, 0, 0x10, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				(cli_gpe_table_set_fct)gpe_fid_delete,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
/*@ #FAITHFUL-PORT(hollow cli) (W457 §3.4, W402 CLI-06): the 48-byte frame struct the three 7.5.1 gpe_long_fwd_*
   wrappers parse into (sp+0x30 @0x84f0/0x85f4/0x86f8) and hand to the handler as `a1 = sp+0x30': the FIO_GPE_LONG_FWD_*
   wire (drv_onu_abi751_tables.c, 48 B), which our ported handlers read through `struct gpe_table_entry' (+0x04 bridge =
   instance, +0x08 ports = index, +0x0c fid = nil, +0x10.. data[0..3], +0x20.. the IPv6 group = data[4..7]). */
struct cli_gpe_long_fwd_751 {
	uint32_t dir;
	uint32_t bridge_index;
	uint32_t port_map;
	uint32_t fid;
	uint32_t include_enable;
	uint32_t source_filter_enable;
	uint32_t source_filter_pointer;
	uint32_t mld;
	uint16_t ip[8];
};
_Static_assert(sizeof(struct cli_gpe_long_fwd_751) == 48, "7.5.1 FIO_GPE_LONG_FWD_* wire is 48 B");
_Static_assert(offsetof(struct gpe_table_entry, instance) == 0x04 &&
	       offsetof(struct gpe_table_entry, index) == 0x08 &&
	       offsetof(struct gpe_table_entry, nil) == 0x0c &&
	       offsetof(struct gpe_table_entry, data) == 0x10,
	       "the long-fwd handlers read the 48-B wire through struct gpe_table_entry");

int cli_gpe_long_fwd_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_long_fwd_751 in;
	struct gpe_table_entry entry;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_long_fwd_add" ONU_CRLF
		"Short Form: gpelfa" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t dir" ONU_CRLF
		"- uint32_t bridge_index" ONU_CRLF
		"- uint32_t port_map" ONU_CRLF
		"- uint32_t fid" ONU_CRLF
		"- uint32_t include_enable" ONU_CRLF
		"- uint32_t source_filter_enable" ONU_CRLF
		"- uint32_t source_filter_pointer" ONU_CRLF
		"- uint32_t mld" ONU_CRLF
		"- uint16_t ip[8]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	/*@ #FAITHFUL-PORT(hollow cli): oracle gpelfa @0x86f8: `$LC89' "%u %u %u %u %u %u %u %u %hu[8]", `ret == 0x10' */
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u %u %u %u %u %hu[8]", &in.dir, &in.bridge_index, &in.port_map, &in.fid, &in.include_enable, &in.source_filter_enable, &in.source_filter_pointer, &in.mld, &in.ip[0]);
	if (ret != 16) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	/* the oracle passes its 48-byte frame struct itself; ours hands the same 48 bytes to the handler inside a zeroed
	   84-byte entry, because the handler's C type is the 84-byte struct (it reads only +0x04..+0x2f) */
	memset(&entry, 0, sizeof(entry));
	memcpy(&entry, &in, sizeof(in));
	fct_ret = gpe_long_fwd_add(p_dev, &entry);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
int cli_gpe_long_fwd_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_long_fwd_751 in;
	struct gpe_table_entry entry;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_long_fwd_delete" ONU_CRLF
		"Short Form: gpelfd" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t dir" ONU_CRLF
		"- uint32_t bridge_index" ONU_CRLF
		"- uint32_t port_map" ONU_CRLF
		"- uint32_t fid" ONU_CRLF
		"- uint32_t include_enable" ONU_CRLF
		"- uint32_t source_filter_enable" ONU_CRLF
		"- uint32_t source_filter_pointer" ONU_CRLF
		"- uint32_t mld" ONU_CRLF
		"- uint16_t ip[8]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	/*@ #FAITHFUL-PORT(hollow cli): oracle gpelfd @0x85f4: `$LC89' "%u %u %u %u %u %u %u %u %hu[8]", `ret == 0x10' */
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u %u %u %u %u %hu[8]", &in.dir, &in.bridge_index, &in.port_map, &in.fid, &in.include_enable, &in.source_filter_enable, &in.source_filter_pointer, &in.mld, &in.ip[0]);
	if (ret != 16) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	/* the oracle passes its 48-byte frame struct itself; ours hands the same 48 bytes to the handler inside a zeroed
	   84-byte entry, because the handler's C type is the 84-byte struct (it reads only +0x04..+0x2f) */
	memset(&entry, 0, sizeof(entry));
	memcpy(&entry, &in, sizeof(in));
	fct_ret = gpe_long_fwd_delete(p_dev, &entry);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
int cli_gpe_long_fwd_forward(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_long_fwd_751 in;
	struct gpe_table_entry entry;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_long_fwd_forward" ONU_CRLF
		"Short Form: gpelff" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t dir" ONU_CRLF
		"- uint32_t bridge_index" ONU_CRLF
		"- uint32_t port_map" ONU_CRLF
		"- uint32_t fid" ONU_CRLF
		"- uint32_t include_enable" ONU_CRLF
		"- uint32_t source_filter_enable" ONU_CRLF
		"- uint32_t source_filter_pointer" ONU_CRLF
		"- uint32_t mld" ONU_CRLF
		"- uint16_t ip[8]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	/*@ #FAITHFUL-PORT(hollow cli): oracle gpelff @0x84f0: `$LC89' "%u %u %u %u %u %u %u %u %hu[8]", `ret == 0x10' */
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u %u %u %u %u %hu[8]", &in.dir, &in.bridge_index, &in.port_map, &in.fid, &in.include_enable, &in.source_filter_enable, &in.source_filter_pointer, &in.mld, &in.ip[0]);
	if (ret != 16) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	/* the oracle passes its 48-byte frame struct itself; ours hands the same 48 bytes to the handler inside a zeroed
	   84-byte entry, because the handler's C type is the 84-byte struct (it reads only +0x04..+0x2f) */
	memset(&entry, 0, sizeof(entry));
	memcpy(&entry, &in, sizeof(in));
	fct_ret = gpe_long_fwd_forward(p_dev, &entry);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_reinit(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_reinit_table reinit_table;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_table_reinit" ONU_CRLF
		"Short Form: gpetri" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t table_id" ONU_CRLF
		ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u ", &reinit_table.table_id);

	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	fct_ret = gpe_table_reinit(p_dev, &reinit_table);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}


/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_extvlan_translate(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_table_entry in;
	struct gpe_table_entry out;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_extvlan_translate" ONU_CRLF
		"Short Form: gpeet" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		ONU_CRLF
		"- uint32_t key0" ONU_CRLF
		ONU_CRLF
		"- uint32_t key1" ONU_CRLF
		ONU_CRLF
		"- uint32_t key2" ONU_CRLF
		ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		ONU_CRLF
		"- uint32_t data0" ONU_CRLF
		ONU_CRLF
		"- uint32_t data1" ONU_CRLF
		ONU_CRLF
		"- uint32_t data2" ONU_CRLF
		ONU_CRLF
		"- uint32_t data3" ONU_CRLF
		ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u", &in.index, &in.data.message.data[0], &in.data.message.data[1], &in.data.message.data[2]);

	if (ret != 4) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&out, 0, sizeof(out));	/*@ #FAITHFUL-DEVIATION(cli out zero) — DEVIATIONS A68, W623 */
	fct_ret = gpe_ext_vlan_do(p_dev, &in, &out);
	return sprintf(p_out, "errorcode=%d index=%u data0=0x%08x data1=0x%08x data2=0x%08x data3=0x%08x" ONU_CRLF,
			(int)fct_ret,
			out.index,
			out.data.message.data[0],
			out.data.message.data[1],
			out.data.message.data[2],
			out.data.message.data[3] );
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
/*@ #STACK-FIX(999zzzzf7): `gpe_tr181_counters_cfg in` + `gpe_tr181_counters out` sat on the stack
   and WERE the whole 2104-byte frame (2192 B of prologue) -- ~26% of an 8 KB MIPS kernel stack in
   a userland-reachable CLI handler. They now live in p_dev->io_buf, which is what the ioctl path
   already hands this same handler: all three dispatchers call
   `table->p_entry2(p_dev, p_dev->io_buf, ...)`.
   One holder struct keeps both members naturally aligned instead of hand-computing an offset into
   a uint8_t array, and the bound is pinned at compile time in the idiom this file already uses.
   ⚠ SAFE BECAUSE io_buf IS PER-FILE-DESCRIPTOR: onu_open() does
   IFXOS_MemAlloc(sizeof(struct onu_device)) per open into filp->private_data, and
   io_buf[ONU_IO_BUF_SIZE] (10600 since 999zzzzv8) is a member. The CLI sources touch io_buf nowhere else.
   ⚠ AND NOTHING NEEDS FREEING, which is why all EIGHT of this function's return statements are
   untouched. A kmalloc here would have needed a kfree on each of the eight paths AND would have
   added an OOM return the oracle does not have -- this driver has exactly one kmalloc in its
   entire source. */
struct cli_tr181_iobuf {
	struct gpe_tr181_counters_cfg tr181_in;
	struct gpe_tr181_counters tr181_out;
};
typedef char cli_tr181_iobuf_fits[(sizeof(struct cli_tr181_iobuf) <= ONU_IO_BUF_SIZE) ? 1 : -1];
/*@ #FAITHFUL-999zzzzw1: the scratch struct lives at the TAIL of io_buf. The CLI ioctl passes the user's command IN
   io_buf and the handler's p_cmd points into it, so a struct at io_buf[0] was memset over the argument text before
   it was read (the verb could only print its usage). The oracle (@0x1dcd0) uses a 0x890-byte stack frame instead. */
#define CLI_TR181_IOBUF_OFFSET (ONU_IO_BUF_SIZE - sizeof(struct cli_tr181_iobuf))

static int cli_gpe_tr181_counter_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = ONU_STATUS_OK;
	struct cli_tr181_iobuf *iob =
		(struct cli_tr181_iobuf *)&p_dev->io_buf[CLI_TR181_IOBUF_OFFSET];	/*@ #FAITHFUL-999zzzzw1 */
	struct gpe_tr181_counters_cfg *in = &iob->tr181_in;
	struct gpe_tr181_counters *out = &iob->tr181_out;
	char *tok, *str;
	uint8_t i;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_tr181_counter_get" ONU_CRLF
		"Short Form: " CLI_EMPTY_CMD_HELP ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint8_t us_egress_queue_num" ONU_CRLF
		"- us_egress_queue_list[" _MKSTR(ONU_GPE_MAX_QUEUE) "]" ONU_CRLF
		"- uint8_t ds_egress_queue_num" ONU_CRLF
		"- ds_egress_queue_list[" _MKSTR(ONU_GPE_MAX_QUEUE) "]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint64_t bytes_sent" ONU_CRLF
		"- uint64_t bytes_received" ONU_CRLF
		"- uint64_t packets_sent" ONU_CRLF
		"- uint64_t packets_received" ONU_CRLF
		"- uint32_t errors_sent" ONU_CRLF
		"- uint32_t errors_received" ONU_CRLF
		"- uint32_t discard_packets_sent" ONU_CRLF
		"- uint32_t discard_packets_received" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0)
		return ret;

	/*@ #FAITHFUL-999zzzzw1: a command long enough to reach the tail struct would be zeroed by the memsets below —
	   refuse it with the usage text rather than parse half of it. */
	if ((const uint8_t *)p_cmd >= p_dev->io_buf &&
	    (const uint8_t *)p_cmd < (const uint8_t *)iob &&
	    (const uint8_t *)p_cmd + strlen(p_cmd) >= (const uint8_t *)iob)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	memset(in, 0, sizeof(*in));
	memset(out, 0, sizeof(*out));

	strncpy(p_out, p_cmd, bufsize_max);
	str = p_out;

	tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
	if (!tok)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	in->us_egress_queue_num = (uint8_t)onu_strtoul(tok, NULL, 10);

	if (in->us_egress_queue_num >= ARRAY_SIZE(in->us_egress_queue_list))
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	for (i = 0; i < in->us_egress_queue_num; i++) {
		tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
		if (!tok)
			return onu_cli_check_help("-h", usage,
						  bufsize_max, p_out);

		in->us_egress_queue_list[i] = (uint8_t)onu_strtoul(tok,NULL,10);
	}

	tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
	if (!tok)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	in->ds_egress_queue_num = (uint8_t)onu_strtoul(tok, NULL, 10);

	if (in->ds_egress_queue_num >= ARRAY_SIZE(in->ds_egress_queue_list))
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	for (i = 0; i < in->ds_egress_queue_num; i++) {
		tok = cli_next_token(&str);	/*@ #FAITHFUL-999zzzzo7: oracle jal 0x1cca8 */
		if (!tok)
			return onu_cli_check_help("-h", usage,
						  bufsize_max, p_out);

		in->ds_egress_queue_list[i] = (uint8_t)onu_strtoul(tok,NULL,10);
	}

	fct_ret = gpe_tr181_counter_get(p_dev, in, out);
	return sprintf(p_out, "errorcode=%d bytes_sent=%llu "
			      "bytes_received=%llu packets_sent=%llu "
			      "packets_received=%llu errors_sent=%u "
			      "errors_received=%u discard_packets_sent=%u "
			      "discard_packets_received=%u" ONU_CRLF,
				(int)fct_ret, out->bytes_sent,
				out->bytes_received, out->packets_sent,
				out->packets_received, out->errors_sent,
				out->errors_received, out->discard_packets_sent,
				out->discard_packets_received);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_sce_reg_print(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct sce_thread param;
	uint32_t val;
	unsigned int i;
	static const char reg_map[] = {
		REG_R0, REG_R4, REG_R8,  REG_R12, REG_L0, REG_L4, REG_PC,
		REG_R1, REG_R5, REG_R9,  REG_FP,  REG_L1, REG_L5, REG_SP,
		REG_R2, REG_R6, REG_R10, REG_GP,  REG_L2, REG_L6, REG_T,
		REG_R3, REG_R7, REG_R11, REG_ST,  REG_L3, REG_L7 };
	static const char *format[]= {
		"R0: %08X  ", "R4: %08X  ", "R8 : %08X  ","R12: %08X  ",
		"L0: %04X  ", "L4: %04X  ", "PC: %04X  ",
		"R1: %08X  ", "R5: %08X  ", "R9 : %08X  ","FP : %08X  ",
		"L1: %04X  ", "L5: %04X  ", "SP: %d  ",
		"R2: %08X  ", "R6: %08X  ", "R10: %08X  ","GP : %08X  ",
		"L2: %04X  ", "L6: %04X  ", "T : %d  ",
		"R3: %08X  ", "R7: %08X  ", "R11: %08X  ","ST : %08X  ",
		"L3: %04X  ", "L7: %04X  " };

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: sce_reg_print" ONU_CRLF
		"Short Form: scerp" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t tid" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u", &param.tid);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}

	p_out[0] = '\0';
	for (i = 0; i < ARRAY_SIZE(reg_map); i++) {
#if defined(INCLUDE_SCE_DEBUG)
		/*@ #FAITHFUL-DEVIATION(sce reg bound) — DEVIATIONS §A A58: the oracle's call @0x1c7ec passes the scanned tid
		   unbounded (the same vm → pe_base + (pe << 16) hazard as sce_reg_set). A tid > VM52 takes the oracle's own
		   failure arm (0xeeeeeeee @0x1c7fc), which is also what stock prints for any VM that is not stopped. */
		if (param.tid > VM52)
			ret = -1;
		else
			ret = sce_fw_pe_reg_get(param.tid, reg_map[i], &val);
#else
		ret = -1;
#endif		
		if (ret != 0)
			val = 0xeeeeeeee;

		sprintf(p_out + strlen(p_out), format[i], val);
		if ((i % 7) == 6)
			sprintf(p_out + strlen(p_out), "\n");
	}
	sprintf(p_out + strlen(p_out), "\n");

	return strlen(p_out) + sprintf(p_out + strlen(p_out),
				       "errorcode=%d" ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_sce_break_print(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct sce_thread param;
	int i;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: sce_break_print" ONU_CRLF
		"Short Form: scebp" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t tid" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u", &param.tid);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}

	p_out[0] = '\0';
	for (i = 0; i < SCE_MAX_BREAKPOINTS; i++) {
#if defined(INCLUDE_SCE_DEBUG)
		uint32_t addr;

		if (!sce_fw_breakpoint_get(param.tid, i, &addr))
			/* TEXTPARITY-751-ONU: %d, not %u -- the oracle's literal is
			   "Breakpoint #%d at 0x%08X\n". */
			sprintf(p_out + strlen(p_out), "Breakpoint #%d at 0x%08X\n", i, addr);
#else
		ret = -1;
#endif
	}
	return strlen(p_out) + sprintf(p_out + strlen(p_out),
				       "errorcode=%d" ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_sce_break_check(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
#if defined(INCLUDE_SCE_DEBUG)
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct sce_thread_mask out;
	int tid;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
#endif

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: sce_break_check" ONU_CRLF
		"Short Form: scebc" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t mask" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	p_out[0] = '\0';
#if defined(INCLUDE_SCE_DEBUG)
	fct_ret = sce_break_check(p_dev, &out);

	p_out[0] = '\0';
	if (out.mask > 0) {
		for (tid = 0; tid < ctrl->num_pe*4; tid++) {
			if (out.mask & (1<<tid)) {
				sprintf(p_out + strlen(p_out),
					"Reached breakpoint "
					"on tid %d\n",
					tid);
			}
		}
	}
	return strlen(p_out) + sprintf(p_out + strlen(p_out),
				       "errorcode=%d mask=0x%x " ONU_CRLF,
				       (int)fct_ret, out.mask);
#else
	return sprintf(p_out, "errorcode=-1 " ONU_CRLF);
#endif		

}

/* ============================================================================================
   the three misc verbs /etc/init.d/ssb_check.sh calls on stock and we never
   registered. Formats and payload sizes come from the oracle's own.rodata; see the patch
   header for why the quoting matters (the script parses it).
   ============================================================================================ */ /*@ #164 (patch 999t) */

static int cli_onu_ssb_check(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t in[2];			/* FIO_ONU_SSB_CHECK in  = 8  */
	uint32_t out[17];		/* FIO_ONU_SSB_CHECK out = 68 = damaged_cnt + 8 + 8 */

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_ssb_check" ONU_CRLF
		"Short Form: onusc" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t seg_num" ONU_CRLF
		"- uint32_t pattern" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t damaged_cnt" ONU_CRLF
		"- uint32_t patterns[8]" ONU_CRLF
		"- uint32_t dmgd_cell_addr[8]" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u", &in[0], &in[1]);
	if (ret != 2) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(out, 0, sizeof(out));
	/*@ onu_ssb_check is the REAL SBS0RAM march self-test since 999zzzzs2 (#376, W310): it pops
	   free segments, tests them (~525 ms each, sleeping, lockless) and never returns a failing
	   segment to the pool. `out` is exactly the 68 bytes the handler writes and the ABI row
	   declares (the oracle's own onusc wrapper uses a 68-byte stack slot too). damaged_cnt is now a
	   measurement; 0xFFFFFFFF means the free pool was empty. ⚠ The vendor's ssb_check.sh is
	   neither shipped nor enabled here; if anyone re-enables it, its damaged branch runs
	   fw_setenv (an mtd1 write) — see TASKS #374. */
	fct_ret = onu_ssb_check(p_dev, in, out);
	return sprintf(p_out, "errorcode=%d damaged_cnt=%u patterns=\"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\" dmgd_cell_addr=\"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\" " ONU_CRLF,
		(int)fct_ret, out[0],
		out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8],
		out[9], out[10], out[11], out[12], out[13], out[14], out[15], out[16]);
}

static int cli_onu_rar_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t rar[9];		/* FIO_ONU_RAR_SET in = 36 */

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_rar_set" ONU_CRLF
		"Short Form: onurars" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t rar[9]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	/*@ #FAITHFUL-PORT(hollow cli) (W457 §3.6): the oracle's format is "%u[9]" into ONE pointer (onurars @0x1c34c:
	   `$LC17', a2 = sp+0x10, `ret == 9' @0x1c3c8) — the comment here used to call it nine "%u", which the
	   relocation refutes.  onu_cli_sscanf's `[N]' arm reads 9 elements into the array, so the two forms parse the
	   same input identically; the literal is restored so the instruments compare it exactly.  The values
	   ssb_check.sh feeds back are "0x%08X" and onu_strtoul re-bases them on the 0x prefix. */
	ret = onu_cli_sscanf(p_cmd, "%u[9]", &rar[0]);
	if (ret != 9) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	/*@ SAFE to wire: onu_rar_set is a real 2-instruction wrapper onto ssb_rar_set
	   (drv_onu_ll_ssb.c:970), .ko-verified against oracle @0x1ef48 — which discards p_dev via
	   `move $4,$5` in the jal delay slot and returns -(ret != 0). */
	fct_ret = onu_rar_set(p_dev, rar);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

static int cli_onu_rar_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t rar[9];		/* FIO_ONU_RAR_GET out = 36 */

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_rar_get" ONU_CRLF
		"Short Form: onurarg" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t rar[9]" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	memset(rar, 0, sizeof(rar));
	fct_ret = onu_rar_get(p_dev, rar);
	/* ⚠ the DOUBLE QUOTES are load-bearing: ssb_check.sh recovers the value with
	      rar=${test#*rar='"'} ; rar=${rar%%'"'}
	   after a fw_printenv round trip. Oracle .rodata format, unchanged. */
	return sprintf(p_out, "errorcode=%d rar=\"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\" " ONU_CRLF,
		(int)fct_ret,
		rar[0], rar[1], rar[2], rar[3], rar[4], rar[5], rar[6], rar[7], rar[8]);
}

/* gpe_vlan_tagging_filter_get (gpevtfg) — generated by cli_wrapper_gen.py from the oracle's own usage[]
   text; payload sizes cross-checked against the live ioctl table. */ /*@ #165 */
struct cli_gpe_vlan_tagging_filter_get_in {
	uint32_t val;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_get_in_is_4[(sizeof(struct cli_gpe_vlan_tagging_filter_get_in) == 4) ? 1 : -1];

struct cli_gpe_vlan_tagging_filter_get_out {
	uint32_t index;
	uint32_t vlan_count;
	uint32_t vlan[64];
	uint32_t vlan_mask;
	uint32_t pass_on_match_enable;
	uint32_t tagged_drop_enable;
	uint32_t tagged_pass_enable;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_get_out_is_280[(sizeof(struct cli_gpe_vlan_tagging_filter_get_out) == 280) ? 1 : -1];

static int cli_gpe_vlan_tagging_filter_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_vlan_tagging_filter_get_in in;
	struct cli_gpe_vlan_tagging_filter_get_out out;
	/*@ #FAITHFUL-999zzzzo9: the oracle emits this reply in FOUR sprintf calls and prints
	   vlan_count entries, not 64 -- see the reply below. */
	uint32_t i;
	int len;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_vlan_tagging_filter_get" ONU_CRLF
		"Short Form: gpevtfg" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t val" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t vlan_count" ONU_CRLF
		"- uint32_t vlan[64]" ONU_CRLF
		"- uint32_t vlan_mask" ONU_CRLF
		"- uint32_t pass_on_match_enable" ONU_CRLF
		"- uint32_t tagged_drop_enable" ONU_CRLF
		"- uint32_t tagged_pass_enable" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	memset(&in, 0, sizeof(in));
	ret = onu_cli_sscanf(p_cmd, "%u", &in.val);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&out, 0, sizeof(out));	/*@ #FAITHFUL-DEVIATION(cli out zero) — DEVIATIONS A68 */
	fct_ret = gpe_vlan_tagging_filter_get(p_dev, &in, &out);
	/*@ #FAITHFUL-999zzzzo9 (task #318): the ORACLE builds this reply from FOUR literals and a LOOP,
	   and the loop runs vlan_count times, not 64. cli_gpe_vlan_tagging_filter_get @.text+0x1c438:
	     $LC20 .rodata.str1.4+0xa194 "errorcode=%d index=%u vlan_count=%u vlan=\"" (sprintf @0x1c4cc)
	     $LC21 .rodata.str1.4+0xa1c0 "%u "  (sprintf @0x1c4f4, in the loop body @0x1c4f0)
	     $LC22 .rodata.str1.4+0xa1c4 "\" "  (sprintf @0x1c51c, on loop exit)
	     $LC23 .rodata.str1.4+0xa1c8 "vlan_mask=%u pass_on_match_enable=%u tagged_drop_enable=%u
	                                  tagged_pass_enable=%u " (sprintf @0x1c548)
	   The loop bound is BOTH-SIDED: `sltu $2,$16,vlan_count` @0x1c508 then `bne $16,$21(=0x40)` @0x1c558,
	   i.e. i < vlan_count && i < 64, with $17 accumulating the sprintf returns (`addu $17,$17,$2`) and
	   `addu $2,$17,$2` @0x1c554 returning the total. OURS printed all 64 slots unconditionally, so a
	   filter with vlan_count=2 published 62 stale/zero VLANs to whatever parses this line.
	   ⚠ $LC23 ends with a SPACE and a NUL -- the oracle appends NO line terminator to this reply, so
	   ONU_CRLF is deliberately absent here. Verified from the bytes at .rodata.str1.4+0xa1c8..0xa219
	   and from the argument count of the sprintf @0x1c548 (four values, no %s). */
	len = sprintf(p_out, "errorcode=%d index=%u vlan_count=%u vlan=\"",
		      (int)fct_ret, out.index, out.vlan_count);
	for (i = 0; i < out.vlan_count && i < 64; i++)
		len += sprintf(p_out + len, "%u ", out.vlan[i]);
	len += sprintf(p_out + len, "\" ");
	len += sprintf(p_out + len, "vlan_mask=%u pass_on_match_enable=%u tagged_drop_enable=%u tagged_pass_enable=%u ",
		       out.vlan_mask, out.pass_on_match_enable, out.tagged_drop_enable, out.tagged_pass_enable);
	return len;
}

/*@ ==== #FAITHFUL-999zzzzm4 — the last THREE oracle-only mod_onu CLI verbs (task #359, W264 §4.1).
   Their oracle handlers parse with onu_strtoul over a hand-rolled token loop, not onu_cli_sscanf,
   which is why cli_wrapper_gen.py could not emit them and why they were held back from
   999zzzzl0-l2.  Oracle addresses (port_scoping/oracle_751/ko/mod_onu.ko, llvm-objdump-18 -d -r):

     onu_dbg_event_add            0x1dfb0  444 B   (one function, no split)
     gpe_vlan_tagging_filter_create  outer 0x1e358  128 B  ->  j 0x1e16c  parse 492 B
     gpe_vlan_tagging_filter_set     outer 0x1e5bc  128 B  ->  j 0x1e3d8  parse 484 B
     shared token helper          0x1cca8   72 B   (25 call sites in five handlers)

   All three are registered from onu_cli_misc_register (0x1e63c) at its positions 25, 26 and 27 —
   between gpeptg (24) and gpevtfg (28) — read off its onu_cli_command_add argument triples.
   ⚠ #FAITHFUL-999zzzzr1 (W297) CORRECTED these four numbers.  They used to read 24/25/26, 23 and
   27, which is the oracle's sequence with its FIRST registration (`help`, jal @0x1e658) left out
   — an off-by-one that only looked right while we registered help from onu_cli_init.  The
   oracle's 31 rows are 1 help, 2 gpets … 24 gpeptg, 25 onudea, 26 gpevtfc, 27 gpevtfs,
   28 gpevtfg, 29 onusc, 30 onurars, 31 onurarg (tail call).  */

/*@* One CLI token, the ORACLE's way.

    Oracle @0x1cca8: `tok = onu_strsep(pp, " "); if (!tok) return NULL;
    if (strlen(tok) == 0) return NULL; return tok;` — the empty-token rejection is the whole point
    of the helper existing (an onu_strsep run over "1  2" yields an empty middle token, and stock
    treats that as END OF INPUT rather than as a zero).
    ⚠ Our two OTHER users of this token shape — cli_gpe_table_op and cli_gpe_tr181_counter_get —
    call onu_strsep directly and therefore accept the empty token.  The oracle routes all five
    handlers through this one helper (25 `jal 0x1cca8` sites: 5 from its cli_gpe_table_op @0x1ccf4,
    4 from its cli_gpe_tr181_counter_get @0x1dcd0, 16 from the three below).  Converting those two
    is a behaviour change to already-gated functions and is filed as a follow-up, not smuggled in
    here. */
static char *cli_next_token(char **pp)
{
	char *tok = onu_strsep(pp, " ");

	if (tok == NULL)
		return NULL;
	if (strlen(tok) == 0)
		return NULL;

	return tok;
}

/*@ The oracle tokenises IN PLACE inside the REPLY buffer: it copies p_cmd into p_out bounded by
   bufsize_max and points the strsep cursor at p_out (gpevtfc @0x1e1b0-0x1e1e0, gpevtfs
   @0x1e420-0x1e448, onudea @0x1e054-0x1e07c — the same eight-instruction loop each time, and it
   stops at the NUL WITHOUT padding, so it is not strncpy).  Reproduced rather than replaced by a
   stack copybuf: the bound, and therefore the truncation point of an over-long command, is
   bufsize_max on stock, not sizeof(some local).
   ⚠ RESIDUAL, and it is the oracle's: with bufsize_max == 0 nothing is copied and the cursor still
   points at p_out, so the tokeniser reads whatever the reply buffer held.  The CLI never passes 0
   (drv_onu_cli_core.c sizes the buffer), and diverging here would be an ours-only bound. */
#define CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str)			\
	do {								\
		uint32_t _i;						\
		for (_i = 0; _i < (bufsize_max); _i++)			\
			if (((p_out)[_i] = (p_cmd)[_i]) == '\0')	\
				break;					\
		(str) = (p_out);					\
	} while (0)

/*@ onu_dbg_event_add's input, allocated with IFXOS_MemAlloc(0x7c8) by the oracle @0x1dfe4.
   Layout read off the stores: id at +0 (swl/swr @0x1e0c0), count at +4 (swl/swr @0x1e0d0),
   data bytes from +8 (sb @0x1e0dc, dst = base+8+count set @0x1e10c).  1984 = 0x7c0 is the
   oracle's own loop bound (sltiu $8,$7,0x7c0 @0x1e100) and 8 + 1984 == 0x7c8 exactly. */
#define CLI_ONU_DBG_EVENT_DATA_MAX 1984

struct cli_onu_dbg_event_add_in {
	uint32_t id;
	uint32_t data_count;
	uint8_t data[CLI_ONU_DBG_EVENT_DATA_MAX];
} __attribute__((packed));
typedef char cli_onu_dbg_event_add_in_is_1992[(sizeof(struct cli_onu_dbg_event_add_in) == 1992) ? 1 : -1];

static int cli_onu_dbg_event_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_onu_dbg_event_add_in *in;
	char *str;
	char *tok;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_dbg_event_add" ONU_CRLF
		"Short Form: onudea" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t id" ONU_CRLF
		"- uint8_t data[] (hex)" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	/*@ the allocation comes FIRST and its failure reply is a bare -1, before the help check
	   (@0x1dfe4 -> bnez $2 -> sprintf $LC52 "errorcode=-1\n" @0x1dffc) */
	in = (struct cli_onu_dbg_event_add_in *)
		IFXOS_MemAlloc(sizeof(struct cli_onu_dbg_event_add_in));
	if (in == NULL)
		return sprintf(p_out, "errorcode=-1" ONU_CRLF);

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		IFXOS_MemFree(in);
		return ret;
	}
	memset(in, 0, sizeof(struct cli_onu_dbg_event_add_in));

	CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str);

	tok = cli_next_token(&str);
	if (tok == NULL) {
		IFXOS_MemFree(in);
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	in->id = onu_strtoul(tok, NULL, 10);

	/*@ the data bytes are BASE 16 ($6 = 0x10 @0x1e0f4) — the usage line says so — and the loop
	   ends on the first absent token OR on count == 1984, whichever comes first; a 1985th token
	   is silently dropped, it is not an error (@0x1e100/0x1e108 fall through to the call) */
	while ((tok = cli_next_token(&str)) != NULL) {
		if (in->data_count >= CLI_ONU_DBG_EVENT_DATA_MAX)
			break;
		in->data[in->data_count] = (uint8_t) onu_strtoul(tok, NULL, 16);
		in->data_count++;
	}

	/*@ event_add(ctrl, id, data, count): $4 = *(p_dev + 0x2d94) = p_dev->ctrl (@0x1e114),
	   $5 = id, $6 = base+8, $7 = the count still live from @0x1e0e8/0x1e0fc */
	fct_ret = event_add((struct onu_control *)p_dev->ctrl, in->id,
			    in->data, in->data_count);
	IFXOS_MemFree(in);

	/* $LC25 has NO space before the newline — unlike the two gpevtf* replies below */
	return sprintf(p_out, "errorcode=%d" ONU_CRLF, (int)fct_ret);
}

/*@ The 280-byte payload both gpevtfc and gpevtfs take.  Offsets read off the parse stores
   (gpevtfc @0x1e200/0x1e220/0x1e254/0x1e290/0x1e2b0/0x1e2d0/0x1e31c, gpevtfs @0x1e46c/0x1e48c/
   .../0x1e584): index +0, vlan_count +4, vlan[64] +8, vlan_mask +0x108, pass_on_match_enable
   +0x10c, tagged_drop_enable +0x110, tagged_pass_enable +0x114; 0x118 == 280 == the memset size
   ($6 = 0x118 @0x1e190) and the in-size of both ioctl rows.  Same shape as
   struct cli_gpe_vlan_tagging_filter_get_out above. */
struct cli_gpe_vlan_tagging_filter_create_in {
	uint32_t index;
	uint32_t vlan_count;
	uint32_t vlan[64];
	uint32_t vlan_mask;
	uint32_t pass_on_match_enable;
	uint32_t tagged_drop_enable;
	uint32_t tagged_pass_enable;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_create_in_is_280[(sizeof(struct cli_gpe_vlan_tagging_filter_create_in) == 280) ? 1 : -1];

struct cli_gpe_vlan_tagging_filter_create_out {
	uint32_t val;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_create_out_is_4[(sizeof(struct cli_gpe_vlan_tagging_filter_create_out) == 4) ? 1 : -1];

/*@* The shared parse for gpevtfc/gpevtfs.  The oracle does NOT share it — it emitted two
    near-identical bodies (0x1e16c 492 B and 0x1e3d8 484 B) that differ only in the call and the
    reply — so this is a decomposition difference, not a behaviour one; every branch, bound and
    base below is taken from both bodies and they agree.
    Returns 0 on a complete parse, -1 when a token is missing or vlan_count is out of range (the
    caller then answers with the usage text, which is what both oracle bodies do @0x1e2dc /
    @0x1e548). */
static int cli_gpe_vlan_tagging_filter_parse(
	char *str,
	struct cli_gpe_vlan_tagging_filter_create_in *in)
{
	char *tok;
	uint32_t i;

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->index = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->vlan_count = onu_strtoul(tok, NULL, 10);
	/*@ sltiu $3,$2,0x40 @0x1e218 / @0x1e484 — 64 is REJECTED even though vlan[] holds 64 */
	if (in->vlan_count >= sizeof(in->vlan) / sizeof(in->vlan[0]))
		return -1;

	for (i = 0; i < in->vlan_count; i++) {
		tok = cli_next_token(&str);
		if (tok == NULL)
			return -1;
		/*@ ⚠ andi $2,$2,0xff @0x1e250 / @0x1e4bc — the ORACLE TRUNCATES each vlan entry to
		   8 bits before storing it into the 32-bit slot, so `4095` arrives as 255.  The
		   usage text says uint32_t and the wire field is 32 bits; the truncation is real
		   and it is stock's, on BOTH handlers.  Do not "fix" it. */
		in->vlan[i] = onu_strtoul(tok, NULL, 10) & 0xff;
	}

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->vlan_mask = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->pass_on_match_enable = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->tagged_drop_enable = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->tagged_pass_enable = onu_strtoul(tok, NULL, 10);

	return 0;
}

static int cli_gpe_vlan_tagging_filter_create(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_vlan_tagging_filter_create_in in;
	struct cli_gpe_vlan_tagging_filter_create_out out;
	char *str;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_vlan_tagging_filter_create" ONU_CRLF
		"Short Form: gpevtfc" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t vlan_count" ONU_CRLF
		"- uint32_t vlan[64]" ONU_CRLF
		"- uint32_t vlan_mask" ONU_CRLF
		"- uint32_t pass_on_match_enable" ONU_CRLF
		"- uint32_t tagged_drop_enable" ONU_CRLF
		"- uint32_t tagged_pass_enable" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t val" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0)
		return ret;

	memset(&in, 0, sizeof(in));
	memset(&out, 0, sizeof(out));	/*@ sw $zero,0x12c($sp) @0x1e1ac */

	CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str);

	if (cli_gpe_vlan_tagging_filter_parse(str, &in) != 0)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	fct_ret = gpe_vlan_tagging_filter_create(p_dev, &in, &out);

	return sprintf(p_out, "errorcode=%d val=%u " ONU_CRLF,
		       (int)fct_ret, out.val);
}

static int cli_gpe_vlan_tagging_filter_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_vlan_tagging_filter_create_in in;
	char *str;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_vlan_tagging_filter_set" ONU_CRLF
		"Short Form: gpevtfs" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t vlan_count" ONU_CRLF
		"- uint32_t vlan[64]" ONU_CRLF
		"- uint32_t vlan_mask" ONU_CRLF
		"- uint32_t pass_on_match_enable" ONU_CRLF
		"- uint32_t tagged_drop_enable" ONU_CRLF
		"- uint32_t tagged_pass_enable" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0)
		return ret;

	memset(&in, 0, sizeof(in));

	CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str);

	if (cli_gpe_vlan_tagging_filter_parse(str, &in) != 0)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	fct_ret = gpe_vlan_tagging_filter_set(p_dev, &in);

	/* $LC28 "errorcode=%d \n" — WITH the trailing space, unlike onudea's $LC25 */
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Register misc commands */
void onu_cli_misc_register(
	void)
{
/*@ #FAITHFUL-999zzzzr1 (W297): `help` is registered HERE, not from onu_cli_init.  The oracle's
   onu_cli_init @0x14d9c (304 B) makes ZERO onu_cli_command_add calls — it only sets the two
   .bss counters, the register mode, and calls onu_cli_misc_register + onu_cli_autogen_register
   once per pass — while the oracle's onu_cli_misc_register @0x1e63c emits help/Help as its
   FIRST registration (jal @0x1e658).  Both arrangements register help twice per onu_cli_init
   (once per CLI_COUNT/CLI_ALLOCATE pass) and both make it the first command of the pass, so
   this is an emission-placement fix with no runtime difference. */
onu_cli_command_add("help", "Help", onu_cli_help);
onu_cli_command_add("gpets", "gpe_table_set", cli_gpe_table_set);
onu_cli_command_add("gpetg", "gpe_table_get", cli_gpe_table_get);
onu_cli_command_add("gpetw", "gpe_table_write", cli_gpe_table_write);
onu_cli_command_add("gpetr", "gpe_table_read", cli_gpe_table_read);
onu_cli_command_add("gpeta", "gpe_table_add", cli_gpe_table_add);
onu_cli_command_add("gpetd", "gpe_table_delete", cli_gpe_table_delete);
onu_cli_command_add("gpetsrch", "gpe_table_search", cli_gpe_table_search);
onu_cli_command_add("gpesfwda", "gpe_short_fwd_add", cli_gpe_short_fwd_add);
onu_cli_command_add("gpesfwdd", "gpe_short_fwd_delete", cli_gpe_short_fwd_delete);
onu_cli_command_add("gpesfwdr", "gpe_short_fwd_relearn", cli_gpe_short_fwd_relearn);
onu_cli_command_add("gpeageg", "gpe_age_get", cli_gpe_age_get);
onu_cli_command_add("gpeage", "gpe_age", cli_gpe_age);
onu_cli_command_add("gpesfwdfwd", "gpe_short_fwd_forward", cli_gpe_short_fwd_forward);
onu_cli_command_add("gpefa", "gpe_fid_add", cli_gpe_fid_add);
onu_cli_command_add("gpefd", "gpe_fid_delete", cli_gpe_fid_delete);
/*@ #164 (patch 999t): 4.5.0 short forms -> the 7.5.1 names. 7.5.1 did NOT drop these verbs, as
   the task recorded — it RENAMED them: the oracle carries gpe_long_fwd_add/_delete/_forward as
   real bodies (172/572/520 B) with dump_* formatters and usage[] blocks naming exactly these
   short forms. `strings -cx gpelfwda` returning 0 was evidence about the NAME, not the verb.
   ⚠ #FAITHFUL-999zzzzr1 (W297) MOVED the three registrations to onu_cli_autogen_register, which
   is where 7.5.1 emits them (its autogen rows 188/189/190, between gpe_ipv6_reduction_unuse and
   gpeftc).  The parenthetical that used to stand here — "keeping them here is a decomposition
   difference of the same class as `help`" — was the WRONG resting place twice over: `help` is a
   misc registration in the oracle too, and both are now placed as 7.5.1 places them.  The handler
   BODIES stay in this file; see the drv_onu_cli_core.h prototype block for why. */
onu_cli_command_add("gpetri", "gpe_table_reinit", cli_gpe_table_reinit);
onu_cli_command_add("gpeet", "gpe_extvlan_translate", cli_gpe_extvlan_translate);
onu_cli_command_add(CLI_EMPTY_CMD, "gpe_tr181_counter_get", cli_gpe_tr181_counter_get);
onu_cli_command_add("scerp", "sce_reg_print", cli_sce_reg_print);
onu_cli_command_add("scebp", "sce_break_print", cli_sce_break_print);
onu_cli_command_add("scebc", "sce_break_check", cli_sce_break_check);
onu_cli_command_add("gpepts", "gpe_pe_table_set", cli_gpe_pe_table_set);
onu_cli_command_add("gpeptg", "gpe_pe_table_get", cli_gpe_pe_table_get);
/*@ #FAITHFUL-999zzzzm4 (#359): the oracle's onu_cli_misc_register registers these three HERE, at
   its positions 25/26/27, immediately after gpeptg (24) and before gpevtfg (28) — read off the
   onu_cli_command_add argument triples at 0x1e8e4/0x1e900/0x1e91c ($LC101..$LC106) with the
   handler addresses 0x1dfb0 / 0x1e358 / 0x1e5bc in $6.
   ⚠ #FAITHFUL-999zzzzr1 (W297) re-based these numbers by +1: the oracle counts `help` as its
   registration 1 and we now do too.  The parenthetical that used to follow — "gpevtfg sits at OUR
   position 0 … cosmetic and left alone" — is answered by the ORDER patch of this pair (W297 §3.2),
   which puts gpevtfg where the oracle has it (28, after gpevtfs).  */
onu_cli_command_add("onudea", "onu_dbg_event_add", cli_onu_dbg_event_add);
onu_cli_command_add("gpevtfc", "gpe_vlan_tagging_filter_create", cli_gpe_vlan_tagging_filter_create);
onu_cli_command_add("gpevtfs", "gpe_vlan_tagging_filter_set", cli_gpe_vlan_tagging_filter_set);
/*@ #165 wave 1 — the ONE verb of this wave the oracle registers from misc.
   #FAITHFUL-999zzzzr21 (W297): and it is registration 28 of 31 there, HERE, between
   gpevtfs (27) and onusc (29) — not first.  Read off the oracle's onu_cli_misc_register
   @0x1e63c, jal @0x1e94c.  With `help' at 1 (999zzzzr1) this was the last misc row out of
   place, and the 31-row sequence now equals 7.5.1's exactly. */
onu_cli_command_add("gpevtfg", "gpe_vlan_tagging_filter_get", cli_gpe_vlan_tagging_filter_get);
/*@ #164 (patch 999t): the oracle registers these three from misc too — onurarg is its 31st and
   LAST registration, emitted as a TAIL CALL (`j onu_cli_command_add` @0x1e9a8). */
onu_cli_command_add("onusc", "onu_ssb_check", cli_onu_ssb_check);
onu_cli_command_add("onurars", "onu_rar_set", cli_onu_rar_set);
onu_cli_command_add("onurarg", "onu_rar_get", cli_onu_rar_get);
}

/*! @} */

#endif
