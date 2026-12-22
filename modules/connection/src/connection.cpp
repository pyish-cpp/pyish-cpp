// Python's multiprocessing.connection (see the header), after CPython's
// Lib/multiprocessing/connection.py: the same checks, messages and framing.
//
// A message is its length as a big-endian int32, then its bytes; one over 0x7fffffff bytes has
// the length -1 and then the real one as a big-endian uint64.
#include <pyish/multiprocessing/connection.h>
#include <pyish/multiprocessing/reduction.h>

#include <pyish/detail/os.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>

namespace pyish::multiprocessing {

namespace os = pyish::detail::os;

ProcessError::ProcessError(const std::string& msg) : Exception(msg.empty() ? "ProcessError" : msg) {}

BufferTooShort::BufferTooShort(Bytes message)
    : ProcessError("BufferTooShort: the message has " + std::to_string(message.size()) + " bytes"),
      message_(std::make_shared<const Bytes>(std::move(message))) {}

namespace connection {

namespace {

// Space for a message is taken whole up to this size, then as the data arrives, so that a
// corrupt length does not ask for all of memory.
constexpr std::size_t trusted_size = std::size_t{64} << 20;
// The most one read or write asks for: macOS refuses more than INT_MAX.
constexpr std::size_t max_transfer = std::size_t{1} << 30;

ssize_t write_parts(int fd, bool is_socket, iovec* parts, int count) noexcept {
#if !defined(__APPLE__)
    if (is_socket) {
        msghdr message{};
        message.msg_iov = parts;
        message.msg_iovlen = static_cast<decltype(message.msg_iovlen)>(count);
        return ::sendmsg(fd, &message, MSG_NOSIGNAL);
    }
#else
    static_cast<void>(is_socket);
#endif
    return os::write_nosigpipe(fd, parts, count);
}

// Reads size bytes, waiting for them. If the peer closes before the first, EOFError, as in
// Python: also when that is between a message's length and its bytes.
void read_all(int fd, std::uint8_t* out, std::size_t size) {
    std::size_t done = 0;
    while (done < size) {
        const ssize_t n = ::read(fd, out + done, std::min(size - done, max_transfer));
        if (n < 0) {
            if (errno == EINTR) continue;
            os::raise_os_error(errno);
        }
        if (n == 0) {
            if (done == 0) throw EOFError();
            throw OSError("got end of file during message");
        }
        done += static_cast<std::size_t>(n);
    }
}

// macOS gives a Unix socket buffers of 8 KiB, at which a large message takes a wakeup of each
// side for every 8 KiB. Linux's default is over 200 KiB.
void enlarge_buffers(int fd) noexcept {
#if defined(__APPLE__)
    const int size = 256 * 1024;
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof size);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
#else
    static_cast<void>(fd);
#endif
}

class descriptor {
public:
    explicit descriptor(int fd = -1) noexcept : fd_(fd) {}
    descriptor(const descriptor&) = delete;
    descriptor& operator=(const descriptor&) = delete;
    ~descriptor() { reset(); }
    [[nodiscard]] int get() const noexcept { return fd_; }
    int release() noexcept { return std::exchange(fd_, -1); }
    void reset(int fd = -1) noexcept {
        if (fd_ >= 0) ::close(fd_);
        fd_ = fd;
    }

private:
    int fd_;
};

int unix_socket() {
#if defined(__APPLE__)
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd >= 0) os::set_cloexec(fd);
#else
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
#endif
    if (fd < 0) os::raise_os_error(errno);
    return fd;
}

sockaddr_un unix_address(const std::string& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.find('\0') != std::string::npos) throw ValueError("not the path of a socket");
    if (path.size() >= sizeof address.sun_path) throw OSError("AF_UNIX path too long");
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    return address;
}

void put_big_endian(std::uint8_t* out, std::uint64_t value, int bytes) noexcept {
    for (int i = bytes; i-- > 0; value >>= 8) out[i] = static_cast<std::uint8_t>(value);
}

std::uint64_t big_endian(const std::uint8_t* in, int bytes) noexcept {
    std::uint64_t value = 0;
    for (int i = 0; i < bytes; ++i) value = value << 8 | in[i];
    return value;
}

} // namespace

