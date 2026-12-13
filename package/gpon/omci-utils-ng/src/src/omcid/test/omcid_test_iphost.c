/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_iphost.c — ME 47 with TP type 4 (IP host): the host-MAC DA filter (TASKS #375, coverage ledger §0 item 2;
 * stock2 @0x41a258 / @0x41a2d4 / @0x41a544, called from the ME 47 init @0x41a522 and shutdown @0x41a68c).
 * The host seam answers SIOCGIFHWADDR "host" from g_netdev (NULL = no host netdev) and `uci -q get` from a small configuration
 * (g_cfg) the filter must NOT read; a wrapper over the capture shim answers FIO_GPE_MAC_FILTER_ADD / _DELETE with a scripted
 * reply (word 0 = the list, word 1 = the row: the driver's 8-byte reply over the request's first 8 bytes; an ADD keeps a list
 * that exists, 7.5.1 @0x33c84-0x33ca4).
 * N3 / N5, OMCID-FIX(host mac from the netdev): the MAC is the host netdev's own, ME 134 attribute 2's. N4 / N5, OMCID-FIX(host
 * mac follows the netdev): the filter follows the netdev's MAC at netifd's `ifup` of host, with no OLT message
 * (t_iphost_follow). OMCID-FIX(mac filter delete not found): the delete's {0, 0} leaves the list where it was. */
#include "omcid_test.h"
#include "omcid_uni.h"
#include "omcid_misc.h"
#include "omcid_cli.h"
#include "omcid_reload.h"
#include "base/base.h"
#include <string.h>

static const char *const *g_cfg;         /* path, value, path, value, …, NULL */
static const u8 *g_netdev;               /* the host netdev's MAC; NULL = no host netdev (SIOCGIFHWADDR fails) */
static u32 g_add_reply;                  /* the ADD's list for a new list (in -1) */
static u32 g_del_reply[2], g_del_row[2], g_ndel;   /* the DELETE's two words, per call (alternating) */
static bool g_del_fail;                  /* the DELETE ioctl fails (the driver refuses) */

static long t_uci_get(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	out[0] = 0;
	for (const char *const *c = g_cfg; c && c[0]; c += 2)
		if (!strcmp(c[0], path)) {
			u32 n = (u32)strnlen(c[1], cap - 1);
			memcpy(out, c[1], n);
			out[n] = 0;
			return (long)n;
		}
	return -1;
}

static int t_if_hwaddr(void *user, const char *ifname, u8 mac[6])
{
	(void)user;
	if (!g_netdev || strcmp(ifname, "host") != 0)
		return -1;
	memcpy(mac, g_netdev, 6);
	return 0;
}

/* the configuration (made-up MACs): config_generate's `config device` of host (named host_dev after the migration) and the
 * interface's copy — what the OWNER saved; the filter follows the netdev, never this */
#define IF_HOST "network.host", "interface", "network.host.device", "host"
#define DEV_HOST(mac) "network.@device[0]", "device", "network.@device[0].name", "host", "network.@device[0].macaddr", mac, \
	"network.host_dev", "device", "network.host_dev.name", "host", "network.host_dev.macaddr", mac

static int t_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	struct gpe_mac_filter_io *io = (struct gpe_mac_filter_io *)data;
	int rc = cap_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_GPE_MAC_FILTER_ADD) {
		u32 row = 0x21u;
		io->index = io->index == 0xffffffffu ? g_add_reply : io->index;
		memcpy(io->mac, &row, 4);
	} else if (cmd == OMCID_IOC_GPE_MAC_FILTER_DELETE) {
		u32 k = g_ndel++ & 1u, zero = 0;
		if (g_del_fail)
			return -1;
		if (io->index == 0xffffffffu) {      /* no list: nothing found ({0, 0}) */
			io->index = 0;
			memcpy(io->mac, &zero, 4);
			return rc;
		}
		io->index = g_del_reply[k];
		memcpy(io->mac, &g_del_row[k], 4);
	}
	return rc;
}

static void bridge1(struct omci_ctx *ctx, struct mib *mib)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	msbp_content(c, 1, 0, 0, 0, 0);
	(void)xfer(ctx, mib, 0x200, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
}

