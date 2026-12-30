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
// The pad's buttons can press that controller's buttons too (<hand>_pad_buttons, PadButtons
// below), beside the controller's own: a button counts as pressed while either holds it.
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
const float kPadTriggerRest = 0.12f;    // a trigger pulled less reads 0: worn ones rest a little in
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

// ---- the pad's buttons -----------------------------------------------------------------------
// The bit of each button in PadReading::buttons. Xbox, PS4 and PS5 pads: by place (south is
// A or cross), so a mapping fits each of them. Any other pad: PB_GENERIC + n for button
// n + 1 of its descriptor, and the d-pad where it has one.
enum PadButton { PB_NONE = -1, PB_SOUTH = 0, PB_EAST, PB_WEST, PB_NORTH, PB_L1, PB_R1, PB_L2, PB_R2, PB_L3, PB_R3,
                 PB_SELECT, PB_START, PB_HOME, PB_TOUCHPAD, PB_MUTE, PB_UP, PB_DOWN, PB_LEFT, PB_RIGHT, PB_NAMED,
                 PB_GENERIC = 32, PB_END = 64 };

const char* const kPadButtonKey[PB_NAMED] = {"south", "east", "west", "north", "l1", "r1", "l2", "r2", "l3", "r3",
                                             "select", "start", "home", "touchpad", "mute", "up", "down", "left", "right"};

inline uint64_t pad_bit(int b) { return b >= 0 && b < PB_END ? 1ull << b : 0; }

// as ancora.ini names it: a name above, or b1 .. b32
inline std::string pad_button_name(int b) {
    if (b >= 0 && b < PB_NAMED) return kPadButtonKey[b];
    return b >= PB_GENERIC && b < PB_END ? "b" + std::to_string(b - PB_GENERIC + 1) : "";
}

inline int pad_button_parse(const std::string& s) {
    for (int b = 0; b < PB_END; ++b) if (!s.empty() && s == pad_button_name(b)) return b;
    return PB_NONE;
}

// a d-pad or hat direction, 0 up, then clockwise in eighths; anything else is let go
inline uint64_t pad_dpad(long d) {
    if (d < 0 || d > 7) return 0;
    return (d == 7 || d <= 1 ? pad_bit(PB_UP) : 0) | (d >= 1 && d <= 3 ? pad_bit(PB_RIGHT) : 0) |
           (d >= 3 && d <= 5 ? pad_bit(PB_DOWN) : 0) | (d >= 5 ? pad_bit(PB_LEFT) : 0);
}

// one reading of a pad: axes -1..1 with y up, the triggers 0..1, one bit per button held
// (PadButton; the triggers past half count as buttons)
struct PadReading {
    bool connected = false;
    float lx = 0, ly = 0, rx = 0, ry = 0;
    float lt = 0, rt = 0;
    uint64_t buttons = 0;
};

// ---- pad buttons that press the controller's -------------------------------------------------
// The controller's buttons a pad can press: A or X, B or Y, trigger, grip, the stick's
// click, and on the left one the menu button, SteamVR's system button. The right one's
// Meta button belongs to the headset, SteamVR has no input for it. PC_HOLD is none of the
// controller's: each press stops the mirrored hand where it is or lets it move again
// (class Twins, ancora_logic.cpp).
enum PadControl { PC_LOWER, PC_UPPER, PC_TRIGGER, PC_GRIP, PC_STICK, PC_HOLD, PC_MENU, PC_COUNT };

inline int pad_controls(int hand) { return hand ? PC_MENU : PC_COUNT; }   // how many this hand has

inline const char* pad_control_key(int hand, int c) {
    static const char* const k[2][PC_COUNT] = {{"x", "y", "trigger", "grip", "stick", "hold", "menu"},
                                               {"a", "b", "trigger", "grip", "stick", "hold", ""}};
    return k[hand ? 1 : 0][c];
}

// the pad button of each control, PB_NONE = none
struct PadButtons {
    int b[PC_COUNT] = {PB_NONE, PB_NONE, PB_NONE, PB_NONE, PB_NONE, PB_NONE, PB_NONE};
    bool any() const {
        for (int v : b) if (v != PB_NONE) return true;
        return false;
    }
};

// <hand>_pad_buttons in ancora.ini: "trigger:r2,grip:r1"; what it does not know is left out
inline PadButtons pad_buttons_parse(int hand, const std::string& v) {
    PadButtons m;
    std::string s;
    for (char c : v) if (c != ' ' && c != '\t') s += c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
    for (size_t a = 0; a < s.size();) {
        size_t e = s.find(',', a);
        if (e == std::string::npos) e = s.size();
        std::string item = s.substr(a, e - a);
        size_t colon = item.find(':');
        if (colon != std::string::npos)
            for (int c = 0; c < pad_controls(hand); ++c)
                if (item.compare(0, colon, pad_control_key(hand, c)) == 0) m.b[c] = pad_button_parse(item.substr(colon + 1));
        a = e + 1;
    }
    return m;
}

inline std::string pad_buttons_format(int hand, const PadButtons& m) {
    std::string s;
    for (int c = 0; c < pad_controls(hand); ++c)
        if (m.b[c] != PB_NONE) s += (s.empty() ? "" : ",") + std::string(pad_control_key(hand, c)) + ":" + pad_button_name(m.b[c]);
    return s;
}

// What the pad presses on one controller now. A button already held when it is mapped, or
// when the pad shows up, counts only after it was let go: the press that picks a button
// in the panel, or that wakes the pad, never reaches a game.
struct PadPresses {
    int   b[PC_COUNT] = {PB_NONE, PB_NONE, PB_NONE, PB_NONE, PB_NONE, PB_NONE, PB_NONE};
    bool  armed[PC_COUNT] = {};
    bool  down[PC_COUNT] = {};
    float value[PC_COUNT] = {};   // 0..1: how far a pad trigger is pulled, else 0 or 1

