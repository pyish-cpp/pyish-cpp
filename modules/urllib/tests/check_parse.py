"""Compare pyish's urllib.parse with Python's. Usage: check_parse.py <urllib_harness>

Curated URLs (RFC 3986's resolution examples, IPv6 hosts, odd ports, credentials, control
characters, non-ASCII netlocs), then random URLs built from the pieces that matter to the
parser, through urlsplit, urlparse (with the netloc attributes), urlunsplit, urljoin,
urldefrag, quote, unquote, parse_qsl and urlencode. Prints the differences; exits 1 if any."""
import random
import subprocess
import sys
import urllib.parse as up


def show(fn):
    try:
        return fn()
    except ValueError as e:
        return f"EXC:ValueError: {e}"
    except TypeError as e:
        return f"EXC:TypeError: {e}"


def attrs(r):
    out = ""
    for name in ("username", "password", "hostname", "port"):
        try:
            value = getattr(r, name)
            out += f" {name}={value!r}"
        except ValueError as e:
            out += f" {name}=EXC:ValueError: {e}"
    try:
        out += f" geturl={r.geturl()!r}"
    except ValueError as e:
        out += f" geturl=EXC:ValueError: {e}"
    return out


def expected(op, args):
    if op == "urlsplit":
        return show(lambda: repr(r := up.urlsplit(args[0], args[1], args[2] == "1")) + attrs(r))
    if op == "urlparse":
        return show(lambda: repr(r := up.urlparse(args[0], args[1], args[2] == "1")) + attrs(r))
    if op == "urlunsplit":
        return show(lambda: repr(up.urlunsplit(args)))
    if op == "urlunparse":
        return show(lambda: repr(up.urlunparse(args)))
    if op == "urljoin":
        return show(lambda: repr(up.urljoin(args[0], args[1], args[2] == "1")))
    if op == "urldefrag":
        return show(lambda: repr(up.urldefrag(args[0])))
    if op == "quote":
        return show(lambda: repr(up.quote(args[0], args[1])))
    if op == "quote_plus":
        return show(lambda: repr(up.quote_plus(args[0], args[1])))
    if op == "quote_bytes":
        return show(lambda: repr(up.quote(args[0].encode("utf-8", "surrogateescape"), args[1])))
    if op == "unquote":
        return show(lambda: repr(up.unquote(args[0])))
    if op == "unquote_plus":
        return show(lambda: repr(up.unquote_plus(args[0])))
    if op == "unquote_to_bytes":
        return show(lambda: repr(up.unquote_to_bytes(args[0])))
    if op == "parse_qsl":
        return show(lambda: repr(up.parse_qsl(args[0], args[1] == "1", args[2] == "1", separator=args[3])))
    if op == "parse_qs":
        return show(lambda: repr(up.parse_qs(args[0], args[1] == "1")))
    if op == "urlencode":
        pairs = [(args[i], int(args[i + 1][1:]) if args[i + 1].startswith("#") else args[i + 1])
                 for i in range(0, len(args) - 1, 2)]
        return show(lambda: repr(up.urlencode(pairs)))
    if op == "urlencode_doseq":
        d = {args[0]: list(args[1:]), "one": "x y"}
        return show(lambda: repr(up.urlencode(d, doseq=True)) + " " +
                    repr(up.urlencode(d, doseq=True, safe="/", quote_via=up.quote)))
    if op == "ip":
        import ipaddress
        def ok(cls):
            try:
                cls(args[0])
                return True
            except ValueError:
                return False
        return ("4" if ok(ipaddress.IPv4Address) else "-") + ("6" if ok(ipaddress.IPv6Address) else "-")
    raise ValueError(op)


