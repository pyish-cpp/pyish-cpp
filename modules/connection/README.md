# multiprocessing.connection

Python's `multiprocessing.connection`: whole messages of bytes between processes, over a pipe or
a socket.

```cpp
#include <pyish/multiprocessing/connection.h>  // CMake: target_link_libraries(app PRIVATE pyish::connection)
```

`Pipe` and `BufferTooShort` are in `pyish::multiprocessing`; `Connection`, `wait`, `Listener` and
`Client` in `pyish::multiprocessing::connection`. The bytes on the wire are Python's, so either end may be a
Python process.

## Messages

`Pipe()` gives two connected ends. What one sends with `send_bytes`, the other receives as one
message with `recv_bytes`.

<!-- example: examples/connection_examples.cpp#messages -->
```cpp
auto [a, b] = multiprocessing::Pipe();
a.send_bytes("page 7");
a.send_bytes(Bytes{1, 2, 3});
print(b.recv_bytes());
print(b.recv_bytes());
print(b.poll());  // nothing more
```

<!-- output: examples/connection_examples.cpp#messages -->
```text
b'page 7'
b'\x01\x02\x03'
False
```

`send_bytes` takes a `Bytes`, a `ByteArray`, a `std::string_view`, or a span of bytes (a
`std::vector<std::uint8_t>`, ...), and an offset and a size. `Pipe(false)` is one-way: the first
end receives, the second sends.

`recv_bytes_into` receives into a buffer that is there already:

<!-- example: examples/connection_examples.cpp#into -->
```cpp
auto [a, b] = multiprocessing::Pipe();
std::vector<std::uint8_t> buffer(8);
a.send_bytes("12345");
print(b.recv_bytes_into(buffer));

a.send_bytes("longer than that");
try {
    b.recv_bytes_into(buffer);
} catch (const multiprocessing::BufferTooShort& e) {
    print(e.message());  // nothing is lost
}
```

<!-- output: examples/connection_examples.cpp#into -->
```text
5
b'longer than that'
```

## A helper process

A parent starts a helper (with [subprocess](../subprocess/README.md)), passing it one end by the
number of its descriptor:

<!-- example: examples/connection_examples.cpp#helper -->
```cpp
// The helper: its end of the connection is the descriptor whose number it is given.
int helper(int fd) {
    multiprocessing::connection::Connection conn(fd);
    try {
        for (;;) {
            Bytes request = conn.recv_bytes();
            conn.send_bytes(Bytes(std::string("done: ")) + request);
        }
    } catch (const EOFError&) {
        return 0;  // the parent closed its end, or died
    }
}
```

The parent asks, gets the answer, then kills the helper, and sees that it is gone:

<!-- example: examples/connection_examples.cpp#parent -->
```cpp
auto [conn, theirs] = multiprocessing::Pipe();
subprocess::Popen process({this_program, "--helper", std::to_string(theirs.fileno())},
    {.pass_fds = {theirs.fileno()}});
theirs.close();  // now only the helper has it, so its death closes the connection

conn.send_bytes("extract page 7");
if (!conn.poll(30.0)) process.kill();  // it hangs: the next line then raises
print(conn.recv_bytes());

process.kill();
try {
    conn.send_bytes("render page 7");
    print(conn.recv_bytes());
} catch (const EOFError&) {     // it died before a reply
    print("the helper is gone");
} catch (const OSError&) {      // or before the request, or within a reply
    print("the helper is gone");
}
print(process.wait());
```

<!-- output: examples/connection_examples.cpp#parent -->
```text
b'done: extract page 7'
the helper is gone
-9
```

What to know about a peer that goes:

- **Close your copy of its end** as soon as `Popen` returns. A connection ends when its last copy
  is closed, so while you hold one there is no end to see. Children that `Popen` starts do not
  inherit copies; those started by other means can.
- **Which exception** depends on when it went:

  | The peer went | `recv_bytes` | `send_bytes` |
  |---|---|---|
  | between messages | `EOFError` | `BrokenPipeError` |
  | within a message | `OSError` ("got end of file during message"), or `EOFError` right after the length | `BrokenPipeError` |
  | with data unread, on Linux | `ConnectionResetError` | `BrokenPipeError` or `ConnectionResetError` |

  All but `EOFError` are `OSError`s, so catching those two is enough.
- **One that hangs** raises nothing: use `poll(timeout)`, then kill it.

## Many connections

`wait(connections, timeout)` gives those with something to receive, or whose peer has gone.

