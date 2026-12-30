// panel_draw.h
// Part of ancora_panel.h: drawing helpers, the left rail and the footer.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- drawing helpers -----------------------------------------------------------------
// ui text uses the language's font and direction; mono is for numbers and log
// lines and always reads left to right
IDWriteTextFormat* make_format(float size, DWRITE_FONT_WEIGHT w, bool mono = false, const wchar_t* font = nullptr) {
    IDWriteTextFormat* f = nullptr;
    const wchar_t* locale = lang_code_ok(g.lang.info.code) && g.lang.info.code.rfind(L"qps-", 0) != 0
                                ? g.lang.info.code.c_str() : L"en-us";
    if (!font) font = mono ? L"Consolas" : g.lang.info.font.c_str();
    g.dw->CreateTextFormat(font, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                           DWRITE_FONT_STRETCH_NORMAL, size, locale, &f);
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetReadingDirection(g.rtl && !mono ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
    return f;
}

bool mono_format(IDWriteTextFormat* f) { return f == g.f_mono || f == g.f_mono_big; }

const D2D1_MATRIX_3X2_F kMirror = {-1, 0, 0, 1, kW, 0};

// draws a layout at layout position x (left edge of a box w wide); in a mirrored
// page the box moves to its mirror image and the text is drawn unmirrored there
void draw_layout(ID2D1RenderTarget* t, IDWriteTextLayout* lay, float x, float y, float w) {
    if (g.mirror) {
        t->SetTransform(D2D1::Matrix3x2F::Identity());
        t->DrawTextLayout(D2D1::Point2F(kW - x - w, y), lay, g.br);
        t->SetTransform(kMirror);
    } else {
        t->DrawTextLayout(D2D1::Point2F(x, y), lay, g.br);
    }
}

// one line of text; w is the space it may use: text wider than that shrinks to
// fit, down to 75 %, and what still does not fit goes to g_sys.overflow
void text(ID2D1RenderTarget* t, const std::wstring& s, IDWriteTextFormat* f, float x, float y, uint32_t c,
          float w = 800, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, w, 60, &lay))) return;
    // left to right text in a mirrored page keeps to the mirrored side of its box
    if (g.mirror && mono_format(f) && al != DWRITE_TEXT_ALIGNMENT_CENTER)
        al = al == DWRITE_TEXT_ALIGNMENT_LEADING ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING;
    lay->SetTextAlignment(al);
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    float dy = 0;
    if (m.widthIncludingTrailingWhitespace > w + 0.5f) {
        float size = f->GetFontSize(), k = std::fmax(0.75f, w / m.widthIncludingTrailingWhitespace);
        lay->SetFontSize(size * k, {0, (UINT32)s.size()});
        dy = size * (1 - k) * 0.6f;   // keep the shrunk line on the same middle
        if (k <= 0.75f) {
            lay->GetMetrics(&m);
            if (m.widthIncludingTrailingWhitespace > w + 0.5f && g_sys.overflow) g_sys.overflow(s, m.widthIncludingTrailingWhitespace, w);
        }
    }
    g.br->SetColor(rgb(c));
    draw_layout(t, lay, x, y + dy, w);
    lay->Release();
}

// wrapped paragraph inside width w and, when given, height h (it shrinks to fit that)
void para(ID2D1RenderTarget* t, const std::wstring& s, IDWriteTextFormat* f, float x, float y, float w, uint32_t c,
          float h = 0, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, w, 400, &lay))) return;
    lay->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    lay->SetTextAlignment(al);
    if (h > 0) {
        DWRITE_TEXT_METRICS m{};
        float size = f->GetFontSize();
        for (float k = 1.0f; ; k -= 0.05f) {
            lay->GetMetrics(&m);
            if (m.height <= h + 0.5f) break;
            if (k < 0.8f) { if (g_sys.overflow) g_sys.overflow(s, m.height, h); break; }
            lay->SetFontSize(size * (k - 0.05f), {0, (UINT32)s.size()});
        }
    }
    g.br->SetColor(rgb(c));
    draw_layout(t, lay, x, y, w);
    lay->Release();
}

// stick plots show physical directions, so they never mirror: physical(cx) returns
// where the plot centre goes and drops the mirror until unphysical()
float physical(ID2D1RenderTarget* t, float cx) {
    if (!g.mirror) return cx;
    g.mirror = false;
    t->SetTransform(D2D1::Matrix3x2F::Identity());
    return kW - cx;
}