CURATED_URLS = [
    "", "http://example.com", "HTTP://Example.COM:80/a/b?q=1#f", "https://user:pw@host:8080/p;x?y#z",
    "//netloc/path", "/path/only", "path/only", "mailto:someone@example.com", "file:///etc/hosts",
    "http://[::1]:8080/", "http://[::1", "http://::1]/", "http://[fe80::1%25eth0]/", "http://[v1.fe]/",
    "http://[v1.]/", "http://[1.2.3.4]/", "http://[zz::1]/", "http://u@[::1]x/", "http://[::1]x/",
    "http://a:b@c:d@e/", "http://host:/", "http://host:abc/", "http://host:99999/", "http://host:0080/",
    "http://host:-1/", "http://host:١٢/", "  \t http://host/pa\tth\n?q\r=1", "\x00\x01http://x/",
    "http://ex\uff0fample.com/", "http://ex\u2100ample.com/", "http://exämple.com/", "http://EXÄMPLE.com/",
    "http://[::1]:80@x/", "HtTp://x", "1http://x", "a1+.-b://x", "a_b://x", ":x", "http:", "http:/",
    "http://", "http:///", "http://x?#", "http://x#?", "http://x/a?b?c#d#e", "x://y;z/a;b",
    "http://x/a;b/c;d", "sip:user@host;param", "tel:+1-555;ext=1", "//[::1]", "http://[]/",
    "http://[::ffff:1.2.3.4]/", "http://[::ffff:1.2.3.04]/", "http://[1:2:3:4:5:6:7:8:9]/",
    "http://[1::2::3]/", "http://[::]/", "http://[:1]/", "http://[1:]/", "http://[%25x]/",
    "http://[Fe80::1%Eth0]:8/", "http://User@HOST/",
]

JOIN_BASE = "http://a/b/c/d;p?q"
RFC_REFS = ["g:h", "g", "./g", "g/", "/g", "//g", "?y", "g?y", "#s", "g#s", "g?y#s", ";x", "g;x", "g;x?y#s",
            "", ".", "./", "..", "../", "../g", "../..", "../../", "../../g", "../../../g", "../../../../g",
            "/./g", "/../g", "g.", ".g", "g..", "..g", "./../g", "./g/.", "g/./h", "g/../h", "g;x=1/./y",
            "g;x=1/../y", "g?y/./x", "g?y/../x", "g#s/./x", "g#s/../x", "http:g", "https:g", "//x/../y",
            "a//b", "a/./b/../../c", "?", "#", "ftp://other/x", "mailto:x", "svn+ssh://h/p", "x:y"]


def random_url(rng):
    pieces = ["http", "https", "ftp", "mailto", "x", "HTTP", "svn+ssh", ":", "//", "/", "?", "#", "@", ":", "[",
              "]", "::1", "1.2.3.4", "v1.a", ".", "..", "%", "%41", "%zz", "%e9", "+", " ", "\t", "\n", "é",
              "\uff0f", ";", "=", "&", "a", "b", "host", "user", "pw", "80", "8080", "65536", "%25", "\x01", "ü"]
    return "".join(rng.choice(pieces) for _ in range(rng.randint(0, 10)))


def random_query(rng):
    pieces = ["a", "b", "=", "&", ";", "+", "%20", "%", "%e9", "%C3%A9", "é", " ", "==", "&&", "%2B", "x", "%ff"]
    return "".join(rng.choice(pieces) for _ in range(rng.randint(0, 8)))


