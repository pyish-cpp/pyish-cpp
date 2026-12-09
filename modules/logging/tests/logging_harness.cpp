// Runs one logging scenario (a JSON list of steps) with pyish's logging, for check_logging.py,
// which runs the same steps with Python's and compares stdout, stderr and the files written.
// See check_logging.py for the steps. Usage: logging_harness <scenario.json>
#include <json.h>
#include <pyish/logging.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

using namespace pyish;
namespace lg = pyish::logging;

namespace {

std::string unhex(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) out.push_back(static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16)));
    return out;
}

// Arguments tagged as in check_format.py: {"i": "1"}, {"s": "x"}, {"f": 1.5}, {"t": [...]}, ...
AnyObject decode(const AnyObject& tagged) {
    const Dict& d = tagged.as<Dict>();
    const std::string t = d.key_at(0).value().as<str>().utf8();
    const AnyObject& v = d.value_at(0);
    if (t == "i") return AnyObject(Int(v.as<str>().utf8()));
    if (t == "f") return AnyObject(Float(v.is<Int>() ? static_cast<double>(v.as<Int>().to_int64()) : v.as<Float>().value()));
    if (t == "b") return AnyObject(v.as<Bool>());
    if (t == "n") return AnyObject(None);
    if (t == "s") return v;
    std::vector<AnyObject> items;
    const List& list = v.as<List>();
    for (std::size_t k = 0; k < list.size(); ++k) items.push_back(t == "d" ? list.at(k) : decode(list.at(k)));
    if (t == "t") return AnyObject(Tuple(std::move(items)));
    if (t == "l") return AnyObject(List(std::move(items)));
    Dict dict;
    for (const AnyObject& pair : items) dict.set(decode(pair.as<List>().at(0)), decode(pair.as<List>().at(1)));
    return AnyObject(std::move(dict));
}

const AnyObject* field(const Dict& step, const char* key) {
    const str k(key);
    return step.contains(k) ? &step.at(k) : nullptr;
}

std::string text(const Dict& step, const char* key, const std::string& otherwise = "") {
    const AnyObject* v = field(step, key);
    return v && !v->is<NoneType>() ? v->to_str().utf8() : otherwise;
}

AnyObject level_value(const AnyObject& v) { return v; }

int int_field(const Dict& step, const char* key) { return static_cast<int>(field(step, key)->as<Int>().to_int64()); }

std::map<std::string, std::shared_ptr<io::TextIOWrapper>> open_files;

io::TextIOWrapper& stream_named(const std::string& name) {
    return name == "stderr" ? sys::stderr_() : sys::stdout_();
}

std::shared_ptr<lg::Handler> make_handler(const Dict& h) {
    const std::string kind = text(h, "class");
    std::shared_ptr<lg::Handler> handler;
    if (kind == "stream") {
        handler = std::make_shared<lg::StreamHandler>(stream_named(text(h, "stream", "stdout")));
    } else if (kind == "file") {
        handler = std::make_shared<lg::FileHandler>(str(text(h, "filename")), str(text(h, "mode", "a")));
    } else if (kind == "rotating") {
        handler = std::make_shared<lg::handlers::RotatingFileHandler>(str(text(h, "filename")), str("a"),
            int_field(h, "maxBytes"), int_field(h, "backupCount"));
    } else {
        handler = std::make_shared<lg::NullHandler>();
    }
    if (field(h, "format")) handler->setFormatter(std::make_shared<lg::Formatter>(str(text(h, "format"))));
    if (const AnyObject* level = field(h, "level")) {
        if (level->is<str>()) handler->setLevel(level->as<str>());
        else handler->setLevel(static_cast<int>(level->as<Int>().to_int64()));
    }
    if (field(h, "filter")) handler->addFilter(std::make_shared<lg::Filter>(str(text(h, "filter"))));
    return handler;
}

void set_level(lg::Logger& logger, const AnyObject& level) {
    if (level.is<str>()) logger.setLevel(level.as<str>());
    else logger.setLevel(static_cast<int>(level.as<Int>().to_int64()));
}

