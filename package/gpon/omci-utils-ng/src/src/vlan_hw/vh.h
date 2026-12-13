/* SPDX-License-Identifier: GPL-2.0-only */
/*@ vh.h — `omng vlan_hw`: what the packet engine does to VLAN tags, read back from the GPE's tables (TASKS #542, the VLAN view's
 * hardware column; oracle evidence and the tool's notes: port_scoping/a4_specs/W642_gpe_vlan_tables.md; the document: STATUS_SCHEMA.md §15).
 *
 * One walk, ON DEMAND (the VLAN view's open; rpcd caches the answer 60 s), over the driver CLI on its own /dev/onu0 handle:
 *
 *   GEM ports       gpegpg <id> for every GEM port ID     IND   kept when errorcode == 0 (W631)
 *   GEM table rows  gpetr 33|25 <gpix>                    COP   per kept GEM port: US row ext VLAN w0[15]/w0[14:8]/w0[21:20]/w0[19],
 *                                                               DS row ext VLAN w2[20]/w2[19:13]/w2[11:10], LAN port, bridge ports
 *   LAN ports       gpetr 67 <0..7>                       MBX   PE LAN-port rows (W642 §1.6): the UNI's ext VLAN pointers
 *   bridge ports    gpetr 65 <0..87>                      MBX   PE bridge-port rows (§1.5): tagging filters + untagged drop
 *   tagging filters gpevtfg <k>                           COP   per referenced filter: mask, mode bits, its TCI list (§1.4)
 *   ext VLAN sets   gpetr 41 <i>, then 42|43 <ptr+k>      COP   per referenced set: TPIDs + rule pointer (§1.1), then rule and
 *                                                               treatment rows from the pointer until the end bit (§3), ≤ 64
 *
 * ⛔ Read-only: every command is a getter of vh_verbs[]; `gpetr` is built ONLY by vh_cmd_tr, for the seven tables above and a
 * row inside that table (the COP READ takes the row unmasked in 7.5.1 — W631 §2.4; the PE read does not bound it — W642 §2.2).
 * Every rule row is decoded twice: `filter` / `treatment` = the oracle-named fields (W642 §1.2/§1.3), and `from` / `to` = what it
 * does, in model.uc's ME 171 vocabulary (rule_public) so the page can put OMCI's rule and the chip's side by side (W642 §4 —
 * INFERENCE, see the limits there). PURE tier: the walk and its JSON over a caller-supplied CLI function (host-tested).
 */
#ifndef VH_H
#define VH_H

#include "base/base.h"
#include "str/str.h"
#include "qh.h"

#define VH_VERSION "1"
#define VH_GEM_IDS 4096u        /* ONU_GPE_MAX_GEM_PORT_ID */
#define VH_GPIX 256u            /* GEM port table rows */
#define VH_TBL_DS_GEM 25u       /* 0x19: 256 x 128 bit */ /*@ W631 §1.0 */
#define VH_TBL_US_GEM 33u       /* 0x21: 256 x 64 bit */
#define VH_TBL_EXT_VLAN 41u     /* 0x29: 128 x 64 bit */ /*@ W642 §1.0 */
#define VH_TBL_RULE 42u         /* 0x2a: 1024 x 64 bit */
#define VH_TBL_TREAT 43u        /* 0x2b: 1024 x 64 bit */
#define VH_TBL_BRIDGE_PORT 65u  /* 0x41: PE, 88 x 128 bit */
#define VH_TBL_LAN_PORT 67u     /* 0x43: PE, 8 x 256 bit */
#define VH_EXT_VLANS 128u
#define VH_RULE_ROWS 1024u
#define VH_MAX_VLANS 64u        /* ONU_GPE_MAX_VLANS: gpe_ext_vlan_set's `sltiu 0x41` */ /*@ W642 §3 */
#define VH_BRIDGE_PORTS 88u
#define VH_LAN_PORTS 8u
#define VH_FILTERS 128u         /* ONU_GPE_TAGGING_FILTER_TABLE_SIZE */
#define VH_MAX_TCIS 64u         /* gpe_vlan_tagging_filter_get's list bound */

struct vh_verb { const char *verb; const char *cls; };
extern const struct vh_verb vh_verbs[];
extern const u32 vh_verbs_n;
bool vh_verb_ok(const char *verb);
/* "<verb> <arg>" (gpegpg, gpevtfg): its length, or -1 = refused (not in vh_verbs[], `gpetr`, a never-list verb, no room) */
int vh_cmd(char *buf, u32 cap, const char *verb, u32 arg);
/* rows of a table vh_cmd_tr accepts (0 = not one of ours) and the words its `gpetr` reply carries */
u32 vh_table_rows(u32 table);
u32 vh_table_words(u32 table);
bool vh_table_reversed(u32 table);   /* COP tables print word-reversed (gpe_table_raw_swap), PE tables in data order */
/* "gpetr <table> <row>": its length, or -1 = refused (a table not in the list above, a row >= its size, no room) */
int vh_cmd_tr(char *buf, u32 cap, u32 table, u32 row);

/* ---- the pure decoders (also the unit tests' and the page's contract) ---- */
/* one ext VLAN rule row + its treatment row (DATA order: r[0] = the formatter's w0): the `rules[]` item appended to sb —
 * row, treatment_valid, raw ("rule w0 w1 treatment w0 w1", hex), filter, treatment, from, to, unnamed_bits. */
void vh_rule_json(strbuf *sb, u32 row, const u32 r[2], const u32 t[2]);

/*@ The walk: appends the vlan_hw SECTION ({"gem_ports":[…],"lan_ports":[…],"bridge_ports":[…],"tagging_filters":[…],
 * "ext_vlans":[…],"calls":N,"errors":[…],"cost_ms":N}) to sb. The transport, the error notes and the options are qos_hw's
 * (qh.h struct qh_io / qh_opts, qh_xchg / qh_note: ONE io core, W1355 TASKS #792 X4). */
void vh_collect(struct qh_io *io, strbuf *sb, const struct qh_opts *o);

#endif
