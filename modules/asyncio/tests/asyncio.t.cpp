// pyish's asyncio: each test states what Python's asyncio does in the same case.
#include <pyish/asyncio.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace pyish {
namespace {

using asyncio::Coroutine;

double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

Coroutine<int> answer(double delay, int value) {
    co_await asyncio::sleep(delay);
    co_return value;
}

Coroutine<void> fail(double delay, std::string message) {
    co_await asyncio::sleep(delay);
    throw ValueError(message);
}

TEST(AsyncioTest, RunReturnsTheResult) {
    EXPECT_EQ(asyncio::run(answer(0, 42)), 42);
    EXPECT_THROW(asyncio::run(fail(0, "boom")), ValueError);
}

TEST(AsyncioTest, AwaitingCoroutinesRunsThemInTurn) {
    auto main_ = []() -> Coroutine<int> {
        int a = co_await answer(0.01, 1);
        int b = co_await answer(0.01, 2);
        co_return a * 10 + b;
    };
    EXPECT_EQ(asyncio::run(main_()), 12);
}

TEST(AsyncioTest, TasksRunConcurrently) {
    auto main_ = []() -> Coroutine<double> {
        const double start = now();
        auto a = asyncio::create_task(answer(0.05, 1));
        auto b = asyncio::create_task(answer(0.05, 2));
        int x = co_await a;
        int y = co_await b;
        EXPECT_EQ(x + y, 3);
        co_return now() - start;
    };
    const double elapsed = asyncio::run(main_());
    EXPECT_GE(elapsed, 0.05);
    EXPECT_LT(elapsed, 0.09);  // not 0.1: the sleeps overlapped
}

TEST(AsyncioTest, GatherGivesResultsInOrder) {
    auto main_ = []() -> Coroutine<int> {
        auto [a, b, c] = co_await asyncio::gather(answer(0.03, 1), answer(0.01, 2), answer(0.02, 3));
        std::vector<Coroutine<int>> many;
        for (int i = 0; i < 100; ++i) many.push_back(answer(0.001 * (i % 7), i));
        std::vector<int> results = co_await asyncio::gather(std::move(many));
        int sum = 0;
        for (int i = 0; i < 100; ++i) {
            EXPECT_EQ(results[i], i);
            sum += results[i];
        }
        co_return a * 100 + b * 10 + c + sum;
    };
    EXPECT_EQ(asyncio::run(main_()), 123 + 4950);
}

TEST(AsyncioTest, GatherRaisesTheFirstExceptionAndLeavesTheRestRunning) {
    // Python: gather without return_exceptions raises the first exception at once; the
    // other awaitables are not cancelled.
    auto main_ = []() -> Coroutine<std::string> {
        auto slow = asyncio::create_task(answer(0.05, 7));
        std::string caught;
        try {
            co_await asyncio::gather(fail(0.01, "first"), fail(0.03, "second"), slow);
        } catch (const ValueError& e) {
            caught = e.what();
        }
        EXPECT_FALSE(slow.done());
        EXPECT_EQ(co_await slow, 7);
        co_return caught;
    };
    EXPECT_EQ(asyncio::run(main_()), "first");
}

TEST(AsyncioTest, CancelRaisesCancelledErrorAtTheAwait) {
    auto main_ = []() -> Coroutine<void> {
        std::vector<std::string> log;
        auto worker = [&log]() -> Coroutine<int> {
            try {
                co_await asyncio::sleep(10);
            } catch (const asyncio::CancelledError& e) {
                log.push_back(std::string("cancelled: ") + e.what());
                throw;
            }
            co_return 1;
        };
        auto task = asyncio::create_task(worker());
        co_await asyncio::sleep(0.01);
        EXPECT_TRUE(task.cancel("stop"));
        EXPECT_FALSE(task.done());  // delivered at its await, on the next iteration
        try {
            co_await task;
            ADD_FAILURE() << "expected CancelledError";
        } catch (const asyncio::CancelledError& e) {
            EXPECT_EQ(std::string(e.what()), "stop");
        }
        EXPECT_TRUE(task.cancelled());
        EXPECT_FALSE(task.cancel());  // done
        EXPECT_THROW(task.result(), asyncio::CancelledError);
        EXPECT_EQ(log, std::vector<std::string>{"cancelled: stop"});
    };
    asyncio::run(main_());
}

TEST(AsyncioTest, CancelBeforeStartSkipsTheBody) {
    auto main_ = []() -> Coroutine<void> {
        bool ran = false;
        auto body = [&ran]() -> Coroutine<void> {
            ran = true;
            co_return;
        };
        auto task = asyncio::create_task(body());
        task.cancel();
        co_await asyncio::sleep(0);
        co_await asyncio::sleep(0);
        EXPECT_TRUE(task.cancelled());
        EXPECT_FALSE(ran);
    };
    asyncio::run(main_());
}

TEST(AsyncioTest, ACaughtCancellationLetsTheTaskFinish) {
    // Python: a coroutine that catches CancelledError and returns ends normally.
    auto main_ = []() -> Coroutine<int> {
        auto stubborn = []() -> Coroutine<int> {
            try {
                co_await asyncio::sleep(10);
            } catch (const asyncio::CancelledError&) {
                co_return -1;
            }
            co_return 1;
        };
        auto task = asyncio::create_task(stubborn());
        co_await asyncio::sleep(0);
        task.cancel();
        int r = co_await task;
        EXPECT_FALSE(task.cancelled());
        co_return r;
    };
    EXPECT_EQ(asyncio::run(main_()), -1);
}

TEST(AsyncioTest, CancellingAnAwaiterCancelsWhatItAwaits) {
    auto main_ = []() -> Coroutine<void> {
        auto inner = asyncio::create_task(answer(10, 1));
        auto outer_body = [inner]() mutable -> Coroutine<int> { co_return co_await inner; };
        auto outer = asyncio::create_task(outer_body());
        co_await asyncio::sleep(0.01);
        outer.cancel();
        try {
            co_await outer;
        } catch (const asyncio::CancelledError&) {
        }
        EXPECT_TRUE(outer.cancelled());
        EXPECT_TRUE(inner.cancelled());
    };
    asyncio::run(main_());
}

TEST(AsyncioTest, WaitForTimesOut) {
    auto main_ = []() -> Coroutine<void> {
        EXPECT_EQ(co_await asyncio::wait_for(answer(0.01, 5), 1.0), 5);
        const double start = now();
        try {
            co_await asyncio::wait_for(answer(10, 5), 0.02);
            ADD_FAILURE() << "expected TimeoutError";
        } catch (const TimeoutError&) {
        }
        EXPECT_LT(now() - start, 1.0);
        EXPECT_EQ(co_await asyncio::wait_for(answer(0, 6), std::nullopt), 6);
    };
    asyncio::run(main_());
}

TEST(AsyncioTest, EventWakesEveryWaiter) {
    auto main_ = []() -> Coroutine<int> {
        asyncio::Event event;
        int woken = 0;
        auto waiter = [&]() -> Coroutine<void> {
            co_await event.wait();
            ++woken;
        };
        auto a = asyncio::create_task(waiter());
        auto b = asyncio::create_task(waiter());
        co_await asyncio::sleep(0.01);
        EXPECT_EQ(woken, 0);
        event.set();
        co_await a;
        co_await b;
        EXPECT_TRUE(event.is_set());
        co_return woken;
    };
    EXPECT_EQ(asyncio::run(main_()), 2);
}

TEST(AsyncioTest, SemaphoreLimitsConcurrency) {
    auto main_ = []() -> Coroutine<int> {
        asyncio::Semaphore sem(3);
        int active = 0, peak = 0;
        auto job = [&](int i) -> Coroutine<int> {
            co_await sem.acquire();
            ++active;
            peak = std::max(peak, active);
            co_await asyncio::sleep(0.005);
            --active;
            sem.release();
            co_return i;
        };
        std::vector<Coroutine<int>> jobs;
        for (int i = 0; i < 20; ++i) jobs.push_back(job(i));
        auto results = co_await asyncio::gather(std::move(jobs));
        EXPECT_EQ(results.size(), 20u);
        co_return peak;
    };
    EXPECT_EQ(asyncio::run(main_()), 3);
}

TEST(AsyncioTest, LockReleaseWhenUnlockedRaises) {
    auto main_ = []() -> Coroutine<void> {
        asyncio::Lock lock;
        EXPECT_THROW(lock.release(), RuntimeError);
        co_await lock.acquire();
        EXPECT_TRUE(lock.locked());
        lock.release();
        EXPECT_FALSE(lock.locked());
    };
    asyncio::run(main_());
}

TEST(AsyncioTest, ToThreadRunsElsewhere) {
    auto main_ = []() -> Coroutine<bool> {
        const auto loop_thread = std::this_thread::get_id();
        auto other = co_await asyncio::to_thread([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            return std::this_thread::get_id();
        });
        bool raised = false;
        try {
            co_await asyncio::to_thread([]() -> int { throw KeyError("k"); });
        } catch (const KeyError&) {
            raised = true;
        }
        co_return other != loop_thread && raised;
    };
    EXPECT_TRUE(asyncio::run(main_()));
}

// A free function, not a lambda: the task outlives main_, and with it any lambda made there.
Coroutine<void> forever(std::atomic<bool>* cleaned) {
    try {
        co_await asyncio::sleep(100);
    } catch (const asyncio::CancelledError&) {
        *cleaned = true;
        throw;
    }
}

TEST(AsyncioTest, RunCancelsTasksLeftRunning) {
    std::atomic<bool> cleaned{false};
    auto main_ = [&]() -> Coroutine<void> {
        asyncio::create_task(forever(&cleaned));
        co_await asyncio::sleep(0.01);
    };
    asyncio::run(main_());
    EXPECT_TRUE(cleaned);
}

TEST(AsyncioTest, NoNestedRunAndNoLoopOutsideRun) {
    auto nested = []() -> Coroutine<void> {
        EXPECT_THROW(asyncio::run(answer(0, 1)), RuntimeError);
        co_return;
    };
    asyncio::run(nested());
    EXPECT_THROW(asyncio::create_task(answer(0, 1)), RuntimeError);
}

TEST(AsyncioTest, ManyTasksAndTimers) {
    auto main_ = []() -> Coroutine<long> {
        std::vector<Coroutine<int>> jobs;
        for (int i = 0; i < 10000; ++i) jobs.push_back(answer((i % 10) * 0.001, 1));
        auto results = co_await asyncio::gather(std::move(jobs));
        long sum = 0;
        for (int r : results) sum += r;
        co_return sum;
    };
    EXPECT_EQ(asyncio::run(main_()), 10000);
}

} // namespace
} // namespace pyish
