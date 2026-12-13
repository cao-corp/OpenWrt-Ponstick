/* SPDX-License-Identifier: GPL-2.0-only */
/*@ cb_steps.c — the boot scripts, one function each, in W884 §4.2's order (TASKS #657 step B, W888).
 *
 * #CLONE-DELTA(native bring-up) (DEVIATIONS §G "native bring-up", D-1 … D-8): every function keeps its script's driver calls,
 * arguments (the shell's field split of each unquoted expansion — never a glob, D-1), order, U-Boot / UCI reads, children,
 * files, output lines and log lines, tags included ("[onu]", "[pin_cfg]", "[lan_link_mode]", "[lct.sh]", "[recover_goi]").
 * The script's lines are quoted above each block; a declared difference carries its letter at the site. Readers of the
 * boot-only options of src/common/gpon_keys.h (owner `boot`): this file. */
#include "cb.h"
#include "co_knobs.h"
#include "co_pure.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "../../common/omng_gpio.h"
#include "../../common/omng_board.h"   /*@ W1178: the board's goi_defaults values; W1434 ZA: where its calibration lives */
#include "co_goirec.h"                 /*@ W1434 ZA: the calibration record block (step R) */
#include "../../common/omng_mac.h"
#include "../../common/omng_cmdline.h"
#include "../../common/gpon_keys.h"   /* THE validator (gk_check) and the bring-up's defaults */ /*@ W1023 */
#ifndef CONFIG_ONU_SANDBOX
#include "../../optic/optic_cal.h"
#include "../../goi_decode/gd.h"
#include "slog/slog.h"
#endif
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#ifndef CONFIG_ONU_SANDBOX
#include <sys/ioctl.h>
#endif

#define V_CAP 1024
static struct cb_cmd g_c;

static int spawn(struct cb_argv *a, int timeout_ms, int out, int err)
{
	return co_run_io(a->v, timeout_ms, out, err);
}

/*@ ================================================================================================= A  the agent journal */
/*@ TASKS #669 (W947 §4.2): an agent experiment left open (/etc/omci-ng/agent/open.json: a crash, a power cut or a reboot nobody
 * announced) is resolved by `omng agent boot` before omcid and the drivers' set-up read the settings it changed: reverted — or
 * kept for the one boot it announced — and a journal of ANOTHER module (a configuration backup restored here) moved aside, never
 * applied. Nothing to do (no journal) costs one stat. */
#define CB_AGENT_DIR "/etc/omci-ng/agent"
int cb_step_agent(void)
{
	struct cb_argv a;
	if (!cb_exists(CB_AGENT_DIR "/open.json") && !cb_exists(CB_AGENT_DIR "/history.jsonl")) return 0;
	cb_argv_init(&a);
	cb_arg(&a, OMNG_PROGRAM_PATH);
	cb_arg(&a, "agent");
	cb_arg(&a, "boot");
	return spawn(&a, CB_T_TOOL, PROC_INHERIT, PROC_INHERIT) == 0 ? 0 : 1;
}

/* ================================================================================================= U  unaligned_action.sh */
/*@ boot() { echo "MIPS: set unaligned_action to 'SHOW'" > /dev/console
 *          echo $ACTION_SHOW > /sys/kernel/debug/mips/unaligned_action }
 * #CLONE-DELTA(native bring-up) D-3: at S11 (gpon_early) instead of S15 — the window S11-S15 shows unaligned accesses too */
int cb_step_unaligned(void)
{
	(void)cb_echo_to("/dev/console", "MIPS: set unaligned_action to 'SHOW'");
	if (cb_echo_to("/sys/kernel/debug/mips/unaligned_action", "2") != 0) cb_fail();
	return cb_step_rc();
}

/* ================================================================================================= E0 sfp_eeprom_early */
/*@ Carried from sfp_eeprom_early (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(user: D22 EEPROM right after the driver loads) — this step, from gpon_early (S11)
 * W1298 §8 B2: the set-up's OWNER is the monitor (omci_ngd's EEPROM module): it runs the same set-up at its start whenever the driver
 * says A2h was never loaded — this step disabled, or loading nothing. This step only does it sooner (the router reads the module
 * from the first seconds of the boot). */
/* [ -x sfp_i2c ] || return 0
 * config_load sfp_eeprom; config_get eeprom default eeprom 1
 * out=$(sfp_i2c -d yes -e $eeprom -P enable 2>&1); rc=$?
 * lvl=5; [ $rc -eq 0 ] || lvl=3
 * echo "<$lvl>sfp_eeprom_early: rc=$rc $(echo "$out" | tail -n 1)" > /dev/kmsg */
int cb_step_eeprom_early(void)
{
	static char out[16384], last[1024], line[1200];
	char ee[V_CAP];
	struct cb_argv a;
	if (!cb_exec_ok(CB_SFP_I2C)) return 0;
	cb_cfg("sfp_eeprom.default.eeprom", "1", ee, sizeof ee);
	cb_argv_init(&a);
	cb_arg(&a, CB_SFP_I2C);
	cb_arg(&a, "-d");
	cb_arg(&a, "yes");
	cb_arg(&a, "-e");
	cb_arg_split(&a, ee);
	cb_arg(&a, "-P");
	cb_arg(&a, "enable");
	int rc = co_run_capture_err(a.v, out, sizeof out, CB_T_SFP, CO_ERR_MERGE);   /* the shell's $? (128 + a signal) */
	cb_strip_nl(out);
	cb_last_line(out, last, sizeof last);
	snprintf(line, sizeof line, "<%d>sfp_eeprom_early: rc=%d %s", rc == 0 ? 5 : 3, rc, last);
	(void)cb_echo_to("/dev/kmsg", line);         /*@ cut, never dropped, when the last line is long (W898 N1) */
	if (rc != 0) cb_fail();
	return cb_step_rc();
}

/* ================================================================================================= M  the system's model */
/* `stick_id --write-model` — the detected model (board × the EEPROM driver's census × the maker's marks) into
 * /tmp/sysinfo/model, OpenWrt's own place (`ubus call system board`, LuCI's Status, the login banner, the issue drafts). After E0,
 * whose census it reads; the device tree's model is the image's family name and stays there when nothing is detected. A failure
 * is logged by the child and costs nothing else. */ /*@ W1291 */
int cb_step_model(void)
{
	struct cb_argv a;
	if (!cb_exec_ok(CB_STICK_ID)) return 0;
	cb_argv_init(&a);
	cb_arg(&a, CB_STICK_ID);
	cb_arg(&a, "--write-model");
	(void)spawn(&a, 60000, PROC_INHERIT, PROC_INHERIT);
	return 0;
}

/* ================================================================================================= R  recover_goi.sh */
/*@ Carried from recover_goi.sh (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(recover_goi tr epipe) — `tr … 2>/dev/null` in the pipeline below
 */
/*@ if [ -e /etc/fw_env.config ]; then if [ ! -e ${recover_stamp} ]; then
 *     logger -t "[recover_goi]" "Recovering goi_config from U-Boot."
 *     goi_config_recover && touch ${recover_stamp}
 * The pipeline runs as the script ran it (W884 §4.1: Step 2 moves it onto co_goi's parser). */
#define GOI_STAMP_PATH "/etc/optic/.goi_recovered"

static int touch_stamp(void)
{
	int fd = open(GOI_STAMP_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0666);     /* touch */
	if (fd < 0) {
		dprintf(2, "touch: %s: %s\n", GOI_STAMP_PATH, strerror(errno));
		return 1;
	}
	close(fd);
	return 0;
}

