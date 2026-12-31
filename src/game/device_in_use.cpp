#include "game/device_in_use.h"
#include "game/character_spawn.h"
#include "game/device_log.h"
#include "game/entity_path.h"
#include "game/full_player_copy.h"
#include "game/level_scripts.h"
#include "game/npc_position_native.h"
#include "game/own_interaction.h"
#include "game/spectate.h"
#include "game/trigger_policy.h"
#include "net/device_in_use_wire.h"
#include "net/transport.h"
#include "render/hud_notice_policy.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace du = device_in_use;
constexpr uint32_t kUsable = 0x4F0530, kUsableAsked = 0x16C492;        // can_be_used; the return address of its one caller, the prompt's use
constexpr uint32_t kIconVt = 0xE3D018, kAuthoredAction = 0xEADB58;
constexpr uint32_t kResolve = 0x5236A0, kRelease = 0x673C0;
constexpr uint32_t kRefusedSayMs = 2500;
constexpr float kLookM = 4.f;
uintptr_t image = 0; bool hooked = false;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Copy(uintptr_t at, void* out, size_t n) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }

du::Own own; du::Partner partner; uint32_t generation = 0;                 // under `lock`
uint64_t peers[4]{}; unsigned peerCount = 0; bool live = false; uint32_t sequence = 0, saidAt = 0; du::State said = du::State::Free; du::Key saidIcon;
std::atomic<bool> occupied{false};                                        // the partner is at a device: the only case in which a press costs anything
std::atomic<uint32_t> refusedAt{0}; std::atomic<bool> looksAt{false};
struct Stats { uint32_t presses = 0, uses = 0, sent = 0, sendFailed = 0, heard = 0, old = 0, rejected = 0, refused = 0, both = 0; du::Key lastRefused; } stats;

void NewLoad() { const auto g = CharacterSpawnGeneration(); if (g != generation) { generation = g; own.Clear("new_level"); partner.Free("new_level"); occupied = false; looksAt = false; } }
bool PairOf(uintptr_t entity, du::Key& k) {
    entity_path::Path path; uint32_t pair[2]{};
    if (!entity_path::Capture(entity, Read, path) || !trigger_policy::PathPair(path.ids.data(), path.count, pair)) return false;
    k = {pair[0], pair[1]}; return true;
}
uint8_t HoldOf(const du::Key& k) {
    const auto* t = device_log::Select(level_scripts::Beats().level); const auto* p = t ? device_log::Find(*t, k.leaf, k.parent) : nullptr; return p ? p->hold : 0;
}
uintptr_t EntityOf(void* manager, const du::Key& k) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    const uint32_t pair[2] = {k.leaf, k.parent}; uintptr_t handle = 0; const uintptr_t empty = 0;
    reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, pair);
    const auto entity = handle ? uintptr_t(Word(handle + 0xC)) : 0; if (handle) reinterpret_cast<Assign>(image + kRelease)(&handle, &empty);
    return entity && Word(entity + 0xC) == k.leaf && Word(entity) == image + kIconVt ? entity : 0;
}

using UsableFn = bool(__thiscall*)(void*, void*);
UsableFn usableOriginal = nullptr;
bool __fastcall Usable(void* icon, void*, void* handle) {
    const bool usable = usableOriginal(icon, handle);
    if (!usable || !occupied.load(std::memory_order_acquire) || reinterpret_cast<uintptr_t>(_ReturnAddress()) != image + kUsableAsked) return usable;
    const auto entity = reinterpret_cast<uintptr_t>(icon) - 0x14; du::Key k;
    if (Word(entity) != image + kIconVt || !PairOf(entity, k)) return usable;
    const auto kind = HoldOf(k); const auto now = GetTickCount(); uint32_t count;
    {
        Lock l; if (!live || !du::Refuses(partner, own, k, kind, now)) return usable;
        count = ++stats.refused; stats.lastRefused = k;
    }
    refusedAt = now | 1;
    if (count <= 24 || !(count & 31)) AIMP_INFO("device in use: the press on %08X:%08X is refused, the partner is at it", k.leaf, k.parent);
    return false;
}
float Apart(uintptr_t a, uintptr_t b) {
    float p[3]{}, q[3]{}; if (!a || !b || !Copy(a + 0x70, p, sizeof(p)) || !Copy(b + 0x70, q, sizeof(q))) return 1e9f;
    return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
}
}  // namespace

