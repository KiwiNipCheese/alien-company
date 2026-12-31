// A lethal blow to a player at a device downs it, and the device is let go (src/game/world_animation.h PlaysHidingOrKill, own_interaction.h Down).
#include "game/own_interaction.h"
#include "game/world_animation.h"
#include "game/spectate_policy.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <map>
namespace wa = aimp::world_animation;
namespace oi = aimp::own_interaction;
namespace sp = aimp::spectate;
int main() {
    std::map<uintptr_t, uint32_t> at; const auto word = [&](uintptr_t a) { const auto i = at.find(a); return i == at.end() ? 0u : i->second; };
    constexpr uintptr_t body = 0x100000; constexpr uint32_t request = 0x200000;
    const auto plays = [&](unsigned slot, uint32_t command) { at.clear(); at[body + 0x3570 + 4 * slot] = request; at[request + 0x34] = command; at[request + 0x38] = 0x1F318D6Cu; return wa::PlaysHidingOrKill(body, word); };
    assert(!wa::PlaysHidingOrKill(body, word) && !wa::PlaysHidingOrKill(0, word));
    for (const unsigned slot : {0u, 1u}) {
        assert(plays(slot, 0x99446DBBu) && plays(slot, 0x4B140314u));          // the climb into a cupboard and out of it
        assert(!plays(slot, 0x463BBFB7u) && wa::PlaysScriptKill(body, word) == request);      // the ceiling vent's trap: a down since 0.10.28, and its script is to let go
        assert(!plays(slot, 0x5FCE904Au) && wa::PlaysScriptKill(body, word) == request);      // ... with its CMD_Die in the body's hands
        for (const uint32_t kill : {0x504DBF4Du, 0xE972E05Eu, 0x7E38D57Du, 0x1B3765A3u}) assert(!plays(slot, kill) && wa::PlaysScriptKill(body, word) == request);
        for (const uint32_t stays : {0x3CF6B536u, 0xB5B56238u, 0x3A674AF9u, 0x10D6CCB1u, 0x3D5A4178u}) assert(plays(slot, stays) && !wa::PlaysScriptKill(body, word));      // a cupboard's drag-out, the epilogue
        const bool station = plays(slot, 0xD0FD9417u); assert(!wa::PlaysScriptKill(body, word)); assert(!station && sp::HidingAllows(false, false, station));      // the card in a save station: down, not dead
    }
    assert(!sp::HidingAllows(false, false, true) && sp::HidingAllows(true, true, true));      // a cupboard keeps its rule

    using Do = oi::Down::Do;
    {   // Down with the card in the station: its way out at once, the animation 0.5 s later.
        oi::Down d; assert(d.See(false, 1, 2, false, 1000) == Do::None);
        assert(d.See(true, 1, 2, false, 1016) == Do::Stop);
        unsigned stops = 0, ends = 0, endAt = 0;
        for (unsigned t = 1032; t < 1900; t += 16) { const auto a = d.See(true, 0, endAt ? 0 : 2, false, t); stops += a == Do::Stop; if (a == Do::Retire) { ++ends; endAt = t; } }
        assert(!stops && ends == 1 && endAt >= 1016 + oi::kDownRetireMs && endAt < 1016 + oi::kDownRetireMs + 64); }
    {   // One that does not listen is asked again, once a second.
        oi::Down d; unsigned stops = 0; for (unsigned t = 1000; t < 4000; t += 16) stops += d.See(true, 1, 0, false, t) == Do::Stop; assert(stops == 3); }
    {   // In an enemy's hands the animation is left alone.
        oi::Down d; for (unsigned t = 1000; t < 9000; t += 16) assert(d.See(true, 0, 2, true, t) == Do::None);
        unsigned at2 = 0; for (unsigned t = 9000; t < 9900 && !at2; t += 16) if (d.See(true, 0, 2, false, t) == Do::Retire) at2 = t; assert(at2 >= 9000 + oi::kDownRetireMs - 16 && at2 < 9600); }
    {   // Many frames in one tick of the clock (above 64 a second), an even one: asked once (until 0.10.27 in every one of them).
        oi::Down d; unsigned stops = 0; for (int i = 0; i < 20; ++i) stops += d.See(true, 1, 0, false, 1000) == Do::Stop; assert(stops == 1); }
    {   // Up again: nothing is touched, and the next time begins anew.
        oi::Down d; assert(d.See(true, 1, 2, false, 1000) == Do::Stop); for (unsigned t = 1016; t < 9000; t += 16) assert(d.See(false, 1, 2, false, t) == Do::None);
        assert(d.See(true, 1, 2, false, 9000) == Do::Stop); }
    std::puts("device down: ok");
}
