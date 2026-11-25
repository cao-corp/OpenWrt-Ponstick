/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_config.c — OUR omcid configures itself from UCI (TASKS #619, DECISIONS D34; omcid_config.h; W1189: the profile in
 * force, omcid_profile.h — the scalars by R3 and the shape by R4 are resolved here).
 * PURE tier (host + mips): every input through struct omcid_cfg_io.
 *
 * WHAT IT REPRODUCES (DATA: the r653 omcid.sh, pinned at src/omcid/mibequiv/omcid.sh.r653 — the line numbers below are
 * that file's):
 *   Phase 1 (:244-271)  the template: uci mib_file unless empty or "auto.ini" (no existence test: a missing file fails
 *                       omcid's load, as it did); else uni_type (lower-cased) "veip" -> data_1v_8q.ini, with veip_layout
 *                       matching [Pp][Rr][Xx]126 -> prx126; anything else -> data_1g_8q_us1280_ds512.ini. W1189 (R4): the
 *                       base's own template, else the module's template the base names, stands between the named one and
 *                       the automatic one; uni_type / veip_layout resolve the owner's option -> the base's -> pptp / stock.
 *                       (omcid.sh read the U-Boot variable mib_file first — `fw_printenv X | cut -f2 -d=` — and it won
 *                       when /etc/mibs/<it> was a file: no longer read, OMCID-FIX(uboot overrides gone).)
 *   Phase 3 (:287-292)  -o: uci omcc_version when set, else 160.
 *   Phase 4 (:300-316)  -g: `uci -q get network.lct.device || uci -q get network.lct.ifname` — lct0..lct3 -> -g1..-g4,
 *                       lct8 -> -g9, anything else none. Here the device netifd uses (W1035): its own answer
 *                       (`network.interface.lct status`, io->lct_netifd) when it has the interface, else netifd's rule
 *                       over the configuration — .device, else the first word of the legacy .ifname (a restored stock2 /
 *                       vendor archive names lct by ifname only) — THE rule config_onu's LAN_PORT filter reads too
 *                       (gpon_keys.c gk_lct_device; W906 to W1035 read .device only, so such a unit built no LCT ME).
 *   Phase 5 (:320-328)  -i: uci omci_iop_mask, else the base's iop_mask (W1189 R3), else 0. (omcid.sh read the U-Boot
 *                       variable omci_iop_mask first: no longer read, OMCID-FIX(uboot overrides gone).)
 *   Phase 7 (:342-354)  -d: uci omci_log_level when it is one digit 0-4 (blanks around it ignored, as `echo $v` did), else
 *                       3 (W855: omcid.sh took 0-7, and omcid ignored 5-7 — a bug not copied, OMCID_LOG_LEVEL_MAX); -l: /dev/console when omci_log_to_console is set (ANY value, '0' too — stock2's test), else
 *                       /tmp/log/omcid_debug.
 *   Phase 7b (:380-452) the transform stage's configuration (omcid_config.h): 7b.2 prx126 first, then the slot (pon_slot,
 *                       else 14 with prx126). 7b.1 / 7b.3 (the identity) are part of the identity below since TASKS #621.
 *   the identity        (TASKS #621, ident_resolve; omcid_config.h "the identity") — not omcid.sh's alone: the bytes r657 put
 *                       on the wire through config_onu's EEPROM write (config_onu.c id_desired / id_effective),
 *                       7b.1 / 7b.3 and the shipped answer rules (00-answers.rules at r657, kept as
 *                       src/rules/test/fixtures/00-answers.r657.rules); proved by `make test-ident-matrix`. A file in
 *                       the pre-D17 "old format" (mib_customized present, or stock's default triple) is applied as it
 *                       is, as config_onu applies it since W908 (#658 D2: upgrades keep settings from r604 on, whose
 *                       files are past it) — r657 kept the EEPROM identity for such a file.
 * NOT reproduced, on purpose (each a DEVIATIONS §G "OUR omcid configures itself" item):
 *   7b.5 (ME 158 removed unless olt_remote_debug is '1') — DECISIONS D35: ME 158 is always in the MIB;
 *   Phase 2 (/tmp/omci_status + its one-time `uci commit gpon`), Phase 6 (`omcid -h | grep -c OMCI`, logged only),
 *   Phase 7d (/tmp/dual_vlan.conf) — read by nothing (DESIGN_NATIVE_CONFIG F11, §1.4, D21(3));
 *   the shell's word splitting / globbing of the unquoted values: a value is ONE word here (a mib_file with a blank was
 *   the first word only; an omcc_version of blanks only made omcid exit — it still does: "Invalid value");
 *   a pon_slot that is not a number 0..255 (LuCI accepts 0..255 only): omcid.sh's `printf %02x` wrote 00 for text and
 *   three hex digits for 256+ (an instance token the loader read as another id); here it is IGNORED with a log line,
 *   as if unset.
 * Phase 0's failsafe sleep and the `config_onu omcid_record` line stay in the init script (TASKS #619: until #620). */
#include "omcid.h"
#include "omcid_config.h"
#include "../common/omng_draft.h"   /* W1230: the profile draft */
#include "omcid_persona.h"          /* TASKS #687: the persona the configured identity names */
#include "omcid_library.h"          /* W1091: the persona library in force */
#include "omcid_profile.h"          /* W1189: the status document's `persona` member */
#include "../common/omng_ident.h"
#include "../common/omng_status.h"
#include "../config_onu/co_pure.h"   /* co_trim: config_onu reads the identity texts trimmed (TASKS #621) */
#include "../common/omng_loid.h"     /* the LOID pair's rule, shared with config_onu's credential check (W876) */
#include "../common/gpon_keys.h"     /* W1036: THE option validator (gk_check) and number grammar (gk_num) for -o / -i / pon_slot */
#include "str/str.h"
#include "parse/parse.h"
#include <stddef.h>
#include <string.h>
#include <stdio.h>

const char *omcid_src_name(u8 src)
{
	switch (src) {
	case OMCID_SRC_AUTO: return "auto";
	case OMCID_SRC_UCI:  return "uci";
	case OMCID_SRC_ARGV: return "argv";
	case OMCID_SRC_PERSONA: return "persona";
	default:             return "default";
	}
}

/* `config_get` / `uci -q get`: true when the option exists (out = its value, "" when empty); false + out "" otherwise */
static bool uget(const struct omcid_cfg_io *io, const char *path, char *out, u32 cap)
{
	out[0] = 0;
	if (!io || !io->uci_get)
		return false;
	if (io->uci_get(io->user, path, out, cap) < 0) {
		out[0] = 0;
		return false;
	}
	co_trim(out);   /* W1036 (gpon_keys.h BLANKS): a blank at either end is never part of a value (omcid.sh's unquoted $v) */
	return true;
}

/* `fw_printenv NAME 2>&- | cut -f2 -d=`: the value up to a second '=' ("" = unset or empty) */
static void eget(const struct omcid_cfg_io *io, const char *name, char *out, u32 cap)
{
	char *eq;
	out[0] = 0;
	if (!io || !io->env_get || io->env_get(io->user, name, out, cap) != 0) {
		out[0] = 0;
		return;
	}
	out[cap - 1] = 0;
	eq = strchr(out, '=');
	if (eq)
		*eq = 0;
}

static char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? (char)(ch - 'A' + 'a') : ch; }

static bool eq_nocase(const char *a, const char *b)
{
	for (; *a && *b; a++, b++)
		if (lower(*a) != lower(*b))
			return false;
	return !*a && !*b;
}

static bool blank(char ch) { return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f'; }

/* one option word into c->wbuf / c->argv */
static void word(struct omcid_cfg *c, u32 *at, const char *w)
{
	u32 n = (u32)strlen(w);
	if (c->argc >= OMCID_CFG_ARGV_MAX || *at + n + 1 > sizeof c->wbuf)
		return;   /* cannot happen: at most 11 words, the longest a 255-byte path */
	memcpy(c->wbuf + *at, w, n + 1);
	c->argv[c->argc++] = c->wbuf + *at;
	*at += n + 1;
}

static void opt(struct omcid_cfg *c, u32 *at, const char *o, const char *v)
{
	word(c, at, o);
	word(c, at, v);
}

/* ------------------------------------------------------------------------------------- the identity (TASKS #621)
 * omcid_config.h "the identity" has the rules; each helper names the r657 code whose bytes it reproduces. */
static const struct omcid_ident *g_ident;

void omcid_ident_set(const struct omcid_ident *id) { g_ident = id && id->on ? id : NULL; }
const struct omcid_ident *omcid_ident_get(void) { return g_ident; }

/* D37 (W804): the LOID pair from the configuration — omcid_config.h "the identity", omci_loid / omci_lpwd */
static const char *const g_cred_env[2] = { "omci_loid", "omci_lpwd" };
static omcid_ident_cred_seen_fn g_cred_seen;

bool omcid_ident_cred(const struct omcid_ident *id, const char *name, char *out, u32 cap)
{
	for (u32 i = 0; id && id->on && name && i < 2; i++)
		if (str_eq(name, g_cred_env[i])) {
			if (id->cred_src[i] != OMCID_CRED_CONFIG || !cap)
				return false;
			strlcpy(out, id->cred[i], cap);
			return true;
		}
	return false;
}

bool omcid_ident_cred_read(const char *name, char *out, u32 cap)
{
	if (!omcid_ident_cred(g_ident, name, out, cap))
		return false;
	if (g_cred_seen)
		g_cred_seen(name, out);
	return true;
}

void omcid_ident_cred_observe(omcid_ident_cred_seen_fn fn) { g_cred_seen = fn; }

/* the text the env holds after config_onu + `sfp_i2c -g` in LOID mode, for an option config_onu read as `raw` (r657):
 * co_uci_get trims (co_trim); blank -> config_onu writes nothing (update_sfp_i2c: `if (nv[0])`) -> the env; sfp_i2c -s fills
 * the field with the text's first `len` bytes (sfp_field_fill, 0x00 padding); a byte >= 0x80 among them -> the write counts
 * as a clear (set_field: sfp_loid_has_value) and `-g` mirrors nothing (ascii_run) -> REFUSED, the env; else `-g` mirrors the
 * field up to its first 0x00 (cstr_from) and omcid's env read stops at a newline (stock2 0x40383c sscanf "%64[^\n]").
 * W876: the rule is src/common/omng_loid.h's omng_loid_config — the ONE copy, which config_onu's credential-change check reads
 * the pair through too (it read the env only, and said "LOID not set" on a unit whose -g empties the env pair) */
_Static_assert((int)OMCID_CRED_ENV == (int)OMNG_LOID_ENV && (int)OMCID_CRED_CONFIG == (int)OMNG_LOID_CONFIG &&
	       (int)OMCID_CRED_REFUSED == (int)OMNG_LOID_REFUSED, "omcid's cred_src codes are omng_loid.h's");
_Static_assert(sizeof(((struct omcid_ident *)0)->cred[0]) == OMNG_LOID_MAX + 1, "cred[] holds omng_loid_config's text");
static u8 cred_field(char *raw, u32 len, char *out)
{
	return omng_loid_config(raw, len, out);
}

/* the decoded RAW text's first byte (a rule's `ident(uci <option>) is-set`, rules_compile.c uci_value) */
static bool ident_first(const char *raw)
{
	u8 b[1];
	(void)omng_ident_decode(raw, b, 1);
	return b[0] != 0;
}

/* a rule's `pad(ident(uci <option>), " ")` (rules_compile.c bytes_eval RL_V_PAD): the value's decoded bytes with its
 * trailing 0x00 dropped, cut to the attribute, then ' ' up to its size.
 * A KNOWN DIFFERENCE FROM r657, not from stock2 (DEVIATIONS §G "ONE identity mechanism"): r657's rule engine read the
 * option's text through a 64-byte buffer (omci_ngd ngd_uci_raw), so a text over 63 characters (an equipment id of twenty
 * \xHH escapes is 80) was cut before it was decoded; here the whole text is decoded */
static void ident_pad_space(const char *raw, u8 *out, u32 size)
{
	u8 b[256];
	u32 n = omng_ident_decode(raw, b, sizeof b);
	if (n > sizeof b)
		n = sizeof b;
	while (n && !b[n - 1])
		n--;
	if (n > size)
		n = size;
	memcpy(out, b, n);
	memset(out + n, ' ', size - n);
}

/* config_onu's id_desired + id_effective for a TRIMMED text: OMCID_ID_CONFIG with the bytes omcid presented after
 * config_onu wrote the field (a first byte 0 -> dflt), or OMCID_ID_REFUSED (config_onu wrote nothing: "not applied") */
static u8 ident_field(const char *trimmed, u8 *out, u32 len, const char *dflt)
{
	u8 b[20];
	(void)omng_ident_decode(trimmed, b, len);
	if (!omng_ident_fits(trimmed, len) || !omng_ident_tail_zero(b, len))
		return OMCID_ID_REFUSED;
	if (b[0]) {
		memcpy(out, b, len);
	} else {
		u32 dl = (u32)strlen(dflt);
		memset(out, 0, len);
		memcpy(out, dflt, dl < len ? dl : len);
	}
	return OMCID_ID_CONFIG;
}

/* W1189 (R3): THE TEXT IN FORCE of a label value — the owner's option when it is set and taken (*from OMCID_BY_OWNER), else
 * the base's sample (label_values, in the option's own grammar: _DEVICE), else NULL: the module's own source (the EEPROM, the
 * boot loader's image versions: _MODULE). which = OMCID_PL_*; from may be NULL */
const char *omcid_cfg_label_text(const struct omcid_cfg *c, u32 which, u8 *from)
{
	static const size_t OFF[OMCID_PL__N] = {
		offsetof(struct omcid_cfg, vendor_id), offsetof(struct omcid_cfg, equipment_id), offsetof(struct omcid_cfg, ont_version),
		offsetof(struct omcid_cfg, omcid_version), offsetof(struct omcid_cfg, omcid_version2),
	};
	const struct omcid_persona *d = c->prof.base;
	const char *own = which < OMCID_PL__N ? (const char *)c + OFF[which] : "", *t = NULL;
	u8 f = OMCID_BY_MODULE;
	if (own[0] && !c->prof.label_bad[which]) {
		t = own;
		f = OMCID_BY_OWNER;
	} else if (which < OMCID_PL__N && d && d->sample[which]) {   /* profile-mutant:label_base */
		t = d->sample[which];
		f = OMCID_BY_DEVICE;
	}
	if (from)
		*from = f;
	return t;
}

const char *omcid_cfg_sw_text(const struct omcid_cfg *c, u32 img, u8 *from)
{
	const struct omcid_persona *d = c->prof.base;
	const char *o0 = c->omcid_version[0] && !c->prof.label_bad[OMCID_PV_SW0] ? c->omcid_version : NULL;
	const char *o1 = c->omcid_version2[0] && !c->prof.label_bad[OMCID_PV_SW1] ? c->omcid_version2 : NULL;
	const char *b0 = d && d->sample[OMCID_PL_SW0] && ident_first(d->sample[OMCID_PL_SW0]) ? d->sample[OMCID_PL_SW0] : NULL;
	const char *b1 = d && d->sample[OMCID_PL_SW1] && ident_first(d->sample[OMCID_PL_SW1]) ? d->sample[OMCID_PL_SW1] : NULL;
	bool pic = d && d->nswimg;
	const char *t;
	u8 f;
	if (!img) {
		t = o0 ? o0 : b0;
		f = o0 ? OMCID_BY_OWNER : b0 || pic ? OMCID_BY_DEVICE : OMCID_BY_MODULE;
	} else {
		t = o1 ? o1 : o0 ? o0 : b1 ? b1 : b0;   /* profile-mutant:sw_layers */
		f = o1 || o0 ? OMCID_BY_OWNER : b1 || b0 || pic ? OMCID_BY_DEVICE : OMCID_BY_MODULE;
	}
	if (from)
		*from = f;
	return t;
}

/* vset / eset = the option gpon.onu.vendor_id / equipment_id EXISTS (an empty one is not an absent one: config_onu wrote the
 * default text for it, r657) */
static void ident_resolve(struct omcid_cfg *c, const struct omcid_cfg_io *io, bool vset, bool eset)
{
	struct omcid_ident *id = &c->id;
	struct omcid_profile *pr = &c->prof;
	const struct omcid_persona *d = pr->base;
	const char *t[OMCID_PL__N], *r[OMCID_PL__N];
	bool space;
	u8 scratch[20];
	memset(id, 0, sizeof *id);
	id->on = true;
	id->tm = -1;
	id->omcc = -1;
	/* ident_pad (R3): the owner's option when it is one of its words, else the base's, else nul */
	if (c->ident_pad[0] && gk_check("gpon.onu.ident_pad", c->ident_pad, NULL, NULL, NULL, 0) == GK_OK) {
		id->pad_space = str_eq(c->ident_pad, "space");
		pr->from[OMCID_PV_PAD] = OMCID_BY_OWNER;
	} else if (d && d->ident_pad) {
		id->pad_space = d->ident_pad == 2u;
		pr->from[OMCID_PV_PAD] = OMCID_BY_DEVICE;
	}
	space = id->pad_space;
	/* R3: which of the owner's label texts are taken — a vendor / equipment id that does not fit its field (config_onu's
	 * id_desired: nothing written) and a software version that decodes to nothing are refused: named, the base's sample
	 * applies. (An equipment id the space padding presents is taken as it always was: the rule cuts it to the field) */
	pr->label_bad[OMCID_PV_VENDOR] = c->vendor_id[0] &&
		ident_field(c->vendor_id, scratch, 4, OMCID_ID_VENDOR_DEFAULT) == OMCID_ID_REFUSED;
	pr->label_bad[OMCID_PV_EQUIP] = c->equipment_id[0] && !(space && ident_first(c->equipment_id)) &&
		ident_field(c->equipment_id, scratch, 20, OMCID_ID_EQUIP_DEFAULT) == OMCID_ID_REFUSED;
	pr->label_bad[OMCID_PV_SW0] = c->omcid_version[0] && !ident_first(c->omcid_version);
	pr->label_bad[OMCID_PV_SW1] = c->omcid_version2[0] && !ident_first(c->omcid_version2);
	/* t[] = the text in force (the owner's taken text, else the base's sample); r[] = the text the RAW-text rules read (the
	 * padding, ME 6 'all': the owner's text as it is when one is set — r657's rules read it so — else the base's sample) */
	for (u32 i = 0; i < OMCID_PL__N; i++) {
		static const size_t OFF[3] = { offsetof(struct omcid_cfg, vendor_id), offsetof(struct omcid_cfg, equipment_id),
					       offsetof(struct omcid_cfg, ont_version) };
		t[i] = omcid_cfg_label_text(c, i, &pr->from[i]);
		r[i] = i < 3 && ((const char *)c + OFF[i])[0] ? (const char *)c + OFF[i] : t[i];
	}
	/* vendor id / equipment id: config_onu id_apply_field -> the EEPROM -> the inits (vendor also ME 6 attr 5) */
	if (t[OMCID_PL_VENDOR])
		id->vendor_src = ident_field(t[OMCID_PL_VENDOR], id->vendor, 4, OMCID_ID_VENDOR_DEFAULT);
	else if (c->vendor_id[0])
		id->vendor_src = OMCID_ID_REFUSED;
	else
		id->vendor_src = !vset ? OMCID_ID_EEPROM : ident_field("", id->vendor, 4, OMCID_ID_VENDOR_DEFAULT);
	if (t[OMCID_PL_EQUIP])
		id->equip_src = ident_field(t[OMCID_PL_EQUIP], id->equip, 20, OMCID_ID_EQUIP_DEFAULT);
	else if (c->equipment_id[0])
		id->equip_src = OMCID_ID_REFUSED;
	else
		id->equip_src = !eset ? OMCID_ID_EEPROM : ident_field("", id->equip, 20, OMCID_ID_EQUIP_DEFAULT);
	if (space && r[OMCID_PL_EQUIP] && ident_first(r[OMCID_PL_EQUIP])) {   /* equipment-id-space: the RAW text, over the EEPROM's */
		ident_pad_space(r[OMCID_PL_EQUIP], id->equip, 20);
		id->equip_pad = true;
	}
	/* ONU-G version: 7b.1 (the RAW text set) and onu-g-version-image(-space) */
	if (r[OMCID_PL_VERSION]) {
		id->version_set = true;
		if (space && ident_first(r[OMCID_PL_VERSION]))
			ident_pad_space(r[OMCID_PL_VERSION], id->version, 14);
		else
			(void)omng_ident_decode(r[OMCID_PL_VERSION], id->version, 14);
	}
	/* the traffic management option: onu-g-tm-option-0/1/2 (`uci tm_option = N`: the exact text), else the base's (R3) */
	if (str_eq(c->tm_option, "0") || str_eq(c->tm_option, "1") || str_eq(c->tm_option, "2")) {
		id->tm = c->tm_option[0] - '0';
		pr->from[OMCID_PV_TM] = OMCID_BY_OWNER;
	} else if (d && d->tm >= 0) {
		id->tm = d->tm;
		pr->from[OMCID_PV_TM] = OMCID_BY_DEVICE;
	}
	/* ME 6 (R3): the owner's cp_hw_ver_sync when it is one of its words (0 too), else the base's, else off. Mode 1 = 7b.3:
	 * every circuit pack's version is the ONU-G version in force unless that text is "CC4.A"; then (all) me6-identity /
	 * me6-identity-space */
	if (c->cp_hw_ver_sync[0] && gk_check("gpon.onu.cp_hw_ver_sync", c->cp_hw_ver_sync, NULL, NULL, NULL, 0) == GK_OK) {
		id->me6 = str_eq(c->cp_hw_ver_sync, "1") ? OMCID_ME6_VERSION : str_eq(c->cp_hw_ver_sync, "all") ? OMCID_ME6_ALL :
			  OMCID_ME6_OFF;
		pr->from[OMCID_PV_CARD] = OMCID_BY_OWNER;
	} else if (d && d->cp_sync) {   /* profile-mutant:card_base */
		id->me6 = (u8)(d->cp_sync - 1u);
		pr->from[OMCID_PV_CARD] = OMCID_BY_DEVICE;
	}
	if (id->me6 != OMCID_ME6_OFF && r[OMCID_PL_VERSION] && !str_eq(r[OMCID_PL_VERSION], OMCID_CFG_STOCK_VER)) {
		(void)omng_ident_decode(r[OMCID_PL_VERSION], id->me6_version, 14);
		id->me6_version_set = true;
	}
	if (id->me6 == OMCID_ME6_ALL && r[OMCID_PL_VENDOR] && ident_first(r[OMCID_PL_VENDOR]) && r[OMCID_PL_VERSION] &&
	    ident_first(r[OMCID_PL_VERSION]) && r[OMCID_PL_EQUIP] && ident_first(r[OMCID_PL_EQUIP])) {
		id->me6_all = true;
		if (space) {
			ident_pad_space(r[OMCID_PL_VERSION], id->me6_a_version, 14);
			ident_pad_space(r[OMCID_PL_VENDOR], id->me6_a_vendor, 4);
			ident_pad_space(r[OMCID_PL_EQUIP], id->me6_a_equip, 20);
		} else {
			(void)omng_ident_decode(r[OMCID_PL_VERSION], id->me6_a_version, 14);
			(void)omng_ident_decode(r[OMCID_PL_VENDOR], id->me6_a_vendor, 4);
			(void)omng_ident_decode(r[OMCID_PL_EQUIP], id->me6_a_equip, 20);
		}
	}
	/* ME 7: software-version-image(-space) on both instances, then software-version-image-1(-space) on instance 1 — a typed
	 * version applies (W1189 R3: the on / off option beside it is gone), else the base's sample; in each layer image 1 takes
	 * image 0's unless it has its own. A base with an ME 7 picture (sw_images) presents it through omcid_me_swimage.c */
	{
		const char *src[2];
		for (u32 i = 0; i < 2; i++) {
			src[i] = omcid_cfg_sw_text(c, i, &pr->from[OMCID_PV_SW0 + i]);
			if (!src[i])
				continue;
			id->sw_set[i] = true;
			if (space)
				ident_pad_space(src[i], id->sw[i], 14);
			else
				(void)omng_ident_decode(src[i], id->sw[i], 14);
		}
	}
	/* the LOID pair (D37): UCI first, an absent / blank / refused option leaves the env (stock2's source) */
	{
		/* the A2 fields: LOID 191..214, LOID password 215..226 (sfp_img.c) — omng_loid.h's keys and lengths */
		char raw[1024];                           /* config_onu's CO_V */
		for (u32 i = 0; i < 2; i++) {
			if (uget(io, OMNG_LOID_KEY(i), raw, sizeof raw))
				id->cred_src[i] = cred_field(raw, OMNG_LOID_LEN(i), id->cred[i]);
			explicit_bzero(raw, sizeof raw);
		}
	}
}

int omcid_log_level_parse(const char *s)
{
	const char *e;
	if (!s)
		return -1;
	while (blank(*s))
		s++;
	e = s + strlen(s);
	while (e > s && blank(e[-1]))
		e--;
	if (e - s == 1 && *s >= '0' && *s <= '0' + OMCID_LOG_LEVEL_MAX)
		return *s - '0';
	return -1;
}

/* the resolve; prefix (W1230) = the serial's 4-letter vendor code the caller already holds — the credential reads are skipped
 * (omcid_cfg_resolve_draft: the running configuration's); NULL = read them */
static void cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const char *prefix)
{
	static const char *const ROWS[5] = { "gpon.onu.persona_quirk", "gpon.onu.persona_answer", "gpon.onu.persona_attr",
					     "gpon.onu.persona_class", "gpon.onu.persona_fact" };   /* by enum omng_prow_kind */
	u32 at = 0;
	char lvl[24], con[8], omcc[72];
	bool prx = false, vset, eset, named;
	const struct omcid_persona *d;
	struct omcid_profile *pr = &c->prof;
	memset(c, 0, sizeof *c);
	c->xf.slot = -1;
	c->tmpl_src = (given & OMCID_OPT_P) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->omcc_src = (given & OMCID_OPT_O) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->iop_src = (given & OMCID_OPT_I) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->lct_src = (given & OMCID_OPT_G) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->dbg_src = (given & OMCID_OPT_D) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->log_src = (given & OMCID_OPT_L) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->lib = omcid_library_current();
	if (given & OMCID_OPT_P) {
		/* stock2's argv start: nothing read — no base, no stack, no change: the module's own answers (the default policy) */
		omcid_profile_of(pr, NULL, NULL, false, NULL);
		pr->shape_from = OMCID_BY_OWNER;
		omcid_profile_finish(c);
		return;
	}
	c->from_uci = true;

	/* every input omcid.sh read, in its order (but the two U-Boot variables: the head comment) */
	(void)uget(io, "gpon.onu.mib_file", c->mib_uci, sizeof c->mib_uci);
	(void)uget(io, "gpon.onu.uni_type", c->uni_type, sizeof c->uni_type);
	(void)uget(io, "gpon.onu.veip_layout", c->veip_layout, sizeof c->veip_layout);
	vset = uget(io, "gpon.onu.vendor_id", c->vendor_id, sizeof c->vendor_id);
	eset = uget(io, "gpon.onu.equipment_id", c->equipment_id, sizeof c->equipment_id);
	(void)uget(io, "gpon.onu.ont_version", c->ont_version, sizeof c->ont_version);
	(void)uget(io, "gpon.onu.omcc_version", omcc, sizeof omcc);
	{
		/* Phase 4's input: THE LCT device rule (gk_lct_device, W1035) — netifd's answer, asked only when the configuration has
		 * the interface; else network.lct.device when the option exists (an empty one too: netifd's precedence), else the
		 * first word of network.lct.ifname */
		char sec[24], nd[24] = "", dv[24], ifn[64];
		bool has_d, has_i;
		if (uget(io, "network.lct", sec, sizeof sec) && io && io->lct_netifd &&
		    io->lct_netifd(io->user, nd, sizeof nd) != 0)
			nd[0] = 0;
		has_d = uget(io, "network.lct.device", dv, sizeof dv);
		has_i = uget(io, "network.lct.ifname", ifn, sizeof ifn);
		gk_lct_device(c->lct_dev, sizeof c->lct_dev, nd, has_d ? dv : NULL, has_i ? ifn : NULL);
		c->lct_dev_set = c->lct_dev[0] != 0;
	}
	(void)uget(io, "gpon.onu.omci_iop_mask", c->iop_uci, sizeof c->iop_uci);
	(void)uget(io, "gpon.onu.omci_log_level", lvl, sizeof lvl);
	(void)uget(io, "gpon.onu.omci_log_to_console", con, sizeof con);
	(void)uget(io, "gpon.onu.pon_slot", c->pon_slot, sizeof c->pon_slot);
	(void)uget(io, "gpon.onu.cp_hw_ver_sync", c->cp_hw_ver_sync, sizeof c->cp_hw_ver_sync);
	/* the identity's other inputs (TASKS #621, omcid_config.h) */
	(void)uget(io, "gpon.onu.tm_option", c->tm_option, sizeof c->tm_option);
	(void)uget(io, "gpon.onu.ident_pad", c->ident_pad, sizeof c->ident_pad);
	(void)uget(io, "gpon.onu.omcid_version", c->omcid_version, sizeof c->omcid_version);
	(void)uget(io, "gpon.onu.omcid_version2", c->omcid_version2, sizeof c->omcid_version2);
	(void)uget(io, "gpon.onu.olt_fw_download", c->olt_fw_download, sizeof c->olt_fw_download);
	(void)uget(io, "gpon.onu.ip_hosts", c->ip_hosts, sizeof c->ip_hosts);   /* W866: OURS, no omcid.sh phase */
	/* TASKS #672 (W970 §2.1): the local intent, parsed at every load (the start's and each reload's resolve) */
	(void)uget(io, "gpon.onu.uvlan", c->uvlan, sizeof c->uvlan);
	(void)uget(io, "gpon.onu.tvlan", c->tvlan, sizeof c->tvlan);
	(void)uget(io, "gpon.onu.mgmt_vlan", c->mgmt_vlan, sizeof c->mgmt_vlan);
	(void)uget(io, "gpon.onu.host_vlans", c->host_vlans, sizeof c->host_vlans);
	(void)uget(io, "gpon.onu.mc_vlan", c->mc_vlan, sizeof c->mc_vlan);   /* TASKS #740: the TV's delivery */
	(void)uget(io, "gpon.onu.mcast_vlan", c->mcast_vlan, sizeof c->mcast_vlan);   /* user 2026-11-11: 19.07's mvlan */
	(void)uget(io, "gpon.onu.igmp_version", c->igmp_version, sizeof c->igmp_version);
	c->intent_rc = omcid_svc_intent_parse(c->uvlan, c->tvlan, c->mgmt_vlan, &c->intent);
	if (omcid_svc_intent_parse_mc(c->mc_vlan, &c->intent) < 0)
		c->intent_rc = -1;
	if (omcid_intent_mcast_parse(c->mcast_vlan, &c->intent) < 0)
		c->intent_rc = -1;
	if (omcid_intent_igmp_parse(c->igmp_version, &c->intent) < 0)
		c->intent_rc = -1;
	if (omcid_intent_host_vlans_parse(c->host_vlans, &c->intent) < 0)
		c->intent_rc = -1;
	/* W1153 / W1189 (TASKS #734): the owner's choice of the profile (the base, the stack) and the changes over it — read
	 * here, resolved by omcid_profile_resolve below */
	(void)uget(io, "gpon.onu.persona", c->persona_opt, sizeof c->persona_opt);
	(void)uget(io, "gpon.onu.persona_stack", c->persona_stack, sizeof c->persona_stack);
	(void)uget(io, "gpon.onu.persona_accept", c->persona_accept, sizeof c->persona_accept);
	(void)uget(io, "gpon.onu.persona_dying_gasp", c->persona_dying_gasp, sizeof c->persona_dying_gasp);
	for (u32 i = 0; i < ARRAY_LEN(ROWS); i++)
		(void)uget(io, ROWS[i], c->persona_rows[i], sizeof c->persona_rows[i]);
	/* W1079: the serial the module registers with (co_pure.h W922's order: gpon.onu.nSerial when the driver can take it, else
	 * the env's nSerial; else the factory serial gSerial) — a CREDENTIAL: only its 4-letter vendor code is kept (serial_prefix,
	 * the owner's "maker from the serial"), in RAM, never logged. W1091: it chooses the maker's STACK where neither the owner
	 * nor the base names one (R2; the user's rule: the stock ONT is the one the serial names). TASKS #707 (the user,
	 * 2026-11-05): the stick's own serial chooses no device of its own — an HWTC serial is a Huawei ONT, whether cloned or
	 * the factory one */
	if (prefix) {
		memset(c->serial_prefix, 0, sizeof c->serial_prefix);
		strlcpy(c->serial_prefix, prefix, sizeof c->serial_prefix);
	} else {
		static const char *const src[] = { "gpon.onu.nSerial", "nSerial", "gSerial" };
		char raw[64], a[CO_SN_TEXT_LEN];
		memset(c->serial_prefix, 0, sizeof c->serial_prefix);
		for (u32 i = 0; i < ARRAY_LEN(src); i++) {
			if (i)
				eget(io, src[i], raw, sizeof raw);
			else
				(void)uget(io, src[i], raw, sizeof raw);
			co_trim(raw);
			if (co_sn_config(raw[0] ? raw : NULL, a) == CO_ID_SET) {
				memcpy(c->serial_prefix, a, 4);
				break;
			}
		}
		explicit_bzero(raw, sizeof raw);
		explicit_bzero(a, sizeof a);
	}
	/* W1189 (omcid_profile.h): R1 the base, R2 the stack, the owner's rows, R5 / R6 the facts in force */
	omcid_profile_resolve(c, io);
	d = pr->base;

	/* Phase 7: -d (first, as omcid.sh's argv) */
	if (!(given & OMCID_OPT_D)) {
		char dd[2] = { (char)('0' + OMCID_LOG_LEVEL_DEFAULT), 0 };
		int lv = omcid_log_level_parse(lvl);
		const char *s = lvl;
		while (blank(*s))
			s++;
		if (lv >= 0) {
			dd[0] = (char)('0' + lv);
			c->dbg_src = OMCID_SRC_UCI;
		} else if (*s) {             /* set, but not a level (W855): the default, and said so */
			c->dbg_bad = true;
			strlcpy(c->dbg_raw, lvl, sizeof c->dbg_raw);
		}
		opt(c, &at, "-d", dd);
	}
	/* Phase 1: -p — R4, the shape is ONE group with one source: (a) the template the owner names, (b) else the base's own,
	 * (c) else the module's — the one the base names (module_mib), else the automatic one for uni_type (+ veip_layout), each
	 * the owner's option when it is one of its words, else the base's (R3). A named template replaces the shape only: the
	 * base stays in force (until r680 it set a template device aside whole, answers included) */
	named = c->mib_uci[0] && !str_eq(c->mib_uci, "auto.ini");
	if (named) {
		snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, c->mib_uci);
		c->tmpl_src = OMCID_SRC_UCI;
		pr->shape_from = OMCID_BY_OWNER;
	} else if (d && d->mib) {   /* profile-mutant:shape_layers */
		/* the base's own template (embedded, omcid_main.c tmpl_load): the OEM's layout, no transform over it */
		strlcpy(c->tmpl, omcid_persona_mib_word(d), sizeof c->tmpl);
		c->tmpl_src = OMCID_SRC_PERSONA;
		pr->shape_from = OMCID_BY_DEVICE;
		pr->shape_device = true;
	} else if (d && d->module_mib) {
		snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, d->module_mib);
		c->tmpl_src = OMCID_SRC_PERSONA;
		pr->shape_from = OMCID_BY_DEVICE;
	} else {
		/* (omcid.sh lower-cased the option: VEIP reads veip; a text that is neither word is not the owner's — the base's) */
		const char *ut = eq_nocase(c->uni_type, "veip") || eq_nocase(c->uni_type, "pptp") ? c->uni_type :
				 d && d->uni_type ? d->uni_type : "";
		const char *vl = eq_nocase(c->veip_layout, "prx126") || eq_nocase(c->veip_layout, "stock") ? c->veip_layout :
				 d && d->veip_layout ? d->veip_layout : "";
		bool veip = eq_nocase(ut, "veip");
		snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, veip ? OMCID_CFG_AUTO_VEIP : OMCID_CFG_AUTO_PPTP);
		c->tmpl_src = OMCID_SRC_AUTO;
		pr->shape_from = OMCID_BY_MODULE;
		prx = veip && eq_nocase(vl, "prx126");   /* case [Pp][Rr][Xx]126: the digits are digits either way */
	}
	opt(c, &at, "-p", c->tmpl);
	/* Phase 3: -o. OMCID-FIX(option readers refuse what the registry refuses) — W1036 (R5 #3): omcid.sh handed the option to
	 * -o as it was, and a text that is no number made the daemon exit at every start (stock2's "Invalid value", exit 0: no
	 * omcid, no PON service, while LuCI had accepted the value). The option goes through THE validator (gpon_keys.c gk_check:
	 * a version omcid knows); a refused one is NAMED (omcc_bad: one log line, omcid.json persona.changes[], the reload's
	 * refusal) and the default 160 is used, as for an absent one */
	if (!(given & OMCID_OPT_O)) {
		if (omcc[0] && gk_check("gpon.onu.omcc_version", omcc, NULL, NULL, NULL, 0) == GK_OK) {
			c->omcc_src = OMCID_SRC_UCI;
			opt(c, &at, "-o", omcc);
		} else {
			if (omcc[0]) {
				c->omcc_bad = true;
				strlcpy(c->omcc_raw, omcc, sizeof c->omcc_raw);
			}
			opt(c, &at, "-o", OMCID_OMCC_DEFAULT_TEXT);
		}
	}
	/* Phase 5: -i. OMCID-FIX(option readers refuse what the registry refuses) — W1036 (R2 #2): omcid.sh handed the option's
	 * text to -i, whose sscanf %i read a leading 0 as OCTAL ("010" = 8, "08" = 0) while the registry validated decimal only and
	 * refused the 0x form its own help shows. ONE grammar now, gk_num (decimal, or hex after 0x; a leading 0 is decimal); the
	 * word handed to -i is the number in decimal, which %i reads as that number. A text that is no such number is NAMED
	 * (iop_bad_uci: a log line, omcid.json iop_mask.rejected) and passed over. R3: the owner's option -> the base's iop_mask
	 * -> 0 (none) */
	if (!(given & OMCID_OPT_I)) {
		unsigned m = 0;
		if (c->iop_uci[0] && gk_check("gpon.onu.omci_iop_mask", c->iop_uci, NULL, NULL, NULL, 0) == GK_OK &&
		    gk_num(c->iop_uci, &m)) {
			c->iop_src = OMCID_SRC_UCI;
			pr->from[OMCID_PV_IOP] = OMCID_BY_OWNER;
		} else {
			c->iop_bad_uci = c->iop_uci[0] != 0;
			m = 0;
			if (d && d->iop_set) {
				m = d->iop_mask;
				c->iop_src = OMCID_SRC_PERSONA;
				pr->from[OMCID_PV_IOP] = OMCID_BY_DEVICE;
			}
		}
		snprintf(c->iop_word, sizeof c->iop_word, "%u", m);
		opt(c, &at, "-i", c->iop_word);
	} else {
		pr->from[OMCID_PV_IOP] = OMCID_BY_OWNER;
	}
	/* Phase 4: -g */
	if (!(given & OMCID_OPT_G)) {
		static const char *const map[][2] = { { "lct0", "-g1" }, { "lct1", "-g2" }, { "lct2", "-g3" }, { "lct3", "-g4" },
						      { "lct8", "-g9" } };
		for (u32 i = 0; i < ARRAY_LEN(map); i++)
			if (c->lct_dev_set && str_eq(c->lct_dev, map[i][0])) {
				word(c, &at, map[i][1]);
				c->lct_src = OMCID_SRC_UCI;
			}
	}
	/* Phase 7: -l */
	if (!(given & OMCID_OPT_L)) {
		if (con[0])
			c->log_src = OMCID_SRC_UCI;
		opt(c, &at, "-l", con[0] ? OMCID_CFG_LOG_CONSOLE : OMCID_CFG_LOG_FILE);
	}

	/* the identity (TASKS #621; R3: the owner's option -> the base) — before the transform stage, which carries it into the
	 * template */
	ident_resolve(c, io, vset, eset);
	/* ONU2-G attribute 2 PRESENTED when gpon.onu.omcc_version is absent or refused (a refused value falls back to the next
	 * layer, W1023): omcid itself runs -o's (160) — the version selects internal tables (the ME 84 operations) the OEM's stack
	 * does not share (omcid_me_equip.c). R3: the base's, then the stack's (TASKS #707: the huawei stack's 0x85, W1086 — every
	 * Huawei ONT build read stores it; a provisional one only on the owner's +stack.omcc row, R6); a -device.omcc /
	 * -stack.omcc row sets that layer's aside. An owner's valid omcc_version (or -o on the command line) always wins */
	if (c->omcc_src == OMCID_SRC_DEFAULT) {
		const struct omcid_persona *s = pr->stack, *sh = s ? s->held : NULL;
		if (d && d->omcc >= 0 && !pr->omcc_off[0]) {   /* profile-mutant:omcc_layers */
			c->id.omcc = d->omcc;
			pr->from[OMCID_PV_OMCC] = OMCID_BY_DEVICE;
		} else if (s && s->omcc >= 0 && !pr->omcc_off[1]) {
			c->id.omcc = s->omcc;
			pr->from[OMCID_PV_OMCC] = OMCID_BY_STACK;
		} else if (sh && sh->omcc >= 0 && pr->omcc_held && !pr->omcc_off[1]) {
			c->id.omcc = sh->omcc;
			pr->from[OMCID_PV_OMCC] = OMCID_BY_STACK;
		}
	} else {
		pr->from[OMCID_PV_OMCC] = OMCID_BY_OWNER;
	}
	/* Phase 7b: the transform stage (R4: the owner's pon_slot / ip_hosts over a named template; over the module's own the
	 * owner's, else the base's; none over the base's own template — its layout is the OEM's) */
	c->xf.prx126 = prx;
	if (c->pon_slot[0]) {
		/* OMCID-FIX(pon slot decimal): omcid.sh read the option with shell arithmetic, so "010" was OCTAL (slot 8) and "08" / "09"
		 * failed silently; the page offers a decimal slot number. Ours: "0x…" is hex, anything else decimal ("010" = slot 10) */
		/* W1036 (R2 #2): that rule IS the registry's number grammar (gpon_keys.h gk_num) — one parser for the validator and
		 * this reader (GKF_NUM 0..255) */
		unsigned v = 0;
		if (gk_check("gpon.onu.pon_slot", c->pon_slot, NULL, NULL, NULL, 0) == GK_OK && gk_num(c->pon_slot, &v))
			c->xf.slot = (int)v;
		else
			c->slot_bad = true;
	}
	if (c->xf.slot < 0 && !named && d && d->pon_slot) {
		unsigned v = 0;
		if (gk_num(d->pon_slot, &v))
			c->xf.slot = (int)v;
	}
	if (prx && c->xf.slot < 0)
		c->xf.slot = 14;
	/* W866 (TASKS #633 MT1): the IP hosts in all (omcid_config.h "ip_hosts"); decimal 1..10, 1 = the template's one */
	if (c->ip_hosts[0]) {
		u32 v = 0;
		if (parse_u32_full(c->ip_hosts, 10, &v) == 0 && v >= 1u && v <= OMCID_IP_HOSTS_MAX)
			c->xf.ip_hosts = v >= 2u ? (u8)v : 0u;
		else
			c->ip_hosts_bad = true;
	} else if (!named && d && d->ip_hosts) {
		u32 v = 0;
		if (parse_u32_full(d->ip_hosts, 10, &v) == 0 && v >= 2u && v <= OMCID_IP_HOSTS_MAX)
			c->xf.ip_hosts = (u8)v;
	}
	/* TASKS #687: the base's own template is the OEM's layout — no structural transform over it (persona.shape.unused) */
	if (pr->shape_device) {
		c->xf.prx126 = false;
		c->xf.slot = -1;
		c->xf.ip_hosts = 0;
	}
	c->xf.id = &c->id;
	c->xf.ident = c->id.vendor_src == OMCID_ID_CONFIG || c->id.equip_src == OMCID_ID_CONFIG || c->id.equip_pad ||
		      c->id.version_set || c->id.me6_version_set || c->id.me6_all;
	c->xf.active = c->xf.ident || c->xf.prx126 || c->xf.slot >= 0 || c->xf.ip_hosts;
	/* W1189: the shape-bound facts (R4) and the keys of the profile */
	omcid_profile_finish(c);
}

