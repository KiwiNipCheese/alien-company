#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include "game/beat_catalog.h"
#include "net/beat_wire.h"

// The decisions of the beat relay (game/beat_relay.h), without the engine: what one catalog output may do on each
// machine, the host's journal and what each peer is still owed of it, the client's in-order receiver, the spent state of
// a device and the host's answers to requests.
//
//   class    host: own firing              client: own firing
//   Host     fires, relayed                dropped (the host's NPC decides)
//   Shared   fires, relayed                dropped, asked of the host (Request)
//   Lift     as Host with [net] lift_relay (the client's lift never runs from a press), else as Shared
//   Taken    fires, relayed                fires, told to the host (a story pickup: the other machine runs row.steps only)
//   Exit     fires, told to nobody         fires, told to the host, which runs row.steps: its own lift or train takes the exit
//
// A device that counts one time (row.once: it shuts itself, or it is a crank, a brace, a control on a wall) is spent once one of its outputs fired, by either player, until its open pin
// runs: the other machine's copy of it is closed by the same pin, and a second use racing the first is dropped on the host
// and refused to the client. Everything behind the output runs in each machine's own script, through its own latches.
namespace aimp::beat_policy {
namespace bc = beat_catalog;
namespace bw = beat_wire;

enum class Side : uint8_t { Off = 0, Host = 1, Client = 2 };
enum class Decision : uint8_t {
    Native = 0,        // no relay on this machine: retail
    Relay,             // host: fires natively and is relayed
    DropHostDecides,   // client: the host's firing is the only one
    DropRequest,       // client: asked of the host
    DropSpent,         // the device was already used (by either player)
    Tell,              // client: fires natively, and the host is told (Taken)
    Replay,            // the mod's own firing of a decided beat
    Keep,              // fires natively, and nobody is told (Exit)
    Count
};
inline const char* DecisionName(Decision d) {
    switch (d) {
    case Decision::Native: return "native";
    case Decision::Relay: return "relay";
    case Decision::DropHostDecides: return "drop_host_decides";
    case Decision::DropRequest: return "drop_request";
    case Decision::DropSpent: return "drop_spent";
    case Decision::Tell: return "tell";
    case Decision::Replay: return "replay";
    case Decision::Keep: return "keep";
    default: return "?";
    }
}
inline const char* ClassName(bc::Class c) { return c == bc::Class::Host ? "Host" : c == bc::Class::Shared ? "Shared" : c == bc::Class::Taken ? "Taken" : c == bc::Class::Exit ? "Exit" : "Lift"; }
inline bool Drops(Decision d) { return d == Decision::DropHostDecides || d == Decision::DropRequest || d == Decision::DropSpent; }

inline bc::Class Effective(bc::Class c, bool liftRelay) {
    return c == bc::Class::Lift ? (liftRelay ? bc::Class::Host : bc::Class::Shared) : c;
}
// held: the friend entered the level by itself, together with the host ([net] level_transition = state), and nothing decides yet:
// a dice roll of its own script would run beside the host's, whose result comes with the journal as soon as both play.
// together: a scene that takes the other player along (bc::Together), or a moment (bc::Moment). It begins at once for whoever set it off, or a fall would wait for the link.
inline Decision Decide(Side side, const bc::Row& row, bool liftRelay, bool spent, bool token, bool held = false, bool together = false) {
    if (token) return Decision::Replay;
    if (together && side != Side::Off) return spent ? Decision::DropSpent : side == Side::Host ? Decision::Relay : Decision::Tell;
    if (row.cls == bc::Class::Exit) return side == Side::Client ? (spent ? Decision::Keep : Decision::Tell) : side == Side::Host && spent ? Decision::DropSpent : Decision::Keep;
    if (side == Side::Off && held && row.dice) return Decision::DropHostDecides;
    if (side == Side::Off) return Decision::Native;
    const bool taken = row.cls == bc::Class::Taken, shared = Effective(row.cls, liftRelay) == bc::Class::Shared;
    if ((shared || taken) && row.once && spent) return Decision::DropSpent;
    if (side == Side::Host) return Decision::Relay;
    if (taken) return Decision::Tell;
    return shared ? Decision::DropRequest : Decision::DropHostDecides;
}
// The press that takes an exit (tools/trigger-manifest/exits.py) counts once for this long; the change of level ends it long before.
// `at`: the tick of the press, 0 never.
constexpr uint32_t kExitMs = 30000;
inline bool ExitPressed(uint32_t at, uint32_t now) { return at && now - at < kExitMs; }
// Host: how long its own lift or train may take before the friend's exit is made without the rest of its script. The friend asks when its
// own script is at its end: this host's, begun with the press, is a moment behind. Begun only by that question (an older friend, a lost
// press) it needs all of it: a lift 6 s, a train 8 s and a save. After a lag the press and the question come together, and this host's lift has only
// just begun (two holds 0.12 s apart): never before the press itself is old enough.
constexpr uint32_t kExitBehindMs = 4000, kExitPressMs = 9000, kExitWholeMs = 15000;
inline bool ExitLate(bool begunNow, uint32_t waitedMs, uint32_t pressAgeMs) {
    return begunNow ? waitedMs >= kExitWholeMs : waitedMs >= kExitBehindMs && pressAgeMs >= kExitPressMs; }
// A panel holds its user's controls from the button on (Lift_logic_Large and Lift_logic: Interaction_1) until the car carries that player off. A host
// whose press the friend's overtook is not carried, and its dropped press ends nothing: its own interaction is ended there and then, and no other one.
constexpr uint32_t kPanelInteraction[2] = {0x4334CC5Fu, 0xA4F8EA9Du};
inline bool EndsOwnUse(Side side, bc::Class c, Decision d) { return side == Side::Host && c == bc::Class::Exit && d == Decision::DropSpent; }
inline bool PanelInteraction(uint32_t leaf) { return leaf == kPanelInteraction[0] || leaf == kPanelInteraction[1]; }
inline const bc::Exit* FindExit(const bc::Table& t, uint32_t exit) {
    for (unsigned i = 0; exit && i < t.exitCount; ++i) if (t.exits[i].exit == exit) return &t.exits[i];
    return nullptr; }
// Whether it takes the other player along now. One whose scene takes the body always does: without the option that player was carried into the scene and
// left on its floor (SCI_HOSPITALLOWER). rule: twin only, false is how it was before.
// option: [net] scene_together. "1" every level, "0" none, else the names of levels.
inline bool TogetherIn(const char* option, const char* level) {
    if (!option || !level) return false;
    for (const char* all : {"1", "true", "yes", "on", "all"}) if (!std::strcmp(option, all)) return true;
    const size_t n = std::strlen(level);
    for (const char* p = option; n && *p;) {
        while (*p == ',' || *p == ' ') ++p;
        size_t k = 0; while (p[k] && p[k] != ',' && p[k] != ' ') ++k;
        if (k == n && !std::strncmp(p, level, n)) return true;
        p += k; }
    return false; }
inline bool BringsAlong(const bc::Together& t, bool option, bool rule = true) { return option || (t.body && rule); }
// The scene a row belongs to that takes the other player along (game/together.h); nullptr: none.
inline const bc::Together* TogetherOf(const bc::Table& t, unsigned row) {
    for (unsigned i = 0; i < t.togetherCount; ++i) if (t.togethers[i].row == row) return &t.togethers[i];
    return nullptr; }
// What a level shows once when a player walks in (beat_catalog.h Moment, tools/trigger-manifest/moments.py; [net] shared_moments): it begins at once for the walker, as
// a scene of Together does, and the other machine plays it when it hears of it, without its own player's body. Without it each game blew the security post up
// by itself, 1.7 s and 11 s apart.
inline const bc::Moment* MomentOf(const bc::Table& t, unsigned row) {
    for (unsigned i = 0; i < t.momentCount; ++i) if (t.moments[i].row == row) return &t.moments[i];
    return nullptr; }
// The moment whose walker's scene says rows[row] later.
inline const bc::Moment* ToldOf(const bc::Table& t, unsigned row) {
    for (unsigned i = 0; i < t.momentCount; ++i) for (const auto told : t.moments[i].told) if (told != 0xFFFF && told == row) return &t.moments[i];
    return nullptr; }
constexpr float kSeenM = 40.f;          // a quake or a blast that is no story: only for a player this near; for one who is far off the box stays that player's own
enum class Play : uint8_t { Run = 0, Had, Far };
// here: this machine's player walked in itself, or it has been played here. old: from before this player came (its image holds what is left of it).
// at: where this machine's player stands, null if that cannot be read.
inline Play PlayMoment(const bc::Moment& m, bool here, bool old, const float* at) {
    if (here) return Play::Had;
    if (m.story) return Play::Run;
    if (old) return Play::Had;
    if (!at) return Play::Far;
    float d = 0; for (unsigned i = 0; i < 3; ++i) d += (at[i] - m.at[i]) * (at[i] - m.at[i]);
    return d <= kSeenM * kSeenM ? Play::Run : Play::Far; }
// Host: the walker's scene has not said rows[told] for so long after the blast was played here: the walker's game is gone, or never will.
inline bool ToldLate(uint32_t playedAt, uint32_t now, uint32_t ms) { return playedAt && now - playedAt >= ms; }
// A room that a moment shuts is left open while one of the two is not in it: nobody is shut out, and nobody shut in alone.
template<class Row> bool InRoom(const Row& s, const float* at) {
    if (!at) return false;
    for (unsigned i = 0; i < 3; ++i) if (!(at[i] >= s.room[i] && at[i] <= s.room[i + 3])) return false;
    return true; }
// The partner's blast whitens the whole picture and deafens, wherever one stands: only for a player in the same room.
inline bool Spared(const bc::Loud& s, bool partners, const float* own) { return partners && !InRoom(s, own); }
inline bool ShutsNow(const bc::Shut& s, const float* own, const float* partner) { return InRoom(s, own) && InRoom(s, partner); }
// An exit's own script is on its way to the level change (SwitchLevel/SetNextLoadingMovie_1.triggered, the first thing it does), whoever began it. A
// press begun on top of it is saved half done with the level's picture, and the lift leaves by itself when the level is entered again
// (TECH_HUB). So nothing is begun then, and no press of the friend's at another exit either.
constexpr uint32_t kSwitchBeginsLeaf = 0x0FA91038u, kSwitchBeginsKey = 0x0FF02876u;
inline bool SwitchBegins(const bc::Table& t, uint32_t leaf, uint32_t key, uint32_t parent) {
    return leaf == kSwitchBeginsLeaf && key == kSwitchBeginsKey && FindExit(t, parent); }
// Whether this machine's player did it (its own camera and device), given the side it plays on.
inline bool OwnDoing(Side side, bw::Actor actor) {
    return side == Side::Client ? actor == bw::Actor::Client : actor != bw::Actor::Client;
}

// First row of (leaf, key) in a level's table sorted by (leaf, key, parent); count receives how many follow.
inline const bc::Row* Find(const bc::Table& t, uint32_t leaf, uint32_t key, uint32_t parent) {
    unsigned lo = 0, hi = t.count;
    auto less = [](const bc::Row& r, uint32_t l, uint32_t k, uint32_t p) {
        return r.leaf != l ? r.leaf < l : r.key != k ? r.key < k : r.parent < p; };
    while (lo < hi) { const unsigned mid = (lo + hi) / 2; if (less(t.rows[mid], leaf, key, parent)) lo = mid + 1; else hi = mid; }
    return lo < t.count && t.rows[lo].leaf == leaf && t.rows[lo].key == key && t.rows[lo].parent == parent ? &t.rows[lo] : nullptr;
}
// Any row, close or open pin of `leaf` with `key` (the cheap test before the entity's path is read).
inline bool Candidate(const bc::Table& t, uint32_t leaf, uint32_t key) {
    unsigned lo = 0, hi = t.count;
    while (lo < hi) { const unsigned mid = (lo + hi) / 2; if (t.rows[mid].leaf < leaf) lo = mid + 1; else hi = mid; }
    for (; lo < t.count && t.rows[lo].leaf == leaf; ++lo) if (t.rows[lo].key == key || (key && t.rows[lo].open == key)) return true;
    for (unsigned i = 0; i < t.openCount; ++i) if (t.opens[i].leaf == leaf && t.opens[i].key == key) return true;   // a dozen at most
    return false;
}
// The row a device's open pin (leaf:parent.key) makes possible again, when the row is an output of a part of the device.
inline const bc::Row* Opened(const bc::Table& t, uint32_t leaf, uint32_t key, uint32_t parent) {
    for (unsigned i = 0; i < t.openCount; ++i) if (t.opens[i].leaf == leaf && t.opens[i].key == key && t.opens[i].parent == parent) return &t.rows[t.opens[i].row];
    return nullptr;
}
// Whether the use of `row` also spends `other` of the same device: a device that shuts itself is shut for each of its outcomes;
// without a close pin each counts by itself (a hack box says HackSucceeded, and HackSucceededExited when the player lets go).
inline bool SpendsWith(const bc::Row& row, const bc::Row& other) {
    return other.leaf == row.leaf && other.parent == row.parent && (row.close || other.key == row.key); }   // by key: the relay works on copies of rows
inline const bc::Probe* FindProbe(const bc::Table& t, uint32_t leaf, uint32_t key) {
    unsigned lo = 0, hi = t.probeCount;
    while (lo < hi) { const unsigned mid = (lo + hi) / 2; if (t.probes[mid].leaf < leaf) lo = mid + 1; else hi = mid; }
    for (; lo < t.probeCount && t.probes[lo].leaf == leaf; ++lo) if (t.probes[lo].key == key) return &t.probes[lo];
    return nullptr;
}

// An NPC command that fails and is started again by its own script answers the same thing several times a second for as long as
// something is in its way (HAB_AIRPORT M04_Pt01/CMD_GoTo_17: 748 times in 3 minutes, and nothing else was left in the journal).
// The first few are beats like any other; from then on the same answer means nothing new until the entity was quiet for a while.
constexpr uint32_t kRepeatGapMs = 1000;
constexpr unsigned kRepeatBurst = 8;
struct Repeats {
    uint32_t at = 0; unsigned run = 0;
    // One more firing: true while it is still news (relayed and kept).
    bool News(uint32_t now) {
        run = run && now - at < kRepeatGapMs ? run + (run <= kRepeatBurst) : 1; at = now;
        return run <= kRepeatBurst; }
};
// A walk the story hangs on (beat_catalog Walk) that fails and starts itself again: after kWalkMs of nothing but failures it counts
// as arrived, once per load. Its own retry is dropped from then on, or it would take the NPC away from what follows.
constexpr uint32_t kWalkMs = 20000, kWalkGapMs = 15000;
constexpr unsigned kWalkTries = 8;
struct Stuck {
    uint32_t first = 0, last = 0; unsigned count = 0; bool arrived = false;
    // One more failure: true when the walk is to be ended now.
    bool Failed(uint32_t now) {
        if (arrived) return false;
        if (!count || now - last > kWalkGapMs) { first = now; count = 0; }
        last = now; ++count;
        return arrived = count >= kWalkTries && now - first >= kWalkMs; }
    void Succeeded() { count = 0; }
};
// The other player's use of a device this machine's player used itself at the same moment: its own ran here already.
inline bool AlreadyHere(const bc::Row& row, bool own, bool usedHere) { return !own && row.once && usedHere && row.cls == bc::Class::Taken; }

// What a beat of the other player may not do to this machine's own (beat_catalog Hold, rules in tools/trigger-manifest/holds.py): a button
// or a device only ever moves the player who uses it. Each held output is dropped once, the next time it fires, and its steps run instead;
// a scene in the list is played by the partner's copy here. What never fires is forgotten: a chain that begins something with the player
// may hang behind a scene that waits (a button to be pressed), one that only ends something follows at once.
constexpr uint32_t kHoldMs = 300000, kHoldEndMs = 15000, kSceneKey = 0, kPropKey = 1;
enum class Doer : uint8_t { Unknown = 0, Own = 1, Partner = 2 };
template<unsigned N> struct Holds {
    struct Item { uint32_t leaf = 0, parent = 0, key = 0, until = 0; const bc::Hold* row = nullptr; Doer doer = Doer::Unknown; };
    Item at[N]{}; unsigned live = 0;
    static bool Alive(const Item& i, uint32_t now) { return i.row && int32_t(i.until - now) > 0; }
    void Count(uint32_t now) { live = 0; for (auto& i : at) if (Alive(i, now)) ++live; else i = {}; }
    // The beat `first`, `count` of a level's holds: the partner's doing arms them, the own player's own takes them back. A scene is
    // remembered either way (a host scene is relayed with who it belongs to).
    void Set(const bc::Hold* holds, unsigned first, unsigned count, Doer doer, uint32_t now) {
        for (unsigned n = 0; n < count; ++n) {
            const auto& h = holds[first + n]; Item* slot = nullptr;
            if (h.key == kPropKey) continue;
            for (auto& i : at) if (Alive(i, now) && i.leaf == h.leaf && i.parent == h.parent && i.key == h.key) slot = &i;
            if (doer != Doer::Partner && h.key != kSceneKey) { if (slot) *slot = {}; continue; }
            if (!slot) for (auto& i : at) if (!Alive(i, now)) { slot = &i; break; }
            if (!slot) { slot = &at[0]; for (auto& i : at) if (int32_t(i.until - slot->until) < 0) slot = &i; }      // full: the one that ends first
            *slot = {h.leaf, h.parent, h.key, now + (h.always ? kHoldMs : kHoldEndMs), &h, doer};
        }
        Count(now);
    }
    bool Candidate(uint32_t leaf, uint32_t key) const {
        if (!live || key <= kPropKey) return false;
        for (const auto& i : at) if (i.row && i.leaf == leaf && i.key == key) return true;
        return false; }
    // The hold of an output that fires now, taken: it counts once. inUse: this machine's player is in such a device itself, and what only
    // ends a use is its own then.
    const bc::Hold* Take(uint32_t leaf, uint32_t parent, uint32_t key, bool inUse, uint32_t now) {
        for (auto& i : at) if (Alive(i, now) && i.leaf == leaf && i.parent == parent && i.key == key) {
            const auto* row = i.row; if (!row->always && inUse) return nullptr;
            i = {}; Count(now); return row; }
        return nullptr; }
    // The scene `leaf:parent` takes this machine's player after all (its partner has no body here to play it): nothing of the beats that would have
    // left this player out of it is left out. True: there was such a beat.
    bool TakesAll(const bc::Table& t, uint32_t leaf, uint32_t parent, uint32_t now) {
        bool any = false;
        const auto drop = [&](unsigned first, unsigned count) {
            bool has = false; for (unsigned k = 0; k < count; ++k) { const auto& h = t.holds[first + k]; has = has || (h.key == kSceneKey && h.leaf == leaf && h.parent == parent); }
            for (unsigned k = 0; has && k < count; ++k) for (auto& i : at) if (Alive(i, now) && i.row == &t.holds[first + k]) { any = true; i = {}; } };
        for (unsigned r = 0; r < t.count; ++r) drop(t.rows[r].holdFirst, t.rows[r].holdCount);
        for (unsigned a = 0; a < t.aloneCount; ++a) drop(t.alones[a].holdFirst, t.alones[a].holdCount);
        Count(now); return any; }
    Doer SceneOf(uint32_t leaf, uint32_t parent, uint32_t now) const {
        for (const auto& i : at) if (Alive(i, now) && i.key == kSceneKey && i.leaf == leaf && i.parent == parent) return i.doer;
        return Doer::Unknown; }
};
// The players that say who holds the props of a scene (key 1 rows behind its key 0 row); how many were written.
inline unsigned PropsOf(const bc::Table& t, uint32_t leaf, uint32_t parent, uint32_t (*out)[2], unsigned capacity) {
    for (unsigned i = 0; i < t.holdCount; ++i) if (t.holds[i].key == kSceneKey && t.holds[i].leaf == leaf && t.holds[i].parent == parent) {
        unsigned n = 0; for (++i; i < t.holdCount && t.holds[i].key == kPropKey && n < capacity; ++i) { out[n][0] = t.holds[i].leaf; out[n++][1] = t.holds[i].parent; }
        return n; }
    return 0; }

// The host's beats of one load, in firing order, kept for peers that join or lag (the oldest fall out).
struct Entry { uint32_t sequence = 0, leaf = 0, parent = 0, key = 0, subjectLeaf = 0, subjectParent = 0, ms = 0; bw::Actor actor = bw::Actor::None; };
template<unsigned N> struct Journal {
    Entry entries[N]{}; uint32_t last = 0, kept = 0;
    uint32_t First() const { return last - kept + 1; }   // oldest kept; last + 1 when empty
    uint32_t Add(Entry e) { e.sequence = ++last; entries[last % N] = e; if (kept < N) ++kept; return last; }
    const Entry* At(uint32_t sequence) const {
        return kept && sequence >= First() && sequence <= last ? &entries[sequence % N] : nullptr; }
    // The same output fired after `sequence`: who asks for it knowing only that much did it at the same moment (both players
    // looking up at the ship), and it counts once.
    bool FiredSince(uint32_t sequence, const bc::Row& row) const {
        for (uint32_t s = last; kept && s > sequence && s >= First(); --s) {
            const auto& e = entries[s % N];
            if (e.leaf == row.leaf && e.parent == row.parent && e.key == row.key) return true; }
        return false; }
    // A new load: nothing older is owed to anyone; the sequence goes on.
    void Forget() { kept = 0; }
};

// What one admitted peer was sent and has acknowledged. Go-back-N over a reliable transport: a resend only follows a lost
// send, or a peer that dropped what it could not queue.
struct Cursor {
    uint64_t peer = 0; uint32_t first = 0, next = 0, acked = 0, admitted = 0; uint32_t sentAt = 0; bool consume = false, heard = false; uint32_t told = 0;
    uint32_t caught = 0;       // the last beat before the friend was heard: it answers from inside the game only, and is sent nothing before
    // from: the first beat the peer's world does not hold yet (the load, or the image it joined from).
    void Admit(uint64_t id, uint32_t from, uint32_t last, bool sameLoad) {
        *this = {}; peer = id; first = next = from; acked = from - 1; admitted = caught = last; consume = sameLoad; }
    // Its place here is made while it still loads, up to a minute earlier (twin shaft_late_stays: a scene of that time was
    // played for it once more). Only what its own script can have fired, up to `admitted`, may count as taken (Consume).
    void Hear(uint32_t last) { if (!heard) { heard = true; if (int32_t(last - caught) > 0) caught = last; } }
    bool Ack(uint32_t sequence) {
        heard = true;
        if (int32_t(sequence - acked) <= 0 || int32_t(sequence - next) >= 0) return false;
        acked = sequence; return true; }
    bool Resend(uint32_t now, uint32_t after) {
        if (next == acked + 1 || now - sentAt < after) return false;
        next = acked + 1; return true; }
    uint8_t Flags(uint32_t sequence) const {
        const bool late = int32_t(sequence - admitted) <= 0;
        const bool before = late || int32_t(sequence - caught) <= 0;
        return uint8_t((before ? bw::CatchUp : 0) | (late && consume ? bw::Consume : 0)); }
};

// The devices that count one time and were used before this peer came (Kind::Spent), a few per tick: the next row to tell it of,
// or `count` when it knows them all. `told` is where to go on. The image holds a device's own prompt and look, but a pickup the
// friend itself took lies there again when it comes back (the host's game only ran its story steps), and that second taking ran
// the friend's story once more.
template<class IsSpent> uint32_t NextSpent(Cursor& c, const bc::Table& t, IsSpent spent) {
    while (c.told < t.count) { const auto i = c.told++; if (t.rows[i].once && spent(i)) return i; }
    return t.count; }

// An entity's state word (+4) as one hex digit, for the comparison of two machines' prompts and barriers (twin-flags):
// 1 enabled, 2 shown, 4 locked. The retail image carries this word for every entity of the level (5360C0 / 53A410). Which bit is which was
// measured with the pins themselves (disable and enable move 80, hide and show 400; 100000 and 200000
// stay clear through both, so every prompt read as off).
constexpr uint32_t kEnabled = 0x80, kShown = 0x400, kLocked = 0x200;
inline char FlagDigit(uint32_t flags) { return char('0' + (flags & kEnabled ? 1 : 0) + (flags & kShown ? 2 : 0) + (flags & kLocked ? 4 : 0)); }

// The client's side of it: strictly the next sequence, so a beat is applied once and in order.
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0, lost = 0; bool started = false;
    enum class Result : uint8_t { Accept, Duplicate, Early };
    Result Admit(uint64_t from, uint32_t sequence, uint32_t first, bool room = true) {
        if (!started || from != stream) { started = true; stream = from; high = first - 1; }
        if (int32_t(sequence - high) <= 0) return Result::Duplicate;
        // The host no longer keeps what lies before `first`.
        const uint32_t base = int32_t(first - 1 - high) > 0 ? first - 1 : high;
        if (sequence != base + 1 || !room) return Result::Early;
        lost += base - high; high = sequence; return Result::Accept; }
};

// The host's answers by the client's request id: a repeated request gets the same one and never fires twice.
struct Answers {
    struct Item { uint32_t id = 0; bw::Verdict verdict = bw::Verdict::None; };
    uint64_t stream = 0; Item items[16]{}; unsigned next = 0;
    // None: new (or still queued: see Known).
    bw::Verdict Find(uint64_t from, uint32_t id, bool& known) {
        if (from != stream) { *this = {}; stream = from; }
        known = false;
        for (const auto& i : items) if (i.id == id) { known = true; return i.verdict; }
        return bw::Verdict::None; }
    void Queue(uint32_t id) { items[next++ % 16] = {id, bw::Verdict::None}; }
    void Set(uint32_t id, bw::Verdict v) { for (auto& i : items) if (i.id == id) i.verdict = v; }
};
}  // namespace aimp::beat_policy