// panel_extras.h
// Part of ancora_panel.h: the extra pages, the mouse stick, the gamepad and the
// controller gyro.
// The extra pages stay out of the rail until its logo is clicked 8 times in a row
// (extras= in ancora.ini, LogoTaps below); 8 more clicks hide them again.
// The mouse stick (ancora_mouse.h), for a controller whose stick no longer works:
// a knob on its page, dragged with the mouse, takes over the chosen controller's
// stick while it is held. The drag counts from where the knob was grabbed, so a grab
// never makes the stick jump, and past the rim it holds full push. The mouse is read
// only through this window's messages, captured while the button is down; the
// logic dll sends the knob as that controller's stick, so the game gets it while
// its window is in the background.
// The gamepad (ancora_pad.h): a pad's stick moves the chosen controller's stick while
// it is pushed. Its page picks the pad (from the list, or by a button pressed on it),
// which of its sticks, and the deadzone, and on its second tab which of the pad's buttons
// press the controller's; the logic dll reads the pad. The page reads
// the pads too, for the list and the live values, and only while it shows.
// The controller gyro: each controller's tilt stick (ancora_tilt.h) with its two angles,
// and for the right one one-handed play, all for a stick that no longer works.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- unlock: 8 clicks on the rail's logo ------------------------------------------------------
const int kExtrasClicks = 8;
const int kExtrasCountdown = 3;        // the last clicks before the 8th count down in the footer
const uint64_t kExtrasGapMs = 1500;    // a longer pause between two clicks starts the count again

struct LogoTaps {
    int count = 0;
    uint64_t last = 0;

    // a click at now: how many more the 8 still need, 0 when this one completed them
    // (and the count starts again)
    int tap(uint64_t now) {
        if (count && now - last > kExtrasGapMs) count = 0;
        last = now;
        if (++count < kExtrasClicks) return kExtrasClicks - count;
        count = 0;
        return 0;
    }
};
LogoTaps g_taps;

// the pages only the unlock shows
bool page_extra(Page p) { return p == PAGE_MOUSE || p == PAGE_PAD || p == PAGE_GYRO || p == PAGE_RULES; }

// ---- mouse stick: the block for the logic dll ------------------------------------------------
// The panel is the block's only writer (ancora_mouse.h). The section and the event are
// made on the first write and kept; a part that failed is tried again on the next one.
class MouseBlock {
public:
    MouseBlock() = default;
    ~MouseBlock() { close(); }
    MouseBlock(const MouseBlock&) = delete;
    MouseBlock& operator=(const MouseBlock&) = delete;

    // hand -1: no stick held. Also refreshes the time a held knob is kept for
    bool write(int hand, float x, float y) {
        if (!open()) return false;
        view_->seq = view_->seq + 1;   // odd: write in progress
        MemoryBarrier();
        view_->magic = ANCORA_MOUSE_MAGIC;
        view_->tick_ms = GetTickCount64();
        view_->hand = hand;
        view_->x = hand >= 0 ? x : 0.0f;
        view_->y = hand >= 0 ? y : 0.0f;
        MemoryBarrier();
        view_->seq = view_->seq + 1;   // even: consistent
        if (changed_) SetEvent(changed_);
        return true;
    }

    const AncoraMouse* view() const { return view_; }

private:
    HANDLE map_ = nullptr, changed_ = nullptr;
    AncoraMouse* view_ = nullptr;

    bool open() {
        if (view_) return true;
        if (!map_) map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ANCORA_MOUSE_BYTES, g_sys.mouse_map);
        if (map_) view_ = (AncoraMouse*)MapViewOfFile(map_, FILE_MAP_WRITE, 0, 0, ANCORA_MOUSE_BYTES);
        if (!changed_) changed_ = CreateEventW(nullptr, FALSE, FALSE, g_sys.mouse_event);
        if (!view_) {
            trace("mouse stick shared memory failed %lu", GetLastError());
            return false;
        }
        if (view_->seq & 1) view_->seq = view_->seq + 1;   // an earlier panel stopped mid write
        return true;
    }

    void close() {
        if (view_) UnmapViewOfFile(view_);
        if (map_) CloseHandle(map_);
        if (changed_) CloseHandle(changed_);
        view_ = nullptr;
        map_ = changed_ = nullptr;
    }
};
MouseBlock g_mouse_block;

// ---- mouse stick: the knob -------------------------------------------------------------------
struct MouseKnob {
    int hand = 0;                   // the stick it drives: 0 left, 1 right
    bool held = false;
    // GetAsyncKeyState read the button down during this hold. Only then does an up
    // reading mean let go: input posted to the window, touch and pen may never show
    // the button down there
    bool seen_down = false;
    float grab_x = 0, grab_y = 0;   // where the drag started, layout units, unmirrored
    float x = 0, y = 0;             // -1..1, y up
    float cx = 0, cy = 0, R = 150;  // the pad as last drawn, layout units, unmirrored
};
MouseKnob g_knob;

// the button that sends WM_LBUTTONDOWN is down now. GetAsyncKeyState reads the
// physical buttons, so with the buttons swapped that is the right one
bool mouse_button_down() {
    return GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) < 0;
}

void mouse_send() { g_mouse_block.write(g_knob.held ? g_knob.hand : -1, g_knob.x, g_knob.y); }

