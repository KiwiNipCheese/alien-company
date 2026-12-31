#pragma once
#include <cstdint>
namespace aimp {
// Only the moved actor needs an interruptible state. The destination actor is
// an identity-checked read-only position anchor and receives no native calls.
inline bool TeleportRoleAllowed(bool moved,uint16_t health,uint8_t paired,uint32_t mode){
    return health && (!moved || (!paired && mode!=5 && mode!=9));
}
}
