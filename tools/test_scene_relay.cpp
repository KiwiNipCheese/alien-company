// Offline: the generated scene catalog (tools/trigger-manifest/generate.py, scene_catalog.h) and SCN1
// (net/scene_wire.h) with its camera rule (game/scene_relay.h).
#include "game/scene_catalog.h"
#include "game/scene_hold.h"
#include "net/scene_wire.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace sc = aimp::scene_catalog;
namespace sw = aimp::scene_wire;

// A scene that holds the player after its end (scene_hold.h).
static void Hold() {
    namespace sh = aimp::scene_hold; using sh::Do; using sh::Watch;
    // frames of 16 ms; the scene is over after `length`. Returns the time of the first step, 0 for none within `until`.
    const auto play = [](Watch& w, uint32_t length, uint32_t commandedFrom, uint32_t commandedTo, uint32_t freeAt, uint32_t until, bool running, Do& first) {
        for (uint32_t ms = 0; ms < until; ms += 16) {
            const Do d = w.See(ms >= 32 && ms < freeAt, ms >= commandedFrom && ms < commandedTo, ms > length, running, 16);
            if (d != Do::None) { first = d; return ms; } }
        return 0u; };
    const uint32_t never = 0xFFFFFFFFu; Do d = Do::None; Watch w;
    w.Begin(true); { const uint32_t at = play(w, 22733, never, never, never, 120000, true, d); assert(d == Do::EndScene && at > 22733 + sh::kOrphanMs - 32 && at < 22733 + sh::kOrphanMs + 64); }   // the host on the floor
    unsigned actions = 0; for (unsigned i = 0; i < 2000 && d != Do::GiveUp; ++i) { d = w.See(true, false, true, false, 16); actions += d == Do::EndAction; }
    assert(d == Do::GiveUp && actions == 2 && !w.live && w.See(true, false, true, false, 60000) == Do::None);                    // it does not help: said once, then left alone
    w.Begin(true); d = Do::None; play(w, 11000, never, never, never, 120000, false, d); assert(d == Do::EndAction);               // it has ended and holds on
    w.Begin(true); d = Do::None; assert(!play(w, 22733, 22600, 3000000, never, 200000, true, d) && w.live);                       // the get-up loop has the body, however long
    w.Begin(true); d = Do::None; { const uint32_t at = play(w, 22733, 22600, 30300, never, 120000, true, d); assert(at > 30300 + sh::kOrphanMs - 32); }      // ... and was itself forgotten
    w.Begin(true); d = Do::None; assert(!play(w, 22733, never, never, 24000, 200000, true, d) && !w.live);                        // let go in time: nothing later is this scene's
    assert(w.See(true, false, true, true, 60000) == Do::None);
    w.Begin(false); assert(w.See(true, false, true, true, 60000) == Do::None);                                                    // one that waits for a press
}

