#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <initializer_list>
#include "game/full_player_aim.h"
#include "net/own_acts_policy.h"

namespace aimp::full_player_input {
// Pointer-free logical input, NOT the native device/binding object. Captured
// immediately before the source action-service update consumes transient bits.
// Native ingress representation; the network codec serializes fields explicitly
// and normalizes clock/generation/lease at the admitted receiver boundary.
// The source player's newest authored traversal animation (a ladder rung, a mantle,
// a floor-vent drop: game/full_player_traversal.h). A level with a serial: the
// receiver starts `leaf` of catalog instance `index` once per serial, aligned to
// `matrix`, the world transform of that command's Marker at its start (3x4).
// index: the active level's traversal table (active_level.h View::traversals, generated per level);
// this bounds it on the wire (TraversalCapacity), the receiver checks its own table's count.
constexpr uint8_t kTraversalCatalogSize=32;
struct TraversalCue {
    uint16_t serial=0; uint8_t index=0; uint32_t leaf=0; float matrix[12]{};
    // World, WorldEnd: the level's own CMD_PlayAnimation (leaf, parent), started and ended on the source player
    // (game/world_animation.h); index and matrix unused: its marker stands in both worlds.
    enum Kind : uint8_t { Catalog=0, World=1, WorldEnd=2 };
    uint8_t kind=Catalog; uint32_t parent=0;
    // World: where its owner's animation stands now (s; < 0: not known). Changes under one serial: a lever's or a save
    // terminal's time is turned by the owner's own script and stands still on the other machine (world_animation.h Follow).
    float time=-1;
    // World: the owner's left then right hand where its own body draws them (model space, metres; all 0: not known). The clip
    // played on the partner's full body puts its hands 6-9 cm elsewhere (copy_pose.h ReachFor).
    float hands[6]{};
};
inline bool TraversalCueValid(const TraversalCue& c){
    if(!c.serial)return !c.index&&!c.leaf&&!c.kind&&!c.parent;
    if(c.kind>TraversalCue::WorldEnd)return false;
    if(c.kind){for(float v:c.hands)if(!std::isfinite(v)||std::abs(v)>4.f)return false;
        return !c.index&&c.leaf&&c.parent&&std::isfinite(c.time)&&c.time>=-1.f&&c.time<=3600.f;}
    if(c.parent)return false;
    if(c.index>=kTraversalCatalogSize||!c.leaf)return false;
    for(float v:c.matrix)if(!std::isfinite(v)||std::abs(v)>100000.f)return false;
    return true;
}
struct Frame {
    uint32_t generation=0, sequence=0, capturedMs=0, lease=0;
    uint8_t actions[41]{};
    uint8_t enabled=0, direction=0;
    float lateral=0, forward=0, magnitude=0, heading=0;
    FullPlayerAimState aim{};
    // The source player's flashlight (Character body+2BA, the byte CHR_GetTorch
    // 203DD0 and the controller update 3C9EB0 read). A level, not an edge: the
    // local toggle is CATHODE script (1AC390) that never sees the copy's input.
    uint8_t torch=0;
    // The source player's scripted protection, a level (game/full_player_protection.h
    // bits: 1 INVINCIBLE body+2E8, 2 DAMAGED_BY_PLAYER_ONLY body+2EA, 4 PREVENT_GRAPPLES
    // flag 30): a keyboard scene sets them on the using player's own body only.
    uint8_t protection=0;
    // The source player leans (body+293, set by its CameraPeek 349600 on the local player only): the movement update
    // 282830 then turns no stick into steps. A level.
    uint8_t peek=0;              // kLeans | kCrouched | kInVent | kNoRoom
    static constexpr uint8_t kLeans=1,kCrouched=2,kInVent=4,kNoRoom=8;   // body+293, +2AF, +2B4, +2B2 of the source player
    // The source player is hidden on its own screen (net/own_acts_policy.h PackHidden; 0: it is not), and where: 1 + its number in the level's
    // hiding catalogue, 0: a place without one. Used by copy_hidden.h while the hiding channel does not say it.
    uint8_t hidden=0,hidingSpot=0;
    TraversalCue traversal{};
};
inline bool CurrentLease(const Frame& f,uint32_t lease){return lease&&f.lease==lease;}
// Continuous input lease at 20+ fps on both ends. A remote copy's lease grows
// with measured frame time (net/frame_window.h Lease, chosen per sample by the
// receiver); never below this floor.
constexpr uint32_t kMovementLeaseMs=250;
// maxAgeMs: the movement lease for continuous input; an ordered action
// transition passes the shared ordered-event window (net/session_timeouts.h).
inline bool Valid(const Frame& f,uint32_t generation,uint32_t now,uint32_t maxAgeMs=kMovementLeaseMs){
    return generation && f.generation==generation && f.sequence &&
        now-f.capturedMs<=maxAgeMs && f.enabled<=1 && f.direction<=1 && f.torch<=1 && f.peek<=15 && f.protection<=7 && own_acts::HiddenValid(f.hidden,f.hidingSpot) && TraversalCueValid(f.traversal) &&
        std::isfinite(f.lateral) && std::abs(f.lateral)<=1.01f &&
        std::isfinite(f.forward) && std::abs(f.forward)<=1.01f &&
        std::isfinite(f.magnitude) && f.magnitude>=0 && f.magnitude<=1.01f &&
        std::isfinite(f.heading) && std::abs(f.heading)<1000 &&
        FullPlayerAimValid(f.aim) && (!f.enabled||f.aim.valid) &&
        (!f.direction || f.lateral*f.lateral+f.forward*f.forward>0.000001f);
}
inline void StoreFloat(uint8_t* input,unsigned offset,float value){std::memcpy(input+offset,&value,4);}
inline void Neutral(uint8_t* input){
    for(unsigned i=0;i<41;++i)input[i*0x40+0x3C]=0x10; // Native ctor neutral.
    StoreFloat(input,0xA7C,0);StoreFloat(input,0xAC0,0);StoreFloat(input,0x2944,0);
    input[0x294D]=0;
    // Let the native neutral branch clear previous motion; disabling the whole
    // service skips that branch and can leave its previous direction active.
    input[0x105C]=1;
}
inline bool IsNeutral(const uint8_t* input){
    for(unsigned i=0;i<41;++i)if(input[i*0x40+0x3C]!=0x10)return false;
    for(unsigned offset:{0xA7Cu,0xAC0u,0x2944u}){float value=0;std::memcpy(&value,input+offset,4);if(value!=0)return false;}
    return input[0x294D]==0&&input[0x105C]==1;
}
inline void Apply(uint8_t* input,const Frame& f){
    if(!f.enabled){Neutral(input);return;}
    for(unsigned i=0;i<41;++i)input[i*0x40+0x3C]=i==15?0x10:f.actions[i];
    StoreFloat(input,0xA7C,f.lateral);StoreFloat(input,0xAC0,f.forward);
    StoreFloat(input,0x2944,f.magnitude);input[0x294D]=f.direction;input[0x105C]=1;
    // Never overwrite native vtables, self-links, device bindings, names/counts.
}
// Action flag bit0 is the native press edge (crouch 277C00, reload, weapon
// select test it; held is bit1). A device-driven input clears it the next
// frame. The private input has no device: the bytes of an applied transition
// stay until the next transition lands, so every native update in between
// re-fired the press (a crouch toggled 1-3 times per press). Consume it after
// the one update that applied its transition. Slot 15 (mash) has its own owner.
constexpr uint8_t PressEdge=1;
inline void ConsumePressEdges(uint8_t* input){
    for(unsigned i=0;i<41;++i)if(i!=15)input[i*0x40+0x3C]=uint8_t(input[i*0x40+0x3C]&~PressEdge);
}
// The owner's samples are late (a hitch on either machine or the link): the copy stands still, but keeps the buttons it
// holds for this long. Letting go of them at once lowered its gun for two updates, and the shot its owner fired meanwhile
// came with the gun down and never happened on the host (twin shots_client).
constexpr uint32_t kStallHoldMs=1000;
// Then it lets go of the trigger, and of the aim only this much later: let go of together, the bolt gun its owner had charged never
// fired on the host (twin weapon_boltgun_client behind 1.5 s without a link, 0.10.15 too).
constexpr uint32_t kStallAimMs=kStallHoldMs+600;
constexpr unsigned kTriggerSlots[2]={11,14};
inline void StandStill(uint8_t* input){
    StoreFloat(input,0xA7C,0);StoreFloat(input,0xAC0,0);StoreFloat(input,0x2944,0);input[0x294D]=0;
    ConsumePressEdges(input);
}
// reload_weapon (action 16) is the game's "take all" button too (DATA\INPUT.XML), and what lights a flare and starts a medkit
// (Flare_Held, small_medikit_held: MonitorActionMap.on_pressed_reload). For the player pressing it the monitor ignores it while a UI is
// open (1A8AA7: 376530). The partner's copy has no UI: taking everything out of a container with a flare in the hand lit the copy's. Such a press is not told to it, from the moment the UI is open until the button is let go.
constexpr unsigned kReloadSlot=16;
// hud_menu (action 38): on a keyboard the map's key is read from the gameplay map alone (42D660 +9BC), so it stays when the map's viewer is made neutral, or Tab opens the map
// and never closes it. No player action reads it.
constexpr unsigned kMapSlot=38;
struct UiPress {
    bool latched=false;
    bool Owns(bool uiOpen,uint8_t action){const bool owns=latched||uiOpen;latched=uiOpen||(latched&&(action&3));return owns;}
};
struct Consumer {
    uint32_t sequence=0, acceptedMs=0, graceMs=kMovementLeaseMs;
    float heading=0;
    bool presenting=false;
    // leaseMs: the movement lease of the sample being consumed (>= 250 ms).
    bool ApplyNew(uint8_t* input,const Frame& f,uint32_t generation,uint32_t now,bool active,
                  uint32_t maxAgeMs=kMovementLeaseMs,uint32_t leaseMs=kMovementLeaseMs){
        if(!active || !Valid(f,generation,now,maxAgeMs)){Neutral(input);presenting=false;return false;}
        // Repeated service updates must not re-inject a consumed press edge.
        if(sequence && static_cast<int32_t>(f.sequence-sequence)<=0){
            // A duplicate with a rewritten timestamp cannot keep the last
            // accepted native input held indefinitely. Age accepted state,
            // not a rejected packet. Keep the sequence watermark after stop.
            if(now-acceptedMs>graceMs){Neutral(input);presenting=false;}
            return false;
        }
        // A late ordered edge (window wider than the movement lease) starts its
        // duplicate grace when it is applied: measured from its old capture, the
        // very next duplicate service update would neutralize the held state it
        // just applied. Movement samples age from capture, for their own lease.
        sequence=f.sequence;acceptedMs=maxAgeMs>leaseMs?now:f.capturedMs;graceMs=leaseMs;heading=f.heading;
        presenting=f.enabled!=0;Apply(input,f);return true;
    }
    // No fresh sample, but the last one was consumed less than kStallAimMs ago (without the trigger from kStallHoldMs on). False: nothing to hold.
    bool Stall(uint8_t* input,uint32_t now){
        if(!sequence||!presenting||now-acceptedMs>kStallAimMs)return false;
        StandStill(input);if(now-acceptedMs>kStallHoldMs)for(auto i:kTriggerSlots)input[i*0x40+0x3C]=0x10;return true;
    }
};
// A bounded local event inbox, not a wire format. Keep the native bit0 samples
// instead of inferring pressed/held meanings from sparsely polled flag bytes.
// Captured target identity travels with every sample and is revalidated by the
// native consumer. A later neutral frame must not erase an admitted sample.
template<class Target,unsigned Capacity=16> struct PairedInbox {
    static_assert(Capacity>0);
    struct Event {Frame frame{};Target target{};};
    Event events[Capacity]{};
    uint32_t sequence=0,dropped=0;
    unsigned head=0,count=0;
    void Clear(){head=0;count=0;} // Preserve the replay watermark.
    void Expire(uint32_t generation,uint32_t now){
        // A producer pause must not let dead samples consume the whole inbox
        // and reject fresh input before the next native consumer visit.
        unsigned kept=0;
        for(unsigned i=0;i<count;++i){
            const auto event=events[(head+i)%Capacity];
            if(Valid(event.frame,generation,now)&&event.frame.enabled){
                events[(head+kept)%Capacity]=event;++kept;
            }else ++dropped;
        }
        count=kept;
    }
    bool Push(const Frame& f,const Target& target,uint32_t generation,uint32_t now,bool active){
        if(!Valid(f,generation,now)){Clear();return false;}
        if(sequence&&static_cast<int32_t>(f.sequence-sequence)<=0){
            if(!active||!f.enabled)Clear();
            return false;
        }
        sequence=f.sequence;
        if(!active||!f.enabled){Clear();return false;}
        Expire(generation,now);
        if(!((f.actions[15]|f.actions[12])&1))return false;
        if(count==Capacity){++dropped;return false;}
        events[(head+count)%Capacity]={f,target};++count;return true;
    }
    bool Pop(uint32_t generation,uint32_t now,bool active,Event& out){
        out={};
        if(!active){Clear();return false;}
        while(count){
            auto event=events[head];head=(head+1)%Capacity;--count;
            if(Valid(event.frame,generation,now)&&event.frame.enabled){out=event;return true;}
            ++dropped;
        }
        return false;
    }
};
}
