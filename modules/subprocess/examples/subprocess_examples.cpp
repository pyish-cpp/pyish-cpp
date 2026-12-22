// The examples in modules/subprocess/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/subprocess.h>

using namespace pyish;

namespace {

void pipes() {
    // [example: pipes]
    subprocess::Popen p({"grep", "-c", "x"}, {.stdin_ = subprocess::PIPE, .stdout_ = subprocess::PIPE});
    p.stdin_().write(Bytes(std::string("x\ny\nx\n")));
    p.stdin_().close();
    print(p.stdout_().read());
    print(p.wait());
    // [end]
}

void waiting() {
    // [example: waiting]
    subprocess::Popen p({"sleep", "30"});
    print(p.poll().has_value());  // still running: None in Python
    try {
        p.wait(0.05);
    } catch (const subprocess::TimeoutExpired& e) {
        print(e.what());
    }
    p.terminate();
    print(p.wait());  // -SIGTERM
    // [end]
}

void options() {
    // [example: options]
    subprocess::Popen p({"sh", "-c", "echo $GREETING from $(pwd); echo oops >&2"}, {
        .stdout_ = subprocess::PIPE,
        .stderr_ = subprocess::STDOUT,
        .env = {{{"GREETING", "hello"}, {"PATH", "/usr/bin:/bin"}}},
        .cwd = "/",
    });
    print(p.stdout_().read().decode(), kw::end = "");
    p.wait();
    // [end]
}

void errors() {
    // [example: errors]
    try {
        subprocess::Popen p({"no-such-program"});
    } catch (const FileNotFoundError& e) {
        print(e.what());
    }
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("pipes", pipes);
    section("waiting", waiting);
    section("options", options);
    section("errors", errors);
    return 0;
}
