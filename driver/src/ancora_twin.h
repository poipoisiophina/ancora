// ancora_twin.h
// Play with one controller (one_controller in ancora.ini): while one controller is away
// and a gamepad plays its buttons, its hand is the other controller's mirror image, left
// and right swapped at the body. This is the geometry only; ancora_logic.cpp decides
// when. No Windows or OpenVR here, so test\ancora_test.cpp runs all of it.

#pragma once
#include <cmath>

const unsigned kTwinAwayMs = 1500;   // without a good pose this long, a controller counts as away

// a position and a rotation (w, x, y, z); y is up, -z is ahead
struct TwinPose {
    double p[3] = {0, 0, 0};
    double q[4] = {1, 0, 0, 0};
};

// the plane to mirror at: upright, through the neck, along the way the body faces. The
// body is estimated: looking around must not move the mirrored hand
struct TwinHead {
    bool ok = false;
    double p[3] = {0, 0, 0};        // the neck
    double yaw = 0;                 // the body
    double look = 0;                // the headset
    bool held = false;              // the next two are set
    double last_look = 0, last_hand = 0;
    double age = 0;                 // seconds since twin_body_start
};

const double kTwinNeck[3] = {0, -0.10, 0.10};   // from the headset, meters
const double kTwinSettle = 20;      // seconds, the body drifts to where the head faces
const double kTwinTwist = 1.57;     // the head faces at most this far (90 degrees) from the body

inline void twin_mul(const double a[4], const double b[4], double o[4]) {
    double r[4] = {a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
                   a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
                   a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1],
                   a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]};
    for (int k = 0; k < 4; ++k) o[k] = r[k];
}

inline void twin_rotate(const double q[4], const double v[3], double o[3]) {
    double p[4] = {0, v[0], v[1], v[2]}, c[4] = {q[0], -q[1], -q[2], -q[3]}, t[4];
    twin_mul(q, p, t);
    twin_mul(t, c, t);
    for (int k = 0; k < 3; ++k) o[k] = t[k + 1];
}

// b given in a's space, in the space a is given in
inline TwinPose twin_chain(const TwinPose& a, const TwinPose& b) {
    TwinPose o;
    twin_rotate(a.q, b.p, o.p);
    for (int k = 0; k < 3; ++k) o.p[k] += a.p[k];
    twin_mul(a.q, b.q, o.q);
    return o;
}

// the same thing on the other controller, in the controller's own space
inline void twin_flip(const double v[3], bool spin, double o[3]) {
    o[0] = spin ? v[0] : -v[0];
    o[1] = spin ? -v[1] : v[1];
    o[2] = spin ? -v[2] : v[2];
}

inline TwinPose twin_flip(const TwinPose& a) {
    TwinPose o;
    twin_flip(a.p, false, o.p);
    o.q[0] = a.q[0];
    twin_flip(a.q + 1, true, o.q + 1);
    return o;
}

inline double twin_wrap(double a) { return std::remainder(a, 6.283185307179586); }

// the headset moved; looking straight up or down it keeps the way it faced before
inline void twin_head(TwinHead& h, const TwinPose& hmd) {
    const double ahead[3] = {0, 0, -1};
    double f[3], n[3];
    twin_rotate(hmd.q, ahead, f);
    twin_rotate(hmd.q, kTwinNeck, n);
    for (int k = 0; k < 3; ++k) h.p[k] = hmd.p[k] + n[k];
    if (std::hypot(f[0], f[2]) > 0.2) h.look = std::atan2(-f[0], -f[2]);
    if (!h.ok) h.yaw = h.look;
    h.ok = true;
}

// mirroring starts: the body faces where the head does
inline void twin_body_start(TwinHead& h) {
    h.yaw = h.look;
    h.held = false;
    h.age = 0;
}

// the held controller is at hand, dt seconds after the last call. The body turns by what
// the head and the hand turn together, and slowly settles where the head faces, fast in
// the first seconds (the mean so far)
inline void twin_body(TwinHead& h, const double hand[3], double dt) {
    const double x = hand[0] - h.p[0], z = hand[2] - h.p[2];
    const bool held = std::hypot(x, z) > 0.1;   // closer, its direction means nothing
    const double at = held ? std::atan2(-x, -z) : 0;
    if (held && h.held) {
        const double a = twin_wrap(h.look - h.last_look), b = twin_wrap(at - h.last_hand);
        if (a * b > 0) h.yaw += std::fabs(a) < std::fabs(b) ? a : b;
    }
    h.held = held;
    h.last_look = h.look;
    h.last_hand = at;
    h.age += dt;
    const double settle = h.age < 1 ? 1 : h.age < kTwinSettle ? h.age : kTwinSettle;
    double twist = twin_wrap(h.look - h.yaw) * std::exp(-dt / settle);
    twist = std::fmax(-kTwinTwist, std::fmin(kTwinTwist, twist));
    h.yaw = twin_wrap(h.look - twist);
}

// a direction in the room mirrored at the plane
inline void twin_mirror_vector(const TwinHead& h, const double v[3], double o[3]) {
    const double y[4] = {std::cos(h.yaw / 2), 0, std::sin(h.yaw / 2), 0}, back[4] = {y[0], 0, -y[2], 0};
    double t[3];
    twin_rotate(back, v, t);
    t[0] = -t[0];
    twin_rotate(y, t, o);
}

// the other hand's pose. The two controllers are mirror images of each other, so the
// rotation is mirrored in the controller's own space as well and stays a rotation
inline TwinPose twin_mirror(const TwinHead& h, const TwinPose& c) {
    TwinPose plane, back, in;
    plane.q[0] = std::cos(h.yaw / 2); plane.q[2] = std::sin(h.yaw / 2);
    back.q[0] = plane.q[0]; back.q[2] = -plane.q[2];
    for (int k = 0; k < 3; ++k) { plane.p[k] = h.p[k]; in.p[k] = c.p[k] - h.p[k]; in.q[k] = c.q[k]; }
    in.q[3] = c.q[3];
    return twin_chain(plane, twin_flip(twin_chain(back, in)));
}
