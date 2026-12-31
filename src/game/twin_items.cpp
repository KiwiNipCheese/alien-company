#include "game/twin_items.h"
#include "game/twin_items_model.h"
#include "game/full_player_equipment.h"
#include "game/full_player_thrown.h"
#include "game/full_player_heal.h"
#include "game/character_spawn.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
// Retail SHA256 dde66521798aae8c39ed4e7a3400f561fcecfff83619d1426b9e0cedf5819a90.
// RVAs, preferred base 00400000 (verified against the Ghidra cache and AI.exe bytes):
//   3AA4E0 thiscall(inventory,item,qty) ret 8 -> 39BB20(item,qty,0): the grant pickups use
//   3D4520 thiscall(inventory,row) ret 4: the radial menu's row pick (callers 40ED03/4189C1/43F9BB
//          UI, 3D4CF9); classes 3/7/8 queue +3BF0/+3BF4 (373AC0's fields), class 1 selects natively
//   3D7860 thiscall(controller,slot,draw,flag) ret C: weapon slot select (full_player_equipment)
//   38EB50 thiscall(inventory): item vt+4 can-use, vt+8 use on player [0], 38DEA0 debit
//   39CB30 thiscall(inventory): held OnActivate (caller 26384F, the held graph's entity method)
//   3D4830 thiscall(inventory): throw (caller 24C1A5, the held graph's throw method)
//   3AD7E0 thiscall(weapon,kind) ret 4: another ammunition type for the selected weapon (starts its reload)
using GrantFn=bool(__thiscall*)(void*,uintptr_t,uint32_t);
using RowFn=void(__thiscall*)(void*,int);
using SlotFn=void(__thiscall*)(void*,unsigned,unsigned,unsigned);
using InventoryFn=void(__thiscall*)(void*);
using AmmoFn=bool(__thiscall*)(void*,uint32_t);
uintptr_t base=0;bool installed=false,attempted=false;const char* installReason="not_installed";
SRWLOCK lock=SRWLOCK_INIT;
twin_items::Op queue[4];unsigned queued=0;
struct Result {uint32_t seq=0,tick=0;char op[48]{};char result[48]{};char item[32]{};int before=-1,after=-1;};
Result ring[12];uint32_t seq=0;
bool Copy(uintptr_t at,void* out,size_t n){if(at<0x10000)return false;__try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Name(uintptr_t item,char* out,size_t n){
    out[0]=0;const auto text=Word(item+8);if(!text)return false;
    for(size_t i=0;i+1<n;++i){char c=0;if(!Copy(text+i,&c,1))return false;out[i]=c;if(!c)return true;}
    out[n-1]=0;return false;
}
// Exact retail bytes, or our own MinHook detour already patched over them (an E9
// into this module: full_player_heal/held/thrown hook 38EB50/39CB30/3D4830).
bool Matches(uintptr_t rva,const uint8_t* bytes,size_t n){
    uint8_t got[16]{};if(n>sizeof(got)||!Copy(base+rva,got,n))return false;
    if(!std::memcmp(got,bytes,n))return true;
    if(got[0]!=0xE9)return false;int32_t rel=0;std::memcpy(&rel,got+1,4);
    const auto target=base+rva+5+uintptr_t(rel);HMODULE self=nullptr,owner=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&Matches),&self);
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(target),&owner);
    return self&&owner==self;
}
bool Install(uintptr_t image){
    if(installed)return image==base;if(attempted)return false;attempted=true;base=image;
    const uint8_t grant[]={0x8B,0x44,0x24,0x04,0x85,0xC0,0x75,0x05,0x32,0xC0,0xC2,0x08,0x00};
    const uint8_t row[]={0x83,0xEC,0x1C,0x8B,0x44,0x24,0x20,0x55,0x8B,0xE9};
    const uint8_t slot[]={0x53,0x8A,0x5C,0x24,0x10,0x56,0x57};
    const uint8_t use[]={0x56,0x8B,0xF1,0x83,0xBE,0xC8,0x3B,0,0,0};
    const uint8_t activate[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    const uint8_t toss[]={0x83,0xEC,0x74,0x53,0x56};
    const uint8_t ammo[]={0x83,0xEC,0x08,0x56,0x8B,0xF1};
    if(!Matches(0x3AA4E0,grant,sizeof(grant)))installReason="signature_3AA4E0";
    else if(!Matches(0x3D4520,row,sizeof(row)))installReason="signature_3D4520";
    else if(!Matches(0x3D7860,slot,sizeof(slot)))installReason="signature_3D7860";
    else if(!Matches(0x38EB50,use,sizeof(use)))installReason="signature_38EB50";
    else if(!Matches(0x39CB30,activate,sizeof(activate)))installReason="signature_39CB30";
    else if(!Matches(0x3D4830,toss,sizeof(toss)))installReason="signature_3D4830";
    else if(!Matches(0x3AD7E0,ammo,sizeof(ammo)))installReason="signature_3AD7E0";
    else {installed=true;installReason="ready";}
    AIMP_INFO("twin items: installed=%d (%s)",int(installed),installReason);return installed;
}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(base&&Word(base+0x134EF40)){
    section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    if(!Word(base+0x134EF40)){LeaveCriticalSection(section);section=nullptr;}}}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
