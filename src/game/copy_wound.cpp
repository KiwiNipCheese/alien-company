#include "game/copy_wound.h"
#include "core/config.h"
#include "core/log.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace cw = copy_wound;
constexpr unsigned kMost = 12, kMeshes = 512;
struct Mesh { uintptr_t at = 0; const char* part = nullptr; };
struct State { uintptr_t body = 0, model = 0, list = 0; uint32_t count = 0; Mesh meshes[kMost]{}; unsigned found = 0; } state;   // script section
std::atomic<uint32_t> found{0}, drawn{0}, hides{0}, faults{0}, meshCount{0};
std::atomic<int> lever{-1};
bool Copy(uintptr_t at, void* out, size_t size) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), size); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
bool Natives(uintptr_t base) {
    static int good = -1; if (good >= 0) return good != 0;
    const uint8_t model[] = {0x6A, 0xFF, 0x68}, byName[] = {0x83, 0xEC, 0x08, 0x53, 0x55, 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0xCD, 0x03, 0, 0, 0}, flags[] = {0x8B, 0x41, 0x30, 0x50, 0xE8}; uint8_t got[sizeof(byName)]{};
    good = Copy(base + 0x298B00, got, sizeof(model)) && !std::memcmp(got, model, sizeof(model)) && Copy(base + 0x298FC0, got, sizeof(byName)) && !std::memcmp(got, byName, sizeof(byName)) &&
        Copy(base + 0x298E60, got, sizeof(byName)) && !std::memcmp(got, byName, sizeof(byName)) && Copy(base + 0x5B01A0, got, sizeof(flags)) && !std::memcmp(got, flags, sizeof(flags));
    if (!good) AIMP_WARN("copy wound: 298B00/298E60/298FC0/5B01A0 are not as expected; the partner keeps the parts of its model as they are");
    return good != 0;
}
// 298B00: the body's drawn model (+C8 -> +54 meshes, +10C the list); nothing while it is still loading.
uintptr_t Model(uintptr_t base, uintptr_t body) {
    using Fn = uintptr_t(__thiscall*)(void*); __try { return reinterpret_cast<Fn>(base + 0x298B00)(reinterpret_cast<void*>(body + 0x3F0)); } __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; return 0; } }
// 5B01A0: a mesh's flags; -1 for a list that has changed under us.
int Shown(uintptr_t base, uintptr_t mesh) {
    using Fn = uint8_t*(__thiscall*)(void*); __try { return reinterpret_cast<Fn>(base + 0x5B01A0)(reinterpret_cast<void*>(mesh))[7] & cw::kDrawn; } __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; return -1; } }
void Set(uintptr_t base, uintptr_t body, const char* part, bool show) {
    using Hide = void(__thiscall*)(void*, const char*); using Show = void(__thiscall*)(void*, uint32_t, const char*); auto* model = reinterpret_cast<void*>(body + 0x3F0);
    __try { if (show) reinterpret_cast<Show>(base + 0x298E60)(model, 1, part); else reinterpret_cast<Hide>(base + 0x298FC0)(model, part); } __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; } }
void Find(uintptr_t body, uintptr_t model, uintptr_t list, uint32_t count) {
    state = {}; state.body = body; state.model = model; state.list = list; state.count = count;
    for (uint32_t i = 0; i < count && state.found < kMost; ++i) {
        const uintptr_t mesh = Word(list + i * 4); char name[48]{};
        if (!mesh || !Copy(Word(Word(Word(mesh + 0x38)) + 8), name, sizeof(name) - 1)) continue;
        if (const char* part = cw::Part(name)) state.meshes[state.found++] = {mesh, part};
    }
    found = state.found; meshCount = count;
    AIMP_INFO("copy wound: %u of the %u meshes of the partner's body are wounds of the story%s", state.found, count, state.found ? "; taken off" : "");
}
}
void CopyWoundPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base) return;
    const int asked = lever.load(); const bool clean = asked < 0 ? Config::Get().remoteClean : asked != 0;
    if (!clean && asked < 0) return;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
    FullPlayerNativeContext c;
    // A copy that lies dead is still seen. The player's own first-person parts (a level without a body for the partner) have none of these names.
    if (Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager) && FullPlayerCopyContext(c, false) && c.body && Word(c.body) == base + 0xEF5D80 && c.generation == CharacterSpawnGeneration() && Natives(base)) {
        const uintptr_t model = faults.load() < 8 ? Model(base, c.body) : 0, list = Word(model + 0x10C); const uint32_t count = model ? Word(Word(model + 0xC8) + 0x54) : 0;
        if (model && list && count && count <= kMeshes) {
            if (state.body != c.body || state.model != model || state.list != list || state.count != count) Find(c.body, model, list, count);
            unsigned shown = 0;
            for (unsigned i = 0; i < state.found; ++i) {
                const int now = Shown(base, state.meshes[i].at); if (now < 0) { state = {}; break; }
                if ((now != 0) == clean) { Set(base, c.body, state.meshes[i].part, !clean); if (clean) ++hides; }
                if (Shown(base, state.meshes[i].at) > 0) ++shown;
            }
            drawn = shown;
        }
    } else if (state.body) { state = {}; found = drawn = meshCount = 0; }
    LeaveCriticalSection(section);
}
const char* CopyWoundTwinCommand(const std::string& command) {
    if (command != "twin-wound:0" && command != "twin-wound:1") return "bad_wound_command";
    lever = command.back() - '0'; return lever.load() ? "wound_off" : "wound_drawn";
}
std::string CopyWoundJson() {
    char b[192]; _snprintf_s(b, sizeof(b), _TRUNCATE, "{\"enabled\":%s,\"meshes\":%u,\"wounds\":%u,\"drawn\":%u,\"hides\":%u,\"faults\":%u}", Config::Get().remoteClean ? "true" : "false",
        meshCount.load(), found.load(), drawn.load(), hides.load(), faults.load());
    return b;
}
}