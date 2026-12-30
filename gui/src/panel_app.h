// panel_app.h
// Part of ancora_panel.h: the panel's state, focus regions and tooltips.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- log facts for diagnostics ----------------------------------------------------------
struct LogFacts {
    std::vector<std::wstring> lines;      // "hh:mm:ss  message", ancora lines only
    int tables = -1, generation = -1, replayed = -1;
    std::wstring gen_time, config_time;
};

// ---- app state ---------------------------------------------------------------------
struct TrailPoint { float x, y; uint64_t t; };
struct Trail { TrailPoint p[kTrail]; int head = 0, count = 0; };

enum Page { PAGE_STATUS, PAGE_TUNE, PAGE_DIAG, PAGE_MOUSE, PAGE_PAD, PAGE_GYRO, PAGE_RULES };   // in rail order; from the mouse stick on they are extra pages

struct App {
    HWND hwnd = nullptr;
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    ID2D1HwndRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* br = nullptr;
    ID2D1StrokeStyle* dash = nullptr;
    IDWriteTextFormat *f_title = nullptr, *f_logo = nullptr, *f_h2 = nullptr, *f_big = nullptr, *f_body = nullptr,
                      *f_small = nullptr, *f_label = nullptr, *f_mono = nullptr, *f_mono_big = nullptr, *f_nav = nullptr,
                      *f_path = nullptr,   // file paths: a Latin font, see make_formats
                      *f_note = nullptr, *f_note_cap = nullptr,   // release notes: English, left to right
                      *f_input = nullptr;  // text the user types (the profile name)
    float dpi = 96;

    Page page = PAGE_STATUS;
    Config cfg;
    FILETIME ini_time{};
    Trail trail[2];
    LogFacts log;
    std::wstring log_path;
    std::wstring status_note;       // short feedback such as "saved"
    uint64_t note_until = 0;
    bool steamvr = false, registered = false;
    int drag_hand = -1;             // a slider is being dragged: its hand (0 for the gamepad deadzone)
    int drag_id = 0;                // and its region id (is_slider)
    D2D1_RECT_F drag_track{};
    bool exiting = false, from_steamvr = false;
    NOTIFYICONDATAW nid{};

    // language
    std::vector<LangInfo> langs;    // available, sorted by code
    Lang en, lang;                  // English (for missing strings) and the current one
    std::wstring lang_setting;      // the ini value it was resolved from
    // settings profiles (ancora_config.h), as the file had them at the last read
    std::vector<std::string> profiles;
    std::string profile;            // the profile in use, "" = none
    bool profile_changed = false;   // the settings in use differ from it
    D2D1_RECT_F profile_button{};
    bool rtl = false;               // page laid out right to left
    bool mirror = false;            // the world transform is mirrored right now
    D2D1_RECT_F lang_button{};
    D2D1_RECT_F logo_box{};         // the rail's logo, 8 clicks show or hide the extra pages
    std::wstring key_esc = L"Esc", key_enter = L"Enter", key_tab = L"Tab";   // as the keyboard layout names them
};

App g;

// the current language's string, English when it has none
const std::wstring& tr(Str k) { return g.lang.s[k].empty() ? g.en.s[k] : g.lang.s[k]; }

// keep a value or a Latin name in its own left to right run inside right to left text,
// so "0.45", "%LOCALAPPDATA%\..." or "Quest3 (Left)" are not reordered. It uses the
// LRE/PDF embedding marks: DirectWrite on Windows 10/11 ignores the newer LRI/PDI isolates.
// The RLM before each value stops two values joined by ", " from merging into one
// run; none after it, so a unit such as "%" stays on the value's own side.
std::wstring iso(const std::wstring& v) {
    return g.rtl ? std::wstring(L"\x200f\x202a") + v + L"\x202c" : v;
}

// fills {name} placeholders; values are isolated, so they keep their own direction
std::wstring sub(const std::wstring& s, std::initializer_list<std::pair<const wchar_t*, std::wstring>> vals) {
    std::wstring out = s;
    for (auto& [name, v] : vals) {
        std::wstring ph = std::wstring(L"{") + name + L"}", put = iso(v);
        for (size_t p = out.find(ph); p != std::wstring::npos; p = out.find(ph, p + put.size()))
            out.replace(p, ph.size(), put);
    }
    return out;
}

void apply_language(const std::wstring& setting);

std::wstring num(double v, int decimals) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%.*f", decimals, v);
    return buf;
}

void note(const std::wstring& s) { g.status_note = s; g.note_until = GetTickCount64() + 2000; }

