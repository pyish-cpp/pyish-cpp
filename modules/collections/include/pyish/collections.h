#pragma once

// Python's collections module: deque, Counter, defaultdict and OrderedDict.
//
// Counter, defaultdict and OrderedDict keep their items in insertion order in a typed hash
// table, so values change in place: counts["word"] += 1, groups["k"].append(x). The parts
// that are not on a hot path (repr, most_common, Counter arithmetic, deque's rarer methods)
// are compiled into the pyish-collections library.

#include <pyish/builtins/builtins.h>
#include <pyish/collections/ordered_table.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish::collections {

namespace detail {

// Calls fn(item) for each item of an iterable: a range-for when it has begin()/end(), else
// Python's iter()/__next__.
template<typename Iterable, typename Fn>
void for_each_item(const Iterable& iterable, Fn&& fn) {
    if constexpr (pyish::detail::has_begin_end_v<Iterable>) {
        for (auto&& item : iterable) {
            fn(pyish::detail::loop_item_object(item));
        }
    } else {
        auto it = iter(iterable);
        while (true) {
            AnyObject item;
            try {
                item = it.__next__();
            } catch (const StopIteration&) {
                return;
            }
            fn(item);
        }
    }
}

// A range over a table, with len() (what keys(), values() and items() return).
template<typename It>
struct table_view {
    It first;
    It last;
    std::size_t count;
    It begin() const { return first; }
    It end() const { return last; }
    std::size_t size() const noexcept { return count; }
};

} // namespace detail

// ——— deque ———

// A double-ended queue: O(1) appends and pops at both ends and O(1) indexing (a ring
// buffer, where CPython's is a list of blocks). With maxlen, appending to a full deque drops
// an item from the other end.
class deque : public object<deque> {
    template<typename Self, typename Ref>
    class iterator_t;

public:
    using size_type = std::size_t;
    using value_type = AnyObject;
    using iterator = iterator_t<deque, AnyObject&>;
    using const_iterator = iterator_t<const deque, const AnyObject&>;

    deque() = default;
    deque(std::initializer_list<AnyObject> items, std::optional<size_type> maxlen = std::nullopt)
        : maxlen_(maxlen) {
        for (const AnyObject& item : items) append(item);
    }
    // deque(iterable), deque(iterable, maxlen): from a List, str, range, ...
    template<typename Iterable,
        typename = std::enable_if_t<!std::is_same_v<std::decay_t<Iterable>, deque>>>
    explicit deque(const Iterable& iterable, std::optional<size_type> maxlen = std::nullopt)
        : maxlen_(maxlen) {
        extend(iterable);
    }

    size_type size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    std::optional<size_type> maxlen() const noexcept { return maxlen_; }

    void append(AnyObject item) {
        if (maxlen_ && size_ == *maxlen_) {
            if (*maxlen_ == 0) return;
            drop_front_();
        }
        grow_if_full_();
        buf_[(head_ + size_) & mask_()] = std::move(item);
        ++size_;
        ++version_;
    }
    void appendleft(AnyObject item) {
        if (maxlen_ && size_ == *maxlen_) {
            if (*maxlen_ == 0) return;
            drop_back_();
        }
        grow_if_full_();
        head_ = (head_ - 1) & mask_();
        buf_[head_] = std::move(item);
        ++size_;
        ++version_;
    }
    AnyObject pop() {
        if (size_ == 0) throw IndexError("pop from an empty deque");
        AnyObject item = std::move(buf_[(head_ + size_ - 1) & mask_()]);
        drop_back_();
        return item;
    }
    AnyObject popleft() {
        if (size_ == 0) throw IndexError("pop from an empty deque");
        AnyObject item = std::move(buf_[head_]);
        drop_front_();
        return item;
    }

