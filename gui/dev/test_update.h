// test_update.h
// Part of ancora_dev.cpp: self test of the update check and the staged update.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// update check: versions, the release list and its notes (ancora_update.h)
void test_update() {
    const std::wstring p = temp_dir() + L"ancora_selftest.ini";
    const std::wstring tmp = temp_dir();
    upd::Version a = upd::parse_version("v0.2.10"), b = upd::parse_version("0.2.9"), d = upd::parse_version("dev");
    check(a.ok && b.ok && !d.ok && upd::compare(a, b) > 0 && upd::compare(b, a) < 0 && upd::compare(a, a) == 0,
          "update: versions compare by number, 0.2.10 after 0.2.9, dev is no version");
    std::vector<upd::Release> rel;
    check(upd::parse_releases(kFakeReleases, rel) && rel.size() == 4 && rel[0].version.v[2] == 7 && rel[3].version.v[1] == 1,
          "update: release list read newest first, drafts and tags without a version left out");
    rel.resize(4);   // the checks below then fail instead of reading past the end
    check(rel[0].setup_url == L"https://github.com/poipoisiophina/ancora/releases/download/v0.2.7/ancora-setup-0.2.7.exe" &&
              rel[0].setup_size == 3712345 && rel[0].sha256.size() == 64 && rel[0].date == L"2026-12-02",
          "update: the setup asset, its size and SHA-256 digest");
    check(rel[1].setup_url.empty(), "update: a setup outside the repository's release downloads is refused");
    {
        std::vector<upd::Release> nod;
        upd::parse_releases(R"json([{"tag_name":"v0.3.0","draft":false,"assets":[{"name":"ancora-setup-0.3.0.exe",
            "size":100,"browser_download_url":"https://github.com/poipoisiophina/ancora/releases/download/v0.3.0/ancora-setup-0.3.0.exe"}]}])json",
                            nod);
        std::atomic<uint64_t> got{0}, total{0};
        std::atomic<bool> stop{false};
        upd::Release fake = nod.empty() ? upd::Release{} : nod[0];
        fake.setup_url = L"https://github.com/poipoisiophina/ancora/releases/download/v0.3.0/ancora-setup-0.3.0.exe";
        std::wstring why;
        check(nod.size() == 1 && nod[0].setup_url.empty() &&
                  !upd::download_setup(fake, L"test", std::wstring(tmp) + L"ancora_selftest.exe", got, total, stop, &why) &&
                  why == L"no checksum for this setup",
              "update: a setup without GitHub's digest is never run, its page is offered");
    }
    const auto& n = rel[0].notes;
    check(n.size() == 3 && n[0].kind == upd::KIND_NEW && n[0].items.size() == 2 && n[1].kind == upd::KIND_IMPROVED &&
              n[2].kind == upd::KIND_FIXED && n[2].items[0] == L"The tray icon comes back after Explorer restarts",
          "update: notes in sections by heading, credits and the changelog link dropped");
    check(rel[1].notes.empty(), "update: a release with only the changelog link has no notes");
    check(rel[2].notes.size() == 1 && rel[2].notes[0].items.size() == 1 &&
              rel[2].notes[0].items[0] == L"bump the actions group with 4 updates",
          "update: GitHub's generated notes keep the change, not the contributors");
    check(rel[3].notes.size() == 1 && rel[3].notes[0].title.empty(), "update: plain text notes are one untitled section");
    g_upd.rel = rel;
    g.cfg.update_skip = "0.2.7";
    g_upd.installed = upd::parse_version("0.2.6");
    bool skipped = !upd_available() && upd_newer();
    g.cfg.update_skip.clear();
    check(skipped && upd_available(), "update: a skipped version is not offered, the next one is");
    auto stage_as = [](const wchar_t* package) { g_upd.staged = package; g_upd.staged_version = staged_version(package); };
    stage_as(L"v0-2-7-20261218040941");
    check(upd_ready() && !upd_available(), "update: the version that waits for the next start is not offered again");
    stage_as(L"v0-2-6-20261218040941");
    check(!upd_ready() && upd_available(), "update: a release newer than the waiting one is offered");
    stage_as(L"p20261218040941");
    check(upd_ready() && !g_upd.staged_version.ok, "update: a waiting package without a version in its name still shows as ready");
    stage_as(L"");
    check(!upd_ready() && upd_available(), "update: nothing waits, the release is offered");
    g_upd.installed = upd::parse_version("0.2.7");
    check(!upd_available(), "update: nothing offered when the newest is installed");
    g_upd.rel.clear();
    Config uc = read_config(p);
    check(uc.update_check && uc.update_skip.empty(), "update: check on and nothing skipped by default");
}

