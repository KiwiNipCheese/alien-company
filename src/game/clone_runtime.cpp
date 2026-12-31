#include "game/clone_runtime.h"
#include "game/after_kill.h"
#include "game/restore_wait.h"
#include "game/npc_held.h"
#include "game/spawn_guard.h"
#include "game/door_trace.h"
#include "game/clone_sight.h"
#include "game/clone_binding.h"
#include "game/clone_animation.h"
#include "game/clone_physics.h"
#include "game/clone_struggle.h"
#include "game/clone_walk.h"
#include "game/clone_pose.h"
#include "game/npc_pose_native.h"
#include "game/clone_player_attack.h"
#include "game/npc_paired_native.h"
#include "game/session_guards.h"
#include "game/spectate.h"
#include "game/loot_seed.h"
#include "game/npc_copy_kill.h"
#include "game/copy_camera_gate.h"
#include "game/copy_weapon_gate.h"
#include "game/holder_swing.h"
#include "game/tracker_partner.h"
#include "game/device_screens.h"
#include "net/ping.h"
#include "game/copy_shape.h"
#include "game/copy_shot.h"
#include "game/own_effects.h"
#include "game/view_trace.h"
#include "game/npc_attack_pacing.h"
#include "game/fair_grab.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace aimp {
namespace {
constexpr uintptr_t kResolve = 0x2545C0;
constexpr uintptr_t kResolveCharacter = 0x2544E0;
constexpr uintptr_t kPairedTargetReturn = 0x25FB9D;
constexpr uintptr_t kCharacterIdentity = 0xA4610;
constexpr uintptr_t kTrsToMatrix = 0x68EBE0;
constexpr uintptr_t kBodyVtable = 0xEF5D80;
uintptr_t base = 0;
SRWLOCK bindingLock = SRWLOCK_INIT;
CloneBinding binding;
volatile LONG activeBody = 0;
bool installed = false;
using ResolveFn = uintptr_t (__thiscall*)(void*, const uint32_t*);
using MatrixFn = uintptr_t (__thiscall*)(const void*, void*);
ResolveFn originalResolve = nullptr;
ResolveFn originalResolveCharacter = nullptr;
MatrixFn originalMatrix = nullptr;
volatile LONG resolutions = 0;
LONG reportedResolutions = 0;
DWORD lastResolutionReport = 0;
volatile LONG weaponReports = 0;
volatile LONG pairedExactReports = 0, pairedOtherReports = 0;

struct Producer {
    uintptr_t source, destination, caller;
    DWORD thread;
    float trs[12];
};
Producer producers[4] = {};
volatile LONG producerCount = 0, producerLock = 0;
LONG reportedProducers = 0;

bool Copy(const void* from, void* to, size_t size) {
    __try { memcpy(to, from, size); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

CloneBinding Snapshot() {
    AcquireSRWLockShared(&bindingLock);
    const CloneBinding copy = binding;
    ReleaseSRWLockShared(&bindingLock);
    return copy;
}

bool ValidBody(const CloneBinding& b, uint32_t key[2], uintptr_t nativeResult) {
    uintptr_t vt = 0;
    uint32_t id = 0;
    return b.body && Copy(reinterpret_cast<void*>(b.body), &vt, 4) &&
        Copy(reinterpret_cast<void*>(b.body + 0x50), &id, 4) &&
        b.CanResolve(nativeResult, key, vt, base + kBodyVtable, id);
}

uintptr_t __fastcall Resolve(void* registry, void*, const uint32_t* key) {
    const uintptr_t nativeResult = originalResolve(registry, key);
    // No global null substitution: this is a tiny supplemental identity map.
    const CloneBinding b = Snapshot();
    if (!b.id) return nativeResult;
    uint32_t pair[2] = {};
    if (!Copy(key, pair, sizeof(pair))) return nativeResult;
    uintptr_t result = nativeResult;
    if (ValidBody(b, pair, nativeResult)) {
        result = b.body;
        InterlockedIncrement(&resolutions);
    }
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    // Ordinary call context, not a VEH. Flush a bounded diagnostic before the
    // unchecked consumer runs, so another crash still leaves the actual keys.
    if ((caller == base + 0x3ADB85 || caller == base + 0x3ADB93) &&
        InterlockedIncrement(&weaponReports) <= 16)
        AIMP_INFO("clone weapon lookup: caller=AI.exe+%08X pair=%08X/%08X native=%08X result=%08X cloneId=%u exact=%d",
            static_cast<unsigned>(caller-base), pair[0], pair[1],
            static_cast<unsigned>(nativeResult), static_cast<unsigned>(result), b.id,
            pair[0] == b.pair[0] && pair[1] == b.pair[1]);
    return result;
}

uintptr_t __fastcall ResolveCharacter(void* registry, void*, const uint32_t* key) {
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const uintptr_t nativeResult = originalResolveCharacter(registry, key);
    if (caller != base + kPairedTargetReturn) return nativeResult;
    const CloneBinding b = Snapshot();
    uint32_t pair[2] = {};
    if (!b.id || !Copy(key, pair, sizeof(pair))) return nativeResult;
    uintptr_t vt = 0, conversion = 0;
    uint32_t id = 0;
    uintptr_t result = nativeResult;
    if (b.body && Copy(reinterpret_cast<void*>(b.body), &vt, 4) &&
        vt == base + kBodyVtable &&
        Copy(reinterpret_cast<void*>(b.body + 0x50), &id, 4) &&
        Copy(reinterpret_cast<void*>(vt + 0x1C), &conversion, 4) &&
        b.CanResolvePairedCharacter(nativeResult, pair, vt, base + kBodyVtable,
            id, caller, base + kPairedTargetReturn, conversion, base + kCharacterIdentity)) {
        // The native setter stores this as action+44 and derives its ID from
        // +50. No refcount transfer, action-state patch, or global null repair.
        result = b.body;
        InterlockedIncrement(&resolutions);
    }
    const bool exact = pair[0] == b.pair[0] && pair[1] == b.pair[1];
    if (InterlockedIncrement(exact ? &pairedExactReports : &pairedOtherReports) <= (exact ? 16 : 8))
        AIMP_INFO("clone paired CHARACTER lookup: caller=AI.exe+%08X pair=%08X/%08X native=%08X result=%08X cloneId=%u exact=%d fallback=%d",
            static_cast<unsigned>(caller-base), pair[0], pair[1],
            static_cast<unsigned>(nativeResult), static_cast<unsigned>(result), b.id,
            exact, result != nativeResult);
    return result;
}

uintptr_t __fastcall Matrix(const void* source, void*, void* destination) {
    const uintptr_t body = static_cast<uint32_t>(InterlockedCompareExchange(&activeBody, 0, 0));
    if (body && reinterpret_cast<uintptr_t>(destination) == body + 0x440 &&
        producerCount < 4 && InterlockedCompareExchange(&producerLock, 1, 0) == 0) {
        const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
        bool known = false;
        for (LONG i = 0; i < producerCount; ++i) known |= producers[i].caller == caller;
        if (!known && producerCount < 4) {
            Producer p = {};
            p.source = reinterpret_cast<uintptr_t>(source);
            p.destination = reinterpret_cast<uintptr_t>(destination);
            p.caller = caller;
            p.thread = GetCurrentThreadId();
            if (Copy(source, p.trs, sizeof(p.trs))) {
                const LONG index = producerCount;
                producers[index] = p;
                InterlockedExchange(&producerCount, index + 1);
            }
        }
        InterlockedExchange(&producerLock, 0);
    }
    // Read-only tracing at the real worker call; do not retain/poke its stack.
    return originalMatrix(source, destination);
}
}

void CloneRuntimeInstall() {
    DoorTraceInstall();
    SessionGuardsInstall();
    SpectateInstall();
    AfterKillInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    RestoreWaitInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    SpawnGuardInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    NpcHeldInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    ClonePoseInstall();
    NpcPoseSetItemFollow(Config::Get().remoteItemFollow);
    NpcPoseSetDrawChecks(Config::Get().debugNpcDrawChecks);NpcPoseSetHold(uint32_t(Config::Get().npcPoseHoldMs));NpcPoseSetKillPicture(Config::Get().npcKillPicture);
    AIMP_INFO("held items: follow the drawn hand=%d (placement 3BBC20)",int(NpcPoseItemFollows()));
    CloneSightInstall();
    ClonePlayerAttackInstall();
    CloneStruggleInstall();
    NpcPairedNativeInstall();
    NpcCopyKillInstall();
    TrackerPartnerInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    DeviceScreensInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    PingInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    CopyCameraGateInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    CopyWeaponGateInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    HolderSwingInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    CopyShapeInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    NpcAttackPacingInstall();
    FairGrabInstall();
    NpcPoseSetGrabGlide(Config::Get().grabGlide);
    CloneWalkInstall();
    CloneAnimationInstall();
    ClonePhysicsInstall();
    // Independent of the door trace: the load barrier's loot seed (game/loot_seed.h).
    LootSeedInstall(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)));
    if (installed) return;
    base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    uint8_t resolveEntry[7] = {0x6A,0xFF,0x68};
    const uint32_t seh = static_cast<uint32_t>(base + 0xD28740);
    memcpy(resolveEntry+3, &seh, 4);
    const uint8_t matrixEntry[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x81,0xEC,0xDC,0,0,0,0x56,0x8B,0xF1};
    uint8_t actual[sizeof(matrixEntry)] = {};
    if (!Copy(reinterpret_cast<void*>(base+kResolve), actual, sizeof(resolveEntry)) ||
        memcmp(actual, resolveEntry, sizeof(resolveEntry)) ||
        !Copy(reinterpret_cast<void*>(base+kTrsToMatrix), actual, sizeof(matrixEntry)) ||
        memcmp(actual, matrixEntry, sizeof(matrixEntry))) {
        AIMP_WARN("clone runtime: signature mismatch; adapter/probe disabled"); return;
    }
    const bool resolver = HookFunction(reinterpret_cast<void*>(base+kResolve),
        reinterpret_cast<void*>(&Resolve), reinterpret_cast<void**>(&originalResolve));
    const uint8_t identityEntry[] = {0x8B,0xC1,0xC3};
    const uint8_t pairedStore[] = {0x89,0x46,0x44,0x85,0xC0};
    // Independent validation: a failed optional combat adapter must not disable
    // the existing LOGIC_CHARACTER resolver or movement probe.
    const bool pairedSignature =
        Copy(reinterpret_cast<void*>(base+kResolveCharacter), actual, sizeof(resolveEntry)) &&
        !memcmp(actual, resolveEntry, sizeof(resolveEntry)) &&
        Copy(reinterpret_cast<void*>(base+kCharacterIdentity), actual, sizeof(identityEntry)) &&
        !memcmp(actual, identityEntry, sizeof(identityEntry)) &&
        Copy(reinterpret_cast<void*>(base+kPairedTargetReturn), actual, sizeof(pairedStore)) &&
        !memcmp(actual, pairedStore, sizeof(pairedStore));
    const bool paired = resolver && pairedSignature &&
        HookFunction(reinterpret_cast<void*>(base+kResolveCharacter),
            reinterpret_cast<void*>(&ResolveCharacter), reinterpret_cast<void**>(&originalResolveCharacter));
    const bool matrix = HookFunction(reinterpret_cast<void*>(base+kTrsToMatrix),
        reinterpret_cast<void*>(&Matrix), reinterpret_cast<void**>(&originalMatrix));
    installed = resolver; // The movement probe may fail without breaking resolution.
    CopyShotInstall(base);
    OwnEffectsInstall(base);
    ViewTraceInstall(base);
    AIMP_INFO("clone runtime: exact-identity resolver=%d paired CHARACTER adapter=%d read-only transform producer probe=%d", resolver, paired, matrix);
}