    template<typename Iterable>
    void extend(const Iterable& iterable) {
        if constexpr (std::is_same_v<Iterable, deque>) {
            if (&iterable == this) {
                const deque copy = iterable;
                extend(copy);
                return;
            }
        }
        detail::for_each_item(iterable, [&](const AnyObject& item) { append(item); });
    }
    template<typename Iterable>
    void extendleft(const Iterable& iterable) {
        if constexpr (std::is_same_v<Iterable, deque>) {
            if (&iterable == this) {
                const deque copy = iterable;
                extendleft(copy);
                return;
            }
        }
        detail::for_each_item(iterable, [&](const AnyObject& item) { appendleft(item); });
    }

    void rotate(long long n = 1);
    void clear() noexcept;
    size_type count(const AnyObject& value) const;
    size_type index(const AnyObject& value, long long start = 0,
                    long long stop = std::numeric_limits<long long>::max()) const;
    void insert(long long i, AnyObject value);
    void remove(const AnyObject& value);
    void reverse() noexcept;
    deque copy() const { return *this; }

    // d[i], d[-1]: IndexError("deque index out of range") outside the deque.
    const AnyObject& operator[](long long i) const { return buf_[physical_(i)]; }
    AnyObject& operator[](long long i) { return buf_[physical_(i)]; }
    AnyObject __getitem__(const Int& i) const { return (*this)[i.to_int64()]; }
    void __setitem__(const Int& i, AnyObject value) { (*this)[i.to_int64()] = std::move(value); }
    void __delitem__(const Int& i);

    bool contains(const AnyObject& value) const;
    bool __contains__(const AnyObject& value) const { return contains(value); }

    deque operator+(const deque& other) const;

    bool operator==(const deque& other) const;
    bool operator!=(const deque& other) const { return !(*this == other); }
    bool operator<(const deque& other) const;
    bool operator>(const deque& other) const { return other < *this; }
    bool operator<=(const deque& other) const { return !(other < *this); }
    bool operator>=(const deque& other) const { return !(*this < other); }
    bool __eq__(const deque& other) const { return *this == other; }
    bool __lt__(const deque& other) const { return *this < other; }

    bool __bool__() const noexcept { return size_ != 0; }
    std::size_t __hash__() const { throw TypeError("unhashable type: 'collections.deque'"); }
    str __repr__() const;
    str __str__() const { return __repr__(); }

    // for (const AnyObject& item : d): RuntimeError("deque mutated during iteration") if the
    // deque gains or loses items in the loop (setting d[i] is fine), as Python's.
    iterator begin() noexcept { return iterator(this, 0); }
    iterator end() noexcept { return iterator(this, npos_); }
    const_iterator begin() const noexcept { return const_iterator(this, 0); }
    const_iterator end() const noexcept { return const_iterator(this, npos_); }

private:
    static constexpr size_type npos_ = static_cast<size_type>(-1);

    template<typename Self, typename Ref>
    class iterator_t {
    public:
        using value_type = AnyObject;
        using reference = Ref;
        using difference_type = std::ptrdiff_t;
        using pointer = std::remove_reference_t<Ref>*;
        using iterator_category = std::forward_iterator_tag;

        iterator_t() = default;
        iterator_t(Self* d, size_type i) noexcept : d_(d), i_(i), version_(d->version_) {}

        Ref operator*() const { return d_->buf_[(d_->head_ + i_) & d_->mask_()]; }
        iterator_t& operator++() {
            check_();
            ++i_;
            return *this;
        }
        iterator_t operator++(int) {
            iterator_t old = *this;
            ++*this;
            return old;
        }
        friend bool operator==(const iterator_t& a, const iterator_t& b) {
            if (b.i_ == npos_) return a.i_ == npos_ || a.at_end_();
            if (a.i_ == npos_) return b.at_end_();
            return a.i_ == b.i_;
        }

    private:
        void check_() const {
            if (d_->version_ != version_) throw RuntimeError("deque mutated during iteration");
        }
        bool at_end_() const {
            check_();
            return i_ >= d_->size_;
        }

        Self* d_ = nullptr;
        size_type i_ = 0;
        std::uint64_t version_ = 0;
    };