struct Connection::state {
    int fd;
    bool is_socket = false;
    std::atomic<bool> readable;
    std::atomic<bool> writable;
    // The calls using fd, and closed_bit once close() was called. fd is closed by whichever
    // comes last, so no call finds its descriptor closed, or reopened as something else.
    static constexpr std::uint32_t closed_bit = 1u << 31;
    std::atomic<std::uint32_t> uses{0};
    std::mutex sending;
    std::mutex receiving;

    state(int handle, bool can_read, bool can_write) : fd(handle), readable(can_read), writable(can_write) {}
    ~state() { close(); }

    [[nodiscard]] bool closed() const noexcept { return (uses.load(std::memory_order_acquire) & closed_bit) != 0; }

    void close() noexcept {
        if (uses.fetch_or(closed_bit, std::memory_order_acq_rel) == 0) ::close(fd);
    }

    std::uint64_t receive_size();
    [[noreturn]] void bad_message_length();
    Bytes receive(std::uint64_t size);
};

// Keeps the descriptor open for the length of a call; an OSError if it is closed.
class Connection::lease {
public:
    explicit lease(const Connection& connection) : state_(connection.state_.get()) {
        std::uint32_t uses = state_ ? state_->uses.load(std::memory_order_relaxed) : state::closed_bit;
        do {
            if (uses & state::closed_bit) throw OSError("handle is closed");
        } while (!state_->uses.compare_exchange_weak(uses, uses + 1, std::memory_order_acquire));
    }
    lease(lease&& other) noexcept : state_(std::exchange(other.state_, nullptr)) {}
    lease& operator=(lease&&) = delete;
    ~lease() {
        if (state_ && state_->uses.fetch_sub(1, std::memory_order_acq_rel) == (state::closed_bit | 1)) ::close(state_->fd);
    }

    void check_readable() const {
        if (!state_->readable.load(std::memory_order_relaxed)) throw OSError("connection is write-only");
    }
    void check_writable() const {
        if (!state_->writable.load(std::memory_order_relaxed)) throw OSError("connection is read-only");
    }

private:
    state* state_;
};

// The length of the next message.
std::uint64_t Connection::state::receive_size() {
    std::uint8_t header[8];
    read_all(fd, header, 4);
    const std::uint64_t size = big_endian(header, 4);
    if (size <= 0x7fffffff) return size;
    if (size != 0xffffffff) bad_message_length();
    read_all(fd, header, 8);
    return big_endian(header, 8);
}

// The rest of the stream cannot be made sense of: no more is read from it.
void Connection::state::bad_message_length() {
    if (writable.load(std::memory_order_relaxed)) {
        readable.store(false, std::memory_order_relaxed);
    } else {
        close();
    }
    throw OSError("bad message length");
}

Bytes Connection::state::receive(std::uint64_t size) {
    std::vector<std::uint8_t> data;
    while (data.size() < size) {
        const std::size_t have = data.size();
        data.resize(static_cast<std::size_t>(std::min<std::uint64_t>(size, std::max(trusted_size, 2 * have))));
        try {
            read_all(fd, data.data() + have, data.size() - have);
        } catch (const EOFError&) {
            if (have == 0) throw;
            throw OSError("got end of file during message");
        }
    }
    return Bytes(std::move(data));
}

Connection::Connection(int handle, bool readable, bool writable) {
    if (handle < 0) throw ValueError("invalid handle");
    if (!readable && !writable) throw ValueError("at least one of `readable` and `writable` must be True");
    struct stat info;
    if (::fstat(handle, &info) != 0) os::raise_os_error(errno);
    state_ = std::make_unique<state>(handle, readable, writable);
    state_->is_socket = S_ISSOCK(info.st_mode);
    os::set_cloexec(handle);
    if (writable) os::prevent_sigpipe(handle);
}

Connection::Connection(Connection&& other) noexcept = default;
Connection& Connection::operator=(Connection&& other) noexcept = default;
Connection::~Connection() = default;

