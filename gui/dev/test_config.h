// test_config.h
// Part of ancora_dev.cpp: self test of the ini file and the settings profiles.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

void test_config() {
    const std::wstring p = temp_dir() + L"ancora_selftest.ini";
    DeleteFileW(p.c_str());
    bool exists = true;
    Config c = read_config(p, &exists);
    check(!exists && !c.enable && c.hand[0].enable && c.hand[1].enable && c.hand[0].touch_gate &&
          c.hand[1].touch_gate && c.hand[0].deadzone == 0 && c.hand[1].deadzone == 0,
          "missing file reads safe defaults (disabled, both sticks set to be corrected)");
    Config d; d.enable = true; d.hand[1] = {true, false, 0.2f, 120};
    write_config_file(p, d);
    c = read_config(p, &exists);
    check(exists && c.enable && c.hand[1].enable && !c.hand[1].touch_gate && std::fabs(c.hand[1].deadzone - 0.2f) < 1e-4 &&
          c.hand[1].average_ms == 120 && c.hand[0].average_ms == 0 &&
          c.hand[0].touch_gate && c.hand[0].deadzone == 0, "full file write and read back, hands independent");
    write_key(p, "right_average_ms", "5000");
    check(read_config(p).hand[1].average_ms == kMaxAverageMs, "out of range average clamps to 300 ms");
    write_key(p, "right_average_ms", "-5");
    check(read_config(p).hand[1].average_ms == 0, "negative average reads as off");
    write_key(p, "left_touch_gate", "0");
    write_deadzone(p, 0, 0.35f);
    c = read_config(p);
    check(!c.hand[0].touch_gate && std::fabs(c.hand[0].deadzone - 0.35f) < 1e-4 &&
          std::fabs(c.hand[1].deadzone - 0.2f) < 1e-4 && c.enable, "left key writes leave right and other keys alone");
    std::string body = read_file(p);
    check(body.find("; master switch") != std::string::npos, "comments survive key writes");
    write_key(p, "right_deadzone", "7");
    check(std::fabs(read_config(p).hand[1].deadzone - 0.95f) < 1e-4, "out of range deadzone clamps to 0.95");
    write_key(p, "right_deadzone", "abc");
    check(read_config(p).hand[1].deadzone == 0.0f, "garbage deadzone reads as 0");
    write_key(p, "right_touch_gate", "1");
    write_key(p, "touch_gate", "0");
    write_key(p, "deadzone", "0.5");
    c = read_config(p);
    check(c.hand[1].touch_gate && c.hand[1].deadzone == 0.0f, "old shared keys touch_gate and deadzone are ignored");
    DeleteFileW(p.c_str());
}

// another program holds the file and lets nobody read it, for ms
struct HeldFile {
    HANDLE h;
    std::thread t;
    HeldFile(const std::wstring& path, DWORD ms) {
        h = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        t = std::thread([this, ms] { Sleep(ms); CloseHandle(h); });
    }
    ~HeldFile() { t.join(); }
};

void test_locked_file() {
    const std::wstring p = temp_dir() + L"ancora_selftest_held.ini";
    DeleteFileW(p.c_str());
    Config c;
    c.enable = true;
    c.hand[1].deadzone = 0.2f;
    write_config_file(p, c);
    ancfg::profile_save_file(p, "Racing");
    const std::string before = read_file(p);
    bool kept = true;
    for (DWORD ms : {60, 150, 250, 400, 600}) {
        bool ok;
        {
            HeldFile held(p, ms);
            ok = write_key(p, "left_touch_gate", "0");
        }
        std::string now = read_file(p);
        kept = kept && now == (ok ? ancfg::set(before, "left_touch_gate", "0") : before);
        ancfg::write_file(p, before);
    }
    check(kept, "a file another program holds keeps every setting, saved or not");
    // the panel keeps what it shows meanwhile, and reads the file once it can
    const std::wstring keep_ini = g_ini;
    const Config keep_cfg = g.cfg;
    const FILETIME keep_time = g.ini_time;
    g_ini = p;
    reread_config();
    bool read = std::fabs(g.cfg.hand[1].deadzone - 0.2f) < 1e-4;
    {
        HeldFile held(p, 700);
        reread_config();
        read = read && g.cfg.enable && std::fabs(g.cfg.hand[1].deadzone - 0.2f) < 1e-4 && !g.ini_time.dwLowDateTime;
    }
    check(read, "the panel keeps the settings it shows while the file cannot be read, and tries again");
    // the driver writes right before the panel does
    write_key(p, "right_curve", "0.30");
    committed(write_key(p, "left_touch_gate", "0"), L"", false);
    FILETIME ft = file_time(p);
    check(CompareFileTime(&ft, &g.ini_time) != 0, "after its own save the panel reads the file back, so a change of the driver shows");
    g_ini = keep_ini;
    g.cfg = keep_cfg;
    g.ini_time = keep_time;
    DeleteFileW(p.c_str());
}

// settings profiles on a file: save, change, load back, delete; the panel's
// switches flip what the file holds, not a cached copy (ancora_config.h has the
// text level tests in test\ancora_test.cpp)
void test_profiles() {
    const std::wstring p = temp_dir() + L"ancora_selftest.ini";
    Config pd;
    pd.enable = true;
    pd.hand[0].deadzone = 0.25f;
    write_config_file(p, pd);
    check(ancfg::profile_save_file(p, "Racing") && ancfg::profile_save_file(p, "Gem\xC3\xBCtlich"),
          "profiles: saved to the file, also a name that is not ASCII");
    write_deadzone(p, 0, 0.5f);
    bool found = false;
    check(ancfg::profile_load_file(p, "racing", &found) && found && std::fabs(read_config(p).hand[0].deadzone - 0.25f) < 1e-4,
          "profiles: loading puts the saved values back in use, the name in any case");
    std::string text = read_file(p);
    check(ancfg::profile_active(text) == "Racing" && ancfg::profile_names(text).size() == 2,
          "profiles: the loaded one is in use, both are listed");
    check(ancfg::profile_delete_file(p, "Racing") && ancfg::profile_names(read_file(p)).size() == 1 &&
              ancfg::profile_active(read_file(p)).empty(),
          "profiles: deleting the one in use leaves no profile in use");
    check(!ancfg::profile_save_file(p, "bad=name") && !ancfg::profile_save_file(p, ""), "profiles: bad names are refused");
    bool now = true;
    write_key(p, "left_touch_gate", "0");
    check(ancfg::toggle(p, "left_touch_gate", [](const Config& x) { return x.hand[0].touch_gate; }, &now) && now &&
              read_config(p).hand[0].touch_gate,
          "switches flip the value the file holds");
    DeleteFileW(p.c_str());
}
