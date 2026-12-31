// Join arrival beside the host (game/join_arrival.h).
#include "game/join_arrival.h"
#include "game/join_arrival_policy.h"
#include "game/character_spawn.h"
#include "game/d3d11_hooks.h"
#include "game/npc_position_native.h"
#include "game/player_teleport.h"
#include "game/player_swap.h"
#include "game/stand_inside.h"
#include "game/full_player_copy.h"
#include "core/log.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace ja=join_arrival;
uintptr_t image=0;bool checked=false,available=false,faulted=false;
SRWLOCK lock=SRWLOCK_INIT;
bool Copy(uintptr_t p,void* out,size_t n){if(!p)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(p),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t p){uint32_t v=0;Copy(p,&v,4);return v;}
uint8_t Byte(uintptr_t p){uint8_t v=0;Copy(p,&v,1);return v;}
bool Read(uintptr_t p,uint32_t* out){return Copy(p,out,4);}

// --- navmesh -----------------------------------
// 43C220 thiscall(filter): the default path filter. 448720 cdecl(navmesh, pos, extents, filter, &ref,
// &nearest): findNearestPoly; DT_SUCCESS 0x40000000. Filter (passFilter 43BD70 on poly area +20):
// [0] admittance mask (bits 11-15 of the area; PLAYER = 1: the player-only manual links 3114/3246 admit
// 00001), [1] off-mesh link types (0: none), [2]/[3] height class max/min (bits 20-21; crawlspaces are
// 1), [6] excluded markup (bits 22-24; Normal 1, Backstage 2 = the vents). The navmesh is
// [[world+0x24]+0x18], world = [12F0C88].
using FilterInit=void(__thiscall*)(void*);
using Nearest=uint32_t(__cdecl*)(uint32_t,const float*,const float*,const void*,uint32_t*,float*);
alignas(16) uint8_t filter[0x60]{};
int CallFilterInit(){__try{reinterpret_cast<FilterInit>(image+0x3C220)(filter);return 0;}__except(EXCEPTION_EXECUTE_HANDLER){return 1;}}
int CallNearest(uint32_t nav,const float* p,const float* e,uint32_t* ref,float* out,uint32_t& status){
    __try{status=reinterpret_cast<Nearest>(image+0x48720)(nav,p,e,filter,ref,out);return 0;}__except(EXCEPTION_EXECUTE_HANDLER){return 1;}}
bool Install(uintptr_t base){
    if(checked)return available;checked=true;image=base;
    // 43C220: xorps xmm0,xmm0; movss xmm1,[abs] (relocated: skipped). 448720: sub esp,238h; push ebx; mov ebx,[esp+250h].
    static const uint8_t init[]={0x0F,0x57,0xC0,0xF3,0x0F,0x10,0x0D},nearest[]={0x81,0xEC,0x38,0x02,0x00,0x00,0x53,0x8B,0x9C,0x24,0x50,0x02};
    uint8_t a[sizeof(init)]{},b[sizeof(nearest)]{};
    available=Copy(base+0x3C220,a,sizeof(a))&&!std::memcmp(a,init,sizeof(a))&&Copy(base+0x48720,b,sizeof(b))&&!std::memcmp(b,nearest,sizeof(b));
    if(!available)AIMP_WARN("join arrival: navmesh query signatures differ (43C220/448720); a joining client keeps the image's position");
    return available;
}
uint32_t NavMesh(){const auto world=Word(image+0x12F0C88),owner=world?Word(world+0x24):0;return owner?Word(owner+0x18):0;}
bool PrepareFilter(){
    if(CallFilterInit()){faulted=true;return false;}
    const uint32_t mask=1,links=0,maxHeight=0,minHeight=0,exclude=0x6;
    std::memcpy(filter+0x00,&mask,4);std::memcpy(filter+0x04,&links,4);std::memcpy(filter+0x08,&maxHeight,4);
    std::memcpy(filter+0x0C,&minHeight,4);std::memcpy(filter+0x18,&exclude,4);return true;
}
struct Snap {
    uint32_t nav=0;
    bool operator()(ja::Vec p,ja::Vec e,ja::Vec& out){
        if(faulted||!nav)return false;
        const float pos[3]={p.x,p.y,p.z},ext[3]={e.x,e.y,e.z};float q[3]{};uint32_t ref=0,status=0;
        if(CallNearest(nav,pos,ext,&ref,q,status)){faulted=true;return false;}
        out={q[0],q[1],q[2]};return (status&0x40000000u)&&ref&&ja::Finite(out);
    }
};

