#pragma once
#include <cstdint>
#include <cstring>

// The Alien's own trap in a ceiling vent (retail: entity PathfindingAlienBackstageNode in Archetypes\Jobs\VentTraversalMarker*; game/vent_ambush.h).
// Its brain chooses a vent on the way of the player it hunts, waits above it and lets drool fall; that player is taken when it walks under it.
// Two things were missing for two players: the brain runs on the host alone, so the friend's game showed no drool, and it only ever looks
// at the player it hunts, so the other one walked under it unharmed.
//   VAM1 Tell    host -> friend: the vents that are armed now, and the last kill. The whole state, on every change and again every half second.
//   VAM1 Answer friend -> host: which of them drool on its screen and for how long. Without it the friend is never taken: a partner without VAM1
//                drops the message (session.cpp: no magic of its own) and walks under them unharmed.
namespace aimp::vent_ambush {
constexpr uint32_t Magic = 0x314D4156u;      // "VAM1"
constexpr uint8_t Version = 1;
constexpr unsigned kVents = 2;               // one per Alien
constexpr unsigned kTellBytes = 72, kAnswerBytes = 44;
// Retail lets the drool fall 1.8 s after the vent is armed (VentTraversalVFX LogicDelay_2); 0.7 s more to see it.
constexpr uint32_t kWarnMs = 2500;
constexpr uint32_t kAnswerFreshMs = 3000;    // an answer older than this proves nothing any more
constexpr uint32_t kTellMs = 500, kTellSlowMs = 5000, kAnswerMs = 250, kAnswerSlowMs = 1000;
constexpr unsigned kTriesFast = 10;
constexpr uint32_t kKillFreshMs = 1500;      // a kill that arrives later than this is over: it is not begun any more

struct Key {
    uint32_t leaf = 0, parent = 0;
    bool operator==(const Key& o) const { return leaf == o.leaf && parent == o.parent; }
    explicit operator bool() const { return leaf && parent; }
};
// Every composite with such a node, all 17 levels (359 vents). Ids are per composite definition. Its own animations and the
// Interaction that holds the victim's controls lie beside the node: the same parent.
struct Variant { const char* name; uint32_t node, alien, victim, interaction; };
constexpr Variant kVariants[] = {
    {"VentTraversalMarker", 0x4753283Eu, 0x1E890FBBu, 0x463BBFB7u, 0xF5279235u},
    {"VentTraversalMarker6M", 0xCBB5BCB8u, 0x65BFCC17u, 0xDC01DAF5u, 0x46C27486u},
    {"VentTraversalMarker9m", 0xD27F06DEu, 0x938F3D12u, 0x1B3765A3u, 0xC0666B0Fu},
    {"VentTraversalMarker_Backstage", 0x3CEDE032u, 0x664B2A51u, 0x20320A6Bu, 0},
};
inline const Variant* VariantOf(uint32_t node) { for (const auto& v : kVariants) if (node && v.node == node) return &v; return nullptr; }

// The node's own events (22BB70).
constexpr uint32_t kAnimStarted = 0x72, kDroolStart = 0x74, kDroolStop = 0x75;
// The killtrap manager's state (+28): 4 and 5 armed, 6 armed with its prey within 3 m. The drool is on in all three (+50).
inline bool Armed(uint32_t state, bool drool) { return drool && state >= 4 && state <= 6; }

enum class Victim : uint8_t { None, Host, Client };
struct Vent { Key node, alien; bool operator==(const Vent& o) const { return node == o.node && alien == o.alien; } };
struct Kill { uint32_t serial = 0; Key node; Victim victim = Victim::None; uint32_t ageMs = 0; };
struct Tell { uint32_t stream = 0, sequence = 0; unsigned count = 0; Vent vents[kVents]; Kill kill; };
struct Answer { uint32_t stream = 0, sequence = 0; unsigned count = 0; struct { Key node; uint32_t shownMs = 0; } shown[kVents]; uint32_t killSerial = 0; };

inline bool Valid(const Tell& m) {
    if (!m.stream || !m.sequence || m.count > kVents) return false;
    for (unsigned i = 0; i < m.count; ++i) if (!VariantOf(m.vents[i].node.leaf) || !m.vents[i].node || !m.vents[i].alien) return false;
    if (m.count == 2 && m.vents[0].node == m.vents[1].node) return false;
    if (m.kill.victim == Victim::None) return !m.kill.serial && !m.kill.node;
    return m.kill.victim <= Victim::Client && m.kill.serial && m.kill.node && VariantOf(m.kill.node.leaf);
}
inline bool Valid(const Answer& m) {
    if (!m.stream || !m.sequence || m.count > kVents) return false;
    for (unsigned i = 0; i < m.count; ++i) if (!VariantOf(m.shown[i].node.leaf) || !m.shown[i].node) return false;
    return true;
}
inline unsigned Encode(const Tell& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < kTellBytes || !Valid(m)) return 0;
    uint32_t w[kTellBytes / 4]{}; w[0] = Magic; w[1] = uint32_t(Version) | 1u << 8 | m.count << 16 | uint32_t(m.kill.victim) << 24; w[2] = m.stream; w[3] = m.sequence;
    for (unsigned i = 0; i < m.count; ++i) { const auto& v = m.vents[i]; const uint32_t row[4] = {v.node.leaf, v.node.parent, v.alien.leaf, v.alien.parent}; std::memcpy(w + 4 + 4 * i, row, 16); }
    w[12] = m.kill.serial; w[13] = m.kill.node.leaf; w[14] = m.kill.node.parent; w[15] = m.kill.ageMs;
    std::memcpy(out, w, kTellBytes); return kTellBytes;
}
inline unsigned Encode(const Answer& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < kAnswerBytes || !Valid(m)) return 0;
    uint32_t w[kAnswerBytes / 4]{}; w[0] = Magic; w[1] = uint32_t(Version) | 2u << 8 | m.count << 16; w[2] = m.stream; w[3] = m.sequence;
    for (unsigned i = 0; i < m.count; ++i) { w[4 + 3 * i] = m.shown[i].node.leaf; w[5 + 3 * i] = m.shown[i].node.parent; w[6 + 3 * i] = m.shown[i].shownMs; }
    w[10] = m.killSerial; std::memcpy(out, w, kAnswerBytes); return kAnswerBytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Tell& out) {
    uint32_t w[kTellBytes / 4]; out = {};
    if (!in || size != kTellBytes) return false;
    std::memcpy(w, in, kTellBytes); if (w[0] != Magic || (w[1] & 0xFFFF) != (uint32_t(Version) | 1u << 8)) return false;
    Tell m; m.count = (w[1] >> 16) & 0xFF; m.kill.victim = Victim(uint8_t(w[1] >> 24)); m.stream = w[2]; m.sequence = w[3]; if (m.count > kVents) return false;
    for (unsigned i = 0; i < m.count; ++i) m.vents[i] = {{w[4 + 4 * i], w[5 + 4 * i]}, {w[6 + 4 * i], w[7 + 4 * i]}};
    m.kill.serial = w[12]; m.kill.node = {w[13], w[14]}; m.kill.ageMs = w[15];
    if (!Valid(m)) return false; out = m; return true;
}
inline bool Decode(const uint8_t* in, unsigned size, Answer& out) {
    uint32_t w[kAnswerBytes / 4]; out = {};
    if (!in || size != kAnswerBytes) return false;
    std::memcpy(w, in, kAnswerBytes); if (w[0] != Magic || (w[1] & 0xFFFF) != (uint32_t(Version) | 2u << 8) || (w[1] >> 24)) return false;
    Answer m; m.count = (w[1] >> 16) & 0xFF; m.stream = w[2]; m.sequence = w[3]; if (m.count > kVents) return false;
    for (unsigned i = 0; i < m.count; ++i) { m.shown[i].node = {w[4 + 3 * i], w[5 + 3 * i]}; m.shown[i].shownMs = w[6 + 3 * i]; }
    m.killSerial = w[10]; if (!Valid(m)) return false; out = m; return true;
}
inline bool Newer(uint32_t sequence, uint32_t than) { return !than || int32_t(sequence - than) > 0; }

