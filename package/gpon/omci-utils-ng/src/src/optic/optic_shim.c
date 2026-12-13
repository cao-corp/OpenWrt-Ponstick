/* SPDX-License-Identifier: GPL-2.0-only */
/*@ optic_shim.c — TEST ONLY (never shipped): the fake /dev/optic0 injected into the VENDOR `optic` ELF for
 * omci-utils-ng/tools/vendor_exec_diff's config_apply / config_save controls (TASKS #589, W630/W792, W792b table pass).
 *
 * WHY A TOOL-SPECIFIC SHIM (not the harness's shared fakedev.c): config_apply's per-Kelvin table step issues FOUR
 * goi_table_set ioctls (req 0x800ac905) and config_save a bulk goi_table_get (0xc00bc906) + a goi_table_set. Their
 * 10/11-byte payload carries an OUT-OF-BAND HEAP POINTER {u32 type; u16 count; u32 ptr} / {u32 type; u8 flag; u16
 * count; u32 ptr} to `count` rows in the process heap — fakedev.c records only the 10/11 bytes, so the per-binary
 * pointer makes the table itself invisible and incomparable in-band. This shim is fakedev.c's CLI arm + typed arm
 * (byte-identical /out/ioctl.log records for the nine scalar SETs) PLUS, for the two table ioctls, it DEREFERENCES
 * `ptr` and (set) dumps `count`*rowsize raw row bytes to /out/tableset.log, or (get) FILLS the buffer with a fixture
 * so config_save's completion has data. OUR side (optic_sim.c, the --wrap applet) does the IDENTICAL deref+dump, so
 * the exec-diff compares the TABLE CONTENT byte for byte across the Tref/temp matrix (cases/optic.py, gexdump_shim
 * pattern). The shim runs in the vendor's OWN process, so dereferencing its heap pointer is valid (as gexdump_shim
 * dereferences the vendor's ifreq/pkt buffers).
 *
 * Injected exactly like fakedev.c / gexdump_shim.c: the vendor copy's DT_NEEDED `libgcc_s.so.1` is renamed to
 * `libvxdf0.so.1` (cases/optic.py overwrites <root>/lib/libvxdf0.so.1 with THIS shim after Tree()+put_vendor
 * (inject=True)), so its exported open/close/ioctl precede libc. Freestanding (raw o32 syscalls, as fakedev.c).
 *
 * RECORD, byte-identical to fakedev.c / optic_sim.c EXCEPT the two table ioctls:
 *   /out/ioctl.log  CLI arm:  "<seq> optic cli verb=<verb> text=[<p_data>]\n"
 *                   typed arm:"<seq> optic req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n"  (per-byte %x, no zero-pad)
 *                   the two table ioctls: "<seq> optic req=0x<hex> size=<n> len=<x.length> tbl=<type>/<count>\n"
 *                             (NO per-binary ptr -> deterministic across binaries)
 *   /out/tableset.log  goi_table_set:  "S <type> <count> <2-char-per-byte hex of count*rowsize bytes at ptr>\n"
 *                      goi_table_get:  "G <type> <flag> <count>\n"   (the buffer is FILLED from /fix/tblget/<type>.bin)
 * rowsize = 16 for type 3 (laser_ref: {u16 T; u16 ith; u16 se; u16 pad; u32 age; u8 q; u8[3] pad}), else 6
 * ({u16 T; u16; u16}). Config files (all inside the chroot): FIX=/fix, OUT=/out, /fix/mode = "fixed".
 */
typedef unsigned int u32;
typedef unsigned short u16;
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

#define CLI_OPTIC 0x2000c864UL
#define TABLE_SET 0x800ac905UL
#define TABLE_GET 0xc00bc906UL
#define IOC_DIR(r) (((r) >> 29) & 7)
#define IOC_SIZE(r) (((r) >> 16) & 0x1fff)

