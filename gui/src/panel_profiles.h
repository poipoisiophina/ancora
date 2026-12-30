// panel_profiles.h
// Part of ancora_panel.h: settings profiles: the rail menu, the name and delete sheets, the command line.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- settings profiles ---------------------------------------------------------------------
// The rail button shows the profile in use; its menu loads a profile, saves the
// settings in use as a new profile or into the one in use, and deletes the one in
// use. Profiles live in ancora.ini (ancora_config.h), every change is one locked
// write, and the measured parts of a stick never change with a profile.

void profile_refresh() {
    std::string text;
    ancfg::read_file(g_ini, text);
    g.profiles = ancfg::profile_names(text);
    g.profile = ancfg::profile_active(text);
    g.profile_changed = !g.profile.empty() && !ancfg::profile_matches(text, g.profile);
    rules_refresh(text);
}

// a menu item that shows & as itself
std::wstring menu_text(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) { out += c; if (c == L'&') out += L'&'; }
    return out;
}

void profile_save(const std::string& name) {
    ensure_file();
    if (!committed(ancfg::profile_save_file(g_ini, name), L"", false)) return;
    reread_config();
    note(sub(tr(S_note_profile_saved), {{L"name", widen(name)}}));
}

void profile_load(const std::string& name) {
    ensure_file();
    bool found = false;
    bool ok = ancfg::profile_load_file(g_ini, name, &found);
    if (!committed(ok, L"", false)) return;
    reread_config();
    if (found) note(sub(tr(S_note_profile_loaded), {{L"name", widen(name)}}));
}

void profile_delete(const std::string& name) {
    if (!committed(ancfg::profile_delete_file(g_ini, name), L"", false)) return;
    reread_config();
    note(sub(tr(S_note_profile_deleted), {{L"name", widen(name)}}));
}

// ---- sheets: the name of a new profile, the question before a delete -----------------------
// Drawn over the dimmed panel like the update window: the mark and a title, the
// text, for a new profile the name field and the rule a name follows, then Cancel
// and the action at the end of the row. Esc cancels; Enter takes the focused button,
// and Save while typing. The delete sheet opens on Cancel, so Enter alone never deletes.

// an IME composes only while the name field is open, so the panel's own keys never
// start a composition anywhere else
void ime_allow(bool on) {
    if (g.hwnd) ImmAssociateContextEx(g.hwnd, nullptr, on ? IACE_DEFAULT : 0);
}

// the IME's composition at the caret in the field's font size, its candidates below
void ime_place() {
    if (g_sheet.kind != SHEET_NAME || !g.hwnd) return;
    HIMC imc = ImmGetContext(g.hwnd);
    if (!imc) return;
    float sc = ui_scale();
    const D2D1_RECT_F& c = g_sheet.caret_box;
    COMPOSITIONFORM cf{CFS_POINT, {(LONG)(c.left * sc), (LONG)(c.top * sc)}, {}};
    ImmSetCompositionWindow(imc, &cf);
    CANDIDATEFORM cand{0, CFS_CANDIDATEPOS, {(LONG)(c.left * sc), (LONG)((c.bottom + 4) * sc)}, {}};
    ImmSetCandidateWindow(imc, &cand);
    LOGFONTW lf{};
    lf.lfHeight = -(LONG)std::lround(g.f_input->GetFontSize() * sc);
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy_s(lf.lfFaceName, g.lang.info.font.empty() ? L"Segoe UI" : g.lang.info.font.c_str(), _TRUNCATE);
    ImmSetCompositionFontW(imc, &lf);
    ImmReleaseContext(g.hwnd, imc);
}

void sheet_open_name() {
    g_sheet = Sheet{};
    g_sheet.kind = SHEET_NAME;
    g_sheet.field.limit = ancfg::kProfileNameMax;
    g_sheet.blink = GetTickCount64();
    g_focus = ID_SHEET_FIELD;
    g_focus_hand = 0;
    ime_allow(true);
}

void sheet_open_delete(const std::string& name) {
    g_sheet = Sheet{};
    g_sheet.kind = SHEET_DELETE;
    g_sheet.target = name;
    g_focus = ID_SHEET_CANCEL;
    g_focus_hand = 0;
}

// the same sheets for a rule (panel_rules.h): another name, or the question before it goes
void sheet_open_rule_name(const std::string& name) {
    Id back = g_focus;
    sheet_open_name();
    g_sheet.rule = true;
    g_sheet.back = back;
    g_sheet.target = name;
    g_sheet.field.set(widen(name));
    g_sheet.field.select_all();
}

