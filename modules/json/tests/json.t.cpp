#include <gtest/gtest.h>

#include "json.h"

#include <cmath>
#include <string>

using namespace pyish;

TEST(JsonModuleTest, ReturnsModuleName) {
    EXPECT_EQ(pyish::json::module_name(), "json");
}

TEST(JsonModuleTest, LoadsScalarsAndContainers) {
    AnyObject value = pyish::json::loads(R"({"name":"rick","count":3,"items":[true,null,2.5]})");

    ASSERT_TRUE(value.is<Dict>());
    const Dict& object = value.as<Dict>();
    EXPECT_EQ(object.at("name").as<str>().utf8(), "rick");
    EXPECT_EQ(object.at("count").as<Int>().to_string(), "3");

    ASSERT_TRUE(object.at("items").is<List>());
    const List& items = object.at("items").as<List>();
    EXPECT_TRUE(items.at(0).as<Bool>().value());
    EXPECT_TRUE(items.at(1).is<NoneType>());
    EXPECT_EQ(items.at(2).as<Float>().to_string(), "2.5");
}

TEST(JsonModuleTest, DumpsRoundTripsJsonTypes) {
    Dict payload{
        {"name", "rick"},
        {"count", 3},
        {"items", List{true, None, 2.5}},
    };

    str encoded = pyish::json::dumps(AnyObject(payload));
    AnyObject decoded = pyish::json::loads(encoded);

    ASSERT_TRUE(decoded.is<Dict>());
    EXPECT_TRUE(decoded.as<Dict>() == payload);
}

TEST(JsonModuleTest, DumpsRejectsUnsupportedTypes) {
    // As Python: TypeError for what JSON cannot hold.
    try {
        (void)pyish::json::dumps(AnyObject(Set{1, 2}));
        FAIL();
    } catch (const TypeError& e) {
        EXPECT_STREQ(e.what(), "Object of type set is not JSON serializable");
    }
    try {
        (void)pyish::json::dumps(AnyObject(Dict{{Tuple{1, 2}, "bad"}}));
        FAIL();
    } catch (const TypeError& e) {
        EXPECT_STREQ(e.what(), "keys must be str, int, float, bool or None, not tuple");
    }
    EXPECT_EQ(pyish::json::dumps(AnyObject(Dict{{Tuple{1, 2}, "x"}, {"k", 1}}), {.skipkeys = true}).utf8(), R"({"k": 1})");
    EXPECT_THROW((void)pyish::json::dumps(AnyObject(Float(NAN)), {.allow_nan = false}), ValueError);
}

TEST(JsonModuleTest, DumpsAsPython) {
    using pyish::json::dumps;
    const AnyObject value(Dict{{"b", List{1, 2.5, None}}, {"a", Dict{}}, {"é", true}});
    EXPECT_EQ(dumps(value).utf8(), R"({"b": [1, 2.5, null], "a": {}, "\u00e9": true})");
    EXPECT_EQ(dumps(value, {.ensure_ascii = false, .separators = pyish::json::compact}).utf8(),
              "{\"b\":[1,2.5,null],\"a\":{},\"\xc3\xa9\":true}");
    EXPECT_EQ(dumps(value, {.indent = 2, .sort_keys = true}).utf8(),
              "{\n  \"a\": {},\n  \"b\": [\n    1,\n    2.5,\n    null\n  ],\n  \"\\u00e9\": true\n}");
    EXPECT_EQ(dumps(AnyObject(Dict{{2, "a"}, {true, "b"}, {None, "c"}, {1.5, "d"}})).utf8(),
              R"({"2": "a", "true": "b", "null": "c", "1.5": "d"})");
    // 1 and True are one key, in Python as here.
    EXPECT_EQ(dumps(AnyObject(Dict{{1, "a"}, {true, "b"}})).utf8(), R"({"1": "b"})");
    EXPECT_EQ(dumps(AnyObject(List{1e16, 1e-05, 0.1})).utf8(), "[1e+16, 1e-05, 0.1]");
    EXPECT_EQ(dumps(AnyObject(str("\x01\x7f\xf0\x9f\x98\x80"))).utf8(), R"("\u0001\u007f\ud83d\ude00")");
    EXPECT_EQ(dumps(AnyObject(Set{1}), {.default_ = [](const AnyObject&) { return AnyObject(List{"set"}); }}).utf8(),
              R"(["set"])");
}

TEST(JsonModuleTest, LoadsReportsDecodeErrors) {
    EXPECT_THROW((void)pyish::json::loads("{]"), pyish::json::JSONDecodeError);
}

TEST(JsonModuleTest, DuplicateKeysKeepFirstPositionAndLastValue) {
    const AnyObject value = pyish::json::loads(R"({"a":1,"b":2,"a":3})");
    const Dict& dict = value.as<Dict>();
    EXPECT_EQ(dict.size(), 2u);
    EXPECT_EQ(dict.key_at(0).value().as<str>().utf8(), "a");
    EXPECT_EQ(dict.at("a").as<Int>().to_int64(), 3);
    EXPECT_EQ(pyish::json::dumps(value).utf8(), R"({"a": 3, "b": 2})");

    // Large objects take the indexed path.
    std::string text = "{";
    for (int i = 0; i < 20; ++i) {
        text += "\"k" + std::to_string(i) + "\":" + std::to_string(i) + ",";
    }
    text += "\"k5\":99}";
    const AnyObject large_value = pyish::json::loads(text);
    const Dict& large = large_value.as<Dict>();
    EXPECT_EQ(large.size(), 20u);
    EXPECT_EQ(large.at("k5").as<Int>().to_int64(), 99);
}

TEST(JsonModuleTest, BigNumbersAreExactAndRoundTrip) {
    for (const char* text : {"123456789012345678901234567890", "-9223372036854775809",
                             "18446744073709551615", "[4611686018427387904,-4611686018427387905]"}) {
        EXPECT_EQ(pyish::json::dumps(pyish::json::loads(text), {.separators = pyish::json::compact}).utf8(), text);
    }
    EXPECT_EQ(pyish::json::loads("123456789012345678901234567890").as<Int>().to_string(),
              "123456789012345678901234567890");
    EXPECT_TRUE(std::isinf(pyish::json::loads("1e400").as<Float>().value()));
    EXPECT_TRUE(std::isinf(pyish::json::loads("-1e400").as<Float>().value()));
}

TEST(JsonModuleTest, NonFiniteFloatsAsPython) {
    // json.dumps(allow_nan=True), Python's default, and json.loads accept JavaScript's names.
    EXPECT_EQ(pyish::json::dumps(pyish::json::loads("[NaN, Infinity, -Infinity]")).utf8(), "[NaN, Infinity, -Infinity]");
    EXPECT_TRUE(std::isnan(pyish::json::loads("NaN").as<Float>().value()));
    EXPECT_EQ(pyish::json::loads("-Infinity").as<Float>().value(), -INFINITY);
}
