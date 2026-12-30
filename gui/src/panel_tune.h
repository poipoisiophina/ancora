// panel_tune.h
// Part of ancora_panel.h: the Tune page measurements: drift, rest point and edge.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- tune: drift measurement from the live stick ------------------------------------
struct Point { float x, y; };

struct TuneResult {
    float peak = 0, typical = 0, suggested = 0;
    // where the stick rests on average; centered: far enough off 0,0 that moving
    // it back (ancora_center.h) is worth it, and then the suggested deadzone only
    // has to cover the spread around that point
    CenterOffset center;
    bool centered = false;
    DeadzoneShape shape;        // the suggested deadzone per direction, off = round
    Str direction = S_dir_none;
    bool gate_ok = false;       // thumb sensor stayed off while the stick was let go
    bool has_sensor = false;
};

// peak and median magnitude, main direction, deadzone suggestion rounded up to 5 %
TuneResult tune_compute(const std::vector<Point>& pts, int touch_on, int samples, bool sensor,
                        const BlockedStrip& blocked = BlockedStrip{}) {
    TuneResult r;
    r.has_sensor = sensor;
    r.gate_ok = sensor && samples > 0 && touch_on * 20 < samples;   // under 5 % of samples touched
    if (pts.empty()) return r;
    std::vector<float> mags;
    float sx = 0, sy = 0;
    for (const Point& p : pts) {
        mags.push_back(std::sqrt(p.x * p.x + p.y * p.y));
        sx += p.x; sy += p.y;
    }
    std::sort(mags.begin(), mags.end());
    r.peak = mags.back();
    r.typical = mags[mags.size() / 2];
    float n = (float)pts.size();
    r.center = center_clamped(sx / n, sy / n);
    r.centered = std::sqrt(r.center.x * r.center.x + r.center.y * r.center.y) >= kCenterMin;
    // the deadzone per direction around where the stick will read 0,0; what lies in the
    // blocked strip needs none
    std::vector<float> xs, ys;
    for (const Point& p : pts) { xs.push_back(p.x); ys.push_back(p.y); }
    const CenterOffset used = r.centered ? r.center : CenterOffset{};
    const BlockedStrip strip = blocked.learned ? drift_line(xs.data(), ys.data(), (int)xs.size(), used) : blocked;
    xs.clear();
    ys.clear();
    for (const Point& p : pts) {
        if (blocked_has(strip, used, p.x, p.y)) continue;
        float cx = p.x, cy = p.y;
        if (r.centered) center_map(r.center, p.x, p.y, cx, cy);
        xs.push_back(cx);
        ys.push_back(cy);
    }
    float radius[kDzSectors], widest = 0;
    dz_from_points(xs.data(), ys.data(), (int)xs.size(), radius);
    for (float v : radius) widest = std::fmax(widest, v);
    r.suggested = std::fmin(0.95f, std::ceil(widest / 0.05f - 1e-4f) * 0.05f);
    r.shape = dz_shape_from(radius, r.suggested);
    if (std::fabs(sx) + std::fabs(sy) > 1e-3f) {
        float a = std::atan2(sy, sx) * 180.0f / 3.14159265f;   // 90 = forward (+y)
        static const Str names[8] = {S_dir_right, S_dir_forward_right, S_dir_forward, S_dir_forward_left,
                                     S_dir_left, S_dir_back_left, S_dir_back, S_dir_back_right};
        int k = (int)std::lround((a < 0 ? a + 360 : a) / 45.0f) % 8;
        r.direction = names[k];
    }
    return r;
}

