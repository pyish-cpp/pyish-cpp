// Python's logging for pyish, following CPython's Lib/logging/__init__.py: the same record
// attributes, formatting, handler locking and error reporting, logger hierarchy (with
// placeholders' fix-ups), propagation, lastResort and basicConfig.
#include <pyish/logging.h>

#include <cxxabi.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <typeinfo>
#include <unordered_map>

namespace pyish::logging {

std::atomic<bool> raiseExceptions{true};
std::atomic<std::uint64_t> detail::generation{0};

namespace {

// Python's logging._lock: guards levels' names, the logger hierarchy and configuration.
std::recursive_mutex& module_lock() {
    static std::recursive_mutex lock;
    return lock;
}

void bump_generation() { detail::generation.fetch_add(1, std::memory_order_acq_rel); }

struct level_names {
    std::map<int, std::string> to_name{{CRITICAL, "CRITICAL"}, {ERROR, "ERROR"}, {WARNING, "WARNING"},
        {INFO, "INFO"}, {DEBUG, "DEBUG"}, {NOTSET, "NOTSET"}};
    std::map<std::string, int> to_level{{"CRITICAL", CRITICAL}, {"FATAL", FATAL}, {"ERROR", ERROR}, {"WARN", WARNING},
        {"WARNING", WARNING}, {"INFO", INFO}, {"DEBUG", DEBUG}, {"NOTSET", NOTSET}};
};

level_names& names() {
    static level_names n;
    return n;
}

// Python's _checkLevel.
int check_level(const str& level) {
    if (const auto found = levelNamed(level)) return *found;
    throw ValueError("Unknown level: '" + level.utf8() + "'");
}

const std::int64_t start_time_ns = time::time_ns();  // Python's logging._startTime

std::atomic<int> disable_level{NOTSET};  // Python's manager.disable

// Handlers alive, for shutdown() (Python's _handlerList).
std::mutex& registry_mutex() {
    static std::mutex m;
    return m;
}
std::vector<Handler*>& registry() {
    static std::vector<Handler*> handlers;
    return handlers;
}

// The name of the type of the exception in p, as Python prints it: pyish's exceptions by
// their Python names, others by their C++ type.
std::string exception_line(std::exception_ptr p) {
    try {
        std::rethrow_exception(p);
    } catch (const std::exception& e) {
        const char* mangled = typeid(e).name();
        int status = 0;
        std::unique_ptr<char, void (*)(void*)> demangled(abi::__cxa_demangle(mangled, nullptr, nullptr, &status), std::free);
        std::string type = status == 0 ? demangled.get() : mangled;
        if (type.rfind("pyish::", 0) == 0) type.erase(0, 7);
        const std::string what = e.what();
        return what.empty() ? type : type + ": " + what;
    } catch (...) {
        return "unknown exception";
    }
}

std::uint64_t thread_ident() {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pthread_self()));
}

str thread_name() {
#ifdef __APPLE__
    if (pthread_main_np()) return str("MainThread");
#else
    if (static_cast<pid_t>(::gettid()) == ::getpid()) return str("MainThread");
#endif
    char name[64] = {};
    if (pthread_getname_np(pthread_self(), name, sizeof name) == 0 && name[0]) return str(name);
    return str("Thread");
}

// The function's name in a source_location's signature ("void app::load(int) const" is
// "load"). The parameter list is the last parenthesized group: earlier ones can be scopes, as
// in "(anonymous namespace)".
str function_name(const char* signature) {
    std::string_view s(signature);
    const auto close = s.rfind(')');
    if (close == std::string_view::npos) return str(s);
    int depth = 0;
    std::size_t open = close;
    for (std::size_t i = close + 1; i-- > 0;) {
        if (s[i] == ')') ++depth;
        if (s[i] == '(' && --depth == 0) {
            open = i;
            break;
        }
    }
    s = s.substr(0, open);
    const auto space = s.find_last_of(' ');
    if (space != std::string_view::npos) s.remove_prefix(space + 1);
    const auto scope = s.rfind("::");
    if (scope != std::string_view::npos) s.remove_prefix(scope + 2);
    return str(s);
}

