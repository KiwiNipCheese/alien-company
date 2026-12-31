#pragma once
#include "net/alien_activity.h"
#include "net/npc_position_wire.h"
#include <cstdint>
#include <cstring>

// NAC1: a host-authored native action 18 on a generic-path NPC (the Alien's
// vent entry and exit), replayed natively on the client's passive replica
// (npc_native_action.cpp).
//
// The host's vent controller (state machine 62490, transitions 46A90/57EE0)
// calls the complete action-18 transition 2579F0 itself with a 0x58-byte
// descriptor built from the vent entity: no CMD and no request, so nothing of
// it runs on a held replica. The constructor 2568B0 is observed on the host
// (alien_lifecycle_native.cpp); its descriptor travels pointer-free (four
// complete authored paths plus the scalar words, alien_activity.h), and the
// client re-resolves the paths and runs the same 2579F0 when its presentation
// clock reaches the host's capture time.
//
// Begin: revision (per host stream), sourceMs (host GetTickCount(), the clock
// of the NPC samples), the speaker's script pair, root, yaw, the native hidden
// bytes +2D9/+2DA and the descriptor. End: the same revision when the host's 18
// was destroyed or replaced.
namespace aimp::native_action_wire {
constexpr uint32_t Magic = 0x3143414E;   // "NAC1"
constexpr unsigned HeaderBytes = 56;
constexpr unsigned MaxBytes = HeaderBytes + 64 + 4 * 4 * entity_path::Path::Capacity;
enum class Type : uint8_t { Begin = 1, End = 2 };

struct Event {
    uint64_t stream = 0;
    uint32_t sequence = 0;
    Type type = Type::Begin;
    uint32_t revision = 0;
    uint32_t sourceMs = 0;
    uint32_t leaf = 0, parent = 0;
    float root[3]{};
    float yaw = 0;
    bool hiddenBody = false, hiddenMode = false;   // +2D9 / +2DA at the host's construction
    AlienActivityDescriptor descriptor;             // Begin only
};

inline bool Valid(const Event& e) {
    if (!e.stream || !e.sequence || !e.revision || !e.leaf || !e.parent) return false;
    if (e.type == Type::End) return AlienActivityDescriptorSame(e.descriptor, {});
    if (e.type != Type::Begin || !npc_position::ValidVector(e.root) || !std::isfinite(e.yaw) || std::fabs(e.yaw) > 100.f) return false;
    return AlienActivityDescriptorValid(e.descriptor);
}
inline unsigned Encode(const Event& e, uint8_t* out, unsigned capacity) {
    if (!out || !Valid(e)) return 0;
    alien_activity::Sample s; s.actionType = 18; s.descriptor = e.descriptor;
    const unsigned extension = e.type == Type::Begin ? unsigned(alien_activity::DescriptorBytes(s)) : 0;
    const unsigned total = HeaderBytes + extension;
    if (capacity < total || total > MaxBytes) return 0;
    std::memset(out, 0, total);
    using npc_position::Put; using npc_position::PutFloat;
    Put(out, Magic, 4); out[4] = 1; out[5] = uint8_t(e.type); out[6] = uint8_t((e.hiddenBody ? 1 : 0) | (e.hiddenMode ? 2 : 0));
    Put(out + 8, e.stream, 8); Put(out + 16, e.sequence, 4); Put(out + 20, e.revision, 4); Put(out + 24, e.sourceMs, 4);
    Put(out + 28, e.leaf, 4); Put(out + 32, e.parent, 4);
    for (unsigned i = 0; i < 3; ++i) PutFloat(out + 36 + 4 * i, e.root[i]);
    PutFloat(out + 48, e.yaw); Put(out + 52, extension, 4);
    if (extension) alien_activity::EncodeDescriptor(s, out + HeaderBytes);
    return total;
}
inline bool Decode(const uint8_t* in, unsigned size, Event& out) {
    out = {};
    using npc_position::Get; using npc_position::GetFloat;
    if (!in || size < HeaderBytes || size > MaxBytes || Get(in, 4) != Magic || in[4] != 1 || in[6] > 3 || in[7]) return false;
    Event e; e.type = Type(in[5]);
    if (e.type != Type::Begin && e.type != Type::End) return false;
    e.hiddenBody = (in[6] & 1) != 0; e.hiddenMode = (in[6] & 2) != 0;
    e.stream = Get(in + 8, 8); e.sequence = uint32_t(Get(in + 16, 4)); e.revision = uint32_t(Get(in + 20, 4));
    e.sourceMs = uint32_t(Get(in + 24, 4)); e.leaf = uint32_t(Get(in + 28, 4)); e.parent = uint32_t(Get(in + 32, 4));
    for (unsigned i = 0; i < 3; ++i) e.root[i] = GetFloat(in + 36 + 4 * i);
    e.yaw = GetFloat(in + 48);
    const auto extension = uint32_t(Get(in + 52, 4));
    if (size != HeaderBytes + extension) return false;
    if (e.type == Type::End) { if (extension) return false; }
    else {
        alien_activity::Sample s; s.actionType = 18; size_t consumed = 0;
        if (!alien_activity::DecodeDescriptor(in + HeaderBytes, extension, s, consumed) || consumed != extension) return false;
        e.descriptor = s.descriptor;
    }
    if (!Valid(e)) return false;
    out = e; return true;
}

// Client timing. A Begin starts when the presentation clock reaches its
// sourceMs; 2579F0 cannot seek, so a Begin presented more than LateMs late is
// left to the ordinary follow. An End retires a replayed 18 still playing
// CancelMs after End's presented time: the host's controller replaced its 18,
// ours would otherwise hold its last frame.
constexpr int32_t LateMs = 250, CancelMs = 0;
enum class Start { Wait, Now, Late };
inline Start BeginTiming(uint32_t sourceMs, uint32_t presentationMs) {
    const int32_t past = int32_t(presentationMs - sourceMs);
    return past < 0 ? Start::Wait : past > LateMs ? Start::Late : Start::Now;
}
inline bool EndOverdue(uint32_t endMs, uint32_t presentationMs) { return int32_t(presentationMs - endMs) >= CancelMs; }
}  // namespace aimp::native_action_wire
