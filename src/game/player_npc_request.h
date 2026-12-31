#pragma once
#include <cstdint>
#include <cstring>

namespace aimp {
// Only the captured request is copied, never a live Character or its assets.
// Keep player model/skeleton fields, but replace the ATTRIBUTE profile. The
// THE_PLAYER profile independently enables Is_Player_Character/is_player_1
// and PlayerBehaviour even when the request flag is cleared. CUTSCENE is a
// shipped, registered human-NPC profile with NoBehaviour and TM_NONE.
inline void PreparePlayerNpcRequest(const uint8_t (&source)[0xF0],
                                    uint8_t (&output)[0xF0], uint32_t id)
{
    memcpy(output, source, sizeof(output));
    memcpy(output, &id, 4);
    const uint32_t noHandle = 0;
    memcpy(output + 0x0C, &noHandle, 4);
    output[0x10] = 0;
    uint32_t entity = 0xA1A00000u | (id & 0xFFFFu);
    uint32_t originalEntity = 0;
    memcpy(&originalEntity, source + 0x2C, 4);
    if (entity == originalEntity) entity ^= 0x00010000u;
    memcpy(output + 0x2C, &entity, 4);
    output[0x4C] = 0;
    memset(output + 0xA4, 0, 64);
    memcpy(output + 0xA4, "CUTSCENE", 9);
}
}