int main() {
    Hold();
    // Which scenes take the player: the end scene of mission 10 and the fall of mission 2 do, a lever waits for its user, a piston has nobody in it.
    const auto playerOf = [](const char* level, const char* name) { for (const auto& t : sc::Tables) if (!std::strcmp(t.level, level)) for (unsigned i = 0; i < t.count; ++i) if (std::strstr(t.rows[i].name, name)) return int(t.rows[i].player); return -1; };
    assert(playerOf("SCI_HOSPITALLOWER", "[M10]_EndSceneAlienCA") == 1 && playerOf("HAB_AIRPORT", "CAGEAnimation_tunnel_fall") == 1 && playerOf("TECH_COMMS", "RotateLever/AllAnims") == 2 && !playerOf("TECH_COMMS", "Piston03/CAGEAnimation_1"));
    assert(playerOf("ENG_TOWPLATFORM", "SD_LID_INTRO") == 2 && playerOf("TECH_COMMS", "M07_Scene01") == 1);
    // Catalog: per level sorted and unique; TECH_COMMS's only host scene is M07_Scene01 with its two camera outputs.
    assert(sc::TableCount >= 2 && sc::Tables[0].rows == sc::Rows && sc::Tables[0].count == sc::Count && !std::strcmp(sc::Tables[0].level, "TECH_COMMS"));
    unsigned hosts = 0;
    for (unsigned t = 0; t < sc::TableCount; ++t) {
        const auto& table = sc::Tables[t];
        for (unsigned i = 0; i < table.count; ++i) {
            const auto& r = table.rows[i];
            if (i) assert(table.rows[i - 1].leaf < r.leaf || (table.rows[i - 1].leaf == r.leaf && table.rows[i - 1].parent < r.parent));
            assert(sc::Find(table, r.leaf, r.parent) == &r);
            if (!t) hosts += r.host;
        }
    }
    assert(hosts == 1);
    const auto* scene = sc::Find(sc::Tables[0], 0xE296FDE0u, 0x7BA207BCu);
    assert(scene && scene->host && scene->lengthMs == 38067 && std::strstr(scene->name, "M07_Pt1/M07_Scene01"));
    unsigned cams = 0;
    for (const auto c : scene->cameras) cams += c == 0x7918ED80u || c == 0x70EBDDB2u;   // camera_start, camera_end
    assert(cams == 2 && scene->cameras[2] == 0 && scene->cameras[3] == 0);
    assert(!sc::Find(sc::Tables[0], 0xE296FDE0u, 0x7BA207BDu) && !sc::Find(sc::Tables[1], 0xE296FDE0u, 0x7BA207BCu));
    const sc::Table none{"", "", nullptr, 0};
    assert(!sc::Find(none, 0xE296FDE0u, 0x7BA207BCu));

    // SCN1 round trip, validation, receiver order.
    sw::Start s; s.stream = 0x1234567890ABCDEFull; s.sequence = 1; s.leader = sw::Leader::ClientPlayer; s.generation = 7;
    s.leaf = 0xE296FDE0u; s.parent = 0x7BA207BCu; s.hostMs = 4242; s.at[0] = 1.5f; s.at[1] = 12.76f; s.at[2] = -10.25f;
    uint8_t bytes[sw::Bytes]{};
    assert(sw::Encode(s, bytes, sizeof(bytes)) == sw::Bytes);
    sw::Start d;
    assert(sw::Decode(bytes, sizeof(bytes), d) && d.stream == s.stream && d.sequence == 1 && d.leader == sw::Leader::ClientPlayer &&
           d.generation == 7 && d.leaf == s.leaf && d.parent == s.parent && d.hostMs == 4242 && d.at[1] == 12.76f && d.at[2] == -10.25f);
    assert(!sw::Decode(bytes, sizeof(bytes) - 1, d));
    {uint8_t bad[sw::Bytes]; std::memcpy(bad, bytes, sizeof(bad)); bad[5] = 5; assert(!sw::Decode(bad, sizeof(bad), d));}
    {uint8_t bad[sw::Bytes]; std::memcpy(bad, bytes, sizeof(bad)); bad[4] = 2; assert(!sw::Decode(bad, sizeof(bad), d));}
    {sw::Start z = s; z.leaf = 0; assert(!sw::Encode(z, bytes + 0, sizeof(bytes)));}
    {sw::Start z = s; z.at[0] = 1e30f; assert(!sw::Valid(z));}
    sw::Receiver rx; uint32_t gap = 0;
    assert(rx.Admit(s, gap) == sw::Receiver::Verdict::Accept && !gap);
    assert(rx.Admit(s, gap) == sw::Receiver::Verdict::Duplicate);
    s.sequence = 3; assert(rx.Admit(s, gap) == sw::Receiver::Verdict::Accept && gap == 1);
    s.stream ^= 1; s.sequence = 1; assert(rx.Admit(s, gap) == sw::Receiver::Verdict::NewStream);

    // Camera: the leader always; the other player within the radius of the leader's start root; unknown = host.
    const float leader[3] = {0, 12.76f, -10}, near_[3] = {5, 12.76f, -10}, far_[3] = {-31.6f, 12.76f, -35.8f};
    assert(sw::CameraIsLocal(true, sw::Leader::HostPlayer, leader, far_, 12.0f));
    assert(sw::CameraIsLocal(false, sw::Leader::ClientPlayer, leader, far_, 12.0f));
    assert(!sw::CameraIsLocal(true, sw::Leader::ClientPlayer, leader, far_, 12.0f));
    assert(sw::CameraIsLocal(true, sw::Leader::ClientPlayer, leader, near_, 12.0f));
    assert(!sw::CameraIsLocal(false, sw::Leader::HostPlayer, leader, far_, 12.0f));
    assert(sw::CameraIsLocal(false, sw::Leader::HostPlayer, leader, near_, 12.0f));
    assert(sw::CameraIsLocal(true, sw::Leader::Unknown, nullptr, nullptr, 12.0f));
    assert(!sw::CameraIsLocal(false, sw::Leader::Unknown, nullptr, near_, 12.0f));
    assert(!sw::CameraIsLocal(false, sw::Leader::HostPlayer, leader, nullptr, 12.0f));
    // A button started it (beat_catalog.h Hold): the player who pressed is the only one in it, however near the other stands.
    for (const auto l : {sw::Leader::HostOnly, sw::Leader::ClientOnly}) {
        assert(sw::Alone(l) && !sw::Alone(sw::Leader::HostPlayer) && !sw::Alone(sw::Leader::Unknown));
        for (const bool host : {true, false}) for (const float* at : {near_, far_}) assert(sw::CameraIsLocal(host, l, leader, at, 12.0f) == (host == (l == sw::Leader::HostOnly)));
        s.leader = l; assert(sw::Encode(s, bytes, sizeof(bytes)) == sw::Bytes && sw::Decode(bytes, sizeof(bytes), d) && d.leader == l);
    }
    std::printf("scene_relay: ok (%u TECH_COMMS scenes, %u level tables)\n", sc::Count, sc::TableCount);
    return 0;
}
