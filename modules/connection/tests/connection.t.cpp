// pyish's multiprocessing.connection: the checks of arguments, threads, and peers that go.
#include <pyish/multiprocessing/connection.h>
#ifdef PYISH_TEST_SUBPROCESS
#include <pyish/subprocess.h>
#endif

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace pyish {
namespace {

using multiprocessing::BufferTooShort;
using multiprocessing::Pipe;
using multiprocessing::connection::Client;
using multiprocessing::connection::Connection;
using multiprocessing::connection::Listener;
using multiprocessing::connection::wait;

std::string program;  // this test program, which is also its helper

double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string text(const Bytes& b) { return std::string(b.data().begin(), b.data().end()); }

template<typename Error, typename Fn>
void expect_raises(const std::string& message, Fn&& fn) {
    try {
        fn();
        ADD_FAILURE() << "expected: " << message;
    } catch (const Error& e) {
        EXPECT_EQ(e.what(), message);
    }
}

TEST(ConnectionTest, MessagesKeepTheirBounds) {
    auto [a, b] = Pipe();
    a.send_bytes("one");
    a.send_bytes("");
    a.send_bytes(Bytes{0, 255});
    a.send_bytes(ByteArray{1, 2, 3}, 1);
    a.send_bytes(std::vector<std::uint8_t>{'a', 'b', 'c', 'd'}, 1, 2);
    EXPECT_EQ(text(b.recv_bytes()), "one");
    EXPECT_EQ(b.recv_bytes().size(), 0u);
    EXPECT_EQ(b.recv_bytes(), (Bytes{0, 255}));
    EXPECT_EQ(b.recv_bytes(), (Bytes{2, 3}));
    EXPECT_EQ(text(b.recv_bytes(2)), "bc");
    b.send_bytes("back");
    EXPECT_EQ(text(a.recv_bytes()), "back");
    EXPECT_NE(::fcntl(a.fileno(), F_GETFD) & FD_CLOEXEC, 0);
}

TEST(ConnectionTest, ArgumentsAreCheckedAsInPython) {
    auto [a, b] = Pipe();
    expect_raises<ValueError>("offset is negative", [&] { a.send_bytes("abc", -1); });
    expect_raises<ValueError>("buffer length < offset", [&] { a.send_bytes("abc", 4); });
    expect_raises<ValueError>("size is negative", [&] { a.send_bytes("abc", 0, -1); });
    expect_raises<ValueError>("buffer length < offset + size", [&] { a.send_bytes("abc", 2, 2); });
    expect_raises<ValueError>("negative maxlength", [&] { b.recv_bytes(-1); });
    std::vector<std::uint8_t> buf(4);
    expect_raises<ValueError>("negative offset", [&] { b.recv_bytes_into(buf, -1); });
    expect_raises<ValueError>("offset too large", [&] { b.recv_bytes_into(buf, 5); });
    expect_raises<ValueError>("invalid handle", [] { Connection c(-1); });
    expect_raises<ValueError>("at least one of `readable` and `writable` must be True", [] { Connection c(0, false, false); });
    EXPECT_THROW(Connection(987), OSError);
    EXPECT_FALSE(b.poll());  // none of them sent anything
}

TEST(ConnectionTest, OneWayPipe) {
    auto [r, w] = Pipe(false);
    EXPECT_TRUE(r.readable() && !r.writable() && !w.readable() && w.writable());
    w.send_bytes("x");
    EXPECT_EQ(text(r.recv_bytes()), "x");
    expect_raises<OSError>("connection is read-only", [&, &r = r] { r.send_bytes("x"); });
    expect_raises<OSError>("connection is write-only", [&, &w = w] { w.recv_bytes(); });
    expect_raises<OSError>("connection is write-only", [&, &w = w] { w.poll(); });
    r.close();
    EXPECT_THROW(w.send_bytes("x"), BrokenPipeError);  // and not SIGPIPE
}

TEST(ConnectionTest, ReceivesIntoABuffer) {
    auto [a, b] = Pipe();
    std::vector<std::uint8_t> buf(5, '.');
    a.send_bytes("abc");
    EXPECT_EQ(b.recv_bytes_into(buf, 1), 3u);
    EXPECT_EQ(std::string(buf.begin(), buf.end()), ".abc.");
    a.send_bytes("too long");
    a.send_bytes("next");
    try {
        b.recv_bytes_into(buf);
        ADD_FAILURE() << "expected BufferTooShort";
    } catch (const BufferTooShort& e) {
        EXPECT_EQ(text(e.message()), "too long");
    }
    EXPECT_EQ(b.recv_bytes_into(buf), 4u);
}

TEST(ConnectionTest, TooLongAMessageEndsReading) {
    auto [a, b] = Pipe();
    a.send_bytes("12345");
    expect_raises<OSError>("bad message length", [&, &b = b] { b.recv_bytes(4); });
    expect_raises<OSError>("connection is write-only", [&, &b = b] { b.recv_bytes(); });
    b.send_bytes("still sends");
    EXPECT_EQ(text(a.recv_bytes()), "still sends");

    auto [r, w] = Pipe(false);
    w.send_bytes("12345");
    EXPECT_THROW(r.recv_bytes(4), OSError);
    EXPECT_TRUE(r.closed());
}

TEST(ConnectionTest, ClosedConnections) {
    auto [a, b] = Pipe();
    a.send_bytes("last");
    a.close();
    a.close();
    EXPECT_TRUE(a.closed());
    expect_raises<OSError>("handle is closed", [&, &a = a] { a.send_bytes("x"); });
    expect_raises<OSError>("handle is closed", [&, &a = a] { (void)a.fileno(); });
    expect_raises<OSError>("handle is closed", [&, &a = a] { wait({&a}); });
    EXPECT_TRUE(b.poll());
    EXPECT_EQ(text(b.recv_bytes()), "last");
    EXPECT_TRUE(b.poll(std::nullopt));  // the end is something to receive
    EXPECT_THROW(b.recv_bytes(), EOFError);
    EXPECT_THROW(b.send_bytes("x"), BrokenPipeError);
    Connection moved = std::move(b);
    EXPECT_TRUE(b.closed());
    EXPECT_FALSE(moved.closed());
}

TEST(ConnectionTest, PollAndWaitTakeTheirTime) {
    auto [a, b] = Pipe();
    auto [c, d] = Pipe();
    double start = now();
    EXPECT_FALSE(b.poll(0.05));
    EXPECT_TRUE(wait({&b, &d}, 0.05).empty());
    EXPECT_GE(now() - start, 0.1);
    EXPECT_TRUE(wait({&b, &d}, -1).empty());
    std::thread later([&, &c = c] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        c.send_bytes("x");
    });
    EXPECT_EQ(wait({&b, &d}), (std::vector<Connection*>{&d}));
    later.join();
    a.close();
    EXPECT_EQ(wait({&d, &b}, 5), (std::vector<Connection*>{&d, &b}));
}

TEST(ConnectionTest, ManyConnectionsAtOnce) {
    std::vector<std::pair<Connection, Connection>> pipes;
    std::vector<Connection*> ends;
    for (int i = 0; i < 100; ++i) pipes.push_back(Pipe());
    for (auto& p : pipes) ends.push_back(&p.second);
    pipes[7].first.send_bytes("x");
    pipes[93].first.close();
    EXPECT_EQ(wait(ends), (std::vector<Connection*>{ends[7], ends[93]}));
}

TEST(ConnectionTest, MessagesOfManyThreadsDoNotMix) {
    auto [a, b] = Pipe();
    constexpr int senders = 6, each = 400;
    std::vector<std::thread> threads;
    for (int t = 0; t < senders; ++t) {
        threads.emplace_back([&, &a = a, t] {
            for (int i = 0; i < each; ++i) a.send_bytes(std::string(static_cast<std::size_t>(i * 37 % 20000 + 1), static_cast<char>('a' + t)));
        });
    }
    std::atomic<int> whole = 0;
    std::atomic<int> left = senders * each;
    for (int t = 0; t < 3; ++t) {
        threads.emplace_back([&, &b = b] {
            while (left-- > 0) {
                const std::string message = text(b.recv_bytes());
                if (message.find_first_not_of(message[0]) == std::string::npos) ++whole;
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(whole, senders * each);
}

TEST(ConnectionTest, CloseWhileAnotherThreadReceives) {
    for (int round = 0; round < 200; ++round) {
        auto [a, b] = Pipe();
        std::atomic<bool> failed = false;
        std::thread receiver([&, &b = b] {
            try {
                b.recv_bytes();
                b.recv_bytes();
                failed = true;
            } catch (const OSError& e) {  // closed here before the second
                failed = std::string(e.what()) != "handle is closed";
            } catch (const EOFError&) {
            }
        });
        if (round % 2) std::this_thread::sleep_for(std::chrono::microseconds(50));
        b.close();
        try {
            a.send_bytes("x");  // the receiver, if it was waiting, still gets it
        } catch (const BrokenPipeError&) {
        }
        a.close();
        receiver.join();
        EXPECT_FALSE(failed);
    }
}

bool exists(const std::string& path) {
    struct stat info;
    return ::lstat(path.c_str(), &info) == 0;
}

TEST(ListenerTest, ManyClientsAndThreads) {
    Listener listener(std::nullopt, 64);
    std::vector<std::thread> threads;
    std::atomic<int> closed = 0;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            try {
                for (;;) {
                    Connection conn = listener.accept();
                    conn.send_bytes(conn.recv_bytes());
                }
            } catch (const OSError& e) {
                if (std::string(e.what()) == "listener is closed") ++closed;
            }
        });
    }
    std::atomic<int> good = 0;
    std::vector<std::thread> clients;
    for (int t = 0; t < 8; ++t) {
        clients.emplace_back([&, t] {
            for (int i = 0; i < 100; ++i) {
                Connection conn = Client(listener.address());
                const std::string message = std::to_string(t * 1000 + i);
                conn.send_bytes(message);
                if (text(conn.recv_bytes()) == message) ++good;
            }
        });
    }
    for (auto& t : clients) t.join();
    EXPECT_EQ(good, 800);
    listener.close();  // wakes the threads in accept()
    for (auto& t : threads) t.join();
    EXPECT_EQ(closed, 4);
    EXPECT_FALSE(exists(listener.address()));
    EXPECT_FALSE(exists(listener.address().substr(0, listener.address().rfind('/'))));  // its directory
    expect_raises<OSError>("listener is closed", [&] { listener.accept(); });
    EXPECT_THROW(Client(listener.address()), FileNotFoundError);
}

TEST(ListenerTest, RemovesOnlyItsOwnFile) {
    const std::string path = "/tmp/pyish_listener_" + std::to_string(::getpid());
    std::optional<Listener> first(std::in_place, path);
    EXPECT_THROW(Listener{path}, OSError);
    EXPECT_TRUE(exists(path));  // the one that failed left it
    ::unlink(path.c_str());
    Listener second(path);
    first.reset();
    EXPECT_TRUE(exists(path));
    Listener moved = std::move(second);
    EXPECT_TRUE(exists(path));
    moved = Listener();
    EXPECT_FALSE(exists(path));
    EXPECT_THROW(Listener("/no/such/directory/socket"), FileNotFoundError);
    EXPECT_THROW(Listener(""), ValueError);
}

TEST(ListenerTest, ConnectionsOutliveIt) {
    std::optional<Listener> listener(std::in_place);
    Connection client = Client(listener->address());
    Connection server = listener->accept();
    listener.reset();
    client.send_bytes(std::string(1000, 'x'));
    EXPECT_EQ(server.recv_bytes().size(), 1000u);
    EXPECT_NE(::fcntl(server.fileno(), F_GETFD) & FD_CLOEXEC, 0);
    EXPECT_EQ(::fcntl(server.fileno(), F_GETFL) & O_NONBLOCK, 0);
    client.close();
    EXPECT_THROW(server.recv_bytes(), EOFError);
}

#ifdef PYISH_TEST_SUBPROCESS

struct Helper {
    Connection conn;
    subprocess::Popen process;
};

Helper start(const std::string& mode) {
    auto [ours, theirs] = Pipe();
    subprocess::Popen p({program, "--helper", mode, std::to_string(theirs.fileno())}, {.pass_fds = {theirs.fileno()}});
    theirs.close();
    return {std::move(ours), std::move(p)};
}

TEST(ConnectionTest, HelperKilledWhileIdle) {
    std::vector<Helper> others;  // must not keep the connection of the first open
    Helper h = start("echo");
    for (int i = 0; i < 3; ++i) others.push_back(start("echo"));
    h.conn.send_bytes("page 1");
    EXPECT_EQ(text(h.conn.recv_bytes()), "page 1");
    h.process.kill();
    const double start_time = now();
    EXPECT_THROW(h.conn.recv_bytes(), EOFError);
    EXPECT_LT(now() - start_time, 2);
    EXPECT_THROW(h.conn.send_bytes("page 2"), BrokenPipeError);
    EXPECT_EQ(h.process.wait(10), -9);
    for (Helper& other : others) {
        other.conn.send_bytes("x");
        EXPECT_EQ(text(other.conn.recv_bytes()), "x");
        other.conn.close();  // the end of its work: it leaves
        EXPECT_EQ(other.process.wait(10), 0);
    }
}

TEST(ConnectionTest, HelperKilledWithRequestsUnread) {
    Helper h = start("deaf");
    EXPECT_EQ(text(h.conn.recv_bytes()), "ready");
    h.conn.send_bytes("never read");
    h.process.kill();
    // EOFError, or ConnectionResetError on Linux.
    bool gone = false;
    try {
        h.conn.recv_bytes();
    } catch (const EOFError&) {
        gone = true;
    } catch (const ConnectionResetError&) {
        gone = true;
    }
    EXPECT_TRUE(gone);
    h.process.wait(10);
}

TEST(ConnectionTest, HelperDiesWithinAMessage) {
    Helper h = start("half");
    expect_raises<OSError>("got end of file during message", [&] { h.conn.recv_bytes(); });
    EXPECT_EQ(h.process.wait(10), 0);
}

int helper(const std::string& mode, int fd) {
    if (mode == "half") return ::write(fd, "\0\0\0\7abc", 7) == 7 ? 0 : 1;
    Connection conn(fd);
    if (mode == "deaf") {
        conn.send_bytes("ready");
        for (;;) ::pause();
    }
    try {
        for (;;) conn.send_bytes(conn.recv_bytes());
    } catch (const EOFError&) {
        return 0;
    }
}

#endif

} // namespace
} // namespace pyish

int main(int argc, char** argv) {
#ifdef PYISH_TEST_SUBPROCESS
    if (argc == 4 && std::string(argv[1]) == "--helper") return pyish::helper(argv[2], std::atoi(argv[3]));
#endif
    pyish::program = argv[0];
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
