// ancora_pad.h
// The gamepad stick, for a controller whose stick no longer works: an Xbox, PS4, PS5
// or other pad that Windows sees, wired or Bluetooth, moves that controller's stick
// while one of the pad's sticks is pushed; back in the middle, the controller's own
// stick works as before. Each hand picks one pad by its id and which of its two
// sticks; no pad does anything before it was picked, every other pad is ignored, and
// one pad stick moves one hand (both hands may use the two sticks of one pad). The
// logic dll reads the pads inside vrserver (ancora_pad_read.h), which needs no window
// focus, and sends the result as that hand's stick, so a game in the background gets
// it too. It reads them only while the extra pages are shown, ancora is on and a hand
// has a pad set; the controller has to be on, since the pad moves its stick input.
// Pad ids: "xinput:<slot 0..3>" for an Xbox pad (and pads Steam Input or DS4Windows
// present as one), "hid:<vid>:<pid>" (4 lower case hex digits each) for a pad read as
// a HID device, "#2" .. "#9" added for a second or later pad of the same model, in the
// order Windows lists their device paths. The panel lists the pads with the same code,
// so its ids are the driver's.
// No Windows API here, so test\ancora_test.cpp runs all of it.

#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

enum PadStick { PAD_OFF = 0, PAD_LEFT = 1, PAD_RIGHT = 2 };

const float kPadDeadzoneDefault = 0.15f;
const float kPadDeadzoneMax = 0.50f;
const int kPadMax = 8;                  // pads listed and selectable
const int kPadIdLen = 24, kPadNameLen = 64;
const uint64_t kPadPickMs = 10000;      // how long a pick by press waits for the press

// <hand>_pad in ancora.ini
inline const char* pad_stick_name(int s) { return s == PAD_LEFT ? "left" : s == PAD_RIGHT ? "right" : "off"; }

inline int pad_stick_parse(const std::string& v) {
    std::string s;
    for (char c : v) s += c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
    return s == "left" ? PAD_LEFT : s == "right" ? PAD_RIGHT : PAD_OFF;
}

// <hand>_pad_device in ancora.ini: a pad id, lower case, or "" (none picked) for
// anything that is not one
inline std::string pad_device_parse(const std::string& v) {
    std::string s;
    for (char c : v) s += c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
    if (s.size() >= (size_t)kPadIdLen) return "";
    auto hex = [&](size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false;
        return true;
    };
    if (s.size() == 8 && s.compare(0, 7, "xinput:") == 0 && s[7] >= '0' && s[7] <= '3') return s;
    if (s.size() >= 13 && s.compare(0, 4, "hid:") == 0 && s[8] == ':' && hex(4, 8) && hex(9, 13)) {
        if (s.size() == 13) return s;
        if (s.size() == 15 && s[13] == '#' && s[14] >= '2' && s[14] <= '9') return s;
    }
    return "";
}

// one reading of a pad: axes -1..1 with y up, one bit per button held (the triggers
// past half count as buttons), for the pick by press
struct PadReading {
    bool connected = false;
    float lx = 0, ly = 0, rx = 0, ry = 0;
    unsigned buttons = 0;
};

// the pads one scan found, in list order
struct PadList {
    int count = 0;
    char id[kPadMax][kPadIdLen] = {};
    char name[kPadMax][kPadNameLen] = {};   // as the pad reports itself, UTF-8
    PadReading read[kPadMax];

    // the index of pad id, -1 when it is not in the list (or none is asked for)
    int find(const std::string& want) const {
        if (want.empty()) return -1;
        for (int k = 0; k < count; ++k) if (want == id[k]) return k;
        return -1;
    }

    // the same pads under the same names, whatever they read
    bool same_pads(const PadList& o) const {
        if (count != o.count) return false;
        for (int k = 0; k < count; ++k)
            if (std::strcmp(id[k], o.id[k]) || std::strcmp(name[k], o.name[k])) return false;
        return true;
    }
};

// Where the readings come from: the pads themselves (PadReader, ancora_pad_read.h),
// or a list set from outside (PadListSource below) for --screenshot --fake and the tests.
class PadSource {
public:
    virtual ~PadSource() = default;
    virtual bool scan() = 0;            // list every pad there is now; true when the list changed
    virtual void poll(int k) = 0;       // read pad k of the list again
    virtual void close() = 0;           // let go of every pad; the next scan opens them again
    virtual const PadList& list() const = 0;
};

