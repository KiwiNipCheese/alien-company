#pragma once
#include <cstdint>

namespace aimp::player_baseline {
// Live controller identity, independent of the bounded/rearmed factory trace.
// The caller supplies fault-contained reads and the captured native request ID.
template<class Read>
uintptr_t Resolve(uintptr_t base, uint32_t expectedId, Read read, bool nativeRegistry=false) {
    if (!base || !expectedId) return 0;
    auto slotAddress=[&]() -> uintptr_t {
        if(!nativeRegistry)return base+0x1307A48;
        uintptr_t world=0,manager=0,count=0,array=0;
        if(!read(base+0x12F0C88,&world) || !world || !read(world+8,&manager) || !manager ||
           !read(manager+0x84,&count) || !count || !read(manager+0x80,&array))return 0;
        return array;
    };
    const uintptr_t slot=slotAddress();
    if(!slot)return 0;
    uintptr_t body=0, vt=0, id=0, link=0, again=0;
    if (!read(slot,&body) || !body || !read(body,&vt) || vt!=base+0xEF5D80 ||
        !read(body+0x50,&id) || id!=expectedId || !read(body+0x7C8,&link) || !link)
        return 0;
    if (slotAddress()!=slot || !read(slot,&again) || again!=body || !read(body,&again) || again!=vt ||
        !read(body+0x50,&again) || again!=id || !read(body+0x7C8,&again) || again!=link)
        return 0;
    return body;
}
}
