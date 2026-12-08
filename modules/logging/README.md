# logging

Python's `logging`, with `logging.handlers.RotatingFileHandler` and `logging.config.dictConfig`.
The names, defaults and behavior are Python's.

```cpp
#include <pyish/logging.h>     // CMake: target_link_libraries(app PRIVATE pylogging)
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
console->setFormatter(std::make_shared<logging::Formatter>(str("[%(levelname)-7s] %(message)s")));
console->setLevel(logging::INFO);
jobs.addHandler(console);

auto file = std::make_shared<logging::FileHandler>(str("jobs.log"), str("w"));
file->setFormatter(std::make_shared<logging::Formatter>(str("%(levelname)s %(name)s %(message)s")));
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
Dict context;
context.set(str("user"), AnyObject(str("ann")));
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

## Times

`%(asctime)s` is `Formatter::formatTime`: the default `YYYY-MM-DD HH:MM:SS,mmm`, or `datefmt` (then
without milliseconds), in local time; set `formatter.converter = time::gmtime` for UTC. It uses
pyish's [time](../time/README.md) module.

<!-- example: examples/logging_examples.cpp#times -->
```cpp
Dict fields;
fields.set(str("msg"), AnyObject(str("job %s done")));
fields.set(str("args"), AnyObject(Tuple{"nightly"}));
fields.set(str("created"), AnyObject(1700000000.25));
fields.set(str("msecs"), AnyObject(250.0));
logging::LogRecord record = logging::makeLogRecord(fields);

logging::Formatter full(str("%(asctime)s %(message)s"));
print(full.format(record));
logging::Formatter brief(str("%(asctime)s %(message)s"), str("%H:%M"));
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
    str("audit.log"), str("a"), /*maxBytes=*/60, /*backupCount=*/2));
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
- Not yet: `LoggerAdapter`, `QueueHandler` and `QueueListener`, `TimedRotatingFileHandler`, the
  other `logging.handlers` classes, `fileConfig`, and `captureWarnings`.
- `logging::DEBUG` and `logging::ERROR` keep Python's names, so a build that defines `DEBUG` or
  `ERROR` as macros (`-DDEBUG`) cannot use them.

## Tests and speed

`tests/check_logging.py` runs scenarios (configuration, hierarchies, levels, filters, formats,
message errors, exceptions, `dictConfig` and its errors, file rotation) with pyish and with
CPython, and compares stdout, stderr and the files written. Logging calls are faster than
CPython 3.14's: a disabled call 1.6 ns against 77 ns, a record to a `NullHandler` 169 ns against
1,959 ns, and a record to a file 1.7 µs against 4.5 µs (most of it the write each record makes,
as in Python). `benchmarks/logging.b.cpp` and `benchmarks/python_logging.py` time them.
