// Python's io for pyish: buffered files over POSIX file descriptors (see include/pyish/io.h).
//
// Reading text keeps the file's raw bytes in one buffer and checks them once, as they arrive:
// a line that lies in checked bytes is copied straight into a str already marked ASCII or
// well-formed, so nothing downstream checks it again. Only lines holding bytes the codec
// cannot take as they are (ill-formed UTF-8, non-ASCII under ascii or latin-1) go through
// str::decode and the errors handler. Newlines are found in the raw bytes, which is safe for
// every supported codec: '\r' and '\n' are never part of another character's bytes.
#include <pyish.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pyish::io {

namespace detail {

namespace {

constexpr std::size_t npos = static_cast<std::size_t>(-1);
// Python 3.14's io.DEFAULT_BUFFER_SIZE; a larger block size is used up to 8 MiB, as there.
constexpr std::size_t default_buffer_size = 128 * 1024;

enum class newline_mode { universal, untranslated, lf, cr, crlf };

// A file name as Python's repr shows it in messages: single quotes unless it holds one.
std::string quote(std::string_view name) {
    const char q = name.find('\'') != std::string_view::npos && name.find('"') == std::string_view::npos ? '"' : '\'';
    std::string out(1, q);
    static const char hex[] = "0123456789abcdef";
    for (const char ch : name) {
        const auto c = static_cast<unsigned char>(ch);
        if (ch == q || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (ch == '\n') {
            out += "\\n";
        } else if (ch == '\r') {
            out += "\\r";
        } else if (ch == '\t') {
            out += "\\t";
        } else if (c < 0x20 || c == 0x7F) {
            out += "\\x";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += ch;
        }
    }
    out += q;
    return out;
}

// Raises the OSError subclass Python uses for err, with Python's message.
[[noreturn]] void raise_os_error(int err, const std::string* filename = nullptr) {
    std::string message = "[Errno " + std::to_string(err) + "] " + std::strerror(err);
    if (filename) message += ": " + quote(*filename);
    switch (err) {
    case ENOENT: throw FileNotFoundError(message);
    case EEXIST: throw FileExistsError(message);
    case EACCES:
    case EPERM: throw PermissionError(message);
    case EISDIR: throw IsADirectoryError(message);
    case ENOTDIR: throw NotADirectoryError(message);
    case EAGAIN: throw BlockingIOError(message);
    case EPIPE: throw BrokenPipeError(message);
    case ECHILD: throw ChildProcessError(message);
    case ECONNABORTED: throw ConnectionAbortedError(message);
    case ECONNREFUSED: throw ConnectionRefusedError(message);
    case ECONNRESET: throw ConnectionResetError(message);
    case ESRCH: throw ProcessLookupError(message);
    case ETIMEDOUT: throw TimeoutError(message);
    case EINTR: throw InterruptedError(message);
    default: throw OSError(message);
    }
}

// The first byte >= 0x80 in [from, to) of p, or to.
std::size_t first_high_byte(const char* p, std::size_t from, std::size_t to) noexcept {
    std::size_t i = from;
    for (; i + 8 <= to; i += 8) {
        std::uint64_t word;
        std::memcpy(&word, p + i, 8);
        if (word & 0x8080808080808080ULL) break;
    }
    for (; i < to; ++i) {
        if (static_cast<unsigned char>(p[i]) & 0x80) return i;
    }
    return to;
}

// Universal newlines in raw bytes: "\r\n" and "\r" become "\n".
void translate_newlines(std::string& bytes) {
    const auto first = bytes.find('\r');
    if (first == std::string::npos) return;
    std::size_t out = first;
    for (std::size_t i = first; i < bytes.size(); ++i) {
        if (bytes[i] == '\r') {
            bytes[out++] = '\n';
            if (i + 1 < bytes.size() && bytes[i + 1] == '\n') ++i;
        } else {
            bytes[out++] = bytes[i];
        }
    }
    bytes.resize(out);
}

} // namespace

struct file {
    int fd = -1;
    bool closefd = true;
    bool name_is_fd = false;
    std::string name;
    std::string mode;
    bool reading = false;
    bool writing = false;
    bool appending = false;
    bool plus = false;
    bool seekable = false;
    bool write_through = false;  // binary buffering=0
    std::size_t buffer_size = default_buffer_size;

    // Read-ahead: bytes [rpos, rend) of rbuf have been read from the file but not consumed.
    std::string rbuf;
    std::size_t rpos = 0;
    std::size_t rend = 0;
    std::string wbuf;

    // Text files only.
    pyish::detail::codec codec = pyish::detail::codec::utf8;
    std::string encoding;
    std::string errors;
    newline_mode newline = newline_mode::universal;
    std::string_view write_newline;  // what "\n" becomes when written; empty: itself
    bool line_buffering = false;
    // A text file's read-ahead holds decoded text. As bytes arrive, check_text() replaces any
    // the codec cannot take as they are (ill-formed UTF-8, non-ASCII under ascii, latin-1's
    // upper half) with what decoding makes of them under errors, so every read below works on
    // UTF-8 text, and newlines and character counts come out as in Python, which decodes
    // before it translates newlines. Only bad bytes under "strict" (or an unknown handler)
    // stay, to raise when a read reaches them. [rpos, clean_end) is decoded, [rpos, high_at)
    // is ASCII: rpos <= high_at <= clean_end <= rend. edits record where decoding changed the
    // length ([at, end) in the buffer was raw_length bytes in the file), for tell().
    std::size_t clean_end = 0;
    std::size_t high_at = 0;
    struct edit {
        std::size_t at;
        std::size_t end;
        std::size_t raw_length;
    };
    std::vector<edit> edits;
    bool at_eof = false;  // the last read found the end of the file
    // There is no '\r' in [rpos, no_cr_until): lines in files without one (most) need one
    // search for "\n", not two.
    std::size_t no_cr_until = 0;

