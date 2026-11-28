/* SPDX-License-Identifier: GPL-2.0-only */
/* harness.c (test/netifd_box/) — netifd requests of the OLT's IP host, built by omcid's own builders (omcid_net_cfg.c) from an
 * attribute image and sent by the daemon's own libubus glue (sysglue/ubus_glue.c), to whatever netifd answers on the box's
 * ubusd. TEST ONLY: test/netifd_box/netifd_box.py runs it beside the image's ubusd + netifd under qemu (r684 part IH3).
 *
 *   netifd_box_harness v4static IP MASK [GW]     ME 134: IP options 0, attributes 4 / 5 / 6
 *   netifd_box_harness v4dhcp IDENTIFIER         ME 134: IP options 1, attribute 3 = IDENTIFIER (its bytes, at most 25)
 *   netifd_box_harness v6static ADDR PREFIX/LEN GW DNS   ME 347: IP options 1 (static), attributes 7 / 13 / 8 / 9
 *
 *   rm4 | rm6                                    the shutdown's remove of omci_host / omci_host6
 *   wait PATH                                    service the glue until PATH exists (the box script's turn), at most 120 s
 *   burst / settle                               queue the steps between them without waiting (Sets back to back), then
 *                                                service until all are carried out
 *   hold WINDOW GO                               the next request step: once its first call is SENT (one service), create
 *                                                WINDOW and service nothing until GO exists (at most 120 s) — the box
 *                                                restarts ubusd or netifd meanwhile (r684 RV2: the request in that window)
 * A lost connection to ubusd is re-made as the daemon's loop does (omcid_sys_ubus.c try_connect: every 5 s there, every 100 ms
 * here, so the glue is back before netifd — whose own retry is 2 s — and an add meets a netifd without its `network` object):
 * `reconnected after N ms` on stdout.
 * Steps are separated by `--` and run in ONE process — one glue, as in the daemon (r684 part IH4: the glue remembers what it
 * asked for). Each request step prints its options (`opt NAME=VALUE`, a list as `[a,b]`), then — unless in a burst — services
 * the glue until netifd answered every call it took (next_due back to 0): `step K answered in N ms`. exit 0 all answered ·
 * 1 refused / not answered / the glue warned · 2 no ubusd · 3 usage. */
#include "omcid_net_cfg.h"
#include "sysglue/omcid_glue.h"
#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_warned;
static const char *g_hold_win, *g_hold_go;   /* `hold`: the next request's window */

/* the glue's busy answer to an API call comes from omcid's API layer (omcid_ubusapi.c), which this program does not link: no
 * API call reaches it (nothing calls the "omcid" object the glue adds) */
void omcid_api_busy(const struct omcid_rb_ops *rb)
{
	(void)rb;
}

static void on_log(int prio, const char *msg)
{
	fprintf(stderr, "glue[%d]: %s\n", prio, msg);
	if (prio <= 4)
		g_warned = 1;
}

static void on_event(void *user, const char *type, const char *iface, const char *action)
{
	(void)user; (void)type; (void)iface; (void)action;
}

static uint64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

static int v4(const char *s, u8 *out)
{
	return inet_pton(AF_INET, s, out) == 1 ? 0 : -1;
}

static int v6(const char *s, u8 *out)
{
	return inet_pton(AF_INET6, s, out) == 1 ? 0 : -1;
}

static void show(const struct omcid_net_opt *o, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		const struct omcid_net_keydef *d = &omcid_net_keys[o[i].key];
		if (d->kind == OMCID_NET_LIST) {
			printf("opt %s=[", d->name);
			for (u32 k = 0; k < o[i].n && k < 2u; k++)
				printf("%s%s", k ? "," : "", o[i].v[k]);
			printf("]\n");
		} else {
			printf("opt %s=%s\n", d->name, o[i].v[0]);
		}
	}
	fflush(stdout);
}

/* the connection went: connect again every 100 ms (the daemon: every RETRY_MS), at most 60 s -> 0 · 1 never */
static int reconnect(void)
{
	uint64_t t0 = now_ms();
	while (now_ms() < t0 + 60000u) {
		if (omcid_glue_ubus_connect() == 0) {
			printf("reconnected after %llu ms\n", (unsigned long long)(now_ms() - t0));
			fflush(stdout);
			return 0;
		}
		usleep(100000);
	}
	return 1;
}

/* service the glue until every queued request is carried out (next_due 0), a lost connection made again: 0 · 1 the connection
 * could not be made again · 2 not within 90 s */
static int settle(void)
{
	uint64_t end = now_ms() + 90000u;
	while (now_ms() < end) {
		if (omcid_glue_ubus_service(now_ms(), 0) != 0) {
			if (reconnect() != 0)
				return 1;
			continue;
		}
		if (omcid_glue_ubus_next_due() == 0)
			return 0;
		struct pollfd p = { omcid_glue_ubus_fd(), POLLIN, 0 };
		if (poll(&p, 1, 100) > 0 && omcid_glue_ubus_service(now_ms(), 1) != 0 && reconnect() != 0)
			return 1;
	}
	return 2;
}

/* `hold`: the request just queued has its first call sent (one service), then WINDOW is made and nothing is serviced until GO
 * exists — what ubusd and netifd do meanwhile reaches the glue as it would a daemon busy elsewhere: 0 · 1 GO never came */
