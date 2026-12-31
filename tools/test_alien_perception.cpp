// Compile the production adapter, including full Android authored binding.
// Native query/result/destruction calls below are explicit boundary doubles;
// this does not establish game detection, combat or two-PC synchronization.
#include <windows.h>
DWORD PerceptionTestTick();
#define GetTickCount PerceptionTestTick
#include "game/alien_perception.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <algorithm>

namespace fixture {
constexpr unsigned Count=9;
unsigned char* module=nullptr;
unsigned char bodies[Count][0x5000]{},local[0x5000]{},remote[0x5000]{};
unsigned char entities[8][6][0x110]{},allocations[8][6][0x20]{},children[8][0x20]{},items[8][4]{};
unsigned char profiles[Count][0x20]{},wrappers[8][0x20]{},physical[8][0x140]{},executors[8][0x20]{};
unsigned char rows[Count][0x40]{},lists[Count][0x20]{},nodes[Count][0x10]{},jobs[Count][0x20]{};
unsigned char systems[8][0x20]{},records[8][0x500]{};
unsigned char remoteWrapper[0x20]{},remotePhysics[0x140]{},remoteService[0x40]{};
unsigned char world[0x80]{},manager[0x120]{},lookup[0x20]{},container[0x20]{},map[8*8]{},players[4]{},remoteProfile[0x20]{};
unsigned pathIndex[8]{12,16,21,10,2,8,3,4};
uint32_t generation=7,now=1000;
unsigned queries[Count]{},results[Count]{},destroys[Count]{};
uintptr_t selected[Count]{};
bool targetValid=true,alienValid=true,makeJobs=true,presentedValid=true;uint8_t partnerTorch=0;
aimp::full_player_input::Frame presented;
aimp::FullPlayerRemoteSnapshot native;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,unsigned at,uint32_t value){std::memcpy(static_cast<unsigned char*>(p)+at,&value,4);}
unsigned RowIndex(uintptr_t row){for(unsigned i=0;i<Count;++i)if(P(rows[i])==row)return i;assert(false);return 0;}
unsigned JobIndex(void* job){for(unsigned i=0;i<Count;++i)if(jobs[i]==job)return i;assert(false);return 0;}
aimp::npc_position::Epoch Epoch(){return {101,202,generation,generation};}
aimp::NpcPositionActor Alien(){aimp::NpcPositionActor a;a.body=P(bodies[8]);a.id=28;a.generation=generation;
    a.entry=P(module)+0x1307A48+8*0xB0;a.physical=0x123400;a.health=6400;
    a.path.count=6;const uint32_t path[]{0x4AF05BFE,0x7560F209,0x6B437243,0x0E1D6202,0xDD350CAA,0xB360341C};
    std::copy(std::begin(path),std::end(path),a.path.ids.begin());return a;}
uintptr_t __cdecl LocalPlayer(){return P(local);}
void __fastcall Query(void*,void*,uintptr_t row){
    using namespace aimp;const auto i=RowIndex(row);++queries[i];selected[i]=SelectedPlayerForCaller(0x31F41D);
    // Preserve a queued native job on repeated queries of this observer.
    if(scope.remote&&selected[i]&&makeJobs&&!Word(P(lists[i])+4)){
        W(jobs[i],0,image+0xEBE458);W(nodes[i],0,P(jobs[i]));W(lists[i],4,1);W(lists[i],12,P(nodes[i]));}
}
void __fastcall Result(void* job,void*,uintptr_t observer,uint32_t,uint32_t,uint32_t,float){
    const auto i=JobIndex(job);assert(observer==P(bodies[i]));++results[i];selected[i]=aimp::SelectedPlayerForCaller(0x31FD3F);
}
void __fastcall Failed(void* job,void*,uintptr_t observer,float){Result(job,nullptr,observer,0,0,0,0);}
void* __fastcall Destroy(void* job,void*,uint32_t flags){const auto i=JobIndex(job);assert(flags==1);++destroys[i];
    W(jobs[i],0,0);W(lists[i],4,0);W(lists[i],12,0);return job;}
