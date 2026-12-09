"""Compare pyish's logging with Python's. Usage: check_logging.py <logging_harness>

Each scenario is a list of steps (JSON) run in a fresh process and directory by both the
harness and run_scenario() below; their stdout, stderr and files must match. Python's own
details that C++ has no counterpart for are set aside on the Python side: exceptions are
formatted as their last line (C++ has no traceback), and a "--- Logging error ---" report is
compared by its first line only."""
import json
import os
import subprocess
import sys
import tempfile

STDOUT = {"op": "basicConfig", "level": 10, "stream": "stdout", "format": "%(levelname)s|%(name)s|%(message)s"}


def log(logger, method, msg, *args, **more):
    step = {"op": "log", "logger": logger, "method": method, "msg": msg, "args": [tag(a) for a in args]}
    step.update(more)
    if "extra" in more:
        step["extra"] = tag(more["extra"])
    return step


def tag(v):
    if isinstance(v, bool):
        return {"b": v}
    if v is None:
        return {"n": None}
    if isinstance(v, int):
        return {"i": str(v)}
    if isinstance(v, float):
        return {"f": v}
    if isinstance(v, str):
        return {"s": v}
    if isinstance(v, tuple):
        return {"t": [tag(x) for x in v]}
    if isinstance(v, list):
        return {"l": [tag(x) for x in v]}
    if isinstance(v, dict):
        return {"d": [[tag(k), tag(x)] for k, x in v.items()]}
    raise TypeError(v)


def untag(t):
    (kind, v), = t.items()
    if kind == "i":
        return int(v)
    if kind in "fsbn":
        return v
    if kind == "t":
        return tuple(untag(x) for x in v)
    if kind == "l":
        return [untag(x) for x in v]
    return {untag(k): untag(x) for k, x in v}


