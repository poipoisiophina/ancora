// ancora_logic.cpp
// Hot swappable ancora behaviour, loaded by driver_ancora.dll. Tracks each
// hand's /input/joystick/{x,y,touch} components and rewrites stick values per
// ancora.ini, in this order (ancora_output.h): touch gate (thumb off the cap ->
// 0,0), optional moving average, optional center offset, optional deadzone (in
// its shape) and edge stretch, optional curve.
// Publishes live state to shared memory for the ancora panel.
// Rebuild this dll while SteamVR runs; the loader swaps it in.

#include <openvr_driver.h>
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <mutex>
#include <thread>
#include <string>
#include "ancora_host_api.h"
#include "ancora_state.h"
#include "ancora_average.h"
#include "ancora_edge.h"
#include "ancora_learn.h"
#include "ancora_output.h"
#include "ancora_config.h"
#include "ancora_ini_io.h"
#include "ancora_rest.h"

using namespace vr;

namespace {

const AncoraHost* H = nullptr;

// per hand values: index 0 left, 1 right
struct Config {
    bool  enable        = false;           // master switch; false passes everything through
    bool  hand[2]       = {true, true};    // correct this stick at all
    bool  touch_gate[2] = {true, true};
    float deadzone[2]   = {0.0f, 0.0f};
    CenterOffset center[2];                // rest point moved back to 0,0, off unless measured
    DeadzoneShape deadzone_shape[2];       // share of the deadzone per direction, off = round
    float curve[2]      = {0.0f, 0.0f};    // response curve, 0 = off
    int   average_ms[2] = {0, 0};          // moving average window, 0 = off
    EdgeReach edge[2];                     // edge stretch in use, off unless measured and on
    float edge_full[2]  = {kEdgeFullDefault, kEdgeFullDefault};   // share of the reach for full output
    bool  edge_typical[2] = {false, false};   // learn the typical push, not the furthest
    bool  center_check = false;               // rest point watch on (ancora_rest.h)
};

struct Stick {
    // 0 = not found; written under g_mu, read by on_scalar/on_bool before they take it
    std::atomic<uint64_t> hx{0}, hy{0}, ht{0};
    uint64_t container = 0;            // the device the three handles belong to
    float raw_x = 0, raw_y = 0;
    bool  touch = false;
    void* iface = nullptr;
    uint64_t last_ms = 0;               // last update from the controller driver
    StickPair pair;                     // whole x/y pairs (ancora_learn.h)
    RestWatch rest;                     // where it settles with the thumb off (ancora_rest.h)
    bool  rest_logged = false;          // "rest point moved" said once
    EdgeLearnState learn;               // edge learning during play
    StickAverage avg;
    TouchGate gate;                     // debounce and suspect sensor (ancora_output.h)
    float sent_x = 0, sent_y = 0;       // last values games received
    bool  sent = false;                 // sent_x/sent_y hold real values
    bool  was_closed = false;           // gate state at the last push
};

const char* kHand[2] = {"left", "right"};
std::mutex g_mu;
Config g_cfg;
Stick g_s[2];
std::wstring g_ini;
std::string g_ini_utf8;
FILETIME g_ini_time{};
uint64_t g_last_check = 0;
uint64_t g_start_ms = 0;
bool g_missing_warned[2] = {false, false};
uint32_t g_updates[2] = {0, 0};
std::string g_model[2];

const uint64_t kConfigPollMs = 250;
const uint64_t kMissingWarnMs = 20000;   // no stick seen this long after start: say so once

HANDLE g_state_map = nullptr;
AncoraState* g_state = nullptr;

void log(const std::string& s) { H->log(s.c_str()); }

std::string str_prop(uint64_t c, ETrackedDeviceProperty p) {
    char buf[256]{};
    H->get_string_prop(c, p, buf, sizeof(buf));
    return buf;
}

// -1 not a hand controller, 0 left, 1 right
int hand_of(uint64_t c) {
    int32_t role = H->get_int_prop(c, Prop_ControllerRoleHint_Int32);
    if (role == TrackedControllerRole_LeftHand) return 0;
    if (role == TrackedControllerRole_RightHand) return 1;
    std::string id = str_prop(c, Prop_ModelNumber_String) + " " + str_prop(c, Prop_RegisteredDeviceType_String);
    if (id.find("Left") != std::string::npos) return 0;
    if (id.find("Right") != std::string::npos) return 1;
    return -1;
}

// GetTickCount64 steps every 15 ms or so, too coarse for the gate and the average
double now_precise_ms() {
    static const double ms_per_tick = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000.0 / f.QuadPart; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart * ms_per_tick;
}

// no touch component found -> never gate on touch, so the stick cannot lock
bool gate_closed(const Stick& s, int i, double now) { return g_cfg.touch_gate[i] && s.ht && s.gate.closed(now); }

bool correcting(int i) { return g_cfg.enable && g_cfg.hand[i]; }

// feed the current raw position to the average; emptied while it is unused, so
// old positions never leak in when the gate opens; g_mu held
void update_average(Stick& s, int i, double now) {
    if (!correcting(i) || g_cfg.average_ms[i] <= 0 || gate_closed(s, i, now)) {
        s.avg.reset();
        return;
    }
    s.avg.add(s.raw_x, s.raw_y, now, g_cfg.average_ms[i]);
}

void output(const Stick& s, int i, double now, float& x, float& y) {
    StickSettings st;
    st.correct = correcting(i);
    st.deadzone = g_cfg.deadzone[i];
    st.center = g_cfg.center[i];
    st.deadzone_shape = g_cfg.deadzone_shape[i];
    st.curve = g_cfg.curve[i];
    st.edge = g_cfg.edge[i];
    st.edge_full = g_cfg.edge_full[i];
    stick_output(st, gate_closed(s, i, now), s.avg.count > 0, s.avg.avg_x(), s.avg.avg_y(), s.raw_x, s.raw_y, x, y);
}

// the stick settles further than kRestMoved from its saved center (0,0 without
// one); x, y: the settled rest point, or 0,0 while there is none yet; g_mu held
bool rest_moved(int i, float& x, float& y) {
    const CenterOffset& c = g_cfg.center[i];
    return g_s[i].rest.moved(c.on ? c.x : 0.0f, c.on ? c.y : 0.0f, x, y);
}

// a let-go gave a rest sample: say once when the stick has settled somewhere
// else, and again after it is back near its center; g_mu held
void note_rest(int i) {
    float x, y;
    bool moved = rest_moved(i, x, y);
    if (moved == g_s[i].rest_logged) return;
    g_s[i].rest_logged = moved;
    char line[160];
    if (moved)
        std::snprintf(line, sizeof(line), "%s stick now rests at %.3f,%.3f with the thumb off, away from its center",
                      kHand[i], x, y);
    else
        std::snprintf(line, sizeof(line), "%s stick rests at its center again", kHand[i]);
    log(line);
}

// copy current state to shared memory for the panel; g_mu held
void publish() {
    if (!g_state) return;
    double now = now_precise_ms();
    g_state->seq = g_state->seq + 1;   // odd: write in progress
    MemoryBarrier();
    g_state->tick_ms = GetTickCount64();
    g_state->enable  = g_cfg.enable;
    for (int i = 0; i < 2; ++i) {
        const Stick& s = g_s[i];
        AncoraHandState& h = g_state->hand[i];
        h.enable = g_cfg.hand[i];
        h.touch_gate = g_cfg.touch_gate[i];
        h.deadzone = g_cfg.deadzone[i];
        h.average_ms = (uint32_t)g_cfg.average_ms[i];
        h.raw_x = s.raw_x; h.raw_y = s.raw_y;
        output(s, i, now, h.out_x, h.out_y);
        h.touch = s.touch;
        h.tracked = (s.hx ? 1u : 0u) | (s.hy ? 2u : 0u) | (s.ht ? 4u : 0u);
        bool moving = s.raw_x != 0.0f || s.raw_y != 0.0f;
        h.gated = moving && h.out_x == 0.0f && h.out_y == 0.0f;
        h.updates = g_updates[i];
        h.last_update_ms = s.last_ms;
        h.pair_seq = s.pair.seq; h.pair_x = s.pair.x; h.pair_y = s.pair.y;
        h.gate_suspect = s.ht && g_cfg.touch_gate[i] && s.gate.suspect;
        // center point check off: nothing watched, nothing to offer
        h.rest_count = 0; h.rest_moved = 0; h.rest_settled = 0;
        h.rest_x = h.rest_y = h.rest_spread = 0;
        if (g_cfg.center_check) {
            h.rest_count = (uint32_t)s.rest.count;
            h.rest_moved = rest_moved(i, h.rest_x, h.rest_y) ? 1u : 0u;
            float rx, ry;
            h.rest_settled = g_s[i].rest.rest(rx, ry) ? 1u : 0u;
            g_s[i].rest.approx(rx, ry, h.rest_spread);
            if (h.rest_settled) h.rest_spread = 0;
        }
        strncpy_s(h.model, g_model[i].c_str(), _TRUNCATE);
    }
    MemoryBarrier();
    g_state->seq = g_state->seq + 1;   // even: consistent
}

void open_state(uint32_t generation) {
    static_assert(sizeof(AncoraState) <= ANCORA_STATE_BYTES, "state must fit the section");
    g_state_map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ANCORA_STATE_BYTES,
                                     L"" ANCORA_STATE_NAME);
    if (!g_state_map) { log("state shared memory failed " + std::to_string(GetLastError())); return; }
    g_state = (AncoraState*)MapViewOfFile(g_state_map, FILE_MAP_WRITE, 0, 0, ANCORA_STATE_BYTES);
    if (!g_state) { CloseHandle(g_state_map); g_state_map = nullptr; return; }
    g_state->magic = ANCORA_STATE_MAGIC;
    g_state->version = ANCORA_STATE_VERSION;
    g_state->generation = generation;
    // a previous instance stopped mid write: start from a consistent (even) count
    if (g_state->seq & 1) g_state->seq = g_state->seq + 1;
}

