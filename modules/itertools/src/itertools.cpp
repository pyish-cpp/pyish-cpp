#include "itertools.h"

namespace pyish::itertools::detail {

CountIterator::CountIterator(Int start, Int step)
    : current_(std::move(start)), step_(std::move(step)) {}

AnyObject CountIterator::__next__() {
    AnyObject value(current_);
    current_ = current_ + step_;
    return value;
}

str CountIterator::__repr__() const {
    return str("<itertools.count>");
}

str CountIterator::__str__() const {
    return __repr__();
}

bool CountIterator::__bool__() const {
    return true;
}

RepeatIterator::RepeatIterator(AnyObject value, std::optional<std::size_t> remaining)
    : value_(std::move(value)), remaining_(remaining) {}

AnyObject RepeatIterator::__next__() {
    if (remaining_ && *remaining_ == 0) {
        throw StopIteration("repeat exhausted");
    }
    if (remaining_) {
        --(*remaining_);
    }
    return value_;
}

str RepeatIterator::__repr__() const {
    return str("<itertools.repeat>");
}

str RepeatIterator::__str__() const {
    return __repr__();
}

bool RepeatIterator::__bool__() const {
    return true;
}

ChainIterator::ChainIterator(std::vector<AnyIterator> iterators)
    : iterators_(std::move(iterators)) {}

AnyObject ChainIterator::__next__() {
    while (current_ < iterators_.size()) {
        try {
            return iterators_[current_].__next__();
        } catch (const StopIteration&) {
            ++current_;
        }
    }
    throw StopIteration("chain exhausted");
}

str ChainIterator::__repr__() const {
    return str("<itertools.chain>");
}

str ChainIterator::__str__() const {
    return __repr__();
}

bool ChainIterator::__bool__() const {
    return true;
}

ISliceIterator::ISliceIterator(AnyIterator source, std::size_t start, std::optional<std::size_t> stop, std::size_t step)
    : source_(std::move(source)), current_index_(0), next_index_(start), stop_(stop), step_(step) {
    if (step_ == 0) {
        throw ValueError("islice step must be greater than zero");
    }
}

AnyObject ISliceIterator::__next__() {
    while (true) {
        if (stop_ && next_index_ >= *stop_) {
            throw StopIteration("islice exhausted");
        }
        while (current_index_ < next_index_) {
            source_.__next__();
            ++current_index_;
        }
        if (stop_ && current_index_ >= *stop_) {
            throw StopIteration("islice exhausted");
        }
        AnyObject value = source_.__next__();
        ++current_index_;
        next_index_ += step_;
        return value;
    }
}

str ISliceIterator::__repr__() const {
    return str("<itertools.islice>");
}

str ISliceIterator::__str__() const {
    return __repr__();
}

bool ISliceIterator::__bool__() const {
    return true;
}

EnumerateIterator::EnumerateIterator(AnyIterator source, Int start)
    : source_(std::move(source)), index_(std::move(start)) {}

AnyObject EnumerateIterator::__next__() {
    AnyObject value = source_.__next__();
    Tuple pair{index_, value};
    index_ = index_ + Int(1);
    return AnyObject(pair);
}

str EnumerateIterator::__repr__() const {
    return str("<itertools.enumerate>");
}

str EnumerateIterator::__str__() const {
    return __repr__();
}

bool EnumerateIterator::__bool__() const {
    return true;
}

CycleIterator::CycleIterator(AnyIterator source)
    : source_(std::move(source)) {}

AnyObject CycleIterator::__next__() {
    if (!source_exhausted_) {
        try {
            AnyObject value = source_.__next__();
            cache_.push_back(value);
            return value;
        } catch (const StopIteration&) {
            source_exhausted_ = true;
        }
    }

    if (cache_.empty()) {
        throw StopIteration("cycle exhausted");
    }

    AnyObject value = cache_[index_];
    index_ = (index_ + 1) % cache_.size();
    return value;
}

str CycleIterator::__repr__() const {
    return str("<itertools.cycle>");
}

str CycleIterator::__str__() const {
    return __repr__();
}

bool CycleIterator::__bool__() const {
    return true;
}

AccumulateIterator::AccumulateIterator(AnyIterator source)
    : source_(std::move(source)) {}

AnyObject AccumulateIterator::__next__() {
    if (!started_) {
        current_ = source_.__next__();
        started_ = true;
        return current_;
    }
    current_ = add_objects(current_, source_.__next__());
    return current_;
}

str AccumulateIterator::__repr__() const {
    return str("<itertools.accumulate>");
}

str AccumulateIterator::__str__() const {
    return __repr__();
}

bool AccumulateIterator::__bool__() const {
    return true;
}

CompressIterator::CompressIterator(AnyIterator data, AnyIterator selectors)
    : data_(std::move(data)), selectors_(std::move(selectors)) {}

AnyObject CompressIterator::__next__() {
    while (true) {
        AnyObject value = data_.__next__();
        AnyObject selector = selectors_.__next__();
        if (bool_(selector).__bool__()) {
            return value;
        }
    }
}

str CompressIterator::__repr__() const {
    return str("<itertools.compress>");
}

str CompressIterator::__str__() const {
    return __repr__();
}

bool CompressIterator::__bool__() const {
    return true;
}

ZipLongestIterator::ZipLongestIterator(std::vector<AnyIterator> iterators, AnyObject fillvalue)
    : iterators_(std::move(iterators)), exhausted_(iterators_.size(), false), fillvalue_(std::move(fillvalue)) {}

AnyObject ZipLongestIterator::__next__() {
    if (iterators_.empty()) {
        throw StopIteration("zip_longest exhausted");
    }

    std::vector<AnyObject> values;
    values.reserve(iterators_.size());
    bool produced_real = false;

    for (std::size_t i = 0; i < iterators_.size(); ++i) {
        if (exhausted_[i]) {
            values.push_back(fillvalue_);
            continue;
        }

        try {
            values.push_back(iterators_[i].__next__());
            produced_real = true;
        } catch (const StopIteration&) {
            exhausted_[i] = true;
            values.push_back(fillvalue_);
        }
    }

    if (!produced_real) {
        throw StopIteration("zip_longest exhausted");
    }

    return AnyObject(Tuple(std::move(values)));
}

str ZipLongestIterator::__repr__() const {
    return str("<itertools.zip_longest>");
}

str ZipLongestIterator::__str__() const {
    return __repr__();
}

bool ZipLongestIterator::__bool__() const {
    return true;
}

AnyObject add_objects(const AnyObject& lhs, const AnyObject& rhs) {
    return pyish::detail::add_objects(lhs, rhs);
}

} // namespace pyish::itertools::detail

namespace pyish::itertools {

AnyIterator count(Int start, Int step) {
    return AnyIterator(detail::CountIterator(std::move(start), std::move(step)));
}

} // namespace pyish::itertools
