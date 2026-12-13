/* SPDX-License-Identifier: GPL-2.0-only */
/* mp_test.c — unit tests of mp_core.c, `omng mgmt_probe`'s pure tier. Host x86_64 + ASan/UBSan and
 * MIPS under qemu. Every assertion name starts with "mp:"; the mutation runner (test/mp_mutate.py) keys on them.
 *
 * mp_test run every test
 *
 * Every expected value is stated by hand beside the case (never computed by the code under test): the /proc/net/dev
 * parser (the right-justified name, the 16 columns, a garbled row, a device not present), the PLOAM-state parser, and
 * each verdict with its a/b diagnosis under snapshot and window inputs.
 */ /*@ TASKS #604, W779 */
#include "mp.h"
#include "omng_status.h"
#include "str/str.h"
#include "gpon/gpon.h"
#include <string.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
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

static char doc[8192];

static const char *render(const struct mp_run *r)
{
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	mp_render(&sb, r);
	return sb_ok(&sb) ? doc : "";
}

static int has(const char *s, const char *needle)
{
	int ok = strstr(s, needle) != NULL;
	if (!ok) SAY("  missing %s\n", needle);
	return ok;
}

/* a provisioned, O5, carrier-up, admin-up run with no lease and some TX but no RX (the (a) case by default) */
static void base(struct mp_run *r)
{
	memset(r, 0, sizeof *r);
	r->configured = true;
	r->mgmt_vlan = 4015;
	r->iface = "mgmt";
	r->device = "host";
	r->state = 5;
	r->c0.present = true;
	r->c0.tx_packets = 10;
	r->c0.tx_bytes = 3420;
	r->c0.rx_packets = 0;
	r->link.have = true;
	r->link.up = true;
	r->link.running = true;
	r->link.carrier_known = true;
	r->link.carrier = true;
	r->link.leased = false;
}

/* ------------------------------------------------------------------------------------------- the /proc/net/dev parser */
static const char *NETDEV =
	"Inter-|   Receive                                                |  Transmit\n"
	" face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
	"    lo:    840       9    0    0    0     0          0         0      840       9    0    0    0     0       0          0\n"
	"  host: 123456     789    1    2    0     0          0         3    98765     432    4    5    0     0       0          0\n"
	"  eth0:0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";

static void t_parse(void)
{
	struct mp_ctr c;
	/* the right-justified "host" row: rx_bytes col 0, rx_packets col 1, ...; tx_bytes col 8, tx_packets col 9 */
	expect(mp_parse_netdev(NETDEV, "host", &c) == 0, "mp:parse.found");
	expect(c.present && c.rx_bytes == 123456 && c.rx_packets == 789 && c.rx_errors == 1 && c.rx_dropped == 2,
	       "mp:parse.rx");
	expect(c.tx_bytes == 98765 && c.tx_packets == 432 && c.tx_errors == 4 && c.tx_dropped == 5, "mp:parse.tx");
	/* lo, which is a prefix of nothing but tests trimming and that we pick the right row */
	expect(mp_parse_netdev(NETDEV, "lo", &c) == 0 && c.rx_bytes == 840 && c.tx_packets == 9, "mp:parse.lo");
	/* a device not present */
	expect(mp_parse_netdev(NETDEV, "wan", &c) == -1 && !c.present, "mp:parse.absent");
	/* "eth" is not "eth0": the name match is exact, never a prefix */
	expect(mp_parse_netdev(NETDEV, "eth", &c) == -1, "mp:parse.exact");
	/* a row with fewer than 16 columns is rejected (garbled) */
	expect(mp_parse_netdev("  bad: 1 2 3\n", "bad", &c) == -1, "mp:parse.short");
}

static void t_state(void)
{
	expect(gpon_onu_status_state("PLOAM[0]\ncurrent state = 5\nprevious state = 4\n") == 5, "mp:state.o5");
	expect(gpon_onu_status_state("current state = 1\n") == 1, "mp:state.o1");
	expect(gpon_onu_status_state("nothing here\n") == -1, "mp:state.absent");
	expect(gpon_onu_status_state("current state = 999\n") == -1, "mp:state.oob");
}

