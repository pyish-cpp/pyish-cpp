// asyncio's event loop and the awaitables that are not templates.
//
// The loop waits on kqueue (macOS, BSD) or epoll (Linux) for the file descriptors it
// watches and a self-pipe that call_soon_threadsafe writes to, with the next timer as the
// timeout; then it runs the I/O callbacks, the timers that are due, and the callbacks that
// were ready when the iteration began, as CPython's BaseEventLoop._run_once does.
#include <pyish/asyncio.h>

#include <algorithm>
#include <cerrno>
#include <deque>
#include <mutex>
#include <unordered_map>

#include <fcntl.h>
#include <unistd.h>

#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define PYISH_ASYNCIO_KQUEUE 1
#include <sys/event.h>
#include <sys/time.h>
#elif defined(__linux__)
#define PYISH_ASYNCIO_EPOLL 1
#include <sys/epoll.h>
#else
#error "asyncio: no kqueue or epoll on this platform"
#endif

namespace pyish::asyncio {

CancelledError::CancelledError(const std::string& msg) : BaseException(msg) {}
InvalidStateError::InvalidStateError(const std::string& msg) : Exception(msg) {}

namespace detail {

namespace {

thread_local Loop* g_running = nullptr;

void set_nonblocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}

} // namespace

// ——— Timers ———

struct Loop::Timer::node {
    clock::time_point when;
    std::uint64_t seq = 0;
    std::function<void()> fn;
    bool cancelled = false;
    bool fired = false;
    std::shared_ptr<std::size_t> cancelled_count;
};

void Loop::Timer::cancel() noexcept {
    if (node_ && !node_->cancelled && !node_->fired) {
        node_->cancelled = true;
        node_->fn = nullptr;
        if (node_->cancelled_count) ++*node_->cancelled_count;
    }
    node_.reset();
}

// ——— Cross-thread posting ———

namespace {

struct remote_impl final : Loop::Remote {
    std::mutex mutex;
    std::vector<std::function<void()>> queue;
    int wake_fd = -1;
    bool closed = false;
    bool signalled = false;

    bool post(std::function<void()> fn) override {
        std::lock_guard<std::mutex> lock(mutex);
        if (closed) return false;
        queue.push_back(std::move(fn));
        if (!signalled) {
            signalled = true;
            const char byte = 1;
            ssize_t n;
            do {
                n = ::write(wake_fd, &byte, 1);
            } while (n < 0 && errno == EINTR);
        }
        return true;
    }
};

struct ready_item {
    task_state_base* task = nullptr;
    std::coroutine_handle<> handle;
    std::function<void()> fn;
};

struct watch_entry {
    int events = 0;
    std::function<void(int)> fn;
};

struct timer_later {
    bool operator()(const std::shared_ptr<Loop::Timer::node>& a, const std::shared_ptr<Loop::Timer::node>& b) const {
        if (a->when != b->when) return a->when > b->when;
        return a->seq > b->seq;
    }
};

} // namespace

struct Loop::impl {
    int poll_fd = -1;
    int wake_read = -1;
    int wake_write = -1;
    std::shared_ptr<remote_impl> remote = std::make_shared<remote_impl>();
    std::deque<ready_item> ready;
    std::vector<std::shared_ptr<Timer::node>> timers;  // a heap, earliest first
    std::shared_ptr<std::size_t> cancelled_timers = std::make_shared<std::size_t>(0);
    std::uint64_t next_seq = 0;
    std::unordered_map<int, watch_entry> watches;
    std::vector<std::pair<int, int>> fired;  // (fd, events) of one wait
    std::vector<std::pair<std::size_t, std::function<void()>>> close_callbacks;
    std::size_t next_close_id = 1;

    impl() {
        int fds[2];
        if (::pipe(fds) != 0) throw OSError("asyncio: pipe() failed");
        wake_read = fds[0];
        wake_write = fds[1];
        set_nonblocking(wake_read);
        set_nonblocking(wake_write);
        remote->wake_fd = wake_write;
#if PYISH_ASYNCIO_KQUEUE
        poll_fd = ::kqueue();
        if (poll_fd < 0) throw OSError("asyncio: kqueue() failed");
        fcntl(poll_fd, F_SETFD, FD_CLOEXEC);
        struct kevent change;
        EV_SET(&change, wake_read, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, nullptr);
        ::kevent(poll_fd, &change, 1, nullptr, 0, nullptr);
#else
        poll_fd = ::epoll_create1(EPOLL_CLOEXEC);
        if (poll_fd < 0) throw OSError("asyncio: epoll_create1() failed");
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = wake_read;
        ::epoll_ctl(poll_fd, EPOLL_CTL_ADD, wake_read, &ev);
#endif
    }

