#pragma once
#include <cmath>
#include <cstdint>
#include "game/lift_catalog.h"
#include "net/lift_wire.h"

// Host-owned lift rides: the pure decisions of game/lift_rides.cpp (unit-tested offline).
//
// Retail Lift_logic_Large, and Lift_logic with a small car (same panel, own car box and call icons) (TECH_COMMS export):
//   in-car panel  LiftNumbers/UI_Icon_1.start -> LogicGate_3 (is_top) -> up|down (PressedBottom/TopButton)
//                 and TriggerBindCharacter_1|_2 (VariableThePlayer_1|_2) -> CMD_PlayAnimation -> finished
//                 -> close_door_up|down (Going_up|Going_down, LogicDelay_5 closes every car door)
//   ride          the departing car's front doors finish closing -> GATE_TeleportUp|Down (PressedBottom|
//                 TopButton) -> Start_going_*_effect (camera shake) and LiftNumbers.door_closed_* ->
//                 TriggerBindCharacter_4|_3 (the SAME VariableThePlayer_1|_2 of the departing panel) ->
//                 ApplyRelativeTransform: "the player" moves from its panel's PositionMarker_2 to the
//                 other car's (a translation: lift_catalog delta). NPCs in In_lift ride by their own
//                 ApplyRelativeTransform (TriggerObjectsFilter_1/2, IsACharacter and not IsAPlayer).
//   call button   Large_Lift/front|back_call_button_1.start -> Lift_Buttons_3|_4 (VariableThePlayer_1|_3
//                 -> CMD_PlayAnimation -> up_|down_) -> call_lift_front|back.
// On one machine "the player" is that machine's own; the copy never pressed or rode anything.
//
// With [net] lift_relay the host owns every Lift_logic_Large that is not a level-load lift:
//   * the client's own HUD start of a lift icon is suppressed and sent as a Request (LFT1);
//   * the host applies it on its own icon (the engine's start output, as its HUD would), and while that
//     press binds, the lift's VariableThePlayer entities answer the copy: the copy presses on the host;
//   * at the ride binding they answer the host's player if it is in the departing car (retail), else
//     the copy (the copy rides on the host; full_player_copy reconciles it with its owner);
//   * every ride is sent (LFT1 Ride) with who was in the departing car (the L-class In_lift events);
//     the client moves its own player by the ride's translation (player_teleport) if it is in that car.
// The host's mission script reacts to its own lift only (Going_down -> the M07 backstage Alien), and
// the client's lift never runs from a press, so host-only beats stay host-only.
namespace aimp::lift_policy {
namespace lc = lift_catalog;
using lift_wire::Button;

constexpr uint32_t kPressWindowMs = 1500;    // a press's own VariableThePlayer binding (the press animation) lands within this
constexpr uint32_t kRideLatchMs = 6000;      // one ride per lift per latch (the ride binding reads more than once)
constexpr uint32_t kPressBusyMs = 4000;      // a press in flight (animation, doors closing): another request is refused
constexpr uint32_t kRideBusyMs = 8000;       // a ride in flight (fake ride, doors opening)
constexpr float kCallReachM = 6.0f;          // call button: the copy within this of the car's In_lift centre
constexpr float kCarMarginM = 0.75f;         // client: own root inside the departing car's In_lift (+ margin)
constexpr float kNotRiderMarginM = 0.25f;    // ... when the host does not name it a rider: the call button of a small lift is 0.4 m from the car
constexpr uint32_t kTeleportProofMs = 3000;  // the client's landing proof

enum class Owner : uint8_t { None = 0, Host = 1, Copy = 2 };
enum class PlayerKind : uint8_t { Panel = 0, Call = 1 };   // which VariableThePlayer of the lift
enum class Answer : uint8_t { Retail = 0, Copy = 1 };

// The lift table the decisions read: TECH_COMMS's by default (offline tests); game/lift_rides.cpp selects the active
// level's (Use, from game/level_scripts.h Lifts()). Lift and floor indices are this table's on both machines.
inline const lc::Table*& Current() { static const lc::Table* table = &lc::Tables[0]; return table; }
inline void Use(const lc::Table& table) { Current() = &table; }
inline const lc::Table& T() { return *Current(); }

inline bool Same(const lc::Pair& p, uint32_t leaf, uint32_t parent) { return p.leaf == leaf && p.parent == parent; }

// Catalog lookups (pairs from 530640 events, entity_path + PathPair, or 5236A0).
inline bool FindBox(uint32_t leaf, uint32_t parent, unsigned& lift, unsigned& floor) {
    for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f)
        if (Same(T().lifts[l].floors[f].box, leaf, parent)) { lift = l; floor = f; return true; }
    return false;
}
inline bool FindIcon(uint32_t leaf, uint32_t parent, unsigned& lift, unsigned& floor, Button& button) {
    for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f) {
        const auto& fl = T().lifts[l].floors[f];
        if (Same(fl.panelIcon, leaf, parent)) { lift = l; floor = f; button = Button::Panel; return true; }
        for (unsigned c = 0; c < 2; ++c)
            if (Same(fl.calls[c].icon, leaf, parent)) { lift = l; floor = f; button = c ? Button::CallBack : Button::CallFront; return true; }
    }
    return false;
}
inline bool IsLiftLeaf(uint32_t leaf) {   // cheap pre-filter before a path capture
    if (!T().count) return false;
    const auto& f = T().lifts[0].floors[0];   // the panel in the car and the call buttons are the same composites in both kinds
    if (leaf == f.panelIcon.leaf || leaf == f.panelPlayers[0].leaf || leaf == f.panelPlayers[1].leaf ||
        leaf == f.calls[0].players[0].leaf || leaf == f.calls[0].players[1].leaf) return true;
    for (unsigned l = 0; l < T().count; ++l) for (const auto& call : T().lifts[l].floors[0].calls) if (leaf == call.icon.leaf) return true;
    return false;
}
inline bool FindPlayer(uint32_t leaf, uint32_t parent, unsigned& lift, unsigned& floor, PlayerKind& kind) {
    for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f) {
        const auto& fl = T().lifts[l].floors[f];
        for (unsigned i = 0; i < 2; ++i) if (Same(fl.panelPlayers[i], leaf, parent)) { lift = l; floor = f; kind = PlayerKind::Panel; return true; }
        for (unsigned c = 0; c < 2; ++c) for (unsigned i = 0; i < 2; ++i)
            if (Same(fl.calls[c].players[i], leaf, parent)) { lift = l; floor = f; kind = PlayerKind::Call; return true; }
    }
    return false;
}

