# json

Python's `json.loads` and `json.dumps` for pyish values, built on
[yyjson](https://github.com/ibireme/yyjson).

```cpp
#include <json.h>              // CMake: target_link_libraries(app PRIVATE pyish::json)
```

JSON becomes ordinary pyish values and back: objects are `Dict`, arrays `List`, strings `str`,
integers `Int` (of any size), other numbers `Float`, `true`/`false` `Bool` and `null` `None`.

## Reading and writing

<!-- example: examples/json_examples.cpp#loads-and-dumps -->
```cpp
AnyObject value = json::loads(R"({"name": "pyish", "tags": ["c++", "python"], "stars": 42})");
const Dict& project = value.as<Dict>();

str name = project.at("name").as<str>();
Int stars = project.at("stars").as<Int>();
const List& tags = project.at("tags").as<List>();
print(name, stars, tags.at(0));

str text = json::dumps(value);
print(text);
```

<!-- output: examples/json_examples.cpp#loads-and-dumps -->
```text
pyish 42 c++
{"name": "pyish", "tags": ["c++", "python"], "stars": 42}
```

Any pyish value made of those types can be written:

<!-- example: examples/json_examples.cpp#building -->
```cpp
Dict point{{"x", 1}, {"y", 2.5}, {"label", None}};
point.set("z", List{1, 2});
print(json::dumps(List{point, true, "done"}));
```

<!-- output: examples/json_examples.cpp#building -->
```text
[{"x": 1, "y": 2.5, "label": null, "z": [1, 2]}, true, "done"]
```

## Numbers

As in Python, integers stay exact however large, numbers too large for a double become infinity,
and `NaN`, `Infinity` and `-Infinity` are read and written as JavaScript names them:

<!-- example: examples/json_examples.cpp#numbers -->
```cpp
AnyObject big = json::loads("123456789012345678901234567890");
print(big.as<Int>() * Int(2));                    // integers of any size stay exact
print(json::dumps(json::loads("[1.0, 1e400, 0.1]")));
```

<!-- output: examples/json_examples.cpp#numbers -->
```text
246913578024691357802469135780
[1.0, Infinity, 0.1]
```

## Duplicate keys

<!-- example: examples/json_examples.cpp#duplicates -->
```cpp
AnyObject value = json::loads(R"({"a": 1, "b": 2, "a": 3})");
print(json::dumps(value));                        // as Python: last value, first position
```

<!-- output: examples/json_examples.cpp#duplicates -->
```text
{"a": 3, "b": 2}
```

## Errors

`json::JSONDecodeError` (for bad input) derives from `json::JSONError`, which is a `ValueError`,
as Python's `JSONDecodeError` is:

<!-- example: examples/json_examples.cpp#errors -->
```cpp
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
```

<!-- output: examples/json_examples.cpp#errors -->
```text
bad JSON: json.loads failed: unexpected character, expected a string key
can't serialize: Object of type set is not JSON serializable
```

## Options

`dumps` writes what Python's `json.dumps` writes, with its keyword arguments as designated
initializers in Python's order: `skipkeys`, `ensure_ascii`, `check_circular`, `allow_nan`,
`indent` (a number of spaces or a string), `separators` (`json::compact` is `(",", ":")`),
`default_` (Python's `default`, a function for values JSON cannot hold) and `sort_keys`. As in
Python, non-ASCII characters are escaped unless `ensure_ascii` is false, keys that are `int`,
`float`, `bool` or `None` become strings, and what JSON cannot hold raises `TypeError`.

<!-- example: examples/json_examples.cpp#options -->
```cpp
Dict record{{"name", "Zoë"}, {"scores", List{9.5, 7}}, {"active", true}};
print(json::dumps(record));                                       // Python's default form
print(json::dumps(record, {.ensure_ascii = false, .separators = json::compact}));
print(json::dumps(record, {.indent = 2, .sort_keys = true}));
print(json::dumps(Dict{{1, "one"}, {None, "none"}}));              // keys as Python converts them
print(json::dumps(Set{3}, {.default_ = [](const AnyObject&) { return AnyObject(List{3}); }}));
```

<!-- output: examples/json_examples.cpp#options -->
```text
{"name": "Zo\u00eb", "scores": [9.5, 7], "active": true}
{"name":"Zoë","scores":[9.5,7],"active":true}
{
  "active": true,
  "name": "Zo\u00eb",
  "scores": [
    9.5,
    7
  ]
}
{"1": "one", "null": "none"}
[3]
```

## Files

With pyish's `open` ([docs/io.md](../../docs/io.md)), `json.load(f)` and `json.dump(v, f)` are:

<!-- example: examples/json_examples.cpp#files -->
```cpp
AnyObject config = json::loads(open("config.json").read());
print(config.as<Dict>().at("workers"));

auto out = open("copy.json", "w");
out.write(json::dumps(config));
```

<!-- output: examples/json_examples.cpp#files -->
```text
4
```

## Differences from Python

- `dumps` has no `cls` (a custom encoder class): use `default_`. `check_circular` is accepted
  and has nothing to check: a pyish value cannot contain itself.
- Error messages from `loads` are yyjson's, not Python's ("Expecting property name enclosed in double quotes:
  line 1 column 2 (char 1)").
- Besides `NaN`, `Infinity` and `-Infinity`, `loads` accepts other spellings of them (such as
  `inf`), which Python rejects.

## Speed

On a 452 KB benchmark document written with `separators=(",", ":")`, `loads` takes about 1.1 ms
and `dumps` about 1.0 ms in a Release build, against 2.8 ms and 2.6 ms in CPython 3.14's `json`
(Apple M3 Ultra). `build/modules/json/benchmarks/json_benchmarks` times them;
`benchmarks/python_json.py` times CPython on the same document. `tests/check_json.py` compares
`dumps` with CPython's on 44,000 cases (random documents, each with several of the options).
