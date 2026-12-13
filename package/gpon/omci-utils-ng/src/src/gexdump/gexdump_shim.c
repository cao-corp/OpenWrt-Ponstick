/* SPDX-License-Identifier: GPL-2.0-only */
/* gexdump_shim.c - TEST ONLY (never shipped): the fake device + fake network injected into the VENDOR `gexdump`
 * ELF for omci-utils-ng/tools/vendor_exec_diff's gexdump controls.
 *
 * WHY A TOOL-SPECIFIC SHIM (not the harness's shared fakedev.c): gexdump's hazard path (the GPE exception
 * profile/queue write+restore) runs ONLY after it opens an AF_PACKET socket on the `dbg` interface, brings it
 * up and binds it (vendor main 0x400dee socket -> 0x400f46 ex_cfg_set). Under qemu-user in `unshare -r` there is
 * no `dbg` iface and AF_PACKET needs CAP_NET_RAW over the host netns, so the real vendor exits at "socket open
 * failed!" long before any ioctl write. The shared fakedev.c fakes only open/close/ioctl, so it can never reach
 * the capture/write/restore. This shim is fakedev.c's GPON typed arm (byte-identical record + /fix answers) PLUS
 * fakes of socket/bind/select/recvfrom/sendto/the SIOC ioctls/system/gettimeofday/time/localtime, so the FULL
 * vendor path runs under qemu and is drive-record-compare-able against OUR applet (gexdump_sim.c, the --wrap
 * side, reads the SAME /fix files and hardcodes the SAME clock constants, so both sides agree).
 *
 * Injected exactly like fakedev.c: the vendor copy's DT_NEEDED `libgcc_s.so.1` is renamed to `libvxdf0.so.1`
 * (cases/gexdump.py overwrites <root>/lib/libvxdf0.so.1 with THIS shim after Tree()+put_vendor(inject=True)),
 * so this shim's exported libc-name overrides (socket/select/.../ioctl) precede libc. Freestanding (raw o32
 * syscalls, as fakedev.c/clishim.c); it NEEDs the real libgcc_s stub so libgcc stays loaded. Every symbol the
 * vendor uses that this shim does NOT export (printf, snprintf, sprintf, fopen, fprintf, getopt_long, strtoul,
 * signal,...) resolves to libc unchanged.
 *
 * RECORD (axis 1 "primary", /out/ioctl.log) is byte-identical to fakedev.c's typed arm and to gexdump_sim.c:
 * "<seq> onu req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n" (per-byte %x, no zero-pad, <=512 bytes)
 * Only GPON ioctls (fd opened for /dev/onu0) are recorded; the faked network/clock calls are not (their effects
 * are compared via stdout + the stub log). Config files (all inside the chroot): FIX=/fix, OUT=/out.
 * /fix/ior/<reqhex>.bin typed GPON reply bytes (capability, ani/lan/profile/queue get)
 * /fix/force/<reqhex> optional decimal x.error to force an error path
 * /fix/pkt.bin the canned exception packet recvfrom() returns
 * /fix/select "1" = select() returns ready (a packet waits), "0" = select() returns timeout
 */ /*@ TASKS #589, W761 §4/§11.2, W790 §2 */
typedef unsigned int u32;
typedef long sl;

static sl sc3(sl n, sl a, sl b, sl c)
{
	register sl v0 __asm__("$2") = n;
	register sl a0 __asm__("$4") = a;
	register sl a1 __asm__("$5") = b;
	register sl a2 __asm__("$6") = c;
	register sl a3 __asm__("$7");
	__asm__ volatile("syscall" : "+r"(v0), "=r"(a3) : "r"(a0), "r"(a1), "r"(a2)
			 : "$1", "$3", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "hi", "lo", "memory");
	return a3 ? -v0 : v0;
}
#define NR_read 4003
#define NR_write 4004
#define NR_open 4005
#define NR_close 4006
#define NR_ioctl 4054
#define O_WRONLY 1
#define O_RDONLY 0
#define O_APPEND 0x8
#define O_CREAT 0x100