void omcid_cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io)
{
	cfg_resolve(c, given, io, NULL);
}

void omcid_cfg_copy(struct omcid_cfg *dst, const struct omcid_cfg *src)
{
	if (dst == src)
		return;
	memcpy(dst, src, sizeof *dst);
	for (int i = 0; i < dst->argc && i < OMCID_CFG_ARGV_MAX; i++)
		dst->argv[i] = dst->wbuf + (src->argv[i] - src->wbuf);
	dst->xf.id = src->xf.id ? &dst->id : NULL;     /* the identity lives in the struct itself */
}

/* TASKS #666: the fallback's inputs — a filter over the real io (omcid_config.h omcid_cfg_resolve_fallback) */
struct fb_io { const struct omcid_cfg_io *io; };
static long fb_uci_get(void *user, const char *path, char *out, u32 cap)
{
	static const char *const keep[] = OMCID_CFG_FALLBACK_KEEP;
	const struct fb_io *f = (const struct fb_io *)user;
	for (u32 i = 0; i < ARRAY_LEN(keep); i++)
		if (str_eq(path, keep[i]))
			return f->io && f->io->uci_get ? f->io->uci_get(f->io->user, path, out, cap) : -1;
	if (cap)
		out[0] = 0;
	return -1;
}
static int fb_env_get(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name;
	if (cap)
		out[0] = 0;
	return -1;
}
static bool fb_is_file(void *user, const char *path)
{
	const struct fb_io *f = (const struct fb_io *)user;
	return f->io && f->io->is_file && f->io->is_file(f->io->user, path);
}
static int fb_lct_netifd(void *user, char *out, u32 cap)
{
	const struct fb_io *f = (const struct fb_io *)user;
	return f->io && f->io->lct_netifd ? f->io->lct_netifd(f->io->user, out, cap) : -1;   /* the LCT device is kept */
}

