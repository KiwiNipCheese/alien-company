// The partner's look and lean on a full body (copy_pose.h).
#include "core/body_parts.h"
#include "game/copy_pose.h"
#include "game/copy_aim.h"
#include "game/copy_helmet.h"
#include "game/npc_pose_native.h"
#include "game/copy_smooth.h"
#include "game/copy_overlap.h"
#include "game/character_spawn.h"
#include "game/level_scripts.h"
#include "game/npc_position_native.h"
#include "game/copy_duck.h"
#include "game/copy_body.h"
#include "game/copy_life.h"
#include "game/copy_gait.h"
#include "game/copy_tape.h"
#include "game/copy_work.h"
#include "game/copy_standin.h"
#include "game/copy_sight.h"
#include "game/full_player_copy.h"
#include "game/body_clips.h"
#include "core/config.h"
#include "game/evaluated_pose_rig.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <memory>

namespace aimp {
namespace {
namespace cp=copy_pose;namespace cb=copy_body;namespace cl=copy_life;namespace cg=copy_gait;
double Ms(){static const double f=[]{LARGE_INTEGER v;QueryPerformanceFrequency(&v);return 1000.0/double(v.QuadPart);}();LARGE_INTEGER v;QueryPerformanceCounter(&v);return double(v.QuadPart)*f;}
// What the whole body does instead of the first-person clip (copy_body.h).
struct Whole {
    bool fitted=false,usable=false,crouched=false;cb::Fit fit[2];cb::Uses play;float clock=0,look=0;double steppedAt=0;
    cb::Crawler crawl;cb::Leaver leave;cb::Dropper drop;cb::Riser rise;cb::Plant plant;cb::Search search;struct {bool any=false;float marker[3]{},at[3]{},yaw=0;} desk;uint32_t uses=0,refused=0,searches=0;uint32_t lastLeaf=0;float lastLength=0;
    // How far the look is the clip's, not its owner's.
    float Most() const {float m=std::fmax(std::fmax(search.weight,drop.weight),leave.weight);for(const auto& p:play.slot)if(p.use&&p.use->mode!=cb::Mode::Floor)m=std::fmax(m,p.weight);return cp::Clamp(m,0,1);}
    bool Any() const {return play.Most()>0||crawl.weight>0||search.weight>0||leave.weight>0||drop.weight>0||rise.weight>0;}
};
namespace bp=body_parts;
std::atomic<int> bodyForced{-1};
cb::Stepper feet;cb::Stepped stepped;uint32_t steppedTick=0;double steppedAt=0;SRWLOCK steppedLock=SRWLOCK_INIT;uint32_t feetTick=0;double feetAt=0;float feetRoot[2]{},feetSpeed=0;std::atomic<bool> feetOn{false};std::atomic<int> feetForced{-1};
bool FeetOn(){const int f=feetForced.load(std::memory_order_relaxed);return f<0?Config::Get().remoteDeviceFeet:f>0;}
unsigned BodyParts(){const int f=bodyForced.load(std::memory_order_relaxed);return f<0?Config::Get().remoteDeviceBody:f==0?bp::None:f==3?bp::Terminals|bp::Vents|bp::VentOut:bp::All;}
bool BodyOn(unsigned part=bp::All){return (BodyParts()&part)!=0;}
unsigned PartOf(const cb::Use& u){const auto m=u.mode;return m==cb::Mode::Console?bp::Terminals:m==cb::Mode::Stance?bp::Panels:m==cb::Mode::Climb?(u.body==cb::VentIn?bp::Vents:bp::Hatches):m==cb::Mode::Rungs?bp::Ladders:m==cb::Mode::Floor?bp::Levers:bp::None;}
constexpr uint32_t kClipMs=350;        // no update of the animation for this long: it is over
std::atomic<uint32_t> bodyUs{0},bodyMostUs{0},bodyPoses{0};        // what one pose of it costs, microseconds: about now, the most
// Life in the ordinary body (copy_life.h), advanced once per drawn frame.
struct Life {uintptr_t body=0;double at=0;cl::Feet feet;cl::Trunk trunk;cl::Lean lean;cl::Shift shift[2];float clock=0,yaw=0;uint32_t frames=0,tick=0;float was[2][2]{};bool on[2]{};float slidM=0;uint32_t steps=0;} life;SRWLOCK lifeLock=SRWLOCK_INIT;
cl::Swaying swaying;bool swayingMade=false;std::atomic<int> lifeForced{-1};std::atomic<uint32_t> lifeUs{0};
unsigned LifeParts(){const int f=lifeForced.load(std::memory_order_relaxed);return unsigned(f<0?Config::Get().remoteLife:f)&cl::Everything;}
struct Falls {double at=0;float was[2][2]{};bool on[2]{};float slidM=0;uint32_t steps=0;cl::Feet feet;uint32_t seen[2]{};CopyFootPlants out;} falls;SRWLOCK fallsLock=SRWLOCK_INIT;                     // the footfalls, game thread
// Walking and running with the whole body (copy_gait.h). The pictures are made once for a skeleton, a gait a frame, under `lock`; the state goes on
// once per drawn frame, under gaitLock.
struct Gaits {std::unique_ptr<cg::Set> set;cb::Fit fit;bool ready=false,refused=false;} gaits;
struct Going {uintptr_t body=0;double at=0;uint32_t tick=0;cg::State now;float scale=0,us=0;} going;SRWLOCK gaitLock=SRWLOCK_INIT;std::atomic<int> gaitForced{-1};
// The last steps of it, for a twin (twin-animate:gait2 writes them to aimp-agent\gait-log.csv): what the rhythm was made of.
struct GaitRow {double at;float in[9],out[8];};GaitRow gaitRows[2048];unsigned gaitRowCount=0;
// The drawn body of the last frames in the world (twin-animate:pose writes aimp-agent\\pose-log.csv): head, hands, hips, feet; the terminal's place.
struct PoseRow {double at;float weight,time,v[18],desk[5],goal;uint32_t leaf;};PoseRow poseRows[1024];unsigned poseRowCount=0;SRWLOCK poseRowLock=SRWLOCK_INIT;
bool GaitOn(){const int f=gaitForced.load(std::memory_order_relaxed);return f<0?Config::Get().remoteGait:f>0;}
uintptr_t image=0;
SRWLOCK lock=SRWLOCK_INIT;
bool Read(uintptr_t at,void* out,size_t size){if(!at)return false;__try{memcpy(out,reinterpret_cast<const void*>(at),size);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v,4);return v;}
struct State {
    uintptr_t body=0;evaluated_pose::Rig rig;cp::Pivot pivots[cp::MaxPivots]{};unsigned pivotCount=0;bool refused=false;
    float pitch=0,lean=0;uint32_t at=0;bool leaning=false;
    cp::Limbs limbs;cp::Low low;float duck=0;uint32_t fallAt=0;float spin=0;uint32_t falls=0;uintptr_t fallBody=0;
    uint32_t bound=0,drawn=0,rejected=0;const char* reason="idle";
    bones::Trs reference[bones::MaxBones];cp::Arm arms[2];cp::Rest rest;cp::Hand fingers[2];uint32_t fingersAt=0,kept=0;float goal[6]{};uint32_t goalAt=0;float goalWeight=0;uint32_t goalUses=0;bones::Trs knownHold{};bool leftHolds=false;bool pin=false;float reach[2]{},upright=0;bool hands[2]{};
    struct {uint32_t at=0;float m=0,floor=0,place[2]{};bool any=false,steps=false,whole=false;cb::Follower way;double stepped=0;float level=0,lastY=0;uint32_t climbAt=0;} ground;      // an authored animation at a device: how far the root is above the floor, the drawn body behind it
    cp::Aiming aim;uint32_t gunSlot=0;float faceAhead[3]={0,0,1};      // the gun along the look (copy_aim.h); the axis of the head that looks forward
    copy_helmet::Rig helmet;bool suited=false;float raise=0;      // the space suit (copy_helmet.h)
    Whole whole;bool free=false,crouched=false,item=false;uint32_t tick=0;      // tick: frames published
    struct {uint32_t leaf=0,grab=0,at=0;float time=0,length=0,level=0,lastY=0;double stepped=0;bool any=false,cut=false;copy_tape::Seen seen;} device;      // the authored animation it is in, the floor it stood on before, what is before it
} state;
constexpr uint32_t kDrawnMs=400;       // the item follows the body as drawn while it is drawn
constexpr uint32_t kFreshMs=1500;      // no head phase of the copy for this long: its own pose
constexpr uint32_t kGoalMs=400;        // the owner's hands are a goal this long after the last cue that had them
// The game's own name hash of a bone (evaluated_pose_rig.h hashes): found by name once per skeleton.
int Bone(const evaluated_pose::Rig& r,uint32_t hash){for(unsigned i=0;i<r.count;++i)if(r.hashes[i]==hash)return int(i);return -1;}
// Bone names hash alike in every human skeleton set (TAYLOR 155 bones, RICARDO 158): spine, neck, head. All that bend: copy_aim.h kShares.
constexpr uint32_t kSpine=0x6B234594,kSpine3=0x4F86A5E5,kNeck=0x4F002112,kHead=0x305A7FC3;
constexpr uint32_t kThigh[2]={0xA46A728F,0x43DE4FBC},kCalf[2]={0x9869C26C,0x825C37D7},kArm[2]={0xF5E6A9EA,0x7D3D0E95};
constexpr uint32_t kShoulder[2]={0x95D1DD18,0x10D00A7D},kFore[2]={0xD87BD830,0xB95FFFFF},kHand[2]={0x39718E01,0x8CACA9E0},kWeapon[2]={0xB6B76B6A,0xB57D09B3};
// Grip, while an item is up: [0..1] how far the left hand is from the right one and turned against it, [2..3] right hand to
// weapon bone, drawn against the clip;
// [4..5] the item's model as placed against the weapon bone drawn last, [6..7] against the one drawn next. Metres, degrees.
std::atomic<float> helmetDrawn[2]{};      // the suit: how far her head is turned out of the helmet, how far the chest leans; degrees
std::atomic<float> grip[8]{},gripPeak[8]{};std::atomic<uint32_t> gripSamples{0};
// Legs and free arm at a device (copy_work.h), advanced once per drawn frame.
namespace cw=copy_work;
struct Work {uintptr_t body=0;double at=0;uint32_t tick=0;cw::Worker now;cw::Flat flat;cw::Look look;} work;SRWLOCK workLock=SRWLOCK_INIT;std::atomic<int> workForced{-1};std::atomic<bool> workRuns{false};std::atomic<float> beltNow{0};std::atomic<uint32_t> workUs{0},workMostUs{0};
unsigned WorkParts(){const int f=workForced.load(std::memory_order_relaxed);return f<0?Config::Get().remoteDeviceSteps:f>0?unsigned(device_steps::All):0u;}
bool WorkWanted(){return WorkParts()!=0;}
bool WorkHas(uint32_t leaf,uint32_t grab){return (WorkParts()&cw::PartOf(leaf,grab))!=0;}
// An animation that is no body on this skeleton (copy_standin.h), advanced once per drawn frame.
struct Stands {uintptr_t body=0;double at=0;uint32_t tick=0;copy_standin::Stand now;} standing;SRWLOCK standLock=SRWLOCK_INIT;std::atomic<bool> standOn{false};
copy_tape::Tape tape;SRWLOCK tapeLock=SRWLOCK_INIT;std::atomic<bool> taping{false};      // twin only
struct Placed {bones::Trs trs;uint32_t at=0;int bone=-1;} placedItem,drawnBone;SRWLOCK placeLock=SRWLOCK_INIT;
std::atomic<int> dumpWanted{0};
bones::Trs seenHold{};uintptr_t seenHoldBody=0;                      // the left hand in the right one, upright (placeLock)
std::atomic<float> heldFingers[2]{};std::atomic<uint32_t> fingersDrawnAt{0};     // how far each hand's pose was carried over as a held one
std::atomic<int> aimForced{-1};
bool AimOn(){const int f=aimForced.load(std::memory_order_relaxed);return (f<0?Config::Get().remoteAimFollow:f>0)&&NpcPoseItemFollows();}      // else the hands' goal would carry the bend: a circle (npc_pose_native.cpp kItemCaller)
std::atomic<float> aimDrawn[7]{};      // degrees, model space, as drawn last: barrel up, beside; the item's up, beside; the face up; the second hand off its place on the gun, cm and degrees
cp::Steady steady[2];uintptr_t steadyBody=0;                         // drawing threads, one at a time (steadyLock)
SRWLOCK steadyLock=SRWLOCK_INIT;
struct Last {bones::Trs weapon[2],torso;float head[3]{};uint32_t at=0;uintptr_t body=0;bool chest=false;} lastDrawn;         // the weapon bones as drawn last (placeLock)
void Note(unsigned at,const float v[2]){for(unsigned k=0;k<2;++k){grip[at+k].store(v[k],std::memory_order_relaxed);if(v[k]>gripPeak[at+k].load())gripPeak[at+k].store(v[k]);}}
void Difference(const bones::Trs& a,const bones::Trs& b,float out[2]){float d[3],dot=0;for(unsigned j=0;j<3;++j)d[j]=a.t[j]-b.t[j];for(unsigned j=0;j<4;++j)dot+=a.q[j]*b.q[j];
    out[0]=cp::Length(d);dot=std::fabs(dot);out[1]=dot>=1?0:2*std::acos(dot)*57.29578f;}
void QuatOf(const float m[16],float q[4]){      // rows: the axes
    const float tr=m[0]+m[5]+m[10];
    if(tr>0){const float s=std::sqrt(tr+1)*2;q[3]=s/4;q[0]=(m[6]-m[9])/s;q[1]=(m[8]-m[2])/s;q[2]=(m[1]-m[4])/s;}
    else if(m[0]>m[5]&&m[0]>m[10]){const float s=std::sqrt(1+m[0]-m[5]-m[10])*2;q[0]=s/4;q[3]=(m[6]-m[9])/s;q[1]=(m[1]+m[4])/s;q[2]=(m[8]+m[2])/s;}
    else if(m[5]>m[10]){const float s=std::sqrt(1+m[5]-m[0]-m[10])*2;q[1]=s/4;q[3]=(m[8]-m[2])/s;q[0]=(m[1]+m[4])/s;q[2]=(m[6]+m[9])/s;}
    else{const float s=std::sqrt(1+m[10]-m[0]-m[5])*2;q[2]=s/4;q[3]=(m[1]-m[4])/s;q[0]=(m[8]+m[2])/s;q[1]=(m[6]+m[9])/s;}
}
void DumpBody(const char* who,uintptr_t body){float root[3]{},yaw=0;Read(body+0x70,root,12);Read(body+0x174,&yaw,4);
    AIMP_INFO("rig %s body %08X root %.4f %.4f %.4f yaw %.5f tick %u",who,unsigned(body),root[0],root[1],root[2],yaw,GetTickCount());}
void DumpRig(const char* who,const evaluated_pose::Rig& r,const bones::Trs* reference,const bones::Trs* clip,const bones::Trs* drawn){
    for(unsigned i=0;i<r.count;++i){const auto& f=reference[i];const auto& c=clip[i];const auto& d=drawn[i];
        AIMP_INFO("rig %s %u %d %08X ref %.5f %.5f %.5f %.5f %.5f %.5f %.5f clip %.5f %.5f %.5f %.5f %.5f %.5f %.5f drawn %.5f %.5f %.5f %.5f %.5f %.5f %.5f",who,i,int(r.parents[i]),r.hashes[i],
            f.q[0],f.q[1],f.q[2],f.q[3],f.t[0],f.t[1],f.t[2],c.q[0],c.q[1],c.q[2],c.q[3],c.t[0],c.t[1],c.t[2],d.q[0],d.q[1],d.q[2],d.q[3],d.t[0],d.t[1],d.t[2]);}
}
std::atomic<float> stands[3]{};                              // as drawn: head joint above the floor and ahead, the lowest bone of the body
std::atomic<float> place[9]{};                                // model space as drawn: left hand, right hand, left foot
std::atomic<float> gapClip[8]{},gapDrawn[8]{},gapPeak[2]{};     // left then right: shoulder, arm, forearm, hand (metres); the peaks since the last bind
std::atomic<uintptr_t> fullBody{0};std::atomic<uint32_t> itemQueries{0};std::atomic<float> itemHand{9.f};
thread_local struct Output {bones::Trs values[bones::MaxBones];uint32_t array[3]{};} output[2];
}
namespace {
cb::Rig RigOf(const State& s){return {s.rig.count,s.rig.parents,s.reference,s.limbs,s.low,{s.arms[0],s.arms[1]}};}
// Which foot came down since the last frame (CopyPoseFootPlants). `lock` held.
void Footfalls(const State& s){
    bones::Trs f[2];float root[3]{},yaw=0;for(unsigned i=0;i<2;++i)if(s.low.foot[i]<0||!Read(s.rig.model+s.low.foot[i]*sizeof(bones::Trs),&f[i],sizeof(bones::Trs))||!bones::Valid(f[i]))return;
    if(!Read(s.body+0x70,root,12)||!Read(s.body+0x174,&yaw,4)||!std::isfinite(yaw))return;const float feet[6]={f[0].t[0],f[0].t[1],f[0].t[2],f[1].t[0],f[1].t[1],f[1].t[2]};cl::Shift none[2];
    AcquireSRWLockExclusive(&fallsLock);auto& p=falls;const double now=Ms();if(p.out.body!=s.body){const auto was=p.out;p={};p.out=was;p.out.body=s.body;}
    p.feet.Step(float((now-p.at)/1000),root[0],root[2],yaw,feet,0,true,none);p.at=now;p.out.crouched=s.crouched;
    for(unsigned i=0;i<2;++i)if(p.feet.foot[i].plants!=p.seen[i]){p.seen[i]=p.feet.foot[i].plants;++p.out.count[i];p.out.atMs[i]=now;p.out.speed[i]=std::hypot(p.feet.v[0],p.feet.v[1]);p.out.standing[i]=p.feet.stands;
        p.out.world[i][0]=p.feet.foot[i].last[0];p.out.world[i][1]=root[1];p.out.world[i][2]=p.feet.foot[i].last[1];}
    for(unsigned i=0;i<2;++i){const auto& f=p.feet.foot[i];const bool on=f.on&&!p.feet.stands;const float went=std::hypot(f.last[0]-p.was[i][0],f.last[1]-p.was[i][1]);if(on&&p.on[i])p.slidM+=went<0.5f?went:0;else if(on)++p.steps;p.on[i]=on;p.was[i][0]=f.last[0];p.was[i][1]=f.last[1];}
    ReleaseSRWLockExclusive(&fallsLock);
}
void GaitMake(const State& s){       // `lock` held
    auto& g=gaits;if(g.ready||g.refused||!GaitOn())return;const auto* lib=BodyClips();if(!lib)return;const auto r=RigOf(s);
    if(!g.set){g.fit.Make(lib->skeletons[cb::Male],s.rig.count,s.rig.hashes,s.rig.parents,s.reference);g.refused=!g.fit.ok||!cb::Usable(r)||!lib->gaits[0].Whole();
        if(g.refused){AIMP_INFO("copy gait: this body walks as before");return;}g.set=std::make_unique<cg::Set>();}
    const unsigned k=g.set->next++;if(k<cb::GaitCount)cg::Bake(r,g.fit,lib->skeletons[cb::Male],lib->gaits[k],true,*g.set,g.set->gaits[k]);
    if(g.set->next<cb::GaitCount)return;g.ready=g.set->symmetric;for(const auto& x:g.set->gaits)g.ready=g.ready&&x[0].ok;g.refused=!g.ready;AIMP_INFO("copy gait: %s",g.ready?"ready":"the clips do not fit this body");
}
// The floor under a place of the world (spectate.cpp's ray, line-of-sight filter); `y` as it is if nothing is hit.
float FloorAt(const float at[3],float y,float up=0.45f,float down=0.45f){
    static int good=-1;if(good<0){const uint8_t want[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D};uint8_t got[8]{};good=Read(image+0x3EBAB0,got,8)&&!memcmp(got,want,8)&&Word(image+0x3EBAB8)==image+0x130791C;
        if(!good)AIMP_WARN("copy body: the ray (3EBAB0) is not as expected; no floor is measured");}
    alignas(16) float from[4]={at[0],at[1]+up,at[2],0},to[4]={at[0],at[1]-down,at[2],0},normal[4]{};float part=1;if(!good)return y;
    using Fn=bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t);__try{return reinterpret_cast<Fn>(image+0x3EBAB0)(from,to,&part,normal,0xA)&&part>0&&part<1?from[1]-(up+down)*part:y;}__except(EXCEPTION_EXECUTE_HANDLER){good=0;return y;}
}
// How far along the way something stands: 1: nothing.
float RayPart(const float a[3],const float b[3]){
    static int good=-1;if(good<0){const uint8_t want[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D};uint8_t got[8]{};good=Read(image+0x3EBAB0,got,8)&&!memcmp(got,want,8)&&Word(image+0x3EBAB8)==image+0x130791C;}if(!good)return 1;
    alignas(16) float from[4]={a[0],a[1],a[2],0},to[4]={b[0],b[1],b[2],0},normal[4]{};float part=1;using Fn=bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t);
    __try{return reinterpret_cast<Fn>(image+0x3EBAB0)(from,to,&part,normal,0xA)&&part>=0&&part<1?part:1;}__except(EXCEPTION_EXECUTE_HANDLER){good=0;return 1;}
}
// The first-person clips of the devices lift the root (7 to 12 cm at a save station: only a camera hangs on it), and the partner hovered over the floor.
void GroundStep(State& s,bool cut,uint32_t now){
    auto& g=s.ground;const double clock=Ms();const float dt=cp::Clamp(float((clock-g.stepped)/1000),0,0.1f);g.stepped=clock;const bool on=g.at&&!cut&&now-g.at<kClipMs;float root[3];
    // The height it stood on last: the step before a wall vent is not in the ray's filter. Kept while it climbs in.
    if(float y=0;Read(s.body+0x74,&y,4)&&std::isfinite(y)){if(std::fabs(y-g.lastY)<0.25f*dt&&!(g.climbAt&&now-g.climbAt<kClipMs))g.level=y;g.lastY=y;}
    if((!on&&g.m==0&&!g.way.any)||cut||!Read(s.body+0x70,root,12)){g.m=0;g.any=false;g.way={};return;}if(g.whole)g.way={};else g.way.Step(on&&g.steps,root,dt);
    if(!g.any||std::fabs(root[0]-g.place[0])+std::fabs(root[2]-g.place[1])>0.05f){g.any=true;g.place[0]=root[0];g.place[1]=root[2];g.floor=FloorAt(root,root[1],0.3f,0.4f);}
    const float up=root[1]-g.floor,off=std::fabs(up),want=off>0.015f&&up<0.25f&&up>-0.18f&&(on||off>0.03f)&&!workRuns.load(std::memory_order_relaxed)?up:0;g.m+=(want-g.m)*cp::Clamp(dt*(on?25.f:10.f),0,1);if(!on&&std::fabs(g.m)<0.004f){g.m=0;g.any=false;}
}
// Where the terminal in use stands: the engine writes the animation's marker to body+F90 at every update of it (full_player_traversal.cpp ReadAnchor).
void DeskStep(State& s,const float root[3],float yaw,uint32_t now){
    auto& b=s.whole;const auto& p=b.play.slot[b.play.now];if(!p.use||p.use->mode!=cb::Mode::Console||!b.play.Runs(now,kClipMs)){if(!(b.play.Most()>0)&&!(b.rise.weight>0))b.desk={};return;}
    float m[16]{};bool whole=Read(s.body+0xF90,m,sizeof m);for(const float v:m)whole=whole&&std::isfinite(v);whole=whole&&std::fabs(m[8]*m[8]+m[9]*m[9]+m[10]*m[10]-1)<0.1f&&std::hypot(m[12]-root[0],m[14]-root[2])<1.2f&&std::fabs(m[13]-root[1])<0.6f;
    const float at[3]={whole?m[12]:root[0],whole?m[13]:root[1],whole?m[14]:root[2]},to=whole?std::atan2(m[8],m[10]):yaw;auto& d=b.desk;
    if(d.any&&(!whole||std::fabs(at[0]-d.marker[0])+std::fabs(at[1]-d.marker[1])+std::fabs(at[2]-d.marker[2])<0.02f))return;
    d.any=true;memcpy(d.marker,at,12);d.at[0]=at[0];d.at[2]=at[2];d.yaw=to;d.at[1]=FloorAt(at,at[1]);
    AIMP_INFO("copy body: terminal, marker %s %.2f %.2f %.2f yaw %.2f, floor %.2f; body at %.2f %.2f %.2f yaw %.2f",whole?"at":"not known, body",at[0],at[1],at[2],to,d.at[1],root[0],root[1],root[2],yaw);
}
// What a device's user stands before: the floor it stood on when the animation began (the clips take the root up to 34 cm into it and back), and how far
// the panel is at five heights. Measured again as the body gets there; at most seven times a second. Game thread, `lock` held.
void DeviceStep(State& s,bool cut,uint32_t now){
    auto& d=s.device;d.cut=cut;float root[3],yaw=0;if(!Read(s.body+0x70,root,12)||!Read(s.body+0x174,&yaw,4)||!std::isfinite(root[0]+root[1]+root[2]+yaw))return;
    const double clock=Ms();const float dt=cp::Clamp(float((clock-d.stepped)/1000),0,0.1f);d.stepped=clock;const bool uses=d.at&&now-d.at<kClipMs;
    if(uses&&standOn.load(std::memory_order_relaxed)){AcquireSRWLockShared(&standLock);if(standing.now.on&&standing.body==s.body){for(unsigned j=0;j<3;++j)root[j]=standing.now.place.at[j];yaw=standing.now.place.yaw;}ReleaseSRWLockShared(&standLock);}
    if(std::fabs(root[1]-d.lastY)<0.25f*dt&&(!d.at||now-d.at>1500||(!uses&&std::fabs(root[1]-d.level)<0.02f)))d.level=root[1];d.lastY=root[1];
    if(!uses){if(d.at&&now-d.at>1500)d.seen={};return;}
    auto& e=d.seen;if(std::fabs(d.level-root[1])>0.6f)d.level=root[1];
    if(e.at&&(now-e.at<140||std::hypot(root[0]-e.from[0],root[2]-e.from[2])+std::fabs(std::remainder(yaw-e.yaw,6.2831853f))*0.3f<0.04f))return;
    const float at[3]={root[0],d.level,root[2]};e.from[0]=root[0];e.from[2]=root[2];e.yaw=yaw;e.floor=e.from[1]=FloorAt(at,d.level,0.45f,0.45f);
    const float c=std::cos(yaw),n=std::sin(yaw);
    for(unsigned r=0;r<copy_tape::kRows;++r)for(unsigned k=0;k<copy_tape::kColumns;++k){const float x=copy_tape::kRaySide[k],from[3]={root[0]+x*c,e.floor+copy_tape::kRayUp[r],root[2]-x*n},to[3]={from[0]+n*copy_tape::kRayM,from[1],from[2]+c*copy_tape::kRayM};
        e.ahead[r*copy_tape::kColumns+k]=RayPart(from,to)*copy_tape::kRayM;}
    e.at=now?now:1;
}
bool DrawnAt(const State& s,float m[16]){      // the matrix the body is drawn with
    float root[3];if(!Read(s.body+0x400,m,64)||!Read(s.body+0x70,root,12))return false;for(unsigned i=0;i<16;++i)if(!std::isfinite(m[i]))return false;
    return std::fabs(m[12]-root[0])+std::fabs(m[13]-root[1])+std::fabs(m[14]-root[2])<=1;
}
cb::Desk DeskOf(const State& s){cb::Desk d;alignas(16) float m[16];const auto& b=s.whole.desk;if(!b.any||!DrawnAt(s,m))return d;const float v[3]={b.at[0]-m[12],b.at[1]-m[13],b.at[2]-m[14]};
    d.t[0]=v[0]*m[0]+v[2]*m[2];d.t[1]=v[1];d.t[2]=v[0]*m[8]+v[2]*m[10];d.yaw=b.yaw-std::atan2(m[8],m[10]);while(d.yaw>3.14159265f)d.yaw-=6.2831853f;while(d.yaw<-3.14159265f)d.yaw+=6.2831853f;return d;}
