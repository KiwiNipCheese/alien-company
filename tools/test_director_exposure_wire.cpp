#include "net/director_exposure_wire.h"
#include "game/alien_director_policy.h"
#include <cassert>
#include <cstdio>

using namespace aimp::director_exposure_wire;
namespace policy = aimp::alien_director;

int main() {
    Report s; s.stream = 0x1234567811223344ull; s.sequence = 7; s.pair[0] = 0x1C3460B3; s.pair[1] = 0x26685B31;
    s.flags = InRange | OnScreen | RaysClear | Seen; s.k = 0.25f; s.ageMs = 35; s.seenFrames = 4;
    uint8_t bytes[Bytes + 4]{};
    assert(Encode(s, bytes, sizeof(bytes)) == Bytes);
    Report d; assert(Decode(bytes, Bytes, d));
    assert(d.stream == s.stream && d.sequence == 7 && d.pair[0] == s.pair[0] && d.pair[1] == s.pair[1] && d.flags == s.flags &&
           d.k == 0.25f && d.ageMs == 35 && d.seenFrames == 4);
    // Framing: exact size, magic, version (the gate an older/newer peer meets), reserved bytes.
    assert(!Decode(bytes, Bytes - 1, d) && !Decode(bytes, Bytes + 1, d));
    bytes[4] = 2; assert(!Decode(bytes, Bytes, d)); bytes[4] = Version;
    bytes[6] = 1; assert(!Decode(bytes, Bytes, d)); bytes[6] = 0;
    bytes[37] = 1; assert(!Decode(bytes, Bytes, d)); bytes[37] = 0;
    bytes[0] ^= 1; assert(!Decode(bytes, Bytes, d)); bytes[0] ^= 1;
    bytes[5] = 0x10; assert(!Decode(bytes, Bytes, d)); bytes[5] = s.flags;
    assert(Decode(bytes, Bytes, d));
    // Retail order of the flags, bounded k, fresh, identity.
    Report bad = s; bad.flags = Seen | InRange; assert(!Valid(bad));                 // seen without clear rays
    bad = s; bad.flags = Seen | RaysClear; assert(!Valid(bad));                      // seen out of range
    bad = s; bad.flags = OnScreen; assert(!Valid(bad));                              // on screen out of range
    bad = s; bad.flags = InRange; bad.seenFrames = 1; assert(!Valid(bad));           // seen frames without Seen
    bad = s; bad.k = 1.5f; assert(!Valid(bad) && !Encode(bad, bytes, sizeof(bytes)));
    bad = s; bad.k = -0.1f; assert(!Valid(bad));
    bad = s; bad.k = std::nanf(""); assert(!Valid(bad));
    bad = s; bad.ageMs = MaxAgeMs + 1; assert(!Valid(bad));
    bad = s; bad.stream = 0; assert(!Valid(bad));
    bad = s; bad.sequence = 0; assert(!Valid(bad));
    bad = s; bad.pair[1] = 0; assert(!Valid(bad));
    Report idle = s; idle.flags = 0; idle.k = 1.f; idle.seenFrames = 0; assert(Valid(idle));   // a heartbeat
    Report near = s; near.flags = InRange | OnScreen; near.seenFrames = 0; assert(Valid(near));
    // Receiver: increasing sequence per stream (an older unreliable report is dropped), a new stream restarts, a burst.
    Receiver r; Report a = s; a.sequence = 1;
    assert(r.Admit(a, 1000) == Receiver::Verdict::Accept);
    assert(r.Admit(a, 1001) == Receiver::Verdict::Stale);
    a.sequence = 3; assert(r.Admit(a, 1002) == Receiver::Verdict::Accept);
    a.sequence = 2; assert(r.Admit(a, 1003) == Receiver::Verdict::Stale);
    Report other = s; other.stream = 99; other.sequence = 1;
    assert(r.Admit(other, 1004) == Receiver::Verdict::Accept);
    unsigned accepted = 1;
    for (uint32_t i = 2; i < 40; ++i) { other.sequence = i; if (r.Admit(other, 1004) == Receiver::Verdict::Accept) ++accepted; }
    assert(accepted == Receiver::Burst);
    other.sequence = 50; assert(r.Admit(other, 1004 + Receiver::RefillMs) == Receiver::Verdict::Accept);
    other.sequence = 51; assert(r.Admit(other, 1004 + Receiver::RefillMs) == Receiver::Verdict::RateLimited);
    // Cadence: a change at once, 10 Hz in range, 1 Hz heartbeat out of range.
    assert(Due(true, false, 0) && !Due(false, true, SendMs - 1) && Due(false, true, SendMs));
    assert(!Due(false, false, HeartbeatMs - 1) && Due(false, false, HeartbeatMs));
    // Host windows: live while reports arrive; fresh = probe frame within the lease plus one send interval.
    assert(Live(5000, 2000) && !Live(5001, 2000));
    assert(Fresh(1000, 900, 50, 250) && Fresh(1000, 700, 50, 250) && !Fresh(1000, 650, 51, 250));
    assert(Fresh(1000, 1001, 0, 250) == false);   // a receipt "after" now (tick wrap) is not trusted as fresh
    // Policy: the native add the gauge cannot show, the top-up, the source, an activation.
    const float dt = 0.03f, fill = 2.25f;
    assert(policy::NativeAdded(100.f, 100.f, true, 0.25f, dt, fill) > 0.f);
    assert(policy::NativeAdded(99.97f, 100.f, true, 0.25f, dt, fill) == 0.f);       // stamped last frame
    assert(policy::NativeAdded(100.f, 100.f, false, 0.25f, dt, fill) == 0.f);       // its target out of range
    const float native = policy::NativeAdded(100.f, 100.f, true, 0.5f, dt, fill);
    assert(policy::TopUp(dt, 0.25f, fill, native) > 0.f && policy::TopUp(dt, 0.5f, fill, native) == 0.f && policy::TopUp(dt, 0.75f, fill, native) == 0.f);
    const float more = policy::TopUp(dt, 0.25f, fill, native), full = policy::TopUp(dt, 0.25f, fill, 0.f);
    assert(std::abs((more + native) - full) < 1e-7f);                               // never more than one view per frame
    assert(policy::ExposureSource(true, true) == policy::Source::Reported);
    assert(policy::ExposureSource(true, false) == policy::Source::Approx);          // an older client: no stream
    assert(policy::ExposureSource(false, true) == policy::Source::Approx);          // the host's probe knob off
    assert(policy::Activated(1, 0, 2, 3) && !policy::Activated(0, 0, 2, 3) && !policy::Activated(1, 1, 2, 2) && !policy::Activated(1, 0, 2, 2));
    assert(policy::Activated(1, 0, 255, 0));
    std::puts("director_exposure_wire: ok");
    return 0;
}