bool is_record_field(std::string_view key) {
    static const std::set<std::string_view> fields{"name", "msg", "args", "levelname", "levelno", "pathname",
        "filename", "module", "exc_info", "exc_text", "stack_info", "lineno", "funcName", "created", "msecs",
        "relativeCreated", "thread", "threadName", "processName", "process", "taskName"};
    return fields.count(key) > 0;
}

AnyObject optional_text(const std::optional<str>& text) { return text ? AnyObject(*text) : AnyObject(None); }

const Formatter& default_formatter() {
    static const Formatter formatter;
    return formatter;
}

} // namespace

// ===== levels =====

str getLevelName(int level) {
    std::lock_guard<std::recursive_mutex> lock(module_lock());
    const auto found = names().to_name.find(level);
    if (found != names().to_name.end()) return str(found->second);
    return str("Level " + std::to_string(level));
}

std::optional<int> levelNamed(const str& name) {
    std::lock_guard<std::recursive_mutex> lock(module_lock());
    const auto found = names().to_level.find(name.utf8());
    if (found == names().to_level.end()) return std::nullopt;
    return found->second;
}

void addLevelName(int level, const str& name) {
    std::lock_guard<std::recursive_mutex> lock(module_lock());
    names().to_name[level] = name.utf8();
    names().to_level[name.utf8()] = level;
}

// ===== LogRecord =====

str LogRecord::getMessage() const {
    // As Python's "if self.args": no arguments (or empty ones) leave msg as it is.
    if (!args.__bool__()) return msg;
    return msg % args;
}

str LogRecord::__repr__() const {
    return str("<LogRecord: " + name.utf8() + ", " + std::to_string(levelno) + ", " + pathname.utf8() + ", " +
        std::to_string(lineno) + ", " + msg.__repr__().utf8() + ">");
}

bool record_attribute(const LogRecord& r, std::string_view key, AnyObject& value) {
    switch (key.empty() ? '\0' : key.front()) {
    case 'a':
        if (key == "args") { value = r.args; return true; }
        if (key == "asctime" && r.asctime) { value = AnyObject(*r.asctime); return true; }
        break;
    case 'c':
        if (key == "created") { value = AnyObject(Float(r.created)); return true; }
        break;
    case 'e':
        if (key == "exc_text") { value = optional_text(r.exc_text); return true; }
        if (key == "exc_info") {
            value = r.exc_info ? AnyObject(str(exception_line(r.exc_info))) : AnyObject(None);
            return true;
        }
        break;
    case 'f':
        if (key == "filename") { value = AnyObject(r.filename); return true; }
        if (key == "funcName") { value = AnyObject(r.funcName); return true; }
        break;
    case 'l':
        if (key == "levelname") { value = AnyObject(r.levelname); return true; }
        if (key == "levelno") { value = AnyObject(Int(r.levelno)); return true; }
        if (key == "lineno") { value = AnyObject(Int(r.lineno)); return true; }
        break;
    case 'm':
        if (key == "message" && r.message) { value = AnyObject(*r.message); return true; }
        if (key == "msg") { value = AnyObject(r.msg); return true; }
        if (key == "msecs") { value = AnyObject(Float(r.msecs)); return true; }
        if (key == "module") { value = AnyObject(r.module); return true; }
        break;
    case 'n':
        if (key == "name") { value = AnyObject(r.name); return true; }
        break;
    case 'p':
        if (key == "pathname") { value = AnyObject(r.pathname); return true; }
        if (key == "process") { value = AnyObject(Int(static_cast<long long>(r.process))); return true; }
        if (key == "processName") { value = AnyObject(r.processName); return true; }
        break;
    case 'r':
        if (key == "relativeCreated") { value = AnyObject(Float(r.relativeCreated)); return true; }
        break;
    case 's':
        if (key == "stack_info") { value = optional_text(r.stack_info); return true; }
        break;
    case 't':
        if (key == "thread") { value = AnyObject(Int(static_cast<long long>(r.thread & 0x7FFFFFFFFFFFFFFFULL))); return true; }
        if (key == "threadName") { value = AnyObject(r.threadName); return true; }
        if (key == "taskName") { value = AnyObject(None); return true; }
        break;
    default:
        break;
    }
    const str name(key);
    if (r.extra.size() > 0 && r.extra.contains(name)) {
        value = r.extra.at(name);
        return true;
    }
    return false;
}

