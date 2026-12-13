/* SPDX-License-Identifier: GPL-2.0-only */
/*@ mon_sim.c — TEST-ONLY fake GPON driver for `monitor_sim` (never shipped).
 *
 * Linked with -Wl,--wrap=ioctl: every ioctl() call in the SAME objects the shipped `monitor` is built from
 * (monitor.o, mon_core.o, libng.a's gpon.o/uenv.o) lands here first. GPON requests are answered from the
 * scenario's reply files; everything else goes to the real syscall. So the struct marshalling, the ioctl numbers,
 * the CLI buffer protocol and every parser above this line are the shipped code.
 *
 * Reply files (written by the host-side scenario player, sbx/player.py, and read ALSO by the stock2 run's shim
 * sbx/clishim.c, so both monitors see the same driver):
 *   /cfg/w476/cli/<dev>.<verb>.txt   the text the driver's CLI prints for `<dev> <verb> ...`
 *                                    (dev = onu | optic), e.g. onu.ploamsg.txt "errorcode=0 curr_state=5 ..."
 * Typed ioctls are answered by parsing the SAME text by field name (curr_state=, loss_of_signal=, tx_enable=, ...),
 * with errorcode= becoming fio_exchange.error. A missing file = no driver (-ENOTTY).
 * FIO_PSM_FSM_STATE_GET (0x40080802, W492) reads onu.psm_fsm_state_get.txt ("state_curr=N state_prev=N").
 * FIO_BOSA_TX_ENABLE flips tx_enable=0 -> 1 in optic.bosa_tx_status_get.txt unless /cfg/w476/tx_hold exists.
 * Every GPON request is appended to /cfg/w476/ioctl.log ("<epoch> <name> <detail>").
 * MON_SIM_TICK_MS (environment, 10..1000) shrinks the monitor second for the fast test suite.
 */
#include "base/base.h"
#include "parse/parse.h"
#include "io/io.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include "mon_core.h"
#include "../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */

void mon_sim_hook(u32 *tick_ms);

void mon_sim_hook(u32 *tick_ms)
{
	const char *v = getenv("MON_SIM_TICK_MS");
	u32 t;
	if (v && parse_u32_full(v, 10, &t) == 0 && t >= 10 && t <= 1000) *tick_ms = t;
}

