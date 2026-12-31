#include "game/world_activity.h"
#include "game/full_player_equipment.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
uintptr_t image=0;bool attempted=false,installed=false;
std::atomic<bool> hostActive{false};
SRWLOCK mutex=SRWLOCK_INIT;
WorldActivityCounts counts;

bool Copy(uintptr_t at,void* out,size_t bytes){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),bytes);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;if(at&&at<=0xfffffffbULL)Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Enabled(){return Config::Get().ownershipActivityCopy;}

// ZoneManager layout (54C510 / 5456C0 / 545660 / 543AA0):
//   +0  handle of the default zone (handle+C -> zone data)
//   +18 zone array (array+8 count, +C handles); handle+4 refcount, handle+C data:
//       data+0 priority, +4 viewpoint mask, +8 flags (bit0 load complete, bit1 requested loaded,
//       bit2 suspended, bit4 forced 80, bit5 always loaded, bit6 suspend_on_unload, bit7 forced 70), +C id
//   +34 viewpoint entries (array+8 count, +C data; 12 bytes: index, frame, zone id)
uintptr_t Manager(){return image?Word(image+0x134F860):0;}
uint32_t DefaultZone(uintptr_t mgr){const auto h=Word(mgr);return h?Word(Word(h+0xC)+0xC):0;}
bool ZoneActive(uint32_t flags){return (flags&2)&&!(flags&4);}
WorldActivityZone Zone(uintptr_t mgr,uint32_t id){
    WorldActivityZone z;z.id=id;if(!mgr||!id||id==0xFFFFFFFFu)return z;
    const auto array=Word(mgr+0x18);const auto n=array?Word(array+8):0,data=array?Word(array+0xC):0;
    for(uint32_t i=0;data&&i<n&&i<4096;++i){
        const auto d=Word(Word(data+i*4)+0xC);if(!d||Word(d+0xC)!=id)continue;
        z.known=true;z.priority=int32_t(Word(d));z.mask=Word(d+4);z.flags=Word(d+8);z.active=ZoneActive(z.flags);break;
    }
    return z;
}

// 5456C0: thiscall (mgr, index, zone id), RET 8. Adds or refreshes the entry {index&1F, frame, zone}.
using ViewpointFn=void(__thiscall*)(void*,uint32_t,uint32_t);ViewpointFn viewpoint=nullptr;
using UpdateFn=void(__thiscall*)(void*);UpdateFn updateOriginal=nullptr;

uint32_t CopyZone(uintptr_t& body,uintptr_t& local){
    body=local=0;FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false))return 0;
    body=c.body;local=c.local;return Word(c.body+0x1B0);
}

void __fastcall ZoneUpdate(void* self,void*){
    const auto mgr=reinterpret_cast<uintptr_t>(self);
    const bool host=hostActive.load(std::memory_order_acquire),enabled=Enabled();
    uintptr_t body=0,local=0;uint32_t zone=0;bool pushed=false,unknown=false,isDefault=false;
    if(host&&mgr&&Word(mgr+0x18)){
        zone=CopyZone(body,local);
        if(body&&enabled){
            const auto z=Zone(mgr,zone);
            if(!z.known)unknown=true;
            else if(zone==DefaultZone(mgr))isDefault=true;   // the global zone: no streaming centre (8021E0 skips it too)
            else{viewpoint(self,0,zone);pushed=true;}
        }
    }
    updateOriginal(self);
    if(!host)return;
    WorldActivityZone copyZone,localZone;uint32_t zones=0,active=0,suspended=0;
    if(mgr){
        if(body)copyZone=Zone(mgr,zone);
        if(local)localZone=Zone(mgr,Word(local+0x1B0));
        const auto array=Word(mgr+0x18);zones=array?Word(array+8):0;const auto data=array?Word(array+0xC):0;
        for(uint32_t i=0;data&&i<zones&&i<4096;++i){const auto f=Word(Word(Word(data+i*4)+0xC)+8);if(ZoneActive(f))++active;if(f&4)++suspended;}
    }
    AcquireSRWLockExclusive(&mutex);
    ++counts.updates;if(pushed)++counts.pushes;
    if(!body)++counts.noCopy;
    else{if(unknown)++counts.unknownZone;if(isDefault)++counts.defaultZone;if(copyZone.active)++counts.copyActive;else ++counts.copyInactive;}
    counts.zones=zones;counts.activeZones=active;counts.suspendedZones=suspended;counts.copy=copyZone;counts.local=localZone;
    ReleaseSRWLockExclusive(&mutex);
}
}

