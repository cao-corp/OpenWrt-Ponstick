/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fwzone_test.c — omng_fwzone.c on the host (ASan/UBSan): the zone plan (every rule, idempotence, scope, the owner's zones
 * untouched) and the reachability verdicts / text (W1005). `make test-common-fwzone`. The plan's ops are applied with ucf's own
 * in-memory mutators, the result exported and compared with the expected file. The qemu proof on the image's uci, fw4 and a
 * kernel's nftables is port_scoping/scripts/gate_fw_zones.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "omng_fwzone.h"

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static u8 g_mem[4][256 * 1024] __attribute__((aligned(8)));

static void load(ucf_pkg *p, struct arena *a, int slot, const char *name, const char *text)
{
	arena_init(a, g_mem[slot], sizeof g_mem[slot]);
	ucf_init(p, a, name);
	if (ucf_parse(p, text, (u32)strlen(text))) { printf("BROKEN fixture %s (line %d)\n", name, p->err_line); exit(2); }
}

static void apply(ucf_pkg *p, const struct omng_fw_op *ops, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		const struct omng_fw_op *o = &ops[i];
		int r = o->op == OMNG_FW_ADD_LIST ? ucf_add_list(p, o->sec, o->opt, o->val)
		      : o->op == OMNG_FW_DEL_LIST ? ucf_del_list(p, o->sec, o->opt, o->val) : ucf_delete(p, o->sec, o->opt);
		CHECK(r >= 0 || r == -ENOENT, "op %u on %s.%s rc %d", i, o->sec, o->opt, r);
	}
}

static const char *export(const ucf_pkg *p, char *buf, u32 cap)
{
	strbuf sb;
	sb_init(&sb, buf, cap);
	ucf_export(p, &sb);
	return sb_str(&sb);
}

/* the stock firewall4 zones + one rule (enough for the plan; reach adds its own) */
#define FW_DEFAULTS "config defaults\n\toption input 'REJECT'\n\toption output 'ACCEPT'\n\toption forward 'REJECT'\n"
#define Z_LAN(net) "config zone\n\toption name 'lan'\n" net "\toption input 'ACCEPT'\n\toption output 'ACCEPT'\n\toption forward 'ACCEPT'\n"
#define Z_WAN(net) "config zone\n\toption name 'wan'\n" net "\toption input 'REJECT'\n\toption output 'ACCEPT'\n\toption forward 'DROP'\n"
#define R_PING "config rule\n\toption name 'Allow-Ping'\n\toption src 'wan'\n\toption proto 'icmp'\n\toption target 'ACCEPT'\n"
#define FW_STOCK FW_DEFAULTS Z_LAN("\tlist network 'lan'\n") Z_WAN("\tlist network 'wan'\n\tlist network 'wan6'\n") R_PING
#define FW_FRESH FW_DEFAULTS Z_LAN("\tlist network 'lct'\n") Z_WAN("\tlist network 'host'\n\tlist network 'host6'\n") R_PING
#define FW_FRESH_M FW_DEFAULTS Z_LAN("\tlist network 'lct'\n") \
	Z_WAN("\tlist network 'host'\n\tlist network 'host6'\n\tlist network 'mgmt'\n") R_PING

#define IF_LO "config interface 'loopback'\n\toption device 'lo'\n\toption proto 'static'\n"
#define IF_LCT(z) "config interface 'lct'\n\toption device 'lct0'\n\toption proto 'static'\n\toption ipaddr '192.168.1.10'\n" \
	"\toption netmask '255.255.255.0'\n\toption gateway '192.168.1.1'\n" z