// opt-in trace for testing: set ANCORA_TRACE=1, lines go to %TEMP%\ancora_trace.log
void trace(const char* f, ...) {
    static int on = -1;
    if (on < 0) on = GetEnvironmentVariableA("ANCORA_TRACE", nullptr, 0) > 0;
    if (!on) return;
    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, "ancora_trace.log");
    FILE* fp = nullptr;
    if (fopen_s(&fp, path, "a") || !fp) return;
    va_list ap;
    va_start(ap, f);
    vfprintf(fp, f, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

// ---- focusable regions -------------------------------------------------------------------
enum Id { ID_NONE, ID_NAV_STATUS, ID_NAV_TUNE, ID_NAV_DIAG, ID_MASTER, ID_CORRECT, ID_GATE, ID_AVERAGE, ID_SLIDER, ID_CURVE,
          ID_TUNE_HAND, ID_TUNE_START, ID_TUNE_APPLY, ID_TUNE_RESET, ID_TUNE_EDGE, ID_TUNE_EDGE_APPLY,
          ID_TUNE_EDGE_CLEAR, ID_EDGE_ON, ID_TUNE_EDGE_FINISH, ID_TUNE_CENTER_CLEAR, ID_TUNE_REST_APPLY, ID_REST_TUNE, ID_COPY, ID_OPEN_CFG, ID_OPEN_LOG, ID_LANG,
          ID_RAIL_UPDATE, ID_CHECK_UPDATE, ID_UPD_CLOSE, ID_UPD_GROUP, ID_UPD_VER, ID_UPD_ALL, ID_UPD_SITE, ID_UPD_HELP,
          ID_UPD_WIDE, ID_UPD_CARD, ID_UPD_SKIP, ID_UPD_NOW, ID_UPD_MORE, ID_TOAST_OPEN, ID_TOAST_CLOSE, ID_CENTER_CHECK, ID_PROFILE,
          ID_SHEET_FIELD, ID_SHEET_CANCEL, ID_SHEET_OK, ID_NAV_MOUSE, ID_MOUSE_HAND, ID_MOUSE_PAD,
          ID_NAV_PAD, ID_PAD_HAND, ID_PAD_ROW, ID_PAD_LISTEN, ID_PAD_STICK, ID_PAD_DZ, ID_PAD_TAB, ID_PAD_MAP, ID_PAD_UNMAP, ID_ONE_CONTROLLER, ID_NAV_GYRO, ID_GYRO_HAND, ID_GYRO_PAD, ID_MIRROR, ID_TILT, ID_TILT_AUTO, ID_TILT_DEAD, ID_TILT_FULL,
          ID_TILT_LEARN, ID_TILT_LIMIT,
          ID_NAV_RULES, ID_RULE_ROW, ID_RULE_ON, ID_RULE_NEW, ID_RULE_SCROLL, ID_RULE_NAME, ID_RULE_DELETE, ID_RULE_MODE, ID_RULE_AFTER,
          ID_RULE_HIDE, ID_RULE_WHEN, ID_RULE_WHEN_DEL, ID_RULE_WHEN_ADD, ID_RULE_TO, ID_RULE_OP, ID_RULE_FROM, ID_RULE_DO_DEL, ID_RULE_DO_ADD, ID_PICK, ID_PICK_LISTEN };
struct Region { D2D1_RECT_F r; Id id; int hand; };
std::vector<Region> g_regions;     // rebuilt every frame, in focus order
Id g_focus = ID_NAV_STATUS;
int g_focus_hand = 0;
bool g_focus_visible = false;      // keyboard focus ring only after a key press

bool inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; }
bool focused(Id id, int hand = 0) { return g_focus_visible && g_focus == id && g_focus_hand == hand; }

// tooltips: a settings row registers its area and text while drawing; the tip
// shows after the mouse rests on the row for kTipDelayMs, or at once while the
// keyboard focus is on the row's control
struct Tip { D2D1_RECT_F r; Str s; Id id; int hand; float w; };   // w: box width, 0 = the row's
std::vector<Tip> g_tips;
const UINT kTimerTip = 3;
const uint64_t kTipDelayMs = 500;
int g_hover_key = -1;                // id * 2 + hand of the row under the mouse, -1 = none
uint64_t g_hover_since = 0;
bool g_tip_dismissed = false;        // a click hides the tip until the mouse moves to another row
bool g_mouse_tracked = false;        // WM_MOUSELEAVE requested
void tip(D2D1_RECT_F r, Str s, Id id, int hand, float w = 0) { g_tips.push_back({r, s, id, hand, w}); }
int tip_key(const Tip& t) { return (int)t.id * 2 + t.hand; }
void region(D2D1_RECT_F r, Id id, int hand = 0) { g_regions.push_back({r, id, hand}); }

// ---- text field ----------------------------------------------------------------------------
// One line of text the user types, with a caret and a selection. Positions are
// UTF-16 indexes; the caret never stops inside a surrogate pair or before a
// combining mark, a variation selector or a joiner. Drawn and fed keys in
// panel_profiles.h.
bool caret_stop(const std::wstring& s, int i) {
    if (i <= 0 || i >= (int)s.size()) return true;
    wchar_t c = s[i], before = s[i - 1];
    if (IS_LOW_SURROGATE(c) && IS_HIGH_SURROGATE(before)) return false;
    if (c == 0x200D || before == 0x200D || (c >= 0xFE00 && c <= 0xFE0F)) return false;
    WORD type = 0;
    return !(GetStringTypeW(CT_CTYPE3, &c, 1, &type) && (type & C3_NONSPACING));
}