void Connection::send_bytes(std::span<const std::byte> buf, std::int64_t offset, std::optional<std::int64_t> size) {
    lease{*this}.check_writable();
    const auto n = static_cast<std::int64_t>(buf.size());
    if (offset < 0) throw ValueError("offset is negative");
    if (n < offset) throw ValueError("buffer length < offset");
    if (!size) {
        size = n - offset;
    } else if (*size < 0) {
        throw ValueError("size is negative");
    } else if (*size > n - offset) {
        throw ValueError("buffer length < offset + size");
    }

    std::uint8_t header[12];
    std::size_t header_size = 4;
    if (*size > 0x7fffffff) {
        put_big_endian(header, 0xffffffff, 4);
        put_big_endian(header + 4, static_cast<std::uint64_t>(*size), 8);
        header_size = 12;
    } else {
        put_big_endian(header, static_cast<std::uint64_t>(*size), 4);
    }
    const std::byte* data = buf.data() + offset;
    auto left = static_cast<std::size_t>(*size);

    const std::lock_guard lock(state_->sending);
    const lease open(*this);  // after the lock: closed while waiting for it is closed
    std::size_t header_sent = 0;
    while (header_sent < header_size || left > 0) {
        iovec parts[2];
        int count = 0;
        if (header_sent < header_size) parts[count++] = {header + header_sent, header_size - header_sent};
        if (left > 0) parts[count++] = {const_cast<std::byte*>(data), std::min(left, max_transfer)};
        const ssize_t written = write_parts(state_->fd, state_->is_socket, parts, count);
        if (written < 0) {
            if (errno == EINTR) continue;
            os::raise_os_error(errno);
        }
        auto sent = static_cast<std::size_t>(written);
        const std::size_t of_header = std::min(sent, header_size - header_sent);
        header_sent += of_header;
        sent -= of_header;
        data += sent;
        left -= sent;
    }
}

Bytes Connection::recv_bytes(std::optional<std::int64_t> maxlength) {
    lease{*this}.check_readable();
    if (maxlength && *maxlength < 0) throw ValueError("negative maxlength");
    const std::lock_guard lock(state_->receiving);
    const lease open(*this);
    open.check_readable();  // a bad length may have ended reading meanwhile
    const std::uint64_t size = state_->receive_size();
    if (maxlength && size > static_cast<std::uint64_t>(*maxlength)) state_->bad_message_length();
    return state_->receive(size);
}

std::size_t Connection::recv_bytes_into(std::span<std::byte> buf, std::int64_t offset) {
    lease{*this}.check_readable();
    if (offset < 0) throw ValueError("negative offset");
    if (static_cast<std::uint64_t>(offset) > buf.size()) throw ValueError("offset too large");
    const std::lock_guard lock(state_->receiving);
    const lease open(*this);
    open.check_readable();
    const std::uint64_t size = state_->receive_size();
    const auto room = buf.subspan(static_cast<std::size_t>(offset));
    if (size > room.size()) throw BufferTooShort(state_->receive(size));
    read_all(state_->fd, reinterpret_cast<std::uint8_t*>(room.data()), static_cast<std::size_t>(size));
    return static_cast<std::size_t>(size);
}

bool Connection::poll(std::optional<double> timeout) {
    const lease open(*this);
    open.check_readable();
    pollfd fd{state_->fd, POLLIN, 0};
    return os::poll_until(&fd, 1, os::deadline_after(timeout)) > 0;
}

int Connection::fileno() const {
    if (closed()) throw OSError("handle is closed");
    return state_->fd;
}

void Connection::close() {
    if (state_) state_->close();
}

bool Connection::closed() const noexcept { return !state_ || state_->closed(); }
bool Connection::readable() const noexcept { return state_ && state_->readable.load(std::memory_order_relaxed); }
bool Connection::writable() const noexcept { return state_ && state_->writable.load(std::memory_order_relaxed); }

std::vector<Connection*> wait(const std::vector<Connection*>& object_list, std::optional<double> timeout) {
    std::vector<Connection::lease> open;
    std::vector<pollfd> fds;
    open.reserve(object_list.size());
    fds.reserve(object_list.size());
    for (const Connection* connection : object_list) {
        open.emplace_back(*connection);
        fds.push_back({connection->state_->fd, POLLIN, 0});
    }
    std::vector<Connection*> ready;
    if (os::poll_until(fds.data(), fds.size(), os::deadline_after(timeout)) > 0) {
        for (std::size_t i = 0; i < fds.size(); ++i) {
            if (fds[i].revents != 0) ready.push_back(object_list[i]);
        }
    }
    return ready;
}

