// ancora_logic_test.cpp
// Tests the logic dll's glue the way SteamVR drives it: ancora_logic.cpp is compiled
// in with a fake host (the AncoraHost the loader hands over), and its callbacks are
// called as driver_ancora.cpp calls them, also from several threads at once: the
// thumb gate on live updates, config reloads by the worker thread, edge learning
// saved over the edge it started from only, ancora.learn, a second device for one
// hand, no lost or reordered values under concurrent updates, the mouse stick's
// thread with a fake panel writing its block, and the gamepads' thread on a pad list
// the test sets (no real pad is read).
// Works in a temp folder with shared memory names and an ini lock name of its own,
// so a running SteamVR with ancora installed is not touched. build_driver.bat builds
// and runs it before it builds the logic dll; exit code 0 = all pass.

#define ANCORA_STATE_NAME "Local\\ancora_state_logic_test"
#define ANCORA_INI_MUTEX L"Local\\ancora_ini_logic_test"
#define ANCORA_MOUSE_NAME "Local\\ancora_mouse_logic_test"
#define ANCORA_MOUSE_EVENT "Local\\ancora_mouse_logic_test_changed"
#include "../driver/src/ancora_logic.cpp"

#include <cstdarg>
#include <map>
#include <vector>

namespace {

int g_fails = 0, g_count = 0;

void check(bool ok, const char* what, const char* fmt = nullptr, ...) {
    ++g_count;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (ok) return;
    ++g_fails;
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        std::printf("     ");
        std::vprintf(fmt, ap);
        std::printf("\n");
        va_end(ap);
    }
}

// ---- the fake host -------------------------------------------------------------------
std::mutex g_fake_mu;
std::map<uint64_t, float> g_last;             // last value sent per handle
std::map<uint64_t, std::vector<float>> g_seq; // every value sent per handle, when recording
bool g_record = false;
std::vector<std::string> g_logs;

void f_log(const char* m) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    g_logs.push_back(m);
}

// containers 1 and 3 are left controllers, 2 and 4 right ones
int32_t f_int(uint64_t c, int32_t p) {
    if (p != Prop_ControllerRoleHint_Int32) return 0;
    return c == 2 || c == 4 ? TrackedControllerRole_RightHand : c == 1 || c == 3 ? TrackedControllerRole_LeftHand : 0;
}

uint32_t f_str(uint64_t c, int32_t p, char* buf, uint32_t n) {
    std::string s;
    if (p == Prop_ModelNumber_String) s = c == 2 || c == 4 ? "Test (Right Controller)" : "Test (Left Controller)";
    if (p == Prop_SerialNumber_String) s = "SER" + std::to_string(c);
    if (n) strncpy_s(buf, n, s.c_str(), _TRUNCATE);
    return (uint32_t)s.size() + 1;
}

int32_t f_send(void*, uint64_t h, float v, double) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    g_last[h] = v;
    if (g_record) g_seq[h].push_back(v);
    return 0;
}

void f_bool(void*, uint64_t, bool, double) {}

float last(uint64_t h) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    auto it = g_last.find(h);
    return it == g_last.end() ? -99.0f : it->second;
}

bool logged(const char* part) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    for (auto& l : g_logs) if (l.find(part) != std::string::npos) return true;
    return false;
}

// left controller 1: x 11, y 12, touch 13; left controller 3: 31, 32, 33
void* const kIface = (void*)0x1000;
const uint64_t LX = 11, LY = 12, LT = 13;

int32_t axis(uint64_t h, float v) { return kLogic.on_scalar(kIface, h, &v, 0); }
void touch(bool on) { bool v = on; kLogic.on_bool(kIface, LT, &v, 0); }

std::wstring g_dir, g_ini_path;

void write_ini(const std::string& text) { ancfg::write_file(g_ini_path, text); }

std::string read_ini() {
    std::string t;
    ancfg::read_file(g_ini_path, t);
    return t;
}

// waits until cond holds (the worker reads the ini every 250 ms), up to ms
template <class F>
bool wait_for(F cond, int ms = 3000) {
    for (int t = 0; t < ms; t += 10) {
        if (cond()) return true;
        Sleep(10);
        kLogic.on_frame();
    }
    return cond();
}