/*@ W1434 ZA: a board whose row names a calibration RECORD (omng_board.h cal_*; T&W's SECTION_EGIS) — no U-Boot variable holds
 * its calibration (W1305 §2.3). The record is read (read-only), checked and unpacked in process (co_goirec.h: the record's
 * CRC, the file store's, gunzip, tar, goi_config in the `uci export` form, the one-row APD table when the archive has none)
 * and the same five files the env path's `tar zxf -C /` writes are written, then the stamp: a reset of the settings area
 * (firstboot, a keep-settings upgrade — neither carries the stamp) rebuilds them by itself. A record that yields no
 * calibration writes NOTHING (the files the image ships stay; no stamp, so the next boot reads the record again) and says
 * why in one line. */
static u8 g_rec[CO_GOIREC_REC_MAX];
static struct co_goirec g_gr;
static int recover_record(const struct omng_board_row *b)
{
	char dev[32], wb[256];
	strbuf why;
	sb_init(&why, wb, sizeof wb);
	co_logt("[recover_goi]", "Recovering goi_config from %s.", b->cal_part);
	long n = omng_board_cal_read(b, g_rec, sizeof g_rec, dev, sizeof dev);
	int r = CO_GOIREC_E_SIZE;
	if (n == -ENOENT) sb_puts(&why, "is not on this flash (no partition of that name)");
	else if (n == -EMSGSIZE) sb_printf(&why, "(%s) is not %u bytes", dev, b->cal_size);
	else if (n < 0) sb_printf(&why, "(%s) cannot be read: %s", dev, strerror((int)-n));
	else {
		struct co_goirec_fmt f = { b->cal_size, b->cal_store, b->cal_file, b->cal_dir };
		r = co_goirec_extract(&g_gr, g_rec, (u32)n, &f, &why);
	}
	if (r != CO_GOIREC_OK) {
		co_logt_err("[recover_goi]", "No laser calibration read: the calibration record %s %s. Nothing was written.",
			    b->cal_part, sb_str(&why));
		return 1;
	}
	for (u32 i = 0; i < CO_GOIREC_NFILES; i++) {
		char path[96];
		snprintf(path, sizeof path, "/%s", g_gr.f[i].path);
		int w = io_replace_file(path, g_gr.f[i].data, g_gr.f[i].size, (int)g_gr.f[i].mode);
		if (w) {
			co_logt_err("[recover_goi]", "The laser calibration from %s could not be written to %s: %s.", b->cal_part, path,
				    strerror(-w));
			return 1;
		}
	}
	if (touch_stamp()) return 1;
	co_logt("[recover_goi]", "Laser calibration read from %s%s.", b->cal_part,
		g_gr.vapd_built ? " (its APD table built from Tref and VAPD_bd_ref)" : "");
	return 0;
}

int cb_step_recover_goi(void)
{
	if (cb_exists(GOI_STAMP_PATH)) return 0;        /* both paths: extracted once (the env path's test, below, kept as it was) */
	const struct omng_board_row *b = co_board();
	if (b->cal_part) return recover_record(b);
	static const char pipeline[] =
		"goi_config=`fw_printenv goi_config 2>&-` || exit 1\n"
		"echo ${goi_config} | sed \"s/^goi_config=//\" | tr '@' '\\n' 2>/dev/null | uudecode -o /tmp/goi.tar.gz && "
		"tar zxf /tmp/goi.tar.gz -C / && rm -f /tmp/goi.tar.gz\n";
	struct cb_argv a;
	if (!cb_exists("/etc/fw_env.config") || cb_exists(GOI_STAMP_PATH)) return 0;
	co_logt("[recover_goi]", "Recovering goi_config from U-Boot.");
	cb_argv_init(&a);
	cb_arg(&a, "/bin/sh");
	cb_arg(&a, "-c");
	cb_arg(&a, pipeline);
	if (spawn(&a, CB_T_TOOL, PROC_INHERIT, PROC_INHERIT) != 0) return 1;
	return touch_stamp();
}

/*@ #CLONE-DELTA(native bring-up) D-18 (TASKS #672, W975): step M — `omci_assist memory boot`, the per-OLT memory — went with
 * the assistant's memory; the reference's S22omci_memory / step M has no counterpart (DEVIATIONS §G "The native bring-up") */

/* ================================================================================================= I  config_onu (start) */
/* start_service() { config_onu init } */
int cb_step_init(void)
{
	return co_cmd_init() ? 1 : 0;                   /* `config_onu init`'s exit code: 1 = the identity was refused */
}

/* ================================================================================================= O  optic.sh */
/*@ Carried from optic.sh (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(boot cost, W534 2026-09-26, TASKS #469) — no `optic` CLI process: config_apply in process
 *   #CLONE-DELTA(goi P0/P1 section, TASKS #544, W645 2026-10-03) — goi_normalise's plan IN PROCESS (goi_norm below,
 *   #  W908 #658 F-B): its overlay handed to config_apply as the goi_defaults text; until W908 `omng goi_normalise --bind` /
 *   #  `--unbind` children bind-mounted a /tmp copy over /etc/config/goi_defaults around it (cb_step_optic)
 *   #(#CLONE-DELTA(debugfs per chip) left with gpio_has_pu: the easy98000 OMU probe is not ported, D-4)
 */
#ifndef CONFIG_ONU_SANDBOX
/* `optic config_apply`'s two streams (the optic applet's cal_err / cal_out): stderr goes where the script's went (procd); stdout
 * is the script's $result — kept, and echoed only by optic()'s failure rule */
static char g_cal[16384];
static size_t g_cal_n;
static void cal_err(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vdprintf(2, fmt, ap);
	va_end(ap);
}
static void cal_out(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (g_cal_n + 1 < sizeof g_cal) {
		int n = vsnprintf(g_cal + g_cal_n, sizeof g_cal - g_cal_n, fmt, ap);
		if (n > 0) g_cal_n = MIN(g_cal_n + (size_t)n, sizeof g_cal - 1);
	}
	va_end(ap);
}
#endif

#ifndef CONFIG_ONU_SANDBOX
/*@ W908 (#658 F-B; designed in W884 §4.8 Step 2): the goi P0/P1 normaliser IN PROCESS — goi_decode's gd_norm (gd.h, TASKS
 * #544, W645) on /etc/config/goi_config + /etc/config/goi_defaults; when it ADDS, its overlay (goi_defaults byte for byte +
 * one `config goi 'transmit_power'` block of the calibration's own values) is the goi_defaults text config_apply reads
 * (optic_cal_lines.def_text). Until W908 two `omng goi_normalise` children wrote that overlay to /tmp/.goi_normalise and
 * bind-mounted it over /etc/config/goi_defaults around config_apply (`--bind` / `--unbind`, and an unbind on a crashed or
 * stopped step): the mount, the copy and the two recovery paths are gone. Nothing is written: goi_config, goi_defaults and the
 * U-Boot env stay as they are. ONE syslog line (tag goi_normalise, as the applet's) names the keys, never a value; a file it
 * cannot read, or a plan it refuses, leaves config_apply on the files as they are (a refusal is never a boot failure).
 * Returns the overlay's length, 0 = read the file. */
static char g_norm_cfg[32 * 1024], g_norm_def[32 * 1024], g_norm_ovl[32 * 1024 + 4096], g_norm_brd[32 * 1024 + 2048];
static struct gd_norm g_norm;

