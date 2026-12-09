#pragma once

// Template definitions for asyncio.h.

#include <thread>

namespace pyish::asyncio {

template<typename T>
T run(Coroutine<T> main, bool /*debug*/) {
    if (detail::Loop::running()) {
        throw RuntimeError("asyncio.run() cannot be called from a running event loop");
    }
    detail::Loop loop;
    detail::running_scope scope(&loop);
    Task<T> task = create_task(std::move(main));
    while (!task.done()) loop.run_once();
    // As asyncio.run: cancel the tasks still running and let them finish.
    for (const auto& rest : loop.tasks_snapshot_()) {
        if (!rest->done) rest->cancel("");
    }
    while (loop.live_tasks()) loop.run_once();
    return task.result();
}

namespace detail {

// Cancels a task when a timer fires, and remembers that it did.
struct deadline_guard {
    Loop::Timer timer;
    bool fired = false;
    ~deadline_guard() { timer.cancel(); }
};

} // namespace detail

template<typename T>
Coroutine<T> wait_for(Coroutine<T> coroutine, std::optional<double> timeout) {
    if (!timeout) {
        if constexpr (std::is_void_v<T>) {
            co_await std::move(coroutine);
            co_return;
        } else {
            co_return co_await std::move(coroutine);
        }
    }
    Task<T> inner = create_task(std::move(coroutine));
    detail::deadline_guard guard;
    guard.timer = inner.state()->loop->call_later(*timeout, [s = inner.state(), &guard] {
        guard.fired = true;
        s->cancel("");
    });
    try {
        if constexpr (std::is_void_v<T>) {
            co_await inner;
            co_return;
        } else {
            co_return co_await inner;
        }
    } catch (const CancelledError&) {
        if (guard.fired) throw TimeoutError("");
        throw;
    }
}

namespace detail {

template<typename R>
struct thread_result {
    std::optional<std::conditional_t<std::is_void_v<R>, char, R>> value;
    std::exception_ptr error;
    wait_point point;
};

template<typename R, typename F>
struct thread_awaiter {
    std::shared_ptr<thread_result<R>> shared;
    F fn;

    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h) {
        // Cancelling the await stops waiting; the thread runs on, as in Python.
        shared->point.suspend(h, [s = shared] { s->point.wake(); });
        std::shared_ptr<Loop::Remote> remote = shared->point.loop()->remote();
        std::thread([s = shared, f = std::move(fn), remote]() mutable {
            try {
                if constexpr (std::is_void_v<R>) {
                    f();
                    s->value.emplace('\0');
                } else {
                    s->value.emplace(f());
                }
            } catch (...) {
                s->error = std::current_exception();
            }
            remote->post([s] { s->point.wake(); });
        }).detach();
    }
    R await_resume() {
        shared->point.resumed();
        if (shared->error) std::rethrow_exception(shared->error);
        if constexpr (!std::is_void_v<R>) return std::move(*shared->value);
    }
};

} // namespace detail

template<typename F>
auto to_thread(F fn) -> Coroutine<std::invoke_result_t<F>> {
    using R = std::invoke_result_t<F>;
    auto shared = std::make_shared<detail::thread_result<R>>();
    if constexpr (std::is_void_v<R>) {
        co_await detail::thread_awaiter<R, F>{shared, std::move(fn)};
    } else {
        co_return co_await detail::thread_awaiter<R, F>{shared, std::move(fn)};
    }
}

} // namespace pyish::asyncio
