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

/*@ #FAITHFUL-PORT(ioctl trace) — 999zzzzzzzzz91 (#473, FIX10): 7.5.1's ioctl-trace formatters, GENERATED FROM THE ORACLE by
   port_scoping/patch_scripts/gen_999zzzzzzzzz91_onu_dump_formatters.py. Each dump_X(p_out, p_data_in) renders the INPUT payload of
   one ioctl as the equivalent `onu' CLI command; the executor (onu_io_copy) calls it through the table's dump column and posts the
   text as event 12 while ioctl_trace_mode is on. Format strings are 7.5.1's own .rodata literals, arguments are the payload reads
   7.5.1 makes (width and offset solved by executing each oracle function, then named from our DWARF). Verified byte-identical in
   output and return value against the oracle by port_scoping/scripts/dump_exec_diff.py. Regenerate — do not hand-edit. */

#ifdef INCLUDE_CLI_DUMP_SUPPORT

/** \addtogroup ONU_CLI_DUMP_COMMANDS
   @{
*/

/*@ 7.5.1 dump_onu_event_enable_set @0x1ba00 (28 B), payload read as struct onu_event_mask */
int dump_onu_event_enable_set(char *p_out, const void *p_data_in)
{
	const struct onu_event_mask *param = p_data_in;

	return sprintf(p_out, "onu_event_enable_set %u%s", param->val, ONU_CRLF);
}

/*@ 7.5.1 dump_onu_event_enable_get @0x1ba1c (12 B) */
int dump_onu_event_enable_get(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_event_enable_get" ONU_CRLF);
}

/*@ 7.5.1 dump_NULL @0x1baf8 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_NULL(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_onu_reset @0x1bb00 (12 B) */
int dump_onu_reset(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_reset" ONU_CRLF);
}

/*@ 7.5.1 dump_gpe_table_reinit @0x1bb0c (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_table_reinit(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 anon@0x1ba30 (200 B, no symbol): the body shared by the ten gpe_table_entry_* / gpe_short_fwd_* formatters, each a
   12-byte stub that loads its verb into $a2 and `j`s here. It prints the verb, id (+0), index (+8), the literal 8 (the word
   count), then the eight data words (+0x10..+0x2c) as "0x%08x ", then ONU_CRLF, and returns the summed length. */
static int dump_gpe_table_entry(char *p_out, const void *p_data_in, const char *cmd)
{
	const struct gpe_table_entry *param = p_data_in;
	int cnt, i;

	cnt = sprintf(p_out, "%s %u %u %u ", cmd, param->id, param->index, 8U);
	for (i = 0; i < 8; i++)
		cnt += sprintf(p_out + cnt, "0x%08x ", dump_rd32(&param->data, 4 * i));
	cnt += sprintf(p_out + cnt, "%s", ONU_CRLF);
	return cnt;
}

/*@ 7.5.1 dump_gpe_table_entry_set @0x1bb14 (12 B): `j' to the shared body above with "gpe_table_set". */
int dump_gpe_table_entry_set(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_set");
}

/*@ 7.5.1 dump_gpe_table_entry_get @0x1bb20 (12 B): `j' to the shared body above with "gpe_table_get". */
int dump_gpe_table_entry_get(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_get");
}

/*@ 7.5.1 dump_gpe_table_entry_add @0x1bb2c (12 B): `j' to the shared body above with "gpe_table_add". */
int dump_gpe_table_entry_add(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_add");
}

/*@ 7.5.1 dump_gpe_table_entry_delete @0x1bb38 (12 B): `j' to the shared body above with "gpe_table_delete". */
int dump_gpe_table_entry_delete(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_delete");
}

/*@ 7.5.1 dump_gpe_table_entry_search @0x1bb44 (12 B): `j' to the shared body above with "gpe_table_entry_search". */
int dump_gpe_table_entry_search(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_entry_search");
}

/*@ 7.5.1 dump_gpe_table_entry_read @0x1bb50 (60 B), payload read as struct gpe_table */
int dump_gpe_table_entry_read(char *p_out, const void *p_data_in)
{
	const struct gpe_table *param = p_data_in;

	return sprintf(p_out, "%s %u %u" ONU_CRLF, "gpe_table_read", param->id, param->index);
}

