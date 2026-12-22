// Runs the children of check_subprocess.py and prints what became of each, one per line.
#include <pyish/subprocess.h>

#include <functional>

using namespace pyish;
using subprocess::DEVNULL;
using subprocess::PIPE;
using subprocess::Popen;
using subprocess::STDOUT;

namespace {

void show(const char* name, const std::function<std::string()>& run) {
    std::string value;
    try {
        value = run();
    } catch (const FileNotFoundError& e) {
        value = std::string("FileNotFoundError: ") + e.what();
    } catch (const PermissionError& e) {
        value = std::string("PermissionError: ") + e.what();
    } catch (const NotADirectoryError& e) {
        value = std::string("NotADirectoryError: ") + e.what();
    } catch (const subprocess::TimeoutExpired& e) {
        value = std::string("TimeoutExpired: ") + e.what();
    } catch (const OSError& e) {
        value = std::string("OSError: ") + e.what();
    } catch (const ValueError& e) {
        value = std::string("ValueError: ") + e.what();
    } catch (const IndexError& e) {
        value = std::string("IndexError: ") + e.what();
    }
    print(name, value);
}

std::string code(std::vector<std::string> args, subprocess::PopenOptions options = {}) {
    return std::to_string(Popen(std::move(args), std::move(options)).wait());
}

std::string output(std::vector<std::string> args, subprocess::PopenOptions options = {}) {
    options.stdout_ = PIPE;
    Popen p(std::move(args), std::move(options));
    const std::string text = p.stdout_().read().__repr__().utf8();
    return text + " " + std::to_string(p.wait());
}

} // namespace

int main(int, char** argv) {
    const std::string dir = argv[1];  // holds sub/, sub/tool, noexec and script (without a #! line)
    show("exit", [] { return code({"sh", "-c", "exit 7"}); });
    show("signal", [] { return code({"sh", "-c", "kill -9 $$"}); });
    show("missing", [] { return code({"no-such-program-here"}); });
    show("missing-path", [] { return code({"/no/such/program"}); });
    show("missing-cwd", [] { return code({"true"}, {.cwd = "/no/such/dir"}); });
    show("cwd-is-file", [&] { return code({"true"}, {.cwd = dir + "/noexec"}); });
    show("missing-in-cwd", [&] { return code({"./nothing"}, {.cwd = dir}); });
    show("noexec", [&] { return code({dir + "/noexec"}); });
    show("noexec-in-path", [&] { return code({"noexec"}, {.env = {{{"PATH", dir}}}}); });
    show("no-interpreter", [&] { return code({dir + "/script"}); });
    show("directory", [&] { return code({dir}); });
    show("empty", [] { return code({}); });
    show("null", [] { return code({std::string("a\0b", 3)}); });
    show("env-name", [] { return code({"true"}, {.env = {{{"A=B", "1"}}}}); });
    show("stdout-misused", [] { return code({"true"}, {.stdout_ = STDOUT}); });
    show("bad-fd", [] { return code({"true"}, {.stdout_ = 987}); });
    show("cwd", [&] { return output({"pwd", "-P"}, {.cwd = dir + "/sub"}); });
    show("relative-to-cwd", [&] { return output({"./tool", "x"}, {.cwd = dir + "/sub"}); });
    show("path-of-env", [&] { return output({"tool", "y"}, {.env = {{{"PATH", dir + "/none:" + dir + "/sub"}}}}); });
    show("path-relative-to-cwd", [&] { return output({"tool", "z"}, {.env = {{{"PATH", "sub"}}}, .cwd = dir}); });
    show("env", [] { return output({"/usr/bin/env"}, {.env = {{{"A", "1"}, {"B", "two words"}}}}); });
    show("env-empty", [] { return output({"/usr/bin/env"}, {.env = {std::map<std::string, std::string>{}}}); });
    show("stderr-to-stdout", [] { return output({"sh", "-c", "echo a; echo b >&2; echo c"}, {.stderr_ = STDOUT}); });
    show("devnull", [] { return output({"cat"}, {.stdin_ = DEVNULL}); });
    show("argv", [] { return output({"sh", "-c", "printf '[%s]' \"$@\"", "sh", "a b", "", "*", "\xC3\xA9"}); });
    show("timeout", [] {
        Popen p({"sleep", "it's", "30"}, {.stderr_ = DEVNULL});
        p.kill();
        p.wait();
        Popen q({"sleep", "30"});
        std::string message;
        try {
            q.wait(0.05);
        } catch (const subprocess::TimeoutExpired& e) {
            message = e.what();
        }
        q.terminate();
        return message + " " + std::to_string(q.wait());
    });
    return 0;
}
