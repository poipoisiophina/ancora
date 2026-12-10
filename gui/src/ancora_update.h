// ancora_update.h
// Update check for the panel: the release list from the GitHub API of the ancora
// repository, its notes as sections, and the setup download. No UI here, so the
// panel self test runs the parsing on fixed text.
//   releases   GET api.github.com/repos/<repo>/releases (drafts skipped, pre-releases
//              kept: every ancora release so far is one), newest version first
//   notes      the release body (Markdown): "##" / "###" headings start a section,
//              "*" / "-" lines are its items, other lines are items too; GitHub's
//              generated parts ("by @user in <url>", "Full Changelog", "New
//              Contributors") are dropped
//   download   the release's ancora-setup-<version>.exe, only from the repository's
//              own release download URL, checked against the SHA-256 digest GitHub
//              lists for the asset
// Network work runs on a worker thread of the panel; these functions block.
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include <algorithm>
#include "ancora_steamvr.h"
#include "../../driver/src/ancora_config.h"

#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")

namespace upd {

const wchar_t* const kApiUrl = L"https://api.github.com/repos/poipoisiophina/ancora/releases?per_page=30";
const char* const kDownloadPrefix = "https://github.com/poipoisiophina/ancora/releases/download/";
const wchar_t* const kReleasesPage = L"https://github.com/poipoisiophina/ancora/releases";
const size_t kMaxApiBytes = 4u << 20;     // the release list
const uint64_t kMaxSetupBytes = 64u << 20;  // the installer is about 4 MB

// ---- versions --------------------------------------------------------------------
struct Version {
    int v[3] = {0, 0, 0};
    bool ok = false;
};

// "0.2.6" or "v0.2.6"; anything after the third number (such as "-beta") is ignored
inline Version parse_version(const std::string& s) {
    Version r;
    size_t p = (!s.empty() && (s[0] == 'v' || s[0] == 'V')) ? 1 : 0;
    for (int k = 0; k < 3; ++k) {
        if (p >= s.size() || s[p] < '0' || s[p] > '9') return r;
        long n = 0;
        while (p < s.size() && s[p] >= '0' && s[p] <= '9' && n < 100000) n = n * 10 + (s[p++] - '0');
        r.v[k] = (int)n;
        if (k < 2) {
            if (p >= s.size() || s[p] != '.') return r;
            ++p;
        }
    }
    r.ok = true;
    return r;
}

inline int compare(const Version& a, const Version& b) {
    for (int k = 0; k < 3; ++k)
        if (a.v[k] != b.v[k]) return a.v[k] < b.v[k] ? -1 : 1;
    return 0;
}

inline std::string version_text(const Version& v) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%d.%d.%d", v.v[0], v.v[1], v.v[2]);
    return buf;
}

// ---- release notes ------------------------------------------------------------------
using ancfg::trim;        // the ini's, the same rules
using ancfg::lower_str;

enum Kind { KIND_OTHER, KIND_NEW, KIND_IMPROVED, KIND_FIXED };

struct Section {
    std::wstring title;               // as written, empty for items before any heading
    Kind kind = KIND_OTHER;
    std::vector<std::wstring> items;
};

inline Kind kind_of(const std::string& title) {
    std::string t = lower_str(title);
    auto has = [&](const char* w) { return t.find(w) != std::string::npos; };
    if (has("fix") || has("bug")) return KIND_FIXED;
    if (has("feature") || has("new") || has("added")) return KIND_NEW;
    if (has("improv") || has("change") || has("enhanc") || has("better")) return KIND_IMPROVED;
    return KIND_OTHER;
}

// inline Markdown to plain text: [text](url) -> text, emphasis and code marks dropped
inline std::string md_plain(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '[') {
            size_t close = in.find("](", i);
            size_t end = close == std::string::npos ? std::string::npos : in.find(')', close);
            if (end != std::string::npos && in.find('\n', i) > end) {
                out += in.substr(i + 1, close - i - 1);
                i = end;
                continue;
            }
        }
        if (c == '*' || c == '`' || (c == '_' && i + 1 < in.size() && in[i + 1] == '_')) {
            if (c == '_') ++i;
            continue;
        }
        out += c;
    }
    return trim(out);
}

// a line of GitHub's generated notes, "title by @user in https://..." -> "title"
inline std::string drop_credit(const std::string& s) {
    size_t by = s.rfind(" by @");
    if (by != std::string::npos && s.find(" in https://", by) != std::string::npos) return s.substr(0, by);
    size_t in = s.rfind(" in https://");
    if (in != std::string::npos && s.find(' ', in + 4) == std::string::npos) return s.substr(0, in);
    return s;
}

