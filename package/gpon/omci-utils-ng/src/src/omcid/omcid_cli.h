/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_cli.h - OUR omcid's command line (TASKS #375, the external interfaces): stock2's lib_cli commands — on stock2 a FIFO
 * pipe (/tmp/pipe/omci_0_{cmd,ack,event,dump}); on ours, since W914 (TASKS #658 D3: ONE transport), the ubus method `cli`
 * (src/common/omci_cli.h; omcid_ubusapi.c m_cli) — and the ubus "network.interface" listener. The PURE half (omcid_cli.c:
 * request parsing, the commands, their reply text; omcid_ifevent.c: an interface event's fields and what it does) builds for
 * host + mips; the SYS half (omcid_sys_ubus.c over sysglue/ubus_glue.c: libubus) is the daemon's, wired into its one loop.
 *
 * REFERENCE: stock2's omcid (md5 5a40144b) + the libcli.so.1 2.7.2 it links, run in the omcid_exec_diff chroot
 * (test/cli_xdiff.py, the captures in test/fixtures/cli/); every behaviour cites its stock2 VA at its site.
 */
#ifndef OMCID_CLI_H
#define OMCID_CLI_H
#include "omcid.h"

/*@ ------------------------------------------------------------------------------------------- the request
 * stock2: cli_pipe_init(core, 1, "omci", ...) @0x403502 — pipe 0 only, /tmp/pipe made by IFXOS_PipeCreate @0x448160; lib_cli's
 * tPipe read at most 64000 bytes (memset(buf, 0, 64000) + fread, SPEC_PIPES §1.2). Ours: the `cli` method's line, at most
 * OMCI_CLI_LINE_MAX (63999) bytes (src/common/omci_cli.h). */
#include "../common/omci_cli.h"

/*@ One request as lib_cli's pipe thread runs it (SPEC_PIPES §1.2, libcli 2.7.2): `req` (len bytes, NUL-terminated by the
 * caller at req[len]; modified in place) is split at '\n' (empty lines skipped); per line the command word ends at the
 * first ' ', '\t' or '\n', the rest is its argument string (leading/trailing white space dropped, runs squeezed); an
 * unknown word answers "errorcode=-1 (unknown command)\n"; a command whose output is exactly ONE byte (lib_cli's
 * "quit" return value) ends the request. Every reply byte goes to `out`; an strbuf that overflows is truncated there
 * (the daemon's sink is sized far above stock's largest reply). */
void omcid_cli_request(struct omci_ctx *ctx, struct mib *mib, char *req, u32 len, strbuf *out);

/*@ rmr (raw_message_recv): the frame is handed to the daemon's OMCI receive path, exactly as one from the OLT
 * (stock2 omci_msg_recv @0x406f6c queues it for its action thread). The daemon installs its own (omcid_core_rx); its
 * return is rmr's errorcode (0, or omci_msg_recv's -2 / -4 / -15). NULL = rmr answers errorcode=0 and nothing is processed. */
typedef int (*omcid_cli_rx_fn)(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len);
void omcid_cli_set_rx(omcid_cli_rx_fn fn);

/* what stock2's command handlers print on the DAEMON's stdout, not on the pipe (swiu's "fct_ret=%d", almd's table, the
 * software-upgrade error lines): the daemon writes it to fd 1; NULL = dropped (a unit test installs a recorder) */
typedef void (*omcid_cli_stdout_fn)(const char *text, u32 len);
void omcid_cli_set_stdout(omcid_cli_stdout_fn fn);

/* swiu's file access (stock2 omci_sw_updt_image_upgrade 0x408ef8: stat, fopen, fread 2048 per window, fclose): size =
 * the file's size or < 0 when stat fails; read = the bytes at offset (up to n), < 0 on a failure. NULL = stat fails. */
struct omcid_cli_file_ops {
	long (*size)(const char *path);
	long (*read)(const char *path, u32 offset, u8 *buf, u32 n);
};
void omcid_cli_set_file_ops(const struct omcid_cli_file_ops *ops);

u32  omcid_cli_action_timeout(void);   /* the value `atg` reports (stock2 ctx+4404, default 900 ms) */
/* `quit` (lib_cli 2.7.2's built-in): true once a request asked the daemon to end — stock2's dummy CLI loop returns and
 * main runs omci_shutdown (0x403588 -> 0x406c64), as for SIGTERM. The daemon's loop polls it after each request. */
bool omcid_cli_quit_requested(void);
void omcid_cli_reset(void);            /* the module's own state back to the process-start values (tests) */

/*@ ------------------------------------------------- THE SHARED CORE (TASKS #632 N1.0, DESIGN_N1_UBUS_API §3.1)
 * The pipe's ME reads and writes and the ubus API's methods (omcid_ubusapi.c) are ONE code: the collector fills a typed
 * record of one ME with exactly the reads stock2's dump_me 0x4044c8 runs; meg / mda / mdx render it as text / XML,
 * mib.dump / me.get as blobmsg. The write verbs' cores below are what meads / mec / med run after parsing their text, and
 * (omcid_core_create) what the placement overlay's LOCAL instances are made by. Error codes are the pipe's (stock2's
 * omci_error). */
#include "omcid_table.h"     /* OMCID_TBL_COPY_MAX */
#include "omcid_alarm.h"     /* OMCID_ALARM_BITMAP_SIZE */
#include "str/str.h"
#include <unistd.h>
#include <poll.h>
enum { OMCID_MER_VAL = 0, OMCID_MER_ROWS, OMCID_MER_TBLERR };
struct omcid_mer_attr {
	u8  n, size, fmt, kind;      /* kind: OMCID_MER_* */
	u16 prop, off;               /* OMCID_AP_*; VAL: the value's offset in data[] */
	bool skipped;                /* a TABLE attribute whose copy was not made (values off, or not asked for) */
	const char *name;
	u32 toff, tlen;              /* ROWS: the copy's bytes in tbl[] */
};
struct omcid_mer {
	int err;                     /* 0, or the pipe's errorcode: -8 no class, -11 no ME, -14 interval >= 3 */
	u16 class_id, inst, cprop;   /* cprop: the class property word (OMCID_MP_*) */
	const char *name, *upload;   /* the class name; meg's "Upload" word: yes / no / no_pm */
	struct me *me;
	bool values, has_alarms;     /* has_alarms false = meg's "-" */
	u8  alarms[OMCID_ALARM_BITMAP_SIZE];
	u8  nattr;
	/* r684 part MB2: WHOSE the layout of the printed attributes is (mib.dump's class `layout` / `added`, the fact the MIB page
	 * judges a print by): layout 1 / 2 = omcid's own first / second layout of the class (omcid_model_layout: the model row
	 * attr_info prints from), 0 = a class of the identity's own (no model row, omcid_model_of); added = the attributes the
	 * identity appended past omcid's last (a DERIVED class, omcid_lib_class.added; omci_attr_bit order) */
	u8  layout;
	u16 added;
	struct omcid_mer_attr at[16];   /* the attributes meg prints at this OMCC, in number order */
	u8  data[OMCID_ME_DATA_MAX + 256];   /* the ME through every getter (zero past OMCID_ME_DATA_MAX) */
	u32 tlen;
	u8  tbl[16u * OMCID_TBL_COPY_MAX];
};
/* one ME into r: values false = no getter and no table copy (md's list); want = the attributes whose TABLE copy is made
 * (0xFFFF = all, as the dump). Returns r->err. */
int  omcid_mer_collect(struct omci_ctx *ctx, struct mib *mib, u16 class_id, u16 inst, u32 interval, u16 want,
		       bool values, struct omcid_mer *r);
struct omcid_mer *omcid_mer_scratch(void);            /* the one static record (the daemon has no heap) */
const char *omcid_mer_type_name(u8 fmt);              /* PTR BF SINT UINT STR ENUM TBL (0x44a990), "" outside 1..7 */
void omcid_mer_props(u16 prop, char out[12]);         /* meg's 11-letter property string RWSAOUTPNEY / '-' */
/* the next ME in md's order (class array ascending, instances ascending), NULL past the last; prev NULL = the first */
struct me *omcid_mib_walk(struct mib *m, struct me *prev);
/* meadg's core: the attribute's size (-8 / -7), the ME (-11) and its validity at this OMCC (-14), one me_read; out gets
 * the value (*size bytes: 0 past the image), *size the model size */
int  omcid_core_attr_get(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr, u8 *out, u32 cap, u32 *size);
int  omcid_core_attr_check(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr);   /* the same, no read */
/*@ meads's core: nval = the value's byte count as the parser found it (-1 = more than 58 bytes); avc false = no AVC (the
 * API's internal set, DESIGN_N1 §2.2); *changed / *avc_sent may be NULL */
int  omcid_core_attr_set(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr, const u8 *val, int nval,
			 bool avc, bool *changed, bool *avc_sent);
/* meads's core for n (1..16) attributes of one ME written as ONE write — every value staged on one image, the
 * class validate run once on it (the overlay's ME 171 association type + pointer: omcid_cli.c has the contract) */ /*@ TASKS #654 (W896) */
struct omcid_attr_val { u32 attr; const u8 *val; int nval; };
int  omcid_core_attrs_set(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, const struct omcid_attr_val *av, u32 n,
			  bool avc, bool *changed, bool *avc_sent);
/* mec's core: one template line (cut at 1023 bytes) through the template's own parser -> the create; 0 = a class not in
 * the MIB (nothing made), as mec */
int  omcid_core_create_line(struct omci_ctx *ctx, struct mib *mib, const char *line);
/* the same create from a built image (the overlay's LOCAL instances, omcid_overlay.c): flags OMCID_MECREATE_* */
int  omcid_core_create(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 flags, const u8 *image);
int  omcid_core_delete(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);   /* med's core: 0 / -11 */

/* ----------------------------------------------------------------------- the texts (omcid_cli_text.c, GENERATED) */
extern const char omcid_cli_usage_md[], omcid_cli_usage_mda[], omcid_cli_usage_meg[], omcid_cli_usage_meadg[],
	omcid_cli_usage_meads[], omcid_cli_usage_mec[], omcid_cli_usage_med[], omcid_cli_usage_rmr[],
	omcid_cli_usage_meas[], omcid_cli_usage_atg[], omcid_cli_usage_ats[], omcid_cli_usage_mng[],
	omcid_cli_usage_help[];
extern const char omcid_cli_usage_cda[], omcid_cli_usage_cdx[], omcid_cli_usage_mdx[], omcid_cli_usage_cg[],
	omcid_cli_usage_dlg[], omcid_cli_usage_dls[], omcid_cli_usage_dmlg[], omcid_cli_usage_dmls[], omcid_cli_usage_vig[],
	omcid_cli_usage_omcivg[], omcid_cli_usage_cpg[], omcid_cli_usage_meis[], omcid_cli_usage_mecg[],
	omcid_cli_usage_meaog[], omcid_cli_usage_meatg[], omcid_cli_usage_meavg[], omcid_cli_usage_meapg[],
	omcid_cli_usage_measg[], omcid_cli_usage_rms[], omcid_cli_usage_acoff[], omcid_cli_usage_acon[], omcid_cli_usage_ie[],
	omcid_cli_usage_what[], omcid_cli_usage_quit[], omcid_cli_what[];
extern const char omcid_cli_legend[], omcid_cli_md_rule[], omcid_cli_dash[];
extern const char omcid_cli_usage_img[], omcid_cli_usage_ims[], omcid_cli_usage_mps[], omcid_cli_usage_aas[],
	omcid_cli_usage_fe[], omcid_cli_usage_asnr[], omcid_cli_usage_mr[], omcid_cli_usage_ac[], omcid_cli_usage_pe[],
	omcid_cli_usage_meag[], omcid_cli_usage_swiu[], omcid_cli_usage_almd[], omcid_cli_almd_rule[], omcid_cli_almd_head[];
struct omcid_cli_map_name { u32 type, count; const char *name; };   /* stock2's mapper table 0x4a2b20 */
struct omcid_cli_get_mask { u16 class_id, mask; };                  /* the attributes with a get handler (record +0x18) */
extern const struct omcid_cli_map_name omcid_cli_map_names[];
extern const u32 omcid_cli_map_names_n;
extern const struct omcid_cli_get_mask omcid_cli_get_masks[];
extern const u32 omcid_cli_get_masks_n;

/* ---------------------------------------------------------------- the debug levels (dlg / dls / dmlg / dmls, -d)
 * stock2 keeps an 11-module level table (.data 0x4a2744, 8-byte rows; initial levels 4 1 1 1 1 4 1 4 4 4 4), the omci_api's
 * own level for module 2 (0x4a2b14, initial 2; omci_api 0x4324f8 / 0x432508) and the IFXOS level for module 8 (0x4a2fd4).
 * Levels: 0 MSG .. 3 ERR, 4 OFF. They select how much of stock2's trace output reaches its log; OUR omcid prints no
 * per-module traces (its log is its own say() lines), so here they are stored and reported — what the pipe shows. */
int  omcid_dbg_module_level_set(u32 module, u32 level);   /* 0x406e2c: -2 module >= 11 or level >= 5 */
int  omcid_dbg_module_level_get(u32 module, u32 *level);  /* 0x406e94: -3 NULL, -2 (level 0) module >= 11 */
int  omcid_dbg_level_set(u32 level);                      /* 0x406f24: every module; -2 level >= 5 (main's -d too) */
void omcid_dbg_mib_reset(void);                           /* mib_reset 0x40c6cc's save / restore of the levels */

/*@ ------------------------------------------------------------- the ubus "network.interface" listener (PURE half)
 * stock2 (DATA, decoded 2026-10-14): ubus_connect(NULL) + ubus_register_event_handler(ctx, ev, "network.interface")
 * @0x446cd8, a uloop thread "omciubus" @0x446ef0. The callback @0x446bf0 parses {interface: string, action: string}
 * (policy @0x490cd0) and queues {ifname[16], up = action == "ifup"}; the thread hands each to the api event callback as
 * event 6 (@0x4342f0) -> omci_net_iface_state_cb @0x408714: only up; "host" -> ME 134 instance 0, "lan" -> 1 (@0x40a5b8,
 * else nothing); if that ME's IP options (attr 1) bit 0 (DHCP) is set: me_attr_update @0x40b44c of attributes 9..15 in
 * order (each: the live value through the getters, then me_data_write of that one attribute — validate, update, store,
 * AVC when it changed), the first error ending the chain.
 * OURS (2026-10-14): the connection, the registration and blobmsg_parse are libubus / libubox, on omcid's own loop
 * (sysglue/ubus_glue.c; the hand-written ubus wire codec that stood here until then is gone, DECISIONS D32(b)). */
/* the event's type and its {interface, action} strings as blobmsg_parse left them (NULL = absent / not a string): false =
 * nothing to do (another event, a field missing); else ifname = the 16-byte cut of the interface, *up = action "ifup" */
bool omcid_ubus_iface_event(const char *type, const char *iface, const char *action, char *ifname, u32 ifcap, bool *up);

/*@ the event itself (omci_net_iface_state_cb @0x408714, through the 16-byte name the queue keeps @0x446c84):
 * 0 = handled or ignored (not up / not host or lan / no such ME / DHCP off), else the stock error of the first
 * failing step (-16 for an interface name that maps to no instance: @0x408764-0x408776) */
int omcid_ifevent(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up);
/*@ OMCID-FIX(host mac follows the netdev) (N5): the same event's second effect, ours alone — netifd's `ifup` of interface host
 * makes ME 47 TP type 4's destination-MAC filter follow the host netdev's MAC (omcid_misc.h omcid_bridge_iphost_follow). DATA,
 * netifd 2026.09.11 (the image's): a changed `macaddr` of a device is no live-apply option (device.h DEV_ATTR_MACADDR after
 * __DEV_ATTR_LIVE_APPLY_MAX), so device_apply_config RESTARTs the device — the interface goes down (`ifdown`), set_device_state
 * puts the MAC on the netdev, and the interface comes up again (`ifup`, interface_queue_event) — the `ifup` is after the MAC is
 * on. Its result for the daemon's line: 1 followed, 0 nothing (another event, no filter, the same MAC), -1 the driver refused. */
int omcid_ifevent_follow(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up);

/*@ ------------------------------------------------------------------------------------- the SYS half (omcid_sys_ubus.c)
 * MIPS-only definitions; the daemon's loop polls the fd pollfd() names (fd -1 = nothing to wait for now) and calls
 * service() with its revents (0 on a timer pass); next_due() = the absolute ms of a pending retry / deadline, 0 none.
 * (W914: the FIFO server omcid_sys_cli.c went — its ack wait and the three fixes it carried (cli no wedge, cli abandoned,
 * cli stale file: OMCID_FIXES.md's `cli over ubus` row says why none is needed), the per-pipe lock it read and the request
 * label of its drop lines with it.) */
void omcid_ubus_sys_start(u64 now);               /* first connect attempt (never fails: retried every 5 s) */
void omcid_ubus_sys_pollfd(struct pollfd *pf);
u64  omcid_ubus_sys_next_due(void);
void omcid_ubus_sys_service(struct omci_ctx *ctx, struct mib *mib, short revents, u64 now);
void omcid_ubus_sys_flush(u32 budget_ms);          /* the exit: the queued netifd requests sent and answered (bounded) */
/*@ TASKS #632 N1.0: the ubus API (omcid_ubusapi.h): wire the daemon's facts in once (after the MIB is built); then each loop
 * iteration runs at most ONE deferred request (step: true = another one waits — the loop comes round at once) */
struct omcid_api_env;
void omcid_ubus_api_setup(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_env *env);
bool omcid_ubus_api_step(struct omci_ctx *ctx, struct mib *mib);
/* meads on THE IP host (ME 134, omcid_me_uni.c): the image it stored (the ifup listener's baseline follows stock2's me->data) */
void omcid_ifevent_stored(struct mib *mib, const struct me *me, const u8 *image);

#endif
