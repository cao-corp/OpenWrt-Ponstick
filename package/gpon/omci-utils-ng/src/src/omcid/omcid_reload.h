/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_reload.h — a Save & Apply reaches OUR omcid as an IN-PROCESS reload; what the OLT must re-read is applied by ONE
 * in-process re-registration (TASKS #620; DECISIONS D34, user 2026-10-15: "In-process, at once"; DESIGN_NATIVE_CONFIG §3.1,
 * §4.1, §5 Step 2). PURE tier (host + mips): every driver call through omci_api_issue_fd, every other effect through a hook.
 *
 * THE PLAN (omcid_rl_plan): the configuration omcid APPLIED (its last resolve) is compared with a fresh resolve (UCI + the
 * U-Boot env through omcid_config.c), key by key, by EFFECT where omcid computes one (the template path — a base's own template by
 * its text, W1230 — and its transforms,
 * the -o / -i / -g values, the log level and target, ME 7's download mode) and by value where omcid only re-registers for
 * the key (DESIGN §3.1 REREGISTER (c)/(d)). Three outcomes per key:
 *   LIVE        applied at once, nothing the OLT sees: uvlan / tvlan / mgmt_vlan / mc_vlan (the local intent, TASKS #672, #740), omci_log_level (omcid_dbg_level_set = the pipe's `dls`, 0..4; a
 *               stored text that is not a level 0..4 — W855, omcid_log_level_parse — is answered REFUSED with its reason and
 *               the default level 3 is what runs, as at a start) and omci_log_to_console (the log target is reopened);
 *   REREGISTER  one in-process re-registration (below) for any number of them, its reasons named by key (never by value);
 *   (anything else omcid does not read: the reload ignores it — the declaration, `config_onu apply_rules`, says who does).
 * The daemon adds what only it can read: the LOID pair the last MIB build read (the configured one, else the env — D37),
 * the EEPROM vendor / equipment id the ONU-G / ONU2-G inits read (a drifted field), and — when the caller asks (`credentials`) — the GPON serial / PLOAM
 * password the next boot would hand the driver (omcid_cred_plan).
 *
 * THE RE-REGISTRATION (omcid_rereg_run), in omcid's own loop (no other message is serviced meanwhile). THE RULE: every
 * LAN-port state change happens with the PON line ON — none between FIO_ONU_LINE_ENABLE_SET 0 and SET 1. mod_onu's per-port
 * enable/disable handler refreshes the port's cached link status only while the line flag is set; an enable or a disable
 * with the line off leaves the cache stale, the next enable then finds "no change" and never re-activates the port's
 * module: the host link's receive path stays dead until a toggle with the line on (W795 §0 — 7.5.1's own gate, ours
 * faithful; bench r654 2026-10-17: `onules 0; lan_port_disable 0; lan_port_enable 0; onules 1` dead 4 of 4, the same
 * toggle with the line on alive 5 of 5). In r654 the teardown and the build ran as ONE step inside the line-off window,
 * and the stick's management link died after most re-registrations (TASKS #620's release-blocking bug). Steps:
 *   1 the line read (FIO_ONU_LINE_ENABLE_GET);
 *   2 the old MIB torn down as a process exit did it, the line still on (ops->teardown; omcid_rereg_teardown below) —
 *     notifications off from here, as at a start. ME 11's shutdown clears its port's uni_port_en (LAN_PORT_CFG_SET);
 *   3 enabled -> omng_line_leave (src/common/omng_line.h): FIO_ONU_LINE_ENABLE_SET 0 and read back — no Dying_Gasp, whatever
 *     the persona (TASKS #688, W1107: a re-registration never announces itself)
 *     (onu_line_enable_set @0x1f088, the disable arm: upstream off, the PLOAM FSM forced to O0 and frozen — W520 §3.1,
 *     DECISIONS D30's mechanism);
 *   4 the OMCI frames of the session being ended are dropped: those the core queue holds (`pe 0`; with its message-pool
 *     slots — omcid_core_session_drop, TASKS #634) and those still queued in the ONU FIFO (those that came during the
 *     teardown too; events go on to the alarm / PM groups as in the loop) — ops->drain;
 *   5 the credentials, when asked and they differ from the driver's: FIO_GTC_SERIAL_NUMBER_SET / _PASSWORD_SET + read back
 *     (W762's verified sequence, moved from config_onu: 7.5.1's setters only store, the values are read at the next
 *     Serial_Number_ONU / Password — W520 §1, §5.1) — GTC calls only, no LAN port;
 *   6 at least OMCID_REREG_GAP_MS after step 3: FIO_ONU_LINE_ENABLE_SET 1 and read back, one retry 200 ms later — the
 *     line is never left off (LESSONS F.57: an omcid that starts with the line off crash-loops);
 *   7 the new MIB built as a new process's start did it, the line on again (ops->build; omcid_rereg_build below): the
 *     omci_api state zeroed, the new configuration applied, the start-up's driver reads and event start, the MIB created
 *     from the new template and transforms — ME 11's admin-unlocked create switches its LAN port on (FIO_LAN_PORT_ENABLE);
 *   8 omci_api_start (a new process's last start-up step: the line up -> omci_api_start_resume, TASKS #634: the ANI
 *     exception meter's record re-established from the driver and the SCE IP pair for the OMCC version now; not enabled
 *     -> the GPE bring-up), then the multicast core's start step (omci_mcc_reinit). What every step leaves, against a
 *     fresh start, item by item: port_scoping/a4_specs/W802_634_rereg_state.md.
 * So the order is r653's process restart's (config_onu stopped omcid — its exit tore the MIB down with the line on —,
 * switched the line off and on, and started a new omcid, which built its MIB with the line on), in one process. A line
 * that was not enabled before (the bench's no_gpei diagnostic) is left alone: steps 2, 7 and 8 only (8 then enables it after
 * the build — the order of a boot's first omcid, unchanged). A line whose state cannot be read: the same, and the result
 * says so. A line that could not be switched off: the same steps, the line on throughout. A line that could not be switched
 * back on: the MIB is built anyway (an omcid without its MIB answers no OLT) and the result is failed — with the
 * not-enabled line, the paths where the build can still meet a line that is off.
 * OMCID-FIX(in-process reregistration) — where stock2's omcid was restarted by its init script for every setting (and its
 * reload_service restarted the optics), ours re-registers in-process; DEVIATIONS §G "in-process re-registration". */
#ifndef OMCID_RELOAD_H
#define OMCID_RELOAD_H

#include "omcid.h"
#include "omcid_config.h"
#include "base/base.h"

#define OMCID_REREG_GAP_MS 200u     /* config_onu's: the OLT misses the ONU's bursts (LOSi takes < 1 ms) */ /*@ D30 */
#define OMCID_RL_MAX       24u
#define OMCID_RL_LIVE_MAX  OMCID_DOC_RL_MAX   /* (the status document keeps as many: omcid_config.h) */
#define OMCID_RL_REF_MAX   OMCID_DOC_RL_MAX

/* ---------------------------------------------------------------------------------------------------- the plan */
struct omcid_rl_plan {
	u32 n;                                 /* REREGISTER reasons (key names, deduplicated, in table order) */
	const char *rereg[OMCID_RL_MAX];
	u32 nlive;                             /* LIVE keys that changed (applied by the daemon) */
	const char *live[OMCID_RL_LIVE_MAX];
	u32 nref;                              /* refused: the key and why (the running value kept) */
	struct { const char *key; char why[128]; } ref[OMCID_RL_REF_MAX];   /*@ (128: TASKS #707's OMCC refusal names 130) */
	int  dbg_level;                        /* -1 = unchanged, else the level to apply (0..4) */
	bool log_reopen;                       /* the log target changed: reopen it */
	bool swdl;                             /* olt_fw_download's mode changed (applied inside the re-registration) */
	u32  swdl_mode;                        /* OMCID_SWDL_* of the new configuration */
};
/* a = what omcid applied (cfg + the parsed options), b = the fresh resolve */
void omcid_rl_plan(struct omcid_rl_plan *p, const struct omcid_cfg *a, const struct omcid_opts *ao,
		   const struct omcid_cfg *b, const struct omcid_opts *bo);
void omcid_rl_add(struct omcid_rl_plan *p, const char *key);          /* one more REREGISTER reason (deduplicated) */
void omcid_rl_refuse(struct omcid_rl_plan *p, const char *key, const char *why);
/* the reasons as "a, b, c" (or "-" when none) */
void omcid_rl_reasons(const struct omcid_rl_plan *p, char *out, u32 cap);

/*@ ----------------------------------------------------------------------------------------------- credentials
 * The next boot's GPON serial and PLOAM password, as the boot's onu step hands them to the driver (W762 §2, IMPL_CONFIG_ONU
 * §11.9; W922, TASKS #657 D2 step 1 — the boot's rule, co_pure.h co_sn_config / co_pw_config): the serial = the CONFIGURED
 * gpon.onu.nSerial when the driver can take it, else env nSerial (the anchor); the password = the configured
 * gpon.onu.ploam_password (+ _fmt) when it is one, else env nPassword, else the vendor default (CO_PW_VENDOR_DEFAULT_WORDS;
 * gpon.ploam.nPassword until W922 step 4) — whatever the gpon.ploam options hold (W1023: the boot replaces a refused or empty
 * one by the option registry's default, so the password always reaches `onu gtccs`). The forms config_onu's co_pure.c accepts
 * (co_sn_boot_wire / co_pw_boot_bytes — ONE copy, linked into omcid). Compared with the driver's
 * (FIO_GTC_SERIAL_NUMBER_GET / _PASSWORD_GET); only a differing one is set. Not live in O7 (forced out of O7 the
 * transmitter stays off — W520 §5.3.2) or when the PLOAM state cannot be read. Values never logged, never published. */
enum { OMCID_CRED_NONE = 0, OMCID_CRED_SAME, OMCID_CRED_SET, OMCID_CRED_SET_LINE_OFF, OMCID_CRED_NOT_OFF,
       OMCID_CRED_FAILED, OMCID_CRED_O7, OMCID_CRED_NO_STATE, OMCID_CRED_NO_LINE, OMCID_CRED_NO_DRIVER };
struct omcid_cred {
	bool asked;                  /* the caller asked (ubus reload {"credentials": true}) */
	bool sn, pw;                 /* differs from the driver: to be set */
	bool sn_form, pw_form;       /* the next boot's value has a certain driver form (else left to the boot) */
	u8   snb[8], pwb[10];
	u8   outcome;                /* OMCID_CRED_* */
};
#define OMCID_IOC_GTC_SN_SET   0x80080313u   /* gtc_func_tbl nr 19 gtc_serial_number_set, 8 B in (7.5.1 abi; config_onu.c) */
#define OMCID_IOC_GTC_SN_GET   0x40080314u   /* nr 20 gtc_serial_number_get, 8 B out */
#define OMCID_IOC_GTC_PW_SET   0x800a0315u   /* nr 21 gtc_password_set, 10 B in */
#define OMCID_IOC_GTC_PW_GET   0x400a0316u   /* nr 22 gtc_password_get, 10 B out */
#define OMCID_IOC_PLOAM_STATE_GET 0x400c0604u   /* {curr, previous, elapsed_ms}, 12 B (gpon/gpon.h GPON_FIO_PLOAM_STATE_GET) */
void omcid_cred_plan(struct omci_ctx *ctx, const struct omcid_cfg_io *io, struct omcid_cred *c);
/* set the differing ones and read them back; c->outcome = how (OMCID_CRED_SET / _SET_LINE_OFF) or OMCID_CRED_FAILED */
void omcid_cred_set(struct omci_ctx *ctx, struct omcid_cred *c, u8 how);
void omcid_cred_wipe(struct omcid_cred *c);
const char *omcid_cred_word(const struct omcid_cred *c);   /* the reply's "credentials": same | set | not_live:<why> | … */
/* the one log line (no value; "" when there is nothing to say) */
void omcid_cred_line(const struct omcid_cred *c, char *out, u32 cap);

/* ------------------------------------------------------------------------------------------- the re-registration */
struct omcid_rr_ops {
	void *user;
	void (*sleep_ms)(void *user, u32 ms);
	u64  (*now_ms)(void *user);
	void (*drain)(void *user);              /* drop the OMCI frames queued in the ONU FIFO (may be NULL) */
	void (*teardown)(void *user);           /* step 2: the old MIB's destroys (the line still on) */
	int  (*build)(void *user);              /* step 7: 0 = the MIB is built (the line on again) */
};
struct omcid_rr_res {
	s8   line;                              /* the line before: 1 enabled, 0 not enabled, -1 unknown */
	bool down;                              /* switched off (and read back off) */
	bool up;                                /* on again (read back), or never switched off */
	bool retried;                           /* the switch-on needed its retry */
	u8   dg;                                /* step 3's Dying_Gasp: enum omng_line_dg — OFF (a re-registration sends none) */
	int  build_rc;                          /* ops->build's */
	int  start_rc;                          /* omci_api_start's */
	u32  dropped;                           /* step 4: frames the core queue still held (`pe 0`) dropped */ /*@ #634 */
	u32  took_ms;
};
void omcid_rereg_run(struct omci_ctx *ctx, struct omcid_cred *cred, const struct omcid_rr_ops *ops, struct omcid_rr_res *r);
/* "cycled" | "not_enabled" | "unknown" | "not_off" | "failed" (the reply's / document's "line") */
const char *omcid_rr_line_word(const struct omcid_rr_res *r);

/* step 2 as a process exit did it: mib_destroy_ex under the MIB lock (every ME's shutdown in stock2's class order, the
 * groups' state, the api tail) */
void omcid_rereg_teardown(struct omci_ctx *ctx, struct mib *m);
/* step 7 as a new process's start did it, in its order: the omci_api state zeroed (omci_ctx_open's memset), apply(user)
 * (the new configuration into ctx: -o / -i / -g, the template, ME 7's mode and boot snapshot), omci_api_init_seq
 * (capability, port map, GTC configuration, the event start, the mapper reset), mib_init_ex (the classes,
 * mib_reset(force): the template through the transform stage, the LCT ME, the snapshot). Returns the first failure (an
 * init_seq failure: the MIB is still built — the old process's state is gone either way). */
int omcid_rereg_build(struct omci_ctx *ctx, struct mib *m, void (*apply)(struct omci_ctx *ctx, void *user), void *user);

#endif