void close_state() {
    if (g_state) UnmapViewOfFile(g_state);
    if (g_state_map) CloseHandle(g_state_map);
    g_state = nullptr; g_state_map = nullptr;
}

// re-send both axes, after a change that does not come with a stick update
// (touch, config, the gate's debounce running out, the average settling); g_mu held
void repush(int i, double dt, double now) {
    Stick& s = g_s[i];
    s.was_closed = gate_closed(s, i, now);
    if (!s.iface || !s.hx || !s.hy) return;
    float x, y;
    output(s, i, now, x, y);
    H->send_scalar(s.iface, s.hx, x, dt);
    H->send_scalar(s.iface, s.hy, y, dt);
    s.sent_x = x; s.sent_y = y; s.sent = true;
}

void load_config(bool force) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &fa)) {
        if (force) log("no config at " + g_ini_utf8 + ", disabled");
        return;
    }
    if (!force && CompareFileTime(&fa.ftLastWriteTime, &g_ini_time) == 0) return;
    std::string text;
    if (!ancfg::read_file(g_ini, text)) return;   // retried on the next poll
    g_ini_time = fa.ftLastWriteTime;
    ancfg::Config f = ancfg::parse(text);
    Config c;
    std::string edge_text[2];
    c.enable = f.enable;
    c.center_check = f.center_check;
    for (int i = 0; i < 2; ++i) {
        const ancfg::HandConfig& h = f.hand[i];
        c.hand[i] = h.enable;
        c.touch_gate[i] = h.touch_gate;
        c.deadzone[i] = h.deadzone;
        c.center[i] = h.center;
        c.deadzone_shape[i] = h.deadzone_shape;
        c.curve[i] = h.curve;
        c.average_ms[i] = h.average_ms;
        c.edge[i] = ancfg::effective_edge(h);
        c.edge_full[i] = h.edge_full;
        c.edge_typical[i] = h.edge_typical;
        if (h.edge_bad) log(std::string(kHand[i]) + "_edge unreadable, edge stretch off");
        edge_text[i] = ancfg::get(text, (std::string(kHand[i]) + "_edge").c_str());
    }
    std::lock_guard<std::mutex> lk(g_mu);
    for (int i = 0; i < 2; ++i) g_s[i].learn.reload(c.edge[i], g_cfg.edge[i], edge_text[i], f.hand[i].edge_base);
    // center point check switched off: the watch pauses, keeping its let-gos, so
    // switching it on again carries on counting from there (ancora_rest.h)
    if (!c.center_check)
        for (int i = 0; i < 2; ++i) g_s[i].rest.pause();
    g_cfg = c;
    double now = now_precise_ms();
    for (int i = 0; i < 2; ++i) { update_average(g_s[i], i, now); repush(i, 0, now); }
    publish();
    char line[400];
    std::snprintf(line, sizeof(line),
                  "config enable=%d center_check=%d left=%d gate=%d avg=%dms dz=%.2f%s center=%.3f,%.3f edge=%.2f full=%.2f%s curve=%.2f "
                  "right=%d gate=%d avg=%dms dz=%.2f%s center=%.3f,%.3f edge=%.2f full=%.2f%s curve=%.2f",
                  c.enable, c.center_check, c.hand[0], c.touch_gate[0], c.average_ms[0], c.deadzone[0], c.deadzone_shape[0].on ? " shaped" : "",
                  c.center[0].x, c.center[0].y,
                  c.edge[0].on ? c.edge[0].r[edge_shortest(c.edge[0])] : 0.0f, c.edge_full[0],
                  c.edge_typical[0] ? " typical" : "", c.curve[0],
                  c.hand[1], c.touch_gate[1], c.average_ms[1], c.deadzone[1], c.deadzone_shape[1].on ? " shaped" : "",
                  c.center[1].x, c.center[1].y,
                  c.edge[1].on ? c.edge[1].r[edge_shortest(c.edge[1])] : 0.0f, c.edge_full[1],
                  c.edge_typical[1] ? " typical" : "", c.curve[1]);
    log(line);
}

