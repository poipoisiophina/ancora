// ancora_logic.cpp
// Hot swappable ancora behaviour, loaded by driver_ancora.dll. Tracks each
// hand's /input/joystick/{x,y,touch,click} components, listed in kComponents
// below, and rewrites stick values per ancora.ini, in this order (ancora_output.h):
// touch gate (thumb off the cap -> 0,0), optional moving average, optional center
// offset, optional deadzone (in its shape) and edge stretch, optional curve.
// click is counted (AncoraHandState::click_count), which helps debug a click the game
// never sees, and passes through, except the left one while one-handed play is on:
// held, it hands the left stick over to the right one, and games do not get it. With
// several left devices that is the primary one's click; the others' pass through.
// Every device that creates joystick inputs for a hand (up to kDevices) is
// corrected with that hand's settings. One of them is the hand's primary device:
// the panel shows it, and only its readings teach edge learning and the rest point
// watch; edge learning pauses while the stick is stuck. The newest device starts as
// primary; another device that sends while the primary has been silent for
// kPrimarySilentMs takes over.
// Four takeovers replace all of that for one hand, on every device of it: the panel's
// mouse stick (ancora_mouse.h) while its knob is held, else a gamepad's stick
// (ancora_pad.h) while it is pushed, each read by a thread of its own, else, for the
// right hand, what the left stick would send while its click is held (one-handed
// play); the left stick itself then sends 0,0; else, for either hand, the
// controller's own tilt (ancora_tilt.h) while <hand>_tilt is on, by default only while
// the stick is stuck.
// The buttons of that gamepad press the hand's buttons, trigger and grip as
// <hand>_pad_buttons maps them (kInputs below), beside the controller's own.
// With one_controller on, a hand like that whose controller is away gets the other
// controller's mirrored position (class Twins below, ancora_twin.h).
// The user's rules (ancora_rules.h) come last: they read what games would get after all
// of that and replace some of it.
// Publishes live state to shared memory for the ancora panel and keeps the slowly
// learned stick histories in ancora.learn (ancora_learn.h).
// Rebuild this dll while SteamVR runs; the loader swaps it in. File work runs in
// ancora_logic_init, on the worker thread and in quiesce(), never in start() or
// shutdown(), which run under the loader's exclusive lock.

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
#include "ancora_mouse.h"
#include "ancora_pad_read.h"
#include "ancora_rules.h"
#include "ancora_tilt.h"
#include "ancora_twin.h"

using namespace vr;

namespace {

const AncoraHost* H = nullptr;

const int kDevices = 4;                   // devices tracked per hand
const int kInputMax = 48;                 // buttons, triggers and grips tracked per hand, all its devices
const uint64_t kPrimarySilentMs = 500;    // a primary silent this long gives way to a device that sends
const uint64_t kClickSilentMs = 5000;     // a held click of a device silent this long counts as let go
const uint64_t kConfigPollMs = 250;
const uint64_t kMissingWarnMs = 20000;    // no stick seen this long after start: say so once
const uint64_t kLearnedSaveMs = 60000;    // ancora.learn is written at most this often while running
const double kRestRepeatMs = 50;          // a still stick without readings feeds the rest watch this often
const uint64_t kRuleUnknownMs = 1000;     // a button not reported this long after it was created is let go, for rules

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

// settings that are not per hand
struct Settings {
    bool enable = false;          // master switch; false passes everything through
    bool center_check = false;    // rest point watch on (ancora_rest.h)
    bool extras = false;          // the panel's extra pages shown; off, no gamepad is read, no stick mirrored or tilted
    float pad_deadzone = kPadDeadzoneDefault;
    bool one_controller = false;  // ancora_twin.h
    bool mirror_right_on_left_click = false;   // one-handed play (ancora_config.h)
    TiltSettings tilt[2];                      // the hands' tilt sticks (ancora_tilt.h)
    bool rules = false;                        // a rule is in use (ancora_rules.h)
    int  rules_pad = -1;                       // the hand whose picked gamepad the rules read, -1 = none
    bool rules_pad_sets[2] = {};               // such a rule sets something of this hand
};

// a source that takes over a hand's stick while it is on: games get (x, y)
struct Takeover {
    bool on = false;
    float x = 0, y = 0;
};

// the gamepad stick a hand asks for (ancora_pad.h)
struct PadWant {
    std::string device;
    int stick = PAD_OFF;
    PadButtons buttons;
    bool rules = false;                                                           // rules read it
    bool active() const { return stick != PAD_OFF && !device.empty(); }           // moves the stick
    bool plays() const { return active() || (!device.empty() && buttons.any()); }
    bool reads() const { return plays() || rules; }                               // needs the pad
};

// a button, trigger or grip component of one device, which a gamepad button can press too
struct Input {
    enum Part { CLICK, TOUCH, VALUE };
    std::atomic<uint64_t> h{0};         // 0 = slot free; written under g_mu, read before it is taken
    uint64_t container = 0;
    void* iface = nullptr;
    int control = 0, part = 0;          // PadControl, Part
    float raw = 0;                      // what the controller reports, a bool as 0 or 1
    bool down = false;                  // held, for counting presses
    bool known = false;                 // it reported something since the slot was taken
    uint64_t made_ms = 0;               // when that was
    int settle = 0;                     // frames left to send it again (on_button)
};

// the joystick of one device
struct Stick {
    enum Axis { X = 0, Y = 1, TOUCH = 2, CLICK = 3 };
    // 0 = not found; written under g_mu, read by on_scalar/on_bool before they take it
    std::atomic<uint64_t> hx{0}, hy{0}, ht{0}, hc{0};
    uint64_t container = 0;             // the device the four handles belong to, 0 = slot free
    void* iface = nullptr;
    void* click_iface = nullptr;
    std::string model, serial;
    float raw_x = 0, raw_y = 0;
    bool  touch = false;
    bool  click = false;
    bool  click_sent = false;           // the click as games last got it
    int   click_settle = 0;             // as Input::settle
    bool  click_known = false;          // as Input::known
    uint64_t made_ms = 0;               // when the device took the slot, or its click was made again
    uint32_t click_count = 0;           // presses seen since this device took the slot
    uint64_t last_click_ms = 0;         // GetTickCount64 of the last press, 0 = never
    uint64_t last_ms = 0;               // last update from the controller driver
    uint32_t updates = 0;
    StickPair pair;                     // whole x/y pairs (ancora_learn.h)
    double last_pair_ms = 0;            // when the rest watch last got a pair
    StickAverage avg;
    TouchGate gate;                     // debounce and suspect sensor (ancora_output.h)
    float sent_x = 0, sent_y = 0;       // last values games received
    bool  sent = false;                 // sent_x/sent_y hold real values
    bool  was_closed = false;           // gate state at the last push

    Stick() { avg.reset(); }
    bool used() const { return container != 0; }
    bool has_xy() const { return iface && hx && hy; }
    float magnitude() const { return std::sqrt(raw_x * raw_x + raw_y * raw_y); }

    void clear() {
        hx = 0; hy = 0; ht = 0; hc = 0;
        container = 0;
        iface = click_iface = nullptr;
        model.clear(); serial.clear();
        raw_x = raw_y = 0;
        touch = false;
        click = click_sent = false;
        click_settle = 0;
        click_known = false;
        made_ms = 0;
        click_count = 0;
        last_click_ms = 0;
        last_ms = 0;
        updates = 0;
        pair = StickPair{};
        last_pair_ms = 0;
        avg.reset();
        gate = TouchGate{};
        sent_x = sent_y = 0;
        sent = was_closed = false;
    }
};

// ---- one controller for both hands (ancora_twin.h) ------------------------------------------
enum TwinState { TWIN_UNKNOWN = 0, TWIN_REAL = 1, TWIN_AWAY = 2, TWIN_MIRRORED = 3, TWIN_HELD = 4 };

// Watches the poses drivers report. A controller without a good one for kTwinAwayMs is
// away; while its hand asks for it and the other controller is there, every pose of that
// one is sent mirrored as the pose of this one too, and what its driver still reports is
// dropped. The first good pose of its own ends that. on_pose runs on the driver's
// thread; the lock also covers the sends, so none follows the pose that ended it.
// Never takes g_mu.
class Twins {
public:
    // once a frame: the device of hand i (-1 = none) and whether it may be mirrored;
    // gone: it is known to have no pose, so a new one counts as away at once
    void follow(int i, int32_t device, bool want, uint64_t tick, bool gone = false) {
        std::lock_guard<std::mutex> lk(mu_);
        Dev& d = dev_[i];
        if (d.index != device) {
            end(i);
            d = Dev{};
            d.index = device;
            d.good_ms = gone ? tick - kTwinAwayMs : tick;
        }
        d.want = want;
        // the other one went silent, or this hand no longer asks
        if (d.mirrored && (!want || away(1 - i, tick))) end(i);
    }

    bool on_pose(uint32_t device, const DriverPose_t& p, uint64_t tick) {
        std::lock_guard<std::mutex> lk(mu_);
        const bool good = p.deviceIsConnected && p.poseIsValid;
        if (device == k_unTrackedDeviceIndex_Hmd) {
            if (good) twin_head(head_, world(p));
            return false;
        }
        const int i = dev_[0].index == (int32_t)device ? 0 : dev_[1].index == (int32_t)device ? 1 : -1;
        if (i < 0) return false;
        Dev& d = dev_[i];
        Dev& o = dev_[1 - i];
        d.last = p;
        d.seen = true;
        if (!good) {
            if (d.mirrored) return true;
            if (!p.deviceIsConnected && o.mirrored) end(1 - i);   // both gone
            return false;
        }
        d.good_ms = tick;
        d.mirrored = false;
        if (o.want && o.index >= 0 && head_.ok && away(1 - i, tick)) {
            if (!o.mirrored) { o.mirrored = o.began = true; o.held = false; twin_body_start(head_); body_ms_ = tick; }
            twin_body(head_, world(p).p, since(body_ms_, tick) / 1000.0);
            body_ms_ = tick;
            if (!o.held) o.sent = mirrored(p);
            o.sent.poseTimeOffset = p.poseTimeOffset;
            o.via = device;
            H->send_pose(o.index, device, &o.sent);
        }
        return false;
    }

    uint32_t state(int i, uint64_t tick) {
        std::lock_guard<std::mutex> lk(mu_);
        const Dev& d = dev_[i];
        return d.index < 0 ? TWIN_UNKNOWN : d.mirrored ? d.held ? TWIN_HELD : TWIN_MIRRORED : away(i, tick) ? TWIN_AWAY : TWIN_REAL;
    }