// --- host -----------------------------------------------------------------------------------
// The local player as the fresh image serializes it (fresh_checkpoint.cpp): world+0x44 -> +0x3BC0.
uintptr_t LocalPlayer(){
    const auto world=Word(image+0x12F0C88),inventory=world?Word(world+0x44):0,player=inventory?Word(inventory+0x3BC0):0;
    return player&&Word(player)==image+0xEF5D80?player:0;
}
// Standing normally: alive, not hidden (body+423C bits 13/14/21/31, invisible +2D9, hiding commands
// +3570/+3574), not crouched (+2AF), not grabbed (+297), not in the post-load/scripted modes 5/9.
bool Standing(uintptr_t body){
    uint16_t hp=0;Copy(body+0x33C,&hp,2);const auto mode=Word(body+0x2CF0);
    if(!hp||Byte(body+0x297)||mode==5||mode==9||Byte(body+0x2AF)||Byte(body+0x2D9)||Word(body+0x3570)||Word(body+0x3574))return false;
    for(unsigned bit:{13u,14u,21u,31u})if(Byte(body+0x423C+bit))return false;
    return true;
}
struct HostState {
    bool want=false,chosen=false,standing=false;ja::Result result;ja::Vec root;float yaw=0;
    uint32_t chosenAt=0,choices=0,misses=0,generation=0,trail=0;
};
HostState host;          // under `lock`
bool ownWant=false;      // under `lock`: the client's own player is the one a point is wanted beside (JoinArrivalBesideOwn)
// The place the friend's image carries (JoinArrivalImagePlaced), under `lock`.
struct ImagePlace {bool valid=false;uint32_t generation=0,at=0;ja::Vec point;} placed;
constexpr uint32_t PlacedMs=180000;       // an image nobody loaded within this is forgotten
constexpr float PlacedKeepM=4.f,PlacedKeepRiseM=1.5f;   // this player walked on farther than that: a new point, by teleport
bool PlacedHolds(uint32_t generation,uint32_t now){return placed.valid&&placed.generation==generation&&now-placed.at<PlacedMs;}
void PublishPlaced(uint32_t now){
    host.result=ja::Result{};host.result.source=ja::Source::Ring;host.result.point=host.result.anchor=placed.point;host.result.anchored=true;
    host.result.reason="the_image_carries_it";host.chosen=true;host.chosenAt=now;host.generation=placed.generation;}
ja::Trail trail;         // frame pass only
uint32_t lastChoice=0;
constexpr uint32_t ChooseEveryMs=500;

// The partner's copy on this machine (JoinArrivalBesidePhase). Frame pass only.
struct Beside {ja::Trail trail;ja::Vec point;bool chosen=false;uint32_t last=0;};
Beside beside;

