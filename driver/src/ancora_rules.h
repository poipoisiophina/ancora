// ancora_rules.h
// Rules a user writes in ancora.ini: while some buttons are held, others are pressed for
// games, let go, or a stick is moved, in every game and across both hands and the gamepad.
//   [rule Grip lock]
//   on=1
//   when=right.b                 what has to be held, joined with +
//   mode=toggle                  hold (default), toggle, tap, long or always
//   do=left.grip=1               what games get while the rule is on
//   hide=1                       games do not get the buttons in when
//   after_ms=400                 tap: let go before this, long: held this long; 50 to 10000
// Names: left. and right. with x, y, menu (left), a, b (right), trigger, grip, stick (its
// click), stick.x and stick.y (right and forward are positive); pad. with a gamepad button
// (kPadButtonKey, or b1 .. b32) or lx, ly, rx, ry. The pad is only read, never set.
// In do, name=value replaces what games get and name+=value adds to it: for a button the
// one pressed further counts, a stick moves by the sum. A value is a number, -1..1 for a
// stick and 0..1 for the rest, or a name; - before a name turns it around. In when,
// -left.stick.y is the stick pulled back.
// Every value a rule reads is the one games would get without any rule, so rules never
// start each other, and what games get is worked out anew each time, so nothing stays
// pressed once its rule is off. Of two rules that set the same thing the later one counts.
// hide=1 keeps a single button from games all the time, so also the press that ends a toggle;
// of several, each from when all of them are held until all are let go. What a do sets counts
// more than hide. A rule with a mistake in it is left out whole.
// The panel's Rules page writes them with rule_append, rule_put and rule_delete.
// No Windows API here, so test\ancora_test.cpp runs all of it.

#pragma once
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>
#include "ancora_config.h"
#include "ancora_pad.h"

// a hand's controls: PadControl's, then its stick
enum RuleControl { RC_X = PC_COUNT, RC_Y, RC_COUNT };
enum RuleDevice { RD_LEFT = 0, RD_RIGHT = 1, RD_PAD = 2, RD_NONE = -1 };
enum RulePadAxis { RP_LX = PB_END, RP_LY, RP_RX, RP_RY };   // after the pad's buttons
enum RuleMode { RULE_HOLD, RULE_TOGGLE, RULE_TAP, RULE_LONG, RULE_ALWAYS, RULE_MODES };

const char* const kRuleModeKey[RULE_MODES] = {"hold", "toggle", "tap", "long", "always"};
const int kRulesMax = 32;
const int kRuleWhenMax = 8;             // buttons in one when
const int kRuleAfterMs = 400;           // held this long: long is on, and it is no tap;
const int kRuleAfterMin = 50, kRuleAfterMax = 10000;   // a rule's after_ms can change it
const double kRuleTapMs = 60;           // how long a tap presses
const float kRuleDown = 0.5f;           // a trigger, grip or stick this far counts as held,
const float kRuleUp = 0.4f;             // until it is back below this

// a control of a hand or the pad, or a number (device RD_NONE: k itself)
struct RuleTerm {
    int device = RD_NONE;
    int id = 0;                         // RuleControl, or PadButton and RulePadAxis
    float k = 0;                        // -1 turns the control around, else 1
    bool stick() const { return device == RD_PAD ? id >= PB_END : device != RD_NONE && id >= RC_X; }
};

struct RuleSet {
    int hand = 0, id = 0;               // what games get: RuleControl of this hand
    bool add = false;                   // +=
    RuleTerm from;
};

struct RuleState {
    bool armed = false;                 // seen let go since it was loaded or its controller came
    bool held = false, on = false;
    bool hide = false;                  // the buttons of when are kept from games now
    unsigned down = 0;                  // one bit per button of when
    double since = 0, until = 0;        // of the last press, and of a tap's end
};