static void norm_log(const char *prio, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void norm_log(const char *prio, const char *fmt, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	(void)slog_logger("goi_normalise", prio, b);
}

/* *def / *dlen = the goi_defaults text config_apply reads when nothing is added — the file plus the board's own values
 * (omng_board_goi_text: the G-010S-A's; none on every other board, *def NULL = read the file), and the normaliser's plan runs
 * on THAT text, so its transmit_power block lands after the board's and a calibration's own power targets still win */ /*@ W1178 */
static u32 goi_norm(const struct omng_board_row *board, const char **def, u32 *dlen)
{
	char kb[256];
	strbuf ks;
	u32 olen = 0;
	*def = NULL;
	*dlen = 0;
	long nc = io_read_file("/etc/config/goi_config", g_norm_cfg, sizeof g_norm_cfg);
	long nd = io_read_file("/etc/config/goi_defaults", g_norm_def, sizeof g_norm_def);
	u32 bl = nd >= 0 ? omng_board_goi_text(board, g_norm_def, (u32)nd, g_norm_brd, sizeof g_norm_brd) : 0;
	if (bl) { *def = g_norm_brd; *dlen = bl; }
	if (nc == -ENOENT) return 0;                    /* nothing to add: no calibration file */
	if (nc < 0 || nd < 0) {
		norm_log("daemon.err", "refused: cannot read %s: %s", nc < 0 ? "/etc/config/goi_config" : "/etc/config/goi_defaults",
			 strerror((int)-(nc < 0 ? nc : nd)));
		return 0;
	}
	gd_norm(g_norm_cfg, (u32)nc, bl ? g_norm_brd : g_norm_def, bl ? bl : (u32)nd, &g_norm, g_norm_ovl, sizeof g_norm_ovl, &olen);
	if (g_norm.verdict == GD_NORM_REFUSED) {
		norm_log("daemon.warning", "refused: %s%s%s; nothing changed, config_apply reads the files as they are", g_norm.why,
			 g_norm.why_key[0] ? " " : "", g_norm.why_key);
		return 0;
	}
	if (g_norm.verdict != GD_NORM_ADD) return 0;
	sb_init(&ks, kb, sizeof kb);
	for (u32 i = 0; i < g_norm.n; i++) {
		sb_putc(&ks, i ? ',' : ' ');
		sb_puts(&ks, g_norm.key[i]);
	}
	norm_log("daemon.notice", "added%s for config_apply (goi_config unchanged)", kb);
	return olen;
}
#endif

static void config_apply(void)
{
#ifdef CONFIG_ONU_SANDBOX
	cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);           /* the box's `optic config_apply` (vendor_init_equiv's stub) */
	cb_word(&g_c, "config_apply");
	(void)cb_optic(&g_c);
#else
	int fd = co_optic_fd();
	if (fd < 0) {                                   /* what the optic program says, and $result stays "" */
		dprintf(2, "optic: cannot open /dev/optic0: %s (is the GPON driver loaded?)\n", strerror(-fd));
		cb_fail();
		return;
	}
	struct optic_cal_lines l = { cal_err, cal_out, false, { 0, 0, 0 }, true, NULL, 0, co_board() };
	const char *bdef;
	u32 blen;
	u32 olen = goi_norm(l.board, &bdef, &blen);
	if (olen) {
		l.def_text = g_norm_ovl;
		l.def_len = olen;
	} else if (bdef) {                              /* the board's values, nothing normalised */ /*@ W1178 */
		l.def_text = bdef;
		l.def_len = blen;
	}
	g_cal_n = 0;
	g_cal[0] = 0;
	if (optic_cal_apply_ex(fd, &l) != 0) cb_fail();  /* optic's exit code (the script ignored it; the step reports it) */
	cb_strip_nl(g_cal);
	if (cb_optic_failed(g_cal)) cb_out("optic config_apply failed: %s\n", g_cal);
#endif
}

/*@ while true; do [ -e /dev/optic0 ] && break; done      (D-2: bounded — cb_main.c skips this step on a time-out)
 * case $(falcon_board_name) in easy98000) <goi_config OpticMode / the OMU probe> ;; *) OpticMode=BOSA ;; esac
 * optic optic_mode_set 2                                  (BOSA)
 * /usr/sbin/omng goi_normalise --bind; optic config_apply; /usr/sbin/omng goi_normalise --unbind
 *                                                         (W908: the normaliser in process — goi_norm, config_apply above) */
int cb_step_optic(void)
{
	const char *b = cb_board();
	if (str_eq(b, "easy98000"))                     /*@ #CLONE-DELTA(native bring-up) D-4: one device, the BOSA arm */
		co_logt_err("[config_onu]", "board %s: the OMU module probe is not part of this image; BOSA mode is set as on "
			    "the SFP module", b);
	cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
	cb_word(&g_c, "optic_mode_set");
	cb_word(&g_c, "2");
	(void)cb_optic(&g_c);
	config_apply();
	return cb_step_rc();
}

/* ================================================================================================= N  onu.sh */
/*@ Carried from onu.sh (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(bench diagnostic, 2026-07) — the no_gpei bootarg arm (cb_step_onu)
 *   #CLONE-DELTA(boot cost, W534) — the driver words through config_onu's own CLI, no `onu` process
 *   #CLONE-DELTA(dead dying-gasp options, TASKS #620) — no gpon.gtc.nDyingGasp* read; the env write stays (D-6)
 */
/*@ ploam_config: for i in `seq 5`; do nSerial=$(sfp_i2c -g 2>&-); falcon_cut_f2 nSerial "$nSerial"
 *               [ -n "$nSerial" ] && break; done
 *   [ -z "$nSerial" ] && nSerial=<env nSerial, cut_f2> ; [ -z ] && nSerial=SPTC<ethaddr octets 3-6>
 *   onu ploam_init; logger -t "[onu]" "Using ploam serial number: $nSerial"; onu gtcsns $nSerial
 * #CLONE-DELTA(one identity store) W922 (TASKS #657 D2, DEVIATIONS §G "one store per identity value"): a CONFIGURED
 * gpon.onu.nSerial the driver can take is registered as configured (co_sn_config: the text `-g` prints for the A2 bytes
 * `config_onu init` stores from it) — onu.sh took the stored EEPROM's copy, so a failed EEPROM write or a stored image someone
 * else wrote registered another serial than the one LuCI shows; and with one, `-g` is not run at all (step 2: it only prints,
 * the env anchor is config_onu's). Without one (blank, or not a serial the driver can take): the env anchor nSerial when the
 * driver can take it (config_onu's; `init` has read it into a blank configuration already, so this is the case of a commit that
 * failed), else the stored EEPROM's serial (`-g`: the factory data), else the env's value as it is (onu.sh's fallback, kept),
 * else SPTC + MAC. (onu.sh asked -g first: its env was -g's own mirror of the same image, so the order did not matter until
 * W922.) */
static void ploam_config(void)
{
	static char raw[1024], sn[512], cfg[CO_V], cmdline[4096], eth[512];
	char want[CO_SN_TEXT_LEN];
	u8 w[8];
	struct cb_argv a;
	sn[0] = 0;
	if (co_uci_get("gpon.onu.nSerial", cfg, sizeof cfg) != 0) cfg[0] = 0;
	if (co_sn_config(cfg, want) == CO_ID_SET) strlcpy(sn, want, sizeof sn);   /* the configuration */ /*@ W922 */
	explicit_bzero(cfg, sizeof cfg);
	if (!sn[0]) {
		cb_env_f2("nSerial", sn, sizeof sn);       /*@ the env anchor (config_onu's, W922), only one the driver can take */
		if (co_sn_boot_wire(sn, w)) sn[0] = 0;
	}
	/*@ W898 F1: run as onu.sh ran it, whatever config_onu's own MTD rule says — `-g` PRINTS the serial of the stored A2 image
	 * (since W922 it writes nothing at all). Skipping it registered another serial (env nSerial / SPTC) on such a stick. */
	for (int i = 0; i < 5 && !sn[0]; i++) {
		cb_argv_init(&a);
		cb_arg(&a, CB_SFP_I2C);
		cb_arg(&a, "-g");
		(void)co_run_capture_err(a.v, raw, sizeof raw, CB_T_SFP, PROC_NULL);     /* "" when it printed nothing / failed */
		cb_strip_nl(raw);
		cb_cut_f2(raw, sn, sizeof sn);
	}
	if (!sn[0]) cb_env_f2("nSerial", sn, sizeof sn);   /* onu.sh's fallback: the env's value, whatever it is */
	if (!sn[0]) {
		if (cb_read("/proc/cmdline", cmdline, sizeof cmdline) < 0) cmdline[0] = 0;
		(void)omng_cmdline_get(cmdline, "ethaddr", eth, sizeof eth);
		cb_serial_from_ethaddr(eth, sn, sizeof sn);
	}
	(void)cb_onu_lit("ploam_init", CB_ONU_LOG);
	co_logt("[onu]", "Using ploam serial number: %s", sn);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "gtcsns");
	cb_split(&g_c, sn);
	(void)cb_onu(&g_c, CB_ONU_LOG);
}

