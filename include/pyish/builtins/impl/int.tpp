#include "pyish/builtins/int.h"
#include "pyish/exceptions.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <charconv>
#include <sstream>
#include <stdexcept>
#include <cmath>

namespace pyish {

namespace {

inline uint64_t abs_u64(int64_t value) {
    if (value >= 0) {
        return static_cast<uint64_t>(value);
    }
    return static_cast<uint64_t>(-(value + 1)) + 1;
}

} // namespace

// ——— get_sign ———
inline int Int::get_sign() const {
    if (is_zero()) return 0;
    return is_small_ ? (small_value_ < 0 ? -1 : 1) : sign_;
}

// ——— to_digits_ (magnitude only) ———
inline std::vector<Int::Digit> Int::to_digits_(int64_t v) {
    if (v == 0) return {0};
    uint64_t uv = abs_u64(v);
    std::vector<Int::Digit> result;
    while (uv) {
        result.push_back(static_cast<Digit>(uv & 0xFFFFFFFF));
        uv >>= DIGIT_BITS;
    }
    return result;
}


// A big Int can still fit: small Ints stop at 2^62, int64 at 2^63.
inline bool Int::big_fits_int64_(int64_t& out) const noexcept {
    const std::vector<Digit>& d = *big_;
    if (d.size() > 2) return false;
    uint64_t mag = d.empty() ? 0 : d[0];
    if (d.size() == 2) mag |= static_cast<uint64_t>(d[1]) << DIGIT_BITS;
    if (sign_ > 0 && mag <= static_cast<uint64_t>(INT64_MAX)) {
        out = static_cast<int64_t>(mag);
        return true;
    }
    if (sign_ < 0 && mag <= static_cast<uint64_t>(INT64_MAX) + 1) {
        out = static_cast<int64_t>(uint64_t(0) - mag);
        return true;
    }
    return false;
}

// The top 64 bits of the magnitude, with every lower bit folded into the lowest (a sticky
// bit, below the 53 a double keeps), round as the whole number does; ldexp then scales.
inline double Int::to_double() const {
    if (is_small_) return static_cast<double>(small_value_);
    const std::vector<Digit>& d = *big_;
    std::size_t top = d.size();
    while (top > 0 && d[top - 1] == 0) --top;
    if (top == 0) return 0.0;
    const int high_bits = 64 - __builtin_clzll(static_cast<uint64_t>(d[top - 1]));
    const std::size_t bit_length = (top - 1) * DIGIT_BITS + static_cast<std::size_t>(high_bits);
    uint64_t mag = 0;
    bool sticky = false;
    if (bit_length <= 64) {
        for (std::size_t i = top; i > 0; --i) mag = (mag << DIGIT_BITS) | d[i - 1];
    } else {
        // Bits [bit_length - 64, bit_length) into mag.
        const std::size_t shift = bit_length - 64;
        const std::size_t word = shift / DIGIT_BITS;
        const unsigned offset = static_cast<unsigned>(shift % DIGIT_BITS);
        // Up to three digits cover 64 bits starting at an offset.
        unsigned __int128 window = 0;
        for (std::size_t i = std::min(top, word + 3); i > word; --i) {
            window = (window << DIGIT_BITS) | d[i - 1];
        }
        mag = static_cast<uint64_t>(window >> offset);
        if (offset && (static_cast<uint64_t>(window) & ((uint64_t(1) << offset) - 1))) sticky = true;
        for (std::size_t i = 0; i < word && !sticky; ++i) sticky = d[i] != 0;
        if (sticky) mag |= 1;
    }
    double result = static_cast<double>(mag);
    if (bit_length > 64) result = std::ldexp(result, static_cast<int>(bit_length - 64));
    if (std::isinf(result)) throw OverflowError("int too large to convert to float");
    return sign_ < 0 ? -result : result;
}

// ——— add_ (unsigned) ———
inline std::vector<Int::Digit> Int::add_(const std::vector<Int::Digit>& a, const std::vector<Int::Digit>& b) {
    std::vector<Int::Digit> result;
    result.reserve(std::max(a.size(), b.size()) + 1);

    uint64_t carry = 0;
    size_t i = 0;

    // Process while both have digits or carry remains
    for (; i < a.size() || i < b.size() || carry; ++i) {
        uint64_t sum = carry;
        if (i < a.size()) sum += a[i];
        if (i < b.size()) sum += b[i];

        result.push_back(static_cast<Digit>(sum & 0xFFFFFFFF));
        carry = sum >> DIGIT_BITS;  // safe: DIGIT_BITS = 32
    }

    return result;
}


// ——— lt_ (unsigned): a < b ———
inline bool Int::lt_(const std::vector<Digit>& a, const std::vector<Digit>& b) {
    if (a.size() != b.size()) return a.size() < b.size();
    for (size_t i = a.size(); i-- > 0; ) {
        if (a[i] != b[i]) return a[i] < b[i];
    }
    return false;
}

// ——— sub_unsigned_ (a >= b): returns a - b (unsigned) ———
inline std::vector<Int::Digit> Int::sub_unsigned_(const std::vector<Digit>& a, const std::vector<Digit>& b) {
    if (b.empty()) return a;
    std::vector<Digit> result = a;
    uint64_t borrow = 0;
    for (size_t i = 0; i < result.size(); ++i) {
        const uint64_t rhs = i < b.size() ? b[i] : 0;
        const uint64_t lhs = result[i];
        const uint64_t subtrahend = rhs + borrow;
        if (lhs < subtrahend) {
            result[i] = static_cast<Digit>((uint64_t{1} << DIGIT_BITS) + lhs - subtrahend);
            borrow = 1;
        } else {
            result[i] = static_cast<Digit>(lhs - subtrahend);
            borrow = 0;
        }
    }
    // Trim leading zeros
    while (result.size() > 1 && result.back() == 0) result.pop_back();
    return result;
}

inline std::vector<Int::Digit> Int::mul_(const std::vector<Int::Digit>& a, const std::vector<Int::Digit>& b) {
    // Handle zero: if either is zero, result is zero
    if (a.empty() || b.empty() || 
        (a.size() == 1 && a[0] == 0) || 
        (b.size() == 1 && b[0] == 0)) {
        return {0};
    }

    // Allocate result: max size = a.size() + b.size()
    std::vector<Int::Digit> result(a.size() + b.size(), 0);

    // Schoolbook multiplication: for each digit in a
    for (size_t i = 0; i < a.size(); ++i) {
        uint64_t carry = 0;
        // Multiply with all digits in b (plus carry propagation)
        for (size_t j = 0; j < b.size() || carry; ++j) {
            uint64_t prod = result[i + j] +
                            static_cast<uint64_t>(a[i]) * (j < b.size() ? b[j] : 0) +
                            carry;

            result[i + j] = static_cast<Int::Digit>(prod & 0xFFFFFFFF);
            carry = prod >> DIGIT_BITS;  // = prod >> 32
        }
    }

    // Trim leading zeros (but leave at least one digit if zero)
    while (result.size() > 1 && result.back() == 0) {
        result.pop_back();
    }

    return result;
}

constexpr int DIGIT_BITS = 32;

// Remove leading zero digits
inline void normalize(std::vector<Int::Digit>& v) {
    while (v.size() > 1 && v.back() == 0) {
        v.pop_back();
    }
}

// Shift left by 1 bit (in place)
inline void shift_left_one(std::vector<Int::Digit>& v) {
    if (v.empty()) return;

    Int::Digit carry = 0;
    for (auto& d : v) {
        Int::Digit new_carry = d >> 31;
        d = (d << 1) | carry;
        carry = new_carry;
    }
    if (carry) {
        v.push_back(carry);
    }
}

// Shift left by multiple bits (0 to 31)
inline void shift_left(std::vector<Int::Digit>& v, int bits) {
    if (bits == 0 || v.empty()) return;
    if (bits >= DIGIT_BITS) {
        // For simplicity, we only support 1-bit for binary division right now
        // You can extend this later if needed
        for (int i = 0; i < bits; ++i) {
            shift_left_one(v);
        }
        return;
    }
    // Single word shift left
    Int::Digit carry = 0;
    for (auto& d : v) {
        Int::Digit new_carry = d >> (DIGIT_BITS - bits);
        d = (d << bits) | carry;
        carry = new_carry;
    }
    if (carry) v.push_back(carry);
}



// Set a specific bit in the vector (little-endian)
inline void set_bit(std::vector<Int::Digit>& v, size_t bit_pos) {
    size_t word_idx = bit_pos / DIGIT_BITS;
    int bit_in_word = bit_pos % DIGIT_BITS;

    if (word_idx >= v.size()) {
        v.resize(word_idx + 1, 0);
    }
    v[word_idx] |= (Int::Digit(1) << bit_in_word);
}

std::pair<std::vector<Int::Digit>, std::vector<Int::Digit>>
inline Int::div_by_digit_(const std::vector<Int::Digit>& a, const Int::Digit &b) {
    if (b == 0)
        throw std::domain_error("division by zero");

    if (a.empty())
        return {{0}, {}};

    std::vector<Int::Digit> quotient;
    quotient.reserve(a.size());

    uint64_t remainder = 0;

    // Process from most significant digit to least (reverse order)
    for (auto it = a.rbegin(); it != a.rend(); ++it) {
        uint64_t current = (remainder << 32) | *it;
        
        Int::Digit q_digit = static_cast<Int::Digit>(current / b);
        remainder = current % b;

        quotient.push_back(q_digit);
    }

    // Reverse back to little-endian
    std::reverse(quotient.begin(), quotient.end());

    // Remove leading zeros from quotient
    while (quotient.size() > 1 && quotient.back() == 0)
        quotient.pop_back();

    // Remainder as single digit vector
    std::vector<Digit> rem_vec;
    if (remainder != 0)
        rem_vec.push_back(static_cast<Int::Digit>(remainder));

    return {quotient, rem_vec};
}

std::pair<std::vector<Int::Digit>, std::vector<Int::Digit>>
inline Int::div_binary_(const std::vector<Int::Digit>& a, const std::vector<Int::Digit>& b) {
    // Binary long division: bring down one bit of the dividend at a time, from the top.
    std::vector<Int::Digit> quotient(a.size(), 0);
    std::vector<Int::Digit> remainder{0};

    for (long long bit = static_cast<long long>(a.size()) * DIGIT_BITS - 1; bit >= 0; --bit) {
        shift_left(remainder, 1);
        const Int::Digit next = (a[static_cast<size_t>(bit) / DIGIT_BITS] >> (bit % DIGIT_BITS)) & 1u;
        remainder[0] |= next;
        normalize(remainder);

        if (!lt_(remainder, b)) {
            remainder = sub_unsigned_(remainder, b);
            set_bit(quotient, static_cast<size_t>(bit));
        }
    }

    normalize(quotient);
    normalize(remainder);
    return {quotient, remainder};
}

// ——— div_unsigned_ (long division): returns {q, r} (unsigned) ———
std::pair<std::vector<Int::Digit>, std::vector<Int::Digit>>
inline Int::div_unsigned_(const std::vector<Int::Digit>& u, const std::vector<Int::Digit>& v) {
    if (v.empty() || (v.size() == 1 && v[0] == 0))
        throw std::domain_error("division by zero");

    if (lt_(u, v))
        return {{0}, u};

    // Special case: single digit divisor
    if (v.size() == 1) {
        return div_by_digit_(u, Int::Digit(v[0]));
    }

    // TODO: normalization + full Knuth D (or use library)
    // For now, here's a correct but still simple version using binary long division (slower but correct and simple)
    return div_binary_(u, v);
}


// ——— to_int64_ (unsigned) ———
inline int64_t Int::to_int64_(const std::vector<Digit>& v) {
    if (v.empty()) return 0;
    int64_t result = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        result |= static_cast<int64_t>(v[i]) << (DIGIT_BITS * i);
    }
    return result;
}