void WholeStep(State& s,const CopyPoseTargets& t,uint32_t now){      // `lock` held
    auto& b=s.whole;if(!BodyOn()){if(b.Any())b={};return;}const bool open=bodyForced.load(std::memory_order_relaxed)==2;
    const auto* lib=BodyClips();if(!lib)return;
    if(!b.fitted){b.fitted=true;for(unsigned i=0;i<2;++i)b.fit[i].Make(lib->skeletons[i],s.rig.count,s.rig.hashes,s.rig.parents,s.reference);
        b.usable=b.fit[0].ok&&b.fit[1].ok&&cb::Usable(RigOf(s));AIMP_INFO("copy body: the game's whole-body clips %s this skeleton",b.usable?"fit":"do not fit");}
    if(!b.usable)return;
    float root[3]{},yaw=0;if(!Read(s.body+0x70,root,12)||!Read(s.body+0x174,&yaw,4))return;
    const double clock=Ms();const float since=float((clock-b.steppedAt)/1000),dt=cp::Clamp(since,0,0.1f);b.steppedAt=clock;      // not GetTickCount: it moves every 15.6 ms
    b.clock+=dt;if(b.clock>3600)b.clock=0;b.look=t.pitch;b.crouched=t.crouched;
    const bool cut=t.grabbed||s.fallAt!=0;b.play.Step(cut,dt,now,kClipMs);{const auto& p=b.play.slot[b.play.now];const bool desk=p.use&&p.use->mode==cb::Mode::Console;b.rise.Step(desk&&b.play.Runs(now,kClipMs),cut||(p.use&&!desk),dt);
        const bool stance=p.use&&p.use->mode==cb::Mode::Stance;b.plant.Step(stance&&b.play.Runs(now,kClipMs)&&!cut&&!(p.use->until>0&&p.time>=p.use->until),stance&&p.weight>0,root,dt);}DeskStep(s,root,yaw,now);const bool own=!t.item&&!cut&&!b.play.Runs(now,kClipMs);
    b.crawl.Step(own&&BodyOn(bp::Crawl)&&(t.inVent||open)&&t.crouched&&cb::Has(*lib,cb::Crawl),root,yaw,since);
    b.leave.Step(t.inVent,!cut&&BodyOn(bp::VentOut)&&!b.play.Runs(now,kClipMs)&&cb::Has(*lib,cb::VentLeave),root,yaw,since,t.crouched);
    b.drop.Step(!cut&&BodyOn(bp::Hatches)&&!b.play.Runs(now,kClipMs)&&!(b.leave.weight>0)&&cb::Has(*lib,cb::VentOut),root,since,[&]{return FloorAt(root,root[1],0.3f,2.4f);});
    b.search.Step(own&&BodyOn(bp::Cupboards)&&!t.inVent&&s.duck==0,root,dt,now);
}
}
bool CopyPosePublish(uintptr_t base,uintptr_t body,const CopyPoseTargets& t,uint32_t now){
    image=base;bool ok;
    AcquireSRWLockExclusive(&lock);
    auto& s=state;
    if(s.body!=body||(!s.refused&&!evaluated_pose::Still(body,s.rig,Word))||(s.refused&&now-s.at>2000)){
        s.body=body;s.refused=true;s.pivotCount=0;s.at=now;s.fingers[0]=s.fingers[1]={};s.fingersAt=0;s.knownHold={};s.whole={};s.device={};gaits={};s.reason="no_full_body_skeleton";
        if(evaluated_pose::Read(image,body,s.rig,Word,Read)){
            for(const auto& share:cp::kShares)if(const int bone=Bone(s.rig,share.hash);bone>=0)s.pivots[s.pivotCount++]={bone,share.pitch,share.lean,share.aim};
            for(unsigned i=0;i<2;++i){s.limbs.thigh[i]=Bone(s.rig,kThigh[i]);s.limbs.calf[i]=Bone(s.rig,kCalf[i]);s.limbs.arm[i]=Bone(s.rig,kArm[i]);}
            for(unsigned i=0;i<2;++i)s.arms[i]={Bone(s.rig,kShoulder[i]),Bone(s.rig,kArm[i]),Bone(s.rig,kFore[i]),Bone(s.rig,kHand[i]),Bone(s.rig,kWeapon[i])};
            if(!Read(s.rig.reference,s.reference,s.rig.count*sizeof(bones::Trs)))for(auto& a:s.arms)a={};
            s.rest={Bone(s.rig,0x9000B1D7),Bone(s.rig,kNeck),{Bone(s.rig,0x316AC3F4),Bone(s.rig,0x110B8659)}};
            s.low={s.rest.hips,Bone(s.rig,kSpine),s.rest.neck,Bone(s.rig,kHead),{s.rest.foot[0],s.rest.foot[1]}};s.duck=0;
            for(unsigned i=0;i<2;++i)for(unsigned b=0;b<s.rig.count;++b)if(s.low.foot[i]>=0&&s.rig.parents[b]==s.low.foot[i]){s.low.toe[i]=int(b);break;}
            if(s.arms[0].Whole()){cp::ChestAhead(s.rig.parents,s.reference,s.rig.parents[s.arms[0].shoulder],s.rest.ahead);cp::ChestAhead(s.rig.parents,s.reference,s.low.head,s.faceAhead);}s.aim={};
            {const int spine[3]={s.low.spine,Bone(s.rig,0x4D86A2BF),Bone(s.rig,0x4E86A452)};s.helmet.Make(s.rig.count,s.rig.parents,s.reference,Bone(s.rig,kSpine3),s.low.neck,s.low.head,spine);s.raise=0;}
            gapPeak[0]=gapPeak[1]=0;
            if(Bone(s.rig,kHead)>=0&&Bone(s.rig,kNeck)>=0){s.refused=false;s.reason="bound";++s.bound;
                AIMP_INFO("copy pose: body %08X, skeleton of %u bones, %u pivots",unsigned(body),s.rig.count,s.pivotCount);}
        }
    }
    ok=!s.refused;
    if(ok&&t.kept)++s.kept;
    if(ok&&t.own&&!s.fingers[0].count&&(!s.fingersAt||now-s.fingersAt>2000)){       // Ripley's own hands, on this machine's player
        s.fingersAt=now?now:1;static evaluated_pose::Rig r;static bones::Trs rest[bones::MaxBones];
        if(evaluated_pose::Read(image,t.own,r,Word,Read)&&Read(r.reference,rest,r.count*sizeof(bones::Trs)))
            for(unsigned i=0;i<2;++i)cp::Fingers(s.fingers[i],s.arms[i].hand,s.rig.count,s.rig.parents,s.rig.hashes,s.reference,r.count,r.parents,r.hashes,rest);
        AIMP_INFO("copy pose: %u + %u finger bones set against Ripley's (%u bones)",s.fingers[0].count,s.fingers[1].count,r.count);
    }
    if(ok){
        // The stream is 20-30 Hz and a stick jumps: an eighth of a second for both.
        const float dt=cp::Clamp(float(now-s.at)/1000.f,0.f,0.1f),k=cp::Clamp(dt*8.f,0.f,1.f);s.at=now;
        s.pitch+=(cp::Clamp(t.pitch*cp::kPitchShare,-cp::kPitchDown,cp::kPitchUp)-s.pitch)*k;s.lean+=(cp::Clamp(t.lean,-1,1)*cp::kLean-s.lean)*k;s.leaning=t.leaning;s.duck+=(t.duck-s.duck)*k;if(!(s.duck>0.005f))s.duck=0;{AcquireSRWLockShared(&placeLock);if(seenHold.s[0]&&seenHoldBody==body)s.knownHold=seenHold;ReleaseSRWLockShared(&placeLock);}s.pin=t.pin;if(t.item)s.leftHolds=t.leftHolds;s.upright+=((t.item?1.f:0.f)-s.upright)*k;
        for(unsigned i=0;i<2;++i){s.hands[i]=t.hands[i];s.reach[i]+=((t.hands[i]?1.f:0.f)-s.reach[i])*k;}
        s.suited=CharacterSpawnCopySuited();s.aim.level=s.suited;s.aim.Step(t.gun&&AimOn(),t.pitch,t.beside,dt);if(t.gun)s.gunSlot=t.slot;
        const bool goal=s.goalAt&&now-s.goalAt<kGoalMs;s.goalWeight+=((goal?1.f:0.f)-s.goalWeight)*k;if(s.goalWeight<0.01f)s.goalWeight=0;
        s.free=t.free&&!t.grabbed;s.crouched=t.crouched;s.raise+=((s.suited&&s.free&&s.crouched&&!(s.duck>0)?1.f:0.f)-s.raise)*k;if(s.raise<0.005f)s.raise=0;s.item=t.item||t.hands[0]||t.hands[1];++s.tick;GroundStep(s,t.grabbed||s.fallAt!=0,now);DeviceStep(s,t.grabbed||s.fallAt!=0,now);Footfalls(s);WholeStep(s,t,now);GaitMake(s);}
    fullBody.store(ok?body:0,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&lock);return ok;
}
void CopyPoseForget(){AcquireSRWLockExclusive(&lock);state.body=0;state.refused=true;state.pivotCount=0;fullBody=0;ReleaseSRWLockExclusive(&lock);}
void CopyPoseFall(uintptr_t body,bool down,float spin,uint32_t now){
    AcquireSRWLockExclusive(&lock);auto& s=state;
    if(!down||!body){s.fallAt=0;s.fallBody=0;}
    else if(!s.fallAt||s.fallBody!=body){s.fallAt=now?now:1;s.fallBody=body;s.spin=std::isfinite(spin)?spin:0;++s.falls;}
    ReleaseSRWLockExclusive(&lock);
}
int CopyPoseItemChannel(uintptr_t body,int channel){
    if(channel!=6||!body||fullBody.load(std::memory_order_relaxed)!=body)return channel;
    return 7;
}
namespace {
// The whole body in place of the first-person clip's (copy_body.h). `lock` held (shared is enough).
struct FeetAt {bool stance=false,desk=false;float full[2][3]{};};
void WholeBody(const State& s,bones::Trs* values,FeetAt* feet){
    const auto& b=s.whole;const auto* lib=b.usable&&b.Any()?BodyClips():nullptr;if(!lib)return;LARGE_INTEGER from;QueryPerformanceCounter(&from);
    static thread_local bones::Trs now[bones::MaxBones],first[bones::MaxBones],second[bones::MaxBones];const auto r=RigOf(s);
    const auto pose=[&](cb::ClipId c,float time,bones::Trs* out){const auto k=cb::SkeletonOf(c);cb::PoseOf(r,b.fit[k],lib->skeletons[k],lib->clips[c],time,now,out);};
    const auto loop=[&](cb::ClipId c){return std::fmod(b.clock,lib->clips[c].length);};
    if(b.search.weight>0){memcpy(now,values,s.rig.count*sizeof(bones::Trs));pose(b.search.clip,loop(b.search.clip),first);cb::Mix(r,now,first,b.search.weight,values);}
    if(b.crawl.weight>0){memcpy(now,values,s.rig.count*sizeof(bones::Trs));pose(cb::Crawl,b.crawl.Time(),first);cb::CrawlOn(r,now,first,lib->crawlFloor,b.crawl.weight,values);}
    if(b.leave.weight>0){memcpy(now,values,s.rig.count*sizeof(bones::Trs));pose(cb::VentLeave,b.leave.time,first);cb::LeaveOn(r,now,first,b.leave.lift,b.leave.weight,values);}
    if(b.drop.weight>0){memcpy(now,values,s.rig.count*sizeof(bones::Trs));pose(cb::VentOut,b.drop.time>0?b.drop.time:cb::kDropEnd,first);cb::DropOn(r,now,first,b.drop.weight,values);}
    bool desk=false,stance=false;float full[2][3];alignas(16) float m[16];const bool drawn=DrawnAt(s,m);
    const auto world=[&](const float a[3],float to[3]){for(unsigned j=0;j<3;++j)to[j]=a[0]*m[j]+a[1]*m[4+j]+a[2]*m[8+j]+m[12+j];};
    for(unsigned k=0;k<2;++k){const auto& p=b.play.slot[b.play.now^1^k];if(!p.use||!(p.weight>0))continue;const auto& u=*p.use;       // the one that goes first
        memcpy(now,values,s.rig.count*sizeof(bones::Trs));
        if(u.mode==cb::Mode::Stance){pose(cb::Upright,loop(cb::Upright),first);pose(cb::Low,loop(cb::Low),second);float want=0,at=0;const float work=std::fmax(cb::Works(r,now,0),cb::Works(r,now,1));
            AcquireSRWLockExclusive(&steppedLock);at=stepped.m;const bool known=stepped.use==b.uses;ReleaseSRWLockExclusive(&steppedLock);
            float off[3]{0,-s.ground.m,0};if(drawn&&b.plant.any){const float d[2]={b.plant.at[0]-m[12],b.plant.at[1]-m[14]};off[0]=d[0]*m[0]+d[1]*m[2];off[2]=d[0]*m[8]+d[1]*m[10];}
            float to[2][3];cb::Stand(r,now,first,second,p.weight,values,u.stoops,&want,known?&at:nullptr,off,to);stance=true;for(unsigned i=0;i<2;++i)world(to[i],full[i]);
            AcquireSRWLockExclusive(&steppedLock);if(steppedTick!=s.tick||stepped.use!=b.uses){steppedTick=s.tick;const double t=Ms();stepped.Follow(b.uses,want,work,p.weight,cp::Clamp(float((t-steppedAt)/1000),0,0.1f));steppedAt=t;}ReleaseSRWLockExclusive(&steppedLock);}
        else if(u.mode==cb::Mode::Console){pose(cb::Low,loop(cb::Low),first);pose(cb::Upright,loop(cb::Upright),second);cb::Type(r,now,second,first,DeskOf(s),b.clock,p.weight,values,b.rise.weight);desk=true;}
        else if(u.mode==cb::Mode::Rungs){pose(u.body,cb::RungTime(u,p.time,lib->clips[u.body].length),first);cb::OnRungs(r,now,first,p.weight,values);}
        else if(u.mode==cb::Mode::Floor){if(!WorkHas(u.leaf,s.device.grab))cb::Feet(r,values,-0.03f,p.weight);}
        else if(u.mode==cb::Mode::Climb){const auto& way=cb::WayOf(u.body);const float at=cb::BodyTime(way,p.time);pose(u.body,at,first);
            cb::Through(r,now,first,way,lib->clips[u.view].RootAt(p.time),lib->clips[u.body].RootAt(at),at,p.weight,values);}}
    if(feet&&stance&&drawn){feet->stance=true;memcpy(feet->full,full,sizeof full);}
    if(feet)feet->desk=desk||b.rise.weight>0;
    if(!desk&&b.rise.weight>0&&b.desk.any){memcpy(now,values,s.rig.count*sizeof(bones::Trs));pose(cb::Low,loop(cb::Low),first);pose(cb::Upright,loop(cb::Upright),second);cb::Type(r,now,second,first,DeskOf(s),b.clock,0,values,b.rise.weight);}
    LARGE_INTEGER to,each;QueryPerformanceCounter(&to);QueryPerformanceFrequency(&each);const auto us=uint32_t((to.QuadPart-from.QuadPart)*1000000/each.QuadPart);
    bodyUs.store((bodyUs.load(std::memory_order_relaxed)*15+us*16)/16,std::memory_order_relaxed);if(us>bodyMostUs.load(std::memory_order_relaxed))bodyMostUs.store(us,std::memory_order_relaxed);bodyPoses.fetch_add(1,std::memory_order_relaxed);
}
// Once per drawn frame, from the pose as the engine has it. `lock` held (shared is enough).
void GaitStep(const State& s,const bones::Trs* clip){
    if(!gaits.ready){return;}alignas(16) float m[16];float root[3];if(!Read(s.body+0x400,m,64)||!Read(s.body+0x70,root,12))return;for(const float v:m)if(!std::isfinite(v))return;
    if(std::fabs(m[12]-root[0])+std::fabs(m[13]-root[1])+std::fabs(m[14]-root[2])>1)return;const auto &a=clip[s.low.foot[0]].t,&b=clip[s.low.foot[1]].t;const float feet[6]={a[0],a[1],a[2],b[0],b[1],b[2]};
    AcquireSRWLockExclusive(&gaitLock);auto& g=going;if(g.body!=s.body){g={};g.body=s.body;}
    if(g.tick!=s.tick){g.tick=s.tick;const double now=Ms();const float dt=float((now-g.at)/1000);g.at=now;const auto& w=s.whole;
        const bool allowed=GaitOn()&&s.free&&!s.crouched&&!s.fallAt&&!(s.duck>0)&&!w.play.Runs(GetTickCount(),kClipMs)&&!(w.crawl.weight>0)&&!(w.leave.weight>0)&&!(w.drop.weight>0)&&!w.search.on;
        g.now.Step(dt,m[12],m[14],std::atan2(m[8],m[10]),feet,allowed,!s.item);
        const auto& r=g.now.rhythm;gaitRows[gaitRowCount++%2048]={now,{m[12],m[14],std::atan2(m[8],m[10]),feet[0],feet[1],feet[2],feet[3],feet[4],feet[5]},{allowed?1.f:0.f,g.now.speed,r.phase,r.rate,r.own,r.x1,r.x2,r.mean}};}
    ReleaseSRWLockExclusive(&gaitLock);
}
float GaitWeight(const State& s){AcquireSRWLockShared(&gaitLock);const float w=gaits.ready&&going.body==s.body?going.now.weight:0;ReleaseSRWLockShared(&gaitLock);return w;}
void Gait(const State& s,bones::Trs* values){
    if(!(GaitWeight(s)>0))return;AcquireSRWLockShared(&gaitLock);const auto now=going.now;ReleaseSRWLockShared(&gaitLock);const double from=Ms();float scale=0;
    if(cg::Draw(RigOf(s),*gaits.set,now,values,values,&scale)){AcquireSRWLockExclusive(&gaitLock);going.scale=scale;going.us+=(float((Ms()-from)*1000)-going.us)/16;ReleaseSRWLockExclusive(&gaitLock);}
}
// At a device she steps: the first-person clip pushes the root to it and back (43 cm at a save station in 0.35 s) with legs that stand. With the whole body
// or without it. `under`: the feet as the clip has them, in the world. `lock` held (shared is enough).
void StepFeet(const State& s,const float under[2][3],const FeetAt& at,bones::Trs* values){
    const auto& p=s.whole.play.slot[s.whole.play.now];const uint32_t tick=GetTickCount();const bool uses=s.ground.steps&&s.ground.at&&tick-s.ground.at<kClipMs&&!s.fallAt,over=p.use&&p.use->until>0&&p.time>=p.use->until;
    if(!uses&&!feetOn.load(std::memory_order_relaxed))return;const auto r=RigOf(s);alignas(16) float m[16];if(!cb::Usable(r)||!DrawnAt(s,m))return;
    AcquireSRWLockExclusive(&steppedLock);if(feetTick!=s.tick){feetTick=s.tick;const double t=Ms();const float dt=cp::Clamp(float((t-feetAt)/1000),0,0.1f);feetAt=t;const float v=dt>0?std::hypot(m[12]-feetRoot[0],m[14]-feetRoot[1])/dt:0;
        feetSpeed+=(v-feetSpeed)*cp::Clamp(dt*8,0,1);feetRoot[0]=m[12];feetRoot[1]=m[14];feet.Step(uses&&!at.desk&&!(at.stance&&over),under,at.stance?at.full:under,feetSpeed>0.6f&&!(p.weight>0),dt);feetOn.store(feet.on,std::memory_order_relaxed);}
    const auto f=feet;ReleaseSRWLockExclusive(&steppedLock);if(!f.on||at.desk)return;
    float to[2][3];for(unsigned i=0;i<2;++i){const float v[3]={f.foot[i].at[0]-m[12],f.foot[i].at[1]-m[13],f.foot[i].at[2]-m[14]};for(unsigned j=0;j<3;++j)to[i][j]=v[0]*m[4*j]+v[1]*m[4*j+1]+v[2]*m[4*j+2];}
    cb::Legs(r,to,f.ramp.Weight(),values);
}
// The pose as it is drawn. `lock` held (shared is enough).
void Shape(const State& s,bones::Trs* values){
    for(unsigned i=0;i<2;++i)if(s.fingers[i].count){static thread_local bones::Trs clip[bones::MaxBones];memcpy(clip,values,s.rig.count*sizeof(bones::Trs));
        cp::Straighten(values,s.rig.parents,clip,s.fingers[i],heldFingers[i].load(std::memory_order_relaxed));}
    float moved[3]{};if((s.ground.m!=0||s.ground.way.any)&&!s.fallAt){moved[1]=-s.ground.m;alignas(16) float m[16];if(s.ground.way.any&&DrawnAt(s,m)){const auto& o=s.ground.way.off;moved[0]=o[0]*m[0]+o[1]*m[2];moved[2]=o[0]*m[8]+o[1]*m[10];}
        for(unsigned i=0;i<s.rig.count;++i)for(unsigned j=0;j<3;++j)values[i].t[j]+=moved[j];}
    if(s.raise>0&&!s.fallAt)copy_helmet::Raise(s.helmet,values,s.rig.count,s.rig.parents,s.raise);
    if(s.duck>0&&!s.fallAt)cp::Duck(values,s.rig.count,s.rig.parents,s.limbs,s.low,copy_duck::kCrouchEyeM-s.duck+cp::kDuckHeadM);
    if(s.pin){const float reach[2]={s.reach[0],s.reach[1]};cp::Pin(values,s.rig.count,s.rig.parents,s.reference,s.arms,reach,s.rest,s.upright,!s.leftHolds,s.knownHold.s[0]?&s.knownHold:nullptr,s.aim.up>0?cp::GripOf(s.gunSlot):nullptr,s.aim.Weight());
        if(s.goalWeight>0)for(unsigned i=0;i<2;++i){const auto& a=s.arms[i];float at[3];
            if(a.Whole()&&cp::ReachFor(values[a.hand].t,s.goal+3*i,s.goalWeight,at,moved)){float turn[4];for(unsigned j=0;j<4;++j)turn[j]=values[a.hand].q[j];
                cp::Solve(values,s.rig.count,s.rig.parents,a,at,values[a.fore].t,turn);}}}
    Gait(s,values);FeetAt feetAre;float under[2][3]{};{alignas(16) float m[16];if(s.low.foot[0]>=0&&s.low.foot[1]>=0&&DrawnAt(s,m))for(unsigned i=0;i<2;++i){const auto& f=values[s.low.foot[i]].t;for(unsigned j=0;j<3;++j)under[i][j]=f[0]*m[j]+f[1]*m[4+j]+f[2]*m[8+j]+m[12+j];}}
    WholeBody(s,values,&feetAre);StepFeet(s,under,feetAre,values);
    // The climb into a wall vent begins with the root 11 cm in the floor: the feet stay on it, the knees give way; nothing above them moves.
    if(alignas(16) float m[16];s.ground.climbAt&&GetTickCount()-s.ground.climbAt<kClipMs&&DrawnAt(s,m)&&cb::Usable(RigOf(s))&&std::fabs(s.ground.level-m[13])<0.3f)cb::Feet(RigOf(s),values,s.ground.level-m[13],1);
    const float own=1-s.whole.Most();       // a whole body looks where its clip does
    const float fall=s.fallAt&&s.fallBody==s.body?cp::Clamp(float(GetTickCount()-s.fallAt)/float(cp::kFallMs),0,1):0.f;
    cp::AimBend(values,s.rig.count,s.rig.parents,s.pivots,s.pivotCount,s.pitch*(1-fall)*own,s.lean*(1-fall)*own,s.arms,!s.leftHolds,s.rest.neck,s.low.head,s.faceAhead,
        s.aim.up>0?cp::Hang(values,s.rest.hips,s.rest.neck):0,s.aim,(1-fall)*own);
    if(fall>0)cp::Fall(values,s.rig.count,s.rig.parents,s.limbs,fall,s.spin);
}
void PoseNote(const State& s,const bones::Trs* values){
    if(!twin::Active()||!s.low.Whole(s.limbs)||!s.arms[0].Whole()||!s.arms[1].Whole())return;alignas(16) float m[16];if(!DrawnAt(s,m))return;PoseRow r{Ms()};r.weight=s.whole.Most();const auto& p=s.whole.play.slot[s.whole.play.now];if(p.use){r.leaf=p.use->leaf;r.time=p.time;}
    const int seen[6]={s.low.head,s.arms[0].hand,s.arms[1].hand,s.low.hips,s.low.foot[0],s.low.foot[1]};for(unsigned i=0;i<6;++i){const auto& t=values[seen[i]].t;for(unsigned j=0;j<3;++j)r.v[i*3+j]=t[0]*m[j]+t[1]*m[4+j]+t[2]*m[8+j]+m[12+j];}
    const auto& d=s.whole.desk;r.desk[0]=d.at[0];r.desk[1]=d.at[1];r.desk[2]=d.at[2];r.desk[3]=d.yaw;r.desk[4]=d.any?1.f:0.f;r.goal=s.goalWeight;AcquireSRWLockExclusive(&poseRowLock);poseRows[poseRowCount++%1024]=r;ReleaseSRWLockExclusive(&poseRowLock);
}
// Off, or nothing known: the pose stays as it is, to the bit. `lock` held (shared is enough).
// place: where it stands while its own animation cannot say it (copy_standin.h), else null.
void DeviceWork(const State& s,bones::Trs* values,const float* place=nullptr){
    if(!WorkWanted()&&!workRuns.load(std::memory_order_relaxed))return;const auto r=RigOf(s);alignas(16) float m[16];if(!cb::Usable(r)||!DrawnAt(s,m))return;if(place)memcpy(m,place,sizeof(m));const double from=Ms();const auto now=GetTickCount();const auto& d=s.device;
    AcquireSRWLockExclusive(&workLock);auto& w=work;if(w.body!=s.body){w={};w.body=s.body;}const bool fresh=WorkHas(d.leaf,d.grab)&&d.at&&now-d.at<cw::kOverMs;
    if(w.tick!=s.tick||from-w.at>12){w.tick=s.tick;const float dt=float((from-w.at)/1000);      // the head phase publishes nothing for the first 0.2 s of a use: by the clock then
        w.at=from;w.look=cw::LookAt(r,values,m,d.seen,d.leaf,fresh,d.cut||s.duck>0,d.level);if(w.look.ok&&!w.now.on&&s.free&&!s.crouched&&!s.item)w.flat.Watch(r,values,d.level-m[13]);w.now.size=w.flat.size;if(w.flat.ok)w.now.Step(w.look,dt);workRuns.store(w.now.on,std::memory_order_relaxed);}
    const bool on=w.now.on;static thread_local cw::Worker k;static thread_local cw::Flat flat;static thread_local cw::Look look;if(on){k=w.now;flat=w.flat;look=w.look;}ReleaseSRWLockExclusive(&workLock);
    if(on)cw::Apply(r,flat,k,look,m,values);const auto us=uint32_t((Ms()-from)*16000);workUs.store((workUs.load(std::memory_order_relaxed)*15+us)/16,std::memory_order_relaxed);if(on&&us/16>workMostUs.load(std::memory_order_relaxed))workMostUs.store(us/16,std::memory_order_relaxed);
}
copy_standin::Place RootOf(const State& s){alignas(16) float m[16];return DrawnAt(s,m)?copy_standin::Place::Of(m):copy_standin::Place{};}
bool StandWanted(){return (WorkParts()&device_steps::Suit)!=0;}
// Is the clip's own pose a body? A clip fades out within half a second: 900 ms after its last update the partner's own pose is learned again. `lock` held (shared is enough).
bool StandWhole(const State& s,const bones::Trs* clip){
    const auto r=RigOf(s);if(!StandWanted()||!cb::Usable(r))return true;AcquireSRWLockExclusive(&standLock);if(standing.body!=s.body){standing.now.Reset();standing.body=s.body;standing.at=Ms();}
    const auto& d=s.device;const bool whole=standing.now.Whole(r,clip,d.at&&GetTickCount()-d.at<900);ReleaseSRWLockExclusive(&standLock);return whole;
}
// In front of DeviceWork, on the pose as it would be drawn: true, and `values` are at `at` then.
bool StandIn(const State& s,bool whole,bones::Trs* values,copy_standin::Place& at){
    const auto r=RigOf(s);if(!StandWanted()||!cb::Usable(r))return false;const auto now=GetTickCount();const double from=Ms();const auto& d=s.device;const auto root=RootOf(s);if(!root.at[0]&&!root.at[2])return false;
    AcquireSRWLockExclusive(&standLock);auto& w=standing;
    if(w.tick!=s.tick||from-w.at>12){w.tick=s.tick;const float dt=float((from-w.at)/1000);w.at=from;const bool was=w.now.on,runs=d.at&&now-d.at<cw::kOverMs;
        // The owner's own root and way, not the copy's: such a clip takes the copy to the device's mark, up to a metre past where its owner is, and at the dials it turns it
        // round. Read by the copy's way the owner's hands came out crossed, mirrored about the middle of the console.
        auto wants=root,theirs=root;if(!whole||w.now.on){copy_sight::Owner o;if(FullPlayerRemoteSightSample(s.body,o)&&o.ageMs<1000&&std::hypot(o.root[0]-root.at[0],o.root[2]-root.at[2])<2.5f){theirs.at[0]=o.root[0];theirs.at[2]=o.root[2];wants=copy_standin::Under(theirs,o.eye,o.look);theirs.yaw=wants.yaw;}}
        w.now.Step(r,values,whole,runs,s.free&&!s.crouched&&!s.item&&!(d.at&&now-d.at<900),root,wants,theirs,s.goalAt&&now-s.goalAt<kGoalMs?s.goal:nullptr,dt);
        if(w.now.on&&!was)AIMP_INFO("copy pose: animation %08X is no body on the partner's skeleton: it stands (%u), root %.2f %.2f %.2f yaw %.2f, its owner's %.2f %.2f, the eye over %.2f %.2f yaw %.2f",d.leaf,w.now.times,root.at[0],root.at[1],root.at[2],root.yaw,theirs.at[0],theirs.at[2],wants.at[0],wants.at[2],wants.yaw);}
    const bool on=w.now.on;if(on){w.now.Make(r,values,WorkHas(d.leaf,d.grab));at=w.now.place;}standOn.store(on,std::memory_order_relaxed);ReleaseSRWLockExclusive(&standLock);return on;
}
void TapeNote(const State& s,const bones::Trs* before,const bones::Trs* after,const float* place=nullptr){
    copy_tape::Frame f;f.at=Ms();if(!DrawnAt(s,f.m))return;if(place)memcpy(f.m,place,sizeof(f.m));const auto now=GetTickCount();const auto& d=s.device;f.leaf=d.leaf;f.time=d.time;f.length=d.length;f.clipAt=d.at?now-d.at:~0u;f.tick=s.tick;f.level=d.level;f.ground=s.ground.m;f.goal=s.goalWeight;f.seen=d.seen;
    f.hands[0]=s.hands[0];f.hands[1]=s.hands[1];f.item=s.item;f.left=s.leftHolds;f.crouched=s.crouched;f.free=s.free;f.cut=d.cut;AcquireSRWLockExclusive(&tapeLock);if(tape.bones==s.rig.count)tape.Add(f,before,after);ReleaseSRWLockExclusive(&tapeLock);
}
// Last of all, for the drawing alone (a gait has its feet held in any case): sway, steps on the spot, held feet, the rise and the lean of the body (copy_life.h). By the matrix the body
// is drawn with (body+400), once per frame however often it is fetched. `lock` held (shared is enough).
void LifeOn(const State& s,bones::Trs* values){
    const float walks=GaitWeight(s);const unsigned parts=LifeParts()|(walks>0?unsigned(cl::Hold):0u);if(!parts&&!life.frames)return;const auto r=RigOf(s);if(!cb::Usable(r))return;
    alignas(16) float m[16];float root[3];if(!Read(s.body+0x400,m,64)||!Read(s.body+0x70,root,12))return;for(const float v:m)if(!std::isfinite(v))return;
    if(std::fabs(m[12]-root[0])+std::fabs(m[13]-root[1])+std::fabs(m[14]-root[2])>1)return;const auto* lib=parts&cl::Sway?BodyClips():nullptr;const double from=Ms();
    const auto &a=values[s.low.foot[0]].t,&b=values[s.low.foot[1]].t;const float feet[6]={a[0],a[1],a[2],b[0],b[1],b[2]};float glide[3];const bool corrected=CopySmoothOffset(s.body,root,glide);
    AcquireSRWLockExclusive(&lifeLock);auto& l=life;if(l.body!=s.body){l={};l.body=s.body;}
    if(lib&&!swayingMade){swayingMade=true;swaying.Make(lib->clips[cb::Still],lib->skeletons[cb::Male]);}
    const float dt=float((from-l.at)/1000);
    if(dt>0.0003f&&l.tick!=s.tick){l.tick=s.tick;const bool allowed=parts&&s.free&&!workRuns.load(std::memory_order_relaxed)&&!s.whole.Any()&&!s.fallAt&&!(s.duck>0)&&!corrected;l.at=from;l.yaw=std::atan2(m[8],m[10]);l.clock+=cp::Clamp(dt,0,0.1f);if(l.clock>3600)l.clock=0;
        l.feet.Step(dt,m[12],m[14],l.yaw,feet,parts,allowed,l.shift);l.lean=l.trunk.Step(dt,m[12],m[14],l.yaw,feet,s.crouched,parts,allowed);
        l.lean.rise*=1-walks;l.frames=parts||l.feet.weight>0?l.frames+1:0;      // a gait rises by itself
        for(unsigned i=0;i<2;++i){const auto& f=l.feet.foot[i];const bool on=f.on&&!l.feet.stands;const float x=f.last[0]+l.shift[i].x,z=f.last[1]+l.shift[i].z;const float went=std::hypot(x-l.was[i][0],z-l.was[i][1]);if(on&&l.on[i])l.slidM+=went<0.5f?went:0;else if(on)++l.steps;l.on[i]=on;l.was[i][0]=x;l.was[i][1]=z;}}
    const auto lean=l.lean;const cl::Shift shift[2]={l.shift[0],l.shift[1]};const float clock=l.clock,yaw=l.yaw;ReleaseSRWLockExclusive(&lifeLock);
    cl::Apply(r,s.rig.hashes,&swaying,lib&&cb::Has(*lib,cb::Still)?&lib->clips[cb::Still]:nullptr,clock,lean,shift,yaw,s.hands,values);
    lifeUs.store((lifeUs.load(std::memory_order_relaxed)*15+uint32_t((Ms()-from)*16000))/16,std::memory_order_relaxed);
}
// Where the barrel, the item and the face point, for a twin (status copyPose.aim).
void AimNote(const State& s,const bones::Trs* drawn){
    if(!twin::Active())return;const int bone=s.arms[1].weapon;constexpr int axis=cp::kBarrel;float v[3],a[2];cp::AxisOf(drawn[bone].q,axis,v);cp::Angles(v,a);for(unsigned j=0;j<2;++j)aimDrawn[j].store(a[j]*57.29578f,std::memory_order_relaxed);
    AcquireSRWLockShared(&placeLock);const auto p=placedItem;ReleaseSRWLockShared(&placeLock);if(p.bone==bone){cp::AxisOf(p.trs.q,axis,v);cp::Angles(v,a);for(unsigned j=0;j<2;++j)aimDrawn[2+j].store(a[j]*57.29578f,std::memory_order_relaxed);}
    if(s.low.head>=0){bones::Rotate(drawn[s.low.head].q,s.faceAhead,v);cp::Angles(v,a);aimDrawn[4].store(a[0]*57.29578f,std::memory_order_relaxed);}
    if(const auto* grip_=cp::GripOf(s.gunSlot);grip_&&s.arms[0].Whole()&&s.arms[1].Whole()){Difference(bones::Relative(drawn[s.arms[1].hand],drawn[s.arms[0].hand]),*grip_,a);aimDrawn[5].store(a[0]*100,std::memory_order_relaxed);aimDrawn[6].store(a[1],std::memory_order_relaxed);}
}
// The whole body moved, as drawn (copy_smooth.h).
void Shift(const State& s,bones::Trs* values,const float by[3]){for(unsigned i=0;i<s.rig.count;++i)for(unsigned j=0;j<3;++j)values[i].t[j]+=by[j];}
// The partner's body inside this player's own (copy_overlap.h): how far the drawn body goes down, else 0. Render workers.
std::atomic<bool> inside{false};std::atomic<uint32_t> insideTimes{0};
float OverlapDrop(uintptr_t body){
    static const uintptr_t image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!copy_overlap::Level(level_scripts::Beats().level)){inside.store(false,std::memory_order_relaxed);return 0.f;}
    const uintptr_t own=npc_position_native::NativePlayer(image,[](uintptr_t at,uint32_t* out){return Read(at,out,4);});float a[3],b[3];uint8_t away=1;
    const bool was=inside.load(std::memory_order_relaxed);
    const bool now=own&&own!=body&&Read(own+0x70,a,12)&&Read(body+0x70,b,12)&&Read(own+0x2D9,&away,1)&&copy_overlap::Inside(was,a,b,away!=0);
    if(now!=was&&inside.exchange(now)!=now&&now)insideTimes.fetch_add(1,std::memory_order_relaxed);
    return now?copy_overlap::kDrop:0.f;
}
bool Shaped(const State& s){return s.aim.up>0||s.raise>0||GaitWeight(s)>0||s.pin||s.whole.Any()||feetOn.load(std::memory_order_relaxed)||s.ground.m!=0||s.ground.way.any||(s.ground.steps&&s.ground.at&&GetTickCount()-s.ground.at<kClipMs)||s.fallAt||s.duck>0||std::fabs(s.pitch)>=0.01f||std::fabs(s.lean)>=0.01f;}
}
bool CopyPoseTorso(uintptr_t body,float t[3],float q[4],float head[3],uint32_t& age){
    AcquireSRWLockShared(&placeLock);const auto l=lastDrawn;ReleaseSRWLockShared(&placeLock);
    if(!l.chest||l.body!=body||!bones::Valid(l.torso))return false;for(unsigned i=0;i<3;++i)t[i]=l.torso.t[i];for(unsigned i=0;i<4;++i)q[i]=l.torso.q[i];for(unsigned i=0;i<3;++i)head[i]=l.head[i];age=GetTickCount()-l.at;return true;
}
void CopyPoseItem(uintptr_t body,int bone,float m[16]){
    AcquireSRWLockShared(&lock);auto& s=state;
    thread_local bones::Trs drawn[bones::MaxBones];float root[3]{},yaw=0;bool shaped=false;
    if(!s.refused&&s.body==body&&bone>=0&&unsigned(bone)<s.rig.count&&GetTickCount()-s.at<=kFreshMs&&evaluated_pose::Still(body,s.rig,Word)&&
       Read(s.rig.model,drawn,s.rig.count*sizeof(bones::Trs))&&Read(body+0x70,root,12)&&Read(body+0x174,&yaw,4)){
        const auto before=drawn[bone];if(Shaped(s))Shape(s,drawn);const auto& after=drawn[bone];
        if(bones::Valid(before)&&bones::Valid(after)){
            // The model goes where the weapon bone was drawn: the body is drawn first, then its item is asked for. A body that is not
            // being drawn (behind the camera) has the place worked out from its pose.
            AcquireSRWLockShared(&placeLock);const auto last=lastDrawn;ReleaseSRWLockShared(&placeLock);
            const int side=bone==s.arms[0].weapon?0:bone==s.arms[1].weapon?1:-1;
            if(side>=0&&last.body==body&&GetTickCount()-last.at<kDrawnMs){
                const float out[4]={0,std::sin(yaw*0.5f),0,std::cos(yaw*0.5f)};
                for(unsigned r=0;r<3;++r){const float axis[3]={r==0?1.f:0.f,r==1?1.f:0.f,r==2?1.f:0.f};float a[3],b[3];bones::Rotate(last.weapon[side].q,axis,a);bones::Rotate(out,a,b);for(unsigned j=0;j<3;++j)m[r*4+j]=b[j];}
                float p[3];bones::Rotate(out,last.weapon[side].t,p);for(unsigned j=0;j<3;++j)m[12+j]=p[j]+root[j];
            }else if(Shaped(s))cp::Carry(before,after,root,yaw,m);
            const float back[4]={0,-std::sin(yaw*0.5f),0,std::cos(yaw*0.5f)},at[3]={m[12]-root[0],m[13]-root[1],m[14]-root[2]};float local[3];bones::Rotate(back,at,local);
            const int hand=s.rig.parents[bone];float sum=0;
            if(hand>=0)for(unsigned j=0;j<3;++j){const float d=local[j]-drawn[hand].t[j];sum+=d*d;}
            {Placed p;p.bone=bone;p.at=GetTickCount();for(unsigned j=0;j<3;++j)p.trs.t[j]=local[j];float w[4];QuatOf(m,w);bones::Mul(back,w,p.trs.q);
             AcquireSRWLockExclusive(&placeLock);placedItem=p;const auto d=drawnBone;ReleaseSRWLockExclusive(&placeLock);
             if(s.upright>0.05f&&d.bone==bone&&p.at-d.at<500){float v[2];Difference(p.trs,d.trs,v);Note(4,v);}}
            itemHand.store(std::sqrt(sum),std::memory_order_relaxed);itemQueries.fetch_add(1,std::memory_order_relaxed);
            shaped=true;
        }
    }
    ReleaseSRWLockShared(&lock);
    // The body is about to be drawn beside its place for a moment (a correction, copy_smooth.h): the item with it, shaped above or not.
    if(Read(body+0x70,root,12)){float smooth[3];if(CopySmoothOffset(body,root,smooth))for(unsigned j=0;j<3;++j)m[12+j]+=smooth[j];CopySmoothItem(body,m+12,shaped);}
    m[13]+=OverlapDrop(body);
}
uintptr_t CopyPoseProcess(uintptr_t pose,uintptr_t array,unsigned branch){
    AcquireSRWLockShared(&lock);
    auto& s=state;
    if(s.refused||pose!=s.rig.pose||GetTickCount()-s.at>kFreshMs){
        if(!s.refused&&pose==s.rig.pose){static std::atomic<uint32_t> said{0},times{0};const auto now=GetTickCount();if(now-said.load()>1000&&times.fetch_add(1)<20){said=now;AIMP_INFO("copy pose: stale %u ms, drawn as the clip",now-s.at);}}
        ReleaseSRWLockShared(&lock);return array;}
    auto& out=output[branch&1];bool ok=evaluated_pose::Still(s.body,s.rig,Word)&&Word(array+4)==s.rig.count&&
        Read(Word(array),out.values,s.rig.count*sizeof(bones::Trs));
    if(ok){float gap[4];const bool whole=StandWhole(s,out.values);
        for(unsigned i=0;i<2;++i){cp::Gaps(out.values,s.rig.parents,s.reference,s.arms[i],gap);for(unsigned j=0;j<4;++j)gapClip[i*4+j].store(gap[j],std::memory_order_relaxed);
            const float most=cp::Clamp(gap[0]+gap[1],0,9);if(most>gapPeak[0])gapPeak[0]=most;}
        if(s.pin){AcquireSRWLockExclusive(&steadyLock);if(steadyBody!=s.body){steadyBody=s.body;steady[0]=steady[1]={};}
            // Not with a gun up: raised while crouched, the quick arm was taken for one that alternates, and the gun stayed 8 degrees off for as long as it was up.
            const float lean=s.aim.up>0?0:cp::Hang(out.values,s.rest.hips,s.rest.neck);const auto now=GetTickCount();
            for(unsigned i=0;i<2;++i)steady[i].Step(out.values,s.rig.count,s.rig.parents,s.arms[i],lean,s.hands[i]&&s.upright>0.5f,now);ReleaseSRWLockExclusive(&steadyLock);}
        thread_local bones::Trs clip[bones::MaxBones];memcpy(clip,out.values,s.rig.count*sizeof(bones::Trs));
        {const auto now=GetTickCount();const float k=cp::Clamp(float(now-fingersDrawnAt.exchange(now))/100.f,0,1);
         for(unsigned i=0;i<2;++i){const int way=cp::Carried(s.fingers[i],clip,s.rig.parents);const float want=way<0?(s.hands[i]?1.f:heldFingers[i].load()):float(way),is=heldFingers[i].load();heldFingers[i].store(is+(want-is)*k);}}
        GaitStep(s,clip);if(Shaped(s))Shape(s,out.values);
        LifeOn(s,out.values);thread_local bones::Trs today[bones::MaxBones];const bool tapes=taping.load(std::memory_order_relaxed);
        copy_standin::Place stood;const bool stoodIn=StandIn(s,whole,out.values,stood);alignas(16) float stoodAt[16];if(stoodIn)stood.Matrix(stoodAt);
        if(tapes)memcpy(today,out.values,s.rig.count*sizeof(bones::Trs));DeviceWork(s,out.values,stoodIn?stoodAt:nullptr);
        // The door brace's tool, put away while both hands work, hangs at the belt (copy_work.h ToBelt). No other device: the hacking device lies in the left hand on
        // the right one's bone, 37 cm from it, a keycard and the torch never leave their hand.
        if(s.device.at&&GetTickCount()-s.device.at<kClipMs&&cw::PartOf(s.device.leaf,s.device.grab)==device_steps::Braces&&Config::Get().remoteProps&&cb::Usable(RigOf(s)))beltNow.store(cw::ToBelt(RigOf(s),out.values),std::memory_order_relaxed);
        if(s.suited&&s.helmet.ok){copy_helmet::Keep(s.helmet,out.values,s.rig.count,s.rig.parents);float q[4];helmetDrawn[0].store(copy_helmet::Off(s.helmet,out.values,q)*57.29578f,std::memory_order_relaxed);helmetDrawn[1].store(copy_helmet::Lean(s.helmet,out.values)*57.29578f,std::memory_order_relaxed);}
        if(tapes)TapeNote(s,today,out.values,stoodIn?stoodAt:nullptr);if(stoodIn)copy_standin::Between(stood,RootOf(s),s.rig.count,out.values);PoseNote(s,out.values);
        {Last l;l.at=GetTickCount();l.body=s.body;for(unsigned i=0;i<2;++i)if(s.arms[i].weapon>=0)l.weapon[i]=out.values[s.arms[i].weapon];
         if(CharacterSpawnCopySuited())if(const int chest=Bone(s.rig,kSpine3);chest>=0){l.torso=out.values[chest];l.chest=true;if(s.low.head>=0)for(unsigned j=0;j<3;++j)l.head[j]=out.values[s.low.head].t[j];}
         AcquireSRWLockExclusive(&placeLock);lastDrawn=l;ReleaseSRWLockExclusive(&placeLock);}
        const auto &l=s.arms[0],&g=s.arms[1];
        if(s.upright>0.95f&&!s.leftHolds&&l.Whole()&&g.Whole()&&s.reach[0]>0.95f&&cp::Hang(clip,s.rest.hips,s.rest.neck)<0.01f){
            const auto hold=bones::Relative(clip[g.hand],clip[l.hand]);if(bones::Valid(hold)&&cp::Length(hold.t)<0.2f){AcquireSRWLockExclusive(&placeLock);seenHold=hold;seenHold.s[0]=1;seenHoldBody=s.body;ReleaseSRWLockExclusive(&placeLock);}}
        if(s.upright>0.05f&&l.Whole()&&g.Whole()&&g.weapon>=0){float v[2];
            const auto two=bones::Relative(out.values[g.hand],out.values[l.hand]);v[0]=cp::Length(two.t);v[1]=2*std::acos(cp::Clamp(std::fabs(two.q[3]),0,1))*57.29578f;Note(0,v);
            cp::Parted(out.values[g.hand],out.values[g.weapon],clip[g.hand],clip[g.weapon],v);Note(2,v);gripSamples.fetch_add(1);
            AcquireSRWLockExclusive(&placeLock);const auto p=placedItem;const int at=p.bone==l.weapon?l.weapon:g.weapon;drawnBone.trs=out.values[at];drawnBone.bone=at;drawnBone.at=GetTickCount();ReleaseSRWLockExclusive(&placeLock);
            if(p.bone==at&&GetTickCount()-p.at<500){Difference(p.trs,out.values[at],v);Note(6,v);}}
        if(s.item&&g.weapon>=0)AimNote(s,out.values);
        if(dumpWanted.exchange(0)){DumpBody("copy",s.body);DumpRig("copy",s.rig,s.reference,clip,out.values);}
        for(unsigned i=0;i<2;++i){cp::Gaps(out.values,s.rig.parents,s.reference,s.arms[i],gap);for(unsigned j=0;j<4;++j)gapDrawn[i*4+j].store(gap[j],std::memory_order_relaxed);
            const float most=cp::Clamp(gap[0]+gap[1],0,9);if(most>gapPeak[1])gapPeak[1]=most;}
        if(s.low.Whole(s.limbs)){const auto& h=out.values[s.low.head];stands[0]=h.t[1];stands[1]=h.t[2];float floor=9;for(unsigned i=unsigned(s.low.hips);i<s.rig.count;++i)if(out.values[i].t[1]<floor)floor=out.values[i].t[1];stands[2]=floor;}
        const int seen[3]={s.arms[0].hand,s.arms[1].hand,s.rest.foot[0]};for(unsigned i=0;i<3;++i)if(seen[i]>=0)for(unsigned j=0;j<3;++j)place[i*3+j].store(out.values[seen[i]].t[j],std::memory_order_relaxed);
        for(const auto& p:s.pivots)if(p.bone>=0&&!bones::Valid(out.values[p.bone]))ok=false;
        for(const auto& a:s.arms)if(a.Whole()&&!bones::Valid(out.values[a.hand]))ok=false;}
    if(ok){float by[3];AcquireSRWLockShared(&placeLock);const int held=placedItem.bone;ReleaseSRWLockShared(&placeLock);      // the bone the item was asked for last
        if(CopySmoothDraw(s.body,by,held>=0&&unsigned(held)<s.rig.count?out.values[held].t:nullptr,held,s.arms[s.leftHolds?0:1].weapon))Shift(s,out.values,by);
        if(const float drop=OverlapDrop(s.body);drop!=0){const float down[3]={0,drop,0};Shift(s,out.values,down);}}
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(ok?&s.drawn:&s.rejected));
    if(ok){out.array[0]=uint32_t(reinterpret_cast<uintptr_t>(out.values));out.array[1]=s.rig.count;out.array[2]=s.rig.count|0x80000000u;array=reinterpret_cast<uintptr_t>(out.array);}
    ReleaseSRWLockShared(&lock);return array;
}
bool CopyPoseOwnHands(uintptr_t base,uintptr_t own,float hands[6]){
    static SRWLOCK rigLock=SRWLOCK_INIT;static evaluated_pose::Rig r;static uintptr_t rigBody=0;static int bone[2]{-1,-1};
    if(!base||!own)return false;
    AcquireSRWLockExclusive(&rigLock);bool ok=rigBody==own&&evaluated_pose::Still(own,r,Word);
    if(!ok){rigBody=0;bone[0]=bone[1]=-1;
        if(evaluated_pose::Read(base,own,r,Word,Read)){rigBody=own;for(unsigned i=0;i<2;++i)bone[i]=Bone(r,kHand[i]);ok=true;}}
    bones::Trs h[2];ok=ok&&bone[0]>=0&&bone[1]>=0&&Read(r.model+bone[0]*sizeof(bones::Trs),&h[0],sizeof(bones::Trs))&&Read(r.model+bone[1]*sizeof(bones::Trs),&h[1],sizeof(bones::Trs));
    ReleaseSRWLockExclusive(&rigLock);
    if(!ok||!bones::Valid(h[0])||!bones::Valid(h[1]))return false;
    for(unsigned i=0;i<2;++i)for(unsigned j=0;j<3;++j){const float v=h[i].t[j];if(!std::isfinite(v)||std::fabs(v)>4.f)return false;hands[i*3+j]=v;}
    return true;
}
void CopyPoseOwnerHands(uintptr_t body,const float* hands,uint32_t now){
    if(!hands)return;bool known=false;for(unsigned i=0;i<6;++i)known=known||hands[i]!=0;if(!known)return;
    AcquireSRWLockExclusive(&lock);auto& s=state;
    if(!s.refused&&s.body==body){if(!s.goalAt||now-s.goalAt>=kGoalMs)++s.goalUses;for(unsigned i=0;i<6;++i)s.goal[i]=hands[i];s.goalAt=now?now:1;}
    ReleaseSRWLockExclusive(&lock);
}
void CopyBodyClip(uintptr_t body,uint32_t leaf,uint32_t grab,float time,float length,uint32_t now){
    if(!body||!std::isfinite(time)||!std::isfinite(length))return;const auto* use=cb::UseOf(leaf);
    AcquireSRWLockExclusive(&lock);if(state.body==body){auto& d=state.device;d.leaf=leaf;d.grab=grab;d.time=time;d.length=length;d.at=now?now:1;}auto& b=state.whole;if(use&&state.body==body&&(use->mode==cb::Mode::Stance?BodyOn(bp::Panels)||FeetOn():use->mode==cb::Mode::Press&&FeetOn()&&!WorkHas(leaf,grab))){state.ground.at=now?now:1;state.ground.steps=true;state.ground.whole=use->mode==cb::Mode::Stance&&BodyOn(bp::Panels);}
    if(use&&state.body==body&&use->body==cb::VentIn)state.ground.climbAt=BodyOn(bp::Vents)&&time<0.5f?now?now:1:0;
    if(BodyOn()&&!state.refused&&state.body==body){b.lastLeaf=leaf;b.lastLength=length;
        if(!use||!BodyOn(PartOf(*use))||!cb::Fits(*use,length)){if(use&&BodyOn(PartOf(*use)))++b.refused;}
        else if(const auto* lib=BodyClips();lib&&b.usable&&cb::Has(*lib,*use)){if(b.play.Tell(use,time,now,kClipMs))++b.uses;}}
    ReleaseSRWLockExclusive(&lock);
}
void CopyBodySearch(uintptr_t body,bool open,bool emptied,uint32_t now){
    if(!body||!BodyOn(bp::Cupboards))return;float root[3]{};if(!Read(body+0x70,root,12))return;
    AcquireSRWLockExclusive(&lock);auto& b=state.whole;
    if(!state.refused&&state.body==body&&b.usable){const auto* lib=BodyClips();const auto clip=cb::SearchOf(b.look,b.crouched);
        if(!open)b.search.End(now,emptied);else if(lib&&cb::Has(*lib,clip)){b.search.Begin(clip,root,now);++b.searches;}}
    ReleaseSRWLockExclusive(&lock);
}
CopyFootPlants CopyPoseFootPlants(){
    AcquireSRWLockShared(&fallsLock);auto out=falls.out;ReleaseSRWLockShared(&fallsLock);
    if(LifeParts()&cl::Turn){AcquireSRWLockShared(&lifeLock);if(life.body==out.body)for(unsigned i=0;i<2;++i)out.turns[i]=life.feet.foot[i].steps;ReleaseSRWLockShared(&lifeLock);}
    return out;
}
void CopyGaitForce(int on){
    if(on!=2){gaitForced.store(on,std::memory_order_relaxed);return;}
    static GaitRow rows[2048];AcquireSRWLockShared(&gaitLock);memcpy(rows,gaitRows,sizeof(rows));const unsigned count=gaitRowCount;ReleaseSRWLockShared(&gaitLock);
    FILE* f=nullptr;if(fopen_s(&f,(std::string(twin::ModuleDirectory())+"\\aimp-agent\\gait-log.csv").c_str(),"w")||!f)return;fprintf(f,"t,x,z,yaw,lx,ly,lz,rx,ry,rz,allowed,speed,phase,rate,own,x1,x2,mean\n");
    for(unsigned i=count>2048?count-2048:0;i<count;++i){const auto& r=rows[i%2048];fprintf(f,"%.4f",r.at/1000);for(const float v:r.in)fprintf(f,",%.4f",v);for(const float v:r.out)fprintf(f,",%.4f",v);fprintf(f,"\n");}
    fclose(f);}