// Inside a car's In_lift box (yawed), with a margin on every side.
inline bool InBox(const lc::Floor& f, const float p[3], float margin) {
    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return false;
    const float dx = p[0] - f.boxCenter[0], dy = p[1] - f.boxCenter[1], dz = p[2] - f.boxCenter[2];
    const float c = std::cos(f.boxYaw), s = std::sin(f.boxYaw);
    const float lx = c * dx - s * dz, lz = s * dx + c * dz;   // rotate by -yaw (yaw about +Y, forward +Z)
    return std::fabs(lx) <= f.half[0] + margin && std::fabs(dy) <= f.half[1] + margin && std::fabs(lz) <= f.half[2] + margin;
}
inline float Distance(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
// The ride's translation from car `from` to the other.
inline void Delta(unsigned lift, unsigned from, float out[3]) {
    const float sign = from == 0 ? 1.f : -1.f;
    for (unsigned i = 0; i < 3; ++i) out[i] = sign * T().lifts[lift].delta[i];
}

// Where the ride puts a player who stands at `own` in car `from`: the same place in the other car (ApplyRelativeTransform
// from marker to marker; `turn` is not zero where the cars face different ways).
inline void Carry(unsigned lift, unsigned from, const float own[3], float out[3]) {
    const auto& l = T().lifts[lift];
    const float* a = l.floors[from & 1].marker; const float* b = l.floors[1 - (from & 1)].marker;
    const float turn = from == 0 ? l.turn : -l.turn, c = std::cos(turn), s = std::sin(turn), x = own[0] - a[0], z = own[2] - a[2];
    out[0] = b[0] + c * x + s * z; out[1] = b[1] + own[1] - a[1]; out[2] = b[2] - s * x + c * z;
}

// Per lift: who is in which car (bit 0 the host's own player / the client's own, bit 1 the copy),
// the last press (owner, car, button, time) and the last ride.
struct LiftState {
    uint8_t occupancy[2]{};
    Owner owner = Owner::None; uint8_t pressFloor = 0; Button pressButton = Button::Panel; uint32_t pressAt = 0;
    uint32_t rideAt = 0; bool rode = false;
    uint8_t arriveFloor = 0; bool arrived = false;   // the last ride's destination, and whether its panel went live since
};
inline void Rode(LiftState& s, unsigned from, uint32_t now) { s.rode = true; s.rideAt = now; s.arriveFloor = uint8_t(1 - (from & 1)); s.arrived = false; }
// A player entered a car's in-car panel box (LiftNumbers/PlayerTriggerBox_1). arrived_at_* enables it, and a box that
// goes live reports the riders already inside, so after a ride this is the moment its lift takes the next press.
// So does the end of the lift's own delay that enables it (Floor::live), also when nobody is left in the car: the host had walked out as the
// doors opened, no box reported, and the friend who called the car next had its press held until it was refused (lift_call_security).
inline void PanelEntered(LiftState& s, unsigned floor) { if (s.rode && floor == s.arriveFloor) s.arrived = true; }
inline void Occupy(LiftState& s, unsigned floor, bool copy, bool enter) {
    const uint8_t bit = copy ? 2 : 1;
    if (floor > 1) return;
    s.occupancy[floor] = enter ? uint8_t(s.occupancy[floor] | bit) : uint8_t(s.occupancy[floor] & ~bit);
}

// A car that arrives opens once two things have reported since the ride began (a LogicAll, reset as the ride starts): the ride's own delay,
// and "loaded" from the destination's Zone. Retail unloads the floor the only player left, so its zone always loads again. With the partner
// standing there it stays loaded and never reports: the doors stayed shut and the panel dead for good (lift_call_way_back).
// The host gives that one report itself when the zone is loaded; the delay still decides when the doors open, and a zone that is not loaded
// reports by itself. A second report changes nothing.
constexpr uint32_t kZoneLoaded = 0x4E0B2147u, kZoneUnloaded = 0x640789B7u;   // Zone.on_loaded, .on_unloaded
constexpr uint32_t kDelayDone = 0x1C80983Au;                                 // LogicDelay.on_delay_finished
constexpr uint32_t kWaitZonePin = 0x79062CEBu;                               // LogicAll.Pin2
constexpr uint32_t kZoneReportMs = 250;                                      // after the ride itself, long after the reset (2 s before it)
struct ZoneState { uintptr_t entity = 0; bool loaded = false; };              // the last report of a floor's zone, and which entity gave it
struct Arrive { bool active = false; uint8_t floor = 0; uint32_t at = 0; };   // a ride under way whose zone has not been looked at
inline bool FindZone(uint32_t leaf, uint32_t parent, unsigned& lift, unsigned& floor) {
    if (!leaf) return false;
    for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f)
        if (Same(T().lifts[l].floors[f].zone, leaf, parent)) { lift = l; floor = f; return true; }
    return false;
}
inline bool FindLive(uint32_t leaf, uint32_t parent, unsigned& lift, unsigned& floor) {
    for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f)
        if (Same(T().lifts[l].floors[f].live, leaf, parent)) { lift = l; floor = f; return true; }
    return false;
}
// Every script output of the level asks this first.
inline bool Watched(uint32_t leaf, uint32_t key) {
    const bool zone = key == kZoneLoaded || key == kZoneUnloaded;
    if (!leaf || (!zone && key != kDelayDone)) return false;
    for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f)
        if ((zone ? T().lifts[l].floors[f].zone : T().lifts[l].floors[f].live).leaf == leaf) return true;
    return false;
}
// True once per ride. `entity` is the zone as it exists now: a report of a world that is gone (the host loaded a save) does not count.
inline bool ZoneLook(Arrive& a, uint32_t now) {
    if (!a.active || now - a.at < kZoneReportMs) return false;
    a.active = false; return true;
}
inline bool ZoneOwed(const ZoneState& z, uintptr_t entity) { return z.loaded && entity && z.entity == entity; }