// --- host -------------------------------------------------------------------
struct Host {
    struct Row { uintptr_t alien = 0; Vent vent; uint32_t armedAt = 0, told = 0; } rows[kVents];      // told: the number of the message that says it first
    struct Seen { Key node; uint32_t shownMs = 0, at = 0, sequence = 0; } seen[kVents];
    Kill kill; uint32_t killAt = 0, stream = 0, sequence = 0, told = 0, tries = 0; bool changed = false, acked = true, killFresh = false;
    // What the brain of `alien` has armed now ({}: nothing). True: another vent than before.
    bool See(uintptr_t alien, const Vent& vent, uint32_t now) {
        Row* row = nullptr; for (auto& r : rows) if (r.alien == alien) row = &r;
        if (!row) { if (!vent.node) return false; for (auto& r : rows) if (!r.alien && !row) row = &r; if (!row) return false; }
        if (row->alien == alien && row->vent == vent) return false;
        *row = vent.node ? Row{alien, vent, now, Following(sequence)} : Row{}; changed = true; return true;
    }
    const Row* Of(const Key& node) const { for (const auto& r : rows) if (r.alien && r.vent.node == node) return &r; return nullptr; }
    static uint32_t Following(uint32_t n) { return ++n ? n : 1; }
    // The partner has seen the drool of this vent long enough, and said so a moment ago. An answer that was on its way before the vent was armed (again,
    // or in a new world) speaks of the time before: it proves nothing.
    bool Warned(const Key& node, uint32_t now) const {
        const auto* r = Of(node); if (!r) return false;
        for (const auto& s : seen) if (s.node == node && s.shownMs >= kWarnMs && now - s.at <= kAnswerFreshMs && int32_t(s.at - r->armedAt) > 0 && int32_t(s.sequence - r->told) >= 0) return true;
        return false;
    }
    // This machine's own player when the Alien hunts the partner: the drool has fallen here as long.
    bool Visible(const Key& node, uint32_t now) const { const auto* r = Of(node); return r && now - r->armedAt >= kWarnMs; }
    void Killed(const Key& node, Victim victim, uint32_t now) { uint32_t s = kill.serial + 1; if (!s) s = 1; kill = {s, node, victim, 0}; killAt = now; killFresh = changed = true; }
    bool Next(uint32_t now, Tell& out) {
        const bool any = rows[0].alien || rows[1].alien;
        if (!changed && acked && !any) return false;
        if (!changed && now - told < (acked || tries < kTriesFast ? kTellMs : kTellSlowMs)) return false;
        if (changed) { if (!++sequence) ++sequence; acked = false; tries = 0; changed = false; }
        ++tries; told = now; out = {}; out.stream = stream; out.sequence = sequence;
        for (const auto& r : rows) if (r.alien) out.vents[out.count++] = r.vent;
        if (out.count == 2 && out.vents[0].node == out.vents[1].node) out.count = 1;       // two Aliens above one vent drool once
        if (killFresh && now - killAt < 10000) { out.kill = kill; out.kill.ageMs = now - killAt; }
        return true;
    }
    bool Hear(const Answer& a, uint32_t now) {
        if (a.stream != stream || int32_t(a.sequence - sequence) > 0) return false;
        if (a.sequence == sequence) acked = true;
        for (unsigned i = 0; i < kVents; ++i) seen[i] = i < a.count ? Seen{a.shown[i].node, a.shown[i].shownMs, now, a.sequence} : Seen{};
        return true;
    }
    void Partner() { for (auto& s : seen) s = {}; changed = true; killFresh = false; }      // another one, or the same again
    void NewWorld() { for (auto& r : rows) r = {}; for (auto& s : seen) s = {}; changed = true; }
};

