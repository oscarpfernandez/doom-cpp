#pragma once

#include <cstdint>

namespace doom {

// 16.16 fixed-point number type modeled after DOOM's fixed_t
class Fixed {
public:
    static constexpr int kFracBits = 16;
    static constexpr int32_t kOne = 1 << kFracBits;

    constexpr Fixed() = default;
    constexpr explicit Fixed(int32_t raw_value, struct RawTag) : raw_(raw_value) {}
    constexpr Fixed(int value) : raw_(static_cast<int32_t>(value) << kFracBits) {}
    constexpr explicit Fixed(double value)
        : raw_(static_cast<int32_t>(value * static_cast<double>(kOne))) {}

    struct RawTag {};
    static constexpr Fixed FromRaw(int32_t raw) { return Fixed(raw, RawTag{}); }

    constexpr int32_t Raw() const { return raw_; }
    constexpr int ToInt() const { return raw_ >> kFracBits; }
    constexpr double ToDouble() const { return static_cast<double>(raw_) / static_cast<double>(kOne); }
    constexpr float ToFloat() const { return static_cast<float>(raw_) / static_cast<float>(kOne); }

    constexpr Fixed operator+(Fixed o) const { return FromRaw(raw_ + o.raw_); }
    constexpr Fixed operator-(Fixed o) const { return FromRaw(raw_ - o.raw_); }
    constexpr Fixed operator-() const { return FromRaw(-raw_); }
    constexpr Fixed operator*(Fixed o) const {
        return FromRaw(static_cast<int32_t>((static_cast<int64_t>(raw_) * o.raw_) >> kFracBits));
    }
    constexpr Fixed operator/(Fixed o) const {
        if (o.raw_ == 0) return FromRaw(0);
        return FromRaw(static_cast<int32_t>((static_cast<int64_t>(raw_) << kFracBits) / o.raw_));
    }

    Fixed& operator+=(Fixed o) { raw_ += o.raw_; return *this; }
    Fixed& operator-=(Fixed o) { raw_ -= o.raw_; return *this; }

    constexpr bool operator==(Fixed o) const { return raw_ == o.raw_; }
    constexpr bool operator!=(Fixed o) const { return raw_ != o.raw_; }
    constexpr bool operator<(Fixed o) const { return raw_ < o.raw_; }
    constexpr bool operator<=(Fixed o) const { return raw_ <= o.raw_; }
    constexpr bool operator>(Fixed o) const { return raw_ > o.raw_; }
    constexpr bool operator>=(Fixed o) const { return raw_ >= o.raw_; }

private:
    int32_t raw_ = 0;
};

} // namespace doom
