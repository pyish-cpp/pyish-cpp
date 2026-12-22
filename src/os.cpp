// See include/pyish/detail/os.h.
#include "pyish/detail/os.h"

#include "pyish/exceptions.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#if !defined(__APPLE__)
#include <pthread.h>
#endif

namespace pyish::detail::os {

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

void raise_os_error(int err, const std::string* filename) {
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

void set_cloexec(int fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFD);
    if (flags >= 0 && !(flags & FD_CLOEXEC)) ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
}

std::pair<int, int> make_pipe() {
    int fds[2];
#if defined(__APPLE__)
    // There is no pipe2: a child another thread starts in between by other means than
    // subprocess (whose children inherit only what they are given) could inherit these.
    if (::pipe(fds) != 0) raise_os_error(errno);
    set_cloexec(fds[0]);
    set_cloexec(fds[1]);
#else
    if (::pipe2(fds, O_CLOEXEC) != 0) raise_os_error(errno);
#endif
    return {fds[0], fds[1]};
}

void prevent_sigpipe(int fd) noexcept {
#if defined(__APPLE__)
    ::fcntl(fd, F_SETNOSIGPIPE, 1);
#else
    static_cast<void>(fd);
#endif
}

ssize_t write_nosigpipe(int fd, const iovec* parts, int count) noexcept {
#if defined(__APPLE__)
    return ::writev(fd, parts, count);  // F_SETNOSIGPIPE holds for the descriptor
#else
    // SIGPIPE goes to the thread that wrote: hold it back, and take it if this write raised it.
    sigset_t sigpipe, before, pending;
    sigemptyset(&sigpipe);
    sigaddset(&sigpipe, SIGPIPE);
    sigpending(&pending);
    const bool was_pending = sigismember(&pending, SIGPIPE) == 1;
    pthread_sigmask(SIG_BLOCK, &sigpipe, &before);
    const ssize_t n = ::writev(fd, parts, count);
    const int err = errno;
    if (n < 0 && err == EPIPE && !was_pending) {
        const timespec now{0, 0};
        while (sigtimedwait(&sigpipe, nullptr, &now) < 0 && errno == EINTR) {}
    }
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    errno = err;
    return n;
#endif
}

std::optional<time_point> deadline_after(std::optional<double> timeout) {
    if (!timeout) return std::nullopt;
    if (std::isnan(*timeout)) throw ValueError("Invalid value NaN (not a number)");
    if (*timeout > 1e9) return std::nullopt;  // thirty years
    const std::chrono::duration<double> wait(std::max(*timeout, 0.0));
    return std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(wait);
}

int poll_until(pollfd* fds, std::size_t count, std::optional<time_point> deadline) {
    for (;;) {
        int wait_ms = -1;
        if (deadline) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now());
            wait_ms = static_cast<int>(std::clamp<long long>(left.count(), 0, INT_MAX));
        }
        const int ready = ::poll(fds, static_cast<nfds_t>(count), wait_ms);
        if (ready > 0) return ready;
        if (ready < 0 && errno != EINTR) raise_os_error(errno);
        if (deadline && std::chrono::steady_clock::now() >= *deadline) return 0;
    }
}

} // namespace pyish::detail::os