void unphysical(ID2D1RenderTarget* t) {
    if (!g.rtl) return;
    g.mirror = true;
    t->SetTransform(kMirror);
}

float measure(const std::wstring& s, IDWriteTextFormat* f) {
    IDWriteTextLayout* lay = nullptr;
    g.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 2000, 60, &lay);
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    lay->Release();
    return m.width;
}

void fill_round(ID2D1RenderTarget* t, D2D1_RECT_F r, float rad, uint32_t c, float a = 1.0f) {
    g.br->SetColor(rgb(c, a));
    t->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g.br);
}

void stroke_round(ID2D1RenderTarget* t, D2D1_RECT_F r, float rad, uint32_t c, float w = 1, float a = 1.0f) {
    g.br->SetColor(rgb(c, a));
    t->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g.br, w);
}

// white focus ring, the SteamOS style selection cue
void ring(ID2D1RenderTarget* t, D2D1_RECT_F r, float rad) {
    stroke_round(t, D2D1::RectF(r.left - 3, r.top - 3, r.right + 3, r.bottom + 3), rad + 3, kWhite, 2);
}

void circle(ID2D1RenderTarget* t, float x, float y, float r, uint32_t c, float a = 1.0f, bool fill = true, float w = 1,
            ID2D1StrokeStyle* style = nullptr) {
    g.br->SetColor(rgb(c, a));
    D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(x, y), r, r);
    if (fill) t->FillEllipse(e, g.br); else t->DrawEllipse(e, g.br, w, style);
}

void line(ID2D1RenderTarget* t, float x0, float y0, float x1, float y1, uint32_t c, float w = 1, float a = 1.0f) {
    g.br->SetColor(rgb(c, a));
    t->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), g.br, w);
}

// weight thickens the strokes for small sizes such as the 16 px icon
void draw_mark(ID2D1RenderTarget* t, float cx, float cy, float r, float weight = 1.0f) {
    circle(t, cx, cy, r, 0x26303C, 1, false, 1.5f * weight);
    float w = r * 0.11f * weight;
    circle(t, cx, cy - r * 0.52f, r * 0.14f, kBrass, 1, false, w);
    line(t, cx, cy - r * 0.38f, cx, cy + r * 0.55f, kBrass, w);
    line(t, cx - r * 0.3f, cy - r * 0.18f, cx + r * 0.3f, cy - r * 0.18f, kBrass, w);
    ID2D1PathGeometry* path = nullptr;
    g.d2d->CreatePathGeometry(&path);
    ID2D1GeometrySink* sink = nullptr;
    path->Open(&sink);
    sink->BeginFigure(D2D1::Point2F(cx - r * 0.52f, cy + r * 0.12f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(cx - r * 0.45f, cy + r * 0.62f),
                                                          D2D1::Point2F(cx, cy + r * 0.62f)));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(cx + r * 0.45f, cy + r * 0.62f),
                                                          D2D1::Point2F(cx + r * 0.52f, cy + r * 0.12f)));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    g.br->SetColor(rgb(kBrass));
    t->DrawGeometry(path, g.br, w);
    sink->Release();
    path->Release();
}

void draw_switch(ID2D1RenderTarget* t, float x, float y, bool on, uint32_t on_color = kOut) {
    D2D1_RECT_F r = {x, y, x + 46, y + 26};
    fill_round(t, r, 13, on ? on_color : kGrid);
    circle(t, on ? x + 33 : x + 13, y + 13, 10, on ? kBg : kDim);
}