// close() closes the write end of a pipe, which wakes the threads in accept(): they poll its
// read end too. Each of them holds the state, so the descriptors they use stay open until the
// last returns.
struct Listener::state {
    std::string address;
    std::string directory;  // the temporary one, if it was made for the address
    descriptor socket;
    descriptor closing;     // the pipe's read end
    std::mutex mutex;
    descriptor open;        // its write end; -1 once closed
    dev_t device = 0;       // the file's, to remove no other
    ino_t inode = 0;

    ~state() { close(); }
    [[nodiscard]] bool closed() {
        const std::lock_guard lock(mutex);
        return open.get() < 0;
    }
    void close() noexcept {
        const std::lock_guard lock(mutex);
        if (open.get() < 0) return;
        open.reset();
        // Another process may have removed the file, and be listening at a new one of its name.
        struct stat info;
        if (::lstat(address.c_str(), &info) == 0 && info.st_dev == device && info.st_ino == inode) ::unlink(address.c_str());
        if (!directory.empty()) ::rmdir(directory.c_str());
    }
};

Listener::Listener(std::optional<std::string> address, int backlog) : state_(std::make_shared<state>()) {
    state& s = *state_;
    if (!address) {
        const char* const base = std::getenv("TMPDIR");
        s.directory = std::string(base && *base ? base : "/tmp") + "/pymp-XXXXXX";
        if (!::mkdtemp(s.directory.data())) {
            s.directory.clear();
            os::raise_os_error(errno);
        }
        address = s.directory + "/listener";
    }
    s.address = std::move(*address);
    try {
        const sockaddr_un name = unix_address(s.address);
        s.socket.reset(unix_socket());
        const int fd = s.socket.get();
        // Not blocking: of several threads woken for one connection, the others wait again.
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
        const auto [read_end, write_end] = os::make_pipe();
        s.closing.reset(read_end);
        descriptor writing(write_end);
        if (::bind(fd, reinterpret_cast<const sockaddr*>(&name), sizeof name) != 0) os::raise_os_error(errno);
        struct stat info;
        // The mode is set before anyone can connect, which is from listen() on.
        if (::chmod(s.address.c_str(), 0600) != 0 || ::lstat(s.address.c_str(), &info) != 0 || ::listen(fd, backlog) != 0) {
            const int err = errno;
            ::unlink(s.address.c_str());
            os::raise_os_error(err);
        }
        s.device = info.st_dev;
        s.inode = info.st_ino;
        s.open.reset(writing.release());
    } catch (...) {
        if (!s.directory.empty()) ::rmdir(s.directory.c_str());
        throw;
    }
}

Listener::Listener(Listener&& other) noexcept = default;
Listener& Listener::operator=(Listener&& other) noexcept {
    if (this != &other) {
        close();
        state_ = std::move(other.state_);
    }
    return *this;
}
Listener::~Listener() { close(); }

Connection Listener::accept() {
    const std::shared_ptr<state> s = state_;
    for (;;) {
        if (!s || s->closed()) throw OSError("listener is closed");
        pollfd fds[2] = {{s->socket.get(), POLLIN, 0}, {s->closing.get(), POLLIN, 0}};
        os::poll_until(fds, 2, std::nullopt);
        if (fds[1].revents != 0) continue;  // closed
#if defined(__APPLE__)
        descriptor accepted(::accept(s->socket.get(), nullptr, nullptr));
#else
        descriptor accepted(::accept4(s->socket.get(), nullptr, nullptr, SOCK_CLOEXEC));
#endif
        if (accepted.get() < 0) {
            // Another thread took it, or it went again before it was accepted.
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNABORTED) continue;
            os::raise_os_error(errno);
        }
#if defined(__APPLE__)
        ::fcntl(accepted.get(), F_SETFL, ::fcntl(accepted.get(), F_GETFL) & ~O_NONBLOCK);  // it is the listener's
#endif
        enlarge_buffers(accepted.get());
        Connection connection(accepted.get());
        accepted.release();
        return connection;
    }
}

