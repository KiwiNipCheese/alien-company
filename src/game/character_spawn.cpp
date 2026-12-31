#include "game/own_equipment.h"
#include "game/crowd_test.h"
#include "game/second_alien_gate.h"
#include "game/character_spawn.h"
#include "game/script_lock_guard.h"
#include "game/spawn_profile.h"
#include "game/character_spawn_trace.h"
#include "game/entity_probe.h"
#include "game/game_state.h"
#include "game/write_watch.h"
#include "game/player_npc_request.h"
#include "game/full_body_request.h"
#include "game/full_player_appearance.h"
#include "game/copy_overlap.h"
#include "game/full_player_copy.h"
#include "game/full_player_identity.h"
#include "game/active_level.h"
#include "game/level_package.h"
#include "game/player_baseline.h"
#include "game/player_swap.h"
#include "game/clone_runtime.h"
#include "game/clone_animation.h"
#include "game/clone_physics.h"
#include "game/clone_walk.h"
#include "game/clone_stance.h"
#include "game/clone_pose.h"
#include "game/clone_sight.h"
#include "game/clone_movement_guard.h"
#include "game/peer_puppet_policy.h"
#include "game/clone_struggle.h"
#include "game/clone_player_attack.h"
#include "game/authored_alien_policy.h"
#include "game/npc_lifecycle_native.h"
#include "net/session.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <atomic>

