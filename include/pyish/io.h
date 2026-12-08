#pragma once

// Python's io: open(), text and binary files, print() and input(), and sys's standard
// streams. This header only declares; the file code is compiled into libpyish (src/io.cpp).
//
//     auto f = pyish::open("log.txt");                 // text: str in, str out
//     for (const str& line : f) { ... }
//     auto img = pyish::open<Bytes>("a.png");          // binary: Bytes in, Bytes out
//     pyish::print("rows:", n, pyish::kw::sep = "\t");
//
// Files close when they go out of scope (or on close() / __exit__()). Text files decode
// utf-8, ascii or latin-1 with Python's error handlers and newline modes.

#include "pyish/builtins/bytes.h"
#include "pyish/exceptions.h"
#include "pyish/str.h"

#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish {

class Float;

namespace io {

// Python's io.UnsupportedOperation, e.g. reading a file opened for writing. (Python's also
// derives from ValueError.)
class UnsupportedOperation : public OSError {
public:
    using OSError::OSError;
};

// The file argument of open(): a path (str, std::string, std::string_view, const char*, or
// std::filesystem::path) or an open file descriptor.
class path_arg {
public:
    path_arg(const char* path) : path_(path) {}
    path_arg(std::string_view path) : path_(path) {}
    path_arg(const std::string& path) : path_(path) {}
    path_arg(const str& path) : path_(path.utf8_ref()) {}
    path_arg(int fd) : fd_(fd) {}
    // std::filesystem::path, without making every file include <filesystem>.
    template<typename Path, typename = decltype(std::declval<const Path&>().native()),
        typename = std::enable_if_t<!std::is_convertible_v<const Path&, std::string_view>>>
    path_arg(const Path& path) : path_(path.string()) {}

    [[nodiscard]] bool is_fd() const noexcept { return fd_ >= 0; }
    [[nodiscard]] int fd() const noexcept { return fd_; }
    [[nodiscard]] const std::string& path() const noexcept { return path_; }

private:
    std::string path_;
    int fd_ = -1;
};

namespace detail {
struct file;         // the OS file and its buffers, defined in src/io.cpp

// Calls fn on each item of a C++ range or of a pyish sequence (size() and at()).
template<typename Items, typename Fn>
void each_item(const Items& items, Fn&& fn) {
    if constexpr (requires { items.begin(); }) {
        for (const auto& item : items) fn(item);
    } else {
        for (std::size_t i = 0; i < items.size(); ++i) fn(items.at(i));
    }
}

// An item as T: itself, or the T an AnyObject holds (else Python's TypeError).
template<typename T, typename Item>
const T& item_as(const Item& item, const char* what) {
    if constexpr (requires { item.template is<T>(); }) {
        if (!item.template is<T>()) {
            if constexpr (std::is_same_v<T, str>) {
                throw TypeError(std::string(what) + " argument must be str, not " + pyish::detail::python_type_name(item));
            } else {
                throw TypeError(std::string(what) + " is required, not '" + pyish::detail::python_type_name(item) + "'");
            }
        }
        return item.template as<T>();
    } else {
        return item;
    }
}
struct file_access;  // src/io.cpp's way in
}

class TextIOWrapper;
class BufferedFile;

// Python's open() for text: encoding is "utf-8", "ascii" or "latin-1" (and their aliases);
// errors is a str.decode/str.encode handler; newline is None (std::nullopt: universal
// newlines, translated to "\n"), "", "\n", "\r" or "\r\n", as in Python.
TextIOWrapper open_text(const path_arg& file, std::string_view mode = "r", int buffering = -1,
    std::string_view encoding = "utf-8", std::string_view errors = "strict",
    std::optional<std::string_view> newline = std::nullopt, bool closefd = true);

// Python's open() for binary modes; "b" may be left out of mode.
BufferedFile open_binary(const path_arg& file, std::string_view mode = "rb", int buffering = -1,
    bool closefd = true);

// Iterates a file's lines, as `for line in f` does; ends at end of file.
template<typename File, typename Line>
class line_iterator {
public:
    using iterator_category = std::input_iterator_tag;
    using value_type = Line;
    using difference_type = std::ptrdiff_t;
    using pointer = Line*;
    using reference = Line&;

    line_iterator() = default;
    explicit line_iterator(File& file) : file_(&file) { ++*this; }

    Line& operator*() noexcept { return line_; }
    Line* operator->() noexcept { return &line_; }
    line_iterator& operator++() {
        if (!file_->next_line(line_)) file_ = nullptr;
        return *this;
    }
    void operator++(int) { ++*this; }
    friend bool operator==(const line_iterator& it, std::default_sentinel_t) noexcept { return it.file_ == nullptr; }

private:
    File* file_ = nullptr;
    Line line_;
};

// What Python's open() returns for a text mode. Move-only; closes (after flushing) when
// destroyed.
class TextIOWrapper : public object<TextIOWrapper> {
public:
    TextIOWrapper(TextIOWrapper&& other) noexcept;
    TextIOWrapper& operator=(TextIOWrapper&& other) noexcept;
    ~TextIOWrapper();