static int gfd[64];     /* fd -> 1 onu, 2 optic, 0 not GPON */
static u32 g_seq;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void app(char *d, int *n, int cap, const char *s) { while (*s && *n < cap - 1) d[(*n)++] = *s++; d[*n] = 0; }
static void apph(char *d, int *n, int cap, u32 v)       /* no zero-pad (fakedev's apph) */
{
	char t[9]; int k = 0;
	do { int q = v & 0xf; t[k++] = q < 10 ? '0' + q : 'a' + q - 10; } while (v >>= 4);
	while (k && *n < cap - 1) d[(*n)++] = t[--k];
	d[*n] = 0;
}
static void appb(char *d, int *n, int cap, unsigned b) /* zero-padded 2-char byte */
{
	if (*n < cap - 1) d[(*n)++] = "0123456789abcdef"[(b >> 4) & 0xf];
	if (*n < cap - 1) d[(*n)++] = "0123456789abcdef"[b & 0xf];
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

/* big-endian reads from the 10/11-byte table payload (built by sw/sh in native MIPS big-endian order) */
static u32 be32(const unsigned char *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 be16(const unsigned char *p) { return (u16)((u32)p[0] << 8 | p[1]); }
static int rowsize_of(u32 type) { return type == 3 ? 16 : 6; }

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

__attribute__((visibility("default"))) int ioctl(int fd, unsigned long req, void *arg);
int ioctl(int fd, unsigned long req, void *arg)
{
	int dev = (fd >= 0 && fd < 64) ? gfd[fd] : 0;
	if (!dev)
		return (int)sc3(NR_ioctl, fd, (sl)req, (sl)arg);     /* terminal/socket ioctls */

	u32 *x = arg;
	unsigned char *p = (unsigned char *)(x ? x[2] : 0);
	u32 xlen = x ? x[1] : 0;
	const char *dname = dev == 1 ? "onu" : "optic";
	u32 seq = g_seq++;
	char rec[1200]; int rn = 0;

	if (req == CLI_OPTIC) {
		char verb[64]; int v = 0;
		while (p && p[v] && p[v] != ' ' && v < (int)sizeof verb - 1) { verb[v] = p[v]; v++; }
		verb[v] = 0;
		appu(rec, &rn, sizeof rec, seq); app(rec, &rn, sizeof rec, " "); app(rec, &rn, sizeof rec, dname);
		app(rec, &rn, sizeof rec, " cli verb="); app(rec, &rn, sizeof rec, verb);
		app(rec, &rn, sizeof rec, " text=["); if (p) app(rec, &rn, sizeof rec, (char *)p); app(rec, &rn, sizeof rec, "]\n");
		writeall("/out/ioctl.log", rec, rn);
		char path[160], out[4096]; int pn = 0;
		app(path, &pn, sizeof path, "/fix/cli/"); app(path, &pn, sizeof path, dname);
		app(path, &pn, sizeof path, "."); app(path, &pn, sizeof path, verb); app(path, &pn, sizeof path, ".txt");
		sl r = rd(path, out, sizeof out - 1);
		if (r < 0) { const char *e = "errorcode=-1 "; r = slen(e); for (int i = 0; i <= (int)r; i++) out[i] = e[i]; }
		else out[r] = 0;
		if (p) for (int i = 0; i <= (int)r; i++) p[i] = out[i];
		x[1] = (u32)r + 1;
		x[0] = 0;
		return 0;
	}

	/* --- the two out-of-band table ioctls --- */
	if (req == TABLE_SET && p) {
		u32 type = be32(p + 0), count = be16(p + 4), ptr = (u32)p[6] << 24 | (u32)p[7] << 16 | (u32)p[8] << 8 | p[9];
		int rs = rowsize_of(type);
		appu(rec, &rn, sizeof rec, seq); app(rec, &rn, sizeof rec, " optic req=0x"); apph(rec, &rn, sizeof rec, (u32)req);
		app(rec, &rn, sizeof rec, " size="); appu(rec, &rn, sizeof rec, IOC_SIZE(req));
		app(rec, &rn, sizeof rec, " len="); appu(rec, &rn, sizeof rec, xlen);
		app(rec, &rn, sizeof rec, " tbl="); appu(rec, &rn, sizeof rec, type); app(rec, &rn, sizeof rec, "/");
		appu(rec, &rn, sizeof rec, count); app(rec, &rn, sizeof rec, "\n");
		writeall("/out/ioctl.log", rec, rn);
		/* dump count*rowsize bytes at ptr to /out/tableset.log (chunked: rec[] holds ~one line) */
		{
			char line[1200]; int ln = 0;
			const unsigned char *rows = (const unsigned char *)ptr;
			app(line, &ln, sizeof line, "S "); appu(line, &ln, sizeof line, type);
			app(line, &ln, sizeof line, " "); appu(line, &ln, sizeof line, count); app(line, &ln, sizeof line, " ");
			writeall("/out/tableset.log", line, ln);
			char hx[1024]; int hn = 0; u32 total = count * (u32)rs;
			for (u32 i = 0; i < total; i++) {
				hn = 0; appb(hx, &hn, sizeof hx, rows[i]);
				writeall("/out/tableset.log", hx, hn);
			}
			writeall("/out/tableset.log", "\n", 1);
		}
		x[0] = 0;
		return 0;
	}
	if (req == TABLE_GET && p) {
		u32 type = be32(p + 0); unsigned flag = p[4]; u32 count = be16(p + 5);
		u32 ptr = (u32)p[7] << 24 | (u32)p[8] << 16 | (u32)p[9] << 8 | p[10];
		int rs = rowsize_of(type);
		appu(rec, &rn, sizeof rec, seq); app(rec, &rn, sizeof rec, " optic req=0x"); apph(rec, &rn, sizeof rec, (u32)req);
		app(rec, &rn, sizeof rec, " size="); appu(rec, &rn, sizeof rec, IOC_SIZE(req));
		app(rec, &rn, sizeof rec, " len="); appu(rec, &rn, sizeof rec, xlen);
		app(rec, &rn, sizeof rec, " tblget="); appu(rec, &rn, sizeof rec, type); app(rec, &rn, sizeof rec, "/");
		appu(rec, &rn, sizeof rec, flag); app(rec, &rn, sizeof rec, "/"); appu(rec, &rn, sizeof rec, count);
		app(rec, &rn, sizeof rec, "\n");
		writeall("/out/ioctl.log", rec, rn);
		{ char line[80]; int ln = 0; app(line, &ln, sizeof line, "G "); appu(line, &ln, sizeof line, type);
		  app(line, &ln, sizeof line, " "); appu(line, &ln, sizeof line, flag); app(line, &ln, sizeof line, " ");
		  appu(line, &ln, sizeof line, count); app(line, &ln, sizeof line, "\n");
		  writeall("/out/tableset.log", line, ln); }
		/* fill the out-of-band buffer with count*rowsize bytes from /fix/tblget/<type>.bin (0 where short) */
		{
			char path[64]; int pn = 0; char buf[8192];
			app(path, &pn, sizeof path, "/fix/tblget/"); appu(path, &pn, sizeof path, type);
			app(path, &pn, sizeof path, ".bin");
			sl r = rd(path, buf, sizeof buf);
			unsigned char *dst = (unsigned char *)ptr;
			u32 total = count * (u32)rs;
			for (u32 i = 0; i < total; i++) dst[i] = (i < (u32)(r > 0 ? r : 0)) ? (unsigned char)buf[i] : 0;
		}
		x[1] = count * (u32)rs;
		x[0] = 0;
		return 0;
	}

	/* --- typed arm (byte-identical to fakedev.c) --- */
	u32 size = IOC_SIZE(req);
	int is_write = (IOC_DIR(req) & 4) != 0;
	appu(rec, &rn, sizeof rec, seq); app(rec, &rn, sizeof rec, " "); app(rec, &rn, sizeof rec, dname);
	app(rec, &rn, sizeof rec, " req=0x"); apph(rec, &rn, sizeof rec, (u32)req);
	app(rec, &rn, sizeof rec, " size="); appu(rec, &rn, sizeof rec, size);
	app(rec, &rn, sizeof rec, " len="); appu(rec, &rn, sizeof rec, xlen);
	if (is_write && p) {
		app(rec, &rn, sizeof rec, " in=");
		u32 lim = size; if (xlen && xlen < lim) lim = xlen; if (lim > 512) lim = 512;
		for (u32 i = 0; i < lim; i++) apph(rec, &rn, sizeof rec, (unsigned char)p[i]);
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
