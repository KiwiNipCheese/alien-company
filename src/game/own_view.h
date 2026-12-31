#pragma once
#include "game/own_interaction.h"
#include <cstdint>

// This machine's own player keeps the narrow view of an authored animation after that animation is gone. Every device, vent, ladder and mantle
// shows its user the composite 1st_person_animated: a CameraResource and, on it, a ControllableRange that lets the view turn only a few degrees
// (15 to each side unless the device says otherwise). Both go with the composite's Stop_camera, and in most devices one output alone leads there:
// the animation's `finished` (vent_y075, mantles, floor vents, buttons, the mission's own). An animation that is cut short gives `Interrupted` or
// `stop_applied` instead, or nothing, and the limit stays until another device takes and gives back the same camera. Seen in
// TECH_HUB: the friend's climb into a vent ended half a second early. What cut it is not known yet: Cut says it.
//
// The composite itself says when its camera is on: `camera_activated` / `camera_deactivated` of its CameraResource. The decisions, without the engine.
namespace aimp::own_view {
constexpr uint32_t kCamera = 0xB662A205u, kOn = 0xF9FEB3EAu, kOff = 0x3A9E753Eu;        // cutscene_camera; camera_activated, camera_deactivated
constexpr uint32_t kOnce = 0x97BD240Cu, kReset = 0x06478FC6u;                            // enforce_once_activation.reset: what Stop_camera calls first
constexpr uint32_t kDeactivate = 0x8701A315u;                                             // cutscene_camera.deactivate_camera, should that not do
constexpr uint32_t kFinished = 0xFE677987u, kStopped = 0x59719BBDu, kInterrupted = 0x5F8D056Du;
constexpr uint32_t kEnterVent = 0xBB66ADCCu, kVentInteraction = 0x9AA199A9u;
// body+36C of a player nothing animates: walking, and standing still. Until 0.10.21's first test game only the first was known here, and every stop
// began the count anew: 8 s beside a camera left on, never lifted (status action EADC18).
constexpr uint32_t kMovement = 0xEAC9D0u, kStanding = 0xEADC18u;
inline bool Ordinary(uint32_t action) { return action == kMovement || action == kStanding; }

// The instances whose camera is on now, the newest last. More than one while one device's camera gives way to the next one's.
struct Cameras {
    static constexpr unsigned kMost = 8;
    uint32_t parents[kMost]{}, at[kMost]{}; unsigned count = 0;
    void Off(uint32_t parent) {
        unsigned k = 0;
        for (unsigned i = 0; i < count; ++i) if (parents[i] != parent) { parents[k] = parents[i]; at[k++] = at[i]; }
        count = k;
    }
    void On(uint32_t parent, uint32_t now) {
        if (!parent) return;
        Off(parent);
        if (count == kMost) Off(parents[0]);
        parents[count] = parent; at[count++] = now;
    }
};
struct State {
    bool movement = false;              // alive, and its action is the ordinary one: no authored animation, cupboard, grab, death
    bool shown = false;                 // the picture comes from the camera 1st_person_animated (not in a film, not while a downed player watches)
    uint32_t interaction = 0;           // the Interaction that holds the player's controls (body+427C)
    float x = 0, z = 0;
};
// Ordinary movement with the narrow camera still on: kWaitMs, and the player has walked kWalkedM meanwhile (no script lets its user walk about with a
// camera on the head bone) or it is a vent's climb, which nothing follows. A camera that came on before any animation played belongs to a device that
// is still getting ready (weapon away, assets): kReadyMs for it.
constexpr uint32_t kWaitMs = 1000, kReadyMs = 4000, kAgainMs = 1500; constexpr float kWalkedM = .5f; constexpr unsigned kMostTries = 3;
enum class Step : uint8_t { None, Lift, LiftHarder, GiveUp };
struct Watch {
    uint32_t parent = 0, since = 0, authoredAt = 0, triedAt = 0, heldMs = 0; unsigned tries = 0; float x = 0, z = 0, walked = 0; bool authored = false;
    void Authored(uint32_t now) { authored = true; authoredAt = now; }
    void Clear() { parent = since = triedAt = 0; tries = 0; walked = 0; }
    Step See(const Cameras& cameras, const State& s, uint32_t now) {
        if (!cameras.count) { Clear(); authored = false; return Step::None; }
        const uint32_t newest = cameras.parents[cameras.count - 1], on = cameras.at[cameras.count - 1];
        // A device with an interaction of its own is left to it: those that always animate their user are freed there (own_interaction.h).
        if (!s.movement || !s.shown || (s.interaction && s.interaction != kVentInteraction)) { Clear(); return Step::None; }
        if (newest != parent || !since) { Clear(); parent = newest; since = now ? now : 1; x = s.x; z = s.z; }
        const float dx = s.x - x, dz = s.z - z, away = dx * dx + dz * dz; if (away > walked) walked = away;   // not "far": a macro of windows.h
        if (tries) {
            if (now - triedAt < kAgainMs) return Step::None;
            if (tries > kMostTries) return Step::None;                                     // said once, then left alone
            triedAt = now; ++tries; return tries > kMostTries ? Step::GiveUp : Step::LiftHarder;
        }
        const bool played = authored && int32_t(authoredAt - on) >= 0;
        if (now - since < (played ? kWaitMs : kReadyMs)) return Step::None;
        if (s.interaction != kVentInteraction && walked < kWalkedM * kWalkedM) return Step::None;
        heldMs = now - since; triedAt = now; tries = 1; return Step::Lift;
    }
};

// The own player's authored animation that ended without its `finished`: what stood in its place, once per animation. `request` is the command the
// body plays (+3570) with the pair of its command (+3C), `action` the kind of the body's current action.
constexpr uint32_t kCutMs = 300, kMostSaid = 24;
struct Cut {
    uint32_t leaf = 0, parent = 0, startedAt = 0, seenAt = 0, said = 0, cuts = 0, action = 0, actionAt = 0; bool playing = false, finished = false, stopped = false, interrupted = false;
    void Output(uint32_t l, uint32_t p, uint32_t key) {
        if (!playing || l != leaf || p != parent) return;
        finished = finished || key == kFinished; stopped = stopped || key == kStopped; interrupted = interrupted || key == kInterrupted;
    }
    // True: say it now. The caller names what it sees; `action` is the first other action after the animation, `actionAt` when it came.
    bool See(bool authored, uint32_t l, uint32_t p, uint32_t current, uint32_t now) {
        if (authored) {
            if (l && (!playing || l != leaf || p != parent)) { leaf = l; parent = p; startedAt = now; playing = true; finished = stopped = interrupted = false; }
            seenAt = now; action = 0; return false;
        }
        if (!playing) return false;
        if (!action) { action = current; actionAt = now; }
        if (now - seenAt < kCutMs) return false;
        playing = false; if (finished) return false;
        ++cuts; if (leaf != kEnterVent && said >= kMostSaid) return false;               // loops end by a stop all the time
        ++said; return true;
    }
};
}  // namespace aimp::own_view
