// panel_pages.h
// Part of ancora_panel.cpp: the Status, Tune and Diagnostics pages.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- status page ----------------------------------------------------------------------------
std::wstring pad_name_of(const std::string& id);   // panel_extras.h

struct HandView {
    std::wstring word, sub;
    uint32_t color;
};

HandView describe_hand(int i, uint64_t now) {
    const AncoraState& s = g_live.snap;
    const AncoraHandState& h = s.hand[i];
    bool live = live_now(now);
    float m = std::sqrt(h.raw_x * h.raw_x + h.raw_y * h.raw_y);
    float cx, cy;   // the deadzone is measured from the rest point when the stick is centered
    center_map(g.cfg.hand[i].center, h.raw_x, h.raw_y, cx, cy);
    float mc = std::sqrt(cx * cx + cy * cy);
    if (!live) return {tr(S_state_no_signal), tr(S_sub_no_signal), kDim};
    if ((h.tracked & 3) != 3 || !h.last_update_ms) return {tr(S_state_not_connected), tr(S_sub_wake), kWarn};
    if (!connected(h, now))
        return {tr(S_state_not_connected), sub(tr(S_sub_silent), {{L"n", num((now - h.last_update_ms) / 1000.0, 0)}}), kWarn};
    // a pushed gamepad stick (an extra page) replaces the stick
    if (s.enable && h.pad_active)
        return {tr(S_state_pad), sub(tr(S_sub_pad), {{L"name", pad_name_of(g.cfg.hand[i].pad_device)}}), kOut};
    if (!s.enable || !h.enable) return {tr(S_state_not_corrected), tr(S_sub_unchanged), kMuted};
    if (h.touch_gate && (h.tracked & 4) && !h.touch)
        return {tr(S_state_anchored), m > 0.02f ? sub(tr(S_sub_drifting), {{L"value", num(m, 2)}}) : tr(S_sub_thumb_off),
                kOut};
    std::wstring pct = sub(tr(S_value_percent), {{L"n", num(h.deadzone * 100, 0)}});
    if (h.deadzone > 0 && mc < h.deadzone * dz_shape_at(g.cfg.hand[i].deadzone_shape, cx, cy))
        return {tr(S_state_in_deadzone), sub(tr(S_sub_in_deadzone), {{L"percent", pct}}), kOut};
    return {tr(S_state_following), h.deadzone > 0 ? sub(tr(S_sub_past_deadzone), {{L"percent", pct}}) : tr(S_sub_as_is),
            kBrass};
}

void draw_trail(ID2D1RenderTarget* t, int i, float cx, float cy, float R, uint64_t now) {
    const Trail& tr = g.trail[i];
    for (int n = 1; n < tr.count; ++n) {
        const TrailPoint& a = tr.p[(tr.head - n + kTrail) % kTrail];
        const TrailPoint& b = tr.p[(tr.head - n - 1 + kTrail) % kTrail];
        if (now - b.t > kTrailMs) break;
        float alpha = 0.85f * (1.0f - (float)(now - a.t) / kTrailMs);
        line(t, cx + b.x * R, cy - b.y * R, cx + a.x * R, cy - a.y * R, kRaw, 2.2f, alpha);
    }
}

// one settings row: label, slider (fraction 0..1) and value
// label_w: the widest label in the group, so the tracks line up
void draw_slider(ID2D1RenderTarget* t, D2D1_RECT_F r, const std::wstring& label, const std::wstring& val, bool active,
                 float fraction, Id id, int hand, float label_w) {
    float x0 = r.left + std::fmax(110.0f, std::fmin(label_w + 30, 190.0f)), x1 = r.right - 88;
    float y = (r.top + r.bottom) / 2, ty = y - 11;   // centred in the row, whatever its height
    text(t, label, g.f_body, r.left + 14, ty, kText, x0 - r.left - 26);
    text(t, val, g.f_body, r.right - 80, ty, active ? kText : kMuted, 66, DWRITE_TEXT_ALIGNMENT_TRAILING);
    line(t, x0, y, x1, y, kGrid, 4);
    float kx = x0 + (x1 - x0) * fraction;
    line(t, x0, y, kx, y, kOut, 4);
    circle(t, kx, y, 9, kText);
    if (focused(id, hand)) ring(t, r, 12);
    region({x0 - 12, r.top, x1 + 12, r.bottom}, id, hand);
}

