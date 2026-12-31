#pragma once
#include <cstdint>
#include <cstring>

// A running host can always be joined again: what the last friend left behind in this process never keeps
// the next one out until the game is started again. Pure policy; the runtime is game/partner_leftovers.cpp, FullPlayerCopyStartOver
// (game/full_player_copy.h) and Session::TickPartnerRest. Tested in tools/test_joinable.cpp.
//
// In this order: the ordinary retirement; what a feature still holds is forgotten (its records only: a reference that cannot be given
// back leaks); the copy itself is abandoned and the next one built from storage of its own; and only for a body the engine will not let
// go, the host's own next level or save load clears it, and both players are told so.
namespace aimp {
enum class FullPlayerCopyRest : uint8_t { None, Retiring, Abandon, NewWorld };
namespace joinable {
constexpr uint32_t kSettleMs = 1000;        // a new world is touched this long after it is ready
constexpr uint32_t kForgetMs = 20000;       // the ordinary clean-up has this long; the features' own bounds are 5 to 10 s
constexpr uint32_t kLetGoMs = 30000;        // then the copy's body goes although a feature says it is not done
constexpr uint32_t kDeadLetGoMs = 65000;    // a dead body whose native death has not ended (FullPlayerCopyDeathSettling waits 60 s)
constexpr uint32_t kWaiveMs = 40000;        // then a friend is taken in although a feature is not done: that feature is left out
constexpr uint32_t kGoneMs = 3000;          // a failed copy's body is out of the registry this long before anything is abandoned
constexpr uint32_t kPendingMs = 30000;      // ... and one whose graphs somebody else still holds
constexpr uint32_t kNeedsLoadMs = 45000;    // a body that is still there: say what helps
inline const char* Name(FullPlayerCopyRest r) {
    return r == FullPlayerCopyRest::Retiring ? "retiring" : r == FullPlayerCopyRest::Abandon ? "abandon" : r == FullPlayerCopyRest::NewWorld ? "new_world" : "none";
}
struct Copy {
    bool active = false;                    // a partner has it: not ours to judge
    bool used = false;                      // built (or being built) and not retired
    bool retired = false;                   // ... retired with a receipt: its catalogs are kept for the next one
    uint32_t of = 0, generation = 0;        // the world it belonged to; this one
    bool carried = false;                   // its catalogs were reserved for this world before the load
    bool without = false;                   // it went without equipment: so would every next one in this world
    bool deathLatched = false;              // its death was never accounted for
    uint32_t goneMs = 0;                    // its body is out of the engine's registry for so long; 0: it is there, or was never seen
    bool failed = false, ready = false;     // its receipt failed or never was / is complete
    uint32_t waitedMs = 0;                  // since its partner left
};
inline FullPlayerCopyRest Rest(const Copy& c) {
    using R = FullPlayerCopyRest;
    if (c.active) return R::None;
    if (!c.of) return c.deathLatched ? R::Abandon : R::None;
    if (c.of != c.generation) return c.generation && (c.used || !c.carried) ? R::NewWorld : c.generation ? R::None : R::Retiring;
    if (!c.used) return c.without || c.deathLatched ? R::Abandon : R::None;
    if (!c.goneMs) return R::Retiring;
    if (c.failed && c.goneMs >= kGoneMs) return R::Abandon;
    return c.goneMs >= (c.ready ? 2 * kPendingMs : kPendingMs) ? R::Abandon : R::Retiring;
}
// What the rest of the last friend's session still holds (Session NativeOwnersBusy), seen every tick while no friend is in.
struct Owners {
    enum class Act : uint8_t { Wait, Forget, Waive };
    uint32_t since = 0, generation = 0; bool forgotten = false, waived = false;
    // blocker: "" when everything is done. copy: it is the copy's body, which is never waived.
    Act Step(const char* blocker, bool copy, uint32_t world, bool worldReady, uint32_t now) {
        if (!blocker || !*blocker) { *this = {}; return Act::Wait; }
        if (!now) now = 1;      // 0 means "not yet" below: taken as it came, the wait counted as 2^32 ms and everything was forgotten at once
        if (!since) { since = now; generation = world; }
        const uint32_t waited = now - since;
        // Its world is gone: nothing of it can end any more.
        if (world != generation && worldReady) { generation = world; forgotten = true; return Act::Forget; }
        if (!forgotten && waited >= kForgetMs) { forgotten = true; return Act::Forget; }
        waived = !copy && forgotten && waited >= kWaiveMs;
        return waived ? Act::Waive : Act::Wait;
    }
};
// The admission's gate. The world (loaded, the same on both), the two bodies and their life are what a session is made of; everything
// else is left out after its patience, comes up again by itself later (net/feature_recovery.h), and the log names it.
constexpr uint32_t kFeaturePatienceMs = 12000;      // from the moment the bodies stand; the slowest good admission took 9 s (5 fps)
constexpr uint32_t kEquipmentPatienceMs = 25000;    // the other machine acknowledges every look within 12 s by itself (kEquipmentStuckMs)
constexpr uint32_t kMandatoryMs = 60000;            // a body or its life that does not come: this attempt is over, the next one follows
constexpr unsigned kAttempts = 6;                   // attempts of one game process, then the old way (its game starts again)
inline uint32_t AttemptPauseMs(unsigned attempt) { constexpr uint32_t ms[] = {0, 2000, 8000, 20000}; return ms[attempt < 4 ? attempt : 3]; }
// A friend that has played and is thrown out comes back in the same process (LoadChannelComeBack): kMost times in kWindowMs. A cause that
// strikes again at once would otherwise throw it out for ever; after that its game starts again, as it always did.
struct ComeBacks {
    static constexpr unsigned kMost = 4;
    static constexpr uint32_t kWindowMs = 600000;
    uint32_t at[kMost]{}; unsigned count = 0;
    bool May(uint32_t now) const { return count < kMost || uint32_t(now - at[count % kMost]) >= kWindowMs; }
    void Take(uint32_t now) { at[count % kMost] = now; ++count; }
};
// Says a cause once, after kSayMs of it, and again only when it is another one.
struct Said {
    static constexpr uint32_t kSayMs = 5000;
    const char* cause = ""; uint32_t since = 0; bool told = false;
    bool Due(const char* now_, uint32_t now) {
        const char* c = now_ ? now_ : "";
        if (std::strcmp(c, cause)) { cause = c; since = now; told = false; }
        if (!*c || told || now - since < kSayMs) return false;
        told = true; return true;
    }
};
// The friend's process speaks from a thread of its own (net/alive_beat.h): silent for this long means the process is gone or stands
// still as a whole, not that it loads.
constexpr uint32_t kBeatMs = 500, kBeatSilentMs = 6000;
inline bool FriendThere(uint32_t lastBeat, bool everBeat, uint32_t now) { return !everBeat || int32_t(now - lastBeat) <= int32_t(kBeatSilentMs); }
}  // namespace joinable
}  // namespace aimp