    size_type mask_() const noexcept { return buf_.size() - 1; }
    size_type physical_(long long i) const {
        const long long n = static_cast<long long>(size_);
        if (i < 0) i += n;
        if (i < 0 || i >= n) throw IndexError("deque index out of range");
        return (head_ + static_cast<size_type>(i)) & mask_();
    }
    void grow_if_full_() {
        if (size_ == buf_.size()) grow_();
    }
    void grow_();
    void drop_front_() noexcept {
        buf_[head_] = AnyObject();
        head_ = (head_ + 1) & mask_();
        --size_;
        ++version_;
    }
    void drop_back_() noexcept {
        buf_[(head_ + size_ - 1) & mask_()] = AnyObject();
        --size_;
        ++version_;
    }

    std::vector<AnyObject> buf_;  // capacity: 0 or a power of two
    size_type head_ = 0;
    size_type size_ = 0;
    std::optional<size_type> maxlen_;
    std::uint64_t version_ = 0;
};

// ——— Counter ———

class Counter;

namespace detail {

// What counts["key"] gives a Counter that can change: the count (0 for a missing key, which
// reading does not add, as in Python), as an Int, so it reads, prints and compares as one.
// Assigning or += writes the count back: counts["a"] += 1.
class count_ref : public Int {
public:
    count_ref(Counter& counter, const key_arg& key);
    count_ref(const count_ref&) = default;

    count_ref& operator=(const Int& count);
    count_ref& operator=(const count_ref& other) { return *this = static_cast<const Int&>(other); }
    count_ref& operator+=(const Int& n);
    count_ref& operator-=(const Int& n);
    count_ref& operator++() { return *this += Int(1); }
    count_ref& operator--() { return *this -= Int(1); }

private:
    Int& slot_();

    Counter* counter_;
    ObjectKey key_;
    Int* slot_ptr_;           // the count in the table, while version_ is current
    std::uint64_t version_;
};

} // namespace detail

// A dict of counts. Missing keys count 0; arithmetic (+, -, &, |) keeps positive counts.
class Counter : public object<Counter> {
    using table = detail::ordered_table<Int>;

public:
    using size_type = std::size_t;
    using key_iterator = detail::table_iterator<table, detail::dict_messages, detail::get_key>;
    using value_iterator = detail::table_iterator<table, detail::dict_messages, detail::get_value>;
    using item_iterator = detail::table_iterator<table, detail::dict_messages, detail::get_item>;
    using const_iterator = key_iterator;
    using iterator = key_iterator;

    Counter() = default;
    // Counter{{"a", 2}, {"b", 1}}: counts given, as Python's Counter({'a': 2, 'b': 1}).
    Counter(std::initializer_list<std::pair<ObjectKey, Int>> counts) {
        for (const auto& [key, count] : counts) table_.set(key, count);
    }
    // Counter(iterable): counts its items, as Python's Counter('abracadabra').
    template<typename Iterable,
        typename = std::enable_if_t<!std::is_same_v<std::decay_t<Iterable>, Counter>>>
    explicit Counter(const Iterable& iterable) { update(iterable); }

    static Counter fromkeys(const AnyObject&) {
        throw NotImplementedError("Counter.fromkeys() is undefined.  Use Counter(iterable) instead.");
    }

    size_type size() const noexcept { return table_.size(); }
    bool empty() const noexcept { return table_.empty(); }

    // counts[key]: the count, 0 if missing. On a non-const Counter it can be assigned or
    // incremented: counts["a"] += 1.
    Int operator[](const detail::key_arg& key) const {
        const Int* found = table_.find(key);
        return found ? *found : Int(0);
    }
    detail::count_ref operator[](const detail::key_arg& key) { return detail::count_ref(*this, key); }

