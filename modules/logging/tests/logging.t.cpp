// pyish logging: what the CPython comparison (check_logging.py) cannot cover, the C++ side:
// call sites from std::source_location, keyword arguments, custom filters and handlers,
// threads, and nested configuration errors.
#include <pyish/logging.h>

#include <gtest/gtest.h>

#include <map>
#include <mutex>
#include <thread>

#include <thread>

namespace pyish {
namespace {

namespace lg = pyish::logging;

// Keeps the records it is given.
class Capture : public lg::Handler {
public:
    void emit(lg::LogRecord& record) override {
        lines.push_back(format(record).utf8());
        records.push_back(record);
    }
    std::vector<std::string> lines;
    std::vector<lg::LogRecord> records;
};

std::shared_ptr<Capture> capture(lg::Logger& logger, const char* fmt = "%(levelname)s %(message)s") {
    auto handler = std::make_shared<Capture>();
    handler->setFormatter(std::make_shared<lg::Formatter>(str(fmt)));
    logger.addHandler(handler);
    logger.set_propagate(false);
    logger.setLevel(lg::DEBUG);
    return handler;
}

TEST(LoggingTest, RecordsKnowTheirCallSite) {
    auto& log = lg::getLogger("site");
    auto out = capture(log, "%(filename)s:%(lineno)d %(funcName)s %(module)s");
    const int line = __LINE__ + 1;
    log.info("here");
    ASSERT_EQ(out->records.size(), 1u);
    EXPECT_EQ(out->lines[0], "logging.t.cpp:" + std::to_string(line) + " TestBody logging.t");
    EXPECT_EQ(out->records[0].threadName.utf8(), "MainThread");
    EXPECT_EQ(out->records[0].processName.utf8(), "MainProcess");
}

TEST(LoggingTest, KeywordArguments) {
    auto& log = lg::getLogger("kw");
    auto out = capture(log, "%(message)s %(user)s");
    Dict fields;
    fields.set(str("user"), AnyObject(str("ann")));
    log.warning("hi %s", "there", kw::extra = fields);
    try {
        throw ValueError("boom");
    } catch (...) {
        log.exception("failed %d", 3, kw::extra = fields);
    }
    ASSERT_EQ(out->lines.size(), 2u);
    EXPECT_EQ(out->lines[0], "hi there ann");
    EXPECT_EQ(out->lines[1], "failed 3 ann\nValueError: boom");

    auto plain = capture(lg::getLogger("kw.stack"), "%(message)s");
    lg::getLogger("kw.stack").info("with stack", kw::stack_info = true);
    ASSERT_EQ(plain->lines.size(), 1u);
    EXPECT_NE(plain->lines[0].find("Stack (most recent call last):\n  File \""), std::string::npos);
    EXPECT_NE(plain->lines[0].find("in TestBody"), std::string::npos);
}

TEST(LoggingTest, ArgumentsAreFormattedOnlyWhenEmitted) {
    auto& log = lg::getLogger("lazy");
    auto out = capture(log);
    log.setLevel(lg::WARNING);
    log.info("%d %d", 1);  // wrong arguments, but never formatted
    EXPECT_TRUE(out->lines.empty());
    EXPECT_FALSE(log.isEnabledFor(lg::INFO));
    log.setLevel(lg::INFO);  // the cached threshold follows
    EXPECT_TRUE(log.isEnabledFor(lg::INFO));
    log.info("%s=%r", "k", 2.5);
    EXPECT_EQ(out->lines.back(), "INFO k=2.5");
    EXPECT_EQ(out->records.back().getMessage().utf8(), "k=2.5");
}

TEST(LoggingTest, FiltersAndCustomHandlers) {
    auto& log = lg::getLogger("filters");
    auto out = capture(log);
    log.addFilter([](const lg::LogRecord& record) { return record.msg.utf8_ref().find("secret") == std::string::npos; });
    log.info("public");
    log.info("a secret");
    EXPECT_EQ(out->lines, (std::vector<std::string>{"INFO public"}));
    out->addFilter(std::make_shared<lg::Filter>(str("other")));
    log.info("filtered by the handler");
    EXPECT_EQ(out->lines.size(), 1u);
}

TEST(LoggingTest, ThreadsLogTogether) {
    auto& log = lg::getLogger("threads");
    auto out = capture(log, "%(message)s");
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&log, t] {
            for (int i = 0; i < 500; ++i) log.info("%d-%d", t, i);
        });
    }
    for (auto& thread : threads) thread.join();
    EXPECT_EQ(out->lines.size(), 2000u);
    EXPECT_NE(out->records.back().threadName.utf8(), "MainThread");
}

// A handler that routes records by the context an adapter put on them, as an engine's would.
class Router : public lg::Handler {
public:
    void emit(lg::LogRecord& record) override {
        std::lock_guard<std::mutex> lock(mutex);
        const std::string path = record.extra.get("path").__str__().utf8();
        routed[path].push_back(record.getMessage().utf8());
    }
    std::mutex mutex;
    std::map<std::string, std::vector<std::string>> routed;
};

