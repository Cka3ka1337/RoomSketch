#pragma once
#include <cmath>
#include <algorithm>
#include <openvr.h>

struct V2 { float x = 0, z = 0; };
struct V3 {
    float x = 0, y = 0, z = 0;
    V3() {}
    V3(float a, float b, float c) : x(a), y(b), z(c) {}
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    float len() const { return std::sqrt(x * x + y * y + z * z); }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V3 norm(V3 a) { float l = a.len(); return l > 1e-9f ? a * (1.f / l) : V3(0, 0, 0); }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float smooth01(float e0, float e1, float x) { // smoothstep, e0 may be > e1
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f); return t * t * (3 - 2 * t);
}

// Rigid transform constrained to gravity: rotate about Y by yaw, then translate.
struct Rigid {
    float yaw = 0; V3 t;
    V3 apply(V3 p) const {
        float c = std::cos(yaw), s = std::sin(yaw);
        return {c * p.x + s * p.z + t.x, p.y + t.y, -s * p.x + c * p.z + t.z};
    }
    V3 rot(V3 p) const { float c = std::cos(yaw), s = std::sin(yaw); return {c * p.x + s * p.z, p.y, -s * p.x + c * p.z}; }
    Rigid inv() const { Rigid r; r.yaw = -yaw; r.t = r.rot(t) * -1.f; return r; }
};

inline V3 matPos(const vr::HmdMatrix34_t& m) { return {m.m[0][3], m.m[1][3], m.m[2][3]}; }
inline V3 matCol(const vr::HmdMatrix34_t& m, int c) { return {m.m[0][c], m.m[1][c], m.m[2][c]}; }
inline vr::HmdMatrix34_t makeMat(V3 X, V3 Y, V3 Z, V3 P) {
    vr::HmdMatrix34_t m;
    m.m[0][0] = X.x; m.m[0][1] = Y.x; m.m[0][2] = Z.x; m.m[0][3] = P.x;
    m.m[1][0] = X.y; m.m[1][1] = Y.y; m.m[1][2] = Z.y; m.m[1][3] = P.y;
    m.m[2][0] = X.z; m.m[2][1] = Y.z; m.m[2][2] = Z.z; m.m[2][3] = P.z;
    return m;
}
// yaw of a pose (heading of its X axis projected on floor), consistent with Rigid::rot
inline float matYaw(const vr::HmdMatrix34_t& m) {
    V3 x = matCol(m, 0);
    if (std::fabs(x.x) + std::fabs(x.z) < 0.2f) { V3 z = matCol(m, 2); return std::atan2(z.x, z.z); }
    return std::atan2(-x.z, x.x);
}
inline float angWrap(float a) { while (a > 3.14159265f) a -= 6.2831853f; while (a < -3.14159265f) a += 6.2831853f; return a; }

// distance from point (x,z) to segment ab
inline float distSeg2(V2 p, V2 a, V2 b, float* tOut = nullptr) {
    float dx = b.x - a.x, dz = b.z - a.z, l2 = dx * dx + dz * dz;
    float t = l2 > 1e-9f ? clampf(((p.x - a.x) * dx + (p.z - a.z) * dz) / l2, 0, 1) : 0;
    if (tOut) *tOut = t;
    float ex = a.x + dx * t - p.x, ez = a.z + dz * t - p.z;
    return std::sqrt(ex * ex + ez * ez);
}
template <class C> bool pointInPoly(V2 p, const C& poly) {
    bool in = false; size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const V2 &a = poly[i], &b = poly[j];
        if (((a.z > p.z) != (b.z > p.z)) && (p.x < (b.x - a.x) * (p.z - a.z) / (b.z - a.z) + a.x)) in = !in;
    }
    return in;
}