/*@ 7.5.1 dump_gpe_table_entry_write @0x1bb8c (12 B): `j' to the shared body above with "gpe_table_write". */
int dump_gpe_table_entry_write(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_write");
}

/*@ 7.5.1 dump_gpe_bridge_port_cfg_set @0x1bb98 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_bridge_port_cfg_set(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_ext_vlan_get @0x1bba0 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_ext_vlan_get(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_ext_vlan_set @0x1bba8 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_ext_vlan_set(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_ext_vlan_do @0x1bbb0 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_ext_vlan_do(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_fid_add @0x1bbb8 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_fid_add(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_fid_delete @0x1bbc0 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_fid_delete(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_cop_table0_read @0x1bbc8 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_cop_table0_read(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_short_fwd_add @0x1bbd0 (12 B): `j' to the shared body above with "gpe_short_fwd_add". */
int dump_gpe_short_fwd_add(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_add");
}

/*@ 7.5.1 dump_gpe_short_fwd_delete @0x1bbdc (12 B): `j' to the shared body above with "gpe_short_fwd_delete". */
int dump_gpe_short_fwd_delete(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_delete");
}

/*@ 7.5.1 dump_gpe_short_fwd_relearn @0x1bbe8 (12 B): `j' to the shared body above with "gpe_short_fwd_relearn". */
int dump_gpe_short_fwd_relearn(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_relearn");
}

/*@ 7.5.1 dump_gpe_short_fwd_forward @0x1bbf4 (12 B): `j' to the shared body above with "gpe_short_fwd_forward". */
int dump_gpe_short_fwd_forward(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_forward");
}

/*@ 7.5.1 dump_gpe_short_fwd_ipv4_mc_filter_add @0x1bc00 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_short_fwd_ipv4_mc_filter_add(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_long_fwd_ipv6_mc_filter_add @0x1bc08 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_long_fwd_ipv6_mc_filter_add(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_age_get @0x1bc10 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_age_get(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_age @0x1bc18 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_age(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_ext_vlan_custom_set @0x1bc20 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_ext_vlan_custom_set(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_ext_vlan_custom_get @0x1bc28 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_ext_vlan_custom_get(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_ploam_ds_extract @0x1bc30 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_ploam_ds_extract(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_ploam_us_insert @0x1bc38 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_ploam_us_insert(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_ploam_us_extract @0x1bc40 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_ploam_us_extract(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_activity_get @0x1bc48 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_activity_get(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_tr181_counter_get @0x1bc50 (12 B) */
int dump_gpe_tr181_counter_get(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "gpe_tr181_counter_get" ONU_CRLF);
}

/*@ 7.5.1 dump_gpe_vlan_tagging_filter_create @0x1bc5c (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_vlan_tagging_filter_create(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_vlan_tagging_filter_get @0x1bc64 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_vlan_tagging_filter_get(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_vlan_tagging_filter_set @0x1bc6c (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_vlan_tagging_filter_set(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_omci_window_set @0x1bc74 (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_omci_window_set(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_gpe_omci_mt_enable_set @0x1bc7c (8 B): `jr $ra; move $2,$zero' - traces nothing (the executor's `blez' skips event 12). */
int dump_gpe_omci_mt_enable_set(char *p_out, const void *p_data_in)
{
	return 0;
}

/*@ 7.5.1 dump_onu_ssb_check @0x1bc84 (60 B), payload read at the oracle's offsets (no struct on our side) */
int dump_onu_ssb_check(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_ssb_check %u %u%s", dump_rd32(p_data_in, 0), dump_rd32(p_data_in, 4), ONU_CRLF);
}

/*@ 7.5.1 dump_onu_rar_get @0x1bcc0 (12 B) */
int dump_onu_rar_get(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_rar_get" ONU_CRLF);
}

/*@ 7.5.1 dump_onu_rar_set @0x1bccc (144 B), payload read at the oracle's offsets (no struct on our side) */
int dump_onu_rar_set(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_rar_set \"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\"%s", dump_rd32(p_data_in, 0), dump_rd32(p_data_in, 4), dump_rd32(p_data_in, 8), dump_rd32(p_data_in, 12), dump_rd32(p_data_in, 16), dump_rd32(p_data_in, 20), dump_rd32(p_data_in, 24), dump_rd32(p_data_in, 28), dump_rd32(p_data_in, 32), ONU_CRLF);
}

/*! @} */

#endif
