// panel_system.h
// Part of ancora_panel.h: what the panel takes from outside.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// ---- the system, replaceable ------------------------------------------------------------
// Every entry is the real thing here. ancora_dev.exe puts its own in place (a fixed clock,
// no keyboard, made up releases), so the code that uses them has no test or demo cases.

// %TEMP%\ancora-update, where a setup is downloaded to run
std::wstring update_temp_dir() {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    return std::wstring(tmp) + L"ancora-update";
}

void show_in_folder(HWND h, const std::wstring& path) {
    std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(h, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOW);
}

// setup closes this panel (it already does that for every install) and starts it again
// once done; /SILENT shows only its progress and its own questions, such as closing
// SteamVR when the loader changed
HANDLE g_setup = nullptr;               // the setup that was started

bool run_setup_file(HWND h, const std::wstring& path) {
    SHELLEXECUTEINFOW se{sizeof(se)};
    se.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
    se.hwnd = h;
    se.lpFile = path.c_str();
    se.lpParameters = L"/SILENT /NORESTART";
    se.nShow = SW_SHOW;
    if (!ShellExecuteExW(&se)) return false;
    if (g_setup) CloseHandle(g_setup);
    g_setup = se.hProcess;
    return true;
}

bool setup_file_runs() { return !g_setup || WaitForSingleObject(g_setup, 0) == WAIT_TIMEOUT; }

struct System {
    uint64_t (*clock)() = []() -> uint64_t { return GetTickCount64(); };      // the time a frame shows
    bool (*key_down)(int vk) = [](int vk) { return GetKeyState(vk) < 0; };    // Shift and Ctrl
    void (*overflow)(const std::wstring& s, float need, float have) = nullptr;   // told of text that does not fit
    // the block the mouse stick goes to the logic dll in, and its event (ancora_mouse.h)
    const wchar_t* mouse_map = L"" ANCORA_MOUSE_NAME;
    const wchar_t* mouse_event = L"" ANCORA_MOUSE_EVENT;
    // updates; the first two run on a worker thread
    decltype(&upd::fetch_releases) fetch_releases = upd::fetch_releases;
    decltype(&upd::download_setup) download_setup = upd::download_setup;
    std::wstring (*update_dir)() = update_temp_dir;
    void (*show_file)(HWND h, const std::wstring& path) = show_in_folder;
    bool (*run_setup)(HWND h, const std::wstring& path) = run_setup_file;
    bool (*setup_runs)() = setup_file_runs;
};
System g_sys;
