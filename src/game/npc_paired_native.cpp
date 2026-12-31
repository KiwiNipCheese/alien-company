#include "game/player_hiding_kill_native.h"
#include "game/second_alien_gate.h"
#include "game/spectate_gate.h"
#include "game/alien_kill.h"
#include "game/holder_swing.h"
#include "game/native_event_relay.h"
#include "game/npc_paired_native.h"
#include "net/npc_paired_window.h"
#include "game/npc_kind.h"
#include "game/npc_paired_descriptor.h"
#include "net/npc_paired_journal.h"
#include "net/npc_paired_leftover.h"
#include "net/npc_paired_given_up.h"
#include "net/grab_shown.h"
#include "game/grab_gate.h"
#include "game/fair_grab.h"
#include "game/native_health_sync.h"
#include "core/crash_record.h"
#include "game/npc_copy_kill.h"
#include "game/npc_attack_pacing.h"
#include "game/npc_unseen_gate.h"
#include "game/npc_stagger_preview.h"
#include "net/frame_window.h"
#include "game/npc_replica_native.h"
#include "game/npc_replica_ai.h"
#include "game/npc_ownership.h"
#include "game/alien_replica_native.h"
#include "game/alien_replica_owner.h"
#include "game/alien_lifecycle_native.h"
#include "game/alien_paired_native.h"
#include "game/character_spawn.h"
#include "game/clone_player_attack.h"
#include "game/clone_struggle.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "core/code_signature.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "core/config.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <sstream>

