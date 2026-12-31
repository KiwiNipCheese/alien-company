#pragma once
#include "net/pickup_wire.h"
#include "game/pickup_catalog.h"
namespace aimp::pickup_ledger {
// Host-side entitlement, scoped to one admitted load. A permit is a reservation,
// never a receipt. An uncertain permitted request cannot be released by timeout.
struct Ledger {
    struct Supply {uint32_t item=0,initial=0,remaining=0;bool known=false;};
    Supply supplies[2][pickup_catalog::Capacity]{};
    struct Collector {uint64_t highest=0;pickup_wire::Packet request{},result{};bool pending=false,finished=false,denied=false;};
    Collector collectors[2]{};
    enum class Decision {Permit,Duplicate,Denied,Invalid,Busy};
    bool Deny(unsigned who,const pickup_wire::Packet& p){
        if(who>1||p.kind!=pickup_wire::Kind::Request||!pickup_wire::Valid(p))return false;
        auto& c=collectors[who];if(c.pending||p.transaction<=c.highest)return false;
        c={};c.highest=p.transaction;c.request=p;c.denied=true;return true;
    }
    Decision Reserve(unsigned who,const pickup_wire::Packet& p,uint32_t initial){
        if(who>1||p.kind!=pickup_wire::Kind::Request||!pickup_wire::Valid(p)||!initial||initial>32767)return Decision::Invalid;
        const auto index=pickup_catalog::Index(p.path);if(index<0)return Decision::Invalid;
        auto& c=collectors[who];
        if(p.transaction==c.highest)return pickup_wire::SameRequest(c.request,p)?Decision::Duplicate:Decision::Invalid;
        if(p.transaction<c.highest)return Decision::Invalid;if(c.pending)return Decision::Busy;
        auto& s=supplies[who][index];
        if(s.known&&(s.item!=p.itemKey||s.initial!=initial))return Decision::Invalid;
        if((s.known?s.remaining:initial)&&p.requested!=(s.known?s.remaining:initial))return Decision::Invalid;
        if(!s.known)s={p.itemKey,initial,initial,true};
        c={};c.highest=p.transaction;c.request=p;
        if(!s.remaining){c.denied=true;return Decision::Denied;}
        c.pending=true;return Decision::Permit;
    }
    // Everything that comes through here is that player's own (ammo, parts, medkits; key items and tools never do), and its game has
    // taken it already: the books follow what it says. A request it never finished ends with the next one.
    void Follow(unsigned who,const pickup_wire::Packet& p){
        if(who>1||p.kind!=pickup_wire::Kind::Request||!pickup_wire::Valid(p))return;const int index=pickup_catalog::Index(p.path);if(index<0)return;
        auto& c=collectors[who];if(p.transaction<=c.highest)return;c.pending=false;
        supplies[who][index]={p.itemKey,p.requested,p.requested,true};
    }
    bool Finish(unsigned who,const pickup_wire::Packet& p){
        if(who>1||p.kind!=pickup_wire::Kind::Result||!pickup_wire::Valid(p))return false;
        auto& c=collectors[who];if(!pickup_wire::SameRequest(c.request,p))return false;
        if(c.finished)return c.result.granted==p.granted&&c.result.remaining==p.remaining;
        if(c.denied){if(p.granted)return false;c.finished=true;c.result=p;return true;}
        if(!c.pending)return false;const int index=pickup_catalog::Index(p.path);if(index<0)return false;
        auto& s=supplies[who][index];if(s.remaining!=p.requested)return false;
        s.remaining=p.remaining;c.pending=false;c.finished=true;c.result=p;return true;
    }
};
}
