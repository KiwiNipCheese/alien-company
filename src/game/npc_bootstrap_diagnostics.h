#pragma once
#include "game/npc_replica_ai.h"
#include <sstream>
#include <string>

namespace aimp {
// Serialize a single native snapshot so network and explicit replay retain
// identical admission and authored-command evidence.
inline std::string NpcBootstrapDiagnostics(const NpcReplicaBootstrapSnapshot& s){
    const auto bit=[](bool value){return value?"true":"false";};std::ostringstream out;
    out<<"{\"active\":"<<bit(s.active)<<",\"ready\":"<<bit(s.ready)<<",\"committed\":"<<bit(s.committed)
       <<",\"failed\":"<<bit(s.failed)<<",\"generation\":"<<s.generation<<",\"state\":\""<<s.state<<"\""
       <<",\"held\":"<<s.held<<",\"adopted\":"<<s.adopted<<",\"scriptAvailable\":"<<bit(s.scriptAvailable)
       <<",\"worldReady\":"<<bit(s.worldReady)<<",\"beganAt\":"<<s.beganAt<<",\"firstActorAt\":"<<s.firstActorAt
       <<",\"worldReadyAt\":"<<s.worldReadyAt
       <<",\"scriptQuarantined\":"<<bit(s.scriptQuarantined)<<",\"scriptPending\":"<<s.scriptPending
       <<",\"scriptVisits\":"<<s.scriptVisits<<",\"scriptDeferred\":"<<s.scriptDeferred
       <<",\"scriptResumed\":"<<s.scriptResumed<<",\"scriptDiscarded\":"<<s.scriptDiscarded
       <<",\"scriptReleased\":"<<s.scriptReleased<<",\"scriptRefused\":"<<s.scriptRefused
       <<",\"scriptActor\":{\"body\":"<<s.scriptActor.body<<",\"id\":"<<s.scriptActor.id
       <<",\"generation\":"<<s.scriptActor.generation<<",\"path\":[";
    for(unsigned i=0;i<s.scriptActor.path.count&&i<s.scriptActor.path.Capacity;++i){if(i)out<<',';out<<s.scriptActor.path.ids[i];}
    const auto& f=s.firstFailure;
    out<<"]},\"firstFailure\":{\"retained\":"<<bit(f.retained)<<",\"reason\":\""<<f.reason<<"\""
       <<",\"host\":"<<f.key.host<<",\"hostNonce\":"<<f.key.hostNonce<<",\"clientNonce\":"<<f.key.clientNonce
       <<",\"sequence\":"<<f.key.sequence<<",\"expectedGeneration\":"<<f.key.generation<<",\"client\":"<<bit(f.key.client)
       <<",\"generation\":"<<f.generation<<",\"beganAt\":"<<f.beganAt<<",\"firstActorAt\":"<<f.firstActorAt
       <<",\"worldReady\":"<<bit(f.worldReady)<<",\"worldReadyAt\":"<<f.worldReadyAt<<",\"failedAt\":"<<f.failedAt
       <<",\"held\":"<<f.held<<",\"adopted\":"<<f.adopted<<",\"mode\":"<<f.mode
       <<",\"actor\":{\"body\":"<<f.actor.body<<",\"id\":"<<f.actor.id<<",\"generation\":"<<f.actor.generation<<",\"path\":[";
    for(unsigned i=0;i<f.actor.path.count&&i<f.actor.path.Capacity;++i){if(i)out<<',';out<<f.actor.path.ids[i];}
    out<<"]}}}";return out.str();
}
}
