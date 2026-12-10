// panel_config.h
// Part of ancora_panel.cpp: ancora.ini reads and writes, paths and files.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- config (ancora.ini) ---------------------------------------------------------
// defaults, reading, key writes and profiles are shared with the driver
// (ancora_config.h, ancora_ini_io.h): every write is one locked read, edit, atomic
// swap. Every write says whether it happened, so the panel never shows a setting
// the file does not hold.
using Config = ancfg::Config;
using HandConfig = ancfg::HandConfig;
using ancfg::widen;

std::wstring g_ini;

// "<hand><suffix>", such as left_deadzone
std::string hand_key(int i, const char* suffix) { return std::string(ancfg::kHandKey[i]) + suffix; }

// exists: the file is there and could be read
Config read_config(const std::wstring& path, bool* exists = nullptr) {
    std::string text;
    bool ok = ancfg::read_file(path, text);
    if (exists) *exists = ok;
    Config c = ancfg::parse(text);
    if (!lang_code_ok(widen(c.language))) c.language = "auto";
    return c;
}

// the language setting as the language functions take it
std::wstring lang_setting(const Config& c) { return widen(c.language); }

bool write_key(const std::wstring& path, const std::string& key, const std::string& value) {
    return ancfg::set_key(path, key.c_str(), value);
}

bool write_average(const std::wstring& path, int hand, int ms) {
    return write_key(path, hand_key(hand, "_average_ms"), std::to_string(ms));
}

bool write_deadzone(const std::wstring& path, int hand, float v) {
    return write_key(path, hand_key(hand, "_deadzone"), ancfg::num2(v));
}

// empty value = no center offset
bool write_center(const std::wstring& path, int hand, const CenterOffset& c) {
    return write_key(path, hand_key(hand, "_center"), center_format(c));
}

// what Apply on the Tune page sets, as one change, so the driver never reads a
// new deadzone with an old center or shape
bool write_tune(const std::wstring& path, int hand, const HandConfig& h) {
    return ancfg::update(path, [&](const std::string& t) {
        std::string s = ancfg::set(t, hand_key(hand, "_deadzone").c_str(), ancfg::num2(h.deadzone));
        s = ancfg::set(s, hand_key(hand, "_deadzone_shape").c_str(), dz_shape_format(h.deadzone_shape));
        return ancfg::set(s, hand_key(hand, "_center").c_str(), center_format(h.center));
    });
}

bool write_curve(const std::wstring& path, int hand, float v) {
    return write_key(path, hand_key(hand, "_curve"), ancfg::num2(v));
}

// empty value = edge stretch off. A new measurement is also the new furthest reach
// (<hand>_edge_base), so wear can lower the stretch again from there; and it is
// meant to be used, so <hand>_edge_on goes on with it, in the same change
bool write_edge(const std::wstring& path, int hand, const EdgeReach& e) {
    return ancfg::update(path, [&](const std::string& t) {
        std::string s = ancfg::set(t, hand_key(hand, "_edge").c_str(), edge_format(e));
        s = ancfg::set(s, hand_key(hand, "_edge_base").c_str(), edge_format(e));
        return e.on ? ancfg::set(s, hand_key(hand, "_edge_on").c_str(), "1") : s;
    });
}

// full file with comments, used when the file is missing (never replaces one)
bool write_config_file(const std::wstring& path, const Config& c) {
    return ancfg::update(path, [&](const std::string& t) { return t.empty() ? ancfg::format(c) : t; });
}

FILETIME file_time(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa);
    return fa.ftLastWriteTime;
}

// ---- paths and files -----------------------------------------------------------------
std::wstring local_appdata() {
    wchar_t buf[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    return buf;
}

std::string read_file_tail(const std::wstring& path, size_t max_bytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    LONGLONG start = size.QuadPart > (LONGLONG)max_bytes ? size.QuadPart - (LONGLONG)max_bytes : 0;
    LARGE_INTEGER pos; pos.QuadPart = start;
    SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
    std::string out((size_t)(size.QuadPart - start), '\0');
    DWORD rd = 0;
    if (!out.empty()) ReadFile(h, out.data(), (DWORD)out.size(), &rd, nullptr);
    out.resize(rd);
    CloseHandle(h);
    return out;
}

std::string read_file(const std::wstring& path) { return read_file_tail(path, 1 << 20); }

// SteamVR log from the "log" entry of %LOCALAPPDATA%\openvr\openvrpaths.vrpath,
// the file SteamVR itself keeps; empty when SteamVR is not set up
std::wstring steamvr_log_path() {
    svr::Paths p = svr::find_paths();
    return p.log.empty() ? L"" : p.log + L"\\vrserver.txt";
}

// an ancora driver folder among SteamVR's registered external drivers
bool driver_registered() {
    for (const std::string& d : svr::find_paths().external_drivers)
        if (svr::ends_with_nocase(d, "ancora\\driver\\ancora")) return true;
    return false;
}

// A process snapshot costs about 20 ms of CPU with several hundred processes, so a
// found vrserver.exe is kept as a handle and later checks only wait on it (no cost).
// The snapshot runs again only once that process has ended.
HANDLE g_vrserver = nullptr;

bool vrserver_running() {
    if (g_vrserver) {
        if (WaitForSingleObject(g_vrserver, 0) == WAIT_TIMEOUT) return true;
        CloseHandle(g_vrserver);
        g_vrserver = nullptr;
    }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof(pe)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (_wcsicmp(pe.szExeFile, L"vrserver.exe") == 0) {
            found = true;
            g_vrserver = OpenProcess(SYNCHRONIZE, FALSE, pe.th32ProcessID);   // null: scan again next time
            break;
        }
    CloseHandle(snap);
    return found;
}
