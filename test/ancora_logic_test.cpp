// ancora_logic_test.cpp
// Tests the logic dll's glue the way SteamVR drives it: ancora_logic.cpp is compiled
// in with a fake host (the AncoraHost the loader hands over), and its callbacks are
// called as driver_ancora.cpp calls them, also from several threads at once: the
// thumb gate on live updates, config reloads by the worker thread, edge learning
// saved over the edge it started from only, ancora.learn, a second device for one
// hand, no lost or reordered values under concurrent updates, the mouse stick's
// thread with a fake panel writing its block, one-handed play (the left click hands
// the left stick to the right one), the gamepads' thread on a pad list the test sets
// (no real pad is read), the tilt stick with poses the test sets, and which devices are tracked for which hand. The tests share
// the logic's globals and run in the order of main(): each leaves the left click up.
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
#include <memory>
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

// containers 2 and 4 are right controllers, 1, 3, 5, 6 and 7 left ones; 9 (left) and 10
// (right) give no role, only their model name tells the hand; 11 is no hand controller
bool is_right(uint64_t c) { return c == 2 || c == 4 || c == 10; }

int32_t f_int(uint64_t c, int32_t p) {
    if (p != Prop_ControllerRoleHint_Int32 || c >= 9) return 0;
    return is_right(c) ? TrackedControllerRole_RightHand : TrackedControllerRole_LeftHand;
}

uint32_t f_str(uint64_t c, int32_t p, char* buf, uint32_t n) {
    std::string s;
    if (p == Prop_ModelNumber_String) s = c == 11 ? "Test Tracker" : is_right(c) ? "Test (Right Controller)" : "Test (Left Controller)";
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

std::map<uint64_t, bool> g_last_bool;         // last bool the logic sent itself, per handle

void f_bool(void*, uint64_t h, bool v, double) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    g_last_bool[h] = v;
}

// every controller's pose: rolled right by g_roll degrees; not valid while g_pose_ok is off
double g_roll = 0;
bool g_pose_ok = true;
uint64_t g_pose_gone = 0;   // this controller alone has none

bool f_pose(uint64_t c, float m[12]) {
    if (!g_pose_ok || !c || c == g_pose_gone) return false;
    float a = (float)(-g_roll / 57.29577951308232), co = std::cos(a), si = std::sin(a);
    const float r[12] = {co, -si, 0, 0, si, co, 0, 0, 0, 0, 1, 0};
    std::memcpy(m, r, sizeof r);
    return true;
}

// a container's number is also its device index; the poses the logic sent itself
int32_t f_device(uint64_t c) { return (int32_t)c; }
std::map<uint32_t, DriverPose_t> g_sent_pose;
std::map<uint32_t, int> g_pose_sends;
std::map<uint32_t, uint32_t> g_pose_via;

void f_send_pose(uint32_t device, uint32_t via, const void* pose) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    g_pose_via[device] = via;
    g_sent_pose[device] = *(const DriverPose_t*)pose;
    ++g_pose_sends[device];
}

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

// left controller 1: x 11, y 12, touch 13, click 14; left controller 3: 31, 32, 33
void* const kIface = (void*)0x1000;
const uint64_t LX = 11, LY = 12, LT = 13, LC = 14;

int32_t axis(uint64_t h, float v) { return kLogic.on_scalar(kIface, h, &v, 0); }
void touch(bool on) { bool v = on; kLogic.on_bool(kIface, LT, &v, 0); }
bool click(bool on) { bool v = on; kLogic.on_bool(kIface, LC, &v, 0); return v; }   // what games get

// the last bool the logic itself sent for h: 1 or 0, -1 = none
int last_bool(uint64_t h) {
    std::lock_guard<std::mutex> lk(g_fake_mu);
    auto it = g_last_bool.find(h);
    return it == g_last_bool.end() ? -1 : it->second ? 1 : 0;
}

// what the panel sees of hand i
AncoraHandState panel(int i) {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_state.get() ? g_state.get()->hand[i] : AncoraHandState{};
}

// device c was last heard from ms longer ago
void age(uint64_t c, uint64_t ms) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (Hand& hd : g_hand)
        for (Stick& s : hd.stick) if (s.container == c) s.last_ms -= ms;
}

bool tracked(int i, uint64_t c) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (Stick& s : g_hand[i].stick) if (s.container == c) return true;
    return false;
}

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
    host = AncoraHost{ANCORA_API_VERSION, keep.c_str(), f_log, f_int, f_str, f_send, f_bool, f_pose, f_device, f_send_pose};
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
    kLogic.on_create(ANCORA_BOOL, 1, "/input/joystick/click", LC, kIface);
    float v = 0.5f;
    check(kLogic.on_scalar(kIface, 999, &v, 0) == -1 && v == 0.5f, "logic: a component it does not track passes through");
    check(axis(LX, 0.5f) == 0 && last(LX) == 0.0f && last(LY) == 0.0f,
          "logic: thumb never on, a drifting stick reads 0,0", "x %.3f y %.3f", last(LX), last(LY));
    touch(true);
    check(last(LX) == 0.5f, "logic: thumb on, the stick passes at once (no new reading needed)", "x %.3f", last(LX));
    AncoraHandState p = panel(0);
    check(p.touch == 1 && p.gated == 0 && p.raw_x == 0.5f && p.out_x == 0.5f && p.tracked == 15,
          "logic: the panel sees the thumb on, the stick passing and all four inputs");
    touch(false);
    check(last(LX) == 0.5f, "logic: thumb off, the gate waits out the sensor flicker first");
    check(wait_for([] { return last(LX) == 0.0f; }, 500), "logic: the gate closes after the debounce, from on_frame alone");
    p = panel(0);
    check(p.touch == 0 && p.gated == 1 && p.raw_x == 0.5f && p.out_x == 0.0f, "logic: the panel sees the thumb off and the stick held at 0");
    // the worker picks up a new ini: the left hand switched off passes the raw value
    std::string t = read_ini();
    write_ini(ancfg::set(t, "left", "0"));
    check(wait_for([] { return last(LX) == 0.5f; }), "logic: a config change is applied by the worker and sent at once",
          "x %.3f", last(LX));
    write_ini(t);
    check(wait_for([] { return last(LX) == 0.0f; }), "logic: and switched on again");
}

void test_click() {
    // the stick's click (kComponents in ancora_logic.cpp): counted for the panel's
    // diagnostics, and passed on as it is while one-handed play is off
    int d = g_hand[0].primary;
    uint32_t before = g_hand[0].stick[d].click_count;
    bool v = true;
    kLogic.on_bool(kIface, LC, &v, 0);
    check(v == true && g_hand[0].stick[d].click_count == before + 1,
          "click: a press is counted and the value passes through unchanged");
    v = true;
    kLogic.on_bool(kIface, LC, &v, 0);
    check(g_hand[0].stick[d].click_count == before + 1, "click: held down counts once, not on every repeat");
    click(false);
    click(true);
    check(g_hand[0].stick[d].click_count == before + 2, "click: a release then a new press counts again");
    AncoraHandState p = panel(0);
    check(p.click == 1 && p.click_count == before + 2 && p.last_click_ms, "click: the panel sees it held, the count and the time");
    click(false);
    check(panel(0).click == 0, "click: and let go");
}

void test_average_settles() {
    // a driver that only sends changes: one reading, then silence. The average has to
    // reach the stick's real position from on_frame alone
    write_ini(ancfg::set(read_ini(), "left_average_ms", "100"));
    check(wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.average_ms == 100; }), "average: switched on");
    touch(true);
    for (int k = 0; k < 30; ++k) { axis(LX, 0.0f); axis(LY, 0.0f); Sleep(5); }
    axis(LX, 0.8f);
    check(last(LX) < 0.4f, "average: a jump is smoothed", "x %.3f", last(LX));
    check(wait_for([] { return std::fabs(last(LX) - 0.8f) < 1e-4f; }, 1000), "average: a stopped stick settles on its real position",
          "x %.3f", last(LX));
    write_ini(ancfg::set(read_ini(), "left_average_ms", "0"));
    check(wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.average_ms == 0; }), "average: switched off");
    touch(false);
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

// the values sent for one axis while its thread counted k % period / 100 for 3000
// readings: repeats aside (touch and on_frame send the current value again), exactly
// those in that order, after at most the value from before the run
bool in_order(const std::vector<float>& sent, int period, float first_before) {
    std::vector<float> v;
    for (float s : sent) if (v.empty() || s != v.back()) v.push_back(s);
    if (!v.empty() && v[0] == first_before) v.erase(v.begin());
    if (v.size() != 3000) return false;
    for (int k = 0; k < 3000; ++k) if (v[k] != (k % period) / 100.0f) return false;
    return true;
}

