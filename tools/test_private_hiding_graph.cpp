// Include the actual production adapter and replace only its
// native operation boundary. No transport/engine execution is claimed here.
#include "../src/game/private_hiding_graph.cpp"
#include <cassert>
#include <cstdio>
#include <thread>

namespace fixture {
namespace ph=aimp::private_hiding_graph;
alignas(16) unsigned char module[0x134EF48+sizeof(CRITICAL_SECTION)];
alignas(16) unsigned char world[64],playerManager[0x90],players[4],bodies[2][0x800];
alignas(16) unsigned char manager[64],managerArray[16],managerRows[8];
alignas(16) unsigned char allocation[5][32],entity[5][64],arrays[2][16],children[2][8],volumes[0x60],boxCommand[8];
ph::Lease lease;aimp::FullPlayerNativeContext context;aimp::FullPlayerRetirementSnapshot retirement;
uint32_t generation=7;unsigned shutdowns=0,managerRemoves=0,boxOriginals=0,frees=0,baseOriginals=0;
bool criticalInitialized=false,deferred=true,allocatorReceipt=true,wrongAllocatorCaller=false,clearBoxFields=true;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,uint32_t value){std::memcpy(reinterpret_cast<void*>(p),&value,4);}
void* __fastcall Assign(void* target,void*,const void* from){const auto to=P(target);const auto value=ph::U(P(from)),old=ph::U(to);
    if(value==old)return target;if(value)W(value+4,ph::U(value+4)+1);W(to,value);
    if(old){const auto refs=ph::U(old+4);assert(refs);W(old+4,refs-1);if(refs==1){++frees;
        if(allocatorReceipt)ph::AllocationReturned(old,ph::image+(wrongAllocatorCaller?0x67408:0x67404));
        // The original free double invalidates the allocation. A successful
        // adapter return must not read it again to manufacture a receipt.
        W(old,0);W(old+12,0);}}
    return target;
}
void Drop(uintptr_t at){const uintptr_t zero=0;Assign(reinterpret_cast<void*>(at),nullptr,&zero);}
void __fastcall Base(void* self,void*,uintptr_t* handle){++baseOriginals;const auto e=P(self);
    assert(handle&&ph::U(*handle+12)==e);Drop(e+8);W(e+12,ph::U(ph::image+0x134E250));}
bool __fastcall Box(void* self,void*){++boxOriginals;const auto volume=ph::U(P(self)+4);
    W(volume,ph::U(volume)|0x01000000u);if(clearBoxFields){W(volume+0x20,0);W(volume+0x28,0);W(volume+12,0);W(volume+16,0);}return true;}
bool __fastcall Disable(void* self,void*,uintptr_t*,uintptr_t* trigger){assert(trigger&&!*trigger);
    const auto e=P(self)-0x18,volume=P(volumes)+ph::U(e+0x28)*0x30;W(volume,ph::U(volume)|0x10000000u);return true;}
void NativeRelease(unsigned index){const auto e=P(entity[index]);
    if(index==0){NativeRelease(1);Drop(e+0x24);}
    else if(index==1||index==2){const auto a=ph::U(e+0x2C),n=ph::U(a+8),rows=ph::U(a+12);
        for(unsigned i=0;i<n;++i){const auto child=ph::U(rows+i*4);unsigned which=5;
            for(unsigned j=0;j<5;++j)if(child==P(allocation[j]))which=j;assert(which<5);NativeRelease(which);Drop(rows+i*4);}
        W(e+0x2C,0);}
    else if(index==3&&!deferred)ph::RemoveBox(boxCommand,nullptr);
    uintptr_t handle=P(allocation[index]);ph::BaseRelease(reinterpret_cast<void*>(e),nullptr,&handle);
}
void __fastcall Shutdown(void* self,void*,uintptr_t* handle){++shutdowns;assert(P(self)==P(entity[0])&&*handle==P(allocation[0]));NativeRelease(0);}
void __fastcall Remove(void* self,void*,unsigned index){++managerRemoves;assert(P(self)==P(manager)+0x28&&index==0);
    assert(ph::graphs[0].shutdownReturned);Drop(P(managerRows));W(P(managerArray)+8,0);}
