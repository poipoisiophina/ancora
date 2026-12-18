// ancora_pad_read.h
// PadReader: the pads themselves, as a PadSource (ancora_pad.h), for the logic dll
// inside vrserver and for the panel's Gamepad page. Neither needs a window or focus,
// so this works while the game is in the background.
//   XInput: Xbox pads, and pads Steam Input or DS4Windows present as Xbox pads.
//   HID: every other gamepad, from its own input reports: PS4 and PS5 pads by their
//   report layout (ancora_pad.h), any other through its descriptor (left stick X/Y,
//   right stick Z/Rz, else Rx/Ry; buttons from the button page, the d-pad from its hat).
// No DirectInput or winmm joystick calls: those run DirectInput inside the process.
// An Xbox pad shows up on both; its HID twin (Microsoft's vendor id) is left out while
// any XInput pad is there. The list holds the XInput slots first, then the HID pads
// in device path order, so the panel and the driver give a pad the same id. HID pads
// stay open between scans; a HID device that is no gamepad is remembered and never
// opened for reading.
// Names come from the pads: for one on Bluetooth the name of its Bluetooth device, as
// Windows' Bluetooth settings show it (a Bluetooth LE pad's HID product string is only
// Windows' generic "Bluetooth LE XINPUT compatible input device"), else the HID product
// string. An XInput pad takes the name of the HID device with its vendor and product id
// (XInput gives those through its undocumented XInputGetCapabilitiesEx). Then the name
// in Windows' game controller settings, else the two ids.

#pragma once
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "ancora_pad.h"

#pragma comment(lib, "advapi32")
#pragma comment(lib, "setupapi")
#pragma comment(lib, "cfgmgr32")
#pragma comment(lib, "hid")

namespace padio {

// a UTF-16 name into a UTF-8 buffer; false (and "") when it is empty or does not fit
inline bool to_utf8(const wchar_t* w, char* out, int size) {
    out[0] = 0;
    if (!w[0] || !WideCharToMultiByte(CP_UTF8, 0, w, -1, out, size, nullptr, nullptr)) { out[0] = 0; return false; }
    out[size - 1] = 0;
    return true;
}

// the name Windows' game controller settings show: OEMName under VID_xxxx&PID_xxxx
inline bool oem_name(WORD vid, WORD pid, char* out, int size) {
    wchar_t key[160], w[kPadNameLen]{};
    swprintf(key, 160, L"System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\VID_%04X&PID_%04X",
             vid, pid);
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        DWORD bytes = sizeof(w) - sizeof(wchar_t);
        if (RegGetValueW(root, key, L"OEMName", RRF_RT_REG_SZ, nullptr, w, &bytes) == ERROR_SUCCESS && to_utf8(w, out, size))
            return true;
    }
    return false;
}

// every HID interface present now, in path order
inline std::vector<std::wstring> hid_paths() {
    std::vector<std::wstring> v;
    GUID g;
    HidD_GetHidGuid(&g);
    HDEVINFO set = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return v;
    SP_DEVICE_INTERFACE_DATA ifd{sizeof(ifd)};
    alignas(8) BYTE buf[4096];
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &g, i, &ifd); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need || need > sizeof(buf)) continue;
        auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buf;
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) v.push_back(det->DevicePath);
    }
    SetupDiDestroyDeviceInfoList(set);
    std::sort(v.begin(), v.end());
    return v;
}

