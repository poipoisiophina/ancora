// ancora_tilt.h
// Tilt stick: the controller's rotation replaces a stick that is stuck. Plain
// functions so test\ancora_test.cpp can run them; used by the logic dll.
// The thumb on the cap starts it: the rotation at that moment is the middle. From
// there, rolling right (clockwise seen from behind) is stick right and tipping the
// front down is stick forward; turning left or right around the controller's own up
// axis does nothing. Thumb off is 0,0, and the next touch sets a new middle.
// StuckWatch tells when the stick needs that: with the thumb off a working stick comes
// back to its center, a stuck one stays away. Judged with the thumb off only, so the
// answer never changes in the middle of a push. Edge learning pauses on it too.

#pragma once
#include <algorithm>
#include <cmath>
#include "ancora_rest.h"

const int kTiltDeadDefault = 5;         // degrees from the middle that still read 0
const int kTiltFullDefault = 25;        // degrees from the middle that read a full push
const int kTiltDeadMax = 45, kTiltFullMax = 90;
const double kTiltReleaseMs = 100.0;    // touch off for less than this is a sensor flicker, not a let-go
const double kTiltPoseMs = 200.0;       // no valid pose for longer than this: 0,0 and a new middle
// the stuck limit the user sets in place of the learned one, in stick reach from 0,0
const float kStuckLimitDefault = 0.70f, kStuckLimitMin = 0.30f, kStuckLimitMax = 0.95f;

struct TiltSettings {
    bool on = false;
    int  dead = kTiltDeadDefault;
    int  full = kTiltFullDefault;       // always more than dead (tilt_clamp)
    bool only_stuck = true;             // steer only while the stick is stuck (StuckWatch), else always
    bool limit_learn = true;            // the stuck limit is learned from let-gos (stuck_limits), else limit
    float limit = kStuckLimitDefault;   // kStuckLimitMin..kStuckLimitMax
};

inline void tilt_clamp(TiltSettings& t) {
    t.dead = t.dead < 0 ? 0 : t.dead > kTiltDeadMax ? kTiltDeadMax : t.dead;
    t.full = t.full <= t.dead ? t.dead + 1 : t.full > kTiltFullMax ? kTiltFullMax : t.full;
    t.limit = !(t.limit >= kStuckLimitMin) ? kStuckLimitMin : t.limit > kStuckLimitMax ? kStuckLimitMax : t.limit;
}

// How far out from 0,0 a stick rests with the thumb off, in two groups: let-gos that
// came back and let-gos that stayed caught. Nothing about the place is fixed: the split
// is found in the stick's own last let-gos (RestWatch), where the two groups are tightest
// (least squares). The two ends every stick has take part as one let-go each, its center
// (back) and 1 (at the rim), so a stick that was never caught, or always is, splits too.
// The center is the saved one, a rest point the user confirmed, so it always counts as
// back; without one it is 0. For a worn stick that rests far out, 0 in place of its saved
// center would pull the split down among its normal let-gos.
// A worn stick wobbles where it rests, so the limit keeps kStuckBeyond from the center,
// and free again takes kStuckGap less than stuck: without them one that rests near the
// limit changes its answer every few seconds. A limit the user set keeps that distance
// too: at or below the saved center the stick would count as stuck where it rests.
const float kStuckBeyond = 0.15f;
const float kStuckGap = 0.10f;
const float kStuckBack = 0.05f;         // this close to the saved center is always free

// the lowest limit for a saved center center_reach out from 0,0: kStuckBeyond past it,
// or half way to the rim when that is nearer
inline float stuck_floor(float center_reach) {
    return std::fmin(center_reach + kStuckBeyond, (center_reach + 1) / 2);
}

struct StuckLimits {
    float back = 0, caught = 1;         // the furthest let-go that came back, the nearest caught one
    float center = 0;                   // how far out the saved center is
    float fixed = 0;                    // a limit the user set, 0 = learned
    // further out: stuck
    float limit() const {
        return std::fmax(fixed > 0 ? fixed : (back + caught) / 2, stuck_floor(center));
    }
    // a stuck one has to come in to here; under a set limit by kStuckGap only
    float release() const {
        float l = limit(), in = fixed > 0 ? l - kStuckGap : std::fmin((back + l) / 2, l - kStuckGap);
        return std::fmin(l, std::fmax(in, center + kStuckBack));
    }
};