    // stops mirrored hand i where it is in the room, or lets it move again
    void toggle_hold(int i) {
        std::lock_guard<std::mutex> lk(mu_);
        Dev& d = dev_[i];
        if (!d.mirrored) return;
        d.held = !d.held;
        for (int k = 0; k < 3; ++k)
            d.sent.vecVelocity[k] = d.sent.vecAcceleration[k] = d.sent.vecAngularVelocity[k] = d.sent.vecAngularAcceleration[k] = 0;
    }

    // hand i started to mirror the other one since the last call
    bool began(int i) {
        std::lock_guard<std::mutex> lk(mu_);
        bool b = dev_[i].began;
        dev_[i].began = false;
        return b;
    }

    void stop() {
        std::lock_guard<std::mutex> lk(mu_);
        for (int i = 0; i < 2; ++i) { end(i); dev_[i] = Dev{}; }
        head_ = TwinHead{};
    }

private:
    struct Dev {
        int32_t index = -1;
        bool want = false, mirrored = false, began = false;
        bool seen = false;              // last holds a pose its driver reported
        uint64_t good_ms = 0;           // when it last had a good one, or was first followed
        DriverPose_t last{};
        bool held = false;              // mirrored, and stopped at sent
        DriverPose_t sent{};            // the last mirrored pose
        uint32_t via = 0;               // the device it was mirrored from
    };
    std::mutex mu_;
    Dev dev_[2];
    TwinHead head_;
    uint64_t body_ms_ = 0;              // the last twin_body

    // ms from a to b, 0 when b is older: callers read the clock before they get mu_, so
    // another thread can have stored a later time meanwhile
    static uint64_t since(uint64_t a, uint64_t b) { return b > a ? b - a : 0; }

    bool away(int i, uint64_t tick) const { return dev_[i].index < 0 || since(dev_[i].good_ms, tick) >= kTwinAwayMs; }

    static TwinPose part(const double p[3], const HmdQuaternion_t& q) {
        TwinPose t;
        for (int k = 0; k < 3; ++k) t.p[k] = p[k];
        t.q[0] = q.w; t.q[1] = q.x; t.q[2] = q.y; t.q[3] = q.z;
        return t;
    }

    // the device itself in the space shared by every device
    static TwinPose world(const DriverPose_t& p) {
        return twin_chain(twin_chain(part(p.vecWorldFromDriverTranslation, p.qWorldFromDriverRotation), part(p.vecPosition, p.qRotation)),
                          part(p.vecDriverFromHeadTranslation, p.qDriverFromHeadRotation));
    }

    static void put(const TwinPose& t, double p[3], HmdQuaternion_t& q) {
        for (int k = 0; k < 3; ++k) p[k] = t.p[k];
        q = {t.q[0], t.q[1], t.q[2], t.q[3]};
    }

    // Keeps the pose in the parts it came in, because the speeds belong to them: SteamVR
    // takes vecVelocity in the driver's space at the tracked point (before DriverFromHead)
    // and vecAngularVelocity in the tracked point's own space.
    DriverPose_t mirrored(const DriverPose_t& p) const {
        DriverPose_t m = p;   // its time, result and flags
        const TwinPose room = part(p.vecWorldFromDriverTranslation, p.qWorldFromDriverRotation);
        put(TwinPose{}, m.vecWorldFromDriverTranslation, m.qWorldFromDriverRotation);
        put(twin_mirror(head_, twin_chain(room, part(p.vecPosition, p.qRotation))), m.vecPosition, m.qRotation);
        put(twin_flip(part(p.vecDriverFromHeadTranslation, p.qDriverFromHeadRotation)), m.vecDriverFromHeadTranslation,
            m.qDriverFromHeadRotation);
        double v[3];
        twin_rotate(room.q, p.vecVelocity, v);
        twin_mirror_vector(head_, v, m.vecVelocity);
        twin_rotate(room.q, p.vecAcceleration, v);
        twin_mirror_vector(head_, v, m.vecAcceleration);
        twin_flip(p.vecAngularVelocity, true, m.vecAngularVelocity);
        twin_flip(p.vecAngularAcceleration, true, m.vecAngularAcceleration);
        return m;
    }

    // back to what its driver last reported, or not connected when that was nothing
    void end(int i) {
        Dev& d = dev_[i];
        if (!d.mirrored) return;
        d.mirrored = d.began = false;
        DriverPose_t p = d.last;
        if (!d.seen) {
            p = DriverPose_t{};
            p.qRotation.w = p.qWorldFromDriverRotation.w = p.qDriverFromHeadRotation.w = 1;
            p.result = TrackingResult_Uninitialized;
        }
        H->send_pose(d.index, d.via, &p);
    }
};
Twins g_twins;

// One hand: its settings, the devices that report its stick, and what is learned
// from the primary one. Every method runs with g_mu held.
class Hand {
public:
    int index = 0;
    const char* name = "";
    const Settings* set = nullptr;
    ancfg::HandConfig cfg;              // as read; cfg.edge is the reach in use, raised and lowered by learning
    Stick stick[kDevices];
    int primary = -1;                   // index into stick, -1 = no device yet
    RestWatch rest;                     // where the primary stick settles with the thumb off
    EdgeLearnState learn;               // edge learning during play, from the primary stick
    LearnedHand stored;                 // ancora.learn's entry for this hand, or what the last primary had
    bool stored_pending = false;        // stored waits for its controller to become primary
    bool stored_read = false;           // stored came from ancora.learn
    Takeover mouse;                     // the panel's mouse stick, held
    Takeover pad;                       // the gamepad's stick, pushed
    Takeover mirror;                    // one-handed play: this hand copies the other's, held
    Takeover tilt;                      // the controller's tilt, on once its pose is known
    bool parked = false;                // one-handed play: the other hand has this stick, games get 0,0
    bool pad_found = false;             // the picked pad is connected
    Input input[kInputMax];
    PadPresses press;                   // what the picked pad's buttons press now
    RuleHandOut rule;                   // what the rules set for games now

    Hand() { learned_clear(stored); }

    bool correcting() const { return set->enable && cfg.enable; }
    uint64_t key() const { return learn_key(center_format(cfg.center), cfg.edge_typical); }
    bool trusts_touch() const { return cfg.touch_gate && cfg.touch_trust; }
    bool gate_closed(const Stick& s, double now) const { return cfg.touch_gate && s.ht && s.gate.closed(now); }

    // this hand's primary stick's click, for the other hand's mirror takeover; frame()
    // lets go of it when the controller goes silent, add() when it comes back
    bool primary_click() const { return primary >= 0 && stick[primary].click; }

    // what the primary stick sends games, or would while it is parked (0,0 with none);
    // for the other hand's mirror takeover, so one-handed play follows this hand's own
    // correction, including a takeover already on it
    void primary_output(double now, float& x, float& y) const {
        if (primary < 0) { x = y = 0; return; }
        own_output(stick[primary], now, x, y);
    }

    // the other hand copies this stick now (on), so games get 0,0 here, or no longer
    // does. True when that changed
    bool set_parked(bool on, double now) {
        if (on == parked) return false;
        parked = on;
        repush_all(now);
        return true;
    }

    // one-handed play started with the primary stick's click already sent (switched on
    // while it was held, or that device just became primary): games let go of it. The
    // other way round nothing is sent, so no game sees a press that is none
    void withhold_click() {
        if (primary < 0) return;
        Stick& s = stick[primary];
        if (!s.click_sent || !s.click_iface || !s.hc || click_out(primary)) return;   // the pad's press or a rule's stays
        s.click_sent = false;
        H->send_bool(s.click_iface, s.hc, false, 0);
    }

    // the other hand's click asks to take over, or lets go; every device of this hand
    // sends the result. True when that changed anything (panel_live.h sees it)
    bool set_mirror(bool on, float x, float y, double now) { return take(mirror, on, x, y, now); }

    // the device whose pose the tilt stick needs, 0 = not in use
    uint64_t tilt_container() const {
        return set->enable && set->extras && set->tilt[index].on && primary >= 0 && stick[primary].ht
                   ? stick[primary].container : 0;   // no thumb sensor, nothing to start the tilt with
    }

    // learning the edge during play (ancora_edge.h)
    bool edge_learning() const { return correcting() && cfg.edge_on && cfg.edge.on; }

    bool learning_paused() const { return stuck.stuck; }

    // the device StuckWatch judges, 0 = nothing asks for it: the tilt stick, and edge
    // learning, which pauses while the stick is stuck
    uint64_t stuck_container() const {
        return (tilt_container() || edge_learning()) && primary >= 0 && stick[primary].ht ? stick[primary].container : 0;
    }

    // the rest watch collects let-gos: for the center point check, and for StuckWatch,
    // which learns from them when the stick is stuck
    bool watching() const { return set->center_check || cfg.blocked.learned || stuck_container(); }

    // once a frame: pose is container c's, nullptr without a valid one. Until a first
    // pose, and with only_stuck while the stick works, the controller's stick counts.
    // True when that changed anything
    bool step_tilt(uint64_t c, const float* pose, double now) {
        uint64_t want = tilt_container();
        if (want != tilt_of) { tilt_of = want; tilt_stick = TiltStick{}; }
        if (want) tilt_stick.step(set->tilt[index], stick[primary].touch, c == want ? pose : nullptr, now);
        uint64_t judged = stuck_container();
        if (judged != stuck_of) { stuck_of = judged; stuck = StuckWatch{}; }
        bool seen = false;
        if (judged) {
            const Stick& s = stick[primary];
            StuckLimits l = limits();
            seen = stuck.step(s.touch, s.raw_x, s.raw_y, l, now, s.gate.suspect(), cfg.touch_gate);
            if (seen) log(std::string(name) + " stick " + (stuck.stuck ? "stuck at " : "free again at ") +
                          ancfg::num2(s.raw_x) + "," + ancfg::num2(s.raw_y) + ", its limit is " + ancfg::num2(l.limit()) +
                          (set->tilt[index].limit_learn ? " from " + std::to_string(rest.count) + " let-go(s)" : std::string(" as set")) +
                          (!edge_learning() ? "" : stuck.stuck ? ", edge learning paused" : ", edge learning goes on"));
            // the push that ended caught would count its caught readings too
            if (seen && stuck.stuck) learn.learner.drop_push();
        }
        bool was = tilt.on, on = tilt_stick.ready && (stuck.stuck || !set->tilt[index].only_stuck);
        if (!take(tilt, on, tilt_stick.x, tilt_stick.y, now)) return seen;
        if (tilt.on != was) log(std::string("tilt ") + (tilt.on ? "takes over " : "released ") + name + " stick");
        return true;
    }

