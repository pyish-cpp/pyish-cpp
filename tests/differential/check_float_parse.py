"""Compare pyish's float(str) with Python's. Usage: check_float_parse.py <float_parse_harness>

Chosen texts (signs, points, exponents, underscores, inf and nan, whitespace and digits of
other scripts, hex floats, overflow and underflow, halfway cases); the repr of random doubles
and those with digits added or changed; literals put together at random from the grammar's
parts, valid and not; and random mutations of valid literals. The value must be the same
double (the same sign for nan), and a ValueError must have Python's message. Exits 77
(skipped) if this Python's Unicode version is not the tables' (16.0.0), since the decimal
digits and whitespace then differ."""
import math
import random
import struct
import subprocess
import sys
import unicodedata

if unicodedata.unidata_version != "16.0.0":
    print(f"skipped: Python's Unicode is {unicodedata.unidata_version}, the tables' 16.0.0")
    sys.exit(77)

CHOSEN = [
    "0", "1", "-1", "+1", "1.5", ".5", "5.", "+.5", "-.5", ".", "+", "-", "", " ", "  ", "+-1", "--1", "1e5", "1E5",
    "1e+5", "1e-5", "1e", "1e+", "1e-", "e5", ".e5", "1.e5", "1.5e", "1d5", "00012", "0.0", "-0.0", "-0", "1 2", "+ 1",
    "1,5", "0x10", "0x1p3", "0x1.8p1", "1f", "1.0f", "1L", "inf", "INF", "Inf", "-inf", "+inf", "infinity", "InFiNiTy",
    "-Infinity", "infinit", "infinityy", "in", "i", "nan", "NaN", "-nan", "+NAN", "nan(123)", "nann", "na", " nan ",
    "-InF", "inf ", " inf", "i nf", "1_000", "1_000.5_0e1_0", "1__0", "_1", "1_", "1_.5", "1._5", "1e1_0", "1e5_",
    "1_e5", "1e_5", "-_1", "infinity_", "in_f", "n_an", "_", "1_0_0", "0_0", "1e0_0",
    "\x1c1", "1\x00", "\x001", "1\x1f", "\x7f1", "1\x7f", "\n1\t", "\x0b1\x0c", "\r1\r\n", "\xa01", "\x851",
    "1\x85", "  1 ", " 1", "　1　", "  1  ", "1​", "﻿1",
    "１２.５", "١٢٣", "١٢٣ foo", "٣_٣", "١e٢",
    "١.٥e-٢", "1٠", "\U0001d7d9\U0001d7da.\U0001d7db", "٫5", "−1", "\xe9", "1\xe9",
    "\xb2", "½", "①", "一", "१२३", "-๑๒e๓", "\U0001e950\U0001e951",
    "1" + "0" * 400, "-1" + "0" * 400, "1e-400", "-1e-400", "1e1000", "-1e1000", "1e308", "1e309", "1.7976931348623157e308",
    "1.7976931348623158e308", "1.7976931348623159e308", "179769313486231580793728971405303415079934132710037826936173778980444968292764750946649017977587207096330286416692887910946555547851940402630657488671505820681908902000708383676273854845817711531764475730270069855571366959622842914819860834936475292719074168444365510704342711559699508093042880177904174497791.9999999999999999999999999999999999999999999999999999999999999999999999",
    "179769313486231580793728971405303415079934132710037826936173778980444968292764750946649017977587207096330286416692887910946555547851940402630657488671505820681908902000708383676273854845817711531764475730270069855571366959622842914819860834936475292719074168444365510704342711559699508093042880177904174497792",
    "4.9e-324", "5e-324", "2.4703282292062328e-324", "2.4703282292062327e-324", "2.47032822920623272e-324",
    "2.2250738585072014e-308", "2.2250738585072011e-308", "2.2250738585072012e-308", "2.225073858507201136057409796709131975934819546351645648023426109724822222021076945516529523908135087914149158913039621106870086438694594645527657207407820621743379988141063267329253552286881372149012981122451451889849057222307285255133155755015914397476397983411801999323962548289017107081850690630666655994938275772572015763062690663332647565300009245888316433037779791869612049497390377829704905051080609940730262937128958950003583799967207254304360284078895771796150945516748243471030702609144621572289880258182545180325707018860872113128079512233426288368622321503775666622503982534335974568884423900265498198385487948292206894721689831099698365846814022854243330660339850886445804001034933970427567186443383770486037861622771738545623065874679014086723327636718751234567890123456789012345678901e-308",
    "9007199254740993", "9007199254740992.5", "9007199254740993.0000000000000000000000001", "1e22", "1e23",
    "8.5e23", "0.1", "0.30000000000000004", "123456789012345678901234567890", "0." + "0" * 400 + "1",
    "1" + "0" * 400 + "e-400", "0e99999999999999999999", "1e99999999999999999999", "1e-99999999999999999999",
    "0.000001e99999999999999999999", "9" * 30 + "e-30", "1.0000000000000002", "1.00000000000000011102230246251565404236316680908203125",
    "1.00000000000000011102230246251565404236316680908203124", "1.00000000000000011102230246251565404236316680908203126",
]

SPACES = [" ", "\t", "\n", "\r", "\x0b", "\x0c", "\x1c", "\x1f", "\x85", "\xa0", " ", " ", " ", " ",
          " ", " ", " ", "　"]
