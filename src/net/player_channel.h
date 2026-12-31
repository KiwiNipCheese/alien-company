#pragma once
#include <cstdint>
#include <string>
namespace aimp {
void PlayerChannelTick(const uint64_t* admitted,unsigned count,bool ingressReady,uint64_t host=0,bool gameplayInput=true);
struct PlayerChannelAdmissionSnapshot {
    uint64_t host=0,peer=0,localEpoch=0,peerEpoch=0;
    uint32_t generation=0,peerGeneration=0;
    bool bound=false,physical=false,equipmentLocal=false,equipmentPeer=false,health=false,ready=false,failed=false;
    bool replayPhysical=false; // Actual offline receiver proof; never a peer Applied acknowledgment.
    bool waived=false; // the equipment of one of the two is not there (yet) and the admission went on without it
    bool held=false; // Twin testbed only: ready withheld by [debug] admission_ready_delay_ms (net/admission_skew.h).
    const char* state="disabled"; // Player channel state/revocation reason (static string).
};
PlayerChannelAdmissionSnapshot PlayerChannelAdmissionRead();
void PlayerChannelWaiveEquipment();   // until the next handshake
// Arm the fresh source journal before Session releases local ordinary input.
// False leaves input held until fresh native source/equipment admission exists.
bool PlayerChannelGameplayOpen();
// Present/session-thread admission for a native interaction request. Uses the
// already admitted input clock without refreshing it or any input/health lease.
// Explicit local replay uses its completed native receiver/equipment baseline
// after RunAt; it never arms observer input capture or fabricates a peer ACK.
// The native consumer must separately recheck the exact body and reach at apply.
// windowMs 0: ordinary interactions (doors, pickups) get the peer's movement
// lease, PlayerChannelInteractionWindowMs(); an ordered, already completed
// native action (tool/hack) passes session_timeouts::kOrderedEventMaxAgeMs.
bool PlayerChannelAdmitInteraction(uint64_t peer,uint64_t sourceEpoch,
                                  uint32_t sourceMs,uint16_t declaredAge,uint32_t now,
                                  uint32_t* admittedAgeMs=nullptr,uint32_t windowMs=0);
// windowMs 0: heartbeats/continuous samples get the movement lease; an ordered,
// acknowledged state (hiding State) passes session_timeouts::kOrderedEventMaxAgeMs.
bool PlayerChannelAdmitScriptedState(uint64_t peer,uint64_t sourceEpoch,uint32_t sourceMs,uint16_t declaredAge,uint32_t now,uint32_t* admittedAge=nullptr,bool terminalHiding=false,uint32_t windowMs=0);
// Admission window for the peer's reliable interaction requests and events:
// its current movement lease (net/frame_window.h Lease), 250 ms at 20+ fps on
// both ends, wider by measured frame time below that, plus one retransmission
// on the measured link (frame_window::ReliableWindowMs; +0 at ~0 ms RTT).
uint32_t PlayerChannelInteractionWindowMs();
// The peer's source clock as the movement receiver maps it (diagnostics):
// later re-anchors for drift/route changes (player_wire::Receiver).
// anchorOffset: peer capture tick minus our tick at the anchor (the peer's
// GetTickCount offset less the least one-way delay seen).
struct PlayerChannelClockSnapshot {bool ready=false;uint32_t later=0,laterMs=0,leaseMs=0,windowMs=0;int32_t anchorOffset=0;};
PlayerChannelClockSnapshot PlayerChannelClockRead();
void PlayerChannelLocalTick(); // Explicit offline recording/replay, even with net off.
// True keeps only the admitted health/ack ingress alive during exact native
// player-death retirement. False means final outcomes sealed or a bounded
// failure/timeout; callers may then close the load barrier and reset channels.
bool PlayerChannelDrainTerminalHealth(uint64_t host);
// The terminal drain of a dead copy has finished (acknowledged, failed or timed
// out): its seal decides whether the dead body can be destroyed natively.
bool PlayerChannelTerminalSettled();
const char* PlayerChannelTerminalState();
// Host retiring its peer (rejoin): seal the copy's native death from the copy's
// own retained identity when no terminal drain sealed it, so the dead body can
// be destroyed and the private contexts reused. True when sealed or alive.
bool PlayerChannelSealRetiredDeadCopy();
bool PlayerChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void PlayerChannelReset();
void PlayerChannelRemove(uint64_t peer);
uint64_t PlayerChannelBoundPeer();
const char* PlayerChannelRecordStart();
const char* PlayerChannelRecordStartAt(uint32_t sourceStartMs);
const char* PlayerChannelRecordStop();
const char* PlayerChannelReplayStart(bool faults=false);
// Explicit offline host-perception exercise using the actual recorded-input
// player receiver. Native NPC AI remains authoritative in this local scene.
const char* PlayerChannelPerceptionReplayStart();
const char* PlayerChannelReplayPrepare(bool faults=false);
const char* PlayerChannelReplayRunAt(uint32_t timelineStartMs);
const char* PlayerChannelReplayStop();
struct PlayerChannelReplayStatus {
    bool recording=false,prepared=false,replaying=false,baselineReady=false,failed=false,finished=false;
    uint32_t sourceStartMs=0,startedMs=0,durationMs=0;
    bool terminalRecorded=false;uint32_t terminalRecordedAt=0;
    std::string reason;
};
PlayerChannelReplayStatus PlayerChannelReplayRead();
// Same process, recorded generation or one clean checkpoint load later.
// Metadata validation performs no native admission or construction.
bool PlayerChannelRecordingSource(uint32_t& sourceStartMs);
// Exact source equipment already written to the active PPR recorder. A fresh
// native snapshot alone cannot establish a cross-stream recording dependency.
bool PlayerChannelRecordedEquipmentItem(uint32_t revision,uint32_t itemKey,uint32_t count);
std::string PlayerChannelJson();
}
