#pragma once
// The friend is killed by its own game's script: a train in the tunnels of mission 18, or any other box that ends in a CMD_Die for "the player" ([net] own_deaths, default 1).
// Its health is the host's, so that kill changes nothing there; but the friend's own body goes into the reaction to a deadly blow, which nobody ever ends, behind the black screen
// of a death. For the host it stood there, up and well; for itself it lay in the dark for good (twin tow_walk_client).
// So the friend says so, and the host does what it would do for a blow of its own: the friend goes down, sees its partner, and comes back as from every other down.
//   ODT1 friend -> host, reliable: a serial. The same serial twice counts once.
// The policy has no engine in it. Unit test: tools/test_own_death.cpp.
#include <cstdint>
#include <cstring>
#include <string>
namespace aimp::own_death {
constexpr uint32_t Magic = 0x3154444Fu;      // "ODT1"
constexpr unsigned Bytes = 8;
inline unsigned Encode(uint32_t serial, uint8_t* out, unsigned capacity) { if (!out || capacity < Bytes || !serial) return 0; const uint32_t w[2] = {Magic, serial}; std::memcpy(out, w, Bytes); return Bytes; }
inline bool Decode(const uint8_t* in, unsigned size, uint32_t& serial) { uint32_t w[2]; if (!in || size != Bytes) return false; std::memcpy(w, in, Bytes); if (w[0] != Magic || !w[1]) return false; serial = w[1]; return true; }
// The reaction also belongs to every death the host has decided: its word takes a round trip, hence the first wait. It is asked again, should the host have been unable to.
constexpr uint32_t kSureMs = 1500, kAgainMs = 5000;
struct Watch {
    uint32_t since = 0, toldAt = 0, serial = 0;
    // Every frame on the friend. dying: its body is in that reaction. known: it is down, or the game is over, as far as this machine has heard. A new serial to tell, or 0.
    uint32_t Step(bool dying, bool known, uint32_t now) {
        if (!dying || known) { since = toldAt = 0; return 0; }
        if (!since) { since = now ? now : 1; return 0; }
        if (uint32_t(now - since) < kSureMs || (toldAt && uint32_t(now - toldAt) < kAgainMs)) return 0;
        toldAt = now ? now : 1; return ++serial ? serial : ++serial; } };
}  // namespace aimp::own_death
namespace aimp {
void OwnDeathReset();
void OwnDeathTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool OwnDeathReceive(uint64_t sender, const uint8_t* data, unsigned size);
void OwnDeathPhase(uintptr_t base, void* manager, unsigned mode);      // door_trace.cpp ProcessTriggers
std::string OwnDeathJson();
}