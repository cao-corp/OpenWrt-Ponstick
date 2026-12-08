/* SPDX-License-Identifier: GPL-2.0-only
 *
 * vlan-probe: Combined OMCI service_map + lightweight active L2 probe
 * (PPPoE PADI + DHCP Discover) for automatic VLAN discovery on SFP PON sticks.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define MAX_CANDS       16
#define SERVICE_MAP_JS  "/var/run/omci-ng/service_map.json"
#define PROBE_OUT_JS    "/var/run/omci-ng/vlan_probe.json"

struct cand {
	int gem;
	int vid;
	int queue_prio;  /* OMCI strict priority queue (lower = higher prio, -1 = unset) */
	char omci_purpose[32];
	char ifname[32];
	int ifindex;
	uint8_t mac[6];
	int fd;
	uint32_t xid;

	bool got_pado;
	char ac_name[64];

	bool got_dhcp;
	bool is_mcast_src;
	char offer_ip[32];
	char router_ip[32];
	char dns_ip[32];
	char opt43[128];
	char opt120[128];

	char role[32];   /* internet | tr069 | voip | iptv | unknown */
	char proto[16];  /* pppoe | ipoe | dhcp | none */
};

static uint16_t ip_csum(const uint8_t *b, int len)
{
	uint32_t s = 0;
	for (int i = 0; i + 1 < len; i += 2)
		s += ((uint32_t)b[i] << 8) | b[i + 1];
	if (len & 1)
		s += (uint32_t)b[len - 1] << 8;
	while (s >> 16)
		s = (s & 0xffff) + (s >> 16);
	return (uint16_t)~s;
}

static void json_esc(FILE *f, const char *s)
{
	fputc('"', f);
	for (const char *p = s ? s : ""; *p; p++) {
		if (*p == '"' || *p == '\\')
			fputc('\\', f);
		else if ((unsigned char)*p < 0x20)
			continue;
		fputc(*p, f);
	}
	fputc('"', f);
}

static int add_cand(struct cand *cands, int *nc, int gem, int vid,
		    int queue_prio, const char *omci_purpose)
{
	if (*nc >= MAX_CANDS || gem <= 0 || vid < 0 || vid > 4094)
		return 0;
	for (int i = 0; i < *nc; i++) {
		if (cands[i].gem == gem && cands[i].vid == vid)
			return 0;
	}
	struct cand *c = &cands[*nc];
	memset(c, 0, sizeof(*c));
	c->gem = gem;
	c->vid = vid;
	c->queue_prio = queue_prio;
	c->fd = -1;
	if (omci_purpose && omci_purpose[0])
		snprintf(c->omci_purpose, sizeof(c->omci_purpose), "%s", omci_purpose);
	(*nc)++;
	return 1;
}

/* Lightweight parser for /var/run/omci-ng/service_map.json services[] */
static void load_omci_candidates(struct cand *cands, int *nc,
				 bool *has_mcast, int *mcast_router_vid)
{
	*has_mcast = false;
	*mcast_router_vid = -1;
	FILE *f = fopen(SERVICE_MAP_JS, "r");
	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	long fsz = ftell(f);
	if (fsz <= 0 || fsz > 512 * 1024) {
		fclose(f);
		return;
	}
	fseek(f, 0, SEEK_SET);
	char *buf = malloc((size_t)fsz + 1);
	if (!buf) {
		fclose(f);
		return;
	}
	size_t n = fread(buf, 1, (size_t)fsz, f);
	fclose(f);
	buf[n] = '\0';

	const char *srv = strstr(buf, "\"services\"");
	if (!srv) {
		free(buf);
		return;
	}

	const char *p = srv;
	while ((p = strstr(p, "\"id\":\"bp:")) != NULL) {
		const char *next = strstr(p + 9, "\"id\":\"bp:");
		size_t slen = next ? (size_t)(next - p) : strlen(p);
		char *seg = strndup(p, slen);
		if (!seg)
			break;

		if (strstr(seg, "\"mc\":true")) {
			*has_mcast = true;
			const char *rv = strstr(seg, "\"router_vid\":");
			if (rv) {
				int v = atoi(rv + 13);
				if (v >= 1 && v <= 4094)
					*mcast_router_vid = v;
			}
			free(seg);
			p += 9;
			continue;
		}

		int gem = 0;
		const char *gp = strstr(seg, "\"gems\":[");
		if (gp)
			gem = atoi(gp + 8);

		int qprio = -1;
		const char *qp = strstr(seg, "\"priority\":");
		if (qp)
			qprio = atoi(qp + 11);

		char purpose[32] = "";
		const char *pp = strstr(seg, "\"purpose\":\"");
		if (pp) {
			pp += 11;
			const char *pe = strchr(pp, '"');
			if (pe && (size_t)(pe - pp) < sizeof(purpose)) {
				memcpy(purpose, pp, (size_t)(pe - pp));
				purpose[pe - pp] = '\0';
			}
		}

		int added = 0;
		const char *vp = strstr(seg, "\"vids\":[");
		if (vp && gem > 0) {
			vp += 8;
			while (*vp && *vp != ']') {
				while (*vp && !isdigit((unsigned char)*vp) && *vp != ']')
					vp++;
				if (*vp == ']' || !*vp)
					break;
				int vid = atoi(vp);
				if (vid >= 1 && vid <= 4094)
					added += add_cand(cands, nc, gem, vid, qprio, purpose);
				while (*vp && isdigit((unsigned char)*vp))
					vp++;
			}
		}

		/* Transparent / "any" OLT services have empty plan.vids: also pick up
		 * numeric olt_vid entries from us[]/ds[] (e.g. user uvlan/tvlan), and
		 * fall back to untagged (vid=0) when plan.any is true and no VID exists.
		 */
		if (gem > 0) {
			const char *op = seg;
			while ((op = strstr(op, "\"olt_vid\":")) != NULL) {
				op += 10;
				while (*op == ' ')
					op++;
				if (isdigit((unsigned char)*op)) {
					int vid = atoi(op);
					if (vid >= 1 && vid <= 4094)
						added += add_cand(cands, nc, gem, vid, qprio, purpose);
				}
			}
			if (added == 0 && strstr(seg, "\"any\":true"))
				add_cand(cands, nc, gem, 0, qprio, purpose);
		}

		free(seg);
		p += 9;
	}

	free(buf);
}

