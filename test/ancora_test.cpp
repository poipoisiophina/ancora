// ancora_test.cpp
// Tests for the driver side code that the logic dll runs on every stick update:
// edge stretch, edge measuring, edge learning during play, whole x/y pairs, the
// learned edge bookkeeping, the moving average, the output order, the thumb gate
// and ancora.ini (also that the shipped file is the default one), the mouse stick's
// block and hold (ancora_mouse.h), the gamepad stick (ancora_pad.h) and the user's rules
// (ancora_rules.h). Plain console program, no
// SteamVR, no Windows API. build_driver.bat builds and runs it from the repo root
// before it deploys the logic dll, so a failing test stops the build.
//   ancora_test.exe        run every test, exit code 0 = all pass
//
// Numbers the README promises (full output at 96 % of the reach, the gate fallback
// after a quarter second, the 0.10 wear floor, 25 short pushes, ...) are written
// here as literals, not taken from the headers' constants, so a changed constant
// fails a test instead of moving the test along with it. Every scenario starts
// from fresh state, so one failure does not cascade into the next check.

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include "../driver/src/ancora_average.h"
#include "../driver/src/ancora_center.h"
#include "../driver/src/ancora_rest.h"
#include "../driver/src/ancora_edge.h"
#include "../driver/src/ancora_learn.h"
#include "../driver/src/ancora_output.h"
#include "../driver/src/ancora_config.h"
#include "../driver/src/ancora_twin.h"
#include "../driver/src/ancora_mouse.h"
#include "../driver/src/ancora_pad.h"
#include "../driver/src/ancora_rules.h"
#include "../driver/src/ancora_tilt.h"
#include <fstream>
#include <sstream>

namespace {

int g_fails = 0, g_count = 0;

// what: the claim; fmt (optional): printf format of the values, printed on a failure
void check(bool ok, const char* what, const char* fmt = nullptr, ...) {
    ++g_count;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (ok) return;
    ++g_fails;
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        std::printf("     ");
        std::vprintf(fmt, ap);
        std::printf("\n");
        va_end(ap);
    }
}

bool near(double got, double want, double tol) { return std::fabs(got - want) <= tol; }

// one value against the expected one, both printed on a failure
void check_near(double got, double want, double tol, const char* what) {
    check(near(got, want, tol), what, "got %.6f, want %.6f (tolerance %g)", got, want, tol);
}

std::string g_root;                     // repo root, from the exe's own path (main)

const float kPi = 3.14159265f;
float rad(float deg) { return deg * kPi / 180; }

// simulated worn stick: reaches 0.999, dipping to 0.65 at 135 deg (forward left)
float reach_at(float deg) {
    float d = std::fabs(deg - 135.0f);
    if (d > 180) d = 360 - d;
    return d >= 90 ? 0.999f : 0.65f + (0.999f - 0.65f) * d / 90.0f;
}

const int k135 = kEdgeSectors * 3 / 8;   // sector of 135 deg

EdgeReach flat(float r) {
    EdgeReach e;
    e.on = true;
    for (int k = 0; k < kEdgeSectors; ++k) e.r[k] = r;
    return e;
}

// a learner with its own furthest-reach record, as the logic dll keeps one per hand
struct Learn {
    EdgeLearner L;
    EdgeReach best;
    bool feed(EdgeReach& e, float x, float y, double t) {
        if (!best.on) best = e;
        return L.feed(e, best, x, y, t);
    }
};

void test_average() {
    static StickAverage av;
    for (int k = 0; k <= 1000; ++k) av.add(k <= 500 ? 0.0f : 1.0f, 0.5f, (double)k, 100.0);
    check(std::fabs(av.avg_x() - 1.0f) < 1e-4 && std::fabs(av.avg_y() - 0.5f) < 1e-4, "average settles on a steady value");
    av.reset();
    for (int k = 0; k <= 500; ++k) av.add(0.0f, 0.0f, (double)k, 100.0);
    for (int k = 501; k <= 550; ++k) av.add(1.0f, 0.0f, (double)k, 100.0);
    check_near(av.avg_x(), 0.5, 0.02, "average is half way, half a window after a step");
    av.reset();
    for (int k = 0; k <= 500; ++k) av.add(k > 450 ? 1.0f : 0.0f, 0, k * 1.0, 100.0);
    float fast = av.avg_x();
    av.reset();
    for (int k = 0; k <= 50; ++k) av.add(k > 45 ? 1.0f : 0.0f, 0, k * 10.0, 100.0);
    // 0.07: at 100 a second the 100 ms window holds 11 samples, so 5 of 11 (0.4545)
    // against about 0.515 from the 3 ms steps at 1000 a second
    check(near(fast, av.avg_x(), 0.07), "same result at 1000 and 100 updates per second",
          "1000 a second %.4f, 100 a second %.4f", fast, av.avg_x());
    av.reset();
    for (int k = 0; k <= 200; ++k) av.add(((k / 3) & 1) ? 0.6f : 0.4f, 0, k * 1.0, 100.0);
    check(std::fabs(av.avg_x() - 0.5f) < 0.03f, "average removes fast jitter");
    av.reset();
    check(av.count == 0 && av.avg_x() == 0.0f, "reset empties the average");

    // readings inside one 3 ms step share a sample: the newest of them counts
    av.reset();
    av.add(0.2f, 0, 0.0, 100.0);
    av.add(0.4f, 0, 1.0, 100.0);
    av.add(0.6f, 0, 2.0, 100.0);
    check(av.count == 1 && near(av.avg_x(), 0.6f, 1e-6), "average: three readings within 3 ms are one sample, the newest",
          "count %d, average %.4f", av.count, av.avg_x());
    av.add(0.0f, 0, 3.0, 100.0);
    check(av.count == 2 && near(av.avg_x(), 0.3f, 1e-6), "average: a reading 3 ms later is a new sample",
          "count %d, average %.4f", av.count, av.avg_x());

    // the longest window, 300 ms, at 1000 updates a second: still a true 300 ms average
    av.reset();
    for (int k = 0; k <= 1000; ++k) av.add(0.0f, 0, (double)k, 300.0);
    for (int k = 1001; k <= 1150; ++k) av.add(1.0f, 0, (double)k, 300.0);
    float half = av.avg_x();
    for (int k = 1151; k <= 1310; ++k) av.add(1.0f, 0, (double)k, 300.0);
    check(near(half, 0.5f, 0.02f) && near(av.avg_x(), 1.0f, 1e-4f),
          "average: a 300 ms window at 1000 updates a second is half way after 150 ms, settled after 300 ms",
          "after 150 ms %.4f (want 0.5), after 310 ms %.4f (want 1)", half, av.avg_x());
}

// one turn round the simulated rim at a share of full push, 4 deg a step
void turn(EdgeMeasure& em, float push, float skip_from = 999, float skip_to = -1) {
    for (int k = 0; k < 90; ++k) {
        float deg = k * 4.0f, m = push * reach_at(deg);
        if (deg > skip_from && deg < skip_to) continue;
        em.feed(m * std::cos(rad(deg)), m * std::sin(rad(deg)));
    }
}

void test_measure() {
    EdgeMeasure em;
    turn(em, 1.0f);
    check(!em.done(), "measure: one turn is never enough");
    turn(em, 1.0f);
    EdgeReach e = em.result();
    check(em.done() && e.on, "measure: done once every direction has settled");
    check(edge_shortest(e) == k135 && std::fabs(e.r[k135] - 0.65f) < 0.02f, "measure: shortest reach 0.65 found at 135 deg");
    em = EdgeMeasure{};
    turn(em, 0.6f);
    turn(em, 1.0f);
    check(!em.done(), "measure: a full turn after a sloppy one still needs another");
    turn(em, 1.0f);
    e = em.result();
    check(em.done() && std::fabs(e.r[0] - 0.999f) < 0.01f && std::fabs(e.r[k135] - 0.65f) < 0.02f,
          "measure: settles on the full reach, not the sloppy turn");
    em = EdgeMeasure{};
    for (int k = 0; k < 2000; ++k) {   // jitter across one bin border
        float deg = (k & 1) ? 2.7f : 3.0f;
        em.feed(std::cos(rad(deg)), std::sin(rad(deg)));
    }
    check(em.passes[0] <= 1 && em.passes[1] <= 1, "measure: jitter on a bin border is one pass");
    em = EdgeMeasure{};
    for (int t = 0; t < 3; ++t) turn(em, 1.0f, 115, 155);   // snaps past 115..155 deg
    EdgeReach g = em.result();
    check(!em.done() && em.can_finish() && g.on, "measure: a skipped stretch can be finished with these");
    check(g.r[k135] > 0.65f && g.r[k135] < 0.85f, "measure: the skipped stretch is filled from both sides");
    em = EdgeMeasure{};
    for (int t = 0; t < 3; ++t)
        for (int k = 0; k < 45; ++k) em.feed(std::cos(rad(k * 4.0f)), std::sin(rad(k * 4.0f)));
    check(!em.can_finish() && !em.result().on, "measure: half a circle can not be finished");
    // ... unless only that part is asked for: the stick never gets to the rest
    EdgeReach half = em.result(true);
    check(em.can_finish_part() && half.on && near(half.r[8], 1.0, 0.01) && half.r[48] == 1.0f,
          "measure: half a circle can be finished as a part");
    em = EdgeMeasure{};
    for (int t = 0; t < 3; ++t)        // reaches 0.5 from 0 to 176 deg, but skips 60..80
        for (int k = 0; k < 45; ++k)
            if (k < 15 || k > 20) em.feed(0.5f * std::cos(rad(k * 4.0f)), 0.5f * std::sin(rad(k * 4.0f)));
    half = em.result(true);
    check(near(half.r[8], 0.5, 0.01) && near(half.r[12], 0.5, 0.01) && half.r[40] == 1.0f && half.r[56] == 1.0f,
          "measure: a part has its small gaps filled in and is not stretched where the stick never was",
          "45 deg %.3f, 67.5 deg %.3f, 225 deg %.3f, 315 deg %.3f", half.r[8], half.r[12], half.r[40], half.r[56]);
    check(half.measured(8) && half.measured(12) && !half.measured(40) && !half.measured(56),
          "measure: the side the stick never got to is marked as not measured, a filled gap is not");
    EdgeReach again = edge_parse(edge_format(half).c_str());
    bool same_marks = again.on && edge_format(again) == edge_format(half);
    for (int k = 0; k < kEdgeSectors; ++k)
        same_marks = same_marks && again.measured(k) == half.measured(k) && near(again.r[k], half.r[k], 1e-3);
    check(same_marks, "text: directions not measured survive a write and read back");
    again.r[40] = 0.8f;   // learned in play
    check(again.measured(40) && edge_parse(edge_format(again).c_str()).measured(40), "text: one that learning found a reach for is measured");
    std::string zeros = "0";
    for (int k = 1; k < 64; ++k) zeros += ",0";
    check(!edge_parse(zeros.c_str()).on && !edge_parse("0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1").on,
          "text: nothing measured at all, or a 0 in an older 16 value line, is off");
    float ox = -0.5f;
    check(near(edge_map(half, ox, -0.5f, 0.5f, 0, 1.0f), 0.5, 1e-4), "measure: a push to the side left out comes through as it is");
    em = EdgeMeasure{};
    for (int t = 0; t < 3; ++t)
        for (int k = 0; k < 7; ++k) em.feed(std::cos(rad(k * 5.625f)), std::sin(rad(k * 5.625f)));
    check(!em.can_finish_part() && !em.result(true).on, "measure: 7 directions are too few for a part");
    em = EdgeMeasure{};
    for (int k = 0; k < 300; ++k) em.feed(0.9f * std::cos(k * 0.05f), 0.0f);   // left and right only
    check(!em.done() && !em.can_finish(), "measure: never finishes without reaching every direction");
}

void test_map_and_text() {
    EdgeMeasure em;
    turn(em, 1.0f);
    turn(em, 1.0f);
    EdgeReach e = em.result();
    float m = reach_at(135), x = m * std::cos(rad(135)), y = m * std::sin(rad(135));
    check(std::fabs(edge_map(e, x, y, m, 0) - 1.0f) < 0.02f, "map: full push toward the short side gives 1");
    check(std::fabs(edge_map(e, 0.5f, 0, 0.5f, 0) - 0.5f / (e.r[0] * (1 - kEdgeOuter))) < 0.01f &&
              edge_map(e, 0.97f, 0, 0.97f, 0) == 1.0f,
          "map: a full side only gets the outer margin, full a little before the edge");
    check(edge_map(e, x * 0.3f, y * 0.3f, m * 0.3f, 0.25f) == 0.0f, "map: inside the deadzone still 0");
    check(std::fabs(edge_map(e, x, y, m, 0.25f) - 1.0f) < 0.02f, "map: with a deadzone the rim still gives 1");
    EdgeReach none;
    check(std::fabs(edge_map(none, 0.6f, 0, 0.6f, 0.2f) - 0.5f) < 1e-4, "map: edge off, deadzone scaling as before");
    check(edge_map(none, 0.0f, 0, 0.0f, 0.0f) == 0.0f, "map: centre gives 0");

    EdgeReach back = edge_parse(edge_format(e).c_str());
    bool same = back.on;
    for (int k = 0; k < kEdgeSectors; ++k) same = same && std::fabs(back.r[k] - e.r[k]) < 1e-3f;
    check(same, "text: ini round trip");
    check(!edge_parse("").on && !edge_parse("0.9,0.9").on && !edge_parse("abc").on && !edge_parse("0.1,0.1").on,
          "text: short, garbage or too small values are off");
    EdgeReach old = edge_parse("1,1,1,1,1,1,0.6,1,1,1,1,1,1,1,1,1");
    check(old.on && std::fabs(old.r[k135] - 0.6f) < 1e-4f && std::fabs(old.r[k135 + 2] - 0.8f) < 1e-4f && old.r[0] == 1.0f,
          "text: an older 16 value line is read and spread over 64 directions");

    // between two directions the reach is a straight line: 0.6 at 0 deg, 1.0 at 5.625 deg
    EdgeReach two = flat(0.6f);
    two.r[1] = 1.0f;
    const float half_step = 360.0f / 64 / 2;
    check_near(edge_reach(two, std::cos(rad(half_step)), std::sin(rad(half_step))), 0.8, 1e-3,
               "map: half way between two directions the reach is half way between theirs");
    check_near(edge_reach(two, std::cos(rad(half_step / 2)), std::sin(rad(half_step / 2))), 0.7, 1e-3,
               "map: a quarter of the way, a quarter of the difference");

    // README: full output at 96 % of the reach (4 % outer margin), straight below it
    EdgeReach r8 = flat(0.8f);
    check(edge_map(r8, 0.768f, 0, 0.768f, 0) == 1.0f, "map: full output at 96 % of the reach",
          "got %.4f at 0.768 of reach 0.8", edge_map(r8, 0.768f, 0, 0.768f, 0));
    check_near(edge_map(r8, 0.76f, 0, 0.76f, 0), 0.76 / 0.768, 1e-4, "map: just below 96 % of the reach is just below full");
    check_near(edge_map(r8, 0.384f, 0, 0.384f, 0), 0.5, 1e-4, "map: half of 96 % of the reach gives half");

    // a deadzone at or past the reach: the span never shrinks below 0.05 (no division by
    // zero or a negative span, which would turn a push into no output)
    EdgeReach r5 = flat(0.5f);
    check_near(edge_map(r5, 0.62f, 0, 0.62f, 0.6f), 0.4, 1e-4, "map: deadzone past the reach still ramps up over 0.05");
    check(edge_map(r5, 0.66f, 0, 0.66f, 0.6f) == 1.0f && edge_map(r5, 0.6f, 0, 0.6f, 0.6f) == 0.0f,
          "map: deadzone past the reach, full 0.05 past the deadzone, 0 at it");
    check_near(edge_map(r5, 0.53f, 0, 0.53f, 0.5f), 0.6, 1e-4, "map: deadzone equal to the reach ramps up over 0.05");

    // a line longer than 64 values is off; it is read into a 64 value buffer on
    // vrserver's stack, so the parser must stop at 64 (a crash here is that bug)
    std::string line65, line200;
    for (int k = 0; k < 65; ++k) line65 += k ? ",0.9" : "0.9";
    for (int k = 0; k < 200; ++k) line200 += k ? ",0.9" : "0.9";
    check(!edge_parse(line65.c_str()).on && !edge_parse(line200.c_str()).on, "text: 65 or 200 values are off");
    std::string line64;
    for (int k = 0; k < 64; ++k) line64 += k ? ",0.9" : "0.9";
    check(edge_parse(line64.c_str()).on, "text: exactly 64 values are read");

    // values: 0.3 .. 1.5, above 1 read as 1; anything outside is off
    std::string hi = line64.substr(0, line64.size() - 3) + "1.5", over = line64.substr(0, line64.size() - 3) + "1.6",
                low = line64.substr(0, line64.size() - 3) + "0.29", nan = line64.substr(0, line64.size() - 3) + "nan";
    EdgeReach h = edge_parse(hi.c_str());
    check(h.on && h.r[63] == 1.0f, "text: a value of 1.5 is read as 1", "on %d, last %.3f", h.on, h.r[63]);
    check(!edge_parse(over.c_str()).on && !edge_parse(low.c_str()).on && !edge_parse(nan.c_str()).on,
          "text: a value above 1.5, below 0.3 or nan makes the line off");
}

