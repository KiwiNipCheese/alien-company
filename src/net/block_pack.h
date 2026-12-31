#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

// A small LZ77 for the checkpoint transfer's 64 KiB chunks (net/checkpoint_transfer.h). A save image is 2 MiB, four fifths
// of it zeros: sent raw it took 13 s of every join and level change between two PCs.
// Sequence: token (high nibble literals, low nibble match length - 4; 15 = more bytes follow, each added, until one is
// not 255), literals, then a 2-byte distance, except after the last literals.
namespace aimp::block_pack {
constexpr unsigned MaxBlock = 64 * 1024, HashBits = 14, MinMatch = 4;
inline void Length(std::vector<uint8_t>& out, unsigned rest) { for (; rest >= 255; rest -= 255) out.push_back(255); out.push_back(uint8_t(rest)); }
inline std::vector<uint8_t> Pack(const uint8_t* in, unsigned size) {
    std::vector<uint8_t> out;
    if (!in || !size || size > MaxBlock) return out;
    std::vector<int32_t> last(size_t(1) << HashBits, -1);
    const auto word = [&](unsigned at) { uint32_t v; std::memcpy(&v, in + at, 4); return v; };
    const auto emit = [&](unsigned from, unsigned literals, unsigned match, unsigned distance) {
        const unsigned extra = match ? match - MinMatch : 0;
        out.push_back(uint8_t((literals < 15 ? literals : 15) << 4 | (extra < 15 ? extra : 15)));
        if (literals >= 15) Length(out, literals - 15);
        out.insert(out.end(), in + from, in + from + literals);
        if (!match) return;
        out.push_back(uint8_t(distance)); out.push_back(uint8_t(distance >> 8));
        if (extra >= 15) Length(out, extra - 15);
    };
    unsigned at = 0, start = 0;
    while (at + MinMatch <= size) {
        const uint32_t value = word(at), slot = (value * 2654435761u) >> (32 - HashBits);
        const int32_t before = last[slot]; last[slot] = int32_t(at);
        if (before < 0 || at - unsigned(before) > 65535 || word(unsigned(before)) != value) { ++at; continue; }
        unsigned match = MinMatch;
        while (at + match < size && in[unsigned(before) + match] == in[at + match]) ++match;
        emit(start, at - start, match, at - unsigned(before));
        at += match; start = at;
    }
    emit(start, size - start, 0, 0);
    return out;
}
// Exactly `size` bytes from untrusted input, or false.
inline bool Unpack(const uint8_t* in, unsigned packed, uint8_t* out, unsigned size) {
    if (!in || !out || !size) return false;
    unsigned at = 0, done = 0;
    const auto more = [&](unsigned& length) {
        for (uint8_t next = 255; next == 255; length += next) { if (at >= packed || length > MaxBlock) return false; next = in[at++]; }
        return true; };
    while (at < packed) {
        const uint8_t token = in[at++];
        unsigned literals = token >> 4, match = token & 15;
        if (literals == 15 && !more(literals)) return false;
        if (literals > packed - at || literals > size - done) return false;
        std::memcpy(out + done, in + at, literals); at += literals; done += literals;
        if (at == packed) return done == size && !match;
        if (packed - at < 2) return false;
        const unsigned distance = in[at] | unsigned(in[at + 1]) << 8; at += 2;
        if (match == 15 && !more(match)) return false;
        match += MinMatch;
        if (!distance || distance > done || match > size - done) return false;
        for (unsigned i = 0; i < match; ++i, ++done) out[done] = out[done - distance];
    }
    return false;
}
}  // namespace aimp::block_pack