// a press at x, y (layout units, unmirrored) grabs the knob when it lies on the
// pad's circle, not in the corners of its square
bool mouse_press(float x, float y) {
    float dx = x - g_knob.cx, dy = y - g_knob.cy;
    if (dx * dx + dy * dy > g_knob.R * g_knob.R) return false;
    g_knob.held = true;
    g_knob.seen_down = mouse_button_down();
    g_knob.grab_x = x;
    g_knob.grab_y = y;
    g_knob.x = g_knob.y = 0;
    SetCapture(g.hwnd);
    mouse_send();
    return true;
}

void mouse_drag(float x, float y) {
    mouse_knob(x - g_knob.grab_x, y - g_knob.grab_y, g_knob.R, g_knob.x, g_knob.y);
    mouse_send();
}

// let go (button up, the button found up on a frame, capture lost, Esc, another
// page, minimised, the tray, the window closed): the stick is the controller's again
void mouse_end() {
    if (!g_knob.held) return;
    g_knob.held = false;   // before ReleaseCapture, whose WM_CAPTURECHANGED comes back here
    g_knob.x = g_knob.y = 0;
    mouse_send();
    if (GetCapture() == g.hwnd) ReleaseCapture();
    redraw();
}

// every frame while the knob is held: the button is up although no button-up came
// here (it went to another desktop, or a tool that injects the mouse lost it), so let
// go; else keep the knob fresh for the logic dll
void mouse_frame() {
    if (!g_knob.held) return;
    bool down = mouse_button_down();
    g_knob.seen_down |= down;
    if (g_knob.seen_down && !down) mouse_end();
    else mouse_send();
}

// ---- mouse stick page --------------------------------------------------------------------------
// laid out like the Tune page: the hand selector at the top, the pad in the left card,
// what the stick does now and how to use the page in the column on the right
void draw_mouse(ID2D1RenderTarget* t, uint64_t now) {
    text(t, tr(S_nav_mouse), g.f_title, 292, 24, kText, 400);
    draw_hand_select(t, g_knob.hand, ID_MOUSE_HAND);
    const AncoraHandState& h = g_live.snap.hand[g_knob.hand];
    // the stick's inputs are known: a broken stick on a driver that only sends
    // changes reads as silent, and the knob still drives it
    bool live = live_now(now), seen = live && (h.tracked & 3) == 3;

    // the pad: physical directions, never mirrored, like the stick plots
    D2D1_RECT_F left = {292, 84, 672, kH - kFootH - 24};
    fill_round(t, left, 18, kCard);
    float R = 150, lcx = (left.left + left.right) / 2, cy = (left.top + left.bottom) / 2;
    float cx = physical(t, lcx);
    g_knob.cx = cx;
    g_knob.cy = cy;
    g_knob.R = R;
    draw_target(t, cx, cy, R, 0, false);
    if (seen && !g_knob.held) circle(t, cx + h.raw_x * R, cy - h.raw_y * R, 7, kRaw, 1, false, 2);
    float kx = cx + g_knob.x * R, ky = cy - g_knob.y * R;
    uint32_t kc = g_knob.held ? kOut : kText;
    if (g_knob.held) line(t, cx, cy, kx, ky, kOut, 3, 0.6f);
    circle(t, kx, ky, 34, kc, 0.16f);
    circle(t, kx, ky, 22, kc);
    unphysical(t);
    D2D1_RECT_F pad = {lcx - R, cy - R, lcx + R, cy + R};
    if (focused(ID_MOUSE_PAD)) ring(t, pad, R);
    region(pad, ID_MOUSE_PAD);

    // what the controller reports and what games get, as on the Tune page's result box
    float x0 = 692, x1 = kW - 32, y = 84, cw = (x1 - x0 - 32) / 2;
    D2D1_RECT_F box = {x0, y, x1, y + 84};
    fill_round(t, box, 14, kCard);
    text(t, seen ? fmt2(L"%+.2f %+.2f", h.raw_x, h.raw_y) : std::wstring(L"--"), g.f_mono_big, x0 + 16, y + 12,
         seen ? kRawText : kDim, cw - 8);
    text(t, tr(S_read_reports), g.f_small, x0 + 16, y + 50, kMuted, cw - 8);
    text(t, seen ? fmt2(L"%+.2f %+.2f", h.out_x, h.out_y) : std::wstring(L"--"), g.f_mono_big, x0 + 16 + cw, y + 12,
         seen ? kOut : kDim, cw - 8);
    text(t, tr(S_read_games), g.f_small, x0 + 16 + cw, y + 50, kMuted, cw - 8);
    y += 104;

    // what the knob does now, then how to reach the pad in the headset
    std::wstring state = tr(S_mouse_hint);
    uint32_t color = kMuted;
    if (!live) { state = tr(S_sub_no_signal); color = kDim; }
    else if (!g.cfg.enable) {
        state = sub(tr(S_mouse_anchoring_off), {{L"what", tr(S_what_anchoring)}, {L"page", tr(S_nav_status)}});
        color = kWarn;
    }
    else if (!seen) { state = tr(S_sub_wake); color = kWarn; }
    para(t, state, g.f_body, x0 + 4, y, x1 - x0 - 8, color, 100);
    y += 120;
    line(t, x0 + 4, y - 14, x1 - 4, y - 14, kLine);
    para(t, tr(S_mouse_tip), g.f_small, x0 + 4, y, x1 - x0 - 8, kDim, kH - kFootH - 24 - y);
}

