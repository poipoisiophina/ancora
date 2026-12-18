// ancora_panel.cpp
// ancora control panel: Win32 + Direct2D (software target), no web runtime.
// Three pages in a SteamOS style layout: Status (both controllers, per hand
// settings), Tune (measures drift from the live stick and suggests a deadzone)
// and Diagnostics. Extra pages, hidden until the rail's logo is clicked 8 times:
// the mouse stick (a knob that drives a controller's stick) and the gamepad (a
// pad's stick that does). Edits ancora.ini
// (the driver re-reads it within 250 ms) and reads live stick state the logic dll
// publishes in shared memory. Redraws only
// when something changed, at most 30 times a second, and draws nothing while
// hidden in the tray. Keyboard: Tab or arrows move focus, Enter or Space
// selects, Left/Right adjust a focused slider, Esc goes back.
// Text comes from XML language files (ancora_lang.h). A right to left language
// mirrors the whole page: shapes through one transform, text by placing it at
// the mirrored spot and laying it out right to left. The stick plots never
// mirror, since their axes are physical directions.
// Once a day the panel asks GitHub for a newer release (ancora_update.h); the
// update window shows its notes and runs the downloaded setup.
// The code is split by concern into the panel_*.h parts below, which this file
// includes in order as one translation unit: config and files, live state, Tune
// measurements, app state, update check, drawing, pages, extra pages, update window,
// refresh, actions, settings profiles, window, and the tools (screenshots, self test).
//
// Usage:
//   ancora.exe                    open the panel
//   ancora.exe --tray             start hidden in the tray
//   ancora.exe --steamvr          started by SteamVR: tray, exit when SteamVR exits
//   ancora.exe --screenshot f.png [--fake] [--page status|tune|tune-idle|edge|diag|mouse|pad|pad-buttons|gyro|gyro-left|update|update-rail|update-toast|update-ready|update-ready-window
//                                 |profile-name|profile-name-bad|profile-name-exists|profile-delete]
//                                 [--lang code] [--kbd KLID]
//                                 [--tip n] (n: settings row of the right card whose tooltip shows)
//                                 render one frame, exit (--kbd: key hints for another
//                                 keyboard layout, such as 00000407 German)
//                                 and list any text that does not fit its space
//   ancora.exe --demo-update      the panel with a made up newer release, to try the update
//                                 notice and window; the download is simulated and ends as
//                                 if Later was picked in setup
//   ancora.exe --icon-png f.png   write the 16/32/48/256 px icons side by side, exit
//   ancora.exe --icon-ico f.ico   write the app icon file that the build embeds, exit
//   ancora.exe --selftest         check ini read/write and the tune math, exit code 0 = pass
//   ancora.exe --pads [--watch]   list the gamepads as the driver sees them, with their ids;
//                                 --watch prints their sticks and buttons for 10 seconds
//   ancora.exe --add-missing-keys [--root dir]
//                                 add the settings a newer version brought to an existing
//                                 dir\ancora.ini with their defaults, exit code 0 = done
//   ancora.exe --stage-update package [--root dir]
//                                 setup put a newer version in dir\update\package while
//                                 SteamVR runs: make it the one the next start applies
//                                 (ancora_staged.h), exit code 0 = done
//   ancora.exe --finish-update [--root dir] [--panel-pid n]
//                                 run by the driver once it has applied that update:
//                                 replaces the panel n of the old version, if one is open,
//                                 and adds the missing settings
//   ancora.exe --profiles | --profile-load name | --profile-save name | --profile-delete name
//              [--root dir]       list, put in use, save the settings in use as, or delete
//                                 a settings profile in dir\ancora.ini, exit code 0 = done
//   ancora.exe --check | --register | --unregister [--root dir] [--backup-dir dir]
//                                 SteamVR side of an install (ancora_steamvr.h), exit code
//                                 0 = done, 1 = SteamVR running or failed. --root is the
//                                 install folder (default %LOCALAPPDATA%\ancora), Steam
//                                 file backups go to --backup-dir (default
//                                 %LOCALAPPDATA%\ancora-backup, which outlives an uninstall)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <imm.h>
#include <tlhelp32.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <mmsystem.h>
#include "../../driver/src/ancora_state.h"
#include "../../driver/src/ancora_average.h"
#include "../../driver/src/ancora_edge.h"
#include "../../driver/src/ancora_config.h"
#include "../../driver/src/ancora_ini_io.h"
#include "../../driver/src/ancora_staged.h"
#include "../../driver/src/ancora_rest.h"
#include "../../driver/src/ancora_mouse.h"
#include "../../driver/src/ancora_pad_read.h"
#include "ancora_lang.h"
#include "ancora_steamvr.h"
#include "ancora_update.h"
#include <shlobj.h>
// written by build_driver.bat from AppVersion in packaging\ancora.iss
#if __has_include("ancora_version.h")
#include "ancora_version.h"
#endif
#ifndef ANCORA_VERSION
#define ANCORA_VERSION L"dev"
#endif