struct Rule {
    std::string name, text;             // text: the settings it was read from
    bool on = true;
    int mode = RULE_HOLD;
    bool hide = false;
    int after_ms = kRuleAfterMs;
    bool timed() const { return mode == RULE_TAP || mode == RULE_LONG; }   // after_ms counts
    std::vector<RuleTerm> when;
    std::vector<RuleSet> sets;
    std::string wrong;                  // why it is left out, "" = it is not
    RuleState state;
    bool running = false;               // of the last step
};

// what games would get without rules
struct RuleHandIn {
    bool there = false;                 // the controller is on
    float v[RC_COUNT] = {};
    unsigned unknown = 0;               // one bit per control not reported yet since ancora loaded
};
struct RuleInputs {
    RuleHandIn hand[2];
    PadReading pad;                     // sticks past their deadzone; not connected = none
};

// what the rules make of it, per hand
struct RuleHandOut {
    bool set[RC_COUNT] = {};
    float v[RC_COUNT] = {};
};
struct RuleOutputs { RuleHandOut hand[2]; };

// ---- reading ---------------------------------------------------------------------------------

// "left.stick.x", "pad.south", without a sign; false when there is no such control
inline bool rule_control_parse(const std::string& s, int& device, int& id) {
    if (s.compare(0, 4, "pad.") == 0) {
        static const char* const axis[4] = {"lx", "ly", "rx", "ry"};
        std::string n = s.substr(4);
        device = RD_PAD;
        for (int k = 0; k < 4; ++k) if (n == axis[k]) { id = RP_LX + k; return true; }
        id = pad_button_parse(n);
        return id != PB_NONE;
    }
    for (int i = 0; i < 2; ++i) {
        std::string head = std::string(ancfg::kHandKey[i]) + ".";
        if (s.compare(0, head.size(), head) != 0) continue;
        std::string n = s.substr(head.size());
        device = i;
        if (n == "stick.x" || n == "stick.y") { id = n == "stick.x" ? RC_X : RC_Y; return true; }
        for (int c = 0; c < pad_controls(i); ++c)
            if (c != PC_HOLD && n == pad_control_key(i, c)) { id = c; return true; }
    }
    return false;
}

// a plain decimal number, all of s
inline bool rule_number_parse(const std::string& s, float& v) {
    if (s.empty() || s.find_first_not_of("-.0123456789") != std::string::npos) return false;
    char* end = nullptr;
    v = (float)std::strtod(s.c_str(), &end);
    return end == s.c_str() + s.size();
}

inline bool rule_term_parse(const std::string& s, RuleTerm& t) {
    bool minus = !s.empty() && s[0] == '-';
    t.k = minus ? -1.0f : 1.0f;
    return rule_control_parse(minus ? ancfg::trim(s.substr(1)) : s, t.device, t.id);
}

inline std::vector<std::string> rule_split(const std::string& s, char c) {
    std::vector<std::string> out;
    for (size_t a = 0;;) {
        size_t e = s.find(c, a);
        out.push_back(ancfg::trim(s.substr(a, e == std::string::npos ? e : e - a)));
        if (e == std::string::npos) return out;
        a = e + 1;
    }
}

// one part of do; "" or what is wrong with it
inline std::string rule_set_parse(const std::string& s, RuleSet& r) {
    size_t eq = s.find('=');
    if (eq == std::string::npos) return "\"" + s + "\" has no =";
    r.add = eq > 0 && s[eq - 1] == '+';
    std::string to = ancfg::trim(s.substr(0, r.add ? eq - 1 : eq)), from = ancfg::trim(s.substr(eq + 1));
    if (!rule_control_parse(to, r.hand, r.id)) return "nothing is called \"" + to + "\"";
    if (r.hand == RD_PAD) return "the gamepad can only be read, not \"" + to + "\" set";
    r.from = RuleTerm{};
    if (rule_number_parse(from, r.from.k)) {
        float low = r.id >= RC_X ? -1.0f : 0.0f;
        return r.from.k >= low && r.from.k <= 1.0f ? "" : "\"" + s + "\" is out of range";
    }
    return rule_term_parse(from, r.from) ? "" : "nothing is called \"" + from + "\"";
}

