#pragma once

// Python's asyncio, on C++20 coroutines: an async def is a function returning
// asyncio::Coroutine<T>, await is co_await, and asyncio::run drives the event loop.
//
//     asyncio::Coroutine<int> answer() {
//         co_await asyncio::sleep(0.1);
//         co_return 42;
//     }
//
//     asyncio::Coroutine<int> main_() {
//         auto [a, b] = co_await asyncio::gather(answer(), answer());
//         co_return a + b;
//     }
//
//     int total = asyncio::run(main_());
//
// As in Python, a Coroutine does nothing until it is awaited or wrapped in a Task
// (create_task), Tasks run concurrently on one thread, and Task::cancel() raises
// CancelledError inside the task at the await where it is suspended.
//
// The event loop waits with kqueue (macOS, BSD) or epoll (Linux). It is also the reactor
// for other modules' I/O: httpx's AsyncClient drives curl from it.

#include <pyish/builtins/builtins.h>

#include <chrono>
#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish::asyncio {

// ——— Exceptions ———

// Raised inside a task at the await where it was suspended when the task is cancelled.
// As in Python, it derives from BaseException, so `catch (const Exception&)` does not catch it.
class CancelledError : public BaseException {
public:
    explicit CancelledError(const std::string& msg = "");
};

class InvalidStateError : public Exception {
public:
    explicit InvalidStateError(const std::string& msg = "");
};

// asyncio.TimeoutError is the builtin TimeoutError, as in Python 3.11 and later.
using TimeoutError = pyish::TimeoutError;

template<typename T = void> class Coroutine;
template<typename T = void> class Task;

namespace detail {

class Loop;
struct task_state_base;

// What a suspended task is waiting for, so that cancel() can stop the wait and wake it.
using canceller = std::function<void()>;

// ——— The event loop ———
//
// One per thread that runs asyncio::run. Other modules use it as a reactor: file
// descriptors to watch, timers, and callbacks. Everything runs on the loop's thread except
// call_soon_threadsafe.
class Loop {
public:
    using clock = std::chrono::steady_clock;

    enum : int { READ = 1, WRITE = 2 };

    // A timer that call_later returned; cancel() is safe after it fired.
    class Timer {
    public:
        Timer() = default;
        void cancel() noexcept;
        explicit operator bool() const noexcept { return static_cast<bool>(node_); }

        struct node;

    private:
        friend class Loop;
        explicit Timer(std::shared_ptr<node> n) : node_(std::move(n)) {}
        std::shared_ptr<node> node_;
    };

    Loop();
    ~Loop();
    Loop(const Loop&) = delete;
    Loop& operator=(const Loop&) = delete;

    // The loop asyncio::run is running on this thread, or nullptr.
    static Loop* running() noexcept;

    // Resume h as part of task (which may be null) on the next iteration.
    void call_soon(task_state_base* task, std::coroutine_handle<> h);
    void call_soon(std::function<void()> fn);
    // From any thread: fn runs on the loop's thread, which wakes up if it is waiting.
    void call_soon_threadsafe(std::function<void()> fn);

    // A handle other threads may keep: post() is call_soon_threadsafe, and does nothing once
    // the loop is gone.
    class Remote {
    public:
        virtual ~Remote() = default;
        virtual bool post(std::function<void()> fn) = 0;
    };
    std::shared_ptr<Remote> remote() const;

    Timer call_later(double seconds, std::function<void()> fn);
    Timer call_at(clock::time_point when, std::function<void()> fn);
    double time() const noexcept;  // the loop's monotonic clock, in seconds

    // Calls fn(events) while fd is ready for the events asked for (level-triggered).
    // watch again to change the events; unwatch before closing fd.
    void watch(int fd, int events, std::function<void(int)> fn);
    void unwatch(int fd);

    // One iteration: wait for I/O (at most max_wait seconds; negative is no limit, and there
    // is no wait if callbacks are ready), then run the I/O and timer callbacks and the
    // callbacks that were ready. Returns false if there was nothing to wait for.
    bool run_once(double max_wait = -1);