    ~file() {
        try {
            close();
        } catch (...) {
            // As Python's finalizer: an error while closing in a destructor is dropped.
        }
    }

    void check_open() const {
        if (fd < 0) throw ValueError("I/O operation on closed file.");
    }

    void close() {
        if (fd < 0) return;
        struct closer {
            file& f;
            ~closer() {
                if (f.closefd) ::close(f.fd);
                f.fd = -1;
            }
        } closing{*this};
        flush_writes();
    }

    // ----- the OS file -----

    std::size_t read_some(char* out, std::size_t size) {
        for (;;) {
            const ssize_t n = ::read(fd, out, size);
            if (n >= 0) return static_cast<std::size_t>(n);
            if (errno != EINTR) raise_os_error(errno);
        }
    }

    void write_all(const char* data, std::size_t size) {
        while (size > 0) {
            const ssize_t n = ::write(fd, data, size);
            if (n < 0) {
                if (errno == EINTR) continue;
                raise_os_error(errno);
            }
            data += n;
            size -= static_cast<std::size_t>(n);
        }
    }

    std::int64_t lseek_or_raise(std::int64_t offset, int whence) {
        const off_t at = ::lseek(fd, static_cast<off_t>(offset), whence);
        if (at < 0) raise_os_error(errno);
        return static_cast<std::int64_t>(at);
    }

    // ----- buffering -----

    void flush_writes() {
        if (wbuf.empty()) return;
        std::string pending;
        pending.swap(wbuf);  // so a failed write is not retried by close()
        write_all(pending.data(), pending.size());
        pending.clear();
        wbuf.swap(pending);  // keep the capacity
    }

    void reset_read_buffer() noexcept {
        rpos = rend = clean_end = high_at = no_cr_until = 0;
        edits.clear();
        at_eof = false;
    }

    // How many bytes of the file the unread part of the buffer came from.
    std::size_t raw_unread() const noexcept {
        std::size_t unread = rend - rpos;
        for (const edit& e : edits) {
            if (e.end <= rpos && e.at < rpos) continue;
            unread -= e.end - std::max(e.at, rpos);
            unread += e.raw_length;
        }
        return unread;
    }

    // Forgets edits wholly before rpos.
    void drop_consumed_edits() {
        std::size_t done = 0;
        while (done < edits.size() && edits[done].end <= rpos && edits[done].at < rpos) ++done;
        edits.erase(edits.begin(), edits.begin() + static_cast<std::ptrdiff_t>(done));
    }

    // Drops the read-ahead, moving the file position back to what was consumed.
    void drop_read_ahead() {
        const std::size_t unread = raw_unread();
        if (unread > 0 && seekable) lseek_or_raise(-static_cast<std::int64_t>(unread), SEEK_CUR);
        reset_read_buffer();
    }

    void prepare_read() {
        check_open();
        if (!reading) throw UnsupportedOperation("not readable");
        flush_writes();
    }

    void prepare_write() {
        check_open();
        if (!writing) throw UnsupportedOperation("not writable");
        if (rend > rpos || rpos > 0) drop_read_ahead();
    }

    // Reads more of the file after the unread bytes, moving them to the front of the buffer
    // (and growing it when they fill it: a long line). False at end of file.
    bool fill() {
        if (rpos > 0) {
            const std::size_t unread = rend - rpos;
            if (unread > 0) std::memmove(rbuf.data(), rbuf.data() + rpos, unread);
            clean_end = clean_end > rpos ? clean_end - rpos : 0;
            high_at = high_at > rpos ? high_at - rpos : 0;
            no_cr_until = no_cr_until > rpos ? no_cr_until - rpos : 0;
            drop_consumed_edits();
            for (edit& e : edits) {
                e.at = e.at > rpos ? e.at - rpos : 0;
                e.end -= rpos;
            }
            rend = unread;
            rpos = 0;
        }
        if (rbuf.size() < buffer_size) {
            rbuf.resize(buffer_size);
        } else if (rend == rbuf.size()) {
            rbuf.resize(rbuf.size() * 2);
        }
        const std::size_t n = read_some(rbuf.data() + rend, rbuf.size() - rend);
        rend += n;
        at_eof = n == 0;
        return n > 0;
    }

    void buffered_write(const char* data, std::size_t size) {
        if (write_through) {
            flush_writes();
            write_all(data, size);
            return;
        }
        if (wbuf.size() + size > buffer_size) {
            flush_writes();
            if (size >= buffer_size) {
                write_all(data, size);
                return;
            }
        }
        if (wbuf.capacity() < buffer_size) wbuf.reserve(buffer_size);
        wbuf.append(data, size);
    }

    // Everything left in the file after the read-ahead, appended to out (a std::string or
    // std::vector<std::uint8_t>). A regular file's size sets the room needed, plus a byte so
    // that the read finding its end needs no more.
    template<typename Buffer>
    void read_rest(Buffer& out) {
        std::size_t room = buffer_size;
        struct stat st {};
        if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
            const off_t at = ::lseek(fd, 0, SEEK_CUR);
            if (at >= 0 && st.st_size >= at) room = static_cast<std::size_t>(st.st_size - at) + 1;
        }
        std::size_t used = out.size();
        out.resize(used + room);
        for (;;) {
            if (used == out.size()) out.resize(out.size() * 2);
            const std::size_t n = read_some(reinterpret_cast<char*>(out.data()) + used, out.size() - used);
            if (n == 0) break;
            used += n;
        }
        out.resize(used);
    }