void test_learn() {
    EdgeReach lr = flat(0.6f);
    float lx = 0.9f * std::cos(rad(135)), ly = 0.9f * std::sin(rad(135));
    check(edge_learn(lr, lx, ly) && std::fabs(edge_reach(lr, lx, ly) - 0.9f) < 1e-3f,
          "learn: a further reading raises the reach there to it");
    check(!edge_learn(lr, lx * 0.5f, ly * 0.5f) && std::fabs(edge_reach(lr, lx, ly) - 0.9f) < 1e-3f,
          "learn: a shorter reading never lowers it");
    check(std::fabs(lr.r[0] - 0.6f) < 1e-6f && std::fabs(lr.r[kEdgeSectors / 2] - 0.6f) < 1e-6f,
          "learn: other directions are left alone");
    check(!edge_learn(lr, lx * 1.003f, ly * 1.003f), "learn: tiny shortfalls are ignored");
    EdgeReach off;
    check(!edge_learn(off, 1.0f, 0.0f) && !off.on, "learn: no stretch, nothing learned");

    const float step = 360.0f / kEdgeSectors;
    EdgeReach w = flat(0.64f);
    for (float deg = 110; deg <= 160; deg += 0.25f) {   // strong pushes all round a worn spot at 135
        if (std::fabs(deg - 135) < 2 * step) continue;
        edge_learn(w, 0.99f * std::cos(rad(deg)), 0.99f * std::sin(rad(deg)));
    }
    check(std::fabs(w.r[k135] - 0.64f) < 1e-6f && std::fabs(edge_reach(w, std::cos(rad(135)), std::sin(rad(135))) - 0.64f) < 1e-3f,
          "learn: strong pushes beside a worn spot leave the worn spot alone");
    bool ok = true;
    for (int k = 0; k < kEdgeSectors; ++k) {   // every direction: a reading on its angle raises it to the reading
        EdgeReach t = flat(0.5f);
        float deg = k * step + 0.2f * step;
        ok = ok && edge_learn(t, 0.97f * std::cos(rad(deg)), 0.97f * std::sin(rad(deg))) && std::fabs(t.r[k] - 0.97f) < 1e-6f;
        for (int j = 0; j < kEdgeSectors; ++j) ok = ok && (j == k || t.r[j] == 0.5f);
    }
    check(ok, "learn: a reading near a direction's angle raises that direction only");
    EdgeReach mid = flat(0.5f);
    check(!edge_learn(mid, 0.97f * std::cos(rad(step / 2)), 0.97f * std::sin(rad(step / 2))) && mid.r[0] == 0.5f && mid.r[1] == 0.5f,
          "learn: a reading half way between two directions teaches nothing");

    // a push held at (x, y) for ms milliseconds, a reading every step ms, from t
    auto hold = [](Learn& L, EdgeReach& e, float x, float y, double& t, double ms, double step = 1.0) {
        bool changed = false;
        for (double end = t + ms; t < end; t += step) changed |= L.feed(e, x, y, t);
        return changed;
    };
    auto centre = [](Learn& L, EdgeReach& e, double& t) { L.feed(e, 0, 0, t); t += 50; };

    // glitches, each from a fresh learner and reach
    {
        EdgeReach s = flat(0.6f);
        Learn L;
        double t = 0;
        L.feed(s, 0.5f, 0.0f, t); t += 1;
        L.feed(s, 1.0f, 0.0f, t); t += 1;
        centre(L, s, t);
        check_near(s.r[0], 0.6, 1e-6, "learn: a single glitch at the rim teaches nothing");
    }
    {
        EdgeReach s = flat(0.6f);
        Learn L;
        double t = 0;
        hold(L, s, 0.95f, 0.0f, t, 10);
        centre(L, s, t);
        check_near(s.r[0], 0.6, 1e-6, "learn: a glitch of 10 readings (10 ms) teaches nothing");
    }
    {
        EdgeReach s = flat(0.6f);
        Learn L;
        double t = 0;
        hold(L, s, 0.5f, 0.0f, t, 30);
        hold(L, s, 0.95f, 0.0f, t, 8);
        hold(L, s, 0.5f, 0.0f, t, 30);
        centre(L, s, t);
        check_near(s.r[0], 0.6, 1e-6, "learn: a short spike inside a long push teaches nothing");
    }
    {
        EdgeReach s = flat(0.6f);
        Learn L;
        double t = 0;
        hold(L, s, 0.9f, 0.0f, t, 19);
        check_near(s.r[0], 0.6, 1e-6, "learn: a push held 19 ms raises nothing yet");
        hold(L, s, 0.9f, 0.0f, t, 2);
        check_near(s.r[0], 0.9, 1e-4, "learn: at 20 ms the push raises the reach to it");
    }
    {
        EdgeReach s = flat(0.6f);
        Learn L;
        double t = 0;
        L.feed(s, 0.0f, 0.95f, t); t += 1;
        L.feed(s, 0.0f, -0.95f, t); t += 1;
        centre(L, s, t);
        check(near(edge_reach(s, 0, 1), 0.6, 1e-4) && near(edge_reach(s, 0, -1), 0.6, 1e-4),
              "learn: two readings far apart teach nothing", "up %.4f, down %.4f, want 0.6",
              edge_reach(s, 0, 1), edge_reach(s, 0, -1));
    }
    double t = 0;

    // playing on the simulated worn stick, starting from a measurement that came out short:
    // rolling round the rim, a little slower each turn (about 330 to 140 deg a second)
    EdgeReach play = flat(0.55f);
    Learn P;
    t = 0;
    for (int r = 0; r < 5; ++r)
        for (int k = 0; k < 360; ++k) {
            float deg = k * 1.0f, m = reach_at(deg);
            for (int j = 0; j < 3 + r; ++j, t += 1) P.feed(play, m * std::cos(rad(deg)), m * std::sin(rad(deg)), t);
        }
    float worst = 0;
    for (int k = 0; k < 360; k += 3) {
        float deg = (float)k;
        worst = std::fmax(worst, std::fabs(edge_reach(play, std::cos(rad(deg)), std::sin(rad(deg))) - reach_at(deg)));
    }
    check(worst < 0.03f, "learn: play on a worn stick brings a short measurement to the real edge");
    check(edge_reach(play, std::cos(rad(135)), std::sin(rad(135))) < 0.68f, "learn: the worn spot stays short after play");

    // the stick wears: full pushes right now stop at 0.85, the stored reach says 0.98
    EdgeReach worn = flat(0.98f);
    Learn W;
    t = 0;
    bool lowered = false;
    for (int p = 0; p < 24; ++p) { lowered |= hold(W, worn, 0.85f, 0.0f, t, 200); centre(W, worn, t); }
    check(!lowered && worn.r[0] == 0.98f, "learn: 24 short full pushes lower nothing", "reach %.4f", worn.r[0]);
    lowered = hold(W, worn, 0.85f, 0.0f, t, 200);
    lowered |= W.feed(worn, 0, 0, t); t += 50;
    check(lowered && near(worn.r[0], 0.915, 1e-4) && worn.r[32] == 0.98f,
          "learn: the 25th short full push lowers that direction half way (0.98 -> 0.915), and only it",
          "lowered %d, reach %.4f, opposite %.4f", lowered, worn.r[0], worn.r[32]);
    for (int p = 0; p < 100; ++p) { hold(W, worn, 0.85f, 0.0f, t, 200); centre(W, worn, t); }
    check_near(worn.r[0], 0.88, 1e-4, "learn: repeated wear stops at the floor, 0.10 below the furthest reach seen");

    // lowering goes half way to the furthest short push, not to the last one
    {
        EdgeReach e = flat(0.98f);
        Learn F;
        double tf = 0;
        hold(F, e, 0.90f, 0.0f, tf, 200); centre(F, e, tf);
        for (int p = 1; p < 25; ++p) { hold(F, e, 0.86f, 0.0f, tf, 200); centre(F, e, tf); }
        check_near(e.r[0], 0.94, 1e-4, "learn: one push to 0.90 among pushes to 0.86 lowers to (0.98 + 0.90) / 2");
    }

    // a push that sags at its end counts where it ends, not where it peaked
    {
        EdgeReach e = flat(0.98f);
        Learn D;
        double td = 0;
        for (int p = 0; p < 25; ++p) {
            hold(D, e, 0.95f, 0.0f, td, 30);
            hold(D, e, 0.86f, 0.0f, td, 200);
            centre(D, e, td);
        }
        check_near(e.r[0], 0.92, 1e-4, "learn: a push that peaks at 0.95 and is held at 0.86 counts as 0.86");
    }

    // raising the reach raises the floor with it: after a push to 0.95 from a
    // measured 0.6, wear can lower it to 0.85 at most
    {
        EdgeReach e = flat(0.6f);
        Learn B;
        double tb = 0;
        hold(B, e, 0.95f, 0.0f, tb, 200); centre(B, e, tb);
        check(near(e.r[0], 0.95, 1e-4) && near(B.best.r[0], 0.95, 1e-4), "learn: raising the reach raises the furthest reach",
              "reach %.4f, furthest %.4f, want 0.95", e.r[0], B.best.r[0]);
        for (int p = 0; p < 200; ++p) { hold(B, e, 0.82f, 0.0f, tb, 200); centre(B, e, tb); }
        check_near(e.r[0], 0.85, 1e-4, "learn: after a raise, wear stops at 0.10 below the raised reach");
    }

    // lowering does not depend on the update rate either
    bool lower_rates = true;
    for (double hz : {1000.0, 250.0, 144.0, 120.0, 90.0, 72.0, 60.0}) {
        EdgeReach e = flat(0.98f);
        Learn R;
        double tr = 0;
        for (int p = 0; p < 25; ++p) { hold(R, e, 0.85f, 0.0f, tr, 200, 1000.0 / hz); centre(R, e, tr); }
        if (!near(e.r[0], 0.915, 1e-4)) {
            lower_rates = false;
            std::printf("     at %.0f updates a second: reach %.4f, want 0.915\n", hz, e.r[0]);
        }
    }
    check(lower_rates, "learn: 25 short pushes lower the reach at 1000 down to 60 updates a second");

    EdgeReach keep = flat(0.98f);
    Learn K;
    t = 0;
    for (int p = 0; p < 75; ++p) {
        hold(K, keep, p % 10 == 9 ? 0.975f : 0.85f, 0.0f, t, 200);   // every tenth push reaches the edge
        centre(K, keep, t);
    }
    check(std::fabs(keep.r[0] - 0.98f) < 1e-6f, "learn: a push that still reaches the edge keeps the reach");
    EdgeReach soft = flat(0.98f);
    Learn S;
    t = 0;
    for (int p = 0; p < 75; ++p) { hold(S, soft, 0.6f, 0.0f, t, 200); centre(S, soft, t); }
    check(std::fabs(soft.r[0] - 0.98f) < 1e-6f, "learn: gentle half pushes never lower the reach");

    // a stick reporting slowly: learning must not depend on the update rate
    bool all_rates = true;
    for (double hz : {1000.0, 250.0, 144.0, 120.0, 90.0, 72.0, 60.0}) {
        EdgeReach slow = flat(0.6f);
        Learn R;
        double ts = 0;
        hold(R, slow, 0.95f, 0.0f, ts, 2000, 1000.0 / hz);
        all_rates = all_rates && std::fabs(slow.r[0] - 0.95f) < 1e-3f;
    }
    check(all_rates, "learn: a held push raises the reach at 1000 down to 60 updates a second");
    EdgeReach slow_glitch = flat(0.6f);
    Learn G;
    t = 0;
    hold(G, slow_glitch, 0.5f, 0.0f, t, 200, 1000.0 / 72);
    hold(G, slow_glitch, 0.95f, 0.0f, t, 1000.0 / 72 * 2, 1000.0 / 72);
    hold(G, slow_glitch, 0.5f, 0.0f, t, 200, 1000.0 / 72);
    check(slow_glitch.r[0] <= 0.6f + 1e-4f, "learn: at 72 updates a second, a two reading spike still teaches nothing");

    // a player who always holds 90 % of the current reach: the stretch makes that
    // stronger, the player pushes less, and so on; the floor stops the ratchet
    EdgeReach part = flat(0.98f);
    Learn Q;
    t = 0;
    for (int p = 0; p < 400; ++p) { hold(Q, part, 0.9f * part.r[0], 0.0f, t, 200); centre(Q, part, t); }
    check_near(part.r[0], 0.88, 1e-4, "learn: 400 part pushes that follow the reach down lower it to the floor and stop there");

    // the push starts at 0 deg and is held at 11.25 deg (direction 2): the held
    // direction is lowered, not the one the push started in
    EdgeReach moved = flat(0.98f);
    Learn M;
    t = 0;
    const float held_deg = 2 * 360.0f / kEdgeSectors;
    for (int p = 0; p < 25; ++p) {
        hold(M, moved, 0.85f, 0.0f, t, 5);
        hold(M, moved, 0.85f * std::cos(rad(held_deg)), 0.85f * std::sin(rad(held_deg)), t, 200);
        centre(M, moved, t);
    }
    check(moved.r[0] == 0.98f && moved.r[2] < 0.98f, "learn: wear counts for the direction the push was held in");
}

void test_pairs() {
    StickPair p;
    check(p.update(true, 0.5f) == 0 && p.seq == 0, "pairs: x alone is not a pair yet");
    check(p.update(false, 0.25f) == 1 && p.x == 0.5f && p.y == 0.25f, "pairs: x then y makes one whole pair");
    p.update(true, 0.7f);
    check(p.x == 0.5f && p.y == 0.25f, "pairs: a new x alone does not change the published pair");
    check(p.update(true, 0.8f) == 1 && p.x == 0.7f && p.y == 0.25f, "pairs: x twice in a row, y unchanged, the first x pairs");
    p = StickPair{};
    p.update(false, -0.3f);
    check(p.update(true, 0.1f) == 1 && p.x == 0.1f && p.y == -0.3f, "pairs: y then x works the same");
    uint32_t before = p.seq;
    p.update(true, 0.2f);
    p.update(false, 0.4f);
    check(p.seq == before + 1 && p.x == 0.2f && p.y == 0.4f, "pairs: every whole pair bumps the count once");
    // a stick going round: no published pair ever mixes a new x with an old y
    p = StickPair{};
    bool whole = true;
    for (int k = 0; k < 720; ++k) {
        float x = std::cos(rad(k * 3.0f)), y = std::sin(rad(k * 3.0f));
        p.update(true, x);
        if (p.update(false, y)) whole = whole && p.x == x && p.y == y;
    }
    check(whole, "pairs: a stick going round only ever publishes whole pairs");
}

void test_learn_state() {
    EdgeLearnState st;
    EdgeReach e = flat(0.6f);
    st.text = edge_format(e);
    bool learned = false;
    double t = 1000;
    for (; t < 1040; t += 1) learned |= st.on_pair(e, 0.9f, 0.0f, t);
    check(learned && st.dirty && std::fabs(edge_reach(e, 1, 0) - 0.9f) < 1e-3f, "state: learning marks the edge to save");
    double last = st.last_ms;
    check(!st.save_due(last + kEdgeSaveMs - 1) && st.save_due(last + kEdgeSaveMs), "state: saved only after a quiet time");

    // another key in the file changed before the save: learned reach is kept
    EdgeReach loaded = edge_parse(st.text.c_str());
    st.reload(loaded, e, st.text, EdgeReach{});
    check(st.dirty && std::fabs(edge_reach(loaded, 1, 0) - 0.9f) < 1e-3f, "state: a reload for another key keeps unsaved learning");

    // a new measurement in the file: it wins
    EdgeReach fresh = flat(0.8f);
    std::string ft = edge_format(fresh);
    EdgeReach got = edge_parse(ft.c_str());
    st.reload(got, e, ft, EdgeReach{});
    check(!st.dirty && std::fabs(edge_reach(got, 1, 0) - 0.8f) < 1e-3f, "state: a new measurement replaces unsaved learning");

    // removed in the panel: stays off
    for (t = 2000; t < 2040; t += 1) st.on_pair(got, 0.95f, 0.0f, t);
    EdgeReach removed;
    st.reload(removed, got, "", EdgeReach{});
    check(!st.dirty && !removed.on, "state: removing the stretch is not undone by unsaved learning");

    // saved by the dll itself: the file now holds the learned values
    EdgeReach mine = flat(0.7f);
    st = EdgeLearnState{};
    st.text = edge_format(flat(0.6f));
    std::string saved = edge_format(mine);
    EdgeReach reread = edge_parse(saved.c_str());
    st.reload(reread, mine, saved, EdgeReach{});
    check(!st.dirty && std::fabs(edge_reach(reread, 1, 0) - 0.7f) < 1e-3f, "state: reading back its own save keeps the values");

    EdgeLearnState sb;
    EdgeReach le = flat(0.7f);
    sb.reload(le, le, edge_format(le), flat(0.9f));
    check(sb.best.on && std::fabs(sb.best.r[0] - 0.9f) < 1e-6f, "state: the furthest reach comes from the file");
    EdgeLearnState so;
    EdgeReach lo = flat(0.7f);
    so.reload(lo, lo, edge_format(lo), EdgeReach{});
    check(so.best.on && std::fabs(so.best.r[0] - 0.7f) < 1e-6f, "state: without one in the file, the edge is the furthest reach");

    // a furthest reach in the file below the edge in use is out of date: raised to the edge
    EdgeLearnState sr;
    EdgeReach hi = flat(0.9f);
    EdgeReach base = flat(0.7f);
    base.r[5] = 0.95f;
    sr.reload(hi, hi, edge_format(hi), base);
    check(near(sr.best.r[0], 0.9, 1e-6) && near(sr.best.r[5], 0.95, 1e-6),
          "state: a stale furthest reach below the edge is raised to it, a further one kept",
          "direction 0 %.4f (want 0.9), direction 5 %.4f (want 0.95)", sr.best.r[0], sr.best.r[5]);

    // the stretch removed in the panel: the furthest reach goes with it
    EdgeLearnState sx;
    EdgeReach on = flat(0.8f);
    sx.reload(on, on, edge_format(on), flat(0.9f));
    EdgeReach gone;
    sx.reload(gone, on, "", flat(0.9f));
    check(sx.best.on == false && !gone.on, "state: removing the stretch drops the furthest reach too");
}

void test_config() {
    using namespace ancfg;
    Config c = parse("");
    check(!c.enable && c.hand[0].enable && c.hand[1].enable && c.hand[0].touch_gate && c.hand[1].touch_gate &&
              c.hand[0].deadzone == 0 && !c.hand[0].edge.on && c.hand[0].edge_on && c.language == "auto",
          "config: missing file is off, with both sticks set to be corrected");

    // the shipped file, found from the exe (driver\obj\ancora_test.exe) or the working directory
    std::string ini_path = g_root + "driver/ancora/ancora.ini";
    std::ifstream f(ini_path, std::ios::binary);
    if (!f) { ini_path = "driver/ancora/ancora.ini"; f.open(ini_path, std::ios::binary); }
    std::stringstream ss;
    ss << f.rdbuf();
    bool read_ok = f.good();
    check(read_ok, "config: the shipped ancora.ini can be read", "could not open %s", ini_path.c_str());
    std::string shipped = ss.str(), made = format(Config{});
    auto strip = [](std::string s) { std::string o; for (char ch : s) if (ch != '\r') o += ch; return o; };
    if (read_ok) {
        std::string a = strip(shipped), b = strip(made);
        size_t i = 0;
        while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
        check(a == b, "config: the shipped ancora.ini is exactly the default file",
              "%s differs from format(Config{}) at byte %zu", ini_path.c_str(), i);
    }
    Config d = parse(shipped);
    check(d.enable && d.hand[0].enable && d.hand[1].enable, "config: the shipped file corrects both sticks");

    std::string text = "; my note\r\n[other]\r\nleft=0\r\n[Ancora]\r\n  LEFT_deadzone = 0.3 \r\nkeep=me\r\n[tail]\r\nx=1\r\n";
    c = parse(text);
    check(c.hand[0].enable && std::fabs(c.hand[0].deadzone - 0.3f) < 1e-6f,
          "config: keys only from [ancora], any case, trimmed");
    std::string t2 = set(text, "left_deadzone", "0.45");
    check(t2 == "; my note\r\n[other]\r\nleft=0\r\n[Ancora]\r\nleft_deadzone=0.45\r\nkeep=me\r\n[tail]\r\nx=1\r\n",
          "config: changing a key keeps every other line");
    std::string t3 = set(t2, "right", "0");
    check(t3 == "; my note\r\n[other]\r\nleft=0\r\n[Ancora]\r\nleft_deadzone=0.45\r\nkeep=me\r\nright=0\r\n[tail]\r\nx=1\r\n" &&
              !parse(t3).hand[1].enable,
          "config: a new key goes at the end of the section");
    check(set("", "enable", "1") == "[ancora]\r\nenable=1\r\n" && set("a=1\n", "enable", "1") == "a=1\n[ancora]\nenable=1\n",
          "config: a missing section is added, line endings kept");
    c = parse("[ancora]\nright_deadzone=7\nleft_deadzone=abc\nleft_average_ms=5000\nright_average_ms=-5\nleft_edge=0.9,0.9\n");
    check(c.hand[1].deadzone == 0.95f && c.hand[0].deadzone == 0 && c.hand[0].average_ms == 300 &&
              c.hand[1].average_ms == 0 && c.hand[0].edge_bad && !c.hand[0].edge.on,
          "config: out of range and garbage values are clamped (deadzone 0.95, average 300 ms) or off",
          "deadzones %.3f %.3f, averages %d %d, edge_bad %d", c.hand[0].deadzone, c.hand[1].deadzone,
          c.hand[0].average_ms, c.hand[1].average_ms, c.hand[0].edge_bad);

    // the same key in another section is never read or changed
    std::string two = "[other]\nleft_deadzone=0.9\n[ancora]\nleft_deadzone=0.3\n";
    check(near(parse(two).hand[0].deadzone, 0.3, 1e-6), "config: a key in another section is not read");
    check(set(two, "left_deadzone", "0.4") == "[other]\nleft_deadzone=0.9\n[ancora]\nleft_deadzone=0.4\n",
          "config: set() changes the key in [ancora], not the one in another section",
          "got: %s", set(two, "left_deadzone", "0.4").c_str());
    std::string only_other = "[other]\nright=0\n[ancora]\nenable=1\n";
    check(set(only_other, "right", "1") == "[other]\nright=0\n[ancora]\nenable=1\nright=1\n",
          "config: set() of a key found only in another section adds it to [ancora]");

    // a UTF-8 BOM (Notepad) is skipped
    std::string bom = "\xEF\xBB\xBF[ancora]\nenable=1\nleft_deadzone=0.25\n";
    Config cb = parse(bom);
    check(cb.enable && near(cb.hand[0].deadzone, 0.25, 1e-6), "config: a file starting with a UTF-8 BOM is read",
          "enable %d, left deadzone %.3f", cb.enable, cb.hand[0].deadzone);
    check(set(bom, "enable", "0") == "\xEF\xBB\xBF[ancora]\nenable=0\nleft_deadzone=0.25\n", "config: set() keeps the BOM");

    // '#' and ';' lines are comments: a new key goes after the last key, not after a comment
    std::string commented = "[ancora]\nenable=1\n# was right=1\n; was left=1\n[tail]\nx=1\n";
    check(set(commented, "right", "0") == "[ancora]\nenable=1\nright=0\n# was right=1\n; was left=1\n[tail]\nx=1\n",
          "config: '#' and ';' lines are comments, a new key goes after the section's last key",
          "got: %s", set(commented, "right", "0").c_str());
    check(!parse("[ancora]\n#enable=1\n").enable && !parse("[ancora]\n;enable=1\n").enable,
          "config: a commented out key is not read");

    // a key twice: the first one counts and is the one set() changes
    std::string dup = "[ancora]\nleft_deadzone=0.2\nleft_deadzone=0.6\n";
    check(near(parse(dup).hand[0].deadzone, 0.2, 1e-6), "config: of a key given twice the first counts",
          "got %.3f", parse(dup).hand[0].deadzone);
    check(set(dup, "left_deadzone", "0.3") == "[ancora]\nleft_deadzone=0.3\nleft_deadzone=0.6\n",
          "config: set() of a key given twice changes the first");
    Config e;
    e.hand[0].edge = flat(0.8f);
    e.hand[0].edge_on = false;
    Config back = parse(format(e));
    check(back.hand[0].edge.on && !effective_edge(back.hand[0]).on && std::fabs(back.hand[0].edge.r[5] - 0.8f) < 1e-3f,
          "config: an edge switched off keeps its values but is not used");
    e.hand[1].edge = flat(0.7f);
    e.hand[1].edge_base = flat(0.9f);
    back = parse(format(e));
    check(back.hand[1].edge_base.on && std::fabs(back.hand[1].edge_base.r[3] - 0.9f) < 1e-3f && !back.hand[0].edge_base.on,
          "config: the furthest reach per direction is kept per hand");
}

