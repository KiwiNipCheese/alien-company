#pragma once
// Clocks of a level's script that kill "the player" when they run out. They run in both games, and the friend's own kill has no effect, for its health is the host's.
//   Nobody  the last mission: 90 s from the small lift to the trolley, M33_Pt01/DeathTimer -> KILL RIPLEY -> CMD_Die and a fade to black. The fade stayed on the friend's
//           screen for good, while the host went down and the partner could not reach a save station any more (twin tow_clock). So while two
//           play together it takes nobody; alone it is the game's own.
//   Both    the Solace ([net] clock_game_over): the ship blows up, and nobody can go on in it. Each game killed its own player: the host went down beside a friend who was to go on
//           alone in a ship without a clock. It is the one game over of both now: the host's last save loads and the friend joins it there, as when both are down. The host's
//           clock counts. Its times (15 to 30 s from box to box) are made for one who runs, and the first of the two sets them for both; so one who stands and waits for
//           the other would die of it. While the two are apart when it runs out it begins again, twice at most. Whoever takes the shuttle takes both.
//   Script  the 17 s from the beginning of that escape to the reactor's door. The last save lies there, and the friend's way into the loaded world takes a good part of them
//           (twin solace_clock: over again 13 s after both were back). They run twice; then the script goes on, to the clock before.
// The entities are checked by tools/trigger-manifest/beats.py CLOCKS. Unit test: tools/test_beat_relay.cpp.
#include <cmath>
#include <cstdint>
namespace aimp::death_clock {
enum class Ends : uint8_t { Nobody = 0, Both = 1, Script = 2 };
struct Clock { uint32_t leaf, parent, key; Ends ends; uint32_t again[3]; const char* name; };      // again: the pin that starts it anew with 30 s, 0: none
inline constexpr Clock Clocks[] = {
    // M33_Pt01/KILL RIPLEY.on_allowed
    {0x377DBAF6u, 0x4178A7A1u, 0x2BFF4DE1u, Ends::Nobody, {}, "the last mission's 90 s to the trolley"},
    // M27_Pt03/TriggerDelay_Explosion2.delayed_trigger, SetInteger_5.trigger
    {0x29C6E0E7u, 0x5F0D3B0Au, 0x3BC00EC4u, Ends::Both, {0x0C4A7ACEu, 0x5F0D3B0Au, 0xD9D0CA29u}, "the Solace's seconds to the shuttle"},
    // M27_Pt03/Conduit_Explosion_death.on_success
    {0xC29C22E8u, 0x5F0D3B0Au, 0xDE4F553Fu, Ends::Both, {}, "the Solace's seconds in the reactor"},
    // M27_Pt03/TriggerDelay_1.delayed_trigger, and its own trigger
    {0x019BD4BFu, 0x5F0D3B0Au, 0x3BC00EC4u, Ends::Script, {0x019BD4BFu, 0x5F0D3B0Au, 0xD9D0CA29u}, "the Solace's seconds to the reactor's door"}};
constexpr unsigned kClocks = sizeof(Clocks) / sizeof(Clocks[0]);
inline const Clock* Candidate(uint32_t leaf, uint32_t key) {
    for (const auto& c : Clocks) if (c.leaf == leaf && c.key == key) return &c;
    return nullptr; }
constexpr float kApartM = 8.f; constexpr unsigned kAgain = 2, kScriptAgain = 1;
inline float Apart(const float (&a)[3], const float (&b)[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2], d = std::sqrt(x * x + y * y + z * z); return std::isfinite(d) ? d : 0.f; }
// Kill: the level's own. HostSays: nothing here, the host's clock decides. Over: the game over of both. Again: from the beginning.
enum class Run : uint8_t { Kill, Nobody, HostSays, Again, Over };
// known: both bodies are in this world, `apart` metres from one another. given: how often it has begun again in this load.
inline Run Runs(const Clock& clock, bool together, bool client, bool known, float apart, unsigned given) {
    if (!together) return Run::Kill;
    if (clock.ends == Ends::Nobody) return Run::Nobody;
    if (clock.ends == Ends::Script) return !client && given < kScriptAgain ? Run::Again : Run::Kill;
    if (client) return Run::HostSays;
    return clock.again[0] && known && apart > kApartM && given < kAgain ? Run::Again : Run::Over; }
}  // namespace aimp::death_clock