    ~impl() {
        {
            std::lock_guard<std::mutex> lock(remote->mutex);
            remote->closed = true;
            remote->queue.clear();
        }
        ::close(poll_fd);
        ::close(wake_read);
        ::close(wake_write);
    }

    void set_events(int fd, int old_events, int new_events) {
#if PYISH_ASYNCIO_KQUEUE
        struct kevent changes[2];
        int n = 0;
        auto change = [&](int bit, short filter) {
            if ((old_events & bit) && !(new_events & bit)) {
                EV_SET(&changes[n++], fd, filter, EV_DELETE, 0, 0, nullptr);
            } else if (!(old_events & bit) && (new_events & bit)) {
                EV_SET(&changes[n++], fd, filter, EV_ADD | EV_ENABLE, 0, 0, nullptr);
            }
        };
        change(READ, EVFILT_READ);
        change(WRITE, EVFILT_WRITE);
        // Errors (a descriptor already closed) are ignored: nothing is left to watch.
        for (int i = 0; i < n; ++i) ::kevent(poll_fd, &changes[i], 1, nullptr, 0, nullptr);
#else
        epoll_event ev{};
        ev.events = (new_events & READ ? EPOLLIN : 0) | (new_events & WRITE ? EPOLLOUT : 0);
        ev.data.fd = fd;
        if (old_events == 0 && new_events != 0) {
            ::epoll_ctl(poll_fd, EPOLL_CTL_ADD, fd, &ev);
        } else if (new_events == 0) {
            ::epoll_ctl(poll_fd, EPOLL_CTL_DEL, fd, &ev);
        } else {
            ::epoll_ctl(poll_fd, EPOLL_CTL_MOD, fd, &ev);
        }
#endif
    }

    // Waits up to timeout_ms (-1: no limit) and fills fired.
    void wait(int timeout_ms) {
        fired.clear();
#if PYISH_ASYNCIO_KQUEUE
        struct kevent events[256];
        timespec ts;
        timespec* tsp = nullptr;
        if (timeout_ms >= 0) {
            ts.tv_sec = timeout_ms / 1000;
            ts.tv_nsec = static_cast<long>(timeout_ms % 1000) * 1000000L;
            tsp = &ts;
        }
        const int n = ::kevent(poll_fd, nullptr, 0, events, 256, tsp);
        for (int i = 0; i < n; ++i) {
            const int fd = static_cast<int>(events[i].ident);
            int ev = events[i].filter == EVFILT_READ ? READ : events[i].filter == EVFILT_WRITE ? WRITE : 0;
            if (events[i].flags & EV_ERROR) ev = READ | WRITE;
            add_fired(fd, ev);
        }
#else
        epoll_event events[256];
        const int n = ::epoll_wait(poll_fd, events, 256, timeout_ms);
        for (int i = 0; i < n; ++i) {
            int ev = 0;
            if (events[i].events & (EPOLLIN | EPOLLHUP | EPOLLERR)) ev |= READ;
            if (events[i].events & (EPOLLOUT | EPOLLERR)) ev |= WRITE;
            add_fired(events[i].data.fd, ev);
        }
#endif
    }

    void add_fired(int fd, int ev) {
        for (auto& f : fired) {
            if (f.first == fd) {
                f.second |= ev;
                return;
            }
        }
        fired.emplace_back(fd, ev);
    }

    void drain_remote() {
        char buf[256];
        while (::read(wake_read, buf, sizeof buf) > 0) {
        }
        std::vector<std::function<void()>> items;
        {
            std::lock_guard<std::mutex> lock(remote->mutex);
            items.swap(remote->queue);
            remote->signalled = false;
        }
        for (auto& fn : items) ready.push_back(ready_item{nullptr, {}, std::move(fn)});
    }

