// panel_update.h
// Part of ancora_panel.h: the update check, download and setup start.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- update check ------------------------------------------------------------------------
// ancora_update.h does the network work on a worker thread, which posts its result
// to the panel window (WM_UPD_CHECKED, WM_UPD_DOWNLOADED). Automatic checks run once
// a day while update_check=1; Diagnostics has a button for a check by hand. A newer
// release shows in the rail and, while the panel is in the tray, as a tray
// notification; the update window lists the releases with their notes.
struct UpdateState {
    std::vector<upd::Release> rel;      // newest first
    upd::Version installed;             // this build; not ok for a dev build
    bool checking = false, manual = false;
    uint64_t last_check = 0;            // GetTickCount64 of the last finished check, 0 = none yet
    std::wstring balloon_for;           // version the tray notification was shown for
    // window
    bool open = false, wide = false;
    std::vector<char> expanded;         // per release: its notes are shown
    std::vector<std::wstring> groups_open;   // "0.2": its versions are listed
    float scroll = 0, tree_scroll = 0, notes_max = 0, tree_max = 0;
    int scroll_to = -1;                 // release card to bring to the top on the next draw
    int current = 0;                    // release card at the top of the notes
    D2D1_RECT_F notes_view{}, tree_view{}, more_button{};
    // setup download
    bool downloading = false, failed = false, starting = false;
    // the in-panel notice (a toast above the footer)
    std::wstring toast_closed;          // version whose notice was closed in this run
    uint64_t toast_since = 0;           // when the notice first showed, for its slide in
    // an update setup has staged for the next start of SteamVR (ancora_staged.h)
    std::wstring staged;                // its package name, empty = none waits
    upd::Version staged_version;        // not ok when the name does not tell
    FILETIME staged_time{};             // of the ready file last read
    std::atomic<uint64_t> got{0}, total{0};
    std::atomic<bool> cancel{false};
};
UpdateState g_upd;

struct CheckResult { bool ok = false; std::vector<upd::Release> rel; std::wstring error; };
struct DownloadResult { bool ok = false, only = false; std::wstring path, error; };

void show_panel();
void ensure_file();
bool committed(bool ok, const std::wstring& what, bool say = true);
void profile_refresh();
void profile_menu();
void redraw();
void path_lines(ID2D1RenderTarget* t, const D2D1_POINT_2F* p, int n, bool closed, uint32_t c, float w, bool fill = false);

std::wstring ver_text(const upd::Version& v) { return widen(upd::version_text(v)); }
std::wstring user_agent() { return std::wstring(L"ancora-panel/") + ANCORA_VERSION; }
const upd::Release* upd_newest() { return g_upd.rel.empty() ? nullptr : &g_upd.rel[0]; }

bool upd_newer() {
    const upd::Release* r = upd_newest();
    return r && (!g_upd.installed.ok || upd::compare(r->version, g_upd.installed) > 0);
}

bool upd_skipped() {
    const upd::Release* r = upd_newest();
    return r && widen(g.cfg.update_skip) == ver_text(r->version);
}

// setup names a staged package v<version, with - for .>-<date and time>: v0-3-3-20261218040941
upd::Version staged_version(const std::wstring& package) {
    int v[3] = {};
    if (swscanf_s(package.c_str(), L"v%d-%d-%d-", &v[0], &v[1], &v[2]) != 3) return {};
    char text[48];
    std::snprintf(text, sizeof(text), "%d.%d.%d", v[0], v[1], v[2]);
    return upd::parse_version(text);
}

// an update waits for the next start of SteamVR and no release newer than it is known
bool upd_ready() {
    if (g_upd.staged.empty()) return false;
    const upd::Release* r = upd_newest();
    return !r || !g_upd.staged_version.ok || upd::compare(r->version, g_upd.staged_version) <= 0;
}

// what the rail and the tray offer: a release newer than this build, not skipped and
// not already waiting for the next start
bool upd_available() { return g_upd.installed.ok && upd_newer() && !upd_skipped() && !upd_ready(); }

std::wstring group_key(const upd::Release& r) {
    return std::to_wstring(r.version.v[0]) + L"." + std::to_wstring(r.version.v[1]);
}

bool group_is_open(const std::wstring& k) {
    return std::find(g_upd.groups_open.begin(), g_upd.groups_open.end(), k) != g_upd.groups_open.end();
}

std::wstring size_text(uint64_t bytes) {
    wchar_t buf[32];
    if (bytes >= 1024 * 1024) swprintf(buf, 32, L"%.1f MB", bytes / 1048576.0);
    else swprintf(buf, 32, L"%llu KB", (unsigned long long)((bytes + 1023) / 1024));
    return buf;
}

