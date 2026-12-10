# asyncio

Python's `asyncio` on C++20 coroutines: many tasks on one thread, each running until it waits
for something (a timer, the network, another task), with Python's rules for tasks, `gather`,
cancellation and timeouts.

```cpp
#include <pyish/asyncio.h>  // CMake: target_link_libraries(app PRIVATE pyish::asyncio)
```

| Python | pyish |
|---|---|
| `async def f() -> int:` | `asyncio::Coroutine<int> f()` |
| `await x` | `co_await x` |
| `return v` (in an `async def`) | `co_return v` |
| `asyncio.run(main())` | `asyncio::run(main())` |
| `asyncio.create_task(c)` | `asyncio::create_task(c)`, a `Task<T>` |
| `await asyncio.gather(a, b)` | `co_await asyncio::gather(a, b)`, a `std::tuple` |
| `await asyncio.gather(*coros)` | `co_await asyncio::gather(std::move(coros))`, a `std::vector` |
| `await asyncio.sleep(s)`, `wait_for`, `to_thread` | the same names |
| `asyncio.Event`, `Semaphore`, `Lock` | the same names; `co_await sem.acquire()` and `sem.release()` for `async with` |

## Coroutines

A function returning `asyncio::Coroutine<T>` is an `async def`: `co_await` waits and
`co_return` returns. As in Python, calling it runs nothing; its body starts when it is awaited
or scheduled. `asyncio::run` makes an event loop, runs a coroutine to the end and returns its
result.

<!-- example: examples/asyncio_examples.cpp#basics -->
```cpp
asyncio::Coroutine<int> slow_square(int x) {
    co_await asyncio::sleep(0.01);
    co_return x * x;
}

asyncio::Coroutine<int> sum_of_squares() {
    int a = co_await slow_square(3);  // one after the other
    int b = co_await slow_square(4);
    co_return a + b;
}
```

<!-- example: examples/asyncio_examples.cpp#basics-run -->
```cpp
int total = asyncio::run(sum_of_squares());
print(total);
```

<!-- output: examples/asyncio_examples.cpp#basics-run -->
```text
25
```

## Running things at once

`gather` runs several coroutines concurrently and gives their results in order: a tuple for
the variadic form (unpack it with structured bindings), a `std::vector` for a vector of
coroutines. A `void` coroutine's result is `None`. `create_task` starts a coroutine now; awaiting
the `Task` gives its result. If one of `gather`'s coroutines raises, `gather` raises that at once
and leaves the others running, as Python's does.

<!-- example: examples/asyncio_examples.cpp#concurrency -->
```cpp
asyncio::Coroutine<str> fetch(str name, double seconds) {
    co_await asyncio::sleep(seconds);
    co_return name + str(" done");
}

asyncio::Coroutine<void> concurrently() {
    // gather runs its coroutines at the same time and keeps their order.
    auto [a, b] = co_await asyncio::gather(fetch("a", 0.03), fetch("b", 0.01));
    print(a, b);

    // A Task starts now and runs while this coroutine does other things.
    asyncio::Task<str> task = asyncio::create_task(fetch("background", 0.02));
    print("task done yet?", task.done());
    print(co_await task, task.done());

    // The list form gives a std::vector.
    std::vector<asyncio::Coroutine<str>> jobs;
    for (int i = 0; i < 3; ++i) jobs.push_back(fetch(str("job ") + str(std::to_string(i)), 0.01));
    for (const str& result : co_await asyncio::gather(std::move(jobs))) print(result);
}
```

<!-- output: examples/asyncio_examples.cpp#concurrency -->
```text
a done b done
task done yet? False
background done True
job 0 done
job 1 done
job 2 done
```

## Cancellation and timeouts

`task.cancel()` raises `CancelledError` inside the task at the `co_await` where it waits. Like
Python's, `CancelledError` derives from `BaseException`, so `catch (const Exception&)` does not
swallow it. Cancelling a task that awaits another task cancels that one, and cancelling a
`gather` cancels what it gathers. `wait_for(coroutine, seconds)` cancels the coroutine and raises
`TimeoutError` when it takes too long.

