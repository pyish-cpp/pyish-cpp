#pragma once

// The insertion-ordered hash table behind Counter, defaultdict and OrderedDict: CPython's
// compact dict layout, typed by its values so they can be changed in place (counts[k] += 1,
// groups[k].append(x)).
//
// entries_ keeps the items in insertion order; slots_ is an open-addressing table of their
// positions, probed as CPython's dict probes (i = 5i + 1 + perturb). Removing an item leaves a
// dead entry and a dummy slot, so removal is O(1) and an OrderedDict works as an LRU cache
// (move_to_end, popitem(last=false)); the table is rebuilt without them once they pile up.

#include <pyish/builtins/builtins.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>

namespace pyish::collections::detail {

// A key to look up: it borrows an AnyObject or ObjectKey (Python looks keys up without copying
// them) and holds anything else converted. Lookups take one of these, and only inserting a
// new key copies it into an ObjectKey. Unhashable keys raise TypeError here, as in Python.
class key_arg {
public:
    key_arg(const AnyObject& key) : ptr_(&key), hash_(key.hash()) {}
    key_arg(const ObjectKey& key) noexcept : ptr_(&key.value()), hash_(key.hash_value()) {}
    template<typename K,
        typename U = std::remove_cv_t<std::remove_reference_t<K>>,
        typename = std::enable_if_t<!std::is_same_v<U, AnyObject> && !std::is_same_v<U, ObjectKey> &&
                                    !std::is_same_v<U, key_arg> && std::is_constructible_v<AnyObject, const K&>>>
    key_arg(const K& key) : held_(key), hash_(held_.hash()) {}

    key_arg(const key_arg&) = delete;
    key_arg& operator=(const key_arg&) = delete;

    const AnyObject& value() const noexcept { return ptr_ ? *ptr_ : held_; }
    std::size_t hash() const noexcept { return hash_; }
    ObjectKey to_key() const { return ObjectKey(value()); }

private:
    AnyObject held_;
    const AnyObject* ptr_ = nullptr;
    std::size_t hash_;
};

// Key equality, with the common case (two strs) compared as bytes directly.
inline bool keys_equal(const ObjectKey& stored, const AnyObject& key) {
    const AnyObject& x = stored.value();
    if (x.is<str>() && key.is<str>()) {
        return x.as<str>().utf8_ref() == key.as<str>().utf8_ref();
    }
    return x == key;
}

template<typename V>
class ordered_table {
public:
    struct entry {
        ObjectKey key;
        V value;
        bool live;
    };

    std::size_t size() const noexcept { return live_; }
    bool empty() const noexcept { return live_ == 0; }

    // Bumped by every change of which keys are present or of their order: inserting,
    // removing, reordering, compacting. Iterators compare it to detect changes in a loop.
    std::uint64_t version() const noexcept { return version_; }

    V* find(const key_arg& key) noexcept {
        const std::int64_t pos = lookup_(key);
        return pos < 0 ? nullptr : &entries_[static_cast<std::size_t>(pos)].value;
    }
    const V* find(const key_arg& key) const noexcept {
        const std::int64_t pos = lookup_(key);
        return pos < 0 ? nullptr : &entries_[static_cast<std::size_t>(pos)].value;
    }

