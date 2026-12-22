// The examples in modules/concurrent_futures/README.md, kept true by scripts/check_examples.py.
#include <pyish.h>
#include <pyish/concurrent/futures.h>

#include <thread>

using namespace pyish;
using concurrent::futures::Future;

namespace {

void waiting() {
    // [example: waiting]
    Future<str> page;
    std::thread worker([page]() mutable {  // the same future, not a copy of it
        page.set_result("text of page 7");
    });
    print(page.result());     // waits for it
    print(page.result(0.5));  // or for half a second at most: TimeoutError
    worker.join();
    // [end]
}

void exceptions() {
    // [example: exceptions]
    Future<int> f;
    f.set_exception(ValueError("no such page"));
    try {
        f.result();
    } catch (const ValueError& e) {
        print(e.what());
    }
    print(f.exception() != nullptr);
    // [end]
}

void callbacks() {
    // [example: callbacks]
    Future<int> f;
    f.add_done_callback([](Future<int> done) { print("got", done.result()); });
    f.set_result(42);
    f.add_done_callback([](Future<int>) { print("done already"); });
    // [end]
}

void cancelling() {
    // [example: cancelling]
    Future<int> f;
    print(f.cancel());  // not begun, so it can be
    if (!f.set_running_or_notify_cancel()) print("nothing to do");  // the worker's first step
    try {
        f.result();
    } catch (const concurrent::futures::CancelledError&) {
        print("cancelled");
    }
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("waiting", waiting);
    section("exceptions", exceptions);
    section("callbacks", callbacks);
    section("cancelling", cancelling);
    return 0;
}