    // fn runs when the loop is destroyed (for clients that hold resources on it).
    std::size_t add_close_callback(std::function<void()> fn);
    void remove_close_callback(std::size_t id) noexcept;

    // The task whose coroutine is running now (nullptr between tasks).
    task_state_base* current_task() const noexcept { return current_; }

    std::size_t live_tasks() const noexcept { return tasks_.size(); }

    // The tasks not yet done (create_task registers them, and they leave when done).
    void register_task_(const std::shared_ptr<task_state_base>& task);
    void unregister_task_(task_state_base* task) noexcept;
    std::vector<std::shared_ptr<task_state_base>> tasks_snapshot_() const;

private:
    struct impl;

    std::unique_ptr<impl> impl_;
    task_state_base* current_ = nullptr;
    std::vector<std::shared_ptr<task_state_base>> tasks_;
};

// The task running on this thread's loop (nullptr if none).
task_state_base* current_task() noexcept;

// Makes loop the running loop of this thread for the scope's lifetime.
class running_scope {
public:
    explicit running_scope(Loop* loop);
    ~running_scope();
    running_scope(const running_scope&) = delete;
    running_scope& operator=(const running_scope&) = delete;

private:
    Loop* previous_;
};

// ——— Tasks ———

struct task_state_base : std::enable_shared_from_this<task_state_base> {
    explicit task_state_base(Loop* l) : loop(l) {}
    virtual ~task_state_base() = default;

    Loop* loop;
    bool started = false;
    bool done = false;
    bool cancelled = false;          // finished by CancelledError
    bool cancel_requested = false;   // cancel() was called and not yet delivered
    std::string cancel_message;
    std::exception_ptr exception;    // set when finished by an exception (CancelledError too)
    canceller on_cancel;             // set while suspended on something cancellable
    std::vector<std::function<void()>> done_callbacks;
    std::string name;
    std::size_t index_in_loop = 0;

    // Requests cancellation; false if already done.
    bool cancel(const std::string& msg);
    void finish();  // runs the done callbacks

    // Delivers a pending cancellation at an await: throws CancelledError.
    void throw_if_cancel_requested();
};

template<typename T>
struct task_state final : task_state_base {
    using task_state_base::task_state_base;
    std::optional<std::conditional_t<std::is_void_v<T>, char, T>> value;
};

// Suspends the current task until wake() is called. The awaitables of this module and
// of other modules (httpx) are built on it.
class wait_point {
public:
    // Called from await_suspend with the coroutine that awaits.
    void suspend(std::coroutine_handle<> h, canceller on_cancel = nullptr);
    // Resumes the awaiting coroutine on its loop (once).
    void wake();
    // In await_resume: throws CancelledError if the task was cancelled while waiting.
    void resumed();

    task_state_base* task() const noexcept { return task_; }
    Loop* loop() const noexcept { return loop_; }
    bool woken() const noexcept { return woken_; }

private:
    task_state_base* task_ = nullptr;
    Loop* loop_ = nullptr;
    std::coroutine_handle<> handle_;
    bool woken_ = false;
};

// ——— Coroutine promise ———

struct promise_base {
    std::coroutine_handle<> continuation;
    std::exception_ptr exception;

    std::suspend_always initial_suspend() noexcept { return {}; }

    struct final_awaiter {
        bool await_ready() noexcept { return false; }
        template<typename P>
        std::coroutine_handle<> await_suspend(std::coroutine_handle<P> h) noexcept {
            auto next = h.promise().continuation;
            return next ? next : std::noop_coroutine();
        }
        void await_resume() noexcept {}
    };
    final_awaiter final_suspend() noexcept { return {}; }

    void unhandled_exception() noexcept { exception = std::current_exception(); }
};

template<typename T>
struct promise : promise_base {
    std::optional<T> value;

    Coroutine<T> get_return_object() noexcept;

    template<typename U = T>
    void return_value(U&& v) { value.emplace(std::forward<U>(v)); }

    T take() {
        if (exception) std::rethrow_exception(exception);
        return std::move(*value);
    }
};

template<>
struct promise<void> : promise_base {
    Coroutine<void> get_return_object() noexcept;
    void return_void() noexcept {}
    void take() {
        if (exception) std::rethrow_exception(exception);
    }
};

} // namespace detail

