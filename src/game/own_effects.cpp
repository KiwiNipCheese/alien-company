#include "game/own_effects.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/copy_camera_gate.h"
#include "game/full_player_copy.h"
#include "game/lift_policy.h"
#include "game/private_hiding_graph.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
namespace aimp { namespace {
namespace oe = own_effects;
constexpr uintptr_t kLookup = 0x293B0, kWell = 0x390A60, kShake[2] = {0x1A270, 0x1A340};
uintptr_t image = 0;
bool attempted = false, lookup = false, well = false, lifts = false;
void* lookupOriginal = nullptr;
// The FollowBehavior of nobody: 2DD50 and 2B270 write into it (up to +26A) and read what they wrote; +34 (its camera) stays 0, no camera has it in its list.
alignas(16) uint8_t nobody[0x400]{};
std::atomic<uint32_t> asked[oe::kSiteCount]{}, dropped[oe::kSiteCount]{}, signals[13]{}, signalsDropped[13]{}, unknown[13]{};
std::atomic<uint32_t> shakes{0}, shakesDropped{0}, wellSkipped{0}, wellCopy{0}, lastUnknown{0}, liftShakes{0}, liftDropped{0};
std::atomic<int> forced{-1};           // the test lever
bool On() { const int f = forced.load(std::memory_order_relaxed); return f < 0 ? Config::Get().ownershipOwnEffects : f != 0; }
uint32_t Word(uintptr_t at) {
    uint32_t v = 0;
    __try { v = *reinterpret_cast<const uint32_t*>(at); } __except (EXCEPTION_EXECUTE_HANDLER) { v = 0; }
    return v;
}
bool Same(uintptr_t rva, const uint8_t* bytes, size_t n) {
    __try { return !std::memcmp(reinterpret_cast<const void*>(image + rva), bytes, n); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// pushfd + pushad: edi 0, esi 4, ebp 8, esp 12, ebx 16, edx 20, ecx 24, eax 28, flags 32, return address 36, then the arguments.
// 0: the original answers. 1: none. Else the answer.
uint32_t __cdecl Answer(const uint32_t* frame) {
    const int site = oe::SiteOf(uint32_t(frame[9] - image));
    if (site < 0) return 0;
    FullPlayerNativeContext c;
    if (!FullPlayerCopyContext(c, false) || c.base != image || !copy_camera::AskedByCopy(c.body, frame[1], Word)) return 0;
    if (++asked[site] == 1)
        AIMP_INFO("own effects: the partner's action (%s) asked for this machine's camera: %s; first of this kind", oe::kSites[site].what,
                  On() ? "kept away" : "LET THROUGH ([ownership] own_effects=0)");
    if (!On()) return 0;
    ++dropped[site];
    return oe::kSites[site].ask == oe::Ask::Shake ? 1u : uint32_t(reinterpret_cast<uintptr_t>(nobody));
}
__declspec(naked) void Lookup() {
    __asm {
        pushfd
        pushad
        mov eax, esp
        push eax
        call Answer
        add esp, 4
        mov [esp + 28], eax
        test eax, eax
        jnz answered
        popad
        popfd
        jmp lookupOriginal
    answered:
        popad
        popfd
        cmp eax, 1
        jne given
        xor eax, eax
    given:
        ret 8
    }
}
using WellFn = void(__thiscall*)(void*);
WellFn wellOriginal = nullptr;
void __fastcall Well(void* component, void*) {
    FullPlayerNativeContext c;
    if (component && FullPlayerCopyContext(c, false) && c.base == image && c.body && Word(reinterpret_cast<uintptr_t>(component) + 0x24) == c.body) {
        ++wellCopy;
        if (On()) { ++wellSkipped; return; }
    }
    wellOriginal(component);
}
bool InCar(uintptr_t body) {
    float at[3]{};
    __try { std::memcpy(at, reinterpret_cast<const void*>(body + 0x70), 12); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    const auto& t = lift_policy::T();
    for (unsigned l = 0; l < t.count; ++l) for (unsigned f = 0; f < 2; ++f) if (lift_policy::InBox(t.lifts[l].floors[f], at, lift_policy::kCarMarginM)) return true;
    return false;
}
using ShakeFn = bool(__thiscall*)(void*, void*, void*);
ShakeFn shakeOriginal[2]{};
template<unsigned Which> bool __fastcall LiftShake(void* self, void*, void* a, void* b) {
    const uintptr_t entity = reinterpret_cast<uintptr_t>(self) - 0x20;
    const uint32_t leaf = Word(entity + 0xC);
    if (oe::LiftShake(leaf)) {
        FullPlayerNativeContext c;
        if (FullPlayerCopyContext(c, false) && c.base == image && c.body && c.local && oe::DropsLiftShake(leaf, InCar(c.local), InCar(c.body))) {
            if (++liftShakes == 1) AIMP_INFO("own effects: the partner's lift shakes this machine's camera: %s; first time", On() ? "kept away" : "LET THROUGH ([ownership] own_effects=0)");
            if (On()) { ++liftDropped; return true; }
        }
    }
    else if (private_hiding_graph::AnyRetained(entity)) {        // the partner's weapon
        ++shakes;
        if (On()) { ++shakesDropped; return true; }
    }
    return shakeOriginal[Which](self, a, b);
}
void Row(std::string& out, const char* name, uint32_t a, uint32_t b, bool& first) {
    char row[96];
    _snprintf_s(row, sizeof(row), _TRUNCATE, "%s\"%s\":[%u,%u]", first ? "" : ",", name, a, b);
    out += row; first = false;
}
}

bool OwnEffectsDropSignal(const uint32_t* frame) {
    const uint32_t what = frame[10];
    if (what >= 13) return false;
    FullPlayerNativeContext c;
    if (!FullPlayerCopyContext(c, false) || !c.body) return false;       // alone: nobody else's
    const uint32_t at[3] = {frame[1], frame[0], frame[4]};
    const auto whose = oe::WhoseSignal(c.local, c.body, at, Word);
    if (whose == oe::Whose::Nobody) { ++unknown[what]; lastUnknown = uint32_t(frame[9] - image); return false; }
    if (whose != oe::Whose::Copy) return false;
    if (++signals[what] == 1)
        AIMP_INFO("own effects: the partner's %s (returns to %08X) asked for this machine's screen effect: %s; first of this kind", oe::SignalName(what),
                  uint32_t(frame[9] - image), On() ? "kept away" : "LET THROUGH ([ownership] own_effects=0)");
    if (!On()) return false;
    ++signalsDropped[what];
    return true;
}
bool OwnEffectsDropShake(const char* type) {
    if (!type || std::strcmp(type, "CameraShake")) return false;
    ++shakes;
    if (!On()) return false;
    ++shakesDropped;
    return true;
}
void OwnEffectsInstall(uintptr_t base) {
    if (attempted) return;
    attempted = true; image = base;
    const uint8_t find[] = {0x8B, 0x44, 0x24, 0x04, 0x53, 0x56, 0x57, 0x8B, 0xF1, 0x85, 0xC0, 0x74, 0x47};
    const uint8_t health[] = {0x53, 0x56, 0x8B, 0xF1, 0x0F, 0xB7, 0x46, 0x1E, 0x57, 0x8B, 0x7E, 0x24};
    if (Same(kLookup, find, sizeof(find)))
        lookup = HookFunction(reinterpret_cast<void*>(base + kLookup), reinterpret_cast<void*>(&Lookup), &lookupOriginal);
    if (Same(kWell, health, sizeof(health)))
        well = HookFunction(reinterpret_cast<void*>(base + kWell), reinterpret_cast<void*>(&Well), reinterpret_cast<void**>(&wellOriginal));
    const uint8_t trigger[] = {0x83, 0xEC, 0x0C, 0x53, 0x8B, 0x5C, 0x24, 0x14, 0x8B, 0x03, 0x57, 0x8B, 0xF9, 0x85};
    const uint8_t start[] = {0x56, 0x8B, 0xF1, 0x83, 0x7E, 0xF4, 0x00, 0x74, 0x2C, 0x8B, 0x44, 0x24, 0x08, 0x50};
    if (Same(kShake[0], trigger, sizeof(trigger)) && Same(kShake[1], start, sizeof(start)))
        lifts = HookFunction(reinterpret_cast<void*>(base + kShake[0]), reinterpret_cast<void*>(&LiftShake<0>), reinterpret_cast<void**>(&shakeOriginal[0])) &&
                HookFunction(reinterpret_cast<void*>(base + kShake[1]), reinterpret_cast<void*>(&LiftShake<1>), reinterpret_cast<void**>(&shakeOriginal[1]));
    if (!lifts) AIMP_WARN("own effects: native signature mismatch at 1A270/1A340; the partner's lift can shake this camera");
    if (!lookup || !well) AIMP_WARN("own effects: native signature mismatch (camera 293B0=%d, health 390A60=%d); the partner's falls and blows can move this view", lookup, well);
    else AIMP_INFO("own effects: camera 293B0 and health 390A60 installed; own_effects=%d", int(On()));
}
const char* OwnEffectsTwinCommand(const std::string& command) {
    if (!twin::Active()) return "twin_only";
    const auto what = command.substr(command.find(':') + 1);
    if (what != "0" && what != "1" && what != "ini") return "own_effects_bad_argument";
    forced = what == "ini" ? -1 : what == "1" ? 1 : 0;
    AIMP_INFO("own effects: twin: %s", On() ? "on" : "OFF");
    return "own_effects_set";
}
std::string OwnEffectsJson() {
    char head[260];
    _snprintf_s(head, sizeof(head), _TRUNCATE, "{\"installed\":%s,\"on\":%s,\"shakes\":[%u,%u],\"lift\":[%u,%u],\"well\":[%u,%u],\"lastUnknown\":\"%06X\",\"view\":{", lookup && well ? "true" : "false",
                On() ? "true" : "false", shakes.load(), shakesDropped.load(), liftShakes.load(), liftDropped.load(), wellCopy.load(), wellSkipped.load(), lastUnknown.load());
    std::string out = head; bool first = true;
    for (unsigned i = 0; i < oe::kSiteCount; ++i) Row(out, oe::kSites[i].what, asked[i], dropped[i], first);
    out += "},\"signals\":{"; first = true;
    for (unsigned i = 0; i < 13; ++i) if (signals[i]) Row(out, oe::SignalName(i), signals[i], signalsDropped[i], first);
    out += "},\"unknown\":{"; first = true;
    for (unsigned i = 0; i < 13; ++i) if (unknown[i]) Row(out, oe::SignalName(i), unknown[i], 0, first);
    return out + "}}";
}
}
