#pragma once
#include <cstdint>

// [net] grab_counts_when_shown. A grab kills the friend only when the friend's own game shows it.
// The host's Alien grabs the friend's copy and the kill is fixed 0 to 0.3 s later, whether the friend sees any of it or not: it has happened that the friend's
// game could not show the grab, the host's called it a game over in the same instant, and the friend fought on for 17 s.
// Now the deadly outcome of a grab waits on the host for the word "shown" (the Applied of its encounter). It then falls exactly as before, about a round trip later.
// "Cannot", or no word in time (npc_paired_native.cpp UnseenMs): there is no outcome, the friend is let go and that attacker leaves it alone for a moment.
// Pure, tested offline (tools/test_grab_shown.cpp).
namespace aimp::grab_shown {
// One grab: whose, and which of its actions (the action's memory is used again and again, its serial counts).
struct Grab {
    uintptr_t attacker = 0, action = 0; uint8_t serial = 0;
    explicit operator bool() const { return attacker && action; }
    bool operator==(const Grab&) const = default;
};
class Ledger {
public:
    // The grab has just killed the friend's copy. told: the friend is told of this attacker's grabs at all (else nobody could ever say "shown"). True: not yet, or never.
    bool Keeps(const Grab& g, bool told, bool shown, uint32_t now) {
        if (!g) return false;
        if (refused_ == g) return true;                 // let go already; its action ends in a moment
        if (!told || shown) return false;
        if (!(held_ == g)) { held_ = g; since_ = now; }
        return true;
    }
    enum class Do : uint8_t { Nothing, Falls, Void };
    // Every phase of the attacker. there: the grab it is in now. lost: nobody tells the friend of it any more, and its time (limitMs) is over.
    Do Step(uintptr_t attacker, const Grab& there, bool shown, bool lost, uint32_t now, uint32_t limitMs) {
        if (refused_.attacker == attacker && !(refused_ == there)) refused_ = {};
        if (!held_ || held_.attacker != attacker) return Do::Nothing;
        if (!(held_ == there)) { held_ = {}; return Do::Void; }
        if (!shown && !(lost && now - since_ > limitMs)) return Do::Nothing;
        waitedMs = now - since_; held_ = {}; return Do::Falls;
    }
    // The friend does not see it. True: a deadly outcome had been waiting.
    bool Refuse(const Grab& g) { if (!g) return false; refused_ = g; const bool waited = held_ == g; if (waited) held_ = {}; return waited; }
    bool Waits(uintptr_t attacker) const { return held_ && held_.attacker == attacker; }
    void Reset() { held_ = {}; refused_ = {}; }
    uint32_t waitedMs = 0;
private:
    Grab held_, refused_; uint32_t since_ = 0;
};
// Retail (2FBBA6): an Alien outside the vents has nobody in a vent within reach, and its grab of one there ends as it begins (26BEDF). The partner's copy does not
// carry the "in a vent" mark (body+2B4), so the host's Alien took a friend that sat in one, and the friend's game refused by the game's own rule: all three
// refused grabs.
inline bool OutOfReach(bool on, bool victimInVent, bool attackerInVent) { return on && victimInVent && !attackerInVent; }
// The Alien whose grab was let go withdraws as from fire: its own retreat gauge (body+4234) is raised to the level at which it backs off (2, the level a flamethrower
// gives it), and stays there for restMs although it falls by `fall` a second. A gauge that is there already is left alone.
inline float Retreat(float value, float level2, float fall, uint32_t restMs) {
    const float want = level2 + fall * float(restMs) / 1000.f;
    return level2 > 0 && fall >= 0 && value < want ? want - (value > 0 ? value : 0) : 0.f;
}
}
