#include "game/spawn_guard.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace sg = spawn_guard;
constexpr uintptr_t kRoom = 0x38A730;         // bool thiscall(manager, n): n places free? RET 4. One caller, 91D6D
constexpr uintptr_t kMake = 0x3A76E0;         // void thiscall(manager, id, record*): the models are there -> the body. RET 8. One caller, 3CC0F4, once a frame for every record
constexpr uintptr_t kFile = 0x397490;         // void thiscall(manager+10, message*, 0): a request goes out; message +F0 its id. RET 8. Callers 3A7A71, 3A7B4D: every request there is
constexpr uintptr_t kClear = 0x399350;        // bool thiscall(manager): the dead body least in view goes
constexpr uintptr_t kWorld = 0x12F0C88, kTaken = 0x12F3354, kGiven = 0x12F3358, kCathode = 0x134EF48;
constexpr uint32_t kRows = 0x230, kSize = 0x1D0, kMap = kRows + sg::kRecords * kSize;      // the map behind the rows: how many, then (id, row) pairs
using RoomFn = bool(__thiscall*)(void*, uint32_t); RoomFn room = nullptr;
using MakeFn = void(__thiscall*)(void*, uint32_t, void*); MakeFn make = nullptr;
using FileFn = void(__thiscall*)(void*, void*, uint32_t); FileFn file = nullptr;
using ClearFn = bool(__thiscall*)(void*);
uintptr_t image = 0; bool attempted = false, installed = false;
SRWLOCK lock = SRWLOCK_INIT; sg::Promises promises; sg::Filed filed; sg::Clearing clearing;       // under `lock`
std::atomic<uint32_t> asked{0}, waited{0}, held{0}, cleared{0}, most{0}, oldest{0}, now_{0}, askThread{0}, makeThread{0}; std::atomic<uint32_t> heldId{0};

uint32_t Word(uintptr_t at) { return *reinterpret_cast<const volatile uint32_t*>(at); }
uint32_t Free() { return Word(image + kGiven) - Word(image + kTaken); }
void Raise(std::atomic<uint32_t>& to, uint32_t v) { if (v > to.load(std::memory_order_relaxed)) to.store(v, std::memory_order_relaxed); }
// Requests that will still take a place; `said`: only those whose models are there and who have said so. Under `lock`.
// Record: +0 state (0 asked for, 2 made, 3 living, 4 going), byte +14 its models are not there yet.
uint32_t Promised(uintptr_t manager, uint32_t now, bool said) {
    const uint32_t n = Word(manager + kMap); uint32_t count = 0; if (n > sg::kRecords) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t id = Word(manager + kMap + 4 + i * 8), row = Word(manager + kMap + 8 + i * 8), at = manager + kRows + row * kSize;
        if (row >= sg::kRecords || Word(at)) continue;
        const bool loads = uint8_t(Word(at + 0x14)) != 0; if (said) { count += !loads; continue; }
        const bool fresh = promises.Counts(row, id, now); count += fresh || !loads; Raise(oldest, promises.Age(row, id, now));
    }
    return said ? count : count + filed.Count(now, [&](uint32_t id) { for (uint32_t i = 0; i < n; ++i) if (Word(manager + kMap + 4 + i * 8) == id) return true; return false; });
}
bool Manager(uintptr_t self) { const auto world = Word(image + kWorld); return world && Word(world + 8) == self; }

