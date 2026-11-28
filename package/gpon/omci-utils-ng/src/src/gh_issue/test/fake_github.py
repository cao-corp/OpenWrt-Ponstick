# SPDX-License-Identifier: GPL-2.0-only
"""fake_github.py -- a LOCAL stand-in for github.com + api.github.com (TASKS #764, W1274), for gh_issue_test.py only.

One HTTPS server (Python's ssl) on 127.0.0.1:443 inside the test's private network namespace, with whatever certificate the
scenario hands it (a throwaway CA's, an untrusted one, one for another host, an expired one). It answers by the Host header:

  github.com      POST /login/device/code          the device code (verification_uri from the state: a bad one is a test)
                  POST /login/oauth/access_token   the next scripted answer: pending | slow_down | ok | denied | expired
  api.github.com  GET  /                           200 (the reachability check)
                  GET  /user                       the account (Bearer token required)
                  POST /gists                      201 + id / html_url, or the scripted status; the gist kept for the test
                  POST /repos/O/R/issues           201 + number / html_url, or the scripted status
                  DELETE /gists/ID                 204

Every request is recorded (method, host, path, headers, body) for the assertions. `silent` = accept TCP and never speak.
Not a model of GitHub beyond the fields gh_issue reads: no rate limits, no pagination, no labels permission.
"""
import json
import socket
import ssl
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

TOKEN = "gho_FAKEtokenAbC123def456GHI789jkl012MNO3"


class State:
    def __init__(self):
        self.lock = threading.Lock()
        self.reset()

    def reset(self):
        self.requests = []
        self.token_answers = []        # scripted access_token answers, consumed in order
        self.interval = 1
        self.verification_uri = "https://github.com/login/device"
        self.gist_status = 201
        self.issue_status = 201
        self.gists = {}
        self.deleted = []
        self.scope = "gist,public_repo"
        self.read_chunk = 0            # > 0: a SLOW reader — the request body is read this many bytes per 50 ms (a slow uplink)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "fake-github"

    def log_message(self, *a):
        pass

    def _read(self, n):
        """n bytes of the request body; a slow reader (state.read_chunk) takes them a little at a time"""
        step = self.server.state.read_chunk
        if not step:
            return self.rfile.read(n)
        out = b""
        while len(out) < n:
            b = self.rfile.read(min(step, n - len(out)))
            if not b:
                break
            out += b
            time.sleep(0.05)
        return out

    def _body(self):
        te = self.headers.get("Transfer-Encoding", "")
        if "chunked" in te.lower():
            out = b""
            while True:
                line = self.rfile.readline().strip()
                n = int(line.split(b";")[0], 16)
                if n == 0:
                    self.rfile.readline()
                    break
                out += self._read(n)
                self.rfile.readline()
            return out
        n = int(self.headers.get("Content-Length", "0") or 0)
        return self._read(n) if n else b""

    def _send(self, status, obj, chunked=False):
        data = b"" if obj is None else json.dumps(obj).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        if chunked:
            self.send_header("Transfer-Encoding", "chunked")
        else:
            self.send_header("Content-Length", str(len(data)))
        self.send_header("Connection", "close")
        self.end_headers()
        if chunked:
            for i in range(0, len(data), 700):
                part = data[i:i + 700]
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.wfile.write(data)
        self.close_connection = True

    def _record(self, body):
        st = self.server.state
        with st.lock:
            st.requests.append({"method": self.command, "host": self.headers.get("Host", ""), "path": self.path,
                                "headers": {k: v for k, v in self.headers.items()}, "body": body})

    def _auth(self):
        return self.headers.get("Authorization", "") == "Bearer " + TOKEN

    def do_GET(self):
        self._dispatch()

    def do_POST(self):
        self._dispatch()

    def do_DELETE(self):
        self._dispatch()

    def _dispatch(self):
        body = self._body()
        self._record(body)
        st = self.server.state
        host = self.headers.get("Host", "")
        m, p = self.command, self.path
        if host == "github.com" and m == "POST" and p == "/login/device/code":
            f = urllib.parse.parse_qs(body.decode())
            if "client_id" not in f:
                return self._send(400, {"error": "unauthorized_client"})
            return self._send(200, {"device_code": "3584d83530557fdd1f46af8289938c8ef79f9dc5", "user_code": "WDJB-MJHT",
                                    "verification_uri": st.verification_uri, "expires_in": 900, "interval": st.interval})
        if host == "github.com" and m == "POST" and p == "/login/oauth/access_token":
            with st.lock:
                a = st.token_answers.pop(0) if st.token_answers else "pending"
            if a == "pending":
                return self._send(200, {"error": "authorization_pending"})
            if a.startswith("slow_down"):
                iv = int(a.split(":")[1]) if ":" in a else None
                return self._send(200, dict({"error": "slow_down"}, **({"interval": iv} if iv else {})))
            if a == "denied":
                return self._send(200, {"error": "access_denied"})
            if a == "expired":
                return self._send(200, {"error": "expired_token"})
            if a == "ok":
                return self._send(200, {"access_token": TOKEN, "token_type": "bearer", "scope": st.scope})
            return self._send(500, {"error": "server_error"})
        if host == "api.github.com":
            if m == "GET" and p == "/":
                return self._send(200, {"current_user_url": "https://api.github.com/user"}, chunked=True)
            if not self._auth():
                return self._send(401, {"message": "Bad credentials"})
            if m == "GET" and p == "/user":
                return self._send(200, {"login": "octo-owner", "id": 1})
            if m == "POST" and p == "/gists":
                if st.gist_status != 201:
                    return self._send(st.gist_status, {"message": "scripted gist refusal"})
                g = json.loads(body.decode())
                gid = "aa11bb22cc33dd44ee55ff6600778899"
                with st.lock:
                    st.gists[gid] = g
                # GitHub echoes the files: the answer is as large as the gist (gh_issue keeps its head only)
                return self._send(201, {"url": "https://api.github.com/gists/" + gid, "id": gid,
                                        "html_url": "https://gist.github.com/octo-owner/" + gid, "public": g.get("public"),
                                        "files": g.get("files")}, chunked=True)
            if m == "POST" and p.startswith("/repos/") and p.endswith("/issues"):
                if st.issue_status != 201:
                    return self._send(st.issue_status, {"message": "scripted issue refusal"})
                repo = p[len("/repos/"):-len("/issues")]
                return self._send(201, {"number": 42, "html_url": "https://github.com/%s/issues/42" % repo})
            if m == "DELETE" and p.startswith("/gists/"):
                with st.lock:
                    st.deleted.append(p[len("/gists/"):])
                self.send_response(204)
                self.send_header("Content-Length", "0")
                self.send_header("Connection", "close")
                self.end_headers()
                self.close_connection = True
                return
        return self._send(404, {"message": "Not Found"})


