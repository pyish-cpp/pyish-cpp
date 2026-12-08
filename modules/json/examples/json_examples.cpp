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
    Dict point;
    point.set(str("x"), AnyObject(Int(1)));
    point.set(str("y"), AnyObject(2.5));
    point.set(str("label"), AnyObject(None));
    print(json::dumps(AnyObject(List{AnyObject(point), true, "done"})));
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
        json::dumps(AnyObject(Set{1, 2}));
    } catch (const json::JSONError& e) {
        print("can't serialize:", str(e.what()));
    }
    // [end]
}

void files() {
    {
        auto setup = open("config.json", "w");
        setup.write(str(R"({"debug": true, "workers": 4})"));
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
    section("files", files);
    return 0;
}
