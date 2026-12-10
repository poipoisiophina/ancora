// panel_window.h
// Part of ancora_panel.cpp: the window, tray, messages, language and resources.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- window --------------------------------------------------------------------------------------
// pixels per layout unit, from the real client size, so drawing and hit testing always agree
float ui_scale() {
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    return rc.right > 0 ? rc.right / kW : g.dpi / 96.0f;
}

void create_target() {
    if (g.rt) return;
    RECT rc; GetClientRect(g.hwnd, &rc);
    // software target: no GPU driver stack in the process, far less memory for a small 2D panel
    g.d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                      D2D1::PixelFormat(), 96 * ui_scale(), 96 * ui_scale()),
                                  D2D1::HwndRenderTargetProperties(g.hwnd, D2D1::SizeU(rc.right, rc.bottom)), &g.rt);
    g.rt->CreateSolidColorBrush(rgb(kText), &g.br);
}

void discard_target() {
    if (g.br) { g.br->Release(); g.br = nullptr; }
    if (g.rt) { g.rt->Release(); g.rt = nullptr; }
}

void paint() {
    create_target();
    if (!g.rt) { trace("paint: no render target"); return; }
    g.rt->BeginDraw();
    draw(g.rt);
    g_drawn_key = view_key(GetTickCount64());   // what this frame shows
    if (g.rt->EndDraw() == D2DERR_RECREATE_TARGET) { discard_target(); g_drawn_key = 0; }
}

void tray_add() {
    g.nid.cbSize = sizeof(g.nid);
    g.nid.hWnd = g.hwnd;
    g.nid.uID = 1;
    g.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g.nid.uCallbackMessage = WM_TRAY;
    g.nid.hIcon = (HICON)GetClassLongPtrW(g.hwnd, GCLP_HICONSM);
    wcscpy_s(g.nid.szTip, L"ancora");
    Shell_NotifyIconW(NIM_ADD, &g.nid);
}

// puts the icon back when the shell lost it (Explorer restarted, or the PC resumed);
// NIM_MODIFY fails for an icon the shell does not have, and only then is it added again
void tray_ensure() {
    if (!Shell_NotifyIconW(NIM_MODIFY, &g.nid)) tray_add();
}

void show_panel() {
    g_upd.toast_since = 0;
    live_poll();      // the update count the rate starts from is the current one
    refresh_slow();   // the tray runs only the SteamVR check
    ShowWindow(g.hwnd, SW_SHOW);
    if (IsIconic(g.hwnd)) ShowWindow(g.hwnd, SW_RESTORE);   // minimised to the taskbar
    SetForegroundWindow(g.hwnd);
    SetTimer(g.hwnd, kTimerFrame, kFrameMs, nullptr);
}

