"""A local HTTP/1.1 server for httpx's tests and benchmarks. Prints its port, then serves
until stdin closes. Usage: server.py [port]

Endpoints:
  /echo...                 JSON: method, raw path, headers in order, body (latin-1)
  /status/<code>           that status; ?location=<url> adds a Location header
  /redirect/<n>            302 to /redirect/<n-1>; /redirect/0 is 200 "done"
  /redirect-to?url=&status=  a redirect to url (default 302)
  /delay/<seconds>         waits, then 200
  /stall                   sends headers and part of the body, then waits 3 s
  /bytes/<n>               n bytes of b"x"
  /gzip                    a gzip-encoded JSON body
  /set-cookie?k=v          Set-Cookie: k=v; Path=/
  /cookies                 the Cookie header it got
  /charset/<name>          "café" encoded in name, Content-Type text/plain; charset=name
  /reason                  "HTTP/1.1 200 Fine Thanks"
  /link                    a Link header
  /close                   closes the connection without answering
  /json                    a small JSON document
  /chunked/<n>             n bytes of b"x", chunked (no Content-Length)
  /flood                   up to 256 MB, chunked, until the client hangs up
  /flooded                 how many bytes the last /flood sent before that
  /declare/<n>             only headers, with Content-Length: n, then waits 3 s
  /gzip-zeros/<n>          n zero bytes, gzip-encoded
  /not-modified            304 with Content-Length: 1000000 (and no body, as 304s have none)
  /big-redirect/<n>        302 to /redirect/0 with an n-byte body
  /client-port             the client's port, which tells connections apart

HTTP/2 without TLS (prior knowledge) is only what the max_response_bytes test needs: see http2().
"""
import gzip
import json
import socket
import socketserver
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, urlsplit


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    flooded = None  # bytes; None while a flood is running

    def log_message(self, *args):
        pass

    def body(self):
        length = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(length) if length else b""

    def send(self, status, body=b"", headers=(), reason=None):
        if reason is None:
            self.send_response(status)
        else:
            self.send_response(status, reason)
        for k, v in headers:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def handle(self):
        if self.connection.recv(3, socket.MSG_PEEK) == b"PRI":
            self.http2()
        else:
            super().handle()

    def http2(self):
        """Does not read what is asked for, only counts requests on the connection. The first is
        answered "1". The next four are answered together: the second of them with 5000 bytes
        and the third with Content-Length: 5000 and no body, neither ever finished, and then,
        0.1 s later, the first and the fourth with "ok". Later requests get their number and how
        many streams the client has reset."""
        def frame(kind, flags, stream, payload=b""):
            self.wfile.write(len(payload).to_bytes(3, "big") + bytes([kind, flags]) + stream.to_bytes(4, "big") + payload)

        def answer(stream, body):
            frame(1, 4, stream, b"\x88")  # HEADERS, ":status: 200"
            frame(0, 1, stream, body)     # DATA, the last

        self.rfile.read(24)  # the preface
        frame(4, 0, 0)       # SETTINGS
        streams, resets = [], set()
        while len(head := self.rfile.read(9)) == 9:
            kind, flags, stream = head[3], head[4], int.from_bytes(head[5:9], "big")
            self.rfile.read(int.from_bytes(head[:3], "big"))
            if kind == 4 and not flags & 1:
                frame(4, 1, 0)
            elif kind == 1:
                streams.append(stream)
                if len(streams) == 1:
                    answer(stream, b"1")
                elif len(streams) > 5:
                    answer(stream, b"%d, %d reset" % (len(streams), len(resets)))
                elif len(streams) == 5:
                    frame(1, 4, streams[2], b"\x88")
                    frame(0, 0, streams[2], b"x" * 5000)
                    frame(1, 4, streams[3], b"\x88\x0f\x0d\x045000")  # and content-length
                    time.sleep(0.1)
                    answer(streams[1], b"ok")
                    answer(streams[4], b"ok")
            elif kind == 3:
                resets.add(stream)

    def chunk(self, data):
        self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))

    def start_chunked(self):
        self.send_response(200)
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()

    def flood(self):
        Handler.flooded = None
        sent, block = 0, b"x" * 65536
        try:
            self.start_chunked()
            while sent < 256 << 20:
                self.chunk(block)
                sent += len(block)
            self.wfile.write(b"0\r\n\r\n")
        finally:
            Handler.flooded = sent

    def handle_any(self):
        parts = urlsplit(self.path)
        path, query = parts.path, parse_qs(parts.query)
        body = self.body()
        if path.startswith("/echo"):
            data = {
                "method": self.command,
                "path": self.path,
                "headers": [[k, v] for k, v in self.headers.items()],
                "body": body.decode("latin-1"),
            }
            self.send(200, json.dumps(data).encode(), [("Content-Type", "application/json")])
        elif path.startswith("/status/"):
            headers = [("Location", query["location"][0])] if "location" in query else []
            self.send(int(path.split("/")[2]), b"status", headers)
        elif path.startswith("/redirect/"):
            n = int(path.split("/")[2])
            if n == 0:
                self.send(200, b"done")
            else:
                self.send(302, b"", [("Location", f"/redirect/{n - 1}")])
        elif path == "/redirect-to":
            self.send(int(query.get("status", ["302"])[0]), b"", [("Location", query["url"][0])])
        elif path.startswith("/delay/"):
            time.sleep(float(path.split("/")[2]))
            self.send(200, b"late")
        elif path == "/stall":
            self.send_response(200)
            self.send_header("Content-Length", "10")
            self.end_headers()
            self.wfile.write(b"abc")
            self.wfile.flush()
            time.sleep(3)
            self.wfile.write(b"defghij")
        elif path.startswith("/bytes/"):
            self.send(200, b"x" * int(path.split("/")[2]))
        elif path == "/gzip":
            data = gzip.compress(json.dumps({"compressed": True, "pad": "z" * 1000}).encode())
            self.send(200, data, [("Content-Type", "application/json"), ("Content-Encoding", "gzip")])
        elif path == "/set-cookie":
            cookies = [("Set-Cookie", f"{k}={v[0]}; Path=/") for k, v in query.items()]
            self.send(200, b"set", cookies)
        elif path == "/cookies":
            self.send(200, (self.headers.get("Cookie") or "").encode())
        elif path.startswith("/charset/"):
            name = path.split("/")[2]
            self.send(200, "café".encode(name), [("Content-Type", f"text/plain; charset={name}")])
        elif path == "/reason":
            self.send(200, b"ok", reason="Fine Thanks")
        elif path == "/link":
            self.send(200, b"", [("Link", '<https://api.example.com/p2>; rel="next", <https://api.example.com/p9>; rel="last"')])
        elif path == "/close":
            self.close_connection = True
            self.connection.shutdown(2)
        elif path == "/json":
            self.send(200, b'{"a": [1, 2.5, "x"], "b": null, "c": true}', [("Content-Type", "application/json")])
        elif path.startswith("/chunked/"):
            self.start_chunked()
            n = int(path.split("/")[2])
            while n:
                self.chunk(b"x" * min(n, 1000))
                n -= min(n, 1000)
            self.wfile.write(b"0\r\n\r\n")
        elif path == "/flood":
            self.flood()
        elif path == "/flooded":
            for _ in range(200):
                if Handler.flooded is not None:
                    break
                time.sleep(0.01)
            self.send(200, str(Handler.flooded).encode())
        elif path.startswith("/declare/"):
            self.send_response(200)
            self.send_header("Content-Length", path.split("/")[2])
            self.end_headers()
            self.close_connection = True
            time.sleep(3)
        elif path.startswith("/gzip-zeros/"):
            self.send(200, gzip.compress(bytes(int(path.split("/")[2]))), [("Content-Encoding", "gzip")])
        elif path == "/not-modified":
            self.send_response(304)
            self.send_header("Content-Length", "1000000")
            self.end_headers()
        elif path.startswith("/big-redirect/"):
            self.send(302, b"x" * int(path.split("/")[2]), [("Location", "/redirect/0")])
        elif path == "/client-port":
            self.send(200, str(self.client_address[1]).encode())
        else:
            self.send(404, b"not found")

    do_GET = do_POST = do_PUT = do_PATCH = do_DELETE = do_HEAD = do_OPTIONS = handle_any


class Server(socketserver.ThreadingMixIn, HTTPServer):
    daemon_threads = True
    request_queue_size = 1024

    def handle_error(self, request, client_address):
        pass  # clients that hang up (the tests' timeouts) are expected


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    server = Server(("127.0.0.1", port), Handler)
    print(server.server_address[1], flush=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    sys.stdin.read()  # until the parent closes our stdin
    server.shutdown()


if __name__ == "__main__":
    main()
