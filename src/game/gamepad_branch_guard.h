#pragma once
#include <cstdint>
namespace aimp {
// Authored DebugCondition true child is ActionIdle. Never modify shared nodes.
template<class Read> bool IsIdleDebugBranch(uintptr_t base,uintptr_t node,
        uintptr_t actor,uintptr_t target,bool active,Read read) {
    if(!active || !target || actor!=target || !node)return false;
    uint32_t vt=0,count=0,children=0,child=0,childVt=0;
    return read(node,&vt) && vt==base+0xEE4870 &&
        read(node+0x10,&count) && count==2 &&
        read(node+0xC,&children) && children &&
        read(children+4,&child) && child && read(child,&childVt) && childVt==base+0xEC2C10;
}
// Match only DebugCondition -> true child GamepadEligibility. Other debug
// branches (including Disable All Aliens) retain their original result.
template<class Read> bool IsGamepadDebugBranch(uintptr_t base,uintptr_t node,
        uintptr_t actor,uintptr_t target,bool active,Read read) {
    if(!active || !target || actor!=target || !node)return false;
    uint32_t vt=0,count=0,children=0,child=0,childVt=0;
    return read(node,&vt) && vt==base+0xEE4870 &&
        read(node+0x10,&count) && count==2 &&
        read(node+0xC,&children) && children &&
        read(children+4,&child) && child && read(child,&childVt) && childVt==base+0xEDFF28;
}
}
