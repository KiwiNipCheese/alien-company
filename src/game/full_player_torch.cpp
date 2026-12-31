// The other player's flashlight on its native copy (full_player_torch.h).
#include "game/full_player_torch.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/copy_overlap.h"
#include "game/copy_smooth.h"
#include "game/copy_visor.h"
#include "game/helmet_lamp.h"
#include "game/level_scripts.h"
#include "game/private_hiding_graph.h"
#include "game/script_lock_guard.h"
#include "game/character_spawn.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {
// Retail RVAs (preferred VA = RVA + 00400000).
constexpr uintptr_t kCharacterVtable = 0xEF5D80;
constexpr uintptr_t kCathodeSection = 0x134EF48;
constexpr uintptr_t kGameFlags = 0x12F194C;     // [..]+4 & 179FF: 3ABFB0/3C9FB0 skip torch work
constexpr uintptr_t kSetTransform = 0x4BC500;   // cdecl(handle*, const float[12]): 3ABFB0's last call
constexpr uint32_t kTorch = 0x2BA;              // body: torch level (1AC390, 203DD0, 3C9EB0)
constexpr uint32_t kController = 0x1100;        // body: weapon controller (+1528 = body)
constexpr uint32_t kLight = 0x156C;             // controller: Player_Torch_Light handle (39DE70)
constexpr uint32_t kLit = 0x1574;               // controller: TorchOn 3C3700 sets, TorchOff 3C3840 clears
// The light sits a little in front of and below the eyes, outside the copy's
// head mesh (a spot light inside the head is shadowed by it).
constexpr float kForward = 0.30f, kDrop = 0.15f;

uintptr_t base = 0;
SRWLOCK lock = SRWLOCK_INIT;

struct Side {
    uintptr_t body = 0, controller = 0, light = 0, medipen = 0;   // medipen: controller+1570 (39DE70 param_3[1])
    uint8_t torch = 0, lit = 0, drawn = 0;
    uint32_t slot = 0;   // controller+150C selected slot, +1510 drawn (full_player_equipment.cpp)
    bool read = false;
};
struct State {
    uint32_t passes = 0, skippedFlags = 0, writes = 0, ons = 0, offs = 0, placed = 0, placeFaults = 0, noLight = 0;
    uint32_t litChanges = 0;
    bool active = false, fresh = false, aimValid = false, helmet = false;
    uint8_t wanted = 0, lastWanted = 0;
    const char* reason = "no_copy";
    Side copy, local;
    float placedPos[3]{}, placedFwd[3]{};
    FullPlayerAimState aim{};
} state;

bool Copy(uintptr_t at, void* out, size_t n) {
    if (!at) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : 0; }

void ReadSide(uintptr_t body, Side& side) {
    side = {};
    side.body = body;
    if (!body || Word(body) != base + kCharacterVtable) return;
    side.torch = Byte(body + kTorch);
    side.controller = Word(body + kController);
    if (!side.controller || Word(side.controller + 0x1528) != body) { side.controller = 0; return; }
    side.light = Word(side.controller + kLight);
    side.medipen = Word(side.controller + 0x1570);
    side.lit = Byte(side.controller + kLit);
    side.slot = Word(side.controller + 0x150C);
    side.drawn = Byte(side.controller + 0x1510);
    side.read = true;
}

// 3x4 the way 3ABFB0 builds it: a D3D row-vector matrix Rx(pitch)*Ry(yaw)
// (rows = images of the basis, translation in row 3), transposed by 62EBE0.
// Column 2 is the light's forward (+Z), column 3 its position. (4C2900, the
// hiding code's transform read, returns identity for a Player_Torch_Light, the
// local player's natively placed one included: no readback is possible there.)
bool Build(const float eye[3], const float dir[3], float m[12], float pos[3], float fwd[3], bool there = false) {
    float f[3] = {dir[0], dir[1], dir[2]};
    const float n = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (!(n > 0.5f) || !std::isfinite(n)) return false;
    for (float& v : f) v /= n;
    float r[3] = {f[2], 0.f, -f[0]};
    const float rn = std::sqrt(r[0] * r[0] + r[2] * r[2]);
    if (rn < 1e-4f) { r[0] = 1.f; r[2] = 0.f; } else { r[0] /= rn; r[2] /= rn; }
    const float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    for (unsigned i = 0; i < 3; ++i) {
        pos[i] = there ? eye[i] : eye[i] + f[i] * kForward - (i == 1 ? kDrop : 0.f);
        fwd[i] = f[i];
        m[4 * i + 0] = r[i]; m[4 * i + 1] = u[i]; m[4 * i + 2] = f[i]; m[4 * i + 3] = pos[i];
    }
    for (unsigned i = 0; i < 3; ++i) if (!std::isfinite(pos[i]) || std::fabs(pos[i]) > 100000.f) return false;
    return true;
}

