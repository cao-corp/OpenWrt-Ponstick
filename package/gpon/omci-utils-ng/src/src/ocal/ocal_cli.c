/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal_cli.c — main, the dispatch table (all 77 verbs), the built-ins (help/quit/what) and the handlers.
 *
 * main (vendor @0x402bc8): open("/dev/optic0"); [cli_core_setup]; serve three pipes (oc_server_run, until `quit`);
 * SIGTERM ends the process (the vendor's cli_dummy_if_start waits for `quit` and is killed on SIGTERM, rc 143).
 *
 * Every one of the 77 verbs is dispatched (OC_VERBS). The handlers are here; the float verbs, the searches and the MPD
 * characterisation are in ocal_cal.c, the CSV table verbs in ocal_table.c, the vendor's goi_config loader / saver and the
 * goi engine's first phase in ocal_goi.c; ocal_optic_drv_init's second phase is src/optic/optic_cal.c, the engine
 * `optic config_apply` runs. Each is compared with the vendor daemon by tools/vendor_exec_diff/cases/ocal.py (every
 * reply, the ioctl stream, stdout, stderr, the files written); the differences that remain are DEVIATIONS §G "ocal".
 */
#include "ocal.h"
#include "ocal_usage.h"
#include "../common/omng_paths.h"
#include "../common/omng_release.h"
#include "../common/omng_env.h"   /* calibration_status_set writes through THE env write sequence */ /*@ W1363 */
#include "optic_cal.h"
#include "ucf/ucf.h"
#include <stdlib.h>
#include "str/str.h"
#include "parse/parse.h"
#include "arena/arena.h"
#include "io/io.h"
#include "proc/proc.h"
#include "gpon/gpon.h"
#include "ucf/ucf.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <pthread.h>

/* THE SINGLE MTD SWITCH of ocal's env write: 1 in the shipped program (src/omci_ngd/tool.mk OMNG_FL_omci_ngd: ocal's
 * server is a module of omci_ngd), 0 in every test build (src/ocal/tool.mk) — omng_env.h's guard writes a char-device env only
 * with it on */ /*@ W1363 */
#ifndef OCAL_MTD_WRITE
#error "OCAL_MTD_WRITE is ocal's single MTD-write switch; set it (0 or 1) where ocal_cli.c is compiled"
#endif

/* -------------------------------------------------------------------- reply + exchange helpers ---------------- */
void oc_err(strbuf *out, int err) { sb_printf(out, "errorcode=%d ", err); }
void oc_u(strbuf *out, const char *name, u32 v) { sb_printf(out, "%s=%u ", name, v); }
void oc_d(strbuf *out, const char *name, s32 v) { sb_printf(out, "%s=%d ", name, v); }
void oc_end(strbuf *out) { sb_puts(out, "\n"); }

/*@ The printer. Its texts are the VENDOR's own, byte for byte (every call site cites the vendor address it reproduces),
 * so they are not ours to reword: gate 2kp's plain-words rule (port_scoping/scripts/plain_msg_check.py) does not apply
 * to them — none carries one of its patterns anyway. Do not "improve" a text: tools/vendor_exec_diff/cases/ocal.py
 * compares the daemon's stdout with the vendor's. */
int oc_dbg_lvl = 1;                                  /*@ vendor .data @0x42a70c = 1 */
void oc_dbg(int lvl, const char *fmt, ...)
{
	static const char *const name[3] = { "MSG", "WRN", "ERR" };
	u32 l = (u32)oc_dbg_lvl;
#ifdef OCAL_MUT_GATE
	bool on = lvl == OC_MSG ? l == 0 : lvl == OC_WRN ? l < 2 : oc_dbg_lvl < 3;   /* MUTANT: the ERR test made signed */
#else
	bool on = lvl == OC_MSG ? l == 0 : lvl == OC_WRN ? l < 2 : l < 3;   /* sltiu / bnez in the three printers */
#endif
	if (!on) return;
	va_list ap;
	oc_out(stdout, "OCAL %s: ", name[lvl]);
	va_start(ap, fmt);
	oc_vout(stdout, fmt, ap);
	va_end(ap);
}

/* the console: C stdio as the vendor's — or, as a module of omci_ngd (ngd_mod.h), the module's log lines, which is what
 * procd made of the old process's stdout / stderr */ /*@ W933 */
void oc_vout(FILE *f, const char *fmt, va_list ap)
{
	if (slog_console_logs()) slog_vcprintf(f == stderr ? 2 : 1, fmt, ap);
	else vfprintf(f, fmt, ap);
}

void oc_out(FILE *f, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	oc_vout(f, fmt, ap);
	va_end(ap);
}

int oc_iocmd(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	int ret = r;
	if (r < 0) r = -errno;
	if (ret < 0 || x.error != 0)                 /*@ vendor @0x405c22..0x405c34 */
		oc_dbg(OC_ERR, "IOCTL 0x%x FAILED: ret. %d error %d\n", req, ret, x.error);
	if (r != 0) return r;        /*@ syscall-level failure: vendor returns x.error (0) — §G, ours the -errno */
	return x.error;
}

bool oc_help(const char *args, const char *usage, strbuf *out)
{
	if (oc_is_help(args)) { sb_puts(out, usage ? usage : ""); return true; }
	return false;
}

/* (the structs reach the kernel in native MIPS big-endian order: lib/base's get_be16/32, set_be16/32) */

/*@ ---- the optic ioctl request ids (DATA: recorded from the vendor ocal daemon under qemu + fakedev, W793). ---- */
#define FIO_OCAL_BOSA_LOOPMODE_SET 0x8004cf0au  /* _IOW BOSA, 4 B (u32 BE loop_mode) */
#define FIO_OCAL_BOSA_LOOPMODE_GET 0x4004cf0bu  /* _IOR BOSA, 4 B (u8 at BE offset 3) */
#define FIO_OCAL_BERT_MODE_SET     0x8004cd06u  /* _IOW BERT, 4 B (u32 BE bert_mode) */
#define FIO_OCAL_BERT_MODE_GET     0x4004cd07u  /* _IOR BERT, 4 B (u8 at BE offset 3) */
#define FIO_OCAL_TIA_GAIN_SET      0x8002ca02u  /* _IOW FCSI, 2 B (u16 BE gvs) */
#define FIO_OCAL_TIA_GAIN_APPLY    0x2000d026u  /* _IO  CAL, the second call tia_gain_set issues */
#define FIO_OCAL_TIA_GAIN_GET      0x4004ca01u  /* _IOR FCSI, 4 B (u16 BE gvs at offset 0) */
#define FIO_OCAL_LASER_AGE_SET     0x8004d03cu  /* _IOW CAL, 4 B (u32 BE seconds) */
#define FIO_OCAL_LASER_AGE_GET     0x4004d005u  /* _IOR CAL, 4 B (u32 BE seconds) */
#define FIO_OCAL_LASER_TEMP_GET    0x4002cb03u  /* _IOR MM, 2 B (u16 BE temperature) */
#define FIO_OCAL_BERT_GET          0x400ccd05u  /* _IOR BERT, 12 B (bert_state = u16 BE at offset 2) */
#define FIO_OCAL_MPD_CAL_CUR_SET   0x8005d01au  /* _IOW CAL, 5 B {u32 BE powerlevel; u8 cal_current} */
#define FIO_OCAL_MPD_GAIN_SET      0x8005d016u  /* _IOW CAL, 5 B {u32 BE powerlevel; u8 tia_gain_selector} */
#define FIO_OCAL_MPD_DBG_CAL_CUR_SET 0x8001d01cu /*@ _IOW CAL, 1 B cal_current (powerlevel == 3; engine @0x407400) */
#define FIO_OCAL_MPD_DBG_GAIN_SET  0x8001d018u  /*@ _IOW CAL, 1 B tia_gain_selector (powerlevel == 3; engine @0x40a654) */
#define FIO_OCAL_DCDC_APD_ENABLE   0x2000d102u  /* _IO CAL */
#define FIO_OCAL_DCDC_APD_DISABLE  0x2000d103u  /* _IO CAL */
#define FIO_OCAL_OPTIC_DRV_INIT    0x2000c806u  /* _IO OPTIC (FIO_OPTIC_RECONFIG) */
/*@ Tier 2 (DATA: vendor ocal daemon under qemu + fakedev, this agent). */
#define FIO_OCAL_BOSA_RX_ENABLE    0x2000cf04u  /* _IO BOSA (rx_state != 0) */
#define FIO_OCAL_BOSA_RX_DISABLE   0x2000cf05u  /* _IO BOSA (rx_state == 0) */
#define FIO_OCAL_DEBUG_ENABLE      0x2000d000u  /* _IO CAL  (dbg_state != 0) */
#define FIO_OCAL_DEBUG_DISABLE     0x2000d001u  /* _IO CAL  (dbg_state == 0) */
#define FIO_OCAL_CAL_READY_GET     0x4064cc01u  /* _IOR MM, 100 B (goi cal struct) */
#define FIO_OCAL_MPD_CAL_CUR_GET   0xc005d01bu  /* _IOWR CAL, 5 B {u32 BE powerlevel; u8} (powerlevel < 3) */
#define FIO_OCAL_MPD_CAL_CUR_GET3  0x4001d01du  /* _IOR CAL, 1 B (powerlevel == 3) */
#define FIO_OCAL_MPD_GAIN_GET      0xc005d017u  /* _IOWR CAL, 5 B {u32 BE powerlevel; u8} (powerlevel < 3) */
#define FIO_OCAL_MPD_GAIN_GET3     0x4001d019u  /* _IOR CAL, 1 B (powerlevel == 3) */
#define FIO_OCAL_MPD_LEVEL_GET     0xc00cd029u  /* _IOWR CAL, 12 B {0; u32 BE tia_input @off4; 0}; p0=BE16[0] p1=BE16[2] */
/*@ Group A (DATA: vendor ocal daemon under qemu + fakedev + its MIPS16 engines, this agent). */
#define FIO_OCAL_BERT_SET_IO1      0x2000cd09u  /* _IO BERT, bert_set bert_state==1 */
#define FIO_OCAL_BERT_SET_IO2      0x2000cd0au  /* _IO BERT, bert_set else-path when BERT_GET[0..3]==1 */
#define FIO_OCAL_MPD_REG_GET3      0x4010d021u  /* _IOR CAL, 16 B (target/gainref, powerlevel==3) */
#define FIO_OCAL_MPD_REG_GET       0xc014d01fu  /* _IOWR CAL, 20 B (target/gainref, powerlevel<3) */
#define FIO_OCAL_MPD_REG_SET       0x8014d01eu  /* _IOW CAL, 20 B (target/gainref SET, powerlevel<3) */
#define FIO_OCAL_MPD_REG_SET3      0x8010d020u  /* _IOW CAL, 16 B (target/gainref SET, powerlevel==3) */

/* ============================================================ TIER 1 usage strings (DATA: vendor -h bytes) ===== */
#define U_BLS "Long Form: ocal_bosa_loopmode_set\nShort Form: ocalbls\n\nInput Parameter\n- uint8_t loop_mode\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_BMS "Long Form: ocal_bert_mode_set\nShort Form: ocalbms\n\nInput Parameter\n- uint8_t bert_mode\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_TGS "Long Form: ocal_tia_gain_set\nShort Form: ocaltgs\n\nInput Parameter\n- uint16_t gvs\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_LAS "Long Form: ocal_laser_age_set\nShort Form: ocallas\n\nInput Parameter\n- uint32_t seconds\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_MCCS "Long Form: ocal_mpd_cal_current_set\nShort Form: ocalmccs\n\nInput Parameter\n- uint8_t powerlevel\n- uint8_t cal_current\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_MGS "Long Form: ocal_mpd_gain_set\nShort Form: ocalmgs\n\nInput Parameter\n- uint8_t powerlevel\n- uint8_t tia_gain_selector\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_DAE "Long Form: ocal_dcdc_apd_enable\nShort Form: ocaldae\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_DAD "Long Form: ocal_dcdc_apd_disable\nShort Form: ocaldad\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_ODI "Long Form: ocal_optic_drv_init\nShort Form: ocalodi\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_TG  "Long Form: ocal_laser_temperature_get\nShort Form: ocaltg\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint16_t temperature\n\n"
#define U_BG  "Long Form: ocal_bert_get\nShort Form: ocalbg\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint16_t bert_state\n\n"
#define U_BLG "Long Form: ocal_bosa_loopmode_get\nShort Form: ocalblg\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint8_t loop_mode\n\n"
#define U_BMG "Long Form: ocal_bert_mode_get\nShort Form: ocalbmg\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint8_t bert_mode\n\n"
#define U_TGG "Long Form: ocal_tia_gain_get\nShort Form: ocaltgg\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint16_t gvs\n\n"
#define U_LAG "Long Form: ocal_laser_age_get\nShort Form: ocallag\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint32_t seconds\n\n"
/* ============================================================ TIER 2 usage strings (DATA: vendor -h bytes) ===== */
#define U_BRS "Long Form: ocal_bosa_rx_set\nShort Form: ocalbrs\n\nInput Parameter\n- uint8_t rx_state\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_DE  "Long Form: ocal_debug_enable\nShort Form: ocalde\n\nInput Parameter\n- uint8_t dbg_state\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_DLS "Long Form: ocal_dbg_lvl_set\nShort Form: ocaldls\n\nInput Parameter\n- int32_t dbg_lvl\n\tOCAL_DBG_LEVEL_MSG = 0\n\tOCAL_DBG_LEVEL_WRN = 1\n\tOCAL_DBG_LEVEL_ERR = 2\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_DLG "Long Form: ocal_dbg_lvl_get\nShort Form: ocaldlg\n\nOutput Parameter\n- enum ocal_errorcode error\n- int32_t dbg_lvl\n\tOCAL_DBG_LEVEL_MSG = 0\n\tOCAL_DBG_LEVEL_WRN = 1\n\tOCAL_DBG_LEVEL_ERR = 2\n\n"
#define U_CR  "Long Form: ocal_calibration_ready\nShort Form: ocalcr\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint8_t ready\n\n"
#define U_MCCG "Long Form: ocal_mpd_cal_current_get\nShort Form: ocalmccg\n\nInput Parameter\n- uint8_t powerlevel\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint8_t cal_current\n- uint8_t quality\n\n"
#define U_MGG "Long Form: ocal_mpd_gain_get\nShort Form: ocalmgg\n\nInput Parameter\n- uint8_t powerlevel\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint8_t tia_gain_selector\n- uint8_t quality\n\n"
#define U_CCG "Long Form: ocal_clk_cfg_get\nShort Form: ocalccg\n\nOutput Parameter\n- enum ocal_errorcode error\n- enum ocal_clk_pin ref_clk_select\n- uint32_t ref_clk_freq\n\n"
#define U_CCS "Long Form: ocal_clk_cfg_set\nShort Form: ocalccs\n\nInput Parameter\n- enum ocal_clk_pin ref_clk_select\n- uint32_t ref_clk_freq\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_VIG "Long Form: version_information_get\nShort Form: vig\n\nOutput Parameter\n- enum ocal_errorcode error\n- char ocal_version[10]\n\n"
#define U_MLG "Long Form: ocal_mpd_level_get\nShort Form: ocalmlg\n\nInput Parameter\n- enum ocal_current tia_input\n   OCAL_CURR_MPD = 0\n   OCAL_CURR_OPEN = 1\n   OCAL_CURR_100UA = 2\n   OCAL_CURR_1000UA = 3\n   OCAL_CURR_1MA = 3\n   OCAL_CURR_CONFIG = 0xFF\n\nOutput Parameter\n- enum ocal_errorcode error\n- int16_t level_p0\n- int16_t level_p1\n\n"
#define U_CSG "Long Form: ocal_calibration_status_get\nShort Form: ocalcsg\n\nOutput Parameter\n- enum ocal_errorcode error\n- uint32_t goi_calibrated\n\n"
#define U_SVG "Long Form: ocal_software_version_get\nShort Form: ocalsvg\n\nOutput Parameter\n- enum ocal_errorcode error\n- char uboot_version[64]\n- char image_version[10]\n- char os_version[32]\n\n"
#define U_CSS "Long Form: ocal_calibration_status_set\nShort Form: ocalcss\n\nInput Parameter\n- uint32_t goi_calibrated\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
/* ===================================== GROUP A / C usage strings (DATA: vendor -h bytes, ELF literal pool) ===== */
#define U_BS "Long Form: ocal_bert_set\nShort Form: ocalbs\n\nInput Parameter\n- uint16_t bert_state\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_MTG "Long Form: ocal_mpd_target_get\nShort Form: ocalmtg\n\nInput Parameter\n- uint32_t powerlevel\n\nOutput Parameter\n- enum ocal_errorcode error\n- int32_t dref_p0\n- int32_t dref_p1\n- uint8_t quality\n\n"
#define U_MTS "Long Form: ocal_mpd_target_set\nShort Form: ocalmts\n\nInput Parameter\n- uint32_t powerlevel\n- int32_t dref_p0\n- int32_t dref_p1\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_MGRS "Long Form: ocal_mpd_gainref_set\nShort Form: ocalmgrs\n\nInput Parameter\n- uint32_t powerlevel\n- int32_t dcal_ref_p0\n- int32_t dcal_ref_p1\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_CLG "Long Form: ocal_current_level_get\nShort Form: ocalclg\n\nInput Parameter\n- enum ocal_current tia_input\n   OCAL_CURR_MPD = 0\n   OCAL_CURR_OPEN = 1\n   OCAL_CURR_100UA = 2\n   OCAL_CURR_1000UA = 3\n   OCAL_CURR_1MA = 3\n   OCAL_CURR_CONFIG = 0xFF\n- enum ocal_burst burst\n\nOutput Parameter\n- enum ocal_errorcode error\n- int16_t level_p0\n- int16_t level_p1\n\n"
#define U_CFGG "Long Form: ocal_cfg_get\nShort Form: ocalcfgg\n\nInput Parameter\n- char name[64]\n\nOutput Parameter\n- enum ocal_errorcode error\n- char name[64]\n- char value[64]\n\n"
#define U_CNG "Long Form: ocal_cfg_next_get\nShort Form: ocalcng\n\nInput Parameter\n- uint32_t default_cfg\n- char name[64]\n\nOutput Parameter\n- enum ocal_errorcode error\n- char name[64]\n- char value[64]\n\n"
#define U_CDVG "Long Form: ocal_calibration_data_version_get\nShort Form: ocalcdvg\n\nOutput Parameter\n- enum ocal_errorcode error\n- char timestamp[16]\n- char cal_script_ver[10]\n- char ocal_ver[10]\n\n"
/* NB (DATA): the cfg_set -h string bakes in "Short Form: ocalcs" — a vendor typo (the real short form is ocalcfgs). Reproduced byte-for-byte. */
#define U_CFGS "Long Form: ocal_cfg_set\nShort Form: ocalcs\n\nInput Parameter\n- char name[64]\n- char value[64]\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"
#define U_CDVS "Long Form: ocal_calibration_data_version_set\nShort Form: ocalcdvs\n\nInput Parameter\n- char timestamp[16]\n- char cal_script_ver[10]\n\nOutput Parameter\n- enum ocal_errorcode error\n\n"

/* ============================================================================ TIER 1 handlers ================= */
/*@ W843: every engine's ERROR path is the vendor's — its gated print (oc_dbg, texts byte for byte from the ELF, the
 * engine address on each), and its return code: the engines either pass the driver's x.error through (bls, bms, odi,
 * bg, blg, bmg, mof) or return -1 (the rest). A getter whose ioctl fails leaves its output fields unwritten in the
 * vendor (the reply then shows the wrapper's stale stack — not reproducible), so ours reports 0 there (§G, ocal error
 * path uninit fields). */
static int h_bls(int fd, const char *a, strbuf *o) {             /*@ engine @0x409988 */
	if (oc_help(a, U_BLS, o)) return 0;
	unsigned char v;
	if (oc_sscanf(a, "%bu", &v) != 1) { sb_puts(o, U_BLS); return 0; }
	u8 b[4]; set_be32(b, v);
	int e = oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_SET, b, 4);
#ifdef OCAL_MUT_TEXT
	if (e) oc_dbg(OC_ERR, "BOSA_LOOPMODE_SET execution FAILED!\n");          /* MUTANT: one site's text */
#else
	if (e) oc_dbg(OC_ERR, "BOSA_LOOPMODE_SET execution FAILED\n");
#endif
	oc_err(o, e); oc_end(o); return 0;
}
static int h_bms(int fd, const char *a, strbuf *o) {             /*@ engine @0x40992c */
	if (oc_help(a, U_BMS, o)) return 0;
	unsigned char v;
	if (oc_sscanf(a, "%bu", &v) != 1) { sb_puts(o, U_BMS); return 0; }
	u8 b[4]; set_be32(b, v);
	int e = oc_iocmd(fd, FIO_OCAL_BERT_MODE_SET, b, 4);
	if (e) oc_dbg(OC_ERR, "BERT_MODE_SET FAILED\n");
	oc_err(o, e); oc_end(o); return 0;
}
/*@ tia_gain_set (engine @0x409660): the gain write, then the offset find; the find's 4313 is a WARNING (WRN line,
 * result 0), any other failure an error. */
