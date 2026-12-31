#pragma once
#include <cstdint>
#include <string>
// What one player does moves its own view, screen and pad, not the partner's ([ownership] own_effects, default 1).
// Retail AI.exe dde66521..., RVAs.
//
// The game knows one player. Its actions reach for "the camera" and send "the" feedback without asking whose body acts, or they ask spec+1F, and the mod sets
// that for the partner's copy while its actions run (full_player_ownership.h). So the partner's fall turned this player's view by 178.8 degrees
// (twin own_view_drop; it played on the other screen as well). Seen in a game: the fall and being thrown off by a Joe (own_view_struck). The rest is from the code.
//
// 1. 293B0 (thiscall camera, type, name; ret 8) hands out a behaviour of the shown camera. Eight actions ask for it: the fall (ACT_FALL 26A240), being struck
//    or thrown off (ACT_PLAYER_IMPACT_STANDING 2737E0, 25D050, its end 251310), the recoil of a shot (26B4A0, 24DA00) and two that shake the camera from the
//    acting body's place (265260, 265530). Each has its action in ESI (+4 = body). The copy's action gets a FollowBehavior nobody looks through, so it runs on
//    as before; the fall keeps that pointer and writes through it when it lands, untested (250BC9), so "none" would be wrong there. For a shake it is "none".
// 2. 346900 (thiscall hub, signal; ret 4) tells the global effects script (ScreenEffectEventMonitor -> Health_Damage_Death) of a blow, blood, acid, a medkit,
//    strangling, low health, death. Its callers have the acting action, body or health component in ESI, EDI or EBX. copy_shot.cpp owns the hook.
// 3. 390A60 (thiscall health component, +24 = body) only sends signals: the end of the low health and of the death look, for whoever is well.
// 4. A CameraShake of the copy's private item scripts gets no behaviour at the shown camera (copy_camera_gate.cpp, 16FA0), and one that has a behaviour is
//    not set off (1A270 / 1A340): no recoil shake, no rumble.
// 5. A lift shakes the camera from its script, without asking who is in it; the host's own lift runs for the friend's ride. 1A270 / 1A340 (the CameraShake
//    entity's trigger and start; thiscall entity +20, ret 8): dropped while the partner stands in a car and this player in none.
namespace aimp { namespace own_effects {
enum class Ask : uint8_t { Other = 0, View, Shake };
// The return addresses behind the eight calls of 293B0.
struct Site { uint32_t rva; Ask ask; const char* what; };
constexpr Site kSites[] = {
    {0x26A428, Ask::View, "fall"}, {0x2738E9, Ask::View, "struck"}, {0x25D0F3, Ask::View, "struck, on"}, {0x251372, Ask::View, "struck, end"},
    {0x26B6FA, Ask::View, "recoil"}, {0x24DA49, Ask::View, "recoil, end"}, {0x26537B, Ask::Shake, "shake 265260"}, {0x26565C, Ask::Shake, "shake 265530"},
};
constexpr unsigned kSiteCount = sizeof(kSites) / sizeof(kSites[0]);
inline int SiteOf(uint32_t returns) {
    for (unsigned i = 0; i < kSiteCount; ++i) if (kSites[i].rva == returns) return int(i);
    return -1;
}
// A signal's caller: whose is it. `at` holds ESI, EDI, EBX; each may be a body, an action (+4) or a component (+24). Both bodies named: the own one counts, a
// blow of the partner that this player receives stays this player's.
enum class Whose : uint8_t { Nobody = 0, Own, Copy };
template<class Read32> Whose WhoseSignal(uintptr_t own, uintptr_t copy, const uint32_t (&at)[3], Read32 word) {
    bool mine = false, theirs = false;
    for (const uint32_t r : at) {
        if (r < 0x10000) continue;
        for (const uint32_t body : {r, uint32_t(word(r + 4)), uint32_t(word(r + 0x24))}) { mine |= own && body == own; theirs |= copy && body == copy; }
    }
    return mine ? Whose::Own : theirs ? Whose::Copy : Whose::Nobody;
}
// The shakes of Large_Lift, Internal_Lift and LiftNumbers, the same in every level.
constexpr uint32_t kLiftShakes[] = {0xF2EF2318u, 0x3A6FE96Au, 0xDC807FCBu, 0xC390A9B7u, 0xF571F96Eu};
inline bool LiftShake(uint32_t leaf) { for (const uint32_t l : kLiftShakes) if (l == leaf) return true; return false; }
// Only what is surely the partner's ride alone; a lift that is not in the catalog (a level's exit) keeps its shake.
inline bool DropsLiftShake(uint32_t leaf, bool ownInCar, bool partnerInCar) { return LiftShake(leaf) && partnerInCar && !ownInCar; }
inline const char* SignalName(uint32_t s) {
    constexpr const char* names[] = {"0", "low_health_end", "strangle", "strangle_end", "death", "death_end", "blow", "bullet", "medkit", "9", "10", "11", "12"};
    return s < sizeof(names) / sizeof(names[0]) ? names[s] : "?";
}
}
void OwnEffectsInstall(uintptr_t base);
// 346900 (copy_shot.cpp): registers as pushad leaves them, then flags, return address, signal. True: it is the copy's, drop it.
bool OwnEffectsDropSignal(const uint32_t* frame);
// 16FA0: a camera behaviour for an entity of the copy's private scripts. True: none, it is a shake.
bool OwnEffectsDropShake(const char* type);
std::string OwnEffectsJson();
// twin-own-effects:0|1|ini, in a running game: one test game is its own control.
const char* OwnEffectsTwinCommand(const std::string& command);
}
