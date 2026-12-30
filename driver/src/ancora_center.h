// ancora_center.h
// Center offset: a worn stick that rests off center, measured on the Tune page,
// is moved back so its rest point reads 0,0. The shift is not a plain
// subtraction: every direction is rescaled so the rim stays the rim, so a full
// push still reads full in every direction, also toward the offset.
// Shared by the logic dll, the panel and test\ancora_test.cpp.
//
// For a rest point c (|c| < 1) and a reading p, d = p - c, u = d / |d|.
// Along u, the distance from c to the unit circle is
//   t = -(c . u) + sqrt((c . u)^2 - |c|^2 + 1)
// and the output is u |d| / t, capped at 1: c maps to 0, the rim to the rim.

#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

const float kMaxCenter = 0.85f;     // a rest point further out than this is clamped to it: some
                                    // travel has to stay on its far side
const float kCenterMin = 0.02f;     // the Tune page does not center a stick closer than this

struct CenterOffset {
    bool  on = false;
    float x = 0.0f, y = 0.0f;
};

inline CenterOffset center_clamped(float x, float y) {
    CenterOffset c;
    if (!std::isfinite(x) || !std::isfinite(y)) return c;
    float m = std::sqrt(x * x + y * y);
    if (m > kMaxCenter) { x *= kMaxCenter / m; y *= kMaxCenter / m; }
    c.on = true;
    c.x = x;
    c.y = y;
    return c;
}

// the centered reading for (x, y); unchanged when c is off
inline void center_map(const CenterOffset& c, float x, float y, float& ox, float& oy) {
    ox = x;
    oy = y;
    if (!c.on) return;
    float dx = x - c.x, dy = y - c.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-6f) { ox = oy = 0.0f; return; }
    float ux = dx / len, uy = dy / len;
    float b = c.x * ux + c.y * uy;
    float t = -b + std::sqrt(b * b - (c.x * c.x + c.y * c.y) + 1.0f);
    float m = t > 1e-6f ? len / t : 1.0f;
    if (m > 1.0f) m = 1.0f;
    ox = ux * m;
    oy = uy * m;
}

// "x,y"; false when empty or anything else
inline bool point_parse(const char* s, double& x, double& y) {
    const char* p = s;
    while (*p == ' ') ++p;
    if (!*p) return false;
    char* end = nullptr;
    x = std::strtod(p, &end);
    if (end == p) return false;
    p = end;
    while (*p == ' ') ++p;
    if (*p != ',') return false;
    ++p;
    y = std::strtod(p, &end);
    if (end == p) return false;
    p = end;
    while (*p == ' ') ++p;
    return !*p;
}

// empty or anything else = off
inline CenterOffset center_parse(const char* s) {
    double x, y;
    return point_parse(s, x, y) ? center_clamped((float)x, (float)y) : CenterOffset{};
}

inline std::string center_format(const CenterOffset& c) {
    if (!c.on) return "";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.3f,%.3f", c.x, c.y);
    return buf;
}

// Blocked strip (<hand>_blocked): a worn stick can drift along one line, from its center
// to the rim, where no deadzone reaches. Readings within kBlockedHalf of the line from the
// saved center through this point and on to the rim read 0,0, real pushes there too.
const float kBlockedHalf = 0.08f;

struct BlockedStrip {
    bool  on = false;
    float x = 0.0f, y = 0.0f;           // a point on the line, raw
    float half = kBlockedHalf;
    bool  learned = false;              // "auto": the line comes from the let-gos (drift_line)
};

// "auto" or "x,y"; empty, anything else or a point off the stick = off
inline BlockedStrip blocked_parse(const char* s) {
    BlockedStrip b;
    if (std::string(s) == "auto") { b.learned = true; return b; }
    double x, y;
    if (!point_parse(s, x, y) || !(std::fabs(x) <= 1.0 && std::fabs(y) <= 1.0)) return b;
    b.on = true;
    b.x = (float)x;
    b.y = (float)y;
    return b;
}

inline std::string blocked_format(const BlockedStrip& b) {
    if (b.learned) return "auto";
    CenterOffset c;
    c.on = b.on;
    c.x = b.x;
    c.y = b.y;
    return center_format(c);
}

// raw x, y lies in the strip
inline bool blocked_has(const BlockedStrip& b, const CenterOffset& c, float x, float y) {
    if (!b.on) return false;
    float ox = c.on ? c.x : 0.0f, oy = c.on ? c.y : 0.0f;
    float ux = b.x - ox, uy = b.y - oy, len = std::sqrt(ux * ux + uy * uy);
    if (len < kCenterMin) return false;   // the center itself gives no direction
    ux /= len;
    uy /= len;
    float dx = x - ox, dy = y - oy;
    return dx * ux + dy * uy >= 0 && std::fabs(dx * uy - dy * ux) <= b.half;
}

// The line a stick drifts along, from n raw rest points: their main axis through the
// center, toward the side they get furthest on, as wide as they scatter beside it. Off
// when fewer than kLineFar of them get past kLineFrom of the way to the rim, which a
// deadzone covers, or when they scatter more than kLineWidest beside it, so they are no
// line. One in kLineOdd may lie off the line: a single odd let-go decides nothing.
const float kLineFrom = 0.5f;
const int kLineFar = 3;
const int kLineOdd = 6;
const int kLineMost = 64;               // rest points looked at
const float kLineMargin = 0.03f;        // beside the furthest one
const float kLineWidest = 0.15f;

inline BlockedStrip drift_line(const float* xs, const float* ys, int n, const CenterOffset& c) {
    BlockedStrip b;
    if (n > kLineMost) n = kLineMost;
    float ox = c.on ? c.x : 0.0f, oy = c.on ? c.y : 0.0f;
    bool out[kLineMost] = {};
    for (int odd = 0; odd <= n / kLineOdd; ++odd) {
        double xx = 0, yy = 0, xy = 0;
        float most = 0, fx = 0, fy = 0;
        for (int i = 0; i < n; ++i) {
            if (out[i]) continue;
            float dx = xs[i] - ox, dy = ys[i] - oy, mx, my;
            xx += dx * dx; yy += dy * dy; xy += dx * dy;
            center_map(c, xs[i], ys[i], mx, my);
            float m = std::sqrt(mx * mx + my * my);
            if (m > most) { most = m; fx = dx; fy = dy; }
        }
        if (most <= kLineFrom) return b;
        double a = 0.5 * std::atan2(2 * xy, xx - yy);
        float ux = (float)std::cos(a), uy = (float)std::sin(a), side = 0;
        if (ux * fx + uy * fy < 0) { ux = -ux; uy = -uy; }
        int far_ones = 0, widest = -1;
        for (int i = 0; i < n; ++i) {
            float dx = xs[i] - ox, dy = ys[i] - oy, mx, my;
            if (out[i] || dx * ux + dy * uy < 0) continue;
            float beside = std::fabs(dx * uy - dy * ux);
            if (widest < 0 || beside > side) { side = beside; widest = i; }
            center_map(c, xs[i], ys[i], mx, my);
            if (std::sqrt(mx * mx + my * my) > kLineFrom) ++far_ones;
        }
        if (far_ones >= kLineFar && side + kLineMargin <= kLineWidest) {
            b.on = true;
            b.half = side + kLineMargin;
            b.x = ox + ux * 0.1f;
            b.y = oy + uy * 0.1f;
            return b;
        }
        if (widest < 0) return b;
        out[widest] = true;   // again without the one furthest beside the line
    }
    return b;
}
