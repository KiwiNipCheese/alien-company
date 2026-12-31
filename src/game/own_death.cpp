#include "game/own_death.h"
#include "game/native_health_sync.h"
#include "game/npc_position_native.h"
#include "game/spectate.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>

namespace aimp { namespace {
namespace od = own_death;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Read(uintptr_t at, uint32_t* out) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), 4); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }
// Under the lock.
od::Watch watch; uint64_t peer = 0; bool live = false, host = false; uint32_t tell = 0, heardSerial = 0, asked = 0;
struct { uint32_t told = 0, heard = 0, downs = 0, rejected = 0, sendFailed = 0; const char* last = "none"; } stats;
}  // namespace
void OwnDeathReset() { Lock l; live = false; peer = 0; tell = asked = heardSerial = 0; watch.since = watch.toldAt = 0; }
void OwnDeathTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay) {
    const auto self = SteamTransport::Get().SelfSteamId(); uint32_t serial = 0; uint64_t to = 0;
    {
        Lock l; peer = 0; host = authority && authority == self;
        if (authority && self && gameplay && Config::Get().ownDeaths) {
            if (!host) peer = authority; else for (unsigned i = 0; i < count && !peer; ++i) if (admitted && admitted[i] && admitted[i] != self) peer = admitted[i]; }
        live = peer != 0; if (!live) { tell = asked = 0; return; }
        if (host || !tell) return;
        serial = tell; tell = 0; to = peer;
    }
    uint8_t bytes[od::Bytes]; const auto size = od::Encode(serial, bytes, sizeof(bytes)); const bool ok = size && SteamTransport::Get().Send(to, bytes, size, P2PSend::Reliable);
    Lock l; ++(ok ? stats.told : stats.sendFailed);
}
bool OwnDeathReceive(uint64_t, const uint8_t* data, unsigned size) {
    uint32_t magic = 0, serial = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != od::Magic) return false;
    const bool ok = od::Decode(data, size, serial); Lock l;
    if (!ok || !Config::Get().ownDeaths || !host) { ++stats.rejected; return true; }
    ++stats.heard; if (serial != heardSerial) { heardSerial = serial; asked = GetTickCount() | 1; }
    return true;
}
void OwnDeathPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base || !manager) return;
    bool isHost; { Lock l; if (!live || (host && !asked)) return; isHost = host; }
    const auto downs = SpectateWhoIsDown(); const uint32_t now = GetTickCount();
    if (isHost) {
        { Lock l; if (downs.partner || downs.gameOver) { asked = 0; stats.last = "known"; return; } asked = 0; }
        const char* answer = NativePlayerHealthDebugKill(true);        // the commit of 0, in the copy's own phase: [net] spectate makes a down of it, as of every blow
        { Lock l; ++stats.downs; stats.last = answer; }
        AIMP_WARN("own death: the friend's own game has killed its player (a script of the level); here it goes down like from any other blow: %s", answer); return; }
    const uintptr_t body = npc_position_native::NativePlayer(base, Read); const uint32_t action = body ? Word(body + 0x36C) : 0;
    const bool dying = action && Word(action) == base + 0xEAC340;       // the reaction to a deadly blow (spectate.cpp DeathReaction)
    uint32_t serial; { Lock l; serial = watch.Step(dying, downs.own || downs.gameOver, now); if (serial) tell = serial; }
    if (serial) AIMP_WARN("own death: a script of this level has killed this player and the host knows nothing of it: told (%u)", serial);
}
std::string OwnDeathJson() {
    Lock l; char out[220]; _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"on\":%s,\"live\":%s,\"told\":%u,\"heard\":%u,\"downs\":%u,\"rejected\":%u,\"sendFailed\":%u,\"last\":\"%s\"}",
        Config::Get().ownDeaths ? "true" : "false", live ? "true" : "false", stats.told, stats.heard, stats.downs, stats.rejected, stats.sendFailed, stats.last); return out;
}
}  // namespace aimp