namespace aimp {
namespace {

// ---------------------------------------------------------------------------
// The creation path, as traced in build 0.8.60 (all RVAs, Steam AI.exe with
// SHA-256 DDE66521...):
//
//   Character entity 0x090E30  builds the 0xF0 request from its parameters,
//                              takes an id from the counter at 0x12AE64C
//   manager 0x3A7A20           RequestCreate(id, entityId, request*): wraps it in
//                              a 0x130 message and delivers it locally
//   manager+0x14 0x3B7A10      allocates the 0x1D0 record, copies the request
//                              to record+0x70, resolves the entity handle
//   poller 0x3A76F9            when the entity's resources are loaded, clears
//                              record+0x14 and sends the 8-byte acknowledgement
//   manager+0x1C 0x3D3A80      counts acknowledgements; at peer count dispatches
//   manager+4 0x3D3B50         resolves the script pair, the template, a script
//                              instance, and calls the body factory 0x3D0470
//
// Only the first step is ours to replace. Everything below RequestCreate is the
// engine's own code, running on its own data, with its own id.
// ---------------------------------------------------------------------------
constexpr uintptr_t kRequestCreate       = 0x3A7A20;
constexpr uintptr_t kManagerOwnerGlobal  = 0x12F0C88;  // [[global]+8] is the character manager
constexpr uintptr_t kRequestIdCounter    = 0x12AE64C;  // lock xadd counter the entity code draws ids from
constexpr uintptr_t kManagerVTable       = 0xEF68E8;
constexpr uintptr_t kManagerCreateVTable = 0xEF68E0;   // interface at manager+4; slot 1 is 0x3D3B50
constexpr uintptr_t kDestroyRecvFnSlot   = 0x12361CC;  // message descriptor: receive dispatcher, 4-byte destroy
constexpr uintptr_t kDestroyRecvCtxSlot  = 0x12361D0;  // its registered handler, manager+0xC
constexpr uintptr_t kDestroyRecvFn       = 0x14B90;
constexpr size_t    kRequestSize         = 0xF0;

// Body layout used by the despawn workaround. The body factory hands the
// record's entity reference to the attach routine at 0x2B4F60, which stores
// the resolved entity link at component+0x3D8 (component at body+0x440). Two
// bodies sharing one entity fight over its transform proxy, and destroying one
// clears the proxy under the other: that was the 0x619B06 crash after Num7.
constexpr uintptr_t kBodyVTable          = 0xEF5D80;
constexpr size_t    kBodyRequestId       = 0x50;
constexpr size_t    kBodyComponent       = 0x440;
constexpr size_t    kComponentEntityLink = 0x3D8;

// Request layout, from the entity-side builder at RVA 0x090E30 and the record copy
// at 0x371D00. Everything not listed is carried through unchanged.
constexpr size_t kReqId        = 0x00;   // numeric request id, also the record key
constexpr size_t kReqHandle    = 0x0C;   // entity handle; +0x10 byte 0 says whether it is valid
constexpr size_t kReqHandleOk  = 0x10;
constexpr size_t kReqComposite = 0x28;   // script pair: composite instance
constexpr size_t kReqEntity    = 0x2C;   // script pair: entity
constexpr size_t kReqIsPlayer  = 0x4C;   // byte
constexpr size_t kReqIsBackstage = 0x4D; // byte (90E30: 8EC970, parameter is_backstage)
constexpr size_t kReqPosition  = 0x50;   // float3, +0x5C padding
constexpr size_t kReqYaw       = 0x60;   // radians
constexpr size_t kReqTypeName  = 0xA4;   // char[64], e.g. "ANDROID"

using RequestCreateFn = void (__thiscall*)(void* manager, uint32_t id, uint32_t entityId, const void* request);
using DispatchFn      = void (__cdecl*)(void* handler, const void* message);

RequestCreateFn g_original = nullptr;
bool g_hooked = false;

struct Template
{
    uint8_t   request[kRequestSize];
    uint32_t  id;
    uint32_t  entityId;
    uintptr_t manager;
    char      name[64];
    bool      valid;
};
Template      g_template = {};
Template      g_playerTemplate = {};
Template      g_agentTemplates[16] = {};
SRWLOCK       g_templateLock = SRWLOCK_INIT;
volatile LONG g_playerGeneration = 0;
LONG          g_seenPlayerGeneration = 0;
bool          g_playerNpcTest = false;
uintptr_t     g_playerBaselineBody = 0;
uint32_t      g_playerBaselineId = 0;
volatile LONG g_captures = 0;
bool          g_ownRequest = false;   // our request is passing through the hook
bool          g_poisoned = false;     // an engine call raised; refuse further attempts
uint32_t      g_lastSpawnedId = 0;
bool          g_lastSpawnKeptHandle = false;   // the clone shares the template's entity
int           g_verifyFrames = -1;
DWORD         g_faultCode = 0;
uintptr_t     g_faultAddress = 0;
bool          g_puppet = false;
bool          g_puppetSample = false;
bool          g_puppetWatching = false;
DWORD         g_puppetWatchStart = 0;
DWORD         g_puppetReportAt = 0;
float         g_puppetLast[3] = {};
float         g_puppetOrigin[3] = {};
float         g_puppetAxis[3] = {};
CloneMovementIdentity g_puppetIdentity,g_peerIdentity;
PeerPuppetPolicy g_peerPuppet;
bool g_peerLocalReplay=false;
uint64_t g_peerId=0;
uintptr_t g_peerBody=0,g_peerLink=0,g_peerOriginalLink=0;
uint32_t g_peerMode=0;
double g_peerNextReport=0;
std::atomic<uint64_t> g_renderBoundPeer{0};
// Last full-player appearance decision, published through the snapshot.
// Written and read under g_templateLock (short, Present/session thread).
struct AppearanceRecord {
    FullPlayerAppearance requested=FullPlayerAppearance::FirstPerson,applied=FullPlayerAppearance::FirstPerson;
    const char* reason="";
    bool attempted=false,fallback=false,refused=false;
    uint32_t display=0,skeleton=0,animSet=0;
    // remote_appearance = auto: the archive class and the resolved appearance.
    const char* autoArchive="";
    FullPlayerAppearance autoChoice=FullPlayerAppearance::FirstPerson;
} g_appearance;
HANDLE        g_spawnFaultFile = INVALID_HANDLE_VALUE;
PVOID         g_spawnFaultHandler = nullptr;
volatile LONG g_spawnFaultRecords = 0;
volatile DWORD g_faultPlace[8] = {}, g_faultThread[8] = {};
LONG          g_faultsTold = 0;
uintptr_t     g_spawnFaultBase = 0;
uint32_t      g_spawnFaultId = 0;

// First-chance evidence only: never swallow, skip, or repair an engine fault.
// Keep the exception path free of CRT formatting, locks, and heap allocation.
LONG CALLBACK CaptureSpawnFault(EXCEPTION_POINTERS* ep)
{
    const auto& e = *ep->ExceptionRecord;
    const auto& c = *ep->ContextRecord;
    if (e.ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        c.Eip < g_spawnFaultBase || c.Eip - g_spawnFaultBase >= 0x1F81000)
        return EXCEPTION_CONTINUE_SEARCH;
    const LONG record = InterlockedIncrement(&g_spawnFaultRecords);
    const LONG slot = (record - 1) & 7;
    g_faultPlace[slot] = c.Eip - static_cast<DWORD>(g_spawnFaultBase); g_faultThread[slot] = GetCurrentThreadId();
    ScriptLockFault(g_spawnFaultBase, c);
    if (record <= 8 && g_spawnFaultFile != INVALID_HANDLE_VALUE) {
        const DWORD words[] = {0x46504941, 1, GetCurrentProcessId(), GetCurrentThreadId(),
            static_cast<DWORD>(g_spawnFaultBase), g_spawnFaultId, e.ExceptionCode,
            c.Eip,c.Eax,c.Ebx,c.Ecx,c.Edx,c.Esi,c.Edi,c.Ebp,c.Esp,
            e.NumberParameters > 0 ? static_cast<DWORD>(e.ExceptionInformation[0]) : 0,
            e.NumberParameters > 1 ? static_cast<DWORD>(e.ExceptionInformation[1]) : 0};
        DWORD written = 0;
        WriteFile(g_spawnFaultFile, words, sizeof(words), &written, nullptr);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void ArmSpawnFaultCapture(uint32_t id)
{
    g_spawnFaultId = id;
    if (g_spawnFaultHandler) return; // One file per process.
    g_spawnFaultBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const std::string path = ModuleDir() + "\\aimp_spawn_fault_" + std::to_string(GetCurrentProcessId()) + ".bin";
    g_spawnFaultFile = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    // Windows gives process numbers out again: the file of an earlier process with this one is added to, never a reason not to watch.
    if (g_spawnFaultFile == INVALID_HANDLE_VALUE)
        g_spawnFaultFile = CreateFileA(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    const DWORD opened = g_spawnFaultFile == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    g_spawnFaultHandler = AddVectoredExceptionHandler(0, CaptureSpawnFault);
    if (!g_spawnFaultHandler) {
        if (!opened) CloseHandle(g_spawnFaultFile);
        g_spawnFaultFile = INVALID_HANDLE_VALUE;
        AIMP_WARN("player-NPC: could not register first-chance capture"); return;
    }
    if (opened) { AIMP_WARN("player-NPC: no file for first-chance fault registers (%lu); faults are counted and told in this log only", opened); return; }
    AIMP_INFO("player-NPC: first-chance fault registers will be saved to %s (not proof of a fatal crash)", path.c_str());
}

void StopPuppet(bool releasePeer = true)
{
    ClonePoseClear();
    CloneSightClear();
    CloneStanceClear();
    CloneWalkCancel();
    g_peerPuppet.active=false;
    if(releasePeer)g_renderBoundPeer.store(0,std::memory_order_relaxed);
    ClonePhysicsEnd();
    CloneAnimationEnd();
    g_puppet = false;
    g_puppetSample = false;
    if (g_puppetWatching) WriteWatchDisarm();
    g_puppetWatching = false;
}

void RefreshSpawnLifecycle()
{
    const LONG generation = InterlockedCompareExchange(&g_playerGeneration, 0, 0);
    if (generation == g_seenPlayerGeneration) return;
    g_seenPlayerGeneration = generation;
    // Native player recreation invalidates prior level clone ownership.
    // Never send a destroy request for the stale ID into the new level.
    StopPuppet();
    g_lastSpawnedId = 0;
    g_lastSpawnKeptHandle = false;
    g_playerNpcTest = false;
    g_playerBaselineBody = 0;
    g_playerBaselineId = 0;
    g_verifyFrames = -1;
    // An engine call that faulted did so for that world's request: it does not keep every later partner out of this process.
    if (g_poisoned) AIMP_WARN("spawn: a new world; the engine fault of the last one (%08X) no longer refuses a copy", (unsigned)g_faultCode);
    g_poisoned = false;
    AIMP_INFO("spawn: native player recreated; cleared previous-level clone tracking");
}

uintptr_t Base() { return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)); }

bool SafeCopy(const void* from, void* to, size_t bytes)
{
    __try { memcpy(to, from, bytes); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SafeReadPtr(uintptr_t at, uintptr_t* out)
{
    return SafeCopy(reinterpret_cast<const void*>(at), out, sizeof(*out));
}

bool MovementReadWord(uintptr_t at,uint32_t* out) {
    return SafeCopy(reinterpret_cast<const void*>(at),out,4);
}

bool SafeWritePtr(uintptr_t at, uintptr_t value)
{
    return SafeCopy(&value, reinterpret_cast<void*>(at), sizeof(value));
}

bool InCloneControllerSlot(uintptr_t body) {
    unsigned found=0;
    for(unsigned slot=1;slot<18;++slot){uintptr_t candidate=0;
        if(!SafeReadPtr(Base()+0x1307A48+slot*0xB0,&candidate))return false;
        if(candidate==body)++found;
    }
    return found==1;
}

uint32_t U32(const uint8_t* r, size_t off) { uint32_t v; memcpy(&v, r + off, 4); return v; }
float    F32(const uint8_t* r, size_t off) { float v; memcpy(&v, r + off, 4); return v; }
void PutU32(uint8_t* r, size_t off, uint32_t v) { memcpy(r + off, &v, 4); }
void PutF32(uint8_t* r, size_t off, float v)    { memcpy(r + off, &v, 4); }

// Reached the way the entity code reaches it (0x491390), then both vtables are
// checked so a stale pointer from a previous level is never called.
uintptr_t ResolveManager()
{
    const uintptr_t base = Base();
    uintptr_t owner = 0, manager = 0, vt0 = 0, vt1 = 0;
    if (!SafeReadPtr(base + kManagerOwnerGlobal, &owner) || !owner) return 0;
    if (!SafeReadPtr(owner + 8, &manager) || !manager) return 0;
    if (!SafeReadPtr(manager, &vt0) || !SafeReadPtr(manager + 4, &vt1)) return 0;
    if (vt0 != base + kManagerVTable || vt1 != base + kManagerCreateVTable) return 0;
    return manager;
}

// The level's entity registry at [0x134EF40]; its list at +0x28 holds the
// count at +8 (see the handle resolver at 0x5225A0).
constexpr uintptr_t kEntityRegistryGlobal = 0x134EF40;
uint32_t RegistryEntityCount()
{
    uintptr_t registry = 0, list = 0, count = 0;
    if (!SafeReadPtr(Base() + kEntityRegistryGlobal, &registry) || !registry) return 0;
    if (!SafeReadPtr(registry + 0x28, &list) || !list) return 0;
    if (!SafeReadPtr(list + 8, &count)) return 0;
    return static_cast<uint32_t>(count);
}

constexpr uintptr_t kTemplateLookup    = 0x524610;   // __thiscall(registry, int* outIndex, const uint32_t* templateId)
constexpr uintptr_t kTemplateTableGlobal = 0x134EF44; // [global] = template record table (dword-indexed)
using TemplateLookupFn = void (__thiscall*)(void*, int*, const uint32_t*);

int CallTemplateLookup(uintptr_t registry, const uint32_t* templateId)
{
    int index = -2;
    __try { reinterpret_cast<TemplateLookupFn>(Base() + kTemplateLookup)(reinterpret_cast<void*>(registry), &index, templateId); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -3; }
    return index;
}

bool FullBodyTemplateAvailable(uint32_t templateId)
{
    uintptr_t registry=0,table=0;
    static const uint8_t sig[]={0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0x8B,0x46,0x18,0x57,0x8B,0x3D};
    uint8_t actual[sizeof(sig)]={};
    if(!SafeCopy(reinterpret_cast<void*>(Base()+kTemplateLookup),actual,sizeof(sig)) ||
       memcmp(actual,sig,sizeof(sig)) ||
       !SafeReadPtr(Base()+kEntityRegistryGlobal,&registry) || !registry ||
       !SafeReadPtr(Base()+kTemplateTableGlobal,&table) || !table)return false;
    const int index=CallTemplateLookup(registry,&templateId);
    // Indices are dword offsets into the native packed table, NOT model indices.
    if(index<0 || static_cast<uintptr_t>(index)>(UINTPTR_MAX-table-0x10)/4)return false;
    uint32_t resolved=0;
    return SafeCopy(reinterpret_cast<void*>(table+static_cast<uintptr_t>(index)*4+0x10),&resolved,4) &&
        resolved==templateId;
}

void LogTemplateLookup(uint32_t templateId)
{
    const uintptr_t base = Base();
    uintptr_t registry = 0, table = 0, start = 0, count = 0;
    if (!SafeReadPtr(base + kEntityRegistryGlobal, &registry) || !registry) { AIMP_WARN("spawn: no entity registry"); return; }
    SafeReadPtr(registry + 0x18, &start);
    SafeReadPtr(registry + 0x1C, &count);
    SafeReadPtr(base + kTemplateTableGlobal, &table);
    // Verify the lookup routine's prologue before calling it.
    static const uint8_t kSig[] = { 0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0x8B,0x46,0x18,0x57,0x8B,0x3D };
    uint8_t actual[sizeof(kSig)] = {};
    if (!SafeCopy(reinterpret_cast<const void*>(base + kTemplateLookup), actual, sizeof(kSig)) || memcmp(actual, kSig, sizeof(kSig)) != 0)
    {
        AIMP_WARN("spawn: template lookup signature mismatch; not calling it");
        return;
    }
    const int index = CallTemplateLookup(registry, &templateId);
    uint32_t recordId = 0;
    if (index >= 0 && table) SafeCopy(reinterpret_cast<const void*>(table + static_cast<uintptr_t>(index) * 4 + 0x10), &recordId, 4);
    AIMP_INFO("spawn: registry=%08X template range start=%d count=%u table=%08X lookup(%08X) -> index %d (record id %08X)",
              (unsigned)registry, (int)start, (unsigned)count, (unsigned)table, templateId, index, recordId);
}

int RecordFault(EXCEPTION_POINTERS* info)
{
    g_faultCode = info->ExceptionRecord->ExceptionCode;
    g_faultAddress = reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}

// Kept free of C++ objects so SEH can wrap the engine call. A fault inside the
// engine is logged with its address instead of taking the process down silently.
bool CallRequestCreate(uintptr_t manager, uint32_t id, uint32_t entityId, const uint8_t* request)
{
    __try { g_original(reinterpret_cast<void*>(manager), id, entityId, request); return true; }
    __except (RecordFault(GetExceptionInformation())) { return false; }
}

bool CallDispatch(uintptr_t fn, uintptr_t handler, const void* message)
{
    __try { reinterpret_cast<DispatchFn>(fn)(reinterpret_cast<void*>(handler), message); return true; }
    __except (RecordFault(GetExceptionInformation())) { return false; }
}

void __fastcall RequestCreateHook(void* manager, void*, uint32_t id, uint32_t entityId, const void* request)
{
    uint8_t copy[kRequestSize];
    bool nativePlayer = false;
    if (!g_ownRequest && SafeCopy(request, copy, sizeof(copy)))
    {
        char name[64];
        memcpy(name, copy + kReqTypeName, sizeof(name));
        name[sizeof(name) - 1] = 0;
        const bool isPlayer = copy[kReqIsPlayer] != 0;
        nativePlayer = isPlayer;
        if (nativePlayer) CloneRuntimeClear();
        const LONG n = InterlockedIncrement(&g_captures);
        AIMP_INFO("create request #%ld: id=%u entity=%08X pair=%08X/%08X type=%s is_player=%d pos=(%.2f,%.2f,%.2f) yaw=%.2f manager=%08X",
                  n, U32(copy, kReqId), entityId, U32(copy, kReqComposite), U32(copy, kReqEntity),
                  name, isPlayer, F32(copy, kReqPosition), F32(copy, kReqPosition + 4),
                  F32(copy, kReqPosition + 8), F32(copy, kReqYaw), (unsigned)reinterpret_cast<uintptr_t>(manager));

        const Config& cfg = Config::Get();
        const bool wanted = !isPlayer &&
            (cfg.spawnTemplate.empty() || _stricmp(name, cfg.spawnTemplate.c_str()) == 0);
        AcquireSRWLockExclusive(&g_templateLock);
        if (isPlayer) { g_template.valid = false; for(auto& t:g_agentTemplates)t.valid=false; }
        if (!isPlayer) {
            Template* slot=nullptr;
            for(auto& t:g_agentTemplates) {
                if(t.valid && _stricmp(t.name,name)==0) {slot=&t;break;}
                if(!t.valid && !slot)slot=&t;
            }
            if(slot) {memcpy(slot->request,copy,kRequestSize);slot->id=U32(copy,kReqId);
                slot->entityId=entityId;slot->manager=reinterpret_cast<uintptr_t>(manager);
                memcpy(slot->name,name,sizeof(name));slot->valid=true;}
        }
        if (isPlayer || wanted || (!isPlayer && !g_template.valid))
        {
            Template& captured = isPlayer ? g_playerTemplate : g_template;
            memcpy(captured.request, copy, kRequestSize);
            captured.id = U32(copy, kReqId);
            captured.entityId = entityId;
            captured.manager = reinterpret_cast<uintptr_t>(manager);
            memcpy(captured.name, name, sizeof(name));
            captured.valid = true;
        }
        ReleaseSRWLockExclusive(&g_templateLock);
    }
    // The second Alien comes in the vents, as the game's own do: at a place where one has been, with the entity's own "is_backstage" (+4D).
    if (float at[3]{}; !g_ownRequest && SafeCopy(request, copy, sizeof(copy)) && second_alien_gate::Place(U32(copy, kReqComposite), U32(copy, kReqEntity), at))
    {
        memcpy(copy + kReqPosition, at, 12);
        copy[kReqIsBackstage] = 1;
        AIMP_INFO("create request: the second Alien, in the vents at (%.2f,%.2f,%.2f)", at[0], at[1], at[2]);
        g_original(manager, id, entityId, copy);
        return;
    }
    if (float at[3]{}; !g_ownRequest && SafeCopy(request, copy, sizeof(copy)) && crowd_test::Place(U32(copy, kReqComposite), U32(copy, kReqEntity), at))      // twin only
    {
        memcpy(copy + kReqPosition, at, 12);
        g_original(manager, id, entityId, copy);
        return;
    }
    // [spawn] alien_entry = reception: this endpoint's own host-driven spawn of the authored M07
    // Xenomorph enters at the level's Alien entry (authored_alien_policy.h), not its origin position.
    const auto& alien = authored_alien::Candidate();
    if (!g_ownRequest && Config::Get().spawnAlienEntry == "reception" && authored_alien::HasCandidate() &&
        authored_alien::HasEntry() && SafeCopy(request, copy, sizeof(copy)) &&
        U32(copy, kReqComposite) == alien.leaf && U32(copy, kReqEntity) == alien.parent &&
        NpcLifecycleNativeSpawnPending(alien.leaf, alien.parent))
    {
        memcpy(copy + kReqPosition, authored_alien::Entry(), 12);
        memcpy(copy + kReqYaw, &authored_alien::Entry()[3], 4);
        AIMP_INFO("create request: [spawn] alien_entry=reception places the authored Xenomorph at (%.2f,%.2f,%.2f)",
                  authored_alien::Entry()[0], authored_alien::Entry()[1], authored_alien::Entry()[2]);
        g_original(manager, id, entityId, copy);
        return;
    }
    g_original(manager, id, entityId, request);
    // Clothes and space suits: another player body in the same world (game/player_swap.h). Only a load makes a new generation.
    if (nativePlayer && !PlayerSwapBirth()) InterlockedIncrement(&g_playerGeneration);
}

} // namespace

void CharacterSpawnInstallHooks()
{
    if (g_hooked) return;
    const uintptr_t base = Base();

    // RequestCreate's prologue up to and including its call to the message
    // builder. The call is relative, so nothing here depends on the load address.
    static const uint8_t kEntry[] = {
        0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x81,0xEC,0x3C,0x01,0x00,0x00,0x8B,0x45,0x10,0x56,
        0x50,0x8B,0x40,0x14,0x50,0x51,0x8B,0xF1,0x8B,0x4D,0x08,0x8B,0xC4,0x89,0x08,0x8D,
        0x4C,0x24,0x1C,0x89,0x64,0x24,0x18,0xE8,0x04,0xFA,0xFD,0xFF };
    // The destroy receive dispatcher: 0x14-byte frame, one dword copied.
    static const uint8_t kDispatch[] = { 0x55,0x8B,0xEC,0x56,0x57,0xB8,0x14,0x00,0x00,0x00,0xE8 };

    uint8_t actual[sizeof(kEntry)] = {};
    if (!SafeCopy(reinterpret_cast<const void*>(base + kRequestCreate), actual, sizeof(kEntry)) ||
        memcmp(actual, kEntry, sizeof(kEntry)) != 0 ||
        !SafeCopy(reinterpret_cast<const void*>(base + kDestroyRecvFn), actual, sizeof(kDispatch)) ||
        memcmp(actual, kDispatch, sizeof(kDispatch)) != 0)
    {
        AIMP_WARN("spawn: executable signature mismatch; RequestCreate hook not installed");
        return;
    }

    g_hooked = HookFunction(reinterpret_cast<void*>(base + kRequestCreate),
                            reinterpret_cast<void*>(&RequestCreateHook),
                            reinterpret_cast<void**>(&g_original));
    if (g_hooked)
        CloneRuntimeInstall();
    if (g_hooked)
        AIMP_INFO("spawn: Num6=NPC clone, Ctrl+9=player assets, Ctrl+Shift+9=full-body test (Ellen/Samuels/Ricardo if registered), Num7=despawn, Num8=puppet test; numpad requires Num Lock");
    else
        AIMP_WARN("spawn: failed to hook RequestCreate");
}

static std::atomic<bool> g_copySuited{false};
bool CharacterSpawnCopySuited(){return g_copySuited.load(std::memory_order_relaxed);}
static void CharacterSpawnRequestImpl(bool playerAsNpc, bool fullBody, const char* capturedType,
                                     FullBodyAppearance requestedAppearance, bool fullPlayer=false,
                                     const float* remoteRoot=nullptr,float remoteYaw=0,
                                     FullPlayerAppearance playerAppearance=FullPlayerAppearance::FirstPerson,
                                     bool appearanceFallback=false)
{
    if(fullBody && !playerAsNpc)return;
    if(fullPlayer && fullBody){
        // The NPC triplet's anim_set (TAYLOR) lacks the FP blend
        // sets that THE_PLAYER acts instantiate (null at 2A1B90 -> 2A7530+39).
        AIMP_WARN("full-player copy: NPC asset triplet refused for THE_PLAYER; use an appearance that keeps the player anim set");return;
    }
    if(remoteRoot&&(!fullPlayer||!playerAsNpc||fullBody||!FullPlayerSpawnTransformValid(remoteRoot,remoteYaw))){
        AIMP_WARN("full-player copy: invalid remote spawn transform; native contexts not consumed");return;
    }
    RefreshSpawnLifecycle();
    if (!g_hooked)   { AIMP_WARN("spawn: hook not installed; nothing to call"); return; }
    if (g_poisoned)  { AIMP_WARN("spawn: an earlier engine call faulted; refusing to try again this session"); return; }
    if (EntityDragActive()) { AIMP_WARN("spawn: release the drag probe (,) first"); return; }
    Template selected = {};
    AcquireSRWLockShared(&g_templateLock);
    selected = playerAsNpc ? g_playerTemplate : g_template;
    if(capturedType) {
        selected={};
        for(const auto& t:g_agentTemplates)
            if(t.valid && _stricmp(t.name,capturedType)==0){selected=t;break;}
    }
    ReleaseSRWLockShared(&g_templateLock);
    if (!selected.valid)
    {
        AIMP_WARN("spawn: no %s request captured; load a save first (no fallback template used)", playerAsNpc ? "PLAYER" : "NPC");
        return;
    }
    const uintptr_t playerBaseline = playerAsNpc ? player_baseline::Resolve(Base(), selected.id, SafeReadPtr, true) : 0;
    if (playerAsNpc && !playerBaseline) {
        AIMP_WARN("spawn: native player baseline is not live in the player registry; refusing player-NPC request");
        return;
    }
    if (!remoteRoot&&!GameState::Get().CameraValid()) { AIMP_WARN("spawn: no camera pose yet"); return; }
    if (g_lastSpawnedId)
    {
        AIMP_WARN("spawn: id %u is still outstanding; press Num7 first (one experimental clone at a time)",
                  g_lastSpawnedId);
        return;
    }

    const uintptr_t manager = ResolveManager();
    if (!manager)
    {
        AIMP_WARN("spawn: character manager not reachable through the global, or its vtables do not match");
        return;
    }
    if (manager != selected.manager) {
        AIMP_WARN("spawn: captured template belongs to a different manager; reload to capture a current request"); return;
    }

    const Config& cfg = Config::Get();
    uint8_t req[kRequestSize];
    memcpy(req, selected.request, kRequestSize);

    FullBodyAppearance appearance=FullBodyAppearance::Ellen;
    FullBodyAssets assets{};
    if(fullBody) {
        bool available=false;
        const FullBodyAppearance candidates[]={FullBodyAppearance::Taylor,FullBodyAppearance::Ellen,FullBodyAppearance::Samuels,FullBodyAppearance::Ricardo};
        for(auto candidate:candidates) {
            if(requestedAppearance!=FullBodyAppearance::Automatic&&requestedAppearance!=candidate)continue;
            GetFullBodyAssets(candidate,assets);
            available=FullBodyTemplateAvailable(assets.displayTemplate);
            AIMP_INFO("full-body preflight: %s display=%08X registered=%d",assets.name,assets.displayTemplate,available);
            if(available){appearance=candidate;break;}
        }
        if(!available) {
            AIMP_WARN("full-body: no allowlisted display template is registered in this level; nothing spawned");return;
        }
        // Validate the captured request before consuming an engine request ID.
        if(!PrepareFullBodyRequest(selected.request,req,1,appearance,true)) {
            AIMP_WARN("full-body: source is not the supported FEMALEFP/1ST_PERSON player request; nothing spawned");return;
        }
        selected.entityId=assets.displayTemplate;
    }
    // Full-player appearance preflight, before an engine request id or the
    // single native-context attempt is consumed. Only the display template and
    // the reference skeleton change; anim_set/anim_tree_set stay the player's.
    FullPlayerAppearance playerLook=FullPlayerAppearance::FirstPerson;
    if(fullPlayer) {
        // [spawn] remote_appearance = auto: the first complete human this level has, Taylor first
        // (full_player_appearance.h), else first_person (this PC's own data).
        FullPlayerAppearance concrete=playerAppearance;const char* autoArchive="";
        FullPlayerAppearanceAssets suit{};
        const bool suitElsewhere=FullPlayerAppearanceIsSuit(playerAppearance)&&GetFullPlayerAppearanceAssets(playerAppearance,suit)&&!FullBodyTemplateAvailable(suit.displayTemplate);
        if(playerAppearance==FullPlayerAppearance::Auto||suitElsewhere){
            const auto archive=tech_comms_scope::InstalledArchive(ModuleDir());
            const char* level=active_level::Manifest().level;
            const bool packaged=LevelPackageServed(level);
            const bool taylorTrusted=archive==tech_comms_scope::ArchiveKind::Taylor||packaged||std::strcmp(level,"TECH_COMMS")!=0;
            const auto pick=ResolveFullPlayerAppearanceAuto(archive,taylorTrusted,[](uint32_t id){return FullBodyTemplateAvailable(id);});
            concrete=pick.appearance;autoArchive=tech_comms_scope::ArchiveKindName(archive);
            AIMP_INFO("full-player appearance auto: level %s package=%d TECH_COMMS COMMANDS.PAK=%s -> %s (%s)",
                level,packaged,autoArchive,FullPlayerAppearanceName(concrete),pick.reason);
        }
        if(concrete==FullPlayerAppearance::Taylor&&FullPlayerRecipeIsSuit(selected.request)){
            concrete=FullPlayerSuited(concrete,cfg.remoteSuit,true,selected.entityId,copy_overlap::Level(active_level::Manifest().level),[](uint32_t id){return FullBodyTemplateAvailable(id);});
            AIMP_INFO("full-player appearance: the player wears the space suit (display %08X), remote_suit=%d -> %s",selected.entityId,int(cfg.remoteSuit),FullPlayerAppearanceName(concrete));
        }
        FullPlayerAppearanceAssets wanted{};
        const bool known=GetFullPlayerAppearanceAssets(concrete,wanted);
        const bool recipeFp=FullPlayerRecipeIsFirstPerson(selected.request);
        const bool registered=known&&wanted.displayTemplate&&FullBodyTemplateAvailable(wanted.displayTemplate);
        const auto choice=ChooseFullPlayerAppearance(concrete,recipeFp,registered,appearanceFallback);
        AcquireSRWLockExclusive(&g_templateLock);
        g_appearance={};g_appearance.attempted=true;g_appearance.requested=playerAppearance;
        g_appearance.applied=choice.appearance;g_appearance.reason=choice.reason;
        g_appearance.fallback=choice.fellBack;g_appearance.refused=choice.refused;
        g_appearance.autoArchive=autoArchive;g_appearance.autoChoice=concrete;
        ReleaseSRWLockExclusive(&g_templateLock);
        if(concrete!=FullPlayerAppearance::FirstPerson)
            AIMP_INFO("full-player appearance preflight: requested=%s display=%08X registered=%d recipe_first_person=%d -> %s (%s)%s",
                FullPlayerAppearanceName(concrete),wanted.displayTemplate,registered,recipeFp,
                FullPlayerAppearanceName(choice.appearance),choice.reason,choice.fellBack?" FALLBACK":"");
        if(choice.refused) {
            AIMP_WARN("full-player appearance: %s refused (%s); nothing submitted, native contexts not consumed",
                FullPlayerAppearanceName(concrete),choice.reason);return;
        }
        playerLook=choice.appearance;g_copySuited.store(FullPlayerAppearanceIsSuitTaylor(playerLook),std::memory_order_relaxed);
    }

    // Same allocator the entity code uses: the counter's old value is the id.
    const uint32_t id = static_cast<uint32_t>(InterlockedExchangeAdd(
        reinterpret_cast<volatile LONG*>(Base() + kRequestIdCounter), 1));
    PutU32(req, kReqId, id);
    if(fullBody) {
        if(!PrepareFullBodyRequest(selected.request,req,id,appearance,true))return;
        AIMP_INFO("full-body: %s display=%08X anim=%08X skeleton=%08X via native resource instantiation; visual/rig compatibility is experimental",
            assets.name,assets.displayTemplate,assets.animation,assets.skeleton);
    } else if (playerAsNpc) PreparePlayerNpcRequest(selected.request, req, id);
    if(fullPlayer) {
        if(!(remoteRoot?PrepareFullPlayerCopyAt(selected.request,req,id,remoteRoot,remoteYaw):
                       PrepareFullPlayerCopy(selected.request,req,id))) {
            AIMP_WARN("full-player copy: source is not the captured native THE_PLAYER recipe");return;
        }
        // Request +4/+8 reach the weapon controller's init 39DE70 as param_3[0]/[1] (3D3B50 -> body factory 3D0470(record, request) ->
        // 3CF2E0(request+4) -> 3CC400 -> 39DE70): the Player_Torch_Light and Equipment\Medipen entities of the captured local player. The
        // copy never gets them (own_equipment.h): its construction sent the own player's burning light "hide", and its removal marked both
        // for destruction (3AC7C0), so the own player had no flashlight any more until its next load.
        // Zero will not do: 39DE70 then builds a second Player_Torch_Light, which is the whole player-torch script (global torch events,
        // VariableThePlayer, battery) and renders nothing for the copy. An id that names nothing leaves both
        // out. The copy's light is full_player_torch.cpp's.
        AIMP_INFO("full-player copy: captured recipe torch light %08X medipen %08X stay the own player's; the copy gets neither",
            U32(selected.request,4),U32(selected.request,8));
        PutU32(req,4,own_equipment::kNoEntity);PutU32(req,8,own_equipment::kNoEntity);
        uint32_t lookEntity=0;
        if(!ApplyFullPlayerAppearance(selected.request,req,playerLook,selected.entityId,lookEntity)) {
            AIMP_WARN("full-player appearance: %s does not fit the captured recipe; nothing submitted, native contexts not consumed",
                FullPlayerAppearanceName(playerLook));return;
        }
        selected.entityId=lookEntity;
        AcquireSRWLockExclusive(&g_templateLock);
        g_appearance.display=selected.entityId;g_appearance.skeleton=U32(req,0x20);g_appearance.animSet=U32(req,0x14);
        ReleaseSRWLockExclusive(&g_templateLock);
        if(playerLook!=FullPlayerAppearance::FirstPerson)
            AIMP_INFO("full-player appearance: %s display=%08X skeleton=%08X/%08X kept anim_set=%08X anim_tree_set=%08X (player acts need 1ST_PERSON blend sets); retargeting is a live visual check",
                FullPlayerAppearanceName(playerLook),selected.entityId,U32(req,0x20),U32(req,0x24),U32(req,0x14),U32(req,0x18));
        // The admitted copy takes its private CATHODE Character's script pair
        // (full_player_identity.h) instead of the synthetic A1A0xxxx one: the
        // engine registers the body under a pair that resolves to a Character.
        uint32_t identityPair[2]{};
        if(remoteRoot&&FullPlayerIdentityPair(CharacterSpawnGeneration(),identityPair)){
            PutU32(req,kReqComposite,identityPair[0]);PutU32(req,kReqEntity,identityPair[1]);
            AIMP_INFO("full-player copy: create request carries the private Character pair %08X/%08X",identityPair[0],identityPair[1]);
        }
        const uint32_t key[]={U32(req,kReqComposite),U32(req,kReqEntity)};
        if(!FullPlayerCopyArm(id,key,CharacterSpawnGeneration(),playerBaseline)) {
            AIMP_WARN("full-player copy: isolation preflight refused; no request submitted (single attempt per process)");return;
        }
    }

    // A fresh entity id gives the body a script identity no COMMANDS.PAK node
    // owns. The spawn handler looks the pair up (0x395BC0), finds nothing, and
    // leaves every existing binding alone; the base constructor only stores
    // the pair at body+0x54. "reuse" keeps the template's pair, which redirects
    // that Joe's script binding to the new body -- kept for comparison only.
    const bool fresh = capturedType || playerAsNpc || cfg.spawnIdentity != "reuse";
    if (fresh && !playerAsNpc) PutU32(req, kReqEntity, 0xA1A00000u | (id & 0xFFFFu));

    // With the handle cleared, the receive handler (0x3B7A10) takes its other
    // path: it resolves the composite entity by the 4-byte id passed with the
    // request and calls 0x524B60 to instantiate a fresh entity for this
    // character, instead of binding the body to the Joe's existing entity.
    const bool dropHandle = capturedType || playerAsNpc || cfg.spawnHandle != "keep";
    if (dropHandle)
    {
        PutU32(req, kReqHandle, 0);
        req[kReqHandleOk] = 0;
    }

    if(!remoteRoot){
        const PlayerPose lp = GameState::Get().LocalPose();
        const float fx = std::sin(lp.yaw), fz = std::cos(lp.yaw);
        // Manual diagnostics retain the historical camera-relative placement.
        // The remote path already supplied its exact observed root/yaw before
        // arming; do not replace them with a camera-height or wall-facing guess.
        PutF32(req,kReqPosition,lp.position.x+fx*cfg.spawnDistance);
        PutF32(req,kReqPosition+4,lp.position.y-1.65f);
        PutF32(req,kReqPosition+8,lp.position.z+fz*cfg.spawnDistance);
        PutU32(req,kReqPosition+12,0);PutF32(req,kReqYaw,lp.yaw+3.14159265f);
    }
    const float pos[3]={F32(req,kReqPosition),F32(req,kReqPosition+4),F32(req,kReqPosition+8)};
    req[kReqIsPlayer] = fullPlayer?1:0;

    AIMP_INFO("spawn: requesting id=%u type=%s pair=%08X/%08X (%s) entity=%08X handle=%08X/%s at (%.2f,%.2f,%.2f) height from %s",
              id, reinterpret_cast<const char*>(req + kReqTypeName), U32(req, kReqComposite), U32(req, kReqEntity),
              fresh ? "fresh" : "reused", selected.entityId, U32(req, kReqHandle),
              dropHandle ? "dropped" : "kept", pos[0], pos[1], pos[2],
              remoteRoot ? "admitted remote native root" : "camera minus 1.65m");

    g_playerNpcTest = playerAsNpc;
    if (playerAsNpc) {
        ArmSpawnFaultCapture(id);
        g_playerBaselineId = selected.id;
        // Rearming the diagnostic trace intentionally discards old creations;
        // it must not be the source of the real player's persistent identity.
        g_playerBaselineBody = playerBaseline;
        AIMP_INFO("player-derived experiment: source id=%u body=%08X template=%s -> new id=%u; is_player=%u profile=%s, independent handle requested; appearance=%s, behavior unverified",
            selected.id, (unsigned)g_playerBaselineBody, selected.name, id, req[kReqIsPlayer],fullPlayer?"THE_PLAYER":"CUTSCENE",
            fullPlayer?FullPlayerAppearanceName(playerLook):fullBody?assets.name:"original FP");
    }
    // The factory trace then records this creation as #1.
    CharacterSpawnTraceRearm();

    // The instantiate step (0x524B60) only builds node objects behind a new
    // instance handle if the template lookup at 0x524610 finds the template in
    // the registry's current template range (+0x18 start, +0x1C count). Log
    // that lookup for the clone's template, since the entity list did not
    // grow across the previous request.
    LogTemplateLookup(selected.entityId);

    // Entity list size before and after: the receive handler instantiates the
    // clone's entity from the composite template, and the delta says whether
    // that brought children (lights, colliders) with it.
    const uint32_t entitiesBefore = RegistryEntityCount();
    if (playerAsNpc) {
        const uint32_t pair[] = {U32(req, kReqComposite), U32(req, kReqEntity)};
        CloneRuntimeArm(id, pair);
    }
    g_ownRequest = true;
    const bool ok = CallRequestCreate(manager, id, selected.entityId, req);
    g_ownRequest = false;
    AIMP_INFO("spawn: entity list %u -> %u entries across the request", entitiesBefore, RegistryEntityCount());
    if (!ok)
    {
        CloneRuntimeClear();
        g_poisoned = true;
        AIMP_ERR("spawn: RequestCreate faulted with %08X at %08X (AI.exe+%08X); no further attempts",
                 (unsigned)g_faultCode, (unsigned)g_faultAddress,
                 (unsigned)(g_faultAddress >= Base() ? g_faultAddress - Base() : 0));
        return;
    }
    g_lastSpawnedId = id;
    g_lastSpawnKeptHandle = !dropHandle;
    g_verifyFrames = 0;
    if (!cfg.showCharacters)
        AIMP_INFO("spawn: turn on character markers (') so the population is rescanned and counted");
    AIMP_INFO("spawn: request accepted; the engine acknowledges on a later tick, then the factory trace should log body creation");
}

void CharacterSpawnRequest(bool playerAsNpc,bool fullBody,const char* capturedType){
    CharacterSpawnRequestImpl(playerAsNpc,fullBody,capturedType,FullBodyAppearance::Automatic);
}
void CharacterSpawnFullBody(FullBodyAppearance appearance){
    FullBodyAssets assets{};
    if(!GetFullBodyAssets(appearance,assets)){AIMP_WARN("full-body: unknown explicit appearance; nothing spawned");return;}
    CharacterSpawnRequestImpl(true,true,nullptr,appearance);
}
static FullPlayerAppearance ConfiguredFullPlayerAppearance(){
    FullPlayerAppearance appearance=FullPlayerAppearance::FirstPerson;
    // Config::Load already normalized unknown spellings to first_person.
    if(!ParseFullPlayerAppearance(Config::Get().remoteAppearance.c_str(),appearance))
        appearance=FullPlayerAppearance::FirstPerson;
    return appearance;
}
void CharacterSpawnFullPlayerCopy(FullPlayerAppearance appearance){
    CharacterSpawnRequestImpl(true,false,nullptr,FullBodyAppearance::Automatic,true,nullptr,0,appearance,false);
}
void CharacterSpawnFullPlayerCopyConfigured(){
    CharacterSpawnFullPlayerCopy(ConfiguredFullPlayerAppearance());
}
void CharacterSpawnFullPlayerCopyAt(const float root[3],float yaw){
    if(!FullPlayerSpawnTransformValid(root,yaw))return;
    CharacterSpawnRequestImpl(true,false,nullptr,FullBodyAppearance::Automatic,true,root,yaw,
                              ConfiguredFullPlayerAppearance(),true);
}

void CharacterSpawnDespawn()
{
    if(FullPlayerRemoteGetSnapshot().active){FullPlayerRemoteClear();return;}
    RefreshSpawnLifecycle();
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("despawn: native walk cancellation queued; press Num7 again once stopped");return;}
    if (!g_lastSpawnedId) { AIMP_WARN("despawn: nothing spawned by Num6 is outstanding"); return; }
    if (g_poisoned)       { AIMP_WARN("despawn: an earlier engine call faulted; refusing"); return; }
    const uintptr_t base = Base();
    const uintptr_t manager = ResolveManager();
    if (!manager) { AIMP_WARN("despawn: character manager not reachable"); return; }

    uintptr_t fn = 0, ctx = 0;
    if (!SafeReadPtr(base + kDestroyRecvFnSlot, &fn) || !SafeReadPtr(base + kDestroyRecvCtxSlot, &ctx) ||
        fn != base + kDestroyRecvFn || ctx != manager + 0xC)
    {
        AIMP_WARN("despawn: destroy message descriptor does not point at the live manager (fn=%08X ctx=%08X)",
                  (unsigned)fn, (unsigned)ctx);
        return;
    }

    const uint32_t id = g_lastSpawnedId;

    // Destroying a body that shares the template Joe's entity corrupts that
    // Joe's proxy (crashes at 0x619B06 and 0x5CC7EF in two runs). Until the
    // clone has an entity of its own, only the level unload may remove it.
    if (g_lastSpawnKeptHandle && Config::Get().spawnIdentity != "unsafe-despawn")
    {
        AIMP_WARN("despawn: refused; id=%u shares the template Joe's entity and destroying it crashes the game. Reload the level instead.", id);
        return;
    }

    // With a dropped handle the clone owns its entity and the plain destroy
    // is clean (verified: record slot released, tracker back to eight, and a
    // second clone spawned into the same slot). The unlink experiment below
    // only ever ran for the shared-entity case and did not save it; it is
    // kept behind the same unsafe switch for comparison and touches a field
    // at body+0x818 whose meaning is not established.
    const uintptr_t body = CharacterSpawnTraceBodyForId(id);
    uintptr_t vtable = 0, bodyId = 0;
    if (!body || !SafeReadPtr(body, &vtable) || vtable != base + kBodyVTable ||
        !SafeReadPtr(body + kBodyRequestId, &bodyId) || bodyId != id)
    {
        AIMP_WARN("despawn: body for id=%u not verified (body=%08X vtable=%08X bodyId=%u); refusing",
                  id, (unsigned)body, (unsigned)vtable, (unsigned)bodyId);
        return;
    }
    if (g_lastSpawnKeptHandle)
    {
        uintptr_t link = 0;
        const uintptr_t linkAt = body + kBodyComponent + kComponentEntityLink;
        if (!SafeReadPtr(linkAt, &link) || !SafeWritePtr(linkAt, 0))
        {
            AIMP_WARN("despawn: could not clear the entity link at %08X; refusing", (unsigned)linkAt);
            return;
        }
        AIMP_INFO("despawn: cleared body %08X entity link %08X before destroy (unsafe shared-entity experiment)",
                  (unsigned)body, (unsigned)link);
    }

    // The same local delivery the entity's own despawn uses (0x491D4A): the
    // 4-byte destroy message straight into the manager's handler at +0xC.
    StopPuppet();
    AIMP_INFO("despawn: sending destroy for id=%u", id);
    CloneRuntimeClear();
    if (!CallDispatch(fn, ctx, &id))
    {
        g_poisoned = true;
        AIMP_ERR("despawn: destroy dispatch faulted with %08X at %08X", (unsigned)g_faultCode, (unsigned)g_faultAddress);
        return;
    }
    g_lastSpawnedId = 0;
    g_verifyFrames = 0;
}

// Twin only: the same destroy message, but nobody here is told: what the engine does when it takes a body away by itself.
bool CharacterSpawnTwinDestroy()
{
    const uintptr_t base = Base(), manager = ResolveManager();
    uintptr_t fn = 0, ctx = 0;
    const uint32_t id = g_lastSpawnedId;
    if (!id || g_poisoned || g_lastSpawnKeptHandle || !manager || !SafeReadPtr(base + kDestroyRecvFnSlot, &fn) ||
        !SafeReadPtr(base + kDestroyRecvCtxSlot, &ctx) || fn != base + kDestroyRecvFn || ctx != manager + 0xC)
        return false;
    return CallDispatch(fn, ctx, &id);
}

void CharacterSpawnPuppetToggle()
{
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("puppet: native walk cancellation queued; no root test armed");return;}
    if(g_peerPuppet.active){StopPuppet();AIMP_INFO("peer puppet: cancelled by Num8");return;}
    RefreshSpawnLifecycle();
    if (ClonePhysicsActive()) { StopPuppet(); AIMP_INFO("puppet: native physics test cancelled"); return; }
    if (g_puppet) { StopPuppet(); AIMP_INFO("puppet: off"); return; }
    if (!g_lastSpawnedId) { AIMP_WARN("puppet: nothing spawned by Num6 to drive"); return; }
    if (g_poisoned || g_lastSpawnKeptHandle || EntityDragActive()) {
        AIMP_WARN("puppet: requires an independent clone, no engine fault, and drag disabled"); return;
    }
    if (WriteWatchActive()) { AIMP_WARN("puppet: another write watch is active; wait for it to finish"); return; }
    const uintptr_t body = CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    uintptr_t vt = 0, id = 0;
    if (!body || !SafeReadPtr(body, &vt) || vt != Base() + kBodyVTable ||
        !SafeReadPtr(body + kBodyRequestId, &id) || id != g_lastSpawnedId) {
        AIMP_WARN("puppet: clone identity is not valid"); return;
    }
    if(!ReadCloneMovementIdentity(Base(),body,g_lastSpawnedId,MovementReadWord,g_puppetIdentity)) {
        AIMP_WARN("puppet: not armed; clone must be living, independently owned and outside a paired/terminal action");return;
    }
    g_puppet = true;
    g_puppetSample = false;
    // 0x470 is a sampled animated bone, not the body's root. The native
    // animator update (2A4F10 -> 37B120) consumes Character+0x70 for root X/Z.
    if (!SafeCopy(reinterpret_cast<const void*>(body + 0x70), g_puppetOrigin, sizeof(g_puppetOrigin))) {
        StopPuppet(); AIMP_WARN("puppet: root position unreadable"); return;
    }
    for (float value : g_puppetOrigin) {
        if (!std::isfinite(value) || std::fabs(value) > 100000.0f) {
            StopPuppet(); AIMP_WARN("puppet: root position invalid; no writes made"); return;
        }
    }
    const PlayerPose local = GameState::Get().LocalPose();
    g_puppetAxis[0] = std::cos(local.yaw);
    g_puppetAxis[1] = 0.0f;
    g_puppetAxis[2] = -std::sin(local.yaw);
    g_puppetWatchStart = g_puppetReportAt = GetTickCount();
    g_puppetWatching = WriteWatchArm(body + 0x70, "clone root producer");
    if (g_playerNpcTest) CloneAnimationBegin(g_playerBaselineId,g_playerBaselineBody,g_lastSpawnedId,body);
    AIMP_INFO("puppet: root anchor=(%.3f,%.3f,%.3f)", g_puppetOrigin[0],g_puppetOrigin[1],g_puppetOrigin[2]);
    AIMP_INFO("puppet: ON id=%u; root-input test at +70, two-second observation then +/-0.75m world-anchored motion; collision/visual movement unverified", g_lastSpawnedId);
}

void CharacterSpawnPhysicsToggle()
{
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("clone physics: native walk cancellation queued; no velocity test armed");return;}
    RefreshSpawnLifecycle();
    if (ClonePhysicsActive()) { StopPuppet(); return; }
    StopPuppet();
    if (!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
        EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid()) {
        AIMP_WARN("clone physics: not armed playerNpc=%d cloneId=%u fault=%d sharedHandle=%d drag=%d watch=%d camera=%d; spawn first, release keys, then Ctrl+top-row8",
            g_playerNpcTest,g_lastSpawnedId,g_poisoned,g_lastSpawnKeptHandle,EntityDragActive(),WriteWatchActive(),GameState::Get().CameraValid()); return;
    }
    const uintptr_t body=CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    if (body==g_playerBaselineBody || !ClonePhysicsBegin(g_lastSpawnedId,body,GameState::Get().LocalPose().yaw))
        AIMP_WARN("clone physics: not armed; needs a living independent clone outside paired/terminal actions and a valid controller/signature");
}

void CharacterSpawnWalkToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(CloneWalkBusy()){CloneWalkCancel();return;}
    StopPuppet();
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid() ||
       !CloneWalkQueue(g_lastSpawnedId,CharacterSpawnTraceBodyForId(g_lastSpawnedId)))
        AIMP_WARN("clone walk: not queued; requires a fresh living idle clone with its own steering, valid focus/camera, no drag/watch/fault");
}

void CharacterSpawnStanceToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid() ||
       !CloneStanceQueue(g_lastSpawnedId,CharacterSpawnTraceBodyForId(g_lastSpawnedId)))
        AIMP_WARN("clone stance: requires living independent idle/moving clone, own behavior stack, no paired action or forced-low stand");
}

void CharacterSpawnDriveToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("clone drive: cancellation queued");return;}
    StopPuppet();
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid() ||
       !CloneDriveArm(g_lastSpawnedId,CharacterSpawnTraceBodyForId(g_lastSpawnedId)))
        AIMP_WARN("clone drive: requires a fresh living idle clone, own steering, game focus/camera and no competing probe");
}

void CharacterSpawnPoseToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(ClonePoseActive()){ClonePoseClear();return;}
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("bone loopback: drive cancellation queued; release keys then retry");return;}
    StopPuppet();
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid() ||
       !ClonePoseBegin(g_lastSpawnedId,CharacterSpawnTraceBodyForId(g_lastSpawnedId)))
        AIMP_WARN("bone loopback: requires living independent clone, matching source bones and valid camera/focus");
}

void CharacterSpawnSightToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(CloneSightActive()){CloneSightClear();return;}
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid() ||
       !CloneSightBegin(g_lastSpawnedId,CharacterSpawnTraceBodyForId(g_lastSpawnedId)))
        AIMP_WARN("clone sight: requires active local or peer bone replay and an independent living clone; enable pose playback first");
}

void CharacterSpawnPeerPoseToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(ClonePoseActive()){ClonePoseClear();CloneSightClear();return;}
    uint64_t peer=CharacterSpawnBoundPeer();
    if(!peer){
        const double now=NowSeconds();unsigned count=0;
        for(const auto& remote:GameState::Get().Remotes())if(remote.active&&!remote.synthetic&&remote.hasPose&&now-remote.recvTime<=.75){peer=remote.id;++count;}
        if(count!=1){AIMP_WARN("peer bone replay: requires exactly one real peer, or a Ctrl+0 peer binding");return;}
    }
    if(CloneWalkBusy()||!g_playerNpcTest||!g_lastSpawnedId||g_poisoned||g_lastSpawnKeptHandle||
       EntityDragActive()||WriteWatchActive()||!GameState::Get().CameraValid()||
       !ClonePosePeerBegin(g_lastSpawnedId,CharacterSpawnTraceBodyForId(g_lastSpawnedId),peer))
        AIMP_WARN("peer bone replay: requires fresh admitted avatar packets, matching rig, idle independent clone; no native world effects replayed");
    // Do not StopPuppet here: an explicitly selected Ctrl+0 root binding may
    // coexist. Switching sources requires re-arming sight for the new binding.
    CloneSightClear();
}

