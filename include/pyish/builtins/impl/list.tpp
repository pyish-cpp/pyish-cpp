#include "pyish/builtins/list.h"
#include "pyish/exceptions.h"
#include <algorithm>
#include <functional>
#include <sstream>

namespace pyish {

namespace detail {

inline std::size_t list_insert_index(long long index, std::size_t size) {
    long long normalized = index;
    const long long size_ll = static_cast<long long>(size);
    if (normalized < 0) {
        normalized += size_ll;
        if (normalized < 0) {
            normalized = 0;
        }
    }
    if (normalized > size_ll) {
        normalized = size_ll;
    }
    return static_cast<std::size_t>(normalized);
}

} // namespace detail

inline void List::insert(size_type index, const AnyObject& value) {
    if (index > items_.size()) {
        throw std::out_of_range("List::insert(): index out of range");
    }
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(index), value);
}

inline void List::insert(size_type index, AnyObject&& value) {
    if (index > items_.size()) {
        throw std::out_of_range("List::insert(): index out of range");
    }
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(index), std::move(value));
}

inline void List::insert(const Int& index, const AnyObject& value) {
    insert(detail::list_insert_index(index.to_int64(), items_.size()), value);
}

inline void List::insert(const Int& index, AnyObject&& value) {
    insert(detail::list_insert_index(index.to_int64(), items_.size()), std::move(value));
}

inline void List::erase(size_type index) {
    if (index >= items_.size()) {
        throw std::out_of_range("List::erase(): index out of range");
    }
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
}

inline void List::reverse() noexcept {
    std::reverse(items_.begin(), items_.end());
}

inline void List::sort() {
    std::stable_sort(items_.begin(), items_.end());  // Python's sort is stable
}

inline List List::copy() const {
    return List(items_);
}

inline void List::extend(const List& other) {
    items_.insert(items_.end(), other.items_.begin(), other.items_.end());
}

inline void List::extend(const std::vector<AnyObject>& values) {
    items_.insert(items_.end(), values.begin(), values.end());
}

inline List::size_type List::count(const AnyObject& value) const {
    size_type matches = 0;
    for (const auto& item : items_) {
        if (item == value) {
            ++matches;
        }
    }
    return matches;
}

inline List::size_type List::index(const AnyObject& value, size_type start) const {
    for (size_type i = start; i < items_.size(); ++i) {
        if (items_[i] == value) {
            return i;
        }
    }
    throw ValueError("list.index(x): x not in list");
}

inline std::string List::to_string() const {
    std::ostringstream oss;
    oss << "[";
    for (size_type i = 0; i < items_.size(); ++i) {
        if (i != 0) {
            oss << ", ";
        }
        oss << items_[i].repr().utf8();
    }
    oss << "]";
    return oss.str();
}

inline List List::operator+(const List& other) const {
    std::vector<AnyObject> result;
    result.reserve(items_.size() + other.items_.size());
    result.insert(result.end(), items_.begin(), items_.end());
    result.insert(result.end(), other.items_.begin(), other.items_.end());
    return List(std::move(result));
}

inline List List::__getitem__(const Slice& slice) const {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(items_.size()));
    std::vector<AnyObject> result;

    if (step > 0) {
        for (long long index = start; index < stop; index += step) {
            result.push_back(items_[static_cast<size_type>(index)]);
        }
    } else {
        for (long long index = start; index > stop; index += step) {
            result.push_back(items_[static_cast<size_type>(index)]);
        }
    }

    return List(std::move(result));
}

inline AnyObject List::__getitem__(const Int& index) const {
    long long normalized = index.to_int64();
    const long long size = static_cast<long long>(items_.size());
    if (normalized < 0) {
        normalized += size;
    }
    if (normalized < 0 || normalized >= size) {
        throw IndexError("list index out of range");
    }
    return items_[static_cast<size_type>(normalized)];
}

inline void List::__setitem__(const Int& index, const AnyObject& value) {
    long long normalized = index.to_int64();
    const long long size = static_cast<long long>(items_.size());
    if (normalized < 0) {
        normalized += size;
    }
    if (normalized < 0 || normalized >= size) {
        throw IndexError("list assignment index out of range");
    }
    items_[static_cast<size_type>(normalized)] = value;
}

inline void List::__setitem__(const Slice& slice, const List& values) {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(items_.size()));

    if (step == 1) {
        // An empty "backwards" slice like [3:1] still marks the insertion point at start.
        const size_type erase_begin = static_cast<size_type>(start);
        const size_type erase_end = static_cast<size_type>(std::max(start, stop));
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(erase_begin),
            items_.begin() + static_cast<std::ptrdiff_t>(erase_end));
        items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(erase_begin),
            values.items_.begin(), values.items_.end());
        return;
    }

    std::vector<size_type> indices;
    if (step > 0) {
        for (long long index = start; index < stop; index += step) {
            indices.push_back(static_cast<size_type>(index));
        }
    } else {
        for (long long index = start; index > stop; index += step) {
            indices.push_back(static_cast<size_type>(index));
        }
    }

    if (indices.size() != values.size()) {
        throw ValueError("attempt to assign sequence of size " +
            std::to_string(values.size()) + " to extended slice of size " +
            std::to_string(indices.size()));
    }

    for (size_type i = 0; i < indices.size(); ++i) {
        items_[indices[i]] = values.items_[i];
    }
}

inline void List::__delitem__(const Int& index) {
    long long normalized = index.to_int64();
    const long long size = static_cast<long long>(items_.size());
    if (normalized < 0) {
        normalized += size;
    }
    if (normalized < 0 || normalized >= size) {
        throw IndexError("list deletion index out of range");
    }
    erase(static_cast<size_type>(normalized));
}

inline void List::__delitem__(const Slice& slice) {
    const auto [start, stop, step] = slice.indices(static_cast<long long>(items_.size()));

    if (step == 1) {
        if (stop > start) {
            items_.erase(
                items_.begin() + static_cast<std::ptrdiff_t>(start),
                items_.begin() + static_cast<std::ptrdiff_t>(stop));
        }
        return;
    }

    std::vector<size_type> indices;
    if (step > 0) {
        for (long long index = start; index < stop; index += step) {
            indices.push_back(static_cast<size_type>(index));
        }
    } else {
        for (long long index = start; index > stop; index += step) {
            indices.push_back(static_cast<size_type>(index));
        }
    }

    // Erase from the highest index down so earlier erasures don't shift later targets.
    std::sort(indices.begin(), indices.end(), std::greater<size_type>());
    for (size_type index : indices) {
        erase(index);
    }
}

inline bool List::operator==(const List& other) const {
    if (items_.size() != other.items_.size()) {
        return false;
    }
    for (size_type i = 0; i < items_.size(); ++i) {
        if (!(items_[i] == other.items_[i])) {
            return false;
        }
    }
    return true;
}

inline bool List::operator<(const List& other) const {
    const size_type common = items_.size() < other.items_.size() ? items_.size() : other.items_.size();
    for (size_type i = 0; i < common; ++i) {
        if (items_[i] == other.items_[i]) {
            continue;
        }
        return items_[i] < other.items_[i];
    }
    return items_.size() < other.items_.size();
}

inline bool List::__bool__() const {
    return !items_.empty();
}

inline std::size_t List::__hash__() const {
    throw TypeError("unhashable type: 'list'");
}

inline str List::__repr__() const {
    return str(to_string());
}

inline str List::__str__() const {
    return str(to_string());
}

} // namespace pyish
