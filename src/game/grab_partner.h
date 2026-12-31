#pragma once
#include <cstdint>
#include <string>

// A Joe's grab whose victim is gone (AI.exe+263A3E).
//
// Retail AI.exe dde66521..., RVAs. The grab EAE1B8 (Joe, android, human) keeps its victim's body at +44 and its id at +48. It loses it in two ways:
//     at its begin: the victim's key is looked up by 25FB80 a little after the attack was decided. Nobody answers (25FBB8): +44 = 0, and the action is NOT
//         marked finished, unlike the other refusal (25FC72: may not be attacked: +8 |= 46). So the manager 272940 keeps it.
//     later: 24ED10 (while it closes in) and 252580, parts of its turn, compare +48 with the id in the body and set +44 = 0 when that body is somebody else's.
// Its next turn (263A10) reads through +44 at once (263A3B mov ecx,[esi+44]; 263A3E mov edx,[ecx]), and its destructor (25E180) writes through it (25E30E).
// The Alien's grab EAE5D0 asks first in both places (263E03, 25B1BD). In retail the player never goes while the game runs; the partner's copy does: when
// the friend leaves, at a level change, when the host loads a save.
// Here the Joe's grab asks as the Alien's does: a turn without its victim is its last one (+8 |= 6, as at 263BFA), and its destructor finds the Joe itself as the
// victim: it clears three marks of a grab there, which a Joe that grabs does not have. A begin nobody answers is marked like the other refusal.
namespace aimp {
namespace grab_partner {
constexpr uint32_t kGrabVt = 0xEAE1B8, kHitVt = 0xEAE338, kCounterVt = 0xEADCE8, kCharacterVt = 0xEF5D80;
constexpr uint8_t kRefused = 0x46, kOver = 6;                                      // 25FC72 or byte [esi+8],46; 263BFA or byte [esi+8],6
struct Action { uint32_t vtableRva = 0, victim = 0, victimId = 0; uint8_t flags = 0; };
struct Body { uint32_t vtableRva = 0, id = 0; };
// Does the action still have the victim it was made for? `b` is what stands at its victim's place (nothing if there is no place).
inline bool Has(const Action& a, const Body& b) { return a.victim && b.vtableRva == kCharacterVt && b.id == a.victimId; }
// After a begin that was refused: true if nobody was there; it is finished now. The two other attacks of 25FB80 look their victim up anew on every turn.
inline bool RefuseBegin(bool begun, Action& a) {
    if (begun || a.victim || (a.vtableRva != kGrabVt && a.vtableRva != kHitVt && a.vtableRva != kCounterVt)) return false;
    a.flags |= kRefused; return true;
}
}
void GrabPartnerInstall();
std::string GrabPartnerJson();                                   // status.json "grabPartner"
// twin-grab-nobody:<n>: the next n grabs of a Joe find nobody at their begin. twin-grab-lost:<n>: the next n lose their victim in the middle.
const char* GrabPartnerTwinCommand(const std::string& command);
}