#include "net/pickup_ledger.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
using pickup_ledger::Ledger;
using Decision=Ledger::Decision;
pickup_wire::Packet Request(uint64_t transaction,unsigned index=0,uint32_t amount=10){
    pickup_wire::Packet p;p.load={11,22,33,4};p.source={55,6};p.target={77,8};
    p.transaction=transaction;p.sourceMs=1000;p.itemKey=0xAABBCCDD;p.requested=amount;
    p.path=pickup_catalog::Entries()[index].path;return p;
}
pickup_wire::Packet Result(pickup_wire::Packet p,uint32_t granted){
    p.kind=pickup_wire::Kind::Result;p.granted=granted;p.remaining=p.requested-granted;return p;
}
int main(){
    Ledger ledger;const auto first=Request(1);
    assert(ledger.Reserve(0,first,10)==Decision::Permit);
    assert(ledger.Reserve(0,first,10)==Decision::Duplicate);
    auto retry=first;retry.age=200;assert(ledger.Reserve(0,retry,10)==Decision::Duplicate);
    auto conflict=first;++conflict.itemKey;assert(ledger.Reserve(0,conflict,10)==Decision::Invalid);
    assert(ledger.Reserve(0,Request(2,1),10)==Decision::Busy);
    assert(!ledger.Finish(0,Result(Request(2),4)));
    // Partial capacity consumes only the observed grant. Transport duplicate
    // results acknowledge the same reservation without granting a second time.
    auto partial=Result(first,4);assert(ledger.Finish(0,partial));
    assert(ledger.supplies[0][0].remaining==6&&ledger.Finish(0,partial));
    assert(!ledger.Finish(0,Result(first,5))&&ledger.supplies[0][0].remaining==6);
    assert(ledger.Reserve(0,first,10)==Decision::Duplicate);
    assert(ledger.Reserve(0,Request(2,0,10),10)==Decision::Invalid);
    assert(ledger.Reserve(0,Request(2,0,6),10)==Decision::Permit);
    assert(ledger.Finish(0,Result(Request(2,0,6),6))&&ledger.supplies[0][0].remaining==0);
    // The second collector still owns an independent full entitlement.
    assert(ledger.Reserve(1,first,10)==Decision::Permit);
    assert(ledger.supplies[1][0].remaining==10);
    assert(ledger.Finish(1,Result(first,0))); // Full inventory, retry remains valid.
    assert(ledger.Reserve(1,Request(2),10)==Decision::Permit);
    assert(ledger.Finish(1,Result(Request(2),10))&&ledger.supplies[1][0].remaining==0);
    assert(ledger.Reserve(1,first,10)==Decision::Invalid); // Retired transaction cannot reopen.
    // No timer API releases an uncertain permitted transaction. A later ID,
    // different path or an unrelated Result must leave it reserved.
    auto other=Request(3,1);assert(ledger.Reserve(0,other,10)==Decision::Permit);
    assert(ledger.Reserve(0,Request(4,2),10)==Decision::Busy);
    conflict=Result(other,1);++conflict.load.sequence;assert(!ledger.Finish(0,conflict));
    conflict=Result(other,1);++conflict.target.session;assert(!ledger.Finish(0,conflict));
    assert(ledger.collectors[0].pending&&ledger.supplies[0][1].remaining==10);
    assert(ledger.Finish(0,Result(other,10)));
    const auto exhausted=Request(4);
    assert(ledger.Reserve(0,exhausted,10)==Decision::Denied&&ledger.collectors[0].denied);
    assert(ledger.Reserve(0,exhausted,10)==Decision::Duplicate&&!ledger.collectors[0].pending);
    assert(!ledger.Finish(0,Result(exhausted,10))&&ledger.supplies[0][0].remaining==0);
    assert(ledger.Finish(0,Result(exhausted,0))&&ledger.Finish(0,Result(exhausted,0)));
    Ledger refused;assert(refused.Deny(0,first));
    assert(!refused.Finish(0,Result(first,1))&&refused.Finish(0,Result(first,0)));
    assert(!refused.supplies[0][0].known&&refused.Reserve(0,Request(2),10)==Decision::Permit);
    assert(ledger.Reserve(2,other,10)==Decision::Invalid&&!ledger.Finish(2,Result(other,10)));
    Ledger fresh;auto invalid=Request(1);invalid.requested=9;
    assert(fresh.Reserve(0,invalid,10)==Decision::Invalid&&!fresh.supplies[0][0].known);
    assert(fresh.Reserve(0,first,10)==Decision::Permit);
    // A new load uses a fresh ledger; existing load state cannot be silently
    // merged with a replacement path/item or reset by a request timeout.
    Ledger nextLoad;auto next=first;++next.load.sequence;
    assert(nextLoad.Reserve(0,next,10)==Decision::Permit);
    assert(!fresh.Finish(0,Result(next,10))&&fresh.collectors[0].pending);
    // The friend has taken it already: the books follow, whatever was still open or counted otherwise. The host's own side is untouched.
    Ledger own;own.Follow(1,first);assert(own.Reserve(1,first,10)==Decision::Permit);                       // no result ever came
    own.Follow(1,Request(2,1,7));assert(own.Reserve(1,Request(2,1,7),7)==Decision::Permit&&own.Finish(1,Result(Request(2,1,7),7)));
    own.Follow(1,Request(3,1,4));assert(own.Reserve(1,Request(3,1,4),4)==Decision::Permit&&own.Finish(1,Result(Request(3,1,4),1))&&own.supplies[1][1].remaining==3);
    own.Follow(1,Request(3,1,9));assert(own.supplies[1][1].remaining==3);                                    // an old one changes nothing
    assert(!own.supplies[0][1].known&&own.Reserve(0,Request(1,1),10)==Decision::Permit);
    std::puts("pickup ledger: independent collectors, native partial/full outcomes, duplicates and pinned reservations PASS");
}
