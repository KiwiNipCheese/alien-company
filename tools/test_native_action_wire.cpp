#include "net/native_action_wire.h"
#include <cassert>
#include <cstdio>

using namespace aimp::native_action_wire;

static aimp::AlienActivityDescriptor Descriptor() {
    aimp::AlienActivityDescriptor d; d.captured = true;
    d.references[0].count = 3; d.references[0].ids[0] = 1257266174u; d.references[0].ids[1] = 0x11; d.references[0].ids[2] = 0x22;
    d.references[2].count = 2; d.references[2].ids[0] = 1257266174u; d.references[2].ids[1] = 0x33;
    d.scalar20 = 1.5f; d.keys[0] = 0xDEADBEEF; d.keys[4] = 7; d.scalars38[5] = -2.25f; d.mask = 0x30; d.flags = 0x21; d.extra = 0;
    return d;
}

int main() {
    Event b; b.stream = 0x0102030405060708ull; b.sequence = 3; b.type = Type::Begin; b.revision = 17; b.sourceMs = 0xFFFFFFF0u;
    b.leaf = 0xAABBCCDD; b.parent = 0x11223344; b.root[0] = -23.1f; b.root[1] = 12.75f; b.root[2] = -40.4f; b.yaw = 1.25f;
    b.hiddenBody = true; b.hiddenMode = false; b.descriptor = Descriptor();
    uint8_t bytes[MaxBytes + 8]{};
    const unsigned n = Encode(b, bytes, sizeof(bytes));
    assert(n == HeaderBytes + 64 + 4 * 5);
    Event d; assert(Decode(bytes, n, d));
    assert(d.type == Type::Begin && d.revision == 17 && d.sourceMs == b.sourceMs && d.leaf == b.leaf && d.parent == b.parent);
    assert(d.root[1] == 12.75f && d.yaw == 1.25f && d.hiddenBody && !d.hiddenMode && d.stream == b.stream && d.sequence == 3);
    assert(aimp::AlienActivityDescriptorSame(d.descriptor, b.descriptor));
    // Framing: exact size, version, reserved byte, extension length.
    assert(!Decode(bytes, n - 1, d) && !Decode(bytes, n + 1, d));
    bytes[4] = 2; assert(!Decode(bytes, n, d)); bytes[4] = 1;
    bytes[7] = 1; assert(!Decode(bytes, n, d)); bytes[7] = 0;
    bytes[6] = 4; assert(!Decode(bytes, n, d)); bytes[6] = 1;
    bytes[52] ^= 4; assert(!Decode(bytes, n, d)); bytes[52] ^= 4;
    assert(Decode(bytes, n, d));
    // A Begin needs a valid descriptor (authored root id, no 1-element path) and root.
    Event bad = b; bad.descriptor.references[0].ids[0] = 5; assert(!Valid(bad) && !Encode(bad, bytes, sizeof(bytes)));
    bad = b; bad.descriptor.references[1].count = 1; bad.descriptor.references[1].ids[0] = 1257266174u; assert(!Valid(bad));
    bad = b; bad.root[0] = std::nanf(""); assert(!Valid(bad));
    bad = b; bad.revision = 0; assert(!Valid(bad));
    bad = b; bad.leaf = 0; assert(!Valid(bad));
    // End: header only, no descriptor.
    Event e; e.stream = 9; e.sequence = 4; e.type = Type::End; e.revision = 17; e.sourceMs = 5; e.leaf = 1; e.parent = 2;
    const unsigned m = Encode(e, bytes, sizeof(bytes));
    assert(m == HeaderBytes && Decode(bytes, m, d) && d.type == Type::End && d.revision == 17 && !d.descriptor.captured);
    bad = e; bad.descriptor = Descriptor(); assert(!Valid(bad));
    // Timing: wait before the presented time, start within LateMs, late after.
    assert(BeginTiming(1000, 999) == Start::Wait);
    assert(BeginTiming(1000, 1000) == Start::Now);
    assert(BeginTiming(1000, 1000 + LateMs) == Start::Now);
    assert(BeginTiming(1000, 1001 + LateMs) == Start::Late);
    assert(BeginTiming(0xFFFFFFF0u, 0x10) == Start::Now);   // wraps
    assert(!EndOverdue(1000, 999) && EndOverdue(1000, 1000 + CancelMs));
    std::puts("native_action_wire: ok");
    return 0;
}