    // the mapping and the pad's reading now, nullptr while it is away: one bit per
    // control whose press changed
    unsigned step(const PadButtons& m, const PadReading* r) {
        unsigned changed = 0;
        for (int c = 0; c < PC_COUNT; ++c) {
            if (b[c] != m.b[c]) { b[c] = m.b[c]; armed[c] = false; }
            bool d = false;
            float v = 0;
            if (b[c] == PB_NONE || !r || !r->connected) {
                armed[c] = false;
            } else {
                d = (r->buttons & pad_bit(b[c])) != 0;
                v = b[c] == PB_L2 ? r->lt : b[c] == PB_R2 ? r->rt : d ? 1.0f : 0.0f;
                if (!(v >= kPadTriggerRest)) v = 0;
                if (!d && v == 0) armed[c] = true;
                if (!armed[c]) { d = false; v = 0; }
            }
            if (d != down[c] || v != value[c]) changed |= 1u << c;
            down[c] = d;
            value[c] = v;
        }
        return changed;
    }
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
// The triggers L2, R2 (0..255) follow the sticks, but after the buttons in a DualShock 4
// report and the DualSense's simple one. Sticks are 0..255 with y growing downward.
// Buttons: the low nibble of the first byte is the d-pad (8 = released), the rest one bit
// per button; the third byte of a DualShock 4 holds a report counter above its two button bits.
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
    int st = -1, bt = -1, tr = -1;
    if (r[0] == 0x01) { st = 1; bool usb5 = model == 5 && max_len == 64; bt = usb5 ? 8 : 5; tr = usb5 ? 5 : 8; }
    else if (r[0] == 0x11 && model == 4) { st = 3; bt = 7; tr = 10; }
    else if (r[0] == 0x31 && model == 5) { st = 2; bt = 9; tr = 6; }
    if (st < 0 || bt + 2 >= n || tr + 1 >= n) return false;
    auto axis = [&](int k) { return pad_axis(r[k], 0, 255); };
    out.connected = true;
    out.lx = axis(st);
    out.ly = -axis(st + 1);
    out.rx = axis(st + 2);
    out.ry = -axis(st + 3);
    out.lt = r[tr] / 255.0f;
    out.rt = r[tr + 1] / 255.0f;
    static const int first[4] = {PB_WEST, PB_SOUTH, PB_EAST, PB_NORTH};   // bits 4..7
    static const int second[8] = {PB_L1, PB_R1, PB_NONE, PB_NONE, PB_SELECT, PB_START, PB_L3, PB_R3};
    static const int third[3] = {PB_HOME, PB_TOUCHPAD, PB_MUTE};          // mute: DualSense only
    uint64_t b = pad_dpad(r[bt] & 0x0F);
    for (int k = 0; k < 4; ++k) if (r[bt] & (0x10 << k)) b |= pad_bit(first[k]);
    for (int k = 0; k < 8; ++k) if (r[bt + 1] & (1 << k)) b |= pad_bit(second[k]);
    for (int k = 0; k < (model == 4 ? 2 : 3); ++k) if (r[bt + 2] & (1 << k)) b |= pad_bit(third[k]);
    if (r[tr] > 128) b |= pad_bit(PB_L2);
    if (r[tr + 1] > 128) b |= pad_bit(PB_R2);
    out.buttons = b;
    return true;
}

// XInput's wButtons and triggers; it does not report the Xbox button
inline uint64_t pad_xinput_buttons(unsigned w, int lt, int rt) {
    static const int bit[16] = {PB_UP, PB_DOWN, PB_LEFT, PB_RIGHT, PB_START, PB_SELECT, PB_L3, PB_R3,
                                PB_L1, PB_R1, PB_NONE, PB_NONE, PB_SOUTH, PB_EAST, PB_WEST, PB_NORTH};
    uint64_t b = 0;
    for (int k = 0; k < 16; ++k) if (w & (1u << k)) b |= pad_bit(bit[k]);
    return b | (lt > 128 ? pad_bit(PB_L2) : 0) | (rt > 128 ? pad_bit(PB_R2) : 0);
}

// ---- picking the pad button for one control ------------------------------------------------
// Until `until`: the first button that goes down on the picked pad is the one; one held
// since the start does not count until it was let go.
struct PadButtonPick {
    bool on = false, seen = false;
    uint64_t until = 0, held = 0;

    void start(uint64_t now, uint64_t ms = kPadPickMs) { on = true; seen = false; until = now + ms; }
    void stop() { on = false; }
    int seconds_left(uint64_t now) const { return on && now < until ? (int)((until - now + 999) / 1000) : 0; }

    // the pad now, nullptr while it is away: the button picked, PB_NONE while there is none
    int step(const PadReading* r, uint64_t now) {
        if (!on) return PB_NONE;
        if (now >= until) { on = false; return PB_NONE; }
        if (!r || !r->connected) { seen = false; return PB_NONE; }
        uint64_t fresh = seen ? r->buttons & ~held : 0;
        held = seen ? held & r->buttons : r->buttons;
        seen = true;
        for (int b = 0; b < PB_END; ++b)
            if (fresh & pad_bit(b)) { on = false; return b; }
        return PB_NONE;
    }
};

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
    uint64_t held[kPadMax] = {};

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
        uint64_t before[kPadMax] = {};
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
    void remember(const PadList& l, const uint64_t* before) {
        count = l.count;
        for (int k = 0; k < l.count; ++k) {
            std::memcpy(id[k], l.id[k], kPadIdLen);
            held[k] = before ? before[k] & l.read[k].buttons : l.read[k].buttons;
        }
    }
};