// ---- gamepad ---------------------------------------------------------------------------------
PadReader g_pad_reader;
PadSource* g_pad_src = &g_pad_reader;   // replaceable: ancora_dev.exe puts a made up list here
const uint64_t kPadPageScanMs = 1000;   // the page looks for new pads this often, and reads them every frame

struct PadPage {
    int hand = 0;                 // the controller whose gamepad the page sets
    uint64_t scanned = 0;         // GetTickCount64 of the last scan, 0 = no pad held open
    PadList seen;                 // the pads as last read: the page's rows, names on the Status card
    PadPick pick;                 // a pick by a button pressed on the pad
    int pick_hand = 0;            // the hand it picks for
    int tab = 0;                  // 0 the pad and its stick, 1 its buttons
    PadButtonPick map_pick;       // a pick of the pad button for one control of hand
    int map_control = 0;          // that control (PadControl)
};
PadPage g_padp;

// pad k of l as the page names it: what it reports itself; two pads with the same
// name get " 1", " 2", ... in list order
std::wstring pad_label(const PadList& l, int k) {
    std::wstring w = widen(std::string(l.name[k], strnlen(l.name[k], kPadNameLen)));
    int same = 0, nth = 0;
    for (int j = 0; j < l.count; ++j)
        if (std::strncmp(l.name[j], l.name[k], kPadNameLen) == 0) { ++same; if (j <= k) ++nth; }
    return iso(same > 1 ? w + L" " + std::to_wstring(nth) : w);
}

// the pad with this id by its name when the page saw it, else by the id
std::wstring pad_name_of(const std::string& id) {
    int k = g_padp.seen.find(id);
    return k >= 0 ? pad_label(g_padp.seen, k) : iso(widen(id));
}

bool pad_picking() { return g_padp.pick.listening() || g_padp.map_pick.on; }
void pad_pick_stop() { g_padp.pick.stop(); g_padp.map_pick.stop(); }

// lets go of every pad the page reads, and of a pick by press; the names stay for the
// Status card
void pad_page_close() {
    if (g_padp.scanned) g_pad_src->close();
    g_padp.scanned = 0;
    pad_pick_stop();
}

// the one pad that may move this hand's stick ("" = none). With no stick chosen yet,
// picking a pad also chooses the one on the hand's own side (pad_first_stick); None
// turns the stick off with it. One ini change
void pad_choose(int hand, const std::string& id) {
    HandConfig& hc = g.cfg.hand[hand];
    const HandConfig& oc = g.cfg.hand[1 - hand];
    int stick = pad_first_stick(hand, hc.pad, id, oc.pad_device, oc.pad);
    ensure_file();
    std::string k = hand_key(hand, "");
    bool ok = ancfg::update(g_ini, [&](const std::string& t) {
        return ancfg::set(ancfg::set(t, (k + "_pad_device").c_str(), id), (k + "_pad").c_str(), pad_stick_name(stick));
    });
    if (!committed(ok, tr(hand ? S_what_right_pad : S_what_left_pad))) return;
    hc.pad_device = id;
    hc.pad = stick;
}

// which stick of the picked pad: off, left or right; not one the other hand uses
void pad_stick_choose(int hand, int stick) {
    HandConfig& hc = g.cfg.hand[hand];
    const HandConfig& oc = g.cfg.hand[1 - hand];
    if (hc.pad_device.empty() || pad_taken(hc.pad_device, stick, oc.pad_device, oc.pad)) return;
    ensure_file();
    if (committed(write_key(g_ini, hand_key(hand, "_pad"), pad_stick_name(stick)), tr(hand ? S_what_right_pad : S_what_left_pad)))
        hc.pad = stick;
}

// the pad button that presses control c of this hand, PB_NONE = none
void pad_map_set(int hand, int c, int button) {
    if (c < 0 || c >= pad_controls(hand)) return;
    PadButtons m = g.cfg.hand[hand].pad_buttons;
    m.b[c] = button;
    ensure_file();
    if (committed(write_key(g_ini, hand_key(hand, "_pad_buttons"), pad_buttons_format(hand, m)), tr(hand ? S_what_right_pad : S_what_left_pad)))
        g.cfg.hand[hand].pad_buttons = m;
}

// a click on a control's row: the next button pressed on the pad is its button; a second
// click on it ends that
void pad_map_listen(int hand, int c, uint64_t now) {
    bool same = g_padp.map_pick.on && g_padp.map_control == c;
    pad_pick_stop();
    if (same || g.cfg.hand[hand].pad_device.empty() || c >= pad_controls(hand)) return;
    g_padp.map_control = c;
    g_padp.map_pick.start(now);
}

// the hand's picked pad as the page last read it, nullptr while it is away
const PadReading* pad_picked(int hand) {
    int k = g_padp.seen.find(g.cfg.hand[hand].pad_device);
    return k >= 0 && g_padp.seen.read[k].connected ? &g_padp.seen.read[k] : nullptr;
}