/*@ W1023 (W1020 O3): a driver argument of the bring-up — the configured value through THE validator (src/common/gpon_keys.c
 * gk_check, the option registry's format). An empty value (absent option) or a refused one is replaced by the registry's
 * default for the bring-up (gpon_keys.h def, gk_def_value: the shipped configuration's value, keys_test.c D); a refusal is NAMED —
 * one daemon.err line (option, value, rule, the value used) and the boot's record (boot.json refused[]). Why: each of these
 * verbs fails AS A WHOLE on one bad word — 7.5.1's gtc_cfg_set refuses a rogue repeat count outside 1..3 with -5 before it
 * stores anything (DATA: its check at +0x10..0x38, our drv_onu_gtc.c #FAITHFUL D61) and the CLI scan needs every word — so
 * one out-of-range timer cost the PLOAM password and every other value of `onu gtccs`, and only `onu gtccs failed:
 * errorcode=-5` said so. Replaces the stock2 rule (each option handed over as configured; onu.sh's) — a fix, not a copy:
 * #CLONE-DELTA(native bring-up) D-21 (DEVIATIONS §G "The native bring-up"; vie_native.py D-21 declares it in the boot proofs). */
static void cb_opt(const char *key, char *out, size_t cap)
{
	char why[256];
	char dv[64];
	const char *def = gk_def_value(gk_row(key), dv, sizeof dv) ? dv : NULL;
	cb_cfg(key, NULL, out, cap);
	if (!out[0]) {
		if (def) strlcpy(out, def, cap);
		return;
	}
	if (gk_check(key, out, NULL, NULL, why, sizeof why) != GK_REFUSED || !def)
		return;
	co_logt_err("[config_onu]", "%s; this start-up uses %s instead, so the driver still gets every other value. Correct or "
		    "remove the option.", why, def);
	cb_refused(key, out, def, why);
	strlcpy(out, def, cap);
}

/*@ gtc_config: config_get of gtc.*, ploam.*; nPassword=<env nPassword, cut_f2>, else ploam.nPassword
 *   #CLONE-DELTA(one identity store) W922 step 4: else the vendor default CO_PW_VENDOR_DEFAULT_WORDS (co_pure.h) — the option
 *   ploam.nPassword is retired (its value moved by files/gpon_config_migrate); stock2's file shipped exactly that default
 *   #CLONE-DELTA(one identity store) W922 (TASKS #657 D2 step 1): a CONFIGURED gpon.onu.ploam_password the driver can take
 *   (co_pw_config: its 10 bytes as the ten "0x%02x" words `-g` mirrors) comes first — onu.sh read only the env copy, so a
 *   failed EEPROM / env write handed the driver another password than the configured one
 *   onu gtccs 3600000 5 9 10 $nRogue… $nT01 $nT02 $(falcon_ploam_emergency_stop_state_get) $nPassword
 *   onu gtci $bDlosEnable $bDlosInversion $nDlosWindowSize $nDlosTriggerThreshold $nLaserGap $nLaserOffset $nLaserEnEndExt
 *            $nLaserEnStartExt
 *   fw_setenv nDyingGaspEnable 0
 *   onu psmcs $ePower 0 0 0 0 0 0 0 0 0
 * #CLONE-DELTA(7.5.1 option names) W927 (TASKS #657 D3): onu.sh's options (stock2's names, quoted above as its shell variables)
 * are read under the names of the 7.5.1 parameters they become — gtc_cfg_set's rogue_msg_* / ploam_timeout_1/2, gtc_init's
 * dlos_* / laser_*, psm_cfg_set's mode (psm_mode); a kept configuration is renamed by files/gpon_config_migrate (THE table) */
static void gtc_config(void)
{
	static const char *const GTC[8] = { "gpon.gtc.dlos_enable", "gpon.gtc.dlos_inversion", "gpon.gtc.dlos_window_size",
		"gpon.gtc.dlos_trigger_threshold", "gpon.gtc.laser_gap", "gpon.gtc.laser_offset", "gpon.gtc.laser_en_end_ext",
		"gpon.gtc.laser_en_start_ext" };
	static const char *const PLOAM[7] = { "gpon.ploam.rogue_msg_id_upstream_reset", "gpon.ploam.rogue_msg_repeat_upstream_reset",
		"gpon.ploam.rogue_msg_id_device_reset", "gpon.ploam.rogue_msg_repeat_device_reset", "gpon.ploam.rogue_msg_enable",
		"gpon.ploam.ploam_timeout_1", "gpon.ploam.ploam_timeout_2" };
	static char gv[8][V_CAP], pv[7][V_CAP], psm_mode[V_CAP], pw_env[V_CAP], pw_uci[V_CAP], pw_raw[V_CAP], pw_fmt[64];
	static char pw_cfg[CO_PW_WORDS_LEN];
	u8 pwb[CO_PLOAM_LEN];
	const char *g[8], *p[7];
	for (int i = 0; i < 8; i++) {
		cb_opt(GTC[i], gv[i], sizeof gv[i]);
		g[i] = gv[i];
	}
	cb_opt("gpon.gtc.psm_mode", psm_mode, sizeof psm_mode);
	/* the configured password first (raw: a space at either end is a character of it) */ /*@ W922 */
	if (co_uci_get_raw("gpon.onu.ploam_password", pw_raw, sizeof pw_raw) != 0) pw_raw[0] = 0;
	if (co_uci_get("gpon.onu.ploam_password_fmt", pw_fmt, sizeof pw_fmt) != 0) pw_fmt[0] = 0;
	bool cfg_set = co_pw_config(pw_fmt, pw_raw, pw_cfg, sizeof pw_cfg, pwb) == CO_ID_SET;
	explicit_bzero(pw_raw, sizeof pw_raw);
	explicit_bzero(pwb, sizeof pwb);
	pw_env[0] = pw_uci[0] = 0;
	if (!cfg_set) cb_env_f2("nPassword", pw_env, sizeof pw_env);
	if (!cfg_set && !pw_env[0]) strlcpy(pw_uci, CO_PW_VENDOR_DEFAULT_WORDS, sizeof pw_uci);   /*@ W922 step 4 */
	for (int i = 0; i < 7; i++) {
		cb_opt(PLOAM[i], pv[i], sizeof pv[i]);   /* one bad value never costs the password or the others */ /*@ W1023 */
		p[i] = pv[i];
	}
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_gtccs(&g_c, p, co_estop_boot(), cfg_set ? pw_cfg : cb_password_pick(pw_env, pw_uci));
	/*@ #CLONE-DELTA(native bring-up) D-9 (W898 N3; a fix, not copied): onu.sh logged `onu gtccs … <the ten PLOAM password
	 * words> failed: …` to syslog AND the console; the line names the verb and the reply only, and every buffer that held the
	 * words is zeroed */
	(void)cb_onu(&g_c, CB_ONU_LOG | CB_ONU_SECRET);
	explicit_bzero(&g_c, sizeof g_c);
	cb_wipe_reply();
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_gtci(&g_c, g);
	(void)cb_onu(&g_c, CB_ONU_LOG);
	/*@ #CLONE-DELTA(native bring-up) D-6: uboot-tools' fw_setenv wrote when the value changed OR the two env copies differed (a
	 * resync); co_env_set_sync keeps that rule (co_env_set alone would skip the resync), behind config_onu's env guards */
	static const char *const n[1] = { "nDyingGaspEnable" }, *const v[1] = { "0" };
	(void)co_env_set_sync(n, v, 1);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_psmcs(&g_c, psm_mode);
	(void)cb_onu(&g_c, CB_ONU_LOG);
	explicit_bzero(pw_env, sizeof pw_env);
	explicit_bzero(pw_uci, sizeof pw_uci);
	explicit_bzero(pw_cfg, sizeof pw_cfg);
}

