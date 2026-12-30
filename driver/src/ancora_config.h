// ancora_config.h
// ancora.ini in one place: defaults, reading, the text of a new file, changing
// single keys, and settings profiles. Plain C++ on the file's text, no Windows
// API, so the logic dll, the panel and test\ancora_test.cpp all use the same code.
// File I/O (with a lock and an atomic swap) is in ancora_ini_io.h.
// Format: an [ancora] section with the settings in use, then any number of
// [profile <name>] sections the panel saved and [rule <name>] sections
// (ancora_rules.h); key=value lines, ';' comments. Keys
// are matched without regard to case, the first match wins, values are trimmed.
// The driver reads [ancora] and the rules only.

#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "ancora_average.h"
#include "ancora_center.h"
#include "ancora_deadzone.h"
#include "ancora_edge.h"
#include "ancora_pad.h"
#include "ancora_tilt.h"

namespace ancfg {

const float kMaxDeadzone = 0.95f;
const char* const kHandKey[2] = {"left", "right"};

struct HandConfig {
    bool  enable = true;        // correct this stick at all
    bool  touch_gate = true;    // thumb off the cap -> 0,0
    float deadzone = 0.0f;      // radial, 0 = off
    int   average_ms = 0;       // moving average window, 0 = off
    CenterOffset center;        // rest point to move back to 0,0, off when the key is empty
    EdgeReach edge;             // measured reach, off when the key is empty
    bool  edge_on = true;       // use the measured edge; off keeps the values for later
    bool  edge_bad = false;     // <hand>_edge had text that is not a valid reach list
    EdgeReach edge_base;        // furthest reach ever confirmed per direction, the floor
                                // for lowering by wear (ancora_edge.h); off when missing
    float edge_full = kEdgeFullDefault;   // share of the reach that gives full output
    bool  edge_typical = false; // learn the typical push, not the furthest one
    DeadzoneShape deadzone_shape;   // share of the deadzone per direction, off = round
    float curve = 0.0f;         // response curve, 0 = off
    int   pad = PAD_OFF;        // the gamepad stick that moves this one while pushed (ancora_pad.h)
    std::string pad_device;     // the id of the one pad that may, "" = none picked
    PadButtons pad_buttons;     // that pad's buttons that press this controller's
    bool  touch_trust = false;  // the gate never opens without touch (ancora_output.h)
    BlockedStrip blocked;       // a line a worn stick drifts along, reads 0,0; off when the key is empty
};

struct Config {
    bool enable = true;         // master switch; a file without the key reads as off
    HandConfig hand[2];         // 0 left, 1 right
    bool center_check = false;  // center point check (ancora_rest.h): watch where each stick
                                // settles and offer that as its new center; advanced, off
    bool extras = false;        // the panel's extra pages (mouse stick, gamepad) are shown; 8
                                // clicks on the rail's logo switch it, not part of profiles.
                                // Off, the driver reads no gamepad, mirrors no stick and tilts none
    float pad_deadzone = kPadDeadzoneDefault;   // gamepad sticks, radial, 0..kPadDeadzoneMax
    bool one_controller = false;                // a hand whose controller is away mirrors the other one
                                                 // while a gamepad plays it (ancora_twin.h)
    bool mirror_right_on_left_click = false;    // one-handed play: holding the left stick's
                                                 // click makes the right stick copy the left
                                                 // one (what games get from it), fully, while held
    TiltSettings tilt[2];                       // the controller's tilt replaces its stick (ancora_tilt.h); 0 left, 1 right
    std::string language = "auto";   // panel only, the driver ignores it
    bool update_check = true;        // panel only: look for a new release once a day
    std::string update_skip;         // panel only: a version the user chose to skip
    std::string profile;             // panel only: the profile last saved or loaded, UTF-8
};

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
inline std::string lower_str(std::string s) { for (char& c : s) c = lower(c); return s; }

inline bool same_nocase(const std::string& a, const char* b) {
    size_t n = std::strlen(b);
    if (a.size() != n) return false;
    for (size_t i = 0; i < n; ++i) if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

// one line of the file, split; kind: 0 other, 1 section header, 2 key=value
struct Line {
    int kind = 0;
    std::string name;           // section name or key
    std::string value;
};

inline Line parse_line(const std::string& raw) {
    Line l;
    std::string t = trim(raw);
    if (t.empty() || t[0] == ';' || t[0] == '#') return l;
    if (t[0] == '[') {
        size_t e = t.find(']');
        if (e != std::string::npos) { l.kind = 1; l.name = trim(t.substr(1, e - 1)); }
        return l;
    }
    size_t eq = t.find('=');
    if (eq == std::string::npos) return l;
    l.kind = 2;
    l.name = trim(t.substr(0, eq));
    l.value = trim(t.substr(eq + 1));
    return l;
}

// calls f(line_start, line_end, Line, section) for every line; section is the name
// of the section the line is in ("" before the first header, a header line is in
// its own section); line_end excludes the newline
template <class F>
void each_line_in(const std::string& text, F f) {
    std::string sec;
    size_t a = 0;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) a = 3;
    while (a <= text.size()) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        Line l = parse_line(text.substr(a, b - a));
        if (l.kind == 1) sec = l.name;
        if (!f(a, b, l, (const std::string&)sec)) return;
        if (b == text.size()) break;
        a = b + 1;
    }
}