inline std::vector<Section> parse_notes(const std::string& body) {
    std::vector<Section> out;
    Section cur;
    bool skip = false;   // inside a section that is left out (New Contributors)
    auto flush = [&]() {
        if (!cur.items.empty() && !skip) out.push_back(cur);
        cur = Section{};
    };
    size_t p = 0;
    while (p <= body.size()) {
        size_t e = body.find('\n', p);
        if (e == std::string::npos) e = body.size();
        std::string ln = trim(body.substr(p, e - p));
        p = e + 1;
        if (ln.empty() || ln.rfind("<!--", 0) == 0 || ln == "---") continue;
        if (ln[0] == '#') {
            flush();
            size_t h = ln.find_first_not_of('#');
            std::string title = md_plain(h == std::string::npos ? std::string() : ln.substr(h));
            skip = lower_str(title).find("contributor") != std::string::npos;
            cur.title = svr::wide(title);
            cur.kind = kind_of(title);
            continue;
        }
        if (skip) continue;
        std::string plain = md_plain(ln);
        if (lower_str(plain).rfind("full changelog", 0) == 0) continue;
        if ((ln[0] == '*' || ln[0] == '-' || ln[0] == '+') && ln.size() > 1 && ln[1] == ' ') plain = md_plain(ln.substr(2));
        plain = trim(drop_credit(plain));
        // commit titles carry the project name as a prefix ("ancora: ...")
        if (lower_str(plain).rfind("ancora: ", 0) == 0) plain = plain.substr(8);
        if (!plain.empty()) cur.items.push_back(svr::wide(plain));
    }
    flush();
    return out;
}

// ---- release list -------------------------------------------------------------------------
struct Release {
    Version version;
    std::wstring tag, page;           // page: the release on github.com
    std::wstring date;                // "2026-11-29", from published_at
    bool prerelease = false;
    std::wstring setup_url, setup_name;
    std::string sha256;               // lowercase hex, empty when GitHub lists none
    uint64_t setup_size = 0;
    std::vector<Section> notes;
};

inline std::string json_str(svr::Json& o, const char* k) {
    svr::Json* v = o.find(k);
    return v && v->type == svr::Json::Str ? v->s : std::string();
}

// the GitHub API's release list -> releases with a version, newest first
inline bool parse_releases(const std::string& text, std::vector<Release>& out) {
    svr::Json j;
    if (!svr::json_parse(text, j) || j.type != svr::Json::Arr) return false;
    out.clear();
    for (svr::Json& r : j.a) {
        if (r.type != svr::Json::Obj) continue;
        svr::Json* draft = r.find("draft");
        if (draft && draft->type == svr::Json::Bool && draft->b) continue;
        Release rel;
        std::string tag = json_str(r, "tag_name");
        rel.version = parse_version(tag);
        if (!rel.version.ok) continue;
        rel.tag = svr::wide(tag);
        std::string page = json_str(r, "html_url");
        if (page.rfind("https://github.com/", 0) == 0) rel.page = svr::wide(page);
        std::string date = json_str(r, "published_at");
        rel.date = svr::wide(date.substr(0, 10));
        svr::Json* pre = r.find("prerelease");
        rel.prerelease = pre && pre->type == svr::Json::Bool && pre->b;
        rel.notes = parse_notes(json_str(r, "body"));
        std::string want = "ancora-setup-" + version_text(rel.version) + ".exe";
        if (svr::Json* assets = r.find("assets"))
            for (svr::Json& a : assets->a) {
                if (a.type != svr::Json::Obj || json_str(a, "name") != want) continue;
                std::string url = json_str(a, "browser_download_url");
                if (url.rfind(kDownloadPrefix, 0) != 0) continue;   // only the repository's own downloads
                // only a setup the download can be checked against: without GitHub's
                // digest the panel offers the release page instead of running it
                std::string digest = lower_str(json_str(a, "digest"));
                if (digest.rfind("sha256:", 0) != 0 || digest.size() != 7 + 64 ||
                    digest.find_first_not_of("0123456789abcdef", 7) != std::string::npos) continue;
                rel.sha256 = digest.substr(7);
                rel.setup_url = svr::wide(url);
                rel.setup_name = svr::wide(want);
                if (svr::Json* size = a.find("size")) rel.setup_size = std::strtoull(size->s.c_str(), nullptr, 10);
            }
        out.push_back(std::move(rel));
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Release& a, const Release& b) { return compare(a.version, b.version) > 0; });
    return true;
}

// ---- https ------------------------------------------------------------------------------------
// GET url over https; sink gets the body in pieces and returns false to stop. total is
// the Content-Length when the server sends one. Redirects (the release download goes to
// GitHub's file host) are followed by WinHTTP, never from https to http.
using Sink = std::function<bool(const char*, size_t)>;