#define CLI_ONU 0x200001ffUL
#define CLI_OPTIC 0x2000c864UL
#define IOC_DIR(r) (((r) >> 29) & 7)
#define IOC_SIZE(r) (((r) >> 16) & 0x1fff)

/* SIOC ioctls (same numbers on MIPS) */
#define SIOCGIFFLAGS 0x8913UL
#define SIOCSIFFLAGS 0x8914UL
#define SIOCGIFINDEX 0x8933UL

/* struct ifreq: char ifr_name[16]; union { short ifr_flags; int ifr_ifindex; ... } at offset 16. */
#define IFF_UP 1
#define IFF_RUNNING 0x40

/*@ The pinned clock (MUST match gexdump_sim.c GX_FAKE_*): 2022-03-21 15:23:21 UTC and a tm for localtime. */
#define GX_FAKE_SEC 1647876201L

static int gfd[64];     /* fd -> 1 onu, 2 optic, 3 the AF_PACKET socket, 0 not tracked */
static u32 g_seq;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void app(char *d, int *n, int cap, const char *s) { while (*s && *n < cap - 1) d[(*n)++] = *s++; d[*n] = 0; }
static void apph(char *d, int *n, int cap, u32 v)
{
	char t[9]; int k = 0;
	do { int q = v & 0xf; t[k++] = q < 10 ? '0' + q : 'a' + q - 10; } while (v >>= 4);
	while (k && *n < cap - 1) d[(*n)++] = t[--k];
	d[*n] = 0;
}
static void appu(char *d, int *n, int cap, u32 v)
{
	char t[12]; int k = 0;
	do t[k++] = '0' + v % 10; while (v /= 10);
	while (k && *n < cap - 1) d[(*n)++] = t[--k];
	d[*n] = 0;
}
static sl rd(const char *p, char *b, int cap)
{
	sl fd = sc3(NR_open, (sl)p, O_RDONLY, 0), n;
	if (fd < 0) return -1;
	n = sc3(NR_read, fd, (sl)b, cap);
	sc3(NR_close, fd, 0, 0);
	return n;
}
static void writeall(const char *path, const char *b, int n)
{
	sl fd = sc3(NR_open, (sl)path, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd >= 0) { sc3(NR_write, fd, (sl)b, n); sc3(NR_close, fd, 0, 0); }
}

__attribute__((visibility("default"))) int open(const char *path, int flags, int mode);
int open(const char *path, int flags, int mode)
{
	int fd = (int)sc3(NR_open, (sl)path, flags, mode);
	if (fd >= 0 && fd < 64) {
		int d = 0;
		if (path[0] == '/' && path[1] == 'd' && path[2] == 'e' && path[3] == 'v' && path[4] == '/') {
			const char *p = path + 5;
			if (p[0] == 'o' && p[1] == 'n' && p[2] == 'u' && p[3] == '0' && !p[4]) d = 1;
			else if (p[0] == 'o' && p[1] == 'p' && p[2] == 't' && p[3] == 'i' && p[4] == 'c' && p[5] == '0' && !p[6]) d = 2;
		}
		gfd[fd] = d;
	}
	return fd;
}

__attribute__((visibility("default"))) int close(int fd);
int close(int fd)
{
	if (fd >= 0 && fd < 64) gfd[fd] = 0;
	return (int)sc3(NR_close, fd, 0, 0);
}

/* AF_PACKET socket: do not call the real socket() (EPERM under qemu/unshare). Open /dev/null for a real fd
 * number we can later close(), and mark it as the capture socket (gfd[fd]=3). */
__attribute__((visibility("default"))) int socket(int domain, int type, int proto);
int socket(int domain, int type, int proto)
{
	(void)type; (void)proto;
	if (domain == 17) {    /* AF_PACKET */
		int fd = (int)sc3(NR_open, (sl)"/dev/null", O_RDONLY, 0);
		if (fd >= 0 && fd < 64) gfd[fd] = 3;
		return fd;
	}
	return (int)sc3(4183, domain, type, proto);   /* NR_socket */
}

