#pragma once
#include <cstdint>
#include <cstring>
#include "net/trigger_wire.h"

// SCN1: a host scene's start (game/scene_relay.h; scene_catalog.h rows with host = true), host -> client,
// reliable and ordered. The client starts its own CAGEAnimation of that script pair natively (start method
// +28C of its interface) as the host's own script did. leader: the player who led the beat on the host
// (0 the host's player, 1 the client's player, 2 unknown) and where that player stood, so each machine
// decides alone whether the scene's camera is its own player's. HostOnly, ClientOnly: a button of that player started it (beat_catalog.h
// Hold): it takes nobody else, however near.
namespace aimp::scene_wire {
constexpr uint32_t Magic = 0x314E4353;   // "SCN1"
constexpr unsigned Bytes = 48;
enum class Leader : uint8_t { HostPlayer = 0, ClientPlayer = 1, Unknown = 2, HostOnly = 3, ClientOnly = 4 };
inline bool Alone(Leader l) { return l == Leader::HostOnly || l == Leader::ClientOnly; }

struct Start {
    uint64_t stream = 0;       // the host's relay stream (random, nonzero)
    uint32_t sequence = 0;     // 1, 2, ... per stream
    Leader leader = Leader::Unknown;
    uint32_t generation = 0;   // the host's CharacterSpawnGeneration (diagnostic)
    uint32_t leaf = 0, parent = 0;
    uint32_t hostMs = 0;       // the host's GetTickCount at its start (diagnostic)
    float at[3]{};             // the leader's root on the host when it started (Unknown: the host player's)
};

using trigger_wire::Put;
using trigger_wire::Get;

inline bool Finite(float v) { return v == v && v < 1e7f && v > -1e7f; }
inline bool Valid(const Start& s) {
    return s.stream && s.sequence && uint8_t(s.leader) <= 4 && s.leaf && s.parent && Finite(s.at[0]) && Finite(s.at[1]) && Finite(s.at[2]);
}
inline unsigned Encode(const Start& s, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(s)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = 1; out[5] = uint8_t(s.leader);
    Put(out + 8, s.stream, 8); Put(out + 16, s.sequence, 4); Put(out + 20, s.generation, 4);
    Put(out + 24, s.leaf, 4); Put(out + 28, s.parent, 4); Put(out + 32, s.hostMs, 4);
    std::memcpy(out + 36, s.at, 12);
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Start& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != 1 || in[6] || in[7]) return false;
    Start s; s.leader = Leader(in[5]);
    s.stream = Get(in + 8, 8); s.sequence = uint32_t(Get(in + 16, 4)); s.generation = uint32_t(Get(in + 20, 4));
    s.leaf = uint32_t(Get(in + 24, 4)); s.parent = uint32_t(Get(in + 28, 4)); s.hostMs = uint32_t(Get(in + 32, 4));
    std::memcpy(s.at, in + 36, 12);
    if (!Valid(s)) return false;
    out = s; return true;
}

// Client receiver: one host stream at a time, strictly increasing sequence (as trigger_wire::Receiver).
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; bool started = false;
    enum class Verdict { Accept, Duplicate, NewStream };
    Verdict Admit(const Start& s, uint32_t& gap) {
        gap = 0;
        Verdict verdict = Verdict::Accept;
        if (!started || s.stream != stream) { verdict = started ? Verdict::NewStream : Verdict::Accept; stream = s.stream; high = 0; started = true; }
        if (high && int32_t(s.sequence - high) <= 0) return Verdict::Duplicate;
        if (s.sequence > high + 1 && high) gap = s.sequence - high - 1;
        high = s.sequence;
        return verdict;
    }
};

// Whether this machine's player gets the scene's camera (scene_relay.h). The leader always does; the
// other player too while it stands within radius of the leader's root at the start (it sees the same
// beat from nearby). Unknown leader: the host player is the leader (retail: the host's own script).
inline bool CameraIsLocal(bool host, Leader leader, const float* leaderAt, const float* localAt, float radius) {
    if (Alone(leader)) return host == (leader == Leader::HostOnly);
    const Leader local = host ? Leader::HostPlayer : Leader::ClientPlayer;
    const Leader effective = leader == Leader::Unknown ? Leader::HostPlayer : leader;
    if (effective == local) return true;
    if (!leaderAt || !localAt) return false;
    const float dx = leaderAt[0] - localAt[0], dy = leaderAt[1] - localAt[1], dz = leaderAt[2] - localAt[2];
    return dx * dx + dy * dy + dz * dz <= radius * radius;
}
}  // namespace aimp::scene_wire