void test_output() {
    StickSettings st;
    st.correct = true;
    float x, y;
    stick_output(st, true, false, 0, 0, 0.3f, 0.2f, x, y);
    check(x == 0 && y == 0, "output: a closed gate gives 0,0");
    st.deadzone = 0.5f;
    stick_output(st, false, false, 0, 0, 0.3f, 0.0f, x, y);
    check(x == 0 && y == 0, "output: inside the deadzone gives 0,0");
    stick_output(st, false, false, 0, 0, 0.0f, 0.75f, x, y);
    check(x == 0 && std::fabs(y - 0.5f) < 1e-5f, "output: the deadzone rescales the rest to full");
    stick_output(st, false, true, 0.2f, 0.0f, 0.9f, 0.0f, x, y);
    check(x == 0 && y == 0, "output: the average comes before the deadzone");
    // radial: (0.4, 0.4) is 0.566 out, past a 0.5 deadzone, though each axis is inside it
    stick_output(st, false, false, 0, 0, 0.4f, 0.4f, x, y);
    float out_m = std::sqrt(x * x + y * y), want_m = (std::sqrt(0.32f) - 0.5f) / 0.5f;
    check(near(out_m, want_m, 1e-4) && near(x, y, 1e-6), "output: the deadzone is radial (0.4,0.4 is past 0.5, same direction)",
          "out (%.4f, %.4f), magnitude %.4f, want %.4f", x, y, out_m, want_m);
    stick_output(st, false, true, 0.3f, 0.4f, 0.0f, 0.0f, x, y);
    check(x == 0 && y == 0, "output: (0.3,0.4) is exactly at a 0.5 deadzone, 0");
    st.correct = false;
    stick_output(st, true, true, 0, 0, 0.3f, 0.2f, x, y);
    check(x == 0.3f && y == 0.2f, "output: correction off passes the raw stick, gate and all");

    // a deadzone outside 0 < dz < 1 (or nan) is off, the stick passes unchanged
    st.correct = true;
    bool dz_ok = true;
    for (float bad : {1.0f, 1.5f, -0.2f, std::numeric_limits<float>::quiet_NaN()}) {
        st.deadzone = bad;
        stick_output(st, false, false, 0, 0, 0.6f, 0.0f, x, y);
        if (x != 0.6f || y != 0.0f) {
            dz_ok = false;
            std::printf("     deadzone %g: out (%.4f, %.4f), want (0.6, 0)\n", bad, x, y);
        }
    }
    check(dz_ok, "output: a deadzone of 1, 1.5, -0.2 or nan is off");

    // the radial deadzone makes one axis's output depend on the other: only y
    // changes, yet x's output changes, so the logic dll has to send x again. This
    // checks only that dependence; the re-send itself is in ancora_logic.cpp.
    st.deadzone = 0.2f;
    float x1, y1, x2, y2;
    stick_output(st, false, false, 0, 0, 0.5f, 0.0f, x1, y1);
    stick_output(st, false, false, 0, 0, 0.5f, 0.5f, x2, y2);
    check(x1 != x2, "output: with a deadzone, x's output depends on y", "x output %.4f then %.4f", x1, x2);
}

// a deadzone shape: share 1 forward (90 deg, direction 4), `rest` everywhere else
DeadzoneShape forward_shape(float rest) {
    DeadzoneShape s;
    s.on = true;
    for (int k = 0; k < kDzSectors; ++k) s.r[k] = rest;
    s.r[4] = 1.0f;
    return s;
}

void test_shape() {
    DeadzoneShape off;
    check(dz_shape_at(off, 0.3f, 0.1f) == 1.0f, "shape: off is round, share 1 everywhere");
    DeadzoneShape s = forward_shape(0.2f);
    check(near(dz_shape_at(s, 0.0f, 0.5f), 1.0, 1e-5) && near(dz_shape_at(s, 0.0f, -0.5f), 0.2, 1e-5),
          "shape: share read per direction (forward 1, back 0.2)");
    float half = dz_shape_at(s, std::cos(rad(78.75f)), std::sin(rad(78.75f)));   // halfway between 67.5 and 90
    check(near(half, 0.6, 1e-4), "shape: linear between two directions", "got %.4f", half);

    // forward drift of 0.3 with a 0.35 deadzone in that shape: forward 0.3 is held,
    // a small push back of 0.1 moves (round, it would be held)
    StickSettings st;
    st.correct = true;
    st.deadzone = 0.35f;
    st.deadzone_shape = s;
    float x, y;
    stick_output(st, false, false, 0, 0, 0.0f, 0.3f, x, y);
    check(x == 0 && y == 0, "shape: drift toward the wide side is held");
    stick_output(st, false, false, 0, 0, 0.0f, -0.1f, x, y);
    check(y < 0, "shape: a small push toward the narrow side moves", "got (%.4f, %.4f)", x, y);
    float want = (0.1f - 0.07f) / (1.0f - 0.07f);
    check(near(y, -want, 1e-4), "shape: the narrow side scales from its own deadzone to full", "got %.4f, want %.4f", y, -want);
    stick_output(st, false, false, 0, 0, 0.0f, -1.0f, x, y);
    check(near(y, -1.0, 1e-5), "shape: a full push still reads full");

    // measuring: forward rest points widen the forward directions only
    float xs[3] = {0.0f, 0.02f, -0.02f}, ys[3] = {0.30f, 0.25f, 0.28f}, radius[kDzSectors];
    dz_from_points(xs, ys, 3, radius);
    check(near(radius[4], 0.33, 1e-4) && near(radius[12], kDzFloor, 1e-6),
          "shape: measured forward is the furthest rest plus 0.03, back is the floor",
          "forward %.4f, back %.4f", radius[4], radius[12]);
    DeadzoneShape m = dz_shape_from(radius, 0.35f);
    check(m.on && near(m.r[4], 0.33 / 0.35, 1e-4) && m.r[12] < 0.2f, "shape: shares of the rounded deadzone");
    float ring[kDzSectors];
    for (int k = 0; k < kDzSectors; ++k) ring[k] = 0.3f;
    check(!dz_shape_from(ring, 0.35f).on, "shape: about the same in every direction stays round");

    DeadzoneShape p = dz_shape_parse(dz_shape_format(m).c_str());
    bool same = p.on;
    for (int k = 0; k < kDzSectors && same; ++k) same = near(p.r[k], m.r[k], 0.006);
    check(same, "shape: survives a write and read back");
    check(!dz_shape_parse("").on && !dz_shape_parse("0.5,0.5").on && !dz_shape_parse("a").on,
          "shape: empty, short or malformed is round");
    ancfg::Config e;
    e.hand[1].deadzone_shape = m;
    ancfg::Config back = ancfg::parse(ancfg::format(e));
    check(back.hand[1].deadzone_shape.on && !back.hand[0].deadzone_shape.on, "shape: read per hand from ancora.ini");
}

void test_curve() {
    check(curve_apply(0.0f, 0.4f) == 0.4f, "curve: 0 is off");
    check(near(curve_apply(0.5f, 0.0f), 0.0, 1e-7) && near(curve_apply(0.5f, 1.0f), 1.0, 1e-6),
          "curve: 0 and full stay where they are");
    check(near(curve_apply(0.5f, 0.5f), 0.3125, 1e-6), "curve: 0.5 at half push gives 0.3125",
          "got %.6f", curve_apply(0.5f, 0.5f));
    bool rising = true;
    for (float c : {0.25f, 1.0f}) {
        float last = -1;
        for (int k = 0; k <= 100; ++k) {
            float o = curve_apply(c, k / 100.0f);
            if (o < last) rising = false;
            last = o;
        }
    }
    check(rising, "curve: never goes back as the push grows");

    StickSettings st;
    st.correct = true;
    st.curve = 0.5f;
    float x, y;
    stick_output(st, false, false, 0, 0, 0.3f, 0.4f, x, y);   // magnitude 0.5, same direction
    check(near(std::sqrt(x * x + y * y), 0.3125, 1e-5) && near(x / y, 0.75, 1e-5),
          "curve: works without a deadzone and keeps the direction", "got (%.4f, %.4f)", x, y);
    st.deadzone = 0.2f;
    stick_output(st, false, false, 0, 0, 0.0f, 0.6f, x, y);   // (0.6 - 0.2) / 0.8 = 0.5 after the deadzone
    check(near(y, 0.3125, 1e-5), "curve: comes after the deadzone", "got %.4f", y);
    ancfg::Config c = ancfg::parse("[ancora]\nleft_curve=0.4\nright_curve=7\n");
    check(near(c.hand[0].curve, 0.4, 1e-6) && c.hand[1].curve == 1.0f, "curve: read per hand, clamped to 1");
}

void test_center() {
    float x, y;
    CenterOffset off;
    center_map(off, 0.3f, -0.2f, x, y);
    check(x == 0.3f && y == -0.2f, "center: off passes the stick unchanged");

    CenterOffset c = center_clamped(0.1f, 0.05f);
    center_map(c, 0.1f, 0.05f, x, y);
    check(x == 0 && y == 0, "center: the rest point reads 0,0", "got (%.4f, %.4f)", x, y);
    // every point on the rim stays on the rim, in its own direction, also toward the offset
    bool rim_ok = true;
    for (int deg = 0; deg < 360; deg += 15) {
        float rx = std::cos(rad((float)deg)), ry = std::sin(rad((float)deg));
        center_map(c, rx, ry, x, y);
        float m = std::sqrt(x * x + y * y);
        if (!near(m, 1.0, 1e-4)) {
            rim_ok = false;
            std::printf("     rim at %d deg: out (%.4f, %.4f), magnitude %.4f\n", deg, x, y, m);
        }
    }
    check(rim_ok, "center: a full push reads full in every direction");
    // the direction is the one from the rest point, not from 0,0
    center_map(c, 0.55f, 0.05f, x, y);
    check(x > 0 && near(y, 0.0, 1e-5), "center: a push straight right from the rest point reads straight right",
          "got (%.4f, %.4f)", x, y);
    CenterOffset h = center_clamped(0.0f, 0.2f);
    center_map(h, 0.0f, 0.6f, x, y);   // 0.4 of the 0.8 from rest to the top rim
    check(near(x, 0.0, 1e-6) && near(y, 0.5, 1e-5), "center: halfway from rest to the rim reads 0.5",
          "got (%.4f, %.4f)", x, y);
    center_map(h, 0.0f, -0.4f, x, y);  // 0.6 of the 1.2 from rest to the bottom rim
    check(near(x, 0.0, 1e-6) && near(y, -0.5, 1e-5), "center: halfway toward the far rim reads 0.5 too",
          "got (%.4f, %.4f)", x, y);
    center_map(h, 0.0f, 1.2f, x, y);
    check(near(y, 1.0, 1e-6), "center: a reading past the rim is capped at 1", "got %.4f", y);

    CenterOffset far = center_clamped(0.9f, 0.0f);
    check(far.on && near(far.x, 0.85, 1e-6), "center: a rest point past 0.85 is clamped to 0.85", "x %.4f", far.x);
    check(!center_clamped(std::numeric_limits<float>::quiet_NaN(), 0).on, "center: nan is off");

    CenterOffset p = center_parse(" 0.031 , -0.012 ");
    check(p.on && near(p.x, 0.031, 1e-6) && near(p.y, -0.012, 1e-6), "center: x,y is read, spaces allowed");
    check(!center_parse("").on && !center_parse("0.1").on && !center_parse("0.1,").on && !center_parse("a,b").on &&
              !center_parse("0.1,0.2,0.3").on,
          "center: empty or malformed text is off");
    check(center_format(p) == "0.031,-0.012" && center_format(CenterOffset{}).empty(), "center: written as x,y, off as empty");

    ancfg::Config cfg = ancfg::parse("[ancora]\nright_center=0.05,0.1\n");
    check(cfg.hand[1].center.on && !cfg.hand[0].center.on && near(cfg.hand[1].center.y, 0.1, 1e-6),
          "center: read per hand from ancora.ini");
    ancfg::Config e;
    e.hand[0].center = center_clamped(-0.04f, 0.02f);
    ancfg::Config back = ancfg::parse(ancfg::format(e));
    check(back.hand[0].center.on && near(back.hand[0].center.x, -0.04, 1e-6) && !back.hand[1].center.on,
          "center: survives a write and read back");

    // output order: average, then center, then deadzone
    StickSettings st;
    st.correct = true;
    st.center = center_clamped(0.0f, 0.2f);
    stick_output(st, false, false, 0, 0, 0.0f, 0.2f, x, y);
    check(x == 0 && y == 0, "center: in the output a stick at its rest point gives 0,0");
    st.deadzone = 0.1f;
    stick_output(st, false, false, 0, 0, 0.0f, 0.25f, x, y);   // 0.05 / 0.8 = 0.0625 off center, inside 0.1
    check(x == 0 && y == 0, "center: the deadzone is measured from the rest point", "got (%.4f, %.4f)", x, y);
    stick_output(st, false, false, 0, 0, 0.0f, 0.06f, x, y);   // without centering 0.06 is inside 0.1; centered it is 0.14 / 1.2
    check(x == 0 && y < 0, "center: a small pull the other way past the rest point moves", "got (%.4f, %.4f)", x, y);
    stick_output(st, true, false, 0, 0, 0.5f, 0.5f, x, y);
    check(x == 0 && y == 0, "center: a closed gate still gives 0,0");
}

// one let-go: thumb off, the stick held near (x, y) with a little jitter for ms,
// at 500 pairs a second, then the thumb back on
void let_go(RestWatch& w, float x, float y, double& now, double ms = 2000) {
    for (double t = 0; t < ms; t += 2, now += 2)
        w.feed(x + 0.02f * std::sin((float)t), y + 0.02f * std::cos((float)t * 1.3f), true, now);
    w.feed(x, y, false, now);
}

void test_rest() {
    double now = 0;
    RestWatch w;
    let_go(w, 0.3f, -0.13f, now);
    check(w.count == 1, "rest: a let-go of 1.6 s or more gives one sample", "count %d", w.count);
    let_go(w, 0.3f, -0.13f, now, 1000);
    check(w.count == 1, "rest: a let-go under 1.6 s (0.4 s spring back, 1.2 s averaged) gives none", "count %d", w.count);

    // a stick that keeps moving with the thumb off (still swinging back) gives none
    RestWatch m;
    for (double t = 0; t < 4000; t += 2, now += 2) m.feed(0.4f * std::sin((float)t / 100), 0.0f, true, now);
    check(m.count == 0, "rest: a stick moving more than 0.30 gives no sample", "count %d", m.count);

    // a worn stick jitters at rest (here +-0.09, like a real one at 0.30,-0.13):
    // it still gives a sample, at the middle of its jitter
    RestWatch j;
    for (double t = 0; t < 2000; t += 2, now += 2)
        j.feed(0.30f + 0.09f * std::sin((float)t * 0.7f), -0.13f + 0.09f * std::cos((float)t * 0.37f), true, now);
    check(j.count == 1 && near(j.sx[0], 0.30, 0.02) && near(j.sy[0], -0.13, 0.02),
          "rest: a stick jittering 0.18 wide at rest still gives a sample at its middle",
          "count %d, sample (%.4f, %.4f)", j.count, j.sx[0], j.sy[0]);
    // the spring back right after the thumb comes off is not part of the sample
    RestWatch b;
    for (double t = 0; t < 2000; t += 2, now += 2) b.feed(t < 300 ? 0.9f : 0.1f, 0.0f, true, now);
    check(b.count == 1 && near(b.sx[0], 0.1, 1e-4), "rest: the first 0.4 s after letting go is skipped",
          "count %d, sample %.4f", b.count, b.sx[0]);

    float x, y;
    RestWatch r;
    for (int k = 0; k < 11; ++k) let_go(r, 0.3f, -0.13f, now);
    check(!r.rest(x, y), "rest: under 12 let-gos nothing is reported");
    let_go(r, 0.3f, -0.13f, now);
    check(r.rest(x, y) && near(x, 0.3, 0.01) && near(y, -0.13, 0.01), "rest: 12 let-gos report their mean",
          "got (%.4f, %.4f)", x, y);
    check(r.moved(0, 0, x, y), "rest: 0.33 from 0,0 counts as moved");
    check(!r.moved(0.29f, -0.12f, x, y), "rest: within 0.05 of the saved center is not moved");

    // center point check off and on again: a pause keeps the let-gos counted so far,
    // and a let-go cut by the pause gives no sample made of readings from both sides
    RestWatch p;
    for (int k = 0; k < 8; ++k) let_go(p, 0.3f, -0.13f, now);
    for (double t = 0; t < 1000; t += 2, now += 2) p.feed(0.3f, -0.13f, true, now);   // half a let-go
    p.pause();
    now += 60000;   // a minute off, nothing fed
    check(p.count == 8, "rest: a pause keeps the samples", "count %d", p.count);
    for (double t = 0; t < 300; t += 2, now += 2) p.feed(0.3f, -0.13f, true, now);
    check(p.count == 8, "rest: after a pause the cut let-go starts over, no sample at once", "count %d", p.count);
    for (int k = 0; k < 4; ++k) let_go(p, 0.3f, -0.13f, now);
    check(p.count == 12 && p.rest(x, y) && near(x, 0.3, 0.01),
          "rest: after a pause counting goes on: 8 + 4 let-gos report the rest point", "count %d", p.count);

    // scattered let-gos are not settled: no report, whatever their mean
    RestWatch s;
    for (int k = 0; k < 14; ++k) let_go(s, k % 2 ? 0.3f : -0.1f, 0.0f, now);
    check(!s.rest(x, y), "rest: let-gos further than 0.08 apart are not reported");
    float spread = 0;
    check(s.approx(x, y, spread) && near(x, 0.1, 1e-4) && near(spread, 0.2, 1e-4) && !s.usable(x, y),
          "rest: half at 0.3, half at -0.1: approximately 0.1, give or take 0.2, too scattered to offer",
          "approx %.4f, spread %.4f", x, spread);

    // a worn stick like the recorded right one: around (0.47, -0.20), each let-go up
    // to 0.10 off, one far off: not settled, but usable, and offered as moved
    RestWatch a;
    const float ox[14] = {0.05f, -0.07f, 0.02f, 0.09f, -0.04f, 0.0f, 0.06f, -0.09f, 0.03f, -0.02f, 0.4f, 0.07f, -0.05f, 0.01f};
    const float oy[14] = {-0.03f, 0.06f, 0.08f, -0.05f, 0.0f, 0.04f, -0.08f, 0.02f, -0.06f, 0.07f, 0.0f, 0.01f, -0.02f, 0.05f};
    for (int k = 0; k < 14; ++k) let_go(a, 0.47f + ox[k], -0.20f + oy[k], now);
    check(!a.rest(x, y), "rest: scattered up to 0.10 plus one far let-go is not settled");
    check(a.approx(x, y, spread) && near(x, 0.47, 0.03) && near(y, -0.20, 0.03) && spread <= 0.15f,
          "rest: its approximate point ignores the far let-go", "approx (%.4f, %.4f), spread %.4f", x, y, spread);
    check(a.moved(0, 0, x, y) && !a.moved(0.47f, -0.20f, x, y), "rest: approximate within 0.15 is offered as the new center");

    // only the last 20 count: a stick that wore into a new spot is reported there
    RestWatch n;
    for (int k = 0; k < 20; ++k) let_go(n, 0.0f, 0.0f, now);
    check(!n.moved(0, 0, x, y), "rest: a stick resting at its center is not moved");
    for (int k = 0; k < 20; ++k) let_go(n, 0.2f, 0.1f, now);
    check(n.moved(0, 0, x, y) && near(x, 0.2, 0.01), "rest: the last 20 let-gos replace older ones", "got (%.4f, %.4f)", x, y);
}