// ---- callbacks ---------------------------------------------------------------
void on_create(int kind, uint64_t c, const char* name, uint64_t h, void* iface) {
    bool x = kind == ANCORA_SCALAR && std::strcmp(name, "/input/joystick/x") == 0;
    bool y = kind == ANCORA_SCALAR && std::strcmp(name, "/input/joystick/y") == 0;
    bool t = kind == ANCORA_BOOL && std::strcmp(name, "/input/joystick/touch") == 0;
    if (!x && !y && !t) return;
    int i = hand_of(c);
    if (i < 0) return;
    std::lock_guard<std::mutex> lk(g_mu);
    Stick& s = g_s[i];
    // x, y and touch must come from one device: a second device (an emulator, a
    // second runtime) creating inputs for the same hand starts a fresh slot, so its
    // handles never mix with the first one's
    if (s.container != c) {
        s.hx = 0; s.hy = 0; s.ht = 0;
        s.iface = nullptr;
        s.container = c;
    }
    if (x) s.hx = h;
    if (y) s.hy = h;
    if (t) s.ht = h;
    if (x || y) s.iface = iface;
    g_model[i] = str_prop(c, Prop_ModelNumber_String);
    publish();
    log(std::string("tracking ") + kHand[i] + " " + name + " of " + str_prop(c, Prop_ModelNumber_String));
}