static void setup(struct omci_ctx *ctx, struct mib *mib, struct cap *cap)
{
	static const struct omcid_uni_host h = { .uci_get = t_uci_get, .if_hwaddr = t_if_hwaddr };
	omcid_uni_host_set(&h);
	mib_init(mib);
	cap_ctx(ctx, mib, cap);
	cap->fake = true;
	ctx->dev_issue = t_issue;
	g_del_fail = false;
	g_del_row[0] = g_del_row[1] = 0x11u;   /* a found row (a delete that found nothing answers {0, 0}) */
	bridge1(ctx, mib);
}

static int find(const struct cap *c, u32 cmd, u32 from)
{
	for (u32 i = from; i < c->n; i++)
		if (c->ev[i].cmd == cmd)
			return (int)i;
	return -1;
}

static int filt_is(const struct cap_ev *e, u32 cmd, u32 index, const u8 *mac)
{
	const struct gpe_mac_filter_io *io = (const struct gpe_mac_filter_io *)e->buf;
	return e->cmd == cmd && e->size == 10 && io->index == index && memcmp(io->mac, mac, 6) == 0;
}

static int filt_count(const struct cap *c)
{
	int n = 0;
	for (u32 i = 0; i < c->n; i++)
		n += c->ev[i].cmd == OMCID_IOC_GPE_MAC_FILTER_ADD || c->ev[i].cmd == OMCID_IOC_GPE_MAC_FILTER_DELETE;
	return n;
}

static int da_sets(const struct cap *c, u32 list, u32 mode)
{
	int n = 0;
	for (u32 i = 0; i < c->n; i++)
		n += c->ev[i].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(c, i)->id == OMCID_GPE_TBL_BRIDGE_PORT &&
		     gte_get(ev_tbl(c, i), BP_DA_FILTER_POINTER) == list && gte_get(ev_tbl(c, i), BP_DA_FILTER_MODE) == mode;
	return n;
}

static int any_da_set(const struct cap *c)
{
	int n = 0;
	for (u32 i = 0; i < c->n; i++)
		n += c->ev[i].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(c, i)->id == OMCID_GPE_TBL_BRIDGE_PORT;
	return n;
}