// calls f(line_start, line_end, Line, in_ancora) for every line; line_end excludes the newline
template <class F>
void each_line(const std::string& text, F f) {
    each_line_in(text, [&](size_t a, size_t b, const Line& l, const std::string& sec) {
        return f(a, b, l, same_nocase(sec, "ancora"));
    });
}

// value of key in [ancora]; found = false when the key is missing
inline std::string get(const std::string& text, const char* key, bool* found = nullptr) {
    std::string v;
    bool got = false;
    each_line(text, [&](size_t, size_t, const Line& l, bool in) {
        if (in && l.kind == 2 && same_nocase(l.name, key)) { v = l.value; got = true; return false; }
        return true;
    });
    if (found) *found = got;
    return v;
}

// integer like GetPrivateProfileInt: leading number, else def when missing, 0 when garbage
inline int get_int(const std::string& text, const char* key, int def) {
    bool found;
    std::string v = get(text, key, &found);
    if (!found || v.empty()) return def;
    return (int)std::strtol(v.c_str(), nullptr, 10);
}

inline Config parse(const std::string& text) {
    Config c;
    c.enable = get_int(text, "enable", 0) != 0;
    for (int i = 0; i < 2; ++i) {
        HandConfig& h = c.hand[i];
        std::string k = kHandKey[i];
        h.enable = get_int(text, k.c_str(), 1) != 0;
        h.touch_gate = get_int(text, (k + "_touch_gate").c_str(), 1) != 0;
        h.touch_trust = get_int(text, (k + "_touch_trust").c_str(), 0) != 0;
        float dz = (float)std::atof(get(text, (k + "_deadzone").c_str()).c_str());
        h.deadzone = !(dz >= 0.0f) ? 0.0f : dz > kMaxDeadzone ? kMaxDeadzone : dz;
        int ms = get_int(text, (k + "_average_ms").c_str(), 0);
        h.average_ms = ms < 0 ? 0 : ms > kMaxAverageMs ? kMaxAverageMs : ms;
        h.deadzone_shape = dz_shape_parse(get(text, (k + "_deadzone_shape").c_str()).c_str());
        h.center = center_parse(get(text, (k + "_center").c_str()).c_str());
        h.blocked = blocked_parse(get(text, (k + "_blocked").c_str()).c_str());
        float cv = (float)std::atof(get(text, (k + "_curve").c_str()).c_str());
        h.curve = !(cv >= 0.0f) ? 0.0f : cv > kMaxCurve ? kMaxCurve : cv;
        std::string edge = get(text, (k + "_edge").c_str());
        h.edge = edge_parse(edge.c_str());
        h.edge_bad = !edge.empty() && !h.edge.on;
        h.edge_on = get_int(text, (k + "_edge_on").c_str(), 1) != 0;
        h.edge_base = edge_parse(get(text, (k + "_edge_base").c_str()).c_str());
        std::string full = get(text, (k + "_edge_full").c_str());
        char* full_end = nullptr;
        float ef = (float)std::strtod(full.c_str(), &full_end);
        if (full.empty() || full_end == full.c_str()) ef = kEdgeFullDefault;   // missing or not a number
        h.edge_full = !(ef >= kEdgeFullMin) ? kEdgeFullMin : ef > 1.0f ? 1.0f : ef;
        h.edge_typical = same_nocase(get(text, (k + "_edge_learn").c_str()), "typical");
        h.pad = pad_stick_parse(get(text, (k + "_pad").c_str()));
        h.pad_device = pad_device_parse(get(text, (k + "_pad_device").c_str()));
        h.pad_buttons = pad_buttons_parse(i, get(text, (k + "_pad_buttons").c_str()));
    }
    bool found;
    std::string lang = get(text, "language", &found);
    c.language = found && !lang.empty() ? lang : "auto";
    c.center_check = get_int(text, "center_check", 0) != 0;
    c.extras = get_int(text, "extras", 0) != 0;
    std::string pdz = get(text, "pad_deadzone");
    char* pdz_end = nullptr;
    float pd = (float)std::strtod(pdz.c_str(), &pdz_end);
    if (pdz.empty() || pdz_end == pdz.c_str()) pd = kPadDeadzoneDefault;   // missing or not a number
    c.pad_deadzone = !(pd >= 0.0f) ? 0.0f : pd > kPadDeadzoneMax ? kPadDeadzoneMax : pd;
    c.one_controller = get_int(text, "one_controller", 0) != 0;
    c.mirror_right_on_left_click = get_int(text, "mirror_right_on_left_click", 0) != 0;
    for (int i = 0; i < 2; ++i) {
        std::string k = std::string(kHandKey[i]) + "_tilt";
        c.tilt[i].on = get_int(text, k.c_str(), 0) != 0;
        c.tilt[i].dead = get_int(text, (k + "_dead").c_str(), kTiltDeadDefault);
        c.tilt[i].full = get_int(text, (k + "_full").c_str(), kTiltFullDefault);
        c.tilt[i].only_stuck = get_int(text, (k + "_auto").c_str(), 1) != 0;
        c.tilt[i].limit_learn = get_int(text, (k + "_limit_learn").c_str(), 1) != 0;
        std::string lim = get(text, (k + "_limit").c_str());
        char* lim_end = nullptr;
        c.tilt[i].limit = (float)std::strtod(lim.c_str(), &lim_end);
        if (lim.empty() || lim_end == lim.c_str()) c.tilt[i].limit = kStuckLimitDefault;   // missing or not a number
        tilt_clamp(c.tilt[i]);
    }
    c.update_check = get_int(text, "update_check", 1) != 0;
    c.update_skip = get(text, "update_skip");
    c.profile = get(text, "profile");
    return c;
}