/*@ nmea_config: config_load nmea; config_get nmea_format "message" nmea_format; config_get time_offset "message" time_offset
 *   onu gpe_tod_nmea_cfg_set $nmea_format $time_offset
 * #CLONE-DELTA(7.5.1 option names) W927: nmea.message.format — gpe_tod_nmea_cfg_set's own parameter name (stock2: nmea_format) */
static void nmea_config(void)
{
	char f[V_CAP], o[V_CAP];
	cb_opt("nmea.message.format", f, sizeof f);
	cb_opt("nmea.message.time_offset", o, sizeof o);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "gpe_tod_nmea_cfg_set");
	cb_split(&g_c, f);
	cb_split(&g_c, o);
	(void)cb_onu(&g_c, CB_ONU_LOG);
}

/*@ start(): config_load gpon; config_get bUNI_PortEnable0..3 "ethernet"; config_get nPeNumber "gpe"; ploam_config; gtc_config
 *   [ -f /lib/firmware/phy11g.bin -o -f …/a1x/phy11g.bin -o -f …/a2x/phy11g.bin ] && onu langfd "phy11g.bin"
 *   cat /proc/driver/onu/sys
 *   grep -qw no_gpei /proc/cmdline -> echo "[onu.sh] no_gpei …"; nmea_config; return
 *   [ -f /lib/firmware/hgu/falcon_gpe_fw1.bin ] && fw="falcon_gpe_fw1.bin"
 *   onu gpei $fw 1 1 1 $U0..$U3 $U0..$U3 1 1 0 $nPeNumber 0 0 $(falcon_olt_type_get)
 *   nmea_config
 *   onu gpe_shared_buffer_cfg_set 1024 8800 8800 8800 8800 (/etc/config/.fttdp) | 1024 12288 12288 12288 12288
 *   config_onu knobs; config_onu ignore
 * #CLONE-DELTA(7.5.1 option names) W927: gpon.ethernet.uni_port_enable0..3 (each feeds gpe_init's ictrll[i] AND octrll[i]) and
 * gpon.gpe.num_pe (gpe_init's own name) — stock2: bUNI_PortEnable0..3, nPeNumber */
int cb_step_onu(void)
{
	static const char *const UNI[4] = { "gpon.ethernet.uni_port_enable0", "gpon.ethernet.uni_port_enable1",
		"gpon.ethernet.uni_port_enable2", "gpon.ethernet.uni_port_enable3" };
	static char uv[4][V_CAP], pe[V_CAP], sys[16384], cmdline[4096], olt_file[64], olt_env[V_CAP], olt_uci[V_CAP], olt[V_CAP];
	const char *u[4];
	for (int i = 0; i < 4; i++) {
		cb_opt(UNI[i], uv[i], sizeof uv[i]);
		u[i] = uv[i];
	}
	cb_opt("gpon.gpe.num_pe", pe, sizeof pe);
	ploam_config();
	gtc_config();
	if (cb_is_reg("/lib/firmware/phy11g.bin") || cb_is_reg("/lib/firmware/a1x/phy11g.bin") ||
	    cb_is_reg("/lib/firmware/a2x/phy11g.bin"))
		(void)cb_onu_lit("langfd phy11g.bin", CB_ONU_LOG);
	/*@ #CLONE-DELTA(native bring-up) D-5: `cat` is a read and a write of the same bytes to stdout (procd's log) */
	long n = io_read_file("/proc/driver/onu/sys", sys, sizeof sys);
	if (n < 0) dprintf(2, "cat: can't open '/proc/driver/onu/sys': %s\n", strerror((int)-n));
	else if (n > 0) io_write_all(1, sys, (size_t)n);
	if (cb_read("/proc/cmdline", cmdline, sizeof cmdline) < 0) cmdline[0] = 0;
	if (cb_grep_w(cmdline, "no_gpei")) {
		cb_out("[onu.sh] no_gpei bootarg set: SKIPPING gpei/onules (survivable SGMII diagnostic)\n");
		nmea_config();
		return cb_step_rc();
	}
	const char *fw = cb_is_reg("/lib/firmware/hgu/falcon_gpe_fw1.bin") ? "falcon_gpe_fw1.bin" : "falcon_gpe_fw.bin";
	bool f = cb_read("/etc/omci-ng/olt_type", olt_file, sizeof olt_file) >= 0;
	cb_env_f2("olt_type", olt_env, sizeof olt_env);
	olt_uci[0] = 0;
	if (!olt_env[0]) cb_cfg("gpon.default.olt_type", NULL, olt_uci, sizeof olt_uci);
	cb_olt_type(f ? olt_file : NULL, olt_env, olt_uci, olt, sizeof olt);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_gpei(&g_c, fw, u, pe, olt);
	(void)cb_onu(&g_c, CB_ONU_LOG);
	nmea_config();
	if (cb_is_reg("/etc/config/.fttdp")) (void)cb_onu_lit("gpe_shared_buffer_cfg_set 1024 8800 8800 8800 8800", CB_ONU_LOG);
	else (void)cb_onu_lit("gpe_shared_buffer_cfg_set 1024 12288 12288 12288 12288", CB_ONU_LOG);
	co_knobs_onu_boot();                            /* `config_onu knobs` */
	co_knob_ignore_rx_loss();                       /* `config_onu ignore` */
	return cb_step_rc();
}

/*@ (W1291: step E1 — sfp_eeprom.sh boot()'s second `sfp_i2c -d yes` / `-e` / `-P enable`, each its own process — is deleted. The
 * EEPROM is set up ONCE per boot, by E0 (or, when E0 loaded nothing, by the monitor at its start), from mod_sfp_i2c's census; a second `-d yes` only reloaded what E0
 * had loaded, and its separate `-P enable` judged "is it loaded?" from bytes — on a chip board with an all-zero stored A2h it
 * refused (Tersine's G-010S-A, W1291 §3). The identity fields config_onu writes after E0 go to the live EEPROM with `sfp_i2c -s`
 * itself.) */

/* ================================================================================================= P  pin_cfg.sh */
/* start() { config_onu pins tx los } */
int cb_step_pins(void)
{
	co_pins(CO_PINS_TX | CO_PINS_LOS, "[pin_cfg]");
	return 0;
}

/* ================================================================================================= L  lan.sh */
/*@ Carried from lan.sh (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(gpio base) — export_mdio_pin: the SoC pin through omng_gpio_num
 *   #CLONE-DELTA(native bring-up) D-34 — LAN port 0's lanpcs with sgmii_mode auto is THE host lane (cb_lanpcs_host)
 */
/* lan_export_mdio_pins: . gpio_setup.sh; gpio_num 7 && echo $gpio_n > /sys/class/gpio/export; (8 the same) */
static void export_mdio_pin(u32 pin)
{
	char t[16];
	long g = omng_gpio_num(pin);
	if (g < 0) return;                              /* no bank holds it: gpio_num returns 1, nothing written */
	snprintf(t, sizeof t, "%ld", g);
	(void)cb_echo_to("/sys/class/gpio/export", t);
}