void sheet_open_rule_delete(const std::string& name) {
    Id back = g_focus;
    sheet_open_delete(name);
    g_sheet.rule = true;
    g_sheet.back = back;
}

void sheet_close() {
    if (!g_sheet.kind) return;
    if (g_sheet.drag) ReleaseCapture();
    Id back = g_sheet.back;
    int back_hand = g_sheet.back_hand;
    g_sheet = Sheet{};
    ime_allow(false);
    g_focus = back;   // on the button that opened it
    g_focus_hand = back_hand;
}

// the typed name as it is saved: without spaces at either end
std::string sheet_name() { return ancfg::trim(ancfg::utf8(g_sheet.field.text)); }

// Save or Delete; a name that cannot be used keeps the sheet open, its rule in warning colour
void sheet_ok() {
    if (g_sheet.kind == SHEET_DELETE) {
        std::string n = g_sheet.target;
        bool rule = g_sheet.rule;
        sheet_close();
        if (rule) rule_remove(n);
        else profile_delete(n);
    } else if (g_sheet.kind == SHEET_NAME) {
        std::string n = sheet_name();
        if (!ancfg::profile_name_ok(n)) {
            g_sheet.tried = true;
            g_focus = ID_SHEET_FIELD;
            return;
        }
        std::string old = g_sheet.target;
        bool rule = g_sheet.rule;
        sheet_close();
        if (rule) rule_rename(old, n);
        else profile_save(n);
    }
}

// a key while a sheet is open; false leaves it to the panel (Tab, the arrows between buttons)
bool sheet_key(WPARAM k) {
    if (!g_sheet.kind) return false;
    if (k == VK_ESCAPE && g_listen.pick.on) { pick_listen_stop(); return true; }
    if (k == VK_ESCAPE) { sheet_close(); return true; }
    if (k == VK_RETURN && (g_focus == ID_PICK || g_focus == ID_PICK_LISTEN)) return false;   // taken like a click
    if (k == VK_RETURN) {
        if (g_focus == ID_SHEET_OK || (g_focus == ID_SHEET_FIELD && g_sheet.kind == SHEET_NAME)) sheet_ok();
        else sheet_close();
        return true;
    }
    if (g_sheet.kind != SHEET_NAME || g_focus != ID_SHEET_FIELD || k == VK_TAB) return false;
    TextField& f = g_sheet.field;
    bool shift = g_sys.key_down(VK_SHIFT), ctrl = g_sys.key_down(VK_CONTROL);
    switch (k) {
    case VK_LEFT:
    case VK_RIGHT: f.move((k == VK_RIGHT) != g.rtl ? 1 : -1, shift); break;   // on screen, in either direction
    case VK_HOME: f.move_to(0, shift); break;
    case VK_END: f.move_to((int)f.text.size(), shift); break;
    case VK_BACK: f.erase(-1); break;
    case VK_DELETE:
        if (shift && f.selected()) { clipboard_put(f.selection()); f.erase_selection(); }
        else f.erase(1);
        break;
    case VK_INSERT:
        if (ctrl) clipboard_put(f.selection());
        else if (shift) f.insert(clipboard_text());
        break;
    case 'A': if (ctrl) f.select_all(); break;
    case 'C': if (ctrl) clipboard_put(f.selection()); break;
    case 'X': if (ctrl && clipboard_put(f.selection())) f.erase_selection(); break;
    case 'V': if (ctrl) f.insert(clipboard_text()); break;
    default: break;   // characters come as WM_CHAR, also from an IME
    }
    g_sheet.blink = GetTickCount64();
    return true;
}

// a typed character (WM_CHAR); control characters such as Enter and Tab are keys
bool sheet_char(wchar_t c) {
    if (g_sheet.kind != SHEET_NAME || g_focus != ID_SHEET_FIELD || c < 0x20 || c == 0x7F) return false;
    g_sheet.field.insert(std::wstring(1, c));
    g_sheet.blink = GetTickCount64();
    return true;
}

