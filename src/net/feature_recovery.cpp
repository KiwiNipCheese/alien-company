#include "net/feature_recovery.h"
#include "net/alien_channel.h"
#include "net/hiding_channel.h"
#include "net/hiding_kill_channel.h"
#include "net/load_channel.h"
#include "net/npc_position_channel.h"
#include "net/pickup_channel.h"
#include "net/player_channel.h"
#include "net/tool_channel.h"
#include "net/transport.h"
#include "game/own_equipment.h"
#include "game/alien_perception.h"
#include "game/door_trace.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/full_player_explosion.h"
#include "game/full_player_heal.h"
#include "game/full_player_thrown.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_replica_native.h"
#include "game/npc_replica_ai.h"
#include "game/full_player_retirement.h"
#include "game/pickup_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/player_hiding_native.h"
#include "game/tool_native.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cstdio>

namespace aimp { namespace {
using namespace feature_recovery;
// failed: the reason while this machine's half has failed, else null. reset: take the half down. idle: its native rest is gone.
// resume: one step of coming up again; true once it works.
struct Ops { const char* (*failed)(); void (*reset)(); bool (*idle)(); bool (*resume)(uint64_t, const uint64_t*, unsigned); };
const Ops kOps[kFeatures] = {
    {   // Hiding; the kill borrows its graph and its revisions, so it starts again behind it.
        [] { const auto s = HidingChannelRead(); return s.failed ? s.reason : nullptr; },
        [] { HidingKillChannelReset(true); HidingChannelRestart(); },
        [] { return PlayerHidingKillNativeRetireReady() && PlayerHidingNativeRestartReady(); },
        [](uint64_t host, const uint64_t* ids, unsigned n) { HidingChannelTick(host, ids, n, true); return HidingChannelGameplayOpen(); },
    },
    {   [] { const auto s = HidingKillChannelRead(); return s.failed ? s.reason : nullptr; },
        [] { HidingKillChannelReset(true); },
        [] { return PlayerHidingKillNativeRetireReady(); },
        // Without hiding there is nothing to kill: it counts as up and prepares itself once hiding is ready (HidingKillChannelTick).
        [](uint64_t, const uint64_t*, unsigned) { return true; },
    },
    {   [] { const auto s = ToolChannelRead(); return s.failed ? s.reason : nullptr; },
        [] { ToolChannelReset(); }, [] { return ToolNativeRetireReady(); },
        [](uint64_t host, const uint64_t* ids, unsigned n) { return ToolChannelPrepare(host, ids, n) && ToolChannelGameplayOpen(); },
    },
    {   [] { const auto s = PickupChannelRead(); return s.failed ? s.reason : nullptr; },
        [] { PickupChannelReset(); }, [] { return PickupNativeRetireReady(); },
        [](uint64_t host, const uint64_t* ids, unsigned n) { return PickupChannelPrepare(host, ids, n) && PickupChannelGameplayOpen(); },
    },
    {   [] { const auto s = NpcPositionChannelRead(); return s.failed ? s.state : nullptr; },
        [] { NpcPositionChannelEnable(false); },
        [] { const auto n = NpcReplicaNativeRead(); return !n.activeOwners && !n.ownedRequests && NpcLifecycleNativeQuiescent(); },
        [](uint64_t, const uint64_t*, unsigned) { NpcPositionChannelEnable(true); return true; },
    },
    {   [] { const auto s = AlienChannelRead(); const auto p = AlienPerceptionRead(); return s.failed ? s.reason : p.failed ? p.state : nullptr; },
        [] { AlienChannelReset(); AlienPerceptionRecover(); }, [] { return AlienPerceptionQuiescent(); },
        [](uint64_t host, const uint64_t* ids, unsigned n) { return AlienChannelPrepare(host, ids, n) && AlienChannelGameplayOpen(); },
    },
    {   [] { const auto s = FullPlayerThrownRead(); return s.failed ? s.reason : nullptr; },
        [] { FullPlayerThrownClear(); }, [] { return FullPlayerThrownRetireReady(); },
        [](uint64_t, const uint64_t*, unsigned) { return FullPlayerThrownRecover(); },
    },
    {   [] { const auto s = FullPlayerExplosionRead(); return s.failed ? s.reason : nullptr; },
        [] { FullPlayerExplosionClear(); }, [] { return true; },
        [](uint64_t, const uint64_t*, unsigned) { return FullPlayerExplosionRecover(); },
    },
    {   []() -> const char* { return DoorNativeReferencesFailed() ? "door_reference_lifetime_changed" : nullptr; },
        [] {}, [] { return true; },
        [](uint64_t, const uint64_t*, unsigned) { return DoorNativeReferencesRecover(); },
    },
};
struct Row { Machine machine; std::string reason, peerReason; uint32_t stoppedAt = 0; };
Row rows[kFeatures];
std::string peerStopping; uint64_t peerLeftAt = 0;
std::atomic<bool> sessionFault{false};
std::atomic<uint32_t> injected{0};      // twin lever: bit per feature, taken by the next tick
std::atomic<bool> attemptFault{false};  // twin lever: one attempt to come in ends as a mandatory binding's would
std::atomic<uint32_t> held{0};          // twin lever: bit per feature that never gets ready in an admission

uint64_t Key() { const auto l = LoadChannelRead(); return l.hostNonce ^ (l.clientNonce << 1 | l.clientNonce >> 63) ^ l.sequence; }
bool Send(uint64_t peer, const Packet& packet) {
    uint8_t bytes[MaxBytes]; const auto n = Encode(packet, bytes, sizeof(bytes));
    return peer && n && SteamTransport::Get().Send(peer, bytes, n, P2PSend::Reliable);
}
bool Admitted(const uint64_t* ids, unsigned count, uint64_t peer) { for (unsigned i = 0; ids && i < count; ++i) if (ids[i] == peer) return true; return false; }
void Stop(unsigned i, uint32_t now) { rows[i].stoppedAt = now ? now : 1; kOps[i].reset(); }
}  // namespace

void FeatureRecoveryReset() {
    for (auto& r : rows) r = {};
    peerStopping.clear(); injected = 0; sessionFault = false;
    // A fault outlives its session in these native halves: the next one starts clean.
    if (AlienPerceptionRead().failed) AlienPerceptionRecover();
    if (FullPlayerThrownRead().failed) { FullPlayerThrownClear(); FullPlayerThrownRecover(); }
    if (FullPlayerExplosionRead().failed) { FullPlayerExplosionClear(); FullPlayerExplosionRecover(); }
    if (DoorNativeReferencesFailed()) DoorNativeReferencesRecover();
}
bool FeatureRecoveryRunning(Feature feature) {
    const auto i = unsigned(feature) - 1; return i < kFeatures && rows[i].machine.phase == Phase::Running;
}
void FeatureRecoveryTick(uint64_t host, const uint64_t* admitted, unsigned count) {
    const auto now = GetTickCount(); const auto peer = count == 1 && admitted ? admitted[0] : 0;
    const auto fault = injected.exchange(0); const auto player = PlayerChannelAdmissionRead();
    for (unsigned i = 0; i < kFeatures; ++i) {
        auto& r = rows[i]; auto& m = r.machine; const auto& ops = kOps[i]; const auto feature = Feature(i + 1);
        if (m.phase != Phase::Stopped) {
            const char* why = ops.failed();
            if (!why && (fault >> i & 1)) why = "twin_injected_failure";
            // A copy held by a grab or an animation admits nothing new: waiting for it is not a failure.
            if (m.phase == Phase::Resuming && !(feature == Feature::Hiding ? player.bound : player.ready)) m.resumingAt = now;
            if (!why && m.ResumeExpired(now)) why = "feature_did_not_come_up_again";
            if (why) {
                r.reason = Clean(why); m.Fail(now, Shared(feature));
                AIMP_WARN("feature %s: failed (%s); it restarts alone in %u ms, the session goes on (failure %u)", Name(feature), r.reason.c_str(),
                    m.WaitMs(now), m.failures);
                Stop(i, now);
            }
        }
        if (m.WantsSend(now)) {
            Packet p; p.kind = Kind::Reset; p.feature = feature; p.key = Key(); p.round = m.round; p.waitMs = m.WaitMs(now); p.reason = r.reason;
            if (Send(peer, p)) m.Sent(now);
        }
        if (m.phase == Phase::Stopped) {
            const bool idle = ops.idle(), late = now - r.stoppedAt > kIdleMs;
            if (!idle && late && ops.failed()) { r.stoppedAt = now; ops.reset(); }      // its clean-up failed as well: once more
            m.Resume(now, idle || late);
        }
        if (m.phase == Phase::Resuming && !ops.failed() && ops.resume(host, admitted, count)) {
            m.Up(); AIMP_INFO("feature %s: synchronised again after %u ms", Name(feature), unsigned(now - r.stoppedAt));
        }
    }
}
void FeatureRecoveryLeaveOut(Feature feature, const char* why) {
    const auto i = unsigned(feature) - 1; if (i >= kFeatures || rows[i].machine.phase == Phase::Stopped) return;
    const auto now = GetTickCount(); auto& r = rows[i];
    r.reason = Clean(why); r.machine.Fail(now, Shared(feature));
    AIMP_WARN("feature %s: left out of the admission (%s); the friend comes in without it, it is tried again in %u ms", Name(feature), r.reason.c_str(), r.machine.WaitMs(now));
    Stop(i, now);
}
unsigned FeatureRecoveryLeftOut() { unsigned n = 0; for (const auto& r : rows) n += r.machine.phase != Phase::Running; return n; }
bool FeatureRecoveryTwinHolds(Feature feature) { return twin::Active() && (held.load() >> (unsigned(feature) - 1) & 1); }
bool FeatureRecoveryReceive(uint64_t sender, const uint8_t* data, unsigned size, bool gameplay) {
    if (!data || size < 4 || Get(data, 4) != Magic) return false;
    Packet p; if (!Decode(data, size, p)) return true;
    if (p.kind == Kind::Stopping) {
        if (peerStopping != p.reason) AIMP_WARN("the partner's game stops the session: %s", p.reason.c_str());
        peerStopping = p.reason; if (p.reason == kLeftByHand) peerLeftAt = GetTickCount64(); return true;
    }
    if (!gameplay || p.key != Key() || !LoadChannelRead().gameplayReady || LoadChannelRead().peer != sender) return true;
    const auto i = unsigned(p.feature) - 1; auto& r = rows[i]; auto& m = r.machine; const auto now = GetTickCount();
    if (p.kind == Kind::Ack) { m.PeerAck(p.round); return true; }
    if (p.round != m.peerRound) {
        r.peerReason = p.reason;
        AIMP_WARN("feature %s: the partner's half failed (%s); it restarts here too", Name(p.feature), p.reason.c_str());
        if (m.PeerReset(now, p.round, p.waitMs)) Stop(i, now);
    }
    Packet ack; ack.kind = Kind::Ack; ack.feature = p.feature; ack.key = p.key; ack.round = p.round; Send(sender, ack);
    return true;
}
void FeatureRecoverySendStopping(uint64_t peer, const char* reason) {
    Packet p; p.kind = Kind::Stopping; p.reason = Clean(reason); if (!p.reason.empty()) Send(peer, p);
}
bool FeatureRecoveryPeerLeft(uint32_t* agoMs) { if (agoMs) *agoMs = peerLeftAt ? uint32_t(GetTickCount64() - peerLeftAt) : 0; return peerLeftAt != 0; }
void FeatureRecoveryPeerIsIn() { peerLeftAt = 0; }
const char* FeatureRecoveryPeerReason() { return peerStopping.c_str(); }
const char* FeatureRecoveryTwinCommand(const std::string& command) {
    if (!twin::Active()) return "twin_only";
    const auto name = command.substr(command.find(':') + 1);
    if (name == "equipment") { FullPlayerEquipmentTwinFail(); return "feature_fails"; }                  // the copy's next look
    if (name == "takeover") { FullPlayerEquipmentTwinRefuseTakeover(true); return "feature_fails"; }     // no copy takes over the retired one's catalog ...
    if (name == "takeover_ok") { FullPlayerEquipmentTwinRefuseTakeover(false); return "feature_works"; } // ... until now
    if (name == "copy_item_mark") { FullPlayerEquipmentTwinMark(); return "feature_fails"; }           // the copy's item is lit, its owner's is not
    if (name == "medical") { FullPlayerHealTwinFail(); return "feature_fails"; }                         // the copy's next medkit use
    if (name == "copy_held") { FullPlayerRemoteTwinHeld(8000); return "feature_fails"; }                 // stuck in an animation, its owner free
    if (name == "copy_grab") { FullPlayerRemoteTwinGrab(true, false); return "feature_fails"; }          // in a grab whose end is lost
    if (name == "copy_grab_stuck") { FullPlayerRemoteTwinGrab(true, true); return "feature_fails"; }      // ... and nothing on this machine ends it
    if (name == "copy_grab_ok") { FullPlayerRemoteTwinGrab(false, false); return "feature_works"; }
    if (name == "copy_fall") { FullPlayerRemoteTwinFall(false); return "feature_fails"; }                // out of the world, until the engine freezes its body
    if (name == "copy_fall_old") { FullPlayerRemoteTwinFall(true); return "feature_fails"; }             // ... which is fatal, as until 0.10.23
    if (name == "copy_destroyed") { FullPlayerRemoteTwinDestroy(); return "feature_fails"; }             // the engine takes its body away
    if (name == "load") { LoadChannelTwinFail(); return "feature_fails"; }                               // the load barrier, for good
    if (name == "npc_actor") return NpcLifecycleNativeTwinFail() ? "feature_fails" : "no_tracked_actor"; // one NPC's lifetime
    if (name == "session") { sessionFault = true; return "feature_fails"; }                              // the whole link, as a real fault
    // What used to make a host unjoinable, each in turn (scenario rejoin_five_faults).
    if (name == "own_hands") { OwnEquipmentTwinHands(true); return "feature_fails"; }                     // ... and its hands
    if (name == "own_hands_ok") { OwnEquipmentTwinHands(false); return "feature_works"; }
    if (name == "own_light") { OwnEquipmentTwin(true); return "feature_fails"; }                          // this machine's own flashlight
    if (name == "own_light_ok") { OwnEquipmentTwin(false); return "feature_works"; }
    if (name == "attempt") { attemptFault = true; return "feature_fails"; }                              // this machine's next admission, once
    if (name == "retirement") { FullPlayerRetirementTwinFail(); return "feature_fails"; }                // the next copy's receipt, once its body is gone
    if (name == "equipment_stuck") { FullPlayerEquipmentTwinStuck(true); return "feature_fails"; }       // no look is ever finished ...
    if (name == "equipment_stuck_ok") { FullPlayerEquipmentTwinStuck(false); return "feature_works"; }   // ... until now
    if (name == "npc_references") { NpcLifecycleNativeTwinQuarantine(); return "feature_fails"; }        // a reference the engine did not take back
    if (name == "npc_scripts") { NpcReplicaScriptsTwinQuarantine(); return "feature_fails"; }
    if (name.rfind("admission_", 0) == 0) {                                                              // admission_<feature>, admission_ok
        if (name == "admission_ok") { held = 0; return "feature_works"; }
        const auto late = Parse(name.substr(10)); if (!uint8_t(late)) return "unknown_feature";
        held |= 1u << (unsigned(late) - 1); return "feature_fails"; }
    const auto feature = Parse(name);
    if (!uint8_t(feature)) return "unknown_feature";
    // Hiding breaks where it broke in play: in its native half, with whatever it holds at that moment.
    if (feature == Feature::Hiding) PlayerHidingNativeTwinFail(); else injected |= 1u << (unsigned(feature) - 1);
    return "feature_fails";
}
bool FeatureRecoveryTwinAttemptFault() { return attemptFault.load() && attemptFault.exchange(false); }
bool FeatureRecoveryTwinSessionFault() { return sessionFault.exchange(false); }
std::string FeatureRecoveryJson() {
    std::string out = "{\"peerStopping\":\"" + peerStopping + "\"";
    for (unsigned i = 0; i < kFeatures; ++i) {
        const auto& r = rows[i]; const auto& m = r.machine; char row[420];
        std::snprintf(row, sizeof(row), ",\"%s\":{\"phase\":\"%s\",\"failures\":%u,\"total\":%u,\"peerTotal\":%u,\"recovered\":%u,\"reason\":\"%s\",\"peerReason\":\"%s\"}",
            Name(Feature(i + 1)), PhaseName(m.phase), m.failures, m.total, m.peerTotal, m.recovered, r.reason.c_str(), r.peerReason.c_str());
        out += row;
    }
    return out + "}";
}
}  // namespace aimp