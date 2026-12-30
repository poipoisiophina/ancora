// ancora_learn.h
// The parts of the logic dll's stick handling that need no SteamVR or Windows,
// kept here so test\ancora_test.cpp can run them: forming whole x/y pairs from
// separate axis updates, the bookkeeping of edge learning during play (when
// learned reach is saved, and what a config reload keeps), and what is learned
// slowly about a stick, kept in ancora.learn between logic instances and sessions.

#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include "ancora_center.h"
#include "ancora_edge.h"
#include "ancora_rest.h"

// x and y arrive as two separate updates. A pair is whole once both axes are in;
// the same axis twice in a row means the other one did not change, so the pair
// so far is whole too. Only whole pairs are used for edge learning and published
// to the panel's edge measurement, never a new x with an old y.
struct StickPair {
    float raw_x = 0, raw_y = 0;         // latest value of each axis
    unsigned fresh = 0;                 // bit0 x, bit1 y updated since the last pair
    uint32_t seq = 0;                   // bumps on every pair
    float x = 0, y = 0;                 // the latest whole pair

    // one axis update; returns how many pairs it completed (0, 1 or 2)
    int update(bool is_x, float v) {
        int made = 0;
        unsigned bit = is_x ? 1u : 2u;
        if (fresh & bit) { make(); ++made; }
        (is_x ? raw_x : raw_y) = v;
        fresh |= bit;
        if (fresh == 3) { make(); ++made; }
        return made;
    }

private:
    void make() { x = raw_x; y = raw_y; ++seq; fresh = 0; }
};

const double kEdgeSaveMs = 5000;        // learned reach is saved this long after the last change

// The directions a worn stick goes to by itself (ancora_rest.h), seen from its saved
// center. Out there its drift reads like a push that stops short, also under a resting
// thumb, so edge learning leaves them out: those within kRestSkip of the rest point,
// sideways, when that lies far enough out to count as a push at all.
const float kRestSkip = 0.10f;
const float kRestSkipMost = 0.7071f;    // sine of 45 degrees: from a center near the rim that is
                                        // most of the travel, and the rest still has to learn
const double kSkipRestMs = 300.0;       // left out for this long: resting there, not a push passing by

struct RestSkip {
    bool  on = false;
    float ux = 0, uy = 0, cosw = 1;     // unit direction, and how near it is left out

    // centered x, y
    bool has(float x, float y) const {
        float m = std::sqrt(x * x + y * y);
        return on && m > 0 && (x * ux + y * uy) / m >= cosw;
    }
    bool has_dir(int k) const {
        float a = k * 2 * 3.14159265f / kEdgeSectors;
        return has(std::cos(a), std::sin(a));
    }
};

inline RestSkip rest_skip(const RestWatch& rest, const CenterOffset& c) {
    RestSkip s;
    float x, y, mx, my;
    if (!rest.usable(x, y)) return s;
    center_map(c, x, y, mx, my);
    float m = std::sqrt(mx * mx + my * my);
    if (m <= kEdgeCountFrom) return s;
    float dx = x - (c.on ? c.x : 0.0f), dy = y - (c.on ? c.y : 0.0f);
    float w = std::fmin(kRestSkipMost, kRestSkip / std::sqrt(dx * dx + dy * dy));
    s.on = true;
    s.ux = mx / m;
    s.uy = my / m;
    s.cosw = std::sqrt(1 - w * w);
    return s;
}

// per hand bookkeeping of edge learning
struct EdgeLearnState {
    EdgeLearner learner;
    EdgeReach best;                     // furthest reach ever confirmed (<hand>_edge_base)
    bool dirty = false;                 // learned reach not saved yet
    double last_ms = 0;                 // last change, ms
    std::string text;                   // <hand>_edge as last read from the ini
    double skipped = -1;                // since when readings are left out, -1 = they count
    bool counted = false;               // the push that touched a left out direction ended there

