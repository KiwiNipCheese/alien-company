// Whose effect is it (src/game/own_effects.h).
#include "game/own_effects.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
int main() {
    using namespace aimp::own_effects;
    // Every place that asks for the camera is known by the address behind its call, once; anything else is left alone.
    for (unsigned i = 0; i < kSiteCount; ++i) { assert(SiteOf(kSites[i].rva) == int(i)); assert(kSites[i].ask != Ask::Other && kSites[i].what[0]); }
    assert(SiteOf(0) < 0 && SiteOf(0x26A423) < 0 && SiteOf(0x38223D) < 0 && SiteOf(0x39C9D9) < 0);       // the call itself, the copy's aim: not ours
    // The fall must never get "none": it writes through the answer when it lands.
    assert(kSites[SiteOf(0x26A428)].ask == Ask::View && kSites[SiteOf(0x26537B)].ask == Ask::Shake && kSites[SiteOf(0x26565C)].ask == Ask::Shake);
    constexpr uint32_t Own = 0x20000000, Copy = 0x30000000, Joe = 0x40000000, Action = 0x50000000, Health = 0x60000000, Other = 0x70000000;
    std::map<uint32_t, uint32_t> memory;
    const auto word = [&](uint32_t at) { const auto i = memory.find(at); return i == memory.end() ? 0u : i->second; };
    const auto whose = [&](uint32_t esi, uint32_t edi, uint32_t ebx) { const uint32_t at[3] = {esi, edi, ebx}; return WhoseSignal(Own, Copy, at, word); };
    memory[Action + 4] = Copy; assert(whose(Action, 0, 0) == Whose::Copy && whose(0, 0, Action) == Whose::Copy);          // an action of the copy
    memory[Action + 4] = Own; assert(whose(Action, 1, 2) == Whose::Own);
    memory[Health + 0x24] = Copy; assert(whose(0, Health, 0) == Whose::Copy);                                             // a component of the copy
    assert(whose(Copy, 0, 0) == Whose::Copy && whose(Own, 0, 0) == Whose::Own && whose(Joe, 0, 0) == Whose::Nobody && whose(0, 0, 0) == Whose::Nobody);
    assert(whose(Copy, Own, 0) == Whose::Own && whose(Own, 0, Health) == Whose::Own);                                     // both named: this player feels it
    memory[Other + 4] = Joe; assert(whose(Other, 0, 0) == Whose::Nobody);
    { const uint32_t at[3] = {Joe, 0, 0}; assert(WhoseSignal(Own, 0, at, word) == Whose::Nobody && WhoseSignal(0, 0, at, word) == Whose::Nobody); }   // no partner: nobody else's
    // A lift: the partner rides alone. Both in it, this player alone, nobody in a car of the catalog, another shake: as ever.
    assert(DropsLiftShake(0xF2EF2318u, false, true) && DropsLiftShake(0xF571F96Eu, false, true));
    assert(!DropsLiftShake(0xF2EF2318u, true, true) && !DropsLiftShake(0xF2EF2318u, true, false) && !DropsLiftShake(0xF2EF2318u, false, false) && !DropsLiftShake(0x12345678u, false, true));
    assert(!std::strcmp(SignalName(6), "blow") && !std::strcmp(SignalName(12), "12") && !std::strcmp(SignalName(13), "?"));
    std::puts("own effects: ok");
    return 0;
}