/* synce_config: nGPIO_ExtPLL_LD=-1 nGPIO_ExtPLL_CF=-1; [ -f /etc/config/synce ] &&
 *   config_load synce_pins; config_foreach load_synce_pins pin   (per `pin` section: eval "${name}=$pin"; the restriction
 *                                                                 list is never set in lan.sh, so no section is skipped)
 *   onu lan_synce_pin_cfg_set $nGPIO_ExtPLL_LD $nGPIO_ExtPLL_CF
 *   config_load synce; config_get nSyncE_Mode ethernet nSyncE_Mode 255; config_get bSyncE_SGMII_Squelch ethernet …
 *   onu lan_synce_cfg_set $nSyncE_Mode $bSyncE_SGMII_Squelch
 * D-1: the eval of a section's name is not run — only the two names the next line reads take the section's pin */
static void synce_config(void)
{
	static char ld[V_CAP], cf[V_CAP], t[64], name[V_CAP], pin[V_CAP], mode[V_CAP], sq[V_CAP];
	char key[64];
	if (!cb_is_reg("/etc/config/synce")) return;
	strlcpy(ld, "-1", sizeof ld);
	strlcpy(cf, "-1", sizeof cf);
	for (u32 i = 0; i < 64; i++) {
		snprintf(key, sizeof key, "synce_pins.@pin[%u]", i);
		if (co_uci_get(key, t, sizeof t) != 0) break;
		snprintf(key, sizeof key, "synce_pins.@pin[%u].name", i);
		cb_cfg(key, NULL, name, sizeof name);
		snprintf(key, sizeof key, "synce_pins.@pin[%u].pin", i);
		cb_cfg(key, NULL, pin, sizeof pin);
		if (str_eq(name, "nGPIO_ExtPLL_LD")) strlcpy(ld, pin, sizeof ld);
		else if (str_eq(name, "nGPIO_ExtPLL_CF")) strlcpy(cf, pin, sizeof cf);
	}
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "lan_synce_pin_cfg_set");
	cb_split(&g_c, ld);
	cb_split(&g_c, cf);
	(void)cb_onu(&g_c, CB_ONU_LAN);
	/*@ #CLONE-DELTA(7.5.1 option names) W927: lan_synce_cfg_set's own names (stock2: nSyncE_Mode, bSyncE_SGMII_Squelch); the
	 * synce_pins pin NAMES above are values of `option name`, not options — unchanged */
	cb_cfg("synce.ethernet.synce_mode", "255", mode, sizeof mode);
	cb_cfg("synce.ethernet.sgmii_squelch_enable", NULL, sq, sizeof sq);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "lan_synce_cfg_set");
	cb_split(&g_c, mode);
	cb_split(&g_c, sq);
	(void)cb_onu(&g_c, CB_ONU_LAN);
}

/*@ boot(): get_gpon_lan_ports (the SFP|easy98035* arm: lanpe=1; decode_sgmii_mode 0; lan_export_mdio_pins; then the .hgu arm:
 *   gpon_lan_fixed_rgmii 2 3), onu lani, synce_config, onu lancs $gphy_fw_mode $mdio_speed 0 1 (2 2), the netdev configs (none
 *   on this arm), onu lannoi, lanpe="0", start(): gpon_lan_port_set 0..3 (a port without a mux: nothing), gpon_mac_loop_enable
 *   $loop_ports, onu lan_pause_mac_cfg_set 0 0xAC 0x9A 0x96 0x00 0x01 0x00, enable_gpon_lan_ports (SFP: onu lanpe 0; .hgu:
 *   onu lanpe 0, onu lanpe 1)
 * #CLONE-DELTA(native bring-up) D-34 (TASKS #868, W1441 LP): port 0's lanpcs under sgmii_mode auto programs THE host lane
 * (cb_lanpcs_host, src/common/omng_host_lane.h) — the lane omcid's ME 11 update programs on that port — so the `lanpe 0` below
 * brings up the lane the module keeps, and omcid's CFG_SET at its start equals the stored record (mod_onu skips it: no second
 * set-up, which DISABLES the port before it re-enables it). lan.sh sent speed AUTO there (a 1G lane mod_onu never hunts), which
 * omcid then replaced. The order of the calls is lan.sh's. */
int cb_step_lan(void)
{
	static char sg[V_CAP];
	struct cb_sgmii m;
	const char *b = cb_board();
	if (!cb_board_is_sfp(b))                        /*@ #CLONE-DELTA(native bring-up) D-4 */
		co_logt_err("[config_onu]", "board %s: not the SFP module this image is built for; the SFP module's LAN set-up "
			    "runs", b[0] ? b : "(none)");
	cb_env_f2("sgmii_mode", sg, sizeof sg);
	int sgm = cb_sgmii_mode(sg);
	cb_sgmii_decode(sgm, &m);                       /* the .hgu ports' autoneg word */
	export_mdio_pin(7);
	export_mdio_pin(8);
	bool hgu = cb_is_reg("/etc/config/.hgu");
	const char *clk = hgu ? "1 1" : "0 0";          /* gpon_lan_fixed_rgmii sets clk_delay="1 1" for every port */
	(void)cb_onu_lit("lani", CB_ONU_LAN);
	synce_config();
	(void)cb_onu_lit("lancs 2 2 0 1", CB_ONU_LAN);
	(void)cb_onu_lit("lannoi", CB_ONU_LAN);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_lanpcs_host(&g_c, sgm, clk);                 /*@ #CLONE-DELTA(native bring-up) D-34 */
	(void)cb_onu(&g_c, CB_ONU_LAN);
	if (hgu) {
		cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
		cb_lanpcs(&g_c, "2", "0", "-1", "5 5", "1 3 4", clk, m.aneg);   /* MUX_RGMII0, Full Duplex, Flow Control RXTX, 1G */
		(void)cb_onu(&g_c, CB_ONU_LAN);
		cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
		cb_lanpcs(&g_c, "3", "0", "-1", "6 5", "1 3 4", clk, m.aneg);   /* MUX_RGMII1 */
		(void)cb_onu(&g_c, CB_ONU_LAN);
		(void)cb_onu_lit("lanlcs 2 1 0 0 0 0 0 0", CB_ONU_LAN);
		(void)cb_onu_lit("lanlcs 3 1 0 0 0 0 0 0", CB_ONU_LAN);
	}
	(void)cb_onu_lit("lan_pause_mac_cfg_set 0 0xAC 0x9A 0x96 0x00 0x01 0x00", CB_ONU_LAN);
	(void)cb_onu_lit("lanpe 0", CB_ONU_LAN);
	if (hgu) {
		(void)cb_onu_lit("lanpe 0", CB_ONU_LAN);
		(void)cb_onu_lit("lanpe 1", CB_ONU_LAN);
	}
	return cb_step_rc();
}

/* ================================================================================================= C  lct.sh */
/*@ Carried from lct.sh (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(#418, 2026-10-05) — a CIDR list whose first entry holds ip='s address is kept (gpon_lct_setup)
 *   #CLONE-DELTA(boot cost, W532) / (boot cost, W532 2026-09-26, TASKS #469) — the ip= parse in process
 *   #CLONE-DELTA(boot cost, W534 2026-09-26, TASKS #469) — `ubus call network reload` + `up`, no ifdown
 *   #CLONE-DELTA(lct dead calls, D34 / TASKS #618, 2026-10-15)
 *   #CLONE-DELTA(LCT gateway, W861, DEVIATIONS §G "LCT gateway") — co_lct_gw
 *   #CLONE-DELTA(lct ifname fallback, 2026-09-26) — RETIRED (W908, #658 D1/D2): network.lct.device only; 90-gpon-network no
 *       longer writes network.lct.ifname (W911) and a >= r604 config has `device`
 *   #CLONE-DELTA(lct ip default, 2026-09-03) — 192.168.1.10 when ip= holds no address and none is set
 *   #CLONE-DELTA(lct mac derive, 2026-09-03; ONE usable MAC, 2026-10-17) — co_lct_mac_pick
 *   #CLONE-DELTA(LCT MAC filter follows the config) — lct_mac_cfg_set
 *   #CLONE-DELTA(MAC one home) — lct_mac_cfg_set (no uncommitted network.lct.macaddr copy; the MAC read from its home)
 *   #CLONE-DELTA(LCT VLAN at boot) — co_knob_lct_vlan
 *   #CLONE-DELTA(reset LCT this boot, W880, DEVIATIONS §G "reset LCT this boot") — unit_env_reset.ip wins over ip=
 */
