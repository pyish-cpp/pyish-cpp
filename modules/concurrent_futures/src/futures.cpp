// Python's concurrent.futures.Future (see the header), after CPython's
// Lib/concurrent/futures/_base.py.
#include <pyish/concurrent/futures.h>

#include <pyish.h>
#include <pyish/detail/os.h>

#include <cstdio>

namespace pyish::concurrent::futures {

Error::Error(const std::string& msg) : Exception(msg.empty() ? "Error" : msg) {}
CancelledError::CancelledError(const std::string& msg) : Error(msg.empty() ? "CancelledError" : msg) {}
InvalidStateError::InvalidStateError(const std::string& msg) : Error(msg.empty() ? "InvalidStateError" : msg) {}

namespace detail {

void future_state::wait(std::optional<double> timeout) {
    const auto deadline = pyish::detail::os::deadline_after(timeout);
    std::unique_lock lock(mutex_);
    const auto done = [this] { return is_done(); };
    if (!deadline) {
        finished_.wait(lock, done);
    } else if (!finished_.wait_until(lock, *deadline, done)) {
        throw TimeoutError();
    }
    if (status_ != status::finished) throw CancelledError();
}

future_state::status future_state::get() const {
    const std::lock_guard lock(mutex_);
    return status_;
}

bool future_state::cancel(const std::shared_ptr<future_state>& self) {
    {
        const std::lock_guard lock(mutex_);
        if (status_ == status::running || status_ == status::finished) return false;
        if (is_done()) return true;
        status_ = status::cancelled;
    }
    finished_.notify_all();
    run_callbacks(self);
    return true;
}

bool future_state::set_running_or_notify_cancel() {
    const std::lock_guard lock(mutex_);
    if (status_ == status::cancelled) {
        status_ = status::cancelled_and_notified;
        return false;
    }
    if (status_ != status::pending) throw RuntimeError("Future in unexpected state");
    status_ = status::running;
    return true;
}

void future_state::add_done_callback(const std::shared_ptr<future_state>& self, callback fn) {
    {
        const std::lock_guard lock(mutex_);
        if (!is_done()) {
            callbacks_.push_back(std::move(fn));
            return;
        }
    }
    run(fn, self);
}

// Once it is done, by the thread that made it so: nobody adds to the callbacks any more.
void future_state::run_callbacks(const std::shared_ptr<future_state>& self) {
    std::vector<callback> callbacks;
    {
        const std::lock_guard lock(mutex_);
        callbacks.swap(callbacks_);
    }
    for (const callback& fn : callbacks) run(fn, self);
}

void future_state::run(const callback& fn, const std::shared_ptr<future_state>& self) const noexcept {
    std::string what;
    try {
        fn(self);
        return;
    } catch (const std::exception& e) {
        what = e.what();
    } catch (...) {
        what = "an exception of another type";
    }
    try {
        print("exception calling callback for " + repr() + ": " + what, kw::file = sys::stderr_());
    } catch (...) {
        // Nowhere to say it.
    }
}

void future_state::check_not_done() const {
    if (!is_done()) return;
    const char* const name = status_ == status::finished ? "FINISHED"
        : status_ == status::cancelled                   ? "CANCELLED"
                                                         : "CANCELLED_AND_NOTIFIED";
    throw InvalidStateError(std::string(name) + ": " + repr_of(status_));
}

std::string future_state::repr() const { return repr_of(get()); }

std::string future_state::repr_of(status s) const {
    static constexpr const char* names[] = {"pending", "running", "cancelled", "cancelled", "finished"};
    char text[80];
    std::snprintf(text, sizeof text, "<Future at 0x%zx state=%s>", reinterpret_cast<std::size_t>(this),
        names[static_cast<int>(s)]);
    return text;
}

} // namespace detail

} // namespace pyish::concurrent::futures