void test_histories_per_device() {
    // what is learned belongs to one controller: devices 1 and 3 take turns as primary
    Hand& hd = g_hand[0];
    RestWatch keep;
    auto saved = [&] { std::lock_guard<std::mutex> lk(g_mu); LearnedHand h; hd.snapshot(h); return h; };
    {
        std::lock_guard<std::mutex> lk(g_mu);
        keep = hd.rest;
        hd.rest = RestWatch{};
        for (int k = 0; k < kRestMinSamples; ++k) hd.rest.sx[k] = 0.30f;
        hd.rest.head = hd.rest.count = kRestMinSamples;
        hd.learn.learner.typ_n[5] = 3;
    }
    age(1, 1000);
    axis(31, 0.1f);
    check(hd.stick[hd.primary].container == 3 && hd.rest.count == 0 && hd.learn.learner.typ_n[5] == 0 &&
              panel(0).rest_moved == 0, "histories: another controller starts with none, no center offered");
    LearnedHand h = saved();
    check(std::string(h.serial) == "SER1" && h.rest_count == kRestMinSamples,
          "histories: ancora.learn keeps the first one's until the new one has learned something");
    {
        std::lock_guard<std::mutex> lk(g_mu);
        hd.rest.sx[0] = 0.10f;
        hd.rest.head = hd.rest.count = 1;
    }
    h = saved();
    check(std::string(h.serial) == "SER3" && h.rest_count == 1, "histories: then it has the new one's own");
    age(3, 1000);
    axis(LX, 0.12f);
    check(hd.rest.count == kRestMinSamples && hd.rest.sx[0] == 0.30f && hd.learn.learner.typ_n[5] == 3,
          "histories: the first one back carries on with its own");
    age(1, 1000);
    axis(31, 0.2f);
    check(hd.rest.count == 1 && hd.rest.sx[0] == 0.10f, "histories: and so does the other");
    age(3, 1000);
    axis(LX, 0.13f);
    std::lock_guard<std::mutex> lk(g_mu);
    hd.rest = keep;
    hd.learn.learner = EdgeLearner{};
}

