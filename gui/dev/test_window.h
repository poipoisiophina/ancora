// test_window.h
// Part of ancora_dev.cpp: self test of the window, its pages and its redraws.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// the profile name field: typing, the character limit, surrogate pairs and
// combining marks as one character, selection, and what a paste leaves out
void test_text_field() {
    TextField f;
    f.limit = 5;
    f.insert(L"Rac");
    f.insert(L"ing!");
    check(f.text == L"Racin" && f.caret == 5 && !f.insert(L"x"), "field: typing stops at the limit");
    f.move(-1, false);
    f.move(-1, true);
    f.move(-1, true);
    check(f.selection() == L"ci" && f.insert(L"Z") && f.text == L"RaZn" && f.caret == 3,
          "field: Shift and an arrow select, typing replaces the selection");
    f = TextField{};
    f.limit = 3;
    f.insert(L"a");
    f.insert(L"\xD83D");   // a pair arrives as two WM_CHAR messages
    f.insert(L"\xDE00");
    check(f.text == L"a\xD83D\xDE00" && code_points(f.text) == 2 && f.insert(L"b") && !f.insert(L"c") &&
              !f.insert(L"\xD83D") && f.text == L"a\xD83D\xDE00" L"b",
          "field: a surrogate pair is one character, the limit counts characters");
    f.move(-1, false);
    f.move(-1, false);
    check(f.caret == 1, "field: the caret steps over a surrogate pair");
    f.erase(1);
    check(f.text == L"ab" && f.caret == 1, "field: Delete removes the whole pair");
    f = TextField{};
    f.set(L"e\x0301x");
    f.move_to(2, false);
    f.erase(-1);
    check(f.text == L"x" && f.caret == 0, "field: Backspace removes a letter with its combining mark");
    f = TextField{};
    f.limit = 32;
    f.insert(L"Track\r\n2\t");
    check(f.text == L"Track2", "field: a paste leaves out line breaks and tabs");
    f.select_all();
    f.erase(-1);
    f.insert(std::wstring(100, L'x'));
    check(f.text.size() == 32, "field: a long paste is cut at the limit");
}

// the panel in a hidden window of its own, used through that window's messages, on a temp
// ini. The parts run in order: each starts where the one before it left the panel
struct WindowTest {
    std::wstring keep_ini = g_ini;
    IWICImagingFactory* wic = nullptr;
    IWICBitmap* bmp = nullptr;
    const AncoraMouse* blk = nullptr;
    PadListSource fake;     // the Gamepad page's pads
    PadList fl;

    WindowTest();
    ~WindowTest();

