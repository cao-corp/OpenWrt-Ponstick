/* SPDX-License-Identifier: GPL-2.0-only */
/* lm_frames.c — TEST ONLY (src/lldp_mndp/tool.mk): lm_core.c's frame builders on the host. The inputs come on the command line,
 * the frames go to stdout as a pcap (LINKTYPE_ETHERNET) for test/lm_check.py, which decodes them with tcpdump and with its own
 * decoder. A third use: `lm_frames --dev NAME` prints lm_dev_ok's answer (1 / 0).
 *
 *   lm_frames MAC IP|- IFINDEX UPTIME IFNAME HOSTNAME MODEL PLATFORM VERSION SEQ   -> LLDP (TTL 120), MNDP (seq SEQ), LLDP (TTL 0)
 * Texts go through lm_text_clean first, as lldp_mndp.c does.
 */
#include "lm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

static void put32le(FILE *f, u32 v) { u8 b[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) }; fwrite(b, 1, 4, f); }
static void put16le(FILE *f, u16 v) { u8 b[2] = { (u8)v, (u8)(v >> 8) }; fwrite(b, 1, 2, f); }

static void rec(const u8 *p, u32 n, u32 t)
{
	put32le(stdout, t);
	put32le(stdout, 0);
	put32le(stdout, n);
	put32le(stdout, n);
	fwrite(p, 1, n, stdout);
}

int main(int argc, char **argv)
{
	static u8 f[LM_FRAME_MAX];
	struct lm_info in;
	unsigned m[6];
	u32 n;
	if (argc == 3 && !strcmp(argv[1], "--dev")) {
		printf("%d\n", lm_dev_ok(argv[2]) ? 1 : 0);
		return 0;
	}
	if (argc != 11) {
		fprintf(stderr, "usage: lm_frames MAC IP|- IFINDEX UPTIME IFNAME HOSTNAME MODEL PLATFORM VERSION SEQ | --dev NAME\n");
		return 2;
	}
	memset(&in, 0, sizeof in);
	if (sscanf(argv[1], "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) != 6) return 2;
	for (int i = 0; i < 6; i++) in.mac[i] = (u8)m[i];
	if (strcmp(argv[2], "-")) {
		if (inet_pton(AF_INET, argv[2], in.ip) != 1) return 2;
		in.has_ip = true;
	}
	in.ifindex = (u32)strtoul(argv[3], NULL, 10);
	in.uptime_s = (u32)strtoul(argv[4], NULL, 10);
	snprintf(in.ifname, sizeof in.ifname, "%s", argv[5]);
	lm_text_clean(in.hostname, argv[6], sizeof in.hostname);
	lm_text_clean(in.model, argv[7], sizeof in.model);
	lm_text_clean(in.platform, argv[8], sizeof in.platform);
	lm_text_clean(in.version, argv[9], sizeof in.version);
	/* pcap global header: magic, 2.4, tz 0, sigfigs 0, snaplen 65535, LINKTYPE_ETHERNET */
	put32le(stdout, 0xa1b2c3d4u);
	put16le(stdout, 2);
	put16le(stdout, 4);
	put32le(stdout, 0);
	put32le(stdout, 0);
	put32le(stdout, 65535);
	put32le(stdout, 1);
	if (!(n = lm_lldp_frame(&in, LM_TTL_S, f, sizeof f))) return 1;
	rec(f, n, 1);
	if (!(n = lm_mndp_frame(&in, (u16)strtoul(argv[10], NULL, 10), f, sizeof f))) return 1;
	rec(f, n, 2);
	if (!(n = lm_lldp_frame(&in, 0, f, sizeof f))) return 1;
	rec(f, n, 3);
	return fflush(stdout) ? 1 : 0;
}
