// panel_rules.h
// Part of ancora_panel.h: the Rules page (an extra page) and the pick window it opens.
// A rule (ancora_rules.h) is chosen on the left and changed on the right: what starts it,
// how, and what games get. A new one starts as a copy of an example that works, switched
// off. Every choice opens a window with all the buttons on it, no menus: inside a headset
// a menu is hard to hit, and it is missing when only this window is shown there.
// Every change is written at once, so the driver follows. A rule with a mistake, made by
// hand in ancora.ini, is shown with the reason and can only be deleted here.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

struct RulesPage {
    std::vector<Rule> list;             // as ancora.ini has them, also the ones left out
    int at = 0;                         // the chosen one
    int top = 0, do_top = 0;            // first row shown, of the list and of what games get
    int rows = 1, do_rows = 1;          // rows that fit, as last drawn
    std::vector<RuleTerm> when;         // what started the rule before it was set to always,
    bool hide = true;                   // and whether games got it
};
RulesPage g_rulep;

void bin_icon(ID2D1RenderTarget* t, float x, float y, float s, uint32_t c);
void sheet_button(ID2D1RenderTarget* t, D2D1_RECT_F r, const std::wstring& s, uint32_t fill, uint32_t fg, Id id);

const Rule* rule_chosen() { return g_rulep.at < (int)g_rulep.list.size() ? &g_rulep.list[g_rulep.at] : nullptr; }

// ancora.ini was read: the chosen rule stays chosen when others came or went
void rules_refresh(const std::string& text) {
    std::string name = rule_chosen() ? rule_chosen()->name : "";
    g_rulep.list = rules_read(text);
    std::vector<Rule>& l = g_rulep.list;
    if (g_rulep.at < (int)l.size() && l[g_rulep.at].name == name) return;
    for (int k = 0; k < (int)l.size(); ++k) if (l[k].name == name) { g_rulep.at = k; return; }
    g_rulep.at = std::max(0, std::min(g_rulep.at, (int)l.size() - 1));
}

void rule_choose(int k) {
    g_rulep.at = k;
    g_rulep.do_top = 0;
    g_rulep.when.clear();
    if (k < g_rulep.top) g_rulep.top = k;
    if (k >= g_rulep.top + g_rulep.rows) g_rulep.top = k - g_rulep.rows + 1;
}

// ---- names --------------------------------------------------------------------------------------
// the gamepad the rules read: the left controller's when both have one, as in the driver
const std::string& rule_pad() { return !g.cfg.hand[0].pad_device.empty() ? g.cfg.hand[0].pad_device : g.cfg.hand[1].pad_device; }

// both: the stick's whole axis, not the side k points to
std::wstring rule_stick_label(const RuleTerm& t, bool both) {
    const bool pad = t.device == RD_PAD, right = pad ? t.id >= RP_RX : t.device == RD_RIGHT;
    const bool x = pad ? t.id == RP_LX || t.id == RP_RX : t.id == RC_X;
    std::wstring s = tr(right ? S_pad_stick_right : S_pad_stick_left);
    if (!both) return s + (x ? t.k < 0 ? L" \x2190" : L" \x2192" : t.k < 0 ? L" \x2193" : L" \x2191");
    s += x ? L" \x2194" : L" \x2195";
    return t.k < 0 ? sub(tr(S_rule_reversed), {{L"name", s}}) : s;
}

// alone: read without its controller's name next to it, so L, R or the gamepad goes with it
std::wstring rule_control_label(const RuleTerm& t, bool alone, bool both = false) {
    if (t.device == RD_PAD) {
        std::wstring s = t.stick() ? rule_stick_label(t, both) : iso(pad_button_label(rule_pad(), t.id));
        return alone ? tr(S_nav_pad) + L": " + s : s;
    }
    if (t.stick()) return rule_stick_label(t, both);
    if (t.id == PC_LOWER) return iso(t.device ? L"A" : L"X");
    if (t.id == PC_UPPER) return iso(t.device ? L"B" : L"Y");
    if (t.id == PC_MENU) return tr(S_pad_ctl_menu);
    const std::wstring& s = tr(t.id == PC_TRIGGER ? S_pad_ctl_trigger : t.id == PC_GRIP ? S_pad_ctl_grip : S_pad_ctl_stick);
    return alone ? iso(t.device ? L"R" : L"L") + L" " + s : s;
}

RuleTerm rule_to(const RuleSet& s) { RuleTerm t; t.device = s.hand; t.id = s.id; t.k = 1; return t; }

// what a control is set to
std::wstring rule_value_label(const RuleSet& s) {
    const bool stick = s.id >= RC_X;
    if (s.from.device != RD_NONE) {
        std::wstring v = rule_control_label(s.from, true, stick);
        if (stick && !s.from.stick()) return v + (s.id == RC_X ? s.from.k < 0 ? L" \x2190" : L" \x2192" : s.from.k < 0 ? L" \x2193" : L" \x2191");
        return !s.from.stick() && s.from.k < 0 ? sub(tr(S_rule_reversed), {{L"name", v}}) : v;
    }
    const float k = s.from.k;
    if (!stick && (k == 0 || k == 1)) return tr(k ? S_rule_pressed : S_rule_released);
    std::wstring v = iso(sub(tr(S_value_percent), {{L"n", num(std::fabs(k) * 100, 0)}}));
    if (!stick || k == 0) return v;
    return (s.id == RC_X ? k < 0 ? L"\x2190 " : L"\x2192 " : k < 0 ? L"\x2193 " : L"\x2191 ") + v;
}

// the rule in one line, for the list
std::wstring rule_line(const Rule& r) {
    std::wstring s, d;
    for (const RuleTerm& t : r.when) s += (s.empty() ? L"" : L" + ") + rule_control_label(t, true);
    for (const RuleSet& t : r.sets) d += (d.empty() ? L"" : L", ") + rule_control_label(rule_to(t), true, true);
    return s.empty() ? d : s + (g.rtl ? L" \x2190 " : L" \x2192 ") + d;
}

