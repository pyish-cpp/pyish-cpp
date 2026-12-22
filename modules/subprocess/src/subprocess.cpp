// Python's subprocess.Popen (see the header).
//
// The child is started by posix_spawn, which does all that has to happen between fork and exec
// in the C library or the kernel. What it inherits:
// - macOS: POSIX_SPAWN_CLOEXEC_DEFAULT closes everything but the descriptors named.
// - Linux: the child closes every number from 3 up that is not in pass_fds.
//   posix_spawn_file_actions_addclosefrom_np needs glibc 2.34.
//
// Waiting with a timeout sleeps in the kernel until the child ends: on macOS in a kqueue, on
// Linux on a pidfd (Linux 5.3).
#include <pyish/subprocess.h>

#include <pyish/detail/os.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <mutex>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#include <sys/event.h>
#else
#include <sys/syscall.h>
#endif

namespace pyish::subprocess {

namespace os = pyish::detail::os;

namespace {

std::string timeout_message(const std::vector<std::string>& cmd, double timeout) {
    std::string text = "Command '[";
    for (std::size_t i = 0; i < cmd.size(); ++i) {
        if (i > 0) text += ", ";
        text += os::quote(cmd[i]);
    }
    text += "]' timed out after ";
    io::detail::append_float(text, timeout);
    return text + " seconds";
}

class descriptor {
public:
    descriptor() = default;
    explicit descriptor(int fd) noexcept : fd_(fd) {}
    descriptor(descriptor&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    descriptor& operator=(descriptor&& other) noexcept {
        std::swap(fd_, other.fd_);
        return *this;
    }
    ~descriptor() {
        if (fd_ >= 0) ::close(fd_);
    }
    [[nodiscard]] int get() const noexcept { return fd_; }
    int release() noexcept { return std::exchange(fd_, -1); }

private:
    int fd_ = -1;
};

// A close-on-exec copy of fd that is not 0, 1 or 2, which are written over in the child.
descriptor copy_above_stdio(int fd) {
    const int copy = ::fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (copy < 0) os::raise_os_error(errno);
    return descriptor(copy);
}

void check(int err) {
    if (err != 0) os::raise_os_error(err);
}

struct file_actions {
    posix_spawn_file_actions_t actions;
    file_actions() { check(posix_spawn_file_actions_init(&actions)); }
    ~file_actions() { posix_spawn_file_actions_destroy(&actions); }
    file_actions(const file_actions&) = delete;
    file_actions& operator=(const file_actions&) = delete;
};

struct spawn_attributes {
    posix_spawnattr_t attributes;
    spawn_attributes() { check(posix_spawnattr_init(&attributes)); }
    ~spawn_attributes() { posix_spawnattr_destroy(&attributes); }
    spawn_attributes(const spawn_attributes&) = delete;
    spawn_attributes& operator=(const spawn_attributes&) = delete;
};

void add_chdir(file_actions& actions, const char* path) {
#if defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"  // renamed in macOS 26
#endif
    check(posix_spawn_file_actions_addchdir_np(&actions.actions, path));
#if defined(__APPLE__)
#pragma clang diagnostic pop
#endif
}

std::string checked_text(const std::string& text) {
    if (text.find('\0') != std::string::npos) throw ValueError("embedded null byte");
    return text;
}

std::vector<char*> pointers(const std::vector<std::string>& strings) {
    std::vector<char*> out;
    out.reserve(strings.size() + 1);
    for (const std::string& s : strings) out.push_back(const_cast<char*>(s.c_str()));
    out.push_back(nullptr);
    return out;
}

char** process_environment() {
#if defined(__APPLE__)
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

// The files to try for a program: itself if it has a '/', else one in each directory of PATH.
std::vector<std::string> candidates(const std::string& program, const PopenOptions& options) {
    std::vector<std::string> found;
    if (program.find('/') != std::string::npos) {
        found.push_back(program);
    } else {
        std::string path = "/bin:/usr/bin";  // Python's os.defpath
        if (options.env) {
            if (const auto it = options.env->find("PATH"); it != options.env->end()) path = it->second;
        } else if (const char* value = std::getenv("PATH")) {
            path = value;
        }
        for (std::size_t from = 0;;) {
            const std::size_t to = path.find(':', from);
            std::string dir = path.substr(from, to == std::string::npos ? to : to - from);
            if (!dir.empty() && dir.back() != '/') dir += '/';
            found.push_back(dir + program);
            if (to == std::string::npos) break;
            from = to + 1;
        }
    }
    // Relative paths are the child's, after its chdir; the systems differ on that, so it is
    // done here.
    if (options.cwd) {
        for (std::string& file : found) {
            if (file.empty() || file.front() != '/') file = *options.cwd + "/" + file;
        }
    }
    return found;
}

int exit_code(int status) noexcept {
    return WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status);
}

} // namespace

SubprocessError::SubprocessError(const std::string& msg) : Exception(msg.empty() ? "SubprocessError" : msg) {}

TimeoutExpired::TimeoutExpired(const std::vector<std::string>& cmd, double timeout)
    : SubprocessError(timeout_message(cmd, timeout)), cmd_(std::make_shared<const std::vector<std::string>>(cmd)),
      timeout_(timeout) {}

struct Popen::state {
    std::vector<std::string> args;
    pid_t pid = -1;
    std::optional<io::BufferedFile> pipes[3];