// The copy's light: a private instance (private_hiding_graph lease, owned by the
// local player like the copy's identity, so it retires after the copy is gone) of
// Required_Assets\Helmets\Alien_Lights (3F7F35C7): three LightReference spots and
// nothing else (no script, no model, no VariableThePlayer). Its spots are lit from
// the instant they exist (the host's view went
// from mean luma 15.5 to 59 when it was created) and ignore light_switch_on/off sent
// through vt+10C (12 calls, no change). So the switch is the placement: the torch
// spot sits at the copy's eye while the partner's torch is on and is parked far
// below the level otherwise; the other two spots are parked for good. The torch is
// spot 2 (warm 255/235/211, intensity 1, 90 degree cone, 10 m): spot 1 (blue,
// intensity 10) lit the whole room.
constexpr uint32_t kLightComposite = 0x3F7F35C7;
constexpr uint32_t kLightIds[3] = {0x6497AEA0u, 0x73DBD83Cu, 0x34ACF879u};
constexpr unsigned kTorchSpot = 1;
// Parked 200 m straight below the copy: far beyond the spots' 10 m reach, but still
// a plausible world position (no far-off-level coordinates for the renderer).
constexpr float kParkDepth = 200.f;
// The light is created only once the session's gameplay is admitted (the copy's
// equipment, health and identity are complete) and that has held this long.
constexpr uint32_t kAdmittedSettleMs = 1000;
float parked[12] = {1, 0, 0, 0, 0, 1, 0, -kParkDepth, 0, 0, 1, 0};
void Park(const float root[3]) { parked[3] = root[0]; parked[7] = root[1] - kParkDepth; parked[11] = root[2]; }
uint32_t admittedSince = 0;
enum class Graph : uint8_t { Idle, Ready, Retiring, Retired, Failed };
const char* GraphName(Graph g) {
    switch (g) { case Graph::Idle: return "idle"; case Graph::Ready: return "ready"; case Graph::Retiring: return "retiring";
    case Graph::Retired: return "retired"; default: return "failed"; }
}
struct Light {
    private_hiding_graph::Lease lease;
    uintptr_t handles[3]{};
    uintptr_t copyBody = 0;
    uintptr_t root[3]{}; unsigned depth[3]{};      // where each spot hangs in the level: what its chain of parents ends in, and how long it is
    uint32_t generation = 0, created = 0, retired = 0, methods = 0, methodFaults = 0, adrift = 0;
    Graph state = Graph::Idle;
    int8_t on = -1;          // last switch sent to spot 1
    bool released = false;
    const char* reason = "not_created";
} light;

bool ReadWord(uintptr_t at, uint32_t* out) { return at && Copy(at, out, 4); }
using Assign = void*(__thiscall*)(void*, const void*);
void Release(uintptr_t& h) { if (!h) return; const uintptr_t zero = 0; reinterpret_cast<Assign>(base + 0x673C0)(&h, &zero); }
uintptr_t Entity(uintptr_t handle) { return handle ? Word(handle + 12) : 0; }
bool Child(uintptr_t parent, uint32_t id, uintptr_t& out) {
    Release(out);
    using Find = uintptr_t*(__thiscall*)(void*, uintptr_t*, const uint32_t*);
    if (!parent || Word(Entity(parent)) != base + 0xFE1D2C) return false;
    reinterpret_cast<Find>(base + 0x561EF0)(reinterpret_cast<void*>(Entity(parent)), &out, &id);
    return out && Entity(out) && Word(Entity(out) + 12) == id && Word(Entity(out) + 8) == parent;
}
// Up the parents (entity +8, a handle; its +C is the entity) to the one that has none. 0: a parent without a body on the way.
uintptr_t Top(uintptr_t handle, unsigned& depth) {
    auto e = Entity(handle);
    for (depth = 0; e && depth < 32; ++depth) { const auto parent = Word(e + 8); if (!parent) return e; e = Entity(parent); }
    return 0; }
