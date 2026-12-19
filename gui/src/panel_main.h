// panel_main.h
// Part of ancora_panel.h: start, window and message loop.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

struct PanelStart {
    bool single = true;                             // a second launch only shows the first panel
    const wchar_t* window_class = L"ancora_panel";
    const wchar_t* title = L"ancora";
    std::wstring version = ANCORA_VERSION;          // the installed one, for the update check
};

// before anything else, also before a command
void panel_init() {
    g_ini = local_appdata() + L"\\ancora\\ancora.ini";
    g.log_path = steamvr_log_path();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
}

// the panel until it is closed; its exit code
int panel_run(HINSTANCE inst, const Args& a, const PanelStart& start = {}) {
    // one panel at a time: a second launch just shows the first
    HANDLE single = start.single ? CreateMutexW(nullptr, TRUE, L"ancora_panel_single") : nullptr;
    if (start.single && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"ancora_panel", nullptr)) {
            // the running panel shows itself, so its frame timer starts too; a panel
            // older than 0.1.7 ignores the message, the plain show covers it
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(other, WM_SHOW_PANEL, 0, 0);
            ShowWindow(other, SW_SHOW);
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
        }
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    create_resources();
    g.cfg = read_config(g_ini);
    g.ini_time = file_time(g_ini);
    profile_refresh();
    apply_language(lang_setting(g.cfg));
    g.from_steamvr = a.has(L"--steamvr") != 0;
    bool hidden = g.from_steamvr || a.has(L"--tray");

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    HICON icon_big = make_icon(GetSystemMetrics(SM_CXICON));
    HICON icon_small = make_icon(GetSystemMetrics(SM_CXSMICON));
    wc.hIcon = icon_big ? icon_big : LoadIcon(nullptr, IDI_APPLICATION);
    wc.hIconSm = icon_small ? icon_small : wc.hIcon;
    wc.lpszClassName = start.window_class;
    wc.hbrBackground = CreateSolidBrush(RGB(0x0E, 0x14, 0x1B));
    RegisterClassExW(&wc);
    g_msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, start.title, style, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100,
                             nullptr, nullptr, inst, nullptr);
    // size for the monitor the window lands on; repeat once if placing it moved it to another dpi
    for (int pass = 0; pass < 2; ++pass) {
        g.dpi = (float)GetDpiForWindow(g.hwnd);
        RECT r = {0, 0, (LONG)(kW * g.dpi / 96), (LONG)(kH * g.dpi / 96)};
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, (UINT)g.dpi);
        SetWindowPos(g.hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
        if ((float)GetDpiForWindow(g.hwnd) == g.dpi) break;
    }
    g.dpi = (float)GetDpiForWindow(g.hwnd);
    BOOL dark = TRUE;
    typedef HRESULT(WINAPI * DwmSet)(HWND, DWORD, LPCVOID, DWORD);
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll"))
        if (auto set = (DwmSet)GetProcAddress(dwm, "DwmSetWindowAttribute")) set(g.hwnd, 20, &dark, sizeof(dark));

    ime_allow(false);   // until the profile name field opens
    tray_add();
    refresh_slow();
    SetTimer(g.hwnd, kTimerSlow, 1000, nullptr);
    // first update check a minute after the start, so it never slows a SteamVR launch
    g_upd.installed = upd::parse_version(ancfg::utf8(start.version));
    SetTimer(g.hwnd, kTimerUpdate, 60 * 1000, nullptr);
    upd_clean_temp();
    if (!hidden) show_panel();
    else SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);   // trimmed like hide_panel

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (single) CloseHandle(single);
    return 0;
}