// edge in use by the driver: the measured one, unless switched off
inline EdgeReach effective_edge(const HandConfig& h) {
    EdgeReach e = h.edge;
    if (!h.edge_on) e.on = false;
    return e;
}

inline std::string num2(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return buf;
}

// a whole new file with comments; the shipped driver\ancora\ancora.ini is this
// text for Config{} (test\ancora_test.cpp checks that)
inline std::string format(const Config& c) {
    std::string s =
        "; ancora driver config. The driver re-reads it within 250 ms while SteamVR runs.\r\n"
        "[ancora]\r\n"
        "; master switch, 0 = pass all input through unchanged\r\n"
        "enable=" + std::to_string(c.enable ? 1 : 0) + "\r\n"
        "; per hand: correct the stick (1 = on), thumb gate (thumb off the cap -> 0,0),\r\n"
        "; always trust the thumb sensor (1 = on): else a stick held at its rim passes the gate,\r\n"
        "; in case the sensor misses the thumb; for a worn stick that drifts to its rim by itself,\r\n"
        "; moving average for a shaky stick (0..300 ms, 0 = off, adds lag),\r\n"
        "; deadzone while touched (0..0.95, 0 = off) and its shape: " + std::to_string(kDzSectors) + " shares of it\r\n"
        "; per direction, from right counterclockwise (the Tune page writes them; empty = round),\r\n"
        "; rest point x,y the stick is moved back from, so it reads 0,0 there and full\r\n"
        "; at the rim (the Tune page writes it; empty = off),\r\n"
        "; blocked: the line a worn stick drifts along, from its rest point to the rim, reads 0,0,\r\n"
        "; real pushes there too: auto = found from its let-gos, x,y = through this point (empty = off),\r\n"
        "; response curve, softer small pushes for finer control (0..1, 0 = off),\r\n"
        "; edge stretch: " + std::to_string(kEdgeSectors) + " measured reach values, from right counterclockwise\r\n"
        "; (the Tune page writes them; empty = off), whether to use them (1 = on), and the\r\n"
        "; furthest reach seen per direction (the driver keeps it; wear never lowers the\r\n"
        "; stretch more than 0.10 below it), the share of the reach that gives full\r\n"
        "; output (0.50..1.00), and what learning during play follows: best = the\r\n"
        "; furthest push, typical = most pushes (for a stick whose reach varies),\r\n"
        "; the gamepad stick that moves this one while it is pushed (extra pages): off,\r\n"
        "; left or right, of the one pad with this id (the Gamepad page picks it; empty = none),\r\n"
        "; and that pad's buttons that press this controller's: x, y, menu (left), a, b (right),\r\n"
        "; trigger, grip, stick, each with a pad button: south east west north l1 r1 l2 r2 l3 r3\r\n"
        "; select start home touchpad mute up down left right, or b1..b32 on another kind of\r\n"
        "; pad (the Gamepad page picks them; such as trigger:r2,grip:r1)\r\n";
    for (int i = 0; i < 2; ++i) {
        const HandConfig& h = c.hand[i];
        std::string k = kHandKey[i];
        s += k + "=" + std::to_string(h.enable ? 1 : 0) + "\r\n";
        s += k + "_touch_gate=" + std::to_string(h.touch_gate ? 1 : 0) + "\r\n";
        s += k + "_touch_trust=" + std::to_string(h.touch_trust ? 1 : 0) + "\r\n";
        s += k + "_average_ms=" + std::to_string(h.average_ms) + "\r\n";
        s += k + "_deadzone=" + num2(h.deadzone) + "\r\n";
        s += k + "_deadzone_shape=" + dz_shape_format(h.deadzone_shape) + "\r\n";
        s += k + "_center=" + center_format(h.center) + "\r\n";
        s += k + "_blocked=" + blocked_format(h.blocked) + "\r\n";
        s += k + "_curve=" + num2(h.curve) + "\r\n";
        s += k + "_edge=" + edge_format(h.edge) + "\r\n";
        s += k + "_edge_on=" + std::to_string(h.edge_on ? 1 : 0) + "\r\n";
        s += k + "_edge_base=" + edge_format(h.edge_base) + "\r\n";
        s += k + "_edge_full=" + num2(h.edge_full) + "\r\n";
        s += k + "_edge_learn=" + std::string(h.edge_typical ? "typical" : "best") + "\r\n";
        s += k + "_pad=" + std::string(pad_stick_name(h.pad)) + "\r\n";
        s += k + "_pad_device=" + h.pad_device + "\r\n";
        s += k + "_pad_buttons=" + pad_buttons_format(i, h.pad_buttons) + "\r\n";
    }
    s += "; center point check (advanced, 1 = on): watch where each stick comes to rest when\r\n";
    s += "; the thumb lets go, and offer that spot as its new center once it moved away\r\n";
    s += "center_check=" + std::to_string(c.center_check ? 1 : 0) + "\r\n";
    s += "; the panel's extra pages, the mouse stick and the gamepad (1 = shown; 0 also\r\n";
    s += "; stops every gamepad stick), and the gamepad sticks' deadzone (0..0.50)\r\n";
    s += "extras=" + std::to_string(c.extras ? 1 : 0) + "\r\n";
    s += "pad_deadzone=" + num2(c.pad_deadzone) + "\r\n";
    s += "; play with one controller (1 = on): while one is off, its hand mirrors the other one,\r\n";
    s += "; left and right swapped at the body, so the gamepad can play it. Only for a hand\r\n";
    s += "; with a gamepad picked; at least one controller has to be on\r\n";
    s += "one_controller=" + std::to_string(c.one_controller ? 1 : 0) + "\r\n";
    s += "; one-handed play (1 = on): holding the left stick's click makes the right stick\r\n";
    s += "; copy the left one (what games get from it) fully, while held; the right stick's\r\n";
    s += "; own reading is ignored meanwhile. Games get neither the left click nor, while it\r\n";
    s += "; is held, the left stick (it reads 0,0). Works only while the extra pages are shown (extras=1)\r\n";
    s += "mirror_right_on_left_click=" + std::to_string(c.mirror_right_on_left_click ? 1 : 0) + "\r\n";
    s += "; tilt stick, per hand, a test for a stuck stick (1 = on): its own reading is ignored;\r\n";
    s += "; rest the thumb on it and tilt the controller instead, thumb off = 0,0. auto: only\r\n";
    s += "; while the stick does not come back to its center with the thumb off (1), or always (0). Degrees\r\n";
    s += "; of tilt that still read 0 (0..45) and that read a full push (up to 90). limit_learn:\r\n";
    s += "; the stick counts as stuck when it rests further out than learned from its let-gos (1),\r\n";
    s += "; or further out than limit, 0.30..0.95 from 0,0 (0). Works only while the extra\r\n";
    s += "; pages are shown (extras=1)\r\n";
    for (int i = 0; i < 2; ++i) {
        std::string k = std::string(kHandKey[i]) + "_tilt";
        s += k + "=" + std::to_string(c.tilt[i].on ? 1 : 0) + "\r\n";
        s += k + "_auto=" + std::to_string(c.tilt[i].only_stuck ? 1 : 0) + "\r\n";
        s += k + "_dead=" + std::to_string(c.tilt[i].dead) + "\r\n";
        s += k + "_full=" + std::to_string(c.tilt[i].full) + "\r\n";
        s += k + "_limit_learn=" + std::to_string(c.tilt[i].limit_learn ? 1 : 0) + "\r\n";
        s += k + "_limit=" + num2(c.tilt[i].limit) + "\r\n";
    }
    s += "; panel language: auto follows Windows, or a code such as de, ar, ja, zh-Hant\r\n";
    s += "language=" + c.language + "\r\n";
    s += "; panel update check: once a day it asks GitHub for a newer release (1 = on),\r\n";
    s += "; and a version it no longer offers (the update window's Skip this version)\r\n";
    s += "update_check=" + std::to_string(c.update_check ? 1 : 0) + "\r\n";
    s += "update_skip=" + c.update_skip + "\r\n";
    s += "; settings profile last saved or loaded on the panel. Profiles follow this section\r\n";
    s += "; as [profile <name>] sections, each with the per hand keys above except the\r\n";
    s += "; measured ones (center, deadzone shape, edge, edge base), touch_trust and blocked, which stay\r\n";
    s += "; with the stick, and the gamepad and its stick (pad, pad_device)\r\n";
    s += "; Rules, up to 32, also follow this section: buttons that press others or move a stick,\r\n";
    s += "; in every game. Works only while the extra pages are shown (extras=1). For example,\r\n";
    s += "; B on the right keeps the left grip held until it is pressed again, and games do not get B:\r\n";
    s += ";   [rule Grip lock]\r\n";
    s += ";   on=1\r\n";
    s += ";   when=right.b\r\n";
    s += ";   mode=toggle\r\n";
    s += ";   do=left.grip=1\r\n";
    s += ";   hide=1\r\n";
    s += "; when: what has to be held, joined with +. mode: hold, toggle, tap (let go within after_ms),\r\n";
    s += "; long (held for after_ms, 400 if left out) or always (without when). do: = replaces what games get, += adds\r\n";
    s += "; to it, with a number (0..1, a stick -1..1) or another button or stick, - turns it around.\r\n";
    s += "; hide=1: games do not get the buttons in when. The panel's Rules page writes all of this.\r\n";
    s += "; Names: left. or right. and x, y, menu (left), a, b (right), trigger, grip, stick (its\r\n";
    s += "; click), stick.x, stick.y; to read only, pad. and a gamepad button as above, or lx, ly,\r\n";
    s += "; rx, ry, of the gamepad picked. A rule with a mistake is left out, SteamVR's log says why\r\n";
    s += "profile=" + c.profile + "\r\n";
    return s;
}

