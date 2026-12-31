#include "game/alien_activity_descriptor.h"
#include "game/character_spawn.h"
#include "game/alien_lifecycle_native.h"
#include "game/authored_alien_policy.h"
#include "game/npc_replica_native.h"
#include "core/hooks.h"
#include <windows.h>
#include <array>

namespace aimp {namespace {
uintptr_t image=0;bool attempted=false,installed=false;
SRWLOCK storage=SRWLOCK_INIT;
using Assign=void*(__thiscall*)(void*,const void*);
using Reference=void(__thiscall*)(void*,uint32_t*);
using Transition=void(__thiscall*)(void*,const void*,uint32_t);
using Destroy=void(__thiscall*)(void*);
Destroy originalDestroy=nullptr;
Assign assign=nullptr;Reference reference=nullptr;Transition transition=nullptr;
bool Copy(uintptr_t p,void* out,size_t n){if(!p)return false;__try{memcpy(out,reinterpret_cast<void*>(p),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t p,uint32_t* out){return p&&p<=0xfffffffbULL&&Copy(p,out,4);}
uint32_t Word(uintptr_t p){uint32_t w=0;Read(p,&w);return w;}
uint8_t Byte(uintptr_t p){uint8_t b=0;Copy(p,&b,1);return b;}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(!image)return;const auto m=Word(image+0x134EF40);if(!m)return;
    auto* c=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(c);
    if(Word(image+0x134EF40)!=m){LeaveCriticalSection(c);return;}section=c;}~Execution(){if(section)LeaveCriticalSection(section);}};
// generic: a generic-path replica (npc_native_action.cpp), whose Character link
// +7C8 may legitimately be empty; it must still not change.
struct Pin {uint32_t profile=0,link=0,leaf=0,parent=0,wrapper=0,manager=0,pool=0;bool generic=false;};
bool SameActor(const NpcPositionActor& a,const NpcPositionActor& b){return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&
    a.entry==b.entry&&a.physical==b.physical&&npc_position_native::SamePath(a.path,b.path);}
bool SameBinding(const AlienReplicaOwnerBinding& a,const AlienReplicaOwnerBinding& b){return a.authority==b.authority&&a.self==b.self&&
    a.epoch==b.epoch&&a.incarnation==b.incarnation&&SameActor(a.actor,b.actor);}
Pin MakePin(const NpcPositionActor& a){return {Word(a.body+0x64),Word(a.body+0x7C8),Word(a.body+0x54),Word(a.body+0x58),Word(a.entry+12),
    Word(image+0x134EF40),Word(image+0x134EF3C)};}
bool Exact(const NpcPositionActor& a,const Pin& p){return a.body&&a.generation==CharacterSpawnGeneration()&&p.manager&&p.pool&&p.profile&&(p.link||p.generic)&&p.wrapper&&
    Word(image+0x134EF40)==p.manager&&Word(image+0x134EF3C)==p.pool&&Word(a.body)==image+0xEF5D80&&Word(a.body+0x50)==a.id&&
    Word(a.body+0x64)==p.profile&&Word(p.profile+4)==1&&Word(a.body+0x7C8)==p.link&&Word(a.body+0x54)==p.leaf&&Word(a.body+0x58)==p.parent&&
    Word(a.entry)==a.body&&Word(a.entry+12)==p.wrapper&&Word(p.wrapper+16)==a.physical&&Word(a.physical)==image+0x1013974;}
uint32_t Combine(uint32_t a,uint32_t b){if(!b)return a;if(!a)return b;uint64_t v=uint64_t(a)|(uint64_t(b)<<32);
    v=~v+v*262144;v=(v^(v>>31))*21;v=(v^(v>>11))*65;return uint32_t((v>>22)^v);}
uint32_t Parent(const entity_path::Path& p){if(p.count<2)return 0;uint32_t h=p.ids[p.count-2];for(unsigned i=p.count-2;i>0;--i)h=Combine(p.ids[i-1],h);return h;}
struct Logical {uintptr_t allocation=0,entity=0;uint32_t vtable=0;entity_path::Path path;};
// Existing sorted registry and child handles only. Unlike 5236A0 this cannot
// instantiate an authored object as a side effect of receiving a descriptor.
bool Resolve(uint32_t leaf,uint32_t parent,Logical& out){out={};if(!leaf||!parent)return false;
    npc_position_native::Journal<decltype(&Read)> j{Read};uint32_t owner=0,container=0,count=0,array=0;
    if(!j(image+0x1354678,&owner)||!owner||!j(owner,&container)||!container||!j(container+8,&count)||!count||count>500000||
       !j(container+12,&array)||!array)return false;
    uint32_t lo=0,hi=count,key=0;while(lo<hi){auto mid=(lo+hi)/2;if(!j(uintptr_t(array)+mid*8+4,&key))return false;if(key<parent)lo=mid+1;else hi=mid;}
    if(lo==count||!j(uintptr_t(array)+lo*8+4,&key)||key!=parent||
       (lo&&(!j(uintptr_t(array)+(lo-1)*8+4,&key)||key>=parent))||
       (lo+1<count&&(!j(uintptr_t(array)+(lo+1)*8+4,&key)||key<=parent)))return false;
    uint32_t allocation=0,composite=0,vt=0,method=0,children=0,n=0,items=0;
    if(!j(uintptr_t(array)+lo*8,&allocation)||!allocation||!j(allocation+12,&composite)||!composite||!j(composite,&vt)||vt!=image+0xFE1D2C||
       !j(vt+12,&method)||method!=image+0x561EF0||!j(composite+0x2C,&children)||!children||!j(children+8,&n)||!n||n>npc_position_native::kMaxChildren||
       !j(children+12,&items)||!items)return false;
    uint32_t selected=0,selectedAllocation=0;
    for(unsigned i=0;i<n;++i){uint32_t ref=0,e=0,id=0;if(!Read(uintptr_t(items)+i*4,&ref))return false;if(!ref)continue;
        if(!Read(ref+12,&e))return false;if(!e)continue;if(!Read(e+12,&id))return false;
        if(id!=leaf)continue;
        if(selected||!j(uintptr_t(items)+i*4,&ref)||!j(ref+12,&e)||!j(e+12,&id)||id!=leaf)return false;   // journal the match only
        selected=e;selectedAllocation=ref;}
    uint32_t parentRef=0,actualParent=0;
    if(!selected||!j(selected,&vt)||!vt||!j(selected+8,&parentRef)||!parentRef||!j(parentRef+12,&actualParent)||actualParent!=composite)return false;
    entity_path::Path path;if(!entity_path::Capture(selected,[&](uintptr_t p,uint32_t* w){return j(p,w);},path)||
       path.count<2||path.ids[path.count-1]!=leaf||Parent(path)!=parent||!j.Recheck())return false;
    out={selectedAllocation,selected,vt,path};return true;
}
bool LogicalExact(const Logical& l){if(!l.allocation)return !l.entity&&!l.path.count;
    entity_path::Path path;return Word(l.allocation+12)==l.entity&&Word(l.entity)==l.vtable&&
        entity_path::Capture(l.entity,Read,path)&&npc_position_native::SamePath(path,l.path);}
struct NativeDescription {uint32_t words[22]{};};static_assert(sizeof(NativeDescription)==0x58);
bool Decode(const NativeDescription& n,uint32_t extra,AlienActivityDescriptor& d,uint32_t* refused=nullptr){d={};if(refused)*refused=UINT32_MAX;
    for(unsigned i=0;i<4;++i){const auto leaf=n.words[i*2],parent=n.words[i*2+1];if(!leaf&&!parent)continue;
        Logical l;if(!Resolve(leaf,parent,l)){if(refused)*refused=i;return false;}d.references[i]=l.path;}
    memcpy(&d.scalar20,n.words+8,4);memcpy(d.keys,n.words+9,20);memcpy(d.scalars38,n.words+14,24);
    d.mask=n.words[20];d.flags=n.words[21];d.extra=extra;d.captured=true;return AlienActivityDescriptorValid(d);
}
struct Source {NpcPositionActor actor;Pin pin;uintptr_t action=0;uint8_t serial=0;bool valid=false;AlienActivityDescriptor descriptor;};
Source source;
uint64_t sourceObservationSerial=0;
struct Row {AlienReplicaOwnerBinding binding;Pin pin;AlienActivityDescriptor descriptor;NativeDescription native;
    Logical logical[4];uintptr_t handles[4]{};uintptr_t action=0;uint32_t revision=0,nativeRevision=0;uint64_t serial=0;
    uint8_t nativeSerial=0;bool generic=false,reserved=false,constructing=false,dispatched=false,constructed=false,constructorObserved=false,initialized=false,retiring=false,destroying=false,destroyed=false,failed=false;};
std::array<Row,2> rows;uint64_t nextSerial=0;
AlienReplicaOwnerBinding lastBinding;uint32_t lastRevision=0;
AlienActivityAnimationSnapshot status;
thread_local uint64_t constructingSerial=0;
void Fail(Row& r,const char* reason){r.failed=true;r.retiring=true;status.failed=true;status.reason=reason;}
// A generic row's actor is a passive replica of the generic NPC path: its pin
// and its engine authority byte (spec+1F = 0) are its identity; the legacy
// owner binding and action journal track the legacy owner only.
bool GenericPassive(const NpcPositionActor& a){uint8_t flags[4]{};const auto profile=Word(a.body+0x64);return profile&&Copy(profile+0x1C,flags,4)&&!flags[0]&&!flags[3];}
bool Current(const Row& r,bool allowFailed=false){return Exact(r.binding.actor,r.pin)&&(r.generic?GenericPassive(r.binding.actor):AlienReplicaOwnerIdentity(r.binding,allowFailed));}
bool Action(const Row& r,bool retiring=false){uint32_t revision=0;const bool token=r.generic||(retiring?
    AlienLifecycleNativeActionRetirementRevision(r.binding.actor,r.action,revision):AlienLifecycleNativeActionRevision(r.binding.actor,r.action,revision));
    return token&&(r.generic||(r.nativeRevision&&r.nativeRevision==revision))&&r.constructed&&!r.destroyed&&!r.destroying&&Word(r.binding.actor.body+0x36C)==r.action&&
    Word(r.action)==image+0xEADB58&&Word(r.action+4)==r.binding.actor.body&&Byte(r.action+0x1A)==18&&Byte(r.action+0x19)==r.nativeSerial;}
bool ReleaseRow(unsigned index,uint64_t serial){Row copy;
    AcquireSRWLockExclusive(&storage);auto& r=rows[index];
    if(!r.reserved||r.serial!=serial){ReleaseSRWLockExclusive(&storage);return true;}
    if(r.constructing||r.destroying||(!r.destroyed&&(r.constructed||r.dispatched))){ReleaseSRWLockExclusive(&storage);return false;}
    if(!Current(r,true)){Fail(r,"animation_reference_lifetime_changed");ReleaseSRWLockExclusive(&storage);return false;}
    for(const auto& l:r.logical)if(!LogicalExact(l)){Fail(r,"animation_authored_reference_changed");ReleaseSRWLockExclusive(&storage);return false;}
    copy=r;r.destroying=true;ReleaseSRWLockExclusive(&storage);
    // Native strong-handle release may execute callbacks. No storage lock is
    // held, and the reserved row remains visible until every return completes.
    for(auto& h:copy.handles)if(h){uintptr_t zero=0;assign(&h,&zero);}
    AcquireSRWLockExclusive(&storage);auto& after=rows[index];
    bool okay=after.reserved&&after.serial==serial;for(auto h:copy.handles)okay=okay&&!h;
    if(okay){after={};++status.releases;}else if(after.serial==serial)Fail(after,"animation_reference_release_failed");
    ReleaseSRWLockExclusive(&storage);return okay;
}
void Drain(){for(unsigned i=0;i<rows.size();++i){AcquireSRWLockShared(&storage);const auto r=rows[i];ReleaseSRWLockShared(&storage);
    if(r.reserved&&(r.destroyed||(!r.constructed&&!r.dispatched&&!r.constructing)))ReleaseRow(i,r.serial);}}
void __fastcall DestroyHook(void* object,void*){const auto action=reinterpret_cast<uintptr_t>(object);Execution execution;
    uint64_t serial=0;unsigned index=0;
    AcquireSRWLockExclusive(&storage);
    for(unsigned i=0;i<rows.size();++i){auto& r=rows[i];if(r.reserved&&r.constructed&&!r.destroyed&&r.action==action){
        if(execution.section&&Current(r,true)&&Action(r,true)&&!r.destroying){r.destroying=true;serial=r.serial;index=i;}
        else Fail(r,"animation_destructor_identity_changed");break;}}
    ReleaseSRWLockExclusive(&storage);originalDestroy(object); // Original native destructor exactly once.
    if(!serial)return;
    AcquireSRWLockExclusive(&storage);auto& r=rows[index];
    if(r.reserved&&r.serial==serial){r.destroying=false;
        if(Current(r,true)&&Word(action)==image+0xEF8B20&&!Word(action+0x14)){r.destroyed=true;r.retiring=true;}
        else Fail(r,"animation_destructor_readback_failed");}
    ReleaseSRWLockExclusive(&storage);
}
}

void AlienActivityDescriptorObserved(uintptr_t base,uintptr_t action,const void* description,uint32_t extra){
    if(!base||!action||!description)return;if(!image)image=base;if(image!=base)return;
    NativeDescription n;const auto body=Word(action+4);const bool copied=Copy(reinterpret_cast<uintptr_t>(description),&n,sizeof(n))&&
        Word(action)==base+0xEADB58&&Byte(action+0x1A)==18&&Word(action+0x9C)==extra;
    NativeDescription readback;const bool identical=copied&&Copy(action+0x44,&readback,sizeof(readback))&&!memcmp(&n,&readback,sizeof(n));
    const bool sourceCandidate=Word(body)==base+0xEF5D80&&Word(body+0x54)==authored_alien::Candidate().leaf&&
        Word(body+0x58)==authored_alien::Candidate().parent&&Word(Word(body+0x64)+4)==1;
    uint64_t observation=0;
    AcquireSRWLockExclusive(&storage);
    if(sourceCandidate){observation=++sourceObservationSerial;++status.sourceObserved;status.sourceBody=static_cast<uint32_t>(body);status.sourceAction=static_cast<uint32_t>(action);
        status.sourceReference=UINT32_MAX;status.sourceLeaf=status.sourceParent=0;}
    // Every observed construction invalidates the previous source before any
    // fallible lookup. A wrapped native byte cannot resurrect an old descriptor.
    if(source.actor.body==body||source.action==action)source.valid=false;
    for(auto& r:rows)if(r.reserved&&r.action==action&&r.binding.actor.body==body){
        if(r.constructing&&r.serial==constructingSerial){
            // Once the real constructor has executed, even an invalid copy
            // owns these references until its actual destructor returns.
            if(r.constructed){r.constructorObserved=false;Fail(r,"animation_constructor_reentered");}
            else {r.constructed=true;r.nativeSerial=Byte(action+0x19);
                r.constructorObserved=identical&&extra==r.descriptor.extra&&!memcmp(&n,&r.native,sizeof(n))&&Current(r);
                if(!r.constructorObserved)Fail(r,"animation_constructor_copy_failed");}
        }else if(r.constructed&&!r.destroyed)Fail(r,"animation_constructor_replaced_without_retirement");
    }
    ReleaseSRWLockExclusive(&storage);
    if(!sourceCandidate)return;
    // Constructor input is the immutable source description. Reading action+44
    // later would mistake initialization's runtime flag changes for authored data.
    NpcPositionActor actor;AlienActivityDescriptor portable;uint32_t rejected=UINT32_MAX;
    const bool actorValid=identical&&AlienReplicaOwnerCapture(actor)&&actor.body==body;
    const bool decoded=actorValid&&Decode(n,extra,portable,&rejected);const auto pin=MakePin(actor);
    const bool valid=decoded&&Exact(actor,pin);
    AcquireSRWLockExclusive(&storage);
    if(observation!=sourceObservationSerial){ReleaseSRWLockExclusive(&storage);return;}
    if(valid){source={actor,pin,action,Byte(action+0x19),true,portable};++status.captures;status.sourceReason="descriptor_captured";}
    else {++status.sourceRejected;status.sourceReference=rejected;
        if(rejected<4){status.sourceLeaf=n.words[rejected*2];status.sourceParent=n.words[rejected*2+1];}
        status.sourceReason=!identical?"constructor_copy_unproven":!actorValid?"authored_actor_identity_unavailable":rejected<4?
            "authored_reference_unavailable":!decoded?"descriptor_scalar_invalid":"authored_actor_identity_changed";}
    ReleaseSRWLockExclusive(&storage);
}
bool AlienActivityDescriptorCapture(const NpcPositionActor& actor,AlienActivityDescriptor& out){out={};AcquireSRWLockShared(&storage);
    const auto s=source;const bool okay=s.valid&&SameActor(actor,s.actor)&&Exact(actor,s.pin)&&Word(actor.body+0x36C)==s.action&&
        Word(s.action)==image+0xEADB58&&Word(s.action+4)==actor.body&&Byte(s.action+0x1A)==18&&Byte(s.action+0x19)==s.serial;
    if(okay)out=s.descriptor;ReleaseSRWLockShared(&storage);return okay;
}
bool AlienActivityAnimationInstall(uintptr_t base){if(attempted)return installed&&image==base;attempted=true;if(!base||(image&&image!=base))return false;image=base;
    const uint8_t start[]={0x56,0x8B,0xF1,0x8A,0x46,0x1A},ref[]={0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1};uint8_t bytes[16]{};
    if(!Copy(base+0x2579F0,bytes,sizeof(start))||memcmp(bytes,start,sizeof(start))||!Copy(base+0x4C3360,bytes,sizeof(ref))||memcmp(bytes,ref,sizeof(ref))||
       !Copy(base+0x256990,bytes,13)||bytes[0]!=0x6A||bytes[1]!=0xFF||bytes[2]!=0x68||Word(base+0x256993)!=base+0xD26210||
       bytes[7]!=0x64||bytes[8]!=0xA1||Word(base+0x256999)!=0)return false;
    assign=reinterpret_cast<Assign>(base+0x673C0);reference=reinterpret_cast<Reference>(base+0x4C3360);transition=reinterpret_cast<Transition>(base+0x2579F0);
    installed=HookFunction(reinterpret_cast<void*>(base+0x256990),reinterpret_cast<void*>(&DestroyHook),reinterpret_cast<void**>(&originalDestroy));
    status.available=installed;status.reason=installed?"ready":"animation_destructor_hook_failed";return installed;
}
bool AlienActivityDescriptorDecode(uintptr_t base,const void* description,uint32_t extra,AlienActivityDescriptor& out){
    out={};if(!base||!description||(image&&image!=base))return false;if(!image)image=base;
    NativeDescription n;return Copy(reinterpret_cast<uintptr_t>(description),&n,sizeof(n))&&Decode(n,extra,out);
}
namespace {
bool CancelCall(uintptr_t action){__try{reinterpret_cast<Destroy>(image+0x16E0)(reinterpret_cast<void*>(action));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ApplyRow(const AlienReplicaOwnerBinding& binding,bool generic,uint32_t revision,const AlienActivityDescriptor& d){
    if(!installed||!revision||!AlienActivityDescriptorValid(d))return false;Execution execution;if(!execution.section)return false;Drain();
    if(!(generic?GenericPassive(binding.actor):AlienReplicaOwnerIdentity(binding))||!binding.actor.health||binding.actor.paired)return false;
    auto pin=MakePin(binding.actor);pin.generic=generic;if(!Exact(binding.actor,pin)||(Word(binding.actor.body+0x33C)&65535)==0||Byte(binding.actor.body+0x297))return false;
    // Action18's original entry/destructor have player-view branches. This
    // species adapter must never acquire a local-player recognition context.
    const auto recognition=Word(binding.actor.body+0x31C);if(recognition&&Byte(recognition+0x48))return false;
    AcquireSRWLockShared(&storage);bool duplicate=false,okay=true;unsigned index=unsigned(rows.size());
    for(unsigned i=0;i<rows.size();++i){const auto& r=rows[i];if(!r.reserved){if(index==rows.size())index=i;continue;}
        if(!SameBinding(r.binding,binding)||r.failed||r.constructing||r.destroying)okay=false;
        if(r.revision==revision){duplicate=true;okay=okay&&!r.retiring&&r.initialized&&Action(r)&&AlienActivityDescriptorSame(r.descriptor,d);}
        else if(int32_t(revision-r.revision)<=0)okay=false;}
    const bool replayed=lastRevision&&SameBinding(lastBinding,binding)&&int32_t(revision-lastRevision)<=0;
    ReleaseSRWLockShared(&storage);if(duplicate)return okay;if(!okay||replayed||index==rows.size())return false;
    Row next;next.binding=binding;next.generic=generic;next.pin=pin;next.descriptor=d;next.revision=revision;next.action=Word(binding.actor.body+0x36C);
    if(!next.action||Word(next.action+4)!=binding.actor.body)return false;
    const auto type=Byte(next.action+0x1A);const auto vt=Word(next.action);
    const bool ordinary=(type==1&&vt==image+0xEAD858)||NpcReplicaOrdinaryYawAction(image,type,vt);
    const bool hidden=(type==75&&vt==image+0xDBB2A0)||(type==76&&vt==image+0xDBB360)||(type==77&&vt==image+0xDBB1B8);
    if(!ordinary&&!hidden&&!(type==18&&vt==image+0xEADB58))return false;
    // Prepare all exact local references before the native transition. No host
    // allocation, native pointer, or runtime handle ever enters the descriptor.
    for(unsigned i=0;i<4;++i){const auto& p=d.references[i];if(!p.count)continue;
        if(!Resolve(p.ids[p.count-1],Parent(p),next.logical[i])||!npc_position_native::SamePath(next.logical[i].path,p))return false;}
    memcpy(next.native.words+8,&d.scalar20,4);memcpy(next.native.words+9,d.keys,20);memcpy(next.native.words+14,d.scalars38,24);
    next.native.words[20]=d.mask;next.native.words[21]=d.flags;
    next.reserved=true;next.constructing=true;
    AcquireSRWLockExclusive(&storage);next.serial=++nextSerial;if(!next.serial){status.failed=true;status.reason="animation_serial_exhausted";ReleaseSRWLockExclusive(&storage);return false;}
    rows[index]=next;ReleaseSRWLockExclusive(&storage);
    bool prepared=true;
    for(unsigned i=0;i<4&&prepared;++i){auto& l=next.logical[i];if(!l.allocation)continue;
        assign(&next.handles[i],&l.allocation);prepared=next.handles[i]==l.allocation&&LogicalExact(l)&&Current(next);
        if(prepared){reference(reinterpret_cast<void*>(l.entity),next.native.words+i*2);
            prepared=next.native.words[i*2]==d.references[i].ids[d.references[i].count-1]&&next.native.words[i*2+1]==Parent(d.references[i])&&LogicalExact(l);}}
    AlienActivityDescriptor rebuilt;if(prepared)prepared=Decode(next.native,d.extra,rebuilt)&&AlienActivityDescriptorSame(rebuilt,d)&&Current(next);
    AcquireSRWLockExclusive(&storage);auto& pending=rows[index];pending.handles[0]=next.handles[0];pending.handles[1]=next.handles[1];pending.handles[2]=next.handles[2];pending.handles[3]=next.handles[3];pending.native=next.native;
    if(pending.retiring||pending.failed)prepared=false;if(!prepared){pending.constructing=false;Fail(pending,"animation_reference_prepare_failed");}
    ReleaseSRWLockExclusive(&storage);
    if(!prepared){Drain();return false;}
    AcquireSRWLockExclusive(&storage);rows[index].dispatched=true;ReleaseSRWLockExclusive(&storage);
    const auto previous=constructingSerial;constructingSerial=next.serial;
    transition(reinterpret_cast<void*>(next.action),&next.native,d.extra);constructingSerial=previous;
    uint32_t nativeRevision=0;const bool haveRevision=!generic&&AlienLifecycleNativeActionRevision(binding.actor,next.action,nativeRevision);
    AcquireSRWLockExclusive(&storage);auto& result=rows[index];result.constructing=false;if(haveRevision)result.nativeRevision=nativeRevision;
    const bool applied=result.serial==next.serial&&!result.retiring&&!result.failed&&Current(result)&&Action(result)&&Word(result.action+0x14)&&
        // 26C7DA..26C7F0 legitimately sets bit1 from descriptor54.bit5.
        // Native initialization failure sets bits1|2; bit2 remains the
        // failure discriminator alongside the missing animation instance.
        !(Byte(result.action+8)&4);
    if(applied){result.initialized=true;lastBinding=binding;lastRevision=revision;status.generation=binding.actor.generation;status.id=binding.actor.id;status.revision=revision;status.applied=revision;++status.starts;status.reason="native_animation_initialized";}
    else Fail(result,"animation_native_initialization_failed");
    ReleaseSRWLockExclusive(&storage);Drain();return applied;
}
}
bool AlienActivityAnimationApply(const AlienReplicaOwnerBinding& binding,uint32_t revision,const AlienActivityDescriptor& d){return ApplyRow(binding,false,revision,d);}
bool AlienActivityAnimationGenericApply(const NpcPositionActor& actor,uint32_t revision,const AlienActivityDescriptor& d){
    AlienReplicaOwnerBinding binding;binding.actor=actor;return ApplyRow(binding,true,revision,d);
}
AlienActivityGenericState AlienActivityAnimationGenericRead(const NpcPositionActor& actor,uint32_t revision){
    AcquireSRWLockShared(&storage);auto state=AlienActivityGenericState::None;
    for(const auto& r:rows)if(r.reserved&&r.generic&&r.revision==revision&&SameActor(r.binding.actor,actor)){
        state=r.failed?AlienActivityGenericState::Failed:(r.initialized&&!r.destroyed&&!r.destroying&&Current(r)&&Action(r))?
            AlienActivityGenericState::Playing:AlienActivityGenericState::Finished;break;}
    ReleaseSRWLockShared(&storage);return state;
}
bool AlienActivityAnimationGenericCancel(const NpcPositionActor& actor,uint32_t revision){
    if(!installed)return false;Execution execution;if(!execution.section)return false;uintptr_t action=0;
    AcquireSRWLockShared(&storage);
    for(const auto& r:rows)if(r.reserved&&r.generic&&r.revision==revision&&SameActor(r.binding.actor,actor)&&r.initialized&&!r.destroyed&&!r.destroying&&Current(r)&&Action(r))action=r.action;
    ReleaseSRWLockShared(&storage);
    if(!action||Word(image+0xEADB58+0x34)!=image+0x16E0)return false;
    uint8_t flags=0;if(!Copy(action+8,&flags,1))return false;if((flags&6)==6)return true;
    // The original action VT34 (16E0), as authored 286010 cancels a current 18.
    if(!CancelCall(action))return false;
    return Copy(action+8,&flags,1)&&(flags&6)==6;
}
bool AlienActivityAnimationMatches(const AlienReplicaOwnerBinding& binding,uint32_t revision){AcquireSRWLockShared(&storage);bool matches=false;
    for(const auto& r:rows)if(r.reserved&&r.revision==revision&&SameBinding(r.binding,binding))matches=!r.failed&&!r.retiring&&r.initialized&&Current(r)&&Action(r);
    ReleaseSRWLockShared(&storage);return matches;
}
bool AlienActivityAnimationRetirementTarget(const AlienReplicaOwnerBinding& binding,uintptr_t& action,uint32_t& revision){
    action=0;revision=0;AcquireSRWLockShared(&storage);bool found=false,ambiguous=false;
    for(const auto& r:rows)if(r.reserved&&!r.destroyed&&SameBinding(r.binding,binding)){
        if(!r.constructing&&r.dispatched&&r.constructorObserved&&Current(r,true)&&Action(r)&&
           (Word(binding.actor.body+0x33C)&65535)){
            if(found)ambiguous=true;else{action=r.action;revision=r.nativeRevision;found=true;}
        }else if(!r.destroyed)ambiguous=true;
    }
    ReleaseSRWLockShared(&storage);if(!found||ambiguous){action=0;revision=0;return false;}return true;
}
void AlienActivityAnimationRetire(){Execution execution;AcquireSRWLockExclusive(&storage);for(auto& r:rows)if(r.reserved)r.retiring=true;ReleaseSRWLockExclusive(&storage);if(execution.section)Drain();}
bool AlienActivityAnimationBusy(){Execution execution;if(execution.section)Drain();AcquireSRWLockShared(&storage);bool busy=false;for(const auto& r:rows)busy=busy||r.reserved;ReleaseSRWLockShared(&storage);return busy;}
bool AlienActivityAnimationForget(){
    if(constructingSerial)return false;   // inside the constructor's own call
    Execution execution;if(execution.section)Drain();
    // Under the execution section nobody else constructs or releases a row: what still says so is a failure of before.
    AcquireSRWLockExclusive(&storage);bool any=false;for(auto& r:rows)if(r.reserved){any=true;r={};}
    status.failed=false;ReleaseSRWLockExclusive(&storage);return any;
}
AlienActivityAnimationSnapshot AlienActivityAnimationRead(){AcquireSRWLockShared(&storage);auto s=status;for(const auto& r:rows)if(r.reserved){s.active=true;s.retiring=s.retiring||r.retiring;s.failed=s.failed||r.failed;}ReleaseSRWLockShared(&storage);return s;}
}
