// panel_live.h
// Part of ancora_panel.h: the live state the logic dll publishes.
// Not a header of its own: ancora_panel.h includes the panel_*.h parts in order,
// inside its unnamed namespace, as one translation unit.

// ---- live state from the driver ---------------------------------------------------------
struct Live {
    HANDLE map = nullptr;
    const AncoraState* view = nullptr;
    AncoraState snap{};
    bool valid = false;
    uint32_t version = 0;               // of the state the driver publishes, 0 = none seen
    uint32_t last_updates[2] = {0, 0};
    float rate[2] = {0, 0};
    uint64_t rate_tick = 0;
};

Live g_live;

void live_poll() {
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
    g_live.version = s.magic == ANCORA_STATE_MAGIC ? s.version : 0;
    g_live.snap = g_live.valid ? s : AncoraState{};   // another version's fields mean something else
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
