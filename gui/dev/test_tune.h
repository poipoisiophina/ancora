// test_tune.h
// Part of ancora_dev.cpp: self test of the Tune page.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// tune math: a stick resting forward, around (0.008, 0.276), peaking at 0.41.
// It is centered there, and the deadzone only covers the spread around that
// point: (0, 0.41) is 0.134 of the 0.724 up to the rim, 0.186 -> 0.25
void test_tune_math() {
    const std::wstring p = temp_dir() + L"ancora_selftest.ini";
    std::vector<Point> pts = {{0.0f, 0.2f}, {0.05f, 0.3f}, {0.0f, 0.41f}, {-0.03f, 0.25f}, {0.02f, 0.22f}};
    TuneResult r = tune_compute(pts, 0, 100, true);
    check(std::fabs(r.peak - 0.41f) < 1e-3, "tune peak is the largest resting magnitude");
    check(r.centered && std::fabs(r.center.x - 0.008f) < 1e-4 && std::fabs(r.center.y - 0.276f) < 1e-4,
          "tune: a stick resting off center is centered on its average rest point");
    check(std::fabs(r.suggested - 0.25f) < 1e-4, "tune: centered, the deadzone covers the spread around the rest point");
    // resting around 0,0 with a wide spread: no centering, deadzone from the peak
    TuneResult r0 = tune_compute({{0.01f, 0.0f}, {-0.01f, 0.0f}, {0.0f, 0.3f}, {0.0f, -0.3f}}, 0, 100, true);
    check(!r0.centered && std::fabs(r0.suggested - 0.35f) < 1e-4, "tune suggests peak plus margin rounded up to 5 %");
    write_center(p, 1, r.center);
    check(read_config(p).hand[1].center.on && std::fabs(read_config(p).hand[1].center.y - 0.276f) < 1e-3 &&
              !read_config(p).hand[0].center.on,
          "center: ini write and read back per hand");
    write_center(p, 1, CenterOffset{});
    check(!read_config(p).hand[1].center.on, "center: cleared center reads as off");
    // rests at 0,0 on average but drifts forward once: a shaped deadzone, wide forward only
    std::vector<Point> fwd(15, Point{0.0f, -0.02f});
    fwd.push_back({0.0f, 0.3f});
    TuneResult rs = tune_compute(fwd, 0, 100, true);
    check(!rs.centered && rs.shape.on && std::fabs(rs.suggested - 0.35f) < 1e-4 &&
              dz_shape_at(rs.shape, 0, 1) > 0.9f && dz_shape_at(rs.shape, 0, -1) < 0.3f,
          "tune: drift one way gives a deadzone shape wide that way only");
    HandConfig th;
    th.deadzone = rs.suggested;
    th.deadzone_shape = rs.shape;
    write_tune(p, 0, th);
    Config tc = read_config(p);
    check(tc.hand[0].deadzone_shape.on && std::fabs(tc.hand[0].deadzone - 0.35f) < 1e-4 && !tc.hand[0].center.on,
          "tune: Apply writes deadzone, shape and center together");
    write_curve(p, 1, 0.4f);
    check(std::fabs(read_config(p).hand[1].curve - 0.4f) < 1e-4, "curve: ini write and read back");
    DeleteFileW(p.c_str());
    check(r.direction == S_dir_forward, "tune direction of forward drift is forward");
    check(r.gate_ok, "tune: thumb never on while let go -> gate alone stops it");
    check(!tune_compute(pts, 30, 100, true).gate_ok, "tune: thumb on 30 % of the time -> gate not enough");
    check(!tune_compute(pts, 0, 100, false).gate_ok, "tune: no touch sensor -> gate not enough");
    check(tune_compute({{0.0f, 0.95f}}, 0, 10, true).suggested <= 0.95f, "tune suggestion never above 0.95");
}

