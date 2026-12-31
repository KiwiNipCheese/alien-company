// Scripted player protection on the other player's copy (full_player_protection.h).
#include "game/full_player_protection.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/character_spawn.h"
#include "core/config.h"
#include "core/log.h"
#include "net/frame_window.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {
namespace fp = full_player_protection;
constexpr uintptr_t kCharacterVtable = 0xEF5D80;
constexpr uintptr_t kCathodeSection = 0x134EF48;
constexpr uintptr_t kSetFlag = 0x385B10;   // thiscall(body, index, bool): body+423C+index (and its callbacks)

uintptr_t base = 0;
SRWLOCK lock = SRWLOCK_INIT;
using FlagFn = void(__thiscall*)(void*, uint32_t, bool);
FlagFn setFlag = nullptr;
bool resolved = false;

struct State {
    uint32_t passes = 0, sets[3]{}, clears[3]{}, faults = 0, localOn = 0, copyChanges = 0;
    uint8_t wanted = 0, wantedSeen = 0, local = 0, localSeen = 0, copy = 0, copySeen = 0, owned = 0;
    bool active = false, fresh = false, alive = false;
    uintptr_t copyBody = 0, localBody = 0;
    uint32_t lastSetMs = 0, lastClearMs = 0;
    const char* reason = "no_copy";
} state;
fp::Mirror mirror;

