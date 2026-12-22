"""Compare pyish's Future with CPython's. Usage: check_futures.py <futures_harness>

Random sequences of calls on a Future: what each returns or raises, and the callbacks it runs,
must be the same."""
import itertools
import logging
import random
import subprocess
import sys
from concurrent.futures import Future

CALLS = ["cancel", "start", "done", "running", "cancelled", "result", "exception", "set_result",
         "set_exception", "callback"]


def run(names):
    f = Future()
    numbers = itertools.count(1)
    called = []
    out = ""

    def call(name):
        if name == "start":
            return f.set_running_or_notify_cancel()
        if name in ("result", "exception"):
            value = getattr(f, name)(0)
            return "set" if name == "exception" and value else value
        if name == "set_result":
            # The number is used only if it is set, as in the harness.
            if f.done():
                return f.set_result(0)
            return f.set_result(next(numbers))
        if name == "set_exception":
            return f.set_exception(KeyError("k"))
        if name == "callback":
            number = next(numbers)
            return f.add_done_callback(lambda done: called.append(f"<{number}>" if done is f and done.done() else "?"))
        return getattr(f, name)()

    for name in names:
        try:
            result = str(call(name))
        except Exception as e:
            result = type(e).__name__
            if result == "InvalidStateError":
                result += " " + str(e).split(":")[0]
            elif result == "RuntimeError":
                result += " " + str(e)
        out += result + "".join(called) + ";"
        called.clear()
    return out


def main():
    logging.disable(logging.CRITICAL)
    rng = random.Random(3)
    cases = [list(c) for n in (1, 2, 3) for c in itertools.product(CALLS, repeat=n)]
    cases += [rng.choices(CALLS, k=rng.randint(4, 14)) for _ in range(20000)]
    done = subprocess.run([sys.argv[1]], input="".join(" ".join(c) + "\n" for c in cases), capture_output=True, text=True)
    got = done.stdout.splitlines()
    differ = abs(len(cases) - len(got)) + (done.returncode != 0)
    for case, line in zip(cases, got):
        want = run(case)
        if line != want:
            differ += 1
            if differ <= 10:
                print(f"{' '.join(case)}\n  python: {want}\n  pyish:  {line}")
    print(f"{len(cases)} sequences, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
