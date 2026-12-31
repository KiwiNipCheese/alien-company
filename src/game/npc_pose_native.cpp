#include "game/npc_pose_native.h"
#include "game/own_player_pin.h"
#include "game/copy_pose.h"
#include "game/evaluated_pose_rig.h"
#include "game/evaluated_pose_snapshot.h"
#include "game/npc_replica_native.h"
#include "game/alien_replica_native.h"
#include "game/authored_alien_policy.h"
#include "game/npc_paired_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/npc_native_action.h"
#include "game/npc_death_fall.h"
#include "game/character_spawn.h"
#include "net/npc_pose_wire.h"
#include "core/hooks.h"
#include "game/npc_glide.h"
#include "core/log.h"
#include "core/frame_cost.h"
#include <windows.h>
#include <intrin.h>
#include <sstream>
#include <iomanip>
#include <atomic>

namespace aimp {namespace {
constexpr uint32_t kHeadBone=0x305A7FC3;   // as copy_pose.cpp
uintptr_t npcPoseBase=0;bool npcPoseInstalled=false,npcPoseGetterInstalled=false,npcPosePhaseInstalled=false,npcPoseBatchInstalled=false;
SRWLOCK npcPoseLock=SRWLOCK_INIT;
// Workers must never wait for CATHODE: its owner can be joining this worker.
// This separate fence prevents row revocation/rebinding across a synchronous
// native query. The storage lock is never held across the original function.
SRWLOCK npcPoseQueryFence=SRWLOCK_INIT;
struct QueryWriteFence {
    bool held=false;
    explicit QueryWriteFence(bool wait=true){if(wait){AcquireSRWLockExclusive(&npcPoseQueryFence);held=true;}
        else held=TryAcquireSRWLockExclusive(&npcPoseQueryFence)!=0;}
    ~QueryWriteFence(){if(held)ReleaseSRWLockExclusive(&npcPoseQueryFence);}
};
// The engine works the characters' poses out on several threads at once. One without a scope of its own (a corpse) took this fence for itself for a moment in
// every frame, and whoever needed it for a picture then gave up at the first try. With six corpses about, the next body that was let go was turned away in
// two frames of three and stood up in its neutral stance. The holders are done within microseconds, so a picture waits for them.
// Only with [net] npc_kill_picture (NpcPoseSetKillPicture): living NPCs lost a single picture in a whole game to it, the bodies let go need it.
std::atomic<bool> fenceWaits{true};                          // twin-drop:wait:<0|1>
std::atomic<uint32_t> fenceMissed{0},fenceWaited{0};         // pictures of living NPCs lost to it; pictures that waited
bool QueryReadFence(){
    if(TryAcquireSRWLockShared(&npcPoseQueryFence))return true;
    if(!fenceWaits.load(std::memory_order_relaxed))return false;
    LARGE_INTEGER frequency,start,now;QueryPerformanceFrequency(&frequency);QueryPerformanceCounter(&start);
    do{for(unsigned i=0;i<32;++i)YieldProcessor();
        if(TryAcquireSRWLockShared(&npcPoseQueryFence)){++fenceWaited;return true;}
        QueryPerformanceCounter(&now);
    }while((now.QuadPart-start.QuadPart)*1000<frequency.QuadPart);          // one millisecond at most: never a frame, and no deadlock if this thread holds it
    return false;
}
bool npcPoseGameplayInstalled=false;
using BoneQueryFn=uint8_t(__thiscall*)(void*,int,int,float*);
BoneQueryFn originalBoneQuery=nullptr;
void* boneOperandResume=nullptr;
using WeightedPoseFn=void(__thiscall*)(void*,const bones::Trs*,unsigned);
WeightedPoseFn originalWeightedPose=nullptr;
using MapPoseFn=void(__cdecl*)(void*,const bones::Trs*,const bones::Trs*,bones::Trs*,int);
MapPoseFn originalMapPose=nullptr;
using SkinPackFn=void(__thiscall*)(void*,unsigned,float*,const float*);
using SkinBindFn=void(__thiscall*)(void*,uint32_t,unsigned);
SkinPackFn originalSkinPack=nullptr;SkinBindFn originalSkinBind=nullptr;
constexpr unsigned PoseActors=18,PoseSamples=16;
constexpr uint32_t PoseFreshMs=250;
// A pose captured on its own beat was up to 62 ms old when the channel sent it, and the friend's game shows NPCs that much later to have a pose on
// both sides. The channel says a frame or two before it sends (NpcPoseWant), and that frame's pose is captured.
constexpr uint32_t CapturePeriodMs=50;std::atomic<uint32_t> poseWanted{0};
// Drawn poses of near NPCs, and how many of them stood still because the next one had not come (NpcPoseDrawn).
std::atomic<uint32_t> posesDrawn{0},posesWaited{0};
std::atomic<bool> grabGlides{true};           // [spawn] grab_glide (NpcPoseSetGrabGlide)
constexpr float PoseResidualMetres=.8f;
// A body that is held (its health says 1, net/npc_kill_picture.h) is drawn where the host has it, however far its own is behind: the Alien pulls its victim in at
// up to 7 m/s, the replica came 1.7 m after it, and stood there in its neutral stance for 0.36 s. Nobody touches it meanwhile.
constexpr float HeldResidualMetres=8.f;
// After a late picture (npc_pose_hold_ms) its body has to catch up, and the Alien is more than .8 m behind at once: for LateReachMs its picture may be so far from
// it, on the same floor. It fell into its own stance for single frames (6 frames, 27 poses refused for the distance).
constexpr float LateResidualMetres=3.f,LateHeightMetres=.75f;constexpr uint32_t LateAfterMs=150,LateReachMs=1000;
std::atomic<bool> heldReaches{true};                         // twin-drop:reach:<0|1>
// [net] npc_pose_hold_ms: a stream that is only late (a hitch of 300 ms here, there or on the way) leaves the last picture standing for so long and goes over
// into the next. Until then a replica fell back into its own neutral stance after 100 ms without a pose or 250 ms without a place, and out of it again. 0: so.
std::atomic<uint32_t> poseHoldMs{0};
// NpcPoseSetDrawChecks. Nothing that is drawn, sent or decided reads these receipts. In mode 1 a window is longer than a frame at 20 fps and comes back
// before PoseFreshMs is over, so that npc-sync.json's renderFresh keeps its meaning.
constexpr uint32_t DrawCheckEveryMs=200,DrawCheckForMs=60;
std::atomic<int> drawChecks{2};
bool DrawChecked(){const int mode=drawChecks.load(std::memory_order_relaxed);return mode==2||(mode==1&&GetTickCount()%DrawCheckEveryMs<DrawCheckForMs);}
bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t value=0;Read(at,&value);return value;}
bool PoseHeld(uintptr_t body){return (Word(body+0x33C)&0xffff)==1;}
// periodMs: the host's promise for this actor's next pose (0: 20 Hz stream).
struct Sample {avatar::Frame frame;uint32_t tick=0,receivedAt=0,periodMs=0;};
struct SkinReceipt {
    uintptr_t component=0,resource=0,matrices=0,inverse=0;
    uint64_t lease=0,serial=0;uint32_t count=0,hash=0,at=0,tick=0,sequence=0;
    float yaw=0,residual=0;bool interpolated=false,uploaded=false;
    uintptr_t staging=0;uint32_t capacity=0,offset=0,uploadedAt=0,packedHash=0;
};
struct Row {
    npc_glide::Glide glide;uint32_t drawnAt=0;bool drawnComposed=false;     // where this replica was drawn last, in the world
    bool allocated=false,valid=false,seen=false,captureEnabled=false,admitted=false,closed=false;
    // legacyAlien: pinned by the legacy Alien channel (NpcPoseObserveAlien, alien_channel.cpp,
    // [net] alien_legacy_channel). A generic-path Alien (kind 1) is an ordinary row.
    bool legacyAlien=false;
    NpcPositionActor actor;uint32_t kind=0,leaf=0,parent=0,link=0,profile=0,executor=0,wrapper=0,animated=0;
    uint32_t observedAt=0; evaluated_pose::Rig rig;uint64_t rigKey=0;
    bones::Trs reference[bones::MaxBones];     // the authored reference rigKey was made of
    avatar::Frame capture;float capturePhysics[3]{};uint32_t capturedAt=0,captureSequence=0,wantSeen=0;
    npc_snapshot::Binding binding;
    npc_position::State kept;uint32_t keptTick=0,keptAt=0,lateAt=0;bool keeping=false,late=false;      // the last place it was drawn at (ShownState)
    uint32_t lostFrames=0,lostSince=0,lostLongest=0,heldFrames=0;                // drawn in its own stance after it once had the host's pose; drawn from an old one
    Sample samples[PoseSamples];unsigned first=0,count=0;
    uint32_t captured=0,applied=0,rejected=0,stale=0,referenceFallbacks=0;
    uintptr_t dropBody=0,heldBody=0;unsigned dropFrames=0,dropAgain=0;uint32_t heldAt=0,dropDoneAt=0;bool dropDone=false;float dropLift=0,dropRoot[3]{};       // NpcPoseDrop
    uintptr_t holdBody=0;uint32_t holdAt=0;unsigned holdFrames=0,holdLost=0,holdFar=0;float holdMost=0;   // frames of a hold, those without the host's pose, those with its own body over PoseResidualMetres away
    uint32_t lastAppliedAt=0,lastAppliedTick=0,lastSequence=0;
    uint32_t phaseVisits=0,composedModels=0,lastComposed=0;
    uint32_t prepared=0,preparedAt=0,preparedTick=0,preparedSequence=0;
    uint64_t lease=0,workerStart=0;uint32_t batchScheduled=0,batchCompleted=0,batchRejected=0;
    uint32_t queryVisits=0,queryApplied=0,queryVerified=0,queryRejected=0,queryMask=0;
    uint32_t itemVisits=0,itemApplied=0;float itemOff=0,itemOffPeak=0;     // its item: metres between the engine's own place and the drawn hand's
    uint32_t queryAt=0,queryTick=0,querySequence=0,queryThread=0,queryBone=0,queryCaller=0;
    uint32_t mandatoryAt=0,mandatoryTick=0,mandatorySequence=0;
    float queryPosition[3]{},queryError=0;
    uint32_t weightedApplied=0,weightedReadbacks=0,weightedRejected=0,weightedAt=0,weightedTick=0,weightedSequence=0;
    uint32_t weightedCount=0,weightedHash=0,weightedThread=0;
    uint32_t renderSubmitted=0,mappingReadbacks=0,mappingRejected=0,visualReadbacks=0,visualRejected=0,visualMask=0,visualCount=0,visualHash=0,visualThread=0;
    SkinReceipt skin[7];uint64_t skinSerial=0;
    uint32_t singleModelSubmitted=0,singleModelReadbacks=0,graphicsUploaded=0,graphicsBound=0,graphicsRejected=0;
    uint32_t graphicsPackVisits=0,graphicsBindVisits=0,graphicsRejectStage=0;
    uint32_t graphicsAt=0,graphicsTick=0,graphicsSequence=0,graphicsCount=0,graphicsHash=0,graphicsGeometry=0,graphicsKind=0;
    bool interpolated=false,lastRenderApplied=false;float renderedYaw=0,rootResidual=0;
};
// Bounded storage is static, never a multi-megabyte temporary on the engine's
// small worker stack. Reset discards eligibility/indices, not engine memory.
Row rows[PoseActors];
// Query workers for different actors must not compete for a global exclusive
// try-lock. The lifetime fence pins immutable row identity/samples; only this
// actor's receipt/composition counters use its independent short storage lock.
SRWLOCK rowLocks[PoseActors]{};
struct RowWrite {SRWLOCK* lock;explicit RowWrite(unsigned i):lock(&rowLocks[i]){AcquireSRWLockExclusive(lock);}~RowWrite(){ReleaseSRWLockExclusive(lock);}};
struct RowRead {SRWLOCK* lock;explicit RowRead(unsigned i):lock(&rowLocks[i]){AcquireSRWLockShared(lock);}~RowRead(){ReleaseSRWLockShared(lock);}};
// Fixed storage is independent of mutable rows. Workers can acknowledge their
// real return without contending with another actor or reading row fields.
// A batch publication still needs the pinned row lease and complete identity.
struct PhaseReceipt {std::atomic<uintptr_t> body{0};std::atomic<uint64_t> completed{0};};
PhaseReceipt phaseReceipts[PoseActors];
uint64_t nextRowLease=0;
struct Output {bones::Trs values[bones::MaxBones];uint32_t array[3]{};};
thread_local Output output[2];
// Preparation never overwrites an array handed to a renderer consumer.
thread_local Output preparationOutput;
thread_local Output queryOutput;
thread_local Output weightedOutput;
thread_local float weightedReadback[bones::MaxBones*16];
thread_local bones::Trs mappedReadback[bones::MaxBones];
thread_local bool weightedScopeActive=false;
thread_local bool mappingScopeActive=false;
thread_local bool graphicsScopeActive=false;
thread_local float skinBefore[bones::MaxBones*16],skinAfter[bones::MaxBones*16],skinPacked[bones::MaxBones*12];
// Source reads run in the original animation batch continuation after its join.
// Large temporary arrays belong to our TLS and never to the native hkaPose.
struct SourceScratch {
    avatar::Frame frame;
    bones::Trs local[bones::MaxBones],reference[bones::MaxBones];
    uint32_t flags[bones::MaxBones]{},verifyFlags[bones::MaxBones]{};
    evaluated_pose::Rig verifiedRig;
};
thread_local SourceScratch sourceScratch;
bool SameActor(const NpcPositionActor& a,const NpcPositionActor& b){
    return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&a.entry==b.entry&&a.physical==b.physical&&
        npc_position_native::SamePath(a.path,b.path);
}
bool IdentityLive(const Row& r){
    const auto& a=r.actor;
    if(!r.allocated||!r.valid||!npcPoseInstalled||!a.generation||a.generation!=CharacterSpawnGeneration()||
       !a.body||!a.id||
       Word(a.body)!=npcPoseBase+0xEF5D80||Word(a.body+0x50)!=a.id||
       Word(a.body+0x54)!=r.leaf||Word(a.body+0x58)!=r.parent||Word(a.body+0x7C8)!=r.link||
       (r.kind!=npc_kind::Alien&&!npc_kind::Generic(r.kind))||Word(a.body+0x64)!=r.profile||Word(r.profile+4)!=r.kind||Word(a.entry)!=a.body||
       Word(a.entry+12)!=r.wrapper||Word(r.wrapper+16)!=a.physical||Word(a.physical)!=npcPoseBase+0x1013974||
       Word(a.body+0x34D8)!=r.executor||Word(r.executor)!=npcPoseBase+0xEEDF24||
       Word(r.executor+12)!=a.body||Word(r.executor+16)!=a.id||Word(a.body+0x61C)!=r.animated||
       Word(r.animated)!=npcPoseBase+0x102940C||Word(r.animated+0x1C)!=r.rig.skeleton||
       !evaluated_pose::Still(a.body,r.rig,Word))return false;
    const auto player=npc_position_native::NativePlayer(npcPoseBase,Read);
    if(player==a.body||(!player&&!own_player::AnyReplaced(a.generation)))return false;   // none for a moment: the level replaces it
    unsigned bodies=0,ids=0;
    for(unsigned i=0;i<18;++i){const auto body=Word(npcPoseBase+0x1307A48+i*0xB0);
        bodies+=body==a.body;if(body)ids+=Word(body+0x50)==a.id;}
    return bodies==1&&ids==1;
}
bool Live(const Row& r){
    // After a stall of this PC nobody has looked at the body for longer; it is the same one (IdentityLive), and one frame in its neutral stance is seen.
    return uint32_t(GetTickCount()-r.observedAt)<=(std::max)(PoseFreshMs,poseHoldMs.load(std::memory_order_relaxed))&&IdentityLive(r);
}
void Invalidate(Row& r){
    r.lease=++nextRowLease;phaseReceipts[unsigned(&r-rows)].body.store(0,std::memory_order_release);
    r.valid=false;r.captureEnabled=false;r.capturedAt=0;r.admitted=false;r.closed=true;
    r.count=r.first=0;r.lastAppliedAt=0;r.interpolated=false;r.lastRenderApplied=false;
    r.preparedAt=r.preparedTick=r.preparedSequence=0;
    r.queryAt=r.queryTick=r.querySequence=r.queryMask=0;
    r.mandatoryAt=r.mandatoryTick=r.mandatorySequence=0;
    r.weightedAt=r.weightedTick=r.weightedSequence=0;
    for(auto& skin:r.skin)skin={};r.graphicsAt=r.graphicsTick=r.graphicsSequence=0;
}
void Clear(Row& r){
    Invalidate(r);r.allocated=false;r.seen=false;r.closed=false;r.binding={};r.actor={};r.rigKey=0;
    r.kind=0;r.legacyAlien=false;r.captureSequence=r.captured=r.applied=r.rejected=r.stale=r.referenceFallbacks=0;
    r.lastAppliedTick=r.lastSequence=r.phaseVisits=r.composedModels=r.lastComposed=0;r.renderedYaw=r.rootResidual=0;
    r.prepared=0;
    r.batchScheduled=r.batchCompleted=r.batchRejected=0;
    r.queryVisits=r.queryApplied=r.queryVerified=r.queryRejected=r.queryThread=r.queryBone=r.queryCaller=0;
    r.queryError=0;memset(r.queryPosition,0,sizeof(r.queryPosition));r.itemVisits=r.itemApplied=0;r.itemOff=r.itemOffPeak=0;
    r.weightedApplied=r.weightedReadbacks=r.weightedRejected=r.weightedCount=r.weightedHash=r.weightedThread=0;
    r.renderSubmitted=r.mappingReadbacks=r.mappingRejected=r.visualReadbacks=r.visualRejected=r.visualMask=r.visualCount=r.visualHash=r.visualThread=0;
    r.skinSerial=0;r.singleModelSubmitted=r.singleModelReadbacks=r.graphicsUploaded=r.graphicsBound=r.graphicsRejected=0;
    r.graphicsPackVisits=r.graphicsBindVisits=r.graphicsRejectStage=0;
    r.graphicsCount=r.graphicsHash=r.graphicsGeometry=r.graphicsKind=0;
}
Row* Find(const entity_path::Path& path){
    for(auto& r:rows)if(r.allocated&&npc_position_native::SamePath(r.actor.path,path))return &r;return nullptr;
}
// evaluated_pose::Key(rig)==r.rigKey for a rig whose count, hashes and parents were already compared with the row's: the key covers those and the
// authored reference, so the same bytes there mean the same key. Other bytes (also -0 for 0, or -q for q) are hashed as before.
bool SameKey(const evaluated_pose::Rig& rig,const Row& r){
    bones::Trs reference[bones::MaxBones];
    if(Copy(rig.reference,reference,rig.count*sizeof(bones::Trs))&&!memcmp(reference,r.reference,rig.count*sizeof(bones::Trs)))return true;
    return evaluated_pose::Key(rig,Copy)==r.rigKey;
}
bool Pin(Row& r,const NpcPositionActor& actor,uint32_t now,const NpcPositionActor* verifiedAlien=nullptr){
    NpcPositionActor verified;
    if(verifiedAlien){
        // Captured before taking npcPoseLock: the Alien binder uses CATHODE.
        // Never invert native execution -> pose storage lock ordering here.
        if(!SameActor(actor,*verifiedAlien)||!npc_position::SamePath(actor.path,authored_alien::Candidate().path))return false;
        verified=*verifiedAlien;
    }else if(!npc_position_native::CaptureGeneric(npcPoseBase,actor.entry,actor.generation,Read,verified)||!SameActor(actor,verified))return false;
    evaluated_pose::Rig rig;
    if(!evaluated_pose::Read(npcPoseBase,actor.body,rig,Word,Copy))return false;
    bones::Trs reference[bones::MaxBones];
    if(!Copy(rig.reference,reference,rig.count*sizeof(bones::Trs)))return false;
    const auto key=evaluated_pose::ReferenceKey(rig.count,rig.hashes,rig.parents,reference);if(!key)return false;
    memcpy(r.reference,reference,rig.count*sizeof(bones::Trs));
    r.actor=verified;r.kind=verifiedAlien?uint32_t(npc_kind::Alien):verified.kind;r.legacyAlien=verifiedAlien!=nullptr;r.leaf=Word(actor.body+0x54);r.parent=Word(actor.body+0x58);r.link=Word(actor.body+0x7C8);
    r.profile=Word(actor.body+0x64);r.executor=Word(actor.body+0x34D8);r.wrapper=Word(actor.entry+12);
    r.animated=Word(actor.body+0x61C);r.rig=rig;r.rigKey=key;r.observedAt=now;r.allocated=r.valid=true;
    if((!r.link&&r.legacyAlien)||!Live(r)){Invalidate(r);return false;}
    r.lease=++nextRowLease;r.workerStart=phaseReceipts[unsigned(&r-rows)].completed.load(std::memory_order_acquire);
    phaseReceipts[unsigned(&r-rows)].body.store(actor.body,std::memory_order_release);return true;
}
void CaptureEnabled(Row& r,bool enabled){
    if(r.captureEnabled!=enabled){r.lease=++nextRowLease;r.captureEnabled=enabled;}
    if(!enabled)r.capturedAt=0;
}
bool SourceRigCurrent(const Row& r){
    auto& rig=sourceScratch.verifiedRig;
    return evaluated_pose::Read(npcPoseBase,r.actor.body,rig,Word,Copy)&&
        rig.pose==r.rig.pose&&rig.model==r.rig.model&&rig.count==r.rig.count&&
        !memcmp(rig.hashes,r.rig.hashes,rig.count*4)&&!memcmp(rig.parents,r.rig.parents,rig.count*2)&&
        SameKey(rig,r);
}
bool SameBones(const bones::Frame& f,const Row& r){
    return f.count==r.rig.count&&!memcmp(f.hash,r.rig.hashes,r.rig.count*4);
}
// Where the head is drawn, in the body's own space: tells a character that lies from one that stands, on either machine.
std::string HeadJson(const Row& r){
    if(!r.allocated||!r.valid||!r.rig.model)return "null";
    for(unsigned i=0;i<r.rig.count;++i)if(r.rig.hashes[i]==kHeadBone){bones::Trs t;
        if(!Copy(r.rig.model+i*sizeof(bones::Trs),&t,sizeof(t))||!std::isfinite(t.t[0]+t.t[1]+t.t[2]))return "null";
        char s[80];snprintf(s,sizeof(s),"[%.3f,%.3f,%.3f]",t.t[0],t.t[1],t.t[2]);return s;}
    return "null";
}
void Capture(Row& r,uint32_t now){
    const auto want=poseWanted.load(std::memory_order_relaxed);
    if(!r.captureEnabled||(r.capturedAt&&want==r.wantSeen&&uint32_t(now-r.capturedAt)<CapturePeriodMs))return;
    if(!Live(r))return;
    struct Storage {uint32_t words[10]{};uint8_t sync[2]{};} before,after;
    constexpr size_t StorageBytes=42;
    if(!Copy(r.rig.pose,&before,StorageBytes)||before.words[0]!=r.rig.skeleton||
       !before.words[1]||before.words[2]!=r.rig.count||before.words[4]!=r.rig.model||before.words[5]!=r.rig.count||
       !before.words[7]||before.words[8]!=r.rig.count||before.sync[0]>1||before.sync[1]>1)return;
    auto& scratch=sourceScratch;auto& frame=scratch.frame;
    frame.bones.count=r.rig.count;frame.bones.sequence=r.captureSequence+1;
    if(!frame.bones.sequence)frame.bones.sequence=1;
    memcpy(frame.bones.hash,r.rig.hashes,r.rig.count*4);
    float physical[3]{};
    if(!Copy(r.rig.model,frame.bones.model,r.rig.count*sizeof(bones::Trs))||
       !Copy(before.words[1],scratch.local,r.rig.count*sizeof(bones::Trs))||
       !Copy(before.words[7],scratch.flags,r.rig.count*4)||
       !Copy(r.rig.reference,scratch.reference,r.rig.count*sizeof(bones::Trs))||
       !Copy(r.actor.body+0x70,frame.root,12)||!Copy(r.actor.body+0x174,&frame.yaw,4)||
       !Copy(r.actor.physical+0x120,physical,12)||!npc_position::ValidVector(physical))return;
    frame.yaw=std::remainder(frame.yaw,6.283185307f);
    frame.health=Word(r.actor.body+0x33C)&0xffff;frame.mode=Word(r.actor.body+0x2CF0);
    frame.posture=(Word(r.actor.body+0x2AF)&0xff?1u:0u)|(Word(r.actor.body+0x2B0)&0xff?2u:0u)|(Word(r.actor.body+0x2B4)&0xff?4u:0u);
    // Post2A55F0 joins the actual completed2A5040 channel7 jobs. Renderer mapping can
    // skip a getter; derive dirty model entries in our output using retail
    // syncModel's exact rule rather than calling a mutating getter ourselves.
    unsigned fallbacks=0,composed=0;
    if(!evaluated_pose::SnapshotModel(r.rig.count,r.rig.parents,before.sync[0]!=0,scratch.flags,
           frame.bones.model,scratch.local,scratch.reference,frame.bones.model,fallbacks,composed)||
       !Copy(r.rig.pose,&after,StorageBytes)||memcmp(&before,&after,StorageBytes)||
       !Copy(before.words[7],scratch.verifyFlags,r.rig.count*4)||memcmp(scratch.flags,scratch.verifyFlags,r.rig.count*4)||
       !avatar::Valid(frame)||!Live(r)){++r.rejected;return;}
    r.capture=frame;memcpy(r.capturePhysics,physical,12);r.capturedAt=now;r.wantSeen=want;r.captureSequence=frame.bones.sequence;
    ++r.captured;r.referenceFallbacks+=fallbacks;r.composedModels+=composed;r.lastComposed=composed;
}
const Sample& AtIndex(const Row& r,unsigned i){return r.samples[(r.first+i)%PoseSamples];}
// Received-pose freshness scales with the host's declared cadence. At the 20 Hz
// stream (and for any period up to 100 ms) this is exactly PoseFreshMs.
uint32_t ReceivedWindow(const Sample& s){return (std::max)(npc_pose_wire::ReceiveWindowMs(s.periodMs),poseHoldMs.load(std::memory_order_relaxed));}
bool ReceivedFresh(const Row& r,uint32_t now){
    if(!r.count)return false;const auto& last=AtIndex(r,r.count-1);return uint32_t(now-last.receivedAt)<=ReceivedWindow(last);
}
bool Interpolate(const bones::Frame& a,const bones::Frame& b,float alpha,bones::Trs* out){
    if(a.count!=b.count||memcmp(a.hash,b.hash,a.count*4))return false;
    for(unsigned i=0;i<a.count;++i){
        auto& t=out[i];const auto& u=a.model[i];const auto& v=b.model[i];t=u;
        for(unsigned j=0;j<3;++j){t.t[j]=u.t[j]+alpha*(v.t[j]-u.t[j]);t.s[j]=u.s[j]+alpha*(v.s[j]-u.s[j]);}
        float dot=0,norm=0;for(unsigned j=0;j<4;++j)dot+=u.q[j]*v.q[j];const float sign=dot<0?-1.f:1.f;
        for(unsigned j=0;j<4;++j){t.q[j]=u.q[j]+alpha*(sign*v.q[j]-u.q[j]);norm+=t.q[j]*t.q[j];}
        if(!std::isfinite(norm)||norm<.0001f)return false;norm=1.f/std::sqrt(norm);for(float& q:t.q)q*=norm;
        if(!bones::Valid(t))return false;
    }return true;
}
bool Select(const Row& r,uint32_t tick,uint32_t now,bones::Trs* values,uint32_t& sequence,bool& interpolated){
    interpolated=false;if(!r.count)return false;
    const auto& first=AtIndex(r,0);const auto& last=AtIndex(r,r.count-1);
    if(uint32_t(now-last.receivedAt)>ReceivedWindow(last))return false;
    // Do not substitute a pose from the future when root playback has not yet
    // reached it. A missing pose leaves the existing native renderer in charge.
    if(static_cast<int32_t>(tick-first.tick)<0)return false;
    if(static_cast<int32_t>(tick-last.tick)>=0){
        // 100 ms at 20 Hz; a slower (idle or distant) stream is held until its
        // promised next pose, one loss included.
        if(uint32_t(tick-last.tick)>(std::max)(npc_pose_wire::HoldWindowMs(last.periodMs),poseHoldMs.load(std::memory_order_relaxed)))return false;
        memcpy(values,last.frame.bones.model,last.frame.bones.count*sizeof(bones::Trs));sequence=last.frame.bones.sequence;return true;
    }
    for(unsigned i=1;i<r.count;++i){const auto& a=AtIndex(r,i-1);const auto& b=AtIndex(r,i);
        if(static_cast<int32_t>(tick-b.tick)>0)continue;
        const auto gap=uint32_t(b.tick-a.tick);if(!gap||gap>ReceivedWindow(a))return false;
        if(uint32_t(now-b.receivedAt)>ReceivedWindow(b))return false;
        sequence=b.frame.bones.sequence;interpolated=tick!=a.tick&&tick!=b.tick;
        return Interpolate(a.frame.bones,b.frame.bones,float(uint32_t(tick-a.tick))/float(gap),values);
    }return false;
}
bool SelectedLifetime(const Row& r,const npc_position::State& s){
    return s.epoch.hostNonce==r.binding.session&&s.epoch.hostGeneration==r.binding.load&&
        s.epoch.clientGeneration==r.actor.generation&&s.incarnation==r.binding.incarnation&&
        npc_position_native::SamePath(s.path,r.actor.path)&&(s.health||NpcDeathFallShowsHost(r.actor.body))&&
        (!s.paired||NpcPairedNativeOwned(r.actor))&&s.yawValid;
}
bool Presentation(const Row& r,npc_position::State& selected,uint32_t& tick){
    return r.legacyAlien?AlienReplicaNativePresentation(r.actor,selected,tick):NpcReplicaNativePresentation(r.actor,selected,tick);
}
// Where it is shown. While its places are only late, the last one it was drawn at (npc_pose_hold_ms); never for a dead body, a grab or an animation of its own.
bool ShownState(const Row& r,npc_position::State& selected,uint32_t& tick,bool* kept=nullptr){
    if(kept)*kept=false;if(Presentation(r,selected,tick))return true;
    const auto hold=poseHoldMs.load(std::memory_order_relaxed);
    if(!hold||!r.keeping||uint32_t(GetTickCount()-r.keptAt)>hold||r.kept.paired||!(Word(r.actor.body+0x33C)&0xffff)||NpcPairedNativeOwned(r.actor))return false;
    selected=r.kept;tick=r.keptTick;if(kept)*kept=true;return true;
}
struct Composition {uint32_t tick=0,sequence=0;bool interpolated=false;float yaw=0,residual=0;float root[3]{};};
struct AnimationScope {
    bool fenced=false,active=false,visualPrepared=false,mapped=false;
    unsigned row=PoseActors;uint64_t lease=0;uintptr_t animator=0,holder=0,bundle=0,source=0,destination=0,mapper=0,skeleton=0,reference=0,mappedValues=0;
    uint32_t mappedCount=0,at=0;Composition visual;
};
thread_local AnimationScope animationScopes[8];thread_local unsigned animationDepth=0;
AnimationScope* AnimationCurrent(){return animationDepth&&animationDepth<=std::size(animationScopes)?&animationScopes[animationDepth-1]:nullptr;}
bool AnimationRow(const AnimationScope& s){return s.active&&s.row<PoseActors&&rows[s.row].lease==s.lease&&rows[s.row].actor.body+0x3F0==s.animator;}
bool VisualMapping(AnimationScope& s,bool pin){
    const auto holder=Word(s.animator+0x328),bundle=Word(holder+0x4C),source=Word(holder+0x24),destination=Word(holder+0x1C);
    const auto skeleton=Word(destination+0x38),reference=Word(skeleton+0x24),count=Word(skeleton+0x1C);
    // Mirrors the native62C100/62C200 queries used by this exact worker.
    const auto mapper=bundle&&source?Word(bundle+(Word(bundle+0x38)==Word(source+0x20)?0xA0:0xA4)):0;
    if(!holder||!destination||!skeleton||!reference||!count||count>bones::MaxBones||(bundle&&!source))return false;
    if(pin){s.holder=holder;s.bundle=bundle;s.source=source;s.destination=destination;s.mapper=mapper;
        s.skeleton=skeleton;s.reference=reference;s.mappedCount=count;return true;}
    return s.holder==holder&&s.bundle==bundle&&s.source==source&&s.destination==destination&&s.mapper==mapper&&
        s.skeleton==skeleton&&s.reference==reference&&s.mappedCount==count;
}
bool Compose(Row& r,Output& buffer,uint32_t now,Composition& result){
    result={};
    // A replicated hiding kill plays the authored leaf natively on the replica
    // (the client's own start, in step with its own victim leaf). The host's
    // streamed bones of that kill lag it differently and must not cover it, on
    // the generic path as on the legacy one.
    if(!r.admitted||r.closed||!r.count||!Live(r)||PlayerHidingKillNativeOwns(r.actor)||NpcNativeActionOwns(r.actor)||
       Word(r.rig.pose+0x10)!=r.rig.model||Word(r.rig.pose+0x14)!=r.rig.count)return false;
    npc_position::State selected;uint32_t tick=0;
    bool kept=false;if(!ShownState(r,selected,tick,&kept)||!SelectedLifetime(r,selected))return false;
    uint32_t sequence=0;bool interpolated=false;
    if(!Select(r,tick,now,buffer.values,sequence,interpolated)){++r.stale;return false;}
    if(const auto& last=AtIndex(r,r.count-1);last.periodMs<=60){++posesDrawn;posesWaited+=static_cast<int32_t>(tick-last.tick)>0;}
    float root[3]{},localYaw=0;
    if(!Copy(r.actor.body+0x70,root,12)||!npc_position::ValidVector(root)||
       !Copy(r.actor.body+0x174,&localYaw,4)||!std::isfinite(localYaw)){++r.rejected;return false;}
    const float residual=npc_position::Distance(root,selected.root);result.residual=residual;
    // A replica is put back only from .75 m on (npc_replica_native.cpp), and one that could not land closer stays there:
    // up to that distance the streamed pose is composed onto the host's root (delta below), or it would have no pose at all.
    const auto wall=GetTickCount();
    if(poseHoldMs.load(std::memory_order_relaxed)&&r.keeping&&uint32_t(wall-r.keptAt)>LateAfterMs&&uint32_t(wall-r.keptAt)<=LateReachMs){r.late=true;r.lateAt=wall;}
    if(r.late&&uint32_t(wall-r.lateAt)>LateReachMs)r.late=false;
    const float reach=heldReaches.load(std::memory_order_relaxed)&&PoseHeld(r.actor.body)?HeldResidualMetres:
        r.late&&std::fabs(selected.root[1]-root[1])<=LateHeightMetres?LateResidualMetres:PoseResidualMetres;
    if(residual>reach){++r.rejected;return false;}
    const float angle=std::remainder(selected.yaw-localYaw,6.283185307f);
    const float rotation[4]={0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
    const float inverse[4]={0,-std::sin(localYaw*.5f),0,std::cos(localYaw*.5f)};
    float delta[3],localDelta[3];for(unsigned j=0;j<3;++j)delta[j]=selected.root[j]-root[j];bones::Rotate(inverse,delta,localDelta);
    // hkaPose model TRS are relative to the actor's world transform. Compose
    // the host/local world-yaw difference in our private native input, including
    // the bounded translation residual. Native action55/56, root and collider
    // are untouched; their actual state remains independently observable.
    for(unsigned i=0;i<r.rig.count;++i){auto& t=buffer.values[i];float q[4],p[3];
        bones::Rotate(rotation,t.t,p);bones::Mul(rotation,t.q,q);
        for(unsigned j=0;j<3;++j)t.t[j]=p[j]+localDelta[j];memcpy(t.q,q,sizeof(q));
        if(!bones::Valid(t)){++r.rejected;return false;}
    }
    npc_position::State finalState;uint32_t finalTick=0;
    float finalRoot[3]{},finalYaw=0;
    if(!Live(r)||PlayerHidingKillNativeOwns(r.actor)||NpcNativeActionOwns(r.actor)||!ShownState(r,finalState,finalTick)||!SelectedLifetime(r,finalState)||
       finalTick!=tick||finalState.sequence!=selected.sequence||!(finalState.epoch==selected.epoch)||
       memcmp(finalState.root,selected.root,12)||finalState.yaw!=selected.yaw||
       !Copy(r.actor.body+0x70,finalRoot,12)||memcmp(finalRoot,root,12)||
       !Copy(r.actor.body+0x174,&finalYaw,4)||finalYaw!=localYaw)return false;
    buffer.array[0]=reinterpret_cast<uint32_t>(buffer.values);buffer.array[1]=r.rig.count;buffer.array[2]=r.rig.count|0x80000000u;
    if(!kept){r.kept=selected;r.keptTick=tick;r.keptAt=GetTickCount();r.keeping=true;}
    result={tick,sequence,interpolated,selected.yaw,residual};memcpy(result.root,selected.root,12);return true;
}
uintptr_t Render(Row& r,uintptr_t array,unsigned branch,uint32_t now){
    r.lastRenderApplied=false;
    if(array!=r.rig.pose+0x10)return array;
    auto& buffer=output[branch];Composition result;
    auto* scope=AnimationCurrent();if(!scope||!AnimationRow(*scope)||&rows[scope->row]!=&r)return array;
    if(!VisualMapping(*scope,true)||(!scope->mapper&&scope->mappedCount!=r.rig.count)||!Compose(r,buffer,now,result)){r.lastAppliedAt=0;return array;}
    ++r.renderSubmitted;scope->visual=result;scope->visualPrepared=true;scope->mapped=false;
    return reinterpret_cast<uintptr_t>(buffer.array);
}
bones::Trs heldPose[PoseActors][bones::MaxBones];        // the last pose drawn of a body that is held (its health says 1, net/npc_kill_picture.h); with its row's lock
void Prepare(Row& r,uint32_t now){
    if(!r.admitted||r.captureEnabled)return;
    Composition result;const bool held=PoseHeld(r.actor.body);
    if(held&&(r.holdBody!=r.actor.body||uint32_t(now-r.holdAt)>1000)){r.holdBody=r.actor.body;r.holdFrames=r.holdLost=r.holdFar=0;r.holdMost=0;}
    if(held){r.holdAt=now;++r.holdFrames;}
    const bool made=Compose(r,preparationOutput,now,result);
    if(held){r.holdFar+=result.residual>PoseResidualMetres;r.holdMost=(std::max)(r.holdMost,result.residual);}
    if(!made){r.preparedAt=0;r.holdLost+=held;
        if(r.prepared&&(Word(r.actor.body+0x33C)&0xffff)&&!NpcPairedNativeOwned(r.actor)&&!NpcNativeActionOwns(r.actor)&&!PlayerHidingKillNativeOwns(r.actor)){
            if(!r.lostSince)r.lostSince=now;++r.lostFrames;r.lostLongest=(std::max)(r.lostLongest,uint32_t(now-r.lostSince));}
        return;}
    r.lostSince=0;if(const auto& last=AtIndex(r,r.count-1);r.keptAt!=now&&uint32_t(now-r.keptAt)>30||uint32_t(now-last.receivedAt)>npc_pose_wire::ReceiveWindowMs(last.periodMs))++r.heldFrames;
    ++r.prepared;r.preparedAt=now;r.preparedTick=result.tick;r.preparedSequence=result.sequence;
    if(held){memcpy(heldPose[&r-rows],preparationOutput.values,r.rig.count*sizeof(bones::Trs));r.heldBody=r.actor.body;r.heldAt=now;}
}
constexpr uint32_t QueryCallers[]={0x2A50B0,0x2A50C5,0x2A50DD,0x2A50F5,0x2A510D,0x2A5125,0x2A513D,0x3B8891};
constexpr uint32_t QueryDestinations[]={0xD0,0x50,0x110,0x150,0x190,0x1D0,0x90};
// Where a held item goes. Once a frame, before the final pose (channel 7) is evaluated, 3C9FB0 puts every item of every character at the
// weapon bone of channel 6 (vtable +20 = 3BBC20 -> 3B4D10 -> 2A2FB0, back at 3B4E0B). The character's gun layer and aim (24D710, 24DB50,
// 24D230) ask 3B4D10 for the same matrix: it is where the final pose brings the weapon bone and the hands. In retail nothing goes in a
// circle: channel 6 does not know channel 7. Two answers of ours differed from that:
// - The partner's full body has nothing in channel 6 and is answered from channel 7, the pose of the frame before, as it was DRAWN (with
//   its look, lean, duck and arms bent in). Placing the item so is right. As the hands' next goal it added the bend once more every
//   frame: looking 11 degrees down took the hand from 1.30 m to 1.04 m, a look up lifted it
//   over the head, and the item went on up to 0.36 m past the hand. Now the goal is the engine's own pose.
// - A replica is drawn with its host's pose, its item stayed at the weapon bone of the pose nobody sees. That one hangs at its side: the
//   weapon controller (3CCFB0), the gun layer's choice (body+2D7) and the aim (3D17B0) run only for a character with spec+1F.
constexpr uint32_t kItemCaller=0x3B4E0B,kPlaceItem=0x3BBC20;
struct BoneQueryScope {
    bool fenced=false,prepared=false,visited=false,replaced=false,item=false;
    unsigned row=0,consumer=0,bone=0;uint64_t lease=0;
    uintptr_t animator=0,pose=0,model=0,out=0;uint32_t count=0,at=0;
    Composition composition;alignas(16) bones::Trs operand,root;
};
thread_local BoneQueryScope* boneQueryScope=nullptr;
bool OrdinaryQueryOwner(const Row& r){
    const auto mode=Word(r.actor.body+0x2CF0);
    if(!(Word(r.actor.body+0x33C)&0xffff)||NpcPairedNativeOwned(r.actor)||PlayerHidingKillNativeOwns(r.actor)||NpcNativeActionOwns(r.actor))return false;
    if(r.legacyAlien){const auto motion=AlienReplicaNativeRead();
        if(!motion.bound||motion.failed||motion.traversalOwned||!SameActor(motion.binding.actor,r.actor)||
           motion.binding.epoch.hostNonce!=r.binding.session||motion.binding.epoch.hostGeneration!=r.binding.load||
           motion.binding.epoch.clientGeneration!=r.actor.generation||motion.binding.incarnation!=r.binding.incarnation)return false;
        if(mode==5){
            // Only the replica's native typed backstage request may extend
            // query ownership into mode5. An unrelated command or a queued
            // activity packet has no permission to supply gameplay bones.
            return motion.activityReadbackValid&&motion.activityValid&&motion.nativeIncarnationValid&&
                motion.typedRequestOwned&&motion.nativeTargetMatches&&motion.sourceMode==5&&motion.nativeMode==5&&
                alien_activity::Targeted(motion.activity)&&motion.activity.actionType==motion.nativeActivity.actionType&&
                motion.activity.actionRevision&&motion.nativeActivity.actionRevision&&
                motion.activity.hiddenBody&&motion.activity.hiddenMode&&!motion.activity.hidden77&&
                motion.nativeActivity.hiddenBody&&motion.nativeActivity.hiddenMode&&!motion.nativeActivity.hidden77&&
                uint32_t(GetTickCount()-motion.nativeActivity.sourceMs)<=PoseFreshMs;
        }
    }
    return mode==1||mode==2;
}
bool QueryCurrent(const BoneQueryScope& s){
    if(s.row>=PoseActors)return false;const auto& r=rows[s.row];
    if(!s.prepared||r.lease!=s.lease||!r.admitted||r.closed||r.captureEnabled||!Live(r)||
       r.actor.body+0x3F0!=s.animator||Word(s.animator+0x730)!=r.actor.body||
       r.rig.pose!=s.pose||r.rig.model!=s.model||r.rig.count!=s.count||!r.count||
       uint32_t(GetTickCount()-s.at)>PoseFreshMs||!ReceivedFresh(r,GetTickCount())||
       (!s.item&&!OrdinaryQueryOwner(r)))return false;
    npc_position::State selected;uint32_t tick=0;
    return ShownState(r,selected,tick)&&SelectedLifetime(r,selected)&&(s.item||!selected.paired);     // an item goes with the pose that is drawn, scene or grab
}
void BeginBoneQuery(BoneQueryScope& s,uintptr_t animator,int bone,int channel,uintptr_t out,uintptr_t caller){
    if(!npcPoseGameplayInstalled||!npcPoseInstalled||channel!=7||bone<0||!animator||!out)return;
    unsigned consumer=0;for(;consumer<std::size(QueryCallers);++consumer)if(caller==npcPoseBase+QueryCallers[consumer])break;
    if(s.item?caller!=npcPoseBase+kItemCaller:consumer==std::size(QueryCallers)||(consumer<7&&out!=animator+QueryDestinations[consumer]))return;
    auto* worker=AnimationCurrent();
    if(!worker||!AnimationRow(*worker)||worker->animator!=animator){
        if(animationDepth)return; // Nested/unadmitted worker must keep native input.
        if(!TryAcquireSRWLockShared(&npcPoseQueryFence))return;s.fenced=true;
    }
    for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];
        if(!r.allocated||!r.valid||r.actor.body+0x3F0!=animator||r.captureEnabled)continue;
        RowWrite lock(i);
        ++(s.item?r.itemVisits:r.queryVisits);
        if((!s.item&&!OrdinaryQueryOwner(r))||Word(animator+0x730)!=r.actor.body||!Compose(r,queryOutput,GetTickCount(),s.composition))break;
        s.row=i;s.lease=r.lease;s.animator=animator;s.pose=r.rig.pose;s.model=r.rig.model;s.count=r.rig.count;
        s.out=out;s.consumer=consumer;s.at=GetTickCount();s.prepared=true;break;
    }
}
uintptr_t __stdcall BoneOperand(uintptr_t animator,uintptr_t pose,uintptr_t native){
    auto* s=boneQueryScope;
    if(!s||!s->prepared||s->visited||s->animator!=animator||s->pose!=pose||native<s->model||
       (native-s->model)%sizeof(bones::Trs)||(native-s->model)/sizeof(bones::Trs)>=s->count)return native;
    s->visited=true;
    // EDI is the channel actually resolved by retail2A2FB0, not merely its
    // requested channel argument. A fallback/remapped rig cannot borrow data.
    RowWrite lock(s->row);
    if(QueryCurrent(*s)&&Copy(animator+0x270,&s->root,sizeof(s->root))&&bones::Valid(s->root)){
        s->bone=unsigned((native-s->model)/sizeof(bones::Trs));s->operand=queryOutput.values[s->bone];
        s->replaced=bones::Valid(s->operand);
    }
    return s->replaced?reinterpret_cast<uintptr_t>(&s->operand):native;
}
__declspec(naked) void BoneOperandGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm push eax
    __asm push edi
    __asm push esi
    __asm call BoneOperand
    // PUSHAD's saved EAX is +28. Every other register, flags and FP state is
    // restored before the trampoline executes the original two MOVAPS reads.
    __asm mov [ebx+28],eax
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [boneOperandResume]
}
void EndBoneQuery(BoneQueryScope& s,uint8_t nativeSuccess){
    if(s.prepared){RowWrite lock(s.row);
        auto& r=rows[s.row];
        if(s.item){if(r.lease==s.lease&&s.replaced)++r.itemApplied;}
        else if(r.lease==s.lease){
            float matrix[16]{},expected[3]{};bones::Trs root;
            bool valid=s.replaced&&nativeSuccess&&QueryCurrent(s)&&Copy(s.out,matrix,sizeof(matrix))&&
                Copy(s.animator+0x270,&root,sizeof(root))&&!memcmp(&root,&s.root,sizeof(root));
            for(float value:matrix)valid=valid&&std::isfinite(value);
            bones::Rotate(s.root.q,s.operand.t,expected);for(unsigned j=0;j<3;++j)expected[j]+=s.root.t[j];
            const float error=npc_position::Distance(expected,matrix+12);valid=valid&&std::isfinite(error)&&error<=.002f;
            r.queryApplied+=s.replaced;
            if(valid){
                if(r.querySequence!=s.composition.sequence||r.queryTick!=s.composition.tick)r.queryMask=0;
                ++r.queryVerified;r.queryMask|=1u<<s.consumer;r.queryAt=GetTickCount();r.queryTick=s.composition.tick;
                r.querySequence=s.composition.sequence;r.queryThread=GetCurrentThreadId();r.queryBone=s.bone;
                r.queryCaller=QueryCallers[s.consumer];r.queryError=error;memcpy(r.queryPosition,matrix+12,12);
                if(s.consumer==0){r.mandatoryAt=r.queryAt;r.mandatoryTick=s.composition.tick;r.mandatorySequence=s.composition.sequence;}
            }else if(s.visited){++r.queryRejected;r.queryAt=0;r.queryMask=0;
                if(s.consumer==0)r.mandatoryAt=r.mandatoryTick=r.mandatorySequence=0;}
        }
    }
    if(s.fenced){ReleaseSRWLockShared(&npcPoseQueryFence);s.fenced=false;}
}
uint8_t RunBoneQuery(void* animator,int bone,int channel,float* out,uintptr_t caller){
    // A nested native query receives only native inputs and cannot overwrite
    // the outer call's TLS buffer or reuse its permission.
    auto* previous=boneQueryScope;boneQueryScope=nullptr;
    if(previous){const auto result=originalBoneQuery(animator,bone,channel,out);boneQueryScope=previous;return result;}
    BoneQueryScope scope;BeginBoneQuery(scope,reinterpret_cast<uintptr_t>(animator),bone,channel,reinterpret_cast<uintptr_t>(out),caller);
    boneQueryScope=&scope;const auto result=originalBoneQuery(animator,bone,channel,out);boneQueryScope=nullptr;
    EndBoneQuery(scope,result);return result;
}
std::atomic<bool> itemFollow{true},itemPlaceInstalled{false};thread_local bool placingItem=false;
using PlaceItemFn=void(__thiscall*)(void*);PlaceItemFn originalPlaceItem=nullptr;
void __fastcall PlaceItem(void* item,void*){const bool was=placingItem;placingItem=true;originalPlaceItem(item);placingItem=was;}
// The item of a replica that is drawn with its host's pose: `out` holds the engine's own answer and gets the drawn weapon bone. Switched
// off it is only measured how far apart the two are.
void ReplicaItem(void* animator,int bone,float* out){
    if(boneQueryScope)return;
    alignas(16) float drawn[16]{};BoneQueryScope scope;scope.item=true;
    BeginBoneQuery(scope,reinterpret_cast<uintptr_t>(animator),bone,7,reinterpret_cast<uintptr_t>(drawn),npcPoseBase+kItemCaller);
    if(scope.prepared){
        boneQueryScope=&scope;const auto found=originalBoneQuery(animator,bone,7,drawn);boneQueryScope=nullptr;
        bool good=scope.replaced&&found;for(float value:drawn)good=good&&std::isfinite(value);
        if(good){const float off=npc_position::Distance(out+12,drawn+12);if(itemFollow)memcpy(out,drawn,sizeof(drawn));
            RowWrite lock(scope.row);auto& r=rows[scope.row];if(r.lease==scope.lease){r.itemOff=off;if(off>r.itemOffPeak)r.itemOffPeak=off;}}
    }
    EndBoneQuery(scope,1);
}
uint8_t __fastcall BoneQuery(void* animator,void*,int bone,int channel,float* out){
    // The item in the partner's hand: 3B4E0B places it at the weapon bone of channel 6, the first-person arms, which no clip
    // moves on a full body; the body that is drawn is channel 7 (copy_pose.h).
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());const auto holder=reinterpret_cast<uintptr_t>(animator)-0x3F0;
    if(caller==npcPoseBase+0x3B4E0B&&CopyPoseItemChannel(holder,channel)!=channel){
        const auto result=RunBoneQuery(animator,bone,CopyPoseItemChannel(holder,channel),out,caller);
        if(result&&(placingItem||!itemPlaceInstalled||!itemFollow))CopyPoseItem(holder,bone,out);      // else: the goal of the hands
        return result;
    }
    if(caller==npcPoseBase+kItemCaller&&channel==6&&placingItem){
        const auto result=RunBoneQuery(animator,bone,channel,out,caller);if(result)ReplicaItem(animator,bone,out);
        return result;
    }
    return RunBoneQuery(animator,bone,channel,out,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
void PoseQueryPin(BoneQueryScope& s,const Row& r,unsigned i,const Composition& composition){
    s.row=i;s.lease=r.lease;s.animator=r.actor.body+0x3F0;s.pose=r.rig.pose;s.model=r.rig.model;s.count=r.rig.count;
    s.at=GetTickCount();s.prepared=true;s.replaced=true;s.composition=composition;
}
bool SkinComponent(const Row& r,const SkinReceipt& p,unsigned part){
    const auto animator=r.actor.body+0x3F0;
    if(part==6)return !(Word(animator+0x3CD)&255)&&Word(animator+0x3D4)&&r.link==p.component&&Word(animator+0x3D8)==p.component;
    if(part>=6||(Word(animator+0x3CD)&255)!=1||Word(animator+0x3E4+part*12)!=p.component)return false;
    unsigned matches=0;for(unsigned i=0;i<6;++i)matches+=Word(animator+0x3E4+i*12)==p.component;return matches==1;
}
bool SkinCurrent(const Row& r,const SkinReceipt& p,unsigned part){
    if(!p.serial||p.lease!=r.lease||!p.at||!p.sequence||!p.count||p.count>bones::MaxBones||
       !SkinComponent(r,p,part)||Word(p.component+0xC8)!=p.resource||Word(p.component+0x100)!=p.matrices||
       Word(p.component+0xE8)!=p.inverse||Word(p.component+0xF0)!=p.count||
       (Word(p.component+0x11C)&0x600)!=0x400)return false;
    BoneQueryScope q;PoseQueryPin(q,r,unsigned(&r-rows),{});q.at=p.at;
    if(!QueryCurrent(q))return false;
    bool retained=false;for(unsigned i=0;i<r.count;++i)retained|=AtIndex(r,i).frame.bones.sequence==p.sequence;
    npc_position::State selected;uint32_t tick=0;
    return retained&&Presentation(r,selected,tick)&&uint32_t(tick-p.tick)<=PoseFreshMs;
}
bool SkinMatrix(const SkinReceipt& p,float* out){
    return Copy(p.matrices,out,p.count*64)&&npc_snapshot::Checksum(reinterpret_cast<const uint8_t*>(out),p.count*64)==p.hash;
}
bool SkinQueued(uintptr_t manager,const SkinReceipt& p){
    if(manager!=npcPoseBase+0x15CD080)return false;
    const auto count=Word(manager+0x3000);if(!count||count>1024)return false;
    unsigned matches=0;
    for(unsigned i=0;i<count;++i){uint32_t entry[3]{};if(!Copy(manager+i*12,entry,sizeof(entry)))return false;
        if(entry[0]==p.matrices&&entry[1]==p.count&&entry[2]==p.component+0xE0)++matches;}
    return matches==1;
}
void RunSkinPack(void* manager,unsigned count,float* destination,const float* source,uintptr_t caller){
    const auto queue=reinterpret_cast<uintptr_t>(manager),out=reinterpret_cast<uintptr_t>(destination),input=reinterpret_cast<uintptr_t>(source);
    SkinReceipt pin;unsigned row=PoseActors,part=7;bool fenced=false;
    if(!graphicsScopeActive&&!animationDepth&&npcPoseInstalled&&npcPoseGameplayInstalled&&caller==npcPoseBase+0x5F70EE&&
       count&&count<=0x7fffffffu&&out&&!(out&15)&&TryAcquireSRWLockShared(&npcPoseQueryFence)){
        fenced=true;
        for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];
            if(!r.allocated||!r.admitted||r.captureEnabled)continue;RowWrite lock(i);
            // A later native pack can recycle a staging range for any model.
            // Retire its old receipt even when the new source is unrelated.
            for(auto& old:r.skin)if(old.uploaded&&out<uint64_t(old.staging)+old.offset+uint64_t(old.count)*48&&
                uint64_t(out)+uint64_t(count)*48>uint64_t(old.staging)+old.offset)old.uploaded=false;
            for(unsigned j=0;j<7;++j){const auto& candidate=r.skin[j];
                if(!candidate.serial||candidate.matrices!=input||candidate.count!=count)continue;
                ++r.graphicsPackVisits;
                if(!SkinCurrent(r,candidate,j)){++r.graphicsRejected;r.graphicsRejectStage=1;continue;}
                if(!SkinQueued(queue,candidate)){++r.graphicsRejected;r.graphicsRejectStage=2;continue;}
                if(row!=PoseActors){row=PoseActors;part=7;goto matched;} // Ambiguous arrays cannot borrow ownership.
                row=i;part=j;pin=candidate;
            }
        }
matched:
        if(row<PoseActors){
            const auto staging=Word(npcPoseBase+0x15D021C),capacity=Word(npcPoseBase+0x15D0210);
            if(!staging||uint64_t(staging)+capacity>0x100000000ULL||out<staging||uint64_t(out-staging)+uint64_t(count)*48>=capacity||
               Word(npcPoseBase+0x15D0204)!=uint64_t(out-staging)+uint64_t(count)*48||!SkinMatrix(pin,skinBefore)){
                RowWrite lock(row);++rows[row].graphicsRejected;rows[row].graphicsRejectStage=3;row=PoseActors;}
            else{pin.staging=staging;pin.capacity=capacity;pin.offset=uint32_t(out-staging);}
        }
    }
    const bool previous=graphicsScopeActive;graphicsScopeActive=true;
    // The engine queues and packs its own matrices. No adapter write occurs
    // in native pose arrays, matrices, GPU staging or queue output offsets.
    originalSkinPack(manager,count,destination,source);graphicsScopeActive=previous;
    if(row<PoseActors){RowWrite lock(row);auto& r=rows[row];auto& current=r.skin[part];
        bool valid=current.serial==pin.serial&&SkinCurrent(r,pin,part)&&SkinQueued(queue,pin)&&
            Word(npcPoseBase+0x15D021C)==pin.staging&&Word(npcPoseBase+0x15D0210)==pin.capacity&&
            SkinMatrix(pin,skinAfter)&&!memcmp(skinBefore,skinAfter,count*64)&&Copy(out,skinPacked,count*48);
        // Retail5F2990 is a bit-preserving transpose to three4-float columns.
        for(unsigned b=0;valid&&b<count;++b)for(unsigned c=0;c<3;++c)for(unsigned k=0;k<4;++k)
            valid=valid&&!memcmp(&skinPacked[b*12+c*4+k],&skinBefore[b*16+k*4+c],4);
        if(valid){current.uploaded=true;current.staging=pin.staging;current.capacity=pin.capacity;current.offset=pin.offset;
            current.uploadedAt=GetTickCount();current.packedHash=npc_snapshot::Checksum(reinterpret_cast<const uint8_t*>(skinPacked),count*48);
            ++r.graphicsUploaded;r.graphicsRejectStage=0;
        }else {current.uploaded=false;++r.graphicsRejected;r.graphicsRejectStage=4;}
    }
    if(fenced)ReleaseSRWLockShared(&npcPoseQueryFence);
}
void __fastcall SkinPack(void* manager,void*,unsigned count,float* destination,const float* source){
    if(!DrawChecked()){originalSkinPack(manager,count,destination,source);return;}
    frame_cost::Scope cost(frame_cost::Part::NpcDraw);
    RunSkinPack(manager,count,destination,source,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
bool SkinGeometry(const SkinReceipt& p,uintptr_t geometry){
    const auto instances=Word(p.component+0x10C),count=Word(p.component+0xF8);
    if(!instances||!count||count>1024||Word(p.resource+0x54)!=count)return false;
    unsigned matches=0;for(unsigned i=0;i<count;++i)matches+=Word(instances+i*4)==geometry;return matches==1;
}
bool SkinStaging(const SkinReceipt& p){
    if(!p.uploaded||!p.staging||uint64_t(p.staging)+p.capacity>0x100000000ULL||uint64_t(p.offset)+uint64_t(p.count)*48>=p.capacity||
       Word(npcPoseBase+0x15D021C)!=p.staging||Word(npcPoseBase+0x15D0210)!=p.capacity||
       Word(npcPoseBase+0x15D0204)<uint64_t(p.offset)+uint64_t(p.count)*48||
       !SkinMatrix(p,skinAfter)||!Copy(p.staging+p.offset,skinPacked,p.count*48))return false;
    return npc_snapshot::Checksum(reinterpret_cast<const uint8_t*>(skinPacked),p.count*48)==p.packedHash;
}
void RunSkinBind(void* object,uint32_t offset,unsigned count,uintptr_t caller){
    const auto geometry=reinterpret_cast<uintptr_t>(object);SkinReceipt pin;unsigned row=PoseActors,part=7;bool fenced=false;
    uint32_t previousOffset=0,asset=0,resource=0;
    if(!graphicsScopeActive&&!animationDepth&&npcPoseInstalled&&npcPoseGameplayInstalled&&caller==npcPoseBase+0x293BC3&&
       geometry&&count&&count<=bones::MaxBones&&(Word(geometry+0x34)&0x200000)&&TryAcquireSRWLockShared(&npcPoseQueryFence)){
        fenced=true;
        for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];if(!r.allocated||!r.admitted||r.captureEnabled)continue;RowWrite lock(i);
            for(unsigned j=0;j<7;++j){const auto& candidate=r.skin[j];
                if(!candidate.serial||candidate.count!=count||!SkinGeometry(candidate,geometry))continue;
                ++r.graphicsBindVisits;
                if(!candidate.uploaded||candidate.offset!=offset||uint32_t(GetTickCount()-candidate.uploadedAt)>PoseFreshMs||
                   !SkinCurrent(r,candidate,j)||Word(candidate.component+0xE0)!=offset){++r.graphicsRejected;r.graphicsRejectStage=5;continue;}
                if(row!=PoseActors){row=PoseActors;part=7;goto matched;}row=i;part=j;pin=candidate;
            }
        }
matched:
        if(row<PoseActors){asset=Word(geometry+0x38);resource=Word(asset);previousOffset=Word(geometry+0xC0);
            if(!asset||!resource||!SkinStaging(pin)){RowWrite lock(row);++rows[row].graphicsRejected;rows[row].graphicsRejectStage=6;row=PoseActors;}}
    }
    const bool previous=graphicsScopeActive;graphicsScopeActive=true;originalSkinBind(object,offset,count);graphicsScopeActive=previous;
    if(row<PoseActors){RowWrite lock(row);auto& r=rows[row];
        const bool valid=r.skin[part].serial==pin.serial&&SkinCurrent(r,pin,part)&&SkinGeometry(pin,geometry)&&
            Word(geometry+0x38)==asset&&Word(asset)==resource&&(Word(geometry+0x34)&0x200000)&&
            Word(geometry+0xC0)==offset&&Word(geometry+0xC4)==previousOffset&&Word(geometry+0xC8)==count&&
            r.skin[part].uploaded&&Word(pin.component+0xE0)==offset&&SkinStaging(pin);
        if(valid){++r.graphicsBound;++r.applied;r.graphicsAt=r.lastAppliedAt=GetTickCount();r.graphicsTick=r.lastAppliedTick=pin.tick;
            r.graphicsSequence=r.lastSequence=pin.sequence;r.graphicsCount=count;r.graphicsHash=pin.packedHash;r.graphicsGeometry=uint32_t(geometry);
            r.graphicsKind=part==6?1:2;r.graphicsRejectStage=0;r.lastRenderApplied=true;r.interpolated=pin.interpolated;r.renderedYaw=pin.yaw;r.rootResidual=pin.residual;
        }else {++r.graphicsRejected;r.graphicsRejectStage=7;r.lastRenderApplied=false;}
    }
    if(fenced)ReleaseSRWLockShared(&npcPoseQueryFence);
}
void __fastcall SkinBind(void* geometry,void*,uint32_t offset,unsigned count){
    if(!DrawChecked()){originalSkinBind(geometry,offset,count);return;}
    frame_cost::Scope cost(frame_cost::Part::NpcDraw);
    RunSkinBind(geometry,offset,count,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
void RunMapPose(void* mapper,const bones::Trs* source,const bones::Trs* reference,bones::Trs* destination,int mode,uintptr_t caller){
    auto* worker=AnimationCurrent();BoneQueryScope s;
    if(!mappingScopeActive&&DrawChecked()&&worker&&AnimationRow(*worker)&&worker->visualPrepared&&
       caller==npcPoseBase+0x2A531F&&mode==2&&source==output[1].values&&destination&&!(reinterpret_cast<uintptr_t>(destination)&15)){
        RowWrite lock(worker->row);auto& r=rows[worker->row];
        if(VisualMapping(*worker,false)&&reinterpret_cast<uintptr_t>(mapper)==worker->mapper&&worker->mapper&&
           reinterpret_cast<uintptr_t>(reference)==worker->reference){
            PoseQueryPin(s,r,worker->row,worker->visual);if(!QueryCurrent(s))s.prepared=false;
        }
    }
    const bool previous=mappingScopeActive;mappingScopeActive=true;
    // Native mapping owns and fills its native temporary. The adapter only
    // supplies the scoped source array and verifies the returned destination.
    originalMapPose(mapper,source,reference,destination,mode);
    mappingScopeActive=previous;
    if(s.prepared){RowWrite lock(s.row);auto& r=rows[s.row];
        bool valid=AnimationRow(*worker)&&r.lease==s.lease&&QueryCurrent(s)&&VisualMapping(*worker,false)&&
            Copy(reinterpret_cast<uintptr_t>(destination),mappedReadback,worker->mappedCount*sizeof(bones::Trs));
        for(unsigned i=0;valid&&i<worker->mappedCount;++i)valid=bones::Valid(mappedReadback[i]);
        if(valid){worker->mapped=true;worker->mappedValues=reinterpret_cast<uintptr_t>(destination);++r.mappingReadbacks;}
        else {worker->mapped=false;++r.mappingRejected;}
    }
}
void __cdecl MapPose(void* mapper,const bones::Trs* source,const bones::Trs* reference,bones::Trs* destination,int mode){
    RunMapPose(mapper,source,reference,destination,mode,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
bool VisualComponent(AnimationScope& worker,uintptr_t component,const bones::Trs* input,unsigned count,unsigned& slot){
    unsigned matches=0;slot=6;
    for(unsigned i=0;i<6;++i)if(Word(worker.animator+0x3E4+i*12)==component){++matches;slot=i;}
    if(matches!=1||!VisualMapping(worker,false))return false;
    if(slot==3)return input==output[1].values&&count==rows[worker.row].rig.count;
    if(worker.mapper)return worker.mapped&&reinterpret_cast<uintptr_t>(input)==worker.mappedValues&&count==worker.mappedCount;
    // The original no-mapper branch passes the same source pointer with its
    // destination count. It is only bounded by our array when counts agree.
    return input==output[1].values&&count==worker.mappedCount&&count==rows[worker.row].rig.count;
}
// The last word on where a replica is drawn: at the host's shown place while its pose is composed (already in weightedOutput), else, once a grab owns it, where
// its body is. A step from one to the other in plain sight is gone through in 100 to 150 ms (npc_glide.h). Only species that are set down for their grabs: the
// Alien. True: draw weightedOutput. Every NPC of the game is one model and comes through here (visualReadbacks stay 0), not through NpcPoseProcessArray.
bool Settle(Row& r,const bones::Trs* native,unsigned count,const Composition* composed){
    if(!npc_kind::DriveOf(r.kind).alignPairedBegin||!r.valid||!Live(r))return composed!=nullptr;
    float root[3]{},yaw=0,by[3];uint8_t hidden=1;
    if(!Copy(r.actor.body+0x70,root,12)||!npc_position::ValidVector(root)||!Copy(r.actor.body+0x174,&yaw,4)||!std::isfinite(yaw)||!Copy(r.actor.body+0x2D9,&hidden,1))return composed!=nullptr;
    const auto now=GetTickCount();const bool on=grabGlides.load(std::memory_order_relaxed),moved=r.glide.Step(composed?composed->root:root,!hidden,now,by)&&on;
    if(!on)memcpy(r.glide.drawn,r.glide.place,12);       // the trace says what is drawn
    r.drawnAt=now;r.drawnComposed=composed!=nullptr;
    if(!moved||!count||count>bones::MaxBones)return composed!=nullptr;
    if(!composed&&!Copy(reinterpret_cast<uintptr_t>(native),weightedOutput.values,count*sizeof(bones::Trs)))return false;
    const float inverse[4]={0,-std::sin(yaw*.5f),0,std::cos(yaw*.5f)};float model[3];bones::Rotate(inverse,by,model);
    for(unsigned i=0;i<count;++i)for(unsigned j=0;j<3;++j)weightedOutput.values[i].t[j]+=model[j];
    return true;
}
// While a grab owns the body no worker has a scope for it (NpcPoseAnimationBegin), and the engine draws its own pose where the body is: only the place glides.
bool GrabGlides(uintptr_t component,const bones::Trs* native,unsigned count){
    if(!TryAcquireSRWLockShared(&npcPoseQueryFence))return false;
    bool glides=false;
    for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];
        if(!r.allocated||!r.valid||r.captureEnabled||r.link!=component||!npc_kind::DriveOf(r.kind).alignPairedBegin)continue;
        RowWrite lock(i);
        glides=reinterpret_cast<uintptr_t>(native)==r.rig.model&&count==r.rig.count&&count<=bones::MaxBones&&Settle(r,native,count,nullptr);
        break;}
    ReleaseSRWLockShared(&npcPoseQueryFence);return glides;
}
void RunWeightedPose(void* object,const bones::Trs* native,unsigned count,uintptr_t caller){
    const auto component=reinterpret_cast<uintptr_t>(object);
    const bool visual=caller==npcPoseBase+0x2A536F,checked=DrawChecked();
    // A visual component gets the engine's own input either way (its source is the host's pose already, NpcPoseProcessArray): only the receipts differ.
    if(visual&&!checked){const bool nested=weightedScopeActive;weightedScopeActive=true;originalWeightedPose(object,native,count);weightedScopeActive=nested;return;}
    if(weightedScopeActive||!npcPoseGameplayInstalled||!npcPoseInstalled||
       (!visual&&caller!=npcPoseBase+0x2A51DD)) {originalWeightedPose(object,native,count);return;}
    auto* worker=AnimationCurrent();BoneQueryScope s;
    if(!worker||!AnimationRow(*worker)){
        // A nested native worker never borrows its parent's output/permission.
        if(animationDepth||visual||!TryAcquireSRWLockShared(&npcPoseQueryFence)){
            const bool glides=!visual&&animationDepth==1&&GrabGlides(component,native,count);
            weightedScopeActive=glides;originalWeightedPose(object,glides?weightedOutput.values:native,count);weightedScopeActive=false;return;}
        s.fenced=true;
    }
    uint32_t matrices=0,resource=0,inverse=0,modelCount=0;float transform[12]{};unsigned visualSlot=6;bool settled=false;
    for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];
        if(!r.allocated||!r.valid||r.captureEnabled||(worker&&worker->row!=i))continue;
        if(visual){if(!worker->visualPrepared||!VisualComponent(*worker,component,native,count,visualSlot))continue;}
        else if(r.link!=component||reinterpret_cast<uintptr_t>(native)!=r.rig.model||count!=r.rig.count)continue;
        RowWrite lock(i);
        resource=Word(component+0xC8);matrices=Word(component+0x100);inverse=Word(component+0xE8);modelCount=Word(component+0xF0);
        if((Word(component+0x11C)&0x600)!=0x400||!resource||!matrices||!inverse||!modelCount||modelCount>count||count>bones::MaxBones||
           !OrdinaryQueryOwner(r)||!Copy(component+0x10,transform,sizeof(transform))){settled=!visual&&count<=bones::MaxBones&&Settle(r,native,count,nullptr);break;}
        Composition composition;
        if(visual)composition=worker->visual;
        else if(!Compose(r,weightedOutput,GetTickCount(),composition)){settled=Settle(r,native,count,nullptr);break;}
        else Settle(r,native,count,&composition);
        PoseQueryPin(s,r,i,composition);if(!QueryCurrent(s))s.prepared=false;
        if(s.prepared&&!visual){SkinReceipt candidate;candidate.component=component;
            if(SkinComponent(r,candidate,6))++r.singleModelSubmitted;}
        break;
    }
    weightedScopeActive=true;
    // Original28E9A0 remains the sole writer of native attachments and world
    // matrices. The visual input has already traversed the original mapper.
    originalWeightedPose(object,(s.prepared&&!visual)||settled?weightedOutput.values:native,count);
    weightedScopeActive=false;
    if(s.prepared){RowWrite lock(s.row);auto& r=rows[s.row];float after[12]{};
        if(r.lease==s.lease){
            if(!visual)++r.weightedApplied;
            if(checked){
            bool valid=QueryCurrent(s)&&Word(component+0xC8)==resource&&Word(component+0x100)==matrices&&
                Word(component+0xE8)==inverse&&Word(component+0xF0)==modelCount&&Copy(component+0x10,after,sizeof(after))&&
                !memcmp(transform,after,sizeof(after))&&Copy(matrices,weightedReadback,modelCount*64);
            unsigned currentSlot=6;
            valid=valid&&(visual?(AnimationRow(*worker)&&VisualComponent(*worker,component,native,count,currentSlot)&&currentSlot==visualSlot):r.link==component);
            for(unsigned j=0;valid&&j<modelCount*16;++j)valid=std::isfinite(weightedReadback[j]);
            if(valid){const auto hash=npc_snapshot::Checksum(reinterpret_cast<const uint8_t*>(weightedReadback),modelCount*64);
                if(visual){
                    ++r.visualReadbacks;r.visualMask|=1u<<visualSlot;r.visualCount=modelCount;r.visualHash=hash;r.visualThread=GetCurrentThreadId();
                }else{
                    ++r.weightedReadbacks;r.weightedAt=GetTickCount();r.weightedTick=s.composition.tick;r.weightedSequence=s.composition.sequence;
                    r.weightedCount=modelCount;r.weightedThread=GetCurrentThreadId();r.weightedHash=hash;
                }
                SkinReceipt receipt;receipt.component=component;const unsigned part=visual?visualSlot:6;
                if(SkinComponent(r,receipt,part)){
                    receipt.resource=resource;receipt.matrices=matrices;receipt.inverse=inverse;receipt.lease=r.lease;
                    receipt.serial=++r.skinSerial;receipt.count=modelCount;receipt.hash=hash;receipt.at=GetTickCount();
                    receipt.tick=s.composition.tick;receipt.sequence=s.composition.sequence;receipt.yaw=s.composition.yaw;
                    receipt.residual=s.composition.residual;receipt.interpolated=s.composition.interpolated;r.skin[part]=receipt;
                    if(!visual)++r.singleModelReadbacks;
                }
            }else if(visual){++r.visualRejected;r.lastRenderApplied=false;r.lastAppliedAt=0;}
            else{++r.weightedRejected;r.weightedAt=r.weightedTick=r.weightedSequence=0;}
            }
        }
    }
    if(s.fenced)ReleaseSRWLockShared(&npcPoseQueryFence);
}
void __fastcall WeightedPose(void* component,void*,const bones::Trs* values,unsigned count){
    RunWeightedPose(component,values,count,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
}
bool NpcPoseInstallGameplay(uintptr_t base){
    if(npcPoseGameplayInstalled)return npcPoseBase==base;
    const uint8_t entry[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
    const uint8_t operand[]={0x0F,0x28,0x28,0x0F,0x28,0x96,0x80,0x02,0,0};
    const uint8_t commit[]={0xE8,0x88,0xB9,0x3E,0,0xB0,0x01};
    const uint8_t weightedCall[]={0xE8,0xC3,0x97,0xFE,0xFF};
    const uint8_t visualCall[]={0xE8,0x31,0x96,0xFE,0xFF};
    const uint8_t mappingCall[]={0xE8,0x01,0x7A,0x51,0};
    const uint8_t packEntry[]={0x8B,0x54,0x24,0x04,0x85,0xD2};
    const uint8_t bindEntry[]={0xF6,0x41,0x36,0x20,0x74,0x20};
    const uint8_t packCall[]={0xE8,0xA2,0xB8,0xFF,0xFF};
    const uint8_t bindCall[]={0xE8,0x0D,0x6B,0x37,0};
    const uint8_t bindDone[]={0xC2,0x08,0};
    const uint8_t done[]={0xC2,0x0C,0};uint8_t actual[16]{};
    if(!base||!Copy(base+0x2A2FB0,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry))||
       !Copy(base+0x2A3146,actual,sizeof(operand))||memcmp(actual,operand,sizeof(operand))||
       !Copy(base+0x2A3253,actual,sizeof(commit))||memcmp(actual,commit,sizeof(commit))||
       !Copy(base+0x2A3260,actual,sizeof(done))||memcmp(actual,done,sizeof(done))||
       !Copy(base+0x28E9A0,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry))||
       !Copy(base+0x2A51D8,actual,sizeof(weightedCall))||memcmp(actual,weightedCall,sizeof(weightedCall))||
       !Copy(base+0x7BCD20,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry))||
       !Copy(base+0x2A531A,actual,sizeof(mappingCall))||memcmp(actual,mappingCall,sizeof(mappingCall))||
       !Copy(base+0x2A536A,actual,sizeof(visualCall))||memcmp(actual,visualCall,sizeof(visualCall))||
       !Copy(base+0x5F2990,actual,sizeof(packEntry))||memcmp(actual,packEntry,sizeof(packEntry))||
       !Copy(base+0x5F29F8,actual,sizeof(done))||memcmp(actual,done,sizeof(done))||
       !Copy(base+0x5F70E9,actual,sizeof(packCall))||memcmp(actual,packCall,sizeof(packCall))||
       !Copy(base+0x60A6D0,actual,sizeof(bindEntry))||memcmp(actual,bindEntry,sizeof(bindEntry))||
       !Copy(base+0x60A6F6,actual,sizeof(bindDone))||memcmp(actual,bindDone,sizeof(bindDone))||
       !Copy(base+0x293BBE,actual,sizeof(bindCall))||memcmp(actual,bindCall,sizeof(bindCall)))return false;
    for(auto caller:QueryCallers){uint8_t call[5]={0xE8};const uint32_t displacement=0x2A2FB0-caller;memcpy(call+1,&displacement,4);
        if(!Copy(base+caller-5,actual,sizeof(call))||memcmp(actual,call,sizeof(call)))return false;}
    // The operand hook is inert until an exact wrapper scope is present.
    npcPoseBase=base;
    npcPoseGameplayInstalled=HookFunction(reinterpret_cast<void*>(base+0x2A3146),reinterpret_cast<void*>(&BoneOperandGate),&boneOperandResume)&&
        HookFunction(reinterpret_cast<void*>(base+0x2A2FB0),reinterpret_cast<void*>(&BoneQuery),reinterpret_cast<void**>(&originalBoneQuery))&&
        HookFunction(reinterpret_cast<void*>(base+0x28E9A0),reinterpret_cast<void*>(&WeightedPose),reinterpret_cast<void**>(&originalWeightedPose))&&
        HookFunction(reinterpret_cast<void*>(base+0x7BCD20),reinterpret_cast<void*>(&MapPose),reinterpret_cast<void**>(&originalMapPose))&&
        HookFunction(reinterpret_cast<void*>(base+0x5F2990),reinterpret_cast<void*>(&SkinPack),reinterpret_cast<void**>(&originalSkinPack))&&
        HookFunction(reinterpret_cast<void*>(base+0x60A6D0),reinterpret_cast<void*>(&SkinBind),reinterpret_cast<void**>(&originalSkinBind));
    const uint8_t place[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x4C,0x56,0x8B,0xF1,0x83,0x7E,0x28,0x00};
    if(npcPoseGameplayInstalled&&Copy(base+kPlaceItem,actual,sizeof(place))&&!memcmp(actual,place,sizeof(place)))
        itemPlaceInstalled=HookFunction(reinterpret_cast<void*>(base+kPlaceItem),reinterpret_cast<void*>(&PlaceItem),reinterpret_cast<void**>(&originalPlaceItem));
    return npcPoseGameplayInstalled;
}
void NpcPoseSetItemFollow(bool on){itemFollow=on;}
void NpcPoseSetKillPicture(bool on){fenceWaits=on;heldReaches=on;}
void NpcPoseSetHold(uint32_t ms){poseHoldMs=(std::min)(ms,1000u);}
void NpcPoseSetDrawChecks(int mode){drawChecks=mode<0?0:mode>2?2:mode;}
bool NpcPoseItemFollows(){return itemFollow&&itemPlaceInstalled;}
void NpcPoseSetHook(uintptr_t base,bool getterInstalled,bool phaseInstalled,bool batchInstalled){
    QueryWriteFence fence;
    AcquireSRWLockExclusive(&npcPoseLock);npcPoseBase=base;npcPoseGetterInstalled=getterInstalled;npcPosePhaseInstalled=phaseInstalled;
    npcPoseBatchInstalled=batchInstalled;npcPoseInstalled=getterInstalled&&phaseInstalled&&batchInstalled;
    if(!npcPoseInstalled)for(auto& r:rows)Clear(r);ReleaseSRWLockExclusive(&npcPoseLock);
}
bool NpcPoseAvailable(){return npcPoseInstalled&&npcPoseGameplayInstalled&&npcPoseBase!=0;}
void NpcPoseObserveRoster(const NpcPositionActor* actors,unsigned count,bool captureEnabled){
    QueryWriteFence fence;
    AcquireSRWLockExclusive(&npcPoseLock);const auto now=GetTickCount();for(auto& r:rows)if(!r.legacyAlien)r.seen=false;
    if(npcPoseInstalled&&actors&&count<=PoseActors)for(unsigned i=0;i<count;++i){const auto& a=actors[i];
        bool unique=true;for(unsigned j=0;j<count;++j)if(i!=j&&(a.body==actors[j].body||a.id==actors[j].id||
            npc_position_native::SamePath(a.path,actors[j].path)))unique=false;if(!unique)continue;
        auto* row=Find(a.path);if(!row)for(auto& r:rows)if(!r.allocated){row=&r;break;}
        if(!row){   // all used: the tombstone of the pair that has been gone for longest makes room for the 19th of a level load
            for(auto& r:rows){if(r.valid||r.legacyAlien||r.seen)continue;
                bool here=false;for(unsigned j=0;j<count;++j)here=here||npc_position_native::SamePath(r.actor.path,actors[j].path);
                if(!here&&(!row||uint32_t(now-r.observedAt)>uint32_t(now-row->observedAt)))row=&r;}
            if(row)Clear(*row);
        }
        if(!row)continue;
        auto& r=*row;r.seen=true;
        if(!r.allocated||!SameActor(r.actor,a)){
            // Channel admission must establish a fresh host lifetime after a
            // local actor replacement. Retain any old binding as a tombstone.
            Invalidate(r);if(!Pin(r,a,now))continue;
        }else {
            r.observedAt=now;if(!Live(r)){Invalidate(r);continue;}
            evaluated_pose::Rig current;
            if(!evaluated_pose::Read(npcPoseBase,a.body,current,Word,Copy)||current.count!=r.rig.count||
               memcmp(current.hashes,r.rig.hashes,r.rig.count*4)||memcmp(current.parents,r.rig.parents,r.rig.count*2)||
               !SameKey(current,r)){Invalidate(r);continue;}
            r.actor=a;
        }
        CaptureEnabled(r,captureEnabled);
    }
    for(auto& r:rows)if(r.allocated&&!r.legacyAlien&&!r.seen)Invalidate(r);
    ReleaseSRWLockExclusive(&npcPoseLock);
}
void NpcPoseObserveAlien(const NpcPositionActor* actor,bool captureEnabled){
    NpcPositionActor verified;
    const bool valid=npcPoseInstalled&&actor&&AlienReplicaOwnerCapture(verified)&&SameActor(*actor,verified);
    QueryWriteFence fence;
    AcquireSRWLockExclusive(&npcPoseLock);const auto now=GetTickCount();
    for(auto& r:rows)if(r.legacyAlien)r.seen=false;
    if(valid){
        auto* row=Find(actor->path);if(!row)for(auto& r:rows)if(!r.allocated){row=&r;break;}
        if(row){auto& r=*row;r.seen=true;bool pinned=true;
            if(!r.allocated||!SameActor(r.actor,*actor)){Invalidate(r);pinned=Pin(r,*actor,now,&verified);}
            else {
                r.observedAt=now;evaluated_pose::Rig current;
                pinned=r.legacyAlien&&Live(r)&&evaluated_pose::Read(npcPoseBase,actor->body,current,Word,Copy)&&current.count==r.rig.count&&
                    !memcmp(current.hashes,r.rig.hashes,r.rig.count*4)&&!memcmp(current.parents,r.rig.parents,r.rig.count*2)&&SameKey(current,r);
                if(pinned)r.actor=*actor;
            }
            if(!pinned)Invalidate(r);else CaptureEnabled(r,captureEnabled);
        }
    }
    for(auto& r:rows)if(r.allocated&&r.legacyAlien&&!r.seen)Invalidate(r);
    ReleaseSRWLockExclusive(&npcPoseLock);
}
bool NpcPoseCapture(const NpcPositionActor& actor,avatar::Frame& out,uint64_t& rigKey,uint32_t& sampledMs,float physicsOut[3]){
    rigKey=0;sampledMs=0;bool ok=false;AcquireSRWLockShared(&npcPoseLock);
    const auto* r=Find(actor.path);
    if(r&&SameActor(r->actor,actor)&&r->captureEnabled&&r->capturedAt&&uint32_t(GetTickCount()-r->capturedAt)<=PoseFreshMs&&Live(*r)){
        out=r->capture;rigKey=r->rigKey;sampledMs=r->capturedAt;if(physicsOut)memcpy(physicsOut,r->capturePhysics,12);ok=true;}
    ReleaseSRWLockShared(&npcPoseLock);return ok;
}
bool NpcPoseRig(const NpcPositionActor& actor,pose_codec::Rig& out){
    out.key=0;out.count=0;bool ok=false;AcquireSRWLockShared(&npcPoseLock);
    const auto* r=Find(actor.path);
    if(r&&r->allocated&&r->valid&&SameActor(r->actor,actor)&&r->rigKey&&r->rig.count&&r->rig.count<=bones::MaxBones){
        out.count=r->rig.count;memcpy(out.hashes,r->rig.hashes,out.count*4);memcpy(out.parents,r->rig.parents,out.count*2);
        // The authored reference lives in the native skeleton; it is re-keyed
        // here, so a decoder can never run on data other than the pinned rig.
        ok=Copy(r->rig.reference,out.reference,out.count*sizeof(bones::Trs))&&pose_codec::Prepare(out)&&out.key==r->rigKey;
    }
    ReleaseSRWLockShared(&npcPoseLock);if(!ok){out.key=0;out.count=0;}return ok;
}
void NpcPoseWant(){++poseWanted;}
void NpcPoseDrawn(uint32_t& drawn,uint32_t& waited){drawn=posesDrawn.load();waited=posesWaited.load();}
bool NpcPoseSubmit(const NpcPositionActor& actor,const npc_snapshot::Frame& frame,uint32_t receivedAt,uint32_t periodMs){
    if(!npc_snapshot::Valid(frame)||frame.hostTick>UINT32_MAX||!npc_kind::ValidPoseTemplate(frame.binding.templateKey)||
       frame.binding.object!=npc_pose_wire::PathKey(actor.path)||frame.binding.manifest!=npc_position::Manifest||
       periodMs>npc_pose_wire::MaxPeriodMs)return false;
    QueryWriteFence fence;
    bool accepted=false;AcquireSRWLockExclusive(&npcPoseLock);auto* row=Find(actor.path);
    if(row){auto& r=*row;
        if(SameActor(r.actor,actor)&&Live(r)&&frame.binding.templateKey==r.kind&&frame.binding.rigKey==r.rigKey&&SameBones(frame.presentation.bones,r)){
            bool lifetime=true;
            if(r.binding.Valid()){
                if(r.binding==frame.binding){if(r.closed)lifetime=false;}
                else if(r.binding.session!=frame.binding.session||r.binding.load!=frame.binding.load||
                        frame.binding.incarnation<=r.binding.incarnation)lifetime=false;
            }
            if(lifetime){
                if(!(r.binding==frame.binding)){
                    r.lease=++nextRowLease;r.binding=frame.binding;r.first=r.count=0;r.closed=false;r.lastAppliedAt=0;r.lastRenderApplied=false;
                    r.preparedAt=r.preparedTick=r.preparedSequence=0;r.queryAt=r.queryTick=r.querySequence=r.queryMask=0;
                    r.mandatoryAt=r.mandatoryTick=r.mandatorySequence=0;r.weightedAt=r.weightedTick=r.weightedSequence=0;r.visualMask=0;
                    for(auto& skin:r.skin)skin={};r.graphicsAt=r.graphicsTick=r.graphicsSequence=0;
                }
                const auto tick=uint32_t(frame.hostTick);
                bool newer=!r.count;
                if(r.count){const auto& last=AtIndex(r,r.count-1);newer=avatar::Newer(frame.presentation.bones.sequence,last.frame.bones.sequence)&&
                    npc_position::Newer(tick,last.tick)&&uint32_t(receivedAt-last.receivedAt)<0x80000000u;}
                if(newer){
                    if(r.count==PoseSamples){r.first=(r.first+1)%PoseSamples;--r.count;}
                    auto& sample=r.samples[(r.first+r.count)%PoseSamples];sample.frame=frame.presentation;sample.tick=tick;sample.receivedAt=receivedAt;
                    sample.periodMs=periodMs;
                    ++r.count;r.admitted=true;r.closed=false;accepted=true;
                }
            }
        }
        if(!accepted)++r.rejected;
    }
    ReleaseSRWLockExclusive(&npcPoseLock);return accepted;
}
bool NpcPoseNativeReady(const NpcPositionActor& actor,const npc_snapshot::Binding& binding){
    if(PlayerHidingKillNativeOwns(actor))return false;
    AcquireSRWLockShared(&npcPoseLock);const auto* r=Find(actor.path);const auto now=GetTickCount();
    const bool ready=[&]{if(!r)return false;RowRead rowLock(unsigned(r-rows));return SameActor(r->actor,actor)&&r->admitted&&!r->closed&&!r->captureEnabled&&r->count&&
        binding.Valid()&&r->binding==binding&&r->preparedAt&&r->preparedSequence&&
        uint32_t(now-r->preparedAt)<=PoseFreshMs&&ReceivedFresh(*r,now)&&Live(*r);}();
    ReleaseSRWLockShared(&npcPoseLock);return ready;
}
namespace {
bool GameplayReady(const Row& r,const npc_snapshot::Binding& binding,uint32_t now){
    bool current=npcPoseGameplayInstalled&&r.admitted&&!r.closed&&!r.captureEnabled&&r.count&&
        binding.Valid()&&r.binding==binding&&r.mandatoryAt&&r.mandatorySequence&&
        uint32_t(now-r.mandatoryAt)<=PoseFreshMs&&ReceivedFresh(r,now)&&Live(r)&&OrdinaryQueryOwner(r);
    if(current){
        npc_position::State selected;uint32_t tick=0;bool retained=false;
        for(unsigned i=0;i<r.count;++i)retained|=AtIndex(r,i).frame.bones.sequence==r.mandatorySequence;
        current=retained&&ShownState(r,selected,tick)&&SelectedLifetime(r,selected)&&!selected.paired&&
            uint32_t(tick-r.mandatoryTick)<=PoseFreshMs;
    }
    return current;
}
}
bool NpcPoseGameplayReady(const NpcPositionActor& actor,const npc_snapshot::Binding& binding){
    AcquireSRWLockShared(&npcPoseLock);const auto* r=Find(actor.path);const auto now=GetTickCount();
    const bool ready=[&]{if(!r)return false;RowRead rowLock(unsigned(r-rows));
        return SameActor(r->actor,actor)&&GameplayReady(*r,binding,now);}();
    ReleaseSRWLockShared(&npcPoseLock);return ready;
}
void NpcPoseRemove(const entity_path::Path& path){
    QueryWriteFence fence;
    AcquireSRWLockExclusive(&npcPoseLock);if(auto* r=Find(path))Invalidate(*r);ReleaseSRWLockExclusive(&npcPoseLock);
}
void NpcPoseReset(){
    QueryWriteFence fence;
    AcquireSRWLockExclusive(&npcPoseLock);for(auto& r:rows)if(!r.legacyAlien)Clear(r);ReleaseSRWLockExclusive(&npcPoseLock);
}
void NpcPoseResetAlien(){
    QueryWriteFence fence;
    AcquireSRWLockExclusive(&npcPoseLock);for(auto& r:rows)if(r.legacyAlien)Clear(r);ReleaseSRWLockExclusive(&npcPoseLock);
}
void NpcPoseSourceBatchBegin(const uintptr_t* bodies,unsigned count,NpcPoseSourceBatch& batch){
    batch={};uintptr_t scheduled[PoseActors]{};frame_cost::Scope cost(frame_cost::Part::NpcHooks);
    if(!bodies||!count||count>PoseActors||!Copy(reinterpret_cast<uintptr_t>(bodies),scheduled,count*sizeof(uintptr_t)))return;
    // Native animation holds its own batch critical section. Never wait for a
    // renderer/control thread that may be taking other native ownership locks.
    if(!TryAcquireSRWLockShared(&npcPoseLock))return;
    if(npcPoseInstalled&&npcPoseBatchInstalled)for(unsigned index=0;index<PoseActors;++index){const auto& r=rows[index];
        if(!r.allocated||!r.valid||!r.captureEnabled||!r.lease)continue;
        unsigned matches=0;for(unsigned i=0;i<count;++i)matches+=scheduled[i]==r.actor.body;
        uint8_t initialized=0;const auto animator=r.actor.body+0x3F0;
        if(matches!=1||!Copy(r.actor.body+0xF4C,&initialized,1)||!initialized||
           Word(animator+0x730)!=r.actor.body||!Live(r)||!SourceRigCurrent(r))continue;
        auto& pin=batch.actors[batch.count++];pin.lease=r.lease;pin.phase=phaseReceipts[index].completed.load(std::memory_order_acquire);
        pin.rigKey=r.rigKey;pin.body=r.actor.body;pin.animator=animator;pin.pose=r.rig.pose;pin.model=r.rig.model;
        pin.animated=r.animated;pin.generation=r.actor.generation;pin.id=r.actor.id;pin.row=index;
    }
    ReleaseSRWLockShared(&npcPoseLock);
}
void NpcPoseSourceBatchComplete(NpcPoseSourceBatch& batch,uint32_t completedMs){
    if(!batch.count||batch.count>PoseActors){batch.count=0;return;}
    frame_cost::Scope cost(frame_cost::Part::NpcHooks);
    // The native workers have joined, so source actors no longer compete with
    // each other for this lock. Keep control/renderer contention nonblocking;
    // an unavailable publication is dropped, never deferred or retimestamped.
    QueryWriteFence fence(false);
    if(!fence.held||!TryAcquireSRWLockExclusive(&npcPoseLock)){batch.count=0;return;}
    for(unsigned i=0;i<batch.count;++i){const auto& pin=batch.actors[i];if(pin.row>=PoseActors)continue;auto& r=rows[pin.row];
        if(!npcPoseInstalled||!r.allocated||!r.valid||!r.captureEnabled||r.lease!=pin.lease)continue;
        ++r.batchScheduled;uint8_t initialized=0;
        if(r.actor.body!=pin.body||r.actor.id!=pin.id||r.actor.generation!=pin.generation||r.rigKey!=pin.rigKey||
           r.rig.pose!=pin.pose||r.rig.model!=pin.model||r.animated!=pin.animated||pin.animator!=pin.body+0x3F0||
           Word(pin.animator+0x730)!=pin.body||!Copy(pin.body+0xF4C,&initialized,1)||!initialized||
           phaseReceipts[pin.row].body.load(std::memory_order_acquire)!=pin.body||
           phaseReceipts[pin.row].completed.load(std::memory_order_acquire)==pin.phase||
           uint32_t(GetTickCount()-completedMs)>PoseFreshMs||!Live(r)||!SourceRigCurrent(r)){
            ++r.batchRejected;continue;
        }
        ++r.batchCompleted;Capture(r,completedMs);
        // Publishing is still behind this lock. A native rig/identity change
        // during the read invalidates the sample before a channel can take it.
        if(!IdentityLive(r)||!SourceRigCurrent(r)){++r.batchRejected;Invalidate(r);}
    }
    batch.count=0;ReleaseSRWLockExclusive(&npcPoseLock);
}
// A body the host's Alien has let go ([net] npc_kill_picture, npc_death_fall.h). Before the pose worker 2A5040, whose first step maps the animation pose into
// the ragdoll pose: the host's pose, as it was drawn last, becomes this body's own animation pose (model space; the engine works the local one out of it), the
// ragdoll is started as the engine starts it (295540, no push), and "bodies on the pose" (ragdoll+144 -> 293060, speeds 0) puts them there. Twice, for the
// first round may only make the bodies.
// 293060 leaves every part without collision: it marks them all as stuck in something (C196B0) and puts them into layer 0x12 (28E040). The engine frees a part
// again (layer 0xF, 2A00B0) when ragdoll+13E asks for it and 29FEB0 does not find it stuck. Never asked, 5 of 8 bodies fell through the floor
// (first seen: a Joe 77 m down). Asked, one of 7 still did: it had sunk to the floor before the
// check, which then called it stuck. The host's body lies free where this one goes, so its parts get the layer back without the
// check, in the next update, where the engine does it (ragdoll_pose.cpp Drive). A pose that reaches into the floor is lifted until its lowest part is
// kDropClearM over the root (without any lift 14 of 14 lying bodies stayed); and for kDropWatchMs one that falls all the same is put back, a little higher.
// A ragdoll that existed before is blended in over some frames, and what it is blended with was the neutral stance: one Joe stood for 2 to 3 frames. So the pose stays in the animation for kDropKeepMs; the ragdoll's own result goes over it once it counts.
constexpr float kDropClearM=.02f,kDropLiftM=.4f,kDropLostM=.6f,kDropAgainM=.2f;
constexpr uint32_t kDropWatchMs=1500,kDropKeepMs=700;
std::atomic<int> dropSunkCm{0};std::atomic<bool> dropLifts{true},dropCollides{true},dropKeeps{true};       // twin-drop:sunk:<cm>, twin-drop:lift|collide|keep|wait:<0|1>
std::atomic<uintptr_t> dropRags[4];std::atomic<uint32_t> dropRagLeft[4],dropRagNext{0};
void DropCollide(uintptr_t dolls){if(!dolls||!dropCollides.load(std::memory_order_relaxed))return;const auto n=dropRagNext++%4;dropRagLeft[n]=2;dropRags[n].store(dolls,std::memory_order_release);}
bool DropWrite(uintptr_t animator,uintptr_t dolls,uintptr_t pose,uintptr_t model,unsigned count,const bones::Trs* values,const float* move,bool place){
    const auto flags=Word(pose+0x1C);if(!flags||Word(pose+0x20)!=count)return false;
    __try{
        auto* out=reinterpret_cast<bones::Trs*>(model);
        for(unsigned b=0;b<count;++b){out[b]=values[b];for(unsigned j=0;j<3;++j)out[b].t[j]+=move[j];
            reinterpret_cast<uint32_t*>(flags)[b]=1;}                                     // local out of date
        auto* sync=reinterpret_cast<uint8_t*>(pose+0x28);sync[0]=1;sync[1]=0;             // model is right, local is not
        auto* rag=reinterpret_cast<uint8_t*>(dolls);
        alignas(16) const float none[4]{};
        if(!rag[0x138])reinterpret_cast<void(__thiscall*)(uintptr_t,const float*,const float*,uint32_t)>(npcPoseBase+0x295540)(animator,none,none,0);
        if(place)rag[0x144]=1;return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The height of the ragdoll's lowest part (hkpRigidBody 1013974, +120). False: it has no bodies in the world yet.
bool DropLowest(uintptr_t dolls,float& y){
    uint8_t state[2]{};if(!Copy(dolls+0x13A,state,2)||!state[0]||!state[1])return false;
    const auto instance=Word(dolls+0x80),bodies=Word(instance+8),count=Word(instance+0xC);bool any=false;
    if(!instance||!bodies||count>bones::MaxBones)return false;
    for(unsigned i=0;i<count;++i){const auto part=Word(bodies+4*i);float at[3]{};
        if(!part||Word(part)!=npcPoseBase+0x1013974||!Copy(part+0x120,at,12)||!std::isfinite(at[1]))continue;
        if(!any||at[1]<y)y=at[1];any=true;}
    return any;
}
// What became of a body in the frames after it was let go, one letter a frame: '-' not in the engine's list for the animation step (2A55F0), 'n' listed but not
// ready (+F4C), 'l' listed and not called, 'f' turned away by our own lock, 'D' called. Told with the drop.
struct DropTrace {std::atomic<uintptr_t> body{0};char frames[41]{};unsigned count=0;std::atomic<char> now{'-'};} dropTrace;
void NpcPoseDropBatch(const uintptr_t* bodies,unsigned count,bool before){
    if(before){
        uintptr_t body=dropTrace.body.load();
        if(!body||!NpcDeathFallShowsHost(body)){for(unsigned i=0;i<PoseActors&&!(body=0);++i)if(rows[i].allocated&&rows[i].dropBody!=rows[i].actor.body&&NpcDeathFallShowsHost(rows[i].actor.body)){body=rows[i].actor.body;break;}
            if(body){dropTrace.count=0;dropTrace.frames[0]=0;}dropTrace.body=body;}
        if(!body)return;char c='-';
        for(unsigned i=0;bodies&&i<count;++i)if(bodies[i]==body){uint8_t ready=0;Copy(body+0xF4C,&ready,1);c=ready?'l':'n';}
        dropTrace.now=c;return;
    }
    if(dropTrace.body.load()&&dropTrace.count<40){dropTrace.frames[dropTrace.count++]=dropTrace.now.load();dropTrace.frames[dropTrace.count]=0;
        if(dropTrace.count==40)AIMP_INFO("npc kill: the first 40 frames of body %08X after it was let go: %s",uint32_t(dropTrace.body.load()),dropTrace.frames);}
}
void NpcPoseDrop(uintptr_t animator){
    const auto body=animator?animator-0x3F0:0;
    if(!npcPoseInstalled||!NpcDeathFallShowsHost(body))return;
    const bool traced=dropTrace.body.load()==body;
    if(!QueryReadFence()){if(traced)dropTrace.now='f';return;}
    if(traced)dropTrace.now='D';
    unsigned frames=0,again=0,holdFrames=0,holdLost=0,holdFar=0;bool done=false,over=false;float lowest=0,lift=0,holdMost=0;
    for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];
        if(!r.allocated||!r.valid||r.actor.body!=body)continue;
        RowWrite lock(i);
        const auto dolls=Word(animator+0x324),pose=r.rig.pose;const auto now=GetTickCount();
        float root[3]{},yaw=0;
        if(!Copy(body+0x70,root,12)||!Copy(body+0x174,&yaw,4)||!npc_position::ValidVector(root)||!std::isfinite(yaw))break;
        if(r.dropBody!=body){r.dropBody=body;r.dropFrames=r.dropAgain=0;r.dropDone=false;r.dropLift=0;memcpy(r.dropRoot,root,12);}
        if(r.dropDone){                                                                   // it lies; does it stay?
            if(dropLifts.load(std::memory_order_relaxed)&&r.dropAgain<2&&DropLowest(dolls,lowest)&&lowest<=r.dropRoot[1]-kDropLostM){
                again=++r.dropAgain;r.dropLift+=kDropAgainM;DropCollide(dolls);
            }else if(!dropKeeps.load(std::memory_order_relaxed)||uint32_t(now-r.dropDoneAt)>kDropKeepMs)break;
        }else{
            frames=++r.dropFrames;over=!dolls||frames>8||r.heldBody!=body||uint32_t(now-r.heldAt)>600;
        }
        if(over||Word(animator+0x730)!=body||(Word(body+0x33C)&0xffff)||!evaluated_pose::Still(body,r.rig,Word)){if(over)r.dropBody=0;break;}
        const bool keeps=r.dropDone&&!again,made=!r.dropDone&&frames>=2&&DropLowest(dolls,lowest);
        if(made&&dropLifts.load(std::memory_order_relaxed))r.dropLift=(std::min)((std::max)(kDropClearM-(lowest-r.dropRoot[1]),0.f),kDropLiftM);
        // Where it was let go, whatever its root has done since.
        const float world[3]={r.dropRoot[0]-root[0],r.dropRoot[1]-root[1]+r.dropLift-float(dropSunkCm.load())*.01f,r.dropRoot[2]-root[2]};
        const float inverse[4]={0,-std::sin(yaw*.5f),0,std::cos(yaw*.5f)};float move[3];bones::Rotate(inverse,world,move);
        if(!DropWrite(animator,dolls,pose,r.rig.model,r.rig.count,heldPose[i],move,!keeps)){over=!r.dropDone;if(over)r.dropBody=0;}
        else if(made){done=r.dropDone=true;r.dropDoneAt=now;DropCollide(dolls);}
        lift=r.dropLift;lowest-=r.dropRoot[1];holdFrames=r.holdFrames;holdLost=r.holdLost;holdFar=r.holdFar;holdMost=r.holdMost;
        break;
    }
    ReleaseSRWLockShared(&npcPoseQueryFence);
    if(done||over||again)NpcDeathFallDropped(body,frames,done,again,lowest,lift);
    if(done)AIMP_INFO("npc kill: id=%u was drawn as on the host in %u of %u frames of the hold; its own body was over %.1f m away in %u of them, %.2f m at most",
        Word(body+0x50),holdFrames-holdLost,holdFrames,PoseResidualMetres,holdFar,holdMost);
}
// Whether this ragdoll's parts get their collision back now: in the two updates after the one that places them (its +144 is used up then).
bool NpcPoseDropWantsCollision(uintptr_t dolls){
    for(unsigned i=0;i<4;++i)if(dolls&&dropRags[i].load(std::memory_order_acquire)==dolls){
        uint8_t placing=0;if(!Copy(dolls+0x144,&placing,1)||placing)return false;
        if(dropRagLeft[i].load()<=1)dropRags[i]=0;else --dropRagLeft[i];
        return true;}
    return false;
}
const char* NpcPoseDropTwin(const char* what){
    int v=0;if(sscanf_s(what,"sunk:%d",&v)==1&&v>=0&&v<=200){dropSunkCm=v;return "drop_sunk_set";}
    if(sscanf_s(what,"lift:%d",&v)==1){dropLifts=v!=0;return "drop_lift_set";}
    if(sscanf_s(what,"reach:%d",&v)==1){heldReaches=v!=0;return "drop_reach_set";}
    if(sscanf_s(what,"wait:%d",&v)==1){fenceWaits=v!=0;return "drop_wait_set";}
    if(sscanf_s(what,"keep:%d",&v)==1){dropKeeps=v!=0;return "drop_keep_set";}
    if(sscanf_s(what,"collide:%d",&v)==1){dropCollides=v!=0;return "drop_collide_set";}
    return "drop_bad_command";
}
uintptr_t NpcPoseAnimationBegin(uintptr_t animator){
    const auto token=++animationDepth;if(token>std::size(animationScopes))return token;
    auto& scope=animationScopes[token-1];scope={};scope.animator=animator;
    // Native callbacks within a worker never borrow its private pose buffers.
    if(token!=1||!npcPoseInstalled||!npcPoseGameplayInstalled||!animator)return token;
    if(!QueryReadFence()){
        if(Word(animator-0x3F0+0x33C)&0xffff)for(const auto& r:rows)if(r.allocated&&r.admitted&&!r.captureEnabled&&r.actor.body+0x3F0==animator){++fenceMissed;break;}
        return token;}
    scope.fenced=true;
    for(unsigned i=0;i<PoseActors;++i){auto& r=rows[i];
        if(!r.allocated||!r.valid||r.actor.body+0x3F0!=animator)continue;
        RowWrite lock(i);
        if(r.admitted&&!r.closed&&!r.captureEnabled&&r.count&&Live(r)&&OrdinaryQueryOwner(r)&&Word(animator+0x730)==r.actor.body){
            scope.row=i;scope.lease=r.lease;scope.at=GetTickCount();scope.active=true;}
        break;
    }
    if(!scope.active){ReleaseSRWLockShared(&npcPoseQueryFence);scope.fenced=false;}
    return token;
}
void NpcPoseAnimationEnd(uintptr_t token,uintptr_t animator){
    if(!token||token!=animationDepth)return;
    bool handled=false;
    if(token<=std::size(animationScopes)){auto& scope=animationScopes[token-1];
        if(scope.animator==animator&&AnimationRow(scope)){
            RowWrite lock(scope.row);auto& r=rows[scope.row];
            if(IdentityLive(r)&&Word(animator+0x730)==r.actor.body){++r.phaseVisits;Prepare(r,GetTickCount());}
            for(auto& receipt:phaseReceipts)if(receipt.body.load(std::memory_order_acquire)==animator-0x3F0)
                receipt.completed.fetch_add(1,std::memory_order_release);
            handled=true;
        }
        if(scope.fenced)ReleaseSRWLockShared(&npcPoseQueryFence);scope={};
    }
    --animationDepth;
    if(!handled)NpcPoseAnimationComplete(animator);
}
void NpcPoseAnimationComplete(uintptr_t animator){
    if(!animator)return;
    const auto body=animator-0x3F0;
    // A genuine native completion receipt is independent of the optional
    // bookkeeping lock. Different native workers never exclude one another.
    for(auto& receipt:phaseReceipts)if(receipt.body.load(std::memory_order_acquire)==body)
        receipt.completed.fetch_add(1,std::memory_order_release);
    if(fenceWaits.load(std::memory_order_relaxed)&&!(Word(body+0x33C)&0xffff))return;          // a corpse has no pose to prepare
    QueryWriteFence fence(false);
    if(!fence.held||!npcPoseInstalled||!TryAcquireSRWLockExclusive(&npcPoseLock))return;
    const auto now=GetTickCount();
    for(auto& r:rows)if(r.allocated&&r.valid&&r.actor.body+0x3F0==animator){
        if(!IdentityLive(r)||Word(animator+0x730)!=r.actor.body){Invalidate(r);break;}
        ++r.phaseVisits;Prepare(r,now);break;
    }
    ReleaseSRWLockExclusive(&npcPoseLock);
}
void NpcPoseSetGrabGlide(bool on){grabGlides=on;}
bool NpcPoseDrawnPlace(uintptr_t body,float out[3],bool& composed){
    if(!TryAcquireSRWLockShared(&npcPoseLock))return false;
    bool found=false;const auto now=GetTickCount();
    for(const auto& r:rows)if(r.allocated&&!r.captureEnabled&&r.actor.body==body){RowRead rowLock(unsigned(&r-rows));
        if(r.drawnAt&&uint32_t(now-r.drawnAt)<=60&&r.glide.any){memcpy(out,r.glide.drawn,12);composed=r.drawnComposed;found=true;}break;}
    ReleaseSRWLockShared(&npcPoseLock);return found;
}
uintptr_t NpcPoseProcessArray(uintptr_t pose,uintptr_t array,uintptr_t caller){
    auto* scope=AnimationCurrent();
    if(!npcPoseInstalled||!scope||!AnimationRow(*scope)||caller!=npcPoseBase+0x2A5298)return array;
    RowWrite lock(scope->row);auto& r=rows[scope->row];
    // The private buffer belongs to this actual worker until2A5040 returns,
    // through native skeleton mapping and every visual component consumer.
    // Collision's2A51D2 input still belongs to its separate original-call gate.
    if(r.rig.pose!=pose||!Live(r)||!OrdinaryQueryOwner(r))return array;
    return Render(r,array,1,GetTickCount());
}
std::string NpcPoseJson(){
    std::ostringstream s;s<<std::setprecision(9);AcquireSRWLockShared(&npcPoseLock);
    s<<"{\"available\":"<<(npcPoseInstalled?"true":"false")<<",\"getterAvailable\":"<<(npcPoseGetterInstalled?"true":"false")
     <<",\"phaseAvailable\":"<<(npcPosePhaseInstalled?"true":"false")<<",\"batchAvailable\":"<<(npcPoseBatchInstalled?"true":"false")
     <<",\"fence\":{\"missed\":"<<fenceMissed.load()<<",\"waited\":"<<fenceWaited.load()<<"},\"gameplayQueryAvailable\":"<<(npcPoseGameplayInstalled?"true":"false")<<",\"itemFollow\":"<<(NpcPoseItemFollows()?"true":"false")
     <<",\"drawChecks\":"<<drawChecks.load()<<",\"renderOnly\":"<<(npcPoseGameplayInstalled?"false":"true")<<",\"weightedCollisionVerified\":false,\"actors\":[";bool comma=false;
    for(const auto& r:rows)if(r.allocated){RowRead rowLock(unsigned(&r-rows));const auto now=GetTickCount();if(comma)s<<',';comma=true;
        s<<"{\"path\":[";for(unsigned i=0;i<r.actor.path.count;++i){if(i)s<<',';s<<r.actor.path.ids[i];}
        const bool live=Live(r);
        s<<"],\"observedTimeMs\":"<<now<<",\"id\":"<<r.actor.id<<",\"kind\":"<<r.kind<<",\"generation\":"<<r.actor.generation<<",\"rigKey\":\""<<r.rigKey
         <<"\",\"bones\":"<<r.rig.count<<",\"bindingValid\":"<<(live?"true":"false")<<",\"admitted\":"<<(r.admitted?"true":"false")
         <<",\"captureEnabled\":"<<(r.captureEnabled?"true":"false")<<",\"captureFresh\":"<<(live&&r.capturedAt&&uint32_t(now-r.capturedAt)<=PoseFreshMs?"true":"false")
         <<",\"captured\":"<<r.captured<<",\"captureTimeMs\":"<<r.capturedAt<<",\"sourcePhaseRva\":"<<0x2A55F0
         <<",\"batchScheduled\":"<<r.batchScheduled<<",\"batchCompleted\":"<<r.batchCompleted<<",\"batchRejected\":"<<r.batchRejected
         <<",\"workerCompletions\":"<<(phaseReceipts[unsigned(&r-rows)].completed.load(std::memory_order_acquire)-r.workerStart)
         <<",\"glides\":"<<r.glide.glides<<",\"head\":"<<HeadJson(r)<<",\"phaseVisits\":"<<r.phaseVisits<<",\"composedModels\":"<<r.composedModels<<",\"lastComposed\":"<<r.lastComposed
         <<",\"prepared\":"<<r.prepared<<",\"preparedTimeMs\":"<<r.preparedAt<<",\"preparedSequence\":"<<r.preparedSequence
         <<",\"preparedPresentationMs\":"<<r.preparedTick<<",\"preparedFresh\":"<<(live&&r.count&&r.preparedAt&&uint32_t(now-r.preparedAt)<=PoseFreshMs&&ReceivedFresh(r,now)?"true":"false")
         <<",\"receivedPeriodMs\":"<<(r.count?AtIndex(r,r.count-1).periodMs:0)
         <<",\"gameplayReady\":"<<(GameplayReady(r,r.binding,now)?"true":"false")
         <<",\"receivedSamples\":"<<r.count<<",\"applied\":"<<r.applied<<",\"rejected\":"<<r.rejected<<",\"staleFallbacks\":"<<r.stale
         <<",\"lostFrames\":"<<r.lostFrames<<",\"lostLongestMs\":"<<r.lostLongest<<",\"heldFrames\":"<<r.heldFrames
         <<",\"referenceFallbacks\":"<<r.referenceFallbacks<<",\"renderFresh\":"<<(live&&r.lastRenderApplied&&r.lastAppliedAt&&uint32_t(now-r.lastAppliedAt)<=PoseFreshMs?"true":"false")
         <<",\"renderedTimeMs\":"<<r.lastAppliedAt<<",\"presentationTimeMs\":"<<r.lastAppliedTick<<",\"sequence\":"<<r.lastSequence
         <<",\"interpolated\":"<<(r.interpolated?"true":"false")<<",\"renderedYaw\":"<<r.renderedYaw<<",\"rootResidual\":"<<r.rootResidual
         <<",\"queryVisits\":"<<r.queryVisits<<",\"queryApplied\":"<<r.queryApplied<<",\"queryVerified\":"<<r.queryVerified<<",\"queryRejected\":"<<r.queryRejected
         <<",\"queryMask\":"<<r.queryMask<<",\"queryTimeMs\":"<<r.queryAt<<",\"queryPresentationMs\":"<<r.queryTick<<",\"querySequence\":"<<r.querySequence
         <<",\"mandatoryQueryTimeMs\":"<<r.mandatoryAt<<",\"mandatoryQueryPresentationMs\":"<<r.mandatoryTick<<",\"mandatoryQuerySequence\":"<<r.mandatorySequence
         <<",\"queryThread\":"<<r.queryThread<<",\"queryBone\":"<<r.queryBone<<",\"queryCallerRva\":"<<r.queryCaller<<",\"queryPosition\":["
         <<r.queryPosition[0]<<','<<r.queryPosition[1]<<','<<r.queryPosition[2]<<"],\"queryError\":"<<r.queryError
         <<",\"item\":{\"visits\":"<<r.itemVisits<<",\"applied\":"<<r.itemApplied<<",\"offM\":"<<r.itemOff<<",\"offPeakM\":"<<r.itemOffPeak<<"}"
         <<",\"weightedApplied\":"<<r.weightedApplied<<",\"weightedReadbacks\":"<<r.weightedReadbacks<<",\"weightedRejected\":"<<r.weightedRejected
         <<",\"weightedTimeMs\":"<<r.weightedAt<<",\"weightedPresentationMs\":"<<r.weightedTick<<",\"weightedSequence\":"<<r.weightedSequence
         <<",\"weightedMatrixCount\":"<<r.weightedCount<<",\"weightedMatrixHash\":"<<r.weightedHash<<",\"weightedThread\":"<<r.weightedThread
         <<",\"renderSubmitted\":"<<r.renderSubmitted<<",\"mappingReadbacks\":"<<r.mappingReadbacks<<",\"mappingRejected\":"<<r.mappingRejected
         <<",\"visualReadbacks\":"<<r.visualReadbacks<<",\"visualRejected\":"<<r.visualRejected<<",\"visualMask\":"<<r.visualMask
         <<",\"visualMatrixCount\":"<<r.visualCount<<",\"visualMatrixHash\":"<<r.visualHash<<",\"visualThread\":"<<r.visualThread
         <<",\"singleModelSubmitted\":"<<r.singleModelSubmitted<<",\"singleModelReadbacks\":"<<r.singleModelReadbacks
         <<",\"graphicsUploaded\":"<<r.graphicsUploaded<<",\"graphicsBound\":"<<r.graphicsBound<<",\"graphicsRejected\":"<<r.graphicsRejected
         <<",\"graphicsPackVisits\":"<<r.graphicsPackVisits<<",\"graphicsBindVisits\":"<<r.graphicsBindVisits<<",\"graphicsRejectStage\":"<<r.graphicsRejectStage
         <<",\"graphicsTimeMs\":"<<r.graphicsAt<<",\"graphicsPresentationMs\":"<<r.graphicsTick<<",\"graphicsSequence\":"<<r.graphicsSequence
         <<",\"graphicsMatrixCount\":"<<r.graphicsCount<<",\"graphicsPackedHash\":"<<r.graphicsHash
         <<",\"graphicsGeometry\":"<<r.graphicsGeometry<<",\"graphicsModelKind\":"<<r.graphicsKind<<'}';
    }
    s<<"]}";ReleaseSRWLockShared(&npcPoseLock);return s.str();
}
}