static int h_tgs(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_TGS, o)) return 0;
	unsigned short v;
	if (oc_sscanf(a, "%hu", &v) != 1) { sb_puts(o, U_TGS); return 0; }
	u8 b[2]; set_be16(b, v);
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_TIA_GAIN_SET, b, 2) != 0) {
		oc_dbg(OC_ERR, "FCSI_TIA_GAIN_SET execution FAILED\n");
		r = -1;
	} else {
		int e2 = oc_iocmd(fd, FIO_OCAL_TIA_GAIN_APPLY, 0, 0);
		if (e2 == 4313) oc_dbg(OC_WRN, "gain offset calibration FAILED\n");
		else if (e2) { oc_dbg(OC_ERR, "CAL_MPD_OFFSET_FIND FAILED\n"); r = -1; }
	}
	oc_err(o, r); oc_end(o); return 0;
}
static int h_las(int fd, const char *a, strbuf *o) {             /*@ engine @0x4096fc */
	if (oc_help(a, U_LAS, o)) return 0;
	unsigned int v;
	if (oc_sscanf(a, "%u", &v) != 1) { sb_puts(o, U_LAS); return 0; }
	u8 b[4]; set_be32(b, v);
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_LASER_AGE_SET, b, 4) != 0) { oc_dbg(OC_ERR, "CAL_LASER_AGE_SET FAILED\n"); r = -1; }
	oc_err(o, r); oc_end(o); return 0;
}
/*@ mpd_cal_current_set / mpd_gain_set (engines @0x407400 / @0x40a654): powerlevel < 3 -> the 5-byte {u32 powerlevel;
 * u8 value} SET; == 3 -> the 1-byte DBG SET of the value alone; > 3 -> -22, no ioctl. A failure prints the request's
 * name and returns -1. (Until W843 ours sent the 5-byte SET for every powerlevel.) */