LogRecord makeLogRecord(const Dict& attributes) {
    LogRecord r;
    r.name = str("");
    r.msg = str("");
    r.args = AnyObject(Tuple());
    r.levelno = NOTSET;
    r.levelname = getLevelName(NOTSET);
    const std::int64_t now = time::time_ns();
    r.created = static_cast<double>(now) / 1e9;
    r.msecs = static_cast<double>((now % 1000000000) / 1000000);
    r.relativeCreated = static_cast<double>(now - start_time_ns) / 1e6;
    r.thread = thread_ident();
    r.threadName = thread_name();
    r.processName = str("MainProcess");
    r.process = static_cast<long>(::getpid());
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        const std::string key = attributes.key_at(i).value().to_str().utf8();
        const AnyObject& v = attributes.value_at(i);
        auto number = [&]() { return v.is<Float>() ? v.as<Float>().value() : static_cast<double>(v.as<Int>().to_int64()); };
        if (key == "name") r.name = v.to_str();
        else if (key == "msg") r.msg = v.to_str();
        else if (key == "args") r.args = v;
        else if (key == "levelno") r.levelno = static_cast<int>(v.as<Int>().to_int64());
        else if (key == "levelname") r.levelname = v.to_str();
        else if (key == "pathname") r.pathname = v.to_str();
        else if (key == "filename") r.filename = v.to_str();
        else if (key == "module") r.module = v.to_str();
        else if (key == "lineno") r.lineno = static_cast<int>(v.as<Int>().to_int64());
        else if (key == "funcName") r.funcName = v.to_str();
        else if (key == "created") r.created = number();
        else if (key == "msecs") r.msecs = number();
        else if (key == "relativeCreated") r.relativeCreated = number();
        else if (key == "threadName") r.threadName = v.to_str();
        else if (key == "processName") r.processName = v.to_str();
        else if (key == "exc_text") r.exc_text = v.is<NoneType>() ? std::nullopt : std::optional<str>(v.to_str());
        else if (key == "stack_info") r.stack_info = v.is<NoneType>() ? std::nullopt : std::optional<str>(v.to_str());
        else r.extra.set(attributes.key_at(i).value(), v);
    }
    return r;
}

// ===== Formatter =====

namespace {

// Python's PercentStyle.validation_pattern: %\(\w+\)[#0+ -]*(\*|\d+)?(\.(\*|\d+))?[diouxefgcrsa%]
bool has_percent_field(std::string_view fmt) {
    auto is_word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (c & 0x80); };
    for (std::size_t at = fmt.find("%("); at != std::string_view::npos; at = fmt.find("%(", at + 1)) {
        std::size_t i = at + 2;
        const std::size_t word = i;
        while (i < fmt.size() && is_word(fmt[i])) ++i;
        if (i == word || i >= fmt.size() || fmt[i] != ')') continue;
        ++i;
        while (i < fmt.size() && std::string_view("#0+ -").find(fmt[i]) != std::string_view::npos) ++i;
        if (i < fmt.size() && fmt[i] == '*') ++i;
        else while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) ++i;
        if (i < fmt.size() && fmt[i] == '.') {
            const std::size_t dot = i++;
            if (i < fmt.size() && fmt[i] == '*') ++i;
            else {
                const std::size_t digits = i;
                while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) ++i;
                if (i == digits) i = dot;  // a "." needs digits or *; the pattern then fails here
            }
        }
        if (i < fmt.size() && std::string_view("diouxefgcrsaDIOUXEFGCRSA%").find(fmt[i]) != std::string_view::npos) return true;
    }
    return false;
}

} // namespace

Formatter::Formatter(std::optional<str> fmt, std::optional<str> datefmt, char style, bool validate)
    : fmt_(fmt ? std::move(*fmt) : str("%(message)s")), datefmt_(std::move(datefmt)) {
    if (style != '%' && style != '{' && style != '$') throw ValueError("Style must be one of: %,{,$");
    if (style != '%') {
        throw ValueError(std::string("Style '") + style + "' is not supported: pyish formats log records with '%' only");
    }
    if (validate && !has_percent_field(fmt_.utf8_ref())) {
        throw ValueError("Invalid format '" + fmt_.utf8() + "' for '%' style");
    }
    uses_time_ = fmt_.utf8_ref().find("%(asctime)") != std::string::npos;
}

bool Formatter::usesTime() const { return uses_time_; }

