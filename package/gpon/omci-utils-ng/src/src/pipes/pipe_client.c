/* SPDX-License-Identifier: GPL-2.0-only */
/*@ pipe_client.c — the lib_cli FIFO client (see pipe_client.h; design SPEC_PIPES.md §4.3, notes IMPL_PIPES.md): ocal_pipe's
 * transport (W914: omcid's pipe went — omci_pipe and omci_simulate call omcid's ubus method `cli`, omci_cli_call.c).
 *
 * The server (lib_cli tPipe_N, SPEC_PIPES §1.2) loops: open(cmd, O_RDONLY) blocking -> fread to EOF -> close ->
 * open(ack, O_WRONLY) blocking -> run each '\n' line -> fclose(ack). So a request ends at OUR close of cmd and the
 * reply ends at ITS close of ack (EOF). Kernel facts used (fs/pipe.c fifo_open/pipe_read/pipe_poll, SPEC §1.4):
 *   · open(O_WRONLY|O_NONBLOCK) = ENXIO iff the FIFO has no reader (a reader blocked in open() counts);
 *   · open(O_RDONLY|O_NONBLOCK) never blocks; read() on an empty FIFO returns 0 when it has NO writer and
 *     -EAGAIN when a writer is present — the only probe that tells "writer present" on every kernel;
 *   · 6.12 suppresses POLLHUP on such a reader until a writer has come and gone; 3.10 is unmeasured (SPEC Q2), so
 *     pc_transact MEASURES it on the fresh ack fd (no writer can exist at that moment) and trusts EOF accordingly.
 */
#include "pipe_client.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/file.h>

#define PC_ENOTFIFO 1000          /* private code: the path exists but is not a FIFO (never a kernel errno) */
#define PC_DRAIN_MS 5000u         /* bound for reading an orphaned reply to EOF; and for a drain child to see a writer */
/*@ ENXIO this long before we suspect an orphan and probe (W489 F-08: was 100 ms). A live server re-opens cmd in µs-ms;
 * the probe itself can cut a FOREIGN reader that opened ack before the server did (drain_orphan), so it runs only
 * after the server has been unresponsive for a whole second — a window a live session never needs. */
#define PC_ENXIO_GRACE_MS 1000u
#define PC_DRAIN_EVERY_MS 500u
/* after a drain that un-wedged the server, wait this long for it to re-open cmd even past the connect deadline:
 * stock's client blocks in fopen(cmd) here; ours retried ONCE, at once, and on a busy single CPU the server had not re-opened
 * cmd yet — ENXIO, one failed command. Bounded, so a server that dies after the drain still ends in the stock error. */ /*@ TASKS #516 */
#define PC_POST_DRAIN_MS 1000u
/*@ TASKS #632 N2.3 (W821): FIONREAD on a pipe counts the bytes queued in it whichever end the fd is (Linux fs/pipe.c
 * pipe_ioctl, read 6.18.55); the MIPS number (arch/mips/include/uapi/asm/ioctls.h: 0x467f) */
#define PC_FIONREAD 0x467fu
#define PC_PEND_MAX (64u * 1024)  /*@ reply bytes read from ack that stdout has not taken yet (W489 F-06) */
#define PC_OUT_CHUNK 4096u        /* one write() to stdout after POLLOUT: <= PIPE_BUF never blocks a pipe reader */

static char iobuf[4096];
static char pend[PC_PEND_MAX];

/* ------------------------------------------------------------------------------------------ small helpers */
static const struct { u8 e; const char *s; } errtab[] = {
	/* DATA: strings of stock2 lib/libuClibc-0.9.33.2.so (`strings | grep`), mapped to the MIPS errno numbers */
	{ EPERM, "Operation not permitted" },     { ENOENT, "No such file or directory" },
	{ EINTR, "Interrupted system call" },     { EIO, "Input/output error" },
	{ ENXIO, "No such device or address" },   { EBADF, "Bad file descriptor" },
	{ EAGAIN, "Resource temporarily unavailable" }, { ENOMEM, "Cannot allocate memory" },
	{ EACCES, "Permission denied" },          { EFAULT, "Bad address" },
	{ EBUSY, "Device or resource busy" },     { ENODEV, "No such device" },
	{ ENOTDIR, "Not a directory" },           { EISDIR, "Is a directory" },
	{ EINVAL, "Invalid argument" },           { ENFILE, "Too many open files in system" },
	{ EMFILE, "Too many open files" },        { ENOSPC, "No space left on device" },
	{ EROFS, "Read-only file system" },       { EPIPE, "Broken pipe" },
	{ ENAMETOOLONG, "File name too long" },   { ELOOP, "Too many levels of symbolic links" },
	{ ETIMEDOUT, "Connection timed out" },
};