void CharacterSpawnStrugglePulse() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    RefreshSpawnLifecycle();
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid())return;
    StopPuppet(false);
    const uintptr_t body=CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    if(!CloneStrugglePulse(g_lastSpawnedId,body,g_playerBaselineId,g_playerBaselineBody))
        AIMP_INFO("clone struggle: no pulse queued; requires fresh clone as active living grapple victim with open native mash window");
}

void CharacterSpawnPlayerAttackToggle() {
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("clone player-attack: walk cancellation queued; press Ctrl+7 again once stopped");return;}
    RefreshSpawnLifecycle();
    if(ClonePlayerAttackActive()){ClonePlayerAttackClear();AIMP_INFO("clone player-attack: OFF by Ctrl+7; existing action not cancelled");return;}
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive() || !GameState::Get().CameraValid())return;
    StopPuppet();
    const uintptr_t body=CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    uint8_t paired=0;
    if(!body || !SafeCopy(reinterpret_cast<void*>(body+0x297),&paired,1) || paired ||
       !ClonePlayerAttackArm(g_lastSpawnedId,body,g_playerBaselineId,g_playerBaselineBody))
        AIMP_WARN("clone player-attack: not armed; requires living independent clone before an attack starts");
}

uint64_t CharacterSpawnBoundPeer() {return g_renderBoundPeer.load(std::memory_order_relaxed);}