    // The value for key, inserting make() (a V) at the end first if key is absent.
    template<typename Make>
    V& find_or_insert(const key_arg& key, Make&& make) {
        if (slots_.empty()) {
            rebuild_(8);
            entries_.reserve(4);
        }
        const std::size_t hash = key.hash();
        const std::size_t mask = slots_.size() - 1;
        std::size_t perturb = hash;
        std::size_t i = hash & mask;
        std::int64_t free_slot = -1;
        while (true) {
            const std::int32_t s = slots_[i];
            if (s == empty_) {
                break;
            }
            if (s == dummy_) {
                if (free_slot < 0) free_slot = static_cast<std::int64_t>(i);
            } else {
                entry& e = entries_[static_cast<std::size_t>(s)];
                if (e.key.hash_value() == hash && keys_equal(e.key, key.value())) {
                    return e.value;
                }
            }
            perturb >>= 5;
            i = (i * 5 + 1 + perturb) & mask;
        }
        if (free_slot < 0 && (used_ + 1) * 3 >= slots_.size() * 2) {
            rebuild_(capacity_for_(live_ + 1));
            return insert_new_(key, std::forward<Make>(make)());
        }
        V value = std::forward<Make>(make)();
        const std::size_t slot = free_slot >= 0 ? static_cast<std::size_t>(free_slot) : i;
        if (free_slot < 0) ++used_;
        slots_[slot] = static_cast<std::int32_t>(entries_.size());
        entries_.push_back(entry{key.to_key(), std::move(value), true});
        ++live_;
        ++version_;
        return entries_.back().value;
    }

    void set(const key_arg& key, V value) {
        bool inserted = false;
        V& slot = find_or_insert(key, [&]() -> V {
            inserted = true;
            return std::move(value);
        });
        if (!inserted) slot = std::move(value);
    }

    // Removes key; returns false if absent. With out, the value moves there.
    bool erase(const key_arg& key, V* out = nullptr) {
        const std::int64_t slot = lookup_slot_(key);
        if (slot < 0) {
            return false;
        }
        const std::size_t pos = static_cast<std::size_t>(slots_[static_cast<std::size_t>(slot)]);
        slots_[static_cast<std::size_t>(slot)] = dummy_;
        kill_(pos, out);
        return true;
    }

    // Removes the first or last item, into key and value; false if empty.
    bool pop_end(bool last, ObjectKey& key_out, V& value) {
        if (live_ == 0) {
            return false;
        }
        std::size_t pos;
        if (last) {
            pos = entries_.size() - 1;
            while (!entries_[pos].live) --pos;
        } else {
            pos = head_;
            while (!entries_[pos].live) ++pos;
        }
        key_out = entries_[pos].key;
        slots_[slot_of_position_(pos)] = dummy_;
        kill_(pos, &value);
        return true;
    }

    // Moves key to the end (or the front); false if absent.
    bool move_to_end(const key_arg& key, bool last) {
        const std::int64_t slot = lookup_slot_(key);
        if (slot < 0) {
            return false;
        }
        const std::size_t pos = static_cast<std::size_t>(slots_[static_cast<std::size_t>(slot)]);
        if (last) {
            if (pos + 1 == entries_.size()) {
                return true;
            }
            entries_.push_back(entry{std::move(entries_[pos].key), std::move(entries_[pos].value), true});
            entries_[pos].live = false;
            entries_[pos].key = ObjectKey();
            entries_[pos].value = V();
            slots_[static_cast<std::size_t>(slot)] = static_cast<std::int32_t>(entries_.size() - 1);
            ++dead_;
            advance_head_();
        } else {
            if (pos == head_) {
                return true;
            }
            // Insert at the front: rebuild with it first. O(n), as moving to the front is rare.
            std::vector<entry> reordered;
            reordered.reserve(live_);
            reordered.push_back(entry{std::move(entries_[pos].key), std::move(entries_[pos].value), true});
            for (std::size_t i = 0; i < entries_.size(); ++i) {
                if (i != pos && entries_[i].live) reordered.push_back(std::move(entries_[i]));
            }
            entries_ = std::move(reordered);
            dead_ = 0;
            head_ = 0;
            rebuild_(slots_.size());
        }
        ++version_;
        compact_if_sparse_();
        return true;
    }

    void clear() noexcept {
        entries_.clear();
        slots_.clear();
        live_ = used_ = dead_ = head_ = 0;
        ++version_;
    }

    void reserve(std::size_t n) {
        if (capacity_for_(n) > slots_.size()) rebuild_(capacity_for_(n));
        entries_.reserve(n);
    }

