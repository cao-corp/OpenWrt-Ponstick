/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal.h — OUR lib_cli-FREE re-implementation of the vendor `ocal` CLI (TASKS #589 step 7, port spec W793).
 *
 * ocal is the vendor GPON Optic Calibration CLI: architecturally lib_cli — a 77-verb command table plugged into
 * lib_cli's pipe SERVER (three FIFO pipes under /tmp/pipe/ocal_{0,1,2}_{cmd,ack,event,dump}). This re-implementation
 * drops lib_cli outright (#589 "Gain"): a faithful 3-pipe server (ocal_server.c, SPEC_PIPES §1), a cli_sscanf
 * re-implementation (ocal_sscanf.c, gate 6y specifiers), a cli_check_help-equivalent, and the 77 handlers
 * (ocal_cli.c). Each handler: help-check -> cli_sscanf parse (reject -> usage) -> ioctl(/dev/optic0) + math -> reply.
 *
 * Proven against the shipped uClibc `ocal` ELF by tools/vendor_exec_diff/cases/ocal.py: the vendor daemon and ours are
 * each driven over the ocal_0 FIFO per verb, and the /dev/optic0 ioctl stream (seq-stripped), the ack reply bytes
 * (float-aware), the daemon's stdout (the gated debug printer below, W843), the stub log, files written and the SIGTERM
 * exit are compared — also with each request failing in turn and on fixture-reached paths.
 *
 * Reference: port_scoping/a4_specs/W793_ocal_port_spec.md, W761 §9/§10, SPEC_PIPES §1. The shared calibration engine is
 * src/optic/optic_cal.c (goi config SETs, CSV tables, calc_sat, per-Kelvin tables) — reused for the table/cal verbs.
 */
#ifndef OCAL_H
#define OCAL_H

#include "base/base.h"
#include "str/str.h"
#include "slog/slog.h"
#include <stdio.h>
#include <stdarg.h>

/*@ ---- the reply model (DATA, W793: captured from the vendor daemon's ack bytes) --------------------------------
 * Every handler reply is:  "errorcode=%d " + ( "<field>=<val> " per output field ) + "\n".
 * A setter with no output field => "errorcode=0 \n". A getter => "errorcode=0 temperature=258 \n", etc.
 * The field name/type come from the verb's usage Output Parameter list. %f fields use ocf_f (ocal_cal.c). */
void oc_err(strbuf *out, int err);              /* "errorcode=%d " */
void oc_u(strbuf *out, const char *name, u32 v); /* "name=%u " */
void oc_d(strbuf *out, const char *name, s32 v); /* "name=%d " */
void oc_end(strbuf *out);                       /* "\n" */

/*@ the 12-byte exchange on /dev/optic0 (the vendor optic_iocmd @0x405c10). Returns x.error (the driver error code), or the
 * negative -errno if the ioctl() syscall itself failed (the vendor returns x.error = 0 there — §G, ocal iocmd syscall
 * failure). Either failure prints the vendor's ERR line "IOCTL 0x<req> FAILED: ret. <ioctl rc> error <x.error>". */
int oc_iocmd(int fd, u32 req, void *data, u32 len);

/*@ ---- the vendor's debug printer (W843, DATA: three MIPS16 functions @0x40abf8 / @0x40ac28 / @0x40ac5c, one per level;
 * each reads the level word (.data @0x42a70c, default 1), and when its test passes does printf("OCAL %s: ", name) with
 * name from {"MSG","WRN","ERR"} (.data @0x42a700) and then vprintf(fmt, ap) — both to STDOUT (PLT printf / vprintf).
 * The tests are UNSIGNED: MSG prints iff level == 0, WRN iff (unsigned)level < 2, ERR iff (unsigned)level < 3, so the
 * negative levels ocal_dbg_lvl_set accepts silence all three. ocal_dbg_lvl_set / _get (ocaldls / ocaldlg) are the knob. */
enum { OC_MSG = 0, OC_WRN = 1, OC_ERR = 2 };
/* helpers shared by ocal_cli.c / ocal_cal.c / ocal_table.c, each with the vendor's own error prints */ /*@ W843 */
int oc_cfg_get(const char *name, char *oname, u32 ocap, char *oval, u32 vcap);   /*@ @0x406d20 (goi_defaults) */
int oc_cfg_value_get(const char *name, const char *fmt, void *out);            /*@ @0x406d7c */
int oc_bert_enable(int fd);                                                    /*@ @0x405c40 */
int oc_bert_disable(int fd);                                                   /*@ @0x405c78 */
extern int oc_dbg_lvl;
u32 oc_fixuns(double x);   /* __fixunssfsi / __fixunsdfsi as stock2's libgcc_s (soft-fp): < 1 -> 0, >= 2^32 / NaN -> ~0 */
void oc_dbg(int lvl, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/*@ ---- the vendor's own goi_config reader (ocal_goi.c, W845): its key table, parser, loader and STDERR printer. ---- */
#define OG_NB 67
#define OG_DEFAULTS "/etc/config/goi_defaults"
#define OG_CONFIG   "/etc/config/goi_config"
struct og_ent { char *key, *val; struct og_ent *next; };
struct og_tab { struct og_ent *b[OG_NB]; };
void og_err(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /*@ ungated, to stderr (@0x42a710) */
void og_out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /*@ ungated, to stdout (@0x40acd4) */
int og_parse(const char *path, struct og_tab *t, bool ordered);             /*@ @0x40b028: 0 / -1 */
int og_load(struct og_tab *t, int flag);                                    /*@ @0x40b2a4 (flag 1: + defaults + age) */
const char *og_get(const struct og_tab *t, const char *key);                /*@ @0x40af08 */
void og_free(struct og_tab *t);                                             /*@ @0x40b144 */
char *og_load_get(const char *key);   /*@ @0x40f2c0: load (flag 1), "goi_config_load error %d", strdup'd value or 0 */
/*@ the goi engine @0x40d738's first phase (ocal_goi.c, W845): the sanitizer over goi_config with its prints and saves,
 * then the reload with goi_defaults (the moved keys, VAPD_enable); 0, or -2 when the reload fails. *calibrated and the
 * OCAL version (ver_n = the sscanf count) are what the second phase prints. */
int og_sanitize(bool *calibrated, int *ver_n, u32 ver[3]);
/* uClibc printf's "%.3f" (ocal_table.c): an exact tie rounds away from zero */
void oc_f3(char *b, u32 cap, double v);

/* ---- cli_sscanf (ocal_sscanf.c): lib_cli's non-standard sscanf. Specifiers %b (8) %h (16) %l/%ll
 * (32/64) size prefixes; %d/%i/%u base 0, %x base 16; %f float; %Ns / %s string; %N[array] arrays. Returns the
 * number of fields scanned (like lib_cli). ---- */ /*@ gate 6y */
int oc_sscanf(const char *buf, const char *fmt, ...);
/* true iff p_cmd begins with a help token ("-h","--help","/h","-?") standalone (lib_cli cmd_check_help). */
bool oc_is_help(const char *p_cmd);

/* ---- a verb: short form, long form, handler, usage string (printed on -h and on a parse reject). ---- */
typedef int (*oc_fn)(int fd, const char *args, strbuf *out);
struct oc_verb { const char *sh, *lo; oc_fn fn; const char *usage; };

/* help-check shared by every handler: if args is a help token, emit `usage` and return true (handler returns 0). */
bool oc_help(const char *args, const char *usage, strbuf *out);

/*@ calibration_status_set (ocal_cli.c): fail-closed mtd1 writer — the LITERAL key "goi_calibrated" and the numeric value only,
 * written in process through omng_env.h's write sequence (W1363; a spawn of /usr/sbin/fw_setenv until then). Exported so
 * src/ocal/test/css_env_test.c can run it for real on a file env (W523 envguard style: it never writes a credential key). */
int h_css(int fd, const char *a, strbuf *out);

/* ---- the %f verbs (ocal_cal.c: C double + libc %f + libm). Declared here, defined there. ocf_f appends one
 * "name=%f " field. The handlers below have the oc_fn signature and are wired into OC_VERBS. ---- */
void ocf_f(strbuf *out, const char *name, double v);
int h_racg(int fd, const char *a, strbuf *o);
int h_acg(int fd, const char *a, strbuf *o);
int h_alg(int fd, const char *a, strbuf *o);
int h_aisg(int fd, const char *a, strbuf *o);
int h_grg(int fd, const char *a, strbuf *o);
int h_lcg(int fd, const char *a, strbuf *o);
int h_clkg(int fd, const char *a, strbuf *o);
int h_cs(int fd, const char *a, strbuf *o);
int h_mof(int fd, const char *a, strbuf *o);
int h_mgf(int fd, const char *a, strbuf *o);
int h_tlg(int fd, const char *a, strbuf *o);
int h_cfrg(int fd, const char *a, strbuf *o);
int h_lcs(int fd, const char *a, strbuf *o);
int h_adg(int fd, const char *a, strbuf *o);
int h_abg(int fd, const char *a, strbuf *o);
int h_lg(int fd, const char *a, strbuf *o);
int h_ltg(int fd, const char *a, strbuf *o);
int h_mcg(int fd, const char *a, strbuf *o);
int h_trg(int fd, const char *a, strbuf *o);

/*@ ---- the CSV table engine (ocal_table.c): laserref / vapd / factor / temptrans table verbs (integer; lter/vter's
 * §G float fields go through ocf_f). ---- */
int h_lts(int fd, const char *a, strbuf *o);
int h_vts(int fd, const char *a, strbuf *o);
int h_lti(int fd, const char *a, strbuf *o);
int h_vti(int fd, const char *a, strbuf *o);
int h_ltei(int fd, const char *a, strbuf *o);
int h_ltew(int fd, const char *a, strbuf *o);
int h_vtew(int fd, const char *a, strbuf *o);
int h_lter(int fd, const char *a, strbuf *o);
int h_vter(int fd, const char *a, strbuf *o);
int h_lted(int fd, const char *a, strbuf *o);
int h_vted(int fd, const char *a, strbuf *o);
int h_ltr(int fd, const char *a, strbuf *o);
int h_vtr(int fd, const char *a, strbuf *o);
int h_ttr(int fd, const char *a, strbuf *o);
int h_ftr(int fd, const char *a, strbuf *o);
int h_ltw(int fd, const char *a, strbuf *o);
int h_vtw(int fd, const char *a, strbuf *o);
int h_ttw(int fd, const char *a, strbuf *o);
int h_ftw(int fd, const char *a, strbuf *o);

/* ---- the server (ocal_server.c): create /tmp/pipe + the 12 FIFOs, serve the three cmd pipes (one thread each),
 * dispatch each request line through oc_dispatch. Blocks (the vendor cli_dummy_if_start) until a client sends `quit`
 * (oc_server_quit: every pipe loop ends, then it returns 0); SIGTERM ends the process that hosts it. ---- */
int oc_server_run(int optic_fd, const char *name, int npipes);
void oc_server_quit(void);
/* the server as a module of omci_ngd (src/omci_ngd/ngd_mod.h): open /dev/optic0, serve. Returns 1 on a
 * failed open ("Can't open …" on its console), 0 after `quit` (the handle closed: where the vendor's process ended) */ /*@ W933 (TASKS #657 C6) */
int ocal_module_run(int ctl);
/* the console: C stdio, or the module's log lines in omci_ngd (slog_console_logs) */
void oc_vout(FILE *f, const char *fmt, va_list ap);
void oc_out(FILE *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* dispatch ONE request buffer (may hold several '\n'-separated command lines) to the ack string builder. */
void oc_dispatch(int fd, char *reqbuf, strbuf *out);

#endif
