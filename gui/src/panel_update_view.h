// panel_update_view.h
// Part of ancora_panel.cpp: the update window and the update notice.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- update window -------------------------------------------------------------------------
// A dialog over the dimmed panel: header with the new version, a well with the
// version list and help links on the left and the release notes on the right, and
// "Skip this version" and "Update now" below. While it is open it is the only thing
// that takes clicks and focus.
const uint32_t kNew = 0xB08CFF, kImproved = 0x5AA9FF;

uint32_t kind_color(upd::Kind k) {
    return k == upd::KIND_NEW ? kNew : k == upd::KIND_IMPROVED ? kImproved : k == upd::KIND_FIXED ? kOut : kBrass;
}

// height of s wrapped to width w
float para_h(const std::wstring& s, IDWriteTextFormat* f, float w) {
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, w, 2000, &lay))) return 20;
    lay->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    lay->Release();
    return m.height;
}

void path_lines(ID2D1RenderTarget* t, const D2D1_POINT_2F* p, int n, bool closed, uint32_t c, float w, bool fill) {
    ID2D1PathGeometry* path = nullptr;
    g.d2d->CreatePathGeometry(&path);
    ID2D1GeometrySink* sink = nullptr;
    path->Open(&sink);
    sink->BeginFigure(p[0], fill ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    for (int i = 1; i < n; ++i) sink->AddLine(p[i]);
    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->Close();
    g.br->SetColor(rgb(c));
    if (fill) t->FillGeometry(path, g.br);
    else t->DrawGeometry(path, g.br, w);
    sink->Release();
    path->Release();
}

// chevron centred on x,y: dir 0 down, 1 up, 2 toward the reading end (right, mirrored with the page)
void chevron(ID2D1RenderTarget* t, float x, float y, int dir, uint32_t c, float s = 4.5f) {
    D2D1_POINT_2F p[3];
    if (dir == 0) p[0] = {x - s, y - s / 2}, p[1] = {x, y + s / 2}, p[2] = {x + s, y - s / 2};
    else if (dir == 1) p[0] = {x - s, y + s / 2}, p[1] = {x, y - s / 2}, p[2] = {x + s, y + s / 2};
    else p[0] = {x - s / 2, y - s}, p[1] = {x + s / 2, y}, p[2] = {x - s / 2, y + s};
    path_lines(t, p, 3, false, c, 1.6f);
}

// the per kind mark of a notes section: star, arrow up, check, dot
void kind_icon(ID2D1RenderTarget* t, upd::Kind k, float x, float y, uint32_t c) {
    if (k == upd::KIND_NEW) {
        D2D1_POINT_2F p[10];
        for (int i = 0; i < 10; ++i) {
            float a = -3.14159265f / 2 + i * 3.14159265f / 5, r = i % 2 ? 2.9f : 6.8f;
            p[i] = {x + r * std::cos(a), y + r * std::sin(a)};
        }
        path_lines(t, p, 10, true, c, 1.3f);
    } else if (k == upd::KIND_IMPROVED) {
        line(t, x, y + 6, x, y - 5, c, 1.6f);
        chevron(t, x, y - 3, 1, c, 4.5f);
        line(t, x - 6, y + 6.5f, x + 6, y + 6.5f, c, 1.4f);
    } else if (k == upd::KIND_FIXED) {
        D2D1_POINT_2F p[3] = {{x - 5.5f, y}, {x - 1.5f, y + 4}, {x + 6, y - 4.5f}};
        path_lines(t, p, 3, false, c, 1.8f);
    } else {
        circle(t, x, y, 3.5f, c);
    }
}

// opens in the browser: a box with an arrow out of its corner
void link_icon(ID2D1RenderTarget* t, float x, float y, uint32_t c) {
    D2D1_POINT_2F p[5] = {{x + 4, y}, {x, y}, {x, y + 10}, {x + 10, y + 10}, {x + 10, y + 6}};
    path_lines(t, p, 5, false, c, 1.2f);
    line(t, x + 5, y + 5, x + 11, y - 1, c, 1.2f);
    D2D1_POINT_2F q[3] = {{x + 7, y - 1}, {x + 11, y - 1}, {x + 11, y + 3}};
    path_lines(t, q, 3, false, c, 1.2f);
}

// the left column: versions by minor release, then help links
void draw_update_side(ID2D1RenderTarget* t, D2D1_RECT_F r) {
    float help_h = 44 + 2 * 40.0f;
    D2D1_RECT_F c1 = {r.left, r.top, r.right, r.bottom - help_h - 14};
    fill_round(t, c1, 10, kCard);
    stroke_round(t, c1, 10, kLine);
    // header: a page with lines
    float ix = c1.left + 18, iy = c1.top + 15;
    stroke_round(t, {ix, iy, ix + 13, iy + 16}, 2, kMuted, 1.3f);
    for (int k = 0; k < 3; ++k) line(t, ix + 3, iy + 4.5f + k * 3.5f, ix + 10, iy + 4.5f + k * 3.5f, kMuted, 1.1f);
    text(t, tr(S_upd_notes), g.f_h2, c1.left + 44, c1.top + 11, kText, c1.right - c1.left - 60);
    line(t, c1.left, c1.top + 46, c1.right, c1.top + 46, kLine);

    D2D1_RECT_F view = {c1.left + 1, c1.top + 50, c1.right - 1, c1.bottom - 44};
    g_upd.tree_view = view;
    // rows first, to know the height and clamp the scroll
    struct Row { bool group; int i; std::wstring key; };
    std::vector<Row> rows;
    std::wstring last;
    for (size_t i = 0; i < g_upd.rel.size(); ++i) {
        std::wstring k = group_key(g_upd.rel[i]);
        if (k != last) { rows.push_back({true, (int)i, k}); last = k; }
        if (group_is_open(k)) rows.push_back({false, (int)i, k});
    }
    float content = 0;
    for (auto& rw : rows) content += rw.group ? 32.0f : 27.0f;
    g_upd.tree_max = std::fmax(0.0f, content + 8 - (view.bottom - view.top));
    g_upd.tree_scroll = std::fmax(0.0f, std::fmin(g_upd.tree_scroll, g_upd.tree_max));
    t->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_ALIASED);
    float y = view.top + 4 - g_upd.tree_scroll;
    for (auto& rw : rows) {
        float h = rw.group ? 32.0f : 27.0f;
        D2D1_RECT_F rr = {view.left + 8, y, view.right - 8, y + h};
        bool shown = rr.bottom > view.top && rr.top < view.bottom;
        if (rw.group) {
            bool open = group_is_open(rw.key);
            chevron(t, rr.left + 14, y + 16, open ? 0 : 2, kMuted);
            text(t, iso(rw.key), g.f_h2, rr.left + 30, y + 4, kText, rr.right - rr.left - 40);
            if (shown) {
                if (focused(ID_UPD_GROUP, rw.i)) ring(t, rr, 8);
                region(rr, ID_UPD_GROUP, rw.i);
            }
        } else {
            const upd::Release& rel = g_upd.rel[rw.i];
            bool cur = rw.i == g_upd.current;
            bool here = g_upd.installed.ok && upd::compare(rel.version, g_upd.installed) == 0;
            uint32_t c = cur ? kOut : kMuted;
            circle(t, rr.left + 34, y + 13.5f, cur ? 3.0f : 2.2f, cur ? kOut : kDim);
            text(t, iso(ver_text(rel.version)), g.f_small, rr.left + 46, y + 5, c, 110);
            if (here) text(t, tr(S_upd_installed), g.f_small, rr.left + 120, y + 5, kDim, rr.right - rr.left - 128,
                           DWRITE_TEXT_ALIGNMENT_TRAILING);
            if (shown) {
                if (focused(ID_UPD_VER, rw.i)) ring(t, rr, 8);
                region(rr, ID_UPD_VER, rw.i);
            }
        }
        y += h;
    }
    t->PopAxisAlignedClip();
    // every release on GitHub
    line(t, c1.left, c1.bottom - 42, c1.right, c1.bottom - 42, kLine);
    D2D1_RECT_F all = {c1.left + 6, c1.bottom - 38, c1.right - 6, c1.bottom - 4};
    std::wstring s = tr(S_upd_all);
    float sw = std::fmin(measure(s, g.f_small), all.right - all.left - 44);
    text(t, s, g.f_small, all.left + 12, all.top + 9, kMuted, sw + 2);
    link_icon(t, all.left + 20 + sw, all.top + 12, kMuted);
    if (focused(ID_UPD_ALL)) ring(t, all, 8);
    region(all, ID_UPD_ALL);

    // help links
    D2D1_RECT_F c2 = {r.left, r.bottom - help_h, r.right, r.bottom};
    fill_round(t, c2, 10, kCard);
    stroke_round(t, c2, 10, kLine);
    circle(t, c2.left + 24, c2.top + 23, 8, kMuted, 1, false, 1.3f);
    text(t, L"?", g.f_label, c2.left + 16, c2.top + 14, kMuted, 16, DWRITE_TEXT_ALIGNMENT_CENTER);
    text(t, tr(S_upd_help), g.f_h2, c2.left + 44, c2.top + 11, kText, c2.right - c2.left - 60);
    const Str links[2] = {S_upd_site, S_upd_trouble};
    const Id ids[2] = {ID_UPD_SITE, ID_UPD_HELP};
    for (int k = 0; k < 2; ++k) {
        float ly = c2.top + 44 + k * 40.0f;
        line(t, c2.left, ly, c2.right, ly, kLine);
        D2D1_RECT_F lr = {c2.left + 6, ly + 3, c2.right - 6, ly + 37};
        text(t, tr(links[k]), g.f_small, lr.left + 12, lr.top + 8, kMuted, lr.right - lr.left - 50);
        link_icon(t, lr.right - 24, lr.top + 12, kDim);
        if (focused(ids[k])) ring(t, lr, 8);
        region(lr, ids[k]);
    }
}

