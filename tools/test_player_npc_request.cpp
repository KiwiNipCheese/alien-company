#include "game/player_npc_request.h"
#include <cstdio>

static uint32_t Read(const uint8_t* data, int offset) {
    uint32_t value; memcpy(&value, data + offset, 4); return value;
}
int main() {
    const uint32_t ids[] = {10u, 11u, 65535u, 65536u};
    for (uint32_t id : ids) {
        uint8_t source[0xF0], saved[0xF0], output[0xF0];
        for (int i = 0; i < 0xF0; ++i) source[i] = static_cast<uint8_t>(i ^ 0x5A);
        source[0x10] = source[0x4C] = 1;
        const uint32_t collision = 0xA1A00000u | (id & 0xFFFFu);
        memcpy(source + 0x2C, &collision, 4);
        memcpy(source + 0xA4, "THE_PLAYER", 11);
        memcpy(saved, source, sizeof(saved));
        aimp::PreparePlayerNpcRequest(source, output, id);
        if (memcmp(source, saved, sizeof(source)) || Read(output, 0) != id ||
            Read(output, 0x0C) || output[0x10] || output[0x4C] ||
            Read(output, 0x2C) == Read(source, 0x2C) ||
            strcmp(reinterpret_cast<const char*>(output + 0xA4), "CUTSCENE")) return 1;
        for (int i = 0; i < 0xF0; ++i) {
            const bool changedField = i < 4 || (i >= 0x0C && i <= 0x10) ||
                (i >= 0x2C && i < 0x30) || i == 0x4C || (i >= 0xA4 && i < 0xE4);
            if (!changedField && output[i] != source[i]) return 2;
        }
    }
    puts("PASS: player source and model/skeleton fields unchanged; CUTSCENE attribute profile; player flag/handle cleared; source identity collision avoided");
}
