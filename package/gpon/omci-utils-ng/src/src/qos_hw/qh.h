/* SPDX-License-Identifier: GPL-2.0-only */
/*@ qh.h — `omng qos_hw`: what the packet engine's QoS hardware is programmed with, read back (TASKS #498 phase 5, the
 * hardware half; contract DESIGN_LIVE_PAGES_498.md §17.2, notes port_scoping/omci_utils/IMPL_QOS_HW.md).
 *
 * One walk over the GPE's config getters through the ONU driver's CLI ioctl, ON DEMAND (the QoS panel's open; rpcd caches the
 * answer 60 s). Every verb is a GETTER classed NONE, IND or COP from the ORACLE (LIVE_SOURCES_498.md §1.1 and its reg_effect run,
 * IMPL_QOS_HW.md §2, W631 §2.4): no setter, no reset, no counter, no clear-on-read register — qh_cmd / qh_cmd_tr refuse any verb
 * not in qh_verbs[], whatever the caller asks.
 *
 *   T-CONTs        gpe_tcont_get 0..31              NONE  kept when alloc_id != 255 (the oracle's "not valid" default)
 *   GEM ports      gpegpg <id> for every GEM port ID IND   kept when errorcode == 0 (-0xbc3 = no such port)
 *   egress queues  gpeeqcg 0..255, + gpeeqg <q>     IND   kept when enable == 1; gpeeqg gives its egress port + scheduler input
 *   schedulers     gpescg 0..127, + gpe_scheduler_get IND kept when output_enable == 1
 *   shapers        gpetbscg 0..255, + gpetbsg <i>   IND   kept when enable == 1; gpetbsg gives the scheduler input it shapes
 *   meters         gpemcg 0,2,..,510                IND   kept when errorcode == 0 (a disabled pair answers -0xbc3)
 *   GEM table rows gpetr 33|25 <gpix>               COP   per kept GEM port: its US / DS GEM port table row (W631)
 *   egress ports   gpeepcg <epn>                    IND   for every port a kept T-CONT or queue names
 *
 * Walk (and section) order: tconts, schedulers, shapers, queues, meters, gem_ports, egress_ports — each section can then be
 * resolved against the ones before it: a queue's scheduler path and its shaper, a GEM port's queue / egress port / T-CONT.
 * ⛔ `gpetr` is the one two-argument verb: qh_cmd refuses it; only qh_cmd_tr builds it, for table 25 or 33 and a row < 256
 * (the COP READ command takes the row unmasked, so a larger index would turn into another COP command — W631 §2.4).
 * PURE tier: the walk and its JSON over a caller-supplied CLI function (the host tests fake it; qos_hw.c plugs the driver in).
 */
#ifndef QH_H
#define QH_H

#include "base/base.h"
#include "str/str.h"

#define QH_VERSION "1"
#define QH_TCONTS 32u          /* ONU_GPE_MAX_TCONT: gpe_tcont_get refuses idx >= 32 (-5) */
#define QH_GEM_IDS 4096u       /* ONU_GPE_MAX_GEM_PORT_ID: gpegpg refuses id >= 4096 */
#define QH_QUEUES 256u         /*@ EGRESS_QUEUE_ID_MAX (walk 0..255 only: DEVIATIONS A43 — ours refuses 256) */
#define QH_SCHEDULERS 128u     /* ONU_GPE_MAX_SCHEDULER */
#define QH_SHAPERS 256u        /* ONU_GPE_MAX_SHAPER */
#define QH_METERS 512u         /* ONU_GPE_MAX_TBM: meters are PAIRS, even indices 0..510 */
#define QH_EPORTS 72u          /* ONU_GPE_MAX_EGRESS_PORT */
#define QH_ALLOC_NONE 255u     /* gpe_tcont_get's alloc_id of a T-CONT that is not valid (oracle movn default 0xff) */
#define QH_TBL_DS_GEM 25u      /*@ ONU_GPE_DS_GEM_PORT_TABLE: 256 rows x 128 bits (oracle cop_tbl_cfg row 25, W631 §1.0) */
#define QH_TBL_US_GEM 33u      /* ONU_GPE_US_GEM_PORT_TABLE: 256 rows x 64 bits (row 33) */
#define QH_GPIX 256u           /* rows of both tables = GEM port indices (gpix) */
#define QH_SBINS 1024u         /* scheduler inputs: 128 schedulers x 8 */
#define QH_PATH_MAX 9u         /* a queue's scheduler path: at most 9 levels (the TMU walk's own bound, lvl < 8 + the leaf) */
#define QH_SCHED_NONE 255u     /* gpe_scheduler_get's connected_scheduler_index / port_idx for "none" */
#define QH_MAX_ERRORS 16u
#define QH_REPLY_CAP 16384u     /* = GPON_CLI_BUF (the driver helper's reply buffer; qos_hw.c asserts it) */

