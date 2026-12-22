// pyish's subprocess: what check_subprocess.py cannot compare with Python (descriptors,
// signals, threads, time).
#include <pyish/subprocess.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace pyish {
namespace {

using subprocess::DEVNULL;
using subprocess::PIPE;
using subprocess::Popen;
using subprocess::STDOUT;

double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string text(io::BufferedFile& f) {
    const Bytes data = f.read();
    return std::string(data.data().begin(), data.data().end());
}

// Prints which of the descriptors given as arguments are open in the child.
Popen show_open(const std::vector<int>& fds, subprocess::PopenOptions options) {
    std::vector<std::string> args{"sh", "-c", "for fd; do if : <&$fd; then echo $fd; fi; done 2>/dev/null", "sh"};
    for (const int fd : fds) args.push_back(std::to_string(fd));
    options.stdout_ = PIPE;
    return Popen(args, options);
}

TEST(SubprocessTest, PipesCarryBothWays) {
    Popen p({"cat"}, {.stdin_ = PIPE, .stdout_ = PIPE});
    EXPECT_GT(p.pid(), 0);
    EXPECT_EQ(p.poll(), std::nullopt);
    EXPECT_EQ(p.returncode(), std::nullopt);
    p.stdin_().write(Bytes(std::string("hello")));
    p.stdin_().close();
    EXPECT_EQ(text(p.stdout_()), "hello");
    EXPECT_EQ(p.wait(), 0);
    EXPECT_EQ(p.returncode(), 0);
    EXPECT_EQ(p.poll(), 0);
    EXPECT_EQ(p.wait(0), 0);
    EXPECT_THROW(p.stderr_(), AttributeError);
}

// sh reads only single-digit descriptors: these stay below 10 in a test binary run alone.
TEST(SubprocessTest, OnlyPassedDescriptorsAreInherited) {
    const int kept = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int other = ::open("/dev/null", O_RDONLY);  // inheritable
    const int last = ::open("/dev/null", O_RDONLY);
    ASSERT_LT(last, 10);
    const std::vector<int> all{kept, other, last};
    const auto line = [](int fd) { return std::to_string(fd) + "\n"; };

    Popen none = show_open(all, {});
    EXPECT_EQ(text(none.stdout_()), "");
    Popen two = show_open(all, {.pass_fds = {last, kept, last}});
    EXPECT_EQ(text(two.stdout_()), line(kept) + line(last));
    Popen open = show_open(all, {.close_fds = false});
    EXPECT_EQ(text(open.stdout_()), line(other) + line(last));
    Popen passed = show_open(all, {.close_fds = false, .pass_fds = {kept}});  // closes the others
    EXPECT_EQ(text(passed.stdout_()), line(kept));
    // In this process they are as they were.
    EXPECT_EQ(::fcntl(kept, F_GETFD), FD_CLOEXEC);
    EXPECT_EQ(::fcntl(other, F_GETFD), 0);
    none.wait(), two.wait(), open.wait(), passed.wait();
    ::close(kept), ::close(other), ::close(last);

    EXPECT_THROW(Popen({"true"}, {.pass_fds = {-1}}), ValueError);
    EXPECT_THROW(Popen({"true"}, {.pass_fds = {987}}), OSError);
}

TEST(SubprocessTest, StreamsMayBeExchanged) {
    Popen outer({"sh", "-c", "echo out; echo err >&2"}, {.stdout_ = PIPE, .stderr_ = PIPE});
    EXPECT_EQ(text(outer.stdout_()), "out\n");
    EXPECT_EQ(text(outer.stderr_()), "err\n");
    outer.wait();

    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    const int saved[2] = {::dup(1), ::dup(2)};
    std::fflush(stdout);
    ::dup2(fds[1], 1);  // this process's stdout is the pipe, and becomes the child's stderr
    std::optional<Popen> p;
    p.emplace(std::vector<std::string>{"sh", "-c", "echo out; echo err >&2"}, subprocess::PopenOptions{.stdout_ = 2, .stderr_ = 1});
    ::dup2(saved[0], 1);
    p->wait();
    ::close(fds[1]), ::close(saved[0]), ::close(saved[1]);
    auto f = open<Bytes>(fds[0], "rb");
    EXPECT_EQ(text(f), "err\n");
}

TEST(SubprocessTest, WorksWithStandardStreamsClosed) {
    // The new pipes get the numbers 0, 1 and 2, which the child's streams write over.
    const pid_t child = ::fork();
    if (child == 0) {
        ::close(0), ::close(1), ::close(2);
        int ok = 1;
        try {
            Popen p({"sh", "-c", "read x; echo out$x; echo err >&2"}, {.stdin_ = PIPE, .stdout_ = PIPE, .stderr_ = PIPE});
            p.stdin_().write(Bytes(std::string("1\n")));
            p.stdin_().close();
            if (text(p.stdout_()) == "out1\n" && text(p.stderr_()) == "err\n" && p.wait() == 0) ok = 0;
        } catch (...) {
            ok = 2;
        }
        ::_exit(ok);
    }
    int status = 0;
    ::waitpid(child, &status, 0);
    EXPECT_EQ(status, 0);
}

TEST(SubprocessTest, WaitTimesOutAndWakesPromptly) {
    Popen p({"sleep", "0.3"});
    const double start = now();
    try {
        p.wait(0.05);
        ADD_FAILURE() << "expected TimeoutExpired";
    } catch (const subprocess::TimeoutExpired& e) {
        EXPECT_EQ(e.timeout(), 0.05);
        EXPECT_EQ(e.cmd(), (std::vector<std::string>{"sleep", "0.3"}));
    }
    EXPECT_LT(now() - start, 0.25);
    EXPECT_THROW(p.wait(0), subprocess::TimeoutExpired);
    EXPECT_THROW(p.wait(-1), subprocess::TimeoutExpired);
    EXPECT_EQ(p.wait(30), 0);
    EXPECT_LT(now() - start, 5);

    Popen q({"sleep", "30"});
    q.terminate();
    EXPECT_EQ(q.wait(10), -SIGTERM);
    q.kill();  // ended: nothing
    Popen r({"sleep", "30"});
    r.kill();
    EXPECT_EQ(r.wait(), -SIGKILL);
}

TEST(SubprocessTest, ChildHasDefaultSignals) {
    // Blocked and ignored signals of this thread and process are not the child's.
    sigset_t all, before;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &before);
    auto* const pipe_before = std::signal(SIGPIPE, SIG_IGN);
    Popen p({"sleep", "30"});
    Popen q({"sh", "-c", "kill -PIPE $$; exit 3"});
    std::signal(SIGPIPE, pipe_before);
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    p.terminate();
    EXPECT_EQ(p.wait(10), -SIGTERM);
    EXPECT_EQ(q.wait(10), -SIGPIPE);
}