void Setup(){
    using namespace aimp;
    if(module){DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48));VirtualFree(module,0,MEM_RELEASE);}
    module=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(module);
    std::memset(bodies,0,sizeof(bodies));std::memset(entities,0,sizeof(entities));std::memset(allocations,0,sizeof(allocations));
    std::memset(rows,0,sizeof(rows));std::memset(lists,0,sizeof(lists));std::memset(jobs,0,sizeof(jobs));
    std::memset(systems,0,sizeof(systems));std::memset(records,0,sizeof(records));
    std::fill(std::begin(queries),std::end(queries),0);std::fill(std::begin(results),std::end(results),0);
    std::fill(std::begin(destroys),std::end(destroys),0);std::fill(std::begin(selected),std::end(selected),0);
    generation=7;now=1000;targetValid=alienValid=makeJobs=true;
    image=P(module);installed=true;status={};observers={};admission=0;scope={};
    queryOriginal=reinterpret_cast<aimp::Query>(&fixture::Query);playerOriginal=&LocalPlayer;
    resultOriginal=reinterpret_cast<aimp::Result>(&fixture::Result);failedOriginal=reinterpret_cast<aimp::Failed>(&fixture::Failed);
    destroyOriginal=reinterpret_cast<aimp::Destroy>(&fixture::Destroy);
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48));
    W(module,0x134EF40,P(manager));W(module,0x12F0C88,P(world));W(world,8,P(manager));W(manager,0x84,1);W(manager,0x80,P(players));W(players,0,P(local));
    W(local,0x50,1);W(remote,0,image+0xEF5D80);W(remote,0x50,99);W(remote,0x64,P(remoteProfile));W(remoteProfile,4,0);
    W(remote,0x7C8,0x10000);W(remote,0x1100,0x20000);W(remote,0x33C,1000|(1000u<<16));
    native={};native.active=native.bound=native.baseline=native.rootValid=native.physicsValid=true;
    native.verified=1;native.peerId=90;native.epoch=91;native.generation=generation;native.actorId=99;
    auto& phase=native.phase;phase.moduleBase=image;phase.body=P(remote);phase.atMs=now;phase.lease=1;
    phase.fresh=phase.controllerRead=phase.pinned=true;phase.link=phase.pinnedLink=0x10000;
    phase.entry=phase.pinnedEntry=image+0x1307A48+10*0xB0;phase.wrapper=phase.pinnedWrapper=P(remoteWrapper);
    phase.physical=phase.pinnedPhysical=P(remotePhysics);phase.service=phase.pinnedService=P(remoteService);
    W(module,0x1307A48+10*0xB0,P(remote));W(module,0x1307A48+10*0xB0+12,P(remoteWrapper));
    W(remoteWrapper,16,P(remotePhysics));W(remote,0x3AD0,P(remoteService));
    W(module,0x1354678,P(lookup));W(lookup,0,P(container));W(container,8,8);W(container,12,P(map));
    W(module,0xFE1D2C+12,image+0x561EF0);
    unsigned order[8]{};for(unsigned i=0;i<8;++i)order[i]=i;
    std::sort(std::begin(order),std::end(order),[](unsigned a,unsigned b){return npc_position_native::Roster()[pathIndex[a]].parent<npc_position_native::Roster()[pathIndex[b]].parent;});
    for(unsigned at=0;at<8;++at){const auto i=order[at];W(map,at*8,P(allocations[i][4]));W(map,at*8+4,npc_position_native::Roster()[pathIndex[i]].parent);}
    for(unsigned i=0;i<Count;++i){
        W(bodies[i],0,image+0xEF5D80);W(bodies[i],0x50,20+i);W(bodies[i],0x64,P(profiles[i]));W(profiles[i],4,i==8?1:2);
        W(bodies[i],0x7C8,0x1000+i);W(bodies[i],0x33C,6400|(6400u<<16));W(module,0x1307A48+i*0xB0,P(bodies[i]));
        W(rows[i],8,P(bodies[i]));W(rows[i],12,20+i);W(rows[i],0x1C,P(lists[i]));
        if(i==8)continue;
        W(bodies[i],0x34A8,P(systems[i]));W(systems[i],4,P(bodies[i])+0x33E0);
        W(records[i],0x14,1);W(records[i],0x42C,P(remote));W(records[i],0x430,99);
        const auto& authored=npc_position_native::Roster()[pathIndex[i]];
        for(unsigned n=0;n<6;++n){W(entities[i][n],0,image+(n==5?0xDD08D8:0xFE1D2C));
            W(entities[i][n],8,n?P(allocations[i][n-1]):0);W(entities[i][n],12,authored.path.ids[n]);W(allocations[i][n],12,P(entities[i][n]));}
        W(entities[i][4],0x2C,P(children[i]));W(children[i],8,1);W(children[i],12,P(items[i]));W(items[i],0,P(allocations[i][5]));
        W(module,0x1307A48+i*0xB0+12,P(wrappers[i]));W(bodies[i],0x54,authored.leaf);W(bodies[i],0x58,authored.parent);
        W(bodies[i],0x34D8,P(executors[i]));W(executors[i],0,image+0xEEDF24);W(executors[i],12,P(bodies[i]));W(executors[i],16,20+i);
        W(wrappers[i],16,P(physical[i]));W(physical[i],0,image+0x1013974);
    }
}
void Begin(){assert(aimp::AlienPerceptionBegin(1,1,Epoch(),generation));}
void Ask(unsigned i){aimp::QueryPlayers(manager,nullptr,P(rows[i]));}
void Complete(unsigned i,bool failed=false){if(failed)aimp::RayFailed(jobs[i],nullptr,P(bodies[i]),.03f);
    else aimp::RayResult(jobs[i],nullptr,P(bodies[i]),1,0,0,.03f);
    // The native scheduler unlinks after the callback and before destruction.
    W(lists[i],4,0);W(lists[i],12,0);aimp::RayDestroy(jobs[i],nullptr,1);}
