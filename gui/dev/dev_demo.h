// dev_demo.h
// Part of ancora_dev.cpp: --demo-update, the panel with a made up newer release.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// The panel's own update code runs, only the network and setup are made up (g_sys): a
// release 0.2.7 over 0.2.6, a download of about three seconds, and a setup that ends as
// if Later was picked. It works on a copy of ancora.ini in %TEMP%\ancora-demo, so it can
// run next to a real panel and changes no setting.
std::wstring demo_root() { return temp_dir() + L"ancora-demo"; }

bool demo_fetch(const std::wstring&, std::vector<upd::Release>& out, std::wstring*) {
    return upd::parse_releases(kFakeReleases, out);
}

bool demo_download(const upd::Release& r, const std::wstring&, const std::wstring&, std::atomic<uint64_t>& got,
                   std::atomic<uint64_t>& total, const std::atomic<bool>& cancel, std::wstring*) {
    const int steps = 90;
    total = r.setup_size ? r.setup_size : 1;
    for (int k = 1; k <= steps && !cancel; ++k) {
        Sleep(kFrameMs);
        got = total * k / steps;
    }
    return !cancel;
}

bool demo_setup(HWND, const std::wstring&) {
    staged::make_folder(staged::update_dir(demo_root()));
    staged::write_ready(demo_root(), {L"v0-2-7-demo"});   // the panel finds it like a real one
    note(L"demo: setup ran and Later was picked");
    return true;
}

int demo_update(HINSTANCE inst, const Args& a) {
    std::string ini = read_file(g_ini);
    staged::remove_folder(demo_root());
    staged::make_folder(demo_root());
    g_ini = demo_root() + L"\\ancora.ini";
    if (ini.empty()) write_config_file(g_ini, Config{});
    else ancfg::write_file(g_ini, ini);
    write_key(g_ini, "update_skip", "");

    g_sys.fetch_releases = demo_fetch;
    g_sys.download_setup = demo_download;
    g_sys.update_dir = [] { return demo_root() + L"\\download"; };
    g_sys.show_file = [](HWND, const std::wstring&) { note(L"demo: the setup would now show in Downloads"); };
    g_sys.run_setup = demo_setup;
    upd::parse_releases(kFakeReleases, g_upd.rel);   // known from the start, not after a minute

    PanelStart start;
    start.single = false;
    start.window_class = L"ancora_panel_demo";
    start.title = L"ancora (update demo)";
    start.version = L"0.2.6";
    return panel_run(inst, a, start);
}