    // a whole pair at time now (ms); typical: learn the typical push, not the
    // furthest (ancora_edge.h); left_out: it lies where drift goes (RestSkip, the blocked
    // strip), which ends the push. Held at the border of that, one push would count again
    // each time it comes out, so it counts once until the stick was back in, or rested
    // there. Returns true when it changed the reach or the best
    bool on_pair(EdgeReach& e, float x, float y, double now, bool typical = false, bool left_out = false) {
        if (left_out) {
            if (skipped < 0) skipped = now;
        } else {
            if (skipped >= 0) counted = now - skipped < kSkipRestMs;
            skipped = -1;
            if (std::sqrt(x * x + y * y) <= kEdgeCountFrom) counted = false;
        }
        if (left_out || counted) x = y = 0;
        if (!learner.feed(e, best, x, y, now, typical)) return false;
        dirty = true;
        last_ms = now;
        return true;
    }

    // the directions left out go back to the furthest reach confirmed there: what
    // lowered them was the stick resting. True when that changed any
    bool restore(EdgeReach& e, const RestSkip& skip, double now) {
        if (!skip.on || !e.on || !best.on) return false;
        bool changed = false;
        for (int k = 0; k < kEdgeSectors; ++k) {
            if (best.r[k] - e.r[k] < kEdgeLearnMin || !skip.has_dir(k)) continue;
            e.r[k] = best.r[k];
            learner.typ_n[k] = learner.typ_head[k] = learner.short_pushes[k] = 0;
            changed = true;
        }
        if (changed) { dirty = true; last_ms = now; }
        return changed;
    }

    // time to save: learned something, and nothing more for kEdgeSaveMs
    bool save_due(double now) const { return dirty && now - last_ms >= kEdgeSaveMs; }

    // the config file was read again. loaded: the edge as read; current: the one in
    // use, with any learning not saved yet; loaded_best: <hand>_edge_base as read
    // (off when the key is missing, then the loaded edge is the best seen so far).
    // When only other keys changed, unsaved learning is kept; a changed edge in the
    // file (a new measurement, removed, or learned values just saved) replaces it.
    void reload(EdgeReach& loaded, const EdgeReach& current, const std::string& loaded_text,
                const EdgeReach& loaded_best) {
        bool same = loaded_text == text;
        if (dirty && same && loaded.on) {
            loaded = current;
        } else {
            dirty = false;
            best = loaded_best.on ? loaded_best : loaded;
            // a best below the reach in use is out of date: the reach is the better floor
            if (best.on && loaded.on)
                for (int k = 0; k < kEdgeSectors; ++k) if (loaded.r[k] > best.r[k]) best.r[k] = loaded.r[k];
        }
        if (!loaded.on) best = EdgeReach{};
        text = loaded_text;
    }
};

// ---- ancora.learn ----------------------------------------------------------------------
// The rest point watch needs kRestMinSamples let-gos, lowering by wear kEdgeLowerPushes
// pushes toward one direction and typical learning kEdgeTypicalMin pushes per direction.
// A logic reload and a new SteamVR session would start all of that over, so the logic
// dll keeps these histories in ancora.learn, next to ancora.ini, per hand, for the
// controller (serial number) they came from. The edge histories are measured on the
// centered stick in a learning mode, so they only carry over while the center and the
// mode are the same (key); the rest points are raw and carry over for the controller.
// A file of another version or size is ignored.

const uint32_t kLearnedMagic = 0x4C434E41u;   // "ANCL"
const uint32_t kLearnedVersion = 1;

struct LearnedHand {
    char     serial[64];                 // the controller, "" = nothing stored
    uint64_t key;                        // learn_key() the edge histories belong to
    float    rest_x[kRestSamples], rest_y[kRestSamples];
    int32_t  rest_head, rest_count;
    int32_t  short_pushes[kEdgeSectors];
    float    short_best[kEdgeSectors];
    float    typ[kEdgeSectors][kEdgeTypicalKeep];
    int32_t  typ_n[kEdgeSectors], typ_head[kEdgeSectors];
};

struct LearnedFile {
    uint32_t magic, version, size, reserved;
    LearnedHand hand[2];
};

inline void learned_clear(LearnedHand& h) { std::memset(&h, 0, sizeof h); }

// h holds at least one let-go or push
inline bool learned_any(const LearnedHand& h) {
    if (h.rest_count > 0) return true;
    for (int d = 0; d < kEdgeSectors; ++d) if (h.short_pushes[d] > 0 || h.typ_n[d] > 0) return true;
    return false;
}

