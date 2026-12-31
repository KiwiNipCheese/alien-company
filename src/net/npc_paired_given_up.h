#pragma once
#include <cstdint>

// One native grab, one encounter. A friend's machine that could not show a grab sent an Abort; the host retired its row, saw the same native action still
// running, and sent it as a NEW encounter: 30 of them in 4 s. What was given up stays given up until that native action is
// gone; the grab itself runs on untouched. The friend remembers what it gave up too: the host's resends are still under way when the Abort leaves.
// Pure, tested offline (tools/test_npc_paired_journal.cpp).
namespace aimp::npc_paired {
struct GivenUp {
    static constexpr unsigned Rows=18;
    struct Row {uintptr_t body=0,action=0;uint32_t generation=0;uint8_t serial=0;} rows[Rows];
    void Note(uintptr_t body,uint32_t generation,uintptr_t action,uint8_t serial){
        if(!body||!action)return;
        Row* at=nullptr;for(auto& r:rows)if(r.body==body)at=&r;
        if(!at)for(auto& r:rows)if(!r.body||r.generation!=generation){at=&r;break;}
        if(at)*at={body,action,generation,serial};
    }
    // action: the grab action this body is in now, 0 for none. True: that very one was given up. Any other ends the memory.
    bool Holds(uintptr_t body,uint32_t generation,uintptr_t action,uint8_t serial){
        for(auto& r:rows)if(r.body==body&&body){
            if(r.generation==generation&&r.action==action&&r.serial==serial)return true;
            r={};return false;
        }
        return false;
    }
};
// The friend's side: the last encounter of a body it gave up, by the host's own number (which only grows while the host's nonce lives).
struct Refused {
    struct Row {uintptr_t body=0;uint32_t generation=0;uint64_t authority=0,action=0;} rows[GivenUp::Rows];
    void Note(uintptr_t body,uint32_t generation,uint64_t authority,uint64_t action){
        if(!body||!action)return;
        Row* at=nullptr;for(auto& r:rows)if(r.body==body)at=&r;
        if(!at)for(auto& r:rows)if(!r.body||r.generation!=generation){at=&r;break;}
        if(at)*at={body,generation,authority,action};
    }
    bool Holds(uintptr_t body,uint32_t generation,uint64_t authority,uint64_t action)const{
        for(const auto& r:rows)if(body&&r.body==body)return r.generation==generation&&r.authority==authority&&action<=r.action;
        return false;
    }
};
// The engine's table of reserved pairs ([[12F0C88]]+90: rows of 20h at [+280], their number at +284, at most 20; a row starts with two script pairs).
// A row belongs to the paired actions of its two; nobody in such an action means nobody will ever take it out (their destructors do: 25DDD0, 25E180).
// Actions: Joe's attack, its grab victim, the break, the Alien's attack and victim, the struck victim, the killed one.
inline bool UsesReservation(uint32_t vtableRva){
    for(const uint32_t v:{0xEAE1B8u,0xEAE278u,0xEAE4B8u,0xEAE5D0u,0xEAE690u,0xEADF28u,0xEADE68u})if(v==vtableRva)return true;
    return false;
}
}