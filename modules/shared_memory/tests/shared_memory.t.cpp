// pyish's multiprocessing.shared_memory: lifetimes, many blocks, and processes that die.
#include <pyish/multiprocessing/shared_memory.h>
#ifdef PYISH_TEST_HELPERS
#include <pyish/multiprocessing/reduction.h>
#include <pyish/subprocess.h>
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace pyish {
namespace {

using multiprocessing::shared_memory::SharedMemory;

std::string program;  // this test program, which is also its helper

bool exists(const std::string& name) {
    try {
        SharedMemory shm({.name = name});
        return true;
    } catch (const FileNotFoundError&) {
        return false;
    }
}

template<typename Error, typename Fn>
void expect_raises(const std::string& message, Fn&& fn) {
    try {
        fn();
        ADD_FAILURE() << "expected: " << message;
    } catch (const Error& e) {
        EXPECT_EQ(e.what(), message);
    }
}

int open_descriptors() {
    int count = 0;
    for (int fd = 0; fd < 2000; ++fd) count += ::fcntl(fd, F_GETFD) >= 0;
    return count;
}

TEST(SharedMemoryTest, TwoMappingsAreTheSameMemory) {
    SharedMemory a({.create = true, .size = 1000});
    SharedMemory b({.name = a.name()});
    EXPECT_GE(a.size(), 1000u);
    EXPECT_EQ(a.size(), b.size());
    EXPECT_EQ(a.buf().size(), a.size());
    EXPECT_TRUE(std::all_of(a.buf().begin(), a.buf().end(), [](auto byte) { return byte == 0; }));
    a.buf()[999] = 7;
    EXPECT_EQ(b.buf()[999], 7);
    EXPECT_NE(::fcntl(a.fileno(), F_GETFD) & FD_CLOEXEC, 0);
    a.unlink();
    EXPECT_FALSE(exists(a.name()));
    b.buf()[0] = 8;  // without a name, still there
    EXPECT_EQ(a.buf()[0], 8);
    EXPECT_THROW(a.unlink(), FileNotFoundError);  // once, as in Python
}

TEST(SharedMemoryTest, ClosingIsNotUnlinking) {
    std::string name;
    {
        SharedMemory shm({.create = true, .size = 1});
        name = shm.name();
        shm.close();
        shm.close();
        EXPECT_TRUE(shm.buf().empty());
        EXPECT_EQ(shm.fileno(), -1);
        EXPECT_EQ(shm.name(), name);
    }
    ASSERT_TRUE(exists(name));
    SharedMemory({.name = name}).unlink();
    EXPECT_FALSE(exists(name));
}

TEST(SharedMemoryTest, Moves) {
    SharedMemory a({.create = true, .size = 1});
    a.unlink();
    a.buf()[0] = 1;
    SharedMemory b = std::move(a);
    EXPECT_TRUE(a.buf().empty());
    a.unlink();  // it has no name: nothing
    EXPECT_EQ(b.buf()[0], 1);
    SharedMemory c({.create = true, .size = 1});
    c.unlink();
    c = std::move(b);
    EXPECT_EQ(c.buf()[0], 1);
}

TEST(SharedMemoryTest, Mistakes) {
    const int before = open_descriptors();
    expect_raises<ValueError>("'size' must be a positive integer", [] { SharedMemory({.create = true, .size = -1}); });
    expect_raises<ValueError>("'size' must be a positive number different from zero", [] { SharedMemory({.create = true}); });
    expect_raises<ValueError>("'name' can only be None if create=True", [] { SharedMemory({.size = 5}); });
    EXPECT_THROW(SharedMemory({.name = std::string("a\0b", 3)}), ValueError);
    EXPECT_THROW(SharedMemory::from_fd(-1), ValueError);
    EXPECT_THROW(SharedMemory::from_fd(::open("/dev/null", O_RDWR)), ValueError);  // and closes it
    // More than there is: an error now, and no name left behind.
    const std::string name = "pyish_big_" + std::to_string(::getpid());
    EXPECT_THROW(SharedMemory({.name = name, .create = true, .size = std::int64_t{1} << 62}), OSError);
    EXPECT_FALSE(exists(name));
    EXPECT_EQ(open_descriptors(), before);
}

TEST(SharedMemoryTest, HundredsAtOnce) {
    rlimit limit;
    ::getrlimit(RLIMIT_NOFILE, &limit);
    if (limit.rlim_cur < 1000) {
        limit.rlim_cur = std::min<rlim_t>(limit.rlim_max, 1000);
        ::setrlimit(RLIMIT_NOFILE, &limit);
    }
    const int before = open_descriptors();
    {
        std::vector<SharedMemory> blocks;
        for (int i = 0; i < 500; ++i) {
            blocks.push_back(SharedMemory({.create = true, .size = 100000}));
            blocks.back().unlink();
            blocks.back().buf()[99999] = static_cast<std::uint8_t>(i);
        }
        for (int i = 0; i < 500; ++i) EXPECT_EQ(blocks[static_cast<std::size_t>(i)].buf()[99999], static_cast<std::uint8_t>(i));
    }
    EXPECT_EQ(open_descriptors(), before);
}

TEST(SharedMemoryTest, ManyThreadsCreate) {
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([t] {
            for (int i = 0; i < 100; ++i) {
                SharedMemory shm({.create = true, .size = 5000});
                SharedMemory same({.name = shm.name()});
                shm.unlink();
                shm.buf()[4999] = static_cast<std::uint8_t>(t);
                EXPECT_EQ(same.buf()[4999], t);
            }
        });
    }
    for (auto& t : threads) t.join();
}

#ifdef PYISH_TEST_HELPERS

using multiprocessing::Pipe;
using multiprocessing::connection::Connection;
using multiprocessing::reduction::recv_handle;
using multiprocessing::reduction::send_handle;

std::string text(const Bytes& b) { return std::string(b.data().begin(), b.data().end()); }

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

TEST(SharedMemoryTest, HelperFillsABlockWithoutAName) {
    Helper h = start("fill");
    for (int i = 1; i <= 20; ++i) {
        SharedMemory shm({.create = true, .size = 3 << 20});
        shm.unlink();
        h.conn.send_bytes("fill " + std::to_string(i));
        send_handle(h.conn, shm.fileno());
        EXPECT_EQ(text(h.conn.recv_bytes()), "filled");
        EXPECT_EQ(std::count(shm.buf().begin(), shm.buf().begin() + (3 << 20), i), 3 << 20);
    }
    h.conn.close();
    EXPECT_EQ(h.process.wait(10), 0);  // it held no more descriptors than at first
}

TEST(SharedMemoryTest, OneBlockForManyRounds) {
    // Blocks that both processes keep, filled again and again: the message says which block,
    // and how much of it is used. Each byte is checked, so a stale or partial view would show.
    Helper h = start("rounds");
    std::vector<SharedMemory> blocks;
    for (int i = 0; i < 3; ++i) {
        blocks.push_back(SharedMemory({.create = true, .size = 200000}));
        blocks.back().unlink();
        send_handle(h.conn, blocks.back().fileno());
    }
    int wrong = 0;
    for (int round = 0; round < 5000; ++round) {
        const auto which = static_cast<std::size_t>(round % 3);
        const std::size_t length = static_cast<std::size_t>(round) * 7919 % 200000 + 1;
        const auto used = blocks[which].buf().first(length);
        std::memset(used.data(), round % 251, length);
        h.conn.send_bytes(std::to_string(which) + " " + std::to_string(length));
        const std::string answer = text(h.conn.recv_bytes());  // it added one to each byte
        const auto want = static_cast<std::uint8_t>(round % 251 + 1);
        if (answer != std::to_string(length) || std::count(used.begin(), used.end(), want) != static_cast<std::ptrdiff_t>(length)) ++wrong;
    }
    EXPECT_EQ(wrong, 0);
    h.conn.close();
    EXPECT_EQ(h.process.wait(10), 0);
}

TEST(SharedMemoryTest, HelperThatDiesLeavesTheBlock) {
    SharedMemory shm({.create = true, .size = 100});
    Helper h = start("attach");
    h.conn.send_bytes(shm.name());
    EXPECT_EQ(text(h.conn.recv_bytes()), "attached");
    h.process.kill();
    h.process.wait(10);
    // Nothing cleaned up "for" it, as Python's resource tracker may.
    EXPECT_EQ(shm.buf()[0], 9);
    EXPECT_TRUE(exists(shm.name()));
    shm.unlink();
    EXPECT_FALSE(exists(shm.name()));
}

TEST(SharedMemoryTest, HandlesAndPeersThatGo) {
    auto [a, b] = Pipe();
    a.send_bytes("a message, not a descriptor");
    expect_raises<RuntimeError>("received 0 items of ancdata", [&, &b = b] { (void)recv_handle(b); });

    auto [c, d] = Pipe();
    c.close();
    EXPECT_THROW((void)recv_handle(d), EOFError);
    EXPECT_THROW(send_handle(d, 0), BrokenPipeError);
    EXPECT_THROW(send_handle(d, -1), ValueError);

    auto [r, w] = Pipe(false);
    EXPECT_THROW(send_handle(w, 0), OSError);
    EXPECT_THROW((void)recv_handle(r), OSError);

    Helper h = start("deaf");  // it dies without acknowledging
    std::thread killer([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        h.process.kill();
    });
    bool gone = false;
    try {
        send_handle(h.conn, 0);
    } catch (const EOFError&) {
        gone = true;
    } catch (const ConnectionResetError&) {  // on Linux
        gone = true;
    }
    EXPECT_TRUE(gone);
    killer.join();
    h.process.wait(10);
}

int helper(const std::string& mode, int fd) {
    Connection conn(fd);
    if (mode == "deaf") {
        for (;;) ::pause();
    }
    if (mode == "attach") {
        SharedMemory shm({.name = text(conn.recv_bytes())});
        shm.buf()[0] = 9;
        conn.send_bytes("attached");
        for (;;) ::pause();
    }
    if (mode == "rounds") {
        std::vector<SharedMemory> blocks;
        for (int i = 0; i < 3; ++i) blocks.push_back(SharedMemory::from_fd(recv_handle(conn)));
        try {
            for (;;) {
                const std::string request = text(conn.recv_bytes());
                const std::size_t length = std::stoul(request.substr(2));
                for (auto& byte : blocks[static_cast<std::size_t>(request[0] - '0')].buf().first(length)) ++byte;
                conn.send_bytes(std::to_string(length));
            }
        } catch (const EOFError&) {
            return 0;
        }
    }
    const int before = open_descriptors();
    try {
        for (;;) {
            const int value = std::stoi(text(conn.recv_bytes()).substr(5));
            SharedMemory shm = SharedMemory::from_fd(recv_handle(conn));
            if (!(::fcntl(shm.fileno(), F_GETFD) & FD_CLOEXEC)) return 2;
            std::memset(shm.buf().data(), value, shm.size());
            conn.send_bytes("filled");
        }
    } catch (const EOFError&) {
        return open_descriptors() == before ? 0 : 3;
    }
}

#endif

} // namespace
} // namespace pyish

int main(int argc, char** argv) {
#ifdef PYISH_TEST_HELPERS
    if (argc == 4 && std::string(argv[1]) == "--helper") return pyish::helper(argv[2], std::atoi(argv[3]));
#endif
    pyish::program = argv[0];
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
