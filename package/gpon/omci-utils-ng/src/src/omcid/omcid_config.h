/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_config.h — OUR omcid configures itself (TASKS #619, DESIGN_NATIVE_CONFIG §5 Step 1, DECISIONS D34, 2026-10-15).
 *
 * Until r653 the vendor init script omcid.sh resolved omcid's configuration (Phases 1-7b) and handed it over as argv and
 * a patched /tmp copy of the MIB template. Since #619 omcid reads it itself, and the MIB is built IN CODE: the template
 * file is data, the patches are a typed transform stage between the loader's line parser and mib_me_create_ex
 * (omcid_mibfile.c). What each input means is omcid.sh's, decision for decision (cited per field below as "Phase N" of
 * the r653 omcid.sh, pinned at src/omcid/mibequiv/omcid.sh.r653); the proof that the MIB is the same is
 * `make test-mib_build_equiv` (src/omcid/mibequiv/).
 *
 * THE TWO STARTS (INFERENCE, our design):
 *   · no -p on the command line (the init script since #619): every setting from UCI (gpon.onu.*, network.lct.*) — W1189
 *     (TASKS #734): the U-Boot variables mib_file and omci_iop_mask are no longer read (omcid.sh let them beat UCI; the
 *     options alone are the owner's home of the template and the mask, OMCID-FIX(uboot overrides gone)) —
 *     any other option given on the command line overrides its key (source "argv");
 *   · -p FILE on the command line: stock2's argv start (omcid.sh up to r653, the exec-diff harness, a tinkerer): FILE is
 *     the complete MIB, loaded as it is, and every setting comes from the command line or its built-in default — nothing
 *     is read from UCI or the env.
 * The UCI start resolves the values into the SAME option words omcid.sh passed (-d -p -o -i [-gN] -l) and runs them
 * through the SAME parser as a real command line (omcid_opts_parse), so a value means exactly what it meant as argv.
 * PURE: every input through struct omcid_cfg_io (the daemon: libuci, fw_printenv, stat; the tests: tables).
 */
#ifndef OMCID_CONFIG_H
#define OMCID_CONFIG_H

#include "base/base.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"
#include "omcid_svc.h"          /* TASKS #672: struct omcid_intent */
#include "omcid_profile.h"      /* W1189: struct omcid_profile, the resolved profile (R0: part of struct omcid_cfg) */
struct omcid_library;            /* W1091: omcid_library.h */

#define OMCID_CFG_MIBS        "/etc/mibs/"
#define OMCID_CFG_AUTO_PPTP   "data_1g_8q_us1280_ds512.ini"   /* omcid.sh Phase 1: the auto template, uni_type not veip */
#define OMCID_CFG_AUTO_VEIP   "data_1v_8q.ini"                /* omcid.sh Phase 1: uni_type veip */
#define OMCID_CFG_STOCK_VER   "CC4.A"                         /* omcid.sh STOCK_ONT_VER: 7b.3 runs only for another version */
#define OMCID_CFG_LOG_FILE    "/tmp/log/omcid_debug"          /* omcid.sh Phase 7: -l without omci_log_to_console */
#define OMCID_CFG_LOG_CONSOLE "/dev/console"
#define OMCID_CFG_DOC         "/var/run/omci-ng/omcid.json"   /* STATUS_SCHEMA.md §24 */

/* where a value came from (the status document's "source") */
enum omcid_src { OMCID_SRC_DEFAULT = 0, OMCID_SRC_AUTO, OMCID_SRC_UCI, OMCID_SRC_ARGV,
                 OMCID_SRC_PERSONA };   /* TASKS #687: the base's (the device in force: its template, its IOP mask) */

/* W855: the log level's ONE range. omcid_dbg_level_set (the pipe's `dls`, main's -d) takes 0..4 (OMCI_DBG_MSG 0 .. OMCI_DBG_OFF
 * 4) and refuses 5 and up; until W855 the configuration reader accepted one digit 0-7 and the reload 0..4, so a stored 5
 * was passed as -d 5 (ignored by the setter) while the status said "level 5", and 42 / "abc" fell back to 3 without a word.
 * Every reader of gpon.onu.omci_log_level (the start, the reload, the status, the messages) goes through
 * omcid_log_level_parse; anything else is not a level: the default (3) is used, and the start's log, the reload's answer and
 * the status (`log.level_rejected`) say which text was refused. LuCI offers 0-4 (config_onu.js). */
#define OMCID_LOG_LEVEL_MAX     4
#define OMCID_LOG_LEVEL_DEFAULT 3
/* one decimal digit 0..OMCID_LOG_LEVEL_MAX, blanks around it ignored (omcid.sh's `echo $v`): the level, else -1 */
int omcid_log_level_parse(const char *s);
const char *omcid_src_name(u8 src);

/* the command-line keys omcid_opts_parse saw (struct omcid_opts.given) */
#define OMCID_OPT_P  0x01u
#define OMCID_OPT_O  0x02u
#define OMCID_OPT_I  0x04u
#define OMCID_OPT_G  0x08u
#define OMCID_OPT_D  0x10u
#define OMCID_OPT_L  0x20u

/* ---------------------------------------------------------------------------- the identity (TASKS #621 Step 3)
 * ONE MECHANISM (DESIGN_NATIVE_CONFIG §3.3; DECISIONS D14 / D17 as amended by Step 3): every identity attribute the OLT reads
 * is set by omcid from /etc/config/gpon — resolved here once per configuration, applied by omcid itself. No answer rule, no
 * EEPROM round trip, no template sed. Until r657 the same bytes came from four places: config_onu's EEPROM write read back
 * by the ONU-G / ONU2-G / ME 6 inits, omcid.sh's (then the transform stage's) template edits, the shipped answer rules of
 * 00-answers.rules (onu-g-version-image, software-version-image*, onu-g-tm-option-*, the *-space twins, me6-identity*) and
 * the library's built-in floor. THE RULE: an existing configuration puts the SAME bytes on the wire as r657 did (the r617
 * lesson) — each field says which r657 mechanism it reproduces; `make test-ident-matrix` (src/omcid/identequiv/) proves it
 * against r657's own code. An option ABSENT keeps stock2's source.
 *   vendor_id     ONU-G 256/1 and every ME 6 attr 5 (stock2's circuit-pack init reads the same EEPROM field). r657:
 *                 config_onu wrote the TRIMMED text, decoded (omng_ident.h), into EEPROM A2[532] when it fits and has no
 *                 byte after a 0x00 (id_desired) — r657 never for an old-format file, which since #658 D2 (W908) is
 *                 applied as it is; the inits read the field, a first byte 0 -> "SPGA". Here: configured + writable ->
 *                 those bytes ("SPGA" for a first byte 0); otherwise the EEPROM, as stock2 (absent, refused).
 *   equipment_id  ONU2-G 257/1: the same with "SPGMAC" and 20 bytes; then the rule equipment-id-space: ident_pad 'space'
 *                 and the RAW text decoding to a first byte != 0 -> its bytes, trailing 0x00 dropped, filled with ' '.
 *   ont_version   ONU-G 256/2: the RAW text set -> decoded, 0x00-padded / cut to 14 (7b.1; the rule onu-g-version-image
 *                 wrote the same bytes); ident_pad 'space' and a first byte != 0 -> space-padded (onu-g-version-image-space).
 *   tm_option     ONU-G 256/4 as PRESENTED to the OLT (Get, MIB upload, the command pipe): exactly '0' / '1' / '2' -> that
 *                 value (onu-g-tm-option-N). The MIB keeps the template's value: omcid's own QoS handling reads it
 *                 (omcid_traffic_management_opt) and the rules never changed that — neither does this.
 *   cp_hw_ver_sync  ME 6: '1' (version) = 7b.3: every circuit pack's attr 4 := the decoded ont_version when its text is
 *                 set and is not the text "CC4.A"; 'all' = that, then the rule me6-identity (shipped off until r657): the
 *                 three RAW texts each decoding to a first byte != 0 -> attrs 4 / 5 / 9 := version / vendor / equipment id
 *                 decoded (space-padded with ident_pad 'space': me6-identity-space). Anything else: off.
 *   omcid_version / omcid_version2   ME 7 attr 1 as PRESENTED (software-version-image*): the RAW text decoding to a first
 *                 byte != 0 -> instance 0 = omcid_version, instance 1 = omcid_version2 when set, else omcid_version
 *                 (space-padded with ident_pad 'space'); an instance whose version is an OLT-pushed one (TASKS #622: a
 *                 stored download, the pretence) keeps it (the rules' olt_image hold). Otherwise the env's imageN_version,
 *                 as stock2. (Until r680 the texts applied only while a separate on / off option was '1'; W1189 §1.4
 *                 R3: a typed version applies — the upgrade removes that option, and a text stored while it was off,
 *                 since it was never sent: config_onu's gpon_config_migrate.)
 * W1189 (TASKS #734, omcid_profile.h R3): EVERY value above resolves the owner's option -> the BASE (the device in force:
 * its label_values sample, its tm_option / cp_hw_ver_sync / ident_pad) -> the module. While an identity option is empty the
 * base's sample is presented exactly as the option's text would be (the same decoding, padding and ME 6 rules); a refused
 * owner's text is named and the base's applies. With no base nothing moves: `make test-ident-matrix`.
 *   omci_loid / omci_lpwd   the LOID pair (DECISIONS D37, W804): ONU-G attrs 10 / 11 and ME 65530 attrs 2 / 3. Set ->
 *                 what the env WOULD hold after config_onu's EEPROM write and `sfp_i2c -g` in LOID mode (the r657 chain:
 *                 config_onu reads the option TRIMMED, `-i9` / `-i10` fill the 24 / 12-byte A2 field with its first bytes,
 *                 `-g` mirrors the field up to its first 0x00; omcid's env read stops at a newline), and the inits /
 *                 the Get-time read take it in place of the env's value. A text with a byte >= 0x80 in its field ->
 *                 REFUSED: sfp_i2c treats that field as a clear and `-g` mirrors nothing (sfp_loid_has_value /
 *                 ascii_run), so r657 sent whatever the env held — the env stays the source. Absent (or blank after the
 *                 trim: config_onu writes nothing) -> the env, as stock2: a LOID the HOST wrote into the EEPROM keeps
 *                 reaching the OLT. THE ONE KNOWING WIRE CHANGE (D37): r657 lost a configured LOID beside a PLOAM password
 *                 at every boot (config_onu init writes the PLOAM password last, the auth mode A2[232] ends at 2 and `-g`
 *                 deletes the env's LOID pair — W752 §1, W751 §2) and sent it after a Save & Apply until the next boot;
 *                 now what is configured is what is sent, at every boot. */
#define OMCID_ID_VENDOR_DEFAULT "SPGA"      /* stock2 0x4549f8 */
#define OMCID_ID_EQUIP_DEFAULT  "SPGMAC"    /* stock2 0x46c4d4 */
enum { OMCID_ME6_OFF = 0, OMCID_ME6_VERSION = 1, OMCID_ME6_ALL = 2 };
enum { OMCID_ID_EEPROM = 0, OMCID_ID_CONFIG = 1, OMCID_ID_REFUSED = 2 };   /* vendor / equipment id: where they come from */
struct omcid_ident {
	bool on;                      /* the UCI start: omcid applies this (the argv start: stock2's sources only) */
	u8   vendor_src, equip_src;   /* OMCID_ID_EEPROM / _CONFIG / _REFUSED (configured but not writable: the EEPROM's) */
	u8   vendor[4];               /* _CONFIG: ONU-G attr 1, ME 6 attr 5 */
	bool pad_space;               /* ident_pad in force is 'space' (R3: the owner's option, else the base's, else nul) */
	bool equip_pad;               /* ident_pad 'space' over the equipment id (wins over equip_src) */
	u8   equip[20];               /* _CONFIG or equip_pad: ONU2-G attr 1 */
	bool version_set;             /* ONU-G attr 2 */
	u8   version[14];
	int  tm;                      /* ONU-G attr 4 as presented: -1 = the template's */
	int  omcc;                    /* TASKS #687: ONU2-G attr 2 as PRESENTED (the base's, else the stack's): -1 = the -o version
				       * omcid runs */
	u8   me6;                     /* OMCID_ME6_*: what cp_hw_ver_sync asks for */
	bool me6_version_set;         /* 7b.3: every ME 6 attr 4 */
	u8   me6_version[14];
	bool me6_all;                 /* the me6-identity rule's conditions hold: attrs 4 / 5 / 9 below */
	u8   me6_a_version[14], me6_a_vendor[4], me6_a_equip[20];
	bool sw_set[2];               /* ME 7 attr 1 per instance, as presented */
	u8   sw[2][14];
	u8   cred_src[2];             /* the LOID pair [0 LOID, 1 LOID password] (D37): OMCID_CRED_* */
	char cred[2][25];             /* OMCID_CRED_CONFIG: the text the inits take in place of the env's (24 / 12 bytes) */
};
enum { OMCID_CRED_ENV = 0, OMCID_CRED_CONFIG = 1, OMCID_CRED_REFUSED = 2 };   /* the LOID pair: where it comes from */
/* W1189 (R3): THE TEXT IN FORCE of a label value of a resolved configuration (which = OMCID_PL_*, omcid_persona.h) — the
 * owner's option when it is set and taken (*from OMCID_BY_OWNER), else the base's sample (_DEVICE), else NULL: the module's
 * own source (_MODULE). from may be NULL */
struct omcid_cfg;
const char *omcid_cfg_label_text(const struct omcid_cfg *c, u32 which, u8 *from);
/* ... and of the software version ME 7 instance img (0 | 1) presents: in each layer image 1 takes image 0's unless it has
 * its own — the owner's omcid_version2, else omcid_version; else the base's sw_version2, else sw_version. NULL = the
 * module's own (the boot loader's imageN_version), or the base's ME 7 picture (sw_images: *from _DEVICE then) */
const char *omcid_cfg_sw_text(const struct omcid_cfg *c, u32 img, u8 *from);
/* the identity the running omcid applies (NULL = none: stock2's sources). The daemon points it at its applied
 * configuration's; the equipment, misc and software-image groups read it. */
void omcid_ident_set(const struct omcid_ident *id);
const struct omcid_ident *omcid_ident_get(void);
/* D37: the LOID pair as the inits read it. name = "omci_loid" / "omci_lpwd" (the env names stock2 reads): true + out (NUL-
 * terminated, cap >= 25) = the configured text when id sets it (OMCID_CRED_CONFIG); false = read the env, stock2's source.
 * omcid_ident_cred_read = the same over the identity the running omcid applies (omcid_ident_get), and it tells the
 * observer (the daemon's record of what a MIB build read — TASKS #620's LOID re-registration plan) each configured read. */
bool omcid_ident_cred(const struct omcid_ident *id, const char *name, char *out, u32 cap);
bool omcid_ident_cred_read(const char *name, char *out, u32 cap);
typedef void (*omcid_ident_cred_seen_fn)(const char *name, const char *value);
void omcid_ident_cred_observe(omcid_ident_cred_seen_fn fn);

/* ---------------------------------------------------------------------------- the MIB transform stage (typed)
 * omcid.sh's Phase 7b on the PARSED line (class, instance, the attribute image, how many attributes the loader stored):
 *   identity  ONU-G 256/0 attrs 1 (vendor id) and 2 (version), ONU2-G 257/0 attr 1 (equipment id), every ME 6 attrs 4 / 5
 *             / 9: the bytes struct omcid_ident resolved (TASKS #621; until r657 7b.1 / 7b.3 wrote the decoded texts here
 *             and the rest came from the EEPROM and the answer rules). The inits write the same bytes where stock2 reads
 *             the EEPROM (omcid_me_equip.c), so a line that does not store an attribute still gets it;
 *   prx126    (7b.2)  VEIP 329 attr 4 (TCP/UDP pointer) = 0xffff;
 *   slot      (7b.2)  ME 5 / 6 0xXX01 -> 0x01SS; ME 11, 264, 329, 65297, 65301, 65305, 65306 0x01PP -> 0xSSPP; ME 277 attr 6
 *                     (related port) 0x01PPqqqq -> 0xSSPPqqqq (G.988 §9.1.5/§9.1.6/§9.5.1/§9.5.5/§9.12.1/§9.2.10).
 *   ip_hosts  (OURS, W866 — TASKS #633 MT1; not an omcid.sh phase) gpon.onu.ip_hosts N = 2..10: after the template's
 *             last line, IP host config data (ME 134) instances 1 .. N-1 are created beside the template's instance 0 —
 *             each one the template does not already hold, all attributes zero, uploaded, bound to NO interface
 *             (OMCI_ME_F_NO_IF: omcid_me_uni.c). The harvest: Nokia's G-010S-A firmware uploads instances 0-2 to a ZTE OLT
 *             (ISPC8 N10, omciMgr BGCB22p03 CreateMEInstances 0x4123d0-0x41240c), ZTE's own F601 ONT ten, 0-9 (ISPC12
 *             §4.2, `mov r4,#10` @0x9dad4); a ZTE OLT addressing instance 1 or up is answered "unknown instance" without
 *             them. Unset, empty or 1 = the template's one instance (no ME is added); anything else is IGNORED with a
 *             log line (ip_hosts_bad). A template with no instance 0 gets none (the option names a count of IP hosts
 *             beside the template's own, so there is nothing to count from) — said in the log and the status.
 * An attribute is rewritten only when the line stored it (the loader stops at an attribute the OMCC version lacks). ME 158
 * has NO transform (DECISIONS D35: always in the MIB). What the stage changed is logged per build (the status document's
 * mib.edits; mib.uc applies it to the template view). */
#define OMCID_XF_EDIT_MAX 96u
#define OMCID_XF_EDIT_MOVE  1u   /* an instance id moved: from -> to */
#define OMCID_XF_EDIT_VALUE 2u   /* an attribute's bytes (structure: 277/6, 329/4) */
#define OMCID_XF_EDIT_IDENT 3u   /* an attribute's bytes (identity: 256/1, 256/2, 257/1, 6/4, 6/5, 6/9 — D12 personal) */
#define OMCID_XF_EDIT_ADD   4u   /* W866: an instance the stage ADDED (ip_hosts: ME 134); `to` = its id */
#define OMCID_IP_HOSTS_MAX 10u   /* ZTE F601's ME 134 instance count (ISPC12 §4.2: the IP-host row's literal 10, the ME
                                  * entry's +0x13 limit 10) — the most any harvested firmware uploads */
struct omcid_xf_edit {
	u8  kind, attr, len;
	u16 cls, from, to;          /* to = the instance after the stage (VALUE / IDENT: the instance the bytes are in) */
	u8  bytes[20];
};
struct omcid_mib_xform {
	bool active;                 /* any transform configured */
	int  slot;                   /* -1 = no slot move, else 0..255 */
	bool prx126;
	u8   ip_hosts;               /* W866: the ME 134 instances wanted in all, 2..OMCID_IP_HOSTS_MAX; 0 = none added */
	bool ident;                  /* the identity below has something for the template (TASKS #621) */
	const struct omcid_ident *id;   /* the configuration's identity (NULL: none) — set by omcid_cfg_resolve / _copy */
	/* the log of the last load (rebuilt by every template load) */
	u32  builds;
	u32  nedit;
	bool edit_trunc;
	bool ip_hosts_no_base;       /* W866: ip_hosts asked for, but the template holds no ME 134 instance 0: none added */
	struct omcid_xf_edit edit[OMCID_XF_EDIT_MAX];
};

/* ---------------------------------------------------------------------------- the inputs */
struct omcid_cfg_io {
	void *user;
	/* `uci -q get <path>`: >= 0 = the value's length (a list joined by one space), < 0 = no such option */
	long (*uci_get)(void *user, const char *path, char *out, u32 cap);
	/* one U-Boot variable (fw_printenv <name>): 0 = a value in out, anything else = unset / unreadable */
	int  (*env_get)(void *user, const char *name, char *out, u32 cap);
	/* `[ -f path ]`: a regular file (symlinks followed) */
	bool (*is_file)(void *user, const char *path);
	/* W1035: the device netifd reports for interface lct (`ubus call network.interface.lct status`: "device"): 0 = one in out;
	 * anything else (no netifd, no such interface, no answer in time; NULL hook: the tests, mibdump) = none — Phase 4 then reads
	 * netifd's rule over the configuration (gk_lct_device) */
	int  (*lct_netifd)(void *user, char *out, u32 cap);
};

/* ---------------------------------------------------------------------------- the resolved configuration */
#define OMCID_CFG_ARGV_MAX 14
/* the text of one row option of the owner's (gpon.onu.persona_quirk / _answer / _attr / _class / _fact: a list joined by one
 * space) — the longest valid one is 32 answers of 31 characters */
#define OMCID_CFG_ROWS_TEXT 1088u
#define OMCID_OMCC_DEFAULT_TEXT "160"   /* -o when gpon.onu.omcc_version is absent or refused (omcid.sh's Phase 3 default) */
struct omcid_cfg {
	bool from_uci;               /* false: the command line named the MIB (-p) — stock2's argv start, nothing read */
	/* the option words the UCI start contributes (omcid.sh's Phase 8 argv, the keys the command line did not give) */
	int  argc;
	const char *argv[OMCID_CFG_ARGV_MAX];
	char wbuf[512];
	/* the MIB template (Phase 1) */
	char tmpl[192];              /* the path omcid loads */
	u8   tmpl_src;               /* AUTO | UCI | ARGV | PERSONA (the base's: its own template, or the module's it names) */
	char mib_uci[72];            /* gpon.onu.mib_file as read ("" = unset) */
	char uni_type[24];           /* gpon.onu.uni_type as read */
	char veip_layout[24];        /* gpon.onu.veip_layout as read */
	char pon_slot[24];           /* gpon.onu.pon_slot as read */
	bool slot_bad;               /* pon_slot set but not a number 0..255: not applied (logged) */
	char ip_hosts[24];           /* W866: gpon.onu.ip_hosts as read */
	bool ip_hosts_bad;           /* set, not empty, and not a number 1..OMCID_IP_HOSTS_MAX: not applied (logged) */
	/* identity, as read — personal (D12); resolved into id (TASKS #621) */
	char vendor_id[96], ont_version[96], equipment_id[96];
	char cp_hw_ver_sync[16];
	struct omcid_ident id;
	struct omcid_mib_xform xf;   /* the transform stage's configuration (UCI start only) */
	/* the other keys: the effective value is struct omcid_opts' after the parse; here where it came from */
	u8   omcc_src, iop_src, lct_src, dbg_src, log_src;
	bool dbg_bad;                /* W855: gpon.onu.omci_log_level is set but not a level 0..4 — the default is used */
	char dbg_raw[24];            /* its text as read (cut to fit), for the messages and the status */
	char iop_uci[72];
	/* W1036: the readers refuse what the registry refuses (gpon_keys.c gk_check / gk_num) — a refused value is named and the
	 * next layer (the IOP mask: the base's, else 0) or the default (the OMCC version: 160) is used */
	bool omcc_bad;               /* gpon.onu.omcc_version set but not a version omcid knows */
	char omcc_raw[72];           /* its text as read */
	bool iop_bad_uci;            /* the option set but not a gk_num number */
	char iop_word[16];           /* the -i word handed over: the mask in decimal */
	char lct_dev[24];            /* the LCT device as netifd uses it (W1035, gk_lct_device: netifd's answer, else network.lct.device,
				      * else the first word of network.lct.ifname) */
	bool lct_dev_set;
	/* the identity's other inputs (TASKS #621: resolved into id, which the reload's plan compares by effect) and ME 7's
	 * download mode (olt_fw_download). Never published (the versions are identity, D12 personal). */
	char tm_option[24], ident_pad[24], olt_fw_download[24];
	char omcid_version[96], omcid_version2[96];
	/* TASKS #672 (W970 §2.1, W972): the local intent — gpon.onu.uvlan / tvlan / mgmt_vlan as read (vi_core.c's sizes) and
	 * parsed by omcid_svc_intent_parse at every resolve; the daemon hands `intent` to omcid_svc_intent_set when this
	 * configuration comes into force. The reload's plan names a change of them LIVE (W970 §1.3 (2)) */
	char uvlan[64], tvlan[256], mgmt_vlan[64], mcast_vlan[64];
	char igmp_version[16];       /* gpon.onu.igmp_version: empty = follow OLT, 1..3 = force */
	char host_vlans[64];         /* PON-side 802.1Q virtual NICs host.<vid> bridged to ME 134 0 */
	char mc_vlan[64];            /* TASKS #740 (W1160): gpon.onu.mc_vlan, the TV's delivery (omcid_svc_intent_parse_mc) */
	struct omcid_intent intent;
	int  intent_rc;              /* omcid_svc_intent_parse's answer: < 0 = a text it refused */
	char serial_prefix[5];       /* W1079: the 4-letter vendor code of the serial in use ("" = none) — never the rest */
	/* W1091 (omcid_library.h): the library the configuration was resolved with. The library a LIVE copy of the configuration
	 * holds is never freed — the daemon hands every live copy's `lib` to omcid_library_keep after each refresh (omcid_main.c
	 * lib_refresh) — so the profile's pointers stay valid in every such copy */
	const struct omcid_library *lib;
	/* W1189 (TASKS #734, omcid_profile.h): the owner's options that choose and change the profile, as read (trimmed; "" =
	 * absent) — gpon.onu.persona ("auto" reads as absent), persona_stack, persona_accept, persona_dying_gasp, and the five
	 * row options (by enum omng_prow_kind: persona_quirk, _answer, _attr, _class, _fact) — and THE RESOLVED PROFILE (R0) */
	char persona_opt[40], persona_stack[28], persona_accept[16], persona_dying_gasp[8];
	char persona_rows[5][OMCID_CFG_ROWS_TEXT];
	struct omcid_profile prof;
};

/* Resolve the UCI start's configuration: c->argv[0 .. argc) are the option words for the keys NOT in `given`
 * (OMCID_OPT_* of the real command line). With OMCID_OPT_P in given nothing is read (c->from_uci = false). */
void omcid_cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io);
/* TASKS #620: copy a resolved configuration — argv[] points into the struct's own wbuf, so a plain struct copy would leave
 * the copy's words pointing into the source; they are rebased onto dst->wbuf */
void omcid_cfg_copy(struct omcid_cfg *dst, const struct omcid_cfg *src);
/* TASKS #666 — OMCID-FIX(mib build fallback): the configuration a START falls back to when the MIB cannot be built from the
 * one it resolved (omcid_main.c): the SHIPPED DEFAULTS — the resolve with every gpon option and every U-Boot override absent
 * (the auto PPTP template, -o 160, -i 0, no transform, no identity of the configuration's: stock2's sources) — except the keys
 * that keep the module reachable and its log where the user put it: the LCT device (-g, the LCT port: netifd's answer and the
 * three network.lct inputs of gk_lct_device) and gpon.onu.omci_log_level / omci_log_to_console (-d / -l). `given` and io as
 * omcid_cfg_resolve's. */
#define OMCID_CFG_FALLBACK_KEEP { "network.lct", "network.lct.device", "network.lct.ifname", "gpon.onu.omci_log_level", \
				  "gpon.onu.omci_log_to_console" }