static void send_padi(struct cand *c)
{
	uint8_t pkt[128];
	memset(pkt, 0, sizeof(pkt));
	int p = 0;
	memset(pkt + p, 0xff, 6); p += 6;
	memcpy(pkt + p, c->mac, 6); p += 6;
	if (c->vid > 0) {
		pkt[p++] = 0x81; pkt[p++] = 0x00;
		pkt[p++] = (uint8_t)((c->vid >> 8) & 0x0f);
		pkt[p++] = (uint8_t)(c->vid & 0xff);
	}
	pkt[p++] = 0x88; pkt[p++] = 0x63;
	pkt[p++] = 0x11; pkt[p++] = 0x09; /* PADI */
	pkt[p++] = 0x00; pkt[p++] = 0x00;
	pkt[p++] = 0x00; pkt[p++] = 0x0c;
	pkt[p++] = 0x01; pkt[p++] = 0x01; pkt[p++] = 0x00; pkt[p++] = 0x00;
	pkt[p++] = 0x01; pkt[p++] = 0x03; pkt[p++] = 0x00; pkt[p++] = 0x04;
	pkt[p++] = (uint8_t)(c->xid >> 24);
	pkt[p++] = (uint8_t)(c->xid >> 16);
	pkt[p++] = (uint8_t)(c->xid >> 8);
	pkt[p++] = (uint8_t)(c->xid);
	if (p < 64) p = 64;

	struct sockaddr_ll sll = { 0 };
	sll.sll_family = AF_PACKET;
	sll.sll_ifindex = c->ifindex;
	sll.sll_halen = 6;
	memset(sll.sll_addr, 0xff, 6);
	(void)sendto(c->fd, pkt, (size_t)p, 0, (struct sockaddr *)&sll, sizeof(sll));
}