// the name of the Bluetooth device the HID interface at path belongs to: the nearest
// device above it in the device tree that is a Bluetooth device (BTHLE\DEV_..., or
// BTHENUM\DEV_...), by its friendly name; false when it is none on Bluetooth
inline bool bt_name(const std::wstring& path, char* out, int size) {
    HDEVINFO set = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (set == INVALID_HANDLE_VALUE) return false;
    SP_DEVICE_INTERFACE_DATA ifd{sizeof(ifd)};
    SP_DEVINFO_DATA did{sizeof(did)};
    alignas(8) BYTE buf[4096];
    auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buf;
    det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    bool got = false;
    if (SetupDiOpenDeviceInterfaceW(set, path.c_str(), 0, &ifd) &&
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, sizeof(buf), nullptr, &did)) {
        DEVINST dev = did.DevInst;
        for (int up = 0; up < 4 && CM_Get_Parent(&dev, dev, 0) == CR_SUCCESS; ++up) {
            wchar_t id[MAX_DEVICE_ID_LEN];
            if (CM_Get_Device_IDW(dev, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) break;
            if (_wcsnicmp(id, L"BTHLE\\DEV_", 10) != 0 && _wcsnicmp(id, L"BTHENUM\\DEV_", 12) != 0) continue;
            wchar_t w[kPadNameLen]{};
            ULONG bytes = sizeof(w) - sizeof(wchar_t);
            got = CM_Get_DevNode_Registry_PropertyW(dev, CM_DRP_FRIENDLYNAME, nullptr, w, &bytes, 0) == CR_SUCCESS &&
                  to_utf8(w, out, size);
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return got;
}

// a HID device opened for neither reading nor writing, which needs no access rights:
// enough for its ids, its descriptor and its product string
inline HANDLE hid_probe(const std::wstring& path) {
    return CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
}

// the name of the HID device with this vendor and product id: its Bluetooth name, else
// its product string
inline bool hid_name(WORD vid, WORD pid, char* out, int size) {
    for (const std::wstring& path : hid_paths()) {
        HANDLE h = hid_probe(path);
        if (h == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES a{sizeof(a)};
        wchar_t w[kPadNameLen]{};
        bool got = HidD_GetAttributes(h, &a) && a.VendorID == vid && a.ProductID == pid &&
                   (bt_name(path, out, size) ||
                    (HidD_GetProductString(h, w, sizeof(w) - sizeof(wchar_t)) && to_utf8(w, out, size)));
        CloseHandle(h);
        if (got) return true;
    }
    return false;
}

} // namespace padio

// ---- XInput ----------------------------------------------------------------------------------
// xinput1_4.dll (else 9_1_0, else 1_3) from System32, loaded on the first read
class XInputPads {
public:
    bool read(DWORD slot, PadReading& r) {
        load();
        State s{};
        if (!get_ || get_(slot, &s) != ERROR_SUCCESS) return false;
        r = PadReading{};
        r.connected = true;
        r.lx = pad_xinput_axis(s.lx);
        r.ly = pad_xinput_axis(s.ly);
        r.rx = pad_xinput_axis(s.rx);
        r.ry = pad_xinput_axis(s.ry);
        r.lt = s.lt / 255.0f;
        r.rt = s.rt / 255.0f;
        r.buttons = pad_xinput_buttons(s.buttons, s.lt, s.rt);
        return true;
    }

    // the pad's vendor and product id; false on an XInput without XInputGetCapabilitiesEx
    bool ids(DWORD slot, WORD& vid, WORD& pid) {
        load();
        CapsEx c{};
        if (!caps_ || caps_(1, slot, 0, &c) != ERROR_SUCCESS) return false;
        vid = c.vid;
        pid = c.pid;
        return true;
    }

private:
    struct State {   // XINPUT_STATE, without xinput.h (it differs between SDKs)
        DWORD packet;
        WORD buttons;
        BYTE lt, rt;
        SHORT lx, ly, rx, ry;
    };
    struct CapsEx {  // XINPUT_CAPABILITIES_EX of xinput1_4.dll
        BYTE type, subtype;
        WORD flags;
        WORD buttons;
        BYTE lt, rt;
        SHORT lx, ly, rx, ry;
        WORD rumble_l, rumble_r;
        WORD vid, pid, version, unknown1;
        DWORD unknown2;
    };
    using GetStateFn = DWORD(WINAPI*)(DWORD, State*);
    using GetCapsExFn = DWORD(WINAPI*)(DWORD, DWORD, DWORD, CapsEx*);
    GetStateFn get_ = nullptr;
    GetCapsExFn caps_ = nullptr;
    bool loaded_ = false;

    void load() {
        if (loaded_) return;
        loaded_ = true;
        for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput9_1_0.dll", L"xinput1_3.dll"}) {
            HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!m || !(get_ = (GetStateFn)GetProcAddress(m, "XInputGetState"))) continue;
            caps_ = (GetCapsExFn)GetProcAddress(m, MAKEINTRESOURCEA(108));   // only in xinput1_4
            return;
        }
    }
};