#pragma comment(lib, "d2d1")
#pragma comment(lib, "dwrite")
#pragma comment(lib, "windowscodecs")
#pragma comment(lib, "shell32")
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "imm32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "winmm")
#pragma comment(lib, "uuid")

namespace {

// ---- palette (ancora brand) ---------------------------------------------------
D2D1_COLOR_F rgb(uint32_t c, float a = 1.0f) {
    return D2D1::ColorF(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, a);
}
const uint32_t kBg = 0x0E141B, kNav = 0x0A0F14, kCard = 0x16202B, kSel = 0x1E2A36, kWell = 0x0E141B;
const uint32_t kGrid = 0x2A3644, kLine = 0x22303D;
const uint32_t kText = 0xE6EDF3, kMuted = 0xA9B6C2, kDim = 0x8B98A5, kRaw = 0xFF6B5A, kRawText = 0xFF8A7C;
const uint32_t kOut = 0x3DDC97, kOkWell = 0x12241D, kBrass = 0xF5C451, kWarn = 0xFF9F43, kWhite = 0xFFFFFF;

const float kW = 1280, kH = 662;            // layout size in DIPs
const float kNavW = 260, kFootH = 56;
const int kTrail = 120;                     // raw trail points per stick
const uint64_t kTrailMs = 2000;
const UINT WM_TRAY = WM_APP + 1;
const UINT WM_SHOW_PANEL = WM_APP + 2;   // from a second launch: show the running panel
const UINT WM_UPD_CHECKED = WM_APP + 3;  // update check thread done, lParam: CheckResult*
const UINT WM_UPD_DOWNLOADED = WM_APP + 4;   // setup download thread done, lParam: DownloadResult*
const UINT kTimerFrame = 1, kTimerSlow = 2, kTimerUpdate = 4;
const UINT kFrameMs = 33;                   // at most 30 redraws a second

#include "panel_config.h"
#include "panel_live.h"
#include "panel_tune.h"
#include "panel_app.h"
#include "panel_update.h"
#include "panel_draw.h"
#include "panel_pages.h"
#include "panel_extras.h"
#include "panel_update_view.h"
#include "panel_refresh.h"
#include "panel_actions.h"
#include "panel_profiles.h"
#include "panel_window.h"
#include "panel_tools.h"

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    auto has = [&](const wchar_t* a) { for (int i = 1; i < argc; ++i) if (_wcsicmp(argv[i], a) == 0) return i; return 0; };
    auto arg_after = [&](const wchar_t* a, const wchar_t* def) {
        int k = has(a);
        return std::wstring(k && k + 1 < argc ? argv[k + 1] : def);
    };