static const u8 BC[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

static void t_iphost_filter(void)
{
	static const u8 host[6] = { 0x1a, 0x2b, 0x3c, 0x4d, 0x5f, 0x0b };
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	int a1, a2, k;

	setup(&ctx, &mib, &cap);
	g_cfg = NULL;
	g_netdev = host;
	g_add_reply = 5;
	omcid_bridge_iphost_list_set(0xffffffffu);   /*@ stock2 .data @0x4a27a0 at load */
	mbpcd_content(c, 1, 4, 1, 0);                /* bridge 1, TP type 4 (IP host), tp ptr 1 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x201, OMCI_ACT_CREATE, 47, 0x0201, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "iphost: 47 (TP 4) Create -> result 0");
	a1 = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	a2 = a1 < 0 ? -1 : find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, (u32)a1 + 1);
	expect(a1 >= 0 && filt_is(&cap.ev[a1], OMCID_IOC_GPE_MAC_FILTER_ADD, 0xffffffffu, host),
	       "iphost: MAC_FILTER_ADD {list -1 (the static @0x4a27a0), the host's MAC} (10 B)");
	/* the list changed (-1 -> 5): DA filter assign (bridge-port row RMW) between the two adds */
	expect(a2 > a1 + 2 && cap.ev[a1 + 1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET &&
	       cap.ev[a1 + 2].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(&cap, (u32)a1 + 2)->id == OMCID_GPE_TBL_BRIDGE_PORT &&
	       gte_get(ev_tbl(&cap, (u32)a1 + 2), BP_DA_FILTER_POINTER) == 5 &&
	       gte_get(ev_tbl(&cap, (u32)a1 + 2), BP_DA_FILTER_MODE) == 3,
	       "iphost: list -1 -> 5: the port's DA filter = list 5, mode 3 (@0x41a38a)");
	expect(a2 >= 0 && filt_is(&cap.ev[a2], OMCID_IOC_GPE_MAC_FILTER_ADD, 5, BC) && a2 == a1 + 3,
	       "iphost: MAC_FILTER_ADD {list 5, broadcast}, no second assign (the list did not change)");
	expect(omcid_bridge_iphost_list_get() == 5, "iphost: the static holds list 5");
	/* preassign f = {1,1,1,1,1,1,1,1,0,1}: NetBEUI filtered -> MC_PORT_MODIFY port_add 0; egress mask = all but ARP */
	k = find(&cap, OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY, (u32)a2);
	expect(k > a2 && ((const struct gpe_mac_mc_port_modify *)cap.ev[k].buf)->port_add == 0,
	       "iphost: preassign NetBEUI = 1 -> the NetBIOS entry with port_add 0");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == 0x3bfu,
	       "iphost: preassign leaves only ARP (bit 6) forwarded: egress filter mask 0x3bf");

	/*@ Delete: removes first (@0x41a68c), list 5 read once; reply 5 then -1 -> the second assigns (list 0, mode 0) */
	g_del_reply[0] = 5; g_del_reply[1] = 0xffffffffu; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x202, OMCI_ACT_DELETE, 47, 0x0201, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "iphost: 47 Delete -> result 0");
	expect(filt_is(&cap.ev[0], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, host) &&
	       filt_is(&cap.ev[1], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, BC),
	       "iphost: Delete starts with MAC_FILTER_DELETE {5, host} then {5, broadcast} (no assign after the first)");
	expect(cap.ev[2].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && cap.ev[3].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       ev_tbl(&cap, 3)->id == OMCID_GPE_TBL_BRIDGE_PORT && gte_get(ev_tbl(&cap, 3), BP_DA_FILTER_POINTER) == 0 &&
	       gte_get(ev_tbl(&cap, 3), BP_DA_FILTER_MODE) == 0,
	       "iphost: the list emptied (-1) -> DA filter list 0, mode 0 (@0x41a5f6-0x41a5fe)");
	expect(omcid_bridge_iphost_list_get() == 0xffffffffu, "iphost: the static holds the -1 the driver answered");
	g_netdev = NULL;
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_iphost_filter);

/*@ THE MAC (OMCID-FIX(host mac from the netdev), N3 / N5): the host netdev's own, whatever the configuration says; no netdev or a
 * netdev with no MAC -> zero (what the kernel takes as the host's own then); not TP 4 -> no filter ioctl.
 * stock2 read network.host.macaddr alone (and ac:9a:96:00:02:00 when absent or unparseable) */
static void t_iphost_mac_read(void)
{
	static const u8 nd_x[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x09 }, zero[6] = { 0 };
	static const char *const cfg_differ[] = { IF_HOST, "network.host.macaddr", "02:aa:bb:cc:dd:0a",
						  DEV_HOST("02:aa:bb:cc:dd:0b"), NULL };
	static const char *const cfg_none[] = { IF_HOST, NULL };
	static const struct { const char *name; const char *const *cfg; const u8 *netdev; const u8 *mac; } k[] = {
		{ "iphost netdev: the device section and its copy say two other MACs -> the netdev's (ME 134's)", cfg_differ, nd_x,
		  nd_x },
		{ "iphost netdev: nothing configured -> the netdev's", cfg_none, nd_x, nd_x },
		{ "iphost netdev: the netdev carries no MAC (zero) -> zero, never the configuration's", cfg_differ, zero, zero },
		{ "iphost netdev: no host netdev -> zero (stock2: ac:9a:96:00:02:00)", cfg_differ, NULL, zero },
	};
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32], got[6];
	struct omci_msg r;
	int a;

	setup(&ctx, &mib, &cap);
	g_add_reply = 3;
	g_del_reply[0] = 3; g_del_reply[1] = 0xffffffffu;
	mbpcd_content(c, 1, 4, 1, 0);
	for (u32 i = 0; i < ARRAY_LEN(k); i++) {
		omcid_bridge_iphost_list_set(0xffffffffu);
		g_cfg = k[i].cfg;
		g_netdev = k[i].netdev;
		cap.n = cap.total = 0;
		(void)xfer(&ctx, &mib, (u16)(0x210 + i), OMCI_ACT_CREATE, 47, (u16)(0x0210 + i), c, 14, rsp, &r);
		a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
		expect(a >= 0 && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 0xffffffffu, k[i].mac), k[i].name);
		/* ME 134 attribute 2's read is this one */
		expect(omcid_iphost_netdev_mac(got) == (k[i].netdev ? 0 : -1) && !memcmp(got, k[i].mac, 6),
		       "iphost netdev: omcid_iphost_netdev_mac (ME 134 attribute 2's read) gives the same MAC");
		g_ndel = 0;
		(void)xfer(&ctx, &mib, (u16)(0x220 + i), OMCI_ACT_DELETE, 47, (u16)(0x0210 + i), NULL, 0, rsp, &r);
	}

	g_cfg = cfg_none;
	g_netdev = nd_x;
	mbpcd_content(c, 1, 5, 5, 0);   /* TP type 5: no filter leg */
	cap.n = cap.total = 0;
	(void)xfer(&ctx, &mib, 0x232, OMCI_ACT_CREATE, 47, 0x0232, c, 14, rsp, &r);
	expect(find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0) < 0, "iphost: TP type 5 -> no MAC filter ioctl");
	g_cfg = NULL;
	g_netdev = NULL;
	omcid_bridge_iphost_list_set(0xffffffffu);
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_iphost_mac_read);