static void sim_slog(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void sim_slog(const char *fmt, ...)
{
	char b[512];
	va_list ap;
	int n = snprintf(b, sizeof b, "%d ", (int)(s64)time(NULL));
	va_start(ap, fmt);
	n += vsnprintf(b + n, sizeof b - (u32)n - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof b - 2) n = (int)sizeof b - 2;
	b[n++] = '\n';
	int fd = open("/cfg/w476/ioctl.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) { io_write_all(fd, b, (u32)n); close(fd); }
}

static long reply(const char *dev, const char *verb, char *buf, u32 cap)
{
	char p[160];
	snprintf(p, sizeof p, "/cfg/w476/cli/%s.%s.txt", dev, verb);
	long n = io_read_file(p, buf, cap);
	if (n == -EFBIG) { buf[cap - 1] = 0; n = (long)cap - 1; }
	return n;
}

static bool field(const char *text, const char *key, s32 *v)
{
	u32 kl = (u32)strlen(key);
	for (const char *p = text; (p = strstr(p, key)) != NULL; p += kl) {
		if ((p == text || p[-1] == ' ' || p[-1] == '\n') && p[kl] == '=') { *v = mon_atoi(p + kl + 1); return true; }
	}
	return false;
}

static u32 fu(const char *t, const char *k) { s32 v = 0; field(t, k, &v); return (u32)v; }

static int typed(struct gpon_exchange *x, const char *dev, const char *verb, u32 req)
{
	char t[1024];
	if (reply(dev, verb, t, sizeof t) < 0) { sim_slog("%s %s -> no driver", dev, verb); return -ENOTTY; }
	s32 err = 0;
	field(t, "errorcode", &err);
	x->error = err;
	if (req == GPON_FIO_PLOAM_STATE_GET) {
		struct gpon_ploam_state s = { fu(t, "curr_state"), fu(t, "previous_state"), fu(t, "elapsed_msec") };
		memcpy(x->p_data, &s, sizeof s);
		sim_slog("onu ploam_state_get -> O%u err=%d", s.curr_state, err);
	} else if (req == 0x40080802u) {
		u32 s2[2] = { fu(t, "state_curr"), fu(t, "state_prev") };
		memcpy(x->p_data, s2, sizeof s2);
		sim_slog("onu psm_fsm_state_get -> %u err=%d", s2[0], err);
	} else if (req == 0x4020cf0cu) {
		struct __attribute__((packed)) { u32 a, b; u16 c, d, e, f; u32 g, h, i, j; } s = {
			fu(t, "rx_enable"), fu(t, "meas_power_1490_rssi"), (u16)fu(t, "meas_voltage_1490_rssi"),
			(u16)fu(t, "meas_current_1490_rssi"), (u16)fu(t, "meas_voltage_1550_rf"), (u16)fu(t, "meas_voltage_1550_rssi"),
			fu(t, "loss_of_signal"), fu(t, "loss_of_lock"), fu(t, "power_threshold_high"), fu(t, "power_threshold_low") };
		_Static_assert(sizeof s == 32, "rx 32");
		memcpy(x->p_data, &s, sizeof s);
		sim_slog("optic bosa_rx_status_get -> los=%u", s.g);
	} else {
		struct __attribute__((packed)) { u32 a; u16 b, c; u32 d; u16 e, f; u32 g, h; } s = {
			fu(t, "tx_enable"), (u16)fu(t, "bias_current"), (u16)fu(t, "modulation_current"), fu(t, "power"),
			(u16)fu(t, "laser_threshold"), (u16)fu(t, "slope_efficiency"), fu(t, "power_threshold_high"),
			fu(t, "power_threshold_low") };
		_Static_assert(sizeof s == 24, "tx 24");
		memcpy(x->p_data, &s, sizeof s);
		sim_slog("optic bosa_tx_status_get -> tx_enable=%u", s.a);
	}
	return 0;
}

static void tx_enable_effect(void)
{
	char t[1024];
	if (access("/cfg/w476/tx_hold", 0) == 0) return;
	long n = reply("optic", "bosa_tx_status_get", t, sizeof t);
	if (n < 0) return;
	char *p = (char *)strstr(t, "tx_enable=");
	if (!p || p[10] != '0') return;
	p[10] = '1';
	io_replace_file("/cfg/w476/cli/optic.bosa_tx_status_get.txt", t, (u32)n, 0644);
}

static int cli(struct gpon_exchange *x, const char *dev)
{
	char verb[64], out[4096];
	const char *cmd = x->p_data;
	u32 i = 0;
	while (cmd[i] && cmd[i] != ' ' && i < sizeof verb - 1) { verb[i] = cmd[i]; i++; }
	verb[i] = 0;
	sim_slog("%s-cli %s", dev, cmd);
	long n = reply(dev, verb, out, sizeof out);
	if (n < 0) { strlcpy(out, "errorcode=-1 \n", sizeof out); n = (long)strlen(out); }
	memcpy(x->p_data, out, (u32)n + 1);
	x->length = (u32)n + 1;
	x->error = 0;
	return 0;
}

static int fake_ioctl(int fd, u32 req, void *arg)
{
	struct gpon_exchange *x = arg;
	switch (req) {
	case GPON_FIO_PLOAM_STATE_GET: return typed(x, "onu", "ploamsg", req);
	case 0x40080802u: return typed(x, "onu", "psm_fsm_state_get", req);
	case 0x4020cf0cu: return typed(x, "optic", "bosa_rx_status_get", req);
	case 0x4018cf0du: return typed(x, "optic", "bosa_tx_status_get", req);
	case 0x2000cf06u:
		sim_slog("optic bosa_tx_enable%s", access("/cfg/w476/tx_hold", 0) == 0 ? " (held off)" : "");
		tx_enable_effect();
		x->error = 0;
		return 0;
	case 0x80040705u: case 0x80040706u:
		sim_slog("onu %s %u", req == 0x80040705u ? "lan_port_enable" : "lan_port_disable", *(u32 *)x->p_data);
		x->error = 0;
		return 0;
	case GPON_FIO_ONU_CLI: return cli(x, "onu");
	case GPON_FIO_OPTIC_CLI: return cli(x, "optic");
	default: return WM_REAL_IOCTL(fd, req, arg);
	}
}

/* monitor.c decides whether to write monitor.json from the document's INPUTS. In this build it also
 * renders every tick and calls the hook below with that decision; the hook takes the decision the pre-r626 monitor took
 * from the TEXT (the body minus the tick = "live", minus the tick and the raw RX power / TX bias+mod words = "core";
 * core changed -> write, live changed -> write at most every 5 s; force -> write) and logs every tick where the two
 * differ to ioctl.log as "STATUS_VERIFY MISMATCH..." (check.py fails on one, and requires "status_verify on"). */ /*@ D1 (r626, W715 P1) */
bool mon_sim_status_verify(void);
void mon_sim_status_check(const char *body, u32 len, const u32 *span, u32 nspan, u32 now, bool force, bool decided,
			  int result);

static struct {
	bool on_logged, valid;
	u32 at, core_len, live_len, checks, skips;
	char core[4096], live[4096];
} V;

bool mon_sim_status_verify(void) { return true; }

/* body without the spans whose index is >= `from` (span 0 = the tick is always removed) */
static u32 strip(const char *body, u32 len, const u32 *span, u32 nspan, u32 keep_live, char *out, u32 cap)
{
	u32 at = 0, n = 0;
	for (u32 i = 0; i < nspan; i++) {
		if (i > 0 && keep_live) continue;
		u32 a = span[2 * i], b = span[2 * i + 1];
		if (a < at || b < a || b > len || n + (a - at) > cap) return (u32)-1;
		memcpy(out + n, body + at, a - at); n += a - at;
		at = b;
	}
	if (n + (len - at) > cap) return (u32)-1;
	memcpy(out + n, body + at, len - at);
	return n + (len - at);
}

void mon_sim_status_check(const char *body, u32 len, const u32 *span, u32 nspan, u32 now, bool force, bool decided,
			  int result)
{
	static char core[4096], live[4096];
	if (!V.on_logged) { sim_slog("status_verify on"); V.on_logged = true; }
	u32 cl = strip(body, len, span, nspan, 0, core, sizeof core), ll = strip(body, len, span, nspan, 1, live, sizeof live);
	if (cl == (u32)-1 || ll == (u32)-1 || nspan < 1) { sim_slog("STATUS_VERIFY MISMATCH bad spans (n=%u len=%u)", nspan, len); return; }
	bool core_ch = !V.valid || cl != V.core_len || memcmp(core, V.core, cl) != 0;
	bool live_ch = !V.valid || ll != V.live_len || memcmp(live, V.live, ll) != 0;
	bool ref = force || !V.valid || core_ch || (live_ch && now - V.at >= 5u);
	V.checks++;
	if (!ref) V.skips++;
	if (ref != decided)
		sim_slog("STATUS_VERIFY MISMATCH t=%u inputs say %s, the text says %s (core %s, live %s, last write %u)", now,
		     decided ? "write" : "skip", ref ? "write" : "skip", core_ch ? "changed" : "same", live_ch ? "changed" : "same",
		     V.at);
	if (V.checks == 20) sim_slog("status_verify 20 ticks, %u skipped", V.skips);
	if (!decided) return;
	if (result == 1) {                       /* written: this text is the one on disk */
		V.valid = true; V.at = now;
		memcpy(V.core, core, cl); V.core_len = cl;
		memcpy(V.live, live, ll); V.live_len = ll;
	} else if (result != -ENOBUFS) {
		V.valid = false;                  /* a failed write: the pre-r626 monitor retried at the next tick */
	}
}

WM_WRAP_IOCTL(fake_ioctl)
