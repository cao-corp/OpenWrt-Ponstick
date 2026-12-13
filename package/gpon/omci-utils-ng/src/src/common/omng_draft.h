/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_draft.h — THE PROFILE DRAFT: a set of the owner's identity options proposed before anything is written (W1230; the design
 * port_scoping/a4_specs/W1225_model_chooser_profile_builder_design.md §3.6 / §3.7, decided W1228). ONE grammar for its two
 * consumers, so a page sends the same draft to both:
 *   omcid's ubus method `profile_resolve`   what the OLT would see with the draft laid over the saved configuration (omcid's own
 *                                           resolver, omcid_config.h omcid_cfg_resolve_draft — never a second implementation)
 *   `omng profile try`                      the same set tried through the agent API's journal (src/profile/profile.c)
 * PURE (host + mips): no syscall.
 *
 * THE DRAFT is one JSON object {"gpon.onu.OPTION": VALUE, …}:
 *   OPTION  an option of gpon_keys.h GPON_KEYS[] flagged GK_OLT (the label, model, family and change options: what the OLT sees of
 *           the module) — never a credential, a delivery option or the hardware's (gpon_keys.h GK_OLT); each at most once
 *   VALUE   a string — a scalar's value, or a list's items separated by blanks (how a C reader gets a UCI list) — or an array of
 *           strings, a list's items (a list option only: gk_list_max > 0). "" or [] = the option UNSET: the model's or the module's
 *           value applies (UCI's `delete`, the journal's `uci:KEY=`)
 * W1334 §5.6 (step 6): beside "gpon.onu.OPTION", "gpon.u_NAME.OPTION" — an option of ONE custom profile section (its row the
 *           registry's TYPE key gpon.@profile.OPTION, gpon_keys.h gk_row); keys of two sections are refused, named. Which section
 *           the draft may set — the one the draft's own gpon.onu.persona names, else the saved one's — needs the saved value:
 *           omng_draft_section() judges it, the consumer passing what it read (omcid's profile_resolve: omcid_config.c
 *           omcid_cfg_resolve_draft, part O5b). The draft's options are laid over the saved section of that name as a Save
 *           lays them (its kind kept; over nothing when none is saved, a profile made); "" / [] unsets, as for any option
 * BOUNDS: at most every GK_OLT option once; a value at most OMNG_DRAFT_VALUE bytes as UCI joins it (the longest valid row option:
 * 32 answers of 31 characters + the blanks, omcid_config.h OMCID_CFG_ROWS_TEXT); a list at most the option's own maximum
 * (gk_list_max: 16 or 32); a list item non-empty with no blank; no control character anywhere. A draft past a bound is REFUSED
 * whole, the bound named — never cut.
 * Nothing here judges a VALUE beyond its shape: THE validator (gpon_keys.c gk_check) and omcid's resolver do, and each consumer
 * says which it runs (omcid_profile_draft_render's `checks` — per option, and per item of a list: gpon_keys.h gk_check_items —
 * and `owner.changes[]`; the journal's own key check). */
#ifndef OMNG_DRAFT_H
#define OMNG_DRAFT_H

#include "base/base.h"
#include "str/str.h"

#define OMNG_DRAFT_KEYS  32u          /* >= the GK_OLT options + one custom profile's options (keys_test.c counts them) */
#define OMNG_DRAFT_VALUE 1088u        /* omcid_config.h OMCID_CFG_ROWS_TEXT */
#define OMNG_DRAFT_TEXT_MAX 16384u    /* the whole draft as JSON text (the ubus glue refuses a longer one) */
#define OMNG_DRAFT_KEY_MAX 48u        /* the longest key: gpon.u_ + 22 + . + an option of a profile section */

struct omng_draft_kv {
	char key[OMNG_DRAFT_KEY_MAX];  /* the option's full path as given (gpon.onu.OPTION, gpon.u_NAME.OPTION) */
	bool list;                    /* a list option (its items in val, separated by one blank) */
	char val[OMNG_DRAFT_VALUE + 1];   /* "" = unset */
};
struct omng_draft {
	u32 n;
	char section[25];             /* the custom profile section the draft's gpon.u_NAME keys name ("" = none) */ /*@ W1334 §5.6 */
	struct omng_draft_kv kv[OMNG_DRAFT_KEYS];
};

/* text[0..n) -> *d. 0, or -1 and why (plain words, naming the option and the bound; nothing is kept in *d then) */
int omng_draft_parse(const char *text, u32 n, struct omng_draft *d, char *why, u32 cap);
/* the draft's entry for KEY (a full UCI path), NULL = the draft does not set it */
const struct omng_draft_kv *omng_draft_find(const struct omng_draft *d, const char *key);
/* the journal's change words for d (src/agent/agent.uc's syntax, which composes the changes of one option into one): a scalar
 * "uci:KEY=VALUE", an unset option "uci:KEY=", a list "uci:KEY=" then "uci:KEY+=ITEM" per item. The words are written into buf
 * (NUL-separated) and pointed to from words[]; returns how many, or -1 when buf or max is too small */
int  omng_draft_words(const struct omng_draft *d, char *buf, u32 cap, const char **words, u32 max);
/* the GK_OLT options of the registry: their count (the tests: OMNG_DRAFT_KEYS holds them) */
u32  omng_draft_olt_keys(void);
/* the options a custom profile section has (gpon.@profile.* rows: OMNG_DRAFT_KEYS holds them beside the GK_OLT ones) */ /*@ W1334 §5.6 */
u32  omng_draft_profile_keys(void);
/* may the draft set the section its gpon.u_NAME keys name? It may set the section gpon.onu.persona names — the
 * draft's own value when it sets one, else saved_persona (what the consumer read of the saved configuration; NULL = none).
 * 0 (no section key, or the right one), or -1 and why (plain words, naming the key and both sections) */ /*@ W1334 §5.6 */
int  omng_draft_section(const struct omng_draft *d, const char *saved_persona, char *why, u32 cap);

#endif
