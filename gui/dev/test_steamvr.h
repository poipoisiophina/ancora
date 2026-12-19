// test_steamvr.h
// Part of ancora_dev.cpp: self test of the SteamVR registration.
// Not a header of its own: included in order, inside an unnamed namespace, as one
// translation unit.

// the result of f, with what it prints left out: the edits report their progress, also the
// expected "cannot read" of the broken file, and the test log holds only PASS and FAIL lines
template <class F> auto silent(F f) {
    std::fflush(stdout);
    int out = _fileno(stdout), keep = out >= 0 ? _dup(out) : -1, nul = -1;
    if (keep >= 0) _sopen_s(&nul, "NUL", _O_WRONLY, _SH_DENYNO, 0);
    if (nul >= 0) { _dup2(nul, out); _close(nul); }
    auto r = f();
    std::fflush(stdout);
    if (keep >= 0) { _dup2(keep, out); _close(keep); }
    return r;
}

// SteamVR registration edits (ancora_steamvr.h), on temp copies of Steam files
void test_steamvr() {
    const std::wstring tmp = temp_dir();
    svr::Json j;
    std::string src = "\xEF\xBB\xBF{\"a\":[1,-2.5e3,true,null,\"x\\\"\\\\\\u00e9\\ud83d\\ude00\\n\"],\"b\":{},\"c\":[]}";
    check(svr::json_parse(src, j) && j.o.size() == 3 && j.o[0].second.a[1].s == "-2.5e3" &&
          j.o[0].second.a[4].s == "x\"\\\xC3\xA9\xF0\x9F\x98\x80\n", "json reads BOM, numbers as text, escapes and surrogates");
    std::string w;
    svr::json_write(w, j);
    svr::Json back;
    std::string w2;
    check(svr::json_parse(w, back) && (svr::json_write(w2, back), w2 == w) && back.o[0].first == "a" &&
          back.o[2].first == "c", "json write round trips and keeps key order");
    check(!svr::json_parse("{\"a\":1,}", j) && !svr::json_parse("{\"a\":1} x", j) && !svr::json_parse("", j) &&
          !svr::json_parse(std::string(200, '['), j), "broken or too deep json is refused");

    std::wstring dir = std::wstring(tmp) + L"ancora_selftest_steam";
    svr::remove_tree(dir);
    svr::make_dirs(dir);
    std::wstring bak = dir + L"\\backup", app = dir + L"\\appconfig.json", set = dir + L"\\steamvr.vrsettings";
    std::wstring man = L"C:\\Users\\T\\AppData\\Local\\ancora\\ancora.vrmanifest";
    std::string mu = svr::utf8(man);
    auto load = [](const std::wstring& p) { std::string s; svr::Json r; svr::read_all(p, s); svr::json_parse(s, r); return r; };
    auto backups = [&]() { int n = 0; WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((bak + L"\\*.bak").c_str(), &fd);
                           if (f != INVALID_HANDLE_VALUE) { do ++n; while (FindNextFileW(f, &fd)); FindClose(f); } return n; };
    auto add = [&] { return silent([&] { return svr::appconfig_register(app, man, bak); }); };
    auto edit = [](const std::wstring& file, const std::wstring& to, auto change) {
        return silent([&] { return svr::edit_json(file, to, change); });
    };

    check(add() && load(app).find("manifest_paths")->a.size() == 1 &&
          load(app).find("manifest_paths")->a[0].s == mu && backups() == 0, "register creates a missing appconfig.json");
    svr::write_all(app, "{\"manifest_paths\":[\"D:\\\\other\\\\x.vrmanifest\",\"E:\\\\old\\\\ANCORA.vrmanifest\"],\"keep\":7}");
    check(add(), "register edits an existing appconfig.json");
    svr::Json a = load(app);
    check(a.find("manifest_paths")->a.size() == 2 && a.find("manifest_paths")->a[0].s == "D:\\other\\x.vrmanifest" &&
          a.find("manifest_paths")->a[1].s == mu && a.find("keep")->s == "7" && backups() == 1,
          "old ancora manifest replaced, others kept, backup made");
    check(add() && backups() == 1, "repeated register writes nothing");
    svr::write_all(app, "{ broken");
    check(!add() && load(app).type == svr::Json::Null, "unreadable appconfig.json left alone");

    svr::write_all(app, "{\"manifest_paths\":[\"D:\\\\other\\\\x.vrmanifest\",\"" + std::string("C:\\\\a\\\\ancora.vrmanifest") + "\"]}");
    svr::write_all(set, "{\"driver_ancora\":{\"x\":1},\"ancora.panel\":{},\"steamvr\":{\"y\":2},"
                        "\"system.generated.ancora_probe.exe\":{},\"system.generated.probe.exe\":{}}");
    int before = backups();
    auto unapp = [](svr::Json& x) { return svr::appconfig_set(x, std::string()); };
    check(edit(set, bak, svr::vrsettings_strip) == svr::Edit::Written &&
          edit(app, bak, unapp) == svr::Edit::Written && backups() == before + 2,
          "unregister strips both files with backups");
    svr::Json s = load(set);
    check(s.o.size() == 2 && s.o[0].first == "steamvr" && s.find("steamvr")->find("y")->s == "2" &&
          s.find("system.generated.probe.exe") && load(app).find("manifest_paths")->a.size() == 1,
          "only ancora's entries removed, a plain probe.exe section of another program stays");
    check(edit(set, bak, svr::vrsettings_strip) == svr::Edit::Unchanged &&
          edit(app, bak, unapp) == svr::Edit::Unchanged && backups() == before + 2,
          "second unregister changes nothing and makes no backup");
    check(edit(dir + L"\\missing.json", bak, svr::vrsettings_strip) == svr::Edit::Unchanged,
          "missing Steam file is skipped");
    svr::remove_tree(dir);
}
