// Python's logging.config.dictConfig, following CPython's DictConfigurator: the same order
// (formatters, filters, handlers by name, loggers, root), the same treatment of existing
// loggers and handlers, and the same error messages. The cause of an error is nested in it
// (std::rethrow_if_nested), as Python chains it.
#include <pyish/logging.h>

#include <algorithm>
#include <map>
#include <set>

namespace pyish::logging::config {

namespace {

const AnyObject* get(const Dict& d, const char* key) {
    const str k(key);
    return d.contains(k) ? &d.at(k) : nullptr;
}

const Dict& section(const Dict& config, const char* key) {
    static const Dict empty;
    const AnyObject* value = get(config, key);
    return value ? value->as<Dict>() : empty;
}

std::string key_text(const Dict& d, std::size_t i) { return d.key_at(i).value().to_str().utf8(); }

// Python's logging._checkLevel.
int check_level(const AnyObject& level) {
    if (level.is<Int>()) return static_cast<int>(level.as<Int>().to_int64());
    if (level.is<str>()) {
        if (const auto found = levelNamed(level.as<str>())) return *found;
        throw ValueError("Unknown level: '" + level.as<str>().utf8() + "'");
    }
    throw TypeError("Level not an integer or a valid string: " + level.repr().utf8());
}

str text(const AnyObject& value) { return value.to_str(); }

bool truth(const AnyObject& value) { return value.__bool__(); }

// "ext://sys.stdout" and "ext://sys.stderr", as Python's BaseConfigurator.convert resolves them.
io::TextIOWrapper& stream_named(const AnyObject& value) {
    const std::string name = text(value).utf8();
    if (name == "ext://sys.stdout") return sys::stdout_();
    if (name == "ext://sys.stderr") return sys::stderr_();
    throw ValueError("Cannot resolve '" + name + "': only ext://sys.stdout and ext://sys.stderr are available");
}

// Runs fn; an exception from it becomes the cause of ValueError(message), as Python's
// "raise ValueError(...) from e".
template<typename Fn>
auto wrapped(const std::string& message, Fn&& fn) {
    try {
        return fn();
    } catch (...) {
        std::throw_with_nested(ValueError(message));
    }
}

struct configurator {
    const Dict& config;
    std::map<std::string, std::shared_ptr<Formatter>> formatters;
    std::map<std::string, std::shared_ptr<Filter>> filters;
    std::map<std::string, std::shared_ptr<Handler>> handlers;

    std::shared_ptr<Formatter> configure_formatter(const Dict& c) {
        if (get(c, "()")) throw ValueError("'()' factories are not supported");
        if (const AnyObject* cls = get(c, "class"); cls && text(*cls).utf8() != "logging.Formatter") {
            throw ValueError("Cannot resolve '" + text(*cls).utf8() + "'");
        }
        std::optional<str> fmt;
        std::optional<str> datefmt;
        if (const AnyObject* v = get(c, "format"); v && !v->is<NoneType>()) fmt = text(*v);
        if (const AnyObject* v = get(c, "datefmt"); v && !v->is<NoneType>()) datefmt = text(*v);
        char style = '%';
        if (const AnyObject* v = get(c, "style")) {
            const std::string s = text(*v).utf8();
            style = s.size() == 1 ? s[0] : '?';
        }
        const AnyObject* validate = get(c, "validate");
        return std::make_shared<Formatter>(fmt, datefmt, style, validate ? truth(*validate) : true);
    }

    std::shared_ptr<Filter> configure_filter(const Dict& c) {
        if (get(c, "()")) throw ValueError("'()' factories are not supported");
        const AnyObject* name = get(c, "name");
        return std::make_shared<Filter>(name ? text(*name) : str());
    }

    void add_filters(Filterer& target, const AnyObject& ids) {
        const List& list = ids.as<List>();
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string id = text(list.at(i)).utf8();
            wrapped("Unable to add filter '" + id + "'", [&] {
                const auto found = filters.find(id);
                if (found == filters.end()) throw KeyError("'" + id + "'");
                target.addFilter(found->second);
                return 0;
            });
        }
    }