    void frame() { if (bmp) draw_frame(bmp, 96); }
    void key(WPARAM k) { SendMessageW(g.hwnd, WM_KEYDOWN, k, 0); }
    void type(const wchar_t* s) { for (; *s; ++s) SendMessageW(g.hwnd, WM_CHAR, *s, 0); }
    void send(UINT m, float x, float y) { SendMessageW(g.hwnd, m, m == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM((int)x, (int)y)); }
    void tap(const D2D1_RECT_F& r) {
        send(WM_LBUTTONDOWN, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
        send(WM_LBUTTONUP, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
        frame();
    }
    void drag(Id id, int hand, float f) {   // the knob's track is 12 inside its region at both ends
        D2D1_RECT_F r = rect_of(id, hand);
        float at = r.left + 12 + (r.right - r.left - 24) * f;
        send(WM_LBUTTONDOWN, at, (r.top + r.bottom) / 2);
        send(WM_LBUTTONUP, at, (r.top + r.bottom) / 2);
    }
    D2D1_RECT_F rect_of(Id id, int hand) {
        for (const Region& r : g_regions) if (r.id == id && r.hand == hand) return r.r;
        return D2D1_RECT_F{-100, -100, -100, -100};
    }
    bool has(Id id) { return rect_of(id, 0).left >= 0; }
    Config ini() { return read_config(g_ini); }
    bool mirror_ini() { return ini().mirror_right_on_left_click; }
    TiltSettings tilt_ini(int hand) { return ini().tilt[hand]; }
    int block_hand() { blk = g_mouse_block.view(); return blk ? blk->hand : -2; }
    void pad_tick() { pad_page_tick(GetTickCount64()); frame(); }

    void sheets();
    void extras_show();
    void mirror();
    void tilt();
    void tilt_limit();
    void tilt_left();
    void mouse();
    void pad_pick();
    void pad_buttons();
    void pad_settings();
    void extras_hide();
};

WindowTest::WindowTest() {
    g_ini = temp_dir() + L"ancora_selftest_sheet.ini";
    DeleteFileW(g_ini.c_str());
    write_config_file(g_ini, Config{});
    create_resources();
    apply_language(L"en");
    g.cfg = read_config(g_ini);
    profile_refresh();
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ancora_selftest";
    RegisterClassExW(&wc);
    // hidden, its client area the layout size: one pixel per layout unit
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, (int)kW, (int)kH, nullptr, nullptr, wc.hInstance, nullptr);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    if (wic) wic->CreateBitmap((UINT)kW, (UINT)kH, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    g_sys.key_down = [](int) { return false; };   // keys held on the real keyboard do not count
}

WindowTest::~WindowTest() {
    if (bmp) bmp->Release();
    if (wic) wic->Release();
    g.hwnd = nullptr;   // the window goes with the process
    DeleteFileW(g_ini.c_str());
    g_ini = keep_ini;
}

// the profile sheets: typing, the arrows, Backspace, a click in the field, Enter, Tab and Esc
void WindowTest::sheets() {
    auto click = [&](float x) {
        LPARAM at = MAKELPARAM((int)x, (int)((g_sheet.text_box.top + g_sheet.text_box.bottom) / 2));
        SendMessageW(g.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at);
        SendMessageW(g.hwnd, WM_LBUTTONUP, 0, at);
    };
    auto names = [&]() { return ancfg::profile_names(read_file(g_ini)); };

    sheet_open_name();
    frame();
    type(L"Fun");
    key(VK_LEFT);
    key(VK_BACK);
    type(L"u");
    check(g.hwnd && g_sheet.field.text == L"Fun" && g_sheet.field.caret == 2,
          "sheet: typing, Left and Backspace edit the name through the window's messages");
    frame();
    click(g_sheet.text_box.left + 1);
    check(g_sheet.field.caret == 0 && !g_sheet.drag, "sheet: a click puts the caret at that spot");
    g_sys.key_down = [](int vk) { return vk == VK_SHIFT; };
    key(VK_END);
    check(g_sheet.field.selection() == L"Fun", "sheet: Shift+End selects to the end");
    g_sys.key_down = [](int) { return false; };
    key(VK_RETURN);
    check(!g_sheet.kind && names().size() == 1 && ancfg::profile_active(read_file(g_ini)) == "Fun",
          "sheet: Enter in the field saves the profile and closes the sheet");
    sheet_open_name();
    type(L"a#");
    key(VK_RETURN);
    check(g_sheet.kind == SHEET_NAME && g_sheet.tried && names().size() == 1,
          "sheet: a name that breaks the rule keeps the sheet open and saves nothing");
    key(VK_ESCAPE);
    check(!g_sheet.kind, "sheet: Esc closes it");
    sheet_open_delete("Fun");
    frame();
    key(VK_RETURN);
    check(!g_sheet.kind && names().size() == 1, "sheet: the delete question opens on Cancel, Enter alone deletes nothing");
    sheet_open_delete("Fun");
    frame();
    key(VK_TAB);
    key(VK_RETURN);
    check(!g_sheet.kind && names().empty(), "sheet: Tab to Delete and Enter deletes the profile");
}

// the extra pages: 8 clicks on the logo show them
void WindowTest::extras_show() {
    LogoTaps lt;
    check(lt.tap(1000) == 7 && lt.tap(2400) == 6 && lt.tap(4000) == 7,
          "extras: a pause over 1.5 s between two logo clicks starts the count again");
    g_taps = LogoTaps{};
    frame();
    check(!g.cfg.extras && !has(ID_NAV_MOUSE) && g.logo_box.right > g.logo_box.left,
          "extras: hidden at first, the rail has no Mouse stick entry");
    for (int k = 0; k < 7; ++k) tap(g.logo_box);
    check(!g.cfg.extras && g.status_note == sub(tr(S_note_extras_steps), {{L"n", L"1"}}),
          "extras: 7 logo clicks count down in the footer and show nothing yet");
    tap(g.logo_box);
    check(g.cfg.extras && read_config(g_ini).extras && has(ID_NAV_MOUSE) && g.status_note == tr(S_note_extras_on),
          "extras: the 8th click saves extras=1 and the rail shows the Mouse stick entry");
}

// one-handed play on the Controller gyro page
void WindowTest::mirror() {
    tap(rect_of(ID_NAV_DIAG, 0));
    bool off_first = g.page == PAGE_DIAG && !has(ID_MIRROR) && !has(ID_TILT);
    tap(rect_of(ID_NAV_GYRO, 0));
    off_first = off_first && g.page == PAGE_GYRO && has(ID_MIRROR) && !mirror_ini();
    tap(rect_of(ID_MIRROR, 0));
    check(off_first && mirror_ini() && g.cfg.mirror_right_on_left_click,
          "mirror: the Controller gyro page has the one-handed play switch, Diagnostics no longer; a click saves it on");
    tap(rect_of(ID_MIRROR, 0));
    check(!mirror_ini(), "mirror: a second click saves it off");
}

// the right controller's tilt switches and angles
void WindowTest::tilt() {
    bool off_first = rect_of(ID_TILT, 1).left >= 0 && !tilt_ini(1).on;
    tap(rect_of(ID_TILT, 1));
    check(off_first && tilt_ini(1).on && g.cfg.tilt[1].on && !tilt_ini(0).on && !mirror_ini(),
          "tilt: its switch on the same page saves right_tilt on");
    tap(rect_of(ID_TILT, 1));
    check(!tilt_ini(1).on, "tilt: a second click saves it off");
    tap(rect_of(ID_TILT_AUTO, 1));
    check(!tilt_ini(1).only_stuck && tilt_ini(0).only_stuck, "tilt: only when stuck is on by default, a click saves it off for that controller");
    tap(rect_of(ID_TILT_AUTO, 1));
    check(tilt_ini(1).only_stuck, "tilt: and on again");
    drag(ID_TILT_DEAD, 1, 0.5f);
    drag(ID_TILT_FULL, 1, 0.5f);
    check(tilt_ini(1).dead == 10 && tilt_ini(1).full == 35, "tilt: both angle sliders save, half way is 10 and 35 degrees");
    drag(ID_TILT_DEAD, 1, 1.0f);
    drag(ID_TILT_FULL, 1, 0.0f);
    check(tilt_ini(1).dead == 20 && tilt_ini(1).full == 21, "tilt: the full angle stays past the dead one");
}

// its stuck limit: learned or set by hand
void WindowTest::tilt_limit() {
    check(tilt_ini(1).limit_learn && rect_of(ID_TILT_LIMIT, 1).left >= 0, "tilt: the stuck limit is learned by default, its slider shown");
    tap(rect_of(ID_TILT_LEARN, 1));
    drag(ID_TILT_LIMIT, 1, 0.0f);
    check(!tilt_ini(1).limit_learn && tilt_ini(1).limit == kStuckLimitMin && tilt_ini(0).limit_learn,
          "tilt: learning off, the stuck limit slider saves for that controller");
    drag(ID_TILT_LIMIT, 1, 1.0f);
    check(tilt_ini(1).limit == kStuckLimitMax, "tilt: the stuck limit goes up to its most");
    tap(rect_of(ID_TILT_LEARN, 1));
    check(tilt_ini(1).limit_learn && tilt_ini(1).limit == kStuckLimitMax, "tilt: learning on again keeps the set limit for later");
    drag(ID_TILT_LIMIT, 1, 0.5f);
    check(!tilt_ini(1).limit_learn && tilt_ini(1).limit < kStuckLimitMax, "tilt: moving the stuck limit while learned sets it, learning off");
    {
        CenterOffset keep = g.cfg.hand[1].center;
        g.cfg.hand[1].center = {true, 0.477f, 0.0f};
        drag(ID_TILT_LIMIT, 1, 0.0f);
        check(std::fabs(tilt_ini(1).limit - 0.63f) < 1e-6f, "tilt: the stuck limit stays kStuckBeyond past the saved center");
        g.cfg.hand[1].center = keep;
    }
    {
        D2D1_RECT_F r = rect_of(ID_TILT_LIMIT, 1);
        float mid = (r.left + r.right) / 2, at = (r.top + r.bottom) / 2;
        send(WM_LBUTTONDOWN, mid, at);
        float held = g.cfg.tilt[1].limit;
        SendMessageW(g.hwnd, WM_CAPTURECHANGED, 0, 0);
        send(WM_MOUSEMOVE, r.right - 12, at);
        check(g.drag_hand < 0 && g.cfg.tilt[1].limit == held && std::fabs(tilt_ini(1).limit - held) < 1e-6f,
              "slider: another window takes the mouse, the drag ends there and is saved");
        send(WM_LBUTTONUP, mid, at);
    }
    {
        Live keep = g_live;
        g.cfg.tilt[1].limit_learn = true;
        g_live.valid = true;
        g_live.snap.tick_ms = GetTickCount64();
        g_live.snap.hand[1].tracked = 3;
        g_live.snap.hand[1].tilt_limit = 0.70f;   // stays: the driver publishes late
        for (int k = 0; k < 3; ++k) { slider_step(ID_TILT_LIMIT, 1, true); slider_commit(ID_TILT_LIMIT, 1); }
        check(std::fabs(tilt_ini(1).limit - 0.85f) < 1e-6f && !tilt_ini(1).limit_learn,
              "tilt: quick arrow keys start at the learned limit and each one counts");
        g_live = keep;
    }
    tap(rect_of(ID_TILT_LEARN, 1));
}

// the left controller has tilt settings of its own
void WindowTest::tilt_left() {
    tap(rect_of(ID_GYRO_HAND, 0));
    check(g_gyro_hand == 0 && rect_of(ID_TILT, 0).left >= 0 && !has(ID_MIRROR), "tilt: the left controller has tilt but no one-handed play");
    tap(rect_of(ID_TILT, 0));
    drag(ID_TILT_FULL, 0, 1.0f);
    check(tilt_ini(0).on && tilt_ini(0).full == 60 && !tilt_ini(1).on && tilt_ini(1).full == 21,
          "tilt: the left controller saves settings of its own");
    tap(rect_of(ID_TILT, 0));
    tap(rect_of(ID_GYRO_HAND, 1));
}

// the mouse stick: the knob grabbed, dragged and let go
void WindowTest::mouse() {
    tap(rect_of(ID_NAV_MOUSE, 0));
    tap(rect_of(ID_MOUSE_HAND, 1));
    check(g.page == PAGE_MOUSE && g_knob.hand == 1 && has(ID_MOUSE_PAD), "mouse: the page opens, the right controller chosen");
    float cx = g_knob.cx, cy = g_knob.cy, R = g_knob.R;
    send(WM_LBUTTONDOWN, cx + R * 0.95f, cy - R * 0.95f);
    check(!g_knob.held, "mouse: a press in the corner of the pad's square grabs nothing");
    send(WM_LBUTTONDOWN, cx + 10, cy + 10);
    check(g_knob.held && block_hand() == 1 && blk->x == 0 && blk->y == 0 && blk->magic == ANCORA_MOUSE_MAGIC,
          "mouse: grabbing the knob holds the right stick, centered wherever it was grabbed");
    activate(ID_MOUSE_HAND, 0);
    check(g_knob.hand == 1 && g_knob.held, "mouse: the controller cannot change while the knob is held");
    send(WM_MOUSEMOVE, cx + 10 + R / 2, cy + 10);
    bool half = block_hand() == 1 && std::fabs(blk->x - 0.5f) < 0.01f && blk->y == 0;
    send(WM_MOUSEMOVE, cx + 10, cy + 10 - 3 * R);
    bool rim = std::fabs(blk->x) < 1e-6f && std::fabs(blk->y - 1.0f) < 1e-6f;
    check(half && rim, "mouse: half the radius to the right is half right, far up the screen holds full forward");
    send(WM_LBUTTONUP, cx + 10, cy + 10);
    check(!g_knob.held && block_hand() == -1 && blk->x == 0 && blk->y == 0 && (blk->seq & 1) == 0,
          "mouse: letting go gives the stick back");
    send(WM_LBUTTONDOWN, cx, cy);
    key(VK_ESCAPE);
    check(!g_knob.held && block_hand() == -1 && g.page == PAGE_MOUSE, "mouse: Esc lets go of the knob and stays on the page");
    send(WM_LBUTTONDOWN, cx, cy);
    set_page(PAGE_STATUS);
    check(!g_knob.held && block_hand() == -1, "mouse: another page lets go of the knob");
}

// the Gamepad page on a list of two pads: picking from the list, the stick on the hand's
// own side, one pad stick per hand, the pick by press
void WindowTest::pad_pick() {
    fl.count = 2;
    strcpy_s(fl.id[0], "xinput:0");
    strcpy_s(fl.name[0], "Controller (Xbox One For Windows)");
    strcpy_s(fl.id[1], "hid:054c:0ce6");
    strcpy_s(fl.name[1], "DualSense Wireless Controller");
    fl.read[0].connected = fl.read[1].connected = true;
    fake.set(fl);
    g_pad_src = &fake;
    tap(rect_of(ID_NAV_PAD, 0));
    pad_tick();
    check(g.page == PAGE_PAD && fake.scans() == 1 && rect_of(ID_PAD_ROW, 2).left >= 0 && rect_of(ID_PAD_STICK, 1).left < 0,
          "pad: the page lists the pads, no stick to choose before a pad is picked");
    tap(rect_of(ID_PAD_ROW, 2));
    Config c1 = ini();
    check(c1.hand[0].pad_device == "hid:054c:0ce6" && c1.hand[0].pad == PAD_LEFT,
          "pad: picking a pad for the left controller saves it with the pad's left stick");
    tap(rect_of(ID_PAD_HAND, 1));
    tap(rect_of(ID_PAD_ROW, 2));
    c1 = ini();
    check(c1.hand[1].pad_device == "hid:054c:0ce6" && c1.hand[1].pad == PAD_RIGHT && rect_of(ID_PAD_STICK, 1).left < 0,
          "pad: the same pad for the right one takes its right stick, the left stick is the left hand's");
    tap(rect_of(ID_PAD_STICK, 0));
    check(ini().hand[1].pad == PAD_OFF, "pad: the stick can be switched off");
    tap(rect_of(ID_PAD_LISTEN, 0));
    bool listening = g_padp.pick.listening();
    fl.read[0].buttons = 1;
    fake.set(fl);
    pad_tick();
    c1 = ini();
    check(listening && !g_padp.pick.listening() && c1.hand[1].pad_device == "xinput:0" && c1.hand[1].pad == PAD_RIGHT,
          "pad: a button pressed on a pad picks it for the right controller, with its right stick");
    tap(rect_of(ID_PAD_LISTEN, 0));
    key(VK_ESCAPE);
    check(!g_padp.pick.listening() && g.page == PAGE_PAD, "pad: Esc ends the pick by press and stays on the page");
}

void WindowTest::pad_buttons() {
    // the buttons tab: a control takes the next button pressed on the picked pad
    tap(rect_of(ID_PAD_TAB, 1));
    check(rect_of(ID_PAD_MAP, PC_HOLD).left >= 0 && rect_of(ID_PAD_MAP, PC_MENU).left < 0 && rect_of(ID_PAD_ROW, 0).left < 0,
          "pad: the buttons tab lists the right controller's buttons, without a menu button");
    tap(rect_of(ID_PAD_MAP, PC_GRIP));
    pad_tick();   // the button from the pick above is still held: it does not count
    bool waiting = g_padp.map_pick.on;
    fl.read[0].buttons = 1 | pad_bit(PB_R1);
    fake.set(fl);
    pad_tick();
    Config c1 = ini();
    check(waiting && !g_padp.map_pick.on && c1.hand[1].pad_buttons.b[PC_GRIP] == PB_R1 && !c1.hand[0].pad_buttons.any(),
          "pad: a new button pressed on the pad is saved for the control that asked");
    tap(rect_of(ID_PAD_MAP, PC_LOWER));
    bool asked = g_padp.map_pick.on;
    key(VK_ESCAPE);
    check(asked && !g_padp.map_pick.on && g.page == PAGE_PAD, "pad: Esc ends the wait for a button and stays on the page");
    tap(rect_of(ID_PAD_UNMAP, PC_GRIP));
    check(!ini().hand[1].pad_buttons.any() && rect_of(ID_PAD_UNMAP, PC_GRIP).left < 0, "pad: the cross takes the button away");
    tap(rect_of(ID_ONE_CONTROLLER, 0));
    bool one = ini().one_controller;
    tap(rect_of(ID_ONE_CONTROLLER, 0));
    check(one && !ini().one_controller, "pad: the switch for playing with one controller is saved");
}

// the deadzone, a pad that went away, and the pads let go when the page closes
void WindowTest::pad_settings() {
    tap(rect_of(ID_PAD_TAB, 0));
    D2D1_RECT_F dz = rect_of(ID_PAD_DZ, 0);
    send(WM_LBUTTONDOWN, (dz.left + dz.right) / 2, (dz.top + dz.bottom) / 2);
    send(WM_LBUTTONUP, (dz.left + dz.right) / 2, (dz.top + dz.bottom) / 2);
    check(std::fabs(ini().pad_deadzone - 0.25f) < 0.011f, "pad: the deadzone slider saves pad_deadzone, half way is 0.25");
    tap(rect_of(ID_PAD_ROW, 0));
    Config c1 = ini();
    check(c1.hand[1].pad_device.empty() && c1.hand[1].pad == PAD_OFF, "pad: None takes the pad and its stick away");
    tap(rect_of(ID_PAD_HAND, 0));
    fl.count = 1;
    fake.set(fl);
    pad_tick();
    check(rect_of(ID_PAD_ROW, 2).left < 0 && g.cfg.hand[0].pad_device == "hid:054c:0ce6",
          "pad: a picked pad that went away stays picked, shown as not connected");
    int closes = fake.closes();
    set_page(PAGE_MOUSE);
    check(fake.closes() == closes + 1 && !g_padp.scanned, "pad: leaving the page lets go of the pads");
    g_pad_src = &g_pad_reader;
}

// 8 more clicks hide the extra pages
void WindowTest::extras_hide() {
    set_page(PAGE_MOUSE);
    frame();
    for (int k = 0; k < 5; ++k) tap(g.logo_box);
    check(g.cfg.extras && g.status_note == sub(tr(S_note_extras_hide_steps), {{L"n", L"3"}}),
          "extras: the count down says the clicks hide the pages once they are shown");
    for (int k = 0; k < 3; ++k) tap(g.logo_box);
    check(!g.cfg.extras && !read_config(g_ini).extras && g.page == PAGE_STATUS && !has(ID_NAV_MOUSE) &&
              g.status_note == tr(S_note_extras_off),
          "extras: 8 more clicks hide the pages, from the Mouse stick page back to Status");
    check(!has(ID_NAV_GYRO), "gyro: no entry in the rail while the extra pages are hidden");
    set_page(PAGE_STATUS);
    bool in_profile = false;
    for (auto& kv : ancfg::profile_values(g.cfg)) in_profile |= kv.first == "extras";
    check(ancfg::get(read_file(g_ini), "extras") == "0" && !in_profile, "extras: kept in [ancora], not part of profiles");
}

void test_window() {
    WindowTest t;
    t.sheets();
    t.extras_show();
    t.mirror();
    t.tilt();
    t.tilt_limit();
    t.tilt_left();
    t.mouse();
    t.pad_pick();
    t.pad_buttons();
    t.pad_settings();
    t.extras_hide();
}

// redraw only on a visible change: a new snapshot with the same values to 0.01
// draws nothing, a step of 0.01, the thumb or the page does
void test_redraw() {
    AncoraState keep = g_live.snap;
    bool valid = g_live.valid;
    g_live.valid = true;
    g_live.snap.tick_ms = 100000;
    g_live.snap.hand[0].raw_x = 0.300f;
    uint64_t k0 = view_key(100000);
    g_live.snap.seq += 2;
    g_live.snap.hand[0].raw_x = 0.302f;
    bool same = view_key(100000) == k0;
    g_live.snap.hand[0].raw_x = 0.312f;
    bool moved = view_key(100000) != k0;
    g_live.snap.hand[0].raw_x = 0.300f;
    g_live.snap.hand[1].touch = !g_live.snap.hand[1].touch;
    bool touched = view_key(100000) != k0;
    g_live.snap.hand[1].touch = !g_live.snap.hand[1].touch;
    g.page = PAGE_DIAG;
    bool paged = view_key(100000) != k0;
    g.page = PAGE_STATUS;
    bool back = view_key(100000) == k0;
    g_live.snap = keep;
    g_live.valid = valid;
    check(same && moved && touched && paged && back,
          "redraw: same values to 0.01 draw nothing, a 0.01 step, the thumb or the page draw");
}