std::string edge_text(float r) {
    EdgeReach e;
    e.on = true;
    for (float& v : e.r) v = r;
    return edge_format(e);
}

// a push held toward +x at m, as whole pairs, long enough for edge learning
void push_right(float m) {
    for (int k = 0; k < 14; ++k) {
        axis(LX, m);
        axis(LY, 0.0f);
        Sleep(3);
    }
}

void instance(uint32_t gen) {
    std::string dir = ancfg::utf8(g_dir) + "\\driver\\ancora";
    static std::string keep;
    keep = dir;
    static AncoraHost host;
    host = AncoraHost{ANCORA_API_VERSION, keep.c_str(), f_log, f_int, f_str, f_send, f_bool};
    check(ancora_logic_init(&host) == &kLogic, "logic: init accepts the host and finds the config");
    kLogic.start(gen);
}

void test_gate_and_config() {
    ancfg::Config c;
    c.enable = true;
    write_ini(ancfg::format(c));
    instance(1);
    kLogic.on_create(ANCORA_SCALAR, 1, "/input/joystick/x", LX, kIface);
    kLogic.on_create(ANCORA_SCALAR, 1, "/input/joystick/y", LY, kIface);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/joystick/touch", LT, kIface);
    float v = 0.5f;
    check(kLogic.on_scalar(kIface, 999, &v, 0) == -1 && v == 0.5f, "logic: a component it does not track passes through");
    check(axis(LX, 0.5f) == 0 && last(LX) == 0.0f && last(LY) == 0.0f,
          "logic: thumb never on, a drifting stick reads 0,0", "x %.3f y %.3f", last(LX), last(LY));
    touch(true);
    check(last(LX) == 0.5f, "logic: thumb on, the stick passes at once (no new reading needed)", "x %.3f", last(LX));
    touch(false);
    check(last(LX) == 0.5f, "logic: thumb off, the gate waits out the sensor flicker first");
    check(wait_for([] { return last(LX) == 0.0f; }, 500), "logic: the gate closes after the debounce, from on_frame alone");
    // the worker picks up a new ini: the left hand switched off passes the raw value
    std::string t = read_ini();
    write_ini(ancfg::set(t, "left", "0"));
    check(wait_for([] { return last(LX) == 0.5f; }), "logic: a config change is applied by the worker and sent at once",
          "x %.3f", last(LX));
    write_ini(t);
    check(wait_for([] { return last(LX) == 0.0f; }), "logic: and switched on again");
}

void test_learned_edge_kept_from_panel() {
    // the stretch on with a measured edge of 0.80 everywhere
    std::string t = ancfg::set(ancfg::set(read_ini(), "left_edge", edge_text(0.8f)), "left_edge_base", edge_text(0.8f));
    write_ini(t);
    check(wait_for([] { return g_hand[0].cfg.edge.on; }), "learn: the measured edge is in use");
    touch(true);
    push_right(0.95f);
    check(std::fabs(g_hand[0].cfg.edge.r[0] - 0.95f) < 1e-4f && g_hand[0].learn.dirty,
          "learn: a push beyond the edge raises that direction", "r0 %.3f", g_hand[0].cfg.edge.r[0]);
    // the panel applies a new measurement before the learning is saved
    EdgeReach fresh;
    fresh.on = true;
    for (float& r : fresh.r) r = 0.7f;
    ancfg::set_edge(g_ini_path, 0, fresh, fresh);
    kLogic.quiesce();   // forces the save of what was learned
    std::string after = ancfg::get(read_ini(), "left_edge");
    check(after == edge_text(0.7f), "learn: a measurement the panel wrote meanwhile is never overwritten by learning",
          "left_edge %s", after.substr(0, 20).c_str());
    LearnedFile f;
    std::string bytes;
    check(ancfg::read_file(g_dir + L"\\ancora.learn", bytes) && learned_parse(bytes, f) &&
              std::string(f.hand[0].serial) == "SER1",
          "ancora.learn: written for the left controller on quiesce");
    kLogic.shutdown();
    check(last(LX) == 0.95f, "logic: shutdown hands the stick back unfiltered", "x %.3f", last(LX));
}