void CopyWorkForce(int on){workForced.store(on,std::memory_order_relaxed);}
bool CopyWorkKnows(uint32_t leaf){return leaf&&(copy_work::PartOf(leaf,0)&(device_steps::Handwork|device_steps::Suit))!=0;}
void CopyFeetForce(int on){feetForced.store(on,std::memory_order_relaxed);}
void CopyPoseTape(bool on){
    AcquireSRWLockShared(&lock);const auto s=state;ReleaseSRWLockShared(&lock);if(s.refused||!s.rig.count)return;AcquireSRWLockExclusive(&tapeLock);
    if(on)tape.Begin(s.rig.count);else{const bool ok=tape.Write(std::string(twin::ModuleDirectory())+"\\aimp-agent\\pose-tape.bin",RigOf(s),s.rig.hashes);AIMP_INFO("copy tape: %u frames of %u bones %s",tape.count,tape.bones,ok?"written":"not written");}
    ReleaseSRWLockExclusive(&tapeLock);taping.store(on,std::memory_order_relaxed);
}
void CopyPoseLog(){
    static PoseRow rows[1024];AcquireSRWLockShared(&poseRowLock);memcpy(rows,poseRows,sizeof rows);const unsigned count=poseRowCount;ReleaseSRWLockShared(&poseRowLock);
    FILE* f=nullptr;if(fopen_s(&f,(std::string(twin::ModuleDirectory())+"\\aimp-agent\\pose-log.csv").c_str(),"w")||!f)return;fprintf(f,"t,leaf,time,weight,hx,hy,hz,lx,ly,lz,rx,ry,rz,px,py,pz,ax,ay,az,bx,by,bz,dx,dy,dz,dyaw,desk,goal\n");
    for(unsigned i=count>1024?count-1024:0;i<count;++i){const auto& r=rows[i%1024];fprintf(f,"%.4f,%08X,%.3f,%.3f",r.at/1000,r.leaf,r.time,r.weight);for(const float v:r.v)fprintf(f,",%.4f",v);for(const float v:r.desk)fprintf(f,",%.4f",v);fprintf(f,",%.2f\n",r.goal);}
    fclose(f);}
