#pragma once

#include "pyish/builtins/int.h"
#include "pyish/collections/abc/immutable_sequence.h"
#include "pyish/object.h"
#include "pyish/str.h"
#include <cstddef>
#include <iterator>

namespace pyish {

class AnyIterator;

class Range : public object<Range>, public immutable_sequence<Range, Int> {
public:
    using size_type = std::size_t;
    using value_type = Int;

    explicit Range(long long stop);
    Range(long long start, long long stop, long long step = 1);
    explicit Range(const Int& stop);
    Range(const Int& start, const Int& stop, const Int& step = Int(1));

    size_type size() const noexcept { return length_; }
    Int at(size_type index) const;  // computed, so returned by value

    long long start() const noexcept { return start_; }
    long long stop() const noexcept { return stop_; }
    long long step() const noexcept { return step_; }

    bool contains_value(long long value) const noexcept;
    bool __contains__(const Int& value) const noexcept;

    str __repr__() const;
    str __str__() const;
    bool __bool__() const;
    std::size_t __hash__() const;
    bool __eq__(const Range& other) const;
    bool __lt__(const Range& other) const;
    AnyIterator __iter__() const;

    // for (const Int& i : range(10)). Iterators compare by index: the value one step past
    // the last can wrap around to the first. Steps are taken in unsigned arithmetic, which
    // wraps rather than overflows on that last step.
    class const_iterator {
    public:
        using value_type = Int;
        using reference = Int;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using iterator_category = std::input_iterator_tag;
        using iterator_concept = std::forward_iterator_tag;

        const_iterator() = default;
        const_iterator(unsigned long long value, unsigned long long step, size_type index) noexcept
            : value_(value), step_(step), index_(index) {}

        Int operator*() const { return Int(static_cast<long long>(value_)); }
        const_iterator& operator++() noexcept {
            value_ += step_;
            ++index_;
            return *this;
        }
        const_iterator operator++(int) noexcept {
            const_iterator old = *this;
            ++*this;
            return old;
        }
        friend bool operator==(const const_iterator& a, const const_iterator& b) noexcept {
            return a.index_ == b.index_;
        }

    private:
        unsigned long long value_ = 0;
        unsigned long long step_ = 1;
        size_type index_ = 0;
    };
    using iterator = const_iterator;
    const_iterator begin() const noexcept {
        return {static_cast<unsigned long long>(start_), static_cast<unsigned long long>(step_), 0};
    }
    const_iterator end() const noexcept { return {0, 0, length_}; }

private:
    void compute_length_();
    Int value_at_(size_type index) const;

    long long start_ = 0;
    long long stop_ = 0;
    long long step_ = 1;
    size_type length_ = 0;
};

} // namespace pyish

#include "pyish/builtins/impl/range.tpp"