    g_ini = local_appdata() + L"\\ancora\\ancora.ini";
    g.log_path = steamvr_log_path();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (has(L"--selftest")) { attach_console(); return selftest(); }
    if (has(L"--pads")) { attach_console(); return pads_command(has(L"--watch") != 0); }
    if (has(L"--add-missing-keys")) {
        std::wstring root = arg_after(L"--root", (local_appdata() + L"\\ancora").c_str());
        while (root.size() > 3 && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
        return ancfg::add_missing_keys(root + L"\\ancora.ini") ? 0 : 1;
    }
    if (has(L"--stage-update") || has(L"--finish-update")) {
        std::wstring root = arg_after(L"--root", (local_appdata() + L"\\ancora").c_str());
        while (root.size() > 3 && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
        if (has(L"--stage-update")) return staged::stage(root, arg_after(L"--stage-update", L"")) ? 0 : 1;
        return finish_update(root, wcstoul(arg_after(L"--panel-pid", L"0").c_str(), nullptr, 10));
    }
    for (const wchar_t* op : {L"--profiles", L"--profile-load", L"--profile-save", L"--profile-delete"}) {
        if (!has(op)) continue;
        attach_console();
        std::wstring root = arg_after(L"--root", (local_appdata() + L"\\ancora").c_str());
        while (root.size() > 3 && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
        return profile_command(op, ancfg::utf8(arg_after(op, L"")), root + L"\\ancora.ini");
    }
    for (const wchar_t* action : {L"check", L"register", L"unregister"}) {
        if (!has((std::wstring(L"--") + action).c_str())) continue;
        attach_console();
        // backups outside the install folder: the uninstaller deletes that folder
        // right after --unregister, and the backups must outlive it; not in %TEMP%,
        // which Storage Sense clears, and these are the only copy of the Steam files
        std::wstring root = arg_after(L"--root", (local_appdata() + L"\\ancora").c_str());
        std::wstring backups = arg_after(L"--backup-dir", (local_appdata() + L"\\ancora-backup").c_str());
        while (root.size() > 3 && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
        return svr::run(action, root, backups);
    }
    if (has(L"--icon-png")) return icon_sheet(arg_after(L"--icon-png", L"ancora_icon.png"));
    if (has(L"--icon-ico")) return write_ico(arg_after(L"--icon-ico", L"ancora.ico"));
    if (has(L"--screenshot")) {
        attach_console();
        g_fake = has(L"--fake") != 0;
        if (has(L"--tip")) g_tip_forced = _wtoi(arg_after(L"--tip", L"0").c_str());
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return screenshot(arg_after(L"--screenshot", L"ancora.png"), arg_after(L"--page", L"status"),
                          arg_after(L"--lang", L""), arg_after(L"--kbd", L""));
    }

    // --demo-update: the panel with a fixed newer release (0.2.7 over 0.2.6), to try the
    // notice, the update window and a simulated download; runs next to a real panel
    // (its own window class, no single instance lock) and never writes the update keys
    g_upd.demo = has(L"--demo-update") != 0;
    // one panel at a time: a second launch just shows the first
    HANDLE single = g_upd.demo ? nullptr : CreateMutexW(nullptr, TRUE, L"ancora_panel_single");
    if (!g_upd.demo && GetLastError() == ERROR_ALREADY_EXISTS) {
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
    g.from_steamvr = has(L"--steamvr") != 0;
    bool start_hidden = g.from_steamvr || has(L"--tray");

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    HICON icon_big = make_icon(GetSystemMetrics(SM_CXICON));
    HICON icon_small = make_icon(GetSystemMetrics(SM_CXSMICON));
    wc.hIcon = icon_big ? icon_big : LoadIcon(nullptr, IDI_APPLICATION);
    wc.hIconSm = icon_small ? icon_small : wc.hIcon;
    wc.lpszClassName = g_upd.demo ? L"ancora_panel_demo" : L"ancora_panel";
    wc.hbrBackground = CreateSolidBrush(RGB(0x0E, 0x14, 0x1B));
    RegisterClassExW(&wc);
    g_msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"ancora", style, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100,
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
    g_upd.installed = upd::parse_version(ancfg::utf8(ANCORA_VERSION));
    if (g_upd.demo) {
        upd::parse_releases(kFakeReleases, g_upd.rel);
        g_upd.installed = upd::parse_version("0.2.6");
        g.cfg.update_skip.clear();
        start_hidden = false;
        SetWindowTextW(g.hwnd, L"ancora (update demo)");
    } else {
        SetTimer(g.hwnd, kTimerUpdate, 60 * 1000, nullptr);
        upd_clean_temp();
    }
    if (!start_hidden) show_panel();
    else SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);   // trimmed like hide_panel

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (single) CloseHandle(single);
    return 0;
}