void CopyAimForce(int on){aimForced.store(on,std::memory_order_relaxed);}
void CopyLifeForce(int parts){lifeForced.store(parts,std::memory_order_relaxed);}
void CopyBodyForce(int mode){bodyForced.store(mode,std::memory_order_relaxed);}
void CopyPoseGripReset(){for(auto& v:gripPeak)v.store(0);gripSamples.store(0);}
void CopyPoseDump(uintptr_t base,uintptr_t own){
    dumpWanted.store(1);static evaluated_pose::Rig r;static bones::Trs reference[bones::MaxBones],clip[bones::MaxBones];
    if(evaluated_pose::Read(base,own,r,Word,Read)&&Read(r.reference,reference,r.count*sizeof(bones::Trs))&&Read(r.model,clip,r.count*sizeof(bones::Trs))){DumpBody("own",own);DumpRig("own",r,reference,clip,clip);}
}
std::string CopyPoseJson(){
    AcquireSRWLockShared(&lock);const auto s=state;ReleaseSRWLockShared(&lock);char out[1700];
    std::snprintf(out,sizeof(out),"{\"bound\":%u,\"pivots\":%u,\"reason\":\"%s\",\"pitch\":%.3f,\"lean\":%.3f,\"drawn\":%u,\"rejected\":%u,\"bones\":%u,\"falls\":%u,\"falling\":%s,\"spin\":%.2f,\"ground\":%.3f,\"item\":{\"queries\":%u,\"handM\":%.3f},"
        "\"arms\":{\"pin\":%s,\"hands\":[%u,%u],\"reach\":[%.2f,%.2f],\"clip\":[%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f],\"drawn\":[%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f],\"peakClip\":%.3f,\"peakDrawn\":%.3f,\"place\":[%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f]},"
        "\"duck\":{\"m\":%.3f,\"headUp\":%.3f,\"headAhead\":%.3f,\"lowest\":%.3f},\"fingers\":[%u,%u,%.2f,%.2f],\"steadied\":[%u,%u],\"kept\":%u,\"ownerHands\":{\"uses\":%u,\"weight\":%.2f},\"grip\":{\"samples\":%u,\"now\":[%.3f,%.1f,%.3f,%.1f,%.3f,%.1f,%.3f,%.1f],\"peak\":[%.3f,%.1f,%.3f,%.1f,%.3f,%.1f,%.3f,%.1f]}}",
        s.bound,s.pivotCount,s.reason,s.pitch,s.lean,s.drawn,s.rejected,s.refused?0u:s.rig.count,s.falls,s.fallAt?"true":"false",s.spin,s.ground.m,itemQueries.load(),itemHand.load(),
        s.pin?"true":"false",unsigned(s.hands[0]),unsigned(s.hands[1]),s.reach[0],s.reach[1],gapClip[0].load(),gapClip[1].load(),gapClip[2].load(),gapClip[3].load(),gapClip[4].load(),gapClip[5].load(),gapClip[6].load(),gapClip[7].load(),
        gapDrawn[0].load(),gapDrawn[1].load(),gapDrawn[2].load(),gapDrawn[3].load(),gapDrawn[4].load(),gapDrawn[5].load(),gapDrawn[6].load(),gapDrawn[7].load(),gapPeak[0].load(),gapPeak[1].load(),
        place[0].load(),place[1].load(),place[2].load(),place[3].load(),place[4].load(),place[5].load(),place[6].load(),place[7].load(),place[8].load(),s.duck,stands[0].load(),stands[1].load(),stands[2].load(),s.fingers[0].count,s.fingers[1].count,heldFingers[0].load(),heldFingers[1].load(),steady[0].held,steady[1].held,s.kept,s.goalUses,s.goalWeight,gripSamples.load(),
        grip[0].load(),grip[1].load(),grip[2].load(),grip[3].load(),grip[4].load(),grip[5].load(),grip[6].load(),grip[7].load(),
        gripPeak[0].load(),gripPeak[1].load(),gripPeak[2].load(),gripPeak[3].load(),gripPeak[4].load(),gripPeak[5].load(),gripPeak[6].load(),gripPeak[7].load());
    const auto& w=s.whole;const auto& p=w.play.slot[w.play.now];char more[640];
    std::snprintf(more,sizeof(more),",\"body\":{\"enabled\":%s,\"fits\":%s,\"leaf\":\"%08X\",\"mode\":%u,\"time\":%.2f,\"weight\":%.2f,\"uses\":%u,\"refused\":%u,\"lastLeaf\":\"%08X\",\"lastLength\":%.3f,"
        "\"crawl\":{\"weight\":%.2f,\"phase\":%.2f,\"speed\":%.2f},\"leave\":{\"uses\":%u,\"time\":%.2f,\"weight\":%.2f,\"lift\":%.2f},\"drop\":{\"uses\":%u,\"time\":%.2f,\"weight\":%.2f,\"m\":%.2f},\"search\":{\"count\":%u,\"clip\":%u,\"weight\":%.2f},\"cost\":{\"us\":%.1f,\"mostUs\":%u,\"poses\":%u},\"clips\":",BodyOn()?"true":"false",w.usable?"true":"false",p.use?p.use->leaf:0u,
        p.use?unsigned(p.use->mode):0u,p.time,p.weight,w.uses,w.refused,w.lastLeaf,w.lastLength,w.crawl.weight,w.crawl.phase,w.crawl.speed,w.leave.uses,w.leave.time,w.leave.weight,w.leave.lift,w.drop.uses,w.drop.time,w.drop.weight,w.drop.level-w.drop.floor,w.searches,unsigned(w.search.clip),w.search.weight,float(bodyUs.load())/16.f,bodyMostUs.load(),bodyPoses.load());
    std::string text=out;if(!text.empty()&&text.back()=='}'){text.pop_back();text+=more;text+=BodyClipsJson();
        const auto falls_=CopyPoseFootPlants();AcquireSRWLockShared(&lifeLock);const auto l=life;ReleaseSRWLockShared(&lifeLock);
        std::snprintf(more,sizeof(more),"},\"life\":{\"parts\":%u,\"frames\":%u,\"weight\":%.2f,\"stands\":%s,\"sway\":%.2f,\"swayClip\":%s,\"rise\":%.4f,\"ahead\":%.4f,\"side\":%.4f,\"feet\":[%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f],\"plants\":[%u,%u],\"turns\":[%u,%u],\"us\":%.1f}}",
            LifeParts(),l.frames,l.feet.weight,l.feet.stands?"true":"false",l.lean.sway,swaying.ok?"true":"false",l.lean.rise,l.lean.ahead,l.lean.side,l.shift[0].x,l.shift[0].z,l.shift[0].lift,l.shift[0].yaw,l.shift[1].x,l.shift[1].z,l.shift[1].lift,l.shift[1].yaw,
            falls_.count[0],falls_.count[1],falls_.turns[0],falls_.turns[1],float(lifeUs.load())/16.f);text+=more;
        // slide: metres a standing foot went over the ground and in how many steps: the engine's feet, then the drawn ones (counted while something of it is on)
        AcquireSRWLockShared(&fallsLock);const float slid=falls.slidM;const uint32_t steps=falls.steps;ReleaseSRWLockShared(&fallsLock);AcquireSRWLockShared(&gaitLock);const auto g=going;ReleaseSRWLockShared(&gaitLock);if(!text.empty())text.pop_back();
        std::snprintf(more,sizeof(more),",\"gait\":{\"enabled\":%s,\"ready\":%s,\"weight\":%.2f,\"arms\":%.2f,\"speed\":%.2f,\"degrees\":%.0f,\"phase\":%.2f,\"rate\":%.2f,\"step\":%.2f,\"us\":%.1f,\"slide\":[%.3f,%u,%.3f,%u]}}",
            GaitOn()?"true":"false",gaits.ready?"true":"false",g.now.weight,g.now.arms,g.now.speed,g.now.dir*57.29578f,g.now.rhythm.phase,g.now.rhythm.rate,g.scale,g.us,slid,steps,l.slidM,l.steps);text+=more;
        AcquireSRWLockShared(&workLock);const auto k=work.now;const bool flat=work.flat.ok;ReleaseSRWLockShared(&workLock);if(!text.empty())text.pop_back();
        std::snprintf(more,sizeof(more),",\"work\":{\"enabled\":%s,\"parts\":%u,\"grab\":\"%08X\",\"known\":%s,\"on\":%s,\"weight\":%.2f,\"uses\":%u,\"steps\":%u,\"lead\":%d,\"hips\":%.2f,\"rest\":[%u,%u],\"us\":%.1f,\"mostUs\":%u,\"belt\":%.2f,\"standsIn\":%s,\"stoodIn\":%u}}",WorkWanted()?"true":"false",WorkParts(),s.device.grab,flat?"true":"false",k.on?"true":"false",k.w,k.uses,k.steps,k.lead,k.hips[1].x-k.floor,unsigned(k.arm[0].rest),unsigned(k.arm[1].rest),float(workUs.load())/16.f,workMostUs.load(),beltNow.load(),standOn.load()?"true":"false",standing.now.times);text+=more;if(!text.empty())text.pop_back();
        float yaw=0;if(s.body)Read(s.body+0x174,&yaw,4);if(!std::isfinite(yaw))yaw=0;      // degrees; yaw: the body's heading in the world, radians
        std::snprintf(more,sizeof(more),",\"aim\":{\"enabled\":%s,\"weight\":%.2f,\"look\":[%.1f,%.1f],\"barrel\":[%.1f,%.1f],\"item\":[%.1f,%.1f],\"face\":%.1f,\"second\":[%.1f,%.1f],\"yaw\":%.4f},\"helmet\":[%.1f,%.1f]}",AimOn()?"true":"false",s.aim.Weight(),s.aim.pitch*57.29578f,s.aim.yaw*57.29578f,
            aimDrawn[0].load(),aimDrawn[1].load(),aimDrawn[2].load(),aimDrawn[3].load(),aimDrawn[4].load(),aimDrawn[5].load(),aimDrawn[6].load(),yaw,s.suited?helmetDrawn[0].load():0.f,s.suited?helmetDrawn[1].load():0.f);text+=more;}
    return text;
}
}