// the recorded case: the right stick pushed to (0.929, -0.362), the thumb lifted,
// and the stick stayed caught there, the same reading for 15 s
void test_gate_stuck() {
    const float sx = 0.929f, sy = -0.362f, sm = std::sqrt(sx * sx + sy * sy);
    TouchGate g;
    g.on_touch(true, 0);
    for (double t = 0; t < 400; t += 2) g.on_stick(sm, t, sx, sy);   // held there with the thumb on
    g.on_touch(false, 400);
    bool opened = false;
    for (double t = 400; t < 16000; t += 2) opened |= g.on_stick(sm, t, sx, sy) == GATE_SUSPECT;
    check(!opened && g.closed(16000), "gate: a stick caught at the rim (same reading) never opens the fallback");

    // a flaky sensor with a real thumb at the rim: the reading moves, the fallback opens
    TouchGate f;
    bool fopen = false;
    for (double t = 0; t < 400; t += 2) {
        float a = 0.3f + 0.05f * std::sin((float)t / 40);
        fopen |= f.on_stick(0.97f, t, 0.97f * std::cos(a), 0.97f * std::sin(a)) == GATE_SUSPECT;
    }
    check(fopen && !f.closed(400), "gate: a thumb at the rim the sensor misses still opens the fallback");

    // then the stick freezes there with the thumb gone: closed again after 1 s
    int ev = GATE_NONE;
    double closed_at = -1;
    float fx = 0.97f * std::cos(0.3f), fy = 0.97f * std::sin(0.3f);
    for (double t = 400; t < 3000 && closed_at < 0; t += 2) {
        ev = f.on_stick(0.97f, t, fx, fy);
        if (ev == GATE_STUCK) closed_at = t;
    }
    check(closed_at >= 1400 && closed_at <= 1500 && f.closed(closed_at), "gate: a suspect stick frozen for 1 s closes the gate again",
          "closed at %.0f ms", closed_at);
    bool reopened = false;
    for (double t = closed_at; t < closed_at + 5000; t += 2) reopened |= f.on_stick(0.97f, t, fx, fy) == GATE_SUSPECT;
    check(!reopened && f.closed(closed_at + 5000), "gate: and stays closed while it stays frozen");

    // the second recorded case: thumb off throughout, the drifting stick touches the
    // rim for half a second (reading flickering), then drifts around 0.2..0.8
    TouchGate d;
    bool dopen = false;
    for (double t = 0; t < 500; t += 2) dopen |= d.on_stick(0.997f, t, t > 100 && ((int)t / 20) % 2 ? 0.937f : 0.929f, -0.362f) == GATE_SUSPECT;
    check(dopen, "gate: a flickering reading at the rim opens the fallback");
    double shut = -1;
    for (double t = 500; t < 5000 && shut < 0; t += 2) {
        float m = 0.5f + 0.3f * std::sin((float)t / 300);
        if (d.on_stick(m, t, m * 0.93f, -m * 0.36f) == GATE_LEFT) shut = t;
    }
    check(shut >= 800 && shut <= 820 && d.closed(shut), "gate: off the rim for 0.3 s the fallback ends, drift does not leak",
          "closed at %.0f ms", shut);
    bool dleak = false;
    for (double t = shut; t < 30000; t += 2) {
        float m = 0.5f + 0.3f * std::sin((float)t / 300);   // 0.2..0.8, never the rim
        d.on_stick(m, t, m * 0.93f, -m * 0.36f);
        if (!d.closed(t)) dleak = true;
    }
    check(!dleak, "gate: stays closed while the stick drifts below the rim");

    // a thumb the sensor misses, pushing at the rim and briefly easing off: still open
    TouchGate e;
    for (double t = 0; t < 400; t += 2) e.on_stick(0.97f, t, 0.97f * std::cos((float)t / 50), 0.97f * std::sin((float)t / 50));
    for (double t = 400; t < 600; t += 2) e.on_stick(0.8f, t, 0.8f * std::cos((float)t / 50), 0.8f * std::sin((float)t / 50));
    check(!e.closed(600), "gate: easing off the rim for under 0.3 s keeps the fallback open");
}

void test_gate() {
    TouchGate g;
    check(g.closed(0), "gate: closed before the thumb ever touches");
    g.on_touch(true, 100);
    check(!g.closed(100), "gate: open while touched");
    g.on_touch(false, 200);
    check(!g.closed(210) && g.closed(200 + kGateReleaseMs), "gate: closes only after the release debounce");
    g.on_touch(true, 300);
    g.on_touch(false, 310);
    g.on_touch(true, 315);
    check(!g.closed(400), "gate: a flicker of the sensor does not close it");
    g.on_touch(false, 500);
    bool flagged = false;
    for (double t = 500; t < 500 + kGateSuspectMs - 10; t += 1) flagged |= g.on_stick(0.95f, t) != GATE_NONE;
    check(!flagged && g.closed(500 + kGateSuspectMs - 10), "gate: a short push at the rim with touch off stays gated");
    g.on_stick(0.1f, 800);
    for (double t = 900; t <= 900 + kGateSuspectMs; t += 1) flagged |= g.on_stick(0.95f, t) != GATE_NONE;
    check(flagged && !g.closed(900 + kGateSuspectMs), "gate: held at the rim with touch off, the sensor is not trusted");
    check(!g.closed(5000) && g.on_stick(0.0f, 5000) == GATE_NONE && !g.closed(5000),
          "gate: the stick leaving the rim does not close it at once");
    TouchGate left = g;
    check(left.on_stick(0.0f, 5299) == GATE_NONE && left.on_stick(0.0f, 5300) == GATE_LEFT && left.closed(5300),
          "gate: 300 ms off the rim the fallback ends and it closes");
    g.on_touch(true, 6000);
    g.on_touch(false, 6100);
    check(g.closed(6100 + kGateReleaseMs), "gate: a working sensor again brings the gate back");
    TouchGate d;
    for (double t = 0; t < 1000; t += 1) d.on_stick(0.6f, t);
    check(d.closed(1000), "gate: drift short of the rim never opens the gate");

    // <hand>_touch_trust: the fallback never comes, and one that is open ends at once
    TouchGate tr;
    for (double t = 0; t <= 300; t += 1) tr.on_stick(0.95f, t);
    bool was_open = !tr.closed(300);
    tr.trust_sensor();
    check(was_open && tr.closed(300), "gate: trusting the sensor ends an open fallback at once");
    tr.on_touch(true, 400);
    tr.trust_sensor();
    check(!tr.closed(400), "gate: a trusted sensor still opens the gate on touch");
    tr.on_touch(false, 500);
    check(!tr.closed(524) && tr.closed(525), "gate: and closes it 25 ms after touch goes off");

    // README numbers: closes 25 ms after touch goes off, falls back after a quarter
    // second at 0.9 or more of full travel
    TouchGate r;
    r.on_touch(true, 0);
    r.on_touch(false, 100);
    check(!r.closed(124) && r.closed(125), "gate: closes 25 ms after touch goes off");
    TouchGate q;
    bool early = false;
    for (double t = 0; t < 250; t += 1) early |= q.on_stick(0.9f, t) != GATE_NONE;
    check(!early && q.on_stick(0.9f, 250), "gate: held at 0.9 with touch off, the fallback comes at 250 ms, not before");
    TouchGate n;
    bool never = false;
    for (double t = 0; t < 2000; t += 1) never |= n.on_stick(0.89f, t) != GATE_NONE;
    check(!never && n.closed(2000), "gate: held at 0.89 the fallback never comes");

    // a dip below the rim starts the quarter second over: 200 ms + dip + 200 ms is no fallback
    TouchGate p;
    bool dipped = false;
    for (double t = 0; t < 200; t += 1) dipped |= p.on_stick(0.95f, t) != GATE_NONE;
    dipped |= p.on_stick(0.5f, 200) != GATE_NONE;
    for (double t = 201; t < 401; t += 1) dipped |= p.on_stick(0.95f, t) != GATE_NONE;
    check(!dipped && p.closed(401), "gate: a dip below the rim restarts the fallback's quarter second");
    bool later = false;
    for (double t = 401; t <= 451; t += 1) later |= p.on_stick(0.95f, t) != GATE_NONE;
    check(later, "gate: 250 ms after the dip the fallback comes");

    // a touch while waiting also starts it over
    TouchGate u;
    bool touched = false;
    for (double t = 0; t < 200; t += 1) touched |= u.on_stick(0.95f, t) != GATE_NONE;
    u.on_touch(true, 200);
    u.on_touch(false, 201);
    for (double t = 202; t < 400; t += 1) touched |= u.on_stick(0.95f, t) != GATE_NONE;
    check(!touched, "gate: a touch while held at the rim restarts the fallback's quarter second");
}

// one push straight left (180 deg, sector 32): held at m for 150 ms, then released
double push_left(EdgeLearner& L, EdgeReach& e, EdgeReach& best, float m, double t, bool typical, bool* changed = nullptr) {
    bool c = false;
    for (int k = 0; k < 150; ++k, t += 1) c |= L.feed(e, best, -m, 0.0f, t, typical);
    for (int k = 0; k < 20; ++k, t += 1) c |= L.feed(e, best, 0.0f, 0.0f, t, typical);
    if (changed) *changed = c;
    return t;
}

void test_edge_full_and_typical() {
    const int kLeft = kEdgeSectors / 2;
    EdgeReach r8 = flat(0.8f);
    check(edge_map(r8, 0.68f, 0, 0.68f, 0, 0.85f) == 1.0f, "full: at 0.85 of the reach the output is full",
          "got %.4f at 0.68 of reach 0.8", edge_map(r8, 0.68f, 0, 0.68f, 0, 0.85f));
    check_near(edge_map(r8, 0.34f, 0, 0.34f, 0, 0.85f), 0.5, 1e-4, "full: half of 0.85 of the reach gives half");
    check(edge_map(r8, 0.768f, 0, 0.768f, 0) == 1.0f && edge_map(r8, 0.67f, 0, 0.67f, 0) < 0.9f,
          "full: the default stays at 96 % of the reach");
    StickSettings st;
    st.correct = true;
    st.edge = r8;
    st.edge_full = 0.85f;
    float ox, oy;
    stick_output(st, false, false, 0, 0, -0.68f, 0.0f, ox, oy);
    check_near(ox, -1.0, 1e-4, "full: the stick output uses the hand's share");

    // a stick that reaches 0.89 once but mostly 0.62..0.75 to the left
    const float pushes[12] = {0.62f, 0.70f, 0.72f, 0.75f, 0.68f, 0.89f, 0.71f, 0.74f, 0.66f, 0.73f, 0.70f, 0.69f};
    {
        EdgeLearner L;
        EdgeReach e = flat(0.89f), best = flat(0.89f);
        double t = 0;
        for (int i = 0; i < 5; ++i) t = push_left(L, e, best, pushes[i], t, true);
        check_near(e.r[kLeft], 0.89, 1e-6, "typical: fewer than 6 pushes change nothing");
        for (int i = 5; i < 12; ++i) t = push_left(L, e, best, pushes[i], t, true);
        check_near(e.r[kLeft], 0.73, 1e-4, "typical: the reach is the 75th percentile of the last 12 pushes");
        check_near(best.r[kLeft], 0.89, 1e-6, "typical: the best reach is kept");
        check_near(e.r[kLeft - 4], 0.89, 1e-6, "typical: other directions are left alone");
        float o = edge_map(e, -0.70f, 0, 0.70f, 0);
        check(o > 0.99f, "typical: a 0.70 push to the left now gives full output", "got %.4f", o);
    }
    {
        EdgeLearner L;
        EdgeReach e = flat(0.89f), best = flat(0.89f);
        double t = 0;
        for (int i = 0; i < 12; ++i) t = push_left(L, e, best, pushes[i], t, false);
        check_near(e.r[kLeft], 0.89, 1e-6, "typical: off (best), the same pushes leave the furthest reach");
    }
    {
        EdgeLearner L;
        EdgeReach e = flat(0.89f), best = flat(0.89f);
        double t = 0;
        for (int i = 0; i < 12; ++i) t = push_left(L, e, best, 0.45f, t, true);
        check_near(e.r[kLeft], 0.89, 1e-6, "typical: part pushes under 0.6 of the best are left out");
        for (int i = 0; i < 12; ++i) t = push_left(L, e, best, 0.55f, t, true);
        check_near(e.r[kLeft], 0.64, 1e-4, "typical: never more than 0.25 below the best reach");
        bool changed = false;
        t = push_left(L, e, best, 0.95f, t, true, &changed);
        check(changed && near(best.r[kLeft], 0.95, 1e-4), "typical: a further push raises the best reach",
              "best %.4f", best.r[kLeft]);
    }

    using namespace ancfg;
    Config c = parse("[ancora]\nright_edge_full=0.85\nright_edge_learn=Typical\nleft_edge_full=abc\n");
    check(near(c.hand[1].edge_full, 0.85, 1e-6) && c.hand[1].edge_typical, "config: edge_full and edge_learn read per hand");
    check(near(c.hand[0].edge_full, 0.96, 1e-6) && !c.hand[0].edge_typical,
          "config: a missing or unreadable edge_full is 0.96, a missing edge_learn is best");
    Config lo = parse("[ancora]\nright_edge_full=0.2\nleft_edge_full=1.5\n");
    check(near(lo.hand[1].edge_full, 0.5, 1e-6) && near(lo.hand[0].edge_full, 1.0, 1e-6), "config: edge_full kept within 0.50..1.00");
    Config w;
    w.hand[1].edge_full = 0.85f;
    w.hand[1].edge_typical = true;
    Config back = parse(format(w));
    check(near(back.hand[1].edge_full, 0.85, 1e-6) && back.hand[1].edge_typical && !back.hand[0].edge_typical,
          "config: edge_full and edge_learn survive a write and read");
}

void test_add_missing() {
    using namespace ancfg;
    // an ini of 0.2.2: no edge_full / edge_learn, own values, a comment and an unknown key
    std::string old =
        "; mine\r\n[ancora]\r\nenable=1\r\nright=1\r\nright_touch_gate=0\r\nright_deadzone=0.36\r\n"
        "right_edge_learn=typical\r\nmy_key=7\r\n";
    std::string got = add_missing(old);
    bool kept = got.compare(0, old.size(), old) == 0;
    check(kept, "add_missing: every line already there stays as it was, in place");
    bool found;
    get(got, "left_edge_full", &found);
    bool a = found && get(got, "left_edge_full") == "0.96";
    get(got, "right_edge_full", &found);
    bool b = found && get(got, "right_edge_full") == "0.96" && get(got, "left_edge_learn") == "best";
    check(a && b, "add_missing: missing keys come in with their default values");
    check(get(got, "right_edge_learn") == "typical" && get(got, "right_touch_gate") == "0" && get(got, "my_key") == "7",
          "add_missing: values already set are not changed");
    check(format(parse(got)) == format(parse(old)), "add_missing: the settings as read do not change");
    check(add_missing(got) == got, "add_missing: a second run changes nothing");
    std::string off = "[ancora]\r\nright=1\r\n";
    get(add_missing(off), "enable", &found);
    check(!found && !parse(add_missing(off)).enable, "add_missing: a file without enable= stays off, enable=1 is not added");
    std::string full = format(Config{});
    check(add_missing(full) == full, "add_missing: the default file needs nothing");
}

void test_rest_skip() {
    // a worn right stick: saved center 0.463,-0.189, rests at 0.767,-0.291
    CenterOffset c = center_clamped(0.463f, -0.189f);
    auto rests_at = [](float x, float y) {
        RestWatch w;
        for (int k = 0; k < kRestMinSamples; ++k) { w.sx[k] = x; w.sy[k] = y; }
        w.count = w.head = kRestMinSamples;
        return w;
    };
    RestWatch worn = rests_at(0.767f, -0.291f);
    RestSkip s = rest_skip(worn, c);
    int n = 0;
    for (int k = 0; k < kEdgeSectors; ++k) n += s.has_dir(k);
    check(s.on && s.has_dir(58) && s.has_dir(59) && s.has_dir(60) && s.has_dir(63) && !s.has_dir(57) && !s.has_dir(32) && n <= 8,
          "rest skip: only the directions around the rest point are left out", "%d directions", n);
    check(!rest_skip(RestWatch{}, c).on && !rest_skip(rests_at(0.47f, -0.18f), c).on && !rest_skip(rests_at(0.1f, 0.05f), CenterOffset{}).on,
          "rest skip: none without a rest point, or with one near the center");
    EdgeLearnState st;
    EdgeReach e;
    e.on = st.best.on = true;
    for (int k = 0; k < kEdgeSectors; ++k) { e.r[k] = 0.8f; st.best.r[k] = 0.99f; }
    bool changed = st.restore(e, s, 50);
    check(changed && e.r[59] == 0.99f && e.r[60] == 0.99f && e.r[32] == 0.8f && st.dirty && st.last_ms == 50,
          "rest skip: what drift lowered there goes back to the measured reach, the rest stays");
    st.dirty = false;
    check(!st.restore(e, s, 60) && !st.dirty, "rest skip: once put back nothing more is saved");
}

void test_far_center() {
    // a worn right stick that rests at 0.740,-0.292 and never reports anything left of 0
    CenterOffset c = center_clamped(0.740f, -0.292f);
    check(std::fabs(c.x - 0.740f) < 1e-6f && std::fabs(c.y + 0.292f) < 1e-6f, "far center: a rest point 0.80 out is used as it is");
    float x, y;
    center_map(c, 0.0f, -0.292f, x, y);
    EdgeMeasure em;
    for (int pass = 0; pass < kEdgePasses; ++pass)
        for (int b = 0; b < kEdgeBins; ++b) {
            float a = b * 2 * 3.14159265f / kEdgeBins, r = std::cos(a) < -0.5f ? 0.35f : 0.95f;
            em.feed(r * std::cos(a), r * std::sin(a));
        }
    check(em.done() && em.result().r[32] > 0.34f && em.result().r[32] < 0.36f, "far center: a side with 0.35 of the way to the rim is measured");
    StickSettings st;
    st.correct = true;
    st.center = c;
    st.blocked = blocked_parse("0.920,-0.370");
    st.deadzone = 0.15f;
    st.edge.on = true;
    for (float& r : st.edge.r) r = -x;   // all the way it gets to the left
    float ox, oy;
    stick_output(st, false, false, 0, 0, 0.0f, -0.292f, ox, oy);
    check(ox < -0.99f && std::fabs(oy) < 0.01f, "far center: its furthest push left is a full push left", "%.3f,%.3f", ox, oy);
    stick_output(st, false, false, 0, 0, 0.3f, -0.292f, ox, oy);
    check(ox < -0.3f && ox > -0.9f, "far center: part of the way left is part of a push", "%.3f", ox);
    stick_output(st, false, false, 0, 0, 0.740f, -0.292f, ox, oy);
    float dx, dy;
    stick_output(st, false, false, 0, 0, 0.929f, -0.362f, dx, dy);
    check(ox == 0 && oy == 0 && dx == 0 && dy == 0, "far center: where it rests and drifts to still reads 0,0");
}

void test_worn_edges() {
    // a reach right at the least one is kept, whatever its text rounds to
    EdgeReach e;
    e.on = true;
    for (float& r : e.r) r = 0.9f;
    e.r[5] = 0.3003f;
    EdgeReach back = edge_parse(edge_format(e).c_str());
    check(back.on && back.r[5] >= kEdgeMinReach && !edge_parse("0.29,0.9").on, "worn edge: a direction with 0.300 of reach does not switch the stretch off");
    // from a center near the rim most directions still learn
    RestWatch w;
    for (int k = 0; k < kRestMinSamples; ++k) w.sx[k] = 0.89f;
    w.count = kRestMinSamples;
    RestSkip s = rest_skip(w, center_clamped(0.80f, 0.0f));
    int n = 0;
    for (int k = 0; k < kEdgeSectors; ++k) n += s.has_dir(k);
    check(s.on && s.has_dir(0) && n <= 17, "worn edge: near the rim at most a quarter of the directions is left out", "%d", n);
    // pushes held at the border of the left out directions, in and out every 30 ms
    auto run = [](int pushes) {
        EdgeLearnState st;
        EdgeReach r;
        r.on = st.best.on = true;
        for (int k = 0; k < kEdgeSectors; ++k) r.r[k] = st.best.r[k] = 0.95f;
        double t = 0;
        for (int p = 0; p < pushes; ++p) {
            for (int k = 0; k < 300; ++k, t += 10) st.on_pair(r, 0.60f, 0, t, true, k % 6 >= 3);
            for (int k = 0; k < 20; ++k, t += 10) st.on_pair(r, 0, 0, t, true);
        }
        return st.learner.typ_n[0];
    };
    check(run(1) <= 1 && run(4) <= 4, "worn edge: a push held at the border counts once", "%d and %d", run(1), run(4));
    // resting there first, a push out of it counts
    EdgeLearnState st;
    EdgeReach r;
    r.on = st.best.on = true;
    for (int k = 0; k < kEdgeSectors; ++k) r.r[k] = st.best.r[k] = 0.95f;
    double t = 0;
    for (int k = 0; k < 50; ++k, t += 10) st.on_pair(r, 0, 0.6f, t, true, true);
    for (int k = 0; k < 50; ++k, t += 10) st.on_pair(r, 0.9f, 0, t, true);
    st.on_pair(r, 0, 0, t, true);
    check(st.learner.typ_n[0] == 1, "worn edge: a push that starts from where the stick rests counts");
    // one reading that is no number
    static StickAverage av;
    av.reset();
    av.add(0.5f, 0.5f, 0, 50);
    av.add(NAN, 0.5f, 10, 50);
    av.add(0.5f, 0.5f, 20, 50);
    check(av.avg_x() == 0.5f && av.avg_y() == 0.5f, "average: a reading that is no number is left out");
}