// One player's native inventory view: the local player ([world+44], player array [0])
// or the copy (FullPlayerCopyContext). Read-only.
struct Side {uintptr_t inventory=0,body=0,controller=0;};
bool LocalSide(Side& s){
    s={};const auto world=Word(base+0x12F0C88),list=world?Word(world+8):0;
    const auto first=list&&Word(list+0x84)?Word(Word(list+0x80)):0u;
    s.inventory=world?Word(world+0x44):0;s.body=s.inventory?Word(s.inventory+0x3BC0):0;
    if(!s.body||s.body!=first||Word(s.body)!=base+0xEF5D80)return false;
    s.controller=Word(s.body+0x1100);return s.controller&&Word(s.controller+0x1528)==s.body;
}
bool CopySide(Side& s){
    s={};FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false)||c.base!=base)return false;
    s.inventory=c.inventory;s.body=c.body;
    if(!s.body||Word(s.inventory+0x3BC0)!=s.body||Word(s.body)!=base+0xEF5D80)return false;
    s.controller=Word(s.body+0x1100);return s.controller&&Word(s.controller+0x1528)==s.body;
}
int Row(uintptr_t inventory,const char* name,uintptr_t* item=nullptr){
    for(int i=0;i<34;++i){const auto at=Word(inventory+0x68+20*i);char text[32];
        if(at&&Name(at,text,sizeof(text))&&!std::strcmp(text,name)){if(item)*item=at;return i;}}
    return -1;
}
int Count(uintptr_t inventory,const char* name){const int row=Row(inventory,name);return row<0?0:int(Word(inventory+0x68+20*row+8));}
uintptr_t CatalogItem(const char* name){
    const auto world=Word(base+0x12F0C88),catalog=world?Word(world+0x40):0;
    if(!catalog||Word(catalog)!=base+0xEF3EA4)return 0;
    uintptr_t node=Word(catalog+4);
    for(unsigned n=0;node&&n<4096;++n,node=Word(node+8)){const auto item=Word(node);char text[32];
        if(item&&Name(item,text,sizeof(text))&&!std::strcmp(text,name))return item;}
    return 0;
}
void Record(const twin_items::Op& op,const char* result,const char* item,int before,int after){
    AcquireSRWLockExclusive(&lock);
    auto& r=ring[seq%_countof(ring)];r={};r.seq=++seq;r.tick=GetTickCount();
    std::snprintf(r.op,sizeof(r.op),"%s",twin_items::Describe(op).c_str());
    std::snprintf(r.result,sizeof(r.result),"%s",result);std::snprintf(r.item,sizeof(r.item),"%s",item?item:"");
    r.before=before;r.after=after;ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("twin items: %s -> %s (item '%s' %d -> %d)",r.op,result,item?item:"",before,after);
}
void Run(const twin_items::Op& op){
    Side s;if(!LocalSide(s)){Record(op,"no_local_player","",-1,-1);return;}
    auto* inventory=reinterpret_cast<void*>(s.inventory);
    switch(op.kind){
    case twin_items::Kind::Give:{
        const auto item=CatalogItem(op.name);if(!item){Record(op,"give_not_in_catalog",op.name,-1,-1);return;}
        const int before=Count(s.inventory,op.name);
        const bool ok=reinterpret_cast<GrantFn>(base+0x3AA4E0)(inventory,item,op.count);
        const int after=Count(s.inventory,op.name);
        Record(op,ok&&after>before?"given":"give_refused",op.name,before,after);return;}
    case twin_items::Kind::SelectItem:{
        uintptr_t item=0;const int row=Row(s.inventory,op.name,&item);
        if(row<0){Record(op,"select_not_held",op.name,0,0);return;}
        const int count=int(Word(s.inventory+0x68+20*row+8));if(count<=0){Record(op,"select_empty",op.name,count,count);return;}
        reinterpret_cast<RowFn>(base+0x3D4520)(inventory,row);
        const char* result=Word(s.inventory+0x3BEC)==item?"select_current":Word(s.inventory+0x3BF0)==item?"select_queued":
            Word(item+0xC)==1?"select_weapon_requested":"select_not_queued";
        Record(op,result,op.name,count,int(Word(s.inventory+0x68+20*row+8)));return;}
    case twin_items::Kind::SelectSlot:{
        const auto before=Word(s.controller+0x150C);
        if((Word(s.body+0x294)>>24)!=0){Record(op,"select_busy","",int(before),int(before));return;}
        if(op.slot<7&&!Word(s.controller+4*op.slot)){Record(op,"slot_empty","",int(before),int(before));return;}
        reinterpret_cast<SlotFn>(base+0x3D7860)(reinterpret_cast<void*>(s.controller),op.slot,op.slot!=twin_items::HolsterSlot,0);
        const auto after=Word(s.controller+0x150C);
        Record(op,after==op.slot?"slot_selected":"slot_requested","",int(before),int(after));return;}
    case twin_items::Kind::Use:
    case twin_items::Kind::Activate:
    case twin_items::Kind::Throw:{
        const auto item=Word(s.inventory+0x3BC8);char name[32]{};
        if(!item||!Name(item,name,sizeof(name))){Record(op,"nothing_selected","",-1,-1);return;}
        const int before=Count(s.inventory,name);const auto kind=Word(item+0xC);
        if(op.kind==twin_items::Kind::Throw&&kind!=3&&kind!=8){Record(op,"throw_not_throwable",name,before,before);return;}
        const auto thrown=FullPlayerThrownRead().createdLocal;
        const auto rva=op.kind==twin_items::Kind::Use?0x38EB50u:op.kind==twin_items::Kind::Activate?0x39CB30u:0x3D4830u;
        reinterpret_cast<InventoryFn>(base+rva)(inventory);
        const int after=Count(s.inventory,name);
        const char* result=op.kind==twin_items::Kind::Throw?(FullPlayerThrownRead().createdLocal!=thrown?"thrown":"throw_called"):
            op.kind==twin_items::Kind::Use?"used":"activated";
        Record(op,result,name,before,after);return;}
    case twin_items::Kind::Ammo:{
        const auto slot=Word(s.controller+0x150C);const auto weapon=slot<7&&slot!=2&&slot!=6?Word(s.controller+4*slot):0u;
        if(!weapon){Record(op,"no_firearm_selected","",int(slot),int(slot));return;}
        const auto before=Word(weapon+0xD0);reinterpret_cast<AmmoFn>(base+0x3AD7E0)(reinterpret_cast<void*>(weapon),op.count);
        const auto after=Word(weapon+0xD0);Record(op,after==op.count?"ammo_selected":"ammo_refused","",int(before),int(after));return;}
    default:Record(op,"unknown","",-1,-1);
    }
}
void SideJson(std::string& out,const char* label,bool valid,const Side& s){
    char row[700];
    if(!valid){_snprintf_s(row,sizeof(row),_TRUNCATE,"\"%s\":null",label);out+=row;return;}
    char held[32]{},current[32]{},pending[32]{},selected[32]{},drawing[32]{};
    if(const auto at=Word(s.inventory+0x3BE0))Name(at,drawing,sizeof(drawing));
    const auto runtime=Word(s.controller+9*4);if(runtime)Name(Word(runtime+0x44),held,sizeof(held));
    if(const auto at=Word(s.inventory+0x3BEC))Name(at,current,sizeof(current));
    if(const auto at=Word(s.inventory+0x3BF0))Name(at,pending,sizeof(pending));
    if(const auto at=Word(s.inventory+0x3BC8))Name(at,selected,sizeof(selected));
    uint8_t pendingFlag=0,drawn=0,activated=0;Copy(s.inventory+0x3BF4,&pendingFlag,1);Copy(s.controller+0x1510,&drawn,1);
    if(const auto at=Word(s.inventory+0x3BC8))Copy(at+0x6C,&activated,1);
    _snprintf_s(row,sizeof(row),_TRUNCATE,"\"%s\":{\"body\":\"%08X\",\"id\":%u,\"slot\":%u,\"drawn\":%u,\"held\":\"%s\",\"selectedItem\":\"%s\","
        "\"activated\":%u,\"current\":\"%s\",\"pending\":\"%s\",\"pendingFlag\":%u,\"drawingFlag\":%u,\"drawing\":\"%s\",\"action\":\"%06X\",\"actionFlags\":%u,\"counts\":{",
        label,unsigned(s.body),Word(s.body+0x50),Word(s.controller+0x150C),unsigned(drawn),held,selected,unsigned(activated),current,pending,unsigned(pendingFlag),
        Word(s.inventory+0x3BE8)&255u,drawing,Word(Word(s.body+0x36C))?(Word(Word(s.body+0x36C))-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)))&0xFFFFFFu:0u,Word(Word(s.body+0x36C)+8)&255u);
    out+=row;bool first=true;
    for(int i=0;i<34;++i){const auto item=Word(s.inventory+0x68+20*i);char name[32];
        if(!item||!Name(item,name,sizeof(name))||!name[0])continue;
        bool plain=true;for(const char* c=name;*c;++c)plain&=(*c>='a'&&*c<='z')||(*c>='0'&&*c<='9')||*c=='_';if(!plain)continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":%u",first?"":",",name,Word(s.inventory+0x68+20*i+8));out+=row;first=false;}
    // Each firearm of this player ([clip, rounds in the reload, ammunition kind], null: none) and its controller's trigger
    // bytes: +A0 wants to fire, +A3 pulled, +A4 the shot is due, +A8 held back (3C3B10/3C92E0).
    out+="},\"guns\":[";
    for(unsigned slot=0;slot<6;++slot){const auto gun=slot==2?0u:Word(s.controller+4*slot);
        if(gun)_snprintf_s(row,sizeof(row),_TRUNCATE,"%s[%u,%u,%d]",slot?",":"",Word(gun+0xE0),Word(gun+0xDC),int(Word(gun+0xD0)));
        else _snprintf_s(row,sizeof(row),_TRUNCATE,"%snull",slot?",":"");
        out+=row;}
    const auto trigger=Word(s.controller+0xA0);
    // The controller's own state (+152C: now, wanted; 3A260: 1 idle, 2 activating, 3/4 unholstering, 5 holding, 6 aiming, 8 recoiling,
    // 9 reloading, 10/11 holstering, 14 meleeing, 15 full-body animation) and its gun layer act (body+388) with the tree it plays.
    // aimUp: its action service asks for the aim that holds a raised tracker or weapon up (2807D0, +3E4).
    const auto arms=Word(s.controller+0x152C),act=Word(s.body+0x388),aim=Word(s.body+0x380),tree=act?Word(act+0x14):0u,aimTree=aim?Word(aim+0x14):0u;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"trigger\":[%u,%u,%u,%u],\"arms\":[%d,%d],\"aimUp\":%u,\"gunLayer\":[%u,\"%08X\",%u,\"%08X\"]}",trigger&255u,trigger>>24,Word(s.controller+0xA4)&255u,Word(s.controller+0xA8)&255u,
        int(Word(arms+4)),int(Word(arms+0x118)),Word(Word(s.body+0x3AD0)+0x3E4)?1u:0u,act?Word(act+0x1C)>>16:0u,tree?Word(tree+0x38):0u,aim?Word(aim+0x1C)>>16:0u,aimTree?Word(aimTree+0x38):0u);out+=row;
}
void ReleaseJson(std::string& out,const char* label,const FullPlayerThrownSnapshot::Release& r){
    char row[256];const auto now=GetTickCount();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"\"%s\":{\"serial\":%u,\"ageMs\":%d,\"key\":\"%08X\",\"origin\":[%.3f,%.3f,%.3f],\"velocity\":[%.3f,%.3f,%.3f]}",
        label,r.serial,r.serial?int(now-r.tick):-1,r.key,r.origin[0],r.origin[1],r.origin[2],r.velocity[0],r.velocity[1],r.velocity[2]);
    out+=row;
}
} // namespace