    void compact_timers() {
        // Cancelled timers stay in the heap until they reach the top; rebuild when they are
        // most of it, so a loop that sets and cancels many timeouts stays small.
        if (*cancelled_timers > 64 && *cancelled_timers * 2 > timers.size()) {
            std::erase_if(timers, [](const auto& t) { return t->cancelled; });
            std::make_heap(timers.begin(), timers.end(), timer_later{});
            *cancelled_timers = 0;
        }
    }
};

Loop::Loop() : impl_(std::make_unique<impl>()) {}

Loop::~Loop() {
    tasks_.clear();
    while (!impl_->close_callbacks.empty()) {
        std::function<void()> fn = std::move(impl_->close_callbacks.back().second);
        impl_->close_callbacks.pop_back();
        fn();
    }
}

std::size_t Loop::add_close_callback(std::function<void()> fn) {
    const std::size_t id = impl_->next_close_id++;
    impl_->close_callbacks.emplace_back(id, std::move(fn));
    return id;
}

void Loop::remove_close_callback(std::size_t id) noexcept {
    std::erase_if(impl_->close_callbacks, [id](const auto& c) { return c.first == id; });
}

Loop* Loop::running() noexcept {
    return g_running;
}

task_state_base* current_task() noexcept {
    return g_running ? g_running->current_task() : nullptr;
}

running_scope::running_scope(Loop* loop) : previous_(g_running) {
    g_running = loop;
}

running_scope::~running_scope() {
    g_running = previous_;
}

void Loop::call_soon(task_state_base* task, std::coroutine_handle<> h) {
    impl_->ready.push_back(ready_item{task, h, {}});
}

void Loop::call_soon(std::function<void()> fn) {
    impl_->ready.push_back(ready_item{nullptr, {}, std::move(fn)});
}

void Loop::call_soon_threadsafe(std::function<void()> fn) {
    impl_->remote->post(std::move(fn));
}

std::shared_ptr<Loop::Remote> Loop::remote() const {
    return impl_->remote;
}

Loop::Timer Loop::call_later(double seconds, std::function<void()> fn) {
    if (!(seconds > 0)) seconds = 0;
    const auto delay = std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(seconds));
    return call_at(clock::now() + delay, std::move(fn));
}

Loop::Timer Loop::call_at(clock::time_point when, std::function<void()> fn) {
    auto node = std::make_shared<Timer::node>();
    node->when = when;
    node->seq = impl_->next_seq++;
    node->fn = std::move(fn);
    node->cancelled_count = impl_->cancelled_timers;
    impl_->timers.push_back(node);
    std::push_heap(impl_->timers.begin(), impl_->timers.end(), timer_later{});
    impl_->compact_timers();
    return Timer(std::move(node));
}

