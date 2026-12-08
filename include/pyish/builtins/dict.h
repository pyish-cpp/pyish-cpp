#pragma once

#include "pyish/builtins/any_object.h"
#include "pyish/builtins/list.h"
#include "pyish/builtins/object_key.h"
#include "pyish/builtins/tuple.h"
#include "pyish/detail/iteration.h"
#include <memory>
#include "pyish/object.h"
#include "pyish/str.h"
#include <cstddef>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace pyish {

class AnyIterator;
class DictKeysView;
class DictValuesView;
class DictItemsView;

class Dict : public object<Dict> {
    // Iteration over entries_, raising RuntimeError if the dict changes size during it.
    template<typename Ref, Ref (*Get)(const std::pair<ObjectKey, AnyObject>&)>
    struct entries_policy {
        using container = const Dict;
        static constexpr bool check_size = true;
        static std::size_t size(const Dict& d) noexcept { return d.entries_.size(); }
        static Ref get(const Dict& d, std::size_t i) { return Get(d.entries_[i]); }
        [[noreturn]] static void changed_size();
    };
    static const AnyObject& key_of_(const std::pair<ObjectKey, AnyObject>& e) noexcept { return e.first.value(); }
    static const AnyObject& value_of_(const std::pair<ObjectKey, AnyObject>& e) noexcept { return e.second; }
    static std::pair<const AnyObject&, const AnyObject&> item_of_(const std::pair<ObjectKey, AnyObject>& e) noexcept {
        return {e.first.value(), e.second};
    }

public:
    using size_type = std::size_t;
    using item_type = std::pair<AnyObject, AnyObject>;
    using storage_item = std::pair<ObjectKey, AnyObject>;
    enum class IndexMode {
        Build,
        Lazy,
    };

    Dict() = default;
    Dict(std::initializer_list<item_type> items);
    explicit Dict(std::vector<storage_item> items);
    Dict(std::vector<storage_item> items, IndexMode mode);

    static Dict fromkeys(const List& keys, AnyObject value = AnyObject(None));
    static Dict fromkeys(const Tuple& keys, AnyObject value = AnyObject(None));

    size_type size() const noexcept { return entries_.size(); }
    bool empty() const noexcept { return entries_.empty(); }

    template<typename K>
    bool contains(K&& key) const {
        return find_position(ObjectKey(std::forward<K>(key))) != not_found_;
    }

    template<typename K>
    bool __contains__(K&& key) const {
        return contains(std::forward<K>(key));
    }

    template<typename K>
    const AnyObject& at(K&& key) const {
        return entry_value(ObjectKey(std::forward<K>(key)));
    }

    template<typename K>
    AnyObject& at(K&& key) {
        return entry_value(ObjectKey(std::forward<K>(key)));
    }

    template<typename K>
    AnyObject get(K&& key) const {
        return get(std::forward<K>(key), AnyObject(None));
    }

    template<typename K>
    AnyObject get(K&& key, AnyObject default_value) const {
        ObjectKey boxed_key(std::forward<K>(key));
        const size_type pos = find_position(boxed_key);
        if (pos == not_found_) {
            return default_value;
        }
        return entries_[pos].second;
    }

    void set(const ObjectKey& key, const AnyObject& value);
    void set(const ObjectKey& key, AnyObject&& value);

    template<typename K, typename V,
        typename KeyT = std::remove_cv_t<std::remove_reference_t<K>>,
        typename ValueT = std::remove_cv_t<std::remove_reference_t<V>>,
        typename = std::enable_if_t<
            !(std::is_same_v<KeyT, ObjectKey> && std::is_same_v<ValueT, AnyObject>)
        >>
    void set(K&& key, V&& value) {
        set(ObjectKey(std::forward<K>(key)), AnyObject(std::forward<V>(value)));
    }

    template<typename K>
    AnyObject setdefault(K&& key) {
        return setdefault(std::forward<K>(key), AnyObject(None));
    }

    template<typename K>
    AnyObject setdefault(K&& key, AnyObject default_value) {
        ObjectKey boxed_key(std::forward<K>(key));
        if (const size_type pos = find_position(boxed_key); pos != not_found_) {
            return entries_[pos].second;
        }
        set(boxed_key, default_value);
        return default_value;
    }

    template<typename K>
    bool erase(K&& key) {
        return erase_key(ObjectKey(std::forward<K>(key)));
    }

    template<typename K>
    AnyObject pop(K&& key) {
        return pop_key(ObjectKey(std::forward<K>(key)));
    }

    template<typename K>
    AnyObject pop(K&& key, AnyObject default_value) {
        return pop_key(ObjectKey(std::forward<K>(key)), std::move(default_value));
    }

    Tuple popitem();

    void clear() noexcept;
    void update(const Dict& other);
    Dict copy() const;
    void reserve(size_type size);

    // Views of this dict, as Python's: they see later changes to it. A view of a temporary
    // dict keeps the dict alive; a view of any other refers to it, so must not outlive it.
    DictKeysView keys() const&;
    DictValuesView values() const&;
    DictItemsView items() const&;
    DictKeysView keys() &&;
    DictValuesView values() &&;
    DictItemsView items() &&;

    // for (const auto& key : dict), and the views' iterators: for (auto [k, v] : d.items()).
    using key_iterator = detail::indexed_iterator<entries_policy<const AnyObject&, &key_of_>>;
    using value_iterator = detail::indexed_iterator<entries_policy<const AnyObject&, &value_of_>>;
    using item_iterator = detail::indexed_iterator<
        entries_policy<std::pair<const AnyObject&, const AnyObject&>, &item_of_>>;
    using const_iterator = key_iterator;
    using iterator = key_iterator;
    const_iterator begin() const noexcept { return key_iterator::begin(*this); }
    const_iterator end() const noexcept { return key_iterator::end(*this); }