SCENARIOS = {
    "module functions configure root on stderr": [
        {"op": "module", "method": "warning", "msg": "hello %s", "args": [tag("world")]},
        {"op": "module", "method": "info", "msg": "hidden"},
        {"op": "module", "method": "error", "msg": "%d%%", "args": [tag(50)]},
    ],
    "lastResort without handlers": [
        log("x", "warning", "no handlers %r", 5),
        log("x", "info", "not shown"),
        log("x.y", "error", "plain message"),
    ],
    "hierarchy, levels and propagation": [
        STDOUT,
        {"op": "setLevel", "logger": "a", "level": 20},
        log("a.b.c", "debug", "dropped"), log("a.b.c", "info", "from %s", "abc"),
        {"op": "setLevel", "logger": "a.b", "level": "DEBUG"},
        log("a.b.c", "debug", "now shown"),
        {"op": "addHandler", "logger": "a.b", "handler": {"class": "stream", "format": "AB:%(message)s"}},
        log("a.b.c", "warning", "twice"),
        {"op": "propagate", "logger": "a.b", "value": False},
        log("a.b.c", "warning", "once"),
        {"op": "show", "logger": "a.b.c"}, {"op": "show", "logger": "a"}, {"op": "show", "logger": ""},
        {"op": "setLevel", "logger": "a", "level": 50}, {"op": "setLevel", "logger": "a.b", "level": 0},
        {"op": "show", "logger": "a.b.c"},
        {"op": "setLevel", "logger": "a", "level": "BOGUS"},
    ],
    "loggers made out of order": [
        STDOUT,
        {"op": "getLogger", "logger": "p.q.r"}, {"op": "getLogger", "logger": "p.q.s"},
        {"op": "setLevel", "logger": "p.q", "level": 40},
        {"op": "show", "logger": "p.q.r"}, log("p.q.r", "warning", "dropped by p.q"), log("p.q.s", "error", "kept"),
        {"op": "child", "logger": "p", "suffix": "q.r"}, {"op": "child", "logger": "", "suffix": "top"},
    ],
    "message arguments": [
        STDOUT,
        log("m", "info", "%s and %r and %5.2f and %x", "s", 7, 3.14159, 255),
        log("m", "info", "%(a)s-%(b)03d", {"a": "x", "b": 4}),
        log("m", "info", "a dict %s", {"k": 1}, "second"),
        log("m", "info", "no args but 100%"), log("m", "info", "empty dict %s", {}),
        # (Not str items: pyish's repr quotes them with double quotes.)
        log("m", "info", "tuple %s", (1, 2)), log("m", "info", "list %s", [1, 2.5]),
        log("m", "info", "too few %s %s", 1),
        log("m", "info", "too many %s", 1, 2),
        log("m", "info", "after the errors"),
    ],
    "formats and extra": [
        {"op": "addHandler", "logger": "f", "handler": {"class": "stream",
            "format": "[%(levelname)-8s] %(name)8s %(levelno)03d %(levelno)r %(message)s %(msg)s %(user)s"}},
        log("f", "warning", "hi %s", "there", extra={"user": "ann"}),
        log("f", "error", "bad extra", extra={"msg": "x"}),
        log("f", "error", "bad extra", extra={"message": "x"}),
        log("f", "error", "missing user"),
        {"op": "formatter", "format": "no fields"},
        {"op": "formatter", "format": "%(message)z"},
        {"op": "formatter", "format": "%(message).s"},
    ],
    "levels and names": [
        STDOUT,
        {"op": "addLevelName", "level": 25, "name": "NOTICE"},
        log("lv", "log", "custom %s", "level", level=25), log("lv", "log", "unnamed", level=33),
        {"op": "levelName", "level": 25}, {"op": "levelName", "level": 26}, {"op": "levelName", "level": 30},
        {"op": "disable", "level": 20},
        log("lv", "info", "disabled"), log("lv", "warning", "still on"),
        {"op": "show", "logger": "lv"},
        {"op": "disable", "level": 0},
        log("lv", "info", "back on"),
    ],
    "handler levels and filters": [
        {"op": "setLevel", "logger": "", "level": 10},
        {"op": "addHandler", "logger": "", "handler": {"class": "stream", "format": "ALL %(name)s %(message)s"}},
        {"op": "addHandler", "logger": "", "handler": {"class": "stream", "level": "ERROR", "format": "ERR %(message)s"}},
        {"op": "addHandler", "logger": "", "handler": {"class": "stream", "filter": "app.db", "format": "DB %(name)s"}},
        log("app.db", "info", "query"), log("app.dbx", "info", "not db"), log("app.db.pool", "error", "pool"),
        {"op": "loggerFilter", "logger": "app", "name": "nothing"},
        log("app", "error", "filtered at the logger"), log("app.web", "error", "child is not filtered"),
    ],
    "exceptions": [
        STDOUT,
        log("e", "error", "failed: %s", "x", exc="boom"),
        log("e", "info", "info with exc", exc="quiet"),
    ],
    "files and rotation": [
        {"op": "basicConfig", "level": 10, "filename": "base.log", "filemode": "w", "format": "%(message)s"},
        {"op": "module", "method": "info", "msg": "to the file %d", "args": [tag(1)]},
        {"op": "addHandler", "logger": "r", "handler": {"class": "rotating", "filename": "rot.log", "maxBytes": 40,
                                                         "backupCount": 2, "format": "%(message)s"}},
    ] + [log("r", "warning", "line %02d of the rotating log", i) for i in range(9)] + [
        {"op": "addHandler", "logger": "w", "handler": {"class": "file", "filename": "w.log", "mode": "w"}},
        log("w", "warning", "é ünïcode"),
        {"op": "basicConfig", "force": True, "stream": "stdout", "format": "forced %(message)s"},
        {"op": "module", "method": "warning", "msg": "after force"},
        {"op": "shutdown"},
    ],
    "formatting time": [
        {"op": "formatRecord", "format": "%(asctime)s %(message)s", "record": tag({"created": 1700000000.123456, "msecs": 123.0, "msg": "m"})},
        {"op": "formatRecord", "format": "%(asctime)s|%(message)s", "datefmt": "%H:%M %d.%m.%Y",
         "record": tag({"created": 1.5, "msecs": 500.0, "msg": "x %s", "args": ("y",)})},
        {"op": "formatRecord", "format": "%(asctime)s", "converter": "gmtime", "nomsec": True, "record": tag({"created": 86399.9})},
        {"op": "formatRecord", "format": "%(created)f %(msecs)d %(levelname)s %(levelno)s %(name)s %(msg)s",
         "record": tag({"created": 12.25, "msecs": 250.0, "levelname": "INFO", "levelno": 20, "name": "n", "msg": "z"})},
        {"op": "formatRecord", "format": "%(message)s %(color)s", "record": tag({"msg": "%(k)s", "args": {"k": "v"}, "color": "red"})},
    ],
    "dictConfig": [
        {"op": "getLogger", "logger": "old"}, {"op": "getLogger", "logger": "keep.child"}, {"op": "getLogger", "logger": "keep"},
        {"op": "dictConfig", "config": {
            "version": 1,
            "formatters": {"brief": {"format": "%(levelname)s:%(message)s"},
                           "full": {"format": "%(name)s %(levelname)s %(message)s", "datefmt": "%H"}},
            "filters": {"only_keep": {"name": "keep"}},
            "handlers": {"out": {"class": "logging.StreamHandler", "formatter": "brief", "stream": "ext://sys.stdout"},
                         "file": {"class": "logging.FileHandler", "filename": "dict.log", "mode": "w", "formatter": "full",
                                  "level": "INFO", "filters": ["only_keep"]},
                         "none": {"class": "logging.NullHandler"}},
            "loggers": {"keep": {"level": "DEBUG", "handlers": ["file"], "propagate": True},
                        "quiet": {"level": 40, "handlers": ["out"], "propagate": False}},
            "root": {"level": "WARNING", "handlers": ["out"]},
        }},
        log("old", "error", "old is disabled"), log("keep", "debug", "debug to root only"),
        log("keep.child", "info", "child kept"), log("quiet", "error", "quiet error"), log("quiet", "warning", "dropped"),
        log("new", "warning", "new loggers work"),
        {"op": "show", "logger": "old"}, {"op": "show", "logger": "keep.child"}, {"op": "show", "logger": "quiet"},
        {"op": "dictConfig", "config": {"version": 1, "incremental": True, "loggers": {"quiet": {"level": "INFO"}},
                                         "handlers": {"file": {"level": "ERROR"}}}},
        log("quiet", "info", "now info"), log("keep", "warning", "file now needs error"),
        {"op": "dictConfig", "config": {"version": 1, "disable_existing_loggers": False,
                                         "handlers": {"o": {"class": "logging.StreamHandler", "stream": "ext://sys.stdout"}},
                                         "root": {"handlers": ["o"], "level": "INFO"}}},
        log("old", "error", "old is still disabled from before"), log("brand.new", "info", "plain format"),
        {"op": "shutdown"},
    ],
    "dictConfig errors": [
        {"op": "dictConfig", "config": {"formatters": {}}},
        {"op": "dictConfig", "config": {"version": 2}},
        {"op": "dictConfig", "config": {"version": 1, "handlers": {"h": {"level": "INFO"}}}},
        {"op": "dictConfig", "config": {"version": 1, "handlers": {"h": {"class": "logging.StreamHandler", "formatter": "nope"}}}},
        {"op": "dictConfig", "config": {"version": 1, "handlers": {"h": {"class": "logging.StreamHandler", "level": "LOUD"}}}},
        {"op": "dictConfig", "config": {"version": 1, "handlers": {"h": {"class": "logging.StreamHandler", "filters": ["f"]}}}},
        {"op": "dictConfig", "config": {"version": 1, "handlers": {"h": {"class": "logging.FileHandler"}}}},
        {"op": "dictConfig", "config": {"version": 1, "handlers": {"h": {"class": "logging.StreamHandler", "colour": "red"}}}},
        {"op": "dictConfig", "config": {"version": 1, "formatters": {"f": {"format": "no fields"}}}},
        {"op": "dictConfig", "config": {"version": 1, "loggers": {"x": {"handlers": ["missing"]}}}},
        {"op": "dictConfig", "config": {"version": 1, "root": {"level": "NOPE"}}},
        {"op": "dictConfig", "config": {"version": 1, "incremental": True, "handlers": {"ghost": {"level": "INFO"}}}},
    ],
    "adapter puts its extra on records": [
        {"op": "basicConfig", "level": 20, "stream": "stdout",
         "format": "%(levelname)s|%(name)s|%(request)s|%(page)s|%(message)s"},
        {"op": "adapter", "logger": "engine", "extra": tag({"request": "r1", "page": 3}),
         "method": "info", "msg": "loaded %s", "args": [tag("x")]},
        {"op": "adapter", "logger": "engine", "extra": tag({"request": "r1", "page": 3}),
         "method": "debug", "msg": "not shown"},
        # Without merge_extra the call's extra is replaced by the adapter's.
        {"op": "adapter", "logger": "engine", "extra": tag({"request": "r1", "page": 3}),
         "method": "warning", "msg": "replaced", "callextra": tag({"page": 9})},
        # With merge_extra the call's extra goes over the adapter's.
        {"op": "adapter", "logger": "engine", "extra": tag({"request": "r1", "page": 3}), "merge": True,
         "method": "warning", "msg": "merged %d", "args": [tag(1)], "callextra": tag({"page": 9})},
        {"op": "adapter", "logger": "engine", "extra": tag({"request": "r2", "page": 4}), "merge": True,
         "method": "error", "msg": "no call extra"},
        {"op": "adapter", "logger": "engine.sub", "merge": True,
         "method": "critical", "msg": "adapter extra None", "callextra": tag({"request": "c", "page": 0})},
        {"op": "adapter", "logger": "engine", "extra": tag({"request": "r3", "page": 5}),
         "method": "log", "level": 25, "msg": "custom level %s", "args": [tag(25)]},
    ],
    "a process() override changes the message": [
        {"op": "basicConfig", "level": 10, "stream": "stdout", "format": "%(levelname)s|%(ctx)s|%(message)s"},
        {"op": "adapter", "kind": "prefix", "logger": "p", "extra": tag({"ctx": "req-7"}),
         "method": "info", "msg": "%s items", "args": [tag(5)]},
        {"op": "adapter", "kind": "prefix", "logger": "p", "extra": tag({"ctx": "req-8"}), "merge": True,
         "method": "debug", "msg": "merged %s/%s", "args": [tag("a"), tag(2)], "callextra": tag({"ctx": "call"})},
    ],
    "exceptions through an adapter": [
        {"op": "basicConfig", "level": 10, "stream": "stdout", "format": "%(levelname)s|%(job)s|%(message)s"},
        {"op": "adapter", "logger": "jobs", "extra": tag({"job": 12}), "method": "exception",
         "msg": "job failed", "exc": "bad input"},
        {"op": "adapter", "logger": "jobs", "extra": tag({"job": 13}), "method": "error",
         "msg": "with exc_info", "exc": "worse input"},
    ],
    "adapters delegate levels to their logger": [
        {"op": "basicConfig", "level": 30, "stream": "stdout", "format": "%(levelname)s|%(message)s"},
        {"op": "adapterShow", "logger": "lvl"},
        {"op": "adapterShow", "logger": "lvl", "setLevel": "DEBUG"},
        {"op": "show", "logger": "lvl"},
        {"op": "adapter", "logger": "lvl", "extra": tag({}), "method": "debug", "msg": "now enabled"},
        {"op": "adapterShow", "logger": "lvl", "setLevel": 40},
        {"op": "adapter", "logger": "lvl", "extra": tag({}), "method": "warning", "msg": "now disabled"},
        {"op": "disable", "level": 40},
        {"op": "adapterShow", "logger": "lvl"},
        {"op": "adapterShow", "logger": "lvl.child"},
    ],
    "an adapter without the field a format needs": [
        {"op": "basicConfig", "level": 10, "stream": "stdout", "format": "%(request)s|%(message)s"},
        {"op": "adapter", "logger": "bare", "method": "info", "msg": "no extra at all"},
        {"op": "adapter", "logger": "bare", "extra": tag({"request": "ok"}), "method": "info", "msg": "fine"},
    ],
}