/* ------------------------------------------------------------------------------------------- the verdict ladder */
static void t_verdicts(void)
{
	struct mp_run r;

	/* not configured */
	base(&r); r.configured = false; r.mgmt_vlan = -1;
	expect(mp_decide(&r) == MP_V_NOT_CONFIGURED && mp_diagnosis(mp_decide(&r)) == NULL, "mp:v.not_configured");

	/* configured but the netdev is absent */
	base(&r); r.c0.present = false;
	expect(mp_decide(&r) == MP_V_NO_NETDEV, "mp:v.no_netdev");

	/* off fibre: state O1 → not_o5, and NO a/b answer */
	base(&r); r.state = 1; r.link.carrier = false; r.link.carrier_known = true;
	expect(mp_decide(&r) == MP_V_NOT_O5 && mp_diagnosis(MP_V_NOT_O5) == NULL, "mp:v.not_o5");

	/* admin down */
	base(&r); r.link.up = false;
	expect(mp_decide(&r) == MP_V_PORT_DOWN, "mp:v.port_down_admin");

	/* carrier down while state is O5 is still port_down (L1 not up) */
	base(&r); r.link.carrier = false;
	expect(mp_decide(&r) == MP_V_PORT_DOWN, "mp:v.port_down_carrier");

	/* state unknown but carrier up → we proceed (NOT not_o5) */
	base(&r); r.state = -1;
	expect(mp_decide(&r) == MP_V_VLAN_NOT_REACHING, "mp:v.state_unknown_carrier_up");

	/* state unknown and carrier unknown → cannot confirm the link */
	base(&r); r.state = -1; r.link.carrier_known = false;
	expect(mp_decide(&r) == MP_V_NOT_O5, "mp:v.state_unknown_no_carrier");

	/* leased → working */
	base(&r); r.link.leased = true; strlcpy(r.link.ipv4, "10.0.0.7", sizeof r.link.ipv4);
	expect(mp_decide(&r) == MP_V_WORKING && str_eq(mp_diagnosis(MP_V_WORKING), "working"), "mp:v.working");

	/* O5, up, no lease, nothing transmitted → our side (no_tx), no a/b */
	base(&r); r.c0.tx_packets = 0; r.c0.tx_bytes = 0;
	expect(mp_decide(&r) == MP_V_NO_TX && mp_diagnosis(MP_V_NO_TX) == NULL, "mp:v.no_tx");

	/* (a) we transmit, nothing comes back → VLAN not carried to us */
	base(&r);                                      /* tx=10, rx=0 */
	expect(mp_decide(&r) == MP_V_VLAN_NOT_REACHING && str_eq(mp_diagnosis(MP_V_VLAN_NOT_REACHING), "a"),
	       "mp:v.not_reaching");

	/* (b) we transmit AND frames come back, still no lease → BNG not serving */
	base(&r); r.c0.rx_packets = 4; r.c0.rx_bytes = 1200;
	expect(mp_decide(&r) == MP_V_VLAN_NOT_SERVED && str_eq(mp_diagnosis(MP_V_VLAN_NOT_SERVED), "b"),
	       "mp:v.not_served");
}