void test_learned_edge_saved() {
    instance(2);
    check(g_hand[0].cfg.edge.on && std::fabs(g_hand[0].cfg.edge.r[0] - 0.7f) < 1e-4f,
          "learn: a new logic instance reads the panel's edge in init and applies it in start");
    check(wait_for([] { return logged("carried on from ancora.learn"); }, 1000),
          "ancora.learn: a new instance carries on with what the last one learned");
    touch(true);
    push_right(0.9f);
    kLogic.quiesce();
    std::string after = ancfg::get(read_ini(), "left_edge");
    check(after.rfind("0.900,", 0) == 0, "learn: learned reach is saved over the edge it started from",
          "left_edge %s", after.substr(0, 20).c_str());
    // set_edge_if itself: a stale start text writes nothing
    std::string now = read_ini();
    bool stale = false;
    EdgeReach e;
    e.on = true;
    for (float& r : e.r) r = 0.5f;
    check(ancfg::set_edge_if(g_ini_path, 0, e, e, "0.123,old", &stale) && stale && read_ini() == now,
          "set_edge_if: an edge that changed since is left alone");
    check(ancfg::set_edge_if(g_ini_path, 0, e, e, after, &stale) && !stale &&
              ancfg::get(read_ini(), "left_edge") == edge_text(0.5f),
          "set_edge_if: the edge it started from is replaced");
    kLogic.shutdown();
    instance(3);   // the worker runs again for the tests that follow
}

void test_second_device() {
    // a second left device (an emulator, a second runtime) creates inputs: it is
    // corrected too, and the real controller stays the one shown while it sends
    kLogic.on_create(ANCORA_SCALAR, 3, "/input/joystick/x", 31, kIface);
    kLogic.on_create(ANCORA_SCALAR, 3, "/input/joystick/y", 32, kIface);
    kLogic.on_create(ANCORA_BOOL, 3, "/input/joystick/touch", 33, kIface);
    check(g_hand[0].primary >= 0 && g_hand[0].stick[g_hand[0].primary].container == 3, "devices: the newest device starts as primary");
    axis(LX, 0.3f);
    check(g_hand[0].stick[g_hand[0].primary].container == 1 && logged("following"),
          "devices: a silent primary gives way to the device that sends");
    axis(31, 0.6f);
    check(last(31) == 0.0f && g_hand[0].stick[g_hand[0].primary].container == 1,
          "devices: the second device is corrected too (thumb off: 0) and does not take over while the first sends");
}

void test_rest_without_updates() {
    // a still stick from a driver that only sends changes: on_frame feeds the rest watch
    write_ini(ancfg::set(read_ini(), "center_check", "1"));
    check(wait_for([] { return g_set.center_check; }), "rest: center point check switched on");
    touch(false);
    axis(LX, 0.12f);
    axis(LY, 0.30f);
    int before = g_hand[0].rest.count;
    check(wait_for([&] { return g_hand[0].rest.count > before; }, 2500),
          "rest: a let-go gives its sample without new readings", "count %d", g_hand[0].rest.count);
}

