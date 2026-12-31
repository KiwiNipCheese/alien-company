#include "game/container_doors.h"
#include "game/beat_relay.h"
#include "game/character_spawn.h"
#include "game/copy_pose.h"
#include "game/entity_path.h"
#include "game/full_player_audio.h"
#include "game/full_player_copy.h"
#include "game/npc_position_native.h"
#include "game/trigger_policy.h"
#include "net/container_wire.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace cd = container_doors;
constexpr uint32_t kResolve = 0x5236A0, kRelease = 0x673C0, kIconVt = 0xE3D018;
constexpr uint32_t kSilentMs = 2500;
uintptr_t image = 0;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Copy(uintptr_t at, void* out, size_t n) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }

cd::Doors doors; uint32_t generation = 0;
struct Queued { cd::Message m; uint64_t peer = 0; };
Queued outbox[32]; unsigned outCount = 0; cd::Message inbox[32]; unsigned inCount = 0;
uint64_t peers[4]{}, authority = 0; unsigned peerCount = 0; bool live = false, gone = false; uint32_t serial = 0;
thread_local bool firing = false;
struct Stats { uint32_t told = 0, heard = 0, opened = 0, closed = 0, dropped = 0, silenced = 0, refused = 0, rejected = 0, overflow = 0, sendFailed = 0, presses = 0; const char* last = "idle"; cd::Key key; } stats;
// What was told and heard, by name: two of them are "opened, closed" (something was left in it) or "opened, emptied" (there was nothing in it: the
// game never says closed then). The newest are in the status, all of them in the log.
struct Noted { cd::Event event; cd::Key key; bool heard; } noted[16]; uint32_t notedCount = 0;
const char* EventName(cd::Event e) { return e == cd::Event::Opened ? "opened" : e == cd::Event::Closed ? "closed" : "emptied"; }
void Note(cd::Event e, const cd::Key& k, bool heard) {       // lock held
    noted[notedCount++ % std::size(noted)] = {e, k, heard};
    if (notedCount <= 1000) AIMP_INFO("containers: %s %s %08X:%08X", heard ? "heard" : "told", EventName(e), k.leaf, k.parent);
}

void NewLoad() { const auto g = CharacterSpawnGeneration(); if (g != generation) { generation = g; doors.Clear(); gone = false; } }      // not the inbox: the first call comes with the first message
uintptr_t EntityOf(void* manager, uint32_t leaf, uint32_t parent) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    const uint32_t pair[2] = {leaf, parent}; uintptr_t handle = 0; const uintptr_t empty = 0;
    reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, pair);
    const auto entity = handle ? uintptr_t(Word(handle + 0xC)) : 0; if (handle) reinterpret_cast<Assign>(image + kRelease)(&handle, &empty);
    return entity && Word(entity + 0xC) == leaf ? entity : 0;
}
// This player has emptied it: the housing's own flag, set false by "emptied" and by a save of an emptied one.
bool OwnEmptied(void* manager, const cd::Housing& h, uint32_t parent) {
    uint8_t usable = 1; const auto e = h.usable ? EntityOf(manager, h.usable, parent) : 0; return e && Copy(e + 0x20, &usable, 1) && !usable;
}
bool Near() {
    FullPlayerNativeContext c; if (!FullPlayerCopyContext(c, true)) return false;
    float a[3]{}, b[3]{}; const auto own = npc_position_native::NativePlayer(image, Read);
    if (!own || !Copy(own + 0x70, a, sizeof(a)) || !Copy(c.body + 0x70, b, sizeof(b))) return false;
    const float d = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
    return d <= Config::Get().lockerSoundM;
}
// Its two sounds are recordings without a place (2D): heard for a partner close by only. `ms` 0: it may be heard again.
void Silence(void* manager, const cd::Housing& h, const cd::Key& k, uint32_t ms) {
    for (const auto leaf : {h.openSound, h.closeSound}) {
        uintptr_t e = 0; if (!leaf) continue;
        if (!h.inside) e = EntityOf(manager, leaf, k.parent);
        else { entity_path::Path path; const auto script = EntityOf(manager, k.leaf, k.parent); uint32_t ids[64], pair[2]{};
            if (script && entity_path::Capture(script, Read, path) && path.count && path.count < 62) {
                std::memcpy(ids, path.ids.data(), 4 * path.count); ids[path.count - 1] = h.inside; ids[path.count] = leaf;
                if (trigger_policy::PathPair(ids, path.count + 1, pair)) e = EntityOf(manager, pair[0], pair[1]); } }
        if (e) FullPlayerAudioSilence(e, ms);
    }
}
void MoveDoor(void* manager, const cd::Key& k, cd::Move move, bool partnerNear) {
    const auto* h = cd::HousingOf(k.leaf); if (!h || move == cd::Move::None) return;
    if (!partnerNear) { Silence(manager, *h, k, kSilentMs); Lock l; ++stats.silenced; }
    const bool spools = cd::SpoolsOf(k.leaf), opens = move == cd::Move::Open;
    firing = true; const char* why = BeatRelayFireOutput(manager, spools && !opens ? cd::kSpoolsStop : k.leaf, k.parent, spools ? cd::kDelayFinished : opens ? cd::kOpened : cd::kClosed); firing = false;
    Lock l; stats.key = k;
    if (why) { ++stats.refused; stats.last = why; return; }
    ++(move == cd::Move::Open ? stats.opened : stats.closed); stats.last = move == cd::Move::Open ? "opened" : "closed";
    if (stats.opened + stats.closed <= 24) AIMP_INFO("containers: the partner's %s %08X:%08X %s here%s", h->name, k.leaf, k.parent, stats.last, partnerNear ? "" : ", unheard");
}
}  // namespace

