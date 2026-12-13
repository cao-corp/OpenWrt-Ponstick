/* SPDX-License-Identifier: GPL-2.0-only */
/*@ goi_decode.c — `omng goi_decode [--env | --file PATH | --rootfs] [--root DIR] [--env-config PATH] [--no-live]`
 * (TASKS #539, port_scoping/a4_specs/W630_goi_config_decode.md): this unit's optical calibration (the U-Boot variable
 * goi_config) decoded the way stock `optic config_apply` consumes it, as ONE JSON document (schema goi_decode/1) on stdout.
 *
 * Sources: --env (default) THIS unit's own calibration where its board keeps it (W1434 ZA, src/common/omng_board.h cal_*):
 * the U-Boot environment through uenv (read-only: no work buffer, no write flag; it takes fw_printenv's lock like
 * fw_printenv) — when the env holds no goi_config the rootfs copy is used (source "rootfs") —, or, on a board whose row names
 * a calibration RECORD (T&W's SECTION_EGIS), that record, read-only, through the bring-up's own reader (co_goirec.h: what
 * config_onu boot's step R extracts; source "record"; a record that yields nothing is an error naming why, never the rootfs
 * copy, which then is not this unit's calibration);
 * --file PATH a file holding the value (the bare value or fw_printenv's "goi_config=…" line); --rootfs the files
 * recover_goi.sh extracted (<root>/etc/config/goi_config, <root>/etc/optic/…). Always read from <root> (default /):
 * etc/config/goi_defaults, the two tables the archive does not carry (rssi1490_corr, text_corr), and — unless --no-live —
 * proc/driver/optic/temptable (the driver's per-Kelvin table). With --root / and not --no-live it also asks the driver for
 * its receiver configuration (FIO_BOSA_RX_CFG_GET 0x4016cf01, a GETTER: oracle bosa_rx_cfg_get @0xece8 only loads).
 * READ-ONLY by construction: no env write, no setter, no file written; stdout only. When the rootfs's bring-up runs
 * `goi_normalise --bind` (TASKS #544, W645: <root>/etc/init.d/gpon — config_onu boot's step O — or an older image's optic.sh that
 * carries the call) the document models its goi_defaults copy ("normaliser" block).
 * ⛔ The document is NEVER written under /var/run/omci-ng (it carries this unit's calibration): the rpcd method hands it to
 * LuCI on demand only (D12: shown on the unit, never exported without consent).
 * rc: 0 a document was printed (it may carry errors) · 1 it could not be rendered · 2 usage. */
#include "gd.h"
#include "omng_board.h"
#include "co_goirec.h"
#include "uenv/uenv.h"
#include "omng_env.h"
#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define VAL_CAP   (CO_GOI_VALUE_MAX + 64)
#define DEF_CAP   (32 * 1024)
#define TAB_CAP   (16 * 1024)
#define PROC_CAP  (128 * 1024)
#define OUT_CAP   (512 * 1024)
#define ARENA_CAP (96 * 1024)

static char g_val[VAL_CAP], g_cfg[TAB_CAP], g_def[DEF_CAP], g_age[64], g_tab[5][TAB_CAP], g_proc[PROC_CAP], g_out[OUT_CAP];
static char g_def_board[DEF_CAP + 2048];
static u8 g_arena_mem[ARENA_CAP];
static struct co_goi g_goi;
static struct gd_tab g_tab_merged;
static u8 g_rec[CO_GOIREC_REC_MAX];
static struct co_goirec g_gr;
static struct co_goi g_rec_goi;                              /* the record's five files, as the archive gd_render reads */
static char g_rec_why[256];

/*@ W1434 ZA: this unit's calibration record (board b names one) -> in->archive, or in->record_why */
static void read_record(const struct omng_board_row *b, struct gd_in *in)
{
	char dev[32];
	strbuf why;
	sb_init(&why, g_rec_why, sizeof g_rec_why);
	in->source = "record";
	long n = omng_board_cal_read(b, g_rec, sizeof g_rec, dev, sizeof dev);
	int r = CO_GOIREC_E_SIZE;
	sb_printf(&why, "the calibration record %s ", b->cal_part);
	if (n == -ENOENT) sb_puts(&why, "is not on this flash");
	else if (n == -EMSGSIZE) sb_printf(&why, "(%s) is not %u bytes", dev, b->cal_size);
	else if (n < 0) sb_printf(&why, "(%s) cannot be read: %s", dev, strerror((int)-n));
	else {
		struct co_goirec_fmt f = { b->cal_size, b->cal_store, b->cal_file, b->cal_dir };
		r = co_goirec_extract(&g_gr, g_rec, (u32)n, &f, &why);
	}
	if (r != CO_GOIREC_OK) { in->record_why = sb_str(&why); return; }
	memset(&g_rec_goi, 0, sizeof g_rec_goi);
	for (u32 i = 0; i < CO_GOIREC_NFILES; i++) {
		strlcpy(g_rec_goi.m[i].name, g_gr.f[i].path, sizeof g_rec_goi.m[i].name);
		g_rec_goi.m[i].data = g_gr.f[i].data;
		g_rec_goi.m[i].size = g_gr.f[i].size;
	}
	g_rec_goi.n = CO_GOIREC_NFILES;
	in->archive = &g_rec_goi;
}

