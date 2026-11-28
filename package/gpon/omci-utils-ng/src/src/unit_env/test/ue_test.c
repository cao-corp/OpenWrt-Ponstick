/* SPDX-License-Identifier: GPL-2.0-only */
/* ue_test.c — unit tests of the PURE tier of `omng unit_env` (W841): omng_unitsnap.c (the class table, the snapshot's build and
 * parse, the chip fingerprint) and ue_core.c (the unit decision, the calibration vote, THE RESTORE RULES, the writer's rule).
 * Host x86_64 + ASan/UBSan, and MIPS under qemu. Every assertion name starts with "ue:"; the mutation runner
 * (test/ue_mutate.py) keys on them.
 *   ue_test <vectors dir>     the dir holds synthetic calibrations written by test/ue_vectors.py (gen_vectors.make_goi: the
 *                             units' structure, invented numbers — never a unit's values): goi_a.val goi_a2.val (the same
 *                             calibration encoded again) goi_b.val (another one), goi_a.uci goi_b.uci (their extracted UCI
 *                             files), goi_a_fmt.uci (goi_a.uci reformatted: other quoting and blanks, the same options)
 * Every expected value is stated by hand beside the case, never computed by the code under test. */
#include "ue.h"
#include "omng_unitsnap.h"
#include "omng_envguard.h"
#include "co_uboot.h"
#include "str/str.h"
#include "sha256/sha256.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;
static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

/* an env data area from "name=value" strings (NULL-terminated list) */
static u32 mkenv(u8 *b, u32 cap, const char *const *kv)
{
	u32 n = 0;
	memset(b, 0, cap);
	for (; *kv; kv++) {
		u32 l = (u32)strlen(*kv) + 1;
		if (n + l + 1 > cap) abort();
		memcpy(b + n, *kv, l);
		n += l;
	}
	return cap;
}

static char *slurp(const char *dir, const char *name, u32 *len)
{
	char p[512];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	int fd = open(p, O_RDONLY);
	if (fd < 0) { SAY("BROKEN PROBE: vector %s missing\n", p); exit(2); }
	char *b = malloc(1 << 16);
	long got = read(fd, b, (1 << 16) - 1);
	close(fd);
	if (got <= 0) { SAY("BROKEN PROBE: vector %s empty\n", p); exit(2); }
	size_t n = (size_t)got;
	b[n] = 0;
	while (n > 0 && (b[n - 1] == '\n')) b[--n] = 0;   /* the .val files end with a newline the value does not have */
	if (len) *len = (u32)n;
	return b;
}

/* ============================================================================================== the class table */
static void t_classes(void)
{
	expect(ue_class_of("goi_config") == UE_C_FACTORY, "ue:class.goi_config");
	expect(ue_class_of("ethaddr") == UE_C_FACTORY, "ue:class.ethaddr");
	expect(ue_class_of("gSerial") == UE_C_FACTORY, "ue:class.gSerial");
	expect(ue_class_of("nSerial") == UE_C_IDENTITY, "ue:class.nSerial");
	expect(ue_class_of("nPassword") == UE_C_IDENTITY, "ue:class.nPassword");
	expect(ue_class_of("sfp_a2_info") == UE_C_IDENTITY, "ue:class.a2");
	expect(ue_class_of("committed_image") == UE_C_BOOT, "ue:class.committed");
	expect(ue_class_of("max_kernel_size") == UE_C_BOOT, "ue:class.mks");
	expect(ue_class_of("bootdelay") == UE_C_UBOOT_USER && ue_class_of("flashargs") == UE_C_UBOOT_USER, "ue:class.uboot_user");
	expect(ue_class_of("ipaddr") == UE_C_LCT && ue_class_of("gatewayip") == UE_C_LCT, "ue:class.lct");
	expect(ue_class_of("asc0") == UE_C_CONSOLE, "ue:class.asc0");
	expect(ue_class_of("mib_file") == UE_C_SETTING && ue_class_of("olt_type") == UE_C_SETTING, "ue:class.setting");
	expect(ue_class_of("nOntVersion") == UE_C_ANCHOR, "ue:class.anchor");
	expect(ue_class_of("reboottry") == UE_C_RUNTIME && ue_class_of("rebootcause") == UE_C_RUNTIME, "ue:class.runtime");
	expect(ue_class_of("swlog_0") == UE_C_LEFTOVER, "ue:class.leftover");
	expect(ue_class_of("no_such_var") == UE_C_UNKNOWN && ue_class_of("GOI_CONFIG") == UE_C_UNKNOWN, "ue:class.unknown");
	expect(!ue_class_in_snapshot(UE_C_RUNTIME) && ue_class_in_snapshot(UE_C_FACTORY) && ue_class_in_snapshot(UE_C_UNKNOWN),
	       "ue:class.in_snapshot");
	/* every protected variable of the envguard is classed factory or identity (never something a restore deletes) */
	for (u32 i = 0; i < ARRAY_LEN(OMNG_ENV_PROTECTED); i++) {
		u8 c = ue_class_of(OMNG_ENV_PROTECTED[i]);
		expect(c == UE_C_FACTORY || c == UE_C_IDENTITY, "ue:class.protected");
	}
}

/* ============================================================================================== the snapshot */
static const char *const ENV1[] = {
	"ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "bootdelay=3", "baudrate=115200",
	"flashargs=setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1",
	"addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts}",
	"committed_image=0", "image0_is_valid=1", "image1_is_valid=1", "ethaddr=02:00:00:00:00:10",
	"ipaddr=192.168.1.10", "netmask=255.255.255.0", "gatewayip=192.168.1.254", "asc0=1", "nSerial=FAKE00000001",
	"gSerial=fake00000001", "reboottry=0", "rebootcause=3", "mib_file=data/fake.ini", "zz_unknown=x",
	"aa_dup=first", "aa_dup=second", "nl_value=a", NULL };

static void t_snapshot(void)
{
	static u8 env[4096];
	mkenv(env, sizeof env, ENV1);
	/* a value with a newline inside: written straight into the area (U-Boot allows it, the line form cannot carry it) */
	char *nl = memmem(env, sizeof env, "nl_value=a", 10);
	nl[9] = 'a';
	memcpy(nl, "nl_value=\n\0", 11);
	static char out[UE_SNAP_MAX];
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	struct ue_chip c;
	u8 salt[UE_SALT_LEN];
	memset(salt, 0x5a, sizeof salt);
	expect(ue_chip_compute(&c, "0123456789abcdef0123456789abcdef", salt) == 0 && c.known && c.bits == 128, "ue:chip.compute");
	expect(ue_snap_build(&sb, env, sizeof env, &c, "rTEST") == 0, "ue:snap.build");
	static const char HDR[] = UE_SNAP_MAGIC "\n# image rTEST\n# chip 128 5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a ";
	expect(!strncmp(out, HDR, sizeof HDR - 1), "ue:snap.header");
	expect(strstr(out, "\n# skipped nl_value\n") != NULL, "ue:snap.skipped_newline");
	expect(strstr(out, "reboottry") == NULL && strstr(out, "rebootcause") == NULL, "ue:snap.no_runtime");
	expect(strstr(out, "\naa_dup first\n") != NULL && strstr(out, "aa_dup second") == NULL, "ue:snap.first_duplicate");
	/* sorted: aa_dup < addmisc < asc0 < baudrate ... < zz_unknown */
	char *body = strstr(out, "\n# sha256 ");
	expect(body && !strncmp(strchr(body + 1, '\n') + 1, "aa_dup first\naddmisc ", 21), "ue:snap.sorted");
	/* parse it back */
	static char copy[UE_SNAP_MAX];
	memcpy(copy, out, sb.len);
	static struct ue_snap s;
	const char *why;
	expect(ue_snap_parse(&s, copy, sb.len, &why) == 0, "ue:snap.parse");
	expect(s.n == 18, "ue:snap.count");   /* 22 entries - aa_dup second - 2 runtime - nl_value = 18 */
	expect(str_eq(ue_snap_get(&s, "ipaddr"), "192.168.1.10") && str_eq(ue_snap_get(&s, "zz_unknown"), "x"), "ue:snap.get");
	expect(str_eq(ue_snap_get(&s, "flashargs"),
		      "setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1"), "ue:snap.value_blanks");
	expect(ue_snap_get(&s, "reboottry") == NULL && ue_snap_get(&s, "nl_value") == NULL, "ue:snap.absent");
	expect(s.chip.known && !memcmp(s.chip.hash, c.hash, 32) && str_eq(s.image, "rTEST") && s.skipped == 1, "ue:snap.header_parsed");
	/* damage: one byte of the body */
	memcpy(copy, out, sb.len);
	char *v = strstr(copy, "192.168.1.10");
	v[10] = '2';
	expect(ue_snap_parse(&s, copy, sb.len, &why) == -EBADMSG && strstr(why, "checksum"), "ue:snap.damaged_body");
	/* damage: a line removed (the hash then fails too) and the count line lying */
	memcpy(copy, out, sb.len);
	char *vc = strstr(copy, "# vars 18");
	vc[8] = '7';
	expect(ue_snap_parse(&s, copy, sb.len, &why) == -EBADMSG && strstr(why, "count"), "ue:snap.damaged_count");
	/* truncated in the middle of the body */
	memcpy(copy, out, sb.len);
	expect(ue_snap_parse(&s, copy, sb.len - 5, &why) == -EBADMSG, "ue:snap.truncated");
	/* not a snapshot / another version */
	char junk[] = "hello\nworld\n";
	expect(ue_snap_parse(&s, junk, sizeof junk - 1, &why) == -EINVAL && str_eq(why, "not a snapshot"), "ue:snap.not");
	char v2[] = "# omng unit_env snapshot 2\n# vars 0\n";
	expect(ue_snap_parse(&s, v2, sizeof v2 - 1, &why) == -EINVAL && str_eq(why, "an unknown snapshot version"), "ue:snap.version");
	/* no chip */
	sb_init(&sb, out, sizeof out);
	expect(ue_snap_build(&sb, env, sizeof env, NULL, NULL) == 0 && strstr(out, "\n# chip none\n") && strstr(out, "# image ?\n"),
	       "ue:snap.no_chip");
	memcpy(copy, out, sb.len);
	expect(ue_snap_parse(&s, copy, sb.len, &why) == 0 && !s.chip.known, "ue:snap.no_chip_parse");
	struct ue_chip cc;
	expect(!ue_snap_chip_line(out, sb.len, &cc), "ue:snap.chip_line_none");
	/* the build is a function of the values only: the same env in another order gives the same text */
	static u8 env2[4096];
	static const char *const ENVR[] = { "b=2", "a=1", NULL }, *const ENVS[] = { "a=1", "b=2", NULL };
	static char o1[512], o2[512];
	strbuf s1, s2;
	sb_init(&s1, o1, sizeof o1);
	sb_init(&s2, o2, sizeof o2);
	mkenv(env2, 256, ENVR);
	ue_snap_build(&s1, env2, 256, NULL, "r");
	mkenv(env2, 256, ENVS);
	ue_snap_build(&s2, env2, 256, NULL, "r");
	expect(s1.len == s2.len && !memcmp(o1, o2, s1.len), "ue:snap.order_independent");
}

static void t_chip(void)
{
	char hex[40];
	expect(ue_uid_parse(" 0123456789ABCDEF0123456789abcdef\n", hex, sizeof hex) == 128 &&
	       str_eq(hex, "0123456789abcdef0123456789abcdef"), "ue:uid.parse128");
	expect(ue_uid_parse("e4637c3f0b2a1d55\n", hex, sizeof hex) == 64, "ue:uid.parse64");
	expect(ue_uid_parse("abc\n", hex, sizeof hex) == -1 && ue_uid_parse("zz\n", hex, sizeof hex) == -1 &&
	       ue_uid_parse("00 11\n", hex, sizeof hex) == -1 && ue_uid_parse("", hex, sizeof hex) == -1, "ue:uid.reject");
	struct ue_chip c;
	u8 salt[UE_SALT_LEN] = { 1, 2, 3 };
	ue_chip_compute(&c, "e4637c3f0b2a1d55", salt);
	/* the hash is sha256(salt || the ID's 8 BYTES): recomputed here independently */
	u8 m[UE_SALT_LEN + 8], h[32];
	memcpy(m, salt, UE_SALT_LEN);
	const u8 id[8] = { 0xe4, 0x63, 0x7c, 0x3f, 0x0b, 0x2a, 0x1d, 0x55 };
	memcpy(m + UE_SALT_LEN, id, 8);
	struct sha256 x;
	sha256_init(&x);
	sha256_update(&x, m, sizeof m);
	sha256_final(&x, h);
	expect(!memcmp(h, c.hash, 32) && c.bits == 64, "ue:chip.hash_definition");
	expect(ue_chip_match(&c, "e4637c3f0b2a1d55") == UE_V_MATCH, "ue:chip.match");
	expect(ue_chip_match(&c, "e4637c3f0b2a1d56") == UE_V_DIFFER, "ue:chip.differ");
	expect(ue_chip_match(&c, "e4637c3f0b2a1d5500") == UE_V_DIFFER, "ue:chip.differ_len");
	expect(ue_chip_match(&c, "") == UE_V_UNKNOWN, "ue:chip.no_id");
	struct ue_chip none = { 0 };
	expect(ue_chip_match(&none, "e4637c3f0b2a1d55") == UE_V_UNKNOWN, "ue:chip.nothing_stored");
	u8 salt2[UE_SALT_LEN] = { 9 };
	struct ue_chip c2;
	ue_chip_compute(&c2, "e4637c3f0b2a1d55", salt2);
	expect(memcmp(c2.hash, c.hash, 32) != 0, "ue:chip.salted");
}