    Int get(const detail::key_arg& key, const Int& default_value) const {
        const Int* found = table_.find(key);
        return found ? *found : default_value;
    }
    AnyObject get(const detail::key_arg& key) const {
        const Int* found = table_.find(key);
        return found ? AnyObject(*found) : AnyObject(None);
    }
    void set(const detail::key_arg& key, Int count) { table_.set(key, std::move(count)); }
    bool contains(const detail::key_arg& key) const { return table_.find(key) != nullptr; }
    bool __contains__(const detail::key_arg& key) const { return contains(key); }
    bool erase(const detail::key_arg& key) { return table_.erase(key); }
    Int pop(const detail::key_arg& key);
    Int pop(const detail::key_arg& key, const Int& default_value);
    Tuple popitem();
    void clear() noexcept { table_.clear(); }
    Counter copy() const { return *this; }

    // Adds one per item of an iterable, or each count of a Counter or Dict.
    template<typename Iterable>
    void update(const Iterable& iterable) {
        if constexpr (std::is_same_v<Iterable, Counter>) {
            update_counts_(iterable, 1);
        } else if constexpr (std::is_same_v<Iterable, Dict>) {
            update_dict_(iterable, 1);
        } else {
            if constexpr (pyish::detail::has_size_method<Iterable>::value) {
                if (table_.empty()) table_.reserve(iterable.size() / 4);
            }
            detail::for_each_item(iterable, [&](const AnyObject& item) { add_one_(ObjectKey(item)); });
        }
    }
    // Subtracts: counts can go to zero and below.
    template<typename Iterable>
    void subtract(const Iterable& iterable) {
        if constexpr (std::is_same_v<Iterable, Counter>) {
            update_counts_(iterable, -1);
        } else if constexpr (std::is_same_v<Iterable, Dict>) {
            update_dict_(iterable, -1);
        } else {
            detail::for_each_item(iterable, [&](const AnyObject& item) {
                Int& count = table_.find_or_insert(ObjectKey(item), [] { return Int(0); });
                count = count - Int(1);
            });
        }
    }

    // The n most common (key, count) tuples, most common first; ties in insertion order.
    List most_common() const;
    List most_common(size_type n) const;
    // Each key repeated by its count (counts below one give nothing), in insertion order.
    List elements() const;
    Int total() const;

    Counter operator+(const Counter& other) const;
    Counter operator-(const Counter& other) const;
    Counter operator&(const Counter& other) const;
    Counter operator|(const Counter& other) const;
    Counter operator+() const;
    Counter operator-() const;
    Counter& operator+=(const Counter& other);
    Counter& operator-=(const Counter& other);
    Counter& operator&=(const Counter& other);
    Counter& operator|=(const Counter& other);

    // As Python 3.10+: missing keys count as zero. <= is "every count at most the other's".
    bool operator==(const Counter& other) const;
    bool operator!=(const Counter& other) const { return !(*this == other); }
    bool operator<=(const Counter& other) const;
    bool operator>=(const Counter& other) const { return other <= *this; }
    bool operator<(const Counter& other) const { return *this <= other && *this != other; }
    bool operator>(const Counter& other) const { return other < *this; }
    bool __eq__(const Counter& other) const { return *this == other; }
    bool __lt__(const Counter& other) const { return *this < other; }

    bool __bool__() const noexcept { return !table_.empty(); }
    std::size_t __hash__() const { throw TypeError("unhashable type: 'Counter'"); }
    str __repr__() const;
    str __str__() const { return __repr__(); }

    // Iterating gives the keys; keys(), values() and items() as for a dict.
    const_iterator begin() const noexcept { return key_iterator::begin(table_); }
    const_iterator end() const noexcept { return key_iterator::end(table_); }
    detail::table_view<key_iterator> keys() const noexcept {
        return {key_iterator::begin(table_), key_iterator::end(table_), table_.size()};
    }
    detail::table_view<value_iterator> values() const noexcept {
        return {value_iterator::begin(table_), value_iterator::end(table_), table_.size()};
    }
    detail::table_view<item_iterator> items() const noexcept {
        return {item_iterator::begin(table_), item_iterator::end(table_), table_.size()};
    }

    Dict to_dict() const;

private:
    friend class detail::count_ref;

