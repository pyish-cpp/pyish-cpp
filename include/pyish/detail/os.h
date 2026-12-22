#pragma once

// What io, subprocess and multiprocessing share of the operating system (src/os.cpp): errors as
// Python raises them, descriptors that child processes do not inherit, and writing to a pipe
// whose reader is gone without the SIGPIPE that would end the process.

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <poll.h>
#include <sys/types.h>
#include <sys/uio.h>

namespace pyish::io {
class BufferedFile;
}

namespace pyish::detail::os {

// A string as Python's repr shows it in messages: single quotes unless it holds one.
std::string quote(std::string_view text);

// Raises the OSError subclass Python uses for err, with Python's message.
[[noreturn]] void raise_os_error(int err, const std::string* filename = nullptr);

// (read end, write end) of a new pipe, both close-on-exec.
std::pair<int, int> make_pipe();

void set_cloexec(int fd) noexcept;

// Python ignores SIGPIPE, so writing to a pipe with no reader is a BrokenPipeError there. A
// library cannot ignore it for the whole process, so it is kept from single writes: call
// prevent_sigpipe once for a descriptor, then write with write_nosigpipe (as writev(2), errno
// EPIPE when the reader is gone).
void prevent_sigpipe(int fd) noexcept;
ssize_t write_nosigpipe(int fd, const iovec* parts, int count) noexcept;
// The same for all of a file's writes.
void prevent_sigpipe(io::BufferedFile& file) noexcept;

// When a wait of timeout seconds ends: never (nullopt) without a timeout or with one too long
// to count; now if it is negative.
using time_point = std::chrono::steady_clock::time_point;
std::optional<time_point> deadline_after(std::optional<double> timeout);

// poll(2) until a descriptor is ready or the deadline passes; the number that are ready.
int poll_until(pollfd* fds, std::size_t count, std::optional<time_point> deadline);

} // namespace pyish::detail::os
