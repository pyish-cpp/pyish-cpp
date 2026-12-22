// The pyish end of check_connection.py: connection_harness <mode> <fd>
//   echo        sends every message back
//   into        the same, by recv_bytes_into and send_bytes with an offset and a size
//   errors      receives with maxlength 100 until an error, and prints it
//   large SIZE  sends one message of SIZE zero bytes
// or: connection_harness listen <path>    listens there, says so, and is the echo of two clients
//     connection_harness connect <path>   prints what it receives there, or the error
#include <pyish.h>
#include <pyish/multiprocessing/connection.h>

#include <cstdlib>
#include <string>
#include <vector>

using namespace pyish;

int main(int argc, char** argv) {
    const std::string mode = argv[1];
    if (mode == "listen" || mode == "connect") {
        try {
            if (mode == "connect") {
                auto conn = multiprocessing::connection::Client(argv[2]);
                conn.send_bytes("hello from pyish");
                print(conn.recv_bytes().decode());
                return 0;
            }
            multiprocessing::connection::Listener listener{std::string(argv[2])};
            print("listening", kw::flush = true);
            for (int i = 0; i < 2; ++i) {
                auto conn = listener.accept();
                conn.send_bytes(conn.recv_bytes());
            }
        } catch (const FileNotFoundError& e) {
            print("FileNotFoundError:", e.what());
        } catch (const ConnectionRefusedError& e) {
            print("ConnectionRefusedError:", e.what());
        } catch (const OSError& e) {
            print("OSError:", e.what());
        }
        return 0;
    }
    multiprocessing::connection::Connection conn(std::atoi(argv[2]));
    try {
        if (mode == "echo") {
            for (;;) conn.send_bytes(conn.recv_bytes());
        } else if (mode == "into") {
            std::vector<std::uint8_t> buf(100);
            for (;;) {
                std::size_t size;
                try {
                    size = conn.recv_bytes_into(buf, 7);
                } catch (const multiprocessing::BufferTooShort& e) {
                    conn.send_bytes(e.message());
                    continue;
                }
                conn.send_bytes(buf, 7, static_cast<std::int64_t>(size));
            }
        } else if (mode == "errors") {
            for (;;) print("message", conn.recv_bytes(100).size());
        } else if (mode == "large" && argc > 3) {
            const std::vector<std::uint8_t> data(static_cast<std::size_t>(std::atoll(argv[3])));
            conn.send_bytes(data);
        }
    } catch (const EOFError&) {
        if (mode == "errors") print("EOFError");
    } catch (const OSError& e) {
        print("OSError:", e.what());
    }
    return 0;
}
