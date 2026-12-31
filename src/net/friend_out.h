#pragma once
#include <cstdint>

// The friend quits to the main menu by its own hand: it wants out. Co-op is over for its game until that is started anew, and from the menu on it is an ordinary
// game of one player again, with its own campaign. Pure (tools/test_friend_out.cpp). A lost connection or a fault is none of this: those bring it back by itself.
//
// The order is what keeps the campaign's files clean. While both play every save of this game is dropped (game/save_guard.h), because the world is the host's.
// PROGRESSION is one file for all campaigns, read once when the game starts and written out of memory with every save: what the host's world changed there would go
// into the friend's own file with its first own save. So: the partner's copy goes, then the level; in the menu co-op is switched off, the game reads its own
// PROGRESSION again (game/own_profile.h), and only then saves are let through. A save the player loads meanwhile waits for that. If the file cannot be read back,
// saves stay blocked for good and the player is told.
namespace aimp::friend_out {
constexpr uint32_t kCopyMs = 20000;       // the menu waits this long for the partner's copy. With the copy still there it is not entered at all: the next load would stand still
constexpr uint32_t kTitleMs = 90000;      // the main menu itself has to load
constexpr uint32_t kRestMs = 500;         // the save manager is at rest in the menu for so long
constexpr uint32_t kProfileMs = 30000;     // the saves of the account are listed first
constexpr uint32_t kSayMs = 15000;
enum class Phase : uint8_t { In, Leaving, Stuck, Title, Profile, Out, Unsafe };
enum class Do : uint8_t { Nothing, EndCoop, Go, GiveUp, SwitchOff, FreeSaves, KeepBlocked };
inline const char* Name(Phase p) {
    switch (p) { case Phase::Leaving: return "leaving"; case Phase::Stuck: return "stuck"; case Phase::Title: return "on_the_way_to_the_title"; case Phase::Profile: return "reads_its_own_profile";
    case Phase::Out: return "out"; case Phase::Unsafe: return "out_saves_blocked"; default: return "in"; } }
struct View {
    bool quit = false;          // the player has asked for the main menu since the last step
    bool held = false;          // ... and that request waits (game/own_load.h)
    bool copyGone = false;      // nothing of the partner's is left in this world
    bool inTitle = false;       // the game's level is the main menu's
    bool rests = false;         // the save manager does nothing
    bool read = false, failed = false;   // the own profile has been taken over / cannot be
};
struct Out {
    Phase phase = Phase::In; uint64_t since = 0, restSince = 0;       // real time: the mod's own clock stands still in the pause menu this begins in
    void To(Phase p, uint64_t now) { phase = p; since = now; restSince = 0; }
    Do Step(const View& v, uint64_t now) {
        switch (phase) {
        case Phase::In: if (!v.quit) return Do::Nothing; To(Phase::Leaving, now); return Do::EndCoop;
        case Phase::Stuck: if (v.quit) To(Phase::Leaving, now); return Do::Nothing;
        case Phase::Leaving:
            if (!v.held) { To(Phase::Title, now); return Do::Nothing; }      // there was no copy: the request has passed
            if (v.copyGone) { To(Phase::Title, now); return Do::Go; }
            if (now - since >= kCopyMs) { To(Phase::Stuck, now); return Do::GiveUp; }
            return Do::Nothing;
        case Phase::Title:
            if (!v.inTitle || !v.rests) { restSince = 0; if (now - since < kTitleMs) return Do::Nothing; To(Phase::Unsafe, now); return Do::KeepBlocked; }
            if (!restSince) restSince = now ? now : 1;
            if (now - restSince < kRestMs) return Do::Nothing;
            To(Phase::Profile, now); return Do::SwitchOff;
        case Phase::Profile:
            if (v.read) { To(Phase::Out, now); return Do::FreeSaves; }
            if (v.failed || now - since >= kProfileMs) { To(Phase::Unsafe, now); return Do::KeepBlocked; }
            return Do::Nothing;
        default: return Do::Nothing; } }
    bool Left() const { return phase != Phase::In; }
    bool HoldsLoads() const { return phase == Phase::Title || phase == Phase::Profile; }     // no own save before the files are safe
    bool Waits(uint64_t now) const { return phase == Phase::Leaving && now - since >= 2000; }
    bool SaysStuck(uint64_t now) const { return phase == Phase::Stuck && now - since < kSayMs; }
    bool SaysOut(uint64_t now) const { return phase == Phase::Out && now - since < kSayMs; }
    bool SaysUnsafe(uint64_t now) const { return phase == Phase::Unsafe && now - since < 2 * kSayMs; }
};
}  // namespace aimp::friend_out