/* ============================================================================================== the unit */
static void t_unit(void)
{
	struct ue_unit u;
	const int M = UE_V_MATCH, D = UE_V_DIFFER, U = UE_V_UNKNOWN;
	ue_unit_decide(&u, M, U, U);
	expect(u.same && str_eq(u.basis, "calibration") && !u.conflict, "ue:unit.calib_match");
	ue_unit_decide(&u, U, M, U);
	expect(u.same && str_eq(u.basis, "chip"), "ue:unit.chip_match");
	ue_unit_decide(&u, D, M, U);
	expect(u.same && str_eq(u.basis, "chip") && u.conflict, "ue:unit.recalibrated");       /* W834 §4.3 */
	ue_unit_decide(&u, M, D, U);
	expect(u.same && u.conflict, "ue:unit.chip_swapped");
	ue_unit_decide(&u, D, D, M);
	expect(!u.same && u.conflict, "ue:unit.gserial_no_override");
	ue_unit_decide(&u, U, U, M);
	expect(u.same && str_eq(u.basis, "factory_serial"), "ue:unit.gserial_only");
	ue_unit_decide(&u, D, U, U);
	expect(!u.same && str_eq(u.basis, "calibration"), "ue:unit.calib_differ");
	ue_unit_decide(&u, U, U, U);
	expect(!u.same && str_eq(u.basis, "none"), "ue:unit.unknown_is_other");
	ue_unit_decide(&u, U, D, U);
	expect(!u.same, "ue:unit.chip_differ");
	expect(ue_gserial_vote("HWTC12345678", "hwtc12345678") == M, "ue:gserial.case");
	expect(ue_gserial_vote("HWTC12345678", "HWTC12345679") == D, "ue:gserial.differ");
	expect(ue_gserial_vote(NULL, "x") == U && ue_gserial_vote("x", "") == U, "ue:gserial.unknown");
}

static void t_calib(const char *dir)
{
	u32 la, lb, lf;
	char *a = slurp(dir, "goi_a.val", NULL), *a2 = slurp(dir, "goi_a2.val", NULL), *b = slurp(dir, "goi_b.val", NULL);
	char *ua = slurp(dir, "goi_a.uci", &la), *ub = slurp(dir, "goi_b.uci", &lb), *uf = slurp(dir, "goi_a_fmt.uci", &lf);
	expect(ue_calib_vote(a, NULL, 0, a2, NULL, 0) == UE_V_MATCH, "ue:calib.env_vs_snapshot_same");
	expect(ue_calib_vote(a, NULL, 0, b, NULL, 0) == UE_V_DIFFER, "ue:calib.env_vs_snapshot_other");
	expect(ue_calib_vote(a, NULL, 0, NULL, ua, la) == UE_V_MATCH, "ue:calib.old_archive_same");
	expect(ue_calib_vote(a, NULL, 0, NULL, ub, lb) == UE_V_DIFFER, "ue:calib.old_archive_other");
	expect(ue_calib_vote(a, NULL, 0, NULL, uf, lf) == UE_V_MATCH, "ue:calib.normalised");
	expect(ue_calib_vote(NULL, ua, la, NULL, uf, lf) == UE_V_MATCH, "ue:calib.target_file");
	expect(ue_calib_vote(NULL, NULL, 0, b, NULL, 0) == UE_V_UNKNOWN, "ue:calib.no_target");
	expect(ue_calib_vote(a, NULL, 0, NULL, NULL, 0) == UE_V_UNKNOWN, "ue:calib.no_source");
	expect(ue_calib_vote("begin-base64 644 goi_config@QUJD@====@", NULL, 0, a, NULL, 0) == UE_V_UNKNOWN, "ue:calib.broken_env");
	char bad[] = "config goi 'x\n";
	expect(ue_calib_vote(a, NULL, 0, NULL, bad, sizeof bad - 1) == UE_V_UNKNOWN, "ue:calib.broken_file");
	free(a); free(a2); free(b); free(ua); free(ub); free(uf);
}

/* ============================================================================================== the restore rules */
struct kv { const char *k, *v; };
static const struct kv *g_cfg;
static const char *cfg(const void *ctx, const char *key)
{
	(void)ctx;
	for (const struct kv *p = g_cfg; p && p->k; p++)
		if (str_eq(p->k, key)) return p->v;
	return NULL;
}

static struct ue_snap g_snap;
static char g_snaptext[UE_SNAP_MAX];
/* a parsed snapshot of the env given as "name=value" strings */
static const struct ue_snap *snap_of(const char *const *kv)
{
	static u8 e[8192];
	strbuf sb;
	mkenv(e, sizeof e, kv);
	sb_init(&sb, g_snaptext, sizeof g_snaptext);
	struct ue_chip c;
	u8 salt[UE_SALT_LEN] = { 7 };
	ue_chip_compute(&c, "00112233445566778899aabbccddeeff", salt);
	if (ue_snap_build(&sb, e, sizeof e, &c, "rS")) abort();
	const char *why;
	if (ue_snap_parse(&g_snap, g_snaptext, sb.len, &why)) abort();
	return &g_snap;
}

static struct ue_plan g_p;
static u8 g_env[8192];
static bool g_addip = true;                 /* the boot took ip= from the env (the default of these cases) */
static const struct ue_plan *plan(const char *const *cur, const struct ue_snap *s, const struct kv *conf, bool same, int chip)
{
	mkenv(g_env, sizeof g_env, cur);
	g_cfg = conf;
	struct ue_in in = { g_env, sizeof g_env, s, cfg, NULL, { 0 }, g_addip, NULL };
	ue_unit_decide(&in.unit, same ? UE_V_MATCH : UE_V_DIFFER, chip, UE_V_UNKNOWN);
	if (ue_plan_restore(&in, &g_p)) abort();
	return &g_p;
}

static bool row_is(const struct ue_plan *p, const char *name, u8 act, const char *value, const char *reason)
{
	const struct ue_row *r = ue_plan_find(p, name);
	if (!r) { SAY("  no row %s\n", name); return false; }
	bool ok = r->act == act && (!value || str_eq(r->value, value)) && (!reason || str_eq(r->reason, reason));
	if (!ok) SAY("  row %s: act %s value %s reason %s\n", name, ue_act_name(r->act), r->value ? r->value : "-", r->reason);
	return ok;
}

static bool in_batch(const struct ue_plan *p, const char *name, const char *value)
{
	for (u32 i = 0; i < p->nb; i++)
		if (str_eq(p->bn[i], name)) return value ? str_eq(p->bv[i], value) : true;
	return false;
}

static const char *const CUR[] = {
	"ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "bootdelay=3", "baudrate=115200",
	"flashargs=setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1",
	"addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts}",
	"committed_image=0", "image0_is_valid=1", "image1_is_valid=1", "ethaddr=02:00:00:00:00:10", "ipaddr=192.168.1.77",
	"netmask=255.255.0.0", "gatewayip=192.168.1.254", "asc0=1", "nSerial=FAKE00000001", "gSerial=fake00000001",
	"goi_config=CUR-CAL", "mib_file=data/now.ini", "nOntVersion=NOWVER", "olt_type=1", "max_kernel_size=210000", NULL };
static const char *const SRC[] = {
	"ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "bootdelay=5", "baudrate=115200",
	"flashargs=setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1 init_debug=2",
	"addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts}",
	"committed_image=1", "image0_is_valid=1", "image1_is_valid=0", "ethaddr=02:00:00:00:00:99", "ipaddr=192.168.1.1",
	"netmask=255.255.255.0", "asc0=0", "nSerial=OTHR00000002", "gSerial=othr00000002", "goi_config=SRC-CAL",
	"nPassword=0x41 0x42 0x43 0x44 0x45 0x46 0x47 0x48 0x49 0x4a", "omci_iop_mask=18", "nOmcidVersion=SRCOMCID",
	"max_kernel_size=300000", "zz_unknown=1", "swlog_0=junk", NULL };
static const struct kv CONF[] = {
	{ "network", "" }, { "gpon", "" }, { "network.lct.ipaddr", "192.168.1.1" }, { "network.lct.netmask", "255.255.255.0" },
	{ "network.host.macaddr", "02:00:00:00:00:99" }, { "gpon.onu.asc", "1" }, { NULL, NULL } };

/* N3 (DEVIATIONS §G "MAC one home"): a same-module restore's ethaddr is the host's CONFIGURED MAC as THE resolver reads it
 * (src/common/omng_mac_home.h): the device section naming host wins over the interface's copy (netifd ignores the copy beside
 * it); a device section without a MAC leaves nothing configured (the copy is not read) -> the env's own ethaddr kept */
static const struct kv CONF_HOME[] = {
	{ "network", "" }, { "gpon", "" }, { "network.lct.ipaddr", "192.168.1.1" }, { "network.lct.netmask", "255.255.255.0" },
	{ "network.host", "interface" }, { "network.host.device", "host" }, { "network.host.macaddr", "02:00:00:00:00:99" },
	{ "network.@device[0]", "device" }, { "network.@device[0].name", "lct0" }, { "network.@device[0].macaddr", "02:00:00:00:00:bb" },
	{ "network.@device[1]", "device" }, { "network.@device[1].name", "host" }, { "network.@device[1].macaddr", "02:00:00:00:00:aa" },
	{ "gpon.onu.asc", "1" }, { NULL, NULL } };
static const struct kv CONF_HOME_NOMAC[] = {
	{ "network", "" }, { "gpon", "" }, { "network.lct.ipaddr", "192.168.1.1" }, { "network.lct.netmask", "255.255.255.0" },
	{ "network.host", "interface" }, { "network.host.device", "host" }, { "network.host.macaddr", "02:00:00:00:00:99" },
	{ "network.@device[0]", "device" }, { "network.@device[0].name", "host" }, { "gpon.onu.asc", "1" }, { NULL, NULL } };
static void t_rules_same(void)
{
	const struct ue_plan *p = plan(CUR, snap_of(SRC), CONF, true, UE_V_MATCH);
	/* lct from the configuration */
	expect(row_is(p, "ipaddr", UE_A_SET, "192.168.1.1", "from_config"), "ue:same.ipaddr");
	expect(row_is(p, "netmask", UE_A_SET, "255.255.255.0", "from_config"), "ue:same.netmask");
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, "from_config"), "ue:same.gateway_removed");
	/* console: the snapshot says on ("0") */
	expect(row_is(p, "asc0", UE_A_SET, "0", "from_snapshot"), "ue:same.asc0_on");
	/* host MAC -> ethaddr, canonical upper case */
	expect(row_is(p, "ethaddr", UE_A_SET, "02:00:00:00:00:99", "from_config"), "ue:same.ethaddr");
	/* factory: this module's own stays */
	expect(row_is(p, "goi_config", UE_A_KEEP, NULL, "own_kept"), "ue:same.goi_kept");
	expect(row_is(p, "gSerial", UE_A_KEEP, NULL, "own_kept"), "ue:same.gserial_kept");
	/* identity (W876): EXACTLY the backup's — CONF has no serial / PLOAM password, so the backup's are those its env held (the
	 * snapshot: OTHR00000002 and the ABC… password), put back; CUR's own serial is not the backup's */
	expect(row_is(p, "nSerial", UE_A_SET, "OTHR00000002", "from_snapshot"), "ue:same.nserial");
	expect(row_is(p, "nPassword", UE_A_SET, "0x41 0x42 0x43 0x44 0x45 0x46 0x47 0x48 0x49 0x4a", "from_snapshot"),
	       "ue:same.npassword");
	expect(in_batch(p, "nSerial", "OTHR00000002") && !in_batch(p, "omci_loid", NULL) && !in_batch(p, "sfp_a2_info", NULL),
	       "ue:same.identity_from_snapshot");
	/* snapshot-sourced: set, and deleted when the snapshot lacks them */
	expect(row_is(p, "olt_type", UE_A_DELETE, NULL, "from_snapshot"), "ue:same.olt_type_deleted");
	/* W1189 (§2 G5): mib_file / omci_iop_mask have no reader — never written, whether the snapshot holds one (omci_iop_mask)
	 * or only the current env does (mib_file) */
	expect(row_is(p, "omci_iop_mask", UE_A_SKIP, NULL, "no_reader"), "ue:same.no_reader_snapshot");
	expect(row_is(p, "mib_file", UE_A_SKIP, NULL, "no_reader"), "ue:same.no_reader_current");
	expect(!in_batch(p, "omci_iop_mask", NULL) && !in_batch(p, "mib_file", NULL), "ue:same.no_reader_not_written");
	expect(row_is(p, "nOmcidVersion", UE_A_SET, "SRCOMCID", "from_snapshot"), "ue:same.anchor_set");
	expect(row_is(p, "nOntVersion", UE_A_DELETE, NULL, "from_snapshot"), "ue:same.anchor_deleted");
	/* the U-Boot page's rows */
	expect(row_is(p, "bootdelay", UE_A_SET, "5", "from_snapshot"), "ue:same.bootdelay");
	expect(row_is(p, "baudrate", UE_A_KEEP, NULL, NULL), "ue:same.baudrate");
	expect(row_is(p, "flashargs", UE_A_SET,
		      "setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1 init_debug=2", NULL),
	       "ue:same.flashargs_tokens");
	expect(row_is(p, "addmisc", UE_A_KEEP, NULL, NULL), "ue:same.addmisc_same");
	/* never: slot state, U-Boot scripts, leftovers, unknown */
	expect(row_is(p, "committed_image", UE_A_SKIP, NULL, "boot_state"), "ue:same.committed_never");
	expect(row_is(p, "image1_is_valid", UE_A_SKIP, NULL, "boot_state"), "ue:same.valid_never");
	expect(row_is(p, "max_kernel_size", UE_A_SKIP, NULL, "boot_state"), "ue:same.mks_never");
	expect(row_is(p, "zz_unknown", UE_A_SKIP, NULL, "unknown"), "ue:same.unknown_never");
	expect(row_is(p, "swlog_0", UE_A_SKIP, NULL, "leftover"), "ue:same.leftover_never");
	expect(!in_batch(p, "committed_image", NULL) && !in_batch(p, "max_kernel_size", NULL), "ue:same.batch_no_boot");
	expect(p->uboot_refused[0] == 0, "ue:same.uboot_ok");
	/* the batch: exactly the SET/DELETE rows, deletes as "" */
	expect(in_batch(p, "gatewayip", "") && in_batch(p, "olt_type", "") && in_batch(p, "asc0", "0"), "ue:same.batch_shape");
	u32 sd = 0;
	for (u32 i = 0; i < p->n; i++) sd += p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE;
	expect(sd == p->nb, "ue:same.batch_count");
	/* every batch row passes the writer's rule */
	bool all = true;
	struct ue_unit u;
	ue_unit_decide(&u, UE_V_MATCH, UE_V_MATCH, UE_V_UNKNOWN);
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE)
			all &= ue_write_ok(&p->r[i], &u, &g_snap, ue_env_get(g_env, sizeof g_env, p->r[i].name) != NULL);
	expect(all, "ue:same.batch_writable");
}

