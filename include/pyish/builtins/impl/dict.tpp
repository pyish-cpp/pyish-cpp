#include "pyish/builtins/dict.h"
#include "pyish/exceptions.h"
#include <sstream>

namespace pyish {

namespace detail {

inline std::string join_repr_list(const std::vector<AnyObject>& values) {
    std::ostringstream oss;
    oss << "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            oss << ", ";
        }
        oss << values[i].repr().utf8();
    }
    oss << "]";
    return oss.str();
}

} // namespace detail

inline Dict::Dict(std::initializer_list<item_type> items) {
    for (const auto& item : items) {
        set(ObjectKey(item.first), item.second);
    }
}

inline Dict::Dict(std::vector<storage_item> items)
    : Dict(std::move(items), IndexMode::Build) {}

inline Dict::Dict(std::vector<storage_item> items, IndexMode mode)
    : entries_(std::move(items)) {
    if (mode == IndexMode::Build) {
        rebuild_index();
    }
}

inline Dict Dict::fromkeys(const List& keys, AnyObject value) {
    Dict result;
    for (size_type i = 0; i < keys.size(); ++i) {
        result.set(keys.at(i), value);
    }
    return result;
}

inline Dict Dict::fromkeys(const Tuple& keys, AnyObject value) {
    Dict result;
    for (size_type i = 0; i < keys.size(); ++i) {
        result.set(keys.at(i), value);
    }
    return result;
}

inline Dict::size_type Dict::find_position(const ObjectKey& key) const {
    const std::size_t hash = key.hash_value();
    if (slots_.empty()) {
        if (entries_.size() <= linear_max_) {
            for (size_type i = 0; i < entries_.size(); ++i) {
                const ObjectKey& candidate = entries_[i].first;
                if (candidate.hash_value() == hash && candidate == key) {
                    return i;
                }
            }
            return not_found_;
        }
        rebuild_index();
    }

    const std::size_t mask = slots_.size() - 1;
    std::size_t perturb = hash;
    std::size_t i = hash & mask;
    for (;;) {
        const size_type slot = slots_[i];
        if (slot == empty_slot_) {
            return not_found_;
        }
        const ObjectKey& candidate = entries_[slot].first;
        if (candidate.hash_value() == hash && candidate == key) {
            return slot;
        }
        perturb >>= 5;
        i = (i * 5 + perturb + 1) & mask;
    }
}

// Places `position` in the first empty slot of hash's probe sequence.
// The key must not already be in the table.
inline void Dict::insert_slot_(std::size_t hash, size_type position) const noexcept {
    const std::size_t mask = slots_.size() - 1;
    std::size_t perturb = hash;
    std::size_t i = hash & mask;
    for (;;) {
        const size_type slot = slots_[i];
        if (slot == empty_slot_) {
            slots_[i] = position;
            return;
        }
        perturb >>= 5;
        i = (i * 5 + perturb + 1) & mask;
    }
}

// Keeps the index in step after a new key was appended to entries_.
inline void Dict::index_appended_() const {
    if (slots_.empty()) {
        if (entries_.size() > linear_max_) {
            rebuild_index();
        }
        return;
    }
    // Keep the table at most 2/3 full.
    if (entries_.size() * 3 > slots_.size() * 2) {
        rebuild_index();
        return;
    }
    insert_slot_(entries_.back().first.hash_value(), entries_.size() - 1);
}

// Removes and returns entries_.back() in O(1) (see the invariant in dict.h).
inline Dict::entry_storage Dict::remove_last_entry_() {
    const size_type position = entries_.size() - 1;
    if (!slots_.empty()) {
        const std::size_t hash = entries_.back().first.hash_value();
        const std::size_t mask = slots_.size() - 1;
        std::size_t perturb = hash;
        std::size_t i = hash & mask;
        while (slots_[i] != position) {
            perturb >>= 5;
            i = (i * 5 + perturb + 1) & mask;
        }
        slots_[i] = empty_slot_;
    }
    entry_storage removed = std::move(entries_.back());
    entries_.pop_back();
    if (entries_.size() <= linear_max_) {
        slots_.clear();
    }
    return removed;
}

inline const AnyObject& Dict::entry_value(const ObjectKey& key) const {
    const size_type pos = find_position(key);
    if (pos == not_found_) {
        throw KeyError(key.value().repr().utf8());
    }
    return entries_[pos].second;
}

inline AnyObject& Dict::entry_value(const ObjectKey& key) {
    const size_type pos = find_position(key);
    if (pos == not_found_) {
        throw KeyError(key.value().repr().utf8());
    }
    return entries_[pos].second;
}

inline void Dict::set(const ObjectKey& key, const AnyObject& value) {
    if (const size_type pos = find_position(key); pos != not_found_) {
        entries_[pos].second = value;
        return;
    }
    entries_.emplace_back(key, value);
    index_appended_();
}

inline void Dict::set(const ObjectKey& key, AnyObject&& value) {
    if (const size_type pos = find_position(key); pos != not_found_) {
        entries_[pos].second = std::move(value);
        return;
    }
    entries_.emplace_back(key, std::move(value));
    index_appended_();
}

inline bool Dict::erase_key(const ObjectKey& key) {
    const size_type pos = find_position(key);
    if (pos == not_found_) {
        return false;
    }
    if (pos + 1 == entries_.size()) {
        (void)remove_last_entry_();
    } else {
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(pos));
        rebuild_index();
    }
    return true;
}