// ——— Coroutine ———

// What an async function returns. Lazy: its body starts when it is awaited (co_await) or
// scheduled (create_task, gather, run). Awaiting it gives its result or rethrows.
template<typename T>
class [[nodiscard]] Coroutine {
public:
    using promise_type = detail::promise<T>;
    using value_type = T;

    Coroutine() noexcept = default;
    explicit Coroutine(std::coroutine_handle<promise_type> h) noexcept : handle_(h) {}
    Coroutine(Coroutine&& other) noexcept : handle_(std::exchange(other.handle_, {})) {}
    Coroutine& operator=(Coroutine&& other) noexcept {
        if (this != &other) {
            destroy_();
            handle_ = std::exchange(other.handle_, {});
        }
        return *this;
    }
    Coroutine(const Coroutine&) = delete;
    Coroutine& operator=(const Coroutine&) = delete;
    ~Coroutine() { destroy_(); }

    explicit operator bool() const noexcept { return static_cast<bool>(handle_); }

    struct awaiter {
        std::coroutine_handle<promise_type> handle;
        bool await_ready() const noexcept { return !handle || handle.done(); }
        std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
            handle.promise().continuation = awaiting;
            return handle;
        }
        T await_resume() {
            if (!handle) throw RuntimeError("cannot await an empty Coroutine");
            return handle.promise().take();
        }
    };

    awaiter operator co_await() & noexcept { return awaiter{handle_}; }
    awaiter operator co_await() && noexcept { return awaiter{handle_}; }

    std::coroutine_handle<promise_type> handle() const noexcept { return handle_; }

private:
    void destroy_() noexcept {
        if (handle_) handle_.destroy();
        handle_ = {};
    }
    std::coroutine_handle<promise_type> handle_;
};

namespace detail {

template<typename T>
Coroutine<T> promise<T>::get_return_object() noexcept {
    return Coroutine<T>(std::coroutine_handle<promise<T>>::from_promise(*this));
}

inline Coroutine<void> promise<void>::get_return_object() noexcept {
    return Coroutine<void>(std::coroutine_handle<promise<void>>::from_promise(*this));
}

// The coroutine that runs a task: awaits the user's coroutine and records how it ended.
struct runner {
    struct promise_type {
        runner get_return_object() noexcept { return runner{std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_never final_suspend() noexcept { return {}; }  // frees itself
        void return_void() noexcept {}
        void unhandled_exception() noexcept { std::terminate(); }
    };
    std::coroutine_handle<promise_type> handle;
};

template<typename T>
runner run_task(std::shared_ptr<task_state<T>> state, Coroutine<T> coroutine) {
    if (state->cancel_requested) {
        // Cancelled before it started: the body never runs, as in Python.
        state->cancel_requested = false;
        state->cancelled = true;
        state->exception = std::make_exception_ptr(CancelledError(state->cancel_message));
    } else {
        try {
            if constexpr (std::is_void_v<T>) {
                co_await std::move(coroutine);
                state->value.emplace('\0');
            } else {
                state->value.emplace(co_await std::move(coroutine));
            }
        } catch (const CancelledError&) {
            state->cancelled = true;
            state->exception = std::current_exception();
        } catch (...) {
            state->exception = std::current_exception();
        }
    }
    state->finish();
}

} // namespace detail

// ——— Task ———

// A coroutine scheduled on the loop (asyncio.Task). Copies share the task.
template<typename T>
class Task {
public:
    using value_type = T;

    Task() = default;
    explicit Task(std::shared_ptr<detail::task_state<T>> state) : state_(std::move(state)) {}

    bool done() const noexcept { return state_ && state_->done; }
    bool cancelled() const noexcept { return state_ && state_->cancelled; }

    // Asks the task to stop: CancelledError is raised inside it at its current await.
    // Returns false if the task is already done.
    bool cancel(const std::string& msg = "") { return state_->cancel(msg); }