// text with key set to value inside [ancora]: the existing line is replaced in
// place, else the key is added at the end of the section (or a new section is
// added). Every other line, comment and unknown key stays as it was.
inline std::string set(const std::string& text, const char* key, const std::string& value) {
    std::string nl = text.find("\r\n") != std::string::npos || text.empty() ? "\r\n" : "\n";
    std::string line = std::string(key) + "=" + value;
    size_t hit_a = std::string::npos, hit_b = 0, section_end = std::string::npos;
    each_line(text, [&](size_t a, size_t b, const Line& l, bool in) {
        if (in && l.kind == 2 && same_nocase(l.name, key)) { hit_a = a; hit_b = b; return false; }
        if (in && (l.kind == 2 || l.kind == 1)) section_end = b;   // after the last line of the section so far
        return true;
    });
    if (hit_a != std::string::npos) {
        size_t b = hit_b;
        if (b > hit_a && text[b - 1] == '\r') --b;   // keep the line's own ending
        return text.substr(0, hit_a) + line + text.substr(b);
    }
    if (section_end != std::string::npos) {
        size_t b = section_end;
        if (b > 0 && text[b - 1] == '\r') --b;
        size_t end = text.find('\n', b);
        if (end == std::string::npos) return text + nl + line + nl;
        return text.substr(0, end + 1) + line + nl + text.substr(end + 1);
    }
    std::string out = text;
    if (!out.empty() && out.back() != '\n') out += nl;
    return out + "[ancora]" + nl + line + nl;
}