void CharacterSpawnPeerToggle(bool localReplay)
{
    if(const auto remote=FullPlayerRemoteGetSnapshot();remote.active||remote.restartRequired){AIMP_WARN("clone diagnostic refused: remote player owns native input/presentation or requires process restart");return;}
    if(CloneWalkBusy()){CloneWalkCancel();AIMP_INFO("peer puppet: native walk cancellation queued; no peer writer armed");return;}
    RefreshSpawnLifecycle();
    if(g_peerPuppet.active || CharacterSpawnBoundPeer()){StopPuppet();AIMP_INFO("peer puppet: off; clone retained");return;}
    if(!g_playerNpcTest || !g_lastSpawnedId || g_poisoned || g_lastSpawnKeptHandle ||
       EntityDragActive() || WriteWatchActive()) {AIMP_WARN("peer puppet: requires fresh independent Ctrl+9 clone and no competing probe");return;}
    const uintptr_t body=CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    uintptr_t vt=0,id=0,link=0,originalLink=0,mode=0;
    uint8_t paired=0;float root[3]={};
    if(!ReadCloneMovementIdentity(Base(),body,g_lastSpawnedId,MovementReadWord,g_peerIdentity) ||
       !body || body==g_playerBaselineBody || !InCloneControllerSlot(body) || !SafeReadPtr(body,&vt) || vt!=Base()+kBodyVTable ||
       !SafeReadPtr(body+0x50,&id) || id!=g_lastSpawnedId ||
       !SafeReadPtr(body+0x7C8,&link) || !link ||
       player_baseline::Resolve(Base(),g_playerBaselineId,SafeReadPtr)!=g_playerBaselineBody ||
       !SafeReadPtr(g_playerBaselineBody+0x7C8,&originalLink) || !originalLink || link==originalLink ||
       !SafeReadPtr(body+0x2CF0,&mode) || mode==5 || mode==9 ||
       !SafeCopy(reinterpret_cast<void*>(body+0x297),&paired,1) || paired ||
       !SafeCopy(reinterpret_cast<void*>(body+0x70),root,sizeof(root))) {
        AIMP_WARN("peer puppet: identity unavailable or clone is in an interaction/terminal mode; spawn a fresh clone");return;
    }
    PlayerPose source; uint64_t peerId=0;const double now=NowSeconds();
    if(localReplay){if(!GameState::Get().CameraValid())return;source=GameState::Get().LocalPose();}
    else {
        unsigned found=0;
        for(const auto& peer:GameState::Get().Remotes()) {
            if(peer.active && !peer.synthetic && peer.hasPose && peer.recvTime<=now && now-peer.recvTime<=0.75){source=peer.pose;peerId=peer.id;++found;}
        }
        if(found!=1){AIMP_WARN("peer puppet: needs exactly ONE real peer with fresh poses (found %u); Ctrl+Shift+0 runs local replay",found);return;}
    }
    StopPuppet();
    if(!g_peerPuppet.Arm(source.position.x,source.position.z,root[0],root[2],now))return;
    g_peerId=peerId;g_peerLocalReplay=localReplay;g_peerBody=body;g_peerLink=link;
    g_peerOriginalLink=originalLink;g_peerMode=static_cast<uint32_t>(mode);g_peerNextReport=now;
    g_renderBoundPeer.store(peerId,std::memory_order_relaxed);
    AIMP_INFO("peer puppet: ARMED clone=%u body=%08X peer=%llu localReplay=%d mode=%u; anchor-relative XZ, 8m radius, 4m/s; no height/yaw/animation/physics writes; Ctrl+0 cancels",
        g_lastSpawnedId,static_cast<unsigned>(body),static_cast<unsigned long long>(peerId),localReplay,g_peerMode);
}