// ——— normalize_ ———
inline void Int::normalize_() {
    if (is_small_) {
        return;
    }

    if (!big_) {
        big_ = std::vector<Digit>{0};
    }

    while (big_->size() > 1 && big_->back() == 0) {
        big_->pop_back();
    }

    if (big_->size() == 1 && (*big_)[0] == 0) {
        small_value_ = 0;
        is_small_ = true;
        big_.reset();
        sign_ = 1;
        return;
    }

    // Use the small representation whenever the value fits, so every value has exactly
    // one representation (equal values must hash equally).
    if (big_->size() <= 2) {
        const uint64_t magnitude = big_->size() == 2
            ? (static_cast<uint64_t>((*big_)[1]) << DIGIT_BITS) | (*big_)[0]
            : (*big_)[0];
        const bool fits = sign_ < 0
            ? magnitude <= static_cast<uint64_t>(MAX_SMALL) + 1   // MIN_SMALL == -(MAX_SMALL + 1)
            : magnitude <= static_cast<uint64_t>(MAX_SMALL);
        if (fits) {
            small_value_ = sign_ < 0 ? -static_cast<int64_t>(magnitude) : static_cast<int64_t>(magnitude);
            is_small_ = true;
            big_.reset();
            sign_ = 1;
        }
    }
}