    // Every entry, dead ones included (live is false): the iterators skip those.
    const std::vector<entry>& entries() const noexcept { return entries_; }
    std::vector<entry>& entries() noexcept { return entries_; }
    std::size_t first_live() const noexcept { return head_; }

private:
    static constexpr std::int32_t empty_ = -1;
    static constexpr std::int32_t dummy_ = -2;

    static std::size_t capacity_for_(std::size_t n) noexcept {
        std::size_t cap = 8;
        while (cap < n * 3) cap *= 2;
        return cap;
    }

    // The slot holding entry pos: its key's probe sequence, matched by position, not by key.
    std::size_t slot_of_position_(std::size_t pos) const noexcept {
        const std::size_t hash = entries_[pos].key.hash_value();
        const std::size_t mask = slots_.size() - 1;
        std::size_t perturb = hash;
        std::size_t i = hash & mask;
        while (slots_[i] != static_cast<std::int32_t>(pos)) {
            perturb >>= 5;
            i = (i * 5 + 1 + perturb) & mask;
        }
        return i;
    }

    std::int64_t lookup_slot_(const key_arg& key) const noexcept {
        if (slots_.empty()) {
            return -1;
        }
        const std::size_t hash = key.hash();
        const std::size_t mask = slots_.size() - 1;
        std::size_t perturb = hash;
        std::size_t i = hash & mask;
        while (true) {
            const std::int32_t s = slots_[i];
            if (s == empty_) {
                return -1;
            }
            if (s >= 0) {
                const entry& e = entries_[static_cast<std::size_t>(s)];
                if (e.key.hash_value() == hash && keys_equal(e.key, key.value())) {
                    return static_cast<std::int64_t>(i);
                }
            }
            perturb >>= 5;
            i = (i * 5 + 1 + perturb) & mask;
        }
    }

    std::int64_t lookup_(const key_arg& key) const noexcept {
        const std::int64_t slot = lookup_slot_(key);
        return slot < 0 ? -1 : slots_[static_cast<std::size_t>(slot)];
    }

    V& insert_new_(const key_arg& key, V value) {
        const std::size_t hash = key.hash();
        const std::size_t mask = slots_.size() - 1;
        std::size_t perturb = hash;
        std::size_t i = hash & mask;
        while (slots_[i] != empty_) {
            perturb >>= 5;
            i = (i * 5 + 1 + perturb) & mask;
        }
        slots_[i] = static_cast<std::int32_t>(entries_.size());
        ++used_;
        entries_.push_back(entry{key.to_key(), std::move(value), true});
        ++live_;
        ++version_;
        return entries_.back().value;
    }

    void kill_(std::size_t pos, V* out) {
        entry& e = entries_[pos];
        if (out) *out = std::move(e.value);
        e.live = false;
        e.key = ObjectKey();
        e.value = V();
        --live_;
        ++dead_;
        ++version_;
        while (!entries_.empty() && !entries_.back().live) {
            entries_.pop_back();
            --dead_;
        }
        advance_head_();
        compact_if_sparse_();
    }

    void advance_head_() noexcept {
        while (head_ < entries_.size() && !entries_[head_].live) ++head_;
        if (head_ >= entries_.size()) head_ = entries_.size();
    }

    void compact_if_sparse_() {
        if (live_ == 0) {
            if (!entries_.empty() || dead_ != 0) {
                entries_.clear();
                dead_ = head_ = 0;
            }
            return;
        }
        if (dead_ > 16 && dead_ > live_) {
            squeeze_();
            rebuild_(capacity_for_(live_));
        }
    }

