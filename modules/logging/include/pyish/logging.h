#pragma once

// Python's logging (and logging.handlers' RotatingFileHandler, and logging.config's
// dictConfig) for pyish. The names, defaults and behavior are Python's:
//
//     auto& log = pyish::logging::getLogger("app.db");
//     log.info("loaded %d rows from %s", n, path);      // formatted only if emitted
//     log.debug("cache %r", key);                       // a disabled call is one comparison
//     log.error("failed: %s", why, kw::exc_info = true);
//
//     logging::basicConfig({.level = logging::INFO, .format = "%(asctime)s %(levelname)s %(message)s"});
//
// Loggers live for the whole program (getLogger returns a reference); handlers, formatters
// and filters are shared, as Python's objects are. Declarations and the fast path only; the
// rest is in libpyish-logging.

#include <pyish.h>
#include <pyish/time.h>

#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <source_location>
#include <string>
#include <vector>

namespace pyish::logging {

inline constexpr int CRITICAL = 50;
inline constexpr int FATAL = CRITICAL;
inline constexpr int ERROR = 40;
inline constexpr int WARNING = 30;
inline constexpr int WARN = WARNING;
inline constexpr int INFO = 20;
inline constexpr int DEBUG = 10;
inline constexpr int NOTSET = 0;

// "%(levelname)s:%(name)s:%(message)s", what basicConfig uses by default.
inline constexpr const char* BASIC_FORMAT = "%(levelname)s:%(name)s:%(message)s";

// Python's logging.raiseExceptions: whether errors while emitting are reported on stderr.
extern std::atomic<bool> raiseExceptions;

// The level's name ("INFO"), or "Level <n>" for one without a name.
str getLevelName(int level);
// The level a name stands for, as Python's getLevelName("INFO") and _checkLevel.
std::optional<int> levelNamed(const str& name);
void addLevelName(int level, const str& name);

// One logging event, as Python's LogRecord. Formatter.format sets message and asctime.
struct LogRecord {
    str name;
    str msg;
    AnyObject args;  // a Tuple, or the Dict when the only argument is a non-empty Dict
    int levelno = NOTSET;
    str levelname;
    str pathname;
    str filename;
    str module;
    int lineno = 0;
    str funcName;
    double created = 0.0;
    double msecs = 0.0;
    double relativeCreated = 0.0;
    std::uint64_t thread = 0;
    str threadName;
    str processName;
    long process = 0;
    std::exception_ptr exc_info;
    std::optional<str> exc_text;
    std::optional<str> stack_info;
    Dict extra;  // what Python adds to the record's __dict__
    std::optional<str> message;
    std::optional<str> asctime;

    // msg % args, or msg when there are no arguments.
    str getMessage() const;
    str __repr__() const;  // <LogRecord: name, level, pathname, lineno, "msg">
};

// The value of a record attribute by its Python name (as format strings see them), or false.
bool record_attribute(const LogRecord& record, std::string_view name, AnyObject& value);

// Python's logging.makeLogRecord: a record with these attributes (and the rest defaulted).
LogRecord makeLogRecord(const Dict& attributes);

class Formatter {
public:
    // fmt defaults to "%(message)s". style is '%' (pyish formats with %, as its log calls do).
    explicit Formatter(std::optional<str> fmt = std::nullopt, std::optional<str> datefmt = std::nullopt,
        char style = '%', bool validate = true);
    virtual ~Formatter() = default;

    // Sets record.message (and asctime, when the format uses it) and returns the line.
    virtual str format(LogRecord& record) const;
    virtual str formatTime(const LogRecord& record, const std::optional<str>& datefmt = std::nullopt) const;
    virtual str formatException(std::exception_ptr exc_info) const;
    virtual str formatStack(const str& stack_info) const { return stack_info; }
    str formatMessage(const LogRecord& record) const;
    bool usesTime() const;

    const str& fmt() const noexcept { return fmt_; }
    const std::optional<str>& datefmt() const noexcept { return datefmt_; }

