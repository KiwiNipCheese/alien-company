#include "full_player_catalog_test_stubs.h"
// Prepared source fixture: real adapter with native-operation doubles. This
// does not establish retail graph creation, throw behavior or peer validation.
#include "../src/game/full_player_held.cpp"
#include "full_player_heal_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace fixture {
alignas(16) unsigned char image[0x134EF48+sizeof(CRITICAL_SECTION)],world[128];
alignas(16) unsigned char bodies[2][0x3B00],service[0x400],controllers[2][0x1600],inventories[2][0x3D24];
alignas(16) unsigned char catalogs[2][0xD0],items[2][aimp::inventory_held::Count][0x7C],nodes[2][aimp::inventory_held::Count][12];
alignas(16) unsigned char root[64],allocation[32],entity[64],runtime[0xC8],parent[32],timer[64];
aimp::FullPlayerNativeContext context;aimp::FullPlayerRemoteSnapshot admitted;
uint32_t generation=7;unsigned grants=0,debits=0,clears=0,queued=0,redraws=0,windows=0;int windowDepth=0;bool initialized=false;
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
// 373A90: the current item (+3BEC) is selected again unless a selection is already queued.
void __fastcall Redraw(void* inventory,void*){assert(P(inventory)==context.inventory);if(inventories[0][0x3BF4])return;++redraws;
    W(P(inventory)+0x3BF0,aimp::Word(P(inventory)+0x3BEC));inventories[0][0x3BF4]=aimp::Word(P(inventory)+0x3BEC)!=0;}
unsigned detaches=0,takes=0;
void __fastcall DetachDouble(void* controller,void*,unsigned slot,unsigned notify){assert(P(controller)==P(controllers[0])&&slot==9&&!notify);++detaches;
    const auto runtime=aimp::Word(P(controller)+9*4);if(runtime)W(runtime+0x28,0);W(P(controller)+9*4,0);}
bool __fastcall TakeDouble(void* selection,void*,uintptr_t item){assert(P(selection)==P(service)+0x3EC&&aimp::Word(P(selection))==P(service)&&
    aimp::Word(context.inventory+0x3BEC)==item&&!aimp::Word(context.inventory+0x3BF0)&&!aimp::Word(P(controllers[0])+9*4));++takes;return true;}