// Setting a place asks every parent for its own. While a level takes itself apart one of them has no body any more, the question faults with the scripts' lock held
// (4C359C), and without that lock the host's game stood still for good: three faults, one for each spot.
bool Hangs(unsigned i) { unsigned depth = 0; const auto top = Top(light.handles[i], depth); return top && top == light.root[i] && depth == light.depth[i]; }
bool Set(uintptr_t& handle, const float m[12]) {
    using SetTransform = void(__cdecl*)(void*, const float*); const unsigned held = ScriptLockHeld();
    __try { reinterpret_cast<SetTransform>(base + kSetTransform)(&handle, m); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { ScriptLockGiveBack(held); ++light.methodFaults; return false; }
}
bool Place(unsigned i, const float m[12]) {
    if (Hangs(i)) return Set(light.handles[i], m);
    if (!light.adrift++) AIMP_INFO("full-player torch: its light hangs in a level that takes itself apart; it is not moved any more");
    return false;
}
const char* CreateLight(const FullPlayerNativeContext& c, uint32_t generation) {
    if (light.lease.retired && !private_hiding_graph::RearmIfRetired(light.lease)) return "torch_light_lease_unreusable";
    light.lease.ownerBody = c.local; light.lease.ownerId = Word(c.local + 0x50);
    if (!private_hiding_graph::Create(light.lease, base, generation, ReadWord, kLightComposite))
        return light.lease.reason && std::strcmp(light.lease.reason, "not_created") ? light.lease.reason : "torch_light_factory_failed";
    for (unsigned i = 0; i < 3; ++i)
        if (!Child(light.lease.composite, kLightIds[i], light.handles[i])) return "torch_light_child_missing";
    // Parked at once: a spot is lit from the frame it exists.
    float root[3]{};
    if (Copy(c.body + 0x70, root, sizeof(root))) Park(root);
    for (unsigned i = 0; i < 3; ++i) { light.root[i] = Top(light.handles[i], light.depth[i]); Place(i, parked); }
    light.on = 0;
    light.generation = generation; light.copyBody = c.body; light.released = false; ++light.created;
    AIMP_INFO("full-player torch: private spot light composite %08X temporary=%08X spots=%08X/%08X/%08X for copy %08X",
        kLightComposite, unsigned(light.lease.temporary), unsigned(light.handles[0]), unsigned(light.handles[1]),
        unsigned(light.handles[2]), unsigned(c.body));
    return nullptr;
}
void RetireStep() {
    if (!light.released) {
        for (unsigned i = 0; i < 3; ++i) if (light.handles[i]) Place(i, parked);
        for (auto& h : light.handles) Release(h);
        if (light.lease.attempted && !private_hiding_graph::PrepareRetirement(light.lease, base, light.generation)) {
            light.state = Graph::Failed; light.reason = private_hiding_graph::Read(light.lease).reason; return;
        }
        light.released = true;
    }
    const auto result = private_hiding_graph::Retire(light.lease, base, light.generation);
    if (result == private_hiding_graph::Retirement::Refused) {
        light.state = Graph::Failed; light.reason = private_hiding_graph::Read(light.lease).reason; return;
    }
    if (result == private_hiding_graph::Retirement::Ready) {
        light.state = Graph::Retired; light.reason = "retired"; ++light.retired; light.on = -1;
        AIMP_INFO("full-player torch: private spot light retired");
    }
}
}  // namespace