    // the strip in use: as set, or from this stick's own let-gos
    BlockedStrip blocked() const {
        if (!cfg.blocked.learned) return cfg.blocked;
        return rest.count < kRestMinSamples ? BlockedStrip{} : drift_line(rest.sx, rest.sy, rest.count, cfg.center);
    }

    StickSettings settings() const {
        StickSettings st;
        st.correct = correcting();
        st.deadzone = cfg.deadzone;
        st.center = cfg.center;
        st.deadzone_shape = cfg.deadzone_shape;
        st.curve = cfg.curve;
        st.edge = ancfg::effective_edge(cfg);
        st.edge_full = cfg.edge_full;
        st.blocked = blocked();
        return st;
    }

    // the device a handle belongs to, and its axis; -1 when none of this hand's
    int find(uint64_t h, int& axis) const {
        if (!h) return -1;
        for (int d = 0; d < kDevices; ++d) {
            const Stick& s = stick[d];
            if (s.hx == h) { axis = Stick::X; return d; }
            if (s.hy == h) { axis = Stick::Y; return d; }
            if (s.ht == h) { axis = Stick::TOUCH; return d; }
            if (s.hc == h) { axis = Stick::CLICK; return d; }
        }
        return -1;
    }

    // a component of device c was created (also replayed after a reload); x, y,
    // touch and click of one device share a slot, so handles of two devices never mix
    int add(int axis, uint64_t c, uint64_t h, void* iface) {
        int d = slot_for(c);
        Stick& s = stick[d];
        if (s.container != c) {
            s.clear();
            s.container = c;
            s.model = str_prop(c, Prop_ModelNumber_String);
            s.serial = str_prop(c, Prop_SerialNumber_String);
            if (s.serial.empty()) s.serial = s.model;
            s.made_ms = GetTickCount64();
        }
        (axis == Stick::X ? s.hx : axis == Stick::Y ? s.hy : axis == Stick::TOUCH ? s.ht : s.hc) = h;
        if (axis == Stick::X || axis == Stick::Y) s.iface = iface;   // only x/y are ever sent through iface
        // a controller that comes back: a click held when it dropped out may never be released
        if (axis == Stick::CLICK) {
            s.click = s.click_sent = s.click_known = false;
            s.click_iface = iface;
            s.made_ms = GetTickCount64();
            if (rule.set[PC_STICK]) send_click(d);
        }
        if (d != primary) make_primary(d);   // the newest device starts as primary
        // a takeover holds this hand already (a reload, the controller turned on): it
        // goes out now, not at the controller's next update
        if ((taken() || parked || rule.set[RC_X] || rule.set[RC_Y]) && s.has_xy()) repush(s, 0, now_precise_ms());
        return d;
    }

    // one axis update from device d. The value games get goes out through send_scalar,
    // and the other axis too when this update changed what that should read (the
    // deadzone, the stretch and the gate depend on both axes, and a driver that only
    // sends changed axes would leave it stale). Every send happens under g_mu, so games
    // receive values in the order they were computed, whichever thread computed them.
    int32_t on_axis(int d, bool is_x, float* v, double dt, void* iface, uint64_t h) {
        Stick& s = stick[d];
        double now = now_precise_ms();
        uint64_t tick = GetTickCount64();
        (is_x ? s.raw_x : s.raw_y) = *v;
        s.last_ms = tick;
        ++s.updates;
        if (d != primary && (primary < 0 || tick - stick[primary].last_ms > kPrimarySilentMs)) make_primary(d);
        if (s.pair.update(is_x, *v) && d == primary) on_pair(s, now);
        if (s.ht) {
            int e = GATE_NONE;
            if (trusts_touch()) s.gate.trust_sensor();
            else e = s.gate.on_stick(s.magnitude(), now, s.raw_x, s.raw_y);
            gate_event(e);
            // the gate opens now: StuckWatch decides first, before this reading goes out
            if (e == GATE_SUSPECT && d == primary) step_tilt(0, nullptr, now);
        }
        update_average(s, now);
        float x, y;
        output(s, now, x, y);
        *v = is_x ? x : y;
        float other = is_x ? y : x;
        float& other_sent = is_x ? s.sent_y : s.sent_x;
        if (s.has_xy() && (!s.sent || other != other_sent)) {
            H->send_scalar(s.iface, is_x ? s.hy : s.hx, other, dt);
            other_sent = other;
        }
        (is_x ? s.sent_x : s.sent_y) = *v;
        s.sent = true;
        s.was_closed = gate_closed(s, now);
        return H->send_scalar(iface, h, *v, dt);
    }

    // the thumb sensor of device d; true when it changed
    bool on_touch(int d, bool v, double dt) {
        Stick& s = stick[d];
        s.last_ms = GetTickCount64();
        if (v == s.touch) return false;
        double now = now_precise_ms();
        s.touch = v;
        s.gate.on_touch(v, now);
        update_average(s, now);
        repush(s, dt, now);
        return true;
    }

    // the stick's click of device d: counted, and kept from games when withhold is set;
    // true when it changed, so the panel sees the press without waiting for a poll
    bool on_click(int d, bool* v, bool withhold) {
        Stick& s = stick[d];
        s.last_ms = GetTickCount64();
        const bool counts = s.click_known || s.last_ms - s.made_ms >= kRuleUnknownMs;   // as in note_input
        s.click_known = true;
        bool pressed = *v;
        if (withhold) *v = false;
        if (press.down[PC_STICK]) *v = true;
        s.click_sent = *v;
        if (pad_want().buttons.any() || set->rules) s.click_settle = 2;
        if (pressed == s.click) return false;
        s.click = pressed;
        if (pressed) { ++s.click_count; s.last_click_ms = s.last_ms; }
        if (pressed && counts && d == primary) { ++press_count; press_control = PC_STICK; }
        return true;
    }

    // what changes without a new reading, once per server frame; true when the panel
    // should see it now
    bool frame(double now) {
        bool changed = false;
        uint64_t tick = GetTickCount64();
        for (Input& in : input)
            if (in.settle > 0) { --in.settle; send_input(in); }
        for (int d = 0; d < kDevices; ++d) {
            Stick& s = stick[d];
            if (!s.used()) continue;
            if (s.click_settle > 0) { --s.click_settle; send_click(d); }
            // a controller that drops out with its click held (battery, sleep) never sends
            // the release, and one-handed play would hold the other stick for good
            if (s.click && tick - s.last_ms >= kClickSilentMs) {
                s.click = false;
                changed = true;
            }
            // a stick frozen at its rim sends no new values from a driver that only
            // sends changes: the stuck check (ancora_output.h) has to run here too
            if (s.ht && s.gate.suspect()) gate_event(s.gate.on_stick(s.magnitude(), now, s.raw_x, s.raw_y));
            // keep the average moving when a driver only sends changes: a stick that
            // stopped must still settle on its real position
            if (s.avg.count) {
                update_average(s, now);
                repush(s, 0, now, true);
            } else if (gate_closed(s, now) != s.was_closed) {   // the release debounce ran out
                update_average(s, now);
                repush(s, 0, now);
                changed = true;
            }
            // the same for the rest watch: a still stick gets its last pair again
            if (d == primary && watching() && s.ht && s.pair.seq && now - s.last_pair_ms >= kRestRepeatMs) {
                s.last_pair_ms = now;
                if (rest.feed(s.pair.x, s.pair.y, thumb_off(s, now), now)) note_rest();
            }
        }
        return changed;
    }

    // a new ancora.ini; edge_text: <hand>_edge as written there
    void apply(ancfg::HandConfig c, const std::string& edge_text) {
        EdgeReach eff = ancfg::effective_edge(c);
        learn.reload(eff, ancfg::effective_edge(cfg), edge_text, c.edge_base);
        if (eff.on) c.edge = eff;   // keeps learning not saved yet
        // the edge histories are measured on the centered stick in one learning mode
        if (learn_key(center_format(c.center), c.edge_typical) != key()) learn.learner = EdgeLearner{};
        // center point check off: the watch pauses, keeping its let-gos, so switching
        // it on again carries on counting from there (ancora_rest.h)
        if (!watching()) rest.pause();
        cfg = c;
        // a fallback that is open ends with the switch, not at the next reading
        if (trusts_touch()) for (Stick& s : stick) s.gate.trust_sensor();
    }

    // after a config change or a shutdown: every stick sends again
    void repush_all(double now) {
        for (Stick& s : stick)
            if (s.used()) { update_average(s, now); repush(s, 0, now); }
    }

    // the panel's mouse stick holds this hand's stick at x, y (on), or lets go of it;
    // every device of the hand sends the result. True when that changed anything
    bool set_mouse(bool on, float x, float y, double now) {
        bool was = mouse.on;
        if (!take(mouse, on, x, y, now)) return false;
        if (on != was) log(std::string("mouse stick ") + (on ? "takes over " : "released ") + name + " stick");
        return true;
    }

    // what this hand's gamepad gives now (pad_use); true when the panel should see it
    bool set_pad(const PadUse& u, double now) {
        bool found = u.index >= 0, seen = found != pad_found;
        pad_found = found;
        return take(pad, u.on, u.x, u.y, now) || seen;
    }

    // ---- the gamepad's buttons
    int find_input(uint64_t h) const {
        if (h) for (int k = 0; k < kInputMax; ++k) if (input[k].h == h) return k;
        return -1;
    }

    // a component of device c was created; made again, it takes its old slot
    void add_input(int control, int part, uint64_t c, uint64_t h, void* iface) {
        int at = -1;
        for (int k = 0; k < kInputMax && at < 0; ++k)
            if (input[k].h && input[k].container == c && input[k].control == control && input[k].part == part) at = k;
        for (int k = 0; k < kInputMax && at < 0; ++k) if (!input[k].h) at = k;
        if (at < 0) { at = next_input; next_input = (next_input + 1) % kInputMax; }   // full: the oldest goes
        Input& in = input[at];
        in.container = c;
        in.iface = iface;
        in.control = control;
        in.part = part;
        in.raw = 0;
        in.down = false;
        in.settle = 0;
        in.known = false;
        in.made_ms = GetTickCount64();
        in.h = h;
        if (press.down[control] || press.value[control] > 0 || rule.set[control]) send_input(in);
    }

    // the controller's own button, trigger or grip k reported v; true when that is a new press
    // of the primary one. A first report soon after it was created may be of one held all along
    bool note_input(int k, float v) {
        Input& in = input[k];
        input_ms = GetTickCount64();
        const bool counts = in.known || input_ms - in.made_ms >= kRuleUnknownMs, was = in.down;
        in.raw = v;
        in.known = true;
        if (in.part == Input::TOUCH) return false;
        in.down = v >= (was ? kRuleUp : kRuleDown);
        if (was || !in.down || !counts || primary < 0 || in.container != stick[primary].container) return false;
        for (const Input& o : input)   // a trigger reports its click and its value: one press
            if (&o != &in && o.h && o.down && o.container == in.container && o.control == in.control) return false;
        ++press_count;
        press_control = in.control;
        return true;
    }