void test_drift_line_odd() {
    // one odd let-go neither makes a line nor takes one away
    float x[20], y[20];
    for (int i = 0; i < 20; ++i) { x[i] = 0.01f * (i % 3); y[i] = 0.01f * (i % 2); }
    x[7] = 0; y[7] = 0.7f;
    check(!drift_line(x, y, 20, CenterOffset{}).on, "drift line: one let-go caught far out is none");
    const float dx[] = {0.929f, 0.750f, 0.658f, 0.786f, 0.605f, 0.872f, 0.702f, 0.619f, 0.728f, 0.685f, 0.573f, 0.884f, 0.890f};
    const float dy[] = {-0.362f, -0.292f, -0.292f, -0.324f, -0.248f, -0.375f, -0.266f, -0.240f, -0.332f, -0.327f, -0.268f, -0.409f, -0.305f};
    CenterOffset c = center_clamped(0.728f, -0.289f);
    const float odd[][2] = {{0.80f, -0.12f}, {0.30f, -0.50f}};
    for (auto& o : odd) {
        for (int i = 0; i < 13; ++i) { x[i] = dx[i]; y[i] = dy[i]; }
        x[13] = o[0]; y[13] = o[1];
        BlockedStrip b = drift_line(x, y, 14, c);
        check(b.on && blocked_has(b, c, 0.929f, -0.362f) && !blocked_has(b, c, 0.0f, -0.289f), "drift line: stays with one odd let-go beside it",
              "on %d half %.3f", b.on, b.half);
    }
}

void test_drift_line() {
    // the let-gos of a worn right stick: its line is found from them alone
    const float xs[] = {0.929f, 0.750f, 0.658f, 0.786f, 0.605f, 0.872f, 0.702f, 0.619f, 0.728f, 0.685f, 0.573f, 0.884f, 0.890f};
    const float ys[] = {-0.362f, -0.292f, -0.292f, -0.324f, -0.248f, -0.375f, -0.266f, -0.240f, -0.332f, -0.327f, -0.268f, -0.409f, -0.305f};
    const int n = 13;
    CenterOffset c = center_clamped(0.728f, -0.289f);
    BlockedStrip b = drift_line(xs, ys, n, c);
    int open = 0;
    for (int i = 0; i < n; ++i) {
        float x, y;
        center_map(c, xs[i], ys[i], x, y);
        if (std::sqrt(x * x + y * y) > 0.3f && !blocked_has(b, c, xs[i], ys[i])) ++open;
    }
    check(b.on && open == 0, "drift line: found from the let-gos, every far one lies in it", "on %d, %d outside, half %.3f", b.on, open, b.half);
    check(!blocked_has(b, c, 0.0f, -0.289f) && !blocked_has(b, c, 0.75f, -0.66f) && !blocked_has(b, c, 0.9f, 0.3f),
          "drift line: left, back and forward stay free");
    // the same drift turned the other way round gives the mirrored line
    float mx[13], my[13];
    for (int i = 0; i < n; ++i) { mx[i] = -xs[i]; my[i] = -ys[i]; }
    BlockedStrip o = drift_line(mx, my, n, center_clamped(-0.728f, 0.289f));
    check(o.on && std::fabs(o.x + b.x) < 1e-3f && std::fabs(o.y + b.y) < 1e-3f, "drift line: any direction, none is built in");
    const float rx[] = {0.7f, -0.7f, 0, 0}, ry[] = {0, 0, 0.7f, -0.7f}, hx[] = {0.02f, -0.03f, 0.05f, 0}, hy[] = {0.01f, 0, 0.02f, -0.04f};
    check(!drift_line(rx, ry, 4, CenterOffset{}).on && !drift_line(hx, hy, 4, CenterOffset{}).on && !drift_line(hx, hy, 0, CenterOffset{}).on,
          "drift line: none for a stick that scatters all around or stays near its center");
    check(blocked_parse("auto").learned && !blocked_parse("auto").on && blocked_format(blocked_parse("auto")) == "auto", "drift line: auto is read and written");
}

void test_blocked() {
    using namespace ancfg;
    // a worn right stick, and where it was seen drifting with the thumb off
    StickSettings st;
    st.correct = true;
    st.center = center_clamped(0.453f, -0.213f);
    st.blocked = blocked_parse("0.920,-0.370");
    const float drift[][2] = {{0.929f, -0.362f}, {0.750f, -0.292f}, {0.658f, -0.292f}, {0.786f, -0.324f}, {0.605f, -0.248f},
        {0.872f, -0.375f}, {0.702f, -0.266f}, {0.745f, -0.329f}, {0.884f, -0.409f}, {0.487f, -0.210f}, {0.577f, -0.239f},
        {0.607f, -0.287f}, {0.890f, -0.305f}, {0.622f, -0.236f}, {0.80f, -0.37f}, {0.87f, -0.39f}, {0.74f, -0.35f}};
    int out = 0;
    float x, y;
    for (auto& d : drift) {
        stick_output(st, false, false, 0, 0, d[0], d[1], x, y);
        if (x != 0 || y != 0) ++out;
    }
    check(out == 0, "blocked: all of the drift line reads 0,0 with the thumb on, out to the rim", "%d get through", out);
    const float push[][2] = {{0.977f, -0.213f}, {1.0f, 0.0f}, {0.75f, -0.66f}, {0.45f, -0.89f}, {0.0f, 1.0f}, {-0.9f, 0.2f}, {0.2f, -0.13f}};
    int lost = 0;
    for (auto& p : push) {
        stick_output(st, false, false, 0, 0, p[0], p[1], x, y);
        if (x == 0 && y == 0) ++lost;
    }
    check(lost == 0, "blocked: straight right, the other directions and behind the center still pass", "%d lost", lost);
    st.blocked = BlockedStrip{};
    stick_output(st, false, false, 0, 0, 0.929f, -0.362f, x, y);
    check(x > 0.9f, "blocked: off, the same spot passes");
    check(!blocked_has(blocked_parse("0.453,-0.213"), st.center, 0.9f, -0.3f) && !blocked_parse("").on && !blocked_parse("x").on &&
              !blocked_parse("0.5").on && !blocked_parse("2,0").on && !blocked_parse("nan,0").on,
          "blocked: empty, unreadable, off the stick or the center itself is off");
    Config c = parse("[ancora]\r\nenable=1\r\nright_blocked=0.920,-0.370\r\n");
    check(c.hand[1].blocked.on && !c.hand[0].blocked.on && get(format(c), "right_blocked") == "0.920,-0.370" &&
              get(format(c), "left_blocked").empty(), "blocked: read per hand, survives a write");
    std::string s = profile_save(format(c), "P");
    size_t a, b;
    check(profile_span(s, "P", a, b) && s.substr(a, b - a).find("_blocked") == std::string::npos, "blocked: not part of a profile");
}

void test_touch_trust() {
    using namespace ancfg;
    Config c = parse("[ancora]\r\nenable=1\r\nright_touch_trust=1\r\n");
    check(!parse("[ancora]\r\nenable=1\r\n").hand[1].touch_trust && c.hand[1].touch_trust && !c.hand[0].touch_trust,
          "touch_trust: off when missing, read per hand");
    check(parse(format(c)).hand[1].touch_trust && !parse(format(c)).hand[0].touch_trust, "touch_trust: survives a write and read");
    std::string s = profile_save(set(format(c), "right_touch_trust", "0"), "P");
    size_t a, b;
    check(profile_span(s, "P", a, b) && s.substr(a, b - a).find("touch_trust") == std::string::npos &&
              parse(profile_load(set(s, "right_touch_trust", "1"), "P")).hand[1].touch_trust,
          "touch_trust: stays with the stick, not part of a profile");
}

void test_profiles() {
    using namespace ancfg;
    Config c;
    c.hand[0].deadzone = 0.25f;
    c.hand[1].touch_gate = false;
    c.hand[1].curve = 0.4f;
    c.hand[0].pad_buttons = pad_buttons_parse(0, "x:south,grip:l1");
    c.hand[0].center = center_clamped(0.1f, 0.2f);   // measured: never part of a profile
    std::string t = format(c);
    std::string s = profile_save(t, "Racing");
    check(profile_names(s).size() == 1 && profile_names(s)[0] == "Racing" && get(s, "profile") == "Racing",
          "profiles: saving adds a [profile Racing] section and marks it in use");
    check(profile_values(parse(s)) == profile_values(parse(t)) && parse(s).hand[0].center.on && parse(s).hand[0].deadzone == 0.25f,
          "profiles: saving leaves the settings in use alone");
    size_t a, b;
    check(profile_span(s, "racing", a, b) && s.substr(a, b - a).find("_center") == std::string::npos &&
              s.substr(a, b - a).find("_edge=") == std::string::npos && s.substr(a, b - a).find("left_deadzone=0.25") != std::string::npos &&
              s.substr(a, b - a).find("left_pad_buttons=x:south,grip:l1") != std::string::npos,
          "profiles: a profile holds the chosen settings and gamepad buttons, not the measured center or edge");
    // the driver reads [ancora] only: a profile after it changes nothing
    std::string evil = s + "[profile X]\r\nenable=0\r\nleft_deadzone=0.90\r\n";
    check(parse(evil).enable == parse(s).enable && parse(evil).hand[0].deadzone == 0.25f,
          "profiles: the driver ignores profile sections");
    // change the settings, save a second profile, load the first back
    std::string m = set(set(s, "left_deadzone", "0.50"), "right_touch_gate", "1");
    m = set(set(m, "left_center", "0.300,0.000"), "left_pad_buttons", "y:north");
    check(!profile_matches(m, "Racing"), "profiles: a changed setting shows the profile as changed");
    m = profile_save(m, "Social");
    std::string l = profile_load(m, "RACING");
    Config lc = parse(l);
    check(lc.hand[0].deadzone == 0.25f && !lc.hand[1].touch_gate && std::fabs(lc.hand[1].curve - 0.4f) < 1e-6f &&
              get(l, "left_pad_buttons") == "x:south,grip:l1" && get(profile_load(l, "Social"), "left_pad_buttons") == "y:north" &&
              get(l, "profile") == "Racing" && profile_matches(l, "Racing"),
          "profiles: loading puts every saved setting back, the name in any case");
    check(std::fabs(lc.hand[0].center.x - 0.3f) < 1e-6f, "profiles: loading keeps the stick's measured center");
    check(profile_load(m, "Nope") == m, "profiles: loading a missing profile changes nothing");
    // a new key since the profile was saved: the setting in use stays
    std::string older = "[ancora]\r\nenable=1\r\nleft_curve=0.70\r\n[profile Old]\r\nleft_deadzone=0.10\r\n";
    std::string lo = profile_load(older, "Old");
    check(parse(lo).hand[0].deadzone == 0.10f && std::fabs(parse(lo).hand[0].curve - 0.7f) < 1e-6f,
          "profiles: a profile without a key leaves that setting as it is");
    // resaving replaces, deleting removes and clears profile=
    std::string r = profile_save(set(l, "left_deadzone", "0.35"), "racing");
    check(profile_names(r).size() == 2 && profile_matches(r, "Racing"), "profiles: saving under an existing name replaces it");
    std::string d = profile_delete(r, "Racing");
    check(profile_names(d).size() == 1 && profile_names(d)[0] == "Social" && get(d, "profile").empty() &&
              profile_active(d).empty() && parse(d).hand[0].deadzone == 0.35f,
          "profiles: deleting removes the section and marks none in use, the settings stay");
    check(profile_names(profile_delete(d, "Social")).empty(), "profiles: the last one can go too");
    check(set(d, "left_curve", "0.20").find("[profile Social]") > set(d, "left_curve", "0.20").find("left_curve=0.20"),
          "profiles: a key written later goes into [ancora], not into a profile");
    check(profile_name_ok("Racing 2") && profile_name_ok("\xE6\x97\xA5\xE6\x9C\xAC") && !profile_name_ok("") && !profile_name_ok(" x") &&
              !profile_name_ok("a]b") && !profile_name_ok("a=b") && !profile_name_ok("a;b") &&
              !profile_name_ok("a#b") && !profile_name_ok(std::string(33, 'x')) && profile_name_ok(std::string(32, 'x')),
          "profiles: names of 1 to 32 characters without [ ] = ; #");
    check(profile_save(t, "bad]") == t, "profiles: a bad name saves nothing");
    check(add_missing(r) == r, "profiles: add_missing leaves a file with profiles alone");
}

void test_learned_file() {
    RestWatch w;
    for (int k = 0; k < 14; ++k) { w.sx[k] = 0.1f; w.sy[k] = -0.2f; }
    w.head = 14; w.count = 14;
    EdgeLearner l;
    l.short_pushes[5] = 7; l.short_best[5] = 0.8f;
    l.typ[9][0] = 0.9f; l.typ_n[9] = 1; l.typ_head[9] = 1;
    LearnedFile f;
    std::memset(&f, 0, sizeof f);
    learned_header(f);
    uint64_t key = learn_key("0.100,0.000", false);
    learned_take(f.hand[1], "SER123", key, w, l);
    LearnedFile back;
    check(learned_parse(learned_bytes(f), back) && std::string(back.hand[1].serial) == "SER123",
          "ancora.learn: written and read back");
    RestWatch w2;
    EdgeLearner l2;
    check(learned_give(back.hand[1], key, w2, l2) && w2.count == 14 && l2.short_pushes[5] == 7 && l2.typ_n[9] == 1,
          "ancora.learn: rest points and edge histories carry over for the same center and mode");
    RestWatch w3;
    EdgeLearner l3;
    learned_give(back.hand[1], learn_key("", false), w3, l3);
    check(w3.count == 14 && l3.short_pushes[5] == 0, "ancora.learn: a new center keeps the rest points, drops the edge histories");
    std::string bytes = learned_bytes(f);
    bytes[4] = 9;   // another version
    check(!learned_parse(bytes, back) && !learned_parse("short", back), "ancora.learn: another version or size is ignored");
    f.hand[1].rest_count = 99;   // damaged
    RestWatch w4;
    EdgeLearner l4;
    learned_give(f.hand[1], key, w4, l4);
    check(w4.count == 0 && l4.short_pushes[5] == 7, "ancora.learn: a value out of range drops only its part");
}

} // namespace

// the mouse stick (ancora_mouse.h): the knob from a drag, and what the logic makes of
// the block it reads, wake by wake
void test_mouse() {
    float x, y;
    mouse_knob(0, 0, 150, x, y);
    check(x == 0 && y == 0, "mouse: a grab without a drag is centered");
    mouse_knob(75, 0, 150, x, y);
    check(near(x, 0.5, 1e-6) && y == 0, "mouse: half the radius to the right is half right");
    mouse_knob(0, -150, 150, x, y);
    check(x == 0 && near(y, 1.0, 1e-6), "mouse: up the screen is forward");
    mouse_knob(600, 600, 150, x, y);
    check(near(std::hypot(x, y), 1.0, 1e-5) && near(x, -y, 1e-5) && x > 0, "mouse: past the rim holds full push, direction kept");
    mouse_knob(10, 10, 0, x, y);
    check(x == 0 && y == 0, "mouse: a pad without a size gives nothing");
    x = 1e30f; y = 0;
    mouse_rim(x, y);
    check(near(x, 1.0, 1e-6) && y == 0, "mouse: a huge knob keeps its direction at the rim, no overflow to 0,0");

    AncoraMouse m{};
    m.magic = 0x534D4341u; m.hand = 1; m.tick_ms = 10000; m.x = 0.5f; m.y = 0.25f;
    check(mouse_holds(m, 1, 10000) && !mouse_holds(m, 0, 10000), "mouse: a block holds only its own hand");
    check(mouse_holds(m, 1, 10250) && !mouse_holds(m, 1, 10251), "mouse: a block holds for 250 ms, then it is stale");
    check(mouse_holds(m, 1, 9950) && !mouse_holds(m, 1, 9949), "mouse: a block up to 50 ms ahead of the clock holds, further is refused");
    AncoraMouse bad = m;
    bad.x = std::numeric_limits<float>::quiet_NaN();
    bool nan_no = !mouse_holds(bad, 1, 10000);
    bad.x = 0; bad.y = std::numeric_limits<float>::infinity();
    bool inf_no = !mouse_holds(bad, 1, 10000);
    bad = m; bad.magic = 0;
    check(nan_no && inf_no && !mouse_holds(bad, 1, 10000), "mouse: no number, no limit or no panel magic holds nothing");

    // the hold, wake by wake
    MouseHold h;
    check(h.step(true, m, 10000) && h.holds(1) && !h.holds(0) && h.x == 0.5f && h.y == 0.25f,
          "hold: a fresh block takes the right stick at the knob");
    check(!h.step(true, m, 10040), "hold: the same knob again changes nothing, nothing is sent again");
    m.x = 0.6f; m.tick_ms = 10050;
    check(h.step(true, m, 10060) && h.x == 0.6f, "hold: a moved knob is followed");
    check(!h.step(true, m, 10300) && h.held() && h.step(true, m, 10301) && !h.held() && h.hand == -1 && h.x == 0,
          "hold: a panel that stops writing lets go once its block is 250 ms old");
    m.tick_ms = 20000;
    h.step(true, m, 20000);
    check(!h.step(false, m, 20100) && h.held(), "hold: a copy caught mid write keeps the knob for now");
    check(!h.step(false, m, 20250) && h.step(false, m, 20251) && !h.held(),
          "hold: no whole copy for 250 ms (the panel stopped mid write) lets go");
    MouseHold free_hold;
    check(!free_hold.step(false, m, 99999) && !free_hold.held(), "hold: nothing held and nothing readable: nothing happens");
    m.tick_ms = 30000; m.hand = -1;
    h.step(true, m, 30000);
    check(!h.held(), "hold: a block for no hand holds nothing");
    m.hand = 0; m.x = 3; m.y = 4;
    check(h.step(true, m, 30001) && h.holds(0) && near(h.x, 0.6, 1e-6) && near(h.y, 0.8, 1e-6),
          "hold: a knob past the rim from another writer is held at the rim");
    m.hand = 1;
    check(h.step(true, m, 30002) && h.holds(1) && !h.holds(0), "hold: the knob moved to the other hand lets go of the first");
}

void test_extras() {
    using namespace ancfg;
    check(!parse("[ancora]\r\nenable=1\r\n").extras && parse("[ancora]\r\nextras=1\r\n").extras,
          "extras: hidden unless extras=1");
    Config c;
    c.extras = true;
    check(parse(format(c)).extras, "extras: written and read back");
    bool found;
    std::string got = add_missing("[ancora]\r\nenable=1\r\n");
    check(get(got, "extras", &found) == "0" && found, "extras: an older ini gets extras=0");
    bool listed = false;
    for (auto& kv : profile_values(c)) listed |= kv.first == "extras";
    std::string loaded = profile_load(profile_save(format(c), "P"), "P");
    check(!listed && parse(loaded).extras, "extras: not part of profiles, loading one keeps the pages as they are");
}

void test_mirror_config() {
    using namespace ancfg;
    check(!parse("[ancora]\r\nenable=1\r\n").mirror_right_on_left_click &&
              parse("[ancora]\r\nmirror_right_on_left_click=1\r\n").mirror_right_on_left_click,
          "mirror config: off unless mirror_right_on_left_click=1");
    Config c;
    c.mirror_right_on_left_click = true;
    check(parse(format(c)).mirror_right_on_left_click, "mirror config: written and read back");
    bool found;
    std::string got = add_missing("[ancora]\r\nenable=1\r\n");
    check(get(got, "mirror_right_on_left_click", &found) == "0" && found, "mirror config: an older ini gets it off");
    bool listed = false;
    for (auto& kv : profile_values(c)) listed |= kv.first == "mirror_right_on_left_click";
    check(!listed, "mirror config: not part of profiles, same as extras and center_check");
}

// a pose: base turned by deg around its own axis (0 x, 1 y, 2 z), right handed
struct Pose { float m[12]; };
Pose turned(const Pose& base, int axis, double deg) {
    double a = deg / 57.29577951308232, c = std::cos(a), s = std::sin(a);
    double r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    int i = (axis + 1) % 3, j = (axis + 2) % 3;
    r[i][i] = c; r[i][j] = -s; r[j][i] = s; r[j][j] = c;
    Pose out{};
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            for (int k = 0; k < 3; ++k) out.m[row * 4 + col] += (float)(base.m[row * 4 + k] * r[k][col]);
    return out;
}

