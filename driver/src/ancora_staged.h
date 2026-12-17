// ancora_staged.h
// An update installed while SteamVR runs. Setup writes the new files to
// <root>\update\<package>\, laid out like <root>, and nothing that is in use changes
// until ancora starts the next time: then the loader moves them into place, before it
// loads the logic dll. Used by the loader (apply) and the panel (stage, finish).
//
// A crash or a power cut at any point leaves either the old version or the whole update:
//   stage   1. every file of the package is flushed to disk
//           2. <root>\update\ready, the list of complete packages, is replaced in one step.
//              Without it a package does not exist: a half written one is never used
//           3. the package's loader replaces the installed one in one step. The running
//              SteamVR keeps the old one, which stays mapped under another name
//   apply   only for a package whose loader is in place, so the loader that applies it is
//           the one its logic dll was built with. Each file moves in one step; what has
//           moved is gone from the package, so an apply that was cut off goes on at the
//           next start. "ready" is deleted last
// A second package staged before the first was applied is added to the list. If the PC
// stops between its steps 2 and 3, the first one still has its own loader and is applied.
#pragma once
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>

namespace staged {

inline const wchar_t* loader_file() { return L"driver\\ancora\\bin\\win64\\driver_ancora.dll"; }
inline const wchar_t* logic_file() { return L"driver\\ancora\\logic\\ancora_logic.dll"; }
inline std::wstring update_dir(const std::wstring& root) { return root + L"\\update"; }
inline std::wstring ready_file(const std::wstring& root) { return root + L"\\update\\ready"; }

inline bool is_file(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
inline bool is_folder(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// names of the entries of a folder, without . and ..
inline std::vector<std::wstring> entries(const std::wstring& pattern) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(pattern.c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return out;
    do {
        std::wstring n = fd.cFileName;
        if (n != L"." && n != L"..") out.push_back(n);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    return out;
}

// every file under dir, as paths relative to it
inline void list_files(const std::wstring& dir, const std::wstring& rel, std::vector<std::wstring>& out) {
    for (const std::wstring& n : entries(dir + L"\\" + rel + L"*")) {
        if (is_folder(dir + L"\\" + rel + n)) list_files(dir, rel + n + L"\\", out);
        else out.push_back(rel + n);
    }
}

inline void remove_folder(const std::wstring& dir) {
    for (const std::wstring& n : entries(dir + L"\\*")) {
        std::wstring p = dir + L"\\" + n;
        DWORD a = GetFileAttributesW(p.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) continue;
        if (!(a & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW(p.c_str());
        else if (a & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(p.c_str());
        else remove_folder(p);
    }
    RemoveDirectoryW(dir.c_str());
}

inline bool make_folder(const std::wstring& dir) {
    if (is_folder(dir)) return true;
    size_t cut = dir.find_last_of(L'\\');
    if (cut != std::wstring::npos && cut > 2 && !make_folder(dir.substr(0, cut))) return false;
    return CreateDirectoryW(dir.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

inline bool flush_file(const std::wstring& p) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BOOL ok = FlushFileBuffers(h);
    CloseHandle(h);
    return ok != FALSE;
}

// files replaced while in use, left under another name until nothing uses them
inline void remove_replaced(const std::wstring& file) {
    std::wstring dir = file.substr(0, file.find_last_of(L'\\') + 1);
    for (const std::wstring& n : entries(file + L".old*")) DeleteFileW((dir + n).c_str());
}

// src takes the place of dst in one step. A dll or exe in use cannot be replaced while
// dst is its only name, so it gets a second one (a hard link) first
inline bool put_once(const std::wstring& src, const std::wstring& dst) {
    const DWORD how = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    if (MoveFileExW(src.c_str(), dst.c_str(), how)) return true;
    if (!is_file(src) || !is_file(dst)) return false;
    remove_replaced(dst);
    for (int i = 0; i < 100; ++i) {
        std::wstring old = dst + L".old" + std::to_wstring(i);
        if (is_file(old)) continue;
        if (CreateHardLinkW(old.c_str(), dst.c_str(), nullptr)) {
            if (MoveFileExW(src.c_str(), dst.c_str(), how)) return true;
            DeleteFileW(old.c_str());
            return false;
        }
        // a drive without hard links: two steps, and back when the second fails
        if (!MoveFileExW(dst.c_str(), old.c_str(), MOVEFILE_WRITE_THROUGH)) return false;
        if (MoveFileExW(src.c_str(), dst.c_str(), how)) return true;
        MoveFileExW(old.c_str(), dst.c_str(), how);
        return false;
    }
    return false;
}

// a virus scanner can hold a new file for a moment, so a failed move is tried again
inline bool put(const std::wstring& src, const std::wstring& dst) {
    if (!make_folder(dst.substr(0, dst.find_last_of(L'\\')))) return false;
    for (int i = 0; i < 10; ++i) {
        if (put_once(src, dst)) return true;
        Sleep(50);
    }
    return false;
}

// a package is one folder name in <root>\update
inline bool package_name_ok(const std::wstring& n) {
    if (n.empty() || n.size() > 64) return false;
    for (wchar_t c : n) if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || c == L'-')) return false;
    return true;
}

// packages in "ready", oldest first
inline std::vector<std::wstring> read_ready(const std::wstring& root) {
    std::vector<std::wstring> out;
    HANDLE h = CreateFileW(ready_file(root).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return out;
    char buf[4096];
    DWORD n = 0;
    if (!ReadFile(h, buf, sizeof(buf), &n, nullptr)) n = 0;
    CloseHandle(h);
    std::wstring line;
    for (DWORD i = 0; i < n; ++i) {
        if (buf[i] != '\n') { line += (wchar_t)(unsigned char)buf[i]; continue; }
        if (package_name_ok(line)) out.push_back(line);
        line.clear();
    }
    return out;
}

inline bool write_ready(const std::wstring& root, const std::vector<std::wstring>& packages) {
    std::string text;
    for (const std::wstring& p : packages) { for (wchar_t c : p) text += (char)c; text += '\n'; }
    std::wstring tmp = ready_file(root) + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, text.data(), (DWORD)text.size(), &wr, nullptr) && wr == text.size() && FlushFileBuffers(h);
    CloseHandle(h);
    return ok && MoveFileExW(tmp.c_str(), ready_file(root).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// setup has written <root>\update\<package>: makes it the update the next start applies.
// False before anything in use has changed, except when only the last step failed: then
// the next start of a loader with this code does that step, and the start after it applies
inline bool stage(const std::wstring& root, const std::wstring& package) {
    std::wstring dir = update_dir(root) + L"\\" + package;
    if (!package_name_ok(package) || !is_file(dir + L"\\" + loader_file()) || !is_file(dir + L"\\" + logic_file()))
        return false;
    std::vector<std::wstring> files;
    list_files(dir, L"", files);
    for (const std::wstring& f : files) if (!flush_file(dir + L"\\" + f)) return false;
    // of the packages waiting, only the one the installed loader belongs to is still needed
    std::vector<std::wstring> list;
    for (const std::wstring& p : read_ready(root)) {
        std::wstring d = update_dir(root) + L"\\" + p;
        if (p != package && is_folder(d) && !is_file(d + L"\\" + loader_file())) list = {p};
    }
    list.push_back(package);
    if (!write_ready(root, list)) return false;
    if (!put(dir + L"\\" + loader_file(), root + L"\\" + loader_file())) return false;
    write_ready(root, {package});
    for (const std::wstring& n : entries(update_dir(root) + L"\\*"))
        if (n != package && is_folder(update_dir(root) + L"\\" + n)) remove_folder(update_dir(root) + L"\\" + n);
    return true;
}

enum class Applied { Nothing, Done, Failed };

// at the start of the loader, before it loads the logic dll
inline Applied apply(const std::wstring& root) {
    std::vector<std::wstring> list = read_ready(root);
    if (list.empty()) return Applied::Nothing;
    std::wstring use, waiting;   // waiting: staged, but its loader is not in place yet
    for (size_t i = list.size(); i-- > 0 && use.empty();) {
        std::wstring dir = update_dir(root) + L"\\" + list[i];
        if (!is_folder(dir)) continue;
        if (!is_file(dir + L"\\" + loader_file())) use = list[i];
        else if (waiting.empty()) waiting = list[i];
    }
    Applied result = Applied::Nothing;
    if (!use.empty()) {
        std::wstring dir = update_dir(root) + L"\\" + use;
        std::vector<std::wstring> files;
        list_files(dir, L"", files);
        // the logic dll first: it has to match the loader
        std::stable_partition(files.begin(), files.end(), [](const std::wstring& f) { return f == logic_file(); });
        result = Applied::Done;
        for (const std::wstring& f : files)
            if (!put(dir + L"\\" + f, root + L"\\" + f)) result = Applied::Failed;
        if (result == Applied::Failed) return result;   // the rest at the next start
    }
    if (!waiting.empty()) {
        if (put(update_dir(root) + L"\\" + waiting + L"\\" + loader_file(), root + L"\\" + loader_file()))
            write_ready(root, {waiting});
        return result;
    }
    DeleteFileW(ready_file(root).c_str());
    remove_folder(update_dir(root));
    return result;
}

} // namespace staged