static void send_dhcp_discover(struct cand *c, const char *opt60)
{
	uint8_t pkt[460];
	memset(pkt, 0, sizeof(pkt));
	int p = 0;
	memset(pkt + p, 0xff, 6); p += 6;
	memcpy(pkt + p, c->mac, 6); p += 6;
	if (c->vid > 0) {
		pkt[p++] = 0x81; pkt[p++] = 0x00;
		pkt[p++] = (uint8_t)((c->vid >> 8) & 0x0f);
		pkt[p++] = (uint8_t)(c->vid & 0xff);
	}
	pkt[p++] = 0x08; pkt[p++] = 0x00;

	int ip_off = p;
	uint8_t *ip = pkt + ip_off;
	uint8_t *udp = pkt + ip_off + 20;
	uint8_t *bp = pkt + ip_off + 28;

	bp[0] = 1; bp[1] = 1; bp[2] = 6;
	bp[4] = (uint8_t)(c->xid >> 24);
	bp[5] = (uint8_t)(c->xid >> 16);
	bp[6] = (uint8_t)(c->xid >> 8);
	bp[7] = (uint8_t)(c->xid);
	bp[10] = 0x80; /* Broadcast flag */
	memcpy(bp + 28, c->mac, 6);
	bp[236] = 99; bp[237] = 130; bp[238] = 83; bp[239] = 99;
	int o = 240;
	bp[o++] = 53; bp[o++] = 1; bp[o++] = 1; /* DHCPDISCOVER */
	if (opt60 && opt60[0]) {
		size_t vlen = strlen(opt60);
		if (vlen > 64) vlen = 64;
		bp[o++] = 60;
		bp[o++] = (uint8_t)vlen;
		memcpy(bp + o, opt60, vlen);
		o += (int)vlen;
	}
	/* Opt 55: Subnet, Router, DNS, Domain, Opt43(ACS), Opt60, Opt120(SIP), Opt121 */
	bp[o++] = 55; bp[o++] = 8;
	bp[o++] = 1; bp[o++] = 3; bp[o++] = 6; bp[o++] = 15;
	bp[o++] = 43; bp[o++] = 60; bp[o++] = 120; bp[o++] = 121;
	bp[o++] = 255;
	if (o < 300) o = 300;

	int udp_len = 8 + o;
	int ip_len = 20 + udp_len;

	ip[0] = 0x45;
	ip[2] = (uint8_t)(ip_len >> 8); ip[3] = (uint8_t)(ip_len);
	ip[8] = 64; ip[9] = 17;
	memset(ip + 16, 0xff, 4);
	uint16_t csum = ip_csum(ip, 20);
	ip[10] = (uint8_t)(csum >> 8); ip[11] = (uint8_t)(csum);

	udp[0] = 0; udp[1] = 68;
	udp[2] = 0; udp[3] = 67;
	udp[4] = (uint8_t)(udp_len >> 8); udp[5] = (uint8_t)(udp_len);

	struct sockaddr_ll sll = { 0 };
	sll.sll_family = AF_PACKET;
	sll.sll_ifindex = c->ifindex;
	sll.sll_halen = 6;
	memset(sll.sll_addr, 0xff, 6);
	(void)sendto(c->fd, pkt, (size_t)(ip_off + ip_len), 0,
		     (struct sockaddr *)&sll, sizeof(sll));
}

static void parse_opt120(const uint8_t *d, int len, char *out, size_t sz)
{
	out[0] = '\0';
	if (len < 2)
		return;
	if (d[0] == 1 && len >= 5) {
		/* IPv4 list */
		snprintf(out, sz, "%u.%u.%u.%u", d[1], d[2], d[3], d[4]);
	} else if (d[0] == 0) {
		/* RFC 1035 DNS labels */
		int p = 1;
		size_t o = 0;
		while (p < len && d[p] != 0 && o + 2 < sz) {
			int l = d[p++];
			if (p + l > len)
				break;
			if (o > 0)
				out[o++] = '.';
			for (int i = 0; i < l && o + 1 < sz; i++)
				out[o++] = (char)d[p++];
		}
		out[o] = '\0';
	}
}

