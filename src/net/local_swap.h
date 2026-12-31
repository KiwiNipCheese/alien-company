#pragma once
// A change of clothes or of a space suit in both running worlds ([net] player_swap_mode = local; game/player_swap.h). The game does it
// itself; the session only takes the partner's copy out of the way and picks the new player up again. Pure: the frames between the two
// games and what one side does next. Unit test: tools/test_local_swap.cpp. The session's part: net/session.cpp, "The own player is replaced".
//
// The copy has to go first: it is entry 1 of the game's own player list, and with entry 0 gone it would be "the player" to the engine.
// With it goes what hangs on the link between the two players (equipment, health, hiding, tools, pickups, thrown things). Everything
// else stays up all the time: NPCs and their replicas, doors, beats, story volumes, scenes, objectives, containers.
//
// A round: Away "drop my copy, mine of you goes too"; Here "my copy of you is gone and my player stands". Whoever has said Here and
// heard it opens the link between the players again. Nobody waits for the other's despawn: a player without a copy beside it is
// replaced the moment its own script asks. Where only the host's script does it (the Torrens' clothes, when the host uses the locker: the
// friend's body is left alone by that button), the friend's game runs the same DespawnPlayer itself: one level has one Ripley, and the
// friend must not go on in the old clothes. Never the other way round. What does not end in time goes the image way (LoadChannelSwapBegin), as before.
#include <cstdint>
#include <cstring>

namespace aimp::local_swap {
constexpr uint32_t Magic = 0x31505753;   // SWP1
constexpr unsigned Bytes = 40;
enum class Kind : uint8_t { Away = 1, Here };
struct Message {
    Kind kind = Kind::Away;
    uint64_t hostNonce = 0, clientNonce = 0;
    uint32_t sequence = 0, round = 0;    // the admitted load cycle, and the how manieth change in it
    uint32_t leaf = 0, parent = 0;       // the DespawnPlayer the sender's own script came to (0: none so far)
};
inline bool Valid(const Message& m) { return (m.kind == Kind::Away || m.kind == Kind::Here) && m.hostNonce && m.clientNonce && m.sequence && m.round && !m.leaf == !m.parent; }
inline bool Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return false;
    std::memset(out, 0, Bytes);
    const uint32_t head[2] = {Magic, 1u | uint32_t(m.kind) << 16};
    std::memcpy(out, head, 8); std::memcpy(out + 8, &m.hostNonce, 8); std::memcpy(out + 16, &m.clientNonce, 8);
    std::memcpy(out + 24, &m.sequence, 4); std::memcpy(out + 28, &m.round, 4); std::memcpy(out + 32, &m.leaf, 4); std::memcpy(out + 36, &m.parent, 4); return true;
}
inline bool Is(const uint8_t* in, unsigned size) { uint32_t magic = 0; if (!in || size < 4) return false; std::memcpy(&magic, in, 4); return magic == Magic; }
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    if (size != Bytes || !Is(in, size)) return false;
    uint32_t head = 0; std::memcpy(&head, in + 4, 4); if ((head & 0xFFFF) != 1 || head >> 24) return false;
    Message m; m.kind = Kind(head >> 16); std::memcpy(&m.hostNonce, in + 8, 8); std::memcpy(&m.clientNonce, in + 16, 8);
    std::memcpy(&m.sequence, in + 24, 4); std::memcpy(&m.round, in + 28, 4);
    std::memcpy(&m.leaf, in + 32, 4); std::memcpy(&m.parent, in + 36, 4);
    if (!Valid(m)) return false;
    out = m; return true;
}

// A device whose own scene waits for a zone near it. The friend's game got the button's beat, but its player was far away; once the new
// player stands at the locker the zone loads, the scene plays on it and ends in the same DespawnPlayer a second time (Torrens, the host
// used it: 7.9 s and two changes). After a Follow the zone's next on_loaded is dropped. What the story counts
// (BOOL_GotDressed) hangs on the spawn and its fade-in, not on the scene (level export).
struct Scene { uint32_t leaf, parent, zoneLeaf, zoneParent; };
inline constexpr Scene Scenes[] = {{0xB556D657u, 0x2EE58F60u, 0x495B6166u, 0xCC30FBCEu}};   // M01_Pt01/DespawnPlayer_1, Bunk_Room/Zone_PlyrGetChanged
constexpr uint32_t kZoneLoadedKey = 0x4E0B2147u, SceneMs = 60000;
inline const Scene* SceneOf(uint32_t leaf, uint32_t parent) { for (const auto& s : Scenes) if (s.leaf == leaf && s.parent == parent) return &s; return nullptr; }

