# json

Python's `json.loads` and `json.dumps` for pyish values, built on
[yyjson](https://github.com/ibireme/yyjson).

```cpp
#include <json.h>              // CMake: target_link_libraries(app PRIVATE json)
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
{"name":"pyish","tags":["c++","python"],"stars":42}
```

Any pyish value made of those types can be written:

<!-- example: examples/json_examples.cpp#building -->
```cpp
Dict point;
point.set(str("x"), AnyObject(Int(1)));
point.set(str("y"), AnyObject(2.5));
point.set(str("label"), AnyObject(None));
print(json::dumps(AnyObject(List{AnyObject(point), true, "done"})));
```

<!-- output: examples/json_examples.cpp#building -->
```text
[{"x":1,"y":2.5,"label":null},true,"done"]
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
[1.0,Infinity,0.1]
```

## Duplicate keys

<!-- example: examples/json_examples.cpp#duplicates -->
```cpp
AnyObject value = json::loads(R"({"a": 1, "b": 2, "a": 3})");
print(json::dumps(value));                        // as Python: last value, first position
```

<!-- output: examples/json_examples.cpp#duplicates -->
```text
{"a":3,"b":2}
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
    json::dumps(AnyObject(Set{1, 2}));
} catch (const json::JSONError& e) {
    print("can't serialize:", str(e.what()));
}
```

<!-- output: examples/json_examples.cpp#errors -->
```text
bad JSON: json.loads failed: unexpected character, expected a string key
can't serialize: json.dumps encountered a non-JSON-serializable value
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

- `dumps` writes compact JSON, as Python does with `separators=(",", ":")`; Python's default
  puts a space after `,` and `:`. There are no `indent`, `sort_keys` or `default` options yet.
- Object keys must be `str` (Python also converts `int`, `float`, `bool` and `None` keys).
- Error messages are yyjson's, not Python's ("Expecting property name enclosed in double quotes:
  line 1 column 2 (char 1)").
- Besides `NaN`, `Infinity` and `-Infinity`, `loads` accepts other spellings of them (such as
  `inf`), which Python rejects.

## Speed

On a 452 KB benchmark document, `loads` takes about 1.0 ms and `dumps` about 0.4 ms in a Release
build, roughly 3x and 8x faster than CPython's `json`. `build/modules/json/benchmarks/json_benchmarks`
times them; `benchmarks/python_json.py` times CPython on the same document.
