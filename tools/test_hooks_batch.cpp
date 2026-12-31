// Actual installation helper; MinHook boundaries are explicit offline doubles.
#include "core/hooks.cpp"
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>

namespace fixture {
struct Row {void* target=nullptr;bool enabled=false,queued=false;};
std::array<Row,16> rows{};unsigned creates=0,removes=0,applies=0,enables=0,freezes=0;
unsigned failCreate=0,failQueue=0,failEnable=0;bool failApply=false,scope=false;void* originals[3]{};
void* P(unsigned n){return reinterpret_cast<void*>(uintptr_t(n));}
Row* Find(void* target){for(auto& r:rows)if(r.target==target)return &r;return nullptr;}
void Reset(bool scoped=false){rows={};rows[15]={P(99),true,true};creates=removes=applies=enables=failCreate=failQueue=failEnable=0;failApply=false;
    scope=scoped;for(auto& p:originals)p=nullptr;}
}
namespace aimp {void LogWrite(const char*,const char*,...) {}}
extern "C" {
MH_STATUS WINAPI MH_Initialize(){return MH_OK;}
MH_STATUS WINAPI MH_Uninitialize(){return MH_OK;}
MH_STATUS WINAPI MH_CreateHook(void* target,void*,void** original){using namespace fixture;
    ++creates;if(creates==failCreate)return MH_ERROR_ALREADY_CREATED;
    for(auto& r:rows)if(!r.target){r.target=target;*original=P(100+creates);return MH_OK;}return MH_ERROR_MEMORY_ALLOC;}
// Outside an activation batch a single hook is enabled at once (one freeze each).
// Inside one only the fallback after a failed activation enables hooks singly.
MH_STATUS WINAPI MH_EnableHook(void* target){using namespace fixture;
    assert(scope&&"HookFunctionBatch must not enable entries individually");
    auto* r=Find(target);assert(r);if(r->enabled)return MH_ERROR_ENABLED;
    if(target==P(failEnable))return MH_ERROR_MEMORY_PROTECT;
    r->enabled=r->queued=true;++enables;++freezes;return MH_OK;}
MH_STATUS WINAPI MH_DisableHook(void*){return MH_OK;}
MH_STATUS WINAPI MH_RemoveHook(void* target){using namespace fixture;auto* r=Find(target);assert(r&&!r->enabled);*r={};++removes;return MH_OK;}
MH_STATUS WINAPI MH_QueueEnableHook(void* target){using namespace fixture;auto* r=Find(target);assert(r);
    if(target==P(failQueue))return MH_ERROR_NOT_CREATED;r->queued=true;return MH_OK;}
MH_STATUS WINAPI MH_QueueDisableHook(void* target){using namespace fixture;auto* r=Find(target);assert(r);r->queued=false;return MH_OK;}
// Like MinHook: patches queued entries in table order and stops at the first failure.
MH_STATUS WINAPI MH_ApplyQueued(){using namespace fixture;++applies;++freezes;
    if(!scope)assert(creates==3&&originals[0]&&originals[1]&&originals[2]); // Original pointers precede activation.
    for(auto& r:rows)if(r.target&&r.enabled!=r.queued){r.enabled=r.queued;if(failApply){failApply=false;return MH_ERROR_MEMORY_PROTECT;}}
    return MH_OK;}
VOID WINAPI MH_GetFreezeStats(MH_FREEZE_STATS* s){*s={};s->freezes=fixture::freezes;s->totalUs=1000;}
}
int main(){using namespace fixture;
    aimp::FunctionHook batch[3]={{P(1),P(11),&originals[0]},{P(2),P(12),&originals[1]},{P(3),P(13),&originals[2]}};
    Reset();assert(aimp::HookFunctionBatch(batch,3)&&applies==1&&!removes);
    for(const auto& h:batch)assert(Find(h.target)->enabled);assert(Find(P(99))->enabled);
    Reset();failCreate=2;assert(!aimp::HookFunctionBatch(batch,3)&&removes==1&&!applies&&Find(P(99))->enabled);
    Reset();failQueue=2;assert(!aimp::HookFunctionBatch(batch,3)&&removes==3&&!applies&&Find(P(99))->enabled);
    Reset();failApply=true;assert(!aimp::HookFunctionBatch(batch,3)&&applies==2&&!removes&&Find(P(99))->enabled);
    for(const auto& h:batch)assert(Find(h.target)&&!Find(h.target)->enabled&&*h.original);
    std::puts("hook batch original/activation/partial-failure boundaries passed");

    // HookActivationBatch: HookFunction inside it queues (trampoline ready at once);
    // Commit() activates everything the thread queued so far in one freeze, nested
    // or not: a caller that needs its hooks live commits its own nested batch.
    void* o[6]{};
    Reset(true);
    {const auto before=aimp::HookFreezeTotals().count;
     aimp::HookActivationBatch outer;
     assert(aimp::HookFunction(P(1),P(11),&o[0])&&o[0]&&!Find(P(1))->enabled&&aimp::HookActivationPending()==1);
     {aimp::HookActivationBatch nested;
      assert(aimp::HookFunction(P(2),P(12),&o[1])&&!Find(P(2))->enabled&&aimp::HookActivationPending()==2);
      // Honest: the nested commit activates its hook and the outer one queued before it.
      assert(nested.Commit()&&applies==1&&Find(P(1))->enabled&&Find(P(2))->enabled&&!aimp::HookActivationPending());
      assert(nested.Commit()&&applies==1);}  // idempotent
     // The outer batch is still open after the nested one closed.
     assert(aimp::HookFunction(P(3),P(13),&o[2])&&!Find(P(3))->enabled&&aimp::HookActivationPending()==1);
     assert(!enables);
     assert(outer.Commit()&&applies==2&&!enables);
     for(unsigned n=1;n<=3;++n)assert(Find(P(n))->enabled);
     assert(outer.Commit()&&applies==2);  // idempotent
     assert(aimp::HookFreezeTotals().count==before+2);}
    // Closed: HookFunction enables at once again (one freeze per hook).
    assert(!aimp::HookActivationPending());
    assert(aimp::HookFunction(P(4),P(14),&o[3])&&enables==1&&Find(P(4))->enabled);
    // An empty batch freezes nothing; nor does a flush without a batch.
    {const auto before=aimp::HookFreezeTotals().count;aimp::HookActivationBatch empty;
     assert(empty.Commit()&&applies==2&&aimp::HookFreezeTotals().count==before);}
    assert(aimp::HookActivationFlush()&&applies==2);
    // A nested batch that ends without Commit() leaves its hooks to the outer one.
    Reset(true);
    {aimp::HookActivationBatch outer;
     {aimp::HookActivationBatch nested;assert(aimp::HookFunction(P(1),P(11),&o[0]));}
     assert(!applies&&!Find(P(1))->enabled&&aimp::HookActivationPending()==1);
     assert(aimp::HookFunction(P(2),P(12),&o[1]));}
    assert(applies==1&&Find(P(1))->enabled&&Find(P(2))->enabled&&!aimp::HookActivationPending());
    // HookActivationFlush() inside a batch activates what is queued; the batch stays open.
    Reset(true);
    {aimp::HookActivationBatch outer;
     assert(aimp::HookFunction(P(1),P(11),&o[0])&&aimp::HookActivationFlush()&&applies==1&&Find(P(1))->enabled);
     assert(aimp::HookFunction(P(2),P(12),&o[1])&&!Find(P(2))->enabled);
     assert(outer.Commit()&&applies==2&&Find(P(2))->enabled);}
    // HookFunctionBatch inside an open batch joins it: no activation of its own.
    Reset(true);
    {aimp::HookActivationBatch outer;
     assert(aimp::HookFunctionBatch(batch,3)&&!applies&&aimp::HookActivationPending()==3);
     for(const auto& h:batch)assert(!Find(h.target)->enabled&&*h.original);
     assert(aimp::HookFunction(P(4),P(14),&o[3]));
     assert(outer.Commit()&&applies==1);
     for(unsigned n=1;n<=4;++n)assert(Find(P(n))->enabled);}
    // ... and its queue failure still removes all of it, leaving the batch's other hooks.
    Reset(true);failQueue=2;
    {aimp::HookActivationBatch outer;
     assert(aimp::HookFunction(P(5),P(15),&o[0]));
     assert(!aimp::HookFunctionBatch(batch,3)&&removes==3&&aimp::HookActivationPending()==1);
     assert(outer.Commit()&&Find(P(5))->enabled);}
    // The destructor commits.
    Reset(true);{aimp::HookActivationBatch b;assert(aimp::HookFunction(P(5),P(15),&o[0]));}
    assert(applies==1&&Find(P(5))->enabled);
    // A queue failure removes only that hook; the rest of the batch activates.
    Reset(true);failQueue=6;
    {aimp::HookActivationBatch b;assert(aimp::HookFunction(P(5),P(15),&o[0]));
     assert(!aimp::HookFunction(P(6),P(16),&o[1])&&!Find(P(6))&&removes==1);
     assert(b.Commit()&&Find(P(5))->enabled);}
    // A failed activation falls back to enabling each hook singly: every
    // HookFunction that returned true is live, nothing counted as failed.
    Reset(true);failApply=true;
    assert(!aimp::HookActivationBatchFailures());
    {aimp::HookActivationBatch b;assert(aimp::HookFunction(P(7),P(17),&o[0])&&aimp::HookFunction(P(8),P(18),&o[1]));
     assert(b.Commit()&&applies==1&&enables==1&&!removes);
     assert(Find(P(7))->enabled&&Find(P(8))->enabled&&Find(P(99))->enabled);}
    assert(!aimp::HookActivationBatchFailures());
    // A hook that still fails stays inactive, leaves the MinHook queue, keeps its
    // trampoline, and is counted; every scope open across it reports false.
    Reset(true);failApply=true;failEnable=8;
    {aimp::HookActivationBatch outer;
     {aimp::HookActivationBatch nested;
      assert(aimp::HookFunction(P(7),P(17),&o[0])&&aimp::HookFunction(P(8),P(18),&o[1]));
      assert(!nested.Commit()&&applies==1&&!removes);
      assert(Find(P(7))->enabled&&!Find(P(8))->enabled&&!Find(P(8))->queued&&o[1]&&Find(P(99))->enabled);
      assert(!nested.Commit());}
     assert(aimp::HookFunction(P(9),P(19),&o[2]));
     assert(!outer.Commit()&&applies==2&&Find(P(9))->enabled);}
    assert(aimp::HookActivationBatchFailures()==1);
    // A scope opened after the failure starts clean.
    {aimp::HookActivationBatch later;assert(aimp::HookFunction(P(10),P(20),&o[3])&&later.Commit());}
    assert(aimp::HookActivationBatchFailures()==1);
    std::puts("hook activation batch: queued creation, honest nested commit, flush, join, fallback, failure accounting passed");
}
