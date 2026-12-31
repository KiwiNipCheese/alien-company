#pragma once
#include <cstdint>
#include <cstring>

// Acts of the friend the story lost for a while (`lost_*`), each group with a name of its own in [net] friend_acts, so
// that one that turns out wrong in play can be left out. The generated catalogs hold all of them; what is off here acts as it did before.
namespace aimp::friend_acts {
enum Group : uint32_t { None = 0, Levers = 1, Explosion = 2, Comms30 = 4, Axel = 8, Units = 16, Torch = 32, Shuttle = 64, Small = 128, Moments = 256, Solace = 512, All = 1023 };
struct Name { const char* text; uint32_t group; };
constexpr Name kNames[] = {{"levers", Levers}, {"explosion", Explosion}, {"comms30", Comms30}, {"axel", Axel}, {"units", Units}, {"torch", Torch}, {"shuttle", Shuttle | Solace}, {"small", Small}, {"moments", Moments}, {"all", All}};

// "levers, explosion": any separator; a word nobody knows counts for nothing.
inline uint32_t Parse(const char* text) {
    uint32_t mask = None;
    for (const char* p = text; p && *p;) {
        const size_t n = std::strcspn(p, " ,;|\t");
        for (const auto& k : kNames) if (std::strlen(k.text) == n && !_strnicmp(k.text, p, n)) mask |= k.group;
        p += n; p += std::strspn(p, " ,;|\t"); }
    return mask; }

// The rows of beat_catalog.h that came with a group, by the entity they are an output of.
constexpr uint32_t OfBeat(uint32_t leaf, uint32_t key) {
    switch (leaf) {
    case 0x99919621u: case 0xA621729Du: return Levers;                       // PullLever.level_is_pulled; the Joe's console
    case 0x5E3712E9u: case 0x57362587u: case 0xDF43ACBCu: return Explosion;  // the blast (beat_catalog.h Moment), and what the walker's own scene tells later
    case 0x7FC28476u: case 0xC9AC7251u: return Units;                        // Mini_games_1|2.on_exit_success of APOLLO's housings
    case 0xF8DF6B3Du: return key == 0x973A49DCu ? Torch : None;              // UI_Icon_1.highlight
    case 0x88C5E0D7u: return Shuttle;
    case 0x602DDC59u: return Solace;                                         // the Solace's: its press stops the ship's clock (part of [net] clock_game_over)
    case 0x966D0483u: return key == 0xD369CB98u ? Small : None;                   // the showroom Joe: his keycard, not his death (a beat of its own)
    case 0x7EA60BC0u: case 0x1F311FCFu: case 0xA44D7818u: case 0xC9B6DBFCu: case 0xDE7B33EAu: return Small;      // torch, keycard, facehuggers
    default: return None; } }
constexpr uint32_t OfVolume(uint32_t leaf, uint32_t parent) {
    return leaf && parent == 0x84D870A9u ? Comms30 : None; }
// The host decides which groups count: its Hello carries them (beat_wire.h id, kTold set). A host that says nothing is an older one and knows none.
constexpr uint32_t kTold = 0x80000000u;
constexpr uint32_t Counts(uint32_t own, bool hostDecides, uint32_t told) { return !hostDecides ? own : told & kTold ? told & All : None; }
constexpr bool On(uint32_t mask, uint32_t group) { return !group || (mask & group) != 0; }
}  // namespace aimp::friend_acts