static void usage_fd(int fd);
static void usage(void) { usage_fd(2); }
static void usage_fd(int fd)
{
	io_write_str(fd, "usage: goi_decode [--env | --file PATH | --rootfs] [--root DIR] [--env-config PATH] [--env-lock PATH] [--no-live]\n"
	                "  this unit's laser calibration decoded as stock optic config_apply consumes it; one JSON\n"
	                "  document (schema goi_decode/1) on stdout; nothing is written\n"
	                "  --env (default): where this module keeps it - the U-Boot variable goi_config, or the module's own\n"
	                "  calibration record on a board that keeps it there\n");
}

static long rd(const char *root, const char *rel, char *buf, u32 cap)
{
	char path[512];
	strbuf sb;
	sb_init(&sb, path, sizeof path);                     /* rel: a constant of this file, several components */
	sb_puts(&sb, root);
	if (!sb.len || sb.buf[sb.len - 1] != '/') sb_putc(&sb, '/');
	sb_puts(&sb, rel);
	if (!sb_ok(&sb)) return -ENAMETOOLONG;
	return io_read_file(path, buf, cap);
}

/* the value as fw_printenv prints it, or bare: strip "goi_config=" and the trailing line end */
static void trim_value(char *v)
{
	if (str_startswith(v, "goi_config=")) memmove(v, v + 11, strlen(v + 11) + 1);
	u32 n = (u32)strlen(v);
	while (n && (v[n - 1] == '\n' || v[n - 1] == '\r' || v[n - 1] == ' ')) v[--n] = 0;
}

