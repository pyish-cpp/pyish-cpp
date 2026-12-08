// The examples in modules/logging/README.md, kept true by scripts/check_examples.py (which runs
// them in an empty directory with TZ=UTC).
#include <json.h>
#include <pyish/logging.h>

#include <fstream>
#include <sstream>

using namespace pyish;
namespace logging = pyish::logging;

namespace {

void show_file(const char* name) {
    print(str("--- ") + str(name));
    print(open(name).read(), kw::end = "");
}

void quick_start() {
    // [example: quick-start]
    logging::basicConfig({.level = logging::INFO, .format = "%(levelname)s:%(name)s:%(message)s",
        .stream = &sys::stdout_()});

    auto& log = logging::getLogger("app.db");
    log.info("loaded %d rows from %s", 120, "users.csv");
    log.debug("not shown: below INFO");
    log.warning("pool at %.0f%%", 92.5);
    logging::error("module functions log to the root logger");
    // [end]
}

void hierarchy() {
    // [example: hierarchy]
    auto& app = logging::getLogger("app");
    auto& web = logging::getLogger("app.web");      // a child: its records go up to "app", then root
    app.setLevel(logging::WARNING);

    web.info("not shown: app.web takes app's level");
    web.error("shown, by root's handler");
    print(web.getEffectiveLevel(), web.isEnabledFor(logging::INFO), web.parent()->name());

    web.setLevel(logging::DEBUG);
    web.debug("app.web now has its own level");
    // [end]
}

void handlers() {
    // [example: handlers]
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
    // [end]
}

void exceptions_and_extra() {
    auto& out = logging::getLogger("payments");
    out.set_propagate(false);
    auto console = std::make_shared<logging::StreamHandler>(sys::stdout_());
    console->setFormatter(std::make_shared<logging::Formatter>(str("%(levelname)s %(message)s (user=%(user)s)")));
    out.addHandler(console);
    // [example: exceptions-and-extra]
    auto& log = logging::getLogger("payments");
    Dict context;
    context.set(str("user"), AnyObject(str("ann")));
    try {
        throw ValueError("card declined");
    } catch (...) {
        log.exception("charge %s failed", "#1042", kw::extra = context);
    }
    log.warning("retrying", kw::extra = context);
    // [end]
}

void times() {
    // [example: times]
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
    // [end]
}

void rotating() {
    // [example: rotating]
    auto& audit = logging::getLogger("audit");
    audit.set_propagate(false);
    audit.addHandler(std::make_shared<logging::handlers::RotatingFileHandler>(
        str("audit.log"), str("a"), /*maxBytes=*/60, /*backupCount=*/2));
    for (int i = 1; i <= 6; ++i) audit.warning("entry number %d of the audit trail", i);
    logging::shutdown();
    show_file("audit.log");
    show_file("audit.log.1");
    show_file("audit.log.2");
    // [end]
}

void dict_config() {
    {
        std::ofstream("logging.json") << R"({
  "version": 1,
  "formatters": {"short": {"format": "%(name)s %(levelname)s %(message)s"}},
  "handlers": {"console": {"class": "logging.StreamHandler", "formatter": "short",
                           "stream": "ext://sys.stdout"}},
  "loggers": {"service": {"level": "DEBUG"}},
  "root": {"level": "WARNING", "handlers": ["console"]}
})";
    }
    // [example: dict-config]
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
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
    sys::stdout_().flush();
}

} // namespace

int main() {
    section("quick-start", quick_start);
    section("hierarchy", hierarchy);
    section("handlers", handlers);
    section("exceptions-and-extra", exceptions_and_extra);
    section("times", times);
    section("rotating", rotating);
    section("dict-config", dict_config);
    return 0;
}