    // About how many lines are left, from the newlines in the read-ahead and the file's size;
    // for sizing readlines()'s result. 0 when there is nothing to go on.
    std::size_t estimate_lines() {
        if (rpos == rend && !fill()) return 0;
        const auto newlines = static_cast<std::size_t>(std::count(rbuf.data() + rpos, rbuf.data() + rend, '\n'));
        struct stat st {};
        const off_t at = ::lseek(fd, 0, SEEK_CUR);
        if (newlines == 0 || ::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || at < 0 || st.st_size < at) return 0;
        const std::size_t left = static_cast<std::size_t>(st.st_size - at) + (rend - rpos);
        return left / ((rend - rpos) / newlines + 1) + 16;
    }

    std::int64_t tell() {
        check_open();
        return lseek_or_raise(0, SEEK_CUR) - static_cast<std::int64_t>(raw_unread()) + static_cast<std::int64_t>(wbuf.size());
    }

    std::int64_t seek(std::int64_t offset, int whence) {
        check_open();
        if (whence < 0 || whence > 2) {
            throw ValueError("invalid whence (" + std::to_string(whence) + ", should be 0, 1 or 2)");
        }
        if (whence == 0 && offset < 0) throw ValueError("negative seek position " + std::to_string(offset));
        flush_writes();
        if (whence == SEEK_CUR) offset -= static_cast<std::int64_t>(raw_unread());
        reset_read_buffer();
        return lseek_or_raise(offset, whence);
    }

    std::int64_t truncate(std::optional<std::int64_t> size) {
        check_open();
        if (!writing) throw UnsupportedOperation("File not open for writing");
        flush_writes();
        const std::int64_t at = tell();
        drop_read_ahead();
        const std::int64_t length = size.value_or(at);
        if (::ftruncate(fd, static_cast<off_t>(length)) != 0) raise_os_error(errno);
        return length;
    }

    // ----- lines -----

    // The end of the line starting at rpos, past its terminator (or at end of file), reading
    // more of the file as needed. Sets term to the terminator's start (the end if none). A
    // text file's bytes are decoded (check_text) before they are searched. Positions are kept
    // relative to rpos while searching, as reading more moves the bytes.
    std::size_t line_end(newline_mode mode, std::size_t& term, bool text) {
        std::size_t from = 0;
        bool eof = false;
        for (;;) {
            if (text) check_text();
            const char* base = rbuf.data() + rpos;
            const std::size_t n = rend - rpos;
            std::size_t resume = n;  // where to search on from once more is read
            if (mode == newline_mode::universal || mode == newline_mode::untranslated) {
                const void* nl = from < n ? std::memchr(base + from, '\n', n - from) : nullptr;
                const std::size_t nl_at = nl ? static_cast<std::size_t>(static_cast<const char*>(nl) - base) : n;
                // A '\r' before the '\n'? Searched once to the end of the decoded bytes, and
                // remembered, rather than once per line.
                const std::size_t known = no_cr_until > rpos ? no_cr_until - rpos : 0;
                const std::size_t scan_from = std::max(from, known);
                const char* cr = nullptr;
                if (scan_from < nl_at) {
                    const std::size_t scan_end = text ? std::max(clean_end - rpos, nl_at) : n;
                    cr = static_cast<const char*>(std::memchr(base + scan_from, '\r', scan_end - scan_from));
                    const std::size_t clear_to = cr ? static_cast<std::size_t>(cr - base) : scan_end;
                    no_cr_until = rpos + std::min(clear_to, text ? clean_end - rpos : n);
                    if (cr && cr - base >= static_cast<std::ptrdiff_t>(nl_at)) cr = nullptr;
                }
                if (cr) {
                    const auto cr_at = static_cast<std::size_t>(cr - base);
                    if (eof || (cr_at + 1 < n && !waiting_tail(rpos + cr_at + 1))) {
                        term = rpos + cr_at;
                        return rpos + cr_at + (cr_at + 1 < n && base[cr_at + 1] == '\n' ? 2 : 1);
                    }
                    resume = cr_at;  // it may begin "\r\n": decide once more is read
                } else if (nl) {
                    term = rpos + nl_at;
                    return rpos + nl_at + 1;
                }
            } else {
                const char want = mode == newline_mode::cr ? '\r' : '\n';
                for (std::size_t at = from; at < n;) {
                    const void* hit = std::memchr(base + at, want, n - at);
                    if (!hit) break;
                    const auto hit_at = static_cast<std::size_t>(static_cast<const char*>(hit) - base);
                    if (mode != newline_mode::crlf) {
                        term = rpos + hit_at;
                        return rpos + hit_at + 1;
                    }
                    if (hit_at > 0 && base[hit_at - 1] == '\r') {
                        term = rpos + hit_at - 1;
                        return rpos + hit_at + 1;
                    }
                    at = hit_at + 1;
                }
                if (mode == newline_mode::crlf && n > 0 && base[n - 1] == '\r') resume = n - 1;
            }
            if (eof) {
                term = rend;
                return rend;
            }
            // Bytes not yet decoded may still change (and move what follows): search them again.
            if (text) resume = std::min(resume, clean_end - rpos);
            if (!fill()) eof = true;  // then search once more: the last bytes are decoded at the end
            from = resume;
        }
    }

    // ----- text -----

    static std::size_t utf8_length(unsigned char lead) noexcept {
        return lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    }

