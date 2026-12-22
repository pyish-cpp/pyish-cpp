#pragma once

// Python's multiprocessing.connection: whole messages of bytes over a pipe or a socket.
//
//     auto [ours, theirs] = multiprocessing::Pipe();
//     ours.send_bytes("page 7");
//     Bytes request = theirs.recv_bytes();
//
// The other end is usually in another process: start it with subprocess::Popen, passing
// theirs.fileno() in pass_fds, and close theirs here. The child makes its end of the inherited
// descriptor: multiprocessing::connection::Connection conn(fd).
//
// The bytes on the wire are Python's, so either end may be a Python process.
//
// When the peer has gone, recv_bytes raises EOFError, or an OSError if it went within a message
// (on Linux, ConnectionResetError if it left data unread), and send_bytes BrokenPipeError. No
// SIGPIPE is raised.
//
// A Connection may be used from many threads: one sends while another receives, and messages
// sent (or received) by several do not mix. Moving or destroying it is not such a use.

#include <pyish/builtins/builtins.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pyish::multiprocessing {

class ProcessError : public Exception {
public:
    explicit ProcessError(const std::string& msg = "");
};

// recv_bytes_into's buffer is smaller than the message, which has been received: message() is
// all of it (Python's e.args[0]).
class BufferTooShort : public ProcessError {
public:
    explicit BufferTooShort(Bytes message);
    [[nodiscard]] const Bytes& message() const noexcept { return *message_; }

private:
    std::shared_ptr<const Bytes> message_;  // shared: copying an exception must not throw
};

namespace connection {
class Connection;
}
namespace reduction {  // <pyish/multiprocessing/reduction.h>
void send_handle(connection::Connection& conn, int handle, std::optional<int> destination_pid);
int recv_handle(connection::Connection& conn);
}

namespace connection {

class Connection {
public:
    // Takes over an open descriptor, and closes it in the end. It is made close-on-exec, so
    // that this process's own children do not keep the connection open.
    explicit Connection(int handle, bool readable = true, bool writable = true);
    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&& other) noexcept;
    ~Connection();

    // Sends size bytes of buf from offset (all from offset, if size is not given) as one message.
    void send_bytes(std::span<const std::byte> buf, std::int64_t offset = 0,
        std::optional<std::int64_t> size = std::nullopt);
    void send_bytes(std::span<const std::uint8_t> buf, std::int64_t offset = 0,
        std::optional<std::int64_t> size = std::nullopt) {
        send_bytes(std::as_bytes(buf), offset, size);
    }
    void send_bytes(std::string_view buf, std::int64_t offset = 0,
        std::optional<std::int64_t> size = std::nullopt) {
        send_bytes(std::as_bytes(std::span(buf)), offset, size);
    }
    void send_bytes(const Bytes& buf, std::int64_t offset = 0, std::optional<std::int64_t> size = std::nullopt) {
        send_bytes(std::span<const std::uint8_t>(buf.data()), offset, size);
    }
    void send_bytes(const ByteArray& buf, std::int64_t offset = 0, std::optional<std::int64_t> size = std::nullopt) {
        send_bytes(std::span<const std::uint8_t>(buf.data()), offset, size);
    }

    // The next message, waiting for it. A message longer than maxlength is an OSError, after
    // which the connection can no longer be read.
    Bytes recv_bytes(std::optional<std::int64_t> maxlength = std::nullopt);

    // Receives the next message into buf from offset, and returns its size; BufferTooShort if
    // it does not fit.
    std::size_t recv_bytes_into(std::span<std::byte> buf, std::int64_t offset = 0);
    std::size_t recv_bytes_into(std::span<std::uint8_t> buf, std::int64_t offset = 0) {
        return recv_bytes_into(std::as_writable_bytes(buf), offset);
    }

    // Whether there is something to receive (the end of the connection too: then recv_bytes
    // raises EOFError at once), waiting up to timeout seconds; poll(std::nullopt) waits as
    // long as it takes, as Python's poll(None).
    bool poll(std::optional<double> timeout = 0.0);

    [[nodiscard]] int fileno() const;
    // Does not wake a thread that is waiting in this connection: the descriptor stays open
    // until that call returns.
    void close();
    [[nodiscard]] bool closed() const noexcept;
    [[nodiscard]] bool readable() const noexcept;
    [[nodiscard]] bool writable() const noexcept;

    Connection& __enter__() noexcept { return *this; }
    void __exit__() { close(); }

private:
    struct state;
    class lease;
    friend std::vector<Connection*> wait(const std::vector<Connection*>&, std::optional<double>);
    friend void reduction::send_handle(Connection&, int, std::optional<int>);
    friend int reduction::recv_handle(Connection&);
    std::unique_ptr<state> state_;
};

// The connections with something to receive (or whose peer has gone), in the order given, once
// there are any; none if timeout seconds pass first. Without a timeout, waits as long as it
// takes.
std::vector<Connection*> wait(const std::vector<Connection*>& object_list,
    std::optional<double> timeout = std::nullopt);

// Waits for connections at a Unix socket (AF_UNIX), a file named by its path:
//
//     Listener listener("/tmp/engine/status");
//     Connection conn = listener.accept();
//
// Only this user's processes can connect (the file's mode is 0600; os.chmod after to let
// others). Any thread may call accept() and close().
class Listener {
public:
    // Makes the file, which must not exist (else OSError, "Address already in use": one left by
    // a process that was killed has to be removed first). Without an address, it is in a new
    // temporary directory. backlog is how many may be waiting to be accepted.
    explicit Listener(std::optional<std::string> address = std::nullopt, int backlog = 1);
    Listener(Listener&& other) noexcept;
    Listener& operator=(Listener&& other) noexcept;
    ~Listener();  // closes it

    // The next connection, waiting for it. OSError ("listener is closed") once it is closed,
    // also for a thread that is waiting here when it is.
    Connection accept();
    // Stops listening, and removes the file.
    void close() noexcept;
    [[nodiscard]] const std::string& address() const noexcept;

    Listener& __enter__() noexcept { return *this; }
    void __exit__() noexcept { close(); }

private:
    struct state;
    std::shared_ptr<state> state_;
};

// Connects to a Listener, here or in another process (a Python one too, without an authkey).
// FileNotFoundError if there is no such file, ConnectionRefusedError if nobody listens there.
Connection Client(const std::string& address);

} // namespace connection

// Two connected ends, each sending and receiving; with duplex false, the first only receives
// and the second only sends.
std::pair<connection::Connection, connection::Connection> Pipe(bool duplex = true);

} // namespace pyish::multiprocessing
