#include "game/copy_hidden.h"
#include "core/config.h"
#include "core/log.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/player_hiding_catalog.h"
#include "game/player_hiding_kill_native.h"
#include "game/player_hiding_native.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace oa = own_acts;
oa::Hidden state;                                 // script section
std::atomic<uintptr_t> hiddenBody{0};
std::atomic<uint32_t> hides{0}, shows{0}, faults{0}, told{0}, spotOf{0};
float place[3]{}; SRWLOCK lock = SRWLOCK_INIT;    // place
bool Copy(uintptr_t at, void* out, size_t size) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), size); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : 0; }
uint32_t Flags(uintptr_t body) { uint32_t f = 0; for (unsigned bit : oa::kFlagBits) if (Byte(body + 0x423C + bit)) f |= 1u << bit; return f; }
bool Setters(uintptr_t base) {
    // 385B10 as in full_player_protection.cpp; 38B100: push ebx; mov ebx,[esp+8]; push esi; mov esi,ecx; lea ecx,[esi+3F0]; mov [esi+2D9],bl
    static int good = -1; if (good >= 0) return good != 0;
    const uint8_t see[] = {0x53, 0x8B, 0x5C, 0x24, 0x08, 0x56, 0x8B, 0xF1, 0x8D, 0x8E, 0xF0, 0x03, 0, 0, 0x88, 0x9E, 0xD9, 0x02}; uint8_t got[sizeof(see)]{};
    good = Word(base + 0x385B10) == 0x7C8B5756 && Word(base + 0x385B14) == 0xF18B0C24 && Word(base + 0x385B4C) == 0x3C379C88 && (Word(base + 0x385B56) & 0xFFFFFF) == 0x0008C2 &&
        Copy(base + 0x38B100, got, sizeof(got)) && !std::memcmp(got, see, sizeof(see));
    if (!good) AIMP_WARN("copy hidden: the setters 385B10/38B100 are not as expected; the hidden bit is not used");
    return good != 0;
}
bool Apply(uintptr_t base, uintptr_t body, uint32_t flags, bool invisible) {
    using Flag = void(__thiscall*)(void*, uint32_t, bool); using See = void(__thiscall*)(void*, bool);
    __try {
        const auto now = Flags(body);
        for (unsigned bit : oa::kFlagBits) if ((now ^ flags) & (1u << bit)) reinterpret_cast<Flag>(base + 0x385B10)(reinterpret_cast<void*>(body), bit, (flags & (1u << bit)) != 0);
        if ((Byte(body + 0x2D9) != 0) != invisible) reinterpret_cast<See>(base + 0x38B100)(reinterpret_cast<void*>(body), invisible);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return Flags(body) == flags && (Byte(body + 0x2D9) != 0) == invisible;
}
}
uint8_t CopyHiddenCapture(uintptr_t body) { return oa::PackHidden(Flags(body), Byte(body + 0x2D9) != 0); }
bool CopyHiddenNearest(uintptr_t body, float out[3]) {
    if (!body || !out || hiddenBody.load() != body) return false;
    AcquireSRWLockShared(&lock); std::memcpy(out, place, sizeof(place)); ReleaseSRWLockShared(&lock); return true;
}
void CopyHiddenPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base) return;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
    FullPlayerNativeContext c; oa::HiddenInput in; uint8_t spot = 0;
    const bool there = Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager) && FullPlayerCopyContext(c, true) && c.body && Word(c.body) == base + 0xEF5D80 && c.generation == CharacterSpawnGeneration();
    if (there) {
        in.body = c.body; in.enabled = Config::Get().friendHiddenBit;
        in.stream = FullPlayerRemoteHiddenSample(c.body, in.told, spot, in.fresh); told = in.told;
        const auto h = PlayerHidingNativeRead();
        in.channel = h.armed && !h.failed && !h.retiring && h.applied;
        in.channelHolds = h.active || h.pending || h.retiring || PlayerHidingKillNativeOwnsVictim(c.body);
    }
    const auto now = GetTickCount(); const bool was = state.on; const auto act = state.Step(in, now);
    if (act == oa::Hidden::Do::Hide && Setters(base)) {
        float root[3]{}; const bool placed = Copy(c.body + 0x70, root, 12) && std::isfinite(root[0] + root[1] + root[2]);
        if (placed && !was) { AcquireSRWLockExclusive(&lock); std::memcpy(place, root, 12); ReleaseSRWLockExclusive(&lock); }
        if (!Apply(base, c.body, oa::HiddenFlags(in.told), (in.told & oa::kInvisible) != 0)) ++faults;
        hiddenBody = placed ? c.body : 0; spotOf = spot;
        if (!was) { ++hides;
            AIMP_INFO("copy hidden: the partner's own screen shows it hidden (%s %u) and the hiding channel %s; hidden here at %.2f,%.2f,%.2f",
                spot ? "place" : "a place without a number,", spot ? unsigned(spot - 1) : 0u, in.channel ? "has not said so" : "is down", root[0], root[1], root[2]); }
    } else {
        if (act == oa::Hidden::Do::Show && Setters(base)) {
            if (!Apply(base, c.body, 0, false)) ++faults; ++shows; AIMP_INFO("copy hidden: the partner is out again"); }
        hiddenBody = 0;
    }
    LeaveCriticalSection(section);
}
std::string CopyHiddenJson() {
    char b[256]; _snprintf_s(b, sizeof(b), _TRUNCATE, "{\"enabled\":%s,\"told\":%u,\"spot\":%d,\"on\":%s,\"hides\":%u,\"shows\":%u,\"faults\":%u}", Config::Get().friendHiddenBit ? "true" : "false",
        told.load(), int(spotOf.load()) - 1, hiddenBody.load() ? "true" : "false", hides.load(), shows.load(), faults.load());
    return b;
}
}
