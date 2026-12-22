# subprocess

Python's `subprocess`: `Popen`, which starts a program and follows it.

```cpp
#include <pyish/subprocess.h>  // CMake: target_link_libraries(app PRIVATE pyish::subprocess)
```

It is in `pyish::subprocess`. Programs start with `posix_spawn`, so it is safe in a process with
many threads: none of this process's code runs between fork and exec. A `Popen` may itself be
used from many threads at once.

## Starting a program

`Popen(args, options)` starts `args[0]`, looked for in `PATH` unless it has a `/`. The streams
are `PIPE`, `DEVNULL`, a descriptor (a file's `fileno()`), or `STDOUT` for `stderr_`; one not
given is this process's. The names end in `_` because `stdin`, `stdout` and `stderr` are C macros.

<!-- example: examples/subprocess_examples.cpp#pipes -->
```cpp
subprocess::Popen p({"grep", "-c", "x"}, {.stdin_ = subprocess::PIPE, .stdout_ = subprocess::PIPE});
p.stdin_().write(Bytes(std::string("x\ny\nx\n")));
p.stdin_().close();
print(p.stdout_().read());
print(p.wait());
```

<!-- output: examples/subprocess_examples.cpp#pipes -->
```text
b'2\n'
0
```

The options are written in this order (C++ requires it): `stdin_`, `stdout_`, `stderr_`, `env`,
`cwd`, `close_fds`, `pass_fds`.

<!-- example: examples/subprocess_examples.cpp#options -->
```cpp
subprocess::Popen p({"sh", "-c", "echo $GREETING from $(pwd); echo oops >&2"}, {
    .stdout_ = subprocess::PIPE,
    .stderr_ = subprocess::STDOUT,
    .env = {{{"GREETING", "hello"}, {"PATH", "/usr/bin:/bin"}}},
    .cwd = "/",
});
print(p.stdout_().read().decode(), kw::end = "");
p.wait();
```

<!-- output: examples/subprocess_examples.cpp#options -->
```text
hello from /
oops
```

A child inherits its three streams and the descriptors in `pass_fds`, which keep their numbers,
and no others. To give a child one end of a connection, see
[multiprocessing.connection](../connection/README.md#a-helper-process), which has the whole of
a parent and its helper.

## Waiting for it

`poll()` gives the exit status, or nothing while the child runs; `wait(timeout)` waits for it.
A child killed by signal N has the status -N.

<!-- example: examples/subprocess_examples.cpp#waiting -->
```cpp
subprocess::Popen p({"sleep", "30"});
print(p.poll().has_value());  // still running: None in Python
try {
    p.wait(0.05);
} catch (const subprocess::TimeoutExpired& e) {
    print(e.what());
}
p.terminate();
print(p.wait());  // -SIGTERM
```

<!-- output: examples/subprocess_examples.cpp#waiting -->
```text
False
Command '['sleep', '30']' timed out after 0.05 seconds
-15
```

Destroying a `Popen` neither kills nor waits for the child. One that is never waited for stays a
zombie, once it ends, until this process ends.

With both `stdout_` and `stderr_` as pipes, read both (from two threads, say): a child that fills
the one nobody reads waits for ever.

## Errors

A program that cannot be started raises what Python raises, from the constructor:
`FileNotFoundError`, `PermissionError`, `NotADirectoryError` (for `cwd`) or another `OSError`.

<!-- example: examples/subprocess_examples.cpp#errors -->
```cpp
try {
    subprocess::Popen p({"no-such-program"});
} catch (const FileNotFoundError& e) {
    print(e.what());
}
```

<!-- output: examples/subprocess_examples.cpp#errors -->
```text
[Errno 2] No such file or directory: 'no-such-program'
```

Writing to a child that has ended raises `BrokenPipeError`. Python ignores `SIGPIPE` to get that;
here the process's signal settings are left alone, and the signal is kept from these writes only.

## Differences from Python

- Present: `Popen` with the options above, `TimeoutExpired`, `SubprocessError`. Not yet: `run`,
  `call`, `check_output`, `communicate`, `shell`, `text` (pipes carry `Bytes`),
  `start_new_session` and the other options.
- `pid()`, `returncode()`, `args()` and `stdin_()` are functions. A stream that was not `PIPE`
  is `None` in Python; here asking for it raises `AttributeError`.
- `wait(timeout)` sleeps until the child ends, in a kqueue or on a pidfd, where Python may poll
  with a growing delay.
- The child starts with no signals blocked. Python's keeps those the starting thread blocks,
  which few Python programs do, but servers in C++ often do in all threads but one: their
  children would ignore `terminate()`.
- Python keeps a list of children whose `Popen` was destroyed, and reaps them later. There is no
  such list here.
- `pass_fds` makes `close_fds` true, as in Python, but without the warning.

## Requirements

macOS, or Linux 5.3 (for pidfds) with glibc 2.34 (for `posix_spawn_file_actions_addclosefrom_np`).
The Linux code has been compiled for x86-64 and arm64, but not yet run.

## Tests and speed

`tests/check_subprocess.py` starts 26 children with pyish and with CPython, and compares their
exit statuses, output, and exceptions with their messages.

On an Apple M3 Ultra (`benchmarks/subprocess.b.cpp` and `benchmarks/python_subprocess.py`):

| | pyish | CPython 3.14 |
|---|---:|---:|
| Start `/usr/bin/true` and wait | 0.81 ms | 1.73 ms |
| The same, with 1 GiB in use | 0.78 ms | 1.71 ms |
