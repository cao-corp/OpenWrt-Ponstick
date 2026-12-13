/* SPDX-License-Identifier: GPL-2.0-only */
/*@ cb_test.c — L0 of `config_onu boot` (TASKS #657 step B, W884 §5.1, W888): boot/cb_pure.c on the host (ASan/UBSan) and
 * under qemu.
 *   cb_test VECTORS
 *   A  the CLI join (lib/gpon/cli_join.c, the code onu / optic send with) as the boot uses it: cb_word / cb_split == a model
 *      written out here (each word + one space) for every verb the boot sends and the value shapes W884 §5.1 names (empty = no
 *      word, a multi-word password, tab, newline, a glob character kept literal), and the 10,599-byte bound
 *   B  the vectors (cb_vectors.py: every expected value is the scripts' own lines run in the image's busybox): falcon_cut_f2,
 *      falcon_sgmii_mode, the emergency-stop read, lct.sh's `ip=` parse (vendor_init_equiv's corpus), onu.sh's SPTC serial,
 *      falcon_board_name (cmdline / cpuinfo / device tree), falcon_olt_type_get (file 0/1/2/3/junk × env × UCI), the onu() and
 *      optic() failure rules, the PLOAM password's source (env nPassword before gpon.ploam.nPassword), and the gtcsns / gtccs / gtci / psmcs / gpei / lanpcs argument lists
 *   C  the sgmii decode table (lan.sh decode_sgmii_mode), the plan (W884 §4.2's order, pinned), the stage runner (a step whose
 *      need is not met is skipped, every other step runs, and the need is asked once), the bounded wait on a fake clock (ends
 *      at the bound) and on the real clock with a missing node (ends within the bound + one step); the whole boot with a
 *      missing /dev/optic0: the chain stage ends and still runs N, and the lan stage then runs P L C H
 * rc 0 all pass · 1 a failure (each printed) · 2 BROKEN (no vectors). */
#include "cb_pure.h"
#include "../../../common/omng_cmdline.h"
#include "str/str.h"
#include "gpon/gpon.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

static int g_fail, g_n;

static void check(bool ok, const char *what, const char *got, const char *want)
{
	g_n++;
	if (ok) return;
	g_fail++;
	printf("FAIL %s\n  got  [%s]\n  want [%s]\n", what, got ? got : "(null)", want ? want : "(null)");
}

static void check_s(const char *what, const char *got, const char *want)
{
	check(str_eq(got, want), what, got, want);
}

/*@ ------------------------------------------------------------------------------------------------- A: the join
 * The join is lib/gpon/cli_join.c, the same code `onu` and `optic` send with (W917, #658 F-Q: until then cb_pure.c had a copy,
 * checked here against onu_cli.c's build_cmd extracted by cb_extract.py). What is checked here is the boot's use of it against a
 * model written out independently: each word, then one space. */
static void model_join(const char *const *w, char *out, size_t cap)
{
	size_t n = 0;
	out[0] = 0;
	for (int i = 0; w[i]; i++)
		n += (size_t)snprintf(out + n, cap - n, "%s ", w[i]);
}

static void join_vs_model(const char *what, const char *const *w)
{
	static struct cb_cmd c;
	static char want[4096];
	cb_cmd_init(&c, GPON_ONU_CLI_DROP);
	for (int i = 0; w[i]; i++) cb_word(&c, w[i]);
	model_join(w, want, sizeof want);
	check(c.j.len == strlen(want) && str_eq(c.s, want), what, c.s, want);
}