static void t_rules_host_home(void)
{
	const struct ue_plan *p = plan(CUR, snap_of(SRC), CONF_HOME, true, UE_V_MATCH);
	expect(row_is(p, "ethaddr", UE_A_SET, "02:00:00:00:00:AA", "from_config"), "ue:same.ethaddr_from_home");
	p = plan(CUR, snap_of(SRC), CONF_HOME_NOMAC, true, UE_V_MATCH);
	expect(!row_is(p, "ethaddr", UE_A_SET, "02:00:00:00:00:99", "from_config"), "ue:same.ethaddr_copy_not_read");
}

static void t_rules_other(void)
{
	const struct ue_plan *p = plan(CUR, snap_of(SRC), CONF, false, UE_V_DIFFER);
	expect(row_is(p, "goi_config", UE_A_SKIP, NULL, "other_module_kept"), "ue:other.goi");
	expect(row_is(p, "ethaddr", UE_A_SKIP, NULL, "other_module_kept"), "ue:other.ethaddr");
	expect(row_is(p, "gSerial", UE_A_SKIP, NULL, "other_module_kept"), "ue:other.gserial");
	/* Q4 (W848): the backup (CONF) has no serial: this module's factory serial, which nSerial already is — kept, not written
	 * (the exact-identity rows: t_rules_foreign_exact) */
	expect(row_is(p, "nSerial", UE_A_KEEP, NULL, "factory_serial") && !in_batch(p, "nSerial", NULL), "ue:other.identity_q4");
	/* the factory class never travels: the calibration, the factory serial, the MAC, the A0 block */
	expect(!in_batch(p, "ethaddr", NULL) && !in_batch(p, "goi_config", NULL) && !in_batch(p, "gSerial", NULL),
	       "ue:other.no_factory_written");
	/* what travels still travels */
	expect(row_is(p, "ipaddr", UE_A_SET, "192.168.1.1", NULL) && row_is(p, "nOmcidVersion", UE_A_SET, "SRCOMCID", NULL),
	       "ue:other.settings_travel");
	expect(row_is(p, "omci_iop_mask", UE_A_SKIP, NULL, "no_reader") && !in_batch(p, "omci_iop_mask", NULL),
	       "ue:other.no_reader_not_written");
}

/* Q4 (W848): another module's archive leaves EXACTLY the backup's identity — what this module holds and the backup has not is
 * removed (the env credentials, the A2 image's identity fields), a backup without a serial takes the factory serial */
static void t_rules_foreign_exact(const char *dir)
{
	char *a2 = slurp(dir, "a2_in.val", NULL), *a2fs = slurp(dir, "a2_out_fs.val", NULL), *a2k = slurp(dir, "a2_out_keep.val", NULL);
	char *nc = slurp(dir, "a2_noncanon.val", NULL);
	static char ka2[1100], ka2nc[1100];
	snprintf(ka2, sizeof ka2, "sfp_a2_info=%s", a2);
	snprintf(ka2nc, sizeof ka2nc, "sfp_a2_info=%s", nc);
	const char *T[] = { "ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "ethaddr=02:00:00:00:00:10", "gSerial=fake00000001",
			    "goi_config=CUR-CAL", "nSerial=ISPX12345678", "nPassword=0x41 0x42 0x43 0x44 0x45 0x46 0x47 0x48 0x49 0x4a",
			    "omci_loid=TGTLOID00001", "omci_lpwd=TGTPW001", ka2, NULL };
	/* 1. the backup: a serial and a PLOAM password, no LOID pair */
	static const struct kv C1[] = { { "network", "" }, { "gpon", "" }, { "gpon.onu.nSerial", "OTHR00000002" },
					{ "gpon.onu.ploam_password", "BBBBBBBBBB" }, { "gpon.onu.ploam_password_fmt", "text" },
					{ NULL, NULL } };
	const struct ue_plan *p = plan(T, NULL, C1, false, UE_V_DIFFER);
	expect(!p->id_refused, "ue:foreign.not_refused");
	expect(row_is(p, "nSerial", UE_A_KEEP, NULL, "identity_next_start") && !in_batch(p, "nSerial", NULL),
	       "ue:foreign.serial_from_backup");
	expect(row_is(p, "nPassword", UE_A_KEEP, NULL, "identity_next_start") && !in_batch(p, "nPassword", NULL),
	       "ue:foreign.password_from_backup");
	expect(in_batch(p, "omci_loid", "") && in_batch(p, "omci_lpwd", "") &&
	       row_is(p, "omci_loid", UE_A_DELETE, NULL, "backup_lacks"), "ue:foreign.loid_removed");
	expect(in_batch(p, "sfp_a2_info", a2k), "ue:foreign.a2_fields_reset");
	expect(!in_batch(p, "goi_config", NULL) && !in_batch(p, "gSerial", NULL) && !in_batch(p, "ethaddr", NULL),
	       "ue:foreign.factory_untouched");
	struct ue_unit other, same;
	ue_unit_decide(&other, UE_V_DIFFER, UE_V_DIFFER, UE_V_UNKNOWN);
	ue_unit_decide(&same, UE_V_MATCH, UE_V_MATCH, UE_V_UNKNOWN);
	bool all = true;
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE)
			all &= ue_write_ok(&p->r[i], &other, NULL, ue_env_get(g_env, sizeof g_env, p->r[i].name) != NULL);
	expect(all, "ue:foreign.batch_writable");
	/* 2. the backup: a LOID only, no serial anywhere -> the factory serial; this module's PLOAM password removed */
	static const struct kv C2[] = { { "network", "" }, { "gpon", "" }, { "gpon.onu.omci_loid", "OTHLOID00002" }, { NULL, NULL } };
	p = plan(T, NULL, C2, false, UE_V_DIFFER);
	expect(row_is(p, "nSerial", UE_A_SET, "FAKE00000001", "factory_serial"), "ue:foreign.serial_factory");
	expect(in_batch(p, "nPassword", "") && row_is(p, "nPassword", UE_A_DELETE, NULL, "backup_lacks"),
	       "ue:foreign.password_removed");
	expect(row_is(p, "omci_loid", UE_A_KEEP, NULL, "identity_next_start") && in_batch(p, "omci_lpwd", ""),
	       "ue:foreign.loid_kept_lpwd_removed");
	expect(in_batch(p, "sfp_a2_info", a2fs), "ue:foreign.a2_factory_serial");
	all = true;
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE)
			all &= ue_write_ok(&p->r[i], &other, NULL, ue_env_get(g_env, sizeof g_env, p->r[i].name) != NULL);
	expect(all, "ue:foreign.batch_writable_factory");
	/* the same batch on THIS module's archive: the writer refuses every identity row */
	bool none = true;
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].cls == UE_C_IDENTITY && (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE))
			none &= !ue_write_ok(&p->r[i], &same, NULL, true);
	expect(none, "ue:foreign.same_refused");
	/* a PLOAM password that is empty in its notation (hex: separators only) is no password: this module's is removed */
	static const struct kv C4[] = { { "network", "" }, { "gpon", "" }, { "gpon.onu.nSerial", "OTHR00000002" },
					{ "gpon.onu.ploam_password", " " }, { "gpon.onu.ploam_password_fmt", "hex" }, { NULL, NULL } };
	p = plan(T, NULL, C4, false, UE_V_DIFFER);
	expect(in_batch(p, "nPassword", ""), "ue:foreign.password_empty_removed");
	/* 3. the same archive on THIS module: nothing of the identity is written */
	p = plan(T, NULL, C2, true, UE_V_MATCH);
	bool untouched = true;
	for (u32 i = 0; i < p->nb; i++) untouched &= ue_class_of(p->bn[i]) != UE_C_IDENTITY;
	expect(untouched, "ue:foreign.same_module_untouched");
	/* 4. an archive without /etc/config/gpon: no identity to restore, nothing removed */
	static const struct kv C3[] = { { "network", "" }, { NULL, NULL } };
	p = plan(T, NULL, C3, false, UE_V_DIFFER);
	untouched = true;
	for (u32 i = 0; i < p->nb; i++) untouched &= ue_class_of(p->bn[i]) != UE_C_IDENTITY;
	expect(untouched, "ue:foreign.no_gpon_untouched");
	/* 5. an A2 image sfp_i2c's codec does not reproduce: refused, nothing of it written */
	const char *T5[] = { "gSerial=fake00000001", "nSerial=ISPX12345678", ka2nc, NULL };
	p = plan(T5, NULL, C1, false, UE_V_DIFFER);
	expect(p->id_refused && str_eq(p->id_refused, "a2_not_canonical") && !in_batch(p, "sfp_a2_info", NULL),
	       "ue:foreign.a2_refused");
	free(a2);
	free(a2fs);
	free(a2k);
	free(nc);
}

/* W876: THIS module's own archive leaves EXACTLY the backup's identity too — the r660 spare procedure's sequence (W852 §6 C):
 * another module's archive restored and booted (its PLOAM password in env nPassword and in the A2 image, mode 2), then the own
 * one, whose backup had no PLOAM password and no LOID pair anywhere */
