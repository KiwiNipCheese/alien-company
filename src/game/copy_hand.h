#pragma once
#include <cstdint>
// What the partner's copy has in its hand is what its owner has ([spawn] remote_hand). Pure rules; full_player_equipment.cpp applies them.
//
// The jack. The game's own weapon selection (27EDE0, self = input service+3EC) keeps a clock at +8: 278450 adds the frame's time and sets
// it to 0 only while its character swings (gun layer act body+388 type 23) or is in an act of type 2F. Past the limit at [body+1154]+A08
// the jack goes back to what was out before (27F1EC..27F24C). The copy has a clock of its own, and it is wrong whenever the copy did not
// make its owner's swing: the press came while it was busy (a save station's animation, a grab), or the look's select broke the swing off.
// Then the copy put the jack away 0.4 s after it was given it, and again after every repair, because a select does not touch the clock.
// Seen after a save station (the hand was empty BEFORE the keycard left it: "given again" is said
// after 1000 ms of difference), and elsewhere with "copy 10/0, owner 2/1".
// So the clock stands still as long as the owner's newest look has the jack out: when it goes away is its owner's to say.
namespace aimp { namespace copy_hand {
constexpr uint32_t kJackSlot=2,kTrackerSlot=6,kItemSlot=9,kEmptySlot=10;
constexpr uint32_t kActSwing=0x23;      // the act's type (+1E) in the gun layer (body+388)
constexpr uint32_t kSelectionAt=0x3EC,kClockAt=8;
inline bool HoldsClock(bool on,uint32_t ownerSlot,uint32_t copySlot){return on&&ownerSlot==kJackSlot&&copySlot==kJackSlot;}
// What can be seen: nothing at all when the item is not drawn, whichever slot is selected.
inline uint32_t Seen(uint32_t slot,uint32_t drawn){return drawn&&slot<kEmptySlot?slot:kEmptySlot;}
// How long the copy may show another slot than its owner's newest look, which it has been given already, before it is given it again.
// Together with the 100 ms between two looks at it that is under half a second.
constexpr uint32_t kSlotMs=300;
// The last change of the copy's hand that no look of its owner made. It stands in the line of the repair, so that a repair never hides why
// it was needed.
struct Change {
    uint32_t at=0,fromSlot=kEmptySlot,fromDrawn=0,slot=kEmptySlot,drawn=0;
    uint32_t act=0,layer=0,asked=kEmptySlot,clockMs=0,sinceLookMs=0;uint64_t buttons=0;
};
struct Trace {
    bool known=false;uint32_t slot=kEmptySlot,drawn=0,lookAt=0,changes=0;Change last{};
    // Before the owner's look is applied. True: the hand is not as it was left; `last` has from, to and when, the caller adds the rest.
    bool Changed(uint32_t nowSlot,uint32_t nowDrawn,uint32_t now){
        if(!known||(nowSlot==slot&&nowDrawn==drawn)){known=true;slot=nowSlot;drawn=nowDrawn;return false;}
        last={};last.at=now?now:1;last.fromSlot=slot;last.fromDrawn=drawn;last.slot=nowSlot;last.drawn=nowDrawn;
        last.sinceLookMs=lookAt?now-lookAt:0;slot=nowSlot;drawn=nowDrawn;++changes;return true;
    }
    // After it: what the look itself did is no change of the copy's own.
    void Left(uint32_t nowSlot,uint32_t nowDrawn,uint32_t now){
        if(known&&(nowSlot!=slot||nowDrawn!=drawn))lookAt=now?now:1;
        known=true;slot=nowSlot;drawn=nowDrawn;}
};
// In words, for the log. sameSlot: the copy has the slot its owner has; then the difference is in the item, not in what the slots did.
inline const char* Why(const Change& c,bool sameSlot=false){
    if(sameSlot)return "the right slot, but another item, or lit, used or drawn otherwise";
    if(!c.at)return "no change of its own seen";
    if(c.layer==kActSwing||(c.slot==kJackSlot&&c.fromSlot!=kJackSlot))return "it struck";
    if(c.fromSlot==kJackSlot)return "its own game put the jack away";
    if(c.fromSlot==kTrackerSlot)return "it let go of the tracker's button";
    if(c.slot==kTrackerSlot)return "it holds the tracker's button";
    if(c.fromSlot==kItemSlot)return "its item is gone";
    return c.slot==c.fromSlot?"drawn or lowered by its own game":"its own game chose another slot";
}
// How long the hand that is seen differs from the owner's newest look, applied or not. The copy's own action counts too: status and tests
// read this, nothing acts on it.
constexpr uint32_t kApartMs=500;
struct Apart {
    uint32_t since=0,longestMs=0,times=0;bool counted=false;
    uint32_t Step(bool differs,uint32_t now){
        if(!differs){since=0;counted=false;return 0;}
        if(!since){since=now?now:1;return 0;}
        const uint32_t ms=now-since;if(ms>longestMs)longestMs=ms;
        if(ms>kApartMs&&!counted){counted=true;++times;}
        return ms;
    }
};
// The device's tool stays in the hand for world_animation.h kPropEndMs after the animation, for the next one of the same device. Its owner
// drawing something since the animation ended says that there is no next one.
inline bool ToolGoes(bool on,uint32_t endAt,uint32_t drawnLookAt){return on&&endAt&&drawnLookAt&&int32_t(drawnLookAt-endAt)>0;}
}}
