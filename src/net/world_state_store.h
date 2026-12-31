#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <map>

namespace aimp::world {
// Adapter-facing state model, NOT a wire layout and NOT a native game API.
// IDs must come from a shared level/entity-path manifest, never memory addresses.
enum class Kind : uint8_t { Door=1, Pickup=2, Unlock=3, Npc=4 };
enum class UnlockTool : uint32_t { Wrench=1, Torch=2, Hacking=3 };
struct Epoch {
    uint64_t session=0,levelManifest=0,load=0;
    bool operator==(const Epoch&) const = default;
    bool Valid() const {return session && levelManifest && load;}
};
struct Key {
    uint64_t object=0;
    uint32_t incarnation=0; // New spawn/lifetime must get a new incarnation.
    uint64_t scope=0;       // Pickup MUST be scoped to collector; other domains shared.
    Kind kind=Kind::Door;
    bool operator==(const Key&) const = default;
    bool operator<(const Key& b) const {
        if(kind!=b.kind)return kind<b.kind;
        if(object!=b.object)return object<b.object;
        if(incarnation!=b.incarnation)return incarnation<b.incarnation;
        return scope<b.scope;
    }
};
struct State {
    // Domain fields, deliberately separated from UI/input and raw script methods.
    // Door: flags bit0=open bit1=locked. These are independent.
    // Pickup: flags bit0=collected; owner=collector. Inventory grant is separate.
    // Unlock: flags bit0=completed; value=UnlockTool. No minigame cursor mirroring.
    // NPC: flags bit0=alive; value=HP, owner=stable target ID (0=none),
    // position/yaw=root state. Native animation/action replication is separate.
    uint32_t flags=0,value=0;
    uint64_t owner=0;
    std::array<float,3> position{};
    float yaw=0;
    bool operator==(const State&) const = default;
};
struct Update {
    Key key;
    uint64_t revision=0;
    State state;
};
inline bool Valid(const Update& u) {
    if(!u.key.object || !u.key.incarnation || !u.revision)return false;
    if(u.key.scope && u.key.kind!=Kind::Pickup)return false;
    for(float n:u.state.position)if(!std::isfinite(n) || std::abs(n)>1000000.f)return false;
    if(!std::isfinite(u.state.yaw) || std::abs(u.state.yaw)>1000000.f)return false;
    const bool noPose=u.state.position==std::array<float,3>{} && u.state.yaw==0;
    switch(u.key.kind) {
    case Kind::Door: return !(u.state.flags&~3u) && !u.state.owner && !u.state.value && noPose;
    case Kind::Pickup:
        return u.key.scope && !(u.state.flags&~1u) && !u.state.value && noPose &&
            ((u.state.flags==1)==(u.state.owner!=0)) &&
            (!u.state.owner || u.key.scope==u.state.owner);
    case Kind::Unlock:
        return !(u.state.flags&~1u) && !u.state.owner && noPose &&
            u.state.value>=uint32_t(UnlockTool::Wrench) && u.state.value<=uint32_t(UnlockTool::Hacking);
    case Kind::Npc: return !(u.state.flags&~1u) && u.state.value<=65535 &&
        ((u.state.flags==1)==(u.state.value!=0));
    default:return false;
    }
}
enum class Result { Applied, Duplicate, Stale, Conflict, Invalid, Inactive, WrongHost, WrongEpoch, Full };

// Bounded mirror of committed host state. No networking, callbacks, native calls,
// inventory grants or persistence. A successful Accept is NOT engine application.
// Caller must serialize access; intended owner is one session/game-update thread.
class StateStore {
public:
    static constexpr size_t Capacity=4096;
    bool Begin(Epoch epoch,uint64_t host) {
        // Invalid/changed session setup fails closed, including clearing old state.
        Reset();
        if(!epoch.Valid() || !host)return false;
        epoch_=epoch;host_=host;return true;
    }
    void Reset(){epoch_={};host_=0;states_.clear();}
    Result Accept(uint64_t sender,Epoch epoch,const Update& update) {
        if(!host_)return Result::Inactive;
        if(sender!=host_)return Result::WrongHost;
        if(!(epoch==epoch_))return Result::WrongEpoch;
        if(!Valid(update))return Result::Invalid;
        auto it=states_.find(update.key);
        if(it!=states_.end()) {
            if(update.revision<it->second.revision)return Result::Stale;
            if(update.revision==it->second.revision)
                return update.state==it->second.state?Result::Duplicate:Result::Conflict;
            // Pickup collection and unlock completion are one-way within a
            // lifetime. Reset/replacement requires a new epoch/incarnation.
            if(update.key.kind==Kind::Pickup && it->second.state.flags==1 &&
               !(update.state==it->second.state))return Result::Conflict;
            if(update.key.kind==Kind::Unlock &&
               (update.state.value!=it->second.state.value ||
                (it->second.state.flags==1 && update.state.flags!=1)))return Result::Conflict;
            if(update.key.kind==Kind::Npc && it->second.state.flags==0 && update.state.flags!=0)
                return Result::Conflict; // Respawn needs a new incarnation.
            it->second=update;return Result::Applied;
        }
        if(states_.size()>=Capacity)return Result::Full;
        states_.emplace(update.key,update);return Result::Applied;
    }
    const Update* Find(const Key& key) const {
        auto it=states_.find(key);return it==states_.end()?nullptr:&it->second;
    }
    const std::map<Key,Update>& Snapshot() const {return states_;}
    Epoch CurrentEpoch() const {return epoch_;}
    uint64_t Host() const {return host_;}
private:
    Epoch epoch_{};
    uint64_t host_=0;
    std::map<Key,Update> states_;
};
}
