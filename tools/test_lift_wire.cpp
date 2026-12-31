#include "net/lift_wire.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace aimp::lift_wire;

static Message Ride() {
    Message m; m.kind = Kind::Ride; m.lift = 0; m.from = 0; m.to = 1; m.riders = RiderHost | RiderClient;
    m.stream = 0x1122334455667789ull; m.sequence = 7; m.generation = 3; m.id = 2; m.ms = 1234;
    m.delta[0] = 0.0208f; m.delta[1] = 12.9981f; m.delta[2] = -1.709f;
    m.copyRoot[0] = -4.85f; m.copyRoot[1] = 12.73f; m.copyRoot[2] = 13.88f;
    return m;
}

int main() {
    uint8_t bytes[Bytes]{};
    // Ride round trip.
    const auto ride = Ride();
    assert(Encode(ride, bytes, sizeof(bytes), 2) == Bytes);
    assert(Get(bytes, 4) == Magic && bytes[4] == Version);
    Message out;
    assert(Decode(bytes, Bytes, out, 2));
    assert(out.kind == Kind::Ride && out.lift == 0 && out.from == 0 && out.to == 1 && out.riders == 3 && out.stream == ride.stream &&
           out.sequence == 7 && out.generation == 3 && out.id == 2 && out.ms == 1234);
    for (unsigned i = 0; i < 3; ++i) assert(out.delta[i] == ride.delta[i] && out.copyRoot[i] == ride.copyRoot[i]);
    // Truncated, wrong magic/version, trailing reserved word, unknown lift (the receiver's catalog).
    assert(!Decode(bytes, Bytes - 1, out, 2));
    assert(!Decode(bytes, Bytes, out, 0));
    uint8_t bad[Bytes]; std::memcpy(bad, bytes, Bytes); bad[4] = 2; assert(!Decode(bad, Bytes, out, 2));
    std::memcpy(bad, bytes, Bytes); bad[0] ^= 1; assert(!Decode(bad, Bytes, out, 2));
    std::memcpy(bad, bytes, Bytes); bad[61] = 1; assert(!Decode(bad, Bytes, out, 2));
    // A ride must go to the other car, move between 1 m and MaxRideM (above the longest one, 104 m), and carry finite values.
    auto m = Ride(); m.to = 0; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.delta[1] = 0.2f; m.delta[0] = m.delta[2] = 0; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.delta[1] = MaxRideM + 1.f; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.delta[0] = NAN; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.riders = 4; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.id = 0; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.sequence = 0; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.stream = 0; assert(!Encode(m, bytes, sizeof(bytes), 2));
    m = Ride(); m.lift = 2; assert(!Encode(m, bytes, sizeof(bytes), 2));
    assert(!Encode(Ride(), bytes, Bytes - 1, 2));

    // Request and Answer.
    Message q; q.kind = Kind::Request; q.lift = 1; q.from = 1; q.button = Button::CallBack; q.stream = 5; q.sequence = 1; q.id = 9;
    assert(Encode(q, bytes, sizeof(bytes), 2) == Bytes && Decode(bytes, Bytes, out, 2));
    assert(out.kind == Kind::Request && out.lift == 1 && out.from == 1 && out.button == Button::CallBack && out.id == 9);
    q.button = Button(3); assert(!Encode(q, bytes, sizeof(bytes), 2));
    q.button = Button::Panel; q.id = 0; assert(!Encode(q, bytes, sizeof(bytes), 2));
    Message a; a.kind = Kind::Answer; a.stream = 6; a.sequence = 1; a.id = 9; a.verdict = Verdict::Busy;
    assert(Encode(a, bytes, sizeof(bytes), 2) == Bytes && Decode(bytes, Bytes, out, 2) && out.verdict == Verdict::Busy && out.id == 9);
    a.verdict = Verdict::None; assert(!Encode(a, bytes, sizeof(bytes), 2));
    a.verdict = Verdict::Count; assert(!Encode(a, bytes, sizeof(bytes), 2));
    std::memcpy(bad, bytes, Bytes); bad[5] = 9; assert(!Decode(bad, Bytes, out, 2));   // unknown kind
    for (unsigned v = 1; v < unsigned(Verdict::Count); ++v) assert(std::strcmp(VerdictName(Verdict(v)), "none"));

    // Receiver: one stream, increasing sequence, gaps counted, a new stream restarts.
    Receiver r; uint32_t gap = 0; auto e = Ride();
    e.sequence = 1; assert(r.Admit(e, gap) == Receiver::Verdict::Accept && !gap);
    assert(r.Admit(e, gap) == Receiver::Verdict::Duplicate);
    e.sequence = 4; assert(r.Admit(e, gap) == Receiver::Verdict::Accept && gap == 2);
    e.sequence = 3; assert(r.Admit(e, gap) == Receiver::Verdict::Duplicate);
    e.stream = 77; e.sequence = 1; assert(r.Admit(e, gap) == Receiver::Verdict::NewStream && !gap);
    std::printf("lift_wire: ok\n");
    return 0;
}