static void parse_frame(struct cand *c, const uint8_t *buf, int len)
{
	if (len < 18)
		return;
	int off = 12;
	uint16_t eth = ((uint16_t)buf[off] << 8) | buf[off + 1];
	int vid = -1;
	if (eth == 0x8100 && len >= 22) {
		vid = (((uint16_t)buf[off + 2] << 8) | buf[off + 3]) & 0x0fff;
		off += 4;
		eth = ((uint16_t)buf[off] << 8) | buf[off + 1];
	}
	off += 2;
	if (c->vid == 0) {
		if (vid >= 0)
			return;
	} else if (vid >= 0 && vid != c->vid) {
		return;
	}

	/* PPPoE PADO */
	if (eth == 0x8863 && off + 6 <= len) {
		if (buf[off] == 0x11 && buf[off + 1] == 0x07) {
			uint16_t plen = ((uint16_t)buf[off + 4] << 8) | buf[off + 5];
			int tp = off + 6, end = tp + plen;
			if (end > len) end = len;
			bool matched = false;
			char ac[64] = "";
			while (tp + 4 <= end) {
				uint16_t ttype = ((uint16_t)buf[tp] << 8) | buf[tp + 1];
				uint16_t tlen = ((uint16_t)buf[tp + 2] << 8) | buf[tp + 3];
				tp += 4;
				if (tp + tlen > end) break;
				if (ttype == 0x0103 && tlen == 4) {
					uint32_t hu = ((uint32_t)buf[tp] << 24) | ((uint32_t)buf[tp+1] << 16) |
						      ((uint32_t)buf[tp+2] << 8) | buf[tp+3];
					if (hu == c->xid) matched = true;
				} else if (ttype == 0x0102 && tlen > 0) {
					int n = tlen < 63 ? tlen : 63;
					memcpy(ac, buf + tp, (size_t)n);
					ac[n] = '\0';
				}
				tp += tlen;
			}
			if (matched) {
				c->got_pado = true;
				snprintf(c->ac_name, sizeof(c->ac_name), "%s", ac);
			}
		}
		return;
	}

	/* DHCP Offer */
	if (eth == 0x0800 && off + 28 + 240 <= len) {
		if ((buf[off] >> 4) != 4 || buf[off + 9] != 17)
			return;
		int ihl = (buf[off] & 0x0f) * 4;
		int uoff = off + ihl;
		if (uoff + 8 + 240 > len)
			return;
		uint16_t sport = ((uint16_t)buf[uoff] << 8) | buf[uoff + 1];
		uint16_t dport = ((uint16_t)buf[uoff + 2] << 8) | buf[uoff + 3];
		if (sport != 67 || dport != 68)
			return;
		const uint8_t *bp = buf + uoff + 8;
		int bplen = len - (uoff + 8);
		if (bp[0] != 2)
			return;
		uint32_t xid = ((uint32_t)bp[4] << 24) | ((uint32_t)bp[5] << 16) |
			       ((uint32_t)bp[6] << 8) | bp[7];
		if (xid != c->xid)
			return;

		c->got_dhcp = true;
		snprintf(c->offer_ip, sizeof(c->offer_ip), "%u.%u.%u.%u",
			 bp[16], bp[17], bp[18], bp[19]);
		int op = 240;
		while (op + 2 <= bplen && bp[op] != 255) {
			if (bp[op] == 0) { op++; continue; }
			uint8_t code = bp[op], olen = bp[op + 1];
			op += 2;
			if (op + olen > bplen) break;
			if (code == 3 && olen >= 4) {
				snprintf(c->router_ip, sizeof(c->router_ip), "%u.%u.%u.%u",
					 bp[op], bp[op+1], bp[op+2], bp[op+3]);
			} else if (code == 6 && olen >= 4) {
				snprintf(c->dns_ip, sizeof(c->dns_ip), "%u.%u.%u.%u",
					 bp[op], bp[op+1], bp[op+2], bp[op+3]);
			} else if (code == 43 && olen > 0) {
				int n = olen < 60 ? olen : 60;
				for (int i = 0; i < n; i++)
					snprintf(c->opt43 + i * 2, 3, "%02x", bp[op + i]);
			} else if (code == 120 && olen >= 2) {
				parse_opt120(bp + op, olen, c->opt120, sizeof(c->opt120));
			}
			op += olen;
		}
	}
}

static bool is_isp_private_ip(const char *ip)
{
	unsigned int a = 0, b = 0;
	if (sscanf(ip, "%u.%u.", &a, &b) != 2)
		return false;
	/* RFC1918 + RFC6598 CGNAT + common China ISP internal nets (9/8, 11/8) */
	if (a == 9 || a == 10 || a == 11)
		return true;
	if (a == 172 && b >= 16 && b <= 31)
		return true;
	if (a == 192 && b == 168)
		return true;
	if (a == 100 && b >= 64 && b <= 127)
		return true;
	return false;
}

static bool ac_looks_iptv(const char *ac)
{
	if (!ac || !ac[0])
		return false;
	return strcasestr(ac, "iptv") != NULL ||
	       strcasestr(ac, "itv") != NULL ||
	       strcasestr(ac, "vod") != NULL;
}

static bool vid_looks_mgmt(int vid)
{
	return (vid >= 1 && vid < 100) || (vid >= 3900 && vid <= 4094);
}