// a download from the button to setup through the panel's own code, worker thread and window
// messages included; only the network and setup are made up (g_sys)
void test_update_flow() {
    static int setups, shown;
    static bool download_ok, setup_ok;
    static std::wstring got_path;
    const System keep_sys = g_sys;
    const std::wstring keep_ini = g_ini;
    HWND keep_hwnd = g.hwnd;
    const std::wstring root = temp_dir() + L"ancora_selftest_flow";
    staged::remove_folder(root);
    staged::make_folder(root);
    g_ini = root + L"\\ancora.ini";
    g_sys.update_dir = [] { return temp_dir() + L"ancora_selftest_flow\\download"; };
    g_sys.download_setup = [](const upd::Release&, const std::wstring&, const std::wstring& path, std::atomic<uint64_t>& got,
                              std::atomic<uint64_t>& total, const std::atomic<bool>&, std::wstring*) {
        got_path = path;
        got = total.load();
        return download_ok;
    };
    g_sys.run_setup = [](HWND, const std::wstring& path) { ++setups; return setup_ok && path == got_path; };
    g_sys.show_file = [](HWND, const std::wstring& path) { shown += path == got_path; };
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ancora_selftest_flow";
    RegisterClassExW(&wc);
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    upd::parse_releases(kFakeReleases, g_upd.rel);
    g_upd.installed = upd::parse_version("0.2.6");
    auto run = [&](bool only, bool download, bool setup) {
        setups = shown = 0;
        download_ok = download;
        setup_ok = setup;
        g_upd.failed = g_upd.starting = false;
        upd_download(only);
        MSG m;
        for (int k = 0; k < 500 && g_upd.downloading; ++k) {
            while (PeekMessageW(&m, g.hwnd, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            if (g_upd.downloading) Sleep(10);
        }
        return !g_upd.downloading;
    };
    check(run(false, true, true) && setups == 1 && !shown && g_upd.starting && !g_upd.failed &&
              got_path == root + L"\\download\\ancora-setup-0.2.7.exe", "update flow: a download runs its setup once");
    static bool runs;
    runs = true;
    g_sys.setup_runs = [] { return runs; };
    upd_poll_setup();
    bool waits = g_upd.starting;
    runs = false;
    upd_poll_setup();
    check(waits && !g_upd.starting, "update flow: a setup that was cancelled can be started again");
    check(run(false, true, false) && setups == 1 && !g_upd.starting && g_upd.failed, "update flow: a setup that does not start is a failure");
    check(run(false, false, true) && !setups && g_upd.failed, "update flow: a failed download runs no setup");
    check(run(true, true, true) && !setups && shown == 1 && !g_upd.starting, "update flow: Download only shows the file and runs nothing");
    DestroyWindow(g.hwnd);
    g.hwnd = keep_hwnd;
    g_ini = keep_ini;
    g_sys = keep_sys;
    g_upd.rel.clear();
    g_upd.failed = g_upd.starting = false;
    staged::remove_folder(root);
}

// update staged while SteamVR runs (ancora_staged.h), on a made up install folder. Each
// "power cut" is the state the files are in when the PC stops at that step
void test_staged() {
    const std::wstring tmp = temp_dir();
    std::wstring root = std::wstring(tmp) + L"ancora_selftest_staged";
    const std::wstring loader = staged::loader_file(), logic = staged::logic_file(), panel = L"ancora.exe";
    auto save = [&](const std::wstring& rel, const std::string& text) {
        std::wstring f = root + L"\\" + rel;
        staged::make_folder(f.substr(0, f.find_last_of(L'\\')));
        svr::write_all(f, text);
    };
    auto all = [&](const std::string& loader_is, const std::string& rest_is) {
        std::string a, b, e;
        svr::read_all(root + L"\\" + loader, a);
        svr::read_all(root + L"\\" + logic, b);
        svr::read_all(root + L"\\" + panel, e);
        return a == loader_is && b == rest_is && e == rest_is;
    };
    auto package = [&](const std::wstring& name, const std::string& version) {
        for (const std::wstring& f : {loader, logic, panel}) save(L"update\\" + name + L"\\" + f, version);
    };
    auto fresh = [&] {
        staged::remove_folder(root);
        for (const std::wstring& f : {loader, logic, panel}) save(f, "v1");
        save(L"ancora.ini", "mine");
    };
    auto gone = [&] { return !staged::is_folder(staged::update_dir(root)); };
    using staged::Applied;

    fresh();
    check(staged::apply(root) == Applied::Nothing && all("v1", "v1"), "staged update: a start without one changes nothing");
    package(L"p2", "v2");
    check(staged::apply(root) == Applied::Nothing && all("v1", "v1"),
          "staged update: power cut while setup writes it, the old version stays");
    check(staged::stage(root, L"p2") && all("v2", "v1"), "staged update: only the loader file changes before the next start");
    std::string ini;
    check(staged::apply(root) == Applied::Done && all("v2", "v2") && gone() &&
          svr::read_all(root + L"\\ancora.ini", ini) && ini == "mine", "staged update: the next start applies it, ancora.ini stays");
    check(staged::apply(root) == Applied::Nothing && all("v2", "v2"), "staged update: applied once only");

    fresh();
    package(L"p2", "v2");
    staged::stage(root, L"p2");
    staged::put(root + L"\\update\\p2\\" + logic, root + L"\\" + logic);
    check(staged::apply(root) == Applied::Done && all("v2", "v2") && gone(),
          "staged update: power cut while it is applied, the next start does the rest");

    fresh();
    package(L"p2", "v2");
    staged::write_ready(root, {L"p2"});
    check(staged::apply(root) == Applied::Nothing && all("v2", "v1") && staged::apply(root) == Applied::Done && all("v2", "v2"),
          "staged update: power cut before the loader is in place, never a new logic with the old loader");

    fresh();
    package(L"p2", "v2");
    staged::stage(root, L"p2");
    package(L"p3", "v3");
    check(staged::stage(root, L"p3") && !staged::is_folder(staged::update_dir(root) + L"\\p2") &&
          staged::apply(root) == Applied::Done && all("v3", "v3"), "staged update: a second one before the next start replaces the first");

    fresh();
    package(L"p2", "v2");
    staged::stage(root, L"p2");
    package(L"p3", "v3");
    staged::write_ready(root, {L"p2", L"p3"});
    check(staged::apply(root) == Applied::Done && all("v3", "v2") && staged::apply(root) == Applied::Done &&
          all("v3", "v3") && gone(), "staged update: power cut while the second is staged, the first is applied, then the second");

    fresh();
    package(L"p2", "v2");
    DeleteFileW((root + L"\\update\\p2\\" + logic).c_str());
    check(!staged::stage(root, L"p2") && !staged::stage(root, L"..") && all("v1", "v1"),
          "staged update: an incomplete package or a path as its name is refused");

    // files that are in use: this exe stands in for the running panel and loader
    fresh();
    wchar_t me[MAX_PATH]{};
    GetModuleFileNameW(nullptr, me, MAX_PATH);
    CopyFileW(me, (root + L"\\" + loader).c_str(), FALSE);
    CopyFileW(me, (root + L"\\" + panel).c_str(), FALSE);
    HMODULE m1 = LoadLibraryExW((root + L"\\" + loader).c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    HMODULE m2 = LoadLibraryExW((root + L"\\" + panel).c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    package(L"p2", "v2");
    check(m1 && m2 && staged::stage(root, L"p2") && staged::apply(root) == Applied::Done && all("v2", "v2"),
          "staged update: a loader and a panel in use are replaced");
    if (m1) FreeLibrary(m1);
    if (m2) FreeLibrary(m2);
    staged::remove_replaced(root + L"\\" + loader);
    staged::remove_replaced(root + L"\\" + panel);
    check(staged::entries(root + L"\\" + loader + L".old*").empty() && staged::entries(root + L"\\" + panel + L".old*").empty(),
          "staged update: the replaced files go once nothing uses them");
    staged::remove_folder(root);
}