void omcid_cfg_resolve_fallback(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io)
{
	struct fb_io f = { io };
	const struct omcid_cfg_io fio = { &f, fb_uci_get, fb_env_get, fb_is_file, fb_lct_netifd };
	omcid_cfg_resolve(c, given, &fio);
}

/* W1230: the draft's inputs — the real io under the draft's options (omcid_config.h omcid_cfg_resolve_draft) */
struct dr_io { const struct omcid_cfg_io *io; const struct omng_draft *d; const char *cut; u32 cut_cap; };
static long dr_uci_get(void *user, const char *path, char *out, u32 cap)
{
	struct dr_io *f = (struct dr_io *)user;
	const struct omng_draft_kv *kv = omng_draft_find(f->d, path);
	size_t n;
	if (!kv)
		return f->io && f->io->uci_get ? f->io->uci_get(f->io->user, path, out, cap) : -1;
	if (cap)
		out[0] = 0;
	if (!kv->val[0])
		return -1;                       /* unset: the option is absent (UCI's delete) */
	n = strlen(kv->val);
	if (n >= cap && !f->cut) {               /* the reader's field is shorter: the text would be cut — refused, never resolved */
		f->cut = kv->key;
		f->cut_cap = cap ? cap - 1u : 0u;
	}
	if (cap)
		strlcpy(out, kv->val, cap);
	return (long)n;
}
static int dr_env_get(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name;
	if (cap)
		out[0] = 0;
	return -1;                               /* (the serial's maker code is the caller's: no credential is read) */
}
static bool dr_is_file(void *user, const char *path)
{
	const struct dr_io *f = (const struct dr_io *)user;
	return f->io && f->io->is_file && f->io->is_file(f->io->user, path);
}
static int dr_lct_netifd(void *user, char *out, u32 cap)
{
	(void)user;
	if (cap)
		out[0] = 0;
	return -1;                               /* the LCT port is no part of the profile: netifd is not asked */
}

