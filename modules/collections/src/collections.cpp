// The compiled parts of pyish's collections: those off the hot paths.
#include <pyish/collections.h>

#include <algorithm>
#include <string>
#include <vector>

namespace pyish::collections {

namespace {

std::string repr_of(const AnyObject& value) { return value.repr().utf8(); }

// Python's slice-style clamp of an index argument: negative counts from the end.
long long clamp_index(long long i, long long n) noexcept {
    if (i < 0) {
        i += n;
        if (i < 0) i = 0;
    }
    return i > n ? n : i;
}

} // namespace

// ——— deque ———

void deque::grow_() {
    const size_type cap = buf_.empty() ? 8 : buf_.size() * 2;
    std::vector<AnyObject> bigger(cap);
    for (size_type i = 0; i < size_; ++i) {
        bigger[i] = std::move(buf_[(head_ + i) & mask_()]);
    }
    buf_ = std::move(bigger);
    head_ = 0;
}

void deque::rotate(long long n) {
    if (size_ <= 1) return;
    const long long len = static_cast<long long>(size_);
    n %= len;
    if (n < 0) n += len;
    if (n == 0) return;
    ++version_;
    if (size_ == buf_.size()) {
        head_ = (head_ - static_cast<size_type>(n)) & mask_();
        return;
    }
    // Move the shorter side around the ring, one item at a time.
    if (n <= len / 2) {
        for (long long k = 0; k < n; ++k) {
            const size_type last = (head_ + size_ - 1) & mask_();
            head_ = (head_ - 1) & mask_();
            buf_[head_] = std::move(buf_[last]);
        }
    } else {
        for (long long k = 0; k < len - n; ++k) {
            const size_type past_end = (head_ + size_) & mask_();
            buf_[past_end] = std::move(buf_[head_]);
            head_ = (head_ + 1) & mask_();
        }
    }
}

void deque::clear() noexcept {
    for (size_type i = 0; i < size_; ++i) {
        buf_[(head_ + i) & mask_()] = AnyObject();
    }
    head_ = 0;
    size_ = 0;
    ++version_;
}

deque::size_type deque::count(const AnyObject& value) const {
    size_type n = 0;
    for (size_type i = 0; i < size_; ++i) {
        if (buf_[(head_ + i) & mask_()] == value) ++n;
    }
    return n;
}

deque::size_type deque::index(const AnyObject& value, long long start, long long stop) const {
    const long long n = static_cast<long long>(size_);
    const long long first = clamp_index(start, n);
    const long long last = clamp_index(stop, n);
    for (long long i = first; i < last; ++i) {
        if (buf_[(head_ + static_cast<size_type>(i)) & mask_()] == value) {
            return static_cast<size_type>(i);
        }
    }
    throw ValueError("deque.index(x): x not in deque");
}

void deque::insert(long long i, AnyObject value) {
    if (maxlen_ && size_ == *maxlen_) {
        throw IndexError("deque already at its maximum size");
    }
    const long long n = static_cast<long long>(size_);
    const size_type at = static_cast<size_type>(clamp_index(i, n));
    if (at <= size_ / 2) {
        appendleft(std::move(value));
        for (size_type k = 0; k < at; ++k) {
            std::swap(buf_[(head_ + k) & mask_()], buf_[(head_ + k + 1) & mask_()]);
        }
    } else {
        append(std::move(value));
        for (size_type k = size_ - 1; k > at; --k) {
            std::swap(buf_[(head_ + k) & mask_()], buf_[(head_ + k - 1) & mask_()]);
        }
    }
}

void deque::__delitem__(const Int& index) {
    const size_type at = (physical_(index.to_int64()) - head_) & mask_();
    if (at < size_ / 2) {
        for (size_type k = at; k > 0; --k) {
            std::swap(buf_[(head_ + k) & mask_()], buf_[(head_ + k - 1) & mask_()]);
        }
        drop_front_();
    } else {
        for (size_type k = at; k + 1 < size_; ++k) {
            std::swap(buf_[(head_ + k) & mask_()], buf_[(head_ + k + 1) & mask_()]);
        }
        drop_back_();
    }
}

void deque::remove(const AnyObject& value) {
    for (size_type i = 0; i < size_; ++i) {
        if (buf_[(head_ + i) & mask_()] == value) {
            __delitem__(Int(static_cast<long long>(i)));
            return;
        }
    }
    throw ValueError("deque.remove(x): x not in deque");
}

void deque::reverse() noexcept {
    if (size_ < 2) return;
    for (size_type i = 0, j = size_ - 1; i < j; ++i, --j) {
        std::swap(buf_[(head_ + i) & mask_()], buf_[(head_ + j) & mask_()]);
    }
}

bool deque::contains(const AnyObject& value) const {
    for (size_type i = 0; i < size_; ++i) {
        if (buf_[(head_ + i) & mask_()] == value) return true;
    }
    return false;
}

deque deque::operator+(const deque& other) const {
    deque result = *this;
    result.extend(other);
    return result;
}

bool deque::operator==(const deque& other) const {
    if (size_ != other.size_) return false;
    for (size_type i = 0; i < size_; ++i) {
        if (!((*this)[static_cast<long long>(i)] == other[static_cast<long long>(i)])) return false;
    }
    return true;
}

bool deque::operator<(const deque& other) const {
    const size_type n = std::min(size_, other.size_);
    for (size_type i = 0; i < n; ++i) {
        const AnyObject& a = (*this)[static_cast<long long>(i)];
        const AnyObject& b = other[static_cast<long long>(i)];
        if (!(a == b)) return a < b;
    }
    return size_ < other.size_;
}

str deque::__repr__() const {
    std::string out = "deque([";
    for (size_type i = 0; i < size_; ++i) {
        if (i) out += ", ";
        out += repr_of(buf_[(head_ + i) & mask_()]);
    }
    out += "]";
    if (maxlen_) out += ", maxlen=" + std::to_string(*maxlen_);
    return str(out + ")");
}

// ——— Counter ———

Int Counter::pop(const detail::key_arg& key) {
    Int value;
    if (!table_.erase(key, &value)) throw KeyError(key.value().repr().utf8());
    return value;
}

Int Counter::pop(const detail::key_arg& key, const Int& default_value) {
    Int value;
    return table_.erase(key, &value) ? value : default_value;
}

Tuple Counter::popitem() {
    ObjectKey key;
    Int value;
    if (!table_.pop_end(true, key, value)) throw KeyError("popitem(): dictionary is empty");
    return Tuple{key.value(), value};
}

List Counter::most_common() const { return most_common(size()); }

// sorted(items, key=count, reverse=True): stable, so ties keep insertion order; Python's
// nlargest for most_common(n) breaks ties the same way.
List Counter::most_common(size_type n) const {
    std::vector<const table::entry*> order;
    order.reserve(size());
    for (const auto& e : table_.entries()) {
        if (e.live) order.push_back(&e);
    }
    n = std::min(n, order.size());
    auto by_count = [](const table::entry* a, const table::entry* b) { return b->value < a->value; };
    if (n < order.size()) {
        std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(n), order.end(),
            [&](const table::entry* a, const table::entry* b) {
                if (b->value < a->value) return true;
                if (a->value < b->value) return false;
                return a < b;  // entries are in insertion order
            });
    } else {
        std::stable_sort(order.begin(), order.end(), by_count);
    }
    std::vector<AnyObject> items;
    items.reserve(n);
    for (size_type i = 0; i < n; ++i) {
        items.emplace_back(Tuple{order[i]->key.value(), order[i]->value});
    }
    return List(std::move(items));
}