/*@ OMCID-FIX(mac filter delete not found): the API's reading of the delete's reply (7.5.1 gpe_mac_filter_delete @0x3ad40) — ME 47
 * TP 4's filter and ME 49's rows both call it */
static void t_mac_filter_delete_reply(void)
{
	static const u8 m[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x09 };
	static const struct { const char *name; u32 in, w0, w1, want; } k[] = {
		{ "mac filter delete: {0, 0} for list 5 (nothing found) -> list 5, as it was (stock2: list 0)", 5, 0, 0, 5 },
		{ "mac filter delete: {0, 0} for list 0 -> list 0", 0, 0, 0, 0 },
		{ "mac filter delete: {5, row 9} -> list 5 (a row that did not head it)", 5, 5, 9, 5 },
		{ "mac filter delete: {7, row 5} -> list 7 (the head deleted: the next row heads it)", 5, 7, 5, 7 },
		{ "mac filter delete: {-1, row 5} -> -1 (the list emptied)", 5, 0xffffffffu, 5, 0xffffffffu },
		{ "mac filter delete: {0, row 5} -> list 0 (the head deleted, row 0 heads it now)", 5, 0, 5, 0 },
	};
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	setup(&ctx, &mib, &cap);
	for (u32 i = 0; i < ARRAY_LEN(k); i++) {
		u32 out = 0x5a5a5a5au;
		g_del_reply[0] = g_del_reply[1] = k[i].w0;
		g_del_row[0] = g_del_row[1] = k[i].w1;
		g_ndel = 0;
		expect(omci_api_mac_bridge_port_filter_table_entry_remove(&ctx, 0x0201, k[i].in, m, &out) == 0 && out == k[i].want,
		       k[i].name);
	}
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_mac_filter_delete_reply);

/*@ OMCID-FIX(host mac follows the netdev) (N4, N5): the host netdev's MAC changes (netifd put a Save & Apply of
 * network.host_dev.macaddr on it) with NO OLT message; netifd's `ifup` of host then makes the filter follow (omcid_ifevent_follow,
 * called by the daemon's ubus listener). MEASURED on the code before N4 (logs/N4_measure.log): no MAC_FILTER ioctl until the
 * OLT created the port again, and the port's Delete removed a MAC the list never held. */