// drift: IDLE -> REST -> FLICK -> REVIEW; edge stretch: IDLE -> EDGE -> EDGE_REVIEW
enum TuneStage { TUNE_IDLE, TUNE_REST, TUNE_FLICK, TUNE_REVIEW, TUNE_EDGE, TUNE_EDGE_REVIEW };
// an edge reach at or above this needs no stretch
const float kEdgeFine = 0.95f;
const uint64_t kRestMs = 5000;
const int kFlicks = 6;
// after a flick the stick never truly stops (it creeps and jitters off center),
// so its rest point is the average over a fixed window after release
// A flick starts with a push away from where the stick rested in the first step, twice as
// far as it moved there by itself and at least kFlickMin. It ends when the thumb sensor
// reads off, wherever the stick goes then. Until that sensor has read a thumb, the stick
// coming back as near as that ends it.
// A stick that settles further off than that has come back too once it is well in from the
// furthest it got (kFlickBack).
const float kFlickMin = 0.3f, kFlickMost = 0.7f;   // a push has to stay in reach
const float kFlickBack = 0.6f;
const size_t kLetGoPoints = 15;         // the first 1.5 s: the thumb may still be on its way off
const uint64_t kSettleMs = 600, kAverageMs = 500;
// measuring the edge: no further direction settled for this long, so the stick may not
// get to the rest, and finishing with the part it reaches is offered
const uint64_t kEdgeStuckMs = 8000;

struct Tune {
    int hand = 0;
    TuneStage stage = TUNE_IDLE;
    uint64_t t0 = 0, last_sample = 0, release_t = 0;
    std::vector<Point> pts;
    int touch_on = 0, samples = 0, flicks = 0;
    bool armed = false;
    bool thumb_seen = false;    // the sensor has read a thumb during the flicks
    float rest_x = 0, rest_y = 0, push_from = 0;   // the first step's rest point, and how far off it a push starts
    float push_most = 0;        // the furthest this push got from there
    BlockedStrip blocked;       // the hand's, as set
    float sum_x = 0, sum_y = 0;
    int sum_n = 0;
    TuneResult result;
    EdgeMeasure edge;           // edge stretch measurement
    EdgeReach edge_result;
    int edge_most = 0;          // most directions settled so far, and since when
    uint64_t edge_most_t = 0;
    bool edge_stuck = false;    // not more for kEdgeStuckMs
};

Tune g_tune;

bool tune_measuring() {
    return g_tune.stage == TUNE_REST || g_tune.stage == TUNE_FLICK || g_tune.stage == TUNE_EDGE;
}

// The edge is measured from every stick update, not once per frame: at 30
// frames a second a quick circle leaves each direction one or two readings,
// often taken while the stick is still swinging out, which reads as a short
// reach. A sampler thread reads the shared state about once a millisecond
// (the driver publishes on every update) into g_edge_live; the UI thread
// copies it into g_tune.edge each frame.
std::mutex g_edge_mu;
EdgeMeasure g_edge_live;                // guarded by g_edge_mu
std::thread g_edge_thread;
std::atomic<bool> g_edge_run{false};

// the stretch acts on the centered stick, so the edge is measured centered too
void edge_sampler(int hand, CenterOffset center) {
    HANDLE map = nullptr;
    const AncoraState* view = nullptr;
    timeBeginPeriod(1);
    uint32_t last_pair = 0;
    while (g_edge_run) {
        if (!view) {   // the driver has not published yet (SteamVR still starting): look again
            map = OpenFileMappingA(FILE_MAP_READ, FALSE, ANCORA_STATE_NAME);
            view = map ? (const AncoraState*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(AncoraState)) : nullptr;
            if (!view) {
                if (map) { CloseHandle(map); map = nullptr; }
                Sleep(100);
                continue;
            }
        }
        uint32_t a = view->seq;
        if (!(a & 1) && view->magic == ANCORA_STATE_MAGIC && view->version == ANCORA_STATE_VERSION) {
            const AncoraHandState& h = view->hand[hand];
            uint32_t ps = h.pair_seq;
            float x = h.pair_x, y = h.pair_y;   // a whole pair, never a new x with an old y
            MemoryBarrier();
            if (view->seq == a && ps != last_pair) {
                last_pair = ps;
                std::lock_guard<std::mutex> lk(g_edge_mu);
                center_map(center, x, y, x, y);
                g_edge_live.feed(x, y);
            }
        }
        Sleep(1);
    }
    timeEndPeriod(1);
    if (view) UnmapViewOfFile(view);
    if (map) CloseHandle(map);
}