    // The bytes of the UTF-8 character, or ill-formed subpart (then bad is set), at byte at.
    std::size_t utf8_unit_length(std::size_t at, std::size_t limit, bool& bad) const {
        std::size_t length = 1;
        bool first = true;
        bad = false;
        pyish::detail::decode_utf8_with(std::string_view(rbuf.data() + at, std::min<std::size_t>(4, limit - at)),
            [&](std::uint32_t cp) {
                if (first) length = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
                first = false;
            },
            [&](std::size_t s, std::size_t e) {
                if (first) {
                    length = e - s;
                    bad = true;
                }
                first = false;
            });
        return length;
    }

    // Whether bytes [at, rend), not yet decoded, are the start of a UTF-8 character that more
    // of the file may complete.
    bool waiting_tail(std::size_t at) const {
        if (at_eof || at < clean_end || at >= rend || codec != pyish::detail::codec::utf8) return false;
        const auto lead = static_cast<unsigned char>(rbuf[at]);
        bool bad = false;
        const std::size_t len = utf8_unit_length(at, rend, bad);
        return bad && at + len == rend && lead >= 0xC2 && lead <= 0xF4 && len < utf8_length(lead);
    }

    // Decodes what has been read since the last call (see clean_end).
    void check_text() {
        if (clean_end >= rend) return;
        const std::size_t old = clean_end;
        bool ascii = true;
        std::size_t bad;
        if (codec == pyish::detail::codec::utf8) {
            const std::size_t found = pyish::detail::find_invalid_utf8(std::string_view(rbuf.data() + old, rend - old), ascii);
            bad = found == npos ? rend : old + found;
        } else {
            bad = first_high_byte(rbuf.data(), old, rend);
        }
        if (high_at == old) high_at = ascii ? bad : first_high_byte(rbuf.data(), old, bad);
        clean_end = bad;
        if (bad < rend) decode_from(bad);
    }

    // Replaces bytes from start, the first the codec cannot take as they are, with their
    // decoding; stops at bytes that may still be completed, and leaves bad bytes under strict.
    void decode_from(std::size_t start) {
        const bool latin1 = codec == pyish::detail::codec::latin1;
        if (!lenient()) return;
        std::string out;
        std::size_t i = start;
        while (i < rend) {
            std::size_t good_end;
            if (codec == pyish::detail::codec::utf8) {
                bool ascii = true;
                const std::size_t found = pyish::detail::find_invalid_utf8(std::string_view(rbuf.data() + i, rend - i), ascii);
                good_end = found == npos ? rend : i + found;
            } else {
                good_end = first_high_byte(rbuf.data(), i, rend);
            }
            out.append(rbuf.data() + i, good_end - i);
            i = good_end;
            if (i == rend) break;
            const std::size_t out_at = start + out.size();
            if (latin1) {
                pyish::detail::append_utf8(static_cast<unsigned char>(rbuf[i]), out);
                edits.push_back({out_at, start + out.size(), 1});
                ++i;
                continue;
            }
            std::size_t len = 1;
            if (codec == pyish::detail::codec::utf8) {
                if (waiting_tail(i)) break;
                bool bad = false;
                len = utf8_unit_length(i, rend, bad);
            }
            if (errors == "replace") {
                pyish::detail::append_utf8(0xFFFD, out);
            } else if (errors == "backslashreplace") {
                for (std::size_t k = i; k < i + len; ++k) {
                    pyish::detail::append_escape(out, static_cast<unsigned char>(rbuf[k]));
                }
            }
            edits.push_back({out_at, start + out.size(), len});
            i += len;
        }
        // Put out in place of [start, i).
        const std::size_t new_rend = rend - (i - start) + out.size();
        if (new_rend > rbuf.size()) rbuf.resize(std::max(new_rend, rbuf.size() * 2));
        std::memmove(rbuf.data() + start + out.size(), rbuf.data() + i, rend - i);
        std::memcpy(rbuf.data() + start, out.data(), out.size());
        rend = new_rend;
        clean_end = start + out.size();
        if (high_at == start) high_at = first_high_byte(rbuf.data(), start, clean_end);
    }

    // Marks [rpos, to) consumed.
    void consume(std::size_t to) {
        rpos = to;
        if (clean_end < rpos) {
            clean_end = high_at = rpos;
        } else if (high_at < rpos) {
            high_at = first_high_byte(rbuf.data(), rpos, clean_end);
        }
        if (!edits.empty()) drop_consumed_edits();
    }

    // Whether check_text decodes every bad byte (else they stay, to raise when read).
    bool lenient() const {
        return codec == pyish::detail::codec::latin1 || errors == "replace" || errors == "ignore" ||
            errors == "backslashreplace";
    }

    // A str from decoded bytes (or, with bad bytes left under strict, the error).
    str make_text(std::string bytes) const {
        bool ascii = true;
        const bool decoded = codec == pyish::detail::codec::ascii && !lenient()
            ? (ascii = pyish::detail::is_ascii(bytes))
            : pyish::detail::find_invalid_utf8(bytes, ascii) == npos;
        if (decoded) {
            return ascii ? pyish::detail::str_access::from_ascii(std::move(bytes))
                         : pyish::detail::str_access::from_well_formed(std::move(bytes));
        }
        return str::decode(bytes, codec == pyish::detail::codec::ascii ? "ascii" : "utf-8", errors);
    }

    // Sets out to the text of bytes [start, end) of the buffer, reusing out's own buffer.
    // Universal newlines translate the terminator at term.
    void text_span(std::size_t start, std::size_t end, std::size_t term, str& out) {
        const bool translate = newline == newline_mode::universal && term < end && rbuf[term] == '\r';
        if (end <= clean_end) {
            std::string& bytes = pyish::detail::str_access::bytes(out);
            bytes.assign(rbuf.data() + start, (translate ? term : end) - start);
            if (translate) bytes += '\n';
            pyish::detail::str_access::mark(out, end <= high_at);
            return;
        }
        std::string bytes(rbuf.data() + start, end - start);
        if (newline == newline_mode::universal) translate_newlines(bytes);
        out = make_text(std::move(bytes));
    }

