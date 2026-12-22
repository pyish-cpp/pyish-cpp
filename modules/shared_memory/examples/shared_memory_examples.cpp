// The examples in modules/shared_memory/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/multiprocessing/reduction.h>
#include <pyish/multiprocessing/shared_memory.h>
#include <pyish/subprocess.h>

#include <algorithm>

using namespace pyish;
using multiprocessing::shared_memory::SharedMemory;

namespace {

std::string this_program;

void names() {
    // [example: names]
    SharedMemory a({.create = true, .size = 1000});
    SharedMemory b({.name = a.name()});  // here, or in another process
    a.buf()[999] = 7;
    print(int(b.buf()[999]));

    a.unlink();
    try {
        SharedMemory c({.name = a.name()});
    } catch (const FileNotFoundError&) {
        print("no such name");
    }
    print(int(b.buf()[999]));  // those that have it open keep it
    // [end]
}

// [example: helper]
int helper(int fd) {
    multiprocessing::connection::Connection conn(fd);
    SharedMemory shm = SharedMemory::from_fd(multiprocessing::reduction::recv_handle(conn));
    try {
        for (;;) {
            Bytes request = conn.recv_bytes();
            std::string result = "text of " + std::string(request.data().begin(), request.data().end());
            std::copy(result.begin(), result.end(), shm.buf().begin());
            conn.send_bytes(std::to_string(result.size()));  // how much of the block is used
        }
    } catch (const EOFError&) {
        return 0;
    }
}
// [end]

void parent() {
    // [example: parent]
    auto [conn, theirs] = multiprocessing::Pipe();
    subprocess::Popen process({this_program, "--helper", std::to_string(theirs.fileno())},
        {.pass_fds = {theirs.fileno()}});
    theirs.close();

    SharedMemory shm({.create = true, .size = 1 << 20});
    shm.unlink();  // from here on, the memory goes when the last of the two processes does
    multiprocessing::reduction::send_handle(conn, shm.fileno());

    for (const char* page : {"page 7", "page 12"}) {
        conn.send_bytes(page);
        Bytes answer = conn.recv_bytes();
        std::size_t used = std::stoul(std::string(answer.data().begin(), answer.data().end()));
        auto result = shm.buf().first(used);
        print(std::string(result.begin(), result.end()));
    }
    conn.close();
    print(process.wait());
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--helper") return helper(std::stoi(argv[2]));
    this_program = argv[0];
    section("names", names);
    section("parent", parent);
    return 0;
}