#define IF_HOST(z) "config interface 'host'\n\toption device 'host'\n\toption proto 'none'\n" z
#define IF_HOST6 "config interface 'host6'\n\toption device '@host'\n\toption proto 'none'\n"
#define IF_MGMT(z) "config interface 'mgmt'\n\toption device '@host'\n\toption proto 'dhcp'\n" z
#define NET_FRESH IF_LO IF_LCT("") IF_HOST("") IF_HOST6
#define NET_LIVE IF_LO IF_LCT("\toption zone 'lan'\n") IF_HOST("\toption zone 'wan'\n") IF_HOST6
#define NET_MGMT IF_LO IF_LCT("") IF_HOST("") IF_HOST6 IF_MGMT("")
#define NET_LIVE_M IF_LO IF_LCT("\toption zone 'lan'\n") IF_HOST("\toption zone 'wan'\n") IF_HOST6 IF_MGMT("\toption zone 'wan'\n")

static char g_b1[64 * 1024], g_b2[64 * 1024];
static struct omng_fw_plan g_plan;

/* plan(fw_in, net_in, only) applied; the exports must equal fw_want / net_want; a second plan on the result must be empty */
static void plan_case(const char *name, const char *fw_in, const char *net_in, const char *only, const char *fw_want,
		      const char *net_want)
{
	ucf_pkg fw, net, fwe, nete;
	struct arena a0, a1, a2, a3;
	load(&fw, &a0, 0, "firewall", fw_in);
	load(&net, &a1, 1, "network", net_in);
	CHECK(omng_fw_plan(&fw, &net, only, &g_plan) == 0, "%s: plan rc", name);
	apply(&fw, g_plan.fw, g_plan.nfw);
	apply(&net, g_plan.net, g_plan.nnet);
	load(&fwe, &a2, 2, "firewall", fw_want);
	load(&nete, &a3, 3, "network", net_want);
	static char e1[64 * 1024], e2[64 * 1024];
	export(&fw, g_b1, sizeof g_b1);
	export(&fwe, e1, sizeof e1);
	CHECK(!strcmp(g_b1, e1), "%s: firewall\n--- got\n%s--- want\n%s", name, g_b1, e1);
	export(&net, g_b2, sizeof g_b2);
	export(&nete, e2, sizeof e2);
	CHECK(!strcmp(g_b2, e2), "%s: network\n--- got\n%s--- want\n%s", name, g_b2, e2);
	CHECK(omng_fw_plan(&fw, &net, only, &g_plan) == 0 && g_plan.nfw == 0 && g_plan.nnet == 0 && !g_plan.done[0],
	      "%s: a second run is not a no-op (%u fw, %u net ops: %s)", name, g_plan.nfw, g_plan.nnet, g_plan.done);
	printf("ok plan %s\n", name);
}

static void reach_case(const char *name, const char *fw_in, const char *net_in, bool enabled, const char *want_text)
{
	ucf_pkg fw, net;
	struct arena a0, a1;
	static struct omng_fw_reach r;
	load(&fw, &a0, 0, "firewall", fw_in);
	load(&net, &a1, 1, "network", net_in);
	omng_fw_reach_compute(fw_in[0] ? &fw : NULL, &net, enabled, &r);
	strbuf sb;
	sb_init(&sb, g_b1, sizeof g_b1);
	omng_fw_reach_text(&r, &sb);
	CHECK(!strcmp(sb_str(&sb), want_text), "%s: reach text\n  got  %s\n  want %s", name, sb_str(&sb), want_text);
	sb_init(&sb, g_b2, sizeof g_b2);
	omng_fw_reach_json(&r, &sb);
	CHECK(sb_ok(&sb) && g_b2[0] == '{' && strstr(g_b2, "\"reachable_from\":"), "%s: json %s", name, g_b2);
	printf("ok reach %s\n", name);
}