    // As Python's class attributes.
    time::struct_time (*converter)(std::optional<double>) = time::localtime;
    str default_time_format = str("%Y-%m-%d %H:%M:%S");
    std::optional<str> default_msec_format = str("%s,%03d");

private:
    str fmt_;
    std::optional<str> datefmt_;
    bool uses_time_ = false;
};

// Python's Filter: passes records from the logger named name and its children (all, if empty).
class Filter {
public:
    explicit Filter(str name = str()) : name_(std::move(name)) {}
    virtual ~Filter() = default;
    virtual bool filter(const LogRecord& record) const;
    const str& name() const noexcept { return name_; }

private:
    str name_;
};

// What loggers and handlers share: a list of filters, each a Filter or a callable.
class Filterer {
public:
    using function = std::function<bool(const LogRecord&)>;
    void addFilter(std::shared_ptr<Filter> filter);
    void addFilter(function filter);
    void removeFilter(const std::shared_ptr<Filter>& filter);
    bool filter(const LogRecord& record) const;

protected:
    struct entry {
        std::shared_ptr<Filter> object;
        function callable;
    };
    std::vector<entry> filters_;
    mutable std::mutex filters_mutex_;
};

class Handler : public Filterer {
public:
    explicit Handler(int level = NOTSET);
    virtual ~Handler();

    // Filters, then emits under the handler's lock. True if the record passed the filters.
    bool handle(LogRecord& record);
    virtual void emit(LogRecord& record) = 0;
    virtual void flush() {}
    virtual void close();
    // Reports an error raised while emitting (on stderr, when raiseExceptions is set).
    virtual void handleError(const LogRecord& record);

    str format(LogRecord& record) const;
    void setFormatter(std::shared_ptr<Formatter> formatter);
    // handler.setFormatter(Formatter("%(message)s")), as in Python (a Formatter of a derived
    // class keeps its type).
    template<typename F, typename = std::enable_if_t<std::is_base_of_v<Formatter, F>>>
    void setFormatter(F formatter) { setFormatter(std::make_shared<F>(std::move(formatter))); }
    std::shared_ptr<Formatter> formatter() const;
    void setLevel(int level);
    void setLevel(const str& level);
    int level() const noexcept { return level_.load(std::memory_order_relaxed); }
    void set_name(const str& name);
    str get_name() const;

protected:
    std::recursive_mutex lock_;

private:
    std::atomic<int> level_;
    std::shared_ptr<Formatter> formatter_;
    str name_;
    mutable std::mutex config_mutex_;
};

// Writes each record, then a terminator, to a text stream (sys.stderr by default), flushing
// after each.
class StreamHandler : public Handler {
public:
    StreamHandler();  // sys.stderr
    explicit StreamHandler(io::TextIOWrapper& stream);
    void emit(LogRecord& record) override;
    void flush() override;
    io::TextIOWrapper* setStream(io::TextIOWrapper& stream);  // returns the old one
    io::TextIOWrapper* stream() const noexcept { return stream_; }
    str terminator = str("\n");

protected:
    io::TextIOWrapper* stream_ = nullptr;
};

// A StreamHandler that opens (in mode "a" by default) and owns a file; with delay, only when
// the first record arrives.
class FileHandler : public StreamHandler {
public:
    explicit FileHandler(const str& filename, const str& mode = str("a"), std::optional<str> encoding = std::nullopt,
        bool delay = false, std::optional<str> errors = std::nullopt);
    ~FileHandler() override;
    void emit(LogRecord& record) override;
    void close() override;
    const str& baseFilename() const noexcept { return base_filename_; }

protected:
    void open_file();
    str base_filename_;
    str mode_;
    std::optional<str> encoding_;
    std::optional<str> errors_;
    std::unique_ptr<io::TextIOWrapper> file_;
    bool closed_ = false;
};

class NullHandler : public Handler {
public:
    void emit(LogRecord&) override {}
};

namespace handlers {

// Python's logging.handlers.RotatingFileHandler: when the next record would take the file to
// maxBytes, it becomes name.1 (name.1 becomes name.2, and so on, up to backupCount).
class RotatingFileHandler : public FileHandler {
public:
    explicit RotatingFileHandler(const str& filename, const str& mode = str("a"), long long maxBytes = 0,
        int backupCount = 0, std::optional<str> encoding = std::nullopt, bool delay = false,
        std::optional<str> errors = std::nullopt);
    void emit(LogRecord& record) override;
    bool shouldRollover(LogRecord& record);
    void doRollover();

private:
    long long max_bytes_;
    int backup_count_;
};

} // namespace handlers

class Logger;

namespace detail {

// Bumped whenever a level, disable() or the hierarchy changes, so that loggers recompute
// their cached thresholds.
extern std::atomic<std::uint64_t> generation;

// The message argument of a log call: its text, and where the call is.
struct message {
    template<typename T>
    message(const T& text, std::source_location where = std::source_location::current())
        : text(to_text(text)), where(where) {}

    str text;
    std::source_location where;

private:
    template<typename T>
    static str to_text(const T& value) {
        if constexpr (std::is_convertible_v<const T&, str>) return str(value);
        else return value.to_str();
    }
};

struct call_options {
    std::exception_ptr exc_info;
    bool stack_info = false;
    const Dict* extra = nullptr;
};

} // namespace detail

} // namespace pyish::logging

