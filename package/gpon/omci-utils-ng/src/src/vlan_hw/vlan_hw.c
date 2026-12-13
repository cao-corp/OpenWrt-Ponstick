/* SPDX-License-Identifier: GPL-2.0-only */
/*@ vlan_hw.c — `omng vlan_hw`: what the packet engine does to VLAN tags, as its tables hold it — one JSON document on stdout
 * (TASKS #542; the walk and its verbs: vh.h; oracle evidence: port_scoping/a4_specs/W642_gpe_vlan_tables.md; notes:
 * port_scoping/omci_utils/STATUS_SCHEMA.md §15).
 *
 *   vlan_hw                     every GEM port ID (its US/DS ext VLAN pointers), LAN port, bridge port, the tagging filters
 *                               and the extended VLAN rule sets they point at, every rule decoded
 *   vlan_hw --gem-ids 1,2,…     look up only these GEM port IDs (<= 64) instead of walking all 4096
 *   vlan_hw --gem-max N         walk GEM port IDs 0..N-1 only (0 = none)
 *
 * Every command is a getter of vh_verbs[] (vh_cmd / vh_cmd_tr refuse anything else). The front end — options, the device, the
 * envelope, the exit codes — is src/qos_hw/qh_main.c's, shared with qos_hw (W1355, TASKS #792 X4); this file says what is
 * vlan_hw's own.
 */
#include "vh.h"
#include "qh.h"

_Static_assert(VH_GEM_IDS == QH_GEM_IDS, "qh_main.c bounds --gem-ids / --gem-max by QH_GEM_IDS");

static char out[1024 * 1024];             /* 64 rules of 128 sets would not fit, and cannot exist: 16 sets x 64 rows fill the
                                             1024-row rule table; a real answer is a few KB */ /*@ W642 §3 */

static const struct qh_tool VLAN_HW = {
	"vlan_hw", "omci-utils-ng vlan_hw " VH_VERSION,
	"the GPE's VLAN tables read back (getters only), one omci-ng/1 JSON document (tool vlan_hw) on stdout",
	"{\"gem_ports\":[],\"lan_ports\":[],\"bridge_ports\":[],\"tagging_filters\":[],\"ext_vlans\":[],"
	"\"calls\":0,\"errors\":[\"no_device\"],\"cost_ms\":0}",
	out, sizeof out, vh_collect,
};

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return qh_main(&VLAN_HW, argc, argv);
}