void DeviceInUseInstall(uintptr_t base) {
    if (hooked || !base || !Config::Get().deviceInUse) return;
    image = base;
    // push ebp; mov ebp,esp; push ecx; mov edx,[ebp+8]; lea eax,[ebp-1]; push eax; push <key>
    static const uint8_t prologue[] = {0x55, 0x8B, 0xEC, 0x51, 0x8B, 0x55, 0x08, 0x8D, 0x45, 0xFF, 0x50, 0x68}; uint8_t bytes[sizeof(prologue)]{};
    // ... and its caller: push ebx; mov ecx,ebp; call 4F0530; test al,al
    static const uint8_t caller[] = {0x53, 0x8B, 0xCD, 0xE8, 0x9E, 0x40, 0x38, 0x00, 0x84, 0xC0}; uint8_t at[sizeof(caller)]{};
    hooked = Copy(base + kUsable, bytes, sizeof(bytes)) && !std::memcmp(bytes, prologue, sizeof(bytes)) && Copy(base + kUsableAsked - 8, at, sizeof(at)) && !std::memcmp(at, caller, sizeof(at)) &&
        HookFunction(reinterpret_cast<void*>(base + kUsable), reinterpret_cast<void*>(&Usable), reinterpret_cast<void**>(&usableOriginal));
    AIMP_INFO("device in use: the prompt's can_be_used (4F0530) hook=%d", hooked);
}
bool DeviceInUseHooked() { return hooked; }
void DeviceInUsePressed(uintptr_t base, uintptr_t entity) {
    if (!entity || !Config::Get().deviceInUse || Word(entity) != base + kIconVt) return;
    { Lock l; if (!live) return; }
    du::Key k; if (!PairOf(entity, k)) return;
    const auto kind = HoldOf(k); Lock l; NewLoad(); own.Press(k, kind, GetTickCount()); if (kind) ++stats.presses;
}
void DeviceInUsePhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base || !Config::Get().deviceInUse) return;
    { Lock l; if (!live) { looksAt = false; return; } }
    image = base; const auto now = GetTickCount(); const auto body = npc_position_native::NativePlayer(base, Read);
    hud_notice::Input state; SpectateHud(state);
    du::Now n; n.able = body && (Word(body + 0x33C) & 0xFFFF) && !state.down && !state.gameOver;
    if (n.able) {
        const uint32_t leaf = Word(body + own_interaction::kLeaf);
        n.interaction = leaf; n.device = own_interaction::Device(leaf); n.authored = Word(Word(body + 0x36C)) == base + kAuthoredAction;
        n.animated = n.authored || Word(body + 0x3570) || Word(body + 0x3574); Copy(body + 0x70, n.at, sizeof(n.at));
    }
    FullPlayerNativeContext c; const bool copy = FullPlayerCopyContext(c, false) && c.body;
    bool on; { Lock l; on = partner.state != du::State::Free; }
    const bool grabbed = on && FullPlayerRemoteGetSnapshot().pairedHeld;
    du::Key at; const char* ended = nullptr; bool ownHere = false;
    {
        Lock l; NewLoad(); const auto was = own.state; const auto icon = own.icon; own.Step(n, now);
        if (was == du::State::Pressed && own.state == du::State::Held) { ++stats.uses; if (partner.At(icon)) ++stats.both; }
        const bool before = partner.state != du::State::Free; partner.Step(!state.partnerDown && !grabbed, now);
        if (before && partner.state == du::State::Free) ended = partner.last;
        occupied.store(partner.state != du::State::Free, std::memory_order_release); at = partner.icon; ownHere = own.Says(now) != du::State::Free;
    }
    if (ended && std::strcmp(ended, "let_go")) AIMP_INFO("device in use: the partner's device is free again here (%s)", ended);
    // This player looks at the prompt (UI_Icon+24 bit 0, events 36h/37h) of the device the partner is at.
    bool looks = false;
    if (at && !ownHere && copy && Apart(body, c.body) < kLookM) {
        auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
        if (Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager)) { const auto icon = EntityOf(manager, at); looks = icon && (Word(icon + 0x24) & 1); }
        LeaveCriticalSection(section);
    }
    looksAt = looks;
    if (!at || ownHere) refusedAt = 0;      // free again, or this player is in it: the line of a refused press ends at once
}
void DeviceInUseReset() { Lock l; live = false; peerCount = 0; own.Clear("reset"); partner = {}; occupied = false; looksAt = false; refusedAt = 0; said = du::State::Free; saidIcon = {}; }
void DeviceInUseTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay) {
    const auto self = SteamTransport::Get().SelfSteamId(); uint64_t to[4]{}; unsigned n = 0; du::Message m; bool changed = false; const auto now = GetTickCount();
    {
        Lock l; peerCount = 0;
        if (authority && self && gameplay && Config::Get().deviceInUse) {
            if (authority != self) peers[peerCount++] = authority;
            else for (unsigned i = 0; i < count && peerCount < std::size(peers); ++i) if (admitted && admitted[i] && admitted[i] != self) peers[peerCount++] = admitted[i]; }
        live = peerCount != 0; if (!live) { own.Clear("alone"); partner = {}; occupied = false; said = du::State::Free; saidIcon = {}; return; }
        m.state = own.Says(now); m.icon = m.state == du::State::Free ? du::Key{} : own.icon;
        changed = m.state != said || !(m.icon == saidIcon);
        if (!changed && (m.state == du::State::Free || now - saidAt < du::kSayMs)) return;
        m.ageMs = m.state == du::State::Free ? 0 : now - own.pressedAt; if (!++sequence) ++sequence; m.sequence = sequence;
        said = m.state; saidIcon = m.icon; saidAt = now; n = peerCount; std::memcpy(to, peers, sizeof(to));
    }
    uint8_t bytes[du::Bytes]; const auto size = du::Encode(m, bytes, sizeof(bytes));
    for (unsigned i = 0; i < n; ++i) {
        const bool ok = size && SteamTransport::Get().Send(to[i], bytes, size, changed ? P2PSend::Reliable : P2PSend::Unreliable);
        Lock l; ++(ok ? stats.sent : stats.sendFailed);
    }
}
bool DeviceInUseReceive(uint64_t, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != du::Magic) return false;
    du::Message m; const bool ok = du::Decode(data, size, m); Lock l;
    if (!ok || !live || !Config::Get().deviceInUse) { ++stats.rejected; return true; }
    ++stats.heard; const auto was = partner.icon; if (!partner.Hear(m, GetTickCount())) { ++stats.old; return true; }
    occupied.store(partner.state != du::State::Free, std::memory_order_release);
    if (partner.icon && !(was == partner.icon)) AIMP_INFO("device in use: the partner is at %08X:%08X", partner.icon.leaf, partner.icon.parent);
    return true;
}
bool DeviceInUseNotice() { const auto at = refusedAt.load(); return looksAt.load() || (at && GetTickCount() - at < kRefusedSayMs); }
std::string DeviceInUseJson() {
    const bool notice = DeviceInUseNotice(); Lock l; const auto now = GetTickCount(); char out[900];
    std::snprintf(out, sizeof(out), "{\"enabled\":%s,\"hooked\":%s,\"live\":%s,\"notice\":%s,\"looksAt\":%s,"
        "\"own\":{\"state\":%u,\"says\":%u,\"icon\":\"%08X:%08X\",\"hold\":%u,\"last\":\"%s\"},\"partner\":{\"state\":%u,\"icon\":\"%08X:%08X\",\"forMs\":%u,\"last\":\"%s\"},"
        "\"presses\":%u,\"uses\":%u,\"both\":%u,\"refused\":%u,\"lastRefused\":\"%08X:%08X\",\"sent\":%u,\"sendFailed\":%u,\"heard\":%u,\"old\":%u,\"rejected\":%u}",
        Config::Get().deviceInUse ? "true" : "false", hooked ? "true" : "false", live ? "true" : "false", notice ? "true" : "false", looksAt.load() ? "true" : "false",
        unsigned(own.state), unsigned(own.Says(now)), own.icon.leaf, own.icon.parent, own.hold, own.last, unsigned(partner.state), partner.icon.leaf, partner.icon.parent,
        partner.state == du::State::Free ? 0u : now - partner.since, partner.last, stats.presses, stats.uses, stats.both, stats.refused, stats.lastRefused.leaf, stats.lastRefused.parent,
        stats.sent, stats.sendFailed, stats.heard, stats.old, stats.rejected);
    return out;
}
}  // namespace aimp
