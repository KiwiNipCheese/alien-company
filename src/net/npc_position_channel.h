#pragma once
#include <cstdint>
#include <string>
#include "game/npc_position_native.h"
namespace aimp {
struct NpcReplicaBootstrapKey;
// Host: the incarnation this channel streams for the exact captured actor (its
// id), for other lanes that name the same NPC (the hiding kill).
bool NpcPositionChannelSourceIncarnation(const NpcPositionActor&,uint32_t& incarnation);
// Client: the bound passive replica of the host's actor on `path` and the
// incarnation the host's latest state names for it.
bool NpcPositionChannelReplica(const entity_path::Path& path,NpcPositionActor& actor,uint32_t& incarnation);
bool NpcPositionReplayBootstrapKeyRead(NpcReplicaBootstrapKey&);
struct NpcPositionChannelSnapshot {
    bool enabled=true,scopeReady=false,correctionAvailable=false,failed=false;
    const char* state="waiting_for_level";
    uint64_t self=0,host=0;
    uint32_t generation=0,localActors=0,peers=0,boundPeers=0;
    uint32_t sent=0,received=0,rejected=0,unknownActors=0;
    uint32_t lifecycleGivenUp=0,healthGivenUp=0;   // single actors whose lifetime or health was taken up anew
    // pairedRetired: failed native grab encounters retired individually.
    // untrackedActors: captured NPCs beyond the 18 tracked slots (native-local).
    uint32_t pairedRetired=0,untrackedActors=0;
    // Host begin journal (net/npc_paired_journal.h): open states sent ahead of an End the peer was never
    // sent open; End-only states sent once; and their suppressed re-sends.
    uint32_t pairedJournalSent=0,pairedEndOnlySent=0,pairedEndOnlySuppressed=0;
    // Generic roster (by script pair, any species). Host: rosterRevision/
    // rosterCount it announces. Client: hostRosterCount it received,
    // awaitingLocal host NPCs it has no local actor for (lifecycle),
    // localOnly local NPCs the host does not stream (stay native-local),
    // replicas local actors enrolled as replicas of the host's stream.
    uint32_t rosterRevision=0,rosterCount=0,hostRosterCount=0,awaitingLocal=0,localOnly=0,replicas=0;
    uint32_t nativeQueued=0,nativeRefused=0;
    // nativeRefused by stage: lifecycle enrollment, health outcome, native replica (its reasons: native.refusals).
    uint32_t refusedLifecycle=0,refusedHealth=0,refusedReplica=0;
    // poseSources counts fresh native captures, including a still-fresh sample
    // already sent in an earlier poll. It is independent of transmit cadence.
    // poseSent/poseReceived count ANP2 datagrams: one per pose.
    uint32_t poseSent=0,poseReceived=0,poseQueued=0,poseRejected=0,poseSources=0;
    // Host cadence and codec (net/npc_pose_rate.h, net/pose_codec.h):
    // poseSkipped fresh captures not due yet; poseUnencodable poses that fit no
    // datagram at any precision; poseDegraded sent below full precision;
    // poseNoRig poses without this end's own authored rig under their key.
    uint32_t poseSkipped=0,poseUnencodable=0,poseDegraded=0,poseNoRig=0,poseLastBytes=0;
    uint64_t poseBytes=0,poseBytesReceived=0;
    uint32_t matched=0,drifting=0,stale=0,corrected=0;
    float maxDistance=0,rmsDistance=0,maxRootPhysicsError=0;
};
void NpcPositionChannelTick(uint64_t host,const uint64_t* admitted,unsigned count);
bool NpcPositionChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void NpcPositionChannelReset();
void NpcPositionChannelRemove(uint64_t peer);
const char* NpcPositionChannelEnable(bool enabled);
NpcPositionChannelSnapshot NpcPositionChannelRead();
struct NpcTraceBody {uint32_t leaf=0,parent=0;uintptr_t body=0;};
unsigned NpcPositionChannelBodies(NpcTraceBody* out,unsigned capacity);   // Present thread; the present, living actors (game/move_trace.cpp)
void NpcPositionChannelFail(const char* reason);   // twin lever: what a fault of one NPC does to the channel
bool NpcPositionChannelAbortsPending();   // terminal Aborts that still wait for the transport
bool NpcPositionChannelBootstrapReady(uint64_t host,uint32_t generation);
const char* NpcPositionRecordStart();
const char* NpcPositionRecordStartAt(uint32_t sourceStartMs);
const char* NpcPositionRecordStop();
const char* NpcPositionReplayStart(bool faults=false);
const char* NpcPositionReplayPrepare(bool faults=false);
const char* NpcPositionReplayRunAt(uint32_t timelineStartMs);
const char* NpcPositionReplayStop();
// Same per-actor load admission used by network clients, with an explicit local
// replay identity. Arm before native checkpoint load; transfer to real replicas.
bool NpcPositionReplayPrimeLoad(uint32_t sourceStartMs,uint32_t expectedGeneration);
bool NpcPositionReplayBootstrapActive();
bool NpcPositionReplayBootstrapWorldReady();
bool NpcPositionReplayBootstrapIdle();
bool NpcPositionReplayBootstrapFailed();
bool NpcPositionReplayBootstrapCommit();
bool NpcPositionReplayBootstrapCancel();
struct NpcPositionReplayStatus {bool recording=false,prepared=false,replaying=false,failed=false;uint32_t startedMs=0,durationMs=0,sourceStartMs=0;std::string reason;};
NpcPositionReplayStatus NpcPositionReplayRead();
bool NpcPositionRecordingSource(uint32_t& sourceStartMs);
bool NpcPositionSourceActionsEnded();
const char* NpcPositionExerciseSourceDespawn();
}