static int oc_mpd_set(int fd, const char *a, strbuf *o, const char *usage, u32 req5, u32 req1,
                      const char *name5, const char *name1) {
	if (oc_help(a, usage, o)) return 0;
	unsigned char pl, val;
	if (oc_sscanf(a, "%bu %bu", &pl, &val) != 2) { sb_puts(o, usage); return 0; }
	int r = 0;
	if (pl > 3) {
		r = -22;
	} else {
		u8 b[5]; set_be32(b, pl); b[4] = val;
		bool dbg = pl == 3;
		if ((dbg ? oc_iocmd(fd, req1, b + 4, 1) : oc_iocmd(fd, req5, b, 5)) != 0) {
			oc_dbg(OC_ERR, "IOCTL %s execution FAILED\n", dbg ? name1 : name5);
			r = -1;
		}
	}
	oc_err(o, r); oc_end(o); return 0;
}
static int h_mccs(int fd, const char *a, strbuf *o) {
	return oc_mpd_set(fd, a, o, U_MCCS, FIO_OCAL_MPD_CAL_CUR_SET, FIO_OCAL_MPD_DBG_CAL_CUR_SET,
	                  "FIO_CAL_MPD_CAL_CURRENT_SET", "FIO_CAL_MPD_DBG_CAL_CURRENT_SET");
}
static int h_mgs(int fd, const char *a, strbuf *o) {
	return oc_mpd_set(fd, a, o, U_MGS, FIO_OCAL_MPD_GAIN_SET, FIO_OCAL_MPD_DBG_GAIN_SET,
	                  "FIO_CAL_MPD_GAIN_SET", "FIO_CAL_MPD_DBG_GAIN_SET");
}
static int h_dae(int fd, const char *a, strbuf *o) {             /*@ engine @0x40a724 */
	if (oc_help(a, U_DAE, o)) return 0;
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_DCDC_APD_ENABLE, 0, 0) != 0) { oc_dbg(OC_ERR, "DCDC_APD_ENABLE execution FAILED\n"); r = -1; }
	oc_err(o, r); oc_end(o); return 0;
}
static int h_dad(int fd, const char *a, strbuf *o) {             /*@ engine @0x40a74c */
	if (oc_help(a, U_DAD, o)) return 0;
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_DCDC_APD_DISABLE, 0, 0) != 0) { oc_dbg(OC_ERR, "DCDC_APD_DISABLE execution FAILED\n"); r = -1; }
	oc_err(o, r); oc_end(o); return 0;
}
/*@ ocal_optic_drv_init (vendor handler @0x4033b0 -> worker @0x407670, W845): FIO_OPTIC_RECONFIG (a failure prints
 * "OPTIC_RECONFIG execution FAILED" and answers the driver's code); the goi engine @0x40d738 — its first phase
 * (ocal_goi.c og_sanitize: the sanitizer over goi_config with its stdout / stderr lines and goi_config rewritten when it
 * changed something, the reload with goi_defaults) and its second, the calibration sent to the driver: src/optic/
 * optic_cal.c, the engine `optic config_apply` runs (the vendor `optic` CLI carries the same engine: every one of its
 * texts is in both binaries), here with the engine's own lines and its stop at the first failed SET stage
 * (optic_cal_apply_ex). A failed engine prints "Couldn't apply GOI config %d" and answers its code. Then the driver's
 * GOI status (FIO_GOI_STATUS_GET, 16 B) every 50 ms until its first byte is 1 (0); a 255 in the 101st read is
 * "restarting" (stdout, no newline) and the whole of it again, anything else there 256 more reads — the vendor waits for the
 * driver without an end. A failed status read prints "GOI_STATUS_GET FAILED" and answers the code mapped by the
 * vendor's table (-18..-2 -> -9 -25 -10 -11 -12 -13 -1 -1 -16 -17 -18 -19 -20 -21 -22 -23 -24, else -1). (Until W845
 * only the empty-goi_config answer was reproduced, from a canned text.) */
#define FIO_OCAL_GOI_STATUS_GET 0x4010c907u   /* _IOR GOI, 16 B */
static int oc_odi(int fd)
{
	static const s8 MAP[17] = { -9, -25, -10, -11, -12, -13, -1, -1, -16, -17, -18, -19, -20, -21, -22, -23, -24 };
	for (;;) {
		int e = oc_iocmd(fd, FIO_OCAL_OPTIC_DRV_INIT, 0, 0);
		if (e) {
			oc_dbg(OC_ERR, "OPTIC_RECONFIG execution FAILED\n");
			return e;
		}
		struct optic_cal_lines l = { og_err, og_out, false, { 0, 0, 0 }, false, NULL, 0, NULL };
		int vn = 0;
		e = og_sanitize(&l.calibrated, &vn, l.ver);
		if (e == 0) e = optic_cal_apply_ex(fd, &l);
		if (e) {
			oc_dbg(OC_ERR, "Couldn't apply GOI config %d\n", e);
			return e;
		}
		u8 st[16] = {0};
		for (u32 left = 100;;) {                /*@ @0x407698: s1 = 100, decremented AFTER each read */
			struct timespec ts = { 0, 50 * 1000000L };
			while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
			int r = oc_iocmd(fd, FIO_OCAL_GOI_STATUS_GET, st, 16);
			if (r) {
				oc_dbg(OC_ERR, "GOI_STATUS_GET FAILED\n");
				return (u32)(r + 18) < 17 ? MAP[r + 18] : -1;
			}
			if (st[0] == 1) return 0;
			if (left == 0) {
				if (st[0] == 255) break;
				left = 255;
			} else {
				left--;
			}
		}
		oc_out(stdout, "restarting");
	}
}
static int h_odi(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_ODI, o)) return 0;
	oc_err(o, oc_odi(fd)); oc_end(o); return 0;
}
/*@ the plain register getters: on an ioctl failure the engine prints its text and returns -1 (tg @0x4095b4, tgg
 * @0x4096c4, lag @0x409740) or the driver's code (bg @0x4098f4, blg @0x4099b4, bmg @0x409958), output unwritten. */
static int h_tg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_TG, o)) return 0;
	u8 b[2] = {0};
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_LASER_TEMP_GET, b, 2) != 0) {
		oc_dbg(OC_ERR, "IOCTL MM_LASER_TEMPERATURE_GET execution FAILED\n");
		r = -1; b[0] = b[1] = 0;
	}
	oc_err(o, r); oc_u(o, "temperature", get_be16(b + 0)); oc_end(o); return 0;
}
static int h_bg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_BG, o)) return 0;
	u8 b[12] = {0};
	int e = oc_iocmd(fd, FIO_OCAL_BERT_GET, b, 12);
	if (e) { oc_dbg(OC_ERR, "BERT_STATUS_GET FAILED\n"); memset(b, 0, sizeof b); }
#ifdef OCAL_MUTANT
	oc_err(o, e); oc_u(o, "bert_state", get_be16(b + 0)); oc_end(o); return 0;  /* MUTANT: wrong field offset (0 vs 2) */
#else
	oc_err(o, e); oc_u(o, "bert_state", get_be16(b + 2)); oc_end(o); return 0;
#endif
}
static int h_blg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_BLG, o)) return 0;
	u8 b[4] = {0};
	int e = oc_iocmd(fd, FIO_OCAL_BOSA_LOOPMODE_GET, b, 4);
	if (e) { oc_dbg(OC_ERR, "BOSA_LOOPMODE_GET execution FAILED\n"); memset(b, 0, sizeof b); }
	oc_err(o, e); oc_u(o, "loop_mode", b[3]); oc_end(o); return 0;
}
static int h_bmg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_BMG, o)) return 0;
	u8 b[4] = {0};
	int e = oc_iocmd(fd, FIO_OCAL_BERT_MODE_GET, b, 4);
	if (e) { oc_dbg(OC_ERR, "BERT_MODE_GET FAILED\n"); memset(b, 0, sizeof b); }
	oc_err(o, e); oc_u(o, "bert_mode", b[3]); oc_end(o); return 0;
}
static int h_tgg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_TGG, o)) return 0;
	u8 b[4] = {0};
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_TIA_GAIN_GET, b, 4) != 0) {
		oc_dbg(OC_ERR, "FCSI_CFG_GET FAILED\n");
		r = -1; memset(b, 0, sizeof b);
	}
	oc_err(o, r); oc_u(o, "gvs", get_be16(b + 0)); oc_end(o); return 0;
}
static int h_lag(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_LAG, o)) return 0;
	u8 b[4] = {0};
	int r = 0;
	if (oc_iocmd(fd, FIO_OCAL_LASER_AGE_GET, b, 4) != 0) {
		oc_dbg(OC_ERR, "CAL_LASER_AGE_GET FAILED\n");
		r = -1; memset(b, 0, sizeof b);
	}
	oc_err(o, r); oc_u(o, "seconds", get_be32(b + 0)); oc_end(o); return 0;
}

/* ============================================================================ TIER 2 handlers ================= */
/*@ bosa_rx_set (engine @0x40a774): rx_state!=0 -> enable 0x2000cf04, ==0 -> disable 0x2000cf05 (both _IO). */
static int h_brs(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_BRS, o)) return 0;
	unsigned char v;
	if (oc_sscanf(a, "%bu", &v) != 1) { sb_puts(o, U_BRS); return 0; }
	int r = 0;
	if (oc_iocmd(fd, v ? FIO_OCAL_BOSA_RX_ENABLE : FIO_OCAL_BOSA_RX_DISABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, "ocal_bosa_rx_set execution FAILED\n");
		r = -1;
	}
	oc_err(o, r); oc_end(o); return 0;
}
/*@ debug_enable (engine @0x4073b8): dbg_state!=0 -> enable 0x2000d000, ==0 -> disable 0x2000d001 (both _IO). */
static int h_de(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_DE, o)) return 0;
	unsigned char v;
	if (oc_sscanf(a, "%bu", &v) != 1) { sb_puts(o, U_DE); return 0; }
	int r = 0;
	if (oc_iocmd(fd, v ? FIO_OCAL_DEBUG_ENABLE : FIO_OCAL_DEBUG_DISABLE, 0, 0) != 0) {
		oc_dbg(OC_ERR, v ? "CAL_DEBUG_ENABLE FAILED\n" : "CAL_DEBUG_DISABLE FAILED\n");
		r = -1;
	}
	oc_err(o, r); oc_end(o); return 0;
}
/*@ dbg_lvl_set/_get (engines @0x407740/@0x407720): a USERLAND global (data @0x42a70c, default 1 — no ioctl). The
 * setter stores iff the signed value < 3 (the vendor's `slti 3`; it does NOT clamp or reject negatives), else -1. */