const char *pc_itoa(int v, char *buf)
{
	char t[12];
	u32 n = 0, u = v < 0 ? 0u - (u32)v : (u32)v;
	do t[n++] = (char)('0' + u % 10); while ((u /= 10));
	u32 k = 0;
	if (v < 0) buf[k++] = '-';
	while (n) buf[k++] = t[--n];
	buf[k] = 0;
	return buf;
}

const char *pc_strerror(int e, char *tmp)
{
	for (u32 i = 0; i < ARRAY_LEN(errtab); i++)
		if (errtab[i].e == e) return errtab[i].s;
	char d[12];
	strlcpy(tmp, "Unknown error ", 32);                 /* uClibc's text for an unlisted errno */
	strlcat(tmp, pc_itoa(e, d), 32);
	return tmp;
}

void pc_say(int fd, ...)
{
	char b[512];
	u32 n = 0;
	va_list ap;
	va_start(ap, fd);
	for (const char *s; (s = va_arg(ap, const char *));) {
		u32 l = (u32)strlen(s);
		if (n + l > sizeof b) {                            /* does not fit: flush, then a long part goes direct */
			if (n) io_write_all(fd, b, n);
			n = 0;
			if (l > sizeof b) {
				io_write_all(fd, s, l);
				continue;
			}
		}
		memcpy(b + n, s, l);
		n += l;
	}
	va_end(ap);
	if (n) io_write_all(fd, b, n);
}

void pc_process_init(void)
{
	signal(SIGPIPE, SIG_IGN);
	for (int fd = 0; fd < 3; fd++)
		if (fcntl(fd, F_GETFD) < 0 && errno == EBADF) open("/dev/null", O_RDWR);   /* lowest free = fd; kept across exec */
}

u32 pc_env_ms(const char *pfx, const char *sfx, u32 def)
{
	char name[48];
	strlcpy(name, pfx, sizeof name);
	strlcat(name, sfx, sizeof name);
	const char *v = getenv(name);
	u32 x = 0;
	if (!v || !*v) return def;
	for (; *v; v++) {                   /* plain decimal only; anything else (sign, hex, spaces) = ignored */
		if (*v < '0' || *v > '9' || x > 3600000u) return def;
		x = x * 10 + (u32)(*v - '0');
	}
	return x >= 1 && x <= 3600000u ? x : def;
}

void pc_cfg_init(struct pc_cfg *c, const char *name, int num, const char *what, const char *env_pfx)
{
	c->name = name;
	c->num = num;
	c->what = what;
	c->first_ms = pc_env_ms(env_pfx, "_TIMEOUT_MS", PC_DEF_FIRST_MS);
	c->total_ms = pc_env_ms(env_pfx, "_TOTAL_MS", PC_DEF_TOTAL_MS);
	c->drain_ms = 0;
	c->out_fd = 1;
	c->out_buf = NULL;
	c->out_cap = 0;
	c->out_len = NULL;
	c->err_fd = 2;
}

/* Open a FIFO nonblocking; never create, never follow a symlink, refuse anything that is not a FIFO both before
 * the open (so a regular file or a device is never even opened for writing) and after it (path swapped). */
static int open_fifo(const char *path, int acc)
{
	struct stat st;
	int r = lstat(path, &st);
	if (r < 0) r = -errno;
	if (r) return r;
	if (!S_ISFIFO(st.st_mode)) return -PC_ENOTFIFO;
	int fd = open(path, acc | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW, 0);
	if (fd < 0) return -errno;
	r = fstat(fd, &st);
	if (r < 0) r = -errno;
	if (r || !S_ISFIFO(st.st_mode)) {
		close(fd);
		return r ? r : -PC_ENOTFIFO;
	}
	return fd;
}