/* ------------------------------------------------------------------------------------------- the counter selection */
static void t_counters(void)
{
	struct mp_run r;

	/* snapshot: mp_rx/mp_tx read the cumulative c0, the window is ignored */
	base(&r); r.c0.rx_packets = 7; r.c0.tx_packets = 9;
	expect(mp_rx(&r) == 7 && mp_tx(&r) == 9, "mp:ctr.snapshot");

	/* window with a clean delta: mp_rx/mp_tx read c1-c0 */
	base(&r);
	r.windowed = true; r.window_ms = 5000; r.delta_ok = true;
	r.c0.rx_packets = 100; r.c0.tx_packets = 200;
	r.c1 = r.c0; r.c1.rx_packets = 103; r.c1.tx_packets = 205;
	expect(mp_rx(&r) == 3 && mp_tx(&r) == 5, "mp:ctr.window_delta");
	/* with rx arriving in the window but no lease → (b) */
	r.c0.rx_packets = 0; r.c1.rx_packets = 2;      /* 2 arrived; tx 5 */
	expect(mp_decide(&r) == MP_V_VLAN_NOT_SERVED, "mp:ctr.window_served");
	/* a torn window falls back to the cumulative snapshot (delta_ok=false) */
	r.delta_ok = false; r.c0.rx_packets = 0; r.c0.tx_packets = 11;
	expect(mp_rx(&r) == 0 && mp_tx(&r) == 11, "mp:ctr.window_torn_fallback");
}

/* ------------------------------------------------------------------------------------------- render */
static void t_render(void)
{
	struct mp_run r;
	const char *d;

	/* the (a) case: verdict + diagnosis + the static port identity + the counters */ /*@ W779 */
	base(&r);
	d = render(&r);
	expect(has(d, "\"version\":\"1\""), "mp:render.version");
	expect(has(d, "\"verdict\":\"vlan_not_reaching\"") && has(d, "\"diagnosis\":\"a\""), "mp:render.verdict");
	expect(has(d, "\"mgmt_vlan\":4015"), "mp:render.vlan");
	expect(has(d, "\"o5\":true") && has(d, "\"ploam_state\":5"), "mp:render.fibre");
	expect(has(d, "\"tx_packets\":10") && has(d, "\"rx_packets\":0"), "mp:render.counters");
	expect(has(d, "\"window\":null"), "mp:render.no_window");
	expect(has(d, "\"leased\":false") && has(d, "\"ipv4\":null"), "mp:render.lease");

	/* the (b) case names the VLAN-is-carried diagnosis */
	base(&r); r.c0.rx_packets = 4;
	d = render(&r);
	expect(has(d, "\"verdict\":\"vlan_not_served\"") && has(d, "\"diagnosis\":\"b\""), "mp:render.served");

	/* leased: the address is present (personal: stripped elsewhere, rendered here) */
	base(&r); r.link.leased = true; strlcpy(r.link.ipv4, "100.70.1.9", sizeof r.link.ipv4);
	d = render(&r);
	expect(has(d, "\"verdict\":\"working\"") && has(d, "\"ipv4\":\"100.70.1.9\""), "mp:render.working");

	/* a window renders its deltas */
	base(&r); r.windowed = true; r.window_ms = 4000; r.delta_ok = true;
	r.c1 = r.c0; r.c1.tx_packets = r.c0.tx_packets + 3; r.c1.rx_packets = r.c0.rx_packets + 1;
	d = render(&r);
	expect(has(d, "\"window\":{\"ms\":4000") && has(d, "\"delta_ok\":true"), "mp:render.window");

	/* not configured: a clean document with null diagnosis */
	base(&r); r.configured = false; r.mgmt_vlan = -1;
	d = render(&r);
	expect(has(d, "\"verdict\":\"not_configured\"") && has(d, "\"diagnosis\":null") && has(d, "\"mgmt_vlan\":null"),
	       "mp:render.not_configured");

	/* errors list */
	base(&r); r.state = 1; r.errors = MP_E_NOT_O5 | MP_E_NO_CARRIER;
	d = render(&r);
	expect(has(d, "\"not_o5\"") && has(d, "\"no_carrier\""), "mp:render.errors");

	/* the human summary carries the verdict and the plain-language reason */
	base(&r);
	{
		strbuf sb; char tb[4096];
		sb_init(&sb, tb, sizeof tb);
		mp_render_text(&sb, &r);
		expect(sb_ok(&sb) && has(tb, "vlan_not_reaching") && has(tb, "not carried down to this ONU"),
		       "mp:render.text");
	}
}

int main(void)
{
	t_parse();
	t_state();
	t_verdicts();
	t_counters();
	t_render();
	SAY("mp_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