static int h_dls(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_DLS, o)) return 0;
	int v;
	if (oc_sscanf(a, "%d", &v) != 1) { sb_puts(o, U_DLS); return 0; }
	int e = 0;
	if (v < 3) oc_dbg_lvl = v; else e = -1;
	oc_err(o, e); oc_end(o); return 0;
}
static int h_dlg(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_DLG, o)) return 0;
	oc_err(o, 0); oc_d(o, "dbg_lvl", oc_dbg_lvl); oc_end(o); return 0;
}
/*@ calibration_ready (engine @0x4067d4): read 100-B goi struct (0x4064cc01); ready=1 iff the four u32 at byte
 * offsets 72/76/80/84 are all zero, else 0. */
static int h_cr(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_CR, o)) return 0;
	u8 b[100] = {0};
	int e = oc_iocmd(fd, FIO_OCAL_CAL_READY_GET, b, 100);
	u32 ready = 0;
	if (e == 0)
		ready = (get_be32(b + 72) == 0 && get_be32(b + 76) == 0 && get_be32(b + 80) == 0 && get_be32(b + 84) == 0) ? 1 : 0;
	else { oc_dbg(OC_ERR, "FIO_MPD_CFG_GET execution FAILED\n"); e = -1; }   /*@ @0x4067e8; ready unwritten (§G) */
	oc_err(o, e); oc_u(o, "ready", ready); oc_end(o); return 0;
}
/*@ mpd_cal_current_get / mpd_gain_get (engines @0x407468/@0x40a6bc): powerlevel<3 -> _IOWR size-5
 * {u32 BE powerlevel; u8 0}, read field0=buf[0], quality=buf[4]; ==3 -> _IOR size-1, quality forced 0; >=3(>3)
 * -> -22 with the reply fields UNWRITTEN (the vendor prints uninitialised stack there — not byte-reproducible in a
 * different binary, so pl>=4 is #CLONE-DELTA(ocal mpd get OOB arg) and is NOT driven by the harness; see §G). */
static int oc_mpd_get(int fd, const char *a, strbuf *o, const char *usage, u32 req5, u32 req1, const char *f0name,
                      const char *fail5, const char *fail1) {
	if (oc_help(a, usage, o)) return 0;
	unsigned char pl;
	if (oc_sscanf(a, "%bu", &pl) != 1) { sb_puts(o, usage); return 0; }
	u8 field0 = 0, quality = 0;
	int e;
	if (pl < 3) {
		u8 b[5]; set_be32(b, pl); b[4] = 0;
		e = oc_iocmd(fd, req5, b, 5);
		if (e) { oc_dbg(OC_ERR, "%s", fail5); e = -1; } else { field0 = b[0]; quality = b[4]; }
	} else if (pl == 3) {
		u8 b[1] = {0};
		e = oc_iocmd(fd, req1, b, 1);
		if (e) { oc_dbg(OC_ERR, "%s", fail1); e = -1; } else { field0 = b[0]; quality = 0; }
	} else {
		e = -22;   /* vendor leaves field0/quality unwritten here; we report 0 */ /*@ see §G */
	}
	oc_err(o, e); oc_u(o, f0name, field0); oc_u(o, "quality", quality); oc_end(o); return 0;
}
static int h_mccg(int fd, const char *a, strbuf *o) {
	return oc_mpd_get(fd, a, o, U_MCCG, FIO_OCAL_MPD_CAL_CUR_GET, FIO_OCAL_MPD_CAL_CUR_GET3, "cal_current",
	                  "CAL_MPD_CAL_CURRENT_GET FAILED\n", "CAL_MPD_DBG_CAL_CURRENT_GET FAILED\n");   /*@ @0x407468 */
}
static int h_mgg(int fd, const char *a, strbuf *o) {
	return oc_mpd_get(fd, a, o, U_MGG, FIO_OCAL_MPD_GAIN_GET, FIO_OCAL_MPD_GAIN_GET3, "tia_gain_selector",
	                  "CAL_MPD_GAIN_GET FAILED\n", "CAL_MPD_DBG_GAIN_GET FAILED\n");        /*@ @0x40a6bc */
}
/*@ clk_cfg_get (engine @0x406fc4): zero the 8-byte out struct, return -99 (clk cfg is unsupported on this optic). */
static int h_ccg(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CCG, o)) return 0;
	oc_err(o, -99); oc_u(o, "ref_clk_select", 0); oc_u(o, "ref_clk_freq", 0); oc_end(o); return 0;
}
/*@ clk_cfg_set (engine @0x406fd8): parse enum ref_clk_select + u32 ref_clk_freq, then return -99 unconditionally. */
static int h_ccs(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CCS, o)) return 0;
	unsigned int sel, freq;
	if (oc_sscanf(a, "%u %u", &sel, &freq) != 2) { sb_puts(o, U_CCS); return 0; }
	oc_err(o, -99); oc_end(o); return 0;
}
/*@ version_information_get (engine @0x40681c): ocal_version is the compile-time constant "7.5.1"; reply quotes it. */
static int h_vig(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_VIG, o)) return 0;
	oc_err(o, 0); sb_printf(o, "ocal_version=\"%s\" ", "7.5.1"); oc_end(o); return 0;
}
/*@ mpd_level_get (engine @0x40a37c): request 12 B {0; u32 BE tia_input at offset 4 (the jal-delay-slot store); 0};
 * ioctl 0xc00cd029; level_p0 = (int16_t)BE16(result[0]), level_p1 = (int16_t)BE16(result[2]); engine returns 0 on a
 * successful ioctl else -1 (fields left 0). reply is %hd (signed). */
static int h_mlg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_MLG, o)) return 0;
	unsigned int ti;
	if (oc_sscanf(a, "%u", &ti) != 1) { sb_puts(o, U_MLG); return 0; }
	u8 b[12] = {0};
	set_be32(b + 4, ti);
	int e = oc_iocmd(fd, FIO_OCAL_MPD_LEVEL_GET, b, 12);
	s32 p0 = 0, p1 = 0;
	if (e == 0) { p0 = (s16)get_be16(b + 0); p1 = (s16)get_be16(b + 2); }
	else oc_dbg(OC_ERR, "CAL_MPD_LEVEL_FIND FAILED\n");                  /*@ @0x40a3b8 */
	oc_err(o, e ? -1 : 0); oc_d(o, "level_p0", p0); oc_d(o, "level_p1", p1); oc_end(o); return 0;
}
/* popen + fread(want) as the vendor's three readers do: the command's stdout, at most `want` bytes, NUL-terminated.
 * Returns the byte count (0 = nothing read), or -1 when the reader could not be started (the vendor's popen() NULL). */
static long oc_popen_read(const char *cmd, char *out, u32 want) {
	const char *argv[] = { "/bin/sh", "-c", cmd, 0 };
	char big[1024];
	int st = 0;
	big[0] = 0;
	long n = proc_capture(argv, big, sizeof big, 5000, &st);
	/* popen() returns NULL only when its pipe or fork fails (no descriptor, no process, no memory); a shell that
	 * cannot be started is a stream that reads empty, a hung one (our deadline) whatever it wrote */
	if (n == -EMFILE || n == -ENFILE || n == -EAGAIN || n == -ENOMEM) { out[0] = 0; return -1; }
	if (n < 0) n = (long)strlen(big);
	if ((u32)n > want) n = (long)want;
	memcpy(out, big, (u32)n);
	out[n] = 0;
	return n;
}
/*@ uboot_get (@0x405a60): "fw_printenv <name> 2>&-", 146 bytes read, sscanf "%*[^=]=%64[^\n]" -> out (len bytes).
 * popen failure and an unmatched line print; an empty read returns -1 silently. */
static int oc_uboot_get(const char *name, char *out, u32 len) {
	char cmd[146], buf[147], val[65];
	snprintf(cmd, sizeof cmd, "fw_printenv %s 2>&-", name);
	long n = oc_popen_read(cmd, buf, 146);
	if (n < 0) { oc_dbg(OC_ERR, "uboot_get: popen() failed\n"); return -1; }
	if (n == 0) return -1;
	val[0] = 0;
	if (sscanf(buf, "%*[^=]=%64[^\n]", val) == 0) { oc_dbg(OC_ERR, "uboot_get: sscanf() failed\n"); return -1; }
	strncpy(out, val, len);                             /* strncpy, as the vendor: unterminated at exactly len */
	return 0;
}
/*@ image_version_get (@0x405b70): the Image Revision of the vendor's image_version (OMNG_VENDOR_IMAGE_VERSION), 64 bytes read, sscanf
 * "Image Revision %10[^\n]" -> out (10 bytes).
 * #CLONE-DELTA(ocal image revision): our image_version names the image ('MA5671A-openwrt', user 2026-10-13) and carries no
 * "Image Revision" line, so the vendor's read failed on every unit — and with it software_version_get and
 * calibration_data_version_set, the step that stamps a calibration into goi_config (W883 F-A, 2026-10-24). With no such
 * line, the image's revision is taken from /etc/peterpon_release (PETERPON_REVISION, 10 bytes as the vendor's field). */
static int oc_release_revision(char *out) {
	char v[64];
	if (!omng_release_get(OMNG_RELEASE, "PETERPON_REVISION", v, sizeof v) || !v[0]) return -1;
	size_t k = strlen(v);
	if (k > 10) k = 10;
	memcpy(out, v, k);
	return 0;
}
static int oc_image_version_get(char *out) {
	char buf[65], val[11] = {0};
	long n = oc_popen_read("cat " OMNG_VENDOR_IMAGE_VERSION " | grep -E -o 'Image Revision [^=]*'", buf, 64);
	if (n < 0) { oc_dbg(OC_ERR, "image_version_get: popen() failed\n"); return -1; }
	if (n == 0) return oc_release_revision(out);
	if (sscanf(buf, "Image Revision %10[^\n]", val) == 0) { oc_dbg(OC_ERR, "image_version_get scan failed\n"); return -1; }
	strncpy(out, val, 10);
	return 0;
}
/*@ calibration_status_get (engine @0x409d90): uboot_get("goi_calibrated", 12 bytes); a failure gives goi_calibrated 0
 * with errorcode 0; then sscanf "%d" — no conversion prints "...sscanf fail(<sscanf result>)" (no newline: the
 * vendor's text) and errorcode -1. */
static int h_csg(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CSG, o)) return 0;
	char buf[13] = {0};
	int goi = 0, err = 0;
	if (oc_uboot_get("goi_calibrated", buf, 12) == 0) {
		int r = sscanf(buf, "%d", &goi);
		if (r < 1) {
			oc_dbg(OC_ERR, "ocal_calibration_status_get: sscanf fail(%d)", r);
			err = -1;
		}
	}
	oc_err(o, err); oc_u(o, "goi_calibrated", (u32)goi); oc_end(o); return 0;
}
/*@ software_version_get (engine @0x40683c): os_version from "cat /proc/version" (64 bytes, sscanf "Linux version
 * %32[^ ]" -> "Linux_v%s"), then uboot_version (uboot_get "ver", 64), then image_version (image_version_get) — the
 * FIRST failure ends the verb with errorcode -1 and the vendor's "...(); errno %u" line (its value is the -1, printed
 * unsigned); the fields read before it are reported. Under the exec-diff /bin/sh stub the first popen is empty, so the
 * observable is errorcode -1, three empty fields and "os_version_get(); errno 4294967295". */