// The keyword arguments of log calls, written last, as in Python:
//     log.error("failed", kw::exc_info = true, kw::extra = fields);
namespace pyish::kw {

struct exc_info_arg { std::exception_ptr value; };
struct extra_arg { const Dict* value; };
struct stack_info_arg { bool value; };
struct stacklevel_arg { int value; };

struct exc_info_keyword {
    // True takes the exception being handled, as Python's exc_info=True.
    exc_info_arg operator=(bool value) const { return {value ? std::current_exception() : nullptr}; }
    exc_info_arg operator=(std::exception_ptr value) const { return {std::move(value)}; }
};
struct extra_keyword {
    extra_arg operator=(const Dict& value) const { return {&value}; }
};
struct stack_info_keyword {
    stack_info_arg operator=(bool value) const { return {value}; }
};
struct stacklevel_keyword {
    stacklevel_arg operator=(int value) const { return {value}; }
};

inline constexpr exc_info_keyword exc_info{};
inline constexpr extra_keyword extra{};
inline constexpr stack_info_keyword stack_info{};
inline constexpr stacklevel_keyword stacklevel{};  // accepted; C++ has no frames to skip

} // namespace pyish::kw

namespace pyish::logging {

namespace detail {

template<typename T>
inline constexpr bool is_log_keyword_v = std::is_same_v<T, kw::exc_info_arg> || std::is_same_v<T, kw::extra_arg> ||
    std::is_same_v<T, kw::stack_info_arg> || std::is_same_v<T, kw::stacklevel_arg>;

template<typename... Args>
inline void collect(std::vector<AnyObject>& args, call_options& options, const Args&... values) {
    auto one = [&](const auto& value) {
        using U = std::remove_cv_t<std::remove_reference_t<decltype(value)>>;
        if constexpr (std::is_same_v<U, kw::exc_info_arg>) options.exc_info = value.value;
        else if constexpr (std::is_same_v<U, kw::extra_arg>) options.extra = value.value;
        else if constexpr (std::is_same_v<U, kw::stack_info_arg>) options.stack_info = value.value;
        else if constexpr (std::is_same_v<U, kw::stacklevel_arg>) (void)value;
        else args.emplace_back(value);
    };
    (one(values), ...);
}

} // namespace detail

class Logger : public Filterer {
public:
    const str& name() const noexcept { return name_; }
    Logger* parent() const noexcept { return parent_.load(std::memory_order_acquire); }

    void setLevel(int level);
    void setLevel(const str& level);
    int level() const noexcept { return level_.load(std::memory_order_relaxed); }
    int getEffectiveLevel() const;
    // As Python's: not disabled, above logging.disable()'s level, and at or above the
    // effective level. Inline and cached: a disabled call costs this comparison.
    bool isEnabledFor(int level) const {
        if (cached_generation_.load(std::memory_order_acquire) != detail::generation.load(std::memory_order_acquire)) {
            refresh_threshold();
        }
        return level >= threshold_.load(std::memory_order_relaxed);
    }

    void addHandler(std::shared_ptr<Handler> handler);
    void removeHandler(const std::shared_ptr<Handler>& handler);
    std::vector<std::shared_ptr<Handler>> handlers() const;
    bool hasHandlers() const;

    bool propagate() const noexcept { return propagate_.load(std::memory_order_relaxed); }
    void set_propagate(bool value) { propagate_.store(value, std::memory_order_relaxed); }
    bool disabled() const noexcept { return disabled_.load(std::memory_order_relaxed); }
    void set_disabled(bool value);

    Logger& getChild(const str& suffix);

    template<typename... Args>
    void debug(detail::message msg, const Args&... args) { if (isEnabledFor(DEBUG)) log_(DEBUG, msg, args...); }
    template<typename... Args>
    void info(detail::message msg, const Args&... args) { if (isEnabledFor(INFO)) log_(INFO, msg, args...); }
    template<typename... Args>
    void warning(detail::message msg, const Args&... args) { if (isEnabledFor(WARNING)) log_(WARNING, msg, args...); }
    template<typename... Args>
    void error(detail::message msg, const Args&... args) { if (isEnabledFor(ERROR)) log_(ERROR, msg, args...); }
    template<typename... Args>
    void critical(detail::message msg, const Args&... args) { if (isEnabledFor(CRITICAL)) log_(CRITICAL, msg, args...); }
    template<typename... Args>
    void fatal(detail::message msg, const Args&... args) { critical(std::move(msg), args...); }
    // error() with the exception being handled, as Python's Logger.exception.
    template<typename... Args>
    void exception(detail::message msg, const Args&... args) {
        if (isEnabledFor(ERROR)) log_(ERROR, msg, args..., kw::exc_info = true);
    }
    template<typename... Args>
    void log(int level, detail::message msg, const Args&... args) {
        if (isEnabledFor(level)) log_(level, msg, args...);
    }