// a list set from outside; set() may come from another thread than scan() and poll()
class PadListSource : public PadSource {
public:
    void set(const PadList& l) {
        std::lock_guard<std::mutex> lk(mu_);
        staged_ = l;
    }
    bool scan() override {
        PadList before = list_;
        take();
        ++scans_;
        return !before.same_pads(list_);
    }
    void poll(int) override { take(); }
    void close() override {
        list_ = PadList{};
        ++closes_;
    }
    const PadList& list() const override { return list_; }
    int scans() const { return scans_; }
    int closes() const { return closes_; }

private:
    std::mutex mu_;
    PadList staged_, list_;
    std::atomic<int> scans_{0}, closes_{0};   // the tests read them from their own thread

    void take() {
        std::lock_guard<std::mutex> lk(mu_);
        list_ = staged_;
    }
};

// stick (x, y) through a radial deadzone dz, rescaled so the rim still gives full:
// true when it is pushed past the deadzone, and (out_x, out_y) is then what games get
// in place of the controller's stick
inline bool pad_map(float dz, float x, float y, float& out_x, float& out_y) {
    out_x = out_y = 0.0f;
    if (!(dz >= 0.0f)) dz = 0.0f;
    if (dz > kPadDeadzoneMax) dz = kPadDeadzoneMax;
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    float m = std::hypot(x, y);
    if (!(m > dz)) return false;
    float o = std::fmin(1.0f, (m - dz) / (1.0f - dz));
    out_x = x * o / m;
    out_y = y * o / m;
    return true;
}

// what one hand gets from its pad: the picked pad's place in the list (-1: not
// there), and whether its chosen stick is pushed past the deadzone, with the value
// games get then
struct PadUse {
    int index = -1;
    bool on = false;
    float x = 0, y = 0;
};

inline PadUse pad_use(int stick, const std::string& device, float dz, const PadList& list) {
    PadUse u;
    if (stick == PAD_OFF) return u;
    u.index = list.find(device);
    if (u.index < 0 || !list.read[u.index].connected) return u;
    const PadReading& r = list.read[u.index];
    u.on = stick == PAD_LEFT ? pad_map(dz, r.lx, r.ly, u.x, u.y) : pad_map(dz, r.rx, r.ry, u.x, u.y);
    return u;
}

// ---- one pad stick moves one hand ---------------------------------------------------------
// whether the other hand, with other_device and other_stick, uses the stick `stick` of
// pad `device`. When the ini gives both hands the same one (edited by hand), the left
// hand keeps it
inline bool pad_taken(const std::string& device, int stick, const std::string& other_device, int other_stick) {
    return !device.empty() && stick != PAD_OFF && device == other_device && stick == other_stick;
}

// the stick a hand gets when it picks a pad: the one it has, unless the other hand
// uses that one of this pad; with none yet, the hand's own side (the left hand the
// pad's left stick), else the other side when the other hand has the own side
inline int pad_first_stick(int hand, int stick, const std::string& device, const std::string& other_device, int other_stick) {
    if (device.empty()) return PAD_OFF;
    if (stick != PAD_OFF && !pad_taken(device, stick, other_device, other_stick)) return stick;
    int own = hand ? PAD_RIGHT : PAD_LEFT, other = hand ? PAD_LEFT : PAD_RIGHT;
    return pad_taken(device, own, other_device, other_stick) ? other : own;
}

// ---- raw values ----------------------------------------------------------------------------
// a raw axis from lo..hi to -1..1, the middle at 0
inline float pad_axis(long v, long lo, long hi) {
    if (hi <= lo) return 0.0f;
    float a = ((float)v - (float)lo) / (float)(hi - lo) * 2.0f - 1.0f;
    return a < -1.0f ? -1.0f : a > 1.0f ? 1.0f : a;
}

// an XInput axis (-32768..32767) to -1..1
inline float pad_xinput_axis(short v) { return v < 0 ? v / 32768.0f : v / 32767.0f; }

// Sony pads, read from their raw HID input reports by layout: their full Bluetooth
// reports (0x11 DualShock 4, 0x31 DualSense, which Steam switches them to) are not in
// their HID descriptor. Byte offsets, the report id at 0:
//   DualShock 4  0x01 (USB, and Bluetooth simple)  sticks 1..4, buttons 5..7
//                0x11 (Bluetooth full)             sticks 3..6, buttons 7..9
//   DualSense    0x01 USB (64 byte reports)        sticks 1..4, buttons 8..10
//                0x01 Bluetooth simple             sticks 1..4, buttons 5..7
//                0x31 (Bluetooth full)             sticks 2..5, buttons 9..11
// Sticks are 0..255 with y growing downward. Buttons: the low nibble of the first
// byte is the d-pad (8 = released), the rest one bit per button; the third byte of a
// DualShock 4 holds a report counter above its two button bits.
const unsigned kSonyVid = 0x054C;