// the rule from its keys, on, when, mode, do, hide and after_ms; "" or what is wrong with it
inline std::string rule_parse(const std::vector<std::pair<std::string, std::string>>& keys, Rule& r) {
    std::string when, mode = "hold", what;
    for (auto& kv : keys) {
        std::string v = ancfg::lower_str(kv.second);
        if (kv.first == "on") {
            if (v != "0" && v != "1") return "on is 0 or 1";
            r.on = v == "1";
        }
        else if (kv.first == "hide") {
            if (v != "0" && v != "1") return "hide is 0 or 1";
            r.hide = v == "1";
        }
        else if (kv.first == "after_ms") {
            const bool digits = !v.empty() && v.size() < 7 && v.find_first_not_of("0123456789") == std::string::npos;
            r.after_ms = digits ? std::atoi(v.c_str()) : 0;
            if (r.after_ms < kRuleAfterMin || r.after_ms > kRuleAfterMax)
                return "after_ms is " + std::to_string(kRuleAfterMin) + " to " + std::to_string(kRuleAfterMax);
        }
        else if (kv.first == "when") when = v;
        else if (kv.first == "mode") mode = v;
        else if (kv.first == "do") what = v;
        else return "unknown setting \"" + kv.first + "\"";
    }
    r.text = when + "|" + mode + "|" + what + (r.hide ? "|hide" : "");
    for (r.mode = 0; r.mode < RULE_MODES && mode != kRuleModeKey[r.mode]; ++r.mode) {}
    if (r.mode == RULE_MODES) return "unknown mode \"" + mode + "\"";
    if (r.timed()) r.text += "|" + std::to_string(r.after_ms);
    if (what.empty()) return "do is missing";
    if (r.mode == RULE_ALWAYS && !when.empty()) return "mode=always takes no when";
    if (r.mode == RULE_ALWAYS && r.hide) return "mode=always has no buttons to hide";
    if (r.mode != RULE_ALWAYS) {
        if (when.empty()) return "when is missing";
        for (auto& s : rule_split(when, '+')) {
            RuleTerm t;
            if (!rule_term_parse(s, t)) return "nothing is called \"" + s + "\"";
            if (t.k < 0 && !t.stick()) return "\"" + s + "\": only a stick has a - side";
            r.when.push_back(t);
        }
        if ((int)r.when.size() > kRuleWhenMax) return "more than " + std::to_string(kRuleWhenMax) + " buttons in when";
    }
    for (auto& s : rule_split(what, ',')) {
        RuleSet t;
        std::string wrong = rule_set_parse(s, t);
        if (!wrong.empty()) return wrong;
        r.sets.push_back(t);
    }
    return "";
}

// the section named l starts a rule
inline bool rule_header(const ancfg::Line& l) { return l.kind == 1 && ancfg::same_nocase((l.name + " ").substr(0, 5), "rule "); }

// every rule section in ancora.ini's text, in file order, also those left out (Rule::wrong)
inline std::vector<Rule> rules_read(const std::string& text) {
    struct Section { std::string name; std::vector<std::pair<std::string, std::string>> keys; };
    std::vector<Section> found;
    bool in = false;
    ancfg::each_line_in(text, [&](size_t, size_t, const ancfg::Line& l, const std::string&) {
        if (l.kind == 1) {
            in = rule_header(l);
            if (in) found.push_back({ancfg::trim(l.name.substr(4)), {}});
        } else if (l.kind == 2 && in) {
            found.back().keys.push_back({ancfg::lower_str(l.name), l.value});
        }
        return true;
    });
    std::vector<Rule> out;
    int good = 0;
    for (Section& s : found) {
        Rule r;
        r.name = s.name;
        std::string why = ancfg::profile_name_ok(s.name) ? rule_parse(s.keys, r) : "its name does not work";
        for (Rule& o : out)
            if (why.empty() && o.wrong.empty() && ancfg::same_name(o.name, r.name)) why = "there is one with this name already";
        if (why.empty() && good == kRulesMax) why = "more than " + std::to_string(kRulesMax) + " rules";
        if (why.empty()) ++good;
        r.wrong = why;
        out.push_back(r);
    }
    return out;
}

