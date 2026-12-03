#include "pyish.h"
#include <gtest/gtest.h>
#include <stdexcept>
#include <iostream>
#include <memory>
using namespace pyish;

// ——— Custom object for testing ———
struct CustomObject : object<CustomObject> {
    std::string data;
    InstanceDict __dict__;

    explicit CustomObject(const std::string& d) : data(d) {}
    CustomObject(int i) : data(std::to_string(i)) {}  // ← allows CustomObject(123)

    str __repr__() const { return str("CustomObject(") + str(data) + str(")"); }
    str __str__() const { return str("CustomObject(") + str(data) + str(")"); }
    bool __bool__() const { return !data.empty(); }
    std::size_t __hash__() const { return std::hash<std::string>{}(data); }

    bool __eq__(const CustomObject& other) const { return data == other.data; }
    bool __lt__(const CustomObject& other) const { return data < other.data; }
    bool __le__(const CustomObject& other) const { return data <= other.data; }
    bool __gt__(const CustomObject& other) const { return data > other.data; }
    bool __ge__(const CustomObject& other) const { return data >= other.data; }
};

struct IdentityOnlyObject : object<IdentityOnlyObject> {
    int value;

    explicit IdentityOnlyObject(int v) : value(v) {}
};

struct CallableObject : object<CallableObject> {
    AnyObject __call__() const { return AnyObject(str("called")); }
};

struct PersonObject : object<PersonObject> {
    std::string name;
    InstanceDict __dict__;

    explicit PersonObject(std::string value) : name(std::move(value)) {}
};

template<typename T>
struct NumericObject : object<NumericObject<T>> {
    T value;

    NumericObject() : value{} {}
    explicit NumericObject(T v) : value(v) {}

    // CRTP special methods
    str __repr__() const { 
        std::cerr << "numeric object::__repr__\n";
        std::cerr << "value=" << value << "\n";

        return str(std::to_string(value)); 
    }
    str __str__() const { return str(std::to_string(value)); }
    bool __bool__() const { return static_cast<bool>(value); }
    std::size_t __hash__() const { return std::hash<T>{}(value); }

    bool __eq__(const NumericObject& other) const { return value == other.value; }
    bool __lt__(const NumericObject& other) const {
        if constexpr (std::is_floating_point_v<T>) {
            if (std::isnan(value) || std::isnan(other.value)) {
                throw std::runtime_error("'<>' not supported with NaN");
            }
        }
        return value < other.value;
    }

    bool __le__(const NumericObject& other) const { return value <= other.value; }
    bool __gt__(const NumericObject& other) const { return value > other.value; }
    bool __ge__(const NumericObject& other) const { return value >= other.value; }
};

static_assert(detail::has_repr_v<NumericObject<int>>, "NumericObject<int> should have __repr__");
static_assert(detail::has_repr_v<CustomObject>, "CustomObject should have __repr__");


//template class pyish::object<CustomObject>;
//template class pyish::object<NumericObject<int>>;
//template class pyish::object<NumericObject<double>>;


TEST(ObjectTest, HasReprDebug) {
    std::cerr << "has_repr_v<str>: " << pyish::detail::has_repr_v<pyish::str> << "\n";
    std::cerr << "has_repr_v<CustomObject>: " << pyish::detail::has_repr_v<CustomObject> << "\n";
    std::cerr << "has_repr_v<NumericObject<int>>: " << pyish::detail::has_repr_v<NumericObject<int>> << "\n";
    std::cerr << "has_repr_v<NoneType>: " << pyish::detail::has_repr_v<pyish::NoneType> << "\n";
    SUCCEED();
}


// ——— Test: NoneType ———
TEST(ObjectTest, NoneRepr) {
    EXPECT_EQ(None.repr(), str("None"));
}

TEST(ObjectTest, NoneToStr) {
    EXPECT_EQ(None.to_str(), str("None"));
}

TEST(ObjectTest, NoneIsTrue) {
    EXPECT_FALSE(None.is_true());
}

TEST(ObjectTest, NoneHash) {
    EXPECT_EQ(None.hash(), 0u);
}