void test_threads() {
    // x, y and touch from three threads and on_frame from a fourth, as several drivers
    // and SteamVR's frame do: no deadlock, and the last values sent are the last ones computed
    write_ini(ancfg::set(ancfg::set(read_ini(), "left_edge", ""), "left_edge_base", ""));
    check(wait_for([] { return !g_hand[0].cfg.edge.on; }), "threads: edge stretch off, so values pass unchanged");
    touch(true);
    {
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_record = true;
        g_seq.clear();
    }
    std::atomic<bool> done{false};
    std::atomic<int> running{4};
    auto run = [&](int which) {
        for (int k = 0; k < 3000; ++k) {
            if (which == 0) axis(LX, (k % 100) / 100.0f);
            else if (which == 1) axis(LY, (k % 50) / 100.0f);
            else if (which == 2) { bool v = (k % 7) != 0; kLogic.on_bool(kIface, LT, &v, 0); }
            else kLogic.on_frame();
        }
        --running;
    };
    std::thread t0(run, 0), t1(run, 1), t2(run, 2), t3(run, 3);
    for (int w = 0; w < 1000 && running > 0; ++w) Sleep(10);
    bool finished = running == 0;
    check(finished, "threads: concurrent updates finish, no deadlock");
    if (!finished) { std::printf("%d test(s), %d failure(s)\n", g_count, g_fails + 1); std::fflush(stdout); TerminateProcess(GetCurrentProcess(), 1); }
    t0.join(); t1.join(); t2.join(); t3.join();
    touch(true);
    axis(LX, 0.42f);
    axis(LY, 0.21f);
    check(last(LX) == 0.42f && last(LY) == 0.21f, "threads: afterwards the stick reads exactly what it reports");
    {
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_record = false;
        size_t n = g_seq[LX].size() + g_seq[LY].size();
        check(n >= 6000, "threads: every update reached the game", "%zu sends", n);
    }
    kLogic.quiesce();
    kLogic.shutdown();
}

// the panel's side of the mouse stick (ancora_mouse.h), under this test's names
struct PanelMouse {
    HANDLE map = nullptr, changed = nullptr;
    AncoraMouse* m = nullptr;

    PanelMouse() {
        map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ANCORA_MOUSE_BYTES, L"" ANCORA_MOUSE_NAME);
        if (map) m = (AncoraMouse*)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, ANCORA_MOUSE_BYTES);
        changed = CreateEventW(nullptr, FALSE, FALSE, L"" ANCORA_MOUSE_EVENT);
    }
    ~PanelMouse() {
        if (m) UnmapViewOfFile(m);
        if (map) CloseHandle(map);
        if (changed) CloseHandle(changed);
    }

    // the knob for hand (-1: none); stuck: the write is left unfinished, as by a panel
    // that stopped in the middle of one
    void write(int hand, float x, float y, bool stuck = false) {
        if (m->seq & 1) m->seq = m->seq + 1;
        m->seq = m->seq + 1;
        MemoryBarrier();
        m->magic = ANCORA_MOUSE_MAGIC;
        m->tick_ms = GetTickCount64();
        m->hand = hand;
        m->x = x;
        m->y = y;
        MemoryBarrier();
        if (!stuck) m->seq = m->seq + 1;
        SetEvent(changed);
    }
};

