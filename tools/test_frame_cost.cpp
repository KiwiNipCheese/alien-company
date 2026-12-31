// The frame's cost split (src/core/frame_cost.h) and the faster checksum (src/net/crc32.h), which must give the values older builds send.
#include "core/frame_cost.h"
#include "net/crc32.h"
#include "net/npc_snapshot.h"
#include "net/pose_codec.h"
#include <cassert>
#include <cstdio>
#include <utility>
#include <vector>
namespace fc = aimp::frame_cost;
using fc::Part;

static uint32_t Slow(uint32_t crc, const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i) { crc ^= p[i]; for (unsigned b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & uint32_t(-int32_t(crc & 1))); }
    return crc;
}

int main() {
    // Every length around the eight-byte step, every start offset, and in pieces.
    std::vector<uint8_t> bytes(9000); uint32_t x = 12345;
    for (auto& b : bytes) { x = x * 1664525u + 1013904223u; b = uint8_t(x >> 24); }
    for (size_t n = 0; n < 40; ++n) for (size_t at = 0; at < 9; ++at) assert(aimp::crc32::Update(~0u, bytes.data() + at, n) == Slow(~0u, bytes.data() + at, n));
    assert(aimp::crc32::Update(~0u, bytes.data(), bytes.size()) == Slow(~0u, bytes.data(), bytes.size()));
    assert(aimp::crc32::Update(aimp::crc32::Update(7, bytes.data(), 13), bytes.data() + 13, 500) == Slow(7, bytes.data(), 513));
    const uint8_t known[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    assert(aimp::npc_snapshot::Checksum(known, 9) == 0xCBF43926u && ~aimp::pose_codec::CrcUpdate(~0u, known, 9) == 0xCBF43926u);

    // The parts are exclusive and add up to the frame.
    fc::Ledger l; fc::Times t;
    assert(!l.Frame(100, t));                        // starts the clock
    const Part a = l.Enter(Part::Other, 110);        // game 10
    const Part b = l.Enter(Part::Log, 115);          // other 5
    l.Leave(b, 118);                                 // log 3
    l.Enter(Part::Doors, 120);                       // other 2 (a scope that goes on as another part)
    l.Leave(a, 126);                                 // doors 6
    assert(l.Frame(150, t) && t.Sum() == 50);        // game 24
    assert(t.part[unsigned(Part::Game)] == 34 && t.part[unsigned(Part::Other)] == 7 && t.part[unsigned(Part::Log)] == 3 && t.part[unsigned(Part::Doors)] == 6);
    assert(t.Mod() == 16 && t.Biggest() == unsigned(Part::Game) && t.BiggestOurs() == unsigned(Part::Other));
    // A scope open across the boundary goes on in the next frame; a clock that steps back costs nothing.
    const Part c = l.Enter(Part::Picture, 160); assert(l.Frame(170, t) && t.part[unsigned(Part::Picture)] == 10); l.Leave(c, 165); l.Leave(c, 175);
    assert(l.Frame(180, t) && t.Sum() == 10);
    uint32_t frames = 0; const auto w = l.TakeWindow(frames);
    assert(frames == 3 && w.Sum() == 80 && l.total.Sum() == 80 && l.frames == 3);
    l.TakeWindow(frames); assert(!frames && fc::Text(fc::Times{}, 0) == "no frames");

    // One line a second at most, and the next one says how many were left out.
    fc::SlowGate g; uint32_t before = 9;
    assert(!g.Take(50, 1000, before) && g.Take(51, 1000, before) && before == 0);
    assert(!g.Take(80, 1500, before) && !g.Take(80, 1999, before) && g.Take(80, 2000, before) && before == 2);
    fc::SlowGate wrap; assert(wrap.Take(60, 0xFFFFFF00u, before) && !wrap.Take(60, 0x10u, before) && wrap.Take(60, 0x400u, before) && before == 1);

    // Another thread's scopes never touch the ledger.
    assert(!fc::Measured()); { fc::Scope none(Part::Log); } assert(fc::Clock().frames == 0);
    assert(!fc::FrameEnds(t) && fc::Measured()); { fc::Scope s(Part::Log); Sleep(2); } assert(fc::FrameEnds(t) && fc::Ms(t.part[unsigned(Part::Log)]) >= 1);
    HANDLE other = CreateThread(nullptr, 0, [](void*) -> DWORD { fc::Scope s(Part::Doors); Sleep(5); return fc::Measured(); }, nullptr, 0, nullptr);
    WaitForSingleObject(other, INFINITE); DWORD code = 1; GetExitCodeThread(other, &code); CloseHandle(other);
    assert(!code && fc::FrameEnds(t) && t.part[unsigned(Part::Doors)] == 0);

    // What the check of one drawn mesh cost: the bones of a human (113), both hashes, before and after the engine's call.
    const auto cost = [&](auto hash) { const auto start = fc::Now(); uint32_t sum = 0; for (unsigned i = 0; i < 400; ++i) { sum += hash(~0u, bytes.data(), 113 * 64); sum += hash(sum, bytes.data(), 113 * 48); }
        const double us = fc::Ms(fc::Now() - start) * 1000 / 200; return std::pair{us, sum}; };
    const auto slow = cost([](uint32_t c, const uint8_t* p, size_t n) { return Slow(c, p, n); }), fast = cost([](uint32_t c, const uint8_t* p, size_t n) { return aimp::crc32::Update(c, p, n); });
    assert(slow.second == fast.second);
    printf("frame_cost: one drawn human mesh hashed in %.1f us before, %.1f us with tables; parts add up, one slow line a second PASS\n", slow.first, fast.first);
}