    // ---- rules (ancora_rules.h)
    // once a frame: whether the primary controller is on: it has a pose, or it reported
    // something, less than kTwinAwayMs ago
    void rules_follow(uint64_t c, bool posed) {
        uint64_t tick = GetTickCount64();
        if (primary < 0 || stick[primary].container != c) { rules_there = false; return; }
        if (c != rules_of) { rules_of = c; pose_ms = input_ms = 0; }
        if (posed) pose_ms = tick;
        uint64_t heard = stick[primary].last_ms;
        if (input_ms > heard) heard = input_ms;
        if (pose_ms > heard) heard = pose_ms;
        rules_there = tick - heard < kTwinAwayMs;
    }

    // what games would get from the primary controller without rules
    void rules_in(RuleHandIn& r, bool with_stick, double now) const {
        r.there = rules_there && primary >= 0;
        if (!r.there) return;
        const Stick& s = stick[primary];
        const uint64_t tick = GetTickCount64();
        if (with_stick) base_output(s, now, r.v[RC_X], r.v[RC_Y]);
        if (!s.updates && tick - s.made_ms < kRuleUnknownMs) r.unknown |= 1u << RC_X | 1u << RC_Y;
        r.v[PC_STICK] = click_base(primary) ? 1.0f : 0.0f;
        if (s.hc && !s.click_known && tick - s.made_ms < kRuleUnknownMs) r.unknown |= 1u << PC_STICK;
        // the values last: of a trigger how far it is pulled counts, not its click
        for (int part : {Input::CLICK, Input::VALUE})
            for (const Input& in : input) {
                if (!in.h || in.container != s.container || in.part != part) continue;
                r.v[in.control] = input_base(in);
                if (!in.known && tick - in.made_ms < kRuleUnknownMs) r.unknown |= 1u << in.control;
            }
    }

    // what the rules set now; what changed goes out. True when anything did
    bool set_rules(const RuleHandOut& o, double now) {
        unsigned changed = 0;
        for (int c = 0; c < RC_COUNT; ++c)
            if (o.set[c] != rule.set[c] || o.v[c] != rule.v[c]) changed |= 1u << c;
        if (!changed) return false;
        rule = o;
        for (Input& in : input)
            if (in.h && (changed & (1u << in.control))) send_input(in);
        if (changed & (1u << PC_STICK))
            for (int d = 0; d < kDevices; ++d) send_click(d);
        if (changed & (1u << RC_X | 1u << RC_Y)) repush_all(now);
        return true;
    }

    // the stick's click of device d as games get it now, for the loader to send
    bool sent_click(int d) { return stick[d].click_sent = click_out(d); }

    // the controller's own button k: pressed for games while it or the pad holds it. The
    // loader sends *v after g_mu is let go, so a pad press right then could be overwritten
    // by it: the next frames send the result again
    void on_button(int k, bool* v) {
        Input& in = input[k];
        in.raw = *v ? 1.0f : 0.0f;
        *v = input_out(in) != 0;
        if (pad_want().buttons.any() || set->rules) in.settle = 2;
    }

    // the controller's own trigger or grip k, -1 for the loader to send it: the one
    // pulled further counts
    int32_t on_value(int k, float* v, double dt) {
        Input& in = input[k];
        in.raw = *v;
        if (!pad_want().buttons.any() && !set->rules) return -1;
        *v = input_out(in);
        return H->send_scalar(in.iface, in.h, *v, dt);
    }

    // the picked pad now, nullptr while it is away or none is in use
    void set_pad_buttons(const PadButtons& m, const PadReading* r) {
        const bool hold = press.down[PC_HOLD];
        unsigned changed = press.step(m, r);
        if (!changed) return;
        if (press.down[PC_HOLD] && !hold) g_twins.toggle_hold(index);
        for (Input& in : input)
            if (in.h && (changed & (1u << in.control))) send_input(in);
        if (changed & (1u << PC_STICK))
            for (int d = 0; d < kDevices; ++d) send_click(d);
    }

    // the gamepad stick and buttons this hand asks for: none while ancora is off or the
    // extra pages are hidden
    PadWant pad_want() const {
        PadWant w;
        if (!set->enable || !set->extras) return w;
        w.device = cfg.pad_device;
        w.stick = w.device.empty() ? PAD_OFF : cfg.pad;
        if (!w.device.empty()) w.buttons = cfg.pad_buttons;
        w.rules = set->rules && set->rules_pad == index;
        return w;
    }

    // the primary device, which one-controller play may mirror, 0 = none
    uint64_t twin_container() const { return primary >= 0 && stick[primary].has_xy() ? stick[primary].container : 0; }
    bool twin_wanted() const {
        PadWant w = pad_want();
        return set->one_controller && (w.plays() || (!w.device.empty() && set->rules && set->rules_pad_sets[index]));
    }

    // the primary controller went away: what it last reported may never be let go, and
    // games listen to it again now
    void let_go(double now) {
        if (primary < 0) return;
        Stick& s = stick[primary];
        s.raw_x = s.raw_y = 0;
        s.pair = StickPair{};           // where it was pushed is no rest point
        rest.pause();
        learn.learner.drop_push();
        s.click = false;
        if (s.touch) { s.touch = false; s.gate.on_touch(false, now); }
        update_average(s, now);
        repush(s, 0, now);
        send_click(primary);
        for (Input& in : input)
            if (in.h && in.container == s.container) { in.raw = 0; in.down = false; send_input(in); }
    }

    // shutdown: the sticks go back unfiltered (the caller turns correcting off first)
    void release(double now) {
        mouse = pad = mirror = tilt = Takeover{};
        tilt_stick = TiltStick{};
        stuck = StuckWatch{};
        parked = false;
        pad_found = false;
        rules_there = false;
        set_rules(RuleHandOut{}, now);
        set_pad_buttons(PadButtons{}, nullptr);
        for (Stick& s : stick)
            if (s.used()) { s.avg.reset(); repush(s, 0, now); }
    }

    // learned reach due for ancora.ini: its values, and the edge text it started from
    bool take_edge_save(double now, EdgeReach& edge, EdgeReach& best, std::string& expected) {
        if (!learn.save_due(now)) return false;
        learn.dirty = false;
        if (!cfg.edge_on || !cfg.edge.on) return false;
        edge = cfg.edge;
        best = learn.best;
        expected = learn.text;
        return true;
    }

    // ancora.learn's entry, one controller per hand: what the primary stick has; while
    // it has learned nothing, what waits for another controller
    void snapshot(LearnedHand& out) const {
        if (primary < 0 || stick[primary].serial.empty()) { out = stored; return; }
        learned_take(out, stick[primary].serial, key(), rest, learn.learner);
        if (stored_pending && !learned_any(out)) out = stored;
    }

    // ancora.learn was read: its entry goes to the stick it came from, now or once
    // that controller shows up
    void stored_loaded(const LearnedHand& h) {
        stored = h;
        stored_pending = stored_read = h.serial[0] != 0;
        take_stored();
    }

    void warn_missing(uint64_t since_start) {
        if (missing_warned || since_start < kMissingWarnMs) return;
        for (const Stick& s : stick) if (s.hx) return;
        missing_warned = true;
        // components a controller driver created before ancora loaded are never seen
        log(std::string("no ") + name + " stick seen yet: the controller is off, or its driver "
            "created its inputs before ancora loaded (restart SteamVR with the controller on)");
    }

    void publish(AncoraHandState& h, double now) const {
        h.enable = cfg.enable;
        h.touch_gate = cfg.touch_gate;
        h.deadzone = cfg.deadzone;
        h.average_ms = (uint32_t)cfg.average_ms;
        const Stick* s = primary >= 0 ? &stick[primary] : nullptr;
        if (s) {
            h.raw_x = s->raw_x; h.raw_y = s->raw_y;
            output(*s, now, h.out_x, h.out_y);
            h.touch = s->touch;
            h.click = s->click;
            h.click_count = s->click_count;
            h.last_click_ms = s->last_click_ms;
            h.tracked = (s->hx ? 1u : 0u) | (s->hy ? 2u : 0u) | (s->ht ? 4u : 0u) | (s->hc ? 8u : 0u);
            bool moving = s->raw_x != 0.0f || s->raw_y != 0.0f;
            h.gated = moving && !parked && !rule.set[RC_X] && !rule.set[RC_Y] && h.out_x == 0.0f && h.out_y == 0.0f;
            h.updates = s->updates;
            h.last_update_ms = s->last_ms;
            h.pair_seq = s->pair.seq; h.pair_x = s->pair.x; h.pair_y = s->pair.y;
            h.gate_suspect = s->ht && cfg.touch_gate && s->gate.suspect();
            strncpy_s(h.model, s->model.c_str(), _TRUNCATE);
        } else {
            h.raw_x = h.raw_y = h.out_x = h.out_y = 0;
            h.touch = h.tracked = h.gated = h.updates = h.gate_suspect = 0;
            h.click = h.click_count = 0;
            h.last_click_ms = 0;
            h.last_update_ms = 0;
            h.model[0] = 0;
        }
        h.press_count = press_count;
        h.press_control = (uint32_t)press_control;
        PadWant w = pad_want();
        h.pad = w.active() ? (uint32_t)w.stick : PAD_OFF;
        h.pad_found = w.active() && pad_found;
        h.pad_active = set->enable && pad.on && !mouse.on;
        h.mirror_active = set->enable && mirror.on && !mouse.on && !pad.on;
        h.tilt_stick = !tilt_container() ? 0 : stuck.stuck ? 2 : 1;
        // the stuck watch runs for edge learning too, with the tilt stick off
        h.stuck_watch = !stuck_container() ? 0 : stuck.stuck ? 2 : 1;
        h.position = g_twins.state(index, GetTickCount64());
        h.tilt_limit = h.stuck_watch ? limits().limit() : 0.0f;
        // center point check off: nothing watched, nothing to offer
        h.rest_count = 0; h.rest_moved = 0; h.rest_settled = 0;
        h.rest_x = h.rest_y = h.rest_spread = 0;
        if (set->center_check) {
            h.rest_count = (uint32_t)rest.count;
            h.rest_moved = rest_moved(h.rest_x, h.rest_y) ? 1u : 0u;
            float rx, ry;
            h.rest_settled = rest.rest(rx, ry) ? 1u : 0u;
            rest.approx(rx, ry, h.rest_spread);
            if (h.rest_settled) h.rest_spread = 0;
        }
    }

private:
    TiltStick tilt_stick;
    StuckWatch stuck;