uintptr_t CloneRuntimeResolve(const uint32_t* key) {
    uint32_t pair[2] = {};
    if (!key || !Copy(key, pair, sizeof(pair)) || (!pair[0] && !pair[1])) return 0;
    const CloneBinding b = Snapshot();
    return b.id && ValidBody(b, pair, 0) ? b.body : 0;
}
uintptr_t CloneRuntimeBody() {
    const CloneBinding b = Snapshot();
    return b.id ? b.body : 0;
}

void CloneRuntimeClear() {
    ClonePlayerAttackClear();
    CloneStruggleClear();
    CloneAnimationInvalidate();
    ClonePhysicsEnd();
    InterlockedExchange(&activeBody, 0);
    AcquireSRWLockExclusive(&bindingLock);
    binding = {};
    ReleaseSRWLockExclusive(&bindingLock);
}

void CloneRuntimeArm(uint32_t id, const uint32_t pair[2]) {
    CloneRuntimeClear();
    if (!installed) return;
    AcquireSRWLockExclusive(&bindingLock);
    binding.id = id;
    memcpy(binding.pair, pair, sizeof(binding.pair));
    ReleaseSRWLockExclusive(&bindingLock);
    // Called only with no live clone; no matrix callback for this body is armed.
    AcquireSRWLockExclusive(&bindingLock);
    InterlockedExchange(&resolutions, 0);
    InterlockedExchange(&weaponReports, 0);
    InterlockedExchange(&pairedExactReports, 0);
    InterlockedExchange(&pairedOtherReports, 0);
    reportedResolutions = 0;
    lastResolutionReport = GetTickCount();
    ReleaseSRWLockExclusive(&bindingLock);
    // Producer records are lifetime bounded to the process, avoiding a reset
    // racing an in-flight worker after despawn. Four call sites suffice.
}

