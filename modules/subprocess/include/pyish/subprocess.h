#pragma once

// Python's subprocess: Popen starts a program and follows it.
//
//     subprocess::Popen p({"grep", "-c", "x"}, {.stdin_ = subprocess::PIPE, .stdout_ = subprocess::PIPE});
//     p.stdin_().write(Bytes(std::string("x\ny\nx\n")));
//     p.stdin_().close();
//     Bytes count = p.stdout_().read();   // b"2\n"
//     int code = p.wait();                // 0
//
// Programs start with posix_spawn, never with a fork that runs code of this process, so it is
// safe while other threads run. A child inherits stdin, stdout, stderr and the descriptors in
// pass_fds, and no others (Python's close_fds, on by default there too).
//
// A Popen may be used from many threads. (Moving or destroying it is not such a use.)
//
// stdin, stdout and stderr are C macros, so those names end in _, as sys::stdin_ does.

#include <pyish.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <sys/types.h>

namespace pyish::subprocess {

inline constexpr int PIPE = -1;     // a new pipe to or from the child
inline constexpr int STDOUT = -2;   // for stderr_: where stdout goes
inline constexpr int DEVNULL = -3;  // /dev/null

class SubprocessError : public Exception {
public:
    explicit SubprocessError(const std::string& msg = "");
};

// Popen::wait's timeout passed; the child runs on.
class TimeoutExpired : public SubprocessError {
public:
    TimeoutExpired(const std::vector<std::string>& cmd, double timeout);
    [[nodiscard]] const std::vector<std::string>& cmd() const noexcept { return *cmd_; }
    [[nodiscard]] double timeout() const noexcept { return timeout_; }

private:
    std::shared_ptr<const std::vector<std::string>> cmd_;  // shared: copying an exception must not throw
    double timeout_;
};

struct PopenOptions {
    // PIPE, DEVNULL, a descriptor (a file's fileno()), or STDOUT for stderr_; if not given, the
    // child has this process's.
    std::optional<int> stdin_ = std::nullopt;
    std::optional<int> stdout_ = std::nullopt;
    std::optional<int> stderr_ = std::nullopt;
    // All of the child's environment; if not given, this process's.
    std::optional<std::map<std::string, std::string>> env = std::nullopt;
    // Where the child runs. A relative path to the program is taken from there, as in Python.
    std::optional<std::string> cwd = std::nullopt;
    // Whether the child is kept from inheriting descriptors that are not close-on-exec.
    bool close_fds = true;
    // Descriptors the child inherits, under the same numbers. Makes close_fds true, as in Python.
    std::vector<int> pass_fds = {};
};

class Popen {
public:
    // Starts args[0], looked for in PATH (env's, if given) unless it has a '/'. Raises
    // FileNotFoundError, PermissionError, ... if it cannot be started.
    explicit Popen(std::vector<std::string> args, PopenOptions options = {});
    Popen(Popen&& other) noexcept;
    Popen& operator=(Popen&& other) noexcept;
    // Closes the pipes, and leaves the child running. One never waited for stays a zombie once
    // it ends, until this process ends: call wait().
    ~Popen();

    [[nodiscard]] const std::vector<std::string>& args() const noexcept;
    [[nodiscard]] pid_t pid() const noexcept;
    // As of the last poll() or wait(): the exit status, or -N if signal N killed the child;
    // nullopt (Python's None) if it was still running.
    [[nodiscard]] std::optional<int> returncode() const;

    // returncode(), as of now.
    std::optional<int> poll();
    // Waits for the child to end; raises TimeoutExpired if timeout seconds pass first.
    int wait(std::optional<double> timeout = std::nullopt);

    // Nothing if the child is known to have ended.
    void send_signal(int signal);
    void terminate();  // SIGTERM
    void kill();       // SIGKILL

    // This process's ends of the pipes, for the streams that were PIPE; AttributeError for the
    // others (they are None in Python).
    io::BufferedFile& stdin_();
    io::BufferedFile& stdout_();
    io::BufferedFile& stderr_();

    Popen& __enter__() noexcept { return *this; }
    // Closes the pipes and waits, as leaving Python's `with Popen(...)` does.
    void __exit__();

private:
    struct state;
    std::unique_ptr<state> state_;
};

} // namespace pyish::subprocess