bool OpenWindow(uintptr_t body){assert(body==context.body);++windows;++windowDepth;return true;}
void CloseWindow(){assert(windowDepth==1);--windowDepth;}
// 126E50/126F50: the remaining time is stored only while the owner is locally owned (spec+1F, the open window).
float notified=0;
bool __fastcall Notifier(void*,void*,uintptr_t*,const void*){if(windowDepth)std::memcpy(items[0][0]+0x70,&notified,4);return true;}
void __fastcall Commit(void* inventory,void*){assert(P(inventory)==context.inventory);W(P(inventory)+0x3BEC,aimp::Word(P(inventory)+0x3BF0));W(P(inventory)+0x3BF0,0);inventories[0][0x3BF4]=0;}
void Setup(){
    using namespace aimp;std::memset(world,0,sizeof(world));std::memset(bodies,0,sizeof(bodies));std::memset(controllers,0,sizeof(controllers));
    std::memset(inventories,0,sizeof(inventories));std::memset(catalogs,0,sizeof(catalogs));std::memset(fixture::items,0,sizeof(fixture::items));std::memset(nodes,0,sizeof(nodes));
    std::memset(root,0,sizeof(root));std::memset(allocation,0,sizeof(allocation));std::memset(entity,0,sizeof(entity));std::memset(runtime,0,sizeof(runtime));std::memset(parent,0,sizeof(parent));
    base=P(image);installed=true;ready=retired=false;revoked=true;fault=nullptr;leaseCount=itemCount=0;owner={};ownerPeer=ownerEpoch=0;
    for(auto& lease:leases)lease={};for(auto& item:aimp::items)item={};generation=7;grants=debits=clears=queued=redraws=windows=0;windowDepth=0;
    if(!initialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));initialized=true;}
    W(base+0x134EF40,uint32_t(P(image)));W(base+0x134EF3C,uint32_t(P(image)+16));W(base+0x12F0C88,uint32_t(P(world)));
    context={base,P(bodies[0]),P(bodies[1]),P(inventories[0]),7,91,92};
    W(P(bodies[0])+0x50,91);W(P(bodies[1])+0x50,92);
    for(unsigned side=0;side<2;++side){W(P(bodies[side])+0x1100,uint32_t(P(controllers[side])));W(P(controllers[side])+0x1528,uint32_t(P(bodies[side])));
        W(P(inventories[side])+0x3BC0,uint32_t(P(bodies[side])));W(P(catalogs[side]),uint32_t(base+0xEF3EA4));W(P(catalogs[side])+0x48,inventory_held::Count);
        W(P(catalogs[side])+4,uint32_t(P(nodes[side][0])));W(P(catalogs[side])+8,uint32_t(P(nodes[side][inventory_held::Count-1])));
        for(unsigned i=0;i<inventory_held::Count;++i){const auto item=P(fixture::items[side][i]),node=P(nodes[side][i]);const auto& definition=inventory_held::Definitions[i];
            W(item,uint32_t(base+(i==12?0xEF4050:0xEF3980)));W(item+0xC,i==12?7:0);W(item+8,uint32_t(P(definition.name)));W(item+0x14,100+i);W(item+0x1C,definition.limit);
            if(i==12)W(item+0x78,50u|(75u<<16));
            W(node,uint32_t(item));W(node+4,i?uint32_t(P(nodes[side][i-1])):0);W(node+8,i+1<inventory_held::Count?uint32_t(P(nodes[side][i+1])):0);}}
    W(P(world)+0x40,uint32_t(P(catalogs[1])));W(P(world)+0x44,uint32_t(P(inventories[1])));
    admitted={};admitted.active=admitted.bound=admitted.baseline=true;admitted.verified=1;admitted.actorId=91;admitted.generation=7;admitted.peerId=33;admitted.epoch=44;
    nativeIndex=reinterpret_cast<aimp::Index>(&fixture::Index);nativeCount=reinterpret_cast<aimp::Count>(&fixture::Count);
    nativeGrant=reinterpret_cast<aimp::Grant>(&fixture::Grant);nativeDebit=reinterpret_cast<aimp::Debit>(&fixture::Debit);nativeClear=reinterpret_cast<aimp::ClearRow>(&fixture::Clear);
    nativeQueue=reinterpret_cast<aimp::Queue>(&fixture::Queue);nativeCommit=reinterpret_cast<aimp::CommitQueue>(&fixture::Commit);nativeRedraw=reinterpret_cast<aimp::CommitQueue>(&fixture::Redraw);
    detaches=takes=0;nativeDetach=reinterpret_cast<aimp::Detach>(&fixture::DetachDouble);nativeTake=reinterpret_cast<aimp::TakeItem>(&fixture::TakeDouble);
    queuedLag=takeLag=giveLag=staleLag=selectionLag={};ownerLit=false;ownerHolds=false;
    originalNotifyRemaining=originalNotifyExpired=reinterpret_cast<aimp::Spawn>(&fixture::Notifier);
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
    // Its owner's flare is out while the copy's still burns: waited for, not a failure and nothing written (it ended a session). Its "flags" mismatch is what lets a newer revision pass this one over.
    {auto out=wanted;out.flags=0;out.remainingSeconds=0;waiting=false;assert(!aimp::FullPlayerHeldApply(context,out,waiting,2)&&waiting&&grants==1&&debits==1);
     assert(!aimp::FullPlayerHeldReadback(context,out,2)&&!std::strcmp(aimp::FullPlayerHeldMismatch(context,out,2),"flags"));}
    fixture::items[0][0][0x74]=1;const float zero=0;std::memcpy(fixture::items[0][0]+0x70,&zero,4);
    assert(aimp::FullPlayerHeldReadback(context,wanted,31)); // Original expiry callback outcome, no timer rewrite.
}
// The source puts its held item away for a weapon and takes it out again (heal_client): the
// item stays current (+3BEC), which 373AC0 ignores, so the copy must queue the native redraw, once, after its GIVE.
void RedrawCurrentItem(){Setup();aimp::FullPlayerHeldState wanted;
    assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));wanted.itemKey=112;
    const auto item=uint32_t(P(fixture::items[0][12]));W(context.inventory+0x3BEC,item);W(context.inventory+0x3BCC,uint32_t(P(allocation)));
    auto& lease=aimp::leases[0];aimp::leaseCount=1;lease.strong=P(allocation);lease.root={uint32_t(P(allocation)),uint32_t(P(root)),8};
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(root)));W(P(root)+12,8);
    bool waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&!queued&&!redraws); // Its GIVE is on the way.
    lease.given=true;waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&!queued&&redraws==1);
    assert(aimp::Word(context.inventory+0x3BF0)==item&&!std::strcmp(aimp::FullPlayerHeldMismatch(context,wanted),"item"));
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&redraws==1); // The native selection owns it now.
}
// Item 0 (the flare) is in the copy's hand: runtime, graph and selection as native drawing leaves them.
void FlareInHand(){auto& lease=aimp::leases[0];aimp::leaseCount=1;lease.strong=P(allocation);lease.root={uint32_t(P(allocation)),uint32_t(P(root)),8};lease.given=true;
    lease.entity=P(entity);lease.runtime=P(runtime);lease.pair[0]=4;lease.pair[1]=5;const auto item=uint32_t(P(fixture::items[0][0]));
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(root)));W(P(root)+12,8);
    W(P(entity)+8,uint32_t(P(allocation)));W(P(entity),uint32_t(aimp::base+0xE23410));W(P(entity)+0x14,uint32_t(aimp::base+0xE23078));W(P(entity)+0x20,uint32_t(P(runtime)));
    W(P(runtime)+0x14,4);W(P(runtime)+0x18,5);W(P(runtime)+0x28,uint32_t(context.body));W(P(runtime)+0x2C,context.id);W(P(runtime)+0x44,item);W(P(runtime)+0x48,9);
    W(P(controllers[0])+0x150C,9);W(P(controllers[0])+9*4,uint32_t(P(runtime)));W(context.inventory+0x3BC8,item);W(context.inventory+0x3BEC,item);W(context.inventory+0x3BCC,uint32_t(P(allocation)));}