__attribute__((visibility("default"))) int bind(int fd, void *addr, u32 len);
int bind(int fd, void *addr, u32 len)
{
	if (fd >= 0 && fd < 64 && gfd[fd] == 3) return 0;
	return (int)sc3(4169, fd, (sl)addr, len);      /* NR_bind */
}

/* select(nfds, rfds, wfds, efds, tv): /fix/select "1" -> ready(1), else timeout(0). We do not touch the fd_sets
 * (the vendor re-FD_SETs each loop; on ready it calls recvfrom unconditionally). */
__attribute__((visibility("default"))) int select(int n, void *r, void *w, void *e, void *tv);
int select(int n, void *r, void *w, void *e, void *tv)
{
	(void)n; (void)r; (void)w; (void)e; (void)tv;
	char b[8]; sl k = rd("/fix/select", b, sizeof b - 1);
	if (k > 0 && b[0] == '1') return 1;
	return 0;
}

__attribute__((visibility("default"))) sl recvfrom(int fd, void *buf, u32 len, int flags, void *sa, void *sl_);
sl recvfrom(int fd, void *buf, u32 len, int flags, void *sa, void *sl_)
{
	(void)flags; (void)sa; (void)sl_;
	if (fd >= 0 && fd < 64 && gfd[fd] == 3) {
		char tmp[2048]; sl k = rd("/fix/pkt.bin", tmp, sizeof tmp);
		if (k < 0) k = 0;
		if ((u32)k > len) k = len;
		char *d = buf; for (sl i = 0; i < k; i++) d[i] = tmp[i];
		return k;
	}
	return sc3(4176, fd, (sl)buf, len);            /* NR_recvfrom (partial) - not used for non-socket */
}

__attribute__((visibility("default"))) sl sendto(int fd, const void *buf, u32 len, int flags, void *sa, u32 sll);
sl sendto(int fd, const void *buf, u32 len, int flags, void *sa, u32 sll)
{
	(void)buf; (void)flags; (void)sa; (void)sll;
	if (fd >= 0 && fd < 64 && gfd[fd] == 3) return (sl)len;   /* passthrough success */
	return sc3(4180, fd, (sl)buf, len);
}