    // Python's Logger.makeRecord and handle (filters, then the handlers up the hierarchy).
    LogRecord makeRecord(int level, const detail::message& msg, AnyObject args, const detail::call_options& options) const;
    void handle(LogRecord& record);
    void callHandlers(LogRecord& record);

    str __repr__() const;  // <Logger app.db (INFO)>

    // Python's Logger.manager: the registry the logger belongs to.
    class Manager& manager() const;

private:
    friend struct manager_access;
    friend class LoggerAdapter;
    explicit Logger(str name, int level = NOTSET);
    template<typename... Args>
    void log_(int level, const detail::message& msg, const Args&... args) {
        std::vector<AnyObject> items;
        detail::call_options options;
        items.reserve(sizeof...(Args));
        detail::collect(items, options, args...);
        emit_call(level, msg, std::move(items), options);
    }
    void emit_call(int level, const detail::message& msg, std::vector<AnyObject> args, const detail::call_options& options);
    void refresh_threshold() const;

    str name_;
    std::atomic<int> level_;
    std::atomic<Logger*> parent_{nullptr};  // changes when a logger between is made later
    std::atomic<bool> propagate_{true};
    std::atomic<bool> disabled_{false};
    std::vector<std::shared_ptr<Handler>> handlers_;
    mutable std::mutex handlers_mutex_;
    mutable std::atomic<int> threshold_{0};
    mutable std::atomic<std::uint64_t> cached_generation_{~std::uint64_t{0}};
};

// The logger with this name (the root logger for "" or "root"), made on first use.
Logger& getLogger(const str& name = str());
Logger& root();

// Python's logging.Manager: the registry of loggers (Logger::manager() and
// LoggerAdapter::manager() return it). There is one, as in Python.
class Manager {
public:
    Logger& root() const;
    Logger& getLogger(const str& name) const;
    int disable() const;                  // the level logging.disable() set
    std::vector<str> loggerDict() const;  // the names of the loggers made so far
};

// ——— LoggerAdapter ———

// The keyword arguments of a log call, as LoggerAdapter::process sees them (Python's kwargs
// dict). extra is nullptr when absent or None; otherwise it points at the call's Dict, the
// adapter's, or one these kwargs own (set_extra).
struct LogKwargs {
    std::exception_ptr exc_info;
    bool stack_info = false;
    const Dict* extra = nullptr;

    LogKwargs() = default;
    LogKwargs(const LogKwargs&) = delete;
    LogKwargs& operator=(const LogKwargs&) = delete;

    void set_extra(Dict value) {
        owned_ = std::move(value);
        extra = &*owned_;
    }

private:
    std::optional<Dict> owned_;
};

// Python's logging.LoggerAdapter: a logger that adds context to every call. The default
// process() puts the adapter's extra in each record (with merge_extra, the call's extra is
// merged over it, as in Python 3.13); override process() to change the message or the
// keyword arguments. A disabled call costs what it costs on the Logger: the level test, before
// anything else is done. Adapters are cheap to make (no registry, no lock) and may be used from
// any thread.
//
//     logging::LoggerAdapter log(logging::getLogger("engine"), Dict{{"request", id}});
//     log.info("page %s done", page);  // the record has record.request == id
class LoggerAdapter {
public:
    explicit LoggerAdapter(Logger& logger, std::optional<Dict> extra = std::nullopt, bool merge_extra = false)
        : logger(&logger), extra(std::move(extra)), merge_extra(merge_extra) {}
    virtual ~LoggerAdapter() = default;
    LoggerAdapter(const LoggerAdapter&) = default;
    LoggerAdapter& operator=(const LoggerAdapter&) = default;

    Logger* logger;
    std::optional<Dict> extra;  // nullopt is None
    bool merge_extra;

    // Python returns (msg, kwargs); here process() changes them in place.
    virtual void process(str& msg, LogKwargs& kwargs);