// the field's text laid out in the language's direction, centred in a box w by h,
// shrunk like text() when a wide name does not fit
IDWriteTextLayout* field_layout(float w, float h) {
    const std::wstring& s = g_sheet.field.text;
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), g.f_input, w, h, &lay))) return nullptr;
    lay->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    if (!s.empty() && m.widthIncludingTrailingWhitespace > w)
        lay->SetFontSize(g.f_input->GetFontSize() * std::fmax(0.6f, w / m.widthIncludingTrailingWhitespace),
                         {0, (UINT32)s.size()});
    return lay;
}

// the text position under x (unmirrored), on the layout the field was drawn with
int field_hit(float x) {
    const D2D1_RECT_F& b = g_sheet.text_box;
    IDWriteTextLayout* lay = field_layout(b.right - b.left, b.bottom - b.top);
    if (!lay) return g_sheet.field.caret;
    BOOL trailing = FALSE, in = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    lay->HitTestPoint(x - b.left, (b.bottom - b.top) / 2, &trailing, &in, &m);
    lay->Release();
    return (int)m.textPosition + (trailing ? (int)m.length : 0);
}

// a press in the field: the caret to the spot (Shift selects up to it), a second
// press on the same spot selects all. true when a drag selection starts.
bool field_press(float x, bool shift) {
    TextField& f = g_sheet.field;
    uint64_t now = GetTickCount64();
    bool twice = now - g_sheet.last_click <= GetDoubleClickTime() && std::fabs(x - g_sheet.last_click_x) < 4;
    g_sheet.last_click = twice ? 0 : now;
    g_sheet.last_click_x = x;
    g_sheet.blink = now;
    if (twice) { f.select_all(); return false; }
    f.move_to(field_hit(x), shift);
    g_sheet.drag = true;
    return true;
}

void field_drag(float x) {
    g_sheet.field.move_to(field_hit(x), true);
    g_sheet.blink = GetTickCount64();
}

void draw_field(ID2D1RenderTarget* t, D2D1_RECT_F f) {
    const TextField& fd = g_sheet.field;
    bool focus = g_focus == ID_SHEET_FIELD;
    fill_round(t, f, 10, kBg);
    stroke_round(t, f, 10, focus ? kOut : kGrid, focus ? 1.5f : 1.0f);
    region(f, ID_SHEET_FIELD);
    // the text, the selection and the caret unmirrored: the layout reads in the language's own direction
    D2D1_RECT_F b = {f.left + 16, f.top + 2, f.right - 16, f.bottom - 2};
    if (g.mirror) b = {kW - b.right, b.top, kW - b.left, b.bottom};
    g_sheet.text_box = b;
    IDWriteTextLayout* lay = field_layout(b.right - b.left, b.bottom - b.top);
    if (!lay) return;
    if (g.mirror) t->SetTransform(D2D1::Matrix3x2F::Identity());
    t->PushAxisAlignedClip({b.left - 2, b.top, b.right + 2, b.bottom}, D2D1_ANTIALIAS_MODE_ALIASED);
    if (focus && fd.selected()) {
        DWRITE_HIT_TEST_METRICS hm[16];
        UINT32 n = 0;
        if (SUCCEEDED(lay->HitTestTextRange(fd.lo(), fd.hi() - fd.lo(), b.left, b.top, hm, 16, &n)))
            for (UINT32 k = 0; k < n; ++k)
                fill_round(t, {hm[k].left, hm[k].top, hm[k].left + hm[k].width, hm[k].top + hm[k].height}, 3, kOut, 0.30f);
    }
    g.br->SetColor(rgb(kText));
    t->DrawTextLayout(D2D1::Point2F(b.left, b.top), lay, g.br);
    FLOAT cx = 0, cy = 0;
    DWRITE_HIT_TEST_METRICS cm{};
    lay->HitTestTextPosition(fd.caret, FALSE, &cx, &cy, &cm);
    g_sheet.caret_box = {b.left + cx, b.top + cy, b.left + cx + 1, b.top + cy + cm.height};
    if (focus && caret_on(GetTickCount64()))
        line(t, b.left + cx, b.top + cy, b.left + cx, b.top + cy + cm.height, kText, 1.5f);
    t->PopAxisAlignedClip();
    if (g.mirror) t->SetTransform(kMirror);
    lay->Release();
}