void test_mouse() {
    // right controller 2: x 21, y 22, touch 23; the left one still reads 0.42, 0.21 with the thumb on
    instance(4);
    kLogic.on_create(ANCORA_SCALAR, 2, "/input/joystick/x", 21, kIface);
    kLogic.on_create(ANCORA_SCALAR, 2, "/input/joystick/y", 22, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/joystick/touch", 23, kIface);
    touch(true);
    axis(LX, 0.42f);
    axis(LY, 0.21f);
    kLogic.on_frame();   // the right thumb was never on: its gate closes and it sends 0,0
    PanelMouse pm;
    check(pm.m && pm.changed, "mouse: the fake panel opens the block");
    if (!pm.m || !pm.changed) return;

    pm.write(0, 0.25f, -0.5f);
    check(wait_for([] { return last(LX) == 0.25f && last(LY) == -0.5f && last(31) == 0.25f && last(32) == -0.5f; }, 500),
          "mouse: the knob drives the left stick on both left devices", "x %.3f y %.3f second %.3f", last(LX), last(LY), last(31));
    check(last(21) == 0.0f && last(22) == 0.0f && !g_hand[1].mouse.on && logged("mouse stick takes over left stick"),
          "mouse: the right stick is left alone, the takeover is logged", "right %.3f %.3f", last(21), last(22));
    check(axis(LX, 0.9f) == 0 && last(LX) == 0.25f, "mouse: the controller's own readings do not get through while it is held");
    pm.write(0, 3.0f, 4.0f);
    check(wait_for([] { return std::fabs(last(LX) - 0.6f) < 1e-6f && std::fabs(last(LY) - 0.8f) < 1e-6f; }, 500),
          "mouse: a knob past the rim is held at the rim, direction kept");
    pm.write(-1, 0, 0);
    check(wait_for([] { return last(LX) == 0.9f && last(LY) == 0.21f; }, 500) && logged("mouse stick released left stick"),
          "mouse: let go, the stick reads what the controller reports again");

    pm.write(0, 0.5f, 0.0f);
    wait_for([] { return last(LX) == 0.5f; }, 500);
    uint64_t t0 = GetTickCount64();
    bool back = wait_for([] { return last(LX) == 0.9f; }, 1500);
    uint64_t ms = GetTickCount64() - t0;
    check(back && ms >= 200 && ms < 1000, "mouse: a panel that stops writing gives the stick back after 250 ms",
          "%llu ms", (unsigned long long)ms);
    pm.write(0, 0.5f, 0.0f);
    wait_for([] { return last(LX) == 0.5f; }, 500);
    pm.write(0, 0.7f, 0.0f, true);
    check(wait_for([] { return last(LX) == 0.9f; }, 1500), "mouse: a block left in the middle of a write gives the stick back");

    std::string t = read_ini();
    write_ini(ancfg::set(t, "enable", "0"));
    check(wait_for([] { return !g_set.enable; }), "mouse: ancora switched off");
    pm.write(0, 0.5f, 0.0f);
    Sleep(100);
    check(last(LX) == 0.9f, "mouse: with ancora off the knob changes nothing");
    pm.write(-1, 0, 0);
    write_ini(t);
    check(wait_for([] { return g_set.enable; }), "mouse: ancora switched on again");

    // a right device that appears while the knob holds the right stick gets the knob at once
    pm.write(1, -0.4f, 0.2f);
    check(wait_for([] { return last(21) == -0.4f && last(22) == 0.2f; }, 500), "mouse: the knob drives the right stick");
    pm.write(1, -0.4f, 0.2f);
    kLogic.on_create(ANCORA_SCALAR, 4, "/input/joystick/x", 41, kIface);
    kLogic.on_create(ANCORA_SCALAR, 4, "/input/joystick/y", 42, kIface);
    check(last(41) == -0.4f && last(42) == 0.2f, "mouse: a device created while it is held gets the knob at once");
    pm.write(1, -0.4f, 0.2f);
    kLogic.quiesce();
    kLogic.shutdown();
    check(last(21) == 0.0f && last(41) == 0.0f && !g_hand[1].mouse.on,
          "mouse: shutdown hands the sticks back as the controllers report them");
}

PadListSource g_fake_pads;   // every logic instance of this test reads its pads here

PadList pad_list(float lx, float ly, float rx, float ry) {
    PadList l;
    l.count = 1;
    strcpy_s(l.id[0], "xinput:0");
    strcpy_s(l.name[0], "Test pad");
    l.read[0].connected = true;
    l.read[0].lx = lx; l.read[0].ly = ly; l.read[0].rx = rx; l.read[0].ry = ry;
    return l;
}

void test_pad() {
    // the left controller from before reads 0.30, 0.10 with the thumb on; the pad's right
    // stick moves it, with a deadzone of 0.20
    std::string t = ancfg::set(ancfg::set(ancfg::set(ancfg::set(read_ini(), "extras", "1"), "left_pad", "right"),
                                          "left_pad_device", "xinput:0"), "pad_deadzone", "0.20");
    write_ini(t);
    g_fake_pads.set(pad_list(0, 0, 0, 0));
    instance(5);
    touch(true);
    axis(LX, 0.3f);
    axis(LY, 0.1f);
    check(wait_for([] { return g_hand[0].pad_found; }, 1000) && last(LX) == 0.3f && g_fake_pads.scans() >= 1,
          "pad: the picked pad is found, centered it leaves the controller's stick alone");
    g_fake_pads.set(pad_list(0, 0, 0.8f, 0));
    check(wait_for([] { return std::fabs(last(LX) - 0.75f) < 1e-6f && last(LY) == 0.0f && std::fabs(last(31) - 0.75f) < 1e-6f; }, 500),
          "pad: its pushed right stick moves the left stick on both left devices, past the deadzone rescaled",
          "x %.3f y %.3f second %.3f", last(LX), last(LY), last(31));
    check(axis(LX, 0.5f) == 0 && std::fabs(last(LX) - 0.75f) < 1e-6f, "pad: the controller's own readings wait while it is pushed");
    check(wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_state.get() && g_state.get()->hand[0].pad_active == 1; }, 500),
          "pad: the panel sees the pad pushed");
    g_fake_pads.set(pad_list(0.9f, 0, 0.1f, 0));
    check(wait_for([] { return last(LX) == 0.5f && last(LY) == 0.1f; }, 500),
          "pad: back inside its deadzone (the other stick pushed), the controller's stick counts again");

    g_fake_pads.set(pad_list(0, 0, 0, 0.6f));
    wait_for([] { return last(LY) > 0.4f; }, 500);
    PanelMouse pm;
    pm.write(0, -0.5f, 0.0f);
    check(wait_for([] { return last(LX) == -0.5f && last(LY) == 0.0f; }, 500), "pad: the held mouse stick goes before a pushed pad");
    pm.write(-1, 0, 0);
    check(wait_for([] { return last(LX) == 0.0f && std::fabs(last(LY) - 0.5f) < 1e-6f; }, 500), "pad: let go of the knob, the pad's push is back");

    g_fake_pads.set(PadList{});
    check(wait_for([] { return !g_hand[0].pad_found && last(LX) == 0.5f; }, 1500),
          "pad: a pad that goes away gives the stick back to the controller");
    g_fake_pads.set(pad_list(0, 0, 0.8f, 0));
    check(wait_for([] { return std::fabs(last(LX) - 0.75f) < 1e-6f; }, 1500), "pad: found again at the next scan, it moves the stick again");

    int closes = g_fake_pads.closes();
    write_ini(ancfg::set(read_ini(), "extras", "0"));
    check(wait_for([&] { return g_fake_pads.closes() > closes && last(LX) == 0.5f; }, 1500),
          "pad: extra pages hidden, the pads are let go and the controller's stick counts");
    int scans = g_fake_pads.scans();
    Sleep(600);
    check(g_fake_pads.scans() == scans, "pad: and no pad is looked for any more");

    // both hands ask for the same pad stick (an ini edited by hand): the left one keeps it
    write_ini(ancfg::set(ancfg::set(ancfg::set(read_ini(), "extras", "1"), "right_pad", "right"), "right_pad_device", "xinput:0"));
    check(wait_for([] { return std::fabs(last(LX) - 0.75f) < 1e-6f; }, 1500) && !g_hand[1].pad.on,
          "pad: one pad stick moves one hand, the left keeps it");
    kLogic.quiesce();
    kLogic.shutdown();
    check(last(LX) == 0.5f && !g_hand[0].pad.on && g_fake_pads.closes() > closes + 1, "pad: shutdown lets go of the pads and the stick");
}

} // namespace

int main() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring base = std::wstring(tmp) + L"ancora_logic_test";
    g_dir = base + L"\\ancora";
    CreateDirectoryW(base.c_str(), nullptr);
    CreateDirectoryW(g_dir.c_str(), nullptr);
    g_ini_path = g_dir + L"\\ancora.ini";
    g_pad_source = &g_fake_pads;
    DeleteFileW(g_ini_path.c_str());
    DeleteFileW((g_dir + L"\\ancora.learn").c_str());
    test_gate_and_config();
    test_learned_edge_kept_from_panel();
    test_learned_edge_saved();
    test_second_device();
    test_rest_without_updates();
    test_threads();
    test_mouse();
    test_pad();
    DeleteFileW(g_ini_path.c_str());
    DeleteFileW((g_dir + L"\\ancora.learn").c_str());
    RemoveDirectoryW(g_dir.c_str());
    RemoveDirectoryW(base.c_str());
    std::printf("%d test(s), %d failure(s)\n", g_count, g_fails);
    return g_fails ? 1 : 0;
}
