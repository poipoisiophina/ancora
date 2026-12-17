// ancora_tilt.h
// Tilt stick: the controller's rotation replaces a stick that is stuck. Plain
// functions so test\ancora_test.cpp can run them; used by the logic dll.
// The thumb on the cap starts it: the rotation at that moment is the middle. From
// there, rolling right (clockwise seen from behind) is stick right and tipping the
// front down is stick forward; turning left or right around the controller's own up
// axis does nothing. Thumb off is 0,0, and the next touch sets a new middle.
// StuckWatch tells when the stick needs that: with the thumb off a working stick comes
// back to its center, a stuck one stays away. Judged with the thumb off only, so the
// answer never changes in the middle of a push.

#pragma once
#include <algorithm>
#include <cmath>
#include "ancora_rest.h"

const int kTiltDeadDefault = 5;         // degrees from the middle that still read 0
const int kTiltFullDefault = 25;        // degrees from the middle that read a full push
const int kTiltDeadMax = 45, kTiltFullMax = 90;
const double kTiltReleaseMs = 100.0;    // touch off for less than this is a sensor flicker, not a let-go
const double kTiltPoseMs = 200.0;       // no valid pose for longer than this: 0,0 and a new middle

struct TiltSettings {
    bool on = false;
    int  dead = kTiltDeadDefault;
    int  full = kTiltFullDefault;       // always more than dead (tilt_clamp)
    bool only_stuck = true;             // steer only while the stick is stuck (StuckWatch), else always
};

inline void tilt_clamp(TiltSettings& t) {
    t.dead = t.dead < 0 ? 0 : t.dead > kTiltDeadMax ? kTiltDeadMax : t.dead;
    t.full = t.full <= t.dead ? t.dead + 1 : t.full > kTiltFullMax ? kTiltFullMax : t.full;
}

// How far out from 0,0 a stick rests with the thumb off, in two groups: let-gos that
// came back and let-gos that stayed caught. Nothing about the place is fixed: the split
// is found in the stick's own last let-gos (RestWatch), where the two groups are tightest
// (least squares). The two ends every stick has take part as one let-go each, 0 (back in
// the middle) and 1 (at the rim), so a stick that was never caught, or always is, splits
// too. The saved center is a rest point the user confirmed, so it always counts as back.
struct StuckLimits {
    float back = 0, caught = 1;         // the furthest let-go that came back, the nearest caught one
    float limit() const { return (back + caught) / 2; }      // further out: stuck
    float release() const { return (back + limit()) / 2; }   // a stuck one has to come in to here
};

inline StuckLimits stuck_limits(const RestWatch& rest, float center_reach) {
    float v[kRestSamples + 2] = {0.0f, 1.0f};
    int n = 2;
    for (int k = 0; k < rest.count; ++k)
        v[n++] = std::fmin(1.0f, std::sqrt(rest.sx[k] * rest.sx[k] + rest.sy[k] * rest.sy[k]));
    std::sort(v, v + n);
    StuckLimits best;
    double least = -1;
    for (int cut = 1; cut < n; ++cut) {
        if (v[cut] <= center_reach) continue;
        double err = 0;
        for (int part = 0; part < 2; ++part) {
            int from = part ? cut : 0, to = part ? n : cut;
            double mean = 0;
            for (int k = from; k < to; ++k) mean += v[k];
            mean /= to - from;
            for (int k = from; k < to; ++k) err += (v[k] - mean) * (v[k] - mean);
        }
        if (least >= 0 && err >= least) continue;
        least = err;
        best.back = std::fmax(v[cut - 1], center_reach);
        best.caught = v[cut];
    }
    return best;
}

const double kStuckSettleMs = 200.0;    // after a let-go the stick springs back, not judged
const double kStuckMs = 400.0;          // then the mean of this long is judged, again and again

struct StuckWatch {
    bool stuck = false;