void on_bool(void*, uint64_t h, bool* v, double dt) {
    for (int i = 0; i < 2; ++i) {
        if (!g_s[i].ht || h != g_s[i].ht) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        Stick& s = g_s[i];
        s.last_ms = GetTickCount64();
        if (*v != s.touch) {
            double now = now_precise_ms();
            s.touch = *v;
            s.gate.on_touch(*v, now);
            update_average(s, i, now);
            repush(i, dt, now);
            publish();
        }
    }
}

// edge learning during play (ancora_edge.h); saved to the ini kEdgeSaveMs after
// the last change; g_mu held. The stretch acts on the centered stick, so it
// learns from centered pairs too
// what the thumb gate's fallback found (ancora_output.h); g_mu held. The caller's
// output step sends the result, or on_frame's change check does.
void gate_event(int i, int e) {
    if (e == GATE_SUSPECT)
        log(std::string(kHand[i]) + " stick held at the rim while the thumb sensor reads off: "
            "gate paused until the sensor reads touch again");
    else if (e == GATE_STUCK)
        log(std::string(kHand[i]) + " stick frozen at the rim with the thumb sensor off: "
            "stuck, not a thumb, gate closed again");
}

void learn_edge(int i, double now) {
    if (!correcting(i) || !g_cfg.edge[i].on) return;
    float x, y;
    center_map(g_cfg.center[i], g_s[i].pair.x, g_s[i].pair.y, x, y);
    g_s[i].learn.on_pair(g_cfg.edge[i], x, y, now, g_cfg.edge_typical[i]);
}