    const ObjectKey& key_at(size_type index) const { return entries_.at(index).first; }
    const AnyObject& value_at(size_type index) const { return entries_.at(index).second; }

    std::string to_string() const;
    explicit operator std::string() const { return to_string(); }

    bool operator==(const Dict& other) const;
    bool operator!=(const Dict& other) const { return !(*this == other); }
    bool operator<(const Dict& other) const;
    bool operator>(const Dict& other) const { return other < *this; }
    bool operator<=(const Dict& other) const { return !(*this > other); }
    bool operator>=(const Dict& other) const { return !(*this < other); }

    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const Dict& other) const;
    bool __lt__(const Dict& other) const;

    str __repr__() const;
    str __str__() const;
    AnyIterator __iter__() const;

private:
    friend class DictItemsView;
    using entry_storage = storage_item;

    // Lookup index, modelled on CPython's compact dict: entries_ keeps insertion order and
    // slots_ is an open-addressing table of positions into entries_. Dicts with at most
    // linear_max_ entries have no table and are searched linearly (by cached hash first).
    // Large dicts built with IndexMode::Lazy build the table on their first lookup.
    //
    // Invariant: slots_ is exactly the table produced by inserting entries_[0..n) in order.
    // Appending keeps it; removing the last entry undoes one insertion (its slot goes back
    // to empty, and no other key's probe sequence can pass through it); any other removal
    // rebuilds. So the table never needs deleted-slot markers.
    static constexpr size_type not_found_ = static_cast<size_type>(-1);
    static constexpr size_type empty_slot_ = static_cast<size_type>(-1);
    static constexpr size_type linear_max_ = 8;

    size_type find_position(const ObjectKey& key) const;
    void index_appended_() const;
    void insert_slot_(std::size_t hash, size_type position) const noexcept;
    entry_storage remove_last_entry_();
    const AnyObject& entry_value(const ObjectKey& key) const;
    AnyObject& entry_value(const ObjectKey& key);
    bool erase_key(const ObjectKey& key);
    AnyObject pop_key(const ObjectKey& key);
    AnyObject pop_key(const ObjectKey& key, AnyObject default_value);
    void rebuild_index() const noexcept;

    std::vector<entry_storage> entries_;
    mutable std::vector<size_type> slots_;  // empty when there is no table
};

namespace detail {

// What a dict view looks at: a dict it refers to, or one it owns (a view of a temporary).
class dict_view_source {
public:
    dict_view_source() noexcept = default;
    explicit dict_view_source(const Dict& source) noexcept : dict_(&source) {}
    explicit dict_view_source(Dict&& source)
        : owned_(std::make_shared<const Dict>(std::move(source))), dict_(owned_.get()) {}

    const Dict& dict() const noexcept { return dict_ ? *dict_ : empty_(); }

    std::size_t size() const noexcept { return dict().size(); }
    bool empty() const noexcept { return dict().empty(); }
    bool __bool__() const noexcept { return !empty(); }

private:
    static const Dict& empty_() noexcept {
        static const Dict empty;
        return empty;
    }

    std::shared_ptr<const Dict> owned_;
    const Dict* dict_ = nullptr;
};

} // namespace detail

class DictKeysView : public object<DictKeysView>, public detail::dict_view_source {
public:
    using size_type = std::size_t;
    using const_iterator = Dict::key_iterator;
    using iterator = const_iterator;
    using detail::dict_view_source::dict_view_source;
    using detail::dict_view_source::__bool__;

    AnyObject at(size_type index) const { return dict().key_at(index).value(); }
    bool contains(const AnyObject& value) const { return dict().contains(value); }
    bool __contains__(const AnyObject& value) const { return contains(value); }
    std::string to_string() const;

    const_iterator begin() const noexcept { return const_iterator::begin(dict()); }
    const_iterator end() const noexcept { return const_iterator::end(dict()); }

    str __repr__() const;
    str __str__() const;
    AnyIterator __iter__() const;
};

class DictValuesView : public object<DictValuesView>, public detail::dict_view_source {
public:
    using size_type = std::size_t;
    using const_iterator = Dict::value_iterator;
    using iterator = const_iterator;
    using detail::dict_view_source::dict_view_source;
    using detail::dict_view_source::__bool__;

    AnyObject at(size_type index) const { return dict().value_at(index); }
    bool contains(const AnyObject& value) const;
    bool __contains__(const AnyObject& value) const { return contains(value); }
    std::string to_string() const;

    const_iterator begin() const noexcept { return const_iterator::begin(dict()); }
    const_iterator end() const noexcept { return const_iterator::end(dict()); }

    str __repr__() const;
    str __str__() const;
    AnyIterator __iter__() const;
};

class DictItemsView : public object<DictItemsView>, public detail::dict_view_source {
public:
    using size_type = std::size_t;
    using const_iterator = Dict::item_iterator;
    using iterator = const_iterator;
    using detail::dict_view_source::dict_view_source;
    using detail::dict_view_source::__bool__;

    AnyObject at(size_type index) const {
        return AnyObject(Tuple{dict().key_at(index).value(), dict().value_at(index)});
    }
    bool contains(const AnyObject& value) const;
    bool __contains__(const AnyObject& value) const { return contains(value); }
    std::string to_string() const;

    const_iterator begin() const noexcept { return const_iterator::begin(dict()); }
    const_iterator end() const noexcept { return const_iterator::end(dict()); }

    str __repr__() const;
    str __str__() const;
    AnyIterator __iter__() const;
};

} // namespace pyish

#include <pyish/builtins/impl/dict.tpp>
