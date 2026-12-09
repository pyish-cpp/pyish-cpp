"""Compare pyish's httpx.URL and QueryParams with httpx's. Usage: check_urls.py <url_harness>

Needs a Python with httpx installed. Curated URLs (IDNA hosts, IPv4/IPv6, ports, credentials,
dot segments, unsafe characters, control characters) and random ones built from the pieces
that matter to httpx's parser, through URL(), every property, join(), copy_with() and
QueryParams. Prints the differences; exits 1 if any."""
import random
import subprocess
import sys

import httpx


def guard(fn):
    try:
        return fn()
    except httpx.InvalidURL as e:
        return f"EXC:InvalidURL: {e}"
    except UnicodeError as e:  # idna.IDNAError, from URL.host
        return f"EXC:UnicodeError: {e}"
    except ValueError as e:
        return f"EXC:ValueError: {e}"


def describe(u):
    return (f"{u!r} str={str(u)!r} scheme={u.scheme!r} userinfo={u.userinfo!r}"
            f" username={guard(lambda: repr(u.username))} password={guard(lambda: repr(u.password))}"
            f" host={guard(lambda: repr(u.host))} raw_host={u.raw_host!r} port={u.port!r} netloc={u.netloc!r}"
            f" path={u.path!r} query={u.query!r} raw_path={u.raw_path!r} fragment={u.fragment!r}"
            f" absolute={u.is_absolute_url} params={u.params!r}")


def expected(op, a):
    if op == "url":
        return guard(lambda: describe(httpx.URL(a[0])))
    if op == "join":
        return guard(lambda: describe(httpx.URL(a[0]).join(httpx.URL(a[1]))))
    if op == "copy":
        value = int(a[2]) if a[1] == "port" else a[2].encode() if a[1] in ("query", "raw_path", "netloc") else a[2]
        return guard(lambda: describe(httpx.URL(a[0]).copy_with(**{a[1]: value})))
    if op == "params":
        def run():
            q = httpx.QueryParams(a[0])
            out = f"{q!r} len={len(q)}"
            for k, v in q.multi_items():
                out += f" {k!r}={v!r}"
            return out + f" merged={q.merge(httpx.QueryParams(a[1]))!r}"
        return guard(run)
    raise ValueError(op)


CURATED = [
    "", "http://example.com", "HTTPS://Example.COM:443/A/b?Q=1#F", "http://example.com:80/", "https://ex.com:8443",
    "http://u:p@h/", "http://u%40x:p%3Ay@h/", "http://@h/", "http://:@h/", "http://u:@h/",
    "http://müller.de/", "http://xn--mller-kva.de/", "http://中国.icom.museum", "http://xn--fiqs8s.icom.museum",
    "http://www.xn--mller-kva.de/", "http://ÉXAMPLE.com/", "http://a_b.ü.de/", "http://-x.ü.de/", "http://xn--/",
    "http://xn---bbk.de/", "http://xn--zzzz.de/", "http://ü..de/", "http://ü.de./",
    "http://1.2.3.4/", "http://1.2.3.400/", "http://01.2.3.4/", "http://1.2.3/", "http://[::1]/",
    "http://[::1]:8080/x", "http://[fe80::1%25eth0]/", "http://[zz]/", "http://[::1/", "http://::1/",
    "http://h:/", "http://h:0/", "http://h:65536/", "http://h:-1/", "http://h: 80/", "http://h:8_0/",
    "http://h:+80/", "http://h:abc/", "HTTP://h:80/", "ws://h:80/", "wss://h:443/", "ftp://h:21/",
    "http://h/a/./b/../c/", "http://h/../../x", "http://h/./", "/a/../b", "a/../b", "http://h/%2e%2e/x",
    "http://h/a b<c>\"d`e{f}g|h", "http://h/?a b<c>\"d`e{f}#g h", "http://h/#a b<c>`", "http://h/é?é#é",
    "http://h/%zz%41%", "http://h/\x00", "http://h/\x7f", "http://h/\t", " http://h/", "http://h/ ",
    "//h/p", "/p?q#f", "?q", "#f", "p", ":p", "mailto:a@b.c", "file:///etc/hosts", "data:,hi",
    "http:/p", "http:p", "http://", "http://h?#", "http://h#?", "x://h/p", "HtTpS://H/",
    "http://h/" + "a" * 100, "http://[::ffff:1.2.3.4]/", "http://[1:2:3:4:5:6:7:8]/", "http://[1::2::3]/",
    "http://h\\x/", "http://h%41/", "http://h!$&'()*+,;=/", "http://h\"`{}|/",
]


def random_url(rng):
    pieces = ["http", "https", "HTTP", "ftp", "x", ":", "//", "/", "?", "#", "@", "[", "]", "::1", "1.2.3.4",
              ".", "..", "%", "%41", "%zz", "+", " ", "é", "ü.de", "xn--", "=", "&", "a", "b", "host", "80",
              "8080", "user", "pw", "<", ">", "\"", "`", "{", "}", "|", "\\", "^", "~", "'"]
    return "".join(rng.choice(pieces) for _ in range(rng.randint(0, 9)))


def cases():
    rng = random.Random(7)
    urls = CURATED + [random_url(rng) for _ in range(4000)]
    out = []
    for u in urls:
        out.append(("url", [u]))
    for base in ["http://h/a/b/c?q#f", "https://h:8443/a/", "http://u:p@h/x"]:
        for ref in ["", "x", "./x", "../x", "/x", "//g/x", "?y", "#z", "http://other/", "../../../x", "x?a#b",
                    "mailto:x", ":x"] + [random_url(rng) for _ in range(150)]:
            out.append(("join", [base, ref]))
    for base in ["http://h/p?q=1#f", "https://u:p@h:8443/", "/rel"]:
        for key, values in [("scheme", ["https", "HTTP", "", "1x"]), ("host", ["other", "müller.de", "::1", "a:b", ""]),
                            ("path", ["/x y", "x", "", "/a/../b", "//x"]), ("query", ["a=1", "", "a b"]),
                            ("raw_path", ["/x?y", "/x", "x"]), ("fragment", ["f g", ""]),
                            ("username", ["a@b", ""]), ("password", ["p:w", ""]), ("netloc", ["n:81", "n", "[::1]:9"]),
                            ("port", ["81", "80", "443", "0"])]:
            for v in values:
                out.append(("copy", [base, key, v]))
    for _ in range(1500):
        q = "".join(rng.choice(["a", "b", "=", "&", "+", "%20", "%", "é", ";", "%e9", "x"]) for _ in range(rng.randint(0, 8)))
        out.append(("params", [q, rng.choice(["a=9", "c=1&c=2", "", "b"])]))
    return out


def main():
    all_cases = cases()
    lines = ["\t".join([op] + [x.encode("utf-8").hex() for x in args]) for op, args in all_cases]
    result = subprocess.run([sys.argv[1]], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if result.returncode != 0:
        print(result.stderr)
        print("harness failed with", result.returncode)
        return 1
    differ = 0
    for (op, args), line in zip(all_cases, result.stdout.split("\n")):
        mine = bytes.fromhex(line).decode("utf-8", "replace")
        want = expected(op, args)
        if mine != want:
            differ += 1
            if differ <= 30:
                print(f"{op}{args!r}\n  httpx: {want}\n  pyish: {mine}")
    print(f"{len(all_cases)} cases, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