const Str kRuleModeStr[RULE_MODES] = {S_rule_hold, S_rule_toggle, S_rule_tap, S_rule_long, S_rule_always};
const int kRuleSliderMin = 100, kRuleSliderMax = 3000;   // after_ms on the page; ancora.ini takes more
std::wstring rule_seconds(int ms) { return num(ms / 1000.0, ms % 100 ? 2 : 1); }
std::wstring rule_mode_label(int m, int after_ms = kRuleAfterMs) { return sub(tr(kRuleModeStr[m]), {{L"n", rule_seconds(after_ms)}}); }

bool rule_reads_pad(const Rule& r) {
    for (const RuleTerm& t : r.when) if (t.device == RD_PAD) return true;
    for (const RuleSet& s : r.sets) if (s.from.device == RD_PAD) return true;
    return false;
}

// a button of a controller in when, which hide keeps from games
bool rule_can_hide(const Rule& r) {
    for (const RuleTerm& t : r.when) if (t.device != RD_PAD && !t.stick()) return true;
    return false;
}

// it can take a trigger's press away, which also clicks in SteamVR's own menu
bool rule_takes_trigger(const Rule& r) {
    if (r.hide) for (const RuleTerm& t : r.when) if (t.device != RD_PAD && t.id == PC_TRIGGER) return true;
    for (const RuleSet& s : r.sets)
        if (s.id == PC_TRIGGER && !s.add && (s.from.device != RD_NONE || s.from.k < 1)) return true;
    return false;
}

// what the rule does now, or what keeps it from working
std::wstring rule_state(const Rule& r, uint32_t& c) {
    c = kWarn;
    if (!g.cfg.enable) return sub(tr(S_rules_off), {{L"what", tr(S_what_anchoring)}, {L"page", tr(S_nav_status)}});
    if (rule_reads_pad(r) && rule_pad().empty()) return sub(tr(S_rule_no_pad), {{L"page", tr(S_nav_pad)}});
    if (rule_takes_trigger(r)) return tr(S_rule_trigger);
    c = r.on ? g.steamvr ? kOut : kBrass : kMuted;
    return tr(!r.on ? S_rule_state_off : g.steamvr ? S_rule_state_on : S_rule_state_wait);
}

// ---- changes ------------------------------------------------------------------------------------
// one rule changed in the file as it is now: f gets the rule with this name, nearest to where
// the page showed it. False, and nothing written, when it is gone or left out by now
template <class F>
bool rule_change(int at, F f) {
    if (at < 0 || at >= (int)g_rulep.list.size() || !g_rulep.list[at].wrong.empty()) return false;
    const std::string name = g_rulep.list[at].name;
    std::string after = name;
    bool found = false;
    ensure_file();
    bool ok = ancfg::update(g_ini, [&](const std::string& t) {
        std::vector<Rule> now = rules_read(t);
        for (int k = 0; k < (int)now.size(); ++k) {
            if (now[k].name != name || !now[k].wrong.empty()) continue;
            f(now[k], now);
            after = now[k].name;
            found = true;
            return rule_put(t, k, now[k]);
        }
        return t;
    });
    if (after != name && ok) g_rulep.list[at].name = after;   // the chosen one stays chosen
    return committed(ok, widen(after), found) && found;
}

// s without its last character (UTF-8)
std::string cut_last(std::string s) {
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
    return s;
}

// name, or name 2, name 3 and so on when another rule has it; except: the rule being named
std::string rule_free_name(const std::vector<Rule>& l, const std::string& name, const Rule* except = nullptr) {
    for (int n = 1;; ++n) {
        std::string s = name, tail = n > 1 ? " " + std::to_string(n) : "";
        while (!s.empty() && !ancfg::profile_name_ok(s + tail)) s = ancfg::trim(cut_last(s));
        s += tail;
        bool taken = false;
        for (const Rule& r : l) taken |= &r != except && ancfg::same_name(r.name, s);
        if (!taken) return s;
    }
}

void rule_rename(const std::string&, const std::string& name) {
    rule_change(g_rulep.at, [&](Rule& r, const std::vector<Rule>& l) { r.name = rule_free_name(l, name, &r); });
}

void rule_remove(const std::string& name) {
    const int at = g_rulep.at;
    bool ok = ancfg::update(g_ini, [&](const std::string& t) {
        std::vector<Rule> now = rules_read(t);
        if (at < (int)now.size() && now[at].name == name) return rule_delete(t, at);
        for (int k = 0; k < (int)now.size(); ++k) if (now[k].name == name) return rule_delete(t, k);
        return t;
    });
    if (committed(ok, L"", false)) rule_choose(std::max(0, std::min(at, (int)g_rulep.list.size() - 1)));
    g_focus = ID_RULE_NEW;
    g_focus_hand = 0;
}

struct RuleExample { Str name; const char* text; };
const RuleExample kRuleExamples[] = {
    {S_rule_ex_hold, "when=right.b\nmode=toggle\ndo=left.grip=1\nhide=1"},
    {S_rule_ex_button, "when=left.x\ndo=right.a=1\nhide=1"},
    {S_rule_ex_walk, "when=left.stick\nmode=toggle\ndo=left.stick.y=1\nhide=1"},
    {S_rule_ex_swap, "mode=always\ndo=left.stick.x=right.stick.x, left.stick.y=right.stick.y, right.stick.x=left.stick.x, right.stick.y=left.stick.y"},
};

Rule rule_example(int k) {
    Rule r = rules_read(std::string("[rule x]\non=0\n") + kRuleExamples[k].text)[0];
    r.name = ancfg::utf8(tr(kRuleExamples[k].name));
    return r;
}

void rule_add(int example) {
    ensure_file();
    std::string name;
    bool ok = ancfg::update(g_ini, [&](const std::string& t) {
        Rule r = rule_example(example);
        r.name = name = rule_free_name(rules_read(t), r.name);
        return rule_append(t, r);
    });
    if (!committed(ok, widen(name))) return;
    for (int k = 0; k < (int)g_rulep.list.size(); ++k) if (g_rulep.list[k].name == name) rule_choose(k);
}

