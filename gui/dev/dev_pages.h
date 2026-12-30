// dev_pages.h
// Part of ancora_dev.cpp: the preview pages.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// A preview is a page with the state that makes it worth a picture. A new one is a
// function that sets that state and a line in kPreviews.

// what every preview with --fake starts from
Tune drift_tune() {   // a finished tune of the drifting left stick
    Tune t;
    t.hand = 0;
    float px[12] = {.11f, .15f, .07f, .17f, .12f, .05f, .2f, .09f, .14f, .03f, .17f, .08f};
    float py[12] = {.31f, .37f, .27f, .33f, .4f, .21f, .38f, .35f, .29f, .16f, .41f, .31f};
    for (int k = 0; k < 12; ++k) t.pts.push_back({px[k], py[k]});
    t.result = tune_compute(t.pts, 0, 300, true);
    t.stage = TUNE_REVIEW;
    t.flicks = kFlicks;
    return t;
}

Tune edge_tune() {    // a finished edge measurement of a right stick short toward forward left
    Tune t;
    t.hand = 1;
    for (int b = 0; b < kEdgeBins; ++b) {
        float deg = b * 360.0f / kEdgeBins, d = std::fabs(deg - 150.0f);
        if (d > 180) d = 360 - d;
        t.edge.bin[b] = d >= 80 ? 0.999f : 0.65f + 0.349f * d / 80.0f;
    }
    for (int b = 0; b < kEdgeBins; ++b) { t.edge.passes[b] = kEdgePasses; t.edge.start[b] = t.edge.bin[b]; }
    t.edge_result = t.edge.result();
    t.stage = TUNE_EDGE_REVIEW;
    return t;
}

void saved_note(const std::wstring& s) {
    note(s);
    g.note_until = ~0ull;
}
void saved_note(Str what) { saved_note(sub(tr(S_note_saved), {{L"what", tr(what)}})); }

const uint64_t kFakeStart = 50000, kFakeStep = 33;
const int kFakeFrames = 60;   // two seconds of history at 30 Hz

void fake_panel() {
    g.cfg.enable = true; g.cfg.hand[0] = {true, true, 0.0f, 0}; g.cfg.hand[1] = {true, false, 0.20f, 100};
    g.cfg.center_check = true;   // the pictures show the rest point hints
    float rad[kDzSectors];       // the right stick: a deadzone wide toward forward left, and a curve
    for (int k = 0; k < kDzSectors; ++k) {
        float c = std::fmax(0.0f, std::cos((k - 6) * 3.14159265f / 8));
        rad[k] = 0.05f + 0.15f * c * c;
    }
    g.cfg.hand[1].deadzone_shape = dz_shape_from(rad, 0.20f);
    g.cfg.hand[1].curve = 0.30f;
    g.cfg.hand[1].edge = edge_tune().edge_result;
    g.steamvr = true; g.registered = true;
    for (int k = 0; k < kFakeFrames; ++k) {
        fake_state(kFakeStart + k * kFakeStep);
        for (int i = 0; i < 2; ++i) push_trail(i, g_live.snap.hand[i].raw_x, g_live.snap.hand[i].raw_y, g_live.snap.tick_ms);
    }
    g_sys.clock = [] { return g_live.snap.tick_ms; };   // the frame shows the moment of the last reading
    g_upd.toast_since = 1;                              // long enough ago: the notice has slid in
    g_live.rate[0] = 498; g_live.rate[1] = 501;
    g.log.tables = 5; g.log.generation = 3; g.log.replayed = 27;
    g.log.gen_time = L"20:34:04"; g.log.config_time = L"20:34:04";
    g.log.lines = {L"20:12:31  found IVRDriverInput_005", L"20:12:31  patched 5 input interface table(s)",
                   L"20:34:04  config enable=1 left=1 gate=1 dz=0.00 right=1 gate=0 dz=0.20",
                   L"20:34:04  tracking left /input/joystick/x of Oculus Quest3 (Left Controller)",
                   L"20:34:04  tracking right /input/joystick/x of Oculus Quest3 (Right Controller)",
                   L"20:34:04  logic loaded, generation 3, replayed 27 component(s)"};
    g_tune = drift_tune();
    g.profiles = {"Racing", "Social"};   // the rail's profile button
    g.profile = "Racing";
    g.profile_changed = true;
    saved_note(S_what_right_deadzone);
}

// ---- Tune ---------------------------------------------------------------------------------
void page_edge() { g_tune = edge_tune(); }

void page_tune_idle() {   // the start of the page with every action on offer
    g_tune = Tune{};
    g_tune.hand = 1;
    g.cfg.hand[1].center = center_clamped(0.44f, -0.17f);
}

