#pragma once

// Python's multiprocessing.reduction: an open file descriptor sent to another process, which
// gets its own descriptor of the same open file (or socket, or shared memory).
//
//     multiprocessing::reduction::send_handle(conn, shm.fileno());        // in one process
//     int fd = multiprocessing::reduction::recv_handle(conn);             // in the other
//
// The connection must be two-way, as Pipe() gives: the receiver acknowledges the descriptor,
// and send_handle waits for that. So the receiver must be sending nothing else meanwhile, and
// no other thread here may be waiting to receive on the same connection (send_handle would
// wait for it). The bytes are those of Python 3.14.

#include <pyish/multiprocessing/connection.h>

#include <optional>

namespace pyish::multiprocessing::reduction {

// Sends a copy of handle, which stays open here (it may be closed once this returns).
// destination_pid is not used, as in Python on Unix. EOFError or an OSError if the peer has gone.
void send_handle(connection::Connection& conn, int handle, std::optional<int> destination_pid = std::nullopt);

// The descriptor the peer sends, waiting for it. It is the caller's to close, and close-on-exec.
// RuntimeError if the peer sends something else.
[[nodiscard]] int recv_handle(connection::Connection& conn);

} // namespace pyish::multiprocessing::reduction
