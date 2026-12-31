#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace aimp {
// Native private-input access and correction/teardown share this actual fence.
// A native callback must not wait behind a drain which can itself flush native
// callbacks. Recursive access on the owning thread does not relock the SRW.
struct FullPlayerInputPhaseGate {
    SRWLOCK lock=SRWLOCK_INIT;
    std::atomic<uint32_t> refused{0};
    inline static thread_local FullPlayerInputPhaseGate* shared=nullptr;
    inline static thread_local FullPlayerInputPhaseGate* exclusive=nullptr;
    inline static thread_local unsigned depth=0;
    bool DrainingHere()const{return exclusive==this;}
    void Refuse(){++refused;}
    struct Access {
        FullPlayerInputPhaseGate* gate=nullptr;
        bool held=false;
        Access(FullPlayerInputPhaseGate& g,bool enter=true,bool tryOnly=false):gate(&g){
            if(!enter||exclusive==&g)return;
            if(shared==&g){++depth;held=true;return;}
            if(shared||exclusive)return;
            if(tryOnly){if(!TryAcquireSRWLockShared(&g.lock)){g.Refuse();return;}}
            else AcquireSRWLockShared(&g.lock);
            shared=&g;depth=1;held=true;
        }
        ~Access(){if(held&&!--depth){shared=nullptr;ReleaseSRWLockShared(&gate->lock);}}
        Access(const Access&)=delete;
        Access& operator=(const Access&)=delete;
    };
    struct Drain {
        FullPlayerInputPhaseGate* gate=nullptr;
        uint32_t observed=0;
        bool held=false;
        explicit Drain(FullPlayerInputPhaseGate& g):gate(&g){
            if(shared||exclusive||!TryAcquireSRWLockExclusive(&g.lock))return;
            exclusive=&g;observed=g.refused.load();held=true;
        }
        bool Undisturbed()const{return held&&gate->refused.load()==observed;}
        ~Drain(){if(held){exclusive=nullptr;ReleaseSRWLockExclusive(&gate->lock);}}
        Drain(const Drain&)=delete;
        Drain& operator=(const Drain&)=delete;
    };
};
// Published together under the copy frame lock only after the exact native
// service original returns neutral. A thread number is evidence, not ownership.
struct FullPlayerNeutralReceipt {
    uintptr_t body=0,service=0,link=0;
    uint32_t id=0,generation=0,lease=0,serial=0,thread=0,returnedMs=0;
    bool Matches(uintptr_t b,uint32_t actor,uint32_t gen,uint32_t l,
                 uintptr_t s,uintptr_t k,uint32_t observed,uint32_t now)const{
        return b&&actor&&gen&&l&&s&&k&&serial&&static_cast<int32_t>(serial-observed)>0&&
            uint32_t(now-returnedMs)<=250&&
            body==b&&id==actor&&generation==gen&&lease==l&&service==s&&link==k;
    }
};
}