    // The end of the first chars characters from rpos, within [rpos, limit) of the buffer, and
    // how many there are. "\r\n" is one character under universal newlines.
    std::size_t text_bytes_for_chars(std::size_t chars, std::size_t limit, std::size_t* counted = nullptr) {
        check_text();
        limit = std::min(limit, rend);  // npos for all of it (decoding changes how much that is)
        std::size_t at = rpos;
        std::size_t taken = 0;
        for (; taken < chars && at < limit; ++taken) {
            const auto b = static_cast<unsigned char>(rbuf[at]);
            if (b < 0x80) {
                at += b == '\r' && newline == newline_mode::universal && at + 1 < limit && rbuf[at + 1] == '\n' ? 2 : 1;
            } else if (at < clean_end) {
                at += utf8_length(b);
            } else {
                bool bad = false;
                at += codec == pyish::detail::codec::utf8 ? utf8_unit_length(at, limit, bad) : 1;
            }
        }
        if (counted) *counted = taken;
        return at;
    }

    // Whether the unread bytes end partway through something more of the file could
    // complete: a UTF-8 character, or (under universal newlines) a "\r" that may begin "\r\n".
    bool unfinished_tail() const {
        if (rend == rpos || at_eof) return false;
        if (newline == newline_mode::universal && rbuf[rend - 1] == '\r') return true;
        if (codec != pyish::detail::codec::utf8) return false;
        for (std::size_t back = 1; back <= 3 && back <= rend - rpos; ++back) {
            const auto b = static_cast<unsigned char>(rbuf[rend - back]);
            if ((b & 0xC0) == 0x80) continue;  // a continuation byte: look further back
            return b >= 0xC0 && utf8_length(b) > back;
        }
        return false;
    }

    str readline(std::int64_t limit) {
        str line;
        readline_into(line, limit);
        return line;
    }

    // readline() into line (reusing its buffer); false at end of file.
    bool readline_into(str& line, std::int64_t limit) {
        prepare_read();
        if (rpos == rend && !fill()) {
            pyish::detail::str_access::bytes(line).clear();
            pyish::detail::str_access::mark(line, true);
            return false;
        }
        std::size_t term = 0;
        std::size_t end = line_end(newline, term, true);
        if (limit >= 0) {
            const std::size_t cut = text_bytes_for_chars(static_cast<std::size_t>(limit), end);
            if (cut < end) {
                end = cut;
                term = std::min(term, end);
            }
        }
        text_span(rpos, end, term, line);
        consume(end);
        return !line.utf8_ref().empty();
    }

    str read_text(std::int64_t size) {
        prepare_read();
        if (size < 0) {
            check_text();
            std::string bytes(rbuf.data() + rpos, clean_end - rpos);
            std::string rest(rbuf.data() + clean_end, rend - clean_end);
            reset_read_buffer();
            read_rest(rest);
            bool rest_ascii = true;
            const bool fine = codec == pyish::detail::codec::utf8
                ? pyish::detail::find_invalid_utf8(rest, rest_ascii) == npos
                : (rest_ascii = pyish::detail::is_ascii(rest));
            if (fine && bytes.empty()) {
                // The usual case, the whole file in one piece: checked once, never copied.
                if (newline == newline_mode::universal) translate_newlines(rest);
                return rest_ascii ? pyish::detail::str_access::from_ascii(std::move(rest))
                                  : pyish::detail::str_access::from_well_formed(std::move(rest));
            }
            if (fine) {
                bytes += rest;
            } else {
                bytes += str::decode(rest, encoding, errors).utf8_ref();
            }
            if (newline == newline_mode::universal) translate_newlines(bytes);
            return make_text(std::move(bytes));
        }
        // size characters, reading more as needed so that a character or "\r\n" split across
        // reads is taken whole.
        std::string bytes;
        std::size_t left = static_cast<std::size_t>(size);
        bool eof = false;
        while (left > 0) {
            if (rpos == rend) {
                if (eof || !fill()) break;
            }
            std::size_t counted = 0;
            // Kept relative to rpos: reading more moves the unread bytes, even at end of file.
            const std::size_t take = text_bytes_for_chars(left, npos, &counted) - rpos;
            if (rpos + take == rend && !eof && unfinished_tail()) {
                if (!fill()) eof = true;
                continue;
            }
            bytes.append(rbuf.data() + rpos, take);
            consume(rpos + take);
            left -= std::min(left, counted);
        }
        if (newline == newline_mode::universal) translate_newlines(bytes);
        return make_text(std::move(bytes));
    }

    std::size_t write_text(const str& text) {
        prepare_write();
        const bool well_formed = pyish::detail::str_access::is_well_formed(text);
        const bool ascii = pyish::detail::str_access::known_ascii(text);
        std::string encoded;
        std::string_view bytes;
        if (well_formed && (codec == pyish::detail::codec::utf8 || ascii)) {
            bytes = text.utf8_ref();
        } else {
            encoded = text.encode(encoding, errors);
            bytes = encoded;
        }
        if (!write_newline.empty() && bytes.find('\n') != std::string_view::npos) {
            std::string translated;
            translated.reserve(bytes.size() + 16);
            for (const char c : bytes) {
                if (c == '\n') {
                    translated += write_newline;
                } else {
                    translated += c;
                }
            }
            encoded = std::move(translated);
            bytes = encoded;
        }
        buffered_write(bytes.data(), bytes.size());
        if (line_buffering && text.utf8_ref().find_first_of("\n\r") != std::string::npos) flush_writes();
        if (!well_formed) return text.length();
        return ascii ? text.utf8_ref().size() : pyish::detail::count_code_points(text.utf8_ref());
    }