// --- client ---------------------------------------------------------------------------------
struct ClientState {
    bool received=false,done=false,queued=false,verified=false,byImage=false;ja::Vec point;uint32_t offers=0,generation=0;
    ULONGLONG nearSince=0;uint64_t nearFrame=0;float nearY=0;
    ULONGLONG since=0,settledAt=0,queuedAt=0,finishedAt=0;uint64_t sinceFrame=0;unsigned attempts=0;float root[3]{};
    char reason[96]="idle";
};
ClientState client;      // under `lock`
// As the twin arrival placement (twin.cpp ArrivalReady): let the freshly loaded player settle
// (its post-load mode 5 lasts frames), then one fixed-point native teleport. Was 3 s and 90 frames, and 2 s of proof:
// five of the 50 s a level change took between two PCs. A refused teleport is asked again (QueueMs).
constexpr ULONGLONG SettleMs=1000,QueueMs=10000,TotalMs=30000,SettleLimitMs=60000;
constexpr uint64_t SettleFrames=30;
// The point is navmesh floor the host chose beside itself: a short proof of the landing is enough
// (the teleport's own fall / snap-back checks still run and recover to the origin).
constexpr uint32_t ProofMs=1000,QuickProofMs=300;constexpr ULONGLONG QuickSettleMs=250;constexpr uint64_t QuickFrames=8;constexpr ULONGLONG QuickHeldMs=3000;
// Already standing at the point, because the image put it there: seen for a moment is enough. A point is at least 1.2 m from the host
// (join_arrival_policy.h MinHostM), so an image without the place never looks like one. A fall of 0.25 s is 0.3 m.
constexpr float ThereM=0.35f,ThereRiseM=0.5f,ThereFallM=0.15f;
constexpr ULONGLONG ThereMs=250,ThereBusyMs=1500;   // ThereBusyMs: the post-load body mode (5) may last this long at most
constexpr uint64_t ThereFrames=10;
constexpr ULONGLONG ThereLimitMs=5000;   // a floor that never comes to rest (a lift): the teleport, whose own limits then count
enum class There : uint8_t {No,Looking,Yes};
There StandsThere(ClientState& c,ULONGLONG now){
    const uintptr_t base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint32_t body=npc_position_native::NativePlayer(base,Read);float root[3]{};
    if(!body||!Copy(body+0x70,root,12))return There::No;
    const ja::Vec at{root[0],root[1],root[2]};
    if(!ja::Finite(at)||ja::HDist(at,c.point)>ThereM||std::fabs(at.y-c.point.y)>ThereRiseM){c.nearSince=0;return There::No;}
    std::memcpy(c.root,root,12);const auto frame=D3D11FrameCount();
    if(!c.nearSince||std::fabs(at.y-c.nearY)>ThereFallM){c.nearSince=now;c.nearFrame=frame;c.nearY=at.y;return There::Looking;}
    if(now-c.nearSince<ThereMs||frame-c.nearFrame<ThereFrames)return There::Looking;
    const auto mode=Word(body+0x2CF0);
    return (mode==5||mode==9)&&now-c.nearSince<ThereBusyMs?There::Looking:There::Yes;
}
void Finish(ClientState& c,bool verified,const char* why){
    c.done=true;c.verified=verified;c.finishedAt=GetTickCount64();strncpy_s(c.reason,why,_TRUNCATE);
    LogWrite(verified?"INFO":"WARN","join arrival: generation %u %s after %llu ms (point %.3f,%.3f,%.3f root %.3f,%.3f,%.3f; the level let go after %llu ms, the teleport was asked for after %llu)",
        c.generation,why,c.finishedAt-c.since,c.point.x,c.point.y,c.point.z,c.root[0],c.root[1],c.root[2],c.settledAt?c.settledAt-c.since:0ULL,c.queuedAt?c.queuedAt-c.since:0ULL);
}
}

