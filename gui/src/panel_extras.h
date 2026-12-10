// panel_extras.h
// Part of ancora_panel.cpp: the extra pages, and the first of them, the mouse stick.
// The extra pages stay out of the rail until its logo is clicked 8 times in a row
// (extras= in ancora.ini, LogoTaps below); 8 more clicks hide them again.
// The mouse stick (ancora_mouse.h), for a controller whose stick no longer works:
// a knob on its page, dragged with the mouse, takes over the chosen controller's
// stick while it is held. The drag counts from where the knob was grabbed, so a grab
// never makes the stick jump, and past the rim it holds full push. The mouse is read
// only through this window's messages, captured while the button is down; the
// logic dll sends the knob as that controller's stick, so the game gets it while
// its window is in the background.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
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
bool page_extra(Page p) { return p == PAGE_MOUSE; }

// ---- mouse stick: the block for the logic dll ------------------------------------------------
// The panel is the block's only writer (ancora_mouse.h). The section and the event are
// made on the first write and kept; a part that failed is tried again on the next one.
class MouseBlock {
public:
    MouseBlock(const wchar_t* map_name, const wchar_t* event_name) : map_name_(map_name), event_name_(event_name) {}
    ~MouseBlock() { close(); }
    MouseBlock(const MouseBlock&) = delete;
    MouseBlock& operator=(const MouseBlock&) = delete;

    // --selftest: a block of its own, so the test never moves the stick of a SteamVR that runs
    void rename(const wchar_t* map_name, const wchar_t* event_name) {
        close();
        map_name_ = map_name;
        event_name_ = event_name;
    }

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
    const wchar_t* map_name_;
    const wchar_t* event_name_;
    HANDLE map_ = nullptr, changed_ = nullptr;
    AncoraMouse* view_ = nullptr;

    bool open() {
        if (view_) return true;
        if (!map_) map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ANCORA_MOUSE_BYTES, map_name_);
        if (map_) view_ = (AncoraMouse*)MapViewOfFile(map_, FILE_MAP_WRITE, 0, 0, ANCORA_MOUSE_BYTES);
        if (!changed_) changed_ = CreateEventW(nullptr, FALSE, FALSE, event_name_);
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
MouseBlock g_mouse_block(L"" ANCORA_MOUSE_NAME, L"" ANCORA_MOUSE_EVENT);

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
