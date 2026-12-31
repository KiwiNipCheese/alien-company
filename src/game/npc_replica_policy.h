#pragma once
#include <cstdint>

namespace aimp::npc_replica {
// Planned adapter policy, exercised offline. No installed hook consumes it yet.
// It does not write flags, call native functions, or deserialize network packets.
struct Identity {
    uint64_t host=0,session=0,level=0,load=0,object=0;
    uint32_t incarnation=0,localGeneration=0;
    uintptr_t body=0;
    uint32_t characterId=0;
    bool operator==(const Identity&) const = default;
    bool Valid() const {return host&&session&&level&&load&&object&&incarnation&&localGeneration&&body&&characterId;}
};
struct Capability {
    bool perActorDecisionGate=false,ownedRequestCancellation=false;
    bool movementPlayback=false,animationPlayback=false,hostDamageAuthority=false;
    bool Verified() const {return perActorDecisionGate&&ownedRequestCancellation&&movementPlayback&&animationPlayback&&hostDamageAuthority;}
};
struct Observation {
    Identity identity;
    bool alive=true,gateHeld=false,localRequestsActive=false;
    bool pairedAction=false,scriptedTraversal=false;
};
enum class Mode {Unbound,Quiesce,Follow,Hold,Dead,Detached};
struct Plan {
    Mode mode=Mode::Unbound;
    bool holdDecisionGate=false,cancelOwnedMovement=false,applyNetworkMovement=false;
};
class Policy {
public:
    static constexpr uint64_t FreshnessMs=250;
    bool Bind(Identity identity,uint64_t self,Capability capability){
        Reset();
        // The authoritative host must continue its real AI. Peer instances alone
        // may be taken over, after all required native boundaries are verified.
        if(!identity.Valid()||!self||self==identity.host||!capability.Verified())return false;
        identity_=identity;bound_=true;return true;
    }
    // Only call after authenticated, validated, full snapshots have been decoded.
    // The timestamp is local receipt time, never a peer-provided clock.
    bool Snapshot(Identity identity,uint64_t sequence,uint64_t receivedMs){
        if(!bound_||dead_||!(identity==identity_)||!sequence||sequence<=sequence_||
           (sequence_&&receivedMs<receivedMs_))return false;
        sequence_=sequence;receivedMs_=receivedMs;return true;
    }
    Plan Evaluate(const Observation& observed,uint64_t now){
        if(!bound_)return {};
        if(!(observed.identity==identity_)){
            Reset();return {Mode::Detached}; // Never restore/write a replacement actor.
        }
        if(!observed.alive)dead_=true;
        if(dead_)return {Mode::Dead,observed.gateHeld,true,false};
        if(observed.pairedAction||observed.scriptedTraversal)
            return {Mode::Hold,observed.gateHeld,true,false};
        if(!observed.gateHeld||observed.localRequestsActive)
            return {Mode::Quiesce,true,true,false};
        if(!sequence_||now<receivedMs_||now-receivedMs_>FreshnessMs)
            // Lost packets must not awaken an autonomous Alien on the client.
            return {Mode::Hold,true,true,false};
        return {Mode::Follow,true,false,true};
    }
    void Reset(){identity_={};sequence_=receivedMs_=0;bound_=dead_=false;}
private:
    Identity identity_;
    uint64_t sequence_=0,receivedMs_=0;
    bool bound_=false,dead_=false;
};
}