// 4 (DualShock 4), 5 (DualSense), or 0 for any other pad
inline int pad_sony_model(unsigned vid, unsigned pid) {
    if (vid != kSonyVid) return 0;
    if (pid == 0x05C4 || pid == 0x09CC || pid == 0x0BA0) return 4;
    if (pid == 0x0CE6 || pid == 0x0DF2) return 5;
    return 0;
}

// report r of n bytes from a pad of that model whose input reports are max_len bytes
// long (64 on USB); false when it is none of the layouts above
inline bool pad_parse_sony(int model, const unsigned char* r, int n, int max_len, PadReading& out) {
    if (!model || n < 10) return false;
    int st = -1, bt = -1;
    if (r[0] == 0x01) { st = 1; bt = model == 5 && max_len == 64 ? 8 : 5; }
    else if (r[0] == 0x11 && model == 4) { st = 3; bt = 7; }
    else if (r[0] == 0x31 && model == 5) { st = 2; bt = 9; }
    if (st < 0 || bt + 2 >= n) return false;
    auto axis = [&](int k) { return pad_axis(r[k], 0, 255); };
    out.connected = true;
    out.lx = axis(st);
    out.ly = -axis(st + 1);
    out.rx = axis(st + 2);
    out.ry = -axis(st + 3);
    unsigned dpad = r[bt] & 0x0Fu;
    out.buttons = (dpad < 8 ? 1u << dpad : 0u) | (r[bt] & 0xF0u) | (unsigned)r[bt + 1] << 8 |
                  (unsigned)(r[bt + 2] & (model == 4 ? 0x03u : 0x07u)) << 16;
    return true;
}

// ---- picking a pad by a button pressed on it ---------------------------------------------
// Two states:
//   IDLE    not picking.
//   LISTEN  until `until`: the first pad on which a button goes down is the one. A
//           button held when the pick starts does not count until it was let go; a
//           pad that shows up during the pick counts every button it holds, since the
//           press that wakes it (the PS or Xbox button) may be the one.
// The panel feeds it the list on every frame; pads are told apart by their ids, so a
// rescan that reorders the list does not mix up their buttons.
struct PadPick {
    enum State { IDLE, LISTEN };
    State state = IDLE;
    uint64_t until = 0;
    int count = 0;                      // the pads of the last list, and what they held
    char id[kPadMax][kPadIdLen] = {};
    unsigned held[kPadMax] = {};

    bool listening() const { return state == LISTEN; }
    void stop() { state = IDLE; }

    void start(const PadList& l, uint64_t now, uint64_t ms = kPadPickMs) {
        state = LISTEN;
        until = now + ms;
        remember(l, nullptr);
    }

    // the whole seconds left, rounded up, for the countdown
    int seconds_left(uint64_t now) const { return state == LISTEN && now < until ? (int)((until - now + 999) / 1000) : 0; }

    // the list as read now: the index in it of the pad picked, -1 while there is none.
    // A pick, or the time running out, ends the listening
    int step(const PadList& l, uint64_t now) {
        if (state != LISTEN) return -1;
        if (now >= until) { state = IDLE; return -1; }
        unsigned before[kPadMax] = {};
        for (int k = 0; k < l.count; ++k)
            for (int j = 0; j < count; ++j)
                if (std::strcmp(id[j], l.id[k]) == 0) before[k] = held[j];
        int hit = -1;
        for (int k = 0; k < l.count && hit < 0; ++k)
            if (l.read[k].buttons & ~before[k]) hit = k;
        remember(l, before);
        if (hit >= 0) state = IDLE;
        return hit;
    }

private:
    // what each pad holds now and still counts as held: on start everything held, later
    // only what was held before and still is, so a button let go counts when pressed again
    void remember(const PadList& l, const unsigned* before) {
        count = l.count;
        for (int k = 0; k < l.count; ++k) {
            std::memcpy(id[k], l.id[k], kPadIdLen);
            held[k] = before ? before[k] & l.read[k].buttons : l.read[k].buttons;
        }
    }
};
