// panel_refresh.h
// Part of ancora_panel.cpp: data refresh and redraw only on a visible change.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- data refresh ------------------------------------------------------------------------------
// a step smaller than kViewStep (about a pixel on the plots) adds no point, so a
// stick that only jitters below that leaves no trail that would need redrawing
const float kViewStep = 0.01f;

void push_trail(int i, float x, float y, uint64_t now) {
    Trail& tr = g.trail[i];
    const TrailPoint& last = tr.p[(tr.head - 1 + kTrail) % kTrail];
    if (tr.count && std::fabs(last.x - x) < kViewStep && std::fabs(last.y - y) < kViewStep) return;
    tr.p[tr.head] = {x, y, now};
    tr.head = (tr.head + 1) % kTrail;
    if (tr.count < kTrail) ++tr.count;
}

// ---- redraw only on a visible change ------------------------------------------------------
// The driver publishes on every stick report, about 500 a second per stick, also
// while nothing moves, so a new snapshot alone is no reason to draw. view_key folds
// what the pages show from the live state, the clock and the slow refresh into one
// number, at the precision drawn: stick values to 0.01, as the readouts print them
// and about a pixel on the plots. A timer draws only when the key differs from the
// one of the last frame drawn; clicks and keys still redraw at once.
uint64_t g_drawn_key = 0;    // view_key of the last frame drawn
uint32_t g_cfg_gen = 0;      // bumps when ancora.ini is read again

struct ViewKey {
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    void add(int64_t v) { for (int k = 0; k < 8; ++k) { h ^= (uint8_t)(v >> (8 * k)); h *= 1099511628211ull; } }
};

int64_t q_view(float v) { return std::isfinite(v) ? (int64_t)std::lround(v / kViewStep) : INT64_MIN; }

uint64_t view_key(uint64_t now) {
    ViewKey k;
    bool live = live_now(now);
    k.add(g.page); k.add(live); k.add(g_live.snap.enable);
    k.add(g.steamvr); k.add(g.registered); k.add(g_cfg_gen); k.add(g.cfg.extras);
    k.add(upd_ready()); k.add((int64_t)g_upd.rel.size());
    k.add(now < g.note_until);   // the footer note goes away on time
    k.add(g_sheet.kind);
    if (g_sheet.kind == SHEET_NAME && g_focus == ID_SHEET_FIELD) k.add(caret_on(now));   // the caret blinks
    for (int i = 0; i < 2; ++i) {
        const AncoraHandState& h = g_live.snap.hand[i];
        bool c = connected(h, now);
        k.add(h.enable); k.add(h.touch_gate); k.add(q_view(h.deadzone)); k.add(h.average_ms);
        k.add(q_view(h.raw_x)); k.add(q_view(h.raw_y)); k.add(q_view(h.out_x)); k.add(q_view(h.out_y));
        k.add(h.touch); k.add(h.tracked); k.add(c); k.add(h.gate_suspect);
        if (!c && h.last_update_ms) k.add((int64_t)((now - h.last_update_ms) / 1000));   // "silent for n s"
        k.add(h.rest_count); k.add(h.rest_moved); k.add(h.rest_settled);
        k.add(h.tilt_stick); k.add(h.stuck_watch); k.add(q_view(h.tilt_limit));
        k.add(h.pad); k.add(h.pad_found); k.add(h.pad_active); k.add(h.position);
        k.add(q_view(h.rest_x)); k.add(q_view(h.rest_y)); k.add(q_view(h.rest_spread));
        for (const char* p = h.model; *p && p < h.model + sizeof(h.model); ++p) k.add(*p);
    }
    if (g.page == PAGE_MOUSE) {   // the knob moves with the mouse, not with the live state
        k.add(g_knob.hand); k.add(g_knob.held); k.add(q_view(g_knob.x)); k.add(q_view(g_knob.y));
    }
    if (g.page == PAGE_GYRO) k.add(g_gyro_hand);
    if (g.page == PAGE_PAD) {     // the page's own reading of the pads, and the pick by press
        const PadList& l = g_padp.seen;
        k.add(g_padp.hand); k.add(l.count); k.add(g_padp.pick.listening()); k.add(g_padp.pick.seconds_left(now));
        for (int n = 0; n < l.count; ++n) for (const char* p = l.id[n]; *p; ++p) k.add(*p);
        k.add(g_padp.tab); k.add(g_padp.map_pick.on); k.add(g_padp.map_control); k.add(g_padp.map_pick.seconds_left(now));
        if (const PadReading* r = pad_picked(g_padp.hand)) k.add(g_padp.tab ? (int64_t)r->buttons : 1);
        float px, py;
        if (pad_reading(g_padp.hand, px, py)) { k.add(q_view(px)); k.add(q_view(py)); }
    }
    if (g.page == PAGE_DIAG) {   // the rate and the log change every second, shown on this page only
        k.add(g_live.snap.generation);
        for (int i = 0; i < 2; ++i) k.add(g_live.rate[i] < 1 ? -1 : (int64_t)std::lround(g_live.rate[i]));
        k.add((int64_t)g.log.lines.size()); k.add(g.log.tables); k.add(g.log.generation);
        if (!g.log.lines.empty()) for (wchar_t ch : g.log.lines.back()) k.add(ch);
    }
    return k.h;
}