inline bool https_get(const std::wstring& url, const std::wstring& agent, bool api, const Sink& sink,
                      uint64_t* total, const std::atomic<bool>* cancel, std::wstring* error) {
    auto fail = [&](const wchar_t* what) { if (error) *error = what; return false; };
    URL_COMPONENTS uc{sizeof(uc)};
    wchar_t host[256]{}, path[2048]{};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    wchar_t extra[1024]{};
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return fail(L"not an https url");
    HINTERNET s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);   // Windows before 8.1
    if (!s) return fail(L"WinHttpOpen");
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    std::wstring object = std::wstring(path) + extra;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    const wchar_t* headers = api ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n" : nullptr;
    if (r && WinHttpSendRequest(r, headers, headers ? (DWORD)-1L : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, nullptr)) {
        DWORD status = 0, len = sizeof(status);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &len, WINHTTP_NO_HEADER_INDEX);
        wchar_t cl[32]{};
        len = sizeof(cl);
        if (total) *total = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &len,
                                                WINHTTP_NO_HEADER_INDEX) ? _wcstoui64(cl, nullptr, 10) : 0;
        if (status != 200) {
            if (error) *error = L"HTTP " + std::to_wstring(status);
        } else {
            std::vector<char> buf(64 * 1024);
            ok = true;
            for (;;) {
                if (cancel && cancel->load()) { ok = false; if (error) *error = L"cancelled"; break; }
                DWORD got = 0;
                if (!WinHttpReadData(r, buf.data(), (DWORD)buf.size(), &got)) { ok = false; if (error) *error = L"read failed"; break; }
                if (!got) break;
                if (!sink(buf.data(), got)) { ok = false; if (error && error->empty()) *error = L"stopped"; break; }
            }
        }
    } else if (error) {
        *error = L"no connection (" + std::to_wstring(GetLastError()) + L")";
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

inline bool fetch_releases(const std::wstring& agent, std::vector<Release>& out, std::wstring* error) {
    std::string body;
    bool ok = https_get(kApiUrl, agent, true, [&](const char* p, size_t n) {
        if (body.size() + n > kMaxApiBytes) return false;
        body.append(p, n);
        return true;
    }, nullptr, nullptr, error);
    if (!ok) return false;
    if (!parse_releases(body, out)) { if (error) *error = L"unreadable release list"; return false; }
    return true;
}

// ---- download ---------------------------------------------------------------------------------
struct Sha256 {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
            BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0);
    }
    ~Sha256() { if (h) BCryptDestroyHash(h); if (alg) BCryptCloseAlgorithmProvider(alg, 0); }
    void add(const char* p, size_t n) { if (h) BCryptHashData(h, (PUCHAR)p, (ULONG)n, 0); }
    std::string hex() {
        unsigned char d[32]{};
        if (!h || BCryptFinishHash(h, d, 32, 0) != 0) return {};
        static const char* x = "0123456789abcdef";
        std::string s;
        for (unsigned char b : d) { s += x[b >> 4]; s += x[b & 15]; }
        return s;
    }
};

// the release's setup to path (through path.part, renamed once complete and checked);
// got and total follow the progress for the panel
inline bool download_setup(const Release& rel, const std::wstring& agent, const std::wstring& path,
                           std::atomic<uint64_t>& got, std::atomic<uint64_t>& total,
                           const std::atomic<bool>& cancel, std::wstring* error) {
    if (rel.setup_url.empty()) { if (error) *error = L"no setup in this release"; return false; }
    if (rel.sha256.size() != 64) { if (error) *error = L"no checksum for this setup"; return false; }
    std::wstring part = path + L".part";
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { if (error) *error = L"cannot write " + part; return false; }
    Sha256 sha;
    got = 0;
    total = rel.setup_size;
    uint64_t length = 0;
    bool ok = https_get(rel.setup_url, agent, false, [&](const char* p, size_t n) {
        if (got + n > kMaxSetupBytes) return false;
        DWORD wr = 0;
        if (!WriteFile(f, p, (DWORD)n, &wr, nullptr) || wr != n) return false;
        sha.add(p, n);
        got += n;
        return true;
    }, &length, &cancel, error);
    CloseHandle(f);
    if (ok && rel.setup_size && got != rel.setup_size) { ok = false; if (error) *error = L"incomplete download"; }
    if (ok && sha.hex() != rel.sha256) { ok = false; if (error) *error = L"checksum mismatch"; }
    if (ok && !MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        ok = false;
        if (error) *error = L"cannot write " + path;
    }
    if (!ok) DeleteFileW(part.c_str());
    return ok;
}

} // namespace upd
