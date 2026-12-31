#pragma once
// The active level's manifest, materialized into the fixed-capacity tables the channels index
// (doors, pickups incl. GCIP spawn sources, door hack stations, hiding paths, the Android roster,
// the Alien candidate and entry). Until a level is activated (level_registry::ActivateForCheckpoint,
// from the verified CHSV's level name; on a host that keeps its world, from the level its fresh image
// names, CheckpointServedLevelActivate) the active level is TECH_COMMS, the only level a session
// supports today, so every channel keeps its exact TECH_COMMS tables (test_level_manifest asserts
// them byte for byte against the old hand-pinned catalogs).
//
// Views are built once per manifest and never freed: a reader holding Current() across an
// activation keeps valid (if stale) memory. A level switch while channels are armed still needs
// the coordinated transition barrier (levels, stage 2); today the
// active level only changes before the load barrier.
#include "game/level_manifest.h"
#include "game/levels/TECH_COMMS.inc"
#include "game/npc_position_native.h"
#include <atomic>
#include <mutex>

namespace aimp::active_level {
// Fixed capacities (observed maxima over all 36 shipped levels: doors 133, pickups 64, door hack
// stations 11, hiding 134, Androids 60, traversals 15). A manifest that does not fit is refused, never truncated.
inline constexpr unsigned DoorCapacity=160,PickupCapacity=80,ToolCapacity=16,HidingCapacity=160,RosterCapacity=128,TraversalCapacity=32;
struct Pickup {entity_path::Path path;bool spawner;};
struct Tool {entity_path::Path package;uint32_t side;};
struct Traversal {entity_path::Path path;uint32_t composite;};
template<class T> struct Rows {
    const T* data=nullptr;unsigned count=0;
    const T* begin() const {return data;} const T* end() const {return data+count;}
    const T& operator[](unsigned i) const {return data[i];}
};
struct View {
    const level_manifest::Manifest* manifest=nullptr;
    bool complete=false;
    unsigned doorCount=0;entity_path::Path doors[DoorCapacity]{};
    unsigned pickupCount=0;Pickup pickups[PickupCapacity]{};
    unsigned toolCount=0;Tool tools[ToolCapacity]{};
    unsigned hidingCount=0;entity_path::Path hiding[HidingCapacity]{};
    // Android roster: every ANDROID / ANDROID_HEAVY Character with its script pair.
    unsigned rosterCount=0;npc_position_native::Authored roster[RosterCapacity]{};
    bool hasAlien=false;npc_position_native::Authored alien{};
    bool hasAlienEntry=false;float alienEntry[4]{};
    // Traversal instances the copy replays (full_player_traversal.cpp), in manifest order (the cue's index).
    unsigned traversalCount=0;Traversal traversals[TraversalCapacity]{};
};
// Pure: materialize a manifest. Returns false (view.complete=false) when any table overflows.
inline bool Build(const level_manifest::Manifest& m,View& v){
    v=View{};v.manifest=&m;
    if(m.doors.count>DoorCapacity||m.pickups.count>PickupCapacity||m.tools.count>ToolCapacity||m.hiding.count>HidingCapacity)return false;
    for(const auto& r:m.doors){auto p=level_manifest::Materialize(m,r);if(!p.count)return false;v.doors[v.doorCount++]=p;}
    for(const auto& r:m.pickups){auto p=level_manifest::Materialize(m,r.path);if(!p.count)return false;v.pickups[v.pickupCount++]={p,r.spawner};}
    for(const auto& r:m.tools){auto p=level_manifest::Materialize(m,r.package);if(!p.count||p.count+4>entity_path::Path::Capacity)return false;
        v.tools[v.toolCount++]={p,r.side};}
    for(const auto& r:m.hiding){auto p=level_manifest::Materialize(m,r);if(!p.count||p.count<2)return false;v.hiding[v.hidingCount++]=p;}
    for(const auto& c:m.characters){
        if(c.species!=level_manifest::Species::Android&&c.species!=level_manifest::Species::AndroidHeavy)continue;
        if(v.rosterCount==RosterCapacity)return false;
        auto p=level_manifest::Materialize(m,c.path);if(!p.count)return false;v.roster[v.rosterCount++]={c.leaf,c.pair,p};
    }
    if(m.alienCandidate>=0){
        if(unsigned(m.alienCandidate)>=m.characters.count)return false;
        const auto& c=m.characters[unsigned(m.alienCandidate)];
        if(c.species!=level_manifest::Species::Alien)return false;
        v.alien={c.leaf,c.pair,level_manifest::Materialize(m,c.path)};v.hasAlien=v.alien.path.count!=0;
        if(!v.hasAlien)return false;
    }
    v.hasAlienEntry=m.hasAlienEntry;for(unsigned i=0;i<4;++i)v.alienEntry[i]=m.alienEntry[i];
    if(m.traversals.count>TraversalCapacity)return false;
    for(const auto& t:m.traversals){auto p=level_manifest::Materialize(m,t.path);if(!p.count||!t.composite)return false;
        v.traversals[v.traversalCount++]={p,t.composite};}
    v.complete=true;return true;
}
namespace detail {
inline const View& Default(){
    static const View* view=[]{auto* v=new View;Build(level_manifest::gen_TECH_COMMS::Value,*v);return v;}();
    return *view;
}
inline std::atomic<const View*>& Slot(){static std::atomic<const View*> slot{nullptr};return slot;}
struct Cache {std::mutex lock;const level_manifest::Manifest* key[64]{};const View* view[64]{};unsigned count=0;};
inline Cache& Views(){static Cache c;return c;}
}
inline const View& Current(){const auto* v=detail::Slot().load(std::memory_order_acquire);return v?*v:detail::Default();}
inline const level_manifest::Manifest& Manifest(){return *Current().manifest;}
// Make `m` the active level. Refuses (and keeps the current level) when the manifest does not fit
// the fixed capacities. Idempotent.
inline bool Activate(const level_manifest::Manifest& m){
    if(&m==Current().manifest)return true;
    if(&m==&level_manifest::gen_TECH_COMMS::Value){detail::Slot().store(&detail::Default(),std::memory_order_release);return true;}
    auto& c=detail::Views();std::lock_guard<std::mutex> guard(c.lock);
    const View* found=nullptr;
    for(unsigned i=0;i<c.count;++i)if(c.key[i]==&m)found=c.view[i];
    if(!found){
        if(c.count==64)return false;
        auto* v=new View;if(!Build(m,*v)){delete v;return false;}
        c.key[c.count]=&m;c.view[c.count++]=v;found=v;
    }
    detail::Slot().store(found,std::memory_order_release);return true;
}
}