    // ----- binary -----

    Bytes read_bytes(std::int64_t size) {
        prepare_read();
        std::vector<std::uint8_t> out;
        if (size < 0) {
            out.assign(rbuf.data() + rpos, rbuf.data() + rend);
            reset_read_buffer();
            read_rest(out);
            return Bytes(std::move(out));
        }
        const auto wanted = static_cast<std::size_t>(size);
        out.resize(wanted);
        std::size_t got = std::min(wanted, rend - rpos);
        std::memcpy(out.data(), rbuf.data() + rpos, got);
        rpos += got;
        while (got < wanted) {
            if (wanted - got >= buffer_size) {
                const std::size_t n = read_some(reinterpret_cast<char*>(out.data()) + got, wanted - got);
                if (n == 0) break;
                got += n;
                continue;
            }
            if (!fill()) break;
            const std::size_t n = std::min(wanted - got, rend - rpos);
            std::memcpy(out.data() + got, rbuf.data() + rpos, n);
            rpos += n;
            got += n;
        }
        if (rpos == rend) reset_read_buffer();
        out.resize(got);
        return Bytes(std::move(out));
    }

    Bytes readline_bytes(std::int64_t limit) {
        prepare_read();
        if (rpos == rend && !fill()) return Bytes();
        std::size_t term = 0;
        std::size_t end = line_end(newline_mode::lf, term, false);
        if (limit >= 0) end = std::min(end, rpos + static_cast<std::size_t>(limit));
        const auto* p = reinterpret_cast<const std::uint8_t*>(rbuf.data());
        Bytes line(std::vector<std::uint8_t>(p + rpos, p + end));
        rpos = end;
        return line;
    }
};

struct file_access {
    static file& of(TextIOWrapper& f) { return *f.file_; }
    static const file& of(const TextIOWrapper& f) { return *f.file_; }
    static file& of(BufferedFile& f) { return *f.file_; }
    static const file& of(const BufferedFile& f) { return *f.file_; }
    static TextIOWrapper text(std::unique_ptr<file> f) { return TextIOWrapper(std::move(f)); }
    static BufferedFile binary(std::unique_ptr<file> f) { return BufferedFile(std::move(f)); }
};

namespace {

struct parsed_mode {
    bool reading = false, writing = false, appending = false, creating = false, truncating = false;
    bool plus = false, binary = false, text = false;
};

parsed_mode parse_mode(std::string_view mode) {
    parsed_mode m;
    int kinds = 0;
    std::string seen;
    for (const char c : mode) {
        if (std::string_view("rwxab+t").find(c) == std::string_view::npos || seen.find(c) != std::string::npos) {
            throw ValueError("invalid mode: '" + std::string(mode) + "'");
        }
        seen += c;
        switch (c) {
        case 'r': m.reading = true; ++kinds; break;
        case 'w': m.writing = m.truncating = true; ++kinds; break;
        case 'x': m.writing = m.creating = true; ++kinds; break;
        case 'a': m.writing = m.appending = true; ++kinds; break;
        case '+': m.plus = m.reading = m.writing = true; break;
        case 'b': m.binary = true; break;
        case 't': m.text = true; break;
        }
    }
    if (m.text && m.binary) throw ValueError("can't have text and binary mode at once");
    if (kinds != 1) throw ValueError("must have exactly one of create/read/write/append mode");
    return m;
}

std::unique_ptr<file> open_file(const path_arg& target, const parsed_mode& m, int buffering, bool closefd) {
    auto f = std::make_unique<file>();
    f->reading = m.reading;
    f->writing = m.writing;
    f->appending = m.appending;
    f->plus = m.plus;
    if (target.is_fd()) {
        f->fd = target.fd();
        f->closefd = closefd;
        f->name_is_fd = true;
        f->name = std::to_string(target.fd());
    } else {
        if (!closefd) throw ValueError("Cannot use closefd=False with file name");
        int flags = O_CLOEXEC;
        flags |= m.plus ? O_RDWR : m.reading ? O_RDONLY : O_WRONLY;
        if (m.truncating) flags |= O_CREAT | O_TRUNC;
        if (m.creating) flags |= O_CREAT | O_EXCL;
        if (m.appending) flags |= O_CREAT | O_APPEND;
        f->name = target.path();
        int fd;
        do {
            fd = ::open(f->name.c_str(), flags, 0666);
        } while (fd < 0 && errno == EINTR);
        if (fd < 0) raise_os_error(errno, &f->name);
        f->fd = fd;
    }
    struct stat st {};
    if (::fstat(f->fd, &st) != 0) {
        const int err = errno;
        f->close();
        raise_os_error(err);
    }
    if (S_ISDIR(st.st_mode)) {
        f->close();
        raise_os_error(EISDIR, &f->name);
    }
    if (buffering > 1) {
        f->buffer_size = static_cast<std::size_t>(buffering);
    } else if (st.st_blksize > 1) {
        f->buffer_size = std::clamp<std::size_t>(static_cast<std::size_t>(st.st_blksize), default_buffer_size, 8u << 20);
    }
    f->seekable = ::lseek(f->fd, 0, SEEK_CUR) >= 0;
    if (m.appending && f->seekable) f->lseek_or_raise(0, SEEK_END);
    return f;
}

} // namespace

} // namespace detail

