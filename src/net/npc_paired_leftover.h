#pragma once
#include <cstdint>

// A grab that goes on in a replica after its encounter is over. An Alien on fire (or a victim that holds fire) lets go: retail changes the pair half-way
// from the kill into a knock-back (0.35 s in, the victim loses 350), the encounter ends there on both machines, and the attacker's own brain
// ends the rest 1.7 s later. A replica has no brain: it stood 2 m beside the copy in its attack for good, with the copy held, while the host's
// Alien was in a vent 31 m away (molotov_alien_host). Pure, tested offline.
namespace aimp::npc_paired {
struct Leftover {
    static constexpr uint32_t kAttackerMs=2500,kVictimMs=500,kBreakMs=1500;   // the attacker's own end comes within 2 s; a victim is let go with it
    static constexpr uint32_t kAgainMs=1000;
    static constexpr uint8_t kTries=4;
    uintptr_t action=0;uint8_t serial=0,tries=0;uint32_t since=0;
    // action_: the grab action the body is in now, 0 for none or for one that is somebody's work. True: end it now (again after kAgainMs, kTries times in all).
    bool Due(uintptr_t action_,uint8_t serial_,uint32_t now,uint32_t ms){
        if(!action_){*this={};return false;}
        if(action_!=action||serial_!=serial){action=action_;serial=serial_;since=now;tries=0;return false;}
        if(tries>=kTries||uint32_t(now-since)<(tries?kAgainMs:ms))return false;
        ++tries;since=now;return true;
    }
};
// A replica's grab, or its break, that is over (+8 & 6) and still the body's action. Retail's next behaviour replaces it; for a replica only the movement
// manager can: on its way into mode 1 it puts idle there (287690 -> 25FC80). With our steering request back it goes from the grab's mode 5 straight to mode 2,
// where a new action comes with the first step. A Joe that stood still, because the host's held the host in its hands, stayed in the end of its last grab
// for 6.8 s, and that grab of the host was refused all the while. Mode 5 itself can wait as well: mode 1 is not entered (287190)
// while the body's own control is off (+2DA), and that comes back only when the grab's action is destroyed (0.4 to 0.8 s of standing, joe_grab_empty_host).
struct Spent {
    static constexpr uint32_t kMs=30;           // the manager's own turn comes first
    uintptr_t action=0;uint8_t serial=0;uint32_t since=0;
    // asked: the manager still has a request for mode 5, so a grab is meant.
    static bool Stays(uint8_t flags,uint32_t mode,bool asked){return (flags&6)&&(mode==1||mode==2||(mode==5&&!asked));}
    // action_: the grab action the body is in now, 0 for none. True: put idle in its place.
    bool Due(uintptr_t action_,uint8_t serial_,uint8_t flags,uint32_t mode,bool asked,uint32_t now){
        if(!action_||!Stays(flags,mode,asked)){*this={};return false;}
        if(action_!=action||serial_!=serial){action=action_;serial=serial_;since=now;return false;}
        return uint32_t(now-since)>=kMs;
    }
};
// The victim is a copy of the other player, and the grab is over: only the break-out is still played. The pair goes on until the Joe is through with its own
// half (4.3 s), the copy need not: it stood there while its owner walked 7.5 m. So the copy is let go by itself, and the pair
// stays for the Joe's recovery. ownerPlaysMs: for how long its owner has been making samples of its own again (a grabbed player makes none).
struct Freed {
    static constexpr uint32_t kOwnerMs=250;
    enum class Do : uint8_t { Nothing, LetGo, EndItsHalf };
    // over: the Joe is out of the grab itself. victimIn: the copy still plays its half (the grab's or the break's).
    static Do Judge(bool held,bool over,bool victimIn,uint32_t ownerPlaysMs){
        if(!held||!over)return Do::Nothing;
        if(!victimIn)return Do::LetGo;
        return ownerPlaysMs>=kOwnerMs?Do::EndItsHalf:Do::Nothing;
    }
};
// The session, the level or the world is being left while a grab runs (NpcPairedNativeClear). Its cancel waits for the victim's answer, and a victim that went down
// in it gives none; a replica attacker that was interrupted has nothing that would follow. Either held the change for a minute, and a
// level unloaded with the copy still in the Alien's hands hung both games. So: both halves are interrupted, then idle is put in place of an
// attack that is over, and 2 s after the cut whatever is still there is marked as over and replaced.
struct Leaves {
    static constexpr uint32_t kCutMs=600,kIdleMs=200,kForceMs=2000;
    enum class Do : uint8_t { Nothing, Cut, Idle, Force };
    // Asked while the native pair is still there. closingMs: since the encounter was closed; cutMs: since the cut, if there was one; lastMs: since the last of
    // these steps. ended: the attacker's grab carries its end (+8 & 6) and is its action still.
    static Do Judge(bool leaves,bool living,uint32_t closingMs,bool cut,uint32_t cutMs,uint32_t lastMs,bool attackerThere,bool ended){
        if(!leaves||!living)return Do::Nothing;      // a death has its own time
        if(!cut)return closingMs>=kCutMs?Do::Cut:Do::Nothing;
        if(lastMs<kIdleMs)return Do::Nothing;
        if(cutMs>=kForceMs)return Do::Force;
        return attackerThere&&ended?Do::Idle:Do::Nothing;
    }
};
// The friend's own player is held here, and the host, which names a running grab ten times a second, has said nothing about it for this long: it lets go.
constexpr uint32_t kSilentMs=1000;
inline bool Silent(uint32_t heardAt,uint32_t now,uint32_t roundTripMs,uint32_t framesMs){
    return heardAt&&int32_t(now-heardAt)>0&&uint32_t(now-heardAt)>kSilentMs+roundTripMs+framesMs;
}
}