static void t_iphost_follow(void)
{
	static const u8 X[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x09 }, Y[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x0b },
			Z[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x0c }, W[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x0d };
	static const char *const cfg_y[] = { IF_HOST, DEV_HOST("02:aa:bb:cc:dd:0b"), NULL };
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	int a, d;

	setup(&ctx, &mib, &cap);
	ctx.mib = &mib;
	g_cfg = NULL;
	g_add_reply = 5;
	omcid_bridge_iphost_list_set(0xffffffffu);
	g_netdev = X;
	cap.n = cap.total = 0;
	expect(omcid_bridge_iphost_follow(&ctx, &mib) == 0 && cap.n == 0,
	       "iphost follow: no IP-host filter made -> nothing to follow, no ioctl");
	mbpcd_content(c, 1, 4, 1, 0);
	(void)xfer(&ctx, &mib, 0x250, OMCI_ACT_CREATE, 47, 0x0250, c, 14, rsp, &r);
	const u8 sync = mib_data_sync_get(&mib);
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 0 && cap.n == 0,
	       "iphost follow: host up, the netdev's MAC unchanged -> nothing, no ioctl");
	/* the owner saved another MAC but the netdev still carries X (netifd has not put it on, or the driver ignored an unusable
	 * one): the filter stays on the netdev's (the reader's E1: the configuration's answer moved it to a MAC no netdev carried) */
	g_cfg = cfg_y;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 0 && cap.n == 0,
	       "iphost follow: the configuration says another MAC, the netdev keeps X -> nothing, no ioctl");
	/* netifd put Y on the netdev (host down, the MAC, host up): only host's ifup follows */
	g_netdev = Y;
	g_del_reply[0] = 5; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", false) == 0 && omcid_ifevent_follow(&ctx, &mib, "lct", true) == 0 &&
	       omcid_ifevent_follow(&ctx, &mib, "omci_host", true) == 0 && cap.n == 0,
	       "iphost follow: host's ifdown, another interface's ifup -> nothing, no ioctl");
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 1, "iphost follow: host's ifup with the netdev on Y -> followed (1)");
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	d = find(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE, 0);
	expect(filt_count(&cap) == 2 && a >= 0 && d > a && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 5, Y) &&
	       filt_is(&cap.ev[d], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, X),
	       "iphost follow: MAC_FILTER_ADD {5, the new MAC} THEN MAC_FILTER_DELETE {5, the old MAC} (never without the host MAC)");
	expect(any_da_set(&cap) == 0 && omcid_bridge_iphost_list_get() == 5,
	       "iphost follow: the delete kept the list's id -> no DA-filter re-assign");
	expect(mib_data_sync_get(&mib) == sync && mib_me_find(&mib, 47, 0x0250) != NULL,
	       "iphost follow: the same MIB generation (MIB data sync unchanged, the port kept)");
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 0 && cap.n == 0, "iphost follow: once followed -> nothing more");
	/* the netdev moves again but no ifup came yet: the port's Delete removes the MAC the list HOLDS (Y), not the netdev's */
	g_netdev = Z;
	g_del_reply[0] = 5; g_del_reply[1] = 0xffffffffu; g_ndel = 0;
	cap.n = cap.total = 0;
	(void)xfer(&ctx, &mib, 0x251, OMCI_ACT_DELETE, 47, 0x0250, NULL, 0, rsp, &r);
	expect(cap.n >= 2 && filt_is(&cap.ev[0], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, Y) &&
	       filt_is(&cap.ev[1], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, BC),
	       "iphost follow: Delete -> MAC_FILTER_DELETE {5, the MAC the list holds}, {5, broadcast} (stock2: a fresh read's)");
	cap.n = cap.total = 0;
	expect(omcid_bridge_iphost_list_get() == 0xffffffffu && omcid_ifevent_follow(&ctx, &mib, "host", true) == 0 &&
	       cap.n == 0, "iphost follow: the list emptied -> no filter, nothing to follow");

	/* two IP-host ports: the first made on X; the netdev moves to Z before the second's create: the create follows first (one
	 * list, one MAC), then joins with Z */
	g_netdev = X;
	g_add_reply = 5;
	(void)xfer(&ctx, &mib, 0x252, OMCI_ACT_CREATE, 47, 0x0252, c, 14, rsp, &r);
	g_netdev = Z;
	g_del_reply[0] = 5; g_ndel = 0;
	cap.n = cap.total = 0;
	(void)xfer(&ctx, &mib, 0x253, OMCI_ACT_CREATE, 47, 0x0253, c, 14, rsp, &r);
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	d = find(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE, 0);
	{
		int a2 = d < 0 ? -1 : find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, (u32)d);
		expect(a >= 0 && d > a && a2 > d && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 5, Z) &&
		       filt_is(&cap.ev[d], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, X) &&
		       filt_is(&cap.ev[a2], OMCID_IOC_GPE_MAC_FILTER_ADD, 5, Z),
		       "iphost follow: a port created while the list holds X and the netdev carries Z -> ADD Z, DELETE X, its own ADD Z");
	}

	/*@ THE DELETE MOVES THE LIST (7.5.1 @0x3ae38-0x3ae50: the deleted row headed it — INFERENCE: the old host MAC, added first):
	 * every IP-host port's DA filter -> the new id, mode 3 */
	g_netdev = Y;
	g_del_reply[0] = 7; g_del_row[0] = 5; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 1 && omcid_bridge_iphost_list_get() == 7,
	       "iphost follow: the delete answers list 7 (row 5 deleted) -> the list is 7");
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	d = find(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE, 0);
	expect(filt_count(&cap) == 2 && a >= 0 && d > a && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 5, Y) &&
	       filt_is(&cap.ev[d], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, Z) && da_sets(&cap, 7, 3) == 2 && any_da_set(&cap) == 2,
	       "iphost follow: ADD {5, new}, DELETE {5, old} -> both IP-host ports' DA filter = list 7, mode 3");

	/* THE DELETE FINDS NOTHING ({0, 0}: the list did not hold the old MAC): the list stays 7 and no port moves (stock2's reading
	 * re-pointed them at list 0) */
	g_netdev = W;
	g_del_reply[0] = 0; g_del_row[0] = 0; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 1 && omcid_bridge_iphost_list_get() == 7 && any_da_set(&cap) == 0,
	       "iphost follow: the delete finds nothing ({0, 0}) -> the list stays 7, no DA-filter re-assign");
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	expect(a >= 0 && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 7, W), "iphost follow: ADD {7, the new MAC}");

	/* THE DRIVER REFUSES THE DELETE: -1, the held MAC kept; the next ifup swaps again */
	g_netdev = X;
	g_del_fail = true;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == -1, "iphost follow: the delete refused -> -1");
	g_del_fail = false;
	g_del_reply[0] = 7; g_del_row[0] = 9; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 1 && omcid_bridge_iphost_list_get() == 7,
	       "iphost follow: the next ifup retries -> 1");
	d = find(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE, 0);
	expect(d >= 0 && filt_is(&cap.ev[d], OMCID_IOC_GPE_MAC_FILTER_DELETE, 7, W),
	       "iphost follow: the retry deletes the MAC still held (W)");

	/* THE NETDEV'S MAC CANNOT BE READ (no host netdev: SIOCGIFHWADDR fails): -2, no driver call — never a "change" to the zeroed
	 * MAC the failed read leaves (ADD 00:00:00:00:00:00, DELETE the real host MAC); the list keeps X, so the netdev back on X is
	 * no change */
	g_netdev = NULL;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == -2 && cap.n == 0 && omcid_bridge_iphost_list_get() == 7,
	       "iphost follow: the host MAC not read -> -2, no MAC filter call, the list stays 7");
	g_netdev = X;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 0 && cap.n == 0,
	       "iphost follow: the host MAC not read before -> the list still holds X, the netdev on X is no change");

	/* THE DELETE EMPTIES THE LIST (-1, nil): every IP-host port's DA filter off (list 0, mode 0), no list held */
	g_netdev = Y;
	g_del_reply[0] = 0xffffffffu; g_del_row[0] = 9; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 1 && omcid_bridge_iphost_list_get() == 0xffffffffu &&
	       da_sets(&cap, 0, 0) == 2, "iphost follow: the delete answers -1 -> both ports' DA filter list 0, mode 0, no list");
	cap.n = cap.total = 0;
	g_netdev = Z;
	expect(omcid_ifevent_follow(&ctx, &mib, "host", true) == 0 && cap.n == 0, "iphost follow: no list held -> nothing");

	/* THE RE-REGISTRATION (an OLT firmware activation, an OLT change: omcid_rereg_teardown = every ME's shutdown) empties the
	 * list through the ports' removes — the MAC the list holds deleted — and nothing is held after it; the new MIB's port makes a
	 * new list with the netdev's MAC */
	g_netdev = X;
	g_add_reply = 5;
	(void)xfer(&ctx, &mib, 0x254, OMCI_ACT_CREATE, 47, 0x0254, c, 14, rsp, &r);
	g_netdev = Y;                             /* (no ifup reached omcid before the re-registration) */
	g_del_reply[0] = 5; g_del_reply[1] = 0xffffffffu; g_del_row[0] = g_del_row[1] = 0x11u; g_ndel = 0;
	cap.n = cap.total = 0;
	omcid_rereg_teardown(&ctx, &mib);
	d = find(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE, 0);
	expect(d >= 0 && filt_is(&cap.ev[d], OMCID_IOC_GPE_MAC_FILTER_DELETE, 5, X) && omcid_bridge_iphost_list_get() == 0xffffffffu,
	       "iphost follow: a re-registration's teardown deletes the MAC the list holds (X) and empties it");
	cap.n = cap.total = 0;
	expect(omcid_bridge_iphost_follow(&ctx, &mib) == 0 && cap.n == 0, "iphost follow: after the teardown nothing is held");
	mib_init(&mib);
	bridge1(&ctx, &mib);
	mbpcd_content(c, 1, 4, 1, 0);
	cap.n = cap.total = 0;
	(void)xfer(&ctx, &mib, 0x256, OMCI_ACT_CREATE, 47, 0x0256, c, 14, rsp, &r);
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	expect(a >= 0 && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 0xffffffffu, Y) &&
	       find(&cap, OMCID_IOC_GPE_MAC_FILTER_DELETE, 0) < 0,
	       "iphost follow: the new MIB's port makes a new list with the netdev's MAC (Y), nothing to swap");
	omcid_bridge_iphost_list_set(0xffffffffu);
	g_add_reply = 0;
	g_cfg = NULL;
	g_netdev = NULL;
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_iphost_follow);