void test_threads() {
    // x, y and touch from three threads and on_frame from a fourth, as several drivers
    // and SteamVR's frame do: no deadlock, no reading lost and none sent out of order.
    // The gate is off: a thread held up for its 25 ms would send 0 in between
    std::string ini = ancfg::set(ancfg::set(read_ini(), "left_edge", ""), "left_edge_base", "");
    write_ini(ancfg::set(ini, "left_touch_gate", "0"));
    check(wait_for([] {
              std::lock_guard<std::mutex> lk(g_mu);
              return !g_hand[0].cfg.edge.on && !g_hand[0].cfg.touch_gate;
          }), "threads: edge stretch and gate off, so values pass unchanged");
    axis(LX, 0.995f);   // values the threads never send
    axis(LY, 0.995f);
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
    {
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_record = false;
        check(in_order(g_seq[LX], 100, 0.995f) && in_order(g_seq[LY], 50, 0.995f),
              "threads: every reading reached the game, in order", "%zu and %zu sends", g_seq[LX].size(), g_seq[LY].size());
    }
    write_ini(ini);
    check(wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.touch_gate; }), "threads: gate on again");
    touch(true);
    axis(LX, 0.42f);
    axis(LY, 0.21f);
    check(last(LX) == 0.42f && last(LY) == 0.21f, "threads: afterwards the stick reads exactly what it reports");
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
    // the log line follows the values, on the mouse thread: waited for too, else the check can come first
    check(wait_for([] { return last(LX) == 0.25f && last(LY) == -0.5f && last(31) == 0.25f && last(32) == -0.5f &&
                               logged("mouse stick takes over left stick"); }, 500),
          "mouse: the knob drives the left stick on both left devices", "x %.3f y %.3f second %.3f", last(LX), last(LY), last(31));
    check(last(21) == 0.0f && last(22) == 0.0f && !g_hand[1].mouse.on && logged("mouse stick takes over left stick"),
          "mouse: the right stick is left alone, the takeover is logged", "right %.3f %.3f", last(21), last(22));
    check(axis(LX, 0.9f) == 0 && last(LX) == 0.25f, "mouse: the controller's own readings do not get through while it is held");
    pm.write(0, 3.0f, 4.0f);
    check(wait_for([] { return std::fabs(last(LX) - 0.6f) < 1e-6f && std::fabs(last(LY) - 0.8f) < 1e-6f; }, 500),
          "mouse: a knob past the rim is held at the rim, direction kept");
    pm.write(-1, 0, 0);
    check(wait_for([] { return last(LX) == 0.9f && last(LY) == 0.21f && logged("mouse stick released left stick"); }, 500),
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

void test_mirror() {
    // one-handed play (mirror_right_on_left_click): left stick 1 (LX/LY/LT/LC) and
    // right stick 2 (21/22/23) both already exist, from earlier tests
    instance(6);
    click(false);
    check(click(true), "mirror: while it is off a click reaches the game");
    write_ini(ancfg::set(ancfg::set(read_ini(), "extras", "1"), "mirror_right_on_left_click", "1"));
    check(wait_for([] { return g_set.extras && g_set.mirror_right_on_left_click; }), "mirror: feature switched on");
    check(wait_for([] { return last_bool(LC) == 0; }, 500), "mirror: switched on with the click held, games let go of the click");
    check(!click(false), "mirror: the release passes");
    touch(true);   // idempotent if an earlier test left it on already
    axis(LX, 0.3f);
    axis(LY, -0.2f);
    check(last(LX) == 0.3f && last(LY) == -0.2f, "mirror: without the click the left stick works as usual");
    check(!click(true) && g_hand[0].primary_click(), "mirror: the left click does not reach the game");
    check(last(LX) == 0.0f && last(LY) == 0.0f && last(31) == 0.0f, "mirror: held, the left stick reads 0,0 for games",
          "left %.3f %.3f", last(LX), last(LY));
    // no wait_for here: it runs on_frame, which would hide a missing update
    check(last(21) == 0.3f && last(22) == -0.2f,
          "mirror: holding the left click makes the right stick send what the left one sends",
          "right %.3f %.3f", last(21), last(22));
    axis(LX, 0.6f);
    check(last(21) == 0.6f, "mirror: it follows further left stick movement at once while held");
    check(last(LX) == 0.0f && last(LY) == 0.0f, "mirror: that movement does not reach the left stick");
    check(axis(21, 0.9f) == 0 && last(21) == 0.6f,
          "mirror: the right controller's own reading does not get through while held");
    click(false);
    check(wait_for([] { return last(21) == 0.0f && last(22) == 0.0f; }, 500),
          "mirror: letting go gives the right stick back (its own thumb is off, so 0,0)");
    check(last(LX) == 0.6f && last(LY) == -0.2f, "mirror: and the left stick sends its own reading again");

    // the left controller drops out with its click held: no release ever comes
    click(true);
    check(last(21) == 0.6f, "mirror: held again");
    age(1, 4000);
    kLogic.on_frame();
    check(last(21) == 0.6f, "mirror: a stick held still for 4 s keeps the right stick");
    age(1, 1000);
    kLogic.on_frame();
    check(last(21) == 0.0f && !g_hand[1].mirror.on, "mirror: a left controller silent for 5 s lets go of the right stick",
          "right %.3f", last(21));
    axis(LX, 0.6f);
    check(last(21) == 0.0f, "mirror: and it stays let go when the left stick sends again without a click");
    click(true);
    check(last(21) == 0.6f, "mirror: a click after that takes over again");
    kLogic.on_create(ANCORA_BOOL, 1, "/input/joystick/click", LC, kIface);
    check(last(21) == 0.0f && !g_hand[0].primary_click(),
          "mirror: a left controller that comes back starts with its click up", "right %.3f", last(21));

    // the extra pages hidden: the panel shows no switch, so nothing is mirrored
    click(true);
    check(last(21) == 0.6f, "mirror: held with the extra pages shown");
    write_ini(ancfg::set(read_ini(), "extras", "0"));
    check(wait_for([] { return !g_set.extras && last(21) == 0.0f; }) && g_set.mirror_right_on_left_click,
          "mirror: hiding the extra pages gives the right stick back, the setting itself is kept");
    check(last(LX) == 0.6f, "mirror: and the left one too");
    click(false);
    write_ini(ancfg::set(read_ini(), "mirror_right_on_left_click", "0"));
    check(wait_for([] { return !g_set.mirror_right_on_left_click; }), "mirror: switched off again");
    kLogic.quiesce();
    kLogic.shutdown();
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

void test_mirror_rules() {
    // one-handed play next to everything else: the left stick's own correction, the
    // right click, the mouse stick and the gamepad, the master switch, a second left
    // device, and the logic going away while the click is held
    const uint64_t RX = 21, RC = 24, LC3 = 34;
    auto near_ = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    std::string t = ancfg::set(ancfg::set(ancfg::set(read_ini(), "extras", "1"), "mirror_right_on_left_click", "1"),
                               "left_deadzone", "0.20");
    write_ini(t);
    g_fake_pads.set(PadList{});
    instance(7);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/joystick/click", RC, kIface);
    touch(true);
    axis(RX, 0.25f);
    axis(LX, 0.6f);
    axis(LY, 0.0f);
    click(true);
    check(near_(last(RX), 0.5f), "mirror: the right stick gets the left one corrected, not raw (0.6 past a deadzone of 0.20 is 0.5)",
          "right %.3f", last(RX));
    AncoraHandState l = panel(0), r = panel(1);
    check(r.mirror_active == 1 && l.mirror_active == 0 && l.click == 1, "mirror: the panel sees the right stick taken over and the click");
    check(l.out_x == 0.0f && l.raw_x == 0.6f && l.gated == 0, "mirror: the panel sees the left stick at 0, not as gated");
    touch(false);
    check(wait_for([&] { return last(RX) == 0.0f; }, 500), "mirror: the left thumb off closes the gate for the right stick too");
    touch(true);
    check(near_(last(RX), 0.5f), "mirror: and back on opens it at once");

    bool v = true;
    kLogic.on_bool(kIface, RC, &v, 0);
    check(v, "mirror: the right controller's own click still reaches the game");
    v = false;
    kLogic.on_bool(kIface, RC, &v, 0);

    {
        PanelMouse pm;
        pm.write(1, -0.5f, 0.0f);
        check(wait_for([&] { return last(RX) == -0.5f; }, 200) && panel(1).mirror_active == 0, "mirror: the held mouse stick goes first");
        pm.write(-1, 0, 0);
        check(wait_for([&] { return near_(last(RX), 0.5f); }, 500), "mirror: let go of the knob, the left stick counts again");
    }
    g_fake_pads.set(pad_list(0, 0, -1.0f, 0));
    write_ini(ancfg::set(ancfg::set(t, "right_pad", "right"), "right_pad_device", "xinput:0"));
    check(wait_for([&] { return last(RX) == -1.0f; }) && panel(1).mirror_active == 0, "mirror: a pushed gamepad goes first");
    g_fake_pads.set(pad_list(0, 0, 0, 0));
    check(wait_for([&] { return near_(last(RX), 0.5f); }, 500), "mirror: the gamepad let go, the left stick counts again");

    // ancora off: both sticks and the click as the controllers report them
    write_ini(ancfg::set(t, "enable", "0"));
    check(wait_for([&] { return last(LX) == 0.6f && last(RX) == 0.25f; }), "mirror: ancora switched off, both sticks read their own",
          "left %.3f right %.3f", last(LX), last(RX));
    click(false);
    check(click(true), "mirror: and the left click reaches the game");
    write_ini(t);
    check(wait_for([&] { return last(LX) == 0.0f && near_(last(RX), 0.5f) && last_bool(LC) == 0; }),
          "mirror: switched on again with the click held, games let go of it");
    click(false);

    // a second left device: its click is its own until it becomes the one followed
    {
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_last_bool.clear();
    }
    kLogic.on_create(ANCORA_BOOL, 3, "/input/joystick/click", LC3, kIface);
    age(3, 1000);
    axis(LX, 0.6f);
    v = true;
    kLogic.on_bool(kIface, LC3, &v, 0);
    check(v && near_(last(LX), 0.5f) && !g_hand[0].parked, "mirror: a second left device's click reaches the game and takes nothing over");
    age(1, 1000);
    axis(31, 0.4f);
    check(last_bool(LC3) == 0 && last(31) == 0.0f && g_hand[0].parked, "mirror: that device followed now, its held click counts and games let go of it");
    v = false;
    kLogic.on_bool(kIface, LC3, &v, 0);
    age(3, 1000);
    axis(LX, 0.6f);

    // a hot reload or SteamVR closing in the middle of a hold
    click(true);
    check(last(LX) == 0.0f && near_(last(RX), 0.5f), "mirror: the first device followed again, its click takes over");
    kLogic.quiesce();
    kLogic.shutdown();
    check(last(LX) == 0.6f && last(RX) == 0.25f, "mirror: shutdown in the middle of a hold gives both sticks back",
          "left %.3f right %.3f", last(LX), last(RX));
    click(false);
    write_ini(ancfg::set(ancfg::set(t, "mirror_right_on_left_click", "0"), "left_deadzone", "0"));
}

void test_tilt_stick() {
    // the right stick caught at its rim, as measured on a worn one (0.929, -0.362)
    const uint64_t RX = 21, RY = 22, RT = 23;
    auto near_ = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };
    auto thumb = [&](bool on) { bool v = on; kLogic.on_bool(kIface, RT, &v, 0); };
    std::string before = read_ini();
    write_ini(ancfg::set(ancfg::set(ancfg::set(ancfg::set(before, "right_tilt", "1"), "extras", "1"), "right_tilt_auto", "0"),
                         "left_tilt_auto", "0"));
    g_fake_pads.set(PadList{});
    g_pose_ok = false;
    g_roll = 0;
    instance(9);
    kLogic.on_create(ANCORA_SCALAR, 2, "/input/joystick/x", RX, kIface);
    kLogic.on_create(ANCORA_SCALAR, 2, "/input/joystick/y", RY, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/joystick/touch", RT, kIface);
    thumb(true);
    axis(RX, 0.929f);
    axis(RY, -0.362f);
    kLogic.on_frame();
    check(last(RX) == 0.929f, "tilt: no pose yet, the controller's stick counts");
    g_pose_ok = true;
    kLogic.on_frame();
    check(last(RX) == 0 && last(RY) == 0 && logged("tilt takes over right stick"), "tilt: with a pose the caught stick is ignored");
    g_roll = 15;
    kLogic.on_frame();
    check(near_(last(RX), 0.5f) && near_(last(RY), 0), "tilt: rolled right 15 degrees, games get half right",
          "x %.3f y %.3f", last(RX), last(RY));
    axis(RX, 0.93f);
    axis(RY, -0.36f);
    check(near_(last(RX), 0.5f) && near_(last(RY), 0), "tilt: a new stick reading does not leak through");
    touch(true);
    axis(LX, 0.5f);
    check(last(LX) == 0.5f, "tilt: the left stick works as usual");
    thumb(false);
    check(wait_for([&] { return last(RX) == 0; }, 500), "tilt: thumb off, 0,0");
    thumb(true);
    kLogic.on_frame();
    g_roll = 40;
    kLogic.on_frame();
    check(near_(last(RX), 1), "tilt: touched again, 25 degrees on from there is full right", "x %.3f", last(RX));
    write_ini(ancfg::set(read_ini(), "right_tilt", "0"));
    check(wait_for([&] { return last(RX) == 0.93f; }), "tilt: switched off while in use, the stick counts again");
    write_ini(ancfg::set(read_ini(), "right_tilt", "1"));
    check(wait_for([&] { return last(RX) == 0; }), "tilt: switched on again without a restart");
    // the left one too, on its own angles and its own thumb
    write_ini(ancfg::set(ancfg::set(read_ini(), "left_tilt", "1"), "left_tilt_full", "45"));
    check(wait_for([&] { return last(LX) == 0; }), "tilt: the left stick can be tilted too, starting from the middle");
    g_roll = 65;
    kLogic.on_frame();
    check(near_(last(LX), 0.5f) && near_(last(RX), 1), "tilt: both at once, each with its own full angle", "left %.3f right %.3f",
          last(LX), last(RX));
    write_ini(ancfg::set(read_ini(), "left_tilt", "0"));
    check(wait_for([&] { return last(LX) == 0.5f && g_hand[0].tilt.on == false; }) && near_(last(RX), 1),
          "tilt: the left one off again, the right one stays");
    write_ini(ancfg::set(read_ini(), "extras", "0"));
    check(wait_for([&] { return last(RX) == 0.93f; }), "tilt: extra pages hidden, the stick counts again");
    write_ini(ancfg::set(read_ini(), "extras", "1"));
    check(wait_for([&] { return last(RX) == 0; }), "tilt: shown again, tilt is back");
    // only while stuck: the stick works until it does not come back with the thumb off
    thumb(true);
    axis(RX, 0.5f);
    axis(RY, 0.0f);
    write_ini(ancfg::set(read_ini(), "right_tilt_auto", "1"));
    check(wait_for([&] { return last(RX) == 0.5f; }) && panel(1).tilt_stick == 1, "tilt: only while stuck, a working stick counts itself");
    g_roll += 40;
    kLogic.on_frame();
    check(last(RX) == 0.5f, "tilt: and tilting does nothing");
    axis(RX, 0.929f);
    axis(RY, -0.362f);
    Sleep(500);
    kLogic.on_frame();
    check(last(RX) == 0.929f, "tilt: a push held by the thumb stays the stick's");
    thumb(false);
    check(wait_for([&] { return panel(1).tilt_stick == 2; }, 1500) && logged("right stick stuck at 0.93,-0.36") && last(RX) == 0,
          "tilt: let go and still at the rim, it is stuck");
    thumb(true);
    kLogic.on_frame();
    check(last(RX) == 0, "tilt: the thumb back on starts from the middle, not from the caught stick");
    g_roll += 15;
    kLogic.on_frame();
    check(near_(last(RX), 0.5f), "tilt: now the tilt steers", "x %.3f", last(RX));
    axis(RX, 0.1f);
    axis(RY, 0.0f);
    Sleep(500);
    kLogic.on_frame();
    check(near_(last(RX), 0.5f), "tilt: the stick coming loose does not switch in the middle of a hold");
    thumb(false);
    check(wait_for([&] { return panel(1).tilt_stick == 1; }, 3000) && logged("right stick free again"), "tilt: let go near the center, it is free again");
    thumb(true);
    check(last(RX) == 0.1f, "tilt: and the stick counts itself");
    kLogic.quiesce();
    kLogic.shutdown();
    check(last(RX) == 0.1f, "tilt: shutdown gives the stick back");
    write_ini(before);
}

void test_stuck_edge() {
    // the left stick, tilt and center point check off: the stuck watch runs for edge learning
    std::string before = read_ini(), t = before;
    for (const char* k : {"left_tilt", "right_tilt", "center_check", "left_average_ms"}) t = ancfg::set(t, k, "0");
    t = ancfg::set(ancfg::set(t, "left_center", "off"), "left_edge_on", "1");
    write_ini(ancfg::set(ancfg::set(t, "left_edge", edge_text(0.8f)), "left_edge_base", edge_text(0.8f)));
    instance(10);
    auto reach = [] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.edge.r[0]; };
    auto is_stuck = [] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].learning_paused(); };
    auto center = [] { axis(LX, 0.0f); axis(LY, 0.0f); };
    touch(true);
    center();
    push_right(0.85f);
    check(std::fabs(reach() - 0.85f) < 1e-4f && !is_stuck(), "stuck edge: a working stick teaches the edge", "r0 %.3f", reach());
    touch(false);
    check(wait_for([&] { return is_stuck(); }, 2000) && logged("edge learning paused"),
          "stuck edge: let go and still at the rim, learning pauses without tilt");
    check(panel(0).tilt_stick == 0, "stuck edge: the panel's tilt state stays off");
    check(panel(0).stuck_watch == 2 && panel(0).tilt_limit > 0, "stuck edge: the panel sees the stuck watch and its limit",
          "watch %u limit %.2f", panel(0).stuck_watch, panel(0).tilt_limit);
    push_right(0.95f);
    check(std::fabs(reach() - 0.85f) < 1e-4f, "stuck edge: nothing is learned with the thumb off", "r0 %.3f", reach());
    touch(true);
    push_right(0.95f);
    center();
    push_right(0.95f);
    check(std::fabs(reach() - 0.85f) < 1e-4f, "stuck edge: nor with the thumb back on", "r0 %.3f", reach());
    center();
    touch(false);
    check(wait_for([&] { return !is_stuck(); }, 3000) && logged("edge learning goes on"), "stuck edge: back at its center, learning goes on");
    touch(true);
    push_right(0.95f);
    check(std::fabs(reach() - 0.95f) < 1e-4f, "stuck edge: a push counts again", "r0 %.3f", reach());
    center();
    touch(false);
    kLogic.quiesce();
    kLogic.shutdown();
    write_ini(before);
}