JUNK = ["x", "é", "−", "٫", "²", "½", "\x00", "\x7f", "_", ".", "e", "+", "-", " ", ",", "​"]


def zeros():
    return [c for c in range(0x110000) if unicodedata.decimal(chr(c), None) == 0]


def cases():
    rng = random.Random(64)
    zero_points = zeros()
    out = list(CHOSEN)

    def digits(n, native=0.0):
        text = "".join(rng.choice("0123456789") for _ in range(n))
        if rng.random() < native:
            zero = rng.choice(zero_points)
            text = "".join(chr(zero + int(d)) if rng.random() < 0.8 else d for d in text)
        return text

    def with_underscores(text):
        if rng.random() < 0.15 and len(text) > 1:
            at = rng.randrange(1, len(text))
            return text[:at] + "_" + text[at:]
        return text

    def literal(native=0.2, wrong=0.0):
        sign = rng.choice(["", "", "+", "-"])
        whole = with_underscores(digits(rng.choice([0, 1, 1, 2, 5, 17, 25]), native))
        fraction = ""
        if rng.random() < 0.6:
            fraction = "." + with_underscores(digits(rng.choice([0, 1, 2, 5, 17, 30]), native))
        exponent = ""
        if rng.random() < 0.4:
            exponent = rng.choice("eE") + rng.choice(["", "+", "-"]) + with_underscores(digits(rng.choice([1, 1, 2, 3]), native))
        text = sign + whole + fraction + exponent
        if rng.random() < wrong:
            at = rng.randrange(len(text) + 1)
            text = text[:at] + rng.choice(JUNK) + text[at:]
        if rng.random() < 0.3:
            text = "".join(rng.choice(SPACES) for _ in range(rng.randint(0, 2))) + text + \
                   "".join(rng.choice(SPACES) for _ in range(rng.randint(0, 2)))
        return text

    # Every decimal digit of every script, and every whitespace character, in a number.
    for zero in zero_points:
        out.append("".join(chr(zero + d) for d in range(10)))
        out.append(chr(zero + 1) + "." + chr(zero + 5) + "e" + chr(zero + 2))
    for c in range(0x110000):
        if not 0xD800 <= c < 0xE000 and (chr(c).isspace() or c < 0x100):
            out.append(chr(c) + "1.5" + chr(c))
            out.append("1" + chr(c) + "5")
    for _ in range(40000):
        out.append(literal())
    for _ in range(40000):
        out.append(literal(wrong=1.0))
    # Doubles: their repr, with more digits, with the last digits changed, as long decimals.
    for _ in range(30000):
        value = struct.unpack("<d", struct.pack("<Q", rng.getrandbits(64)))[0]
        if math.isnan(value) or math.isinf(value):
            continue
        text = repr(value)
        out.append(text)
        mantissa, _, exponent = text.partition("e")
        out.append(mantissa + digits(rng.randint(1, 20)) + ("e" + exponent if exponent else ""))
        out.append(f"{value:.{rng.randint(0, 40)}e}")
    for _ in range(5000):
        value = rng.uniform(-1e6, 1e6)
        out.append(f"{value:.{rng.randint(0, 25)}f}")
    # Halfway between two doubles, and a digit either side: the rounding must be exact.
    for _ in range(4000):
        value = struct.unpack("<d", struct.pack("<Q", rng.getrandbits(62)))[0]
        if not 1e-290 < value < 1e290:
            continue
        mantissa, exponent = math.frexp(value)
        halfway = (int(mantissa * 2 ** 53) * 2 + 1)  # times 2**(exponent - 54)
        shift = exponent - 54
        if shift >= 0:
            exact = str(halfway * 2 ** shift)
            out += [exact, exact[:-1] + "0", exact + ".000000000000000000001"]
        elif shift > -300:
            scaled = str(halfway * 5 ** -shift)  # halfway * 2**shift == scaled * 10**shift
            out += [f"{scaled}e{shift}", f"{scaled}1e{shift - 1}", f"{scaled[:-1]}4e{shift}"]
    return out


def expected(text):
    try:
        value = float(text)
    except ValueError as e:
        return "ValueError " + str(e).encode("utf-8", "surrogatepass").hex()
    if math.isnan(value):
        return "nan-" if math.copysign(1.0, value) < 0 else "nan+"
    return struct.pack(">d", value).hex()


def main():
    texts = cases()
    request = "".join(text.encode().hex() + "\n" for text in texts)
    result = subprocess.run([sys.argv[1]], input=request, capture_output=True, text=True)
    if result.returncode:
        print(result.stderr)
        return 1
    got = result.stdout.split("\n")
    differ = raised = 0
    for text, line in zip(texts, got):
        want = expected(text)
        raised += want.startswith("ValueError")
        if line != want:
            differ += 1
            if differ <= 25:
                def shown(s):
                    return bytes.fromhex(s[11:]).decode("utf-8", "replace") if s.startswith("ValueError ") else s
                print(f"float({ascii(text) if len(text) < 80 else ascii(text[:80]) + '...'})\n  python: {shown(want)}\n  pyish:  {shown(line)}")
    if len(got) - 1 != len(texts):
        print(f"harness printed {len(got) - 1} lines for {len(texts)} cases")
        differ += 1
    print(f"{len(texts)} texts ({raised} raise ValueError), {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