inline bool PressWindow(const LiftState& s, uint32_t now) { return s.owner != Owner::None && now - s.pressAt < kPressWindowMs; }

// Host: the verdict on a friend's request. copyRoot null: no bound copy.
struct RequestIn {
    bool relay = true;
    unsigned lift = 0, floor = 0; Button button = Button::Panel;
    const float* copyRoot = nullptr;
    uint32_t now = 0;
};
inline lift_wire::Verdict Admit(const RequestIn& in, const LiftState& s) {
    using V = lift_wire::Verdict;
    if (!in.relay) return V::Disabled;
    if (in.lift >= T().count || in.floor > 1) return V::Unresolved;
    const auto& lift = T().lifts[in.lift];
    if (lift.levelLoad) return V::LevelLoad;   // the exit lift hands over to the level transition
    if (!in.copyRoot) return V::NoCopy;
    const auto& car = lift.floors[in.floor];
    if (in.button == Button::Panel) {
        if (!(s.occupancy[in.floor] & 2) && !InBox(car, in.copyRoot, kCarMarginM)) return V::NotInCar;
    } else if (Distance(in.copyRoot, car.boxCenter) > kCallReachM) return V::OutOfReach;
    if (s.owner != Owner::None && in.now - s.pressAt < kPressBusyMs) return V::Busy;
    if (s.rode && !s.arrived && in.now - s.rideAt < kRideBusyMs) return V::Busy;
    return V::Applied;
}