static void test_join(void)
{
	static const char *const V[][24] = {
		{ "ploam_init" }, { "gtcsns", "HWTC5EED1A2B" },
		{ "gtccs", "3600000", "5", "9", "10", "255", "3", "255", "3", "0", "11000", "100", "0", "0x30", "0x30", "0x30",
		  "0x30", "0x30", "0x30", "0x30", "0x30", "0x30", "0x30" },
		{ "gtci", "0", "0", "0", "0", "0", "0", "0", "0" }, { "psmcs", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0" },
		{ "gpei", "falcon_gpe_fw.bin", "1", "1", "1", "1", "1", "1", "1", "1", "1", "1", "1", "1", "1", "0", "6", "0", "0",
		  "0" },
		{ "gpe_tod_nmea_cfg_set", "1", "19" }, { "gpe_shared_buffer_cfg_set", "1024", "12288", "12288", "12288", "12288" },
		{ "lani" }, { "lan_synce_pin_cfg_set", "-1", "-1" }, { "lan_synce_cfg_set", "1", "0" },
		{ "lancs", "2", "2", "0", "1" }, { "lannoi" },
		{ "lanpcs", "0", "0", "-1", "4", "15", "0", "0", "0", "0", "0", "1518", "1", "3", "0", "0" },
		{ "lan_pause_mac_cfg_set", "0", "0xAC", "0x9A", "0x96", "0x00", "0x01", "0x00" }, { "lanpe", "0" },
		{ "lan_port_mac_cfg_set", "0", "0xe8", "0x68", "0x19", "0x67", "0x5f", "0x0d" },
		{ "gpetpcs", "2", "3", "0", "0", "0" }, { "gpeti", "4095", "100", "1" }, { "*", "a?", "[x]" },
	};
	for (u32 i = 0; i < sizeof V / sizeof V[0]; i++)
		join_vs_model(V[i][0], V[i]);
	/* the field split: an unquoted expansion of each shape gives these words (then the same join) */
	static const struct { const char *v; const char *w[12]; } S[] = {
		{ "", { "verb", NULL } }, { "   ", { "verb", NULL } }, { "a", { "verb", "a", NULL } },
		{ " a\tb\nc ", { "verb", "a", "b", "c", NULL } },
		{ "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30",
		  { "verb", "0x30", "0x30", "0x30", "0x30", "0x30", "0x30", "0x30", "0x30", "0x30", "0x30", NULL } },
		{ "* ?", { "verb", "*", "?", NULL } },                          /* D-1: literal, never a glob */
	};
	for (u32 i = 0; i < sizeof S / sizeof S[0]; i++) {
		static struct cb_cmd c;
		char want[256], what[64];
		cb_cmd_init(&c, GPON_ONU_CLI_DROP);
		cb_word(&c, "verb");
		cb_split(&c, S[i].v);
		model_join(S[i].w, want, sizeof want);
		snprintf(what, sizeof what, "split shape %u", i);
		check(c.j.len == strlen(want) && str_eq(c.s, want), what, c.s, want);
	}
	/* the bound: "verb " (total 5) then 2000 words of 9 bytes (+10 each): kept while the total stays below 10599, i.e. the
	 * first 1059 (5 + 10590 = 10595); the 1060th reaches 10605 and it and every later one are dropped */
	static struct cb_cmd c;
	cb_cmd_init(&c, GPON_ONU_CLI_DROP);
	cb_word(&c, "verb");
	for (int i = 0; i < 2000; i++)
		cb_word(&c, "12345678x");
	check(c.j.len == 10595u && c.j.words == 2001u && c.s[10594] == ' ' && c.s[10595] == 0 && !memcmp(c.s, "verb 12345678x ", 15),
	      "the 10,599-byte bound", "", "");
	/* the shown text ("$*"): the words, one space between, none after */
	char shown[64];
	cb_cmd_init(&c, GPON_ONU_CLI_DROP);
	cb_word(&c, "lanpe");
	cb_split(&c, " 0 ");
	cb_cmd_shown(&c, shown, sizeof shown);
	check_s("$* of `lanpe 0`", shown, "lanpe 0");
	check_s("the CLI text of `lanpe 0`", c.s, "lanpe 0 ");
}

/* ------------------------------------------------------------------------------------------------- B: the vectors */
static char *unhex(const char *h)
{
	if (str_eq(h, "-")) return NULL;
	size_t n = strlen(h) / 2;
	char *o = malloc(n + 1);
	for (size_t i = 0; i < n; i++) {
		unsigned v;
		sscanf(h + 2 * i, "%2x", &v);
		o[i] = (char)v;
	}
	o[n] = 0;
	return o;
}

static char *strip_dup(const char *s)
{
	char *d = strdup(s ? s : "");
	cb_strip_nl(d);
	return d;
}

static void vec_args(char **in, const char *want, int line)
{
	static char got[8192];
	static struct cb_cmd c;
	const char *v = in[0], *w = in[1];
	const char *opt[8], *uni[4];
	char olt[8];
	for (int i = 0; i < 8; i++) opt[i] = v;
	for (int i = 0; i < 4; i++) uni[i] = v;
	snprintf(olt, sizeof olt, "%s", in[3]);
	size_t o = 0;
#define EMIT() do { o += (size_t)snprintf(got + o, sizeof got - o, "%s\n", c.s); } while (0)
	cb_cmd_init(&c, GPON_ONU_CLI_DROP); cb_word(&c, "gtcsns"); cb_split(&c, v); EMIT();
	cb_cmd_init(&c, GPON_ONU_CLI_DROP); cb_gtccs(&c, opt, cb_estop(str_eq(in[2], "1") ? "1" : "x"), w); EMIT();
	cb_cmd_init(&c, GPON_ONU_CLI_DROP); cb_gtci(&c, opt); EMIT();
	cb_cmd_init(&c, GPON_ONU_CLI_DROP); cb_psmcs(&c, v); EMIT();
	cb_cmd_init(&c, GPON_ONU_CLI_DROP); cb_gpei(&c, "falcon_gpe_fw.bin", uni, v, olt); EMIT();
	cb_cmd_init(&c, GPON_ONU_CLI_DROP); cb_lanpcs(&c, v, v, v, v, v, v, v); EMIT();
	char what[64];
	snprintf(what, sizeof what, "args (vector line %d)", line);
	check_s(what, got, want);
}

static void test_vectors(const char *path)
{
	FILE *f = fopen(path, "r");
	static char line[1 << 16];
	int ln = 0, kinds = 0;
	if (!f) {
		printf("cb_test: BROKEN: no vectors at %s\n", path);
		exit(2);
	}
	while (fgets(line, sizeof line, f)) {
		ln++;
		line[strcspn(line, "\n")] = 0;
		char *fld[8];
		int nf = 0;
		for (char *p = line; nf < 8;) {
			fld[nf++] = p;
			char *t = strchr(p, '\t');
			if (!t) break;
			*t = 0;
			p = t + 1;
		}
		const char *kind = fld[0];
		char *in[6] = { 0 };
		for (int i = 1; i < nf - 1; i++) in[i - 1] = unhex(fld[i]);
		char *want = unhex(fld[nf - 1]);
		static char got[4096], t1[1024], t2[1024], t3[1024], what[96];
		got[0] = 0;
		snprintf(what, sizeof what, "%s (vector line %d, input [%s])", kind, ln, in[0] ? in[0] : "-");
		kinds++;
		if (str_eq(kind, "cutf2")) {
			char *t = strip_dup(in[0]);
			cb_cut_f2(t, got, sizeof got);
			free(t);
		} else if (str_eq(kind, "sgmii") || str_eq(kind, "estop")) {
			char *t = strip_dup(in[0]);
			cb_cut_f2(t, t1, sizeof t1);
			if (str_eq(kind, "sgmii")) snprintf(got, sizeof got, "%d", cb_sgmii_mode(t1));
			else strlcpy(got, cb_estop(t1), sizeof got);
			free(t);
		} else if (str_eq(kind, "ip")) {
			static char ip[1024];
			(void)omng_cmdline_get(in[0], "ip", ip, sizeof ip);
			if (in[1] && in[1][0]) cb_read_line(in[1], ip, sizeof ip);   /* [ -s FILE ] && read -r ip < FILE */
			char a[512], g[512], n[512];
			cb_ip_fields(ip, a, g, n, sizeof a);
			cb_ip4(a, 255, t1, sizeof t1);
			cb_ip4(g, 255, t2, sizeof t2);
			cb_ip4(n, 256, t3, sizeof t3);
			snprintf(got, sizeof got, "%s|%s|%s", t1, t2, t3);
		} else if (str_eq(kind, "serial")) {
			(void)omng_cmdline_get(in[0], "ethaddr", t1, sizeof t1);
			cb_serial_from_ethaddr(t1, got, sizeof got);
		} else if (str_eq(kind, "board")) {
			cb_board_name(in[0], in[1], in[2], got, sizeof got);
		} else if (str_eq(kind, "olt")) {
			char *e = strip_dup(in[1]);
			cb_cut_f2(in[1] ? e : "", t1, sizeof t1);
			free(e);
			cb_olt_type(in[0], t1, in[2], t2, sizeof t2);
			cb_echo(t2, got, sizeof got);                 /* the script's `echo $olt_type` */
		} else if (str_eq(kind, "pw")) {                  /* onu.sh gtc_config: env nPassword, else ploam.nPassword */
			char *e = strip_dup(in[0]);
			cb_cut_f2(in[0] ? e : "", t1, sizeof t1);
			free(e);
			strlcpy(got, cb_password_pick(t1, in[1]), sizeof got);
		} else if (str_eq(kind, "onufail")) {
			strlcpy(got, cb_onu_failed(in[0]) ? "1" : "0", sizeof got);
		} else if (str_eq(kind, "opticfail")) {
			char *t = strip_dup(in[0]);
			strlcpy(got, cb_optic_failed(t) ? "1" : "0", sizeof got);
			free(t);
		} else if (str_eq(kind, "args")) {
			vec_args(in, want, ln);
			goto next;
		} else {
			printf("cb_test: BROKEN: unknown vector kind %s\n", kind);
			exit(2);
		}
		check_s(what, got, want);
	next:
		for (int i = 0; i < 6; i++) free(in[i]);
		free(want);
	}
	fclose(f);
	if (kinds < 100) {
		printf("cb_test: BROKEN: only %d vectors\n", kinds);
		exit(2);
	}
	printf("cb_test: %d vectors read\n", kinds);
}

/* ------------------------------------------------------------------------------------------------- C: plan, runner, wait */
static void test_sgmii(void)
{
	static const struct { int m; const char *mux, *mode, *aneg; } T[] = {
		{ 0, "4 15", "0 0 0", "3" }, { 1, "4 3", "0 0 0", "1" }, { 2, "4 3", "1 0 5", "0" }, { 3, "4 14", "1 0 4", "3" },
		{ 4, "4 14", "1 0 4", "0" }, { 5, "4 15", "1 0 5", "3" }, { 9, "4 15", "0 0 0", "3" },
	};
	for (u32 i = 0; i < sizeof T / sizeof T[0]; i++) {
		struct cb_sgmii s;
		char got[64], want[64];
		cb_sgmii_decode(T[i].m, &s);
		snprintf(got, sizeof got, "%s|%s|%s", s.mux, s.mode, s.aneg);
		snprintf(want, sizeof want, "%s|%s|%s", T[i].mux, T[i].mode, T[i].aneg);
		check_s("sgmii decode", got, want);
	}
	/*@ D-34 (W1441 LP): LAN port 0's lanpcs — sgmii_mode auto (0; falcon_sgmii_mode gives 0 for an unknown text too) = THE host lane
	 * (omcid's 0x00 lane: duplex 1, flow 4, speed 2500 — written out here, the second statement of omng_host_lane.h's values;
	 * omcid_test t_uni_boot_lane proves the record equal to omcid's CFG_SET), an explicit mode lan.sh's decode */
	static const struct { int m; const char *clk, *want; } H[] = {
		{ 0, "0 0", "lanpcs 0 0 -1 4 15 1 4 5 0 0 1518 1 3 0 0 " },
		{ 0, "1 1", "lanpcs 0 0 -1 4 15 1 4 5 1 1 1518 1 3 0 0 " },
		{ 3, "0 0", "lanpcs 0 0 -1 4 14 1 0 4 0 0 1518 1 3 0 0 " },
		{ 5, "0 0", "lanpcs 0 0 -1 4 15 1 0 5 0 0 1518 1 3 0 0 " },
	};
	for (u32 i = 0; i < sizeof H / sizeof H[0]; i++) {
		static struct cb_cmd c;
		cb_cmd_init(&c, GPON_ONU_CLI_DROP);
		cb_lanpcs_host(&c, H[i].m, H[i].clk);
		check_s("lanpcs host lane", c.s, H[i].want);
	}
}

static const char PLAN_PIN[] =
	"early A agent agent journal\n"                  /*@ TASKS #669: the agent journal FIRST (before anything reads a setting) */
	"early U unaligned unaligned_action.sh\n"
	"early E0 eeprom_early sfp_eeprom_early\n"
	"early M model stick_id --write-model\n"
	"chain R recover_goi recover_goi.sh\n"
	"chain I init config_onu (start)\n"
	"chain O optic optic.sh\n"
	"chain N onu onu.sh\n"
	"lan P pins pin_cfg.sh\n"
	"lan L lan lan.sh\n"
	"lan C lct lct.sh\n"
	"lan H host_pin lan_link_mode\n"
	"ocal B ocal_env load_ocal.sh (service_started)\n";

/* a fake boot: the steps run are recorded; a device is "missing" unless its bit is in `have`; `outcome` gives a step's result
 * (by id: "O=crashed" …) */
struct rec { char order[256]; int asked; unsigned have; const char *outcome; };
static bool f_ready(unsigned need, void *ctx)
{
	struct rec *r = ctx;
	r->asked++;
	return (r->have & need) != 0;
}
static int f_run(const struct cb_step *s, void *ctx)
{
	struct rec *r = ctx;
	char key[8];
	strlcat(r->order, s->id, sizeof r->order);
	strlcat(r->order, " ", sizeof r->order);
	snprintf(key, sizeof key, "%s=", s->id);
	const char *o = r->outcome ? strstr(r->outcome, key) : NULL;
	if (!o) return CB_R_OK;
	o += strlen(key);
	for (int k = 0; k < CB_R_N; k++)
		if (!strncmp(o, cb_res_name(k), strlen(cb_res_name(k)))) return k;
	return CB_R_OK;
}
static void f_skip(const struct cb_step *s, unsigned need, const char *dep, void *ctx)
{
	struct rec *r = ctx;
	strlcat(r->order, dep ? "~" : "-", sizeof r->order);
	strlcat(r->order, s->id, sizeof r->order);
	strlcat(r->order, " ", sizeof r->order);
}

/* the fake clock: every nap advances it */
static u64 g_clk;
static u32 g_naps;
static u64 fake_now(void) { return g_clk; }
static void fake_nap(u32 ms) { g_clk += ms; g_naps++; }
static bool never(void *a) { (void)a; return false; }
static bool after_300(void *a) { (void)a; return g_clk >= 300; }
static bool node_exists(void *a) { return access((const char *)a, F_OK) == 0; }
static u64 real_now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (u64)t.tv_sec * 1000u + (u64)t.tv_nsec / 1000000u;
}
static void real_nap(u32 ms)
{
	struct timespec t = { ms / 1000u, (long)(ms % 1000u) * 1000000L };
	nanosleep(&t, NULL);
}