/*@ W1334 part K (the V2 hand-over's open inference): THE BRIDGE-PORT ROW AND A LATER ME 47 UPDATE. The IP-host port's create
 * puts its destination-MAC filter (pointer + mode, @0x41a2d4 -> the row RMW @0x444ebc) and the preassign egress mask
 * (@0x43ce0c -> @0x444e68) into its bridge-port row AFTER its update; every later update of its ME 47 starts from a fresh row
 * (bridge_port_add, stock2 @0x445504). Every path that re-runs the update must leave those fields as the other MEs programmed
 * them: an OLT Set that changes a value, an OLT Set of the same value (no update: the guard), a refresh */
static void t_iphost_filter_kept(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32], depth4[3] = { 0x00, 0x08, 4 }, prio5[4] = { 0x08, 0x00, 0x00, 0x05 };
	struct omci_msg r;
	u32 da_p, da_m, eg;
	setup(&ctx, &mib, &cap);
	static const u8 host[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x21 };   /* the host netdev's MAC (the filter's one source) */
	g_netdev = host;
	g_add_reply = 5;
	omcid_bridge_iphost_list_set(0xffffffffu);
	mbpcd_content(c, 1, 4, 1, 0);
	expect(xfer(&ctx, &mib, 0x220, OMCI_ACT_CREATE, 47, 0x0201, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "iphost kept: 47 (TP 4) Create");
	da_p = rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_POINTER);
	da_m = rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE);
	eg = rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK);
	expect(da_p == 5 && da_m == 3 && eg == 0x3bfu, "iphost kept: the row holds the DA filter (list 5, mode 3) and mask 0x3bf");
	expect(xfer(&ctx, &mib, 0x221, OMCI_ACT_SET, 47, 0x0201, depth4, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "iphost kept: the OLT sets its MAC learning depth to 4 (a changed value: the update runs again)");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_POINTER) == da_p &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE) == da_m,
	       "iphost kept: after the OLT's Set the row's DA filter is as the create programmed it");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == eg,
	       "iphost kept: after the OLT's Set the row's preassign egress mask is as programmed");
	expect(xfer(&ctx, &mib, 0x222, OMCI_ACT_SET, 47, 0x0201, prio5, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE) == da_m &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == eg,
	       "iphost kept: a Set of its port priority -> the same");
	expect(omcid_me_refresh(&ctx, &mib, mib_me_find(&mib, 47, 0x0201)) == OMCI_MR_OK &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_POINTER) == da_p &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE) == da_m &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_EGRESS_FILTER_MASK) == eg,
	       "iphost kept: a refresh of its ME 47 -> the same");
	/* the fields the update itself owns are still a fresh row's: an ingress colour in the row (as a UNI-like or p-mapper
	 * update would leave it — the IP-host branch writes none) is 0 after the next update, the DA filter kept */
	{
		struct fake_row *fr = fake_row(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, false);
		if (fr)
			fr->data[3] |= 5u << 25;   /* BP_INGRESS_COLOR := 5 */
		expect(fr && rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_INGRESS_COLOR) == 5 &&
		       omcid_me_refresh(&ctx, &mib, mib_me_find(&mib, 47, 0x0201)) == OMCI_MR_OK &&
		       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_INGRESS_COLOR) == 0 &&
		       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_DA_FILTER_MODE) == da_m,
		       "iphost kept: a field the update owns (the ingress colour) is a fresh row's again, the DA filter kept");
	}
	g_netdev = NULL;
	omcid_bridge_iphost_list_set(0xffffffffu);
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_iphost_filter_kept);

