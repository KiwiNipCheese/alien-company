#include "game/copy_shot.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "game/clone_runtime.h"
#include "game/full_player_ownership.h"
#include "game/own_effects.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
namespace aimp { namespace {
constexpr uintptr_t kBonus = 0x390EB0, kFeedback = 0x346900;
constexpr unsigned kSites = 4;
// Right behind `call 4B4760; add esp,4` in 39E800, 3C92E0, 3A0B20 and 3A0E50.
constexpr uintptr_t kSite[kSites] = {0x39E867, 0x3C9698, 0x3A0B86, 0x3A0EB6};
uintptr_t image = 0;
bool found = false, bonus = false, feedback = false, attempted = false;
void* trampoline[kSites] = {};                 // never used: every gate runs the displaced instructions itself
uintptr_t pointSome = 0, pointNone = 0, shotNext = 0, placeSome = 0, placeNone = 0, impactSome = 0, impactNone = 0;
std::atomic<unsigned> answered[kSites]{}, bonuses{0}, muted{0};
std::atomic<int> lastMuted{-1};

uint32_t Word(uintptr_t at) {
    uint32_t v = 0;
    __try { v = *reinterpret_cast<const uint32_t*>(at); } __except (EXCEPTION_EXECUTE_HANDLER) { v = 0; }
    return v;
}
uint8_t Byte(uintptr_t at) {
    uint8_t v = 0;
    __try { v = *reinterpret_cast<const uint8_t*>(at); } __except (EXCEPTION_EXECUTE_HANDLER) { v = 0; }
    return v;
}
bool Same(uintptr_t rva, const uint8_t* bytes, size_t n) {
    __try { return !std::memcmp(reinterpret_cast<const void*>(image + rva), bytes, n); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The engine found nobody for this pair: the copy, if the pair is exactly its own.
uintptr_t __stdcall CharacterOf(const uint32_t* pair, uint32_t site) {
    if (!Config::Get().ownershipCopyShotLookup) return 0;
    const auto body = CloneRuntimeResolve(pair);
    if (body && ++answered[site] == 1)
        AIMP_INFO("copy shot: %06X found nobody for the copy's pair; the copy %08X answers (first here)", unsigned(kSite[site]), unsigned(body));
    return body;
}

// EAX is the character found. pushad: edi 0, esi 4, ebp 8, esp 12, ebx 16, edx 20, ecx 24, eax 28. x87 and SSE are kept. The flags are
// not live: each site tests EAX next. The hit's pair is at ESI + offset.
#define AIMP_COPY_SHOT_FIND(offset, index) \
    __asm pushad \
    __asm mov ebx, esp \
    __asm sub esp, 528 \
    __asm and esp, 0fffffff0h \
    __asm fxsave [esp] \
    __asm lea ecx, [esi + offset] \
    __asm push index \
    __asm push ecx \
    __asm call CharacterOf \
    __asm mov dword ptr [ebx + 28], eax \
    __asm fxrstor [esp] \
    __asm mov esp, ebx \
    __asm popad

// test eax,eax; je none; movsx edx,word ptr [esi+4C] (the bone)
#define AIMP_COPY_SHOT_POINT(Name, index, some, none) __declspec(naked) void Name() { \
    __asm test eax, eax \
    __asm jnz have \
    AIMP_COPY_SHOT_FIND(30h, index) \
    __asm test eax, eax \
    __asm jnz have \
    __asm jmp dword ptr [none] \
    __asm have: \
    __asm movsx edx, word ptr [esi + 4Ch] \
    __asm jmp dword ptr [some] }
AIMP_COPY_SHOT_POINT(PointGate, 0, pointSome, pointNone)
AIMP_COPY_SHOT_POINT(PlaceGate, 2, placeSome, placeNone)
AIMP_COPY_SHOT_POINT(ImpactGate, 3, impactSome, impactNone)
#undef AIMP_COPY_SHOT_POINT

// mov [esp+24],eax; test eax,eax, and the jump behind them reads those flags. ESI is the record + 18 here.
__declspec(naked) void ShotGate() {
    __asm test eax, eax
    __asm jnz have
    AIMP_COPY_SHOT_FIND(18h, 1)
    __asm have:
    __asm mov dword ptr [esp + 24h], eax
    __asm test eax, eax
    __asm jmp dword ptr [shotNext]
}
#undef AIMP_COPY_SHOT_FIND

using BonusFn = void(__thiscall*)(void*, int16_t*, uintptr_t);
BonusFn originalBonus = nullptr;
void __fastcall Bonus(void* self, void*, int16_t* amount, uintptr_t attacker) {
    const auto victim = Word(reinterpret_cast<uintptr_t>(self) + 0x24);
    const auto copy = attacker ? CloneRuntimeBody() : 0;
    if (copy && attacker == copy && Config::Get().ownershipCopyBonus &&
        copy_shot::LendsBonus(copy, attacker, victim, Byte(Word(victim + 0x64) + 0x1C) != 0) && FullPlayerOwnershipEnterHeld(copy)) {
        const int before = amount ? *amount : 0;
        originalBonus(self, amount, attacker);
        FullPlayerOwnershipLeaveHeld();
        if (++bonuses <= 3) AIMP_INFO("copy shot: the partner's hit has the player's difficulty bonus: %d -> %d", before, amount ? int(*amount) : 0);
        return;
    }
    originalBonus(self, amount, attacker);
}

// Depth and time: a fault inside the receiver would leave the depth behind, and this player's own feedback must not stay silent.
thread_local unsigned struck = 0;
thread_local uint32_t struckAt = 0;
using FeedbackFn = uintptr_t(__thiscall*)(void*, uint32_t);
FeedbackFn originalFeedback = nullptr;
uintptr_t __fastcall Feedback(void* hub, void*, uint32_t what) {
    if (struck && GetTickCount() - struckAt < 1000) { ++muted; lastMuted = int(what); return 0; }
    return originalFeedback(hub, what);
}

// The registers of the caller tell whose signal it is (own_effects.h); then the function above.
uint32_t __cdecl NotOurs(const uint32_t* frame) { return OwnEffectsDropSignal(frame) ? 1u : 0u; }
__declspec(naked) void FeedbackGate() {
    __asm {
        pushfd
        pushad
        mov eax, esp
        push eax
        call NotOurs
        add esp, 4
        test eax, eax
        jnz drop
        popad
        popfd
        jmp Feedback
    drop:
        popad
        popfd
        xor eax, eax
        ret 4
    }
}

SRWLOCK hitLock = SRWLOCK_INIT;
copy_shot::Hit hits[8];
unsigned hitCount = 0;
}

CopyStruckScope::CopyStruckScope(bool copy) : on_(copy) {
    if (!on_) return;
    if (struck && GetTickCount() - struckAt >= 1000) struck = 0;
    ++struck;
    struckAt = GetTickCount();
}
CopyStruckScope::~CopyStruckScope() { if (on_ && struck) --struck; }

void CopyShotRecord(const copy_shot::Hit& hit) {
    AcquireSRWLockExclusive(&hitLock);
    hits[hitCount++ % 8] = hit;
    const unsigned n = hitCount;
    ReleaseSRWLockExclusive(&hitLock);
    if (n <= 200 || n % 50 == 0)
        AIMP_INFO("hit on %s: %s from %s (id %u), ammo %u range row %d, worth %u, HP %u -> %u", hit.copy ? "the partner's copy" : "this player",
                  hit.pellets ? "B26" : "B25", copy_shot::SourceName(hit.source), hit.shooter, hit.ammo, hit.row, hit.amount, hit.before, hit.after);
}

void CopyShotInstall(uintptr_t base) {
    if (attempted) return;
    attempted = true;
    image = base;
    const uint8_t point[] = {0x85, 0xC0, 0x74, 0x46, 0x0F, 0xBF, 0x56, 0x4C, 0x52, 0x8D};
    const uint8_t shot[] = {0x89, 0x44, 0x24, 0x24, 0x85, 0xC0, 0x0F, 0x84, 0x0C, 0x01, 0x00, 0x00};
    const uint8_t place[] = {0x85, 0xC0, 0x74, 0x73, 0x0F, 0xBF, 0x56, 0x4C, 0x52, 0x8D};
    const uint8_t impact[] = {0x85, 0xC0, 0x74, 0x5F, 0x0F, 0xBF, 0x56, 0x4C, 0x52, 0x8D};
    const uint8_t scale[] = {0x53, 0x8B, 0x5C, 0x24, 0x08, 0x57, 0x8B, 0x79, 0x24, 0x85, 0xDB};
    const uint8_t hub[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xC0, 0x83, 0xEC, 0x34, 0x53, 0x56, 0x57};
    if (Same(kSite[0], point, sizeof(point)) && Same(kSite[1], shot, sizeof(shot)) && Same(kSite[2], place, sizeof(place)) &&
        Same(kSite[3], impact, sizeof(impact))) {
        pointSome = image + 0x39E86F; pointNone = image + 0x39E8B1;
        shotNext = image + 0x3C969E;
        placeSome = image + 0x3A0B8E; placeNone = image + 0x3A0BFD;
        impactSome = image + 0x3A0EBE; impactNone = image + 0x3A0F19;
        found = HookFunction(reinterpret_cast<void*>(base + 0x39E867), reinterpret_cast<void*>(&PointGate), &trampoline[0]) &&
                HookFunction(reinterpret_cast<void*>(base + 0x3C9698), reinterpret_cast<void*>(&ShotGate), &trampoline[1]) &&
                HookFunction(reinterpret_cast<void*>(base + 0x3A0B86), reinterpret_cast<void*>(&PlaceGate), &trampoline[2]) &&
                HookFunction(reinterpret_cast<void*>(base + 0x3A0EB6), reinterpret_cast<void*>(&ImpactGate), &trampoline[3]);
    }
    if (Same(kBonus, scale, sizeof(scale)))
        bonus = HookFunction(reinterpret_cast<void*>(base + 0x390EB0), reinterpret_cast<void*>(&Bonus), reinterpret_cast<void**>(&originalBonus));
    if (Same(kFeedback, hub, sizeof(hub)))
        feedback = HookFunction(reinterpret_cast<void*>(base + 0x346900), reinterpret_cast<void*>(&FeedbackGate), reinterpret_cast<void**>(&originalFeedback));
    if (!found || !bonus || !feedback)
        AIMP_WARN("copy shot: native signature mismatch (victim lookup=%d difficulty bonus=%d feedback=%d)", found, bonus, feedback);
    else
        AIMP_INFO("copy shot: victim lookup 39E867/3C9698/3A0B86/3A0EB6, difficulty bonus 390EB0, feedback 346900 installed; copy_shot_lookup=%d copy_bonus=%d",
                  int(Config::Get().ownershipCopyShotLookup), int(Config::Get().ownershipCopyBonus));
}

std::string CopyShotJson() {
    copy_shot::Hit last[8];
    AcquireSRWLockShared(&hitLock);
    const unsigned total = hitCount, kept = total < 8 ? total : 8;
    for (unsigned i = 0; i < kept; ++i) last[i] = hits[(total - kept + i) % 8];
    ReleaseSRWLockShared(&hitLock);
    char row[360];
    _snprintf_s(row, sizeof(row), _TRUNCATE,
        "{\"lookupGates\":%s,\"bonusGate\":%s,\"feedbackGate\":%s,\"answered\":{\"point\":%u,\"damage\":%u,\"place\":%u,\"impact\":%u},"
        "\"bonuses\":%u,\"feedbackMuted\":%u,\"lastMuted\":%d,\"hits\":%u,\"last\":[",
        found ? "true" : "false", bonus ? "true" : "false", feedback ? "true" : "false", answered[0].load(), answered[1].load(),
        answered[2].load(), answered[3].load(), bonuses.load(), muted.load(), lastMuted.load(), total);
    std::string out = row;
    for (unsigned i = 0; i < kept; ++i) {
        const auto& h = last[i];
        _snprintf_s(row, sizeof(row), _TRUNCATE,
            "%s{\"n\":%u,\"ms\":%u,\"copy\":%s,\"id\":%u,\"source\":\"%s\",\"shooter\":%u,\"ammo\":%u,\"row\":%d,\"amount\":%u,\"before\":%u,\"after\":%u}",
            i ? "," : "", total - kept + i + 1, h.tick, h.copy ? "true" : "false", h.pellets ? 26u : 25u, copy_shot::SourceName(h.source), h.shooter,
            h.ammo, int(h.row), h.amount, h.before, h.after);
        out += row;
    }
    return out + "]}";
}
}