namespace aimp { namespace {
using Event=npc_paired::Event;
using Phase=npc_paired::Phase;
using Victim=npc_paired::Victim;
constexpr unsigned ActorCount=18,EventCount=8,MashCount=16;
// DispatchMs bounds one mash press; a Begin may wait a few low-fps frames for
// its native phase. Attach/cleanup cover a multi-second engine stall.
constexpr uint32_t DispatchMs=250,BeginDispatchMs=1000,AttachMs=10000,DownAttachMs=3000,CleanupMs=10000;
// A Joe's Begin is asked again for as long as the host goes on naming the grab (it repeats an unanswered state every 100 ms). HeardMs: the grab is
// surely still on; UnheardMs: the host has fallen silent about it.
constexpr uint32_t HeardMs=600,UnheardMs=1500;
// Host: a Joe's grab that has held the friend's copy this long without the friend's game showing it is let go: the way there and back, a resend or two
// and both games' frames. The time begins when the Joe holds the copy (one that comes out of a swing takes up to 2 s to be held, in both games:
// joe_fight_client_far); one that never does is given up after UnheldMs.
uint32_t UnseenMs(){
    return 700+(std::min)(frame_window::NetRttMs(),600u)+(std::min)(frame_window::LocalFrameMs(),400u)+(std::min)(frame_window::PeerFrameMs(),400u);
}
constexpr uint32_t UnheldMs=4000;
uint32_t FramesMs(){return (std::min)(frame_window::LocalFrameMs(),400u)+(std::min)(frame_window::PeerFrameMs(),400u);}
constexpr uint32_t QuickBreakMs=150;   // then the break of such a grab (1.2 s, seen by nobody) is cut short on both
// The end of a grab on a replica: the attacker leaves its grab action within a frame of the dispatch, and the break that follows
// lasts 3-4 s. An attacker still in its grab after EndRetryMs never took the message (the
// client's player stayed held 12 s after the host had let it go): it is told again, then interrupted.
constexpr uint32_t AlienEndMs=3000,DownEndMs=1000,AlienIdleMs=400;   // DownEndMs: its victim is down
constexpr uint32_t EndRetryMs=1500;constexpr uint8_t EndRetries=2;
// A lethal host HP for the grabbed local player waits at most this long after
// the replica's begin for its victim attach (NpcPairedNativeVictimBeginPending).
constexpr uint32_t VictimDeathHoldMs=1500;
uintptr_t base=0;
SRWLOCK pairLock=SRWLOCK_INIT;
std::atomic<int> forgets{0};   // twin only (NpcPairedNativeForget)
std::atomic<uint32_t> endsRefusedOn{0};constexpr uint32_t TwinStandMs=17000;   // twin only (9, 10): the thread on which nothing ends a grab that is left
std::atomic<uint64_t> lateFor{0}; // twin only (8): the encounter whose animation word is kept back
uint64_t nextRevision=0;
bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t value=0;Read(at,&value);return value;}
// Milliseconds from `at` to `now`, 0 when `at` is later. A phase reads its clock
// once, then Begin/Break/cancel stamp startedAt/cleanupAt with a later tick: the
// unsigned difference wrapped to ~49 days and failed the encounter in the same
// phase that began it (replica row "native_victim_attach_timeout" 1 ms after
// "replica begin dispatched").
uint32_t Since(uint32_t now,uint32_t at){const auto d=int32_t(now-at);return d>0?uint32_t(d):0u;}
uint8_t Byte(uintptr_t at){uint8_t value=0;Copy(at,&value,1);return value;}
bool Same(const NpcPositionActor& a,const NpcPositionActor& b){
    return a.id==b.id&&a.body==b.body&&a.entry==b.entry&&a.physical==b.physical&&a.generation==b.generation&&
        npc_position_native::SamePath(a.path,b.path);
}
struct Pin {
    NpcPositionActor actor;
    uint32_t kind=2,leaf=0,parent=0,link=0,profile=0,executor=0,wrapper=0;
    AlienReplicaOwnerBinding alien;
    // Pinned by the legacy Alien channel (NpcPairedNativeObserveAlien, [net]
    // alien_legacy_channel): its immutable source journal, its replica owner and
    // its own fault queue. A generic-roster row (every kind, the Alien included) uses the latest-state source the NPC channel transports.
    bool legacyAlien=false;
};
// The generic NPC channel's rows: a Joe, or the generic-path Alien.
bool GenericRow(const Pin& p){return !p.legacyAlien;}
// An Android, the heavy one included: one attack table, one set of actions (npc_paired_descriptor.h).
constexpr bool JoeKind(uint32_t kind){return npc_paired_descriptor::Android(kind);}
bool Joe(const Pin& p){return JoeKind(p.kind);}
// Event::kindMask: what the attack node hands to 2DC310: the Alien 5 (any), a Joe the kind of the attack itself, 1 the grapple or 4 the floor Joe's.
bool AttackKind(const Pin& p,uint32_t kind){return p.kind==1?kind==5:npc_paired_descriptor::Holds(kind);}
// An Alien row whose replica is the generic passive replica (npc_replica_native).
bool GenericAlien(const Pin& p){return p.kind==1&&!p.legacyAlien;}
struct Player {
    uintptr_t body=0,local=0,link=0;
    uint32_t id=0,generation=0,pair[2]{};
    bool remote=false;
};
struct Pair {
    Player victim;
    uintptr_t attackerAction=0,victimAction=0,descriptor=0,selector=0;
    uint8_t attackerSerial=0,victimSerial=0;
    uint32_t startedAt=0,attachedAt=0,cleanupAt=0,victimDeadAt=0;uint64_t actionRevision=0;
    // Replica attacker's native type5 activity request handle (see ActivityAcquire).
    uint32_t activityRequest=0,activityControl=0;
    bool started=false,attached=false,cleanupSent=false,held=false,failed=false,finished=false,nativeCompleted=false,nativeCancelled=false;
    // The local native enter refused this victim; the host outcome stands without a local pair.
    bool presentationRefused=false;
    // [net] death_rejoin: the Alien's grab of a dead copy was interrupted (VT34).
    bool deadCopyInterrupted=false;
    // [net] spectate: when this host released the grab of a player that went down in it, then interrupted it.
    uint32_t downReleasedAt=0;bool downInterrupted=false;
    uint32_t endToldAt=0;uint8_t endTold=0;bool endInterrupted=false;   // replica: the end, told again (EndRetryMs)
    bool freed=false;                                                   // the copy it held has its input again, the Joe still recovers (npc_paired_leftover.h Freed)
    uint32_t cutAt=0,leftAt=0;unsigned leftIdles=0,leftForced=0;                             // cut short because everything here is being left (npc_paired_leftover.h Leaves)
    bool quick=false;                                                   // a grab that is none: the friend does not see it, or the host's held nobody (QuickBreakMs)
};
struct Pending {Event event;uint32_t receivedAt=0;};
struct Mash {uint32_t revision=0,receivedAt=0;};
struct Row {
    bool allocated=false,host=false,seen=false,closing=false,busy=false,faulted=false;
    bool leaves=false;                             // NpcPairedNativeClear: the session or the world is being left
    uint32_t observedAt=0,closeAt=0,lostAt=0;      // lostAt: host: its own grab went on in a way it cannot follow
    Pin pin;Pair pair;
    npc_position::Epoch epoch;
    Event source,applied;
    // Generic host rows: the latest open state of the current action (npc_paired_journal.h).
    npc_paired_journal::Journal journal;
    uint32_t sourceSequence=0,lastReceivedSequence=0;
    uint32_t heardAt=0;                // friend: the host last said that the encounter goes on
    uint64_t shown=0;                  // host: the encounter the friend's game has answered for
    npc_paired::Window window;         // friend: the encounter in which the host's Joe strangles
    Pending events[EventCount];unsigned eventHead=0,eventCount=0;
    Mash incoming[MashCount],outgoing[MashCount];unsigned incomingHead=0,incomingCount=0,outgoingHead=0,outgoingCount=0;
    uint32_t mashNext=0,mashReceived=0,mashApplied=0,mashAcked=0,lastInputTick=0,mashDispatched=0;
    uint32_t received=0,dispatched=0,attached=0,ended=0,rejected=0,expired=0,cleanupDispatched=0,refused=0,superseded=0;
    const char* reason="unbound";
    const char* refusalLogged=nullptr; // last refusal written to aimp.log (diagnostic)
    const char* failureLogged=nullptr; // last failure reason written to aimp.log (diagnostic)
};
Row rows[ActorCount];
// Grabs the peer could not show (host) and encounters this machine gave up (friend): net/npc_paired_given_up.h. Under pairLock.
npc_paired::GivenUp givenUp;npc_paired::Refused refused;
// One life of a body: a Joe that is made again can stand at the same address with the same action address.
uint32_t Life(const NpcPositionActor& a){return a.generation*0x10000u+(a.id&0xffffu);}
std::atomic<uint32_t> spentEnded{0},silentEnded{0};
// [net] grab_counts_when_shown (net/grab_shown.h): what has become of the deadly outcomes of grabs of the friend. `outcomes` under pairLock.
grab_shown::Ledger outcomes;npc_paired::Leftover friendLeft;std::atomic<uint32_t> unseenAt{0};      // the last time the Alien let go of the friend (LetGoUnseen)
std::atomic<uint32_t> outcomesKept{0},outcomesFallen{0},outcomesVoid{0},outcomeWaitedMs{0},aliensLetGo{0};
bool CountsWhenShown(){return Config::Get().grabCountsWhenShown;}
bool ShownToFriend(const Row& r){return r.pair.actionRevision&&r.shown==r.pair.actionRevision;}
std::atomic<uint32_t> letGo{0},reactionsHeld{0},activitiesEnded{0},windowsOpened{0};
// Replicas the host's Joe grabs with now. Each phase of the actor renews its entry; an old one means nothing.
struct Grabbing {std::atomic<uintptr_t> body{0};std::atomic<uint32_t> at{0};} grabbing[ActorCount];
void SetGrabbing(uintptr_t body,bool on){
    Grabbing* free=nullptr;
    for(auto& g:grabbing){const auto b=g.body.load();if(b==body){if(on)g.at=GetTickCount();else g.body=0;return;}if(!free&&(!b||GetTickCount()-g.at.load()>2000))free=&g;}
    if(on&&free){free->at=GetTickCount();free->body=body;}
}
bool IsGrabbing(uintptr_t body){for(const auto& g:grabbing)if(body&&g.body.load(std::memory_order_relaxed)==body)return GetTickCount()-g.at.load(std::memory_order_relaxed)<500;return false;}
// The friend's replicas and their staggers (npc_stagger_preview.h). Written each phase of the actor; the reaction of a blow asks it a little later in the
// same update (3220B0 -> 2D95B0 -> 378940).
struct Stagger {uintptr_t body=0;uint32_t life=0,at=0;npc_stagger::Preview preview;npc_stagger::Host host;} staggers[ActorCount];
SRWLOCK staggerLock=SRWLOCK_INIT;std::atomic<uint32_t> staggersEnded{0};
Stagger* StaggerOf(uintptr_t body,uint32_t now){for(auto& s:staggers)if(body&&s.body==body&&now-s.at<500)return &s;return nullptr;}
// 378940 (thiscall reaction, body; ret 4): a struck body's full-body reaction. It cancels the current action and builds the stagger EAE3F8. On the friend's
// machine its own blow does that to a replica whose grab the host has already decided: the grab was gone 31 to 188 ms after its Begin, before it held
// anybody (six of six). The host's Joe decides whether a blow ends a grab; its End says so.
using ReactFn=void(__thiscall*)(void*,uintptr_t);
ReactFn originalReact=nullptr;
void __fastcall React(void* reaction,void*,uintptr_t body){
    bool allowed=!IsGrabbing(body);
    if(allowed){const auto now=GetTickCount();AcquireSRWLockExclusive(&staggerLock);if(auto* s=StaggerOf(body,now))allowed=s->preview.Allow(s->host,now);ReleaseSRWLockExclusive(&staggerLock);}
    if(!allowed){++reactionsHeld;return;}
    originalReact(reaction,body);
}
// Independent of receiver/cleanup rows: native retirement may remove those
// rows before the network poll. Only actual source phase changes enter here.
struct SourceRecord {
    NpcPositionActor actor;Player victim;Event current,events[16];unsigned count=0,terminalDepth=0;
    bool failed=false,lost=false;
};
SourceRecord sources[8];bool sourceOverflow=false;
struct TerminalPin {
    uint64_t token=0,revision=0;NpcPositionActor actor;Player victim;
    uintptr_t action=0;uint8_t serial=0;bool attacker=false,host=false;
};
TerminalPin terminals[16];uint64_t nextTerminal=0;
Player pendingRelease[ActorCount];unsigned releaseCount=0;
// legacy: the legacy Alien channel's queue (TakeFaultAlien); every other row's
// fault is consumed by the generic NPC channel (TakeFault), which owns it.
struct FaultRecord {Event event;bool legacy=false;};
FaultRecord faults[ActorCount];unsigned faultHead=0,faultCount=0;
struct Selection {bool active=false,used=false;uintptr_t selector=0,victim=0,descriptor=0;uint32_t index=0,kind=2,attack=1;};
thread_local Selection selection;
// Every native dispatch and every revocation uses this same order. No native
// call holds pairLock, including callbacks from the original break dispatcher.
struct CathodeGuard {
    CRITICAL_SECTION* section=nullptr;
    CathodeGuard(){
        if(!base)return;
        const auto manager=Word(base+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
        EnterCriticalSection(candidate);
        if(Word(base+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}
        section=candidate;
    }
    ~CathodeGuard(){if(section)LeaveCriticalSection(section);}
};

bool Exact(const Pin& p){
    const auto& a=p.actor;
    if(!base||!a.body||!a.id||a.generation!=CharacterSpawnGeneration()||
       Word(a.body)!=base+0xEF5D80||Word(a.body+0x50)!=a.id||Word(a.body+0x54)!=p.leaf||
       Word(a.body+0x58)!=p.parent||Word(a.body+0x7C8)!=p.link||Word(a.body+0x64)!=p.profile||
       (p.kind!=1&&!Joe(p))||Word(p.profile+4)!=p.kind||Word(a.entry)!=a.body||Word(a.entry+12)!=p.wrapper||
       Word(p.wrapper+16)!=a.physical||Word(a.physical)!=base+0x1013974||
       Word(a.body+0x34D8)!=p.executor||Word(p.executor)!=base+0xEEDF24||
       Word(p.executor+12)!=a.body||Word(p.executor+16)!=a.id)return false;
    unsigned bodies=0,ids=0;
    for(unsigned i=0;i<ActorCount;++i){const auto body=Word(base+0x1307A48+i*0xB0);
        bodies+=body==a.body;if(body)ids+=Word(body+0x50)==a.id;}
    return bodies==1&&ids==1&&(!p.alien.authority||AlienReplicaOwnerIdentity(p.alien,true));
}
bool PinActor(const NpcPositionActor& a,Pin& p){
    NpcPositionActor verified;
    if(!npc_position_native::CaptureGeneric(base,a.entry,a.generation,Read,verified)||!Same(a,verified))return false;
    p.actor=verified;p.kind=verified.kind;p.leaf=Word(a.body+0x54);p.parent=Word(a.body+0x58);p.link=Word(a.body+0x7C8);
    p.profile=Word(a.body+0x64);p.executor=Word(a.body+0x34D8);p.wrapper=Word(a.entry+12);
    return Exact(p);
}
bool PinAlien(const NpcPositionActor& a,const NpcPositionActor& verified,const AlienReplicaOwnerBinding* binding,Pin& p){
    if(!Same(a,verified))return false;p.kind=1;p.actor=verified;p.legacyAlien=true;
    if(binding)p.alien=*binding;
    p.leaf=Word(a.body+0x54);p.parent=Word(a.body+0x58);p.link=Word(a.body+0x7C8);
    p.profile=Word(a.body+0x64);p.executor=Word(a.body+0x34D8);p.wrapper=Word(a.entry+12);return Exact(p);
}
bool ExactPlayer(const Player& p){
    if(!p.body||!p.id||!p.pair[0]||!p.pair[1]||!p.link||p.generation!=CharacterSpawnGeneration()||
       Word(p.body)!=base+0xEF5D80||Word(p.body+0x50)!=p.id||Word(p.body+0x54)!=p.pair[0]||
       Word(p.body+0x58)!=p.pair[1]||Word(p.body+0x7C8)!=p.link||
       npc_position_native::NativePlayer(base,Read)!=p.local)return false;
    if(p.remote){FullPlayerNativeContext c;
        // Context survives channel revocation until the deferred native destroy.
        if(!FullPlayerCopyContext(c,false)||c.body!=p.body||c.id!=p.id||c.local!=p.local||c.generation!=p.generation)return false;
    }else if(p.body!=p.local)return false;
    unsigned bodies=0,ids=0;
    for(unsigned i=0;i<ActorCount;++i){const auto body=Word(base+0x1307A48+i*0xB0);
        bodies+=body==p.body;if(body)ids+=Word(body+0x50)==p.id;}
    return bodies==1&&ids==1;
}
bool ResolvePlayer(bool host,Victim role,uint32_t generation,Player& p){
    p={};p.generation=generation;p.local=npc_position_native::NativePlayer(base,Read);
    p.remote=host?role==Victim::ClientPlayer:role==Victim::HostPlayer;
    if(p.remote){FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false)||c.generation!=generation||c.local!=p.local)return false;p.body=c.body;}
    else p.body=p.local;
    p.id=Word(p.body+0x50);p.pair[0]=Word(p.body+0x54);p.pair[1]=Word(p.body+0x58);p.link=Word(p.body+0x7C8);
    return ExactPlayer(p);
}
bool StoredPair(uintptr_t at,uintptr_t body){
    const auto a=Word(at),b=Word(at+4);return a&&b&&a==Word(body+0x54)&&b==Word(body+0x58);
}
// Bounded diagnostics: encounter starts/ends and refusals, never per frame.
std::atomic<unsigned> pairedLogged{0};
// Enough for a long session: with 400 a long fight went on unrecorded, its grabs and their ends as well.
bool PairedLogBudget(){return pairedLogged.fetch_add(1)<4000;}
// The variant an attack holds: a Joe's is the one it began with, the Alien's may change on the way (AlienEntry).
bool Variant(const Pin& p,const Pair& pair,uintptr_t held){
    return held&&(held==pair.descriptor||(p.kind==1&&forgets.load()!=7&&npc_paired_descriptor::AlienEntry(base,pair.selector,held,Word)>=0));
}
bool Attacker(const Pin& p,const Pair& pair){
    const auto a=pair.attackerAction;
    return Exact(p)&&ExactPlayer(pair.victim)&&a&&Word(p.actor.body+0x36C)==a&&Word(a)==base+(p.kind==1?0xEAE5D0:0xEAE1B8)&&
        Word(a+4)==p.actor.body&&Byte(a+0x19)==pair.attackerSerial&&
        Word(a+0x44)==pair.victim.body&&Word(a+0x48)==pair.victim.id&&Variant(p,pair,Word(a+0x4C))&&
        StoredPair(a+(p.kind==1?0x100:0xD8),pair.victim.body);
}
bool Reciprocal(const Pin& p,const Pair& pair){
    const auto v=pair.victimAction;
    if(p.kind==1)return Attacker(p,pair)&&v&&Word(pair.victim.body+0x36C)==v&&Word(v)==base+0xEAE690&&
        Word(v+4)==pair.victim.body&&Byte(v+0x19)==pair.victimSerial&&Word(v+0xB0)==pair.attackerAction&&
        Variant(p,pair,Word(v+0xB4))&&Word(v+0x68)==p.actor.body&&Word(v+0x6C)==p.actor.id;
    return Attacker(p,pair)&&v&&Word(pair.victim.body+0x36C)==v&&Word(v)==base+0xEAE278&&
        Word(v+4)==pair.victim.body&&Byte(v+0x19)==pair.victimSerial&&Word(v+0xB8)==pair.attackerAction&&
        Word(v+0xBC)==pair.descriptor&&Word(v+0xD0)==p.actor.body&&Word(v+0xD4)==p.actor.id&&StoredPair(v+0xA8,p.actor.body);
}
bool BindAttacker(const Pin& p,Pair& pair){
    const auto a=Word(p.actor.body+0x36C);
    if(!a||Word(a)!=base+(p.kind==1?0xEAE5D0:0xEAE1B8)||Word(a+4)!=p.actor.body||Word(a+0x44)!=pair.victim.body||
       Word(a+0x48)!=pair.victim.id||Word(a+0x4C)!=pair.descriptor)return false;
    pair.attackerAction=a;pair.attackerSerial=Byte(a+0x19);
    return Attacker(p,pair);
}
bool BindVictim(const Pin& p,Pair& pair){
    if(!Attacker(p,pair))return false;
    pair.victimAction=Word(pair.victim.body+0x36C);pair.victimSerial=Byte(pair.victimAction+0x19);
    if(!Reciprocal(p,pair)){pair.victimAction=0;return false;}if(!pair.attached)pair.attachedAt=GetTickCount();pair.attached=true;return true;
}
bool Breaking(uintptr_t body,uintptr_t partner){
    const auto action=Word(body+0x36C);
    return action&&Word(action)==base+0xEAE4B8&&Word(action+4)==body&&StoredPair(action+0x6C,partner);
}
// [net] death_rejoin: the copy (a remote victim) died of this encounter. A dead
// body's action manager never runs again (retail reloads after a player's death),
// so its victim action stays current forever and would hold the copy's
// retirement (twin alien_kill: cleanupDeferredForPaired
// until the 75 s fallback). Only the attacker's side is still native then; the
// copy's destroy frees its victim action.
bool DeadCopyVictim(const Pair& pair){
    return Config::Get().deathRejoin&&pair.victim.remote&&!(Word(pair.victim.body+0x33C)&0xffff);
}
bool StillNative(const Pin& p,const Pair& pair){
    if(!pair.started||pair.finished||!Exact(p)||!ExactPlayer(pair.victim))return false;
    if(DeadCopyVictim(pair))return Attacker(p,pair);
    // Cleanup can replace the action in place before the other side finishes.
    const auto va=Word(pair.victim.body+0x36C);
    if(p.kind==1){
        const bool victim=va&&Word(va)==base+0xEAE690&&Word(va+4)==pair.victim.body&&
            Word(va+0x68)==p.actor.body&&Word(va+0x6C)==p.actor.id&&Variant(p,pair,Word(va+0xB4))&&
            (pair.attached?(va==pair.victimAction&&Byte(va+0x19)==pair.victimSerial):Word(va+0xB0)==pair.attackerAction);
        return Attacker(p,pair)||victim;
    }
    const bool victim=va&&Word(va)==base+0xEAE278&&Word(va+4)==pair.victim.body&&
        Word(va+0xD0)==p.actor.body&&Word(va+0xD4)==p.actor.id&&StoredPair(va+0xA8,p.actor.body)&&
        Word(va+0xBC)==pair.descriptor&&
        (pair.attached?(va==pair.victimAction&&Byte(va+0x19)==pair.victimSerial):Word(va+0xB8)==pair.attackerAction);
    // A dead Joe's action manager runs no more: the break it died in (breaking free of a floor Joe kills it) stays its action for good. Only the victim's
    // side can still be native then (the friend's copy was held 8 s after both were out of the grab).
    if(!(Word(p.actor.body+0x33C)&0xffff))return victim||Breaking(pair.victim.body,p.actor.body);
    return Attacker(p,pair)||victim||Breaking(p.actor.body,pair.victim.body)||Breaking(pair.victim.body,p.actor.body);
}
// Retail attack node 317D90 follows Begin2DC310 with 313030: a type5 activity
// request on the attacker's movement manager (factory282410, selector = the
// attacker action type, +21=0, +22=1, +18=1, submit283CE0). The host's Joe
// holds mode5 with that request (5/2/66) for the whole grab. A replica Joe has
// none, so its manager (mode1/2) replaces the attacker within one frame: stop
// turn2625E0 via063C00, or idle25FC80 via287690. The client issues the same
// request for the replica attacker; the replica gate admits exactly this one,
// and it is stopped and released when the native encounter has ended.
struct ActivityHandle {uint32_t request=0,control=0;};
bool ActivityHandleValid(uint32_t request,uint32_t control){
    return request&&control&&request==control+12&&Word(control)==base+0xEC23C0&&Word(control+4)>0;
}
bool ActivityOwned(const Pin& p,const Pair& pair){
    const auto request=pair.activityRequest;
    return ActivityHandleValid(request,pair.activityControl)&&Word(request)==base+0xEB198C&&
        Word(request+0x10)==5&&Word(request+0x14)==p.actor.body+0x2CD0;
}
bool ActivityHeld(const Pair& pair){return pair.activityRequest||pair.activityControl;}
bool ActivityCreateCall(uintptr_t body,ActivityHandle& h){
    using CreateFn=ActivityHandle*(__thiscall*)(void*,ActivityHandle*);
    __try{reinterpret_cast<CreateFn>(base+0x282410)(reinterpret_cast<void*>(body+0x2CD0),&h);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ActivitySubmitCall(uintptr_t request,bool& accepted){
    using SubmitFn=bool(__thiscall*)(void*);
    __try{accepted=reinterpret_cast<SubmitFn>(base+0x283CE0)(reinterpret_cast<void*>(request));return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ActivityStopCall(uintptr_t request){
    using StopFn=void(__thiscall*)(void*);
    __try{reinterpret_cast<StopFn>(base+0x283DB0)(reinterpret_cast<void*>(request));return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ActivityReleaseCall(ActivityHandle& h){
    using ReleaseFn=void(__thiscall*)(ActivityHandle*);
    __try{reinterpret_cast<ReleaseFn>(base+0xD770)(&h);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
template<class T> bool ActivityPut(uintptr_t at,T value){
    __try{*reinterpret_cast<volatile T*>(at)=value;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Actor phase only (NpcPairedNativeTick). A replaced actor or control block is
// never called: after a native load the old manager no longer exists.
void ActivityRelease(const Pin& p,Pair& pair){
    if(!ActivityHeld(pair))return;
    ActivityHandle h{pair.activityRequest,pair.activityControl};pair.activityRequest=pair.activityControl=0;
    if(!Exact(p)||!ActivityHandleValid(h.request,h.control))return;
    if(Word(h.request)==base+0xEB198C&&Word(h.request+0x10)==5&&Word(h.request+0x14)==p.actor.body+0x2CD0&&ActivityStopCall(h.request))
        NpcReplicaGateForgetRequest(p.actor.body,h.request);
    ActivityReleaseCall(h);
}
// Returns nullptr on success, else the refusal (row reason / log).
const char* ActivityAcquire(const Pin& p,Pair& pair){
    // The Alien's attack node is the same 317D90: Begin (25C4E0 for kind 1)
    // is followed by the same 313030 type5 request with its action type 4E.
    if(!(Joe(p)||GenericAlien(p))||ActivityHeld(pair)||!Attacker(p,pair))return "activity_refused_attacker_identity";
    const uint32_t selector=Byte(pair.attackerAction+0x1A);
    ActivityHandle h;
    if(!ActivityCreateCall(p.actor.body,h))return "activity_factory_exception";
    pair.activityRequest=h.request;pair.activityControl=h.control;
    if(!ActivityOwned(p,pair)){ActivityRelease(p,pair);return "activity_factory_handle_invalid";}
    if(!ActivityPut<uint32_t>(h.request+0x1C,selector)||!ActivityPut<uint8_t>(h.request+0x21,0)||
       !ActivityPut<uint8_t>(h.request+0x22,1)||!ActivityPut<uint8_t>(h.request+0x18,1)){
        ActivityRelease(p,pair);return "activity_description_failed";}
    bool accepted=false,ok=false;
    {NpcReplicaGatePermit permit(p.actor.body,p.actor.id,p.actor.generation,h.request);ok=ActivitySubmitCall(h.request,accepted);}
    if(!ok||!accepted){ActivityRelease(p,pair);return ok?"activity_native_submit_refused":"activity_submit_exception";}
    return nullptr;
}
// A replica attacker whose victim never attached has no pair that Break can
// dispatch through. Its own retail cancel (VT34 = 16E0, the entry the type5
// stop callback 2799F0 uses) finishes it, and releasing our request lets the
// movement manager leave mode5 and return the replica to idle.
bool CancelUnattached(const Pin& p,Pair& pair){
    // The Alien attacker EAE5D0 has the same VT34 = 16E0.
    if(!(Joe(p)||GenericAlien(p))||pair.attached||pair.cleanupSent||!Attacker(p,pair))return false;
    const auto action=pair.attackerAction;
    if(Word(Word(action)+0x34)!=base+0x16E0)return false;
    using CancelFn=void(__thiscall*)(void*);
    __try{reinterpret_cast<CancelFn>(base+0x16E0)(reinterpret_cast<void*>(action));}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    ActivityRelease(p,pair);pair.cleanupSent=true;pair.cleanupAt=GetTickCount();return true;
}
// Retail paired enter 25FB80 (return 25FC35) and the attach phase 2632E0
// (return 263357) ask the local AI director (world+5C, 2D4410) whether this
// attacker may attack this target. The director tracks only the local player:
// on the host the client's copy has no entry (allowed); on the client the
// replica never holds the local player's token, so the enter refuses a
// host-authorized grab (25FC72: action+8|=46, context unregistered). Answer
// true only at those two sites, for the exact replica attacker of an encounter
// this endpoint is applying; every other caller gets the original answer. The
// Alien's attacker enter 26BDE0 goes through the same 25FB80, so a generic
// Alien replica is admitted exactly like a Joe.
using DirectorAllowsFn=bool(__thiscall*)(void*,uintptr_t,uintptr_t);
DirectorAllowsFn originalDirectorAllows=nullptr;
bool directorGate=false;
thread_local uintptr_t beginAttacker=0; // our own Begin2DC310 call, before the row commits
std::atomic<unsigned> directorOverrides{0};
// Generic Alien begins whose refreshed selector disagreed with the host's index.
std::atomic<unsigned> alienEligibilityWaived{0};
bool ReplicaPairAuthorized(uintptr_t attacker){
    if(!attacker)return false;
    if(attacker==beginAttacker)return true;
    if(!TryAcquireSRWLockShared(&pairLock))return false;
    bool ok=false;
    for(const auto& r:rows)if(r.allocated&&!r.host&&(Joe(r.pin)||GenericAlien(r.pin))&&r.pin.actor.body==attacker){
        ok=!r.closing&&r.pair.started&&!r.pair.finished&&!r.pair.failed&&Attacker(r.pin,r.pair);break;}
    ReleaseSRWLockShared(&pairLock);return ok;
}
bool __fastcall DirectorAllows(void* director,void*,uintptr_t attacker,uintptr_t target){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    if((caller==base+0x25FC35||caller==base+0x263357)&&ReplicaPairAuthorized(attacker)){++directorOverrides;return true;}
    // Host: no attack on the friend begins from an enemy its game does not show (npc_unseen_gate.h). The attach phase (263357) keeps
    // its answer: a grab that holds already ends the way every grab does.
    if(caller!=base+0x263357&&(npc_unseen_gate::Refuses(attacker,target)||npc_unseen_gate::Resting(attacker,target,GetTickCount())))return false;
    // As the Alien's own enter has it for a player in a vent (26BEDF); the friend's copy does not carry that mark ([net] friend_in_vent).
    if(caller==base+0x25FC35&&attacker&&Word(Word(attacker+0x64)+4)==1&&FriendOutOfReachInVent(attacker,target))return false;
    if(caller!=base+0x263357&&second_alien_gate::Forbids(attacker,target,GetTickCount()))return false;   // game/second_alien_hunt.h
    // Host: an attacker of the client's copy gets retail's local-player answer
    // (token && window, 2D446E) with the copy's own window (npc_attack_pacing.h).
    const int paced=NpcAttackPacingAllowed(reinterpret_cast<uintptr_t>(director),attacker,target);
    if(paced>=0)return paced!=0;
    return originalDirectorAllows(director,attacker,target);
}
// 2E5A90 (thiscall selector, player; ret 4), asked by a player's swing (27BAA2): does this Joe counter it? Nearer than 1.5 m it then grabs (B20), which the
// friend is shown. From 1.5 m on it is the counter-blow (25FEC0: the player EADF28, the Joe EADDA8), 4.5 to 5.3 s, its hit 3.9 s in. That one is not sent:
// the friend's copy was held by it while the friend struck on, and every one of those blows was lost (joe_fight_client_far,
// up to 16 of 26). A Joe does not begin it against the friend: the swing lands as the hit that the friend sees.
constexpr float CounterBlowM=1.45f;
using CountersFn=bool(__thiscall*)(void*,uintptr_t);
CountersFn originalCounters=nullptr;std::atomic<uint32_t> blowsNotBegun{0};
bool CounterAnswer(void* selector,uintptr_t player){
    if(HolderSwingHoldsPartner(Word(Word(reinterpret_cast<uintptr_t>(selector)+4)+0x128),player))return false;   // it holds the other player (holder_swing.h)
    const bool counters=originalCounters(selector,player);
    if(!counters||!player||player!=npc_unseen_gate::friendBody.load(std::memory_order_acquire))return counters;
    const uintptr_t joe=Word(Word(reinterpret_cast<uintptr_t>(selector)+4)+0x128);float a[3]{},b[3]{};
    if(!joe||!Copy(joe+0x70,a,12)||!Copy(player+0x70,b,12)||!npc_position::ValidVector(a)||!npc_position::ValidVector(b)||npc_position::Distance(a,b)<CounterBlowM)return true;
    ++blowsNotBegun;return false;
}
bool __fastcall Counters(void* selector,void*,uintptr_t player){
    // The friend tells its swings: the Joe is asked when that word comes (NpcPairedNativeCatches), not by the picture its copy plays.
    if(player&&player==npc_unseen_gate::friendBody.load(std::memory_order_acquire)&&NativeEventRelayFriendBlows())return false;
    return CounterAnswer(selector,player);
}
uint64_t Descriptor(uintptr_t selector,unsigned index,uintptr_t& descriptor,bool requireEligible){
    if(selector&&Word(selector)==base+0xECC330){
        descriptor=0;const auto table=Word(selector+0x1C0),entries=Word(table+4),count=Word(table+8);
        if(!table||!entries||!count||count>25||index>=count)return 0;
        descriptor=entries+index*0x84;const auto kind=Word(descriptor+8);
        if(Word(descriptor+4)!=index||(kind!=0&&kind!=1&&kind!=3))return 0;
        if(requireEligible&&(Word(selector+0x1C8)!=0xffffffff||!(Byte(selector+0x20+index*0x10)&1)))return 0;
        // Native2B4360 consumes this inline clip name as a NUL-terminated
        // string. Never hash the descriptor vtable, padding or cooldown7C/80.
        uint64_t hash=14695981039346656037ULL;
        auto add=[&](uint32_t v){for(unsigned j=0;j<4;++j){hash^=uint8_t(v>>(j*8));hash*=1099511628211ULL;}};
        add(1);add(index);add(kind);add(Byte(descriptor+0x10));add(Byte(descriptor+0x11));add(Byte(descriptor+0x12));add(Word(descriptor+0x14));
        bool terminated=false;
        for(unsigned i=0;i<0x38;++i){uint8_t c=0;if(!Copy(descriptor+0x20+i,&c,1))return 0;hash^=c;hash*=1099511628211ULL;
            if(!c){terminated=i!=0;break;}if(c<32||c>126)return 0;}
        return terminated?hash:0;
    }
    // Authored scalars only (npc_paired_descriptor.h); +13 is heap padding.
    return npc_paired_descriptor::AndroidKey(base,selector,index,descriptor,requireEligible,Byte,Word);
}
Row* Find(const entity_path::Path& path){for(auto& r:rows)if(r.allocated&&npc_position_native::SamePath(r.pin.actor.path,path))return &r;return nullptr;}
SourceRecord* Source(const NpcPositionActor& actor){for(auto& s:sources)if(Same(s.actor,actor))return &s;return nullptr;}
SourceRecord* SourceFor(Row& r){
    if(auto* s=Source(r.pin.actor))return s;
    for(auto& s:sources)if(!s.actor.body||(!s.count&&!s.terminalDepth&&!s.failed&&s.current.phase==Phase::Ended)){
        s={};s.actor=r.pin.actor;return &s;
    }
    sourceOverflow=true;return nullptr;
}
void Journal(Row& r,uint32_t sampled=0){
    if(!r.host||!r.pin.legacyAlien||!r.source.actionRevision)return;
    auto* s=SourceFor(r);if(!s||s->failed)return;
    if(s->current.actionRevision&&npc_paired::SameAction(s->current,r.source)&&s->current.phase==r.source.phase&&s->current.end==r.source.end){r.source=s->current;return;}
    if(r.source.phase==Phase::Ended&&r.source.end==npc_paired::End::Unknown){s->lost=true;return;}
    if((s->current.actionRevision&&!npc_paired::SameAction(s->current,r.source)&&s->current.phase!=Phase::Ended)||s->count==std::size(s->events)){
        s->failed=true;return;
    }
    r.source.eventSequence=++r.sourceSequence;if(!r.source.eventSequence)r.source.eventSequence=++r.sourceSequence;
    r.source.sampleTimeMs=sampled?sampled:GetTickCount();s->victim=r.pair.victim;s->current=r.source;s->events[s->count++]=r.source;
    if(r.source.phase==Phase::Ended)s->lost=false;
}
void JournalEnd(SourceRecord& s,npc_paired::End end){
    if(s.failed||!s.current.actionRevision||s.current.phase==Phase::Ended)return;
    if(s.count==std::size(s.events)){s.failed=true;return;}
    auto e=s.current;e.phase=Phase::Ended;e.end=end;++e.eventSequence;if(!e.eventSequence)++e.eventSequence;e.sampleTimeMs=GetTickCount();
    s.current=e;s.events[s.count++]=e;s.lost=false;
    for(auto& r:rows)if(r.allocated&&r.host&&r.pin.legacyAlien&&Same(r.pin.actor,s.actor)&&r.source.actionRevision==e.actionRevision){
        r.source=e;r.sourceSequence=e.eventSequence;break;
    }
}
void Fault(Row& r){
    if(r.faulted)return;
    const auto& event=r.host?r.source:r.eventCount?r.events[r.eventHead].event:r.applied;
    if(!event.actionRevision||!event.eventSequence)return;
    // At most one unhandled fault per roster owner; retain it after the row is
    // reclaimed. The channel transports Abort, never an invented Applied.
    if(faultCount<ActorCount){faults[(faultHead+faultCount)%ActorCount]={event,r.pin.legacyAlien};++faultCount;r.faulted=true;}
}
void Close(Row& r,const char* reason){if(!r.closing){r.closing=true;r.closeAt=GetTickCount();}r.reason=reason;r.eventCount=0;r.incomingCount=0;r.outgoingCount=0;}
bool OwnsPair(const Row& r){return !r.host||r.pair.victim.remote;}
// A Joe's finishing move (npc_paired_descriptor.h Finishes). On the host its encounter only tells the friend: what ends it there is spectate.cpp unheldKill.
bool Finisher(const Pin& p,const Pair& pair){return Joe(p)&&pair.started&&pair.descriptor&&npc_paired_descriptor::Finishes(Word(pair.descriptor+8));}
// Host, pairLock held: the friend's game does not show this grab. It is not offered again. Its own player's grab runs on; the friend's copy is let go
// by the retail break (the Tick, closing), and that Joe leaves it alone for a moment.
// The Alien's the same since 0.10.36, unless the friend's game had shown it before or it is all over for both anyway ([net] grab_counts_when_shown). It never lets
// go of a victim by itself (spectate_gate.h), so the Tick ends its attack (LetGoUnseen), and its own retreat gauge sends it off as fire does.
void Withdraw(uintptr_t alien){
    const auto gauge=uintptr_t(Word(alien+0x4234));float now=0,inbox=0,level2=0;      // 3C4692: damage goes into +6C, 2D98E0 takes it in; levels from +4 on; +79: locked
    if(!gauge||Byte(gauge+0x79)||!Copy(gauge+0x68,&now,4)||!Copy(gauge+0x6C,&inbox,4)||!Copy(gauge+0xC,&level2,4)||!(now>=0&&now<1e6f)||!(inbox>=0&&inbox<1e6f)||!(level2>1&&level2<1e5f))return;
    const float more=grab_shown::Retreat(now+inbox,level2,100.f,npc_unseen_gate::RestMs);
    if(more>0)__try{*reinterpret_cast<volatile float*>(gauge+0x6C)=inbox+more;}__except(EXCEPTION_EXECUTE_HANDLER){}
}
void NotShown(Row& r,uint64_t encounter,const char* why){
    if(!r.pair.started||r.pair.finished||!Attacker(r.pin,r.pair))return;
    givenUp.Note(r.pin.actor.body,Life(r.pin.actor),r.pair.attackerAction,r.pair.attackerSerial);
    crash_record::Note("host grab given up (actor, encounter)",r.pin.actor.id,uint32_t(encounter));
    const bool alien=r.pair.victim.remote&&GenericAlien(r.pin)&&CountsWhenShown()&&!ShownToFriend(r)&&!spectate_gate::Shielded(r.pair.victim.body);
    const bool friends=(r.pair.victim.remote&&Joe(r.pin))||alien;
    if(friends){r.pair.quick=true;++letGo;npc_unseen_gate::Rest(r.pin.actor.body,GetTickCount());}
    if(friends&&CountsWhenShown()&&outcomes.Refuse({r.pin.actor.body,r.pair.attackerAction,r.pair.attackerSerial}))++outcomesVoid;
    if(alien)++aliensLetGo;
    if(PairedLogBudget())AIMP_INFO("npc paired: host actor=%u action=%llu: %s after %u ms; %s",r.pin.actor.id,static_cast<unsigned long long>(encounter),why,
        Since(GetTickCount(),r.pair.startedAt),friends?"it lets the friend go":"the grab of this player goes on here");
}
void Reclaim(Row& r){
    if(r.host&&r.pin.legacyAlien)if(auto* s=Source(r.pin.actor))if(s->current.actionRevision&&s->current.phase!=Phase::Ended)s->lost=true;
    if(r.pair.held&&releaseCount<ActorCount)pendingRelease[releaseCount++]=r.pair.victim;
    r={};
}
void ReclaimClosed(){
    // Old actors do not receive another scheduler callback after native load.
    // This is bookkeeping only; never invoke cleanup through a new lifetime.
    // A held activity request is released by the actor's own phase first.
    for(auto& r:rows)if(r.allocated&&!r.busy&&
        (!Exact(r.pin)||(r.closing&&!ActivityHeld(r.pair)&&(!OwnsPair(r)||!r.pair.started||r.pair.finished||!StillNative(r.pin,r.pair)))))Reclaim(r);
}
void ReclaimUnavailable(){
    // Without the manager's execution fence only invalid local records may be
    // discarded. Keep exact native owners closed until a valid native phase.
    // Any pinned hold release remains queued for a later guarded drain.
    for(auto& r:rows)if(r.allocated&&!r.busy&&!Exact(r.pin))Reclaim(r);
}
void DrainReleased(){
    Player release[ActorCount];unsigned count=0;
    AcquireSRWLockExclusive(&pairLock);count=releaseCount;for(unsigned i=0;i<count;++i)release[i]=pendingRelease[i];releaseCount=0;ReleaseSRWLockExclusive(&pairLock);
    for(unsigned i=0;i<count;++i)if(ExactPlayer(release[i]))FullPlayerRemotePairedHold(false);
}
bool Signatures(){
    static const uint8_t begin[]={0x83,0xEC,0x24,0x53,0x55,0x56,0x8B,0x74,0x24,0x34};
    static const uint8_t make[]={0x8B,0x54,0x24,0x08,0x8B,0xC1,0x8B,0x4C,0x24,0x04};
    static const uint8_t dispatch[]={0x55,0x8B,0xEC,0x56,0x57,0x8B,0xF9};
    uint8_t actual[10]{};
    // 2DC310 is alien_paired_native's hook: its detour (also one left by a partial install) is this module's own.
    return base&&(AlienPairedNativeAvailable()||(Copy(base+0x2DC310,actual,sizeof(begin))&&code_signature::MatchesHere(actual,begin,sizeof(begin),base+0x2DC310)))&&
        Copy(base+0x249470,actual,sizeof(make))&&!memcmp(actual,make,sizeof(make))&&
        Copy(base+0x254050,actual,sizeof(dispatch))&&!memcmp(actual,dispatch,sizeof(dispatch));
}
// Who holds a place in the engine's table of reserved pairs (net/npc_paired_given_up.h). 254820 refuses a pair one of whose two is in it, and 2DC310
// then answers status 8: that is all this status means, a replica in the middle of its stagger (EAE3F8) is no obstacle to it. A player's swing that
// the struck Joe will counter reserves the pair by itself (27B720 -> 2774C0) before it tells the Joe (B20), and the Joe's own answer takes the row out
// again. A replica gives no answer: the row stayed for good, and every grab of the host was refused (31 times).
// Only on the actor's own phase, inside CathodeGuard.
enum class Reservation {None,Used,Unused};
std::atomic<uint32_t> reservationsFreed{0};
uintptr_t ReservedPairs(){const auto world=Word(Word(base+0x12F0C88));return world?world+0x90:0;}
uintptr_t BodyOf(uint32_t leaf,uint32_t parent){
    for(unsigned i=0;i<ActorCount;++i){const auto body=Word(base+0x1307A48+i*0xB0);if(body&&Word(body+0x54)==leaf&&Word(body+0x58)==parent)return body;}
    return 0;
}
bool InPairedAction(uintptr_t body){
    const auto action=body?Word(body+0x36C):0;
    return action&&((Word(action+4)==body&&npc_paired::UsesReservation(Word(action)-uint32_t(base)))||Byte(body+0x297));
}
Reservation ReservationOf(uint32_t leaf,uint32_t parent,uintptr_t* rowAt=nullptr){
    const auto table=ReservedPairs(),entries=table?Word(table+0x280):0,count=table?Word(table+0x284):0;
    if(!entries||!count||count>20)return Reservation::None;
    for(unsigned i=0;i<count;++i){
        const auto row=entries+i*0x20;const uint32_t a=Word(row),b=Word(row+4),c=Word(row+8),d=Word(row+12);
        if(!((a==leaf&&b==parent)||(c==leaf&&d==parent)))continue;
        if(rowAt)*rowAt=row;
        return InPairedAction(BodyOf(a,b))||InPairedAction(BodyOf(c,d))?Reservation::Used:Reservation::Unused;
    }
    return Reservation::None;
}
// 25ADE0 (thiscall table, script pair; ret 8): what the destructors of the paired actions call. It takes out the row of whoever has this pair.
bool FreeReservation(uint32_t leaf,uint32_t parent,const char* when){
    static const uint8_t entry[]={0x83,0xEC,0x14,0x53,0x8B,0x5C,0x24,0x1C};uint8_t actual[sizeof(entry)]{};
    const auto table=ReservedPairs();const auto before=table?Word(table+0x284):0;
    if(!before||!Copy(base+0x25ADE0,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry)))return false;
    using FreeFn=void(__thiscall*)(void*,uint32_t,uint32_t);
    __try{reinterpret_cast<FreeFn>(base+0x25ADE0)(reinterpret_cast<void*>(table),leaf,parent);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    if(Word(table+0x284)>=before)return false;
    const auto n=++reservationsFreed;
    if(n<=20||n%100==0)AIMP_INFO("npc paired: a reserved pair nobody uses was taken out for %08X:%08X %s (%u so far)",leaf,parent,when,n);
    return true;
}
// The first Begin precondition that refused this phase (row reason, log).
thread_local const char* beginRefusal=nullptr;
bool Refuse(const char* why){beginRefusal=why;return false;}
// The Alien's native begin was given the host's descriptor index and started the grab of this very victim, but its
// action can hold another entry of the same selector table (action EAE5D0, owner,
// victim and id ours, the victim paired, only +4C another). That grab is real: follow it instead of cancelling it.
// Only an entry of the same kind (+8: its outcome class), so a lethal grab never stands in for another.
// Returns its index, -1 when the action holds our descriptor or nothing adoptable.
int AdoptAlienDescriptor(const Pin& p,Pair& pair){
    const auto a=Word(p.actor.body+0x36C),held=a?Word(a+0x4C):0;
    if(p.kind!=1||!a||!held||held==pair.descriptor||Word(a)!=base+0xEAE5D0||Word(a+4)!=p.actor.body||
       Word(a+0x44)!=pair.victim.body||Word(a+0x48)!=pair.victim.id)return -1;
    const int index=npc_paired_descriptor::AlienEntry(base,pair.selector,held,Word);
    // Its kill in a vent (3) for a kill (1) and the other way round: the host's player sat in a vent and its copy here does not carry that mark (+2B4), so this
    // machine chose from the other list, and a kill that was on the screen was given up.
    const auto kills=[](uint32_t kind){return kind==1||kind==3;};
    if(index<0||(Word(held+8)!=Word(pair.descriptor+8)&&!(kills(Word(held+8))&&kills(Word(pair.descriptor+8)))))return -1;
    pair.descriptor=held;return index;
}bool Begin(const Pin& pin,Pair& pair,const Event& e){
    pair.actionRevision=e.actionRevision;beginRefusal=nullptr;
    if(!(pin.kind==1?NpcPairedNativeAlienAvailable():NpcPairedNativeAvailable()))return Refuse("begin_refused_paired_api_unavailable");
    if(!Exact(pin))return Refuse("begin_refused_replica_identity");
    if(forgets.load()==3)return Refuse("begin_refused_by_the_test");
    if(forgets.load()==11&&e.victim==Victim::ClientPlayer){pair.failed=true;return Refuse("begin_refused_by_the_test_at_once");}
    if(!ResolvePlayer(false,e.victim,pin.actor.generation,pair.victim))return Refuse("begin_refused_victim_identity");
    if(!(Word(pin.actor.body+0x33C)&0xffff)||!(Word(pair.victim.body+0x33C)&0xffff))return Refuse("begin_refused_participant_dead");
    if(Byte(pair.victim.body+0x297))return Refuse("begin_refused_victim_already_paired");
    if(pin.legacyAlien?!AlienReplicaNativeBeginPairedReady(pin.actor):!NpcReplicaNativeBeginPairedReady(pin.actor))
        return Refuse(pin.legacyAlien?"begin_refused_alien_replica_not_paired_ready":NpcReplicaNativeBeginPairedRefusal());
    pair.selector=Word(pin.actor.body+0x34B4);
    if(Word(Word(pair.selector+4)+0x128)!=pin.actor.body)return Refuse("begin_refused_selector_owner");
    if(!AttackKind(pin,e.kindMask))return Refuse("begin_refused_kind_mask");
    // Eligibility bits are written by the selector's own select (2D63D0), which
    // the behaviour tree drives. A passive replica (ownership byte held at 0)
    // never runs it; 2DC310 takes the host's index from NpcPairedNativeSelect
    // anyway, so for a kind that waives it only the descriptor identity is required.
    const bool waived=npc_kind::For(pin.kind).waiveEligibility&&NpcOwnershipHeld(pin.actor.body);
    const bool requireEligible=pin.kind!=1&&!waived;
    if(Descriptor(pair.selector,e.descriptorIndex,pair.descriptor,requireEligible)!=e.descriptorKey)
        return Refuse(Descriptor(pair.selector,e.descriptorIndex,pair.descriptor,false)==e.descriptorKey?
            "begin_refused_descriptor_not_eligible":"begin_refused_descriptor_mismatch");
    if(Joe(pin)&&Word(pair.descriptor+8)!=e.kindMask)return Refuse("begin_refused_descriptor_mismatch");
    float a[3]{},b[3]{};
    if(!Copy(pin.actor.body+0x70,a,12)||!Copy(pair.victim.body+0x70,b,12)||
       !npc_position::ValidVector(a)||!npc_position::ValidVector(b))return Refuse("begin_refused_unreadable_roots");
    // The Alien starts its grab from a lunge; its replica is aligned onto the
    // host's paired sample first (npc_kind::Drive::alignPairedBegin), so what
    // remains is the host's own grab distance plus the copy's lag.
    // The floor Joe reaches for a player up to 3 m away who walks by, and this machine's own player has walked on for the link's time.
    const bool reaches=pin.kind==1||e.kindMask==4;
    if(npc_position::Distance(a,b)>(reaches?5.f:3.f))return Refuse(reaches?"begin_refused_participants_over_5m":"begin_refused_participants_over_3m");
    if(pin.kind==1){
        // 310C60 refreshes the selector's candidates (2FB450 -> 2E3960/2E44E0)
        // for this victim, as the host's own attack node did before its begin.
        // The legacy owner required the host's descriptor to be eligible here;
        // a held generic replica stands at the host's sample ~one lag late, so
        // its geometry may disagree with the host's choice: the host's
        // authorized index is kept (the eligibility waiver, npc_kind.h).
        const bool refreshed=AlienPairedNativeRefresh(pair.selector,pair.victim.body);
        const bool eligible=refreshed&&Descriptor(pair.selector,e.descriptorIndex,pair.descriptor,true)==e.descriptorKey;
        if(pin.legacyAlien&&!eligible)return Refuse("begin_refused_alien_selector_refresh");
        if(!eligible){if(!waived)return Refuse("begin_refused_alien_selector_refresh");++alienEligibilityWaived;}
        if(Descriptor(pair.selector,e.descriptorIndex,pair.descriptor,false)!=e.descriptorKey)return Refuse("begin_refused_descriptor_mismatch");
    }
    // One of the two is still in another paired action: the next phase asks again, until the Begin is too old (BeginDispatchMs).
    if(!PlayerHidingKillNativeOwns(pin.actor))for(unsigned i=0;i<2;++i){
        const uint32_t leaf=i?pair.victim.pair[0]:pin.leaf,parent=i?pair.victim.pair[1]:pin.parent;
        const auto held=ReservationOf(leaf,parent);
        if(held==Reservation::Used||(held==Reservation::Unused&&!FreeReservation(leaf,parent,"before a grab")))return Refuse("begin_waits_reserved_pair");
    }else return Refuse("begin_waits_hiding_kill");
    if(pair.victim.remote){
        FullPlayerRemotePairedHold(true);const auto remote=FullPlayerRemoteGetSnapshot();
        if(!remote.pairedHeld||!remote.active||!remote.bound||remote.actorId!=pair.victim.id||remote.generation!=pair.victim.generation)
            return Refuse("begin_refused_remote_victim_hold");
        pair.held=true;
    }
    selection={true,false,pair.selector,pair.victim.body,pair.descriptor,e.descriptorIndex,pin.kind,e.kindMask};
    uint32_t status[2]{};
    // Retail 2DC310 keeps selector/clip checks and the native two-participant
    // reservation. It owns construction; no action bytes are synthesized.
    using BeginFn=void (__stdcall*)(void*,void*,uint32_t*,uint32_t);
    const uint32_t before=Word(Word(pin.actor.body+0x36C));
    {   // DirectorAllows: this exact host-authorized Begin, before the row commits.
        struct Scope{explicit Scope(uintptr_t a){beginAttacker=a;}~Scope(){beginAttacker=0;}} scope((Joe(pin)||GenericAlien(pin))?pin.actor.body:0);
        reinterpret_cast<BeginFn>(base+0x2DC310)(reinterpret_cast<void*>(pin.actor.body),reinterpret_cast<void*>(pair.victim.body),status,e.kindMask);
    }
    const bool selected=selection.used;selection={};
    const int adopted=AdoptAlienDescriptor(pin,pair);
    if(adopted>=0&&PairedLogBudget())AIMP_INFO("npc paired: replica actor=%u follows the engine's grab variant %d (host sent %u)",pin.actor.id,adopted,unsigned(e.descriptorIndex));
    pair.started=BindAttacker(pin,pair);pair.startedAt=GetTickCount();
    // 254820 refused and nothing was built: asked again next phase (a Joe; the Alien's refusal sends its victim a message each time, 2DC478).
    if(!pair.started&&selected&&status[1]==8&&Joe(pin)&&Word(Word(pin.actor.body+0x36C))==before)return Refuse("begin_waits_native_status8");
    if(!pair.started||!selected||status[1]==8){
        pair.failed=true;
        // What the attacker holds right after 2DC310 (accepted, yet not bound).
        if(PairedLogBudget()){
            const auto a=Word(pin.actor.body+0x36C),v=Word(pair.victim.body+0x36C);
            AIMP_INFO("npc paired: begin left actor=%u selected=%d status=%u/%u action was=%06X now=%06X owner=%d victim=%d id=%d descriptor=%d kind=%u/%u flags8=%02X victimAction=%06X victimPaired=%u",
                pin.actor.id,int(selected),status[0],status[1],before>base?before-uint32_t(base):0u,Word(a)>base?Word(a)-uint32_t(base):0u,
                int(Word(a+4)==pin.actor.body),int(Word(a+0x44)==pair.victim.body),int(Word(a+0x48)==pair.victim.id),int(Word(a+0x4C)==pair.descriptor),
                Word(Word(a+0x4C)+8),Word(pair.descriptor+8),Byte(a+8),Word(v)>base?Word(v)-uint32_t(base):0u,Byte(pair.victim.body+0x297));
        }
        return Refuse(!selected?"begin_native_selection_unused":status[1]==8?"begin_native_status8":"begin_native_attacker_not_bound");
    }
    BindVictim(pin,pair);return true;
}
// Diagnostic: the Character movement manager (body+2CD0) mode and its two
// request lists as type/state/selector, plus the current action's type/flags.
void LogManager(const char* what,uint32_t id,uintptr_t body){
    if(!PairedLogBudget())return;
    char text[192]{};int n=0;const auto manager=body+0x2CD0;
    for(unsigned list=0;list<2;++list){
        const auto sentinel=Word(manager+4+list*12),count=Word(manager+8+list*12);auto node=sentinel?Word(sentinel):0;
        for(unsigned i=0;i<count&&i<6&&node&&node!=sentinel&&n>=0&&n<int(sizeof(text))-24;++i){
            const auto request=Word(node+8);
            const int w=_snprintf_s(text+n,sizeof(text)-n,_TRUNCATE,"%s%u/%u/%u",i?",":"",Word(request+0x10),Word(request+0xC),Word(request+0x1C));
            if(w<0)break;n+=w;node=Word(node);
        }
        if(!list&&n>=0&&n<int(sizeof(text))-2){text[n++]='|';text[n]=0;}
    }
    const auto action=Word(body+0x36C);
    AIMP_INFO("npc paired: %s actor=%u mode=%u requests=%s action=%06X type=%u flags8=%02X flags30=%02X",what,id,Word(body+0x2CF0),text,
        Word(action)>base?Word(action)-uint32_t(base):0u,Byte(action+0x1A),Byte(action+8),Byte(action+0x30));
}
void LogDescriptor(const char* what,const Pin& pin,const Event& e,uintptr_t descriptor){
    if(!PairedLogBudget())return;
    if(Joe(pin)&&descriptor){uint8_t directions=0;Copy(descriptor+0x12,&directions,1);
        AIMP_INFO("npc paired: %s actor=%u action=%llu victim=%s descriptor=%u kind=%u victims=%08X variant=%u directions=%02X weight=%u",
            what,pin.actor.id,static_cast<unsigned long long>(e.actionRevision),e.victim==Victim::ClientPlayer?"client":"host",
            e.descriptorIndex,Word(descriptor+8),Word(descriptor+12),Byte(descriptor+0x10),directions,Word(descriptor+0x14));}
    // The Alien's descriptor kind (+8): 1/3 kill at the victim's entry (275F10),
    // 0 later in its update once victim+29B is set (255B30).
    else AIMP_INFO("npc paired: %s actor=%u action=%llu victim=%s descriptor=%u kind=%u descriptorKind=%u",what,pin.actor.id,
            static_cast<unsigned long long>(e.actionRevision),e.victim==Victim::ClientPlayer?"client":"host",e.descriptorIndex,pin.kind,
            descriptor?Word(descriptor+8):0xFFFFFFFFu);
}
std::atomic<int> endsDropped{0};
bool Break(const Pin& pin,Pair& pair){
    if(!Attacker(pin,pair)||pair.cleanupSent||!(Word(pin.actor.body+0x33C)&0xffff)||!(Word(pair.victim.body+0x33C)&0xffff))return false;
    const auto manager=Word(pair.attackerAction+0x84);
    if(!manager||!Word(manager+0x10))return false;
    if(pin.kind==1){
        // Native Alien25FB20 cancels through2555C0: it resolves the exact
        // participant, dispatches its own paired release and enters phase6.
        // Preserve its alternate29B alignment branch and original cleanup.
        using CancelFn=void(__thiscall*)(void*);
        reinterpret_cast<CancelFn>(base+0x2555C0)(reinterpret_cast<void*>(pair.attackerAction));
        pair.cleanupSent=true;pair.cleanupAt=GetTickCount();return true;
    }
    if(twin::Active()&&!pair.endTold&&endsDropped.load()<Config::Get().pairedEndDrops){
        ++endsDropped;pair.cleanupSent=true;pair.cleanupAt=pair.endToldAt=GetTickCount();
        AIMP_INFO("npc paired: twin fault: the end of actor=%u's grab is not delivered",pin.actor.id);return true;}
    uint32_t message[9]{};
    using MakeFn=void* (__thiscall*)(void*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    using DispatchFn=void (__thiscall*)(void*,void*,uint32_t);
    reinterpret_cast<MakeFn>(base+0x249470)(message,pin.leaf,pin.parent,pair.victim.pair[0],pair.victim.pair[1],1,0,0,0,0,0);
    // Same factory+dispatcher as the original successful native mash threshold.
    // Delivery owns both releases, prompts and reservation cleanup.
    reinterpret_cast<DispatchFn>(base+0x254050)(reinterpret_cast<void*>(manager+0x10),message,0);
    pair.cleanupSent=true;pair.cleanupAt=pair.endToldAt=GetTickCount();return true;
}
// [net] death_rejoin: the host's Alien keeps its grab of the dead copy forever
// (twin alien_kill: attacker_action_current until the
// 75 s fallback); in retail a player's death reloads before that matters. After
// the kill has played (DeadCopyGrabMs) the Alien's own cancel releases it, as
// Break does for a living victim.
constexpr uint32_t DeadCopyGrabMs=6000;
bool CancelDeadCopyGrab(const Pin& pin,Pair& pair){
    if(pin.kind!=1||!DeadCopyVictim(pair)||!Attacker(pin,pair)||pair.cleanupSent||!(Word(pin.actor.body+0x33C)&0xffff))return false;
    const auto manager=Word(pair.attackerAction+0x84);
    if(!manager||!Word(manager+0x10))return false;
    using CancelFn=void(__thiscall*)(void*);
    __try{reinterpret_cast<CancelFn>(base+0x2555C0)(reinterpret_cast<void*>(pair.attackerAction));}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    pair.cleanupSent=true;pair.cleanupAt=GetTickCount();return true;
}
// The Alien's own cancel (2555C0) enters its release phase, which waits for the
// victim's side; a dead copy never answers (twin alien_kill:
// the attacker action stayed current, closing_native_owner_retained). Then the
// action's VT34 (16E0, the interruption the native producers use before a full
// transition) lets the Alien's own manager replace it; the copy's body is alive
// in memory until that happened (StillNative), so its destructor finds its partner.
constexpr uint32_t DeadCopyInterruptMs=2000;
bool InterruptAction(uintptr_t action){
    if(const auto on=endsRefusedOn.load();on&&on==GetCurrentThreadId())return false;
    if(Word(Word(action)+0x34)!=base+0x16E0)return false;
    using CancelFn=void(__thiscall*)(void*);
    __try{reinterpret_cast<CancelFn>(base+0x16E0)(reinterpret_cast<void*>(action));}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return true;
}
// The end of a kill whose victim is only down. Its action has taken the floor and the gravity from it (276047: +262, +267, +268) and gives them back only when it ends by
// itself (24ECA0); interrupted it leaves the body falling: the fall action EAC6C8, whose camera then looked down on the partner's own screen
// (0.65 rad). So they are given back first, the native way: it checks that the body is still the one it holds.
void GiveFloorBack(const Pair& pair){
    const auto v=uintptr_t(Word(pair.victim.body+0x36C));if(!v||Word(v)!=base+0xEAE690||Word(v+4)!=pair.victim.body)return;
    using GiveFn=void(__thiscall*)(void*);
    __try{reinterpret_cast<GiveFn>(base+0x24ECA0)(reinterpret_cast<void*>(v+0xA0));}__except(EXCEPTION_EXECUTE_HANDLER){}
}
// Host: the Alien's grab of the friend that the friend's game does not show (net/grab_shown.h). Its own cancel (2555C0) is no way out of it: that throws the victim
// down and then waits in phase 6 for an answer that does not come (17 s, until the level was left). Both halves are interrupted instead, as
// after a kill that has been shown: retail ends this attack by the same two bits (+8 |= 6) in the middle of any phase when its victim is gone (263E45, 2626C8).
// The destructor then gives both bodies their floor, their +297 and their reserved pair back; its own late kill (25B311) needs +E4 (no code
// that sets it was found), and it would be dropped by the ledger (Refuse).
void LetGoUnseen(const Pin& pin,Pair& pair,uint32_t now){
    GiveFloorBack(pair);ActivityRelease(pin,pair);      // the request is only ours after the test lever
    const auto v=uintptr_t(Word(pair.victim.body+0x36C));const bool held=v&&Word(v)==base+0xEAE690&&Word(v+4)==pair.victim.body&&Word(v+0x68)==pin.actor.body;
    const bool one=InterruptAction(pair.attackerAction),two=held&&InterruptAction(v);
    // Phase 6, as its own cancel sets it: over. With the end bits alone the attack's update ran once more in the same frame: in phase 1 it chose its blow and struck, and
    // the friend's copy lay in a hit nobody had dealt for 5 s. The gauge is raised only now for the same reason: 262670 asks it.
    if(one)*reinterpret_cast<volatile uint32_t*>(pair.attackerAction+0xE0)=6;
    Withdraw(pin.actor.body);unseenAt=now?now:1;
    pair.cleanupSent=pair.nativeCancelled=true;pair.cleanupAt=now;
    AIMP_INFO("npc paired: host Alien actor=%u action=%llu lets go of the friend, whose game does not show it, after %u ms (attacker %d, victim %d)",pin.actor.id,
        static_cast<unsigned long long>(pair.actionRevision),Since(now,pair.startedAt),one,two);
}
// Friend: the finishing move of the host is over here (FinishOver). Both halves are interrupted, nobody breaks out; `force`: by their end bits.
void EndFinisher(const Pin& pin,Pair& pair,bool force){
    const auto a=pair.attackerAction,v=uintptr_t(Word(pair.victim.body+0x36C));
    const bool there=Attacker(pin,pair),holds=v&&Word(v)==base+0xEAE278&&Word(v+4)==pair.victim.body&&Word(v+0xD0)==pin.actor.body;
    const auto over=[](uintptr_t action){__try{*reinterpret_cast<volatile uint8_t*>(action+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}};
    ActivityRelease(pin,pair);if(force){if(there)over(a);if(holds)over(v);}
    const bool one=there&&InterruptAction(a),two=holds&&InterruptAction(v);const auto now=GetTickCount();
    pair.cleanupSent=pair.endInterrupted=pair.downInterrupted=true;if(!pair.cleanupAt)pair.cleanupAt=now;pair.endToldAt=now;
    AIMP_INFO("npc paired: replica actor=%u action=%llu: the finishing move is over here after %u ms%s (attacker %d, victim %d)",pin.actor.id,
        static_cast<unsigned long long>(pair.actionRevision),Since(now,pair.startedAt),force?", forced":"",one,two);
}
bool InterruptDeadCopyGrab(const Pin& pin,Pair& pair){
    if(pin.kind!=1||!DeadCopyVictim(pair)||!Attacker(pin,pair)||pair.deadCopyInterrupted)return false;
    pair.deadCopyInterrupted=true;
    return InterruptAction(pair.attackerAction);
}
void ReleaseHold(Pair& pair){
    if(pair.held){
        // A revoked network inbox can still retain this exact native body.
        // Never release a hold on a replacement player context.
        if(ExactPlayer(pair.victim))FullPlayerRemotePairedHold(false);
        pair.held=false;
    }
}
void CommitEvent(Row& r,const Event& event){
    r.applied=event;
    if(r.eventCount&&r.events[r.eventHead].event.eventSequence==event.eventSequence){r.eventHead=(r.eventHead+1)%EventCount;--r.eventCount;}
}
// Host, in the health commit (native_health_sync.cpp), with the blow's own attacker: a grab has killed the friend's copy. True: that waits for the friend's word.
bool KeepsOutcome(uintptr_t victim,uintptr_t by){
    if(!base||!CountsWhenShown()||victim!=npc_unseen_gate::friendBody.load(std::memory_order_acquire)||spectate_gate::Shielded(victim)||Word(by)!=base+0xEF5D80)return false;
    const auto a=uintptr_t(Word(by+0x36C)),vt=a?uintptr_t(Word(a)):0;
    if(!a||Word(a+4)!=by||(vt!=base+0xEAE5D0&&vt!=base+0xEAE1B8)||Word(a+0x44)!=victim)return false;
    const grab_shown::Grab grab{by,a,Byte(a+0x19)};
    AcquireSRWLockExclusive(&pairLock);const Row* row=nullptr;
    for(const auto& r:rows)if(r.allocated&&r.host&&GenericRow(r.pin)&&r.pin.actor.body==by){row=&r;break;}
    const bool same=row&&row->pair.started&&row->pair.attackerAction==a&&row->pair.attackerSerial==grab.serial,waited=outcomes.Waits(by);
    const bool keeps=outcomes.Keeps(grab,row&&!row->closing,same&&ShownToFriend(*row),GetTickCount()),first=!waited&&outcomes.Waits(by);
    ReleaseSRWLockExclusive(&pairLock);
    if(first){++outcomesKept;if(PairedLogBudget())AIMP_INFO("npc paired: the grab of host actor=%u has killed the friend's copy; it counts when the friend's game shows it",Word(by+0x50));}
    return keeps;
}
} // namespace

bool NpcPairedNativeAvailable(){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    return ClonePlayerAttackSelectorReady()&&CloneStruggleReady()&&Signatures();
}
void NpcPairedNativeInstall(){
    if(directorGate)return;
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    grab_gate::keeps.store(&KeepsOutcome,std::memory_order_release);
    // push edi; mov edi,[esp+0C]; test edi,edi; jne; xor al,al; pop edi; ret 8
    static const uint8_t entry[]={0x57,0x8B,0x7C,0x24,0x0C,0x85,0xFF,0x75,0x06,0x32,0xC0,0x5F,0xC2,0x08,0x00};
    // The two audited paired call sites (relative calls are not relocated).
    static const uint8_t enterCall[]={0xE8,0xDB,0x47,0x07,0x00},attachCall[]={0xE8,0xB9,0x10,0x07,0x00};
    uint8_t actual[sizeof(entry)]{};
    if(!Copy(base+0x2D4410,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry))||
       !Copy(base+0x25FC30,actual,sizeof(enterCall))||memcmp(actual,enterCall,sizeof(enterCall))||
       !Copy(base+0x263352,actual,sizeof(attachCall))||memcmp(actual,attachCall,sizeof(attachCall))){
        AIMP_WARN("npc paired: director gate signature mismatch; replica grabs of the local player stay native-refused");return;}
    directorGate=HookFunction(reinterpret_cast<void*>(base+0x2D4410),reinterpret_cast<void*>(&DirectorAllows),reinterpret_cast<void**>(&originalDirectorAllows));
    // push esi; mov esi,[esp+8]; mov eax,[esi+31C]; push edi; mov edi,ecx ... both ways out: ret 4 (378A13).
    static const uint8_t react[]={0x56,0x8B,0x74,0x24,0x08,0x8B,0x86,0x1C,0x03,0x00,0x00,0x57,0x8B,0xF9};
    const bool reactions=Copy(base+0x378940,actual,sizeof(react))&&!memcmp(actual,react,sizeof(react))&&
        HookFunction(reinterpret_cast<void*>(base+0x378940),reinterpret_cast<void*>(&React),reinterpret_cast<void**>(&originalReact));
    // push -1; push SEH 112C2E8 (relocated); mov eax,fs:[0]; push eax
    static const uint8_t counter[]={0x64,0xA1,0,0,0,0,0x50};
    const bool counters=Copy(base+0x2E5A90,actual,3)&&actual[0]==0x6A&&actual[1]==0xFF&&actual[2]==0x68&&Copy(base+0x2E5A97,actual,sizeof(counter))&&
        !memcmp(actual,counter,sizeof(counter))&&HookFunction(reinterpret_cast<void*>(base+0x2E5A90),reinterpret_cast<void*>(&Counters),reinterpret_cast<void**>(&originalCounters));
    AIMP_INFO("npc paired: director attack-permission gate installed=%d (2D4410 at 25FC30/263352, replica attackers of applied encounters only), reaction hook 378940=%d, counter hook 2E5A90=%d",directorGate,reactions,counters);
}
bool NpcPairedNativeAlienAvailable(){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // The Alien hook installer validates and owns the native cancel entry.
    return AlienPairedNativeAvailable()&&Signatures()&&
        Word(base+0xECC330+0x34)==base+0x2D60F0&&Word(base+0xEAE5D0+0x60)==base+0x26BDE0&&Word(base+0xEAE690+0x60)==base+0x275F10;
}
void NpcPairedNativeObserveRoster(const NpcPositionActor* actors,unsigned count,bool host){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    CathodeGuard execution;if(!execution.section)return;
    const auto now=GetTickCount();AcquireSRWLockExclusive(&pairLock);ReclaimClosed();
    for(auto& r:rows)if(GenericRow(r.pin))r.seen=false;
    for(unsigned i=0;i<count&&i<ActorCount;++i){
        // Paired grabs are species-specific (npc_kind.h): only kinds with a
        // replicated attacker/victim descriptor table get a row (both Androids'
        // EAE1B8/EAE278, the Alien's EAE5D0/EAE690). Every other generic kind
        // is never paired by this adapter.
        if(!npc_kind::For(actors[i].kind).pairedAttacker)continue;
        auto* r=Find(actors[i].path);
        if(r&&r->pin.legacyAlien)continue;   // the legacy Alien channel's own row
        if(r){r->seen=true;
            if(!Same(r->pin.actor,actors[i])||r->host!=host){Close(*r,"roster_lifetime_changed");
                if(!r->busy&&!(ActivityHeld(r->pair)&&Exact(r->pin))&&(!OwnsPair(*r)||!StillNative(r->pin,r->pair))){Reclaim(*r);r=nullptr;}else continue;
            }else{r->observedAt=now;continue;}
        }
        for(auto& candidate:rows)if(!candidate.allocated){r=&candidate;break;}
        if(!r)continue;Pin pin;if(!PinActor(actors[i],pin))continue;
        *r={};r->allocated=r->seen=true;r->host=host;r->pin=pin;r->observedAt=now;r->reason="ready";
    }
    for(auto& r:rows)if(r.allocated&&GenericRow(r.pin)&&!r.seen)Close(r,"roster_removed");
    ReleaseSRWLockExclusive(&pairLock);DrainReleased();
}
void NpcPairedNativeObserveAlien(const NpcPositionActor* actor,bool host){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    CathodeGuard execution;if(!execution.section)return;
    NpcPositionActor verified;AlienReplicaOwnerBinding binding;
    const bool present=actor&&AlienReplicaOwnerCapture(verified)&&Same(*actor,verified)&&
        (host||(AlienLifecycleNativeBinding(binding)&&Same(binding.actor,*actor)));
    Pin pin;const bool pinned=present&&PinAlien(*actor,verified,host?nullptr:&binding,pin);
    AcquireSRWLockExclusive(&pairLock);ReclaimClosed();
    for(auto& r:rows)if(r.allocated&&r.pin.legacyAlien){
        if(pinned&&Same(r.pin.actor,*actor)&&r.host==host&&!r.closing){r.observedAt=GetTickCount();ReleaseSRWLockExclusive(&pairLock);DrainReleased();return;}
        Close(r,"alien_lifetime_removed");
    }
    ReclaimClosed();
    if(pinned&&!Find(actor->path))for(auto& r:rows)if(!r.allocated){r={};r.allocated=r.seen=true;r.host=host;r.pin=pin;r.observedAt=GetTickCount();r.reason="alien_ready";break;}
    ReleaseSRWLockExclusive(&pairLock);DrainReleased();
}
namespace {
bool CaptureRow(Row* r,const NpcPositionActor& actor,uint32_t sampled=0){
    bool result=false;
    if(r&&r->host&&!r->closing&&!r->busy&&Same(r->pin.actor,actor)&&Exact(r->pin)){
        const auto action=Word(actor.body+0x36C);
        const bool grabs=action&&Word(action)==base+(r->pin.kind==1?0xEAE5D0:0xEAE1B8)&&Word(action+4)==actor.body;
        // The friend could not show this very grab: it is not offered again under a new number. It runs on here as it is.
        if(givenUp.Holds(actor.body,Life(actor),grabs?action:0,grabs?Byte(action+0x19):0)){r->reason="given_up_until_this_grab_ends";return false;}
        if(!grabs&&!strcmp(r->reason,"unsupported_or_unmapped_native_pair"))r->reason="ready";
        if(grabs){
            if(!r->pair.started||!Attacker(r->pin,r->pair)){
                Pair pair;Victim role=Victim::HostPlayer;
                bool mapped=ResolvePlayer(true,role,actor.generation,pair.victim)&&pair.victim.body==Word(action+0x44);
                if(!mapped){role=Victim::ClientPlayer;mapped=ResolvePlayer(true,role,actor.generation,pair.victim)&&pair.victim.body==Word(action+0x44);}
                pair.selector=Word(actor.body+0x34B4);const auto index=r->pin.kind==1?(Word(action+0x10A)&65535):Byte(action+0xE0);
                auto key=Descriptor(pair.selector,index,pair.descriptor,false);
                const auto held=Word(action+0x4C);
                if((r->pin.kind==7&&!Config::Get().npcHeavyJoeGrabs)||(Joe(r->pin)&&held&&Word(held+8)==4&&!Config::Get().npcFloorJoeGrabs)||
                   (Joe(r->pin)&&held&&npc_paired_descriptor::Finishes(Word(held+8))&&(!Config::Get().npcShowFinishingMove||role!=Victim::HostPlayer)))key=0;
                if(key&&held!=pair.descriptor&&r->pin.kind==1&&forgets.load()!=7&&npc_paired_descriptor::AlienEntry(base,pair.selector,held,Word)>=0)pair.descriptor=held;
                if(mapped&&key&&pair.descriptor==held&&BindAttacker(r->pin,pair)){
                    pair.started=true;pair.startedAt=GetTickCount();BindVictim(r->pin,pair);r->pair=pair;
                    r->source={};r->source.actionRevision=++nextRevision;r->pair.actionRevision=r->source.actionRevision;r->source.path=actor.path;r->source.incarnation=actor.id;
                    r->source.descriptorIndex=index;r->source.descriptorKey=key;r->source.kindMask=r->pin.kind==1?5:Word(pair.descriptor+8);r->source.victim=role;
                    r->mashNext=r->mashReceived=r->mashApplied=r->mashAcked=r->mashDispatched=0;r->incomingCount=r->outgoingCount=0;
                    LogDescriptor(pair.attached?"host grab started (victim attached)":"host grab started",r->pin,r->source,pair.descriptor);
                    LogManager("host attacker manager at start",actor.id,actor.body);
                    crash_record::Note("host grab started (actor, encounter)",actor.id,uint32_t(r->source.actionRevision));
                }else{
                    // Not a kind that is replicated (npc_paired_descriptor.h Holds): said once per attack. What is left is the finishing kill (2) of the
                    // host; against the friend it is a grapple (npc_copy_kill.h).
                    if(strcmp(r->reason,"unsupported_or_unmapped_native_pair")&&PairedLogBudget())
                        AIMP_INFO("npc paired: host attack of actor=%u is not sent: index %u, descriptor kind %u, victim %s, its action %06X",actor.id,unsigned(index),
                            Word(Word(action+0x4C)+8),!mapped?"unknown":role==Victim::ClientPlayer?"client":"host",
                            Word(Word(Word(action+0x44)+0x36C))>base?Word(Word(Word(action+0x44)+0x36C))-uint32_t(base):0u);
                    ++r->rejected;r->reason="unsupported_or_unmapped_native_pair";
                    // Whatever became of the encounter the friend was told of: it is over, and that is said now and again until the friend has answered.
                    if(r->source.actionRevision&&r->source.phase!=Phase::Ended){
                        r->source.phase=Phase::Ended;r->source.end=npc_paired::End::NativeBreak;r->lostAt=GetTickCount();
                        if(PairedLogBudget())AIMP_WARN("npc paired: host lost sight of its own grab actor=%u action=%llu (attack %06X goes on, index %u); the friend is told that it is over",
                            actor.id,static_cast<unsigned long long>(r->source.actionRevision),Word(action)-uint32_t(base),unsigned(index));}
                    result=r->source.actionRevision!=0;
                    // Whatever holds the friend without a picture there is let go, like a grab its game cannot show.
                    if(mapped&&role==Victim::ClientPlayer&&(Joe(r->pin)||GenericAlien(r->pin))&&(!result||Since(GetTickCount(),r->lostAt)>250)){pair.descriptor=held;
                        if(pair.descriptor&&BindAttacker(r->pin,pair)){if(result)Fault(*r);pair.started=true;pair.startedAt=GetTickCount();BindVictim(r->pin,pair);r->pair=pair;
                            NotShown(*r,0,"the friend's game has no picture of this attack");Close(*r,"no_picture_on_the_friend");return false;}}
                }
            }
            if(r->pair.started&&Attacker(r->pin,r->pair)&&r->source.phase!=Phase::Ended){
                if(r->pin.kind==1&&Word(action+0xE0)==6)r->pair.nativeCancelled=true;
                const bool wasAttached=r->pair.attached;
                BindVictim(r->pin,r->pair);r->source.phase=r->pair.attached?Phase::Active:Phase::Begin;r->source.end=npc_paired::End::Unknown;
                r->source.window=Joe(r->pin)&&r->pair.attached&&Byte(r->pair.attackerAction+0xBF)!=0;
                if(!wasAttached&&r->pair.attached&&r->source.phase==Phase::Active&&PairedLogBudget())
                    AIMP_INFO("npc paired: host victim attached actor=%u action=%llu after %ums",actor.id,
                        static_cast<unsigned long long>(r->source.actionRevision),GetTickCount()-r->pair.startedAt);
                r->reason=r->pair.attached?"host_reciprocal_pair":"host_attacker_waiting_victim";result=true;
            }
        }else if(r->source.actionRevision){
            if(r->source.phase!=Phase::Ended){r->source.phase=Phase::Ended;
                uint32_t attackerHealth=0,victimHealth=0;
                // Either participant's authoritative HP0 owns death cleanup.
                // A missing read or replaced victim is not a death outcome;
                // never classify through the next actor at a reused address.
                const bool attackerDead=Exact(r->pin)&&Read(actor.body+0x33C,&attackerHealth)&&!(attackerHealth&0xffff);
                const bool victimDead=ExactPlayer(r->pair.victim)&&Read(r->pair.victim.body+0x33C,&victimHealth)&&!(victimHealth&0xffff);
                r->source.end=attackerDead||victimDead?npc_paired::End::Dead:
                    r->pin.kind==1?(r->pair.nativeCancelled?npc_paired::End::NativeBreak:r->pair.nativeCompleted?npc_paired::End::NativeComplete:npc_paired::End::Unknown):
                    Breaking(actor.body,r->pair.victim.body)||Breaking(r->pair.victim.body,actor.body)?npc_paired::End::NativeBreak:npc_paired::End::Unknown;
                if(PairedLogBudget())
                    AIMP_INFO("npc paired: host grab ended actor=%u action=%llu end=%u attached=%d attackerHP=%u victimHP=%u attackerAction=%06X victimAction=%06X ms=%u",
                        actor.id,static_cast<unsigned long long>(r->source.actionRevision),unsigned(r->source.end),r->pair.attached,
                        attackerHealth&0xffff,victimHealth&0xffff,Word(action)>base?Word(action)-uint32_t(base):0u,
                        Word(Word(r->pair.victim.body+0x36C))>base?Word(Word(r->pair.victim.body+0x36C))-uint32_t(base):0u,
                        GetTickCount()-r->pair.startedAt);}
            result=true;
        }
        if(result){if(r->pin.legacyAlien)Journal(*r,sampled);else{
            r->source.eventSequence=++r->sourceSequence;if(!r->source.eventSequence)r->source.eventSequence=++r->sourceSequence;
            r->source.sampleTimeMs=GetTickCount();npc_paired_journal::Note(r->journal,r->source);}}
    }
    return result;
}
}
bool NpcPairedNativeCapture(const NpcPositionActor& actor,Event& out,Event* open){
    out={};if(open)*open={};CathodeGuard execution;
    AcquireSRWLockExclusive(&pairLock);auto* r=Find(actor.path);
    const bool current=execution.section&&CaptureRow(r,actor);bool result=false;
    // The legacy Alien channel pops its immutable journal (Captured); the generic
    // NPC channel sends the latest state of a generic row until acknowledged.
    if(const auto* s=Source(actor)){if(!sourceOverflow&&!s->failed&&s->count){out=s->events[0];result=true;}}
    else if(current&&forgets.load()==5&&Joe(r->pin)&&r->pair.victim.remote&&r->pair.attached&&Since(GetTickCount(),r->pair.attachedAt)>1000)result=false;
    else if(current&&GenericRow(r->pin)){out=r->source;result=true;if(open)npc_paired_journal::OpenFor(r->journal,out,*open);}
    ReleaseSRWLockExclusive(&pairLock);return result;
}
void NpcPairedNativeCaptured(const NpcPositionActor& actor,uint64_t revision,uint32_t sequence){
    AcquireSRWLockExclusive(&pairLock);auto* s=Source(actor);
    if(s&&s->count&&s->events[0].actionRevision==revision&&s->events[0].eventSequence==sequence){
        for(unsigned i=1;i<s->count;++i)s->events[i-1]=s->events[i];--s->count;
    }
    ReleaseSRWLockExclusive(&pairLock);
}
bool NpcPairedNativeSourceFailed(const NpcPositionActor& actor){
    AcquireSRWLockShared(&pairLock);const auto* s=Source(actor);auto* r=Find(actor.path);
    const bool exact=r&&r->host&&r->pin.legacyAlien&&Same(r->pin.actor,actor)&&Exact(r->pin);
    const bool failed=sourceOverflow||(s&&(s->failed||(!s->terminalDepth&&s->current.phase!=Phase::Ended&&(s->lost||!exact))));
    ReleaseSRWLockShared(&pairLock);return failed;
}
bool NpcPairedNativeEnrollSourceAlien(const NpcPositionActor& actor){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    CathodeGuard execution;if(!execution.section)return false;
    NpcPositionActor verified;Pin pin;uint32_t action=0,actionType=0;uint8_t paired=0;
    if(!AlienReplicaOwnerCapture(verified)||!PinAlien(actor,verified,nullptr,pin)||
       !Copy(actor.body+0x297,&paired,1)||paired||!Read(actor.body+0x36C,&action)||
       (action&&(!Read(action,&actionType)||actionType==base+0xEAE5D0||actionType==base+0xEAE690||actionType==base+0xEAE4B8)))return false;
    AcquireSRWLockExclusive(&pairLock);
    bool ready=!sourceOverflow;auto* row=Find(actor.path);
    if(row)ready=ready&&row->host&&row->pin.legacyAlien&&Same(row->pin.actor,actor)&&Exact(row->pin)&&
        !row->busy&&!row->closing&&!row->faulted&&!row->pair.failed&&!row->pair.held&&
        !row->eventCount&&!row->incomingCount&&!row->outgoingCount&&
        (!row->pair.started||row->pair.finished)&&
        (!row->source.actionRevision||(row->source.phase==Phase::Ended&&row->source.end!=npc_paired::End::Unknown));
    for(const auto& terminal:terminals)if(terminal.token&&Same(terminal.actor,actor))ready=false;
    for(unsigned i=0;i<faultCount;++i)if(faults[(faultHead+i)%ActorCount].legacy)ready=false;
    for(const auto& source:sources)if(Same(source.actor,actor)){
        if(source.failed||source.lost||source.terminalDepth||
           (source.current.actionRevision&&(source.current.phase!=Phase::Ended||source.current.end==npc_paired::End::Unknown))||
           (source.count&&!source.current.actionRevision))ready=false;
    }
    if(ready){
        for(auto& source:sources)if(Same(source.actor,actor))source={};
        // Otherwise CaptureRow would immediately re-journal the old End as the
        // first event of the new recording. This is completed bookkeeping only;
        // no native action, player hold, descriptor or callback is dispatched.
        if(row){row->source={};row->sourceSequence=0;row->pair={};}
    }
    ReleaseSRWLockExclusive(&pairLock);return ready;
}
void NpcPairedNativeClearSourceAlien(){
    AcquireSRWLockExclusive(&pairLock);for(auto& s:sources)s={};sourceOverflow=false;ReleaseSRWLockExclusive(&pairLock);
}
void NpcPairedNativeSourceDeath(uintptr_t body,uint32_t id,uint32_t generation){
    // The caller pins before the actual native HP0 commit and validates the
    // same Character afterward. Do not chase a registry or read a replacement.
    AcquireSRWLockExclusive(&pairLock);
    for(auto& s:sources)if(s.actor.body&&s.current.actionRevision&&s.current.phase!=Phase::Ended&&
        ((s.actor.body==body&&s.actor.id==id&&s.actor.generation==generation)||
         (s.victim.body==body&&s.victim.id==id&&s.victim.generation==generation)))JournalEnd(s,npc_paired::End::Dead);
    ReleaseSRWLockExclusive(&pairLock);
}
void NpcPairedNativeSourceStarted(uintptr_t body,uint32_t beganAt){
    AcquireSRWLockExclusive(&pairLock);
    for(auto& r:rows)if(r.allocated&&r.host&&r.pin.kind==1&&r.pin.actor.body==body&&!r.busy){
        CaptureRow(&r,r.pin.actor,beganAt);
        // Native action entry can itself commit death before2DC310 returns.
        // The source action was just captured from the real constructed pair;
        // preserve that observed HP0 after the Begin instead of waiting a poll.
        if(r.pair.started&&Exact(r.pin)&&ExactPlayer(r.pair.victim)&&
           (!(Word(body+0x33C)&0xffff)||!(Word(r.pair.victim.body+0x33C)&0xffff)))
            if(auto* s=Source(r.pin.actor))JournalEnd(*s,npc_paired::End::Dead);
        break;
    }
    ReleaseSRWLockExclusive(&pairLock);
}
bool NpcPairedNativeSubmit(const NpcPositionActor& actor,const npc_position::Epoch& epoch,const Event& event,uint32_t receivedAt){
    npc_paired::Packet packet;packet.epoch=epoch;packet.event=event;
    if(!npc_paired::Valid(packet)||epoch.clientGeneration!=actor.generation||!npc_position_native::SamePath(actor.path,event.path))return false;
    CathodeGuard execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&pairLock);auto* r=Find(actor.path);bool accepted=false;
    if(r&&!r->host&&!r->closing&&Same(r->pin.actor,actor)&&Exact(r->pin)&&AttackKind(r->pin,event.kindMask)&&
       (r->pin.kind==1||event.end!=npc_paired::End::NativeComplete)){
        if(event.phase!=Phase::Ended)r->heardAt=receivedAt;
        if(refused.Holds(actor.body,Life(actor),epoch.hostNonce,event.actionRevision)){++r->rejected;r->reason="encounter_given_up_here";}
        else if(r->epoch.Valid()&&!(r->epoch==epoch)){Close(*r,"authority_changed");}
        else if(r->pair.failed){++r->rejected;}
        else if(event.eventSequence==r->applied.eventSequence&&npc_paired::SameAction(event,r->applied)&&event.phase==r->applied.phase)accepted=true;
        else{
            for(unsigned i=0;i<r->eventCount;++i){const auto& queued=r->events[(r->eventHead+i)%EventCount].event;
                if(event.eventSequence==queued.eventSequence&&npc_paired::SameAction(event,queued)&&event.phase==queued.phase)accepted=true;}
            if(!accepted&&static_cast<int32_t>(event.eventSequence-r->lastReceivedSequence)>0){
                const Event* previous=r->eventCount?&r->events[(r->eventHead+r->eventCount-1)%EventCount].event:
                    r->applied.actionRevision?&r->applied:nullptr;
                const bool same=previous&&npc_paired::SameAction(event,*previous);
                const bool newAction=!previous||(!same&&event.actionRevision>previous->actionRevision&&previous->phase==Phase::Ended&&!StillNative(r->pin,r->pair));
                // The host moves a row to a newer action only once its previous
                // attacker action is gone (CaptureRow), so a newer encounter also
                // ends an earlier one whose End it never sent: a grab attempt that
                // missed and was replaced between two captures (host action 1 -> 2 in 1.2 s, no End).
                // The Tick ends it natively before the new Begin: cancelled if it never attached, else broken off.
                const bool superseding=previous&&!same&&event.actionRevision>previous->actionRevision&&
                    previous->phase!=Phase::Ended&&event.phase!=Phase::Ended&&
                    (!r->pair.started||r->pair.finished||r->pair.actionRevision==previous->actionRevision);
                if((same&&uint8_t(event.phase)>=uint8_t(previous->phase))||(newAction&&event.phase!=Phase::Ended)||superseding){
                    if(superseding){r->eventCount=0;++r->superseded;} // the earlier encounter's queued states end with it
                    // Pin the executing head. Coalesce only a later unsent state
                    // of the same phase; End can never erase a pending Begin.
                    if(r->eventCount>1&&same&&event.phase==previous->phase){
                        r->events[(r->eventHead+r->eventCount-1)%EventCount]={event,receivedAt};accepted=true;
                    }else if(r->eventCount<EventCount){r->events[(r->eventHead+r->eventCount)%EventCount]={event,receivedAt};++r->eventCount;accepted=true;}
                    if(accepted){r->epoch=epoch;r->lastReceivedSequence=event.eventSequence;++r->received;r->reason="queued";}
                }
            }
            if(!accepted){++r->rejected;r->reason="out_of_order_or_missed_native_encounter";}
        }
    }
    ReleaseSRWLockExclusive(&pairLock);return accepted;
}
// Replica: its body, or its victim's, still in a grab that no encounter of this row holds any more (net/npc_paired_leftover.h).
namespace {
std::atomic<bool> leavesLeftovers{false};std::atomic<uint32_t> leftoversEnded{0};
// Not in the row: the host goes on grabbing, no Begin can start in a body that is still in its last grab, and each that expires retires the row
// (grab_forgotten_host: a Joe and the copy in their break for 20 s, every later grab lost). Used only inside CathodeGuard.
struct Left {uintptr_t body=0,victim=0;uint32_t generation=0,seen=0;npc_paired::Leftover attacker,held,reserved,activity;npc_paired::Spent spent;};
constexpr uint32_t ActivityIdleMs=100;
// The Joe's answer takes some frames in retail; the host's Begin (one way of the link later) takes the row out by itself.
constexpr uint32_t ReservationIdleMs=250;
Left lefts[ActorCount];
Left& LeftOf(const Pin& pin,uint32_t now){
    Left* at=nullptr;for(auto& l:lefts)if(l.body==pin.actor.body&&l.generation==Life(pin.actor))at=&l;
    if(!at){at=&lefts[0];for(auto& l:lefts){if(!l.body){at=&l;break;}if(uint32_t(now-l.seen)>uint32_t(now-at->seen))at=&l;}*at={};at->body=pin.actor.body;at->generation=Life(pin.actor);}
    at->seen=now;return *at;
}
// The preview of a stagger that the host's Joe does not share any more.
void EndStagger(const Pin& pin,uint32_t now){
    npc_stagger::Host host;host.known=NpcReplicaNativeHostPlace(pin.actor,host.apart,host.paired);
    const auto body=pin.actor.body,a=uintptr_t(Word(body+0x36C));bool ends=false;
    AcquireSRWLockExclusive(&staggerLock);
    Stagger* at=nullptr;for(auto& s:staggers)if(s.body==body)at=&s;
    if(!at)for(auto& s:staggers)if(!s.body||now-s.at>2000){at=&s;break;}
    if(at){if(at->body!=body||at->life!=Life(pin.actor)){*at={};at->body=body;at->life=Life(pin.actor);}
        at->at=now;at->host=host;ends=at->preview.Ends(host,now);}
    ReleaseSRWLockExclusive(&staggerLock);
    if(ends&&a&&Word(a)==base+0xEAE3F8&&Word(a+4)==body&&!(Byte(a+8)&6)&&InterruptAction(a))++staggersEnded;
}
// Is a request for mode 5 (type 5) in one of the movement manager's two lists?
bool AsksForActivity(uintptr_t body){
    const auto manager=body+0x2CD0;
    for(unsigned list=0;list<2;++list){
        const auto sentinel=Word(manager+4+list*12),count=Word(manager+8+list*12);auto node=sentinel?Word(sentinel):0;
        for(unsigned i=0;i<count&&i<64&&node&&node!=sentinel;++i){if(Word(Word(node+8)+0x10)==5)return true;node=Word(node);}
    }
    return false;
}
// Mode 5 of the movement manager, left behind by a grab that a stagger (or the end of a walk) replaced. Its request is gone, but 287AF0 lets nobody out of
// mode 5 before the current action carries an end bit (+8 & 6), and the request's own stop (2799F0) sets them only on the grab itself. Retail's next
// producer cancels the action first (319EC4: VT34 = 16E0); a replica has none, so the Joe stood where it was for as long as 15 s, out of the reach of
// steering and corrections, and every Begin of its next grabs was refused (all 13 "replica_dead").
void EndActivityMode(const Pin& pin,Left& left,uint32_t now){
    const auto body=pin.actor.body,a=uintptr_t(Word(body+0x36C));
    bool stuck=Joe(pin)&&Word(body+0x2CF0)==5&&(Word(body+0x33C)&0xffff)&&a&&Word(a+4)==body&&!(Byte(a+8)&6)&&
        Word(a)!=base+0xEADB58&&!npc_paired::UsesReservation(Word(a)-uint32_t(base))&&!PlayerHidingKillNativeOwns(pin.actor);
    if(stuck&&AsksForActivity(body))stuck=false;
    if(!left.activity.Due(stuck?a:0,stuck?Byte(a+0x19):uint8_t(0),now,ActivityIdleMs))return;
    const auto vt=Word(a)-uint32_t(base);const bool done=InterruptAction(a);const auto n=++activitiesEnded;
    if(n<=20||n%100==0)AIMP_INFO("npc paired: replica actor=%u was kept in its last grab's movement mode by %06X; %s (%u so far)",pin.actor.id,vt,done?"ended":"refused",n);
}
// 25FC80 (thiscall action, uint32; ret 4) builds idle in place of the body's action, as 287690 has it done for every NPC that comes to mode 1 (28782F, 2879A6:
// the argument is the manager's +31C). The old action's destructor gives the pair back.
// runs: a grab of this row that the host has not ended. Its attack action can carry an end bit for a moment and goes on all the same; replaced then, the grab
// was over here 0.3 to 0.5 s after it held, and the host's went on (3 of 220). Only its break is ever replaced on its own.
bool IdleInPlace(uintptr_t body,uintptr_t a){
    if(const auto on=endsRefusedOn.load();on&&on==GetCurrentThreadId())return false;
    static const uint8_t entry[]={0x64,0xA1,0,0,0,0,0x50};uint8_t actual[sizeof(entry)]{};
    if(!Copy(base+0x25FC87,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry)))return false;
    const auto mode=Word(body+0x2CF0);using IdleFn=void(__thiscall*)(void*,uint32_t);
    __try{reinterpret_cast<IdleFn>(base+0x25FC80)(reinterpret_cast<void*>(a),Word(body+0x2CD0+0x31C));}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    // Out of mode 5 the manager lets only an action that is over (287AF0); mode 1 keeps an idle it finds (287690).
    if(const auto idle=uintptr_t(Word(body+0x36C));mode==5&&idle&&Word(idle+4)==body&&!(Byte(idle+8)&6))InterruptAction(idle);
    return true;
}
// LetGoUnseen, 0.4 s later and either half still there: an action that is over stays a body's action until its manager is asked for something.
void FinishUnseen(const Pin& pin,Pair& pair){
    const auto over=[](uintptr_t action){__try{*reinterpret_cast<volatile uint8_t*>(action+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}};
    const auto v=uintptr_t(Word(pair.victim.body+0x36C));const bool held=v&&Word(v)==base+0xEAE690&&Word(v+4)==pair.victim.body&&Word(v+0x68)==pin.actor.body;
    bool one=false,two=false;
    if(Attacker(pin,pair)){over(pair.attackerAction);one=IdleInPlace(pin.actor.body,pair.attackerAction);}
    if(held&&uintptr_t(Word(pair.victim.body+0x36C))==v&&Word(v)==base+0xEAE690){over(v);two=pair.leftIdles?IdleInPlace(pair.victim.body,v):InterruptAction(v);}
    if(pair.leftIdles++<3)AIMP_WARN("npc paired: host Alien actor=%u did not leave its attack on the friend by itself: idle in its place (attacker %d, victim %d)",pin.actor.id,one,two);
}
void EndSpent(const Pin& pin,Left& left,uint32_t now,bool runs){
    const auto body=pin.actor.body,a=uintptr_t(Word(body+0x36C));const auto vt=a?Word(a)-uint32_t(base):0u;
    const bool grab=a&&Word(a+4)==body&&((vt==0xEAE1B8&&!runs)||vt==0xEAE4B8)&&(Word(body+0x33C)&0xffff)&&!PlayerHidingKillNativeOwns(pin.actor);
    const auto mode=Word(body+0x2CF0);
    if(!left.spent.Due(grab?a:0,Byte(a+0x19),Byte(a+8),mode,mode==5&&grab&&AsksForActivity(body),now)||!IdleInPlace(body,a))return;
    left.spent={};++spentEnded;
}
void EndLeftover(const Pin& pin,Left& left,uint32_t now){
    const auto alive=[](uintptr_t body){return body&&Word(body)==base+0xEF5D80&&(Word(body+0x33C)&0xffff)!=0;};
    const auto a=Word(pin.actor.body+0x36C),vt=a?Word(a):0;const bool breaks=vt==base+0xEAE4B8;
    const bool grabs=a&&Word(a+4)==pin.actor.body&&(pin.kind==1?vt==base+0xEAE5D0:vt==base+0xEAE1B8||breaks);
    if(grabs&&!breaks)left.victim=Word(a+0x44);
    else if(grabs&&!left.victim){                       // the break names its partner by script pair only
        const auto own=npc_position_native::NativePlayer(base,Read);FullPlayerNativeContext copy;
        if(own&&StoredPair(a+0x6C,own))left.victim=own;
        else if(FullPlayerCopyContext(copy,false)&&copy.body&&StoredPair(a+0x6C,copy.body))left.victim=copy.body;
    }
    // A death has its own cleanup and its own time.
    const bool living=alive(pin.actor.body)&&(!left.victim||alive(left.victim))&&!PlayerHidingKillNativeOwns(pin.actor);
    if(left.attacker.Due(grabs&&living?a:0,Byte(a+0x19),now,breaks?npc_paired::Leftover::kBreakMs:npc_paired::Leftover::kAttackerMs)){
        // As its victim breaks free in retail: that lets both go. The bare cancel of one action alone left a Joe in it that held the copy
        // (grab_forgotten_host, three times), so it is only what comes after.
        Pair both;both.selector=Word(pin.actor.body+0x34B4);both.attackerAction=a;both.attackerSerial=Byte(a+0x19);both.descriptor=breaks?0:Word(a+0x4C);
        const bool broke=!breaks&&(left.attacker.tries&1)&&ResolvePlayer(false,left.victim==npc_position_native::NativePlayer(base,Read)?Victim::ClientPlayer:Victim::HostPlayer,pin.actor.generation,both.victim)&&
            both.victim.body==left.victim&&Break(pin,both);
        const bool done=broke||InterruptAction(a);++leftoversEnded;
        AIMP_INFO("npc paired: replica actor=%u still in its attack (%06X) without an encounter, try %u; %s",pin.actor.id,vt-uint32_t(base),left.attacker.tries,broke?"broken off":done?"cancelled":"refused");
    }
    const auto v=!grabs&&living&&left.victim?Word(left.victim+0x36C):0,vv=v?Word(v):0;
    const bool held=v&&Word(v+4)==left.victim&&(Breaking(left.victim,pin.actor.body)||
        (pin.kind==1?vv==base+0xEAE690&&Word(v+0x68)==pin.actor.body:vv==base+0xEAE278&&Word(v+0xD0)==pin.actor.body));
    if(left.held.Due(held?v:0,Byte(v+0x19),now,npc_paired::Leftover::kVictimMs)){
        const bool done=InterruptAction(v);++leftoversEnded;
        AIMP_INFO("npc paired: the victim of replica actor=%u was still held (%06X) after it let go; %s",pin.actor.id,vv-uint32_t(base),done?"ended":"end refused");
    }
    if(!grabs&&!held)left.victim=0;
    // Without this a player's next swings at that Joe would come to nothing as well: 27B720 finds the pair reserved and strikes nobody.
    uintptr_t row=0;const bool unused=!grabs&&!held&&!PlayerHidingKillNativeOwns(pin.actor)&&ReservationOf(pin.leaf,pin.parent,&row)==Reservation::Unused;
    if(left.reserved.Due(unused?row:0,0,now,ReservationIdleMs))FreeReservation(pin.leaf,pin.parent,"after a swing");
    if(!grabs&&!held)EndActivityMode(pin,left,now);
}
}
namespace {
// Host: a player in the action of one struck by a Joe's counter-blow (EADF28, 4.5 to 5.3 s). The friend's copy must not get there (Counters).
struct StruckWatch {uintptr_t action=0;uint8_t serial=0;uint32_t since=0;} struckWatch[2];
void WatchStruck(uint32_t now){
    FullPlayerNativeContext copy;const uintptr_t bodies[2]={npc_position_native::NativePlayer(base,Read),FullPlayerCopyContext(copy,false)?uintptr_t(copy.body):0};
    for(unsigned i=0;i<2;++i){auto& w=struckWatch[i];const auto body=bodies[i],a=body?uintptr_t(Word(body+0x36C)):0;
        const bool in=a&&Word(a)==base+0xEADF28&&Word(a+4)==body;
        if(w.action&&(!in||a!=w.action||Byte(a+0x19)!=w.serial)){
            if(PairedLogBudget())AIMP_INFO("npc paired: %s was struck by a Joe's counter-blow for %u ms",i?"the friend's copy":"the own player",Since(now,w.since));w={};}
        if(in&&!w.action)w={a,Byte(a+0x19),now};
    }
}
// The course of an Alien's grab on either machine: a line whenever one of its halves changes, 40 for one grab at most.
void TraceAlien(const Pin& p,const Pair& pair,bool host,uint32_t now){
    struct Seen {uintptr_t body=0;uint64_t action=0;uint32_t key[4]{};unsigned lines=0;};static Seen seen[2];
    if(p.kind!=1||!pair.started||pair.finished)return;
    Seen* s=&seen[0];for(auto& x:seen)if(x.body==p.actor.body)s=&x;if(s->body!=p.actor.body&&seen[0].body&&!seen[1].body)s=&seen[1];
    if(s->body!=p.actor.body||s->action!=pair.actionRevision){*s={};s->body=p.actor.body;s->action=pair.actionRevision;}
    const auto a=uintptr_t(pair.attackerAction),v=uintptr_t(Word(pair.victim.body+0x36C));const bool grabbed=v&&Word(v)==base+0xEAE690;
    const uint32_t vt=Word(v)>base?Word(v)-uint32_t(base):0u;const auto fade=base+0x15D0970;
    const uint32_t match=grabbed?(uint32_t(Word(v+0xB0)==a)|uint32_t(Variant(p,pair,Word(v+0xB4)))<<1|uint32_t(Word(v+0x68)==p.actor.body)<<2|uint32_t(Word(v+0x6C)==p.actor.id)<<3|
        uint32_t(Word(v+4)==pair.victim.body)<<4):0u;
    const uint32_t key[4]={vt,uint32_t(Attacker(p,pair))|match<<1|uint32_t(pair.attached)<<8|Word(pair.victim.body+0x297)<<24,
        grabbed?(Word(v+0x78)&15)|uint32_t(Byte(v+0xD8))<<4|uint32_t(Byte(v+0xDA))<<5|uint32_t(Byte(v+0xDB))<<6|uint32_t(Byte(v+8))<<8:0u,
        (Word(a+0xE0)&15)|uint32_t(Byte(a+8))<<4|uint32_t(npc_paired_descriptor::AlienEntry(base,pair.selector,Word(a+0x4C),Word)&31)<<20|(pair.victim.remote?0u:(Word(fade+0x1B44)&15)<<16)};
    if(!memcmp(key,s->key,sizeof(key))||++s->lines>40)return;memcpy(s->key,key,sizeof(key));if(!PairedLogBudget())return;
    AIMP_INFO("npc paired: alien grab on the %s, actor=%u action=%llu at %u ms: victim %s %06X flags %02X part %u killed %u nonlethal %u fades %u, match %02X, paired %u, down %d; attacker mine %d phase %u flags %02X variant %d; fade %u %.2f",
        host?"host":"friend",p.actor.id,static_cast<unsigned long long>(pair.actionRevision),Since(now,pair.startedAt),pair.victim.remote?"copy":"own",vt,grabbed?Byte(v+8):0,
        grabbed?Word(v+0x78):0,grabbed?Byte(v+0xD8):0,grabbed?Byte(v+0xDA):0,grabbed?Byte(v+0xDB):0,match,Byte(pair.victim.body+0x297),int(spectate_gate::Shielded(pair.victim.body)),
        int(Attacker(p,pair)),Word(a+0xE0),Byte(a+8),npc_paired_descriptor::AlienEntry(base,pair.selector,Word(a+0x4C),Word),Word(fade+0x1B44),[&]{float f=0;const auto w=Word(fade+0x1B48);memcpy(&f,&w,4);return double(f);}());
}
}
bool NpcPairedNativeHolds(uintptr_t body){
    AcquireSRWLockShared(&pairLock);bool holds=false;
    for(const auto& r:rows)holds=holds||(body&&r.allocated&&r.pair.started&&!r.pair.finished&&r.pair.victim.body==body&&!Finisher(r.pin,r.pair));
    ReleaseSRWLockShared(&pairLock);return holds;
}
// This machine's own player is only down, yet it reacts as if it died (EAC340: 24B060 lays the body down, nothing in it ends): the blow of a vent's trap comes from the Alien
// (A430 -> 3D0C10) and from the vent's script in one moment (it could not be set down beside its partner and had no hands).
bool NpcPairedNativeEndOwnDying(uintptr_t body,bool force){
    const auto a=body?uintptr_t(Word(body+0x36C)):0;
    if(!base||!a||Word(a)!=base+0xEAC340||Word(a+4)!=body||!(Word(body+0x33C)&0xffff))return false;
    bool done=false;
    if(force){__try{*reinterpret_cast<volatile uint8_t*>(a+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}done=IdleInPlace(body,a);}else done=InterruptAction(a);
    AIMP_INFO("npc paired: this player is only down, yet in the reaction to a deadly blow: %s%s",force?"idle in its place":"ended",done?"":" (refused)");
    return true;
}
bool NpcPairedNativeEndLeftKill(uintptr_t body,bool force){
    const auto v=body?uintptr_t(Word(body+0x36C)):0;const auto kind=v?Word(v)-uint32_t(base):0u;
    if(!base||!v||Word(v+4)!=body||(kind!=0xEAE690&&kind!=0xEAE278&&kind!=0xEADE68))return false;
    const auto by=kind==0xEADE68?0:uintptr_t(Word(v+(kind==0xEAE690?0x68:0xD0)));auto a=by&&Word(by)==base+0xEF5D80?uintptr_t(Word(by+0x36C)):0;
    if(a&&(Word(a+4)!=by||Word(a+0x44)!=body||(Word(a)!=base+0xEAE5D0&&Word(a)!=base+0xEAE1B8)))a=0;
    const auto over=[](uintptr_t action){__try{*reinterpret_cast<volatile uint8_t*>(action+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}};
    if(!force&&kind==0xEAE690){            // the floor and the gravity its action took (276047), as in GiveFloorBack
        using GiveFn=void(__thiscall*)(void*);__try{reinterpret_cast<GiveFn>(base+0x24ECA0)(reinterpret_cast<void*>(v+0xA0));}__except(EXCEPTION_EXECUTE_HANDLER){}}
    const auto attack=a?Word(a)-uint32_t(base):0u;bool one=false,two=false;
    if(a){if(force){over(a);one=IdleInPlace(by,a);}else one=InterruptAction(a);}
    if(uintptr_t(Word(body+0x36C))==v){if(force)over(v);two=InterruptAction(v);}
    AIMP_WARN("npc paired: this player is still in the grab that downed it and nobody ends that: %s (attacker %06X %d, victim %06X %d)",force?"forced to its end":"cut short",attack,one,kind,two);
    return true;
}
// The reaction to a deadly blow (EAC340: 24B060 lays the body down, nothing in it ends) on the copy of a player that is only down (spectate.cpp dyingCopy).
bool NpcPairedNativeEndDeathReaction(uintptr_t body,bool force){
    const auto a=body?uintptr_t(Word(body+0x36C)):0;
    if(!base||!a||Word(a)!=base+0xEAC340||Word(a+4)!=body||!(Word(body+0x33C)&0xffff))return false;
    bool done=false;
    if(force){__try{*reinterpret_cast<volatile uint8_t*>(a+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}done=IdleInPlace(body,a);}else done=InterruptAction(a);
    AIMP_INFO("npc paired: the partner's copy is only down, yet in the reaction to a deadly blow: %s%s",force?"idle in its place":"ended",done?"":" (refused)");
    return true;
}
bool NpcPairedNativeStartDeathReaction(uintptr_t body){
    static const uint8_t entry[]={0x56,0x8B,0x74,0x24,0x08,0x8B,0x8E,0x6C,0x03,0,0,0x80,0x79,0x1A,0x0E};uint8_t actual[sizeof(entry)]{};
    if(!twin::Active()||!base||!body||!Word(body+0x36C)||!Copy(base+0x378D00,actual,sizeof(entry))||memcmp(actual,entry,sizeof(entry)))return false;
    using ReactFn=void(__stdcall*)(void*);__try{reinterpret_cast<ReactFn>(base+0x378D00)(reinterpret_cast<void*>(body));}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    const auto a=uintptr_t(Word(body+0x36C));const bool on=a&&Word(a)==base+0xEAC340;
    AIMP_INFO("npc paired: twin: the reaction to a deadly blow %s on the partner's downed copy",on?"runs":"was refused");return on;
}
const char* NpcPairedNativeForget(int mode){forgets=mode;twinFriendInVent=mode==12;leavesLeftovers=false;return "paired_forget_set";}
void NpcPairedNativeTick(uintptr_t actor){
    if(!base)return;
    CathodeGuard execution;if(!execution.section)return;
    Row* row=nullptr;Pin pin;Pair pair;Pending pending;bool host=false,closing=false,leaves=false;uint32_t closeAt=0;
    AcquireSRWLockExclusive(&pairLock);
    for(auto& r:rows)if(r.allocated&&r.pin.actor.body==actor&&!r.busy){row=&r;break;}
    if(row&&row->host&&row->pin.kind==1)CaptureRow(row,row->pin.actor);
    // The friend's word about a grab that has killed its copy already (net/grab_shown.h). Only a host with a friend has a friendBody.
    uintptr_t falls=0;
    if(const auto copy=npc_unseen_gate::friendBody.load(std::memory_order_acquire);copy&&CountsWhenShown()){
        const auto a=uintptr_t(Word(actor+0x36C));grab_shown::Grab there;
        if(a&&Word(a+4)==actor&&(Word(a)==base+0xEAE5D0||Word(a)==base+0xEAE1B8)&&Word(a+0x44)==copy)there={actor,a,Byte(a+0x19)};
        const bool same=there&&row&&row->host&&row->pair.started&&row->pair.attackerAction==a&&row->pair.attackerSerial==there.serial;
        const auto what=outcomes.Step(actor,there,same&&ShownToFriend(*row),!row||(row->closing&&!row->pair.quick),GetTickCount(),UnseenMs()+1500);
        if(what==grab_shown::Ledger::Do::Falls){falls=copy;outcomeWaitedMs=outcomes.waitedMs;++outcomesFallen;}
        else if(what==grab_shown::Ledger::Do::Void)++outcomesVoid;
    }
    const bool alienCounts=row&&row->host&&GenericAlien(row->pin)&&CountsWhenShown()&&row->pair.started&&!spectate_gate::Shielded(row->pair.victim.body);
    if(row&&row->host&&(Joe(row->pin)||alienCounts)&&!row->closing&&row->pair.started&&!row->pair.finished&&!row->pair.cleanupSent&&row->pair.victim.remote&&
       row->source.phase!=Phase::Ended&&row->shown!=row->pair.actionRevision&&Attacker(row->pin,row->pair)&&
       (row->pair.attached?Since(GetTickCount(),row->pair.attachedAt)>UnseenMs():Since(GetTickCount(),row->pair.startedAt)>UnheldMs)){
        // The friend is told as well (Fault -> Abort): its Begin may be on the way to holding its player.
        Fault(*row);NotShown(*row,row->pair.actionRevision,"the friend's game has not shown it");Close(*row,"not_shown_to_the_friend");
    }
    // The friend walks about while its copy hangs in this Joe's hands here (copy_held.h).
    if(row&&row->host&&Joe(row->pin)&&!row->closing&&row->pair.started&&!row->pair.finished&&!row->pair.cleanupSent&&row->pair.victim.remote&&
       Attacker(row->pin,row->pair)&&FullPlayerRemoteGrabOver()){
        Fault(*row);NotShown(*row,row->pair.actionRevision,"the friend is free by its own samples");Close(*row,"its_owner_is_free");
    }
    Event over;bool isOver=false;uint32_t heardAt=0;
    if(row&&!row->host){
        heardAt=row->heardAt;
        if(row->eventCount>1){const auto& first=row->events[row->eventHead].event;over=row->events[(row->eventHead+row->eventCount-1)%EventCount].event;
            isOver=Joe(row->pin)&&first.phase!=Phase::Ended&&over.phase==Phase::Ended&&npc_paired::SameAction(first,over);
            // The end overtakes: a grab begun here waited with it until it held its victim, 0.4 s, and the host's next grab waited behind both
            // (shown after 1187 ms).
            if(isOver&&row->pair.started&&!row->pair.finished&&row->pair.actionRevision==over.actionRevision){
                row->eventHead=(row->eventHead+row->eventCount-1)%EventCount;row->eventCount=1;isOver=false;}}
        if(Joe(row->pin))SetGrabbing(row->pin.actor.body,!row->closing&&!isOver&&((row->eventCount&&row->events[row->eventHead].event.phase!=Phase::Ended)||
            (row->pair.started&&!row->pair.finished&&!row->pair.cleanupSent)));
    }
    const bool strangled=row&&!row->host&&row->window.Opens(row->epoch,row->pair.actionRevision,true,false)&&!(row->eventCount&&row->events[row->eventHead].event.phase==Phase::Ended);
    if(row){row->busy=true;pin=row->pin;pair=row->pair;host=row->host;closing=row->closing;closeAt=row->closeAt;leaves=row->leaves;
        if(row->eventCount)pending=row->events[row->eventHead];}
    ReleaseSRWLockExclusive(&pairLock);
    // Late by the friend's word, else as in the blow itself: down, game over or, without [net] spectate, death.
    if(falls&&(Word(falls+0x33C)&0xffff)){
        AIMP_INFO("npc paired: host actor=%u: the friend's game shows its grab; the kill counts now, %u ms after it fell",row?row->pin.actor.id:0u,outcomeWaitedMs.load());
        if(!NativeHealthDownInsteadOfDeath(falls))NativeHealthScriptedDeath(falls);
    }
    if(!row){
        // The friend's own half of a grab it was let out of a moment ago, still running although no Alien has it: nobody else ends that.
        const auto let=unseenAt.load();const auto at=GetTickCount();
        if(let&&actor==npc_unseen_gate::friendBody.load(std::memory_order_acquire)&&Since(at,let)<8000){
            const auto v=uintptr_t(Word(actor+0x36C)),by=v&&Word(v)==base+0xEAE690&&Word(v+4)==actor?uintptr_t(Word(v+0x68)):0,a=by?uintptr_t(Word(by+0x36C)):0;
            const bool left=by&&!spectate_gate::Shielded(actor)&&!(a&&Word(a)==base+0xEAE5D0&&Word(a+4)==by&&Word(a+0x44)==actor);
            if(friendLeft.Due(left?v:0,left?Byte(v+0x19):uint8_t(0),at,npc_paired::Leftover::kVictimMs))NpcPairedNativeEndLeftKill(actor,friendLeft.tries>1);
        }
        return;
    }
    struct Refuses{bool on;explicit Refuses(bool o):on(o){if(on)endsRefusedOn=GetCurrentThreadId();}~Refuses(){if(on)endsRefusedOn=0;}} refuses(closing&&leaves&&(forgets.load()==9||forgets.load()==10));
    // Twin only (8): the word of this replica's animation that opens the prompt (276890, at about 1.7 s) is not heard, and the way that is left (263A10 after
    // Loop_Intro_Finished) is through at 4.1 s, as it happens by chance. A floor Joe's has no such word: there the prompt stays shut.
    if(!host&&forgets.load()==8&&!(strangled&&Config::Get().npcGrabWindow)&&Joe(pin)&&!pair.victim.remote&&pair.started&&!pair.finished&&Attacker(pin,pair)){
        auto* open=reinterpret_cast<volatile uint8_t*>(pair.attackerAction+0xBF);auto* heard=reinterpret_cast<volatile uint32_t*>(pair.attackerAction+0xAC);
        if(lateFor.load()>>1!=pair.actionRevision)lateFor=pair.actionRevision<<1;
        if(Since(GetTickCount(),pair.startedAt)<4100){*open=0;if(*heard==1){*heard=0;lateFor|=1;}}
        else if(lateFor.load()&1){*heard=1;*open=1;lateFor=pair.actionRevision<<1;}
    }
    if(strangled&&!closing&&Config::Get().npcGrabWindow&&Joe(pin)&&!pair.victim.remote&&pair.started&&!pair.finished&&!pair.cleanupSent&&Reciprocal(pin,pair)&&!Byte(pair.attackerAction+0xBF)){
        *reinterpret_cast<volatile uint8_t*>(pair.attackerAction+0xBF)=1;++windowsOpened;
        if(PairedLogBudget())AIMP_INFO("npc paired: replica actor=%u action=%llu: the host's Joe strangles; the prompt is opened %u ms after the grab began here",
            pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),Since(GetTickCount(),pair.startedAt));
    }
    // Twin only (6, 7): what 262670 does to a grab on its way, at a time of our choosing: the Alien's attack takes another variant of the same kind.
    if(host&&pin.kind==1&&(forgets.load()==6||forgets.load()==7)&&pair.started&&!pair.finished&&!pair.attached&&Attacker(pin,pair)&&Word(pair.attackerAction+0x4C)==pair.descriptor){
        const auto table=Word(pair.selector+0x1C0),entries=table?Word(table+4):0,count=table?Word(table+8):0;
        for(uint32_t i=0;i<count&&i<25;++i){const auto e=entries+i*0x84;
            if(e!=pair.descriptor&&npc_paired_descriptor::AlienEntry(base,pair.selector,e,Word)>=0&&Word(e+8)==Word(pair.descriptor+8)){
                *reinterpret_cast<volatile uint32_t*>(pair.attackerAction+0x4C)=e;
                AIMP_INFO("npc paired: twin: the grab of host actor=%u takes variant %u",pin.actor.id,i);break;}}
    }
    // An attack of the Alien that no encounter follows any more, on a player that is down: nothing else would end it (its victim cannot die).
    if(host&&pin.kind==1&&!closing&&(!pair.started||pair.finished)&&Exact(pin)){
        static uint32_t told=0;const auto a=Word(pin.actor.body+0x36C);const auto at=GetTickCount();
        if(a&&Word(a)==base+0xEAE5D0&&Word(a+4)==pin.actor.body&&!(Byte(a+8)&6)&&Since(at,told)>1000&&spectate_gate::GrabSpent(Word(a+0x44),at,Config::Get().npcKillToTheEnd?spectate_gate::AlienPlayMs:spectate_gate::GrabPlayMs)){
            told=at;const bool done=InterruptAction(a);
            AIMP_WARN("npc paired: host actor=%u still attacks a downed player without an encounter; attack interrupted%s",pin.actor.id,done?"":" (refused)");}
    }
    const auto now=GetTickCount();bool applied=false,dispatch=false,attach=false,endDispatch=false,finished=false;
    TraceAlien(pin,pair,host,now);
    const char* reason=nullptr;const char* failedBy=nullptr;const bool wasFailed=pair.failed;
    // A Joe's Begin has as long as the host's grab; any other has BeginDispatchMs.
    const uint32_t heard=Joe(pin)&&int32_t(heardAt-pending.receivedAt)>0?heardAt:pending.receivedAt;
    const bool begins=Since(now,heard)<=(Joe(pin)?UnheardMs:BeginDispatchMs);bool skipped=false;
    const uint32_t playMs=pin.kind==1&&Config::Get().npcKillToTheEnd?spectate_gate::AlienPlayMs:spectate_gate::GrabPlayMs;
    // The end of a grab here. The Alien's own cancel (2555C0) sends its victim off, struck (EAC6C8): right for one that lives on, not for the copy of a player that is down
    // and lies in the last pose of its kill. The two halves are interrupted below instead ("still held this downed player").
    // Not for this machine's own player: its Alien then stays in the attack for good (native_cleanup_timeout).
    const bool finisher=Finisher(pin,pair);
    const auto end=[&]{
        if(host&&pin.kind==1&&pair.quick&&pair.victim.remote){if(pair.cleanupSent)return false;LetGoUnseen(pin,pair,now);return true;}
        if(!host&&finisher){if(pair.cleanupSent)return false;EndFinisher(pin,pair,false);return true;}
        if(!host&&pair.victim.remote&&GenericAlien(pin)&&Config::Get().npcKillToTheEnd&&spectate_gate::Shielded(pair.victim.body)&&Attacker(pin,pair)&&!pair.cleanupSent){pair.cleanupSent=true;pair.cleanupAt=now;return true;}
        return Break(pin,pair);};
    if(!Exact(pin)||(pair.started&&!ExactPlayer(pair.victim))){
        // Never release through a replacement body/context. There is no valid
        // native owner left in this generation; discard only our local lease.
        pair.finished=true;ReleaseHold(pair);finished=true;reason="native_lifetime_gone";
    }else{
        if(!host&&!closing&&pair.started&&!pair.finished&&pair.attached&&forgets.load()&&forgets.load()<3){
            leavesLeftovers=forgets.exchange(0)==2;pair.finished=true;ReleaseHold(pair);
            AIMP_INFO("npc paired: twin: the grab of replica actor=%u is forgotten%s",pin.actor.id,leavesLeftovers.load()?", nothing ends it":"");
        }
        if(host&&forgets.load()==4&&Joe(pin)&&!closing&&pair.started&&!pair.finished&&!pair.attached&&Since(now,pair.startedAt)>300&&Attacker(pin,pair))
            InterruptAction(pair.attackerAction);
        if(!host&&Joe(pin))EndSpent(pin,LeftOf(pin,now),now,pair.started&&!pair.finished&&!pair.failed&&!pair.cleanupSent);
        // Says it if a replica does not come out of a grab that is over (EndSpent has failed).
        if(!host&&Joe(pin)&&pair.cleanupSent&&!pair.finished&&Since(now,pair.cleanupAt)>400&&(Byte(Word(pin.actor.body+0x36C)+8)&6)){
            static uint32_t said=0;if(Since(now,said)>400){said=now;LogManager("replica not out of its ended grab",pin.actor.id,pin.actor.body);}}
        if(pair.started&&!StillNative(pin,pair)){
            if(!pair.finished&&PairedLogBudget()){
                const auto av=Word(pin.actor.body+0x36C),vv=Word(pair.victim.body+0x36C);
                AIMP_INFO("npc paired: %s native pair left actor=%u action=%llu after %ums attached=%d actorAction=%06X victimAction=%06X victimPaired=%u actorHP=%u victimHP=%u",
                    host?"host":"replica",pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),Since(now,pair.startedAt),pair.attached,
                    Word(av)>base?Word(av)-uint32_t(base):0u,Word(vv)>base?Word(vv)-uint32_t(base):0u,Byte(pair.victim.body+0x297),
                    Word(pin.actor.body+0x33C)&0xffff,Word(pair.victim.body+0x33C)&0xffff);
            }
            pair.finished=true;ReleaseHold(pair);finished=true;
        }
        // The victim went down in this grab instead of dying (game/spectate.h): its kill has played, so the grab ends as an
        // escape does, natively on the host (the client follows the break). An attacker that still holds it 2 s later is
        // interrupted (VT34 = 16E0), as a dead copy's is.
        if(host&&!closing&&pair.started&&!pair.finished&&!finisher&&!pair.cleanupSent&&!pair.downInterrupted&&
           spectate_gate::GrabSpent(pair.victim.body,now,playMs)&&Attacker(pin,pair)){
            if(!pair.downReleasedAt&&pin.kind==1&&pair.attached&&(Config::Get().npcKillToTheEnd||!Reciprocal(pin,pair))){
                // The kill's victim action is over (2658E0 at Start_Death) and nobody is left to answer the Alien's own cancel. A victim that keeps the last
                // pose (alien_kill.h) does not answer it either: until 0.10.23 the cancel was tried first, and the grab went on for another second.
                pair.downReleasedAt=now?now:1;pair.downInterrupted=pair.nativeCancelled=true;if(Config::Get().npcKillToTheEnd)GiveFloorBack(pair);
                if(InterruptAction(pair.attackerAction)){endDispatch=true;reason="down_victim_grab_interrupted";
                    AIMP_INFO("npc paired: host actor=%u action=%llu let go of the player that went down in its grab",pin.actor.id,
                        static_cast<unsigned long long>(pair.actionRevision));}
            }else if(!pair.downReleasedAt){
                if(Break(pin,pair)){pair.cleanupSent=false;pair.cleanupAt=0;pair.downReleasedAt=now?now:1;endDispatch=true;reason="down_victim_released";
                    AIMP_INFO("npc paired: host actor=%u action=%llu released the player that went down in its grab",pin.actor.id,
                        static_cast<unsigned long long>(pair.actionRevision));}
                else if(spectate_gate::GrabSpent(pair.victim.body,now-DownEndMs,playMs)){       // no break to be had for 1 s
                    pair.downReleasedAt=now?now:1;pair.downInterrupted=pair.nativeCancelled=true;
                    if(InterruptAction(pair.attackerAction)){endDispatch=true;reason="down_victim_grab_interrupted";
                        AIMP_INFO("npc paired: host actor=%u could not break off its grab of the downed player; attacker action interrupted",pin.actor.id);}}
            }else if(Since(now,pair.downReleasedAt)>DownEndMs){
                pair.downInterrupted=true;
                if(InterruptAction(pair.attackerAction)){
                    endDispatch=true;reason="down_victim_grab_interrupted";
                    AIMP_INFO("npc paired: host actor=%u still held the downed player; attacker action interrupted",pin.actor.id);}
            }
        }
        // Told to leave, and still there a second later: the Alien's manager has found nothing to follow the attack with. Its own cancel does it, as before.
        if(host&&!closing&&pair.started&&!pair.finished&&pair.downInterrupted&&!pair.cleanupSent&&pin.kind==1&&Config::Get().npcKillToTheEnd&&
           Since(now,pair.downReleasedAt)>DownEndMs&&Attacker(pin,pair)){
            const bool sent=Break(pin,pair);if(!sent){pair.cleanupSent=true;pair.cleanupAt=now;}
            AIMP_WARN("npc paired: host actor=%u did not leave its attack on the downed player; its own cancel follows (%d)",pin.actor.id,sent);
        }
        // The grab is over, the Joe recovers, and the copy it held has nothing to do with that any more.
        if(Joe(pin)&&pair.started&&!pair.finished&&pair.attached&&pair.victim.remote&&pair.held&&(Word(pair.victim.body+0x33C)&0xffff)){
            using Do=npc_paired::Freed::Do;const auto va=uintptr_t(Word(pair.victim.body+0x36C));
            const bool grabbed=va&&Word(va)==base+0xEAE278&&Word(va+4)==pair.victim.body&&Word(va+0xD0)==pin.actor.body,breaks=Breaking(pair.victim.body,pin.actor.body);
            const auto what=npc_paired::Freed::Judge(true,!Attacker(pin,pair),grabbed||breaks||Byte(pair.victim.body+0x297),FullPlayerRemoteOwnerPlaysMs());
            if(what!=Do::Nothing){
                // Its half is ended as retail's next action ends one (16E0); the Joe's own half names its partner by script pair only and goes on.
                const bool ended=what!=Do::EndItsHalf||((grabbed||breaks)&&InterruptAction(va));
                if(ended){ReleaseHold(pair);pair.freed=true;
                    if(PairedLogBudget())AIMP_INFO("npc paired: %s actor=%u action=%llu: the copy it held is free again (%s, its owner has played on for %u ms); the Joe recovers by itself",
                        host?"host":"replica",pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),what==Do::LetGo?"out of the break by itself":"its half of the break was cut short",
                        FullPlayerRemoteOwnerPlaysMs());}
            }
        }
        if(host&&!closing&&pair.started&&!pair.finished&&pair.victim.remote&&!pair.held&&!pair.freed){
            FullPlayerRemotePairedHold(true);const auto remote=FullPlayerRemoteGetSnapshot();
            pair.held=remote.pairedHeld&&remote.active&&remote.bound&&remote.actorId==pair.victim.id&&remote.generation==pair.victim.generation;
            if(!pair.held){pair.failed=true;reason="host_remote_victim_hold_rejected";}
        }
        if(!host&&!closing&&pending.event.actionRevision){
            const auto& e=pending.event;
            // A newer host encounter superseded this unattached attempt
            // (NpcPairedNativeSubmit): its own retail cancel, then the new Begin
            // once the native pair has left (StillNative above).
            if(pair.started&&!pair.finished&&pair.actionRevision&&pair.actionRevision<e.actionRevision){
                if(pair.attached){if(!pair.cleanupSent)endDispatch=end();reason=pair.cleanupSent?"waiting_superseded_grab_cleanup":"superseded_grab_waits_break_owner";}
                else if(!pair.cleanupSent&&CancelUnattached(pin,pair)){endDispatch=true;reason="native_superseded_attempt_cancelled";}
                else if(!pair.cleanupSent){pair.failed=true;reason="native_superseded_attempt_not_cancellable";}
                else reason="waiting_superseded_attempt_cleanup";
            }
            else if(e.phase!=Phase::Ended){
                if(!pair.started||pair.finished){
                    if(pair.started&&pair.actionRevision==e.actionRevision){
                        if(pair.presentationRefused){applied=true;reason="host_outcome_without_local_presentation";}
                        else if(finisher){applied=true;reason="finishing_move_shown";}
                        // Its grab was cut short before it held anybody: this machine's own blow, struck before the grab was known here, staggers the
                        // replica out of it (seen 63 ms after the Begin). The host's grab goes on, so it is begun again while it is fresh.
                        else if(Joe(pin)&&!pair.attached&&!pair.cleanupSent&&begins){
                            ActivityRelease(pin,pair);ReleaseHold(pair);pair={};reason="begin_cut_short_asks_again";}
                        else{pair.failed=true;reason="native_pair_ended_before_authority_end";}}
                    // The host's grab was over before this machine could begin it: nothing to show, nothing failed.
                    else if(isOver){skipped=true;pair={};reason="over_before_it_could_be_shown";}
                    else if(!begins){pair.failed=true;reason="begin_expired_before_dispatch";}
                    else if(Joe(pin)&&Since(now,heard)>HeardMs)reason="begin_waits_for_the_host_s_word";
                    else{
                        AcquireSRWLockShared(&pairLock);
                        const bool current=row->allocated&&!row->closing&&Same(row->pin.actor,pin.actor)&&row->eventCount&&
                            row->events[row->eventHead].event.eventSequence==e.eventSequence&&npc_paired::SameAction(row->events[row->eventHead].event,e);
                        ReleaseSRWLockShared(&pairLock);
                        if(current){Pair fresh;
                            if(Begin(pin,fresh,e)){pair=fresh;dispatch=true;reason="native_begin_dispatched";
                                if(pair.attached&&PairedLogBudget())AIMP_INFO("npc paired: replica victim attached actor=%u action=%llu at once",pin.actor.id,static_cast<unsigned long long>(e.actionRevision));LogDescriptor("replica begin dispatched",pin,e,pair.descriptor);
                                // This machine's own player would be held on the host, see nothing and have no presses to send: give the grab up, and
                                // the host's Joe lets its copy go (NpcPairedNativeRemove -> Close -> the Tick's Break). An Alien's grab kills: it stands.
                                // (Since 0.10.36 the Alien's does not either: only what this machine shows counts.)
                                if((Joe(pin)||CountsWhenShown())&&e.victim==Victim::ClientPlayer&&(Byte(pair.attackerAction+8)&6)){
                                    pair.failed=true;reason="native_enter_refused_own_player";}
                                else if((Joe(pin)||GenericAlien(pin))&&(Byte(pair.attackerAction+8)&6)){
                                    // Retail enter 270E50 refused this endpoint's victim anyway
                                    // (25FC72/271464: action+8|=6, context unregistered; the
                                    // Alien's enter 26BDE0: 25FC72, or 26BEF5 for a victim in
                                    // the +2B4 state). The host outcome stands through the
                                    // health lanes; no local pair is held, so the movement
                                    // manager returns the replica to idle.
                                    pair.presentationRefused=true;pair.finished=true;ReleaseHold(pair);applied=true;
                                    reason="native_victim_refused_presentation_only";
                                    if(PairedLogBudget())AIMP_INFO("npc paired: replica actor=%u action=%llu: native enter refused the local victim (flags8=%02X); host outcome applies without a local grab",
                                        pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),Byte(pair.attackerAction+8));
                                }
                                // The host attack node's own follow-up (317D90 -> 313030).
                                else if(Joe(pin)||GenericAlien(pin))if(const char* why=ActivityAcquire(pin,pair)){pair.failed=true;reason=why;}
                                LogManager("replica attacker manager after begin",pin.actor.id,pin.actor.body);}
                            else if(fresh.started||fresh.failed){pair=fresh;pair.failed=true;reason=beginRefusal?beginRefusal:"native_begin_rejected";}
                            else{if(fresh.held)ReleaseHold(fresh);if(beginRefusal)reason=beginRefusal;}
                            if(reason&&reason!=row->refusalLogged&&strncmp(reason,"native_begin_dispatched",23)&&PairedLogBudget()){
                                // Unlocked read of a pointer to a static string: diagnostic only.
                                row->refusalLogged=reason;
                                AIMP_INFO("npc paired: replica begin actor=%u action=%llu sequence=%u waited=%ums: %s",pin.actor.id,
                                    static_cast<unsigned long long>(e.actionRevision),e.eventSequence,Since(now,pending.receivedAt),reason);
                            }
                        }
                    }
                }
                if(pair.started&&!pair.finished&&!pair.failed){
                    const bool wasAttached=pair.attached;
                    if(BindVictim(pin,pair)){applied=true;attach=true;reason="native_reciprocal_pair_applied";
                        if(!wasAttached&&PairedLogBudget())AIMP_INFO("npc paired: replica victim attached actor=%u action=%llu after %ums",
                            pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),Since(now,pair.startedAt));}
                    // A downed player's grab that has not attached here by now never will (the replica was not ready for it), and
                    // the host is about to end it: do not hold the copy for the whole timeout.
                    // One that did hold it has shown its kill: its attacker plays on until the host ends the grab. That is no fault (game/alien_kill.h).
                    else if(const auto half=alien_kill::Judge(pair.attached&&Config::Get().npcKillToTheEnd,spectate_gate::Shielded(pair.victim.body),Since(now,pair.startedAt),DownAttachMs);
                            half==alien_kill::Half::KillOver){applied=true;reason="kill_shown_waits_for_the_host_s_end";}
                    else if(half==alien_kill::Half::NeverHeld){pair.failed=true;reason="down_victim_never_attached";}
                    else if(Since(now,pair.startedAt)>AttachMs){pair.failed=true;reason="native_victim_attach_timeout";}
                }
            }else if(pair.started){
                const bool dead=!(Word(pair.victim.body+0x33C)&0xffff)||!(Word(pin.actor.body+0x33C)&0xffff);
                if(pair.presentationRefused){applied=true;pair.finished=true;finished=true;reason="host_end_without_local_presentation";}
                else if(finisher&&e.end!=npc_paired::End::Dead){
                    if(!StillNative(pin,pair)){applied=true;pair.finished=true;finished=true;ReleaseHold(pair);reason="native_end_applied";}
                    else if(!pair.cleanupSent&&npc_paired_descriptor::FinishOver(false,spectate_gate::Shielded(pair.victim.body),true,Since(now,pending.receivedAt))){
                        endDispatch=end();reason="finishing_move_over";}
                    else reason="finishing_move_lies";
                }
                else if(e.end==npc_paired::End::Unknown&&!Joe(pin)){pair.failed=true;reason="unsupported_authority_end_native_cancel_requested";}
                else if(e.end==npc_paired::End::Dead){
                    // Health authority owns the HP0 commit and normal native
                    // death callbacks. An escape event must not race them.
                    if(dead&&!StillNative(pin,pair)){applied=true;pair.finished=true;finished=true;ReleaseHold(pair);reason="native_death_cleanup_applied";}
                    else if(Since(now,pending.receivedAt)>CleanupMs){pair.failed=true;reason="waiting_authoritative_death_cleanup_timeout";}
                    else reason="waiting_authoritative_hp0_and_native_death_cleanup";
                }else if(e.end==npc_paired::End::NativeComplete){
                    if(pin.kind==1&&pair.nativeCompleted&&!StillNative(pin,pair)){applied=true;pair.finished=true;finished=true;ReleaseHold(pair);reason="native_alien_completion_applied";}
                    else if(Since(now,pending.receivedAt)>CleanupMs){pair.failed=true;reason="native_alien_completion_timeout";}
                    else reason="waiting_native_alien_graph_completion";
                }
                // The Joe died of the escape, its victim lives: over as soon as the victim is out of it.
                else if(dead&&Joe(pin)&&(Word(pair.victim.body+0x33C)&0xffff)&&(pair.cleanupSent||!StillNative(pin,pair))){
                    if(!StillNative(pin,pair)){applied=true;pair.finished=true;finished=true;ReleaseHold(pair);reason="native_end_applied";}
                    else reason="waiting_victim_out_of_a_dead_joe_s_grab";}
                else if(dead){pair.failed=true;reason="escape_conflicts_with_local_death";}
                // A Joe's grab without an end of its own held nobody after all (a blow broke it off within a frame or two). It is taken back here and nothing has
                // failed: as a failure it cost the Joe its row, and the grab of the host 0.5 s later was never shown.
                else if(e.end==npc_paired::End::Unknown&&!pair.quick&&StillNative(pin,pair)){pair.quick=true;reason="host_held_nobody";}
                else if(!StillNative(pin,pair)){applied=true;pair.finished=true;finished=true;ReleaseHold(pair);reason="native_end_applied";}
                else if(!pair.cleanupSent&&CancelUnattached(pin,pair)){endDispatch=true;reason="native_unattached_attacker_cancelled";}
                else if(!pair.cleanupSent){endDispatch=end();reason=endDispatch?"native_end_dispatched":"waiting_native_break_owner";}
            }
            // The end of a grab this machine never began (it was over before it could be shown): the host repeats it with new numbers until one is answered.
            // Left in the queue it stood before every later grab of this Joe (the host held for 5.8 s, nothing shown).
            else if(Joe(pin)){applied=true;reason="end_without_a_grab_here";}
        }
        // The host watches its partner by now: its copy is hidden here and has to be free before it stands up beside this player.
        if(!host&&!closing&&finisher&&!pair.finished){
            if(!pair.cleanupSent){if(pair.attached&&npc_paired_descriptor::FinishOver(spectate_gate::copyAway.load(std::memory_order_relaxed),true,false,0)){endDispatch=end();reason="finishing_move_over";}}
            else if(Since(now,pair.endToldAt)>=npc_paired_descriptor::kFinishedForceMs&&StillNative(pin,pair)){EndFinisher(pin,pair,true);reason="finishing_move_forced_to_its_end";}}
        // Whoever holds whom: the host names a running grab ten times a second. (Until 0.10.19 only a Joe's of this machine's own player: the Alien held the copy
        // of the host for 60 s, npc_paired_leftover.h's own watch looks only at bodies whose encounter is over here.)
        if(!host&&GenericRow(pin)&&!closing&&pair.started&&!pair.finished&&!pair.failed&&!pair.cleanupSent&&
           pending.event.phase!=Phase::Ended&&npc_paired::Silent(heardAt,now,(std::min)(frame_window::NetRttMs(),600u),FramesMs())){
            pair.failed=pair.quick=true;reason="the_host_is_silent_about_this_grab";++silentEnded;}
        // The host's player is held here and its samples say it is free, or its grab has lasted longer than any: its end is lost (copy_held.h).
        if(!host&&!closing&&pair.started&&!pair.finished&&!pair.failed&&!pair.cleanupSent&&pair.victim.remote&&!finisher&&FullPlayerRemoteGrabOver()){
            pair.failed=true;reason="its_owner_is_free";}
        if(pair.failed&&!wasFailed)failedBy=reason; // cleanup below replaces the reason
        const bool passiveHost=host&&!pair.victim.remote;
        const bool deathPending=pending.event.phase==Phase::Ended&&pending.event.end==npc_paired::End::Dead;
        if((closing||pair.failed)&&pair.started&&!pair.finished&&!passiveHost){
            if(!StillNative(pin,pair)){pair.finished=true;finished=true;ReleaseHold(pair);reason="native_cleanup_complete";}
            else if(!pair.cleanupSent&&host&&pin.kind==1&&pair.quick&&Attacker(pin,pair)){endDispatch=end();reason="unseen_grab_let_go";}      // held already or not
            else if(!pair.cleanupSent&&CancelUnattached(pin,pair)){endDispatch=true;reason="native_unattached_attacker_cancelled";}
            else if(!pair.cleanupSent&&!deathPending&&(Word(pin.actor.body+0x33C)&0xffff)&&(Word(pair.victim.body+0x33C)&0xffff)){
                endDispatch=end();reason=endDispatch?"native_cancellation_dispatched":"waiting_native_cleanup_owner";
            }
            else if(!pair.cleanupSent&&pin.kind==1&&DeadCopyVictim(pair)){
                if(!pair.victimDeadAt)pair.victimDeadAt=now?now:1;
                if(Since(now,pair.victimDeadAt)<DeadCopyGrabMs)reason="dead_copy_alien_kill_presenting";
                else{endDispatch=CancelDeadCopyGrab(pin,pair);reason=endDispatch?"dead_copy_alien_grab_cancelled":"waiting_dead_copy_grab_cancel";
                    if(endDispatch)AIMP_INFO("npc paired: host Alien actor=%u released its grab of the dead copy after %u ms",pin.actor.id,Since(now,pair.victimDeadAt));}
            }
        }
        if(pair.failed&&!pair.started)ReleaseHold(pair);
        if(pair.cleanupSent&&!pair.finished&&!pair.deadCopyInterrupted&&pin.kind==1&&DeadCopyVictim(pair)&&
           Since(now,pair.cleanupAt)>DeadCopyInterruptMs&&Attacker(pin,pair)){
            const bool interrupted=InterruptDeadCopyGrab(pin,pair);reason=interrupted?"dead_copy_alien_grab_interrupted":"dead_copy_alien_grab_interrupt_refused";
            AIMP_INFO("npc paired: host Alien actor=%u still held the dead copy %u ms after its cancel; interruption %s",
                pin.actor.id,Since(now,pair.cleanupAt),interrupted?"dispatched":"refused");}
        // The client's side of the same end: its replica attacker waits for a victim action that is already over, and the
        // victim keeps its paired byte (+297) until that attacker's action is destroyed.
        if(!host&&pair.cleanupSent&&!pair.finished&&!pair.downInterrupted&&spectate_gate::Shielded(pair.victim.body)&&
           Attacker(pin,pair)&&(!Reciprocal(pin,pair)||(GenericAlien(pin)&&Config::Get().npcKillToTheEnd))){
            pair.downInterrupted=true;ActivityRelease(pin,pair);if(Config::Get().npcKillToTheEnd)GiveFloorBack(pair);
            const bool done=InterruptAction(pair.attackerAction);reason=done?"down_victim_grab_interrupted":"down_victim_grab_interrupt_refused";
            AIMP_INFO("npc paired: replica actor=%u action=%llu still held this downed player after its end; %s",pin.actor.id,
                static_cast<unsigned long long>(pair.actionRevision),done?"interrupted":"interruption refused");}
        // An Alien whose attack is over and whom nothing follows: its manager keeps the finished action until something is asked of it, and the replica of one that stands
        // still is asked nothing (it held the host's body for 10 s after the end). Idle in its place, as 287690 has it; the old action's
        // destructor lets the victim go. On the host only after its own cancel had its second.
        if(!closing&&pin.kind==1&&Config::Get().npcKillToTheEnd&&pair.started&&!pair.finished&&pair.downInterrupted&&Attacker(pin,pair)&&(Byte(pair.attackerAction+8)&6)){
            if(!pair.downReleasedAt)pair.downReleasedAt=now?now:1;
            else if(Since(now,pair.downReleasedAt)>(host?2*DownEndMs:AlienIdleMs)){
                const bool done=IdleInPlace(pin.actor.body,pair.attackerAction);pair.downReleasedAt=now?now:1;
                AIMP_INFO("npc paired: %s actor=%u stood in its finished attack on the downed player: idle in its place (%d)",host?"host":"replica",pin.actor.id,done);}
        }
        if(host&&closing&&pin.kind==1&&pair.quick&&pair.victim.remote&&pair.cleanupSent&&!pair.finished&&
           Since(now,pair.downReleasedAt?pair.downReleasedAt:pair.cleanupAt)>AlienIdleMs){pair.downReleasedAt=now?now:1;FinishUnseen(pin,pair);reason="unseen_grab_idle_in_its_place";}
        if(!host&&Joe(pin)&&pair.cleanupSent&&!pair.finished&&!pair.endInterrupted&&!pair.downInterrupted&&
           Since(now,pair.endToldAt)>EndRetryMs&&Attacker(pin,pair)){
            const bool held=Reciprocal(pin,pair);const auto first=pair.cleanupAt;++pair.endTold;bool done=false;
            if(held&&pair.endTold<=EndRetries){pair.cleanupSent=false;done=Break(pin,pair);pair.cleanupSent=true;pair.cleanupAt=first;pair.endToldAt=now;
                reason="native_end_told_again";}
            else{pair.endInterrupted=true;ActivityRelease(pin,pair);done=InterruptAction(pair.attackerAction);reason="native_grab_interrupted_after_its_end";}
            AIMP_WARN("npc paired: replica actor=%u action=%llu still in its grab %u ms after the end (victim %s, try %u): %s%s",pin.actor.id,
                static_cast<unsigned long long>(pair.actionRevision),Since(now,first),held?"held":"already free",pair.endTold,reason,done?"":" refused");}
        // The Alien's own cancel waits for its victim's answer; one that does not come leaves it in the grab.
        if(!host&&GenericAlien(pin)&&pair.cleanupSent&&!pair.finished&&!pair.endInterrupted&&!pair.downInterrupted&&
           Since(now,pair.cleanupAt)>(spectate_gate::Shielded(pair.victim.body)?DownEndMs:AlienEndMs)&&Attacker(pin,pair)){
            const bool held=Reciprocal(pin,pair);pair.endInterrupted=true;ActivityRelease(pin,pair);
            const bool done=InterruptAction(pair.attackerAction);if(held)InterruptAction(pair.victimAction);
            reason=done?"alien_grab_interrupted_after_its_end":"alien_grab_interrupt_refused";
            AIMP_WARN("npc paired: replica Alien actor=%u action=%llu still in its grab %u ms after the end (victim %s): %s",pin.actor.id,
                static_cast<unsigned long long>(pair.actionRevision),Since(now,pair.cleanupAt),held?"held":"already free",reason);}
        if((host?closing:Joe(pin))&&pair.quick&&pair.cleanupSent&&!pair.finished&&Since(now,pair.cleanupAt)>QuickBreakMs)
            for(const auto body:{pin.actor.body,pair.victim.body}){const auto a=Word(body+0x36C);
                if(a&&Word(a)==base+0xEAE4B8&&Word(a+4)==body&&!(Byte(a+8)&6)){InterruptAction(a);reason="unseen_grab_break_cut_short";}}
        if(pair.cleanupSent&&!pair.finished&&Since(now,pair.cleanupAt)>CleanupMs){pair.failed=true;reason="native_cleanup_timeout_body_retained";}
        if(closing&&pair.started&&!pair.finished&&StillNative(pin,pair)){
            using Do=npc_paired::Leaves::Do;const auto a=pair.attackerAction,v=uintptr_t(Word(pair.victim.body+0x36C));const bool there=Attacker(pin,pair);
            const bool living=(Word(pin.actor.body+0x33C)&0xffff)&&(Word(pair.victim.body+0x33C)&0xffff)&&!(host&&!pair.victim.remote);
            const auto what=npc_paired::Leaves::Judge(leaves,living,Since(now,closeAt),pair.cutAt!=0,pair.cutAt?Since(now,pair.cutAt):0,pair.leftAt?Since(now,pair.leftAt):0,there,there&&(Byte(a+8)&6));
            const bool holds=v&&Word(v)==base+(pin.kind==1?0xEAE690:0xEAE278)&&Word(v+4)==pair.victim.body;
            if(what==Do::Cut){
                pair.cutAt=pair.leftAt=now?now:1;ActivityRelease(pin,pair);const bool one=there&&InterruptAction(a),two=holds&&InterruptAction(v);
                if(!pair.cleanupSent){pair.cleanupSent=true;pair.cleanupAt=pair.leftAt;}
                reason="cut_short_everything_here_is_left";
                AIMP_WARN("npc paired: %s actor=%u action=%llu: this world or session is left in the middle of its grab; cut short after %u ms (attacker %d, victim %d)",host?"host":"replica",
                    pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),Since(now,closeAt),one,two);
            }else if(what==Do::Force&&forgets.load()==10&&Since(now,closeAt)<TwinStandMs){reason="twin_the_grab_stands";
            }else if(what==Do::Force){
                if(refuses.on)endsRefusedOn=0;
                // Nothing helped: its end bits are set as the engine sets them, and idle takes its place whatever state it is in. No level is unloaded before.
                pair.leftAt=now?now:1;const auto over=[](uintptr_t action){__try{*reinterpret_cast<volatile uint8_t*>(action+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}};
                bool one=false,two=false;if(there){over(a);one=IdleInPlace(pin.actor.body,a);}if(holds){over(v);two=InterruptAction(v);}
                reason="grab_that_is_left_forced_to_its_end";
                if(!pair.leftForced++||pair.leftForced%25==0)AIMP_WARN("npc paired: %s actor=%u: its grab is still there %u ms after the cut; forced to its end (attacker %d, victim %d, %u so far)",
                    host?"host":"replica",pin.actor.id,Since(now,pair.cutAt),one,two,pair.leftForced);
            }else if(what==Do::Idle&&pair.leftIdles<8){
                pair.leftAt=now?now:1;const bool done=IdleInPlace(pin.actor.body,a);reason="idle_in_place_of_a_grab_that_is_left";
                if(!pair.leftIdles++)AIMP_WARN("npc paired: %s actor=%u: nothing followed its cut grab; idle put in its place%s",host?"host":"replica",pin.actor.id,done?"":" (refused)");}
        }
        if(closing&&!pair.started){finished=true;ReleaseHold(pair);}
        if(closing&&passiveHost)finished=true;
        if(closing&&pair.started&&!pair.finished&&Since(now,closeAt)>CleanupMs)reason="closing_native_owner_retained";
    }
    if(!host&&Joe(pin)&&Exact(pin))EndStagger(pin,now);
    if(host&&Joe(pin))WatchStruck(now);
    if(!host&&!closing&&GenericRow(pin)&&Exact(pin)&&!leavesLeftovers.load()){
        auto& left=LeftOf(pin,now);
        if(!pair.started||pair.finished)EndLeftover(pin,left,now);
        else{left.attacker={};left.held={};left.victim=0;}
    }
    // The replica's activity request lives as long as its native pair holds
    // the grab itself. Once our end dispatch moved the replica attacker out of
    // its grab action (the paired break EAE4B8 has no update; on the host the
    // Joe's own behaviour tree replaces it), a passive replica is left only
    // its movement manager to replace it, which this mode5 request blocks:
    // the break stayed current until the cleanup timeout (twin run, replica actor 3 still EAE4B8 10 s later).
    if(ActivityHeld(pair)&&(!pair.started||pair.finished||!StillNative(pin,pair)||(pair.cleanupSent&&!Attacker(pin,pair))))
        ActivityRelease(pin,pair);
    // Once per reason: a retained closing owner repeats its reason every phase.
    // The row is busy (ours) until the commit below.
    if(pair.failed&&reason&&reason!=row->failureLogged&&PairedLogBudget()){row->failureLogged=reason;
        AIMP_INFO("npc paired: %s row actor=%u action=%llu failed: %s%s%s",host?"host":"replica",pin.actor.id,
            static_cast<unsigned long long>(pair.actionRevision),failedBy?failedBy:reason,
            failedBy&&failedBy!=reason?" -> ":"",failedBy&&failedBy!=reason?reason:"");}
    AcquireSRWLockExclusive(&pairLock);
    if(row->allocated&&Same(row->pin.actor,pin.actor)){
        if(pair.failed&&!row->pair.failed){Fault(*row);
            if(!host)refused.Note(pin.actor.body,Life(pin.actor),row->epoch.hostNonce,pending.event.actionRevision?pending.event.actionRevision:pair.actionRevision);}
        if(pair.actionRevision&&pair.actionRevision==row->pair.actionRevision){pair.nativeCompleted|=row->pair.nativeCompleted;pair.nativeCancelled|=row->pair.nativeCancelled;}
        row->pair=pair;row->busy=false;if(reason)row->reason=reason;
        if(dispatch){++row->dispatched;row->refusalLogged=nullptr;}if(dispatch&&pair.presentationRefused)++row->refused;
        if(attach&&!row->applied.actionRevision)++row->attached;if(endDispatch)++row->cleanupDispatched;
        if(skipped&&!row->closing){row->applied=over;row->eventCount=0;++row->ended;}
        else if(applied&&!row->closing){
            // Each encounter numbers its own presses from 1: the host restarts
            // its receiver for every new action (CaptureRow). An older
            // encounter's unacknowledged presses never carry into this one.
            if(pending.event.actionRevision!=row->applied.actionRevision){
                row->mashNext=row->mashAcked=row->lastInputTick=0;row->outgoingHead=row->outgoingCount=0;}
            CommitEvent(*row,pending.event);if(pending.event.phase==Phase::Ended)++row->ended;}
        if(pair.failed&&reason&&strcmp(reason,"begin_expired_before_dispatch")==0){++row->expired;row->eventCount=0;}
        if(row->closing&&finished){Reclaim(*row);}
    }
    ReleaseSRWLockExclusive(&pairLock);DrainReleased();
}
bool NpcPairedNativeSelect(uintptr_t selector,uintptr_t victim,uintptr_t caller,uint32_t kind,uint32_t direction,uint32_t& selected){
    if(!selection.active||!JoeKind(selection.kind)||selector!=selection.selector||victim!=selection.victim||caller!=0x2DC35C||kind!=selection.attack||direction!=15)return false;
    // TLS permit is created only under the native execution section after full
    // validation. No bookkeeping lock is recursively taken by this hook.
    selected=selection.index;selection.used=true;return true;
}
bool NpcPairedNativeSelectAlien(uintptr_t selector,uintptr_t victim,uintptr_t caller,uint32_t kind,uint32_t direction,uint32_t& selected){
    if(!selection.active||selection.kind!=1||selector!=selection.selector||victim!=selection.victim||caller!=0x2DC35C||kind!=5||direction!=15)return false;
    selected=selection.index;selection.used=true;return true;
}
void NpcPairedNativeAlienCompletion(uintptr_t victimAction,uint8_t serial){
    AcquireSRWLockExclusive(&pairLock);
    for(auto& r:rows)if(r.allocated&&r.pin.kind==1&&r.pair.started&&r.pair.victimAction==victimAction&&
        r.pair.victimSerial==serial&&Exact(r.pin)&&ExactPlayer(r.pair.victim)&&Word(victimAction)==base+0xEAE690&&
        Byte(victimAction+0x19)==serial&&(Byte(victimAction+8)&6)==6){r.pair.nativeCompleted=true;break;}
    ReleaseSRWLockExclusive(&pairLock);
}
uint64_t NpcPairedNativeAlienTerminalBegin(uintptr_t action,uint8_t serial,bool attacker){
    if(!action)return 0;
    AcquireSRWLockExclusive(&pairLock);uint64_t token=0;
    const auto actor=attacker?Word(action+4):Word(action+0x68);
    for(auto& r:rows)if(r.allocated&&r.pin.kind==1&&r.pin.actor.body==actor){
        if(r.host&&!r.busy)CaptureRow(&r,r.pin.actor);
        if(!r.pair.started||!Exact(r.pin)||!ExactPlayer(r.pair.victim)||
           action!=(attacker?r.pair.attackerAction:r.pair.victimAction)||serial!=(attacker?r.pair.attackerSerial:r.pair.victimSerial)||
           Word(action)!=base+(attacker?0xEAE5D0:0xEAE690)||Word(action+4)!=(attacker?r.pin.actor.body:r.pair.victim.body)||Byte(action+0x19)!=serial)break;
        for(auto& p:terminals)if(!p.token){
            token=++nextTerminal;if(!token)token=++nextTerminal;p={};p.token=token;p.revision=r.pair.actionRevision;p.actor=r.pin.actor;p.victim=r.pair.victim;
            p.action=action;p.serial=serial;p.attacker=attacker;p.host=r.host;
            if(r.host)if(auto* s=Source(r.pin.actor))++s->terminalDepth;
            break;
        }
        if(!token&&r.host)if(auto* s=Source(r.pin.actor))s->failed=true;
        break;
    }
    ReleaseSRWLockExclusive(&pairLock);return token;
}
void NpcPairedNativeAlienTerminalEnd(uint64_t token,uintptr_t action,uint8_t serial,bool attacker){
    if(!token)return;
    AcquireSRWLockExclusive(&pairLock);
    for(auto& p:terminals)if(p.token==token){
        // The original callback owns this action through its return. A body can
        // already be absent from the actor registry; compare only the pinned
        // action identity, never resolve another body to recover the outcome.
        const bool identity=p.action==action&&p.serial==serial&&p.attacker==attacker&&
            Word(action)==base+(attacker?0xEAE5D0:0xEAE690)&&Byte(action+0x19)==serial&&
            Word(action+4)==(attacker?p.actor.body:p.victim.body);
        const bool complete=identity&&(attacker?(Word(action+0xE0)==6||(Byte(action+8)&6)==6):(Byte(action+8)&6)==6);
        auto* s=p.host?Source(p.actor):nullptr;
        if(s&&s->terminalDepth)--s->terminalDepth;
        if(complete){
            for(auto& r:rows)if(r.allocated&&r.pin.kind==1&&Same(r.pin.actor,p.actor)&&r.pair.actionRevision==p.revision){
                if(attacker)r.pair.nativeCancelled=true;else r.pair.nativeCompleted=true;break;
            }
            if(s&&s->current.actionRevision==p.revision)JournalEnd(*s,attacker?npc_paired::End::NativeBreak:npc_paired::End::NativeComplete);
        }
        p={};break;
    }
    ReleaseSRWLockExclusive(&pairLock);
}
bool NpcPairedNativeSubmitMash(const NpcPositionActor& actor,const npc_position::Epoch& epoch,uint64_t action,uint32_t revision,uint32_t receivedAt){
    if(!epoch.Valid()||!revision||epoch.hostGeneration!=actor.generation)return false;
    CathodeGuard execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&pairLock);auto* r=Find(actor.path);bool ok=false;
    if(r&&Joe(r->pin)&&r->host&&!r->closing&&Same(r->pin.actor,actor)&&r->source.actionRevision==action&&
       r->source.victim==Victim::ClientPlayer&&r->source.phase!=Phase::Ended&&Reciprocal(r->pin,r->pair)&&(!r->epoch.Valid()||r->epoch==epoch)){
        if(revision<=r->mashReceived)ok=true;
        else if(revision==r->mashReceived+1&&r->incomingCount<MashCount){
            r->incoming[(r->incomingHead+r->incomingCount)%MashCount]={revision,receivedAt};++r->incomingCount;r->mashReceived=revision;r->epoch=epoch;ok=true;
        }
    }
    ReleaseSRWLockExclusive(&pairLock);return ok;
}
bool NpcPairedNativeProducer(uintptr_t actor,uintptr_t caller){
    if(caller!=0x322111||!base)return true;
    CathodeGuard execution;if(!execution.section)return true;
    Row* row=nullptr;Pin pin;Pair pair;Mash mash;bool host=false,allow=true;
    AcquireSRWLockExclusive(&pairLock);
    for(auto& r:rows)if(r.allocated&&Joe(r.pin)&&r.pair.started&&r.pair.victim.body==actor&&Reciprocal(r.pin,r.pair)){
        row=&r;pin=r.pin;pair=r.pair;host=r.host;
        if(!r.host&&!r.pair.victim.remote){
            allow=false;const uint32_t recognition=Word(actor+0x31C),input=Word(recognition+0x44),now=GetTickCount();
            const bool ending=r.eventCount&&r.events[r.eventHead].event.phase==Phase::Ended;
            if(!r.busy&&!r.closing&&!ending&&r.applied.actionRevision&&r.applied.victim==Victim::ClientPlayer&&
               Byte(recognition+0x48)&&input&&(Byte(input+0x3FC)&1)&&!(Word(pair.victimAction+8)&2)&&
               Byte(pair.attackerAction+0xBF)&&now!=r.lastInputTick){
                r.lastInputTick=now;
                if(r.outgoingCount<MashCount){r.outgoing[(r.outgoingHead+r.outgoingCount)%MashCount]={++r.mashNext,now};++r.outgoingCount;
                    if(r.mashNext==1&&PairedLogBudget())AIMP_INFO("npc paired: replica actor=%u action=%llu: first struggle press captured for the host's grab",
                        r.pin.actor.id,static_cast<unsigned long long>(r.applied.actionRevision));}
                else{++r.expired;r.reason="mash_press_dropped_queue_full";} // drop one press, keep the encounter
            }
        }
        if(r.host&&!r.busy&&!r.closing&&r.incomingCount){mash=r.incoming[r.incomingHead];r.busy=true;}
        break;
    }
    ReleaseSRWLockExclusive(&pairLock);
    if(row&&host&&mash.revision){
        const auto before=Word(pair.attackerAction+0xC0);bool consumed=false,expired=Since(GetTickCount(),mash.receivedAt)>DispatchMs;
        AcquireSRWLockShared(&pairLock);
        const bool current=row->allocated&&!row->closing&&Same(row->pin.actor,pin.actor)&&row->incomingCount&&
            row->incoming[row->incomingHead].revision==mash.revision&&row->pair.actionRevision==pair.actionRevision;
        ReleaseSRWLockShared(&pairLock);
        bool released=false;uint32_t after=before,threshold=0;
        if(current&&!expired&&Reciprocal(pin,pair)&&Byte(pair.attackerAction+0xBF)){
            using MashFn=void (__thiscall*)(void*,const uint32_t*);
            const auto attributes=Word(pin.actor.body+0x1154);threshold=attributes?(Word(attributes+0x2C4)&0xffff):0;
            reinterpret_cast<MashFn>(base+0x25F300)(reinterpret_cast<void*>(pair.attackerAction),pair.victim.pair);
            // At the threshold 25F300 dispatches the native break: the pair is
            // no longer reciprocal and the old action may already be replaced.
            released=!Reciprocal(pin,pair);if(!released)after=Word(pair.attackerAction+0xC0);
            consumed=released||after>before;
        }
        AcquireSRWLockExclusive(&pairLock);
        if(row->allocated&&Same(row->pin.actor,pin.actor)){
            row->busy=false;
            const bool queued=row->incomingCount&&row->incoming[row->incomingHead].revision==mash.revision;
            if(queued&&(consumed||expired)){row->incomingHead=(row->incomingHead+1)%MashCount;--row->incomingCount;}
            // A late press is dropped and ACKed, never replayed late. The host
            // stays authoritative for escape; the encounter continues.
            if(consumed||expired)row->mashApplied=mash.revision;
            if(consumed)++row->mashDispatched;
            if(expired){++row->expired;row->reason="mash_press_expired_dropped";}
        }
        ReleaseSRWLockExclusive(&pairLock);
        if(consumed&&PairedLogBudget()){
            if(released)AIMP_INFO("npc paired: host actor=%u action=%llu: client struggle press %u reached threshold %u; native break dispatched",
                pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),mash.revision,threshold);
            else AIMP_INFO("npc paired: host actor=%u action=%llu: client struggle press %u applied, progress %u/%u",
                pin.actor.id,static_cast<unsigned long long>(pair.actionRevision),mash.revision,after,threshold);
        }
    }
    return allow;
}
bool NpcPairedNativeRead(const NpcPositionActor& actor,Event& applied,uint32_t& mashApplied){
    applied={};mashApplied=0;AcquireSRWLockShared(&pairLock);auto* r=Find(actor.path);bool ok=false;
    if(r&&Same(r->pin.actor,actor)&&Exact(r->pin)){
        applied=r->host?r->source:r->applied;mashApplied=r->mashApplied;ok=applied.actionRevision!=0;
    }
    ReleaseSRWLockShared(&pairLock);return ok;
}
bool NpcPairedNativeReadMash(const NpcPositionActor& actor,Event& event,uint32_t& revision){
    event={};revision=0;AcquireSRWLockShared(&pairLock);auto* r=Find(actor.path);bool ok=false;
    if(r&&!r->host&&!r->closing&&Same(r->pin.actor,actor)&&r->outgoingCount&&Reciprocal(r->pin,r->pair)){
        event=r->applied;revision=r->outgoing[r->outgoingHead].revision;ok=event.actionRevision&&event.phase!=Phase::Ended;
    }
    ReleaseSRWLockShared(&pairLock);return ok;
}
void NpcPairedNativeWindow(const NpcPositionActor& actor,const npc_position::Epoch& epoch,uint64_t action){
    AcquireSRWLockExclusive(&pairLock);auto* r=Find(actor.path);
    if(r&&!r->host&&!r->closing&&Same(r->pin.actor,actor))r->window.Told(epoch,action);
    ReleaseSRWLockExclusive(&pairLock);
}
void NpcPairedNativeAckMash(const NpcPositionActor& actor,uint64_t action,uint32_t revision){
    AcquireSRWLockExclusive(&pairLock);auto* r=Find(actor.path);
    if(r&&!r->host&&Same(r->pin.actor,actor)&&r->applied.actionRevision==action&&revision<=r->mashNext&&revision>r->mashAcked){
        r->mashAcked=revision;while(r->outgoingCount&&r->outgoing[r->outgoingHead].revision<=revision){r->outgoingHead=(r->outgoingHead+1)%MashCount;--r->outgoingCount;}
    }
    ReleaseSRWLockExclusive(&pairLock);
}
bool NpcPairedNativeOwned(const NpcPositionActor& actor,uint64_t revision){
    AcquireSRWLockShared(&pairLock);auto* r=Find(actor.path);
    const bool owned=r&&OwnsPair(*r)&&Same(r->pin.actor,actor)&&(!revision||revision==(r->host?r->source.actionRevision:r->applied.actionRevision))&&StillNative(r->pin,r->pair);
    ReleaseSRWLockShared(&pairLock);return owned;
}
const char* NpcPairedNativeHostAlienGrab(uintptr_t alien){
    if(!base||!NpcPairedNativeAlienAvailable())return "grab_api_unavailable";
    CathodeGuard execution;if(!execution.section)return "grab_native_phase_busy";
    Pin pin;Pair pair;bool found=false;
    AcquireSRWLockShared(&pairLock);
    for(const auto& r:rows)if(r.allocated&&r.host&&!r.closing&&!r.busy&&GenericAlien(r.pin)&&r.pin.actor.body==alien){
        found=!r.pair.started||r.pair.finished;pin=r.pin;break;}
    ReleaseSRWLockShared(&pairLock);
    if(!found||!Exact(pin))return "grab_no_idle_host_alien_row";
    if(!ResolvePlayer(true,Victim::ClientPlayer,pin.actor.generation,pair.victim))return "grab_copy_identity";
    const auto victim=pair.victim.body;
    if(!(Word(alien+0x33C)&0xffff)||!(Word(victim+0x33C)&0xffff))return "grab_participant_dead";
    if(Byte(alien+0x297)||Byte(victim+0x297))return "grab_participant_paired";
    if(npc_unseen_gate::Resting(alien,victim,GetTickCount()))return "grab_attacker_rests";      // its own selector would not ask either (fair_grab.cpp)
    pair.selector=Word(alien+0x34B4);
    if(!pair.selector||Word(pair.selector)!=base+0xECC330||Word(Word(pair.selector+4)+0x128)!=alien)return "grab_selector_owner";
    const auto table=Word(pair.selector+0x1C0),count=table?Word(table+8):0;unsigned index=count;
    for(unsigned i=0;i<count&&i<25;++i)if((Byte(pair.selector+0x20+i*0x10)&4)&&Descriptor(pair.selector,i,pair.descriptor,false)){index=i;break;}
    if(index>=count)return "grab_no_matching_descriptor";
    selection={true,false,pair.selector,victim,pair.descriptor,index,1};
    uint32_t status[2]{};
    using BeginFn=void (__stdcall*)(void*,void*,uint32_t*,uint32_t);
    reinterpret_cast<BeginFn>(base+0x2DC310)(reinterpret_cast<void*>(alien),reinterpret_cast<void*>(victim),status,5);
    const bool selected=selection.used;selection={};
    if(!selected)return "grab_native_selection_unused";
    if(status[1]==8)return "grab_native_status8";
    if(!BindAttacker(pin,pair))return "grab_native_attacker_not_bound";
    if(Byte(pair.attackerAction+8)&6)return "grab_native_enter_refused";
    if(const char* why=ActivityAcquire(pin,pair))return why;
    // The row's own capture journals the grab (as the Begin hook would); its
    // Tick releases the request once the native pair has ended.
    bool stored=false;
    AcquireSRWLockExclusive(&pairLock);
    for(auto& r:rows)if(r.allocated&&r.host&&!r.busy&&Same(r.pin.actor,pin.actor)){
        if(CaptureRow(&r,pin.actor)&&r.pair.started&&r.pair.attackerAction==pair.attackerAction&&!ActivityHeld(r.pair)){
            r.pair.activityRequest=pair.activityRequest;r.pair.activityControl=pair.activityControl;stored=true;}
        break;}
    ReleaseSRWLockExclusive(&pairLock);
    if(!stored){ActivityRelease(pin,pair);return "grab_host_row_capture_failed";}
    if(PairedLogBudget())AIMP_INFO("npc paired: host lever began Alien actor=%u grab of the client's copy, descriptor index %u",pin.actor.id,index);
    return nullptr;
}
bool NpcPairedNativeVictimBeginPending(uintptr_t body){
    if(!base||!body||body!=npc_position_native::NativePlayer(base,Read))return false;
    const auto now=GetTickCount();bool pending=false;
    AcquireSRWLockShared(&pairLock);
    for(const auto& r:rows){
        if(!r.allocated||r.host||r.closing||!GenericAlien(r.pin)||r.pair.failed)continue;
        // Dispatched, victim not attached yet: the native attach still needs a living victim.
        if(r.pair.started&&!r.pair.finished&&!r.pair.attached&&!r.pair.presentationRefused&&
           r.pair.victim.body==body&&Since(now,r.pair.startedAt)<=VictimDeathHoldMs){pending=true;break;}
        if(!r.eventCount)continue;
        const auto& head=r.events[r.eventHead];
        // On a client the ClientPlayer victim is its own local player.
        if(head.event.phase==Phase::Ended||head.event.victim!=Victim::ClientPlayer||Since(now,head.receivedAt)>BeginDispatchMs)continue;
        if(r.pair.started&&r.pair.actionRevision==head.event.actionRevision)continue;
        pending=true;break;
    }
    ReleaseSRWLockShared(&pairLock);return pending;
}
bool NpcPairedNativeBusy(){
    AcquireSRWLockShared(&pairLock);bool busy=false;
    for(const auto& r:rows)if(r.allocated&&OwnsPair(r)&&(r.busy||(r.pair.started&&!r.pair.finished&&StillNative(r.pin,r.pair)))){busy=true;break;}
    ReleaseSRWLockShared(&pairLock);return busy;
}
bool NpcPairedNativeQuiescent(){return !NpcPairedNativeBusy();}
const char* NpcPairedNativeBusyReason(){
    AcquireSRWLockShared(&pairLock);const char* why="idle";
    for(const auto& r:rows)if(r.allocated&&OwnsPair(r)){
        if(r.busy){why="row_in_native_phase";break;}
        if(r.pair.started&&!r.pair.finished&&StillNative(r.pin,r.pair)){why=Attacker(r.pin,r.pair)?"attacker_action_current":"victim_action_current";break;}
    }
    ReleaseSRWLockShared(&pairLock);return why;
}
namespace {
bool TakeFaultLane(Event& event,bool legacy){
    event={};AcquireSRWLockExclusive(&pairLock);bool available=false;
    for(unsigned i=0;i<faultCount;++i)if(faults[(faultHead+i)%ActorCount].legacy==legacy){
        event=faults[(faultHead+i)%ActorCount].event;available=true;
        for(unsigned j=i;j+1<faultCount;++j)faults[(faultHead+j)%ActorCount]=faults[(faultHead+j+1)%ActorCount];
        --faultCount;break;
    }
    ReleaseSRWLockExclusive(&pairLock);return available;
}}
bool NpcPairedNativeTakeFault(Event& event){return TakeFaultLane(event,false);}
bool NpcPairedNativeTakeFaultAlien(Event& event){return TakeFaultLane(event,true);}
NpcCatch NpcPairedNativeCatches(uintptr_t joe,uintptr_t player){
    // [body+34B4] vt+50: the selector, a Joe's own component gives itself (A4610), a person's gives none (27BA7A).
    const uintptr_t mind=joe?Word(joe+0x34B4):0;
    if(!base||!originalCounters||!player||!mind||Word(Word(mind)+0x50)!=base+0xA4610)return NpcCatch::No;
    const auto unbegun=blowsNotBegun.load();
    __try{return CounterAnswer(reinterpret_cast<void*>(mind),player)?NpcCatch::Yes:blowsNotBegun.load()!=unbegun?NpcCatch::TooFar:NpcCatch::No;}__except(EXCEPTION_EXECUTE_HANDLER){return NpcCatch::No;}
}
void NpcPairedNativeHostStruck(uint32_t leaf,uint32_t parent,NpcBlowWord word){
    if(!base||!leaf||!parent)return;
    const auto body=BodyOf(leaf,parent);const auto now=GetTickCount();
    AcquireSRWLockExclusive(&staggerLock);if(auto* s=StaggerOf(body,now)){if(word==NpcBlowWord::Counted)s->preview.Counted();else if(word==NpcBlowWord::Caught)s->preview.Caught(now);else s->preview.Struck(now);}ReleaseSRWLockExclusive(&staggerLock);
}
void NpcPairedNativeShown(const entity_path::Path& path,uint64_t encounter){
    AcquireSRWLockExclusive(&pairLock);if(auto* r=Find(path))if(r->host&&r->source.actionRevision==encounter)r->shown=encounter;ReleaseSRWLockExclusive(&pairLock);
}
void NpcPairedNativeRemove(const entity_path::Path& path,uint64_t encounter){
    CathodeGuard execution;AcquireSRWLockExclusive(&pairLock);
    if(auto* r=Find(path)){
        // An Abort of an earlier grab does not end the one that runs now.
        if(encounter&&r->host&&r->source.actionRevision&&r->source.actionRevision!=encounter){ReleaseSRWLockExclusive(&pairLock);return;}
        if(encounter&&r->host&&!r->closing){
            NotShown(*r,encounter,"the friend's game cannot show it");}
        // The host has let this one go: its last states may still be under way.
        if(encounter&&!r->host&&r->epoch.Valid())refused.Note(r->pin.actor.body,Life(r->pin.actor),r->epoch.hostNonce,encounter);
        Close(*r,"removed");}
    if(execution.section)ReclaimClosed();else ReclaimUnavailable();
    ReleaseSRWLockExclusive(&pairLock);if(execution.section)DrainReleased();
}
void NpcPairedNativeClear(){
    // Global cleanup retains the same per-row retirement contract.
    CathodeGuard execution;AcquireSRWLockExclusive(&pairLock);outcomes.Reset();for(auto& r:rows)if(r.allocated){Close(r,"clearing");r.leaves=true;}
    if(execution.section)ReclaimClosed();else ReclaimUnavailable();
    ReleaseSRWLockExclusive(&pairLock);if(execution.section)DrainReleased();
}
bool NpcPairedNativeRetireReady(const NpcPositionActor& actor){
    AcquireSRWLockShared(&pairLock);const bool ready=Find(actor.path)==nullptr;
    ReleaseSRWLockShared(&pairLock);return ready;
}
bool NpcPairedNativeSourceQuiet(const NpcPositionActor& actor){
    CathodeGuard execution;if(!execution.section)return false;
    AcquireSRWLockShared(&pairLock);const auto* r=Find(actor.path);
    bool quiet=r&&r->host&&GenericRow(r->pin)&&Same(r->pin.actor,actor)&&Exact(r->pin)&&
        !r->closing&&!r->busy&&!r->faulted&&!r->pair.failed&&!r->pair.held&&
        !r->eventCount&&!r->incomingCount&&!r->outgoingCount&&
        (!r->source.actionRevision||r->source.phase==Phase::Ended)&&
        (!r->pair.started||r->pair.finished)&&!(Word(actor.body+0x294)>>24);
    if(quiet){const auto action=Word(actor.body+0x36C),vt=Word(action);
        quiet=action&&Word(action+4)==actor.body&&vt!=base+0xEAE1B8&&vt!=base+0xEAE278&&vt!=base+0xEAE4B8&&
            vt!=base+0xEAE5D0&&vt!=base+0xEAE690;
        for(const auto& t:terminals)if(t.token&&Same(t.actor,actor))quiet=false;
    }
    ReleaseSRWLockShared(&pairLock);return quiet;
}
void NpcPairedNativeClearAndroid(){
    // Every generic-roster row (the Joes and the generic-path Alien).
    CathodeGuard execution;AcquireSRWLockExclusive(&pairLock);for(auto& r:rows)if(r.allocated&&GenericRow(r.pin))Close(r,"generic_clearing");
    if(execution.section)ReclaimClosed();else ReclaimUnavailable();ReleaseSRWLockExclusive(&pairLock);if(execution.section)DrainReleased();
}
void NpcPairedNativeClearAlien(){
    CathodeGuard execution;AcquireSRWLockExclusive(&pairLock);for(auto& r:rows)if(r.allocated&&r.pin.legacyAlien)Close(r,"alien_clearing");
    if(execution.section)ReclaimClosed();else ReclaimUnavailable();ReleaseSRWLockExclusive(&pairLock);if(execution.section)DrainReleased();
}
std::string NpcPairedNativeJson(){
    std::ostringstream out;out<<"{\"available\":"<<(NpcPairedNativeAvailable()?"true":"false")
        <<",\"directorGate\":"<<(directorGate?"true":"false")<<",\"directorOverrides\":"<<directorOverrides.load()
        <<",\"alienAvailable\":"<<(NpcPairedNativeAlienAvailable()?"true":"false")<<",\"alienEligibilityWaived\":"<<alienEligibilityWaived.load()
        <<",\"leftoversEnded\":"<<leftoversEnded.load()<<",\"reservationsFreed\":"<<reservationsFreed.load()<<",\"letGo\":"<<letGo.load()<<",\"reactionsHeld\":"<<reactionsHeld.load()<<",\"activitiesEnded\":"<<activitiesEnded.load()<<",\"windowsOpened\":"<<windowsOpened.load()<<",\"staggersEnded\":"<<staggersEnded.load()
        <<",\"rested\":"<<npc_unseen_gate::rested.load()<<",\"blowsNotBegun\":"<<blowsNotBegun.load()<<",\"spentEnded\":"<<spentEnded.load()<<",\"silentEnded\":"<<silentEnded.load()<<",\"whenShown\":{\"on\":"<<(CountsWhenShown()?"true":"false")<<",\"kept\":"<<outcomesKept.load()<<",\"fallen\":"<<outcomesFallen.load()<<",\"void\":"<<outcomesVoid.load()
        <<",\"waitedMs\":"<<outcomeWaitedMs.load()<<",\"aliensLetGo\":"<<aliensLetGo.load()<<"},\"copyKill\":"<<NpcCopyKillJson()<<",\"actors\":[";
    AcquireSRWLockShared(&pairLock);bool first=true;
    for(const auto& r:rows)if(r.allocated){if(!first)out<<',';first=false;
        out<<"{\"id\":"<<r.pin.actor.id<<",\"generation\":"<<r.pin.actor.generation<<",\"kind\":"<<r.pin.kind
           <<",\"legacy\":"<<(r.pin.legacyAlien?"true":"false")<<",\"host\":"<<(r.host?"true":"false")
           <<",\"closing\":"<<(r.closing?"true":"false")<<",\"nativeStarted\":"<<(r.pair.started?"true":"false")
           <<",\"nativeAttached\":"<<(r.pair.attached?"true":"false")<<",\"cleanupDispatched\":"<<r.cleanupDispatched
           <<",\"failed\":"<<(r.pair.failed?"true":"false")<<",\"finished\":"<<(r.pair.finished?"true":"false")
           <<",\"sourceRevision\":"<<r.source.actionRevision<<",\"appliedRevision\":"<<r.applied.actionRevision
           <<",\"appliedSequence\":"<<r.applied.eventSequence<<",\"queued\":"<<r.eventCount<<",\"received\":"<<r.received
           <<",\"beginDispatched\":"<<r.dispatched<<",\"ended\":"<<r.ended<<",\"rejected\":"<<r.rejected
           <<",\"expired\":"<<r.expired<<",\"mashQueued\":"<<r.outgoingCount<<",\"mashApplied\":"<<r.mashApplied
           <<",\"mashCaptured\":"<<r.mashNext<<",\"mashAcked\":"<<r.mashAcked<<",\"mashReceived\":"<<r.mashReceived
           <<",\"mashIncoming\":"<<r.incomingCount<<",\"mashDispatched\":"<<r.mashDispatched
           <<",\"sourcePhase\":"<<unsigned(r.source.phase)<<",\"sourceEnd\":"<<unsigned(r.source.end)
           <<",\"sourceVictim\":"<<(r.source.actionRevision?unsigned(r.source.victim):0u)
           <<",\"appliedPhase\":"<<unsigned(r.applied.phase)<<",\"appliedEnd\":"<<unsigned(r.applied.end)
           <<",\"appliedVictim\":"<<(r.applied.actionRevision?unsigned(r.applied.victim):0u)
           <<",\"presentationRefused\":"<<r.refused<<",\"superseded\":"<<r.superseded<<",\"activityHeld\":"<<(ActivityHeld(r.pair)?"true":"false")
           <<",\"reason\":\""<<r.reason<<"\"}";
    }
    ReleaseSRWLockShared(&pairLock);out<<"]}";return out.str();
}
}
