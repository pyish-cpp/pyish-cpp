// Runs the calls of check_futures.py: each line is a sequence of them on a new Future, answered
// by a line with what each gave.
#include <pyish.h>
#include <pyish/concurrent/futures.h>

#include <iostream>
#include <sstream>

using namespace pyish;
namespace futures = concurrent::futures;

namespace {

std::string before_colon(const std::string& text) { return text.substr(0, text.find(':')); }

std::string call(futures::Future<int>& f, const std::string& name, std::string& called, int& next) {
    const auto yes = [](bool b) { return std::string(b ? "True" : "False"); };
    try {
        if (name == "cancel") return yes(f.cancel());
        if (name == "start") return yes(f.set_running_or_notify_cancel());
        if (name == "done") return yes(f.done());
        if (name == "running") return yes(f.running());
        if (name == "cancelled") return yes(f.cancelled());
        if (name == "result") return std::to_string(f.result(0));
        if (name == "exception") return f.exception(0) ? "set" : "None";
        if (name == "set_result") {
            f.set_result(next);  // the number is used only if it is set
            ++next;  
            return "None";
        }
        if (name == "set_exception") return f.set_exception(KeyError("k")), "None";
        if (name == "callback") {
            f.add_done_callback([&called, id = next++, f](futures::Future<int> done) {
                called += "<" + std::to_string(id) + (done == f && done.done() ? ">" : "?>");
            });
            return "None";
        }
    } catch (const futures::CancelledError&) {
        return "CancelledError";
    } catch (const futures::InvalidStateError& e) {
        return "InvalidStateError " + before_colon(e.what());
    } catch (const TimeoutError&) {
        return "TimeoutError";
    } catch (const KeyError&) {
        return "KeyError";
    } catch (const RuntimeError& e) {
        return std::string("RuntimeError ") + e.what();
    }
    return "?";
}

} // namespace

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        futures::Future<int> f;
        std::istringstream words(line);
        std::string name, called, out;
        int next = 1;
        while (words >> name) {
            out += call(f, name, called, next) + called + ";";
            called.clear();
        }
        std::cout << out << "\n";
        if (!f.done()) f.cancel();  // lets go of the callbacks, which hold f
    }
    return 0;
}