class Server:
    """the fake on 127.0.0.1:443 with one certificate (cert = a PEM chain file, key = its key); silent = TCP only, never a byte"""

    def __init__(self, state, cert=None, key=None, silent=False, port=443):
        self.state, self.silent = state, silent
        if silent:
            self.sock = socket.socket()
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            self.sock.bind(("127.0.0.1", port))
            self.sock.listen(8)
            self.held = []
            self.t = threading.Thread(target=self._silent, daemon=True)
        else:
            ThreadingHTTPServer.allow_reuse_address = True
            self.httpd = ThreadingHTTPServer(("127.0.0.1", port), Handler, bind_and_activate=False)
            if state.read_chunk:
                # a slow reader keeps a small window (an accepted socket inherits it): the client's writes run into a full
                # socket instead of the loopback's megabytes of buffer
                self.httpd.socket.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 32 * 1024)
            self.httpd.server_bind()
            self.httpd.server_activate()
            self.httpd.daemon_threads = True
            self.httpd.state = state
            self.httpd.handle_error = lambda request, address: None    # a client that hangs up mid-answer is a test, not noise
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(cert, key)
            self.httpd.socket = ctx.wrap_socket(self.httpd.socket, server_side=True)
            self.t = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.t.start()

    def _silent(self):
        while True:
            try:
                c, _ = self.sock.accept()
                self.held.append(c)
            except OSError:
                return

    def stop(self):
        if self.silent:
            try:
                self.sock.shutdown(socket.SHUT_RDWR)     # wakes the accept() blocked in the other thread
            except OSError:
                pass
            self.sock.close()
            for c in self.held:
                c.close()
        else:
            self.httpd.shutdown()
            self.httpd.server_close()
        time.sleep(0.05)
