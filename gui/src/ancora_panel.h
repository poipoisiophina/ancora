// ancora_panel.h
// The whole panel as one translation unit, split by concern into the panel_*.h parts
// below, included in order: config and files, what comes from the system, live state,
// Tune measurements, app state, update check, drawing, pages, extra pages, rules, update
// window,// refresh, actions, settings profiles, window, commands, start. Two programs include it:
// ancora.exe (ancora_panel.cpp), and ancora_dev.exe (gui/dev/ancora_dev.cpp), which adds
// the previews and the self test. Nothing in gui/src knows about gui/dev.

#pragma once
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
#include <functional>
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
#include "../../driver/src/ancora_rules.h"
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
#include "panel_system.h"
#include "panel_live.h"
#include "panel_tune.h"
#include "panel_app.h"
#include "panel_update.h"
#include "panel_draw.h"
#include "panel_pages.h"
#include "panel_extras.h"
#include "panel_rules.h"
#include "panel_update_view.h"
#include "panel_refresh.h"
#include "panel_actions.h"
#include "panel_profiles.h"
#include "panel_window.h"
#include "panel_commands.h"
#include "panel_main.h"

} // namespace