TEST(ObjectTest, NoneEquality) {
    EXPECT_TRUE(None == None);
    EXPECT_FALSE(None != None);
    EXPECT_FALSE(None == CustomObject("x"));
    EXPECT_FALSE(CustomObject("x") == None);
}

TEST(ObjectTest, NoneComparison) {
    EXPECT_THROW((void)(None < None), std::runtime_error);
    EXPECT_THROW((void)(None <= None), std::runtime_error);
    EXPECT_THROW((void)(None > None), std::runtime_error);
    EXPECT_THROW((void)(None >= None), std::runtime_error);
}

// ——— Test: str ———
TEST(ObjectTest, StrRepr) {
    EXPECT_EQ(str("hello").repr(), str("\"hello\""));
    EXPECT_EQ(str("").repr(), str("\"\""));
}

TEST(ObjectTest, StrToStr) {
    EXPECT_EQ(str("world").to_str(), str("world"));
}

TEST(ObjectTest, StrIsTrue) {
    EXPECT_TRUE(str("x").is_true());
    EXPECT_FALSE(str("").is_true());
}

TEST(ObjectTest, StrHash) {
    str s = "test";
    EXPECT_EQ(s.hash(), std::hash<std::string>{}(s.utf8()));
}

TEST(ObjectTest, StrEquality) {
    str a = "hello";
    str b = "hello";
    str c = "world";
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
    EXPECT_FALSE(a == NumericObject<int>{42});
}

TEST(ObjectTest, StrComparison) {
    str a = "a";
    str b = "b";
    EXPECT_THROW((void)(a < NumericObject<int>{2}), std::runtime_error);
    EXPECT_TRUE(a < b);
    EXPECT_FALSE(b < a);
}

// ——— Test: NumericObject (int) ———
TEST(ObjectTest, IntRepr) {
    EXPECT_EQ(NumericObject<int>{42}.repr(), str("42"));
    EXPECT_EQ(NumericObject<int>{0}.repr(), str("0"));
    EXPECT_EQ(NumericObject<int>{-5}.repr(), str("-5"));
}

TEST(ObjectTest, IntToStr) {
    EXPECT_EQ(NumericObject<int>{10}.to_str(), str("10"));
}

TEST(ObjectTest, IntIsTrue) {
    EXPECT_TRUE(NumericObject<int>{1}.is_true());
    EXPECT_FALSE(NumericObject<int>{0}.is_true());
    EXPECT_TRUE(NumericObject<int>{-1}.is_true());
}

TEST(ObjectTest, IntHash) {
    EXPECT_EQ(NumericObject<int>{123}.hash(), std::hash<int>{}(123));
}

TEST(ObjectTest, IntEquality) {
    EXPECT_TRUE(NumericObject<int>{42} == NumericObject<int>{42});
    EXPECT_FALSE(NumericObject<int>{42} == NumericObject<int>{43});
    EXPECT_FALSE(NumericObject<int>{42} == str("42"));
}

TEST(ObjectTest, IntComparison) {
    EXPECT_THROW((void)(NumericObject<int>{1} < str("2")), std::runtime_error);
    EXPECT_TRUE(NumericObject<int>{1} < NumericObject<int>{2});
    EXPECT_FALSE(NumericObject<int>{2} < NumericObject<int>{1});
}

// ——— Test: NumericObject (double) ———
TEST(ObjectTest, DoubleEquality) {
    EXPECT_TRUE(NumericObject<double>{3.14} == NumericObject<double>{3.14});
    EXPECT_FALSE(NumericObject<double>{3.14} == NumericObject<double>{3.15});
}

TEST(ObjectTest, DoubleComparison) {
    EXPECT_FALSE(NumericObject<double>{1.0} < NumericObject<double>{1});
    EXPECT_TRUE(NumericObject<double>{1.0} < NumericObject<double>{2.0});
}

// ——— Test: CustomObject (non-numeric CRTP) ———
TEST(ObjectTest, CustomRepr) {
    CustomObject obj("test");
    EXPECT_EQ(obj.repr(), str("CustomObject(test)"));
}

TEST(ObjectTest, CustomToStr) {
    CustomObject obj("hello");
    EXPECT_EQ(obj.to_str(), str("CustomObject(hello)"));
}