// fill: a colour of its own (dark text on it), else green when primary, card when not
void draw_button(ID2D1RenderTarget* t, D2D1_RECT_F r, const std::wstring& s, bool primary, Id id, int hand = 0,
                 uint32_t fill = 0, IDWriteTextFormat* f = nullptr) {
    bool solid = primary || fill;
    if (!f) f = g.f_h2;
    float lh = f == g.f_h2 ? 24.0f : 20.0f;   // line height of the label, to centre it
    fill_round(t, r, 12, fill ? fill : primary ? kOut : kCard);
    text(t, s, f, r.left + 12, r.top + (r.bottom - r.top - lh) / 2, solid ? kBg : kText, r.right - r.left - 24,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    if (focused(id, hand)) ring(t, r, 12);
    region(r, id, hand);
}

std::wstring fmt2(const wchar_t* f, double a, double b) {
    wchar_t buf[64];
    swprintf(buf, 64, f, a, b);
    return buf;
}

std::wstring fmt1(const wchar_t* f, double a) {
    wchar_t buf[96];
    swprintf(buf, 96, f, a);
    return buf;
}

// polar target: rings, crosshair, optional deadzone ring
void draw_target(ID2D1RenderTarget* t, float cx, float cy, float R, float dz, bool dashed_dz) {
    for (int k = 1; k <= 3; ++k) circle(t, cx, cy, R * k / 3, kGrid, 1, false, 1);
    line(t, cx - R, cy, cx + R, cy, kGrid);
    line(t, cx, cy - R, cx, cy + R, kGrid);
    if (dz > 0) {
        circle(t, cx, cy, R * dz, kOut, 0.07f);
        circle(t, cx, cy, R * dz, kOut, 0.8f, false, dashed_dz ? 2.0f : 1.0f, dashed_dz ? g.dash : nullptr);
    }
}

// from the center point to the rim along (ux, uy), as center_map scales that direction
float rim_span(const CenterOffset& c, float ux, float uy) {
    if (!c.on) return 1.0f;
    float b = c.x * ux + c.y * uy;
    return -b + std::sqrt(b * b - (c.x * c.x + c.y * c.y) + 1.0f);
}

// raw stick space: the point r of the way from the center point to the rim at angle a
D2D1_POINT_2F from_center(const CenterOffset& c, float cx, float cy, float R, float a, float r) {
    float ux = std::cos(a), uy = std::sin(a), m = r * rim_span(c, ux, uy);
    return {cx + ((c.on ? c.x : 0.0f) + ux * m) * R, cy - ((c.on ? c.y : 0.0f) + uy * m) * R};
}

// edge stretch outline: how far the stick reaches in each direction from its center point
// directions that were not measured are a gap in the outline, with the dim marks on
// the rim that the measurement shows where the stick has not been; a dim line from each
// end of a gap to the center point closes the area the stick covers
void draw_edge(ID2D1RenderTarget* t, float cx, float cy, float R, const EdgeReach& e, const CenterOffset& c, float w, float a) {
    const int per = 3, n = kEdgeSectors * per;   // line segments per direction
    const D2D1_POINT_2F mid = from_center(c, cx, cy, R, 0, 0);
    D2D1_POINT_2F p = mid;
    for (int k = 0; k <= n; ++k) {
        float ang = k * 2 * 3.14159265f / n;
        D2D1_POINT_2F q = from_center(c, cx, cy, R, ang, edge_reach(e, std::cos(ang), std::sin(ang)));
        int d = k / per % kEdgeSectors;
        if (k % per == 0 && k < n) {
            if (!e.measured(d)) {
                D2D1_POINT_2F rim = from_center(c, cx, cy, R, ang, 1);
                circle(t, rim.x, rim.y, 2.5f, kDim, 0.8f);
            } else if (!e.measured((d + 1) % kEdgeSectors) || !e.measured((d + kEdgeSectors - 1) % kEdgeSectors)) {
                line(t, mid.x, mid.y, q.x, q.y, kBrass, w, a * 0.5f);
            }
        }
        int from = k ? (k - 1) / per : 0;           // this segment lies between from and from + 1
        if (k && e.measured(from) && e.measured((from + 1) % kEdgeSectors)) line(t, p.x, p.y, q.x, q.y, kBrass, w, a);
        p = q;
    }
}

// center offset: a small cross where the stick rests, which games read as 0,0
void draw_center(ID2D1RenderTarget* t, float cx, float cy, float R, const CenterOffset& c) {
    float x = cx + c.x * R, y = cy - c.y * R;
    line(t, x - 6, y, x + 6, y, kOut, 2);
    line(t, x, y - 6, x, y + 6, kOut, 2);
}

// where the stick settles during play, when that is away from its center: a
// brass ring with a cross, the point the Tune page offers as the new center
void draw_rest(ID2D1RenderTarget* t, float cx, float cy, float R, float x, float y) {
    float px = cx + x * R, py = cy - y * R;
    circle(t, px, py, 7, kBrass, 1, false, 1.6f);
    line(t, px - 4, py, px + 4, py, kBrass, 1.6f);
    line(t, px, py - 4, px, py + 4, kBrass, 1.6f);
}

// deadzone outline in raw stick space: dz times its share per direction, around
// the rest point when the stick is centered (each direction scaled the way
// center_map scales it, so the outline is where the stick really starts to move)
void draw_deadzone(ID2D1RenderTarget* t, float cx, float cy, float R, float dz, const DeadzoneShape& shape,
                   const CenterOffset& center, bool dashed) {
    if (!(dz > 0)) return;
    if (!shape.on && !center.on) {
        circle(t, cx, cy, R * dz, kOut, 0.07f);
        circle(t, cx, cy, R * dz, kOut, 0.8f, false, dashed ? 2.0f : 1.0f, dashed ? g.dash : nullptr);
        return;
    }
    const int n = 96;
    D2D1_POINT_2F p = {};
    for (int k = 0; k <= n; ++k) {
        float a = k * 2 * 3.14159265f / n, ux = std::cos(a), uy = std::sin(a);
        D2D1_POINT_2F q = from_center(center, cx, cy, R, a, dz * dz_shape_at(shape, ux, uy));
        if (k) line(t, p.x, p.y, q.x, q.y, kOut, dashed ? 2.0f : 1.4f, 0.8f);
        p = q;
    }
}

// ---- navigation and footer ---------------------------------------------------------------
void nav_icon(ID2D1RenderTarget* t, int which, float x, float y, uint32_t c) {
    if (which == 0) {            // status: ring with a dot
        circle(t, x + 11, y + 11, 8.5f, c, 1, false, 1.8f);
        circle(t, x + 11, y + 11, 3, c);
    } else if (which == 1) {     // tune: two sliders
        line(t, x + 4, y + 7, x + 18, y + 7, c, 1.8f);
        line(t, x + 4, y + 15, x + 18, y + 15, c, 1.8f);
        circle(t, x + 8, y + 7, 2.6f, c);
        circle(t, x + 14, y + 15, 2.6f, c);
    } else if (which == 2) {     // diagnostics: pulse line
        float px[6] = {3, 7, 9, 13, 15, 19}, py[6] = {12, 12, 7, 17, 12, 12};
        for (int i = 0; i < 5; ++i) line(t, x + px[i], y + py[i], x + px[i + 1], y + py[i + 1], c, 1.8f);
    } else if (which == 3) {     // mouse stick: a mouse, its wheel and button seam
        stroke_round(t, {x + 5, y + 1, x + 17, y + 21}, 6, c, 1.8f);
        line(t, x + 11, y + 4, x + 11, y + 8, c, 1.8f);
        line(t, x + 5, y + 10, x + 17, y + 10, c, 1.2f);
    } else if (which == 5) {     // controller gyro: an arc around a tilted controller, with its arrow head
        line(t, x + 8, y + 17, x + 14, y + 7, c, 4.5f);
        D2D1_POINT_2F arc[7];
        for (int i = 0; i < 7; ++i) {
            float a = 3.14159265f * (0.95f - i * 0.15f);
            arc[i] = {x + 11 + 9.5f * std::cos(a), y + 12 - 9.5f * std::sin(a)};
        }
        path_lines(t, arc, 7, false, c, 1.6f);
        line(t, arc[6].x, arc[6].y, arc[6].x - 5, arc[6].y - 0.5f, c, 1.6f);
        line(t, arc[6].x, arc[6].y, arc[6].x + 0.5f, arc[6].y - 5, c, 1.6f);
    } else if (which == 6) {     // rules: one button starts another
        stroke_round(t, {x + 1, y + 2, x + 9, y + 10}, 2.5f, c, 1.8f);
        stroke_round(t, {x + 13, y + 12, x + 21, y + 20}, 2.5f, c, 1.8f);
        line(t, x + 5, y + 10, x + 5, y + 16, c, 1.8f);
        line(t, x + 5, y + 16, x + 13, y + 16, c, 1.8f);
    } else {                     // gamepad: its body and two sticks
        stroke_round(t, {x + 1, y + 5, x + 21, y + 18}, 6, c, 1.8f);
        circle(t, x + 7, y + 11.5f, 2.2f, c);
        circle(t, x + 15, y + 11.5f, 2.2f, c);
    }
}

// the settings profile mark: two stacked cards, centred on x,y, s times the rail's size
void cards_icon(ID2D1RenderTarget* t, float x, float y, float s, uint32_t c) {
    stroke_round(t, {x - 8.5f * s, y - 7 * s, x + 4.5f * s, y + 3 * s}, 2 * s, c, 1.3f * s);
    line(t, x - 5.5f * s, y + 7 * s, x + 8.5f * s, y + 7 * s, c, 1.3f * s);
    line(t, x + 8.5f * s, y - 3 * s, x + 8.5f * s, y + 7 * s, c, 1.3f * s);
}

void draw_nav(ID2D1RenderTarget* t, uint64_t now) {
    g.br->SetColor(rgb(kNav));
    t->FillRectangle(D2D1::RectF(0, 0, kNavW, kH), g.br);
    draw_mark(t, 48, 46, 19);
    text(t, L"ancora", g.f_logo, 78, 30, kText);
    // the logo takes clicks, though it is no focus region: 8 of them show or hide the
    // extra pages (panel_extras.h), which nothing on the page hints at
    g.logo_box = {16, 20, 78 + measure(L"ancora", g.f_logo) + 8, 74};

    // the extra pages follow the three pages, while they are shown
    const Str names[7] = {S_nav_status, S_nav_tune, S_nav_diag, S_nav_mouse, S_nav_pad, S_nav_gyro, S_nav_rules};
    Id ids[7] = {ID_NAV_STATUS, ID_NAV_TUNE, ID_NAV_DIAG, ID_NAV_MOUSE, ID_NAV_PAD, ID_NAV_GYRO, ID_NAV_RULES};
    // all seven end above the profile button, so they stand closer together
    float step = g.cfg.extras ? 45.0f : 62.0f, rh = g.cfg.extras ? 42.0f : 56.0f;
    for (int i = 0; i < (g.cfg.extras ? 7 : 3); ++i) {
        D2D1_RECT_F r = {16, 98 + i * step, kNavW - 16, 98 + i * step + rh};
        bool sel = g.page == (Page)i;
        if (sel) fill_round(t, r, 12, kSel);
        nav_icon(t, i, r.left + 16, r.top + rh / 2 - 11, sel ? kWhite : kMuted);
        text(t, tr(names[i]), g.f_nav, r.left + 52, r.top + rh / 2 - 13, sel ? kWhite : kMuted, r.right - r.left - 64);
        if (focused(ids[i])) ring(t, r, 12);
        region(r, ids[i]);
    }

    // settings profile: the profile in use, opens the profile menu
    D2D1_RECT_F pb = {16, kH - 244, kNavW - 16, kH - 208};
    g.profile_button = pb;
    cards_icon(t, pb.left + 28.5f, (pb.top + pb.bottom) / 2, 1, kDim);
    std::wstring pname = iso(widen(g.profile));
    std::wstring plabel = g.profile.empty() ? tr(S_profile_none)
                          : g.profile_changed ? sub(tr(S_profile_changed), {{L"name", widen(g.profile)}}) : pname;
    text(t, plabel, g.f_small, pb.left + 46, pb.top + 9, g.profile.empty() ? kDim : kMuted, pb.right - pb.left - 58);
    if (focused(ID_PROFILE)) ring(t, pb, 10);
    region(pb, ID_PROFILE);
    tip(pb, S_tip_profile, ID_PROFILE, 0, 420);   // wider than the rail, over the page

    // a newer release: a brass pill above the language button, opens the update window
    // or an update that waits for the next start of SteamVR, which opens it too once the
    // release list is known
    if (upd_available() || upd_ready()) {
        D2D1_RECT_F ub = {16, kH - 198, kNavW - 16, kH - 160};
        fill_round(t, ub, 10, kBrass, 0.12f);
        stroke_round(t, ub, 10, kBrass, 1, 0.55f);
        float ax = ub.left + 27, ay = (ub.top + ub.bottom) / 2;
        line(t, ax, ay - 7, ax, ay + 3, kBrass, 1.6f);
        D2D1_POINT_2F p[3] = {{ax - 4.5f, ay - 1}, {ax, ay + 3.5f}, {ax + 4.5f, ay - 1}};
        path_lines(t, p, 3, false, kBrass, 1.6f);
        line(t, ax - 6, ay + 7, ax + 6, ay + 7, kBrass, 1.6f);
        text(t, upd_ready() ? tr(S_upd_ready) : sub(tr(S_upd_rail), {{L"version", ver_text(g_upd.rel[0].version)}}), g.f_small, ub.left + 46, ub.top + 10,
             kBrass, ub.right - ub.left - 58);
        if (upd_newest()) {
            if (focused(ID_RAIL_UPDATE)) ring(t, ub, 10);
            region(ub, ID_RAIL_UPDATE);
        }
    }

    // language button: globe and the language's own name, opens the language menu
    D2D1_RECT_F lb = {16, kH - 152, kNavW - 16, kH - 116};
    g.lang_button = lb;
    float gx = lb.left + 27, gy = (lb.top + lb.bottom) / 2;
    circle(t, gx, gy, 8, kDim, 1, false, 1.4f);
    D2D1_ELLIPSE meridian = D2D1::Ellipse(D2D1::Point2F(gx, gy), 3.6f, 8);
    g.br->SetColor(rgb(kDim));
    t->DrawEllipse(meridian, g.br, 1.2f);
    line(t, gx - 8, gy, gx + 8, gy, kDim, 1.2f);
    text(t, g.lang.info.name, g.f_small, lb.left + 46, lb.top + 9, kMuted, lb.right - lb.left - 58);
    if (focused(ID_LANG)) ring(t, lb, 10);
    region(lb, ID_LANG);

    // live summary at the bottom of the rail
    D2D1_RECT_F box = {16, kH - 104, kNavW - 16, kH - 20};
    fill_round(t, box, 12, 0x121821);
    bool live = live_now(now);
    int found = 0;
    for (int i = 0; i < 2; ++i) found += live && connected(g_live.snap.hand[i], now);
    float bw = box.right - box.left - 44;
    circle(t, box.left + 20, box.top + 25, 4, g.steamvr ? kOut : kDim);
    text(t, tr(g.steamvr ? S_rail_steamvr_on : S_rail_steamvr_off), g.f_small, box.left + 32, box.top + 15, kMuted, bw);
    circle(t, box.left + 20, box.top + 57, 4, found == 2 ? kOut : found ? kBrass : kDim);
    text(t, tr(found == 2 ? S_rail_both : found == 1 ? S_rail_one : S_rail_none), g.f_small,
         box.left + 32, box.top + 47, kMuted, bw);
}

// a key's name as the active keyboard layout prints it, from its scan code:
// "Enter" on a US layout, "Eingabe" on a German one, "Entrée" on a French one.
// Layouts return names in capitals ("ESC", "EINGABE"); shown as "Esc", "Eingabe".
std::wstring key_name(UINT scan, const wchar_t* fallback) {
    wchar_t buf[32]{};
    int n = GetKeyNameTextW((LONG)(scan << 16), buf, 32);
    if (n <= 0) return fallback;
    std::wstring s(buf, (size_t)n);
    bool caps = true;
    for (wchar_t c : s) if (IsCharLowerW(c)) caps = false;
    if (caps && s.size() > 1) CharLowerBuffW(&s[1], (DWORD)(s.size() - 1));
    return s;
}

// on start and whenever the keyboard layout changes (WM_INPUTLANGCHANGE)
void read_key_names() {
    g.key_esc = key_name(0x01, L"Esc");
    g.key_tab = key_name(0x0F, L"Tab");
    g.key_enter = key_name(0x1C, L"Enter");
}

void key_hint(ID2D1RenderTarget* t, float& x, float y, const std::wstring& key, const std::wstring& what) {
    // drawn right to left: x is the right edge, moved left past this hint
    float tw = measure(what, g.f_body), kw = measure(key, g.f_label) + 16;
    x -= tw;
    text(t, what, g.f_body, x, y + 4, 0xC6D0DA);
    x -= kw + 10;
    fill_round(t, {x, y + 2, x + kw, y + 26}, 6, kText);
    text(t, key, g.f_label, x, y + 6, kBg, kw, DWRITE_TEXT_ALIGNMENT_CENTER);
    x -= 28;
}

void draw_footer(ID2D1RenderTarget* t) {
    g.br->SetColor(rgb(kNav));
    t->FillRectangle(D2D1::RectF(kNavW, kH - kFootH, kW, kH), g.br);
    float x = kW - 36, y = kH - kFootH + 14;
    key_hint(t, x, y, g.key_esc, tr(S_hint_back));
    bool review = g_tune.stage == TUNE_REVIEW || g_tune.stage == TUNE_EDGE_REVIEW;
    key_hint(t, x, y, g.key_enter, tr(g.page == PAGE_TUNE && review ? S_hint_apply : S_hint_select));
    key_hint(t, x, y, g.key_tab, tr(S_hint_next));
    if (GetTickCount64() < g.note_until)
        text(t, g.status_note, g.f_body, kNavW + 32, y + 4, kOut, std::fmin(400.0f, x - kNavW - 40));
}
