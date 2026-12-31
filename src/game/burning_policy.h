#pragma once
#include <cmath>
#include <cstdint>

// A player that burns for good.
//
// All Fire_Volumes of a level share one shared_fire. Its LogicCounter IsInFire goes Up when the player walks into a fire and Down when it leaves; from 1 on the
// Thinker `hurter` takes 15 health every 0.25 s. Up and Down both pass a gate that asks Is_fire_enabled. A fire that is put out sets that to false first (the
// value is written before the link that follows runs, 213020), so for whoever stands in it the Down never comes: not then, not at the exit. The retail
// game has the same hole and nobody sees it: the player is dead within 3 s and loads an older save. Here a player goes down instead, the world runs on, the
// counter (197390 writes it into every save) goes into the next save and into the image a friend joins with, and both burn from then on.
//
// This keeps the same count from the same events (the volume filter's own outputs, this machine's player alone) and takes away what the script has too much.
// The script's own pins do it, so its damage, sounds, hands and HUD end the way they always do. Gas_Volume has the same hole behind GasPresent.
// The decisions, without the engine. All ids are archetype ids, equal in all 13 levels that have fires.
namespace aimp::burning {
constexpr uint32_t kHurter = 0x82D63278u, kCounter = 0xD85CBC76u;                       // shared_fire: hurter, IsInFire
constexpr uint32_t kPlayers = 0x08EF9D92u, kFireOn = 0xE79D15E7u;                       // Fire_Volume: the filter PLAYER, Is_fire_enabled
constexpr uint32_t kGasHurter = 0x99C1DA26u, kGasOn = 0xD74A207Cu, kGasStop = 0x711B439Bu;   // Gas_Volume: Thinker_2, GasPresent, StopDamage
constexpr uint32_t kOnThink = 0x8FECEA29u, kDown = 0xD8088D25u, kReset = 0x06478FC6u, kTrigger = 0xD9D0CA29u;

constexpr uint32_t kThinksMs = 1000;    // the hurter thinks every 250 ms: silent this long, nobody burns
constexpr uint32_t kPutOutMs = 300;     // the fire this player stood in was put out: its Down never comes
constexpr uint32_t kLoadedMs = 700;     // burns since the load and has walked into nothing since: the save brought it
constexpr uint32_t kUnknownMs = 1500;   // any other surplus: an exit may still be on its way
constexpr float kFarM = 12.f;           // nobody lives through that much fire: the exit was lost (a teleport, another body)
constexpr int kMostDowns = 16;

struct Watch {
    struct Fire { uint32_t parent = 0; int inside = 0; float at[3]{}; bool on = true; };
    static constexpr unsigned kMost = 16;
    Fire fires[kMost]{};
    bool seen = false, healed = false; uint32_t surplusAt = 0, deficitAt = 0, lost = 0; const char* why = "none";
    struct Act { int downs = 0; bool reset = false; };

    void NewWorld() { const auto l = lost; *this = {}; lost = l; }
    // The player's body is another one (clothes): it has walked into nothing yet.
    void NewBody() { for (auto& f : fires) { if (f.parent) ++lost; f = {}; } }
    void Event(uint32_t parent, bool enter, const float at[3]) {
        if (!parent) return;
        seen = true; Fire* mine = nullptr; Fire* spare = nullptr;
        for (auto& f : fires) { if (f.parent == parent) mine = &f; else if (!f.parent && !spare) spare = &f; }
        if (enter) { if (!mine) { if (!spare) return; mine = spare; *mine = {}; mine->parent = parent; } ++mine->inside; for (int i = 0; i < 3; ++i) mine->at[i] = at[i]; }
        else if (mine && --mine->inside <= 0) *mine = {};
    }
    // Every look: where the player is, and which of the fires it stands in still burn (on(parent): false when put out or no longer loaded).
    template<class On> void Look(const float at[3], On&& on) {
        for (auto& f : fires) { if (!f.parent) continue;
            const float x = at[0] - f.at[0], y = at[1] - f.at[1], z = at[2] - f.at[2];
            if (!(x * x + y * y + z * z < kFarM * kFarM)) { f = {}; ++lost; continue; }
            f.on = on(f.parent); }
    }
    int Wanted() const { int n = 0; for (const auto& f : fires) if (f.parent && f.on) n += f.inside; return n; }
    bool PutOut() const { for (const auto& f : fires) if (f.parent && !f.on) return true; return false; }
    // count: the script's own counter. burns: its hurter thinks now.
    Act Step(int count, bool burns, uint32_t now) {
        const int surplus = count - Wanted(); const uint32_t t = now ? now : 1;
        if (burns && surplus > 0) {
            if (!surplusAt) surplusAt = t;
            const bool out = PutOut(); const uint32_t wait = out ? kPutOutMs : seen ? kUnknownMs : kLoadedMs;
            if (uint32_t(now - surplusAt) >= wait) { why = out ? "the fire was put out around this player" : seen ? "this player stands in no fire" : "the save had it burning"; return Take(surplus); }
        } else surplusAt = 0;
        // A Down that came late after all: below zero the next fire would not burn. Only what this has caused; retail's own is left.
        if (healed && count < 0 && !Wanted()) { if (!deficitAt) deficitAt = t; if (uint32_t(now - deficitAt) >= kUnknownMs) { deficitAt = 0; return {0, true}; } }
        else deficitAt = 0;
        return {};
    }
    // The player's own key: whatever the reason.
    Act LetGo(int count) { for (auto& f : fires) f = {}; if (count <= 0) return {}; why = "this player's key"; return Take(count); }
private:
    Act Take(int n) { surplusAt = 0; healed = true; return {n > kMostDowns ? kMostDowns : n, false}; }
};

// The gas is gone and still chokes. One per Gas_Volume that hurts.
struct Gas {
    uint32_t parent = 0, thoughtAt = 0, goneAt = 0;
    bool Hurts(uint32_t now) const { return parent && uint32_t(now - thoughtAt) < kThinksMs + 500; }      // it thinks every 500 ms
    bool Step(bool present, uint32_t now) {
        if (!Hurts(now) || present) { goneAt = 0; return false; }
        if (!goneAt) goneAt = now ? now : 1;
        if (uint32_t(now - goneAt) < kThinksMs) return false;
        goneAt = 0; return true;
    }
};
}
