#include "game/copy_drive.h"
#include "game/copy_drive_policy.h"
#include "game/copy_hands.h"
#include "game/native_motion_clock.h"
#include "core/config.h"
#include "core/log.h"
#include "core/twin_fault.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <sstream>

namespace aimp {
namespace {
namespace cd=copy_drive;
constexpr uint32_t kPermitMs=250;       // a step this long after the permission (5 fps) is not driven by it
constexpr uint32_t kHoldsMs=120;
SRWLOCK lock=SRWLOCK_INIT;              // never held across a native call or another lock
struct State {
    cd::Owner owner;cd::Blocked blocked;cd::FineClock clock;cd::Frames frames;cd::Legs legs;
    full_player_remote::Trail way;cd::Return back;cd::Froze froze;
    uintptr_t body=0,wrapper=0;uint32_t lease=0,permitAt=0,carriedAt=0;bool permit=false;
    float meant=0;                      // metres the drive meant to go since the last permission
    double lastQpc=0;
    CopyDriveSnapshot row;
    struct Action {uint32_t rva=0,mode=0,calls=0;} actions[12]{};
} state;
std::atomic<uintptr_t> wrapperNow{0};   // the hook runs for every body: a cheap look first
std::atomic<uint32_t> droveAt{0};
std::atomic<bool> farOff{false};
std::atomic<int> asked[3]{{-1},{-1},{-1}};   // twin: position, delay, ahead
std::atomic<bool> freezeCatch{true};         // twin: twin-copy-drive:freeze:<0|1>:0
constexpr const char* kModes[3]={"input","position","replace"};
int Mode(){const int a=asked[0].load();if(a>=0)return a;const auto& m=Config::Get().copyDrive;return m==kModes[1]?1:0;}
// 40 ms on purpose: 20 shows the partner 10 to 15 ms earlier and rougher (over 100 ms each way: the largest jump of a frame worse in 17 pairs of 23, the
// speed less even in 16 of 22; 0 worse again; copy_drive).
int Delay(){const int a=asked[1].load();return a<0?Config::Get().copyDriveDelayMs:a;}
int Ahead(){const int a=asked[2].load();return a<0?Config::Get().copyDriveAheadMs:a;}
bool Read(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Write(uintptr_t at,const void* in,size_t n){if(!at)return false;__try{std::memcpy(reinterpret_cast<void*>(at),in,n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v,4);return v;}
double QpcMs(){static LARGE_INTEGER second{};if(!second.QuadPart)QueryPerformanceFrequency(&second);LARGE_INTEGER n;QueryPerformanceCounter(&n);
    return double(n.QuadPart)*1000.0/double(second.QuadPart);}
struct Guard {Guard(){AcquireSRWLockExclusive(&lock);}~Guard(){ReleaseSRWLockExclusive(&lock);}};
}
CopyDrivePermit::~CopyDrivePermit(){if(!granted_){Guard g;state.permit=false;++state.row.denied;}}
void CopyDrivePermit::Grant(uintptr_t body,uintptr_t wrapper,uint32_t lease,const float root[3],const full_player_remote::Trail& way,const full_player_input::Frame& owner){
    using full_player_input::Frame;using full_player_input::TraversalCue;
    // Its owner leans, crawls through a vent or is moved by an animation the level plays on it: no walk to follow.
    if(owner.peek&(Frame::kLeans|Frame::kInVent)||owner.traversal.kind==TraversalCue::World)return;
    const uint32_t now=GetTickCount();
    Guard g;
    if(state.body!=body||state.wrapper!=wrapper||state.lease!=lease){state.blocked={};state.froze={};state.meant=0;state.lastQpc=0;}
    state.body=body;state.wrapper=wrapper;state.lease=lease;state.way=way;state.permitAt=now;
    const auto& o=state.owner;const bool still=o.count&&!o.Back(0).pushes&&full_player_remote::Flat(root,o.Back(0).at)<cd::kFarM;
    const bool stuck=state.blocked.Step(root,state.meant,now,still);state.meant=0;
    state.row.blocked=state.blocked.times;state.permit=!stuck;if(!stuck)++state.row.permits;
    granted_=true;wrapperNow=wrapper;
}
void CopyDriveSample(uint32_t lease,const float root[3],uint32_t capturedMs,const full_player_input::Frame& owner,bool jumped){
    Guard g;state.owner.Add(lease,root,capturedMs,owner.enabled&&owner.magnitude>.05f,jumped);
}
bool CopyDriveVelocity(uintptr_t base,uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt,float out[4]){
    if(!wrapper||wrapper!=wrapperNow.load(std::memory_order_relaxed)||caller!=base+0x3FFB7C)return false;
    float in[4]{};if(!Read(reinterpret_cast<uintptr_t>(velocity),in,16))return false;
    for(float v:in)if(!std::isfinite(v))return false;
    if(twin::Has(twin::Fault::CopyStill)){std::memcpy(out,in,16);out[0]=out[2]=0;return true;}
    const uint32_t now=GetTickCount();const double qpc=QpcMs();
    const int form=Mode();
    Guard g;auto& s=state;auto& r=s.row;
    if(s.wrapper!=wrapper)return false;
    ++r.calls;r.thread=GetCurrentThreadId();std::memcpy(r.in,in,12);r.dt=dt;r.wallMs=s.lastQpc?float(qpc-s.lastQpc):0;s.lastQpc=qpc;r.drove=false;s.frames.Step(r.wallMs);s.froze.Frame(r.wallMs,now);
    r.out[0]=in[0];r.out[1]=in[2];
    // The body may have been taken by something since the permission (a grab, an animation, death): asked again now.
    const uintptr_t body=s.body;float root[3]{};
    r.mode=Word(body+0x2CF0);const uint32_t action=Word(body+0x36C),kind=action?Word(action):0;r.action=kind?kind-uint32_t(base):0;
    for(auto& a:s.actions)if(!a.calls||(a.rva==r.action&&a.mode==r.mode)){a.rva=r.action;a.mode=r.mode;++a.calls;break;}
    const bool free=Word(body)==base+0xEF5D80&&(Word(body+0x33C)&0xFFFF)&&!copy_hands::Held(uint32_t(base),uint32_t(body),Word,Config::Get().copyFollowsBusy)&&r.mode!=5&&r.mode!=9&&
        !Word(body+0x3570)&&Read(body+0x70,root,12);
    float capsule[3]{};r.capsuleM=Read(Word(wrapper+0x10)+0x120,capsule,12)&&Read(body+0x70,root,12)?full_player_remote::Distance(root,capsule):-1.f;
    uint32_t ms=0;float part=0;s.clock.Step(now,qpc,ms,part);
    const uint32_t delay=uint32_t((std::min)((std::max)(Delay(),0),300));
    float at[3]{},speed[2]{},v[2]{};
    const uint32_t ahead=uint32_t((std::min)((std::max)(Ahead(),0),200));
    float sinks=0;
    if(cd::Carries(Config::Get().copyCarry,r.action)&&Word(body)==base+0xEF5D80&&(Word(body+0x33C)&0xFFFF)&&Read(body+0x70,root,12)&&s.owner.lease==s.lease&&s.owner.Sinks(sinks)&&
       s.owner.At(ms-delay,part,ahead,at,speed)&&cd::Carry(root,at,sinks,uint32_t((std::max)(int32_t(ms-s.owner.Back(0).ms),int32_t(0))),dt,out)){
        out[3]=in[3];Write(action+0x98,&root[1],4);r.drove=true;++r.carries;r.out[0]=out[0];r.out[1]=out[2];
        if(uint32_t(now-s.carriedAt)>1000)AIMP_INFO("copy drive: the partner's body lost its floor while its owner is carried or stands (%.1f m/s down): it goes with its owner",sinks);
        s.carriedAt=now;return true;}
    const bool known=s.owner.lease==s.lease&&s.owner.At(ms-delay,part,ahead,at,speed);
    r.target[0]=at[0];r.target[1]=at[2];
    if(!form||!s.permit||uint32_t(now-s.permitAt)>kPermitMs||!free||!known||!std::isfinite(dt)||dt<=0||dt>.1f)return false;
    const float world=s.frames.mean>0?dt*1000.f/s.frames.mean:1.f,legs[2]={in[0]*world,in[2]*world};      // the engine's speed in the world's seconds
    if(form==2)s.legs.Reset();
    const bool leaps=freezeCatch.load()&&s.froze.Step(root,at,s.way,ms-s.owner.Back(0).ms,s.frames.mean,now,v);
    if(leaps){s.legs.Reset();++r.leaps;}
    else if(!(form==2?cd::Velocity(root,at,speed,s.way,v):s.legs.Step(root,at,speed,s.way,legs,v,s.owner.Newest(ms-delay,ahead)))){++r.refused;return false;}
    NativeMotionClock interval;interval.intervalValid=s.frames.mean>0;interval.exactMs=s.frames.mean;interval.presentationElapsedMs=uint32_t(s.frames.mean+.5f);
    if(!NativeMotionClockVelocity(base,Read,dt,in[1],v[0],v[1],interval)){++r.refused;return false;}
    std::memcpy(out,in,16);out[0]=v[0];out[2]=v[1];r.out[0]=v[0];r.out[1]=v[1];r.drove=true;++r.drives;
    if(!leaps)s.meant+=std::sqrt(v[0]*v[0]+v[1]*v[1])*dt;droveAt=now?now:1;farOff=full_player_remote::Flat(root,at)>(farOff.load()?cd::kBackM:cd::kFarM);
    return true;
}
bool CopyDriveHolds(uint32_t now){const uint32_t at=droveAt.load();return at&&!farOff.load()&&uint32_t(now-at)<=kHoldsMs;}
bool CopyDriveWalks(float& lateral,float& forward,float& magnitude,float heading,const full_player_remote::Trail& way,const float copy[3],uint32_t now){
    const uint32_t at=droveAt.load();
    return at&&uint32_t(now-at)<=kHoldsMs&&farOff.load()&&cd::Walks(lateral,forward,magnitude,heading,way,copy);
}
bool CopyDriveReturns(bool late,float left,uint32_t now){
    if(!Mode())return false;
    Guard g;const bool owns=state.back.Owns(late,left,now)&&!state.blocked.off;if(owns)++state.row.returning;return owns;
}
const char* CopyDriveCommand(const char* text){
    char mode[16]{};int delay=0,ahead=0;if(sscanf_s(text,"%15[a-z]:%d:%d",mode,unsigned(sizeof mode),&delay,&ahead)!=3)return "copy_drive_bad_command";
    if(!std::strcmp(mode,"freeze")){freezeCatch=delay!=0;return "copy_drive_set";}
    int form=-1;for(int i=0;i<3;++i)if(!std::strcmp(mode,kModes[i]))form=i;if(form<0)return "copy_drive_bad_command";
    asked[0]=form;asked[1]=delay;asked[2]=ahead;return "copy_drive_set";
}
CopyDriveSnapshot CopyDriveRead(){AcquireSRWLockShared(&lock);auto r=state.row;r.delayMs=uint32_t((std::max)(Delay(),0));ReleaseSRWLockShared(&lock);return r;}
std::string CopyDriveJson(){
    AcquireSRWLockShared(&lock);const auto r=state.row;State::Action actions[12];std::memcpy(actions,state.actions,sizeof actions);ReleaseSRWLockShared(&lock);
    std::ostringstream o;
    o<<"{\"mode\":\""<<kModes[Mode()]<<"\",\"delayMs\":"<<Delay()<<",\"aheadMs\":"<<Ahead()<<",\"calls\":"<<r.calls<<",\"drives\":"<<r.drives<<",\"permits\":"<<r.permits<<",\"denied\":"<<r.denied<<",\"refused\":"<<r.refused
     <<",\"returning\":"<<r.returning<<",\"leaps\":"<<r.leaps<<",\"carries\":"<<r.carries<<",\"blocked\":"<<r.blocked<<",\"thread\":"<<r.thread<<",\"dt\":"<<r.dt<<",\"wallMs\":"<<r.wallMs<<",\"in\":["<<r.in[0]<<","<<r.in[1]<<","<<r.in[2]<<"],\"out\":["<<r.out[0]<<","<<r.out[1]
     <<"],\"actions\":[";
    bool first=true;for(const auto& a:actions)if(a.calls){char t[64];_snprintf_s(t,sizeof t,_TRUNCATE,"%s[\"%06X\",%u,%u]",first?"":",",a.rva,a.mode,a.calls);o<<t;first=false;}
    o<<"]}";return o.str();
}
}