// text with every key of the default file that text lacks added with its default
// value, so an ini from an older version shows the newer settings. A key is only
// added when that leaves the settings as read unchanged (a file without enable=
// reads as off, so enable=1 is never added). Lines already there stay as they are.
inline std::string add_missing(const std::string& text) {
    const std::string defaults = format(Config{});
    const std::string before = format(parse(text));
    std::string out = text;
    each_line(defaults, [&](size_t, size_t, const Line& l, bool in) {
        if (!in || l.kind != 2) return true;
        bool found;
        get(out, l.name.c_str(), &found);
        if (found) return true;
        std::string next = set(out, l.name.c_str(), l.value);
        if (format(parse(next)) == before) out = next;
        return true;
    });
    return out;
}

// ---- settings profiles ---------------------------------------------------------------
// A profile is a named copy of the per hand settings a player picks: on or off, thumb
// gate, smoothing, deadzone, curve, the edge stretch options and the gamepad buttons.
// What is measured on a stick (center, deadzone shape, edge, edge base) is not part of it:
// that belongs to the stick and stays as it is when a profile is loaded, and so do
// whether its thumb sensor is always believed (touch_trust), its blocked strip, the gamepad
// picked and its stick. Profiles are kept as [profile <name>] sections after [ancora]; [ancora] holds the settings in use and
// profile=, the profile last saved or loaded. Names compare without regard to case.

