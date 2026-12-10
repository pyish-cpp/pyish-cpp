# logging

Python's `logging`, with `logging.handlers.RotatingFileHandler` and `logging.config.dictConfig`.
The names, defaults and behavior are Python's.

```cpp
#include <pyish/logging.h>     // CMake: target_link_libraries(app PRIVATE pyish::logging)
namespace logging = pyish::logging;
```

## Quick start

`basicConfig` takes Python's keyword arguments as a struct, so they can be named:

<!-- example: examples/logging_examples.cpp#quick-start -->
```cpp
logging::basicConfig({.level = logging::INFO, .format = "%(levelname)s:%(name)s:%(message)s",
    .stream = &sys::stdout_()});

auto& log = logging::getLogger("app.db");
log.info("loaded %d rows from %s", 120, "users.csv");
log.debug("not shown: below INFO");
log.warning("pool at %.0f%%", 92.5);
logging::error("module functions log to the root logger");
```

<!-- output: examples/logging_examples.cpp#quick-start -->
```text
INFO:app.db:loaded 120 rows from users.csv
WARNING:app.db:pool at 92%
ERROR:root:module functions log to the root logger
```

Messages are formatted with Python's `%`, and only when a record is emitted: `log.debug(...)`
below the logger's level costs one comparison (1.6 ns), and its arguments are never converted.
The module functions (`logging::info(...)` and so on) log to the root logger, configuring it
first if it has no handlers, as Python's do.

## Loggers and levels

Loggers form a hierarchy by their dotted names. A logger without a level takes its parent's;
records go up to the parents' handlers unless `propagate` is off.

<!-- example: examples/logging_examples.cpp#hierarchy -->
```cpp
auto& app = logging::getLogger("app");
auto& web = logging::getLogger("app.web");      // a child: its records go up to "app", then root
app.setLevel(logging::WARNING);

web.info("not shown: app.web takes app's level");
web.error("shown, by root's handler");
print(web.getEffectiveLevel(), web.isEnabledFor(logging::INFO), web.parent()->name());

web.setLevel(logging::DEBUG);
web.debug("app.web now has its own level");
```

<!-- output: examples/logging_examples.cpp#hierarchy -->
```text
ERROR:app.web:shown, by root's handler
30 False app
DEBUG:app.web:app.web now has its own level
```

`getLogger` returns a reference that stays valid for the whole program; `getLogger("")` (or
`root()`) is the root logger, at `WARNING`.

## Handlers, formatters and filters

Handlers are shared (`std::shared_ptr`), as Python's objects are, and so are formatters and
filters. A filter is a `logging::Filter` (which passes a logger and its children by name) or any
callable taking the record:

<!-- example: examples/logging_examples.cpp#handlers -->
```cpp
auto& jobs = logging::getLogger("jobs");
jobs.set_propagate(false);                      // only this logger's handlers
jobs.setLevel(logging::DEBUG);

auto console = std::make_shared<logging::StreamHandler>(sys::stdout_());
console->setFormatter(logging::Formatter("[%(levelname)-7s] %(message)s"));
console->setLevel(logging::INFO);
jobs.addHandler(console);

auto file = std::make_shared<logging::FileHandler>("jobs.log", "w");
file->setFormatter(logging::Formatter("%(levelname)s %(name)s %(message)s"));
file->addFilter([](const logging::LogRecord& r) { return r.levelno != logging::WARNING; });
jobs.addHandler(file);

jobs.debug("only in the file");
jobs.info("in both");
jobs.warning("only on the console");
file->flush();
show_file("jobs.log");
```

<!-- output: examples/logging_examples.cpp#handlers -->
```text
[INFO   ] in both
[WARNING] only on the console
--- jobs.log
DEBUG jobs only in the file
INFO jobs in both
```

Handlers: `StreamHandler` (`sys::stderr_()` by default), `FileHandler` (mode `"a"` by default;
`delay` opens it at the first record), `NullHandler`, and `handlers::RotatingFileHandler`. A
handler of your own derives from `logging::Handler` and overrides `emit`.

## Exceptions and extra fields