void Setup(bool zeroPlayerPairs=false){
    static_assert(sizeof(uintptr_t)==4,"Retail fixture requires x86");
    if(!criticalInitialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(P(module)+0x134EF48));criticalInitialized=true;}
    for(auto& g:ph::graphs)g={};for(auto& b:ph::boxObservations)b.state.store(ph::BoxEmpty);
    std::memset(world,0,sizeof(world));std::memset(playerManager,0,sizeof(playerManager));std::memset(players,0,sizeof(players));
    std::memset(bodies,0,sizeof(bodies));std::memset(manager,0,sizeof(manager));std::memset(managerArray,0,sizeof(managerArray));
    std::memset(managerRows,0,sizeof(managerRows));std::memset(allocation,0,sizeof(allocation));std::memset(entity,0,sizeof(entity));
    std::memset(arrays,0,sizeof(arrays));std::memset(children,0,sizeof(children));std::memset(volumes,0,sizeof(volumes));
    ph::image=P(module);ph::installed=ph::attempted=true;ph::freeing=nullptr;ph::shuttingDown=nullptr;
    ph::nativeAssign=reinterpret_cast<ph::Assign>(&Assign);ph::nativeShutdown=reinterpret_cast<ph::Release>(&Shutdown);
    ph::nativeRemove=reinterpret_cast<ph::Remove>(&Remove);ph::nativeDisable=reinterpret_cast<ph::Typed>(&Disable);
    ph::originalBaseRelease=reinterpret_cast<ph::Release>(&Base);ph::originalBoxRemove=reinterpret_cast<ph::BoxRemove>(&Box);
    generation=7;shutdowns=managerRemoves=boxOriginals=frees=baseOriginals=0;deferred=allocatorReceipt=clearBoxFields=true;wrongAllocatorCaller=false;
    W(ph::image+0x134EF40,uint32_t(P(manager)));W(ph::image+0x134EF3C,uint32_t(P(manager)+32));
    W(ph::image+0x134E250,0);W(ph::image+0x12F0C88,uint32_t(P(world)));W(ph::image+0x1308838,uint32_t(P(volumes)));
    W(P(world)+8,uint32_t(P(playerManager)));W(P(playerManager)+0x84,1);W(P(playerManager)+0x80,uint32_t(P(players)));W(P(players),uint32_t(P(bodies[1])));
    for(unsigned i=0;i<2;++i){const auto b=P(bodies[i]);W(b,uint32_t(ph::image+0xEF5D80));W(b+0x50,91+i);
        W(b+0x64,uint32_t(b+0x700));W(b+0x7C8,uint32_t(b+0x780));W(b+0x54,zeroPlayerPairs?0:100+i);W(b+0x58,zeroPlayerPairs?0:200+i);W(b+0x33C,6400);}
    context={ph::image,P(bodies[0]),P(bodies[1]),P(manager)+48,7,91,92};
    lease={};lease.attempted=lease.spawned=true;lease.generation=7;lease.manager=P(manager);lease.pool=P(manager)+32;
    lease.ownerBody=context.body;lease.ownerId=context.id;lease.temporary=P(allocation[0]);lease.composite=P(allocation[1]);lease.temporaryId=10;lease.compositeId=11;
    const uint32_t refs[]={3,3,3,1,1};const uintptr_t parents[]={0,P(allocation[0]),P(allocation[1]),P(allocation[2]),P(allocation[2])};
    const uintptr_t types[]={ph::image+0xFC8024,ph::image+0xFE1D2C,ph::image+0xFE1D2C,ph::image+0xE39150,ph::image+0xE62738};
    for(unsigned i=0;i<5;++i){W(P(allocation[i]),uint32_t(ph::image+0x11000+i*4));W(P(allocation[i])+4,refs[i]);W(P(allocation[i])+12,uint32_t(P(entity[i])));
        W(P(entity[i]),uint32_t(types[i]));W(P(entity[i])+8,uint32_t(parents[i]));W(P(entity[i])+12,10+i);}
    W(P(entity[0])+0x24,uint32_t(P(allocation[1])));W(ph::image+0xFC8024+0x28,uint32_t(ph::image+0x543600));
    for(unsigned i=0;i<2;++i){W(P(entity[i+1])+0x2C,uint32_t(P(arrays[i])));W(P(arrays[i])+8,i?2:1);W(P(arrays[i])+12,uint32_t(P(children[i])));}
    W(P(children[0]),uint32_t(P(allocation[2])));W(P(children[1]),uint32_t(P(allocation[3])));W(P(children[1])+4,uint32_t(P(allocation[4])));
    W(P(entity[3])+0x18,uint32_t(ph::image+0xE38D90));W(P(entity[3])+0x28,1);
    W(P(volumes)+0x30+12,401);W(P(volumes)+0x30+16,402);W(P(volumes)+0x30+0x20,403);W(P(volumes)+0x30+0x28,404);
    W(P(boxCommand),uint32_t(ph::image+0xEF9018));W(P(boxCommand)+4,uint32_t(P(volumes)+0x30));
    W(P(manager)+0x28,uint32_t(P(managerArray)));W(P(managerArray)+8,1);W(P(managerArray)+12,uint32_t(P(managerRows)));W(P(managerRows),uint32_t(P(allocation[0])));
    assert(ph::AdmitOwner(lease));
}
void DeferredAndExactClosure(){Setup();assert(ph::PrepareRetirement(lease,ph::image,7));assert(ph::Read(lease).nodes==5);
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending);assert(shutdowns==1&&managerRemoves==1&&baseOriginals==5&&frees==0);
    assert(!ph::RetireReady(lease));assert(ph::RetainedEntity(lease,P(entity[3])));assert(!ph::RetainedEntity(lease,P(entity[3])+4));
    // Deleted fields alone and disabled bits never count as the original
    // deferred command return. Its saved allocation remains classified.
    assert(ph::Read(lease).boxReturns==0);assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending&&shutdowns==1);
    // Deferred command must not try to acquire CATHODE while the phase owns it.
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(ph::image+0x134EF48);EnterCriticalSection(section);
    HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);assert(done);
    std::thread callback([&]{assert(ph::RemoveBox(boxCommand,nullptr));SetEvent(done);});
    const auto completed=WaitForSingleObject(done,2000);LeaveCriticalSection(section);callback.join();CloseHandle(done);assert(completed==WAIT_OBJECT_0);
    // Pool may reuse its slot immediately after the actual removal return.
    W(P(volumes)+0x30+12,777);W(P(volumes)+0x30+16,778);
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Ready);const auto result=ph::Read(lease);
    assert(result.retired&&!result.failed&&result.baseReturns==5&&result.boxReturns==1&&result.allocatorReturns==5&&frees==5);
    assert(ph::RetireReady(lease)&&!ph::RetainedEntity(lease,P(entity[3])));assert(ph::RearmIfRetired(lease)&&!lease.attempted);
}
void ExternalBorrowerAndDeadBody(){Setup();deferred=false;W(P(bodies[0])+0x33C,0); // Death is not replacement.
    assert(ph::PrepareRetirement(lease,ph::image,7));W(P(allocation[4])+4,ph::U(P(allocation[4])+4)+1);
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending);assert(!frees&&shutdowns==1);
    uintptr_t borrower=P(allocation[4]);Drop(P(&borrower));assert(!frees);
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Ready&&frees==5);
}
// [net] death_rejoin: the dead copy owner's own command request keeps one child;
// only that owner's proven destroy (the copy retirement receipt) lets the final
// releases go on without the owner, which no longer exists to be checked.
void DeadOwnerDestroyedFirst(){
    for(unsigned proven=0;proven<2;++proven){Setup();deferred=false;retirement={};W(P(bodies[0])+0x33C,0);
        assert(ph::PrepareRetirement(lease,ph::image,7));W(P(allocation[4])+4,ph::U(P(allocation[4])+4)+1);
        assert(!ph::AwaitingOwnerRelease(lease));
        assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending&&ph::AwaitingOwnerRelease(lease)&&!frees);
        // The copy's destroy: its body is gone (reused), its request dropped the reference.
        std::memset(bodies[0],0xDD,sizeof(bodies[0]));
        if(proven){retirement.receipt.owner=context;retirement.receipt.bodyDestroyed=retirement.receipt.executorDestroyed=
            retirement.receipt.serviceDestroyed=true;}
        uintptr_t borrower=P(allocation[4]);Drop(P(&borrower));
        if(!proven){assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&!frees);continue;}
        assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Ready&&frees==5&&ph::RetireReady(lease)&&!ph::AwaitingOwnerRelease(lease));
    }
    // Another native holder keeps the child after the owner's proven destroy: after
    // the grace our pin is handed over (no free by us); the holder frees it later.
    Setup();deferred=false;retirement={};W(P(bodies[0])+0x33C,0);
    assert(ph::PrepareRetirement(lease,ph::image,7));W(P(allocation[4])+4,ph::U(P(allocation[4])+4)+1);
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending&&ph::AwaitingOwnerRelease(lease));
    std::memset(bodies[0],0xDD,sizeof(bodies[0]));
    retirement.receipt.owner=context;retirement.receipt.bodyDestroyed=retirement.receipt.executorDestroyed=retirement.receipt.serviceDestroyed=true;
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending&&!frees); // grace
    Sleep(ph::OwnerGoneGraceMs+100);
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Ready&&frees==4&&ph::RetireReady(lease));
    assert(ph::graphs[0].handedOver==1&&ph::graphs[0].nodes[4].handedOver);
    uintptr_t holder=P(allocation[4]);Drop(P(&holder));assert(frees==5); // the native holder's own release
    assert(ph::RearmIfRetired(lease));
    retirement={};
}
void ImmutableParticipantAndRearm(){Setup();
    assert(ph::Create(lease,ph::image,7,ph::Get)); // Existing graph must revalidate its original participant too.
    lease.ownerBody=context.local;lease.ownerId=context.localId;
    assert(!ph::Create(lease,ph::image,7,ph::Get)&&!shutdowns&&!frees);
    lease.ownerBody=context.body;lease.ownerId=context.id;
    assert(ph::Create(lease,ph::image,7,ph::Get));
    assert(ph::PrepareRetirement(lease,ph::image,7));
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending&&!ph::RearmIfRetired(lease));
    assert(ph::RemoveBox(boxCommand,nullptr));
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Ready&&frees==5);
    assert(ph::RearmIfRetired(lease));
    // Only the proven completed closure permits a new local-victim owner pin.
    // This is owner admission; it does not pretend the next factory ran.
    lease.generation=7;lease.manager=P(manager);lease.pool=P(manager)+32;
    lease.ownerBody=context.local;lease.ownerId=context.localId;
    assert(ph::AdmitOwner(lease));assert(ph::Find(lease)->owner.body==context.local&&!lease.attempted);
}
void ZeroPlayerPairIsPinned(){Setup(true);deferred=false;
    // Player registration/body identity is authoritative. Logical pair words
    // are exact observations, not an additional invented nonzero contract.
    assert(ph::Create(lease,ph::image,7,ph::Get));
    W(context.local+0x54,123);assert(!ph::Create(lease,ph::image,7,ph::Get));W(context.local+0x54,0);
    W(context.body+0x58,456);assert(!ph::Create(lease,ph::image,7,ph::Get));W(context.body+0x58,0);
    assert(ph::PrepareRetirement(lease,ph::image,7));assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Ready&&frees==5);
}
void RefusedProofs(){
    Setup();W(P(children[1])+4,uint32_t(P(allocation[3])));assert(!ph::PrepareRetirement(lease,ph::image,7)&&!shutdowns&&!frees);
    Setup();W(P(entity[4])+8,uint32_t(P(allocation[1])));assert(!ph::PrepareRetirement(lease,ph::image,7)&&!shutdowns);
    Setup();lease.spawned=false;assert(!ph::PrepareRetirement(lease,ph::image,7)&&!shutdowns);
    assert(!std::strcmp(lease.reason,"hiding_unspawned_temporary_retirement_unproven"));
    Setup();assert(ph::PrepareRetirement(lease,ph::image,7));++generation;assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&!shutdowns);
    assert(ph::RetainedEntity(lease,P(entity[3]))); // Classification remains, permission is revoked.
    Setup();assert(ph::PrepareRetirement(lease,ph::image,7));W(ph::image+0x134EF3C,123);assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&!shutdowns);
    Setup();deferred=false;allocatorReceipt=false;assert(ph::PrepareRetirement(lease,ph::image,7));
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&frees==1&&!ph::RetireReady(lease));
    assert(!std::strcmp(lease.reason,"hiding_child_allocator_return_unproven"));
    Setup();deferred=false;wrongAllocatorCaller=true;assert(ph::PrepareRetirement(lease,ph::image,7));
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&frees==1);
    Setup();clearBoxFields=false;assert(ph::PrepareRetirement(lease,ph::image,7));assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending);
    ph::RemoveBox(boxCommand,nullptr);assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&!frees);
    Setup();assert(ph::PrepareRetirement(lease,ph::image,7));assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending);
    W(P(volumes)+0x30+12,777);ph::RemoveBox(boxCommand,nullptr);assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Refused&&!frees);
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=fixture::context;return true;}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return fixture::retirement;}
}
namespace fixture {
// A carried level transition retires every private graph in its own world, then switches level:
// the completed receipt rearms in the next world without its (gone) globals; an incomplete one never.
void RearmAfterWorldChange(){Setup();
    assert(ph::Create(lease,ph::image,7,ph::Get)&&ph::PrepareRetirement(lease,ph::image,7));
    assert(ph::Retire(lease,ph::image,7)==ph::Retirement::Pending);
    generation=8;assert(!ph::RearmIfRetired(lease)); // not retired: never
    generation=7;assert(ph::RemoveBox(boxCommand,nullptr)&&ph::Retire(lease,ph::image,7)==ph::Retirement::Ready&&frees==5);
    generation=8;std::memset(manager,0,sizeof(manager)); // the level's CATHODE globals are gone
    assert(ph::RearmIfRetired(lease)&&!lease.attempted&&!lease.retired&&!ph::Find(lease));
}
}
int main(){fixture::RearmAfterWorldChange();fixture::DeferredAndExactClosure();fixture::ExternalBorrowerAndDeadBody();fixture::DeadOwnerDestroyedFirst();fixture::ImmutableParticipantAndRearm();fixture::ZeroPlayerPairIsPinned();fixture::RefusedProofs();
    std::puts("private hiding graph native-boundary fixture PASS");}