// height of one release card at width w
float card_h(const upd::Release& rel, bool expanded, float w) {
    float h = 56;
    if (!expanded) return h;
    h += 14;
    if (rel.notes.empty()) return h + 22 + 18;
    for (const upd::Section& s : rel.notes) {
        h += 32 + 10;
        for (const std::wstring& it : s.items) h += para_h(it, g.f_note, w - 72) + 8;
        h += 8;
    }
    return h + 6;
}

void draw_card(ID2D1RenderTarget* t, int i, D2D1_RECT_F c, const D2D1_RECT_F& view) {
    const upd::Release& rel = g_upd.rel[i];
    bool exp = g_upd.expanded[i] != 0;
    fill_round(t, c, 10, kCard);
    stroke_round(t, c, 10, kLine);
    std::wstring v = ver_text(rel.version);
    float vw = measure(v, g.f_h2);
    text(t, iso(v), g.f_h2, c.left + 20, c.top + 16, kText, vw + 4);
    std::wstring d = L"\u00b7   " + long_date(rel.date);
    float x = c.left + 20 + vw + 12;
    text(t, d, g.f_small, x, c.top + 19, kDim, std::fmax(40.0f, c.right - 120 - x));
    bool here = g_upd.installed.ok && upd::compare(rel.version, g_upd.installed) == 0;
    if (here) {
        std::wstring tag = tr(S_upd_installed);
        float tw = measure(tag, g.f_small) + 20;
        D2D1_RECT_F p = {c.right - 54 - tw, c.top + 16, c.right - 54, c.top + 40};
        fill_round(t, p, 12, kSel);
        text(t, tag, g.f_small, p.left + 10, p.top + 3, kMuted, tw - 20, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    chevron(t, c.right - 28, c.top + 28, exp ? 1 : 0, kMuted);
    D2D1_RECT_F head = {c.left, std::fmax(c.top, view.top), c.right, std::fmin(c.top + 56, view.bottom)};
    if (head.bottom > head.top) {
        if (focused(ID_UPD_CARD, i)) ring(t, {c.left, c.top, c.right, c.top + 56}, 10);
        region(head, ID_UPD_CARD, i);
    }
    if (!exp) return;
    line(t, c.left, c.top + 56, c.right, c.top + 56, kLine);
    float y = c.top + 70, w = c.right - c.left;
    if (rel.notes.empty()) {
        text(t, tr(S_upd_no_notes), g.f_body, c.left + 20, y, kMuted, w - 40);
        return;
    }
    for (const upd::Section& s : rel.notes) {
        uint32_t col = kind_color(s.kind);
        D2D1_RECT_F band = {c.left + 1, y, c.right - 1, y + 32};
        if (band.bottom > view.top && band.top < view.bottom) {
            g.br->SetColor(rgb(col, 0.09f));
            t->FillRectangle(band, g.br);
            g.br->SetColor(rgb(col));
            t->FillRectangle({band.left, band.top, band.left + 3, band.bottom}, g.br);
            kind_icon(t, s.kind, band.left + 24, y + 16, col);
            std::wstring title = s.title.empty() ? tr(S_upd_changes) : s.title;
            CharUpperBuffW(&title[0], (DWORD)title.size());
            IDWriteTextFormat* f = s.title.empty() ? g.f_label : g.f_note_cap;
            float tw = std::fmin(measure(title, f), w - 140);
            text(t, title, f, band.left + 44, y + 8, col, tw + 2);
            std::wstring n = std::to_wstring(s.items.size());
            float pw = measure(n, g.f_small) + 16;
            D2D1_RECT_F pill = {band.left + 54 + tw, y + 7, band.left + 54 + tw + pw, y + 25};
            fill_round(t, pill, 9, col, 0.2f);
            text(t, n, g.f_small, pill.left, pill.top + 1, col, pw, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        y += 32 + 10;
        for (const std::wstring& it : s.items) {
            float h = para_h(it, g.f_note, w - 72);
            if (y + h > view.top && y < view.bottom) {
                circle(t, c.left + 30, y + 11, 2.6f, kDim);
                para(t, it, g.f_note, c.left + 46, y, w - 72, kText, 0,
                     g.mirror ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
            }
            y += h + 8;
        }
        y += 8;
    }
}

void draw_update_notes(ID2D1RenderTarget* t, D2D1_RECT_F r) {
    text(t, tr(S_upd_notes), g.f_logo, r.left, r.top - 2, kText, r.right - r.left - 60);
    // wide: hide the left column, two arrows out to the corners (in to the middle when wide)
    D2D1_RECT_F wb = {r.right - 38, r.top - 4, r.right - 2, r.top + 32};
    float cx = (wb.left + wb.right) / 2, cy = (wb.top + wb.bottom) / 2, o = g_upd.wide ? 2.0f : 7.0f, i2 = g_upd.wide ? 7.0f : 2.0f;
    for (int sx = -1; sx <= 1; sx += 2) {
        float ax = cx + sx * o, ay = cy - sx * o;   // the tip of each arrow
        line(t, cx + sx * i2, cy - sx * i2, ax, ay, kMuted, 1.4f);
        float dx = g_upd.wide ? -sx * 4.0f : sx * 4.0f;
        line(t, ax, ay, ax - dx, ay, kMuted, 1.4f);
        line(t, ax, ay, ax, ay + dx, kMuted, 1.4f);
    }
    if (focused(ID_UPD_WIDE)) ring(t, wb, 8);
    region(wb, ID_UPD_WIDE);

    D2D1_RECT_F view = {r.left, r.top + 46, r.right, r.bottom - 1};
    g_upd.notes_view = view;
    float cw = view.right - view.left - 12, vh = view.bottom - view.top;
    size_t n = g_upd.rel.size();
    std::vector<float> ys(n), hs(n);
    float total = 0;
    for (size_t i = 0; i < n; ++i) {
        ys[i] = total;
        hs[i] = card_h(g_upd.rel[i], g_upd.expanded[i] != 0, cw);
        total += hs[i] + 12;
    }
    total += 4;
    g_upd.notes_max = std::fmax(0.0f, total - vh);
    if (g_upd.scroll_to >= 0 && g_upd.scroll_to < (int)n) g_upd.scroll = ys[g_upd.scroll_to];
    g_upd.scroll_to = -1;
    g_upd.scroll = std::fmax(0.0f, std::fmin(g_upd.scroll, g_upd.notes_max));
    // the card at the top marks its version in the list, as a table of contents
    g_upd.current = 0;
    for (size_t i = 0; i < n; ++i)
        if (ys[i] <= g_upd.scroll + 8) g_upd.current = (int)i;
    t->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < n; ++i) {
        float top = view.top + ys[i] - g_upd.scroll;
        if (top > view.bottom || top + hs[i] < view.top) continue;
        draw_card(t, (int)i, {view.left, top, view.left + cw, top + hs[i]}, view);
    }
    t->PopAxisAlignedClip();
    if (g_upd.notes_max > 0) {   // scroll bar
        float x = view.right - 4, th = std::fmax(28.0f, vh * vh / total);
        float ty = view.top + (vh - th) * (g_upd.scroll / g_upd.notes_max);
        fill_round(t, {x - 2, view.top, x + 2, view.bottom}, 2, kLine);
        fill_round(t, {x - 2, ty, x + 2, ty + th}, 2, kDim);
    }
}

void draw_update(ID2D1RenderTarget* t) {
    if (!g_upd.open || g_upd.rel.empty()) return;
    g_regions.clear();   // modal: the page below takes no clicks, focus or tips
    g_tips.clear();
    if (g_upd.expanded.size() != g_upd.rel.size()) g_upd.expanded.assign(g_upd.rel.size(), 0);
    g.br->SetColor(rgb(0x000000, 0.62f));
    t->FillRectangle(D2D1::RectF(0, 0, kW, kH), g.br);
    D2D1_RECT_F d = {124, 18, kW - 124, kH - 18};
    fill_round(t, d, 14, 0x141C25);
    stroke_round(t, d, 14, kGrid);
    const upd::Release& nr = g_upd.rel[0];
    std::wstring nv = ver_text(nr.version);

    // header: the anchor with a download badge, the new version, and what changes
    D2D1_RECT_F ic = {d.left + 26, d.top + 22, d.left + 74, d.top + 70};
    fill_round(t, ic, 12, 0x0B0F14);
    draw_mark(t, ic.left + 24, ic.top + 24, 19, 1.1f);
    circle(t, ic.right - 4, ic.bottom - 4, 10, kOut);
    line(t, ic.right - 4, ic.bottom - 10, ic.right - 4, ic.bottom + 1, kBg, 1.8f);
    chevron(t, ic.right - 4, ic.bottom - 1.5f, 0, kBg, 3.8f);
    float hx = d.left + 92, hw = d.right - 70 - hx;
    text(t, sub(tr(S_upd_title), {{L"version", nv}}), g.f_logo, hx, d.top + 20, kText, hw);
    std::wstring have = sub(tr(S_upd_have), {{L"version", ANCORA_VERSION}});
    std::wstring more = version_change(nv, nr.setup_size ? size_text(nr.setup_size) : L"");
    float aw = measure(have, g.f_body);
    text(t, have, g.f_body, hx, d.top + 52, kMuted, std::fmin(aw + 2, hw * 0.6f));
    text(t, more, g.f_body, hx + std::fmin(aw + 2, hw * 0.6f) + 8, d.top + 52, kMuted, hw * 0.4f);
    D2D1_RECT_F xb = {d.right - 52, d.top + 14, d.right - 16, d.top + 50};
    float xc = (xb.left + xb.right) / 2, yc = (xb.top + xb.bottom) / 2;
    line(t, xc - 6, yc - 6, xc + 6, yc + 6, kMuted, 1.5f);
    line(t, xc - 6, yc + 6, xc + 6, yc - 6, kMuted, 1.5f);
    if (focused(ID_UPD_CLOSE)) ring(t, xb, 8);
    region(xb, ID_UPD_CLOSE);

    // the well with the two columns
    D2D1_RECT_F b = {d.left + 20, d.top + 88, d.right - 20, d.bottom - 78};
    fill_round(t, b, 10, kBg);
    float lx1 = b.left + 16 + 264;
    if (!g_upd.wide) draw_update_side(t, {b.left + 16, b.top + 16, lx1, b.bottom - 16});
    else g_upd.tree_view = {};
    draw_update_notes(t, {g_upd.wide ? b.left + 24 : lx1 + 28, b.top + 18, b.right - 12, b.bottom});

    // footer: skip, and the split button (Update now | more). For an update that waits for
    // the next start: when it is applied, and the button says it is ready
    float fy = d.bottom - 58;
    D2D1_RECT_F box = {d.left + 30, fy + 10, d.left + 52, fy + 32};
    bool skip = upd_skipped(), ready = upd_ready();
    if (ready) {
        text(t, tr(S_upd_ready_body), g.f_body, box.left, fy + 9, kText, 500);
    } else {
        if (skip) {
            fill_round(t, box, 5, kOut);
            D2D1_POINT_2F p[3] = {{box.left + 5, box.top + 11}, {box.left + 9.5f, box.top + 15.5f}, {box.left + 17, box.top + 7}};
            path_lines(t, p, 3, false, kBg, 2);
        } else {
            stroke_round(t, box, 5, kMuted, 1.4f);
        }
        std::wstring sk = tr(S_upd_skip);
        float skw = std::fmin(measure(sk, g.f_body), 360.0f);
        text(t, sk, g.f_body, box.right + 12, fy + 9, kText, skw + 2);
        D2D1_RECT_F skr = {box.left - 6, fy + 2, box.right + 20 + skw, fy + 40};
        if (focused(ID_UPD_SKIP)) ring(t, skr, 8);
        region(skr, ID_UPD_SKIP);
    }

    std::wstring label;
    if (g_upd.downloading) {
        uint64_t tot = g_upd.total.load(), got = g_upd.got.load();
        int pct = tot ? (int)(got * 100 / tot) : 0;
        label = sub(tr(S_upd_downloading), {{L"percent", sub(tr(S_value_percent), {{L"n", std::to_wstring(pct)}})}});
    } else {
        label = tr(ready ? S_upd_ready : g_upd.starting ? S_upd_starting : g_upd.failed ? S_upd_failed : nr.setup_url.empty() ? S_upd_open_page
                                                                                                        : S_upd_now);
    }
    float bw = std::fmax(200.0f, std::fmin(measure(label, g.f_h2) + 48, 420.0f));
    float bx1 = d.right - 28, by0 = fy + 2, by1 = fy + 44;
    D2D1_RECT_F all = {bx1 - 46 - bw, by0, bx1, by1}, main = {all.left, by0, bx1 - 46, by1}, arrow = {bx1 - 46, by0, bx1, by1};
    bool busy = g_upd.downloading || g_upd.starting || ready;
    fill_round(t, all, 10, busy ? kSel : g_upd.failed ? kWarn : kOut);
    if (g_upd.downloading && g_upd.total.load()) {
        float k = std::fmin(1.0f, (float)g_upd.got.load() / (float)g_upd.total.load());
        t->PushAxisAlignedClip({main.left, by0, main.left + (main.right - main.left) * k, by1}, D2D1_ANTIALIAS_MODE_ALIASED);
        fill_round(t, all, 10, kOut, 0.55f);
        t->PopAxisAlignedClip();
    }
    uint32_t fg = busy ? kText : kBg;
    text(t, label, g.f_h2, main.left + 12, by0 + 9, fg, main.right - main.left - 24, DWRITE_TEXT_ALIGNMENT_CENTER);
    line(t, arrow.left, by0 + 1, arrow.left, by1 - 1, 0x141C25, 2);
    chevron(t, (arrow.left + arrow.right) / 2, (by0 + by1) / 2, 0, fg);
    g_upd.more_button = arrow;
    if (focused(ID_UPD_NOW)) ring(t, main, 10);
    if (focused(ID_UPD_MORE)) ring(t, arrow, 10);
    region(main, ID_UPD_NOW);
    region(arrow, ID_UPD_MORE);
}

float ui_scale();

// the button's menu: Download only, Open on GitHub
void update_menu() {
    const upd::Release* r = upd_newest();
    if (!r || g_upd.downloading || g_upd.starting) return;
    HMENU menu = CreatePopupMenu();
    UINT mf = MF_STRING | (g.rtl ? MFT_RIGHTORDER | MFT_RIGHTJUSTIFY : 0);
    AppendMenuW(menu, mf | (r->setup_url.empty() ? MF_GRAYED : 0), 1, tr(S_upd_download_only).c_str());
    AppendMenuW(menu, mf, 2, tr(S_upd_open_page).c_str());
    float sc = ui_scale();
    float edge = g.rtl ? kW - g_upd.more_button.right : g_upd.more_button.right;
    POINT pt = {(LONG)(edge * sc), (LONG)(g_upd.more_button.top * sc - 4)};
    ClientToScreen(g.hwnd, &pt);
    UINT flags = TPM_RETURNCMD | TPM_BOTTOMALIGN | (g.rtl ? TPM_LEFTALIGN | TPM_LAYOUTRTL : TPM_RIGHTALIGN);
    int cmd = TrackPopupMenu(menu, flags, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) upd_download(true);
    if (cmd == 2) ShellExecuteW(g.hwnd, L"open", r->page.empty() ? upd::kReleasesPage : r->page.c_str(), nullptr, nullptr, SW_SHOW);
}

// the tip to show now, if any: keyboard focus first, then the mouse after the delay
const Tip* active_tip() {
    if (g.drag_hand >= 0) return nullptr;
    if (g_tip_forced >= 0) {
        int n = 0;
        for (const Tip& t : g_tips)
            if (t.hand == 1 && n++ == g_tip_forced) return &t;
        return nullptr;
    }
    if (g_focus_visible) {
        for (const Tip& t : g_tips)
            if (t.id == g_focus && t.hand == g_focus_hand) return &t;
        return nullptr;
    }
    if (g_hover_key < 0 || g_tip_dismissed || GetTickCount64() - g_hover_since < kTipDelayMs) return nullptr;
    for (const Tip& t : g_tips)
        if (tip_key(t) == g_hover_key) return &t;
    return nullptr;
}

// a box under the row (above it when there is no room), over everything else
void draw_tip(ID2D1RenderTarget* t) {
    const Tip* tp = active_tip();
    if (!tp) return;
    std::wstring s = tr(tp->s);
    float pad = 14, w = tp->w > 0 ? tp->w : tp->r.right - tp->r.left, tw = w - 2 * pad;
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g.dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), g.f_body, tw, 400, &lay))) return;
    lay->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    lay->Release();
    float h = m.height + 2 * pad - 4;
    float top = tp->r.bottom + 6;
    if (top + h > kH - 6) top = tp->r.top - 6 - h;
    D2D1_RECT_F box = {tp->r.left, top, tp->r.left + w, top + h};
    fill_round(t, box, 12, kSel);
    stroke_round(t, box, 12, kGrid, 1.2f);
    para(t, s, g.f_body, box.left + pad, box.top + pad - 2, tw, kText, h - 2 * pad + 4);
}