void draw_hand_card(ID2D1RenderTarget* t, int i, uint64_t now) {
    float x0 = 292 + i * 486.0f;
    D2D1_RECT_F c = {x0, 84, x0 + 470, kH - kFootH - 24};
    fill_round(t, c, 18, kCard);
    const AncoraHandState& h = g_live.snap.hand[i];
    const HandConfig& hc = g.cfg.hand[i];
    bool live = live_now(now), tracked = live && connected(h, now);

    text(t, tr(i ? S_hand_right : S_hand_left), g.f_h2, x0 + 22, c.top + 18, kText, 470 - 44 - 46 - 16);
    D2D1_RECT_F sw = {x0 + 470 - 22 - 46, c.top + 18, x0 + 470 - 22, c.top + 44};
    draw_switch(t, sw.left, sw.top, hc.enable);
    if (focused(ID_CORRECT, i)) ring(t, sw, 13);
    region(sw, ID_CORRECT, i);

    // stick
    float R = 82, cx = physical(t, x0 + 22 + R), cy = c.top + 62 + R;
    draw_target(t, cx, cy, R, 0, false);
    if (live && h.enable && g_live.snap.enable) draw_deadzone(t, cx, cy, R, h.deadzone, hc.deadzone_shape, hc.center, false);
    if (hc.edge.on && hc.edge_on && hc.enable && g.cfg.enable) draw_edge(t, cx, cy, R, hc.edge, 1.2f, 0.7f);
    if (hc.center.on && hc.enable && g.cfg.enable) draw_center(t, cx, cy, R, hc.center);
    // center point check (ancora_rest.h), only while it is switched on
    bool watch = tracked && hc.enable && g.cfg.enable && g.cfg.center_check;
    if (watch && h.rest_moved) draw_rest(t, cx, cy, R, h.rest_x, h.rest_y);
    // scattered: the approximate rest point, dim, with a ring as wide as its spread
    else if (watch && !h.rest_settled && h.rest_count >= (uint32_t)kRestMinSamples &&
             h.rest_spread > kRestApproxSpread) {
        circle(t, cx + h.rest_x * R, cy - h.rest_y * R, h.rest_spread * R, kBrass, 0.5f, false, 1.2f, g.dash);
        draw_rest(t, cx, cy, R, h.rest_x, h.rest_y);
    }
    draw_trail(t, i, cx, cy, R, now);
    if (tracked) {
        circle(t, cx + h.raw_x * R, cy - h.raw_y * R, 7, kRaw, 1, false, 2);
        circle(t, cx + h.out_x * R, cy - h.out_y * R, 15, kOut, 0.18f);
        circle(t, cx + h.out_x * R, cy - h.out_y * R, 8, kOut);
    }
    unphysical(t);

    HandView v = describe_hand(i, now);
    text(t, v.word, g.f_big, x0 + 210, c.top + 92, v.color, 240);
    // the stick settles away from its center during play (ancora_rest.h): a link
    // to the Tune page, which offers that point as the new center
    bool rest_moved = watch && h.rest_moved;
    bool rest_line = watch && (h.tracked & 4);   // the rest watch line below
    para(t, v.sub, g.f_body, x0 + 210, c.top + 134, 240, kMuted, rest_moved || rest_line ? 56.0f : 100.0f);
    if (rest_moved) {
        D2D1_RECT_F link = {x0 + 204, c.top + 192, x0 + 456, c.top + 234};
        float off = std::sqrt(h.rest_x * h.rest_x + h.rest_y * h.rest_y);
        if (hc.center.on) {
            float dx = h.rest_x - hc.center.x, dy = h.rest_y - hc.center.y;
            off = std::sqrt(dx * dx + dy * dy);
        }
        para(t, sub(tr(S_rest_card), {{L"value", num(off, 2)}}), g.f_small, link.left + 6, link.top + 2, 240, kBrass, 40);
        if (focused(ID_REST_TUNE, i)) ring(t, link, 8);
        region(link, ID_REST_TUNE, i);
    } else if (rest_line) {
        // how far the watch has got: counting let-gos, at the center (settled, or
        // close enough), or scattered, with the approximate point and its spread
        std::wstring n = std::to_wstring(h.rest_count), total = std::to_wstring(kRestMinSamples);
        bool counted = h.rest_count >= (uint32_t)kRestMinSamples;
        bool at_center = h.rest_settled || (counted && h.rest_spread <= kRestApproxSpread);
        Str s = at_center ? S_rest_ok : counted ? S_rest_unsettled : S_rest_collecting;
        para(t, sub(tr(s), {{L"n", n}, {L"total", total}, {L"x", fmt1(L"%+.2f", h.rest_x)}, {L"y", fmt1(L"%+.2f", h.rest_y)},
                            {L"spread", num(h.rest_spread, 2)}}),
             g.f_small, x0 + 210, c.top + 194, 240, kDim, 40);
    }

    // readouts
    float ry = c.top + 240, bw = (470 - 44 - 16) / 3.0f;
    const Str lab[3] = {S_read_reports, S_read_games, S_read_thumb};
    for (int k = 0; k < 3; ++k) {
        D2D1_RECT_F b = {x0 + 22 + k * (bw + 8), ry, x0 + 22 + k * (bw + 8) + bw, ry + 50};
        fill_round(t, b, 10, kWell);
        text(t, tr(lab[k]), g.f_small, b.left + 12, b.top + 5, kDim, bw - 24);
        if (!tracked) { text(t, L"--", g.f_mono, b.left + 12, b.top + 24, kDim, bw - 24); continue; }
        if (k == 0) text(t, fmt2(L"%+.2f %+.2f", h.raw_x, h.raw_y), g.f_mono, b.left + 12, b.top + 24, kRawText, bw - 24);
        if (k == 1) text(t, fmt2(L"%+.2f %+.2f", h.out_x, h.out_y), g.f_mono, b.left + 12, b.top + 24, kOut, bw - 24);
        if (k == 2) text(t, tr(thumb_label(h)), g.f_body, b.left + 12, b.top + 23, thumb_color(h), bw - 24);
    }

    // per hand settings: five rows
    const int rows = 5;
    const float rh = 37;
    D2D1_RECT_F well = {x0 + 22, ry + 60, x0 + 470 - 22, ry + 60 + rows * rh};
    fill_round(t, well, 12, kWell);
    auto row = [&](int n) { return D2D1_RECT_F{well.left, well.top + n * rh, well.right, well.top + (n + 1) * rh}; };
    D2D1_RECT_F gate = row(0);
    tip(row(0), S_tip_gate, ID_GATE, i);
    tip(row(1), S_tip_smoothing, ID_AVERAGE, i);
    tip(row(2), S_tip_deadzone, ID_SLIDER, i);
    tip(row(3), S_tip_curve, ID_CURVE, i);
    tip(row(4), S_tip_edge, ID_EDGE_ON, i);
    text(t, tr(S_set_gate), g.f_body, gate.left + 14, gate.top + rh / 2 - 11, kText, gate.right - gate.left - 90);
    draw_switch(t, gate.right - 14 - 46, gate.top + rh / 2 - 13, hc.touch_gate);
    if (focused(ID_GATE, i)) ring(t, gate, 12);
    region(gate, ID_GATE, i);
    for (int n = 1; n < rows; ++n) line(t, well.left, well.top + n * rh, well.right, well.top + n * rh, kLine);

    float label_w = std::fmax(std::fmax(measure(tr(S_set_smoothing), g.f_body), measure(tr(S_set_deadzone), g.f_body)),
                              measure(tr(S_set_curve), g.f_body));
    draw_slider(t, row(1), tr(S_set_smoothing),
                hc.average_ms > 0 ? sub(tr(S_value_ms), {{L"n", std::to_wstring(hc.average_ms)}}) : tr(S_value_off),
                hc.average_ms > 0, hc.average_ms / (float)kMaxAverageMs, ID_AVERAGE, i, label_w);
    draw_slider(t, row(2), tr(S_set_deadzone),
                // the whole "31%" as one left to right run, so the sign keeps to its number
                hc.deadzone > 0 ? iso(sub(tr(S_value_percent), {{L"n", num(hc.deadzone * 100, 0)}})) : tr(S_value_off),
                hc.deadzone > 0, hc.deadzone / 0.95f, ID_SLIDER, i, label_w);
    draw_slider(t, row(3), tr(S_set_curve),
                hc.curve > 0 ? iso(sub(tr(S_value_percent), {{L"n", num(hc.curve * 100, 0)}})) : tr(S_value_off),
                hc.curve > 0, hc.curve / kMaxCurve, ID_CURVE, i, label_w);

    // edge stretch: a switch once measured, else a pointer to the Tune page
    D2D1_RECT_F edge = row(4);
    text(t, tr(S_set_edge), g.f_body, edge.left + 14, edge.top + rh / 2 - 11, kText, edge.right - edge.left - 200);
    if (hc.edge.on) {
        draw_switch(t, edge.right - 14 - 46, edge.top + rh / 2 - 13, hc.edge_on, kBrass);
    } else {
        text(t, tr(S_edge_not_measured), g.f_body, edge.right - 194, edge.top + rh / 2 - 11, kMuted, 180,
             DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    if (focused(ID_EDGE_ON, i)) ring(t, edge, 12);
    region(edge, ID_EDGE_ON, i);
}

void draw_status(ID2D1RenderTarget* t, uint64_t now) {
    text(t, tr(S_nav_status), g.f_title, 292, 24, kText, 400);
    // master switch pill
    std::wstring label = tr(g.cfg.enable ? S_master_on : S_master_off);
    float w = measure(label, g.f_h2) + 46 + 44;
    D2D1_RECT_F r = {kW - 32 - w, 22, kW - 32, 66};
    fill_round(t, r, 22, kCard);
    text(t, label, g.f_h2, r.left + 18, r.top + 10, kText);
    draw_switch(t, r.right - 12 - 46, r.top + 9, g.cfg.enable);
    if (focused(ID_MASTER)) ring(t, r, 22);
    region(r, ID_MASTER);
    // center point check, an advanced feature: a brass switch left of the master switch
    std::wstring cl = tr(S_set_center_check);
    float cw = std::fmin(measure(cl, g.f_body) + 36 + 46 + 14, r.left - 12 - 430);
    D2D1_RECT_F cr = {r.left - 12 - cw, 22, r.left - 12, 66};
    fill_round(t, cr, 22, kCard);
    text(t, cl, g.f_body, cr.left + 18, cr.top + 11, g.cfg.center_check ? kText : kMuted, cw - 36 - 46 - 8);
    draw_switch(t, cr.right - 12 - 46, cr.top + 9, g.cfg.center_check, kBrass);
    if (focused(ID_CENTER_CHECK)) ring(t, cr, 22);
    region(cr, ID_CENTER_CHECK);
    tip(cr, S_tip_center_check, ID_CENTER_CHECK, 0);
    for (int i = 0; i < 2; ++i) draw_hand_card(t, i, now);
}

// the driver found this stick settling away from its center (ancora_rest.h)
bool rest_offered(int hand, uint64_t now) {
    const AncoraHandState& h = g_live.snap.hand[hand];
    return live_now(now) && connected(h, now) && h.rest_moved && g.cfg.enable && g.cfg.hand[hand].enable &&
           g.cfg.center_check;
}

// how far the settled rest point lies from the saved center (0,0 without one)
float rest_offset(const AncoraHandState& h, const HandConfig& hc) {
    float dx = h.rest_x - (hc.center.on ? hc.center.x : 0.0f), dy = h.rest_y - (hc.center.on ? hc.center.y : 0.0f);
    return std::sqrt(dx * dx + dy * dy);
}

// ---- tune page ---------------------------------------------------------------------------------
// the left / right controller choice at the top right of a page (Tune, Mouse stick):
// region id, with the hand as its hand
void draw_hand_select(ID2D1RenderTarget* t, int sel, Id id) {
    D2D1_RECT_F seg = {kW - 32 - 320, 22, kW - 32, 66};
    fill_round(t, seg, 12, kCard);
    for (int i = 0; i < 2; ++i) {
        D2D1_RECT_F b = {seg.left + 4 + i * 156.0f, seg.top + 4, seg.left + 160 + i * 156.0f, seg.bottom - 4};
        if (sel == i) fill_round(t, b, 9, kGrid);
        text(t, tr(i ? S_hand_right : S_hand_left), g.f_body, b.left + 6, b.top + 9, sel == i ? kWhite : kMuted,
             b.right - b.left - 12, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (focused(id, i)) ring(t, b, 9);
        region(b, id, i);
    }
}

void draw_step(ID2D1RenderTarget* t, D2D1_RECT_F r, int n, int state, const std::wstring& title, const std::wstring& sub,
               float progress) {
    // state: 0 waiting, 1 active, 2 done
    fill_round(t, r, 14, state == 1 ? kSel : kCard);
    float cx = r.left + 30, cy = r.top + 28;
    if (state == 2) {
        circle(t, cx, cy, 14, kOkWell);
        float kx = physical(t, cx);   // a check mark reads the same in every direction
        line(t, kx - 6, cy, kx - 2, cy + 4, kOut, 2.2f);
        line(t, kx - 2, cy + 4, kx + 6, cy - 4, kOut, 2.2f);
        unphysical(t);
    } else if (state == 1) {
        circle(t, cx, cy, 14, kOut);
        text(t, std::to_wstring(n), g.f_label, cx - 14, cy - 9, kBg, 28, DWRITE_TEXT_ALIGNMENT_CENTER);
    } else {
        circle(t, cx, cy, 13, 0x3A4552, 1, false, 1.5f);
        text(t, std::to_wstring(n), g.f_label, cx - 14, cy - 9, kDim, 28, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    float tw = r.right - r.left - 70 - (state == 1 && progress >= 0 ? 160 : 0);
    text(t, title, g.f_h2, r.left + 58, r.top + (sub.empty() ? 16 : 8), state == 0 ? kMuted : kText, tw);
    if (!sub.empty()) text(t, sub, g.f_small, r.left + 58, r.top + 32, kMuted, tw);
    if (state == 1 && progress >= 0) {
        D2D1_RECT_F bar = {r.right - 150, r.top + 25, r.right - 20, r.top + 31};
        fill_round(t, bar, 3, kBg);
        fill_round(t, {bar.left, bar.top, bar.left + (bar.right - bar.left) * progress, bar.bottom}, 3, kOut);
    }
}

void draw_tune(ID2D1RenderTarget* t, uint64_t now) {
    text(t, tr(S_nav_tune), g.f_title, 292, 24, kText, 400);
    draw_hand_select(t, g_tune.hand, ID_TUNE_HAND);

    // measurement target
    D2D1_RECT_F left = {292, 84, 672, kH - kFootH - 24};
    fill_round(t, left, 18, kCard);
    float R = 150, lcx = (left.left + left.right) / 2, cy = (left.top + left.bottom - 40) / 2;
    int st = g_tune.stage;
    bool review = st == TUNE_REVIEW, edge_review = st == TUNE_EDGE_REVIEW;
    bool edge_mode = st == TUNE_EDGE || edge_review;
    const HandConfig& hc = g.cfg.hand[g_tune.hand];
    const AncoraHandState& th = g_live.snap.hand[g_tune.hand];
    bool rest_offer = rest_offered(g_tune.hand, now);
    float cx = physical(t, lcx);
    const TuneResult& res = g_tune.result;
    bool center_review = review && res.centered;
    // the suggested deadzone, in its shape, around the rest point when centered
    CenterOffset res_center = center_review ? res.center : CenterOffset{};
    float dzx = cx + res_center.x * R, dzy = cy - res_center.y * R;
    draw_target(t, cx, cy, R, 0, true);
    if (review) draw_deadzone(t, cx, cy, R, res.suggested, res.shape, res_center, true);
    if (center_review) {
        draw_center(t, cx, cy, R, res.center);
    } else if (st == TUNE_IDLE && hc.center.on) {
        draw_center(t, cx, cy, R, hc.center);
    }
    if (edge_review) {
        draw_edge(t, cx, cy, R, g_tune.edge_result, 2.2f, 1.0f);
    } else if (st == TUNE_EDGE) {
        // every direction: brass once settled, red while it still needs a pass, a dim
        // mark on the rim where the stick has not been yet
        for (int b = 0; b < kEdgeBins; ++b) {
            float r = g_tune.edge.bin[b], a = b * 2 * 3.14159265f / kEdgeBins, c = std::cos(a), s = std::sin(a);
            if (r <= 0) circle(t, cx + c * R, cy - s * R, 2.5f, kDim, 0.8f);
            else circle(t, cx + c * r * R, cy - s * r * R, 3.5f, g_tune.edge.settled(b) ? kBrass : kRaw);
        }
    } else if (st == TUNE_IDLE && hc.edge.on) {
        draw_edge(t, cx, cy, R, hc.edge, 1.2f, 0.6f);
    }
    if (st == TUNE_IDLE && rest_offer) draw_rest(t, cx, cy, R, th.rest_x, th.rest_y);
    if (!edge_mode)
        for (const Point& p : g_tune.pts) circle(t, cx + p.x * R, cy - p.y * R, 3, kRaw, 0.8f);
    const AncoraHandState& h = g_live.snap.hand[g_tune.hand];
    if (live_now(now) && connected(h, now) && !review && !edge_review)
        circle(t, cx + h.raw_x * R, cy - h.raw_y * R, 7, kRaw, 1, false, 2);
    unphysical(t);
    // under the lowest point of the outline: straight down from the rest point
    float down_span = res_center.y + std::sqrt(1.0f - res_center.x * res_center.x);
    float label_dy = R * res.suggested * dz_shape_at(res.shape, 0, -1) * down_span;
    if (review && g_tune.result.suggested > 0)
        text(t, sub(tr(S_tune_suggested), {{L"value", num(g_tune.result.suggested, 2)}}), g.f_small,
             lcx + (dzx - cx) - 100, dzy + label_dy + 6, kOut, 200, DWRITE_TEXT_ALIGNMENT_CENTER);
    // legend, centred under the plot
    float ly = left.bottom - 34;
    if (edge_review) {
        // the gray marks only when some directions were not measured
        bool part = !edge_complete(g_tune.edge_result);
        float w1 = measure(tr(S_legend_reach), g.f_small), w2 = part ? measure(tr(S_legend_edge_none), g.f_small) : 0;
        float extra = part ? 58.0f : 22.0f, avail = left.right - left.left - 40 - extra;
        float k = w1 + w2 > avail ? avail / (w1 + w2) : 1.0f;
        w1 *= k; w2 *= k;
        float lx = lcx - (extra + w1 + w2) / 2;
        line(t, lx, ly + 9, lx + 14, ly + 9, kBrass, 2);
        text(t, tr(S_legend_reach), g.f_small, lx + 22, ly, kMuted, w1 + 1);
        if (part) {
            lx += 22 + w1 + 24;
            circle(t, lx + 4.5f, ly + 9, 2.5f, kDim, 0.8f);
            text(t, tr(S_legend_edge_none), g.f_small, lx + 12, ly, kMuted, w2 + 1);
        }
    } else if (edge_mode) {
        float w1 = measure(tr(S_legend_edge_done), g.f_small), w2 = measure(tr(S_legend_edge_more), g.f_small);
        float avail = left.right - left.left - 40 - 12 - 12 - 24;
        float k = w1 + w2 > avail ? avail / (w1 + w2) : 1.0f;
        w1 *= k; w2 *= k;
        float lx = lcx - (12 + w1 + 24 + 12 + w2) / 2;
        circle(t, lx + 4.5f, ly + 9, 4.5f, kBrass);
        text(t, tr(S_legend_edge_done), g.f_small, lx + 12, ly, kMuted, w1 + 1);
        lx += 12 + w1 + 24;
        circle(t, lx + 4.5f, ly + 9, 4.5f, kRaw);
        text(t, tr(S_legend_edge_more), g.f_small, lx + 12, ly, kMuted, w2 + 1);
    } else {
        float w1 = measure(tr(S_legend_rests), g.f_small), w2 = measure(tr(S_legend_suggested), g.f_small);
        float avail = left.right - left.left - 40 - 12 - 22 - 24;
        float k = w1 + w2 > avail ? avail / (w1 + w2) : 1.0f;
        w1 *= k; w2 *= k;
        float lx = lcx - (12 + w1 + 24 + 22 + w2) / 2;
        circle(t, lx + 4.5f, ly + 9, 4.5f, kRaw);
        text(t, tr(S_legend_rests), g.f_small, lx + 12, ly, kMuted, w1 + 1);
        lx += 12 + w1 + 24;
        line(t, lx, ly + 9, lx + 14, ly + 9, kOut, 2);
        text(t, tr(S_legend_suggested), g.f_small, lx + 22, ly, kMuted, w2 + 1);
    }

    // steps
    float x0 = 692, x1 = kW - 32, y = 84;
    static const Str dir_names[8] = {S_dir_right, S_dir_forward_right, S_dir_forward, S_dir_forward_left,
                                     S_dir_left, S_dir_back_left, S_dir_back, S_dir_back_right};
    if (edge_mode) {
        const EdgeMeasure& em = g_tune.edge;
        std::wstring total = std::to_wstring(kEdgeBins);
        int done = em.settled_count();
        draw_step(t, {x0, y, x1, y + 56}, 1, edge_review ? 2 : 1, tr(S_step_edge),
                  edge_review && done < kEdgeBins ? iso(std::to_wstring(done) + L" / " + total)   // finished early
                  : edge_review ? sub(tr(S_step_edge_done), {{L"total", total}})
                              : sub(tr(S_step_edge_active), {{L"n", std::to_wstring(done)}, {L"total", total}}),
                  edge_review ? -1 : done / (float)kEdgeBins);
        y += 64;
        draw_step(t, {x0, y, x1, y + 56}, 2, edge_review ? 1 : 0, tr(S_step_review), L"", -1);
        y += 72;
    } else {
        float rest_p = st == TUNE_REST ? std::fmin(1.0f, (now - g_tune.t0) / (float)kRestMs) : -1;
        draw_step(t, {x0, y, x1, y + 56}, 1, st == TUNE_REST ? 1 : st > TUNE_REST ? 2 : 0, tr(S_step_rest),
                  st == TUNE_REST ? tr(S_step_rest_active) :
                  st > TUNE_REST ? sub(tr(S_step_rest_done), {{L"n", std::to_wstring(kRestMs / 1000)}}) : L"", rest_p);
        y += 64;
        std::wstring n = std::to_wstring(g_tune.flicks), total = std::to_wstring(kFlicks);
        draw_step(t, {x0, y, x1, y + 56}, 2, st == TUNE_FLICK ? 1 : st > TUNE_FLICK ? 2 : 0, tr(S_step_flick),
                  st == TUNE_FLICK ? sub(tr(g_tune.armed && g_tune.release_t ? S_step_flick_settle
                                            : g_tune.armed ? S_step_flick_release : S_step_flick_push),
                                         {{L"n", n}, {L"total", total}}) :
                  st > TUNE_FLICK ? sub(tr(S_step_flick_done), {{L"total", total}}) : L"",
                  st == TUNE_FLICK ? g_tune.flicks / (float)kFlicks : -1);
        y += 64;
        draw_step(t, {x0, y, x1, y + 56}, 3, review ? 1 : 0, tr(S_step_review), L"", -1);
        y += 72;
    }

    // results and findings
    int short_k = edge_shortest(g_tune.edge_result);
    float short_r = g_tune.edge_result.r[short_k];
    Str short_dir = dir_names[(int)std::lround(short_k * (360.0 / kEdgeSectors) / 45.0) % 8];
    if (review) {
        const TuneResult& r = g_tune.result;
        D2D1_RECT_F box = {x0, y, x1, y + 168};
        fill_round(t, box, 14, kCard);
        float cw = (x1 - x0 - 32) / 3;
        text(t, fmt1(L"%.2f", r.peak), g.f_mono_big, x0 + 16, y + 12, kRawText, cw - 8);
        text(t, tr(S_res_peak), g.f_small, x0 + 16, y + 46, kMuted, cw - 8);
        text(t, fmt1(L"%.2f", r.typical), g.f_mono_big, x0 + 16 + cw, y + 12, kText, cw - 8);
        text(t, tr(S_res_typical), g.f_small, x0 + 16 + cw, y + 46, kMuted, cw - 8);
        text(t, tr(r.direction), g.f_big, x0 + 16 + 2 * cw, y + 12, kText, cw);
        text(t, tr(S_res_direction), g.f_small, x0 + 16 + 2 * cw, y + 46, kMuted, cw);
        float fy = y + 76;
        if (r.peak < 0.03f) {
            text(t, L"✓", g.f_h2, x0 + 16, fy, kOut, 20);
            para(t, tr(S_find_none), g.f_body, x0 + 40, fy + 2, x1 - x0 - 56, kText, 84);
        } else {
            text(t, r.gate_ok ? L"✓" : L"!", g.f_h2, x0 + 16, fy, r.gate_ok ? kOut : kBrass, 20);
            para(t, tr(r.gate_ok ? S_find_gate_ok : r.has_sensor ? S_find_gate_fail : S_find_no_sensor),
                 g.f_body, x0 + 40, fy + 2, x1 - x0 - 56, kText, 42);
            text(t, L"!", g.f_h2, x0 + 16, fy + 46, kBrass, 20);
            float off = std::sqrt(r.center.x * r.center.x + r.center.y * r.center.y);
            std::wstring creep = r.centered
                ? sub(tr(S_find_center), {{L"offset", num(off, 2)}, {L"value", num(r.suggested, 2)}})
                : sub(tr(S_find_creep), {{L"value", num(r.suggested, 2)}});
            para(t, creep, g.f_body, x0 + 40, fy + 48, x1 - x0 - 56, kText, 42);
        }
    } else if (edge_review) {
        D2D1_RECT_F box = {x0, y, x1, y + 168};
        fill_round(t, box, 14, kCard);
        float cw = (x1 - x0 - 32) / 3;
        text(t, fmt1(L"%.2f", short_r), g.f_mono_big, x0 + 16, y + 12, short_r < kEdgeFine ? kBrass : kOut, cw - 8);
        text(t, tr(S_res_reach), g.f_small, x0 + 16, y + 46, kMuted, cw - 8);
        text(t, tr(short_dir), g.f_big, x0 + 16 + cw, y + 12, kText, 2 * cw);
        text(t, tr(S_res_direction), g.f_small, x0 + 16 + cw, y + 46, kMuted, 2 * cw);
        float fy = y + 76;
        bool fine = short_r >= kEdgeFine;
        bool whole = edge_complete(g_tune.edge_result);   // else "every direction" would not be true
        text(t, fine && whole ? L"✓" : L"!", g.f_h2, x0 + 16, fy, fine && whole ? kOut : kBrass, 20);
        para(t, fine ? tr(whole ? S_find_edge_ok : S_legend_edge_none)
                     : sub(tr(S_find_edge_short), {{L"value", num(short_r, 2)}, {L"direction", tr(short_dir)}}),
             g.f_body, x0 + 40, fy + 2, x1 - x0 - 56, kText, 84);
    } else if (st == TUNE_EDGE) {
        para(t, tr(tune_edge_part() ? S_edge_part_hint : S_edge_gap_hint), g.f_body, x0 + 4, y, x1 - x0 - 8, kMuted, 100);
    } else if (st == TUNE_IDLE && rest_offer) {
        float off = rest_offset(th, hc);
        para(t, sub(tr(S_rest_tune), {{L"value", num(off, 2)}}), g.f_body, x0 + 4, y, x1 - x0 - 8, kBrass, 84);
        para(t, tr(S_edge_intro), g.f_body, x0 + 4, y + 80, x1 - x0 - 8, kMuted, 100);
    } else if (st == TUNE_IDLE) {
        para(t, tr(S_tune_intro), g.f_body, x0 + 4, y, x1 - x0 - 8, kMuted, 84);
        para(t, tr(S_edge_intro), g.f_body, x0 + 4, y + 80, x1 - x0 - 8, kMuted, 100);
    }

    // actions
    // buttons right to left in the steps column; long labels shrink to keep them inside it
    struct Btn { std::wstring s; bool primary; Id id; uint32_t fill = 0; };   // edge actions are brass, like the edge outline
    std::vector<Btn> btns;
    bool right = g_tune.hand != 0;
    if (st == TUNE_IDLE) {
        if (rest_offer) btns.push_back({tr(right ? S_btn_rest_right : S_btn_rest_left), true, ID_TUNE_REST_APPLY});
        btns.push_back({tr(S_btn_start), !rest_offer, ID_TUNE_START});
        btns.push_back({tr(S_btn_edge), false, ID_TUNE_EDGE, kBrass});
        if (hc.edge.on) btns.push_back({tr(right ? S_btn_edge_clear_right : S_btn_edge_clear_left), false, ID_TUNE_EDGE_CLEAR});
        if (hc.center.on) btns.push_back({tr(right ? S_btn_center_clear_right : S_btn_center_clear_left), false, ID_TUNE_CENTER_CLEAR});
    } else if (review && g_tune.result.peak >= 0.03f) {
        Str label = g_tune.result.centered ? (right ? S_btn_center_apply_right : S_btn_center_apply_left)
                                           : (right ? S_btn_apply_right : S_btn_apply_left);
        btns.push_back({sub(tr(label), {{L"value", num(g_tune.result.suggested, 2)}}),
                        true, ID_TUNE_APPLY});
    } else if (st == TUNE_EDGE && (g_tune.edge.can_finish() || tune_edge_part())) {
        btns.push_back({tr(S_btn_edge_finish), false, ID_TUNE_EDGE_FINISH, kBrass});
    } else if (edge_review && short_r < kEdgeFine) {
        btns.push_back({tr(right ? S_btn_edge_apply_right : S_btn_edge_apply_left), false, ID_TUNE_EDGE_APPLY, kBrass});
    }
    if (st != TUNE_IDLE) btns.push_back({tr(S_btn_restart), false, ID_TUNE_RESET});
    // at their natural width, right to left; a button that does not fit the row
    // starts a new row above, so the later (less used) ones move up instead of
    // every label being squeezed. Only a button wider than a whole row shrinks.
    // More than two rows would reach the text above: then the smaller font.
    float room = x1 - x0;
    auto rows_for = [&](IDWriteTextFormat* f, float pad) {
        int rows = 1;
        float bx = x1;
        bool row_empty = true;
        for (auto& b : btns) {
            float w = std::fmin(measure(b.s, f) + pad, room);
            if (!row_empty && bx - w < x0) { ++rows; bx = x1; }
            bx -= w + 10;
            row_empty = false;
        }
        return rows;
    };
    bool compact = rows_for(g.f_h2, 44) > 2;
    IDWriteTextFormat* bf = compact ? g.f_body : g.f_h2;
    float pad = compact ? 32.0f : 44.0f, bh = compact ? 40.0f : 48.0f;
    float by = kH - kFootH - 24 - bh, bx = x1;
    bool row_empty = true;
    for (auto& b : btns) {
        float w = std::fmin(measure(b.s, bf) + pad, room);
        if (!row_empty && bx - w < x0) { by -= bh + 10; bx = x1; }
        draw_button(t, {bx - w, by, bx, by + bh}, b.s, b.primary, b.id, 0, b.fill, bf);
        bx -= w + 10;
        row_empty = false;
    }
}

// ---- diagnostics page ---------------------------------------------------------------------
void draw_diag(ID2D1RenderTarget* t, uint64_t now) {
    text(t, tr(S_nav_diag), g.f_title, 292, 24, kText, 400);
    float x0 = 292, x1 = kW - 32, y = 84, tw = (x1 - x0 - 24) / 3;
    // version, so a copied report or a screenshot says which build it came from
    // and the update check next to it
    {
        std::wstring s = tr(g_upd.checking ? S_upd_checking : S_upd_check);
        float w = std::fmin(measure(s, g.f_body) + 36, 360.0f);
        D2D1_RECT_F cb = {x1 - w, 26, x1, 62};
        fill_round(t, cb, 10, kCard);
        text(t, s, g.f_body, cb.left + 18, cb.top + 7, g_upd.checking ? kMuted : kText, w - 36, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (focused(ID_CHECK_UPDATE)) ring(t, cb, 10);
        region(cb, ID_CHECK_UPDATE);
        text(t, iso(std::wstring(L"ancora ") + ANCORA_VERSION), g.f_body, cb.left - 316, 33, kMuted, 300,
             DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    const LogFacts& lf = g.log;
    // the live shared state first: the log facts come from the end of SteamVR's log,
    // and a long session (Steam Link logs every few seconds) pushes the driver's
    // load lines out of the part read, while the driver runs fine
    bool live = live_now(now);
    int generation = live && g_live.snap.generation > 0 ? (int)g_live.snap.generation : lf.generation;
    bool same_gen = lf.generation == generation;   // the log's load line is this logic's
    bool driver_running = live || lf.tables > 0;
    struct Tile { Str head; std::wstring main, sub; IDWriteTextFormat* sub_font; };
    Tile tiles[3] = {
        {S_tile_driver, tr(g.registered ? (driver_running ? S_drv_loaded : S_drv_registered) : S_drv_missing),
         lf.tables > 0 ? sub(tr(S_drv_patched), {{L"n", std::to_wstring(lf.tables)}})
                       : driver_running ? std::wstring() : tr(S_drv_not_seen), g.f_small},
        {S_tile_logic, generation > 0 ? sub(tr(S_logic_gen), {{L"n", std::to_wstring(generation)}}) : tr(S_logic_none),
         generation > 0 && same_gen ? sub(tr(S_logic_loaded), {{L"time", lf.gen_time}, {L"n", std::to_wstring(lf.replayed)}})
                                    : std::wstring(), g.f_small},
        {S_tile_config, lf.config_time.empty() ? tr(S_cfg_pending) : sub(tr(S_cfg_applied), {{L"time", lf.config_time}}),
         iso(L"%LOCALAPPDATA%\\ancora\\ancora.ini"), g.f_path}};
    for (int k = 0; k < 3; ++k) {
        D2D1_RECT_F b = {x0 + k * (tw + 12), y, x0 + k * (tw + 12) + tw, y + 80};
        fill_round(t, b, 14, kCard);
        text(t, tr(tiles[k].head), g.f_small, b.left + 16, b.top + 12, kMuted, tw - 32);
        text(t, tiles[k].main, g.f_h2, b.left + 16, b.top + 30, kText, tw - 32);
        text(t, tiles[k].sub, tiles[k].sub_font, b.left + 16, b.top + 56, kMuted, tw - 32);
    }
    y += 96;

    // controller table
    D2D1_RECT_F tb = {x0, y, x1, y + 136};
    fill_round(t, tb, 14, kCard);
    float cols[7] = {x0 + 16, x0 + 260, x0 + 400, x0 + 510, x0 + 660, x1 - 110, x1 - 16};
    const Str heads[6] = {S_col_controller, S_col_inputs, S_col_thumb, S_read_reports, S_read_games, S_col_updates};
    for (int k = 0; k < 5; ++k) text(t, tr(heads[k]), g.f_small, cols[k], y + 12, kMuted, cols[k + 1] - cols[k] - 12);
    text(t, tr(heads[5]), g.f_small, cols[5] - 20, y + 12, kMuted, 114, DWRITE_TEXT_ALIGNMENT_TRAILING);
    for (int i = 0; i < 2; ++i) {
        float ry = y + 40 + i * 46;
        line(t, x0, ry, x1, ry, kLine);
        const AncoraHandState& h = g_live.snap.hand[i];
        bool tracked = live && connected(h, now);
        text(t, live && h.model[0] ? iso(widen(h.model)) : tr(i ? S_diag_right_untracked : S_diag_left_untracked),
             g.f_body, cols[0], ry + 13, live && h.model[0] ? kText : kDim, cols[1] - cols[0] - 12);
        bool silent = live && (h.tracked & 3) == 3 && !tracked;
        uint32_t ic = tracked ? kOut : silent ? kWarn : kDim;
        if (silent) {
            text(t, tr(S_inputs_silent), g.f_body, cols[1], ry + 13, ic, cols[2] - cols[1] - 12);
        } else {
            std::wstring inputs = live ? std::wstring(h.tracked & 1 ? L"x " : L"") + (h.tracked & 2 ? L"y " : L"") +
                                             (h.tracked & 4 ? L"touch" : L"")
                                       : L"--";
            text(t, inputs, g.f_mono, cols[1], ry + 14, ic, cols[2] - cols[1] - 12);
        }
        if (!tracked) text(t, L"--", g.f_mono, cols[2], ry + 14, kMuted, cols[3] - cols[2] - 12);
        else text(t, tr(thumb_label(h)), g.f_body, cols[2], ry + 13, thumb_color(h), cols[3] - cols[2] - 12);
        text(t, tracked ? fmt2(L"%+.2f %+.2f", h.raw_x, h.raw_y) : L"--", g.f_mono, cols[3], ry + 14, kRawText,
             cols[4] - cols[3] - 12);
        text(t, tracked ? fmt2(L"%+.2f %+.2f", h.out_x, h.out_y) : L"--", g.f_mono, cols[4], ry + 14, kOut,
             cols[5] - cols[4] - 12);
        if (live && g_live.rate[i] < 1) text(t, tr(S_rate_idle), g.f_body, cols[5] - 20, ry + 13, kText, 114,
                                             DWRITE_TEXT_ALIGNMENT_TRAILING);
        else text(t, live ? fmt1(L"%.0f/s", g_live.rate[i]) : L"--", g.f_mono, cols[5] - 20, ry + 14, kText, 114,
                  DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    y += 152;

    // one-handed play: hidden until the extra pages are unlocked (8 clicks on the
    // rail's logo, panel_extras.h), same switch-plus-tip as the Status page's center
    // point check, just placed here so the rail and its fixed-pixel layout stay as they are
    if (g.cfg.extras) {
        D2D1_RECT_F mr = {x0, y, x1, y + 44};
        fill_round(t, mr, 12, kWell);
        text(t, tr(S_set_mirror), g.f_body, mr.left + 18, mr.top + 11,
             g.cfg.mirror_right_on_left_click ? kText : kMuted, (x1 - x0) - 36 - 46 - 8);
        draw_switch(t, mr.right - 12 - 46, mr.top + 9, g.cfg.mirror_right_on_left_click, kBrass);
        if (focused(ID_MIRROR)) ring(t, mr, 12);
        region(mr, ID_MIRROR);
        tip(mr, S_tip_mirror, ID_MIRROR, 0);
        y += 56;
    }

    // log tail: SteamVR's own lines, left to right in every language
    D2D1_RECT_F lb = {x0, y, x1, kH - kFootH - 24 - 64};
    fill_round(t, lb, 14, kNav);
    float hw = lb.right - lb.left - 32;
    int missing = g.lang.missing();
    if (missing && g.lang.info.code != L"en") {
        // untranslated strings are shown in English; say so where people look for problems
        std::wstring m = sub(tr(S_lang_missing), {{L"name", g.lang.info.name}, {L"n", std::to_wstring(missing)}});
        text(t, m, g.f_small, lb.left + 16, lb.top + 10, kWarn, hw, DWRITE_TEXT_ALIGNMENT_TRAILING);
        hw = hw - std::fmin(hw * 0.6f, measure(m, g.f_small)) - 16;
    }
    text(t, tr(S_log_title), g.f_small, lb.left + 16, lb.top + 10, kMuted, hw);
    size_t n = lf.lines.size(), rows = (size_t)((lb.bottom - lb.top - 36) / 19), first = n > rows ? n - rows : 0;
    t->PushAxisAlignedClip(D2D1::RectF(lb.left + 8, lb.top + 30, lb.right - 8, lb.bottom - 6), D2D1_ANTIALIAS_MODE_ALIASED);
    float ly = lb.top + 32;
    for (size_t k = first; k < n; ++k, ly += 19) text(t, lf.lines[k], g.f_mono, lb.left + 16, ly, kMuted, 3000);
    if (!n) text(t, tr(S_log_empty), g.f_body, lb.left + 16, ly, kDim, lb.right - lb.left - 32);
    t->PopAxisAlignedClip();

    // actions
    float by = kH - kFootH - 24 - 48, bx = x0;
    auto button_left = [&](const std::wstring& s, Id id) {
        float w = measure(s, g.f_h2) + 44;
        draw_button(t, {bx, by, bx + w, by + 48}, s, false, id);
        bx += w + 10;
    };
    button_left(tr(S_btn_copy), ID_COPY);
    button_left(tr(S_btn_open_cfg), ID_OPEN_CFG);
    button_left(tr(S_btn_open_log), ID_OPEN_LOG);
}
