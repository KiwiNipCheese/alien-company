#include "net/hearing_wire.h"
#include <cassert>
#include <cstdio>

using namespace aimp::hearing_wire;

int main() {
    Stimulus s; s.stream = 0x1234567811223344ull; s.sequence = 7; s.producer = Producer::TrackerBlip; s.type = 0;
    s.flags[0] = 1; s.flags[6] = 1; s.strength = 0.1f; s.ageMs = 35;
    uint8_t bytes[Bytes + 4]{};
    assert(Encode(s, bytes, sizeof(bytes)) == Bytes);
    Stimulus d; assert(Decode(bytes, Bytes, d));
    assert(d.stream == s.stream && d.sequence == 7 && d.producer == Producer::TrackerBlip && d.type == 0 && d.strength == 0.1f && d.ageMs == 35);
    assert(d.flags[0] == 1 && d.flags[6] == 1 && !d.flags[1]);
    // Framing: exact size, magic, version, reserved bytes.
    assert(!Decode(bytes, Bytes - 1, d) && !Decode(bytes, Bytes + 1, d));
    bytes[4] = 2; assert(!Decode(bytes, Bytes, d)); bytes[4] = 1;
    bytes[7] = 1; assert(!Decode(bytes, Bytes, d)); bytes[7] = 0;
    bytes[36] = 1; assert(!Decode(bytes, Bytes, d)); bytes[36] = 0;
    bytes[0] ^= 1; assert(!Decode(bytes, Bytes, d)); bytes[0] ^= 1;
    assert(Decode(bytes, Bytes, d));
    // Only movement noise (type 0) of the two tracker producers, bounded strength, boolean flags, fresh.
    Stimulus bad = s; bad.type = 1; assert(!Valid(bad) && !Encode(bad, bytes, sizeof(bytes)));
    bad = s; bad.producer = Producer::Count; assert(!Valid(bad));
    bad = s; bad.strength = 0; assert(!Valid(bad));
    bad = s; bad.strength = 5; assert(!Valid(bad));
    bad = s; bad.strength = std::nanf(""); assert(!Valid(bad));
    bad = s; bad.flags[2] = 2; assert(!Valid(bad));
    bad = s; bad.ageMs = MaxAgeMs + 1; assert(!Valid(bad));
    bad = s; bad.stream = 0; assert(!Valid(bad));
    bad = s; bad.sequence = 0; assert(!Valid(bad));
    bad = s; bad.producer = Producer::NoiseTracking; assert(Valid(bad));
    // Receiver: increasing sequence per stream, a new stream restarts, a burst then 10/s.
    Receiver r; Stimulus a = s; a.sequence = 1;
    assert(r.Admit(a, 1000) == Receiver::Verdict::Accept);
    assert(r.Admit(a, 1001) == Receiver::Verdict::Duplicate);
    a.sequence = 3; assert(r.Admit(a, 1002) == Receiver::Verdict::Accept);
    a.sequence = 2; assert(r.Admit(a, 1003) == Receiver::Verdict::Duplicate);
    Stimulus other = s; other.stream = 99; other.sequence = 1;
    assert(r.Admit(other, 1004) == Receiver::Verdict::Accept);            // a relaunched client's new stream
    unsigned accepted = 1;
    for (uint32_t i = 2; i < 30; ++i) { other.sequence = i; if (r.Admit(other, 1004) == Receiver::Verdict::Accept) ++accepted; }
    assert(accepted == Receiver::Burst);                                  // same instant: the burst only
    other.sequence = 40; assert(r.Admit(other, 1004 + 3 * Receiver::RefillMs) == Receiver::Verdict::Accept);
    other.sequence = 41; assert(r.Admit(other, 1004 + 3 * Receiver::RefillMs) == Receiver::Verdict::Accept);
    other.sequence = 42; assert(r.Admit(other, 1004 + 3 * Receiver::RefillMs) == Receiver::Verdict::Accept);
    other.sequence = 43; assert(r.Admit(other, 1004 + 3 * Receiver::RefillMs) == Receiver::Verdict::RateLimited);
    other.sequence = 43; assert(r.Admit(other, 1004 + 4 * Receiver::RefillMs) == Receiver::Verdict::Duplicate);  // never retried
    std::puts("hearing_wire: ok");
    return 0;
}
