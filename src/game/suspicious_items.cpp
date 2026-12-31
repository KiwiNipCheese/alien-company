#include "game/suspicious_items.h"
#include "game/full_player_thrown.h"
#include "game/full_player_copy.h"
#include "game/own_acts.h"
#include "core/code_signature.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
// Retail SHA256 dde66521...; RVAs, preferred base 00400000.
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
void Put(uintptr_t at,const float v[3]){__try{std::memcpy(reinterpret_cast<void*>(at),v,12);}__except(EXCEPTION_EXECUTE_HANDLER){}}

using NotifyFn=void(__thiscall*)(void*);NotifyFn originalNotify=nullptr;

constexpr unsigned kRows=16,kAgents=12;
struct Agent {uint32_t id=0,species=0,count=0,skipped=0,first=0,last=0;};
struct Row {uintptr_t object=0;uint32_t pair[2]{},serial=0,item=0,notifies=0,started=0,last=0;const char* role="other";
    float pos[3]{};bool backstage=false;unsigned agentCount=0;Agent agents[kAgents]{};
    uint32_t thrown=0;bool remote=false;};   // own_acts.h: which throw of a player it is, and whose
Row rows[kRows];unsigned serial=0,notifies=0;

// The process's characters: 18 entries of B0 bytes, [entry] = body (also full_player_ownership.cpp).
uintptr_t Character(uint32_t first,uint32_t second){
    for(unsigned i=0;i<18;++i){const auto body=Word(base+0x1307A48+i*0xB0);
        if(body&&Word(body)==base+0xEF5D80&&Word(body+0x54)==first&&Word(body+0x58)==second)return body;}
    return 0;
}
Row* Find(uintptr_t object,const uint32_t* pair){
    for(auto& r:rows)if(r.object==object&&r.pair[0]==pair[0]&&r.pair[1]==pair[1])return &r;return nullptr;}
const char* Role(const uint32_t* pair){FullPlayerNativeContext owner;uintptr_t source=0;
    if(!FullPlayerThrownSourcePair(pair[0],pair[1],owner,source))return "other";
    return source&&source==owner.local?"local":"copy";}
void __fastcall Notify(void* self,void*){
    const auto object=reinterpret_cast<uintptr_t>(self),record=uintptr_t(Word(object+0x14)),list=uintptr_t(Word(object+8));
    const auto count=Word(object+0xC);const bool backstage=Byte(record+0x55)!=0;
    Agent seen[kAgents]{};unsigned n=0;
    for(uint32_t i=0;i<count&&i<64&&n<kAgents;++i){uint32_t pair[2]{};if(!Copy(list+8*i,pair,8))break;
        const auto body=Character(pair[0],pair[1]);if(!body)continue;
        seen[n].id=Word(body+0x50);seen[n].species=Word(Word(body+0x64)+4);seen[n++].skipped=Byte(body+0x2DA)&&!backstage;}
    uint32_t owner[2]{};Copy(record+0x14,owner,8);bool known=false;{Lock l;known=Find(object,owner)!=nullptr;}
    const char* role=known?nullptr:Role(owner); // Takes the native execution lock: never under ours.
    float pos[3]{};const bool havePos=Copy(record+8,pos,12)&&std::isfinite(pos[0])&&std::isfinite(pos[1])&&std::isfinite(pos[2]);
    // The own player's: the partner is told where it lies. The partner's: they come to where its owner sees it (own_acts.h).
    uint32_t thrown=0;bool remote=false;if(!known)thrown=FullPlayerThrownSerial(owner[0],owner[1],remote);
    else{Lock l;if(const auto* row=Find(object,owner)){thrown=row->thrown;remote=row->remote;}}
    if(thrown&&havePos){if(!remote)OwnActsRests(thrown,pos);else if(OwnActsRestPlace(thrown,pos))Put(record+8,pos);}
    {Lock l;++notifies;
        const auto now=GetTickCount();auto* row=Find(object,owner);
        if(!row&&role){row=rows;for(auto& r:rows)if(r.serial<row->serial)row=&r;
            *row={};row->object=object;std::memcpy(row->pair,owner,8);row->serial=++serial;row->started=now;row->role=role;row->thrown=thrown;row->remote=remote;}
        if(row){++row->notifies;row->last=now;row->item=Word(record+0x1C);row->backstage=backstage;
            if(havePos)std::memcpy(row->pos,pos,12);
            for(unsigned i=0;i<n;++i){Agent* a=nullptr;
                for(unsigned k=0;k<row->agentCount;++k)if(row->agents[k].id==seen[i].id)a=row->agents+k;
                if(!a){if(row->agentCount==kAgents)continue;a=row->agents+row->agentCount++;*a={};a->id=seen[i].id;a->species=seen[i].species;}
                if(seen[i].skipped){++a->skipped;continue;}
                if(!a->count++)a->first=now;a->last=now;}}}
    originalNotify(self);
}
bool Prologue(uintptr_t rva,uint32_t seh){
    const uint8_t shape[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};uint8_t wanted[sizeof(shape)],actual[sizeof(shape)]{};
    code_signature::Relocate(wanted,shape,sizeof(shape),3,base,seh);
    return Copy(base+rva,actual,sizeof(actual))&&!std::memcmp(actual,wanted,sizeof(wanted));
}
} // namespace

void SuspiciousItemsInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!Prologue(0x31B770,0xD2A290)){
        AIMP_WARN("suspicious items: retail prologues differ; a thrown item draws the NPCs to where it lies here");return;}
    installed=HookFunction(reinterpret_cast<void*>(base+0x31B770),reinterpret_cast<void*>(&Notify),reinterpret_cast<void**>(&originalNotify));
    AIMP_INFO("suspicious items: NPC_SuspiciousItem notifications (31B770) installed=%d",installed?1:0);
}
std::string SuspiciousItemsJson(){
    Lock l;const auto now=GetTickCount();char b[320];
    _snprintf_s(b,sizeof(b),_TRUNCATE,"{\"installed\":%s,\"notifies\":%u,\"rows\":[",installed?"true":"false",notifies);
    std::string o=b;bool first=true;
    for(const auto& r:rows){if(!r.object)continue;
        _snprintf_s(b,sizeof(b),_TRUNCATE,"%s{\"serial\":%u,\"item\":%u,\"role\":\"%s\",\"pos\":[%.3f,%.3f,%.3f],\"backstage\":%s,\"notifies\":%u,\"startAgeMs\":%u,\"lastAgeMs\":%d,\"agents\":[",
            first?"":",",r.serial,r.item,r.role,r.pos[0],r.pos[1],r.pos[2],r.backstage?"true":"false",r.notifies,now-r.started,r.notifies?int(now-r.last):-1);
        o+=b;first=false;
        for(unsigned i=0;i<r.agentCount;++i){const auto& a=r.agents[i];
            _snprintf_s(b,sizeof(b),_TRUNCATE,"%s{\"id\":%u,\"species\":%u,\"sent\":%u,\"skippedInVent\":%u,\"firstAgeMs\":%d,\"lastAgeMs\":%d}",
                i?",":"",a.id,a.species,a.count,a.skipped,a.count?int(now-a.first):-1,a.count?int(now-a.last):-1);o+=b;}
        o+="]}";}
    return o+"]}";
}
} // namespace aimp