// ---- the pick window ----------------------------------------------------------------------------
// every choice at once: a row of plain values, then a block per controller and one for the
// gamepad, or a single list. Clicking one takes it and closes the window
struct PickItem { std::wstring label; bool on; };   // no label: an empty place in its block
struct PickBlock { std::wstring title; int cols; std::vector<PickItem> items; };
struct Pick {
    std::wstring title;
    PickBlock first;                    // across the whole window, may be empty
    std::vector<PickBlock> blocks;      // side by side
    std::vector<RuleTerm> terms;        // the control of each item, when a press can pick it too
    bool pads = false;                  // also one on the gamepad
    std::function<void(int)> done;      // gets the item's number, first's before the blocks'
};
Pick g_pick;

// picking by a press on the controller or the gamepad, asked for with its button: inside a
// headset the trigger is also the mouse button, so a click on an item must not count as one
struct PickListen {
    PadButtonPick pick;                 // the time left, and the gamepad's buttons
    uint64_t started = 0;
    uint64_t clicked = 0;               // a mouse click since then, 0 = none
    uint64_t quiet = 0;                 // no clicks before this: the trigger that was picked makes one
    uint32_t count[2] = {};             // AncoraHandState::press_count as last seen
};
PickListen g_listen;
const uint64_t kListenSettleMs = 300;   // the trigger pull behind a click and the click arrive this close together
const uint64_t kListenQuietMs = 700;

// there is something to press: the driver runs, or a gamepad this window takes is picked
bool pick_can_listen(uint64_t now) { return !g_pick.terms.empty() && (live_now(now) || (g_pick.pads && !rule_pad().empty())); }

void pick_listen_stop() {
    if (!g_listen.pick.on) return;
    g_listen.pick.stop();
    pad_page_close();
}

void pick_listen(uint64_t now) {
    if (g_listen.pick.on) { pick_listen_stop(); return; }
    g_listen = PickListen{};
    g_listen.pick.start(now);
    g_listen.started = now;
    for (int i = 0; i < 2; ++i) g_listen.count[i] = g_live.snap.hand[i].press_count;
}

// a mouse click that is not one: while a press is waited for it only ends that, unless it
// turns out to be the trigger
bool pick_eats_click(uint64_t now) {
    if (g_listen.pick.on && !g_listen.clicked) g_listen.clicked = now;
    return g_listen.pick.on || now < g_listen.quiet;
}

void pick_open(Pick p) {
    int n = 0, on = 0;
    for (auto& i : p.first.items) { if (i.on) on = n; ++n; }
    for (auto& b : p.blocks) for (auto& i : b.items) { if (i.on) on = n; ++n; }
    g_pick = std::move(p);
    g_sheet = Sheet{};
    g_sheet.kind = SHEET_PICK;
    g_sheet.back = g_focus;
    g_sheet.back_hand = g_focus_hand;
    g_focus = ID_PICK;
    g_focus_hand = on;
}

void pick_take(int n) {
    std::function<void(int)> done = std::move(g_pick.done);
    sheet_close();
    if (done) done(n);
}

// on every frame: takes the item that was pressed; true when the window shows something new
bool pick_listen_tick(uint64_t now) {
    PickListen& l = g_listen;
    if (!l.pick.on) return false;
    if (g_sheet.kind != SHEET_PICK) { pick_listen_stop(); return true; }
    RuleTerm hit;
    hit.k = 1;
    const PadReading* pad = nullptr;
    if (g_pick.pads && !rule_pad().empty()) {
        pads_read(now);
        const int k = g_padp.seen.find(rule_pad());
        if (k >= 0) pad = &g_padp.seen.read[k];
    }
    const int button = l.pick.step(pad, now);
    if (button != PB_NONE) { hit.device = RD_PAD; hit.id = button; }
    for (int i = 0; i < 2; ++i) {
        const AncoraHandState& h = g_live.snap.hand[i];
        // fewer than before: the driver's logic was loaded again
        if (g_live.valid && h.press_count > l.count[i] && now - l.started >= kListenSettleMs) { hit.device = i; hit.id = (int)h.press_control; }
        l.count[i] = h.press_count;
    }
    for (int n = 0; hit.device != RD_NONE && n < (int)g_pick.terms.size(); ++n) {
        const RuleTerm& t = g_pick.terms[n];
        if (t.device != hit.device || t.id != hit.id || t.k != hit.k) continue;
        l.pick.stop();
        pad_page_close();
        l.quiet = now + kListenQuietMs;
        pick_take(n);
        return true;
    }
    if (!l.pick.on) { pad_page_close(); return true; }   // the time is up, or a button the window does not have
    if (l.clicked && now - l.clicked >= kListenSettleMs) { pick_listen_stop(); return true; }
    return false;
}