// Its owner has a weapon out: neither the copy's own queued redraw nor a flare that only the copy has lit keeps it back.
void WeaponOut(){Setup();aimp::FullPlayerHeldState wanted;assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));
    wanted.itemKey=100;FlareInHand();const auto item=uint32_t(P(fixture::items[0][0]));fixture::items[0][0][0x6C]=1;const float left=60;std::memcpy(fixture::items[0][0]+0x70,&left,4);
    W(context.inventory+0x3BF0,item);inventories[0][0x3BF4]=1;inventories[0][0x3BE9]=1;W(context.inventory+0x3BE0,item);inventories[0][0x3BE8]=1;
    assert(!aimp::FullPlayerHeldThrowDue(context,wanted));   // nobody threw it
    bool waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting,0,1)&&!waiting&&detaches==1&&!queued&&!redraws);
    for(auto at:{0x3BECu,0x3BF0u,0x3BE0u})assert(!aimp::Word(context.inventory+at));
    assert(!inventories[0][0x3BF4]&&!inventories[0][0x3BE9]&&!inventories[0][0x3BE8]&&!aimp::ownerHolds.load());
    assert(aimp::FullPlayerHeldReadback(context,wanted,0,1)&&!std::strcmp(aimp::FullPlayerHeldMismatch(context,wanted),"item"));
    wanted.items[0].count=2;waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting,0,1)&&!waiting&&grants==1);   // the counts are its owner's all the same
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&queued==1&&aimp::ownerHolds.load());          // taken out again: a new one
    // Burning in both (its owner's motion tracker is up): it stays.
    Setup();FlareInHand();fixture::items[0][0][0x6C]=1;std::memcpy(fixture::items[0][0]+0x70,&left,4);W(context.inventory+0x3BE0,item);inventories[0][0x3BE8]=1;
    assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));wanted.itemKey=100;wanted.flags=1;wanted.remainingSeconds=60;
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting,0,6)&&!waiting&&!detaches&&aimp::Word(context.inventory+0x3BE0)==item&&inventories[0][0x3BE8]);
}
// In the hand of both, lit or used on the copy alone: after kFollowMs it goes and is drawn anew.
void MarkedItemDrawnAnew(){Setup();aimp::FullPlayerHeldState wanted;assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));
    wanted.itemKey=100;FlareInHand();fixture::items[0][0][0x6C]=1;const float left=60;std::memcpy(fixture::items[0][0]+0x70,&left,4);
    bool waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&!detaches);
    aimp::staleLag.since=GetTickCount()-aimp::full_player_held::kFollowMs;waiting=false;
    assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&detaches==1&&!redraws);
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&redraws==1);
    // Its owner had one burning and has a fresh one now: that one was thrown, and the copy's own throw is waited for.
    Setup();FlareInHand();fixture::items[0][0][0x6C]=1;std::memcpy(fixture::items[0][0]+0x70,&left,4);auto lit=wanted;lit.flags=1;lit.remainingSeconds=60;
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,lit,waiting));assert(aimp::FullPlayerHeldThrowDue(context,wanted));
}
// A queued item the copy's action service leaves alone is taken for it; another one than its owner's is dropped.
void QueuedItemTaken(){Setup();aimp::FullPlayerHeldState wanted;assert(aimp::FullPlayerHeldCapture(P(inventories[1]),P(bodies[1]),wanted));wanted.itemKey=112;
    const auto item=uint32_t(P(fixture::items[0][12]));std::memset(service,0,sizeof(service));W(P(service),uint32_t(aimp::base+0xEB19F0));W(P(service)+0x24,uint32_t(context.body));
    W(P(service)+0x3EC,uint32_t(P(service)));W(context.body+0x3AD0,uint32_t(P(service)));
    bool waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&queued==1);
    waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&!takes);
    aimp::takeLag.since=GetTickCount()-aimp::full_player_held::kTakeMs;waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&takes==1&&aimp::Word(context.inventory+0x3BEC)==item);
    W(context.inventory+0x3BF0,uint32_t(P(fixture::items[0][3])));inventories[0][0x3BF4]=1;waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&takes==1);
    aimp::takeLag.since=GetTickCount()-aimp::full_player_held::kFollowMs;waiting=false;assert(!aimp::FullPlayerHeldApply(context,wanted,waiting)&&waiting&&takes==1&&!aimp::Word(context.inventory+0x3BF0));
}
void NotifierWindow(){Setup();
    auto& lease=aimp::leases[0];aimp::leaseCount=1;lease.strong=P(allocation);lease.root={uint32_t(P(allocation)),uint32_t(P(root)),8};
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(root)));W(P(root)+12,8);
    std::memset(timer,0,sizeof(timer));notified=42;float stored=0;
    aimp::NotifyRemaining(timer+0x14,nullptr,nullptr,nullptr); // A graph that is not the copy's: no window.
    std::memcpy(&stored,fixture::items[0][0]+0x70,4);assert(!windows&&stored==0);
    W(P(timer)+8,uint32_t(P(allocation)));aimp::NotifyRemaining(timer+0x14,nullptr,nullptr,nullptr);
    std::memcpy(&stored,fixture::items[0][0]+0x70,4);assert(windows==1&&!windowDepth&&stored==42);
    aimp::NotifyExpired(timer+0x14,nullptr,nullptr,nullptr);assert(windows==2&&!windowDepth);
    aimp::FullPlayerHeldClear();aimp::NotifyRemaining(timer+0x14,nullptr,nullptr,nullptr);assert(windows==2); // Revoked copy.
}
}
namespace aimp {
bool DeviceScreensPartnersTerminal(){return false;}
// Existing held-item behavior does not manufacture native retirement proof.
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt&){return false;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return {};}
namespace full_player_equipment {
bool RegisterGraphLifetime(const FullPlayerNativeContext&,const Root&){return true;}
ReleaseCheck GraphReference(const FullPlayerNativeContext&,const Root& root,uintptr_t strong){return FinalReference(root,strong,Read);}
FullPlayerRetirementResult ReleaseFinalGraph(const FullPlayerRetirementReceipt&,const Root&,uintptr_t&,FullPlayerEquipmentRetirementSnapshot*){return FullPlayerRetirementResult::Refused;}
}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=fixture::context;return fixture::generation==out.generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::admitted;}
uintptr_t FullPlayerCopyPrivateInput(uintptr_t){return 0;}

