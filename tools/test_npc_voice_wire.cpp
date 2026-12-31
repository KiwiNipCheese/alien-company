#include "net/npc_voice_wire.h"
#include <cassert>
#include <cstdio>

using namespace aimp::npc_voice_wire;

int main() {
    Event b; b.stream = 0x1234567811223344ull; b.sequence = 9; b.kind = Kind::Bark; b.value = 0x15; b.several = true;
    b.target = Target::ClientPlayer; b.targetKind = 0; b.leaf = 0xA1B2C3D4; b.parent = 0x01020304; b.sourceMs = 0xFFFFFF00u; b.ageMs = 12;
    uint8_t bytes[Bytes + 4]{};
    assert(Encode(b, bytes, sizeof(bytes)) == Bytes);
    Event d; assert(Decode(bytes, Bytes, d));
    assert(d.stream == b.stream && d.sequence == 9 && d.kind == Kind::Bark && d.value == 0x15 && d.several && d.target == Target::ClientPlayer);
    assert(d.targetKind == 0 && d.leaf == b.leaf && d.parent == b.parent && d.sourceMs == b.sourceMs && d.ageMs == 12);
    // Framing: exact size, magic, version, reserved bytes.
    assert(!Decode(bytes, Bytes - 1, d) && !Decode(bytes, Bytes + 1, d));
    bytes[4] = 2; assert(!Decode(bytes, Bytes, d)); bytes[4] = 1;
    bytes[33] = 1; assert(!Decode(bytes, Bytes, d)); bytes[33] = 0;
    bytes[41] = 1; assert(!Decode(bytes, Bytes, d)); bytes[41] = 0;
    bytes[0] ^= 1; assert(!Decode(bytes, Bytes, d)); bytes[0] ^= 1;
    assert(Decode(bytes, Bytes, d));
    // A vocal carries no target and no squad flag; an Alien vocal type fits the enum.
    Event v; v.stream = 1; v.sequence = 1; v.kind = Kind::Vocal; v.value = 9; v.leaf = 1; v.parent = 2;
    assert(Valid(v) && Encode(v, bytes, sizeof(bytes)) == Bytes && Decode(bytes, Bytes, d) && d.kind == Kind::Vocal && d.targetKind == -1);
    Event bad = v; bad.value = MaxVocal + 1; assert(!Valid(bad));
    bad = v; bad.several = true; assert(!Valid(bad));
    bad = v; bad.target = Target::HostPlayer; bad.targetKind = 0; assert(!Valid(bad));
    bad = b; bad.value = MaxBark + 1; assert(!Valid(bad));
    bad = b; bad.targetKind = -1; assert(!Valid(bad));           // a target role needs its kind
    bad = b; bad.target = Target::None; assert(!Valid(bad));     // and a kind its role
    bad = b; bad.target = Target::None; bad.targetKind = -1; assert(Valid(bad));
    bad = b; bad.leaf = 0; assert(!Valid(bad));
    bad = b; bad.stream = 0; assert(!Valid(bad));
    bad = b; bad.ageMs = MaxAgeMs + 1; assert(!Valid(bad));
    bad = b; bad.targetKind = 40; assert(!Valid(bad));
    // Notice (version 2): the client's own player only, begin or end; versions never mix kinds.
    Event n; n.stream = 3; n.sequence = 4; n.kind = Kind::Notice; n.value = uint8_t(NoticePhase::Begin);
    n.target = Target::ClientPlayer; n.targetKind = 0; n.leaf = 5; n.parent = 6; n.sourceMs = 77;
    assert(Valid(n) && Encode(n, bytes, sizeof(bytes)) == Bytes && bytes[4] == NoticeVersion);
    assert(Decode(bytes, Bytes, d) && d.kind == Kind::Notice && d.value == 0 && d.target == Target::ClientPlayer && d.leaf == 5);
    bytes[4] = Version; assert(!Decode(bytes, Bytes, d)); bytes[4] = NoticeVersion;   // a version-1 build's view: refused
    n.value = uint8_t(NoticePhase::End); assert(Valid(n));
    bad = n; bad.value = 2; assert(!Valid(bad));
    bad = n; bad.target = Target::HostPlayer; assert(!Valid(bad));
    bad = n; bad.targetKind = 3; assert(!Valid(bad));
    bad = n; bad.several = true; assert(!Valid(bad));
    assert(Encode(b, bytes, sizeof(bytes)) == Bytes && bytes[4] == Version);
    bytes[4] = NoticeVersion; assert(!Decode(bytes, Bytes, d)); bytes[4] = Version;     // a bark never rides version 2
    // Receiver: in order, duplicates refused, a new stream restarts, a burst is bounded.
    Receiver r; Event e = b; e.sequence = 1;
    assert(r.Admit(e, 0) == Receiver::Verdict::Accept);
    assert(r.Admit(e, 0) == Receiver::Verdict::Duplicate);
    e.sequence = 2; assert(r.Admit(e, 0) == Receiver::Verdict::Accept);
    e.stream = 7; e.sequence = 1; assert(r.Admit(e, 0) == Receiver::Verdict::Accept);
    unsigned accepted = 1, limited = 0;
    for (uint32_t s = 2; s < 40; ++s) { e.sequence = s; const auto v2 = r.Admit(e, 0); accepted += v2 == Receiver::Verdict::Accept; limited += v2 == Receiver::Verdict::RateLimited; }
    assert(accepted == Receiver::Burst && limited == 40 - 1 - Receiver::Burst);
    e.sequence = 100; assert(r.Admit(e, 1000) == Receiver::Verdict::Accept);
    // Due: at the presentation clock, or HoldMs after arrival, or at once without a clock.
    assert(!Due(1000, true, 999, 0, 10));
    assert(Due(1000, true, 1000, 0, 10));
    assert(Due(0xFFFFFFF0u, true, 5, 0, 10));     // wraps
    assert(Due(1000, true, 0, 0, HoldMs));
    assert(Due(1000, false, 0, 0, 0));
    std::puts("npc_voice_wire: ok");
    return 0;
}