void Listener::close() noexcept {
    if (state_) state_->close();
}

const std::string& Listener::address() const noexcept { return state_->address; }

Connection Client(const std::string& address) {
    const sockaddr_un name = unix_address(address);
    descriptor socket(unix_socket());
    while (::connect(socket.get(), reinterpret_cast<const sockaddr*>(&name), sizeof name) != 0) {
        if (errno == EISCONN) break;  // connected although interrupted
        if (errno != EINTR) os::raise_os_error(errno);
    }
    enlarge_buffers(socket.get());
    Connection connection(socket.get());
    socket.release();
    return connection;
}

} // namespace connection

// A descriptor travels with a byte that says how many there are, and is answered by 'A'.
namespace reduction {

using connection::Connection;

void send_handle(Connection& conn, int handle, std::optional<int>) {
    if (handle < 0) throw ValueError("invalid handle");
    const std::scoped_lock lock(conn.state_->sending, conn.state_->receiving);
    const Connection::lease open(conn);
    open.check_writable();
    open.check_readable();
    const int fd = conn.state_->fd;

    char count = 1;
    iovec part{&count, 1};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    msghdr message{};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof control;
    cmsghdr* const header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(header), &handle, sizeof handle);
#if defined(__APPLE__)
    constexpr int flags = 0;  // no SIGPIPE: the Connection saw to that
#else
    constexpr int flags = MSG_NOSIGNAL;
#endif
    while (::sendmsg(fd, &message, flags) < 0) {
        if (errno != EINTR) os::raise_os_error(errno);
    }

    std::uint8_t answer = 0;
    connection::read_all(fd, &answer, 1);
    if (answer != 'A') throw RuntimeError("did not receive acknowledgement of fd");
}

int recv_handle(Connection& conn) {
    const std::lock_guard lock(conn.state_->receiving);
    const Connection::lease open(conn);
    open.check_readable();
    open.check_writable();
    const int fd = conn.state_->fd;

    char count = 0;
    iovec part{&count, 1};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    msghdr message{};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof control;
#if defined(__APPLE__)
    constexpr int flags = 0;
#else
    constexpr int flags = MSG_CMSG_CLOEXEC;
#endif
    ssize_t got;
    while ((got = ::recvmsg(fd, &message, flags)) < 0) {
        if (errno != EINTR) os::raise_os_error(errno);
    }
    if (got == 0) throw EOFError();

    // There may be room for more than one, by the padding: any but a single one are closed.
    std::vector<int> received;
    int items = 0;
    for (cmsghdr* header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
        ++items;
        if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) continue;
        const std::size_t size = header->cmsg_len - CMSG_LEN(0);
        for (std::size_t at = 0; at + sizeof(int) <= size; at += sizeof(int)) {
            int one;
            std::memcpy(&one, CMSG_DATA(header) + at, sizeof one);
            received.push_back(one);
        }
    }
    struct closer {
        std::vector<int>& fds;
        ~closer() {
            for (const int one : fds) ::close(one);
        }
    } closing{received};

    {
        const std::lock_guard sending(conn.state_->sending);
        iovec answer{const_cast<char*>("A"), 1};
        while (connection::write_parts(fd, true, &answer, 1) < 0) {
            if (errno != EINTR) os::raise_os_error(errno);
        }
    }
    if (items != 1) throw RuntimeError("received " + std::to_string(items) + " items of ancdata");
    if (received.size() != 1 || count != 1) throw RuntimeError("Invalid data received");
    os::set_cloexec(received[0]);
    const int handle = received[0];
    received.clear();
    return handle;
}

} // namespace reduction

std::pair<connection::Connection, connection::Connection> Pipe(bool duplex) {
    using connection::Connection;
    if (!duplex) {
        const auto [read_end, write_end] = os::make_pipe();
        return {Connection(read_end, true, false), Connection(write_end, false, true)};
    }
    int fds[2];
#if defined(__APPLE__)
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) os::raise_os_error(errno);
#else
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) != 0) os::raise_os_error(errno);
#endif
    connection::enlarge_buffers(fds[0]);
    connection::enlarge_buffers(fds[1]);
    return {Connection(fds[0]), Connection(fds[1])};
}

} // namespace pyish::multiprocessing