constexpr uint32_t ClearMs = 4000;   // the copy and what hangs on it are gone (0.13 s on the twins)
constexpr uint32_t GraceMs = 1500;   // the other's player is being replaced: this game's own script normally comes to its despawn too
constexpr uint32_t BodyMs = 10000;   // from the despawn to a new player that stands (0.7 to 0.9 s)
constexpr uint32_t ScriptMs = 25000; // ... which its script still plays with (the suit locker: 4 s); the world goes on, only the partner is not there
constexpr uint32_t PeerMs = 45000;   // from the begin of the round to the other's Here
constexpr uint32_t LinkMs = 12000;   // from both Here to a partner who plays again
constexpr uint32_t TellMs = 500;     // said again until the round is over
static_assert(PeerMs > ClearMs + BodyMs + ScriptMs);

enum class Phase : uint8_t { None, Clearing, Body, Here, Link };
inline const char* Name(Phase p) { constexpr const char* n[] = {"none", "clearing", "body", "here", "link"}; return n[uint8_t(p)]; }
struct In {
    bool held = false;      // this game's script waits at its despawn
    bool cleared = false;   // nothing of the copy is left, another one may be built
    bool running = false;   // the own despawn runs: no player, or one that does not stand yet
    bool stands = false;    // the own player stands (the new one, or the one that was never replaced) and is where it shall be
    bool playing = false;   // the partner plays again
    bool follows = false;   // the friend's game: it does what the host's script did
};
enum class Act : uint8_t { None, Begin, Release, Follow, Open, Done, Image };
struct Round {
    Phase phase = Phase::None; bool own = false, tell = false;
    uint32_t round = 0, peerAway = 0, peerHere = 0, peerLeaf = 0, peerParent = 0, peerPairOf = 0, began = 0, clearedAt = 0, ran = 0, linkAt = 0, next = 0;
    uint32_t clearMs = 0, bodyMs = 0, hereMs = 0, totalMs = 0; const char* why = "";
    bool Active() const { return phase != Phase::None; }
    bool LinkOpen() const { return phase == Phase::None || phase == Phase::Link; }
    // Whether a despawn of the own script still has to wait: as long as there may be a copy.
    bool Holds() const { return phase == Phase::None || phase == Phase::Clearing || phase == Phase::Link; }
    void Heard(const Message& m) { auto& r = m.kind == Kind::Here ? peerHere : peerAway; if (int32_t(m.round - r) > 0) r = m.round;
        if (m.leaf) { peerLeaf = m.leaf; peerParent = m.parent; peerPairOf = m.round; } }
    uint32_t Newest() const { return int32_t(peerHere - peerAway) > 0 ? peerHere : peerAway; }
    Kind Says() const { return phase == Phase::Clearing || phase == Phase::Body ? Kind::Away : Kind::Here; }
    void Cancel(const char* reason) { why = reason; phase = Phase::None; tell = false; }

    // One step per session tick. `tell`: send Says() with `round` now.
    Act Step(const In& in, uint32_t now) {
        const uint32_t at = now ? now : 1; tell = false;
        const bool peers = int32_t(Newest() - round) > 0;
        if ((phase == Phase::None || phase == Phase::Link) && (in.held || peers)) {
            round = peers ? Newest() : round + 1;
            phase = Phase::Clearing; own = false; began = at; clearedAt = ran = linkAt = 0; clearMs = bodyMs = hereMs = totalMs = 0; why = "";
            tell = true; next = now + TellMs; return Act::Begin;
        }
        if (phase == Phase::None) return Act::None;
        if (int32_t(now - next) >= 0) { tell = true; next = now + TellMs; }
        const auto image = [&](const char* reason) { Cancel(reason); return Act::Image; };
        switch (phase) {
        case Phase::Clearing:
            if (!in.cleared) return uint32_t(now - began) > ClearMs ? image("the copy does not go") : Act::None;
            phase = Phase::Body; clearedAt = at; clearMs = now - began; [[fallthrough]];
        case Phase::Body:
            if (in.held) { own = true; ran = at; return Act::Release; }
            if (in.running && !own) { own = true; ran = at; }
            if (!in.stands || in.running) return uint32_t(now - (ran ? ran : clearedAt)) > (in.running ? BodyMs : BodyMs + ScriptMs) ? image("the new player does not stand") : Act::None;
            if (!own && uint32_t(now - began) < GraceMs) return Act::None;
            if (!own && in.follows && peerLeaf && peerPairOf == round) { own = true; ran = at; return Act::Follow; }
            phase = Phase::Here; bodyMs = own ? now - ran : 0; tell = true; next = now + TellMs; [[fallthrough]];
        case Phase::Here:
            if (in.held || in.running) { phase = Phase::Body; own = true; ran = at; return in.held ? Act::Release : Act::None; }   // its script came late
            if (peerHere == round) { phase = Phase::Link; linkAt = at; hereMs = now - began; return Act::Open; }
            return uint32_t(now - began) > PeerMs ? image("the other game does not answer") : Act::None;
        case Phase::Link:
            if (in.playing) { phase = Phase::None; totalMs = now - began; return Act::Done; }
            return uint32_t(now - linkAt) > LinkMs ? image("the players do not find together again") : Act::None;
        default: return Act::None;
        }
    }
};
}  // namespace aimp::local_swap
