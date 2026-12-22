# multiprocessing.shared_memory

Python's `multiprocessing.shared_memory`: a block of memory that several processes have mapped.

```cpp
#include <pyish/multiprocessing/shared_memory.h>  // CMake: target_link_libraries(app PRIVATE pyish::shared_memory)
```

`SharedMemory` is in `pyish::multiprocessing::shared_memory`. A block can be shared with Python
processes too.

## Blocks

`SharedMemory({.create = true, .size = n})` makes a block of zeros, and
`SharedMemory({.name = name})` opens the one of that name. `buf()` is its memory, as a
`std::span<std::uint8_t>`.

<!-- example: examples/shared_memory_examples.cpp#names -->
```cpp
SharedMemory a({.create = true, .size = 1000});
SharedMemory b({.name = a.name()});  // here, or in another process
a.buf()[999] = 7;
print(int(b.buf()[999]));

a.unlink();
try {
    SharedMemory c({.name = a.name()});
} catch (const FileNotFoundError&) {
    print("no such name");
}
print(int(b.buf()[999]));  // those that have it open keep it
```

<!-- output: examples/shared_memory_examples.cpp#names -->
```text
7
no such name
7
```

`close()`, which the destructor calls, ends one object's use of the block. `unlink()` removes its
name. The memory is freed when the block has no name and no process has it open.

**`size()` can be more than was asked for**: macOS rounds it up to whole pages (16 KiB on Apple
silicon), and a process that opens a block, by name or with `from_fd`, can only learn the rounded
size. So tell the other process how many bytes are used, as the next example does.

## A block without a name

A name that is never unlinked, because the process that would do it was killed, keeps its memory
until the machine restarts. To rule that out, unlink the block as soon as it is made, and send
its descriptor, with `send_handle` of [multiprocessing.connection](../connection/README.md): the
memory then goes when the last process that has it does, however they end.

The helper, which keeps one block for all of its work:

<!-- example: examples/shared_memory_examples.cpp#helper -->
```cpp
int helper(int fd) {
    multiprocessing::connection::Connection conn(fd);
    SharedMemory shm = SharedMemory::from_fd(multiprocessing::reduction::recv_handle(conn));
    try {
        for (;;) {
            Bytes request = conn.recv_bytes();
            std::string result = "text of " + std::string(request.data().begin(), request.data().end());
            std::copy(result.begin(), result.end(), shm.buf().begin());
            conn.send_bytes(std::to_string(result.size()));  // how much of the block is used
        }
    } catch (const EOFError&) {
        return 0;
    }
}
```

The parent:

<!-- example: examples/shared_memory_examples.cpp#parent -->
```cpp
auto [conn, theirs] = multiprocessing::Pipe();
subprocess::Popen process({this_program, "--helper", std::to_string(theirs.fileno())},
    {.pass_fds = {theirs.fileno()}});
theirs.close();

SharedMemory shm({.create = true, .size = 1 << 20});
shm.unlink();  // from here on, the memory goes when the last of the two processes does
multiprocessing::reduction::send_handle(conn, shm.fileno());

for (const char* page : {"page 7", "page 12"}) {
    conn.send_bytes(page);
    Bytes answer = conn.recv_bytes();
    std::size_t used = std::stoul(std::string(answer.data().begin(), answer.data().end()));
    auto result = shm.buf().first(used);
    print(std::string(result.begin(), result.end()));
}
conn.close();
print(process.wait());
```

<!-- output: examples/shared_memory_examples.cpp#parent -->
```text
text of page 7
text of page 12
0
```

**`from_fd(fd)` takes ownership of the descriptor**: the `SharedMemory` closes it, on `close()` or
when destroyed (and at once, if `from_fd` raises), so do not close it as well. `fileno()` lends
the descriptor: it stays the object's, and `send_handle` sends a copy. A block opened with
`from_fd` has an empty `name()`, and its `unlink()` does nothing.

Between the `create` and the `unlink()` there is a moment when a kill would leave the name.

Nothing orders the two processes' reads and writes of the memory but their messages: write, then
send; receive, then read.

## Errors

`FileNotFoundError` for a name that is not there, `FileExistsError` for creating one that is,
`ValueError` for a size or a name that cannot be, and `OSError` when there is not enough memory.

## Differences from Python

- **No resource tracker.** Python starts a process that unlinks blocks nobody unlinked, and that
  can also remove one still in use, because a process that only opened it has ended (hence
  `track=False`, since 3.13). Here every block is as with `track=False`: only `unlink()` removes a
  name.
- **On Linux, a new block's memory is reserved at once** (`posix_fallocate`), so a full
  `/dev/shm`, which Docker makes 64 MB, is an `OSError`. In Python creating it succeeds, and using
  it ends the process with a `SIGBUS`. The cost is that all of the block is in use from the start.
  macOS has no such reservation.
- `from_fd` and `fileno()` are additions.
- `buf()` is a span, which must not be used after `close()`; Python refuses to close a block while
  a `memoryview` of it is in use. After `close()`, `buf()` is empty (`None` in Python).
- There is no `ShareableList`.

Each `SharedMemory` keeps a descriptor open, as Python's does: for hundreds of them, see the
process's limit (`ulimit -n`; 256 by default on macOS).

The Linux code has been compiled for x86-64 and arm64, but not yet run.

## Tests and speed

`tests/check_shared_memory.py` has Python and pyish open each other's blocks, of 1 byte to
32 MiB, by name and by descriptor, change them, and make the same mistakes (82 checks).

On an Apple M3 Ultra (`benchmarks/shared_memory.b.cpp` and
`benchmarks/python_shared_memory.py`, medians):

| | pyish | CPython 3.14 |
|---|---:|---:|
| Create, fill and free 4 KiB | 3.2 us | 6.7 us |
| Create, fill and free 1 MiB | 56 us | 61 us |
| Fill 1 MiB of a block that is kept | 12 us | 12 us |
| Create, fill and free 32 MiB | 1.9 ms | 1.9 ms |
| Fill 32 MiB of a block that is kept | 0.51 ms | 0.51 ms |

Most of the time is the system's, giving out pages of zeros: keep blocks and use them again.
