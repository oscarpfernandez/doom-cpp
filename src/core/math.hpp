#pragma once

#include <algorithm>
#include <cmath>

namespace doom {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kHalfPi = 0.5 * kPi;

struct Vec2 {
    double x = 0.0;
    double y = 0.0;

    constexpr Vec2() = default;
    constexpr Vec2(double x_, double y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(double s) const { return {x * s, y * s}; }
    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }

    double Dot(const Vec2& o) const { return x * o.x + y * o.y; }
    double Cross(const Vec2& o) const { return x * o.y - y * o.x; }
    double LengthSq() const { return x * x + y * y; }
    double Length() const { return std::sqrt(LengthSq()); }
    Vec2 Normalized() const {
        double len = Length();
        if (len < 1e-9) return {0.0, 0.0};
        return {x / len, y / len};
    }
};

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline double NormalizeAngle(double angle) {
    while (angle >= kTwoPi) angle -= kTwoPi;
    while (angle < 0.0) angle += kTwoPi;
    return angle;
}

inline double NormalizeAngleSigned(double angle) {
    while (angle > kPi) angle -= kTwoPi;
    while (angle <= -kPi) angle += kTwoPi;
    return angle;
}

inline double DegreesToRadians(double deg) {
    return deg * (kPi / 180.0);
}

inline double ClosestPointOnSegmentT(const Vec2& p, const Vec2& a, const Vec2& b) {
    Vec2 ab = b - a;
    double denom = ab.LengthSq();
    if (denom < 1e-12) return 0.0;
    return std::clamp((p - a).Dot(ab) / denom, 0.0, 1.0);
}

inline Vec2 ClosestPointOnSegment(const Vec2& p, const Vec2& a, const Vec2& b) {
    double t = ClosestPointOnSegmentT(p, a, b);
    return a + (b - a) * t;
}

inline double DistancePointToSegment(const Vec2& p, const Vec2& a, const Vec2& b) {
    return (p - ClosestPointOnSegment(p, a, b)).Length();
}

// Returns > 0 if p is strictly to the left of directed line a->b,
// < 0 if strictly right, 0 if collinear.
inline double SideOfLine(const Vec2& p, const Vec2& a, const Vec2& b) {
    return (b - a).Cross(p - a);
}

inline bool SegmentsIntersect(const Vec2& a1, const Vec2& a2, const Vec2& b1, const Vec2& b2) {
    Vec2 r = a2 - a1;
    Vec2 s = b2 - b1;
    double rxs = r.Cross(s);
    if (std::abs(rxs) < 1e-9) return false;
    Vec2 qp = b1 - a1;
    double t = qp.Cross(s) / rxs;
    double u = qp.Cross(r) / rxs;
    return t > 0.001 && t < 0.999 && u > 0.001 && u < 0.999;
}

template <typename T>
inline T Clamp(T v, T lo, T hi) {
    return std::max(lo, std::min(hi, v));
}

} // namespace doom