    // The task's result; InvalidStateError if not done, CancelledError if cancelled, or the
    // exception that ended it.
    T result() const {
        if (!state_->done) throw InvalidStateError("Result is not set.");
        if (state_->exception) std::rethrow_exception(state_->exception);
        if constexpr (!std::is_void_v<T>) return *state_->value;
    }

    // The exception that ended the task (null if it returned); CancelledError if cancelled.
    std::exception_ptr exception() const {
        if (!state_->done) throw InvalidStateError("Exception is not set.");
        if (state_->cancelled) std::rethrow_exception(state_->exception);
        return state_->exception;
    }

    void add_done_callback(std::function<void(const Task&)> fn) {
        if (state_->done) {
            state_->loop->call_soon([fn = std::move(fn), self = *this] { fn(self); });
        } else {
            state_->done_callbacks.push_back([fn = std::move(fn), self = *this] { fn(self); });
        }
    }

    const std::string& get_name() const noexcept { return state_->name; }
    void set_name(std::string name) { state_->name = std::move(name); }

    struct awaiter {
        std::shared_ptr<detail::task_state<T>> state;
        detail::wait_point point;

        bool await_ready() const noexcept { return state->done; }
        void await_suspend(std::coroutine_handle<> h) {
            state->done_callbacks.push_back([this] { point.wake(); });
            // Cancelling the awaiting task cancels the awaited one instead, as in Python:
            // the awaiter sees CancelledError only if the awaited task ends cancelled.
            point.suspend(h, [this] {
                detail::task_state_base* self = point.task();
                if (state->cancel(self ? self->cancel_message : std::string()) && self) {
                    self->cancel_requested = false;
                }
            });
        }
        T await_resume() {
            point.resumed();
            if (state->exception) std::rethrow_exception(state->exception);
            if constexpr (!std::is_void_v<T>) return *state->value;
        }
    };
    awaiter operator co_await() const noexcept { return awaiter{state_, {}}; }