    // once a frame: the thumb sensor and the raw stick. True when the answer changed
    bool step(bool touch, float x, float y, const StuckLimits& l, double now) {
        if (touch) { start = -1; return false; }
        if (start < 0) { start = now + kStuckSettleMs; sum = 0; n = 0; }
        if (now < start) return false;
        sum += std::sqrt(x * x + y * y);
        ++n;
        if (now - start < kStuckMs) return false;
        double reach = sum / n;
        start = now;
        sum = 0;
        n = 0;
        bool was = stuck;
        stuck = reach > (stuck ? l.release() : l.limit());
        return stuck != was;
    }

private:
    double start = -1, sum = 0;         // start of the part being averaged, -1 = thumb on
    int n = 0;
};

struct TiltQuat { double w = 1, x = 0, y = 0, z = 0; };

// the rotation of a 3x4 pose matrix (row major, as HmdMatrix34_t)
inline TiltQuat tilt_quat(const float* m) {
    double xx = m[0], yy = m[5], zz = m[10], tr = xx + yy + zz;
    TiltQuat q;
    if (tr > 0) {
        double s = 2 * std::sqrt(1 + tr);
        q = {s / 4, (m[9] - m[6]) / s, (m[2] - m[8]) / s, (m[4] - m[1]) / s};
    } else if (xx > yy && xx > zz) {
        double s = 2 * std::sqrt(1 + xx - yy - zz);
        q = {(m[9] - m[6]) / s, s / 4, (m[1] + m[4]) / s, (m[2] + m[8]) / s};
    } else if (yy > zz) {
        double s = 2 * std::sqrt(1 + yy - xx - zz);
        q = {(m[2] - m[8]) / s, (m[1] + m[4]) / s, s / 4, (m[6] + m[9]) / s};
    } else {
        double s = 2 * std::sqrt(1 + zz - xx - yy);
        q = {(m[4] - m[1]) / s, (m[2] + m[8]) / s, (m[6] + m[9]) / s, s / 4};
    }
    return q;
}

// degrees rolled right and tipped forward from mid to cur, on mid's own axes
// (x right, y up, z back, as OpenVR poses)
inline void tilt_angles(const TiltQuat& a, const TiltQuat& b, double& right, double& forward) {
    // conjugate(a) * b: the turn as seen from a
    double w = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    double x = a.w * b.x - a.x * b.w - a.y * b.z + a.z * b.y;
    double y = a.w * b.y - a.y * b.w - a.z * b.x + a.x * b.z;
    double z = a.w * b.z - a.z * b.w - a.x * b.y + a.y * b.x;
    if (w < 0) { w = -w; x = -x; y = -y; z = -z; }   // the short way round
    double n = std::sqrt(x * x + y * y + z * z);
    double deg = n > 1e-9 ? 2 * std::atan2(n, w) / n * 57.29577951308232 : 0.0;
    right = -z * deg;
    forward = -x * deg;
}

inline void tilt_output(const TiltSettings& t, double right, double forward, float& x, float& y) {
    double m = std::sqrt(right * right + forward * forward);
    if (!(m > t.dead)) { x = y = 0.0f; return; }
    double o = (m - t.dead) / (t.full - t.dead);
    if (o > 1) o = 1;
    x = (float)(right / m * o);
    y = (float)(forward / m * o);
}

struct TiltStick {
    bool  ready = false;        // a pose was seen, so the tilt can replace the stick
    float x = 0, y = 0;         // what games get

    // once a frame; pose: 3x4 matrix, nullptr when there is no valid one now
    void step(const TiltSettings& t, bool touch, const float* pose, double now) {
        if (touch) touch_at = now;
        if (pose) { ready = true; pose_at = now; }
        bool thumb = touch || (touch_at >= 0 && now - touch_at < kTiltReleaseMs);
        if (!thumb) touch_at = -1;
        if (!thumb || !ready || now - pose_at > kTiltPoseMs) {
            held = false;
            x = y = 0.0f;
            return;
        }
        if (!pose) return;      // a short gap keeps the last value
        TiltQuat q = tilt_quat(pose);
        if (!held) { held = true; mid = q; }
        double right, forward;
        tilt_angles(mid, q, right, forward);
        tilt_output(t, right, forward, x, y);
    }

private:
    bool held = false;          // mid is set
    TiltQuat mid;
    double touch_at = -1, pose_at = -1;
};