TEST(SubprocessTest, WritingToAChildThatEndedIsAnError) {
    Popen p({"true"}, {.stdin_ = PIPE});
    p.wait();
    p.stdin_().write(Bytes(std::string("lost")));
    EXPECT_THROW(p.stdin_().flush(), BrokenPipeError);  // and not SIGPIPE
}

TEST(SubprocessTest, ExitClosesAndWaits) {
    Popen p({"cat"}, {.stdin_ = PIPE, .stdout_ = DEVNULL});
    p.__enter__().stdin_().write(Bytes(std::string("x")));
    p.__exit__();
    EXPECT_TRUE(p.stdin_().closed());
    EXPECT_EQ(p.returncode(), 0);
}

TEST(SubprocessTest, ReapedElsewhereIsZero) {
    Popen p({"sh", "-c", "exit 5"});
    ::waitpid(p.pid(), nullptr, 0);
    EXPECT_EQ(p.wait(), 0);  // as Python's
}

TEST(SubprocessTest, ManyThreadsWaitForOneChild) {
    for (int round = 0; round < 20; ++round) {
        Popen p({"sleep", "0.01"});
        std::atomic<int> zeros = 0;
        std::vector<std::thread> threads;
        for (int i = 0; i < 8; ++i) {
            threads.emplace_back([&, i] {
                if (i % 4 == 3) {
                    while (!p.poll()) std::this_thread::yield();
                }
                if (p.wait(i % 2 ? std::optional<double>(30) : std::nullopt) == 0) ++zeros;
            });
        }
        for (auto& t : threads) t.join();
        EXPECT_EQ(zeros, 8);
    }
}

TEST(SubprocessTest, ManyThreadsStartChildren) {
    // Each child must see the end of its own stdin when its parent closes it: it would not if
    // another child had inherited the pipe.
    std::atomic<int> good = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 25; ++i) {
                Popen p({"cat"}, {.stdin_ = PIPE, .stdout_ = PIPE});
                const std::string sent = std::to_string(t * 1000 + i);
                p.stdin_().write(Bytes(sent));
                p.stdin_().close();
                if (text(p.stdout_()) == sent && p.wait(30) == 0) ++good;
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(good, 200);
}

} // namespace
} // namespace pyish