// a waste bin, centred on x,y
void bin_icon(ID2D1RenderTarget* t, float x, float y, float s, uint32_t c) {
    line(t, x - 8 * s, y - 6 * s, x + 8 * s, y - 6 * s, c, 1.5f * s);
    stroke_round(t, {x - 3 * s, y - 9 * s, x + 3 * s, y - 6 * s}, s, c, 1.3f * s);
    D2D1_POINT_2F p[4] = {{x - 6 * s, y - 6 * s}, {x - 5 * s, y + 8 * s}, {x + 5 * s, y + 8 * s}, {x + 6 * s, y - 6 * s}};
    path_lines(t, p, 4, false, c, 1.5f * s);
    line(t, x - 2 * s, y - 2.5f * s, x - 1.7f * s, y + 4.5f * s, c, 1.3f * s);
    line(t, x + 2 * s, y - 2.5f * s, x + 1.7f * s, y + 4.5f * s, c, 1.3f * s);
}

// the buttons of a sheet: the panel's button shape, in the given colours
void sheet_button(ID2D1RenderTarget* t, D2D1_RECT_F r, const std::wstring& s, uint32_t fill, uint32_t fg, Id id) {
    fill_round(t, r, 12, fill);
    text(t, s, g.f_h2, r.left + 12, r.top + (r.bottom - r.top - 24) / 2, fg, r.right - r.left - 24,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    if (focused(id)) ring(t, r, 12);
    region(r, id);
}

void draw_sheet(ID2D1RenderTarget* t) {
    if (!g_sheet.kind) return;
    g_regions.clear();   // modal: the panel below takes no clicks, focus or tips
    g_tips.clear();
    g.br->SetColor(rgb(0x000000, 0.62f));
    t->FillRectangle(D2D1::RectF(0, 0, kW, kH), g.br);
    if (g_sheet.kind == SHEET_PICK) { draw_pick(t); return; }
    bool naming = g_sheet.kind == SHEET_NAME;
    std::wstring who = widen(g_sheet.target);
    const bool rule = g_sheet.rule;
    std::wstring title = naming ? tr(rule ? S_rule_rename : S_profile_name_title) : sub(tr(S_profile_delete), {{L"name", who}});
    std::wstring body = naming ? (rule ? std::wstring() : tr(S_profile_name_prompt)) : sub(tr(rule ? S_rule_delete_ask : S_profile_delete_ask), {{L"name", who}});
    const float w = naming ? 640.0f : 560.0f, pad = 28, iw = w - 2 * pad, bh = 46;
    float body_h = body.empty() ? -16.0f : para_h(body, g.f_body, iw);   // none: the field right under the title
    float h = 24 + 44 + 16 + body_h + (naming ? 18 + 48 + 8 + 18 : 0.0f) + 26 + bh + 24;
    float x0 = (kW - w) / 2, y0 = std::fmax(16.0f, (kH - h) / 2);
    D2D1_RECT_F d = {x0, y0, x0 + w, y0 + h};
    fill_round(t, d, 14, 0x141C25);
    stroke_round(t, d, 14, kGrid);

    // the mark and the title
    float y = y0 + 24;
    D2D1_RECT_F ic = {x0 + pad, y, x0 + pad + 44, y + 44};
    fill_round(t, ic, 12, 0x0B0F14);
    if (naming && rule) pencil_icon(t, ic.left + 22, ic.top + 22, 1.3f, kOut);
    else if (naming) cards_icon(t, ic.left + 22, ic.top + 22, 1.3f, kOut);
    else bin_icon(t, ic.left + 22, ic.top + 22, 1.15f, kRaw);
    text(t, title, g.f_logo, ic.right + 16, y + 7, kText, iw - 60);
    y += 44 + 16;
    para(t, body, g.f_body, x0 + pad, y, iw, kMuted);
    y += body_h;

    // the name field and the rule a name follows, in warning colour once the name breaks it
    std::string name = naming ? sheet_name() : "";
    bool usable = !naming || ancfg::profile_name_ok(name);
    if (naming) {
        y += 18;
        draw_field(t, {x0 + pad, y, x0 + w - pad, y + 48});
        y += 48 + 8;
        bool warn = !usable && (g_sheet.tried || !name.empty());
        text(t, tr(S_profile_name_bad), g.f_small, x0 + pad + 4, y, warn ? kWarn : kDim, iw - 8);
        y += 18;
    }
    y += 26;

    // Cancel, then the action; a name already in the list says it replaces that profile
    std::wstring act = sub(tr(S_profile_delete), {{L"name", who}});
    if (naming) {
        act = tr(S_btn_save);
        for (auto& p : g.profiles)
            if (!rule && ancfg::same_name(p, name)) act = sub(tr(S_profile_save), {{L"name", widen(p)}});
    }
    std::wstring cancel = tr(S_btn_cancel);
    float cw = std::fmin(std::fmax(120.0f, measure(cancel, g.f_h2) + 44), iw / 2 - 5);
    float aw = std::fmin(std::fmax(120.0f, measure(act, g.f_h2) + 44), iw - cw - 10);
    float x1 = x0 + w - pad;
    sheet_button(t, {x1 - aw - 10 - cw, y, x1 - aw - 10, y + bh}, cancel, kSel, kText, ID_SHEET_CANCEL);
    sheet_button(t, {x1 - aw, y, x1, y + bh}, act, !naming ? kRaw : usable ? kOut : kSel, usable ? kBg : kDim, ID_SHEET_OK);
}

// the menu under the rail button: every profile (the one in use checked), then save
// as new, save into the one in use (when the settings differ from it), delete it
void profile_menu() {
    profile_refresh();
    HMENU menu = CreatePopupMenu();
    UINT mf = MF_STRING | (g.rtl ? MFT_RIGHTORDER | MFT_RIGHTJUSTIFY : 0);
    for (size_t i = 0; i < g.profiles.size(); ++i) {
        bool cur = ancfg::same_name(g.profiles[i], g.profile);
        std::wstring label = widen(g.profiles[i]);
        if (cur && g.profile_changed) label = sub(tr(S_profile_changed), {{L"name", label}});
        AppendMenuW(menu, mf | (cur ? MF_CHECKED : 0), 1000 + (UINT)i, menu_text(label).c_str());
    }
    if (!g.profiles.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, mf, 1, menu_text(tr(S_profile_save_new)).c_str());
    if (!g.profile.empty()) {
        std::wstring n = widen(g.profile);
        AppendMenuW(menu, mf | (g.profile_changed ? 0 : MF_GRAYED), 2, menu_text(sub(tr(S_profile_save), {{L"name", n}})).c_str());
        AppendMenuW(menu, mf, 3, menu_text(sub(tr(S_profile_delete), {{L"name", n}})).c_str());
    }
    // open above the button, like the language menu
    float sc = ui_scale();
    float edge = g.rtl ? kW - g.profile_button.left : g.profile_button.left;
    POINT pt = {(LONG)(edge * sc), (LONG)(g.profile_button.top * sc)};
    ClientToScreen(g.hwnd, &pt);
    UINT flags = TPM_RETURNCMD | TPM_BOTTOMALIGN | (g.rtl ? TPM_RIGHTALIGN | TPM_LAYOUTRTL : TPM_LEFTALIGN);
    int cmd = TrackPopupMenu(menu, flags, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    std::vector<std::string> names = g.profiles;
    std::string active = g.profile;
    if (cmd >= 1000 && cmd - 1000 < (int)names.size()) profile_load(names[cmd - 1000]);
    else if (cmd == 1) sheet_open_name();
    else if (cmd == 2) profile_save(active);
    else if (cmd == 3) sheet_open_delete(active);
    redraw();
}

// ancora.exe --profile-load / --profile-save / --profile-delete <name>, --profiles:
// the same changes from a script or a shortcut, for example one per game
int profile_command(const std::wstring& op, const std::string& name, const std::wstring& ini) {
    if (op == L"--profiles") {
        std::string text;
        ancfg::read_file(ini, text);
        std::string active = ancfg::profile_active(text);
        for (auto& n : ancfg::profile_names(text))
            svr::say(widen(n) + (ancfg::same_name(n, active) ? L" (in use)" : L""));
        return 0;
    }
    if (!ancfg::profile_name_ok(name)) { svr::say(L"not a profile name: " + widen(name)); return 1; }
    if (op == L"--profile-save") {
        bool ok = ancfg::profile_save_file(ini, name);
        svr::say(ok ? L"saved " + widen(name) : L"cannot write " + ini);
        return ok ? 0 : 1;
    }
    if (op == L"--profile-delete") {
        bool ok = ancfg::profile_delete_file(ini, name);
        svr::say(ok ? L"deleted " + widen(name) : L"cannot write " + ini);
        return ok ? 0 : 1;
    }
    bool found = false;
    bool ok = ancfg::profile_load_file(ini, name, &found);
    svr::say(!ok ? L"cannot write " + ini : found ? L"loaded " + widen(name) : L"no profile " + widen(name));
    return ok && found ? 0 : 1;
}