def cases():
    out = []
    rng = random.Random(4)
    urls = CURATED_URLS + [random_url(rng) for _ in range(3000)]
    for u in urls:
        for scheme in ("", "https"):
            out.append(("urlsplit", [u, scheme, "1"]))
            out.append(("urlparse", [u, scheme, "1"]))
        out.append(("urlsplit", [u, "", "0"]))
        out.append(("urldefrag", [u]))
        out.append(("urljoin", [JOIN_BASE, u, "1"]))
        out.append(("urljoin", [u, "../x?y", "1"]))
        out.append(("quote", [u, "/"]))
        out.append(("quote_plus", [u, ""]))
        out.append(("quote", [u, ":/@"]))
        out.append(("unquote", [u]))
        out.append(("unquote_plus", [u]))
        out.append(("unquote_to_bytes", [u]))
    for ref in RFC_REFS:
        out.append(("urljoin", [JOIN_BASE, ref, "1"]))
        out.append(("urljoin", [JOIN_BASE, ref, "0"]))
        out.append(("urljoin", ["http://a/b/c/", ref, "1"]))
        out.append(("urljoin", ["http://a", ref, "1"]))
        out.append(("urljoin", ["file:///x/y", ref, "1"]))
        out.append(("urljoin", ["mailto:x@y", ref, "1"]))
        out.append(("urljoin", ["a/b/c", ref, "1"]))
    for parts in [("http", "x", "/p", "q", "f"), ("http", "", "p", "", ""), ("", "", "//p", "", ""),
                  ("mailto", "", "a@b", "", ""), ("http", "", "", "", ""), ("", "n", "p", "", ""),
                  ("file", "", "/etc", "", ""), ("x", "", "", "q", "f"), ("http", "", "//a", "", "")]:
        out.append(("urlunsplit", list(parts)))
        out.append(("urlunparse", [parts[0], parts[1], parts[2], "pa", parts[3], parts[4]]))
        out.append(("urlunparse", [parts[0], parts[1], parts[2], "", parts[3], parts[4]]))
    for _ in range(1500):
        q = random_query(rng)
        for keep in ("0", "1"):
            for strict in ("0", "1"):
                out.append(("parse_qsl", [q, keep, strict, "&"]))
            out.append(("parse_qs", [q, keep]))
        out.append(("parse_qsl", [q, "1", "0", ";"]))
        out.append(("parse_qsl", [q, "1", "0", "=&"]))
    out.append(("parse_qsl", ["a=1", "0", "0", ""]))
    for s in ["", "abc", "a b", "a+b", "a/b?c", "~_.-", "é", "日本", "\x00\x7f", "%41", "a b/c", " "]:
        for safe in ["", "/", " ", "é/", "%"]:
            out.append(("quote", [s, safe]))
            out.append(("quote_plus", [s, safe]))
            out.append(("quote_bytes", [s, safe]))
    out.append(("urlencode", ["a", "1", "b c", "d&e", "é", "x/y"]))
    out.append(("urlencode", ["n", "#42", "neg", "#-7"]))
    out.append(("urlencode", []))
    out.append(("urlencode_doseq", ["k", "a", "b c", "/"]))
    out.append(("urlencode_doseq", ["k"]))
    for ip in ["1.2.3.4", "01.2.3.4", "1.2.3", "256.1.1.1", "1.2.3.4.5", "::", "::1", "1::", "1:2:3:4:5:6:7:8",
               "1:2:3:4:5:6:7::", "::2:3:4:5:6:7:8", "1:2:3:4:5:6:7:8:9", ":1:2:3:4:5:6:7", "1::2::3",
               "::ffff:1.2.3.4", "::1.2.3.4", "1:2:3:4:5:6:1.2.3.4", "1:2:3:4:5:6:7:1.2.3.4", "fe80::1%eth0",
               "fe80::1%", "fe80::1%a%b", "12345::", "g::1", "", "1.2.3.4%x", ":::", "1:::2", "::1:", ":1::"]:
        out.append(("ip", [ip]))
    return out


def main():
    harness = sys.argv[1]
    all_cases = cases()
    lines = []
    for op, args in all_cases:
        lines.append("\t".join([op] + [a.encode("utf-8", "surrogateescape").hex() for a in args]))
    result = subprocess.run([harness], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if result.returncode != 0:
        print(result.stderr)
        print("harness failed with", result.returncode)
        return 1
    got = result.stdout.split("\n")
    differ = 0
    for (op, args), line in zip(all_cases, got):
        mine = bytes.fromhex(line).decode("utf-8", "replace")
        want = expected(op, args)
        if mine != want:
            differ += 1
            if differ <= 40:
                print(f"{op}{args!r}\n  python: {want}\n  pyish:  {mine}")
    print(f"{len(all_cases)} cases, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
