/* SPDX-License-Identifier: GPL-2.0-only */
/*@ qos_hw.c — `omng qos_hw`: the GPE's QoS configuration as the hardware holds it, one JSON document on stdout (TASKS #498
 * phase 5; contract DESIGN_LIVE_PAGES_498.md §17.2, the walk and its verbs: qh.h, notes: IMPL_QOS_HW.md).
 *
 *   qos_hw                      every T-CONT, enabled scheduler / shaper / queue (with its scheduler path), meter, GEM port
 *                               (with its US / DS GEM port table row: upstream queue, egress port, T-CONT) and used egress port
 *   qos_hw --gem-ids 1,2,…      look up only these GEM port IDs (<= 64) instead of walking all 4096
 *   qos_hw --gem-max N          walk GEM port IDs 0..N-1 only (0 = none)
 *
 * Every command is a getter of qh_verbs[] (qh_cmd refuses anything else). The front end — options, the device, the envelope, the
 * exit codes — is qh_main.c's, shared with vlan_hw (W1355, TASKS #792 X4); this file says what is qos_hw's own.
 */
#include "qh.h"

static char out[512 * 1024];                       /* the largest walk (every GEM port ID valid) fits; real ones are ~50 KB */

static const struct qh_tool QOS_HW = {
	"qos_hw", "omci-utils-ng qos_hw " QH_VERSION,
	"the GPE QoS configuration read back (getters only), one omci-ng/1 JSON document (tool qos_hw) on stdout",
	"{\"tconts\":[],\"gem_ports\":[],\"queues\":[],\"schedulers\":[],\"shapers\":[],\"meters\":[],"
	"\"egress_ports\":[],\"calls\":0,\"errors\":[\"no_device\"],\"cost_ms\":0}",
	out, sizeof out, qh_collect,
};

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return qh_main(&QOS_HW, argc, argv);
}
