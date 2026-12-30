// ancora_state.h
// Live state the logic dll publishes for the ancora panel (read only for the
// panel). Shared memory, single writer, seqlock: seq is odd while writing.

#pragma once
#include <cstdint>

#ifndef ANCORA_STATE_NAME              // test\ancora_logic_test.cpp uses a name of its own
#define ANCORA_STATE_NAME    "Local\\ancora_state_v1"
#endif
#define ANCORA_STATE_MAGIC   0x41434F52u   // "ACOR"
#define ANCORA_STATE_VERSION 16
#define ANCORA_STATE_BYTES   4096          // section size; the struct must fit

struct AncoraHandState {
    // config as applied to this hand
    uint32_t enable;            // correct this stick
    uint32_t touch_gate;        // thumb off the cap -> 0,0
    float    deadzone;          // radial, 0 = off
    uint32_t average_ms;        // moving average window, 0 = off
    // live values
    float    raw_x, raw_y;      // what the controller reports
    float    out_x, out_y;      // what games receive
    uint32_t touch;             // thumb on the stick cap
    uint32_t tracked;           // bit0 x, bit1 y, bit2 touch, bit3 click component found
    uint32_t gated;             // 1 while output is forced to 0 by the gate or deadzone
    uint32_t updates;           // count of stick updates, for a rate display
    char     model[64];         // controller model number
    uint64_t last_update_ms;    // GetTickCount64 of the last stick or touch update, 0 = never
    // x and y arrive as two separate updates, so raw_x/raw_y can briefly hold a
    // new x with an old y; pair_x/pair_y only change once both axes are in
    uint32_t pair_seq;          // bumps on every new pair
    float    pair_x, pair_y;
    // the stick was held at its rim with touch reading off, so the gate stopped
    // trusting the thumb sensor until it reads touch again (ancora_output.h)
    uint32_t gate_suspect;
    // the stick's click as the controller reports it, useful to see while debugging a
    // click that a game does not receive (one-handed play keeps the left one from games)
    uint32_t click;             // pressed now; 0 once a held one's controller went silent
    uint32_t click_count;       // presses seen since ancora tracks this device
    uint64_t last_click_ms;     // GetTickCount64 of the last press, 0 = never
    // rest point watch (ancora_rest.h): where the stick settles with the thumb off,
    // from rest_count let-gos; rest_moved when that is usable (settled, or close
    // enough, ancora_rest.h) and further than
    // kRestMoved from the saved center, so the panel can offer it as the new center
    uint32_t rest_count;
    uint32_t rest_moved;
    float    rest_x, rest_y;      // the rest point: settled, else approximate (rest_count >= 12)
    uint32_t rest_settled;      // rest_count >= kRestMinSamples and they agree
    float    rest_spread;       // not settled: 3 in 4 let-gos lie this close to rest_x/rest_y
    // gamepad stick (ancora_pad.h): the stick of the picked pad this hand asks for
    // (PAD_OFF while none, the extra pages are hidden or ancora is off), whether that
    // pad is connected, and whether its stick is pushed, so games get it now
    uint32_t pad;
    uint32_t pad_found;
    uint32_t pad_active;
    // one-handed play (ancora_config.h mirror_right_on_left_click): set only on the
    // right hand, true while it is sending the left stick's own output instead of its own
    uint32_t mirror_active;
    // tilt stick (ancora_tilt.h): 0 while it is off, else 1 the stick comes back to its
    // center with the thumb off, 2 it is stuck
    uint32_t tilt_stick;
    // how far out counts as stuck, learned from this stick's let-gos or set (at least
    // stuck_floor of the saved center); 0 while stuck_watch is 0
    float    tilt_limit;
    // StuckWatch, for the tilt stick or edge learning: 0 while neither asks for it, else
    // 1 free, 2 stuck (edge learning paused)
    uint32_t stuck_watch;
    // where the controller's position comes from (TwinState, ancora_logic.cpp): 0 not known,
    // 1 the controller, 2 it is away, 3 it is away and mirrors the other one, 4 that one held still
    uint32_t position;
    // presses of the controller's own buttons, trigger, grip and stick click, before anything
    // ancora makes of them, and which one was last (PadControl): the panel's Rules page picks
    // a button by a press on it
    uint32_t press_count;
    uint32_t press_control;
};

struct AncoraState {
    uint32_t magic;
    uint32_t version;
    volatile uint32_t seq;
    uint32_t generation;        // bumps on every logic (re)load
    uint64_t tick_ms;           // GetTickCount64 of the last write
    uint32_t enable;            // master switch as applied
    AncoraHandState hand[2];    // 0 left, 1 right
};
