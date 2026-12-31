// Production equipment authority/phase adapter with explicit native-operation
// doubles. No retail instructions or game process are exercised by this file.
#include "game/full_player_equipment.cpp"
namespace aimp { Config& Config::Get(){static Config config;return config;} }
#include "full_player_heal_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace {
alignas(16) unsigned char bodies[2][0x5000],controllers[2][0x1600],weapons[2][0x200],entity[64],allocation[32];
alignas(16) unsigned char temporary[0x40];
alignas(16) unsigned char image[0x134EF48+sizeof(CRITICAL_SECTION)],inventories[2][0x3D24],world[128],items[2][128];
alignas(16) unsigned char ammoItems[2][0x58],catalog[0xD0],catalogNodes[2][12];
alignas(16) unsigned char materialItems[2][aimp::inventory_material::Count][0x50],materialNodes[2][aimp::inventory_material::Count][12];
uint32_t generation=7;unsigned ammoCalls=0,selectCalls=0,detachCalls=0;
unsigned restoreCalls=0,restoreSlot=0;bool restoreWithAmmo=false;
unsigned reserveCalls=0,foreignReserveCalls=0,foreignTotalCalls=0;bool criticalInitialized=false;
bool reenterReserve=false;
bool hidingCurrent=true,heldReadback=true;const char* heldApplyProblem=nullptr;unsigned lastOwnerSlot=99;
bool retirementProof=true,heldRetirementReady=true,retainDuringRelease=false,wrongFreeCaller=false;
bool catalogScope=false,cleanupScope=false,catalogClaim=true;uint64_t leftSerial=0;
unsigned crossHeldCalls=0;
unsigned graphAssignCalls=0,graphFreeCalls=0,contextReads=0;
unsigned shutdownCalls=0;bool incompleteShutdown=false,reenterShutdown=false;
aimp::FullPlayerRetirementReceipt proof;
uint64_t consumedSerial=0;
bool reserveFixture=false;unsigned catalogCalls=0,grantCalls=0,clearCalls=0,kindCalls=0;
aimp::FullPlayerNativeContext context;aimp::FullPlayerRemoteSnapshot admitted;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t value){std::memcpy(reinterpret_cast<void*>(at),&value,4);}
void __fastcall AmmoDouble(void* weapon,void*,uint32_t ammo){assert(P(weapon)==P(weapons[0]));++ammoCalls;W(P(weapon)+0xE0,ammo);}
void __fastcall SelectDouble(void* controller,void*,unsigned slot,unsigned drawn,unsigned skip){
    assert(P(controller)==P(controllers[0])&&!skip);++selectCalls;W(P(controller)+0x150C,slot);W(P(controller)+0x1510,drawn);
}
void __fastcall DetachDouble(void* controller,void*,unsigned slot,unsigned notify){
    assert(P(controller)==P(controllers[0])&&slot<7&&!notify);assert(aimp::removingBody==context.body);
    const auto runtime=aimp::Word(P(controller)+4*slot);assert(runtime);
    ++detachCalls;W(P(controller)+4*slot,0);W(runtime+0x28,0);W(P(controller)+0x1510,0);
}
bool __fastcall RestoreDouble(void* inventory,void*,uintptr_t body,unsigned slot,unsigned one,const uint32_t* ammo){
    assert(P(inventory)==context.inventory&&body==context.body&&slot<7&&one==1);
    ++restoreCalls;restoreSlot=slot;restoreWithAmmo=ammo!=nullptr;return true;
}
uint32_t __fastcall InventoryAmmoDouble(void* inventory,void*,uintptr_t asset,uint32_t count,uint32_t kind,unsigned consume){
    assert((P(inventory)==context.inventory||(reserveFixture&&P(inventory)==P(inventories[1])))&&asset==P(items[0])&&kind==3&&consume<=1);
    const auto* section=reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48);
    assert(P(section->OwningThread)==GetCurrentThreadId()&&section->RecursionCount>0);
    if(reenterReserve){reenterReserve=false;assert(aimp::TotalAmmoForWeapon(weapons[0],nullptr)==18);}
    ++reserveCalls;const auto current=aimp::Word(P(inventory)+0x70),amount=current<count?current:count;
    if(consume){W(P(inventory)+0x70,current-amount);
        if(reserveFixture&&current==amount){W(P(ammoItems[0])+0x4C,0);W(P(inventory)+0x68,0);}}
    return amount;
}
void* __fastcall CatalogConstructDouble(void* self,void*){++catalogCalls;std::memset(self,0,0xD0);W(P(self),uint32_t(aimp::base+0xEF3EA4));return self;}
void __fastcall CatalogLoadDouble(void* self,void*){
    W(P(self)+0x48,10);W(P(self)+4,uint32_t(P(catalogNodes[0])));W(P(self)+8,uint32_t(P(materialNodes[0][8])));
    W(P(catalogNodes[0]),uint32_t(P(ammoItems[0])));W(P(catalogNodes[0])+8,uint32_t(P(materialNodes[0][0])));W(P(materialNodes[0][0])+4,uint32_t(P(catalogNodes[0])));
}
bool __fastcall GrantAmmoDouble(void* inventory,void*,uintptr_t item,uint32_t count){
    assert(P(inventory)==context.inventory&&count&&count<=100);++grantCalls;unsigned row=0;
    if(item!=P(ammoItems[0])){assert(aimp::privateMaterialGrant);bool found=false;
        for(unsigned i=0;i<aimp::inventory_material::Count;++i)if(item==P(materialItems[0][i])){row=i+1;found=true;}assert(found);}
    W(P(inventory)+0x68+20*row,uint32_t(item));W(P(inventory)+0x70+20*row,aimp::Word(P(inventory)+0x70+20*row)+count);W(item+0x4C,uint32_t(P(inventory)+0x68+20*row));return true;
}
void __fastcall ClearAmmoDouble(void* inventory,void*,unsigned row){
    assert(P(inventory)==context.inventory&&row<34);++clearCalls;const auto item=aimp::Word(P(inventory)+0x68+20*row);
    W(item+0x4C,0);W(P(inventory)+0x68+20*row,0);W(P(inventory)+0x70+20*row,0);
}
int __fastcall ItemIndexDouble(void* inventory,void*,uintptr_t item){for(unsigned i=0;i<34;++i)if(aimp::Word(P(inventory)+0x68+20*i)==item)return int(i);return -1;}
uint32_t __fastcall ItemCountDouble(void* inventory,void*,int row){assert(row>=0&&row<34);return aimp::Word(P(inventory)+0x70+20*row);}
uint32_t __fastcall GatingLevelDouble(void* inventory,void*,unsigned tool){assert(tool<8);return aimp::Word(P(inventory)+0x374+8*tool);}
bool __fastcall GatingHasDouble(void* inventory,void*,unsigned tool){assert(tool<8);return *(reinterpret_cast<uint8_t*>(inventory)+0x378+8*tool)!=0;}
void __fastcall GatingGrantDouble(void* inventory,void*,unsigned tool){assert(P(inventory)==context.inventory&&tool<8);*(reinterpret_cast<uint8_t*>(inventory)+0x378+8*tool)=1;}
void __fastcall GatingSetDouble(void* inventory,void*,unsigned tool,uint32_t level){assert(P(inventory)==context.inventory&&tool<8&&level<=3);W(P(inventory)+0x374+8*tool,level);}
uint32_t __fastcall ItemRemoveDouble(void* inventory,void*,uintptr_t item,unsigned one){assert(one==1);const int row=ItemIndexDouble(inventory,nullptr,item);assert(row>=0);
    const auto count=ItemCountDouble(inventory,nullptr,row);assert(count);W(P(inventory)+0x70+20*row,count-1);
    if(count==1){W(item+0x4C,0);W(P(inventory)+0x68+20*row,0);}return count==1;}