void upd_open() {
    if (g_upd.rel.empty()) return;
    size_t n = g_upd.rel.size();
    g_upd.open = true;
    g_upd.expanded.assign(n, 0);
    // the notes of every release since this build, at most three, else the newest
    for (size_t i = 0; i < n && i < 3; ++i)
        if (!g_upd.installed.ok || upd::compare(g_upd.rel[i].version, g_upd.installed) > 0) g_upd.expanded[i] = 1;
    g_upd.expanded[0] = 1;
    g_upd.groups_open = {group_key(g_upd.rel[0])};
    g_upd.scroll = g_upd.tree_scroll = 0;
    g_upd.current = 0;
    g_upd.failed = g_upd.starting = false;
    g_focus = ID_UPD_NOW;
    g_focus_hand = 0;
}

void upd_close() {
    g_upd.open = false;
    if (g_upd.downloading) g_upd.cancel = true;
    g_focus = g.page == PAGE_DIAG ? ID_CHECK_UPDATE : ID_NAV_STATUS;
    g_focus_hand = 0;
}

void upd_check(bool manual) {
    if (manual) g_upd.manual = true;
    if (g_upd.checking) return;
    g_upd.checking = true;
    HWND h = g.hwnd;
    std::wstring ua = user_agent();
    std::thread([h, ua]() {
        auto* r = new CheckResult;
        r->ok = g_sys.fetch_releases(ua, r->rel, &r->error);
        if (!PostMessageW(h, WM_UPD_CHECKED, 0, (LPARAM)r)) delete r;
    }).detach();
}

// "-> 0.2.7 . 3.5 MB" after "You have 0.2.6": one left to right run, which in a
// right to left page reads the other way round, so its arrow points left there
std::wstring version_change(const std::wstring& to, const std::wstring& size) {
    if (!g.rtl) return L"\u2192 " + to + (size.empty() ? L"" : L"  \u00b7  " + size);
    return iso((size.empty() ? L"" : size + L"  \u00b7  ") + to + L" \u2190");
}

