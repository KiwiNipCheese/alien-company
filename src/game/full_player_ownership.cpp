#include "game/full_player_ownership.h"
#include "game/screen_gate.h"
#include "game/player_keys_gate.h"
#include "game/full_player_copy.h"
#include "game/full_player_aim.h"
#include "game/character_spawn.h"
#include "game/copy_shot.h"
#include "game/own_acts.h"
#include "game/own_effects.h"
#include "game/view_trace.h"
#include "game/full_player_explosion.h"
#include "game/native_event_relay.h"
#include "game/npc_death_fall.h"
#include "game/npc_ownership.h"
#include "game/player_hiding_kill_native.h"
#include "game/read_watch.h"
#include "game/write_watch.h"
#include "core/config.h"
#include "core/frame_cost.h"
#include "core/hooks.h"
#include "core/log.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp {

volatile long g_ownershipWindowDepth = 0;

namespace {

// All RVAs: retail dde66521..., preferred base 00400000.
constexpr uintptr_t kActorUpdate  = 0x3D4450;   // thiscall(body): weapon controller, local block, action manager
constexpr uintptr_t kDamage9      = 0x3CC900;   // thiscall(victim, 9 args): generic hit, checks victim spec+1F
constexpr uintptr_t kDamage2      = 0x3D0C70;   // thiscall(victim, 2 args): same shape, one caller
constexpr uintptr_t kKill         = 0x3D0C10;   // thiscall(victim, attacker): kill (its current HP as damage), checks victim spec+1F
// The Alien grab's own kill calls (alien_paired_native.cpp gates 9-11), as
// return addresses: victim enter 275F10 (descriptor kinds 1/3 kill at entry),
// victim update 255B30 (kind 0, once victim+29B is set), attacker exit 25B190.
constexpr uintptr_t kAlienKillReturn[3] = {0x27631B, 0x255B7C, 0x25B316};
constexpr uintptr_t kAiUpdate     = 0x3342A0;   // thiscall(AI component, 2 args): schedules the behaviour-tree executor only for a local player
constexpr uintptr_t kActionUpdate = 0x3E3A30;   // thiscall(action controller, body at +8): updates the current action and all slots, then 272940 starts/destroys actions
constexpr uintptr_t kYawSite[3]   = {0x24F4ED, 0x25A8D4, 0x25FA34};   // movss xmm1,[camera+208]
constexpr uintptr_t kYawResume[3] = {0x24F4F5, 0x25A8DC, 0x25FA3C};
constexpr uintptr_t kWeaponInputSite[2] = {0x3CD22F, 0x3CD28A};
constexpr uintptr_t kWeaponInputResume[2] = {0x3CD234, 0x3CD28F};
constexpr size_t    kSpecPlayer = 0x1C, kSpecLocal = 0x1F;

using ActorUpdateFn = void (__thiscall*)(void*);
using Damage9Fn = void (__thiscall*)(void*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using Damage2Fn = void (__thiscall*)(void*, uint32_t, uint32_t);
using KillFn = void (__thiscall*)(void*, uint32_t);
using AiUpdateFn = void (__thiscall*)(void*, uint32_t, uint32_t);
using ActionUpdateFn = void (__thiscall*)(void*);

uintptr_t base = 0;
bool installedUpdate = false, installedDamage = false, installedYaw = false, installedAi = false, installedActions = false, attempted = false;
bool installedWeaponInput = false, installedKill = false;
ActorUpdateFn originalUpdate = nullptr;
Damage9Fn originalDamage9 = nullptr;
Damage2Fn originalDamage2 = nullptr;
KillFn originalKill = nullptr;
AiUpdateFn originalAiUpdate = nullptr;
ActionUpdateFn originalActionUpdate = nullptr;
void* yawOriginal[3] = {};
uintptr_t yawContinue0 = 0, yawContinue1 = 0, yawContinue2 = 0;
void* weaponInputOriginal[2] = {};
uintptr_t weaponInputContinue0 = 0, weaponInputContinue1 = 0;
thread_local uintptr_t actorWindowBody = 0;
// Only the two proven flag tests read this fallback. It is not a native
// device object and is never passed to a constructor or service.
const uint8_t neutralWeaponInputRoot[0x800] = {};

std::atomic<int>  mode{0};                 // OwnershipMode
std::atomic<bool> ownDamage{true}, yawEnabled{true}, alienWindow{true};
std::atomic<uintptr_t> cloneBody{0}, cloneSpec{0};
std::atomic<uint32_t>  cloneGeneration{0};
std::atomic<unsigned> inputWindows{0}, updateWindows{0}, damageWindows{0}, aiWindows{0}, actionWindows{0}, flagWrites{0};
std::atomic<unsigned> killWindows{0};
std::atomic<unsigned> yawVisits{0}, yawSubstituted{0}, yawHeld{0};
std::atomic<unsigned> weaponInputVisits{0}, weaponInputSubstituted{0}, weaponInputNeutral{0};
std::atomic<uintptr_t> headingBody{0};
std::atomic<bool>  headingPresenting{false};
std::atomic<DWORD> headingTick{0};
float headingValue = 0.f;                  // read by the yaw stubs on the update thread
DWORD nextReport = 0;
std::string configuredMode;

bool Copy(uintptr_t at, void* out, size_t n)
{
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Put(uintptr_t at, const void* in, size_t n)
{
    __try { std::memcpy(reinterpret_cast<void*>(at), in, n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; Copy(at, &v, 4); return v; }
bool Signature(uintptr_t rva, const uint8_t* bytes, size_t n)
{
    uint8_t got[16] = {};
    return n <= sizeof(got) && Copy(base + rva, got, n) && !std::memcmp(got, bytes, n);
}

const char* ModeName(int m) { return m == 1 ? "window" : m == 2 ? "remote" : "local"; }

bool Attached() { return cloneBody.load(std::memory_order_relaxed) != 0; }
bool Owned(uintptr_t body)
{
    return body && body == cloneBody.load(std::memory_order_relaxed) &&
        cloneGeneration.load(std::memory_order_relaxed) == CharacterSpawnGeneration() && FullPlayerCopyOwnsBody(body);
}

// The only memory this module changes: one byte in the clone's own spec.
void WriteFlag(uint8_t value)
{
    const auto spec = cloneSpec.load(std::memory_order_relaxed);
    uint8_t current = 0;
    if (!spec || !Copy(spec + kSpecLocal, &current, 1) || current == value) return;
    if (Put(spec + kSpecLocal, &value, 1)) ++flagWrites;
}
void ApplyMode()
{
    if (!Attached()) return;
    switch (mode.load()) {
    case 1: WriteFlag(g_ownershipWindowDepth > 0 ? 1 : 0); break;
    case 2: WriteFlag(0); break;
    default: WriteFlag(1); break;
    }
}
bool Enter()
{
    const long depth = InterlockedIncrement(&g_ownershipWindowDepth);
    if (depth == 1 && mode.load(std::memory_order_relaxed) == 1) WriteFlag(1);
    return true;
}
void Leave()
{
    const long depth = InterlockedDecrement(&g_ownershipWindowDepth);
    if (depth == 0 && mode.load(std::memory_order_relaxed) == 1) WriteFlag(0);
}

// An Alien this process simulates (its own spec+1F set: the host's) whose own
// target selection (system+10 record -> +42C/+430) is the clone, or whose
// current action is its grab (EAE5D0) of the clone. Its actor, AI and action
// updates then see the clone as the player it is: checks of the target's
// spec+1C/+1F (the census in 310DE0, the director gate 2D4410) take the
// local-player branch, and the victim action the attacker's enter builds on
// the clone synchronously (25C450 replaces the clone's current action in
// place) gets the local sub-objects its destructor, in the clone's own action
// window, walks. This alone does not make the Alien attack the clone; the twin grab lever begins inside this window.
// No other body, pointer or global changes.
std::atomic<unsigned> alienWindows{0};
bool AlienEngagesClone(uintptr_t body)
{
    const auto clone = cloneBody.load(std::memory_order_relaxed);
    if (!body || !clone || body == clone || mode.load(std::memory_order_relaxed) != 1 || !alienWindow.load(std::memory_order_relaxed)) return false;
    const auto spec = Word(body + 0x64);
    uint8_t local = 0;
    if (!spec || Word(spec + 4) != 1 || !Copy(spec + kSpecLocal, &local, 1) || local != 1) return false;
    const auto system = Word(body + 0x34A8), record = system ? Word(system + 0x10) : 0;
    const auto action = Word(body + 0x36C);
    const bool engaged = (record && Word(record + 0x42C) == clone && Word(record + 0x430) == Word(clone + 0x50)) ||
        (action && Word(action) == base + 0xEAE5D0 && Word(action + 4) == body && Word(action + 0x44) == clone);
    return engaged && Owned(clone);
}

void __fastcall ActorUpdate(void* actor, void*)
{
    const auto body = reinterpret_cast<uintptr_t>(actor);
    if (body == cloneBody.load(std::memory_order_relaxed) && Owned(body)) {
        ++updateWindows;
        frame_cost::Scope cost(frame_cost::Part::Copy);
        const bool opened = Enter();
        const auto previousWindow = actorWindowBody;
        actorWindowBody = body;
        FullPlayerAimEnterActor(body);
        originalUpdate(actor);
        FullPlayerAimLeaveActor(body);
        actorWindowBody = previousWindow;
        if (opened) Leave();
        return;
    }
    // Suspend a remote aim scope if the engine recursively updates another
    // actor inside that native phase. Its camera reads remain its own.
    const bool alien = AlienEngagesClone(body);
    if (alien) ++alienWindows;
    const bool opened = alien && Enter();
    FullPlayerAimEnterActor(0);
    originalUpdate(actor);
    FullPlayerAimLeaveActor(0);
    if (opened) Leave();
}
// AI component update. Its local-player branch (334495) is the only scheduler
// of the character's behaviour-tree executor (32B880), and PlayerBehaviour's
// controller action is what drives the input update 282830. The body is at
// component+128.
void __fastcall AiUpdate(void* component, void*, uint32_t a, uint32_t b)
{
    const auto body = Word(reinterpret_cast<uintptr_t>(component) + 0x128);
    if (body && body == cloneBody.load(std::memory_order_relaxed) && Owned(body)) {
        ++aiWindows;
        frame_cost::Scope cost(frame_cost::Part::Copy);
        const bool opened = Enter();
        originalAiUpdate(component, a, b);
        if (opened) Leave();
        return;
    }
    // Twin-only NPC ownership experiment; returns at once outside a twin client.
    NpcOwnershipAiPhase(reinterpret_cast<uintptr_t>(component), body);
    NpcDeathFallAiPhase(body);
    if (AlienEngagesClone(body)) {
        ++alienWindows;
        const bool opened = Enter();
        originalAiUpdate(component, a, b);
        if (opened) Leave();
        return;
    }
    originalAiUpdate(component, a, b);
    // Where 32B880 would have run for a locally owned body: a passive replica's
    // replicated authored command (the hiding kill's Alien leaf) gets the
    // ATOMIC_SCRIPT dispatch its stopped tree never makes.
    PlayerHidingKillNativeReplicaPump(body);
}
// Per-character action controller update (this+8 = body): the current action
// update, every slot update, then the action manager 272940 that starts and
// destroys actions. All of it branches on the flag; an action started while
// "not local" lacks the local-only sub-objects its local destructor walks
// (24D140 faulted on exactly that), so the whole lifecycle stays inside one
// window. The other 272940 caller is the tail of 3D4450, already windowed.
void __fastcall ActionUpdate(void* manager, void*)
{
    const auto body = Word(reinterpret_cast<uintptr_t>(manager) + 8);
    if (body == cloneBody.load(std::memory_order_relaxed) && Owned(body)) {
        ++actionWindows;
        frame_cost::Scope cost(frame_cost::Part::Copy);
        const bool opened = Enter();
        originalActionUpdate(manager);
        if (opened) Leave();
        return;
    }
    if (AlienEngagesClone(body)) {
        ++alienWindows;
        const bool opened = Enter();
        originalActionUpdate(manager);
        if (opened) Leave();
        return;
    }
    originalActionUpdate(manager);
}
void __fastcall Damage9(void* victim, void*, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g, uint32_t h, uint32_t i)
{
    const auto body = reinterpret_cast<uintptr_t>(victim);
    if (ownDamage.load(std::memory_order_relaxed) && body == cloneBody.load(std::memory_order_relaxed) && Owned(body)) {
        ++damageWindows;
        const bool opened = Enter();
        originalDamage9(victim, a, b, c, d, e, f, g, h, i);
        if (opened) Leave();
        return;
    }
    originalDamage9(victim, a, b, c, d, e, f, g, h, i);
}
void __fastcall Damage2(void* victim, void*, uint32_t a, uint32_t b)
{
    const auto body = reinterpret_cast<uintptr_t>(victim);
    if (ownDamage.load(std::memory_order_relaxed) && body == cloneBody.load(std::memory_order_relaxed) && Owned(body)) {
        ++damageWindows;
        const bool opened = Enter();
        originalDamage2(victim, a, b);
        if (opened) Leave();
        return;
    }
    originalDamage2(victim, a, b);
}
// 3D0C10 otherwise stays closed (header): only the Alien grab's own three kill
// calls open the window, and only for an attacker this process simulates
// (spec+1F set: the host's Alien). On the host the copy then dies of the
// Alien's grab exactly like a local player (HP0 reaches the client on the
// player health lane). A held replica attacker (a client) never opens it.
void __fastcall Kill(void* victim, void*, uint32_t attacker)
{
    const auto body = reinterpret_cast<uintptr_t>(victim);
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress()) - base;
    if (ownDamage.load(std::memory_order_relaxed) && body == cloneBody.load(std::memory_order_relaxed) && Owned(body) &&
        (caller == kAlienKillReturn[0] || caller == kAlienKillReturn[1] || caller == kAlienKillReturn[2])) {
        const auto spec = attacker ? Word(attacker + 0x64) : 0;
        uint8_t local = 0, player = 1;
        if (spec && Copy(spec + kSpecLocal, &local, 1) && Copy(spec + kSpecPlayer, &player, 1) && local == 1 && !player) {
            ++killWindows;
            const bool opened = Enter();
            originalKill(victim, attacker);
            if (opened) Leave();
            return;
        }
    }
    originalKill(victim, attacker);
}

// The character proxies' gunfire receivers, B25 (3CE020, projectile/bullet)
// and B26 (3CDCF0, pellets): thiscall(proxy, payload), RET 4. Unlike melee
// (B23/B24 -> 3CC900) they test the target's spec+1F inline, so outside a
// window the copy takes only the reaction. Open
// the copy's window around the original when the shooter (payload+0 pair) is
// an NPC this process simulates (spec+1F set, spec+1C clear: the Kill hook's
// rule). The shooter decided the pellet damage; 3CAAC0 -> 3C44F0 -> 3B4AD0
// commits it on the copy and the player health lane carries it to the client.
// A player shooter (the host at its copy: the engine's no-PvP filter) and a
// passive replica shooter (a client) never open it. A hit that names the copy
// itself or nobody (its own blast, a blast without a known thrower, a script's
// damage) opens it on the host: copy_shot::Hurts.
using GunfireFn = void (__thiscall*)(void*, const void*);
GunfireFn originalBullet = nullptr, originalPellets = nullptr;
bool installedGunfire = false;
std::atomic<bool> gunfireWindow{true};
std::atomic<unsigned> gunfireWindows{0}, gunfireSeen{0}, gunfireRefused{0};
std::atomic<uint32_t> gunfireShooter{0};
constexpr uintptr_t kCharacterTable = 0x1307A48;   // 18 entries, stride B0: [entry] = body
copy_shot::Source ShooterOf(const void* payload, uintptr_t victim, uintptr_t& shooter)
{
    using copy_shot::Source;
    uint32_t pair[2] = {};
    shooter = 0;
    if (!payload || !Copy(reinterpret_cast<uintptr_t>(payload), pair, 8)) return Source::Unknown;
    if (!pair[0] && !pair[1]) return Source::Nobody;
    if (Word(victim + 0x54) == pair[0] && Word(victim + 0x58) == pair[1]) { shooter = victim; return Source::Self; }
    for (unsigned i = 0; i < 18; ++i) {
        const auto body = Word(base + kCharacterTable + i * 0xB0);
        if (!body || Word(body) != base + 0xEF5D80 || Word(body + 0x54) != pair[0] || Word(body + 0x58) != pair[1]) continue;
        const auto spec = Word(body + 0x64);
        uint8_t local = 0, player = 1;
        if (!spec || !Copy(spec + kSpecLocal, &local, 1) || !Copy(spec + kSpecPlayer, &player, 1)) return Source::Unknown;
        shooter = body;
        return player ? Source::OtherPlayer : local == 1 ? Source::HostNpc : Source::ReplicaNpc;
    }
    return Source::Unknown;
}
bool GunfireOpens(uintptr_t body, const void* payload, bool pellets)
{
    ++gunfireSeen;
    if (!ownDamage.load(std::memory_order_relaxed) || !gunfireWindow.load(std::memory_order_relaxed) ||
        mode.load(std::memory_order_relaxed) != 1) { ++gunfireRefused; return false; }
    uintptr_t shooter = 0;
    const auto source = ShooterOf(payload, body, shooter);
    const bool host = Config::Get().ownershipCopySelfHits && NativeEventRelayHosts();
    if (!copy_shot::Hurts(host, pellets, source)) { ++gunfireRefused; return false; }
    gunfireShooter = shooter ? Word(shooter + 0x50) : 0;
    ++gunfireWindows;
    return true;
}
// The amount a payload carries: B25 at +38, B26 the sum of its pellets (+C of each 16 bytes from +28).
uint16_t PayloadAmount(const void* payload, bool pellets)
{
    const auto at = reinterpret_cast<uintptr_t>(payload);
    uint16_t amount = 0;
    if (!pellets) { Copy(at + 0x38, &amount, 2); return amount; }
    const uint32_t count = Word(at + 0x24);
    for (uint32_t i = 0; i < count && i < 17; ++i) { uint16_t one = 0; Copy(at + 0x28 + i * 16 + 0xC, &one, 2); amount = uint16_t(amount + one); }
    return amount;
}
void Struck(void* proxy, const void* payload, bool pellets, GunfireFn original)
{
    const auto body = Word(reinterpret_cast<uintptr_t>(proxy) + 0x24);
    const bool copy = body && body == cloneBody.load(std::memory_order_relaxed) && Owned(body);
    uint8_t player = 0;
    if (!copy && (!body || !Copy(Word(body + 0x64) + kSpecPlayer, &player, 1) || !player)) { original(proxy, payload); return; }
    copy_shot::Hit hit;
    uintptr_t shooter = 0;
    hit.tick = GetTickCount(); hit.copy = copy; hit.pellets = pellets;
    hit.source = ShooterOf(payload, body, shooter);
    hit.shooter = shooter ? Word(shooter + 0x50) : 0;
    hit.amount = PayloadAmount(payload, pellets);
    Copy(reinterpret_cast<uintptr_t>(payload) + 0x18, &hit.ammo, 2);
    Copy(reinterpret_cast<uintptr_t>(payload) + 0x1A, &hit.row, 1);
    hit.before = uint16_t(Word(body + 0x33C));
    {
        CopyStruckScope silent(copy);
        const bool opened = copy && GunfireOpens(body, payload, pellets) && Enter();
        original(proxy, payload);
        if (opened) Leave();
    }
    hit.after = uint16_t(Word(body + 0x33C));
    CopyShotRecord(hit);
    if(!copy&&hit.source==copy_shot::Source::ReplicaNpc)OwnActsStruck(shooter,body,hit.shooter,hit.ammo);   // measured only (own_acts.h Cover)
}
void __fastcall Bullet(void* proxy, void*, const void* payload) { Struck(proxy, payload, false, originalBullet); }
void __fastcall Pellets(void* proxy, void*, const void* payload) { Struck(proxy, payload, true, originalPellets); }

// Returns the address the displaced `movss xmm1` loads from. For the exact
// clone: the admitted heading while a frame presents, otherwise its own yaw at
// body+174 (the wrap that follows is idempotent, so the yaw holds). For every
// other body: camera+208, exactly the original operand.
uintptr_t __stdcall YawSource(uintptr_t body, uintptr_t fallback)
{
    if (!yawEnabled.load(std::memory_order_relaxed) || body != cloneBody.load(std::memory_order_relaxed) || !Owned(body))
        return fallback;
    ++yawVisits;
    full_player_input::Frame frame;
    if (FullPlayerCopyPresentedInput(body,frame)) {
        ++yawSubstituted;
        // One immutable admitted input record; camera+208 is body yaw, while
        // camera+204 remains the independent movement-reference heading.
        thread_local float admittedYaw=0;admittedYaw=frame.aim.bodyYaw;
        return reinterpret_cast<uintptr_t>(&admittedYaw);
    }
    ++yawHeld;
    return body + 0x174;
}

// 24B9B0, thiscall(locomotion; +4 its body), float in st0: the yaw of THIS machine's active camera. The ground movement asks it for
// any player: 24BB10 gives the sprint speed only while the body runs within 67.5 degrees of it, else a jog, and 24BED2/25387C/25A954
// turn the root motion by it. So the copy sprinted only while this machine's player happened to look the way it ran; it fell behind
// its owner and was put back every 2-3 s (twin sprint_held). For the copy: where its owner looks.
using CameraFacingFn = float(__fastcall*)(void*, void*);
CameraFacingFn originalCameraFacing = nullptr;
bool installedFacing = false;
std::atomic<unsigned> facingVisits{0}, facingSubstituted{0};
float __fastcall CameraFacing(void* self, void* edx)
{
    const auto body = Word(reinterpret_cast<uintptr_t>(self) + 4);
    if (!body || body != cloneBody.load(std::memory_order_relaxed) || !Owned(body)) return originalCameraFacing(self, edx);
    ++facingVisits;
    full_player_input::Frame frame;
    if (FullPlayerCopyPresentedInput(body, frame)) { ++facingSubstituted; return frame.heading; }
    float yaw = 0;
    return Copy(body + 0x174, &yaw, 4) && std::isfinite(yaw) ? yaw : originalCameraFacing(self, edx);
}

// Displaced instruction: movss xmm1,[ecx+208] with ecx = local camera. The
// body is EDI at 24F4ED and [ESI+4] (action owner) at the paired variants.
// Every GPR, flag and SSE register is restored before the load; the load
// itself happens after fxrstor so its result survives. Continue after the
// displaced instruction; the trampoline is never used.
#define YAW_GATE(Name, LoadBody, Continue) __declspec(naked) void Name() { \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx, esp \
    __asm sub esp, 528 \
    __asm and esp, 0fffffff0h \
    __asm fxsave [esp] \
    __asm lea eax, [ecx + 208h] \
    __asm push eax \
    LoadBody \
    __asm call YawSource \
    __asm fxrstor [esp] \
    __asm mov esp, ebx \
    __asm movss xmm1, dword ptr [eax] \
    __asm popad \
    __asm popfd \
    __asm jmp dword ptr [Continue] \
}
YAW_GATE(YawGate0, __asm push edi, yawContinue0)
YAW_GATE(YawGate1, __asm push dword ptr [esi + 4], yawContinue1)
YAW_GATE(YawGate2, __asm push dword ptr [esi + 4], yawContinue2)
#undef YAW_GATE

// Retail 3CCFB0, called only by the owned 3D4450 window, has two absolute
// MOV EAX,[global1359B44] reads. ESI is its private weapon controller and
// controller+1528 is the body. The following tests are root+304/root+784 bit2.
// The actual input object begins at root+48, so these are already synchronized
// action[10]/action[28] flags at input+2BC/input+73C. Only the returned register
// operand is redirected; the global pointer and both native objects stay put.
uintptr_t __stdcall WeaponInputRoot(uintptr_t controller)
{
    const auto body = Word(controller + 0x1528);
    if(body&&Word(body+0x1100)==controller&&(FullPlayerBootstrapInputHeld(body)||screen_gate::InputHeld(body)||player_keys_gate::InputHeld(body)))
        return reinterpret_cast<uintptr_t>(neutralWeaponInputRoot);
    if (!body || body != actorWindowBody || body != cloneBody.load(std::memory_order_relaxed) ||
        Word(body + 0x1100) != controller)
        return Word(base + 0x1359B44);
    ++weaponInputVisits;
    const auto privateInput = FullPlayerCopyPrivateInput(body);
    if (privateInput && Owned(body)) {
        ++weaponInputSubstituted;
        return privateInput - 0x48;
    }
    // Lost lease/paused/paired/revoked input never borrows the local buttons.
    ++weaponInputNeutral;
    return reinterpret_cast<uintptr_t>(neutralWeaponInputRoot);
}

#define WEAPON_INPUT_GATE(Name, Continue) __declspec(naked) void Name() { \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx, esp \
    __asm sub esp, 528 \
    __asm and esp, 0fffffff0h \
    __asm fxsave [esp] \
    __asm push esi \
    __asm call WeaponInputRoot \
    __asm mov dword ptr [ebx + 28], eax \
    __asm fxrstor [esp] \
    __asm mov esp, ebx \
    __asm popad \
    __asm popfd \
    __asm jmp dword ptr [Continue] \
}
WEAPON_INPUT_GATE(WeaponInputGate0, weaponInputContinue0)
WEAPON_INPUT_GATE(WeaponInputGate1, weaponInputContinue1)
#undef WEAPON_INPUT_GATE

void SetMode(int m, const char* source)
{
    const int previous = mode.exchange(m);
    ApplyMode();
    if (previous != m)
        AIMP_INFO("full-player ownership: mode %s -> %s (%s) attached=%d depth=%ld", ModeName(previous), ModeName(m), source,
                  Attached(), g_ownershipWindowDepth);
}
int ParseMode(const std::string& s) { return s == "window" ? 1 : s == "remote" ? 2 : 0; }

void Detach(const char* why)
{
    if (!Attached()) return;
    ReadWatchDisarm();
    AIMP_INFO("full-player ownership: DETACHED body=%08X (%s); byte left as is, windows input=%u update=%u actions=%u ai=%u damage=%u writes=%u yaw=%u/%u/%u",
              cloneBody.load(), why, inputWindows.load(), updateWindows.load(), actionWindows.load(), aiWindows.load(), damageWindows.load(), flagWrites.load(),
              yawVisits.load(), yawSubstituted.load(), yawHeld.load());
    cloneBody = 0; cloneSpec = 0; cloneGeneration = 0;
    headingBody = 0; headingPresenting = false;
    InterlockedExchange(&g_ownershipWindowDepth, 0);
}

} // namespace

void FullPlayerOwnershipInstall()
{
    if (attempted) return;
    attempted = true;
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const Config& cfg = Config::Get();
    configuredMode = cfg.ownershipMode;
    mode = ParseMode(cfg.ownershipMode);
    ownDamage = cfg.ownershipOwnDamage;
    alienWindow = cfg.ownershipAlienWindow;
    yawEnabled = cfg.ownershipYawGate;

    const uint8_t update[] = {0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x8F, 0x00, 0x11, 0x00, 0x00, 0x85, 0xC9, 0x74};
    const uint8_t damage9[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x64, 0x80, 0x78, 0x1F, 0x00, 0x74};
    const uint8_t damage2[] = {0x51, 0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x64, 0x80, 0x79, 0x1F, 0x00};
    const uint8_t aiUpdate[] = {0x56, 0x8B, 0xF1, 0x8B, 0x8E, 0x28, 0x01, 0x00, 0x00, 0x81, 0xC1, 0x84, 0x3C, 0x00, 0x00};
    const uint8_t aiLocal[] = {0x8B, 0x96, 0x28, 0x01, 0x00, 0x00, 0x8B, 0x42, 0x64, 0x80, 0x78, 0x1F, 0x00};  // 33448C: the local-only executor branch
    const uint8_t actions[] = {0x51, 0x53, 0x55, 0x8B, 0xE9, 0x8B, 0x45, 0x08, 0x8B, 0x88, 0x6C, 0x03, 0x00, 0x00};
    const uint8_t actionsManager[] = {0x8B, 0x4D, 0x08, 0x81, 0xC1, 0x70, 0x03, 0x00, 0x00, 0xE8};  // 3E3AF9: mov ecx,[ebp+8]; add ecx,370; call 272940
    const uint8_t movss[] = {0xF3, 0x0F, 0x10, 0x89, 0x08, 0x02, 0x00, 0x00};
    const uint8_t camera[] = {0x8B, 0x48, 0x58};             // mov ecx,[eax+58] right before every site
    const uint8_t bodyEdi[] = {0x8B, 0x57, 0x64};            // 24F4DC mov edx,[edi+64]: edi is the body
    const uint8_t actionEsi[] = {0x8B, 0xF1};                // mov esi,ecx: esi is the action
    const uint8_t resume0[] = {0x0F, 0x28, 0xC1};            // movaps xmm0,xmm1
    const uint8_t resume12[] = {0x8B, 0x46, 0x04};           // mov eax,[esi+4]

    if (Signature(kActorUpdate, update, sizeof(update)))
        installedUpdate = HookFunction(reinterpret_cast<void*>(base + kActorUpdate), reinterpret_cast<void*>(&ActorUpdate), reinterpret_cast<void**>(&originalUpdate));
    if (Signature(kDamage9, damage9, sizeof(damage9)) && Signature(kDamage2, damage2, sizeof(damage2)))
        installedDamage = HookFunction(reinterpret_cast<void*>(base + kDamage9), reinterpret_cast<void*>(&Damage9), reinterpret_cast<void**>(&originalDamage9)) &&
                          HookFunction(reinterpret_cast<void*>(base + kDamage2), reinterpret_cast<void*>(&Damage2), reinterpret_cast<void**>(&originalDamage2));
    // 3D0C10 has 3D0C70's prologue; the three Alien kill call sites must still
    // return to the audited addresses (mov ecx,[esi+4] / mov ecx,[esi+44] next).
    const uint8_t killReturn[] = {0x8B, 0x4E, 0x04}, killExitReturn[] = {0x8B, 0x4E, 0x44};
    if (Signature(kKill, damage2, sizeof(damage2)) && Signature(kAlienKillReturn[0], killReturn, sizeof(killReturn)) &&
        Signature(kAlienKillReturn[1], killReturn, sizeof(killReturn)) && Signature(kAlienKillReturn[2], killExitReturn, sizeof(killExitReturn)))
        installedKill = HookFunction(reinterpret_cast<void*>(base + kKill), reinterpret_cast<void*>(&Kill), reinterpret_cast<void**>(&originalKill));
    // B25 3CE020 / B26 3CDCF0: push ebp; mov ebp,esp; and esp,-10h; sub esp,24h / 64h.
    // Every character proxy kind routes them through vtable slots +34/+38.
    const uint8_t bullet[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x24};
    const uint8_t pellets[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x64};
    gunfireWindow = cfg.ownershipGunfireWindow;
    if (Signature(0x3CE020, bullet, sizeof(bullet)) && Signature(0x3CDCF0, pellets, sizeof(pellets)) &&
        Word(base + 0xEF5AF0 + 0x34) == base + 0x3CE020 && Word(base + 0xEF5AF0 + 0x38) == base + 0x3CDCF0)
        installedGunfire = HookFunction(reinterpret_cast<void*>(base + 0x3CE020), reinterpret_cast<void*>(&Bullet), reinterpret_cast<void**>(&originalBullet)) &&
                           HookFunction(reinterpret_cast<void*>(base + 0x3CDCF0), reinterpret_cast<void*>(&Pellets), reinterpret_cast<void**>(&originalPellets));
    AIMP_INFO("full-player ownership: gunfire receivers B25 3CE020 / B26 3CDCF0 hooked=%d gunfire_window=%d", installedGunfire, gunfireWindow.load());
    if (Signature(kActionUpdate, actions, sizeof(actions)) && Signature(0x3E3AF9, actionsManager, sizeof(actionsManager)))
        installedActions = HookFunction(reinterpret_cast<void*>(base + kActionUpdate), reinterpret_cast<void*>(&ActionUpdate), reinterpret_cast<void**>(&originalActionUpdate));
    if (Signature(kAiUpdate, aiUpdate, sizeof(aiUpdate)) && Signature(0x33448C, aiLocal, sizeof(aiLocal)))
        installedAi = HookFunction(reinterpret_cast<void*>(base + kAiUpdate), reinterpret_cast<void*>(&AiUpdate), reinterpret_cast<void**>(&originalAiUpdate));
    const bool yawShape =
        Signature(kYawSite[0], movss, sizeof(movss)) && Signature(kYawSite[0] - 3, camera, sizeof(camera)) &&
        Signature(0x24F4DC, bodyEdi, sizeof(bodyEdi)) && Signature(kYawResume[0], resume0, sizeof(resume0)) &&
        Signature(kYawSite[1], movss, sizeof(movss)) && Signature(kYawSite[1] - 3, camera, sizeof(camera)) &&
        Signature(0x25A8CF, actionEsi, sizeof(actionEsi)) && Signature(kYawResume[1], resume12, sizeof(resume12)) &&
        Signature(kYawSite[2], movss, sizeof(movss)) && Signature(kYawSite[2] - 3, camera, sizeof(camera)) &&
        Signature(0x25FA11, actionEsi, sizeof(actionEsi)) && Signature(kYawResume[2], resume12, sizeof(resume12));
    if (yawShape) {
        yawContinue0 = base + kYawResume[0]; yawContinue1 = base + kYawResume[1]; yawContinue2 = base + kYawResume[2];
        installedYaw = HookFunction(reinterpret_cast<void*>(base + kYawSite[0]), reinterpret_cast<void*>(&YawGate0), &yawOriginal[0]) &&
                       HookFunction(reinterpret_cast<void*>(base + kYawSite[1]), reinterpret_cast<void*>(&YawGate1), &yawOriginal[1]) &&
                       HookFunction(reinterpret_cast<void*>(base + kYawSite[2]), reinterpret_cast<void*>(&YawGate2), &yawOriginal[2]);
    }
    const uint8_t facing[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x70,0xD9,0xEE,0x8B,0x0D};
    if (Signature(0x24B9B0, facing, sizeof(facing)))
        installedFacing = HookFunction(reinterpret_cast<void*>(base + 0x24B9B0), reinterpret_cast<void*>(&CameraFacing), reinterpret_cast<void**>(&originalCameraFacing));
    AIMP_INFO("full-player ownership: camera facing 24B9B0 (sprint, root motion) hooked=%d", installedFacing);
    // Relocated absolute address is checked along with the exact next
    // consumers and ESI's controller binding before installing either gate.
    uint8_t inputLoad[5] = {0xA1};
    const uint32_t globalInputAddress = static_cast<uint32_t>(base + 0x1359B44);
    std::memcpy(inputLoad + 1, &globalInputAddress, 4);
    const uint8_t primaryFlag[] = {0xF6,0x80,0x04,0x03,0x00,0x00,0x02};
    const uint8_t secondaryFlag[] = {0xF6,0x80,0x84,0x07,0x00,0x00,0x02};
    const uint8_t controllerOwner[] = {0x8B,0xF1,0x8B,0x96,0x28,0x15,0x00,0x00};
    // installedUpdate already proved the 3D4450 prologue's body+1100 load
    // before its detour replaced those bytes. Do not recheck patched code.
    if (installedUpdate && Signature(0x3CCFBB, controllerOwner, sizeof(controllerOwner)) &&
        Signature(kWeaponInputSite[0], inputLoad, sizeof(inputLoad)) && Signature(kWeaponInputResume[0], primaryFlag, sizeof(primaryFlag)) &&
        Signature(kWeaponInputSite[1], inputLoad, sizeof(inputLoad)) && Signature(kWeaponInputResume[1], primaryFlag, sizeof(primaryFlag)) &&
        Signature(0x3CD298, secondaryFlag, sizeof(secondaryFlag))) {
        weaponInputContinue0 = base + kWeaponInputResume[0];weaponInputContinue1 = base + kWeaponInputResume[1];
        installedWeaponInput = HookFunction(reinterpret_cast<void*>(base + kWeaponInputSite[0]), reinterpret_cast<void*>(&WeaponInputGate0), &weaponInputOriginal[0]) &&
            HookFunction(reinterpret_cast<void*>(base + kWeaponInputSite[1]), reinterpret_cast<void*>(&WeaponInputGate1), &weaponInputOriginal[1]);
    }
    AIMP_INFO("full-player ownership: private weapon input reads3CD22F/3CD28A=%d; scoped actions10/28, no global pointer swap",installedWeaponInput);
    AIMP_INFO("full-player ownership: hooks update3D4450=%d actions3E3A30=%d ai3342A0=%d damage3CC900/3D0C70=%d yaw24F4ED/25A8D4/25FA34=%d mode=%s own_damage=%d yaw_gate=%d base=%08X; pass-through until a full-player copy attaches",
              installedUpdate, installedActions, installedAi, installedDamage, installedYaw, ModeName(mode.load()), ownDamage.load(), yawEnabled.load(), base);
}

void FullPlayerOwnershipAttach(uintptr_t body)
{
    uint8_t player = 0, local = 0;
    const auto spec = Word(body + 0x64);
    if (!body || !spec || !Copy(spec + kSpecPlayer, &player, 1) || !Copy(spec + kSpecLocal, &local, 1)) {
        AIMP_WARN("full-player ownership: could not read spec for body=%08X; not attached", body);
        return;
    }
    Detach("replaced");
    InterlockedExchange(&g_ownershipWindowDepth, 0);
    inputWindows = updateWindows = damageWindows = aiWindows = actionWindows = flagWrites = 0;
    alienWindows = 0;
    yawVisits = yawSubstituted = yawHeld = 0;
    weaponInputVisits = weaponInputSubstituted = weaponInputNeutral = 0;
    cloneSpec = spec; cloneGeneration = CharacterSpawnGeneration(); cloneBody = body;
    AIMP_INFO("full-player ownership: ATTACHED body=%08X spec=%08X(record+30) isPlayer=%u locallyOwned=%u kind=%u -> mode=%s own_damage=%d yaw_gate=%d",
              body, spec, player, local, Word(spec + 4), ModeName(mode.load()), ownDamage.load(), yawEnabled.load());
    ApplyMode();
    nextReport = 0;
}

void FullPlayerOwnershipEnterInput(uintptr_t body)
{
    if (!Owned(body)) return;
    ++inputWindows;
    Enter();
}

void FullPlayerOwnershipRetirementComplete(uintptr_t body,uint32_t generation)
{
    if(body==cloneBody.load()&&generation==cloneGeneration.load())Detach("native destructor and private context receipts complete");
}
void FullPlayerOwnershipLeaveInput(uintptr_t body)
{
    if (body != cloneBody.load(std::memory_order_relaxed)) return;
    Leave();
}

bool FullPlayerOwnershipEnterHeld(uintptr_t body)
{
    return Owned(body) && Enter();
}
void FullPlayerOwnershipLeaveHeld() { Leave(); }

void FullPlayerOwnershipPublishHeading(uintptr_t body, bool presenting, float heading)
{
    headingValue = heading;
    headingBody = body;
    headingPresenting = presenting;
    headingTick = GetTickCount();
}

const char* FullPlayerOwnershipCommand(const std::string& command)
{
    if (command == "ownership-local" || command == "ownership-window" || command == "ownership-remote") {
        const auto remote = FullPlayerRemoteGetSnapshot();
        if ((remote.active || remote.restartRequired) && command != "ownership-window")
            return "remote_player_requires_window_ownership_until_process_restart";
        const std::string name = command.substr(10);
        Config::Get().ownershipMode = name;
        configuredMode = name;
        SetMode(ParseMode(name), "mailbox");
        return command == "ownership-local" ? "mode_local" : command == "ownership-window" ? "mode_window" : "mode_remote";
    }
    if (command == "ownership-census-on") {
        if (!Attached()) return "no_attached_full_player_copy";
        if (WriteWatchActive()) return "write_watch_active";
        return ReadWatchArm(cloneSpec.load() + kSpecLocal, 1, "clone spec+1F", &g_ownershipWindowDepth) ? "census_armed" : "census_unavailable";
    }
    if (command == "ownership-census-off") { ReadWatchDisarm(); return "census_stopped"; }
    return nullptr;
}

void FullPlayerOwnershipPoll()
{
    ReadWatchPoll();
    NpcOwnershipPoll();
    const Config& cfg = Config::Get();
    const auto remote = FullPlayerRemoteGetSnapshot();
    const bool remoteOwned = remote.active || remote.restartRequired;
    const std::string effectiveMode = remoteOwned ? "window" : cfg.ownershipMode;
    if (effectiveMode != configuredMode) { configuredMode = effectiveMode; SetMode(ParseMode(configuredMode), "aimp.ini/session ownership"); }
    ownDamage = cfg.ownershipOwnDamage;
    alienWindow = cfg.ownershipAlienWindow;
    gunfireWindow = cfg.ownershipGunfireWindow;
    yawEnabled = remoteOwned || cfg.ownershipYawGate;
    if (!Attached()) return;
    const auto body = cloneBody.load();
    if (cloneGeneration.load() != CharacterSpawnGeneration()) { Detach("generation changed"); return; }
    if (!FullPlayerCopyOwnsBody(body)) { Detach("full-player copy no longer owns the body"); return; }
    const DWORD now = GetTickCount();
    if (now - nextReport < DiagnosticPeriodMs(5000)) return;
    nextReport = now;
    uint8_t flag = 0xFF;
    Copy(cloneSpec.load() + kSpecLocal, &flag, 1);
    AIMP_INFO("full-player ownership: mode=%s flag=%u depth=%ld windows input=%u update=%u actions=%u ai=%u damage=%u writes=%u yaw visits=%u substituted=%u held=%u presenting=%d heading=%.3f census=%d",
              ModeName(mode.load()), flag, g_ownershipWindowDepth, inputWindows.load(), updateWindows.load(), actionWindows.load(), aiWindows.load(), damageWindows.load(), flagWrites.load(),
              yawVisits.load(), yawSubstituted.load(), yawHeld.load(), headingPresenting.load(), headingValue, ReadWatchActive());
}

OwnershipSnapshot FullPlayerOwnershipRead()
{
    OwnershipSnapshot s;
    s.mode = static_cast<OwnershipMode>(mode.load());
    s.attached = Attached();
    s.yawGates = installedYaw; s.damageGates = installedDamage; s.updateGate = installedUpdate; s.aiGate = installedAi; s.actionGate = installedActions;
    s.weaponInputGates = installedWeaponInput; s.killGate = installedKill; s.killWindows = killWindows.load(); s.alienWindows = alienWindows.load();
    s.gunfireGates = installedGunfire; s.gunfireSeen = gunfireSeen.load(); s.gunfireWindows = gunfireWindows.load();
    s.gunfireRefused = gunfireRefused.load(); s.gunfireShooter = gunfireShooter.load();
    s.body = cloneBody.load(); s.spec = cloneSpec.load();
    uint8_t flag = 0;
    s.flagNow = s.spec && Copy(s.spec + kSpecLocal, &flag, 1) ? flag : -1;
    s.windowDepth = g_ownershipWindowDepth;
    s.inputWindows = inputWindows.load(); s.updateWindows = updateWindows.load(); s.damageWindows = damageWindows.load(); s.aiWindows = aiWindows.load(); s.actionWindows = actionWindows.load(); s.flagWrites = flagWrites.load();
    s.yawVisits = yawVisits.load(); s.yawSubstituted = yawSubstituted.load(); s.yawHeld = yawHeld.load();
    s.weaponInputVisits = weaponInputVisits.load();s.weaponInputSubstituted = weaponInputSubstituted.load();s.weaponInputNeutral = weaponInputNeutral.load();
    s.headingPresenting = headingPresenting.load(); s.heading = headingValue;
    s.censusActive = ReadWatchActive();
    return s;
}

std::string FullPlayerOwnershipJson()
{
    const auto s = FullPlayerOwnershipRead();
    char json[1024];
    snprintf(json, sizeof(json),
        "{\"mode\":\"%s\",\"attached\":%s,\"body\":\"%08X\",\"spec\":\"%08X\",\"flag\":%d,\"depth\":%ld,"
        "\"windows\":{\"input\":%u,\"update\":%u,\"actions\":%u,\"ai\":%u,\"damage\":%u,\"kill\":%u,\"alien\":%u,\"writes\":%u},"
        "\"yaw\":{\"visits\":%u,\"substituted\":%u,\"held\":%u,\"presenting\":%s,\"heading\":%.4f},"
        "\"weaponInput\":{\"visits\":%u,\"substituted\":%u,\"neutral\":%u},"
        "\"gates\":{\"update\":%s,\"actions\":%s,\"ai\":%s,\"damage\":%s,\"kill\":%s,\"yaw\":%s,\"weaponInput\":%s},\"census\":%s}",
        ModeName(static_cast<int>(s.mode)), s.attached ? "true" : "false", static_cast<unsigned>(s.body), static_cast<unsigned>(s.spec), s.flagNow, s.windowDepth,
        s.inputWindows, s.updateWindows, s.actionWindows, s.aiWindows, s.damageWindows, s.killWindows, s.alienWindows, s.flagWrites,
        s.yawVisits, s.yawSubstituted, s.yawHeld, s.headingPresenting ? "true" : "false", s.heading,
        s.weaponInputVisits, s.weaponInputSubstituted, s.weaponInputNeutral,
        s.updateGate ? "true" : "false", s.actionGate ? "true" : "false", s.aiGate ? "true" : "false", s.damageGates ? "true" : "false", s.killGate ? "true" : "false", s.yawGates ? "true" : "false", s.weaponInputGates ? "true" : "false", s.censusActive ? "true" : "false");
    std::string out = json;
    if (out.empty() || out.back() != '}') return out;   // truncated: publish as before
    out.pop_back();
    char facing[96];
    snprintf(facing, sizeof(facing), ",\"facing\":{\"gate\":%s,\"visits\":%u,\"substituted\":%u}", installedFacing ? "true" : "false", facingVisits.load(), facingSubstituted.load());
    out += facing;
    char gunfire[200];
    snprintf(gunfire, sizeof(gunfire), ",\"gunfire\":{\"gates\":%s,\"seen\":%u,\"windows\":%u,\"refused\":%u,\"lastShooter\":%u}",
             s.gunfireGates ? "true" : "false", s.gunfireSeen, s.gunfireWindows, s.gunfireRefused, s.gunfireShooter);
    return out + gunfire + ",\"copyShot\":" + CopyShotJson() + ",\"ownEffects\":" + OwnEffectsJson() + ",\"viewTrace\":" + ViewTraceJson() + ",\"blasts\":" + FullPlayerBlastJson() + ",\"npc\":" + NpcOwnershipJson() + "}";
}

} // namespace aimp
