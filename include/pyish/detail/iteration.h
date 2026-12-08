#pragma once

#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace pyish::detail {

// The iterator behind range-for over pyish containers.
//
// It holds the container's address and an index, the way CPython's list and dict iterators
// do, so a loop can change the container without leaving a dangling iterator behind:
//  - Policy::check_size false (list, bytearray): the loop runs to the container's current
//    length, so items appended inside a loop are visited, as in Python.
//  - Policy::check_size true (dict, set): a change of size inside the loop raises Python's
//    RuntimeError ("dictionary changed size during iteration") at the next step.
//
// Policy supplies: container (the container type, const or not), size(c), get(c, i) (the
// value or reference the loop sees) and, when check_size, changed_size() (which throws).
//
// end() is an iterator marked as the end: comparing with it tests the index against the
// container's length at that moment. Both are one type, so the standard algorithms accept them.
template<typename Policy>
class indexed_iterator {
public:
    using container_type = typename Policy::container;
    using reference = decltype(Policy::get(std::declval<container_type&>(), std::size_t{}));
    using value_type = std::remove_cv_t<std::remove_reference_t<reference>>;
    using difference_type = std::ptrdiff_t;
    using pointer = void;
    using iterator_category = std::conditional_t<std::is_reference_v<reference>,
        std::forward_iterator_tag, std::input_iterator_tag>;
    using iterator_concept = std::forward_iterator_tag;

    indexed_iterator() = default;

    static indexed_iterator begin(container_type& c) noexcept {
        return indexed_iterator(&c, 0, Policy::size(c), false);
    }
    static indexed_iterator end(container_type& c) noexcept {
        return indexed_iterator(&c, 0, 0, true);
    }

    reference operator*() const { return Policy::get(*c_, i_); }

    indexed_iterator& operator++() noexcept {
        ++i_;
        return *this;
    }
    indexed_iterator operator++(int) noexcept {
        indexed_iterator old = *this;
        ++i_;
        return old;
    }

    friend bool operator==(const indexed_iterator& a, const indexed_iterator& b) {
        if (b.end_) {
            return a.end_ || a.at_end_();
        }
        if (a.end_) {
            return b.at_end_();
        }
        return a.i_ == b.i_;
    }

private:
    indexed_iterator(container_type* c, std::size_t i, std::size_t n, bool end) noexcept
        : c_(c), i_(i), n_(n), end_(end) {}

    bool at_end_() const {
        if constexpr (Policy::check_size) {
            if (Policy::size(*c_) != n_) {
                Policy::changed_size();
            }
            return i_ >= n_;
        } else {
            return i_ >= Policy::size(*c_);
        }
    }

    container_type* c_ = nullptr;
    std::size_t i_ = 0;
    std::size_t n_ = 0;  // with check_size: the size when the loop began
    bool end_ = true;
};

// A range of two iterators, for the views that range-for walks.
template<typename It>
struct iterator_range {
    It first;
    It last;
    It begin() const { return first; }
    It end() const { return last; }
};

template<typename T, typename = void>
struct has_begin_end : std::false_type {};

template<typename T>
struct has_begin_end<T, std::void_t<
    decltype(std::declval<const T&>().begin()),
    decltype(std::declval<const T&>().end())>> : std::true_type {};

template<typename T>
inline constexpr bool has_begin_end_v = has_begin_end<std::remove_cv_t<std::remove_reference_t<T>>>::value;

} // namespace pyish::detail