void log_step(const Dict& step) {
    const bool module = text(step, "op") == "module";
    lg::Logger& logger = lg::getLogger(str(text(step, "logger")));
    const std::string method = text(step, "method");
    const str msg(text(step, "msg"));
    std::vector<AnyObject> args;
    if (const AnyObject* a = field(step, "args")) {
        const List& list = a->as<List>();
        for (std::size_t i = 0; i < list.size(); ++i) args.push_back(decode(list.at(i)));
    }
    Dict extra;
    const bool has_extra = field(step, "extra") != nullptr;
    if (has_extra) extra = decode(*field(step, "extra")).as<Dict>();
    const int level = method == "log" ? int_field(step, "level")
        : method == "debug" ? lg::DEBUG : method == "info" ? lg::INFO : method == "warning" ? lg::WARNING
        : method == "critical" ? lg::CRITICAL : lg::ERROR;
    // Through the public calls (logger.log or logging.log), with up to four arguments and the
    // keyword arguments the step has.
    auto call = [&](auto&&... keywords) {
        auto send = [&](auto&&... values) {
            if (module) {
                lg::log(level, msg, values..., keywords...);
            } else {
                logger.log(level, msg, values..., keywords...);
            }
        };
        switch (args.size()) {
        case 0: send(); break;
        case 1: send(args[0]); break;
        case 2: send(args[0], args[1]); break;
        case 3: send(args[0], args[1], args[2]); break;
        default: send(args[0], args[1], args[2], args[3]); break;
        }
    };
    auto with_extra = [&](auto&&... keywords) {
        if (has_extra) call(keywords..., kw::extra = extra);
        else call(keywords...);
    };
    if (field(step, "exc")) {
        try {
            throw ValueError(text(step, "exc"));
        } catch (...) {
            with_extra(kw::exc_info = true);
        }
    } else {
        with_extra();
    }
}

// A LoggerAdapter whose process() prefixes the message with extra["ctx"], as check_logging.py's
// Prefix class does.
struct PrefixAdapter : lg::LoggerAdapter {
    using lg::LoggerAdapter::LoggerAdapter;
    void process(str& msg, lg::LogKwargs& kwargs) override {
        lg::LoggerAdapter::process(msg, kwargs);
        msg = str("[") + extra->at("ctx").__str__() + str("] ") + msg;
    }
};

void adapter_step(const Dict& step) {
    lg::Logger& logger = lg::getLogger(str(text(step, "logger")));
    std::optional<Dict> extra;
    if (const AnyObject* e = field(step, "extra")) extra = decode(*e).as<Dict>();
    const bool merge = field(step, "merge") && field(step, "merge")->__bool__();
    PrefixAdapter prefix(logger, extra, merge);
    lg::LoggerAdapter plain(logger, extra, merge);
    lg::LoggerAdapter& adapter = text(step, "kind") == "prefix" ? static_cast<lg::LoggerAdapter&>(prefix) : plain;

    const std::string method = text(step, "method");
    const str msg(text(step, "msg"));
    std::vector<AnyObject> args;
    if (const AnyObject* a = field(step, "args")) {
        const List& list = a->as<List>();
        for (std::size_t i = 0; i < list.size(); ++i) args.push_back(decode(list.at(i)));
    }
    Dict call_extra;
    const bool has_call_extra = field(step, "callextra") != nullptr;
    if (has_call_extra) call_extra = decode(*field(step, "callextra")).as<Dict>();
    auto call = [&](auto&&... keywords) {
        auto send = [&](auto&&... values) {
            if (method == "debug") adapter.debug(msg, values..., keywords...);
            else if (method == "info") adapter.info(msg, values..., keywords...);
            else if (method == "warning") adapter.warning(msg, values..., keywords...);
            else if (method == "error") adapter.error(msg, values..., keywords...);
            else if (method == "critical") adapter.critical(msg, values..., keywords...);
            else if (method == "exception") adapter.exception(msg, values..., keywords...);
            else adapter.log(int_field(step, "level"), msg, values..., keywords...);
        };
        switch (args.size()) {
        case 0: send(); break;
        case 1: send(args[0]); break;
        default: send(args[0], args[1]); break;
        }
    };
    auto with_extra = [&](auto&&... keywords) {
        if (has_call_extra) call(keywords..., kw::extra = call_extra);
        else call(keywords...);
    };
    if (field(step, "exc")) {
        try {
            throw ValueError(text(step, "exc"));
        } catch (...) {
            if (method == "exception") with_extra();
            else with_extra(kw::exc_info = true);
        }
    } else {
        with_extra();
    }
}

