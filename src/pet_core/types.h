#pragma once

// pet_core · 基础纯逻辑类型（C++17、仅标准库）
// Vec2 / RectD / Rng / 角度与步长工具。无平台依赖、无全局状态。

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace petcore {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 6.28318530717958647692;

// ---------------------------------------------------------------------------
// 二维向量（屏幕 DIP 坐标）
// ---------------------------------------------------------------------------
struct Vec2 {
    double x = 0.0, y = 0.0;
};

inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator-(Vec2 a) { return {-a.x, -a.y}; }
inline Vec2 operator*(Vec2 a, double s) { return {a.x * s, a.y * s}; }
inline Vec2 operator*(double s, Vec2 a) { return {a.x * s, a.y * s}; }
inline Vec2 operator/(Vec2 a, double s) { return {a.x / s, a.y / s}; }
inline Vec2& operator+=(Vec2& a, Vec2 b) { a.x += b.x; a.y += b.y; return a; }
inline Vec2& operator-=(Vec2& a, Vec2 b) { a.x -= b.x; a.y -= b.y; return a; }
inline Vec2& operator*=(Vec2& a, double s) { a.x *= s; a.y *= s; return a; }

inline double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline double len(Vec2 a) { return std::hypot(a.x, a.y); }
inline double dist(Vec2 a, Vec2 b) { return len(a - b); }
inline Vec2 norm(Vec2 a) {
    const double l = len(a);
    return l > 1e-9 ? Vec2{a.x / l, a.y / l} : Vec2{1.0, 0.0};
}
inline Vec2 lerp(Vec2 a, Vec2 b, double t) { return a + (b - a) * t; }
inline Vec2 clamp(Vec2 v, double lo, double hi) {
    return {std::clamp(v.x, lo, hi), std::clamp(v.y, lo, hi)};
}
// 单帧位移限幅：从 from 朝 to 最多走 maxStep。
inline Vec2 limitStep(Vec2 from, Vec2 to, double maxStep) {
    const Vec2 d = to - from;
    const double l = len(d);
    if (l <= maxStep || l <= 1e-12) return to;
    return from + d * (maxStep / l);
}

// ---------------------------------------------------------------------------
// 轴对齐矩形
// ---------------------------------------------------------------------------
struct RectD {
    double l = 0.0, t = 0.0, r = 0.0, b = 0.0;
    double w() const { return std::max(0.0, r - l); }
    double h() const { return std::max(0.0, b - t); }
    double cx() const { return 0.5 * (l + r); }
    double cy() const { return 0.5 * (t + b); }
    bool contains(Vec2 p, double eps = 1e-6) const {
        return p.x >= l - eps && p.x <= r + eps && p.y >= t - eps && p.y <= b + eps;
    }
    bool valid() const { return r >= l && b >= t; }
    RectD inset(double m) const { return {l + m, t + m, r - m, b - m}; }
    RectD expand(double mx, double my) const { return {l - mx, t - my, r + mx, b + my}; }
    Vec2 clamp(Vec2 p) const {
        return {std::clamp(p.x, std::min(l, r), std::max(l, r)),
                std::clamp(p.y, std::min(t, b), std::max(t, b))};
    }
};
inline RectD intersectRect(const RectD& a, const RectD& b) {
    return {std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)};
}

// ---------------------------------------------------------------------------
// 随机数：xorshift32（可注入种子）
// ---------------------------------------------------------------------------
struct Rng {
    uint32_t s = 0x9e3779b9u;
    explicit Rng(uint32_t seed = 0x9e3779b9u) { reseed(seed); }
    void reseed(uint32_t seed) { s = seed ? seed : 0x9e3779b9u; }
    uint32_t next() {
        uint32_t x = s;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s = x ? x : 0x9e3779b9u;
        return s;
    }
    double unit() { return static_cast<double>(next() & 0xFFFFFFu) / 16777216.0; }
    double range(double a, double b) { return a + (b - a) * unit(); }
    int pick(int n) { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<uint32_t>(n)); }
};

// ---------------------------------------------------------------------------
// 角度
// ---------------------------------------------------------------------------
inline double wrapAngle(double a) {
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}
inline double wrapPi(double a) { return wrapAngle(a); }

} // namespace petcore
