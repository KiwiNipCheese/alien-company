#pragma once
#include <cstdint>

// The decisions behind "the other player is brought along" (game/together.h), without the engine.
//
// A scene that goes one way only (beat_catalog.h Together) was set off by the partner. Bring: this machine's player is set down where the
// scene is, then it runs for it too; who cannot come is left out of it. Late: who was left out is set down behind it as soon as it is free.
namespace aimp::together_policy {
// None: it can be set down. Soft: something that is over in a moment (a use of a device). Hard: dead, down, hiding, grabbed.
enum class Hold : uint8_t { None = 0, Soft, Hard };
enum class Move : uint8_t { Idle = 0, Busy, Placed, Failed };
enum class Do : uint8_t { Nothing = 0, Place, Run, RunWithout };

constexpr uint32_t kSoftMs = 3000;       // a Soft hold may last this long before the scene goes on without this player
constexpr uint32_t kAgainMs = 700;       // the floor of a part of the level that was not loaded: the first try loads it (m02_fall_*)
constexpr unsigned kTries = 6;
constexpr uint32_t kMoveMs = 3000;       // one try
constexpr uint32_t kLimitMs = 12000;     // all of them
constexpr uint32_t kLateMs = 2000, kLateSlowMs = 10000;
constexpr uint32_t kJoinedMs = 2500;     // a scene from before this player came: so long after it heard of it
constexpr unsigned kLateTries = 10;      // then slowly, but for ever: nobody stays shut out

inline bool Inside(const float (&box)[6], const float (&p)[3]) {
    for (unsigned i = 0; i < 3; ++i) if (!(p[i] >= box[i] && p[i] <= box[i + 3])) return false;
    return true;
}

// past: Bring: in the box where the scene runs (`there`), so what holds it is the scene's own ladder. with: beside its partner, who has left the scene.
// mate: the partner is where the scene plays.
struct In { uint32_t now = 0; bool here = false; Hold hold = Hold::None; Move move = Move::Idle; bool past = false, with = false, mate = false; };
// The scene is over for the partner and this player stands beside it: a friend who joined again hears of the scene only now, one who was down is back.
// Not by the box `past`: that of the climb-out holds the tunnels before the lift too, and that of the fall the shaft the player must be fetched from.
constexpr float kWithM = 6.f;
// The word of a scene is here before the partner's new place is: two who walk side by side are then still side by side. In twin shaft_late_after
// that was 33 ms, and the player was left out for good. So a player beside its partner waits so long for the partner to
// appear in the scene. If it does not, the two are beyond it, however far the partner has gone on meanwhile: nobody is fetched back.
constexpr uint32_t kWithMs = 2000;
constexpr uint32_t kBesideMs = 1000;     // one who has just joined and stays beside its partner so long is with it: no old place of the partner lasts that long
template<class Row> bool With(const Row& s, const float (&own)[3], const float (&partner)[3]) {
    float d = 0; for (unsigned i = 0; i < 3; ++i) d += (own[i] - partner[i]) * (own[i] - partner[i]);
    return d <= kWithM * kWithM && !Inside(s.there, partner) && !Inside(s.there, own) && !Inside(s.behind, own);
}

// The scene is from before this player came, and it stands where that scene plays: beside a host that hung in the shaft it had arrived on the ladder
// across it, the script took the ladder, and it was dead 1.5 s later (twin shaft_late_before). Such a player is set down behind
// the scene first, then the script runs. Not where the scene only shuts a way (`safe`): there `there` may be half a level. `past` is safe ground only where it leaves the place of the scene out (not in the shaft of the last mission).
constexpr float kSafeM = 1.5f;
template<class Row> bool InDanger(const Row& s, const float (&own)[3]) {
    if (s.safe || !s.hasLate || !Inside(s.there, own) || (Inside(s.past, own) && !Inside(s.past, s.at))) return false;
    float d = 0; for (unsigned i = 0; i < 3; ++i) d += (own[i] - s.late[i]) * (own[i] - s.late[i]);
    return d > kSafeM * kSafeM;
}

// The partner stands on the spot already: whoever comes later is put beside it, not into it (tow_lift_rejoin: 0.08 m apart).
constexpr float kTakenM = 1.f;
inline bool Taken(const float (&spot)[3], const float (&partner)[3]) {
    const float x = spot[0] - partner[0], y = spot[1] - partner[1], z = spot[2] - partner[2];
    return x * x + z * z < kTakenM * kTakenM && y < 1.5f && y > -1.5f;
}

struct Bring {
    bool live = false, moving = false; uint32_t since = 0, last = 0; unsigned tries = 0;
    bool beside = false;                 // it stood beside its partner, who has not been seen in the scene yet
    void Begin(uint32_t now) { *this = {}; live = true; since = now; }
    Do Step(const In& in) {
        if (!live) return Do::Nothing;
        const auto end = [this](Do d) { live = moving = false; return d; };
        if (in.hold == Hold::Hard) return end(Do::RunWithout);
        if (in.with && !tries) beside = true;
        if (in.mate || in.here) beside = false;
        if (beside) return in.now - since >= kWithMs ? end(Do::RunWithout) : Do::Nothing;     // never carried back into it
        if (moving) {
            if (in.move == Move::Placed) return end(Do::Run);
            if (in.move == Move::Busy && in.now - last < kMoveMs) return Do::Nothing;
            moving = false; last = in.now;
        }
        if (in.here && !tries) return end(Do::Run);                  // after a try only a proven floor counts
        if (in.now - since >= kLimitMs || tries >= kTries) return end(Do::RunWithout);
        if (in.hold == Hold::Soft && in.past && !tries) return end(Do::Run);     // on the shaft's ladder: the fall takes it from there, as in retail
        if (in.hold == Hold::Soft) return in.now - since >= kSoftMs && !tries ? end(Do::RunWithout) : Do::Nothing;
        if (tries && in.now - last < kAgainMs) return Do::Nothing;
        ++tries; moving = true; last = in.now; return Do::Place;
    }
};

struct Late {
    bool live = false, moving = false; uint32_t last = 0; unsigned tries = 0;
    uint32_t begun = 0, wait = 0, with = 0; bool beside = false;        // a friend who has just joined: its partner's copy stands where it was a moment ago, its own arrival may still be going on
    void Begin(uint32_t now = 0, uint32_t waitMs = 0) { *this = {}; live = true; begun = now; wait = waitMs; }
    // in.here: this player is past the place already.
    Do Step(const In& in) {
        if (!live) return Do::Nothing;
        if (moving) {
            if (in.move == Move::Placed) { live = moving = false; return Do::Nothing; }
            if (in.move == Move::Busy && in.now - last < kMoveMs) return Do::Nothing;
            moving = false; last = in.now;
        }
        if (in.hold != Hold::None) return Do::Nothing;                // as long as it takes
        if (in.here) { live = false; return Do::Nothing; }
        if (!in.with) beside = false;
        else if (!beside) { beside = true; with = in.now; }
        if (beside && !tries && (!wait || in.now - begun >= wait || in.now - with >= kBesideMs)) { live = false; return Do::Nothing; }
        if (wait && in.now - begun < wait) return Do::Nothing;
        if (tries && in.now - last < (tries < kLateTries ? kLateMs : kLateSlowMs)) return Do::Nothing;
        ++tries; moving = true; last = in.now; return Do::Place;
    }
};

// The partner's body on a platform that one of these scenes set off (the small lift and the trolley of the last mission). Each game moves its own platform, and they are never at the same
// place at the same moment: 0.1 s apart by the link, 0.6 s when the other player had to be brought first. Set down where its owner is, the body stood in the lift's floor or beside the
// trolley, fell through and was set down again (twin tow_ride_client: 0.9 and 1.1 m too low, then 376 m down). So as long as it moves the body that stands on this
// game's platform is carried by it, as this machine's own player is: no correction, and on one that goes sideways no steering after its owner either; the owner's own steps still come by its
// stick. One that falls behind all the same is the corrections' again.
constexpr float kRideDropM = 5.f, kRideAsideM = 16.f;
struct Ride {
    bool live = false, on = false; uint32_t since = 0;
    void Begin(uint32_t now) { *this = {}; live = true; since = now; }
    template<class Row> bool Step(const Row& s, const float (&copy)[3], const float (&owner)[3], uint32_t now) {
        if (!live) return false;
        if (now - since >= s.rideMs) { live = on = false; return false; }
        if (!on) on = Inside(s.here, copy);                          // the one who is brought along comes a moment later
        const float x = owner[0] - copy[0], y = owner[1] - copy[1], z = owner[2] - copy[2];
        if (on && (y > kRideDropM || y < -kRideDropM || x * x + z * z > kRideAsideM * kRideAsideM)) live = on = false;
        return on; }
};
}  // namespace aimp::together_policy