bool Copy(uintptr_t at, void* out, size_t n) {
    if (!at) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
bool ReadByte(uintptr_t at, uint8_t& v) { return Copy(at, &v, 1); }
bool WriteBit(uintptr_t at, bool on) {
    __try {
        auto* p = reinterpret_cast<volatile uint8_t*>(at);
        *p = on ? uint8_t(*p | fp::kDamageBit) : uint8_t(*p & ~fp::kDamageBit);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetGrapple(uintptr_t body, bool on) {
    if (!setFlag) return false;
    __try { setFlag(reinterpret_cast<void*>(body), fp::kGrappleFlag, on); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Resolve() {
    if (resolved) return;
    resolved = true;
    // 385B10: push esi; push edi; mov edi,[esp+0C]; mov esi,ecx ... mov [edi+esi+423C],bl ... ret 8 (npc_target.cpp).
    if (Word(base + kSetFlag) == 0x7C8B5756 && Word(base + kSetFlag + 4) == 0xF18B0C24 && Word(base + 0x385B4C) == 0x3C379C88 &&
        (Word(base + 0x385B56) & 0xFFFFFF) == 0x0008C2)
        setFlag = reinterpret_cast<FlagFn>(base + kSetFlag);
    else
        AIMP_WARN("full-player protection: logic-flag setter 385B10 differs; PREVENT_GRAPPLES is not mirrored");
}
bool Apply(uintptr_t body, uint8_t bit, bool on) {
    if (bit == fp::kInvincible) return WriteBit(body + fp::kDamageAll, on);
    if (bit == fp::kPlayerOnly) return WriteBit(body + fp::kDamagePlayer, on);
    return SetGrapple(body, on);
}
unsigned Index(uint8_t bit) { return bit == fp::kInvincible ? 0 : bit == fp::kPlayerOnly ? 1 : 2; }
}  // namespace

void FullPlayerProtectionPhase(uintptr_t b, void* manager, unsigned mode) {
    if (!Config::Get().remoteProtection || mode == 1 || mode == 2 || !b) return;
    // Source side: a protecting scene stops this player's action service; keep its State (byte 126)
    // flowing (full_player_copy.cpp FullPlayerSourceProtectedRefresh). Stalled = no native capture for
    // two of this machine's frames, at least 200 ms.
    {
        const uint32_t frame = (std::min)(frame_window::LocalFrameMs(), frame_window::kMaxFrameMs);
        FullPlayerSourceProtectedRefresh(GetTickCount(), (std::max)(200u, 2 * frame), 60);
    }
    base = b;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kCathodeSection);
    EnterCriticalSection(section);
    if (Word(base + 0x134EF40) != reinterpret_cast<uintptr_t>(manager)) { LeaveCriticalSection(section); return; }
    AcquireSRWLockExclusive(&lock);
    Resolve();
    auto& s = state;
    ++s.passes;
    FullPlayerNativeContext c;
    // A dead copy keeps its context: its owned bits still have to be released.
    const bool copy = FullPlayerCopyContext(c, false);
    // This machine's own player (the source of what the partner mirrors): census only.
    uint8_t local = 0;
    if (copy && c.local && Word(c.local) == base + kCharacterVtable && fp::Capture(c.local, ReadByte, local)) {
        if (local && !s.local) ++s.localOn;
        s.local = local; s.localSeen |= local; s.localBody = c.local;
    }
    if (!copy || !c.body || Word(c.body) != base + kCharacterVtable) {
        fp::Step(mirror, 0, false, false, 0, 0);
        s.reason = "no_copy"; s.active = false; s.copyBody = 0; s.owned = 0;
        ReleaseSRWLockExclusive(&lock); LeaveCriticalSection(section); return;
    }
    uint8_t wanted = 0; bool fresh = false;
    const bool active = FullPlayerRemoteProtectionSample(c.body, wanted, fresh);
    uint8_t current = 0;
    if (!fp::Capture(c.body, ReadByte, current)) {
        s.reason = "copy_unreadable"; ++s.faults;
        ReleaseSRWLockExclusive(&lock); LeaveCriticalSection(section); return;
    }
    const bool alive = (Word(c.body + 0x33C) & 0xFFFF) != 0;
    const auto plan = fp::Step(mirror, c.body, active, alive, wanted, current);
    const auto now = GetTickCount();
    for (uint8_t bit : {fp::kInvincible, fp::kPlayerOnly, fp::kNoGrapple}) {
        if (plan.clear & bit) {
            if (Apply(c.body, bit, false)) { ++s.clears[Index(bit)]; s.lastClearMs = now; } else ++s.faults;
        }
        if (plan.set & bit) {
            if (Apply(c.body, bit, true)) { ++s.sets[Index(bit)]; s.lastSetMs = now; }
            else { ++s.faults; mirror.owned = uint8_t(mirror.owned & ~bit); }
        }
    }
    if (plan.set || plan.clear)
        AIMP_INFO("full-player protection: copy %08X wanted=%u current=%u set=%u clear=%u owned=%u", unsigned(c.body),
            unsigned(wanted), unsigned(current), unsigned(plan.set), unsigned(plan.clear), unsigned(mirror.owned));
    uint8_t after = current;
    fp::Capture(c.body, ReadByte, after);
    if (after != s.copy) ++s.copyChanges;
    s.copy = after; s.copySeen |= after; s.owned = mirror.owned; s.copyBody = c.body;
    s.active = active; s.fresh = fresh; s.alive = alive;
    if (active) { s.wanted = wanted; s.wantedSeen |= wanted; }
    s.reason = !active ? "no_stream" : !alive ? "copy_dead" : (wanted ? "mirrored" : "unprotected");
    ReleaseSRWLockExclusive(&lock);
    LeaveCriticalSection(section);
}

std::string FullPlayerProtectionJson() {
    AcquireSRWLockShared(&lock);
    const State s = state;
    ReleaseSRWLockShared(&lock);
    char out[1024];
    std::snprintf(out, sizeof(out),
        "{\"enabled\":%s,\"reason\":\"%s\",\"passes\":%u,\"active\":%s,\"fresh\":%s,\"alive\":%s,\"flagSetter\":%s,"
        "\"wanted\":%u,\"wantedSeen\":%u,\"copy\":%u,\"copySeen\":%u,\"owned\":%u,\"copyChanges\":%u,"
        "\"local\":%u,\"localSeen\":%u,\"localOn\":%u,\"sets\":[%u,%u,%u],\"clears\":[%u,%u,%u],\"faults\":%u,"
        "\"lastSetMs\":%u,\"lastClearMs\":%u,\"copyBody\":\"%08X\",\"localBody\":\"%08X\",\"sourceRefreshes\":%u}",
        Config::Get().remoteProtection ? "true" : "false", s.reason, s.passes, s.active ? "true" : "false",
        s.fresh ? "true" : "false", s.alive ? "true" : "false", setFlag ? "true" : "false", unsigned(s.wanted),
        unsigned(s.wantedSeen), unsigned(s.copy), unsigned(s.copySeen), unsigned(s.owned), s.copyChanges, unsigned(s.local),
        unsigned(s.localSeen), s.localOn, s.sets[0], s.sets[1], s.sets[2], s.clears[0], s.clears[1], s.clears[2], s.faults,
        s.lastSetMs, s.lastClearMs, unsigned(s.copyBody), unsigned(s.localBody), FullPlayerSourceProtectedRefreshes());
    return out;
}
}  // namespace aimp