void edge_sampler_stop() {
    g_edge_run = false;
    if (g_edge_thread.joinable()) g_edge_thread.join();
}

// an empty measurement of the hand Tune is on
void tune_begin_edge() {
    edge_sampler_stop();
    int hand = g_tune.hand;
    g_tune = Tune{};
    g_tune.hand = hand;
    g_tune.stage = TUNE_EDGE;
    std::lock_guard<std::mutex> lk(g_edge_mu);
    g_edge_live = EdgeMeasure{};
}

// center: the hand's center offset in use, so the edge is measured on the centered stick
void tune_start_edge(CenterOffset center) {
    tune_begin_edge();
    g_edge_run = true;
    g_edge_thread = std::thread(edge_sampler, g_tune.hand, center);
}

void tune_finish_edge() {
    g_tune.edge_result = g_tune.edge.result(true);
    g_tune.stage = TUNE_EDGE_REVIEW;
}

// UI thread, once a frame: take over what the sampler collected
void tune_pull_edge() {
    if (g_tune.stage != TUNE_EDGE || !g_edge_run) return;
    {
        std::lock_guard<std::mutex> lk(g_edge_mu);
        g_tune.edge = g_edge_live;
    }
    if (g_tune.edge.done()) {
        edge_sampler_stop();
        tune_finish_edge();
    }
}

// once a frame while measuring: has the number of settled directions stopped growing
void tune_edge_progress(uint64_t now) {
    int n = g_tune.edge.settled_count();
    if (n > g_tune.edge_most || !g_tune.edge_most_t) {
        g_tune.edge_most = n;
        g_tune.edge_most_t = now;
    }
    g_tune.edge_stuck = now - g_tune.edge_most_t >= kEdgeStuckMs;
}

// only a part of the rim is in reach: offered once the measurement is stuck
bool tune_edge_part() { return g_tune.edge_stuck && !g_tune.edge.can_finish() && g_tune.edge.can_finish_part(); }

// "Finish with these": the stick skips some directions; fill the small gaps in, and
// leave a side it never gets to without stretch
void tune_finish_edge_early() {
    if (g_tune.stage != TUNE_EDGE) return;
    if (g_edge_run) {
        std::lock_guard<std::mutex> lk(g_edge_mu);
        g_tune.edge = g_edge_live;
    }
    if (!g_tune.edge.can_finish() && !tune_edge_part()) return;
    edge_sampler_stop();
    tune_finish_edge();
}

void tune_reset(int hand) {
    edge_sampler_stop();
    g_tune = Tune{};
    g_tune.hand = hand;
}

void tune_start() {
    int hand = g_tune.hand;
    tune_reset(hand);
    g_tune.stage = TUNE_REST;
    g_tune.t0 = g_tune.last_sample = GetTickCount64();
}

// a stick still held when the first step began: its points before the let-go, further out
// than any later one, are no rest point
void tune_drop_held() {
    std::vector<Point>& p = g_tune.pts;
    if (p.size() < 2 * kLetGoPoints) return;
    float sx = 0, sy = 0, wide = kFlickMin;
    for (size_t k = kLetGoPoints; k < p.size(); ++k) { sx += p[k].x; sy += p[k].y; }
    sx /= p.size() - kLetGoPoints;
    sy /= p.size() - kLetGoPoints;
    auto off = [&](const Point& q) { return std::hypot(q.x - sx, q.y - sy); };
    for (size_t k = kLetGoPoints; k < p.size(); ++k) wide = std::fmax(wide, off(p[k]));
    size_t held = kLetGoPoints;
    while (held > 0 && off(p[held - 1]) <= wide) --held;
    p.erase(p.begin(), p.begin() + held);
}