static void t_rules_own_exact(const char *dir)
{
	char *a2 = slurp(dir, "a2_in.val", NULL), *a2k = slurp(dir, "a2_out_keep.val", NULL), *a2fs = slurp(dir, "a2_out_fs.val", NULL);
	char *own = slurp(dir, "a2_own_thr.val", NULL), *pw = slurp(dir, "a2_pw.val", NULL), *nc = slurp(dir, "a2_noncanon.val", NULL);
	static char kpw[1100], kown[1100], kk[1100], kin[1100], knc[1100];
	snprintf(kpw, sizeof kpw, "sfp_a2_info=%s", pw);
	snprintf(kown, sizeof kown, "sfp_a2_info=%s", own);
	snprintf(kk, sizeof kk, "sfp_a2_info=%s", a2k);
	snprintf(kin, sizeof kin, "sfp_a2_info=%s", a2);
	snprintf(knc, sizeof knc, "sfp_a2_info=%s", nc);
	struct ue_unit same;
	ue_unit_decide(&same, UE_V_MATCH, UE_V_MATCH, UE_V_UNKNOWN);
	/* the env after the other module's archive and its boot */
	const char *T[] = { "ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "ethaddr=02:00:00:00:00:10", "gSerial=fake00000001",
			    "goi_config=CUR-CAL", "nSerial=OTHR00000002", "nPassword=0x46 0x41 0x4b 0x45 0x50 0x57 0x42 0x42 0x42 0x42",
			    "omci_loid=OTHLOID00002", "omci_lpwd=OTHPW002", kpw, NULL };
	/* the own backup: its configuration has the serial only; its env had no PLOAM password, no LOID pair; its A2 image the
	 * identity fields of a2_out_keep (with other thresholds / DDM bytes than this env's) */
	const char *S[] = { "ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "ethaddr=02:00:00:00:00:10", "gSerial=fake00000001",
			    "goi_config=CUR-CAL", "nSerial=ISPX12345678", kown, NULL };
	static const struct kv CO[] = { { "network", "" }, { "gpon", "" }, { "gpon.onu.nSerial", "ISPX12345678" }, { NULL, NULL } };
	const struct ue_snap *s = snap_of(S);
	const struct ue_plan *p = plan(T, s, CO, true, UE_V_MATCH);
	expect(!p->id_refused, "ue:own.not_refused");
	expect(row_is(p, "nPassword", UE_A_DELETE, NULL, "backup_lacks") && in_batch(p, "nPassword", ""), "ue:own.password_removed");
	expect(in_batch(p, "omci_loid", "") && in_batch(p, "omci_lpwd", ""), "ue:own.loid_removed");
	expect(row_is(p, "nSerial", UE_A_KEEP, NULL, "identity_next_start") && !in_batch(p, "nSerial", NULL),
	       "ue:own.serial_from_config");
	/* the A2 image: only its identity fields from the backup's image — the thresholds / DDM bytes stay this env's (a2_in's) */
	expect(row_is(p, "sfp_a2_info", UE_A_SET, NULL, "identity_from_backup") && in_batch(p, "sfp_a2_info", a2k),
	       "ue:own.a2_identity_from_backup");
	expect(!in_batch(p, "goi_config", NULL) && !in_batch(p, "gSerial", NULL) && !in_batch(p, "ethaddr", NULL),
	       "ue:own.factory_untouched");
	bool all = true;
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE)
			all &= ue_write_ok(&p->r[i], &same, s, ue_env_get(g_env, sizeof g_env, p->r[i].name) != NULL);
	expect(all, "ue:own.batch_writable");
	/* the same batch WITHOUT the snapshot: the writer refuses every identity row (an older archive carries no evidence) */
	bool none = true;
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].cls == UE_C_IDENTITY && (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE))
			none &= !ue_write_ok(&p->r[i], &same, NULL, true);
	expect(none, "ue:own.no_snapshot_refused");
	/* the reverse: the credentials only the backup's env held go back into the env (this module's own values) */
	const char *T2[] = { "ver=x", "gSerial=fake00000001", "goi_config=CUR-CAL", "nSerial=ISPX12345678", kk, NULL };
	const char *S2[] = { "ver=x", "gSerial=fake00000001", "goi_config=CUR-CAL", "nSerial=ISPX12345678",
			     "nPassword=0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30", "omci_loid=OWNLOID00001", kin, NULL };
	s = snap_of(S2);
	p = plan(T2, s, CO, true, UE_V_MATCH);
	expect(row_is(p, "nPassword", UE_A_SET, "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30", "from_snapshot") &&
	       row_is(p, "omci_loid", UE_A_SET, "OWNLOID00001", "from_snapshot"), "ue:own.env_only_back");
	expect(in_batch(p, "sfp_a2_info", a2), "ue:own.a2_reverse");
	all = true;
	for (u32 i = 0; i < p->n; i++)
		if (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE)
			all &= ue_write_ok(&p->r[i], &same, s, ue_env_get(g_env, sizeof g_env, p->r[i].name) != NULL);
	expect(all, "ue:own.reverse_writable");
	/* a credential the backup's configuration holds: config_onu init applies it at the next start — never from the env */
	static const struct kv CP[] = { { "network", "" }, { "gpon", "" }, { "gpon.onu.ploam_password", "CFGPW00001" }, { NULL, NULL } };
	p = plan(T, snap_of(S), CP, true, UE_V_MATCH);
	expect(row_is(p, "nPassword", UE_A_KEEP, NULL, "identity_next_start") && !in_batch(p, "nPassword", NULL),
	       "ue:own.password_from_config");
	/* no serial anywhere in the backup: the factory serial, as on another module (the A2 serial is the backup image's) */
	const char *S3[] = { "ver=x", "gSerial=fake00000001", "goi_config=CUR-CAL", NULL };
	static const struct kv CN[] = { { "network", "" }, { "gpon", "" }, { NULL, NULL } };
	p = plan(T, snap_of(S3), CN, true, UE_V_MATCH);
	expect(row_is(p, "nSerial", UE_A_SET, "FAKE00000001", "factory_serial"), "ue:own.serial_factory");
	expect(row_is(p, "sfp_a2_info", UE_A_SET, NULL, "identity_fields_reset") && in_batch(p, "sfp_a2_info", a2fs),
	       "ue:own.a2_reset_without_backup_image");
	/* already the backup's: nothing written (a second restore of the same archive) */
	p = plan(T2, snap_of((const char *[]){ "ver=x", "gSerial=fake00000001", "nSerial=ISPX12345678", kown, NULL }), CO, true,
		 UE_V_MATCH);
	expect(row_is(p, "sfp_a2_info", UE_A_KEEP, NULL, "identity_from_backup") && !in_batch(p, "sfp_a2_info", NULL),
	       "ue:own.a2_unchanged_kept");
	/* an image sfp_i2c's codec does not reproduce: refused when an edit is needed, kept when none is */
	const char *T4[] = { "ver=x", "gSerial=fake00000001", "nSerial=ISPX12345678", knc, NULL };
	p = plan(T4, snap_of(S), CO, true, UE_V_MATCH);
	expect(p->id_refused && str_eq(p->id_refused, "a2_not_canonical") && !in_batch(p, "sfp_a2_info", NULL),
	       "ue:own.a2_refused");
	p = plan(T4, snap_of((const char *[]){ "ver=x", "nSerial=ISPX12345678", kin, NULL }), CO, true, UE_V_MATCH);
	expect(!p->id_refused && row_is(p, "sfp_a2_info", UE_A_KEEP, NULL, "identity_from_backup"), "ue:own.a2_noncanon_same_kept");
	p = plan(T4, snap_of((const char *[]){ "ver=x", "nSerial=ISPX12345678", "sfp_a2_info=begin-base64 644 sfp_a2_info @!!@", NULL }),
		 CO, true, UE_V_MATCH);
	expect(p->id_refused && str_eq(p->id_refused, "a2_backup_not_decodable"), "ue:own.a2_backup_broken_refused");
	/* this env LOST its stored A2 image: the backup's goes back only as the factory class does — the chip proven */
	const char *T6[] = { "ver=x", "gSerial=fake00000001", "nSerial=ISPX12345678", NULL };
	p = plan(T6, snap_of(S), CO, true, UE_V_MATCH);
	expect(row_is(p, "sfp_a2_info", UE_A_SET, own, "installed_missing") && !p->id_refused, "ue:own.a2_missing_installed");
	p = plan(T6, snap_of(S), CO, true, UE_V_UNKNOWN);
	expect(row_is(p, "sfp_a2_info", UE_A_SKIP, NULL, "missing_unproven") && !in_batch(p, "sfp_a2_info", NULL),
	       "ue:own.a2_missing_unproven");
	/* without /etc/config/gpon in the archive: no identity to restore, nothing written */
	static const struct kv CX[] = { { "network", "" }, { NULL, NULL } };
	p = plan(T, snap_of(S), CX, true, UE_V_MATCH);
	bool untouched = true;
	for (u32 i = 0; i < p->nb; i++) untouched &= ue_class_of(p->bn[i]) != UE_C_IDENTITY;
	expect(untouched, "ue:own.no_gpon_untouched");
	free(a2);
	free(a2k);
	free(a2fs);
	free(own);
	free(pw);
	free(nc);
}

static void t_rules_old_archive(void)
{
	/* no snapshot: only the configuration-sourced rows; the env-only settings and anchors stay as they are */
	const struct ue_plan *p = plan(CUR, NULL, CONF, true, UE_V_UNKNOWN);
	expect(row_is(p, "ipaddr", UE_A_SET, "192.168.1.1", "from_config"), "ue:old.ipaddr");
	expect(row_is(p, "asc0", UE_A_SET, "0", "from_config"), "ue:old.asc0_from_config");
	expect(row_is(p, "olt_type", UE_A_SKIP, NULL, "no_snapshot"), "ue:old.setting_untouched");
	expect(row_is(p, "mib_file", UE_A_SKIP, NULL, "no_reader"), "ue:old.no_reader");
	expect(row_is(p, "nOntVersion", UE_A_SKIP, NULL, "no_snapshot"), "ue:old.anchor_untouched");
	expect(row_is(p, "bootdelay", UE_A_SKIP, NULL, "no_snapshot"), "ue:old.uboot_untouched");
	expect(!in_batch(p, "mib_file", NULL) && !in_batch(p, "bootdelay", NULL) && !in_batch(p, "goi_config", NULL),
	       "ue:old.batch");
	/* no configuration either (an archive without /etc/config/network or gpon) */
	static const struct kv NONE[] = { { NULL, NULL } };
	p = plan(CUR, NULL, NONE, true, UE_V_UNKNOWN);
	expect(p->nb == 0, "ue:old.nothing");
	expect(row_is(p, "ipaddr", UE_A_SKIP, NULL, "not_in_archive"), "ue:old.lct_not_in_archive");
}

static void t_rules_conflict(void)
{
	/* the snapshot's env-only values against the restored configuration */
	static const char *const S[] = { "mib_file=data/env.ini", "omci_iop_mask=18", "olt_type=2", "asc0=1",
					 "ipaddr=192.168.1.50", "netmask=255.255.255.0", NULL };
	static const struct kv C[] = { { "network", "" }, { "gpon", "" }, { "network.lct.ipaddr", "192.168.1.1/24" },
				       { "gpon.onu.mib_file", "data/uci.ini" }, { "gpon.onu.omci_iop_mask", "18" },
				       { "gpon.default.olt_type", "1" }, { "gpon.onu.asc", "1" }, { NULL, NULL } };
	static const char *const CU[] = { "ver=x", "asc0=0", "ipaddr=192.168.1.1", "netmask=255.255.255.0", NULL };
	const struct ue_plan *p = plan(CU, snap_of(S), C, true, UE_V_MATCH);
	/* env-only settings: the snapshot's value (the env wins at start) */
	expect(row_is(p, "olt_type", UE_A_SET, "2", "from_snapshot"), "ue:conflict.olt_type");
	/* W1189 (§2 G5): no reader, so no conflict either — the configuration's option is the one in force */
	expect(row_is(p, "mib_file", UE_A_SKIP, NULL, "no_reader"), "ue:conflict.mib_no_reader");
	/* the console: the snapshot's state ("1" = off) over gpon.onu.asc '1' (on) */
	expect(row_is(p, "asc0", UE_A_SET, "1", "from_snapshot"), "ue:conflict.asc0_snapshot_wins");
	/* lct: the configuration's (CIDR form) over the snapshot's address */
	expect(row_is(p, "ipaddr", UE_A_KEEP, NULL, "from_config"), "ue:conflict.lct_config_wins");
	bool m = false, o = false, a = false, i = false, iop = false;
	for (u32 k = 0; k < p->conflicts && k < 8; k++) {
		m |= str_eq(p->conflict_names[k], "mib_file");
		o |= str_eq(p->conflict_names[k], "olt_type");
		a |= str_eq(p->conflict_names[k], "asc0");
		i |= str_eq(p->conflict_names[k], "ipaddr");
		iop |= str_eq(p->conflict_names[k], "omci_iop_mask");
	}
	expect(!m && o && a && i && !iop, "ue:conflict.reported");
}

static void t_rules_lct_console(void)
{
	/* W1178: the G-010S-A's U-Boot banner as its env carries it (the board fact's env tier, omng_board.h) */
	static const char *const CU[] = { "ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)", "asc0=0",
					  "ipaddr=10.0.0.1", "gatewayip=10.0.0.254", NULL };
	/* a CIDR list (the first entry is the one ip= can carry), a gateway that is not an address, the Nokia console value */
	static const struct kv C[] = { { "network", "" }, { "gpon", "" }, { "network.lct.ipaddr", "192.168.8.1/16 10.1.1.1/8" },
				       { "network.lct.gateway", "router" }, { NULL, NULL } };
	const struct ue_plan *p = plan(CU, NULL, C, true, UE_V_UNKNOWN);
	expect(row_is(p, "ipaddr", UE_A_SET, "192.168.8.1", NULL) && row_is(p, "netmask", UE_A_SET, "255.255.0.0", NULL),
	       "ue:lct.cidr");
	expect(row_is(p, "gatewayip", UE_A_SKIP, NULL, "gateway_invalid"), "ue:lct.gateway_invalid");
	expect(row_is(p, "asc0", UE_A_SET, "3", "from_config"), "ue:console.nokia_off");
	/* W1178: a bare "2015.04" names no board row (stock2's strstr did): the default console-off value; and the MA5671A's own
	 * U-Boot banner stays on "1" */
	static const char *const CB[] = { "ver=U-Boot 2015.04", "asc0=0", NULL };
	static const char *const CM[] = { "ver=U-Boot 2011.12-lantiq-gpon-1.2.24 (Nov 03 2014 - 22:46:28)", "asc0=0", NULL };
	static const struct kv C0[] = { { "network", "" }, { "gpon", "" }, { NULL, NULL } };
	expect(row_is(plan(CB, NULL, C0, true, UE_V_UNKNOWN), "asc0", UE_A_SET, "1", "from_config"), "ue:console.bare_2015_default");
	expect(row_is(plan(CM, NULL, C0, true, UE_V_UNKNOWN), "asc0", UE_A_SET, "1", "from_config"), "ue:console.ma5671a_off");
	/* W861: a gateway is restored only when it is a usable host of one of the LCT's subnets (co_lct_gw) — here the list's
	 * SECOND entry — and stock's 192.168.2.0 (another subnet's network address) is restored as no gateway */
	static const struct kv G1[] = { { "network", "" }, { "network.lct.ipaddr", "192.168.8.1/16 10.1.1.1/8" },
					{ "network.lct.gateway", "10.2.3.4" }, { NULL, NULL } };
	p = plan(CU, NULL, G1, true, UE_V_UNKNOWN);
	expect(row_is(p, "gatewayip", UE_A_SET, "10.2.3.4", "from_config"), "ue:lct.gateway_second_entry");
	static const struct kv G2[] = { { "network", "" }, { "network.lct.ipaddr", "192.168.1.10" },
					{ "network.lct.netmask", "255.255.255.0" }, { "network.lct.gateway", "192.168.2.0" },
					{ NULL, NULL } };
	p = plan(CU, NULL, G2, true, UE_V_UNKNOWN);
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, "gateway_unusable"), "ue:lct.gateway_unusable_deleted");
	static const struct kv G3[] = { { "network", "" }, { "network.lct.ipaddr", "10.0.0.1/24" },
					{ "network.lct.gateway", "10.0.0.255" }, { NULL, NULL } };
	p = plan(CU, NULL, G3, true, UE_V_UNKNOWN);
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, "gateway_unusable"), "ue:lct.gateway_broadcast_deleted");
	static const struct kv C2[] = { { "network", "" }, { "network.lct.ipaddr", "300.1.1.1" }, { NULL, NULL } };
	p = plan(CU, NULL, C2, true, UE_V_UNKNOWN);
	expect(row_is(p, "ipaddr", UE_A_SKIP, NULL, "address_invalid") && !in_batch(p, "ipaddr", NULL), "ue:lct.invalid");
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, NULL), "ue:lct.gateway_absent_deleted");
	expect(!ue_plan_find(p, "asc0") || row_is(p, "asc0", UE_A_SKIP, NULL, NULL), "ue:console.no_source");
	/* W876: NO gateway configured (lct.sh dropped stock's unusable one) — the env's / the backup's is removed / not put back,
	 * and the row says why (gateway_unusable); a usable one the configuration lacks is the plain "removed" (from_config) */
	static const char *const CS[] = { "ver=x", "ipaddr=192.168.1.10", "netmask=255.255.255.0", "gatewayip=192.168.2.0", NULL };
	static const char *const CN[] = { "ver=x", "ipaddr=192.168.1.10", "netmask=255.255.255.0", NULL };
	static const struct kv G4[] = { { "network", "" }, { "network.lct.ipaddr", "192.168.1.10" },
					{ "network.lct.netmask", "255.255.255.0" }, { NULL, NULL } };
	p = plan(CS, NULL, G4, true, UE_V_UNKNOWN);
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, "gateway_unusable"), "ue:lct.gateway_unusable_absent");
	p = plan(CN, snap_of(CS), G4, true, UE_V_MATCH);
	expect(row_is(p, "gatewayip", UE_A_KEEP, NULL, "gateway_unusable") && !in_batch(p, "gatewayip", NULL),
	       "ue:lct.gateway_unusable_not_back");
	static const char *const CU2[] = { "ver=x", "ipaddr=192.168.1.10", "netmask=255.255.255.0", "gatewayip=192.168.1.254", NULL };
	p = plan(CU2, NULL, G4, true, UE_V_UNKNOWN);
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, "from_config"), "ue:lct.gateway_usable_removed");
}

