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
"""
import gzip
import json
import socketserver
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, urlsplit


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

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
