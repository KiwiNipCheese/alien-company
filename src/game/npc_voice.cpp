#include "game/npc_voice.h"
#include "game/npc_notice.h"
#include "game/npc_position_native.h"
#include "game/npc_replica_native.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "net/npc_voice_wire.h"
#include "net/transport.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include "core/twin.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
using namespace npc_voice_wire;
uintptr_t base=0;bool attempted=false,vocalInstalled=false,barkInstalled=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool PutByte(uintptr_t at,uint8_t v){__try{*reinterpret_cast<volatile uint8_t*>(at)=v;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}

// 384230: thiscall(sound component body+11A0, type) RET 4; component+0 is the body.
using VocalFn=void(__thiscall*)(void*,uint32_t);VocalFn vocalOriginal=nullptr;
// 2DF220: thiscall(squad dialogue manager, speaker, event, unused) RET C.
using BarkFn=void(__thiscall*)(void*,uintptr_t,int32_t,uint32_t);BarkFn barkOriginal=nullptr;
// 2CAAB0: stdcall(speaker, event) RET 8, the speaker gate 2DF220 applies.
using SpeakerGateFn=bool(__stdcall*)(uintptr_t,int32_t);SpeakerGateFn speakerGate=nullptr;
// 0A3D0: thiscall(target selection speaker+34A8) -> selected target body or 0.
using SelectedFn=uintptr_t(__thiscall*)(void*);SelectedFn selectedTarget=nullptr;
// 530640: thiscall(CATHODE manager, monitor ref, data, type, size, data, double delay) RET 1C.
using PostFn=void(__thiscall*)(void*,const void*,const void*,uint32_t,uint32_t,const void*,double);PostFn post=nullptr;
struct BarkMessage {uint32_t pair[2];int32_t event;uint8_t several,pad[3];int32_t targetKind;};
static_assert(sizeof(BarkMessage)==0x14);

// The body's NPC identity: Character vtable, profile kind, player flag spec+1C
// and the engine's own authority byte spec+1F.
struct Who {bool npc=false,owned=false;uint32_t kind=99,leaf=0,parent=0;};
Who Identify(uintptr_t body){
    Who w;if(!body||Word(body)!=base+0xEF5D80)return w;
    const auto profile=Word(body+0x64);if(!profile)return w;
    uint8_t flags[4]{};if(!Copy(profile+0x1C,flags,4)||flags[0])return w;   // a player body is never a speaker here
    w.kind=Word(profile+4);w.leaf=Word(body+0x54);w.parent=Word(body+0x58);
    w.npc=w.leaf&&w.parent&&npc_kind::Generic(w.kind);w.owned=flags[3]!=0;return w;
}

struct Queued {Event e;uint32_t at=0;};
struct Stats {uint32_t captured=0,sent=0,received=0,accepted=0,applied=0,refused=0,expired=0,fenced=0,toCopy=0,appliedToCopy=0;uint32_t byValue[MaxBark+1]{},appliedByValue[MaxBark+1]{};};
struct Relay {
    const char* role="off";bool hostArmed=false,clientArmed=false;
    uint64_t stream=0,authority=0;uint32_t sequence=0;
    Queued out[32];unsigned outCount=0;Queued in[24];unsigned inCount=0;
    Receiver receiver;
    Stats stats[unsigned(Kind::Count)];
    uint32_t sendFailed=0,overflow=0,rejected=0,duplicate=0,rateLimited=0,queueFull=0,lastDelayMs=0,maxDelayMs=0,lastHeldMs=0;
    // Host census of 2DF220: every call, the ones its own gates refused, NPC
    // speakers, and whether `this` is the speaker's squad manager the client
    // resolves ([[speaker+34F8]+98]).
    uint32_t barkCalls=0,barkGated=0,barkNotNpc=0,managerMatch=0,managerMismatch=0,vocalCalls=0;
    uint32_t gatedRange=0,gatedDirector=0,gatedSpeaker=0,gatedByValue[MaxBark+1]{},dialogueForced=0;
    uint32_t lastMonitors=0;
    const char* lastRefusal="none";
} relay;
thread_local bool applying=false;

uintptr_t LocalPlayer(){return npc_position_native::NativePlayer(base,Read);}
uintptr_t CopyBody(){FullPlayerNativeContext c;return FullPlayerCopyContext(c,false)&&c.generation==CharacterSpawnGeneration()?c.body:0;}
void Enqueue(Event e){
    Lock l;if(!relay.hostArmed)return;
    auto& s=relay.stats[unsigned(e.kind)];++s.captured;if(e.value<=MaxBark)++s.byValue[e.value];if(e.target==Target::ClientPlayer)++s.toCopy;
    if(relay.outCount>=std::size(relay.out)){std::memmove(relay.out,relay.out+1,sizeof(Queued)*(std::size(relay.out)-1));--relay.outCount;++relay.overflow;}
    relay.out[relay.outCount++]={e,e.sourceMs};
}
bool GateCall(uintptr_t speaker,int32_t event){__try{return speakerGate(speaker,event);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uintptr_t SelectedCall(uintptr_t selection){__try{return selectedTarget(reinterpret_cast<void*>(selection));}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}}
bool Fence(uintptr_t body,Kind kind){
    const auto w=Identify(body);if(!w.npc||w.owned)return false;
    Lock l;if(!relay.clientArmed)return false;++relay.stats[unsigned(kind)].fenced;return true;
}

void __fastcall Vocal(void* component,void*,uint32_t type){
    const auto body=Word(reinterpret_cast<uintptr_t>(component));
    if(!applying){
        {Lock l;++relay.vocalCalls;}
        if(Fence(body,Kind::Vocal))return;   // the host is the replica's only voice
        const auto w=Identify(body);
        if(w.npc&&w.owned&&w.kind==1&&type<=MaxVocal){Event e;e.kind=Kind::Vocal;e.value=uint8_t(type);e.leaf=w.leaf;e.parent=w.parent;e.sourceMs=GetTickCount();Enqueue(e);}
    }
    vocalOriginal(component,type);
}
void __fastcall Bark(void* manager,void*,uintptr_t speaker,int32_t event,uint32_t unused){
    if(applying){barkOriginal(manager,speaker,event,unused);return;}
    if(Fence(speaker,Kind::Bark))return;
    // 2DF220's own gates, evaluated as it does before its monitor loop.
    bool passes=event>=0&&event<=int32_t(MaxBark);int gate=passes?0:1;
    if(passes){const auto world=Word(base+0x12F0C88),director=world?Word(world+0x5C):0;if(director&&!Byte(director)&&event!=0x21){passes=false;gate=2;}}
    if(passes){passes=GateCall(speaker,event);if(!passes)gate=3;}
    Event e;bool capture=false;
    if(passes){
        const auto w=Identify(speaker);
        if(w.npc&&w.owned){
            capture=true;e.kind=Kind::Bark;e.value=uint8_t(event);e.leaf=w.leaf;e.parent=w.parent;e.sourceMs=GetTickCount();
            e.several=Word(Word(reinterpret_cast<uintptr_t>(manager))+0x20)>1;
            const auto selection=Word(speaker+0x34A8);uintptr_t target=0;
            if(selection)target=SelectedCall(selection);
            const auto profile=target?Word(target+0x64):0;
            if(profile){e.targetKind=int32_t(Word(profile+4));
                e.target=target==LocalPlayer()?Target::HostPlayer:target==CopyBody()?Target::ClientPlayer:Target::Npc;
                if(e.targetKind<0||e.targetKind>=32){e.targetKind=-1;e.target=Target::None;}}
        }
        Lock l;++relay.barkCalls;if(!capture)++relay.barkNotNpc;
        if(Word(Word(speaker+0x34F8)+0x98)==reinterpret_cast<uintptr_t>(manager))++relay.managerMatch;else ++relay.managerMismatch;
    }else{Lock l;++relay.barkCalls;++relay.barkGated;if(gate==1)++relay.gatedRange;else if(gate==2)++relay.gatedDirector;else ++relay.gatedSpeaker;
        if(event>=0&&event<=int32_t(MaxBark))++relay.gatedByValue[event];}
    barkOriginal(manager,speaker,event,unused);
    if(capture)Enqueue(e);
}

// The client's replica of a host speaker: the registry body of that script
// pair, an NPC held passive (spec+1F = 0).
uintptr_t Replica(const Event& e,const char*& refusal){
    for(unsigned i=0;i<18;++i){const auto body=Word(base+0x1307A48+i*0xB0);if(!body)continue;
        const auto w=Identify(body);if(!w.npc||w.leaf!=e.leaf||w.parent!=e.parent)continue;
        if(w.owned){refusal="speaker_owned_locally";return 0;}
        if(e.kind==Kind::Vocal&&w.kind!=1){refusal="vocal_speaker_not_alien";return 0;}
        return body;}
    refusal="no_replica_of_pair";return 0;
}
const char* ApplyVocal(uintptr_t body,const Event& e){
    if(Word(body+0x11A0)!=body)return "sound_component_mismatch";
    bool ok=true;applying=true;__try{vocalOriginal(reinterpret_cast<void*>(body+0x11A0),e.value);}__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}applying=false;
    return ok?nullptr:"vocal_exception";
}
const char* ApplyBark(uintptr_t body,const Event& e,uint32_t& monitors){
    monitors=0;const auto squad=Word(body+0x34F8),manager=squad?Word(squad+0x98):0;
    if(!manager)return "no_squad_dialogue_manager";
    const auto list=Word(manager+0x354),count=Word(manager+0x358),cathode=Word(base+0x134EF40);
    if(!cathode)return "no_cathode_manager";
    if(!list||!count)return "no_dialogue_monitors";
    if(count>64)return "dialogue_monitor_list_invalid";
    BarkMessage m{};m.pair[0]=Word(body+0x54);m.pair[1]=Word(body+0x58);m.event=e.value;m.several=e.several?1:0;m.targetKind=e.targetKind;
    double now=0;if(Copy(base+0x12410A8,&now,8)&&std::isfinite(now)){const float t=float(now);__try{std::memcpy(reinterpret_cast<void*>(manager+4),&t,4);}__except(EXCEPTION_EXECUTE_HANDLER){}}
    bool ok=true;applying=true;
    __try{for(uint32_t i=0;i<count;++i){post(reinterpret_cast<void*>(cathode),reinterpret_cast<const void*>(list+i*8),&m,6,0x14,&m,0.0);++monitors;}}
    __except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    applying=false;return ok?nullptr:"dialogue_post_exception";
}
bool Match(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t actual[32]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,bytes,n);}
}

void NpcVoiceInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 384230: push ebp; mov ebp,esp; and esp,-10; sub esp,F4; push ebx; push esi; mov esi,ecx;
    // mov eax,[esi]; mov ecx,[eax+64]; cmp dword [ecx+4],1 ... ret 4 at 384364.
    static const uint8_t vocal[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x81,0xEC,0xF4,0x00,0x00,0x00,0x53,0x56,0x8B,0xF1};
    static const uint8_t vocalKind[]={0x8B,0x06,0x8B,0x48,0x64,0x83,0x79,0x04,0x01};
    if(Match(0x384230,vocal,sizeof(vocal))&&Match(0x384240,vocalKind,sizeof(vocalKind))&&(Word(base+0x384364)&0xFFFFFF)==0x0004C2u)
        vocalInstalled=HookFunction(reinterpret_cast<void*>(base+0x384230),reinterpret_cast<void*>(&Vocal),reinterpret_cast<void**>(&vocalOriginal));
    // 2DF220: push ebp; mov ebp,esp; and esp,-40; sub esp,34; push ebx; mov ebx,[ebp+C]; push esi; push edi; mov esi,ecx;
    // the speaker gate call to 2CAAB0 at 2DF264, the pair getter 37A2F0 at 2DF28E,
    // the target getter 0A3D0 at 2DF2BF, the monitor post 530640 at 2DF30E, ret C at 2DF32F.
    static const uint8_t bark[]={0x55,0x8B,0xEC,0x83,0xE4,0xC0,0x83,0xEC,0x34,0x53,0x8B,0x5D,0x0C,0x56,0x57,0x8B,0xF1};
    const auto rel=[&](uint32_t call,uint32_t target){return Byte(base+call)==0xE8&&Word(base+call+1)==target-(call+5);};
    static const uint8_t gate[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8D,0x8F,0x20,0x03,0x00,0x00};
    static const uint8_t selected[]={0x56,0x57,0x8B,0xF9,0x8B,0x77,0x10};
    if(Match(0x2DF220,bark,sizeof(bark))&&rel(0x2DF264,0x2CAAB0)&&rel(0x2DF28E,0x37A2F0)&&rel(0x2DF2BF,0x0A3D0)&&rel(0x2DF30E,0x530640)&&
       (Word(base+0x2DF32F)&0xFFFFFF)==0x000CC2u&&Match(0x2CAAB0,gate,sizeof(gate))&&Match(0x0A3D0,selected,sizeof(selected))&&
       Word(base+0x2DF2DF)==0x354u&&Word(base+0x2DF2E5)==0x358u&&Word(base+0x2DF308)==base+0x134EF40){
        speakerGate=reinterpret_cast<SpeakerGateFn>(base+0x2CAAB0);selectedTarget=reinterpret_cast<SelectedFn>(base+0x0A3D0);
        post=reinterpret_cast<PostFn>(base+0x530640);
        barkInstalled=HookFunction(reinterpret_cast<void*>(base+0x2DF220),reinterpret_cast<void*>(&Bark),reinterpret_cast<void**>(&barkOriginal));
    }
    AIMP_INFO("npc voice: Alien vocal 384230 hook=%d, squad dialogue 2DF220 hook=%d",vocalInstalled,barkInstalled);
}
void NpcVoiceReset(){
    Lock l;relay.hostArmed=relay.clientArmed=false;relay.role="off";relay.outCount=relay.inCount=0;relay.receiver={};relay.authority=0;
}
void NpcVoiceTick(uint64_t authority,const uint64_t* admitted,unsigned count){
    if(!vocalInstalled&&!barkInstalled)return;
    const auto self=SteamTransport::Get().SelfSteamId();const auto r=FullPlayerRemoteGetSnapshot();
    bool peerAdmitted=false;for(unsigned i=0;i<count;++i)peerAdmitted|=admitted&&admitted[i]&&admitted[i]==r.peerId;
    const bool bound=r.active&&r.bound&&!r.restartRequired&&!r.inputRevoked&&peerAdmitted&&r.generation==CharacterSpawnGeneration();
    Queued send[std::size(relay.out)];unsigned sending=0;uint64_t peer=0;
    {Lock l;
        if(!authority||!self){relay.hostArmed=relay.clientArmed=false;relay.role="off";relay.outCount=relay.inCount=0;return;}
        if(relay.authority!=authority){relay.authority=authority;relay.receiver={};relay.inCount=relay.outCount=0;}
        if(authority!=self){relay.role="client";relay.hostArmed=false;relay.clientArmed=bound&&r.peerId==authority;if(!relay.clientArmed)relay.inCount=0;relay.outCount=0;return;}
        relay.role="host";relay.clientArmed=false;relay.hostArmed=bound;relay.inCount=0;
        if(!bound){relay.outCount=0;return;}
        if(!relay.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);relay.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        const auto now=GetTickCount();peer=r.peerId;
        for(unsigned i=0;i<relay.outCount;++i){auto q=relay.out[i];const auto age=now-q.at;
            if(age>MaxAgeMs){++relay.stats[unsigned(q.e.kind)].expired;continue;}
            q.e.stream=relay.stream;q.e.sequence=++relay.sequence;if(!q.e.sequence)q.e.sequence=++relay.sequence;q.e.ageMs=uint16_t(age);
            send[sending++]=q;}
        relay.outCount=0;
    }
    for(unsigned i=0;i<sending;++i){uint8_t bytes[Bytes];const auto n=Encode(send[i].e,bytes,sizeof(bytes));
        const bool ok=n&&SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable);
        Lock l;if(ok)++relay.stats[unsigned(send[i].e.kind)].sent;else ++relay.sendFailed;}
}
int NpcVoiceRole(){AcquireSRWLockShared(&lock);const int role=relay.hostArmed?1:relay.clientArmed?2:0;ReleaseSRWLockShared(&lock);return role;}
void NpcVoiceNoticeCapture(uint32_t leaf,uint32_t parent,bool begin){
    if(!leaf||!parent)return;
    Event e;e.kind=Kind::Notice;e.value=uint8_t(begin?NoticePhase::Begin:NoticePhase::End);e.target=Target::ClientPlayer;e.targetKind=0;
    e.leaf=leaf;e.parent=parent;e.sourceMs=GetTickCount();Enqueue(e);
}
bool NpcVoiceReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||Get(data,4)!=Magic)return false;
    Event e;const bool decoded=Decode(data,size,e);const auto now=GetTickCount();
    Lock l;
    if(!decoded){++relay.rejected;relay.lastRefusal="malformed";return true;}
    ++relay.stats[unsigned(e.kind)].received;
    if(!relay.clientArmed||sender!=relay.authority){++relay.rejected;relay.lastRefusal="not_client_of_sender";return true;}
    const auto verdict=relay.receiver.Admit(e,now);
    if(verdict==Receiver::Verdict::Duplicate){++relay.duplicate;return true;}
    if(verdict==Receiver::Verdict::RateLimited){++relay.rateLimited;return true;}
    if(relay.inCount>=std::size(relay.in)){++relay.queueFull;return true;}
    relay.in[relay.inCount++]={e,now};++relay.stats[unsigned(e.kind)].accepted;
    return true;
}
// Client: replay due host lines on the replicas, in the 52CE20 frame pass under
// the CATHODE execution section (the monitor post schedules triggers).
void NpcVoiceTriggerPhase(uintptr_t module,void* manager,unsigned mode){
    if((!vocalInstalled&&!barkInstalled)||base!=module||mode==1||mode==2)return;
    // Twin measurement knob ([debug] npc_dynamic_dialogue): the director's switch on.
    // Only once gameplay is admitted (the relay armed), never during a load or the copy's creation.
    bool armed=false;{AcquireSRWLockShared(&lock);armed=relay.hostArmed||relay.clientArmed;ReleaseSRWLockShared(&lock);}
    if(armed&&barkInstalled&&Config::Get().debugNpcDynamicDialogue&&twin::Active()){
        const auto world=Word(base+0x12F0C88),director=world?Word(world+0x5C):0;
        if(director&&!Byte(director)&&PutByte(director,1)){Lock l;++relay.dialogueForced;}
    }
    // Notice looks the host started on replicas follow this client's camera (npc_notice.h).
    {bool client=false;AcquireSRWLockShared(&lock);client=relay.clientArmed;ReleaseSRWLockShared(&lock);NpcNoticeClientFrame(client);}
    Queued due[8];unsigned n=0;
    {uint32_t presented=0;const bool ready=NpcReplicaNativePresentationClock(presented);const auto now=GetTickCount();
        Lock l;if(!relay.clientArmed||!relay.inCount)return;
        unsigned keep=0;
        for(unsigned i=0;i<relay.inCount;++i){const auto& q=relay.in[i];
            if(n<std::size(due)&&Due(q.e.sourceMs,ready,presented,q.at,now)){due[n++]=q;relay.lastHeldMs=now-q.at;}
            else relay.in[keep++]=q;}
        relay.inCount=keep;}
    if(!n)return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    const bool live=Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager);
    for(unsigned i=0;i<n;++i){const auto& e=due[i].e;const char* refusal=live?nullptr:"no_cathode_manager";uint32_t monitors=0;
        const auto body=refusal?0:Replica(e,refusal);
        if(body&&e.kind==Kind::Notice)refusal=NpcNoticeApply(body,e.value==uint8_t(NoticePhase::Begin));
        else if(body){if(e.kind==Kind::Vocal?!vocalInstalled:!barkInstalled)refusal="hook_unavailable";
            else refusal=e.kind==Kind::Vocal?ApplyVocal(body,e):ApplyBark(body,e,monitors);}
        const auto delay=GetTickCount()-due[i].at+e.ageMs;
        Lock l;auto& s=relay.stats[unsigned(e.kind)];
        if(refusal){++s.refused;relay.lastRefusal=refusal;}
        else{++s.applied;if(e.value<=MaxBark)++s.appliedByValue[e.value];if(e.target==Target::ClientPlayer)++s.appliedToCopy;
            relay.lastDelayMs=delay;if(delay>relay.maxDelayMs)relay.maxDelayMs=delay;if(e.kind==Kind::Bark)relay.lastMonitors=monitors;}
    }
    LeaveCriticalSection(section);
}
std::string NpcVoiceJson(){
    std::string out;char row[640];
    Lock l;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"vocalHook\":%s,\"barkHook\":%s,\"role\":\"%s\",\"hostArmed\":%s,\"clientArmed\":%s,\"vocalCalls\":%u,\"barkCalls\":%u,"
        "\"barkGated\":%u,\"barkNotNpc\":%u,\"managerMatch\":%u,\"managerMismatch\":%u,\"sendFailed\":%u,\"overflow\":%u,\"rejected\":%u,\"duplicate\":%u,"
        "\"rateLimited\":%u,\"queueFull\":%u,\"queued\":%u,\"lastDelayMs\":%u,\"maxDelayMs\":%u,\"lastHeldMs\":%u,\"lastMonitors\":%u,\"lastRefusal\":\"%s\"",
        vocalInstalled?"true":"false",barkInstalled?"true":"false",relay.role,relay.hostArmed?"true":"false",relay.clientArmed?"true":"false",
        relay.vocalCalls,relay.barkCalls,relay.barkGated,relay.barkNotNpc,relay.managerMatch,relay.managerMismatch,relay.sendFailed,relay.overflow,
        relay.rejected,relay.duplicate,relay.rateLimited,relay.queueFull,relay.inCount,relay.lastDelayMs,relay.maxDelayMs,relay.lastHeldMs,relay.lastMonitors,relay.lastRefusal);
    out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"gatedRange\":%u,\"gatedDirector\":%u,\"gatedSpeaker\":%u,\"dialogueForced\":%u,\"gatedByValue\":{",
        relay.gatedRange,relay.gatedDirector,relay.gatedSpeaker,relay.dialogueForced);out+=row;
    {bool first=true;for(unsigned v=0;v<=MaxBark;++v)if(relay.gatedByValue[v]){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%u\":%u",first?"":",",v,relay.gatedByValue[v]);out+=row;first=false;}}
    out+="}";
    const char* names[unsigned(Kind::Count)]={"vocal","bark","notice"};
    for(unsigned k=0;k<unsigned(Kind::Count);++k){const auto& s=relay.stats[k];
        _snprintf_s(row,sizeof(row),_TRUNCATE,",\"%s\":{\"captured\":%u,\"sent\":%u,\"expired\":%u,\"received\":%u,\"accepted\":%u,\"applied\":%u,\"refused\":%u,"
            "\"fenced\":%u,\"toCopy\":%u,\"appliedToCopy\":%u,\"byValue\":{",names[k],s.captured,s.sent,s.expired,s.received,s.accepted,s.applied,s.refused,s.fenced,s.toCopy,s.appliedToCopy);
        out+=row;bool first=true;
        for(unsigned v=0;v<=MaxBark;++v)if(s.byValue[v]){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%u\":%u",first?"":",",v,s.byValue[v]);out+=row;first=false;}
        out+="},\"appliedByValue\":{";first=true;
        for(unsigned v=0;v<=MaxBark;++v)if(s.appliedByValue[v]){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%u\":%u",first?"":",",v,s.appliedByValue[v]);out+=row;first=false;}
        out+="}}";
    }
    out+="}";
    return out;
}
}
