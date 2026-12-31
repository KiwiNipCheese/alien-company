#include "game/clone_sight.cpp"
#include <cassert>
#include <cstdio>
#include <limits>
namespace aimp {bool testPoseActive=true;bool ClonePoseLocalActive(){return testPoseActive;}
bool testPeerBound=false,testPeerFresh=true;sight::Basis testBasis{1,{0,1.6f,0},{0,.24f,0}};
bool ClonePosePeerBinding(uint32_t id,uintptr_t,uint64_t& peer,uint64_t& stream,uint32_t& generation){
    if(!testPeerBound||id!=10)return false;peer=77;stream=99;generation=2;return true;}
bool ClonePosePeerSightRead(uint32_t,uintptr_t,uint64_t peer,uint64_t stream,uint32_t generation,sight::Basis& out){
    if(!testPeerFresh||peer!=77||stream!=99||generation!=2)return false;out=testBasis;return true;}
void LogWrite(const char*,const char*,...){} bool HookFunction(void*,void*,void**){return false;}}
using namespace aimp;
namespace {
uintptr_t memory,player,clone;unsigned calls=0,reserves=0;
sight::Vec storage[4];bool badPoints=false;
void W(uintptr_t at,uint32_t v){memcpy(reinterpret_cast<void*>(at),&v,4);}
void __fastcall Query(void* body,void*,const sight::Vec* observer,NativePoints* out){
    assert(reinterpret_cast<uintptr_t>(body)==player);assert(sight::Valid(*observer));
    assert(out->capacity-out->begin==4);++calls;
    sight::Root root;assert(SightRoot(player,root));
    for(unsigned i=0;i<4;++i)*out->end++={root.position.x+float(i)*.1f,root.position.y+1.5f,root.position.z};
    if(badPoints)out->begin[0].x=std::numeric_limits<float>::quiet_NaN();
}
void __fastcall Reserve(NativePoints* out,void*,unsigned size){assert(size==4);++reserves;
    out->begin=storage;out->end=storage+2;out->capacity=storage+4;}
void Setup(){
    memset(reinterpret_cast<void*>(memory),0,0x1400000);sightBase=memory;sightState={};testPoseActive=true;
    calls=reserves=0;badPoints=false;testPeerBound=false;testPeerFresh=true;sourceSight={};player=memory+0x2000;clone=memory+0x8000;
    W(memory+0x12F0C88,memory+0x10000);W(memory+0x10008,memory+0x11000);
    W(memory+0x11084,1);W(memory+0x11080,memory+0x12000);W(memory+0x12000,player);
    // Deliberately empty slot0: use the native registry, not physics slot0.
    W(memory+0x1307A48+0xB0,clone);
    W(player,memory+0xEF5D80);W(player+0x50,1);W(player+0x7C8,111);W(player+0x33C,1000);
    W(player+0x64,memory+0x13000);
    W(clone,memory+0xEF5D80);W(clone+0x50,10);W(clone+0x7C8,222);
    W(clone+0x54,123);W(clone+0x58,456);W(clone+0x33C,1000);W(clone+0x2CF0,1);
    sight::Vec root{10,2,20};memcpy(reinterpret_cast<void*>(clone+0x70),&root,12);
    assert(ReadCloneMovementIdentity(memory,clone,10,SightRead,sightState.identity,true));
    sightState.active=true;sightState.start=GetTickCount();
    originalSight=reinterpret_cast<PointsFn>(&Query);reserveSight=reinterpret_cast<ReserveFn>(&Reserve);
}
bool Near(sight::Vec a,sight::Vec b){return std::fabs(a.x-b.x)<.0001f&&std::fabs(a.y-b.y)<.0001f&&std::fabs(a.z-b.z)<.0001f;}
}
int main(){
    sight::Root a{{1,2,3},.3f},b{{-5,7,12},-1.2f};sight::Vec p{3,5,-4};
    assert(Near(sight::Map(sight::Map(p,a,b),b,a),p));
    assert(Near(sight::Map(a.position,a,b),b.position));
    sight::Points input{},output{};input.point[0].x=std::numeric_limits<float>::infinity();
    assert(!sight::Remap(input,{},b,output));
    // Analytic endpoints for retail's 0.20m lateral / 0.25m degenerate rules.
    sight::Basis basis{1,{0,1.6f,0},{0,.24f,0}};
    assert(sight::Generate(basis,{}, {0,.92f,2},output));
    assert(Near(output.point[2],{.2f,.92f,0})&&Near(output.point[3],{-.2f,.92f,0}));
    assert(sight::Generate(basis,{}, {0,2.92f,2},output));
    assert(Near(output.point[2],{.14142136f,.92f,0})); // Full 3D normalization.
    assert(sight::Generate(basis,{}, {0,10,0},output));
    assert(Near(output.point[2],{.25f,.92f,0})&&Near(output.point[3],{-.25f,.92f,0}));
    assert(sight::Generate(basis,{}, {2,.92f,0},output));
    assert(Near(output.point[2],{0,.92f,-.2f}));
    basis.upper.x=basis.lower.x=.3f;
    assert(sight::Generate(basis,{{10,2,20},1.5707963268f},{12,3,20},output));
    assert(Near(output.point[0],{10,3.6f,19.7f}));
    auto unchanged=output;assert(!sight::Generate({}, {},{},output));
    assert(!memcmp(&unchanged,&output,sizeof(output)));
    memory=reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(memory);
    Setup();assert(SightLive());NativePoints out{};sight::Vec observer{12,3,25};
    assert(AdaptSight(clone,&observer,&out));assert(calls==1 && reserves==1 && out.end-out.begin==4);
    assert(Near(out.begin[0],{10,3.5f,20}));assert(sightState.applied==1);
    Setup();assert(!AdaptSight(player,&observer,&out)&&!calls&&!reserves);
    Setup();badPoints=true;assert(!AdaptSight(clone,&observer,&out)&&calls==1&&!reserves);
    Setup();W(clone+0x294,0x01000000);assert(!SightLive());
    Setup();W(clone+0x33C,0);assert(!SightLive());
    Setup();W(player+0x33C,0);assert(!SightLive());
    Setup();W(player+0x50,2);assert(!SightLive());
    Setup();W(memory+0x13004,1);assert(!SightLive());
    Setup();W(memory+0x12000,0);assert(!SightLive());
    Setup();testPoseActive=false;assert(!SightLive());
    Setup();sightState.start=GetTickCount()-120001;assert(!SightLive());
    // Native capture checks every endpoint; a formula/layout change invalidates
    // the sample immediately. Wrong actor and expired samples cannot be borrowed.
    Setup();sight::Points native;assert(sight::Complete({0,1.6f,0},{0,.24f,0},{0,.92f,2},native));
    NativePoints captured{native.point,native.point+4,native.point+4,0};sight::Vec eye{0,.92f,2};
    CaptureSourceSight(player,&eye,&captured);sight::Basis capturedBasis;
    assert(CloneSightSourceRead(player,1,111,capturedBasis));assert(sourceSight.captured==1);
    assert(!CloneSightSourceRead(player,2,111,capturedBasis));
    assert(!CloneSightSourceRead(clone,1,111,capturedBasis));
    sourceSight.at=GetTickCount()-101;assert(!CloneSightSourceRead(player,1,111,capturedBasis));
    native.point[3].x+=.1f;CaptureSourceSight(player,&eye,&captured);
    assert(!CloneSightSourceRead(player,1,111,capturedBasis)&&sourceSight.rejected==1);
    // Peer mode must never invoke our local player's generator, even when the
    // local player is dead or has a different sight profile.
    Setup();testPoseActive=false;testPeerBound=true;sightState.peer=77;sightState.stream=99;sightState.generation=2;
    W(player+0x33C,0);W(memory+0x13004,1);assert(SightLive());
    observer={10,2.92f,22};assert(AdaptSight(clone,&observer,&out)&&calls==0&&reserves==1);
    assert(Near(out.begin[0],{10,3.6f,20})&&Near(out.begin[2],{10.2f,2.92f,20}));
    observer={12,2.92f,20};assert(AdaptSight(clone,&observer,&out));
    assert(Near(out.begin[2],{10,2.92f,19.8f}));
    testPeerFresh=false;auto before=reserves;assert(!AdaptSight(clone,&observer,&out)&&reserves==before&&SightLive());
    testPeerFresh=true;sightState.generation=3;assert(!SightLive());
    VirtualFree(reinterpret_cast<void*>(memory),0,MEM_RELEASE);
    puts("clone sight: mapping, native registry, scoped adapter, invalid input, lifetime/death/pose/lease guards PASS");
}
