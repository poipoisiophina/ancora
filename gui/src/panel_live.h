// panel_live.h
// Part of ancora_panel.cpp: the live state the logic dll publishes.
// Not a header of its own: ancora_panel.cpp includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- live state from the driver ---------------------------------------------------------
struct Live {
    HANDLE map = nullptr;
    const AncoraState* view = nullptr;
    AncoraState snap{};
    bool valid = false;
    uint32_t last_updates[2] = {0, 0};
    float rate[2] = {0, 0};
    uint64_t rate_tick = 0;
};

Live g_live;
bool g_fake = false;

void live_poll() {
    if (g_fake) return;
    if (!g_live.view) {
        g_live.map = OpenFileMappingA(FILE_MAP_READ, FALSE, ANCORA_STATE_NAME);
        if (!g_live.map) { g_live.valid = false; return; }
        g_live.view = (const AncoraState*)MapViewOfFile(g_live.map, FILE_MAP_READ, 0, 0, sizeof(AncoraState));
        if (!g_live.view) { CloseHandle(g_live.map); g_live.map = nullptr; g_live.valid = false; return; }
    }
    AncoraState s{};
    bool got = false;
    for (int tries = 0; tries < 8; ++tries) {
        uint32_t a = g_live.view->seq;
        if (a & 1) continue;
        std::memcpy(&s, (const void*)g_live.view, sizeof(s));
        MemoryBarrier();
        if (g_live.view->seq == a) { s.seq = a; got = true; break; }
    }
    if (!got) return;   // the driver was writing all 8 times: keep the last whole snapshot
    g_live.valid = s.magic == ANCORA_STATE_MAGIC && s.version == ANCORA_STATE_VERSION;
    g_live.snap = s;
}

bool live_now(uint64_t now) { return g_live.valid && now - g_live.snap.tick_ms < 1500; }

// the Steam Link driver streams stick values continuously, so silence means the
// controller dropped out (battery, sleep); checked on the existing redraws only
const uint64_t kSilentMs = 5000;

bool connected(const AncoraHandState& h, uint64_t now) {
    return (h.tracked & 3) == 3 && h.last_update_ms && now - h.last_update_ms < kSilentMs;
}

// thumb sensor column: no sensor, ignored (the gate's fallback is on), on or off
Str thumb_label(const AncoraHandState& h) {
    if (!(h.tracked & 4)) return S_thumb_no_sensor;
    if (h.gate_suspect) return S_thumb_suspect;
    return h.touch ? S_thumb_on : S_thumb_off;
}
uint32_t thumb_color(const AncoraHandState& h) { return h.gate_suspect ? kWarn : h.touch ? kBrass : kMuted; }

void fake_state(uint64_t now) {
    AncoraState& s = g_live.snap;
    s.magic = ANCORA_STATE_MAGIC; s.version = ANCORA_STATE_VERSION;
    s.tick_ms = now; s.enable = 1; s.generation = 3;
    float t = (now % 100000) / 1000.0f;
    AncoraHandState& l = s.hand[0];
    l.enable = 1; l.touch_gate = 1; l.deadzone = 0.0f;
    l.raw_x = 0.16f + 0.04f * std::sin(t * 1.7f); l.raw_y = 0.38f + 0.05f * std::cos(t * 1.3f);
    l.out_x = 0; l.out_y = 0; l.touch = 0; l.tracked = 7; l.gated = 1; l.updates = (uint32_t)(t * 500);
    strcpy_s(l.model, "Oculus Quest3 (Left Controller)");
    l.last_update_ms = now;
    l.rest_count = 16; l.rest_x = 0.15f; l.rest_y = 0.33f; l.rest_spread = 0.21f;   // rests scattered
    AncoraHandState& r = s.hand[1];
    r.enable = 1; r.touch_gate = 0; r.deadzone = 0.20f; r.average_ms = 100;
    r.raw_x = 0.62f * std::cos(t * 0.4f + 0.9f); r.raw_y = 0.62f * std::sin(t * 0.4f + 0.9f);
    r.out_x = r.raw_x * 0.775f; r.out_y = r.raw_y * 0.775f;   // (0.62 - 0.20) / 0.80 / 0.62
    r.touch = 1; r.tracked = 7; r.gated = 0; r.updates = (uint32_t)(t * 500);
    strcpy_s(r.model, "Oculus Quest3 (Right Controller)");
    r.last_update_ms = now;
    r.rest_count = 20; r.rest_moved = 1; r.rest_x = 0.30f; r.rest_y = -0.13f;   // settled away from its center
    g_live.valid = true;
}