void run_step(const Dict& step) {
    const std::string op = text(step, "op");
    if (op == "basicConfig") {
        lg::BasicConfig options;
        if (field(step, "level")) options.level = int_field(step, "level");
        if (field(step, "format")) options.format = str(text(step, "format"));
        if (field(step, "datefmt")) options.datefmt = str(text(step, "datefmt"));
        if (field(step, "stream")) options.stream = &stream_named(text(step, "stream"));
        if (field(step, "filename")) options.filename = str(text(step, "filename"));
        if (field(step, "filemode")) options.filemode = str(text(step, "filemode"));
        if (field(step, "force")) options.force = field(step, "force")->__bool__();
        lg::basicConfig(options);
    } else if (op == "dictConfig") {
        lg::config::dictConfig(field(step, "config")->as<Dict>());
    } else if (op == "log" || op == "module") {
        log_step(step);
    } else if (op == "setLevel") {
        set_level(lg::getLogger(str(text(step, "logger"))), *field(step, "level"));
    } else if (op == "propagate") {
        lg::getLogger(str(text(step, "logger"))).set_propagate(field(step, "value")->__bool__());
    } else if (op == "addHandler") {
        lg::getLogger(str(text(step, "logger"))).addHandler(make_handler(field(step, "handler")->as<Dict>()));
    } else if (op == "loggerFilter") {
        lg::getLogger(str(text(step, "logger"))).addFilter(std::make_shared<lg::Filter>(str(text(step, "name"))));
    } else if (op == "disable") {
        lg::disable(int_field(step, "level"));
    } else if (op == "getLogger") {
        lg::getLogger(str(text(step, "logger")));
    } else if (op == "addLevelName") {
        lg::addLevelName(int_field(step, "level"), str(text(step, "name")));
    } else if (op == "show") {
        // Inspect a logger: levels, enabled-ness, repr, handlers.
        lg::Logger& logger = lg::getLogger(str(text(step, "logger")));
        std::string line = logger.__repr__().utf8() + " effective=" + std::to_string(logger.getEffectiveLevel()) +
            " disabled=" + (logger.disabled() ? "True" : "False") + " propagate=" + (logger.propagate() ? "True" : "False") +
            " handlers=" + std::to_string(logger.handlers().size()) + " hasHandlers=" + (logger.hasHandlers() ? "True" : "False");
        for (int level : {lg::DEBUG, lg::INFO, lg::WARNING, lg::ERROR, lg::CRITICAL}) line += logger.isEnabledFor(level) ? "1" : "0";
        print(line);
    } else if (op == "levelName") {
        print(lg::getLevelName(int_field(step, "level")));
    } else if (op == "child") {
        print(lg::getLogger(str(text(step, "logger"))).getChild(str(text(step, "suffix"))).name());
    } else if (op == "formatRecord") {
        Dict attributes;
        const AnyObject decoded = decode(*field(step, "record"));
        const Dict& given = decoded.as<Dict>();
        for (std::size_t i = 0; i < given.size(); ++i) attributes.set(given.key_at(i).value(), given.value_at(i));
        lg::LogRecord record = lg::makeLogRecord(attributes);
        std::optional<str> datefmt;
        if (field(step, "datefmt")) datefmt = str(text(step, "datefmt"));
        lg::Formatter formatter(str(text(step, "format")), datefmt);
        if (text(step, "converter") == "gmtime") formatter.converter = time::gmtime;
        if (field(step, "nomsec")) formatter.default_msec_format = std::nullopt;
        print(formatter.format(record));
    } else if (op == "formatter") {
        lg::Formatter formatter(str(text(step, "format")));
        print("ok");
    } else if (op == "adapter") {
        adapter_step(step);
    } else if (op == "adapterShow") {
        lg::LoggerAdapter adapter(lg::getLogger(str(text(step, "logger"))));
        if (const AnyObject* level = field(step, "setLevel")) {
            if (level->is<str>()) adapter.setLevel(level->as<str>());
            else adapter.setLevel(static_cast<int>(level->as<Int>().to_int64()));
        }
        std::string line = adapter.__repr__().utf8() + " name=" + adapter.name().utf8() +
            " effective=" + std::to_string(adapter.getEffectiveLevel()) +
            " logger=" + adapter.logger->__repr__().utf8() + " hasHandlers=" + (adapter.hasHandlers() ? "True" : "False") +
            " disable=" + std::to_string(adapter.manager().disable()) +
            " same_manager=" + (&adapter.manager() == &lg::getLogger(str("x")).manager() ? "True" : "False") + " ";
        for (int level : {lg::DEBUG, lg::INFO, lg::WARNING, lg::ERROR, lg::CRITICAL}) line += adapter.isEnabledFor(level) ? "1" : "0";
        print(line);
    } else if (op == "shutdown") {
        lg::shutdown();
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: logging_harness <scenario.json>\n";
        return 2;
    }
    std::ifstream in(argv[1]);
    std::stringstream buffer;
    buffer << in.rdbuf();
    const AnyObject steps = json::loads(buffer.str());
    const List& list = steps.as<List>();
    for (std::size_t i = 0; i < list.size(); ++i) {
        try {
            run_step(list.at(i).as<Dict>());
        } catch (const std::exception& e) {
            std::string type = "Exception";
            if (dynamic_cast<const KeyError*>(&e)) type = "KeyError";
            else if (dynamic_cast<const ValueError*>(&e)) type = "ValueError";
            else if (dynamic_cast<const TypeError*>(&e)) type = "TypeError";
            print(str("EXC:" + type + ": " + e.what()));
        }
    }
    sys::stdout_().flush();
    lg::shutdown();
    // The files the scenario wrote, in name order.
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(".")) {
        const std::string name = entry.path().filename().string();
        if (name != "scenario.json") names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        std::ifstream file(name, std::ios::binary);
        std::stringstream content;
        content << file.rdbuf();
        print(str("== " + name + " =="));
        print(str(content.str()), kw::end = "");
    }
    return 0;
}
