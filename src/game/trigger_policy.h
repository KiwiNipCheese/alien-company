#pragma once
#include <cstdint>
#include "game/trigger_catalog.h"

// Host-authoritative volume triggers.
//
// Every CATHODE volume enter/exit reaches the script as 530640(manager, volume pair, subject
// pair, 0x1000000 enter | 0x2000000 exit, 0, 0, 0.0) from the phantom callbacks 3F1E50/3F1F60
// (return addresses 3F1EEF/3F1FFF). Since the remote copy has a resolvable identity
//  its events reach PlayerTriggerBoxes on both machines, so each authored volume
// gets a class (trigger_catalog.h, generated offline) and this decision:
//
//   class   host: own player     host: copy         client: any native subject
//   native  native               native             native            (unreviewed: retail)
//   P       native               drop               own: native; copy: drop
//   H       native (*)           native (*)         drop               (outcome has its channel)
//   S       native + relay (*)   native + relay (*) drop, replay TRG1
//   SP      native + relay       drop (host-led)    drop, replay TRG1 with its own player
//   N       native               native             drop
//   SE      native + relay       native + relay     drop, replay TRG1 with its own player
//           (an SP whose gate reads VariableThePlayer through story_gate_catalog.h, answered on the
//           host by the nearer player: game/story_gates.h; Input::either off = SP)
//   L       native               native (rider)     own: native; copy: drop
//           (a lift car's In_lift, lift_catalog.h: the host's lift counts and carries the copy and
//           game/lift_rides.cpp reads the riders; no first-in/last-out, every player is a rider;
//           Input::lift off = P)
//   SS      the gate of a host scene (scene_catalog.h; M07 Trigger_AandHSpawn): either player leads the
//           scene, so it is S with Input::scenes ([net] scene_relay, game/scene_relay.cpp); off = SP
//   B       S, but it waits: a box that only shuts the way behind a player (the vent iris into the hospital) fires
//           when both players have come through. Without a friend here it is retail. One with an exit output (an
//           airlock) fires when both STAND in it, and its exit when both have left (Both).
//
// (*) paired volumes (an exit output) count players first-in/last-out on the host: an enter
// passes only into an empty volume and an exit only when the last player leaves, so the first
// player to leave never undoes the "entered" action while the other is still inside. The count goes on without a session:
// when a friend's game drops out, its copy is taken away and leaves every volume it stood in. For a while that fired
// their exits under the host who still stood there too (mission 2: the fall's zone was cancelled, the friend came back, both
// walked on, and the scene took the camera with nothing loaded to play).
// NPC and unknown subjects pass on the host (the box's own subject check decides). A replay
// the mod itself makes on the client carries a token and always passes.
namespace aimp::trigger_policy {

enum class Side : uint8_t { Off = 0, Host = 1, Client = 2 };
enum class Role : uint8_t { Local = 0, Copy = 1, Npc = 2, Other = 3, Count = 4 };
enum class Decision : uint8_t {
    Native = 0,              // no policy (off, unknown volume, unreviewed class)
    Pass,                    // policy passed it unchanged
    PassRelay,               // host: passed and relayed to the client (TRG1)
    DropCopyPresentation,    // P: the other player's copy never drives presentation
    DropCopyHostLed,         // SP on the host: the copy does not start player-addressed story
    DropClientNative,        // client: story/world volumes fire only through the host's replay
    DropOccupied,            // host, paired volume: another player is (still) inside
    Replay,                  // client: the mod's own replay of a host decision
    DropWaitsForBoth,        // host, B: the other player has not come through yet
    PassRider,               // host, L: the copy enters/leaves a lift car natively (lift_rides.h)
    Count
};

inline const char* RoleName(Role r) {
    switch (r) { case Role::Local: return "local"; case Role::Copy: return "copy"; case Role::Npc: return "npc"; default: return "other"; }
}
inline const char* DecisionName(Decision d) {
    switch (d) {
    case Decision::Native: return "native";
    case Decision::Pass: return "pass";
    case Decision::PassRelay: return "pass_relay";
    case Decision::DropCopyPresentation: return "drop_copy_presentation";
    case Decision::DropCopyHostLed: return "drop_copy_host_led";
    case Decision::DropClientNative: return "drop_client_native";
    case Decision::DropOccupied: return "drop_occupied";
    case Decision::Replay: return "replay";
    case Decision::PassRider: return "pass_rider";
    case Decision::DropWaitsForBoth: return "drop_waits_for_both";
    default: return "?";
    }
}
inline bool Drops(Decision d) {
    return d == Decision::DropCopyPresentation || d == Decision::DropCopyHostLed || d == Decision::DropClientNative || d == Decision::DropOccupied ||
        d == Decision::DropWaitsForBoth;
}
inline const char* ClassName(trigger_catalog::Class c) {
    using C = trigger_catalog::Class;
    switch (c) { case C::P: return "P"; case C::H: return "H"; case C::S: return "S"; case C::SP: return "SP"; case C::N: return "N"; case C::SE: return "SE"; case C::L: return "L"; case C::SS: return "SS"; case C::B: return "B"; default: return "native"; }
}
inline const char* KindName(trigger_catalog::Kind k) {
    using K = trigger_catalog::Kind;
    switch (k) { case K::PTB: return "PTB"; case K::PUTB: return "PUTB"; case K::Box: return "Box"; default: return "?"; }
}

// Binary search of one level's generated table (sorted by leaf, parent). The runtime passes the active
// level's (game/level_scripts.h Triggers()).
inline const trigger_catalog::Row* Find(const trigger_catalog::Table& table, uint32_t leaf, uint32_t parent) {
    unsigned lo = 0, hi = table.count;
    while (lo < hi) {
        const unsigned mid = (lo + hi) / 2;
        const auto& r = table.rows[mid];
        if (r.leaf < leaf || (r.leaf == leaf && r.parent < parent)) lo = mid + 1; else hi = mid;
    }
    if (lo < table.count && table.rows[lo].leaf == leaf && table.rows[lo].parent == parent)
        return &table.rows[lo];
    return nullptr;
}
// TECH_COMMS's table (offline tests).
inline const trigger_catalog::Row* Find(uint32_t leaf, uint32_t parent) {
    return Find(trigger_catalog::Tables[0], leaf, parent);
}

// A level without a bodyless THE_PLAYER composite (14 of the 17 session levels) gives the remote copy a made-up script pair
// (character_spawn.cpp, A1A0xxxx): no script entity answers to it, so a box it enters hears the event and never fires
// (HAB_AIRPORT). A story box only asks whether a player came in: there this machine's own
// player stands in as the subject of the copy's event, on the host and for the client's replay of the host's own.
constexpr bool SyntheticPair(uint32_t parent) { return (parent & 0xFFFF0000u) == 0xA1A00000u; }
inline bool StandsIn(trigger_catalog::Class cls, Role role, Decision decision, uint32_t subjectParent) {
    using C = trigger_catalog::Class;
    return role == Role::Copy && SyntheticPair(subjectParent) && !Drops(decision) &&
        (cls == C::S || cls == C::H || cls == C::SE || cls == C::SS || cls == C::B);
}

struct Input {
    Side side = Side::Off;
    const trigger_catalog::Row* row = nullptr;   // null: not a catalog volume
    Role role = Role::Other;
    bool enter = true;                           // false: exit
    bool replay = false;                         // the mod's own replay token
    bool either = true;                          // SE: the copy starts it too ([ownership] story_gate_copy)
    bool lift = false;                           // L: host-owned lift rides ([net] lift_relay); off = P
    bool scenes = false;                         // SS: host scenes either player leads ([net] scene_relay); off = SP
    bool talks = true;                           // the four talks of Talk(): either player starts them ([net] talk_either); off = SP
};
// TECH_COMMS M07: the reception Joe's No Entry and RIP_0100 (SE), and the stops of the desk's and the corridor's talk (B).
constexpr bool Talk(uint32_t leaf, uint32_t parent) {
    return parent == 0x7BA207BCu && (leaf == 0xDBA1C8F8u || leaf == 0x0C1B2C2Bu || leaf == 0xD23095AEu || leaf == 0xE41402F7u);
}
// The class a row acts as under these switches (L without lift_relay is P, SS is S with scene_relay, else SP).
inline trigger_catalog::Class Effective(trigger_catalog::Class cls, bool lift, bool scenes) {
    using C = trigger_catalog::Class;
    if (cls == C::L && !lift) return C::P;
    if (cls == C::SS) return scenes ? C::S : C::SP;
    return cls;
}

// occupancy: the host's per-volume player bits (bit 0 the host's own player, bit 1 the copy),
// read and updated for paired H/S volumes only, with a session and without one.
inline Decision Count(const Input& in, uint8_t& occupancy, Decision pass) {
    const uint8_t bit = in.role == Role::Local ? 1 : 2, before = occupancy;
    if (in.enter) { occupancy |= bit; return before ? Decision::DropOccupied : pass; }
    occupancy &= uint8_t(~bit);                   // seen entering or not: the last one out passes
    return occupancy ? Decision::DropOccupied : pass;
}
// A paired B: bits 0 and 1 who stands in it, bit 2 that it fired. An entry before the other is in, and any exit of a player who left it
// again before that, never reach the box: its exit output switches it off.
constexpr uint8_t kBothFired = 4;
// The friend is gone: whether the host's own player stands waiting in such a box, which then fires for him alone.
inline bool BothAlone(bool pairedB, uint8_t& occupancy) {
    if (!pairedB || (occupancy & 7) != 1) return false;
    occupancy |= kBothFired; return true; }
inline Decision Both(const Input& in, uint8_t& occupancy) {
    const uint8_t bit = in.role == Role::Local ? 1 : 2;
    if (in.enter) {
        occupancy |= bit;
        if (in.side == Side::Off) { occupancy |= kBothFired; return Decision::Native; }        // nobody to wait for; counted, should a friend join meanwhile
        if ((occupancy & 3) != 3 || occupancy & kBothFired) return occupancy & kBothFired ? Decision::DropOccupied : Decision::DropWaitsForBoth;
        occupancy |= kBothFired; return Decision::PassRelay; }
    occupancy &= uint8_t(~bit);
    if (!(occupancy & kBothFired)) return Decision::DropWaitsForBoth;
    if (occupancy & 3) return Decision::DropOccupied;
    occupancy = 0; return in.side == Side::Off ? Decision::Native : Decision::PassRelay;
}
inline Decision Decide(const Input& in, uint8_t& occupancy) {
    using C = trigger_catalog::Class;
    if (in.replay) return Decision::Replay;
    if (!in.row || in.row->cls == C::Native) return Decision::Native;
    const C cls = !in.talks && Talk(in.row->leaf, in.row->parent) ? C::SP : Effective(in.row->cls, in.lift, in.scenes);
    const bool player = in.role == Role::Local || in.role == Role::Copy;
    if (in.side == Side::Off && player && in.row->paired && cls == C::B) return Both(in, occupancy);
    if (in.side == Side::Off)
        return player && in.row->paired && (cls == C::H || cls == C::S) ? Count(in, occupancy, Decision::Native) : Decision::Native;
    if (in.side == Side::Client) {
        if (cls == C::P || cls == C::L) return in.role == Role::Copy ? Decision::DropCopyPresentation : Decision::Pass;
        return Decision::DropClientNative;
    }
    // Host.
    if (cls == C::L) return in.role == Role::Copy ? Decision::PassRider : Decision::Pass;
    if (cls == C::P) return in.role == Role::Copy ? Decision::DropCopyPresentation : Decision::Pass;
    if (cls == C::N) return Decision::Pass;
    if (cls == C::SP || cls == C::SE) {
        if (in.role == Role::Copy) return cls == C::SE && in.either ? Decision::PassRelay : Decision::DropCopyHostLed;
        return in.role == Role::Local ? Decision::PassRelay : Decision::Pass;
    }
    if (cls == C::B) {
        if (!player) return Decision::Pass;
        if (in.row->paired) return Both(in, occupancy);
        if (!in.enter) return Decision::PassRelay;                        // these boxes have no exit output
        occupancy |= in.role == Role::Local ? 1 : 2;
        return occupancy == 3 ? Decision::PassRelay : Decision::DropWaitsForBoth; }
    // H and S.
    const Decision pass = cls == C::S && player ? Decision::PassRelay : Decision::Pass;
    return in.row->paired && player ? Count(in, occupancy, pass) : pass;
}

// Host: the story volumes that fired in this world, in order, and what the friend is still owed of them. A volume used to be relayed
// only to a friend who was there: what the host's player walked through while the friend loaded (a rejoin, a death, a suit change:
// about a minute) was lost to it, and the boxes behind stayed off on its PC until the next level. The image a friend joins from holds
// all that fired before it; the rest follows its admission, each once and before anything newer.
template<class Event, unsigned N> struct Fired {
    Event events[N]{}; uint32_t last = 0, mark = 0, next = 0, lost = 0; bool image = false, served = false;
    void Add(const Event& e) { ++last; events[last % N] = e; }
    void Forget() { mark = next = last; image = served = false; }       // another world
    void Image() { mark = last; image = true; }
    // The friend is admitted. Without an image both games loaded the same thing and each ran its own; a friend admitted again in the
    // world it already played gets what it missed meanwhile.
    void Admit() { next = image ? mark : served ? next : last; image = false; served = true; }
    bool Anew() const { return image || !served; }                      // an image was taken, or this is another world, since the last admission
    bool Owed() const { return next != last; }
    const Event& Take() {
        if (last - next > N) { lost += last - next - N; next = last - N; }
        ++next; return events[next % N]; }
};
// No friend is here: whether this firing by the host's own player is one it is owed later. Not SP: that is the player's own body,
// and a friend who arrives beside the host has no part in where the host's stood a minute ago.
inline bool OwedLater(const trigger_catalog::Row* row, Role role, Decision decision, bool scenes) {
    using C = trigger_catalog::Class;
    if (!row || role != Role::Local || decision != Decision::Native) return false;
    const C cls = Effective(row->cls, false, scenes);
    return cls == C::S || cls == C::SE || cls == C::B;
}

// The script pair of an authored entity from its complete native path (entity_path::Capture:
// ids[0] the root 4AF05BFE, ids[count-1] the entity's own node id): (leaf, instance hash of the
// parents), CathodeLib ShortGuid.Combine / retail 4BF3D0 (tools/npc_path_binding.py).
inline uint32_t Combine(uint32_t a, uint32_t b) {
    if (!b) return a;
    if (!a) return b;
    uint64_t v = uint64_t(a) | (uint64_t(b) << 32);
    v = ~v + (v << 18);
    v = (v ^ (v >> 31)) * 21;
    v = (v ^ (v >> 11)) * 65;
    return uint32_t((v >> 22) ^ v);
}
inline bool PathPair(const uint32_t* ids, unsigned count, uint32_t pair[2]) {
    if (!ids || count < 2) return false;
    const uint32_t* parents = ids + 1;
    const unsigned n = count - 2;
    uint32_t v = n ? parents[n - 1] : 0;
    for (unsigned i = n >= 2 ? n - 1 : 0; i-- > 0;) v = Combine(parents[i], v);
    v = Combine(ids[0], v);
    pair[0] = ids[count - 1]; pair[1] = v;
    return true;
}

// Client replay subject: whose pair the replayed event carries.
enum class Subject : uint8_t { Own = 0, HostCopy = 1 };
// role on the wire: 0 the host's own player, 1 the client's player (the host's copy).
inline Subject ReplaySubject(trigger_catalog::Class cls, uint8_t wireRole) {
    return cls == trigger_catalog::Class::S && wireRole == 0 ? Subject::HostCopy : Subject::Own;
}

}  // namespace aimp::trigger_policy