void JoinArrivalHostPhase(uintptr_t base){
    if(!Install(base))return;
    const auto body=LocalPlayer();if(!body)return;
    float root[3]{},yaw=0;if(!Copy(body+0x70,root,12))return;Copy(body+0x174,&yaw,4);
    const ja::Vec at{root[0],root[1],root[2]};if(!ja::Finite(at))return;
    const bool standing=Standing(body);const auto generation=CharacterSpawnGeneration();
    if(trail.generation!=generation)trail.Reset(generation);
    if(standing)trail.Note(generation,at);
    AcquireSRWLockShared(&lock);const bool want=host.want||ownWant;ReleaseSRWLockShared(&lock);
    const auto now=GetTickCount();
    if(!want||faulted||(lastChoice&&now-lastChoice<ChooseEveryMs))return;
    lastChoice=now;
    AcquireSRWLockExclusive(&lock);
    float inside[3]{};const bool behind=StandInsidePlace(inside);          // not beside this player: in the room behind the locked door
    if(behind&&!PlacedHolds(generation,now)){placed=ImagePlace{};placed.valid=true;placed.generation=generation;placed.at=now;placed.point={inside[0],inside[1],inside[2]};}
    const bool had=PlacedHolds(generation,now),keep=had&&(behind||(ja::HDist(at,placed.point)<=PlacedKeepM&&std::fabs(at.y-placed.point.y)<=PlacedKeepRiseM));
    if(keep){PublishPlaced(now);host.root=at;host.yaw=yaw;host.standing=standing;host.trail=trail.count;++host.choices;}
    else placed.valid=false;
    ReleaseSRWLockExclusive(&lock);
    if(keep)return;
    if(had)LogWrite("INFO","join arrival: this player walked on; the friend is placed beside it by teleport instead of by its image");
    Snap snap;snap.nav=NavMesh();
    ja::Result r;
    if(!snap.nav)r.reason="no_navmesh";
    else if(!PrepareFilter())r.reason="filter_init_faulted";
    else r=ja::Choose(at,yaw,standing,trail,snap);
    if(faulted){r=ja::Result{};r.reason="navmesh_query_faulted";}
    const bool chosen=r.source!=ja::Source::None;
    AcquireSRWLockExclusive(&lock);
    const bool was=host.chosen;const auto before=host.result;
    host.result=r;host.root=at;host.yaw=yaw;host.standing=standing;host.generation=generation;host.trail=trail.count;++host.choices;
    host.chosen=chosen;if(chosen)host.chosenAt=now;else ++host.misses;
    ReleaseSRWLockExclusive(&lock);
    if(chosen!=was||(chosen&&(r.source!=before.source||ja::HDist(r.point,before.point)>1.f)))
        LogWrite(chosen?"INFO":"WARN","join arrival: host at %.2f,%.2f,%.2f (%s, trail %u) -> %s %.2f,%.2f,%.2f, %.2f m away (%s, %u navmesh probes)",
            at.x,at.y,at.z,standing?"standing":"not standing",trail.count,ja::SourceName(r.source),r.point.x,r.point.y,r.point.z,
            chosen?ja::HDist(r.point,at):0.f,r.reason,r.probes);
}
static uint32_t floorNav=0;
bool JoinArrivalFloorReady(uintptr_t base){floorNav=Install(base)&&!faulted?NavMesh():0;return floorNav&&PrepareFilter();}
bool JoinArrivalFloor(ja::Vec p,ja::Vec extent,ja::Vec& out){Snap snap;snap.nav=floorNav;return snap(p,extent,out);}
bool JoinArrivalImagePoint(uintptr_t base,float out[3]){
    if(!Install(base)||faulted)return false;
    // The friend's body was lost behind a door that is locked now: it comes back in there ([net] stand_up_inside).
    if(float inside[3]{};StandInsidePlace(inside)){std::memcpy(out,inside,12);LogWrite("INFO","join arrival: the way to where the friend was is shut; it comes back in there (%.2f,%.2f,%.2f)",inside[0],inside[1],inside[2]);return true;}
    const auto body=LocalPlayer();float root[3]{},yaw=0;if(!body||!Copy(body+0x70,root,12))return false;Copy(body+0x174,&yaw,4);
    const ja::Vec at{root[0],root[1],root[2]};if(!ja::Finite(at))return false;
    if(trail.generation!=CharacterSpawnGeneration())trail.Reset(CharacterSpawnGeneration());
    Snap snap;snap.nav=NavMesh();if(!snap.nav||!PrepareFilter())return false;
    const auto r=ja::Choose(at,yaw,Standing(body),trail,snap);
    if(faulted||r.source==ja::Source::None)return false;
    out[0]=r.point.x;out[1]=r.point.y;out[2]=r.point.z;return true;
}
void JoinArrivalImagePlaced(uint32_t generation,const float* point){
    const auto now=GetTickCount();
    AcquireSRWLockExclusive(&lock);
    placed=ImagePlace{};
    if(point){placed.valid=true;placed.generation=generation;placed.at=now;placed.point={point[0],point[1],point[2]};if(host.want)PublishPlaced(now);}
    ReleaseSRWLockExclusive(&lock);
}
void JoinArrivalBesidePhase(uintptr_t base,uintptr_t body,bool choose){
    if(!Install(base)||!body)return;
    float root[3]{},yaw=0;if(!Copy(body+0x70,root,12))return;Copy(body+0x174,&yaw,4);
    const ja::Vec at{root[0],root[1],root[2]};if(!ja::Finite(at))return;
    const bool standing=Standing(body);const auto generation=CharacterSpawnGeneration();
    if(beside.trail.generation!=generation){beside.trail.Reset(generation);beside.chosen=false;}
    if(standing)beside.trail.Note(generation,at);
    if(!choose){beside.chosen=false;beside.last=0;return;}
    const auto now=GetTickCount();
    if(faulted||(beside.last&&now-beside.last<ChooseEveryMs))return;
    beside.last=now;Snap snap;snap.nav=NavMesh();
    if(!snap.nav||!PrepareFilter()){beside.chosen=false;return;}
    const auto r=ja::Choose(at,yaw,standing,beside.trail,snap);
    beside.chosen=!faulted&&r.source!=ja::Source::None;beside.point=r.point;
}
bool JoinArrivalBesideNow(uintptr_t base,uintptr_t body,float out[3]){
    if(!Install(base)||faulted||!body)return false;
    float root[3]{},yaw=0;if(!Copy(body+0x70,root,12))return false;Copy(body+0x174,&yaw,4);
    const ja::Vec at{root[0],root[1],root[2]};if(!ja::Finite(at))return false;
    if(beside.trail.generation!=CharacterSpawnGeneration()){beside.trail.Reset(CharacterSpawnGeneration());beside.chosen=false;}
    Snap snap;snap.nav=NavMesh();if(!snap.nav||!PrepareFilter())return false;
    const auto r=ja::Choose(at,yaw,Standing(body),beside.trail,snap);if(faulted||r.source==ja::Source::None)return false;
    out[0]=r.point.x;out[1]=r.point.y;out[2]=r.point.z;return true;
}
bool JoinArrivalBesidePoint(float out[3]){
    if(!beside.chosen)return false;out[0]=beside.point.x;out[1]=beside.point.y;out[2]=beside.point.z;return true;
}
void JoinArrivalHostWant(bool want){
    AcquireSRWLockExclusive(&lock);
    // The image can be made before this is first said, and once it is made the host's world may stand still: its place counts at once.
    if(want&&!host.want){host.chosen=false;host.result={};lastChoice=0;const auto now=GetTickCount();if(PlacedHolds(CharacterSpawnGeneration(),now))PublishPlaced(now);}
    if(!want&&host.want)placed.valid=false;
    host.want=want;ReleaseSRWLockExclusive(&lock);
}
bool JoinArrivalHostPoint(float out[3]){
    AcquireSRWLockShared(&lock);const bool ok=host.want&&host.chosen;
    if(ok){out[0]=host.result.point.x;out[1]=host.result.point.y;out[2]=host.result.point.z;}
    ReleaseSRWLockShared(&lock);return ok;
}
void JoinArrivalClientOffer(const float point[3]){
    const ja::Vec p{point[0],point[1],point[2]};if(!ja::Finite(p))return;
    AcquireSRWLockExclusive(&lock);
    if(!client.received||ja::HDist(p,client.point)>0.01f||std::fabs(p.y-client.point.y)>0.01f)
        LogWrite("INFO","join arrival: the host's point %.3f,%.3f,%.3f (offer %u)",p.x,p.y,p.z,client.offers+1);
    client.point=p;client.received=true;++client.offers;ReleaseSRWLockExclusive(&lock);
}
bool JoinArrivalClientHasPoint(){AcquireSRWLockShared(&lock);const bool r=client.received;ReleaseSRWLockShared(&lock);return r;}
bool JoinArrivalClientPlaced(uint32_t generation){AcquireSRWLockShared(&lock);const bool r=client.done&&client.generation==generation;ReleaseSRWLockShared(&lock);return r;}
bool JoinArrivalClientReady(uint32_t generation,bool quick){
    if(!generation)return true;
    AcquireSRWLockExclusive(&lock);
    ClientState& c=client;
    if(!c.received){ReleaseSRWLockExclusive(&lock);return true;}
    const auto now=GetTickCount64();
    if(c.generation!=generation){
        const auto point=c.point;const auto offers=c.offers;
        c=ClientState{};c.received=true;c.point=point;c.offers=offers;c.generation=generation;c.since=now;c.sinceFrame=D3D11FrameCount();
        strncpy_s(c.reason,"settling_loaded_player",_TRUNCATE);
        LogWrite("INFO","join arrival: generation %u loaded (host's image, or both loading with [net] arrival_spread); holding Loaded until this player stands beside the host "
            "(%.3f,%.3f,%.3f)",generation,c.point.x,c.point.y,c.point.z);
    }
    if(c.done){ReleaseSRWLockExclusive(&lock);return true;}
    if(!c.queued&&now-c.since<ThereLimitMs)switch(StandsThere(c,now)){
    case There::Yes:c.byImage=true;Finish(c,true,"placed_by_the_image");ReleaseSRWLockExclusive(&lock);return true;
    case There::Looking:strncpy_s(c.reason,"stands_at_the_point",_TRUNCATE);ReleaseSRWLockExclusive(&lock);return false;
    case There::No:break;
    }
    if(c.settledAt?now-c.settledAt>TotalMs:now-c.since>SettleLimitMs){Finish(c,false,"placement_timeout");ReleaseSRWLockExclusive(&lock);return true;}
    if(!c.settledAt){
        if(now-c.since<(quick?QuickSettleMs:SettleMs)||D3D11FrameCount()-c.sinceFrame<(quick?QuickFrames:SettleFrames)){ReleaseSRWLockExclusive(&lock);return false;}
        c.settledAt=now;
    }
    const uintptr_t base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // The level's own start may still hold the player (body mode 5/9, frames as a rule): a teleport asked for now would only be refused.
    if(quick&&!c.queued&&now-c.settledAt<QuickHeldMs){const uint32_t held=npc_position_native::NativePlayer(base,Read);const auto mode=held?Word(held+0x2CF0):0;
        if(mode==5||mode==9){strncpy_s(c.reason,"the_level_holds_this_player",_TRUNCATE);ReleaseSRWLockExclusive(&lock);return false;}}
    if(!c.queued){
        PlayerTeleportInstall();
        const uint32_t body=PlayerTeleportAvailable()?npc_position_native::NativePlayer(base,Read):0;
        uint32_t id=0;
        if(body&&Read(body+0x50,&id)&&id){
            ++c.attempts;const float floor[3]={c.point.x,c.point.y,c.point.z};
            c.queued=PlayerTeleportQueuePoint(body,id,floor,generation,quick?QuickProofMs:ProofMs);if(c.queued)c.queuedAt=now;
        }
        if(!c.queued){
            if(now-c.settledAt>QueueMs)Finish(c,false,PlayerTeleportAvailable()?"local_player_not_teleportable":"native_teleport_unavailable");
            else strncpy_s(c.reason,"waiting_teleportable_player",_TRUNCATE);
            const bool done=c.done;ReleaseSRWLockExclusive(&lock);return done;
        }
        strncpy_s(c.reason,"teleport_queued",_TRUNCATE);
    }
    const PlayerTeleportSnapshot t=PlayerTeleportRead();
    std::memcpy(c.root,t.root,sizeof(c.root));
    if(t.generation!=generation)Finish(c,false,"teleport_generation_changed");
    else if(t.state==PlayerTeleportState::Verified)Finish(c,true,"verified");
    else if(t.state==PlayerTeleportState::Failed){char why[96];_snprintf_s(why,sizeof(why),_TRUNCATE,"teleport_failed:%s",t.reason);Finish(c,false,why);}
    else strncpy_s(c.reason,t.state==PlayerTeleportState::Verifying?"verifying_landing":"teleport_queued",_TRUNCATE);
    const bool done=c.done;ReleaseSRWLockExclusive(&lock);return done;
}
bool JoinArrivalBesideOwn(uint32_t generation,bool begin){
    enum class Step : uint8_t {Idle,Point,Walk,Done};
    static Step step=Step::Idle;static uint32_t since=0;static ja::Vec from;          // session thread only
    constexpr uint32_t PointMs=400,WalkMs=1500;constexpr float NearM=0.6f,AsideM=1.f;
    const auto want=[](bool on){AcquireSRWLockExclusive(&lock);if(on&&!ownWant){host.chosen=false;host.result={};lastChoice=0;}ownWant=on;ReleaseSRWLockExclusive(&lock);};
    const auto done=[&](const char* why){want(false);step=Step::Done;LogWrite("INFO","join arrival: this game's new player: %s",why);return true;};
    if(begin){want(false);FullPlayerStepAside(nullptr,0);step=Step::Idle;return false;}
    if(step==Step::Done)return true;
    const auto now=GetTickCount();const uintptr_t base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint32_t body=npc_position_native::NativePlayer(base,Read);float root[3]{};
    if(!body||!Copy(body+0x70,root,12))return done("not readable, it stays where it is");
    const ja::Vec at{root[0],root[1],root[2]};
    if(step==Step::Idle){
        if(!available)return done("no navmesh query, it stays where its script put it");
        if(!Standing(body))return false;          // its script still plays with it (local_swap.h ScriptMs)
        want(true);since=now;from=at;step=Step::Point;return false;
    }
    if(step==Step::Point){
        AcquireSRWLockShared(&lock);const bool chosen=host.chosen&&host.generation==generation;const auto r=host.result;const auto near_=host.root;ReleaseSRWLockShared(&lock);
        if(!chosen||ja::HDist(near_,at)>NearM)return now-since>PointMs?done("no floor beside it, it stays where its script put it"):false;
        if(!Standing(body))return done("something else has begun with it, it stays where it is");
        // A step, never the teleport, not even while the picture is black: a player set down within its first moments came out of it crouched in
        // 6 of 9 runs (suit_off_*), one that walked in none of 12.
        const float dx=r.point.x-at.x,dz=r.point.z-at.z,d=std::sqrt(dx*dx+dz*dz),k=d>AsideM?AsideM/d:1.f;
        const float to[3]={at.x+dx*k,at.y,at.z+dz*k};FullPlayerStepAside(to,WalkMs);want(false);since=now;step=Step::Walk;return false;
    }
    if(step==Step::Walk){
        if(FullPlayerStepsAside()&&now-since<WalkMs+200)return false;
        FullPlayerStepAside(nullptr,0);char walked[120];
        _snprintf_s(walked,sizeof(walked),_TRUNCATE,"walked %.2f m aside in %u ms, from %.2f,%.2f,%.2f",ja::HDist(from,at),now-since,from.x,from.y,from.z);return done(walked);}
    return done("nothing to do");
}
void JoinArrivalReset(){
    AcquireSRWLockExclusive(&lock);
    const bool active=client.queued&&!client.done;
    client=ClientState{};host.chosen=false;host.result={};lastChoice=0;
    ReleaseSRWLockExclusive(&lock);
    if(active)PlayerTeleportCancel();
}
std::string JoinArrivalJson(){
    AcquireSRWLockShared(&lock);const auto h=host;const auto c=client;const auto p=placed;ReleaseSRWLockShared(&lock);
    const auto now=GetTickCount64();
    char out[1024];
    _snprintf_s(out,sizeof(out),_TRUNCATE,
        "{\"host\":{\"want\":%s,\"chosen\":%s,\"source\":\"%s\",\"reason\":\"%s\",\"point\":[%.3f,%.3f,%.3f],\"anchor\":[%.3f,%.3f,%.3f],"
        "\"hostRoot\":[%.3f,%.3f,%.3f],\"distanceM\":%.3f,\"standing\":%s,\"trail\":%u,\"probes\":%u,\"choices\":%u,\"misses\":%u,\"navmesh\":\"%s\"},"
        "\"imagePlace\":%s,\"client\":{\"received\":%s,\"byImage\":%s,\"point\":[%.3f,%.3f,%.3f],\"offers\":%u,\"generation\":%u,\"done\":%s,\"verified\":%s,\"reason\":\"%s\","
        "\"attempts\":%u,\"elapsedMs\":%llu,\"root\":[%.3f,%.3f,%.3f]}}",
        h.want?"true":"false",h.chosen?"true":"false",ja::SourceName(h.result.source),h.result.reason,
        h.result.point.x,h.result.point.y,h.result.point.z,h.result.anchor.x,h.result.anchor.y,h.result.anchor.z,h.root.x,h.root.y,h.root.z,
        h.chosen?ja::HDist(h.result.point,h.root):0.f,h.standing?"true":"false",h.trail,h.result.probes,h.choices,h.misses,
        !checked?"unchecked":faulted?"faulted":available?"available":"unavailable",
        p.valid?"true":"false",c.received?"true":"false",c.byImage?"true":"false",c.point.x,c.point.y,c.point.z,c.offers,c.generation,c.done?"true":"false",c.verified?"true":"false",c.reason,
        c.attempts,c.since?(c.done?c.finishedAt:now)-c.since:0ULL,c.root[0],c.root[1],c.root[2]);
    return out;
}
bool JoinArrivalHostBusy(){
    const auto body=LocalPlayer();if(!body)return false;
    uint16_t hp=0;Copy(body+0x33C,&hp,2);const auto mode=Word(body+0x2CF0);
    return hp&&(mode==5||mode==9)&&!Byte(body+0x423C+31);
}
}