List Counter::elements() const {
    std::vector<AnyObject> items;
    for (auto [key, count] : this->items()) {
        std::int64_t times;
        if (!count.fits_int64(times)) throw OverflowError("cannot fit 'int' into an index-sized integer");
        for (std::int64_t k = 0; k < times; ++k) items.push_back(key);
    }
    return List(std::move(items));
}

Int Counter::total() const {
    Int sum(0);
    for (auto [key, count] : items()) sum = sum + count;
    return sum;
}

void Counter::update_counts_(const Counter& other, int sign) {
    if (sign > 0 && table_.empty()) {
        table_ = other.table_;
        return;
    }
    for (auto [key, count] : other.items()) {
        Int& mine = table_.find_or_insert(key, [] { return Int(0); });
        mine = sign > 0 ? mine + count : mine - count;
    }
}

void Counter::update_dict_(const Dict& other, int sign) {
    for (std::size_t i = 0; i < other.size(); ++i) {
        const AnyObject& v = other.value_at(i);
        if (!v.is<Int>() && !v.is<Bool>()) {
            throw TypeError("unsupported operand type(s) for +: 'int' and '" +
                pyish::detail::python_type_name(v) + "'");
        }
        const Int count = pyish::detail::int_of(v);
        Int& mine = table_.find_or_insert(other.key_at(i), [] { return Int(0); });
        mine = sign > 0 ? mine + count : mine - count;
    }
}