// pad button b as printed on the pad with this id; names on a pad are the same in every language
std::wstring pad_button_label(const std::string& id, int b) {
    if (b >= PB_GENERIC) return L"#" + std::to_wstring(b - PB_GENERIC + 1);
    if (b < 0 || b >= PB_NAMED) return L"";
    static const wchar_t* const xbox[PB_NAMED] = {L"A", L"B", L"X", L"Y", L"LB", L"RB", L"LT", L"RT", L"LS", L"RS", L"View", L"Menu",
        L"Xbox", L"Touchpad", L"Mute", L"D-pad \x2191", L"D-pad \x2193", L"D-pad \x2190", L"D-pad \x2192"};
    static const wchar_t* const sony[PB_HOME + 1] = {L"\x2715", L"\x25CB", L"\x25A1", L"\x25B3", L"L1", L"R1", L"L2", L"R2", L"L3", L"R3",
        L"Create", L"Options", L"PS"};
    int model = id.size() >= 13 && id.compare(0, 4, "hid:") == 0
                    ? pad_sony_model((unsigned)std::strtoul(id.substr(4, 4).c_str(), nullptr, 16),
                                     (unsigned)std::strtoul(id.substr(9, 4).c_str(), nullptr, 16)) : 0;
    if (!model || b > PB_HOME) return xbox[b];
    return model == 4 && b == PB_SELECT ? L"Share" : sony[b];
}

void pad_listen(int hand, uint64_t now) {
    pad_pick_stop();
    g_padp.pick_hand = hand;
    g_padp.pick.start(g_padp.seen, now);
}

// the pads as they are now in g_padp.seen: the list once a second, the pads in it on the
// other calls; true when the list changed
bool pads_read(uint64_t now) {
    PadSource& src = *g_pad_src;
    bool changed = false;
    if (!g_padp.scanned || now - g_padp.scanned >= kPadPageScanMs) {
        g_padp.scanned = now;
        changed = src.scan();
    } else {
        for (int k = 0; k < src.list().count; ++k) src.poll(k);
    }
    g_padp.seen = src.list();
    return changed;
}

// on every frame while the page shows: the pads, and the pick by press; true when the
// page shows something new
bool pad_page_tick(uint64_t now) {
    bool changed = pads_read(now);
    bool was = g_padp.pick.listening();
    int hit = g_padp.pick.step(g_padp.seen, now);
    if (hit >= 0) pad_choose(g_padp.pick_hand, g_padp.seen.id[hit]);
    bool mapping = g_padp.map_pick.on;
    int button = g_padp.map_pick.step(pad_picked(g_padp.hand), now);
    if (button != PB_NONE) pad_map_set(g_padp.hand, g_padp.map_control, button);
    return changed || hit >= 0 || was != g_padp.pick.listening() || mapping != g_padp.map_pick.on;
}

// the stick the hand uses, as the page last read it; false when there is none to read
bool pad_reading(int hand, float& x, float& y) {
    const HandConfig& hc = g.cfg.hand[hand];
    int k = g_padp.seen.find(hc.pad_device);
    x = y = 0;
    if (k < 0 || hc.pad == PAD_OFF || !g_padp.seen.read[k].connected) return false;
    const PadReading& r = g_padp.seen.read[k];
    x = hc.pad == PAD_LEFT ? r.lx : r.rx;
    y = hc.pad == PAD_LEFT ? r.ly : r.ry;
    return true;
}

// ---- gamepad page ------------------------------------------------------------------------------
// the second tab: a row per button of the controller with the pad button that presses it,
// lit while that one is held; a click on it asks for another, the cross takes it away.
// Under them the switch for playing with one controller, for both hands
void draw_pad_buttons(ID2D1RenderTarget* t, int hand, float x0, float x1, float y, uint64_t now) {
    const HandConfig& hc = g.cfg.hand[hand];
    const PadReading* r = pad_picked(hand);
    const bool picked = !hc.pad_device.empty();
    const int n = pad_controls(hand);
    const float rh = 36;
    D2D1_RECT_F card = {x0, y, x1, y + 8 + n * rh};
    fill_round(t, card, 14, kCard);
    const std::wstring name[PC_COUNT] = {hand ? L"A" : L"X", hand ? L"B" : L"Y", tr(S_pad_ctl_trigger), tr(S_pad_ctl_grip),
                                         tr(S_pad_ctl_stick), tr(S_pad_ctl_hold), tr(S_pad_ctl_menu)};
    for (int c = 0; c < n; ++c) {
        D2D1_RECT_F row = {x0 + 4, y + 4 + c * rh, x1 - 4, y + 4 + (c + 1) * rh};
        const int b = hc.pad_buttons.b[c];
        const bool asking = g_padp.map_pick.on && g_padp.map_control == c;
        const bool held = r && (r->buttons & pad_bit(b));
        if (asking || held) fill_round(t, row, 10, kSel);
        text(t, name[c], g.f_body, row.left + 18, row.top + 7, picked ? kText : kDim, 240);
        std::wstring v = asking ? sub(tr(S_pad_map_press), {{L"n", std::to_wstring(g_padp.map_pick.seconds_left(now))}})
                         : b == PB_NONE ? tr(S_pad_unset) : iso(pad_button_label(hc.pad_device, b));
        text(t, v, g.f_body, row.left + 266, row.top + 7,
             asking ? kBrass : b == PB_NONE || !picked ? kDim : held ? kOut : kWhite, row.right - row.left - 266 - (asking ? 8 : 48));
        if (c == PC_HOLD) tip(row, S_tip_pad_hold, ID_PAD_MAP, c);
        if (!picked) continue;
        if (focused(ID_PAD_MAP, c)) ring(t, row, 10);
        region(row, ID_PAD_MAP, c);
        if (b == PB_NONE || asking) continue;
        D2D1_RECT_F cross = {row.right - 40, row.top + 4, row.right - 8, row.bottom - 4};
        float cx = (cross.left + cross.right) / 2, cy = (cross.top + cross.bottom) / 2;
        line(t, cx - 5, cy - 5, cx + 5, cy + 5, kMuted, 1.8f);
        line(t, cx - 5, cy + 5, cx + 5, cy - 5, kMuted, 1.8f);
        if (focused(ID_PAD_UNMAP, c)) ring(t, cross, 8);
        region(cross, ID_PAD_UNMAP, c);
    }
    y = card.bottom + 10;
    D2D1_RECT_F one = {x0, y, x1, y + 44};
    fill_round(t, one, 12, kCard);
    text(t, tr(S_set_one_controller), g.f_body, one.left + 22, one.top + 11, g.cfg.one_controller ? kText : kMuted,
         one.right - one.left - 36 - 46 - 8);
    draw_switch(t, one.right - 14 - 46, one.top + 9, g.cfg.one_controller);
    if (focused(ID_ONE_CONTROLLER)) ring(t, one, 12);
    region(one, ID_ONE_CONTROLLER);
    tip(one, S_tip_one_controller, ID_ONE_CONTROLLER, 0);
    y = one.bottom + 10;
    std::wstring st;
    if (!g.cfg.enable) st = sub(tr(S_pad_anchoring_off), {{L"what", tr(S_what_anchoring)}, {L"page", tr(S_nav_status)}});
    else if (picked && !r) st = tr(S_pad_state_absent);
    if (!st.empty()) {
        para(t, st, g.f_body, x0 + 4, y, x1 - x0 - 8, kWarn, 46);
        y += 50;
    }
    para(t, tr(S_pad_map_tip), g.f_small, x0 + 4, y, x1 - x0 - 8, kDim, kH - kFootH - 12 - y);
}