    template<typename... Args>
    void debug(const detail::message& msg, const Args&... args) { if (logger->isEnabledFor(DEBUG)) emit_(DEBUG, msg, args...); }
    template<typename... Args>
    void info(const detail::message& msg, const Args&... args) { if (logger->isEnabledFor(INFO)) emit_(INFO, msg, args...); }
    template<typename... Args>
    void warning(const detail::message& msg, const Args&... args) { if (logger->isEnabledFor(WARNING)) emit_(WARNING, msg, args...); }
    template<typename... Args>
    void error(const detail::message& msg, const Args&... args) { if (logger->isEnabledFor(ERROR)) emit_(ERROR, msg, args...); }
    template<typename... Args>
    void critical(const detail::message& msg, const Args&... args) { if (logger->isEnabledFor(CRITICAL)) emit_(CRITICAL, msg, args...); }
    // error() with the exception being handled (exc_info=True unless the call gives one).
    template<typename... Args>
    void exception(const detail::message& msg, const Args&... args) {
        if (logger->isEnabledFor(ERROR)) emit_(ERROR, msg, kw::exc_info = true, args...);
    }
    template<typename... Args>
    void log(int level, const detail::message& msg, const Args&... args) {
        if (logger->isEnabledFor(level)) emit_(level, msg, args...);
    }

    bool isEnabledFor(int level) const { return logger->isEnabledFor(level); }
    void setLevel(int level) { logger->setLevel(level); }
    void setLevel(const str& level) { logger->setLevel(level); }
    int getEffectiveLevel() const { return logger->getEffectiveLevel(); }
    bool hasHandlers() const { return logger->hasHandlers(); }
    Manager& manager() const { return logger->manager(); }
    const str& name() const noexcept { return logger->name(); }

    virtual str __repr__() const;  // <LoggerAdapter engine (INFO)>

private:
    template<typename... Args>
    void emit_(int level, const detail::message& msg, const Args&... args) {
        std::vector<AnyObject> items;
        detail::call_options options;
        items.reserve(sizeof...(Args));
        detail::collect(items, options, args...);
        LogKwargs kwargs;
        kwargs.exc_info = std::move(options.exc_info);
        kwargs.stack_info = options.stack_info;
        kwargs.extra = options.extra;
        emit_processed_(level, msg, std::move(items), kwargs);
    }
    void emit_processed_(int level, const detail::message& msg, std::vector<AnyObject> args, LogKwargs& kwargs);
};

// Python's basicConfig keyword arguments. Designated initializers must follow this order:
//     basicConfig({.level = INFO, .format = "...", .stream = &sys::stdout_()});
struct BasicConfig {
    std::optional<int> level;
    std::optional<str> format;
    std::optional<str> datefmt;
    char style = '%';
    io::TextIOWrapper* stream = nullptr;
    std::optional<str> filename;
    str filemode = str("a");
    std::vector<std::shared_ptr<Handler>> handlers;
    bool force = false;
    std::optional<str> encoding;
    std::optional<str> errors;
};

// Configures the root logger, unless it already has handlers (or force is set).
void basicConfig(const BasicConfig& options = {});

// The module-level calls log on the root logger, configuring it first if it has no handlers.
namespace detail {
void ensure_configured();
std::vector<std::string> logger_names();  // the loggers made so far, sorted
}
template<typename... Args>
void debug(detail::message msg, const Args&... args) { detail::ensure_configured(); root().debug(std::move(msg), args...); }
template<typename... Args>
void info(detail::message msg, const Args&... args) { detail::ensure_configured(); root().info(std::move(msg), args...); }
template<typename... Args>
void warning(detail::message msg, const Args&... args) { detail::ensure_configured(); root().warning(std::move(msg), args...); }
template<typename... Args>
void error(detail::message msg, const Args&... args) { detail::ensure_configured(); root().error(std::move(msg), args...); }
template<typename... Args>
void critical(detail::message msg, const Args&... args) { detail::ensure_configured(); root().critical(std::move(msg), args...); }
template<typename... Args>
void exception(detail::message msg, const Args&... args) { detail::ensure_configured(); root().exception(std::move(msg), args...); }
template<typename... Args>
void log(int level, detail::message msg, const Args&... args) { detail::ensure_configured(); root().log(level, std::move(msg), args...); }

// Python's logging.disable: drops everything at or below level, everywhere.
void disable(int level = CRITICAL);
// Flushes and closes every handler (also done at exit).
void shutdown();

// Used when no handler is found: WARNING and above to sys.stderr, the message only.
extern std::shared_ptr<Handler> lastResort;

namespace config {
// Python's logging.config.dictConfig (schema version 1): formatters, filters, handlers
// (logging.StreamHandler, logging.FileHandler, logging.NullHandler and
// logging.handlers.RotatingFileHandler), loggers, root, incremental and
// disable_existing_loggers.
void dictConfig(const Dict& config);
} // namespace config

} // namespace pyish::logging
