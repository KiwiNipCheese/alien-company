#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

// Reflected CRC-32 (polynomial EDB88320), eight bytes a step. The same values as the bit-by-bit loops it replaces (npc_snapshot::Checksum,
// pose_codec::CrcUpdate): both go over the wire, so a PC with an older build must agree. test_frame_cost compares them.
namespace aimp::crc32 {
constexpr std::array<std::array<uint32_t, 256>, 8> MakeTables() {
    std::array<std::array<uint32_t, 256>, 8> t{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (unsigned b = 0; b < 8; ++b) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        t[0][i] = c;
    }
    for (uint32_t i = 0; i < 256; ++i)
        for (unsigned k = 1; k < 8; ++k) t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 255u];
    return t;
}
inline constexpr auto kTables = MakeTables();

// Chainable: start with ~0u, invert at the end.
inline uint32_t Update(uint32_t crc, const uint8_t* p, size_t n) {
    const auto& t = kTables;
    for (; n >= 8; n -= 8, p += 8) {
        const uint32_t a = crc ^ (uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24);
        crc = t[7][a & 255] ^ t[6][(a >> 8) & 255] ^ t[5][(a >> 16) & 255] ^ t[4][a >> 24] ^ t[3][p[4]] ^ t[2][p[5]] ^ t[1][p[6]] ^ t[0][p[7]];
    }
    for (; n; --n, ++p) crc = (crc >> 8) ^ t[0][(crc ^ *p) & 255];
    return crc;
}
}
