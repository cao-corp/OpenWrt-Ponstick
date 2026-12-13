/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_prof_rows.h — THE ROW GRAMMAR of the owner's identity changes (TASKS #734; the build spec
 * port_scoping/a4_specs/W1189_identity_build_spec.md §1.3, §1.8; W1334 §5.6, step 6). PURE: no syscall, no omcid header.
 *
 * WHAT: the list options of the custom profile (a section `config profile 'u_NAME'` of /etc/config/gpon, gpon_keys.h
 * GKF_PROW / GKF_PPOLICY) hold one ROW per item. ONE grammar and ONE validator for every reader and writer of them — the option
 * validator (gpon_keys.c gk_check, per ITEM), omcid's resolver (omcid_profile.h), the export's family switches (omcid_library.c,
 * src/profile/pf_doc.c) and, through gk_form_spec's `prow:<kind>:<words>` forms, LuCI's validators and the agent's reference.
 *
 *   option                 kind            one item is
 *   gpon.u_NAME.answer     OMNG_PROW_ANSWER  CLASS.ACTION[.INSTANCE][/MASK]=RESULT   CLASS / INSTANCE 0-65535 (decimal), ACTION =
 *                                                                              one of omng_prow_action_words(), RESULT 0-7 or 9;
 *                                                                              MASK (W1208) 0x + 1-4 hex digits, 0x0001-0xffff: the
 *                                                                              request's attribute mask must EQUAL it (absent = any
 *                                                                              mask) — only for an action whose request carries one
 *                                                                              (set get get_next get_current_data set_table)
 *   gpon.u_NAME.attr       OMNG_PROW_ATTR    CLASS.N=r | rw | absent | present   N 1-16
 *   gpon.u_NAME.class      OMNG_PROW_CLASS   CLASS=absent | present
 *   gpon.u_NAME.policy     OMNG_PROW_POLICY  NAME=WORD | NAME=VALUE           NAME = a row of PROFILE_POLICY
 *                                                                              (common/profile_fields.h); WORD one of its words,
 *                                                                              or — a row with a form (iop_mask) — VALUE in that
 *                                                                              form (a `num:` form: decimal, or hex after 0x — the
 *                                                                              grammar of gpon_keys.c gk_num, omng_num_parse below)
 *   gpon.u_NAME.fact       OMNG_PROW_SWITCH  +LAYER.KIND | -LAYER.KIND        LAYER model | family, KIND one of
 *                                                                              omng_prow_switch_word(): the kind of a `sw` row
 *                                                                              of PROFILE_FACTS (common/profile_fields.h, THE
 *                                                                              vocabulary of the fact kinds), else the id of a
 *                                                                              cell row of PROFILE_FIELDS (`omcc`)
 * (r683's gpon.onu.persona_* options and their kinds QUIRK / FACT — the quirk words, the fact words, the scopes device / stack —
 * left with W1334 step 6, part O3: no word table of this file names a fact kind or a policy word; PROFILE_FACTS and
 * PROFILE_POLICY do)
 * No item holds a blank (a C reader gets a list joined by one space). What only omcid can judge (an attr row's class is one
 * it models) is the resolver's: the parser takes any class 0-65535. That a list names a NAME, or a LAYER.KIND pair, once is the
 * list's rule (gpon_keys.c), not one item's.
 *
 * THE PARSED ROW (struct omng_prow) — the members a kind does not use are 0:
 *   kind      OMNG_PROW_*
 *   cls       ANSWER / ATTR / CLASS: the ME class
 *   action    ANSWER: the index of ACTION in omng_prow_action_words() (OMNG_PACT_*)
 *   any_inst  ANSWER: 1 = no instance was given (every instance), then inst is 0
 *   inst      ANSWER: the instance
 *   mask      ANSWER: the attribute mask the request must carry, 1-0xffff; 0 = no mask given (any mask)
 *   result    ANSWER: 0-7 or 9
 *   attr      ATTR: N, 1-16
 *   access    ATTR: OMNG_PA_R | _RW | _ABSENT | _PRESENT · CLASS: OMNG_PA_ABSENT | OMNG_PA_PRESENT
 *   (SWITCH:  on 1 = +LAYER.KIND (a held statement applied), 0 = -LAYER.KIND (set aside); scope OMNG_PL_MODEL | OMNG_PL_FAMILY;
 *             pick OMNG_SW_KIND: KIND is a fact kind and word IS that kind — its row of PROFILE_FACTS, the index omcid_persona.h's
 *             OMCID_PF_* names (no table between: the parsed row is the kind) · pick OMNG_SW_CELL: KIND is a cell's row and word
 *             is its index in PROFILE_FIELDS)
 *   (POLICY:  word the index of NAME in PROFILE_POLICY (enum profile_policy_row); pick the index of WORD among its words, or
 *             OMNG_PICK_VALUE for a VALUE of its form, then num holds it)
 *
 * THE WORD TABLES (each NULL-terminated, the order fixed — a row's index is its place):
 *   omng_prow_action_words()   create delete set get get_next get_current_data set_table test — ONE vocabulary, the ledger's
 *                              (omcid_asked_action_name): the library's data and every C table spell an action this way
 *
 * WHO IMPLEMENTS WHAT (W1189 §4): this header is package C0's (the interface every other package branches from);
 * omng_prof_rows.c — the parser, the formatter and the three tables — is package C1's; gk_check's per-item call and the
 * `prow:` / `pstack:` forms are package K's.
 */
#ifndef OMNG_PROF_ROWS_H
#define OMNG_PROF_ROWS_H

#include <stdbool.h>
#include <stddef.h>

/* the kinds, in the order of the custom profile's options in the registry (omcid sizes its row arrays by OMNG_PROW__N) */
enum omng_prow_kind { OMNG_PROW_CLASS, OMNG_PROW_ATTR, OMNG_PROW_ANSWER, OMNG_PROW_POLICY, OMNG_PROW_SWITCH, OMNG_PROW__N };
/* a switch's layer (OMNG_PROW_SWITCH scope) and what its KIND is (pick), and a policy item's VALUE of its row's form
 * (OMNG_PROW_POLICY pick) */
enum { OMNG_PL_MODEL, OMNG_PL_FAMILY };
enum { OMNG_SW_KIND, OMNG_SW_CELL };
#define OMNG_PICK_VALUE 0xffu
enum { OMNG_PA_R, OMNG_PA_RW, OMNG_PA_ABSENT, OMNG_PA_PRESENT };
/* an answer row's action (the index in omng_prow_action_words()) */
enum { OMNG_PACT_CREATE, OMNG_PACT_DELETE, OMNG_PACT_SET, OMNG_PACT_GET, OMNG_PACT_GET_NEXT, OMNG_PACT_GET_CURRENT_DATA,
       OMNG_PACT_SET_TABLE, OMNG_PACT_TEST, OMNG_PACT__N };

struct omng_prow { unsigned char kind, on, any_inst, action, result, attr, access, word, scope, pick;
		   unsigned short cls, inst, mask; unsigned num; };
/* true = a request of this action (OMNG_PACT_*) carries an attribute mask, its content's first two bytes (G.988 A.2 / A.3: Set,
 * Get, Get next, Get current data; Set table: mask + rows) — the actions an answer row may key on a MASK */
bool omng_prow_action_masked(unsigned action);

/*@ one ITEM of a row option -> *out. false = not a row of that kind: why (cap bytes, may be NULL) says so in plain words,
 * without a reference to this file (the page and the agent show it) */
bool omng_prow_parse(enum omng_prow_kind kind, const char *item, struct omng_prow *out, char *why, size_t cap);
/* the canonical text: parse(format(r)) == r */
void omng_prow_format(const struct omng_prow *r, char *out, size_t cap);
const char *const *omng_prow_action_words(void);   /* the eight actions an answer row may name */
/* the KINDs a switch may name, in order — the kind of every `sw` row of PROFILE_FACTS (the enum's order), then the id
 * of every PROFILE_FIELDS row with a cell coordinate; NULL past the last. Read from the tables, no list of its own */ /*@ W1334 §5.6 */
const char *omng_prow_switch_word(unsigned i);
/* a parsed switch's KIND as text (its row's kind, or its cell row's id; "" for a row that is no switch) */
const char *omng_prow_switch_kind(const struct omng_prow *r);
const char *const *omng_prow_layer_words(void);    /* model family (OMNG_PL_*) */
/* THE number grammar of a `num:` form (gpon_keys.h gk_num: decimal digits — a leading 0 is decimal —, or 0x / 0X and hex
 * digits; no sign, no blank; at most 4294967295): true + *out (may be NULL) */
bool omng_num_parse(const char *s, unsigned *out);
/* the most items a row list holds (gpon_keys.h: class, attr, answer 32; policy, fact 16) */
#define OMNG_PROW_MAX 32u

#endif