// Host: one read of a lift VariableThePlayer (`floor` = the car that holds it). ride: set when this
// read is the ride binding of the departing panel (a panel read outside a press window).
struct PlayerIn {
    bool relay = true, copyBound = false;
    PlayerKind kind = PlayerKind::Panel;
    unsigned floor = 0;
    uint32_t now = 0;
};
struct PlayerOut { Answer answer = Answer::Retail; bool ride = false; uint8_t riders = 0; };
inline PlayerOut Player(const PlayerIn& in, const LiftState& s) {
    PlayerOut out;
    if (!in.relay) return out;
    const bool press = PressWindow(s, in.now);
    if (in.kind == PlayerKind::Call || press) {
        // A press binding: whoever pressed (call buttons bind only there).
        if (press && s.owner == Owner::Copy && in.copyBound) out.answer = Answer::Copy;
        return out;
    }
    // The ride binding of the departing car's panel.
    const unsigned f = in.floor > 1 ? 0 : in.floor;
    const bool host = (s.occupancy[f] & 1) != 0;
    bool copy = (s.occupancy[f] & 2) != 0;
    // The copy pressed this car's panel: it was in the car (its In_lift enter may predate the session).
    if (s.owner == Owner::Copy && s.pressButton == Button::Panel && s.pressFloor == f) copy = true;
    out.riders = uint8_t((host ? lift_wire::RiderHost : 0) | (copy ? lift_wire::RiderClient : 0));
    out.ride = !(s.rode && in.now - s.rideAt < kRideLatchMs);
    if (!host && copy && in.copyBound) out.answer = Answer::Copy;
    return out;
}

// Client: the in-car panel this machine's own player can use. Its own lift never runs from a press, so
// its LiftNumbers/PlayerTriggerBox_1 (which shows the panel's UI_Icon) is enabled only where its own lift
// last arrived: a Start_At_Top lift's bottom panel never shows after the friend calls the HOST's car down
// (13 presses, no prompt). The car's doors follow the host, so standing
// in a car's In_lift means the host's car is there; the client enables that car's panel box (the host still
// decides the press). -1: in no car of this non-level-load lift.
constexpr uint32_t kPanelBoxLeaf = 0x05B02FCAu;      // LiftNumbers/PlayerTriggerBox_1 (parent: the panel icon's)
// A car this machine's player comes back to: its box is live already, and the engine does not always report the player again
// (lift_androidlab: no enter at the bottom, so no prompt). Its enter is then posted too.
constexpr uint32_t kPanelNativeEnterMs = 500;
inline bool PanelEnterDue(bool posted, bool reported, uint32_t insideMs) { return !posted && !reported && insideMs >= kPanelNativeEnterMs; }
constexpr uint32_t kEnableMethod = 0x2B1E8456u;      // ShortGuid "enable" (the trigger kind of a scripted enable)
constexpr uint32_t kPanelEnableRetryMs = 2000;
inline int PanelFloor(unsigned lift, const float own[3]) {
    if (lift >= T().count || T().lifts[lift].levelLoad) return -1;
    for (unsigned f = 0; f < 2; ++f) if (InBox(T().lifts[lift].floors[f], own, 0.f)) return int(f);
    return -1;
}