void test_missed_thumb() {
    // the left stick, tilt only while stuck, and a thumb sensor that stays off
    std::string before = read_ini(), t = before;
    for (const char* k : {"left_edge_on", "left_deadzone", "left_average_ms", "left_curve"}) t = ancfg::set(t, k, "0");
    for (const char* k : {"left_tilt", "left_tilt_auto", "extras"}) t = ancfg::set(t, k, "1");
    write_ini(ancfg::set(t, "left_center", "off"));
    instance(11);
    touch(true);
    axis(LX, 0.0f);
    axis(LY, 0.0f);
    touch(false);
    wait_for([] { return false; }, 700);   // at its center with the thumb off
    bool stuck = false;
    for (int k = 0; k < 160; ++k) {
        axis(LX, k % 2 ? 0.95f : 0.96f);
        kLogic.on_frame();
        stuck = stuck || (k > 100 && panel(0).tilt_stick != 1);
        Sleep(10);
    }
    check(!stuck && last(LX) >= 0.95f, "missed thumb: with tilt on, a push the sensor misses still reaches the game", "x %.3f", last(LX));
    check(wait_for([] { return panel(0).tilt_stick == 2; }, 3000) && last(LX) == 0, "missed thumb: frozen at the rim it is stuck");
    // back at its center, then caught again by itself
    touch(true);
    axis(LX, 0.0f);
    touch(false);
    check(wait_for([] { return panel(0).tilt_stick == 1; }, 4000), "missed thumb: back at its center it is free");
    wait_for([] { return false; }, 100);
    {
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_record = true;
        g_seq.clear();
    }
    axis(LX, 0.93f);
    wait_for([] { return false; }, 300);
    axis(LX, 0.94f);   // moved since it got there: the gate opens
    bool opened = panel(0).gate_suspect == 1;
    wait_for([] { return false; }, 1500);
    {
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_record = false;
        bool leaked = false;
        for (float v : g_seq[LX]) leaked = leaked || v != 0;
        check(opened && !leaked && !g_seq[LX].empty(), "missed thumb: caught again by itself, games never see it, though the gate opens",
              "opened %d sends %zu", opened, g_seq[LX].size());
    }
    check(panel(0).tilt_stick == 2, "missed thumb: and it is stuck");
    // the thumb gate off: the same push is in the game from its first reading on
    write_ini(ancfg::set(read_ini(), "left_touch_gate", "0"));
    check(wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return !g_hand[0].cfg.touch_gate; }), "missed thumb: gate switched off");
    touch(true);
    axis(LX, 0.0f);
    touch(false);
    check(wait_for([] { return panel(0).tilt_stick == 1; }, 4000), "missed thumb: gate off, free at its center");
    bool cut = false;
    for (int k = 0; k < 200; ++k) {
        axis(LX, k / 40 % 2 ? 0.95f : 0.96f);
        kLogic.on_frame();
        cut = cut || last(LX) < 0.9f;
        Sleep(10);
    }
    check(!cut, "missed thumb: gate off, tilt never cuts the push");
    check(wait_for([] { return panel(0).tilt_stick == 2; }, 4000) && last(LX) == 0, "missed thumb: gate off, frozen it is stuck");
    kLogic.quiesce();
    kLogic.shutdown();
    write_ini(before);
}

void test_touch_trust() {
    // the left stick, a worn one that drifts to its rim and jitters there with the thumb
    // off; tilt off, so only the gate stands between it and the game
    std::string before = read_ini(), t = before;
    for (const char* k : {"left_deadzone", "left_average_ms", "left_curve", "left_tilt", "left_touch_trust"}) t = ancfg::set(t, k, "0");
    for (const char* k : {"left", "left_touch_gate", "left_edge_on"}) t = ancfg::set(t, k, "1");
    t = ancfg::set(ancfg::set(t, "left_center", "off"), "left_edge_learn", "best");
    write_ini(ancfg::set(ancfg::set(t, "left_edge", edge_text(0.8f)), "left_edge_base", edge_text(0.8f)));
    instance(12);
    auto reach = [] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.edge.r[0]; };
    // ms of drift; true when a game got any of it
    auto drift = [](int ms) {
        {
            std::lock_guard<std::mutex> lk(g_fake_mu);
            g_record = true;
            g_seq.clear();
        }
        for (int k = 0; k * 10 < ms; ++k) {
            axis(LX, k % 2 ? 0.95f : 0.96f);
            kLogic.on_frame();
            Sleep(10);
        }
        std::lock_guard<std::mutex> lk(g_fake_mu);
        g_record = false;
        bool leaked = false;
        for (float v : g_seq[LX]) leaked = leaked || v != 0;
        return leaked;
    };
    auto let_go = [] {
        touch(true);
        axis(LX, 0.0f);
        axis(LY, 0.0f);
        touch(false);
        Sleep(60);
    };
    let_go();
    check(drift(600) && panel(0).gate_suspect == 1, "touch trust: off, drift at the rim opens the gate");
    write_ini(ancfg::set(read_ini(), "left_touch_trust", "1"));
    check(wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.touch_trust; }), "touch trust: switched on");
    check(last(LX) == 0 && panel(0).gate_suspect == 0, "touch trust: the open gate closes at once, without a new reading", "x %.3f", last(LX));
    let_go();
    float r0 = reach();
    check(!drift(1500) && last(LX) == 0 && panel(0).gate_suspect == 0, "touch trust: no drift reaches the game");
    check(reach() == r0, "touch trust: drift teaches no edge", "r0 %.3f, before %.3f", reach(), r0);
    let_go();
    touch(true);
    check(drift(100), "touch trust: a push with the thumb on reaches the game");
    touch(false);
    check(wait_for([] { return last(LX) == 0; }, 1000), "touch trust: and ends when the thumb lets go at the rim");
    // the blocked strip, switched on while the thumb holds the stick there
    touch(true);
    axis(LX, 0.95f);
    bool passed = last(LX) != 0;
    r0 = reach();
    write_ini(ancfg::set(read_ini(), "left_blocked", "0.900,0.000"));
    check(passed && wait_for([] { return last(LX) == 0; }, 2000), "blocked: a thumb on the stick, the strip stops it at once");
    push_right(0.99f);
    check(last(LX) == 0 && reach() == r0, "blocked: nothing gets through and no edge is learned there", "r0 %.3f, before %.3f", reach(), r0);
    axis(LY, 0.5f);
    check(last(LX) != 0 && last(LY) != 0, "blocked: out of the strip it passes again");
    axis(LY, 0.0f);
    write_ini(ancfg::set(read_ini(), "left_blocked", ""));
    check(wait_for([] { return last(LX) != 0; }, 2000), "blocked: switched off it passes again");
    touch(false);
    write_ini(ancfg::set(read_ini(), "left_touch_gate", "0"));
    check(wait_for([] { return last(LX) != 0; }, 2000), "touch trust: without the thumb gate it has no effect");
    kLogic.quiesce();
    kLogic.shutdown();
    write_ini(before);
}

void test_rest_edge() {
    // the left stick rests at 0.80 to the right by itself, and drift lowered its edge there
    std::string before = read_ini(), t = before;
    for (const char* k : {"left_tilt", "left_average_ms", "left_deadzone"}) t = ancfg::set(t, k, "0");
    for (const char* k : {"left", "left_touch_gate", "left_edge_on"}) t = ancfg::set(t, k, "1");
    t = ancfg::set(ancfg::set(t, "left_center", "off"), "left_edge_learn", "typical");
    write_ini(ancfg::set(ancfg::set(t, "left_edge", edge_text(0.8f)), "left_edge_base", edge_text(0.9f)));
    // the rest point below is set by hand: nothing may be loaded over it by the worker
    DeleteFileW((g_dir + L"\\ancora.learn").c_str());
    instance(13);
    auto reach = [](int k) { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.edge.r[k]; };
    auto best = [] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].learn.best.r[0]; };
    touch(true);
    axis(LX, 0.0f);
    axis(LY, 0.0f);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        RestWatch& w = g_hand[0].rest;
        for (int k = 0; k < kRestMinSamples; ++k) { w.sx[k] = 0.8f; w.sy[k] = 0; }
        w.count = w.head = kRestMinSamples;
    }
    for (int n = 0; n < 8; ++n) {
        push_right(0.8f);
        axis(LX, 0.0f);
        axis(LY, 0.0f);
    }
    push_right(0.97f);
    check(reach(0) == 0.9f && best() == 0.9f, "rest edge: where the stick rests nothing is learned, the measured edge is back",
          "reach %.3f, best %.3f", reach(0), best());
    check(reach(32) == 0.8f, "rest edge: the other directions keep what was learned", "reach %.3f", reach(32));
    bool passed = last(LX) != 0;
    write_ini(ancfg::set(read_ini(), "left_blocked", "auto"));
    check(passed && wait_for([] { return last(LX) == 0; }, 2000), "blocked auto: the line the let-gos show is blocked, thumb on");
    axis(LX, -0.9f);
    check(last(LX) < -0.5f, "blocked auto: the other way passes", "x %.3f", last(LX));
    kLogic.quiesce();
    kLogic.shutdown();
    EdgeReach saved = edge_parse(ancfg::get(read_ini(), "left_edge").c_str());
    check(saved.on && saved.r[0] == 0.9f && saved.r[32] == 0.8f, "rest edge: and it is saved", "r0 %.3f", saved.r[0]);
    write_ini(before);
}