    // learned from the let-gos, or the limit the user set
    StuckLimits limits() const {
        StuckLimits l = stuck_limits(rest, cfg.center.on ? std::sqrt(cfg.center.x * cfg.center.x + cfg.center.y * cfg.center.y) : 0.0f);
        if (!set->tilt[index].limit_learn) l.fixed = set->tilt[index].limit;
        return l;
    }

    int next_input = 0;                 // the slot that goes next when input is full
    uint64_t input_ms = 0;              // when a button, trigger or grip last reported
    uint32_t press_count = 0;           // as in AncoraHandState
    int press_control = 0;
    uint64_t pose_ms = 0;               // when the primary controller last had a pose
    uint64_t rules_of = 0;              // the container pose_ms and input_ms are of
    bool rules_there = false;           // the primary controller is on

    // the controller's own and the gamepad's
    float input_base(const Input& in) const {
        bool down = press.down[in.control];
        float v = press.value[in.control];
        if (in.part == Input::VALUE) return std::fmax(in.raw, v);
        return in.raw != 0 || down || (in.part == Input::TOUCH && v > 0) ? 1.0f : 0.0f;
    }

    // what games get: a rule's value, if one sets it. The finger stays where it is when a
    // rule lets go of a button, and is on it when a rule presses it
    float input_out(const Input& in) const {
        if (!rule.set[in.control]) return input_base(in);
        float v = rule.v[in.control];
        if (in.part == Input::VALUE) return v;
        if (in.part == Input::TOUCH) return v > 0 ? 1.0f : input_base(in);
        return v > 0.5f ? 1.0f : 0.0f;
    }

    void send_input(const Input& in) const {
        if (in.part == Input::VALUE) H->send_scalar(in.iface, in.h, input_out(in), 0);
        else H->send_bool(in.iface, in.h, input_out(in) != 0, 0);
    }

    // the stick's click of device d, without the controller's own while one-handed play
    // keeps that from games
    void send_click(int d) {
        Stick& s = stick[d];
        if (!s.hc || !s.click_iface) return;
        H->send_bool(s.click_iface, s.hc, sent_click(d), 0);
    }

    bool click_base(int d) const {
        bool withheld = index == 0 && d == primary && set->enable && set->extras && set->mirror_right_on_left_click;
        return (stick[d].click && !withheld) || press.down[PC_STICK];
    }

    bool click_out(int d) const { return rule.set[PC_STICK] ? rule.v[PC_STICK] > 0.5f : click_base(d); }

    uint64_t tilt_of = 0;               // the container tilt_stick follows
    uint64_t stuck_of = 0;              // the container stuck judges
    bool rest_logged = false;           // "rest point moved" said once
    bool missing_warned = false;

    // the slot of device c: its own, a free one, else the one heard from least recently
    int slot_for(uint64_t c) {
        for (int d = 0; d < kDevices; ++d) if (stick[d].container == c) return d;
        for (int d = 0; d < kDevices; ++d) if (!stick[d].used()) return d;
        int old = -1;
        for (int d = 0; d < kDevices; ++d)
            if (d != primary && (old < 0 || stick[d].last_ms < stick[old].last_ms)) old = d;
        log(std::string(name) + " stick: more than " + std::to_string(kDevices) + " devices, " +
            stick[old].model + " no longer tracked");
        stick[old].clear();
        return old;
    }

    void make_primary(int d) {
        if (primary >= 0 && primary != d)
            log(std::string(name) + " stick: following " + stick[d].model + " now");
        // another controller starts with its own histories; those of the one before wait
        // in stored until it is back
        LearnedHand was;
        learned_clear(was);
        if (primary >= 0 && stick[primary].serial != stick[d].serial) {
            learned_take(was, stick[primary].serial, key(), rest, learn.learner);
            rest = RestWatch{};
            learn.learner = EdgeLearner{};
            rest_logged = false;
        }
        primary = d;
        learn.learner.drop_push();   // a push of another device is no push of this one
        rest.pause();
        take_stored();
        if (learned_any(was)) { stored = was; stored_pending = true; stored_read = false; }
    }

    void take_stored() {
        if (!stored_pending || primary < 0) return;
        const Stick& s = stick[primary];
        if (s.serial.empty() || s.serial != stored.serial) return;
        stored_pending = false;
        if (learned_give(stored, key(), rest, learn.learner) && stored_read)
            log(std::string(name) + " stick: carried on from ancora.learn, " + std::to_string(rest.count) + " let-go(s)");
    }

    // feed the current raw position to the average; emptied while it is unused, so
    // old positions never leak in when the gate opens
    void update_average(Stick& s, double now) {
        if (!correcting() || cfg.average_ms <= 0 || gate_closed(s, now)) {
            s.avg.reset();
            return;
        }
        s.avg.add(s.raw_x, s.raw_y, now, cfg.average_ms);
    }

    // the takeover games get now, nullptr when the controller's stick counts. mouse and
    // pad are the panel's own deliberate testing tools, mirror is the automatic
    // one-handed takeover from the other hand's click; tilt ranks last, since it is on
    // all the time while the setting is
    const Takeover* taken() const {
        if (!set->enable) return nullptr;
        return mouse.on ? &mouse : pad.on ? &pad : mirror.on ? &mirror : tilt.on ? &tilt : nullptr;
    }

    // a takeover on at x, y, or off; every device of the hand sends the result. True
    // when that changed anything
    bool take(Takeover& t, bool on, float x, float y, double now) {
        if (!on) x = y = 0.0f;
        if (on == t.on && x == t.x && y == t.y) return false;
        t.on = on;
        t.x = x;
        t.y = y;
        repush_all(now);
        return true;
    }

    // what games get: what a rule sets, else what they get without rules
    void output(const Stick& s, double now, float& x, float& y) const {
        base_output(s, now, x, y);
        if (rule.set[RC_X]) x = rule.v[RC_X];
        if (rule.set[RC_Y]) y = rule.v[RC_Y];
    }

    // 0,0 while the other hand has this stick, else its own output
    void base_output(const Stick& s, double now, float& x, float& y) const {
        if (set->enable && parked) { x = y = 0.0f; return; }
        own_output(s, now, x, y);
    }

    void own_output(const Stick& s, double now, float& x, float& y) const {
        // a takeover replaces the controller's stick and all its correction, the held
        // mouse stick before a pushed pad; with ancora off (the master switch) nothing is
        // changed, the takeovers included
        if (const Takeover* t = taken()) { x = t->x; y = t->y; return; }
        stick_output(settings(), gate_closed(s, now), s.avg.count > 0, s.avg.avg_x(), s.avg.avg_y(), s.raw_x, s.raw_y, x, y);
    }

    // re-send both axes, after a change that does not come with a stick update (touch,
    // config, the gate's debounce running out, the average settling); only_changed:
    // nothing is sent when games already have these values
    void repush(Stick& s, double dt, double now, bool only_changed = false) {
        s.was_closed = gate_closed(s, now);
        if (!s.has_xy()) return;
        float x, y;
        output(s, now, x, y);
        if (only_changed && s.sent && x == s.sent_x && y == s.sent_y) return;
        H->send_scalar(s.iface, s.hx, x, dt);
        H->send_scalar(s.iface, s.hy, y, dt);
        s.sent_x = x; s.sent_y = y; s.sent = true;
    }

    // the thumb is off, for the rest watch. The gate's fallback takes a stick at its rim
    // for a push the sensor misses; a strip learned from the let-gos has to see that drift
    bool thumb_off(const Stick& s, double now) const {
        return s.gate.closed(now) || (cfg.blocked.learned && s.gate.suspect());
    }

    // a whole pair from the primary stick
    void on_pair(Stick& s, double now) {
        s.last_pair_ms = now;
        // edge learning during play (ancora_edge.h). The stretch acts on the centered
        // stick, so it learns from centered pairs too. What a stuck stick reports is
        // where it is caught, not how far it reaches
        if (edge_learning() && !stuck.stuck) {
            float x, y;
            center_map(cfg.center, s.pair.x, s.pair.y, x, y);
            // a trusted sensor says no thumb: drift, which ends the push like a let-go
            if (trusts_touch() && s.ht && s.gate.closed(now)) x = y = 0;
            // nor is the strip games get nothing from, or where the stick rests by itself
            RestSkip skip = rest_skip(rest, cfg.center);
            bool left_out = blocked_has(blocked(), cfg.center, s.pair.x, s.pair.y) || skip.has(x, y);
            learn.restore(cfg.edge, skip, now);
            learn.on_pair(cfg.edge, x, y, now, cfg.edge_typical, left_out);
        }
        // the touch sensor itself, not the gate setting: thumb off is thumb off
        if (watching() && s.ht && rest.feed(s.pair.x, s.pair.y, thumb_off(s, now), now)) note_rest();
    }

    // the stick settles further than kRestMoved from its saved center (0,0 without
    // one); x, y: the settled rest point, or 0,0 while there is none yet
    bool rest_moved(float& x, float& y) const {
        return rest.moved(cfg.center.on ? cfg.center.x : 0.0f, cfg.center.on ? cfg.center.y : 0.0f, x, y);
    }

    // a let-go gave a rest sample: say once when the stick has settled somewhere
    // else, and again after it is back near its center
    void note_rest() {
        if (!set->center_check) return;
        float x, y;
        bool moved = rest_moved(x, y);
        if (moved == rest_logged) return;
        rest_logged = moved;
        char line[160];
        if (moved)
            std::snprintf(line, sizeof(line), "%s stick now rests at %.3f,%.3f with the thumb off, away from its center",
                          name, x, y);
        else
            std::snprintf(line, sizeof(line), "%s stick rests at its center again", name);
        log(line);
    }

    // what the thumb gate's fallback found (ancora_output.h). The caller's output step
    // sends the result, or frame()'s change check does.
    void gate_event(int e) const {
        if (e == GATE_SUSPECT)
            log(std::string(name) + " stick held at the rim while the thumb sensor reads off: "
                "gate paused until the sensor reads touch again");
        else if (e == GATE_STUCK)
            log(std::string(name) + " stick frozen at the rim with the thumb sensor off: "
                "stuck, not a thumb, gate closed again");
    }
};

// The panel's view of the live state: a named section with one writer, a seqlock
// (ancora_state.h). Closed by shutdown(), or at the latest when the dll unloads.
class SharedState {
public:
    ~SharedState() { close(); }

