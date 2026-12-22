"""Compare pyish's subprocess with CPython's. Usage: check_subprocess.py <subprocess_harness>

The harness starts a list of children and prints how each ended (exit code, output, or the
exception and its message). The same children, started by Python here, must end the same."""
import os
import subprocess
import sys
import tempfile
from subprocess import DEVNULL, PIPE, STDOUT, Popen


def code(args, **options):
    return str(Popen(args, **options).wait())


def output(args, **options):
    p = Popen(args, stdout=PIPE, **options)
    text = p.stdout.read()
    p.stdout.close()
    return f"{text!r} {p.wait()}"


def timeout():
    q = Popen(["sleep", "30"])
    try:
        q.wait(0.05)
    except subprocess.TimeoutExpired as e:
        message = str(e)
    q.terminate()
    return message + " " + str(q.wait())


def cases(d):
    return {
        "exit": lambda: code(["sh", "-c", "exit 7"]),
        "signal": lambda: code(["sh", "-c", "kill -9 $$"]),
        "missing": lambda: code(["no-such-program-here"]),
        "missing-path": lambda: code(["/no/such/program"]),
        "missing-cwd": lambda: code(["true"], cwd="/no/such/dir"),
        "cwd-is-file": lambda: code(["true"], cwd=d + "/noexec"),
        "missing-in-cwd": lambda: code(["./nothing"], cwd=d),
        "noexec": lambda: code([d + "/noexec"]),
        "noexec-in-path": lambda: code(["noexec"], env={"PATH": d}),
        "no-interpreter": lambda: code([d + "/script"]),
        "directory": lambda: code([d]),
        "empty": lambda: code([]),
        "null": lambda: code(["a\0b"]),
        "env-name": lambda: code(["true"], env={"A=B": "1"}),
        "stdout-misused": lambda: code(["true"], stdout=STDOUT),
        "bad-fd": lambda: code(["true"], stdout=987),
        "cwd": lambda: output(["pwd", "-P"], cwd=d + "/sub"),
        "relative-to-cwd": lambda: output(["./tool", "x"], cwd=d + "/sub"),
        "path-of-env": lambda: output(["tool", "y"], env={"PATH": f"{d}/none:{d}/sub"}),
        "path-relative-to-cwd": lambda: output(["tool", "z"], env={"PATH": "sub"}, cwd=d),
        "env": lambda: output(["/usr/bin/env"], env={"A": "1", "B": "two words"}),
        "env-empty": lambda: output(["/usr/bin/env"], env={}),
        "stderr-to-stdout": lambda: output(["sh", "-c", "echo a; echo b >&2; echo c"], stderr=STDOUT),
        "devnull": lambda: output(["cat"], stdin=DEVNULL),
        "argv": lambda: output(["sh", "-c", "printf '[%s]' \"$@\"", "sh", "a b", "", "*", "é"]),
        "timeout": timeout,
    }


def main():
    with tempfile.TemporaryDirectory() as d:
        os.mkdir(d + "/sub")
        for name, text, mode in (("sub/tool", '#!/bin/sh\necho "tool $1"\n', 0o755),
                                 ("noexec", "#!/bin/sh\n", 0o644), ("script", "echo script\n", 0o755)):
            with open(f"{d}/{name}", "w") as f:
                f.write(text)
            os.chmod(f"{d}/{name}", mode)
        run = subprocess.run([sys.argv[1], d], capture_output=True, text=True)
        if run.returncode:
            print(run.stdout, run.stderr)
            return 1
        got = dict(line.split(" ", 1) for line in run.stdout.splitlines())
        want = {}
        for name, case in cases(d).items():
            try:
                want[name] = case()
            except Exception as e:
                want[name] = f"{type(e).__name__}: {e}"
    differ = [name for name in {**want, **got} if want.get(name) != got.get(name)]
    for name in differ:
        print(f"{name}\n  python: {want.get(name)}\n  pyish:  {got.get(name)}")
    print(f"{len(want)} cases, {len(differ)} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