<!-- example: examples/asyncio_examples.cpp#cancellation -->
```cpp
asyncio::Coroutine<void> worker() {
    try {
        co_await asyncio::sleep(10);
    } catch (const asyncio::CancelledError&) {
        print("worker: cleaning up");
        throw;  // let the task end cancelled
    }
}

asyncio::Coroutine<void> cancelling() {
    auto task = asyncio::create_task(worker());
    co_await asyncio::sleep(0.01);
    task.cancel();
    try {
        co_await task;
    } catch (const asyncio::CancelledError&) {
        print("cancelled:", task.cancelled());
    }

    try {
        co_await asyncio::wait_for(fetch("slow", 10), 0.05);
    } catch (const TimeoutError&) {
        print("wait_for gave up after 0.05 s");
    }
}
```

<!-- output: examples/asyncio_examples.cpp#cancellation -->
```text
worker: cleaning up
cancelled: True
wait_for gave up after 0.05 s
```

## Waiting for each other

`Event`, `Semaphore` and `Lock` behave as Python's (waiters are woken in order). `to_thread`
runs a blocking function on another thread and resumes when it returns; cancelling the await
stops waiting, but, as in Python, not the thread.

<!-- example: examples/asyncio_examples.cpp#sync -->
```cpp
asyncio::Coroutine<str> wait_for_event(asyncio::Event& event) {
    co_await event.wait();
    co_return str("the event was set");
}

asyncio::Coroutine<void> limited(asyncio::Semaphore& sem, int& running, int& peak) {
    co_await sem.acquire();
    peak = std::max(peak, ++running);
    co_await asyncio::sleep(0.005);
    --running;
    sem.release();
}

asyncio::Coroutine<void> synchronization() {
    asyncio::Semaphore sem(2);  // at most two at a time
    int running = 0, peak = 0;
    std::vector<asyncio::Coroutine<void>> jobs;
    for (int i = 0; i < 6; ++i) jobs.push_back(limited(sem, running, peak));
    co_await asyncio::gather(std::move(jobs));
    print("peak concurrency:", peak);

    asyncio::Event ready;
    auto waiter = asyncio::create_task(wait_for_event(ready));
    co_await asyncio::sleep(0.01);
    ready.set();
    print(co_await waiter);

    // Blocking work goes to a thread, so the loop keeps running.
    int answer = co_await asyncio::to_thread([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return 42;
    });
    print("from a thread:", answer);
}
```

<!-- output: examples/asyncio_examples.cpp#sync -->
```text
peak concurrency: 2
the event was set
from a thread: 42
```

## What C++ adds to watch for

Python keeps everything a coroutine uses alive; C++ does not. Two rules avoid most trouble:

- **Pass coroutines what they keep, not references to temporaries.** A coroutine runs later,
  after the call that made it has returned. Arguments are kept in the coroutine (take `str`, not
  `const str&`, for values made at the call), and references must point to things that outlive
  the coroutine, as `limited(sem, running, peak)` above does.
- **Make coroutines free functions or members, not lambdas that capture.** A lambda's captures
  live in the lambda object, not in the coroutine; when the lambda object goes, a coroutine still
  running reads freed memory. A lambda is safe only while it outlives every coroutine it made.

The compiler does not warn when a `Coroutine` is dropped without being awaited (the body never
runs, as with Python's "coroutine was never awaited" warning); `Coroutine` is `[[nodiscard]]`, so
most such mistakes are caught.

## The event loop

`asyncio::run` makes an event loop for the thread, waiting with kqueue (macOS, BSD) or epoll
(Linux). One loop runs per thread, as in Python; `asyncio::run` inside a running loop raises
`RuntimeError`, and when the main coroutine ends the tasks still running are cancelled and
awaited before `run` returns. Other modules use the loop as their reactor: `httpx::AsyncClient`
drives curl from it.

## Differences from Python

- Present: `run`, `Coroutine`, `Task` (`done`, `cancelled`, `cancel`, `result`, `exception`,
  `add_done_callback`, names), `create_task`, `gather`, `sleep`, `wait_for`, `to_thread`, `Event`,
  `Semaphore`, `Lock`, `CancelledError`, `InvalidStateError`, and `TimeoutError` (the builtin).
- Not yet: streams (`open_connection`, `start_server`), subprocesses, `Queue`, `TaskGroup`,
  `timeout()`, `as_completed`, `wait`, `shield`, `Condition`, `Barrier`, `gather`'s
  `return_exceptions`, and the low-level loop API (`get_running_loop`, `call_soon`, ...).
- `async with` and `async for` have no C++ form: use `acquire()` and `release()`.