// ---- one HID gamepad -------------------------------------------------------------------------
// Open for overlapped reads; drain() takes every report waiting and keeps the newest.
// A read in flight writes into buf, so close() waits for it before anything goes.
class HidPad {
public:
    std::wstring path;
    WORD vid = 0, pid = 0;
    char name[kPadNameLen] = {};
    PadReading last;
    bool dead = false;              // a read failed: unplugged or switched off

    HidPad() = default;
    HidPad(const HidPad&) = delete;
    HidPad& operator=(const HidPad&) = delete;
    ~HidPad() { close(); }

    // false when it cannot be read now, and *not_pad when it is no gamepad at all
    bool open(const std::wstring& device_path, bool* not_pad) {
        *not_pad = false;
        path = device_path;
        HANDLE probe = padio::hid_probe(path);
        if (probe == INVALID_HANDLE_VALUE) return false;
        HIDP_CAPS caps{};
        bool pad = HidD_GetPreparsedData(probe, &pp_) && HidP_GetCaps(pp_, &caps) == HIDP_STATUS_SUCCESS &&
                   caps.UsagePage == 0x01 && (caps.Usage == 0x04 || caps.Usage == 0x05) &&
                   caps.InputReportByteLength >= 2 && caps.InputReportByteLength <= sizeof(buf_);
        HIDD_ATTRIBUTES a{sizeof(a)};
        if (pad && HidD_GetAttributes(probe, &a)) { vid = a.VendorID; pid = a.ProductID; }
        wchar_t w[kPadNameLen]{};
        if (pad && !padio::bt_name(path, name, sizeof(name)) &&
            !(HidD_GetProductString(probe, w, sizeof(w) - sizeof(wchar_t)) && padio::to_utf8(w, name, sizeof(name))) &&
            !padio::oem_name(vid, pid, name, sizeof(name)))
            std::snprintf(name, sizeof(name), "%04x:%04x", vid, pid);
        CloseHandle(probe);
        if (!pad) { *not_pad = true; close(); return false; }
        report_len_ = caps.InputReportByteLength;
        sony_ = pad_sony_model(vid, pid);
        find_axes(caps);
        h_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OVERLAPPED, nullptr);
        ov_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (h_ == INVALID_HANDLE_VALUE || !ov_.hEvent) { close(); return false; }
        return true;
    }

    void close() {
        if (h_ != INVALID_HANDLE_VALUE) {
            if (pending_) {
                DWORD n;
                CancelIoEx(h_, &ov_);
                GetOverlappedResult(h_, &ov_, &n, TRUE);
            }
            CloseHandle(h_);
        }
        if (ov_.hEvent) CloseHandle(ov_.hEvent);
        if (pp_) HidD_FreePreparsedData(pp_);
        h_ = INVALID_HANDLE_VALUE;
        ov_ = OVERLAPPED{};
        pp_ = nullptr;
        pending_ = false;
    }

    void drain() {
        if (dead || h_ == INVALID_HANDLE_VALUE) return;
        for (int i = 0; i < 64; ++i) {
            if (!pending_) {
                ResetEvent(ov_.hEvent);
                if (!ReadFile(h_, buf_, report_len_, nullptr, &ov_) && GetLastError() != ERROR_IO_PENDING) { dead = true; return; }
                pending_ = true;
            }
            DWORD n = 0;
            if (!GetOverlappedResult(h_, &ov_, &n, FALSE)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE) return;   // no report waiting
                pending_ = false;
                dead = true;
                return;
            }
            pending_ = false;
            parse(n);
        }
    }