static void classify_candidates(struct cand *cands, int nc,
				bool has_mcast, int mcast_router_vid)
{
	bool have_pppoe_inet = false;
	bool have_inet = false;
	bool have_tr069 = false;
	bool have_iptv = false;
	bool have_voip = false;
	int inet_prio = -1;
	int silent_unclassified = 0;

	/* Pass 1: unambiguous protocol/option/OMCI signals */
	for (int i = 0; i < nc; i++) {
		struct cand *c = &cands[i];
		c->role[0] = '\0';
		if (c->got_pado) {
			snprintf(c->proto, sizeof(c->proto), "pppoe");
			if (ac_looks_iptv(c->ac_name) ||
			    (mcast_router_vid > 0 && c->vid == mcast_router_vid)) {
				snprintf(c->role, sizeof(c->role), "iptv");
				have_iptv = true;
			} else {
				snprintf(c->role, sizeof(c->role), "internet");
				have_pppoe_inet = true;
				have_inet = true;
				if (c->queue_prio >= 0)
					inet_prio = c->queue_prio;
			}
		} else if (c->got_dhcp) {
			snprintf(c->proto, sizeof(c->proto), "dhcp");
			if (mcast_router_vid > 0 && c->vid == mcast_router_vid) {
				snprintf(c->role, sizeof(c->role), "iptv");
				have_iptv = true;
			} else if (c->opt120[0]) {
				snprintf(c->role, sizeof(c->role), "voip");
				have_voip = true;
			} else if (c->opt43[0] || strcmp(c->omci_purpose, "management") == 0) {
				snprintf(c->role, sizeof(c->role), "tr069");
				have_tr069 = true;
			}
		} else {
			snprintf(c->proto, sizeof(c->proto), "none");
			if (c->is_mcast_src || (mcast_router_vid > 0 && c->vid == mcast_router_vid)) {
				snprintf(c->role, sizeof(c->role), "iptv");
				have_iptv = true;
			} else if (strcmp(c->omci_purpose, "management") == 0) {
				snprintf(c->role, sizeof(c->role), "tr069");
				have_tr069 = true;
			}
		}
	}

	/* Pass 2a: if TR-069 not yet found, pick best DHCP-only candidate
	 * (prefer typical mgmt VLAN range <100 or >=3900, then highest strict priority queue). */
	if (!have_tr069) {
		int best = -1;
		for (int i = 0; i < nc; i++) {
			struct cand *c = &cands[i];
			if (c->role[0] || !c->got_dhcp)
				continue;
			if (!have_pppoe_inet && !is_isp_private_ip(c->offer_ip))
				continue;
			if (vid_looks_mgmt(c->vid)) {
				best = i;
				break;
			}
			if (best < 0 ||
			    (c->queue_prio >= 0 && cands[best].queue_prio >= 0 &&
			     c->queue_prio < cands[best].queue_prio))
				best = i;
		}
		if (best >= 0) {
			snprintf(cands[best].role, sizeof(cands[best].role), "tr069");
			have_tr069 = true;
		}
	}

	/* Pass 2b: classify remaining DHCP-only candidates */
	for (int i = 0; i < nc; i++) {
		struct cand *c = &cands[i];
		if (c->role[0] || !c->got_dhcp)
			continue;
		if (!have_pppoe_inet && !is_isp_private_ip(c->offer_ip)) {
			snprintf(c->role, sizeof(c->role), "internet");
			snprintf(c->proto, sizeof(c->proto), "ipoe");
			have_inet = true;
			if (c->queue_prio >= 0)
				inet_prio = c->queue_prio;
		} else if (has_mcast && !have_iptv) {
			snprintf(c->role, sizeof(c->role), "iptv");
			have_iptv = true;
		} else if (!have_voip) {
			snprintf(c->role, sizeof(c->role), "voip");
			have_voip = true;
		} else {
			snprintf(c->role, sizeof(c->role), "unknown");
		}
	}

	/* Pass 3: classify silent (no PADO/DHCP) candidates using OMCI multicast/priority hints */
	for (int i = 0; i < nc; i++) {
		if (!cands[i].role[0])
			silent_unclassified++;
	}
	for (int i = 0; i < nc; i++) {
		struct cand *c = &cands[i];
		if (c->role[0])
			continue;
		if (has_mcast && !have_iptv && silent_unclassified == 1) {
			snprintf(c->role, sizeof(c->role), "iptv");
			have_iptv = true;
		} else if (!have_voip && have_inet && have_tr069 &&
			   (have_iptv || !has_mcast) && silent_unclassified == 1 &&
			   (inet_prio < 0 || c->queue_prio < 0 || c->queue_prio < inet_prio)) {
			/* Sole remaining high-priority unicast GEM VLAN after internet/tr069/iptv
			 * (VoIP DHCP often requires Option 60 so it stays silent to generic Discover) */
			snprintf(c->role, sizeof(c->role), "voip");
			have_voip = true;
		} else {
			snprintf(c->role, sizeof(c->role), "unknown");
		}
	}
}

static void write_json_report(FILE *f, const struct cand *cands, int nc,
			      bool has_mcast, int inet_vid, int mgmt_vid, int voip_vid)
{
	fprintf(f, "{\n");
	fprintf(f, "  \"ts\": %ld,\n", (long)time(NULL));
	fprintf(f, "  \"has_multicast\": %s,\n", has_mcast ? "true" : "false");
	fprintf(f, "  \"recommended\": {\"internet_vlan\": %d, \"mgmt_vlan\": %d, \"voip_vlan\": %d},\n",
		inet_vid, mgmt_vid, voip_vid);
	fprintf(f, "  \"vlans\": [\n");
	for (int i = 0; i < nc; i++) {
		const struct cand *c = &cands[i];
		fprintf(f, "    {\"gem\":%d,\"vid\":%d,\"role\":", c->gem, c->vid);
		json_esc(f, c->role);
		fprintf(f, ",\"proto\":"); json_esc(f, c->proto);
		fprintf(f, ",\"omci_purpose\":"); json_esc(f, c->omci_purpose);
		fprintf(f, ",\"pado\":%s,\"ac_name\":", c->got_pado ? "true" : "false");
		json_esc(f, c->ac_name);
		fprintf(f, ",\"dhcp\":%s,\"offer_ip\":", c->got_dhcp ? "true" : "false");
		json_esc(f, c->offer_ip);
		fprintf(f, ",\"router\":"); json_esc(f, c->router_ip);
		fprintf(f, ",\"dns\":"); json_esc(f, c->dns_ip);
		fprintf(f, ",\"opt43\":"); json_esc(f, c->opt43);
		fprintf(f, ",\"opt120\":"); json_esc(f, c->opt120);
		fprintf(f, "}%s\n", (i + 1 < nc) ? "," : "");
	}
	fprintf(f, "  ]\n}\n");
}