static int uci_child(const char *a1, const char *a2, const char *a3)
{
	struct cb_argv a;
	cb_argv_init(&a);
	cb_arg(&a, "/sbin/uci");
	cb_arg(&a, a1);
	if (a2) cb_arg(&a, a2);
	if (a3) cb_arg(&a, a3);
	return spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
}

/* `uci -q get KEY` captured: "" when absent */
static void uget(const char *key, char *out, size_t cap)
{
	cb_cfg(key, NULL, out, cap);
}

/*@ lct_mac_cfg_set (lct.sh's; W908: `device` only): lctname=$(uci -q get network.lct.device || uci -q get network.lct.ifname); port="${lctname##lct}"
 *   [ -n "$port" ] || { log "…neither…"; return 1; }; raw=$(lct_macaddr_resolve "${lctname:-lct0}") || { log …; return 1; }
 *   (lct.sh then copied raw into network.lct.macaddr, UNCOMMITTED — a second home of the MAC beside the netdev's `config device`
 *   section, which netifd honours instead; gone with the r682 tester note: src/common/omng_mac_home.h)
 *   onu lan_port_mac_cfg_set $port <the MAC as 0x words>
 *   [ "$(cat /sys/class/net/<dev>/address 2>/dev/null)" = "$raw" ] || ip link set dev <dev> address "$raw" 2>/dev/null ||
 *       log "lct_mac_cfg_set: could not set the MAC of <dev>"
 * W908 (#658 F-J): the port, the MAC, the filter and the netdev are the Save & Apply's code (co_knobs.c co_lct_mac_target /
 * co_lct_mac_apply — ONE implementation): the filter is read back first (`lanpmcg`) and written only when it differs, and a port
 * that is no 1-2 digit number is refused with a line instead of reaching the driver. Until then this step carried its own copy,
 * whose MAC text check could not fail (omng_mac_fmt always writes the checked form). */
static void lct_mac_cfg_set(void)
{
	struct co_lct_mac_target t;
	if (!co_lct_mac_target(&t, true)) return;
	if (!co_lct_mac_apply(&t, false)) cb_fail();
}

/* Decouple LCT management punt from omcid: arm GPE exception profile 1 (0x10488000) and bind the LCT LAN port
 * during S21 boot so lct0 / lct.<vid> receives SSH/LuCI/ICMP even before omcid starts or when omcid is stopped. */
static void lct_exc_punt_setup(void)
{
#ifndef CONFIG_ONU_SANDBOX
	struct { u32 exception_profile, ingress_exception_mask, egress_exception_mask; } ep;
	struct { u32 lan_port_index, exception_profile, uni_except_meter_id, uni_except_meter_enable; } le;
	struct co_lct_mac_target t;
	u32 lport = 0;
	int fd;

	if (co_lct_mac_target(&t, true) && t.port[0] >= '0' && t.port[0] <= '3' && t.port[1] == 0)
		lport = (u32)(t.port[0] - '0');

	fd = open("/dev/onu0", O_RDWR);
	if (fd < 0)
		return;

	memset(&ep, 0, sizeof ep);
	ep.exception_profile = 1u;
	if (ioctl(fd, 0xc00c054au, &ep) == 0) {
		ep.exception_profile = 1u;
		ep.ingress_exception_mask |= 0x10488000u;
		(void)ioctl(fd, 0x800c0549u, &ep);
	}

	memset(&le, 0, sizeof le);
	le.lan_port_index = lport;
	if (ioctl(fd, 0xc0100548u, &le) == 0) {
		le.lan_port_index = lport;
		le.exception_profile = 1u;
		(void)ioctl(fd, 0x80100547u, &le);
	}
	close(fd);
#endif
}


/*@ gpon_lct_setup: the dm9000 probe, "Setup lct", lct_mac_cfg_set, `ip=` (W880's reset file wins) -> network.lct.{ipaddr,
 * gateway, netmask} (#418's CIDR keep, W861's gateway rule = `config_onu lct_gw`), `uci commit network` when any came from
 * `ip=`, the proto line, `ubus call network reload`, `ubus … up` of lct, `config_onu lct_vlan`.
 * UCI writes stay `uci` children, as in the script. */