// the tilt stick (ancora_tilt.h): directions, the dead and full angle, the middle set
// by the thumb, sensor flicker, pose gaps and the config keys. x right, y up, z back:
// rolling right is a negative turn around z, tipping the front down one around x
void test_tilt() {
    const Pose flat{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}};
    TiltSettings t;
    t.on = true;
    // how the controller is held when the thumb lands must not matter
    const Pose holds[] = {flat, turned(flat, 0, -60), turned(flat, 1, 170), turned(turned(turned(flat, 1, 95), 0, 50), 2, 140)};
    for (const Pose& mid : holds) {
        TiltStick s;
        s.step(t, true, mid.m, 0);
        check(s.ready && s.x == 0 && s.y == 0, "tilt: the rotation when the thumb lands is the middle");
        s.step(t, true, turned(mid, 2, -15).m, 10);
        check_near(s.x, 0.5, 1e-3, "tilt: 15 degrees rolled right is half right");
        check_near(s.y, 0, 1e-3, "tilt: and nothing forward");
        s.step(t, true, turned(mid, 2, 40).m, 20);
        check_near(s.x, -1, 1e-3, "tilt: 40 degrees rolled left is full left, not more");
        s.step(t, true, turned(mid, 0, -15).m, 30);
        check_near(s.y, 0.5, 1e-3, "tilt: the front tipped down 15 degrees is half forward");
        s.step(t, true, turned(mid, 0, 25).m, 40);
        check_near(s.y, -1, 1e-3, "tilt: tipped up 25 degrees is full back");
        s.step(t, true, turned(mid, 2, -4).m, 50);
        check(s.x == 0 && s.y == 0, "tilt: 4 degrees are inside the dead angle");
        s.step(t, true, turned(mid, 1, 30).m, 60);
        check_near(s.x, 0, 1e-3, "tilt: turning around the up axis moves nothing (x)");
        check_near(s.y, 0, 1e-3, "tilt: turning around the up axis moves nothing (y)");
    }
    TiltStick s;
    Pose right = turned(flat, 2, -25);
    s.step(t, false, right.m, 0);
    check(s.ready && s.x == 0, "tilt: thumb off, nothing however it is held");
    s.step(t, true, flat.m, 10);
    s.step(t, true, right.m, 20);
    s.step(t, false, right.m, 60);
    check_near(s.x, 1, 1e-3, "tilt: a short sensor flicker does not stop it");
    s.step(t, true, right.m, 80);
    check_near(s.x, 1, 1e-3, "tilt: and keeps the middle");
    s.step(t, false, right.m, 200);
    check(s.x == 0, "tilt: a let-go stops it");
    s.step(t, true, right.m, 210);
    check(s.x == 0, "tilt: the next touch sets a new middle");
    s.step(t, true, flat.m, 220);
    check_near(s.x, -1, 1e-3, "tilt: measured from there");
    s.step(t, true, nullptr, 300);
    check_near(s.x, -1, 1e-3, "tilt: a short pose gap keeps the value");
    s.step(t, true, nullptr, 500);
    check(s.x == 0 && s.ready, "tilt: a long one stops it");
    TiltStick none;
    none.step(t, true, nullptr, 0);
    check(!none.ready, "tilt: without any pose yet it does not replace the stick");

    // the stuck limits from a stick's own let-gos. right, left: the last 20 of a worn pair
    // (Touch Plus); the right one is caught in half of them
    {
        auto rests = [](std::initializer_list<float> reach) {
            RestWatch w;
            for (float r : reach) { w.sx[w.count] = r * 0.8f; w.sy[w.count] = r * -0.6f; w.head = ++w.count % kRestSamples; }
            return w;
        };
        RestWatch right = rests({.76f, .89f, .49f, 1, .25f, .36f, .46f, 1, .25f, .50f, .79f, .88f, .73f, .49f, 1, .35f, .48f, .50f, .81f, 1});
        StuckLimits l = stuck_limits(right, 0.477f);
        check_near(l.back, 0.50, 1e-3, "stuck: a worn stick's let-gos split at their own gap, the loose ones end at 0.50");
        check_near(l.caught, 0.73, 1e-3, "stuck: and the caught ones start at 0.73");
        l = stuck_limits(rests({.01f, .02f, 0, .03f, .01f, .02f}), 0);
        check(l.back < 0.05f && l.limit() > 0.5f, "stuck: a stick that always came back has its limit half way to the rim");
        l = stuck_limits(rests({.93f, .93f, .92f, .93f, .94f, .93f}), 0);
        check(l.limit() < 0.5f, "stuck: one that is always caught is not taken for normal");
        l = stuck_limits(rests({.30f, .35f, .40f, .38f, .33f, .36f}), 0);
        check(l.back > 0.39f, "stuck: a worn one that always rests off its middle is");
        check_near(stuck_limits(RestWatch{}, 0).limit(), 0.5, 1e-6, "stuck: before the first let-go the limit is half way");
        check(stuck_limits(RestWatch{}, 0.6f).back == 0.6f, "stuck: the saved center always counts as back");
        // the same pair later, worn further: the right one never rests near 0 any more
        StuckLimits r2 = stuck_limits(rests({.66f, .64f, .80f, .68f, .75f, .67f, .55f, .59f, .48f, .41f, .70f, .66f, .51f, .68f,
                                             .57f, .76f, .64f, .86f, 1, 1}), 0.477f);
        check(r2.limit() > 0.70f && r2.limit() < 0.75f, "stuck: a stick that rests far out keeps its limit above its normal let-gos");
        StuckLimits l2 = stuck_limits(rests({.23f, .40f, .02f, .41f, .07f, .02f, 0, .02f, .42f, .57f, .65f, .65f, .53f, .64f, .55f,
                                             .57f, .67f, .01f, .19f, .16f}), 0.324f);
        check(l2.limit() > 0.324f + kStuckBeyond - 1e-3f, "stuck: the limit keeps its distance from the saved center");
        bool apart = true;
        for (const StuckLimits& k : {r2, l2, l}) apart = apart && k.limit() - k.release() > kStuckGap - 1e-3f && k.release() > k.center;
        check(apart, "stuck: free again is well below stuck, and the saved center is always free");
        StuckLimits set = r2;
        set.fixed = 0.80f;
        check(set.limit() == 0.80f && std::fabs(set.release() - 0.70f) < 1e-6f,
              "stuck: a set limit replaces the learned one, free again kStuckGap below it");
        set.fixed = 0.30f;
        check(std::fabs(set.limit() - stuck_floor(0.477f)) < 1e-6f, "stuck: a set limit under the saved center is raised past it");
        set.fixed = 0.50f;
        check(std::fabs(set.limit() - (0.477f + kStuckBeyond)) < 1e-6f &&
                  std::fabs(set.limit() - set.release() - kStuckGap) < 1e-6f,
              "stuck: a set limit near the saved center keeps kStuckBeyond from it, free again kStuckGap below");
        check(std::fabs(stuck_floor(0.9f) - 0.95f) < 1e-6f, "stuck: the floor of a center near the rim is half way to it");
        int changes = 0;   // thumb off for a minute, wandering 0.1 around the normal rest every half second
        const struct { const StuckLimits* l; float at; } cases[] = {{&r2, 0.50f}, {&l2, 0.34f}, {&set, 0.477f}};
        for (auto& c : cases) {
            StuckWatch w2;
            for (int k = 0; k < 6000; ++k) changes += w2.step(false, c.at + (k / 50 % 2 ? 0.1f : -0.1f), 0, *c.l, k * 10.0);
        }
        check(changes == 0, "stuck: a worn stick wandering around its normal rest is never stuck");

        l = stuck_limits(right, 0.477f);
        StuckWatch w;
        double now = 0;
        auto hold = [&](bool touch, float x, float y, double ms) {
            for (double end = now + ms; now < end; now += 10) w.step(touch, x, y, l, now);
        };
        hold(false, 0.929f, -0.362f, 500);
        check(!w.stuck, "stuck: no answer yet half a second after the let-go");
        hold(false, 0.929f, -0.362f, 200);
        check(w.stuck, "stuck: caught at the rim with the thumb off");
        hold(true, 0.1f, 0, 2000);
        check(w.stuck, "stuck: the answer stays while the thumb is on, whatever the stick reads");
        hold(false, 0.60f, 0, 2000);
        check(w.stuck, "stuck: just under the limit a stuck one stays stuck");
        hold(true, 0, 0, 500);
        for (int k = 0; k < 5; ++k) { hold(false, 0.45f, -0.17f, 1100); hold(true, 0, 0, 500); }
        check(w.stuck, "stuck: short let-gos near the center do not free it");
        for (int k = 0; k < 5; ++k) { hold(false, 0.45f, -0.17f, 800); hold(false, 0.70f, 0, 600); }
        check(w.stuck, "stuck: nor does a stick that keeps creeping back out");
        hold(true, 0, 0, 500);
        hold(false, 0.45f, -0.17f, 1500);
        check(!w.stuck, "stuck: back with its loose let-gos for kStuckFreeParts parts in a row it is free again");
        hold(false, -0.5f, 0.7f, 700);
        check(w.stuck, "stuck: caught in another direction counts the same");
        hold(false, 0, 0, 2000);
        check(!w.stuck, "stuck: and it comes free from there too");
        hold(true, 1, 0, 3000);
        hold(false, 1, 0, 150);
        hold(false, 0.5f, 0, 2000);
        check(!w.stuck, "stuck: a full push that springs back is not stuck");
        for (int k = 0; k < 200; ++k) hold(false, k % 4 ? 0.45f : 0.95f, 0, 50);
        check(!w.stuck, "stuck: a loose stick that jumps far out for moments is not stuck");

        // a thumb the sensor misses: the gate turns suspect 250 ms into the push
        StuckWatch m;
        bool ever = false;
        auto miss = [&](float x, double ms, bool suspect, float jitter = 0) {
            int k = 0;
            for (double end = now + ms; now < end; now += 10) m.step(false, x + (k++ / 10 % 2 ? jitter : 0), 0, l, now, suspect);
            ever = ever || m.stuck;
        };
        m.step(true, 0, 0, l, now);
        miss(0, 700, false);
        check(!ever, "stuck: back at its center it is free");
        miss(0.95f, 250, false);
        miss(0.95f, 400, true, 0.01f);
        check(m.stuck, "stuck: at the rim again with the thumb sensor off it is held first");
        miss(0.95f, 200, true, 0.01f);
        check(!m.stuck, "stuck: a reading that keeps changing for half a second is a thumb");
        miss(0.95f, 3000, true, 0.01f);
        check(!m.stuck, "stuck: and stays one");
        miss(0.95f, 700, false);
        check(m.stuck, "stuck: frozen there, so no thumb after all, it is");
        miss(0.95f, 400, true, 0.01f);
        miss(0.95f, 700, true);
        check(m.stuck, "stuck: moving for a moment only does not free it");
        m.step(true, 0, 0, l, now);
        miss(0, 2000, false);
        bool free_before = !m.stuck;
        miss(0.95f, 250, false);
        miss(0.95f, 750, true);
        miss(0.95f, 100, false);
        check(free_before && m.stuck, "stuck: from its center to the rim and frozen is caught");
        m.step(true, 0, 0, l, now);
        miss(0, 2000, false);
        miss(0.95f, 200, true, 0.01f);
        miss(0, 20, false);
        check(!m.stuck, "stuck: a short push the sensor misses leaves nothing behind");
        miss(0, 700, false);
        miss(0.95f, 200, true, 0.01f);
        m.step(true, 0.95f, 0, l, now);
        check(!m.stuck, "stuck: nor does one the sensor reads after all");
        miss(0.95f, 3000, true, 0.01f);
        check(m.stuck, "stuck: one that never came back after the let-go is caught, jitter or not");

        // the thumb gate off: games have the push already
        StuckWatch o;
        bool cut = false;
        auto open = [&](float x, double ms, double every, bool rim) {   // at the rim the gate turns suspect after 250 ms
            double from = now;
            for (double end = now + ms; now < end; now += 10) {
                o.step(false, x + ((int)((now - from) / every) % 2 ? 0.01f : 0), 0, l, now, rim && now - from >= 250, false);
                cut = cut || o.stuck;
            }
        };
        for (double every : {10.0, 250.0, 400.0, 800.0}) {
            o.step(true, 0, 0, l, now, false, false);
            open(0, 700, 1e9, false);
            open(0.95f, 3000, every, true);
            open(0, 700, 1e9, false);
            open(0.80f, 3000, every, false);
        }
        check(!cut, "stuck, gate off: a push from the center is never cut, at the rim or short of it");
        open(0.95f, 900, 1e9, true);
        check(!o.stuck, "stuck, gate off: nor while it only pauses");
        open(0.95f, 1200, 1e9, false);
        check(o.stuck, "stuck, gate off: frozen it is stuck");
        open(0.95f, 1000, 100, true);
        check(!o.stuck, "stuck, gate off: and moved again it is free");
        o.step(true, 0.95f, 0, l, now, false, false);
        open(0.95f, 700, 100, false);
        check(o.stuck, "stuck, gate off: one that never came back is caught as with the gate on");
    }

    using namespace ancfg;
    Config c = parse("[ancora]\r\nenable=1\r\n");
    check(c.tilt[0].only_stuck && c.tilt[1].only_stuck, "tilt config: only while stuck by default");
    c.tilt[0].only_stuck = false;
    check(!parse(format(c)).tilt[0].only_stuck && parse(format(c)).tilt[1].only_stuck, "tilt config: always is kept per hand");
    check(!c.tilt[1].on && c.tilt[1].dead == 5 && c.tilt[1].full == 25, "tilt config: off by default, 5 to 25 degrees");
    c.tilt[1] = {true, 3, 40};
    c = parse(format(c));
    check(c.tilt[1].on && c.tilt[1].dead == 3 && c.tilt[1].full == 40 && !c.tilt[0].on && c.tilt[0].full == 25,
          "tilt config: written and read back, each hand its own");
    c = parse("[ancora]\r\nright_tilt=1\r\nright_tilt_dead=30\r\nright_tilt_full=10\r\n");
    check(c.tilt[1].dead == 30 && c.tilt[1].full == 31, "tilt config: full is always past dead");
    c = parse("[ancora]\r\nenable=1\r\n");
    check(c.tilt[0].limit_learn && c.tilt[1].limit_learn && c.tilt[1].limit == kStuckLimitDefault,
          "tilt config: the stuck limit is learned by default, 0.70 when set");
    c.tilt[1].limit_learn = false;
    c.tilt[1].limit = 0.55f;
    c = parse(format(c));
    check(!c.tilt[1].limit_learn && std::fabs(c.tilt[1].limit - 0.55f) < 1e-6f && c.tilt[0].limit_learn,
          "tilt config: a set stuck limit is written and read back per hand");
    c = parse("[ancora]\r\nright_tilt_limit=2\r\nleft_tilt_limit=x\r\n");
    check(c.tilt[1].limit == kStuckLimitMax && c.tilt[0].limit == kStuckLimitDefault,
          "tilt config: the stuck limit is kept in its range, garbage is the default");
}

// a list of one pad, the id and the left and right stick given
PadList one_pad(const char* id, float lx, float ly, float rx, float ry, uint64_t buttons = 0) {
    PadList l;
    l.count = 1;
    std::snprintf(l.id[0], kPadIdLen, "%s", id);
    std::snprintf(l.name[0], kPadNameLen, "Test pad");
    l.read[0].connected = true;
    l.read[0].lx = lx; l.read[0].ly = ly; l.read[0].rx = rx; l.read[0].ry = ry;
    l.read[0].buttons = buttons;
    return l;
}

// the gamepad stick (ancora_pad.h): ids, the deadzone, what a hand gets, one pad stick
// per hand, the raw values of Xbox and Sony pads, and the pick by press
void test_pad() {
    check(pad_stick_parse("RIGHT") == PAD_RIGHT && pad_stick_parse("left") == PAD_LEFT && pad_stick_parse("x") == PAD_OFF &&
              std::string(pad_stick_name(PAD_RIGHT)) == "right", "pad: the stick choice reads and writes as off, left, right");
    check(pad_device_parse("XInput:2") == "xinput:2" && pad_device_parse("hid:054c:0CE6") == "hid:054c:0ce6" &&
              pad_device_parse("hid:054c:0ce6#2") == "hid:054c:0ce6#2", "pad: ids are kept in lower case");
    check(pad_device_parse("xinput:4").empty() && pad_device_parse("hid:054c:0ce").empty() && pad_device_parse("hid:054c:0ce6#1").empty() &&
              pad_device_parse("joy:054c:0ce6").empty() && pad_device_parse("hid:05zc:0ce6").empty(),
          "pad: anything else is no id, so no pad is picked");

    float x, y;
    check(!pad_map(0.15f, 0.1f, 0.1f, x, y) && x == 0 && y == 0, "pad: inside the deadzone the pad is not pushed");
    check(pad_map(0.20f, 0.6f, 0.0f, x, y) && near(x, 0.5, 1e-6) && y == 0, "pad: past it the push is rescaled, half way is half");
    check(pad_map(0.15f, 0.0f, -1.0f, x, y) && near(y, -1.0, 1e-6), "pad: the rim still gives full");
    check(pad_map(0.15f, 1.0f, 1.0f, x, y) && near(std::hypot(x, y), 1.0, 1e-6), "pad: a square pad's corner is held at full, not past it");
    check(!pad_map(0.15f, std::numeric_limits<float>::quiet_NaN(), 0, x, y), "pad: a reading that is not a number pushes nothing");

    PadList l = one_pad("xinput:0", 0.0f, 0.0f, 0.8f, 0.0f);
    PadUse u = pad_use(PAD_RIGHT, "xinput:0", 0.2f, l);
    check(u.index == 0 && u.on && near(u.x, 0.75, 1e-6), "pad: the chosen stick of the picked pad moves the hand");
    u = pad_use(PAD_LEFT, "xinput:0", 0.2f, l);
    check(u.index == 0 && !u.on, "pad: the other stick of it moves nothing");
    u = pad_use(PAD_RIGHT, "xinput:1", 0.2f, l);
    check(u.index == -1 && !u.on, "pad: another pad moves nothing, the picked one reads as not there");
    l.read[0].connected = false;
    check(!pad_use(PAD_RIGHT, "xinput:0", 0.2f, l).on, "pad: a pad that stopped answering moves nothing");
    check(pad_use(PAD_OFF, "xinput:0", 0.2f, one_pad("xinput:0", 0, 0, 1, 0)).index == -1, "pad: stick off, the pad is not even looked for");

    check(pad_taken("p", PAD_LEFT, "p", PAD_LEFT) && !pad_taken("p", PAD_LEFT, "p", PAD_RIGHT) && !pad_taken("p", PAD_LEFT, "q", PAD_LEFT) &&
              !pad_taken("p", PAD_OFF, "p", PAD_OFF), "pad: a pad stick is taken only by the same stick of the same pad");
    check(pad_first_stick(0, PAD_OFF, "p", "", PAD_OFF) == PAD_LEFT && pad_first_stick(1, PAD_OFF, "p", "", PAD_OFF) == PAD_RIGHT,
          "pad: a newly picked pad starts with the hand's own side");
    check(pad_first_stick(1, PAD_OFF, "p", "p", PAD_RIGHT) == PAD_LEFT && pad_first_stick(0, PAD_RIGHT, "p", "q", PAD_RIGHT) == PAD_RIGHT &&
              pad_first_stick(0, PAD_LEFT, "", "", PAD_OFF) == PAD_OFF,
          "pad: the other side when that one is the other hand's, a chosen stick stays, no pad no stick");

    check(pad_xinput_axis(-32768) == -1.0f && pad_xinput_axis(32767) == 1.0f && pad_xinput_axis(0) == 0.0f, "pad: XInput axes span -1..1");
    check(pad_axis(0, 0, 255) == -1.0f && pad_axis(255, 0, 255) == 1.0f && near(pad_axis(128, 0, 255), 0.0039, 1e-3) && pad_axis(5, 3, 3) == 0,
          "pad: raw axes span -1..1, an empty range gives 0");
    check(pad_sony_model(0x054C, 0x09CC) == 4 && pad_sony_model(0x054C, 0x0CE6) == 5 && pad_sony_model(0x045E, 0x0CE6) == 0,
          "pad: DualShock 4 and DualSense told by their ids");
    unsigned char r[64] = {};
    r[0] = 0x01; r[1] = 255; r[2] = 0; r[3] = 128; r[4] = 255; r[5] = 0x28; r[6] = 0x01; r[7] = 0xFD;
    PadReading p;
    check(pad_parse_sony(4, r, 64, 64, p) && p.connected && p.lx == 1.0f && p.ly == 1.0f && p.ry == -1.0f &&
              p.buttons == (pad_bit(PB_SOUTH) | pad_bit(PB_L1) | pad_bit(PB_HOME)),
          "pad: a DualShock 4 USB report: sticks with y up, the d-pad left released, its buttons, the counter left out",
          "buttons %llx", (unsigned long long)p.buttons);
    r[5] = 0x04; r[6] = 0; r[7] = 0; r[8] = 102; r[9] = 255;
    check(pad_parse_sony(4, r, 64, 64, p) && near(p.lt, 0.4, 1e-6) && p.rt == 1.0f && p.buttons == (pad_bit(PB_DOWN) | pad_bit(PB_R2)),
          "pad: the triggers read 0..1 and count as buttons past half, d-pad down is not square");
    unsigned char bt[78] = {};
    bt[0] = 0x31; bt[2] = 0; bt[3] = 255; bt[9] = 0x08; bt[10] = 0x02;
    check(pad_parse_sony(5, bt, 78, 78, p) && p.lx == -1.0f && p.ly == -1.0f && p.buttons == pad_bit(PB_R1) && p.lt == 0,
          "pad: a DualSense Bluetooth report 0x31: its sticks and buttons by their own offsets");
    unsigned char ds[64] = {};
    ds[0] = 0x01; ds[3] = 255; ds[8] = 0x08; ds[9] = 0x10;
    check(pad_parse_sony(5, ds, 64, 64, p) && p.rx == 1.0f && p.buttons == pad_bit(PB_SELECT) && p.lt == 0, "pad: a DualSense USB report has its buttons from byte 8");
    check(!pad_parse_sony(4, bt, 78, 78, p) && !pad_parse_sony(5, r, 5, 64, p), "pad: a report of another layout or too short is not read");

    check(pad_xinput_buttons(0x1000 | 0x0200 | 0x0002, 200, 100) == (pad_bit(PB_SOUTH) | pad_bit(PB_R1) | pad_bit(PB_DOWN) | pad_bit(PB_L2)),
          "pad: an Xbox pad's buttons go to the same places");
    check(pad_dpad(1) == (pad_bit(PB_UP) | pad_bit(PB_RIGHT)) && pad_dpad(7) == (pad_bit(PB_UP) | pad_bit(PB_LEFT)) && !pad_dpad(8),
          "pad: a diagonal of the d-pad is two directions, let go is none");

    // the buttons that press the controller's
    PadButtons m = pad_buttons_parse(0, "Trigger:R2, grip:l1,menu:home,a:south,x:b12,y:nope");
    check(m.b[PC_TRIGGER] == PB_R2 && m.b[PC_GRIP] == PB_L1 && m.b[PC_MENU] == PB_HOME && m.b[PC_LOWER] == PB_GENERIC + 11 &&
              m.b[PC_UPPER] == PB_NONE && pad_buttons_format(0, m) == "x:b12,trigger:r2,grip:l1,menu:home",
          "buttons: ancora.ini's list reads and writes, what it does not know is left out", "%s", pad_buttons_format(0, m).c_str());
    check(!pad_buttons_parse(1, "menu:home,x:south").any() && !pad_buttons_parse(0, "").any(), "buttons: the right controller has no menu button");
    check(pad_buttons_format(1, pad_buttons_parse(1, "hold:r3,a:south")) == "a:south,hold:r3" && pad_buttons_parse(0, "hold:l3").b[PC_HOLD] == PB_L3,
          "buttons: both hands have one to hold the mirrored position");
    PadPresses pr;
    PadReading q;
    q.connected = true;
    q.buttons = pad_bit(PB_L1);
    check(!pr.step(m, &q) && !pr.down[PC_GRIP], "buttons: one held when it is mapped does not press");
    q.buttons = 0;
    pr.step(m, &q);
    q.buttons = pad_bit(PB_L1);
    q.rt = 0.3f;
    check(pr.step(m, &q) == (1u << PC_GRIP | 1u << PC_TRIGGER) && pr.down[PC_GRIP] && pr.value[PC_GRIP] == 1 && !pr.down[PC_TRIGGER] &&
              pr.value[PC_TRIGGER] == 0.3f, "buttons: let go and pressed again it does, a pad trigger gives how far it is pulled");
    {
        // a worn pad trigger that rests a little pulled
        PadPresses wp;
        PadReading wr;
        wr.connected = true;
        wr.rt = 30 / 255.0f;
        wp.step(m, &wr);
        bool idle = wp.value[PC_TRIGGER] == 0;
        wr.rt = 1.0f;
        wr.buttons = pad_bit(PB_R2);
        wp.step(m, &wr);
        check(idle && wp.down[PC_TRIGGER] && wp.value[PC_TRIGGER] == 1.0f, "buttons: a pad trigger that rests a little in reads 0 and still works");
    }
    check(pr.step(m, nullptr) && !pr.down[PC_GRIP] && pr.value[PC_TRIGGER] == 0 && !pr.step(m, &q), "buttons: a pad that goes away lets go of everything");
    PadButtonPick bp;
    q.buttons = pad_bit(PB_SOUTH);
    bp.start(1000);
    check(bp.step(&q, 1010) == PB_NONE && bp.step(&q, 1020) == PB_NONE, "buttons: one held when the pick starts does not count");
    q.buttons |= pad_bit(PB_UP);
    check(bp.step(&q, 1030) == PB_UP && !bp.on, "buttons: the next one pressed is picked");
    bp.start(2000);
    check(bp.step(nullptr, 12000) == PB_NONE && !bp.on, "buttons: the pick ends after 10 seconds");

    // the pick by press
    PadList a = one_pad("xinput:0", 0, 0, 0, 0, 0x1);
    PadPick pick;
    pick.start(a, 1000);
    check(pick.listening() && pick.step(a, 1100) == -1 && pick.seconds_left(1100) == 10,
          "pick: a button held when the pick starts does not count");
    a.read[0].buttons = 0;
    pick.step(a, 1200);
    a.read[0].buttons = 0x1;
    check(pick.step(a, 1300) == 0 && !pick.listening(), "pick: let go and pressed again, it picks the pad");
    PadList b = one_pad("hid:054c:0ce6", 0, 0, 0, 0, 0x100);
    pick.start(a, 2000);
    PadList both = a;
    both.count = 2;
    std::memcpy(both.id[1], b.id[0], kPadIdLen);
    both.read[1] = b.read[0];
    check(pick.step(both, 2100) == 1, "pick: a pad that shows up during the pick counts the button that woke it");
    pick.start(a, 3000);
    check(pick.step(a, 13000) == -1 && !pick.listening() && pick.seconds_left(13000) == 0, "pick: it ends after 10 seconds without a press");
    PadList moved = both;   // the same pads listed the other way round
    std::memcpy(moved.id[0], both.id[1], kPadIdLen); moved.read[0] = both.read[1];
    std::memcpy(moved.id[1], both.id[0], kPadIdLen); moved.read[1] = both.read[0];
    pick.start(both, 4000);
    check(pick.step(moved, 4100) == -1, "pick: a rescan that reorders the list does not count held buttons as new");

    PadList c = l;
    check(c.same_pads(l) && l.find("xinput:0") == 0 && l.find("") == -1 && l.find("hid:0000:0000") == -1,
          "pad: lists compare by their pads, a pad is found by its id");
}

