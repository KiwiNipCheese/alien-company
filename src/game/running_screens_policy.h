#pragma once
#include <cstdint>

// When the hub that does not halt the world has to go by itself, and how (game/running_screens.h). Pure, tested offline (tools/test_running_screens.cpp).
namespace aimp::running_screens {
enum class Why : uint8_t { None, Grabbed, Hurt, Down, Scene, Falls, Film, Load, Alone };
inline const char* Name(Why w){
    switch(w){case Why::Grabbed:return "its player is grabbed";case Why::Hurt:return "its player is hurt";case Why::Down:return "its player is down";
    case Why::Scene:return "a scene takes its player";case Why::Falls:return "its player falls";case Why::Film:return "a film";case Why::Load:return "a load";
    case Why::Alone:return "the partner is gone";default:return "none";}
}
struct Player {
    bool known=false,paired=false,down=false;uint32_t health=0,mode=0;
};
struct World {bool film=false,load=false,partner=true;};
// A downed player uses nothing (own_interaction.h Down ends its device), but the screen of a Rewire box stayed: it held the four directions, and its player stood up
// and could turn, not walk. Asked 0.7 s after it went down, when the device's own way out has had its time, and once a second.
struct DownScreens {
    static constexpr uint32_t kAfterMs=700,kEveryMs=1000;uint32_t since=0,last=0;
    bool Due(bool down,uint32_t now){
        if(!down){since=last=0;return false;}
        if(!since){since=now?now:1;return false;}
        if(now-since<kAfterMs||(last&&now-last<kEveryMs))return false;
        last=now?now:1;return true;}
};
// What was so already when the hub came up is no reason: the map can be looked at in a cupboard, with little health, by a downed player.
struct Closer {
    Player first{};bool up=false;Why why=Why::None;uint32_t since=0,askedAt=0;unsigned asks=0;
    static constexpr uint32_t kAgainMs=300,kForceMs=1500;
    enum class Do : uint8_t { Nothing, Ask, Force };
    void Reset(){*this={};}
    static Why Reason(const Player& was,const Player& is,const World& world){
        if(world.film)return Why::Film;
        if(world.load)return Why::Load;
        if(!is.known)return Why::Load;                                 // its body is gone or another one
        if((is.down&&!was.down)||(!is.health&&was.health))return Why::Down;
        if(is.paired&&!was.paired)return Why::Grabbed;
        if(is.health<was.health)return Why::Hurt;
        if(is.mode==5&&was.mode!=5)return Why::Scene;
        if(is.mode==9&&was.mode!=9)return Why::Falls;
        return world.partner?Why::None:Why::Alone;
    }
    static bool AtOnce(Why w){return w==Why::Film||w==Why::Load||w==Why::Down;}
    // up_: the hub is up and does not halt. Ask: its own way out, as its key; Force: taken off the screen at once.
    Do Step(bool up_,const Player& is,const World& world,uint32_t now){
        if(!up_){Reset();return Do::Nothing;}
        if(!up){Reset();up=true;first=is;}
        if(is.health>first.health)first.health=is.health;              // a medkit that still works is no reason either
        const auto next=Reason(first,is,world);
        if(why==Why::None){why=next;if(why==Why::None)return Do::Nothing;since=now;}
        else if(AtOnce(next))why=next;                                 // the blow that hurts comes a moment before the fall
        if(AtOnce(why)||uint32_t(now-since)>=kForceMs)return Do::Force;
        if(asks&&uint32_t(now-askedAt)<kAgainMs)return Do::Nothing;
        ++asks;askedAt=now;return Do::Ask;
    }
};
// The way out by hand: Escape and Tab close the map, whenever they are pressed. The game does it itself most of the time, but
// - over an open container (keypad, terminal, minigame) it gives a keyboard's Escape to the pause menu alone while the world runs, and that does not come over the map (live; running_screens.cpp Deaf);
// - while the map comes up it can miss the key: that costs a frame of 200 to 290 ms on a busy PC (map_by_hand: Escape 0.2 and 0.8 s after the map was open).
// So a press is kept: the game has kOwnMs, then the map key's way out is asked for until the map is on its way (or can take it), and after kForceMs it is taken off the screen.
struct Leaving {
    static constexpr uint32_t kOwnMs=150,kAgainMs=100,kForceMs=1500;
    enum class Do : uint8_t { Nothing, Back, Exit, Force };
    struct Now {bool there=false,going=false,escape=false,map=false,handOn=false;};   // there: up or coming up; going: its way out runs; the two keys' levels; handOn: the game keeps this Escape from it
    uint32_t askedAt=0,triedAt=0,goingAt=0;bool escape=false,map=false,armed=false;
    void Reset(){*this={};}
    // The Tab that opened the map is no press: the level it is first seen with (armed). Escape opens none and is followed without a map as well: pressed in the long frame in which
    // the map comes, it is there with it.
    Do Step(const Now& is,uint32_t now){
        if(!is.there){Reset();escape=is.escape;return Do::Nothing;}
        now=now?now:1;
        const bool byEscape=is.escape&&!escape,pressed=byEscape||(armed&&is.map&&!map);
        armed=true;escape=is.escape;map=is.map;
        if(pressed&&!askedAt){askedAt=now;if(byEscape&&is.handOn)return Do::Back;return Do::Nothing;}
        if(!askedAt)return Do::Nothing;
        if(!is.going)goingAt=0;else if(!goingAt)goingAt=now;
        const uint32_t since=now-askedAt;
        if(now-(goingAt?goingAt:askedAt)>=kForceMs){askedAt=triedAt=goingAt=0;return Do::Force;}      // one that has begun has its own time
        if(is.going||since<kOwnMs||(triedAt&&now-triedAt<kAgainMs))return Do::Nothing;
        triedAt=now;return Do::Exit;
    }
};
}