// center and learning mode as the ini spells them (<hand>_center, <hand>_edge_learn)
inline uint64_t learn_key(const std::string& center_text, bool typical) {
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    std::string s = center_text + (typical ? "|typical" : "|best");
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

// the histories of one stick into h
inline void learned_take(LearnedHand& h, const std::string& serial, uint64_t key, const RestWatch& rest,
                         const EdgeLearner& l) {
    learned_clear(h);
    std::memcpy(h.serial, serial.data(), serial.size() < sizeof h.serial ? serial.size() : sizeof h.serial - 1);
    h.key = key;
    for (int k = 0; k < kRestSamples; ++k) { h.rest_x[k] = rest.sx[k]; h.rest_y[k] = rest.sy[k]; }
    h.rest_head = rest.head;
    h.rest_count = rest.count;
    for (int d = 0; d < kEdgeSectors; ++d) {
        h.short_pushes[d] = l.short_pushes[d];
        h.short_best[d] = l.short_best[d];
        for (int k = 0; k < kEdgeTypicalKeep; ++k) h.typ[d][k] = l.typ[d][k];
        h.typ_n[d] = l.typ_n[d];
        h.typ_head[d] = l.typ_head[d];
    }
}

// h's histories back into a stick: the rest points always, the edge histories when
// key matches; a value out of range drops that part. True when anything was taken.
inline bool learned_give(const LearnedHand& h, uint64_t key, RestWatch& rest, EdgeLearner& l) {
    auto finite = [](float v) { return v == v && v > -2.0f && v < 2.0f; };
    bool any = false;
    bool rest_ok = h.rest_head >= 0 && h.rest_head < kRestSamples && h.rest_count >= 0 && h.rest_count <= kRestSamples;
    for (int k = 0; rest_ok && k < kRestSamples; ++k) rest_ok = finite(h.rest_x[k]) && finite(h.rest_y[k]);
    if (rest_ok) {
        for (int k = 0; k < kRestSamples; ++k) { rest.sx[k] = h.rest_x[k]; rest.sy[k] = h.rest_y[k]; }
        rest.head = h.rest_head;
        rest.count = h.rest_count;
        rest.pause();
        any = h.rest_count > 0;
    }
    bool edge_ok = h.key == key;
    for (int d = 0; edge_ok && d < kEdgeSectors; ++d) {
        edge_ok = h.short_pushes[d] >= 0 && h.short_pushes[d] < kEdgeLowerPushes && finite(h.short_best[d]) &&
                  h.typ_n[d] >= 0 && h.typ_n[d] <= kEdgeTypicalKeep && h.typ_head[d] >= 0 && h.typ_head[d] < kEdgeTypicalKeep;
        for (int k = 0; edge_ok && k < kEdgeTypicalKeep; ++k) edge_ok = finite(h.typ[d][k]);
    }
    if (edge_ok) {
        for (int d = 0; d < kEdgeSectors; ++d) {
            l.short_pushes[d] = h.short_pushes[d];
            l.short_best[d] = h.short_best[d];
            for (int k = 0; k < kEdgeTypicalKeep; ++k) l.typ[d][k] = h.typ[d][k];
            l.typ_n[d] = h.typ_n[d];
            l.typ_head[d] = h.typ_head[d];
        }
        l.drop_push();
        any = true;
    }
    return any;
}

inline std::string learned_bytes(const LearnedFile& f) { return std::string((const char*)&f, sizeof f); }

// the file's bytes; false for another version, another size or a damaged header
inline bool learned_parse(const std::string& bytes, LearnedFile& out) {
    if (bytes.size() != sizeof(LearnedFile)) return false;
    std::memcpy(&out, bytes.data(), sizeof out);
    if (out.magic != kLearnedMagic || out.version != kLearnedVersion || out.size != sizeof(LearnedFile)) return false;
    for (auto& h : out.hand) h.serial[sizeof h.serial - 1] = 0;
    return true;
}

inline void learned_header(LearnedFile& f) {
    f.magic = kLearnedMagic;
    f.version = kLearnedVersion;
    f.size = sizeof(LearnedFile);
    f.reserved = 0;
}