void test_pad_config() {
    using namespace ancfg;
    Config c = parse("[ancora]\r\nleft_pad=right\r\nleft_pad_device=XINPUT:1\r\nright_pad=left\r\nright_pad_device=bad\r\npad_deadzone=0.9\r\n");
    check(c.hand[0].pad == PAD_RIGHT && c.hand[0].pad_device == "xinput:1" && c.hand[1].pad == PAD_LEFT && c.hand[1].pad_device.empty() &&
              c.pad_deadzone == 0.5f, "pad config: read per hand, a bad id is none, the deadzone held at 0.50");
    check(parse("[ancora]\r\n").pad_deadzone == 0.15f && parse("[ancora]\r\npad_deadzone=x\r\n").pad_deadzone == 0.15f &&
              parse("[ancora]\r\npad_deadzone=-1\r\n").pad_deadzone == 0.0f, "pad config: the deadzone defaults to 0.15, below 0 is 0");
    Config w;
    w.hand[1].pad = PAD_LEFT;
    w.hand[1].pad_device = "hid:054c:0ce6#2";
    w.pad_deadzone = 0.3f;
    Config back = parse(format(w));
    check(back.hand[1].pad == PAD_LEFT && back.hand[1].pad_device == "hid:054c:0ce6#2" && near(back.pad_deadzone, 0.3, 1e-6),
          "pad config: written and read back");
    bool listed = false;
    for (auto& kv : profile_values(w)) listed |= kv.first.find("pad") != std::string::npos && kv.first.find("_pad_buttons") == std::string::npos;
    std::string got = add_missing("[ancora]\r\nenable=1\r\n");
    check(!listed && get(got, "left_pad") == "off" && get(got, "pad_deadzone") == "0.15",
          "pad config: not part of profiles, an older ini gets the keys with their defaults");

    // the buttons are: each profile has its own, the pad stays the one picked
    w.hand[0].pad_device = "hid:054c:0ce6";
    w.hand[0].pad_buttons = pad_buttons_parse(0, "x:south,menu:home");
    std::string t = profile_save(format(w), "One");
    t = profile_save(set(set(t, "left_pad_buttons", ""), "right_pad_buttons", "grip:r1"), "Two");
    t = set(t, "left_pad_device", "xinput:0");
    std::string one = profile_load(t, "One"), two = profile_load(one, "Two");
    check(get(one, "left_pad_buttons") == "x:south,menu:home" && get(one, "right_pad_buttons").empty() && profile_matches(one, "One") &&
              get(two, "left_pad_buttons").empty() && get(two, "right_pad_buttons") == "grip:r1",
          "pad config: each profile loads its own buttons, none too");
    check(get(one, "left_pad_device") == "xinput:0", "pad config: loading a profile keeps the pad picked");
    std::string old = "[ancora]\r\nleft_pad_buttons=x:south\r\nprofile=Old\r\n[profile Old]\r\nleft_deadzone=0.00\r\n";
    check(get(profile_load(old, "Old"), "left_pad_buttons") == "x:south" && !profile_matches(old, "Old") &&
              profile_matches(profile_save(old, "Old"), "Old") && profile_matches(set(old, "left_pad_buttons", ""), "Old"),
          "pad config: a profile from before the buttons leaves them alone and shows as changed until saved again");
}

// playing with one controller (ancora_twin.h): the mirrored pose
void test_twin() {
    auto turn = [](double deg) { TwinPose t; t.q[0] = std::cos(rad((float)deg) / 2); t.q[2] = std::sin(rad((float)deg) / 2); return t; };
    auto same = [](const double* a, const double* b, int n) { for (int k = 0; k < n; ++k) if (std::fabs(a[k] - b[k]) > 1e-6) return false; return true; };
    TwinPose hmd;
    hmd.p[0] = 1; hmd.p[1] = 1.7; hmd.p[2] = 2;
    TwinHead h;
    twin_head(h, hmd);
    TwinPose c = turn(-30);   // 0.3 right of the headset, turned 30 degrees to the right
    c.p[0] = 1.3; c.p[1] = 1.2; c.p[2] = 1.6;
    const TwinHead h0 = h;
    TwinPose m = twin_mirror(h, c), left = turn(30);
    const double want[3] = {0.7, 1.2, 1.6};
    check(h.ok && same(m.p, want, 3) && same(m.q, left.q, 4), "one controller: right of the headset becomes left of it, turned the other way");
    TwinPose back = twin_mirror(h, m);
    check(same(back.p, c.p, 3) && same(back.q, c.q, 4), "one controller: mirrored twice it is the same pose");
    // the same scene with the player turned by 90 degrees gives the same result, turned
    TwinPose room = turn(90);
    TwinHead h2;
    twin_head(h2, twin_chain(room, hmd));
    TwinPose m2 = twin_mirror(h2, twin_chain(room, c)), want2 = twin_chain(room, m);
    check(same(m2.p, want2.p, 3) && same(m2.q, want2.q, 4), "one controller: it starts out the way the headset faces, not the room");
    TwinPose nod;             // looking straight down
    nod.q[0] = std::cos(rad(-90) / 2); nod.q[1] = std::sin(rad(-90) / 2);
    double look = h2.look;
    twin_head(h2, nod);
    check(h2.look == look, "one controller: looking straight down keeps the last direction");
    const double v[3] = {1, 2, 3}, mv[3] = {-1, 2, 3}, mw[3] = {1, -2, -3};
    double o[3], w[3];
    twin_mirror_vector(h, v, o);
    twin_flip(v, true, w);
    check(same(o, mv, 3) && same(w, mw, 3), "one controller: speed is mirrored, spin turns the other way");
    // a controller whose tracked point is not its origin: mirrored in parts or whole is the same
    TwinPose grip = turn(40);
    grip.p[0] = 0.02; grip.p[2] = -0.1;
    TwinPose parts = twin_chain(twin_mirror(h, c), twin_flip(grip)), whole = twin_mirror(h, twin_chain(c, grip));
    check(same(parts.p, whole.p, 3) && same(parts.q, whole.q, 4), "one controller: mirrored in parts it is the same pose");
    // seconds at 100 poses each, the head and the body turned by these degrees
    auto play = [&](TwinHead& b, double head, double body, double seconds) {
        TwinPose at = turn(head);   // the head turns on the neck at h0.p
        double n[3];
        twin_rotate(at.q, kTwinNeck, n);
        for (int k = 0; k < 3; ++k) at.p[k] = h0.p[k] - n[k];
        TwinPose hand = turn(body);
        const double reach[3] = {-0.2, -0.4, -0.35};
        twin_rotate(hand.q, reach, hand.p);
        for (int k = 0; k < 3; ++k) hand.p[k] += h0.p[k];
        for (int i = 0; i < (int)(seconds * 100 + 0.5); ++i) { twin_head(b, at); twin_body(b, hand.p, 0.01); }
        return twin_mirror(b, hand);
    };
    auto moved = [](const TwinPose& a, const TwinPose& b) { return std::hypot(a.p[0] - b.p[0], a.p[2] - b.p[2]); };
    TwinHead b = h0;
    twin_body_start(b);
    TwinPose still = play(b, 0, 0, 60);
    double worst = 0;
    for (int d = 0; d <= 30; ++d) worst = std::fmax(worst, moved(still, play(b, d, 0, 0.01)));
    worst = std::fmax(worst, moved(still, play(b, 30, 0, 0.7)));
    for (int d = 30; d >= 0; --d) worst = std::fmax(worst, moved(still, play(b, d, 0, 0.01)));
    check(worst < 0.03, "one controller: a look to the side leaves the mirrored hand where it is");
    TwinPose turned = still;
    for (int d = 0; d <= 180; ++d) turned = play(b, d, d, 0.01);
    check(std::fabs(twin_wrap(b.yaw - rad(180))) < 0.05, "one controller: it turns with the body at once");
    play(b, 180 + 120, 180, 0.01);
    check(std::fabs(twin_wrap(b.look - b.yaw)) < kTwinTwist + 1e-6, "one controller: the head is never further off than it can turn");
    play(b, 180 + 40, 180, 120);
    check(std::fabs(twin_wrap(b.look - b.yaw)) < 0.02, "one controller: in the end the body faces where the head does");
    ancfg::Config cfg = ancfg::parse("[ancora]\r\none_controller=1\r\n");
    check(cfg.one_controller && ancfg::parse(ancfg::format(cfg)).one_controller && !ancfg::parse("[ancora]\r\n").one_controller,
          "one controller: the setting is written and read, off by default");
}

// one rule's section with these keys; mode and when may be left out ("")
std::string rule_text(const std::string& name, const char* when, const char* mode, const char* what) {
    std::string s = "[rule " + name + "]\r\n";
    if (*when) s += std::string("when=") + when + "\r\n";
    if (*mode) s += std::string("mode=") + mode + "\r\n";
    return s + "do=" + what + "\r\n";
}

// a player: rules, inputs and a clock
struct RulePlay {
    RuleEngine e;
    RuleInputs in;
    RuleOutputs out;
    double now = 0;
    std::vector<std::string> wrong;
    RulePlay(const std::string& text) {
        load(text);
        in.hand[0].there = in.hand[1].there = in.pad.connected = true;
        step();
    }
    void load(const std::string& text) { wrong.clear(); e.load(rules_parse("[ancora]\r\n" + text, wrong)); }
    void step(double ms = 10) { now += ms; out = e.step(in, now); }
    float& of(int hand, int c) { return in.hand[hand].v[c]; }
    // what games get
    float get(int hand, int c) const { return out.hand[hand].set[c] ? out.hand[hand].v[c] : in.hand[hand].v[c]; }
    bool untouched() const {
        for (auto& h : out.hand) for (bool s : h.set) if (s) return false;
        return true;
    }
};

void test_rules_text() {
    std::vector<std::string> wrong;
    auto why = [&](const std::string& section) {
        wrong.clear();
        size_t n = rules_parse(section, wrong).size();
        return n || wrong.size() != 1 ? std::string("accepted") : wrong[0];
    };
    std::vector<Rule> r = rules_parse("[ancora]\nenable=1\nleft=1\n[RULE Grip Lock]\nON=1\nWhen = Right.B + left.GRIP\nMODE=Toggle\n"
                                      "do= left.grip = 1 ,right.b=0, right.stick.x+=-pad.lx\n[profile A]\nleft=0\n[rule two]\non=0\nmode=always\ndo=left.trigger=pad.r2", wrong);
    check(wrong.empty() && r.size() == 2 && r[0].name == "Grip Lock" && r[0].on && r[0].mode == RULE_TOGGLE && r[0].when.size() == 2 && r[0].sets.size() == 3,
          "rules: read from their sections, in any case and spacing, beside [ancora] and profiles");
    check(r.size() == 2 && r[0].sets[2].add && r[0].sets[2].id == RC_X && r[0].sets[2].from.device == RD_PAD && r[0].sets[2].from.k == -1 && !r[1].on &&
              r[1].mode == RULE_ALWAYS, "rules: += , a turned around stick, off and always are read");
    // each of these leaves the whole rule out and says why
    const char* const bad[][2] = {
        {"when=left.q\ndo=left.x=1", "left.q"},          {"when=left.a\ndo=left.x=1", "left.a"},
        {"when=right.menu\ndo=left.x=1", "right.menu"},  {"when=left.x\ndo=pad.south=1", "only be read"},
        {"when=left.x\ndo=left.y=2", "out of range"},    {"when=left.x\ndo=left.y=-1", "out of range"},
        {"when=left.x\ndo=left.y", "has no ="},          {"when=left.x\ndo=left.y=1,", "has no ="},
        {"when=left.x\ndo=left.y=1x", "1x"},             {"when=left.x\ndo=left.y=", "nothing is called \"\""},
        {"when=left.x", "do is missing"},                {"do=left.x=1", "when is missing"},
        {"when=left.x\nmode=turbo\ndo=left.y=1", "turbo"}, {"when=left.x\nmode=always\ndo=left.y=1", "takes no when"},
        {"when=left.x\nmod=toggle\ndo=left.y=1", "\"mod\""}, {"on=yes\nwhen=left.x\ndo=left.y=1", "0 or 1"},
        {"when=-left.x\ndo=left.y=1", "- side"},         {"when=left.x+\ndo=left.y=1", "nothing is called \"\""},
        {"when=left.hold\ndo=left.y=1", "left.hold"},    {"when=left.x\ndo=left.stick.x=nan", "nan"},
        {"when=pad.b33\ndo=left.y=1", "pad.b33"},        {"when=left.x\ndo=left.stick.y=1.1", "out of range"},
        {"when=left.x\nhide=yes\ndo=left.y=1", "hide is 0 or 1"}, {"mode=always\nhide=1\ndo=left.y=1", "no buttons to hide"},
        {"when=left.x\nmode=long\nafter_ms=49\ndo=left.y=1", "after_ms is"}, {"when=left.x\nmode=long\nafter_ms=0.4\ndo=left.y=1", "after_ms is"},
        {"when=left.x\nmode=long\nafter_ms=\ndo=left.y=1", "after_ms is"}, {"when=left.x\nmode=long\nafter_ms=10001\ndo=left.y=1", "after_ms is"}};
    bool ok = true;
    std::string got;
    for (auto& b : bad) {
        std::string w = why(std::string("[rule t]\n") + b[0]);
        if (w.find("rule t left out: ") != 0 || w.find(b[1]) == std::string::npos) { ok = false; got += std::string(b[0]) + " -> " + w + "; "; }
    }
    check(ok, "rules: one with a mistake is left out whole, with the reason", "%s", got.c_str());
    check(why("[rule ]\nwhen=left.x\ndo=left.y=1").find("name") != std::string::npos, "rules: one without a name is left out");
    std::string many;
    for (int k = 0; k < 33; ++k) many += rule_text("r" + std::to_string(k), "left.x", "", "left.y=1");
    wrong.clear();
    check(rules_parse(many, wrong).size() == 32 && wrong.size() == 1, "rules: 32 at most, the rest is said");
    wrong.clear();
    r = rules_parse(rule_text("One", "left.x", "", "left.y=1") + rule_text("one", "left.y", "", "left.x=1"), wrong);
    check(r.size() == 1 && r[0].when[0].id == PC_LOWER && wrong.size() == 1, "rules: of two with one name the first counts");
    std::string names;
    for (int i = 0; i < 2; ++i)
        for (const char* n : {"x", "y", "a", "b", "menu", "trigger", "grip", "stick", "stick.x", "stick.y"}) {
            int d, id;
            if (rule_control_parse(std::string(i ? "right." : "left.") + n, d, id)) names += std::string(i ? "R" : "L") + n + " ";
        }
    check(names == "Lx Ly Lmenu Ltrigger Lgrip Lstick Lstick.x Lstick.y Ra Rb Rtrigger Rgrip Rstick Rstick.x Rstick.y ", "rules: the names of each controller",
          "%s", names.c_str());
    // the example ancora.ini shows works as it is
    std::string def = ancfg::format(ancfg::Config{}), example;
    size_t at = def.find(";   [rule ");
    while (at != std::string::npos && def.compare(at, 4, ";   ") == 0) {
        size_t e = def.find("\r\n", at);
        example += def.substr(at + 4, e - at - 4) + "\r\n";
        at = e + 2;
    }
    wrong.clear();
    r = rules_parse(def + example, wrong);
    check(r.size() == 1 && wrong.empty() && r[0].mode == RULE_TOGGLE && rules_parse(def, wrong).empty(), "rules: the example in ancora.ini works, and is only an example there");
    // the panel's changes to the file leave the rules alone
    std::string with = ancfg::profile_save(def + example, "Mine");
    with = ancfg::profile_load(ancfg::set(ancfg::add_missing(with), "left", "0"), "Mine");
    wrong.clear();
    r = rules_parse(ancfg::profile_delete(with, "Mine"), wrong);
    check(r.size() == 1 && r[0].name == "Grip lock" && r[0].sets.size() == 1 && r[0].hide && wrong.empty(), "rules: saving, loading and deleting a profile keeps them");
}