using detail::file_access;

// ===== open =====

TextIOWrapper open_text(const path_arg& file, std::string_view mode, int buffering, std::string_view encoding,
    std::string_view errors, std::optional<std::string_view> newline, bool closefd) {
    const auto m = detail::parse_mode(mode);
    if (m.binary) throw ValueError("binary mode '" + std::string(mode) + "' needs open<Bytes>");
    if (buffering == 0) throw ValueError("can't have unbuffered text I/O");
    const auto codec = pyish::detail::require_codec(encoding);
    detail::newline_mode newline_mode = detail::newline_mode::universal;
    std::string_view write_newline;
    if (newline) {
        if (*newline == "") {
            newline_mode = detail::newline_mode::untranslated;
        } else if (*newline == "\n") {
            newline_mode = detail::newline_mode::lf;
        } else if (*newline == "\r") {
            newline_mode = detail::newline_mode::cr;
            write_newline = "\r";
        } else if (*newline == "\r\n") {
            newline_mode = detail::newline_mode::crlf;
            write_newline = "\r\n";
        } else {
            throw ValueError("illegal newline value: " + std::string(*newline));
        }
    }
    auto f = detail::open_file(file, m, buffering, closefd);
    f->mode = std::string(mode);
    f->codec = codec;
    f->encoding = std::string(encoding);
    f->errors = std::string(errors);
    f->newline = newline_mode;
    f->write_newline = write_newline;
    f->line_buffering = buffering == 1 || (buffering < 0 && ::isatty(f->fd));
    return file_access::text(std::move(f));
}

BufferedFile open_binary(const path_arg& file, std::string_view mode, int buffering, bool closefd) {
    const auto m = detail::parse_mode(mode);
    if (m.text) throw ValueError("text mode '" + std::string(mode) + "' needs open<str>");
    auto f = detail::open_file(file, m, buffering, closefd);
    f->mode = m.creating ? "xb" : m.appending ? "ab" : m.reading && !m.truncating ? "rb" : "wb";
    if (m.plus) f->mode += '+';
    f->write_through = buffering == 0;
    return file_access::binary(std::move(f));
}

// ===== TextIOWrapper =====

TextIOWrapper::TextIOWrapper(std::unique_ptr<detail::file> file) : file_(std::move(file)) {}
TextIOWrapper::TextIOWrapper(TextIOWrapper&& other) noexcept = default;
TextIOWrapper& TextIOWrapper::operator=(TextIOWrapper&& other) noexcept = default;
TextIOWrapper::~TextIOWrapper() = default;

str TextIOWrapper::read(std::int64_t size) { return file_->read_text(size); }
str TextIOWrapper::readline(std::int64_t size) { return file_->readline(size); }

std::vector<str> TextIOWrapper::readlines(std::int64_t hint) {
    std::vector<str> lines;
    file_->prepare_read();
    if (hint <= 0) lines.reserve(file_->estimate_lines());
    std::size_t total = 0;
    str line;
    while (next_line(line)) {
        total += line.utf8_ref().size();
        lines.push_back(std::move(line));
        if (hint > 0 && total >= static_cast<std::size_t>(hint)) break;
    }
    return lines;
}

std::size_t TextIOWrapper::write(const str& text) { return file_->write_text(text); }

std::int64_t TextIOWrapper::seek(std::int64_t offset, int whence) {
    file_->check_open();
    if (whence == SEEK_CUR && offset != 0) throw UnsupportedOperation("can't do nonzero cur-relative seeks");
    if (whence == SEEK_END && offset != 0) throw UnsupportedOperation("can't do nonzero end-relative seeks");
    return file_->seek(offset, whence);
}

std::int64_t TextIOWrapper::tell() { return file_->tell(); }
std::int64_t TextIOWrapper::truncate(std::optional<std::int64_t> size) { return file_->truncate(size); }

void TextIOWrapper::flush() {
    file_->check_open();
    file_->flush_writes();
}

void TextIOWrapper::close() {
    if (file_) file_->close();
}

bool TextIOWrapper::closed() const noexcept { return !file_ || file_->fd < 0; }

bool TextIOWrapper::readable() const {
    file_->check_open();
    return file_->reading;
}

bool TextIOWrapper::writable() const {
    file_->check_open();
    return file_->writing;
}

bool TextIOWrapper::seekable() const {
    file_->check_open();
    return file_->seekable;
}

bool TextIOWrapper::isatty() const {
    file_->check_open();
    return ::isatty(file_->fd) != 0;
}

int TextIOWrapper::fileno() const {
    file_->check_open();
    return file_->fd;
}

str TextIOWrapper::name() const { return str(file_->name); }
str TextIOWrapper::mode() const { return str(file_->mode); }
str TextIOWrapper::encoding() const { return str(file_->encoding); }
str TextIOWrapper::errors() const { return str(file_->errors); }
bool TextIOWrapper::line_buffering() const { return file_->line_buffering; }

str TextIOWrapper::__repr__() const {
    const auto& f = *file_;
    const std::string name = f.name_is_fd ? f.name : detail::quote(f.name);
    return str("<_io.TextIOWrapper name=" + name + " mode=" + detail::quote(f.mode) + " encoding=" +
        detail::quote(f.encoding) + ">");
}

bool TextIOWrapper::next_line(str& line) { return file_->readline_into(line, -1); }

str TextIOWrapper::__next__() {
    str line;
    if (!next_line(line)) throw StopIteration("");
    return line;
}

// ===== BufferedFile =====