// --- friend -----------------------------------------------------------------
struct Friend {
    struct Row { Vent vent; uint32_t since = 0; bool on = false; uint32_t said = 0; } rows[kVents];
    Tell last; bool heard = false; uint32_t answered = 0, playedKill = 0, killStream = 0; bool answerNow = false;
    bool Hear(const Tell& t) {
        if (heard && t.stream == last.stream && !Newer(t.sequence, last.sequence) && t.sequence != last.sequence) return false;
        if (t.stream != killStream) { killStream = t.stream; playedKill = 0; }      // a silence between does not make an old kill new
        last = t; heard = answerNow = true; return true;
    }
    bool Wants(const Vent& v) const { if (heard) for (unsigned i = 0; i < last.count; ++i) if (last.vents[i] == v) return true; return false; }
    // The next drool to end here, then the next to begin. The caller posts the event; `done(false)`: it could not (asked again next time).
    bool Stop(Vent& out) { for (auto& r : rows) if (r.on && !Wants(r.vent)) { out = r.vent; r = {}; answerNow = true; return true; } return false; }
    bool Start(Vent& out, unsigned& row) {
        if (heard) for (unsigned i = 0; i < last.count; ++i) {
            bool have = false; for (const auto& r : rows) have = have || (r.on && r.vent == last.vents[i]);
            if (!have) for (unsigned k = 0; k < kVents; ++k) if (!rows[k].on) { out = last.vents[i]; row = k; return true; } }
        return false;
    }
    void Started(unsigned row, const Vent& v, uint32_t now) { rows[row] = {v, now, true, 0}; answerNow = true; }
    bool KillDue(uint32_t heardAt, uint32_t now, Kill& out) {
        if (!heard || last.kill.victim == Victim::None || last.kill.serial == playedKill) return false;
        playedKill = last.kill.serial; answerNow = true; out = last.kill; return last.kill.ageMs + (now - heardAt) < kKillFreshMs;
    }
    bool Next(uint32_t now, Answer& out) {
        if (!heard) return false;
        bool any = false, fresh = false; for (const auto& r : rows) if (r.on) { any = true; fresh = fresh || r.said < kWarnMs; }      // until the host has heard "long enough"
        if (!answerNow && (!any || now - answered < (fresh ? kAnswerMs : kAnswerSlowMs))) return false;
        answerNow = false; answered = now; out = {}; out.stream = last.stream; out.sequence = last.sequence; out.killSerial = playedKill;
        for (auto& r : rows) if (r.on) { out.shown[out.count].node = r.vent.node; out.shown[out.count++].shownMs = r.said = now - r.since; }
        return true;
    }
    void Silent() { heard = false; last = {}; }          // the host is gone: nothing is armed any more
    // Its entities died with the old one, and what was said of that one arms nothing here: the host says it again within half a second if it still holds.
    void NewWorld() { for (auto& r : rows) r = {}; Silent(); answerNow = false; }
};
}  // namespace aimp::vent_ambush
