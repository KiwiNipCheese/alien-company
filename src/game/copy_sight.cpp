// Where the host's NPCs look for the friend (copy_sight.h).
#include "game/copy_sight.h"
#include "game/sight_points.h"
#include "game/full_player_copy.h"
#include "game/evaluated_pose_rig.h"
#include "core/config.h"
#include "core/twin.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {
namespace cs=copy_sight;
SRWLOCK lock=SRWLOCK_INIT;
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
float Real(uintptr_t at){float v=0;Copy(at,&v,4);return std::isfinite(v)?v:0.f;}
std::atomic<uint32_t> owner{0},native{0};
thread_local bool plain=false;           // the measurement of the copy's own body
// What a player's own game makes of it, in its root and yaw frame (x right, z ahead), for an observer 5 m ahead at eye height.
struct Row {
    bool valid=false;uint32_t at=0;float root[3]{},yaw=0,points[12]{},body[12]{},bone[3]{},eye[3]{},head[3]{},hips[3]{},span[2]{};
    uint8_t crouched=0,deep=0,deepRemote=0,roof=0,vent=0,lean=0,source157=0;
    bool lowering=false;uint8_t low[10]{};float lowWant=0,lowNow=0,lowMost=0;uint32_t shape=0;
} rows[2];
struct NativePoints {float* begin;float* end;float* capacity;uint32_t allocator=0;};
bool Points(uintptr_t base,uintptr_t body,const float observer[3],float out[12]){
    using Fn=void(__thiscall*)(void*,const float*,NativePoints*);
    NativePoints v{out,out,out+12,0};
    __try{reinterpret_cast<Fn>(base+0x3CAEF0)(reinterpret_cast<void*>(body),observer,&v);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return v.begin==out&&v.end==out+12;
}
bool Bone(uintptr_t base,uintptr_t body,float out[4]){
    using Fn=float*(__thiscall*)(void*,float*,uint8_t);
    __try{reinterpret_cast<Fn>(base+0x3B8590)(reinterpret_cast<void*>(body),out,1);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Local(const float root[3],float yaw,float v[3]){
    const auto l=sight::Map({v[0],v[1],v[2]},{{root[0],root[1],root[2]},yaw},{});v[0]=l.x;v[1]=l.y;v[2]=l.z;
}
}
bool CopySightAnchor(uintptr_t body,float out[3]){
    if(plain||!Config::Get().ownershipNpcSightOwner)return false;
    cs::Owner o;float root[3]{};
    if(!FullPlayerRemoteSightSample(body,o)||!Copy(body+0x70,root,12)||!cs::Anchor(o,root,out)){++native;return false;}
    ++owner;return true;
}
void CopySightMeasure(uintptr_t base,uintptr_t body,bool copy,const float* ownEye){
    if(!twin::Active()||!base||!body||Word(body)!=base+0xEF5D80)return;
    static uint32_t last[2]{};const auto now=GetTickCount();if(now-last[copy]<100)return;last[copy]=now;
    Row r;r.at=now;
    if(!Copy(body+0x70,r.root,12)||!Copy(body+0x174,&r.yaw,4)||!std::isfinite(r.yaw))return;
    const float observer[3]={r.root[0]+5*std::sin(r.yaw),r.root[1]+1.6f,r.root[2]+5*std::cos(r.yaw)};
    float bone[4]{};
    r.valid=Points(base,body,observer,r.points);
    if(copy){plain=true;r.valid=Points(base,body,observer,r.body)&&r.valid;plain=false;}else std::memcpy(r.body,r.points,sizeof(r.body));
    if(Bone(base,body,bone)){std::memcpy(r.bone,bone,12);Local(r.root,r.yaw,r.bone);}
    for(unsigned i=0;i<12;i+=3){Local(r.root,r.yaw,r.points+i);Local(r.root,r.yaw,r.body+i);}
    if(copy){cs::Owner o;if(FullPlayerRemoteSightSample(body,o)){for(unsigned i=0;i<3;++i)r.eye[i]=r.root[i]+o.eye[i];Local(r.root,r.yaw,r.eye);}}
    else{const auto view=Word(Word(base+0x12F0C88)+0x58),source=Word(view+0x1DC);r.source157=source?Byte(source+0x157):0;
        if(ownEye){for(unsigned i=0;i<3;++i)r.eye[i]=r.root[i]+ownEye[i];Local(r.root,r.yaw,r.eye);}}
    // The head bone of the evaluated pose, model space.
    static evaluated_pose::Rig rig[2];static uintptr_t rigBody[2]{};static int headBone[2]{-1,-1},hipsBone[2]{-1,-1};const int k=copy?1:0;
    if(rigBody[k]!=body||!evaluated_pose::Still(body,rig[k],Word)){rigBody[k]=0;headBone[k]=-1;
        if(evaluated_pose::Read(base,body,rig[k],Word,Copy)){rigBody[k]=body;for(unsigned i=0;i<rig[k].count;++i){if(rig[k].hashes[i]==0x305A7FC3)headBone[k]=int(i);if(rig[k].hashes[i]==0x9000B1D7)hipsBone[k]=int(i);}}}
    if(rigBody[k]&&headBone[k]>=0)Copy(rig[k].model+headBone[k]*sizeof(bones::Trs),r.head,12);
    if(rigBody[k]&&hipsBone[k]>=0)Copy(rig[k].model+hipsBone[k]*sizeof(bones::Trs),r.hips,12);
    if(rigBody[k]){static bones::Trs all[bones::MaxBones];if(Copy(rig[k].model,all,rig[k].count*sizeof(bones::Trs))){r.span[0]=9;r.span[1]=-9;for(unsigned i=0;i<rig[k].count;++i)if(bones::Valid(all[i])){r.span[0]=(std::min)(r.span[0],all[i].t[1]);r.span[1]=(std::max)(r.span[1],all[i].t[1]);}}}
    r.crouched=Byte(body+0x2AF);r.deep=Byte(body+0x2B0);r.deepRemote=Byte(body+0x2B1);r.roof=Byte(body+0x2B2);r.vent=Byte(body+0x2B4);r.lean=Byte(body+0x293);
    if(const auto service=Word(body+0x3AD0))if(const auto low=Word(service+0x3A0)){r.lowering=Word(low)==body;Copy(low+0x3C,r.low,10);r.lowWant=Real(low+0x18);r.lowNow=Real(low+0x1C);r.lowMost=Real(low+0x10);}
    // The registry row: +8C the collision shape in use (3ECB80: 0 standing, 1/2 crouched, 3 ducked, 4 vent).
    for(unsigned i=0;i<18;++i)if(Word(base+0x1307A48+i*0xB0)==body){r.shape=Word(base+0x1307A48+i*0xB0+0x8C);break;}
    AcquireSRWLockExclusive(&lock);rows[k]=r;ReleaseSRWLockExclusive(&lock);
}
namespace {
int RayClear(uintptr_t image,const float a[3],const sight::Vec& b){                    // 1: nothing between, 0: something, -1: failed
    alignas(16) float from[4]={a[0],a[1],a[2],0},to[4]={b.x,b.y,b.z,0},normal[4]{};float fraction=1;
    using Fn=bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t);
    __try{return reinterpret_cast<Fn>(image+0x3EBAB0)(from,to,&fraction,normal,0xA)?0:1;}__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
}
const char* CopySightRays(const std::string& command){
    static char out[96];const auto a=command.find(':')+1,b=command.find(':',a);if(!a||b==std::string::npos)return "sight_bad_argument";
    const auto who=command.substr(a,b-a);const bool own=who=="own",body=who=="body";if(!own&&!body&&who!="copy")return "sight_bad_argument";
    Row r;AcquireSRWLockShared(&lock);r=rows[own?0:1];ReleaseSRWLockShared(&lock);if(!r.valid||GetTickCount()-r.at>1000)return "sight_no_points";
    const auto image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));const uint8_t want[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D};uint8_t got[8]{};
    if(!Copy(image+0x3EBAB0,got,8)||std::memcmp(got,want,8))return "sight_no_ray";
    const float* p=body?r.body:r.points;const sight::Root root{{r.root[0],r.root[1],r.root[2]},r.yaw};
    const auto upper=sight::Map({p[0],p[1],p[2]},{},root),lower=sight::Map({p[3],p[4],p[5]},{},root);
    float g[5];if(sscanf_s(command.c_str()+b+1,"%f,%f,%f,%f,%f",g,g+1,g+2,g+3,g+4)!=5)return "sight_bad_argument";
    std::string text="sight_rays:";
    for(unsigned i=0;i<18;++i){const float e[3]={g[0]+(g[1]-g[0])*float(i/6)/2,g[4],g[2]+(g[3]-g[2])*float(i%6)/5};
        sight::Points points;unsigned clear=0;
        if(sight::Complete(upper,lower,{e[0],e[1],e[2]},points))for(const auto& q:points.point){const int ray=RayClear(image,e,q);if(ray<0)return "sight_ray_failed";clear+=unsigned(ray);}
        text+=char('0'+clear);}
    std::snprintf(out,sizeof out,"%s",text.c_str());return out;
}
std::string CopySightJson(){
    Row r[2];AcquireSRWLockShared(&lock);r[0]=rows[0];r[1]=rows[1];ReleaseSRWLockShared(&lock);
    std::string out="{\"enabled\":";out+=Config::Get().ownershipNpcSightOwner?"true":"false";
    char t[400];std::snprintf(t,sizeof t,",\"owner\":%u,\"native\":%u",owner.load(),native.load());out+=t;
    const auto list=[&](const char* name,const float* v,unsigned n){out+=",\"";out+=name;out+="\":[";for(unsigned i=0;i<n;++i){std::snprintf(t,sizeof t,"%s%.3f",i?",":"",v[i]);out+=t;}out+="]";};
    for(unsigned k=0;k<2;++k){const auto& a=r[k];out+=k?",\"copy\":":",\"own\":";
        if(!a.valid){out+="null";continue;}
        std::snprintf(t,sizeof t,"{\"ageMs\":%u,\"yaw\":%.4f,\"crouched\":%u,\"deep\":%u,\"deepRemote\":%u,\"roof\":%u,\"vent\":%u,\"lean\":%u,\"source157\":%u,\"shape\":%u",
            GetTickCount()-a.at,a.yaw,a.crouched,a.deep,a.deepRemote,a.roof,a.vent,a.lean,a.source157,a.shape);out+=t;
        std::snprintf(t,sizeof t,",\"lowering\":{\"bound\":%s,\"want\":%.3f,\"now\":%.3f,\"most\":%.3f,\"flags\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]}",a.lowering?"true":"false",a.lowWant,a.lowNow,a.lowMost,
            a.low[0],a.low[1],a.low[2],a.low[3],a.low[4],a.low[5],a.low[6],a.low[7],a.low[8],a.low[9]);out+=t;
        list("root",a.root,3);list("eye",a.eye,3);list("bone",a.bone,3);list("head",a.head,3);list("hips",a.hips,3);list("span",a.span,2);list("points",a.points,12);list("body",a.body,12);out+="}";}
    return out+"}";
}
}
