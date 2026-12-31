// Prepared source fixture: real adapter with native-operation doubles. This
// does not establish retail graph creation, throw behavior or peer validation.
#include "../src/game/full_player_held.cpp"
#include "full_player_heal_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace fixture {
alignas(16) unsigned char image[0x134EF48+sizeof(CRITICAL_SECTION)],world[128];
alignas(16) unsigned char bodies[2][0x1200],controllers[2][0x1600],inventories[2][0x3D24];
alignas(16) unsigned char catalogs[2][0xD0],items[2][aimp::inventory_held::Count][0x7C],nodes[2][aimp::inventory_held::Count][12];
alignas(16) unsigned char root[64],allocation[32],entity[64],runtime[0xC8],parent[32],timer[64];
aimp::FullPlayerNativeContext context;aimp::FullPlayerRemoteSnapshot admitted;
uint32_t generation=7;unsigned grants=0,debits=0,clears=0,queued=0;bool initialized=false;
aimp::FullPlayerRetirementReceipt proof;bool proofCurrent=true;unsigned graphReleases=0,contextReads=0;uint64_t consumedSerial=0;
alignas(16) unsigned char newWorld[128],newBodies[2][0x1200],newInventory[0x3D24];
alignas(16) unsigned char newCatalogs[2][0xD0],newItems[2][aimp::inventory_held::Count][0x7C],newNodes[2][aimp::inventory_held::Count][12];
bool rebindScope=false,cleanupScope=false;uint64_t scopeSerial=0;uintptr_t scopeCatalog=0;aimp::FullPlayerNativeContext scopeOwner{};
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t value){std::memcpy(reinterpret_cast<void*>(at),&value,4);}
int __fastcall Index(void* inventory,void*,uintptr_t item){for(unsigned i=0;i<34;++i)if(aimp::Word(P(inventory)+0x68+20*i)==item)return int(i);return -1;}
uint32_t __fastcall Count(void* inventory,void*,int row){assert(row>=0&&row<34);return aimp::Word(P(inventory)+0x70+20*row);}
void __fastcall Clear(void* inventory,void*,unsigned row){assert(P(inventory)==context.inventory&&row<34);++clears;
    const auto item=aimp::Word(P(inventory)+0x68+20*row);if(item)W(item+0x4C,0);std::memset(reinterpret_cast<void*>(P(inventory)+0x68+20*row),0,20);}
bool __fastcall Grant(void* inventory,void*,uintptr_t item,uint32_t count){assert(P(inventory)==context.inventory&&count);++grants;
    int row=Index(inventory,nullptr,item);if(row<0){for(unsigned i=0;i<34;++i)if(!aimp::Word(P(inventory)+0x68+20*i)){row=int(i);break;}}
    assert(row>=0);W(P(inventory)+0x68+20*row,uint32_t(item));W(item+0x4C,uint32_t(P(inventory)+0x68+20*row));
    W(P(inventory)+0x70+20*row,Count(inventory,nullptr,row)+count);return true;}
uint32_t __fastcall Debit(void* inventory,void*,uintptr_t item,unsigned one){assert(P(inventory)==context.inventory&&one==1);++debits;
    const auto row=Index(inventory,nullptr,item);assert(row>=0);const auto count=Count(inventory,nullptr,row);assert(count);
    W(P(inventory)+0x70+20*row,count-1);if(count==1)Clear(inventory,nullptr,row);return count==1;}
void __fastcall Activate(void* inventory,void*){assert(P(inventory)==context.inventory);
    const auto item=aimp::Word(P(inventory)+0x3BC8);Debit(inventory,nullptr,item,1);
    *reinterpret_cast<unsigned char*>(item+0x6C)=1;}
float __fastcall Seconds(void*,void*,const void*){return 120;}
void __fastcall Queue(void* inventory,void*,uintptr_t item,unsigned a,unsigned b){assert(P(inventory)==context.inventory&&!a&&!b);++queued;
    W(P(inventory)+0x3BF0,uint32_t(item));inventories[0][0x3BF4]=item!=0;}