    // Held to reap the child, and for whatever needs it not to have been: once reaped, its pid
    // may be another process's.
    mutable std::mutex mutex;
    std::optional<int> returncode;

    void start(const PopenOptions& options);
    void reap(int flags);
    bool ended_by(std::optional<os::time_point> deadline);
    io::BufferedFile& pipe(int stream, const char* name);
};

void Popen::state::start(const PopenOptions& options) {
    if (args.empty()) throw IndexError("list index out of range");
    for (const std::string& arg : args) checked_text(arg);
    if (options.cwd) checked_text(*options.cwd);

    std::vector<std::string> environment;
    if (options.env) {
        for (const auto& [name, value] : *options.env) {
            if (name.find('=') != std::string::npos) throw ValueError("illegal environment variable name");
            environment.push_back(checked_text(name + "=" + value));
        }
    }

    std::vector<int> pass_fds = options.pass_fds;
    std::sort(pass_fds.begin(), pass_fds.end());
    pass_fds.erase(std::unique(pass_fds.begin(), pass_fds.end()), pass_fds.end());
    for (const int fd : pass_fds) {
        if (fd < 0) throw ValueError("bad value(s) in fds_to_keep");
        if (::fcntl(fd, F_GETFD) < 0) os::raise_os_error(errno);
    }
    const bool close_fds = options.close_fds || !pass_fds.empty();

    // What becomes the child's 0, 1 and 2 (-1: this process's), and our ends of the pipes.
    descriptor child_ends[3];
    descriptor our_ends[3];
    const std::optional<int> streams[3] = {options.stdin_, options.stdout_, options.stderr_};
    for (int i = 0; i < 3; ++i) {
        if (!streams[i]) continue;
        const int stream = *streams[i];
        if (stream == PIPE) {
            const auto [read_end, write_end] = os::make_pipe();
            descriptor reading(read_end);
            descriptor writing(write_end);
            descriptor& child_end = i == 0 ? reading : writing;
            our_ends[i] = std::move(i == 0 ? writing : reading);
            child_ends[i] = child_end.get() > 2 ? std::move(child_end) : copy_above_stdio(child_end.get());
        } else if (stream == DEVNULL) {
            const descriptor null(::open("/dev/null", O_RDWR | O_CLOEXEC));
            if (null.get() < 0) os::raise_os_error(errno);
            child_ends[i] = copy_above_stdio(null.get());
        } else if (stream == STDOUT) {
            if (i != 2) throw ValueError("STDOUT can only be used for stderr");
            child_ends[i] = copy_above_stdio(child_ends[1].get() >= 0 ? child_ends[1].get() : 1);
        } else {
            child_ends[i] = copy_above_stdio(stream);
        }
    }

    file_actions actions;
    if (options.cwd) add_chdir(actions, options.cwd->c_str());
    for (int i = 0; i < 3; ++i) {
        if (child_ends[i].get() >= 0) {
            check(posix_spawn_file_actions_adddup2(&actions.actions, child_ends[i].get(), i));
        }
#if defined(__APPLE__)
        else if (close_fds && ::fcntl(i, F_GETFD) >= 0) {
            check(posix_spawn_file_actions_addinherit_np(&actions.actions, i));
        }
#endif
    }
    short flags = POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK;
#if defined(__APPLE__)
    for (const int fd : pass_fds) {
        if (fd > 2) check(posix_spawn_file_actions_addinherit_np(&actions.actions, fd));
    }
    if (close_fds) flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
    if (close_fds) {
        int next = 3;
        for (const int fd : pass_fds) {
            if (fd < 3) continue;
            for (; next < fd; ++next) check(posix_spawn_file_actions_addclose(&actions.actions, next));
            // Onto itself: clears close-on-exec in the child.
            check(posix_spawn_file_actions_adddup2(&actions.actions, fd, fd));
            next = fd + 1;
        }
        check(posix_spawn_file_actions_addclosefrom_np(&actions.actions, next));
    }
#endif

    // The signals Python ignores and gives back to the child (restore_signals), and none
    // blocked: a server's threads often block signals, and the child of one would not notice
    // terminate().
    spawn_attributes attributes;
    sigset_t signals;
    sigemptyset(&signals);
    check(posix_spawnattr_setsigmask(&attributes.attributes, &signals));
    sigaddset(&signals, SIGPIPE);
    sigaddset(&signals, SIGXFSZ);
    check(posix_spawnattr_setsigdefault(&attributes.attributes, &signals));
    check(posix_spawnattr_setflags(&attributes.attributes, flags));

    const std::vector<char*> argv = pointers(args);
    const std::vector<char*> envp = pointers(environment);
    int error = ENOENT;
    bool started = false;
    // As os.execvpe: the first that starts; if none does, the first error that is not of a
    // file that is not there.
    for (const std::string& file : candidates(args[0], options)) {
        const int err = ::posix_spawn(&pid, file.c_str(), &actions.actions, &attributes.attributes, argv.data(),
            options.env ? envp.data() : process_environment());
        if (err == 0) {
            started = true;
            break;
        }
        if (error == ENOENT || error == ENOTDIR) error = err;
    }
    if (!started) {
        pid = -1;
        // posix_spawn does not say whether it was the chdir that failed.
        if (options.cwd) {
            struct stat info;
            if (::stat(options.cwd->c_str(), &info) != 0) os::raise_os_error(errno, &*options.cwd);
            if (!S_ISDIR(info.st_mode)) os::raise_os_error(ENOTDIR, &*options.cwd);
            if (::access(options.cwd->c_str(), X_OK) != 0) os::raise_os_error(errno, &*options.cwd);
        }
        os::raise_os_error(error, &args[0]);
    }

    for (int i = 0; i < 3; ++i) {
        if (our_ends[i].get() < 0) continue;
        pipes[i].emplace(io::open_binary(our_ends[i].get(), i == 0 ? "wb" : "rb"));
        our_ends[i].release();
    }
    if (pipes[0]) os::prevent_sigpipe(*pipes[0]);
}

// Reaps the child if it has ended (or, with flags 0, when it does). Needs the mutex.
void Popen::state::reap(int flags) {
    if (returncode) return;
    int status = 0;
    pid_t got;
    do {
        got = ::waitpid(pid, &status, flags);
    } while (got < 0 && errno == EINTR);
    if (got == pid) {
        returncode = exit_code(status);
    } else if (got < 0) {
        // Someone else reaped it (or SIGCHLD is ignored): the status is lost, and Python says 0.
        if (errno != ECHILD) os::raise_os_error(errno);
        returncode = 0;
    }
}

// Sleeps until the child ends or the deadline passes, and reaps it; false if it still runs.
bool Popen::state::ended_by(std::optional<os::time_point> deadline) {
    descriptor watch;
    {
        // Registered while the pid is certainly the child's; from then on the kernel follows
        // the process, not the number, so another thread may reap it.
        const std::lock_guard lock(mutex);
        reap(WNOHANG);
        if (returncode) return true;
#if defined(__APPLE__)
        watch = descriptor(::kqueue());
        if (watch.get() < 0) os::raise_os_error(errno);
        os::set_cloexec(watch.get());
        struct kevent change;
        EV_SET(&change, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
        if (::kevent(watch.get(), &change, 1, nullptr, 0, nullptr) != 0) {
            if (errno != ESRCH) os::raise_os_error(errno);
            reap(0);  // it is ending: too late to watch, but there to reap in a moment
            return true;
        }
#else
        watch = descriptor(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));  // close-on-exec
        if (watch.get() < 0) os::raise_os_error(errno);
#endif
    }
    pollfd fd{watch.get(), POLLIN, 0};  // a kqueue is ready when it has an event
    if (os::poll_until(&fd, 1, deadline) == 0) return false;
    const std::lock_guard lock(mutex);
    reap(0);
    return true;
}

io::BufferedFile& Popen::state::pipe(int stream, const char* name) {
    if (!pipes[stream]) throw AttributeError(std::string(name) + " is None: it was not given as PIPE");
    return *pipes[stream];
}

Popen::Popen(std::vector<std::string> args, PopenOptions options) : state_(std::make_unique<state>()) {
    state_->args = std::move(args);
    state_->start(options);
}

Popen::Popen(Popen&& other) noexcept = default;
Popen& Popen::operator=(Popen&& other) noexcept = default;
Popen::~Popen() = default;

const std::vector<std::string>& Popen::args() const noexcept { return state_->args; }
pid_t Popen::pid() const noexcept { return state_->pid; }

std::optional<int> Popen::returncode() const {
    const std::lock_guard lock(state_->mutex);
    return state_->returncode;
}

std::optional<int> Popen::poll() {
    const std::lock_guard lock(state_->mutex);
    state_->reap(WNOHANG);
    return state_->returncode;
}

int Popen::wait(std::optional<double> timeout) {
    if (!state_->ended_by(os::deadline_after(timeout))) throw TimeoutExpired(state_->args, *timeout);
    return *returncode();
}

void Popen::send_signal(int signal) {
    const std::lock_guard lock(state_->mutex);
    state_->reap(WNOHANG);
    if (state_->returncode) return;
    // Not yet reaped, so the pid is still the child's. It may be a zombie by now: no error.
    if (::kill(state_->pid, signal) != 0 && errno != ESRCH) os::raise_os_error(errno);
}

void Popen::terminate() { send_signal(SIGTERM); }
void Popen::kill() { send_signal(SIGKILL); }

io::BufferedFile& Popen::stdin_() { return state_->pipe(0, "stdin"); }
io::BufferedFile& Popen::stdout_() { return state_->pipe(1, "stdout"); }
io::BufferedFile& Popen::stderr_() { return state_->pipe(2, "stderr"); }

void Popen::__exit__() {
    // Python closes stdout and stderr, then stdin (whose flush may fail), and waits even so.
    if (state_->pipes[1]) state_->pipes[1]->close();
    if (state_->pipes[2]) state_->pipes[2]->close();
    try {
        if (state_->pipes[0]) state_->pipes[0]->close();
    } catch (...) {
        wait();
        throw;
    }
    wait();
}

} // namespace pyish::subprocess