int omcid_cfg_resolve_draft(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const struct omng_draft *d,
			    const char *serial_prefix, char *why, u32 cap)
{
	struct dr_io f = { io, d, NULL, 0 };
	const struct omcid_cfg_io dio = { &f, dr_uci_get, dr_env_get, dr_is_file, dr_lct_netifd };
	cfg_resolve(c, given, &dio, serial_prefix ? serial_prefix : "");
	if (f.cut) {
		snprintf(why, cap, "%s: omcid reads at most %u bytes of it", f.cut, (unsigned)f.cut_cap);
		return -1;
	}
	return 0;
}

static bool edited(const struct omcid_mib_xform *xf, u8 kind, u16 cls)
{
	for (u32 i = 0; i < xf->nedit; i++)
		if (xf->edit[i].kind == kind && (!cls || xf->edit[i].cls == cls))
			return true;
	return false;
}

void omcid_cfg_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user)
{
	char l[256];
	if (!c->from_uci)
		return;
	snprintf(l, sizeof l, "[omcid] Use OMCI mib file: %s", c->tmpl);
	say(user, l);
	/* W1153 / W1189: the profile in force, as plain words (a refused name first: the automatic choice below is what runs) */
	{
		const struct omcid_profile *pr = &c->prof;
		const struct omcid_persona *d = pr->base, *st = pr->stack;
		if (pr->base_bad) {
			snprintf(l, sizeof l, "[omcid] gpon.onu.persona '%s' is not a device of the persona library: the device is chosen "
				 "from the identity instead", c->persona_opt);
			say(user, l);
		}
		if (pr->stack_bad) {
			snprintf(l, sizeof l, "[omcid] gpon.onu.persona_stack '%s' is not a stack of the persona library: the stack is "
				 "chosen from the device or the serial instead", c->persona_stack);
			say(user, l);
		}
		if (pr->generic) {
			snprintf(l, sizeof l, "[omcid] No device persona (gpon.onu.persona generic): the OLT gets %s",
				 st ? "the answers of the stack in force" : "the default answers");
			say(user, l);
		} else if (pr->base_by == OMCID_BASE_OWNER && d) {
			snprintf(l, sizeof l, "[omcid] The device persona is %s, chosen in the settings (gpon.onu.persona %s)", d->label,
				 d->name);
			say(user, l);
		}
		if (pr->idmatch == 0) {
			snprintf(l, sizeof l, "[omcid] The vendor id and equipment id are not those of a %s: the OLT may refuse the module",
				 d->label);
			say(user, l);
		}
		if (pr->shape_device) {
			/* (W1153: chosen in the settings, the identity is not what named it) */
			if (pr->base_by == OMCID_BASE_OWNER)
				snprintf(l, sizeof l, "[omcid] Answering the OLT as a %s does (its MIB layout)", d->label);
			else
				snprintf(l, sizeof l, "[omcid] The identity is a %s: answering the OLT as that unit does", d->label);
			say(user, l);
		} else if (d) {
			/* W1079 / W1189 (R4): the module's own MIB layout (or the template the owner named), the device's answers */
			snprintf(l, sizeof l, "[omcid] The OLT gets the answers %s's firmware gives%s%s", d->label,
				 pr->accept == OMCID_PA_STRICT ? " (a request this module cannot carry out is refused)" : "",
				 d->mib ? "; the MIB layout is the template named in the settings, not the device's own" : "");
			say(user, l);
		}
		if (st && pr->stack_by != OMCID_STK_SERIAL) {
			snprintf(l, sizeof l, "[omcid] The OMCI software family is %s (%s)", st->label ? st->label : st->name,
				 pr->stack_by == OMCID_STK_OWNER ? "chosen in the settings" : "the device's own");
			say(user, l);
		}
		/* the owner's rows that are not applied: each named, none costs another (W1023) */
		for (u32 k = 0; k < 5; k++) {
			static const char *const OPT[5] = { "persona_quirk", "persona_answer", "persona_attr", "persona_class",
							    "persona_fact" };
			const struct omcid_prof_rows *rows = &pr->rows[k];
			const char *s = c->persona_rows[k];
			char item[48], why[176];
			for (u32 i = 0; i < rows->n; i++) {
				const char *w = omcid_profile_row_why(rows->why[i]), *e;
				u32 n;
				while (*s == ' ')
					s++;
				e = s;
				while (*e && *e != ' ')
					e++;
				n = (u32)(e - s) < sizeof item - 1u ? (u32)(e - s) : (u32)sizeof item - 1u;
				memcpy(item, s, n);
				item[n] = 0;
				s = e;
				if (rows->state[i] != OMCID_CS_REFUSED)
					continue;
				if (rows->why[i] == OMCID_RW_GRAMMAR) {
					(void)omng_prow_parse((enum omng_prow_kind)k, item, NULL, why, sizeof why);
					w = why;
				}
				snprintf(l, sizeof l, "[omcid] gpon.onu.%s: the row \"%s\" is refused: %s", OPT[k], item, w ? w : "");
				say(user, l);
			}
			if (rows->over) {
				snprintf(l, sizeof l, "[omcid] gpon.onu.%s: there are more rows than the option holds: the rest is not used",
					 OPT[k]);
				say(user, l);
			}
		}
	}
	/* 7b.1 logged only when a field's bytes differed from the template's (the awk's exit status) */
	if (edited(&c->xf, OMCID_XF_EDIT_IDENT, 256) || edited(&c->xf, OMCID_XF_EDIT_IDENT, 257)) {
		const char *tv = omcid_cfg_label_text(c, OMCID_PL_VENDOR, NULL), *th = omcid_cfg_label_text(c, OMCID_PL_VERSION, NULL),
			   *te = omcid_cfg_label_text(c, OMCID_PL_EQUIP, NULL);
		snprintf(l, sizeof l, "[omcid] Patching MIB identity: vendor=%s hw_ver=%s equip=%s", tv ? tv : c->vendor_id,
			    th ? th : c->ont_version, te ? te : c->equipment_id);
		say(user, l);
	}
	if (c->xf.prx126) {
		snprintf(l, sizeof l, "[omcid] Patching MIB: veip_layout=prx126 (VEIP TCP/UDP pointer 0xffff, slot %d)", c->xf.slot);
		say(user, l);
	}
	if (c->slot_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.pon_slot '%s' is not a number 0..255: not applied", c->pon_slot);
		say(user, l);
	}
	if (c->ip_hosts_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.ip_hosts '%s' is not a number 1..%u: not applied", c->ip_hosts,
			    OMCID_IP_HOSTS_MAX);
		say(user, l);
	}
	if (c->xf.ip_hosts) {
		if (c->xf.ip_hosts_no_base)
			snprintf(l, sizeof l, "[omcid] ip_hosts=%u: the MIB file has no IP host config data instance 0, none added",
				    (unsigned)c->xf.ip_hosts);
		else
			snprintf(l, sizeof l, "[omcid] Patching MIB: ip_hosts=%u (IP host config data instances 0-%u)",
				    (unsigned)c->xf.ip_hosts, (unsigned)c->xf.ip_hosts - 1u);
		say(user, l);
	}
	if (c->dbg_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.omci_log_level '%s' is not a level 0-%d: omcid uses level %d", c->dbg_raw,
			    OMCID_LOG_LEVEL_MAX, OMCID_LOG_LEVEL_DEFAULT);
		say(user, l);
	}
	if (c->omcc_bad) {   /* W1036 */
		snprintf(l, sizeof l, "[omcid] gpon.onu.omcc_version '%s' is not an OMCC version omcid knows (128-134, 150, "
			    "160-164, 176-180): ignored, as if empty (" CO_OMCC_STOCK_ELSE ")", c->omcc_raw);
		say(user, l);
	}
	if (c->iop_bad_uci) {   /* W1036 */
		snprintf(l, sizeof l, "[omcid] gpon.onu.omci_iop_mask '%s' is not a number (decimal, or hex after 0x): omcid uses the "
			 "IOP option mask %s", c->iop_uci, c->iop_word);
		say(user, l);
	}
	if (c->xf.slot >= 0) {
		/* omcid.sh: "pon_slot=$mib_slot (0x$slot_hex)" — the option's own text (0x0e, 010 …), else the prx126 default */
		if (c->pon_slot[0] && !c->slot_bad)
			snprintf(l, sizeof l, "[omcid] Patching MIB: pon_slot=%s (0x%02x)", c->pon_slot, (unsigned)c->xf.slot);
		else
			snprintf(l, sizeof l, "[omcid] Patching MIB: pon_slot=%d (0x%02x)", c->xf.slot, (unsigned)c->xf.slot);
		say(user, l);
	}
	if (c->id.me6_version_set) {
		const char *th = omcid_cfg_label_text(c, OMCID_PL_VERSION, NULL);
		snprintf(l, sizeof l, "[omcid] Patching MIB: syncing Circuit Pack version to ont_version=%s", th ? th : c->ont_version);
		say(user, l);
	}
	if (c->id.me6_all) {   /* TASKS #621: cp_hw_ver_sync 'all' (r657's shipped-off rule me6-identity) */
		snprintf(l, sizeof l, "[omcid] Patching MIB: circuit packs carry the identity (cp_hw_ver_sync=all)");
		say(user, l);
	}
}