static void gpon_lct_setup(void)
{
	static char ebu[256], cmdline[4096], ip[512], ae[512], ge[512], ne[512], ipaddr[128], gateway[128], netmask[128];
	static char proto[V_CAP], cur[V_CAP], gw_want[V_CAP], gw_mask[V_CAP], gw_ok[32], set[V_CAP + 48];
	struct cb_argv a;
	if (cb_exists("/proc/cpld/ebu")) {
		cb_cat("/proc/cpld/ebu", ebu, sizeof ebu);
		if (str_startswith(ebu, "Ethernet Controller module")) {
			cb_out("Found dm9000, don't change config of lct\n");
			cb_argv_init(&a);
			cb_arg(&a, "/sbin/ifup");
			cb_arg(&a, "lct");
			(void)spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
			return;
		}
		cb_out("No dm9000\n");
	}
	cb_out("Setup lct\n");
	lct_mac_cfg_set();
	lct_exc_punt_setup();
	if (cb_read("/proc/cmdline", cmdline, sizeof cmdline) < 0) cmdline[0] = 0;
	(void)omng_cmdline_get(cmdline, "ip", ip, sizeof ip);
	bool from_reset = false;
	if (cb_nonempty("/var/run/omci-ng/unit_env_reset.ip")) {       /* [ -s … ] && read -r ip < … */
		static char t[1024];
		from_reset = true;
		if (cb_read("/var/run/omci-ng/unit_env_reset.ip", t, sizeof t) >= 0) cb_read_line(t, ip, sizeof ip);
	}
	cb_ip_fields(ip, ae, ge, ne, sizeof ae);
	cb_ip4(ae, 255, ipaddr, sizeof ipaddr);
	cb_ip4(ge, 255, gateway, sizeof gateway);
	cb_ip4(ne, 256, netmask, sizeof netmask);
	uget("network.lct.proto", proto, sizeof proto);
	bool keep = false;
	if (ipaddr[0]) {
		uget("network.lct.ipaddr", cur, sizeof cur);
		size_t l = strlen(ipaddr);
		keep = !strncmp(cur, ipaddr, l) && cur[l] == '/';
	}
	if (ipaddr[0] && !keep) {
		snprintf(set, sizeof set, "network.lct.ipaddr=%s", ipaddr);
		(void)uci_child("set", set, NULL);
	}
	if (!ipaddr[0]) {
		/*@ #CLONE-DELTA(native bring-up) D-20 (W1000, W997 C1): lct.sh's "[lct.sh] Invaild ip address detected, using default
		 * ip address ..." said an error on every boot without `ip=` (image0, a RAM boot: the normal case there) and named
		 * neither the address kept nor the script's successor. One config_onu line now says what this branch does: keep
		 * network.lct.ipaddr, or set 192.168.1.10 when it is unset. */
		const char *where = from_reset ? "the pending LCT address reset" : "the kernel command line";
		uget("network.lct.ipaddr", cur, sizeof cur);
		if (!ae[0])
			co_log("No LCT address on %s: %s %s", where, cur[0] ? "keeping" : "using", cur[0] ? cur : "192.168.1.10");
		else
			co_log("The LCT address on %s (%s) is not valid: %s %s", where, ae, cur[0] ? "keeping" : "using",
			       cur[0] ? cur : "192.168.1.10");
		if (!cur[0]) (void)uci_child("set", "network.lct.ipaddr=192.168.1.10", NULL);
	}
	bool gw_del = false;
	if (gateway[0]) strlcpy(gw_want, gateway, sizeof gw_want);
	else uget("network.lct.gateway", gw_want, sizeof gw_want);
	strlcpy(gw_mask, netmask, sizeof gw_mask);
	if (gw_want[0]) {
		if (!(gw_mask[0] && !keep)) uget("network.lct.netmask", gw_mask, sizeof gw_mask);
		uget("network.lct.ipaddr", cur, sizeof cur);
		int why = co_lct_gw(cur, gw_mask, gw_want, gw_ok, sizeof gw_ok);     /* `config_onu lct_gw …` */
		if (why == CO_GW_OK && gw_ok[0]) {
			uget("network.lct.gateway", cur, sizeof cur);
			if (!str_eq(cur, gw_ok)) {
				snprintf(set, sizeof set, "network.lct.gateway=%s", gw_ok);
				(void)uci_child("set", set, NULL);
			}
		} else {
			if (why != CO_GW_ABSENT) co_log("LCT gateway %s not used: %s.", gw_want, co_lct_gw_why(why));
			uget("network.lct.gateway", cur, sizeof cur);
			if (cur[0]) {
				(void)uci_child("-q", "delete", "network.lct.gateway");
				gw_del = true;
			}
		}
	}
	if (netmask[0] && !keep) {
		snprintf(set, sizeof set, "network.lct.netmask=%s", netmask);
		(void)uci_child("set", set, NULL);
	}
	if (ipaddr[0] || gateway[0] || netmask[0] || gw_del) (void)uci_child("commit", "network", NULL);
	/*@ #CLONE-DELTA(native bring-up) D-31 (W1433 AU3 SC-1): lct.sh's "[lct.sh] Setting Lct Proto back to static ... uci set
	 * network.lct.proto=static" set nothing — the uci words were logger's arguments (W884 K5 / F7) — so the line said a change that
	 * never happened. The protocol stays the owner's; the line now says so. The commit after it is the vendor's and stays: it
	 * commits what this step left uncommitted (the 192.168.1.10 default above, when no `ip=` came). */
	if (!str_eq(proto, "static")) {
		if (proto[0]) co_log("The LCT interface's protocol is %s, not static: left as configured.", proto);
		else co_log("The LCT interface has no protocol set (not static): left as configured.");
		(void)uci_child("commit", "network", NULL);
	}
	cb_argv_init(&a);
	cb_arg(&a, "/bin/ubus");
	cb_arg(&a, "call");
	cb_arg(&a, "network");
	cb_arg(&a, "reload");
	(void)spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
	cb_argv_init(&a);
	cb_arg(&a, "/bin/ubus");
	cb_arg(&a, "-S");
	cb_arg(&a, "list");
	cb_arg(&a, "network.interface.lct");
	if (spawn(&a, CB_T_NET, PROC_NULL, PROC_INHERIT) == 0) {
		cb_argv_init(&a);
		cb_arg(&a, "/bin/ubus");
		cb_arg(&a, "call");
		cb_arg(&a, "network.interface");
		cb_arg(&a, "up");
		cb_arg(&a, "{ \"interface\" : \"lct\" }");
		(void)spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
	} else {
		cb_out("Interface lct not found\n");
	}
	co_knob_lct_vlan();                             /* `config_onu lct_vlan` */
	/*@ #CLONE-DELTA(LCT address: one source) W1036 (R5 #1): the env's ipaddr / netmask / gatewayip made equal to network.lct as
	 * this step leaves it (an addip slot's `ip=` taken into it above) — at every boot, not only after a LuCI change: the
	 * address the next start of EITHER slot answers on is the configuration's (config_onu.c apply_lct_net) */
	co_cmd_lct_env();
}

/* start(): gpon_lct_setup; [ -f /etc/config/.fttdp ] && the loop-detect MAC on LAN port 0 — lct0's MAC (co_lct_mac_pick; its
 * "unresolved" branch could not happen: the resolution always ends on a usable MAC) with lct.sh's verb */
int cb_step_lct(void)
{
	char dev[64], w[8];
	u8 mac[6];
	gpon_lct_setup();
	if (!cb_is_reg("/etc/config/.fttdp")) return cb_step_rc();
	co_lct_mac_pick("lct0", dev, sizeof dev, mac, true);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "lan_port_mac_cfg_set");
	cb_word(&g_c, "0");
	for (int i = 0; i < 6; i++) {
		snprintf(w, sizeof w, "0x%02x", mac[i]);
		cb_word(&g_c, w);
	}
	(void)cb_onu(&g_c, CB_ONU_LOG);
	return cb_step_rc();
}

/* ================================================================================================= H  lan_link_mode */
/*@ Carried from lan_link_mode (TASKS #657 B switch-over: the script is gone; the DEVIATIONS rows that cite these markers describe
 * behaviour this step keeps):
 *   #CLONE-DELTA(user: lan-link-mode) — co_pins(CO_PINS_HOST): the host RX_LOS pin as gpon.onu.disable_rx_los_status says
 *   (co_knobs.c; lan_link_mode is the retired script's name, not an option)
 */
/*@ start() { config_onu pins host; pin_cfg_enabled || /etc/init.d/pin_cfg.sh start }
 * #CLONE-DELTA(native bring-up) D-7: the re-run of pin_cfg.sh "when its rc.d link is absent" is gone — step P runs at every
 * boot (W658's guarantee, the pins applied at boot in every configuration, kept by construction) */
int cb_step_host_pin(void)
{
	co_pins(CO_PINS_HOST, "[pin_cfg]");
	return 0;
}

/* ================================================================================================= B  load_ocal.sh */
/* service_started(): bertEnable=1 -> sleep 10; optic bertms 23; optic berte
 *   is1PPS_mode=true -> onu gpetpcs 2 0 0 0 0
 *   isTod_init=true -> onu gpetpcs 2 3 0 0 0 (is1PPS_mode=true) | onu gpetpcs 0 3 0 0 0; sleep 2; onu gpeti 4095 100 1
 *   (load_ocal.sh's wrappers echo a failure on stdout; stock's stty and asc0 arms stay omitted: its BENCH_DEVIATION) */
int cb_step_ocal_env(void)
{
	char bert[V_CAP], pps[V_CAP], tod[V_CAP];
	cb_env_f2("bertEnable", bert, sizeof bert);
	if (str_eq(bert, "1")) {
		(void)mono_sleep_ms(10000);
		cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
		cb_split(&g_c, "bertms 23");
		(void)cb_optic(&g_c);
		cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
		cb_word(&g_c, "berte");
		(void)cb_optic(&g_c);
	}
	cb_env_f2("is1PPS_mode", pps, sizeof pps);
	if (str_eq(pps, "true")) (void)cb_onu_lit("gpetpcs 2 0 0 0 0", CB_ONU_ECHO);
	cb_env_f2("isTod_init", tod, sizeof tod);
	if (str_eq(tod, "true")) {
		(void)cb_onu_lit(str_eq(pps, "true") ? "gpetpcs 2 3 0 0 0" : "gpetpcs 0 3 0 0 0", CB_ONU_ECHO);
		(void)mono_sleep_ms(2000);
		(void)cb_onu_lit("gpeti 4095 100 1", CB_ONU_ECHO);
	}
	return cb_step_rc();
}

/*@ (W1036, R2 #6: step K, `config_onu boot stop` — a second implementation of /etc/init.d/config_onu's stop_service that nothing
 * called — is deleted) */