bool ContainerDoorsOutput(uintptr_t base, uintptr_t entity, uint32_t key) {
    if (firing || !entity || !Config::Get().containerDoors) return false;
    cd::Event event; const bool press = key == cd::kPress, delay = key == cd::kDelayFinished;
    if (!press && !delay && !cd::EventOf(key, event)) return false;
    auto leaf = Word(entity + 0xC); if (delay != cd::SpoolsOf(leaf)) return false;
    if (delay) { event = leaf == cd::kSpoolsStart ? cd::Event::Opened : cd::Event::Closed; leaf = cd::kSpoolsStart; }
    const auto* h = press ? nullptr : cd::HousingOf(leaf);
    if (press ? leaf != cd::kPrompt || Word(entity) != base + kIconVt : !h) return false;
    image = base; { Lock l; if (!live) return false; }
    entity_path::Path path; uint32_t pair[2]{};
    if (!entity_path::Capture(entity, Read, path) || path.count < 3 || !trigger_policy::PathPair(path.ids.data(), press ? path.count - 1 : path.count, pair)) return false;
    const cd::Key k{delay ? leaf : pair[0], pair[1]}; bool drop = false;
    if (press) {
        if (!(h = cd::HousingOf(k.leaf))) return false;
        { Lock l; NewLoad(); doors.Press(k, GetTickCount()); ++stats.presses; }
        Silence(reinterpret_cast<void*>(Word(base + 0x134EF40)), *h, k, 0);
        return false;
    }
    Lock l; NewLoad(); bool tell = false; if (delay && event == cd::Event::Opened) { doors.Press(k, GetTickCount()); ++stats.presses; }      // only its prompt starts them
    drop = doors.Own(k, event, GetTickCount(), tell);
    if (tell && peerCount) Note(event, k, false);
    if (tell) for (unsigned i = 0; i < peerCount; ++i) {
        if (outCount >= std::size(outbox)) { ++stats.overflow; break; }
        if (!++serial) ++serial; outbox[outCount++] = {{event, k, serial}, peers[i]}; }
    if (drop) { ++stats.dropped; stats.last = event == cd::Event::Opened ? "stood_open" : "held_open"; stats.key = k; }
    return drop;
}
void ContainerDoorsReset() { Lock l; peerCount = 0; authority = 0; outCount = inCount = 0; if (live) gone = true; live = false; }
void ContainerDoorsTick(uint64_t auth, const uint64_t* admitted, unsigned count, bool gameplay) {
    const auto self = SteamTransport::Get().SelfSteamId(); Queued send[std::size(outbox)]; unsigned n = 0;
    {
        Lock l; peerCount = 0; authority = auth;
        if (auth && self && gameplay && Config::Get().containerDoors) {
            if (auth != self) peers[peerCount++] = auth;
            else for (unsigned i = 0; i < count && peerCount < std::size(peers); ++i) if (admitted && admitted[i] && admitted[i] != self) peers[peerCount++] = admitted[i]; }
        const bool now = peerCount != 0; if (live && !now) gone = true; live = now;
        if (!live) { outCount = 0; return; }
        n = outCount; std::memcpy(send, outbox, sizeof(Queued) * n); outCount = 0;
    }
    for (unsigned i = 0; i < n; ++i) {
        uint8_t bytes[cd::Bytes]; const auto size = cd::Encode(send[i].m, bytes, sizeof(bytes));
        const bool ok = size && SteamTransport::Get().Send(send[i].peer, bytes, size, P2PSend::Reliable);
        Lock l; ++(ok ? stats.told : stats.sendFailed);
    }
}
bool ContainerDoorsReceive(uint64_t, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != cd::Magic) return false;
    cd::Message m; const bool ok = cd::Decode(data, size, m); Lock l;
    if (!ok || !Config::Get().containerDoors) { ++stats.rejected; return true; }
    ++stats.heard; Note(m.event, m.key, true); if (inCount < std::size(inbox)) inbox[inCount++] = m; else ++stats.overflow;
    return true;
}
void ContainerDoorsPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base || !Config::Get().containerDoors) return;
    { Lock l; if (!inCount && !gone) return; }
    image = base; auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
    if (Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager)) {
        cd::Message in[std::size(inbox)]; unsigned n = 0; bool left = false;
        { Lock l; NewLoad(); n = inCount; std::memcpy(in, inbox, sizeof(cd::Message) * n); inCount = 0; left = gone; gone = false; }
        const bool partnerNear = n && Near();
        for (unsigned i = 0; i < n; ++i) {
            const auto& k = in[i].key; const bool emptied = OwnEmptied(manager, *cd::HousingOf(k.leaf), k.parent); cd::Move move;
            { Lock l; move = doors.Partner(k, in[i].event, emptied); }
            MoveDoor(manager, k, move, partnerNear);
            if (FullPlayerNativeContext c; !cd::SpoolsOf(k.leaf) && FullPlayerCopyContext(c, true)) CopyBodySearch(c.body, in[i].event == cd::Event::Opened, in[i].event == cd::Event::Emptied, GetTickCount());
        }
        for (cd::Key k; left;) {
            bool own = false; { Lock l; if (!doors.Left(k, own)) break; }
            if (!own && !OwnEmptied(manager, *cd::HousingOf(k.leaf), k.parent)) MoveDoor(manager, k, cd::Move::Close, false);
        }
    }
    LeaveCriticalSection(section);
}
std::string ContainerDoorsJson() {
    Lock l; unsigned open = 0, kept = 0; for (unsigned i = 0; i < doors.count; ++i) { open += doors.rows[i].partnerOpen; kept += doors.rows[i].partnerEmptied; }
    char out[520]; std::snprintf(out, sizeof(out), "{\"enabled\":%s,\"live\":%s,\"known\":%u,\"partnerOpen\":%u,\"partnerEmptied\":%u,\"presses\":%u,\"told\":%u,\"heard\":%u,\"opened\":%u,\"closed\":%u,"
        "\"dropped\":%u,\"silenced\":%u,\"refused\":%u,\"rejected\":%u,\"overflow\":%u,\"sendFailed\":%u,\"last\":\"%s\",\"key\":\"%08X:%08X\"}",
        Config::Get().containerDoors ? "true" : "false", live ? "true" : "false", doors.count, open, kept, stats.presses, stats.told, stats.heard, stats.opened, stats.closed,
        stats.dropped, stats.silenced, stats.refused, stats.rejected, stats.overflow, stats.sendFailed, stats.last, stats.key.leaf, stats.key.parent);
    std::string json(out); json.pop_back(); json += ",\"noted\":" + std::to_string(notedCount) + ",\"events\":[";
    const uint32_t n = notedCount < std::size(noted) ? notedCount : uint32_t(std::size(noted));
    for (uint32_t i = 0; i < n; ++i) { const auto& e = noted[(notedCount - n + i) % std::size(noted)]; std::snprintf(out, sizeof(out), "%s\"%s %s %08X:%08X\"", i ? "," : "", e.heard ? "heard" : "told", EventName(e.event), e.key.leaf, e.key.parent); json += out; }
    return json + "]}";
}
}  // namespace aimp