static void open_error(const struct pc_cfg *c, const char *which, const char *path, int err)
{
	char t[32];
	if (c->err_fd < 0) return;
	if (err == -PC_ENOTFIFO)
		pc_say(c->err_fd, "Error opening ", which, " pipe: ", path, " is not a FIFO (stale file: remove it, then restart ",
		       c->name[1] == 'm' ? "omcid" : "ocal", ")\n", NULL);
	else
		pc_say(c->err_fd, "Error opening ", which, " pipe: ", pc_strerror(-err, t), "\n", NULL);
}

/*@ The server is stuck in open(ack, O_WRONLY) (blocking) when a client died between closing cmd and opening ack
 * (SPEC R3): cmd then answers ENXIO forever. Completing that open with our own reader and reading the stale reply
 * to EOF un-wedges it. Only called while we hold the per-pipe lock, so the stuck session cannot be one of ours.
 * Never JOINS a live foreign session: if ack already has a reader, the server is serving someone — leave it.
 * RESIDUE (W489 F-08, DATA on the model): the probe is a write-open + close of ack. If a foreign reader (a
 * stock-style client, which takes no lock) has opened ack and the server has NOT opened it yet, our close is the
 * "writer came and went" that ends that reader's HUP suppression: it reads EOF, exits rc 0 with an empty reply, and
 * the server then orphans (which the next drain un-wedges). No probe avoids both hazards (without it we would join
 * a live session as a second reader and split its reply), so the window is narrowed instead: a probe needs ENXIO
 * for PC_ENXIO_GRACE_MS (1 s) first, and the foreign session's gap between its cmd EOF and the server's open(ack)
 * — µs in lib_cli — must contain the probe. Our own clients serialise on the lock and never meet it.
 * Returns true when it DID un-wedge a server (a writer was present on ack): the caller then waits for cmd to re-open. */
static bool drain_orphan(const char *ack)
{
	int w = open_fifo(ack, O_WRONLY);
	if (w >= 0) {                       /* a reader exists: a live (foreign) session — do not touch it */
		close(w);
		return false;
	}
	if (w != -ENXIO) return false;
	int r = open_fifo(ack, O_RDONLY);
	if (r < 0) return false;
	long n = read(r, iobuf, sizeof iobuf);
	if (n < 0) n = -errno;
	bool unwedged = n != 0;
	if (n != 0) {                       /* EAGAIN = a writer is present (we just completed its open), or data */
		u64 dl = mono_ms() + PC_DRAIN_MS;
		for (;;) {
			if (n == 0 || (n < 0 && n != -EAGAIN && n != -EINTR)) break;
			if (io_poll_one(r, POLLIN, dl) <= 0) break;
			n = read(r, iobuf, sizeof iobuf);
		}
	}
	close(r);
	return unwedged;
}

