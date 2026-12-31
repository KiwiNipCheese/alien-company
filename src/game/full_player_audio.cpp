// The other player's copy as a positional sound source (full_player_audio.h).
#include "game/full_player_audio.h"
#include "game/shared_recordings.h"
#include "game/after_kill.h"
#include "game/full_player_audio_policy.h"
#include "game/alien_steps.h"
#include "game/copy_steps.h"
#include "game/copy_steps_policy.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/player_hiding_native.h"
#include "game/player_hiding_kill_native.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {
using namespace full_player_audio;

// Retail RVAs (full_player_audio_policy.h; preferred VA = RVA + 00400000).
constexpr uintptr_t kPost = 0x456580;        // SOUND post choke point
constexpr uintptr_t kSetSwitch = 0x455D40;   // SetSwitch(object, group, state)
constexpr uintptr_t kSoundSystem = 0x12B1758;// [global]+C0 is 456580/455D40's this
constexpr uintptr_t kSoundPlay = 0x0DF6F0;   // CATHODE::Sound play (from slots 137/163)
constexpr uintptr_t kSoundStop = 0x0DEE40;   // CATHODE::Sound stop (from slot 164)
constexpr uintptr_t kSetStateApply = 0x0AE610; // CATHODE::SoundSetState slot 161 -> 4540B0 SetState
constexpr uintptr_t kSetRtpcUpdate = 0x0AE360; // CATHODE::SoundSetRTPC slot 128 -> 455810 SetRTPC
constexpr uintptr_t kInterfaceOffset = 0x14;   // entity+14: the interface those two slots run on

using PostFn = uint32_t(__thiscall*)(void*, const uint32_t*, const void*, uintptr_t, const void*, uint32_t);
using MethodFn = bool(__thiscall*)(void*, void*, void*);
using SetSwitchFn = void(__thiscall*)(void*, uintptr_t, uint32_t, uint32_t);
PostFn originalPost = nullptr;
MethodFn originalPlay = nullptr, originalStop = nullptr, originalSetState = nullptr, originalSetRtpc = nullptr;
SetSwitchFn nativeSetSwitch = nullptr;   // base+455D40 after the signature check (offline fixture: a double)

uintptr_t base = 0;
bool attempted = false;
std::atomic<bool> installed{false}, positionalMode{false};
// The copy whose objects are filtered, and its objects as built (FullPlayerAudioCopyCreated).
std::atomic<uintptr_t> copyBody{0}, copyObjects[ObjectCount]{}, player2Body{0};
// The copy-owned CATHODE::Sound whose play/stop is running on this thread (its
// post reaches PostHook synchronously, on its own sound object).
thread_local EntityContext soundEntity = EntityContext::None;
// Sound entities started for the partner's use of a device (FullPlayerAudioWatch): counted, never judged. A start plays the event at once
// (0DF6F0) unless the entity is a static ambience, which is the default of that parameter (a generator's three pulls): then its start
// (0DFE90) only switches its emitter record (entity+28) on, and the ambience pass posts the event a moment later, while the listener is
// in range (2BC5B0). Those are known by their event (first word of the record at emitter+40).
constexpr uint32_t kWatchMs = 4000;
struct Watched { std::atomic<uintptr_t> entity{0}; std::atomic<uint32_t> until{0}, event{0}; } watched[8];
std::atomic<unsigned> watchedNext{0};
std::atomic<uint32_t> watchedPlays{0}, watchedPosted{0}, watchedEvent{0}, watchedUntil{0};      // watchedUntil: of the newest static one
thread_local bool watching = false;
struct Silenced { std::atomic<uintptr_t> entity{0}; std::atomic<uint32_t> until{0}; } silenced[16];
std::atomic<unsigned> silencedNext{0};
bool IsSilenced(uintptr_t entity) {
    for (auto& s : silenced) if (entity && s.entity.load(std::memory_order_acquire) == entity) return int32_t(GetTickCount() - s.until.load()) <= 0;
    return false;
}
bool IsWatched(uintptr_t entity) {
    for (auto& w : watched) if (entity && w.entity.load(std::memory_order_acquire) == entity) return int32_t(GetTickCount() - w.until.load()) <= 0;
    return false;
}
bool IsWatchedAmbience(uint32_t event) {
    const uint32_t now = GetTickCount();
    if (!event || int32_t(now - watchedUntil.load(std::memory_order_acquire)) > 0) return false;
    for (auto& w : watched) if (w.event.load() == event && int32_t(now - w.until.load()) <= 0) return true;
    return false;
}