    void add_one_(const detail::key_arg& key) {
        Int& count = table_.find_or_insert(key, [] { return Int(0); });
        std::int64_t v;
        if (count.fits_int64(v) && v < (std::int64_t(1) << 62) - 1) {
            count = Int(v + 1);
        } else {
            count = count + Int(1);
        }
    }
    void update_counts_(const Counter& other, int sign);
    void update_dict_(const Dict& other, int sign);
    Counter keep_positive_() const;

    table table_;
};

// ——— defaultdict ———

// A dict that makes a value for a missing key on counts[key] and keeps it, as Python's
// defaultdict(factory). V is the value type: defaultdict<List> is defaultdict(list), and
// default_factory is V{} unless one is given.
template<typename V>
class defaultdict : public object<defaultdict<V>> {
    using table = detail::ordered_table<V>;

public:
    using size_type = std::size_t;
    using factory_type = std::function<V()>;
    using key_iterator = detail::table_iterator<table, detail::dict_messages, detail::get_key>;
    using value_iterator = detail::table_iterator<table, detail::dict_messages, detail::get_value>;
    using item_iterator = detail::table_iterator<table, detail::dict_messages, detail::get_item>;
    using const_iterator = key_iterator;
    using iterator = key_iterator;

    defaultdict() : factory_([] { return V(); }) {}
    explicit defaultdict(factory_type factory) : factory_(std::move(factory)) {}
    defaultdict(std::initializer_list<std::pair<ObjectKey, V>> items) : defaultdict() {
        for (const auto& [key, value] : items) table_.set(key, value);
    }
    defaultdict(factory_type factory, std::initializer_list<std::pair<ObjectKey, V>> items)
        : factory_(std::move(factory)) {
        for (const auto& [key, value] : items) table_.set(key, value);
    }

    // Python's default_factory; empty (None) makes [] raise KeyError for a missing key.
    const factory_type& default_factory() const noexcept { return factory_; }
    void set_default_factory(factory_type factory) { factory_ = std::move(factory); }

    size_type size() const noexcept { return table_.size(); }
    bool empty() const noexcept { return table_.empty(); }

    // d[key]: the value, made by default_factory and kept if the key is missing.
    V& operator[](const detail::key_arg& key) {
        return table_.find_or_insert(key, [&]() -> V {
            if (!factory_) throw KeyError(key.value().repr().utf8());
            return factory_();
        });
    }
    // Only reads: KeyError for a missing key, as dict's d[key] in an expression would.
    const V& at(const detail::key_arg& key) const {
        if (const V* found = table_.find(key)) return *found;
        throw KeyError(key.value().repr().utf8());
    }
    V& at(const detail::key_arg& key) {
        if (V* found = table_.find(key)) return *found;
        throw KeyError(key.value().repr().utf8());
    }
    // get() does not call the factory, as in Python.
    V get(const detail::key_arg& key, V default_value) const {
        const V* found = table_.find(key);
        return found ? *found : std::move(default_value);
    }
    AnyObject get(const detail::key_arg& key) const {
        const V* found = table_.find(key);
        return found ? AnyObject(*found) : AnyObject(None);
    }
    void set(const detail::key_arg& key, V value) { table_.set(key, std::move(value)); }
    bool contains(const detail::key_arg& key) const { return table_.find(key) != nullptr; }
    bool __contains__(const detail::key_arg& key) const { return contains(key); }
    bool erase(const detail::key_arg& key) { return table_.erase(key); }
    V pop(const detail::key_arg& key) {
        V value{};
        if (!table_.erase(key, &value)) throw KeyError(key.value().repr().utf8());
        return value;
    }
    V setdefault(const detail::key_arg& key, V default_value) {
        return table_.find_or_insert(key, [&] { return std::move(default_value); });
    }
    void clear() noexcept { table_.clear(); }
    defaultdict copy() const { return *this; }