static int h_svg(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_SVG, o)) return 0;
	/* the vendor's 106-byte reply struct: uboot_version @0 (64, strncpy), image_version @64 (10, strncpy), os_version
	 * @74 (32) — a full-length strncpy leaves no NUL, so its "%s" runs on into the next field, as in the vendor */
	char rec[107] = {0}, buf[65], ver[33] = {0};
	char *uboot = rec, *image = rec + 64, *os = rec + 74;
	int err = 0;
	long n = oc_popen_read("cat /proc/version", buf, 64);
	bool os_ok = false;
	if (n < 0) oc_dbg(OC_ERR, "os_version_get: popen() failed\n");
	else if (n > 0) {
		if (sscanf(buf, "Linux version %32[^ ]", ver) == 0) oc_dbg(OC_ERR, "os_version_get: sscanf(); failed\n");
		else { snprintf(os, 32, "Linux_v%s", ver); os_ok = true; }
	}
	if (!os_ok) {
		oc_dbg(OC_ERR, "os_version_get(); errno %u\n", (unsigned)-1);
		err = -1;
	} else if (oc_uboot_get("ver", uboot, 64) != 0) {
		oc_dbg(OC_ERR, "uboot_get(); errno %u\n", (unsigned)-1);
		err = -1;
	} else if (oc_image_version_get(image) != 0) {
		oc_dbg(OC_ERR, "image_version_get(); errno %u\n", (unsigned)-1);
		err = -1;
	}
	oc_err(o, err);
	sb_printf(o, "uboot_version=\"%s\" image_version=\"%s\" os_version=\"%s\" ", uboot, image, os);
	oc_end(o); return 0;
}
/*@ calibration_status_set (engine @0x409cbc): the vendor sprintf("%d") the value then
 * fork()+execlp("fw_setenv","fw_setenv","goi_calibrated",valstr)+waitpid; returns -1 if the child's exec/exit failed.
 * #CLONE-DELTA(ocal mtd1 fail-close): FAIL-CLOSED per W523 — the env KEY is the hardcoded literal "goi_calibrated"
 * (never derived from input, so no credential key — nSerial/nPassword/ethaddr/goi_config — is ever reachable), and the
 * write is IN THIS PROCESS through omng_env.h's ONE write sequence (W1363, TASKS #792 X3: the credential guard, the
 * simulation, the tripwire, the MTD guard, the env-safety verdict — config_onu's, sfp_i2c's and the monitor's too; until
 * W1363 a spawn of the ABSOLUTE /usr/sbin/fw_setenv). The only variable is the numeric value. ocal's server is a module of
 * omci_ngd, a long-running daemon: "/usr/sbin/omng (deleted)" (an in-place upgrade of that file) is accepted by the MTD guard,
 * as for the EEPROM monitor beside it. The vendor's prints were about its fork / execlp / waitpid; ours names the refusal or
 * the failure, then the vendor's "...uboot_set fail(-1)" (no newline: the vendor's text) and errorcode -1. §G. */
int h_css(int fd, const char *a, strbuf *o) {         /* non-static: run by src/ocal/test/css_env_test.c on a file env */
	(void)fd;
	if (oc_help(a, U_CSS, o)) return 0;
	unsigned int v;
	if (oc_sscanf(a, "%u", &v) != 1) { sb_puts(o, U_CSS); return 0; }
	char valstr[16];
	snprintf(valstr, sizeof valstr, "%d", (int)v);           /* vendor sprintf is "%d" (signed) */
	const char *const names[1] = { "goi_calibrated" }, *vals[1] = { valstr };   /* the key is a LITERAL (fail-close) */
	struct omng_uenv x = { .mem = NULL, .lockfd = -1 };
	struct omng_uenv_wr w = { .mtd_switch = OCAL_MTD_WRITE, .accept_deleted = true };
	int r = omng_uenv_open(&x, NULL, NULL, OCAL_MTD_WRITE ? UENV_ALLOW_MTD_WRITE : 0, true, OMNG_UENV_RT_LOCK, "ocal");
	if (r) oc_dbg(OC_ERR, "uboot_set: the U-Boot environment cannot be read (error %d)\n", r);
	else if ((r = omng_uenv_write(&x, names, vals, 1, &w)) != 0)
		oc_dbg(OC_ERR, "uboot_set: the U-Boot environment was not written (%s, error %d)\n",
		       w.step == OMNG_UENV_WR_GUARD ? "credential guard" : w.step == OMNG_UENV_WR_FIT ? "does not fit"
		       : w.step == OMNG_UENV_WR_TRIPWIRE ? "tripwire"
		       /* constant-folded: the shipped server (OCAL_MTD_WRITE = 1) carries no copy of the switch-off text —
			* test-omci_ngd-gates asserts it, as test-monitor-gates does for the monitor */ /*@ W1368 */
		       : w.step == OMNG_UENV_WR_MTD && w.mtd_verdict == OMNG_MTD_SWITCH
		       ? (OCAL_MTD_WRITE ? "MTD guard" : "this build has MTD writes disabled")
		       : w.step == OMNG_UENV_WR_MTD ? "MTD guard"
		       : w.step == OMNG_UENV_WR_UNSAFE ? "not safe to write"
		       : w.step == OMNG_UENV_WR_REFUSED ? "it cannot be written" : "write failed", r);
	omng_uenv_release(&x);
	if (r) oc_dbg(OC_ERR, "ocal_calibration_status_set: uboot_set fail(%d)", -1);
	oc_err(o, r ? -1 : 0); oc_end(o); return 0;
}

/* ============================================================================ GROUP A handlers =============== */
/*@ bert_enable / bert_disable (helpers @0x405c40 / @0x405c78, shared with laser_get and the characterisation): the
 * driver's code, and on a failure the vendor's "%s:%d %s" line with its own function name and source line. */
int oc_bert_enable(int fd)
{
	int e = oc_iocmd(fd, FIO_OCAL_BERT_SET_IO1, 0, 0);
	if (e) oc_dbg(OC_ERR, "%s:%d %s", "bert_enable", 2062, "FIO_BERT_ENABLE_WITHOUT_CALIBRATION execution FAILED\n");
	return e;
}
int oc_bert_disable(int fd)
{
	u8 b[12] = {0};
	int e = oc_iocmd(fd, FIO_OCAL_BERT_GET, b, 12);
	if (e) {
		oc_dbg(OC_ERR, "%s:%d %s", "bert_disable", 2082, "BERT_STATUS_GET FAILED\n");
		return e;
	}
	if (get_be32(b + 0) != 1)
		return 0;
	e = oc_iocmd(fd, FIO_OCAL_BERT_SET_IO2, 0, 0);
	if (e) oc_dbg(OC_ERR, "%s:%d %s", "bert_disable", 2092, "FIO_BERT_DISABLE_WITHOUT_CALIBRATION FAILED\n");
	return e;
}
/*@ bert_set (engine @0x407574): bert_state = BE16(arg[0..1]); == 1 -> bert_enable, else bert_disable (BERT_GET 12 B;
 * its first word (BE32) == 1 -> _IO 0x2000cd0a). The engine returns -(helper != 0): 0 or -1 (DATA @0x407590-0x40759c;
 * ours returned 1 until W843). */
static int h_bs(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_BS, o)) return 0;
	unsigned short v;
	if (oc_sscanf(a, "%hu", &v) != 1) { sb_puts(o, U_BS); return 0; }
	int iret = (v == 1) ? oc_bert_enable(fd) : oc_bert_disable(fd);
	oc_err(o, iret ? -1 : 0); oc_end(o); return 0;
}
/*@ mpd_target_get (engine @0x409f0c): memset(out,0,9) then on powerlevel:
 *   <3  -> _IOWR 0xc014d01f (20 B); dref_p0=BE32(reply[8..11]), dref_p1=BE32(reply[12..15]), quality=reply[19].
 *   ==3 -> _IOR  0x4010d021 (16 B); same dref_p0/p1 offsets, quality forced 0.
 *   >3  -> -22, fields stay 0 (memset).
 * The <3 path's REQUEST has 16 uninitialised bytes in the vendor (only [0..3]=powerlevel is written, via the jal
 * delay slot); NOT byte-reproducible -> #CLONE-DELTA(ocal mpd_reg_get uninit request): ours zeroes req[4..19]
 * deterministically and the <3 path is NOT driven by the harness (§G). The ==3 and >3 paths are reproducible. */
static int h_mtg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_MTG, o)) return 0;
	unsigned int pl;
	if (oc_sscanf(a, "%u", &pl) != 1) { sb_puts(o, U_MTG); return 0; }
	s32 p0 = 0, p1 = 0; u32 q = 0; int e = 0;
	if (pl < 3) {
		u8 b[20] = {0}; set_be32(b, pl);           /*@ #CLONE-DELTA: req[4..19] zeroed (vendor leaks stack) — §G */
		e = oc_iocmd(fd, FIO_OCAL_MPD_REG_GET, b, 20);
		if (e == 0) { p0 = (s32)get_be32(b + 8); p1 = (s32)get_be32(b + 12); q = b[19]; }
		else { oc_dbg(OC_ERR, "CAL_MPD_REF_CODEWORD_GET FAILED\n"); e = -1; }          /*@ @0x409f9a */
	} else if (pl == 3) {
		u8 b[16] = {0};
		e = oc_iocmd(fd, FIO_OCAL_MPD_REG_GET3, b, 16);
		if (e == 0) { p0 = (s32)get_be32(b + 8); p1 = (s32)get_be32(b + 12); q = 0; }
		else { oc_dbg(OC_ERR, "CAL_MPD_DBG_REF_CODEWORD_GET FAILED\n"); e = -1; }
	} else {
		e = -22;
	}
	oc_err(o, e); oc_d(o, "dref_p0", p0); oc_d(o, "dref_p1", p1); oc_u(o, "quality", q); oc_end(o); return 0;
}
/*@ mpd_target_set (engine @0x409ddc) / mpd_gainref_set (engine @0x409ff4): GET-modify-SET over the shared reg struct.
 *   powerlevel<3  : GET _IOWR 0xc014d01f (20 B) then SET _IOW 0x8014d01e (20 B).
 *   powerlevel==3 : GET _IOR  0x4010d021 (16 B) then SET _IOW 0x8010d020 (16 B).
 *   powerlevel>3  : -22, no ioctl.
 * target_set SET = {GET[..], arg dref_p0, arg dref_p1}; gainref_set SET = {arg dcal_ref_p0, arg dcal_ref_p1, GET[..]}.
 * The <3 GET REQUEST has uninitialised bytes in the vendor -> the <3 path is #CLONE-DELTA / NOT driven (§G); the ==3
 * path (GET is a pure _IOR with no request payload, SET is built from the GET reply + args) is reproducible. */