    // size counts characters; -1 reads to the end of the file.
    str read(std::int64_t size = -1);
    str readline(std::int64_t size = -1);
    std::vector<str> readlines(std::int64_t hint = -1);
    // Returns the number of characters written, as Python does.
    std::size_t write(const str& text);
    // Any sequence of str: a std::vector<str>, a List or Tuple of str, ...
    template<typename Lines>
    void writelines(const Lines& lines) {
        detail::each_item(lines, [&](const auto& line) { write(detail::item_as<str>(line, "write()")); });
    }

    // tell() is the byte offset; seek() takes a tell() value, or 0 with whence 1 or 2.
    std::int64_t seek(std::int64_t offset, int whence = 0);
    std::int64_t tell();
    std::int64_t truncate(std::optional<std::int64_t> size = std::nullopt);
    void flush();
    void close();
    [[nodiscard]] bool closed() const noexcept;

    [[nodiscard]] bool readable() const;
    [[nodiscard]] bool writable() const;
    [[nodiscard]] bool seekable() const;
    [[nodiscard]] bool isatty() const;
    [[nodiscard]] int fileno() const;
    [[nodiscard]] str name() const;
    [[nodiscard]] str mode() const;
    [[nodiscard]] str encoding() const;
    [[nodiscard]] str errors() const;
    [[nodiscard]] bool line_buffering() const;

    TextIOWrapper& __enter__() noexcept { return *this; }
    void __exit__() { close(); }
    str __repr__() const;

    // `for (const str& line : f)`; __next__ raises StopIteration at end of file.
    line_iterator<TextIOWrapper, str> begin() { return line_iterator<TextIOWrapper, str>(*this); }
    std::default_sentinel_t end() const noexcept { return {}; }
    str __next__();
    // Reads the next line into line; false at end of file.
    bool next_line(str& line);

private:
    friend struct detail::file_access;
    friend TextIOWrapper open_text(const path_arg&, std::string_view, int, std::string_view,
        std::string_view, std::optional<std::string_view>, bool);
    explicit TextIOWrapper(std::unique_ptr<detail::file> file);
    std::unique_ptr<detail::file> file_;
};

// What Python's open() returns for a binary mode (Python's BufferedReader, BufferedWriter and
// BufferedRandom in one type; repr() names the one Python would). Move-only; closes (after
// flushing) when destroyed.
class BufferedFile : public object<BufferedFile> {
public:
    BufferedFile(BufferedFile&& other) noexcept;
    BufferedFile& operator=(BufferedFile&& other) noexcept;
    ~BufferedFile();

    // -1 reads to the end of the file; otherwise up to size bytes (fewer only at the end).
    Bytes read(std::int64_t size = -1);
    Bytes readline(std::int64_t size = -1);
    std::vector<Bytes> readlines(std::int64_t hint = -1);
    std::size_t write(const Bytes& data);
    std::size_t write(const ByteArray& data);
    template<typename Lines>
    void writelines(const Lines& lines) {
        detail::each_item(lines, [&](const auto& line) { write(detail::item_as<Bytes>(line, "a bytes-like object")); });
    }

    std::int64_t seek(std::int64_t offset, int whence = 0);
    std::int64_t tell();
    std::int64_t truncate(std::optional<std::int64_t> size = std::nullopt);
    void flush();
    void close();
    [[nodiscard]] bool closed() const noexcept;

    [[nodiscard]] bool readable() const;
    [[nodiscard]] bool writable() const;
    [[nodiscard]] bool seekable() const;
    [[nodiscard]] bool isatty() const;
    [[nodiscard]] int fileno() const;
    [[nodiscard]] str name() const;
    [[nodiscard]] str mode() const;

    BufferedFile& __enter__() noexcept { return *this; }
    void __exit__() { close(); }
    str __repr__() const;

    line_iterator<BufferedFile, Bytes> begin() { return line_iterator<BufferedFile, Bytes>(*this); }
    std::default_sentinel_t end() const noexcept { return {}; }
    Bytes __next__();
    bool next_line(Bytes& line);

private:
    friend struct detail::file_access;
    friend BufferedFile open_binary(const path_arg&, std::string_view, int, bool);
    explicit BufferedFile(std::unique_ptr<detail::file> file);
    std::size_t write_bytes(const std::uint8_t* data, std::size_t size);
    std::unique_ptr<detail::file> file_;
};

} // namespace io

// Python's open(): open(path) or open(path, "w", ...) give a text file (io::open_text's
// arguments); open<Bytes>(path) or open<Bytes>(path, "wb", ...) a binary one (io::open_binary's).
template<typename T = str, typename... Args>
auto open(const io::path_arg& file, Args&&... args) {
    if constexpr (std::is_same_v<T, str>) {
        return io::open_text(file, std::forward<Args>(args)...);
    } else {
        static_assert(std::is_same_v<T, Bytes>, "open<T>: T is str (text) or Bytes (binary)");
        return io::open_binary(file, std::forward<Args>(args)...);
    }
}