bool __fastcall KindDouble(void* weapon,void*,uint32_t kind){++kindCalls;W(P(weapon)+0xD0,kind);W(P(weapon)+0xE0,0);return true;}
void Phase(){EnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));aimp::RemotePhase(context);LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));}
uint32_t __fastcall ForeignReserveDouble(void*,void*,uint32_t,uint32_t count,unsigned){++foreignReserveCalls;return count;}
uint32_t __fastcall ForeignTotalDouble(void*,void*){++foreignTotalCalls;return 41;}
void Setup(){
    aimp::FullPlayerEquipmentClear();std::memset(bodies,0,sizeof(bodies));std::memset(controllers,0,sizeof(controllers));
    std::memset(weapons,0,sizeof(weapons));std::memset(entity,0,sizeof(entity));std::memset(allocation,0,sizeof(allocation));
    std::memset(inventories,0,sizeof(inventories));std::memset(items,0,sizeof(items));
    aimp::base=P(image);aimp::installed=true;aimp::expectedSourceEpoch=1;generation=7;ammoCalls=selectCalls=detachCalls=0;
    restoreCalls=restoreSlot=0;restoreWithAmmo=false;
    reserveCalls=foreignReserveCalls=foreignTotalCalls=0;reenterReserve=false;hidingCurrent=heldReadback=true;
    reserveFixture=false;catalogCalls=grantCalls=clearCalls=kindCalls=0;
    aimp::catalogAttempted=aimp::catalogReady=aimp::catalogRetired=false;aimp::reserveRetirement=false;aimp::catalogOwner={};aimp::privateAmmoCount=0;
    aimp::privateMaterialCount=aimp::inventory_material::Count;aimp::privateMaterialGrant=false;
    for(auto& item:aimp::privateAmmo)item={};std::memset(aimp::privateCatalog,0,aimp::CatalogBytes);
    std::memset(ammoItems,0,sizeof(ammoItems));std::memset(catalog,0,sizeof(catalog));std::memset(catalogNodes,0,sizeof(catalogNodes));
    std::memset(materialItems,0,sizeof(materialItems));std::memset(materialNodes,0,sizeof(materialNodes));
    for(unsigned side=0;side<2;++side)for(unsigned i=0;i<aimp::inventory_material::Count;++i){
        const auto item=P(materialItems[side][i]),node=P(materialNodes[side][i]);const auto& definition=aimp::inventory_material::Definitions[i];
        W(item,uint32_t(aimp::base+0xEF3920));W(item+8,uint32_t(reinterpret_cast<uintptr_t>(definition.name)));W(item+0x14,1000+i);W(item+0x1C,definition.limit);
        materialItems[side][i][0x21]=definition.crafting;W(node,uint32_t(item));W(node+4,i?uint32_t(P(materialNodes[side][i-1])):0);
        W(node+8,i+1<aimp::inventory_material::Count?uint32_t(P(materialNodes[side][i+1])):0);
        if(!side)aimp::privateMaterials[i]={item,1000+i,i};
    }
    W(P(catalog),uint32_t(aimp::base+0xEF3EA4));W(P(catalog)+0x48,9);W(P(catalog)+4,uint32_t(P(materialNodes[1][0])));W(P(catalog)+8,uint32_t(P(materialNodes[1][8])));
    if(!criticalInitialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));criticalInitialized=true;}
    W(aimp::base+0x134EF40,uint32_t(P(image)));W(aimp::base+0x12F0C88,uint32_t(P(world)));
    W(P(world)+0x44,uint32_t(P(inventories[1])));
    W(P(world)+0x40,uint32_t(P(catalog)));
    aimp::nativeSetAmmo=reinterpret_cast<aimp::SetAmmo>(&AmmoDouble);aimp::nativeSelect=reinterpret_cast<aimp::SelectItem>(&SelectDouble);
    aimp::nativeDetach=reinterpret_cast<aimp::DetachItem>(&DetachDouble);
    aimp::nativeRestoreItem=reinterpret_cast<aimp::RestoreItem>(&RestoreDouble);
    aimp::nativeInventoryAmmo=reinterpret_cast<aimp::InventoryAmmo>(&InventoryAmmoDouble);
    aimp::nativeCatalogConstruct=reinterpret_cast<aimp::CatalogConstruct>(&CatalogConstructDouble);aimp::nativeCatalogLoad=reinterpret_cast<aimp::CatalogLoad>(&CatalogLoadDouble);
    aimp::nativeGrantAmmo=reinterpret_cast<aimp::GrantAmmo>(&GrantAmmoDouble);aimp::nativeClearInventoryRow=reinterpret_cast<aimp::ClearInventoryRow>(&ClearAmmoDouble);
    aimp::nativeSelectAmmoKind=reinterpret_cast<aimp::SelectAmmoKind>(&KindDouble);
    aimp::nativeInventoryIndex=reinterpret_cast<aimp::InventoryIndex>(&ItemIndexDouble);aimp::nativeInventoryCount=reinterpret_cast<aimp::InventoryCount>(&ItemCountDouble);
    aimp::nativeGatingLevel=reinterpret_cast<aimp::GatingLevel>(&GatingLevelDouble);aimp::nativeGatingHas=reinterpret_cast<aimp::GatingHas>(&GatingHasDouble);
    aimp::nativeGatingGrant=reinterpret_cast<aimp::GatingGrant>(&GatingGrantDouble);aimp::nativeGatingSetLevel=reinterpret_cast<aimp::GatingSetLevel>(&GatingSetDouble);
    aimp::originalRemoveInventory=reinterpret_cast<aimp::RemoveInventory>(&ItemRemoveDouble);
    aimp::originalReserveAmmo=reinterpret_cast<aimp::ReserveAmmo>(&ForeignReserveDouble);
    aimp::originalTotalAmmo=reinterpret_cast<aimp::TotalAmmo>(&ForeignTotalDouble);
    context={aimp::base,P(bodies[0]),P(bodies[1]),P(inventories[0]),7,10,1};
    admitted={};admitted.peerId=77;admitted.epoch=88;admitted.generation=7;admitted.active=admitted.bound=admitted.baseline=true;admitted.verified=1;
    for(unsigned i=0;i<2;++i){const auto body=P(bodies[i]),controller=P(controllers[i]),weapon=P(weapons[i]);
        W(weapon,uint32_t(aimp::base+0xE36E0C));
        W(body+0x50,i?1:10);W(body+0x1100,uint32_t(controller));W(controller+0x1528,uint32_t(body));
        W(controller+0x1500,uint32_t(aimp::base+0xEF7228));W(controller+0x152C,uint32_t(body+0x200));
        for(auto offset:{0x150Cu,0x1518u,0x151Cu,0x1520u,0x1524u})W(controller+offset,10);
        W(controller,uint32_t(weapon));W(weapon+0x28,uint32_t(body));W(weapon+0x2C,i?1:10);
        W(P(inventories[i])+0x3BC0,uint32_t(body));W(P(inventories[i])+0x68,uint32_t(P(items[i])));
        W(P(inventories[i])+0x70,i?97:12);W(weapon+0x44,uint32_t(P(items[i])));W(weapon+0xD0,3);
        W(weapon+0x14,123);W(weapon+0x18,456);W(weapon+0xE0,6);}
    W(P(entity),uint32_t(aimp::base+0xE23DD8));W(P(entity)+0x14,uint32_t(aimp::base+0xE23A40));W(P(entity)+12,99);W(P(entity)+0x20,uint32_t(P(weapons[0])));
    W(P(allocation)+4,2);W(P(allocation)+12,uint32_t(P(entity)));
    for(auto& lease:aimp::leases)lease={};auto& lease=aimp::leases[0];lease.strong=P(allocation);
    lease.root={uint32_t(P(allocation)),uint32_t(P(entity)),99};lease.generation=7;lease.id=10;
    lease.weapon=P(weapons[0]);lease.weaponEntity=P(entity);lease.pair[0]=123;lease.pair[1]=456;lease.remote=true;
    aimp::published=1;aimp::attempted=1;
    // Clip/selection fixtures isolate a catalog with no ammo variants. The
    // separate factory fixture below exercises real catalog admission rules.
    aimp::catalogAttempted=aimp::catalogReady=true;aimp::catalogOwner=context;
}
aimp::FullPlayerEquipmentState Desired();
void PrivateReloadQueryAndDebit(){Setup();auto s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));
    assert(aimp::TotalAmmoForWeapon(weapons[0],nullptr)==18&&reserveCalls==1);
    assert(aimp::Word(context.inventory+0x70)==12&&aimp::Word(P(inventories[1])+0x70)==97);
    assert(aimp::ReserveAmmoForWeapon(weapons[0],nullptr,3,4,1)==4);
    assert(aimp::Word(context.inventory+0x70)==8&&aimp::Word(P(inventories[1])+0x70)==97);
    assert(aimp::TotalAmmoForWeapon(weapons[1],nullptr)==41&&foreignTotalCalls==1);
    assert(aimp::ReserveAmmoForWeapon(weapons[1],nullptr,3,4,1)==4&&foreignReserveCalls==1);
    aimp::FullPlayerEquipmentClear();const auto before=reserveCalls;
    assert(!aimp::TotalAmmoForWeapon(weapons[0],nullptr)&&!aimp::ReserveAmmoForWeapon(weapons[0],nullptr,3,4,1));
    assert(reserveCalls==before&&foreignTotalCalls==1&&foreignReserveCalls==1);
    // A replacement graph/weapon incarnation never inherits the old lease.
    W(P(entity)+12,100);assert(aimp::TotalAmmoForWeapon(weapons[0],nullptr)==41&&foreignTotalCalls==2);
    Setup();s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));
    W(P(items[0]),uint32_t(aimp::base+0xEF40B0));
    W(P(inventories[1])+0x68,uint32_t(P(items[0])));
    assert(!aimp::ReserveAmmoForWeapon(weapons[0],nullptr,3,4,1)&&!reserveCalls);
    W(P(inventories[1])+0x68,uint32_t(P(items[1])));generation=8;
    assert(!aimp::TotalAmmoForWeapon(weapons[0],nullptr)&&!reserveCalls);
    generation=7;W(aimp::base+0x134EF40,0);
    assert(!aimp::ReserveAmmoForWeapon(weapons[0],nullptr,3,4,1)&&!reserveCalls);
    Setup();s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));reenterReserve=true;
    assert(aimp::ReserveAmmoForWeapon(weapons[0],nullptr,3,4,1)==4&&reserveCalls==2&&!aimp::equipmentExecutionFence);
}
aimp::FullPlayerEquipmentState Desired(){aimp::FullPlayerEquipmentState s;s.revision=1;s.capturedMs=GetTickCount();s.presentMask=1;s.ammo[0]=4;s.ammoKind[0]=3;
    s.materialCount=aimp::inventory_material::Count;for(unsigned i=0;i<s.materialCount;++i)s.materials[i]={1000+i,0};return s;}
