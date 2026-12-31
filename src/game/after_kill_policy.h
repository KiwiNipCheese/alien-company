#pragma once
#include <cstdint>
#include "game/after_kill_catalog.h"

// What retail cleans by loading a save after every death, and nobody cleans when a player is only downed ([net] spectate): the decisions, without native calls
// (game/after_kill.h).
//   Sounds   the kill's sound events set two global states of the sound engine, Special_Mix = Alien_Kill (all but the kill is faded out) and Music_State =
//            MUTE / Death. Only the level's reset takes the mix back. It stayed quiet for the victim and the watcher.
//   Blur     AlienKillDOF (Global/systemic_post_processing) starts the "Death DOF" depth of field and stops the sensor that runs the ordinary ones. It
//            went into the next save, into every load of it and into the friend's game.
//   Station  a save made in the middle of a station's use starts the station's 90 s pause anew with every load of it: red for whoever loads it.
namespace aimp::after_kill {
constexpr uint32_t kMixGroup = 0x0699E7C1u, kMusicGroup = 0xE414D158u;                         // Special_Mix, Music_State
constexpr uint32_t kDefaultMix = 0x2EA8FB98u, kSilence = 0xB54A925Au;                          // Default, Silence
constexpr uint32_t kAlienKill = 0x00838349u, kOtherKill = 0x91B960E3u, kFacehugger = 0x78A9A509u;   // Alien_Kill, (a Joe's, a fall's), Death_Facehugger
constexpr uint32_t kMute = 0xB14538D2u, kDeathMusic = 0x2E72D6B1u;                             // MUTE, Death
inline bool KillMix(uint32_t v) { return v == kAlienKill || v == kOtherKill || v == kFacehugger; }

// The states an event sets, or nullptr (most events). The table is sorted.
inline const after_kill_catalog::Event* Find(uint32_t event) {
    const auto* e = after_kill_catalog::kEvents; unsigned lo = 0, hi = sizeof(after_kill_catalog::kEvents) / sizeof(*e);
    while (lo < hi) { const unsigned m = (lo + hi) / 2; if (e[m].event == event) return e + m; if (e[m].event < event) lo = m + 1; else hi = m; }
    return nullptr;
}

struct Sounds {
    uint32_t mix = kDefaultMix, music = kSilence;       // the last ones no kill has set
    bool mixKill = false, musicKill = false;            // a kill's value stands
    bool Dirty() const { return mixKill || musicKill; }
    void Set(uint32_t group, uint32_t value) {          // one state, by a script or the game's own music
        if (group == kMixGroup) { mixKill = KillMix(value); if (!mixKill) mix = value; }
        else if (group == kMusicGroup) { musicKill = value == kDeathMusic; if (!musicKill) music = value; }
    }
    // True: a kill's event.
    bool Event(const after_kill_catalog::Event& e) {
        const bool kill = KillMix(e.mix) || e.music == kDeathMusic;
        if (e.mix) Set(kMixGroup, e.mix);
        if (kill) musicKill = musicKill || e.music != 0; else if (e.music) Set(kMusicGroup, e.music);
        return kill;
    }
    // What to set back, 0: nothing. `own`: the kill was this player's own; it stands beside its partner afterwards, not where the old mix belonged (a cupboard).
    struct Back { uint32_t mix = 0, music = 0; };
    Back Clean(bool own) {
        Back b; if (mixKill) b.mix = own ? kDefaultMix : mix; if (musicKill) b.music = music;
        if (own && mixKill) mix = kDefaultMix; mixKill = musicKill = false; return b;
    }
    void NewWorld() { mix = kDefaultMix; music = kSilence; }      // what stood before belongs to the old one; a kill's value is still to be taken back
};

// This machine's own player.
struct Own { bool dead = false, held = false, away = false; };    // no health; in a grab's or a scripted kill's hands; its view has moved on to the partner
// Its kill is still to be seen and heard to the end. A natively dead player keeps it: the load that follows is retail's.
inline bool KillShows(const Own& o) { return o.dead || (o.held && !o.away); }

// The clean-up waits until nothing has been shown for a moment: the events of one kill come spread over some frames.
struct Quiet {
    static constexpr uint32_t Ms = 200; uint32_t since = 0;
    bool Step(bool shows, bool dirty, uint32_t now) {
        if (shows || !dirty) { since = 0; return false; }
        if (!since) { since = now ? now : 1; return false; }
        if (uint32_t(now - since) < Ms) return false;
        since = 0; return true;
    }
};

// Bits of the state word (entity +4) and the parts of the blur. Global is one instance per level, a root of its own: the same pairs everywhere.
constexpr uint32_t kRunning = 0x40000u, kBlurParent = 0x731052F5u;
constexpr uint32_t kDepths[] = {0xAF7FD498u, 0x97E51B56u, 0xBCD40132u, 0xBCF22095u};           // Death DOF_1, _2, _3, Death DOF
constexpr uint32_t kSensor = 0xF8616E29u;                                                      // Player_Sensor_1, on from the level's start
struct Pin { uint32_t leaf, pin; };
constexpr uint32_t kPinStart = 0x830C2104u, kPinStop = 0xCA6F2439u, kPinDetach = 0xE68672EBu, kPinAbort = 0x2DF94F4Cu;
constexpr Pin kUnblur[] = {     // the curves that feed them, what follows the Alien, then the depths themselves
    {0xD8F20C58u, kPinStop}, {0x7B1A8A1Fu, kPinStop}, {0x2FDA9365u, kPinStop}, {0xB30EC397u, kPinStop},
    {0xE2ADDE33u, kPinDetach}, {kDepths[0], kPinStop}, {kDepths[1], kPinStop}, {kDepths[2], kPinStop}, {kDepths[3], kPinStop}};

// Save_Terminal: RestoreTimer, whose `abort` is the script's own way out (Use_1 unlocked and enabled, the red light off). Asked for only while the timer
// runs: it answers `aborted` in any case, and that would switch on a station its level keeps off.
constexpr uint32_t kRestoreTimer = 0x0BDB3D90u, kStationUse = 0x6F060BF7u, kUsed = 0x06D322FBu;
struct StationUses {            // the stations this player has used in this world: their pause is an honest one
    static constexpr unsigned Most = 16; uint32_t at[Most]{}; unsigned count = 0, next = 0;
    bool Has(uint32_t station) const { for (unsigned i = 0; i < count; ++i) if (at[i] == station) return true; return false; }
    void Add(uint32_t station) { if (!station || Has(station)) return; if (count < Most) at[count++] = station; else { at[next] = station; next = (next + 1) % Most; } }
    void Clear() { count = next = 0; }
};
// The game keeps a station red for 90 s after a use, for its user alone. Alone that is no matter; with two it looks broken, and a downed partner waits for it. [net] station_pause_s; 90 = as the game does it.
constexpr unsigned kRetailPauseS = 90;
struct StationPause {           // how long each station's timer has run, by its place in the level's list
    uint32_t since[16]{}; bool runs[16]{};
    uint32_t Ran(unsigned i, bool running, uint32_t now) { if (i >= 16) return 0; if (running && !runs[i]) since[i] = now; runs[i] = running; return running ? now - since[i] : 0; }
    void Clear() { *this = {}; }
};
inline bool FreeStation(bool timerRuns, bool usedHere, uint32_t ranMs = 0, unsigned pauseS = kRetailPauseS) {
    return timerRuns && (!usedHere || (pauseS < kRetailPauseS && ranMs >= pauseS * 1000u));
}
}