    // Moves the live entries down over the dead ones, in place (keeping the capacity, which
    // the next appends reuse). Positions change, so the slots must be rebuilt after.
    void squeeze_() {
        std::size_t out = 0;
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            if (!entries_[i].live) continue;
            if (out != i) entries_[out] = std::move(entries_[i]);
            ++out;
        }
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(out), entries_.end());
        dead_ = head_ = 0;
        ++version_;
    }

    // A fresh table of capacity cap for the live entries (dead ones must already be gone,
    // or be skipped: their positions are not indexed).
    void rebuild_(std::size_t cap) {
        if (dead_ != 0) squeeze_();
        slots_.assign(cap, empty_);
        used_ = 0;
        const std::size_t mask = cap - 1;
        for (std::size_t pos = 0; pos < entries_.size(); ++pos) {
            const std::size_t hash = entries_[pos].key.hash_value();
            std::size_t perturb = hash;
            std::size_t i = hash & mask;
            while (slots_[i] != empty_) {
                perturb >>= 5;
                i = (i * 5 + 1 + perturb) & mask;
            }
            slots_[i] = static_cast<std::int32_t>(pos);
            ++used_;
        }
    }

    std::vector<entry> entries_;
    std::vector<std::int32_t> slots_;
    std::size_t live_ = 0;
    std::size_t used_ = 0;  // slots that are not empty_: live and dummy
    std::size_t dead_ = 0;  // dead entries still in entries_
    std::size_t head_ = 0;  // no live entry before this one
    std::uint64_t version_ = 0;
};

// Iterates the live entries of a table, giving Get(entry). Changing which keys the table
// holds during the loop raises RuntimeError at the next step, with Messages' text.
template<typename Table, typename Messages, typename Get>
class table_iterator {
public:
    using reference = decltype(Get{}(std::declval<const typename Table::entry&>()));
    using value_type = std::remove_cv_t<std::remove_reference_t<reference>>;
    using difference_type = std::ptrdiff_t;
    using pointer = void;
    using iterator_category = std::conditional_t<std::is_reference_v<reference>,
        std::forward_iterator_tag, std::input_iterator_tag>;
    using iterator_concept = std::forward_iterator_tag;

    table_iterator() = default;

    static table_iterator begin(const Table& t) noexcept {
        table_iterator it(&t, t.first_live(), false);
        return it;
    }
    static table_iterator end(const Table& t) noexcept { return table_iterator(&t, 0, true); }

    reference operator*() const { return Get{}(t_->entries()[i_]); }
    table_iterator& operator++() {
        check_();
        const auto& entries = t_->entries();
        do {
            ++i_;
        } while (i_ < entries.size() && !entries[i_].live);
        return *this;
    }
    table_iterator operator++(int) {
        table_iterator old = *this;
        ++*this;
        return old;
    }

    friend bool operator==(const table_iterator& a, const table_iterator& b) {
        if (b.end_) return a.end_ || a.at_end_();
        if (a.end_) return b.at_end_();
        return a.i_ == b.i_;
    }

private:
    table_iterator(const Table* t, std::size_t i, bool end) noexcept
        : t_(t), i_(i), size_(t->size()), version_(t->version()), end_(end) {}

    void check_() const {
        if (t_->version() != version_) {
            if (t_->size() != size_) Messages::changed_size();
            Messages::changed_keys();
        }
    }
    bool at_end_() const {
        check_();
        return i_ >= t_->entries().size();
    }

    const Table* t_ = nullptr;
    std::size_t i_ = 0;
    std::size_t size_ = 0;
    std::uint64_t version_ = 0;
    bool end_ = true;
};

struct get_key {
    template<typename E>
    const AnyObject& operator()(const E& e) const noexcept { return e.key.value(); }
};
struct get_value {
    template<typename E>
    const auto& operator()(const E& e) const noexcept { return e.value; }
};
struct get_item {
    template<typename E>
    auto operator()(const E& e) const noexcept {
        return std::pair<const AnyObject&, const decltype(e.value)&>(e.key.value(), e.value);
    }
};

struct dict_messages {
    [[noreturn]] static void changed_size() { throw RuntimeError("dictionary changed size during iteration"); }
    [[noreturn]] static void changed_keys() { throw RuntimeError("dictionary keys changed during iteration"); }
};

} // namespace pyish::collections::detail