double Loop::time() const noexcept {
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

void Loop::watch(int fd, int events, std::function<void(int)> fn) {
    auto it = impl_->watches.find(fd);
    const int old_events = it == impl_->watches.end() ? 0 : it->second.events;
    if (events == 0) {
        unwatch(fd);
        return;
    }
    if (old_events != events) impl_->set_events(fd, old_events, events);
    impl_->watches[fd] = watch_entry{events, std::move(fn)};
}

void Loop::unwatch(int fd) {
    auto it = impl_->watches.find(fd);
    if (it == impl_->watches.end()) return;
    impl_->set_events(fd, it->second.events, 0);
    impl_->watches.erase(it);
}

bool Loop::run_once(double max_wait) {
    impl& s = *impl_;

    // How long to wait: not at all if callbacks are ready, else until the next timer.
    int timeout_ms = -1;
    while (!s.timers.empty() && s.timers.front()->cancelled) {
        std::pop_heap(s.timers.begin(), s.timers.end(), timer_later{});
        s.timers.pop_back();
        if (*s.cancelled_timers) --*s.cancelled_timers;
    }
    if (!s.ready.empty()) {
        timeout_ms = 0;
    } else if (!s.timers.empty()) {
        const auto wait = s.timers.front()->when - clock::now();
        const auto ms = std::chrono::ceil<std::chrono::milliseconds>(wait).count();
        timeout_ms = ms < 0 ? 0 : static_cast<int>(std::min<long long>(ms, 24LL * 3600 * 1000));
    }
    if (max_wait >= 0) {
        const int cap = static_cast<int>(std::min(max_wait * 1000.0, 24.0 * 3600 * 1000));
        timeout_ms = timeout_ms < 0 ? cap : std::min(timeout_ms, cap);
    }

    s.wait(timeout_ms);

    // I/O callbacks.
    for (const auto& [fd, events] : s.fired) {
        if (fd == s.wake_read) {
            s.drain_remote();
            continue;
        }
        auto it = s.watches.find(fd);
        if (it == s.watches.end()) continue;
        const int wanted = events & it->second.events;
        if (!wanted) continue;
        std::function<void(int)> fn = it->second.fn;  // the callback may unwatch fd
        fn(wanted);
    }

    // Timers that are due.
    const auto now = clock::now();
    while (!s.timers.empty() && s.timers.front()->when <= now) {
        std::pop_heap(s.timers.begin(), s.timers.end(), timer_later{});
        std::shared_ptr<Timer::node> node = std::move(s.timers.back());
        s.timers.pop_back();
        if (node->cancelled) {
            if (*s.cancelled_timers) --*s.cancelled_timers;
            continue;
        }
        node->fired = true;
        std::function<void()> fn = std::move(node->fn);
        fn();
    }

    // The callbacks that were ready; those they schedule run next time.
    for (std::size_t n = s.ready.size(); n > 0 && !s.ready.empty(); --n) {
        ready_item item = std::move(s.ready.front());
        s.ready.pop_front();
        if (item.handle) {
            current_ = item.task;
            item.handle.resume();
            current_ = nullptr;
        } else if (item.fn) {
            item.fn();
        }
    }
    return true;
}

void Loop::register_task_(const std::shared_ptr<task_state_base>& task) {
    task->index_in_loop = tasks_.size();
    tasks_.push_back(task);
}

void Loop::unregister_task_(task_state_base* task) noexcept {
    const std::size_t i = task->index_in_loop;
    if (i >= tasks_.size() || tasks_[i].get() != task) return;
    if (i + 1 != tasks_.size()) {
        tasks_[i] = std::move(tasks_.back());
        tasks_[i]->index_in_loop = i;
    }
    tasks_.pop_back();
}

std::vector<std::shared_ptr<task_state_base>> Loop::tasks_snapshot_() const {
    return tasks_;
}

// ——— Tasks ———

bool task_state_base::cancel(const std::string& msg) {
    if (done) return false;
    cancel_requested = true;
    cancel_message = msg;
    if (on_cancel) {
        canceller c = on_cancel;  // it may clear on_cancel
        c();
    }
    return true;
}

void task_state_base::finish() {
    done = true;
    on_cancel = nullptr;
    std::shared_ptr<task_state_base> keep = shared_from_this();
    loop->unregister_task_(this);
    std::vector<std::function<void()>> callbacks;
    callbacks.swap(done_callbacks);
    for (auto& fn : callbacks) fn();
}

void task_state_base::throw_if_cancel_requested() {
    if (cancel_requested) {
        cancel_requested = false;
        throw CancelledError(cancel_message);
    }
}

// ——— wait_point ———

void wait_point::suspend(std::coroutine_handle<> h, canceller on_cancel) {
    loop_ = Loop::running();
    if (!loop_) throw RuntimeError("no running event loop");
    task_ = loop_->current_task();
    handle_ = h;
    woken_ = false;
    if (task_) {
        task_->on_cancel = std::move(on_cancel);
        if (task_->cancel_requested && task_->on_cancel) {
            // Cancelled before this await: deliver it now.
            canceller c = task_->on_cancel;
            c();
        }
    }
}

void wait_point::wake() {
    if (woken_ || !loop_) return;
    woken_ = true;
    if (task_) task_->on_cancel = nullptr;
    loop_->call_soon(task_, handle_);
}

void wait_point::resumed() {
    if (task_) task_->throw_if_cancel_requested();
}

// ——— sleep ———

void sleep_awaiter::await_suspend(std::coroutine_handle<> h) {
    point_.suspend(h, [this] {
        timer_.cancel();
        point_.wake();
    });
    if (point_.woken()) return;  // cancelled already
    if (seconds_ <= 0) {
        point_.wake();
    } else {
        timer_ = point_.loop()->call_later(seconds_, [this] { point_.wake(); });
    }
}

// ——— gather ———

bool gather_awaiter::await_ready() const noexcept {
    bool all = true;
    for (const auto& t : tasks_) {
        if (t->done && t->exception) return true;
        all = all && t->done;
    }
    return all;
}

void gather_awaiter::await_suspend(std::coroutine_handle<> h) {
    point_.suspend(h, [this] {
        // Cancelling the gather cancels the children; it ends cancelled when they do.
        task_state_base* self = point_.task();
        bool any = false;
        for (const auto& t : tasks_) any = t->cancel(self ? self->cancel_message : std::string()) || any;
        if (any && self) self->cancel_requested = false;
        cancelled_ = any;
    });
    if (point_.woken()) return;
    for (const auto& t : tasks_) {
        if (!t->done) {
            t->done_callbacks.push_back([this, alive = alive_, t = t.get()] {
                if (!*alive) return;
                if (t->exception && !first_error_) first_error_ = t->exception;
                check_();
            });
        }
    }
}

void gather_awaiter::check_() {
    bool all = true;
    for (const auto& t : tasks_) all = all && t->done;
    if (all || first_error_) point_.wake();
}

void gather_awaiter::await_resume() {
    point_.resumed();
    if (cancelled_) {
        bool all_cancelled_done = true;
        for (const auto& t : tasks_) all_cancelled_done = all_cancelled_done && t->done;
        if (all_cancelled_done) throw CancelledError("");
    }
    if (first_error_) std::rethrow_exception(first_error_);
    for (const auto& t : tasks_) {
        if (t->done && t->exception) std::rethrow_exception(t->exception);
    }
}

gather_awaiter::~gather_awaiter() {
    if (alive_) *alive_ = false;
}

// ——— Event, Semaphore, Lock ———

namespace {

struct list_waiter {
    wait_point point;
    bool granted = false;
};

template<typename W>
void remove_waiter(std::vector<W*>& waiters, W* w) {
    waiters.erase(std::remove(waiters.begin(), waiters.end(), w), waiters.end());
}

} // namespace

} // namespace detail