    const std::shared_ptr<detail::task_state<T>>& state() const noexcept { return state_; }

private:
    std::shared_ptr<detail::task_state<T>> state_;
};

// Schedules coroutine on the running loop (RuntimeError if there is none).
template<typename T>
Task<T> create_task(Coroutine<T> coroutine) {
    detail::Loop* loop = detail::Loop::running();
    if (!loop) throw RuntimeError("no running event loop");
    auto state = std::make_shared<detail::task_state<T>>(loop);
    loop->register_task_(state);
    detail::runner r = detail::run_task<T>(state, std::move(coroutine));
    loop->call_soon(state.get(), r.handle);
    return Task<T>(std::move(state));
}

// ——— Running ———

// Runs main on a new event loop until it finishes and returns its result. Tasks still
// running then are cancelled and awaited first, as asyncio.run does.
template<typename T>
T run(Coroutine<T> main, bool debug = false);

// ——— Sleeping and waiting ———

namespace detail {

class sleep_awaiter {
public:
    explicit sleep_awaiter(double seconds) : seconds_(seconds) {}
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h);
    void await_resume() { point_.resumed(); }

private:
    double seconds_;
    wait_point point_;
    Loop::Timer timer_;
};

} // namespace detail

// Suspends the current task for seconds (0 just lets other tasks run).
inline detail::sleep_awaiter sleep(double seconds) {
    return detail::sleep_awaiter(seconds);
}

// Runs coroutine, cancelling it and raising TimeoutError if it takes longer than timeout
// seconds (nullopt waits forever).
template<typename T>
Coroutine<T> wait_for(Coroutine<T> coroutine, std::optional<double> timeout);

// ——— gather ———

namespace detail {

template<typename T>
using result_t = std::conditional_t<std::is_void_v<T>, NoneType, T>;

// Waits until every task is done or one fails.
class gather_awaiter {
public:
    explicit gather_awaiter(std::vector<std::shared_ptr<task_state_base>> tasks) : tasks_(std::move(tasks)) {}
    gather_awaiter(gather_awaiter&&) = default;
    ~gather_awaiter();
    bool await_ready() const noexcept;
    void await_suspend(std::coroutine_handle<> h);
    void await_resume();  // rethrows the first exception

private:
    void check_();
    std::vector<std::shared_ptr<task_state_base>> tasks_;
    wait_point point_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::exception_ptr first_error_;
    bool cancelled_ = false;
};

template<typename T>
result_t<T> take_result(const Task<T>& t) {
    if constexpr (std::is_void_v<T>) {
        t.result();
        return None;
    } else {
        return t.result();
    }
}

template<typename A>
auto as_task(A&& a) {
    using U = std::remove_cvref_t<A>;
    if constexpr (requires { typename U::promise_type; }) {
        return create_task(std::forward<A>(a));
    } else {
        return U(std::forward<A>(a));  // already a Task
    }
}

} // namespace detail

// co_await gather(a, b, ...): runs the coroutines (or tasks) concurrently and gives their
// results as a tuple, in order (None for a void coroutine). The first exception is raised
// as soon as it happens; the others keep running, as in Python. Cancelling the gather
// cancels them all.
template<typename... A>
Coroutine<std::tuple<detail::result_t<typename std::remove_cvref_t<decltype(detail::as_task(std::declval<A>()))>::value_type>...>>
gather(A&&... items) {
    auto tasks = std::make_tuple(detail::as_task(std::forward<A>(items))...);
    std::vector<std::shared_ptr<detail::task_state_base>> states;
    std::apply([&](auto&... t) { (states.push_back(t.state()), ...); }, tasks);
    co_await detail::gather_awaiter(std::move(states));
    co_return std::apply([](auto&... t) { return std::make_tuple(detail::take_result(t)...); }, tasks);
}

// The list form: co_await gather(std::move(coroutines)) gives a std::vector of the results.
template<typename T>
Coroutine<std::vector<detail::result_t<T>>> gather(std::vector<Coroutine<T>> coroutines) {
    std::vector<Task<T>> tasks;
    tasks.reserve(coroutines.size());
    for (auto& c : coroutines) tasks.push_back(create_task(std::move(c)));
    std::vector<std::shared_ptr<detail::task_state_base>> states;
    for (auto& t : tasks) states.push_back(t.state());
    co_await detail::gather_awaiter(std::move(states));
    std::vector<detail::result_t<T>> out;
    out.reserve(tasks.size());
    for (auto& t : tasks) out.push_back(detail::take_result(t));
    co_return out;
}

template<typename T>
Coroutine<std::vector<detail::result_t<T>>> gather(std::vector<Task<T>> tasks) {
    std::vector<std::shared_ptr<detail::task_state_base>> states;
    for (auto& t : tasks) states.push_back(t.state());
    co_await detail::gather_awaiter(std::move(states));
    std::vector<detail::result_t<T>> out;
    out.reserve(tasks.size());
    for (auto& t : tasks) out.push_back(detail::take_result(t));
    co_return out;
}

// ——— Synchronization ———

// asyncio.Event: tasks wait until it is set.
class Event {
public:
    bool is_set() const noexcept { return set_; }
    void set();
    void clear() noexcept { set_ = false; }
    Coroutine<bool> wait();

private:
    struct waiter;
    bool set_ = false;
    std::vector<waiter*> waiters_;
};

// asyncio.Semaphore: acquire() waits while the counter is 0; release() adds one. Waiters
// are woken in order.
class Semaphore {
public:
    explicit Semaphore(int value = 1);
    bool locked() const noexcept { return value_ == 0 || !waiters_.empty(); }
    Coroutine<bool> acquire();
    void release();

    struct waiter;

private:
    int value_;
    std::vector<waiter*> waiters_;
};

// asyncio.Lock: a Semaphore of one; release() raises RuntimeError if it is not locked.
class Lock {
public:
    bool locked() const noexcept { return semaphore_.locked(); }
    Coroutine<bool> acquire() { return semaphore_.acquire(); }
    void release();

private:
    Semaphore semaphore_{1};
};

// ——— Threads ———

// Runs fn() on another thread and resumes when it returns, giving its result (or raising
// its exception), as asyncio.to_thread.
template<typename F>
auto to_thread(F fn) -> Coroutine<std::invoke_result_t<F>>;

} // namespace pyish::asyncio

#include <pyish/asyncio.tpp>
