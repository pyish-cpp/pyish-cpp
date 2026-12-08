#pragma once

#include "pyish/builtins/any_object.h"
#include "pyish/builtins/slice.h"
#include "pyish/collections/abc/mutable_sequence.h"
#include "pyish/detail/iteration.h"
#include "pyish/object.h"
#include "pyish/str.h"
#include <initializer_list>
#include <string>
#include <vector>

namespace pyish {

class AnyIterator;

class List : public object<List>, public mutable_sequence<List, AnyObject> {
    template<typename Self, typename Ref>
    struct items_policy {
        using container = Self;
        static constexpr bool check_size = false;
        static std::size_t size(const List& list) noexcept { return list.items_.size(); }
        static Ref get(Self& list, std::size_t i) noexcept { return list.items_[i]; }
    };

public:
    using value_type = AnyObject;
    using size_type = std::size_t;

    List() = default;
    List(std::initializer_list<detail::any_arg> items) {
        items_.reserve(items.size());
        for (const detail::any_arg& item : items) item.append_to(items_);
    }
    explicit List(std::vector<AnyObject> items) : items_(std::move(items)) {}

    size_type size() const noexcept { return items_.size(); }

    const AnyObject& at(size_type index) const { return items_.at(index); }
    AnyObject& at(size_type index) { return items_.at(index); }

    // As CPython's list, an empty list grows to room for 4 items first: lists of a few items
    // (a dict of lists, say) then take one allocation, not three.
    void append(const AnyObject& value) {
        if (items_.size() < 4 && items_.size() == items_.capacity()) {
            AnyObject copy(value);  // value may be one of the items, which reserve moves
            items_.reserve(4);
            items_.push_back(std::move(copy));
        } else {
            items_.push_back(value);
        }
    }
    void append(AnyObject&& value) {
        if (items_.size() < 4 && items_.size() == items_.capacity()) items_.reserve(4);
        items_.push_back(std::move(value));
    }

    void insert(size_type index, const AnyObject& value);
    void insert(size_type index, AnyObject&& value);
    void insert(const Int& index, const AnyObject& value);
    void insert(const Int& index, AnyObject&& value);
    void erase(size_type index);
    void clear() noexcept { items_.clear(); }
    void reverse() noexcept;
    void sort();
    List copy() const;
    void extend(const List& other);
    void extend(const std::vector<AnyObject>& values);
    size_type count(const AnyObject& value) const;
    size_type index(const AnyObject& value, size_type start = 0) const;

    std::string to_string() const;
    explicit operator std::string() const { return to_string(); }

    List operator+(const List& other) const;
    List __getitem__(const Slice& slice) const;
    AnyObject __getitem__(const Int& index) const;
    void __setitem__(const Int& index, const AnyObject& value);
    void __setitem__(const Slice& slice, const List& values);
    void __delitem__(const Int& index);
    void __delitem__(const Slice& slice);

    bool operator==(const List& other) const;
    bool operator!=(const List& other) const { return !(*this == other); }
    bool operator<(const List& other) const;
    bool operator>(const List& other) const { return other < *this; }
    bool operator<=(const List& other) const { return !(*this > other); }
    bool operator>=(const List& other) const { return !(*this < other); }

    bool __bool__() const;
    std::size_t __hash__() const;

    str __repr__() const;
    str __str__() const;
    AnyIterator __iter__() const;

    // for (const auto& item : list): runs to the list's current length, so items appended
    // in the loop are visited, as in Python.
    using iterator = detail::indexed_iterator<items_policy<List, AnyObject&>>;
    using const_iterator = detail::indexed_iterator<items_policy<const List, const AnyObject&>>;
    iterator begin() noexcept { return iterator::begin(*this); }
    iterator end() noexcept { return iterator::end(*this); }
    const_iterator begin() const noexcept { return const_iterator::begin(*this); }
    const_iterator end() const noexcept { return const_iterator::end(*this); }

private:
    std::vector<AnyObject> items_;
};

} // namespace pyish

#include <pyish/builtins/impl/list.tpp>