__attribute__((visibility("default"))) int ioctl(int fd, unsigned long req, void *arg);
int ioctl(int fd, unsigned long req, void *arg)
{
	int dev = (fd >= 0 && fd < 64) ? gfd[fd] : 0;
	if (dev == 3) {        /* the capture socket: fake the SIOC ioctls on the ifreq at *arg */
		char *ifr = arg;
		if (req == SIOCGIFFLAGS) { ifr[16] = 0; ifr[17] = (char)(IFF_UP | IFF_RUNNING); return 0; }
		if (req == SIOCSIFFLAGS) return 0;
		if (req == SIOCGIFINDEX) { ifr[16] = 1; ifr[17] = ifr[18] = ifr[19] = 0; return 0; }
		return 0;
	}
	if (!dev)
		return (int)sc3(NR_ioctl, fd, (sl)req, (sl)arg);     /* not tracked: terminal ioctls etc. */

	/* --- GPON typed arm (byte-identical to fakedev.c; gexdump uses no CLI ioctl) --- */
	u32 *x = arg;
	char *p = (char *)(x ? x[2] : 0);
	u32 xlen = x ? x[1] : 0;
	const char *dname = dev == 1 ? "onu" : "optic";
	u32 seq = g_seq++;
	char rec[1200]; int rn = 0;
	(void)xlen;

	u32 size = IOC_SIZE(req);
	int is_write = (IOC_DIR(req) & 4) != 0;
	appu(rec, &rn, sizeof rec, seq); app(rec, &rn, sizeof rec, " "); app(rec, &rn, sizeof rec, dname);
	app(rec, &rn, sizeof rec, " req=0x"); apph(rec, &rn, sizeof rec, (u32)req);
	app(rec, &rn, sizeof rec, " size="); appu(rec, &rn, sizeof rec, size);
	app(rec, &rn, sizeof rec, " len="); appu(rec, &rn, sizeof rec, x ? x[1] : 0);
	if (is_write && p) {
		/* _IOW (dir==4): the whole payload is a real input -> record all of it. _IOWR GET (dir==6): only the
		 * first word is a true input (the index); the rest are OUTPUT fields the driver overwrites and the
		 * vendor leaves uninitialised -> record only the 4-byte index, so the axis compares what is actually
		 * sent, not vendor stack leftovers. (Both sides apply the same rule, so byte-identity still holds.) */
		app(rec, &rn, sizeof rec, " in=");
		u32 lim = (IOC_DIR(req) == 6) ? 4 : size;
		u32 l2 = x ? x[1] : 0; if (l2 && l2 < lim) lim = l2; if (lim > 512) lim = 512;
		for (u32 i = 0; i < lim; i++) {       /* zero-padded per byte, so the stream reads unambiguously */
			unsigned b = (unsigned char)p[i];
			if (rn < (int)sizeof rec - 1) rec[rn++] = "0123456789abcdef"[b >> 4];
			if (rn < (int)sizeof rec - 1) rec[rn++] = "0123456789abcdef"[b & 0xf];
			rec[rn] = 0;
		}
	}
	app(rec, &rn, sizeof rec, "\n");
	writeall("/out/ioctl.log", rec, rn);

	if (p && size) {
		char path[160]; int pn = 0;
		app(path, &pn, sizeof path, "/fix/ior/"); apph(path, &pn, sizeof path, (u32)req);
		app(path, &pn, sizeof path, ".bin");
		char buf[4096];
		sl r = rd(path, buf, sizeof buf);
		for (u32 i = 0; i < size; i++) p[i] = (i < (u32)(r > 0 ? r : 0)) ? buf[i] : 0;
	}
	{
		char path[160]; int pn = 0; char fb[32];
		app(path, &pn, sizeof path, "/fix/force/"); apph(path, &pn, sizeof path, (u32)req);
		sl r = rd(path, fb, sizeof fb - 1);
		if (r > 0) {
			fb[r] = 0; int i = 0, neg = 0; long e = 0;
			if (fb[0] == '-') { neg = 1; i = 1; }
			while (fb[i] >= '0' && fb[i] <= '9') e = e * 10 + (fb[i++] - '0');
			x[0] = (u32)(neg ? -e : e);
			return 0;
		}
	}
	x[0] = 0;
	return 0;
}

/* system("ifconfig dbg up"): record and succeed (never run the real command). */
__attribute__((visibility("default"))) int system(const char *cmd);
int system(const char *cmd)
{
	char rec[600]; int n = 0;
	app(rec, &n, sizeof rec, "[system][");
	if (cmd) app(rec, &n, sizeof rec, cmd);
	app(rec, &n, sizeof rec, "]\n");
	writeall("/out/stublog", rec, n);
	return 0;
}

/* pinned clock so -t timestamps and timeout math are deterministic (MUST match gexdump_sim.c). */
__attribute__((visibility("default"))) sl time(sl *t);
sl time(sl *t) { if (t) *t = GX_FAKE_SEC; return GX_FAKE_SEC; }

__attribute__((visibility("default"))) int gettimeofday(void *tv, void *tz);
int gettimeofday(void *tv, void *tz)
{
	(void)tz;
	if (tv) { u32 *p = tv; p[0] = (u32)GX_FAKE_SEC; p[1] = 0; }
	return 0;
}

/*@ struct tm offsets (musl/uClibc): sec@0 min@4 hour@8 mday@12 mon@16 year@20 wday@24 yday@28 isdst@32.
 * GX_FAKE_SEC = 2022-03-21 15:23:21 UTC -> fields below (MUST match gexdump_sim.c). */
static int g_tm[9] = { 21, 23, 15, 21, 2, 122, 1, 79, 0 };
__attribute__((visibility("default"))) void *localtime(const sl *t);
void *localtime(const sl *t) { (void)t; return g_tm; }
