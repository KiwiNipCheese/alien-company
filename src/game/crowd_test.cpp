#include "game/crowd_test.h"
#include "game/active_level.h"
#include "game/character_spawn.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_position_native.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace aimp::crowd_test { namespace {
bool Read(uintptr_t at, uint32_t* out) { __try { *out = *reinterpret_cast<const uint32_t*>(at); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; if (at) Read(at, &v); return v; }
float Real(uintptr_t at) { const uint32_t v = Word(at); float f; std::memcpy(&f, &v, 4); return std::isfinite(f) ? f : 0; }
uintptr_t Image() { static const auto image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); return image; }
uintptr_t Row(unsigned i) { return Word(Image() + 0x1307A48 + i * 0xB0); }
uintptr_t Body(uint32_t leaf, uint32_t parent) {
    for (unsigned i = 0; i < 18; ++i) { const auto b = Row(i); if (b && Word(b + 0x54) == leaf && Word(b + 0x58) == parent) return b; }
    return 0; }
struct Member { uint32_t leaf = 0, parent = 0, generation = 0; float at[3]{}; bool came = false, gone = false; };
std::vector<Member> members; unsigned toAsk = 0, toRemove = 0; const char* last = "";      // under `lock`
std::atomic<bool> any{false};
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
}
bool Place(uint32_t leaf, uint32_t parent, float (&at)[3]) {
    if (!any.load(std::memory_order_relaxed)) return false;
    Lock l; for (auto& m : members) if (m.leaf == leaf && m.parent == parent && !m.gone && m.generation == CharacterSpawnGeneration()) { std::memcpy(at, m.at, 12); return true; }
    return false; }
void Phase(void* manager, void* entityAssign, void* triggerAssign, void* callback) {
    if (!any.load(std::memory_order_relaxed)) return;
    const auto world = CharacterSpawnGeneration(); unsigned ask, remove;
    { Lock l; ask = toAsk; remove = toRemove; for (auto& m : members) if (m.generation == world && !m.gone && !m.came) m.came = Body(m.leaf, m.parent) != 0; }
    const uintptr_t me = npc_position_native::NativePlayer(Image(), Read);
    if ((!ask && !remove) || !world || !me) return;
    if (ask) {
        const float x = Real(me + 0x70), y = Real(me + 0x74), z = Real(me + 0x78);
        unsigned place = 0; { Lock l; for (const auto& m : members) place += m.generation == world; }
        for (const auto& c : active_level::Manifest().characters) {
            if (!ask) break;
            if (c.species != level_manifest::Species::Android || Body(c.leaf, c.pair)) continue;
            bool known = false; { Lock l; for (const auto& m : members) known = known || (m.leaf == c.leaf && m.parent == c.pair && m.generation == world && !m.gone); }
            if (known) continue;
            Member m; m.leaf = c.leaf; m.parent = c.pair; m.generation = world;
            const float a = float(place % 8) * 0.7853982f + (place / 8) * 0.39f, r = 1.5f + 0.8f * (place / 8);
            m.at[0] = x + r * std::sin(a); m.at[1] = y; m.at[2] = z + r * std::cos(a); ++place;
            { Lock l; members.push_back(m); }
            if (!NpcLifecycleNativeRequestSpawn(1, c.leaf, c.pair)) { Lock l; members.pop_back(); last = "spawn_request_refused"; break; }
            --ask;
        }
        Lock l; last = ask ? "no_more_androids_here" : "asked"; toAsk = 0;
    } else {
        Member m; { Lock l; for (auto& x : members) if (x.generation == world && !x.gone && x.came) m = x; }
        if (!m.leaf) { Lock l; toRemove = 0; last = "nobody_to_remove"; return; }
        const char* why = NpcLifecycleNativeDespawnOwn(manager, reinterpret_cast<NpcLifecycleAssign>(entityAssign), reinterpret_cast<NpcLifecycleAssign>(triggerAssign), reinterpret_cast<NpcLifecycleCallback>(callback), m.leaf, m.parent);
        Lock l; last = why ? why : "removed";
        if (!why) { for (auto& x : members) if (x.leaf == m.leaf && x.parent == m.parent && x.generation == world) x.gone = true; --toRemove; }
    }
}
const char* Command(const std::string& c) {
    const auto number = [&](size_t at) { return unsigned(std::atoi(c.c_str() + at)); }; any = true;
    if (c.rfind("twin-crowd-remove:", 0) == 0) { Lock l; toRemove = number(18); return "crowd_removing"; }
    if (c.rfind("twin-crowd:", 0) == 0) { Lock l; toAsk = number(11); return "crowd_asked"; }
    return "unknown_crowd_command";
}
std::string Json() {
    if (!any.load()) return "null";
    const auto i = Image(); const auto mgr = Word(Word(i + 0x12F0C88) + 8); char b[260]; std::string list; unsigned asked, came = 0, gone = 0, there = 0; const char* say;
    { Lock l; asked = unsigned(members.size()); say = last; for (const auto& m : members) { came += m.came; gone += m.gone; } }
    for (unsigned k = 0; k < 18; ++k) if (const auto body = Row(k)) {
        std::snprintf(b, sizeof(b), "%s{\"id\":%u,\"pair\":\"%08X:%08X\",\"health\":%u,\"at\":[%.2f,%.2f,%.2f]}", there++ ? "," : "", Word(body + 0x50), Word(body + 0x54), Word(body + 0x58), Word(body + 0x33C) & 0xFFFF, Real(body + 0x70), Real(body + 0x74), Real(body + 0x78)); list += b; }
    std::snprintf(b, sizeof(b), "{\"asked\":%u,\"came\":%u,\"gone\":%u,\"last\":\"%s\",\"bodies\":%u,\"poolFree\":%d,\"living\":%u,\"dead\":%u,\"coming\":%u,\"rows\":[", asked, came, gone, say, there, int(Word(i + 0x12F3358) - Word(i + 0x12F3354)), Word(mgr + 0xD4), Word(mgr + 0x124), Word(mgr + 0x174));
    return b + list + "],\"spawns\":" + NpcLifecycleNativeSpawnJson() + "}";
}
}
