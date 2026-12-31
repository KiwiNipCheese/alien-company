#include "net/npc_tension_wire.h"
#include <cassert>
#include <cstdio>
#include <limits>

using namespace aimp::npc_tension_wire;

int main() {
    State s; s.stream = 0x1122334455667788ull; s.sequence = 7; s.sourceMs = 0xFFFFFF00u; s.awarenessCopy = 0.75f; s.count = 3;
    s.entries[0] = {0xA1B2C3D4, 0x01020304, Role::ClientPlayer, 2, 6, Role::ClientPlayer};
    s.entries[1] = {5, 6, Role::HostPlayer, 1, 2, Role::HostPlayer};
    s.entries[2] = {7, 8, Role::None, NoValue, NoValue, Role::None};
    uint8_t bytes[MaxBytes + 4]{};
    const unsigned n = Encode(s, bytes, sizeof(bytes));
    assert(n == Size(3) && n == HeaderBytes + 3 * EntryBytes);
    State d; assert(Decode(bytes, n, d));
    assert(d.stream == s.stream && d.sequence == 7 && d.sourceMs == s.sourceMs && d.awarenessCopy == 0.75f && d.count == 3);
    assert(d.entries[0].leaf == 0xA1B2C3D4 && d.entries[0].parent == 0x01020304 && d.entries[0].selected == Role::ClientPlayer);
    assert(d.entries[0].alert == 2 && d.entries[0].directorState == 6 && d.entries[0].directorTarget == Role::ClientPlayer);
    assert(d.entries[2].alert == NoValue && d.entries[2].directorState == NoValue);
    // Framing: exact size for the count, magic, version, reserved bytes.
    assert(!Decode(bytes, n - 1, d) && !Decode(bytes, n + 1, d));
    bytes[4] = Version + 1; assert(!Decode(bytes, n, d)); bytes[4] = Version;
    bytes[6] = 1; assert(!Decode(bytes, n, d)); bytes[6] = 0;
    bytes[29] = 1; assert(!Decode(bytes, n, d)); bytes[29] = 0;
    bytes[0] ^= 1; assert(!Decode(bytes, n, d)); bytes[0] ^= 1;
    bytes[5] = MaxEntries + 1; assert(!Decode(bytes, n, d)); bytes[5] = 3;
    bytes[HeaderBytes + 8] = 4; assert(!Decode(bytes, n, d)); bytes[HeaderBytes + 8] = 2;    // role out of range
    bytes[HeaderBytes + 9] = 4; assert(!Decode(bytes, n, d)); bytes[HeaderBytes + 9] = 2;    // alertness 0..3
    bytes[HeaderBytes + 10] = 7; assert(!Decode(bytes, n, d)); bytes[HeaderBytes + 10] = 6;  // director state 0..6
    bytes[HeaderBytes + 12] = 7; assert(!Decode(bytes, n, d)); bytes[HeaderBytes + 12] = NoValue;  // peak 0..6 or unknown
    bytes[HeaderBytes + 13] = 1; assert(!Decode(bytes, n, d)); bytes[HeaderBytes + 13] = 0;  // reserved
    bytes[HeaderBytes + 19] = 0xFF; assert(!Decode(bytes, n, d)); bytes[HeaderBytes + 19] = 0;   // awareness NaN / negative
    assert(Decode(bytes, n, d));
    // Version 2: the director peak and the Alien's two awareness values travel per entry.
    {
        State v = s; v.entries[0].directorPeak = 6; v.entries[1].awareSelected = 1.25f; v.entries[1].awareCopy = 0.5f;
        const unsigned m = Encode(v, bytes, sizeof(bytes)); State w;
        assert(m == n && Decode(bytes, m, w));
        assert(w.entries[0].directorPeak == 6 && w.entries[1].awareSelected == 1.25f && w.entries[1].awareCopy == 0.5f);
        assert(w.entries[2].directorPeak == NoValue && w.entries[2].awareSelected == 0 && w.entries[2].awareCopy == 0);
        State bad2 = v; bad2.entries[1].awareCopy = -1; assert(!Valid(bad2));
        bad2 = v; bad2.entries[1].awareSelected = std::numeric_limits<float>::infinity(); assert(!Valid(bad2));
        bytes[4] = 1; assert(!Decode(bytes, m, w)); bytes[4] = Version;    // a version-1 sender is not read
        Encode(s, bytes, sizeof(bytes));
    }
    // An empty snapshot is a snapshot (nobody is hunting anyone).
    State e; e.stream = 1; e.sequence = 1; assert(Encode(e, bytes, sizeof(bytes)) == HeaderBytes && Decode(bytes, HeaderBytes, d) && d.count == 0);
    // Validity: identity, awareness range, duplicate pairs.
    State bad = s; bad.stream = 0; assert(!Valid(bad));
    bad = s; bad.sequence = 0; assert(!Valid(bad));
    bad = s; bad.awarenessCopy = -0.1f; assert(!Valid(bad));
    bad = s; bad.awarenessCopy = std::numeric_limits<float>::quiet_NaN(); assert(!Valid(bad));
    bad = s; bad.awarenessCopy = MaxAwareness * 2; assert(!Valid(bad));
    bad = s; bad.entries[1].leaf = 0; assert(!Valid(bad));
    bad = s; bad.entries[2].leaf = 5; bad.entries[2].parent = 6; assert(!Valid(bad));
    assert(Encode(s, bytes, Size(3) - 1) == 0);
    // Receiver: newest sequence of a stream; a new stream restarts.
    Receiver r; State a = s; a.sequence = 10;
    assert(r.Admit(a)); assert(!r.Admit(a));
    a.sequence = 9; assert(!r.Admit(a));
    a.sequence = 11; assert(r.Admit(a));
    a.stream = 99; a.sequence = 1; assert(r.Admit(a));
    a.stream = 100; a.sequence = 0xFFFFFFF0u; assert(r.Admit(a)); a.sequence = 2; assert(r.Admit(a));   // wraps
    a.sequence = 0xFFFFFFF8u; assert(!r.Admit(a));
    // Freshness.
    assert(!Fresh(false, 0, 0) && Fresh(true, 1000, 1000 + StaleMs - 1) && !Fresh(true, 1000, 1000 + StaleMs));
    assert(Fresh(true, 0xFFFFFF00u, 0x10));
    // Answers: the host's copy is the friend's own player, the host's player is the friend's copy of it.
    assert(SelectAnswer(true, Find(s, 0xA1B2C3D4, 0x01020304)) == Answer::LocalPlayer);
    assert(SelectAnswer(true, Find(s, 5, 6)) == Answer::HostCopy);
    assert(SelectAnswer(true, Find(s, 7, 8)) == Answer::Nobody);
    assert(SelectAnswer(true, Find(s, 9, 9)) == Answer::Native);       // a pair the host does not simulate
    assert(SelectAnswer(false, Find(s, 5, 6)) == Answer::Native);      // stale: native
    Entry npc{1, 2, Role::Npc}; assert(SelectAnswer(true, &npc) == Answer::Nobody);
    // The Alien branch: the host Alien's awareness of the friend.
    {
        Entry alien{20, 21, Role::ClientPlayer}; alien.awareSelected = 1.2f; alien.awareCopy = 1.2f;
        auto a = AlienAwarenessAnswer(true, &alien); assert(a.answer && a.record && a.value == 1.2f);
        alien.selected = Role::HostPlayer; alien.awareSelected = 0.9f; alien.awareCopy = 0.3f;
        a = AlienAwarenessAnswer(true, &alien); assert(a.answer && a.record && a.value == 0.3f);   // hunts the host: its view of the friend
        alien.selected = Role::Npc; a = AlienAwarenessAnswer(true, &alien); assert(a.answer && a.record && a.value == 0.9f);
        alien.selected = Role::None; a = AlienAwarenessAnswer(true, &alien); assert(a.answer && !a.record && a.value == 0);
        a = AlienAwarenessAnswer(false, &alien); assert(!a.answer);
        a = AlienAwarenessAnswer(true, nullptr); assert(!a.answer);
    }
    // Awareness monitors: director entry reads of a replica.
    {
        Entry e{30, 31, Role::None, 2, 5, Role::ClientPlayer}; e.directorPeak = 6; uint32_t v = 99;
        assert(MonitorState(true, &e, v) && v == 5 && MonitorPeak(true, &e, v) && v == 6);
        assert(MonitorTarget(true, &e) == Answer::LocalPlayer);
        e.directorTarget = Role::HostPlayer; assert(MonitorTarget(true, &e) == Answer::HostCopy);
        e.directorTarget = Role::None; assert(MonitorTarget(true, &e) == Answer::Nobody);
        e.directorTarget = Role::Npc; assert(MonitorTarget(true, &e) == Answer::NativeNpc);
        assert(MonitorTarget(false, &e) == Answer::Native && MonitorTarget(true, nullptr) == Answer::Native);
        v = 99; assert(!MonitorState(false, &e, v) && v == 99);
        e.directorState = NoValue; e.directorPeak = NoValue; assert(!MonitorState(true, &e, v) && !MonitorPeak(true, &e, v) && v == 99);
        // The re-evaluation latch: a change in what the monitors read changes the signature; stale is 0.
        State m = s; const uint32_t h0 = MonitorSignature(true, m); assert(h0 && MonitorSignature(false, m) == 0);
        m.entries[0].directorState = 4; assert(MonitorSignature(true, m) != h0);
        m = s; m.entries[1].directorTarget = Role::ClientPlayer; assert(MonitorSignature(true, m) != h0);
        m = s; m.entries[2].directorPeak = 3; assert(MonitorSignature(true, m) != h0);
        m = s; m.entries[0].alert = 0; m.entries[0].awareSelected = 2.0f; assert(MonitorSignature(true, m) == h0);   // not read by monitors
        State empty; assert(MonitorSignature(true, empty) != 0);
    }
    std::puts("npc_tension_wire: ok");
    return 0;
}