// ——— parse_ (full support for 0x/0o/0b and sign) ———
inline void Int::parse_(const std::string& s) {
    std::string trimmed = s;
    // Trim whitespace
    size_t start = trimmed.find_first_not_of(" \t\n\r");
    size_t end = trimmed.find_last_not_of(" \t\n\r");
    if (start != std::string::npos) {
        trimmed = trimmed.substr(start, end - start + 1);
    } else {
        throw std::invalid_argument("empty integer literal");
    }

    // Parse sign
    bool negative = false;
    if (!trimmed.empty() && trimmed[0] == '-') {
        negative = true;
        trimmed = trimmed.substr(1);
    } else if (!trimmed.empty() && trimmed[0] == '+') {
        trimmed = trimmed.substr(1);
    }

    if (trimmed.empty()) {
        throw std::invalid_argument("sign with no digits");
    }

    // Detect base and strip prefix after the sign.
    int base = 10;
    if (trimmed.size() >= 2 && trimmed[0] == '0') {
        if (trimmed[1] == 'x' || trimmed[1] == 'X') {
            base = 16;
            trimmed = trimmed.substr(2);
        } else if (trimmed[1] == 'o' || trimmed[1] == 'O') {
            base = 8;
            trimmed = trimmed.substr(2);
        } else if (trimmed[1] == 'b' || trimmed[1] == 'B') {
            base = 2;
            trimmed = trimmed.substr(2);
        }
    }

    if (trimmed.empty()) {
        throw std::invalid_argument("base prefix with no digits");
    }

    if (trimmed.find_first_not_of("0") == std::string::npos) {
        small_value_ = 0;
        is_small_ = true;
        sign_ = 1;
        big_.reset();
        return;
    }

    // Parse digits into big int (magnitude)
    std::vector<Digit> digits = {0};
    for (char c : trimmed) {
        int d;
        switch (base) {
        case 10:
            if (!std::isdigit(c)) throw std::invalid_argument("Invalid decimal digit");
            d = c - '0';
            break;
        case 16:
            if (std::isdigit(c)) d = c - '0';
            else if (c >= 'a' && c <= 'f') d = 10 + c - 'a';
            else if (c >= 'A' && c <= 'F') d = 10 + c - 'A';
            else throw std::invalid_argument("Invalid hex digit");
            break;
        case 2:
            if (c != '0' && c != '1') throw std::invalid_argument("Invalid binary digit");
            d = c - '0';
            break;
        case 8:
            if (c < '0' || c > '7') throw std::invalid_argument("Invalid octal digit");
            d = c - '0';
            break;
        default:
            throw std::invalid_argument("Unsupported base");
        }

        // Multiply by base, add digit
        uint64_t carry = static_cast<uint64_t>(d);
        for (auto& digit : digits) {
            uint64_t prod = static_cast<uint64_t>(digit) * base + carry;
            digit = static_cast<Digit>(prod & 0xFFFFFFFF);
            carry = prod >> DIGIT_BITS;
        }
        while (carry) {
            digits.push_back(static_cast<Digit>(carry & 0xFFFFFFFF));
            carry >>= DIGIT_BITS;
        }
    }

    sign_ = negative ? -1 : 1;
    big_ = std::move(digits);
    is_small_ = false;
    normalize_();
}

