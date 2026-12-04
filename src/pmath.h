// Small vector / quaternion math for Potark. No external libraries.
#pragma once
#include <math.h>
#include <stdint.h>

struct v3 {
    float x, y, z;
    v3() : x(0), y(0), z(0) {}
    v3(float a, float b, float c) : x(a), y(b), z(c) {}
    explicit v3(float s) : x(s), y(s), z(s) {}
    float &operator[](int i) { return (&x)[i]; }
    float operator[](int i) const { return (&x)[i]; }
};
inline v3 operator+(v3 a, v3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline v3 operator-(v3 a, v3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline v3 operator-(v3 a) { return {-a.x, -a.y, -a.z}; }
inline v3 operator*(v3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline v3 operator*(float s, v3 a) { return {a.x * s, a.y * s, a.z * s}; }
inline v3 operator*(v3 a, v3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline v3 operator/(v3 a, float s) { return a * (1.0f / s); }
inline v3 &operator+=(v3 &a, v3 b) { a = a + b; return a; }
inline v3 &operator-=(v3 &a, v3 b) { a = a - b; return a; }
inline v3 &operator*=(v3 &a, float s) { a = a * s; return a; }
inline float dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline v3 cross(v3 a, v3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(v3 a) { return sqrtf(dot(a, a)); }
inline float len2(v3 a) { return dot(a, a); }
inline v3 norm(v3 a) { float l = len(a); return l > 1e-12f ? a / l : v3(0, 0, 1); }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline v3 lerp(v3 a, v3 b, float t) { return a + (b - a) * t; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }

struct quat {
    float x, y, z, w;
    quat() : x(0), y(0), z(0), w(1) {}
    quat(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
};
inline quat operator*(quat a, quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline quat qaxis(v3 axis, float ang) {
    axis = norm(axis);
    float s = sinf(ang * 0.5f);
    return {axis.x * s, axis.y * s, axis.z * s, cosf(ang * 0.5f)};
}
inline quat qnorm(quat q) {
    float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}
inline v3 qrot(quat q, v3 v) {
    v3 u(q.x, q.y, q.z);
    v3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
// Body axes: +X right, +Y up, -Z forward.
inline v3 qright(quat q) { return qrot(q, {1, 0, 0}); }
inline v3 qup(quat q) { return qrot(q, {0, 1, 0}); }
inline v3 qfwd(quat q) { return qrot(q, {0, 0, -1}); }
inline quat qslerp(quat a, quat b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) { b = {-b.x, -b.y, -b.z, -b.w}; d = -d; }
    if (d > 0.9995f) {
        quat r{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
        return qnorm(r);
    }
    float th = acosf(d), s = sinf(th);
    float wa = sinf((1 - t) * th) / s, wb = sinf(t * th) / s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}
// Rotation that looks along f with up hint u.
inline quat qlook(v3 f, v3 u) {
    f = norm(f);
    v3 r = cross(f, u);
    if (len2(r) < 1e-6f) r = cross(f, fabsf(f.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0));
    r = norm(r);
    v3 up = cross(r, f);
    // columns: r, up, -f
    float m00 = r.x, m01 = up.x, m02 = -f.x;
    float m10 = r.y, m11 = up.y, m12 = -f.y;
    float m20 = r.z, m21 = up.z, m22 = -f.z;
    float tr = m00 + m11 + m22;
    quat q;
    if (tr > 0) {
        float s = sqrtf(tr + 1.0f) * 2;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2;
        q = {0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2;
        q = {(m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2;
        q = {(m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s};
    }
    return qnorm(q);
}

// Deterministic RNG
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed = 1) : s(seed ? seed : 1) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (next() >> 8) * (1.0f / 16777216.0f); }
    float range(float a, float b) { return a + (b - a) * f(); }
    v3 unit() {
        for (;;) {
            v3 v(range(-1, 1), range(-1, 1), range(-1, 1));
            float l = len2(v);
            if (l > 0.01f && l <= 1) return v / sqrtf(l);
        }
    }
};

static const float PI = 3.14159265358979f;