int main(void)
{
	/* ---- the plan ---- */
	plan_case("fresh image", FW_STOCK, NET_FRESH, NULL, FW_FRESH, NET_FRESH);
	plan_case("kept settings, the live unit's shape", FW_STOCK, NET_LIVE, NULL, FW_FRESH, NET_FRESH);
	plan_case("kept settings with mgmt", FW_STOCK, NET_LIVE_M, NULL, FW_FRESH_M, NET_MGMT);
	plan_case("already normalised", FW_FRESH, NET_FRESH, NULL, FW_FRESH, NET_FRESH);
	/* the owner's zone, rule and interface: untouched; lct moved by the owner into their zone stays there */
#define Z_GUEST "config zone\n\toption name 'guest'\n\tlist network 'guestif'\n\tlist network 'lct'\n\toption input 'REJECT'\n"
#define R_OWNER "config rule\n\toption name 'owner-ssh'\n\toption src 'guest'\n\toption dest_port '22'\n\toption target 'ACCEPT'\n"
#define IF_GUEST "config interface 'guestif'\n\toption device 'guest0'\n\toption proto 'static'\n\toption zone 'guest'\n"
	plan_case("owner's zone and rule", FW_STOCK Z_GUEST R_OWNER, NET_LIVE IF_GUEST, NULL,
		  FW_DEFAULTS Z_LAN("") Z_WAN("\tlist network 'host'\n\tlist network 'host6'\n") R_PING Z_GUEST R_OWNER,
		  IF_LO IF_LCT("") IF_HOST("") IF_HOST6 IF_GUEST);
	/* mgmt in BOTH stock zones: dropped from lan (rule 3) */
	plan_case("mgmt in lan and wan", FW_DEFAULTS Z_LAN("\tlist network 'lct'\n\tlist network 'mgmt'\n")
		  Z_WAN("\tlist network 'host'\n\tlist network 'host6'\n\tlist network 'mgmt'\n") R_PING, NET_MGMT, NULL, FW_FRESH_M,
		  NET_MGMT);
	/* fw4's string form of a list, and a duplicate: rewritten as a plain list */
	plan_case("option network string", FW_DEFAULTS Z_LAN("\toption network 'lan'\n") Z_WAN("\toption network 'wan wan6 host'\n")
		  R_PING, NET_FRESH, NULL,
		  FW_DEFAULTS "config zone\n\toption name 'lan'\n\toption input 'ACCEPT'\n\toption output 'ACCEPT'\n"
		  "\toption forward 'ACCEPT'\n\tlist network 'lct'\n"
		  "config zone\n\toption name 'wan'\n\toption input 'REJECT'\n\toption output 'ACCEPT'\n\toption forward 'DROP'\n"
		  "\tlist network 'host'\n\tlist network 'host6'\n" R_PING, NET_FRESH);
	/* mgmt scope: the stale entry goes, lct / host are not this caller's (stock lan stays) */
	plan_case("mgmt scope, stale entry", FW_DEFAULTS Z_LAN("\tlist network 'lan'\n") Z_WAN("\tlist network 'wan'\n\tlist network 'mgmt'\n")
		  R_PING, NET_FRESH, "mgmt", FW_DEFAULTS Z_LAN("\tlist network 'lan'\n") Z_WAN("\tlist network 'wan'\n") R_PING, NET_FRESH);
	plan_case("mgmt scope, created", FW_FRESH, NET_MGMT, "mgmt", FW_FRESH_M, NET_MGMT);
	plan_case("mgmt scope, legacy zone option", FW_FRESH, NET_FRESH IF_MGMT("\toption zone 'wan'\n"), "mgmt", FW_FRESH_M, NET_MGMT);
	{	/* no firewall package: nothing at all (an interface-side zone is never dropped without its list entry) */
		ucf_pkg net;
		struct arena a1;
		load(&net, &a1, 1, "network", NET_LIVE);
		CHECK(omng_fw_plan(NULL, &net, NULL, &g_plan) == 0 && !g_plan.nfw && !g_plan.nnet && g_plan.why[0],
		      "no firewall: %u %u '%s'", g_plan.nfw, g_plan.nnet, g_plan.why);
		printf("ok plan no firewall package\n");
	}
	{	/* no wan zone: host keeps its interface-side zone (rule 4), lct is normalised */
		ucf_pkg fw, net;
		struct arena a0, a1;
		load(&fw, &a0, 0, "firewall", FW_DEFAULTS Z_LAN("\tlist network 'lan'\n"));
		load(&net, &a1, 1, "network", NET_LIVE);
		CHECK(omng_fw_plan(&fw, &net, NULL, &g_plan) == 0 && g_plan.nnet == 1 && str_eq(g_plan.net[0].sec, "lct")
		      && strstr(g_plan.why, "keeps its option zone 'wan'"), "no wan zone: %u net ops, why '%s'", g_plan.nnet, g_plan.why);
		printf("ok plan no wan zone\n");
	}

	/* ---- reachability ---- */
	reach_case("fresh", FW_FRESH, NET_FRESH, true, "reachable from: lct (lan zone) only");
	reach_case("with mgmt", FW_FRESH_M, NET_MGMT, true, "reachable from: lct (lan zone) only");
	/* the old form (an old backup restored: the zones name lan / wan, the interfaces carry option zone) — fw4 honours it */
	reach_case("legacy interface-side zones", FW_STOCK, NET_LIVE, true, "reachable from: lct (lan zone) only");
	reach_case("legacy interface-side zones, mgmt", FW_STOCK, NET_LIVE_M, true, "reachable from: lct (lan zone) only");
	reach_case("lct in no zone", FW_STOCK, NET_FRESH, true, "reachable from: no interface (ssh and the web interface are closed on every one)");
	reach_case("firewall disabled", FW_FRESH, NET_FRESH, false, "reachable from: every interface (the firewall service is disabled)");
	reach_case("firewall unreadable", "", NET_FRESH, true, "reachable from: unknown (the firewall configuration cannot be read)");
	reach_case("owner opens ssh on wan", FW_FRESH "config rule\n\toption src 'wan'\n\toption proto 'tcp'\n\toption dest_port '22'\n"
		   "\toption target 'ACCEPT'\n", NET_FRESH, true, "reachable from: lct (lan zone), host (wan zone; ssh), host6 (wan zone; ssh)");
	reach_case("owner opens 80-443 for one address", FW_FRESH "config rule\n\toption src 'wan'\n\toption src_ip '203.0.113.7'\n"
		   "\toption dest_port '80-443'\n\toption target 'ACCEPT'\n", NET_FRESH, true,
		   "reachable from: lct (lan zone), host (wan zone; http from some sources, https from some sources), host6 (wan zone; "
		   "http from some sources, https from some sources)");
	reach_case("owner blocks ssh on lan", FW_DEFAULTS Z_LAN("\tlist network 'lct'\n") Z_WAN("\tlist network 'host'\n")
		   "config rule\n\toption src 'lan'\n\toption dest_port '22'\n\toption target 'REJECT'\n", IF_LO IF_LCT("") IF_HOST(""), true,
		   "reachable from: lct (lan zone; http, https) only");
	reach_case("redirect from wan to the module's ssh", FW_FRESH "config redirect\n\toption src 'wan'\n\toption src_dport '2222'\n"
		   "\toption dest_port '22'\n\toption target 'DNAT'\n", NET_FRESH, true,
		   "reachable from: lct (lan zone), host (wan zone; ssh from some sources), host6 (wan zone; ssh from some sources)");
	/* fw4 matches DEVICES: host6 listed in lan puts device host — host and mgmt too — behind lan's ACCEPT (zone order) */
	reach_case("host6 in lan", FW_DEFAULTS Z_LAN("\tlist network 'lct'\n\tlist network 'host6'\n") Z_WAN("\tlist network 'host'\n"),
		   NET_FRESH, true, "reachable from: lct (lan zone), host (lan zone), host6 (lan zone)");
	if (g_fail) { printf("fwzone_test: %d FAILED\n", g_fail); return 1; }
	printf("fwzone_test: PASS\n");
	return 0;
}