void draw_pick(ID2D1RenderTarget* t) {
    const float pad = 28, gap = 6, ih = 40, bgap = 18;
    int cols = 0, rows = 0;
    bool titles = false;
    for (auto& b : g_pick.blocks) {
        cols += b.cols;
        rows = std::max(rows, ((int)b.items.size() + b.cols - 1) / b.cols);
        titles |= !b.title.empty();
    }
    const float between = (g_pick.blocks.size() - 1) * bgap;
    float cw = cols == 1 ? 520.0f : std::fmin(188.0f, (kW - 32 - 2 * pad - between) / cols);
    const float w = cols * cw + between + 2 * pad, bh = 46;
    const float h = 24 + 34 + 12 + (g_pick.first.items.empty() ? 0 : ih + 18) + (titles ? 28 : 0) + rows * (ih + gap) + 14 + bh + 22;
    const float x0 = (kW - w) / 2, y0 = std::fmax(12.0f, (kH - h) / 2);
    D2D1_RECT_F d = {x0, y0, x0 + w, y0 + h};
    fill_round(t, d, 14, 0x141C25);
    stroke_round(t, d, 14, kGrid);
    text(t, g_pick.title, g.f_logo, x0 + pad, y0 + 22, kText, w - 2 * pad);
    float y = y0 + 24 + 34 + 12;
    int n = 0;
    auto item = [&](D2D1_RECT_F r, const PickItem& i) {
        if (i.label.empty()) { ++n; return; }
        fill_round(t, r, 10, i.on ? kGrid : kSel);
        if (i.on) stroke_round(t, r, 10, kOut, 1.5f);
        text(t, i.label, g.f_body, r.left + 4, r.top + (r.bottom - r.top - 20) / 2, i.on ? kWhite : kText, r.right - r.left - 8, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (focused(ID_PICK, n)) ring(t, r, 10);
        region(r, ID_PICK, n++);
    };
    if (!g_pick.first.items.empty()) {
        const float fw = (w - 2 * pad + gap) / g_pick.first.items.size();
        float x = x0 + pad;
        for (auto& i : g_pick.first.items) { item({x, y, x + fw - gap, y + ih}, i); x += fw; }
        y += ih + 18;
    }
    float bx = x0 + pad;
    for (auto& b : g_pick.blocks) {
        if (!b.title.empty()) text(t, b.title, g.f_label, bx + 2, y, kMuted, b.cols * cw - 8);
        const float top = y + (titles ? 28 : 0);
        for (int k = 0; k < (int)b.items.size(); ++k) {
            const float ix = bx + (k % b.cols) * cw, iy = top + (k / b.cols) * (ih + gap);
            item({ix, iy, ix + cw - gap, iy + ih}, b.items[k]);
        }
        bx += b.cols * cw + bgap;
    }
    const std::wstring cancel = tr(S_btn_cancel);
    const float bw = std::fmin(std::fmax(120.0f, measure(cancel, g.f_h2) + 44), w - 2 * pad);
    sheet_button(t, {d.right - pad - bw, d.bottom - 22 - bh, d.right - pad, d.bottom - 22}, cancel, kSel, kText, ID_SHEET_CANCEL);
    const uint64_t now = GetTickCount64();
    if (!pick_can_listen(now)) return;
    const bool on = g_listen.pick.on;
    const std::wstring s = on ? sub(tr(S_pad_map_press), {{L"n", std::to_wstring(g_listen.pick.seconds_left(now))}}) : tr(S_rule_listen);
    const float lw = std::fmin(measure(s, g.f_h2) + 44, w - 2 * pad - bw - 12);
    sheet_button(t, {x0 + pad, d.bottom - 22 - bh, x0 + pad + lw, d.bottom - 22}, s, on ? kOut : kGrid, on ? kBg : kText, ID_PICK_LISTEN);
}

bool same_term(const RuleTerm& a, const RuleTerm& b) { return a.device == b.device && a.id == b.id && a.k == b.k; }

// a window of controls; done gets the one taken. now: the one in use, nullptr for none.
// what: 0 anything that can be held (a stick by its four sides), 1 a stick's axes, also turned
// around, 2 what a rule can set, on the controllers only
void pick_control(const std::wstring& title, int what, const RuleTerm* now, std::vector<RuleTerm> numbers, std::vector<std::wstring> labels,
                  std::function<void(const RuleTerm&)> done) {
    Pick p;
    p.title = title;
    std::vector<RuleTerm> all = numbers;
    for (size_t k = 0; k < numbers.size(); ++k) p.first.items.push_back({labels[k], now && same_term(*now, numbers[k])});
    auto add = [&](PickBlock& b, int device, int id, float k) {
        RuleTerm t;
        t.device = device;
        t.id = id;
        t.k = k;
        all.push_back(t);
        b.items.push_back({rule_control_label(t, false, what != 0), now && same_term(*now, t)});
    };
    auto stick = [&](PickBlock& b, int device, int x, int y) {
        if (what == 2) { add(b, device, x, 1); add(b, device, y, 1); }
        else if (what == 1) { add(b, device, x, 1); add(b, device, x, -1); add(b, device, y, 1); add(b, device, y, -1); }
        else { add(b, device, y, 1); add(b, device, y, -1); add(b, device, x, -1); add(b, device, x, 1); }
    };
    auto fill = [&](PickBlock& b) {   // what follows starts a row of its own
        while (b.items.size() % b.cols) { all.push_back(RuleTerm{}); b.items.push_back({L"", false}); }
    };
    for (int i = 0; i < 2; ++i) {
        PickBlock b{tr(i ? S_hand_right : S_hand_left), 2, {}};
        if (what != 1) for (int c = 0; c < pad_controls(i); ++c) if (c != PC_HOLD) add(b, i, c, 1);
        fill(b);
        stick(b, i, RC_X, RC_Y);
        p.blocks.push_back(std::move(b));
    }
    if (what != 2 && !rule_pad().empty()) {
        PickBlock b{tr(S_nav_pad), what == 1 ? 2 : 4, {}};
        const std::string& id = rule_pad();
        const bool plain = id.compare(0, 4, "hid:") == 0 && !pad_sony_model((unsigned)std::strtoul(id.substr(4, 4).c_str(), nullptr, 16),
                                                                            (unsigned)std::strtoul(id.substr(9, 4).c_str(), nullptr, 16));
        // a pad of an unknown kind has numbered buttons, and the d-pad
        if (what == 0) for (int k = 0; k < (plain ? 16 : (int)PB_UP); ++k) add(b, RD_PAD, plain ? PB_GENERIC + k : k, 1);
        fill(b);
        if (what == 0) for (int k = PB_UP; k <= PB_RIGHT; ++k) add(b, RD_PAD, k, 1);
        stick(b, RD_PAD, RP_LX, RP_LY);
        stick(b, RD_PAD, RP_RX, RP_RY);
        p.blocks.push_back(std::move(b));
    }
    p.pads = what == 0;
    if (what != 1) p.terms = all;   // a stick's axis is chosen, not pressed
    p.done = [all, done](int n) { if (n < (int)all.size()) done(all[n]); };
    pick_open(std::move(p));
}

// ---- actions ------------------------------------------------------------------------------------
void rule_pick_when(int k) {
    const Rule* r = rule_chosen();
    if (!r || k > (int)r->when.size()) return;
    const int at = g_rulep.at;
    const bool add = k == (int)r->when.size();
    pick_control(tr(S_rule_pick), 0, add ? nullptr : &r->when[k], {}, {}, [=](const RuleTerm& t) {
        rule_change(at, [&](Rule& now, const std::vector<Rule>&) {
            for (const RuleTerm& o : now.when) if (same_term(o, t)) return;
            if (add) { if ((int)now.when.size() < kRuleWhenMax) now.when.push_back(t); }
            else if (k < (int)now.when.size()) now.when[k] = t;
            if (!rule_can_hide(now)) now.hide = false;
        });
    });
}

void rule_pick_to(int k) {
    const Rule* r = rule_chosen();
    if (!r || k > (int)r->sets.size()) return;
    const int at = g_rulep.at;
    const bool add = k == (int)r->sets.size();
    RuleTerm to = add ? RuleTerm{} : rule_to(r->sets[k]);
    pick_control(tr(S_rule_pick), 2, add ? nullptr : &to, {}, {}, [=](const RuleTerm& t) {
        rule_change(at, [&](Rule& now, const std::vector<Rule>&) {
            if (add) { now.sets.emplace_back(); now.sets.back().from.k = 1; }
            if (!add && k >= (int)now.sets.size()) return;
            RuleSet& s = add ? now.sets.back() : now.sets[k];
            // a button's value does not fit a stick, nor the other way round
            if (!add && (s.id >= RC_X) != t.stick()) { s.from = RuleTerm{}; s.from.k = 1; s.add = false; }
            s.hand = t.device;
            s.id = t.id;
        });
        if (add) g_rulep.do_top = 1 << 20;   // to the end, where the new one is
    });
}

void rule_pick_from(int k) {
    const Rule* r = rule_chosen();
    if (!r || k >= (int)r->sets.size()) return;
    const int at = g_rulep.at;
    const RuleSet s = r->sets[k];
    const bool stick = s.id >= RC_X;
    std::vector<RuleTerm> numbers;
    std::vector<std::wstring> labels;
    const bool pulled = s.id == PC_TRIGGER || s.id == PC_GRIP;   // the others are pressed or not
    for (float v : stick ? std::vector<float>{-1, -0.5f, 0, 0.5f, 1} : pulled ? std::vector<float>{1, 0.5f, 0} : std::vector<float>{1, 0}) {
        RuleSet one = s;
        one.from = RuleTerm{};
        one.from.k = v;
        numbers.push_back(one.from);
        labels.push_back(rule_value_label(one));
    }
    pick_control(rule_control_label(rule_to(s), true, true), stick ? 1 : 0, &s.from, numbers, labels, [=](const RuleTerm& t) {
        rule_change(at, [&](Rule& now, const std::vector<Rule>&) {
            if (k >= (int)now.sets.size() || (now.sets[k].id >= RC_X) != stick) return;
            RuleSet& n = now.sets[k];
            // another button also presses this one, which itself keeps working
            if (t.device == RD_NONE) n.add = false;
            else if (n.from.device == RD_NONE) n.add = !stick;
            n.from = t;
        });
    });
}

void rule_set_mode(int at, int m) {
    if (rule_chosen() && m == RULE_ALWAYS && !rule_chosen()->when.empty()) {
        g_rulep.when = rule_chosen()->when;
        g_rulep.hide = rule_chosen()->hide;
    }
    rule_change(at, [&](Rule& r, const std::vector<Rule>&) {
        r.mode = m;
        if (m == RULE_ALWAYS) { r.when.clear(); r.hide = false; }
        else if (r.when.empty()) {
            r.when = !g_rulep.when.empty() ? g_rulep.when : rule_example(0).when;
            r.hide = (g_rulep.when.empty() || g_rulep.hide) && rule_can_hide(r);
        }
    });
}

// the time slider: moves with the knob, in tenths of a second, and is saved when it is let go
void rule_set_after(float ms) {
    if (!rule_chosen()) return;
    g_rulep.list[g_rulep.at].after_ms = std::max(kRuleSliderMin, std::min(kRuleSliderMax, (int)std::lround(ms / 100) * 100));
}

void rule_commit_after() {
    if (!rule_chosen()) return;
    const int ms = rule_chosen()->after_ms;
    rule_change(g_rulep.at, [ms](Rule& r, const std::vector<Rule>&) { r.after_ms = ms; });
}

// a click on the page or in the pick window; hand is the row's number
void rule_action(Id id, int hand) {
    const Rule* r = rule_chosen();
    const int at = g_rulep.at, n = (int)g_rulep.list.size();
    switch (id) {
    case ID_PICK: pick_take(hand); return;
    case ID_PICK_LISTEN: pick_listen(GetTickCount64()); return;
    case ID_RULE_ROW: if (hand < n) rule_choose(hand); return;
    case ID_RULE_ON:
        if (hand < 0) hand = at;   // the switch next to its name
        if (hand < n && hand != at) rule_choose(hand);
        rule_change(hand, [](Rule& x, const std::vector<Rule>&) { x.on = !x.on; });
        return;
    case ID_RULE_NEW: {
        Pick p;
        p.title = tr(S_rule_new);
        PickBlock b{L"", 1, {}};
        for (const RuleExample& e : kRuleExamples) b.items.push_back({tr(e.name), false});
        p.blocks.push_back(std::move(b));
        p.done = rule_add;
        pick_open(std::move(p));
        return;
    }
    case ID_RULE_SCROLL: {
        int& top = hand < 2 ? g_rulep.top : g_rulep.do_top;
        top = std::max(0, top + (hand % 2 ? 1 : -1));   // the end is kept while drawing
        return;
    }
    case ID_RULE_DELETE: if (r) sheet_open_rule_delete(r->name); return;
    default: break;
    }
    if (!r || !r->wrong.empty()) return;
    auto change = [&](auto f) { rule_change(at, [&](Rule& x, const std::vector<Rule>&) { f(x); }); };
    switch (id) {
    case ID_RULE_NAME: sheet_open_rule_name(r->name); break;
    case ID_RULE_MODE: {
        Pick p;
        p.title = tr(S_rule_when);
        PickBlock b{L"", 1, {}};
        for (int m = 0; m < RULE_MODES; ++m) b.items.push_back({rule_mode_label(m, r->after_ms), r->mode == m});
        p.blocks.push_back(std::move(b));
        p.done = [at](int m) { rule_set_mode(at, m); };
        pick_open(std::move(p));
        break;
    }
    case ID_RULE_HIDE: change([](Rule& x) { x.hide = !x.hide; }); break;
    case ID_RULE_WHEN: rule_pick_when(hand); break;
    case ID_RULE_WHEN_ADD: rule_pick_when((int)r->when.size()); break;
    case ID_RULE_WHEN_DEL:
        change([&](Rule& x) {
            if (x.when.size() > 1 && hand < (int)x.when.size()) x.when.erase(x.when.begin() + hand);
            if (!rule_can_hide(x)) x.hide = false;
        });
        break;
    case ID_RULE_TO: rule_pick_to(hand); break;
    case ID_RULE_DO_ADD: rule_pick_to((int)r->sets.size()); break;
    case ID_RULE_FROM: rule_pick_from(hand); break;
    case ID_RULE_OP: change([&](Rule& x) { if (hand < (int)x.sets.size()) x.sets[hand].add = !x.sets[hand].add; }); break;
    case ID_RULE_DO_DEL: change([&](Rule& x) { if (x.sets.size() > 1 && hand < (int)x.sets.size()) x.sets.erase(x.sets.begin() + hand); }); break;
    default: break;
    }
}

// ---- drawing ------------------------------------------------------------------------------------
void pencil_icon(ID2D1RenderTarget* t, float x, float y, float s, uint32_t c) {
    D2D1_POINT_2F p[5] = {{x - 7 * s, y + 7 * s}, {x - 6 * s, y + 3 * s}, {x + 4 * s, y - 7 * s}, {x + 7 * s, y - 4 * s}, {x - 3 * s, y + 6 * s}};
    path_lines(t, p, 5, true, c, 1.4f * s);
}

void rule_cross(ID2D1RenderTarget* t, D2D1_RECT_F r, Id id, int k) {
    const float x = (r.left + r.right) / 2, y = (r.top + r.bottom) / 2;
    line(t, x - 5, y - 5, x + 5, y + 5, kMuted, 1.8f);
    line(t, x - 5, y + 5, x + 5, y - 5, kMuted, 1.8f);
    if (focused(id, k)) ring(t, r, 8);
    region(r, id, k);
}

// a choice that opens the pick window: its text and an arrow down
void rule_choice(ID2D1RenderTarget* t, D2D1_RECT_F r, const std::wstring& s, Id id, int k) {
    fill_round(t, r, 10, kWell);
    text(t, s, g.f_body, r.left + 12, r.top + (r.bottom - r.top - 20) / 2, kText, r.right - r.left - 42);
    const float x = r.right - 18, y = (r.top + r.bottom) / 2;
    D2D1_POINT_2F p[3] = {{x - 5, y - 2.5f}, {x, y + 2.5f}, {x + 5, y - 2.5f}};
    path_lines(t, p, 3, false, kMuted, 1.6f);
    if (focused(id, k)) ring(t, r, 10);
    region(r, id, k);
}

// a small button; its width goes to w
void rule_small_button(ID2D1RenderTarget* t, float right, float y, const std::wstring& s, Id id, float& w) {
    w = std::fmin(measure(s, g.f_body) + 28, 200.0f);
    D2D1_RECT_F r = {right - w, y, right, y + 34};
    fill_round(t, r, 10, kGrid);
    text(t, s, g.f_body, r.left + 10, r.top + 7, kText, w - 20, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (focused(id)) ring(t, r, 10);
    region(r, id);
}

// up and down for rows that do not all fit, side by side from x on; which: 0 the list, 2 what games get
void rule_scroll(ID2D1RenderTarget* t, float x, float y, float h, int which, bool up, bool down) {
    for (int k = 0; k < 2; ++k) {
        D2D1_RECT_F r = {x + k * (h + 6), y, x + k * (h + 6) + h, y + h};
        const bool can = k ? down : up;
        const float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, s = k ? 1.0f : -1.0f;
        fill_round(t, r, 10, kGrid, can ? 1.0f : 0.4f);
        D2D1_POINT_2F p[3] = {{cx - 6, cy - 3 * s}, {cx, cy + 3 * s}, {cx + 6, cy - 3 * s}};
        path_lines(t, p, 3, false, can ? kText : kDim, 1.8f);
        if (!can) continue;
        if (focused(ID_RULE_SCROLL, which + k)) ring(t, r, 10);
        region(r, ID_RULE_SCROLL, which + k);
    }
}

int rule_first(int top, int n, int rows) { return std::max(0, std::min(top, n - rows)); }

void rule_new_button(ID2D1RenderTarget* t, float x, float y, float most, uint32_t fill, uint32_t fg) {
    const std::wstring s = tr(S_rule_new);
    sheet_button(t, {x, y, x + std::fmin(measure(s, g.f_h2) + 44, most), y + 48}, s, fill, fg, ID_RULE_NEW);
}

void draw_rule_list(ID2D1RenderTarget* t) {
    const std::vector<Rule>& l = g_rulep.list;
    const D2D1_RECT_F card = {292, 84, 672, kH - kFootH - 24};
    const float rh = 56;
    fill_round(t, card, 18, kCard);
    const int n = (int)l.size();
    g_rulep.rows = (int)((card.bottom - 72 - card.top - 8) / rh);
    g_rulep.top = rule_first(g_rulep.top, n, g_rulep.rows);
    for (int k = g_rulep.top; k < n && k < g_rulep.top + g_rulep.rows; ++k) {
        const Rule& r = l[k];
        const bool ok = r.wrong.empty();
        const float y = card.top + 8 + (k - g_rulep.top) * rh;
        D2D1_RECT_F row = {card.left + 8, y, card.right - 8, y + rh - 4};
        const float tw = row.right - row.left - 28 - (ok ? 58 : 0);
        if (k == g_rulep.at) fill_round(t, row, 10, kSel);
        text(t, iso(widen(r.name)), g.f_body, row.left + 14, row.top + 6, !ok ? kWarn : r.on ? kWhite : kMuted, tw);
        if (ok) {   // cut at the switch rather than shrunk: the page shows all of it
            const D2D1_RECT_F clip = {row.left + 14, row.top + 28, row.left + 14 + tw, row.bottom};
            t->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
            const std::wstring s = rule_line(r);
            text(t, s, g.f_small, clip.left, clip.top, kDim, std::fmax(tw, measure(s, g.f_small) + 2));
            t->PopAxisAlignedClip();
        }
        if (focused(ID_RULE_ROW, k)) ring(t, row, 10);
        region(row, ID_RULE_ROW, k);
        if (!ok) continue;
        D2D1_RECT_F sw = {row.right - 62, row.top + 2, row.right - 2, row.bottom - 2};
        draw_switch(t, sw.left + 7, (row.top + row.bottom) / 2 - 13, r.on);
        if (focused(ID_RULE_ON, k)) ring(t, sw, 10);
        region(sw, ID_RULE_ON, k);
    }
    const bool more = n > g_rulep.rows;
    const float by = card.bottom - 60;
    if (n < kRulesMax) rule_new_button(t, card.left + 16, by, card.right - card.left - 32 - (more ? 102 : 0), kGrid, kText);
    if (more) rule_scroll(t, card.right - 16 - 94, by + 2, 44, 0, g_rulep.top > 0, g_rulep.top + g_rulep.rows < n);
}

void draw_rules(ID2D1RenderTarget* t) {
    text(t, tr(S_nav_rules), g.f_title, 292, 24, kText, 400);
    if (g_rulep.list.empty()) {   // what a rule is, and the one thing to do next
        const D2D1_RECT_F card = {292, 84, kW - 32, 84 + 184};
        fill_round(t, card, 18, kCard);
        para(t, tr(S_rules_intro), g.f_body, card.left + 24, card.top + 22, card.right - card.left - 48, kText, 80);
        rule_new_button(t, card.left + 24, card.bottom - 72, 500, kOut, kBg);
        return;
    }
    draw_rule_list(t);
    const float x0 = 692, x1 = kW - 32, w = x1 - x0, bottom = kH - kFootH - 24;
    const Rule* r = rule_chosen();
    if (!r) return;
    const bool ok = r->wrong.empty();

    // its name, a click renames it; its switch and the bin
    float y = 84;
    D2D1_RECT_F head = {x0, y, x1, y + 52};
    fill_round(t, head, 14, kCard);
    const std::wstring name = iso(widen(r->name));
    const float most = w - 24 - 36 - 58 - 56;
    text(t, name, g.f_h2, x0 + 18, y + 14, ok ? kText : kWarn, most);
    if (ok) {
        const float nw = std::fmin(measure(name, g.f_h2), most);
        D2D1_RECT_F nb = {x0 + 6, y + 6, x0 + 18 + nw + 36, y + 46};
        pencil_icon(t, x0 + 18 + nw + 18, y + 26, 0.9f, kMuted);
        if (focused(ID_RULE_NAME)) ring(t, nb, 10);
        region(nb, ID_RULE_NAME);
        D2D1_RECT_F sw = {x1 - 118, y + 4, x1 - 58, y + 48};
        draw_switch(t, sw.left + 7, y + 13, r->on);
        if (focused(ID_RULE_ON, -1)) ring(t, sw, 10);
        region(sw, ID_RULE_ON, -1);   // the list has one of its own for each rule
    }
    D2D1_RECT_F bin = {x1 - 52, y + 4, x1 - 8, y + 48};
    bin_icon(t, (bin.left + bin.right) / 2, y + 26, 0.95f, kMuted);
    if (focused(ID_RULE_DELETE)) ring(t, bin, 10);
    region(bin, ID_RULE_DELETE);
    y += 58;

    if (!ok) {
        para(t, tr(S_rule_broken), g.f_body, x0 + 6, y + 4, w - 12, kWarn, 66);
        text(t, widen(r->wrong), g.f_path, x0 + 6, y + 78, kMuted, w - 12);
        const std::wstring s = tr(S_btn_open_cfg);
        draw_button(t, {x0, y + 110, x0 + std::fmin(measure(s, g.f_h2) + 44, w), y + 158}, s, false, ID_OPEN_CFG);
        return;
    }
    uint32_t c;
    const std::wstring state = rule_state(*r, c);
    para(t, state, g.f_small, x0 + 6, y, w - 12, c, 38);
    y += 42;

    // what starts it: the buttons, how, and whether games see them
    const bool always = r->mode == RULE_ALWAYS;
    const float ch = 38;
    float step = 44;
    struct Chip { std::wstring s; float x, y, w; };
    std::vector<Chip> chips;
    float cx = x0 + 12, cy = y + 34;
    auto place = [&](const std::wstring& s, float extra) {
        const float cw = std::fmin(measure(s, g.f_body) + extra, w - 24);
        if (cx + cw > x1 - 12 && cx > x0 + 12) { cx = x0 + 12; cy += step; }
        chips.push_back({s, cx, cy, cw});
        cx += cw + 24;
    };
    const bool several = r->when.size() > 1;
    for (const RuleTerm& k : r->when) place(rule_control_label(k, true), several ? 60.0f : 42.0f);
    const bool room = !always && (int)r->when.size() < kRuleWhenMax;
    if (room) place(L"+ " + tr(S_rule_add), 28);
    if (room && chips.back().x > x0 + 12) chips.back().x -= 16;   // its label has the + already
    const bool hides = !always && rule_can_hide(*r);
    // many buttons: closer rows, and the time next to the mode, so what games get still fits
    const int lines = (int)std::lround((cy - y - 34) / step) + 1;
    if (lines > 3) {
        for (Chip& p : chips) p.y = y + 34 + (p.y - y - 34) / step * 41;
        cy = y + 34 + (cy - y - 34) / step * 41;
        step = 41;
    }
    const bool beside = r->timed() && lines > 2, below = r->timed() && !beside;
    const float mode_y = always ? y + 34 : cy + step, hide_y = mode_y + 44 + (below ? 44 : 0);
    step = 44;
    const D2D1_RECT_F when = {x0, y, x1, hide_y - 4 + (hides ? 44 : 0) + 10};
    fill_round(t, when, 14, kCard);
    text(t, tr(S_rule_when), g.f_label, x0 + 16, y + 10, kMuted, w - 32);
    for (size_t k = 0; k < chips.size(); ++k) {
        const Chip& p = chips[k];
        D2D1_RECT_F b = {p.x, p.y, p.x + p.w, p.y + ch};
        if (k == r->when.size()) {
            stroke_round(t, b, 10, kGrid, 1.4f);
            text(t, p.s, g.f_body, b.left + 10, b.top + 9, kMuted, p.w - 20, DWRITE_TEXT_ALIGNMENT_CENTER);
            if (focused(ID_RULE_WHEN_ADD)) ring(t, b, 10);
            region(b, ID_RULE_WHEN_ADD);
            continue;
        }
        if (!several) { rule_choice(t, b, p.s, ID_RULE_WHEN, (int)k); continue; }
        if (k + 1 < r->when.size()) text(t, L"+", g.f_body, b.right, b.top + 9, kMuted, 24, DWRITE_TEXT_ALIGNMENT_CENTER);   // held together
        fill_round(t, b, 10, kWell);
        text(t, p.s, g.f_body, b.left + 12, b.top + 9, kText, p.w - 48);
        if (focused(ID_RULE_WHEN, (int)k)) ring(t, b, 10);
        region(b, ID_RULE_WHEN, (int)k);
        rule_cross(t, {b.right - 36, b.top + 2, b.right - 2, b.bottom - 2}, ID_RULE_WHEN_DEL, (int)k);
    }
    rule_choice(t, {x0 + 12, mode_y, beside ? x0 + 252 : x1 - 12, mode_y + 40}, rule_mode_label(r->mode, r->after_ms), ID_RULE_MODE, 0);
    if (r->timed()) {
        const std::wstring& s = tr(r->mode == RULE_TAP ? S_rule_within : S_rule_after);
        const float ty = below ? mode_y + 44 : mode_y;
        const float f = (float)(r->after_ms - kRuleSliderMin) / (kRuleSliderMax - kRuleSliderMin);
        draw_slider(t, {beside ? x0 + 256 : x0 + 10, ty, x1 - 12, ty + 40}, s, sub(tr(S_value_s), {{L"n", rule_seconds(r->after_ms)}}), true,
                    std::fmax(0.0f, std::fmin(1.0f, f)), ID_RULE_AFTER, 0, measure(s, g.f_body));
    }
    if (hides) {
        D2D1_RECT_F b = {x0 + 12, hide_y, x1 - 12, hide_y + 40};
        text(t, tr(S_rule_hide), g.f_body, b.left + 12, b.top + 10, r->hide ? kText : kMuted, w - 24 - 24 - 58);
        draw_switch(t, b.right - 53, b.top + 7, r->hide);
        if (focused(ID_RULE_HIDE)) ring(t, b, 10);
        region(b, ID_RULE_HIDE);
    }
    y = when.bottom + 10;

    // what games get: a row per control
    fill_round(t, {x0, y, x1, bottom}, 14, kCard);
    text(t, tr(S_read_games), g.f_label, x0 + 16, y + 14, kMuted, 200);
    float aw;
    rule_small_button(t, x1 - 12, y + 6, L"+ " + tr(S_rule_add), ID_RULE_DO_ADD, aw);
    const int n = (int)r->sets.size();
    g_rulep.do_rows = std::max(1, (int)((bottom - y - 48) / step));
    g_rulep.do_top = rule_first(g_rulep.do_top, n, g_rulep.do_rows);
    if (n > g_rulep.do_rows) rule_scroll(t, x1 - 12 - aw - 8 - 74, y + 6, 34, 2, g_rulep.do_top > 0, g_rulep.do_top + g_rulep.do_rows < n);
    for (int k = g_rulep.do_top; k < n && k < g_rulep.do_top + g_rulep.do_rows; ++k) {
        const RuleSet& s = r->sets[k];
        const float ry = y + 46 + (k - g_rulep.do_top) * step;
        const float right = x1 - 12 - (n > 1 ? 40 : 0);
        const bool op = s.from.device != RD_NONE || s.add;   // a number just is what games get
        rule_choice(t, {x0 + 12, ry, x0 + 202, ry + ch}, rule_control_label(rule_to(s), true, true), ID_RULE_TO, k);
        rule_choice(t, {x0 + 208, ry, right - (op ? 116 : 0), ry + ch}, rule_value_label(s), ID_RULE_FROM, k);
        if (op) {
            D2D1_RECT_F b = {right - 110, ry, right, ry + ch};
            fill_round(t, b, 10, kGrid);
            text(t, tr(s.add ? S_rule_also : S_rule_instead), g.f_small, b.left + 6, b.top + 10, kText, 98, DWRITE_TEXT_ALIGNMENT_CENTER);
            if (focused(ID_RULE_OP, k)) ring(t, b, 10);
            region(b, ID_RULE_OP, k);
        }
        if (n > 1) rule_cross(t, {right + 6, ry + 2, right + 40, ry + ch - 2}, ID_RULE_DO_DEL, k);
    }
}

// the wheel over the list or over what games get
void rules_wheel(float x, float, float step) {
    int& top = x < 682 ? g_rulep.top : g_rulep.do_top;
    top = std::max(0, top - (int)std::lround(step));   // the end is kept while drawing
}