std::atomic<uint32_t> postsAllowed{0}, postsBlockedEvent{0}, postsBlockedNotPositional{0}, postsBlockedPrivate{0},
    postsBlockedEquipment{0};
std::atomic<uint32_t> privatePlays{0}, privateStops{0}, equipmentPlays{0}, equipmentStops{0},
    statesSuppressed{0}, rtpcSuppressed{0};

SRWLOCK stateLock = SRWLOCK_INIT;   // type record + recent ring + logged ids
struct TypeRecord { const char* state = "not_attempted"; const char* reason = ""; uintptr_t body = 0;
    uint32_t before = 0, after = 0, objects[ObjectCount]{}, switches = 0; } typeRecord;
struct Recent { uint32_t event = 0, caller = 0; int8_t object = -1; Verdict verdict = Verdict::NotCopy; };
Recent recent[16]; unsigned recentHead = 0, recentCount = 0;
uint32_t loggedBlocked[48]{}; unsigned loggedCount = 0;

bool Copy(uintptr_t at, void* out, size_t n) {
    if (!at) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; Copy(at, &v, 4); return v; }
bool Put(uintptr_t at, uint32_t v) {
    __try { std::memcpy(reinterpret_cast<void*>(at), &v, 4); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Signature(uintptr_t rva, const char* bytes, size_t n) {
    uint8_t got[24]{}; return n <= sizeof(got) && Copy(base + rva, got, n) && !std::memcmp(got, bytes, n);
}

// A copy exists (cheap; no native lock). Its body is still the bound one.
uintptr_t LiveCopy() {
    const auto body = copyBody.load(std::memory_order_acquire);
    return body && FullPlayerCopyOwnsBody(body) ? body : 0;
}
int CopyObjectIndex(uintptr_t object) {
    if (!object) return -1;
    for (unsigned i = 0; i < ObjectCount; ++i)
        if (copyObjects[i].load(std::memory_order_relaxed) == object) {
            const auto body = LiveCopy();
            return body && Word(body + ComponentOffset + Objects + 4 * i) == object ? int(i) : -1;
        }
    return -1;
}
// Which of the copy's graphs owns a CATHODE entity: its private hiding graphs
// (receiver and hiding-kill leases; both checks take the CATHODE execution section
// themselves, recursive on this thread) or its private weapon/tool slot graphs.
EntityContext OwnerOf(uintptr_t entity) {
    if (!entity || !LiveCopy()) return EntityContext::None;
    if (PlayerHidingNativePrivateEntity(entity) || PlayerHidingKillNativePrivate(entity)) return EntityContext::PrivateGraph;
    return FullPlayerEquipmentOwnsEntity(entity) ? EntityContext::Equipment : EntityContext::None;
}

void Remember(Verdict verdict, uint32_t event, int object, uintptr_t returnAddress) {
    switch (verdict) {
    case Verdict::Allowed: ++postsAllowed; break;
    case Verdict::BlockedEvent: ++postsBlockedEvent; break;
    case Verdict::BlockedNotPositional: ++postsBlockedNotPositional; break;
    case Verdict::BlockedPrivateGraph: ++postsBlockedPrivate; break;
    case Verdict::BlockedEquipmentEvent: ++postsBlockedEquipment; break;
    default: return;
    }
    const uint32_t caller = returnAddress >= base && returnAddress - base < 0x1F81000 ? uint32_t(returnAddress - base) : 0;
    bool log = false;
    AcquireSRWLockExclusive(&stateLock);
    recent[(recentHead + recentCount) % 16] = {event, caller, int8_t(object), verdict};
    if (recentCount < 16) ++recentCount; else recentHead = (recentHead + 1) % 16;
    if (verdict != Verdict::Allowed && loggedCount < 48) {
        bool seen = false;
        for (unsigned i = 0; i < loggedCount; ++i) seen |= loggedBlocked[i] == event;
        if (!seen) { loggedBlocked[loggedCount++] = event; log = true; }
    }
    ReleaseSRWLockExclusive(&stateLock);
    if (log)
        AIMP_INFO("copy audio: %s event %08X on %s (caller RVA %06X); first of this id, later ones counted only",
            VerdictName(verdict), event, object >= 0 ? (object == 0 ? "copy HEAD" : object == 1 ? "copy BODY" : "copy object")
            : verdict == Verdict::BlockedEquipmentEvent ? "copy weapon graph" : "private hiding graph", caller);
}

uint32_t JudgedPost(void* self, const uint32_t* record, const void* params, uintptr_t object, const void* flags, uint32_t last, uintptr_t caller) {
    if (watching) {
        const uint32_t id = originalPost(self, record, params, object, flags, last); uint32_t posted = 0;
        Copy(reinterpret_cast<uintptr_t>(record), &posted, 4); watchedEvent = posted; if (id) ++watchedPosted;
        return id;
    }
    if (watchedUntil.load(std::memory_order_relaxed)) {
        uint32_t event = 0; Copy(reinterpret_cast<uintptr_t>(record), &event, 4);
        if (IsWatchedAmbience(event) && CopyObjectIndex(object) < 0) {
            const uint32_t id = originalPost(self, record, params, object, flags, last);
            ++watchedPlays; watchedEvent = event; if (id) ++watchedPosted;
            return id;
        }
    }
    if (!positionalMode.load(std::memory_order_relaxed))
        return originalPost(self, record, params, object, flags, last);
    PostContext context;
    context.entity = soundEntity;
    context.object = CopyObjectIndex(object);
    uint32_t event = 0; Copy(reinterpret_cast<uintptr_t>(record), &event, 4);
    const bool step = copy_steps::IsStep(event);
    if (context.object < 0 && context.entity == EntityContext::None) {
        const uint32_t id = originalPost(self, record, params, object, flags, last);
        if (step && CopyStepsOwn(object)) CopyStepsPosted(false, event, params, id);
        return id;
    }
    const auto body = LiveCopy();
    context.positional = body && player2Body.load(std::memory_order_acquire) == body;
    const auto verdict = Decide(context, event);
    Remember(verdict, event, context.object, caller);
    if (step && verdict == Verdict::Allowed && context.entity == EntityContext::None) {
        alignas(16) unsigned char room[0xD0];
        const void* arguments = CopyStepsArguments(event, params, room);
        const uint32_t id = originalPost(self, record, arguments, object, flags, last);
        CopyStepsPosted(true, event, arguments, id);
        return id;
    }
    if (verdict == Verdict::BlockedEvent) CopyStepsDropped(event);
    // 0 is what the engine itself returns with sound disabled ([this]+E5 clear).
    return verdict == Verdict::Allowed ? originalPost(self, record, params, object, flags, last) : 0;
}
uint32_t __fastcall PostHook(void* self, void*, const uint32_t* record, const void* params, uintptr_t object, const void* flags, uint32_t last) {
    uint32_t event = 0; const bool known = Copy(reinterpret_cast<uintptr_t>(record), &event, 4); if (known) SharedRecordingsBefore(event);
    const uint32_t id = JudgedPost(self, record, params, object, flags, last, reinterpret_cast<uintptr_t>(_ReturnAddress()));
    if (known) AlienStepsPosted(event, object, id, reinterpret_cast<uintptr_t>(_ReturnAddress()));
    if (id && known) { AfterKillPosted(event); SharedRecordingsPosted(event, id); }     // what the engine has taken: a kill's event also mutes the rest; a recording out of the archive
    return id;
}
// CATHODE::Sound of the copy's graphs: the entity logic runs unchanged, its event
// posts are judged in PostHook (thread-local, same synchronous call).
bool RunAs(EntityContext owner, MethodFn original, void* entity, void* a, void* b) {
    const auto previous = soundEntity; soundEntity = owner;
    const bool result = original(entity, a, b);
    soundEntity = previous; return result;
}
bool __fastcall SoundPlayHook(void* entity, void*, void* a, void* b) {
    const auto owner = positionalMode.load(std::memory_order_relaxed) ?
        OwnerOf(reinterpret_cast<uintptr_t>(entity)) : EntityContext::None;
    if (IsSilenced(reinterpret_cast<uintptr_t>(entity))) return true;
    if (owner == EntityContext::None) {
        if (!IsWatched(reinterpret_cast<uintptr_t>(entity))) return originalPlay(entity, a, b);
        ++watchedPlays; const bool before = watching; watching = true;
        const bool result = originalPlay(entity, a, b); watching = before; return result;
    }
    ++(owner == EntityContext::PrivateGraph ? privatePlays : equipmentPlays);
    return RunAs(owner, originalPlay, entity, a, b);
}
bool __fastcall SoundStopHook(void* entity, void*, void* a, void* b) {
    const auto owner = positionalMode.load(std::memory_order_relaxed) ?
        OwnerOf(reinterpret_cast<uintptr_t>(entity)) : EntityContext::None;
    if (owner == EntityContext::None) return originalStop(entity, a, b);
    ++(owner == EntityContext::PrivateGraph ? privateStops : equipmentStops);
    return RunAs(owner, originalStop, entity, a, b);
}
// SoundSetState (Special_Mix = Hiding_Enter / Default in Hiding_logic): a listener
// state. No graph of the copy sets one here; the slot reports handled.
bool __fastcall SetStateHook(void* iface, void*, void* a, void* b) {
    if (positionalMode.load(std::memory_order_relaxed) &&
        OwnerOf(reinterpret_cast<uintptr_t>(iface) - kInterfaceOffset) != EntityContext::None) {
        ++statesSuppressed; return true;
    }
    return originalSetState(iface, a, b);
}
// SoundSetRTPC (Locker_Bypass in Hiding_logic): listener-wide only without a sound object.
bool __fastcall SetRtpcHook(void* iface, void*, void* a, void* b) {
    if (positionalMode.load(std::memory_order_relaxed) &&
        RtpcIsGlobal(Word(reinterpret_cast<uintptr_t>(iface) + 0x20)) &&
        OwnerOf(reinterpret_cast<uintptr_t>(iface) - kInterfaceOffset) != EntityContext::None) {
        ++rtpcSuppressed; return true;
    }
    return originalSetRtpc(iface, a, b);
}

bool CallSetSwitch(void* manager, uintptr_t object, uint32_t group, uint32_t state) {
    __try { nativeSetSwitch(manager, object, group, state); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Record(const char* state, const char* reason, uintptr_t body, uint32_t before, uint32_t after,
            const ComponentWords& w, unsigned switches) {
    AcquireSRWLockExclusive(&stateLock);
    typeRecord = {state, reason, body, before, after, {}, switches};
    std::memcpy(typeRecord.objects, w.objects, sizeof(w.objects));
    ReleaseSRWLockExclusive(&stateLock);
}
} // namespace

bool FullPlayerAudioInstall(uintptr_t image) {
    if (attempted) return installed.load();
    attempted = true; base = image;
    // Prologues (whole relocated spans; tools/lowlevel/hook_sites.json) and the
    // SetSwitch contract FullPlayerAudioCopyCreated calls.
    if (!Signature(kPost, "\x55\x8B\xEC\x83\xEC\x48\x89\x4D\xF8\x8B\x09\x80\xB9\xE5\x00\x00\x00\x00", 18) ||
        !Signature(kSetSwitch, "\x55\x8B\xEC\x8B\x01\x80\xB8\xE5\x00\x00\x00\x00", 12) ||
        !Signature(kSoundPlay, "\x55\x8B\xEC\x83\xE4\xF0\x6A\xFF", 8) ||
        !Signature(kSoundStop, "\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\xD4\x00\x00\x00", 12) ||
        !Signature(kSetStateApply, "\x56\x8B\xF1\x83\x7E\x0C\x00\x74\x46", 9) ||
        !Signature(kSetRtpcUpdate, "\x8B\x44\x24\x04\x56\x50\x8B\xF1\xE8", 9)) {
        AIMP_WARN("copy audio: retail signatures differ; the other player's sound stays as the engine builds it");
        return false;
    }
    const FunctionHook hooks[] = {
        {reinterpret_cast<void*>(base + kPost), reinterpret_cast<void*>(&PostHook), reinterpret_cast<void**>(&originalPost)},
        {reinterpret_cast<void*>(base + kSoundPlay), reinterpret_cast<void*>(&SoundPlayHook), reinterpret_cast<void**>(&originalPlay)},
        {reinterpret_cast<void*>(base + kSoundStop), reinterpret_cast<void*>(&SoundStopHook), reinterpret_cast<void**>(&originalStop)},
        {reinterpret_cast<void*>(base + kSetStateApply), reinterpret_cast<void*>(&SetStateHook), reinterpret_cast<void**>(&originalSetState)},
        {reinterpret_cast<void*>(base + kSetRtpcUpdate), reinterpret_cast<void*>(&SetRtpcHook), reinterpret_cast<void**>(&originalSetRtpc)},
    };
    installed = HookFunctionBatch(hooks, sizeof(hooks) / sizeof(hooks[0]));
    if (installed.load()) nativeSetSwitch = reinterpret_cast<SetSwitchFn>(base + kSetSwitch);
    positionalMode = installed.load() && Config::Get().remoteSound == "positional";
    if (positionalMode.load()) CopyStepsInstall(base);
    if (installed.load()) AlienStepsInstall(base);
    AIMP_INFO("copy audio: hooks=%d remote_sound=%s; %u of %u bank events may be posted by the copy (bank set %.12s)",
        installed.load(), Config::Get().remoteSound.c_str(), unsigned(sizeof(full_player_audio_events::Allowed) / 4),
        full_player_audio_events::EventCount, full_player_audio_events::BankSetSha256);
    return installed.load();
}

void FullPlayerAudioCopyCreated(uintptr_t body) {
    ComponentWords w;
    const uintptr_t component = body + ComponentOffset;
    w.owner = Word(component); w.typeName = Word(component + TypeName); w.typeId = Word(component + TypeId);
    w.group = Word(component + Group); w.state = Word(component + State);
    for (unsigned i = 0; i < ObjectCount; ++i) w.objects[i] = Word(component + Objects + 4 * i);
    // Objects are published before the type so the filter never misses one of them.
    copyBody.store(0, std::memory_order_release); player2Body.store(0, std::memory_order_release);
    for (unsigned i = 0; i < ObjectCount; ++i) copyObjects[i].store(w.objects[i], std::memory_order_relaxed);
    copyBody.store(body, std::memory_order_release);
    positionalMode = installed.load() && Config::Get().remoteSound == "positional";
    if (Config::Get().remoteSound != "positional") {
        Record("native", "remote_sound_native", body, w.typeId, w.typeId, w, 0);
        AIMP_INFO("copy audio: remote_sound=native; copy body %08X keeps Character_Type %08X", unsigned(body), w.typeId);
        return;
    }
    if (!installed.load() || !nativeSetSwitch) {
        Record("unavailable", "hooks_not_installed", body, w.typeId, w.typeId, w, 0);
        AIMP_WARN("copy audio: hooks unavailable; copy body %08X keeps the engine's Character_Type %08X", unsigned(body), w.typeId);
        return;
    }
    const TablePair entry1{Word(base + TableEntry1Name), Word(base + TableEntry1Id)};
    const auto plan = PlanPlayer2(w, uint32_t(body), uint32_t(base), entry1);
    if (plan.plan == TypePlan::Refuse) {
        Record("refused", plan.reason, body, w.typeId, w.typeId, w, 0);
        AIMP_WARN("copy audio: Character_Type PLAYER2 not applied to copy body %08X (%s: owner=%08X group=%08X type=%08X "
            "state=%08X entry1=%08X/%08X); its objects stay silent while the filter is on", unsigned(body), plan.reason,
            w.owner, w.group, w.typeId, w.state, entry1.name, entry1.id);
        return;
    }
    unsigned switches = 0, objects = 0;
    if (plan.plan == TypePlan::Apply) {
        // The exact stores 391030 makes for index 1, then its SetSwitch loop.
        if (!Put(component + TypeName, entry1.name) || !Put(component + TypeId, entry1.id) ||
            !Put(component + State, entry1.id)) {
            Record("refused", "component_write_failed", body, w.typeId, Word(component + TypeId), w, 0);
            AIMP_WARN("copy audio: Character_Type write failed on copy body %08X", unsigned(body)); return;
        }
        void* manager = reinterpret_cast<void*>(Word(Word(base + kSoundSystem) + 0xC0));
        for (unsigned i = 0; i < ObjectCount; ++i) {
            if (!w.objects[i]) continue;
            ++objects;
            if (manager && CallSetSwitch(manager, w.objects[i], w.group, entry1.id)) ++switches;
        }
        // Switch containers on the objects follow the Wwise switch, not +10C:
        // without every SetSwitch the filter's PLAYER2 table would not hold.
        if (switches != objects) {
            Record("refused", "setswitch_failed", body, w.typeId, Word(component + TypeId), w, switches);
            AIMP_WARN("copy audio: SetSwitch reached %u of %u objects of copy body %08X; its objects stay silent",
                switches, objects, unsigned(body));
            return;
        }
    }
    const uint32_t after = Word(component + TypeId);
    if (after != Player2 || Word(component + State) != Player2) {
        Record("refused", "readback_not_player2", body, w.typeId, after, w, switches);
        AIMP_WARN("copy audio: Character_Type readback %08X on copy body %08X", after, unsigned(body)); return;
    }
    player2Body.store(body, std::memory_order_release);
    Record(plan.plan == TypePlan::Apply ? "applied" : "already", plan.reason, body, w.typeId, after, w, switches);
    AIMP_INFO("copy audio: copy body %08X Character_Type %08X (PLAYER1) -> %08X (PLAYER2), SetSwitch on %u objects "
        "(HEAD %08X BODY %08X); footsteps resolve to the positioned NPC branch", unsigned(body), w.typeId, after, switches,
        w.objects[0], w.objects[1]);
}

void FullPlayerAudioSilence(uintptr_t entity, uint32_t ms) {      // one caller at a time: the script pass
    if (!entity) return;
    Silenced* slot = nullptr; for (auto& s : silenced) if (s.entity.load() == entity) slot = &s;
    if (!ms) { if (slot) slot->entity = 0; return; }
    if (!slot) slot = &silenced[silencedNext++ % 16];
    slot->entity = 0; slot->until = GetTickCount() + ms; slot->entity.store(entity, std::memory_order_release);
}
void FullPlayerAudioWatch(uintptr_t entity) {      // one caller at a time: the script pass
    if (!entity) return;
    Watched* slot = nullptr; for (auto& w : watched) if (w.entity.load() == entity) slot = &w;
    if (!slot) slot = &watched[watchedNext++ % 8];
    const uint32_t until = (GetTickCount() + kWatchMs) | 1, emitter = Word(entity + 0x28);
    slot->entity = 0; slot->event = 0; slot->until = until; slot->event = emitter ? Word(Word(emitter + 0x40)) : 0;
    if (emitter) watchedUntil.store(until, std::memory_order_release);
    slot->entity.store(entity, std::memory_order_release);
}
FullPlayerAudioWatched FullPlayerAudioWatchedPlays() { return {watchedPlays.load(), watchedPosted.load(), watchedEvent.load()}; }

uint32_t FullPlayerAudioPostOnCopy(uint32_t event, bool control, bool flat) {
    const auto body = LiveCopy(), object = body ? uintptr_t(Word(body + ComponentOffset + Objects + 4)) : 0;
    void* manager = reinterpret_cast<void*>(Word(Word(base + kSoundSystem) + 0xC0));
    if (!positionalMode.load() || !object || !manager || player2Body.load(std::memory_order_acquire) != body || (!control && !flat && !EventAllowed(event))) return 0;
    // 456580 reads the event id of the record, and of the parameters only flags and counts that are 0 here (+20, +21, +BC, +BD).
    static uint32_t records[16][8]{}; static unsigned at = 0;      // one caller: the script pass
    auto& record = records[at++ % 16]; record[0] = event;
    alignas(16) static const unsigned char params[0x100]{};
    __try { return originalPost(manager, record, params, object, nullptr, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

uintptr_t FullPlayerAudioPositionedCopy() {
    const auto body = positionalMode.load(std::memory_order_relaxed) ? LiveCopy() : 0;
    return body && player2Body.load(std::memory_order_acquire) == body ? body : 0;
}
uint32_t FullPlayerAudioPostRecord(const uint32_t* record) {
    const auto body = FullPlayerAudioPositionedCopy(), object = body ? uintptr_t(Word(body + ComponentOffset + Objects + 4)) : 0;
    void* manager = reinterpret_cast<void*>(Word(Word(base + kSoundSystem) + 0xC0));
    if (!object || !manager || !EventAllowed(*record)) return 0;
    alignas(16) static const unsigned char params[0x100]{};
    __try { return originalPost(manager, record, params, object, nullptr, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

std::string FullPlayerAudioJson() {
    AcquireSRWLockShared(&stateLock);
    const auto t = typeRecord;
    Recent rows[16]; const unsigned count = recentCount, head = recentHead;
    for (unsigned i = 0; i < count; ++i) rows[i] = recent[(head + i) % 16];
    ReleaseSRWLockShared(&stateLock);
    char text[2048]; int used = _snprintf_s(text, sizeof(text), _TRUNCATE,
        "{\"mode\":\"%s\",\"installed\":%s,\"filterActive\":%s,\"allowedEvents\":%u,"
        "\"type\":{\"state\":\"%s\",\"reason\":\"%s\",\"body\":\"%08X\",\"before\":\"%08X\",\"after\":\"%08X\",\"player2\":%s,"
        "\"objects\":[\"%08X\",\"%08X\",\"%08X\",\"%08X\"],\"switches\":%u},"
        "\"posts\":{\"allowed\":%u,\"blockedEvent\":%u,\"blockedNotPositional\":%u,\"blockedPrivateGraph\":%u,\"blockedEquipment\":%u},"
        "\"privateGraph\":{\"soundPlays\":%u,\"soundStops\":%u,\"statesSuppressed\":%u,\"rtpcSuppressed\":%u},"
        "\"equipment\":{\"soundPlays\":%u,\"soundStops\":%u},\"recent\":[",
        Config::Get().remoteSound.c_str(), installed.load() ? "true" : "false", positionalMode.load() ? "true" : "false",
        unsigned(sizeof(full_player_audio_events::Allowed) / 4),
        t.state, t.reason, unsigned(t.body), t.before, t.after, t.after == Player2 ? "true" : "false",
        t.objects[0], t.objects[1], t.objects[2], t.objects[3], t.switches,
        postsAllowed.load(), postsBlockedEvent.load(), postsBlockedNotPositional.load(), postsBlockedPrivate.load(),
        postsBlockedEquipment.load(), privatePlays.load(), privateStops.load(), statesSuppressed.load(), rtpcSuppressed.load(),
        equipmentPlays.load(), equipmentStops.load());
    for (unsigned i = 0; i < count && used > 0 && size_t(used) < sizeof(text) - 96; ++i) {
        const int n = _snprintf_s(text + used, sizeof(text) - used, _TRUNCATE,
            "%s{\"event\":\"%08X\",\"object\":%d,\"verdict\":\"%s\",\"caller\":\"%06X\"}", i ? "," : "",
            rows[i].event, int(rows[i].object), VerdictName(rows[i].verdict), rows[i].caller);
        if (n < 0) break; used += n;
    }
    std::string out(text, used > 0 ? size_t(used) : 0);
    return out + "],\"steps\":" + CopyStepsJson() + "}";
}
}