/*@ r684 part IH1 (TASKS #825), OMCID-FIX(one ip host): under a MIB that shows the OLT IP host 1 alone (the PTIN-family models), the
 * OLT's IP-host bridge port names IP host 1 — the MAC the OLT reads from it (attribute 2) and the filter's are both the host
 * netdev's, and when netifd puts a new MAC on the netdev the host's ifup moves both */
static void t_iphost_one(void)
{
	static const u8 X[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x31 }, Y[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x32 };
	static const u8 zero[OMCID_ME_DATA_MAX];
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct me *ih;
	int err = 0, a;
	setup(&ctx, &mib, &cap);
	ctx.mib = &mib;
	g_cfg = NULL;
	g_netdev = X;
	g_add_reply = 5;
	omcid_bridge_iphost_list_set(0xffffffffu);
	ih = mib_me_create_ex(&ctx, &mib, 134, 1, OMCID_MECREATE_ACTIVE, zero, &err);
	expect(ih && omcid_iphost_me(&mib) == ih, "iphost one: 134/1, the MIB's only IP host, bound to the host interface");
	mbpcd_content(c, 1, 4, 1, 0);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x230, OMCI_ACT_CREATE, 47, 0x0231, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "iphost one: the OLT's IP-host port (TP 4 -> IP host 1) made");
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	expect(a >= 0 && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 0xffffffffu, X),
	       "iphost one: its filter admits the netdev's MAC (a new list)");
	set_be16(c, 0x4000);
	expect(xfer(&ctx, &mib, 0x231, OMCI_ACT_GET, 134, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       !memcmp(r.content + 3, X, 6), "iphost one: the OLT's Get of IP host 1's MAC = the netdev's");
	g_netdev = Y;
	g_del_reply[0] = 5; g_ndel = 0;
	cap.n = cap.total = 0;
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && omcid_ifevent_follow(&ctx, &mib, "host", true) == 1,
	       "iphost one: host's ifup with the netdev on Y -> IP host 1 refreshed, the filter followed (1)");
	a = find(&cap, OMCID_IOC_GPE_MAC_FILTER_ADD, 0);
	expect(a >= 0 && filt_is(&cap.ev[a], OMCID_IOC_GPE_MAC_FILTER_ADD, 5, Y), "iphost one: the filter now admits Y");
	set_be16(c, 0x4000);
	expect(xfer(&ctx, &mib, 0x232, OMCI_ACT_GET, 134, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       !memcmp(r.content + 3, Y, 6), "iphost one: the OLT's Get of IP host 1's MAC = Y, the filter's");
	g_netdev = NULL;
	omcid_bridge_iphost_list_set(0xffffffffu);
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_iphost_one);