static void test_plan_runner_wait(void)
{
	static char plan[2048];
	cb_plan_text(plan, sizeof plan);
	check_s("the plan (W884 §4.2's order)", plan, PLAN_PIN);
	check(cb_stage_parse("chain") == CB_CHAIN && cb_stage_parse("lan") == CB_LAN && cb_stage_parse("x") == -1, "stage names",
	      "", "");

	struct cb_ops ops = { f_ready, f_run, f_skip };
	const unsigned ALL = CB_NEED_OPTIC | CB_NEED_ONU;
	struct rec r = { "", 0, CB_NEED_ONU, NULL };
	int res[CB_NPLAN_MAX];
	u32 bad = cb_stage_run(CB_CHAIN, &ops, &r, res);
	/*@ W898 F4: no /dev/optic0 -> O skipped, N skipped after it (dependent); each device asked once */
	check_s("chain with no /dev/optic0", r.order, "R I -O ~N ");
	check(bad == 2 && r.asked == 2, "chain with no /dev/optic0: two steps not ok, each device asked once", r.order, "");
	memset(&r, 0, sizeof r);
	r.have = CB_NEED_ONU;
	(void)cb_stage_run(CB_LAN, &ops, &r, NULL);
	check_s("the lan stage after it", r.order, "P L C H ");
	memset(&r, 0, sizeof r);
	r.have = ALL;
	bad = cb_stage_run(CB_CHAIN, &ops, &r, res);
	check(bad == 0, "chain with both devices: every step ok", r.order, "");
	check_s("chain with both devices", r.order, "R I O N ");
	/*@ W898 F6: no /dev/onu0 -> waited for (asked), the steps run anyway */
	memset(&r, 0, sizeof r);
	r.have = CB_NEED_OPTIC;
	(void)cb_stage_run(CB_CHAIN, &ops, &r, NULL);
	check_s("chain with no /dev/onu0 (a wait, not a need)", r.order, "R I O N ");
	/*@ W898 F3: a crashed step does not stop the stage; a crashed O does not skip N (onu.sh ran after a crashed optic) */
	memset(&r, 0, sizeof r);
	r.have = ALL;
	r.outcome = "I=crashed O=crashed";
	bad = cb_stage_run(CB_CHAIN, &ops, &r, res);
	check_s("chain with I and O crashing", r.order, "R I O N ");
	check(bad == 2, "chain with I and O crashing: two steps not ok", r.order, "");
	/*@ W898 F4: an O stopped at its bound skips N, as a skipped O does */
	memset(&r, 0, sizeof r);
	r.have = ALL;
	r.outcome = "O=timeout";
	(void)cb_stage_run(CB_CHAIN, &ops, &r, res);
	check_s("chain with O stopped at its bound", r.order, "R I O ~N ");
	memset(&r, 0, sizeof r);
	r.have = ALL;
	r.outcome = "O=failed";
	(void)cb_stage_run(CB_CHAIN, &ops, &r, res);
	check_s("chain with O failed (a verb): N runs", r.order, "R I O N ");
	memset(&r, 0, sizeof r);
	(void)cb_stage_run(CB_EARLY, &ops, &r, NULL);
	check_s("early", r.order, "A U E0 M ");
	/* the stage's backstop = its steps' bounds + 60 s */
	u32 b = 60;
	for (u32 i = 0; i < CB_NPLAN; i++)
		if (CB_PLAN[i].stage == CB_CHAIN) b += CB_PLAN[i].bound_s;
	check(cb_stage_bound(CB_CHAIN) == b && b > 1800, "the chain's backstop", "", "");
	/*@ W898 N2: the shell's $? of a wait status */
	char got2[64];
	snprintf(got2, sizeof got2, "%d %d %d %d", cb_shell_rc(0), cb_shell_rc(3 << 8), cb_shell_rc(11), cb_shell_rc(-110));
	check_s("the shell's $? (0, exit 3, SIGSEGV, a time-out's KILL)", got2, "0 3 139 137");
	/*@ W898 F8: every stage drives the hardware: --at-boot or --force (W1036: the stop stage is deleted) */
	snprintf(got2, sizeof got2, "%d%d%d %d%d%d", cb_boot_allowed(CB_CHAIN, false, false), cb_boot_allowed(CB_CHAIN, true, false),
		 cb_boot_allowed(CB_CHAIN, false, true), cb_boot_allowed(CB_LAN, false, false), cb_boot_allowed(CB_EARLY, false, false),
		 cb_boot_allowed(CB_OCAL, false, false));
	check_s("--at-boot / --force (chain: none, at-boot, force; lan, early, ocal: none)", got2, "200 222");

	/* the bounded wait on the fake clock: never ready -> false exactly at the bound */
	g_clk = 0;
	g_naps = 0;
	bool ok = cb_wait(never, NULL, 10000, 20, fake_now, fake_nap);
	char got[64];
	snprintf(got, sizeof got, "ready=%d clock=%llu naps=%u", ok, (unsigned long long)g_clk, g_naps);
	check_s("wait: never ready", got, "ready=0 clock=10000 naps=500");
	g_clk = 0;
	ok = cb_wait(after_300, NULL, 10000, 20, fake_now, fake_nap);
	snprintf(got, sizeof got, "ready=%d clock=%llu", ok, (unsigned long long)g_clk);
	check_s("wait: ready after 300 ms", got, "ready=1 clock=300");
	g_clk = 0;
	ok = cb_wait(never, NULL, 50, 20, fake_now, fake_nap);           /* the last nap is the remainder, not a whole step */
	snprintf(got, sizeof got, "ready=%d clock=%llu", ok, (unsigned long long)g_clk);
	check_s("wait: a bound that is not a multiple of the step", got, "ready=0 clock=50");
	/* the real clock and a node that does not exist: the wait ends within the bound + one step */
	u64 t0 = real_now();
	ok = cb_wait(node_exists, (void *)"/nonexistent/dev/optic0", 300, 20, real_now, real_nap);
	u64 el = real_now() - t0;
	snprintf(got, sizeof got, "ready=%d in_bound=%d", ok, el >= 300 && el < 300 + 20 + 250);
	check_s("wait: a missing node on the real clock (300 ms bound)", got, "ready=0 in_bound=1");
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: cb_test VECTORS\n");
		return 2;
	}
	test_join();
	test_vectors(argv[1]);
	test_sgmii();
	test_plan_runner_wait();
	printf("cb_test: %d checks, %d failed\n", g_n, g_fail);
	return g_fail ? 1 : 0;
}
