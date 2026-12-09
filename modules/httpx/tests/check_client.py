"""Compare pyish's httpx.Client with httpx's on real requests. Usage: check_client.py <client_harness>

Needs a Python with httpx installed. Starts tests/server.py, sends each scenario through
httpx.Client and through client_harness (pyish), and compares the responses (status, reason,
version, headers but Date and Server, text, encoding, history, next_request) and what the
server received (/echo: method, path, headers, body), or the exception class. The User-Agent
header differs by design (python-httpx/... and pyish-httpx/...) and is left out, and so is the
place of the Cookie header: curl's cookie engine, which keeps a Client's cookies, sends it
straight after Host, where httpx sends it last."""
import json
import os
import subprocess
import sys
import warnings

import httpx

HERE = os.path.dirname(os.path.abspath(__file__))

SCENARIOS = [
    ("GET", "/echo", {}),
    ("GET", "/echo?a=1&b=two", {}),
    ("GET", "/echo?a=1", {"params": {"b": "x y", "c": True, "n": 3}}),
    ("GET", "/echo", {"params": {"list": ["a", "b"], "none": None}}),
    ("GET", "/echo", {"headers": [["X-Custom", "v"], ["accept", "text/html"], ["X-Empty", ""]]}),
    ("GET", "/echo", {"headers": [["Host", "override.example"]]}),
    ("GET", "/echo", {"headers": [["User-Agent", "mine/1.0"]]}),
    ("POST", "/echo", {"json": {"a": [1, 2.5, None, True], "é": "ü"}}),
    ("POST", "/echo", {"json": []}),
    ("POST", "/echo", {"content": "plain body"}),
    ("POST", "/echo", {"content": ""}),
    ("POST", "/echo", {"data": {"a": "1 2", "b": ["x", "y"], "c": False}}),
    ("POST", "/echo", {}),
    ("PUT", "/echo", {"json": {"k": "v"}}),
    ("PATCH", "/echo", {"data": {"k": "v"}}),
    ("DELETE", "/echo", {}),
    ("OPTIONS", "/echo", {}),
    ("HEAD", "/bytes/10", {}),
    ("GET", "/echo", {"json": {"get": "body"}}),
    ("GET", "/echo", {"auth": ["user", "pa:ss"]}),
    ("GET", "/echo", {"cookies": {"a": "1", "b": "2"}}),
    ("GET", "/status/204", {}),
    ("GET", "/status/404", {}),
    ("GET", "/status/500", {}),
    ("GET", "/status/301?location=/echo", {}),
    ("GET", "/status/301?location=/echo", {"follow": True}),
    ("POST", "/status/301?location=/echo", {"content": "x", "follow": True}),
    ("POST", "/status/302?location=/echo", {"json": {"a": 1}, "follow": True}),
    ("POST", "/status/303?location=/echo", {"data": {"a": "1"}, "follow": True}),
    ("POST", "/status/307?location=/echo", {"data": {"a": "1"}, "follow": True}),
    ("PUT", "/status/308?location=/echo", {"content": "keep", "follow": True}),
    ("HEAD", "/status/303?location=/echo", {"follow": True}),
    ("GET", "/redirect/3", {"follow": True}),
    ("GET", "/redirect/3", {}),
    ("GET", "/redirect/25", {"follow": True}),
    ("GET", "/redirect-to?url=/echo%23frag", {"follow": True}),
    ("GET", "/redirect-to?url=//127.0.0.1:{port}/echo", {"follow": True}),
    ("GET", "/redirect-to?url=http://localhost:{port}/echo", {"follow": True, "auth": ["u", "p"]}),
    ("GET", "/redirect-to?url=http://[::1", {"follow": True}),
    ("GET", "/status/302", {"follow": True}),
    ("GET", "/reason", {}),
    ("GET", "/json", {}),
    ("GET", "/gzip", {}),
    ("GET", "/charset/latin-1", {}),
    ("GET", "/charset/cp1252", {}),
    ("GET", "/charset/utf-8", {}),
    ("GET", "/link", {}),
    ("GET", "/bytes/70000", {}),
    ("GET", "/delay/1", {"timeout": 0.2}),
    ("GET", "/close", {}),
    ("GET", "http://127.0.0.1:1/", {}),
    ("GET", "ftp://example.com/", {}),
    ("GET", "/a b/é?x=y z#frag", {}),
    ("GET", "/%2e%2e/echo", {}),
]


def describe(r):
    headers = [[k, v] for k, v in r.headers.multi_items() if k not in ("date", "server")]
    return {
        "status": r.status_code, "reason": r.reason_phrase, "version": r.http_version, "url": str(r.url),
        "headers": headers, "text": r.text, "encoding": r.encoding,
        "history": [[h.status_code, str(h.url)] for h in r.history],
        "next": [r.next_request.method, str(r.next_request.url)] if r.next_request else None,
        "is_redirect": r.is_redirect, "repr": repr(r),
    }


def normalize(result):
    """What the server saw, without the User-Agent; the rest as is."""
    if "text" in result and result.get("headers") and ["content-type", "application/json"] in result["headers"]:
        # An echo's length depends on the User-Agent it echoes.
        result = dict(result, headers=[h for h in result["headers"] if h[0] != "content-length"])
        try:
            echo = json.loads(result["text"])
        except ValueError:
            return result
        if isinstance(echo, dict) and "headers" in echo:
            others = [h for h in echo["headers"] if h[0].lower() not in ("user-agent", "cookie")]
            cookies = [h for h in echo["headers"] if h[0].lower() == "cookie"]
            echo["headers"] = others + cookies
            result = dict(result, text=echo)
    return result


def expected(client, method, path, options):
    kwargs = {}
    if "params" in options:
        kwargs["params"] = options["params"]
    if "headers" in options:
        kwargs["headers"] = options["headers"]
    for key in ("json", "content", "data", "cookies"):
        if key in options:
            kwargs[key] = options[key]
    if "follow" in options:
        kwargs["follow_redirects"] = options["follow"]
    if "auth" in options:
        kwargs["auth"] = tuple(options["auth"])
    if "timeout" in options:
        kwargs["timeout"] = options["timeout"]
    try:
        return describe(client.request(method, path, **kwargs))
    except httpx.HTTPError as e:
        return {"error": type(e).__name__}
    except httpx.InvalidURL:
        return {"error": "InvalidURL"}


def main():
    warnings.simplefilter("ignore", DeprecationWarning)  # per-request cookies=
    server = subprocess.Popen([sys.executable, "-I", os.path.join(HERE, "server.py")], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, text=True)
    port = int(server.stdout.readline())
    base = f"http://127.0.0.1:{port}"
    scenarios = [(m, p.replace("{port}", str(port)), o) for m, p, o in SCENARIOS]
    harness = subprocess.Popen([sys.argv[1], base], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    differ = 0
    with httpx.Client(base_url=base) as client:
        for method, path, options in scenarios:
            harness.stdin.write(f"{method}\t{path}\t{json.dumps(options)}\n")
            harness.stdin.flush()
            mine = normalize(json.loads(harness.stdout.readline()))
            want = normalize(expected(client, method, path, options))
            if mine != want:
                differ += 1
                print(f"{method} {path} {options}")
                for key in sorted(set(mine) | set(want)):
                    if mine.get(key) != want.get(key):
                        print(f"  {key}:\n    httpx: {want.get(key)!r}\n    pyish: {mine.get(key)!r}")
    harness.stdin.close()
    harness.wait()
    server.stdin.close()
    server.wait()
    print(f"{len(scenarios)} scenarios, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