/* does the directory holding `path` exist? (a path with no '/' is in the cwd, which does) */
static bool dir_exists(const char *path)
{
	char d[256];
	const char *sl = strrchr(path, '/');
	if (!sl) return true;
	size_t n = (size_t)(sl - path);
	if (n == 0) return true;
	if (n >= sizeof d) return true;     /* cannot tell: keep the retry */
	memcpy(d, path, n);
	d[n] = 0;
	struct stat st;
	return stat(d, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ------------------------------------------------------------------------------------------ the transaction */
/*@ W489 F-07: hand the ack reader to a detached child that reads the rest of the reply to EOF and discards it, so a
 * server that does not ignore SIGPIPE (ocal: no signal()/sigaction() import, SPEC_PIPES §1.5) is never killed by
 * a client that gave up. The caller still returns at the stock time with the stock rc and text; the child keeps the
 * per-pipe lock (inherited fd), so our next client queues behind the busy server instead of racing it. Bounds: no
 * writer seen within PC_DRAIN_MS (server dead or never opening ack) -> leave; otherwise EOF or c->drain_ms. Returns
 * in the parent (also when fork fails: the caller then closes ack as before). The child never returns. */
static void drain_in_child(const struct pc_cfg *c, int a, bool seen_writer)
{
	long pid = fork();
	if (pid != 0) return;
	setsid();                                     /* no controlling terminal: a closing shell does not HUP it */
	int nul = open("/dev/null", O_RDWR, 0);
	if (nul < 0) nul = -errno;    /* a popen()ing caller must see EOF on OUR stdout now */
	if (nul >= 0) {
		dup2(nul, 0);
		dup2(nul, 1);
		dup2(nul, 2);
		if (nul > 2) close(nul);
	}
	u64 t0 = mono_ms(), end = t0 + c->drain_ms;
	for (;;) {
		u64 now = mono_ms();
		if (now >= end) break;
		io_poll_one(a, POLLIN, MIN(end, now + 500));
		long n = read(a, iobuf, sizeof iobuf);
		if (n < 0) n = -errno;
		if (n > 0 || n == -EAGAIN) {              /* data, or a writer present with nothing yet */
			seen_writer = true;
			continue;
		}
		if (n == -EINTR) continue;
		if (n < 0) break;
		if (seen_writer) break;                      /* EOF after the server's writer: done */
		if (mono_ms() - t0 >= PC_DRAIN_MS) break;  /* no writer ever came */
		mono_sleep_ms(20);                             /* read()==0 without a writer: an early-HUP kernel spins */
	}
	_exit(0);
}

/* the client's own error text, to c->err_fd (none when it is -1) */
#define pc_err(c, ...) do { if ((c)->err_fd >= 0) pc_say((c)->err_fd, __VA_ARGS__); } while (0)

/* poll a set until the absolute monotonic deadline; EINTR retried. >0 ready, 0 timeout, <0 -errno */
static int poll_until(struct pollfd *pf, u32 n, u64 dl)
{
	for (;;) {
		u64 now = mono_ms();
		u64 left = dl > now ? dl - now : 0;
		int r = poll(pf, n, left > 0x7fffffffu ? 0x7fffffff : (int)left);
		if (r < 0) r = -errno;
		if (r != -EINTR) return r;
	}
}

/* one write of at most PC_OUT_CHUNK after POLLOUT: bytes taken (0 on EAGAIN), or -errno */
static long out_some(int fd, const char *p, u32 n)
{
	long r;
	do r = write(fd, p, MIN(n, PC_OUT_CHUNK)); while (r < 0 && errno == EINTR);
	if (r < 0) return errno == EAGAIN ? 0 : -errno;
	return r;
}

static int transact_locked(const struct pc_cfg *c, const char *cmd, const char *ack, const char *req, u32 len, int *lk)
{
	char t[32];
	/* 1. CONNECT: a nonblocking write-open succeeds only while the server sits in open(cmd)/fread (R1: never block) */
	u64 cdl = mono_ms() + c->first_ms, enxio_since = 0, next_drain = 0;
	bool in_enxio = false;
	int w;
	for (;;) {
		bool unread = false;
		w = open_fifo(cmd, O_WRONLY);
		if (w >= 0) {
			/*@ TASKS #632 N2.3 (W821): bytes already queued in cmd = an earlier request the server has not read — its
			 * sender gave up while the server was busy past the 3-s first-byte budget and released the lock. Writing now
			 * MERGES this request into that one (SPEC_PIPES §1.6: the server reads to EOF — one request, both replies on
			 * OUR ack). So close and wait as for ENXIO: a lib_cli server blocks in open(ack) for the abandoned one, which
			 * the drain below un-wedges. (Found on omcid's pipe, which W914 retired; a lib_cli server's rule.) */
			int queued = 0;
			if (ioctl(w, PC_FIONREAD, &queued) != 0 || queued <= 0) break;
			close(w);
			w = -ENXIO;
			unread = true;
		}
		u64 now = mono_ms();
		if (w == -ENXIO) {           /* server busy, dead, or orphaned in open(ack); or an unread request queued */
			if (!in_enxio) { in_enxio = true; enxio_since = now; }
			if (!unread && now - enxio_since >= PC_ENXIO_GRACE_MS && now >= next_drain) {
				if (drain_orphan(ack)) {    /* the freed server re-opens cmd in µs-ms — wait for it */ /*@ #516 */
					u64 g = mono_ms() + PC_POST_DRAIN_MS;
					if (g > cdl) cdl = g;
				}
				next_drain = mono_ms() + PC_DRAIN_EVERY_MS;
				continue;               /* retry at once: a drain may outlast the deadline and just freed the server
				                         * (without it the retry still happens because `now` predates the drain —
				                         * an equivalent mutant, measured by S21; this makes it explicit) */
			}
		} else if (w == -ENOENT) {   /* server not up yet (it creates the FIFOs), or this pipe is not served */
			in_enxio = false;
			if (!dir_exists(cmd))       /* no pipe directory: omcid never ran cli_pipe_init — fail at once, as stock */
				break;
		} else {
			break;                      /* not a FIFO, EACCES, ...: final */
		}
		if (now >= cdl) break;
		mono_sleep_ms(w == -ENXIO ? 10 : 20);
	}
	if (w < 0) {
		open_error(c, "CMD", cmd, w);
		return 1;
	}
	/* 2. ACK before sending: the server can never wait for a reader that is not there (R3) */
	int a = open_fifo(ack, O_RDONLY);
	if (a < 0) {
		close(w);                    /* server reads an empty request: lib_cli sleeps 50 ms and re-opens cmd */
		open_error(c, "ACK", ack, a);
		return 1;
	}
	/*@ measure the kernel: no writer can be on ack now (the server is reading cmd). POLLHUP here = this kernel does
	 * NOT suppress HUP before the first writer, so an early EOF proves nothing (SPEC §4.3 "EOF rule") */
	struct pollfd pf0 = { a, POLLIN, 0 };
	bool hup_unsuppressed = poll(&pf0, 1, 0) > 0 && (pf0.revents & POLLHUP);

	/* 3. SEND. The empty request (stock sends "\n": the server executes nothing and replies nothing, T11) is not
	 * sent at all: closing cmd unwritten makes the server re-open cmd without ever opening ack, so the result is
	 * the same (empty stdout, rc 0) with no orphan risk on a kernel that reports HUP early. */
	bool empty = len == 1 && req[0] == '\n';
	if (empty) {
		close(w);
		close(a);
		return 0;
	}
	long wr = io_write_all(w, req, len);
	close(w);                        /* EOF = end of request */
	if (wr < 0) {
		close(a);
		pc_err(c, "Error writing CMD pipe: ", pc_strerror((int)-wr, t), "\n", NULL);
		return 1;
	}
	/*@ 4. READ to EOF: first byte within first_ms (stock C5), whole reply within total_ms; no idle heuristic (R4).
	 * W489 F-06: stdout is never written blindly. Reply bytes go through `pend`; stdout gets them when poll says
	 * POLLOUT, one <= PIPE_BUF write at a time, so a stalled consumer never blocks us in write() while the server
	 * still talks. At ack EOF the per-pipe LOCK IS RELEASED (the server session is over; the next client may start)
	 * and what stdout has not taken yet is flushed against the same TOTAL deadline — a consumer that never reads
	 * gets rc 1 at TOTAL ("Error writing reply: Connection timed out"), never an unbounded wait. Only when `pend` is
	 * full and stdout still stalls is the lock held while waiting, and then only until TOTAL. */
	u64 ts = mono_ms(), fdl = ts + c->first_ms, tdl = ts + MAX(c->total_ms, c->first_ms);
	u64 got = 0;
	u32 po = 0, pl = 0;                 /* pend[po .. pl) = reply bytes stdout has not taken */
	u32 mlen = 0;                       /* out_buf mode: bytes stored */
	bool mem = c->out_buf != NULL;      /* the reply goes to memory; iobuf is the read buffer, nothing waits */ /*@ W524 */
	long out_err = 0;
	bool eof = false;
	int rc = 0;
	if (mem && c->out_cap) c->out_buf[0] = 0;
	for (;;) {
		if (po == pl) po = pl = 0;
		bool want_out = !mem && pl > po && !out_err;
		if (!eof && !out_err && pl + sizeof iobuf > PC_PEND_MAX && po) {     /* compact before the next read */
			memmove(pend, pend + po, pl - po);
			pl -= po;
			po = 0;
		}
		bool want_in = !eof && (mem || out_err || pl + sizeof iobuf <= PC_PEND_MAX);
		if (!want_in && !want_out) break;   /* only after EOF or a stdout error: everything is out or dropped */
		struct pollfd pf[2];
		u32 np = 0;
		int ia = -1, io = -1;
		if (want_in) { pf[np] = (struct pollfd){ a, POLLIN, 0 }; ia = (int)np++; }
		if (want_out) { pf[np] = (struct pollfd){ c->out_fd, POLLOUT, 0 }; io = (int)np++; }
		int ev = poll_until(pf, np, want_in && !got ? fdl : tdl);
		if (ev == 0) {
			if (want_in) {              /* the server did not deliver in time */
				pc_err(c, "Error: Timeout waiting for ", c->what, " (pipe ", pc_itoa(c->num, t), ")\n", NULL);
				rc = 1;
			} else {
				out_err = -ETIMEDOUT; /* stdout did not take the reply within TOTAL */
			}
			break;
		}
		if (ev < 0) {
			pc_err(c, "Select error: ", pc_strerror(-ev, t), "\n", NULL);
			rc = 1;
			break;
		}
		if (io >= 0 && pf[io].revents) {
			long n = out_some(c->out_fd, pend + po, pl - po);
			if (n < 0) {
				out_err = n;            /* stdout gone: keep draining ack so the server never sees EPIPE (R10) */
				po = pl = 0;
			} else {
				po += (u32)n;
			}
		}
		if (ia < 0 || !pf[ia].revents) continue;
		char *dst = mem || out_err ? iobuf : pend + pl;
		long n = read(a, dst, sizeof iobuf);
		if (n < 0) n = -errno;
		if (n > 0) {
			got += (u64)n;
			if (mem) {
				u32 room = c->out_cap > mlen + 1 ? c->out_cap - 1 - mlen : 0;
				u32 k = (u32)n < room ? (u32)n : room;
				memcpy(c->out_buf + mlen, iobuf, k);
				mlen += k;
				if (c->out_cap) c->out_buf[mlen] = 0;
			} else if (!out_err) {
				pl += (u32)n;
			}
			continue;
		}
		if (n == -EAGAIN || n == -EINTR) continue;
		if (n < 0) {
			pc_err(c, "Read error: ", pc_strerror((int)-n, t), "\n", NULL);
			rc = 1;
			break;
		}
		/* n == 0: EOF. Authoritative once data came, or when this kernel only raises HUP after a writer left. */
		if (got || !hup_unsuppressed) {
			eof = true;
			close(a);
			a = -1;
			if (*lk >= 0) {             /* the server session is over: release the pipe to the next client */
				close(*lk);
				*lk = -1;
			}
			continue;
		}
		mono_sleep_ms(5);                 /* early-HUP kernel, server has not opened ack yet: keep waiting (bounded) */
	}
	if (a >= 0) {                       /* timeout or error before EOF: the server may still write */
		if (c->drain_ms) drain_in_child(c, a, got > 0);         /* ocal: never SIGPIPE the server (F-07) */
		close(a);
	}
	if (mem && c->out_len) *c->out_len = mlen;
	if (out_err && out_err != -EPIPE)
		pc_err(c, "Error writing reply: ", pc_strerror((int)-out_err, t), "\n", NULL);
	return out_err ? 1 : rc;
}

int pc_transact(const struct pc_cfg *c, const char *req, u32 len)
{
	char cmd[64], ack[64], lock[64], d[12];
	pc_itoa(c->num, d);
	strbuf sb;
	sb_init(&sb, cmd, sizeof cmd);                       /* name is "omci"/"ocal", num 0..2: always fits */
	sb_puts(&sb, "/tmp/pipe/"); sb_puts(&sb, c->name); sb_putc(&sb, '_'); sb_puts(&sb, d);
	strlcpy(ack, cmd, sizeof ack);
	strlcat(cmd, "_cmd", sizeof cmd);
	strlcat(ack, "_ack", sizeof ack);
	sb_init(&sb, lock, sizeof lock);
	sb_puts(&sb, "/var/lock/"); sb_puts(&sb, c->name); sb_puts(&sb, "_pipe_"); sb_puts(&sb, d);
	sb_puts(&sb, ".lock");
	/* per-pipe lock: serializes every client of ours (R6). Released by the kernel if we die. No /var/lock (boot
	 * creates it: stock2 etc/init.d/boot:27) or no flock support -> proceed unlocked, as stock always does. */
	int lk = open(lock, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (lk >= 0) {
		int r = io_flock_timeout(lk, LOCK_EX, c->total_ms);
		if (r == -ETIMEDOUT) {
			close(lk);
			pc_err(c, "Error: Timeout waiting for lock ", lock, " (pipe ", d, " busy)\n", NULL);
			return 1;
		}
		if (r < 0) {
			close(lk);
			lk = -1;
		}
	}
	int rc = transact_locked(c, cmd, ack, req, len, &lk);
	if (lk >= 0) close(lk);
	return rc;
}
