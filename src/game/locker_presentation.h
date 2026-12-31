#pragma once
#include <cstdint>
#include "game/entity_path.h"
#include "game/trigger_policy.h"

// What the watching player sees and hears of the partner's cupboard. The decisions, without the engine.
//
// Door: in retail the cupboard's door is not moved by the character. The door's own GlobalEventMonitor hears the "HidingController"
// events of the hiding graph and starts one of its two PlayEnvironmentAnimation nodes, and only a press on that door's prompt makes it
// listen. On the watching machine nobody pressed, so the door stayed shut while the partner walked through it. Here those two nodes are
// started by their own start pin. Their outputs (navmesh barrier, inner light) are not this machine's and are dropped.
//
// Sound: the authored play_hiding_locker_in/_out (caller 384221, an event of the character's animation) are 2D in every bank: heard in the
// head at any distance. Each is one recording of the door and the clothes (4.0 and 3.1 s; the trolley's 4.6 and 3.1) without breath or mix
// state, in the banks of all 17 session levels. Their volume cannot follow the distance: the sound engine's per-object volume (its message 13h,
// object +48; the call for it is not in the game's code, its handler is) counts only for sounds with auxiliary sends (838BB0: 858A30), and
// these have none. So [spawn] locker_sound offers three ways (Voice):
//   authored   the retail recording, but only within [spawn] locker_sound_m of the partner; farther off its clothes alone, positioned;
//   strongbox the only positioned event of a metal locker's door (Play_DOOR_Locker_Trongbox, HAB_AIRPORT's strongbox), ended with the door;
//   latch      the latch of a small ship door, as until 0.10.14: the players heard an airlock.
// The positioned stand-ins are played on the copy's own BODY object. All of them are in the bank set of all 17 session levels. The moments are times of the door's own animation,
// read from pictures of the cupboard's door (38 of them, 4 runs of `hide`: in, 2.3 s long: shut at .54, half open at .73, open to 1.6,
// shut at 1.99; out, 1.5 s long: shut at .33, half open at .57, open to 1.38, shut at 1.69). The trolley's
// after the same pattern, from 7 pictures of one run: in, 1.9 s long: shut at .53, open at 1.27, shut at 2.01; out, 1.4 s: shut at .36, open at
// 1.09, shut at 1.70. Breathing, the locker's mix state and its RTPC stay the hider's own.
namespace aimp::locker_presentation {

constexpr uint32_t kDoorOwner = 0x26CBFDCBu, kTrolleyOwner = 0x39D94935u;      // Hiding_logic_common_1 of Hiding_Door / Hiding_Trolley
constexpr uint32_t kDoorMonitor = 0xFFA58379u, kTrolleyMonitor = 0x63527A4Du;  // GlobalEventMonitor_2, event "HidingController"
inline bool Monitor(uint32_t leaf) { return leaf == kDoorMonitor || leaf == kTrolleyMonitor; }

struct Cue { uint32_t atMs, event; };
constexpr uint32_t kLatchOpen = 0x4AE87E58u, kLatchClose = 0x51340BCCu;        // Play_DOOR_DOOR_SML_C_Latch_Open / _Close
constexpr uint32_t kLowOpen = 0x73875C09u, kLowClose = 0x5882B4CFu;            // Play_DOORS_DOOR_SML_LOW_VENT_Lock_Open / _Close
constexpr uint32_t kClothes = 0xCFE386CEu;                                     // Play_Foley_NPC_Overalls_Medium
constexpr unsigned kCues = 3;
enum class Voice : uint8_t { Authored = 0, Strongbox, Latch };
constexpr uint32_t kIn = 0xDC702778u, kOut = 0x7392909Fu, kLowIn = 0xC1F19F51u, kLowOut = 0x95593E70u;      // play_hiding_locker_[low_]in / _out
constexpr uint32_t kBox = 0xD4E466C7u, kBoxStop = 0xDBADEF59u;                 // Play_ / Stop_DOOR_Locker_Trongbox, 4.2 and 4.6 s long
constexpr uint32_t kFarClothes = 1;                                            // no event: the clothes, when the authored one is too far off
inline bool Authored(uint32_t event) { return event == kIn || event == kOut || event == kLowIn || event == kLowOut; }
// What a cue plays for a partner so far away. 0: nothing.
inline uint32_t Heard(uint32_t event, float metres, float limit) {
    const bool near_ = metres >= 0 && metres <= limit;
    return event == kFarClothes ? (near_ ? 0 : kClothes) : Authored(event) && !near_ ? 0 : event; }
struct Kind {
    const char* name; uint32_t owner;          // the owner id in the spot's path (second last)
    uint32_t enter, exit;                      // the door's two PlayEnvironmentAnimation nodes
    uint32_t leaf;                             // the ModelReference of the door leaf that opens (twin evidence)
    Cue in[kCues], out[kCues];
    // The door torn open by who drags the hider out, by hiding_kill's variant - 1: the Alien's four, then the Android's. The hiding graph starts
    // them with its events 11-14 and 10 together with the attacker's animation.
    uint32_t dragged[5];
    // Its sounds, the Alien's and the Android's. The Android's moments are from pictures (shut at .26, open at .95 and
    // 1.6, shut again at 2.35); the Alien leaves it open. Event 0: nothing.
    Cue torn[2][kCues];
};
constexpr Kind kKinds[] = {
    {"cupboard", kDoorOwner, 0x45A72956u, 0x3911F0F0u, 0xC4CCD493u,
        {{550, kLatchOpen}, {1100, kClothes}, {1850, kLatchClose}}, {{400, kLatchOpen}, {900, kClothes}, {1450, kLatchClose}},
        {0x547ADF04u, 0xA8165FE8u, 0x23153066u, 0x6730EDABu, 0x76DE7AF4u},
        {{{300, kLatchOpen}, {800, kClothes}, {2000, 0}}, {{300, kLatchOpen}, {800, kClothes}, {2000, kLatchClose}}}},
    {"trolley", kTrolleyOwner, 0x68FA9398u, 0x4492B8E9u, 0x6F3BBFC8u,
        {{600, kLowOpen}, {1000, kClothes}, {1800, kLowClose}}, {{450, kLowOpen}, {800, kClothes}, {1300, kLowClose}},
        {0x629A8A21u, 0x44F76F5Eu, 0x648FFA65u, 0xB83BDAE0u, 0xDCA0734Bu},
        {{{300, kLowOpen}, {800, kClothes}, {2000, 0}}, {{300, kLowOpen}, {800, kClothes}, {2000, kLowClose}}}},
};
// One use: into, out of, torn open by the Alien (whose door stays open), by an Android.
enum class Use : uint8_t { In = 0, Out, TornByAlien, TornByAndroid };
constexpr Cue kAuthoredCues[2][4][kCues] = {      // the animation posts it as it begins; the clothes at the moment of the pictures above
    {{{0, kIn}, {1100, kFarClothes}, {1200, 0}}, {{0, kOut}, {900, kFarClothes}, {1000, 0}}, {{200, kOut}, {800, kFarClothes}, {900, 0}}, {{200, kOut}, {800, kFarClothes}, {900, 0}}},
    {{{0, kLowIn}, {1000, kFarClothes}, {1100, 0}}, {{0, kLowOut}, {800, kFarClothes}, {900, 0}}, {{200, kLowOut}, {800, kFarClothes}, {900, 0}}, {{200, kLowOut}, {800, kFarClothes}, {900, 0}}}};
constexpr Cue kBoxCues[4][kCues] = {{{500, kBox}, {1100, kClothes}, {2300, kBoxStop}}, {{350, kBox}, {900, kClothes}, {1900, kBoxStop}},
                                    {{250, kBox}, {800, kClothes}, {1700, kBoxStop}}, {{250, kBox}, {800, kClothes}, {2500, kBoxStop}}};
inline const Cue* Cues(const Kind& kind, Voice voice, Use use) {
    if (voice == Voice::Authored) return kAuthoredCues[kind.owner == kTrolleyOwner][unsigned(use)];
    if (voice == Voice::Strongbox) return kBoxCues[unsigned(use)];
    return use == Use::In ? kind.in : use == Use::Out ? kind.out : kind.torn[use == Use::TornByAndroid]; }
// A spot is [.., door instance, owner, branch].
inline const Kind* KindOf(const entity_path::Path& spot) {
    if (spot.count < 3) return nullptr;
    for (const auto& k : kKinds) if (k.owner == spot.ids[spot.count - 2]) return &k;
    return nullptr;
}
// The script pair of a node that lies beside the owner, in the door itself.
inline bool PairBeside(const entity_path::Path& spot, uint32_t leaf, uint32_t pair[2]) {
    if (spot.count < 3) return false;
    auto p = spot; p.ids[p.count - 2] = leaf;
    return trigger_policy::PathPair(p.ids.data(), p.count - 1, pair);
}
// How far the door's animation has come since it was started (what it showed before that is the last use's rest).
struct Progress {
    uint32_t pair[2]{}; float time = -1, advance = 0; uint32_t movedAt = 0; bool moved = false;
    void Begin(const uint32_t p[2]) { pair[0] = p[0]; pair[1] = p[1]; time = -1; advance = 0; moved = false; }
    void See(float t, uint32_t now) {
        if (t >= 0 && time >= 0 && t > time) { advance += t - time; movedAt = now; moved = true; }
        time = t;
    }
    bool Moving(uint32_t now) const { return moved && now - movedAt < 200; }
};
// The sounds of one use, each once, in order. A step that comes late plays only what is due; a new use forgets the old one's rest.
// They follow the door while it moves (a slow machine starts it late), else the clock (no door here, or its animation is over).
struct Sounds {
    const Cue* cues = nullptr; unsigned next = kCues; uint32_t startedAt = 0;
    void Begin(const Cue* c, uint32_t now) { cues = c; next = 0; startedAt = now; }
    void Stop() { cues = nullptr; next = kCues; }
    uint32_t Due(uint32_t now, const Progress& door) {              // 0: nothing now
        if (!cues || next >= kCues) return 0;
        uint32_t at = now - startedAt;
        if (door.Moving(now) && uint32_t(door.advance * 1000.f) < at) at = uint32_t(door.advance * 1000.f);
        return at < cues[next].atMs ? 0 : cues[next++].event;
    }
};
constexpr uint32_t kDoorOutputMs = 6000;      // longer than the door's animations: their outputs are dropped this long

}