void CloneRuntimeCreated(uint32_t id, uintptr_t body) {
    AcquireSRWLockExclusive(&bindingLock);
    if (id && binding.id == id && body) {
        uintptr_t vt = 0; uint32_t actualId = 0;
        if (Copy(reinterpret_cast<void*>(body), &vt, 4) && vt == base+kBodyVtable &&
            Copy(reinterpret_cast<void*>(body+0x50), &actualId, 4) && actualId == id) {
            binding.body = body;
            InterlockedExchange(&activeBody, static_cast<LONG>(body));
        }
    }
    ReleaseSRWLockExclusive(&bindingLock);
}

void CloneRuntimePoll() {
    ClonePlayerAttackPoll();
    CloneStrugglePoll();
    CloneWalkPoll();
    CloneAnimationPoll();
    ClonePhysicsPoll();
    const LONG count = InterlockedCompareExchange(&resolutions, 0, 0);
    const DWORD now = GetTickCount();
    if (count != reportedResolutions &&
        (reportedResolutions == 0 || now - lastResolutionReport >= 5000)) {
        reportedResolutions = count;
        lastResolutionReport = now;
        AIMP_INFO("clone runtime: %ld exact-identity fallback resolution(s); combat still requires visual testing", count);
    }
    const LONG ready = InterlockedCompareExchange(&producerCount, 0, 0);
    while (reportedProducers < ready) {
        const Producer& p = producers[reportedProducers++];
        AIMP_INFO("clone producer: caller=AI.exe+%08X source=%08X destination=%08X thread=%lu translation=(%.3f,%.3f,%.3f) quat=(%.3f,%.3f,%.3f,%.3f) scale=(%.3f,%.3f,%.3f)",
            static_cast<unsigned>(p.caller-base), static_cast<unsigned>(p.source),
            static_cast<unsigned>(p.destination), p.thread, p.trs[0],p.trs[1],p.trs[2],
            p.trs[4],p.trs[5],p.trs[6],p.trs[7],p.trs[8],p.trs[9],p.trs[10]);
    }
}
}
