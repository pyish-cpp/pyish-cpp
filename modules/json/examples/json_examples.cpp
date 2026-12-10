// The examples in modules/json/README.md, kept true by scripts/check_examples.py.
#include <json.h>

#include <cstdio>

using namespace pyish;

namespace {

void loads_and_dumps() {
    // [example: loads-and-dumps]
    AnyObject value = json::loads(R"({"name": "pyish", "tags": ["c++", "python"], "stars": 42})");
    const Dict& project = value.as<Dict>();

    str name = project.at("name").as<str>();
    Int stars = project.at("stars").as<Int>();
    const List& tags = project.at("tags").as<List>();
    print(name, stars, tags.at(0));

    str text = json::dumps(value);
    print(text);
    // [end]
}

void building() {
    // [example: building]
    Dict point{{"x", 1}, {"y", 2.5}, {"label", None}};
    point.set("z", List{1, 2});
    print(json::dumps(List{point, true, "done"}));
    // [end]
}

void numbers() {
    // [example: numbers]
    AnyObject big = json::loads("123456789012345678901234567890");
    print(big.as<Int>() * Int(2));                    // integers of any size stay exact
    print(json::dumps(json::loads("[1.0, 1e400, 0.1]")));
    // [end]
}

void duplicates() {
    // [example: duplicates]
    AnyObject value = json::loads(R"({"a": 1, "b": 2, "a": 3})");
    print(json::dumps(value));                        // as Python: last value, first position
    // [end]
}

void errors() {
    // [example: errors]
    try {
        json::loads("{]");
    } catch (const json::JSONDecodeError& e) {        // also a ValueError, as in Python
        print("bad JSON:", str(e.what()));
    }
    try {
        json::dumps(Set{1, 2});
    } catch (const TypeError& e) {                    // as Python's
        print("can't serialize:", str(e.what()));
    }
    // [end]
}

void options() {
    // [example: options]
    Dict record{{"name", "Zoë"}, {"scores", List{9.5, 7}}, {"active", true}};
    print(json::dumps(record));                                       // Python's default form
    print(json::dumps(record, {.ensure_ascii = false, .separators = json::compact}));
    print(json::dumps(record, {.indent = 2, .sort_keys = true}));
    print(json::dumps(Dict{{1, "one"}, {None, "none"}}));              // keys as Python converts them
    print(json::dumps(Set{3}, {.default_ = [](const AnyObject&) { return AnyObject(List{3}); }}));
    // [end]
}

void files() {
    {
        auto setup = open("config.json", "w");
        setup.write(R"({"debug": true, "workers": 4})");
    }
    // [example: files]
    AnyObject config = json::loads(open("config.json").read());
    print(config.as<Dict>().at("workers"));

    auto out = open("copy.json", "w");
    out.write(json::dumps(config));
    // [end]
}

void section(const char* name, void (*example)()) {
    print(str("== ") + str(name) + str(" =="));
    example();
}

} // namespace

int main() {
    section("loads-and-dumps", loads_and_dumps);
    section("building", building);
    section("numbers", numbers);
    section("duplicates", duplicates);
    section("errors", errors);
    section("options", options);
    section("files", files);
    return 0;
}