// a worn stick that rests near its rim and drifts on out along one line
void test_tune_worn() {
    auto run = [](bool sensor, float far_x, float far_y) {
        tune_reset(1);
        g_tune.stage = TUNE_REST;
        g_tune.t0 = g_tune.last_sample = 0;
        g_tune.blocked = blocked_parse("auto");
        uint64_t now = 0;
        for (int k = 0; now <= kRestMs + 33; now += 33, ++k) tune_feed(0.74f + k % 5 * 0.02f, -0.29f - k % 5 * 0.008f, false, sensor, now);
        for (int f = 0; f < kFlicks; ++f) {
            for (int k = 0; k < 6; ++k, now += 33) tune_feed(0.1f, -0.2f, sensor, sensor, now);
            for (int k = 0; k < 40; ++k, now += 33) tune_feed(f % 2 ? far_x : 0.72f, f % 2 ? far_y : -0.28f, false, sensor, now);
        }
    };
    run(true, 0.929f, -0.362f);
    check(g_tune.stage == TUNE_REVIEW && g_tune.flicks == kFlicks, "tune worn: flicks count on a stick that rests near its rim");
    check(g_tune.result.center.x > 0.7f && g_tune.result.suggested <= 0.3f, "tune worn: centered there, and the drift line needs no deadzone");
    run(false, 0.929f, -0.362f);
    check(g_tune.stage == TUNE_REVIEW, "tune worn: without a thumb sensor they count too");
    // drift alone, far enough to look like a push, is no flick once the sensor has read a thumb
    tune_reset(1);
    g_tune.stage = TUNE_REST;
    g_tune.t0 = g_tune.last_sample = 0;
    uint64_t now = 0;
    for (; now <= kRestMs + 33; now += 33) tune_feed(0.8f, -0.3f, false, true, now);
    tune_feed(0.8f, -0.3f, true, true, now += 33);
    for (int k = 0; k < 200; ++k, now += 33) tune_feed(k / 50 % 2 ? 0.3f : 0.8f, -0.3f, false, true, now);
    check(g_tune.stage == TUNE_FLICK && g_tune.flicks == 0, "tune worn: the stick moving by itself is no flick");
    tune_reset(0);
}

// the stick is let go only after Tune started, or settles far from where it rested first
void test_tune_let_go() {
    // held: ms it is still pushed; settle: where it comes to rest after a push. The pushes needed
    auto run = [](bool sensor, uint64_t held, float settle) {
        tune_reset(0);
        g_tune.stage = TUNE_REST;
        g_tune.t0 = g_tune.last_sample = 0;
        uint64_t now = 0;
        for (; now <= kRestMs + 33; now += 33) tune_feed(0.02f, now < held ? 0.95f : 0.01f, sensor && now < held, sensor, now);
        int pushes = 0;
        for (; pushes < 20 && g_tune.stage == TUNE_FLICK; ++pushes) {
            for (int k = 0; k < 10; ++k, now += 33) tune_feed(0, 0.98f, sensor, sensor, now);
            for (int k = 0; k < 45; ++k, now += 33) tune_feed(0, settle, false, sensor, now);
        }
        return pushes;
    };
    bool all = true, tight = true, gate = true;
    for (bool sensor : {false, true})
        for (uint64_t held : {0, 150, 500, 1000}) {
            all = all && run(sensor, held, 0.02f) == kFlicks && g_tune.stage == TUNE_REVIEW;
            tight = tight && g_tune.result.suggested <= 0.10f;
            gate = gate && (!sensor || g_tune.result.gate_ok);
        }
    check(all, "tune: a stick let go only after the start is measured in six pushes");
    check(tight && gate, "tune: and the hold before counts neither for the deadzone nor for the thumb sensor");
    check(run(false, 0, 0.42f) == kFlicks && run(true, 0, 0.42f) == kFlicks, "tune: a stick that settles far from its first rest point still finishes");
    tune_reset(0);
}

// one stick reading while measuring the edge; returns true when it is done
bool tune_feed_edge(float x, float y) {
    if (g_tune.stage != TUNE_EDGE) return false;
    g_tune.edge.feed(x, y);
    if (!g_tune.edge.done()) return false;
    tune_finish_edge();
    return true;
}