void test_devices() {
    // last, since it replaces the devices the other tests use
    instance(8);
    for (uint64_t c : {5, 6}) {
        kLogic.on_create(ANCORA_SCALAR, c, "/input/joystick/x", c * 10 + 1, kIface);
        kLogic.on_create(ANCORA_SCALAR, c, "/input/joystick/y", c * 10 + 2, kIface);
    }
    check(tracked(0, 1) && tracked(0, 3) && tracked(0, 5) && tracked(0, 6), "devices: four left devices are tracked");
    // 6 is the one followed and yet the one heard from longest ago, then 1
    axis(61, 0.1f);
    Sleep(40);
    axis(LX, 0.1f);
    Sleep(40);
    axis(31, 0.1f);
    axis(51, 0.1f);
    check(g_hand[0].stick[g_hand[0].primary].container == 6, "devices: the followed one stays while it is not silent for long");
    kLogic.on_create(ANCORA_SCALAR, 7, "/input/joystick/x", 71, kIface);
    check(tracked(0, 7) && tracked(0, 6) && !tracked(0, 1) && tracked(0, 3) && tracked(0, 5),
          "devices: a fifth replaces the one silent longest, never the one followed");
    check(axis(LX, 0.1f) == -1, "devices: the replaced one passes through");

    kLogic.on_create(ANCORA_SCALAR, 9, "/input/joystick/x", 91, kIface);
    kLogic.on_create(ANCORA_SCALAR, 10, "/input/joystick/x", 101, kIface);
    check(tracked(0, 9) && !tracked(1, 9) && tracked(1, 10) && !tracked(0, 10), "devices: without a role the model name tells the hand");
    kLogic.on_create(ANCORA_SCALAR, 11, "/input/joystick/x", 111, kIface);
    check(!tracked(0, 11) && !tracked(1, 11) && axis(111, 0.3f) == -1, "devices: one that is no hand controller is left alone");
    kLogic.quiesce();
    kLogic.shutdown();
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

void test_pad_buttons() {
    // a pad with no stick chosen still presses the left controller's buttons
    const uint64_t XC = 61, XT = 62, TV = 63, GV = 64, SC = 65, RS = 66;
    auto pad = [](uint64_t buttons, float rt) {
        PadList l = pad_list(0, 0, 0, 0);
        l.read[0].buttons = buttons;
        l.read[0].rt = rt;
        g_fake_pads.set(l);
    };
    auto button = [](uint64_t h, bool on) { bool v = on; kLogic.on_bool(kIface, h, &v, 0); return v; };
    auto armed = [] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].press.armed[PC_LOWER]; };
    std::string t = read_ini();
    const char* const keys[][2] = {{"extras", "1"}, {"left_pad", "off"}, {"left_pad_device", "xinput:0"}, {"right_pad_device", ""},
                                   {"left_pad_buttons", "x:south,trigger:r2,grip:r1,stick:l3,menu:home"}};
    for (auto& kv : keys) t = ancfg::set(t, kv[0], kv[1]);
    write_ini(t);
    pad(0, 0);
    instance(6);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/joystick/click", LC, kIface);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/x/click", XC, kIface);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/x/touch", XT, kIface);
    kLogic.on_create(ANCORA_SCALAR, 1, "/input/trigger/value", TV, kIface);
    kLogic.on_create(ANCORA_SCALAR, 1, "/input/grip/value", GV, kIface);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/system/click", SC, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/system/click", RS, kIface);
    check(g_hand[1].find_input(RS) < 0, "pad buttons: the right controller's system button is left alone");
    check(wait_for(armed), "pad buttons: the pad is read with its stick off");
    axis(TV, 0.1f);
    check(last(TV) == 0.1f, "pad buttons: the controller's own trigger passes");
    pad(pad_bit(PB_SOUTH) | pad_bit(PB_R1) | pad_bit(PB_HOME) | pad_bit(PB_L3), 0.6f);
    check(wait_for([&] { return last_bool(XC) == 1 && last_bool(XT) == 1 && last_bool(SC) == 1 && last_bool(LC) == 1 && last(GV) == 1.0f && last(TV) == 0.6f; }),
          "pad buttons: they press X, the menu button and the stick, the grip fully, the trigger as far as R2 is pulled");
    check(button(XC, false) && button(XC, true), "pad buttons: the controller's own release does not end the pad's press");
    axis(TV, 0.9f);
    check(last(TV) == 0.9f, "pad buttons: the trigger pulled further counts");
    pad(0, 0);
    check(wait_for([&] { return last_bool(SC) == 0 && last_bool(LC) == 0 && last(GV) == 0.0f; }) && last_bool(XC) == 1 && last(TV) == 0.9f,
          "pad buttons: let go, what the controller holds itself stays pressed");
    check(!button(XC, false), "pad buttons: and is let go with the controller");
    axis(TV, 0.0f);
    pad(pad_bit(PB_SOUTH), 0);
    check(wait_for([&] { return last_bool(XT) == 1; }), "pad buttons: pressed again");
    g_fake_pads.set(PadList{});
    check(wait_for([&] { return last_bool(XC) == 0 && last_bool(XT) == 0; }), "pad buttons: a pad that goes away lets go");
    pad(0, 0);
    check(wait_for(armed), "pad buttons: the pad is back");
    pad(pad_bit(PB_SOUTH), 0);
    bool pressed = wait_for([&] { return last_bool(XC) == 1; });
    write_ini(ancfg::set(read_ini(), "extras", "0"));
    check(pressed && wait_for([&] { return last_bool(XC) == 0; }), "pad buttons: extra pages hidden, everything is let go");
    float v = 0.2f;
    check(kLogic.on_scalar(kIface, TV, &v, 0) == -1 && v == 0.2f, "pad buttons: not in use, the trigger is left to the loader");
    pad(0, 0);
    write_ini(ancfg::set(read_ini(), "extras", "1"));
    wait_for(armed);
    pad(pad_bit(PB_SOUTH), 0);
    pressed = wait_for([&] { return last_bool(XC) == 1; });
    kLogic.quiesce();
    kLogic.shutdown();
    check(pressed && last_bool(XC) == 0, "pad buttons: shutdown lets go of them");
}

