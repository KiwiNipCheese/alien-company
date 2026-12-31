// OBJ1 wire (net/objective_wire.h) and the objective reconcile decision (game/objective_state.h).
#include "net/objective_wire.h"
#include "game/objective_state.h"
#include "core/code_signature.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

namespace os = aimp::objective_state;
namespace ow = aimp::objective_wire;

static void Text(char* out, unsigned cap, const char* s) { os::SetText(out, cap, s, unsigned(std::strlen(s))); }

// CHSV01's objective state: primary A1_OBJ_M07_0710 / info A1_OBJ_M07_3414, sub A1_OBJ_M07_0710.
static os::State Chsv01() {
    os::State s; s.missionValid = true; s.mission = 7.1f;
    Text(s.primary.id, os::kIdBytes, "A1_OBJ_M07_0710"); Text(s.primary.info, os::kPrimaryInfoBytes, "A1_OBJ_M07_3414");
    s.primary.shown = 1;
    auto& sub = s.subs[0]; Text(sub.id, os::kIdBytes, "A1_OBJ_M07_0710");
    sub.marker[0] = -5.7f; sub.marker[1] = 12.9f; sub.marker[2] = 10.4f; sub.level = 0x7BA207BCu; sub.kind = 2; sub.shown = 1; sub.hasMarker = 1;
    return s;
}

// A fake progress object laid out as retail's [[12F0C88]+44].
struct Memory {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x3B50, 0);
    uintptr_t base = 0x10000000;
    bool Read(uintptr_t at, void* out, size_t n) const {
        if (at < base || at + n > base + bytes.size()) return false;
        std::memcpy(out, bytes.data() + (at - base), n); return true;
    }
    void Primary(const os::Primary& p) { uint8_t img[0x182]; os::PrimaryImage(p, img); std::memcpy(&bytes[os::kPrimary], img, sizeof(img)); }
    void Sub(unsigned i, const os::Sub& s) { uint8_t img[os::kSubStride]; os::SubImage(s, img); std::memcpy(&bytes[os::kSubs + i * os::kSubStride], img, sizeof(img)); }
};

