/* SPDX-License-Identifier: GPL-2.0-only */
/*@ clishim.c — TEST ONLY. libw476f.so.1: the fake GPON CLI device for stock2's REAL /opt/lantiq/bin/onu and optic
 * inside the W467 sandbox (built and injected by sbx/setup.sh; never shipped).
 *
 * stock2's uClibc ld.so has no LD_PRELOAD (W472, measured), so the sandbox COPY of each tool gets its NEEDED
 * "libgcc_s.so.1" renamed to the same-length "libw476f.so.1" (the only bytes changed; setup.sh checks with cmp), and
 * this library NEEDs libgcc_s.so.1 itself. Its ioctl() then precedes libc's in the symbol search order.
 * It answers ONLY the two CLI ioctls (onu 0x200001ff, optic 0x2000c864), exactly as the driver's CLI arm does:
 * the reply text comes from /cfg/w476/cli/<dev>.<verb>.txt (the SAME files mon_sim.c reads for our binary) and is
 * copied over p_data with length = size + 1, error = 0. A missing file answers "errorcode=-1 ".
 * `bosa_tx_enable` flips tx_enable=0 -> 1 in optic.bosa_tx_status_get.txt unless /cfg/w476/tx_hold exists (same rule
 * as mon_sim.c). Each call is logged to /cfg/stub.log in stub.sh's format: "<epoch> <dev> [arg] [arg] ...".
 * Freestanding: raw o32 syscalls only. Every path is inside the chroot.
 */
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
#define NR_access 4033
#define NR_rename 4038
#define NR_time 4013
#define NR_ioctl 4054
#define O_WRONLY 1
#define O_APPEND 0x8
#define O_CREAT 0x100
#define O_TRUNC 0x200

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void app(char *d, int *n, int cap, const char *s) { while (*s && *n < cap - 1) d[(*n)++] = *s++; d[*n] = 0; }
static void appu(char *d, int *n, int cap, unsigned v) { char t[12]; int k = 0; do t[k++] = '0' + v % 10; while (v /= 10); while (k && *n < cap - 1) d[(*n)++] = t[--k]; d[*n] = 0; }

static sl rd(const char *p, char *b, int cap)
{
	sl fd = sc3(NR_open, (sl)p, 0, 0), n;
	if (fd < 0) return -1;
	n = sc3(NR_read, fd, (sl)b, cap - 1);
	sc3(NR_close, fd, 0, 0);
	if (n < 0) return -1;
	b[n] = 0;
	return n;
}

static void stublog(const char *dev, const char *cmd)
{
	char b[512];
	int n = 0;
	appu(b, &n, sizeof b, (unsigned)sc3(NR_time, 0, 0, 0));
	app(b, &n, sizeof b, " ");
	app(b, &n, sizeof b, dev);
	for (const char *p = cmd; *p;) {
		while (*p == ' ') p++;
		if (!*p) break;
		app(b, &n, sizeof b, " [");
		while (*p && *p != ' ' && n < (int)sizeof b - 3) b[n++] = *p++;
		b[n] = 0;
		app(b, &n, sizeof b, "]");
	}
	app(b, &n, sizeof b, "\n");
	sl fd = sc3(NR_open, (sl)"/cfg/stub.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd >= 0) { sc3(NR_write, fd, (sl)b, n); sc3(NR_close, fd, 0, 0); }
}

static void tx_effect(void)
{
	static const char P[] = "/cfg/w476/cli/optic.bosa_tx_status_get.txt", T[] = "/cfg/w476/cli/.shim_tx.tmp";
	char b[1024];
	if (sc3(NR_access, (sl)"/cfg/w476/tx_hold", 0, 0) == 0) return;
	sl n = rd(P, b, sizeof b);
	if (n <= 0) return;
	for (int i = 0; i + 11 <= n; i++) {
		const char *k = "tx_enable=";
		int j = 0;
		while (j < 10 && b[i + j] == k[j]) j++;
		if (j == 10 && (i == 0 || b[i - 1] == ' ')) {
			if (b[i + 10] != '0') return;
			b[i + 10] = '1';
			sl fd = sc3(NR_open, (sl)T, O_WRONLY | O_CREAT | O_TRUNC, 0644);
			if (fd < 0) return;
			sc3(NR_write, fd, (sl)b, n);
			sc3(NR_close, fd, 0, 0);
			sc3(NR_rename, (sl)T, (sl)P, 0);
			return;
		}
	}
}

int ioctl(int fd, unsigned long req, void *arg);
int ioctl(int fd, unsigned long req, void *arg)
{
	if (req != 0x200001ffUL && req != 0x2000c864UL) return (int)sc3(NR_ioctl, fd, (sl)req, (sl)arg);
	u32 *x = arg;
	char *p = (char *)x[2];
	const char *dev = req == 0x200001ffUL ? "onu" : "optic";
	char path[160], verb[64], out[4096];
	int n = 0, v = 0;
	while (p[v] && p[v] != ' ' && v < (int)sizeof verb - 1) { verb[v] = p[v]; v++; }
	verb[v] = 0;
	stublog(dev, p);
	app(path, &n, sizeof path, "/cfg/w476/cli/");
	app(path, &n, sizeof path, dev);
	app(path, &n, sizeof path, ".");
	app(path, &n, sizeof path, verb);
	app(path, &n, sizeof path, ".txt");
	sl r = rd(path, out, sizeof out);
	if (r < 0) { const char *e = "errorcode=-1 \n"; r = slen(e); for (int i = 0; i <= r; i++) out[i] = e[i]; }
	if (req == 0x2000c864UL && verb[0] && slen(verb) == 14) {
		const char *k = "bosa_tx_enable";
		int j = 0;
		while (j < 14 && verb[j] == k[j]) j++;
		if (j == 14) tx_effect();
	}
	for (int i = 0; i <= r; i++) p[i] = out[i];
	x[1] = (u32)r + 1;
	x[0] = 0;
	return 0;
}