void FullPlayerTorchForget(bool newWorld) {
    CopyVisorForget(newWorld);
    if (!base) return;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kCathodeSection);
    EnterCriticalSection(section); AcquireSRWLockExclusive(&lock);
    const bool world = light.lease.attempted && light.lease.generation == CharacterSpawnGeneration() && light.lease.manager == Word(base + 0x134EF40);
    if (light.state == Graph::Failed || (newWorld && light.lease.attempted && !world)) {
        for (unsigned i = 0; i < 3; ++i) { auto& h = light.handles[i]; if (world && h) Place(i, parked); if (world) Release(h); else h = 0; }
        if (light.lease.retired || !light.lease.attempted || private_hiding_graph::Abandon(light.lease, "copy's torch light")) {
            light.state = light.lease.retired ? Graph::Retired : Graph::Idle; light.reason = "last_friends_light_forgotten"; light.copyBody = 0; light.released = false; light.on = -1; }
    }
    ReleaseSRWLockExclusive(&lock); LeaveCriticalSection(section);
}
bool FullPlayerTorchRetired() { if (!CopyVisorRetired()) return false; AcquireSRWLockShared(&lock); const auto s = light.state; ReleaseSRWLockShared(&lock); return s != Graph::Ready && s != Graph::Retiring; }
void FullPlayerTorchPhase(uintptr_t b, void* manager, unsigned mode) {
    CopyVisorPhase(b, manager, mode);
    if (!Config::Get().remoteTorch || mode == 1 || mode == 2 || !b) return;
    base = b;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kCathodeSection);
    EnterCriticalSection(section);
    if (Word(base + 0x134EF40) != reinterpret_cast<uintptr_t>(manager)) { LeaveCriticalSection(section); return; }
    AcquireSRWLockExclusive(&lock);
    auto& s = state;
    ++s.passes;
    FullPlayerNativeContext c;
    const bool copy = FullPlayerCopyContext(c, true);
    const auto generation = CharacterSpawnGeneration();
    // The light lives with this copy body and level; a load retires nothing across it.
    if (light.state == Graph::Ready && light.generation != generation) { light.state = Graph::Failed; light.reason = "generation_changed"; }
    if (light.state == Graph::Ready && (!copy || c.body != light.copyBody)) light.state = Graph::Retiring;
    if (light.state == Graph::Retiring) RetireStep();
    const char* reason = "placed";
    if (!copy) { s.reason = "no_copy"; s.active = false; ReleaseSRWLockExclusive(&lock); LeaveCriticalSection(section); return; }
    uint8_t torch = 0; FullPlayerAimState aim{}; bool fresh = false;
    const bool active = FullPlayerRemoteTorchSample(c.body, torch, aim, fresh);
    s.active = active; s.fresh = fresh;
    // No admitted stream: the copy keeps the last level it was given.
    if (active) s.wanted = torch;
    s.helmet = copy_overlap::Level(level_scripts::Beats().level);   // a space suit's lamp is always lit
    if (active && s.helmet) s.wanted = 1;
    if (active && aim.valid) { s.aim = aim; s.aimValid = true; }
    const auto body = c.body;
    ReadSide(c.local, s.local);
    const uint8_t before = s.copy.lit;
    ReadSide(body, s.copy);
    if (Word(body) != base + kCharacterVtable) reason = "copy_not_character";
    else {
        // The copy's body+2BA stays untouched: its controller+156C is the LOCAL
        // player's Player_Torch_Light (request +4), and TorchOn/TorchOff would send
        // show/hide to it. `wanted` is the partner's level (ons/offs count changes).
        if (s.wanted != s.lastWanted) { ++(s.wanted ? s.ons : s.offs); s.lastWanted = s.wanted; }
        if (s.copy.lit != before) ++s.litChanges;
        // Never inside the copy's admission (twin death: a
        // relaunched client exited right after creating it 30 ms after the copy's factory).
        const bool admitted = FullPlayerRemoteGameplayAdmitted();
        if (!admitted) admittedSince = 0; else if (!admittedSince) admittedSince = GetTickCount();
        const bool settled = admittedSince && GetTickCount() - admittedSince >= kAdmittedSettleMs;
        if ((light.state == Graph::Idle || light.state == Graph::Retired) && s.aimValid && settled) {
            if (const char* why = CreateLight(c, generation)) {
                light.reason = why; AIMP_WARN("full-player torch: %s", why);
                // A retired lease that cannot rearm created nothing: retiring it again would loop
                // (create, refuse, "retire", create) every frame.
                if (light.lease.attempted && !light.lease.failed && !light.lease.retired) { light.state = Graph::Retiring; light.copyBody = 0; }
                else light.state = Graph::Failed;
            } else { light.state = Graph::Ready; light.reason = "ready"; }
        }
        if (light.state != Graph::Ready)
            reason = light.state == Graph::Failed ? "light_failed" : !s.aimValid ? "no_aim" : !settled ? "waiting_admission" : "light_not_ready";
        else if (Word(Word(base + kGameFlags) + 4) & 0x179FF) { reason = "game_flags"; ++s.skippedFlags; }
        else {
            float root[3]{}, eye[3]{}, m[12]{};
            if (!Copy(body + 0x70, root, sizeof(root))) reason = "no_root";
            else {
                float smooth[3]; CopySmoothOffset(body, root, smooth);   // the light goes with the body as drawn
                for (unsigned i = 0; i < 3; ++i) eye[i] = root[i] + s.aim.cameraOffset[i] + smooth[i];
                float lampAt[3], lampDir[3];
                // In the suit the light sits on the helmet, whose rim would shadow it; on or off is the owner's torch, as without one.
                const bool lamp = (s.helmet || CharacterSpawnCopySuited()) && helmet_lamp::Place(eye, s.aim.direction, lampAt, lampDir);
                if (!Build(lamp ? lampAt : eye, lamp ? lampDir : s.aim.direction, m, s.placedPos, s.placedFwd, lamp)) reason = "bad_aim";
                else {
                    bool ok = true;
                    Park(root);
                    for (unsigned i = 0; i < 3; ++i) ok = Place(i, i == kTorchSpot && s.wanted ? m : parked) && ok;
                    if (!ok) { reason = "place_fault"; ++s.placeFaults; }
                    else { ++s.placed; light.on = int8_t(s.wanted); reason = s.wanted ? "placed" : "off"; }
                }
            }
        }
    }
    s.reason = reason;
    ReleaseSRWLockExclusive(&lock);
    LeaveCriticalSection(section);
}