const char* TwinItemsCommand(const std::string& command){
    twin_items::Op op;if(const char* refused=twin_items::Parse(command,op))return refused;
    AcquireSRWLockExclusive(&lock);const bool ok=queued<_countof(queue);if(ok)queue[queued++]=op;ReleaseSRWLockExclusive(&lock);
    return ok?"item_queued":"item_busy";
}
void TwinItemsPhase(uintptr_t image,void* manager,unsigned mode){
    if(mode==1||mode==2||!image)return;
    AcquireSRWLockShared(&lock);const bool any=queued!=0;ReleaseSRWLockShared(&lock);if(!any)return;
    if(!Install(image)){
        twin_items::Op ops[4];unsigned n=0;
        AcquireSRWLockExclusive(&lock);n=queued;std::memcpy(ops,queue,sizeof(ops));queued=0;ReleaseSRWLockExclusive(&lock);
        for(unsigned i=0;i<n;++i)Record(ops[i],installReason,"",-1,-1);return;
    }
    Execution e;
    if(!e.section||Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager)||!Word(base+0x134EF3C)||!CharacterSpawnGeneration())return;
    twin_items::Op ops[4];unsigned n=0;
    AcquireSRWLockExclusive(&lock);n=queued;std::memcpy(ops,queue,sizeof(ops));queued=0;ReleaseSRWLockExclusive(&lock);
    for(unsigned i=0;i<n;++i)Run(ops[i]);
}
std::string TwinItemsJson(){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    std::string out;char row[512];
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"reason\":\"%s\",",installed?"true":"false",installReason);out+=row;
    Side local,copy;SideJson(out,"local",LocalSide(local),local);out+=",";SideJson(out,"copy",CopySide(copy),copy);
    out+=",\"ops\":[";
    AcquireSRWLockShared(&lock);const auto now=GetTickCount();bool first=true;
    const uint32_t n=seq<_countof(ring)?seq:uint32_t(_countof(ring));
    for(uint32_t k=0;k<n;++k){const auto& r=ring[(seq-n+k)%_countof(ring)];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"seq\":%u,\"op\":\"%s\",\"result\":\"%s\",\"item\":\"%s\",\"before\":%d,\"after\":%d,\"ageMs\":%u}",
            first?"":",",r.seq,r.op,r.result,r.item,r.before,r.after,now-r.tick);out+=row;first=false;}
    const unsigned pending=queued;ReleaseSRWLockShared(&lock);
    const auto t=FullPlayerThrownRead();const auto h=FullPlayerHealRead();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"queued\":%u,\"thrown\":{\"available\":%s,\"failed\":%s,\"reason\":\"%s\",\"created\":%u,\"createdRemote\":%u,\"createdLocal\":%u,"
        "\"placedRemote\":%u,\"placedLocal\":%u,\"active\":%u,\"retired\":%u,\"refused\":%u,\"operandVisits\":%u,\"providerVisits\":%u,",
        pending,t.available?"true":"false",t.failed?"true":"false",t.reason?t.reason:"",t.created,t.createdRemote,t.createdLocal,
        t.placedRemote,t.placedLocal,t.active,t.retired,t.refused,t.operandVisits,t.providerVisits);out+=row;
    ReleaseJson(out,"lastRemote",t.lastRemote);out+=",";ReleaseJson(out,"lastLocal",t.lastLocal);
    _snprintf_s(row,sizeof(row),_TRUNCATE,"},\"heal\":{\"available\":%s,\"sourceEnabled\":%s,\"pending\":%s,\"failed\":%s,\"reason\":\"%s\",\"revision\":%u,"
        "\"appliedRevision\":%u,\"sourceCompletedRevision\":%u,\"sourceQueued\":%u,\"beforeHealth\":%u,\"afterHealth\":%u,\"beforeCount\":%u,\"afterCount\":%u,\"softFailures\":%u,\"sourceMissed\":%u}}",
        h.available?"true":"false",h.sourceEnabled?"true":"false",h.pending?"true":"false",h.failed?"true":"false",h.reason?h.reason:"",
        h.revision,h.appliedRevision,h.sourceCompletedRevision,h.sourceQueued,h.beforeHealth,h.afterHealth,h.beforeCount,h.afterCount,h.softFailures,h.sourceMissed);out+=row;
    return out;
}
}