BufferedFile::BufferedFile(std::unique_ptr<detail::file> file) : file_(std::move(file)) {}
BufferedFile::BufferedFile(BufferedFile&& other) noexcept = default;
BufferedFile& BufferedFile::operator=(BufferedFile&& other) noexcept = default;
BufferedFile::~BufferedFile() = default;

Bytes BufferedFile::read(std::int64_t size) { return file_->read_bytes(size); }
Bytes BufferedFile::readline(std::int64_t size) { return file_->readline_bytes(size); }

std::vector<Bytes> BufferedFile::readlines(std::int64_t hint) {
    std::vector<Bytes> lines;
    file_->prepare_read();
    if (hint <= 0) lines.reserve(file_->estimate_lines());
    std::size_t total = 0;
    Bytes line;
    while (next_line(line)) {
        total += line.size();
        lines.push_back(std::move(line));
        if (hint > 0 && total >= static_cast<std::size_t>(hint)) break;
    }
    return lines;
}

std::size_t BufferedFile::write_bytes(const std::uint8_t* data, std::size_t size) {
    file_->prepare_write();
    file_->buffered_write(reinterpret_cast<const char*>(data), size);
    return size;
}

std::size_t BufferedFile::write(const Bytes& data) { return write_bytes(data.data().data(), data.size()); }
std::size_t BufferedFile::write(const ByteArray& data) { return write_bytes(data.data().data(), data.size()); }

std::int64_t BufferedFile::seek(std::int64_t offset, int whence) { return file_->seek(offset, whence); }
std::int64_t BufferedFile::tell() { return file_->tell(); }
std::int64_t BufferedFile::truncate(std::optional<std::int64_t> size) { return file_->truncate(size); }

void BufferedFile::flush() {
    file_->check_open();
    file_->flush_writes();
}

void BufferedFile::close() {
    if (file_) file_->close();
}

bool BufferedFile::closed() const noexcept { return !file_ || file_->fd < 0; }

bool BufferedFile::readable() const {
    file_->check_open();
    return file_->reading;
}

bool BufferedFile::writable() const {
    file_->check_open();
    return file_->writing;
}

bool BufferedFile::seekable() const {
    file_->check_open();
    return file_->seekable;
}

bool BufferedFile::isatty() const {
    file_->check_open();
    return ::isatty(file_->fd) != 0;
}

int BufferedFile::fileno() const {
    file_->check_open();
    return file_->fd;
}

str BufferedFile::name() const { return str(file_->name); }
str BufferedFile::mode() const { return str(file_->mode); }

str BufferedFile::__repr__() const {
    const auto& f = *file_;
    const char* kind = f.plus ? "BufferedRandom" : f.reading ? "BufferedReader" : "BufferedWriter";
    const std::string name = f.name_is_fd ? f.name : detail::quote(f.name);
    return str(std::string("<_io.") + kind + " name=" + name + ">");
}

bool BufferedFile::next_line(Bytes& line) {
    line = file_->readline_bytes(-1);
    return line.size() > 0;
}

Bytes BufferedFile::__next__() {
    Bytes line;
    if (!next_line(line)) throw StopIteration("");
    return line;
}

// ===== print and input =====

void detail::append_float(std::string& out, double value) { out += Float(value).to_string(); }

void detail::print_text(TextIOWrapper* file, std::string&& text, bool flush) {
    TextIOWrapper& out = file ? *file : sys::stdout_();
    out.write(str(std::move(text)));
    if (flush) out.flush();
}

} // namespace pyish::io

namespace pyish {

namespace {

// The standard streams live until exit (never destroyed, so printing from other static
// destructors is safe) and are flushed by an atexit handler.
io::TextIOWrapper* make_standard_stream(int fd, const char* name, const char* mode, const char* errors,
    bool line_buffered) {
    auto stream = new io::TextIOWrapper(io::open_text(fd, mode, -1, "utf-8", errors, std::nullopt, false));
    auto& f = io::detail::file_access::of(*stream);
    f.name = name;
    f.name_is_fd = false;
    f.line_buffering = line_buffered || ::isatty(fd) != 0;
    return stream;
}

struct standard_streams {
    io::TextIOWrapper* in;
    io::TextIOWrapper* out;
    io::TextIOWrapper* err;
};

void flush_standard_streams();

standard_streams& streams() {
    static standard_streams s = [] {
        standard_streams made{
            make_standard_stream(0, "<stdin>", "r", "strict", false),
            make_standard_stream(1, "<stdout>", "w", "strict", false),
            make_standard_stream(2, "<stderr>", "w", "backslashreplace", true),
        };
        std::atexit(flush_standard_streams);
        return made;
    }();
    return s;
}

void flush_standard_streams() {
    for (io::TextIOWrapper* stream : {streams().out, streams().err}) {
        try {
            if (!stream->closed()) stream->flush();
        } catch (...) {
        }
    }
}

} // namespace

io::TextIOWrapper& sys::stdin_() { return *streams().in; }
io::TextIOWrapper& sys::stdout_() { return *streams().out; }
io::TextIOWrapper& sys::stderr_() { return *streams().err; }

str input(const str& prompt) {
    auto& out = sys::stdout_();
    if (!prompt.utf8_ref().empty()) out.write(prompt);
    out.flush();
    str line = sys::stdin_().readline();
    const std::string& bytes = line.utf8_ref();
    if (bytes.empty()) throw EOFError("EOF when reading a line");
    if (bytes.back() != '\n') return line;
    std::string without(bytes, 0, bytes.size() - 1);
    return pyish::detail::str_access::known_ascii(line) ? pyish::detail::str_access::from_ascii(std::move(without))
                                                         : pyish::detail::str_access::from_well_formed(std::move(without));
}

} // namespace pyish
