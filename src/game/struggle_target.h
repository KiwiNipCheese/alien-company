#pragma once
#include <cstdint>

namespace aimp {
struct StruggleTarget {
    uintptr_t action=0, receiver=0, attacker=0, link=0;
    uint32_t pair[2]={}, attackerId=0, stamp=0, counter=0, threshold=0;
    bool SameLifetime(const StruggleTarget& b) const {
        return action==b.action && receiver==b.receiver && attacker==b.attacker &&
            attackerId==b.attackerId && stamp==b.stamp && link==b.link &&
            pair[0]==b.pair[0] && pair[1]==b.pair[1];
    }
};
// Read-only lookup. Never call the native map accessor: it can insert keys.
template<class Read> bool FindCloneStruggle(uintptr_t base,uintptr_t body,uint32_t id,
        uintptr_t player,uint32_t playerId,Read read,StruggleTarget& out) {
    out={};
    bool readable=true;
    auto word=[&](uintptr_t at)->uint32_t {uint32_t n=0; if(!read(at,&n)){readable=false;return 0;}return n;};
    const auto vt=static_cast<uint32_t>(base+0xEF5D80);
    auto actor=[&](uintptr_t p,uint32_t expected){return p && expected && word(p)==vt && word(p+0x50)==expected;};
    if(!body || body==player || id==playerId || !actor(body,id) || !actor(player,playerId) ||
       word(base+0x1307A48)!=player)return false;
    unsigned slots=0;
    for(unsigned i=1;i<18;i++)if(word(base+0x1307A48+i*0xB0)==body)++slots;
    if(slots!=1)return false;
    const uint32_t link=word(body+0x7C8),playerLink=word(player+0x7C8);
    if(!link || !playerLink || link==playerLink || !(word(body+0x33C)&0xffff))return false;
    const uint32_t a=word(body+0x54),b=word(body+0x58);
    if(!a || !b)return false;
    const auto owner=word(base+0x12F0C88),manager=owner?word(owner):0;
    if(!manager || word(manager+0x68)!=base+0xEF5100)return false;
    const uint32_t count=word(manager+0x418);
    if(!count || count>64)return false;
    uintptr_t recipient=0;unsigned matches=0,slot=64;
    for(uint32_t i=0;i<count;i++) {
        const uintptr_t entry=manager+0x41C+i*12;
        if(word(entry)!=a || word(entry+4)!=b)continue;
        if(++matches>1)return false;
        slot=word(entry+8)&0xffff;
        if(slot>=64)return false;
        recipient=word(manager+0x318+slot*4);
    }
    if(!recipient || word(recipient)!=base+0xEAE168 || word(base+0xEAE180)!=base+0x2600D0)return false;
    const uintptr_t action=recipient-0x60,attacker=word(action+4);
    const uint32_t attackerId=attacker?word(attacker+0x50):0;
    if(word(action)!=base+0xEAE1B8 || word(action+0x44)!=body || attacker==body || attacker==player ||
       !actor(attacker,attackerId) || !attackerId || !(word(action+0xBC)>>24))return false;
    if(word(action+0xD8)!=a || word(action+0xDC)!=b)return false;
    const uint32_t attributes=word(attacker+0x1154),threshold=attributes?(word(attributes+0x2C4)&0xffff):0;
    const uint32_t counter=word(action+0xC0),stamp=word(action+0x138);
    if(!threshold || threshold>1000 || counter>=threshold)return false;
    if(!actor(body,id) || !actor(player,playerId) || !actor(attacker,attackerId) ||
       word(body+0x7C8)!=link || word(body+0x54)!=a || word(body+0x58)!=b ||
       word(action+0x44)!=body || word(action+0x138)!=stamp ||
       word(manager+0x418)!=count || word(manager+0x318+slot*4)!=recipient || !readable)return false;
    out={action,recipient,attacker,link,{a,b},attackerId,stamp,counter,threshold};return true;
}
}