def run_scenario(steps):
    """Python's side: the same steps as the harness."""
    import logging
    import logging.handlers
    import logging.config
    import time
    import traceback

    logging.Formatter.formatException = lambda self, ei: traceback.format_exception_only(ei[0], ei[1])[-1].rstrip("\n")
    streams = {"stdout": sys.stdout, "stderr": sys.stderr}

    def handler_for(h):
        kind = h["class"]
        if kind == "stream":
            handler = logging.StreamHandler(streams[h.get("stream", "stdout")])
        elif kind == "file":
            handler = logging.FileHandler(h["filename"], h.get("mode", "a"))
        elif kind == "rotating":
            handler = logging.handlers.RotatingFileHandler(h["filename"], "a", h["maxBytes"], h["backupCount"])
        else:
            handler = logging.NullHandler()
        if "format" in h:
            handler.setFormatter(logging.Formatter(h["format"]))
        if "level" in h:
            handler.setLevel(h["level"])
        if "filter" in h:
            handler.addFilter(logging.Filter(h["filter"]))
        return handler

    def run(step):
        op = step["op"]
        if op == "basicConfig":
            kwargs = {k: step[k] for k in ("level", "format", "datefmt", "filename", "filemode", "force") if k in step}
            if "stream" in step:
                kwargs["stream"] = streams[step["stream"]]
            logging.basicConfig(**kwargs)
        elif op == "dictConfig":
            logging.config.dictConfig(step["config"])
        elif op in ("log", "module"):
            logger = logging.root if op == "module" else logging.getLogger(step.get("logger", ""))
            method = step["method"]
            level = step["level"] if method == "log" else getattr(logging, method.upper())
            args = [untag(a) for a in step.get("args", [])]
            kwargs = {}
            if "extra" in step:
                kwargs["extra"] = untag(step["extra"])
            target = logging.log if op == "module" else logger.log
            if "exc" in step:
                try:
                    raise ValueError(step["exc"])
                except ValueError:
                    target(level, step["msg"], *args, exc_info=True, **kwargs)
            else:
                target(level, step["msg"], *args, **kwargs)
        elif op == "adapter":
            class Prefix(logging.LoggerAdapter):
                def process(self, msg, kwargs):
                    msg, kwargs = super().process(msg, kwargs)
                    return "[%s] %s" % (self.extra["ctx"], msg), kwargs

            cls = Prefix if step.get("kind") == "prefix" else logging.LoggerAdapter
            extra = untag(step["extra"]) if "extra" in step else None
            adapter = cls(logging.getLogger(step["logger"]), extra, merge_extra=step.get("merge", False))
            method = step["method"]
            args = [untag(a) for a in step.get("args", [])]
            kwargs = {"extra": untag(step["callextra"])} if "callextra" in step else {}
            target = getattr(adapter, method)
            if method == "log":
                target = lambda *a, **k: adapter.log(step["level"], *a, **k)
            if "exc" in step:
                try:
                    raise ValueError(step["exc"])
                except ValueError:
                    if method == "exception":
                        target(step["msg"], *args, **kwargs)
                    else:
                        target(step["msg"], *args, exc_info=True, **kwargs)
            else:
                target(step["msg"], *args, **kwargs)
        elif op == "adapterShow":
            adapter = logging.LoggerAdapter(logging.getLogger(step["logger"]))
            if "setLevel" in step:
                adapter.setLevel(step["setLevel"])
            line = (f"{adapter!r} name={adapter.name} effective={adapter.getEffectiveLevel()}"
                    f" logger={adapter.logger!r} hasHandlers={adapter.hasHandlers()}"
                    f" disable={adapter.manager.disable}"
                    f" same_manager={adapter.manager is logging.getLogger('x').manager} ")
            for level in (logging.DEBUG, logging.INFO, logging.WARNING, logging.ERROR, logging.CRITICAL):
                line += "1" if adapter.isEnabledFor(level) else "0"
            print(line)
        elif op == "setLevel":
            logging.getLogger(step["logger"]).setLevel(step["level"])
        elif op == "propagate":
            logging.getLogger(step["logger"]).propagate = step["value"]
        elif op == "addHandler":
            logging.getLogger(step["logger"]).addHandler(handler_for(step["handler"]))
        elif op == "loggerFilter":
            logging.getLogger(step["logger"]).addFilter(logging.Filter(step["name"]))
        elif op == "disable":
            logging.disable(step["level"])
        elif op == "getLogger":
            logging.getLogger(step["logger"])
        elif op == "addLevelName":
            logging.addLevelName(step["level"], step["name"])
        elif op == "show":
            lg = logging.getLogger(step["logger"])
            line = (f"{lg!r} effective={lg.getEffectiveLevel()} disabled={lg.disabled} propagate={lg.propagate} "
                    f"handlers={len(lg.handlers)} hasHandlers={lg.hasHandlers()}")
            line += "".join("1" if lg.isEnabledFor(lv) else "0" for lv in (10, 20, 30, 40, 50))
            print(line)
        elif op == "levelName":
            print(logging.getLevelName(step["level"]))
        elif op == "child":
            print(logging.getLogger(step["logger"]).getChild(step["suffix"]).name)
        elif op == "formatRecord":
            record = logging.makeLogRecord(untag(step["record"]))
            formatter = logging.Formatter(step["format"], step.get("datefmt"))
            if step.get("converter") == "gmtime":
                formatter.converter = time.gmtime
            if step.get("nomsec"):
                formatter.default_msec_format = None
            print(formatter.format(record))
        elif op == "formatter":
            logging.Formatter(step["format"])
            print("ok")
        elif op == "shutdown":
            logging.shutdown()

    for step in steps:
        try:
            run(step)
        except (KeyError, ValueError, TypeError) as e:
            print(f"EXC:{type(e).__name__}: {e}")
    sys.stdout.flush()
    logging.shutdown()
    for name in sorted(n for n in os.listdir(".") if n != "scenario.json"):
        print(f"== {name} ==")
        with open(name, encoding="utf-8", errors="replace") as f:
            print(f.read(), end="")