    std::shared_ptr<Handler> configure_handler(const Dict& c) {
        std::shared_ptr<Formatter> formatter;
        if (const AnyObject* id = get(c, "formatter"); id && truth(*id)) {
            const std::string name = text(*id).utf8();
            formatter = wrapped("Unable to set formatter '" + name + "'", [&] {
                const auto found = formatters.find(name);
                if (found == formatters.end()) throw KeyError("'" + name + "'");
                return found->second;
            });
        }
        if (get(c, "()")) throw ValueError("'()' factories are not supported");
        const AnyObject* cls = get(c, "class");
        if (!cls) throw KeyError("'class'");
        const std::string kind = text(*cls).utf8();

        // The rest are the class's keyword arguments.
        std::map<std::string, const AnyObject*> kwargs;
        static const std::set<std::string> reserved{"class", "formatter", "level", "filters", "()", "."};
        for (std::size_t i = 0; i < c.size(); ++i) {
            const std::string key = key_text(c, i);
            if (!reserved.count(key)) kwargs[key] = &c.value_at(i);
        }
        auto take = [&](const char* name) -> const AnyObject* {
            const auto found = kwargs.find(name);
            if (found == kwargs.end()) return nullptr;
            const AnyObject* value = found->second;
            kwargs.erase(found);
            return value;
        };
        auto optional_text = [&](const char* name) -> std::optional<str> {
            const AnyObject* v = take(name);
            return v && !v->is<NoneType>() ? std::optional<str>(text(*v)) : std::nullopt;
        };
        const std::string short_name = kind.substr(kind.rfind('.') + 1);
        auto required_filename = [&]() {
            const AnyObject* filename = take("filename");
            if (!filename) {
                throw TypeError(short_name + ".__init__() missing 1 required positional argument: 'filename'");
            }
            return text(*filename);
        };

        std::shared_ptr<Handler> result;
        if (kind == "logging.StreamHandler") {
            const AnyObject* stream = take("stream");
            if (!stream) stream = take("strm");
            result = stream && !stream->is<NoneType>() ? std::make_shared<StreamHandler>(stream_named(*stream))
                                                       : std::make_shared<StreamHandler>();
        } else if (kind == "logging.FileHandler") {
            const str filename = required_filename();
            const std::optional<str> mode = optional_text("mode");
            const std::optional<str> encoding = optional_text("encoding");
            const AnyObject* delay = take("delay");
            const std::optional<str> errors = optional_text("errors");
            if (!kwargs.empty()) throw TypeError(short_name + ".__init__() got an unexpected keyword argument '" + kwargs.begin()->first + "'");
            result = std::make_shared<FileHandler>(filename, mode.value_or(str("a")), encoding, delay && truth(*delay), errors);
        } else if (kind == "logging.handlers.RotatingFileHandler") {
            const str filename = required_filename();
            const std::optional<str> mode = optional_text("mode");
            const AnyObject* max_bytes = take("maxBytes");
            const AnyObject* backup_count = take("backupCount");
            const std::optional<str> encoding = optional_text("encoding");
            const AnyObject* delay = take("delay");
            const std::optional<str> errors = optional_text("errors");
            result = std::make_shared<handlers::RotatingFileHandler>(filename, mode.value_or(str("a")),
                max_bytes ? max_bytes->as<Int>().to_int64() : 0,
                backup_count ? static_cast<int>(backup_count->as<Int>().to_int64()) : 0, encoding, delay && truth(*delay),
                errors);
        } else if (kind == "logging.NullHandler") {
            result = std::make_shared<NullHandler>();
        } else {
            throw ValueError("Cannot resolve '" + kind + "': pyish provides logging.StreamHandler, logging.FileHandler, "
                "logging.NullHandler and logging.handlers.RotatingFileHandler");
        }
        if (!kwargs.empty()) {
            throw TypeError(short_name + ".__init__() got an unexpected keyword argument '" + kwargs.begin()->first + "'");
        }
        if (formatter) result->setFormatter(formatter);
        if (const AnyObject* level = get(c, "level"); level && !level->is<NoneType>()) result->setLevel(check_level(*level));
        if (const AnyObject* ids = get(c, "filters"); ids && truth(*ids)) add_filters(*result, *ids);
        return result;
    }

    void common_logger_config(Logger& logger, const Dict& c, bool incremental) {
        if (const AnyObject* level = get(c, "level"); level && !level->is<NoneType>()) logger.setLevel(check_level(*level));
        if (incremental) return;
        for (const auto& h : logger.handlers()) logger.removeHandler(h);
        if (const AnyObject* ids = get(c, "handlers"); ids && truth(*ids)) {
            const List& list = ids->as<List>();
            for (std::size_t i = 0; i < list.size(); ++i) {
                const std::string id = text(list.at(i)).utf8();
                wrapped("Unable to add handler '" + id + "'", [&] {
                    const auto found = handlers.find(id);
                    if (found == handlers.end()) throw KeyError("'" + id + "'");
                    logger.addHandler(found->second);
                    return 0;
                });
            }
        }
        if (const AnyObject* ids = get(c, "filters"); ids && truth(*ids)) add_filters(logger, *ids);
    }

    void configure_logger(const str& name, const Dict& c, bool incremental) {
        Logger& logger = getLogger(name);
        common_logger_config(logger, c, incremental);
        logger.set_disabled(false);
        if (const AnyObject* propagate = get(c, "propagate"); propagate && !propagate->is<NoneType>()) {
            logger.set_propagate(truth(*propagate));
        }
    }
};

// Handlers configured by name, for incremental configuration (Python's logging._handlers).
std::map<std::string, std::weak_ptr<Handler>>& named_handlers() {
    static std::map<std::string, std::weak_ptr<Handler>> handlers;
    return handlers;
}

} // namespace

} // namespace pyish::logging::config