void ConcurrentActors(){Setup();Begin();for(unsigned i=0;i<Count;++i)Ask(i);
    auto s=aimp::AlienPerceptionRead();assert(s.remoteQueries==Count&&s.pending&&!s.failed);
    for(unsigned i=0;i<Count;++i){assert(s.observers[i].id==20+i&&s.observers[i].job==P(jobs[i]));assert(selected[i]==P(remote));}
    // Reverse completion cannot steal another observer's target or release.
    for(unsigned i=Count;i-->0;){Complete(i,i%2==0);assert(selected[i]==P(remote));}
    s=aimp::AlienPerceptionRead();assert(s.remoteResults==Count&&!s.pending&&aimp::AlienPerceptionQuiescent());
    for(unsigned i=0;i<8;++i)W(systems[i],0x10,P(records[i]));
    // Independent fairness: another actor being pending never blocks this one.
    for(unsigned i=0;i<Count;++i){Ask(i);assert(selected[i]==P(local));Ask(i);assert(selected[i]==P(remote));}
    s=aimp::AlienPerceptionRead();assert(s.localQueries==Count&&s.remoteQueries==2*Count);
    for(unsigned i=0;i<8;++i)assert(s.observers[i].remoteTargetReadbacks==2&&s.observers[i].selectedTargetId==99);
    aimp::AlienPerceptionReset();for(unsigned i=0;i<Count;++i){Complete(i);assert(selected[i]==0&&destroys[i]==2);}
    s=aimp::AlienPerceptionRead();assert(s.revokedResults==Count&&!s.pending);
}
void ExactLifetimes(){Setup();Begin();Ask(0);Ask(1);aimp::AlienPerceptionReset();
    assert(!aimp::AlienPerceptionBegin(1,1,Epoch(),generation));Ask(0);assert(selected[0]==0);
    Complete(0);assert(!aimp::AlienPerceptionQuiescent());Complete(1);assert(aimp::AlienPerceptionQuiescent());
    // Same-level observer replacement (Joe death, despawn, row reuse) while its
    // ray is pending untracks that ray, like the stale rule, instead of ending
    // the session. Neither the visit nor the late callback reaches the target.
    Begin();Ask(0);W(rows[0],12,999);Ask(0);
    {const auto s=aimp::AlienPerceptionRead();assert(!s.failed&&s.staleDropped==1&&!s.pending&&selected[0]==P(local));}
    Complete(0);assert(selected[0]!=P(remote)&&aimp::AlienPerceptionQuiescent());
    Setup();Begin();Ask(0);++generation;Complete(0);assert(aimp::AlienPerceptionRead().failed&&!aimp::AlienPerceptionQuiescent());
    // A same-level ray the engine never answers is untracked, not fatal; its
    // late callback must never be attributed to the remote target.
    Setup();Begin();Ask(0);now+=5001;{const auto s=aimp::AlienPerceptionRead();assert(!s.failed&&!s.pending&&s.staleDropped==1);}
    Complete(0);assert(selected[0]!=P(remote)&&aimp::AlienPerceptionQuiescent());
}
void SpeciesAndAuthority(){Setup();assert(aimp::AlienPerceptionBegin(1,2,Epoch(),generation));
    for(unsigned i=0;i<Count;++i){Ask(i);assert(selected[i]==P(local));}assert(!aimp::AlienPerceptionRead().remoteQueries);
    Setup();Begin();W(profiles[0],4,0);Ask(0);assert(selected[0]==P(local));
    W(profiles[0],4,2);W(entities[0][5],12,123);Ask(0);assert(selected[0]==P(local));
    Ask(1);assert(selected[1]==P(remote));targetValid=false;Complete(1);assert(selected[1]==0);
    Setup();Begin();makeJobs=false;for(unsigned i=0;i<Count;++i)Ask(i);
    assert(aimp::AlienPerceptionQuiescent()&&aimp::AlienPerceptionRead().remoteQueries==Count);
    assert(aimp::SelectedPlayerForCaller(0xDEAD)==P(local));
}
void PhysicalParticipantNotDeviceInput(){
    Setup();Begin();Ask(0);assert(selected[0]==P(remote)); // No input presenter is consulted.
    now+=251;Complete(0);assert(selected[0]==0&&aimp::AlienPerceptionRead().revokedResults==1);
    for(unsigned invalid=0;invalid<6;++invalid){Setup();Begin();
        if(invalid==0)native.phase.fresh=false;else if(invalid==1)native.baseline=false;
        else if(invalid==2)++native.phase.pinnedPhysical;else if(invalid==3)++native.actorId;
        else if(invalid==4)W(remoteWrapper,16,0x1234);else native.rootValid=false;
        Ask(0);assert(selected[0]==P(local)&&!aimp::AlienPerceptionRead().remoteQueries);
    }
    Setup();Begin();Ask(0);W(remoteWrapper,16,0x5678);Complete(0);assert(selected[0]==0);
}
// Director focus: the STALK, activity and hint sites answer with the copy only
// while this local Alien's own selection is the current copy.
void DirectorFocus(){Setup();Begin();using namespace aimp;
    {using namespace alien_hint;State s;assert(Subject(s,Who::None,5)==Who::Host);assert(Subject(s,Who::None,5+kTurnMs)==Who::Copy);
     assert(Subject(s,Who::Host,200000)==Who::Host);assert(Subject(s,Who::None,200000+kHoldMs-1)==Who::Host);assert(Subject(s,Who::None,200000+kHoldMs)==Who::Copy);
     State wrap;Subject(wrap,Who::Copy,0xFFFFFF00u);assert(Subject(wrap,Who::None,0x100u)==Who::Copy);}
    static unsigned char system[0x20]{},record[0x500]{},job[0x20]{},activity[0x20]{},frame[0x10]{};
    auto* alien=bodies[8];profiles[8][0x1F]=1;directorInstalled=true;
    W(alien,0x34A8,P(system));W(system,4,P(alien)+0x33E0);W(system,0x10,P(record));W(record,0x42C,P(remote));W(record,0x430,99);
    W(job,0x10,P(alien));W(activity,4,P(job));W(frame,8,P(alien));
    auto all=[&](uintptr_t want){return SelectedPlayerForCaller(0x3586B1,P(frame),0,0)==want&&SelectedPlayerForCaller(0x357278,0,P(job),0)==want&&
        SelectedPlayerForCaller(0x35732B,0,0,P(activity))==want&&SelectedPlayerForCaller(0x358AFC,0,P(activity),0)==want&&HintPlayer(P(local),P(job))==want;};
    assert(all(P(remote)));
    // Every other 38BAF0 caller (here the STALK availability 35725A) stays retail.
    assert(SelectedPlayerForCaller(0x35725A,0,P(job),0)==P(local));
    {const auto s=AlienPerceptionRead();assert(s.director.installed&&s.director.copy[0]==1&&s.director.copy[4]==1&&!s.director.host[1]);}
    // It hunts nobody (alien_hint_turn.h): the friend it hunted last for a minute, then each in turn; switched off, always the host.
    W(record,0x42C,0);W(record,0x430,0);
    const auto turn=[&](uintptr_t want){native.phase.atMs=now;assert(SelectedPlayerForCaller(0x357278,0,P(job),0)==want);};
    now+=alien_hint::kHoldMs-1;turn(P(remote));now+=1;turn(P(local));now+=alien_hint::kTurnMs-1;turn(P(local));now+=1;turn(P(remote));
    Config::Get().directorTurns=false;turn(P(local));Config::Get().directorTurns=true;turn(P(remote));
    W(record,0x42C,P(local));W(record,0x430,1);assert(all(P(local)));                 // the Alien hunts the local player
    W(record,0x42C,P(remote));W(record,0x430,99);targetValid=false;assert(all(P(local)));  // the copy is not current
    targetValid=true;profiles[8][0x1F]=0;assert(all(P(local)));                        // a passive replica Alien
    profiles[8][0x1F]=1;W(profiles[8],4,2);assert(all(P(local)));                      // a Joe
    W(profiles[8],4,1);Config::Get().directorFocus="host";assert(all(P(local)));         // retail focus
    Config::Get().directorFocus="target";AlienPerceptionReset();assert(all(P(local)));  // revoked authority
    {const auto s=AlienPerceptionRead();assert(s.director.host[2]>=3);}
    Setup();assert(AlienPerceptionBegin(1,2,Epoch(),generation));profiles[8][0x1F]=1;directorInstalled=true;
    W(bodies[8],0x34A8,P(system));W(system,4,P(bodies[8])+0x33E0);assert(all(P(local)));  // a client never focuses
    directorInstalled=false;
}
// Menace from the copy's view: native leaves doubled; the gauge add happens
// once per frame for the copy, less what the local camera added.
unsigned char menace[0x200]{},gauge[0x80]{},kindBlock[0x60]{},alienExecutor[0x100]{},presets[4]{};
unsigned probes=0;aimp::DirectorExposureReport report;uint32_t reportPair[2]{};
float rangeK=.25f,nativeAdd=0;unsigned adds=0;bool inRange=true;
// The native update: its own add (the local camera, stamping +1EC = now as 2FBFD4 does) goes to +6C.
void __fastcall MenaceOriginal(void*,void*){float v;std::memcpy(&v,gauge+0x6C,4);v+=nativeAdd;std::memcpy(gauge+0x6C,&v,4);
    const float stamp=nativeAdd>0?100.f:0.f;std::memcpy(menace+0x1EC,&stamp,4);}
