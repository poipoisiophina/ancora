// ancora_dev.cpp
// ancora_dev.exe: the panel of ancora.exe plus what building and testing it needs. Built
// next to it by build_driver.bat, never in the installer. Everything made up is here, in
// gui/dev; the panel's code in gui/src has no case for it and is the same in both. A debug
// build: not optimized, debug runtime, symbols next to it in ancora_dev.pdb.
//
// Usage (anything else runs as in ancora.exe):
//   ancora_dev.exe --selftest         check the panel side, exit code 0 = pass
//   ancora_dev.exe --screenshot f.png [--fake] [--page name] [--lang code] [--kbd KLID] [--tip n]
//                                     render one frame, list any text that does not fit its
//                                     space, exit. --fake: made up values; --page: a preview of
//                                     dev_pages.h; --kbd: key hints for another keyboard layout,
//                                     such as 00000407 German; --tip: the tooltip of settings
//                                     row n of the right card
//   ancora_dev.exe --demo-update      the panel with a made up newer release (dev_demo.h)
//   ancora_dev.exe --icon-ico f.ico   write the app icon file that the build embeds
//   ancora_dev.exe --icon-png f.png   write the 16/32/48/256 px icons side by side

#include "../src/ancora_panel.h"
#include <crtdbg.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>

namespace {
#include "dev_data.h"
#include "dev_render.h"
#include "dev_icons.h"
#include "dev_pages.h"
#include "dev_demo.h"
#include "dev_test.h"

// a failed check of the debug runtime goes to stdout, so to the build log, and ends the
// program: its message box would hold up the build. In a debugger it breaks as usual
void report_to_stdout() {
    if (IsDebuggerPresent()) return;
    for (int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDOUT);
    }
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
}
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    report_to_stdout();
    Args a;
    panel_init();
    if (a.has(L"--selftest")) { attach_console(); return selftest(); }
    if (a.has(L"--icon-png")) return icon_sheet(a.after(L"--icon-png", L"ancora_icon.png"));
    if (a.has(L"--icon-ico")) return write_ico(a.after(L"--icon-ico", L"ancora.ico"));
    if (a.has(L"--screenshot")) {
        attach_console();
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Shot s;
        s.out = a.after(L"--screenshot", L"ancora.png");
        s.page = a.after(L"--page", L"status");
        s.lang = a.after(L"--lang", L"");
        s.kbd = a.after(L"--kbd", L"");
        s.fake = a.has(L"--fake") != 0;
        if (a.has(L"--tip")) s.tip = _wtoi(a.after(L"--tip", L"0").c_str());
        return screenshot(s);
    }
    if (a.has(L"--demo-update")) return demo_update(inst, a);
    int code = 0;
    if (panel_command(a, code)) return code;
    return panel_run(inst, a);
}
