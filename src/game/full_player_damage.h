#pragma once
#include <cstdint>
namespace aimp {
bool FullPlayerDamageInstall(uintptr_t base);
// Called after the full-copy generation and private-context checks. Only a
// directly attributed local<->clone hit is excluded; null/environment, self,
// NPC attackers and unknown projectile ownership retain the original behavior.
template<class Read> bool FullPlayerFriendlyDamage(uintptr_t base,uintptr_t clone,
        uint32_t cloneId,uintptr_t local,uint32_t localId,uintptr_t component,
        uintptr_t cause,uint32_t amount,Read read){
    if(!base||!clone||!local||clone==local||!cloneId||!localId||cloneId==localId)return false;
    // Retail consumes the low signed16 damage amount. Do not intercept a zero
    // notification or a negative/healing use of this entry point.
    if(static_cast<int16_t>(amount)<=0)return false;
    uintptr_t victim=0;
    if(component==clone+0x320&&cause==local)victim=clone;
    else if(component==local+0x320&&cause==clone)victim=local;
    else return false;
    uint32_t value=0;
    return read(clone,&value)&&value==base+0xEF5D80&&
        read(clone+0x50,&value)&&value==cloneId&&
        read(local,&value)&&value==base+0xEF5D80&&
        read(local+0x50,&value)&&value==localId&&
        read(component+0x24,&value)&&value==victim;
}
}