const int kProfileNameMax = 32;           // characters

// 1 to kProfileNameMax characters (UTF-8), no control characters, none of [ ] = ; #,
// and no space at either end
inline bool profile_name_ok(const std::string& n) {
    if (n.empty() || n != trim(n)) return false;
    int chars = 0;
    for (unsigned char c : n) {
        if (c < 0x20 || c == 0x7F || c == '[' || c == ']' || c == '=' || c == ';' || c == '#') return false;
        if ((c & 0xC0) != 0x80) ++chars;   // not a UTF-8 continuation byte
    }
    return chars <= kProfileNameMax;
}

inline bool same_name(const std::string& a, const std::string& b) { return same_nocase(a, b.c_str()); }

// the profile a section header names, "" when the section is not a profile
inline std::string profile_of_section(const std::string& sec) {
    if (sec.size() <= 8) return "";
    std::string head = sec.substr(0, 8);
    if (!same_nocase(head, "profile ")) return "";
    return trim(sec.substr(8));
}

// every profile in the file, in file order; of two sections with the same name the first counts
inline std::vector<std::string> profile_names(const std::string& text) {
    std::vector<std::string> out;
    each_line_in(text, [&](size_t, size_t, const Line& l, const std::string&) {
        if (l.kind != 1) return true;
        std::string p = profile_of_section(l.name);
        if (p.empty()) return true;
        for (auto& o : out) if (same_name(o, p)) return true;
        out.push_back(p);
        return true;
    });
    return out;
}

// [a, b) of the section of profile name, from its header line to the next header
// (or the end); false when there is none
inline bool profile_span(const std::string& text, const std::string& name, size_t& a, size_t& b) {
    bool in = false, found = false;
    a = b = std::string::npos;
    each_line_in(text, [&](size_t la, size_t, const Line& l, const std::string&) {
        if (l.kind != 1) return true;
        if (in) { b = la; return false; }   // the next section starts here
        if (same_name(profile_of_section(l.name), name)) { in = found = true; a = la; }
        return true;
    });
    if (found && b == std::string::npos) b = text.size();
    return found;
}