static void t_rules_factory_install(void)
{
	/* the env LOST its calibration; the archive is this module's (chip matched) */
	static const char *const CU[] = { "ver=x", "ethaddr=02:00:00:00:00:10", NULL };
	static const char *const S[] = { "goi_config=NOT-AN-ARCHIVE", "gSerial=fake00000001", "tx_fault_pin=4", NULL };
	static const struct kv C[] = { { NULL, NULL } };
	const struct ue_plan *p = plan(CU, snap_of(S), C, true, UE_V_MATCH);
	expect(row_is(p, "gSerial", UE_A_SET, "fake00000001", "installed_missing"), "ue:factory.installed");
	expect(row_is(p, "tx_fault_pin", UE_A_SET, "4", "installed_missing"), "ue:factory.installed2");
	expect(row_is(p, "goi_config", UE_A_SKIP, NULL, "calibration_invalid"), "ue:factory.calibration_must_parse");
	/* same module by the calibration only (chip unknown): not proven enough to install */
	struct ue_in in = { 0 };
	(void)in;
	mkenv(g_env, sizeof g_env, CU);
	g_cfg = C;
	struct ue_in i2 = { g_env, sizeof g_env, snap_of(S), cfg, NULL, { 0 }, true, NULL };
	ue_unit_decide(&i2.unit, UE_V_UNKNOWN, UE_V_UNKNOWN, UE_V_MATCH);
	ue_plan_restore(&i2, &g_p);
	expect(row_is(&g_p, "gSerial", UE_A_SKIP, NULL, "missing_unproven"), "ue:factory.unproven");
}

static void t_rules_uboot(void)
{
	/* the snapshot's baudrate does not agree with the console= token it keeps: the validator refuses the U-Boot rows */
	static const char *const S[] = {
		"baudrate=57600", "bootdelay=0",
		"flashargs=setenv bootargs console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1", NULL };
	static const struct kv C[] = { { NULL, NULL } };
	const struct ue_plan *p = plan(CUR, snap_of(S), C, true, UE_V_MATCH);
	expect(!strncmp(p->uboot_refused, "console_baud", 12), "ue:uboot.refused_code");
	expect(row_is(p, "baudrate", UE_A_SKIP, NULL, "uboot_invalid") && row_is(p, "bootdelay", UE_A_SKIP, NULL, "uboot_invalid"),
	       "ue:uboot.refused_rows");
	expect(!in_batch(p, "baudrate", NULL) && !in_batch(p, "bootdelay", NULL), "ue:uboot.refused_batch");
	/* a custom script on the snapshot's side: skipped, never written */
	static const char *const S2[] = { "flashargs=setenv bootargs foo;reset", NULL };
	p = plan(CUR, snap_of(S2), C, true, UE_V_MATCH);
	expect(row_is(p, "flashargs", UE_A_SKIP, NULL, "custom_script"), "ue:uboot.custom_snapshot");
	/* absent bootdelay / baudrate in the snapshot: the module's own stay */
	expect(row_is(p, "bootdelay", UE_A_KEEP, NULL, "absent_kept"), "ue:uboot.absent_kept");
}

static void t_rules_noaddip(void)
{
	/* a slot WITHOUT addip: the configuration is what it runs on; the env's LCT values are the other slot's — the snapshot's,
	 * never the configuration's (config_onu's own rule: not a change to persist) */
	static const char *const S[] = { "ipaddr=192.168.1.10", "netmask=255.255.255.0", NULL };
	static const char *const CU[] = { "ver=x", "ipaddr=192.168.1.77", "netmask=255.255.0.0", "gatewayip=192.168.1.254", NULL };
	g_addip = false;
	const struct ue_plan *p = plan(CU, snap_of(S), CONF, true, UE_V_MATCH);
	expect(row_is(p, "ipaddr", UE_A_SET, "192.168.1.10", "from_snapshot") && row_is(p, "netmask", UE_A_SET, "255.255.255.0", NULL),
	       "ue:noaddip.from_snapshot");
	expect(row_is(p, "gatewayip", UE_A_DELETE, NULL, "from_snapshot"), "ue:noaddip.gateway");
	expect(!p->conflicts || !str_eq(p->conflict_names[0], "ipaddr"), "ue:noaddip.no_conflict");
	p = plan(CU, NULL, CONF, true, UE_V_MATCH);
	expect(row_is(p, "ipaddr", UE_A_SKIP, NULL, "no_snapshot") && !in_batch(p, "ipaddr", NULL), "ue:noaddip.old_archive_untouched");
	g_addip = true;
}