void omcid_cfg_resolve_fallback(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io);
/* W1230 (the profile builder's preview, W1225 §3.6): the configuration a Save & Apply of the DRAFT d would resolve — the same
 * resolve over the same io, with d's options laid over the saved ones (src/common/omng_draft.h: an option d unsets reads as
 * absent) — and nothing else read: no credential (serial_prefix = the serial's maker code the caller holds, the running
 * configuration's; NULL = none), no netifd (the LCT port is no part of the profile). 0, or -1 and why when a value of d is longer
 * than the field omcid reads it into (it would be cut: refused, never resolved). Nothing is applied or written */
struct omng_draft;
int omcid_cfg_resolve_draft(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const struct omng_draft *d,
			    const char *serial_prefix, char *why, u32 cap);
/* the log lines omcid.sh printed for its decisions ("[omcid] Use OMCI mib file: …", "Patching MIB …"), one per call */
typedef void (*omcid_cfg_say_fn)(void *user, const char *line);
void omcid_cfg_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user);

/* ---------------------------------------------------------------------------- the status document (§24) */
struct omcid_opts;
struct omcid_mibfile_res;
#define OMCID_DOC_RR_MAX 24
#define OMCID_DOC_RL_MAX 8u   /* a reload's live keys / refusals the document keeps (= the plan's: omcid_reload.h) */
struct omcid_doc_state {
	/* W1189: the file's second try — the document with every row of the owner's listed in persona.changes[] did not fit the
	 * 16 KiB its readers take: the rows are counted (changes_more), not listed (omcid_main.c doc_write) */
	bool brief;
	int  loaded;                 /* -1 not built yet, 0 the load failed, 1 loaded */
	u32  mes;                    /* MEs the template created at the last load */
	char error[160];             /* the loader's message when it failed ("" = none) */
	/* TASKS #620: the reload interface, this process's start, its re-registrations and its last reload (STATUS_SCHEMA §24) */
	bool ubus;                   /* the ubus object "omcid" is registered (else SIGHUP only) */
	const char *start_kind;      /* "boot" (the boot's first omcid) · "restart" · "respawn" (after a crash); NULL = "boot" */
	bool start_cycled;           /* this start switched the PON line off and on before the MIB build */
	const char *start_dg;        /* TASKS #688: that cycle's Dying_Gasp (omng_line_dg_word); NULL = the line was not cycled */
	u64  start_mono_ms;          /* TASKS #702 item 7: CLOCK_MONOTONIC ms of this start, stored once (the agent's omcid_start event) */
	u32  rr_count;               /* in-process re-registrations since the start */
	bool rr_active;              /* one is running now (the document is written at its begin and its end) */
	bool rr_have;                /* rr_* below hold the last one */
	u32  rr_mono_s, rr_ms;       /* its begin (CLOCK_MONOTONIC s) and its duration */
	char rr_by[40];              /* who asked: config_onu · luci · SIGHUP · olt-fw-activate · a ubus caller's "by" */
	u32  rr_n;
	const char *rr_reasons[OMCID_DOC_RR_MAX];   /* the keys (static strings: the plan's), none for a plain `reregister` */
	const char *rr_result, *rr_line, *rr_cred;  /* ok · partial · failed / omcid_rr_line_word / omcid_cred_word */
	const char *rr_dg;           /* TASKS #688: its leave's Dying_Gasp (omng_line_dg_word); NULL = the line was not switched off */
	/* TASKS #666 (OMCID-FIX(mib build fallback)): the last template load's failing line (0 = none / not a line) and the build
	 * that could not be done with the configuration — what the MIB runs on instead (STATUS_SCHEMA §24 `mib_fallback`) */
	u32  err_line;
	bool fb_have;
	const char *fb_when;         /* "start" (the shipped defaults) · "reload" (the configuration before it) */
	const char *fb_running;      /* "defaults" · "previous" · "none" (the fallback build failed too) */
	u32  fb_mono_s;
	int  fb_rc;                  /* the failed build's code */
	u32  fb_line;                /* the template line it stopped at (0 = not a template line) */
	char fb_error[160];          /* the loader's message ("" = none) */
	char fb_template[72];        /* the failed configuration's template (basename) */
	u32  fb_omcc;                /* its -o */
	bool rl_have, rl_rereg;      /* the last reload (not a plain reregister) and whether it re-registered */
	u32  rl_mono_s;
	char rl_by[40];
	u32  rl_nlive, rl_nref;
	const char *rl_live[OMCID_DOC_RL_MAX], *rl_ref_key[OMCID_DOC_RL_MAX];
	char rl_ref_why[OMCID_DOC_RL_MAX][128];       /* = omcid_rl_plan ref[].why */
};
/* the "omcid" section's configuration members (no envelope, no braces): the configuration as applied + the last template load,
 * through the reply builder (W906: the file's JSON text and the ubus `status` reply from this one renderer) */
void omcid_cfg_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st);

#endif