void WorldActivityInstall(){
    if(attempted)return;attempted=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto match=[](uintptr_t rva,const char* bytes,size_t n){uint8_t actual[16]{};return Copy(image+rva,actual,n)&&!std::memcmp(actual,bytes,n);};
    // 3835F4 mov ecx,[174F860]; 3835FF call 54C510 (the ZoneManager update's only caller).
    // 54C510 push ebp; mov ebp,esp; push -1; push 11392F8. 5456C0 push ebp; mov ebp,esp; push -1; push 11389B8;
    // its frame source [174EF40]+88 and RET 8 at 545805. 34CDA0 is the render POV pass's call (viewpoint index byte +34A).
    if(!match(0x3835F4,"\x8B\x0D",2)||Word(image+0x3835F6)!=image+0x134F860||!match(0x3835FF,"\xE8",1)||
       Word(image+0x383600)!=uint32_t(0x54C510-0x383604)||!match(0x54C510,"\x55\x8B\xEC\x6A\xFF\x68",6)||Word(image+0x54C516)!=image+0xD392F8||
       !match(0x5456C0,"\x55\x8B\xEC\x6A\xFF\x68",6)||Word(image+0x5456C6)!=image+0xD389B8||!match(0x545805,"\xC2\x08\x00",3)||
       !match(0x34CDA0,"\x8B\x0D",2)||Word(image+0x34CDA2)!=image+0x134F860||!match(0x34CDA7,"\xE8",1)||Word(image+0x34CDA8)!=uint32_t(0x5456C0-0x34CDAC)){
        AIMP_WARN("world activity: ZoneManager sites do not match this AI.exe; the copy is no activity centre");return;}
    viewpoint=reinterpret_cast<ViewpointFn>(image+0x5456C0);
    installed=HookFunction(reinterpret_cast<void*>(image+0x54C510),reinterpret_cast<void*>(&ZoneUpdate),reinterpret_cast<void**>(&updateOriginal));
    AIMP_INFO("world activity: ZoneManager update (54C510) hook installed=%d",installed?1:0);
}

void WorldActivityTick(uint64_t authority,bool gameplay){
    const auto self=SteamTransport::Get().SelfSteamId();
    hostActive.store(installed&&gameplay&&authority&&self&&authority==self,std::memory_order_release);
}

void WorldActivityReset(){
    hostActive.store(false,std::memory_order_release);
    AcquireSRWLockExclusive(&mutex);counts={};ReleaseSRWLockExclusive(&mutex);
}

WorldActivityCounts WorldActivityRead(){
    AcquireSRWLockShared(&mutex);auto out=counts;ReleaseSRWLockShared(&mutex);
    out.installed=installed;out.enabled=Enabled();out.host=hostActive.load(std::memory_order_acquire);return out;
}

std::string WorldActivityJson(){
    const auto c=WorldActivityRead();
    auto zone=[](const WorldActivityZone& z){char b[160];
        _snprintf_s(b,sizeof(b),_TRUNCATE,"{\"id\":\"%08X\",\"known\":%s,\"priority\":%d,\"mask\":%u,\"flags\":\"%X\",\"active\":%s}",
            z.id,z.known?"true":"false",z.priority,z.mask,z.flags,z.active?"true":"false");return std::string(b);};
    char head[512];
    _snprintf_s(head,sizeof(head),_TRUNCATE,"{\"installed\":%s,\"enabled\":%s,\"host\":%s,\"updates\":%u,\"pushes\":%u,\"noCopy\":%u,\"unknownZone\":%u,"
        "\"defaultZone\":%u,\"zones\":%u,\"activeZones\":%u,\"suspendedZones\":%u,\"copyActive\":%u,\"copyInactive\":%u,",
        c.installed?"true":"false",c.enabled?"true":"false",c.host?"true":"false",c.updates,c.pushes,c.noCopy,c.unknownZone,c.defaultZone,
        c.zones,c.activeZones,c.suspendedZones,c.copyActive,c.copyInactive);
    std::string out=head;out+="\"local\":"+zone(c.local)+",\"copy\":"+zone(c.copy);
    // Census of the character table (18 slots): each body's own zone (body+1B0) and whether it is live.
    std::string bodies;const auto mgr=installed?Manager():0;
    if(mgr){
        FullPlayerNativeContext ctx;const bool have=FullPlayerCopyContext(ctx,false);
        float lroot[3]{},croot[3]{};const bool lv=have&&Copy(ctx.local+0x70,lroot,12),cv=have&&Copy(ctx.body+0x70,croot,12);
        for(unsigned i=0;i<18;++i){
            const auto b=Word(image+0x1307A48+i*0xB0);if(!b||Word(b)!=image+0xEF5D80)continue;
            float root[3]{};if(!Copy(b+0x70,root,12))continue;
            auto dist=[&](bool valid,const float* o){if(!valid)return -1.f;float n=0;for(int k=0;k<3;++k){const float d=root[k]-o[k];n+=d*d;}return std::sqrt(n);};
            const auto profile=Word(b+0x64);const auto z=Zone(mgr,Word(b+0x1B0));
            char row[256];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"id\":%u,\"kind\":%u,\"who\":\"%s\",\"zone\":\"%08X\",\"active\":%s,\"priority\":%d,\"inView\":%u,\"dLocal\":%.1f,\"dCopy\":%.1f}",
                bodies.empty()?"":",",Word(b+0x50),profile?Word(profile+4):0u,have&&b==ctx.local?"local":have&&b==ctx.body?"copy":"npc",
                z.id,z.active?"true":"false",z.priority,Byte(b+0x1B4),dist(lv,lroot),dist(cv,croot));
            bodies+=row;
        }
    }
    out+=",\"bodies\":["+bodies+"]}";
    return out;
}
}