// the edge stretch math, measuring, learning and smoothing are tested in
// test\ancora_test.cpp; here: the Tune page flow and the ini keys
void test_tune_edge() {
    const std::wstring p = temp_dir() + L"ancora_selftest.ini";
    Config c;
    const float pi = 3.14159265f;
    auto reach_at = [&](float deg) {   // simulated worn stick: 0.999, dipping to 0.65 at 135 deg
        float d = std::fabs(deg - 135.0f);
        if (d > 180) d = 360 - d;
        return d >= 90 ? 0.999f : 0.65f + (0.999f - 0.65f) * d / 90.0f;
    };
    tune_reset(1);
    tune_begin_edge();
    for (int k = 0; k < 1200 && g_tune.stage == TUNE_EDGE; ++k) {   // up to 13 turns, 4 deg a frame
        float deg = std::fmod(k * 4.0f, 360.0f), m = reach_at(deg);
        tune_feed_edge(m * std::cos(deg * pi / 180), m * std::sin(deg * pi / 180));
    }
    check(g_tune.stage == TUNE_EDGE_REVIEW && g_tune.edge_result.on, "tune edge: finishes once every direction has settled");
    const EdgeReach e = g_tune.edge_result;
    int sk = edge_shortest(e);
    check(sk == kEdgeSectors * 3 / 8 && std::fabs(e.r[sk] - 0.65f) < 0.02f, "tune edge: review shows the shortest reach, 0.65 at 135 deg");
    tune_reset(1);
    tune_begin_edge();
    for (int k = 0; k < 300; ++k) tune_feed_edge(0.9f * std::cos(k * 0.05f), 0.0f);   // left and right only
    check(g_tune.stage == TUNE_EDGE, "tune edge: never finishes without reaching every direction");
    // a stick too worn to get to the left half: finishing with the right half is
    // offered once nothing new has settled for 8 s
    tune_begin_edge();
    for (int turn = 0; turn < 3; ++turn)
        for (int deg = -90; deg <= 90; deg += 2) {
            float a = deg * 3.14159265f / 180;
            tune_feed_edge(0.6f * std::cos(a), 0.6f * std::sin(a));
        }
    tune_edge_progress(1000);
    tune_edge_progress(8999);
    bool early = tune_edge_part();
    tune_finish_edge_early();
    check(!early && g_tune.stage == TUNE_EDGE, "tune edge: half the rim is not offered to finish while it may still grow");
    tune_edge_progress(9000);
    check(tune_edge_part(), "tune edge: after 8 s without a new direction it is");
    tune_finish_edge_early();
    check(g_tune.stage == TUNE_EDGE_REVIEW && g_tune.edge_result.on && std::fabs(g_tune.edge_result.r[0] - 0.6f) < 0.01f &&
              g_tune.edge_result.measured(0) && !g_tune.edge_result.measured(kEdgeSectors / 2),
          "tune edge: the half it reaches is measured, the other shows as not measured");
    tune_reset(0);
    check(read_config(p).hand[1].edge_on, "edge: switch reads on when the key is missing");
    write_edge(p, 1, e);
    check(read_config(p).hand[1].edge.on && !read_config(p).hand[0].edge.on, "edge: ini write and read back per hand");
    write_edge(p, 1, EdgeReach{});
    check(!read_config(p).hand[1].edge.on, "edge: cleared edge reads as off");
    write_key(p, "right_edge_on", "0");
    write_edge(p, 1, e);
    c = read_config(p);
    check(c.hand[1].edge.on && c.hand[1].edge_on, "edge: a new measurement switches the stretch on in the same write");
    write_key(p, "right_edge_on", "0");
    c = read_config(p);
    check(c.hand[1].edge.on && !c.hand[1].edge_on, "edge: switched off keeps the measured values");
    DeleteFileW(p.c_str());
}

// tune run on a simulated stick that never centers: it creeps forward and jitters
// every frame, and after each flick it settles off center, never still
void test_tune_run() {
    uint32_t seed = 12345;
    auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) & 0xFFFF) / 65535.0f * 0.02f - 0.01f; };
    tune_reset(0);
    g_tune.stage = TUNE_REST;
    g_tune.t0 = 0;
    uint64_t now = 0;
    for (; now <= kRestMs + 33; now += 33) tune_feed(0.10f + noise(), 0.30f + now * 0.000004f + noise(), false, true, now);
    check(g_tune.stage == TUNE_FLICK && g_tune.pts.size() >= 40, "tune rest stage records about 10 points a second");
    for (int f = 0; f < kFlicks; ++f) {
        for (int k = 0; k < 6; ++k, now += 33) tune_feed(0.0f, 0.97f, true, true, now);          // full push
        for (int k = 0; k < 45; ++k, now += 33)                                                   // let go, creeping
            tune_feed(0.12f + noise(), 0.36f + k * 0.0015f + noise(), false, true, now);
    }
    check(g_tune.stage == TUNE_REVIEW && g_tune.flicks == kFlicks, "tune finishes all flicks on a stick that never centers");
    check(g_tune.result.peak > 0.3f && g_tune.result.peak < 0.5f && g_tune.result.direction == S_dir_forward,
          "tune result on the drifting stick: peak about 0.4, forward");
    check(g_tune.result.gate_ok, "tune: thumb was off after every release -> gate alone stops it");
    tune_reset(0);
}
