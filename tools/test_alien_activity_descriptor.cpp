// Real helper implementation; only memory, authority and native originals are
// boundaries. This does not prove an animation asset or game hook works live.
#include <windows.h>
#include "../src/game/alien_activity_descriptor.cpp"
#include <cassert>
#include <cstdio>
#include <limits>

namespace fixture {
uintptr_t memory=0;uint32_t generation=7;bool authority=true,capture=true,missingConstructor=false,failInitialization=false;
uint32_t nativeRevision=1;
bool revokeInAssign=false,reenterInRelease=false,badDestructor=false;unsigned transitions=0,destructors=0,retains=0,releases=0;
unsigned char body[0x900]{},entry[0xB0]{},physical[0x140]{},wrapper[32]{},profile[16]{},action[0xB0]{};
unsigned char root[0x40]{},leaf[0x30]{},rootAllocation[16]{},allocation[16]{},children[16]{},container[16]{},owner[4]{};
uint32_t parentRows[2]{},childRows[1]{};
aimp::NpcPositionActor actor;aimp::AlienReplicaOwnerBinding binding;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,uint32_t offset,uint32_t v){memcpy(reinterpret_cast<void*>(p+offset),&v,4);}
void __fastcall Assign(void* destination,void*,const void* input){auto& out=*static_cast<uintptr_t*>(destination);const auto incoming=*static_cast<const uintptr_t*>(input);
    if(out){assert(out==P(allocation));++releases;W(out,4,aimp::Word(out+4)-1);
        if(reenterInRelease){assert(aimp::AlienActivityAnimationBusy());}}
    if(incoming){assert(incoming==P(allocation));++retains;W(incoming,4,aimp::Word(incoming+4)+1);}
    out=incoming;if(revokeInAssign&&incoming)aimp::AlienActivityAnimationRetire();
}
void __fastcall Reference(void* entity,void*,uint32_t* pair){assert(P(entity)==P(leaf));pair[0]=0x1234;pair[1]=1257266174u;}
void __fastcall Destructor(void* self,void*){assert(P(self)==P(action));++destructors;
    assert(TryAcquireSRWLockExclusive(&aimp::storage));ReleaseSRWLockExclusive(&aimp::storage);
    W(P(action),0,uint32_t(aimp::image+0xEF8B20));W(P(action),0x14,badDestructor?123:0);
}
void __fastcall Transition(void* self,void*,const void* bytes,uint32_t extra){assert(P(self)==P(action));++transitions;
    assert(TryAcquireSRWLockExclusive(&aimp::storage));ReleaseSRWLockExclusive(&aimp::storage);
    if(aimp::Word(P(action))==aimp::image+0xEADB58)aimp::DestroyHook(self,nullptr);
    W(P(action),0,uint32_t(aimp::image+0xEADB58));action[0x1A]=18;++action[0x19];action[8]=0;
    memcpy(action+0x44,bytes,0x58);W(P(action),0x9C,extra);
    if(!missingConstructor)aimp::AlienActivityDescriptorObserved(aimp::image,P(action),bytes,extra);
    ++nativeRevision;
    W(P(action),0x14,failInitialization?0:0x12345678);if(failInitialization)action[8]|=6;
    else action[8]=uint8_t((action[0x98]>>4)&2); // Original26C7DA authored flag mapping.
    // The original native initializer can mutate authored flags at runtime;
    // the constructor copy receipt must retain the unmodified input.
    action[0x98]^=8;
}
void Setup(){using namespace aimp;if(!memory){memory=P(VirtualAlloc(nullptr,0x1400000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(memory);
        InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(memory+0x134EF48));}
    image=memory;attempted=installed=true;generation=7;authority=capture=true;missingConstructor=failInitialization=revokeInAssign=reenterInRelease=badDestructor=false;
    transitions=destructors=retains=releases=0;nativeRevision=1;rows={};source={};status={};status.available=true;nextSerial=constructingSerial=sourceObservationSerial=0;lastBinding={};lastRevision=0;
    memset(body,0,sizeof(body));memset(action,0,sizeof(action));memset(profile,0,sizeof(profile));memset(leaf,0,sizeof(leaf));memset(root,0,sizeof(root));
    W(image,0x134EF40,0x1111);W(image,0x134EF3C,0x2222);
    actor={};actor.body=P(body);actor.entry=P(entry);actor.physical=P(physical);actor.id=42;actor.generation=generation;actor.health=actor.maxHealth=100;
    actor.path={6,{1257266174u,0x7560F209,0x6B437243,0x0E1D6202,0xDD350CAA,0xB360341C}};
    binding={17,23,{1,2,3,4},9,actor};
    W(P(body),0,uint32_t(image+0xEF5D80));W(P(body),0x50,actor.id);W(P(body),0x54,0xB360341C);W(P(body),0x58,0x183B2F86);
    W(P(body),0x64,uint32_t(P(profile)));W(P(profile),4,1);W(P(body),0x7C8,0x12345);W(P(body),0x33C,100|(100<<16));
    W(P(body),0x36C,uint32_t(P(action)));W(P(action),0,uint32_t(image+0xDBB1B8));W(P(action),4,uint32_t(P(body)));action[0x1A]=77;
    W(P(entry),0,uint32_t(P(body)));W(P(entry),12,uint32_t(P(wrapper)));W(P(wrapper),16,uint32_t(P(physical)));W(P(physical),0,uint32_t(image+0x1013974));
    // A real existing-registry shape with one full-path authored child.
    W(image,0x1354678,uint32_t(P(owner)));W(P(owner),0,uint32_t(P(container)));W(P(container),8,1);W(P(container),12,uint32_t(P(parentRows)));
    parentRows[0]=uint32_t(P(rootAllocation));parentRows[1]=1257266174u;W(P(rootAllocation),12,uint32_t(P(root)));
    W(P(root),0,uint32_t(image+0xFE1D2C));W(image+0xFE1D2C,12,uint32_t(image+0x561EF0));W(P(root),12,1257266174u);W(P(root),0x2C,uint32_t(P(children)));
    W(P(children),8,1);W(P(children),12,uint32_t(P(childRows)));childRows[0]=uint32_t(P(allocation));
    W(P(allocation),4,1);W(P(allocation),12,uint32_t(P(leaf)));W(P(leaf),0,uint32_t(image+0xDD08D8));W(P(leaf),8,uint32_t(P(rootAllocation)));W(P(leaf),12,0x1234);
    assign=reinterpret_cast<aimp::Assign>(&Assign);reference=reinterpret_cast<aimp::Reference>(&Reference);
    transition=reinterpret_cast<aimp::Transition>(&Transition);originalDestroy=reinterpret_cast<aimp::Destroy>(&Destructor);
}
aimp::AlienActivityDescriptor Description(bool ref=true){aimp::AlienActivityDescriptor d;d.captured=true;if(ref)d.references[0]={2,{1257266174u,0x1234}};
    d.scalar20=.25f;d.keys[0]=0x12345678;d.keys[1]=0xABCDEF01;d.scalars38[0]=.5f;d.scalars38[4]=-1;d.mask=17;d.flags=0x03020100;d.extra=3;return d;}
void Lifetime(){using namespace aimp;Setup();auto d=Description();assert(AlienActivityAnimationApply(binding,10,d));
    assert(transitions==1&&retains==1&&!releases&&AlienActivityAnimationMatches(binding,10)&&AlienActivityAnimationBusy());
    assert(AlienActivityAnimationApply(binding,10,d)&&transitions==1);auto changed=d;changed.extra++;assert(!AlienActivityAnimationApply(binding,10,changed));
    AlienActivityDescriptor observed;assert(AlienActivityDescriptorCapture(actor,observed)&&AlienActivityDescriptorSame(d,observed));
    AlienActivityAnimationRetire();assert(!AlienActivityAnimationMatches(binding,10)&&AlienActivityAnimationBusy()&&!releases);
    DestroyHook(action,nullptr);reenterInRelease=true;assert(!AlienActivityAnimationBusy());
    assert(destructors==1&&releases==1&&Word(P(allocation)+4)==1&&!AlienActivityAnimationApply(binding,10,d));
    W(P(action),0,uint32_t(image+0xEAD858));action[0x1A]=1;assert(AlienActivityAnimationApply(binding,11,d));
    assert(AlienActivityAnimationApply(binding,12,d)&&transitions==3&&destructors==2&&releases==2);
    assert(AlienActivityAnimationMatches(binding,12)&&!AlienActivityAnimationMatches(binding,11));
}
void Admission(){using namespace aimp;Setup();auto d=Description();auto wrong=binding;++wrong.actor.id;assert(!AlienActivityAnimationApply(wrong,1,d)&&!transitions);
    for(unsigned fault=0;fault<6;++fault){Setup();d=Description();if(fault==0)authority=false;else if(fault==1)++generation;else if(fault==2)W(P(body),0x7C8,7);
        else if(fault==3)body[0x297]=1;else if(fault==4)W(P(body),0x33C,0);else {action[0x1A]=78;W(P(action),0,uint32_t(image+0xDBB1B8));}
        // Link mutation before admission belongs to this fixture's authority
        // pin, not a newly accepted actor identity.
        if(fault==2)authority=false;
        assert(!AlienActivityAnimationApply(binding,1,d)&&!transitions&&!retains);}
    Setup();d=Description();d.references[0].ids[1]^=1;assert(!AlienActivityAnimationApply(binding,1,d)&&!transitions&&!retains);
    Setup();d=Description();d.scalars38[1]=std::numeric_limits<float>::infinity();assert(!AlienActivityAnimationApply(binding,1,d)&&!transitions);
    Setup();d=Description();d.captured=false;assert(!AlienActivityAnimationApply(binding,1,d)&&!transitions);
    Setup();d=Description(false);assert(AlienActivityAnimationApply(binding,1,d)&&!retains);
    Setup();d=Description();d.flags|=0x20;assert(AlienActivityAnimationApply(binding,1,d)&&action[8]==2);
}
void FailuresRetain(){using namespace aimp;
    Setup();missingConstructor=true;assert(!AlienActivityAnimationApply(binding,1,Description()));uintptr_t target=99;uint32_t token=99;
    assert(AlienActivityAnimationBusy()&&!AlienActivityAnimationRetirementTarget(binding,target,token)&&!target&&!token);
    DestroyHook(action,nullptr);assert(AlienActivityAnimationBusy()&&!releases); // No inspection-only cancellation/retirement proof.
    Setup();failInitialization=true;auto d=Description();
    assert(!AlienActivityAnimationApply(binding,1,d)&&transitions==1&&retains==1&&!releases&&AlienActivityAnimationBusy());
    assert(AlienActivityAnimationRead().failed&&!AlienActivityAnimationMatches(binding,1));AlienActivityAnimationRetire();
    assert(AlienActivityAnimationRetirementTarget(binding,target,token)&&target==P(action)&&token==nativeRevision);
    auto foreign=binding;++foreign.incarnation;assert(!AlienActivityAnimationRetirementTarget(foreign,target,token));
    ++nativeRevision;assert(!AlienActivityAnimationRetirementTarget(binding,target,token));--nativeRevision;
    W(P(body),0x33C,0);assert(!AlienActivityAnimationRetirementTarget(binding,target,token));W(P(body),0x33C,100|(100<<16));
    DestroyHook(action,nullptr);assert(!AlienActivityAnimationBusy()&&releases==1&&!AlienActivityAnimationRetirementTarget(binding,target,token));
    Setup();revokeInAssign=true;assert(!AlienActivityAnimationApply(binding,1,Description())&&!transitions&&retains==1&&releases==1);
    Setup();assert(AlienActivityAnimationApply(binding,1,Description()));badDestructor=true;DestroyHook(action,nullptr);
    assert(AlienActivityAnimationBusy()&&!releases&&AlienActivityAnimationRead().failed);
    Setup();assert(AlienActivityAnimationApply(binding,1,Description()));DestroyHook(action,nullptr);W(P(leaf),12,0x5678);
    assert(AlienActivityAnimationBusy()&&!releases&&AlienActivityAnimationRead().failed);
    Setup();assert(AlienActivityAnimationApply(binding,1,Description()));DestroyHook(action,nullptr);++generation;
    assert(AlienActivityAnimationBusy()&&!releases&&AlienActivityAnimationRead().failed);
}
// A level change with a replayed 18 still running: nothing but its destructor ends the row, and the records can be given up without it.
void ForgottenWhilePlaying(){using namespace aimp;Setup();const auto d=Description();
    assert(AlienActivityAnimationApply(binding,1,d)&&AlienActivityAnimationBusy());AlienActivityAnimationRetire();
    for(unsigned i=0;i<1000;++i)assert(AlienActivityAnimationBusy());
    assert(AlienActivityAnimationForget()&&!AlienActivityAnimationBusy()&&!destructors&&!releases&&!AlienActivityAnimationForget());
    DestroyHook(action,nullptr);assert(destructors==1&&!AlienActivityAnimationBusy()&&!AlienActivityAnimationRead().failed);   // later, with its world
    Setup();assert(AlienActivityAnimationApply(binding,1,Description()));badDestructor=true;DestroyHook(action,nullptr);assert(AlienActivityAnimationBusy());
    assert(AlienActivityAnimationForget()&&!AlienActivityAnimationBusy()&&!AlienActivityAnimationRead().failed);
}
void SourceGuard(){using namespace aimp;Setup();auto d=Description();assert(AlienActivityAnimationApply(binding,1,d));AlienActivityDescriptor out;
    auto wrong=actor;wrong.path.ids[1]^=1;assert(!AlienActivityDescriptorCapture(wrong,out));
    ++action[0x19];assert(!AlienActivityDescriptorCapture(actor,out));--action[0x19];
    W(P(body),0x7C8,99);assert(!AlienActivityDescriptorCapture(actor,out));
    Setup();assert(AlienActivityAnimationApply(binding,1,Description()));++nativeRevision;
    assert(!AlienActivityAnimationMatches(binding,1)); // Same pointer/type/byte, different completed constructor token.
    Setup();assert(AlienActivityAnimationApply(binding,1,Description()));NativeDescription invalid;
    invalid.words[0]=0x1234;memcpy(action+0x44,&invalid,sizeof(invalid));W(P(action),0x9C,0);
    AlienActivityDescriptorObserved(image,P(action),&invalid,0);
    assert(!AlienActivityDescriptorCapture(actor,out)&&AlienActivityAnimationRead().sourceRejected==1&&
        AlienActivityAnimationRead().sourceReference==0&&AlienActivityAnimationRead().sourceLeaf==0x1234);
    Setup();NativeDescription n;n.words[0]=0x1234; // A half-null reference is not the empty pair.
    AlienActivityDescriptor decoded;assert(!Decode(n,0,decoded));
    n={};assert(Decode(n,0,decoded)&&decoded.captured&&!decoded.references[0].count);
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){out=fixture::actor;return fixture::capture;}
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding& b,bool){return fixture::authority&&SameBinding(b,fixture::binding);}
bool AlienLifecycleNativeActionRevision(const NpcPositionActor& a,uintptr_t action,uint32_t& revision){revision=0;
    if(!SameActor(a,fixture::actor)||a.generation!=fixture::generation||action!=fixture::P(fixture::action))return false;
    revision=fixture::nativeRevision;return true;}
bool AlienLifecycleNativeActionRetirementRevision(const NpcPositionActor& a,uintptr_t action,uint32_t& revision){return AlienLifecycleNativeActionRevision(a,action,revision);}
bool HookFunction(void*,void*,void**){assert(false&&"No game hook installation in fixture");return false;}
}
int main(){static_assert(sizeof(void*)==4);fixture::Lifetime();fixture::Admission();fixture::FailuresRetain();fixture::ForgottenWhilePlaying();fixture::SourceGuard();
    std::puts("Alien action18 descriptor: actual helper native-boundary identity/copy/readback/retirement cases PASS (not live animation acceptance)");}