int caret_step(const std::wstring& s, int i, int dir) {
    do i += dir; while (i > 0 && i < (int)s.size() && !caret_stop(s, i));
    return std::max(0, std::min((int)s.size(), i));
}

// characters as ancfg::profile_name_ok counts them: code points
int code_points(const std::wstring& s) {
    int n = 0;
    for (size_t i = 0; i < s.size(); ++i) n += !(i && IS_LOW_SURROGATE(s[i]) && IS_HIGH_SURROGATE(s[i - 1]));
    return n;
}

struct TextField {
    std::wstring text;
    int caret = 0, anchor = 0;   // the selection runs from anchor to caret
    int limit = 0;               // most characters (code points), 0 = no limit

    int lo() const { return std::min(caret, anchor); }
    int hi() const { return std::max(caret, anchor); }
    bool selected() const { return caret != anchor; }
    std::wstring selection() const { return text.substr(lo(), hi() - lo()); }
    void set(const std::wstring& s) { text = s; caret = anchor = (int)s.size(); }
    void select_all() { anchor = 0; caret = (int)text.size(); }
    // extend: Shift is down, the selection grows from its anchor
    void move_to(int i, bool extend) {
        caret = std::max(0, std::min((int)text.size(), i));
        if (!extend) anchor = caret;
    }
    // one character back (dir -1) or on (1); without Shift a selection collapses to that end
    void move(int dir, bool extend) {
        if (selected() && !extend) { caret = anchor = dir < 0 ? lo() : hi(); return; }
        move_to(caret_step(text, caret, dir), extend);
    }
    void erase_selection() {
        text.erase(lo(), hi() - lo());
        caret = anchor = lo();
    }
    // Backspace (dir -1) or Delete (1): the selection, else one character
    void erase(int dir) {
        if (selected()) { erase_selection(); return; }
        int j = caret_step(text, caret, dir), a = std::min(j, caret);
        text.erase(a, std::abs(j - caret));
        caret = anchor = a;
    }
    // typed or pasted text in place of the selection; control characters (line
    // breaks, tabs) are left out, and only as much goes in as the limit leaves room
    // for. false when nothing went in.
    bool insert(const std::wstring& s) {
        std::wstring add;
        for (wchar_t c : s)
            if (c >= 0x20 && c != 0x7F && !(c >= 0x80 && c < 0xA0) && c != 0x2028 && c != 0x2029) add += c;
        if (limit && add.size() > (size_t)limit * 2 + 2) add.resize((size_t)limit * 2 + 2);
        while (!add.empty()) {
            std::wstring t = text.substr(0, lo()) + add + text.substr(hi());
            if (!limit || code_points(t) <= limit) {
                int at = lo() + (int)add.size();
                text = t;
                caret = anchor = at;
                return true;
            }
            add.pop_back();
            if (!add.empty() && IS_HIGH_SURROGATE(add.back())) add.pop_back();
        }
        return false;
    }
};

// ---- sheets --------------------------------------------------------------------------------
// A small dialog over the dimmed panel, drawn like the rest of it (panel_profiles.h):
// the name of a new profile or of a rule, or the question before one is deleted. While a
// sheet is open it is the only thing that takes clicks, keys and focus.
enum SheetKind { SHEET_NONE, SHEET_NAME, SHEET_DELETE, SHEET_PICK };   // a pick is in panel_rules.h
struct Sheet {
    SheetKind kind = SHEET_NONE;
    bool rule = false;           // it is about a rule, not a profile
    Id back = ID_PROFILE;        // the button that opened it, focused again after it
    int back_hand = 0;
    std::string target;          // the profile or rule a delete sheet asks about, the rule a name sheet names
    TextField field;             // the name sheet's field
    bool tried = false;          // Save was pressed with a name that cannot be used
    bool drag = false;           // the mouse is selecting in the field
    uint64_t blink = 0;          // the caret's blink counts from here, so it shows after every key
    uint64_t last_click = 0;     // a second click soon after, on the same spot, selects all
    float last_click_x = 0;
    D2D1_RECT_F text_box{};      // the field's text area, unmirrored, for the mouse
    D2D1_RECT_F caret_box{};     // the caret as last drawn, unmirrored, where an IME composes
};
Sheet g_sheet;

// the caret shows in the first half of each blink period (always when blinking is off)
bool caret_on(uint64_t now) {
    UINT b = GetCaretBlinkTime();
    return b == 0 || b == INFINITE || ((now - g_sheet.blink) / b) % 2 == 0;
}

void sheet_open_rule_name(const std::string& name);
void sheet_open_rule_delete(const std::string& name);
void draw_sheet(ID2D1RenderTarget* t);
void sheet_ok();
void sheet_close();
