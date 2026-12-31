#include "game/grab_partner.h"
#include "core/config.h"
#include "core/crash_record.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp { namespace {
namespace gp = grab_partner;
constexpr uintptr_t kBegin = 0x25FB80, kTurn = 0x263A10, kEnd = 0x25E180, kCloseMotion = 0x375C80;
uintptr_t base = 0;
bool installed = false;
using BeginFn = bool(__thiscall*)(void*, const uint32_t*, int); BeginFn originalBegin = nullptr;
using PlainFn = void(__thiscall*)(void*); PlainFn originalTurn = nullptr, originalEnd = nullptr;
std::atomic<uint32_t> refused{0}, over{0}, ends{0}, nobody{0}, lose{0}, forced{0}, forcedLost{0};
uintptr_t losing = 0; uint32_t losingTurns = 0;

uint32_t& Word(void* self, unsigned at) { return *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(self) + at); }
uint8_t& Flags(void* self) { return static_cast<uint8_t*>(self)[8]; }
bool On() { return !(twin::Active() && !Config::Get().debugEngineGuards); }   // [debug] engine_guards = 0: retail, for the comparison run
bool Read(uint32_t at, uint32_t& out) { __try { out = *reinterpret_cast<const uint32_t*>(uintptr_t(at)); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool HasVictim(void* self) {
    const gp::Action a{uint32_t(Word(self, 0) - base), Word(self, 0x44), Word(self, 0x48), Flags(self)};
    gp::Body b; uint32_t vt = 0;
    if (a.victim && Read(a.victim, vt) && Read(a.victim + 0x50, b.id)) b.vtableRva = uint32_t(vt - base);
    return gp::Has(a, b);
}
void Say(const char* what, void* self, uint32_t n) {
    crash_record::Note("a grab without its victim", uint32_t(uintptr_t(self)), Word(self, 4));
    if (n <= 20 || n % 100 == 0) AIMP_WARN("grab: %s (action %06X of body %08X); it is over (%u so far)", what, unsigned(Word(self, 0) - base), Word(self, 4), n);
}

// 25FB80 (thiscall action, key, clip; ret 8), from the begins of the attacks 270E50, 2691D0, 26FFF0 and the Alien's 26BDE0.
bool __fastcall Begin(void* self, void*, const uint32_t* key, int clip) {
    uint32_t other[2];
    if (nobody.load(std::memory_order_relaxed) && Word(self, 0) == uint32_t(base + gp::kGrabVt)) {   // twin: as if the victim had just gone
        --nobody; ++forced; other[0] = key[0] ^ 0x5A5A5A5Au; other[1] = key[1] ^ 0xA5A5A5A5u; key = other;
        AIMP_INFO("twin: this grab of a Joe finds nobody");
    }
    const bool begun = originalBegin(self, key, clip);
    if (begun || Word(self, 0x44) || !On()) return begun;
    gp::Action a{uint32_t(Word(self, 0) - base), 0, 0, Flags(self)};
    if (gp::RefuseBegin(begun, a)) { Flags(self) = a.flags; Say("the one it was meant for is gone", self, ++refused); }
    return begun;
}
// 263A10, the turn of a Joe's grab.
void __fastcall Turn(void* self, void*) {
    if (lose.load(std::memory_order_relaxed) && Word(self, 0x44)) {                 // twin: as if the victim's body had been given to somebody else
        if (losing != uintptr_t(self)) { losing = uintptr_t(self); losingTurns = 0; }
        // While it closes in (+B8 = 0) 24ED10 compares the ids on every turn; later the body is only read.
        if (++losingTurns == 3) { --lose; ++forcedLost; losing = 0; Word(self, 0x48) ^= 0x40000000u; AIMP_INFO("twin: this grab of a Joe loses its victim"); }
    }
    if (On() && !HasVictim(self)) {
        // As at 263BF2: the pair's motion is closed, the action is over. A refused begin has done the first already; it does nothing twice (its byte +5).
        const auto n = ++over; reinterpret_cast<PlainFn>(base + kCloseMotion)(static_cast<uint8_t*>(self) + 0x64); Flags(self) |= gp::kOver;
        if (Flags(self) != (Flags(self) | gp::kRefused)) Say("its victim is gone in the middle of it", self, n);
        return;
    }
    originalTurn(self);
}
// 25E180, its destructor.
void __fastcall End(void* self, void*) {
    if (On() && !HasVictim(self)) { Word(self, 0x44) = Word(self, 4); ++ends; }
    originalEnd(self);
}
bool Same(uintptr_t rva, const uint8_t* want, size_t n) {
    __try { return !std::memcmp(reinterpret_cast<const void*>(base + rva), want, n); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}

void GrabPartnerInstall() {
    static bool tried = false; if (tried) return; tried = true;
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 25FB80 push ebp; mov ebp,[esp+8]; push esi; mov esi,ecx; and byte [esi+8],F9; or word [esi+30],4. 25FC72 or byte [esi+8],46.
    // 263A10, 25E180 push ebp; mov ebp,esp; and esp,-10. 263A3B mov ecx,[esi+44]; mov edx,[ecx]. 263BF2 lea ecx,[esi+64]; call 375C80; or byte [esi+8],6.
    // 25E30B mov eax,[esi+44]; mov [eax+299],bl. 375C80 push esi; mov esi,ecx; cmp byte [esi+5],0.
    const uint8_t begin[] = {0x55, 0x8B, 0x6C, 0x24, 0x08, 0x56, 0x8B, 0xF1, 0x80, 0x66, 0x08, 0xF9, 0x66, 0x83, 0x4E, 0x30, 0x04};
    const uint8_t refuse[] = {0x80, 0x4E, 0x08, 0x46}, frame[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0}, use[] = {0x8B, 0x4E, 0x44, 0x8B, 0x11};
    const uint8_t last[] = {0x8D, 0x4E, 0x64, 0xE8, 0x86, 0x20, 0x11, 0x00, 0x80, 0x4E, 0x08, 0x06}, clear[] = {0x8B, 0x46, 0x44, 0x88, 0x98, 0x99, 0x02, 0, 0};
    const uint8_t close[] = {0x56, 0x8B, 0xF1, 0x80, 0x7E, 0x05, 0x00};
    const uint32_t turn = uint32_t(base + kTurn);
    if (!Same(kBegin, begin, sizeof(begin)) || !Same(0x25FC72, refuse, sizeof(refuse)) || !Same(kTurn, frame, sizeof(frame)) || !Same(kEnd, frame, sizeof(frame)) ||
        !Same(0x263A3B, use, sizeof(use)) || !Same(0x263BF2, last, sizeof(last)) || !Same(0x25E30B, clear, sizeof(clear)) || !Same(kCloseMotion, close, sizeof(close)) ||
        !Same(gp::kGrabVt + 0x20, reinterpret_cast<const uint8_t*>(&turn), 4)) {
        AIMP_WARN("grab: a Joe's grab is not the code that was expected; one whose victim is gone ends the game, as in retail"); return; }
    const FunctionHook hooks[] = {{reinterpret_cast<void*>(base + kBegin), reinterpret_cast<void*>(&Begin), reinterpret_cast<void**>(&originalBegin)},
        {reinterpret_cast<void*>(base + kTurn), reinterpret_cast<void*>(&Turn), reinterpret_cast<void**>(&originalTurn)},
        {reinterpret_cast<void*>(base + kEnd), reinterpret_cast<void*>(&End), reinterpret_cast<void**>(&originalEnd)}};
    installed = HookFunctionBatch(hooks, 3);
    if (installed) AIMP_INFO("grab: a Joe's grab whose victim is gone ends (25FB80, 263A10, 25E180)");
    else AIMP_WARN("grab: the hooks failed; a Joe's grab whose victim is gone ends the game, as in retail");
}
std::string GrabPartnerJson() {
    char out[200];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"installed\":%s,\"refused\":%u,\"over\":%u,\"ends\":%u,\"forced\":%u,\"forcedLost\":%u,\"waiting\":%u}",
        installed ? "true" : "false", refused.load(), over.load(), ends.load(), forced.load(), forcedLost.load(), nobody.load() + lose.load());
    return out;
}
const char* GrabPartnerTwinCommand(const std::string& command) {
    if (!installed) return "grab_partner_unavailable";
    const int n = std::atoi(command.c_str() + command.rfind(':') + 1);
    if (n < 0 || n > 100) return "grab_partner_refused";
    if (command.rfind("twin-grab-nobody:", 0) == 0) { nobody = uint32_t(n); return "grab_nobody_set"; }
    lose = uint32_t(n); return "grab_lost_set";
}
}