// returns true when something visible changed
bool refresh_fast() {
    uint64_t now = GetTickCount64();
    live_poll();
    bool changed = false;
    if (g_live.valid)
        for (int i = 0; i < 2; ++i) push_trail(i, g_live.snap.hand[i].raw_x, g_live.snap.hand[i].raw_y, g_live.snap.tick_ms);
    if (g.page == PAGE_TUNE && tune_sample(now)) changed = true;
    if (g.page == PAGE_TUNE && g_tune.stage == TUNE_REST) changed = true;   // progress bar
    if (g.page == PAGE_PAD && pad_page_tick(now)) changed = true;
    // trails keep fading for a while after the last move
    if (g.page == PAGE_STATUS)
        for (int i = 0; i < 2; ++i) {
            const Trail& tr = g.trail[i];
            if (tr.count && now - tr.p[(tr.head - 1 + kTrail) % kTrail].t < kTrailMs + 100) changed = true;
        }
    if (g_upd.demo && g_upd.downloading) {   // --demo-update: about three seconds for the whole file
        uint64_t got = g_upd.got.load() + g_upd.total.load() / 90 + 1;
        g_upd.got = std::min(got, g_upd.total.load());
        if (got >= g_upd.total.load()) {
            g_upd.downloading = false;
            if (g_upd.demo_only) note(L"demo: the setup would now show in Downloads");
            else {   // as after Later in setup, with the notification the tray would show
                g_upd.staged = L"v" + ver_text(g_upd.rel[0].version) + L"-demo";
                std::replace(g_upd.staged.begin(), g_upd.staged.end(), L'.', L'-');
                g_upd.staged_version = g_upd.rel[0].version;
                upd_ready_balloon();
                note(L"demo: setup ran and Later was picked");
            }
        }
        changed = true;
    }
    if (toast_shown() && g_upd.toast_since && now - g_upd.toast_since < kToastSlideMs + 50) changed = true;
    return changed || g.drag_hand >= 0 || (g_upd.open && g_upd.downloading) || view_key(now) != g_drawn_key;
}

// "Thu Oct 29 2026 09:58:12.345 [Info] - ancora: ancora: msg" -> facts and "09:58:12  msg"
void refresh_log() {
    if (g.log_path.empty()) g.log_path = steamvr_log_path();   // SteamVR may be set up later
    std::string tail = read_file_tail(g.log_path, 64 * 1024);
    LogFacts f;
    size_t pos = 0;
    while (pos < tail.size()) {
        size_t e = tail.find('\n', pos);
        if (e == std::string::npos) e = tail.size();
        std::string ln = tail.substr(pos, e - pos);
        pos = e + 1;
        size_t k = ln.rfind("ancora: ");
        if (k == std::string::npos) continue;
        std::string time = ln.size() > 24 ? ln.substr(16, 8) : "";
        std::string msg = ln.substr(k + 8);
        while (!msg.empty() && (msg.back() == '\r' || msg.back() == ' ')) msg.pop_back();
        int a = 0, b = 0;
        if (sscanf_s(msg.c_str(), "patched %d", &a) == 1) f.tables = a;
        if (sscanf_s(msg.c_str(), "logic loaded, generation %d, replayed %d", &a, &b) == 2) {
            f.generation = a; f.replayed = b; f.gen_time = widen(time);
        }
        if (msg.rfind("config enable", 0) == 0) f.config_time = widen(time);
        f.lines.push_back(widen(time + "  " + msg));
    }
    g.log = std::move(f);
}

// full: false while the panel is in the tray. Only a panel SteamVR started checks
// there, to close when SteamVR quits, and that check waits on a held handle. The
// panel opened by hand only looks for a staged update; show_panel refreshes fully first.
void refresh_slow(bool full = true) {
    if (full || g.from_steamvr) g.steamvr = vrserver_running();
    if (g.from_steamvr && !g.steamvr) PostMessageW(g.hwnd, WM_CLOSE, 1, 0);   // SteamVR quit
    upd_poll_staged();
    if (!full) {
        g_live.rate_tick = 0;   // the update rate starts over when the panel shows
        return;
    }
    g.registered = driver_registered();
    FILETIME ft = file_time(g_ini);
    if (CompareFileTime(&ft, &g.ini_time) != 0 && g.drag_hand < 0) {
        g.ini_time = ft;
        g.cfg = read_config(g_ini);   // picks up hand edits
        ++g_cfg_gen;                  // and draws them
        profile_refresh();
        if (lang_setting(g.cfg) != g.lang_setting && g.dw) apply_language(lang_setting(g.cfg));
    }
    refresh_log();
    uint64_t now = GetTickCount64();
    float dt = g_live.rate_tick ? (now - g_live.rate_tick) / 1000.0f : 0;
    for (int i = 0; i < 2; ++i) {
        uint32_t u = g_live.snap.hand[i].updates;
        // first run after a start or the tray: take the count, rate from the next second
        if (dt >= 0.5f) g_live.rate[i] = (u - g_live.last_updates[i]) / dt;
        g_live.last_updates[i] = u;
    }
    g_live.rate_tick = now;
}