Counter Counter::keep_positive_() const {
    Counter result;
    for (auto [key, count] : items()) {
        if (Int(0) < count) result.table_.set(key, count);
    }
    return result;
}

Counter Counter::operator+(const Counter& other) const {
    Counter result;
    for (auto [key, count] : items()) {
        const Int sum = count + other[key];
        if (Int(0) < sum) result.table_.set(key, sum);
    }
    for (auto [key, count] : other.items()) {
        if (!contains(key) && Int(0) < count) result.table_.set(key, count);
    }
    return result;
}

Counter Counter::operator-(const Counter& other) const {
    Counter result;
    for (auto [key, count] : items()) {
        const Int diff = count - other[key];
        if (Int(0) < diff) result.table_.set(key, diff);
    }
    for (auto [key, count] : other.items()) {
        if (!contains(key) && count < Int(0)) result.table_.set(key, Int(0) - count);
    }
    return result;
}

Counter Counter::operator|(const Counter& other) const {
    Counter result;
    for (auto [key, count] : items()) {
        const Int theirs = other[key];
        const Int larger = count < theirs ? theirs : count;
        if (Int(0) < larger) result.table_.set(key, larger);
    }
    for (auto [key, count] : other.items()) {
        if (!contains(key) && Int(0) < count) result.table_.set(key, count);
    }
    return result;
}

Counter Counter::operator&(const Counter& other) const {
    Counter result;
    for (auto [key, count] : items()) {
        const Int theirs = other[key];
        const Int smaller = count < theirs ? count : theirs;
        if (Int(0) < smaller) result.table_.set(key, smaller);
    }
    return result;
}

Counter Counter::operator+() const { return keep_positive_(); }

Counter Counter::operator-() const {
    Counter result;
    for (auto [key, count] : items()) {
        if (count < Int(0)) result.table_.set(key, Int(0) - count);
    }
    return result;
}

Counter& Counter::operator+=(const Counter& other) {
    for (auto [key, count] : other.items()) {
        Int& mine = table_.find_or_insert(key, [] { return Int(0); });
        mine = mine + count;
    }
    return *this = keep_positive_();
}

Counter& Counter::operator-=(const Counter& other) {
    for (auto [key, count] : other.items()) {
        Int& mine = table_.find_or_insert(key, [] { return Int(0); });
        mine = mine - count;
    }
    return *this = keep_positive_();
}

Counter& Counter::operator|=(const Counter& other) {
    for (auto [key, theirs] : other.items()) {
        Int& mine = table_.find_or_insert(key, [] { return Int(0); });
        if (mine < theirs) mine = theirs;
    }
    return *this = keep_positive_();
}

