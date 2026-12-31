#include "game/own_load.h"
#include "game/checkpoint_control.h"
#include "game/checkpoint_slot.h"
#include "game/save_guard.h"
#include "core/code_signature.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
// 38C910: __thiscall(save manager, const char* name, bool); returns nothing. It does nothing while the manager is busy (77B630) or
// has no catalog (+824). Its callers hold the save critical section 12F1910 and pass a buffer on their stack.
constexpr uint32_t kLoadByName = 0x38C910, kSection = 0x12F1910;
using LoadFn = void(__thiscall*)(void*, const char*, uint32_t);
// 3A8F60: __thiscall(save manager, bool), "load the last save" of the pause and the game-over menu (413C07 is its one caller). While
// the save image in memory is good (533A80: always after a load or a save) it restores that one in place (385630, about 1 s) and never
// comes to 38C910. 385630 is also the last step of a load from disk, so the request is held here.
constexpr uint32_t kLoadLast = 0x3A8F60;
using LastFn = void(__thiscall*)(void*, uint32_t);
LastFn originalLast = nullptr; bool heldLast = false, lastInstalled = false;
// 393880: __thiscall(the game's session [world+48], bool): its next step is 2, the title, and the running level ends. The pause menu's "yes" (405680) calls it.
constexpr uint32_t kToTitle = 0x393880;
using TitleFn = void(__thiscall*)(void*, uint32_t);
TitleFn originalTitle = nullptr; bool titleInstalled = false;
// Its callers that are a player's own word: "yes" to the pause menu's question (4056A1) and the menus' item without one (405635). Not the others (the end of the
// credits, the game's own ways back).
constexpr uint32_t kSaysYes = 0x4056A6, kMenuItem = 0x40563A; std::atomic<uint32_t> menuQuits{0};
enum class Title : uint8_t { No, Menu, Credits };
Title heldTitle = Title::No, readyTitle = Title::No; void (*creditsGo)(void*) = nullptr; void* readySelf = nullptr; uint32_t readyFlag = 0; uint64_t readyAt = 0;   // under `lock`
LoadFn original = nullptr; uintptr_t base = 0; bool attempted = false, installed = false;
std::atomic<bool> hold{false}, holdTitle{false};
SRWLOCK lock = SRWLOCK_INIT;   // below
bool held = false; void* manager = nullptr; char name[128]{}; uint32_t flag = 0, since = 0, holds = 0, runs = 0; const char* reason = "idle";
thread_local bool ours = false;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Copy(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool CopyName(const char* from, char (&to)[128]) { __try { for (unsigned i = 0; i < sizeof(to); ++i) if (!(to[i] = from[i])) return i != 0; } __except (EXCEPTION_EXECUTE_HANDLER) {} return false; }
void __fastcall LoadByName(void* self, void*, const char* wanted, uint32_t argument) {
    if (hold.load() && !ours) {
        char copy[128]{}; const auto checkpoint = CheckpointRead();
        // One the game would refuse is not held: it stays the nothing it is.
        if (CopyName(wanted, copy) && checkpoint.valid && checkpoint.catalogReady && !checkpoint.busy) {
            bool first;
            { Lock l; first = !held; if (first) { held = true; since = GetTickCount(); ++holds; } heldLast = false; heldTitle = Title::No; manager = self; std::memcpy(name, copy, sizeof(name)); flag = argument; reason = "waits_for_the_partner_to_leave"; }
            if (first) AIMP_WARN("own load: this player loads %s; the load waits until the partner's copy is removed", copy);
            return;
        }
    }
    original(self, wanted, argument);
}
void __fastcall LoadLast(void* self, void*, uint32_t argument) {
    if (hold.load() && !ours) {
        const auto checkpoint = CheckpointRead();
        if (checkpoint.valid && checkpoint.catalogReady && !checkpoint.busy) {
            bool first;
            { Lock l; first = !held; if (first) { held = true; since = GetTickCount(); ++holds; } heldLast = true; heldTitle = Title::No; manager = self; strcpy_s(name, "the last save"); flag = argument; reason = "waits_for_the_partner_to_leave"; }
            if (first) AIMP_WARN("own load: this player loads the last save; the load waits until the partner's copy is removed");
            return;
        }
    }
    originalLast(self, argument);
}
bool HoldTitle(void* self, uint32_t argument, Title kind, const char* what) {
    if (!(hold.load() || holdTitle.load()) || ours) return false;
    bool first;
    { Lock l; first = !held; if (first) { held = true; since = GetTickCount(); ++holds; } heldLast = false; heldTitle = kind; manager = self; strcpy_s(name, what); flag = argument; reason = "waits_for_the_partner_to_leave"; }
    if (first) AIMP_WARN("own load: this player goes to the title (%s); that waits until the partner's copy is removed", what);
    return true;
}
void __fastcall ToTitle(void* self, void*, uint32_t argument) {
    if (const auto from = reinterpret_cast<uintptr_t>(_ReturnAddress()) - base; from == kSaysYes || from == kMenuItem) { ++menuQuits; ++checkpoint_slot::era; }
    if (!HoldTitle(self, argument, Title::Menu, "the menu")) originalTitle(self, argument);
}
}
void OwnLoadInstall(uintptr_t module) {
    if (attempted) return; attempted = true; base = module;
    const uint8_t code[] = {0x81, 0xEC, 0x9C, 0x02, 0x00, 0x00, 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0x24, 0x08, 0x00, 0x00, 0x00};
    uint8_t bytes[sizeof(code)]{};
    installed = Copy(base + kLoadByName, bytes, sizeof(bytes)) && !std::memcmp(bytes, code, sizeof(code)) &&
        HookFunction(reinterpret_cast<void*>(base + kLoadByName), reinterpret_cast<void*>(&LoadByName), reinterpret_cast<void**>(&original));
    // push -1; push <seh>; mov eax,fs:[0]; push eax; mov fs:[0],esp; push ecx; push esi (checkpoint_control.cpp checks the same).
    const uint8_t last[] = {0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x64, 0x89, 0x25, 0, 0, 0, 0, 0x51, 0x56}; uint8_t got[7 + sizeof(last)]{};
    lastInstalled = installed && Copy(base + kLoadLast, got, sizeof(got)) && got[0] == 0x6A && got[1] == 0xFF && got[2] == 0x68 && !std::memcmp(got + 7, last, sizeof(last)) &&
        HookFunction(reinterpret_cast<void*>(base + kLoadLast), reinterpret_cast<void*>(&LoadLast), reinterpret_cast<void**>(&originalLast));
    // The same entry; push ecx; push esi; push edi; mov esi,ecx; lea edi,[esi+1DC].
    const uint8_t title[] = {0x51, 0x56, 0x57, 0x8B, 0xF1, 0x8D, 0xBE, 0xDC, 0x01, 0x00, 0x00}; uint8_t seen[21 + sizeof(title)]{};
    titleInstalled = installed && Copy(base + kToTitle, seen, sizeof(seen)) && seen[0] == 0x6A && seen[1] == 0xFF && seen[2] == 0x68 && !std::memcmp(seen + 21, title, sizeof(title)) &&
        HookFunction(reinterpret_cast<void*>(base + kToTitle), reinterpret_cast<void*>(&ToTitle), reinterpret_cast<void**>(&originalTitle));
    AIMP_INFO("own load: load-by-name hook (38C910)=%d, load-the-last-save hook (3A8F60)=%d, to-the-title hook (393880)=%d", int(installed), int(lastInstalled), int(titleInstalled));
}
void OwnLoadPolicy(bool value) { hold = value && installed; }
void OwnLoadTitlePolicy(bool value) { holdTitle = value && titleInstalled; }
bool OwnLoadHeld(uint32_t* heldMs) { Lock l; if (heldMs) *heldMs = held ? GetTickCount() - since : 0; return held; }
uint32_t OwnLoadMenuQuits() { return menuQuits.load(); }
// A session on a mission save answers every read of a slot with its newest save (save_guard.h SessionBegin): there is no older one to be had.
int OwnLoadOlderSlot(int current) { return save_guard::SessionKept() ? -1 : checkpoint_slot::Older(current); }
bool OwnLoadTitleGiveUp(const char* why) {
    Lock l; if (!held || heldTitle != Title::Menu) return false;
    held = false; heldTitle = Title::No; reason = why; AIMP_WARN("own load: the main menu is not entered: %s; this player stays in its world", why); return true;
}
bool OwnLoadTitle() { Lock l; return held && heldTitle != Title::No; }
bool OwnLoadHoldCredits(void* levels, void (*go)(void*)) {
    if (!go || !HoldTitle(levels, 0, Title::Credits, "the end of the campaign")) return false;
    Lock l; creditsGo = go; return true;
}
void OwnLoadPhase() {
    Title kind; void* self; uint32_t argument; void (*go)(void*);
    { Lock l; kind = readyTitle; readyTitle = Title::No; self = readySelf; argument = readyFlag; go = creditsGo; }
    if (kind == Title::No) return;
    ours = true; if (kind == Title::Menu) originalTitle(self, argument); else go(self); ours = false;
    AIMP_INFO("own load: on the way to the title");
}
void OwnLoadPhaseLate() {
    { Lock l; if (readyTitle == Title::No || GetTickCount64() - readyAt < 1000) return; }
    AIMP_WARN("own load: no script pass comes for the way to the title; it is taken from here"); OwnLoadPhase();
}
bool OwnLoadGameOver() {
    uintptr_t world = 0, session = 0; uint32_t state = 0;
    return Copy(base ? base + 0x12F0C88 : 0, &world, 4) && Copy(world ? world + 0x48 : 0, &session, 4) && Copy(session ? session + 8 : 0, &state, 4) && state == 5;
}
bool OwnLoadRun(const char* why) {
    void* self; char wanted[128]; uint32_t argument; bool last;
    {   // Not from here: the menu's screens belong to the scripts' own thread (OwnLoadPhase), a frame later at most.
        Lock l; if (held && heldTitle != Title::No) {
            readyTitle = heldTitle; readySelf = manager; readyFlag = flag; readyAt = GetTickCount64(); held = false; heldTitle = Title::No; reason = why; ++runs;
            AIMP_INFO("own load: the way to the title is free (%s)", why); return true; } }
    { Lock l; if (!held) return false; held = false; last = heldLast; self = manager; std::memcpy(wanted, name, sizeof(wanted)); argument = flag; reason = why; }
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection); EnterCriticalSection(section);
    ours = true; if (last) originalLast(self, argument); else original(self, wanted, argument); ours = false;
    LeaveCriticalSection(section);
    // A restore from memory reads nothing: the new world alone shows it, and whoever waits for that world has a limit.
    const bool started = last || CheckpointRead().LoadInFlight(); { Lock l; runs += started; }
    AIMP_INFO("own load: %s runs now (%s), in flight=%d", wanted, why, int(started)); return started;
}
std::string OwnLoadJson() {
    Lock l; char out[300];
    std::snprintf(out, sizeof(out), "{\"installed\":%s,\"hold\":%s,\"held\":%s,\"holds\":%u,\"runs\":%u,\"reason\":\"%s\"}", installed ? "true" : "false",
        hold.load() ? "true" : "false", held ? "true" : "false", holds, runs, reason);
    return out;
}
}
