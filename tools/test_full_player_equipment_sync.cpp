#include "full_player_catalog_test_stubs.h"
// Production equipment authority/phase adapter with explicit native-operation
// doubles. No retail instructions or game process are exercised by this file.
#include "../src/game/full_player_equipment.cpp"
namespace aimp { Config& Config::Get(){static Config config;return config;} }
#include "full_player_heal_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace {
alignas(16) unsigned char bodies[2][0x5000],controllers[2][0x1600],weapons[2][0x200],entity[64],allocation[32];
alignas(16) unsigned char image[0x134EF48+sizeof(CRITICAL_SECTION)],inventories[2][0x3D24],world[128],items[2][128];
alignas(16) unsigned char ammoItems[2][0x58],catalog[0xD0],catalogNodes[2][12];
alignas(16) unsigned char materialItems[2][aimp::inventory_material::Count][0x50],materialNodes[2][aimp::inventory_material::Count][12];
uint32_t generation=7;unsigned ammoCalls=0,selectCalls=0,detachCalls=0;
unsigned restoreCalls=0,restoreSlot=0;bool restoreWithAmmo=false;uintptr_t ownedBody=0;   // FullPlayerCopyOwnsBody
unsigned reserveCalls=0,foreignReserveCalls=0,foreignTotalCalls=0;bool criticalInitialized=false;
bool reenterReserve=false;
bool hidingCurrent=true,heldReadback=true;const char* heldApplyProblem=nullptr;unsigned lastOwnerSlot=99;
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
    reserveCalls=foreignReserveCalls=foreignTotalCalls=0;reenterReserve=false;hidingCurrent=heldReadback=true;heldApplyProblem=nullptr;lastOwnerSlot=99;aimp::lookWatch={};aimp::lookCheckAt=0;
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
    // Its reload runs: the rounds that are out are the reload's.
    static uint32_t reload[4];reload[0]=uint32_t(aimp::base)+aimp::copy_hands::kReload;reload[1]=uint32_t(context.body);W(context.body+0x378,uint32_t(P(reload)));
    ++s.revision;s.reserves[0].count=8;s.ammo[0]=8;W(P(weapons[0])+0xDC,4);
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));const auto before=ammoCalls;Phase();
    assert(aimp::FullPlayerEquipmentRead().pending&&ammoCalls==before&&aimp::Word(context.inventory+0x70)==4);
    assert(!aimp::FullPlayerEquipmentAppliedItem(77,88,7,2,11,8)); // Partial reconciliation is not application.
    W(context.body+0x378,0);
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
// An animation has the copy: its owner's look is acknowledged after 3 s, applied once the copy is free, and waits for nothing.
void HeldByAnAnimation(){Setup();auto s=Desired();admitted.baseline=false;std::snprintf(admitted.reason,sizeof(admitted.reason),"native_paired_or_death_holds_remote_input");
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(!ammoCalls&&aimp::FullPlayerEquipmentRead().pending);
    aimp::heldLookSince=GetTickCount()-(aimp::kEquipmentHeldMs+1);aimp::RemotePhase(context);auto held=aimp::FullPlayerEquipmentRead();
    assert(!ammoCalls&&!held.pending&&!held.failed&&held.appliedRevision==1&&held.heldLooks==1&&!held.softFailures);
    for(int i=0;i<6;++i){aimp::softAgainAt=(GetTickCount()-2)|1;aimp::RemotePhase(context);}                       // as long as it takes
    held=aimp::FullPlayerEquipmentRead();assert(!ammoCalls&&held.heldLooks==1&&held.appliedRevision==1);
    admitted.baseline=true;admitted.reason[0]=0;aimp::softAgainAt=(GetTickCount()-2)|1;aimp::RemotePhase(context);
    assert(ammoCalls==1&&aimp::FullPlayerEquipmentRead().appliedRevision==1&&!aimp::FullPlayerEquipmentRead().pending&&!aimp::heldLook);
}
// It reloads while it walks on (copy_hands.h): free to go, but nothing changes in its hands until that is over.
void HandsAreBusy(){Setup();auto s=Desired();static uint32_t legs[4],reload[4];const auto body=context.body;
    legs[0]=uint32_t(aimp::base)+aimp::copy_hands::kWalks;reload[0]=uint32_t(aimp::base)+aimp::copy_hands::kReload;legs[1]=reload[1]=uint32_t(body);
    W(body+0x36C,uint32_t(P(legs)));W(body+0x378,uint32_t(P(reload)));W(body+0x294,0x01000000);
    assert(admitted.baseline&&aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(!ammoCalls&&!selectCalls&&aimp::FullPlayerEquipmentRead().pending);
    aimp::heldLookSince=GetTickCount()-(aimp::kEquipmentHeldMs+1);aimp::RemotePhase(context);auto held=aimp::FullPlayerEquipmentRead();
    assert(!ammoCalls&&!held.pending&&held.appliedRevision==1&&!std::strcmp(held.reason,"kept_until_the_copy_is_free"));   // its owner does not wait for it
    W(body+0x294,0);W(body+0x378,0);W(body+0x36C,0);aimp::softAgainAt=(GetTickCount()-2)|1;aimp::RemotePhase(context);
    assert(ammoCalls==1&&!aimp::FullPlayerEquipmentRead().pending&&!aimp::heldLook);
}
void OwnerPutsItAway(){Setup();auto s=Desired();assert(!aimp::FullPlayerEquipmentOwnerPutAway());                      // nothing known of it yet
    s.selected=9;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s)&&!aimp::FullPlayerEquipmentOwnerPutAway());
    Setup();s=Desired();s.selected=1;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s)&&aimp::FullPlayerEquipmentOwnerPutAway());
    Setup();s=Desired();s.selected=1;s.afterMedicalRevision=1;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s)&&!aimp::FullPlayerEquipmentOwnerPutAway());  // it has used it up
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
    // A hide that was cut short: nothing is applied during the stale hold, the session goes on, and the look comes once the copy is free.
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(!ammoCalls&&PassedOver());
    admitted.scriptedHeld=false;hidingCurrent=true;aimp::softAgainAt=(GetTickCount()-2)|1;aimp::RemotePhase(context);
    assert(ammoCalls==1&&!aimp::FullPlayerEquipmentRead().failed&&!aimp::FullPlayerEquipmentRead().pending&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
    {   // The newest look whose presses and medkit use are behind the copy goes first; the ones before it are overtaken.
        aimp::FullPlayerEquipmentState q[4];for(unsigned i=0;i<4;++i){q[i].revision=i+1;q[i].afterTransitionRevision=10+i;}q[3].afterMedicalRevision=1;
        const auto at=[&](size_t i)->const aimp::FullPlayerEquipmentState&{return q[i];};
        assert(aimp::FullPlayerEquipmentNewest(4,9,0,at)==0&&aimp::FullPlayerEquipmentNewest(4,11,0,at)==2&&aimp::FullPlayerEquipmentNewest(4,20,0,at)==3&&
               aimp::FullPlayerEquipmentNewest(4,20,1,at)==4&&aimp::FullPlayerEquipmentNewest(0,20,1,at)==0);
        q[0].afterTransitionRevision=0;assert(aimp::FullPlayerEquipmentNewest(1,0,0,at)==1);}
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
    // Tried again a little later (kEquipmentAgain times soon, then every kEquipmentLaterMs); the session never hears of it.
    aimp::softAgainAt=GetTickCount()-1;aimp::RemotePhase(context);assert(ammoCalls==1&&!aimp::softTries&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
}
// The item in slot 9 cannot be brought to its owner's: the weapon its owner has out is out on the copy all the same (23 weapon switches waited for the marks of an item nobody saw). With the item itself out it is the item's own failure.
void WeaponGoesOnWithoutTheItem(){Setup();auto s=Desired();s.ammo[0]=6;s.selected=0;s.enabled=1;heldApplyProblem="held_runtime_unowned";
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    assert(lastOwnerSlot==0&&selectCalls==1&&!aimp::Word(P(controllers[0])+0x150C)&&aimp::Word(P(controllers[0])+0x1510)==1);
    assert(PassedOver()&&!aimp::FullPlayerEquipmentRead().receiptCount&&aimp::softAgainAt);   // the item's counts are not proved, and tried again
    heldApplyProblem=nullptr;aimp::softAgainAt=(GetTickCount()-2)|1;aimp::RemotePhase(context);
    assert(aimp::FullPlayerEquipmentRead().receiptCount==1&&!aimp::softTries&&selectCalls==1);
    Setup();s=Desired();s.ammo[0]=6;s.selected=9;s.enabled=0;heldApplyProblem="held_runtime_unowned";
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(lastOwnerSlot==9&&!selectCalls&&PassedOver());
    for(unsigned i=0;i<8;++i){aimp::softAgainAt=(GetTickCount()-2)|1;aimp::RemotePhase(context);assert(aimp::softAgainAt);}   // never for good
}
// Rounds that a finished reload has left out (+DC) stay there in retail until the next one. They kept the clip, and with it the weapon, from the
// copy for as long as its owner's clip was another one (clip 2 with 2 left out, its owner's 6; it fired again when its owner had 2).
void LeftoverRoundsKeepNothingBack(){
    assert(aimp::FullPlayerLeftoverRounds(2,false,true)&&!aimp::FullPlayerLeftoverRounds(0,false,true)&&!aimp::FullPlayerLeftoverRounds(2,true,true)&&!aimp::FullPlayerLeftoverRounds(2,false,false));
    assert(aimp::FullPlayerChambers(6,4,true,2,false)==4);    // its owner has reloaded: no spent cases
    assert(aimp::FullPlayerChambers(6,5,true,6,false)==6);    // its owner has fired: the case stays in the revolver
    assert(aimp::FullPlayerChambers(6,5,true,6,true)==5&&aimp::FullPlayerChambers(6,4,false,0,false)==6);
    const auto gun=P(weapons[0]),hands=P(controllers[0]);
    // After a throw: slot 9 is empty, its owner has its full revolver out, the copy's has 2 and 2 left out.
    Setup();auto s=Desired();s.ammo[0]=6;s.selected=0;s.enabled=1;W(gun+0xE0,2);W(gun+0xDC,2);W(gun+0xE4,2);W(hands+0x150C,9);
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);auto now=aimp::FullPlayerEquipmentRead();
    assert(now.appliedRevision==1&&!now.pending&&now.roundsLeftOver==1&&selectCalls==1&&!aimp::Word(hands+0x150C)&&aimp::Word(hands+0x1510)==1&&aimp::Word(gun+0xE0)==6&&!aimp::Word(gun+0xDC));
    // Its owner fires: the case stays. Its owner reloads: the chambers are its clip, so the copy's next reload is of the same kind as its owner's.
    W(gun+0xE4,6);s.ammo[0]=2;++s.revision;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::ownAction={};aimp::ownAction.pausedAt=GetTickCount()|1;aimp::RemotePhase(context);
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==2&&aimp::Word(gun+0xE0)==2&&aimp::Word(gun+0xE4)==6);
    s.ammo[0]=4;++s.revision;W(gun+0xE0,6);assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::ownAction={};aimp::ownAction.pausedAt=GetTickCount()|1;aimp::RemotePhase(context);
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==3&&aimp::Word(gun+0xE0)==4&&aimp::Word(gun+0xE4)==4);aimp::ownAction={};
    // While the reload runs nothing is touched, whatever the rest of the body says.
    Setup();s=Desired();s.ammo[0]=6;W(gun+0xE0,2);W(gun+0xDC,2);static uint32_t reload[4];reload[0]=uint32_t(aimp::base)+aimp::copy_hands::kReload;reload[1]=uint32_t(context.body);
    W(context.body+0x378,uint32_t(P(reload)));assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    assert(aimp::FullPlayerEquipmentRead().pending&&aimp::Word(gun+0xDC)==2&&aimp::Word(gun+0xE0)==2&&!ammoCalls&&!aimp::FullPlayerEquipmentRead().roundsLeftOver);
    W(context.body+0x378,0);aimp::RemotePhase(context);assert(aimp::FullPlayerEquipmentRead().appliedRevision==1&&!aimp::Word(gun+0xDC)&&aimp::Word(gun+0xE0)==6);
    // Left out, but in nobody's way (its owner's count includes them): the game's own state stays.
    Setup();s=Desired();s.ammo[0]=6;W(gun+0xDC,2);assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==1&&aimp::Word(gun+0xDC)==2&&!aimp::FullPlayerEquipmentRead().roundsLeftOver);
}
// Something else of the look never comes (here: anything, by the twin's lever): the weapon its owner fires is out at once, and the revision stays open.
void TheWeaponWaitsForNothing(){Setup();auto s=Desired();s.ammo[0]=6;s.selected=0;s.enabled=1;W(P(controllers[0])+0x150C,9);aimp::twinStuck=true;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);auto now=aimp::FullPlayerEquipmentRead();
    assert(selectCalls==1&&!aimp::Word(P(controllers[0])+0x150C)&&aimp::Word(P(controllers[0])+0x1510)==1&&now.pending&&now.selectedEarly==1);
    aimp::RemotePhase(context);assert(selectCalls==1);aimp::twinStuck=false;aimp::RemotePhase(context);assert(aimp::FullPlayerEquipmentRead().appliedRevision==1);
    // Never under an animation, and never an item.
    Setup();aimp::twinStuck=true;W(context.body+0x294,0x01000000);assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(!selectCalls);
    Setup();s.selected=9;s.enabled=0;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(!selectCalls);aimp::twinStuck=false;
}
// The copy's own game took another slot out after the look was applied: the newest look is given again, without anyone waiting for it.
void NewestLookComesBack(){Setup();auto s=Desired();s.ammo[0]=6;s.selected=0;s.enabled=1;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(selectCalls==1&&aimp::FullPlayerEquipmentRead().appliedRevision==1);
    W(P(controllers[0])+0x150C,9);
    aimp::lookCheckAt=0;aimp::RemotePhase(context);assert(aimp::lookWatch.since&&!aimp::syncState.pending);   // just now: may be on its way
    aimp::lookWatch.since=GetTickCount()-aimp::FullPlayerLookWatch::kFirstMs;aimp::lookCheckAt=0;aimp::RemotePhase(context);
    auto now=aimp::FullPlayerEquipmentRead();assert(aimp::syncState.pending&&!now.pending&&now.appliedRevision==1&&now.looksRepaired==1);
    aimp::RemotePhase(context);assert(selectCalls==2&&!aimp::Word(P(controllers[0])+0x150C)&&!aimp::syncState.pending);
    // Held by an animation: left alone.
    W(P(controllers[0])+0x150C,9);admitted.baseline=false;aimp::lookWatch.since=GetTickCount()-60000;aimp::lookCheckAt=0;aimp::RemotePhase(context);
    assert(!aimp::syncState.pending&&!aimp::lookWatch.since);admitted.baseline=true;
}
// The jack's own clock (copy_hand.h): it stands still while the owner's newest look has the jack out, for the copy alone.
unsigned selections=0;uint32_t __fastcall SelectionDouble(void*,void*){++selections;return 0;}
void TheJackStaysAsItsOwnerHasIt(){
    alignas(16) static unsigned char service[0x400],selection[0x20],act[0x20];Setup();std::memset(service,0,sizeof(service));std::memset(selection,0,sizeof(selection));
    W(P(selection),uint32_t(P(service)));W(P(service)+0x24,uint32_t(context.body));const float late=9.f;
    const auto clock=[&]{float v=0;std::memcpy(&v,selection+8,4);return v;};const auto runs=[&]{std::memcpy(selection+8,&late,4);aimp::SelectSlot(selection,nullptr);return clock();};
    aimp::originalSlotSelection=reinterpret_cast<decltype(aimp::originalSlotSelection)>(&SelectionDouble);ownedBody=context.body;
    aimp::FullPlayerEquipmentSetHand(true);aimp::remoteAllowed=true;aimp::ownerSlot=2;W(P(controllers[0])+0x150C,2);
    assert(runs()==0&&selections==1);
    aimp::ownerSlot=1;assert(runs()==late);aimp::ownerSlot=2;W(P(controllers[0])+0x150C,1);assert(runs()==late);W(P(controllers[0])+0x150C,2);
    ownedBody=0;assert(runs()==late);ownedBody=context.body;                       // this machine's own player
    aimp::FullPlayerEquipmentSetHand(false);assert(runs()==late&&aimp::full_player_held::selectMs==aimp::full_player_held::kFollowMs);
    aimp::FullPlayerEquipmentSetHand(true);assert(aimp::full_player_held::selectMs==aimp::full_player_held::kSelectMs);ownedBody=0;
    // Another slot than its owner's is put right after 0.3 s, but not while the copy strikes.
    Setup();auto s=Desired();s.ammo[0]=6;s.selected=0;s.enabled=1;assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));aimp::RemotePhase(context);assert(selectCalls==1);
    std::memset(act,0,sizeof(act));W(P(act)+0x1C,0x23u<<16);W(context.body+0x388,uint32_t(P(act)));W(P(controllers[0])+0x150C,2);
    aimp::lookCheckAt=0;aimp::RemotePhase(context);assert(!aimp::lookWatch.since);
    W(context.body+0x388,0);aimp::lookCheckAt=0;aimp::RemotePhase(context);assert(aimp::lookWatch.since);
    aimp::lookWatch.since=GetTickCount()-aimp::copy_hand::kSlotMs;aimp::lookCheckAt=0;aimp::RemotePhase(context);
    assert(aimp::syncState.pending&&aimp::syncState.looksRepaired==1&&!aimp::FullPlayerEquipmentRead().pending);
}
// story_item.h: a detonator that cannot be built leaves the copy's hand empty; the rest of the look is applied, and the revolver never takes its place.
void MissingStoryItem(){
    Setup();aimp::testFlashback=true;W(P(controllers[0]),0);aimp::leases[0]={};aimp::published=0;aimp::attempted=2;aimp::storyMissing=2;
    auto s=Desired();s.presentMask=2;s.ammo[0]=s.ammoKind[0]=0;s.ammo[1]=1;s.ammoKind[1]=3;s.selected=1;s.enabled=1;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(aimp::FullPlayerEquipmentRead().appliedRevision==1&&!aimp::FullPlayerEquipmentRead().pending&&!restoreCalls);
    assert(!(aimp::Word(P(controllers[0])+0x1510)&255)&&!aimp::Word(P(controllers[0])+4));
    // Another copy tries it again.
    Setup();W(P(controllers[0]),0);aimp::leases[0]={};aimp::published=aimp::attempted=0;aimp::storyMissing=2;
    assert(aimp::FullPlayerEquipmentSubmit(77,88,7,s));Phase();
    assert(restoreCalls==1&&restoreSlot==1&&!aimp::storyMissing&&aimp::FullPlayerEquipmentRead().pending);
    aimp::attemptedAt[1]=GetTickCount()-4000;Phase();assert(aimp::storyMissing==2);Phase();assert(!aimp::FullPlayerEquipmentRead().pending);
    aimp::testFlashback=false;aimp::storyMissing=0;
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
}
namespace aimp {
namespace private_hiding_graph {void AllocationReturned(uintptr_t,uintptr_t){}}
// This fixture exercises equipment synchronization, not context recycling.
// Only the dedicated retirement fixture may supply completed native receipts.
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt&){return false;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return {};}
void FullPlayerRetirementPhase(uintptr_t,void*,unsigned){}
bool FullPlayerHeldPrepareRetirementReceipt(const FullPlayerRetirementReceipt&){return false;}
FullPlayerRetirementResult FullPlayerHeldFinalizeRetirement(const FullPlayerRetirementReceipt&){return FullPlayerRetirementResult::Refused;}
bool FullPlayerHeldAdoptPlayer(uint64_t,uintptr_t,uint32_t){return true;}
FullPlayerEquipmentRetirementSnapshot FullPlayerHeldRetirementRead(){return {};}
bool FullPlayerHeldRebindRetired(const FullPlayerNativeContext&,uintptr_t,uint64_t){return false;}
const char* FullPlayerHeldRebindRefusal(){return "held_test_refusal";}
bool FullPlayerHeldPrepareWithoutCatalog(const FullPlayerRetirementReceipt&){return true;}
bool FullPlayerHeldAdoptRetiredForCleanup(const FullPlayerNativeContext&,uintptr_t,uint64_t){return false;}
bool FullPlayerHeldInstall(uintptr_t){return true;}
bool FullPlayerCopyOwnsBody(uintptr_t body){return ::ownedBody&&body==::ownedBody;}   // the copy's own slot requests (SelectSlot)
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
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=context;return generation==context.generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return admitted;}
const char* FullPlayerCopyLoopback(bool){return "disabled";}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
int main(){OrderedAmmo();HeldByAnAnimation();HandsAreBusy();OwnerPutsItAway();PairedRetirementDependency();ScriptedHoldAndTimerClock();SelectionRemovalAndRetirement();WeaponGoesOnWithoutTheItem();LeftoverRoundsKeepNothingBack();TheWeaponWaitsForNothing();NewestLookComesBack();TheJackStaysAsItsOwnerHasIt();PrivateReloadQueryAndDebit();PrivateReserveGrantReloadAndRetirement();PrivateMaterialGrantsDebitsAndCleanup();AppliedItemReceiptHistory();PrivateGatingProgression();NonFirearmNativeSlots();MissingStoryItem();std::puts("full_player_equipment_sync: ordered clip, private inventory, historical native item receipts, gating progression and exact retirement adapter tests PASS");}

namespace aimp { bool FullPlayerHeldRebindCrossLoad(const FullPlayerNativeContext&,uintptr_t,uint64_t) noexcept {return false;} }
namespace aimp::private_hiding_graph {void NoteAbandoned(uintptr_t){}}   // the image of a joining friend leaves these out (fresh_checkpoint.cpp)