// ---- update notice ------------------------------------------------------------------------
// While the panel is open and a newer release is offered: a toast above the footer
// with "What's new" (opens the update window) and a close button (until the next
// run). It slides in once, and never shows under the update window. The same toast says
// that an update waits for the next start of SteamVR.
std::wstring toast_key() {
    if (upd_ready()) return g_upd.staged;
    return upd_newest() ? ver_text(g_upd.rel[0].version) : L"";
}

bool toast_shown() {
    if ((!upd_available() && !upd_ready()) || g_upd.open) return false;
    return g_upd.toast_closed != toast_key();
}

const uint64_t kToastSlideMs = 260;

void draw_toast(ID2D1RenderTarget* t) {
    if (!toast_shown()) { g_upd.toast_since = 0; return; }
    uint64_t now = g_fake ? ~0ull : GetTickCount64();
    if (!g_upd.toast_since) g_upd.toast_since = g_fake ? 1 : now;
    float k = g_fake ? 1.0f : std::fmin(1.0f, (now - g_upd.toast_since) / (float)kToastSlideMs);
    float ease = 1 - (1 - k) * (1 - k) * (1 - k);
    bool ready = upd_ready(), more = upd_newest() != nullptr;   // more: there are notes to open
    std::wstring title = ready ? tr(S_upd_ready) : sub(tr(S_upd_title), {{L"version", ver_text(g_upd.rel[0].version)}});
    std::wstring body = tr(ready ? S_upd_ready_body : S_upd_toast);
    std::wstring btn = tr(S_upd_whats_new);
    float bw = more ? std::fmin(measure(btn, g.f_body) + 40, 200.0f) : 0.0f;
    float w = 500, x1 = kW - 24, x0 = x1 - w;
    float tw = w - 56 - bw - 24 - 44;   // text column: after the icon, before the button and the close button
    float th = para_h(title, g.f_h2, tw), bh = para_h(body, g.f_small, tw);
    float h = std::fmax(84.0f, 18 + th + 4 + bh + 18);
    float y0 = kH - kFootH - 16 - h + (1 - ease) * 40;
    D2D1_RECT_F r = {x0, y0, x1, y0 + h};
    // a soft shadow, then the card: dark with a green tint, green bar at the start
    for (int i = 3; i >= 1; --i)
        fill_round(t, {r.left - i * 2.0f, r.top - i * 1.0f, r.right + i * 2.0f, r.bottom + i * 3.0f}, 12 + i * 2.0f, 0x000000, 0.10f);
    fill_round(t, r, 10, 0x1B2A22);
    stroke_round(t, r, 10, kOut, 1, 0.28f);
    t->PushAxisAlignedClip({r.left, r.top, r.left + 4, r.bottom}, D2D1_ANTIALIAS_MODE_ALIASED);
    fill_round(t, r, 10, kOut);
    t->PopAxisAlignedClip();
    float cy = r.top + 18 + 11;
    circle(t, r.left + 30, cy, 10, kOut, 1, false, 1.6f);
    float m = g.mirror ? -1.0f : 1.0f, cx = r.left + 30;   // a check mark reads one way in every language
    D2D1_POINT_2F ck[3] = {{cx - 5 * m, cy}, {cx - 1.5f * m, cy + 3.5f}, {cx + 5 * m, cy - 3.5f}};
    path_lines(t, ck, 3, false, kOut, 1.8f);
    para(t, title, g.f_h2, r.left + 56, r.top + 16, tw, kText);
    para(t, body, g.f_small, r.left + 56, r.top + 18 + th + 4, tw, kMuted);
    if (more) {
        D2D1_RECT_F b = {r.right - 44 - bw, (r.top + r.bottom) / 2 - 19, r.right - 44, (r.top + r.bottom) / 2 + 19};
        fill_round(t, b, 8, kWhite, 0.07f);
        stroke_round(t, b, 8, kWhite, 1, 0.12f);
        text(t, btn, g.f_body, b.left + 10, b.top + 8, kText, bw - 20, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (focused(ID_TOAST_OPEN)) ring(t, b, 8);
        region(b, ID_TOAST_OPEN);
    }
    D2D1_RECT_F xb = {r.right - 34, r.top + 8, r.right - 8, r.top + 34};
    float xc = (xb.left + xb.right) / 2, yc = (xb.top + xb.bottom) / 2;
    line(t, xc - 5, yc - 5, xc + 5, yc + 5, kMuted, 1.3f);
    line(t, xc - 5, yc + 5, xc + 5, yc - 5, kMuted, 1.3f);
    if (focused(ID_TOAST_CLOSE)) ring(t, xb, 6);
    region(xb, ID_TOAST_CLOSE);
}

void draw(ID2D1RenderTarget* t) {
    uint64_t now = g_fake ? g_live.snap.tick_ms : GetTickCount64();
    g_regions.clear();
    g_tips.clear();
    g.overflow.clear();
    t->SetTransform(D2D1::Matrix3x2F::Identity());
    t->Clear(rgb(kBg));
    g.mirror = g.rtl;
    if (g.rtl) t->SetTransform(kMirror);
    draw_nav(t, now);
    if (g.page == PAGE_STATUS) draw_status(t, now);
    if (g.page == PAGE_TUNE) draw_tune(t, now);
    if (g.page == PAGE_DIAG) draw_diag(t, now);
    if (g.page == PAGE_MOUSE) draw_mouse(t, now);
    if (g.page == PAGE_PAD) draw_pad(t, now);
    if (g.page == PAGE_GYRO) draw_gyro(t, now);
    draw_footer(t);
    draw_tip(t);
    draw_toast(t);
    draw_update(t);
    draw_sheet(t);
    g.mirror = false;
    t->SetTransform(D2D1::Matrix3x2F::Identity());
}