static void uci_get_str(const char *key, char *out, size_t sz)
{
	char cmd[192];
	out[0] = '\0';
	snprintf(cmd, sizeof(cmd), "uci -q get %s 2>/dev/null", key);
	FILE *p = popen(cmd, "r");
	if (!p)
		return;
	(void)fgets(out, (int)sz, p);
	pclose(p);
	char *nl = strchr(out, '\n');
	if (nl) *nl = '\0';
}

static bool get_if_ipv4(const char *ifname, char *out, size_t sz)
{
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return false;
	struct ifreq ifr = { 0 };
	snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", ifname);
	bool ok = false;
	if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
		struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
		if (sin->sin_addr.s_addr != 0 &&
		    inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)sz))
			ok = true;
	}
	close(fd);
	return ok;
}

static void detect_live_hints(struct cand *cands, int nc)
{
	char mv_s[16], ip[32] = "";
	int mgmt_vid = 0;

	uci_get_str("gpon.onu.mgmt_vlan", mv_s, sizeof(mv_s));
	mgmt_vid = atoi(mv_s);
	if (!get_if_ipv4("pon_mgmt", ip, sizeof(ip)))
		(void)get_if_ipv4("mgmt", ip, sizeof(ip));

	for (int i = 0; i < nc; i++) {
		struct cand *c = &cands[i];
		char mc_path[64];
		snprintf(mc_path, sizeof(mc_path), "/sys/class/net/gem4095.%d", c->vid);
		if (access(mc_path, F_OK) == 0)
			c->is_mcast_src = true;
		if (mgmt_vid >= 1 && mgmt_vid <= 4094 && c->vid == mgmt_vid) {
			snprintf(c->omci_purpose, sizeof(c->omci_purpose), "management");
			if (!c->got_dhcp && ip[0]) {
				c->got_dhcp = true;
				snprintf(c->offer_ip, sizeof(c->offer_ip), "%s", ip);
			}
		}
	}
}

static bool uci_is_empty(const char *key)
{
	char cmd[192], buf[64] = "";
	snprintf(cmd, sizeof(cmd), "uci -q get %s 2>/dev/null", key);
	FILE *p = popen(cmd, "r");
	if (!p)
		return true;
	(void)fgets(buf, sizeof(buf), p);
	pclose(p);
	char *nl = strchr(buf, '\n');
	if (nl) *nl = '\0';
	return buf[0] == '\0';
}

static void apply_vlans(int inet_vid, int mgmt_vid, int voip_vid,
			const char *mode, bool force)
{
	bool gpon_changed = false;
	bool voip_changed = false;
	char cmd[256];

	if (inet_vid >= 1 && inet_vid <= 4094) {
		if (force || (uci_is_empty("gpon.onu.uvlan") && uci_is_empty("gpon.onu.tvlan"))) {
			if (strcmp(mode, "tvlan") == 0) {
				(void)system("uci -q delete gpon.onu.uvlan 2>/dev/null");
				snprintf(cmd, sizeof(cmd), "uci set gpon.onu.tvlan='%d:%d'", inet_vid, inet_vid);
				(void)system(cmd);
			} else {
				(void)system("uci -q delete gpon.onu.tvlan 2>/dev/null");
				snprintf(cmd, sizeof(cmd), "uci set gpon.onu.uvlan='%d'", inet_vid);
				(void)system(cmd);
			}
			gpon_changed = true;
		}
	}
	if (mgmt_vid >= 1 && mgmt_vid <= 4094) {
		if (force || uci_is_empty("gpon.onu.mgmt_vlan")) {
			snprintf(cmd, sizeof(cmd), "uci set gpon.onu.mgmt_vlan='%d'", mgmt_vid);
			(void)system(cmd);
			gpon_changed = true;
		}
	}
	if (voip_vid >= 1 && voip_vid <= 4094) {
		if (force || uci_is_empty("pon_voip.main.voip_vlan")) {
			snprintf(cmd, sizeof(cmd), "uci set pon_voip.main.voip_vlan='%d' 2>/dev/null", voip_vid);
			if (system(cmd) == 0)
				voip_changed = true;
		}
	}

	if (gpon_changed) {
		(void)system("uci commit gpon");
		(void)system("/usr/sbin/config_onu reload >/dev/null 2>&1");
	}
	if (voip_changed) {
		(void)system("uci commit pon_voip");
		(void)system("/etc/init.d/pon-voip reload >/dev/null 2>&1");
	}
}

