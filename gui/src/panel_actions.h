// panel_actions.h
// Part of ancora_panel.h: what a click or a key does, and committing ini writes.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- actions ---------------------------------------------------------------------------------------
void apply_language(const std::wstring& setting);
void language_menu();
void ensure_file() {
    if (GetFileAttributesW(g_ini.c_str()) == INVALID_FILE_ATTRIBUTES) write_config_file(g_ini, g.cfg);
}

// the settings as the file has them now, also the profile state. While another program
// locks the file the ones shown stay, and the slow refresh tries again
void reread_config() {
    FILETIME ft = file_time(g_ini);   // before the read, so a change during it is read again
    bool read = false;
    Config c = read_config(g_ini, &read);
    g.ini_time = FILETIME{};
    if (!read && !ancfg::file_missing(g_ini)) return;
    g.cfg = c;
    g.ini_time = ft;
    ++g_cfg_gen;
    profile_refresh();
}

// after a write: ok, a "saved" note (say); not ok, a "not saved" note and the settings the
// file holds, so the panel never shows a setting the driver does not use. The slow refresh
// reads the file back, which also shows what the driver wrote meanwhile. Returns ok.
bool committed(bool ok, const std::wstring& what, bool say) {
    if (!ok) {
        reread_config();
        note(tr(S_note_not_saved));
        return false;
    }
    profile_refresh();
    if (say) note(sub(tr(S_note_saved), {{L"what", what}}));
    return true;
}

// a switch flipped in the file as it is now; the cached settings follow the file
void toggle(const char* key, bool (*get)(const Config&), const std::wstring& what) {
    ensure_file();
    bool now = false;
    if (committed(ancfg::toggle(g_ini, key, get, &now), what)) g.cfg = read_config(g_ini);
}

void set_deadzone(int hand, float v) {
    v = std::round(std::fmax(0.0f, std::fmin(0.95f, v)) * 100) / 100;
    g.cfg.hand[hand].deadzone = v;
}

void set_average(int hand, float ms) {
    int v = (int)std::lround(std::fmax(0.0f, std::fmin((float)kMaxAverageMs, ms)) / 5.0f) * 5;
    g.cfg.hand[hand].average_ms = v;
}

void commit_average(int hand) {
    ensure_file();
    committed(write_average(g_ini, hand, g.cfg.hand[hand].average_ms), tr(hand ? S_what_right_smoothing : S_what_left_smoothing));
}

void set_curve(int hand, float v) {
    g.cfg.hand[hand].curve = std::round(std::fmax(0.0f, std::fmin(kMaxCurve, v)) * 100) / 100;
}

void commit_curve(int hand) {
    ensure_file();
    committed(write_curve(g_ini, hand, g.cfg.hand[hand].curve), tr(hand ? S_what_right_curve : S_what_left_curve));
}

void commit_deadzone(int hand) {
    ensure_file();
    committed(write_deadzone(g_ini, hand, g.cfg.hand[hand].deadzone), tr(hand ? S_what_right_deadzone : S_what_left_deadzone));
}

// the gamepad sticks' deadzone, one for both hands (ancora_pad.h)
void set_pad_deadzone(float v) {
    g.cfg.pad_deadzone = std::round(std::fmax(0.0f, std::fmin(kPadDeadzoneMax, v)) * 100) / 100;
}

void commit_pad_deadzone() {
    ensure_file();
    committed(write_key(g_ini, "pad_deadzone", ancfg::num2(g.cfg.pad_deadzone)), tr(S_what_pad_deadzone));
}

// the tilt stick's angles in degrees (ancora_tilt.h); the full one stays past the dead one
void set_tilt_dead(int hand, float v) {
    TiltSettings& ts = g.cfg.tilt[hand];
    ts.dead = std::min((int)std::lround(std::fmax(0.0f, std::fmin(kGyroDeadMax, v))), ts.full - 1);
}

void set_tilt_full(int hand, float v) {
    TiltSettings& ts = g.cfg.tilt[hand];
    ts.full = std::max((int)std::lround(std::fmax(kGyroFullMin, std::fmin(kGyroFullMax, v))), ts.dead + 1);
}

