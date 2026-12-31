#pragma once
#include "game/npc_position_native.h"
#include "net/npc_snapshot.h"
#include "net/pose_codec.h"
#include <string>

namespace aimp {
// Roster is the result of NpcPositionCapture after the executable/archive scope
// proof. Channel owns admission/epoch/tombstones; this adapter pins the local
// lifetime again at evaluated-pose capture and native query/visual consumption.
void NpcPoseObserveRoster(const NpcPositionActor* actors,unsigned count,bool captureEnabled);
// Independent exact direct-M07 Alien observation. Neither species observation
// or reset retires the other species' rows. nullptr closes the Alien source.
void NpcPoseObserveAlien(const NpcPositionActor* actor,bool captureEnabled);
bool NpcPoseCapture(const NpcPositionActor&,avatar::Frame& out,uint64_t& rigKey,uint32_t& sampledMs,float physicsOut[3]=nullptr);
// The pinned actor's authored rig (topology + local reference TRS) as the pose
// codec uses it, read again and re-keyed: true only when its key still equals
// the key pinned for this exact actor. Host encoder and client decoder both
// use their own actor's rig; the wire carries only the key.
bool NpcPoseRig(const NpcPositionActor&,pose_codec::Rig& out);
// periodMs: the host's promise for this actor's next pose (0: the historical
// 20 Hz stream). Freshness, interpolation-gap and hold windows scale with it.
void NpcPoseWant();   // host: the poses are sent within a frame or two; the next completed one of every NPC is captured
void NpcPoseSetGrabGlide(bool on);   // [spawn] grab_glide
bool NpcPoseDrawnPlace(uintptr_t body,float out[3],bool& composed);   // client: where the picture of a replica is now, its body may be elsewhere (measuring; kinds that glide)
void NpcPoseDrawn(uint32_t& drawn,uint32_t& waited);   // client: poses drawn of near NPCs so far; waited: beyond the newest one, so it stood still
bool NpcPoseSubmit(const NpcPositionActor&,const npc_snapshot::Frame&,uint32_t receivedAt,uint32_t periodMs=0);
// Native animator completion prepared the same exact admitted frame/rig and
// private model-space composition used by rendering. This does not mean the
// actor was visible or that a renderer consumed the prepared pose.
bool NpcPoseNativeReady(const NpcPositionActor&,const npc_snapshot::Binding&);
// Mandatory native bone0 cache actually consumed the admitted timeline pose
// and returned a matching world matrix. Optional authored cache indices and
// sight visits have separate receipts and are not invented readiness bits.
bool NpcPoseGameplayReady(const NpcPositionActor&,const npc_snapshot::Binding&);
void NpcPoseRemove(const entity_path::Path&);
void NpcPoseReset();
void NpcPoseResetAlien();
bool NpcPoseAvailable();
// Installs the channel7 query, original matrix consumer and graphics staging /
// geometry-return receipts. Native root composition, output matrices, packed
// GPU data and geometry offsets remain exclusively engine-written. Graphics
// receipts prove that native path, not onscreen visibility or pixel correctness.
bool NpcPoseInstallGameplay(uintptr_t imageBase);
// [spawn] remote_item_follow: a held item is placed at the drawn weapon bone of a replica, and the partner's hands get the engine's own
// goal instead of the drawn one (npc_pose_native.cpp kItemCaller). Follows: switched on and the placement (3BBC20) is hooked.
void NpcPoseSetItemFollow(bool on);
bool NpcPoseItemFollows();
// The check of drawn replicas (npc_pose_native.cpp SkinPack/SkinBind): did the graphics card really get the host's pose? It only fills the receipts of
// npc-sync.json. It hashes every bone of every drawn mesh of every replica, on the drawing thread: a frame grew by 1 to 4 ms
// for each NPC. 0: never (a player build), 1: in short windows, 2: at every draw (until 0.10.20; to measure against).
void NpcPoseSetDrawChecks(int mode);
void NpcPoseSetKillPicture(bool on);          // [net] npc_kill_picture: corpses leave the lock of the pictures alone, a picture waits for it; a held body is drawn from afar
void NpcPoseSetHold(uint32_t ms);              // [net] npc_pose_hold_ms
std::string NpcPoseJson();

// Source pins cross only the original2A55F0 batch call. It joins actual2A5040
// workers before source capture; no source storage lock spans that call.
struct NpcPoseSourceBatchPin {
    uint64_t lease=0,phase=0,rigKey=0;
    uintptr_t body=0,animator=0,pose=0,model=0,animated=0;
    uint32_t generation=0,id=0;unsigned row=0;
};
struct NpcPoseSourceBatch {NpcPoseSourceBatchPin actors[18]{};unsigned count=0;};
void NpcPoseSourceBatchBegin(const uintptr_t* bodies,unsigned count,NpcPoseSourceBatch&);
void NpcPoseSourceBatchComplete(NpcPoseSourceBatch&,uint32_t completedMs);
// The worker hook records actual completion before any optional try-lock, and
// prepares receivers under independent per-actor storage locks. The sole getter
// hook supplies private inputs to the original visual mapper/consumer. There
// is no extra evaluation or native pose-array/validity mutation.
void NpcPoseSetHook(uintptr_t imageBase,bool getterInstalled,bool phaseInstalled,bool batchInstalled);
// Scope only the original2A5040 worker. This pins one admitted actor's query
// and visual input until its native consumers return; it never takes CATHODE.
void NpcPoseDrop(uintptr_t animator);                      // before the pose worker: a body let go drops from the host's pose
void NpcPoseDropBatch(const uintptr_t* bodies,unsigned count,bool before);     // around the engine's animation step: a trace for the log
bool NpcPoseDropWantsCollision(uintptr_t dolls);            // ragdoll_pose.cpp Drive, once an update for every ragdoll
const char* NpcPoseDropTwin(const char* what);             // twin-drop:sunk:<cm>|lift:<0|1>
uintptr_t NpcPoseAnimationBegin(uintptr_t animator);
void NpcPoseAnimationEnd(uintptr_t token,uintptr_t animator);
void NpcPoseAnimationComplete(uintptr_t animator);
uintptr_t NpcPoseProcessArray(uintptr_t pose,uintptr_t array,uintptr_t caller);
}