// the profile keys with their values, as format() writes them, for the settings c
inline std::vector<std::pair<std::string, std::string>> profile_values(const Config& c) {
    std::vector<std::pair<std::string, std::string>> v;
    for (int i = 0; i < 2; ++i) {
        const HandConfig& h = c.hand[i];
        std::string k = kHandKey[i];
        v.push_back({k, h.enable ? "1" : "0"});
        v.push_back({k + "_touch_gate", h.touch_gate ? "1" : "0"});
        v.push_back({k + "_average_ms", std::to_string(h.average_ms)});
        v.push_back({k + "_deadzone", num2(h.deadzone)});
        v.push_back({k + "_curve", num2(h.curve)});
        v.push_back({k + "_edge_on", h.edge_on ? "1" : "0"});
        v.push_back({k + "_edge_full", num2(h.edge_full)});
        v.push_back({k + "_edge_learn", h.edge_typical ? "typical" : "best"});
        v.push_back({k + "_pad_buttons", pad_buttons_format(i, h.pad_buttons)});
    }
    return v;
}

// the values a saved profile holds, read the way the driver reads them; keys the
// section lacks (a profile from an older version) are left out
inline std::vector<std::pair<std::string, std::string>> profile_read(const std::string& text, const std::string& name) {
    std::vector<std::pair<std::string, std::string>> out;
    size_t a, b;
    if (!profile_span(text, name, a, b)) return out;
    // the section's lines read as if they were [ancora], so values clamp and default alike
    std::string body = "[ancora]\n", present = "\n";
    each_line_in(text.substr(a, b - a), [&](size_t, size_t, const Line& l, const std::string&) {
        if (l.kind == 2) { body += l.name + "=" + l.value + "\n"; present += lower_str(l.name) + "\n"; }
        return true;
    });
    for (auto& kv : profile_values(parse(body)))
        if (present.find("\n" + kv.first + "\n") != std::string::npos) out.push_back(kv);
    return out;
}

// text with the settings in use saved as profile name (replacing a profile of that
// name) and profile= set to it
inline std::string profile_save(const std::string& text, const std::string& name) {
    if (!profile_name_ok(name)) return text;
    std::string nl = text.find("\r\n") != std::string::npos || text.empty() ? "\r\n" : "\n";
    std::string out = text;
    size_t a, b;
    while (profile_span(out, name, a, b)) out.erase(a, b - a);   // also a second section of that name
    out = set(out, "profile", name);
    if (!out.empty() && out.back() != '\n') out += nl;
    out += "[profile " + name + "]" + nl;
    for (auto& kv : profile_values(parse(text))) out += kv.first + "=" + kv.second + nl;
    return out;
}

// text with profile name's values put in use and profile= set to it; unchanged when
// there is no such profile
inline std::string profile_load(const std::string& text, const std::string& name) {
    size_t a, b;
    if (!profile_span(text, name, a, b)) return text;
    std::string out = text;
    for (auto& kv : profile_read(text, name)) out = set(out, kv.first.c_str(), kv.second);
    for (auto& p : profile_names(text))   // the name as the section spells it
        if (same_name(p, name)) return set(out, "profile", p);
    return out;
}

// text without profile name; profile= is emptied when it named that profile
inline std::string profile_delete(const std::string& text, const std::string& name) {
    std::string out = text;
    size_t a, b;
    if (!profile_span(out, name, a, b)) return text;
    while (profile_span(out, name, a, b)) out.erase(a, b - a);
    if (same_name(get(out, "profile"), name)) out = set(out, "profile", "");
    return out;
}

// the settings in use are what profile name holds. Gamepad buttons in use that a profile
// from before they were part of it lacks count as a change, so they can be saved into it
inline bool profile_matches(const std::string& text, const std::string& name) {
    size_t a, b;
    if (!profile_span(text, name, a, b)) return false;
    auto saved = profile_read(text, name);
    for (auto& cur : profile_values(parse(text))) {
        bool has = false;
        for (auto& kv : saved)
            if (kv.first == cur.first) { has = true; if (kv.second != cur.second) return false; }
        if (!has && !cur.second.empty() && cur.first.find("_pad_buttons") != std::string::npos) return false;
    }
    return true;
}

// profile= when that profile exists, else ""
inline std::string profile_active(const std::string& text) {
    std::string p = get(text, "profile");
    if (p.empty()) return "";
    for (auto& n : profile_names(text)) if (same_name(n, p)) return n;
    return "";
}

} // namespace ancfg
