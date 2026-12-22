// The pyish end of check_shared_memory.py: shared_memory_harness <fd of a connection>. Each
// message is a command and its arguments, separated by spaces; each has an answer.
#include <pyish.h>
#include <pyish/multiprocessing/reduction.h>
#include <pyish/multiprocessing/shared_memory.h>

#include <cstdlib>
#include <numeric>
#include <string>
#include <vector>

using namespace pyish;
using multiprocessing::shared_memory::SharedMemory;

namespace {

std::string sum(const SharedMemory& shm) {
    const auto buf = shm.buf();
    return std::to_string(shm.size()) + " " + std::to_string(std::accumulate(buf.begin(), buf.end(), 0ull));
}

void add_one(const SharedMemory& shm) {
    for (auto& byte : shm.buf()) ++byte;
}

std::string run(multiprocessing::connection::Connection& conn, const std::vector<str>& words) {
    const std::string command = words[0].utf8();
    const auto word = [&](std::size_t i) { return words[i].utf8(); };
    if (command == "attach") {  // adds one to every byte
        SharedMemory shm({.name = word(1)});
        const std::string before = sum(shm);
        add_one(shm);
        return before;
    }
    if (command == "create") {
        SharedMemory shm({.name = word(1), .create = true, .size = std::atoll(word(2).c_str())});
        shm.buf()[0] = 42;
        return shm.__repr__().utf8();
    }
    if (command == "unnamed") {
        SharedMemory shm({.create = true, .size = 1});
        shm.unlink();
        return shm.name();
    }
    if (command == "unlink") {
        SharedMemory({.name = word(1)}).unlink();
        return "ok";
    }
    if (command == "receive") {
        SharedMemory shm = SharedMemory::from_fd(multiprocessing::reduction::recv_handle(conn));
        const std::string before = sum(shm);
        add_one(shm);
        return before;
    }
    if (command == "send") {
        SharedMemory shm({.create = true, .size = std::atoll(word(1).c_str())});
        shm.unlink();
        shm.buf()[0] = 43;
        multiprocessing::reduction::send_handle(conn, shm.fileno());
        return "sent";
    }
    throw ValueError("no such command");
}

} // namespace

int main(int, char** argv) {
    multiprocessing::connection::Connection conn(std::atoi(argv[1]));
    try {
        for (;;) {
            std::string answer;
            try {
                answer = run(conn, conn.recv_bytes().decode().split(str(" ")));
            } catch (const FileNotFoundError& e) {
                answer = std::string("FileNotFoundError: ") + e.what();
            } catch (const FileExistsError& e) {
                answer = std::string("FileExistsError: ") + e.what();
            } catch (const OSError& e) {
                answer = std::string("OSError: ") + e.what();
            } catch (const ValueError& e) {
                answer = std::string("ValueError: ") + e.what();
            }
            conn.send_bytes(answer);
        }
    } catch (const EOFError&) {
        return 0;
    }
}