void test_one_controller() {
    // left controller 1 and right controller 2; the gamepad plays the left one
    const uint64_t XC = 61;
    auto pose = [](uint32_t device, double x, bool connected) {
        DriverPose_t p{};
        p.qRotation.w = p.qWorldFromDriverRotation.w = p.qDriverFromHeadRotation.w = 1;
        p.vecPosition[0] = x;
        p.result = TrackingResult_Running_OK;
        p.poseIsValid = p.deviceIsConnected = connected;
        return kLogic.on_pose(device, &p);
    };
    auto sends = [](uint32_t d) { std::lock_guard<std::mutex> lk(g_fake_mu); return g_pose_sends[d]; };
    auto sent = [](uint32_t d) { std::lock_guard<std::mutex> lk(g_fake_mu); return g_sent_pose[d]; };
    std::string t = read_ini();
    const char* const keys[][2] = {{"extras", "1"}, {"left_pad", "off"}, {"left_pad_device", "xinput:0"}, {"left_pad_buttons", "x:south,hold:r3"},
                                   {"right_pad_device", ""}, {"one_controller", "1"}};
    for (auto& kv : keys) t = ancfg::set(t, kv[0], kv[1]);
    write_ini(t);
    g_fake_pads.set(pad_list(0, 0, 0, 0));
    instance(7);
    for (uint64_t c : {1, 2}) {
        kLogic.on_create(ANCORA_SCALAR, c, "/input/joystick/x", c * 10 + 1, kIface);
        kLogic.on_create(ANCORA_SCALAR, c, "/input/joystick/y", c * 10 + 2, kIface);
        kLogic.on_create(ANCORA_BOOL, c, "/input/joystick/touch", c * 10 + 3, kIface);
    }
    kLogic.on_create(ANCORA_BOOL, 1, "/input/x/click", XC, kIface);
    kLogic.on_frame();
    touch(true);
    axis(LX, 0.9f);
    bool x = true;
    kLogic.on_bool(kIface, XC, &x, 0);
    pose(0, 0, true);
    check(!pose(1, -0.4, true) && !pose(2, 0.3, true) && sends(1) == 0, "one controller: with both there nothing is changed");
    // the left one drops out with its stick pushed and X held
    check(!pose(1, -0.4, false), "one controller: the drop out itself is passed on");
    pose(2, 0.3, true);
    check(sends(1) == 0, "one controller: a short drop out is not filled in");
    check(wait_for([&] { pose(2, 0.3, true); return sends(1) > 0; }) && std::fabs(sent(1).vecPosition[0] + 0.3) < 1e-9 && sent(1).deviceIsConnected &&
              sent(1).poseIsValid, "one controller: after a while the left one is the right one's mirror image");
    check(sends(2) == 0 && !pose(2, 0.3, true), "one controller: the right one is left alone");
    // SteamVR takes the speeds by the pose's parts, so the mirrored one keeps them
    DriverPose_t grip{};
    grip.qRotation.w = grip.qWorldFromDriverRotation.w = grip.qDriverFromHeadRotation.w = 1;
    grip.vecPosition[0] = 0.3;
    grip.vecDriverFromHeadTranslation[0] = 0.02; grip.vecDriverFromHeadTranslation[2] = -0.1;
    for (int k = 0; k < 3; ++k) grip.vecVelocity[k] = grip.vecAngularVelocity[k] = k + 1;
    grip.result = TrackingResult_Running_OK;
    grip.poseIsValid = grip.deviceIsConnected = true;
    kLogic.on_pose(2, &grip);
    DriverPose_t g = sent(1);
    check(g.vecDriverFromHeadTranslation[0] == -0.02 && g.vecDriverFromHeadTranslation[2] == -0.1 && std::fabs(g.vecVelocity[0] + 1) < 1e-9 &&
              std::fabs(g.vecVelocity[2] - 3) < 1e-9 && g.vecAngularVelocity[0] == 1 && g.vecAngularVelocity[1] == -2 && g.vecAngularVelocity[2] == -3,
          "one controller: the grip offset and the speeds are mirrored too");
    check(pose(1, -0.4, false), "one controller: the left one's own empty poses are dropped meanwhile");
    check(wait_for([&] { return last(LX) == 0.0f && last_bool(XC) == 0; }), "one controller: what it held when it went away is let go");
    check(wait_for([&] { pose(2, 0.3, true); std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].press.armed[PC_LOWER] && g_state.get()->hand[0].position == TWIN_MIRRORED; }),
          "one controller: the panel sees it");
    PadList l = pad_list(0, 0, 0, 0);
    l.read[0].buttons = pad_bit(PB_SOUTH);
    g_fake_pads.set(l);
    check(wait_for([&] { pose(2, 0.3, true); return last_bool(XC) == 1; }), "one controller: the gamepad presses its buttons");
    // hold: the hand stays where it is, without speed, until the next press
    auto tap_hold = [&] {
        l.read[0].buttons = pad_bit(PB_R3);
        g_fake_pads.set(l);
        bool down = wait_for([&] { pose(2, 0.3, true); std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].press.down[PC_HOLD]; });
        l.read[0].buttons = 0;
        g_fake_pads.set(l);
        return down && wait_for([&] { pose(2, 0.3, true); std::lock_guard<std::mutex> lk(g_mu); return !g_hand[0].press.down[PC_HOLD]; });
    };
    auto position = [] { std::lock_guard<std::mutex> lk(g_mu); return g_state.get()->hand[0].position; };
    kLogic.on_pose(2, &grip);
    bool held = tap_hold();
    double hx = sent(1).vecPosition[0];
    kLogic.on_pose(2, &grip);
    pose(2, 0.6, true);
    check(held && sent(1).vecPosition[0] == hx && sent(1).vecVelocity[0] == 0 && sent(1).vecAngularVelocity[1] == 0 && sent(1).poseIsValid,
          "one controller: the hold button stops the mirrored hand");
    check(wait_for([&] { pose(2, 0.6, true); return position() == TWIN_HELD; }), "one controller: the panel sees that too");
    bool freed = tap_hold();
    pose(2, 0.6, true);
    check(freed && std::fabs(sent(1).vecPosition[0] + 0.6) < 1e-9, "one controller: pressed again, it moves again");
    tap_hold();               // held when the real one comes back
    // it comes back
    int n = sends(1);
    check(!pose(1, -0.5, true) && !pose(2, 0.3, true) && sends(1) == n, "one controller: the real one takes over with its first good pose");
    // away again, then the right one drops out too
    pose(1, -0.5, false);
    wait_for([&] { pose(2, 0.3, true); return sends(1) > n; });
    pose(2, 0.5, true);
    check(std::fabs(sent(1).vecPosition[0] + 0.5) < 1e-9, "one controller: away again, the hold is over");
    n = sends(1);
    check(!pose(2, 0.3, false) && sends(1) == n + 1 && !sent(1).deviceIsConnected, "one controller: both gone, both show as not connected");
    wait_for([&] { pose(2, 0.3, true); return sends(1) > n + 1; });
    write_ini(ancfg::set(read_ini(), "one_controller", "0"));
    check(wait_for([&] { pose(2, 0.3, true); return !sent(1).deviceIsConnected; }), "one controller: switched off, it shows as not connected");
    write_ini(ancfg::set(read_ini(), "one_controller", "1"));
    wait_for([&] { pose(2, 0.3, true); return sent(1).deviceIsConnected; });
    // the right one stops reporting without a word
    check(wait_for([&] { return !sent(1).deviceIsConnected; }), "one controller: a silent right one ends it too");
    bool again = wait_for([&] { pose(2, 0.3, true); return sent(1).deviceIsConnected; });
    kLogic.quiesce();
    kLogic.shutdown();
    check(again && !sent(1).deviceIsConnected, "one controller: shutdown ends it");
}

void test_twins_clock() {
    // the clock is passed in: a caller can have read it before another thread stored a later pose
    auto good = [](bool on) {
        DriverPose_t p{};
        p.qRotation.w = p.qWorldFromDriverRotation.w = p.qDriverFromHeadRotation.w = 1;
        p.poseIsValid = p.deviceIsConnected = on;
        return p;
    };
    auto sent = [](uint32_t d) { std::lock_guard<std::mutex> lk(g_fake_mu); return g_sent_pose[d]; };
    auto sends = [](uint32_t d) { std::lock_guard<std::mutex> lk(g_fake_mu); return g_pose_sends[d]; };
    const uint64_t T = 1000000;
    Twins t;
    t.follow(0, 21, true, T);
    t.follow(1, 22, false, T);
    t.on_pose(0, good(true), T);
    t.on_pose(21, good(true), T + 16);
    t.on_pose(22, good(true), T);
    check(sends(21) == 0, "one controller: a pose with an older clock does not mirror a controller that is there");
    t.on_pose(22, good(true), T + 2000);
    check(sends(21) == 1 && t.state(0, T + 2000) == TWIN_MIRRORED, "one controller: away, it is mirrored");
    t.toggle_hold(0);
    t.on_pose(22, good(true), T + 2016);
    t.follow(0, 21, true, T + 2000);
    check(t.state(0, T + 2016) == TWIN_HELD, "one controller: a frame with an older clock does not end the hold");
    t.on_pose(21, good(false), T + 2020);
    t.stop();
    check(!sent(21).deviceIsConnected, "one controller: stopped, it is ended");
    // the right hand, whose controller never reported a pose
    Twins r;
    r.follow(0, 31, false, T);
    r.follow(1, 32, true, T);
    r.on_pose(0, good(true), T);
    r.on_pose(31, good(true), T + 2000);
    bool on = sent(32).deviceIsConnected;
    r.follow(0, -1, false, T + 2000);
    r.follow(1, -1, false, T + 2000);
    { std::lock_guard<std::mutex> lk(g_fake_mu); check(on && !g_sent_pose[32].deviceIsConnected && g_pose_via[32] == 31,
          "one controller: a right hand that never had a pose is ended through the left one's driver"); }
    // after a reload: known to be gone, mirrored with the first pose of the other one
    Twins g;
    g.follow(0, 41, true, T, true);
    g.follow(1, 42, false, T);
    g.on_pose(0, good(true), T);
    g.on_pose(42, good(true), T);
    check(g.state(0, T) == TWIN_MIRRORED, "one controller: still away after a reload, it is mirrored again at once");
    t.stop(); r.stop(); g.stop();
}

void test_rest_samples() {
    // a hand of its own, so the times are passed in
    Settings set;
    set.enable = true;
    auto hand = [&](uint64_t h) {
        auto hd = std::make_unique<Hand>();
        hd->name = "left";
        hd->set = &set;
        hd->cfg.edge.on = false;
        hd->add(Stick::X, 1, h, kIface);
        hd->add(Stick::Y, 1, h + 1, kIface);
        hd->add(Stick::TOUCH, 1, h + 2, kIface);
        return hd;
    };
    // drifts to its rim after the let-go and jitters there, so the gate's fallback opens
    for (int learned = 0; learned < 2; ++learned) {
        auto hd = hand(910 + learned * 10);
        hd->cfg.blocked.learned = learned != 0;
        set.center_check = true;
        Stick& s = hd->stick[hd->primary];
        double t = 0;
        s.gate.on_touch(true, t);
        s.gate.on_touch(false, t);
        for (int k = 0; k < 300; ++k, t += 10) {
            float x = 0.95f + (k % 2 ? 0.006f : 0.0f);
            s.raw_x = x;
            s.pair.update(true, x);
            s.pair.update(false, 0);
            s.gate.on_stick(x, t, x, 0);
            hd->frame(t);
        }
        check(hd->rest.count == learned, learned ? "blocked auto: a stick that drifts to its rim gives a let-go"
                                                  : "blocked auto: without it the fallback counts as a thumb, as before", "%d", hd->rest.count);
    }
    // goes away while it is pushed
    auto hd = hand(930);
    Stick& s = hd->stick[hd->primary];
    s.touch = true;
    s.gate.on_touch(true, 0);
    s.raw_x = 0.9f;
    s.pair.update(true, 0.9f);
    s.pair.update(false, 0);
    hd->frame(5);
    hd->let_go(10);
    for (double t = 20; t < 4000; t += 10) hd->frame(t);
    check(hd->rest.count == 0, "one controller: a stick pushed when its controller went away gives no let-go");
}

} // namespace

