#pragma once
#include <cstdint>

// When a host's world cannot give a joining friend its image (load_channel.cpp RequestFresh). The serializer runs in the world's
// own frame pass only (door_trace.cpp): in the pause menu's pass another trigger queue is current, and a halted world has no
// frame pass at all. Nobody can make an image then, so nobody may time out on it either: the friend is told and waits. Before
// that the host logged a refusal every 50 s and the friend's screen said nothing.
namespace aimp::image_wait {
enum class Hold : uint8_t { None, Film, Paused, Loading };
constexpr uint32_t FilmBit=0x10;       // the pause controller's applied mask (+4, pause_native.h): the retail film player
constexpr uint32_t OurBit=0x100;       // [net] wait_for_friend: asked for only once the image is there, never a reason to wait for it
constexpr uint32_t WorldStands=0x179FF;
constexpr uint32_t LoadBits=0x8008;    // 8: a save is being restored in the running game (393780, 3B5520), 8000: a level is loading (3DCDE4). Nobody has paused anything:
                                       // until 0.10.27 the friend read "Your friend has paused the game" at nearly every game over (28 times)
// relayedFilm: a film both watch (game/movie_relay.h), also in the moment before it halts the world.
constexpr Hold HoldOf(uint32_t applied,bool relayedFilm){
    return relayedFilm||(applied&FilmBit)?Hold::Film:(applied&LoadBits)?Hold::Loading:(applied&WorldStands&~OurBit)?Hold::Paused:Hold::None;}
constexpr const char* State(Hold h){return h==Hold::Film?"waiting_for_the_hosts_film":h==Hold::Paused?"waiting_for_the_hosts_paused_world":h==Hold::Loading?"waiting_for_the_hosts_load":"";}
}