str Formatter::formatTime(const LogRecord& record, const std::optional<str>& datefmt) const {
    const time::struct_time ct = converter(record.created);
    if (datefmt) return time::strftime(*datefmt, ct);
    // Milliseconds only with the default format, as Python.
    str s = time::strftime(default_time_format, ct);
    if (default_msec_format) s = *default_msec_format % Tuple{s, Float(record.msecs)};
    return s;
}

str Formatter::formatException(std::exception_ptr exc_info) const {
    return str(exception_line(exc_info));
}

str Formatter::formatMessage(const LogRecord& record) const {
    try {
        return pyish::detail::percent_format(fmt_.utf8_ref(),
            [](const void* context, std::string_view key, AnyObject& value) {
                return record_attribute(*static_cast<const LogRecord*>(context), key, value);
            },
            &record);
    } catch (const KeyError& e) {
        // As Python's PercentStyle.format.
        throw ValueError(std::string("Formatting field not found in record: ") + e.what());
    }
}

str Formatter::format(LogRecord& record) const {
    record.message = record.getMessage();
    if (uses_time_) record.asctime = formatTime(record, datefmt_);
    std::string s = formatMessage(record).utf8();
    if (record.exc_info && !record.exc_text) record.exc_text = formatException(record.exc_info);
    if (record.exc_text) {
        if (s.empty() || s.back() != '\n') s += '\n';
        s += record.exc_text->utf8_ref();
    }
    if (record.stack_info) {
        if (s.empty() || s.back() != '\n') s += '\n';
        s += formatStack(*record.stack_info).utf8_ref();
    }
    return str(std::move(s));
}

// ===== filters =====

bool Filter::filter(const LogRecord& record) const {
    const std::string& name = name_.utf8_ref();
    if (name.empty()) return true;
    const std::string& logger = record.name.utf8_ref();
    if (logger == name) return true;
    if (logger.compare(0, name.size(), name) != 0) return false;
    return logger.size() > name.size() && logger[name.size()] == '.';
}

void Filterer::addFilter(std::shared_ptr<Filter> filter) {
    std::lock_guard<std::mutex> lock(filters_mutex_);
    for (const entry& e : filters_) {
        if (e.object == filter) return;
    }
    filters_.push_back({std::move(filter), nullptr});
}

void Filterer::addFilter(function filter) {
    std::lock_guard<std::mutex> lock(filters_mutex_);
    filters_.push_back({nullptr, std::move(filter)});
}

void Filterer::removeFilter(const std::shared_ptr<Filter>& filter) {
    std::lock_guard<std::mutex> lock(filters_mutex_);
    filters_.erase(std::remove_if(filters_.begin(), filters_.end(), [&](const entry& e) { return e.object == filter; }),
        filters_.end());
}

bool Filterer::filter(const LogRecord& record) const {
    std::vector<entry> filters;
    {
        std::lock_guard<std::mutex> lock(filters_mutex_);
        if (filters_.empty()) return true;
        filters = filters_;
    }
    for (const entry& e : filters) {
        if (e.object ? !e.object->filter(record) : !e.callable(record)) return false;
    }
    return true;
}

// ===== Handler =====

Handler::Handler(int level) : level_(level) {
    std::lock_guard<std::mutex> lock(registry_mutex());
    registry().push_back(this);
}

Handler::~Handler() {
    std::lock_guard<std::mutex> lock(registry_mutex());
    auto& handlers = registry();
    handlers.erase(std::remove(handlers.begin(), handlers.end(), this), handlers.end());
}

bool Handler::handle(LogRecord& record) {
    if (!filter(record)) return false;
    std::lock_guard<std::recursive_mutex> lock(lock_);
    emit(record);
    return true;
}

void Handler::close() {}

str Handler::format(LogRecord& record) const {
    const std::shared_ptr<Formatter> f = formatter();
    return f ? f->format(record) : default_formatter().format(record);
}

void Handler::setFormatter(std::shared_ptr<Formatter> formatter) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    formatter_ = std::move(formatter);
}

std::shared_ptr<Formatter> Handler::formatter() const {
    std::lock_guard<std::mutex> lock(config_mutex_);
    return formatter_;
}

void Handler::setLevel(int level) { level_.store(level, std::memory_order_relaxed); }
void Handler::setLevel(const str& level) { setLevel(check_level(level)); }