void page_edge_part() {   // a worn right stick that never gets to the upper left, centered where it rests
    g_tune = Tune{};
    g_tune.hand = 1;
    HandConfig& c = g.cfg.hand[1];
    c.center = center_clamped(0.453f, -0.213f);
    c.edge = EdgeReach{};
    c.edge.on = true;
    for (int k = 0; k < kEdgeSectors; ++k) {
        c.edge.missing[k] = k >= 12 && k <= 37;
        c.edge.r[k] = c.edge.missing[k] ? 1.0f : k == 10 || k == 11 ? 0.62f : k == 9 ? 0.78f : k >= 38 && k < 46 ? 0.49f + (k - 38) * 0.064f : 0.995f;
    }
}

// ---- extra pages --------------------------------------------------------------------------
void page_mouse() {       // the knob held up and to the right
    g.cfg.extras = true;
    g_knob.held = true;
    g_knob.x = 0.42f;
    g_knob.y = 0.55f;
    for (AncoraHandState& h : g_live.snap.hand) { h.out_x = g_knob.x; h.out_y = g_knob.y; }
    saved_note(tr(S_note_extras_on));
}

// two pads, the left stick of the DualSense pushed for the left controller; buttons held
void fake_pads(decltype(PadReading::buttons) buttons) {
    static PadListSource pads;
    PadList l;
    l.count = 2;
    strcpy_s(l.id[0], "xinput:0");
    strcpy_s(l.name[0], "Controller (Xbox One For Windows)");
    strcpy_s(l.id[1], "hid:054c:0ce6");
    strcpy_s(l.name[1], "DualSense Wireless Controller");
    l.read[0].connected = l.read[1].connected = true;
    l.read[1].lx = 0.48f;
    l.read[1].ly = 0.66f;
    l.read[1].buttons = buttons;
    pads.set(l);
    g_pad_src = &pads;
    g.cfg.extras = true;
    g.cfg.hand[0].pad_device = "hid:054c:0ce6";
    g.cfg.hand[0].pad = PAD_LEFT;
    g.cfg.hand[1].pad_device = "xinput:0";
    g.cfg.hand[1].pad = PAD_RIGHT;
    pad_page_tick(kFakeStart + kFakeFrames * kFakeStep);
    AncoraHandState& h = g_live.snap.hand[0];
    h.pad = PAD_LEFT;
    h.pad_found = 1;
    h.pad_active = pad_map(g.cfg.pad_deadzone, l.read[1].lx, l.read[1].ly, h.out_x, h.out_y);
    g_live.snap.hand[1].pad = PAD_RIGHT;
    g_live.snap.hand[1].pad_found = 1;
    saved_note(S_what_left_pad);
}
void page_pad() { fake_pads(0); }
void page_pad_buttons() { // its buttons tab, R1 held
    g_padp.tab = 1;
    g.cfg.hand[0].pad_buttons = pad_buttons_parse(0, "x:west,y:north,trigger:r2,grip:r1,menu:home");
    fake_pads(pad_bit(PB_R1));
}

// a stick caught at its rim
void caught_stick(int hand, bool thumb) {
    g_gyro_hand = hand;
    g.cfg.extras = true;
    g.cfg.tilt[hand].on = true;
    AncoraHandState& h = g_live.snap.hand[hand];
    h.raw_x = 0.93f; h.raw_y = -0.36f;
    h.out_x = thumb ? 0.52f : 0.0f;   // thumb on: the controller is tilted to the right
    h.out_y = thumb ? 0.18f : 0.0f;
    h.touch = thumb;
    h.tilt_stick = h.stuck_watch = 2;
    h.tilt_limit = 0.61f;
    saved_note(S_set_tilt);
}
void page_gyro() { caught_stick(1, true); }
void page_gyro_left() { caught_stick(0, true); }
void page_gyro_stuck() { caught_stick(1, false); }        // thumb off: the hint what to do
void page_gyro_left_stuck() { caught_stick(0, false); }

void page_gyro_pad() { caught_stick(1, true); g_live.snap.hand[1].pad_active = 1; }   // the gamepad comes first
void page_gyro_pad_left() { caught_stick(0, true); g_live.snap.hand[0].pad_active = 1; }