static int h_mts(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_MTS, o)) return 0;
	unsigned int pl; int d0, d1;
	if (oc_sscanf(a, "%u %d %d", &pl, &d0, &d1) != 3) { sb_puts(o, U_MTS); return 0; }
	int e = 0;
	if (pl < 3) {
		u8 g[20] = {0}; set_be32(g, pl);           /*@ #CLONE-DELTA: GET req[4..19] zeroed (§G) */
		e = oc_iocmd(fd, FIO_OCAL_MPD_REG_GET, g, 20);
		if (e) oc_dbg(OC_ERR, "CAL_MPD_REF_CODEWORD_GET FAILED\n");                  /*@ @0x409eda / @0x40a0f2 */
		if (e == 0) {
			u8 s[20];
			set_be32(s, pl); set_be32(s + 4, get_be32(g + 0)); set_be32(s + 8, get_be32(g + 4));
			set_be32(s + 12, (u32)d0); set_be32(s + 16, (u32)d1);
			e = oc_iocmd(fd, FIO_OCAL_MPD_REG_SET, s, 20);
			if (e) oc_dbg(OC_ERR, "CAL_MPD_REF_CODEWORD_SET FAILED\n");
		}
		if (e) e = -1;
	} else if (pl == 3) {
		u8 g[16] = {0};
		e = oc_iocmd(fd, FIO_OCAL_MPD_REG_GET3, g, 16);
		if (e) oc_dbg(OC_ERR, "CAL_MPD_DBG_REF_CODEWORD_GET FAILED\n");
		if (e == 0) {
			u8 s[16];
			set_be32(s, get_be32(g + 0)); set_be32(s + 4, get_be32(g + 4));
			set_be32(s + 8, (u32)d0); set_be32(s + 12, (u32)d1);
			e = oc_iocmd(fd, FIO_OCAL_MPD_REG_SET3, s, 16);
			if (e) oc_dbg(OC_ERR, "CAL_MPD_DBG_REF_CODEWORD_SET FAILED\n");
		}
		if (e) e = -1;
	} else {
		e = -22;
	}
	oc_err(o, e); oc_end(o); return 0;
}
static int h_mgrs(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_MGRS, o)) return 0;
	unsigned int pl; int d0, d1;
	if (oc_sscanf(a, "%u %d %d", &pl, &d0, &d1) != 3) { sb_puts(o, U_MGRS); return 0; }
	int e = 0;
	if (pl < 3) {
		u8 g[20] = {0}; set_be32(g, pl);           /*@ #CLONE-DELTA: GET req[4..19] zeroed (§G) */
		e = oc_iocmd(fd, FIO_OCAL_MPD_REG_GET, g, 20);
		if (e) oc_dbg(OC_ERR, "CAL_MPD_REF_CODEWORD_GET FAILED\n");                  /*@ @0x409eda / @0x40a0f2 */
		if (e == 0) {
			u8 s[20];
			set_be32(s, pl); set_be32(s + 4, (u32)d0); set_be32(s + 8, (u32)d1);
			set_be32(s + 12, get_be32(g + 8)); set_be32(s + 16, get_be32(g + 12));
			e = oc_iocmd(fd, FIO_OCAL_MPD_REG_SET, s, 20);
			if (e) oc_dbg(OC_ERR, "CAL_MPD_REF_CODEWORD_SET FAILED\n");
		}
		if (e) e = -1;
	} else if (pl == 3) {
		u8 g[16] = {0};
		e = oc_iocmd(fd, FIO_OCAL_MPD_REG_GET3, g, 16);
		if (e) oc_dbg(OC_ERR, "CAL_MPD_DBG_REF_CODEWORD_GET FAILED\n");
		if (e == 0) {
			u8 s[16];
			set_be32(s, (u32)d0); set_be32(s + 4, (u32)d1);
			set_be32(s + 8, get_be32(g + 8)); set_be32(s + 12, get_be32(g + 12));
			e = oc_iocmd(fd, FIO_OCAL_MPD_REG_SET3, s, 16);
			if (e) oc_dbg(OC_ERR, "CAL_MPD_DBG_REF_CODEWORD_SET FAILED\n");
		}
		if (e) e = -1;
	} else {
		e = -22;
	}
	oc_err(o, e); oc_end(o); return 0;
}
/*@ current_level_get (engine @0x40a3e4, re-derived W835 from mips16_dis + the PLT: __floatsisf / __addsf3 / __divsf3 /
 * __extendsfdf2 / __adddf3 / __fixdfsi / __fixsfsi). FIVE reads of the 12-B request {0; u32 BE tia_input @4; u32 BE burst
 * @8} (_IOWR 0xc00cd029); an ioctl error returns -1 at once with both levels 0 (the out bytes are cleared first). Per
 * channel (s16 @0 = level_p0, @2 = level_p1) a float sum starts at 0.0f: a sample in -32699..32699 is ADDED while no
 * out-of-range sample has been seen; an out-of-range sample REPLACES the sum and stops the adding (so the last of them
 * wins). The level is __fixdfsi((double)(sum / 5.0f) + 0.5) — truncation, so a mean of -2.4 gives -1 — or, after an
 * out-of-range sample, __fixsfsi(sum) = that sample. */
static s32 clg_level(float sum, bool in_range)
{
	return in_range ? (s16)(int)((double)(sum / 5.0f) + 0.5) : (s16)(int)sum;
}

static int h_clg(int fd, const char *a, strbuf *o) {
	if (oc_help(a, U_CLG, o)) return 0;
	unsigned int ti, burst;
	if (oc_sscanf(a, "%u %u", &ti, &burst) != 2) { sb_puts(o, U_CLG); return 0; }
	float sum[2] = { 0.0f, 0.0f };
	bool in_range[2] = { true, true };
	for (int i = 0; i < 5; i++) {
		u8 b[12] = {0};
		set_be32(b + 4, ti); set_be32(b + 8, burst);
		if (oc_iocmd(fd, FIO_OCAL_MPD_LEVEL_GET, b, 12) != 0) {
			oc_dbg(OC_ERR, "CAL_MPD_LEVEL_FIND FAILED\n");                          /*@ @0x40a44e */
			oc_err(o, -1); oc_d(o, "level_p0", 0); oc_d(o, "level_p1", 0); oc_end(o); return 0;
		}
		for (int c = 0; c < 2; c++) {
			s16 v = (s16)get_be16(b + ((u32)c * 2));
			if (v < -32699 || v > 32699) { sum[c] = (float)v; in_range[c] = false; }
			else if (in_range[c]) sum[c] += (float)v;
		}
	}
	oc_err(o, 0);
	oc_d(o, "level_p0", clg_level(sum[0], in_range[0]));
	oc_d(o, "level_p1", clg_level(sum[1], in_range[1]));
	oc_end(o); return 0;
}

/* ============================================================================ GROUP C handlers (uci) ========= */
/* The cfg_* verbs and the calibration-data version: two readers, as in the vendor — its OWN goi loader (ocal_goi.c:
 * cfg_get, cfg_next_get, cal_data_version_get — goi_defaults and/or goi_config, its lines on stderr) and libuci for the
 * writes (cfg_set and cal_data_version_set through oc_cfg_set: ucf, libuci's file format and export form). */

/*@ cfg_get (engine @0x406d20 -> @0x40f2c0, W845): the vendor's own loader (ocal_goi.c, flag 1) reads goi_defaults, then
 * goi_config over it, then the laser age as "LaserAge" — so a key of goi_config wins over goi_defaults' — reporting on
 * STDERR as it goes ("Can't read default GOI config from ...", "goi_config_load error -1", "<file>: ignoring line ...",
 * "Can't read laser age, assuming 0"); the option "sec.opt" is looked up in that table. A miss prints the vendor's
 * "Config value get error" and returns -1. (Until W845 ours read goi_defaults alone through ucf and printed none of the
 * stderr lines.) ⚠ The vendor copies name and value with strncpy(…, 64) into adjacent 64-byte fields, so a name of 64+
 * characters reaches its reply unterminated, running into the value; ours reports the whole name (§G). */
int oc_cfg_get(const char *name, char *oname, u32 ocap, char *oval, u32 vcap)
{
	if (ocap) oname[0] = 0;
	if (vcap) oval[0] = 0;
	char *v = og_load_get(name);
	if (!v) {
		oc_dbg(OC_ERR, "Config value get error\n");                       /*@ @0x406d4c */
		return -1;
	}
	strlcpy(oname, name, ocap);
	strlcpy(oval, v, vcap);
	free(v);
	return 0;
}
/*@ cfg_value_get (engine @0x406d7c): a name of 65+ characters is refused ("Param length exceeded"), a missing option
 * reported ("UCI configuration read FAILED"), and the value sscanf'd with `fmt` into `out` — a scan that assigns
 * nothing (0 or EOF) is refused too ("Param string parsing FAILED"). Each refusal returns -1. */
int oc_cfg_value_get(const char *name, const char *fmt, void *out)
{
	u32 len = (u32)strlen(name);
	if (len >= 65) {
		oc_dbg(OC_ERR, "Param length exceeded %d\n", (int)len);
		return -1;
	}
	char oname[65], oval[65];
	if (oc_cfg_get(name, oname, sizeof oname, oval, sizeof oval) != 0) {
		oc_dbg(OC_ERR, "UCI configuration read FAILED: param. name %s\n", name);
		return -1;
	}
	int n = sscanf(oval, fmt, out);
	if (n == 0 || n == EOF) {
		oc_dbg(OC_ERR, "Param string parsing FAILED: %s of type %s\n", oval, fmt);
		return -1;
	}
	return 0;
}
static int h_cfgg(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CFGG, o)) return 0;
	char name[128];
	/* ⚠ %127s, not lib_cli's unbounded %s: the rest-of-line reaches here uncapped from a 0777 cmd FIFO (OC_REQ_MAX
	 * 64000), so a bare %s into this 128-byte stack buffer is a reachable overflow — fix, don't copy (CLAUDE.md). */
	if (oc_sscanf(a, "%127s", name) != 1) { sb_puts(o, U_CFGG); return 0; }
	char oname[128], oval[128];
	int err = oc_cfg_get(name, oname, sizeof oname, oval, sizeof oval);
	sb_printf(o, "errorcode=%d name=\"%s\" value=\"%s\" ", err, oname, oval);
	oc_end(o); return 0;
}
/*@ one version field of the calibration text (@0x409b44): after `key`, up to 10 of "0123456789." — found when 5 or more */
static bool oc_cdv_find(const char *text, const char *key, char *out)
{
	const char *p = strstr(text, key);
	if (!p || sscanf(p + strlen(key), "%10[0123456789.]", out) != 1) return false;
	return strlen(out) >= 5;
}
/*@ cal_data_version_get (engine @0x409b80, W845): global.CalibrationTimestamp through cfg_get (goi_defaults, then
 * goi_config over it; a failure prints "ocal_calibration_data_version_get: ocal_cfg_get fail(%d)" and answers -1 with
 * every field empty). The timestamp: "%4u-%2u-%2uT%2u:%2u" re-printed "%04u-%02u-%02uT%02u:%02u", else "unknown". The
 * versions (each "0123456789." characters, 5 or more, else "unknown"): with an "OCAL V" in the text, ocal = after it,
 * script = after "script V", fw = after "FW V" (a short / missing one "unknown"); without, the older layout: fw
 * "unknown", ocal after "OCAL", script after the first "V". (Until W845 only the failed read was reproduced.) */