void Handler::set_name(const str& name) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    name_ = name;
}

str Handler::get_name() const {
    std::lock_guard<std::mutex> lock(config_mutex_);
    return name_;
}

void Handler::handleError(const LogRecord& record) {
    if (!raiseExceptions.load(std::memory_order_relaxed)) return;
    try {
        std::string report = "--- Logging error ---\n";
        if (const std::exception_ptr error = std::current_exception()) report += exception_line(error) + "\n";
        report += "Call stack:\n  File \"" + record.pathname.utf8() + "\", line " + std::to_string(record.lineno) +
            ", in " + record.funcName.utf8() + "\n";
        report += "Message: " + record.msg.__repr__().utf8() + "\nArguments: " + record.args.repr().utf8() + "\n";
        auto& err = sys::stderr_();
        err.write(str(std::move(report)));
        err.flush();
    } catch (...) {
        // As Python: an error while reporting an error is dropped.
    }
}

// ===== StreamHandler, FileHandler, NullHandler =====

StreamHandler::StreamHandler() : stream_(&sys::stderr_()) {}
StreamHandler::StreamHandler(io::TextIOWrapper& stream) : stream_(&stream) {}

void StreamHandler::emit(LogRecord& record) {
    try {
        const str msg = format(record);
        stream_->write(msg);
        stream_->write(terminator);
        flush();
    } catch (...) {
        handleError(record);
    }
}

void StreamHandler::flush() {
    std::lock_guard<std::recursive_mutex> lock(lock_);
    if (stream_ && !stream_->closed()) stream_->flush();
}

io::TextIOWrapper* StreamHandler::setStream(io::TextIOWrapper& stream) {
    if (&stream == stream_) return nullptr;
    std::lock_guard<std::recursive_mutex> lock(lock_);
    io::TextIOWrapper* old = stream_;
    if (old) old->flush();
    stream_ = &stream;
    return old;
}

FileHandler::FileHandler(const str& filename, const str& mode, std::optional<str> encoding, bool delay,
    std::optional<str> errors)
    : mode_(mode), encoding_(std::move(encoding)), errors_(std::move(errors)) {
    const std::filesystem::path path(filename.utf8());
    base_filename_ = str((path.is_absolute() ? path : std::filesystem::current_path() / path).lexically_normal().string());
    stream_ = nullptr;
    if (!delay) open_file();
}

FileHandler::~FileHandler() {
    try {
        close();
    } catch (...) {
    }
}

void FileHandler::open_file() {
    file_ = std::make_unique<io::TextIOWrapper>(open(base_filename_, mode_.utf8_ref(), -1,
        encoding_ ? encoding_->utf8_ref() : std::string_view("utf-8"),
        errors_ ? errors_->utf8_ref() : std::string_view("strict")));
    stream_ = file_.get();
}

void FileHandler::emit(LogRecord& record) {
    if (!stream_) {
        if (mode_.utf8_ref() != "w" || !closed_) {
            try {
                open_file();
            } catch (...) {
                handleError(record);
                return;
            }
        }
    }
    if (stream_) StreamHandler::emit(record);
}

void FileHandler::close() {
    std::lock_guard<std::recursive_mutex> lock(lock_);
    if (file_) {
        try {
            file_->flush();
        } catch (...) {
        }
        stream_ = nullptr;
        file_->close();
        file_.reset();
    }
    closed_ = true;
    StreamHandler::close();
}