void __fastcall Commit(void* inventory,void*){assert(P(inventory)==context.inventory);W(P(inventory)+0x3BEC,aimp::Word(P(inventory)+0x3BF0));W(P(inventory)+0x3BF0,0);inventories[0][0x3BF4]=0;}
void Setup(){
    using namespace aimp;std::memset(world,0,sizeof(world));std::memset(bodies,0,sizeof(bodies));std::memset(controllers,0,sizeof(controllers));
    std::memset(inventories,0,sizeof(inventories));std::memset(catalogs,0,sizeof(catalogs));std::memset(fixture::items,0,sizeof(fixture::items));std::memset(nodes,0,sizeof(nodes));
    std::memset(root,0,sizeof(root));std::memset(allocation,0,sizeof(allocation));std::memset(entity,0,sizeof(entity));std::memset(runtime,0,sizeof(runtime));std::memset(parent,0,sizeof(parent));
    base=P(image);installed=true;ready=retired=false;revoked=true;fault=nullptr;leaseCount=itemCount=0;owner={};ownerPeer=ownerEpoch=0;
    for(auto& lease:leases)lease={};for(auto& item:aimp::items)item={};generation=7;grants=debits=clears=queued=0;
    retirementState={};retirementReceipt={};retirementDefinitionCount=0;
    for(auto& definition:retirementDefinitions)definition={};for(auto& done:retirementCompleted)done=false;
    creating=retiring=activating=false;spawning=despawning=monitoring=nullptr;monitoringInput=0;
    rebindScope=cleanupScope=false;scopeSerial=0;scopeCatalog=0;scopeOwner={};
    if(!initialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));initialized=true;}
    W(base+0x134EF40,uint32_t(P(image)));W(base+0x134EF3C,uint32_t(P(image)+16));W(base+0x12F0C88,uint32_t(P(world)));
    context={base,P(bodies[0]),P(bodies[1]),P(inventories[0]),7,91,92};
    W(P(bodies[0])+0x50,91);W(P(bodies[1])+0x50,92);
    for(unsigned side=0;side<2;++side){W(P(bodies[side])+0x1100,uint32_t(P(controllers[side])));W(P(controllers[side])+0x1528,uint32_t(P(bodies[side])));
        W(P(inventories[side])+0x3BC0,uint32_t(P(bodies[side])));W(P(catalogs[side]),uint32_t(base+0xEF3EA4));W(P(catalogs[side])+0x48,inventory_held::Count);
        W(P(catalogs[side])+4,uint32_t(P(nodes[side][0])));W(P(catalogs[side])+8,uint32_t(P(nodes[side][inventory_held::Count-1])));
        for(unsigned i=0;i<inventory_held::Count;++i){const auto item=P(fixture::items[side][i]),node=P(nodes[side][i]);const auto& definition=inventory_held::Definitions[i];
            W(item,uint32_t(base+(i==12?0xEF4050:0xEF3980)));W(item+0xC,i==12?7:3);W(item+8,uint32_t(P(definition.name)));W(item+0x14,100+i);W(item+0x1C,definition.limit);
            if(i==12)W(item+0x78,50u|(75u<<16));
            W(node,uint32_t(item));W(node+4,i?uint32_t(P(nodes[side][i-1])):0);W(node+8,i+1<inventory_held::Count?uint32_t(P(nodes[side][i+1])):0);}}
    W(P(world)+0x40,uint32_t(P(catalogs[1])));W(P(world)+0x44,uint32_t(P(inventories[1])));
    admitted={};admitted.active=admitted.bound=admitted.baseline=true;admitted.verified=1;admitted.actorId=91;admitted.generation=7;admitted.peerId=33;admitted.epoch=44;
    nativeIndex=reinterpret_cast<aimp::Index>(&fixture::Index);nativeCount=reinterpret_cast<aimp::Count>(&fixture::Count);
    nativeGrant=reinterpret_cast<aimp::Grant>(&fixture::Grant);nativeDebit=reinterpret_cast<aimp::Debit>(&fixture::Debit);nativeClear=reinterpret_cast<aimp::ClearRow>(&fixture::Clear);
    nativeQueue=reinterpret_cast<aimp::Queue>(&fixture::Queue);nativeCommit=reinterpret_cast<aimp::CommitQueue>(&fixture::Commit);
    originalActivate=reinterpret_cast<aimp::Activate>(&fixture::Activate);originalSeconds=reinterpret_cast<aimp::Seconds>(&fixture::Seconds);
    assert(!FullPlayerHeldCatalog(context,P(catalogs[0])));
}
void InventoryAndLifetime(){Setup();aimp::FullPlayerHeldState wanted;assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));
    assert(wanted.count==aimp::inventory_held::Count);wanted.items[0].count=2;bool waiting=false;
    assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&!waiting&&grants==1&&aimp::FullPlayerHeldReadback(context,wanted));
    assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&grants==1); // Absolute repeated state is not additive.
    wanted.items[0].count=1;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&debits==1);
    aimp::FullPlayerNativeContext output;assert(aimp::FullPlayerHeldOwnedInventory(context.inventory,output)&&output.id==91);
    assert(!aimp::FullPlayerHeldOwnedInventory(P(inventories[1]),output));
    admitted.epoch=45;assert(!aimp::FullPlayerHeldOwnedInventory(context.inventory,output));admitted.epoch=44;
    W(aimp::base+0x134EF3C,123);assert(!aimp::FullPlayerHeldRetire(context)&&clears==0);W(aimp::base+0x134EF3C,uint32_t(P(image)+16));
    assert(!aimp::FullPlayerHeldOwnedInventory(context.inventory,output)); // Retirement revokes before waiting.
    assert(aimp::FullPlayerHeldOwnedInventory(context.inventory,output,false));
    assert(aimp::FullPlayerHeldRetire(context)&&clears==1&&aimp::FullPlayerHeldRetireReady());
    assert(aimp::FullPlayerHeldRetire(context)&&clears==1);
}
void QueueAndAncestry(){Setup();aimp::FullPlayerHeldState wanted;assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));
    wanted.itemKey=100;bool waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&queued==1&&grants==1);
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&queued==1&&grants==1); // Native selection owns reservation.
    auto& lease=aimp::leases[0];aimp::leaseCount=1;lease.strong=P(allocation);lease.root={uint32_t(P(allocation)),uint32_t(P(root)),8};
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(root)));W(P(root)+12,8);W(P(entity)+8,uint32_t(P(allocation)));
    aimp::FullPlayerNativeContext output;assert(aimp::FullPlayerHeldOwnedGraph(P(entity),output));
    W(P(root)+12,9);assert(!aimp::FullPlayerHeldOwnedGraph(P(entity),output));W(P(root)+12,8);
    aimp::FullPlayerHeldClear();assert(!aimp::FullPlayerHeldOwnedInventory(context.inventory,output)&&aimp::FullPlayerHeldOwnedGraph(P(entity),output));
    generation=8;assert(!aimp::FullPlayerHeldOwnedGraph(P(entity),output)&&!aimp::FullPlayerHeldRetire(context));
    assert(aimp::FullPlayerHeldRetainedGraph(P(entity),output)&&output.id==91); // Classification denies late local-player fallback.
}
void NativeActivationTimer(){Setup();aimp::FullPlayerHeldState wanted;
    assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));
    wanted.itemKey=100;wanted.flags=1;wanted.remainingSeconds=30;
    auto& lease=aimp::leases[0];aimp::leaseCount=1;lease.strong=P(allocation);lease.root={uint32_t(P(allocation)),uint32_t(P(root)),8};
    lease.entity=P(entity);lease.runtime=P(runtime);lease.pair[0]=4;lease.pair[1]=5;
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(root)));W(P(root)+12,8);
    W(P(entity)+8,uint32_t(P(allocation)));W(P(entity),uint32_t(aimp::base+0xE23410));W(P(entity)+0x14,uint32_t(aimp::base+0xE23078));W(P(entity)+0x20,uint32_t(P(runtime)));
    W(P(runtime)+0x14,4);W(P(runtime)+0x18,5);W(P(runtime)+0x28,uint32_t(context.body));W(P(runtime)+0x2C,context.id);W(P(runtime)+0x44,uint32_t(P(fixture::items[0][0])));W(P(runtime)+0x48,9);
    W(P(controllers[0])+9*4,uint32_t(P(runtime)));W(context.inventory+0x3BC8,uint32_t(P(fixture::items[0][0])));W(context.inventory+0x3BCC,uint32_t(P(allocation)));
    bool waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting,1)&&waiting&&grants==1&&debits==1&&lease.timerPending);
    std::memset(timer,0,sizeof(timer));W(P(timer)+8,uint32_t(P(allocation)));W(P(timer)+12,0x34BE25B6);W(P(timer)+0x14,uint32_t(aimp::base+0xE3A908));
    lease.timerQueuedAt=GetTickCount()-1000;
    assert(aimp::DelaySeconds(timer+0x14,nullptr,aimp::base+0x16377B)==120&&lease.timerPending); // Unrelated native operand preserved.
    const auto remaining=aimp::DelaySeconds(timer+0x14,nullptr,aimp::base+0x163014);
    assert(remaining>27.9f&&remaining<=28&&lease.timerStarted&&!lease.timerPending);
    std::memcpy(fixture::items[0][0]+0x70,&remaining,4); // Native notifier double's readback.
    assert(aimp::FullPlayerHeldReadback(context,wanted,2));
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting,2)&&!waiting&&grants==1&&debits==1);
    fixture::items[0][0][0x74]=1;const float zero=0;std::memcpy(fixture::items[0][0]+0x70,&zero,4);
    assert(aimp::FullPlayerHeldReadback(context,wanted,31)); // Original expiry callback outcome, no timer rewrite.
}
bool litBefore=false;
void PrepareRetirement(){
    aimp::retirementState={};aimp::retirementReceipt={};Setup();proofCurrent=true;graphReleases=0;consumedSerial=0;
    auto& lease=aimp::leases[0];aimp::leaseCount=1;lease.strong=P(allocation);
    lease.root={uint32_t(P(allocation)),uint32_t(P(root)),8};
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(root)));W(P(root)+12,8);
    if(litBefore){fixture::items[0][0][0x6C]=1;fixture::items[0][0][0x74]=1;fixture::items[1][0][0x6C]=1;}
    assert(aimp::FullPlayerHeldRetire(context));
    proof={};proof.owner=context;proof.serial=8;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
    assert(aimp::FullPlayerHeldPrepareRetirementReceipt(proof));
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    W(context.inventory+0x3BC0,0);
}
void RetainedHeldGraphReceipt(){using R=aimp::FullPlayerRetirementResult;
    PrepareRetirement();const auto before=contextReads;
    assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Pending&&!graphReleases);
    W(P(allocation)+4,1);assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Ready&&graphReleases==1);
    assert(contextReads==before); // Post-body proof never reacquires/dereferences old copy.
    assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Ready&&graphReleases==1);
    auto fresh=context;fresh.id=93;context=fresh;admitted.actorId=93;
    assert(!aimp::FullPlayerHeldRebindRetired(fresh,P(catalogs[0]),8)); // Core receipt not consumed.
    consumedSerial=8;W(context.inventory+0x3BC0,uint32_t(context.body));W(context.body+0x50,93);
    assert(aimp::FullPlayerHeldRebindRetired(fresh,P(catalogs[0]),8));
    assert(aimp::FullPlayerHeldOwnedInventory(context.inventory,fresh)&&!aimp::leaseCount);
    // A copy that lit a flare: its private item is put back to unlit once nothing holds it, the local player's own never.
    litBefore=true;PrepareRetirement();litBefore=false;
    assert(!fixture::items[0][0][0x6C]&&!fixture::items[0][0][0x74]&&fixture::items[1][0][0x6C]==1);fixture::items[1][0][0x6C]=0;
    PrepareRetirement();W(P(allocation)+4,1);fixture::items[0][0][0x6C]=1;
    assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Refused&&!graphReleases); // Never reset used catalog item by hand.
    // A flare that was lit: its timer ends with its graph, whose final release is the proof. No partner is kept out for it.
    PrepareRetirement();W(P(allocation)+4,1);aimp::leases[0].timerStarted=true;
    assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Ready&&graphReleases==1&&!aimp::leases[0].timerStarted);
    PrepareRetirement();W(P(allocation)+4,1);W(P(root)+12,9);
    assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Refused&&!graphReleases);
    PrepareRetirement();W(P(allocation)+4,1);W(aimp::base+0x134EF3C,456);
    assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Refused&&!graphReleases);
    PrepareRetirement();W(P(allocation)+4,1);assert(aimp::FullPlayerHeldFinalizeRetirement(proof)==R::Ready);
    consumedSerial=8;++generation;++context.generation;
    assert(!aimp::FullPlayerHeldRebindRetired(context,P(catalogs[0]),8)); // Catalog generation incarnation is unproved.
}
void NewCatalogLifetime(){
    std::memcpy(newItems,fixture::items,sizeof(newItems));std::memcpy(newCatalogs,catalogs,sizeof(newCatalogs));
    std::memset(newWorld,0,sizeof(newWorld));std::memset(newBodies,0,sizeof(newBodies));std::memset(newInventory,0,sizeof(newInventory));
    for(unsigned side=0;side<2;++side){W(P(newCatalogs[side])+4,uint32_t(P(newNodes[side][0])));
        W(P(newCatalogs[side])+8,uint32_t(P(newNodes[side][aimp::inventory_held::Count-1])));
        for(unsigned i=0;i<aimp::inventory_held::Count;++i){const auto node=P(newNodes[side][i]);
            W(node,uint32_t(P(newItems[side][i])));W(node+4,i?uint32_t(P(newNodes[side][i-1])):0);
            W(node+8,i+1<aimp::inventory_held::Count?uint32_t(P(newNodes[side][i+1])):0);}}
    // Old allocations are intentionally invalid before the rebind. Only the
    // saved scalar fingerprints and completed release receipts remain usable.
    std::memset(fixture::items,0xCC,sizeof(fixture::items));std::memset(catalogs,0xCC,sizeof(catalogs));
    std::memset(root,0xCC,sizeof(root));std::memset(allocation,0xCC,sizeof(allocation));
    generation=8;context={aimp::base,P(newBodies[0]),P(newBodies[1]),P(newInventory),8,93,94};
    W(context.body+0x50,93);W(context.local+0x50,94);W(context.inventory+0x3BC0,uint32_t(context.body));
    W(aimp::base+0x12F0C88,uint32_t(P(newWorld)));W(aimp::base+0x134EF40,uint32_t(P(image)+32));
    W(aimp::base+0x134EF3C,uint32_t(P(image)+48));W(P(newWorld)+0x40,uint32_t(P(newCatalogs[1])));
    admitted.active=admitted.bound=admitted.baseline=true;admitted.verified=1;admitted.restartRequired=false;
    admitted.generation=8;admitted.actorId=93;admitted.peerId=35;admitted.epoch=46;
    consumedSerial=8;scopeSerial=8;scopeCatalog=P(newCatalogs[0]);scopeOwner=context;
}
void CrossLoadRebind(){using namespace aimp;using R=FullPlayerRetirementResult;
    PrepareRetirement();W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);
    NewCatalogLifetime();const auto reads=contextReads;
    assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8)&&contextReads==reads); // No TLS authority, no native reads.
    rebindScope=true;
    assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,9));
    assert(!FullPlayerHeldRebindCrossLoad(context,P(newCatalogs[1]),8));
    admitted.baseline=false;assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));admitted.baseline=true;
    retirementState.releasing=true;assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));retirementState.releasing=false;
    assert(!std::strcmp(FullPlayerHeldRebindRefusal(),"held_native_callback_running"));
    W(P(newItems[0][0])+0x4C,123);assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));W(P(newItems[0][0])+0x4C,0);
    assert(!std::strcmp(FullPlayerHeldRebindRefusal(),"held_new_item_not_neutral"));
    newItems[0][0][0x6C]=1;assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));newItems[0][0][0x6C]=0;
    W(P(newItems[0][0])+0xC,8);assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));W(P(newItems[0][0])+0xC,3);
    W(P(newItems[0][0])+0x14,999);assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));W(P(newItems[0][0])+0x14,100);
    W(P(newNodes[0][0]),uint32_t(P(newItems[1][0])));assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));
    W(P(newNodes[0][0]),uint32_t(P(newItems[0][0])));
    assert(retirementState.ready&&retirementState.serial==8&&leaseCount==1); // Refusals did not partially commit.
    const auto operations=grants+debits+clears+queued+graphReleases;
    assert(FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));
    assert(ready&&!retired&&!revoked.load()&&!retirementState.prepared&&!leaseCount&&catalog==scopeCatalog);
    assert(owner.body==context.body&&ownerEpoch==46&&ownerPeer==35&&aimp::items[0].item==P(newItems[0][0]));
    assert(aimp::world==P(newWorld)&&manager==P(image)+32&&pool==P(image)+48);
    assert(grants+debits+clears+queued+graphReleases==operations); // Bookkeeping only.
    assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8)); // Consumed held receipt cannot rearm twice.

    Setup();ready=false;catalog=0;itemCount=0;owner={};for(auto& item:aimp::items)item={};revoked=true;
    proof={};proof.owner=context;proof.serial=8;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
    assert(FullPlayerHeldPrepareRetirementReceipt(proof));
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);NewCatalogLifetime();rebindScope=true;
    assert(FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));
    assert(!ready&&!catalog&&!itemCount&&!leaseCount&&!retirementState.prepared&&revoked.load());
    assert(!FullPlayerHeldCatalog(context,scopeCatalog)&&ready); // Ordinary first initialization is still separate.
}
// The item in the hand at a level change: its graph outlives the retirement's own despawn and shuts down with the body. That
// shutdown asks for a despawn once more, after Prepare (543600 -> on_revert -> on_despawn). It is no fault, the own player's
// inventory is not asked, and the next level's copy takes over (refused for good).
bool __fastcall NoDespawn(void*,void*,uintptr_t*,const void*){assert(!"nothing is left to despawn");return false;}
void ShutdownOfTheItemInTheHand(){using namespace aimp;using R=FullPlayerRetirementResult;
    PrepareRetirement();originalDespawn=reinterpret_cast<Spawn>(&NoDespawn);
    std::memset(entity,0,sizeof(entity));W(P(entity)+8,uint32_t(P(allocation)));W(P(entity)+0x14,uint32_t(base+0xE23078));
    assert(aimp::DespawnHeld(entity+0x14,nullptr,nullptr,nullptr)&&!fault.why);
    W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);
    NewCatalogLifetime();rebindScope=true;assert(FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8)&&ready&&!retired&&!fault.why);
    // One that still has its runtime was not despawned: that is one.
    PrepareRetirement();W(P(entity)+8,uint32_t(P(allocation)));W(P(entity)+0x20,uint32_t(P(runtime)));
    assert(!aimp::DespawnHeld(entity+0x14,nullptr,nullptr,nullptr)&&!std::strcmp(fault.why,"held_despawn_lifetime_changed"));
    std::memset(entity,0,sizeof(entity));
}
// Whatever the retired copy's bookkeeping still says, the next level's copy starts with the new catalog, empty.
void TheLastCopyNeverDecides(){using namespace aimp;using R=FullPlayerRetirementResult;
    for(unsigned kind=0;kind<9;++kind){
        PrepareRetirement();W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);NewCatalogLifetime();rebindScope=true;
        if(kind==0)fault="held_despawn_lifetime_changed";
        if(kind==1)retirementState.remaining=1;
        if(kind==2)retirementCompleted[0]=false;
        if(kind==3)leases[0].timerPending=true;
        if(kind==4)retirementState.released=0;
        if(kind==5)retired=false;
        if(kind==6)++retirementDefinitions[0].key;
        if(kind==7)leases[0].strong=1;              // unreadable: forgotten, never released or read
        if(kind==8)retirementState.failed=true;
        assert(*HeldLeftover()||kind==6);
        const auto operations=grants+debits+clears+queued+graphReleases;
        assert(FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));
        assert(ready&&!retired&&!revoked.load()&&!fault.why&&!leaseCount&&!leases[0].strong&&catalog==scopeCatalog&&Current(true));
        assert(grants+debits+clears+queued+graphReleases==operations);
    }
    // The same world keeps its exact proof.
    PrepareRetirement();W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);consumedSerial=8;
    ++context.id;admitted.actorId=context.id;W(context.body+0x50,context.id);W(context.inventory+0x3BC0,uint32_t(context.body));
    leases[0].strong=1;assert(!FullPlayerHeldRebindRetired(context,P(catalogs[0]),8)&&!std::strcmp(FullPlayerHeldRebindRefusal(),"held_graph_not_released"));
    leases[0].strong=0;fixture::items[0][0][0x6C]=1;
    assert(!FullPlayerHeldRebindRetired(context,P(catalogs[0]),8)&&!std::strcmp(FullPlayerHeldRebindRefusal(),"held_catalog_not_neutral"));
    fixture::items[0][0][0x6C]=0;fault="held_despawn_lifetime_changed";
    assert(FullPlayerHeldRebindRetired(context,P(catalogs[0]),8)&&!fault.why);
}
// A copy that never took the catalog over goes without it, and the next level's one takes over as if nothing had been.
void RetirementWithoutACatalog(){using namespace aimp;using R=FullPlayerRetirementResult;
    PrepareRetirement();W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);NewCatalogLifetime();
    proof={};proof.owner=context;proof.serial=9;proof.manager=P(image)+32;proof.pool=P(image)+48;proof.world=P(newWorld);
    auto wrong=proof;wrong.world=P(world);assert(!FullPlayerHeldPrepareWithoutCatalog(wrong));
    leases[0].strong=1;assert(!FullPlayerHeldPrepareWithoutCatalog(proof));leases[0].strong=0;
    assert(FullPlayerHeldPrepareWithoutCatalog(proof)&&retirementState.absent&&retirementState.serial==9);
    assert(FullPlayerHeldRetireReady()&&!Current(false));
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready&&FullPlayerHeldRetirementRead().ready);
    consumedSerial=9;assert(!FullPlayerHeldRebindRetired(context,P(newCatalogs[0]),9)&&!std::strcmp(FullPlayerHeldRebindRefusal(),"held_catalog_left_behind"));
    generation=9;context.generation=9;++context.id;admitted.generation=9;admitted.actorId=context.id;W(context.body+0x50,context.id);
    scopeSerial=9;scopeOwner=context;rebindScope=true;
    assert(FullPlayerHeldRebindCrossLoad(context,scopeCatalog,9)&&ready&&!retired&&Current(true));
}
void FailedConstructionCleanup(){using namespace aimp;using R=FullPlayerRetirementResult;
    PrepareRetirement();W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);
    NewCatalogLifetime();rebindScope=true;admitted={};
    assert(!FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8)); // Ordinary rebind still needs baseline.
    cleanupScope=true;
    const auto nativeCalls=grants+debits+clears+queued+graphReleases;
    assert(FullPlayerHeldRebindCrossLoad(context,scopeCatalog,8));
    assert(ready&&retired&&revoked.load()&&!ownerPeer&&!ownerEpoch&&!leaseCount&&!retirementState.prepared);
    assert(!Current(true)&&Current(false)&&grants+debits+clears+queued+graphReleases==nativeCalls);
    proof={};proof.owner=context;proof.serial=9;proof.manager=P(image)+32;proof.pool=P(image)+48;proof.world=P(newWorld);
    assert(FullPlayerHeldPrepareRetirementReceipt(proof)&&retirementState.serial==9);
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);

    PrepareRetirement();W(P(allocation)+4,1);assert(FullPlayerHeldFinalizeRetirement(proof)==R::Ready);
    consumedSerial=8;++context.id;W(context.body+0x50,context.id);W(context.inventory+0x3BC0,uint32_t(context.body));admitted={};
    assert(!FullPlayerHeldRebindRetired(context,P(catalogs[0]),8));
    assert(FullPlayerHeldAdoptRetiredForCleanup(context,P(catalogs[0]),8));
    assert(ready&&retired&&revoked.load()&&!ownerPeer&&!ownerEpoch&&Current(false)&&!Current(true));
    proof={};proof.owner=context;proof.serial=9;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
    assert(FullPlayerHeldPrepareRetirementReceipt(proof)&&retirementState.serial==9);
}
}
namespace aimp {
bool DeviceScreensPartnersTerminal(){return false;}
bool FullPlayerCatalogLifetimeRebindScope(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& c){
    return fixture::rebindScope&&serial==fixture::scopeSerial&&catalog==fixture::scopeCatalog&&Same(c,fixture::scopeOwner);}
bool FullPlayerCatalogLifetimeRetirementScope(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& c){
    return fixture::cleanupScope&&FullPlayerCatalogLifetimeRebindScope(serial,catalog,c);}
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt& p){return fixture::proofCurrent&&p.serial==fixture::proof.serial;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){FullPlayerRetirementSnapshot s;s.consumedSerial=fixture::consumedSerial;return s;}
namespace full_player_equipment {
bool RegisterGraphLifetime(const FullPlayerNativeContext&,const Root&){return true;}
ReleaseCheck GraphReference(const FullPlayerNativeContext&,const Root& root,uintptr_t strong){return FinalReference(root,strong,Read);}
FullPlayerRetirementResult ReleaseFinalGraph(const FullPlayerRetirementReceipt&,const Root&,uintptr_t& handle,FullPlayerEquipmentRetirementSnapshot*){
    ++fixture::graphReleases;assert(FullPlayerHeldRetirementRead().releasing);
    assert(FullPlayerHeldFinalizeRetirement(fixture::proof)==FullPlayerRetirementResult::Pending);
    handle=0;return FullPlayerRetirementResult::Ready; // Equipment fixture covers exact native allocator-return boundary.
}
}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){++fixture::contextReads;out=fixture::context;return fixture::generation==out.generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::admitted;}
uintptr_t FullPlayerCopyPrivateInput(uintptr_t){return 0;}
bool FullPlayerOwnershipEnterHeld(uintptr_t){return false;}
void FullPlayerOwnershipLeaveHeld(){}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
int main(){fixture::RetainedHeldGraphReceipt();fixture::CrossLoadRebind();fixture::FailedConstructionCleanup();fixture::ShutdownOfTheItemInTheHand();fixture::TheLastCopyNeverDecides();fixture::RetirementWithoutACatalog();std::puts("PREPARED candidate held retirement and cross-load fixture PASS");}
namespace aimp::private_hiding_graph {void NoteAbandoned(uintptr_t){}}   // the image of a joining friend leaves these out (fresh_checkpoint.cpp)