struct fio { s32 error; u32 length; void *p_data; } __attribute__((packed));

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	enum { S_ENV, S_FILE, S_ROOTFS } src = S_ENV;
	const char *file = NULL, *root = "/", *envcfg = NULL, *envlock = NULL;
	bool live = true;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--env")) src = S_ENV;
		else if (str_eq(a, "--rootfs")) src = S_ROOTFS;
		else if (str_eq(a, "--file") && i + 1 < argc) { src = S_FILE; file = argv[++i]; }
		else if (str_eq(a, "--root") && i + 1 < argc) root = argv[++i];
		else if (str_eq(a, "--env-config") && i + 1 < argc) envcfg = argv[++i];
		else if (str_eq(a, "--env-lock") && i + 1 < argc) envlock = argv[++i];      /* tests: not fw_printenv's lock */
		else if (str_eq(a, "--no-live")) live = false;
		else if (str_eq(a, "--json")) {}                       /* the only output there is */
		else if (str_eq(a, "--help") || str_eq(a, "-h")) { usage_fd(1); return 0; }        /*@ W855 */
		else {                                                                             /*@ W855: named */
			dprintf(2, "goi_decode: %s '%s'\n", a[0] == '-' ? "unknown option (or it needs a value)" :
				"unexpected argument", a);
			usage();
			return 2;
		}
	}
	struct gd_in in;
	memset(&in, 0, sizeof in);
	in.source = src == S_ENV ? "env" : src == S_FILE ? "file" : "rootfs";
	if (src == S_FILE) {
		long n = io_read_file(file, g_val, sizeof g_val);
		if (n < 0) {
			dprintf(2, "goi_decode: cannot read %s: %s\n", file, strerror((int)-n));   /*@ W855: no raw code */
			return 2;
		}
		trim_value(g_val);
		in.value = g_val;
		in.value_present = true;
	}
	const struct omng_board_row *board = str_eq(root, "/") ? omng_board_get(NULL, NULL) : NULL;
	if (src == S_ENV && board && board->cal_part) {
		read_record(board, &in);
	} else if (src == S_ENV) {
		struct omng_uenv x = { .mem = NULL };                    /*@ r626 D4: the shared open (mapped images, /var/lock) */
		int r = omng_uenv_open(&x, envcfg, envlock, 0, false, OMNG_UENV_RT_LOCK, NULL);
		if (r == 0) {
			const char *v = uenv_getvar(&x.e, "goi_config");
			if (v && strlcpy(g_val, v, sizeof g_val) < sizeof g_val) {
				in.value = g_val;
				in.value_present = true;
			} else if (v) {
				in.value_present = true;                          /* too long: co_goi_parse's size rule reports it */
				strlcpy(g_val, "(longer than any calibration)", sizeof g_val);
				in.value = g_val;
			}
		}
		omng_uenv_release(&x);
		if (!in.value) in.source = "rootfs";                      /* nothing in the env: what recover_goi.sh left */
	}
	if (!in.value && !str_eq(in.source, "record")) {
		long n = rd(root, "etc/config/goi_config", g_cfg, sizeof g_cfg);
		if (n >= 0) { in.cfg_text = g_cfg; in.cfg_len = (u32)n; }
		n = rd(root, "etc/optic/goi_age", g_age, sizeof g_age);
		if (n >= 0) { in.age_text = g_age; in.age_len = (u32)n; }
	}
	static const char *const tabf[5] = {
		"etc/optic/goi_table_laser_ref.csv", "etc/optic/goi_table_laser_ref_base.csv", "etc/optic/goi_table_vapd_bd.csv",
		"etc/optic/goi_table_rssi1490_corr.csv", "etc/optic/goi_table_text_corr.csv",
	};
	for (u32 i = 0; i < 5; i++) {
		if ((in.value || str_eq(in.source, "record")) && i < 3) continue;   /* the archive / the record carries these three */
		long n = rd(root, tabf[i], g_tab[i], sizeof g_tab[i]);
		if (n >= 0) { in.tab_text[i] = g_tab[i]; in.tab_len[i] = (u32)n; }
	}
	long n = rd(root, "etc/config/goi_defaults", g_def, sizeof g_def);
	if (n >= 0) { in.def_text = g_def; in.def_len = (u32)n; in.def_path = "/etc/config/goi_defaults"; }
	/* on THIS unit (root /), what config_apply reads on its board: goi_defaults + the board's own values, and the
	 * board's legacy-rewrite switch (src/common/omng_board.h); another rootfs (--root, a tester's report) has no board here */ /*@ W1178 */
	if (board) {
		const struct omng_board_row *b = board;
		in.no_legacy_tref = !b->goi_legacy_tref;
		in.dcdc_old_place = b->goi_dcdc_old_place;   /*@ W1435 Z45 */
		u32 bl = n >= 0 ? omng_board_goi_text(b, g_def, (u32)n, g_def_board, sizeof g_def_board) : 0;
		if (bl) { in.def_text = g_def_board; in.def_len = bl; }
	}
	/*@ TASKS #544 (W645): does this rootfs hand config_apply the normaliser's goi_defaults copy? Then the document shows what the
	 * driver gets with it (the plan is a pure function of goi_config + goi_defaults). TASKS #657 step B (W888 §6 item 8): since the
	 * native bring-up, /etc/init.d/gpon's chain (`config_onu boot chain`, step O) ALWAYS applies it (in process since W908, F-B;
	 * a bind mount around config_apply until then) — the script exists = the normaliser runs; the rootfs of an older image (a
	 * tester's report) still says so in the TEXT of its optic.sh. */
	{
		static char sh[16 * 1024];
		long g = rd(root, "etc/init.d/gpon", sh, sizeof sh);
		long m = g >= 0 ? -1 : rd(root, "etc/init.d/optic.sh", sh, sizeof sh);
		in.normaliser = g >= 0 || (m > 0 && strstr(sh, "goi_normalise --bind") != NULL);
	}
	if (live) {
		n = rd(root, "proc/driver/optic/temptable", g_proc, sizeof g_proc);
		if (n >= 0) { in.proc_text = g_proc; in.proc_len = (u32)n; }
		if (str_eq(root, "/")) {
			int fd = open(GPON_OPTIC_DEV, O_RDWR | O_CLOEXEC | O_NONBLOCK, 0);
			if (fd < 0) fd = -errno;
			if (fd >= 0) {
				memset(in.rx, 0, sizeof in.rx);
				struct fio x = { 0, sizeof in.rx, in.rx };
				int r = ioctl(fd, 0x4016cf01u, &x);
				if (r < 0) r = -errno;
				if (r == 0 && x.error == 0) in.rx_valid = true;
				else in.rx_err = r ? r : x.error;
				close(fd);
			} else {
				in.rx_err = fd;
			}
		}
	}
	struct arena a;
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	strbuf out;
	sb_init(&out, g_out, sizeof g_out);
	if (gd_render(&in, &a, &g_goi, &g_tab_merged, &out) < 0) {
		io_write_str(2, "goi_decode: the document does not fit\n");
		return 1;
	}
	return io_write_all(1, out.buf, out.len) < 0 ? 1 : 0;
}