void CharacterSpawnPuppetTick()
{
    if(g_peerPuppet.active) {
        const double now=NowSeconds();
        auto stop=[](const char* why){StopPuppet(false);AIMP_INFO("peer puppet: stopped (%s); clone retained, Ctrl+0 releases binding",why);};
        uintptr_t vt=0,id=0,link=0,mode=0,originalLink=0;
        uint8_t paired=0;
        CloneMovementIdentity live;
        if(g_poisoned || g_lastSpawnKeptHandle || !g_lastSpawnedId || EntityDragActive() || WriteWatchActive() ||
           !ReadCloneMovementIdentity(Base(),g_peerBody,g_lastSpawnedId,MovementReadWord,live) || !live.Same(g_peerIdentity) ||
           !InCloneControllerSlot(g_peerBody) || !SafeReadPtr(g_peerBody,&vt) || vt!=Base()+kBodyVTable ||
           !SafeReadPtr(g_peerBody+0x50,&id) || id!=g_lastSpawnedId ||
           !SafeReadPtr(g_peerBody+0x7C8,&link) || link!=g_peerLink ||
           player_baseline::Resolve(Base(),g_playerBaselineId,SafeReadPtr)!=g_playerBaselineBody ||
           !SafeReadPtr(g_playerBaselineBody+0x7C8,&originalLink) || originalLink!=g_peerOriginalLink ||
           !SafeReadPtr(g_peerBody+0x2CF0,&mode) || mode!=g_peerMode ||
           !SafeCopy(reinterpret_cast<void*>(g_peerBody+0x297),&paired,1) || paired) {
            stop("identity/action changed or competing writer");return;
        }
        PlayerPose source;
        double received=now;
        if(g_peerLocalReplay) {
            DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
            if(foreground!=GetCurrentProcessId() || !GameState::Get().CameraValid()){stop("local replay lost focus/camera");return;}
            source=GameState::Get().LocalPose();
        } else {
            bool found=false;
            for(const auto& peer:GameState::Get().Remotes()) {
                if(peer.id==g_peerId && !peer.synthetic && peer.active && peer.hasPose){source=peer.pose;received=peer.recvTime;found=true;break;}
            }
            if(!found){stop("peer disconnected");return;}
        }
        float cur[3]={},x=0,z=0;
        if(!SafeCopy(reinterpret_cast<void*>(g_peerBody+0x70),cur,sizeof(cur)) ||
           !g_peerPuppet.Step(source.position.x,source.position.z,received,now,cur[0],cur[2],x,z)) {
            stop("stale packet, range or discontinuity");return;
        }
        if(!SafeCopy(&x,reinterpret_cast<void*>(g_peerBody+0x70),4) ||
           !SafeCopy(&z,reinterpret_cast<void*>(g_peerBody+0x78),4)){stop("root write failed");return;}
        if(now>=g_peerNextReport){g_peerNextReport=now+5;AIMP_INFO("peer puppet: source=%llu localReplay=%d clone=%u root=(%.2f,%.2f,%.2f); XZ only, native interactions take precedence",
            static_cast<unsigned long long>(g_peerId),g_peerLocalReplay,g_lastSpawnedId,x,cur[1],z);}
        return;
    }
    if (!g_puppet) return;
    if (g_poisoned) { StopPuppet(); return; }
    const uintptr_t base = Base();
    const uintptr_t body = CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    uintptr_t vtable = 0, bodyId = 0;
    CloneMovementIdentity live;
    if (!ReadCloneMovementIdentity(base,body,g_lastSpawnedId,MovementReadWord,live) || !live.Same(g_puppetIdentity) ||
        !body || !SafeReadPtr(body, &vtable) || vtable != base + kBodyVTable ||
        !SafeReadPtr(body + kBodyRequestId, &bodyId) || bodyId != g_lastSpawnedId)
    {
        if (g_puppet) AIMP_WARN("puppet: stopped before root write; identity changed, paired action or death; native actor retained");
        StopPuppet();
        return;
    }
    const DWORD now = GetTickCount();
    if (g_puppetWatching) {
        if (now - g_puppetWatchStart < 2000) return;
        WriteWatchDisarm();
        g_puppetWatching = false;
    }
    if (!GameState::Get().CameraValid()) { g_puppetSample = false; return; }

    float cur[3] = {};
    if (!SafeCopy(reinterpret_cast<const void*>(body + 0x70), cur, sizeof(cur)) ||
        !CloneRootInTestRange(g_puppetOrigin,cur)) {
        StopPuppet(); AIMP_WARN("puppet: stopped before root write; native displacement exceeded test range or root unreadable");return;
    }
    // Compare BEFORE overwriting: the previous implementation read immediately
    // after memcpy and reported a meaningless zero drift every time.
    if (g_puppetSample && now - g_puppetReportAt >= 1000) {
        g_puppetReportAt = now;
        const float dx = cur[0] - g_puppetLast[0], dy = cur[1] - g_puppetLast[1], dz = cur[2] - g_puppetLast[2];
        float bone[3] = {};
        SafeCopy(reinterpret_cast<const void*>(body + 0x470), bone, sizeof(bone));
        AIMP_INFO("puppet: next-Present ROOT=(%.2f,%.2f,%.2f) previous target=(%.2f,%.2f,%.2f) drift=%.3fm; sampled bone=(%.2f,%.2f,%.2f); visual/collision confirmation required",
            cur[0], cur[1], cur[2], g_puppetLast[0], g_puppetLast[1], g_puppetLast[2], std::sqrt(dx*dx+dy*dy+dz*dz), bone[0],bone[1],bone[2]);
    }
    // World-anchored input makes independent movement visible even while the
    // user/camera stands still. No height change, walking/navmesh claim, or
    // writes to any native player's state. Bound the experiment to 15 seconds.
    const DWORD elapsed = now - g_puppetWatchStart;
    if (elapsed >= 17000) {
        StopPuppet(); AIMP_INFO("puppet: bounded root-motion test complete; press Num8 to repeat"); return;
    }
    const float seconds = elapsed > 2000 ? (elapsed - 2000) * 0.001f : 0.0f;
    const float offset = 0.75f * std::sin(seconds * 1.2f);
    float target[3] = {g_puppetOrigin[0] + g_puppetAxis[0] * offset, cur[1],
                       g_puppetOrigin[2] + g_puppetAxis[2] * offset};

    // This is the native animator's root input, not its sampled bone output.
    // Still a kinematic experiment: verify the engine doesn't overwrite it and
    // do not claim collision/controller synchronization from a memory read.
    if (!SafeCopy(target, reinterpret_cast<void*>(body + 0x70), sizeof(float)) ||
        !SafeCopy(target + 2, reinterpret_cast<void*>(body + 0x78), sizeof(float))) {
        AIMP_WARN("puppet: position write failed; stopping"); StopPuppet(); return;
    }
    memcpy(g_puppetLast, target, sizeof(target));
    g_puppetSample = true;
}