// sys.stdin, sys.stdout and sys.stderr (the names stdin/stdout/stderr are C macros). stdout is
// line-buffered on a terminal and block-buffered otherwise; stderr is line-buffered; both are
// flushed at exit. Output through them is not ordered with std::cout or printf output.
namespace sys {
io::TextIOWrapper& stdin_();
io::TextIOWrapper& stdout_();
io::TextIOWrapper& stderr_();
} // namespace sys

// print()'s keyword arguments, written last as in Python:
//     print(a, b, kw::sep = ", ", kw::end = "", kw::file = f, kw::flush = true);
namespace kw {

struct sep_arg { std::string_view value; };
struct end_arg { std::string_view value; };
struct file_arg { io::TextIOWrapper* value; };
struct flush_arg { bool value; };

template<typename Arg>
struct text_keyword {
    Arg operator=(const char* value) const { return Arg{value}; }
    Arg operator=(std::string_view value) const { return Arg{value}; }
    Arg operator=(const std::string& value) const { return Arg{value}; }
    Arg operator=(const str& value) const { return Arg{value.utf8_ref()}; }
};

struct file_keyword {
    file_arg operator=(io::TextIOWrapper& file) const { return file_arg{&file}; }
};

struct flush_keyword {
    flush_arg operator=(bool value) const { return flush_arg{value}; }
};

inline constexpr text_keyword<sep_arg> sep{};
inline constexpr text_keyword<end_arg> end{};
inline constexpr file_keyword file{};
inline constexpr flush_keyword flush{};

} // namespace kw

namespace io::detail {

struct print_options {
    std::string_view sep = " ";
    std::string_view end = "\n";
    TextIOWrapper* file = nullptr;  // sys.stdout
    bool flush = false;
};

template<typename T>
inline constexpr bool is_print_keyword_v = std::is_same_v<T, kw::sep_arg> || std::is_same_v<T, kw::end_arg> ||
    std::is_same_v<T, kw::file_arg> || std::is_same_v<T, kw::flush_arg>;

template<typename T>
inline void apply_keyword(print_options& options, const T& arg) {
    if constexpr (std::is_same_v<T, kw::sep_arg>) options.sep = arg.value;
    else if constexpr (std::is_same_v<T, kw::end_arg>) options.end = arg.value;
    else if constexpr (std::is_same_v<T, kw::file_arg>) options.file = arg.value;
    else if constexpr (std::is_same_v<T, kw::flush_arg>) options.flush = arg.value;
}

void append_float(std::string& out, double value);  // as Python's str(float)

template<typename T>
struct is_vector : std::false_type {};
template<typename T, typename A>
struct is_vector<std::vector<T, A>> : std::true_type {};

template<typename T>
void append_text(std::string& out, const T& value);

// Appends repr(value), as a list shows its items.
template<typename T>
inline void append_repr(std::string& out, const T& value) {
    if constexpr (requires { value.repr(); }) {
        out += value.repr().utf8_ref();
    } else {
        append_text(out, value);
    }
}

// Appends str(value), as print() shows it. A std::vector (what split() and readlines() return
// for Python's lists) shows as a list.
template<typename T>
inline void append_text(std::string& out, const T& value) {
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    if constexpr (std::is_same_v<U, str>) {
        out += value.utf8_ref();
    } else if constexpr (std::is_same_v<U, bool>) {
        out += value ? "True" : "False";
    } else if constexpr (std::is_same_v<U, char>) {
        out += value;
    } else if constexpr (std::is_same_v<U, std::nullptr_t>) {  // before string_view, which takes it
        out += "None";
    } else if constexpr (std::is_convertible_v<const U&, std::string_view>) {
        out += std::string_view(value);
    } else if constexpr (std::is_integral_v<U>) {
        out += std::to_string(value);
    } else if constexpr (std::is_floating_point_v<U>) {
        append_float(out, static_cast<double>(value));
    } else if constexpr (requires { value.to_str(); }) {
        out += value.to_str().utf8_ref();
    } else if constexpr (is_vector<U>::value) {
        out += '[';
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i > 0) out += ", ";
            append_repr(out, value[i]);
        }
        out += ']';
    } else {
        static_assert(!sizeof(U), "print: no str() for this type");
    }
}

void print_text(TextIOWrapper* file, std::string&& text, bool flush);

} // namespace io::detail

// Python's print(): str() of each argument, separated by sep and followed by end, written to
// file (sys.stdout by default). Keyword arguments are in pyish::kw.
template<typename... Args>
void print(const Args&... args) {
    io::detail::print_options options;
    (io::detail::apply_keyword(options, args), ...);
    std::string text;
    bool first = true;
    auto append = [&](const auto& arg) {
        using U = std::remove_cv_t<std::remove_reference_t<decltype(arg)>>;
        if constexpr (!io::detail::is_print_keyword_v<U>) {
            if (!first) text += options.sep;
            first = false;
            io::detail::append_text(text, arg);
        }
    };
    (append(args), ...);
    text += options.end;
    io::detail::print_text(options.file, std::move(text), options.flush);
}

// Python's input(): writes prompt to sys.stdout, then reads a line from sys.stdin without its
// newline; raises EOFError at end of input.
str input(const str& prompt = str());

} // namespace pyish
