// The partner's body as drawn, eased over a correction (copy_smooth.h).
#include "game/copy_smooth.h"
#include "game/copy_smooth_policy.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>

namespace aimp {
namespace {
namespace cs=copy_smooth;
SRWLOCK lock=SRWLOCK_INIT;
struct Guard {Guard(){AcquireSRWLockExclusive(&lock);}~Guard(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
double Ms(){static const double f=[]{LARGE_INTEGER v;QueryPerformanceFrequency(&v);return 1000.0/double(v.QuadPart);}();LARGE_INTEGER v;QueryPerformanceCounter(&v);return double(v.QuadPart)*f;}
constexpr uintptr_t kRay=0x3EBAB0;constexpr uint32_t kRayFilter=0xA;          // spectate.cpp: closest Havok ray hit, the line-of-sight filter
constexpr uint32_t kMatrix=0x400;             // body: the drawn object's world matrix (animator 3F0 + 10), rows: axes, place
constexpr double kPendingMs=200,kDrawnMs=200; // a reset not seen in a drawn frame by then; a body drawn this long ago has no "before"
constexpr float kNearRootM=1.f,kMovedM=1.f,kLostM=8.f;
bool rayChecked=false,rayGood=false;uintptr_t image=0;
bool RayClear(const float a[3],const float b[3],float height){
    alignas(16) float from[4]={a[0],a[1]+height,a[2],0},to[4]={b[0],b[1]+height,b[2],0},normal[4]{};float fraction=1;
    using Fn=bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t);
    __try{return !reinterpret_cast<Fn>(image+kRay)(from,to,&fraction,normal,kRayFilter);}__except(EXCEPTION_EXECUTE_HANDLER){rayGood=false;return false;}
}
bool Clear(const float a[3],const float b[3]){
    if(!rayChecked){rayChecked=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const uint8_t want[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D};uint8_t got[8]{};uint32_t world=0;
        rayGood=Copy(image+kRay,got,8)&&!memcmp(got,want,8)&&Copy(image+kRay+8,&world,4)&&world==image+0x130791C;
        if(!rayGood)AIMP_WARN("copy smooth: the ray (3EBAB0) is not as expected; corrections are drawn as they are");}
    return rayGood&&RayClear(a,b,.5f)&&RayClear(a,b,1.2f);
}
struct Frame {float ms=0,body[3]{},drawn[3]{},item=-1,itemMs=0,itemOwn=-1;uint8_t mark=0;int bone=-1;};   // mark: 1 a reset came into the picture, 2 eased, 4 the item hangs on another bone than the holding hand's, 8 it was put there without the drawn pose's bends
struct State {
    uintptr_t body=0;cs::Ease ease;
    bool pending=false;cs::Path path;float from[3]{},to[3]{};double pendingAt=0;
    float root[3]{},drawn[3]{},offset[3]{},speed=0;double at=0;bool any=false;
    uint32_t verdicts[unsigned(cs::Verdict::Count)]{},eased=0,missed=0,stopped=0,odd=0,frames=0;
    float peakBody=0,peakDrawn=0,longestM=0;const char* last="none";
} s;
// Twin only: every drawn frame, for the scenario's own arithmetic.
constexpr unsigned kFrames=2048;Frame* ring=nullptr;unsigned ringCount=0;double ringFrom=0;
float item[3]{},hand0[3]{},itemOff=0;double itemAt=0;bool itemShaped=false;int hand0Bone=-1;int lever=-1;std::atomic<bool> aimToo{false};                                            // lever: twin only, 0/1 instead of the setting
bool On(){return lever<0?Config::Get().remoteSmooth:lever!=0;}
}
void CopySmoothPlaced(uintptr_t body,const float from[3],const float to[3],const full_player_remote::Trail& way,bool first,bool relocated,const uint8_t* actions){
    float drawn[3]{};bool known=false;
    {Guard g;known=s.any&&s.body==body&&Ms()-s.at<kDrawnMs;for(unsigned k=0;k<3;++k)drawn[k]=from[k]+(known?s.offset[k]:0);}
    static thread_local cs::Path path;
    const bool on=On();
    const auto verdict=!on||!known?cs::Verdict::Unknown:actions&&!aimToo&&cs::Aims(actions)?cs::Verdict::Aims:cs::Plan(drawn,to,way,first,relocated,Clear,path);
    Guard g;++s.verdicts[unsigned(verdict)];s.last=on?cs::Name(verdict):"off";
    s.pending=true;s.pendingAt=Ms();memcpy(s.from,from,12);memcpy(s.to,to,12);
    if(verdict==cs::Verdict::Eased)s.path=path;else{s.path={};s.ease.on=false;}
}
void CopySmoothStop(){Guard g;if(s.ease.on||s.path.count)++s.stopped;s.ease.on=false;s.path={};}
void CopySmoothInput(const uint8_t* actions){if(!aimToo&&cs::Aims(actions))CopySmoothStop();}
bool CopySmoothDraw(uintptr_t body,float model[3],const float* held,int bone,int hand){
    model[0]=model[1]=model[2]=0;
    alignas(16) float m[16];float root[3];
    if(!Copy(body+kMatrix,m,64)||!Copy(body+0x70,root,12))return false;
    const float place[3]={m[12],m[13],m[14]};
    Guard g;const double now=Ms();
    if(s.body!=body){const auto was=s;s={};s.body=body;memcpy(s.verdicts,was.verdicts,sizeof(s.verdicts));s.eased=was.eased;s.missed=was.missed;s.stopped=was.stopped;s.odd=was.odd;}
    if(!full_player_remote::Point(place)||full_player_remote::Distance(place,root)>kNearRootM){++s.odd;s.any=false;s.ease.on=false;return false;}
    uint8_t mark=0;
    const double dt=now-s.at;const bool again=s.any&&dt<.3;
    if(!again){
        if(s.pending){
            const float a=full_player_remote::Distance(place,s.from),b=full_player_remote::Distance(place,s.to);
            if(b<a){                                       // the first frame that has the body at its new place
                s.pending=false;mark=1;
                if(s.path.count&&s.any&&dt<kDrawnMs){s.ease.Begin(s.path,s.speed,s.at);++s.eased;if(s.path.length>s.longestM)s.longestM=s.path.length;}
                s.path={};
            }else if(now-s.pendingAt>kPendingMs||b>kLostM){s.pending=false;if(s.path.count)++s.missed;s.path={};}
        }
        // Something else moved the body meanwhile (a lift, a scene): that is no correction.
        if(s.ease.on&&!(mark&1)&&s.any&&full_player_remote::Distance(place,s.root)>kMovedM){s.ease.on=false;++s.stopped;}
        float offset[3];if(s.ease.Offset(now,offset))mark|=2;
        float drawn[3];for(unsigned k=0;k<3;++k)drawn[k]=place[k]+offset[k];
        if(s.any&&dt<kDrawnMs){
            const float step=full_player_remote::Distance(drawn,s.drawn),own=full_player_remote::Distance(place,s.root);
            if(step>s.peakDrawn)s.peakDrawn=step;if(own>s.peakBody)s.peakBody=own;
            const float v=step*1000.f/float(dt),k=(std::min)(float(dt)/50.f,1.f);if(!(mark&1))s.speed+=((std::min)(v,8.f)-s.speed)*k;
        }else s.speed=0;
        memcpy(s.root,place,12);memcpy(s.drawn,drawn,12);memcpy(s.offset,offset,12);s.at=now;s.any=true;++s.frames;
        // apart: the item off its bone as drawn now. own: off where that bone was in the pose drawn before, which is what it is put by (its place
        // is asked for before this frame's pose is made, with and without a glide): what the glide itself is wrong by.
        float apart=-1,own=-1;if(held){if(hand0Bone==bone){float at[3];for(unsigned k=0;k<3;++k)at[k]=drawn[k]+hand0[0]*m[k]+hand0[1]*m[4+k]+hand0[2]*m[8+k];own=full_player_remote::Distance(at,item);}
            memcpy(hand0,held,12);hand0Bone=bone;float at[3];for(unsigned k=0;k<3;++k)at[k]=drawn[k]+held[0]*m[k]+held[1]*m[4+k]+held[2]*m[8+k];
            apart=full_player_remote::Distance(at,item);if(now-itemAt<25&&apart>itemOff)itemOff=apart;}
        if(ring){auto& f=ring[ringCount++%kFrames];f.ms=float(now-ringFrom);memcpy(f.body,place,12);memcpy(f.drawn,drawn,12);f.mark=uint8_t(mark|(bone>=0&&bone!=hand?4:0)|(itemShaped?0:8));f.itemOwn=own;f.item=apart;f.itemMs=float((std::min)(now-itemAt,9999.));f.bone=bone;}
    }
    if(s.offset[0]==0&&s.offset[1]==0&&s.offset[2]==0)return false;
    for(unsigned r=0;r<3;++r){const float* a=m+r*4;const float n=a[0]*a[0]+a[1]*a[1]+a[2]*a[2];
        if(!(n>.25f)||!(n<4.f)){++s.odd;s.ease.on=false;s.offset[0]=s.offset[1]=s.offset[2]=0;model[0]=model[1]=model[2]=0;return false;}
        model[r]=(a[0]*s.offset[0]+a[1]*s.offset[1]+a[2]*s.offset[2])/n;}
    return true;
}
bool CopySmoothOffset(uintptr_t body,const float root[3],float world[3]){
    world[0]=world[1]=world[2]=0;Guard g;const double now=Ms();if(!s.any||s.body!=body||now-s.at>kDrawnMs)return false;
    if(s.pending&&s.path.count&&full_player_remote::Distance(root,s.to)<full_player_remote::Distance(root,s.from)){   // put there since the last frame: as Begin will have it
        cs::Ease next;next.Begin(s.path,s.speed,s.at);return next.Offset(now,world);}
    cs::Ease running=s.ease;return running.Offset(now,world);
}
void CopySmoothItem(uintptr_t body,const float world[3],bool shaped){Guard g;if(s.body==body){memcpy(item,world,12);itemAt=Ms();itemShaped=shaped;}}
std::string CopySmoothJson(){
    Guard g;char out[640];
    std::snprintf(out,sizeof(out),"{\"enabled\":%s,\"frames\":%u,\"eased\":%u,\"missed\":%u,\"stopped\":%u,\"odd\":%u,\"last\":\"%s\",\"small\":%u,\"first\":%u,\"far\":%u,\"height\":%u,"
        "\"blocked\":%u,\"unknown\":%u,\"aims\":%u,\"offset\":[%.3f,%.3f,%.3f],\"peakBodyM\":%.3f,\"peakDrawnM\":%.3f,\"longestM\":%.2f,\"itemOffM\":%.3f}",On()?"true":"false",s.frames,s.eased,s.missed,s.stopped,s.odd,
        s.last,s.verdicts[1],s.verdicts[2],s.verdicts[3],s.verdicts[4],s.verdicts[5],s.verdicts[6],s.verdicts[7],s.offset[0],s.offset[1],s.offset[2],s.peakBody,s.peakDrawn,s.longestM,itemOff);
    return out;
}
const char* CopySmoothTwinCommand(const std::string& command){
    const auto what=command.substr(command.find(':')+1);
    if(what=="reset"){Guard g;if(!ring)ring=new Frame[kFrames];ringCount=0;ringFrom=Ms();s.peakBody=s.peakDrawn=itemOff=0;return "smooth_reset";}
    if(what=="aim"||what=="noaim"){aimToo=what=="aim";return "smooth_set";}
    if(what=="on"||what=="off"){Guard g;lever=what=="on";return "smooth_set";}
    if(what.rfind("ray:",0)==0){float a[3],b[3];if(sscanf_s(what.c_str()+4,"%f,%f,%f,%f,%f,%f",a,a+1,a+2,b,b+1,b+2)!=6)return "smooth_bad_argument";
        const bool clear=Clear(a,b);return !rayGood?"smooth_no_ray":clear?"smooth_clear":"smooth_blocked";}
    if(what!="dump")return "smooth_bad_argument";
    static Frame copy[kFrames];unsigned count=0,first=0;float m[16]{},root[3]{},yaw=0;
    {Guard g;if(!ring)return "smooth_no_frames";count=(std::min)(ringCount,kFrames);first=ringCount-count;for(unsigned i=0;i<count;++i)copy[i]=ring[(first+i)%kFrames];
     Copy(s.body+kMatrix,m,64);Copy(s.body+0x70,root,12);Copy(s.body+0x174,&yaw,4);}
    AIMP_INFO("smooth matrix %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f root %.4f %.4f %.4f yaw %.4f",
        m[0],m[1],m[2],m[3],m[4],m[5],m[6],m[7],m[8],m[9],m[10],m[11],m[12],m[13],m[14],m[15],root[0],root[1],root[2],yaw);
    for(unsigned i=0;i<count;){char line[1100];int n=0;
        for(unsigned k=0;k<8&&i<count;++k,++i){const auto& f=copy[i];
            n+=std::snprintf(line+n,sizeof(line)-n," %.1f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%.3f,%.1f,%d,%.3f",f.ms,f.body[0],f.body[1],f.body[2],f.drawn[0],f.drawn[1],f.drawn[2],unsigned(f.mark),f.item,f.itemMs,f.bone,f.itemOwn);}
        AIMP_INFO("smooth frames%s",line);}
    return "smooth_dumped";
}
}