    void open(uint32_t generation) {
        static_assert(sizeof(AncoraState) <= ANCORA_STATE_BYTES, "state must fit the section");
        map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ANCORA_STATE_BYTES,
                                  L"" ANCORA_STATE_NAME);
        if (!map_) { log("state shared memory failed " + std::to_string(GetLastError())); return; }
        view_ = (AncoraState*)MapViewOfFile(map_, FILE_MAP_WRITE, 0, 0, ANCORA_STATE_BYTES);
        if (!view_) { close(); return; }
        view_->magic = ANCORA_STATE_MAGIC;
        view_->version = ANCORA_STATE_VERSION;
        view_->generation = generation;
        // a previous instance stopped mid write: start from a consistent (even) count
        if (view_->seq & 1) view_->seq = view_->seq + 1;
    }

    void close() {
        if (view_) UnmapViewOfFile(view_);
        if (map_) CloseHandle(map_);
        view_ = nullptr;
        map_ = nullptr;
    }

    AncoraState* get() const { return view_; }

private:
    HANDLE map_ = nullptr;
    AncoraState* view_ = nullptr;
};

// A background thread and its stop event: the one that does the file work, so a
// slow disk or a held ini lock never stalls SteamVR's frame, and the mouse stick's
// reader. stop() joins it; quiesce() calls that before the loader unloads the dll,
// so the destructor only has a thread left when that went wrong.
class Worker {
public:
    ~Worker() {
        if (thread_.joinable()) { SetEvent(stop_); thread_.detach(); }
    }

    void start(void (*body)(HANDLE stop)) {
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (stop_) thread_ = std::thread(body, stop_);
    }

    void stop() {
        if (thread_.joinable()) {
            SetEvent(stop_);
            thread_.join();
        }
        if (stop_) { CloseHandle(stop_); stop_ = nullptr; }
    }

private:
    std::thread thread_;
    HANDLE stop_ = nullptr;
};

std::mutex g_mu;            // guards g_set, g_hand and the shared state
Settings g_set;
Hand g_hand[2];
SharedState g_state;
RuleEngine g_rules;         // the user's rules (ancora_rules.h)
PadReading g_rules_pad;     // the gamepad they read, its sticks past the deadzone
bool g_ruling = false;      // the hands may hold what a rule set
std::string g_rules_said;   // the rules as last logged
Worker g_worker;
Worker g_mouse;             // the mouse stick's reader (mouse_main)
Worker g_pads;              // the gamepads' reader (pad_main)

std::wstring g_ini, g_learn_path;
std::string g_ini_utf8;
FILETIME g_ini_time{};      // of the ancora.ini text last applied; init, then the worker
std::string g_pending_text; // read by ancora_logic_init, applied by start
bool g_pending_ok = false;
std::string g_learned_written;   // ancora.learn as last read or written; worker, then quiesce
uint64_t g_learned_saved_at = 0;
uint64_t g_start_ms = 0, g_last_beat = 0;
bool g_reloaded = false;    // this logic took over from another one while SteamVR ran
bool g_quiesced = false;

// one-handed play in use (ancora_config.h's mirror_right_on_left_click): off while the
// extra pages are hidden, since the panel then shows no switch for it; g_mu held
bool mirror_in_use() { return g_set.enable && g_set.extras && g_set.mirror_right_on_left_click; }

// one-handed play: while in use and the left stick is clicked, the right stick sends
// what the left one would, and the left one sends 0,0. g_mu held. Called
// after anything that could change the left hand's click or output, and once a frame
// for what changes without a new reading there (ancora_output.h). True when either
// stick changed, so the caller publishes
bool refresh_mirror(double now) {
    bool on = mirror_in_use() && g_hand[0].primary_click();
    float x = 0, y = 0;
    if (on) {
        g_hand[0].withhold_click();
        g_hand[0].primary_output(now, x, y);
    }
    bool changed = g_hand[0].set_parked(on, now);
    return g_hand[1].set_mirror(on, x, y, now) || changed;
}

// what the rules make of the inputs now, sent where it changed. g_mu held. Called after
// everything that can change an input or what games get, and once a frame for the rules
// that go by time. True when anything changed
bool step_rules(double now) {
    if (!g_set.rules && !g_ruling) return false;
    RuleOutputs out;
    if (g_set.rules) {
        RuleInputs in;
        for (int i = 0; i < 2; ++i) g_hand[i].rules_in(in.hand[i], g_rules.uses_stick(i), now);
        in.pad = g_rules_pad;
        out = g_rules.step(in, now);
    } else {
        g_rules.reset();
    }
    g_ruling = g_set.rules;
    bool changed = false;
    for (int i = 0; i < 2; ++i) changed |= g_hand[i].set_rules(out.hand[i], now);
    return changed;
}

// after an input of hand i: the left one can move the right stick, and either a rule
bool refresh(int i, double now) {
    bool changed = i == 0 && refresh_mirror(now);
    return step_rules(now) || changed;
}

// copy the current state to shared memory for the panel; g_mu held
void publish() {
    AncoraState* st = g_state.get();
    if (!st) return;
    double now = now_precise_ms();
    st->seq = st->seq + 1;   // odd: write in progress
    MemoryBarrier();
    st->tick_ms = GetTickCount64();
    st->enable = g_set.enable;
    for (int i = 0; i < 2; ++i) g_hand[i].publish(st->hand[i], now);
    MemoryBarrier();
    st->seq = st->seq + 1;   // even: consistent
}

// ancora.ini when it changed since the text last read (force: whatever its time);
// false when it is missing, unchanged or could not be read now (tried again later)
bool read_config(bool force, std::string& text) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &fa)) return false;
    if (!force && CompareFileTime(&fa.ftLastWriteTime, &g_ini_time) == 0) return false;
    if (!ancfg::read_file(g_ini, text)) return false;
    g_ini_time = fa.ftLastWriteTime;
    return true;
}

// ancora.ini's text into use; no file work, so start() can run it under the loader's lock
void apply_config(const std::string& text) {
    ancfg::Config f = ancfg::parse(text);
    std::vector<std::string> wrong;
    std::vector<Rule> rules = rules_parse(text, wrong);
    std::lock_guard<std::mutex> lk(g_mu);
    g_set.enable = f.enable;
    g_set.center_check = f.center_check;
    g_set.extras = f.extras;
    g_set.pad_deadzone = f.pad_deadzone;
    g_set.one_controller = f.one_controller;
    g_set.mirror_right_on_left_click = f.mirror_right_on_left_click;
    for (int i = 0; i < 2; ++i) {
        g_set.tilt[i] = f.tilt[i];
        if (f.hand[i].edge_bad) log(std::string(ancfg::kHandKey[i]) + "_edge unreadable, edge stretch off");
        g_hand[i].apply(f.hand[i], ancfg::get(text, (std::string(ancfg::kHandKey[i]) + "_edge").c_str()));
    }
    // the rules read the gamepad picked for either hand, the left one's when both have one
    g_rules.load(std::move(rules));
    g_set.rules = f.enable && f.extras && g_rules.any();
    g_set.rules_pad = !g_rules.reads_pad() ? -1 : !f.hand[0].pad_device.empty() ? 0 : !f.hand[1].pad_device.empty() ? 1 : -1;
    for (int i = 0; i < 2; ++i) g_set.rules_pad_sets[i] = g_rules.pad_sets(i);
    double now = now_precise_ms();
    for (Hand& hd : g_hand) hd.repush_all(now);
    refresh(0, now);   // picks up a feature toggle at once, including turning it off mid-hold
    publish();
    char line[400];
    const ancfg::HandConfig& l = g_hand[0].cfg;
    const ancfg::HandConfig& r = g_hand[1].cfg;
    EdgeReach el = ancfg::effective_edge(l), er = ancfg::effective_edge(r);
    std::snprintf(line, sizeof(line),
                  "config enable=%d center_check=%d left=%d gate=%d avg=%dms dz=%.2f%s center=%.3f,%.3f edge=%.2f full=%.2f%s curve=%.2f "
                  "right=%d gate=%d avg=%dms dz=%.2f%s center=%.3f,%.3f edge=%.2f full=%.2f%s curve=%.2f",
                  g_set.enable, g_set.center_check, l.enable, l.touch_gate, l.average_ms, l.deadzone,
                  l.deadzone_shape.on ? " shaped" : "", l.center.x, l.center.y, el.on ? el.r[edge_shortest(el)] : 0.0f,
                  l.edge_full, l.edge_typical ? " typical" : "", l.curve,
                  r.enable, r.touch_gate, r.average_ms, r.deadzone, r.deadzone_shape.on ? " shaped" : "",
                  r.center.x, r.center.y, er.on ? er.r[edge_shortest(er)] : 0.0f, r.edge_full,
                  r.edge_typical ? " typical" : "", r.curve);
    log(line);
    for (int i = 0; i < 2; ++i)
        if (f.tilt[i].on && f.extras)
            log(std::string(ancfg::kHandKey[i]) + " stick: tilt on, " + std::to_string(f.tilt[i].dead) + " to " +
                std::to_string(f.tilt[i].full) + " degrees" + (f.tilt[i].only_stuck ? ", only while the stick is stuck" : "") +
                (f.tilt[i].limit_learn ? "" : ", stuck beyond " + ancfg::num2(f.tilt[i].limit)));
    for (const Hand& hd : g_hand) {
        PadWant w = hd.pad_want();
        if (w.active())
            log(std::string(hd.name) + " stick: gamepad " + w.device + ", its " + pad_stick_name(w.stick) +
                " stick takes over while pushed past " + ancfg::num2(g_set.pad_deadzone));
    }
    std::string said;
    for (const Rule& one : g_rules.rules()) if (one.on) said += (said.empty() ? "rules: " : ", ") + one.name;
    if (!said.empty() && !f.extras) said += ", all off while the extra pages are hidden";
    for (const std::string& w : wrong) said += (said.empty() ? "" : "\n") + w;
    if (said == g_rules_said) return;
    g_rules_said = said;
    if (said.empty()) said = "rules: none";
    for (size_t a = 0; a < said.size();) {
        size_t e = said.find('\n', a);
        if (e == std::string::npos) e = said.size();
        log(said.substr(a, e - a));
        a = e + 1;
    }
}