int main(int argc, char **argv)
{
	bool out_json = false;
	bool do_apply = false;
	bool force = false;
	const char *mode = "untag";
	int timeout_ms = 2000;
	struct cand cands[MAX_CANDS];
	int nc = 0;
	bool has_mcast = false;
	int mcast_router_vid = -1;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--json") == 0)
			out_json = true;
		else if (strcmp(argv[i], "--apply") == 0)
			do_apply = true;
		else if (strcmp(argv[i], "--force") == 0)
			force = true;
		else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc)
			mode = argv[++i];
		else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc)
			timeout_ms = atoi(argv[++i]);
		else {
			int g = 0, v = 0;
			if (sscanf(argv[i], "%d:%d", &g, &v) == 2)
				add_cand(cands, &nc, g, v, -1, "");
		}
	}

	if (nc == 0)
		load_omci_candidates(cands, &nc, &has_mcast, &mcast_router_vid);

	int active = 0;
	for (int i = 0; i < nc; i++) {
		struct cand *c = &cands[i];
		snprintf(c->ifname, sizeof(c->ifname), "gem%d", c->gem);
		c->ifindex = (int)if_nametoindex(c->ifname);
		if (c->ifindex <= 0) {
			snprintf(c->ifname, sizeof(c->ifname), "pon0");
			c->ifindex = (int)if_nametoindex(c->ifname);
		}
		if (c->ifindex <= 0)
			continue;
		c->fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
		if (c->fd < 0)
			continue;
		struct ifreq ifr = { 0 };
		snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", c->ifname);
		if (ioctl(c->fd, SIOCGIFHWADDR, &ifr) == 0)
			memcpy(c->mac, ifr.ifr_hwaddr.sa_data, 6);
		else
			c->mac[0] = 0x02;
		/* Locally-administered probe MAC to avoid colliding with router/mgmt */
		c->mac[0] |= 0x02;
		c->mac[5] ^= (uint8_t)(0x55 + i);

		struct sockaddr_ll sll = { 0 };
		sll.sll_family = AF_PACKET;
		sll.sll_ifindex = c->ifindex;
		sll.sll_protocol = htons(ETH_P_ALL);
		if (bind(c->fd, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
			close(c->fd);
			c->fd = -1;
			continue;
		}
		c->xid = (uint32_t)time(NULL) ^ (uint32_t)(0x50524f00 + i * 17);
		send_padi(c);
		send_dhcp_discover(c, NULL);
		active++;
	}

	detect_live_hints(cands, nc);

	if (active > 0) {
		struct timespec ts0, ts1;
		clock_gettime(CLOCK_MONOTONIC, &ts0);
		struct pollfd pfds[MAX_CANDS];
		uint8_t buf[2048];
		while (1) {
			clock_gettime(CLOCK_MONOTONIC, &ts1);
			int elapsed = (int)((ts1.tv_sec - ts0.tv_sec) * 1000 +
					    (ts1.tv_nsec - ts0.tv_nsec) / 1000000);
			if (elapsed >= timeout_ms)
				break;
			int nfds = 0;
			int map[MAX_CANDS];
			for (int i = 0; i < nc; i++) {
				if (cands[i].fd >= 0) {
					pfds[nfds].fd = cands[i].fd;
					pfds[nfds].events = POLLIN;
					map[nfds++] = i;
				}
			}
			int r = poll(pfds, (nfds_t)nfds, timeout_ms - elapsed);
			if (r <= 0)
				continue;
			for (int k = 0; k < nfds; k++) {
				if (pfds[k].revents & POLLIN) {
					struct cand *c = &cands[map[k]];
					ssize_t n = recv(c->fd, buf, sizeof(buf), 0);
					if (n > 0)
						parse_frame(c, buf, (int)n);
				}
			}
		}

		/* Round 2: Option 60 DHCP fallback for silent VLANs (ISP TR-069 / VoIP often require Option 60) */
		char opt60[64] = "";
		uci_get_str("pon_voip.main.dhcp_opt60", opt60, sizeof(opt60));
		if (!opt60[0])
			snprintf(opt60, sizeof(opt60), "CTC");
		int opt60_sent = 0;
		for (int i = 0; i < nc; i++) {
			struct cand *c = &cands[i];
			if (c->fd >= 0 && !c->got_pado && !c->got_dhcp && !c->is_mcast_src) {
				c->xid ^= 0x00600060u;
				send_dhcp_discover(c, opt60);
				opt60_sent++;
			}
		}
		if (opt60_sent > 0) {
			int r2_ms = 1500;
			clock_gettime(CLOCK_MONOTONIC, &ts0);
			while (1) {
				clock_gettime(CLOCK_MONOTONIC, &ts1);
				int elapsed = (int)((ts1.tv_sec - ts0.tv_sec) * 1000 +
						    (ts1.tv_nsec - ts0.tv_nsec) / 1000000);
				if (elapsed >= r2_ms)
					break;
				int nfds = 0;
				int map[MAX_CANDS];
				for (int i = 0; i < nc; i++) {
					if (cands[i].fd >= 0 && !cands[i].got_pado &&
					    !cands[i].got_dhcp && !cands[i].is_mcast_src) {
						pfds[nfds].fd = cands[i].fd;
						pfds[nfds].events = POLLIN;
						map[nfds++] = i;
					}
				}
				if (nfds == 0)
					break;
				int r = poll(pfds, (nfds_t)nfds, r2_ms - elapsed);
				if (r <= 0)
					continue;
				for (int k = 0; k < nfds; k++) {
					if (pfds[k].revents & POLLIN) {
						struct cand *c = &cands[map[k]];
						ssize_t n = recv(c->fd, buf, sizeof(buf), 0);
						if (n > 0)
							parse_frame(c, buf, (int)n);
					}
				}
			}
		}
	}

	for (int i = 0; i < nc; i++) {
		if (cands[i].fd >= 0) {
			close(cands[i].fd);
			cands[i].fd = -1;
		}
	}

	classify_candidates(cands, nc, has_mcast, mcast_router_vid);

	int inet_vid = -1, mgmt_vid = -1, voip_vid = -1;
	/* Prefer PPPoE over IPoE when choosing recommended internet VLAN */
	for (int i = 0; i < nc; i++) {
		if (inet_vid < 0 && strcmp(cands[i].role, "internet") == 0 &&
		    strcmp(cands[i].proto, "pppoe") == 0)
			inet_vid = cands[i].vid;
	}
	for (int i = 0; i < nc; i++) {
		if (inet_vid < 0 && strcmp(cands[i].role, "internet") == 0)
			inet_vid = cands[i].vid;
		if (mgmt_vid < 0 && strcmp(cands[i].role, "tr069") == 0)
			mgmt_vid = cands[i].vid;
		if (voip_vid < 0 && strcmp(cands[i].role, "voip") == 0)
			voip_vid = cands[i].vid;
	}

	openlog("vlan-probe", LOG_PID, LOG_DAEMON);
	for (int i = 0; i < nc; i++) {
		struct cand *c = &cands[i];
		syslog(LOG_INFO,
		       "gem=%d vid=%d role=%s proto=%s omci=%s pado=%d(%s) dhcp=%d(ip=%s gw=%s dns=%s opt43=%s opt120=%s)",
		       c->gem, c->vid, c->role, c->proto,
		       c->omci_purpose[0] ? c->omci_purpose : "-",
		       c->got_pado ? 1 : 0, c->ac_name,
		       c->got_dhcp ? 1 : 0, c->offer_ip, c->router_ip,
		       c->dns_ip, c->opt43, c->opt120);
	}
	syslog(LOG_INFO, "recommended: internet=%d tr069=%d voip=%d multicast=%s apply=%d",
	       inet_vid, mgmt_vid, voip_vid, has_mcast ? "yes" : "no", do_apply ? 1 : 0);
	closelog();

	mkdir("/var/run/omci-ng", 0755);
	FILE *jf = fopen(PROBE_OUT_JS ".tmp", "w");
	if (jf) {
		write_json_report(jf, cands, nc, has_mcast, inet_vid, mgmt_vid, voip_vid);
		fclose(jf);
		rename(PROBE_OUT_JS ".tmp", PROBE_OUT_JS);
	}

	if (do_apply)
		apply_vlans(inet_vid, mgmt_vid, voip_vid, mode, force);

	if (out_json) {
		write_json_report(stdout, cands, nc, has_mcast, inet_vid, mgmt_vid, voip_vid);
	} else {
		for (int i = 0; i < nc; i++) {
			struct cand *c = &cands[i];
			printf("GEM %-5d VID %-4d role=%-8s proto=%-5s pado=%d(%s) dhcp=%d(ip=%s dns=%s sip=%s)\n",
			       c->gem, c->vid, c->role, c->proto,
			       c->got_pado ? 1 : 0, c->ac_name,
			       c->got_dhcp ? 1 : 0, c->offer_ip, c->dns_ip, c->opt120);
		}
		printf("Recommended: internet=%d mgmt=%d voip=%d multicast=%s\n",
		       inet_vid, mgmt_vid, voip_vid, has_mcast ? "yes" : "no");
	}
	return 0;
}