// ——— as_digits_ (returns *magnitude* only) ———
inline std::vector<Int::Digit> Int::as_digits_() const {
    if (is_small_) {
        return to_digits_(small_value_);
    }
    return big_ ? *big_ : std::vector<Digit>{0};
}

// ——— is_zero() ———
inline bool Int::is_zero() const {
    return is_small_ ? small_value_ == 0 : big_ ? std::all_of(big_->begin(), big_->end(), [](Digit d){ return d == 0; }) : false;
}

// ——— to_string() ———
inline std::string Int::to_string() const {
    if (is_small_) {
        char buffer[24];
        const auto written = std::to_chars(buffer, buffer + sizeof buffer, small_value_);
        return std::string(buffer, written.ptr);
    }
    if (is_zero()) return "0";

    // Nine decimal digits at a time, least significant first, then reversed.
    std::vector<Digit> temp = as_digits_(); // copy
    const Digit DIV = 1000000000; // 1e9
    std::string reversed;
    while (!temp.empty()) {
        if (temp.size() == 1 && temp[0] == 0) break;

        uint64_t remainder = 0;
        for (int i = static_cast<int>(temp.size()) - 1; i >= 0; --i) {
            uint64_t combined = static_cast<uint64_t>(temp[i]) + remainder * (1ULL << DIGIT_BITS);
            temp[i] = static_cast<Digit>(combined / DIV);
            remainder = combined % DIV;
        }

        // Trim leading zeros in temp (from high end)
        while (!temp.empty() && temp.back() == 0) temp.pop_back();

        for (int k = 0; k < 9; ++k) {
            reversed += static_cast<char>('0' + remainder % 10);
            remainder /= 10;
        }
    }

    while (reversed.size() > 1 && reversed.back() == '0') reversed.pop_back();
    if (get_sign() < 0) reversed += '-';
    return std::string(reversed.rbegin(), reversed.rend());
}