// tray notification, once per version and run; a click on it opens the update window
void upd_balloon() {
    const upd::Release* r = upd_newest();
    if (!r || g_upd.balloon_for == ver_text(r->version)) return;
    g_upd.balloon_for = ver_text(r->version);
    NOTIFYICONDATAW n = g.nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcsncpy_s(n.szInfoTitle, sub(tr(S_upd_title), {{L"version", ver_text(r->version)}}).c_str(), _TRUNCATE);
    std::wstring body = sub(tr(S_upd_have), {{L"version", ANCORA_VERSION}}) + L" " + version_change(ver_text(r->version), L"");
    wcsncpy_s(n.szInfo, body.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

// silent tray notification: an update waits for the next start of SteamVR
void upd_ready_balloon() {
    NOTIFYICONDATAW n = g.nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    wcsncpy_s(n.szInfoTitle, tr(S_upd_ready).c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, tr(S_upd_ready_body).c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

// looks for a staged update, every second, also in the tray: setup starts this panel again
// before it has finished staging. In the tray a notification says that the update waits,
// since a silent setup has no page of its own to say so
void upd_poll_staged() {
    std::wstring root = g_ini.substr(0, g_ini.find_last_of(L'\\'));
    FILETIME ft = file_time(staged::ready_file(root));
    if (CompareFileTime(&ft, &g_upd.staged_time) == 0) return;
    g_upd.staged_time = ft;
    std::vector<std::wstring> list = staged::read_ready(root);
    std::wstring now = list.empty() ? L"" : list.back();
    if (now == g_upd.staged) return;
    g_upd.staged = now;
    g_upd.staged_version = staged_version(now);
    g_upd.starting = false;
    if (now.empty() || (IsWindowVisible(g.hwnd) && !IsIconic(g.hwnd))) return;   // the notice shows it
    upd_ready_balloon();
}

void upd_checked(CheckResult* r) {
    bool manual = g_upd.manual;
    g_upd.checking = g_upd.manual = false;
    uint64_t now = GetTickCount64();
    // a failed check is tried again in about 3 hours, a good one in a day
    g_upd.last_check = r->ok ? now : now - 21ull * 3600 * 1000;
    trace("update check: %s, %zu release(s) %ls", r->ok ? "ok" : "failed", r->rel.size(), r->error.c_str());
    if (r->ok && !g_upd.open) g_upd.rel = std::move(r->rel);   // never under an open window
    bool ok = r->ok;
    delete r;
    if (manual) {
        if (!ok) note(tr(S_upd_offline));
        else if (upd_newer()) { show_panel(); upd_open(); }
        else note(sub(tr(S_upd_latest), {{L"version", ANCORA_VERSION}}));
    } else if (ok && upd_available() && !(IsWindowVisible(g.hwnd) && !IsIconic(g.hwnd))) {
        upd_balloon();
    }
    redraw();
}

// automatic check, from the update timer: once a day, never for a dev build
void upd_tick() {
    if (!g.cfg.update_check || !g_upd.installed.ok || g_upd.checking) return;
    uint64_t now = GetTickCount64();
    if (g_upd.last_check && now - g_upd.last_check < 24ull * 3600 * 1000) return;
    upd_check(false);
}

std::wstring downloads_folder() {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

// setups run before and downloads cut off (.part) go; a setup still running is
// locked and stays until the next time
void upd_clean_temp() {
    std::wstring dir = g_sys.update_dir();
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

// only: save to Downloads and show it there, else run it from %TEMP%\ancora-update
void upd_download(bool only) {
    const upd::Release* r = upd_newest();
    if (!r || g_upd.downloading || g_upd.starting || (!only && upd_ready())) return;
    if (r->setup_url.empty()) {   // a release without the setup: its page instead
        ShellExecuteW(g.hwnd, L"open", r->page.empty() ? upd::kReleasesPage : r->page.c_str(), nullptr, nullptr, SW_SHOW);
        return;
    }
    std::wstring dir = only ? downloads_folder() : L"";
    if (dir.empty()) {
        dir = g_sys.update_dir();
        upd_clean_temp();
        CreateDirectoryW(dir.c_str(), nullptr);
    }
    std::wstring path = dir + L"\\" + r->setup_name;
    g_upd.downloading = true;
    g_upd.failed = false;
    g_upd.cancel = false;
    g_upd.got = 0;
    g_upd.total = r->setup_size;
    HWND h = g.hwnd;
    std::wstring ua = user_agent();
    upd::Release rel = *r;
    std::thread([h, ua, rel, path, only]() {
        auto* res = new DownloadResult;
        res->only = only;
        res->path = path;
        res->ok = g_sys.download_setup(rel, ua, path, g_upd.got, g_upd.total, g_upd.cancel, &res->error);
        if (!PostMessageW(h, WM_UPD_DOWNLOADED, 0, (LPARAM)res)) delete res;
    }).detach();
}

void upd_downloaded(DownloadResult* r) {
    g_upd.downloading = false;
    trace("update download: %s %ls %ls", r->ok ? "ok" : "failed", r->path.c_str(), r->error.c_str());
    if (!r->ok) {
        g_upd.failed = !g_upd.cancel.load();
    } else if (r->only) {
        g_sys.show_file(g.hwnd, r->path);
    } else if (g_sys.run_setup(g.hwnd, r->path)) {
        g_upd.starting = true;
    } else {
        g_upd.failed = true;
    }
    delete r;
    redraw();
}

// setup ended and this panel still runs: it was cancelled, so it can be started again
void upd_poll_setup() {
    if (!g_upd.starting || g_sys.setup_runs()) return;
    g_upd.starting = false;
    redraw();
}

void upd_skip_toggle() {
    const upd::Release* r = upd_newest();
    if (!r) return;
    std::string v = upd_skipped() ? "" : upd::version_text(r->version);
    ensure_file();
    if (committed(write_key(g_ini, "update_skip", v), L"", false)) g.cfg.update_skip = v;
}

// published_at as a long date in the panel's language ("November 29, 2026"), without
// the weekday; the plain date when Windows has no such locale (toki pona)
std::wstring long_date(const std::wstring& ymd) {
    SYSTEMTIME st{};
    if (swscanf_s(ymd.c_str(), L"%hu-%hu-%hu", &st.wYear, &st.wMonth, &st.wDay) != 3) return iso(ymd);
    const wchar_t* loc = g.lang.info.code.c_str();
    DWORD cal = 0;
    if (!GetLocaleInfoEx(loc, LOCALE_ICALENDARTYPE | LOCALE_RETURN_NUMBER, (LPWSTR)&cal, sizeof(cal) / sizeof(wchar_t)) ||
        cal != CAL_GREGORIAN)
        return iso(ymd);
    wchar_t buf[96]{}, wd[48]{};
    // the weekday, which the parsed date lacks: from the date itself
    FILETIME ft;
    if (!SystemTimeToFileTime(&st, &ft) || !FileTimeToSystemTime(&ft, &st)) return iso(ymd);
    if (!GetDateFormatEx(loc, DATE_LONGDATE, &st, nullptr, buf, 96, nullptr)) return iso(ymd);
    std::wstring s = buf;
    if (GetDateFormatEx(loc, 0, &st, L"dddd", wd, 48, nullptr) && wd[0]) {
        std::wstring w = wd;
        size_t at = s.find(w);
        if (at != std::wstring::npos) {
            s.erase(at, w.size());
            const wchar_t* seps = L" ,\u060c\u3001";
            size_t a = s.find_first_not_of(seps), b = s.find_last_not_of(seps);
            s = a == std::wstring::npos ? iso(ymd) : s.substr(a, b - a + 1);
        }
    }
    return s;
}
