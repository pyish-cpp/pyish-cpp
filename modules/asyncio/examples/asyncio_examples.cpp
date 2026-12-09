// The examples in modules/asyncio/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/asyncio.h>

#include <chrono>
#include <thread>

using namespace pyish;

namespace {

// [example: basics]
asyncio::Coroutine<int> slow_square(int x) {
    co_await asyncio::sleep(0.01);
    co_return x * x;
}

asyncio::Coroutine<int> sum_of_squares() {
    int a = co_await slow_square(3);  // one after the other
    int b = co_await slow_square(4);
    co_return a + b;
}
// [end]

void basics() {
    // [example: basics-run]
    int total = asyncio::run(sum_of_squares());
    print(total);
    // [end]
}

// [example: concurrency]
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
// [end]

// [example: cancellation]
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
// [end]

// [example: sync]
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
// [end]

void concurrency() { asyncio::run(concurrently()); }
void cancellation() { asyncio::run(cancelling()); }
void sync() { asyncio::run(synchronization()); }

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("basics-run", basics);
    section("concurrency", concurrency);
    section("cancellation", cancellation);
    section("sync", sync);
    return 0;
}