uint32_t CharacterSpawnGeneration(){return static_cast<uint32_t>(InterlockedCompareExchange(&g_playerGeneration,0,0));}
bool CharacterSpawnRegistered(uintptr_t body,uint32_t id){
    if(!body&&!id)return false;
    for(unsigned slot=0;slot<18;++slot){uintptr_t candidate=0,candidateId=0;
        if(!SafeReadPtr(Base()+0x1307A48+slot*0xB0,&candidate))return true;   // unreadable proves nothing
        if(!candidate)continue;
        const bool read=SafeReadPtr(candidate+kBodyRequestId,&candidateId);
        if(id&&read&&candidateId==id)return true;
        if(body&&candidate==body&&(!read||!candidateId))return true;}   // released, not destroyed yet; another id: the address belongs to somebody else
    return false;
}
// The last request, whose body was never made: the engine keeps it for as long as the level has no free place (spawn_guard.h) and would build a body for a partner
// that has long gone. Taken back by the message its own entities send when they are despawned while they still wait (3D54F0: state 0, no body: the record goes).
bool CharacterSpawnWithdraw(){
    const uint32_t id=g_lastSpawnedId;const uintptr_t base=Base(),manager=ResolveManager();
    if(!id||g_poisoned||g_lastSpawnKeptHandle||!manager||CharacterSpawnTraceBodyForId(id))return false;
    constexpr uintptr_t kRows=0x230,kRowSize=0x1D0,kMap=0x4370;
    const auto state=[&](uintptr_t* out){uintptr_t n=0;if(!SafeReadPtr(manager+kMap,&n)||n>36)return false;*out=~uintptr_t(0);
        for(uintptr_t i=0;i<n;++i){uintptr_t key=0,row=0;if(!SafeReadPtr(manager+kMap+4+i*8,&key)||!SafeReadPtr(manager+kMap+8+i*8,&row))return false;
            if(key==id)return row<36&&SafeReadPtr(manager+kRows+row*kRowSize,out);}
        return true;};
    uintptr_t now=0,fn=0,ctx=0;if(!state(&now)||(now&&now!=~uintptr_t(0)))return false;      // unreadable, or its body is there
    if(!now){
        if(!SafeReadPtr(base+kDestroyRecvFnSlot,&fn)||!SafeReadPtr(base+kDestroyRecvCtxSlot,&ctx)||fn!=base+kDestroyRecvFn||ctx!=manager+0xC)return false;
        if(!CallDispatch(fn,ctx,&id)){g_poisoned=true;return false;}
        if(!state(&now)||now!=~uintptr_t(0)){AIMP_WARN("spawn: the request for character %u could not be taken back",id);return false;}}
    CloneRuntimeClear();g_lastSpawnedId=0;g_verifyFrames=-1;
    AIMP_INFO("spawn: the request for character %u is taken back; it never got a body",id);return true;
}
void CharacterSpawnStartOver(){
    RefreshSpawnLifecycle();
    if(!g_lastSpawnedId&&!g_poisoned)return;
    static LONG forgivenIn=-1;static unsigned forgiven=0;
    if(forgivenIn!=g_seenPlayerGeneration){forgivenIn=g_seenPlayerGeneration;forgiven=0;}
    // An engine call that faults again and again in this world is not tried for ever: the next world starts clean.
    if(g_poisoned&&forgiven<2){++forgiven;g_poisoned=false;AIMP_WARN("spawn: the engine fault %08X of the last copy is put aside (%u of 2 in this world)",(unsigned)g_faultCode,forgiven);}
    StopPuppet();g_lastSpawnedId=0;g_lastSpawnKeptHandle=false;g_verifyFrames=-1;
}
void EngineFaultsFrame()
{
    const LONG seen = InterlockedCompareExchange(&g_spawnFaultRecords, 0, 0);
    if (seen == g_faultsTold) return;
    for (LONG n = (std::max)(g_faultsTold, seen - 8); n < seen && n < 20; ++n)
        AIMP_WARN("engine fault: an access violation at AI.exe+%06lX (thread %lu) was caught; the engine call it cut short did nothing (%ld so far)",
            g_faultPlace[n & 7], g_faultThread[n & 7], n + 1);
    if (seen / 100 != g_faultsTold / 100) AIMP_WARN("engine fault: %ld access violations caught inside the game's code so far, the last at AI.exe+%06lX", seen, g_faultPlace[(seen - 1) & 7]);
    g_faultsTold = seen;
}
std::string EngineFaultsJson()
{
    const LONG seen = InterlockedCompareExchange(&g_spawnFaultRecords, 0, 0);
    char out[96];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"watching\":%s,\"count\":%ld,\"last\":\"%06lX\"}", g_spawnFaultHandler ? "true" : "false", seen, seen ? g_faultPlace[(seen - 1) & 7] : 0ul);
    return out;
}
CharacterSpawnSnapshot CharacterSpawnGetSnapshot()
{
    RefreshSpawnLifecycle();
    CharacterSpawnSnapshot state{};
    state.generation=static_cast<uint32_t>(InterlockedCompareExchange(&g_playerGeneration,0,0));
    state.requestedId=g_lastSpawnedId;state.poisoned=g_poisoned;
    state.body=CharacterSpawnTraceBodyForId(g_lastSpawnedId);
    uintptr_t vt=0,id=0;
    state.verified=state.requestedId && state.body && SafeReadPtr(state.body,&vt) &&
        vt==Base()+kBodyVTable && SafeReadPtr(state.body+kBodyRequestId,&id) && id==state.requestedId;
    state.profileValid=state.verified && ReadSpawnProfile(Base(),state.body,state.requestedId,SafeReadPtr,state.profileKind);
    AcquireSRWLockShared(&g_templateLock);
    if(g_appearance.attempted){
        strncpy_s(state.appearanceRequested,FullPlayerAppearanceName(g_appearance.requested),_TRUNCATE);
        strncpy_s(state.appearanceApplied,g_appearance.refused?"none":FullPlayerAppearanceName(g_appearance.applied),_TRUNCATE);
        strncpy_s(state.appearanceReason,g_appearance.reason,_TRUNCATE);
        state.appearanceFallback=g_appearance.fallback;state.appearanceRefused=g_appearance.refused;
        state.appearanceDisplay=g_appearance.display;state.appearanceSkeleton=g_appearance.skeleton;state.appearanceAnimSet=g_appearance.animSet;
        if(g_appearance.requested==FullPlayerAppearance::Auto){
            strncpy_s(state.appearanceAutoArchive,g_appearance.autoArchive,_TRUNCATE);
            strncpy_s(state.appearanceAutoChoice,FullPlayerAppearanceName(g_appearance.autoChoice),_TRUNCATE);
        }
    }
    size_t used=0;
    state.playerId=g_playerTemplate.valid?g_playerTemplate.id:0;
    for(const auto& t:g_agentTemplates) if(t.valid) {
        bool simple=true;
        for(const char* c=t.name;*c;++c)if(!((*c>='A'&&*c<='Z')||(*c>='a'&&*c<='z')||(*c>='0'&&*c<='9')||*c=='_'))simple=false;
        const size_t size=strlen(t.name);
        if(simple && used+size+2<sizeof(state.templates)) {
            if(used)state.templates[used++]=',';
            memcpy(state.templates+used,t.name,size);used+=size;state.templates[used]=0;
        }
    }
    ReleaseSRWLockShared(&g_templateLock);
    return state;
}

void CharacterSpawnPoll()
{
    RefreshSpawnLifecycle();
    CloneRuntimePoll();
    if (g_verifyFrames < 0) return;
    ++g_verifyFrames;
    // Exact spawned-body checks and bounded registry reports. Automatic
    // tracking never performs the old Present-thread heap/vtable sweep.
    if (g_verifyFrames == 90 || g_verifyFrames == 300) {
        EntityTrackScan();
        if (g_playerNpcTest && g_lastSpawnedId) {
            const uintptr_t body = CharacterSpawnTraceBodyForId(g_lastSpawnedId);
            uintptr_t vt = 0, id = 0, mode = 0, link = 0, originalId = 0, originalLink = 0;
            const bool valid = body && SafeReadPtr(body, &vt) && vt == Base() + kBodyVTable &&
                SafeReadPtr(body + kBodyRequestId, &id) && id == g_lastSpawnedId;
            if (valid) { SafeReadPtr(body + 0x284, &mode); SafeReadPtr(body + 0x7C8, &link); }
            const bool originalValid = g_playerBaselineBody && SafeReadPtr(g_playerBaselineBody + kBodyRequestId, &originalId) && originalId == g_playerBaselineId;
            if (originalValid) SafeReadPtr(g_playerBaselineBody + 0x7C8, &originalLink);
            AIMP_INFO("player-NPC result tick=%d: body=%08X id=%u valid=%d rawMode284=%08X link=%08X; original id valid=%d link=%08X; visual/input ownership still require observation",
                g_verifyFrames, (unsigned)body, (unsigned)id, valid, (unsigned)mode, (unsigned)link, originalValid, (unsigned)originalLink);
            if (valid && originalValid && (body == g_playerBaselineBody || (link && link == originalLink))) {
                AIMP_ERR("player-NPC: shared body/link detected; refusing puppeting and unsafe despawn");
                g_lastSpawnKeptHandle = true;
                StopPuppet();
            }
        }
    }
    if (g_verifyFrames == 300)
    {
        g_verifyFrames = -1;
        AIMP_INFO("spawn: verification rescans done; compare the 'character tracking' counts above");
    }
}

} // namespace aimp