// the stuck limit the user sets, in stick reach (ancora_tilt.h), to 0.01; never under
// stuck_floor of the saved center, where the driver would raise it anyway
void set_tilt_limit(int hand, float v) {
    float lo = std::ceil(std::fmax(kStuckLimitMin, std::fmin(tilt_limit_floor(hand), kStuckLimitMax)) * 100 - 1e-3f) / 100;
    g.cfg.tilt[hand].limit = std::fmax(lo, std::round(std::fmax(kStuckLimitMin, std::fmin(kStuckLimitMax, v)) * 100) / 100);
}

// setting a limit ends learning it
void commit_tilt_limit(int hand) {
    ensure_file();
    TiltSettings& ts = g.cfg.tilt[hand];
    bool ok = write_key(g_ini, hand_key(hand, "_tilt_limit"), ancfg::num2(ts.limit));
    if (ok && ts.limit_learn) ok = write_key(g_ini, hand_key(hand, "_tilt_limit_learn"), "0");
    if (ok) ts.limit_learn = false;
    committed(ok, tr(S_set_stuck_limit));
}

void commit_tilt(int hand, const char* suffix, int v, Str what) {
    ensure_file();
    committed(write_key(g_ini, hand_key(hand, suffix), std::to_string(v)), tr(what));
}

// ---- sliders: by their region id; hand is 0 for the gamepad deadzone ----------------------------
bool is_slider(Id id) { return id == ID_SLIDER || id == ID_AVERAGE || id == ID_CURVE || id == ID_PAD_DZ || id == ID_TILT_DEAD || id == ID_TILT_FULL ||
                         id == ID_TILT_LIMIT || id == ID_RULE_AFTER; }

// the slider's knob at fraction (0..1) of its track
void slider_set(Id id, int hand, float fraction) {
    if (id == ID_AVERAGE) set_average(hand, fraction * kMaxAverageMs);
    else if (id == ID_CURVE) set_curve(hand, fraction * kMaxCurve);
    else if (id == ID_PAD_DZ) set_pad_deadzone(fraction * kPadDeadzoneMax);
    else if (id == ID_TILT_DEAD) set_tilt_dead(hand, fraction * kGyroDeadMax);
    else if (id == ID_TILT_FULL) set_tilt_full(hand, kGyroFullMin + fraction * (kGyroFullMax - kGyroFullMin));
    else if (id == ID_TILT_LIMIT) set_tilt_limit(hand, kStuckLimitMin + fraction * (kStuckLimitMax - kStuckLimitMin));
    else if (id == ID_RULE_AFTER) rule_set_after(kRuleSliderMin + fraction * (kRuleSliderMax - kRuleSliderMin));
    else set_deadzone(hand, fraction * 0.95f);
}

// one step up (more) or down, for the keyboard's Left and Right
void slider_step(Id id, int hand, bool more) {
    float d = more ? 1.0f : -1.0f;
    if (id == ID_AVERAGE) set_average(hand, g.cfg.hand[hand].average_ms + 25.0f * d);
    else if (id == ID_CURVE) set_curve(hand, g.cfg.hand[hand].curve + 0.05f * d);
    else if (id == ID_PAD_DZ) set_pad_deadzone(g.cfg.pad_deadzone + 0.05f * d);
    else if (id == ID_TILT_DEAD) set_tilt_dead(hand, g.cfg.tilt[hand].dead + d);
    else if (id == ID_TILT_FULL) set_tilt_full(hand, g.cfg.tilt[hand].full + d);
    else if (id == ID_TILT_LIMIT) set_tilt_limit(hand, tilt_limit_shown(hand, GetTickCount64()) + 0.05f * d);
    else if (id == ID_RULE_AFTER) rule_set_after((rule_chosen() ? rule_chosen()->after_ms : kRuleAfterMs) + 100 * d);
    else set_deadzone(hand, g.cfg.hand[hand].deadzone + 0.05f * d);
}

