// Fake owned memory verifies interceptor scope; cannot prove Havok integration.
#include "npc_replica_test_stubs.h"
#include "alien_motion_test_stubs.h"
#include "game/clone_physics.cpp"
#include <cassert>
#include <cstdio>
namespace aimp {
bool CopyDriveVelocity(uintptr_t,uintptr_t,uintptr_t,const float*,float,float*){return false;}
bool HookFunction(void*,void*,void**) { return false; }
void LogWrite(const char*,const char*,...) {}
}
namespace {
alignas(16) unsigned char table[18*0xB0], body[0x3000], player[0x800], wrapper[0x80], object[0x200];
int forwards;
const float* forwarded;
uintptr_t P(void* p) { return reinterpret_cast<uintptr_t>(p); }
void W(void* p,size_t offset,uintptr_t v) { memcpy(static_cast<unsigned char*>(p)+offset,&v,4); }
void __fastcall Original(void* p,void*,const float* v,float dt) {
    assert(p==wrapper && dt==0.016f); ++forwards; forwarded=v;
}
void Setup() {
    aimp::base=P(table)-0x1307A48; aimp::installed=true;
    W(table,0,P(player)); W(table,0xB0,P(body)); W(table,0xB0+0xC,P(wrapper)); table[0xB0+0xA8]=1;
    W(body,0,aimp::base+0xEF5D80); W(body,0x50,10);
    W(body,0x54,0x1234);W(body,0x58,0x5678);W(body,0x7C8,0x1000);W(body,0x33C,1000);
    W(player,0,aimp::base+0xEF5D80);W(player,0x50,1);W(player,0x7C8,0x2000);
    W(wrapper,0x10,P(object)); W(object,0,aimp::base+0x1013974); W(object,8,1);
    aimp::original=reinterpret_cast<aimp::SetVelocityFn>(&Original);
}
void Begin() {
    assert(aimp::ClonePhysicsBegin(10,P(body),0));
    aimp::test.started=GetTickCount()-4000;
}
}
int main() {
    static_assert(sizeof(uintptr_t)==4);
    Setup(); Begin();
    alignas(16) float native[4]={0,-0.12f,0,5}, out[4]={};
    unsigned char originalBody[sizeof(body)], originalObject[sizeof(object)];
    memcpy(originalBody,body,sizeof(body)); memcpy(originalObject,object,sizeof(object));
    // Foreign controller, reset caller and inactive paths must pass through.
    assert(!aimp::PrepareVelocity(1,aimp::base+0x3FFB7C,native,0.016f,out));
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3ECD09,native,0.016f,out));
    assert(aimp::test.calls==0);
    assert(aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    assert(out[0]>0 && out[1]==native[1] && out[3]==native[3]);
    assert(native[0]==0 && native[2]==0);
    // Invalidated body identity cannot reach the override.
    W(body,0x50,11);
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    assert(!aimp::ClonePhysicsActive()); W(body,0x50,10);
    Begin(); W(wrapper,0x10,1);
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    W(wrapper,0x10,P(object));
    // Native interactions/death win even between Present polls.
    Begin(); body[0x297]=1;
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    assert(!aimp::ClonePhysicsActive());body[0x297]=0;
    Begin();W(body,0x33C,0);
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    assert(!aimp::ClonePhysicsActive());W(body,0x33C,1000);
    Begin();W(body,0x2CF0,6);
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    assert(!aimp::ClonePhysicsActive());W(body,0x2CF0,0);
    Begin();W(body,0x58,0x9999);
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    assert(!aimp::ClonePhysicsActive());W(body,0x58,0x5678);
    Begin(); aimp::test.started=GetTickCount()-10001;
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    Begin(); aimp::ClonePhysicsEnd();
    assert(!aimp::PrepareVelocity(P(wrapper),aimp::base+0x3FFB7C,native,0.016f,out));
    // Calling the detour from a foreign caller forwards exact original args once.
    aimp::SetVelocity(wrapper,nullptr,native,0.016f);
    assert(forwards==1 && forwarded==native);
    assert(!memcmp(originalBody,body,sizeof(body)) && !memcmp(originalObject,object,sizeof(object)));
    puts("clone physics: exact controller/caller, stale identity, replaced object, paired/dead/mode/pair guards, deadline, cancel, unchanged engine memory and pass-through PASS");
}
