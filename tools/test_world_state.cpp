#include "net/world_state_store.h"
#include "game/entity_path.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace aimp::world;
static unsigned checks=0;
static void Check(bool ok,const char* message){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
int main(){
    // Native hierarchy snapshots must reject unreadable/replaced ancestors,
    // cycles and non-level roots; equal leaf IDs retain distinct parent paths.
    std::map<uintptr_t,uint32_t> memory;
    auto node=[&](uintptr_t at,uint32_t id,uint32_t parent){memory[at]=0x400000;memory[at+8]=parent;memory[at+12]=id;};
    node(0x1000,77,0x2000);memory[0x200C]=0x3000;node(0x3000,1257266174u,0);
    auto read=[&](uintptr_t at,uint32_t* out){auto i=memory.find(at);if(i==memory.end())return false;*out=i->second;return true;};
    aimp::entity_path::Path path;
    Check(aimp::entity_path::Capture(0x1000,read,path)&&path.count==2&&path.ids[0]==1257266174u&&path.ids[1]==77,"ordered native hierarchy");
    memory[0x300C]=88;Check(!aimp::entity_path::Capture(0x1000,read,path)&&!path.count,"unknown root refused");
    memory[0x300C]=1257266174u;memory[0x3008]=0x2000;
    Check(!aimp::entity_path::Capture(0x1000,read,path),"parent cycle refused");memory[0x3008]=0;
    memory.erase(0x200C);Check(!aimp::entity_path::Capture(0x1000,read,path),"unreadable parent refused");memory[0x200C]=0x3000;
    unsigned reads=0;auto replacedParent=[&](uintptr_t at,uint32_t* out){if(at==0x200C&&++reads==2)memory[at]=0x4000;return read(at,out);};
    Check(!aimp::entity_path::Capture(0x1000,replacedParent,path)&&!path.count,"parent replacement during capture refused");
    StateStore store;
    Epoch epoch{123,456,1};
    constexpr uint64_t host=99;
    Update door{{10,1,0,Kind::Door},1,{2}};
    Check(store.Accept(host,epoch,door)==Result::Inactive,"inactive mirror");
    Check(store.Begin(epoch,host),"begin epoch");
    Check(store.Accept(88,epoch,door)==Result::WrongHost,"foreign sender");
    Check(store.Accept(host,{123,456,2},door)==Result::WrongEpoch,"future load not implicitly trusted");
    Check(store.Accept(host,epoch,door)==Result::Applied,"locked door snapshot");
    Check(store.Accept(host,epoch,door)==Result::Duplicate,"duplicate suppressed");
    auto changed=door;changed.state.flags=0;
    Check(store.Accept(host,epoch,changed)==Result::Conflict,"same revision different state");
    changed.revision=2;
    Check(store.Accept(host,epoch,changed)==Result::Applied,"unlock door");
    Check(store.Accept(host,epoch,door)==Result::Stale,"late locked snapshot ignored");
    changed.revision=3;changed.state.flags=1;
    Check(store.Accept(host,epoch,changed)==Result::Applied,"open door");
    changed.revision=4;changed.state.flags=3;
    Check(store.Accept(host,epoch,changed)==Result::Applied,"open and locked independent");
    Update pickup{{11,1,0,Kind::Pickup},1,{}};
    Check(store.Accept(host,epoch,pickup)==Result::Invalid,"ordinary pickup must be per-player");
    pickup.key.scope=777;
    Check(store.Accept(host,epoch,pickup)==Result::Applied,"pickup available");
    pickup.revision=2;pickup.state.flags=1;pickup.state.owner=777;
    Check(store.Accept(host,epoch,pickup)==Result::Applied,"pickup collection committed");
    Check(store.Accept(host,epoch,pickup)==Result::Duplicate,"no duplicate collection outcome");
    auto theft=pickup;theft.revision=3;theft.state.owner=888;
    Check(store.Accept(host,epoch,theft)==Result::Invalid,"cannot reassign collected supply");
    theft.state={};
    Check(store.Accept(host,epoch,theft)==Result::Conflict,"cannot resurrect same pickup lifetime");
    Check(store.Accept(host,epoch,pickup)==Result::Duplicate,"same player cannot collect twice");
    pickup.key.scope=888;
    Check(store.Accept(host,epoch,pickup)==Result::Invalid,"wrong per-player collector");
    pickup.state.owner=888;
    Check(store.Accept(host,epoch,pickup)==Result::Applied,"other player's independent pickup");
    for(uint32_t tool=1;tool<=3;++tool){
        Update unlock{{20+tool,1,0,Kind::Unlock},1,{0,tool}};
        Check(store.Accept(host,epoch,unlock)==Result::Applied,"tool lock available");
        unlock.state.flags=1;unlock.revision=2;
        Check(store.Accept(host,epoch,unlock)==Result::Applied,"tool completion committed");
        Check(store.Accept(host,epoch,unlock)==Result::Duplicate,"completion only once");
        unlock.state.flags=0;unlock.revision=3;
        Check(store.Accept(host,epoch,unlock)==Result::Conflict,"completed minigame cannot reset in same epoch");
        unlock.state.value=4-tool;
        Check(store.Accept(host,epoch,unlock)==Result::Conflict,"cannot change tool type");
    }
    Update npc{{30,1,0,Kind::Npc},1,{1,1000,777,{1,2,3},0.5f}};
    Check(store.Accept(host,epoch,npc)==Result::Applied,"NPC root health target snapshot");
    npc.revision=2;npc.state.flags=0;npc.state.value=0;
    Check(store.Accept(host,epoch,npc)==Result::Applied,"NPC death state");
    auto respawn=npc;respawn.revision=3;respawn.state.flags=1;respawn.state.value=1000;
    Check(store.Accept(host,epoch,respawn)==Result::Conflict,"NPC resurrection needs new lifetime");
    respawn.key.incarnation=2;respawn.revision=1;
    Check(store.Accept(host,epoch,respawn)==Result::Applied,"NPC respawn new lifetime");
    auto invalid=npc;invalid.revision=3;invalid.state.flags=1;
    Check(store.Accept(host,epoch,invalid)==Result::Invalid,"alive with zero health rejected");
    invalid=npc;invalid.state.position[1]=std::numeric_limits<float>::quiet_NaN();
    Check(store.Accept(host,epoch,invalid)==Result::Invalid,"NaN position rejected");
    invalid=npc;invalid.state.yaw=std::numeric_limits<float>::infinity();
    Check(store.Accept(host,epoch,invalid)==Result::Invalid,"infinite yaw rejected");
    invalid=door;invalid.key.kind=Kind(255);
    Check(store.Accept(host,epoch,invalid)==Result::Invalid,"unknown domain rejected");
    invalid=door;invalid.key.object=0;
    Check(store.Accept(host,epoch,invalid)==Result::Invalid,"unmapped object rejected");
    invalid=door;invalid.revision=0;
    Check(store.Accept(host,epoch,invalid)==Result::Invalid,"zero revision rejected");
    StateStore lateJoin;Check(lateJoin.Begin(epoch,host),"late join epoch");
    for(const auto& [key,value]:store.Snapshot())
        Check(lateJoin.Accept(host,epoch,value)==Result::Applied,"late join replay latest snapshots");
    Check(lateJoin.Snapshot().size()==store.Snapshot().size(),"late join state count");
    Check(store.Begin({123,456,2},host),"save reload new epoch");
    Check(store.Snapshot().empty(),"reload clears cache");
    Check(store.Accept(host,epoch,changed)==Result::WrongEpoch,"old unlock cannot leak across reload");
    epoch.load=2;
    for(size_t i=0;i<StateStore::Capacity;++i){door.key.object=i+1;Check(store.Accept(host,epoch,door)==Result::Applied,"bounded snapshot fill");}
    door.key.object=StateStore::Capacity+1;
    Check(store.Accept(host,epoch,door)==Result::Full,"capacity fails closed without eviction");
    door.key.object=1;door.revision=2;
    Check(store.Accept(host,epoch,door)==Result::Applied,"existing object update allowed at capacity");
    Check(!store.Begin({},host) && store.Snapshot().empty() && !store.Host(),"invalid begin clears authority");
    Check(store.Accept(host,epoch,door)==Result::Inactive,"old authority not retained");
    std::printf("world state: %u checks PASS (state model only; no transport/native calls)\n",checks);
}
