#pragma once
#include <cstdint>
#include <cmath>

namespace aimp {
// A movement lease ends on native interaction/death or actor replacement.
// It never restores an old transform or resumes after the native action ends.
struct CloneMovementIdentity {
    uint32_t body=0,id=0,link=0,pairA=0,pairB=0,mode=0;
    uint32_t player=0,playerId=0,playerLink=0;
    bool Same(const CloneMovementIdentity& b) const {
        return body==b.body && id==b.id && link==b.link && pairA==b.pairA &&
            pairB==b.pairB && mode==b.mode && player==b.player &&
            playerId==b.playerId && playerLink==b.playerLink;
    }
};
template<class Read> bool ReadCloneMovementIdentity(uintptr_t base,uintptr_t body,
        uint32_t id,Read read,CloneMovementIdentity& out,bool nativePlayerRegistry=false) {
    bool ok=true;
    auto word=[&](uintptr_t at){uint32_t n=0;if(!read(at,&n))ok=false;return n;};
    const uint32_t vt=static_cast<uint32_t>(base+0xEF5D80);
    const uintptr_t table=base+0x1307A48;
    auto currentPlayer=[&](){
        if(!nativePlayerRegistry)return word(table);
        const uint32_t world=word(base+0x12F0C88);if(!world)return 0u;
        const uint32_t manager=word(world+8);if(!manager || !word(manager+0x84))return 0u;
        const uint32_t array=word(manager+0x80);return array?word(array):0u;
    };
    const uint32_t player=currentPlayer();
    if(!body || !id || !player || body==player || word(body)!=vt ||
       word(body+0x50)!=id || word(player)!=vt)return false;
    unsigned slots=0;
    for(unsigned i=1;i<18;++i)if(word(table+i*0xB0)==body)++slots;
    CloneMovementIdentity live{static_cast<uint32_t>(body),id,word(body+0x7C8),
        word(body+0x54),word(body+0x58),word(body+0x2CF0),player,
        word(player+0x50),word(player+0x7C8)};
    // +297 paired flag; +33C low u16 health verified by native health handler.
    if(slots!=1 || !live.link || !live.playerLink || live.link==live.playerLink ||
       !live.playerId || id==live.playerId || !live.pairA || !live.pairB ||
       live.mode==5 || live.mode==9 || (word(body+0x294)>>24) ||
       !(word(body+0x33C)&0xffff))return false;
    if(currentPlayer()!=player || word(body)!=vt || word(body+0x50)!=id ||
       word(body+0x7C8)!=live.link || word(body+0x54)!=live.pairA ||
       word(body+0x58)!=live.pairB || word(body+0x2CF0)!=live.mode ||
       (word(body+0x294)>>24) || !(word(body+0x33C)&0xffff) ||
       word(player+0x50)!=live.playerId || word(player+0x7C8)!=live.playerLink || !ok)return false;
    out=live;return true;
}
inline bool CloneRootInTestRange(const float origin[3],const float current[3]) {
    for(unsigned i=0;i<3;++i)
        if(!std::isfinite(origin[i]) || !std::isfinite(current[i]) ||
           std::fabs(origin[i])>100000 || std::fabs(current[i])>100000)return false;
    const float x=current[0]-origin[0],z=current[2]-origin[2];
    return x*x+z*z<=2.25f && std::fabs(current[1]-origin[1])<=0.75f;
}
}