static int hold_window(void)
{
	const char *win = g_hold_win, *go = g_hold_go;
	uint64_t end = now_ms() + 120000u;
	g_hold_win = g_hold_go = NULL;
	(void)omcid_glue_ubus_service(now_ms(), 0);
	FILE *f = fopen(win, "w");
	if (!f)
		return 1;
	fclose(f);
	while (access(go, F_OK) != 0) {
		if (now_ms() >= end)
			return 1;
		usleep(50000);
	}
	return 0;
}

/* one step: argv[0..n) -> 0 done · 1 failed · 3 usage */
static int step(int k, char **a, int n, bool burst)
{
	u8 nd[256];
	int rc;
	memset(nd, 0, sizeof nd);
	if (n == 1 && (!strcmp(a[0], "rm4") || !strcmp(a[0], "rm6"))) {
		rc = omcid_glue_net_remove(a[0][2] == '4' ? OMCID_NET_IPHOST : OMCID_NET_IPHOST6);
	} else if (n == 2 && !strcmp(a[0], "wait")) {
		uint64_t end = now_ms() + 120000u;
		while (access(a[1], F_OK) != 0) {
			if (now_ms() >= end)
				return 1;
			if (settle() == 1)
				return 1;
			usleep(100000);
		}
		return 0;
	} else if ((n == 3 || n == 4) && !strcmp(a[0], "v4static")) {
		struct omcid_iph_cfg c;
		if (v4(a[1], nd + 32) || v4(a[2], nd + 36) || (n == 4 && v4(a[3], nd + 40)) || !omcid_iph_cfg_build(&c, nd))
			return 3;
		show(c.o, c.n);
		rc = omcid_glue_net_set(OMCID_NET_IPHOST, c.o, c.n);
	} else if (n == 2 && !strcmp(a[0], "v4dhcp")) {
		struct omcid_iph_cfg c;
		nd[0] = 1;
		memcpy(nd + 7, a[1], strnlen(a[1], 25));
		if (!omcid_iph_cfg_build(&c, nd))
			return 3;
		show(c.o, c.n);
		rc = omcid_glue_net_set(OMCID_NET_IPHOST, c.o, c.n);
	} else if (n == 5 && !strcmp(a[0], "v6static")) {
		struct omcid_ip6h_cfg c;
		char pfx[64], *slash;
		snprintf(pfx, sizeof pfx, "%s", a[2]);
		slash = strchr(pfx, '/');
		if (!slash)
			return 3;
		*slash = 0;
		nd[0] = 1;
		nd[193] = (u8)atoi(slash + 1);
		if (v6(a[1], nd + 48) || v6(pfx, nd + 194) || v6(a[3], nd + 64) || v6(a[4], nd + 80) || !omcid_ip6h_cfg_build(&c, nd))
			return 3;
		show(c.o, c.n);
		rc = omcid_glue_net_set(OMCID_NET_IPHOST6, c.o, c.n);
	} else {
		return 3;
	}
	if (rc != 0)
		return 1;
	if (burst)
		return 0;
	uint64_t t0 = now_ms();
	if (g_hold_win && hold_window() != 0) {
		fprintf(stderr, "step %d: the hold's go never came\n", k);
		return 1;
	}
	if (settle() != 0) {
		fprintf(stderr, "step %d: netifd did not answer\n", k);
		return 1;
	}
	printf("step %d answered in %llu ms\n", k, (unsigned long long)(now_ms() - t0));
	fflush(stdout);
	return 0;
}

int main(int argc, char **argv)
{
	bool burst = false;
	int k = 0;
	if (argc < 2)
		goto usage;
	omcid_glue_ubus_setup(on_event, NULL, on_log);
	int up = -1;
	for (int t = 0; t < 100 && up != 0; t++) {
		up = omcid_glue_ubus_connect();
		if (up != 0)
			usleep(100000);
	}
	if (up != 0) {
		fprintf(stderr, "no ubusd\n");
		return 2;
	}
	for (int i = 1; i < argc; ) {
		int j = i;
		while (j < argc && strcmp(argv[j], "--"))
			j++;
		k++;
		if (j - i == 1 && !strcmp(argv[i], "burst")) {
			burst = true;
		} else if (j - i == 3 && !strcmp(argv[i], "hold")) {
			g_hold_win = argv[i + 1];
			g_hold_go = argv[i + 2];
		} else if (j - i == 1 && !strcmp(argv[i], "settle")) {
			uint64_t t0 = now_ms();
			burst = false;
			if (settle() != 0)
				return 1;
			printf("step %d settled in %llu ms\n", k, (unsigned long long)(now_ms() - t0));
			fflush(stdout);
		} else {
			int rc = step(k, argv + i, j - i, burst);
			if (rc == 3)
				goto usage;
			if (rc)
				return 1;
		}
		i = j + 1;
	}
	if (settle() != 0)
		return 1;
	printf("answered\n");
	return g_warned ? 1 : 0;
usage:
	fprintf(stderr, "usage: netifd_box_harness STEP [-- STEP ...]; STEP = v4static IP MASK [GW] | v4dhcp IDENTIFIER | "
		"v6static ADDR PREFIX/LEN GW DNS | rm4 | rm6 | wait PATH | burst | settle | hold WINDOW GO\n");
	return 3;
}
