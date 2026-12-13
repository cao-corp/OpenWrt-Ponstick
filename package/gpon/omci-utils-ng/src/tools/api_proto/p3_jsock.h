/* SPDX-License-Identifier: GPL-2.0-only */
/*@ p3_jsock.h — OPTION 3: our own local API protocol. A unix stream socket (default /var/run/omcid.sock, mode 0600 = root
 * only), newline-framed JSON, one object per line both ways (a JSON text never needs a raw newline: the writer escapes it):
 *
 *   request    {"id":7,"method":"me.get","params":{"n":16}}
 *   reply      {"id":7,"result":{...}}            or  {"id":7,"error":{"code":-32601,"message":"no such method"}}
 *   built-in   "list"       -> [{"method":"me.get","params":{"n":"int"}},…]   (introspection)
 *              "subscribe"  -> true; from then on the connection also carries {"event":"mib_change","data":{…}} lines
 *
 * Policies (the prototype's; each is a parameter, not a protocol limit): ≤ JS_MAXCL clients; a request line ≤ JS_RXCAP
 * (longer: an error reply, then the connection is closed); a reply ≤ the server's out buffer (else error -32000); an
 * EVENT is never allowed to block the daemon: sent MSG_DONTWAIT; what the socket does not take waits in that subscriber's
 * own queue (JS_TXQ bytes, flushed on POLLOUT); when the queue is full the event is DROPPED, whole (counted). A REPLY waits
 * for a stalled reader at most io_write_all's 5 s (after flushing that client's queued events, so lines never interleave).
 * (The first prototype had no queue: a unix stream socket holds only ~280 small sends — skb truesize, not bytes — so a
 * subscriber that paused for a moment lost events; measured, API_TRANSPORT_MEASUREMENT.md §5.)
 */
#ifndef P3_JSOCK_H
#define P3_JSOCK_H

#include "base/base.h"
#include "str/str.h"
#include "evloop/evloop.h"

#define JS_MAXCL 8
#define JS_RXCAP 8192
#define JS_TXQ (64u * 1024u)    /* per-subscriber event queue (static pool: JS_MAXCL × JS_TXQ of bss, touched only when used) */
#define JS_DEFAULT_SOCK "/var/run/omcid.sock"

struct js_method {
	const char *name;
	const char *sig;            /* the params' shape, for "list" (a JSON object text) */
	/* params/plen = the request's "params" value ("{}" when absent); append the result VALUE to out; 0 or a negative code */
	int (*fn)(void *ctx, const char *params, u32 plen, strbuf *out);
};
struct js_client {
	int fd;
	bool sub;
	u32 rxlen;
	char rx[JS_RXCAP];
	char *q;                    /* queued event bytes q[qhead .. qhead+qlen) */
	u32 qhead, qlen;
};
struct js_server {
	const char *path;
	const struct js_method *m;
	u32 nm;
	void *ctx;
	char *out;
	u32 outcap;
	int lfd;
	struct evloop *l;
	struct js_client cl[JS_MAXCL];
	u32 ev_sent, ev_dropped, ev_cut;
};
int js_server_start(struct js_server *s, struct evloop *l);
/* one event to every subscriber; data = a JSON value text */
void js_event(struct js_server *s, const char *type, const char *data, u32 dlen);
u32 js_subscribers(const struct js_server *s);

/* ---- client ---- */
struct js_conn {
	int fd;
	char *buf;
	u32 cap, len, used, scan;   /* buf[used..len) = bytes received past the last line returned; [used..scan) has no newline */
};
int js_connect(struct js_conn *c, const char *path, char *buf, u32 cap, u32 timeout_ms);
void js_close(struct js_conn *c);
/* the next line (newline removed, NUL-terminated, in c->buf); length, -ETIMEDOUT, -EPIPE, -ENOBUFS (line > cap) */
long js_readline(struct js_conn *c, const char **line, u64 deadline_ms);
/* send {"id":N,"method":M,"params":P} and return the reply line (as js_readline) */
long js_call(struct js_conn *c, const char *method, const char *params, const char **reply, u32 timeout_ms);

#endif