// ——— operator+ ———
inline Int Int::operator+(const Int& other) const {
    if (is_small_ && other.is_small_) {
        __int128 sum = static_cast<__int128>(small_value_) + static_cast<__int128>(other.small_value_);
        if (sum >= MIN_SMALL && sum <= MAX_SMALL) {
            return Int(static_cast<long long>(sum));
        }
    }

    int sign1 = get_sign();
    int sign2 = other.get_sign();

    if (sign1 == 0) return other;
    if (sign2 == 0) return *this;

    if (sign1 > 0 && sign2 > 0) {
        return Int{1, add_(as_digits_(), other.as_digits_())};
    } else if (sign1 < 0 && sign2 < 0) {
        return Int{-1, add_(as_digits_(), other.as_digits_())};
    } else {
        // Opposite signs: subtract
        const auto& a = as_digits_();
        const auto& b = other.as_digits_();
        if (lt_(a, b)) {
            return sign2 > 0 ? Int{1, sub_unsigned_(b, a)} : Int{-1, sub_unsigned_(b, a)};
        } else {
            return sign1 > 0 ? Int{1, sub_unsigned_(a, b)} : Int{-1, sub_unsigned_(a, b)};
        }
    }
}

// ——— operator- (unary) ———
inline Int Int::operator-() const {
    if (is_zero()) return Int{0};
    int sign = get_sign();
    return Int{-sign, as_digits_()};
}

// ——— operator- (binary) ———
inline Int Int::operator-(const Int& other) const {
    return *this + (-other);
}

// ——— operator* ———
inline Int Int::operator*(const Int& other) const {
    if (is_zero() || other.is_zero()) return Int{0};
    if (is_small_ && other.is_small_) {
        __int128 product = static_cast<__int128>(small_value_) * static_cast<__int128>(other.small_value_);
        if (product >= MIN_SMALL && product <= MAX_SMALL) {
            return Int(static_cast<long long>(product));
        }
    }
    int sign = get_sign() * other.get_sign();
    return Int{sign, mul_(as_digits_(), other.as_digits_())};
}

// ——— operator/ ———
inline Int Int::operator/(const Int& other) const {
    auto res = __floordiv__(other);
    if (!res) throw std::runtime_error("division by zero");
    return *res;
}

// ——— operator% ———
inline Int Int::operator%(const Int& other) const {
    auto res = __mod__(other);
    if (!res) throw std::runtime_error("modulo by zero");
    return *res;
}