static void t_write_ok(void)
{
	struct ue_unit same, other;
	ue_unit_decide(&same, UE_V_MATCH, UE_V_MATCH, UE_V_UNKNOWN);
	ue_unit_decide(&other, UE_V_DIFFER, UE_V_DIFFER, UE_V_UNKNOWN);
	struct ue_row r;
#define ROW(n, a, v) (r = (struct ue_row){ n, ue_class_of(n), a, v, "t" }, &r)
	expect(ue_write_ok(ROW("ipaddr", UE_A_SET, "1.2.3.4"), &other, NULL, true), "ue:write.lct");
	expect(ue_write_ok(ROW("mib_file", UE_A_DELETE, NULL), &other, NULL, true), "ue:write.setting_delete");
	expect(!ue_write_ok(ROW("ipaddr", UE_A_KEEP, NULL), &same, NULL, true), "ue:write.keep_not_written");
	expect(!ue_write_ok(ROW("ipaddr", UE_A_SET, ""), &same, NULL, true), "ue:write.empty_set");
	expect(!ue_write_ok(ROW("goi_config", UE_A_DELETE, NULL), &same, NULL, true), "ue:write.goi_delete");
	expect(!ue_write_ok(ROW("ethaddr", UE_A_DELETE, NULL), &same, NULL, true), "ue:write.ethaddr_delete");
	expect(!ue_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &same, NULL, true), "ue:write.npassword_delete");
	expect(!ue_write_ok(ROW("nSerial", UE_A_SET, "X"), &same, NULL, true), "ue:write.identity_set");
	expect(!ue_write_ok(ROW("omci_loid", UE_A_DELETE, NULL), &same, NULL, true), "ue:write.loid_delete");
	expect(!ue_write_ok(ROW("committed_image", UE_A_SET, "1"), &same, NULL, true), "ue:write.boot");
	expect(!ue_write_ok(ROW("max_kernel_size", UE_A_SET, "300000"), &same, NULL, true), "ue:write.mks");
	expect(!ue_write_ok(ROW("reboottry", UE_A_SET, "0"), &same, NULL, true), "ue:write.runtime");
	expect(!ue_write_ok(ROW("zz_unknown", UE_A_SET, "1"), &same, NULL, true), "ue:write.unknown");
	expect(!ue_write_ok(ROW("asc", UE_A_SET, "1"), &same, NULL, true), "ue:write.asc");
	/* Q4 (W848): the identity class only on ANOTHER module's archive, and only in its own direction */
	expect(ue_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &other, NULL, true), "ue:write.foreign_npassword_delete");
	expect(ue_write_ok(ROW("omci_loid", UE_A_DELETE, NULL), &other, NULL, true), "ue:write.foreign_loid_delete");
	expect(!ue_write_ok(ROW("nPassword", UE_A_SET, "0x41"), &other, NULL, true), "ue:write.foreign_npassword_set");
	expect(!ue_write_ok(ROW("omci_loid", UE_A_SET, "X"), &other, NULL, true), "ue:write.foreign_loid_set");
	expect(ue_write_ok(ROW("nSerial", UE_A_SET, "FAKE00000001"), &other, NULL, true), "ue:write.foreign_serial_factory");
	expect(!ue_write_ok(ROW("nSerial", UE_A_SET, "fake00000001"), &other, NULL, true) &&
	       !ue_write_ok(ROW("nSerial", UE_A_SET, "OTHR0000000G"), &other, NULL, true), "ue:write.foreign_serial_other");
	expect(!ue_write_ok(ROW("nSerial", UE_A_DELETE, NULL), &other, NULL, true), "ue:write.foreign_serial_delete");
	expect(ue_write_ok(ROW("sfp_a2_info", UE_A_SET, "begin-base64 644 sfp_a2_info @x"), &other, NULL, true), "ue:write.foreign_a2_set");
	expect(!ue_write_ok(ROW("sfp_a2_info", UE_A_DELETE, NULL), &other, NULL, true), "ue:write.foreign_a2_delete");
	expect(!ue_write_ok(ROW("sfp_a2_info", UE_A_SET, "begin-base64 644 sfp_a2_info @x"), &same, NULL, true), "ue:write.same_a2_set");
	expect(!ue_write_ok(ROW("nSerial", UE_A_SET, "FAKE00000001"), &same, NULL, true), "ue:write.same_serial_set");
	expect(!ue_write_ok(ROW("goi_config", UE_A_DELETE, NULL), &other, NULL, true) &&
	       !ue_write_ok(ROW("ethaddr", UE_A_DELETE, NULL), &other, NULL, true), "ue:write.foreign_factory_delete");
	expect(ue_write_ok(ROW("asc0", UE_A_SET, "0"), &other, NULL, true), "ue:write.asc0");
	expect(ue_write_ok(ROW("ethaddr", UE_A_SET, "02:00:00:00:00:01"), &same, NULL, true), "ue:write.ethaddr_same");
	expect(!ue_write_ok(ROW("ethaddr", UE_A_SET, "02:00:00:00:00:01"), &other, NULL, true), "ue:write.ethaddr_other");
	expect(ue_write_ok(ROW("gSerial", UE_A_SET, "x"), &same, NULL, false), "ue:write.factory_missing_same");
	expect(!ue_write_ok(ROW("gSerial", UE_A_SET, "x"), &same, NULL, true), "ue:write.factory_present");
	expect(!ue_write_ok(ROW("gSerial", UE_A_SET, "x"), &other, NULL, false), "ue:write.factory_other");
	expect(!ue_write_ok(ROW("goi_config", UE_A_SET, "x"), &other, NULL, false), "ue:write.goi_other");
	/* a row whose class does not belong to its name */
	r = (struct ue_row){ "committed_image", UE_C_LCT, UE_A_SET, "1", "t" };
	expect(!ue_write_ok(&r, &same, NULL, true), "ue:write.class_lie");
	/* W876: this module's own archive WITH its snapshot — a value only as the backup's env held it, a delete only of what it
	 * did not hold, nSerial never deleted */
	static const char *const SN[] = { "nSerial=OWNS00000001", "omci_loid=OWNLOID", "nPassword=0x30 0x30", NULL };
	const struct ue_snap *s = snap_of(SN);
	expect(ue_write_ok(ROW("nSerial", UE_A_SET, "OWNS00000001"), &same, s, true), "ue:write.own_serial_snapshot");
	expect(!ue_write_ok(ROW("nSerial", UE_A_SET, "OTHR00000002X"), &same, s, true), "ue:write.own_serial_other");
	expect(ue_write_ok(ROW("nSerial", UE_A_SET, "FAKE00000001"), &same, s, true), "ue:write.own_serial_factory");
	expect(!ue_write_ok(ROW("nSerial", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_serial_delete");
	expect(ue_write_ok(ROW("omci_loid", UE_A_SET, "OWNLOID"), &same, s, true), "ue:write.own_loid_snapshot");
	expect(!ue_write_ok(ROW("omci_loid", UE_A_SET, "OTHLOID"), &same, s, true), "ue:write.own_loid_other");
	expect(!ue_write_ok(ROW("omci_loid", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_loid_held_delete");
	expect(!ue_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_password_held_delete");
	expect(!ue_write_ok(ROW("nPassword", UE_A_SET, "0x31 0x31"), &same, s, true), "ue:write.own_password_other");
	static const char *const SE[] = { "nSerial=OWNS00000001", NULL };
	s = snap_of(SE);
	expect(ue_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_password_lacking_delete");
	expect(ue_write_ok(ROW("omci_lpwd", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_lpwd_lacking_delete");
	expect(ue_write_ok(ROW("sfp_a2_info", UE_A_SET, "begin-base64 644 sfp_a2_info @x"), &same, s, true), "ue:write.own_a2_set");
	expect(!ue_write_ok(ROW("sfp_a2_info", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_a2_delete");
	expect(!ue_write_ok(ROW("goi_config", UE_A_DELETE, NULL), &same, s, true) &&
	       !ue_write_ok(ROW("ethaddr", UE_A_DELETE, NULL), &same, s, true), "ue:write.own_factory_delete");
#undef ROW
}

/* ============================================================================================== the reset (W844, TASKS #637) */
static void t_reset_small(void)
{
	char fs[13];
	expect(ue_factory_serial("fake00000001", fs) && str_eq(fs, "FAKE00000001"), "ue:reset.fserial_upper");
	expect(ue_factory_serial("<UNIT-GPON-SERIAL>", fs) && str_eq(fs, "<UNIT-GPON-SERIAL>"), "ue:reset.fserial_plain");
	expect(!ue_factory_serial("FAKE0000000G", fs), "ue:reset.fserial_nothex");
	expect(!ue_factory_serial("FAKE0000001", fs) && !ue_factory_serial("FAKE000000011", fs), "ue:reset.fserial_len");
	expect(!ue_factory_serial("FA E00000001", fs) && !ue_factory_serial(NULL, fs) && !ue_factory_serial("", fs),
	       "ue:reset.fserial_vendor");
	/* the running slot from /proc/mtd's names: lib/mtd's mtd_slot_by_names (tests/lib_test.c, W908) */
	int sl, st;
	expect(ue_marker_parse("0", &sl, &st) && sl == 0 && st == 1, "ue:reset.marker0");
	expect(ue_marker_parse("1:2", &sl, &st) && sl == 1 && st == 2, "ue:reset.marker1_2");
	expect(!ue_marker_parse("2", &sl, &st) && !ue_marker_parse("0:1", &sl, &st) && !ue_marker_parse("0:2x", &sl, &st) &&
	       !ue_marker_parse(NULL, &sl, &st) && !ue_marker_parse("", &sl, &st), "ue:reset.marker_bad");
}

/* W880: this start's ip= as U-Boot builds it from the env the reset leaves (the expected strings typed by hand from the kernel's
 * field order client-ip:server-ip:gw-ip:netmask:hostname:device:autoconf) */
static void t_reset_boot_ip(void)
{
	char o[128];
	const char *now[UE_BIP_N] = { "192.168.1.1", NULL, "255.255.255.0" };
	const char *stock[UE_BIP_N] = { "192.168.1.10", "192.168.2.0", "255.255.255.0" };     /* Huawei's factory env */
	expect(ue_reset_boot_ip("192.168.1.10:192.168.1.2:192.168.2.0:255.255.255.0:::off", stock, now, o, sizeof o) == 1 &&
	       str_eq(o, "192.168.1.1:192.168.1.2::255.255.255.0:::off"), "ue:bootip.stock_env");
	const char *nogw[UE_BIP_N] = { "192.168.1.10", NULL, "255.255.255.0" };              /* the r660 spare's ip= (no gateway) */
	expect(ue_reset_boot_ip("192.168.1.10:192.168.1.2::255.255.255.0:::off", nogw, now, o, sizeof o) == 1 &&
	       str_eq(o, "192.168.1.1:192.168.1.2::255.255.255.0:::off"), "ue:bootip.no_gateway");
	const char *live[UE_BIP_N] = { "10.20.30.40", "10.20.30.254", "255.255.0.0" };
	expect(ue_reset_boot_ip("10.20.30.40:10.20.30.2:10.20.30.254:255.255.0.0:host-1:lct0:off", live, now, o, sizeof o) == 1 &&
	       str_eq(o, "192.168.1.1:10.20.30.2::255.255.255.0:host-1:lct0:off"), "ue:bootip.every_field");
	/* already the reset's (a retry start: U-Boot built it from the reset env): nothing */
	expect(ue_reset_boot_ip("192.168.1.1:192.168.1.2::255.255.255.0:::off", now, now, o, sizeof o) == 0 && !o[0],
	       "ue:bootip.already_reset");
	/* a field U-Boot did NOT build from its variable (another value there) stays: what the next start hands over too */
	expect(ue_reset_boot_ip("192.168.1.10:192.168.1.2:9.9.9.9:255.255.255.0:::off", stock, now, o, sizeof o) == 1 &&
	       str_eq(o, "192.168.1.1:192.168.1.2:9.9.9.9:255.255.255.0:::off"), "ue:bootip.foreign_field_kept");
	expect(ue_reset_boot_ip("7.7.7.7:192.168.1.2:9.9.9.9:255.0.0.0:::off", stock, now, o, sizeof o) == 0 && !o[0],
	       "ue:bootip.not_from_env");
	/* absent variables expand to empty fields: an env without netmask gets the reset's */
	const char *nomask[UE_BIP_N] = { "192.168.1.10", NULL, NULL };
	expect(ue_reset_boot_ip("192.168.1.10:192.168.1.2:::::off", nomask, now, o, sizeof o) == 1 &&
	       str_eq(o, "192.168.1.1:192.168.1.2::255.255.255.0:::off"), "ue:bootip.absent_vars");
	/* fields that are not there are not added; a short ip= keeps its length */
	expect(ue_reset_boot_ip("192.168.1.10", stock, now, o, sizeof o) == 1 && str_eq(o, "192.168.1.1"), "ue:bootip.short");
	expect(ue_reset_boot_ip("192.168.1.10:192.168.1.2", stock, now, o, sizeof o) == 1 && str_eq(o, "192.168.1.1:192.168.1.2"),
	       "ue:bootip.short2");
	/* the server-ip field (2nd) and fields 5+ are never touched, even when they equal a variable's value */
	expect(ue_reset_boot_ip("1.1.1.1:192.168.1.10:1.1.1.1:1.1.1.1:192.168.1.10", stock, now, o, sizeof o) == 0 && !o[0],
	       "ue:bootip.positions");
	expect(ue_reset_boot_ip("", stock, now, o, sizeof o) == 0 && !o[0] && ue_reset_boot_ip(NULL, stock, now, o, sizeof o) == 0,
	       "ue:bootip.empty");
	expect(ue_reset_boot_ip("192.168.1.10:192.168.1.2:192.168.2.0:255.255.255.0:::off", stock, now, o, 20) == -1 && !o[0],
	       "ue:bootip.too_small");
	expect(ue_reset_boot_ip("a:b:c:d:e:f:g:h:i:j:k:l:m:n:o:p:q", stock, now, o, sizeof o) == -1 && !o[0], "ue:bootip.too_many");
	expect(ue_reset_boot_ip("a:b:c:d:e:f:g:h:i:j:k:l:m:n:o:p", stock, now, o, sizeof o) == 0, "ue:bootip.sixteen");
}

static void t_reset_a2(const char *dir)
{
	char *in = slurp(dir, "a2_in.val", NULL), *fs = slurp(dir, "a2_out_fs.val", NULL), *kp = slurp(dir, "a2_out_keep.val", NULL);
	char *nc = slurp(dir, "a2_noncanon.val", NULL);
	static char out[1100];
	const char *why;
	expect(ue_a2_reset(in, "FAKE00000001", 0, out, sizeof out, &why) == 0 && str_eq(out, fs), "ue:reset.a2_factory_serial");
	expect(ue_a2_reset(in, NULL, 0, out, sizeof out, &why) == 0 && str_eq(out, kp), "ue:reset.a2_serial_kept");
	expect(ue_a2_reset(fs, "FAKE00000001", 0, out, sizeof out, &why) == 0 && str_eq(out, fs), "ue:reset.a2_idempotent");
	expect(ue_a2_reset(nc, NULL, 0, out, sizeof out, &why) == -1 && str_eq(why, "a2_not_canonical"), "ue:reset.a2_noncanon");
	expect(ue_a2_reset("garbage", NULL, 0, out, sizeof out, &why) == -1, "ue:reset.a2_garbage");
	expect(ue_a2_reset(in, NULL, 0, out, 100, &why) == -1, "ue:reset.a2_small_buffer");
	/* a truncated image (the first 400 base64 characters + the end mark) is not rewritten */
	char tr[600];
	snprintf(tr, sizeof tr, "%.400s@====@", in);
	expect(ue_a2_reset(tr, NULL, 0, out, sizeof out, &why) == -1, "ue:reset.a2_truncated");
	free(in); free(fs); free(kp); free(nc);
}

/* the reset batch on a synthetic env holding every class */
static const struct ue_row *rrow(const struct ue_plan *p, const char *n) { return ue_plan_find(p, n); }
static int ract(const struct ue_plan *p, const char *n) { const struct ue_row *r = rrow(p, n); return r ? r->act : -1; }
static bool rs_in(const struct ue_plan *p, const char *n, const char *v)
{
	for (u32 i = 0; i < p->nb; i++)
		if (str_eq(p->bn[i], n)) return v ? str_eq(p->bv[i], v) : !p->bv[i][0];
	return false;
}

static void t_reset_plan(const char *dir)
{
	char *goi = slurp(dir, "goi_a.val", NULL), *a2 = slurp(dir, "a2_in.val", NULL), *a2fs = slurp(dir, "a2_out_fs.val", NULL);
	char *nc = slurp(dir, "a2_noncanon.val", NULL);
	static char kgoi[70000], ka2[1100], ka2nc[1100];
	snprintf(kgoi, sizeof kgoi, "goi_config=%s", goi);
	snprintf(ka2, sizeof ka2, "sfp_a2_info=%s", a2);
	snprintf(ka2nc, sizeof ka2nc, "sfp_a2_info=%s", nc);
	const char *E[] = { "ver=U-Boot 2011.12-lantiq-gpon-1.2.24", "bootdelay=3", "baudrate=115200", "committed_image=0",
			    "image0_is_valid=1", "image1_is_valid=1", "image0_version=r1", "max_kernel_size=300000",
			    "ethaddr=02:00:00:00:00:10", "ipaddr=192.168.1.10", "netmask=255.255.0.0", "gatewayip=192.168.1.254",
			    "asc0=1", "asc=1", "nSerial=ISPX12345678", "gSerial=fake00000001", "nPassword=0x41 0x41",
			    "omci_loid=FAKELOID0001", "omci_lpwd=FAKEPW01", kgoi, "goi_calibrated=1", "sfp_a0_low_128=FAKEA0",
			    ka2, "tx_fault_pin=12", "nOntVersion=V1", "nOmcidVersion=V2", "mib_file=data/x.ini", "olt_type=2",
			    "sgmii_mode=5", "reboottry=0", "rebootcause=3", "nDyingGaspEnable=0", "trial_revert_min=10",
			    "swlog_0=x", "ssh_password=x", "serverip=192.168.1.2", "zz_unknown=keepme", "pp_reset=0", NULL };
	static u8 env[80000];
	mkenv(env, sizeof env, E);
	static struct ue_plan p;
	struct ue_reset_out o;
	struct ue_reset_in in = { env, sizeof env, "0:2" };
	expect(ue_plan_reset(&in, &p, &o) == 0 && !o.refused, "ue:reset.plan_ok");
	expect(str_eq(o.serial, "factory") && str_eq(o.a2, "reset"), "ue:reset.plan_out");
	expect(rs_in(&p, "nSerial", "FAKE00000001"), "ue:reset.serial_set");
	expect(rs_in(&p, "sfp_a2_info", a2fs), "ue:reset.a2_set");
	expect(rs_in(&p, "nPassword", NULL) && rs_in(&p, "omci_loid", NULL) && rs_in(&p, "omci_lpwd", NULL),
	       "ue:reset.credentials_deleted");
	expect(rs_in(&p, "ipaddr", UE_LCT_DEFAULT_ADDR) && rs_in(&p, "netmask", UE_LCT_DEFAULT_MASK) &&
	       rs_in(&p, "gatewayip", NULL), "ue:reset.lct_default");
	expect(rs_in(&p, "nOntVersion", NULL) && rs_in(&p, "nOmcidVersion", NULL), "ue:reset.anchors_deleted");
	expect(rs_in(&p, "mib_file", NULL) && rs_in(&p, "olt_type", NULL) && rs_in(&p, "sgmii_mode", NULL),
	       "ue:reset.settings_deleted");
	expect(rs_in(&p, "reboottry", NULL) && rs_in(&p, "trial_revert_min", NULL) && rs_in(&p, "nDyingGaspEnable", NULL),
	       "ue:reset.runtime_deleted");
	expect(rs_in(&p, "swlog_0", NULL) && rs_in(&p, "ssh_password", NULL), "ue:reset.leftover_deleted");
	expect(rs_in(&p, "pp_reset", "0:2"), "ue:reset.marker_stage2");
	/* kept: nothing in the batch for these */
	static const char *const KEEP[] = { "goi_config", "goi_calibrated", "ethaddr", "gSerial", "sfp_a0_low_128", "tx_fault_pin",
					    "committed_image", "image0_is_valid", "image1_is_valid", "image0_version", "max_kernel_size",
					    "bootdelay", "baudrate", "asc0", "asc", "serverip", "ver", "zz_unknown" };
	bool kept = true;
	for (u32 i = 0; i < ARRAY_LEN(KEEP); i++) {
		kept &= ract(&p, KEEP[i]) == UE_A_KEEP;
		for (u32 k = 0; k < p.nb; k++) kept &= !str_eq(p.bn[k], KEEP[i]);
	}
	expect(kept, "ue:reset.kept");
	if (p.nb != 20) for (u32 i = 0; i < p.nb; i++) SAY("  batch %s\n", p.bn[i]);
	expect(p.nb == 20, "ue:reset.batch_size");  /* nSerial + a2 + 3 credentials + 3 lct + 2 anchors + 3 settings + 4 runtime + 2 leftover + marker */
	/* every row of the plan passes the reset writer's rule from a committed marker */
	struct ue_rw w = { UE_RW_RUN, 0, true, NULL };
	bool all = true;
	for (u32 i = 0; i < p.n; i++)
		if (p.r[i].act == UE_A_SET || p.r[i].act == UE_A_DELETE)
			all &= ue_reset_write_ok(&p.r[i], &w, ue_env_get(env, sizeof env, p.r[i].name) != NULL);
	expect(all, "ue:reset.plan_rows_writable");
	/* the same plan from an unarmed writer: refused (the nPassword delete, the rest) */
	w.marker_committed = false;
	expect(!ue_reset_write_ok(ue_plan_find(&p, "nPassword"), &w, true), "ue:reset.unarmed_refused");
	/* idempotent: the env the batch leaves plans to nothing but keeps */
	static u8 env2[80000];
	memcpy(env2, env, sizeof env2);
	for (u32 i = 0; i < p.nb; i++) {
		bool ch;
		expect(uenv_set(env2, sizeof env2, p.bn[i], p.bv[i], &ch) == 0, "ue:reset.apply");
	}
	static struct ue_plan p2;
	struct ue_reset_in in2 = { env2, sizeof env2, "0:2" };
	expect(ue_plan_reset(&in2, &p2, &o) == 0 && p2.nb == 0 && str_eq(o.a2, "unchanged"), "ue:reset.idempotent");
	/* without a usable gSerial: nSerial kept, the A2 serial field kept */
	const char *E2[] = { kgoi, "nSerial=ISPX12345678", "gSerial=junk", ka2, NULL };
	mkenv(env2, sizeof env2, E2);
	in2.marker_want = NULL;
	char *a2kp = slurp(dir, "a2_out_keep.val", NULL);
	expect(ue_plan_reset(&in2, &p2, &o) == 0 && !o.refused && str_eq(o.serial, "kept") && ract(&p2, "nSerial") == UE_A_KEEP &&
	       rs_in(&p2, "sfp_a2_info", a2kp) && !rrow(&p2, "pp_reset"), "ue:reset.serial_kept");
	/* no calibration / a broken one / an A2 image the codec does not reproduce: refused */
	const char *E3[] = { "nSerial=X", NULL };
	mkenv(env2, sizeof env2, E3);
	expect(ue_plan_reset(&in2, &p2, &o) == 0 && str_eq(o.refused, "calibration_missing"), "ue:reset.refuse_no_calibration");
	const char *E4[] = { "goi_config=begin-base64 644 x @AAAA@====@", NULL };
	mkenv(env2, sizeof env2, E4);
	expect(ue_plan_reset(&in2, &p2, &o) == 0 && str_eq(o.refused, "calibration_invalid"), "ue:reset.refuse_bad_calibration");
	const char *E5[] = { kgoi, ka2nc, NULL };
	mkenv(env2, sizeof env2, E5);
	expect(ue_plan_reset(&in2, &p2, &o) == 0 && str_eq(o.refused, "a2_invalid") && ract(&p2, "sfp_a2_info") == UE_A_SKIP,
	       "ue:reset.refuse_a2");
	free(goi); free(a2); free(a2fs); free(nc); free(a2kp);
}

static void t_reset_write(void)
{
	struct ue_row r;
	struct ue_rw run = { UE_RW_RUN, 0, true, NULL }, unarmed = { UE_RW_RUN, 0, false, NULL }, mark = { UE_RW_MARK, 1, false, NULL },
		     slot = { UE_RW_SLOT, 0, false, NULL }, cancel = { UE_RW_CANCEL, 0, false, NULL };
#define ROW(n, a, v) (r = (struct ue_row){ n, ue_class_of(n), a, v, "t" }, &r)
	/* the exception: nPassword's delete, armed only by a committed reset of the booting slot */
	expect(ue_reset_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &run, true), "ue:rw.npassword_armed");
	expect(!ue_reset_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &unarmed, true), "ue:rw.npassword_unarmed");
	expect(!ue_reset_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &mark, true), "ue:rw.npassword_mark");
	expect(!ue_reset_write_ok(ROW("nPassword", UE_A_SET, "0x30"), &run, true), "ue:rw.npassword_set");
	/* the other protected names: never deleted, armed or not */
	expect(!ue_reset_write_ok(ROW("nSerial", UE_A_DELETE, NULL), &run, true), "ue:rw.nserial_delete");
	expect(!ue_reset_write_ok(ROW("goi_config", UE_A_DELETE, NULL), &run, true), "ue:rw.goi_delete");
	expect(!ue_reset_write_ok(ROW("ethaddr", UE_A_DELETE, NULL), &run, true), "ue:rw.ethaddr_delete");
	expect(!ue_reset_write_ok(ROW("goi_config", UE_A_SET, "x"), &run, true), "ue:rw.goi_set");
	expect(!ue_reset_write_ok(ROW("ethaddr", UE_A_SET, "02:00:00:00:00:01"), &run, true), "ue:rw.ethaddr_set");
	expect(!ue_reset_write_ok(ROW("gSerial", UE_A_DELETE, NULL), &run, true), "ue:rw.gserial_delete");
	expect(!ue_reset_write_ok(ROW("goi_calibrated", UE_A_DELETE, NULL), &run, true), "ue:rw.goi_calibrated_delete");
	expect(!ue_reset_write_ok(ROW("sfp_a0_low_128", UE_A_DELETE, NULL), &run, true), "ue:rw.a0_delete");
	expect(!ue_reset_write_ok(ROW("tx_fault_pin", UE_A_DELETE, NULL), &run, true), "ue:rw.factory_delete");
	/* the serial: set to a serial's form only */
	expect(ue_reset_write_ok(ROW("nSerial", UE_A_SET, "FAKE00000001"), &run, true), "ue:rw.nserial_set");
	expect(!ue_reset_write_ok(ROW("nSerial", UE_A_SET, "fake00000001"), &run, true), "ue:rw.nserial_lower");
	expect(!ue_reset_write_ok(ROW("nSerial", UE_A_SET, "FAKE00000001"), &unarmed, true), "ue:rw.nserial_unarmed");
	expect(ue_reset_write_ok(ROW("sfp_a2_info", UE_A_SET, "begin-base64 644 sfp_a2_info @x"), &run, true), "ue:rw.a2_set");
	expect(!ue_reset_write_ok(ROW("sfp_a2_info", UE_A_DELETE, NULL), &run, true), "ue:rw.a2_delete");
	expect(ue_reset_write_ok(ROW("omci_loid", UE_A_DELETE, NULL), &run, true), "ue:rw.loid_delete");
	expect(!ue_reset_write_ok(ROW("omci_loid", UE_A_SET, "x"), &run, true), "ue:rw.loid_set");
	/* the LCT: the default only */
	expect(ue_reset_write_ok(ROW("ipaddr", UE_A_SET, UE_LCT_DEFAULT_ADDR), &run, true), "ue:rw.lct_default");
	expect(!ue_reset_write_ok(ROW("ipaddr", UE_A_SET, "10.0.0.1"), &run, true), "ue:rw.lct_other");
	expect(!ue_reset_write_ok(ROW("ipaddr", UE_A_DELETE, NULL), &run, true), "ue:rw.lct_delete");
	expect(ue_reset_write_ok(ROW("gatewayip", UE_A_DELETE, NULL), &run, true), "ue:rw.gw_delete");
	/* the classes: delete-only, never-written */
	expect(ue_reset_write_ok(ROW("mib_file", UE_A_DELETE, NULL), &run, true), "ue:rw.setting_delete");
	expect(!ue_reset_write_ok(ROW("mib_file", UE_A_SET, "x"), &run, true), "ue:rw.setting_set");
	expect(ue_reset_write_ok(ROW("nOntVersion", UE_A_DELETE, NULL), &run, true), "ue:rw.anchor_delete");
	expect(ue_reset_write_ok(ROW("rebootcause", UE_A_DELETE, NULL), &run, true), "ue:rw.runtime_delete");
	expect(ue_reset_write_ok(ROW("swlog_0", UE_A_DELETE, NULL), &run, true), "ue:rw.leftover_delete");
	expect(!ue_reset_write_ok(ROW("committed_image", UE_A_SET, "0"), &run, true), "ue:rw.boot_run");
	expect(!ue_reset_write_ok(ROW("bootdelay", UE_A_DELETE, NULL), &run, true), "ue:rw.uboot_user");
	expect(!ue_reset_write_ok(ROW("asc0", UE_A_SET, "0"), &run, true), "ue:rw.console");
	expect(!ue_reset_write_ok(ROW("zz_unknown", UE_A_DELETE, NULL), &run, true), "ue:rw.unknown");
	expect(!ue_reset_write_ok(ROW("mib_file", UE_A_DELETE, NULL), &unarmed, true), "ue:rw.setting_unarmed");
	/* the marker */
	expect(ue_reset_write_ok(ROW("pp_reset", UE_A_SET, "1"), &mark, false), "ue:rw.mark");
	expect(!ue_reset_write_ok(ROW("pp_reset", UE_A_SET, "0"), &mark, false), "ue:rw.mark_other_slot");
	expect(!ue_reset_write_ok(ROW("mib_file", UE_A_DELETE, NULL), &mark, true), "ue:rw.mark_only");
	expect(ue_reset_write_ok(ROW("pp_reset", UE_A_SET, "0:2"), &run, true), "ue:rw.marker_stage2");
	expect(!ue_reset_write_ok(ROW("pp_reset", UE_A_SET, "1:2"), &run, true), "ue:rw.marker_stage2_other");
	expect(ue_reset_write_ok(ROW("pp_reset", UE_A_DELETE, NULL), &run, true), "ue:rw.marker_done");
	expect(ue_reset_write_ok(ROW("pp_reset", UE_A_DELETE, NULL), &cancel, true), "ue:rw.cancel");
	expect(!ue_reset_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &cancel, true), "ue:rw.cancel_only");
	expect(!ue_reset_write_ok(ROW("pp_reset", UE_A_SET, "0"), &cancel, true), "ue:rw.cancel_no_set");
	/* the other slot */
	expect(ue_reset_write_ok(ROW("image1_is_valid", UE_A_SET, "0"), &slot, true), "ue:rw.slot_invalid");
	expect(!ue_reset_write_ok(ROW("image0_is_valid", UE_A_SET, "0"), &slot, true), "ue:rw.slot_running_invalid");
	expect(ue_reset_write_ok(ROW("image0_is_valid", UE_A_SET, "1"), &slot, true), "ue:rw.slot_running_valid");
	expect(ue_reset_write_ok(ROW("committed_image", UE_A_SET, "0"), &slot, true), "ue:rw.slot_commit");
	expect(!ue_reset_write_ok(ROW("committed_image", UE_A_SET, "1"), &slot, true), "ue:rw.slot_commit_other");
	expect(ue_reset_write_ok(ROW("image1_version", UE_A_DELETE, NULL), &slot, true), "ue:rw.slot_version");
	expect(!ue_reset_write_ok(ROW("image0_version", UE_A_DELETE, NULL), &slot, true), "ue:rw.slot_running_version");
	expect(!ue_reset_write_ok(ROW("nPassword", UE_A_DELETE, NULL), &slot, true), "ue:rw.slot_only");
	/* W852 (the r660 integration): a slot a flash test RETIRED (W840's flash_bad) is never marked valid by a reset, in any mode;
	 * marking it invalid stays allowed, and a flash_bad naming the OTHER slot does not touch the running slot's row */
	struct ue_rw slot_bad_run = { UE_RW_SLOT, 0, false, "image0:3,17" }, slot_bad_other = { UE_RW_SLOT, 0, false, "image1:5" },
		     run_bad = { UE_RW_RUN, 0, true, "image1" };
	expect(!ue_reset_write_ok(ROW("image0_is_valid", UE_A_SET, "1"), &slot_bad_run, true), "ue:rw.retired_never_valid");
	expect(ue_reset_write_ok(ROW("image0_is_valid", UE_A_SET, "1"), &slot_bad_other, true), "ue:rw.retired_other_running_valid");
	expect(ue_reset_write_ok(ROW("image1_is_valid", UE_A_SET, "0"), &slot_bad_other, true), "ue:rw.retired_invalidated");
	expect(ue_reset_write_ok(ROW("committed_image", UE_A_SET, "0"), &slot_bad_run, true), "ue:rw.retired_commit_unaffected");
	expect(!ue_reset_write_ok(ROW("image1_is_valid", UE_A_SET, "1"), &run_bad, true), "ue:rw.retired_run");
	expect(!ue_reset_write_ok(ROW("flash_bad", UE_A_DELETE, NULL), &run_bad, true) &&
	       !ue_reset_write_ok(ROW("flash_bad", UE_A_DELETE, NULL), &slot_bad_run, true), "ue:rw.flash_bad_kept");
	/* a row whose class does not belong to its name */
	r = (struct ue_row){ "gSerial", UE_C_SETTING, UE_A_DELETE, NULL, "t" };    /* not protected: only the class check stops it */
	expect(!ue_reset_write_ok(&r, &run, true), "ue:rw.class_lie");
	/* the envguard's own exception: one name, armed only */
	expect(!omng_env_refuse_delete_reset("nPassword", "", true, true) && omng_env_refuse_delete_reset("nPassword", "", true, false),
	       "ue:rw.guard_exception");
	expect(omng_env_refuse_delete_reset("nSerial", "", true, true) && omng_env_refuse_delete_reset("goi_config", "", true, true) &&
	       omng_env_refuse_delete_reset("ethaddr", "", true, true), "ue:rw.guard_exception_one_name");
#undef ROW
}

/* ============================================================================================== the env test + rebuild (W846) */
#include "crc32/crc32.h"
static void t_et_geometry(void)
{
	struct ue_et_geo g;
	expect(!ue_et_geometry(&g, 0x80000, 0x10000, 0x10000, 0, 0x40000) && g.nblocks == 8 && !g.refused, "et:geo.units");
	static const u8 want[8] = { UE_ET_COPY0, UE_ET_UNUSED, UE_ET_UNUSED, UE_ET_UNUSED, UE_ET_COPY1, UE_ET_UNUSED, UE_ET_UNUSED,
				    UE_ET_UNUSED };
	expect(!memcmp(g.role, want, 8), "et:geo.roles");
	/* THE BLOCK RULE: unused always; a copy's block only while the OTHER copy is the one both readers boot */
	bool ok = true;
	for (int sel = -1; sel <= 1; sel++)
		for (u32 b = 0; b < 8; b++) {
			bool w = g.role[b] == UE_ET_UNUSED ? true : g.role[b] == UE_ET_COPY0 ? sel == 1 : sel == 0;
			if (ue_et_block_ok(&g, b, sel) != w) ok = false;
		}
	expect(ok, "et:rule.table");
	expect(!ue_et_block_ok(&g, 0, 0) && !ue_et_block_ok(&g, 4, 1), "et:rule.booted_copy_never");
	expect(!ue_et_block_ok(&g, 0, -1) && !ue_et_block_ok(&g, 4, -1), "et:rule.disagree_never");
	expect(ue_et_block_ok(&g, 0, 1) && ue_et_block_ok(&g, 4, 0), "et:rule.other_copy_ok");
	expect(ue_et_block_ok(&g, 3, -1) && ue_et_block_ok(&g, 7, 0), "et:rule.unused_ok");
	expect(!ue_et_block_ok(&g, 8, 1) && !ue_et_block_ok(&g, 99, 0), "et:rule.outside");
	expect(ue_et_geometry(&g, 0, 0x10000, 0x10000, 0, 0x40000) && str_eq(g.refused, "geometry_device"), "et:geo.no_device");
	expect(!ue_et_block_ok(&g, 1, 0), "et:rule.refused_geometry");
	expect(ue_et_geometry(&g, 0x80000, 0x10000, 0x10000, 0x8000, 0x40000) && str_eq(g.refused, "geometry_copies"), "et:geo.misaligned");
	expect(ue_et_geometry(&g, 0x80000, 0x10000, 0x10000, 0x40000, 0x40000) && str_eq(g.refused, "geometry_overlap"), "et:geo.overlap");
	expect(ue_et_geometry(&g, 0x80000, 0x10000, 0x10000, 0, 0x80000) && str_eq(g.refused, "geometry_copies"), "et:geo.outside");
	/* a copy of two blocks: both its blocks carry its role */
	expect(!ue_et_geometry(&g, 0x80000, 0x10000, 0x18000, 0, 0x40000) && g.role[0] == UE_ET_COPY0 && g.role[1] == UE_ET_COPY0 &&
	       g.role[2] == UE_ET_UNUSED && g.role[5] == UE_ET_COPY1, "et:geo.two_block_copy");
	expect(!ue_et_block_ok(&g, 1, 0) && ue_et_block_ok(&g, 1, 1), "et:rule.two_block_copy");
	expect(str_eq(ue_et_role_name(UE_ET_COPY1), "copy1") && str_eq(ue_et_role_name(UE_ET_UNUSED), "unused"), "et:geo.names");
}

static void t_rebuild(void)
{
	static u8 src[256], out[256];
	memset(src, 0, sizeof src);
	/* two variables, the terminator at 8, then what a delete-then-append left behind it */
	memcpy(src, "a=1\0b=2\0\0rebootcause=3\0xy", 26);
	struct ue_rebuild rb;
	expect(!ue_rebuild_area(src, sizeof src, out, sizeof out, &rb) && rb.vars == 2 && rb.used == 9 && rb.residue == 15 && !rb.refused,
	       "et:rebuild.counts");
	expect(!memcmp(out, "a=1\0b=2\0\0", 9), "et:rebuild.vars_kept");
	bool z = true;
	for (u32 i = 9; i < sizeof out; i++) z &= out[i] == 0;
	expect(z, "et:rebuild.tail_zero");
	expect(ue_rebuild_check(src, sizeof src, out, sizeof out), "et:check.ok");
	expect(!ue_rebuild_check(src, sizeof src, src, sizeof src), "et:check.stale_tail");
	out[2] = '9';
	expect(!ue_rebuild_check(src, sizeof src, out, sizeof out), "et:check.value_changed");
	out[2] = '1';
	out[200] = 1;
	expect(!ue_rebuild_check(src, sizeof src, out, sizeof out), "et:check.tail_byte");
	out[200] = 0;
	expect(!ue_rebuild_check(src, sizeof src, out, sizeof out - 1), "et:check.length");
	/* an already clean area: rebuilt to itself */
	static u8 clean[256], out2[256];
	memcpy(clean, out, sizeof clean);
	expect(!ue_rebuild_area(clean, sizeof clean, out2, sizeof out2, &rb) && rb.residue == 0 && !memcmp(clean, out2, sizeof clean),
	       "et:rebuild.idempotent");
	/* the env with the duplicate (ENV1 holds aa_dup twice) */
	static u8 e1[4096];
	mkenv(e1, sizeof e1, ENV1);
	static u8 o1[4096];
	expect(ue_rebuild_area(e1, sizeof e1, o1, sizeof o1, &rb) && str_eq(rb.refused, "duplicate") && str_eq(rb.dup, "aa_dup"),
	       "et:rebuild.duplicate");
	memset(src, 0, sizeof src);
	memcpy(src, "=x\0\0", 4);
	expect(ue_rebuild_area(src, sizeof src, out, sizeof out, &rb) && str_eq(rb.refused, "entry_without_name"), "et:rebuild.no_name");
	memset(src, 0, sizeof src);
	memcpy(src, "a=1\0novalue\0\0", 13);
	expect(ue_rebuild_area(src, sizeof src, out, sizeof out, &rb) && str_eq(rb.refused, "entry_without_name"), "et:rebuild.no_equals");
	memset(src, 0, sizeof src);
	expect(ue_rebuild_area(src, sizeof src, out, sizeof out, &rb) && str_eq(rb.refused, "empty"), "et:rebuild.empty");
	memset(src, 'x', sizeof src);
	memcpy(src, "a=1\0", 4);
	src[sizeof src - 1] = 0;                   /* "a=1", then one string running to the last byte: no double NUL inside */
	expect(ue_rebuild_area(src, sizeof src, out, sizeof out, &rb) && rb.refused, "et:rebuild.not_terminated");
	memset(src, 0, sizeof src);
	memcpy(src, "a=1\0\0", 5);
	expect(ue_rebuild_area(src, sizeof src, out, 100, &rb) && str_eq(rb.refused, "too_big"), "et:rebuild.cap");
}

static void t_patterns(void)
{
	static u8 b[64], c[64];
	ue_pattern(b, 64, UE_PAT_00, 0x10000, 1, 0);
	bool ok = true;
	for (u32 i = 0; i < 64; i++) ok &= b[i] == 0;
	expect(ok, "et:pat.zeros");
	ue_pattern(b, 64, UE_PAT_55, 0x10000, 1, 0);
	ok = true;
	for (u32 i = 0; i < 64; i++) ok &= b[i] == 0x55;
	ue_pattern(c, 64, UE_PAT_AA, 0x10000, 1, 0);
	for (u32 i = 0; i < 64; i++) ok &= c[i] == 0xaa;
	expect(ok, "et:pat.alternate");
	ue_pattern(b, 64, UE_PAT_ADDR, 0x40000, 1, 0);
	expect(b[0] == 0x00 && b[1] == 0x04 && b[2] == 0x00 && b[3] == 0x00 && b[4] == 0x00 && b[5] == 0x04 && b[6] == 0x00 &&
	       b[7] == 0x04 && b[63] == 0x3c, "et:pat.address");
	ue_pattern(b, 64, UE_PAT_PRNG, 0x40000, 7, 0);
	ue_pattern(c, 64, UE_PAT_PRNG, 0x40000, 7, 0);
	expect(!memcmp(b, c, 64), "et:pat.random_repeatable");
	ue_pattern(c, 64, UE_PAT_PRNG, 0x40000, 8, 0);
	expect(memcmp(b, c, 64), "et:pat.random_seeded");
	ue_pattern(c, 64, UE_PAT_PRNG, 0x40040, 7, 0);
	expect(memcmp(b, c, 64), "et:pat.random_by_address");
	/* never a valid env image: a 5-byte "env" of zeros IS one (crc32 of nothing = 0 = the stored CRC): byte 0 flipped */
	ue_pattern(b, 16, UE_PAT_00, 0, 0, 5);
	expect(b[0] == 0xff && b[1] == 0 && b[15] == 0, "et:pat.never_env");
	ue_pattern(b, 16, UE_PAT_00, 0, 0, 0);
	expect(b[0] == 0, "et:pat.unused_untouched");
	static u8 big[0x10000];
	ok = true;
	for (u8 k = 0; k < UE_PAT_N; k++) {
		ue_pattern(big, sizeof big, k, 0x40000, 0x1234, sizeof big);
		u32 st = (u32)big[0] << 24 | (u32)big[1] << 16 | (u32)big[2] << 8 | big[3];
		ok &= crc32_ieee(0, big + 5, sizeof big - 5) != st;
	}
	expect(ok, "et:pat.copy_never_valid");
	expect(str_eq(ue_pat_name(UE_PAT_ADDR), "address") && str_eq(ue_pat_name(UE_PAT_PRNG), "random"), "et:pat.names");
}

static void t_gate(const char *dir)
{
	u32 la, lb;
	char *a = slurp(dir, "goi_a.val", &la), *b = slurp(dir, "goi_b.val", &lb);
	struct ue_gate g, h;
	memset(&g, 0, sizeof g);
	static const u8 salt[UE_SALT_LEN] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
	expect(str_eq(ue_gate_check(&g, "B1", a), "calibration_not_verified"), "et:gate.none");
	expect(str_eq(ue_gate_check(&g, "B1", NULL), "calibration_missing"), "et:gate.no_calibration");
	expect(str_eq(ue_gate_verify(&g, "B1", a, a, la), "not_downloaded") && g.state == UE_GATE_NONE, "et:gate.verify_without_download");
	/* the download */
	g.state = UE_GATE_DOWNLOADED;
	strlcpy(g.boot, "B1", sizeof g.boot);
	memcpy(g.salt, salt, sizeof salt);
	ue_gate_hash(g.salt, a, la, g.hash);
	expect(str_eq(ue_gate_check(&g, "B1", a), "calibration_not_verified"), "et:gate.downloaded_not_enough");
	char t[512];
	int n = ue_gate_format(&g, t, sizeof t);
	expect(n > 0 && !ue_gate_parse(&h, t, (u32)n) && !memcmp(&h.hash, &g.hash, 32) && !memcmp(h.salt, g.salt, 16) &&
	       h.state == UE_GATE_DOWNLOADED && str_eq(h.boot, "B1"), "et:gate.roundtrip");
	expect(strstr(t, a) == NULL && strstr(t, a + 40) == NULL, "et:gate.no_value_in_file");
	expect(ue_gate_parse(&h, "omng unit_env calgate 1\nstate verified\n", 40) && h.state == UE_GATE_NONE, "et:gate.parse_short");
	expect(ue_gate_parse(&h, "garbage", 7) && h.state == UE_GATE_NONE, "et:gate.parse_garbage");
	/* uploads that are NOT the file: another calibration, one byte short, one byte more, a changed case, empty */
	struct ue_gate x = g;
	expect(str_eq(ue_gate_verify(&x, "B1", a, b, lb), "upload_mismatch") && x.state == UE_GATE_DOWNLOADED, "et:gate.other_calibration");
	x = g;
	expect(str_eq(ue_gate_verify(&x, "B1", a, a, la - 1), "upload_mismatch"), "et:gate.prefix");
	char *longer = malloc(la + 2);
	memcpy(longer, a, la);
	longer[la] = 'A';
	longer[la + 1] = 0;
	x = g;
	expect(str_eq(ue_gate_verify(&x, "B1", a, longer, la + 1), "upload_mismatch"), "et:gate.longer");
	memcpy(longer, a, la + 1);
	for (u32 i = 30; i < la; i++)
		if (longer[i] >= 'a' && longer[i] <= 'z') { longer[i] -= 32; break; }
	x = g;
	expect(str_eq(ue_gate_verify(&x, "B1", a, longer, la), "upload_mismatch"), "et:gate.case");
	x = g;
	expect(str_eq(ue_gate_verify(&x, "B1", a, " \r\n", 3), "upload_empty"), "et:gate.empty");
	x = g;
	expect(str_eq(ue_gate_verify(&x, "B2", a, a, la), "not_downloaded"), "et:gate.other_boot_download");
	x = g;
	expect(str_eq(ue_gate_verify(&x, "B1", b, b, lb), "calibration_changed"), "et:gate.env_changed_since_download");
	/* the file as downloaded (a final newline, CRLF, blanks around): verified */
	char *file = malloc(la + 8);
	snprintf(file, la + 8, "  %s\r\n", a);
	x = g;
	expect(ue_gate_verify(&x, "B1", a, file, (u32)strlen(file)) == NULL && x.state == UE_GATE_VERIFIED, "et:gate.verified");
	expect(ue_gate_check(&x, "B1", a) == NULL, "et:gate.check_ok");
	expect(str_eq(ue_gate_check(&x, "B2", a), "calibration_not_verified"), "et:gate.check_other_boot");
	expect(str_eq(ue_gate_check(&x, "B1", b), "calibration_changed"), "et:gate.check_changed");
	expect(str_eq(ue_gate_check(&x, "", a), "calibration_not_verified"), "et:gate.check_no_boot");
	/* a mismatching upload after a verified one withdraws the proof */
	expect(str_eq(ue_gate_verify(&x, "B1", a, b, lb), "upload_mismatch") && x.state == UE_GATE_DOWNLOADED &&
	       ue_gate_check(&x, "B1", a) != NULL, "et:gate.withdrawn");
	/* a calibration that does not unpack: the matching upload is still refused */
	const char *bad = "begin-base64 644 goi @AAAA@====@";
	x = g;
	ue_gate_hash(x.salt, bad, (u32)strlen(bad), x.hash);
	expect(str_eq(ue_gate_verify(&x, "B1", bad, bad, (u32)strlen(bad)), "calibration_invalid") && x.state != UE_GATE_VERIFIED,
	       "et:gate.unparsable");
	u32 st, tl;
	ue_gate_trim(" \tX Y\r\n", 7, &st, &tl);
	expect(st == 2 && tl == 3, "et:gate.trim");
	expect(str_eq(ue_gate_state_name(UE_GATE_VERIFIED), "verified") && str_eq(ue_gate_state_name(UE_GATE_NONE), "none"),
	       "et:gate.names");
	free(longer);
	free(file);
	free(a);
	free(b);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		SAY("usage: ue_test <vectors dir>\n");
		return 2;
	}
	t_classes();
	t_snapshot();
	t_chip();
	t_unit();
	t_calib(argv[1]);
	t_rules_same();
	t_rules_host_home();
	t_rules_other();
	t_rules_foreign_exact(argv[1]);
	t_rules_own_exact(argv[1]);
	t_rules_old_archive();
	t_rules_conflict();
	t_rules_lct_console();
	t_rules_factory_install();
	t_rules_uboot();
	t_rules_noaddip();
	t_write_ok();
	t_reset_small();
	t_reset_boot_ip();
	t_reset_a2(argv[1]);
	t_reset_plan(argv[1]);
	t_reset_write();
	t_et_geometry();
	t_rebuild();
	t_patterns();
	t_gate(argv[1]);
	SAY("ue_test: %d/%d checks passed\n", checks - fails, checks);
	return fails ? 1 : 0;
}