private:
    struct Axis { bool on = false; USAGE usage = 0; LONG lo = 0, hi = 0; USHORT bits = 0; };
    HANDLE h_ = INVALID_HANDLE_VALUE;
    OVERLAPPED ov_{};
    bool pending_ = false;
    PHIDP_PREPARSED_DATA pp_ = nullptr;
    USHORT report_len_ = 0;
    int sony_ = 0;                  // pad_sony_model
    Axis axes_[4];                  // lx, ly, rx, ry of a pad read through its descriptor
    Axis hat_;                      // its d-pad: lo..hi in 4 or 8 steps clockwise from up
    unsigned char buf_[1024] = {};  // a DualShock 4 on Bluetooth declares 547 byte input reports

    // X, Y for the left stick; Z, Rz for the right one when the pad has both, else Rx, Ry
    void find_axes(const HIDP_CAPS& caps) {
        USHORT n = caps.NumberInputValueCaps;
        if (!n) return;
        std::vector<HIDP_VALUE_CAPS> vc(n);
        if (HidP_GetValueCaps(HidP_Input, vc.data(), &n, pp_) != HIDP_STATUS_SUCCESS) return;
        Axis found[6];   // X, Y, Z, Rx, Ry, Rz
        for (USHORT i = 0; i < n; ++i) {
            const HIDP_VALUE_CAPS& c = vc[i];
            if (c.UsagePage == 0x01 && !c.IsRange && c.NotRange.Usage == 0x39 && !hat_.on &&
                (c.LogicalMax - c.LogicalMin == 7 || c.LogicalMax - c.LogicalMin == 3)) {
                hat_.on = true;
                hat_.lo = c.LogicalMin;
                hat_.hi = c.LogicalMax;
            }
            if (c.UsagePage != 0x01 || c.IsRange || c.NotRange.Usage < 0x30 || c.NotRange.Usage > 0x35) continue;
            Axis& a = found[c.NotRange.Usage - 0x30];
            a.on = true;
            a.usage = c.NotRange.Usage;
            a.bits = c.BitSize;
            a.lo = c.LogicalMin;
            a.hi = c.LogicalMax;
            if (a.hi <= a.lo && a.bits > 0 && a.bits < 32) { a.lo = 0; a.hi = (LONG)((1u << a.bits) - 1); }
        }
        bool z_rz = found[2].on && found[5].on;
        axes_[0] = found[0];
        axes_[1] = found[1];
        axes_[2] = z_rz ? found[2] : found[3];
        axes_[3] = z_rz ? found[5] : found[4];
    }

    // one report of n bytes into last
    void parse(ULONG n) {
        if (!n) return;
        PadReading r = last;
        if (sony_ && pad_parse_sony(sony_, buf_, (int)n, report_len_, r)) { last = r; return; }
        bool any = false;
        float* out[4] = {&r.lx, &r.ly, &r.rx, &r.ry};
        for (int k = 0; k < 4; ++k) {
            const Axis& a = axes_[k];
            ULONG v = 0;
            if (!a.on || HidP_GetUsageValue(HidP_Input, 0x01, 0, a.usage, &v, pp_, (PCHAR)buf_, n) != HIDP_STATUS_SUCCESS)
                continue;
            LONG s = (LONG)v;   // a signed field comes back without its sign
            if (a.lo < 0 && a.bits > 0 && a.bits < 32 && (v & (1u << (a.bits - 1)))) s = (LONG)(v | (~0u << a.bits));
            float f = pad_axis(s, a.lo, a.hi);
            *out[k] = k & 1 ? -f : f;   // HID y grows downward
            any = true;
        }
        USAGE used[64];
        ULONG nu = 64;
        if (HidP_GetUsages(HidP_Input, 0x09, 0, used, &nu, pp_, (PCHAR)buf_, n) == HIDP_STATUS_SUCCESS) {
            uint64_t mask = 0;
            for (ULONG i = 0; i < nu; ++i) if (used[i] >= 1 && used[i] <= 32) mask |= pad_bit(PB_GENERIC + used[i] - 1);
            ULONG v = 0;
            if (hat_.on && HidP_GetUsageValue(HidP_Input, 0x01, 0, 0x39, &v, pp_, (PCHAR)buf_, n) == HIDP_STATUS_SUCCESS &&
                (LONG)v >= hat_.lo && (LONG)v <= hat_.hi)
                mask |= pad_dpad(((LONG)v - hat_.lo) * (hat_.hi - hat_.lo == 3 ? 2 : 1));
            r.buttons = mask;
            any = true;
        }
        if (any) { r.connected = true; last = r; }
    }
};

// ---- the reader ------------------------------------------------------------------------------
class PadReader : public PadSource {
public:
    ~PadReader() override { close(); }