void slider_commit(Id id, int hand) {
    if (id == ID_AVERAGE) commit_average(hand);
    else if (id == ID_CURVE) commit_curve(hand);
    else if (id == ID_PAD_DZ) commit_pad_deadzone();
    else if (id == ID_TILT_DEAD) commit_tilt(hand, "_tilt_dead", g.cfg.tilt[hand].dead, S_set_deadzone);
    else if (id == ID_TILT_FULL) commit_tilt(hand, "_tilt_full", g.cfg.tilt[hand].full, S_set_tilt_full);
    else if (id == ID_TILT_LIMIT) commit_tilt_limit(hand);
    else if (id == ID_RULE_AFTER) rule_commit_after();
    else commit_deadzone(hand);
}

// slider position (0..1) to the dragged setting
void set_dragged(float fraction) { slider_set((Id)g.drag_id, g.drag_hand, fraction); }

// a drag ends where the knob is: the button let go, or another window took the mouse
void slider_release() {
    if (g.drag_hand < 0) return;
    int hand = g.drag_hand;
    g.drag_hand = -1;        // before ReleaseCapture, whose WM_CAPTURECHANGED comes back here
    ReleaseCapture();
    slider_commit((Id)g.drag_id, hand);
    redraw();
}

// text on the clipboard; false when there is none to put or the clipboard is busy
bool clipboard_put(const std::wstring& s) {
    if (s.empty() || !OpenClipboard(g.hwnd)) return false;
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t))) {
        std::memcpy(GlobalLock(mem), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(mem);
        ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

std::wstring clipboard_text() {
    std::wstring s;
    if (!OpenClipboard(g.hwnd)) return s;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
        if (const wchar_t* p = (const wchar_t*)GlobalLock(h)) {
            s = p;
            GlobalUnlock(h);
        }
    CloseClipboard();
    return s;
}

void copy_diagnostics() {
    std::wstring d = std::wstring(L"ancora ") + ANCORA_VERSION + L" diagnostics\r\nconfig: " + g_ini + L"\r\nlog: " + g.log_path + L"\r\n";
    d += g.steamvr ? L"SteamVR running\r\n" : L"SteamVR off\r\n";
    d += g.registered ? L"driver registered\r\n" : L"driver not registered\r\n";
    if (g_live.version && g_live.version != ANCORA_STATE_VERSION)
        d += L"driver and panel are from different versions: state " + std::to_wstring(g_live.version) + L", the panel reads " +
             std::to_wstring(ANCORA_STATE_VERSION) + L"\r\n";
    d += L"language " + g.lang.info.code + L" (setting " + lang_setting(g.cfg) + L"), " +
         std::to_wstring(g.lang.missing()) + L" strings missing" + (g.lang.error.empty() ? std::wstring() : L", " + g.lang.error) + L"\r\n";
    if (!g.profile.empty()) d += L"profile " + widen(g.profile) + (g.profile_changed ? L" (changed)\r\n" : L"\r\n");
    for (int i = 0; i < 2; ++i) {
        const AncoraHandState& h = g_live.snap.hand[i];
        d += widen(ancfg::kHandKey[i]) + L": " + widen(h.model) +
             fmt2(L" tracked=%.0f touch=%.0f", h.tracked, h.touch) + fmt1(L" sensor_ignored=%.0f", h.gate_suspect) +
             fmt2(L" click=%.0f click_count=%.0f", h.click, h.click_count) +
             (h.last_click_ms ? fmt1(L" last_click_ms_ago=%.0f", (float)(g_live.snap.tick_ms - h.last_click_ms))
                               : std::wstring(L" last_click=never")) +
             fmt1(L" mirror_active=%.0f", h.mirror_active) + fmt1(L" tilt_stick=%.0f", h.tilt_stick) +
             fmt1(L" position=%.0f", h.position) + fmt1(L" stuck_watch=%.0f", h.stuck_watch) + fmt1(L" stuck_limit=%.2f", h.tilt_limit) +
             L"\r\n";
    }
    for (auto& l : g.log.lines) d += l + L"\r\n";
    if (clipboard_put(d)) note(tr(S_note_copied));
}

// every page change goes through here: the mouse stick's knob is on its own page
// only, so another page lets go of it
void set_page(Page p) {
    if (p != g.page) mouse_end();
    if (p != g.page && g.page == PAGE_PAD) pad_page_close();   // the panel holds no pad open elsewhere
    g.page = p;
}

// a click on the rail's logo: the last clicks before the 8th count down in the
// footer, the 8th shows or hides the extra pages (panel_extras.h)
void extras_click(uint64_t now) {
    int left = g_taps.tap(now);
    if (left > kExtrasCountdown) return;
    if (left) {
        note(sub(tr(g.cfg.extras ? S_note_extras_hide_steps : S_note_extras_steps), {{L"n", std::to_wstring(left)}}));
        return;
    }
    ensure_file();
    bool on = false;
    if (!committed(ancfg::toggle(g_ini, "extras", [](const Config& c) { return c.extras; }, &on), L"", false)) return;
    g.cfg = read_config(g_ini);
    if (!g.cfg.extras && page_extra(g.page)) {
        set_page(PAGE_STATUS);
        g_focus = ID_NAV_STATUS;
        g_focus_hand = 0;
    }
    note(tr(g.cfg.extras ? S_note_extras_on : S_note_extras_off));
}

void activate(Id id, int hand) {
    switch (id) {
    case ID_NAV_STATUS: set_page(PAGE_STATUS); break;
    case ID_NAV_TUNE:   set_page(PAGE_TUNE); break;
    case ID_NAV_DIAG:   set_page(PAGE_DIAG); break;
    case ID_NAV_MOUSE:  set_page(PAGE_MOUSE); break;
    case ID_MOUSE_HAND: if (!g_knob.held) g_knob.hand = hand; break;
    case ID_NAV_PAD:    set_page(PAGE_PAD); break;
    case ID_NAV_GYRO:   set_page(PAGE_GYRO); break;
    case ID_NAV_RULES:  set_page(PAGE_RULES); break;
    case ID_GYRO_HAND:  g_gyro_hand = hand; break;
    case ID_GYRO_PAD:   set_page(PAGE_PAD); g_padp.hand = g_gyro_hand; g_padp.tab = 0; break;
    case ID_PAD_HAND:   // a pick by press belongs to the hand it started for
        g_padp.hand = hand;
        pad_pick_stop();
        break;
    case ID_PAD_ROW:    // 0 None, k + 1 pad k of the list drawn; one that went away since picks nothing
        if (hand <= g_padp.seen.count) pad_choose(g_padp.hand, hand ? g_padp.seen.id[hand - 1] : "");
        break;
    case ID_ONE_CONTROLLER:
        toggle("one_controller", [](const Config& c) { return c.one_controller; }, tr(S_set_one_controller));
        break;
    case ID_PAD_TAB:    pad_pick_stop(); g_padp.tab = hand; break;
    case ID_PAD_MAP:    pad_map_listen(g_padp.hand, hand, GetTickCount64()); break;
    case ID_PAD_UNMAP:  pad_pick_stop(); pad_map_set(g_padp.hand, hand, PB_NONE); break;
    case ID_PAD_STICK:  pad_stick_choose(g_padp.hand, hand); break;
    case ID_PAD_LISTEN:
        if (g_padp.pick.listening()) g_padp.pick.stop();
        else pad_listen(g_padp.hand, GetTickCount64());
        break;
    case ID_MASTER:
        toggle("enable", [](const Config& c) { return c.enable; }, tr(S_what_anchoring));
        break;
    case ID_CENTER_CHECK:
        toggle("center_check", [](const Config& c) { return c.center_check; }, tr(S_set_center_check));
        break;
    case ID_MIRROR:
        toggle("mirror_right_on_left_click", [](const Config& c) { return c.mirror_right_on_left_click; }, tr(S_set_mirror));
        break;
    case ID_TILT:
        if (hand) toggle("right_tilt", [](const Config& c) { return c.tilt[1].on; }, tr(S_set_tilt));
        else toggle("left_tilt", [](const Config& c) { return c.tilt[0].on; }, tr(S_set_tilt));
        break;
    case ID_TILT_AUTO:
        if (hand) toggle("right_tilt_auto", [](const Config& c) { return c.tilt[1].only_stuck; }, tr(S_set_tilt_auto));
        else toggle("left_tilt_auto", [](const Config& c) { return c.tilt[0].only_stuck; }, tr(S_set_tilt_auto));
        break;
    case ID_TILT_LEARN:
        // learned off: the set limit starts where the learned one is now, so the ring stays put
        if (g.cfg.tilt[hand].limit_learn && g_live.snap.hand[hand].tilt_limit > 0) {
            set_tilt_limit(hand, g_live.snap.hand[hand].tilt_limit);
            ensure_file();
            write_key(g_ini, hand_key(hand, "_tilt_limit"), ancfg::num2(g.cfg.tilt[hand].limit));
        }
        if (hand) toggle("right_tilt_limit_learn", [](const Config& c) { return c.tilt[1].limit_learn; }, tr(S_set_stuck_learn));
        else toggle("left_tilt_limit_learn", [](const Config& c) { return c.tilt[0].limit_learn; }, tr(S_set_stuck_learn));
        break;
    case ID_CORRECT:
        if (hand) toggle("right", [](const Config& c) { return c.hand[1].enable; }, tr(S_hand_right));
        else toggle("left", [](const Config& c) { return c.hand[0].enable; }, tr(S_hand_left));
        break;
    case ID_GATE:
        if (hand) toggle("right_touch_gate", [](const Config& c) { return c.hand[1].touch_gate; }, tr(S_what_right_gate));
        else toggle("left_touch_gate", [](const Config& c) { return c.hand[0].touch_gate; }, tr(S_what_left_gate));
        break;
    case ID_PROFILE: profile_menu(); break;
    case ID_SHEET_OK: sheet_ok(); break;
    case ID_SHEET_CANCEL: sheet_close(); break;
    case ID_TUNE_HAND:  if (g_tune.hand != hand) tune_reset(hand); break;
    case ID_TUNE_START: tune_start(); g_tune.blocked = g.cfg.hand[g_tune.hand].blocked; break;
    case ID_TUNE_RESET: tune_reset(g_tune.hand); break;
    case ID_TUNE_APPLY: {
        // the center and shape go with the deadzone measured around them: a stick
        // that now rests at 0,0 drops an earlier center, a round result a shape
        HandConfig& hc = g.cfg.hand[g_tune.hand];
        hc.center = g_tune.result.centered ? g_tune.result.center : CenterOffset{};
        hc.deadzone_shape = g_tune.result.shape;
        set_deadzone(g_tune.hand, g_tune.result.suggested);
        ensure_file();
        committed(write_tune(g_ini, g_tune.hand, hc), tr(g_tune.hand ? S_what_right_deadzone : S_what_left_deadzone));
        // back to the start of the Tune page, on Measure edge: the usual next step,
        // and the one a new center asks for, since the stretch is measured centered
        tune_reset(g_tune.hand);
        g_focus = ID_TUNE_EDGE;
        g_focus_hand = 0;
        break;
    }
    case ID_REST_TUNE:   // the card's "rests away from its center" line
        set_page(PAGE_TUNE);
        if (g_tune.hand != hand || !tune_measuring()) tune_reset(hand);
        break;
    case ID_TUNE_REST_APPLY: {
        // the rest point the driver found becomes the center; then Measure edge,
        // since the stretch is measured on the centered stick
        int i = g_tune.hand;
        const AncoraHandState& h = g_live.snap.hand[i];
        if (!h.rest_moved || !g.cfg.center_check) break;
        g.cfg.hand[i].center = center_clamped(h.rest_x, h.rest_y);
        ensure_file();
        committed(write_center(g_ini, i, g.cfg.hand[i].center), tr(i ? S_hand_right : S_hand_left));
        tune_reset(i);
        g_focus = ID_TUNE_EDGE;
        g_focus_hand = 0;
        break;
    }
    case ID_TUNE_CENTER_CLEAR:
        g.cfg.hand[g_tune.hand].center = CenterOffset{};
        ensure_file();
        committed(write_center(g_ini, g_tune.hand, CenterOffset{}), tr(g_tune.hand ? S_hand_right : S_hand_left));
        break;
    case ID_TUNE_EDGE: tune_start_edge(g.cfg.hand[g_tune.hand].center); break;
    case ID_TUNE_EDGE_FINISH: tune_finish_edge_early(); break;
    case ID_EDGE_ON:
        if (!g.cfg.hand[hand].edge.on) {   // nothing measured yet: open the Tune page on this hand
            set_page(PAGE_TUNE);
            if (g_tune.hand != hand || !tune_measuring()) tune_reset(hand);
            break;
        }
        if (hand) toggle("right_edge_on", [](const Config& c) { return c.hand[1].edge_on; }, tr(S_what_right_edge));
        else toggle("left_edge_on", [](const Config& c) { return c.hand[0].edge_on; }, tr(S_what_left_edge));
        break;
    case ID_TUNE_EDGE_APPLY:
    case ID_TUNE_EDGE_CLEAR: {
        int i = g_tune.hand;
        g.cfg.hand[i].edge = id == ID_TUNE_EDGE_APPLY ? g_tune.edge_result : EdgeReach{};
        if (id == ID_TUNE_EDGE_APPLY) g.cfg.hand[i].edge_on = true;   // a fresh measurement is meant to be used
        ensure_file();
        committed(write_edge(g_ini, i, g.cfg.hand[i].edge), tr(i ? S_what_right_edge : S_what_left_edge));
        if (id == ID_TUNE_EDGE_APPLY) tune_reset(i);
        break;
    }
    case ID_LANG:     language_menu(); break;
    case ID_RAIL_UPDATE: upd_open(); break;
    case ID_CHECK_UPDATE: upd_check(true); break;
    case ID_UPD_CLOSE: upd_close(); break;
    case ID_UPD_GROUP: {
        std::wstring k = group_key(g_upd.rel[hand]);
        auto it = std::find(g_upd.groups_open.begin(), g_upd.groups_open.end(), k);
        if (it == g_upd.groups_open.end()) g_upd.groups_open.push_back(k);
        else g_upd.groups_open.erase(it);
        break;
    }
    case ID_UPD_VER:  g_upd.expanded[hand] = 1; g_upd.scroll_to = hand; break;
    case ID_UPD_CARD: g_upd.expanded[hand] = !g_upd.expanded[hand]; break;
    case ID_UPD_WIDE: g_upd.wide = !g_upd.wide; break;
    case ID_UPD_ALL:  ShellExecuteW(g.hwnd, L"open", upd::kReleasesPage, nullptr, nullptr, SW_SHOW); break;
    case ID_UPD_SITE: ShellExecuteW(g.hwnd, L"open", L"https://poipoisiophina.github.io/ancora/", nullptr, nullptr, SW_SHOW); break;
    case ID_UPD_HELP:
        ShellExecuteW(g.hwnd, L"open", L"https://poipoisiophina.github.io/ancora/troubleshooting.html", nullptr, nullptr, SW_SHOW);
        break;
    case ID_UPD_SKIP: upd_skip_toggle(); break;
    case ID_UPD_NOW:  upd_download(false); break;
    case ID_UPD_MORE: update_menu(); break;
    case ID_TOAST_OPEN: upd_open(); break;
    case ID_TOAST_CLOSE:
        g_upd.toast_closed = toast_key();
        g_focus = ID_NAV_STATUS;
        g_focus_hand = 0;
        break;
    case ID_COPY:     copy_diagnostics(); break;
    case ID_OPEN_CFG: ensure_file(); ShellExecuteW(g.hwnd, L"open", L"notepad.exe", g_ini.c_str(), nullptr, SW_SHOW); break;
    case ID_OPEN_LOG:
        if (g.log_path.empty()) note(tr(S_note_no_log));
        else ShellExecuteW(g.hwnd, L"open", L"notepad.exe", g.log_path.c_str(), nullptr, SW_SHOW);
        break;
    default: rule_action(id, hand); break;
    }
}

const Region* hit_at(float x, float y) {
    for (auto it = g_regions.rbegin(); it != g_regions.rend(); ++it)
        if (inside(it->r, x, y)) return &*it;
    return nullptr;
}

void move_focus(int step) {
    if (g_regions.empty()) return;
    int n = (int)g_regions.size(), cur = -1;
    for (int i = 0; i < n; ++i)
        if (g_regions[i].id == g_focus && g_regions[i].hand == g_focus_hand) cur = i;
    int next = cur < 0 ? 0 : (cur + step + n) % n;
    g_focus = g_regions[next].id;
    g_focus_hand = g_regions[next].hand;
}