// Host: the friend can press the in-car panel before the host's own lift has finished arriving (its panel shows
// from the car's doors, and a ride runs in game time: 16 s at 25 fps, past kRideBusyMs). The engine accepts that
// use event and drops it (twins: applied, no ride). Hold it
// until the destination's panel goes live (PanelEntered). The box entity itself does not tell: once enabled it keeps
// its volume while disabled.
constexpr uint32_t kPanelReadyWaitMs = 20000;
enum class Hold : uint8_t { Press = 0, Wait = 1, Expired = 2 };
inline Hold PanelHold(lift_wire::Button button, const LiftState& s, uint32_t waitedMs) {
    if (button != lift_wire::Button::Panel || !s.rode || s.arrived) return Hold::Press;
    return waitedMs < kPanelReadyWaitMs ? Hold::Wait : Hold::Expired;
}

// Host, a level that gives the copy no script identity (13 of 17: its pair is made up, trigger_policy.h SyntheticPair): the press
// animation is bound to a character no script can find, so it never starts, never finishes, and the lift never went on: the friend's
// presses were applied and nothing moved (lift_androidlab). The host then gives the animation's own outputs
// at the times it would: the panel's start_applied and finished (close_door_up|down), a call button's start_applied
// (down_ -> call_lift). Once the ride binds the copy, ApplyRelativeTransform.triggered ends the lift's interaction.
struct Output { lc::Pair entity; uint32_t key; uint32_t afterMs; };
constexpr uint32_t kStartApplied = 0x77F04F36u, kFinished = 0xFE677987u, kTriggered = 0x0FF02876u;
constexpr uint32_t kPanelPress[2] = {0xA7DC79E7u, 0x641B4253u};      // LiftNumbers/3_1 (up, the bottom car's), 0_1 (down)
constexpr uint32_t kPanelMove[2] = {0x877952ABu, 0x1A7B01DFu};        // LiftNumbers/ApplyRelativeTransform_2 (up), _1 (down)
constexpr uint32_t kCallPress = 0xFAA2B20Eu;                         // Lift_Buttons/4_1_2_1: both of its directions call the same car
constexpr uint32_t kPressStartMs = 300, kPressEndMs = 1800;
struct Stand { bool active = false; uint8_t lift = 0, floor = 0; Button button = Button::Panel; uint32_t at = 0; uint8_t given = 0; };
// The next output that is due, or false. `given` counts those already given; active ends with the last.
inline bool StandDue(Stand& s, uint32_t now, Output& out) {
    if (!s.active || s.lift >= T().count || s.floor > 1) { s.active = false; return false; }
    const auto& f = T().lifts[s.lift].floors[s.floor]; const bool panel = s.button == Button::Panel;
    out = panel ? Output{{kPanelPress[s.floor], f.panelIcon.parent}, s.given ? kFinished : kStartApplied, s.given ? kPressEndMs : kPressStartMs}
                : Output{{kCallPress, f.calls[s.button == Button::CallBack ? 1 : 0].players[0].parent}, kStartApplied, kPressStartMs};
    if (now - s.at < out.afterMs) return false;
    s.active = panel && !s.given; ++s.given; return true;
}
inline Output RideDone(unsigned lift, unsigned from) { return {{kPanelMove[from & 1], T().lifts[lift].floors[from & 1].panelIcon.parent}, kTriggered, 0}; }

// Client: what to do with a host Ride for its own player.
enum class RideAction : uint8_t { Teleport = 0, AlreadyThere = 1, NotInCar = 2 };
inline RideAction Ride(unsigned lift, unsigned from, const float own[3], bool named = true) {   // named: the host counts it as a rider
    const auto& l = T().lifts[lift];
    if (InBox(l.floors[1 - from], own, 0.f)) return RideAction::AlreadyThere;
    return InBox(l.floors[from], own, named ? kCarMarginM : kNotRiderMarginM) ? RideAction::Teleport : RideAction::NotInCar;
}
}  // namespace aimp::lift_policy
