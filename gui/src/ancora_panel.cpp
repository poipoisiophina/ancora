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
// The code is in ancora_panel.h and the panel_*.h parts it includes. Previews with made up
// values, the icon files and the self test are in ancora_dev.exe (gui/dev), never shipped.
//
// Usage:
//   ancora.exe                    open the panel
//   ancora.exe --tray             start hidden in the tray
//   ancora.exe --steamvr          started by SteamVR: tray, exit when SteamVR exits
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

#include "ancora_panel.h"

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    Args args;
    panel_init();
    int code = 0;
    if (panel_command(args, code)) return code;
    return panel_run(inst, args);
}