inline StuckLimits stuck_limits(const RestWatch& rest, float center_reach) {
    float v[kRestSamples + 2] = {std::fmin(1.0f, center_reach), 1.0f};
    int n = 2;
    for (int k = 0; k < rest.count; ++k)
        v[n++] = std::fmin(1.0f, std::sqrt(rest.sx[k] * rest.sx[k] + rest.sy[k] * rest.sy[k]));
    std::sort(v, v + n);
    StuckLimits best;
    best.center = center_reach;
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
// Stuck takes one such part, free again this many in a row within one let-go: a worn
// stick that creeps in and out between short let-gos would otherwise keep switching
const int kStuckFreeParts = 3;
// A stick that was back since the let-go and is at its rim again was pushed by a thumb the
// sensor misses, or caught by itself. It counts as stuck until its reading has kept
// changing for kStuckThumbMs, with no pause over kStuckPauseMs: a caught one freezes
const double kStuckThumbMs = 500.0;
const double kStuckPauseMs = 300.0;
// With the thumb gate off games have that push already, so it stays a push until the
// reading has not changed for kStuckFrozenMs, as long as the gate itself waits
const double kStuckFrozenMs = 1000.0;
const float  kStuckStep = 0.004f;       // a smaller change is none (Quest steps are 1/127)

struct StuckWatch {
    bool stuck = false;

    // once a frame: the thumb sensor and the raw stick; suspect: the thumb gate takes it
    // for a push the sensor misses (TouchGate); gated: that gate is on, so games get 0,0
    // while the thumb is off. True when the answer changed
    bool step(bool touch, float x, float y, const StuckLimits& l, double now, bool suspect = false, bool gated = true) {
        bool moved = std::fabs(x - last_x) >= kStuckStep || std::fabs(y - last_y) >= kStuckStep;
        double pause = now - moved_at;
        if (moved) { moved_at = now; last_x = x; last_y = y; }
        if (touch) {
            start = -1;
            free_parts = 0;
            home = unread = thumb = false;
            return undo_guess();
        }
        if (suspect && home && (gated || stuck)) return step_unread(moved, pause, now);
        if (unread) {           // frozen, or off the rim
            unread = thumb = false;
            if (std::sqrt(x * x + y * y) <= l.limit() && undo_guess()) return true;
            guess = false;
        }
        if (start < 0) { start = now + kStuckSettleMs; sum = 0; n = 0; }
        if (now < start) return false;
        sum += std::sqrt(x * x + y * y);
        ++n;
        if (now - start < kStuckMs) return false;
        double reach = sum / n;
        start = now;
        sum = 0;
        n = 0;
        if (!stuck) {
            if (reach <= l.limit()) { home = true; return false; }
            if (home && !gated && now - moved_at < kStuckFrozenMs) return false;
            return stuck = true;
        }
        free_parts = reach > l.release() ? 0 : free_parts + 1;
        if (free_parts < kStuckFreeParts) return false;
        stuck = false;
        home = true;
        free_parts = 0;
        return true;
    }

private:
    // at the rim again with the thumb sensor off: a thumb or caught. moved: the reading
    // changed now, pause ms after the last change
    bool step_unread(bool moved, double pause, double now) {
        if (!unread) {
            unread = true;
            start = -1;
            free_parts = 0;
            moving_since = moved_at = now;
            if (stuck) return false;
            return stuck = guess = true;
        }
        if (thumb || !moved) return false;
        if (pause > kStuckPauseMs) moving_since = now;
        if (now - moving_since < kStuckThumbMs) return false;
        thumb = true;
        stuck = guess = false;
        return true;
    }

    // stuck only while that was open, and it ended without an answer: free as before
    bool undo_guess() {
        if (!guess) return false;
        stuck = guess = false;
        return true;
    }

    double start = -1, sum = 0;         // start of the part being averaged, -1 = thumb on
    int n = 0;
    int free_parts = 0;                 // parts in a row a stuck stick was back
    bool home = false;                  // judged free since the thumb came off
    bool unread = false;                // step_unread is at work
    bool thumb = false;                 // and found a thumb
    bool guess = false;                 // stuck only until it has an answer
    double moving_since = 0;
    double moved_at = 0;                // the reading last changed, to last_x, last_y
    float last_x = 0, last_y = 0;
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