TEST(ObjectTest, CustomIsTrue) {
    EXPECT_TRUE(CustomObject("x").is_true());
    EXPECT_FALSE(CustomObject("").is_true());
}

TEST(ObjectTest, CustomHash) {
    EXPECT_EQ(CustomObject("key").hash(), std::hash<std::string>{}("key"));
}

TEST(ObjectTest, CustomEquality) {
    CustomObject a("match"), b("match"), c("diff");
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
    EXPECT_FALSE(a == CustomObject(123));  // not equal
}

TEST(ObjectTest, CustomComparison) {
    CustomObject a("a"), b("b");
    EXPECT_TRUE(a < b);
    EXPECT_TRUE(a <= b);
    EXPECT_FALSE(a > b);
    EXPECT_FALSE(a >= b);
    EXPECT_THROW((void)(a < str("x")), std::runtime_error);
}

// ——— Test: Mixed Type Handling (Python Semantics) ———
TEST(ObjectTest, MixedEquality) {
    EXPECT_FALSE(str("a") == NumericObject<int>{42});
    EXPECT_FALSE(NumericObject<int>{42} == str("a"));
}

TEST(ObjectTest, MixedComparison) {
    EXPECT_THROW((void)(str("a") < NumericObject<int>{2}), std::runtime_error);
    EXPECT_THROW((void)(NumericObject<int>{1} < str("2")), std::runtime_error);
    EXPECT_THROW((void)(CustomObject("a") < NumericObject<int>{1}), std::runtime_error);
}

// ——— Test: is() / is_not() ———
TEST(ObjectTest, IsIdentity) {
    NoneType n1, n2;
    EXPECT_TRUE(n1.is(n1));
    EXPECT_FALSE(n1.is(n2));
    EXPECT_FALSE(None.is(CustomObject("x")));
}

TEST(ObjectTest, IsNotIdentity) {
    EXPECT_FALSE(None.is_not(None));
    EXPECT_TRUE(None.is_not(NumericObject<int>{0}));
}

TEST(ObjectTest, IsCustomType) {
    CustomObject a("x"), b("y");
    EXPECT_TRUE(a.is(a));
    EXPECT_FALSE(a.is(b));
    EXPECT_FALSE(a.is(str("x")));
}

TEST(ObjectTest, FallbackEqualityUsesIdentity) {
    IdentityOnlyObject a(1);
    IdentityOnlyObject b(1);
    IdentityOnlyObject& alias = a;

    EXPECT_TRUE(a == alias);
    EXPECT_FALSE(a == b);
    EXPECT_TRUE(a != b);
}

TEST(ObjectTest, TypeRuntimeHelpers) {
    CustomObject obj("x");
    AnyObject boxed(str("hello"));

    Type custom_type = type_(obj);
    Type str_type = Type::of<str>();

    EXPECT_TRUE(custom_type == Type::of<CustomObject>());
    EXPECT_TRUE(type_(boxed) == str_type);
    EXPECT_TRUE(isinstance(obj, custom_type));
    EXPECT_TRUE(isinstance(boxed, str_type));
    EXPECT_FALSE(isinstance(obj, str_type));
    EXPECT_TRUE(issubclass(custom_type, Type::of<CustomObject>()));
    EXPECT_FALSE(issubclass(custom_type, str_type));
}

TEST(ObjectTest, AttributeStorageAndLookup) {
    CustomObject obj("value");

    setattr(obj, "color", AnyObject("red"));
    EXPECT_TRUE(hasattr(obj, "color"));
    EXPECT_EQ(getattr(obj, "color").as<str>().utf8(), "red");
    EXPECT_EQ(getattr(obj, "missing", AnyObject("fallback")).as<str>().utf8(), "fallback");

    Dict snapshot = vars(obj);
    EXPECT_TRUE(snapshot.contains("color"));
    EXPECT_EQ(snapshot.at("color").as<str>().utf8(), "red");

    delattr(obj, "color");
    EXPECT_FALSE(hasattr(obj, "color"));
    EXPECT_THROW((void)getattr(obj, "color"), AttributeError);
}

