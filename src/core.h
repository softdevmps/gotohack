#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <string>

// ── Safe memory reads (SEH protected) ──

template<typename T>
inline T R(uintptr_t addr) {
    __try { return *(volatile T*)addr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return T{}; }
}

inline uint64_t R64(uintptr_t a) { return R<uint64_t>(a); }
inline uint32_t R32(uintptr_t a) { return R<uint32_t>(a); }
inline uint16_t R16(uintptr_t a) { return R<uint16_t>(a); }
inline uint8_t  R8(uintptr_t a)  { return R<uint8_t>(a); }
inline float    RF(uintptr_t a)  { return R<float>(a); }

inline bool ReadBytes(uintptr_t addr, void* buf, size_t size) {
    __try {
        memcpy(buf, (const void*)addr, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool IsValid(uintptr_t p) {
    return p > 0x10000 && p < 0x7FFFFFFFFFFF;
}

// ── Math types ──

struct Vec3 {
    float x, y, z;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    float Length() const { return sqrtf(x * x + y * y + z * z); }
};

struct Vec2 { float x, y; };
struct Rot3 { float pitch, yaw, roll; };

// ── Quaternion rotation ──

inline Vec3 QuatRotate(const float q[4], Vec3 v) {
    float qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    float t0 = 2.0f * (qy * v.z - qz * v.y);
    float t1 = 2.0f * (qz * v.x - qx * v.z);
    float t2 = 2.0f * (qx * v.y - qy * v.x);
    return {
        v.x + qw * t0 + qy * t2 - qz * t1,
        v.y + qw * t1 + qz * t0 - qx * t2,
        v.z + qw * t2 + qx * t1 - qy * t0,
    };
}

// ── View vector construction (UE5: X forward, Y right, Z up) ──

struct ViewVectors { Vec3 fwd, right, up; };

inline ViewVectors MakeViewVectors(float pitch_deg, float yaw_deg, float roll_deg) {
    constexpr float D2R = 3.14159265358979f / 180.0f;
    float p = pitch_deg * D2R, y = yaw_deg * D2R, r = roll_deg * D2R;
    float cp = cosf(p), sp = sinf(p);
    float cy = cosf(y), sy = sinf(y);
    float cr = cosf(r), sr = sinf(r);
    return {
        {cp * cy,                           cp * sy,                            sp},
        {sr * sp * cy - cr * sy,            sr * sp * sy + cr * cy,            -sr * cp},
        {-(cr * sp * cy + sr * sy),         cy * sr - cr * sp * sy,             cr * cp},
    };
}

// ── World to screen projection ──

inline bool WorldToScreen(Vec3 world, Vec3 cam, const ViewVectors& v,
                          float fov, float sw, float sh, Vec2& out)
{
    if (fov <= 0.0f || fov >= 180.0f || sw <= 0 || sh <= 0) return false;
    Vec3 delta = world - cam;
    float depth = delta.Dot(v.fwd);
    if (depth < 1.0f) return false;
    float horiz = delta.Dot(v.right);
    float vert  = delta.Dot(v.up);
    constexpr float D2R = 3.14159265358979f / 180.0f;
    float focal = (sw * 0.5f) / tanf(fov * D2R * 0.5f);
    out.x = sw * 0.5f + horiz / depth * focal;
    out.y = sh * 0.5f - vert  / depth * focal;
    return std::isfinite(out.x) && std::isfinite(out.y);
}

// ── TEA cipher ──

inline uint64_t RotL64(uint64_t v, int c) {
    c &= 63;
    return (v << c) | (v >> ((64 - c) & 63));
}

inline void TeaDecryptXY(uint8_t* block, uint64_t key) {
    uint32_t x, y;
    memcpy(&x, block, 4);
    memcpy(&y, block + 4, 4);
    uint32_t total = (0x9E3779B9u * 10u);
    for (int i = 0; i < 10; i++) {
        uint32_t mixed = (((x << 4) ^ (x >> 5)) + x);
        uint32_t rot_val = (uint32_t)(RotL64(key, total >> 6) + total);
        y -= (mixed ^ rot_val);
        total -= 0x9E3779B9u;
        mixed = (((y << 4) ^ (y >> 5)) + y);
        rot_val = (uint32_t)(RotL64(key, total) + total);
        x -= (mixed ^ rot_val);
    }
    memcpy(block, &x, 4);
    memcpy(block + 4, &y, 4);
}

// ── FName XOR key (game-specific obfuscation) ──

inline uint8_t FNameXorKey(uint16_t length) {
    uint32_t m = length % 9;
    uint32_t k;
    switch (m) {
    case 0: k = length + (length & 0x1F) + 0x80; break;
    case 1: k = length + (length ^ 0xDF) + 0x80; break;
    case 2: k = length + (length | 0xCF) + 0x80; break;
    case 3: k = 33 * length + 128; break;
    case 4: k = length + (length >> 2) + 128; break;
    case 5: {
        uint32_t x = (3 * length - 41 + 0x80) & 0xFF;
        if (x < 0x80) x |= 0x80;
        return (uint8_t)((x | 0x7F) & 0xFF);
    }
    case 6: k = length + ((4 * length) | 5) + 128; break;
    case 7: k = length + ((length >> 4) | 7) + 128; break;
    case 8: k = length + (length ^ 0xC) + 128; break;
    default: k = 0; break;
    }
    return (uint8_t)(((k & 0xFF) | 0x7F) & 0xFF);
}