// ---- rules --------------------------------------------------------------------------------
void fake_rules(const std::string& text, int at) {
    g.cfg.extras = true;
    g.cfg.hand[0].pad_device = "hid:054c:0ce6";
    g_rulep = RulesPage{};
    rules_refresh(text);
    rule_choose(at);
    g.note_until = 0;
}
std::string example_rules() {
    std::string s;
    for (int k = 0; k < (int)std::size(kRuleExamples); ++k) {
        Rule r = rule_example(k);
        r.on = k != 1;
        s = rule_append(s, r);
    }
    return s;
}
void page_rules() { fake_rules(example_rules(), 0); }
void page_rules_swap() { fake_rules(example_rules(), 3); }
void page_rules_off() { fake_rules(example_rules(), 1); }
void page_rules_empty() { fake_rules("", 0); }
void page_rules_new() { page_rules(); g_focus = ID_RULE_NEW; rule_action(ID_RULE_NEW, 0); }
void page_rules_mode() { page_rules(); rule_action(ID_RULE_MODE, 0); }
void page_rules_when() { page_rules(); rule_action(ID_RULE_WHEN, 0); }
void page_rules_listen() { page_rules_when(); pick_listen(GetTickCount64()); }
void page_rules_when_no_pad() { page_rules(); g.cfg.hand[0].pad_device = ""; rule_action(ID_RULE_WHEN, 0); }
void page_rules_to() { page_rules(); rule_action(ID_RULE_TO, 0); }
void page_rules_value() { page_rules(); rule_action(ID_RULE_FROM, 0); }
void page_rules_stick() { page_rules_swap(); rule_action(ID_RULE_FROM, 0); }
void page_rules_delete() { page_rules(); rule_action(ID_RULE_DELETE, 0); }
void page_rules_name() { page_rules(); rule_action(ID_RULE_NAME, 0); }
void page_rules_broken() { fake_rules(example_rules() + "[rule My own]\nwhen=right.q\ndo=left.x=1\n", 4); }
void page_rules_time(int mode) {
    page_rules();
    Rule& r = g_rulep.list[0];
    r.mode = mode;
    r.after_ms = 1200;
}
void page_rules_long() { page_rules_time(RULE_LONG); }
void page_rules_tap() { page_rules_time(RULE_TAP); }
void page_rules_full() {   // more rules, buttons and results than fit
    std::string s = example_rules();
    for (int k = 1; k < 9; ++k) s += "[rule Rule " + std::to_string(k) + "]\non=0\nwhen=pad.b3\ndo=left.x=1\n";
    fake_rules(s + "[rule Everything]\nwhen=left.x+left.grip+right.trigger+right.stick+-left.stick.y+pad.up+pad.lx+right.grip\nhide=1\n"
                   "do=left.trigger=0.5, right.trigger+=pad.r2, left.stick.x=-right.stick.y, right.stick.y=-1, left.grip=-right.stick.x, right.b=0\n", 12);
}

void page_rules_full_long() { page_rules_full(); g_rulep.list[12].mode = RULE_LONG; }

// ---- updates ------------------------------------------------------------------------------
void page_update_offer() {        // the rail's offer and the notice
    upd::parse_releases(kFakeReleases, g_upd.rel);
    g_upd.installed = upd::parse_version("0.2.6");
}
void page_update() { page_update_offer(); upd_open(); }
void page_update_ready() {        // that release staged for the next start of SteamVR
    g_upd.staged = L"v0-2-7-20261218040941";
    g_upd.staged_version = staged_version(g_upd.staged);
    page_update_offer();
}
void page_update_ready_window() { page_update_ready(); upd_open(); }

// ---- profile sheets -----------------------------------------------------------------------
void name_sheet(const wchar_t* typed, bool tried = false) {
    sheet_open_name();
    g_sheet.field.set(typed);
    g_sheet.tried = tried;
}
void page_profile_name() { name_sheet(L"Weekend"); }
void page_profile_name_bad() { name_sheet(L"Track [1]", true); }   // breaks the rule
void page_profile_name_exists() { name_sheet(L"racing"); }
void page_profile_delete() { sheet_open_delete(g.profile.empty() ? "Racing" : g.profile); }