    bool operator==(const defaultdict& other) const {
        if (size() != other.size()) return false;
        for (auto [key, value] : items()) {
            const V* theirs = other.table_.find(key);
            if (!theirs || !(AnyObject(value) == AnyObject(*theirs))) return false;
        }
        return true;
    }
    bool operator!=(const defaultdict& other) const { return !(*this == other); }
    bool operator<(const defaultdict&) const {
        throw TypeError("'<' not supported between instances of 'collections.defaultdict' and 'collections.defaultdict'");
    }
    bool __eq__(const defaultdict& other) const { return *this == other; }

    bool __bool__() const noexcept { return !table_.empty(); }
    std::size_t __hash__() const { throw TypeError("unhashable type: 'collections.defaultdict'"); }
    // defaultdict(<class 'list'>, {"a": [1]}): the class is V's Python type.
    str __repr__() const {
        std::string out = "defaultdict(";
        if (!factory_) {
            out += "None";
        } else if constexpr (std::is_same_v<V, AnyObject>) {
            out += "<function>";
        } else {
            out += "<class '" + pyish::detail::python_type_name(AnyObject(V())) + "'>";
        }
        out += ", {";
        bool first = true;
        for (auto [key, value] : items()) {
            if (!first) out += ", ";
            first = false;
            out += key.repr().utf8() + ": " + AnyObject(value).repr().utf8();
        }
        return str(out + "})");
    }
    str __str__() const { return __repr__(); }

    const_iterator begin() const noexcept { return key_iterator::begin(table_); }
    const_iterator end() const noexcept { return key_iterator::end(table_); }
    detail::table_view<key_iterator> keys() const noexcept {
        return {key_iterator::begin(table_), key_iterator::end(table_), table_.size()};
    }
    detail::table_view<value_iterator> values() const noexcept {
        return {value_iterator::begin(table_), value_iterator::end(table_), table_.size()};
    }
    detail::table_view<item_iterator> items() const noexcept {
        return {item_iterator::begin(table_), item_iterator::end(table_), table_.size()};
    }

    Dict to_dict() const {
        Dict d;
        d.reserve(size());
        for (auto [key, value] : items()) d.set(ObjectKey(key), AnyObject(value));
        return d;
    }

private:
    table table_;
    factory_type factory_;
};

// ——— OrderedDict ———

namespace detail {
struct ordered_dict_messages {
    [[noreturn]] static void changed_size() { throw RuntimeError("OrderedDict mutated during iteration"); }
    [[noreturn]] static void changed_keys() { throw RuntimeError("OrderedDict mutated during iteration"); }
};
} // namespace detail

// A dict that remembers order for equality and can reorder: move_to_end, popitem(last).
// Both are O(1) (moving to the front is O(n)), so it serves as an LRU cache.
class OrderedDict : public object<OrderedDict> {
    using table = detail::ordered_table<AnyObject>;

public:
    using size_type = std::size_t;
    using key_iterator = detail::table_iterator<table, detail::ordered_dict_messages, detail::get_key>;
    using value_iterator = detail::table_iterator<table, detail::ordered_dict_messages, detail::get_value>;
    using item_iterator = detail::table_iterator<table, detail::ordered_dict_messages, detail::get_item>;
    using const_iterator = key_iterator;
    using iterator = key_iterator;

    OrderedDict() = default;
    OrderedDict(std::initializer_list<std::pair<ObjectKey, AnyObject>> items) {
        for (const auto& [key, value] : items) table_.set(key, value);
    }
    explicit OrderedDict(const Dict& d);

    size_type size() const noexcept { return table_.size(); }
    bool empty() const noexcept { return table_.empty(); }

