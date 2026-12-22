# concurrent.futures

Python's `concurrent.futures.Future`: a result that one thread sets and others wait for.

```cpp
#include <pyish/concurrent/futures.h>  // CMake: target_link_libraries(app PRIVATE pyish::concurrent_futures)
```

It is in `pyish::concurrent::futures`. It needs no event loop. There are no executors: what does
the work, and sets the results, is up to you.

## Results

A `Future<T>` is a handle, as a Python variable is: copies are the same future, and all of its
functions may be called from any thread. `T` may be `void`.

<!-- example: examples/concurrent_futures_examples.cpp#waiting -->
```cpp
Future<str> page;
std::thread worker([page]() mutable {  // the same future, not a copy of it
    page.set_result("text of page 7");
});
print(page.result());     // waits for it
print(page.result(0.5));  // or for half a second at most: TimeoutError
worker.join();
```

<!-- output: examples/concurrent_futures_examples.cpp#waiting -->
```text
text of page 7
text of page 7
```

`result()` gives a reference to the one result, good for as long as there is a copy of the
future. A future that nobody ever finishes is waited for for ever, as in Python: see that every
path of the work sets a result or an exception.

## Exceptions

`set_exception` takes an exception, or a `std::exception_ptr` (`std::current_exception()`), which
`result()` then raises. `exception()` gives it as a `std::exception_ptr`, null if there is none.

<!-- example: examples/concurrent_futures_examples.cpp#exceptions -->
```cpp
Future<int> f;
f.set_exception(ValueError("no such page"));
try {
    f.result();
} catch (const ValueError& e) {
    print(e.what());
}
print(f.exception() != nullptr);
```

<!-- output: examples/concurrent_futures_examples.cpp#exceptions -->
```text
no such page
True
```

`set_result` and `set_exception` raise `InvalidStateError` for a future that is done.

## Callbacks

They run in the thread that finishes the future, in the order they were added, or at once if it
is done.

<!-- example: examples/concurrent_futures_examples.cpp#callbacks -->
```cpp
Future<int> f;
f.add_done_callback([](Future<int> done) { print("got", done.result()); });
f.set_result(42);
f.add_done_callback([](Future<int>) { print("done already"); });
```

<!-- output: examples/concurrent_futures_examples.cpp#callbacks -->
```text
got 42
done already
```

What a callback raises is printed to `sys.stderr`, and goes no further.

## Cancelling

`cancel()` works until the work has begun, which the worker says with
`set_running_or_notify_cancel()`.

<!-- example: examples/concurrent_futures_examples.cpp#cancelling -->
```cpp
Future<int> f;
print(f.cancel());  // not begun, so it can be
if (!f.set_running_or_notify_cancel()) print("nothing to do");  // the worker's first step
try {
    f.result();
} catch (const concurrent::futures::CancelledError&) {
    print("cancelled");
}
```

<!-- output: examples/concurrent_futures_examples.cpp#cancelling -->
```text
True
nothing to do
cancelled
```

## Differences from Python

- Present: `Future`, `CancelledError`, `InvalidStateError`, `TimeoutError` (the builtin). Not yet:
  `ThreadPoolExecutor`, `ProcessPoolExecutor`, `wait`, `as_completed`, and
  `asyncio.wrap_future`.
- A callback's exception is printed in one line, where Python logs it with its traceback. What is
  not an `Exception`, such as `KeyboardInterrupt`, is printed too; in Python it reaches the thread
  that finished the future.
- The repr does not show the type of the result: `<Future at 0x... state=finished>`.

The module has been compiled for Linux (x86-64 and arm64), but not yet run there.

## Tests

`tests/check_futures.py` makes 21,110 sequences of calls, every one of up to three calls and
random longer ones, on pyish's `Future` and CPython's, and compares what each call returns or
raises and which callbacks it runs.
