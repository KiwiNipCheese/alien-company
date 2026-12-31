#include "net/trigger_wire.h"
#include <cassert>
#include <cstdio>

using namespace aimp::trigger_wire;

int main() {
    Event e; e.stream = 0x1122334455667789ull; e.sequence = 3; e.kind = Kind::Enter; e.role = Role::ClientPlayer; e.cls = 3;
    e.generation = 2; e.leaf = 0xF829C052u; e.parent = 0x7BA207BCu; e.hostMs = 123456;
    uint8_t bytes[Bytes + 4]{};
    assert(Encode(e, bytes, sizeof(bytes)) == Bytes);
    assert(Get(bytes, 4) == Magic && bytes[0] == 'T' && bytes[1] == 'R' && bytes[2] == 'G' && bytes[3] == '1');
    Event d; assert(Decode(bytes, Bytes, d));
    assert(d.stream == e.stream && d.sequence == 3 && d.kind == Kind::Enter && d.role == Role::ClientPlayer && d.cls == 3 &&
           d.generation == 2 && d.leaf == e.leaf && d.parent == e.parent && d.hostMs == 123456 && !d.late);
    {Event late = e; late.late = true; uint8_t b[Bytes]; assert(Encode(late, b, sizeof(b)) == Bytes && b[36] == 1 && Decode(b, Bytes, d) && d.late); b[36] = 2; assert(!Decode(b, Bytes, d));}
    // Framing: exact size, version, reserved tail, magic.
    assert(!Decode(bytes, Bytes - 1, d) && !Decode(bytes, Bytes + 1, d));
    bytes[4] = 2; assert(!Decode(bytes, Bytes, d)); bytes[4] = 1;
    bytes[37] = 1; assert(!Decode(bytes, Bytes, d)); bytes[37] = 0;
    bytes[1] ^= 1; assert(!Decode(bytes, Bytes, d)); bytes[1] ^= 1;
    assert(Decode(bytes, Bytes, d));
    // Only S/SP/SE, a real kind and role, a real volume, a stream and a sequence.
    Event bad = e; bad.cls = 2; assert(!Valid(bad) && !Encode(bad, bytes, sizeof(bytes)));
    bad = e; bad.cls = 5; assert(!Valid(bad));
    {Event se = e; se.cls = 6; uint8_t b[Bytes]; Event back;
     assert(Valid(se) && Encode(se, b, sizeof(b)) == Bytes && Decode(b, Bytes, back) && back.cls == 6);}
    bad = e; bad.kind = Kind(3); assert(!Valid(bad));
    bad = e; bad.role = Role(2); assert(!Valid(bad));
    bad = e; bad.leaf = 0; assert(!Valid(bad));
    bad = e; bad.stream = 0; assert(!Valid(bad));
    bad = e; bad.sequence = 0; assert(!Valid(bad));
    assert(!Encode(e, bytes, Bytes - 1));

    // Receiver: strictly increasing per stream; a gap is counted; a new stream restarts.
    Receiver r; uint32_t gap = 0;
    Event x = e; x.sequence = 1;
    assert(r.Admit(x, gap) == Receiver::Verdict::Accept && !gap);
    assert(r.Admit(x, gap) == Receiver::Verdict::Duplicate);
    x.sequence = 2; assert(r.Admit(x, gap) == Receiver::Verdict::Accept && !gap);
    x.sequence = 5; assert(r.Admit(x, gap) == Receiver::Verdict::Accept && gap == 2);
    x.sequence = 4; assert(r.Admit(x, gap) == Receiver::Verdict::Duplicate);
    x.stream = 7; x.sequence = 1; assert(r.Admit(x, gap) == Receiver::Verdict::NewStream && !gap);
    x.sequence = 2; assert(r.Admit(x, gap) == Receiver::Verdict::Accept);
    std::printf("trigger_wire: ok\n");
    return 0;
}