namespace handlers {

RotatingFileHandler::RotatingFileHandler(const str& filename, const str& mode, long long maxBytes, int backupCount,
    std::optional<str> encoding, bool delay, std::optional<str> errors)
    : FileHandler(filename, maxBytes > 0 ? str("a") : mode, std::move(encoding), delay, std::move(errors)),
      max_bytes_(maxBytes), backup_count_(backupCount) {}

bool RotatingFileHandler::shouldRollover(LogRecord& record) {
    namespace fs = std::filesystem;
    const fs::path path(base_filename_.utf8());
    std::error_code ec;
    if (fs::exists(path, ec) && !fs::is_regular_file(path, ec)) return false;  // never rotate a non-file
    if (!stream_) open_file();
    if (max_bytes_ > 0) {
        const std::int64_t pos = stream_->tell();
        if (pos == 0) return false;  // never roll over an empty file
        const str msg = format(record);
        // As Python: the record's length in characters, plus "\n".
        return pos + static_cast<std::int64_t>(msg.length()) + 1 >= max_bytes_;
    }
    return false;
}

void RotatingFileHandler::doRollover() {
    namespace fs = std::filesystem;
    if (file_) {
        stream_ = nullptr;
        file_->close();
        file_.reset();
    }
    const std::string base = base_filename_.utf8();
    if (backup_count_ > 0) {
        for (int i = backup_count_ - 1; i > 0; --i) {
            const fs::path source(base + "." + std::to_string(i));
            const fs::path target(base + "." + std::to_string(i + 1));
            if (fs::exists(source)) {
                if (fs::exists(target)) fs::remove(target);
                fs::rename(source, target);
            }
        }
        const fs::path first(base + ".1");
        if (fs::exists(first)) fs::remove(first);
        if (fs::exists(base)) fs::rename(base, first);
    }
    open_file();
}

void RotatingFileHandler::emit(LogRecord& record) {
    try {
        if (shouldRollover(record)) doRollover();
    } catch (...) {
        handleError(record);
        return;
    }
    FileHandler::emit(record);
}

} // namespace handlers

std::shared_ptr<Handler> lastResort = [] {
    auto handler = std::make_shared<StreamHandler>();
    handler->setLevel(WARNING);
    return handler;
}();

// ===== the logger hierarchy =====

struct manager_access {
    static Logger* make(const str& name, int level) { return new Logger(name, level); }
    static void set_parent(Logger& logger, Logger* parent) { logger.parent_.store(parent, std::memory_order_release); }
};

namespace {

struct manager {
    Logger* root = manager_access::make(str("root"), WARNING);
    std::unordered_map<std::string, Logger*> loggers;  // never destroyed: references stay valid
};

manager& the_manager() {
    static manager* m = new manager;
    return *m;
}

} // namespace

Logger::Logger(str name, int level) : name_(std::move(name)), level_(level) {}

Logger& root() { return *the_manager().root; }