bool FullPlayerOwnershipEnterHeld(uintptr_t body){return fixture::OpenWindow(body);}
void FullPlayerOwnershipLeaveHeld(){fixture::CloseWindow();}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
void SelectionFollows(){namespace h=aimp::full_player_held;
    assert(h::SelectionBehind(7,7,3,0));    // a noisemaker in the hand, the spent flare still selected
    assert(h::SelectionBehind(7,7,7,1));    // selected, its draw still running
    assert(!h::SelectionBehind(7,7,7,0));   // done
    assert(!h::SelectionBehind(7,3,3,0));   // not in the hand yet: the item check says so already
    assert(!h::SelectionBehind(0,0,3,0));   // nothing wanted in the hand
    h::Lag lag;assert(!lag.Due(true,1000)&&!lag.Due(true,1000+h::kFollowMs-1)&&lag.Due(true,1000+h::kFollowMs));
    assert(!lag.Due(false,5000)&&!lag.Due(true,5001));   // over: starts again
}
int main(){SelectionFollows();fixture::InventoryAndLifetime();fixture::QueueAndAncestry();fixture::NativeActivationTimer();fixture::RedrawCurrentItem();fixture::WeaponOut();fixture::MarkedItemDrawnAnew();fixture::QueuedItemTaken();fixture::NotifierWindow();std::puts("full_player_held adapter fixture PASS");}
namespace aimp::private_hiding_graph {void NoteAbandoned(uintptr_t){}}   // the image of a joining friend leaves these out (fresh_checkpoint.cpp)