/* the only verbs qos_hw ever sends, with their oracle class (the never-list gate of ngd_live_test reads this table too) */
struct qh_verb { const char *verb; const char *cls; };
extern const struct qh_verb qh_verbs[];
extern const u32 qh_verbs_n;
bool qh_verb_ok(const char *verb);
/* "<verb> <arg>" into buf: its length, or -1 = refused (a verb not in qh_verbs[], `gpetr`, or no room) */
int qh_cmd(char *buf, u32 cap, const char *verb, u32 arg);
/* "gpetr <table> <row>": its length, or -1 = refused (a table other than 25 / 33, a row >= 256, or no room) */
int qh_cmd_tr(char *buf, u32 cap, u32 table, u32 row);

/* the CLI transport: one command, its reply (NUL-terminated) in reply[cap]. Returns the reply length, -EIO when the
 * driver refused the command (no reply text), or another -errno = the transport failed (the walk stops there). */
typedef long (*qh_call_fn)(void *ctx, const char *cmd, char *reply, u32 cap);

struct qh_io {
	qh_call_fn call;
	void *ctx;
	char *reply;                 /* QH_REPLY_CAP bytes: the driver helper's requirement */
	u32 cap;
	u64 (*now_ms)(void);         /* cost_ms; NULL = 0 */
	/* results of the walk */
	u32 calls;                   /* commands sent */
	bool dead;                   /* the transport failed: every later object is missing (errors says so) */
	u32 nerr;
	char err[QH_MAX_ERRORS][40];
};

struct qh_opts {
	u32 gem_id_end;              /* walk GEM port IDs 0..gem_id_end-1 (QH_GEM_IDS = all; 0 = skip the walk) */
	const u16 *gem_ids;          /* or exactly these IDs (n_gem_ids > 0) */
	u32 n_gem_ids;
};

/* The reply's first ` <field>=` unsigned integer (decimal / 0x hex; "-" refused), at the start or after white space. */
bool qh_field(const char *reply, const char *field, u32 *v);
/* errorcode= of a reply (signed); false if absent */
bool qh_errorcode(const char *reply, s32 *v);
/* `gpetr`'s "data=" words: exactly n 8-digit hex words (then only white space), in the order PRINTED — the driver prints the row
 * REVERSED (gpe_table_raw_swap), so printed[k] = data[n-1-k]. false = anything else. */
bool qh_words(const char *reply, u32 *w, u32 n);

/*@ the io core qos_hw and vlan_hw share (W1355, TASKS #792 X4): qh_note records "<kind>:<verb>" once in io->err (at most
 * QH_MAX_ERRORS); qh_xchg sends one command: 1 = answered errorcode 0 (the reply is in io->reply), 0 = answered with another
 * code (or refused by the driver: -EIO), -1 = transport failed (io->dead set) or no errorcode in the reply (each noted) */
void qh_note(struct qh_io *io, const char *kind, const char *verb);
int qh_xchg(struct qh_io *io, const char *cmd, const char *verb);

/* the front end qos_hw and vlan_hw share (qh_main.c): the options --gem-ids / --gem-max / --help, /dev/onu0 opened in process,
 * the omci-ng/1 envelope around t->collect's section, the document on stdout. Exit: 0 printed · 2 a usage error or no ONU
 * device (the document says no_device) · 3 the document did not fit in t->out / was not written */
struct qh_tool {
	const char *name;           /* "qos_hw": the tool, the section's member and the messages' prefix */
	const char *version;        /* the envelope's version */
	const char *what;           /* the usage's second line */
	const char *empty;          /* the section when /dev/onu0 cannot be opened */
	char *out;                  /* the document buffer */
	u32 out_cap;
	void (*collect)(struct qh_io *io, strbuf *sb, const struct qh_opts *o);
};
int qh_main(const struct qh_tool *t, int argc, char **argv);

/* The walk: appends the qos_hw SECTION ({"tconts":[…],…,"calls":N,"errors":[…],"cost_ms":N}) to sb. */
void qh_collect(struct qh_io *io, strbuf *sb, const struct qh_opts *o);

#endif