// ——— __floordiv__ ———
inline std::optional<Int> Int::__floordiv__(const Int& other) const {
    if (other.is_zero()) return std::nullopt;
    if (is_zero()) return Int{0};
    if (is_small_ && other.is_small_) {
        int64_t divisor = other.small_value_;
        int64_t quotient = small_value_ / divisor;
        int64_t remainder = small_value_ % divisor;
        if (remainder != 0 && ((remainder > 0) != (divisor > 0))) {
            --quotient;
        }
        return Int(quotient);
    }

    // Full sign-aware floor division
    int sign1 = get_sign();
    int sign2 = other.get_sign();
    int sign = sign1 * sign2;

    // For floor division: handle negative results correctly
    auto [q, r] = div_unsigned_(as_digits_(), other.as_digits_());

    // Python-style floor division: 
    // If remainder nonzero and signs differ, subtract 1 from quotient
    const bool remainder_nonzero = std::any_of(r.begin(), r.end(), [](Digit d) { return d != 0; });
    if (remainder_nonzero && (sign1 < 0) != (sign2 < 0)) {
        // Increment quotient by 1 (in magnitude)
        uint64_t carry = 1;
        for (auto& digit : q) {
            const uint64_t sum = static_cast<uint64_t>(digit) + carry;
            digit = static_cast<Digit>(sum & 0xFFFFFFFF);
            carry = sum >> 32;
        }
        if (carry) q.push_back(static_cast<Digit>(carry));
    }

    return Int{sign < 0 ? -1 : 1, q};
}

// ——— __mod__ ———
inline std::optional<Int> Int::__mod__(const Int& other) const {
    if (other.is_zero()) return std::nullopt;

    auto div_res = __floordiv__(other);
    if (!div_res) return std::nullopt;
    Int q = *div_res;

    // Python: a = b * q + r, 0 <= r < |b|
    return *this - (q * other);
}

// ——— operator== ———
inline bool Int::operator==(const Int& other) const {
    if (is_zero() && other.is_zero()) return true;
    return get_sign() == other.get_sign() && as_digits_() == other.as_digits_();
}

// ——— operator< ———
inline bool Int::operator<(const Int& other) const {
    if (is_small_ && other.is_small_) {
        return small_value_ < other.small_value_;
    }

    int s1 = get_sign();
    int s2 = other.get_sign();

    if (s1 == 0) return s2 > 0;
    if (s2 == 0) return s1 < 0;
    if (s1 < 0 && s2 > 0) return true;
    if (s1 > 0 && s2 < 0) return false;

    const auto& a = as_digits_();
    const auto& b = other.as_digits_();

    bool less = lt_(a, b);
    if (s1 > 0) {
        return less;
    }
    return a != b && !less;
}

// ——— __bool__ ———
inline bool Int::__bool__() const {
    return !is_zero();
}

// ——— __hash__ ———
// Python's: the value modulo 2**61 - 1 (sys.hash_info.modulus), with the sign, and -1 made -2,
// so an int hashes as the equal float and bool do (see Float::__hash__).
inline std::size_t Int::__hash__() const {
    constexpr uint64_t modulus = (uint64_t(1) << 61) - 1;
    uint64_t h;
    bool negative;
    if (is_small_) {
        negative = small_value_ < 0;
        const uint64_t mag = negative ? uint64_t(0) - static_cast<uint64_t>(small_value_)
                                      : static_cast<uint64_t>(small_value_);
        h = mag < modulus ? mag : mag % modulus;
    } else {
        negative = sign_ < 0;
        unsigned __int128 acc = 0;
        for (std::size_t i = big_->size(); i > 0; --i) {
            acc = ((acc << DIGIT_BITS) | (*big_)[i - 1]) % modulus;
        }
        h = static_cast<uint64_t>(acc);
    }
    int64_t result = negative ? -static_cast<int64_t>(h) : static_cast<int64_t>(h);
    if (result == -1) result = -2;
    return static_cast<std::size_t>(result);
}

// ——— __abs__ ———
inline Int Int::__abs__() const {
    return Int{1, as_digits_()};
}

inline void Int::init_from_int64_(int64_t v) {
    if (is_small(v)) {
        small_value_ = v;
        big_.reset();
        sign_ = 1;
        is_small_ = true;
        return;
    }

    small_value_ = 0;
    sign_ = v < 0 ? -1 : 1;
    is_small_ = false;
    big_ = to_digits_(v);
    normalize_();
}

// ——— CRTP ———
inline str Int::__repr__() const { return str(to_string()); }
inline str Int::__str__() const { return str(to_string()); }

} // namespace pyish
