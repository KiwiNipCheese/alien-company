#pragma once
#include <cstdint>

// The copy is held on this machine: by a grab, in a cupboard, by an authored animation. While that is so it follows nobody, and it is over
// when whoever began it says so. It happened that nobody did: the host's player went down in the Alien's grab, the end of that grab
// was never sent, the friend's game kept its copy of the host in it, told the host so once a second, and after 60 s the host gave the session up.
// So every hold also ends by what the OWNER does. Somebody whose samples say it walks about is held by nobody, whatever this machine shows.
// Pure, tested offline (tools/test_full_player_remote.cpp).
namespace aimp::copy_held {
enum class By : uint8_t { Nobody, Grab, Cupboard, Animation };
inline const char* Name(By b){return b==By::Grab?"a grab":b==By::Cupboard?"a cupboard":b==By::Animation?"an animation":"nobody";}
enum class End : uint8_t { No, Apart, Plays, Long };
inline const char* Name(End e){return e==End::Apart?"its owner is elsewhere":e==End::Plays?"its owner plays on":e==End::Long?"it lasts too long":"";}

// Apart: this far from its owner's fresh samples for this long. A cupboard's way out and an animation's steps are played here a little later
// than there, so those get more room.
constexpr float kApartM=1.5f,kApartPlacedM=2.5f;
constexpr uint32_t kApartMs=1000,kApartPlacedMs=2000;
// Plays: a player in a grab makes no samples of its own (its action service stands still). Unbroken ones for this long: it is free.
constexpr uint32_t kPlaysMs=8000;
// A grab has an end even without any sample: the longest of the game takes about 6 s, a downed player's stays on the ground.
constexpr uint32_t kGrabMs=30000;
// The owner's samples may miss this much and still count as unbroken.
constexpr uint32_t kGapMs=700;
// The Alien's kill of a player that goes down in it: its throw put the owner 3.9 m from its copy, and after 1.5 s the copy was taken out of the kill. Where its owner is says nothing while that lasts; the longest kill plus the host's own limit (spectate_gate.h AlienPlayMs) is shorter.
constexpr uint32_t kDyingMs=17000;
inline bool Dying(By by,bool down,uint32_t heldMs){return by==By::Grab&&down&&heldMs<kDyingMs;}
// Asked again when the hold is still there.
constexpr uint32_t kAgainMs=2000;

struct Watch {
    By by=By::Nobody;uint32_t since=0,apartSince=0,playsSince=0,freshAt=0,endedAt=0;bool apart=false,plays=false,ended=false;
    // fresh: a sample of its owner within the lease. own: that sample was made by its action service (not by a scene or a ladder it is in).
    // busy: its owner is on a ladder, in a vent or in an animation of its own now, or was a moment ago: the copy may well be behind on that.
    End Step(By now_,bool fresh,bool own,bool busy,float metres,uint32_t now){
        if(now_==By::Nobody){*this={};return End::No;}
        if(now_!=by){*this={};by=now_;since=now;}
        if(fresh)freshAt=now;
        const bool heard=freshAt&&uint32_t(now-freshAt)<=kGapMs;
        const bool grab=by==By::Grab;
        const bool away=heard&&!busy&&metres>(grab?kApartM:kApartPlacedM);
        if(!away)apart=false;else if(!apart){apart=true;apartSince=now;}
        if(!(heard&&own))plays=false;else if(!plays){plays=true;playsSince=now;}
        End why=End::No;
        if(apart&&fresh&&uint32_t(now-apartSince)>=(grab?kApartMs:kApartPlacedMs))why=End::Apart;
        // A cupboard and an animation end by their own news; their owner's samples run on in some of them.
        else if(grab&&plays&&fresh&&uint32_t(now-playsSince)>=kPlaysMs)why=End::Plays;
        else if(grab&&uint32_t(now-since)>=kGrabMs)why=End::Long;
        if(why==End::No)return End::No;
        if(ended&&uint32_t(now-endedAt)<kAgainMs)return End::No;
        ended=true;endedAt=now;return why;
    }
    uint32_t For(uint32_t now) const {return by==By::Nobody?0:now-since;}
    // For how long its owner has been making samples of its own, without a gap, while the copy is held.
    uint32_t PlaysFor(uint32_t now) const {return plays?now-playsSince:0;}
};
}
