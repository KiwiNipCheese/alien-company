#include "game/npc_replica_policy.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace aimp::npc_replica;
Identity Actor(){return {1,2,3,4,5,6,7,0x1000,8};}
Capability Verified(){return {true,true,true,true,true};}
int main(){
    Policy policy;auto actor=Actor();Observation observation{actor};
    assert(policy.Evaluate(observation,0).mode==Mode::Unbound);
    assert(!policy.Bind(actor,1,Verified())); // The host keeps native AI.
    assert(!policy.Bind(actor,0,Verified()));
    for(unsigned missing=0;missing<5;++missing){
        auto c=Verified();
        switch(missing){case 0:c.perActorDecisionGate=false;break;case 1:c.ownedRequestCancellation=false;break;
        case 2:c.movementPlayback=false;break;case 3:c.animationPlayback=false;break;case 4:c.hostDamageAuthority=false;break;}
        assert(!policy.Bind(actor,9,c));
    }
    auto invalid=actor;invalid.object=0;assert(!policy.Bind(invalid,9,Verified()));
    assert(policy.Bind(actor,9,Verified()));
    auto p=policy.Evaluate(observation,1000);
    assert(p.mode==Mode::Quiesce&&p.holdDecisionGate&&!p.applyNetworkMovement);
    assert(policy.Snapshot(actor,1,1000));
    observation.gateHeld=true;observation.localRequestsActive=true;
    p=policy.Evaluate(observation,1000);assert(p.mode==Mode::Quiesce&&p.cancelOwnedMovement);
    observation.localRequestsActive=false;
    p=policy.Evaluate(observation,1250);assert(p.mode==Mode::Follow&&p.applyNetworkMovement);
    assert(!policy.Snapshot(actor,1,1251)); // Duplicate must not extend freshness.
    p=policy.Evaluate(observation,1251);assert(p.mode==Mode::Hold&&p.holdDecisionGate&&p.cancelOwnedMovement);
    assert(!policy.Snapshot(actor,0,1252));
    assert(!policy.Snapshot(actor,2,999)); // A backwards receipt clock is rejected.
    assert(policy.Snapshot(actor,2,1300));
    assert(policy.Evaluate(observation,1299).mode==Mode::Hold);
    assert(policy.Evaluate(observation,1300).mode==Mode::Follow);
    observation.pairedAction=true;p=policy.Evaluate(observation,1300);
    assert(p.mode==Mode::Hold&&!p.applyNetworkMovement);
    observation.pairedAction=false;observation.scriptedTraversal=true;
    assert(policy.Evaluate(observation,1300).mode==Mode::Hold);
    observation.scriptedTraversal=false;observation.alive=false;
    assert(policy.Evaluate(observation,1300).mode==Mode::Dead);
    observation.alive=true;assert(policy.Evaluate(observation,1300).mode==Mode::Dead);
    assert(!policy.Snapshot(actor,3,1301)); // Same-incarnation resurrection is refused.
    for(unsigned field=0;field<9;++field){
        assert(policy.Bind(actor,9,Verified()));auto changed=actor;
        switch(field){case 0:++changed.host;break;case 1:++changed.session;break;case 2:++changed.level;break;
        case 3:++changed.load;break;case 4:++changed.object;break;case 5:++changed.incarnation;break;
        case 6:++changed.localGeneration;break;case 7:++changed.body;break;case 8:++changed.characterId;break;}
        assert(!policy.Snapshot(changed,1,1000));
        observation.identity=changed;p=policy.Evaluate(observation,1000);
        assert(p.mode==Mode::Detached&&!p.holdDecisionGate&&!p.cancelOwnedMovement&&!p.applyNetworkMovement);
        assert(policy.Evaluate(observation,1000).mode==Mode::Unbound);
    }
    observation={actor,true,true};assert(policy.Bind(actor,9,Verified()));
    assert(policy.Snapshot(actor,std::numeric_limits<uint64_t>::max(),1000));
    assert(!policy.Snapshot(actor,1,1001)); // Revision wrap requires a new binding.
    policy.Reset();assert(policy.Evaluate(observation,1001).mode==Mode::Unbound);
    std::puts("NPC replica policy PASS: authority/capability admission, quiescence, freshness, duplicates, actions, death, nine identity changes and sequence wrap (offline; no native gate installed)");
}