    bool scan() override {
        refresh_hid();
        PadList next;
        Where where[kPadMax];
        int n = 0;
        for (DWORD slot = 0; slot < 4 && n < kPadMax; ++slot) {
            PadReading r;
            if (!xinput_.read(slot, r)) continue;
            std::snprintf(next.id[n], kPadIdLen, "xinput:%u", (unsigned)slot);
            xinput_name(slot, next.name[n]);
            next.read[n] = r;
            where[n] = {true, slot, -1};
            ++n;
        }
        bool any_xinput = n > 0;
        for (size_t k = 0; k < hid_.size() && n < kPadMax; ++k) {
            HidPad& p = *hid_[k];
            if (any_xinput && p.vid == 0x045E) continue;   // an Xbox pad's HID twin
            p.drain();
            if (p.dead) continue;
            char base[kPadIdLen];
            std::snprintf(base, sizeof(base), "hid:%04x:%04x", p.vid, p.pid);
            int same = 1;
            for (int j = 0; j < n; ++j) if (std::strncmp(next.id[j], base, std::strlen(base)) == 0) ++same;
            if (same == 1) std::snprintf(next.id[n], kPadIdLen, "%s", base);
            else std::snprintf(next.id[n], kPadIdLen, "%s#%d", base, same > 9 ? 9 : same);
            std::memcpy(next.name[n], p.name, kPadNameLen);
            next.read[n] = p.last;
            where[n] = {false, 0, (int)k};
            ++n;
        }
        next.count = n;
        bool changed = !list_.same_pads(next);
        list_ = next;
        for (int k = 0; k < kPadMax; ++k) where_[k] = where[k];
        return changed;
    }

    void poll(int k) override {
        if (k < 0 || k >= list_.count) return;
        const Where& w = where_[k];
        PadReading r;
        if (w.xinput) {
            if (!xinput_.read(w.slot, r)) r = PadReading{};
        } else if (w.hid >= 0 && w.hid < (int)hid_.size()) {
            HidPad& p = *hid_[w.hid];
            p.drain();
            if (!p.dead) r = p.last;
        }
        list_.read[k] = r;
    }

    void close() override {
        hid_.clear();   // each HidPad closes itself
        list_ = PadList{};
    }

    const PadList& list() const override { return list_; }

private:
    struct Where { bool xinput = false; DWORD slot = 0; int hid = -1; };
    struct Known { WORD vid, pid; char name[kPadNameLen]; };
    XInputPads xinput_;
    std::vector<std::unique_ptr<HidPad>> hid_;   // in path order
    std::vector<std::wstring> not_pads_;          // HID devices seen that are no gamepad
    std::vector<Known> known_;                    // XInput pad names already looked up
    PadList list_;
    Where where_[kPadMax];

    // opens the gamepads that appeared, drops the ones that went away, keeps the rest
    void refresh_hid() {
        std::vector<std::unique_ptr<HidPad>> next;
        for (const std::wstring& path : padio::hid_paths()) {
            if (std::find(not_pads_.begin(), not_pads_.end(), path) != not_pads_.end()) continue;
            // (entries already moved to next are empty)
            auto it = std::find_if(hid_.begin(), hid_.end(), [&](const std::unique_ptr<HidPad>& p) { return p && p->path == path; });
            if (it != hid_.end() && !(*it)->dead) { next.push_back(std::move(*it)); continue; }
            if (next.size() >= (size_t)kPadMax) continue;
            auto p = std::make_unique<HidPad>();
            bool not_pad = false;
            if (p->open(path, &not_pad)) next.push_back(std::move(p));
            else if (not_pad && not_pads_.size() < 512) not_pads_.push_back(path);
        }
        hid_ = std::move(next);   // the ones left behind close themselves
    }

    void xinput_name(DWORD slot, char* out) {
        WORD vid = 0, pid = 0;
        if (!xinput_.ids(slot, vid, pid)) { std::snprintf(out, kPadNameLen, "xinput:%u", (unsigned)slot); return; }
        for (const Known& k : known_)
            if (k.vid == vid && k.pid == pid) { std::memcpy(out, k.name, kPadNameLen); return; }
        bool got = false;
        for (auto& p : hid_)
            if (p->vid == vid && p->pid == pid && p->name[0]) { std::memcpy(out, p->name, kPadNameLen); got = true; break; }
        if (!got) got = padio::hid_name(vid, pid, out, kPadNameLen) || padio::oem_name(vid, pid, out, kPadNameLen);
        if (!got) std::snprintf(out, kPadNameLen, "%04x:%04x", vid, pid);
        if (known_.size() < 16) {
            Known k{vid, pid, {}};
            std::memcpy(k.name, out, kPadNameLen);
            known_.push_back(k);
        }
    }
};
