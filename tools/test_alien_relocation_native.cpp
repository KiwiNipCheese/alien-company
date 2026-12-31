// Production native relocation journal with isolated memory/callback boundaries.
// The original-call doubles do not establish game physics or hook acceptance.
#include <windows.h>
#include <intrin.h>
DWORD RelocationTestNow();
void* RelocationTestReturn();
#define GetTickCount RelocationTestNow
#define _ReturnAddress RelocationTestReturn
#include "../src/game/alien_relocation_native.cpp"
#undef _ReturnAddress
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <limits>

namespace fixture {
uint32_t now=1000,generation=7;uintptr_t caller=0;
bool owned=false,captureAvailable=true,badRoot=false,badYaw=false,badPhysics=false,replaceInsideReset=false,enrollRejected=false;
unsigned setters=0,transforms=0,forcedCalls=0,resets=0,relocated=0;
unsigned char body[0x900]{},entry[0xB0]{},wrapper[32]{},physics[0x140]{},profile[16]{},otherProfile[16]{};
aimp::NpcPositionActor actor;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,unsigned offset,uint32_t value){memcpy(reinterpret_cast<void*>(at+offset),&value,4);}
void Vector(uintptr_t at,const float* v){memcpy(reinterpret_cast<void*>(at),v,12);}
void __fastcall NativeSetter(void* self,void*,const float* target,float yaw,uint32_t flags,uint32_t force){
    assert(P(self)==actor.body&&flags==17&&force<=1&&std::isfinite(yaw));++setters;
    if(!badRoot)Vector(actor.body+0x70,target);if(!badYaw)memcpy(body+0x174,&yaw,4);body[0x2FA]=0;
}
void Wrapper(void* self,const float* target,float yaw,uint32_t flags,bool forced){
    const auto prior=caller;caller=aimp::image+(forced?0x3C6420:0x3C63A0);
    aimp::SetTransformHook(self,nullptr,target,yaw,flags,forced);caller=prior;
}
void __fastcall NativeTransform(void* self,void*,const float* target,float yaw,uint32_t flags){++transforms;Wrapper(self,target,yaw,flags,false);}
void __fastcall NativeForced(void* self,void*,const float* target,float yaw,uint32_t flags){++forcedCalls;Wrapper(self,target,yaw,flags,true);}
void __fastcall NativeReset(void* self,void*,uintptr_t target,uintptr_t input,uintptr_t output){
    assert(P(self)==actor.entry&&target==0x111&&input==0x222&&output==0x333);++resets;
    enrollRejected=!aimp::AlienRelocationNativeEnrollSource(actor);
    if(!badPhysics)memcpy(reinterpret_cast<void*>(actor.physical+0x120),reinterpret_cast<void*>(actor.body+0x70),12);
    if(replaceInsideReset){
        aimp::AlienRelocationNativeClearSource();const auto prior=caller;caller=aimp::image+0x3C673D;
        float same[3];memcpy(same,reinterpret_cast<void*>(actor.body+0x70),12);
        aimp::SetTransformHook(body,nullptr,same,0,17,0);caller=prior;
    }
}
void Setup(){using namespace aimp;
    AlienRelocationNativeClearSource();nextRevision=0;installed=attempted=true;image=0x400000;origin={};
    now=1000;generation=7;caller=image+0x931AD;owned=badRoot=badYaw=badPhysics=replaceInsideReset=enrollRejected=false;captureAvailable=true;
    setters=transforms=forcedCalls=resets=relocated=0;
    memset(body,0,sizeof(body));memset(entry,0,sizeof(entry));memset(wrapper,0,sizeof(wrapper));memset(physics,0,sizeof(physics));
    memset(profile,0,sizeof(profile));memset(otherProfile,0,sizeof(otherProfile));
    actor={};actor.body=P(body);actor.entry=P(entry);actor.physical=P(physics);actor.id=42;actor.generation=generation;actor.health=actor.maxHealth=100;
    actor.path={6,{0x4AF05BFE,0x7560F209,0x6B437243,0x0E1D6202,0xDD350CAA,0xB360341C}};
    W(actor.body,0,uint32_t(image+0xEF5D80));W(actor.body,0x50,actor.id);W(actor.body,0x54,0xB360341C);W(actor.body,0x58,0x183B2F86);
    W(actor.body,0x64,uint32_t(P(profile)));W(actor.body,0x7C8,0xABCDEF);W(P(profile),4,1);W(P(otherProfile),4,1);
    W(actor.entry,0,uint32_t(actor.body));W(actor.entry,12,uint32_t(P(wrapper)));W(P(wrapper),16,uint32_t(actor.physical));
    W(actor.physical,0,uint32_t(image+0x1013974));
    transform=reinterpret_cast<Transform>(&NativeTransform);forced=reinterpret_cast<Transform>(&NativeForced);
    setTransform=reinterpret_cast<SetTransform>(&NativeSetter);controllerReset=reinterpret_cast<ControllerReset>(&NativeReset);
}
void Produce(aimp::alien_relocation::Producer p,const float* target){using namespace aimp;
    if(p==alien_relocation::Producer::Transform)TransformHook(body,nullptr,target,0.5f,17);
    else if(p==alien_relocation::Producer::Forced)ForcedHook(body,nullptr,target,0.5f,17);
    else {caller=image+0x3C673D;SetTransformHook(body,nullptr,target,0.5f,17,0);}
}
void ResetNative(){aimp::ControllerResetHook(entry,nullptr,0x111,0x222,0x333);}
void Codec(){using namespace aimp;alien_relocation::Event e;e.revision=0x1122334455667788ULL;e.beganMs=0xfffffff0u;e.sourceMs=16;
    e.origin[0]=1;e.target[0]=2;e.yawValid=true;e.yaw=.5f;uint8_t bytes[alien_relocation::Bytes];
    for(unsigned kind=1;kind<=3;++kind){e.producer=alien_relocation::Producer(kind);assert(alien_relocation::Encode(e,bytes,sizeof(bytes))==sizeof(bytes));
        alien_relocation::Event decoded;assert(alien_relocation::Decode(bytes,sizeof(bytes),decoded)&&alien_relocation::Same(e,decoded));
        assert(bytes[0]=='R'&&bytes[1]=='E'&&bytes[2]=='L'&&bytes[3]=='1'&&bytes[8]==0x88&&bytes[15]==0x11);
        for(size_t n=0;n<sizeof(bytes);++n)assert(!alien_relocation::Decode(bytes,n,decoded));assert(!alien_relocation::Decode(bytes,sizeof(bytes)+1,decoded));
        for(unsigned offset:{0u,4u,5u,6u,7u,52u,63u}){auto prior=bytes[offset];bytes[offset]=0xFF;assert(!alien_relocation::Decode(bytes,sizeof(bytes),decoded));bytes[offset]=prior;}
    }
    auto invalid=e;invalid.sourceMs=invalid.beganMs+251;assert(!alien_relocation::Valid(invalid));
    invalid=e;invalid.revision=0;assert(!alien_relocation::Valid(invalid));invalid=e;invalid.yawValid=false;assert(!alien_relocation::Valid(invalid));
    invalid.yaw=0;assert(alien_relocation::Valid(invalid));invalid=e;invalid.target[1]=std::numeric_limits<float>::infinity();assert(!alien_relocation::Valid(invalid));
    invalid=e;invalid.yaw=7;assert(!alien_relocation::Valid(invalid));
}
void NativeReceipt(){using namespace aimp;float target[]={4,2,-3};
    for(unsigned kind=1;kind<=3;++kind){Setup();Produce(alien_relocation::Producer(kind),target);alien_relocation::Event event;
        assert(setters==1&&source.pending.revision&&!source.count&&!relocated&&!AlienRelocationNativeCapture(actor,event));
        assert(!AlienRelocationNativeSourceIdle(actor)&&!AlienRelocationNativeEnrollSource(actor));
        now+=20;ResetNative();assert(resets==1&&relocated==1&&enrollRejected&&AlienRelocationNativeCapture(actor,event));
        assert(event.producer==alien_relocation::Producer(kind)&&event.beganMs==1000&&event.sourceMs==1020&&event.target[1]==2);
        assert(!AlienRelocationNativeSourceIdle(actor));AlienRelocationNativeCaptured(actor,event.revision+1);assert(source.count==1);
        auto foreign=actor;++foreign.id;AlienRelocationNativeCaptured(foreign,event.revision);assert(source.count==1);
        AlienRelocationNativeCaptured(actor,event.revision);assert(AlienRelocationNativeSourceIdle(actor)&&!source.count);
    }
    Setup();const float zero[3]{};Produce(alien_relocation::Producer::Transform,zero);ResetNative();
    alien_relocation::Event noOp;assert(AlienRelocationNativeCapture(actor,noOp)&&!npc_position::Distance(noOp.origin,noOp.target));
    const auto revision=nextRevision;assert(AlienRelocationNativeEnrollSource(actor)&&nextRevision==revision&&!source.count);
    assert(AlienRelocationNativeInstall(image)&&!AlienRelocationNativeInstall(image+0x10000));
}
void ExclusionsAndFaults(){using namespace aimp;float target[]={4,2,-3};alien_relocation::Event event;
    for(uintptr_t excluded:{0x3C69B9u,0x3C70DCu,0x3CC856u,0x3CC864u}){
        Setup();caller=image+excluded;TransformHook(body,nullptr,target,.5f,17);ResetNative();
        assert(setters==1&&transforms==1&&resets==1&&!relocated&&!source.pending.revision&&!AlienRelocationNativeCapture(actor,event));
    }
    for(unsigned fault=0;fault<4;++fault){Setup();if(fault==0)owned=true;else if(fault==1)captureAvailable=false;else if(fault==2)actor.health=0;else actor.paired=true;
        Produce(alien_relocation::Producer::Selector,target);ResetNative();assert(setters==1&&!source.pending.revision&&!source.count);}
    for(unsigned fault=0;fault<10;++fault){Setup();Produce(alien_relocation::Producer::Transform,target);
        if(fault==0)++generation;else if(fault==1)W(actor.body,0x50,actor.id+1);else if(fault==2)W(actor.entry,0,0);
        else if(fault==3)W(actor.body,0x54,123);else if(fault==4)W(actor.body,0x58,123);else if(fault==5)W(actor.body,0x7C8,123);
        else if(fault==6)W(actor.body,0x64,uint32_t(P(otherProfile)));else if(fault==7)actor.path.ids[1]^=1;
        else if(fault==8)badPhysics=true;else now+=251;
        const auto captured=source.actor;ResetNative();assert(!relocated&&AlienRelocationNativeSourceFailed(captured)&&!AlienRelocationNativeCapture(captured,event));
    }
    Setup();badRoot=true;Produce(alien_relocation::Producer::Transform,target);assert(AlienRelocationNativeSourceFailed(actor));
    Setup();badYaw=true;Produce(alien_relocation::Producer::Transform,target);ResetNative();assert(!relocated&&AlienRelocationNativeSourceFailed(actor));
    Setup();Produce(alien_relocation::Producer::Transform,target);now+=251;assert(AlienRelocationNativeSourceFailed(actor)&&!AlienRelocationNativeEnrollSource(actor));
    Setup();Produce(alien_relocation::Producer::Transform,target);replaceInsideReset=true;ResetNative();
    assert(source.pending.revision==2&&!source.count&&!relocated&&!AlienRelocationNativeCapture(actor,event));
    replaceInsideReset=false;ResetNative();assert(relocated==1&&AlienRelocationNativeCapture(actor,event)&&event.revision==2);
}
void QueueAndHistory(){using namespace aimp;float target[]={4,2,-3};alien_relocation::Event first;
    Setup();for(unsigned i=0;i<16;++i){Produce(alien_relocation::Producer::Transform,target);ResetNative();++now;}
    assert(source.count==16&&AlienRelocationNativeCapture(actor,first)&&first.revision==1);
    Produce(alien_relocation::Producer::Transform,target);ResetNative();assert(AlienRelocationNativeSourceFailed(actor)&&source.count==16);
    Setup();Produce(alien_relocation::Producer::Transform,target);ResetNative();const auto old=actor;
    ++actor.id;W(actor.body,0x50,actor.id);Produce(alien_relocation::Producer::Transform,target);ResetNative();
    assert(AlienRelocationNativeCapture(old,first)&&first.revision==1);AlienRelocationNativeCaptured(old,1);assert(!history[0].actor.body);
    assert(AlienRelocationNativeCapture(actor,first)&&first.revision==2);
    const auto revision=nextRevision;AlienRelocationNativeClearSource();assert(nextRevision==revision&&AlienRelocationNativeSourceIdle(actor));
}
void SourceBarrier(){using namespace aimp;float target[]={4,2,-3};uint64_t dependency=99;
    Setup();assert(AlienRelocationNativeSourceBarrier(actor,now,dependency)&&dependency==0);
    Produce(alien_relocation::Producer::Transform,target);
    assert(AlienRelocationNativeSourceBarrier(actor,999,dependency)&&dependency==0);
    assert(!AlienRelocationNativeSourceBarrier(actor,1000,dependency)&&dependency==0);
    now=1020;assert(!AlienRelocationNativeSourceBarrier(actor,now,dependency));ResetNative();
    assert(!AlienRelocationNativeSourceBarrier(actor,1010,dependency));
    assert(AlienRelocationNativeSourceBarrier(actor,1020,dependency)&&dependency==1);
    assert(AlienRelocationNativeSourceBarrier(actor,999,dependency)&&dependency==1); // Conservative dependency; native floor rejects its old tick.
    AlienRelocationNativeCaptured(actor,1);assert(!source.count);
    assert(AlienRelocationNativeSourceBarrier(actor,1030,dependency)&&dependency==1);
    now=1040;Produce(alien_relocation::Producer::Transform,target);
    assert(AlienRelocationNativeSourceBarrier(actor,1030,dependency)&&dependency==1);
    assert(!AlienRelocationNativeSourceBarrier(actor,1040,dependency));
    now=1060;ResetNative();AlienRelocationNativeCaptured(actor,2);
    assert(AlienRelocationNativeSourceBarrier(actor,1060,dependency)&&dependency==2);
    assert(!AlienRelocationNativeSourceBarrier(actor,1050,dependency));
    auto changed=actor;changed.path.ids[1]^=1;assert(!AlienRelocationNativeSourceBarrier(changed,1060,dependency));
    W(actor.body,0x7C8,123);assert(!AlienRelocationNativeSourceBarrier(actor,1060,dependency));
    Setup();Produce(alien_relocation::Producer::Transform,target);now+=251;
    assert(!AlienRelocationNativeSourceBarrier(actor,999,dependency)); // Expired transaction blocks even an older sample.
    Setup();overflow=true;assert(!AlienRelocationNativeSourceBarrier(actor,now,dependency));
    Setup();++generation;assert(!AlienRelocationNativeSourceBarrier(actor,now,dependency));
    Setup();now=0xfffffff0u;Produce(alien_relocation::Producer::Transform,target);now=16;ResetNative();
    assert(!AlienRelocationNativeSourceBarrier(actor,0,dependency));
    assert(AlienRelocationNativeSourceBarrier(actor,16,dependency)&&dependency==1);
    assert(AlienRelocationNativeEnrollSource(actor));
    assert(AlienRelocationNativeSourceBarrier(actor,16,dependency)&&dependency==0);
}
}
DWORD RelocationTestNow(){return fixture::now;}
void* RelocationTestReturn(){return reinterpret_cast<void*>(fixture::caller);}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool AlienReplicaOwnerOwns(uintptr_t){return fixture::owned;}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){out=fixture::actor;
    memcpy(out.root,reinterpret_cast<const void*>(out.body+0x70),12);memcpy(out.physics,reinterpret_cast<const void*>(out.physical+0x120),12);
    return fixture::captureAvailable;}
void AlienReplicaNativeSourceRelocated(const NpcPositionActor& actor){
    assert(Same(actor,fixture::actor)&&TryAcquireSRWLockExclusive(&sourceLock));ReleaseSRWLockExclusive(&sourceLock);
    assert(!source.pending.revision&&source.count&&!source.failed);++fixture::relocated;
}
bool HookFunction(void*,void*,void**){assert(false&&"No hook installation or game access in relocation fixture");return false;}
}
int main(){static_assert(sizeof(void*)==4);fixture::Codec();fixture::NativeReceipt();fixture::ExclusionsAndFaults();fixture::QueueAndHistory();fixture::SourceBarrier();
    std::puts("Alien relocation: production source hook journal, exact identity/native reset receipts, enrollment/history and codec PASS (native boundaries only)");}