bool __fastcall MenaceRange(void* self,void*,uintptr_t target,float* k){assert(self==menace&&(target==P(remote)||target==P(local)));*k=rangeK;return inRange;}
float __fastcall MenaceFill(void* self,void*,uint32_t preset){assert(self==presets&&preset==4);return 2.25f;}
// 2F4720: the add, then (gauge level ACTIVATED, approach phase) a menace and back-off.
void __fastcall MenaceAdd(void* self,void*,float amount){assert(self==menace);++adds;float v;std::memcpy(&v,gauge+0x6C,4);v+=amount;std::memcpy(gauge+0x6C,&v,4);
    uint32_t level=0,phase=0;std::memcpy(&level,gauge+0x74,4);std::memcpy(&phase,menace+0x1E4,4);
    if(level>2&&phase==1){++menace[0x1F5];const uint32_t backOff=0;std::memcpy(menace+0x1E4,&backOff,4);}}
float Gauge(){float v;std::memcpy(&v,gauge+0x6C,4);return v;}
void Exposure(){Setup();Begin();using namespace aimp;
    static unsigned char system[0x20]{},record[0x500]{};
    auto* alien=bodies[8];profiles[8][0x1F]=1;directorInstalled=true;
    W(alien,0x34A8,P(system));W(system,4,P(alien)+0x33E0);W(system,0x10,P(record));W(record,0x42C,P(remote));W(record,0x430,99);
    std::memset(menace,0,sizeof(menace));std::memset(gauge,0,sizeof(gauge));adds=0;nativeAdd=0;inRange=true;
    W(menace,0x1D0,P(alien));W(menace,0x1E0,P(gauge));W(alien,0x34D8,P(alienExecutor));alienExecutor[0x63]=1;module[0x12F0C8C]=1;
    W(remote,0x31C,P(kindBlock));kindBlock[0x48]=1;W(world,0x84,P(presets));W(alien,0x42A4,4);
    const double now=100,dt=.03;std::memcpy(module+0x12410A8,&now,8);std::memcpy(module+0x12410C0,&dt,8);
    const float visible=1,at=99.8f;std::memcpy(record+0x474,&visible,4);std::memcpy(record+0x478,&at,4);
    // The Alien 3 m in front of the copy's camera, along its view direction.
    const float alienRoot[3]{0,0,3},copyRoot[3]{0,0,0};std::memcpy(alien+0x70,alienRoot,12);std::memcpy(remote+0x70,copyRoot,12);
    presented={};presented.aim.valid=1;presented.aim.cameraOffset[1]=1.6f;presented.aim.direction[2]=1;presentedValid=true;
    menaceOriginal=reinterpret_cast<MenaceUpdateFn>(&MenaceOriginal);menaceRange=reinterpret_cast<MenaceRangeFn>(&MenaceRange);
    menaceFill=reinterpret_cast<MenaceFillFn>(&MenaceFill);menaceAdd=reinterpret_cast<MenaceAddFn>(&MenaceAdd);exposureInstalled=true;
    MenaceUpdate(menace,nullptr);
    const float want=float(dt)*(1-rangeK)/2.25f;assert(adds==1&&std::abs(Gauge()-want)<1e-6f);
    // The local camera already added more this frame: nothing more for the copy.
    nativeAdd=1;MenaceUpdate(menace,nullptr);assert(adds==1);nativeAdd=0;
    // Looking away, out of range, unseen, stale sight, hidden Alien, no presented aim, focus off: no add.
    presented.aim.direction[2]=-1;MenaceUpdate(menace,nullptr);presented.aim.direction[2]=1;assert(adds==1);
    inRange=false;MenaceUpdate(menace,nullptr);inRange=true;assert(adds==1);
    const float unseen=0,stale=98.5f;std::memcpy(record+0x474,&unseen,4);MenaceUpdate(menace,nullptr);std::memcpy(record+0x474,&visible,4);assert(adds==1);
    std::memcpy(record+0x478,&stale,4);MenaceUpdate(menace,nullptr);std::memcpy(record+0x478,&at,4);assert(adds==1);
    alien[0x2DA]=1;MenaceUpdate(menace,nullptr);alien[0x2DA]=0;assert(adds==1);
    presentedValid=false;MenaceUpdate(menace,nullptr);presentedValid=true;assert(adds==1);
    Config::Get().directorExposure=false;MenaceUpdate(menace,nullptr);Config::Get().directorExposure=true;assert(adds==1);
    W(record,0x42C,P(local));W(record,0x430,1);MenaceUpdate(menace,nullptr);assert(adds==1);   // it hunts the local player
    W(record,0x42C,P(remote));W(record,0x430,99);MenaceUpdate(menace,nullptr);assert(adds==2);
    const auto s=AlienPerceptionRead();assert(s.director.exposed==2&&s.director.seen==3&&std::abs(s.director.added-2*want)<1e-6f);
    assert(s.director.nativeFrames==1&&s.director.reportedFrames==0&&std::string(s.director.source)=="approx");
    // A held replica Alien (spec+1F = 0, a client): the update runs the client probe, nothing else.
    probes=0;profiles[8][0x1F]=0;MenaceUpdate(menace,nullptr);assert(probes==1&&adds==2);profiles[8][0x1F]=1;
    directorInstalled=exposureInstalled=false;
}
// The client's own probe (DXP1): with a live stream only its report counts.
void ReportedExposure(){Setup();Begin();using namespace aimp;
    static unsigned char system[0x20]{},record[0x500]{},localKind[0x60]{};
    auto* alien=bodies[8];profiles[8][0x1F]=1;directorInstalled=true;
    W(alien,0x34A8,P(system));W(system,4,P(alien)+0x33E0);W(system,0x10,P(record));W(record,0x42C,P(remote));W(record,0x430,99);
    std::memset(menace,0,sizeof(menace));std::memset(gauge,0,sizeof(gauge));adds=0;nativeAdd=0;inRange=true;probes=0;
    W(menace,0x1D0,P(alien));W(menace,0x1E0,P(gauge));W(alien,0x34D8,P(alienExecutor));alienExecutor[0x63]=1;module[0x12F0C8C]=1;
    W(remote,0x31C,P(kindBlock));kindBlock[0x48]=1;W(world,0x84,P(presets));W(alien,0x42A4,4);W(alien,0x54,0xA11E);W(alien,0x58,0x0B0D);
    const double now=100,dt=.03;std::memcpy(module+0x12410A8,&now,8);std::memcpy(module+0x12410C0,&dt,8);
    // The Alien does not see the copy and the copy's aim looks away: the approximation would add nothing.
    const float unseen=0;std::memcpy(record+0x474,&unseen,4);
    presented={};presented.aim.valid=1;presented.aim.direction[2]=-1;presentedValid=true;
    const float alienRoot[3]{0,0,3},copyRoot[3]{0,0,0};std::memcpy(alien+0x70,alienRoot,12);std::memcpy(remote+0x70,copyRoot,12);
    menaceOriginal=reinterpret_cast<MenaceUpdateFn>(&MenaceOriginal);menaceRange=reinterpret_cast<MenaceRangeFn>(&MenaceRange);
    menaceFill=reinterpret_cast<MenaceFillFn>(&MenaceFill);menaceAdd=reinterpret_cast<MenaceAddFn>(&MenaceAdd);exposureInstalled=true;
    Config::Get().directorExposureProbe=true;
    report={};MenaceUpdate(menace,nullptr);assert(adds==0);                                   // no stream: approximation, unseen
    report.live=true;report.fresh=true;report.seen=true;MenaceUpdate(menace,nullptr);assert(adds==1);   // the client sees it
    const float want=float(dt)*(1-rangeK)/2.25f;assert(std::abs(Gauge()-want)<1e-6f);
    assert(reportPair[0]==0xA11E&&reportPair[1]==0x0B0D);                                       // asked by script pair
    report.seen=false;MenaceUpdate(menace,nullptr);assert(adds==1);                              // live, not seen: nothing
    report.seen=true;report.fresh=false;MenaceUpdate(menace,nullptr);assert(adds==1);            // stale
    report.fresh=true;inRange=false;MenaceUpdate(menace,nullptr);inRange=true;assert(adds==1);   // beyond 8 m on the host
    alien[0x2DA]=1;MenaceUpdate(menace,nullptr);alien[0x2DA]=0;assert(adds==1);                  // hidden Alien
    alienExecutor[0x63]=0;MenaceUpdate(menace,nullptr);alienExecutor[0x63]=1;assert(adds==1);    // executor gate
    targetValid=false;MenaceUpdate(menace,nullptr);targetValid=true;assert(adds==1);             // the copy is not current
    // Selection: the host's own player counts too (either player's exposure), an NPC target does not.
    W(local,0x50,1);W(local,0x31C,P(localKind));localKind[0x48]=1;W(record,0x42C,P(local));W(record,0x430,1);
    MenaceUpdate(menace,nullptr);assert(adds==2);
    localKind[0x48]=0;MenaceUpdate(menace,nullptr);assert(adds==2);
    W(record,0x42C,P(remote));W(record,0x430,99);
    // The host's camera already added as much this frame: nothing more.
    nativeAdd=1;MenaceUpdate(menace,nullptr);nativeAdd=0;assert(adds==2);
    // An activation by the client's view: gauge level ACTIVATED in the approach phase.
    const uint32_t activated=3,approach=1;std::memcpy(gauge+0x74,&activated,4);std::memcpy(menace+0x1E4,&approach,4);
    MenaceUpdate(menace,nullptr);assert(adds==3&&menace[0x1F5]==1);
    {const auto s=AlienPerceptionRead();assert(s.director.reportedFrames==3&&s.director.reportedActivations==1&&s.director.exposed==0&&
        s.director.reportedIdle>=5&&std::string(s.director.source)=="reported"&&s.director.menace.menaces==1&&s.director.menace.phase==0&&s.director.otherMenaces==0);}
    // The probe knob off on the host: the approximation again (still unseen: nothing).
    Config::Get().directorExposureProbe=false;MenaceUpdate(menace,nullptr);assert(adds==3);
    report={};W(local,0x31C,0);directorInstalled=exposureInstalled=false;
}
// [ownership] npc_sense_copy: a record whose target is the copy is tested
// against the partner's torch and the copy's torch point; any other record,
// the switch off, or a copy that is not current stays retail. The humans' aim
// read answers the copy's replicated aim.
float* __fastcall AimOriginal(void*,void*,float* out){out[0]=7;out[1]=7;out[2]=7;out[3]=7;return out;}
void SenseCopy(){Setup();Begin();using namespace aimp;
    static unsigned char record[0x500]{};std::memset(record,0,sizeof(record));
    remoteProfile[0x1C]=1;remoteProfile[0x1F]=0;local[0x2BA]=1;
    W(record,8,P(bodies[0]));W(record,0x42C,P(remote));W(record,0x430,99);
    torchGateOriginal=1;presented={};presented.aim.valid=1;presented.aim.direction[2]=2;presentedValid=true;
    partnerTorch=0;assert(TorchGateDecide(P(record),P(local))==0);     // the host's torch is on, the partner's off
    partnerTorch=1;assert(TorchGateDecide(P(record),P(local))==1);
    assert(SelectedPlayerForCaller(0x2CF285,0,P(record),0,0x33202E)==P(remote));
    assert(SelectedPlayerForCaller(0x2CF285,0,P(record),0,0x31F44C)==P(local));   // another 2CF280 caller
    {const auto s=AlienPerceptionRead();assert(s.sense.torchRecords==2&&s.sense.torchOn==1&&s.sense.torchPoints==1);}
    W(record,0x42C,P(local));W(record,0x430,1);partnerTorch=0;
    assert(TorchGateDecide(P(record),P(local))==1);                     // a record of the host's player: retail
    assert(SelectedPlayerForCaller(0x2CF285,0,P(record),0,0x33202E)==P(local));
    W(record,0x42C,P(remote));W(record,0x430,99);
    targetValid=false;assert(TorchGateDecide(P(record),P(local))==1);targetValid=true;   // the copy is not current
    Config::Get().ownershipNpcSenseCopy=false;assert(TorchGateDecide(P(record),P(local))==1);
    assert(SelectedPlayerForCaller(0x2CF285,0,P(record),0,0x33202E)==P(local));
    float out[4]{};aimOriginal=reinterpret_cast<AimDirFn>(&AimOriginal);
    AimDirection(remote,nullptr,out);assert(out[0]==7);                // switch off: retail
    Config::Get().ownershipNpcSenseCopy=true;
    AimDirection(remote,nullptr,out);assert(out[0]==0&&out[1]==0&&out[2]==1&&out[3]==0);
    AimDirection(local,nullptr,out);assert(out[0]==7);                 // the host's player: its camera
    // The director's copy pass: 38BAF0 at 31B166 answers the copy only inside it.
    assert(SelectedPlayerForCaller(0x31B16B)==P(local));
    {Target t;assert(SenseTarget(t));directorCopyPass=true;directorTarget=t;
     assert(SelectedPlayerForCaller(0x31B16B)==P(remote));partnerTorch=1;assert(DirectorTorchByte(P(remote))==1&&DirectorTorchByte(P(local))==1);
     partnerTorch=0;local[0x2BA]=0;assert(DirectorTorchByte(P(remote))==0&&DirectorTorchByte(P(local))==0);
     directorCopyPass=false;directorTarget={};}
    torchGateOriginal=0;aimOriginal=nullptr;remoteProfile[0x1C]=0;
}
// Whose head an NPC looks for: the copy's owner's, else the copy's own body and never this machine's camera; everyone else retail.
bool ownerEye=false;int anchorForced=-1;
float* __fastcall AnchorDouble(void*,void*,float* out,uint8_t forced){anchorForced=forced;out[0]=9;return out;}
void Anchors(){
    using namespace aimp;float out[4]{};const auto kept=anchorOriginal;anchorOriginal=reinterpret_cast<decltype(anchorOriginal)>(&AnchorDouble);
    ownerEye=true;assert(ActorAnchor(remote,nullptr,out,0)==out&&out[1]==2&&anchorForced==-1);
    ActorAnchor(remote,nullptr,out,1);assert(out[0]==9&&anchorForced==1);                 // asked for the body itself
    ownerEye=false;anchorForced=-1;ActorAnchor(remote,nullptr,out,0);assert(anchorForced==1);
    ActorAnchor(local,nullptr,out,0);assert(anchorForced==0);
    anchorOriginal=kept;
}
}
namespace aimp {
void LogWrite(const char*,const char*,...){}
bool HookFunction(void*,void*,void**){return false;}
Config& Config::Get(){static Config config;return config;}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool NpcPositionScopeMatches(){return true;}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){out=fixture::Alien();return fixture::alienValid;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){using namespace fixture;
    out={P(module),P(remote),P(local),0,generation,99,1};return targetValid;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::native;}
