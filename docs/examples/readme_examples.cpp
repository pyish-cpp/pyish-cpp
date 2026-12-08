// The examples in README.md, kept true by scripts/check_examples.py (run in an empty directory).
#include <json.h>
#include <pyish/logging.h>

#include <fstream>

using namespace pyish;

namespace {

// [example: overview]
int report() {
    logging::basicConfig({.level = logging::INFO});
    auto& log = logging::getLogger("report");

    Dict totals;
    for (const str& line : open("sales.csv")) {
        auto fields = line.strip().split(str(","));
        totals.set(fields[0], AnyObject(Int(fields[1].utf8())));
    }
    log.info("%d regions", totals.size());

    auto out = open("totals.json", "w");
    out.write(json::dumps(AnyObject(totals)));
    print(str("wrote %s") % str("totals.json"));
    return 0;
}
// [end]

void overview() {
    std::ofstream("sales.csv") << "north,120\nsouth,95\n";
    report();
    print(open("totals.json").read());
}

void strings() {
    // [example: str]
    str s("Grüße, 世界!");
    s.length();                                   // 10 characters
    s.upper();                                    // "GRÜSSE, 世界!"
    str("%s: %.2f") % Tuple{"ratio", 0.125};      // "ratio: 0.12"
    // [end]
    print(s.length(), s.upper(), str("%s: %.2f") % Tuple{"ratio", 0.125});
}

void files() {
    std::ofstream("data.txt") << "  one \ntwo\n";
    std::ofstream("logo.png") << "\x89PNG";
    // [example: files]
    for (const str& line : open("data.txt")) print(line.strip());
    auto image = open<Bytes>("logo.png");         // binary: Bytes in and out
    print("a", "b", kw::sep = ", ");              // Python's keyword arguments, in pyish::kw
    // [end]
}

void logging_example() {
    auto& stdout_handler = logging::getLogger("app.db");
    stdout_handler.set_propagate(false);
    auto console = std::make_shared<logging::StreamHandler>(sys::stdout_());
    console->setFormatter(std::make_shared<logging::Formatter>(str("%(levelname)s %(message)s")));
    stdout_handler.addHandler(console);
    stdout_handler.setLevel(logging::INFO);
    const int n = 120;
    const str path("users.csv");
    const str key("k");
    // [example: logging]
    auto& log = logging::getLogger("app.db");
    log.info("loaded %d rows from %s", n, path);  // formatted only if emitted
    log.debug("cache %r", key);                   // disabled: one comparison, 1.6 ns
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
    sys::stdout_().flush();
}

} // namespace

int main() {
    section("overview", overview);
    section("str", strings);
    section("files", files);
    section("logging", logging_example);
    return 0;
}