Python's keyword arguments are written last, from `pyish::kw`: `kw::exc_info` (`true` takes the
exception being handled), `kw::extra` and `kw::stack_info`. `log.exception(...)` is
`log.error(..., kw::exc_info = true)`.

<!-- example: examples/logging_examples.cpp#exceptions-and-extra -->
```cpp
auto& log = logging::getLogger("payments");
Dict context{{"user", "ann"}};
try {
    throw ValueError("card declined");
} catch (...) {
    log.exception("charge %s failed", "#1042", kw::extra = context);
}
log.warning("retrying", kw::extra = context);
```

<!-- output: examples/logging_examples.cpp#exceptions-and-extra -->
```text
ERROR charge #1042 failed (user=ann)
ValueError: card declined
WARNING retrying (user=ann)
```

C++ has no tracebacks, so an exception is shown as its type and message, and `stack_info` as the
logging call's file, line and function. Records know their call site from `std::source_location`:
`%(filename)s`, `%(lineno)d`, `%(funcName)s` and `%(module)s` work as in Python.

## Adapters

`LoggerAdapter(logger, extra, merge_extra)` is Python's: every call through it puts `extra` on
the record (with `merge_extra`, the call's `kw::extra` is merged over it, as in Python 3.13), so
a program can keep a fixed set of named loggers and carry per-request context in adapters made
as needed. Override `process(msg, kwargs)` to change the message or the keyword arguments; it
changes them in place (Python's returns them). `isEnabledFor`, `setLevel`, `getEffectiveLevel`,
`hasHandlers`, `name` and `manager` are the logger's. Making an adapter touches no registry and
takes no lock, and a disabled call through one costs what it costs on the logger.

<!-- example: examples/logging_examples.cpp#adapters-class -->
```cpp
// An adapter that also puts its context in the message.
struct Tagged : logging::LoggerAdapter {
    using logging::LoggerAdapter::LoggerAdapter;
    void process(str& msg, logging::LogKwargs& kwargs) override {
        logging::LoggerAdapter::process(msg, kwargs);  // sets the record's extra
        msg = str("[") + extra->at("request").__str__() + str("] ") + msg;
    }
};
```

<!-- example: examples/logging_examples.cpp#adapters -->
```cpp
auto& log = logging::getLogger("engine");  // a fixed logger; the context is per adapter
logging::LoggerAdapter request(log, Dict{{"request", "r-17"}, {"page", "-"}});
request.info("started");

// merge_extra (Python 3.13): a call's extra goes over the adapter's.
logging::LoggerAdapter pages(log, Dict{{"request", "r-17"}, {"page", "-"}}, true);
for (int page = 1; page <= 2; ++page) pages.debug("rendered", kw::extra = Dict{{"page", page}});

Tagged tagged(log, Dict{{"request", "r-18"}, {"page", 3}});
tagged.warning("slow page: %.1f s", 2.5);
print(tagged.__repr__(), tagged.isEnabledFor(logging::DEBUG));
```

<!-- output: examples/logging_examples.cpp#adapters -->
```text
INFO r-17/- started
DEBUG r-17/1 rendered
DEBUG r-17/2 rendered
WARNING r-18/3 [r-18] slow page: 2.5 s
<LoggerAdapter engine (DEBUG)> True
```

## Times

`%(asctime)s` is `Formatter::formatTime`: the default `YYYY-MM-DD HH:MM:SS,mmm`, or `datefmt` (then
without milliseconds), in local time; set `formatter.converter = time::gmtime` for UTC. It uses
pyish's [time](../time/README.md) module.

<!-- example: examples/logging_examples.cpp#times -->
```cpp
logging::LogRecord record = logging::makeLogRecord(
    {{"msg", "job %s done"}, {"args", Tuple{"nightly"}}, {"created", 1700000000.25}, {"msecs", 250.0}});

logging::Formatter full("%(asctime)s %(message)s");
print(full.format(record));
logging::Formatter brief("%(asctime)s %(message)s", "%H:%M");
print(brief.format(record));
```

<!-- output: examples/logging_examples.cpp#times -->
```text
2023-11-14 22:13:20,250 job nightly done
22:13 job nightly done
```

## Rotating files

When the next record would take the file to `maxBytes`, the file becomes `audit.log.1`
(`audit.log.1` becomes `audit.log.2`, and so on up to `backupCount`):

<!-- example: examples/logging_examples.cpp#rotating -->
```cpp
auto& audit = logging::getLogger("audit");
audit.set_propagate(false);
audit.addHandler(std::make_shared<logging::handlers::RotatingFileHandler>(
    "audit.log", "a", /*maxBytes=*/60, /*backupCount=*/2));
for (int i = 1; i <= 6; ++i) audit.warning("entry number %d of the audit trail", i);
logging::shutdown();
show_file("audit.log");
show_file("audit.log.1");
show_file("audit.log.2");
```

<!-- output: examples/logging_examples.cpp#rotating -->
```text
--- audit.log
entry number 6 of the audit trail
--- audit.log.1
entry number 5 of the audit trail
--- audit.log.2
entry number 4 of the audit trail
```

## Configuration from a file

`config::dictConfig` takes Python's schema (version 1): formatters, filters, handlers
(`logging.StreamHandler`, `logging.FileHandler`, `logging.NullHandler`,
`logging.handlers.RotatingFileHandler`, with `ext://sys.stdout` and `ext://sys.stderr` for
streams), loggers, root, `incremental` and `disable_existing_loggers`. With the
[json](../json/README.md) module, the configuration can come from a file:

<!-- example: examples/logging_examples.cpp#dict-config -->
```cpp
// logging.json:
// {
//   "version": 1,
//   "formatters": {"short": {"format": "%(name)s %(levelname)s %(message)s"}},
//   "handlers": {"console": {"class": "logging.StreamHandler", "formatter": "short",
//                            "stream": "ext://sys.stdout"}},
//   "loggers": {"service": {"level": "DEBUG"}},
//   "root": {"level": "WARNING", "handlers": ["console"]}
// }
logging::config::dictConfig(json::loads(open("logging.json").read()).as<Dict>());

logging::getLogger("service.api").debug("configured from JSON");
logging::getLogger("other").info("not shown: root is at WARNING");
logging::getLogger("app").error("not shown: loggers made before are disabled");
```

<!-- output: examples/logging_examples.cpp#dict-config -->
```text
service.api DEBUG configured from JSON
```

A configuration error is a `ValueError` worded as Python's ("Unable to configure handler
'console'"), with its cause nested in it (`std::rethrow_if_nested`).

## Differences from Python

- Messages use `%` formatting only, and formatters the `'%'` style only (`'{'` and `'$'` raise
  `ValueError`). pyish's `repr` quotes strings with double quotes, so `%r` does too.
- Exceptions are shown without a traceback; `stack_info` shows the call site only.
- `dictConfig` knows the handler classes above, not `"()"` factories or other classes.
- `LoggerAdapter::process` changes the message and keyword arguments in place, where Python's
  returns them, and a subclass's `__repr__` names `LoggerAdapter` unless it overrides it.
- Not yet: `QueueHandler` and `QueueListener`, `TimedRotatingFileHandler`, the
  other `logging.handlers` classes, `fileConfig`, and `captureWarnings`.
- `logging::DEBUG` and `logging::ERROR` keep Python's names, so a build that defines `DEBUG` or
  `ERROR` as macros (`-DDEBUG`) cannot use them.

## Tests and speed

`tests/check_logging.py` runs scenarios (configuration, hierarchies, levels, filters, formats,
message errors, exceptions, `dictConfig` and its errors, file rotation, `LoggerAdapter` with and
without `merge_extra` and with its own `process`) with pyish and with
CPython, and compares stdout, stderr and the files written. Logging calls are faster than
CPython 3.14's: a disabled call 1.6 ns against 77 ns, a record to a `NullHandler` 169 ns against
1,959 ns, and a record to a file 1.7 µs against 4.5 µs (most of it the write each record makes,
as in Python). Through a `LoggerAdapter`: a disabled call 1.5 ns against 202 ns, making an
adapter with a three-key `extra` 37 ns against 273 ns (the `Dict` copy; move it in to avoid it),
and a record to a `NullHandler` 379 ns against 3,041 ns. `benchmarks/logging.b.cpp` and `benchmarks/python_logging.py` time them.