void tune_begin_flicks() {
    g_tune.stage = TUNE_FLICK;
    tune_drop_held();
    float n = (float)g_tune.pts.size(), sx = 0, sy = 0, wide = 0;
    for (const Point& p : g_tune.pts) { sx += p.x; sy += p.y; }
    if (n > 0) { g_tune.rest_x = sx / n; g_tune.rest_y = sy / n; }
    for (const Point& p : g_tune.pts) wide = std::fmax(wide, std::hypot(p.x - g_tune.rest_x, p.y - g_tune.rest_y));
    g_tune.push_from = std::fmin(kFlickMost, std::fmax(kFlickMin, 2 * wide));
}

// one stick reading while measuring; returns true when something visible changed
bool tune_feed(float x, float y, bool touch, bool sensor, uint64_t now) {
    if (g_tune.stage == TUNE_REST) {
        if (now - g_tune.t0 >= kLetGoPoints * 100) {
            ++g_tune.samples;
            if (touch) ++g_tune.touch_on;
        }
        // a point every 100 ms on average, whatever the frame rate
        if (now - g_tune.last_sample >= 100) {
            g_tune.pts.push_back({x, y});
            g_tune.last_sample += 100;
            if (now - g_tune.last_sample >= 100) g_tune.last_sample = now;   // fell far behind
        }
        if (now - g_tune.t0 >= kRestMs) { tune_begin_flicks(); return true; }
        return false;
    }
    if (g_tune.stage != TUNE_FLICK) return false;
    // a push (re)arms; after release wait kSettleMs, then average kAverageMs
    if (sensor && touch && !g_tune.thumb_seen) {
        g_tune.thumb_seen = true;
        g_tune.armed = false;   // what came before was the stick moving by itself
    }
    float off = std::hypot(x - g_tune.rest_x, y - g_tune.rest_y);
    bool away = off > g_tune.push_from;
    if (!g_tune.armed) g_tune.push_most = 0;
    if (g_tune.thumb_seen ? touch : away && off > kFlickBack * g_tune.push_most) {
        bool was = g_tune.armed;
        g_tune.armed = was || away;
        g_tune.push_most = std::fmax(g_tune.push_most, off);
        g_tune.release_t = 0;
        g_tune.sum_x = g_tune.sum_y = 0;
        g_tune.sum_n = 0;
        return g_tune.armed != was;
    }
    if (!g_tune.armed) return false;
    if (!g_tune.release_t) g_tune.release_t = now;
    uint64_t dt = now - g_tune.release_t;
    if (dt < kSettleMs) return false;
    ++g_tune.samples;
    if (touch) ++g_tune.touch_on;
    if (dt < kSettleMs + kAverageMs) {
        g_tune.sum_x += x; g_tune.sum_y += y; ++g_tune.sum_n;
        return false;
    }
    if (g_tune.sum_n) g_tune.pts.push_back({g_tune.sum_x / g_tune.sum_n, g_tune.sum_y / g_tune.sum_n});
    g_tune.armed = false;
    g_tune.release_t = 0;
    if (++g_tune.flicks >= kFlicks) {
        g_tune.result = tune_compute(g_tune.pts, g_tune.touch_on, g_tune.samples, sensor, g_tune.blocked);
        g_tune.stage = TUNE_REVIEW;
    }
    return true;
}

bool tune_sample(uint64_t now) {
    if (!tune_measuring()) return false;
    if (!live_now(now)) return false;
    const AncoraHandState& h = g_live.snap.hand[g_tune.hand];
    if (g_tune.stage == TUNE_EDGE) { tune_pull_edge(); tune_edge_progress(now); return true; }   // the outline grows every frame
    return tune_feed(h.raw_x, h.raw_y, h.touch != 0, (h.tracked & 4) != 0, now);
}
