// ancora_output.h
// What a game receives for one stick, as plain functions so test\ancora_test.cpp
// can run them: the thumb gate with its debounce and its fallback for a touch
// sensor that cannot be trusted, then the moving average, then the center
// offset (ancora_center.h), then the deadzone in its shape and edge stretch
// (ancora_edge.h), then the curve (ancora_deadzone.h). Used by the logic dll.

#pragma once
#include <cmath>
#include "ancora_center.h"
#include "ancora_deadzone.h"
#include "ancora_edge.h"

// The cap sensor can flicker for a moment while the thumb stays on: the gate
// only closes once touch has read off for kGateReleaseMs.
const double kGateReleaseMs = 25.0;

// A stick held near its rim with touch reading off is almost always a thumb the
// sensor does not see (a dead or flaky sensor, a silicone cap, the side of the
// thumb), not drift. After kGateSuspectMs of that, the gate opens while the stick
// stays at the rim (or until the sensor reads touch), so the stick still works.
// A worn stick can also catch at its rim and stay there after the thumb lets go.
// It then reports the very same reading over and over, which a thumb never does
// for long, so: the fallback only opens when the reading changed after the push
// at the rim began, and closes the gate again when the reading has not changed
// for kGateStuckMs. (x, y given to on_stick; without them it is not checked.)
const float  kGateSuspectReach = 0.9f;
const double kGateSuspectMs = 250.0;
const double kGateStuckMs = 1000.0;
// The fallback lasts while the stick is held at the rim: once it is back under
// kGateSuspectReach for kGateLeaveMs, the gate closes again, so a stick that
// drifts off the rim afterwards never leaks into games.
const double kGateLeaveMs = 300.0;
// <hand>_touch_trust=1 leaves the fallback out: thumb off is always thumb off
// (trust_sensor), for a worn stick that drifts to its rim and jitters there.
const float  kGateStillStep = 0.004f;   // a reading closer than this to the last one is the same (Quest steps are 1/127)

// what on_stick found
enum GateEvent { GATE_NONE = 0, GATE_SUSPECT = 1, GATE_STUCK = 2, GATE_LEFT = 3 };

// The gate is in one of three states:
//   TOUCH    the sensor reads the thumb: the stick passes.
//   OFF      no thumb: the gate closes kGateReleaseMs after touch went off (at once
//            when it was never on). A push held at the rim is timed (far_since).
//   SUSPECT  that push looked like a thumb the sensor misses: the stick passes until
//            the sensor reads touch (TOUCH), the stick leaves the rim for kGateLeaveMs
//            (OFF, GATE_LEFT) or its reading freezes for kGateStuckMs (OFF, GATE_STUCK).
struct TouchGate {
    enum State { OFF, TOUCH, SUSPECT };
    State  state = OFF;
    double off_since = -1;      // when touch last went off, -1 = never on
    double far_since = -1;      // OFF: start of the current push at the rim, -1 = none
    double near_since = -1;     // SUSPECT: since when the stick is off the rim, -1 = at the rim
    double changed_at = -1;     // when the reading last changed, -1 = not tracked
    float  last_x = 0, last_y = 0;

    bool touch() const { return state == TOUCH; }
    bool suspect() const { return state == SUSPECT; }

    void on_touch(bool t, double now) {
        if (t) {
            state = TOUCH;
            far_since = near_since = -1;
        } else if (state == TOUCH) {
            state = OFF;
            off_since = now;
        }
    }

    // raw stick magnitude m, and the raw reading (x, y) when known. GATE_SUSPECT:
    // this reading made the sensor suspect; GATE_STUCK: the suspect stick froze, the
    // gate is closed again; GATE_LEFT: it left the rim, the gate is closed again
    int on_stick(float m, double now, float x = NAN, float y = NAN) {
        bool tracked = std::isfinite(x) && std::isfinite(y);
        if (tracked && (changed_at < 0 || std::fabs(x - last_x) >= kGateStillStep || std::fabs(y - last_y) >= kGateStillStep)) {
            changed_at = now;
            last_x = x;
            last_y = y;
        }
        switch (state) {
        case TOUCH:
            far_since = -1;
            return GATE_NONE;
        case SUSPECT:
            if (tracked && now - changed_at >= kGateStuckMs) return leave_suspect(GATE_STUCK);
            // back off the rim for kGateLeaveMs: a thumb the sensor misses has let go, or
            // a drifting stick only touched the rim; either way the gate closes again
            if (m >= kGateSuspectReach) near_since = -1;
            else if (near_since < 0) near_since = now;
            else if (now - near_since >= kGateLeaveMs) return leave_suspect(GATE_LEFT);
            return GATE_NONE;
        case OFF:
            if (m < kGateSuspectReach) { far_since = -1; return GATE_NONE; }
            if (far_since < 0) { far_since = now; return GATE_NONE; }
            if (now - far_since < kGateSuspectMs) return GATE_NONE;
            if (tracked && changed_at <= far_since) return GATE_NONE;   // not moved since the push at the rim began
            state = SUSPECT;
            near_since = -1;
            return GATE_SUSPECT;
        }
        return GATE_NONE;
    }

    // instead of on_stick while the sensor is always believed: no fallback, and one
    // that is open ends now
    void trust_sensor() {
        if (state == SUSPECT) state = OFF;
        far_since = near_since = -1;
    }

    bool closed(double now) const {
        if (state != OFF) return false;
        return off_since < 0 || now - off_since >= kGateReleaseMs;
    }

private:
    int leave_suspect(int event) {
        state = OFF;
        far_since = near_since = -1;
        return event;
    }
};

struct StickSettings {
    bool  correct = false;      // master switch and this hand both on
    float deadzone = 0.0f;
    DeadzoneShape deadzone_shape;   // share of the deadzone per direction, .on false = round
    CenterOffset center;        // rest point moved back to 0,0, .on false when off
    EdgeReach edge;             // in use, .on false when off
    float edge_full = kEdgeFullDefault;   // share of the reach that gives full output
    float curve = 0.0f;         // response curve (ancora_deadzone.h), 0 = off
    BlockedStrip blocked;       // reads 0,0 (ancora_center.h), .on false when off
};

// output for raw (x, y): gate_closed -> 0,0; has_avg -> the average replaces the
// raw position; in the blocked strip -> 0,0; then the center offset (ancora_center.h); then the deadzone (in
// its shape) and edge stretch on the radial magnitude; then the curve
inline void stick_output(const StickSettings& s, bool gate_closed, bool has_avg, float avg_x, float avg_y,
                         float raw_x, float raw_y, float& out_x, float& out_y) {
    out_x = raw_x;
    out_y = raw_y;
    if (!s.correct) return;
    if (gate_closed) { out_x = out_y = 0.0f; return; }
    float x = has_avg ? avg_x : raw_x, y = has_avg ? avg_y : raw_y;
    if (blocked_has(s.blocked, s.center, x, y)) { out_x = out_y = 0.0f; return; }
    center_map(s.center, x, y, x, y);
    float dz = s.deadzone;
    if (!(dz > 0.0f && dz < 1.0f)) dz = 0.0f;
    if (dz > 0.0f) dz *= dz_shape_at(s.deadzone_shape, x, y);
    bool curve = s.curve > 0.0f;
    if (dz > 0.0f || s.edge.on || curve) {
        float m = std::sqrt(x * x + y * y);
        float o = edge_map(s.edge, x, y, m, dz, s.edge_full);
        if (o <= 0.0f) { out_x = out_y = 0.0f; return; }
        o = curve_apply(s.curve, o);
        x *= o / m;
        y *= o / m;
    }
    out_x = x;
    out_y = y;
}