/* ------------------------------------------------------------------------------------------------ the document */
/* W906 (W901 F10): rendered through the reply builder (omcid_rb.h) — JSON text for the file (omcid_rbjson.c), a blob_buf for
 * the ubus `status` reply: ONE renderer; the numbers typed by value and "" as null (omcid_rb_num / omcid_rb_kstr) */
static const char *base_of(const char *p)
{
	const char *s = p ? strrchr(p, '/') : NULL;
	return s ? s + 1 : (p ? p : "");
}

static void edits(const struct omcid_rb_ops *rb, const char *name, const struct omcid_mib_xform *xf, u8 kind)
{
	rb->array_open(rb->u, name);
	for (u32 i = 0; i < xf->nedit; i++) {
		const struct omcid_xf_edit *e = &xf->edit[i];
		if (e->kind != kind)
			continue;
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", e->cls);
		if (kind == OMCID_XF_EDIT_MOVE) {
			rb->u32(rb->u, "from", e->from);
			rb->u32(rb->u, "to", e->to);
		} else {
			rb->u32(rb->u, "instance", e->to);
			if (kind != OMCID_XF_EDIT_ADD) {
				rb->u32(rb->u, "attr", e->attr);
				rb->hex(rb->u, "hex", e->bytes, e->len);
			}
		}
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
}

/* TASKS #621: what omcid sets of the identity, where each value comes from, and the configured values it presents (hex,
 * D12 personal; null = not from the configuration: the EEPROM / the template / the env is the source — `omci_pipe meadg`
 * reads what the MIB holds). */
static void hexn(const struct omcid_rb_ops *rb, const char *k, bool set, const u8 *b, u32 n)
{
	if (set)
		rb->hex(rb->u, k, b, n);
	else
		rb->null(rb->u, k);
}

static void ident_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c)
{
	static const char *const me6n[] = { "off", "version", "all" };
	static const char *const vsrc[] = { "eeprom", "uci", "refused" };
	static const char *const csrc[] = { "env", "uci", "refused" };   /* OMCID_CRED_* */
	const struct omcid_ident *id = &c->id;
	const u8 *from = c->prof.from;   /* W1189 (R3): "device" = the base's sample / value, where the option gives none */
	bool on = c->from_uci && id->on;
	rb->boolean(rb->u, "applied", on);
	rb->str(rb->u, "me6", on ? me6n[id->me6 % 3u] : "off");
	if (!on) {
		rb->null(rb->u, "sources");
		rb->null(rb->u, "presented");
		return;
	}
	/* "logical": the LOID pair's SOURCE (D37); its VALUE is presented.logical (D38, W815: in clear inside the unit; schema
	 * class secret — every stripper removes it from a report, consent or not) */
	rb->table_open(rb->u, "sources");
	rb->str(rb->u, "vendor_id", id->vendor_src == OMCID_ID_CONFIG && from[OMCID_PV_VENDOR] == OMCID_BY_DEVICE ? "device" :
		vsrc[id->vendor_src % 3u]);
	rb->str(rb->u, "equipment_id", id->equip_pad ? (from[OMCID_PV_EQUIP] == OMCID_BY_DEVICE ? "device_pad" : "uci_pad") :
		id->equip_src == OMCID_ID_CONFIG && from[OMCID_PV_EQUIP] == OMCID_BY_DEVICE ? "device" : vsrc[id->equip_src % 3u]);
	rb->str(rb->u, "ont_version", !id->version_set ? "template" : from[OMCID_PV_VERSION] == OMCID_BY_DEVICE ? "device" : "uci");
	rb->str(rb->u, "tm_option", id->tm < 0 ? "template" : from[OMCID_PV_TM] == OMCID_BY_DEVICE ? "device" : "uci");
	rb->array_open(rb->u, "sw_version");
	for (u32 i = 0; i < 2; i++)
		rb->str(rb->u, NULL, !id->sw_set[i] ? "env" : from[OMCID_PV_SW0 + i] == OMCID_BY_DEVICE ? "device" : "uci");
	rb->array_close(rb->u);
	rb->array_open(rb->u, "logical");
	rb->str(rb->u, NULL, csrc[id->cred_src[0] % 3u]);
	rb->str(rb->u, NULL, csrc[id->cred_src[1] % 3u]);
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	/* (W1189: the values the OLT reads are persona.presented[] — the LOID pair alone stays here: a credential, never in a
	 * profile) */
	rb->table_open(rb->u, "presented");
	/* D38 (W815): the LOID pair omcid presents from the configuration (ONU-G attrs 10 / 11: 24 / 12 bytes); null = not from
	 * the configuration (the env, read as stock2 does) */
	rb->array_open(rb->u, "logical");
	for (u32 i = 0; i < 2; i++)
		hexn(rb, NULL, id->cred_src[i] == OMCID_CRED_CONFIG, (const u8 *)id->cred[i], i ? 12u : 24u);
	rb->array_close(rb->u);
	rb->table_close(rb->u);
}