Counter& Counter::operator&=(const Counter& other) {
    for (auto& e : table_.entries()) {
        if (!e.live) continue;
        const Int theirs = other[e.key];
        if (theirs < e.value) e.value = theirs;
    }
    return *this = keep_positive_();
}

bool Counter::operator==(const Counter& other) const {
    for (auto [key, count] : items()) {
        if (!(count == other[key])) return false;
    }
    for (auto [key, count] : other.items()) {
        if (!(count == (*this)[key])) return false;
    }
    return true;
}

bool Counter::operator<=(const Counter& other) const {
    for (auto [key, count] : items()) {
        if (other[key] < count) return false;
    }
    for (auto [key, count] : other.items()) {
        if (count < (*this)[key]) return false;
    }
    return true;
}

str Counter::__repr__() const {
    if (empty()) return str("Counter()");
    std::string out = "Counter({";
    const List common = most_common();
    for (std::size_t i = 0; i < common.size(); ++i) {
        const Tuple& item = common.at(i).as<Tuple>();
        if (i) out += ", ";
        out += repr_of(item.at(0)) + ": " + repr_of(item.at(1));
    }
    return str(out + "})");
}

Dict Counter::to_dict() const {
    Dict d;
    d.reserve(size());
    for (auto [key, count] : items()) d.set(ObjectKey(key), AnyObject(count));
    return d;
}

// ——— OrderedDict ———

OrderedDict::OrderedDict(const Dict& d) {
    table_.reserve(d.size());
    for (std::size_t i = 0; i < d.size(); ++i) table_.set(d.key_at(i), d.value_at(i));
}

AnyObject OrderedDict::pop(const detail::key_arg& key) {
    AnyObject value;
    if (!table_.erase(key, &value)) throw KeyError(key.value().repr().utf8());
    return value;
}

AnyObject OrderedDict::pop(const detail::key_arg& key, AnyObject default_value) {
    AnyObject value;
    return table_.erase(key, &value) ? value : default_value;
}

Tuple OrderedDict::popitem(bool last) {
    ObjectKey key;
    AnyObject value;
    if (!table_.pop_end(last, key, value)) throw KeyError("dictionary is empty");
    return Tuple{key.value(), value};
}

void OrderedDict::move_to_end(const detail::key_arg& key, bool last) {
    if (!table_.move_to_end(key, last)) throw KeyError(key.value().repr().utf8());
}

void OrderedDict::update(const OrderedDict& other) {
    for (auto [key, value] : other.items()) table_.set(key, value);
}

void OrderedDict::update(const Dict& other) {
    for (std::size_t i = 0; i < other.size(); ++i) table_.set(other.key_at(i), other.value_at(i));
}

bool OrderedDict::operator==(const OrderedDict& other) const {
    if (size() != other.size()) return false;
    auto theirs = other.items().begin();
    for (auto [key, value] : items()) {
        auto [other_key, other_value] = *theirs;
        if (!(key == other_key) || !(value == other_value)) return false;
        ++theirs;
    }
    return true;
}

bool OrderedDict::operator==(const Dict& other) const {
    if (size() != other.size()) return false;
    for (auto [key, value] : items()) {
        const ObjectKey k(key);
        if (!other.contains(k) || !(other.at(k) == value)) return false;
    }
    return true;
}

str OrderedDict::__repr__() const {
    if (empty()) return str("OrderedDict()");
    std::string out = "OrderedDict({";
    bool first = true;
    for (auto [key, value] : items()) {
        if (!first) out += ", ";
        first = false;
        out += repr_of(key) + ": " + repr_of(value);
    }
    return str(out + "})");
}

Dict OrderedDict::to_dict() const {
    Dict d;
    d.reserve(size());
    for (auto [key, value] : items()) d.set(ObjectKey(key), value);
    return d;
}

} // namespace pyish::collections