struct Nested : lg::LoggerAdapter {
    using lg::LoggerAdapter::LoggerAdapter;
    void process(str& msg, lg::LogKwargs& kwargs) override {
        lg::LoggerAdapter::process(msg, kwargs);
        msg = extra->at("path").__str__() + str(": ") + msg;
    }
};

TEST(LoggingTest, AdaptersCarryContext) {
    auto& log = lg::getLogger("adapted");
    auto out = capture(log, "%(levelname)s %(request)s %(message)s");
    const int line = __LINE__ + 2;
    lg::LoggerAdapter adapter(log, Dict{{"request", "r1"}});
    adapter.info("step %d", 1);
    adapter.debug("detail");
    ASSERT_EQ(out->lines.size(), 2u);
    EXPECT_EQ(out->lines[0], "INFO r1 step 1");
    EXPECT_EQ(out->records[0].lineno, line);  // the caller's line, not the adapter's
    EXPECT_EQ(adapter.__repr__().utf8(), "<LoggerAdapter adapted (DEBUG)>");
    EXPECT_EQ(adapter.name(), str("adapted"));
    EXPECT_EQ(&adapter.manager().getLogger("adapted"), &log);

    // merge_extra: the call's extra over the adapter's; without it, the adapter's only.
    lg::LoggerAdapter merging(log, Dict{{"request", "r2"}, {"page", 1}}, true);
    merging.warning("m", kw::extra = Dict{{"request", "call"}});
    EXPECT_EQ(out->records.back().extra.at("request").as<str>(), str("call"));
    EXPECT_EQ(out->records.back().extra.at("page").as<Int>(), Int(1));
    adapter.warning("m", kw::extra = Dict{{"request", "call"}});
    EXPECT_EQ(out->records.back().extra.at("request").as<str>(), str("r1"));

    // exception() takes the exception being handled.
    try {
        throw ValueError("boom");
    } catch (...) {
        adapter.exception("failed");
    }
    EXPECT_TRUE(out->records.back().exc_info != nullptr);
    EXPECT_EQ(out->records.back().levelname, str("ERROR"));

    // Levels are the logger's.
    adapter.setLevel(lg::ERROR);
    EXPECT_EQ(log.level(), lg::ERROR);
    EXPECT_FALSE(adapter.isEnabledFor(lg::WARNING));
    EXPECT_EQ(adapter.getEffectiveLevel(), lg::ERROR);
}

TEST(LoggingTest, AdaptersOnManyThreads) {
    auto& log = lg::getLogger("engine.pages");
    log.setLevel(lg::INFO);
    log.set_propagate(false);
    auto router = std::make_shared<Router>();
    log.addHandler(router);
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&log, t] {
            for (int page = 0; page < 50; ++page) {
                Nested adapter(log, Dict{{"path", "req" + std::to_string(t) + "/page" + std::to_string(page % 2)}});
                adapter.info("rendered %d", page);
                adapter.debug("not emitted");
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(router->routed.size(), 16u);
    EXPECT_EQ(router->routed["req3/page1"].size(), 25u);
    EXPECT_EQ(router->routed["req3/page1"].front(), "req3/page1: rendered 1");
}

TEST(LoggingTest, ConfigurationErrorsKeepTheirCause) {
    Dict handler;
    handler.set(str("class"), AnyObject(str("logging.StreamHandler")));
    handler.set(str("level"), AnyObject(str("LOUD")));
    Dict handlers;
    handlers.set(str("console"), AnyObject(handler));
    Dict config;
    config.set(str("version"), AnyObject(Int(1)));
    config.set(str("handlers"), AnyObject(handlers));
    try {
        lg::config::dictConfig(config);
        FAIL() << "configured a bad level";
    } catch (const ValueError& error) {
        EXPECT_EQ(std::string(error.what()), "Unable to configure handler 'console'");
        try {
            std::rethrow_if_nested(error);
            FAIL() << "no cause";
        } catch (const ValueError& cause) {
            EXPECT_EQ(std::string(cause.what()), "Unknown level: 'LOUD'");
        }
    }
}

TEST(LoggingTest, FormatterChecks) {
    EXPECT_THROW(lg::Formatter(str("{message}"), std::nullopt, '{'), ValueError);
    EXPECT_THROW(lg::Formatter(str("no fields")), ValueError);
    lg::Formatter formatter(str("%(name)s %(message)s"));
    Dict attributes;
    attributes.set(str("name"), AnyObject(str("made")));
    attributes.set(str("msg"), AnyObject(str("%s!")));
    attributes.set(str("args"), AnyObject(Tuple{"hi"}));
    lg::LogRecord record = lg::makeLogRecord(attributes);
    EXPECT_EQ(formatter.format(record).utf8(), "made hi!");
    EXPECT_EQ(record.message->utf8(), "hi!");
}

} // namespace
} // namespace pyish
