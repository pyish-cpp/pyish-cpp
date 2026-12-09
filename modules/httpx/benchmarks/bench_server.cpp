// A small, fast HTTP/1.1 server for the httpx benchmarks, so that the clients are measured and
// not the server: a thread per connection, keep-alive, fixed answers. Prints its port, then
// serves until stdin closes.
//   /big     100 KB of "x"
//   anything else: a 50-byte JSON document
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

const std::string kSmall = R"({"ok": true, "value": 42, "name": "pyish-httpx"})";
const std::string kBig(100 * 1024, 'x');

std::string response(const std::string& body, const char* type) {
    return "HTTP/1.1 200 OK\r\nContent-Type: " + std::string(type) + "\r\nContent-Length: " +
        std::to_string(body.size()) + "\r\n\r\n" + body;
}

void serve(int fd) {
    const std::string small = response(kSmall, "application/json");
    const std::string big = response(kBig, "text/plain");
    std::string buffer;
    char chunk[65536];
    while (true) {
        std::size_t end;
        while ((end = buffer.find("\r\n\r\n")) == std::string::npos) {
            const ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
            if (n <= 0) {
                ::close(fd);
                return;
            }
            buffer.append(chunk, static_cast<std::size_t>(n));
        }
        // Skip the body, if any.
        std::size_t length = 0;
        const std::size_t cl = buffer.find("ontent-Length: ");
        if (cl != std::string::npos && cl < end) length = std::stoul(buffer.substr(cl + 15));
        const std::size_t total = end + 4 + length;
        while (buffer.size() < total) {
            const ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
            if (n <= 0) {
                ::close(fd);
                return;
            }
            buffer.append(chunk, static_cast<std::size_t>(n));
        }
        const bool want_big = buffer.compare(0, 9, "GET /big ") == 0;
        buffer.erase(0, total);
        const std::string& out = want_big ? big : small;
        std::size_t sent = 0;
        while (sent < out.size()) {
            const ssize_t n = ::send(fd, out.data() + sent, out.size() - sent, 0);
            if (n <= 0) {
                ::close(fd);
                return;
            }
            sent += static_cast<std::size_t>(n);
        }
    }
}

} // namespace

int main() {
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || ::listen(listener, 1024) != 0) {
        std::perror("bench_server");
        return 1;
    }
    socklen_t len = sizeof addr;
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len);
    std::printf("%d\n", ntohs(addr.sin_port));
    std::fflush(stdout);
    std::thread([listener] {
        while (true) {
            const int fd = ::accept(listener, nullptr, nullptr);
            if (fd < 0) continue;
            int on = 1;
            ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
            std::thread(serve, fd).detach();
        }
    }).detach();
    char c;
    while (std::fread(&c, 1, 1, stdin) == 1) {
    }
    return 0;
}
