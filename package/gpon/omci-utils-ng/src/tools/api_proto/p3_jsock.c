/* SPDX-License-Identifier: GPL-2.0-only */
/* p3_jsock.c — see p3_jsock.h */
#include <sys/stat.h>
#include "p3_jsock.h"
#include "p3_json.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "evloop/evloop.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>

/* ------------------------------------------------------------------------------------------------ SERVER */
static char qpool[JS_MAXCL][JS_TXQ];

static void on_client(void *ctx, int fd, short rev);
static void drop(struct js_server *s, struct js_client *c)
{
	evloop_del_fd(s->l, c->fd);
	close(c->fd);
	c->fd = -1;
	c->sub = false;
	c->rxlen = c->qhead = c->qlen = 0;
}

/* send what the socket takes now; false = the client is gone */
static bool flush_q(struct js_server *s, struct js_client *c)
{
	while (c->qlen) {
		long r = send(c->fd, c->q + c->qhead, c->qlen, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (r < 0) r = -errno;
		if (r == -EAGAIN || r == -EINTR) return true;
		if (r <= 0) { drop(s, c); return false; }
		c->qhead += (u32)r;
		c->qlen -= (u32)r;
	}
	c->qhead = 0;
	evloop_add_fd(s->l, c->fd, POLLIN, on_client, s);          /* drained: stop asking for POLLOUT */
	return true;
}

static void err(strbuf *o, const char *id, u32 idl, int code, const char *msg)
{
	sb_reset(o);
	sb_puts(o, "{\"id\":");
	sb_putn(o, id, idl);
	sb_printf(o, ",\"error\":{\"code\":%d,\"message\":", code);
	js_str(o, msg);
	sb_puts(o, "}}\n");
}

static void handle(struct js_server *s, struct js_client *c, const char *line, u32 len)
{
	strbuf o;
	const char *id = "null", *mv, *pv = "{}";
	u32 idl = 4, ml, pl = 2;
	char name[64];
	sb_init(&o, s->out, s->outcap);
	const char *p = line;
	if (!jv_skip(&p, line + len, 0) || *line != '{') { err(&o, id, idl, -32700, "parse error"); goto send; }
	if (jv_member(line, len, "id", &mv, &ml)) { id = mv; idl = ml; }
	if (!jv_member(line, len, "method", &mv, &ml) || !jv_string(mv, ml, name, sizeof name)) {
		err(&o, id, idl, -32600, "no method");
		goto send;
	}
	jv_member(line, len, "params", &pv, &pl);
	sb_puts(&o, "{\"id\":");
	sb_putn(&o, id, idl);
	sb_puts(&o, ",\"result\":");
	int r = -32601;
	if (str_eq(name, "list")) {
		sb_putc(&o, '[');
		for (u32 i = 0; i < s->nm; i++) {
			sb_puts(&o, i ? ",{\"method\":" : "{\"method\":");
			js_str(&o, s->m[i].name);
			sb_printf(&o, ",\"params\":%s}", s->m[i].sig);
		}
		sb_putc(&o, ']');
		r = 0;
	} else if (str_eq(name, "subscribe")) {
		c->sub = true;
		sb_puts(&o, "true");
		r = 0;
	} else
		for (u32 i = 0; i < s->nm; i++)
			if (str_eq(s->m[i].name, name)) { r = s->m[i].fn(s->ctx, pv, pl, &o); break; }
	if (r) err(&o, id, idl, r, r == -32601 ? "no such method" : r == -32602 ? "invalid params" : "failed");
	else sb_puts(&o, "}\n");
	if (!sb_ok(&o)) err(&o, id, idl, -32000, "reply too large");
send:
	if (c->qlen && io_write_all(c->fd, c->q + c->qhead, c->qlen) < 0) { drop(s, c); return; }   /* whole lines, in order */
	c->qhead = c->qlen = 0;
	if (io_write_all(c->fd, o.buf, o.len) < 0) drop(s, c);
}

static void on_client(void *ctx, int fd, short rev)
{
	struct js_server *s = ctx;
	struct js_client *c = NULL;
	for (u32 i = 0; i < JS_MAXCL; i++)
		if (s->cl[i].fd == fd) c = &s->cl[i];
	if (!c) return;
	if ((rev & POLLOUT) && !flush_q(s, c)) return;
	if (!(rev & (POLLIN | POLLHUP | POLLERR))) return;
	long r = read(fd, c->rx + c->rxlen, JS_RXCAP - c->rxlen);
	if (r < 0) r = -errno;
	if (r == -EAGAIN || r == -EINTR) return;
	if (r <= 0) { drop(s, c); return; }
	c->rxlen += (u32)r;
	u32 st = 0;
	for (const char *nl; c->fd >= 0 && st < c->rxlen && (nl = memchr(c->rx + st, '\n', c->rxlen - st)) != NULL;) {
		u32 i = (u32)(nl - c->rx);
		if (i > st) handle(s, c, c->rx + st, i - st);
		st = i + 1;
	}
	if (c->fd < 0) return;
	memmove(c->rx, c->rx + st, c->rxlen - st);
	c->rxlen -= st;
	if (c->rxlen == JS_RXCAP) {                    /* a line longer than we accept: say so, then hang up */
		strbuf o;
		sb_init(&o, s->out, s->outcap);
		err(&o, "null", 4, -32600, "request too long");
		io_write_all(c->fd, o.buf, o.len);
		drop(s, c);
	}
}

static void on_accept(void *ctx, int lfd, short rev)
{
	struct js_server *s = ctx;
	int fd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
	if (fd < 0) return;
	for (u32 i = 0; i < JS_MAXCL; i++)
		if (s->cl[i].fd < 0) {
			io_set_nonblock(fd, true);
			if (evloop_add_fd(s->l, fd, POLLIN, on_client, s) < 0) break;
			s->cl[i].fd = fd;
			s->cl[i].rxlen = s->cl[i].qhead = s->cl[i].qlen = 0;
			s->cl[i].sub = false;
			s->cl[i].q = qpool[i];
			return;
		}
	close(fd);                                 /* full: refuse */
}

int js_server_start(struct js_server *s, struct evloop *l)
{
	s->l = l;
	for (u32 i = 0; i < JS_MAXCL; i++) s->cl[i].fd = -1;
	if (!s->path) s->path = JS_DEFAULT_SOCK;
	unlink(s->path);
	s->lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (s->lfd < 0) return -errno;
	int r = io_unix_bind(s->lfd, s->path);
	if (!r && chmod(s->path, 0600)) r = -errno;  /* root only: the API's access control is the file mode */
	if (!r && listen(s->lfd, JS_MAXCL)) r = -errno;
	if (!r) r = evloop_add_fd(l, s->lfd, POLLIN, on_accept, s);
	if (r) { close(s->lfd); s->lfd = -1; }
	return r;
}

u32 js_subscribers(const struct js_server *s)
{
	u32 n = 0;
	for (u32 i = 0; i < JS_MAXCL; i++) n += s->cl[i].fd >= 0 && s->cl[i].sub;
	return n;
}

void js_event(struct js_server *s, const char *type, const char *data, u32 dlen)
{
	char b[1024];
	strbuf o;
	sb_init(&o, b, sizeof b);
	sb_puts(&o, "{\"event\":");
	js_str(&o, type);
	sb_puts(&o, ",\"data\":");
	sb_putn(&o, data, dlen);
	sb_puts(&o, "}\n");
	if (!sb_ok(&o)) return;
	for (u32 i = 0; i < JS_MAXCL; i++) {
		struct js_client *c = &s->cl[i];
		if (c->fd < 0 || !c->sub) continue;
		/*@ (W836: musl's send returns -1 + errno; W833's rename left rt's -errno test, so a full socket buffer read as a dead
		 *  client and the subscriber was dropped — the stalled-subscriber measurement fell from 856 delivered to 278) */
		long r = -EAGAIN;
		if (!c->qlen) {
			r = send(c->fd, o.buf, o.len, MSG_DONTWAIT | MSG_NOSIGNAL);
			if (r < 0) r = -errno;
		}
		if (r == (long)o.len) { s->ev_sent++; continue; }
		if (r != -EAGAIN && r < 0) { s->ev_cut++; drop(s, c); continue; }
		u32 done = r > 0 ? (u32)r : 0, rest = o.len - done;      /* the rest waits in the queue, in order */
		if (rest > JS_TXQ - c->qlen) {
			if (done) { s->ev_cut++; drop(s, c); }               /* half a line on the wire and no room: framing gone */
			else s->ev_dropped++;                                /* a whole event dropped; the daemon never waits */
			continue;
		}
		if (c->qhead + c->qlen + rest > JS_TXQ) {
			memmove(c->q, c->q + c->qhead, c->qlen);
			c->qhead = 0;
		}
		memcpy(c->q + c->qhead + c->qlen, o.buf + done, rest);
		if (!c->qlen) evloop_add_fd(s->l, c->fd, POLLIN | POLLOUT, on_client, s);
		c->qlen += rest;
		s->ev_sent++;
	}
}

/* ------------------------------------------------------------------------------------------------ CLIENT */
int js_connect(struct js_conn *c, const char *path, char *buf, u32 cap, u32 timeout_ms)
{
	c->buf = buf; c->cap = cap; c->len = c->used = c->scan = 0;
	c->fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (c->fd < 0) return -errno;
	int r = io_unix_connect(c->fd, path ? path : JS_DEFAULT_SOCK);
	if (!r) r = io_set_nonblock(c->fd, true);
	if (r) { close(c->fd); c->fd = -1; }
	return r;
}

void js_close(struct js_conn *c)
{
	if (c->fd >= 0) close(c->fd);
	c->fd = -1;
}

long js_readline(struct js_conn *c, const char **line, u64 deadline)
{
	for (;;) {
		/* the newline search never rescans bytes it has seen (a 64 KB reply arrives in several reads), and uses the C
		 * library's word-at-a-time memchr */
		u32 from = c->scan > c->used ? c->scan : c->used;
		const char *nl = c->len > from ? memchr(c->buf + from, '\n', c->len - from) : NULL;
		if (nl) {
			u32 i = (u32)(nl - c->buf);
			c->buf[i] = 0;
			*line = c->buf + c->used;
			long n = (long)(i - c->used);
			c->used = c->scan = i + 1;
			return n;
		}
		c->scan = c->len;
		if (c->used) {
			memmove(c->buf, c->buf + c->used, c->len - c->used);
			c->len -= c->used;
			c->scan -= c->used;
			c->used = 0;
		}
		if (c->len + 1 >= c->cap) return -ENOBUFS;
		long r = read(c->fd, c->buf + c->len, c->cap - 1 - c->len);
		if (r < 0) r = -errno;
		if (r == -EAGAIN) {
			int q = io_poll_one(c->fd, POLLIN, deadline);
			if (q == 0) return -ETIMEDOUT;
			if (q < 0) return q;
			continue;
		}
		if (r == -EINTR) continue;
		if (r < 0) return r;
		if (r == 0) return -EPIPE;
		c->len += (u32)r;
	}
}

long js_call(struct js_conn *c, const char *method, const char *params, const char **reply, u32 timeout_ms)
{
	static u32 id;
	char b[JS_RXCAP];
	strbuf o;
	sb_init(&o, b, sizeof b);
	sb_printf(&o, "{\"id\":%u,\"method\":", ++id);
	js_str(&o, method);
	sb_printf(&o, ",\"params\":%s}\n", params && *params ? params : "{}");
	if (!sb_ok(&o)) return -E2BIG;
	long r = io_write_all(c->fd, o.buf, o.len);
	if (r < 0) return r;
	return js_readline(c, reply, mono_ms() + timeout_ms);
}