    const AnyObject& at(const detail::key_arg& key) const {
        if (const AnyObject* found = table_.find(key)) return *found;
        throw KeyError(key.value().repr().utf8());
    }
    AnyObject& at(const detail::key_arg& key) {
        if (AnyObject* found = table_.find(key)) return *found;
        throw KeyError(key.value().repr().utf8());
    }
    AnyObject get(const detail::key_arg& key, AnyObject default_value = AnyObject(None)) const {
        const AnyObject* found = table_.find(key);
        return found ? *found : std::move(default_value);
    }
    void set(const detail::key_arg& key, AnyObject value) { table_.set(key, std::move(value)); }
    AnyObject setdefault(const detail::key_arg& key, AnyObject default_value = AnyObject(None)) {
        return table_.find_or_insert(key, [&] { return std::move(default_value); });
    }
    bool contains(const detail::key_arg& key) const { return table_.find(key) != nullptr; }
    bool __contains__(const detail::key_arg& key) const { return contains(key); }
    bool erase(const detail::key_arg& key) { return table_.erase(key); }
    AnyObject pop(const detail::key_arg& key);
    AnyObject pop(const detail::key_arg& key, AnyObject default_value);
    // The last (or first) (key, value): KeyError("dictionary is empty") if there is none.
    Tuple popitem(bool last = true);
    // KeyError(key) if absent.
    void move_to_end(const detail::key_arg& key, bool last = true);
    void update(const OrderedDict& other);
    void update(const Dict& other);
    void clear() noexcept { table_.clear(); }
    OrderedDict copy() const { return *this; }

    // Order matters between OrderedDicts; with a Dict, only the items do.
    bool operator==(const OrderedDict& other) const;
    bool operator!=(const OrderedDict& other) const { return !(*this == other); }
    bool operator==(const Dict& other) const;
    bool operator!=(const Dict& other) const { return !(*this == other); }
    bool operator<(const OrderedDict&) const {
        throw TypeError("'<' not supported between instances of 'collections.OrderedDict' and 'collections.OrderedDict'");
    }
    bool __eq__(const OrderedDict& other) const { return *this == other; }

    bool __bool__() const noexcept { return !table_.empty(); }
    std::size_t __hash__() const { throw TypeError("unhashable type: 'collections.OrderedDict'"); }
    str __repr__() const;
    str __str__() const { return __repr__(); }

    const_iterator begin() const noexcept { return key_iterator::begin(table_); }
    const_iterator end() const noexcept { return key_iterator::end(table_); }
    detail::table_view<key_iterator> keys() const noexcept {
        return {key_iterator::begin(table_), key_iterator::end(table_), table_.size()};
    }
    detail::table_view<value_iterator> values() const noexcept {
        return {value_iterator::begin(table_), value_iterator::end(table_), table_.size()};
    }
    detail::table_view<item_iterator> items() const noexcept {
        return {item_iterator::begin(table_), item_iterator::end(table_), table_.size()};
    }

    Dict to_dict() const;

private:
    table table_;
};

// ——— count_ref, inline ———

namespace detail {

inline count_ref::count_ref(Counter& counter, const key_arg& key)
    : counter_(&counter), key_(key.to_key()),
      slot_ptr_(counter.table_.find(key)), version_(counter.table_.version()) {
    if (slot_ptr_) static_cast<Int&>(*this) = *slot_ptr_;
    else static_cast<Int&>(*this) = Int(0);
}

inline Int& count_ref::slot_() {
    if (!slot_ptr_ || counter_->table_.version() != version_) {
        slot_ptr_ = &counter_->table_.find_or_insert(key_, [] { return Int(0); });
        version_ = counter_->table_.version();
    }
    return *slot_ptr_;
}

inline count_ref& count_ref::operator=(const Int& count) {
    slot_() = count;
    static_cast<Int&>(*this) = count;
    return *this;
}

inline count_ref& count_ref::operator+=(const Int& n) {
    Int& slot = slot_();
    std::int64_t a;
    std::int64_t b;
    std::int64_t sum;
    if (slot.fits_int64(a) && n.fits_int64(b) && !__builtin_add_overflow(a, b, &sum)) {
        slot = Int(sum);
    } else {
        slot = slot + n;
    }
    static_cast<Int&>(*this) = slot;
    return *this;
}

inline count_ref& count_ref::operator-=(const Int& n) {
    Int& slot = slot_();
    slot = slot - n;
    static_cast<Int&>(*this) = slot;
    return *this;
}

} // namespace detail

} // namespace pyish::collections