// learned reach into ancora.ini kEdgeSaveMs after the last change. Written only over
// the edge the learning started from, so a measurement or removal the panel wrote
// in the meantime is never overwritten (ancfg::set_edge_if). The file change
// reloads the config, which then holds the same values.
void save_learned_edges(double now) {
    for (int i = 0; i < 2; ++i) {
        Hand& hd = g_hand[i];
        EdgeReach edge, best;
        std::string expected;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (!hd.take_edge_save(now, edge, best, expected)) continue;
        }
        bool stale = false;
        if (!ancfg::set_edge_if(g_ini, i, edge, best, expected, &stale)) {
            // kept for the next try; the ini lock or the file was busy
            std::lock_guard<std::mutex> lk(g_mu);
            hd.learn.dirty = true;
            log(std::string(hd.name) + " edge save failed " + std::to_string(GetLastError()) + ", will retry");
        } else if (stale) {
            log(std::string(hd.name) + " edge learned during play not saved: ancora.ini has a new edge since");
        } else {
            std::lock_guard<std::mutex> lk(g_mu);
            if (hd.learn.text == expected) hd.learn.text = edge_format(edge);   // the file's edge now
            log(std::string(hd.name) + " edge learned during play, saved");
        }
    }
}

// ancora.learn from an earlier logic instance or session
void load_learned() {
    std::string bytes;
    if (!ancfg::read_file(g_learn_path, bytes)) return;
    LearnedFile f;
    if (!learned_parse(bytes, f)) {
        log("ancora.learn is from another version or damaged, learning starts over");
        return;
    }
    std::lock_guard<std::mutex> lk(g_mu);
    for (int i = 0; i < 2; ++i) g_hand[i].stored_loaded(f.hand[i]);
    g_learned_written = bytes;
}

// ancora.learn when it changed, at most every kLearnedSaveMs unless now_please
void save_learned(bool now_please) {
    LearnedFile f;
    std::memset(&f, 0, sizeof f);
    learned_header(f);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (int i = 0; i < 2; ++i) g_hand[i].snapshot(f.hand[i]);
    }
    if (!f.hand[0].serial[0] && !f.hand[1].serial[0]) return;   // nothing learned about any stick
    std::string bytes = learned_bytes(f);
    if (bytes == g_learned_written) return;
    uint64_t tick = GetTickCount64();
    if (!now_please && g_learned_saved_at && tick - g_learned_saved_at < kLearnedSaveMs) return;
    if (ancfg::write_file(g_learn_path, bytes)) {
        g_learned_written = bytes;
        g_learned_saved_at = tick;
    }
}

void worker_main(HANDLE stop) {
    load_learned();
    while (WaitForSingleObject(stop, (DWORD)kConfigPollMs) == WAIT_TIMEOUT) {
        std::string text;
        if (read_config(false, text)) apply_config(text);
        save_learned_edges(now_precise_ms());
        save_learned(false);
    }
}

// ---- mouse stick (ancora_mouse.h) ----------------------------------------------
// The panel's knob block, read only, and the event the panel sets on every write.
class MouseReader {
public:
    ~MouseReader() { close(); }

    bool open() {
        static_assert(sizeof(AncoraMouse) <= ANCORA_MOUSE_BYTES, "mouse block must fit the section");
        map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ANCORA_MOUSE_BYTES,
                                  L"" ANCORA_MOUSE_NAME);
        if (map_) view_ = (const AncoraMouse*)MapViewOfFile(map_, FILE_MAP_READ, 0, 0, ANCORA_MOUSE_BYTES);
        changed_ = CreateEventW(nullptr, FALSE, FALSE, L"" ANCORA_MOUSE_EVENT);
        if (view_ && changed_) return true;
        log("mouse stick shared memory failed " + std::to_string(GetLastError()) + ", mouse stick off");
        close();
        return false;
    }

    void close() {
        if (view_) UnmapViewOfFile(view_);
        if (map_) CloseHandle(map_);
        if (changed_) CloseHandle(changed_);
        view_ = nullptr;
        map_ = changed_ = nullptr;
    }

    HANDLE changed() const { return changed_; }

    // the block as one consistent copy; false when the panel was writing every try
    bool read(AncoraMouse& out) const {
        for (int tries = 0; tries < 4; ++tries) {
            uint32_t a = view_->seq;
            MemoryBarrier();
            out.magic = view_->magic;
            out.tick_ms = view_->tick_ms;
            out.hand = view_->hand;
            out.x = view_->x;
            out.y = view_->y;
            MemoryBarrier();
            if (!(a & 1) && a == view_->seq) return true;
        }
        return false;
    }

private:
    HANDLE map_ = nullptr, changed_ = nullptr;
    const AncoraMouse* view_ = nullptr;
};

// the mouse stick's thread: wakes on every write of the panel, and while a knob is
// held every kMouseCheckMs too (MouseHold says what the block means now)
void mouse_main(HANDLE stop) {
    MouseReader block;
    if (!block.open()) return;
    MouseHold hold;
    for (;;) {
        HANDLE w[2] = {stop, block.changed()};
        DWORD r = WaitForMultipleObjects(2, w, FALSE, hold.held() ? kMouseCheckMs : INFINITE);
        if (r == WAIT_OBJECT_0 || r == WAIT_FAILED) break;
        AncoraMouse m{};
        bool read = block.read(m);
        if (!hold.step(read, m, GetTickCount64())) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        double now = now_precise_ms();
        bool any = false;
        for (int i = 0; i < 2; ++i) any |= g_hand[i].set_mouse(hold.holds(i), hold.x, hold.y, now);
        any |= step_rules(now);
        if (any) publish();
    }
}

// ---- gamepads (ancora_pad.h, ancora_pad_read.h) ----------------------------------------
PadReader g_pad_reader;
PadSource* g_pad_source = &g_pad_reader;   // test\ancora_logic_test.cpp puts a list of its own here

const uint64_t kPadScanMs = 1000;   // the pad list is looked at again this often
const LONGLONG kPadPollMs = 4;      // the pads in use are read this often
const DWORD kPadIdleMs = 250;       // no hand with a pad: how often the thread looks again

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

// A wait of a few milliseconds: a plain Sleep or wait timeout rounds up to the system
// tick of about 15.6 ms. High resolution where Windows has it, else a plain timer.
class PollTimer {
public:
    PollTimer() {
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer_) timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    ~PollTimer() { if (timer_) CloseHandle(timer_); }
    PollTimer(const PollTimer&) = delete;
    PollTimer& operator=(const PollTimer&) = delete;

    // false when stop was set (or the wait failed)
    bool wait(HANDLE stop, LONGLONG ms) {
        if (!timer_) return WaitForSingleObject(stop, (DWORD)ms) == WAIT_TIMEOUT;
        LARGE_INTEGER due;
        due.QuadPart = -ms * 10000;   // relative, in 100 ns units
        SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE);
        HANDLE w[2] = {stop, timer_};
        return WaitForMultipleObjects(2, w, FALSE, INFINITE) == WAIT_OBJECT_0 + 1;
    }

private:
    HANDLE timer_ = nullptr;
};

// what the hands ask for, under g_mu; one pad stick moves one hand, the left one
// keeps it when both ask for the same (an ini edited by hand)
bool pad_wants(PadWant (&want)[2]) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (int i = 0; i < 2; ++i) want[i] = g_hand[i].pad_want();
    if (pad_taken(want[1].device, want[1].stick, want[0].device, want[0].stick)) want[1].stick = PAD_OFF;
    return want[0].reads() || want[1].reads();
}

void log_pads(const PadList& l) {
    std::string s;
    for (int k = 0; k < l.count; ++k) s += std::string(k ? ", " : "") + l.id[k] + " (" + l.name[k] + ")";
    log("gamepads: " + (l.count ? s : std::string("none")));
}

// the gamepads' thread. Reads pads only while a hand asks for one: then the list
// every kPadScanMs and the pads in use every kPadPollMs; else it holds no pad open
// and looks at what the hands ask for every kPadIdleMs
void pad_main(HANDLE stop) {
    PadSource& src = *g_pad_source;
    PollTimer timer;
    uint64_t scanned = 0;           // GetTickCount64 of the last scan, 0 = none since the pads were let go
    for (;;) {
        PadWant want[2];
        if (!pad_wants(want)) {
            if (scanned) {
                scanned = 0;
                src.close();
                std::lock_guard<std::mutex> lk(g_mu);
                double now = now_precise_ms();
                bool any = false;
                for (Hand& hd : g_hand) { any |= hd.set_pad(PadUse{}, now); hd.set_pad_buttons(PadButtons{}, nullptr); }
                g_rules_pad = PadReading{};
                any |= step_rules(now);
                if (any) publish();
            }
            if (WaitForSingleObject(stop, kPadIdleMs) != WAIT_TIMEOUT) break;
            continue;
        }
        uint64_t tick = GetTickCount64();
        if (!scanned || tick - scanned >= kPadScanMs) {
            scanned = tick;
            if (src.scan()) log_pads(src.list());
        } else {
            int k0 = want[0].reads() ? src.list().find(want[0].device) : -1;
            int k1 = want[1].reads() ? src.list().find(want[1].device) : -1;
            if (k0 >= 0) src.poll(k0);
            if (k1 >= 0 && k1 != k0) src.poll(k1);
        }
        {
            std::lock_guard<std::mutex> lk(g_mu);
            double now = now_precise_ms();
            bool any = false;
            for (int i = 0; i < 2; ++i) {
                any |= g_hand[i].set_pad(pad_use(want[i].stick, want[i].device, g_set.pad_deadzone, src.list()), now);
                int k = src.list().find(want[i].device);
                g_hand[i].set_pad_buttons(want[i].buttons, k >= 0 ? &src.list().read[k] : nullptr);
            }
            int k = want[0].rules ? src.list().find(want[0].device) : want[1].rules ? src.list().find(want[1].device) : -1;
            PadReading now_read = k >= 0 ? src.list().read[k] : PadReading{};
            g_rules_pad = now_read;
            pad_map(g_set.pad_deadzone, now_read.lx, now_read.ly, g_rules_pad.lx, g_rules_pad.ly);
            pad_map(g_set.pad_deadzone, now_read.rx, now_read.ry, g_rules_pad.rx, g_rules_pad.ry);
            any |= step_rules(now);
            if (any) publish();
        }
        if (!timer.wait(stop, kPadPollMs)) break;
    }
    src.close();
}

// ---- callbacks ---------------------------------------------------------------
// the components ancora tracks: one row to add another (a future controller's extra
// button, say), instead of a new branch in on_create and a new case in on_bool/on_scalar
struct ComponentSpec { int kind; const char* name; int axis; };
const ComponentSpec kComponents[] = {
    {ANCORA_SCALAR, "/input/joystick/x", Stick::X},
    {ANCORA_SCALAR, "/input/joystick/y", Stick::Y},
    {ANCORA_BOOL, "/input/joystick/touch", Stick::TOUCH},
    {ANCORA_BOOL, "/input/joystick/click", Stick::CLICK},
};

