// Exercise the production SRW/TLS gate with real threads. Native input and
// reset effects remain outside this fixture; no physics acceptance is claimed.
#include "game/full_player_input_phase.h"
#include <cassert>
#include <cstdio>
#include <thread>

namespace {
struct Event {
    HANDLE value=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Event(){assert(value);}
    ~Event(){CloseHandle(value);}
    void Signal(){assert(SetEvent(value));}
    void Wait(){assert(WaitForSingleObject(value,5000)==WAIT_OBJECT_0);}
};
using Gate=aimp::FullPlayerInputPhaseGate;
void CompletedInputAcrossThreads(){
    Gate gate;Event entered,finish;
    aimp::FullPlayerNeutralReceipt receipt;
    std::thread service([&]{
        Gate::Access input(gate,true,true);assert(input.held);
        entered.Signal();finish.Wait();
        // This publication models only an original-return boundary, just as
        // the production consumer publishes after its actual native call.
        receipt={0x1000,0x2000,0x3000,20,3,7,12,GetCurrentThreadId(),1010};
    });
    entered.Wait();
    {Gate::Drain blocked(gate);assert(!blocked.held&&!blocked.Undisturbed());}
    finish.Signal();service.join();
    Gate::Drain ready(gate);assert(ready.held&&ready.Undisturbed());
    assert(receipt.thread!=GetCurrentThreadId());
    assert(receipt.Matches(0x1000,20,3,7,0x2000,0x3000,11,1020));
}
void OverlapCannotBecomeACompletedReturn(){
    Gate gate;Event attempt,done;
    unsigned originalCalls=0,publications=0;
    std::thread service([&]{
        attempt.Wait();Gate::Access input(gate,true,true);
        if(input.held){++originalCalls;++publications;}
        done.Signal();
    });
    {
        Gate::Drain reset(gate);assert(reset.held&&reset.Undisturbed());
        attempt.Signal();done.Wait();
        assert(!reset.Undisturbed()&&!originalCalls&&!publications);
    }
    service.join();
    // The overlap taints its exact drain, not every future closed lease.
    {Gate::Drain later(gate);assert(later.held&&later.Undisturbed());}
}
void NestedAndReentrantAccess(){
    Gate gate,other;
    {
        Gate::Access outer(gate);assert(outer.held);
        {Gate::Access nested(gate,true,true);assert(nested.held);
            Gate::Drain refused(gate);assert(!refused.held);}
        Gate::Access unrelated(other,true,true);assert(!unrelated.held);
        Gate::Drain stillBusy(gate);assert(!stillBusy.held);
    }
    {
        Gate::Drain reset(gate);assert(reset.held&&gate.DrainingHere());
        Gate::Access recursive(gate,true,true);assert(!recursive.held);
        Gate::Drain recursiveDrain(gate);assert(!recursiveDrain.held);
        // Production's explicit original-once neutral reentry calls Refuse;
        // it cannot manufacture a completed-neutral publication.
        gate.Refuse();assert(!reset.Undisturbed());
    }
    assert(!gate.DrainingHere());
    {Gate::Access again(gate,true,true);assert(again.held);}
    {Gate::Access absent(gate,false,true);assert(!absent.held);
        Gate::Drain free(gate);assert(free.held&&free.Undisturbed());}
}
void ExactReceipt(){
    const aimp::FullPlayerNeutralReceipt receipt{0x1000,0x2000,0x3000,20,3,7,12,88,1010};
    const auto matches=[](const aimp::FullPlayerNeutralReceipt& r,uint32_t observed=11){
        return r.Matches(0x1000,20,3,7,0x2000,0x3000,observed,1020);
    };
    assert(matches(receipt)&&!matches(receipt,12)&&!matches(receipt,13));
    auto changed=receipt;changed.body++;assert(!matches(changed));
    changed=receipt;changed.id++;assert(!matches(changed));
    changed=receipt;changed.generation++;assert(!matches(changed));
    changed=receipt;changed.lease++;assert(!matches(changed));
    changed=receipt;changed.service++;assert(!matches(changed));
    changed=receipt;changed.link++;assert(!matches(changed));
    changed=receipt;changed.serial=0;assert(!matches(changed));
    changed=receipt;changed.thread++;assert(matches(changed));
    changed=receipt;changed.serial=1;assert(matches(changed,0xfffffffeu));
    assert(receipt.Matches(0x1000,20,3,7,0x2000,0x3000,11,1260));
    assert(!receipt.Matches(0x1000,20,3,7,0x2000,0x3000,11,1261));
    assert(!receipt.Matches(0x1000,20,3,7,0x2000,0x3000,11,1009));
    assert(!receipt.Matches(0,20,3,7,0x2000,0x3000,11,1020));
}
}
int main(){
    CompletedInputAcrossThreads();OverlapCannotBecomeACompletedReturn();
    NestedAndReentrantAccess();ExactReceipt();
    std::puts("private input phase exclusion and exact returned-neutral receipts passed");
}