struct Preview {
    const wchar_t* name;
    Page page;
    void (*set)();      // nullptr: the page as fake_panel or the real state leaves it
    bool fake_only;     // set makes up live state, so only with --fake
};
const Preview kPreviews[] = {
    {L"status", PAGE_STATUS, nullptr, false},
    {L"tune", PAGE_TUNE, nullptr, false},
    {L"tune-idle", PAGE_TUNE, page_tune_idle, true},
    {L"edge", PAGE_TUNE, page_edge, true},
    {L"edge-part", PAGE_TUNE, page_edge_part, true},
    {L"status-edge-part", PAGE_STATUS, page_edge_part, false},
    {L"diag", PAGE_DIAG, nullptr, false},
    {L"mouse", PAGE_MOUSE, page_mouse, true},
    {L"pad", PAGE_PAD, page_pad, true},
    {L"pad-buttons", PAGE_PAD, page_pad_buttons, true},
    {L"gyro", PAGE_GYRO, page_gyro, true},
    {L"gyro-left", PAGE_GYRO, page_gyro_left, true},
    {L"gyro-stuck", PAGE_GYRO, page_gyro_stuck, true},
    {L"gyro-left-stuck", PAGE_GYRO, page_gyro_left_stuck, true},
    {L"gyro-pad", PAGE_GYRO, page_gyro_pad, true},
    {L"gyro-pad-left", PAGE_GYRO, page_gyro_pad_left, true},
    {L"rules", PAGE_RULES, page_rules, true},
    {L"rules-swap", PAGE_RULES, page_rules_swap, true},
    {L"rules-off", PAGE_RULES, page_rules_off, true},
    {L"rules-empty", PAGE_RULES, page_rules_empty, true},
    {L"rules-new", PAGE_RULES, page_rules_new, true},
    {L"rules-mode", PAGE_RULES, page_rules_mode, true},
    {L"rules-when", PAGE_RULES, page_rules_when, true},
    {L"rules-listen", PAGE_RULES, page_rules_listen, true},
    {L"rules-when-no-pad", PAGE_RULES, page_rules_when_no_pad, true},
    {L"rules-to", PAGE_RULES, page_rules_to, true},
    {L"rules-value", PAGE_RULES, page_rules_value, true},
    {L"rules-stick", PAGE_RULES, page_rules_stick, true},
    {L"rules-delete", PAGE_RULES, page_rules_delete, true},
    {L"rules-name", PAGE_RULES, page_rules_name, true},
    {L"rules-broken", PAGE_RULES, page_rules_broken, true},
    {L"rules-full", PAGE_RULES, page_rules_full, true},
    {L"rules-long", PAGE_RULES, page_rules_long, true},
    {L"rules-tap", PAGE_RULES, page_rules_tap, true},
    {L"rules-full-long", PAGE_RULES, page_rules_full_long, true},
    {L"update", PAGE_STATUS, page_update, false},
    {L"update-rail", PAGE_STATUS, page_update_offer, false},
    {L"update-toast", PAGE_STATUS, page_update_offer, false},
    {L"update-ready", PAGE_STATUS, page_update_ready, false},
    {L"update-ready-window", PAGE_STATUS, page_update_ready_window, false},
    {L"profile-name", PAGE_STATUS, page_profile_name, false},
    {L"profile-name-bad", PAGE_STATUS, page_profile_name_bad, false},
    {L"profile-name-exists", PAGE_STATUS, page_profile_name_exists, false},
    {L"profile-delete", PAGE_STATUS, page_profile_delete, false},
};

const Preview* find_preview(const std::wstring& name) {
    for (const Preview& p : kPreviews) if (name == p.name) return &p;
    return nullptr;
}

// the mouse has rested on settings row n of the right card: its tip shows. Needs a drawn
// frame, which lists the rows
void hover_tip(int n) {
    g_tip_dismissed = false;
    g_hover_since = 0;
    for (const Tip& t : g_tips)
        if (t.hand == 1 && n-- == 0) { g_hover_key = tip_key(t); return; }
}

struct Shot {
    std::wstring out, page, lang, kbd;
    bool fake = false;
    int tip = -1;
};

// one frame into a png, and any text that does not fit its space to the console
int screenshot(const Shot& shot) {
    const Preview* p = find_preview(shot.page);
    if (!p) {
        std::printf("no page %s; pages:", utf8_text(shot.page).c_str());
        for (const Preview& k : kPreviews) std::printf(" %ls", k.name);
        std::printf("\n");
        return 2;
    }
    KbdOverride layout(shot.kbd);
    create_resources();
    g.cfg = read_config(g_ini);
    g.ini_time = file_time(g_ini);   // refresh_slow below must not re-read it and undo --lang
    apply_language(shot.lang.empty() ? lang_setting(g.cfg) : shot.lang);
    g.page = p->page;
    g_upd.installed = upd::parse_version(ancfg::utf8(ANCORA_VERSION));
    if (shot.fake) fake_panel();
    else { refresh_slow(); live_poll(); }
    if (p->set && (shot.fake || !p->fake_only)) p->set();

    UINT W = (UINT)(kW * 1.5f), H = (UINT)(kH * 1.5f);
    IWICImagingFactory* wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    IWICBitmap* bmp = nullptr;
    wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    if (shot.tip >= 0) { draw_frame(bmp, 144); hover_tip(shot.tip); }
    g_sys.overflow = list_overflow;
    HRESULT hr = draw_frame(bmp, 144);
    bool ok = save_png(wic, bmp, W, H, shot.out);
    std::wprintf(L"screenshot %ls (%ux%u) language %ls draw hr=0x%08lx\n", shot.out.c_str(), W, H,
                 g.lang.info.code.c_str(), (unsigned long)hr);
    if (!g.lang.error.empty()) std::wprintf(L"language error: %ls\n", g.lang.error.c_str());
    std::printf("keys: %s\n", utf8_text(g.key_tab + L" / " + g.key_enter + L" / " + g.key_esc).c_str());
    for (auto& o : g_overflow) std::printf("overflow: %s\n", utf8_text(o).c_str());
    return SUCCEEDED(hr) && ok ? 0 : 1;
}