// the buttons, triggers and grips a gamepad button can press (ancora_pad.h); hand -1 = both
struct InputSpec { int kind; const char* name; int hand, control, part; };
const InputSpec kInputs[] = {
    {ANCORA_BOOL, "/input/x/click", 0, PC_LOWER, Input::CLICK},
    {ANCORA_BOOL, "/input/x/touch", 0, PC_LOWER, Input::TOUCH},
    {ANCORA_BOOL, "/input/y/click", 0, PC_UPPER, Input::CLICK},
    {ANCORA_BOOL, "/input/y/touch", 0, PC_UPPER, Input::TOUCH},
    {ANCORA_BOOL, "/input/system/click", 0, PC_MENU, Input::CLICK},
    {ANCORA_BOOL, "/input/a/click", 1, PC_LOWER, Input::CLICK},
    {ANCORA_BOOL, "/input/a/touch", 1, PC_LOWER, Input::TOUCH},
    {ANCORA_BOOL, "/input/b/click", 1, PC_UPPER, Input::CLICK},
    {ANCORA_BOOL, "/input/b/touch", 1, PC_UPPER, Input::TOUCH},
    {ANCORA_SCALAR, "/input/trigger/value", -1, PC_TRIGGER, Input::VALUE},
    {ANCORA_BOOL, "/input/trigger/click", -1, PC_TRIGGER, Input::CLICK},
    {ANCORA_BOOL, "/input/trigger/touch", -1, PC_TRIGGER, Input::TOUCH},
    {ANCORA_SCALAR, "/input/grip/value", -1, PC_GRIP, Input::VALUE},
    {ANCORA_BOOL, "/input/grip/click", -1, PC_GRIP, Input::CLICK},
    {ANCORA_BOOL, "/input/grip/touch", -1, PC_GRIP, Input::TOUCH},
};

void on_create(int kind, uint64_t c, const char* name, uint64_t h, void* iface) {
    for (const InputSpec& s : kInputs)
        if (s.kind == kind && std::strcmp(name, s.name) == 0) {
            int i = hand_of(c);
            if (i < 0 || (s.hand >= 0 && s.hand != i)) return;
            std::lock_guard<std::mutex> lk(g_mu);
            g_hand[i].add_input(s.control, s.part, c, h, iface);
            return;
        }
    int axis = -1;
    for (const ComponentSpec& s : kComponents)
        if (s.kind == kind && std::strcmp(name, s.name) == 0) { axis = s.axis; break; }
    if (axis < 0) return;
    int i = hand_of(c);
    if (i < 0) return;
    std::lock_guard<std::mutex> lk(g_mu);
    int d = g_hand[i].add(axis, c, h, iface);
    if (i == 0) refresh_mirror(now_precise_ms());   // add() may have let go of the click
    publish();
    log(std::string("tracking ") + ancfg::kHandKey[i] + " " + name + " of " + g_hand[i].stick[d].model);
}

void on_bool(void*, uint64_t h, bool* v, double dt) {
    for (Hand& hd : g_hand) {
        int k = hd.find_input(h);
        if (k < 0) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        if (hd.input[k].h != h) return;
        bool pressed = hd.note_input(k, *v ? 1.0f : 0.0f);
        if (step_rules(now_precise_ms()) || pressed) publish();
        hd.on_button(k, v);
        return;
    }
    for (Hand& hd : g_hand) {
        int axis = -1, d = hd.find(h, axis);
        if (d < 0 || (axis != Stick::TOUCH && axis != Stick::CLICK)) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        Stick& s = hd.stick[d];
        bool changed;
        if (axis == Stick::TOUCH) {
            if (s.ht != h) return;   // the slot went to another device meanwhile
            changed = hd.on_touch(d, *v, dt);
        } else {
            if (s.hc != h) return;
            changed = hd.on_click(d, v, hd.index == 0 && d == hd.primary && mirror_in_use());
        }
        // the left hand's touch and click both affect what the right hand's mirror
        // takeover should send (output() runs on whichever stick is primary)
        if (refresh(hd.index, now_precise_ms())) changed = true;
        if (axis == Stick::CLICK) *v = hd.sent_click(d);
        if (changed) publish();
        return;
    }
}

int32_t on_scalar(void* iface, uint64_t h, float* v, double dt) {
    for (Hand& hd : g_hand) {
        int axis = -1, d = hd.find(h, axis);
        if (d < 0 || axis == Stick::TOUCH || axis == Stick::CLICK) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        const Stick& s = hd.stick[d];
        if ((axis == Stick::X ? s.hx : s.hy) != h) return -1;   // the slot went to another device meanwhile
        int32_t r = hd.on_axis(d, axis == Stick::X, v, dt, iface, h);
        refresh(hd.index, now_precise_ms());   // the stick moved
        publish();
        return r;
    }
    for (Hand& hd : g_hand) {
        int k = hd.find_input(h);
        if (k < 0) continue;
        std::lock_guard<std::mutex> lk(g_mu);
        if (hd.input[k].h != h) return -1;
        bool pressed = hd.note_input(k, *v);
        if (step_rules(now_precise_ms()) || pressed) publish();
        return hd.on_value(k, v, dt);
    }
    return -1;
}

void on_frame() {
    double now = now_precise_ms();
    uint64_t tick = GetTickCount64();
    // the pose is read without g_mu: no call into SteamVR's own locks while input
    // updates of other threads wait for it
    uint64_t posed[2], twin[2], ruled[2];
    bool mirror[2];
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (int i = 0; i < 2; ++i) {
            posed[i] = g_hand[i].tilt_container();
            twin[i] = g_set.one_controller ? g_hand[i].twin_container() : 0;
            mirror[i] = g_hand[i].twin_wanted();
            ruled[i] = g_set.rules ? g_hand[i].twin_container() : 0;
        }
    }
    bool began[2];
    for (int i = 0; i < 2; ++i) {
        // after a reload a controller that was away still is: its hand is mirrored again at
        // once, and what it held when it went away is let go again
        float m[12];
        bool gone = g_reloaded && twin[i] && tick - g_start_ms < 1000 && !H->get_pose(twin[i], m);
        g_twins.follow(i, twin[i] ? H->device_of(twin[i]) : -1, mirror[i], tick, gone);
        began[i] = g_twins.began(i);
    }
    float pose[2][12];
    bool valid[2], on[2];
    for (int i = 0; i < 2; ++i) {
        valid[i] = posed[i] && H->get_pose(posed[i], pose[i]);
        float m[12];
        on[i] = ruled[i] && (ruled[i] == posed[i] ? valid[i] : H->get_pose(ruled[i], m));
    }
    std::lock_guard<std::mutex> lk(g_mu);
    bool changed = false;
    for (int i = 0; i < 2; ++i)
        if (began[i]) { g_hand[i].let_go(now); changed = true; }
    for (int i = 0; i < 2; ++i) changed |= g_hand[i].step_tilt(posed[i], valid[i] ? pose[i] : nullptr, now);
    for (Hand& hd : g_hand) changed |= hd.frame(now);
    // what frame() alone changed on the left hand (average settling, the gate's
    // debounce) still has to reach a held mirror takeover
    for (int i = 0; i < 2; ++i) if (ruled[i]) g_hand[i].rules_follow(ruled[i], on[i]);
    changed |= refresh(0, now);
    if (tick - g_last_beat >= kConfigPollMs) {
        g_last_beat = tick;
        for (Hand& hd : g_hand) hd.warn_missing(tick - g_start_ms);
        changed = true;   // heartbeat, so the panel can tell an idle stick from a stopped driver
    }
    if (changed) publish();
}

bool on_pose(uint32_t device, const void* pose) {
    return g_twins.on_pose(device, *(const DriverPose_t*)pose, GetTickCount64());
}

// stops the worker and the mouse stick's reader (a held knob stays until shutdown()
// lets go of it) and saves what is learned and not saved yet. The loader calls this
// before it takes its exclusive lock: both can wait on the ini lock for seconds, and
// while the exclusive lock is held every driver's input updates wait too. What is
// learned between this call and shutdown() is not saved
void quiesce() {
    if (g_quiesced) return;
    g_quiesced = true;
    g_worker.stop();
    g_mouse.stop();
    g_pads.stop();
    save_learned_edges(now_precise_ms() + kEdgeSaveMs);
    save_learned(true);
}

// under the loader's exclusive lock: no file work here (the config was read by init)
void start(uint32_t generation) {
    g_quiesced = false;
    g_start_ms = GetTickCount64();
    g_reloaded = generation > 1;
    g_state.open(generation);
    if (g_pending_ok) apply_config(g_pending_text);
    else { std::lock_guard<std::mutex> lk(g_mu); publish(); }
    g_pending_text.clear();
    g_worker.start(worker_main);
    g_mouse.start(mouse_main);
    g_pads.start(pad_main);
}

void shutdown() {
    // normally already done by quiesce(); the worker must be gone before g_mu is taken
    quiesce();
    g_twins.stop();
    // hand the sticks back unfiltered so nothing stays parked at 0
    std::lock_guard<std::mutex> lk(g_mu);
    g_set.enable = false;
    double now = now_precise_ms();
    for (Hand& hd : g_hand) hd.release(now);
    g_rules = RuleEngine{};
    g_set.rules = g_ruling = false;
    g_rules_pad = PadReading{};
    g_rules_said.clear();
    publish();
    g_state.close();
    log("logic shutdown");
}

const AncoraLogic kLogic{ANCORA_API_VERSION, start, on_create, on_bool, on_scalar, on_frame, on_pose, quiesce, shutdown};

} // namespace

// checks the host, finds the files and reads ancora.ini, so start() has no file
// work to do; touches no shared state (see start)
extern "C" __declspec(dllexport) const AncoraLogic* ancora_logic_init(const AncoraHost* host) {
    if (!host || host->version != ANCORA_API_VERSION) return nullptr;
    H = host;
    for (int i = 0; i < 2; ++i) {
        g_hand[i].index = i;
        g_hand[i].name = ancfg::kHandKey[i];
        g_hand[i].set = &g_set;
    }
    // config lives two levels above the driver root: %LOCALAPPDATA%\ancora\ancora.ini
    std::string top(host->driver_dir);
    for (int up = 0; up < 2; ++up) top = top.substr(0, top.find_last_of("\\/"));
    g_ini_utf8 = top + "\\ancora.ini";
    g_ini = ancfg::widen(g_ini_utf8);
    g_learn_path = ancfg::widen(top + "\\ancora.learn");
    log("config file " + g_ini_utf8);
    g_pending_ok = read_config(true, g_pending_text);
    if (!g_pending_ok && GetFileAttributesW(g_ini.c_str()) == INVALID_FILE_ATTRIBUTES)
        log("no config at " + g_ini_utf8 + ", disabled");
    return &kLogic;
}
