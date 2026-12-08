// Times pyish's re, in ns per call. Build in Release (the default). Each row is the best of
// several runs. python_re.py times the same calls in CPython.
#include <pyish/re.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

using namespace pyish;

namespace {

using Clock = std::chrono::steady_clock;

volatile std::size_t sink;

template<typename Fn>
void run(const char* name, int iterations, Fn&& fn) {
    constexpr int runs = 7;
    double best = 1e300;
    for (int r = 0; r < runs; ++r) {
        std::size_t total = 0;
        const auto start = Clock::now();
        for (int i = 0; i < iterations; ++i) total += fn();
        const auto end = Clock::now();
        sink = total;
        best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / iterations);
    }
    std::printf("  %-38s %10.1f ns\n", name, best);
}

// About 4 KB of prose, as in python_re.py.
std::string prose(bool accented) {
    const char* words[] = {"the", "quick", "brown", "fox", "jumps", "over", "lazy", "dog,", "and",
                           "then", "runs", "away", "from", "a", "small", "cat.", "Pack", "my", "box",
                           "with", "five", "dozen", "liquor", "jugs"};
    const char* accented_words[] = {"le", "café", "très", "naïve", "élève", "où", "garçon", "déjà",
                                    "fiancée", "crème", "brûlée", "façade", "Noël", "über", "straße", "señor"};
    std::string out;
    for (int i = 0; out.size() < 4000; ++i) {
        out += accented ? accented_words[(i * 7) % 16] : words[(i * 7) % 24];
        out += ' ';
    }
    return out;
}

} // namespace

int main() {
    const str text(prose(false));
    const str accented(prose(true));
    const str line("contact: alice.smith@example.com, phone 555-0100");
    const str date("2024-01-15");
    const str csv("alpha, beta,gamma,  delta, epsilon");
    const str needle_last = str(prose(false) + "NEEDLE");

    const re::Pattern email = re::compile(R"((\w+(?:\.\w+)*)@(\w+(?:\.\w+)+))");
    const re::Pattern iso = re::compile(R"((\d{4})-(\d{2})-(\d{2}))");
    const re::Pattern word = re::compile(R"(\w+)");
    const re::Pattern spaces = re::compile(R"(\s+)");
    const re::Pattern comma = re::compile(R"(,\s*)");
    const re::Pattern fox = re::compile(R"(\bfox\b)");
    const re::Pattern absent = re::compile("zebra");
    const re::Pattern caseless = re::compile("needle", re::I);

    std::printf("re\n");
    run("re.search(pattern, line) (cached)", 200000, [&] {
        return static_cast<std::size_t>(static_cast<bool>(re::search(R"(\w+@\w+)", line)));
    });
    run("compiled.search(line), email", 200000, [&] { return static_cast<std::size_t>(email.search(line).end()); });
    run("compiled.match(date)", 500000, [&] { return static_cast<std::size_t>(iso.match(date).end()); });
    run("compiled.fullmatch(date)", 500000, [&] { return static_cast<std::size_t>(iso.fullmatch(date).end()); });
    run("m.group(1) + m.groups()", 500000, [&, m = iso.match(date)] {
        return m.group(1).as<str>().utf8_ref().size() + m.groups().size();
    });
    run("search, no match, 4 KB", 20000, [&] { return static_cast<std::size_t>(static_cast<bool>(absent.search(text))); });
    run("search IGNORECASE, at end of 4 KB", 20000, [&] {
        return static_cast<std::size_t>(caseless.search(needle_last).start());
    });
    run("search \\bfox\\b in 4 KB", 200000, [&] { return static_cast<std::size_t>(fox.search(text).start()); });
    run("findall(\\w+), 4 KB ASCII", 2000, [&] { return word.findall(text).size(); });
    run("findall(\\w+), 4 KB accented", 2000, [&] { return word.findall(accented).size(); });
    run("finditer(\\w+) + group(), 4 KB", 2000, [&] {
        std::size_t t = 0;
        for (const re::Match& m : word.finditer(text)) t += m.group().as<str>().utf8_ref().size();
        return t;
    });
    run("sub(\\s+, ' '), 4 KB", 2000, [&] { return spaces.sub(str(" "), text).utf8_ref().size(); });
    run("split(,\\s*) of a short line", 200000, [&] { return comma.split(csv).size(); });
    run("compile (cache purged)", 2000, [&] {
        re::purge();
        return re::compile(R"((?P<user>[\w.+-]+)@(?P<host>[\w-]+\.[\w.-]+))").groups();
    });
    return 0;
}