void PrivateReserveGrantReloadAndRetirement(){Setup();reserveFixture=true;
    aimp::catalogAttempted=aimp::catalogReady=false;aimp::catalogOwner={};
    W(P(items[0])+0x14,22);W(P(world)+0x40,uint32_t(P(catalog)));
    W(P(catalog),uint32_t(aimp::base+0xEF3EA4));W(P(catalog)+0x48,1);
    W(P(catalog)+4,uint32_t(P(catalogNodes[1])));W(P(catalog)+8,uint32_t(P(materialNodes[1][8])));W(P(catalogNodes[1]),uint32_t(P(ammoItems[1])));
    W(P(catalogNodes[1])+8,uint32_t(P(materialNodes[1][0])));W(P(materialNodes[1][0])+4,uint32_t(P(catalogNodes[1])));
    for(auto& item:ammoItems){W(P(item),uint32_t(aimp::base+0xEF40B0));W(P(item)+0x14,11);W(P(item)+0x50,uint32_t(P(items[0])));W(P(item)+0x54,3);W(P(item)+0x1C,100);}
    W(context.inventory+0x68,0);W(context.inventory+0x70,0);
    W(P(inventories[1])+0x68,uint32_t(P(ammoItems[1])));W(P(ammoItems[1])+0x4C,uint32_t(P(inventories[1])+0x68));
    auto s=Desired();s.reserveCount=1;s.reserves[0]={11,22,3,12};assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==1&&catalogCalls==1&&grantCalls==1&&aimp::Word(context.inventory+0x70)==12);
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,11,12));
    assert(aimp::Word(P(inventories[1])+0x70)==97&&aimp::Word(P(ammoItems[1])+0x4C)==P(inventories[1])+0x68);
    assert(aimp::ReserveAmmoForWeapon(weapons[0],nullptr,3,4,1)==4&&aimp::Word(context.inventory+0x70)==8);
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,11,12)); // Historical proof survives native consumption.
    // Its reload runs: the rounds that are out are the reload's (left-over ones would be put back, full_player_equipment.h FullPlayerLeftoverRounds).
    static uint32_t reload[4];reload[0]=uint32_t(aimp::base)+aimp::copy_hands::kReload;reload[1]=uint32_t(context.body);W(context.body+0x378,uint32_t(P(reload)));
    ++s.revision;s.reserves[0].count=8;s.ammo[0]=8;W(P(weapons[0])+0xDC,4);
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));const auto before=ammoCalls;Phase();
    assert(aimp::FullPlayerEquipmentRead().pending&&ammoCalls==before&&aimp::Word(context.inventory+0x70)==4);
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,11,8)); // Partial reconciliation is not application.
    W(P(weapons[0])+0xDC,0);W(P(weapons[0])+0xE0,8);Phase();
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==2&&aimp::Word(context.inventory+0x70)==8);
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,11,12)&&aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,11,8));
    ++s.revision;s.reserves[0].count=12;W(P(weapons[0])+0xDC,4);
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==3&&aimp::Word(context.inventory+0x70)==8);
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,3,11,12)&&!aimp::FullPlayerEquipmentAppliedItem(77,88,7,3,11,8));
    W(P(weapons[0])+0xDC,0);
    // Absolute retry does not add reserve twice; the local item remains intact.
    const auto grants=grantCalls;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();assert(grantCalls==grants);
    aimp::FullPlayerEquipmentClear();assert(aimp::FullPlayerEquipmentRetireReady());
    assert(clearCalls==1&&!aimp::Word(context.inventory+0x68)&&!aimp::Word(P(ammoItems[0])+0x4C));
    aimp::FullPlayerEquipmentClear();assert(aimp::FullPlayerEquipmentRetireReady()&&clearCalls==1);
    assert(aimp::Word(P(inventories[1])+0x70)==97&&aimp::catalogRetired);
}
void OrderedAmmo(){Setup();auto s=Desired();s.afterTransitionRevision=3;
    assert(!aimp::FullPlayerEquipmentSubmit(76,88,7,s));assert(!aimp::FullPlayerEquipmentSubmit(77,89,7,s));
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));assert(!ammoCalls);
    admitted.transitionApplied=2;aimp::RemotePhase(context);assert(!ammoCalls&&aimp::FullPlayerEquipmentRead().pending);
    admitted.transitionApplied=3;aimp::RemotePhase(context);auto status=aimp::FullPlayerEquipmentRead();
    assert(ammoCalls==1&&status.appliedRevision==1&&!status.failed&&!status.pending);
    assert(aimp::Word(P(weapons[1])+0xE0)==6); // Source inventory untouched.
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(ammoCalls==1);
    ++s.afterTransitionRevision;assert(!aimp::FullPlayerEquipmentSubmit(77,88,7,s));
}
// One look the copy could not take: acknowledged and noted, the copy and the session go on.
bool PassedOver(){const auto s=aimp::FullPlayerEquipmentRead();return s.softFailures&&!s.failed&&!s.pending&&s.appliedRevision==s.revision;}
void PrivateMaterialGrantsDebitsAndCleanup(){Setup();auto s=Desired();s.materials[0].count=4;s.materials[8].count=23;
    aimp::privateMaterialGrant=aimp::equipmentExecutionFence=true;
    assert(aimp::SkipPrivateMaterialTutorial(context.inventory,P(materialItems[0][0])));
    assert(!aimp::SkipPrivateMaterialTutorial(P(inventories[1]),P(materialItems[0][0])));
    assert(!aimp::SkipPrivateMaterialTutorial(context.inventory,P(materialItems[1][0])));
    aimp::privateMaterialGrant=aimp::equipmentExecutionFence=false;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();assert(aimp::FullPlayerEquipmentRead().appliedRevision==1&&grantCalls==2);
    assert(aimp::Word(context.inventory+0x70+20)==4&&aimp::Word(context.inventory+0x70+180)==23);
    assert(!aimp::Word(P(inventories[1])+0x70+20));
    ++s.revision;s.materials[0].count=1;s.materials[8].count=0;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==2&&aimp::Word(context.inventory+0x70+20)==1&&!aimp::Word(P(materialItems[0][8])+0x4C));
    aimp::FullPlayerEquipmentClear();assert(aimp::FullPlayerEquipmentRetireReady()&&clearCalls==1&&!aimp::Word(P(materialItems[0][0])+0x4C));
    Setup();s=Desired();s.materials[1].count=4;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(PassedOver()&&!grantCalls); // Native per-item cap3.
}
void AppliedItemReceiptHistory(){
    Setup();auto s=Desired();s.materials[0].count=4;s.held.count=1;s.held.items[0]={9000,2};
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));
    // The held native readback double controls the last application boundary.
    // Earlier actual material mutation cannot manufacture a completed receipt.
    heldReadback=false;Phase();assert(aimp::FullPlayerEquipmentRead().pending);
    assert(aimp::Word(context.inventory+0x70+20)==4&&!aimp::FullPlayerEquipmentRead().receiptCount);
    heldReadback=true;Phase();auto proof=aimp::FullPlayerEquipmentRead();
    assert(proof.appliedRevision==1&&proof.receiptCount==1&&!proof.receiptEvicted);
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1001,0));
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,9000,2));
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();assert(aimp::FullPlayerEquipmentRead().receiptCount==1);
    ++s.revision;s.materials[0].count=1;s.held.items[0].count=1;s.afterTransitionRevision=3;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,1000,1));
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));
    admitted.transitionApplied=3;Phase();assert(aimp::Word(context.inventory+0x70+20)==1);
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4)&&aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,1000,1));
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,9000,2)&&aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,9000,1));
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,1));
    for(const auto key:{0u,999u,10000u})assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,key,4));
    assert(!aimp::FullPlayerEquipmentAppliedItem(76,88,7,1,1000,4)&&!aimp::FullPlayerEquipmentAppliedItem(77,89,7,1,1000,4));
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,8,1,1000,4)&&!aimp::FullPlayerEquipmentAppliedItem(77,88,7,3,1000,4));
    const auto original=context;
    context.inventory=P(inventories[1]);assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));context=original;
    context.local=P(bodies[0]);assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));context=original;
    ++context.localId;assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));context=original;
    ++context.id;assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));context=original;
    context.body=P(bodies[1]);assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));context=original;
    W(aimp::base+0x134EF40,uint32_t(P(world)));assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));
    W(aimp::base+0x134EF40,uint32_t(P(image)));
    W(aimp::base+0x12F0C88,uint32_t(P(bodies[0])));assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));
    W(aimp::base+0x12F0C88,uint32_t(P(world)));
    admitted.active=false;assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));admitted.active=true;
    admitted.restartRequired=true;assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4));admitted.restartRequired=false;
    // Fixed-size history evicts only the oldest completed native facts. Missing
    // revisions fail rather than substituting the current amount or watermark.
    for(unsigned revision=3;revision<=aimp::FullPlayerEquipmentReceiptHistory+2;++revision){
        s.revision=revision;s.materials[0].count=revision%3;
        assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
        assert(aimp::FullPlayerEquipmentRead().appliedRevision==revision);
    }
    proof=aimp::FullPlayerEquipmentRead();assert(proof.receiptCount==aimp::FullPlayerEquipmentReceiptHistory&&proof.receiptEvicted==2);
    assert(proof.oldestReceiptRevision==3&&proof.latestReceiptRevision==aimp::FullPlayerEquipmentReceiptHistory+2);
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,4)&&!aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,1000,1));
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,3,1000,0));
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,3,1000,0)&&aimp::FullPlayerEquipmentRead().receiptCount==proof.receiptCount);
    aimp::FullPlayerEquipmentClear();assert(!aimp::FullPlayerEquipmentRead().receiptCount&&!aimp::FullPlayerEquipmentRead().receiptEvicted);
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,3,1000,0));
    Setup();s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,0));
    ++s.revision;s.materials[1].count=4;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(PassedOver()&&!aimp::FullPlayerEquipmentRead().receiptCount);
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,1,1000,0));
}
void PairedRetirementDependency(){Setup();auto s=Desired();s.afterTransitionRevision=3;
    admitted.transitionApplied=1;admitted.transitionRetired=3;admitted.pairedHeld=true;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    assert(!ammoCalls&&aimp::FullPlayerEquipmentRead().pending&&aimp::syncPairedPause);
    aimp::syncDeadline=GetTickCount()-1; // The ordinary application clock paused.
    admitted.pairedHeld=false;aimp::RemotePhase(context);
    assert(ammoCalls==1&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
    Setup();s=Desired();admitted.pairedHeld=true;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    // The paired-hold pause cap matches the player channel's hold bound.
    aimp::syncPairedSince=GetTickCount()-(aimp::session_timeouts::kPeerSilenceMs+1);aimp::RemotePhase(context);
    assert(!ammoCalls&&PassedOver());
}
void PrivateGatingProgression(){Setup();auto s=Desired();s.gatingToolMask=1u<<5;s.gatingToolLevel[5]=1;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();assert(aimp::FullPlayerEquipmentRead().appliedRevision==1);
    assert(GatingHasDouble(inventories[0],nullptr,5)&&GatingLevelDouble(inventories[0],nullptr,5)==1&&!GatingHasDouble(inventories[1],nullptr,5));
    ++s.revision;s.gatingToolLevel[5]=3;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();assert(aimp::FullPlayerEquipmentRead().appliedRevision==2);
    ++s.revision;s.gatingToolMask=0;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();assert(PassedOver());
    assert(GatingHasDouble(inventories[0],nullptr,5)); // No guessed native clear.
}
void ScriptedHoldAndTimerClock(){Setup();auto s=Desired();admitted.scriptedHeld=true;admitted.scriptedHold=9;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s,200));aimp::RemotePhase(context);
    assert(aimp::syncScriptedPause&&!ammoCalls&&aimp::FullPlayerEquipmentRead().pending);
    aimp::syncDeadline=GetTickCount()-1;admitted.scriptedHeld=false;aimp::RemotePhase(context);
    assert(ammoCalls==1&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
    Setup();s=Desired();admitted.scriptedHeld=true;hidingCurrent=false;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(!ammoCalls&&aimp::FullPlayerEquipmentRead().failed);
    s.held.count=1;s.held.items[0]={100,0};s.held.itemKey=100;s.held.flags=1;s.held.remainingSeconds=30;s.capturedMs=1000;
    auto later=s;later.capturedMs=1100;later.held.remainingSeconds=29.9f;
    assert(aimp::SameEquipment(later,s,true)&&!aimp::SameEquipment(later,s));
    later.held.remainingSeconds=40;assert(!aimp::SameEquipment(later,s,true));
}
void SelectionRemovalAndRetirement(){Setup();auto s=Desired();s.ammo[0]=6;s.selected=0;s.enabled=1;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    assert(selectCalls==1&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
    s.revision=2;s.presentMask=0;s.ammo[0]=0;s.ammoKind[0]=0;s.selected=10;s.enabled=0;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    assert(detachCalls==1&&aimp::FullPlayerEquipmentRead().appliedRevision==2&&!aimp::Word(P(controllers[0])));
    assert(aimp::Word(P(controllers[1]))==P(weapons[1]));
    Setup();s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::FullPlayerEquipmentClear();
    aimp::RemotePhase(context);assert(!ammoCalls);
    Setup();s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));W(P(entity)+12,100);
    aimp::RemotePhase(context);assert(!ammoCalls&&PassedOver());   // not its weapon: untouched, and the rest goes on
    Setup();s=Desired();assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::syncDeadline=GetTickCount()-1;
    aimp::RemotePhase(context);assert(!ammoCalls&&PassedOver());
    // Tried again a little later, as often as kEquipmentAgain; the session never hears of it.
    aimp::softAgainAt=GetTickCount()-1;aimp::RemotePhase(context);assert(ammoCalls==1&&!aimp::softTries&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
}
uintptr_t protectedBegin=0,protectedEnd=0;unsigned protectedReads=0;
LONG CALLBACK ObserveProtectedRead(EXCEPTION_POINTERS* exception){
    const auto* record=exception->ExceptionRecord;
    if(record->ExceptionCode==EXCEPTION_ACCESS_VIOLATION&&record->NumberParameters>=2&&
       record->ExceptionInformation[1]>=protectedBegin&&record->ExceptionInformation[1]<protectedEnd)++protectedReads;
    return EXCEPTION_CONTINUE_SEARCH;
}
void NonFirearmNativeSlots(){
    for(unsigned slot:{2u,6u}){
        Setup();const unsigned objectSize=slot==2?0xB8:0xC8;
        auto* pages=static_cast<unsigned char*>(VirtualAlloc(nullptr,8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(pages);
        DWORD old=0;assert(VirtualProtect(pages+4096,4096,PAGE_NOACCESS,&old));
        const auto runtime=P(pages+4096-objectSize);protectedBegin=P(pages+4096);protectedEnd=P(pages+8192);protectedReads=0;
        auto* observer=AddVectoredExceptionHandler(1,&ObserveProtectedRead);assert(observer);
        W(runtime,uint32_t(aimp::base+(slot==2?0xE36E38:0xE36DE4)));
        W(runtime+0x28,uint32_t(context.body));W(runtime+0x2C,context.id);W(runtime+0x48,slot);
        W(runtime+0x14,123);W(runtime+0x18,456);
        W(P(controllers[0]),0);W(P(controllers[1]),0);W(P(controllers[0])+4*slot,uint32_t(runtime));
        W(P(entity),uint32_t(aimp::base+(slot==2?0xE238F8:0xE23410)));
        W(P(entity)+0x14,uint32_t(aimp::base+(slot==2?0xE23558:0xE23078)));W(P(entity)+0x20,uint32_t(runtime));
        aimp::leases[slot]=aimp::leases[0];aimp::leases[slot].weapon=runtime;aimp::leases[0]={};
        aimp::published=aimp::attempted=1u<<slot;
        auto s=Desired();s.presentMask=0;s.ammo[0]=s.ammoKind[0]=0;s.selected=uint8_t(slot);s.enabled=1;
        assert(aimp::CaptureSlot(slot,runtime,context.body,context.id,s));
        assert(s.presentMask==(1u<<slot)&&!s.ammo[slot]&&!s.ammoKind[slot]);
        aimp::AmmoItem item;item.weapon=0;item.kind=0;uint32_t staged=99;
        assert(aimp::StagedRounds(P(controllers[0]),item,staged)&&!staged);
        assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
        assert(aimp::FullPlayerEquipmentRead().appliedRevision==1&&selectCalls==1&&!ammoCalls&&!kindCalls);
        assert(!aimp::TotalAmmoForWeapon(reinterpret_cast<void*>(runtime),nullptr));
        ++s.revision;s.presentMask=0;s.selected=10;s.enabled=0;
        assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
        assert(aimp::FullPlayerEquipmentRead().appliedRevision==2&&detachCalls==1&&!aimp::Word(P(controllers[0])+4*slot));
        assert(!protectedReads);RemoveVectoredExceptionHandler(observer);protectedBegin=protectedEnd=0;VirtualFree(pages,0,MEM_RELEASE);
        Setup();s=Desired();s.presentMask=1u<<slot;s.ammo[0]=s.ammoKind[0]=0;W(P(controllers[0]),0);aimp::attempted=aimp::published=0;
        assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
        assert(restoreCalls==1&&restoreSlot==slot&&!restoreWithAmmo&&aimp::FullPlayerEquipmentRead().pending);
    }
}
uintptr_t __fastcall FreeGraphDouble(void*,void*){
    ++graphFreeCalls;
    const auto state=aimp::FullPlayerEquipmentRetirementRead();
    assert(state.releasing&&!aimp::FullPlayerEquipmentReuseReady());
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==aimp::FullPlayerRetirementResult::Pending);
    return 123;
}
void __fastcall ReleaseGraphDouble(void* destination,void*,const void* source){
    auto& handle=*static_cast<uintptr_t*>(destination);assert(!*static_cast<const uintptr_t*>(source));++graphAssignCalls;
    assert(aimp::Word(handle+4)==1);
    if(retainDuringRelease)W(handle+4,2); // Native cleanup may create another holder.
    else assert(aimp::ObserveAllocationFree(reinterpret_cast<void*>(handle),aimp::base+(wrongFreeCaller?0x67405:0x67404))==123);
    handle=0;
}
void __fastcall ShutdownGraphDouble(void* self,void*,const uintptr_t*){
    ++shutdownCalls;assert(P(self)==P(temporary));
    if(reenterShutdown){
        assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==aimp::FullPlayerRetirementResult::Pending);
        assert(!graphAssignCalls);
    }
    W(P(self)+8,0);W(P(self)+12,aimp::Word(aimp::base+0x134E250));
    W(P(self)+0x24,0);W(P(self)+0x28,incompleteShutdown?123:0);
}
void NativeShutdown(){const uintptr_t handle=P(allocation);aimp::TemporaryReleaseReturned(temporary,nullptr,&handle);}
void PrepareRetirement(bool shutdown=true){
    aimp::retirementState={};aimp::retirementReceipt={};Setup();
    retirementProof=true;heldRetirementReady=true;retainDuringRelease=wrongFreeCaller=false;graphAssignCalls=graphFreeCalls=0;consumedSerial=0;
    shutdownCalls=0;incompleteShutdown=reenterShutdown=false;
    for(auto& row:aimp::graphLifetimes)row={};std::memset(temporary,0,sizeof(temporary));
    aimp::catalogAttempted=aimp::catalogReady=false;aimp::privateAmmoCount=aimp::privateMaterialCount=0;
    aimp::reserveRetirement=false;aimp::catalogOwner={};aimp::remoteAllowed=false;aimp::requested=false;
    W(aimp::base+0x134EF3C,uint32_t(P(image)+16));
    proof={};proof.owner=context;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);proof.serial=91;
    aimp::originalAllocationFree=reinterpret_cast<aimp::AllocationFree>(&FreeGraphDouble);
    aimp::finalGraphAssign=reinterpret_cast<aimp::Assign>(&ReleaseGraphDouble);
    aimp::originalTemporaryRelease=reinterpret_cast<aimp::TemporaryRelease>(&ShutdownGraphDouble);
    W(P(temporary),uint32_t(aimp::base+0xFC8024));W(P(temporary)+12,99);W(P(temporary)+8,123);
    W(P(temporary)+0x24,456);W(P(temporary)+0x28,789);W(P(allocation)+12,uint32_t(P(temporary)));
    aimp::leases[0].root={uint32_t(P(allocation)),uint32_t(P(temporary)),99};
    assert(aimp::full_player_equipment::RegisterGraphLifetime(context,aimp::leases[0].root));
    assert(aimp::FullPlayerEquipmentPrepareRetirementReceipt(proof));
    assert(aimp::FullPlayerEquipmentPrepareRetirementReceipt(proof)); // Duplicate pins, no new release.
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    std::memset(inventories[0],0,sizeof(inventories[0]));W(P(weapons[0])+0x28,0);
    if(shutdown)NativeShutdown();
}
void GraphReleaseRequiresNativeReturn(){
    using R=aimp::FullPlayerRetirementResult;
    PrepareRetirement();const auto before=contextReads;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Pending); // Existing second strong holder.
    assert(!graphAssignCalls&&!graphFreeCalls&&!aimp::FullPlayerEquipmentReuseReady());
    W(P(allocation)+4,1);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready);
    assert(graphAssignCalls==1&&graphFreeCalls==1&&aimp::FullPlayerEquipmentReuseReady()&&contextReads==before);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready&&graphAssignCalls==1);
    assert(!aimp::RebindRetiredCatalog(context));
    consumedSerial=91;++context.id;admitted.actorId=context.id;W(context.body+0x50,context.id);
    W(context.inventory+0x3BC0,uint32_t(context.body));
    assert(aimp::RebindRetiredCatalog(context)&&!aimp::attempted&&!aimp::published.load());
    // No catalog was constructed: no fabricated destructor or reconstruction.
    assert(!aimp::catalogAttempted&&!aimp::catalogReady);
    PrepareRetirement();W(P(allocation)+4,1);retainDuringRelease=true;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!aimp::FullPlayerEquipmentReuseReady());
    assert(graphAssignCalls==1&&!graphFreeCalls); // Cleared handle is insufficient.
    PrepareRetirement();W(P(allocation)+4,1);wrongFreeCaller=true;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&graphFreeCalls==1);
    PrepareRetirement();W(P(allocation)+4,1);W(P(temporary)+12,100);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement();W(P(allocation)+4,1);proof.bodyDestroyed=false;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement();W(P(allocation)+4,1);W(aimp::base+0x134EF3C,456);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement();W(P(allocation)+4,1);W(context.inventory+0x3BCC,44);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement();W(P(allocation)+4,1);++generation;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement();aimp::leases[0]={};aimp::published=aimp::attempted=0;
    aimp::retirementState={};aimp::retirementReceipt={};
    W(context.inventory+0x3BC0,uint32_t(context.body));
    assert(aimp::FullPlayerEquipmentPrepareRetirementReceipt(proof));W(context.inventory+0x3BC0,0);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready&&aimp::FullPlayerEquipmentReuseReady()&&!graphAssignCalls);
}
void NativeShutdownIsRequiredAndLifetimePinned(){using R=aimp::FullPlayerRetirementResult;
    PrepareRetirement(false);W(P(allocation)+4,1);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Pending&&!graphAssignCalls);
    assert(!std::strcmp(aimp::FullPlayerEquipmentRetirementRead().graphReason,"graph_native_shutdown_pending"));
    reenterShutdown=true;NativeShutdown();reenterShutdown=false;
    // The logical child can already be freed by native composite shutdown.
    // Finalize must inspect only the still-owned TemporaryEntity allocation.
    aimp::leases[0].weaponEntity=1;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready&&shutdownCalls==1);
    auto state=aimp::FullPlayerEquipmentRetirementRead();
    assert(state.graphShutdownReturns==1&&state.graphAllocatorReturns==1&&state.graphOriginalId==99&&!state.graphNativeId);
    PrepareRetirement(false);W(P(allocation)+4,1);
    W(P(temporary)+8,0);W(P(temporary)+12,0);W(P(temporary)+0x24,0);W(P(temporary)+0x28,0);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls); // Same bytes are not a receipt.
    PrepareRetirement(false);W(P(allocation)+4,1);incompleteShutdown=true;NativeShutdown();
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement(false);W(P(allocation)+4,1);W(P(temporary)+12,100);NativeShutdown();
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls); // Replacement ID never enrolled retroactively.
    PrepareRetirement(false);W(P(allocation)+4,1);const uintptr_t wrong=P(allocation)+16;
    aimp::TemporaryReleaseReturned(temporary,nullptr,&wrong);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement(false);W(P(allocation)+4,1);++generation;NativeShutdown();--generation;
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    PrepareRetirement(false);W(P(allocation)+4,1);NativeShutdown();NativeShutdown();
    assert(shutdownCalls==2&&aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Refused&&!graphAssignCalls);
    // Shutdown can happen while normal equipment is already revoked but before
    // the core captures its retirement serial. Creation enrollment preserves it.
    PrepareRetirement(false);NativeShutdown();aimp::retirementState={};aimp::retirementReceipt={};
    W(context.inventory+0x3BC0,uint32_t(context.body));assert(aimp::FullPlayerEquipmentPrepareRetirementReceipt(proof));
    W(context.inventory+0x3BC0,0);W(P(allocation)+4,1);
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready&&shutdownCalls==1);
}
void SetupCrossLoadRebind(){
    aimp::retirementState={};aimp::retirementReceipt={};
    PrivateReserveGrantReloadAndRetirement();
    aimp::retirementState={};aimp::retirementState.prepared=aimp::retirementState.ready=true;aimp::retirementState.serial=91;
    aimp::retirementReceipt={};aimp::retirementReceipt.owner=context;aimp::retirementReceipt.serial=91;
    for(unsigned i=0;i<7;++i){aimp::leases[i]={};aimp::retirementCompleted[i]=true;}
    aimp::published=aimp::attempted=0;consumedSerial=91;
    ++generation;context.generation=generation;++context.id;admitted.generation=generation;admitted.actorId=context.id;
    W(context.body+0x50,context.id);admitted.baseline=true;crossHeldCalls=0;catalogScope=cleanupScope=false;catalogClaim=true;
    // Old object pointers are deliberately unreadable. Only the old key/kind/
    // definition scalars remain available to this actual production callback.
    for(unsigned i=0;i<aimp::privateAmmoCount;++i){aimp::privateAmmo[i].item=1;aimp::privateAmmo[i].weapon=1;}
    for(unsigned i=0;i<aimp::privateMaterialCount;++i)aimp::privateMaterials[i].item=1;
}
void CrossLoadRebindRequiresCatalogScopeAndNewReadback(){
    SetupCrossLoadRebind();const auto catalog=P(aimp::privateCatalog);
    assert(!aimp::RebindCrossLoadBookkeeping(91,catalog,context)&&!crossHeldCalls);
    admitted.baseline=false;assert(!aimp::RebindRetiredCatalog(context)&&!crossHeldCalls);admitted.baseline=true;
    W(P(ammoItems[0])+0x4C,123);assert(!aimp::RebindRetiredCatalog(context)&&!crossHeldCalls);W(P(ammoItems[0])+0x4C,0);
    assert(!std::strcmp(aimp::rebindRefusal,"equipment_new_ammo_not_neutral"));
    heldRetirementReady=false;assert(!aimp::RebindRetiredCatalog(context)&&aimp::retirementState.prepared&&!std::strcmp(aimp::rebindRefusal,"held_test_refusal"));
    heldRetirementReady=true;assert(aimp::RebindRetiredCatalog(context)&&!aimp::retirementState.prepared&&!aimp::catalogRetired);
    assert(aimp::privateAmmo[0].item==P(ammoItems[0])&&aimp::privateMaterials[0].item==P(materialItems[0][0]));
    assert(aimp::catalogOwner.generation==generation&&aimp::catalogOwner.id==context.id&&crossHeldCalls==2);
}
// What the retired copy's bookkeeping still says is dropped; only the new level's objects decide.
void TheLastCopyNeverDecides(){using namespace aimp;
    for(unsigned kind=0;kind<6;++kind){SetupCrossLoadRebind();
        if(kind==0)++privateMaterials[0].key;
        if(kind==1)leases[3].strong=1;              // unreadable: forgotten, never released or read
        if(kind==2)retirementCompleted[2]=false;
        if(kind==3)retirementState.failed=true;
        if(kind==4)catalogReady=false;              // attempted, never completed in the last level
        if(kind==5)--privateAmmoCount;
        for(auto& row:graphLifetimes)row={};
        graphLifetimes[0].owner.generation=generation-1;graphLifetimes[0].root.allocation=77;
        graphLifetimes[1].owner.generation=generation;graphLifetimes[1].root.allocation=78;
        assert(RebindRetiredCatalog(context)&&!retirementState.prepared&&catalogReady&&catalogAttempted&&!catalogRetired&&!leases[3].strong);
        assert(!graphLifetimes[0].root.allocation&&graphLifetimes[1].root.allocation==78);   // only another world's rows go
        assert(privateAmmoCount==1&&privateMaterials[0].item==P(materialItems[0][0])&&catalogOwner.id==context.id);
        for(auto& row:graphLifetimes)row={};}
}
// The take-over is refused for good: after WithoutMs the partner is in without equipment, its revisions are acknowledged in order, and
// the equipment follows by itself.
void PartnerWithoutEquipment(){using namespace aimp;
    SetupCrossLoadRebind();takeover={};catalogClaim=false;W(base+0x134EF3C,uint32_t(P(image)+16));
    auto refuse=[](bool on){FullPlayerEquipmentTwinRefuseTakeover(on);};refuse(true);
    const auto grants=grantCalls;auto s=Desired();s.reserveCount=1;s.reserves[0]={11,22,3,0};
    assert(!FullPlayerEquipmentSubmit(77,88,generation,s)&&takeover.id==context.id&&!takeover.without);
    assert(!std::strcmp(rebindRefusal,"twin_injected_refusal")&&!FullPlayerEquipmentRead().revision);
    takeover.since=GetTickCount()-FullPlayerTakeover::WithoutMs;
    s.afterTransitionRevision=3;admitted.transitionApplied=2;
    assert(FullPlayerEquipmentSubmit(77,88,generation,s)&&takeover.without&&!remoteAllowed);
    WithoutEquipmentPhase();assert(FullPlayerEquipmentRead().pending);        // behind the input it followed
    admitted.transitionApplied=3;WithoutEquipmentPhase();
    auto status=FullPlayerEquipmentRead();assert(!status.pending&&!status.failed&&status.appliedRevision==1&&!std::strncmp(status.reason,"copy_without_equipment",22));
    assert(!remoteAllowed&&retirementState.prepared&&grantCalls==grants&&!FullPlayerEquipmentAppliedItem(77,88,generation,1,11,0));
    refuse(false);takeover.asked=GetTickCount()-FullPlayerTakeover::LateAgainMs;WithoutEquipmentPhase();
    assert(!retirementState.prepared&&remoteAllowed&&!takeover.without&&catalogReady);
    status=FullPlayerEquipmentRead();assert(syncState.pending&&!status.pending&&status.revision==1);   // given again, but nobody waits for an acknowledged look
    FullPlayerEquipmentClear();reserveRetirement=false;
}
void TakeoverClock(){aimp::FullPlayerTakeover t;t.Copy(5,1000);
    assert(t.Ask(1000)&&t.Ask(1001)&&!t.Without(1001));t.Copy(5,1500);assert(t.since==1000);
    assert(t.Ask(2000)&&!t.Ask(2100)&&t.Ask(2250));                          // seldom after the first second
    assert(!t.Without(8999)&&t.Without(9000)&&t.Ask(9000)&&!t.Ask(10000)&&t.Ask(10500));
    t.Copy(6,20000);assert(!t.without&&t.since==20000&&t.Ask(20000));
    t={};t.Copy(7,0);assert(t.since==1);
}
// A copy that never had equipment goes without it, and the level after it is as if nothing had been.
void RetirementWithoutEquipment(){using namespace aimp;using R=FullPlayerRetirementResult;
    SetupCrossLoadRebind();admitted={};remoteAllowed=requested=reserveRetirement=false;W(base+0x134EF3C,uint32_t(P(image)+16));
    proof={};proof.owner=context;proof.serial=92;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
    catalogClaim=false;leftSerial=0;
    assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof)&&!std::strcmp(retirementState.reason,"catalog_test_refusal"));
    leases[1].strong=1;assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof,true));leases[1].strong=0;   // it had something after all
    published=1;assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof,true));published=0;
    assert(FullPlayerEquipmentPrepareRetirementReceipt(proof,true)&&retirementState.absent&&retirementState.serial==92&&leftSerial==91);
    assert(FullPlayerEquipmentPrepareRetirementReceipt(proof)&&!FullPlayerEquipmentReuseReady());
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    std::memset(inventories[0],0,sizeof(inventories[0]));
    assert(FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready&&FullPlayerEquipmentReuseReady());   // the next copy may be built
    consumedSerial=92;uintptr_t own=0,shared=0;assert(FullPlayerEquipmentRetiredCatalog(92,own,shared)&&own==P(privateCatalog)&&shared==P(catalog));
    // The next copy in this level: no catalog, and it goes the same way.
    ++context.id;W(context.body+0x50,context.id);W(context.inventory+0x3BC0,uint32_t(context.body));
    assert(!RebindRetiredCatalogFor(context,false)&&!std::strcmp(rebindRefusal,"equipment_catalog_left_behind"));
    proof={};proof.owner=context;proof.serial=93;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
    assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof)&&FullPlayerEquipmentPrepareRetirementReceipt(proof,true)&&retirementState.serial==93);
    retirementState={};retirementReceipt={};catalogClaim=true;
}
void FirstCatalogRebindRequiresNativeLoadedCatalog(){
    SetupCrossLoadRebind();
    aimp::catalogAttempted=aimp::catalogReady=false;aimp::catalogOwner={};
    aimp::privateAmmoCount=aimp::privateMaterialCount=0;
    for(auto& a:aimp::privateAmmo)a={};for(auto& a:aimp::privateMaterials)a={};
    // The catalog adapter has already observed the first native constructor/
    // loader at its phase. Only its exact TLS transaction may publish these
    // new definitions into previously unused equipment bookkeeping.
    assert(!aimp::RebindCrossLoadBookkeeping(91,P(aimp::privateCatalog),context));
    admitted.baseline=false;
    assert(!aimp::RebindRetiredCatalog(context));admitted.baseline=true;
    W(P(ammoItems[0])+0x4C,123);assert(!aimp::RebindRetiredCatalog(context));W(P(ammoItems[0])+0x4C,0);
    const auto key=aimp::Word(P(ammoItems[0])+0x14);W(P(ammoItems[0])+0x14,key+1);
    assert(!aimp::RebindRetiredCatalog(context));W(P(ammoItems[0])+0x14,key);
    assert(aimp::RebindRetiredCatalog(context)&&aimp::catalogAttempted&&aimp::catalogReady);
    assert(aimp::privateAmmoCount==1&&aimp::privateMaterialCount==aimp::inventory_material::Count&&crossHeldCalls==1);
    assert(aimp::catalogOwner.generation==generation&&aimp::catalogOwner.id==context.id);
}
void EmptyRetiredCatalogRequiresUnusedStorage(){
    aimp::retirementState={};aimp::retirementReceipt={};Setup();
    retirementProof=heldRetirementReady=true;consumedSerial=0;
    aimp::catalogAttempted=aimp::catalogReady=false;aimp::privateAmmoCount=aimp::privateMaterialCount=0;aimp::catalogOwner={};
    aimp::reserveRetirement=false;aimp::remoteAllowed=false;aimp::requested=false;
    W(aimp::base+0x134EF3C,uint32_t(P(image)+16));
    proof={};proof.owner=context;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);proof.serial=91;
    for(auto& graph:aimp::graphLifetimes)graph={};
    // Genuinely empty native equipment lifetime: no graph was created.
    for(auto& lease:aimp::leases)lease={};aimp::attempted=0;aimp::published=0;
    assert(aimp::FullPlayerEquipmentPrepareRetirementReceipt(proof));
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    std::memset(inventories[0],0,sizeof(inventories[0]));
    assert(aimp::FullPlayerEquipmentFinalizeRetirement(proof)==aimp::FullPlayerRetirementResult::Ready);
    consumedSerial=91;uintptr_t own=0,shared=0;
    assert(aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));
    assert(own==P(aimp::privateCatalog)&&shared==P(catalog)&&aimp::FullPlayerEquipmentRetiredCatalogEmpty(91,own,shared));
    assert(!aimp::FullPlayerEquipmentRetiredCatalogEmpty(92,own,shared));
    aimp::privateCatalog[0]=1;assert(!aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));aimp::privateCatalog[0]=0;
    aimp::catalogAttempted=true;assert(!aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));aimp::catalogAttempted=false;
    aimp::requested=true;assert(!aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));aimp::requested=false;
    aimp::leases[0].strong=P(allocation);assert(!aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));aimp::leases[0]={};
    aimp::graphLifetimes[0].owner=context;aimp::graphLifetimes[0].root.allocation=uint32_t(P(allocation));
    assert(!aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));aimp::graphLifetimes[0]={};
    assert(aimp::FullPlayerEquipmentRetiredCatalog(91,own,shared));
}
void FailedConstructionPreparesItsOwnRetirement(){
    using namespace aimp;using R=FullPlayerRetirementResult;
    for(bool first:{false,true}){
        SetupCrossLoadRebind();
        if(first){catalogAttempted=catalogReady=false;catalogOwner={};privateAmmoCount=privateMaterialCount=0;}
        // The real native factory exists, but gameplay/baseline never opened.
        admitted={};remoteAllowed=requested=reserveRetirement=false;
        W(base+0x134EF3C,uint32_t(P(image)+16));
        proof={};proof.owner=context;proof.serial=92;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
        const auto before=FullPlayerEquipmentRead().appliedRevision;
        catalogClaim=false;assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof)&&retirementState.serial==91);
        catalogClaim=true;consumedSerial=90;assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof));consumedSerial=91;
        auto wrong=proof;++wrong.owner.id;assert(!FullPlayerEquipmentPrepareRetirementReceipt(wrong));
        wrong=proof;wrong.bodyDestroyed=true;assert(!FullPlayerEquipmentPrepareRetirementReceipt(wrong));
        heldRetirementReady=false;assert(!FullPlayerEquipmentPrepareRetirementReceipt(proof));heldRetirementReady=true;
        assert(FullPlayerEquipmentPrepareRetirementReceipt(proof)&&retirementState.serial==92&&retirementState.prepared);
        assert(!remoteAllowed&&!requested&&!published&&!attempted&&!admitted.baseline);
        assert(catalogOwner.id==context.id&&catalogOwner.generation==generation&&catalogReady&&catalogAttempted);
        assert(FullPlayerEquipmentRead().appliedRevision==before); // Adoption is not application.
        assert(catalogRetired);FullPlayerEquipmentClear();assert(!reserveRetirement); // Repeated stop cannot reopen work.
        assert(FullPlayerEquipmentPrepareRetirementReceipt(proof));
        proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
        std::memset(inventories[0],0,sizeof(inventories[0]));
        assert(FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready);
    }
    // Same-generation early failure has the same old prepared-latch hazard.
    EmptyRetiredCatalogRequiresUnusedStorage();++context.id;W(context.body+0x50,context.id);
    W(context.inventory+0x3BC0,uint32_t(context.body));admitted={};
    proof={};proof.owner=context;proof.serial=92;proof.manager=P(image);proof.pool=P(image)+16;proof.world=P(world);
    assert(FullPlayerEquipmentPrepareRetirementReceipt(proof)&&retirementState.serial==92);
    assert(!catalogReady&&!catalogAttempted&&!remoteAllowed&&!requested);
    proof.bodyDestroyed=proof.executorDestroyed=proof.serviceDestroyed=proof.inventoryReset=proof.inputDestroyed=true;
    std::memset(inventories[0],0,sizeof(inventories[0]));assert(FullPlayerEquipmentFinalizeRetirement(proof)==R::Ready);
    consumedSerial=92;uintptr_t own=0,shared=0;
    assert(!catalogOwner.body&&FullPlayerEquipmentRetiredCatalog(92,own,shared)&&FullPlayerEquipmentRetiredCatalogEmpty(92,own,shared));
}
}
namespace aimp {
bool FullPlayerCatalogLifetimeInstall(uintptr_t){return false;}
void FullPlayerCatalogLifetimePhase(uintptr_t,void*,unsigned){}
bool FullPlayerCatalogLifetimeRebindScope(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& c){
    return catalogScope&&serial==91&&catalog==P(privateCatalog)&&SameReceiptOwner(c,context);
}
bool FullPlayerCatalogLifetimeRetirementScope(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& c){
    return cleanupScope&&FullPlayerCatalogLifetimeRebindScope(serial,catalog,c);
}
bool FullPlayerCatalogLifetimeRebind(uint64_t serial,const FullPlayerNativeContext& c,FullPlayerCatalogRebindBookkeeping callback){
    assert(!catalogScope);catalogScope=true;const bool result=callback(serial,P(privateCatalog),c);catalogScope=false;return result;
}
bool FullPlayerCatalogLifetimeAdoptRetirement(uint64_t serial,const FullPlayerNativeContext& c,FullPlayerCatalogRebindBookkeeping callback){
    if(!catalogClaim)return false;assert(!catalogScope&&!cleanupScope);cleanupScope=true;
    const bool result=FullPlayerCatalogLifetimeRebind(serial,c,callback);cleanupScope=false;return result;
}
bool FullPlayerHeldRebindCrossLoad(const FullPlayerNativeContext& c,uintptr_t catalog,uint64_t serial) noexcept {
    assert(FullPlayerCatalogLifetimeRebindScope(serial,catalog,c));++crossHeldCalls;return heldRetirementReady;
}
namespace private_hiding_graph {void AllocationReturned(uintptr_t,uintptr_t){}}
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt& p){return retirementProof&&p.serial==proof.serial;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){FullPlayerRetirementSnapshot s;s.consumedSerial=consumedSerial;return s;}
void FullPlayerRetirementPhase(uintptr_t,void*,unsigned){}
bool FullPlayerHeldPrepareRetirementReceipt(const FullPlayerRetirementReceipt&){return true;}
FullPlayerRetirementResult FullPlayerHeldFinalizeRetirement(const FullPlayerRetirementReceipt&){return heldRetirementReady?FullPlayerRetirementResult::Ready:FullPlayerRetirementResult::Pending;}
bool FullPlayerHeldAdoptPlayer(uint64_t,uintptr_t,uint32_t){return true;}
FullPlayerEquipmentRetirementSnapshot FullPlayerHeldRetirementRead(){FullPlayerEquipmentRetirementSnapshot s;s.ready=heldRetirementReady;return s;}
bool FullPlayerHeldRebindRetired(const FullPlayerNativeContext&,uintptr_t,uint64_t){return heldRetirementReady;}
const char* FullPlayerHeldRebindRefusal(){return "held_test_refusal";}
bool FullPlayerHeldPrepareWithoutCatalog(const FullPlayerRetirementReceipt&){return heldRetirementReady;}
const char* FullPlayerCatalogLifetimeRebindRefusal(){return catalogClaim?"":"catalog_test_refusal";}
bool FullPlayerCatalogLifetimeLeave(uint64_t serial,uint32_t g){leftSerial=serial;assert(g==generation);return true;}
bool FullPlayerHeldAdoptRetiredForCleanup(const FullPlayerNativeContext&,uintptr_t,uint64_t){return heldRetirementReady;}
bool FullPlayerHeldInstall(uintptr_t){return true;}
bool FullPlayerCopyOwnsBody(uintptr_t){return false;}   // the copy's own slot requests (SelectSlot)
const char* FullPlayerHeldCatalog(const FullPlayerNativeContext&,uintptr_t){return nullptr;}
bool FullPlayerHeldCapture(uintptr_t,uintptr_t,FullPlayerHeldState& out){out={};return true;}
const char* FullPlayerHeldApply(const FullPlayerNativeContext&,const FullPlayerHeldState&,bool&,float,unsigned ownerSlot){lastOwnerSlot=ownerSlot;return heldApplyProblem;}
void FullPlayerHeldText(const FullPlayerNativeContext&,char* out,unsigned size){if(size)out[0]=0;}
void FullPlayerHeldTwinMark(const FullPlayerNativeContext&){}
bool FullPlayerHeldThrowDue(const FullPlayerNativeContext&,const FullPlayerHeldState&){return false;}
bool FullPlayerHeldReadback(const FullPlayerNativeContext&,const FullPlayerHeldState&,float,unsigned){return heldReadback;}
const char* FullPlayerHeldMismatch(const FullPlayerNativeContext&,const FullPlayerHeldState&,float,unsigned){return heldReadback?nullptr:"item";}
void FullPlayerHeldGraphCreated(uintptr_t,uintptr_t*){}
void FullPlayerThrownGraphCreated(uintptr_t,uintptr_t*){}
bool FullPlayerThrownRetireReady(){return true;}
bool FullPlayerThrownRetire(const FullPlayerNativeContext&){return true;}
bool PlayerHidingNativeCurrent(uint64_t,uint64_t,uint32_t,uint32_t){return hidingCurrent;}
bool FullPlayerHeldGive(const void*,void(__stdcall*)(const void*)){return false;}
void FullPlayerHeldClear(){}
bool FullPlayerHeldRetire(const FullPlayerNativeContext&){return true;}
bool FullPlayerHeldStartOver(){return true;}
bool FullPlayerHeldRetireReady(){return true;}
uint32_t CharacterSpawnGeneration(){return generation;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){++contextReads;out=context;return generation==context.generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return admitted;}
const char* FullPlayerCopyLoopback(bool){return "disabled";}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
int main(){TakeoverClock();CrossLoadRebindRequiresCatalogScopeAndNewReadback();TheLastCopyNeverDecides();PartnerWithoutEquipment();RetirementWithoutEquipment();FirstCatalogRebindRequiresNativeLoadedCatalog();
    EmptyRetiredCatalogRequiresUnusedStorage();FailedConstructionPreparesItsOwnRetirement();std::puts("prepared catalog equipment rebind fixture PASS");}
namespace aimp::private_hiding_graph {void NoteAbandoned(uintptr_t){}}   // the image of a joining friend leaves these out (fresh_checkpoint.cpp)