def normalize_stderr(text):
    """A logging error report is compared by its first line: the rest (through "Arguments:")
    is Python's traceback."""
    out, skipping = [], False
    for line in text.splitlines():
        if line == "--- Logging error ---":
            out.append(line)
            skipping = True
        elif skipping:
            skipping = not line.startswith("Arguments: ")
        else:
            out.append(line)
    return out


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--python":
        run_scenario(json.load(open(sys.argv[2])))
        return 0
    failures = 0
    env = dict(os.environ, TZ="UTC")
    for name, steps in SCENARIOS.items():
        results = []
        for command in ([sys.argv[1], "scenario.json"], [sys.executable, "-I", os.path.abspath(__file__), "--python", "scenario.json"]):
            with tempfile.TemporaryDirectory() as tmp:
                with open(os.path.join(tmp, "scenario.json"), "w") as f:
                    json.dump(steps, f)
                done = subprocess.run(command, cwd=tmp, env=env, capture_output=True, text=True)
                if done.returncode != 0:
                    print(f"FAIL {name}: {command[0]} exited {done.returncode}\n{done.stderr}")
                    failures += 1
                results.append((done.stdout.splitlines(), normalize_stderr(done.stderr)))
        (got_out, got_err), (want_out, want_err) = results
        for stream, got, want in (("stdout", got_out, want_out), ("stderr", got_err, want_err)):
            if got != want:
                failures += 1
                print(f"FAIL {name} ({stream}):")
                for i in range(max(len(got), len(want))):
                    g = got[i] if i < len(got) else "<none>"
                    w = want[i] if i < len(want) else "<none>"
                    if g != w:
                        print(f"  line {i}:\n    got  {g!r}\n    want {w!r}")
    print(f"{len(SCENARIOS)} scenarios; {failures} differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