struct Event::waiter : detail::list_waiter {};

void Event::set() {
    if (set_) return;
    set_ = true;
    std::vector<waiter*> woken;
    woken.swap(waiters_);
    for (waiter* w : woken) w->point.wake();
}

namespace {

template<typename Owner, typename W>
struct list_awaiter {
    std::vector<W*>& waiters;
    W self;
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h) {
        waiters.push_back(&self);
        self.point.suspend(h, [this] {
            detail::remove_waiter(waiters, &self);
            self.point.wake();
        });
    }
    void await_resume() { self.point.resumed(); }
};

} // namespace

Coroutine<bool> Event::wait() {
    if (set_) co_return true;
    co_await list_awaiter<Event, waiter>{waiters_, {}};
    co_return true;
}

struct Semaphore::waiter : detail::list_waiter {};

Semaphore::Semaphore(int value) : value_(value) {
    if (value < 0) throw ValueError("Semaphore initial value must be >= 0");
}

Coroutine<bool> Semaphore::acquire() {
    if (value_ > 0 && waiters_.empty()) {
        --value_;
        co_return true;
    }
    waiter w;
    struct awaiter {
        Semaphore* sem;
        waiter* w;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> h) {
            sem->waiters_.push_back(w);
            w->point.suspend(h, [this] {
                detail::remove_waiter(sem->waiters_, w);
                w->point.wake();
            });
        }
        void await_resume() {
            try {
                w->point.resumed();
            } catch (...) {
                // Cancelled after being handed the permit: pass it on.
                if (w->granted) sem->release();
                throw;
            }
        }
    };
    co_await awaiter{this, &w};
    co_return true;
}

void Semaphore::release() {
    if (!waiters_.empty()) {
        waiter* w = waiters_.front();
        waiters_.erase(waiters_.begin());
        w->granted = true;
        w->point.wake();
        return;
    }
    ++value_;
}

void Lock::release() {
    if (!semaphore_.locked()) throw RuntimeError("Lock is not acquired.");
    semaphore_.release();
}

} // namespace pyish::asyncio