bool FullPlayerCopyPresentedInput(uintptr_t body,full_player_input::Frame& out){
    assert(body==fixture::P(fixture::remote));out=fixture::presented;return fixture::presentedValid;}
bool FullPlayerRemoteTorchSample(uintptr_t body,uint8_t& torch,FullPlayerAimState& aim,bool& fresh){
    torch=fixture::partnerTorch;aim={};aim.valid=fixture::presented.aim.valid;for(int i=0;i<3;++i)aim.direction[i]=fixture::presented.aim.direction[i];
    fresh=true;return body==fixture::P(fixture::remote)&&fixture::presentedValid;}
bool FullPlayerCopyOwnsBody(uintptr_t body){return body==fixture::P(fixture::remote);}
bool CopySightAnchor(uintptr_t body,float out[3]){assert(body==fixture::P(fixture::remote));if(!fixture::ownerEye)return false;out[0]=1;out[1]=2;out[2]=3;return true;}
bool PlayerHidingNativeCurrent(uint64_t,uint64_t,uint32_t,uint32_t){return false;}
uintptr_t FullPlayerHeldMonitorPlayer(uintptr_t,uintptr_t nativeResult){return nativeResult;}
bool NpcNoticePlayerForCaller(uintptr_t,uintptr_t&){return false;}
bool NpcChatterPlayerForCaller(uintptr_t,uintptr_t,uintptr_t&){return false;}
uintptr_t NearerPlayerIdle(uintptr_t,uintptr_t player){return player;}
void DirectorExposureProbe(uintptr_t m){assert(m==fixture::P(fixture::menace));++fixture::probes;}
DirectorExposureReport DirectorExposureLatest(uint32_t p0,uint32_t p1){fixture::reportPair[0]=p0;fixture::reportPair[1]=p1;return fixture::report;}
std::string DirectorExposureJson(){return "{}";}
}
DWORD PerceptionTestTick(){return fixture::now;}
int main(){fixture::ConcurrentActors();fixture::ExactLifetimes();fixture::SpeciesAndAuthority();fixture::PhysicalParticipantNotDeviceInput();fixture::DirectorFocus();fixture::Exposure();fixture::ReportedExposure();fixture::SenseCopy();fixture::Anchors();
    std::puts("actual native perception adapter: all eight authored Joes, Alien, independent async jobs, revocation, binding and authority guards passed (native calls doubled)");}