bool __fastcall Room(void* self, void*, uint32_t n) {
    const bool native = room(self, n); ++asked; askThread = GetCurrentThreadId();
    if (!native || !Config::Get().spawnGuard || !Manager(reinterpret_cast<uintptr_t>(self))) return native;
    AcquireSRWLockExclusive(&lock); const uint32_t promised = Promised(reinterpret_cast<uintptr_t>(self), GetTickCount(), false); ReleaseSRWLockExclusive(&lock); Raise(most, promised); now_ = promised;
    if (sg::Room(Free(), n, promised)) return true;
    if (!waited++) AIMP_INFO("spawn: %u places are free and all promised (%u); the next character waits for one, as the game's 19th does", Free(), promised);
    return false;
}
void __fastcall Make(void* self, void*, uint32_t id, void* record) {
    makeThread = GetCurrentThreadId();
    const auto r = reinterpret_cast<uintptr_t>(record), m = reinterpret_cast<uintptr_t>(self);
    if (Config::Get().spawnGuard && r && !Word(r) && uint8_t(Word(r + 0x14)) && Manager(m)) {
        const uint32_t now = GetTickCount(); const auto row = unsigned((r - m - kRows) / kSize); bool clear = false;
        AcquireSRWLockExclusive(&lock); promises.Counts(row, id, now); Raise(oldest, promises.Age(row, id, now));
        const bool none = !sg::Room(Free(), 1, Promised(m, now, true)); if (none) clear = clearing.Due(now); ReleaseSRWLockExclusive(&lock);
        if (none) {
            ++held; if (heldId.exchange(id) != id) AIMP_WARN("spawn: character %u is asked for and all 18 places are taken; it waits until one is free", id);
            if (clear) {
                auto* section = reinterpret_cast<CRITICAL_SECTION*>(image + kCathode); EnterCriticalSection(section);
                if (reinterpret_cast<ClearFn>(image + kClear)(self)) ++cleared;
                LeaveCriticalSection(section);
            }
            return;
        }
    }
    make(self, id, record);
}
void __fastcall File(void* self, void*, void* message, uint32_t zero) {
    const auto m = reinterpret_cast<uintptr_t>(self) - 0x10;
    if (Config::Get().spawnGuard && message && Manager(m)) {
        const uint32_t now = GetTickCount(); AcquireSRWLockExclusive(&lock); filed.Add(Word(reinterpret_cast<uintptr_t>(message) + 0xF0), now); ReleaseSRWLockExclusive(&lock); }
    file(self, message, zero);
}
bool Same(uintptr_t at, const uint8_t* want, size_t n) { return !std::memcmp(reinterpret_cast<const void*>(at), want, n); }
bool Retail(uintptr_t base) {
    // `want` with the loader's addresses in it.
    uint8_t ask[] = {0xA1, 0, 0, 0, 0, 0x2B, 0x05, 0, 0, 0, 0, 0x3B, 0x44, 0x24, 0x04, 0x1B, 0xC0, 0x40, 0xC2, 0x04, 0x00};
    const uint32_t given = uint32_t(base + kGiven), taken = uint32_t(base + kTaken); std::memcpy(ask + 1, &given, 4); std::memcpy(ask + 7, &taken, 4);
    const uint8_t head[] = {0x6A, 0xFF, 0x68}, frame[] = {0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x64, 0x89, 0x25, 0, 0, 0, 0, 0x83, 0xEC, 0x24, 0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x44, 0x57, 0x33, 0xFF, 0x89, 0x7C, 0x24, 0x14, 0x80, 0x7E, 0x14, 0x00};
    const uint8_t loop[] = {0x69, 0xC0, 0xD0, 0x01, 0, 0, 0x8B, 0x56, 0x04, 0x03, 0xC3, 0x50, 0x51}, rows[] = {0x8D, 0x9F, 0x30, 0x02, 0, 0}, count[] = {0x8B, 0x87, 0x70, 0x43, 0, 0};   // 3CC0A6..: the walk over the records
    const uint8_t clear[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x44, 0x53, 0x56, 0x8B, 0xD9, 0x8B, 0x83, 0x24, 0x01, 0, 0};
    const uint8_t made[] = {0xC7, 0x06, 0x02, 0, 0, 0};                                                                                                         // 3D3CD2: state 2 after the body
    uint8_t takes[] = {0xA1, 0, 0, 0, 0}; std::memcpy(takes + 1, &taken, 4);                                                                                    // 3D04D2: the body takes its cell
    const uint8_t out[] = {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57, 0x8B, 0xF9, 0xE8}, key[] = {0x89, 0x8E, 0xF0, 0, 0, 0}, filedBy[] = {0x8D, 0x4E, 0x10, 0xE8};     // 387461: the id into the message; 3A7A6E, 3A7B4A
    const auto calls = [base](uintptr_t site, uintptr_t to) { return *reinterpret_cast<const uint8_t*>(base + site) == 0xE8 && base + site + 5 + Word(base + site + 1) == base + to; };
    __try {
        return Same(base + kRoom, ask, sizeof(ask)) && Same(base + kMake, head, sizeof(head)) && Same(base + kMake + 7, frame, sizeof(frame)) && Same(base + 0x3CC0A6, count, sizeof(count)) &&
            Same(base + 0x3CC0AC, rows, sizeof(rows)) && Same(base + 0x3CC0D5, loop, sizeof(loop)) && Same(base + kClear, clear, sizeof(clear)) && Same(base + 0x3D3CD2, made, sizeof(made)) &&
            Same(base + 0x3D04D2, takes, sizeof(takes)) && Same(base + kFile, out, sizeof(out)) && Same(base + 0x387461, key, sizeof(key)) && Same(base + 0x3A7A6E, filedBy, sizeof(filedBy)) &&
            Same(base + 0x3A7B4A, filedBy, sizeof(filedBy)) && calls(0x3A7A71, kFile) && calls(0x3A7B4D, kFile) && calls(0x91D6D, kRoom) && calls(0x91DB1, kClear) && calls(0x3CC0F4, kMake) && calls(0x3D3C33, 0x3D0470);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}
void SpawnGuardInstall(uintptr_t base) {
    if (attempted || !base) return; attempted = true; image = base;
    installed = Retail(base) && HookFunction(reinterpret_cast<void*>(base + kFile), reinterpret_cast<void*>(&File), reinterpret_cast<void**>(&file)) &&
        HookFunction(reinterpret_cast<void*>(base + kMake), reinterpret_cast<void*>(&Make), reinterpret_cast<void**>(&make)) &&
        HookFunction(reinterpret_cast<void*>(base + kRoom), reinterpret_cast<void*>(&Room), reinterpret_cast<void**>(&room));
    if (installed) AIMP_INFO("spawn: a promised place is kept (38A730, 397490, 3A76E0 hooked), [game] spawn_guard=%d", Config::Get().spawnGuard);
    else AIMP_WARN("spawn: the question for a free character place is not the retail code; more characters at once than there are places crash the game, as without the mod");
}
std::string SpawnGuardJson() {
    char out[420]; _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"installed\":%s,\"on\":%s,\"free\":%d,\"asked\":%u,\"waited\":%u,\"held\":%u,\"heldId\":%u,\"cleared\":%u,\"promised\":%u,\"mostPromised\":%u,\"oldestMs\":%u,\"askThread\":%u,\"makeThread\":%u}",
        installed ? "true" : "false", Config::Get().spawnGuard ? "true" : "false", image ? int(Free()) : -1, asked.load(), waited.load(), held.load(), heldId.load(), cleared.load(), now_.load(), most.load(), oldest.load(), askThread.load(), makeThread.load());
    return out;
}
}
