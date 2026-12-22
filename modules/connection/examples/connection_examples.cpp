// The examples in modules/connection/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/multiprocessing/connection.h>
#include <pyish/subprocess.h>

#include <thread>
#include <vector>

using namespace pyish;

namespace {

std::string this_program;

void messages() {
    // [example: messages]
    auto [a, b] = multiprocessing::Pipe();
    a.send_bytes("page 7");
    a.send_bytes(Bytes{1, 2, 3});
    print(b.recv_bytes());
    print(b.recv_bytes());
    print(b.poll());  // nothing more
    // [end]
}

// [example: helper]
// The helper: its end of the connection is the descriptor whose number it is given.
int helper(int fd) {
    multiprocessing::connection::Connection conn(fd);
    try {
        for (;;) {
            Bytes request = conn.recv_bytes();
            conn.send_bytes(Bytes(std::string("done: ")) + request);
        }
    } catch (const EOFError&) {
        return 0;  // the parent closed its end, or died
    }
}
// [end]

void parent() {
    // [example: parent]
    auto [conn, theirs] = multiprocessing::Pipe();
    subprocess::Popen process({this_program, "--helper", std::to_string(theirs.fileno())},
        {.pass_fds = {theirs.fileno()}});
    theirs.close();  // now only the helper has it, so its death closes the connection

    conn.send_bytes("extract page 7");
    if (!conn.poll(30.0)) process.kill();  // it hangs: the next line then raises
    print(conn.recv_bytes());

    process.kill();
    try {
        conn.send_bytes("render page 7");
        print(conn.recv_bytes());
    } catch (const EOFError&) {     // it died before a reply
        print("the helper is gone");
    } catch (const OSError&) {      // or before the request, or within a reply
        print("the helper is gone");
    }
    print(process.wait());
    // [end]
}

void several() {
    // [example: wait]
    auto [a, to_a] = multiprocessing::Pipe();
    auto [b, to_b] = multiprocessing::Pipe();
    auto [c, to_c] = multiprocessing::Pipe();
    to_a.send_bytes("result");
    to_c.close();  // as if its process had died

    for (auto* conn : multiprocessing::connection::wait({&a, &b, &c}, 1.0)) {
        try {
            print(conn->recv_bytes());
        } catch (const EOFError&) {
            print("gone:", conn == &c);
        }
    }
    // [end]
}

void into() {
    // [example: into]
    auto [a, b] = multiprocessing::Pipe();
    std::vector<std::uint8_t> buffer(8);
    a.send_bytes("12345");
    print(b.recv_bytes_into(buffer));

    a.send_bytes("longer than that");
    try {
        b.recv_bytes_into(buffer);
    } catch (const multiprocessing::BufferTooShort& e) {
        print(e.message());  // nothing is lost
    }
    // [end]
}

void status() {
    // [example: listener]
    multiprocessing::connection::Listener listener;  // or Listener("/tmp/engine/status")
    std::thread server([&] {
        try {
            for (;;) {
                auto conn = listener.accept();
                conn.recv_bytes();
                conn.send_bytes("4 helpers, 1 busy");
            }
        } catch (const OSError& e) {
            print(e.what());
        }
    });

    auto conn = multiprocessing::connection::Client(listener.address());  // in any process
    conn.send_bytes("status");
    print(conn.recv_bytes());

    listener.close();  // ends the wait in accept(), and removes the file
    server.join();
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
    section("messages", messages);
    section("parent", parent);
    section("wait", several);
    section("into", into);
    section("listener", status);
    return 0;
}
