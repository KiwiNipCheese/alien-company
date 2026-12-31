#pragma once
// When this machine's own player is replaced inside a level: pure decisions (game/player_swap.h). Unit test:
// tools/test_player_swap.cpp.
#include <cstdint>

namespace aimp::player_swap {
enum class State : uint8_t { Idle, Held, Queued, Swapping };
inline const char* Name(State s) {
    switch (s) { case State::Held: return "held"; case State::Queued: return "queued"; case State::Swapping: return "swapping"; default: return "idle"; }
}
constexpr uint32_t BirthMs = 30000;   // a despawn whose script creates no player in this time was no swap
constexpr uint32_t StableMs = 400;    // the new player's whole native identity has held still this long

struct Swap {
    State state = State::Idle;
    uint32_t since = 0, stableAt = 0, body = 0;
    bool born = false, settled = false;   // settled: the last released or passed swap is over
    uint32_t holds = 0, passes = 0, births = 0, discards = 0, lost = 0, repeats = 0, twice = 0;
    bool again = false;                    // this one is Twice below, no change of clothes

    // The level's DespawnPlayer is triggered. True: it waits (the session is not ready for it).
    bool Trigger(bool hold, bool ours, uint32_t now) {
        if (ours || !hold) { Start(now); ++passes; return false; }
        if (state == State::Held || state == State::Queued) { ++repeats; return true; }
        state = State::Held; since = now; settled = false; ++holds; return true;
    }
    void Start(uint32_t now) { state = State::Swapping; since = now; stableAt = body = 0; born = settled = again = false; }
    // The level asked for its player a second time in one load (WorldWatch::Twice): the same world, and the newest body counts.
    bool Twice(uint32_t now) { if (state != State::Idle) return false; Start(now); born = again = true; ++twice; return true; }
    // Nobody's script asked here: the level's despawn is to be run all the same (net/local_swap.h Follow).
    bool Follow(uint32_t now) { if (state != State::Idle) return false; state = State::Queued; since = now; settled = false; return true; }
    bool Release(uint32_t now) { if (state != State::Held) return false; state = State::Queued; since = now; return true; }
    bool Discard() { if (state != State::Held && state != State::Queued) return false; state = State::Idle; ++discards; return true; }
    // A player Character is requested natively. True: the same world goes on with another body; false: a load made it.
    bool Birth(bool loading, uint32_t now) {
        if (state != State::Swapping) return false;
        if (loading || uint32_t(now - since) > BirthMs) { state = State::Idle; return false; }
        born = true; stableAt = body = 0; since = now; ++births; return true;
    }
    void WorldEnds() { if (state == State::Swapping) state = State::Idle; }
    // Every frame: `player` is the own player when all of its native owners name it, else 0.
    void Step(uint32_t player, uint32_t now) {
        if (state != State::Swapping) return;
        if (!born) { if (uint32_t(now - since) > BirthMs) { state = State::Idle; ++lost; } return; }
        if (again && uint32_t(now - since) > BirthMs) { state = State::Idle; ++lost; return; }   // nobody waits for ever for a second body
        if (!player) { stableAt = body = 0; return; }
        if (player != body || !stableAt) { body = player; stableAt = now ? now : 1; return; }
        if (uint32_t(now - stableAt) >= StableMs) { state = State::Idle; settled = true; }
    }
};

// Whether the own player Character was last replaced by a level load. Only then is the world another one.
struct WorldWatch {
    bool loading = true, byLoad = true;   // loading: one was asked for or seen since the last player request
    void Load() { loading = true; }
    void Player() { byLoad = loading; loading = false; }
    // LV-426 asks for its player twice within half a second of one load: EntryPoint.finished_loading and the mission's start both reach
    // SPACESUIT_PLAYER_1.spawn_npc (BSP_LV426_PT01/02, level export). Counted as two worlds, the second one ended the friend's admission. `epoch` counts the loads that were asked for or seen to begin.
    static constexpr uint32_t TwiceMs = 3000;
    uint32_t epoch = 0, playerEpoch = 0, playerAt = 0; bool inFlight = false, player = false;
    void Asked() { ++epoch; Load(); }
    void Poll(bool loadInFlight) { if (loadInFlight && !inFlight) ++epoch; inFlight = loadInFlight; if (loadInFlight) Load(); }
    bool Twice(uint32_t now) const { return player && playerEpoch == epoch && uint32_t(now - playerAt) <= TwiceMs; }
    void Requested(uint32_t now) { player = true; playerEpoch = epoch; playerAt = now; }
};

// The scene fades to black before its despawn, and what fades in again hangs on the new player. A client whose despawn was dropped
// gets that player from the host's image. The fade is the engine's, not the world's: it outlives the load, and an image made while
// the host's own fade-in ran starts one here that nothing drives to its end (state 2 for good: the
// friend walked about in the dark). True once: a fade that has stood for StuckMs in the new world is to be ended.
struct Blackout {
    static constexpr uint32_t StuckMs = 4000, GiveUpMs = 30000;   // the scripts' own fades take 0.5 to 2 s
    uint32_t generation = 0, stood = 0, since = 0; bool armed = false;
    void Dropped(uint32_t g) { generation = g; stood = since = 0; armed = true; }
    bool Step(uint32_t g, bool stands, bool faded, uint32_t now) {
        if (!armed || g == generation) return false;
        if (!stands) { stood = since = 0; return false; }
        if (!stood) stood = now ? now : 1;
        if (!faded) { since = 0; if (uint32_t(now - stood) >= GiveUpMs) armed = false; return false; }
        if (!since) since = now ? now : 1;
        if (uint32_t(now - since) < StuckMs) return false;
        armed = false; return true; }
};

// A fade in motion belongs to one script entity (its ticket): only that entity moves the value from 0 (black) to 1 (clear) and ends it
// (5F2390). An entity that is no longer updated, or that was gone with the world before, leaves the state at 2 or 3 for good with a value
// that stands still: the friend saw nothing but the reticle beside a host who saw everything. The scripts' own delay before the value moves is 1 s.
struct FadeNow { uint32_t state = 0, ticket = 0; float value = 0; };
// Nobody would see this player move: black, or a fade-in that has not begun to show anything.
inline bool Dark(const FadeNow& f) { return f.state == 1 || (f.state == 2 && f.value < 0.03f); }
struct StuckFade {
    static constexpr uint32_t StandsMs = 2500;
    FadeNow last; uint32_t since = 0;
    bool Step(const FadeNow& f, bool running, uint32_t now) {
        const bool moving = f.state == 2 || f.state == 3, same = f.state == last.state && f.ticket == last.ticket && f.value == last.value;
        if (!running || !moving || !same || !since) { last = f; since = running && moving ? now ? now : 1 : 0; return false; }
        if (uint32_t(now - since) < StandsMs) return false;
        since = 0; return true; }
};

// What a session does with a held swap.
enum class Act : uint8_t { Wait, Release, Begin, GiveUp, Discard, Ask };
struct View {
    bool live = false;        // a partner is admitted, joining or being retired
    bool host = false, playing = false, transitioning = false, suspended = false, imageWait = false, asked = false;
    uint32_t heldMs = 0;
};
constexpr uint32_t AskMs = 4000;        // the host runs the same scene: its own swap normally comes by itself
constexpr uint32_t AdmissionMs = 45000; // a swap in the middle of an admission waits for it
constexpr uint32_t AnswerMs = 60000;
inline Act Decide(const View& v) {
    if (!v.live) return Act::Release;
    if (v.host) {
        if (v.transitioning || v.suspended) return Act::Wait;       // the drain releases it; a retired copy makes live false
        if (v.playing) return Act::Begin;
        return v.heldMs > AdmissionMs ? Act::GiveUp : Act::Wait;
    }
    if (v.transitioning || v.imageWait) return Act::Discard;        // the host's image replaces this world and its player
    if (v.heldMs > AnswerMs) return Act::GiveUp;
    return v.heldMs > AskMs && !v.asked ? Act::Ask : Act::Wait;
}
}  // namespace aimp::player_swap