void hide_panel() {
    sheet_close();   // closing the window cancels an open sheet
    mouse_end();     // and lets go of the mouse stick's knob
    ShowWindow(g.hwnd, SW_HIDE);
    KillTimer(g.hwnd, kTimerFrame);   // no drawing while hidden
    discard_target();                 // drop the back buffer and trim while in the tray
    if (tune_measuring()) tune_reset(g_tune.hand);
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

void redraw() { InvalidateRect(g.hwnd, nullptr, FALSE); }

// language menu under the rail button: Automatic, then every language by its own name
void language_menu() {
    g.langs = lang_list();
    HMENU menu = CreatePopupMenu();
    UINT mf = MF_STRING | (g.rtl ? MFT_RIGHTORDER | MFT_RIGHTJUSTIFY : 0);
    std::wstring auto_code = lang_resolve(g.langs, L"auto"), auto_name = auto_code;
    for (auto& li : g.langs) if (li.code == auto_code) auto_name = li.name;
    bool is_auto = _wcsicmp(lang_setting(g.cfg).c_str(), L"auto") == 0;
    AppendMenuW(menu, mf | (is_auto ? MF_CHECKED : 0), 1000, sub(tr(S_lang_auto), {{L"name", auto_name}}).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < g.langs.size(); ++i) {
        bool cur = !is_auto && _wcsicmp(g.langs[i].code.c_str(), g.lang.info.code.c_str()) == 0;
        AppendMenuW(menu, mf | (cur ? MF_CHECKED : 0), 1001 + (UINT)i, g.langs[i].name.c_str());
    }
    // open above the button, which sits low in the rail
    float sc = ui_scale();
    // the button's outer edge: left in a left to right page, right when mirrored
    float edge = g.rtl ? kW - g.lang_button.left : g.lang_button.left;
    POINT pt = {(LONG)(edge * sc), (LONG)(g.lang_button.top * sc)};
    ClientToScreen(g.hwnd, &pt);
    UINT flags = TPM_RETURNCMD | TPM_BOTTOMALIGN | (g.rtl ? TPM_RIGHTALIGN | TPM_LAYOUTRTL : TPM_LEFTALIGN);
    int cmd = TrackPopupMenu(menu, flags, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd < 1000) return;
    std::wstring pick = cmd == 1000 ? L"auto" : g.langs[cmd - 1001].code;
    ensure_file();
    if (!committed(write_key(g_ini, "language", ancfg::utf8(pick)), L"", false)) return;
    g.cfg.language = ancfg::utf8(pick);
    apply_language(pick);
    note(sub(tr(S_note_saved), {{L"what", tr(S_what_language)}}));   // in the new language
}

UINT g_msg_taskbar = 0;   // "TaskbarCreated": the shell (Explorer) started and its tray is empty

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    // Explorer restarted: every tray icon is gone, add ours again
    if (g_msg_taskbar && m == g_msg_taskbar) { tray_add(); return 0; }
    switch (m) {
    // back from sleep or hibernation: the shell may have dropped the icon, and the
    // panel's view of SteamVR is old
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            tray_ensure();
            // in the tray or minimised only the cheap SteamVR check, like the slow timer
            bool shown = IsWindowVisible(h) && !IsIconic(h);
            if (shown) live_poll();
            refresh_slow(shown);
        }
        return TRUE;
    case WM_TIMER:
        if (wp == kTimerTip) { KillTimer(h, kTimerTip); if (active_tip()) redraw(); }
        if (wp == kTimerUpdate) { SetTimer(h, kTimerUpdate, 3600 * 1000, nullptr); upd_tick(); }   // hourly from now on
        if (wp == kTimerFrame) mouse_frame();   // a held knob: still held, and fresh for the logic dll
        if (wp == kTimerFrame && refresh_fast()) redraw();
        if (wp == kTimerSlow) {
            bool shown = IsWindowVisible(h) && !IsIconic(h);   // not in the tray, not minimised
            refresh_slow(shown);
            if (shown && view_key(GetTickCount64()) != g_drawn_key) redraw();
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        paint();
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        discard_target();   // recreated at the new scale on the next paint
        // minimised to the taskbar: idle like the tray (no frames, no full refresh)
        if (wp == SIZE_MINIMIZED) {
            mouse_end();   // no frames to keep a held knob fresh
            KillTimer(h, kTimerFrame);
            if (tune_measuring()) tune_reset(g_tune.hand);
            SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        } else if (wp == SIZE_RESTORED && IsWindowVisible(h)) {
            live_poll();
            refresh_slow();
            SetTimer(h, kTimerFrame, kFrameMs, nullptr);
        }
        return 0;
    case WM_DPICHANGED: {
        g.dpi = HIWORD(wp);
        discard_target();
        RECT* r = (RECT*)lp;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        return 0;
    }
    case WM_MOUSEMOVE: {
        float x = GET_X_LPARAM(lp) / ui_scale(), y = GET_Y_LPARAM(lp) / ui_scale();
        float sx = x;   // unmirrored, for the name field's text and the mouse stick's pad
        if (g.rtl) x = kW - x;
        if (g_knob.held) {
            mouse_drag(sx, y);
            redraw();
            return 0;
        }
        if (g.drag_hand >= 0) {
            set_dragged((x - g.drag_track.left) / (g.drag_track.right - g.drag_track.left));
            redraw();
            return 0;
        }
        if (g_sheet.drag) {
            field_drag(sx);
            redraw();
            return 0;
        }
        const Region* over = hit_at(x, y);
        SetCursor(LoadCursor(nullptr, !over ? IDC_ARROW : over->id == ID_SHEET_FIELD ? IDC_IBEAM : IDC_HAND));
        if (!g_mouse_tracked) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
            g_mouse_tracked = TrackMouseEvent(&tme) != FALSE;
        }
        int key = -1;
        for (const Tip& tp : g_tips)
            if (inside(tp.r, x, y)) key = tip_key(tp);
        if (key != g_hover_key) {
            bool was_shown = active_tip() != nullptr;
            g_hover_key = key;
            g_hover_since = GetTickCount64();
            g_tip_dismissed = false;
            if (key >= 0) SetTimer(h, kTimerTip, (UINT)kTipDelayMs + 20, nullptr);
            if (was_shown) redraw();
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (!g_upd.open || g_sheet.kind) return 0;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &pt);
        float x = pt.x / ui_scale(), y = pt.y / ui_scale(), step = GET_WHEEL_DELTA_WPARAM(wp) / 120.0f;
        if (g.rtl) x = kW - x;
        if (inside(g_upd.tree_view, x, y))
            g_upd.tree_scroll = std::fmax(0.0f, std::fmin(g_upd.tree_max, g_upd.tree_scroll - step * 54));
        else
            g_upd.scroll = std::fmax(0.0f, std::fmin(g_upd.notes_max, g_upd.scroll - step * 72));
        redraw();
        return 0;
    }
    case WM_UPD_CHECKED:
        upd_checked((CheckResult*)lp);
        return 0;
    case WM_UPD_DOWNLOADED:
        upd_downloaded((DownloadResult*)lp);
        return 0;
    case WM_MOUSELEAVE: {
        g_mouse_tracked = false;
        bool was_shown = active_tip() != nullptr;
        g_hover_key = -1;
        if (was_shown) redraw();
        return 0;
    }
    case WM_LBUTTONDOWN: {
        float x = GET_X_LPARAM(lp) / ui_scale(), y = GET_Y_LPARAM(lp) / ui_scale();
        float sx = x;   // unmirrored, for the name field's text and the mouse stick's pad
        if (g.rtl) x = kW - x;
        const Region* r = hit_at(x, y);
        trace("down %.0f,%.0f id=%d hand=%d", x, y, r ? (int)r->id : 0, r ? r->hand : -1);
        g_tip_dismissed = true;
        g_focus_visible = false;
        if (r) {
            g_focus = r->id;
            g_focus_hand = r->hand;
            if (r->id == ID_SLIDER || r->id == ID_AVERAGE || r->id == ID_CURVE) {
                g.drag_hand = r->hand;
                g.drag_average = r->id == ID_AVERAGE;
                g.drag_curve = r->id == ID_CURVE;
                g.drag_track = {r->r.left + 12, r->r.top, r->r.right - 12, r->r.bottom};
                SetCapture(h);
                set_dragged((x - g.drag_track.left) / (g.drag_track.right - g.drag_track.left));
            } else if (r->id == ID_SHEET_FIELD) {
                if (field_press(sx, (wp & MK_SHIFT) != 0)) SetCapture(h);
            } else if (r->id == ID_MOUSE_PAD) {
                mouse_press(sx, y);
            } else {
                activate(r->id, r->hand);
            }
        } else if (!g_sheet.kind && !g_upd.open && inside(g.logo_box, x, y)) {
            extras_click(GetTickCount64());
        }
        redraw();
        return 0;
    }
    case WM_CAPTURECHANGED:
        g_sheet.drag = false;
        mouse_end();   // another window took the mouse: let go of the stick
        return 0;
    case WM_LBUTTONUP:
        mouse_end();
        if (g_sheet.drag) {
            g_sheet.drag = false;
            ReleaseCapture();
        }
        if (g.drag_hand >= 0) {
            int hand = g.drag_hand;
            g.drag_hand = -1;
            ReleaseCapture();
            if (g.drag_average) commit_average(hand);
            else if (g.drag_curve) commit_curve(hand);
            else commit_deadzone(hand);
            redraw();
        }
        return 0;
    case WM_KEYDOWN: {
        bool shift = GetKeyState(VK_SHIFT) < 0;
        trace("key %u focus=%d hand=%d regions=%zu", (unsigned)wp, (int)g_focus, g_focus_hand, g_regions.size());
        g_focus_visible = true;
        if (sheet_key(wp)) { redraw(); return 0; }   // Esc, Enter and the name field's editing keys
        if (wp == VK_TAB) move_focus(shift ? -1 : 1);
        else if (wp == VK_DOWN) move_focus(1);
        else if (wp == VK_UP) move_focus(-1);
        else if (wp == VK_LEFT || wp == VK_RIGHT) {
            bool more = (wp == VK_RIGHT) != g.rtl;
            if (g_focus == ID_SLIDER) {
                set_deadzone(g_focus_hand, g.cfg.hand[g_focus_hand].deadzone + (more ? 0.05f : -0.05f));
                commit_deadzone(g_focus_hand);
            } else if (g_focus == ID_AVERAGE) {
                set_average(g_focus_hand, g.cfg.hand[g_focus_hand].average_ms + (more ? 25.0f : -25.0f));
                commit_average(g_focus_hand);
            } else if (g_focus == ID_CURVE) {
                set_curve(g_focus_hand, g.cfg.hand[g_focus_hand].curve + (more ? 0.05f : -0.05f));
                commit_curve(g_focus_hand);
            } else {
                move_focus(more ? 1 : -1);
            }
        } else if (wp == VK_RETURN || wp == VK_SPACE) {
            if (g_focus != ID_SLIDER && g_focus != ID_AVERAGE && g_focus != ID_CURVE) activate(g_focus, g_focus_hand);
        } else if (g_upd.open && (wp == VK_NEXT || wp == VK_PRIOR || wp == VK_HOME || wp == VK_END)) {
            float page = g_upd.notes_view.bottom - g_upd.notes_view.top - 40;
            g_upd.scroll = wp == VK_HOME ? 0 : wp == VK_END ? g_upd.notes_max : g_upd.scroll + (wp == VK_NEXT ? page : -page);
            g_upd.scroll = std::fmax(0.0f, std::fmin(g_upd.notes_max, g_upd.scroll));
        } else if (wp == VK_ESCAPE) {
            if (g_knob.held) mouse_end();
            else if (g_upd.open) upd_close();
            else if (g.page != PAGE_STATUS) { set_page(PAGE_STATUS); g_focus = ID_NAV_STATUS; g_focus_hand = 0; }
            else hide_panel();
        }
        redraw();
        return 0;
    }
    case WM_CHAR:
        if (sheet_char((wchar_t)wp)) redraw();
        return 0;
    case WM_IME_STARTCOMPOSITION:
        ime_place();
        break;                 // DefWindowProc opens the IME's composition window there
    case WM_INPUTLANGCHANGE:   // keyboard layout switched (Win+Space): key hints follow it
        read_key_names();
        redraw();
        break;                 // DefWindowProc passes it on to child windows
    case WM_TRAY:
        if (LOWORD(lp) == NIN_BALLOONUSERCLICK && upd_newest()) { show_panel(); upd_open(); redraw(); }
        if (LOWORD(lp) == WM_LBUTTONUP) { IsWindowVisible(h) && !IsIconic(h) ? hide_panel() : show_panel(); }
        if (LOWORD(lp) == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            UINT mf = MF_STRING | (g.rtl ? MFT_RIGHTORDER | MFT_RIGHTJUSTIFY : 0);
            AppendMenuW(menu, mf, 1, tr(S_tray_open).c_str());
            AppendMenuW(menu, mf, 2, tr(S_tray_exit).c_str());
            POINT pt; GetCursorPos(&pt);
            SetForegroundWindow(h);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | (g.rtl ? TPM_LAYOUTRTL : 0), pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(menu);
            if (cmd == 1) show_panel();
            if (cmd == 2) { g.exiting = true; DestroyWindow(h); }
        }
        return 0;
    case WM_SHOW_PANEL:
        show_panel();
        return 0;
    case WM_CLOSE:
        // wParam 1: really exit (SteamVR quit, or the installer closing a running panel)
        if (wp == 1 || g.exiting) { DestroyWindow(h); return 0; }
        hide_panel();   // close button keeps ancora in the tray
        return 0;
    // logoff, shutdown, and installers through the Restart Manager (ENDSESSION_CLOSEAPP):
    // agree, then exit, so the files are free and no stale tray icon is left behind
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp) { g.exiting = true; DestroyWindow(h); }
        return 0;
    case WM_DESTROY:
        mouse_end();
        edge_sampler_stop();
        g_upd.cancel = true;   // a download in progress stops; its .part goes on the next start
        Shell_NotifyIconW(NIM_DELETE, &g.nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---- language -------------------------------------------------------------------------------
Lang load_lang(const std::wstring& code) {
    Lang l;
    if (code == L"qps-ploc" || code == L"qps-plocm") { lang_pseudo(l, g.en, code == L"qps-plocm"); return l; }
    for (auto& li : g.langs)
        if (_wcsicmp(li.code.c_str(), code.c_str()) == 0) {
            l.info = li;
            lang_parse(lang_bytes(li), l.info, &l);
            return l;
        }
    l.info.code = code;
    l.error = L"no language file";
    return l;
}

void make_formats() {
    IDWriteTextFormat** all[] = {&g.f_title, &g.f_logo, &g.f_nav, &g.f_h2, &g.f_big, &g.f_body,
                                 &g.f_small, &g.f_label, &g.f_mono, &g.f_mono_big, &g.f_path, &g.f_note, &g.f_note_cap,
                                 &g.f_input};
    for (auto f : all) if (*f) { (*f)->Release(); *f = nullptr; }
    g.f_title    = make_format(28, DWRITE_FONT_WEIGHT_BOLD);
    g.f_logo     = make_format(24, DWRITE_FONT_WEIGHT_BOLD);
    g.f_nav      = make_format(17, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g.f_h2       = make_format(17, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g.f_big      = make_format(26, DWRITE_FONT_WEIGHT_BOLD);
    g.f_body     = make_format(15, DWRITE_FONT_WEIGHT_NORMAL);
    g.f_small    = make_format(13, DWRITE_FONT_WEIGHT_NORMAL);
    g.f_label    = make_format(13, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g.f_mono     = make_format(14, DWRITE_FONT_WEIGHT_NORMAL, true);
    g.f_mono_big = make_format(26, DWRITE_FONT_WEIGHT_NORMAL, true);
    g.f_input    = make_format(17, DWRITE_FONT_WEIGHT_NORMAL);
    // Japanese fonts (Yu Gothic, Meiryo) draw the backslash as a yen sign and Korean
    // ones (Malgun Gothic) as a won sign, so a path in the language's font shows those
    // between its folders; paths use Segoe UI in every language
    g.f_path     = make_format(13, DWRITE_FONT_WEIGHT_NORMAL, false, L"Segoe UI");
    // release notes come from GitHub in English: Segoe UI, read left to right in every language
    g.f_note     = make_format(15, DWRITE_FONT_WEIGHT_NORMAL, false, L"Segoe UI");
    g.f_note_cap = make_format(12, DWRITE_FONT_WEIGHT_BOLD, false, L"Segoe UI");
    g.f_note->SetReadingDirection(DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
    g.f_note_cap->SetReadingDirection(DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
}

// setting: "auto" or a language code, as in the ini; also reloads the files, so an
// edited or new file in the lang folder shows on the next pick from the menu
void apply_language(const std::wstring& setting) {
    if (g.en.info.code.empty()) {
        g.en = load_lang(L"en");
        for (int k = 0; k < S_COUNT; ++k)   // no English file at all: show the keys
            if (g.en.s[k].empty()) g.en.s[k] = widen(kStrKey[k]);
    }
    std::wstring code = lang_resolve(g.langs, setting);
    g.lang = code == L"en" ? g.en : load_lang(code);
    g.lang_setting = setting;
    g.rtl = g.lang.info.rtl;
    make_formats();
    trace("language %ls -> %ls rtl=%d missing=%d", setting.c_str(), code.c_str(), (int)g.rtl, g.lang.missing());
}

void create_resources() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g.d2d);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g.dw);
    float dashes[2] = {3, 3};
    g.d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                                         D2D1_LINE_JOIN_MITER, 10, D2D1_DASH_STYLE_CUSTOM, 0),
                             dashes, 2, &g.dash);
    g.langs = lang_list();
    apply_language(L"auto");
    read_key_names();
}

// anchor mark rendered to an HICON of px by px; used for the window, taskbar and tray
// the anchor mark on its dark disc, px by px, premultiplied BGRA
IWICBitmap* render_mark(IWICImagingFactory* wic, int px) {
    IWICBitmap* bmp = nullptr;
    wic->CreateBitmap(px, px, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    ID2D1RenderTarget* rt = nullptr;
    g.d2d->CreateWicBitmapRenderTarget(bmp, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                           D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                           96, 96), &rt);
    ID2D1SolidColorBrush* saved_br = g.br;
    rt->CreateSolidColorBrush(rgb(kText), &g.br);
    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    float c = px / 2.0f;
    circle(rt, c, c, c - 0.5f, 0x0B0F14);
    // small sizes: anchor fills the disc so it stays readable in the tray and title bar
    draw_mark(rt, c, c, c * (px <= 32 ? 0.98f : 0.82f), px <= 16 ? 2.0f : px <= 32 ? 1.5f : 1.2f);
    rt->EndDraw();
    g.br->Release();
    g.br = saved_br;
    rt->Release();
    return bmp;
}

HICON make_icon(int px) {
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))))
        return nullptr;
    IWICBitmap* bmp = render_mark(wic, px);
    std::vector<uint32_t> pixels((size_t)px * px);
    bmp->CopyPixels(nullptr, px * 4, (UINT)(pixels.size() * 4), (BYTE*)pixels.data());
    bmp->Release();
    wic->Release();
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi); bi.bV5Width = px; bi.bV5Height = -px; bi.bV5Planes = 1; bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color) return nullptr;
    std::memcpy(bits, pixels.data(), pixels.size() * 4);
    HBITMAP mask = CreateBitmap(px, px, 1, 1, nullptr);
    ICONINFO ii{TRUE, 0, 0, mask, color};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}
