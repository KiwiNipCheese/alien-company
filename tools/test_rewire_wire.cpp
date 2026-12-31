#include "net/rewire_wire.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace aimp::rewire_wire;

static Message Request() {
    Message m; m.kind = Kind::Request; m.on = 0; m.stream = 0x1122334455667789ull; m.sequence = 4; m.generation = 2; m.id = 7; m.ms = 99;
    m.system = {0xA34CE758, 0x1234ABCD}; m.location = {0x7A31DF10, 0x1234ABCD}; m.cost = 2;
    return m;
}

int main() {
    uint8_t bytes[Bytes]{};
    // Request round trip.
    const auto q = Request();
    assert(Encode(q, bytes, sizeof(bytes)) == Bytes);
    assert(Get(bytes, 4) == Magic && bytes[4] == Version);
    Message out;
    assert(Decode(bytes, Bytes, out));
    assert(out.kind == Kind::Request && out.on == 0 && out.stream == q.stream && out.sequence == 4 && out.generation == 2 && out.id == 7 &&
           out.ms == 99 && out.system == q.system && out.location == q.location && out.cost == 2 && out.budget == -1 && out.verdict == Verdict::None);
    { auto left = Request(); left.budget = 3; uint8_t b[Bytes]; Message back; assert(Encode(left, b, sizeof(b)) == Bytes && Decode(b, Bytes, back) && back.budget == 3); }     // the box's power left goes along
    // Truncated, wrong magic/version, a reserved byte set.
    assert(!Decode(bytes, Bytes - 1, out));
    uint8_t bad[Bytes]; std::memcpy(bad, bytes, Bytes); bad[4] = 2; assert(!Decode(bad, Bytes, out));
    std::memcpy(bad, bytes, Bytes); bad[0] ^= 1; assert(!Decode(bad, Bytes, out));
    std::memcpy(bad, bytes, Bytes); bad[60] = 1; assert(!Decode(bad, Bytes, out));
    std::memcpy(bad, bytes, Bytes); bad[5] = 9; assert(!Decode(bad, Bytes, out));
    // Invalid messages never encode: no system, a half location key, a state other than 0/1, a request with a verdict,
    // no id/stream/sequence, an out-of-range cost.
    auto m = Request(); m.system = {}; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.location = {0, 5}; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.location = {}; assert(Encode(m, bytes, sizeof(bytes)) == Bytes && Decode(bytes, Bytes, out) && out.location.Empty());
    m = Request(); m.on = 2; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.verdict = Verdict::Applied; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.id = 0; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.stream = 0; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.sequence = 0; assert(!Encode(m, bytes, sizeof(bytes)));
    m = Request(); m.cost = -2; assert(!Encode(m, bytes, sizeof(bytes)));
    assert(!Encode(Request(), bytes, Bytes - 1));
    // Answer needs a verdict; Toggle must not carry one.
    Message a = Request(); a.kind = Kind::Answer; assert(!Encode(a, bytes, sizeof(bytes)));
    a.verdict = Verdict::OverBudget; a.budget = 1;
    assert(Encode(a, bytes, sizeof(bytes)) == Bytes && Decode(bytes, Bytes, out) && out.kind == Kind::Answer && out.verdict == Verdict::OverBudget && out.budget == 1);
    a.verdict = Verdict::Count; assert(!Encode(a, bytes, sizeof(bytes)));
    Message t = Request(); t.kind = Kind::Toggle; t.on = 1;
    assert(Encode(t, bytes, sizeof(bytes)) == Bytes && Decode(bytes, Bytes, out) && out.kind == Kind::Toggle && out.on == 1);
    t.verdict = Verdict::Applied; assert(!Encode(t, bytes, sizeof(bytes)));

    // Receiver: in order, duplicates, gaps, a new stream.
    Receiver r; uint32_t gap = 0; Message s = Request(); s.sequence = 1;
    assert(r.Admit(s, gap) == Receiver::Verdict::Accept && !gap);
    assert(r.Admit(s, gap) == Receiver::Verdict::Duplicate);
    s.sequence = 4; assert(r.Admit(s, gap) == Receiver::Verdict::Accept && gap == 2);
    s.stream = 77; s.sequence = 1; assert(r.Admit(s, gap) == Receiver::Verdict::NewStream);

    // The host's decision.
    DecideIn in; in.resolved = true; in.locationOk = true; in.current = true; in.requested = false; in.cost = 2;
    assert(Decide(in) == Verdict::Applied);                          // power off: never a budget question
    in.reservoir = 0; assert(Decide(in) == Verdict::Applied);
    in.requested = true; assert(Decide(in) == Verdict::AlreadyThere); // the host's byte is there already
    in.current = false; in.reservoir = -1; assert(Decide(in) == Verdict::Applied);   // reservoir unknown: the friend's UI decided
    in.reservoir = 1; assert(Decide(in) == Verdict::OverBudget);
    in.ledger = 1; assert(FreePower(in) == 2 && Decide(in) == Verdict::Applied);    // the friend's earlier power off freed it
    in.ledger = -1; in.reservoir = 3; assert(Decide(in) == Verdict::Applied);
    in.reservoir = 2; assert(Decide(in) == Verdict::OverBudget);
    // What the friend's open box has left goes before the host's own number, which is that of the last box the host had open: the host freed 2 and left, the friend may spend them.
    in.reservoir = 0; in.ledger = 0; in.asked = 2; assert(FreePower(in) == 2 && Decide(in) == Verdict::Applied);
    in.reservoir = 9; in.asked = 1; assert(FreePower(in) == 1 && Decide(in) == Verdict::OverBudget);
    in.reservoir = -1; assert(Decide(in) == Verdict::OverBudget); in.asked = 0; in.cost = 0; assert(Decide(in) == Verdict::Applied); in.cost = 2; in.asked = -1; in.reservoir = 2; in.ledger = -1;
    in.locationOk = false; assert(Decide(in) == Verdict::NotItsLocation);
    in.resolved = false; assert(Decide(in) == Verdict::Unresolved);
    assert(LedgerAfter(0, false, 2) == 2 && LedgerAfter(2, true, 3) == -1 && LedgerAfter(5, true, -1) == 5);
    for (unsigned v = 1; v < unsigned(Verdict::Count); ++v) assert(std::strcmp(VerdictName(Verdict(v)), "none"));

    // Twin lever paths.
    uint32_t ids[8]{}; unsigned count = 0;
    const char* camera = "4AF05BFE.2A690B1C.729B5F5C.A34CE758";
    assert(ParsePath(camera, std::strlen(camera), ids, 8, count) && count == 4 && ids[0] == 0x4AF05BFE && ids[3] == 0xA34CE758);
    assert(ParsePath("4af05bfe/2a690b1c", 17, ids, 8, count) && count == 2 && ids[1] == 0x2A690B1C);
    assert(!ParsePath("4AF05BFE", 8, ids, 8, count));                 // one id: no parent
    assert(!ParsePath("4AF05BFE..A34CE758", 18, ids, 8, count));
    assert(!ParsePath("4AF05BFE.0", 10, ids, 8, count));
    assert(!ParsePath("4AF05BFE.123456789", 18, ids, 8, count));
    assert(!ParsePath("4AF05BFE.XYZ", 12, ids, 8, count));
    assert(!ParsePath(camera, std::strlen(camera), ids, 3, count));   // capacity

    // Pairing when the location's event dispatches first (snapshot: the queue ran location, system on one toggle and
    // system, location on the next). The system event takes the newest held location of its event whose list holds it.
    LocationsSeen<3> seen; SeenLocation hit;
    const Key corridor{0x7A31DF10, 0xD5A03553}, other{0x11111111, 0xD5A03553};
    const uintptr_t corridorState = 0x2B4E11F0, otherState = 0x2B4E0000, camera_ = 0x2B4E12B0;
    auto holds = [&](uintptr_t system) { return [=](const SeenLocation& r) { return r.state == corridorState && system == camera_; }; };
    assert(!seen.Take(4, 1000, 1000, holds(camera_), hit));                         // nothing seen yet
    assert(seen.Add({other, otherState, 4, 990}) && seen.Add({corridor, corridorState, 4, 1000}));
    assert(!seen.Take(3, 1010, 1000, holds(camera_), hit) && seen.count == 2);      // another event (on, not off)
    assert(!seen.Take(4, 1010, 1000, holds(0x1234), hit) && seen.count == 2);       // a system the location does not hold
    assert(seen.Take(4, 1010, 1000, holds(camera_), hit) && hit.location == corridor && hit.ev == 4 && seen.count == 1);
    assert(!seen.Take(4, 1010, 1000, holds(camera_), hit));                         // taken once
    assert(seen.Add({corridor, corridorState, 3, 2000}));
    assert(!seen.Take(3, 3000, 1000, holds(camera_), hit));                         // too old: its toggle is gone
    assert(seen.Expire(3000, 1000) == 2 && seen.count == 0);                         // both rows expire (unpaired)
    assert(seen.Add({corridor, corridorState, 3, 1}) && seen.Add({corridor, corridorState, 3, 2}) && seen.Add({corridor, corridorState, 3, 3}));
    assert(!seen.Add({corridor, corridorState, 3, 4}));                              // full: the caller counts an overflow
    assert(seen.Take(3, 5, 1000, holds(camera_), hit) && hit.at == 3 && seen.count == 2);   // the newest first
    assert(seen.Expire(0xFFFFFFF0u, 1000) == 2);                                     // tick wrap: old rows still expire
    seen.Add({corridor, corridorState, 4, 0xFFFFFFF0u});
    assert(seen.Take(4, 0x10, 1000, holds(camera_), hit));                           // ... and fresh ones pair across it
    std::puts("rewire_wire: ok");
    return 0;
}
