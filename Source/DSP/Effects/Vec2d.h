#pragma once

#include <juce_core/juce_core.h>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define ANATOMY_VEC2D_USE_SSE2 1
    #if defined(__AVX2__) || defined(__FMA__)
        #include <immintrin.h>
        #define ANATOMY_VEC2D_USE_FMA 1
    #endif
#elif defined(__aarch64__) || defined(_M_ARM64)
    #include <arm_neon.h>
    #define ANATOMY_VEC2D_USE_NEON64 1
#endif

/**
 * Vec2d (128-bit Stereo Double-Precision SIMD Wrapper)
 *
 * L/R 2チャネルを 64-bit 倍精度で同時演算する軽量ラッパー。
 * SSE2 (__m128d) / ARM64 NEON (float64x2_t) / スカラーを統一 API 化し、
 * 128段カスケードでも Debug/Release 双方でゼロオーバーヘッドに動作する。
 */
struct alignas(16) Vec2d
{
#if defined(ANATOMY_VEC2D_USE_SSE2)
    __m128d v;

    Vec2d() noexcept : v(_mm_setzero_pd()) {}
    explicit Vec2d(__m128d raw) noexcept : v(raw) {}
    Vec2d(double l, double r) noexcept : v(_mm_set_pd(r, l)) {}

    static inline Vec2d splat(double s) noexcept { return Vec2d(_mm_set1_pd(s)); }

    inline Vec2d operator+(Vec2d o) const noexcept { return Vec2d(_mm_add_pd(v, o.v)); }
    inline Vec2d operator-(Vec2d o) const noexcept { return Vec2d(_mm_sub_pd(v, o.v)); }
    inline Vec2d operator*(Vec2d o) const noexcept { return Vec2d(_mm_mul_pd(v, o.v)); }

    // a * b + c / a * b - c / c - a * b
    static inline Vec2d fmadd(Vec2d a, Vec2d b, Vec2d c) noexcept
    {
    #if defined(ANATOMY_VEC2D_USE_FMA)
        return Vec2d(_mm_fmadd_pd(a.v, b.v, c.v));
    #else
        return Vec2d(_mm_add_pd(_mm_mul_pd(a.v, b.v), c.v));
    #endif
    }

    static inline Vec2d fmsub(Vec2d a, Vec2d b, Vec2d c) noexcept
    {
    #if defined(ANATOMY_VEC2D_USE_FMA)
        return Vec2d(_mm_fmsub_pd(a.v, b.v, c.v));
    #else
        return Vec2d(_mm_sub_pd(_mm_mul_pd(a.v, b.v), c.v));
    #endif
    }

    static inline Vec2d fnmadd(Vec2d a, Vec2d b, Vec2d c) noexcept
    {
    #if defined(ANATOMY_VEC2D_USE_FMA)
        return Vec2d(_mm_fnmadd_pd(a.v, b.v, c.v));
    #else
        return Vec2d(_mm_sub_pd(c.v, _mm_mul_pd(a.v, b.v)));
    #endif
    }

    inline double getL() const noexcept { return _mm_cvtsd_f64(v); }
    inline double getR() const noexcept { return _mm_cvtsd_f64(_mm_unpackhi_pd(v, v)); }

#elif defined(ANATOMY_VEC2D_USE_NEON64)
    float64x2_t v;

    Vec2d() noexcept : v(vdupq_n_f64(0.0)) {}
    explicit Vec2d(float64x2_t raw) noexcept : v(raw) {}
    Vec2d(double l, double r) noexcept
    {
        double arr[2] = { l, r };
        v = vld1q_f64(arr);
    }

    static inline Vec2d splat(double s) noexcept { return Vec2d(vdupq_n_f64(s)); }

    inline Vec2d operator+(Vec2d o) const noexcept { return Vec2d(vaddq_f64(v, o.v)); }
    inline Vec2d operator-(Vec2d o) const noexcept { return Vec2d(vsubq_f64(v, o.v)); }
    inline Vec2d operator*(Vec2d o) const noexcept { return Vec2d(vmulq_f64(v, o.v)); }

    static inline Vec2d fmadd(Vec2d a, Vec2d b, Vec2d c) noexcept  { return Vec2d(vfmaq_f64(c.v, a.v, b.v)); }
    static inline Vec2d fmsub(Vec2d a, Vec2d b, Vec2d c) noexcept  { return Vec2d(vsubq_f64(vmulq_f64(a.v, b.v), c.v)); }
    static inline Vec2d fnmadd(Vec2d a, Vec2d b, Vec2d c) noexcept { return Vec2d(vfmsq_f64(c.v, a.v, b.v)); }

    inline double getL() const noexcept { return vgetq_lane_f64(v, 0); }
    inline double getR() const noexcept { return vgetq_lane_f64(v, 1); }

#else
    double l = 0.0;
    double r = 0.0;

    Vec2d() noexcept = default;
    Vec2d(double lv, double rv) noexcept : l(lv), r(rv) {}

    static inline Vec2d splat(double s) noexcept { return Vec2d(s, s); }

    inline Vec2d operator+(Vec2d o) const noexcept { return Vec2d(l + o.l, r + o.r); }
    inline Vec2d operator-(Vec2d o) const noexcept { return Vec2d(l - o.l, r - o.r); }
    inline Vec2d operator*(Vec2d o) const noexcept { return Vec2d(l * o.l, r * o.r); }

    static inline Vec2d fmadd(Vec2d a, Vec2d b, Vec2d c) noexcept  { return Vec2d(a.l * b.l + c.l, a.r * b.r + c.r); }
    static inline Vec2d fmsub(Vec2d a, Vec2d b, Vec2d c) noexcept  { return Vec2d(a.l * b.l - c.l, a.r * b.r - c.r); }
    static inline Vec2d fnmadd(Vec2d a, Vec2d b, Vec2d c) noexcept { return Vec2d(c.l - a.l * b.l, c.r - a.r * b.r); }

    inline double getL() const noexcept { return l; }
    inline double getR() const noexcept { return r; }
#endif
};