<!-- example: examples/connection_examples.cpp#wait -->
```cpp
auto [a, to_a] = multiprocessing::Pipe();
auto [b, to_b] = multiprocessing::Pipe();
auto [c, to_c] = multiprocessing::Pipe();
to_a.send_bytes("result");
to_c.close();  // as if its process had died

for (auto* conn : multiprocessing::connection::wait({&a, &b, &c}, 1.0)) {
    try {
        print(conn->recv_bytes());
    } catch (const EOFError&) {
        print("gone:", conn == &c);
    }
}
```

<!-- output: examples/connection_examples.cpp#wait -->
```text
b'result'
gone: True
```

## Listening for connections

A `Listener` waits at a Unix socket, which is a file, and `Client` connects to it from any
process of the same user. The other end may be Python's `Client` or `Listener` (without an
`authkey`).

<!-- example: examples/connection_examples.cpp#listener -->
```cpp
multiprocessing::connection::Listener listener;  // or Listener("/tmp/engine/status")
std::thread server([&] {
    try {
        for (;;) {
            auto conn = listener.accept();
            conn.recv_bytes();
            conn.send_bytes("4 helpers, 1 busy");
        }
    } catch (const OSError& e) {
        print(e.what());
    }
});

auto conn = multiprocessing::connection::Client(listener.address());  // in any process
conn.send_bytes("status");
print(conn.recv_bytes());

listener.close();  // ends the wait in accept(), and removes the file
server.join();
```

<!-- output: examples/connection_examples.cpp#listener -->
```text
b'4 helpers, 1 busy'
listener is closed
```

A server that handles one connection at a time, as this one, waits for each client to send: give
`conn.poll` a timeout, or each connection a thread.

The file must not be there yet: one left by a process that was killed makes the next `Listener`
raise `OSError` ("Address already in use"), as in Python, so remove it first if you know that
process is gone. The second argument, `backlog`, is how many clients may wait to be accepted (1,
as in Python). On macOS those beyond it are refused, so a server with many clients wants more.

## Passing a descriptor

`send_handle` and `recv_handle`, of `<pyish/multiprocessing/reduction.h>`
(`pyish::multiprocessing::reduction`), give another process an open file descriptor: a file, a
socket, or [shared memory](../shared_memory/README.md#a-block-without-a-name), which has an
example. The receiver owns the descriptor it gets, and closes it.

The receiver acknowledges the descriptor, as in Python 3.14, and `send_handle` waits for that. So
send one when the peer is about to call `recv_handle`, is sending nothing itself, and no thread
here is waiting to receive on the same connection.

## Threads

A `Connection` may be used from many threads. One can send while another receives, and messages
sent by several do not mix. `close()` does not wake a thread that is waiting in `recv_bytes`: the
descriptor stays open until that call returns. If both ends send large messages and neither
receives, both wait for ever, as in Python.

## Differences from Python

- Present: `Pipe`, `Connection` with all of its methods for bytes, `wait`, `BufferTooShort`,
  `ProcessError`, and `Listener` and `Client` for Unix sockets (`AF_UNIX`) with a path. Not yet:
  `authkey`, TCP (`AF_INET`, which is Python's default), and Linux's abstract addresses.
  There is no `send` or `recv`, which pickle.
- A `Listener`'s file has the mode 0600, so only the same user can connect; Python's has what the
  umask leaves. `close()` ends a wait in `accept()`, which Python's does not, and removes the file
  only if it is still the one this `Listener` made.
- `wait` takes `Connection`s only (Python's also takes sockets and process sentinels), and gives
  them in the order they were given.
- Python's `Connection` has no locks: messages sent from several threads can mix there.
- A `Connection` made from a descriptor makes it close-on-exec, so that this process's children
  do not hold the connection open.
- `poll(None)` is `poll(std::nullopt)`.
- `send_handle` raises `EOFError` if the peer goes without acknowledging; Python, `RuntimeError`.
- A negative length other than -1, which Python never sends, is an `OSError` ("bad message
  length"); Python takes it for an empty message.
- On macOS, `Pipe()`, `accept()` and `Client()` ask for socket buffers of 256 KiB instead of the system's 8 KiB, so large
  messages are faster, and more can be sent before the peer receives.

The Linux code has been compiled for x86-64 and arm64, but not yet run.

## Tests and speed

`tests/check_connection.py` has Python send 882 messages, of 0 bytes to 64 MiB, to pyish and
back, compares what the two raise on 33 streams that are cut short or malformed, and connects
each one's `Client` to the other's `Listener`.

On an Apple M3 Ultra, a message to another process and back (`benchmarks/connection.b.cpp` and
`benchmarks/python_connection.py`, medians):

| | pyish | CPython 3.14 |
|---|---:|---:|
| 16 bytes | 5.2 us | 10.9 us |
| 1 KiB | 5.4 us | 12.7 us |
| 16 KiB | 9.5 us | 40 us |
| 64 KiB | 16 us | 91 us |
| 1 MiB | 110 us | 1500 us |