static int h_cdvg(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CDVG, o)) return 0;
	char ts[32] = {0}, csv[16] = {0}, ov[16] = {0}, fw[16] = {0};
	char oname[65], oval[65];
	int err = oc_cfg_get("global.CalibrationTimestamp", oname, sizeof oname, oval, sizeof oval);
	if (err) {                                                                  /*@ @0x409bd4 */
		oc_dbg(OC_ERR, "ocal_calibration_data_version_get: ocal_cfg_get fail(%d)\n", err);
		err = -1;
	} else {
		unsigned y, mo, d, h, mi;
		if (sscanf(oval, "%4u-%2u-%2uT%2u:%2u", &y, &mo, &d, &h, &mi) == 5)
			snprintf(ts, sizeof ts, "%04u-%02u-%02uT%02u:%02u", y, mo, d, h, mi);
		else
			strcpy(ts, "unknown");
		if (oc_cdv_find(oval, "OCAL V", ov)) {
			if (!oc_cdv_find(oval, "script V", csv)) strcpy(csv, "unknown");
			if (!oc_cdv_find(oval, "FW V", fw)) strcpy(fw, "unknown");
		} else {
			strcpy(fw, "unknown");
			if (!oc_cdv_find(oval, "OCAL", ov)) strcpy(ov, "unknown");
			if (!oc_cdv_find(oval, "V", csv)) strcpy(csv, "unknown");
		}
	}
	sb_printf(o, "errorcode=%d timestamp=%s cal_script_ver=%s ocal_ver=%s fw_ver=%s ", err, ts, csv, ov, fw);
	oc_end(o); return 0;
}
/*@ cfg_next_get (engine @0x406f44 -> helper @0x40f38c, W845): the vendor parses ONE file — goi_config (default_cfg 0) or
 * goi_defaults (any other) — with its own parser in the ORDERED mode (ocal_goi.c: every option pushed at the head of one
 * list, so the list runs the file BACKWARDS; a repeated key keeps its first place and takes the last value); an
 * unreadable file prints "Can't read GOI config from '<file>'" on stderr and leaves the list empty. If the cursor names
 * an entry, the NEXT one in the list is returned (the option written before it in the file); a cursor that names none
 * returns the HEAD (the file's last option); nothing left (an empty list, or the cursor on the file's first option) is
 * errorcode 1. (Until W845 ours walked the file forwards — invisible on a one-option file.) */
static int h_cng(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CNG, o)) return 0;
	unsigned int def; char cursor[128];
	/* ⚠ %127s, not lib_cli's unbounded %s — same reachable-overflow fix as h_cfgg above. */
	if (oc_sscanf(a, "%u %127s", &def, cursor) != 2) { sb_puts(o, U_CNG); return 0; }
	char oname[128] = {0}, oval[128] = {0};
	struct og_tab t;
	memset(&t, 0, sizeof t);
	const char *path = def ? OG_DEFAULTS : OG_CONFIG;
	if (og_parse(path, &t, true) != 0)
		og_err("Can't read GOI config from '%s'\n", path);
	const struct og_ent *e = t.b[0];
	while (e && strcmp(e->key, cursor) != 0) e = e->next;
	e = e ? e->next : t.b[0];
	int code = 1;                                    /* the helper's -2 (nothing to return) -> errorcode 1 */
	if (e) {
		strlcpy(oname, e->key, sizeof oname);
		strlcpy(oval, e->val, sizeof oval);
		code = 0;
	}
	og_free(&t);
	sb_printf(o, "errorcode=%d name=\"%s\" value=\"%s\" ", code, oname, oval);
	oc_end(o); return 0;
}
/*@ cfg_set (engine @0x406e44, W843 + W845): libuci on "/etc/config/goi_config.<name>=<value>" — uci_lookup_ptr (a name uci
 * cannot parse, or a goi_config it cannot load: ":1863 UCI option lookup FAILED"), uci_set — an empty value is
 * uci_delete instead (":1871 UCI option value delete FAILED") — (":1878 UCI option value set FAILED": libuci refuses an
 * option of a section that does not exist, and a section type it does not accept), uci_save (":1886 …") and uci_commit
 * (":1893 UCI configuration commit FAILED"); each line is "ocal_cfg_set:<line> <text>". A name without an option part
 * is uci's "pkg.sec=type": the section created or retyped (DATA, W843: "ocalcfgs nodot 5" writes `config 5 'nodot'`).
 * ucf_commit_ops writes libuci's export form. 0 / -1. Shared by ocalcfgs and ocal_calibration_data_version_set; until
 * W845 an option of a missing section was reported at the commit (:1893). */
static u8 g_cfgs_arena[128 * 1024];
static int oc_cfg_set(const char *name_in, const char *value)
{
	char name[128];
	strlcpy(name, name_in, sizeof name);
	char *dot = strchr(name, '.');
	const char *sec = name, *opt = 0;
	if (dot) { *dot = 0; opt = dot + 1; }
	struct ucf_big b = {0}; struct arena ar; ucf_pkg p;
	bool loaded = ucf_load_grow(&p, &ar, "goi_config", 0, &b) == 0;
	bool has_sec = loaded && ucf_find_sec(&p, sec);
	ucf_big_free(&b);
	if (!loaded || !ucf_valid_name(sec) || (opt && !ucf_valid_name(opt))) {
		oc_dbg(OC_ERR, "%s:%d %s", "ocal_cfg_set", 1863, "UCI option lookup FAILED\n");
		return -1;
	}
	if (opt && !has_sec) {
		oc_dbg(OC_ERR, "%s:%d %s", "ocal_cfg_set", value[0] ? 1878 : 1871,
		       value[0] ? "UCI option value set FAILED\n" : "UCI option value delete FAILED\n");
		return -1;
	}
	struct ucf_op ops[1] = { { value[0] ? UCF_SET : UCF_DELETE, sec, opt, value } };
	arena_init(&ar, g_cfgs_arena, sizeof g_cfgs_arena);
	bool changed = false;
	if (ucf_commit_ops("goi_config", ops, 1, 0, &ar, &changed) >= 0) return 0;
	if (!opt) oc_dbg(OC_ERR, "%s:%d %s", "ocal_cfg_set", value[0] ? 1878 : 1871,
	                 value[0] ? "UCI option value set FAILED\n" : "UCI option value delete FAILED\n");
	else oc_dbg(OC_ERR, "%s:%d %s", "ocal_cfg_set", 1893, "UCI configuration commit FAILED\n");
	return -1;
}
/* ocal_cfg_set: parse "%64s %64[^\n]" (name value), then oc_cfg_set. */
static int h_cfgs(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CFGS, o)) return 0;
	char name[128] = {0}, value[128] = {0};
	if (oc_sscanf(a, "%64s %64[^\n]", name, value) != 2) { sb_puts(o, U_CFGS); return 0; }
	oc_err(o, oc_cfg_set(name, value)); oc_end(o); return 0;
}
/*@ cal_data_version_set (engine @0x409a40, W845): check the timestamp ("%4u-%2u-%2uT%2u:%2u", exactly 16 characters) and
 * the script version ("%3u.%3u.%3u") — a bad one is printed ("wrong timestamp value format(%s)", "wrong calibration
 * script version value format") and LEFT OUT, not refused — then read the image version (image_version_get @0x405b70;
 * a failure prints "image_version_get(); errno %u" with its code and ends the verb with -1), compose
 * "<timestamp>; script V<version>; OCAL V7.5.1; FW V<image>" (the parts of a bad field omitted) and cfg_set it as
 * global.CalibrationTimestamp ("ocal_calibration_data_version_set: cal_cfg_set fail(%d)", -1, when that fails). (The
 * vendor's "sprintf fail(%d)" cannot happen: its sprintf has no failing input.) */
static int h_cdvs(int fd, const char *a, strbuf *o) {
	(void)fd;
	if (oc_help(a, U_CDVS, o)) return 0;
	char ts[32] = {0}, csv[16] = {0};
	if (oc_sscanf(a, "%16s %10s", ts, csv) != 2) { sb_puts(o, U_CDVS); return 0; }
	unsigned d0, d1, d2, d3, d4;
	bool ok_ts = sscanf(ts, "%4u-%2u-%2uT%2u:%2u", &d0, &d1, &d2, &d3, &d4) == 5 && strlen(ts) == 16;
	if (!ok_ts) oc_dbg(OC_ERR, "wrong timestamp value format(%s)\n", ts);
	bool ok_v = sscanf(csv, "%3u.%3u.%3u", &d0, &d1, &d2) == 3;
	if (!ok_v) oc_dbg(OC_ERR, "wrong calibration script version value format\n");
	char image[11] = {0};
	int err = 0;
	if (oc_image_version_get(image) != 0) {
		oc_dbg(OC_ERR, "image_version_get(); errno %u\n", (unsigned)-1);
		err = -1;
	} else {
		char val[160];
		snprintf(val, sizeof val, "%s%s%s%s%sOCAL V%s; FW V%s", ok_ts ? ts : "", ok_ts ? "; " : "",
		         ok_v ? "script V" : "", ok_v ? csv : "", ok_v ? "; " : "", "7.5.1", image);
		int r = oc_cfg_set("global.CalibrationTimestamp", val);
		if (r != 0) {
			oc_dbg(OC_ERR, "ocal_calibration_data_version_set: cal_cfg_set fail(%d)\n", r);
			err = -1;
		}
	}
	oc_err(o, err); oc_end(o); return 0;
}