// write learned reach to the ini once the stick has stopped changing it; the
// file change reloads the config, which then holds the same values
void save_learned(double now) {
    for (int i = 0; i < 2; ++i) {
        EdgeReach edge, best;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (!g_s[i].learn.save_due(now)) continue;
            g_s[i].learn.dirty = false;
            edge = g_cfg.edge[i];
            best = g_s[i].learn.best;
        }
        if (!edge.on) continue;
        if (ancfg::set_edge(g_ini, i, edge, best)) {
            log(std::string(kHand[i]) + " edge learned during play, saved");
        } else {
            // kept for the next try; the ini lock or the file was busy
            std::lock_guard<std::mutex> lk(g_mu);
            g_s[i].learn.dirty = true;
            log(std::string(kHand[i]) + " edge save failed " + std::to_string(GetLastError()) + ", will retry");
        }
    }
}

// file work (saving learned reach, reading the config) runs here, on its own
// thread, so a slow disk or a held ini lock never stalls SteamVR's frame
std::thread g_worker;
HANDLE g_worker_stop = nullptr;

void worker() {
    while (WaitForSingleObject(g_worker_stop, (DWORD)kConfigPollMs) == WAIT_TIMEOUT) {
        save_learned(now_precise_ms());
        load_config(false);
    }
}

int32_t on_scalar(void* iface, uint64_t h, float* v, double dt) {
    for (int i = 0; i < 2; ++i) {
        Stick& s = g_s[i];
        bool is_x = s.hx && h == s.hx, is_y = s.hy && h == s.hy;
        if (!is_x && !is_y) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        double now = now_precise_ms();
        (is_x ? s.raw_x : s.raw_y) = *v;
        if (s.pair.update(is_x, *v)) {
            learn_edge(i, now);
            // the touch sensor itself, not the gate setting: thumb off is thumb off
            if (g_cfg.center_check && s.ht && s.rest.feed(s.pair.x, s.pair.y, s.gate.closed(now), now)) note_rest(i);
        }
        if (s.ht) gate_event(i, s.gate.on_stick(std::sqrt(s.raw_x * s.raw_x + s.raw_y * s.raw_y), now, s.raw_x, s.raw_y));
        update_average(s, i, now);
        float x, y;
        output(s, i, now, x, y);
        *v = is_x ? x : y;
        // every send happens under g_mu, so the order of values a game receives is the
        // order they were computed in, whichever thread computed them
        // the deadzone, edge stretch and gate depend on both axes: when this update
        // changed what the other axis should be, send that too, since a driver that
        // only sends changed axes would leave it stale
        float other = is_x ? y : x;
        float& other_sent = is_x ? s.sent_y : s.sent_x;
        if (s.iface && s.hx && s.hy && (!s.sent || other != other_sent)) {
            H->send_scalar(s.iface, is_x ? s.hy : s.hx, other, dt);
            other_sent = other;
        }
        (is_x ? s.sent_x : s.sent_y) = *v;
        s.sent = true;
        s.was_closed = gate_closed(s, i, now);
        ++g_updates[i];
        s.last_ms = GetTickCount64();
        publish();
        return H->send_scalar(iface, h, *v, dt);
    }
    return -1;
}

