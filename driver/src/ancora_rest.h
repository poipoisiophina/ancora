// ancora_rest.h
// Rest point watch: where a stick settles while the thumb is off it, gathered
// during play, so the panel can say when a worn stick rests somewhere else than
// its saved center (<hand>_center, or 0,0 without one). It only reports; the
// panel offers the new point and nothing changes until the user applies it.
// Shared by the logic dll and test\ancora_test.cpp; no SteamVR, no Windows API.
//
// One let-go gives at most one sample: once the thumb is off, the first
// kRestSettleMs are skipped (the stick springs back), then kRestHoldMs of readings
// are averaged. A worn stick jitters at rest, so jitter is fine; only a run wider
// than kRestStill (the stick really moving, or pushed) starts the window again.
// The rest point is the mean of the last kRestSamples samples,
// reported once kRestMinSamples are in and all of them lie within kRestSpread
// of that mean, so one odd let-go never counts. A stick that rests a little
// differently each time still gets an approximate point (median, and how far 3 in
// 4 let-gos lie from it); within kRestApproxSpread that is offered too.

#pragma once
#include <algorithm>
#include <cmath>

const double kRestSettleMs = 400.0;     // skipped after the thumb comes off
const float  kRestStill = 0.30f;        // a run wider than this is the stick moving, not jitter
const double kRestHoldMs = 1200.0;      // then this long is averaged into one sample
const int    kRestSamples = 20;         // the rest point is the mean of this many let-gos
const int    kRestMinSamples = 12;      // fewer than this: not reported yet
const float  kRestSpread = 0.08f;       // every sample this close to the mean: settled
const float  kRestMoved = 0.05f;        // further than this from the saved center: moved
const float  kRestApproxSpread = 0.15f; // not settled, but 3 in 4 let-gos this close: usable as a center

struct RestWatch {
    // the current still run
    bool   in_run = false;
    bool   sampled = false;             // this let-go gave its sample already
    double off_since = -1;              // when the thumb came off, -1 = thumb on
    double run_start = 0;
    float  min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    double sum_x = 0, sum_y = 0;
    int    run_n = 0;
    // samples, newest at (head - 1)
    float  sx[kRestSamples] = {}, sy[kRestSamples] = {};
    int    head = 0, count = 0;

    void reset_run() { in_run = false; run_n = 0; sum_x = sum_y = 0; }

    // center point check switched off: nothing is fed until it is back on, so the
    // let-go in progress is dropped (its clock would run on without readings);
    // the samples so far stay, and counting goes on from them
    void pause() { reset_run(); sampled = false; off_since = -1; }

    void start_run(float x, float y, double now) {
        in_run = true;
        run_start = now;
        min_x = max_x = x; min_y = max_y = y;
        sum_x = x; sum_y = y; run_n = 1;
    }

    // one whole x/y pair. gate_closed: the thumb gate holds the stick (thumb off).
    // Returns true when this pair added a sample.
    bool feed(float x, float y, bool gate_closed, double now) {
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        if (!gate_closed) { reset_run(); sampled = false; off_since = -1; return false; }
        if (off_since < 0) off_since = now;
        if (now - off_since < kRestSettleMs) return false;
        if (sampled) return false;
        if (!in_run) { start_run(x, y, now); return false; }
        float nx0 = x < min_x ? x : min_x, nx1 = x > max_x ? x : max_x;
        float ny0 = y < min_y ? y : min_y, ny1 = y > max_y ? y : max_y;
        if (nx1 - nx0 > kRestStill || ny1 - ny0 > kRestStill) { start_run(x, y, now); return false; }
        min_x = nx0; max_x = nx1; min_y = ny0; max_y = ny1;
        sum_x += x; sum_y += y; ++run_n;
        if (now - run_start < kRestHoldMs) return false;
        sx[head] = (float)(sum_x / run_n);
        sy[head] = (float)(sum_y / run_n);
        head = (head + 1) % kRestSamples;
        if (count < kRestSamples) ++count;
        sampled = true;
        reset_run();
        return true;
    }

    // mean of the samples; false until there are kRestMinSamples settled ones
    bool rest(float& x, float& y) const {
        x = y = 0;
        if (count < kRestMinSamples) return false;
        double ax = 0, ay = 0;
        for (int k = 0; k < count; ++k) { ax += sx[k]; ay += sy[k]; }
        x = (float)(ax / count);
        y = (float)(ay / count);
        for (int k = 0; k < count; ++k) {
            float dx = sx[k] - x, dy = sy[k] - y;
            if (std::sqrt(dx * dx + dy * dy) > kRestSpread) return false;
        }
        return true;
    }

    // approximate rest point of a stick that rests a little differently each time:
    // the median of the samples per axis (one far let-go does not pull it), and
    // spread, the distance from it that 3 in 4 samples lie within. False until
    // there are kRestMinSamples samples.
    bool approx(float& x, float& y, float& spread) const {
        x = y = spread = 0;
        if (count < kRestMinSamples) return false;
        float ax[kRestSamples], ay[kRestSamples], d[kRestSamples];
        for (int k = 0; k < count; ++k) { ax[k] = sx[k]; ay[k] = sy[k]; }
        std::sort(ax, ax + count);
        std::sort(ay, ay + count);
        x = count % 2 ? ax[count / 2] : (ax[count / 2 - 1] + ax[count / 2]) / 2;
        y = count % 2 ? ay[count / 2] : (ay[count / 2 - 1] + ay[count / 2]) / 2;
        for (int k = 0; k < count; ++k) {
            float dx = sx[k] - x, dy = sy[k] - y;
            d[k] = std::sqrt(dx * dx + dy * dy);
        }
        std::sort(d, d + count);
        spread = d[(count * 3 + 3) / 4 - 1];
        return true;
    }

    // the rest point to offer: the settled mean, else the approximate one when its
    // spread is at most kRestApproxSpread (close enough to use as a center)
    bool usable(float& x, float& y) const {
        if (rest(x, y)) return true;
        float spread;
        return approx(x, y, spread) && spread <= kRestApproxSpread;
    }

    // the usable rest point lies more than kRestMoved from center (cx, cy)
    bool moved(float cx, float cy, float& x, float& y) const {
        if (!usable(x, y)) return false;
        float dx = x - cx, dy = y - cy;
        return std::sqrt(dx * dx + dy * dy) > kRestMoved;
    }
};
