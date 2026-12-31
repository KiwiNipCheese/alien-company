// The copy's mirror of the partner's scripted protection (game/full_player_protection.h).
#include "game/full_player_protection.h"
#include <cassert>
#include <cstdio>
#include <map>

namespace {
namespace fp = aimp::full_player_protection;
std::map<uintptr_t, uint8_t> memory;
bool Read(uintptr_t at, uint8_t& v) { const auto i = memory.find(at); if (i == memory.end()) return false; v = i->second; return true; }
void Body(uintptr_t b, uint8_t all, uint8_t player, uint8_t grapple) {
    memory[b + 0x2E8] = all; memory[b + 0x2EA] = player; memory[b + 0x423C + 30] = grapple;
}
}  // namespace

int main() {
    // Capture: CHR_SetInvincibility 0937B0 mode 2 ors 8 into +2E8 and +2EA; flag 30 is a byte at +425A.
    uint8_t bits = 0xFF;
    Body(0x1000, 0, 0, 0); assert(fp::Capture(0x1000, Read, bits) && bits == 0);
    Body(0x1000, 8, 8, 1); assert(fp::Capture(0x1000, Read, bits) && bits == (fp::kInvincible | fp::kPlayerOnly | fp::kNoGrapple));
    Body(0x1000, 0, 8, 0); assert(fp::Capture(0x1000, Read, bits) && bits == fp::kPlayerOnly);
    // Only bit 3 is the damage mode: another +2E8 bit (3D3DB0 clears bit 4) is not invincibility here.
    Body(0x1000, 0x10, 0, 0); assert(fp::Capture(0x1000, Read, bits) && bits == 0);
    assert(!fp::Capture(0x2000, Read, bits) && bits == 0);   // unreadable
    assert(!fp::Capture(0, Read, bits));
    static_assert(fp::kFlags + fp::kGrappleFlag == 0x425A, "PREVENT_GRAPPLES byte (docs/ALIEN-AI-REPLICATION.md)");

    // Mirror: the partner starts a keyboard scene (INVINCIBLE + PREVENT_GRAPPLES), then ends it.
    fp::Mirror m;
    const uint8_t scene = fp::kInvincible | fp::kPlayerOnly | fp::kNoGrapple;
    auto p = fp::Step(m, 0xA000, true, true, 0, 0);
    assert(!p.set && !p.clear && !m.owned && m.body == 0xA000);
    p = fp::Step(m, 0xA000, true, true, scene, 0);
    assert(p.set == scene && !p.clear && m.owned == scene);
    p = fp::Step(m, 0xA000, true, true, scene, scene);   // applied: nothing more
    assert(!p.set && !p.clear && m.owned == scene);
    p = fp::Step(m, 0xA000, true, true, 0, scene);       // EndScene: damage_mode 0, stop_interaction
    assert(p.clear == scene && !p.set && !m.owned);
    p = fp::Step(m, 0xA000, true, true, 0, 0);
    assert(!p.set && !p.clear);

    // A bit the copy already has natively is neither set nor owned, so never cleared by the mirror.
    m = {};
    p = fp::Step(m, 0xA000, true, true, scene, fp::kNoGrapple);
    assert(p.set == (fp::kInvincible | fp::kPlayerOnly) && m.owned == (fp::kInvincible | fp::kPlayerOnly));
    p = fp::Step(m, 0xA000, true, true, 0, scene);
    assert(p.clear == (fp::kInvincible | fp::kPlayerOnly) && !m.owned);

    // A kill zeroes +2E8/+2EA (26FF00, 275F10, 255B30, 27C8E0): the mirror never re-sets an owned bit.
    m = {};
    fp::Step(m, 0xA000, true, true, scene, 0);
    p = fp::Step(m, 0xA000, true, true, scene, fp::kNoGrapple);
    assert(!p.set && !p.clear && m.owned == scene);
    p = fp::Step(m, 0xA000, true, false, 0, fp::kNoGrapple);   // dead, scene over: only what is still set is cleared
    assert(p.clear == fp::kNoGrapple && !p.set && !m.owned);

    // A dead copy is never newly protected.
    m = {};
    p = fp::Step(m, 0xA000, true, false, scene, 0);
    assert(!p.set && !m.owned);

    // The stream goes away (no admitted remote stream): owned bits are released.
    m = {};
    fp::Step(m, 0xA000, true, true, scene, 0);
    p = fp::Step(m, 0xA000, false, true, scene, scene);
    assert(p.clear == scene && !m.owned);

    // A new copy body owns nothing of the old one's.
    m = {};
    fp::Step(m, 0xA000, true, true, scene, 0);
    p = fp::Step(m, 0xB000, true, true, 0, scene);
    assert(!p.clear && !p.set && !m.owned && m.body == 0xB000);
    p = fp::Step(m, 0, false, false, 0, 0);
    assert(!p.set && !p.clear && !m.owned && !m.body);

    // Out-of-range wire bits never reach the body.
    m = {};
    p = fp::Step(m, 0xA000, true, true, 0xF8 | fp::kNoGrapple, 0);
    assert(p.set == fp::kNoGrapple && m.owned == fp::kNoGrapple);

    std::puts("full_player_protection: ok");
    return 0;
}