Logger& getLogger(const str& name) {
    const std::string& key = name.utf8_ref();
    manager& m = the_manager();
    if (key.empty() || key == "root") return *m.root;
    std::lock_guard<std::recursive_mutex> lock(module_lock());
    const auto found = m.loggers.find(key);
    if (found != m.loggers.end()) return *found->second;

    Logger* logger = manager_access::make(name, NOTSET);
    // Python's _fixupParents: the nearest existing ancestor, else root.
    Logger* parent = m.root;
    for (std::size_t dot = key.rfind('.'); dot != std::string::npos && dot > 0; dot = key.rfind('.', dot - 1)) {
        const auto ancestor = m.loggers.find(key.substr(0, dot));
        if (ancestor != m.loggers.end()) {
            parent = ancestor->second;
            break;
        }
        if (dot == 0) break;
    }
    manager_access::set_parent(*logger, parent);
    // Python's _fixupChildren: loggers below this one made earlier now hang from it.
    const std::string prefix = key + ".";
    for (auto& [other_name, other] : m.loggers) {
        if (other_name.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string& parent_name = other->parent()->name().utf8_ref();
        if (parent_name.compare(0, key.size(), key) != 0) {
            manager_access::set_parent(*other, logger);
        }
    }
    m.loggers.emplace(key, logger);
    bump_generation();
    return *logger;
}

std::vector<std::string> detail::logger_names() {
    std::lock_guard<std::recursive_mutex> lock(module_lock());
    std::vector<std::string> names;
    for (const auto& entry : the_manager().loggers) names.push_back(entry.first);
    std::sort(names.begin(), names.end());
    return names;
}

// ===== Logger =====

void Logger::setLevel(int level) {
    level_.store(level, std::memory_order_relaxed);
    bump_generation();
}

void Logger::setLevel(const str& level) { setLevel(check_level(level)); }

int Logger::getEffectiveLevel() const {
    for (const Logger* logger = this; logger; logger = logger->parent()) {
        const int level = logger->level();
        if (level != NOTSET) return level;
    }
    return NOTSET;
}

void Logger::refresh_threshold() const {
    const std::uint64_t now = detail::generation.load(std::memory_order_acquire);
    const int threshold = disabled() ? INT_MAX : std::max(getEffectiveLevel(), disable_level.load() + 1);
    threshold_.store(threshold, std::memory_order_relaxed);
    cached_generation_.store(now, std::memory_order_release);
}

void Logger::set_disabled(bool value) {
    disabled_.store(value, std::memory_order_relaxed);
    bump_generation();
}

void Logger::addHandler(std::shared_ptr<Handler> handler) {
    std::lock_guard<std::mutex> lock(handlers_mutex_);
    if (std::find(handlers_.begin(), handlers_.end(), handler) == handlers_.end()) handlers_.push_back(std::move(handler));
}

void Logger::removeHandler(const std::shared_ptr<Handler>& handler) {
    std::lock_guard<std::mutex> lock(handlers_mutex_);
    handlers_.erase(std::remove(handlers_.begin(), handlers_.end(), handler), handlers_.end());
}

std::vector<std::shared_ptr<Handler>> Logger::handlers() const {
    std::lock_guard<std::mutex> lock(handlers_mutex_);
    return handlers_;
}

bool Logger::hasHandlers() const {
    for (const Logger* logger = this; logger; logger = logger->parent()) {
        {
            std::lock_guard<std::mutex> lock(logger->handlers_mutex_);
            if (!logger->handlers_.empty()) return true;
        }
        if (!logger->propagate()) break;
    }
    return false;
}

Logger& Logger::getChild(const str& suffix) {
    if (this == &root()) return getLogger(suffix);
    return getLogger(str(name_.utf8() + "." + suffix.utf8()));
}

LogRecord Logger::makeRecord(int level, const detail::message& msg, AnyObject args,
    const detail::call_options& options) const {
    LogRecord r;
    r.name = name_;
    r.msg = msg.text;
    // As Python: a lone non-empty mapping argument is the mapping for "%(key)s".
    if (args.is<Tuple>() && args.as<Tuple>().size() == 1 && args.as<Tuple>().at(0).is<Dict>() &&
        args.as<Tuple>().at(0).as<Dict>().size() > 0) {
        r.args = args.as<Tuple>().at(0);
    } else {
        r.args = std::move(args);
    }
    r.levelno = level;
    r.levelname = getLevelName(level);
    r.pathname = str(msg.where.file_name());
    const std::string_view path(msg.where.file_name());
    const auto slash = path.find_last_of('/');
    const std::string_view file = slash == std::string_view::npos ? path : path.substr(slash + 1);
    r.filename = str(file);
    r.module = str(file.substr(0, file.rfind('.')));
    r.lineno = static_cast<int>(msg.where.line());
    r.funcName = function_name(msg.where.function_name());
    const std::int64_t now = time::time_ns();
    r.created = static_cast<double>(now) / 1e9;
    r.msecs = static_cast<double>((now % 1000000000) / 1000000);
    r.relativeCreated = static_cast<double>(now - start_time_ns) / 1e6;
    r.thread = thread_ident();
    r.threadName = thread_name();
    r.processName = str("MainProcess");
    r.process = static_cast<long>(::getpid());
    r.exc_info = options.exc_info;
    if (options.stack_info) {
        r.stack_info = str("Stack (most recent call last):\n  File \"" + r.pathname.utf8() + "\", line " +
            std::to_string(r.lineno) + ", in " + r.funcName.utf8());
    }
    if (options.extra) {
        for (std::size_t i = 0; i < options.extra->size(); ++i) {
            const AnyObject& key = options.extra->key_at(i).value();
            const std::string text = key.to_str().utf8();
            if (text == "message" || text == "asctime" || is_record_field(text)) {
                // As str(KeyError(...)) shows Python's message.
                throw KeyError("\"Attempt to overwrite '" + text + "' in LogRecord\"");
            }
            r.extra.set(key, options.extra->value_at(i));
        }
    }
    return r;
}

void Logger::emit_call(int level, const detail::message& msg, std::vector<AnyObject> args,
    const detail::call_options& options) {
    LogRecord record = makeRecord(level, msg, AnyObject(Tuple(std::move(args))), options);
    handle(record);
}

void Logger::handle(LogRecord& record) {
    if (disabled() || !filter(record)) return;
    callHandlers(record);
}

void Logger::callHandlers(LogRecord& record) {
    std::size_t found = 0;
    for (Logger* logger = this; logger; logger = logger->propagate() ? logger->parent() : nullptr) {
        for (const std::shared_ptr<Handler>& handler : logger->handlers()) {
            ++found;
            if (record.levelno >= handler->level()) handler->handle(record);
        }
    }
    if (found == 0 && lastResort && record.levelno >= lastResort->level()) lastResort->handle(record);
}

str Logger::__repr__() const {
    const char* kind = this == &root() ? "RootLogger" : "Logger";
    return str(std::string("<") + kind + " " + name_.utf8() + " (" + getLevelName(getEffectiveLevel()).utf8() + ")>");
}

// ===== module functions =====

void basicConfig(const BasicConfig& options) {
    std::lock_guard<std::recursive_mutex> lock(module_lock());
    Logger& r = root();
    if (options.force) {
        for (const auto& handler : r.handlers()) {
            r.removeHandler(handler);
            handler->close();
        }
    }
    if (!r.handlers().empty()) return;
    std::vector<std::shared_ptr<Handler>> handlers = options.handlers;
    if (handlers.empty()) {
        if (options.stream && options.filename) throw ValueError("'stream' and 'filename' should not be specified together");
    } else if (options.stream || options.filename) {
        throw ValueError("'stream' or 'filename' should not be specified together with 'handlers'");
    }
    if (handlers.empty()) {
        if (options.filename) {
            const bool binary = options.filemode.utf8_ref().find('b') != std::string::npos;
            handlers.push_back(std::make_shared<FileHandler>(*options.filename, options.filemode, options.encoding, false,
                binary ? std::nullopt : std::optional<str>(options.errors.value_or(str("backslashreplace")))));
        } else if (options.stream) {
            handlers.push_back(std::make_shared<StreamHandler>(*options.stream));
        } else {
            handlers.push_back(std::make_shared<StreamHandler>());
        }
    }
    auto formatter = std::make_shared<Formatter>(options.format.value_or(str(BASIC_FORMAT)), options.datefmt, options.style);
    for (const auto& handler : handlers) {
        if (!handler->formatter()) handler->setFormatter(formatter);
        r.addHandler(handler);
    }
    if (options.level) r.setLevel(*options.level);
}

void detail::ensure_configured() {
    if (root().handlers().empty()) basicConfig();
}

// ===== Manager and LoggerAdapter =====

Logger& Manager::root() const { return logging::root(); }
Logger& Manager::getLogger(const str& name) const { return logging::getLogger(name); }
int Manager::disable() const { return disable_level.load(); }

std::vector<str> Manager::loggerDict() const {
    std::vector<str> out;
    for (const std::string& name : detail::logger_names()) out.emplace_back(name);
    return out;
}

Manager& Logger::manager() const {
    static Manager the_manager;
    return the_manager;
}

void LoggerAdapter::process(str&, LogKwargs& kwargs) {
    // Python 3.13's LoggerAdapter.process.
    if (merge_extra && kwargs.extra) {
        if (extra) {
            Dict merged = *extra;
            merged.update(*kwargs.extra);
            kwargs.set_extra(std::move(merged));
        }
    } else {
        kwargs.extra = extra ? &*extra : nullptr;
    }
}

void LoggerAdapter::emit_processed_(int level, const detail::message& msg, std::vector<AnyObject> args, LogKwargs& kwargs) {
    str text = msg.text;
    process(text, kwargs);
    detail::call_options options;
    options.exc_info = kwargs.exc_info;
    options.stack_info = kwargs.stack_info;
    options.extra = kwargs.extra;
    logger->emit_call(level, detail::message(text, msg.where), std::move(args), options);
}

str LoggerAdapter::__repr__() const {
    return str("<LoggerAdapter " + logger->name().utf8() + " (" + getLevelName(logger->getEffectiveLevel()).utf8() + ")>");
}

void disable(int level) {
    disable_level.store(level);
    bump_generation();
}

void shutdown() {
    std::vector<Handler*> handlers;
    {
        std::lock_guard<std::mutex> lock(registry_mutex());
        handlers = registry();
    }
    for (auto it = handlers.rbegin(); it != handlers.rend(); ++it) {
        try {
            (*it)->flush();
            (*it)->close();
        } catch (...) {
            // As Python: errors while shutting down are ignored.
        }
    }
}

namespace {
const bool shutdown_at_exit = [] {
    std::atexit(shutdown);
    return true;
}();
} // namespace

} // namespace pyish::logging
