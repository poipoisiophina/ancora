// panel_commands.h
// Part of ancora_panel.h: the command line, for setup, the driver and the scripts.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

struct Args {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    // where option o stands, 0 = not given
    int has(const wchar_t* o) const {
        for (int i = 1; i < argc; ++i) if (_wcsicmp(argv[i], o) == 0) return i;
        return 0;
    }
    std::wstring after(const wchar_t* o, const wchar_t* def) const {
        int k = has(o);
        return k && k + 1 < argc ? argv[k + 1] : def;
    }
    // --root, the install folder, without a backslash at its end
    std::wstring root() const {
        std::wstring r = after(L"--root", (local_appdata() + L"\\ancora").c_str());
        while (r.size() > 3 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
        return r;
    }
};

void attach_console() {
    // stdout already redirected to a file or pipe: keep it
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f;
        freopen_s(&f, "CONOUT$", "w", stdout);
    }
}

// --finish-update: the driver has put a new version in place at its start. A panel of the
// old version that is still open cannot read the new driver's state, so it is closed;
// SteamVR starts the new one itself when auto launch is on, else it is started here, as a
// panel that closes with SteamVR
int finish_update(const std::wstring& root, DWORD old_panel) {
    HWND w = FindWindowW(L"ancora_panel", nullptr);
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    if (old_panel && pid == old_panel) {
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
        PostMessageW(w, WM_CLOSE, 1, 0);
        if (p && WaitForSingleObject(p, 3000) != WAIT_OBJECT_0) {
            TerminateProcess(p, 0);
            WaitForSingleObject(p, 1000);
        }
        if (p) CloseHandle(p);
    }
    bool ok = ancfg::add_missing_keys(root + L"\\ancora.ini");
    staged::remove_replaced(root + L"\\ancora.exe");
    if (!old_panel) return ok ? 0 : 1;
    for (int i = 0; i < 100 && !FindWindowW(L"ancora_panel", nullptr); ++i) Sleep(200);
    if (!FindWindowW(L"ancora_panel", nullptr) && svr::process_running(L"vrserver.exe"))
        ShellExecuteW(nullptr, L"open", (root + L"\\ancora.exe").c_str(), L"--steamvr", root.c_str(), SW_HIDE);
    return ok ? 0 : 1;
}

// --pads: the gamepads as the driver lists them, with the ids ancora.ini uses; with
// --watch their sticks and buttons, ten times a second for 10 seconds
int pads_command(bool watch) {
    PadReader r;
    r.scan();
    const PadList& l = r.list();
    if (!l.count) std::printf("no gamepad found\n");
    for (int k = 0; k < l.count; ++k) std::printf("%-16s %s\n", l.id[k], l.name[k]);
    for (int n = 0; watch && n < 100; ++n) {
        Sleep(100);
        if (n % 10 == 9) r.scan();
        else for (int k = 0; k < l.count; ++k) r.poll(k);
        for (int k = 0; k < l.count; ++k) {
            const PadReading& p = l.read[k];
            std::string held;
            for (int b = 0; b < PB_END; ++b) if (p.buttons & pad_bit(b)) held += " " + pad_button_name(b);
            std::printf("%-16s left %+.2f %+.2f  right %+.2f %+.2f  triggers %.2f %.2f  buttons%s%s\n", l.id[k], p.lx, p.ly, p.rx, p.ry,
                        p.lt, p.rt, held.c_str(), p.connected ? "" : "  (not answering)");
        }
    }
    return 0;
}

// runs the command the options ask for; false: none, open the panel
bool panel_command(const Args& a, int& code) {
    auto done = [&](int c) { code = c; return true; };
    if (a.has(L"--pads")) { attach_console(); return done(pads_command(a.has(L"--watch") != 0)); }
    if (a.has(L"--add-missing-keys")) {
        std::wstring root = a.root();
        return done(ancfg::add_missing_keys(root + L"\\ancora.ini") ? 0 : 1);
    }
    if (a.has(L"--stage-update") || a.has(L"--finish-update")) {
        std::wstring root = a.root();
        if (a.has(L"--stage-update")) return done(staged::stage(root, a.after(L"--stage-update", L"")) ? 0 : 1);
        return done(finish_update(root, wcstoul(a.after(L"--panel-pid", L"0").c_str(), nullptr, 10)));
    }
    for (const wchar_t* op : {L"--profiles", L"--profile-load", L"--profile-save", L"--profile-delete"}) {
        if (!a.has(op)) continue;
        attach_console();
        std::wstring root = a.root();
        return done(profile_command(op, ancfg::utf8(a.after(op, L"")), root + L"\\ancora.ini"));
    }
    for (const wchar_t* action : {L"check", L"register", L"unregister"}) {
        if (!a.has((std::wstring(L"--") + action).c_str())) continue;
        attach_console();
        // backups outside the install folder: the uninstaller deletes that folder
        // right after --unregister, and the backups must outlive it; not in %TEMP%,
        // which Storage Sense clears, and these are the only copy of the Steam files
        std::wstring root = a.root();
        std::wstring backups = a.after(L"--backup-dir", (local_appdata() + L"\\ancora-backup").c_str());
        return done(svr::run(action, root, backups));
    }
    return false;
}