inline AnyObject Dict::pop_key(const ObjectKey& key) {
    const size_type pos = find_position(key);
    if (pos == not_found_) {
        throw KeyError(key.value().repr().utf8());
    }
    AnyObject value = std::move(entries_[pos].second);
    erase_key(key);
    return value;
}

inline AnyObject Dict::pop_key(const ObjectKey& key, AnyObject default_value) {
    const size_type pos = find_position(key);
    if (pos == not_found_) {
        return default_value;
    }
    AnyObject value = std::move(entries_[pos].second);
    erase_key(key);
    return value;
}

inline Tuple Dict::popitem() {
    if (entries_.empty()) {
        throw KeyError("popitem(): dictionary is empty");
    }
    entry_storage entry = remove_last_entry_();
    return Tuple{entry.first.value(), std::move(entry.second)};
}

inline void Dict::clear() noexcept {
    entries_.clear();
    slots_.clear();
}

inline void Dict::reserve(size_type size) {
    entries_.reserve(size);
}

inline void Dict::update(const Dict& other) {
    for (size_type i = 0; i < other.size(); ++i) {
        set(other.key_at(i), other.value_at(i));
    }
}

inline Dict Dict::copy() const {
    return *this;
}

inline DictKeysView Dict::keys() const& {
    return DictKeysView(*this);
}

inline DictValuesView Dict::values() const& {
    return DictValuesView(*this);
}

inline DictItemsView Dict::items() const& {
    return DictItemsView(*this);
}

inline DictKeysView Dict::keys() && {
    return DictKeysView(std::move(*this));
}

inline DictValuesView Dict::values() && {
    return DictValuesView(std::move(*this));
}

inline DictItemsView Dict::items() && {
    return DictItemsView(std::move(*this));
}

template<typename Ref, Ref (*Get)(const std::pair<ObjectKey, AnyObject>&)>
inline void Dict::entries_policy<Ref, Get>::changed_size() {
    throw RuntimeError("dictionary changed size during iteration");
}

inline void Dict::rebuild_index() const noexcept {
    slots_.clear();
    if (entries_.size() <= linear_max_) {
        return;
    }
    std::size_t capacity = 16;
    while (capacity * 2 < (entries_.size() + 1) * 3) {
        capacity *= 2;
    }
    slots_.assign(capacity, empty_slot_);
    for (size_type i = 0; i < entries_.size(); ++i) {
        insert_slot_(entries_[i].first.hash_value(), i);
    }
}

inline std::string Dict::to_string() const {
    std::ostringstream oss;
    oss << "{";
    for (size_type i = 0; i < entries_.size(); ++i) {
        if (i != 0) {
            oss << ", ";
        }
        oss << entries_[i].first.value().repr().utf8()
            << ": "
            << entries_[i].second.repr().utf8();
    }
    oss << "}";
    return oss.str();
}

inline bool Dict::operator==(const Dict& other) const {
    return __eq__(other);
}

inline bool Dict::operator<(const Dict& other) const {
    return __lt__(other);
}

inline bool Dict::__bool__() const {
    return !entries_.empty();
}

inline std::size_t Dict::__hash__() const {
    throw TypeError("unhashable type: 'dict'");
}

inline bool Dict::__eq__(const Dict& other) const {
    if (entries_.size() != other.entries_.size()) {
        return false;
    }
    for (const auto& entry : entries_) {
        const size_type pos = other.find_position(entry.first);
        if (pos == not_found_) {
            return false;
        }
        if (!(entry.second == other.entries_[pos].second)) {
            return false;
        }
    }
    return true;
}

inline bool Dict::__lt__(const Dict&) const {
    throw TypeError("'<' not supported between instances of 'dict' and 'dict'");
}

inline str Dict::__repr__() const {
    return str(to_string());
}

inline str Dict::__str__() const {
    return str(to_string());
}

inline std::string DictKeysView::to_string() const {
    return "dict_keys(" + detail::join_repr_list(std::vector<AnyObject>(begin(), end())) + ")";
}

inline str DictKeysView::__repr__() const {
    return str(to_string());
}

inline str DictKeysView::__str__() const {
    return str(to_string());
}

inline bool DictValuesView::contains(const AnyObject& value) const {
    for (const AnyObject& v : *this) {
        if (v == value) {
            return true;
        }
    }
    return false;
}

inline std::string DictValuesView::to_string() const {
    return "dict_values(" + detail::join_repr_list(std::vector<AnyObject>(begin(), end())) + ")";
}

inline str DictValuesView::__repr__() const {
    return str(to_string());
}

inline str DictValuesView::__str__() const {
    return str(to_string());
}

// As Python's: a (key, value) tuple is in the items if the key is and its value is equal.
inline bool DictItemsView::contains(const AnyObject& value) const {
    if (!value.is<Tuple>()) {
        return false;
    }
    const Tuple& item = value.as<Tuple>();
    if (item.size() != 2) {
        return false;
    }
    const Dict& d = dict();
    const size_type pos = d.find_position(ObjectKey(item.at(0)));  // unhashable: TypeError
    return pos != Dict::not_found_ && d.entries_[pos].second == item.at(1);
}

inline std::string DictItemsView::to_string() const {
    std::vector<AnyObject> values;
    values.reserve(size());
    for (size_type i = 0; i < size(); ++i) {
        values.push_back(at(i));
    }
    return "dict_items(" + detail::join_repr_list(values) + ")";
}

inline str DictItemsView::__repr__() const {
    return str(to_string());
}

inline str DictItemsView::__str__() const {
    return str(to_string());
}

} // namespace pyish