int main() {
    // Layout constants against the retail disassembly (objective_state.h).
    static_assert(os::kPrimary + 0x180 == os::kPrimaryCompleted && os::kPrimary + 0x181 == os::kPrimaryShown);
    static_assert(os::kSubs + os::kSubCount * os::kSubStride == os::kExit);
    static_assert(os::kPrimary + 0xD90 == os::kExitFlag);   // 4270E0: [eax+0xD90] with eax = PS+2DB4

    // Every address is an RVA (base + value). The setter 38EE10 reads the HUD globals as absolute operands the
    // loader relocates: at the preferred base 00400000 the file holds 38EE87 80 3D 27 0F 64 01 00 and
    // 38EE90 8B 0D 8C A7 74 01. Relocating each with the header's RVA must give those bytes back; the preferred
    // VAs 174A78C / 1640F27 (once used as RVAs) read unrelated .data at base + 174A78C on every image.
    {
        namespace cs = aimp::code_signature;
        const uint8_t enabledFile[] = {0x80, 0x3D, 0x27, 0x0F, 0x64, 0x01, 0x00};
        const uint8_t managerFile[] = {0x8B, 0x0D, 0x8C, 0xA7, 0x74, 0x01};
        const uint8_t worldFile[] = {0xA1, 0x88, 0x0C, 0x6F, 0x01};                    // 1A4D20 mov eax,[16F0C88]
        uint8_t got[8];
        cs::Relocate(got, enabledFile, sizeof(enabledFile), 2, os::kPreferredBase, os::kUiEnabled);
        assert(!std::memcmp(got, enabledFile, sizeof(enabledFile)));
        cs::Relocate(got, managerFile, sizeof(managerFile), 2, os::kPreferredBase, os::kUiManager);
        assert(!std::memcmp(got, managerFile, sizeof(managerFile)));
        cs::Relocate(got, worldFile, sizeof(worldFile), 1, os::kPreferredBase, os::kWorld);
        assert(!std::memcmp(got, worldFile, sizeof(worldFile)));
        // As dumped from the connected host twin (AI.exe at 00DC0000): [kUiManager] = 0210A78C.
        cs::Relocate(got, managerFile, sizeof(managerFile), 2, 0x00DC0000, os::kUiManager);
        uint32_t operand = 0; std::memcpy(&operand, got + 2, 4);
        assert(operand == 0x0210A78Cu);
        static_assert(os::kUiEnabledRead + 9 == os::kUiManagerRead);                   // cmp (7) + je (2), then mov
    }

    // ReadProgress reads what the setters' images write, field for field.
    {
        Memory m; const auto want = Chsv01();
        m.Primary(want.primary); m.Sub(0, want.subs[0]);
        os::State got;
        assert(os::ReadProgress(m.base, [&](uintptr_t at, void* out, size_t n) { return m.Read(at, out, n); }, got));
        got.missionValid = true; got.mission = 7.1f;
        assert(os::Same(got, want));
        assert(!std::strcmp(got.primary.info, "A1_OBJ_M07_3414") && got.subs[0].level == 0x7BA207BCu && got.subs[0].hasMarker == 1);
        assert(os::SubsPresent(got) == 1);
        // An unterminated native buffer is bounded (127 characters, as the 0x80 fixed string keeps).
        std::memset(&m.bytes[os::kPrimary], 'A', os::kIdBytes);
        assert(os::ReadProgress(m.base, [&](uintptr_t at, void* out, size_t n) { return m.Read(at, out, n); }, got));
        assert(os::Len(got.primary.id, os::kIdBytes) == os::kIdBytes - 1);
        assert(!os::ReadProgress(0, [&](uintptr_t at, void* out, size_t n) { return m.Read(at, out, n); }, got));
        assert(!os::ReadProgress(m.base + 0x1000, [&](uintptr_t at, void* out, size_t n) { return m.Read(at, out, n); }, got));
    }

    // Wire round trip: the CHSV01 state, then a full one (every slot, the longest texts).
    ow::Snapshot snap; snap.stream = 0x1122334455667788ull; snap.revision = 7; snap.levelKey = ow::LevelKey("TECH_COMMS"); snap.hostMs = 1234;
    snap.state = Chsv01();
    uint8_t bytes[ow::MaxBytes];
    unsigned n = ow::Encode(snap, bytes, sizeof(bytes));
    assert(n > ow::HeaderBytes && n < 200);
    ow::Snapshot back;
    assert(ow::Decode(bytes, n, back) && back.stream == snap.stream && back.revision == 7 && back.levelKey == snap.levelKey && back.hostMs == 1234);
    assert(os::Same(back.state, snap.state) && back.state.missionValid && back.state.mission == 7.1f);
    {
        ow::Snapshot full = snap; char longId[200]; std::memset(longId, 'X', sizeof(longId)); longId[199] = 0;
        os::SetText(full.state.primary.id, os::kIdBytes, longId, 199); os::SetText(full.state.primary.info, os::kPrimaryInfoBytes, longId, 199);
        for (unsigned i = 0; i < os::kSubCount; ++i) {
            auto& s = full.state.subs[i]; os::SetText(s.id, os::kIdBytes, longId, 199); os::SetText(s.info, os::kSubInfoBytes, longId, 199);
            s.marker[0] = float(i); s.completed = i & 1; s.kind = i;
        }
        const unsigned big = ow::Encode(full, bytes, sizeof(bytes));
        assert(big && big <= ow::MaxBytes);
        ow::Snapshot b2; assert(ow::Decode(bytes, big, b2) && os::Same(b2.state, full.state) && os::SubsPresent(b2.state) == 10);
        assert(!ow::Encode(full, bytes, big - 1));   // no truncated message
    }
    // Malformed: magic, version, size, flags, a NUL inside a text, an unordered or out-of-range slot, trailing bytes.
    n = ow::Encode(snap, bytes, sizeof(bytes));
    auto refuses = [&](auto mutate, unsigned size) { uint8_t copy[ow::MaxBytes]; std::memcpy(copy, bytes, n); mutate(copy); ow::Snapshot x; return !ow::Decode(copy, size, x); };
    assert(refuses([](uint8_t* b) { b[0] ^= 1; }, n));
    assert(refuses([](uint8_t* b) { b[4] = 2; }, n));
    assert(refuses([](uint8_t* b) { b[5] = 2; }, n));
    assert(refuses([](uint8_t* b) { b[7] = 1; }, n));
    assert(refuses([](uint8_t* b) { b[6] = 11; }, n));
    assert(refuses([](uint8_t*) {}, n - 1));
    assert(refuses([](uint8_t*) {}, n + 1));
    assert(refuses([](uint8_t* b) { b[ow::HeaderBytes + 3] = 0; }, n));                 // NUL inside the primary id
    assert(refuses([](uint8_t* b) { std::memset(b + 8, 0, 8); }, n));                   // stream 0
    assert(refuses([](uint8_t* b) { std::memset(b + 16, 0, 4); }, n));                  // revision 0
    {
        const unsigned at = ow::HeaderBytes + 1 + 15 + 1 + 15 + 2;   // the first listed sub's index
        assert(bytes[at] == 0);
        assert(refuses([&](uint8_t* b) { b[at] = 10; }, n));
        ow::Snapshot two = snap; Text(two.state.subs[3].id, os::kIdBytes, "A1_OBJ_M07_9390");
        const unsigned m2 = ow::Encode(two, bytes, sizeof(bytes)); ow::Snapshot x;
        assert(ow::Decode(bytes, m2, x) && !std::strcmp(x.state.subs[3].id, "A1_OBJ_M07_9390"));
        // The second listed sub claims slot 0 again: not strictly increasing.
        const unsigned second = at + (1 + 1 + 15 + 1 + 0 + 12 + 8 + 3);
        assert(bytes[second] == 3);
        bytes[second] = 0; assert(!ow::Decode(bytes, m2, x));
    }
    {   // mission bits with the flag clear, or NaN
        ow::Snapshot none = snap; none.state.missionValid = false;
        n = ow::Encode(none, bytes, sizeof(bytes)); ow::Snapshot x;
        assert(ow::Decode(bytes, n, x) && !x.state.missionValid);
        bytes[28] = 1; assert(!ow::Decode(bytes, n, x));
    }
    assert(ow::LevelKey("TECH_COMMS") != ow::LevelKey("TECH_HUB") && ow::LevelKey("") != 0);

    // Receiver: the newest revision of the current stream; a heartbeat is Same; a restarted host is a new stream.
    {
        ow::Receiver r; ow::Snapshot s = snap; using V = ow::Receiver::Verdict;
        s.revision = 3; assert(r.Admit(s) == V::Accept);
        assert(r.Admit(s) == V::Same);
        s.revision = 2; assert(r.Admit(s) == V::Stale);
        s.revision = 5; assert(r.Admit(s) == V::Accept && r.revision == 5);
        s.stream = 99; s.revision = 1; assert(r.Admit(s) == V::NewStream && r.revision == 1);
        s.revision = 0x7FFFFFF0u; assert(r.Admit(s) == V::Accept);
        s.revision = 0x80000005u; assert(r.Admit(s) == V::Accept);   // serial arithmetic across the sign bit
        s.revision = 0x7FFFFFF1u; assert(r.Admit(s) == V::Stale);
    }

    // Reconcile: one native call at a time, mission first, primary before subs; idempotent once equal.
    {
        const auto host = Chsv01(); auto local = host;
        assert(os::Next(host, local).op == os::Op::None);
        // The host advanced: sub 3 "find another way in", primary info changed, mission 7.2.
        auto h2 = host; Text(h2.subs[3].id, os::kIdBytes, "A1_OBJ_M07_9390"); h2.subs[3].shown = 1;
        Text(h2.primary.info, os::kPrimaryInfoBytes, "A1_OBJ_M07_2853"); h2.mission = 7.2f;
        auto a = os::Next(h2, local); assert(a.op == os::Op::Mission);
        local.mission = h2.mission;
        a = os::Next(h2, local); assert(a.op == os::Op::SetPrimary);
        local.primary = h2.primary;
        a = os::Next(h2, local); assert(a.op == os::Op::SetSub && a.index == 3);
        local.subs[3] = h2.subs[3];
        assert(os::Next(h2, local).op == os::Op::None && os::Same(h2, local));
        // The client's own script added a sub and changed slot 0's marker: cleared and reset to the host's.
        Text(local.subs[5].id, os::kIdBytes, "A1_OBJ_M07_7523"); local.subs[0].marker[0] = 1.f;
        a = os::Next(h2, local); assert(a.op == os::Op::SetSub && a.index == 0);
        local.subs[0] = h2.subs[0];
        a = os::Next(h2, local); assert(a.op == os::Op::ClearSub && a.index == 5);
        local.subs[5] = os::Sub{};
        assert(os::Next(h2, local).op == os::Op::None);
        // The host cleared its primary: ClearPrimary (the native also clears the subs; the next read shows it).
        auto h3 = h2; h3.primary = os::Primary{};
        a = os::Next(h3, local); assert(a.op == os::Op::ClearPrimary);
        // Empty slots agree whatever their leftover fields; an unreadable mission is never mirrored.
        auto e1 = os::Sub{}, e2 = os::Sub{}; e2.kind = 9; e2.level = 1; assert(os::Same(e1, e2));
        auto u = h2; u.missionValid = false; u.mission = 99.f; assert(os::Next(u, local).op == os::Op::None);
        // Completed and shown flags count.
        auto h4 = h2; h4.subs[3].completed = 1; a = os::Next(h4, local); assert(a.op == os::Op::SetSub && a.index == 3);
        auto h5 = h2; h5.primary.completed = 1; assert(os::Next(h5, local).op == os::Op::SetPrimary);
    }
    // The native source images carry what the setters copy (38DCB0 for a sub, 38EE10 for the primary).
    {
        const auto s = Chsv01(); uint8_t img[os::kSubStride];
        os::SubImage(s.subs[0], img);
        float x; std::memcpy(&x, img + 0x100, 4); assert(x == -5.7f);
        uint32_t level, kind; std::memcpy(&kind, img + 0x10C, 4); std::memcpy(&level, img + 0x110, 4);
        assert(level == 0x7BA207BCu && kind == 2);
        assert(img[0x115] == 1 && img[0x116] == 1 && img[0x7F] == 0 && !std::strcmp(reinterpret_cast<char*>(img), "A1_OBJ_M07_0710"));
        uint8_t p[0x182]; os::PrimaryImage(s.primary, p);
        assert(!std::strcmp(reinterpret_cast<char*>(p + 0x80), "A1_OBJ_M07_3414") && p[0x181] == 1 && p[0x180] == 0);
    }
    std::puts("objective_mirror: ok");
    return 0;
}