TEST(ObjectTest, AttributesBelongToTheObject) {
    auto first = std::make_unique<CustomObject>("first");
    setattr(*first, "color", AnyObject("red"));

    // A copy gets its own attributes; changing one does not change the other.
    CustomObject copy = *first;
    EXPECT_EQ(getattr(copy, "color").as<str>().utf8(), "red");
    setattr(copy, "color", AnyObject("blue"));
    EXPECT_EQ(getattr(*first, "color").as<str>().utf8(), "red");

    // A move takes them along.
    CustomObject moved = std::move(copy);
    EXPECT_EQ(getattr(moved, "color").as<str>().utf8(), "blue");

    // They die with the object: a new object, even at a reused address, starts with none.
    first.reset();
    auto second = std::make_unique<CustomObject>("second");
    EXPECT_FALSE(hasattr(*second, "color"));
    EXPECT_EQ(vars(*second).size(), 0u);
    EXPECT_THROW(delattr(*second, "color"), AttributeError);
}

TEST(ObjectTest, TypesWithoutInstanceDictHaveNoAttributes) {
    static_assert(runtime_detail::has_instance_dict_v<CustomObject>);
    static_assert(!runtime_detail::has_instance_dict_v<IdentityOnlyObject>);
    static_assert(!runtime_detail::has_instance_dict_v<Int>);
    static_assert(sizeof(CustomObject) == sizeof(std::string) + sizeof(void*));

    IdentityOnlyObject plain(1);
    EXPECT_FALSE(hasattr(plain, "color"));
    EXPECT_THROW((void)getattr(plain, "color"), AttributeError);
}

TEST(ObjectTest, CallableAndDescriptorSupport) {
    CallableObject callable_obj;
    PersonObject person("Ada");

    EXPECT_TRUE(callable(callable_obj));
    EXPECT_FALSE(callable(person));
    EXPECT_TRUE(callable(AnyObject(callable_obj)));

    setattr(person, "name_value", AnyObject(property(
        [](const PersonObject& value) { return str(value.name); },
        [](PersonObject& value, const AnyObject& replacement) {
            value.name = replacement.as<str>().utf8();
        })));

    EXPECT_EQ(getattr(person, "name_value").as<str>().utf8(), "Ada");
    setattr(person, "name_value", AnyObject("Grace"));
    EXPECT_EQ(person.name, "Grace");
    EXPECT_EQ(getattr(person, "name_value").as<str>().utf8(), "Grace");
}

// ——— Test: Edge Cases & Fallbacks ———
TEST(ObjectTest, EmptyStringIsTrueFalse) {
    EXPECT_FALSE(str("").is_true());
    EXPECT_TRUE(str(" ").is_true());
}

TEST(ObjectTest, ZeroHash) {
    EXPECT_EQ(NumericObject<int>{0}.hash(), 0u);
    EXPECT_EQ(NumericObject<double>{0.0}.hash(), std::hash<double>{}(0.0));
}

TEST(ObjectTest, NegativeIntHash) {
    EXPECT_EQ(NumericObject<int>{-42}.hash(), std::hash<int>{}(-42));
}

TEST(ObjectTest, NaNDouble) {
    double nan = std::numeric_limits<double>::quiet_NaN();
    EXPECT_THROW((void)(NumericObject<double>{nan} < NumericObject<double>{nan}), std::runtime_error);
}

// ——— Test: Template Instantiation Safety ———
TEST(ObjectTest, InstantiationsCompile) {
    object<NoneType> n = None;
    str s("test");
    NumericObject<int> i{42};
    EXPECT_EQ(n.repr(), str("None"));
    EXPECT_EQ(s.repr(), str("\"test\""));
    std::cerr << "has_repr_v<NumericObject<int>> in repr() = " << pyish::detail::has_repr_v<NumericObject<int>> << "\n";
   std::cerr << "Direct repr = [" << NumericObject<int>{42}.__repr__().utf8() << "]\n";
   std::cerr << "Via object repr = [" << i.repr().utf8() << "]\n";
   std::cerr << "str repr = [" << str("test").__repr__().utf8() << "]\n";
   std::cerr << "Via object str repr = [" << s.repr().utf8() << "]\n";
   std::cerr << "i.repr=[" << i.repr().utf8() << "]\n";
   EXPECT_EQ(i.repr().utf8(), std::string("42"));
}