// laid out like the Tune page: the hand selector at the top; the pad's stick, what
// games get and the deadzone in the left card; two tabs in the column on the right: the
// pads, the pick by press, which of its sticks and what it does now, or its buttons
void draw_pad(ID2D1RenderTarget* t, uint64_t now) {
    text(t, tr(S_nav_pad), g.f_title, 292, 24, kText, 400);
    draw_hand_select(t, g_padp.hand, ID_PAD_HAND);
    int i = g_padp.hand;
    const HandConfig& hc = g.cfg.hand[i];
    const HandConfig& oc = g.cfg.hand[1 - i];
    const AncoraHandState& h = g_live.snap.hand[i];
    bool live = live_now(now), seen = live && (h.tracked & 3) == 3;
    const PadList& l = g_padp.seen;
    int found = l.find(hc.pad_device);
    float dz = g.cfg.pad_deadzone;

    // the pad's stick on its deadzone, never mirrored, like the stick plots
    D2D1_RECT_F left = {292, 84, 672, kH - kFootH - 24};
    fill_round(t, left, 18, kCard);
    float R = 110, lcx = (left.left + left.right) / 2, cy = left.top + 24 + R;
    float cx = physical(t, lcx);
    draw_target(t, cx, cy, R, dz, true);
    float px, py;
    bool reading = pad_reading(i, px, py);
    if (reading) circle(t, cx + px * R, cy - py * R, 7, kBrass, 1, false, 2);
    if (seen && h.pad_active) {
        circle(t, cx + h.out_x * R, cy - h.out_y * R, 15, kOut, 0.18f);
        circle(t, cx + h.out_x * R, cy - h.out_y * R, 8, kOut);
    }
    unphysical(t);
    float ry = cy + R + 16, bw = (left.right - left.left - 44 - 8) / 2;
    const Str lab[2] = {S_read_pad, S_read_games};
    for (int k = 0; k < 2; ++k) {
        D2D1_RECT_F b = {left.left + 22 + k * (bw + 8), ry, left.left + 22 + k * (bw + 8) + bw, ry + 50};
        fill_round(t, b, 10, kWell);
        text(t, tr(lab[k]), g.f_small, b.left + 12, b.top + 5, kDim, bw - 24);
        bool has = k == 0 ? reading : seen;
        std::wstring v = !has ? std::wstring(L"--") : k == 0 ? fmt2(L"%+.2f %+.2f", px, py) : fmt2(L"%+.2f %+.2f", h.out_x, h.out_y);
        text(t, v, g.f_mono, b.left + 12, b.top + 24, !has ? kDim : k == 0 ? kBrass : kOut, bw - 24);
    }
    D2D1_RECT_F row = {left.left + 22, ry + 62, left.right - 22, ry + 106};
    fill_round(t, row, 12, kWell);
    draw_slider(t, row, tr(S_set_deadzone), dz > 0 ? iso(sub(tr(S_value_percent), {{L"n", num(dz * 100, 0)}})) : tr(S_value_off),
                dz > 0, dz / kPadDeadzoneMax, ID_PAD_DZ, 0, measure(tr(S_set_deadzone), g.f_body));
    para(t, tr(S_tip_pad), g.f_small, left.left + 24, row.bottom + 14, left.right - left.left - 48, kDim,
         left.bottom - row.bottom - 28);

    // the pads: None, the ones connected now, and the picked one while it is away
    float x0 = 692, x1 = kW - 32, y = 84;
    D2D1_RECT_F tabs = {x0, y, x1, y + 44};
    fill_round(t, tabs, 12, kCard);
    for (int k = 0; k < 2; ++k) {
        float tw = (tabs.right - tabs.left - 8) / 2;
        D2D1_RECT_F b = {tabs.left + 4 + k * tw, tabs.top + 4, tabs.left + 4 + (k + 1) * tw, tabs.bottom - 4};
        if (g_padp.tab == k) fill_round(t, b, 9, kGrid);
        text(t, tr(k ? S_pad_buttons : S_nav_pad), g.f_body, b.left + 6, b.top + 9, g_padp.tab == k ? kWhite : kMuted,
             b.right - b.left - 12, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (focused(ID_PAD_TAB, k)) ring(t, b, 9);
        region(b, ID_PAD_TAB, k);
    }
    y += 56;
    if (g_padp.tab) { draw_pad_buttons(t, i, x0, x1, y, now); return; }
    struct Row { std::wstring s; int value; bool on; };   // value: ID_PAD_ROW's 0 none, k + 1 pad k; -1 no action
    std::vector<Row> rows = {{tr(S_pad_none), 0, hc.pad_device.empty()}};
    for (int k = 0; k < l.count && rows.size() < 5; ++k) rows.push_back({pad_label(l, k), k + 1, k == found});
    if (!hc.pad_device.empty() && found < 0) {
        if (rows.size() == 5) rows.pop_back();
        rows.push_back({tr(S_pad_absent), -1, true});
    }
    const float rh = 42;
    D2D1_RECT_F list = {x0, y, x1, y + 8 + rows.size() * rh};
    fill_round(t, list, 14, kCard);
    for (size_t n = 0; n < rows.size(); ++n) {
        const Row& rw = rows[n];
        D2D1_RECT_F r = {x0 + 4, y + 4 + n * rh, x1 - 4, y + 4 + (n + 1) * rh};
        if (rw.on) fill_round(t, r, 10, kSel);
        float dx = r.left + 24, dy = (r.top + r.bottom) / 2;
        circle(t, dx, dy, 8, rw.on ? kOut : kDim, 1, false, 1.6f);
        if (rw.on) circle(t, dx, dy, 4, kOut);
        uint32_t c = rw.value < 0 ? kWarn : rw.on ? kWhite : kMuted;
        text(t, rw.s, g.f_body, r.left + 44, r.top + 10, c, r.right - r.left - 56);
        if (rw.value < 0) continue;
        if (focused(ID_PAD_ROW, rw.value)) ring(t, r, 10);
        region(r, ID_PAD_ROW, rw.value);
    }
    y = list.bottom + 12;

    // the pick by press, with its countdown
    bool picking = g_padp.pick.listening() && g_padp.pick_hand == i;
    std::wstring bs = tr(picking ? S_btn_cancel : S_pad_listen);
    float bwid = std::fmin(measure(bs, g.f_h2) + 44, x1 - x0);
    draw_button(t, {x0, y, x0 + bwid, y + 48}, bs, false, ID_PAD_LISTEN);
    if (picking)
        text(t, sub(tr(S_pad_listening), {{L"n", std::to_wstring(g_padp.pick.seconds_left(now))}}), g.f_body, x0 + bwid + 16,
             y + 13, kBrass, x1 - x0 - bwid - 16);
    y += 60;

    // which of the pad's sticks: off, left, right; the one the other hand uses is out
    D2D1_RECT_F seg = {x0, y, x1, y + 44};
    fill_round(t, seg, 12, kCard);
    bool picked = !hc.pad_device.empty();
    const Str sticks[3] = {S_pad_stick_off, S_pad_stick_left, S_pad_stick_right};
    float sw = (seg.right - seg.left - 8) / 3;
    for (int s = 0; s < 3; ++s) {
        D2D1_RECT_F b = {seg.left + 4 + s * sw, seg.top + 4, seg.left + 4 + (s + 1) * sw, seg.bottom - 4};
        bool sel = picked && hc.pad == s, usable = picked && !pad_taken(hc.pad_device, s, oc.pad_device, oc.pad);
        if (sel) fill_round(t, b, 9, kGrid);
        text(t, tr(sticks[s]), g.f_body, b.left + 6, b.top + 9, sel ? kWhite : usable ? kMuted : kGrid, b.right - b.left - 12,
             DWRITE_TEXT_ALIGNMENT_CENTER);
        if (!usable) continue;
        if (focused(ID_PAD_STICK, s)) ring(t, b, 9);
        region(b, ID_PAD_STICK, s);
    }
    y += 60;

    // what the pad does now
    std::wstring st = tr(S_pad_state_ready);
    uint32_t color = kMuted;
    if (!g.cfg.enable) {
        st = sub(tr(S_pad_anchoring_off), {{L"what", tr(S_what_anchoring)}, {L"page", tr(S_nav_status)}});
        color = kWarn;
    } else if (!picked || hc.pad == PAD_OFF) {
        st = tr(S_pad_state_none);
    } else if (found < 0) {
        st = tr(S_pad_state_absent);
        color = kWarn;
    } else if (!live) {
        st = tr(S_sub_no_signal);
        color = kDim;
    } else if (!seen) {
        st = tr(S_sub_wake);
        color = kWarn;
    } else if (h.pad_active) {
        st = sub(tr(S_sub_pad), {{L"name", pad_name_of(hc.pad_device)}});
        color = kOut;
    }
    para(t, st, g.f_body, x0 + 4, y, x1 - x0 - 8, color, kH - kFootH - 24 - y);
}

// ---- controller gyro page ------------------------------------------------------------------------
// the sliders' ranges in degrees; ancora.ini takes more (kTiltDeadMax, kTiltFullMax)
const float kGyroDeadMax = 20, kGyroFullMin = 10, kGyroFullMax = 60;
int g_gyro_hand = 1;                  // the controller the page shows: 0 left, 1 right

// a switch with its name; the whole row takes the click
void draw_gyro_switch(ID2D1RenderTarget* t, D2D1_RECT_F r, Str name, bool on, Id id, int hand) {
    fill_round(t, r, 12, kWell);
    text(t, tr(name), g.f_body, r.left + 14, r.top + 11, on ? kText : kMuted, r.right - r.left - 28 - 46 - 8);
    draw_switch(t, r.right - 12 - 46, r.top + 9, on, kBrass);
    if (focused(id, hand)) ring(t, r, 12);
    region(r, id, hand);
}

// the lowest stuck limit the driver uses for this hand's saved center (stuck_floor)
float tilt_limit_floor(int hand) {
    const CenterOffset& c = g.cfg.hand[hand].center;
    return stuck_floor(c.on ? std::sqrt(c.x * c.x + c.y * c.y) : 0.0f);
}

// the stuck limit on the slider: the learned one from the driver, else the set one. The
// driver publishes a set one late, so it comes from the settings
float tilt_limit_shown(int hand, uint64_t now) {
    const TiltSettings& ts = g.cfg.tilt[hand];
    const AncoraHandState& h = g_live.snap.hand[hand];
    if (ts.limit_learn && live_now(now) && (h.tracked & 3) == 3 && h.tilt_limit > 0) return h.tilt_limit;
    return std::fmax(ts.limit, tilt_limit_floor(hand));
}

// the gamepad's stick, which comes before the tilt, moved this hand's stick just now. It
// stays so for a moment: a pad at rest may pass its center
const uint64_t kGyroPadMs = 1500;
uint64_t g_gyro_pad_at[2] = {};
bool gyro_pad_wins(int hand, uint64_t now) {
    if (!live_now(now)) return false;
    if (g_live.snap.hand[hand].pad_active) g_gyro_pad_at[hand] = now;
    return g.cfg.tilt[hand].on && g_gyro_pad_at[hand] && now - g_gyro_pad_at[hand] < kGyroPadMs;
}

// laid out like the mouse stick page: the hand selector at the top, the stick in the left
// card; the tilt stick with its angles in the column on the right, under it one-handed
// play, on the right controller only, whose stick it moves
void draw_gyro(ID2D1RenderTarget* t, uint64_t now) {
    text(t, tr(S_nav_gyro), g.f_title, 292, 24, kText, 400);
    const int i = g_gyro_hand;
    draw_hand_select(t, i, ID_GYRO_HAND);
    const AncoraHandState& h = g_live.snap.hand[i];
    const TiltSettings& ts = g.cfg.tilt[i];
    bool live = live_now(now), seen = live && (h.tracked & 3) == 3;

    // physical directions, never mirrored, like the stick plots
    D2D1_RECT_F left = {292, 84, 672, kH - kFootH - 24};
    fill_round(t, left, 18, kCard);
    text(t, tr(i ? S_hand_right : S_hand_left), g.f_h2, left.left + 22, left.top + 18, kText, left.right - left.left - 44);
    float R = 130, lcx = (left.left + left.right) / 2, cy = left.top + 62 + R;
    float cx = physical(t, lcx);
    draw_target(t, cx, cy, R, 0, false);
    draw_stick_marks(t, i, cx, cy, R, now);
    // a stick that rests beyond this with the thumb off counts as stuck, as learned; the
    // color of "Stick: stuck", as the marks of the center point check are brass
    if (seen && g.cfg.enable && h.stuck_watch && h.tilt_limit > 0) circle(t, cx, cy, h.tilt_limit * R, kWarn, 0.8f, false, 1.4f, g.dash);
    if (seen) {
        circle(t, cx + h.raw_x * R, cy - h.raw_y * R, 7, kRaw, 1, false, 2);
        circle(t, cx + h.out_x * R, cy - h.out_y * R, 15, kOut, 0.18f);
        circle(t, cx + h.out_x * R, cy - h.out_y * R, 8, kOut);
    }
    unphysical(t);
    float ry = cy + R + 20, bw = (left.right - left.left - 44 - 8) / 2;
    for (int k = 0; k < 2; ++k) {
        D2D1_RECT_F b = {left.left + 22 + k * (bw + 8), ry, left.left + 22 + k * (bw + 8) + bw, ry + 50};
        fill_round(t, b, 10, kWell);
        text(t, tr(k ? S_read_games : S_read_reports), g.f_small, b.left + 12, b.top + 5, kDim, bw - 24);
        std::wstring v = !seen ? std::wstring(L"--") : k ? fmt2(L"%+.2f %+.2f", h.out_x, h.out_y) : fmt2(L"%+.2f %+.2f", h.raw_x, h.raw_y);
        text(t, v, g.f_mono, b.left + 12, b.top + 24, !seen ? kDim : k ? kOut : kRawText, bw - 24);
    }
    std::wstring st = !live ? tr(S_sub_no_signal) : !seen ? tr(S_sub_wake) : !g.cfg.enable ? tr(S_master_off)
                      : tr(S_read_thumb) + L": " + tr(thumb_label(h));
    uint32_t color = !live ? kDim : !seen || !g.cfg.enable ? kWarn : thumb_color(h);
    para(t, st, g.f_body, left.left + 24, ry + 64, left.right - left.left - 48, color, left.bottom - ry - 72);
    // the stuck watch's answer, while the tilt stick or edge learning asks for it
    if (seen && g.cfg.enable && h.stuck_watch)
        para(t, tr(h.stuck_watch == 2 ? S_stick_stuck : S_stick_free), g.f_body, left.left + 24, ry + 90,
             left.right - left.left - 48, h.stuck_watch == 2 ? kWarn : kOut, 24);
    // a push the thumb sensor does not read looks the same as a caught stick
    if (seen && g.cfg.enable && h.stuck_watch == 2 && !h.touch)
        para(t, tr(S_stick_stuck_hint), g.f_small, left.left + 24, ry + 116, left.right - left.left - 48, kMuted, left.bottom - ry - 124);

    float x0 = 692, x1 = kW - 32, y = 84, w = x1 - x0;
    // six rows, 48 apart, then the tip; the right controller needs room below for one-handed play
    const float P = 48;
    D2D1_RECT_F card = {x0, y, x1, i ? y + 12 + 6 * P + 64 : kH - kFootH - 24};
    fill_round(t, card, 14, kCard);
    auto row = [&](float top) { return D2D1_RECT_F{x0 + 12, top, x1 - 12, top + 44}; };
    auto degrees = [](int v) { return iso(std::to_wstring(v) + L"\x00b0"); };
    auto share = [](float v) { return std::fmax(0.0f, std::fmin(1.0f, v)); };
    draw_gyro_switch(t, row(y + 12), S_set_tilt, ts.on, ID_TILT, i);
    draw_gyro_switch(t, row(y + 12 + P), S_set_tilt_auto, ts.on && ts.only_stuck, ID_TILT_AUTO, i);
    tip(row(y + 12 + P), S_tip_tilt_auto, ID_TILT_AUTO, i);
    // the stuck limit: learned (the dashed ring on the plot), or set here
    draw_gyro_switch(t, row(y + 12 + 2 * P), S_set_stuck_learn, ts.limit_learn, ID_TILT_LEARN, i);
    tip(row(y + 12 + 2 * P), S_tip_stuck_learn, ID_TILT_LEARN, i);
    float lw = std::fmax(std::fmax(measure(tr(S_set_deadzone), g.f_body), measure(tr(S_set_tilt_full), g.f_body)),
                         measure(tr(S_set_stuck_limit), g.f_body));
    {
        // moving it sets a limit (commit_tilt_limit)
        bool dragged = g.drag_hand == i && g.drag_id == ID_TILT_LIMIT;
        float v = dragged ? ts.limit : tilt_limit_shown(i, now);
        D2D1_RECT_F r = row(y + 12 + 3 * P);
        fill_round(t, r, 12, kWell);
        draw_slider(t, r, tr(S_set_stuck_limit), iso(fmt1(L"%.2f", v)), !ts.limit_learn || dragged,
                    share((v - kStuckLimitMin) / (kStuckLimitMax - kStuckLimitMin)), ID_TILT_LIMIT, i, lw);
    }
    for (int k = 0; k < 2; ++k) {
        D2D1_RECT_F r = row(y + 12 + (4 + k) * P);
        fill_round(t, r, 12, kWell);
        if (k == 0) draw_slider(t, r, tr(S_set_deadzone), degrees(ts.dead), ts.on, share(ts.dead / kGyroDeadMax), ID_TILT_DEAD, i, lw);
        else draw_slider(t, r, tr(S_set_tilt_full), degrees(ts.full), ts.on,
                         share((ts.full - kGyroFullMin) / (kGyroFullMax - kGyroFullMin)), ID_TILT_FULL, i, lw);
    }
    para(t, tr(S_tip_tilt), g.f_small, x0 + 26, y + 12 + 6 * P, w - 52, kDim, card.bottom - y - 12 - 6 * P - 6);
    if (gyro_pad_wins(i, now)) {   // all but the switch is greyed out, with the reason on it
        auto covered = [](Id id) { return id == ID_TILT_AUTO || id == ID_TILT_LEARN || id == ID_TILT_LIMIT || id == ID_TILT_DEAD || id == ID_TILT_FULL; };
        g_regions.erase(std::remove_if(g_regions.begin(), g_regions.end(), [&](const Region& r) { return covered(r.id); }), g_regions.end());
        g_tips.clear();
        const D2D1_RECT_F o = {x0 + 6, y + 12 + P - 2, x1 - 6, y + 12 + 6 * P + 58};
        fill_round(t, o, 12, kGrid, 0.93f);
        para(t, sub(tr(S_gyro_pad), {{L"page", tr(S_nav_pad)}}), g.f_body, o.left + 28, o.top + 70, o.right - o.left - 56, kText, 90);
        const std::wstring s = tr(S_nav_pad);
        draw_button(t, {o.left + 28, o.top + 176, o.left + 28 + std::fmin(measure(s, g.f_h2) + 44, o.right - o.left - 56), o.top + 224}, s, true, ID_GYRO_PAD);
    }

    if (i == 0) return;
    y = card.bottom + 12;
    card = {x0, y, x1, kH - kFootH - 24};
    fill_round(t, card, 14, kCard);
    draw_gyro_switch(t, row(y + 12), S_set_mirror, g.cfg.mirror_right_on_left_click, ID_MIRROR, 0);
    para(t, tr(S_tip_mirror), g.f_small, x0 + 26, y + 62, w - 52, kDim, card.bottom - y - 66);
}