void on_frame() {
    double now = now_precise_ms();
    for (int i = 0; i < 2; ++i) {
        std::lock_guard<std::mutex> lk(g_mu);
        Stick& s = g_s[i];
        // a stick frozen at its rim sends no new values from a driver that only
        // sends changes: the stuck check (ancora_output.h) has to run here too
        if (s.ht && s.gate.suspect)
            gate_event(i, s.gate.on_stick(std::sqrt(s.raw_x * s.raw_x + s.raw_y * s.raw_y), now, s.raw_x, s.raw_y));
        // keep the average moving when a driver only sends changes: a stick that
        // stopped must still settle on its real position
        if (s.avg.count) { update_average(s, i, now); repush(i, 0, now); }
        // the gate's release debounce ran out with no update from the controller
        else if (gate_closed(s, i, now) != s.was_closed) { update_average(s, i, now); repush(i, 0, now); publish(); }
    }
    uint64_t tick = GetTickCount64();
    if (tick - g_last_check >= kConfigPollMs) {
        g_last_check = tick;
        std::lock_guard<std::mutex> lk(g_mu);
        // components a controller driver created before ancora loaded are never seen
        for (int i = 0; i < 2; ++i)
            if (!g_missing_warned[i] && !g_s[i].hx && tick - g_start_ms >= kMissingWarnMs) {
                g_missing_warned[i] = true;
                log(std::string("no ") + kHand[i] + " stick seen yet: the controller is off, or its driver "
                    "created its inputs before ancora loaded (restart SteamVR with the controller on)");
            }
        // heartbeat, so the panel can tell an idle stick from a stopped driver
        publish();
    }
}

bool g_quiesced = false;

// stops the worker and saves a learned reach not saved yet. The loader calls this
// before it takes its exclusive lock: both can wait on the ini lock for seconds,
// and while the exclusive lock is held every driver's input updates wait too. A
// reach learned between this call and shutdown() is not saved
void quiesce() {
    if (g_quiesced) return;
    g_quiesced = true;
    if (g_worker.joinable()) {
        SetEvent(g_worker_stop);
        g_worker.join();
    }
    if (g_worker_stop) { CloseHandle(g_worker_stop); g_worker_stop = nullptr; }
    save_learned(now_precise_ms() + kEdgeSaveMs);
}

void start(uint32_t generation) {
    g_quiesced = false;
    g_start_ms = GetTickCount64();
    open_state(generation);
    load_config(true);
    g_worker_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_worker_stop) g_worker = std::thread(worker);
}

void shutdown() {
    // normally already done by quiesce(); the worker must be gone before g_mu is taken
    quiesce();
    // hand the sticks back unfiltered so nothing stays parked at 0
    std::lock_guard<std::mutex> lk(g_mu);
    g_cfg.enable = false;
    double now = now_precise_ms();
    for (int i = 0; i < 2; ++i) { g_s[i].avg.reset(); repush(i, 0, now); }
    publish();
    close_state();
    log("logic shutdown");
}

const AncoraLogic kLogic{ANCORA_API_VERSION, start, on_create, on_bool, on_scalar, on_frame, quiesce, shutdown};

std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

} // namespace

// checks the host and finds the config; touches no shared state (see start)
extern "C" __declspec(dllexport) const AncoraLogic* ancora_logic_init(const AncoraHost* host) {
    if (!host || host->version != ANCORA_API_VERSION) return nullptr;
    H = host;
    // config lives two levels above the driver root: %LOCALAPPDATA%\ancora\ancora.ini
    std::string top(host->driver_dir);
    for (int up = 0; up < 2; ++up) top = top.substr(0, top.find_last_of("\\/"));
    g_ini_utf8 = top + "\\ancora.ini";
    g_ini = widen(g_ini_utf8);
    log("config file " + g_ini_utf8);
    return &kLogic;
}