// the rules that work, in file order; wrong: a line for each one left out
inline std::vector<Rule> rules_parse(const std::string& text, std::vector<std::string>& wrong) {
    std::vector<Rule> out;
    for (Rule& r : rules_read(text)) {
        if (r.wrong.empty()) out.push_back(std::move(r));
        else wrong.push_back("rule " + r.name + " left out: " + r.wrong);
    }
    return out;
}

// ---- writing ---------------------------------------------------------------------------------

inline std::string rule_control_name(int device, int id) {
    static const char* const axis[4] = {"lx", "ly", "rx", "ry"};
    if (device == RD_PAD) return std::string("pad.") + (id >= PB_END ? std::string(axis[id - PB_END]) : pad_button_name(id));
    return std::string(ancfg::kHandKey[device]) + "." + (id == RC_X ? "stick.x" : id == RC_Y ? "stick.y" : pad_control_key(device, id));
}

// a number without the zeros at its end, or a control's name
inline std::string rule_term_format(const RuleTerm& t) {
    if (t.device != RD_NONE) return (t.k < 0 ? "-" : "") + rule_control_name(t.device, t.id);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4f", t.k);
    std::string s = buf;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

// the settings of r as its section holds them
inline std::vector<std::pair<std::string, std::string>> rule_values(const Rule& r) {
    std::string when, what;
    if (r.mode != RULE_ALWAYS) for (const RuleTerm& t : r.when) when += (when.empty() ? "" : "+") + rule_term_format(t);
    for (const RuleSet& s : r.sets)
        what += (what.empty() ? "" : ", ") + rule_control_name(s.hand, s.id) + (s.add ? "+=" : "=") + rule_term_format(s.from);
    std::vector<std::pair<std::string, std::string>> out = {
        {"on", r.on ? "1" : "0"}, {"when", when}, {"mode", kRuleModeKey[r.mode]}, {"do", what}, {"hide", r.hide && r.mode != RULE_ALWAYS ? "1" : "0"}};
    if (r.timed()) out.push_back({"after_ms", std::to_string(r.after_ms)});   // in other modes the section keeps the one it has
    return out;
}

// [a, b) of the text's rule section n (from 0, as rules_read counts), from its header to the
// next header; last: the end of its last setting, past which only comments and empty lines are
inline bool rule_span(const std::string& text, int n, size_t& a, size_t& b, size_t& last) {
    int k = -1;
    bool in = false;
    b = text.size();
    ancfg::each_line_in(text, [&](size_t la, size_t lb, const ancfg::Line& l, const std::string&) {
        if (l.kind == 1 && in) { b = la; return false; }
        if (rule_header(l) && ++k == n) { in = true; a = la; }
        if (in && l.kind) last = lb < text.size() ? lb + 1 : lb;
        return true;
    });
    return in;
}

inline std::string rule_newline(const std::string& text) {
    return text.find("\r\n") != std::string::npos || text.empty() ? "\r\n" : "\n";
}

// text with rule section n saying what r does, under r's name; its comments stay
inline std::string rule_put(const std::string& text, int n, const Rule& r) {
    size_t a, b, last;
    if (!rule_span(text, n, a, b, last)) return text;
    const auto values = rule_values(r);
    std::vector<std::string> lines;
    std::vector<bool> done(values.size());
    size_t end = 0;                     // where a setting the section lacks goes
    ancfg::each_line_in(text.substr(a, b - a), [&](size_t la, size_t lb, const ancfg::Line& l, const std::string&) {
        std::string s = text.substr(a + la, lb - la);
        if (!s.empty() && s.back() == '\r') s.pop_back();
        if (l.kind == 1) s = "[rule " + r.name + "]";
        if (l.kind == 2)
            for (size_t k = 0; k < values.size(); ++k) {
                if (!ancfg::same_name(l.name, values[k].first)) continue;
                if (done[k]) return true;   // set twice: once is enough
                done[k] = true;
                s = values[k].first + "=" + values[k].second;
            }
        lines.push_back(s);
        if (l.kind) end = lines.size();
        return true;
    });
    for (size_t k = 0; k < values.size(); ++k)
        if (!done[k]) lines.insert(lines.begin() + end++, values[k].first + "=" + values[k].second);
    std::string out = text.substr(0, a), nl = rule_newline(text);
    for (size_t k = 0; k < lines.size(); ++k) out += (k ? nl : "") + lines[k];
    return out + text.substr(b);
}

// text with r as its last section
inline std::string rule_append(const std::string& text, const Rule& r) {
    std::string out = text, nl = rule_newline(text);
    if (!out.empty() && out.back() != '\n') out += nl;
    out += "[rule " + r.name + "]" + nl;
    for (auto& kv : rule_values(r)) out += kv.first + "=" + kv.second + nl;
    return out;
}

// text without rule section n; comments after its last setting stay, they may be the next one's
inline std::string rule_delete(const std::string& text, int n) {
    size_t a, b, last;
    return rule_span(text, n, a, b, last) ? text.substr(0, a) + text.substr(last) : text;
}

// ---- running ---------------------------------------------------------------------------------

class RuleEngine {
public:
    // new rules; one that is the same as before carries on, so a toggle stays on when
    // something else in ancora.ini changes
    void load(std::vector<Rule> next) {
        for (Rule& r : next)
            for (const Rule& o : rules_)
                if (r.name == o.name && r.text == o.text && r.on && o.on) r.state = o.state;
        rules_ = std::move(next);
        any_ = pad_ = false;
        for (int i = 0; i < 2; ++i) stick_[i] = pad_sets_[i] = false;
        for (const Rule& r : rules_) {
            if (!r.on) continue;
            any_ = true;
            bool pad = false;
            for (const RuleTerm& t : r.when) { note(t); pad |= t.device == RD_PAD; }
            for (const RuleSet& s : r.sets) {
                note(s.from);
                if (s.id >= RC_X) stick_[s.hand] = true;
                pad |= s.from.device == RD_PAD;
            }
            pad_ |= pad;
            if (!pad) continue;
            for (const RuleSet& s : r.sets) pad_sets_[s.hand] = true;
            if (r.hide) for (const RuleTerm& t : r.when) if (t.device == RD_LEFT || t.device == RD_RIGHT) pad_sets_[t.device] = true;
        }
    }

    void reset() { for (Rule& r : rules_) r.state = RuleState{}; }

    const std::vector<Rule>& rules() const { return rules_; }
    bool any() const { return any_; }                    // a rule is on
    bool reads_pad() const { return pad_; }
    bool pad_sets(int hand) const { return pad_sets_[hand]; }   // one that reads the pad sets this hand
    bool uses_stick(int hand) const { return stick_[hand]; }

    RuleOutputs step(const RuleInputs& in, double now) {
        RuleOutputs out;
        for (Rule& r : rules_) {
            r.running = r.on && active(r, in, now);
            if (!r.on || !r.hide || !r.state.hide) continue;
            for (const RuleTerm& t : r.when) {
                if (t.device == RD_PAD || t.stick()) continue;
                out.hand[t.device].set[t.id] = true;
                out.hand[t.device].v[t.id] = 0;
            }
        }
        for (const Rule& r : rules_) {
            if (!r.running) continue;
            for (const RuleSet& s : r.sets) {
                if (!there(in, s.hand) || !there(in, s.from.device)) continue;
                RuleHandOut& o = out.hand[s.hand];
                float v = value(in, s.from);
                if (s.add) {
                    float was = o.set[s.id] ? o.v[s.id] : in.hand[s.hand].v[s.id];
                    v = s.id >= RC_X ? was + v : std::fmax(was, v);
                }
                o.set[s.id] = true;
                o.v[s.id] = limit(s.id, v);
            }
        }
        // a stick goes no further than its rim, also when a rule moves one axis only
        for (int i = 0; i < 2; ++i) {
            RuleHandOut& o = out.hand[i];
            if (!o.set[RC_X] && !o.set[RC_Y]) continue;
            float x = limit(RC_X, o.set[RC_X] ? o.v[RC_X] : in.hand[i].v[RC_X]);
            float y = limit(RC_Y, o.set[RC_Y] ? o.v[RC_Y] : in.hand[i].v[RC_Y]);
            float m = std::hypot(x, y);
            if (!(m > 1.0f)) continue;
            o.set[RC_X] = o.set[RC_Y] = true;
            o.v[RC_X] = x / m;
            o.v[RC_Y] = y / m;
        }
        return out;
    }

private:
    std::vector<Rule> rules_;
    bool any_ = false, pad_ = false, stick_[2] = {}, pad_sets_[2] = {};

    void note(const RuleTerm& t) { if (t.device >= 0 && t.device < 2 && t.stick()) stick_[t.device] = true; }

    // v in the range of control id; no number reads as 0
    static float limit(int id, float v) {
        if (std::isnan(v)) return 0.0f;
        return std::fmin(1.0f, std::fmax(id >= RC_X ? -1.0f : 0.0f, v));
    }

    static bool there(const RuleInputs& in, int device) {
        return device == RD_NONE || (device == RD_PAD ? in.pad.connected : in.hand[device].there);
    }

    static float value(const RuleInputs& in, const RuleTerm& t) {
        if (t.device == RD_NONE) return t.k;
        if (t.device != RD_PAD) return t.k * in.hand[t.device].v[t.id];
        const PadReading& p = in.pad;
        if (t.id >= PB_END) return t.k * (t.id == RP_LX ? p.lx : t.id == RP_LY ? p.ly : t.id == RP_RX ? p.rx : p.ry);
        if (t.id == PB_L2 || t.id == PB_R2) {
            float v = t.id == PB_L2 ? p.lt : p.rt;
            return v >= kPadTriggerRest ? t.k * v : 0.0f;
        }
        return p.buttons & pad_bit(t.id) ? t.k : 0.0f;
    }

    // whether the rule is on now. One whose controller or pad is away starts over
    static bool active(Rule& r, const RuleInputs& in, double now) {
        if (r.mode == RULE_ALWAYS) return true;
        RuleState& s = r.state;
        bool all = true, known = true, down = true;
        for (const RuleTerm& t : r.when) all &= there(in, t.device);
        if (r.mode == RULE_TOGGLE)   // nothing is left switched on for a controller that comes back
            for (const RuleSet& t : r.sets) all &= there(in, t.hand) && there(in, t.from.device);
        if (!all) { s = RuleState{}; return false; }
        for (size_t k = 0; k < r.when.size(); ++k) {
            const RuleTerm& t = r.when[k];
            const unsigned bit = 1u << k;
            bool d = value(in, t) >= (s.down & bit ? kRuleUp : kRuleDown);
            s.down = d ? s.down | bit : s.down & ~bit;
            down &= d;
            if (t.device != RD_PAD && (in.hand[t.device].unknown & (1u << t.id))) known = false;
        }
        s.hide = r.when.size() == 1 || down || (s.hide && s.down);
        // held since before the rule was there: counts once it was let go
        if (!s.armed) { s.armed = known && !down; return false; }
        if (down && !s.held) { s.since = now; s.on = !s.on; }
        if (!down && s.held && now - s.since < r.after_ms) s.until = now + kRuleTapMs;
        s.held = down;
        switch (r.mode) {
            case RULE_TOGGLE: return s.on;
            case RULE_TAP: return now < s.until;
            case RULE_LONG: return down && now - s.since >= r.after_ms;
            default: return down;
        }
    }
};