// what the panel's Rules page does to ancora.ini
void test_rules_write() {
    auto same = [](const Rule& a, const Rule& b) { return a.name == b.name && a.on == b.on && rule_values(a) == rule_values(b); };
    std::vector<std::string> wrong;
    // every control, value and mode comes back as it was written
    bool ok = true;
    std::string got;
    for (int m = 0; m < RULE_MODES; ++m) {
        std::vector<RuleTerm> all;
        for (int i = 0; i < 2; ++i) for (int c = 0; c < RC_COUNT; ++c) if (c >= RC_X || (c != PC_HOLD && c < pad_controls(i))) all.push_back({i, c, 1});
        for (int c = PB_NONE + 1; c < PB_END; ++c) { int d, id; if (rule_control_parse(rule_control_name(RD_PAD, c), d, id)) all.push_back({RD_PAD, c, 1}); }
        for (int c = RP_LX; c <= RP_RY; ++c) all.push_back({RD_PAD, c, -1});
        for (const RuleTerm& from : all) for (float k : {0.0f, 0.5f, 1.0f, 0.3333f}) {
            Rule r;
            r.name = "All of it"; r.mode = m; r.on = m % 2 == 0; r.hide = m != RULE_ALWAYS;
            if (m != RULE_ALWAYS) r.when = {from, {1, PC_GRIP, 1}};
            RuleSet a, b;
            a.hand = 1; a.id = RC_Y; a.add = true; a.from = from;
            b.id = PC_TRIGGER; b.from.k = k;
            r.sets = {a, b};
            std::vector<Rule> back = rules_read(rule_append("[ancora]\r\nleft=1", r));
            if (back.size() != 1 || !back[0].wrong.empty() || !same(back[0], r) || std::fabs(back[0].sets[1].from.k - k) > 1e-6f) { ok = false; got = rule_term_format(from); }
        }
    }
    check(ok, "rules: every control, number and mode is read back as it was written", "%s", got.c_str());
    const std::string a = "[ancora]\r\nleft=1\r\n\r\n[rule One]\r\n; mine\r\nWhen = left.x\r\ndo=left.y=1\r\non=1\r\non=0\r\n; about two\r\n[rule Two]\r\nwhen=left.y\r\ndo=left.x=1\r\n[profile P]\r\nleft=0\r\n";
    std::vector<Rule> l = rules_read(a);
    Rule r = l[0];
    r.name = "Uno"; r.on = true; r.mode = RULE_TAP;
    std::string b = rule_put(a, 0, r);
    std::vector<Rule> n = rules_read(b);
    check(n.size() == 2 && same(n[0], r) && same(n[1], l[1]) && b.find("; mine\r\n") != std::string::npos && b.find("; about two\r\n[rule Two]") != std::string::npos &&
              b.find("on=1") == b.rfind("on=1") && b.find("[profile P]\r\nleft=0") != std::string::npos,
          "rules: one changed keeps its comments, the other rules and the profiles", "%s", b.c_str());
    check(rule_put(b, 0, r) == b && rule_put(a, 2, r) == a && rule_delete(a, 2) == a, "rules: written again nothing changes, one that is not there neither");
    b = rule_delete(a, 0);
    n = rules_read(b);
    check(n.size() == 1 && same(n[0], l[1]) && b.find("; about two\r\n[rule Two]") != std::string::npos && b.find("[ancora]\r\nleft=1\r\n") == 0 && b.find("mine") == std::string::npos,
          "rules: one deleted, the comment above the next one stays", "%s", b.c_str());
    const std::string unix = "[ancora]\nleft=1\n[rule One]\nwhen=left.x\ndo=left.y=1";
    b = rule_append(rule_put(unix, 0, r), l[1]);
    check(b.find('\r') == std::string::npos && rules_parse(b, wrong).size() == 2 && wrong.empty(), "rules: a file with \\n line ends keeps them", "%s", b.c_str());
}

// after_ms: how long a long press is, and how short a tap
void test_rules_after() {
    // when A is first pressed after X went down for held ms, and whether it is after X is let go
    auto play = [](const char* mode, const std::string& after, int held, bool& late) {
        RulePlay p(rule_text("t", "left.x", mode, "right.a=1") + after);
        int first = -1;
        for (int t = 0; t < held + 200; t += 10) { p.of(0, PC_LOWER) = (float)(t < held); p.step(); if (first < 0 && p.get(1, PC_LOWER) == 1) { first = t; late = t >= held; } }
        return first;
    };
    bool l = true, t = false;
    check(play("long", "", 2000, l) == 400 && !l, "rules: without after_ms a long press takes 0.4 s");
    check(play("long", "after_ms=1500\r\n", 2000, l) == 1500 && !l && play("long", "after_ms=1500\r\n", 1400, l) == -1 && play("long", "after_ms=100\r\n", 200, l) == 100,
          "rules: after_ms says how long a long press takes");
    check(play("tap", "after_ms=1500\r\n", 1400, t) == 1400 && t && play("tap", "after_ms=1500\r\n", 1600, t) == -1 && play("tap", "after_ms=100\r\n", 200, t) == -1,
          "rules: after_ms says until when a press is a tap");
    // the time stays in the file while another mode does not use it
    std::string a = "[rule t]\r\nwhen=left.x\r\nmode=long\r\nafter_ms=700\r\ndo=left.y=1\r\n";
    Rule r = rules_read(a)[0];
    r.mode = RULE_HOLD;
    a = rule_put(a, 0, r);
    r = rules_read(a)[0];
    bool kept = r.mode == RULE_HOLD && r.after_ms == 700;
    r.mode = RULE_TAP;
    r = rules_read(rule_put(a, 0, r))[0];
    check(kept && r.mode == RULE_TAP && r.after_ms == 700, "rules: a mode without a time keeps the time for later", "%s", a.c_str());
}

// hide=1: games do not get the buttons that start a rule
void test_rules_hide() {
    const std::string hide = "hide=1\r\n";
    {
        RulePlay p(rule_text("lock", "right.b", "toggle", "left.grip=1") + hide);
        bool seen = false;
        float grip[4];
        for (int k = 0; k < 4; ++k) { p.of(1, PC_UPPER) = (float)(k % 2 == 0); p.step(); seen |= p.get(1, PC_UPPER) != 0; grip[k] = p.get(0, PC_GRIP); }
        check(!seen && grip[0] == 1 && grip[1] == 1 && grip[2] == 0 && grip[3] == 0, "rules: hide keeps both presses of a toggle from games");
        p.in.hand[0].there = false;
        p.of(1, PC_UPPER) = 1; p.step();
        check(p.get(1, PC_UPPER) == 1, "rules: with the other controller off the rule does nothing, so B is B");
    }
    for (const char* mode : {"tap", "long"}) {
        RulePlay p(rule_text("t", "left.x", mode, "right.a=1") + hide);
        bool seen = false, a = false;
        for (int k = 0; k < 60; ++k) { p.of(0, PC_LOWER) = (float)(k < 5 || (k > 9 && k < 58)); p.step(); seen |= p.get(0, PC_LOWER) != 0; a |= p.get(1, PC_LOWER) == 1; }
        check(!seen && a, "rules: hide with a short and a long press", "%s", mode);
    }
    {
        RulePlay p(rule_text("chord", "left.grip+left.x", "", "right.a=1") + hide);
        p.of(0, PC_GRIP) = 1; p.step();
        bool own = p.get(0, PC_GRIP) == 1;
        p.of(0, PC_LOWER) = 1; p.step();
        bool both = p.get(0, PC_GRIP) == 0 && p.get(0, PC_LOWER) == 0 && p.get(1, PC_LOWER) == 1;
        p.of(0, PC_GRIP) = 0; p.step();
        bool tail = p.get(0, PC_LOWER) == 0 && p.get(1, PC_LOWER) == 0;
        p.of(0, PC_LOWER) = 0; p.step();
        p.of(0, PC_LOWER) = 1; p.step();
        check(own && both && tail && p.get(0, PC_LOWER) == 1, "rules: of two buttons each works alone, held together both are hidden until both are let go");
    }
    {
        RulePlay p(rule_text("a", "left.x", "", "left.x=1") + hide + rule_text("b", "left.y", "", "right.a=1") + hide + rule_text("c", "left.y", "", "left.y=0.5"));
        p.of(0, PC_LOWER) = p.of(0, PC_UPPER) = 1; p.step();
        check(p.get(0, PC_LOWER) == 1 && p.get(0, PC_UPPER) == 0.5f, "rules: what a rule presses counts more than hide");
    }
    {
        RulePlay p(rule_text("s", "left.stick.y+pad.south", "", "right.a=1") + hide + rule_text("o", "left.x", "", "right.b=1") + hide + "on=0\r\n");
        p.of(0, RC_Y) = 1; p.of(0, PC_LOWER) = 1; p.in.pad.buttons = pad_bit(PB_SOUTH); p.step();
        check(p.get(1, PC_LOWER) == 1 && p.get(0, RC_Y) == 1 && p.get(0, PC_LOWER) == 1, "rules: a stick is never hidden, and a rule that is off hides nothing");
    }
}

void test_rules() {
    {
        RulePlay p(rule_text("chord", "left.grip+left.x", "", "right.a=1, left.x=0"));
        p.of(0, PC_LOWER) = 1; p.step();
        check(p.untouched(), "rules: half of a chord does nothing");
        p.of(0, PC_GRIP) = 0.6f; p.step();
        check(p.get(1, PC_LOWER) == 1 && p.get(0, PC_LOWER) == 0 && p.get(0, PC_GRIP) == 0.6f, "rules: held, it presses A and keeps X from games");
        p.of(0, PC_GRIP) = 0.45f; p.step();
        check(p.get(1, PC_LOWER) == 1, "rules: a grip that wavers around half stays held");
        p.of(0, PC_GRIP) = 0.3f; p.step();
        check(p.untouched(), "rules: let go, everything is as before");
        p.of(0, PC_GRIP) = 0.45f; p.step();
        check(p.untouched(), "rules: and it takes half to hold it again");
    }
    {
        RulePlay p(rule_text("lock", "right.b", "toggle", "left.grip=1, right.b=0"));
        p.of(1, PC_UPPER) = 1; p.step();
        bool first = p.get(0, PC_GRIP) == 1 && p.get(1, PC_UPPER) == 0;
        p.of(1, PC_UPPER) = 0; p.step(5000);
        bool stays = p.get(0, PC_GRIP) == 1;
        p.load(rule_text("other", "left.x", "", "left.y=1") + rule_text("lock", "right.b", "toggle", "left.grip=1, right.b=0")); p.step();
        check(first && stays && p.get(0, PC_GRIP) == 1, "rules: a toggle stays on after its button, and when ancora.ini is read again");
        p.of(1, PC_UPPER) = 1; p.step();
        check(p.get(0, PC_GRIP) == 0, "rules: pressed again, it is off");
        p.of(1, PC_UPPER) = 0; p.step();
        p.of(1, PC_UPPER) = 1; p.step();
        p.load(rule_text("lock", "right.b", "toggle", "left.trigger=1")); p.step();
        check(p.untouched(), "rules: a changed rule starts over, its button held does not count");
        p.of(1, PC_UPPER) = 0; p.step();
        p.of(1, PC_UPPER) = 1; p.step();
        check(p.get(0, PC_TRIGGER) == 1, "rules: until it was let go");
        p.in.hand[0].there = false; p.step();
        p.in.hand[0].there = true; p.step();
        check(p.untouched(), "rules: a controller that goes away ends the toggle for good");
    }
    {
        RulePlay p(rule_text("tap", "left.x", "tap", "right.a=1") + rule_text("long", "left.x", "long", "right.b=1") + rule_text("hide", "left.x", "", "left.x=0"));
        p.of(0, PC_LOWER) = 1; p.step(); p.step(200);
        bool quiet = !p.get(1, PC_LOWER) && !p.get(1, PC_UPPER) && !p.get(0, PC_LOWER);
        p.of(0, PC_LOWER) = 0; p.step();
        bool a = p.get(1, PC_LOWER) == 1 && !p.get(1, PC_UPPER);
        p.step(50);
        bool still = p.get(1, PC_LOWER) == 1;
        p.step(20);
        check(quiet && a && still && p.untouched(), "rules: a tap presses A for a moment once the button is let go");
        p.of(0, PC_LOWER) = 1; p.step(); p.step(399);
        bool before = p.get(1, PC_UPPER) == 1;
        p.step(1);
        bool b = p.get(1, PC_UPPER) == 1;
        p.step(3000);
        b = b && p.get(1, PC_UPPER) == 1;
        p.of(0, PC_LOWER) = 0; p.step();
        check(!before && b && p.untouched(), "rules: held for 0.4 s the same button presses B instead, and no A after it");
    }
    {
        RulePlay p(rule_text("swap", "", "always", "left.stick.x=right.stick.x, left.stick.y=right.stick.y, right.stick.x=left.stick.x, right.stick.y=left.stick.y"));
        p.of(0, RC_X) = 0.3f; p.of(0, RC_Y) = -0.8f; p.of(1, RC_X) = -0.5f; p.of(1, RC_Y) = 0.1f;
        p.step(); p.step();
        check(p.get(0, RC_X) == -0.5f && p.get(0, RC_Y) == 0.1f && p.get(1, RC_X) == 0.3f && p.get(1, RC_Y) == -0.8f, "rules: two sticks swap, and do not feed each other");
        p.in.hand[1].there = false; p.step();
        check(p.untouched(), "rules: with one of them away the other keeps its own stick");
    }
    {
        RulePlay p(rule_text("walk", "left.stick", "toggle", "left.stick.y=1"));
        p.of(0, PC_STICK) = 1; p.step();
        p.of(0, PC_STICK) = 0; p.of(0, RC_X) = 1; p.step();
        check(near(p.get(0, RC_X), 0.70711, 1e-4) && near(p.get(0, RC_Y), 0.70711, 1e-4), "rules: a held stick goes no further than its rim", "%.3f %.3f",
              p.get(0, RC_X), p.get(0, RC_Y));
    }
    {
        RulePlay p(rule_text("pad", "", "always", "left.trigger+=pad.l2, right.trigger=pad.r2, right.stick.x+=pad.rx, right.stick.y=-right.stick.y, left.x+=pad.south"));
        p.in.pad.lt = 0.3f; p.in.pad.rt = 0.05f; p.in.pad.rx = 0.5f; p.in.pad.buttons = pad_bit(PB_SOUTH);
        p.of(0, PC_TRIGGER) = 0.2f; p.of(1, PC_TRIGGER) = 0.9f; p.of(1, RC_X) = 0.25f; p.of(1, RC_Y) = 0.5f;
        p.step();
        check(near(p.get(0, PC_TRIGGER), 0.3, 1e-6) && p.get(0, PC_LOWER) == 1, "rules: += presses as far as the one pulled further");
        check(p.get(1, PC_TRIGGER) == 0, "rules: = leaves the controller's own out, and a pad trigger at rest reads 0");
        check(near(p.get(1, RC_X), 0.75, 1e-6) && p.get(1, RC_Y) == -0.5f, "rules: sticks add up, and turn around");
        p.of(0, PC_TRIGGER) = 0.8f; p.step();
        check(near(p.get(0, PC_TRIGGER), 0.8, 1e-6), "rules: and the other way round");
        p.in.pad = PadReading{}; p.step();
        check(!p.out.hand[0].set[PC_TRIGGER] && !p.out.hand[0].set[PC_LOWER] && !p.out.hand[1].set[PC_TRIGGER] && !p.out.hand[1].set[RC_X] && p.get(1, RC_Y) == -0.5f,
              "rules: the pad away, only what does not need it goes on");
    }
    {
        // each would press the other's button
        RulePlay p(rule_text("1", "left.x", "", "left.y=1") + rule_text("2", "left.y", "", "left.x=1, right.a=1") + rule_text("3", "left.x", "", "left.y=0.3"));
        p.of(0, PC_LOWER) = 1; p.step(); p.step(); p.step();
        check(near(p.get(0, PC_UPPER), 0.3, 1e-6) && p.get(1, PC_LOWER) == 0, "rules: they do not start each other, and the later one counts");
        p.of(0, PC_LOWER) = 0; p.step();
        check(p.untouched(), "rules: and nothing stays pressed");
    }
    {
        RulePlay p(rule_text("off", "left.x", "", "left.y=1") + "on=0\r\n" + rule_text("back", "-left.stick.y", "", "right.a=1"));
        p.of(0, PC_LOWER) = 1; p.step();
        bool off = p.untouched() && p.e.rules().size() == 2;
        p.of(0, RC_Y) = 0.9f; p.step();
        off = off && p.untouched();
        p.of(0, RC_Y) = -0.9f; p.step();
        check(off && p.get(1, PC_LOWER) == 1, "rules: one that is off does nothing, and a stick direction can be held");
    }
    {
        // ancora loaded while X is held: its first report has not come yet
        RulePlay p("");
        p.load(rule_text("x", "left.x", "toggle", "right.a=1"));
        p.in.hand[0].unknown = 1u << PC_LOWER; p.step(); p.step();
        p.in.hand[0].unknown = 0; p.of(0, PC_LOWER) = 1; p.step();
        bool quiet = p.untouched();
        p.of(0, PC_LOWER) = 0; p.step();
        p.of(0, PC_LOWER) = 1; p.step();
        check(quiet && p.get(1, PC_LOWER) == 1, "rules: a button held since before ancora loaded counts once it was let go");
    }
    {
        // anything a stick or trigger can report, in any mode, stays in range
        std::string t;
        for (int m = 0; m < RULE_MODES; ++m)
            t += rule_text("f" + std::to_string(m), m == RULE_ALWAYS ? "" : "left.trigger+-right.stick.y", kRuleModeKey[m],
                           "left.stick.x+=right.stick.x, left.stick.y=-left.trigger, right.grip+=right.stick.y, left.x=pad.ly, right.stick.y+=right.stick.y");
        RulePlay p(t);
        unsigned seed = 1;
        auto rnd = [&] { seed = seed * 1103515245u + 12345u; return ((seed >> 16) & 0x7FFF) / 32767.0f; };
        bool ok = p.wrong.empty() && p.e.rules().size() == 5;
        const float odd[4] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -5, 5};
        for (int k = 0; k < 200000 && ok; ++k) {
            for (auto& h : p.in.hand)
                for (int c = 0; c < RC_COUNT; ++c) h.v[c] = rnd() < 0.02f ? odd[(int)(rnd() * 3.99f)] : c >= RC_X ? rnd() * 2 - 1 : rnd();
            p.in.pad.ly = rnd() * 2 - 1;
            p.in.hand[1].there = rnd() > 0.01f;
            p.in.pad.connected = rnd() > 0.01f;
            p.step(rnd() * 100);
            for (auto& h : p.out.hand)
                for (int c = 0; c < RC_COUNT; ++c)
                    if (h.set[c] && !(h.v[c] >= (c >= RC_X ? -1.0f : 0.0f) && h.v[c] <= 1.0f)) ok = false;
        }
        check(ok, "rules: what they send is always in range, whatever the inputs report");
    }
}

int main(int argc, char** argv) {
    // the exe is built to driver\obj, two folders below the repo root
    if (argc > 0 && argv[0]) {
        std::string exe = argv[0];
        size_t slash = exe.find_last_of("\\/");
        g_root = slash == std::string::npos ? "../../" : exe.substr(0, slash + 1) + "../../";
    }
    test_average();
    test_twin();
    test_measure();
    test_map_and_text();
    test_learn();
    test_pairs();
    test_learn_state();
    test_config();
    test_output();
    test_center();
    test_shape();
    test_curve();
    test_rest();
    test_gate_stuck();
    test_gate();
    test_edge_full_and_typical();
    test_add_missing();
    test_rest_skip();
    test_far_center();
    test_drift_line();
    test_drift_line_odd();
    test_worn_edges();
    test_blocked();
    test_touch_trust();
    test_profiles();
    test_learned_file();
    test_mouse();
    test_extras();
    test_mirror_config();
    test_tilt();
    test_pad();
    test_pad_config();
    test_rules_text();
    test_rules_write();
    test_rules_hide();
    test_rules_after();
    test_rules();
    std::printf("%d test(s), %d failure(s)\n", g_count, g_fails);
    return g_fails ? 1 : 0;
}
