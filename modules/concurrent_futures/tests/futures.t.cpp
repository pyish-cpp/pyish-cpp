// pyish's Future: types, threads, and callbacks; check_futures.py compares the states.
#include <pyish/concurrent/futures.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace pyish {
namespace {

using concurrent::futures::CancelledError;
using concurrent::futures::Future;
using concurrent::futures::InvalidStateError;

double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

TEST(FutureTest, WaitsForAnotherThread) {
    Future<std::string> f;
    std::thread worker([f]() mutable {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        f.set_result("page 7");
    });
    EXPECT_THROW(f.result(0.001), TimeoutError);
    EXPECT_THROW((void)f.exception(-1), TimeoutError);
    EXPECT_EQ(f.result(), "page 7");
    EXPECT_EQ(&f.result(), &f.result());  // no copies
    EXPECT_EQ(f.exception(), nullptr);
    worker.join();
}

TEST(FutureTest, HoldsWhatItIsGiven) {
    Future<void> nothing;
    nothing.set_result();
    nothing.result();
    Future<std::unique_ptr<int>> owner;  // of a type that cannot be copied
    owner.set_result(std::make_unique<int>(5));
    EXPECT_EQ(*owner.result(), 5);
    Future<List> list;
    list.set_result(List{Int(1)});
    EXPECT_EQ(list.result().size(), 1u);
    const auto made = [] {
        Future<std::string> f;
        f.set_result("of a temporary");
        return f;
    };
    const std::string& kept = made().result();
    EXPECT_EQ(kept, "of a temporary");
    Future<int> a, b;
    Future<int> moved = std::move(a);
    EXPECT_TRUE(moved == a);
    EXPECT_FALSE(a == b);
}

TEST(FutureTest, RaisesWhatItIsGiven) {
    Future<int> f;
    f.set_exception(FileNotFoundError("no page"));
    for (int i = 0; i < 2; ++i) {
        try {
            f.result();
            ADD_FAILURE();
        } catch (const FileNotFoundError& e) {
            EXPECT_STREQ(e.what(), "no page");
        }
    }
    EXPECT_THROW(std::rethrow_exception(f.exception()), OSError);
    Future<int> g;
    try {
        throw 5;
    } catch (...) {
        g.set_exception(std::current_exception());
    }
    EXPECT_THROW(g.result(), int);
    EXPECT_THROW(Future<int>().set_exception(std::exception_ptr()), ValueError);
}

TEST(FutureTest, CallbacksThatRaiseAreReported) {
    Future<int> f;
    std::string called;
    f.add_done_callback([&](Future<int>) { called += "a"; });
    f.add_done_callback([](Future<int>) { throw ValueError("oops"); });
    f.add_done_callback([&](const Future<int>& done) { called += std::to_string(done.result()); });
    ::testing::internal::CaptureStderr();
    f.set_result(1);
    const std::string printed = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(printed.find("exception calling callback for <Future at 0x"), std::string::npos) << printed;
    EXPECT_NE(printed.find("state=finished>: oops"), std::string::npos) << printed;
    EXPECT_EQ(called, "a1");
}

TEST(FutureTest, CallbacksAreLetGo) {
    auto held = std::make_shared<int>(1);
    Future<int> f;
    f.add_done_callback([held, f](Future<int>) {});  // a cycle, until f is done
    EXPECT_EQ(held.use_count(), 2);
    f.set_result(1);
    EXPECT_EQ(held.use_count(), 1);
}

TEST(FutureTest, ACallbackMayUseTheFuture) {
    Future<int> f;
    int inner = 0;
    f.add_done_callback([&](Future<int> done) {
        EXPECT_THROW(done.set_result(2), InvalidStateError);
        EXPECT_FALSE(done.cancel());
        done.add_done_callback([&](Future<int>) { ++inner; });
    });
    f.set_result(1);
    EXPECT_EQ(inner, 1);
}

TEST(FutureTest, CancellingWakesThoseWhoWait) {
    Future<int> f;
    std::atomic<int> cancelled = 0;
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&, i] {
            try {
                f.result(i % 2 ? std::optional<double>(30) : std::nullopt);
            } catch (const CancelledError&) {
                ++cancelled;
            }
        });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const double start = now();
    EXPECT_TRUE(f.cancel());
    for (auto& t : threads) t.join();
    EXPECT_EQ(cancelled, 4);
    EXPECT_LT(now() - start, 5);
}

TEST(FutureTest, OneOfManyThreadsFinishesIt) {
    for (int round = 0; round < 300; ++round) {
        Future<int> f;
        std::atomic<int> won = 0, callbacks = 0, seen = 0;
        std::vector<std::thread> threads;
        for (int i = 0; i < 6; ++i) {
            threads.emplace_back([&, i] {
                f.add_done_callback([&](Future<int>) { ++callbacks; });
                if (i < 3) {
                    try {
                        f.set_result(i);
                        ++won;
                    } catch (const InvalidStateError&) {
                    }
                } else if (i == 3) {
                    if (f.cancel()) ++won;
                }
                try {
                    f.result();
                    ++seen;
                } catch (const CancelledError&) {
                    ++seen;
                }
            });
        }
        for (auto& t : threads) t.join();
        EXPECT_EQ(won, 1);
        EXPECT_EQ(callbacks, 6);
        EXPECT_EQ(seen, 6);
    }
}

} // namespace
} // namespace pyish
