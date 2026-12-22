#pragma once

// Python's concurrent.futures.Future: a result that one thread will set and others wait for. It
// needs no event loop, and no executor (there is none here).
//
//     concurrent::futures::Future<int> f;
//     std::thread worker([f]() mutable { f.set_result(42); });   // the same future, not a copy
//     f.result();                                                // 42, once it is there
//
// A Future is a handle, as a Python variable is: copies are the same future. All of its
// functions may be called from any thread.

#include <pyish/builtins/builtins.h>

#include <condition_variable>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish::concurrent::futures {

class Error : public Exception {
public:
    explicit Error(const std::string& msg = "");
};

// Asked for the result of a future that was cancelled. (Not asyncio's CancelledError, which is
// another class in Python too.)
class CancelledError : public Error {
public:
    explicit CancelledError(const std::string& msg = "");
};

// A result set for a future that has one, or was cancelled.
class InvalidStateError : public Error {
public:
    explicit InvalidStateError(const std::string& msg = "");
};

using TimeoutError = pyish::TimeoutError;

namespace detail {

// All of a future but its value.
class future_state {
public:
    enum class status { pending, running, cancelled, cancelled_and_notified, finished };

    using callback = std::function<void(const std::shared_ptr<future_state>&)>;

    // Waits until it is finished; CancelledError or TimeoutError. What it then holds does not
    // change any more, so it is read without the lock.
    void wait(std::optional<double> timeout);
    [[nodiscard]] status get() const;
    bool cancel(const std::shared_ptr<future_state>& self);
    bool set_running_or_notify_cancel();
    void add_done_callback(const std::shared_ptr<future_state>& self, callback fn);
    [[nodiscard]] std::string repr() const;

    // Finishes it, with what store puts in it; InvalidStateError if it is done.
    template<typename Store>
    void finish(const std::shared_ptr<future_state>& self, Store&& store) {
        {
            const std::lock_guard lock(mutex_);
            check_not_done();
            store();
            status_ = status::finished;
        }
        finished_.notify_all();
        run_callbacks(self);
    }

    std::exception_ptr exception;

private:
    void check_not_done() const;
    [[nodiscard]] bool is_done() const noexcept { return status_ != status::pending && status_ != status::running; }
    void run_callbacks(const std::shared_ptr<future_state>& self);
    void run(const callback& fn, const std::shared_ptr<future_state>& self) const noexcept;
    [[nodiscard]] std::string repr_of(status s) const;

    mutable std::mutex mutex_;
    std::condition_variable finished_;
    status status_ = status::pending;
    std::vector<callback> callbacks_;
};

template<typename T>
struct value_state : future_state {
    std::optional<T> value;
};
template<>
struct value_state<void> : future_state {};

} // namespace detail

template<typename T>
class Future {
    static_assert(!std::is_reference_v<T>, "Future<T>: T is a value; use a pointer to refer to something");
    using status = detail::future_state::status;
    using result_type = std::conditional_t<std::is_void_v<T>, void, std::add_lvalue_reference_t<const T>>;

public:
    Future() : state_(std::make_shared<detail::value_state<T>>()) {}
    // Moving copies: there is no Future that is none.
    Future(const Future&) = default;
    Future& operator=(const Future&) = default;

    // The result, waiting up to timeout seconds for it (TimeoutError), or as long as it takes.
    // Raises the exception, if that is what was set, and CancelledError if it was cancelled.
    // The reference is good for as long as there is a copy of this future.
    result_type result(std::optional<double> timeout = std::nullopt) const& {
        state_->wait(timeout);
        if (state_->exception) std::rethrow_exception(state_->exception);
        if constexpr (!std::is_void_v<T>) return *state_->value;
    }
    // Of a temporary future (submit(...).result()), a copy.
    T result(std::optional<double> timeout = std::nullopt) const&& {
        const Future& self = *this;
        return self.result(timeout);
    }
    // The exception that was set, waiting for it as result does; null (Python's None) if it is
    // a result instead.
    [[nodiscard]] std::exception_ptr exception(std::optional<double> timeout = std::nullopt) const {
        state_->wait(timeout);
        return state_->exception;
    }

    // Finished or cancelled.
    [[nodiscard]] bool done() const { return state_->get() >= status::cancelled; }
    [[nodiscard]] bool running() const { return state_->get() == status::running; }
    [[nodiscard]] bool cancelled() const {
        const status s = state_->get();
        return s == status::cancelled || s == status::cancelled_and_notified;
    }

    // Cancels it, unless it is running or finished; whether it is cancelled now.
    bool cancel() { return state_->cancel(state_); }

    // Calls fn(future) once it is done: in the thread that finishes or cancels it, in the order
    // added; or here and now, if it is done already. What fn raises is printed to sys.stderr,
    // and goes no further.
    template<typename Fn>
    void add_done_callback(Fn fn) {
        state_->add_done_callback(state_, [fn = std::move(fn)](const std::shared_ptr<detail::future_state>& state) mutable {
            fn(Future(std::static_pointer_cast<detail::value_state<T>>(state)));
        });
    }

    // ——— For what does the work ———

    // Before the work begins: true, and running() from now on; or false if it was cancelled, and
    // is not to be done. Without this call, cancel() works until the result is set.
    [[nodiscard]] bool set_running_or_notify_cancel() { return state_->set_running_or_notify_cancel(); }

    // Each raises InvalidStateError if the future is done.
    void set_result() requires std::is_void_v<T> {
        state_->finish(state_, [] {});
    }
    template<typename U = T>
        requires(!std::is_void_v<T> && std::is_constructible_v<T, U &&>)
    void set_result(U&& value) {
        state_->finish(state_, [&] { state_->value.emplace(std::forward<U>(value)); });
    }
    // std::current_exception(), or an exception itself: set_exception(ValueError("no such page")).
    void set_exception(std::exception_ptr exception) {
        if (!exception) throw ValueError("set_exception() needs an exception");
        state_->finish(state_, [&] { state_->exception = std::move(exception); });
    }
    template<typename E>
        requires std::is_base_of_v<std::exception, E>
    void set_exception(E exception) {
        set_exception(std::make_exception_ptr(std::move(exception)));
    }

    // Whether they are the same future.
    friend bool operator==(const Future& a, const Future& b) noexcept { return a.state_ == b.state_; }

    [[nodiscard]] str __repr__() const { return str(state_->repr()); }

private:
    explicit Future(std::shared_ptr<detail::value_state<T>> state) : state_(std::move(state)) {}
    std::shared_ptr<detail::value_state<T>> state_;
};

} // namespace pyish::concurrent::futures