namespace pyish::logging::config {

void dictConfig(const Dict& config) {
    const AnyObject* version = get(config, "version");
    if (!version) throw ValueError("dictionary doesn't specify a version");
    if (!(version->is<Int>() && version->as<Int>() == Int(1))) throw ValueError("Unsupported version: " + text(*version).utf8());
    const AnyObject* incremental = get(config, "incremental");
    configurator c{config, {}, {}, {}};

    if (incremental && truth(*incremental)) {
        const Dict& handler_configs = section(config, "handlers");
        for (std::size_t i = 0; i < handler_configs.size(); ++i) {
            const std::string name = key_text(handler_configs, i);
            const auto found = named_handlers().find(name);
            std::shared_ptr<Handler> handler = found == named_handlers().end() ? nullptr : found->second.lock();
            if (!handler) throw ValueError("No handler found with name '" + name + "'");
            wrapped("Unable to configure handler '" + name + "'", [&] {
                const Dict& hc = handler_configs.value_at(i).as<Dict>();
                if (const AnyObject* level = get(hc, "level"); level && truth(*level)) handler->setLevel(check_level(*level));
                return 0;
            });
        }
        const Dict& logger_configs = section(config, "loggers");
        for (std::size_t i = 0; i < logger_configs.size(); ++i) {
            const str name(key_text(logger_configs, i));
            wrapped("Unable to configure logger '" + name.utf8() + "'", [&] {
                c.configure_logger(name, logger_configs.value_at(i).as<Dict>(), true);
                return 0;
            });
        }
        if (const AnyObject* root_config = get(config, "root"); root_config && truth(*root_config)) {
            wrapped("Unable to configure root logger", [&] {
                c.common_logger_config(root(), root_config->as<Dict>(), true);
                return 0;
            });
        }
        return;
    }

    const AnyObject* disable_existing = get(config, "disable_existing_loggers");
    const bool disable = disable_existing ? truth(*disable_existing) : true;
    // Python's _clearExistingHandlers: every handler made so far is flushed and closed.
    named_handlers().clear();
    shutdown();

    const Dict& formatter_configs = section(config, "formatters");
    for (std::size_t i = 0; i < formatter_configs.size(); ++i) {
        const std::string name = key_text(formatter_configs, i);
        c.formatters[name] = wrapped("Unable to configure formatter '" + name + "'",
            [&] { return c.configure_formatter(formatter_configs.value_at(i).as<Dict>()); });
    }
    const Dict& filter_configs = section(config, "filters");
    for (std::size_t i = 0; i < filter_configs.size(); ++i) {
        const std::string name = key_text(filter_configs, i);
        c.filters[name] = wrapped("Unable to configure filter '" + name + "'",
            [&] { return c.configure_filter(filter_configs.value_at(i).as<Dict>()); });
    }
    const Dict& handler_configs = section(config, "handlers");
    std::vector<std::pair<std::string, std::size_t>> by_name;
    for (std::size_t i = 0; i < handler_configs.size(); ++i) by_name.emplace_back(key_text(handler_configs, i), i);
    std::sort(by_name.begin(), by_name.end());
    for (const auto& [name, i] : by_name) {
        auto handler = wrapped("Unable to configure handler '" + name + "'",
            [&] { return c.configure_handler(handler_configs.value_at(i).as<Dict>()); });
        handler->set_name(str(name));
        c.handlers[name] = handler;
        named_handlers()[name] = handler;
    }

    // Loggers: those made before and not named here are disabled (if disable_existing_loggers),
    // except children of the ones named, which are reset to pass everything up.
    std::vector<std::string> existing = detail::logger_names();
    std::vector<std::string> children;
    const Dict& logger_configs = section(config, "loggers");
    for (std::size_t i = 0; i < logger_configs.size(); ++i) {
        const std::string name = key_text(logger_configs, i);
        const auto found = std::find(existing.begin(), existing.end(), name);
        if (found != existing.end()) {
            const std::string prefixed = name + ".";
            for (auto it = found + 1; it != existing.end(); ++it) {
                if (it->compare(0, prefixed.size(), prefixed) == 0) children.push_back(*it);
            }
            existing.erase(found);
        }
        wrapped("Unable to configure logger '" + name + "'", [&] {
            c.configure_logger(str(name), logger_configs.value_at(i).as<Dict>(), false);
            return 0;
        });
    }
    for (const std::string& name : existing) {
        Logger& logger = getLogger(str(name));
        if (std::find(children.begin(), children.end(), name) != children.end()) {
            logger.setLevel(NOTSET);
            for (const auto& h : logger.handlers()) logger.removeHandler(h);
            logger.set_propagate(true);
        } else {
            logger.set_disabled(disable);
        }
    }
    if (const AnyObject* root_config = get(config, "root"); root_config && truth(*root_config)) {
        wrapped("Unable to configure root logger", [&] {
            c.common_logger_config(root(), root_config->as<Dict>(), false);
            return 0;
        });
    }
}

} // namespace pyish::logging::config