std::string FullPlayerTorchJson() {
    AcquireSRWLockShared(&lock);
    const State s = state;
    ReleaseSRWLockShared(&lock);
    auto side = [](const Side& v) {
        char out[448];
        std::snprintf(out, sizeof(out),
            "{\"body\":\"%08X\",\"torch\":%u,\"controller\":\"%08X\",\"light\":\"%08X\",\"lit\":%u,"
            "\"slot\":%u,\"drawn\":%u,\"medipen\":\"%08X\"}",
            unsigned(v.body), unsigned(v.torch), unsigned(v.controller), unsigned(v.light), unsigned(v.lit),
            unsigned(v.slot), unsigned(v.drawn), unsigned(v.medipen));
        return std::string(out);
    };
    char head[640];
    std::snprintf(head, sizeof(head),
        "{\"enabled\":%s,\"reason\":\"%s\",\"passes\":%u,\"active\":%s,\"fresh\":%s,\"helmet\":%s,\"wanted\":%u,\"writes\":%u,"
        "\"ons\":%u,\"offs\":%u,\"litChanges\":%u,\"placed\":%u,\"placeFaults\":%u,\"noLight\":%u,\"skippedFlags\":%u,"
        "\"aimValid\":%s,\"aimDir\":[%.3f,%.3f,%.3f],\"placedPos\":[%.3f,%.3f,%.3f],\"placedFwd\":[%.3f,%.3f,%.3f],",
        Config::Get().remoteTorch ? "true" : "false", s.reason, s.passes, s.active ? "true" : "false",
        s.fresh ? "true" : "false", s.helmet ? "true" : "false", unsigned(s.wanted), s.writes, s.ons, s.offs, s.litChanges, s.placed, s.placeFaults,
        s.noLight, s.skippedFlags, s.aimValid ? "true" : "false", s.aim.direction[0], s.aim.direction[1],
        s.aim.direction[2], s.placedPos[0], s.placedPos[1], s.placedPos[2], s.placedFwd[0], s.placedFwd[1],
        s.placedFwd[2]);
    char graph[400];
    std::snprintf(graph, sizeof(graph),
        "{\"state\":\"%s\",\"reason\":\"%s\",\"spot\":\"%08X\",\"on\":%d,\"created\":%u,\"retired\":%u,"
        "\"methods\":%u,\"methodFaults\":%u,\"adrift\":%u,\"temporary\":\"%08X\"}",
        GraphName(light.state), light.reason ? light.reason : "", unsigned(light.handles[kTorchSpot]), int(light.on), light.created,
        light.retired, light.methods, light.methodFaults, light.adrift, unsigned(light.lease.temporary));
    return std::string(head) + "\"spotLight\":" + graph + ",\"copy\":" + side(s.copy) + ",\"local\":" + side(s.local) + "}";
}
}  // namespace aimp
