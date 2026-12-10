// ancora_mouse.h
// The mouse stick, for a controller whose stick no longer works: a knob on the
// panel's Mouse stick page, dragged with the mouse, takes over that controller's
// stick while it is held. The panel writes the knob into a shared block; the logic
// dll reads it on a thread of its own (MouseHold below decides what it means) and
// sends it as the stick of every device of that hand, so the game gets it whichever
// window is in front. The controller has to be on: the knob moves its stick input.
// The block: shared memory, single writer (the panel), seqlock (seq is odd while
// writing), and a named event the panel sets after every write. Any process of the
// session can write it, so what is read is checked: the magic, finite values, a
// time stamp neither stale nor ahead of the clock, and the knob held at the rim.
// No Windows API here, so test\ancora_test.cpp runs all of it.

#pragma once
#include <cmath>
#include <cstdint>

#ifndef ANCORA_MOUSE_NAME              // the tests use names of their own
#define ANCORA_MOUSE_NAME  "Local\\ancora_mouse_v1"
#define ANCORA_MOUSE_EVENT "Local\\ancora_mouse_changed"
#endif
#define ANCORA_MOUSE_MAGIC 0x534D4341u   // "ACMS"
#define ANCORA_MOUSE_BYTES 4096          // section size; the struct must fit

struct AncoraMouse {
    uint32_t magic;
    volatile uint32_t seq;
    uint64_t tick_ms;           // GetTickCount64 of the last write
    int32_t  hand;              // the stick the knob holds: 0 left, 1 right, -1 none
    float    x, y;              // the knob, -1..1 each, y up, inside the unit circle
};

// The panel rewrites the block on every frame (33 ms) while the knob is held. A
// block older than kMouseStaleMs no longer holds anything, so a panel that closed,
// crashed or froze never leaves a stick pushed.
const uint64_t kMouseStaleMs = 250;
// both sides read the same system tick, so a block stamped further ahead than this
// was not written by the panel
const uint64_t kMouseAheadMs = 50;
// while a knob is held the logic checks the block this often, also without a write
const uint32_t kMouseCheckMs = 50;

// (x, y) held at the unit circle when past it, direction kept; hypot, so a huge
// value keeps its direction instead of overflowing to 0,0
inline void mouse_rim(float& x, float& y) {
    float m = std::hypot(x, y);
    if (m > 1.0f) { x /= m; y /= m; }
}

// the knob for a drag of (dx, dy) from where it was grabbed (screen y down) on a pad
// of the given radius, in the same units: the share of the radius, y up, held at the
// rim when dragged past it
inline void mouse_knob(float dx, float dy, float radius, float& x, float& y) {
    x = y = 0.0f;
    if (!(radius > 0.0f)) return;
    x = dx / radius;
    y = -dy / radius;
    mouse_rim(x, y);
}

// whether block m holds hand i at now: the panel's magic, this hand, finite values,
// and a time stamp neither older than kMouseStaleMs nor ahead by more than kMouseAheadMs
inline bool mouse_holds(const AncoraMouse& m, int i, uint64_t now) {
    if (m.magic != ANCORA_MOUSE_MAGIC || m.hand != i) return false;
    if (!std::isfinite(m.x) || !std::isfinite(m.y)) return false;
    int64_t age = (int64_t)(now - m.tick_ms);
    return age >= -(int64_t)kMouseAheadMs && age <= (int64_t)kMouseStaleMs;
}

// What the logic makes of the block, one step per wake (a write, or a check while
// held). Two states:
//   FREE  no stick held: the logic waits for the next write, without a timeout.
//   HELD  hand's stick follows (x, y): the logic also wakes every kMouseCheckMs, and
//         lets go once the block no longer holds it (released, stale, another hand)
//         or no consistent copy could be read for kMouseStaleMs (the panel stopped
//         in the middle of a write).
struct MouseHold {
    enum State { FREE, HELD };
    State state = FREE;
    int hand = -1;              // HELD: the stick held
    float x = 0, y = 0;         // HELD: the knob, inside the unit circle
    uint64_t read_at = 0;       // tick of the last consistent copy

    bool held() const { return state == HELD; }
    bool holds(int i) const { return state == HELD && hand == i; }

    // a wake at tick, read after the copy (so its age is never negative); read: m is
    // a consistent copy. True when what is held changed, and the sticks must follow
    bool step(bool read, const AncoraMouse& m, uint64_t tick) {
        if (read) read_at = tick;
        else if (state == FREE || (int64_t)(tick - read_at) <= (int64_t)kMouseStaleMs) return false;
        int h = -1;
        float kx = 0, ky = 0;
        if (read)
            for (int i = 0; i < 2; ++i)
                if (mouse_holds(m, i, tick)) { h = i; kx = m.x; ky = m.y; }
        mouse_rim(kx, ky);   // the panel's knob is inside already; another writer's may not be
        State next = h >= 0 ? HELD : FREE;
        bool changed = next != state || h != hand || kx != x || ky != y;
        state = next;
        hand = h;
        x = kx;
        y = ky;
        return changed;
    }
};
