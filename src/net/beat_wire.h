#pragma once
#include <cstdint>
#include <cstring>
#include "net/trigger_wire.h"

// BTR1: story beats that no volume starts (game/beat_relay.h, beat_catalog.h), reliable.
//   Hello    host -> client  this host decides the catalog's beats; `sequence` is its newest one. Until the client has
//                            heard it, its own script keeps its native outputs (a host without the relay).
//   Beat     host -> client  catalog output (leaf, parent, key) fired on the host; the client fires the same output on its
//                            own entity once. sequence 1, 2, ... per stream; `first` is the first one this peer is sent, so a
//                            join from a fresh image starts after the beats the image already holds.
//   Ack      client -> host  the newest sequence received in order (`sequence`) of `stream`.
//   Request  client -> host  the friend's own device outcome (`id` per client stream), refused locally; `sequence`: the newest
//                            beat its world held then (0: none, or a client that does not say).
//   Verdict  host -> client  the answer to `id` of the client's stream.
//   Spent    host -> client  the device of this output was used already, by either player, before this peer came (once per
//                            admission, after its first Ack). Nothing fires: the image holds what the use did.
namespace aimp::beat_wire {
constexpr uint32_t Magic = 0x31525442;   // "BTR1"
constexpr unsigned Bytes = 56;
enum class Kind : uint8_t { Hello = 1, Beat = 2, Ack = 3, Request = 4, Verdict = 5, Spent = 6 };
// Whose doing the beat is: the host's player, the client's player, or nobody's (an NPC's answer).
enum class Actor : uint8_t { Host = 0, Client = 1, None = 2 };
enum class Verdict : uint8_t { None = 0, Applied = 1, Spent = 2, Unresolved = 3, NotInCatalog = 4, Count = 5 };
// CatchUp: fired before this peer was admitted. Consume: that peer's own script ran since the same load, so one native
// firing of its own (before admission) stands for it.
enum Flag : uint8_t { CatchUp = 1, Consume = 2 };

struct Message {
    Kind kind = Kind::Hello;
    Actor actor = Actor::None;
    uint8_t flags = 0;
    Verdict verdict = Verdict::None;
    uint64_t stream = 0;
    uint32_t sequence = 0, first = 0, id = 0;
    uint32_t leaf = 0, parent = 0, key = 0;
    uint32_t subjectLeaf = 0, subjectParent = 0;   // the NPC whose callback it was (script pair), or 0
    uint32_t generation = 0, ms = 0;               // sender's load and clock (diagnostic)
};

using trigger_wire::Get;
using trigger_wire::Put;

inline bool Valid(const Message& m) {
    if (!m.stream || uint8_t(m.actor) > 2 || m.flags > 3 || uint8_t(m.verdict) >= uint8_t(Verdict::Count)) return false;
    const bool output = m.leaf && m.parent && m.key;
    if ((m.subjectLeaf != 0) != (m.subjectParent != 0)) return false;
    switch (m.kind) {
    case Kind::Hello: case Kind::Ack: return true;
    case Kind::Beat: return output && m.sequence && m.first && m.sequence >= m.first;
    case Kind::Request: return output && m.id;
    case Kind::Spent: return output;
    case Kind::Verdict: return m.id && m.verdict != Verdict::None;
    default: return false;
    }
}
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = uint8_t(m.kind); out[5] = uint8_t(m.actor); out[6] = m.flags; out[7] = uint8_t(m.verdict);
    Put(out + 8, m.stream, 8);
    const uint32_t words[10] = {m.sequence, m.first, m.id, m.leaf, m.parent, m.key, m.subjectLeaf, m.subjectParent, m.generation, m.ms};
    for (unsigned i = 0; i < 10; ++i) Put(out + 16 + 4 * i, words[i], 4);
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic) return false;
    Message m; m.kind = Kind(in[4]); m.actor = Actor(in[5]); m.flags = in[6]; m.verdict = Verdict(in[7]);
    m.stream = Get(in + 8, 8);
    uint32_t* const words[10] = {&m.sequence, &m.first, &m.id, &m.leaf, &m.parent, &m.key, &m.subjectLeaf, &m.subjectParent, &m.generation, &m.ms};
    for (unsigned i = 0; i < 10; ++i) *words[i] = uint32_t(Get(in + 16 + 4 * i, 4));
    if (!Valid(m)) return false;
    out = m; return true;
}
}  // namespace aimp::beat_wire