void test_rules() {
    // left controller 1 and right controller 2, a gamepad picked for the left one
    const uint64_t XC = 61, XT = 62, TV = 63, GV = 64, TC = 67, RX = 21, RY = 22, RT = 23, RC = 24, AC = 71, AT = 72, BC = 73, BT = 74;
    auto button = [](uint64_t h, bool on) { bool v = on; kLogic.on_bool(kIface, h, &v, 0); return v; };   // what games get
    auto rules = [&](const std::string& r) {
        // waits until they are in use: the worker reads the file
        std::string t = read_ini();
        size_t at = t.find("\n[rule ");   // not the example in the comments
        if (at != std::string::npos) t.erase(at + 1);
        write_ini(t + r);
        std::vector<std::string> wrong;
        std::string want;
        for (const Rule& x : rules_parse(r, wrong)) want += x.name + x.text;
        return wait_for([&] {
            std::lock_guard<std::mutex> lk(g_mu);
            std::string now;
            for (const Rule& x : g_rules.rules()) now += x.name + x.text;
            return now == want;
        });
    };
    auto rest = [&] {   // both controllers on, nothing held
        for (uint64_t h : {XC, XT, TC, AC, AT, BC, BT, RC, LC}) button(h, false);
        for (uint64_t h : {TV, GV, LX, LY, RX, RY}) axis(h, 0.0f);
        kLogic.on_frame();
    };
    std::string t = read_ini();
    const char* const keys[][2] = {{"extras", "1"}, {"left_pad", "off"}, {"left_pad_device", "xinput:0"}, {"left_pad_buttons", ""}, {"right_pad_device", ""},
                                   {"one_controller", "0"}, {"mirror_right_on_left_click", "0"}, {"left_touch_gate", "1"}, {"right_touch_gate", "1"},
                                   {"left_deadzone", "0"}, {"right_deadzone", "0"}, {"left_center", ""}, {"right_center", ""}, {"left_edge", ""}, {"right_edge", ""},
                                   {"left_tilt", "0"}, {"right_tilt", "0"}, {"left_average_ms", "0"}, {"right_average_ms", "0"}, {"left_curve", "0"}, {"left_blocked", ""}};
    for (auto& kv : keys) t = ancfg::set(t, kv[0], kv[1]);
    write_ini(t);
    g_fake_pads.set(pad_list(0, 0, 0, 0));
    instance(8);
    for (uint64_t c : {1, 2}) {
        kLogic.on_create(ANCORA_SCALAR, c, "/input/joystick/x", c * 10 + 1, kIface);
        kLogic.on_create(ANCORA_SCALAR, c, "/input/joystick/y", c * 10 + 2, kIface);
        kLogic.on_create(ANCORA_BOOL, c, "/input/joystick/touch", c * 10 + 3, kIface);
        kLogic.on_create(ANCORA_BOOL, c, "/input/joystick/click", c * 10 + 4, kIface);
    }
    kLogic.on_create(ANCORA_BOOL, 1, "/input/x/click", XC, kIface);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/x/touch", XT, kIface);
    kLogic.on_create(ANCORA_BOOL, 1, "/input/trigger/click", TC, kIface);
    kLogic.on_create(ANCORA_SCALAR, 1, "/input/trigger/value", TV, kIface);
    kLogic.on_create(ANCORA_SCALAR, 1, "/input/grip/value", GV, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/a/click", AC, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/a/touch", AT, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/b/click", BC, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/b/touch", BT, kIface);
    float g = 0.2f;
    check(kLogic.on_scalar(kIface, GV, &g, 0) == -1 && g_pad_source == &g_fake_pads && g_fake_pads.closes() >= 0,
          "rules: with none the grip is left to the loader");

    check(rules("[rule lock]\r\nwhen=right.b\r\nmode=toggle\r\ndo=left.grip=1, right.b=0, left.x=1\r\n") && logged("rules: lock"), "rules: read from ancora.ini while it runs");
    rest();
    button(BT, true);
    bool b = button(BC, true);
    check(!b && last(GV) == 1.0f && last_bool(XC) == 1 && last_bool(XT) == 1, "rules: B holds the left grip and X at once, and games do not get B",
          "b %d grip %.2f x %d touch %d", b, last(GV), last_bool(XC), last_bool(XT));
    button(BC, false);
    axis(GV, 0.1f);
    check(last(GV) == 1.0f && button(XC, false), "rules: the grip's own reports do not end it");
    // edge learning and the panel write ancora.ini during play
    write_ini(ancfg::set(read_ini(), "left_deadzone", "0.10"));
    bool seen = wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.deadzone == 0.10f; });
    axis(GV, 0.1f);
    check(seen && last(GV) == 1.0f, "rules: another setting changed, the toggle is still on");
    button(BC, true);
    button(BC, false);
    check(last(GV) == 0.1f && last_bool(XC) == 0 && last_bool(XT) == 0, "rules: B again, the grip is the controller's own", "%.2f", last(GV));
    // the right controller switched off with the toggle on
    button(BC, true);
    button(BC, false);
    bool on = last(GV) == 1.0f;
    g_pose_gone = 2;
    Sleep(300);
    axis(LX, 0.0f);
    kLogic.on_frame();
    bool kept = last(GV) == 1.0f;
    check(on && kept && wait_for([&] { axis(LX, 0.0f); return last(GV) == 0.1f; }), "rules: a controller that goes away lets go of what its rule held, a short drop out does not");
    g_pose_gone = 0;
    kLogic.on_frame();
    kLogic.on_frame();
    check(last(GV) == 0.1f, "rules: and it stays let go when the controller is back");
    // lies still on the table: a pose, but no reports from a driver that only sends changes
    button(BC, true);
    button(BC, false);
    { std::lock_guard<std::mutex> lk(g_mu); for (Stick& s : g_hand[1].stick) if (s.container == 2) s.last_ms = 0; }
    Sleep(50);
    for (int k = 0; k < 170; ++k) { Sleep(10); kLogic.on_frame(); }
    check(last(GV) == 1.0f, "rules: a controller lying still keeps its toggle");
    write_ini(ancfg::set(read_ini(), "extras", "0"));
    check(wait_for([&] { return last(GV) == 0.1f; }) && button(BC, true), "rules: extra pages hidden, all of it is let go and B is B again");
    button(BC, false);
    write_ini(ancfg::set(read_ini(), "extras", "1"));

    // hidden from games: also the press that ends it
    check(rules("[rule lock]\r\nwhen=right.b\r\nmode=toggle\r\ndo=left.grip=1\r\nhide=1\r\n"), "rules: hide is read");
    rest();
    bool first = button(BC, true), held = last(GV) == 1.0f;
    button(BC, false);
    bool second = button(BC, true), ended = last(GV) != 1.0f;
    button(BC, false);
    check(!first && held && !second && ended, "rules: games get neither the press that starts a hidden toggle nor the one that ends it", "%d %d %d %d", first, held,
          second, ended);

    // the panel sees each press of a controller's own buttons at once, whatever rules make of it
    rest();
    auto presses = [](int i) { std::lock_guard<std::mutex> lk(g_mu); return g_state.get()->hand[i].press_count; };
    auto last_press = [](int i) { std::lock_guard<std::mutex> lk(g_mu); return (int)g_state.get()->hand[i].press_control; };
    uint32_t l0 = presses(0), r0 = presses(1);
    button(BT, true);
    bool none = presses(1) == r0;
    button(BC, true);
    button(BC, true);
    bool one = presses(1) == r0 + 1 && last_press(1) == PC_UPPER && presses(0) == l0;
    button(BC, false);
    button(BT, false);
    check(none && one && presses(1) == r0 + 1, "presses: B counts once, its touch and a hidden button's rule do not matter");
    axis(TV, 0.3f);
    none = presses(0) == l0;
    button(TC, true);
    axis(TV, 0.9f);
    axis(TV, 0.45f);
    axis(TV, 0.9f);
    one = presses(0) == l0 + 1 && last_press(0) == PC_TRIGGER;
    button(TC, false);
    axis(TV, 0.0f);
    axis(GV, 0.8f);
    check(none && one && presses(0) == l0 + 2 && last_press(0) == PC_GRIP, "presses: a trigger's click and value are one press, half way counts for a grip");
    axis(GV, 0.0f);
    button(LC, true);
    button(LC, false);
    check(presses(0) == l0 + 3 && last_press(0) == PC_STICK, "presses: a click of the stick counts too");

    // ---- sticks
    check(rules("[rule swap]\r\nmode=always\r\ndo=left.stick.x=right.stick.x, left.stick.y=right.stick.y, right.stick.x=left.stick.x, right.stick.y=left.stick.y\r\n"),
          "rules: a stick swap is read");
    write_ini(ancfg::set(read_ini(), "left_deadzone", "0"));
    wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_hand[0].cfg.deadzone == 0; });
    rest();
    axis(LX, 0.4f);
    check(last(RX) == 0.0f, "rules: a drifting stick the gate holds at 0 does not get into the other one");
    touch(true);
    check(last(RX) == 0.4f && last(LX) == 0.0f, "rules: thumb on, the left stick moves the right one", "%.2f %.2f", last(RX), last(LX));
    button(RT, true);
    axis(RY, -0.7f);
    AncoraHandState l = panel(0), r = panel(1);
    check(last(LY) == -0.7f && last(RY) == 0.0f && l.out_y == -0.7f && r.out_x == 0.4f && !l.gated && !r.gated, "rules: and the other way round, as the panel shows",
          "%.2f %.2f %.2f %.2f", last(LY), last(RY), l.out_y, r.out_x);
    rules("[rule walk]\r\nwhen=left.stick\r\nmode=toggle\r\ndo=left.stick.y=1, left.stick=0\r\n");
    rest();
    check(last(RX) == 0.0f && last(LY) == 0.0f, "rules: taken out, the sticks are their own");
    bool c = click(true);
    check(!c && last(LY) == 1.0f && !click(false) && last(LY) == 1.0f, "rules: a click keeps the stick forward, and games do not get the click");
    touch(false);
    click(true);
    click(false);
    check(wait_for([] { return last(LY) == 0.0f; }), "rules: until the next one");
    button(RT, false);

    // one-handed play uses the click first: games do not get it, so no rule does
    write_ini(ancfg::set(read_ini(), "mirror_right_on_left_click", "1"));
    wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_set.mirror_right_on_left_click; });
    touch(true);
    axis(LX, 0.5f);
    c = click(true);
    check(!c && last(RX) == 0.5f && last(LX) == 0.0f && last(LY) == 0.0f, "rules: one-handed play keeps working beside them");
    rules("[rule press]\r\nmode=always\r\ndo=left.stick=1\r\n");
    kLogic.on_frame();
    kLogic.on_frame();
    check(last_bool(LC) == 1 && button(LC, true), "rules: a click they press stays, also while one-handed play keeps the player's own from games");
    click(false);
    touch(false);
    write_ini(ancfg::set(read_ini(), "mirror_right_on_left_click", "0"));
    wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return !g_set.mirror_right_on_left_click; });

    // ---- the gamepad, with neither its stick nor its buttons mapped on the Gamepad page
    check(rules("[rule pad]\r\nmode=always\r\ndo=left.trigger+=pad.l2, right.stick.x+=pad.rx\r\n[rule a]\r\nwhen=pad.south\r\ndo=right.a=1\r\n"), "rules: for the gamepad are read");
    rest();
    auto pad = [](uint64_t buttons, float lt, float rx) {
        PadList p = pad_list(0, 0, rx, 0);
        p.read[0].buttons = buttons;
        p.read[0].lt = lt;
        g_fake_pads.set(p);
    };
    wait_for([] { std::lock_guard<std::mutex> lk(g_mu); return g_rules_pad.connected; });
    axis(TV, 0.2f);
    pad(pad_bit(PB_SOUTH), 0.7f, 0.1f);
    check(wait_for([&] { return last(TV) == 0.7f && last_bool(TC) == 1 && last_bool(AC) == 1 && last_bool(AT) == 1; }) && last(RX) == 0.0f,
          "rules: the pad presses A and pulls the trigger, its stick inside the deadzone does nothing");
    pad(0, 0, 1.0f);
    check(wait_for([&] { return last(TV) == 0.2f && last_bool(AC) == 0 && last(RX) == 1.0f; }), "rules: let go, and the pad's stick moves the right one");
    pad(pad_bit(PB_SOUTH), 0.7f, 1.0f);
    wait_for([&] { return last_bool(AC) == 1; });
    g_fake_pads.set(PadList{});
    check(wait_for([&] { return last(TV) == 0.2f && last_bool(AC) == 0 && last(RX) == 0.0f; }), "rules: a pad that goes away lets go of everything");
    pad(pad_bit(PB_SOUTH), 0, 0);
    check(!wait_for([&] { return last_bool(AC) == 1; }, 1500), "rules: the press that wakes it does not count");
    pad(0, 0, 0);

    // one controller: the gamepad plays a hand through rules alone, if it is picked for that hand
    auto wanted = [](bool l, bool r) {
        std::lock_guard<std::mutex> lk(g_mu);
        return g_set.one_controller && g_hand[0].twin_wanted() == l && g_hand[1].twin_wanted() == r;
    };
    write_ini(ancfg::set(read_ini(), "one_controller", "1"));
    check(wait_for([&] { return wanted(true, false); }, 1000), "rules: one controller, the hand the gamepad plays by rules can be mirrored");
    rules("[rule a]\r\nwhen=pad.south\r\ndo=right.a=1\r\n[rule b]\r\nwhen=left.x\r\ndo=left.y=1\r\n");
    check(wait_for([&] { return wanted(false, false); }, 1000), "rules: one controller, one it does not play is not");
    write_ini(ancfg::set(read_ini(), "one_controller", "0"));

    // ---- mistakes
    rules("[rule good]\r\nwhen=left.x\r\ndo=right.a=1\r\n[rule bad]\r\nwhen=left.q\r\ndo=right.a=1\r\n");
    check(logged("rules: good") && logged("rule bad left out: nothing is called \"left.q\""), "rules: SteamVR's log says which one is left out and why");
    rest();
    button(XC, true);
    check(last_bool(AC) == 1, "rules: the others work");
    // a new logic dll while X is held: the driver reports it again right after
    kLogic.quiesce();
    kLogic.shutdown();
    check(last_bool(AC) == 0, "rules: shutdown lets go of everything");
    instance(9);
    for (int k = 0; k < 3; ++k) kLogic.on_frame();
    kLogic.on_create(ANCORA_BOOL, 1, "/input/x/click", XC, kIface);
    kLogic.on_create(ANCORA_BOOL, 2, "/input/a/click", AC, kIface);
    axis(LX, 0.0f);
    axis(RX, 0.0f);
    for (int k = 0; k < 3; ++k) kLogic.on_frame();
    button(XC, true);
    check(last_bool(AC) != 1, "rules: a button held while ancora is replaced does not count");
    button(XC, false);
    button(XC, true);
    check(last_bool(AC) == 1, "rules: until it is pressed again");
    button(XC, false);

    // ---- threads: two buttons, a stick, the pad and frames at once; in the end games have
    // what the last inputs give: the right stick at 0.19,1, back on its rim
    check(rules("[rule x]\r\nwhen=left.x\r\ndo=right.a=1, right.stick.y=1\r\n[rule b]\r\nwhen=right.b\r\ndo=left.x=1, left.stick.x=right.stick.x\r\n[rule p]\r\nwhen=pad.south\r\ndo=left.grip=1\r\n"),
          "rules: threads, the rules are read");
    rest();
    touch(true);
    button(RT, true);
    std::atomic<bool> stop{false};
    // as the loader does: what comes back is sent once the logic has let go of its lock
    auto drive = [&](uint64_t h, int n) { for (int k = 0; k < n; ++k) { bool v = k % 2 == 0; kLogic.on_bool(kIface, h, &v, 0); f_bool(kIface, h, v, 0); } };
    std::thread frames([&] { while (!stop) { kLogic.on_frame(); Sleep(1); } });
    std::thread pads([&] { for (int k = 0; !stop; ++k) { pad(k % 2 ? pad_bit(PB_SOUTH) : 0, 0, 0); Sleep(3); } });
    std::thread t1([&] { drive(XC, 20001); }), t2([&] { drive(BC, 20001); }), t3([&] { for (int k = 0; k < 20000; ++k) axis(RX, (k % 90) / 100.0f); });
    t1.join(); t2.join(); t3.join();
    stop = true;
    frames.join(); pads.join();
    pad(0, 0, 0);
    axis(GV, 0.1f);
    check(wait_for([&] { return last(GV) == 0.1f && last_bool(AC) == 1 && last_bool(XC) == 1 && std::fabs(last(RY) - 0.9824f) < 1e-3f && std::fabs(last(RX) - 0.1867f) < 1e-3f && std::fabs(last(LX) - 0.19f) < 1e-6f; }),
          "rules: threads, no input is lost and nothing hangs", "grip %.2f a %d x %d ry %.2f lx %.3f", last(GV), last_bool(AC), last_bool(XC), last(RY), last(LX));
    drive(XC, 2);
    drive(BC, 2);
    check(wait_for([&] { return last_bool(AC) == 0 && last_bool(XC) == 0 && last(RY) == 0.0f && last(LX) == 0.0f; }), "rules: threads, all let go again");
    rest();
    kLogic.quiesce();
    kLogic.shutdown();
}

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
    test_click();
    test_average_settles();
    test_learned_edge_kept_from_panel();
    test_learned_edge_saved();
    test_second_device();
    test_rest_without_updates();
    test_histories_per_device();
    test_threads();
    test_mouse();
    test_mirror();
    test_mirror_rules();
    test_tilt_stick();
    test_stuck_edge();
    test_missed_thumb();
    test_touch_trust();
    test_rest_edge();
    test_pad();
    test_devices();
    test_pad_buttons();
    test_one_controller();
    test_twins_clock();
    test_rest_samples();
    test_rules();
    DeleteFileW(g_ini_path.c_str());
    DeleteFileW((g_dir + L"\\ancora.learn").c_str());
    RemoveDirectoryW(g_dir.c_str());
    RemoveDirectoryW(base.c_str());
    std::printf("%d test(s), %d failure(s)\n", g_count, g_fails);
    return g_fails ? 1 : 0;
}