/* ============================================================================ the 77-verb table =============== */
/* sh, lo, fn (0 = not-yet-ported; listed so `help` is faithful), usage (0 = none). TIER 1 rows carry fn+usage. */
static const struct oc_verb OC_VERBS[] = {
	{ "ocalabg", "ocal_apd_break_get", h_abg, U_ABG },
	{ "ocalacg", "ocal_apd_current_get", h_acg, U_ACG },
	{ "ocaladg", "ocal_apd_dark_get", h_adg, U_ADG },
	{ "ocalaisg", "ocal_actual_ith_se_get", h_aisg, U_AISG },
	{ "ocalalg", "ocal_apd_leak_get", h_alg, U_ALG },
	{ "ocalbg", "ocal_bert_get", h_bg, U_BG },
	{ "ocalblg", "ocal_bosa_loopmode_get", h_blg, U_BLG },
	{ "ocalbls", "ocal_bosa_loopmode_set", h_bls, U_BLS },
	{ "ocalbmg", "ocal_bert_mode_get", h_bmg, U_BMG },
	{ "ocalbms", "ocal_bert_mode_set", h_bms, U_BMS },
	{ "ocalbrs", "ocal_bosa_rx_set", h_brs, U_BRS },
	{ "ocalbs", "ocal_bert_set", h_bs, U_BS },
	{ "ocalccg", "ocal_clk_cfg_get", h_ccg, U_CCG },
	{ "ocalccs", "ocal_clk_cfg_set", h_ccs, U_CCS },
	{ "ocalcdvg", "ocal_calibration_data_version_get", h_cdvg, U_CDVG },
	{ "ocalcdvs", "ocal_calibration_data_version_set", h_cdvs, U_CDVS },
	{ "ocalcfgg", "ocal_cfg_get", h_cfgg, U_CFGG },
	{ "ocalcfgs", "ocal_cfg_set", h_cfgs, U_CFGS },
	{ "ocalcfrg", "ocal_cfratio_get", h_cfrg, U_CFRG },
	{ "ocalclg", "ocal_current_level_get", h_clg, U_CLG },
	{ "ocalclkg", "ocal_clk_get", h_clkg, U_CLKG },
	{ "ocalcng", "ocal_cfg_next_get", h_cng, U_CNG },
	{ "ocalcr", "ocal_calibration_ready", h_cr, U_CR },
	{ "ocalcs", "ocal_clk_set", h_cs, U_CS },
	{ "ocalcsg", "ocal_calibration_status_get", h_csg, U_CSG },
	{ "ocalcss", "ocal_calibration_status_set", h_css, U_CSS },
	{ "ocaldad", "ocal_dcdc_apd_disable", h_dad, U_DAD },
	{ "ocaldae", "ocal_dcdc_apd_enable", h_dae, U_DAE },
	{ "ocalde", "ocal_debug_enable", h_de, U_DE },
	{ "ocaldlg", "ocal_dbg_lvl_get", h_dlg, U_DLG },
	{ "ocaldls", "ocal_dbg_lvl_set", h_dls, U_DLS },
	{ "ocalftr", "ocal_factor_table_read", h_ftr, U_FTR },
	{ "ocalftw", "ocal_factor_table_write", h_ftw, U_FTW },
	{ "ocalgrg", "ocal_goi_ranges_get", h_grg, U_GRG },
	{ "ocallag", "ocal_laser_age_get", h_lag, U_LAG },
	{ "ocallas", "ocal_laser_age_set", h_las, U_LAS },
	{ "ocallcg", "ocal_laser_current_get", h_lcg, U_LCG },
	{ "ocallcs", "ocal_laser_current_set", h_lcs, U_LCS },
	{ "ocallg", "ocal_laser_get", h_lg, U_LG },
	{ "ocallted", "ocal_laserref_table_entry_delete", h_lted, U_LTED },
	{ "ocalltei", "ocal_laserref_table_entry_init", h_ltei, U_LTEI },
	{ "ocallter", "ocal_laserref_table_entry_read", h_lter, U_LTER },
	{ "ocalltew", "ocal_laserref_table_entry_write", h_ltew, U_LTEW },
	{ "ocalltg", "ocal_laser_thr_get", h_ltg, U_LTG },
	{ "ocallti", "ocal_laserref_table_init", h_lti, U_LTI },
	{ "ocalltr", "ocal_laserref_table_read", h_ltr, U_LTR },
	{ "ocallts", "ocal_laserref_table_size", h_lts, U_LTS },
	{ "ocalltw", "ocal_laserref_table_write", h_ltw, U_LTW },
	{ "ocalmccg", "ocal_mpd_cal_current_get", h_mccg, U_MCCG },
	{ "ocalmccs", "ocal_mpd_cal_current_set", h_mccs, U_MCCS },
	{ "ocalmcg", "ocal_mpd_characteristic_get", h_mcg, U_MCG },
	{ "ocalmgf", "ocal_mpd_gain_find", h_mgf, U_MGF },
	{ "ocalmgg", "ocal_mpd_gain_get", h_mgg, U_MGG },
	{ "ocalmgrs", "ocal_mpd_gainref_set", h_mgrs, U_MGRS },
	{ "ocalmgs", "ocal_mpd_gain_set", h_mgs, U_MGS },
	{ "ocalmlg", "ocal_mpd_level_get", h_mlg, U_MLG },
	{ "ocalmof", "ocal_mpd_offset_find", h_mof, U_MOF },
	{ "ocalmtg", "ocal_mpd_target_get", h_mtg, U_MTG },
	{ "ocalmts", "ocal_mpd_target_set", h_mts, U_MTS },
	{ "ocalodi", "ocal_optic_drv_init", h_odi, U_ODI },
	{ "ocalracg", "ocal_rssi_1490_av_current_get", h_racg, U_RACG },
	{ "ocalsvg", "ocal_software_version_get", h_svg, U_SVG },
	{ "ocaltg", "ocal_laser_temperature_get", h_tg, U_TG },
	{ "ocaltgg", "ocal_tia_gain_get", h_tgg, U_TGG },
	{ "ocaltgs", "ocal_tia_gain_set", h_tgs, U_TGS },
	{ "ocaltlg", "ocal_target_level_get", h_tlg, U_TLG },
	{ "ocaltrg", "ocal_tscal_ref_get", h_trg, U_TRG },
	{ "ocalttr", "ocal_temptrans_table_read", h_ttr, U_TTR },
	{ "ocalttw", "ocal_temptrans_table_write", h_ttw, U_TTW },
	{ "ocalvted", "ocal_vapd_table_entry_delete", h_vted, U_VTED },
	{ "ocalvter", "ocal_vapd_table_entry_read", h_vter, U_VTER },
	{ "ocalvtew", "ocal_vapd_table_entry_write", h_vtew, U_VTEW },   /* help listing has NO cli_ prefix (DATA); its -h usage DOES */
	{ "ocalvti", "ocal_vapd_table_init", h_vti, U_VTI },
	{ "ocalvtr", "ocal_vapd_table_read", h_vtr, U_VTR },
	{ "ocalvts", "ocal_vapd_table_size", h_vts, U_VTS },
	{ "ocalvtw", "ocal_vapd_table_write", h_vtw, U_VTW },
	{ "vig", "version_information_get", h_vig, U_VIG },
};

/* --------------------------------------------------------------- built-ins: help / quit / what --------------- */
/* `what` prints lib_cli's OWN built-in version banner (DATA: libcli.so.1.0.0 @file 21124, confirmed on the harness
 * ack axis), NOT the SCCS @(#) what-string baked into the ocal ELF (@file 68716) — that is a different thing the
 * interactive `what` command does not emit. */
static const char *const WHAT_STR = "CLI Library, Version 2.7.2.";

/* cli_core's help listing, re-derived from the vendor daemon's `help` output (DATA): the 77 verbs in the misc group
 * (sorted as OC_VERBS already is) then the three built-ins. Row format "   %-14s %s\n" with arg "<short>,". */
static void builtin_help(strbuf *o)
{
	sb_puts(o, "== Group: <CLI commands (misc)> ===\n");
	for (int i = 0; i < (int)ARRAY_LEN(OC_VERBS); i++) {
		char sc[32];
		snprintf(sc, sizeof sc, "%s,", OC_VERBS[i].sh);
		sb_printf(o, "   %-14s %s\n", sc, OC_VERBS[i].lo);
	}
	sb_puts(o, "== Group: <CLI built-in commands> ===\n");
	sb_printf(o, "   %-14s %s\n", "help,", "Help");
	sb_printf(o, "   %-14s %s\n", "quit,", "Quit");
	sb_printf(o, "   %-14s %s\n", "what,", "what_string");
}

/* ----------------------------------------------------------------------------- dispatch ---------------------- */
static const struct oc_verb *find_verb(const char *name)
{
	for (int i = 0; i < (int)ARRAY_LEN(OC_VERBS); i++)
		if (str_eq(name, OC_VERBS[i].sh) || str_eq(name, OC_VERBS[i].lo))
			return &OC_VERBS[i];
	return 0;
}

/* run ONE command line: name = first whitespace-delimited token; args = the rest (strtok_r semantics). true = it was `quit`:
 * lib_cli's built-in prints nothing and ends the server (its exit callback; ocal_server.c), the request's later lines not run
 * (lib_cli's pipe_exec: "quit was found, ignore following commands") */
static bool dispatch_line(int fd, char *line, strbuf *out)
{
	char *p = line;
	while (*p == ' ' || *p == '\t') p++;
	if (*p == 0) return false;                     /* empty line: lib_cli runs `help` for an empty name — but an
	                                                * all-whitespace line after tokenising yields no name; skip. */
	char *name = p;
	while (*p && *p != ' ' && *p != '\t') p++;
	char *args = 0;
	if (*p) { *p = 0; args = p + 1; }              /* args = immediately after the single delimiter (strtok_r) */
	else args = p;                                 /* no args: point at the terminating NUL */

	if (str_eq(name, "help")) { builtin_help(out); return false; }
	if (str_eq(name, "what")) { sb_printf(out, "%s\n", WHAT_STR); return false; }
	if (str_eq(name, "quit")) { oc_server_quit(); return true; }

	const struct oc_verb *v = find_verb(name);
	if (v && v->fn) { v->fn(fd, args, out); return false; }
	sb_puts(out, "errorcode=-1 (unknown command)\n");
	return false;
}

/*@ #CLONE-DELTA(ocal dispatch lock) (§G): the three pipe threads share ONE /dev/optic0 descriptor, and mod_optic's ioctl takes
 * no lock of its own (7.5.1's neither), so two commands on two pipes could interleave in the driver's per-descriptor buffer
 * and one client read the other's answer. One command runs at a time, whichever pipe it came on — its ioctls, its file writes
 * and the handlers' static state with it. */
static pthread_mutex_t oc_cmd_lock = PTHREAD_MUTEX_INITIALIZER;

void oc_dispatch(int fd, char *reqbuf, strbuf *out)
{
	/*@ several commands per request, '\n'-separated, executed in order into ONE reply (SPEC_PIPES §1.2). */
	char *s = reqbuf;
	while (*s) {
		char *nl = s;
		while (*nl && *nl != '\n') nl++;
		bool more = (*nl == '\n');
		if (more) *nl = 0;
		pthread_mutex_lock(&oc_cmd_lock);
		bool quit = dispatch_line(fd, s, out);
		pthread_mutex_unlock(&oc_cmd_lock);
		if (quit || !more) break;
		s = nl + 1;
	}
}

/* ------------------------------------------------------------------------------- the server ------------------ */
/* the server is a MODULE of omci_ngd (src/omci_ngd/ngd_mod.h), run on the module's thread: the vendor
 * main's open("/dev/optic0") and its three pipes (oc_server_run: its threads block in open(); the process's end ends them, as
 * SIGTERM ended the vendor's — measured rc 143). A client's `quit` ends the server; the handle is closed and 0 returned, as the
 * vendor's main did once cli_dummy_if_start returned: the module ends, omci_ngd goes on. The command line
 * that started it until then is ocal_main.c. */ /*@ W933 (TASKS #657 C6); W793 §2; W1436 */
int ocal_module_run(int ctl)
{
	(void)ctl;                                     /* the vendor's server took no signal but its end */
	int fd = open(GPON_OPTIC_DEV, O_RDWR | O_CLOEXEC, 0644);
	if (fd < 0) {
		oc_out(stderr, "Can't open %s\n", GPON_OPTIC_DEV);
		return 1;
	}
	oc_server_run(fd, "ocal", 3);                  /* until `quit` */
	close(fd);
	return 0;
}