void omcid_cfg_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st)
{
	const struct omcid_mib_xform *xf = &c->xf;
	const char *path = o->mib_path ? o->mib_path : "/etc/mib.ini";
	rb->u32(rb->u, "version", 1);
	rb->str(rb->u, "config", c->from_uci ? "uci" : "argv");
	/* the MIB */
	rb->table_open(rb->u, "mib");
	omcid_rb_kstr(rb, "template", base_of(path));
	omcid_rb_kstr(rb, "path", path);
	rb->str(rb->u, "source", omcid_src_name(c->from_uci ? c->tmpl_src : (o->mib_path ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT)));
	rb->array_open(rb->u, "transforms");
	if (c->from_uci) {
		static const char *const names[] = { "identity", "veip_prx126", "pon_slot", "me6_version", "ip_hosts" };
		bool on[5] = { c->id.vendor_src == OMCID_ID_CONFIG || c->id.equip_src == OMCID_ID_CONFIG || c->id.equip_pad ||
			       c->id.version_set || c->id.me6_all, xf->prx126, xf->slot >= 0, c->id.me6_version_set,
			       xf->ip_hosts != 0 };
		for (u32 i = 0; i < 5; i++)
			if (on[i])
				rb->str(rb->u, NULL, names[i]);
	}
	rb->array_close(rb->u);
	if (st->loaded < 0)
		rb->null(rb->u, "loaded");
	else
		rb->boolean(rb->u, "loaded", st->loaded != 0);
	if (st->loaded > 0)
		rb->u32(rb->u, "mes", st->mes);
	else
		rb->null(rb->u, "mes");
	omcid_rb_kstr(rb, "error", st->error);
	rb->u32(rb->u, "builds", xf->builds);
	rb->table_open(rb->u, "edits");
	edits(rb, "moved", xf, OMCID_XF_EDIT_MOVE);
	edits(rb, "values", xf, OMCID_XF_EDIT_VALUE);
	edits(rb, "identity", xf, OMCID_XF_EDIT_IDENT);
	edits(rb, "added", xf, OMCID_XF_EDIT_ADD);
	rb->boolean(rb->u, "truncated", xf->edit_trunc);
	rb->table_close(rb->u);
	rb->table_close(rb->u);
	/* the other keys: the effective value (after the parse) + where it came from */
	rb->table_open(rb->u, "omcc_version");
	rb->u32(rb->u, "value", o->omcc);
	rb->str(rb->u, "source", omcid_src_name(c->omcc_src));
	omcid_rb_kstr(rb, "rejected", c->omcc_bad ? c->omcc_raw : NULL);   /* W1036: the stored text the registry refuses */
	/* (W1189: what ONU2-G attribute 2 tells the OLT is persona.presented[omcc]) */
	rb->table_close(rb->u);
	rb->table_open(rb->u, "iop_mask");
	rb->u32(rb->u, "value", o->iop_mask);
	rb->str(rb->u, "source", omcid_src_name(c->iop_src));
	omcid_rb_kstr(rb, "uci", c->iop_uci);
	/* W1036: the stored text the number grammar refused (null = none) */
	omcid_rb_kstr(rb, "rejected", c->iop_bad_uci ? "uci" : NULL);
	rb->table_close(rb->u);
	rb->table_open(rb->u, "lct");
	if (o->lct_port != 0xFFu)
		rb->u32(rb->u, "port", o->lct_port);
	else
		rb->null(rb->u, "port");
	omcid_rb_kstr(rb, "device", c->lct_dev_set ? c->lct_dev : "");
	rb->str(rb->u, "source", omcid_src_name(c->lct_src));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "log");
	if (o->dbg_level >= 0)
		omcid_rb_num(rb, "level", o->dbg_level);
	else
		rb->null(rb->u, "level");
	rb->str(rb->u, "level_source", omcid_src_name(c->dbg_src));
	omcid_rb_kstr(rb, "level_rejected", c->dbg_bad ? c->dbg_raw : NULL);   /* W855: the stored text that is not a level */
	omcid_rb_kstr(rb, "target", o->log_path ? o->log_path : "");
	rb->str(rb->u, "target_source", omcid_src_name(c->log_src));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "identity");
	omcid_rb_kstr(rb, "vendor_id", c->vendor_id);
	omcid_rb_kstr(rb, "ont_version", c->ont_version);
	omcid_rb_kstr(rb, "equipment_id", c->equipment_id);
	ident_render(rb, c);
	rb->table_close(rb->u);
	/* TASKS #687 (W1064), W1189: the profile in force — the base, the stack, the owner's changes, every value the OLT reads
	 * and who gives it — and what the OLT got that the module does not do (omcid_profile.c) */
	omcid_profile_render(rb, c, o, st->brief);
	/* TASKS #620: the reload interface (config_onu and rpcd test `interface.reload` before they call it — an older omcid's
	 * document has none), this start, the re-registrations, the last reload */
	rb->table_open(rb->u, "interface");
	rb->u32(rb->u, "reload", 1);
	rb->boolean(rb->u, "ubus", st->ubus);
	rb->table_close(rb->u);
	rb->table_open(rb->u, "start");
	rb->str(rb->u, "kind", st->start_kind ? st->start_kind : "boot");
	rb->boolean(rb->u, "line_cycled", st->start_cycled);
	omcid_rb_kstr(rb, "dying_gasp_result", st->start_dg);   /* TASKS #688: the cycle's Dying_Gasp (null: no cycle) */
	rb->u64(rb->u, "mono_ms", st->start_mono_ms);           /* TASKS #702 item 7: when this omcid started (stored once) */
	rb->table_close(rb->u);
	rb->table_open(rb->u, "reregistrations");
	rb->u32(rb->u, "count", st->rr_count);
	rb->boolean(rb->u, "active", st->rr_active);
	if (!st->rr_have) {
		rb->null(rb->u, "last");
	} else {
		rb->table_open(rb->u, "last");
		rb->u32(rb->u, "mono_s", st->rr_mono_s);
		omcid_rb_kstr(rb, "by", st->rr_by);
		rb->array_open(rb->u, "reasons");
		for (u32 i = 0; i < st->rr_n && i < OMCID_DOC_RR_MAX; i++)
			rb->str(rb->u, NULL, st->rr_reasons[i]);
		rb->array_close(rb->u);
		if (st->rr_active)
			rb->null(rb->u, "ms");
		else
			rb->u32(rb->u, "ms", st->rr_ms);
		omcid_rb_kstr(rb, "result", st->rr_active ? "" : st->rr_result);
		omcid_rb_kstr(rb, "line", st->rr_active ? "" : st->rr_line);
		omcid_rb_kstr(rb, "credentials", st->rr_cred);
		omcid_rb_kstr(rb, "dying_gasp_result", st->rr_active ? "" : st->rr_dg);   /* TASKS #688 (null: not switched off) */
		rb->table_close(rb->u);
	}
	rb->table_close(rb->u);
	if (!st->rl_have) {
		rb->null(rb->u, "last_reload");
	} else {
		rb->table_open(rb->u, "last_reload");
		rb->u32(rb->u, "mono_s", st->rl_mono_s);
		omcid_rb_kstr(rb, "by", st->rl_by);
		rb->array_open(rb->u, "live");
		for (u32 i = 0; i < st->rl_nlive && i < OMCID_DOC_RL_MAX; i++)
			rb->str(rb->u, NULL, st->rl_live[i]);
		rb->array_close(rb->u);
		rb->array_open(rb->u, "refused");
		for (u32 i = 0; i < st->rl_nref && i < OMCID_DOC_RL_MAX; i++) {
			rb->table_open(rb->u, NULL);
			omcid_rb_kstr(rb, "key", st->rl_ref_key[i]);
			omcid_rb_kstr(rb, "why", st->rl_ref_why[i]);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->boolean(rb->u, "reregistered", st->rl_rereg);
		rb->table_close(rb->u);
	}
	/* TASKS #666 (OMCID-FIX(mib build fallback)): the MIB could not be built from the configuration — what runs instead */
	if (!st->fb_have) {
		rb->null(rb->u, "mib_fallback");
	} else {
		rb->table_open(rb->u, "mib_fallback");
		rb->str(rb->u, "when", st->fb_when ? st->fb_when : "start");
		rb->str(rb->u, "running", st->fb_running ? st->fb_running : "none");
		rb->u32(rb->u, "mono_s", st->fb_mono_s);
		omcid_rb_num(rb, "rc", st->fb_rc);
		if (st->fb_line)
			rb->u32(rb->u, "line", st->fb_line);
		else
			rb->null(rb->u, "line");
		omcid_rb_kstr(rb, "error", st->fb_error);
		omcid_rb_kstr(rb, "template", st->fb_template);
		rb->u32(rb->u, "omcc", st->fb_omcc);
		rb->table_close(rb->u);
	}
}
