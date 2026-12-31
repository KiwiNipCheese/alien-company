#pragma once
#include <cstdint>

// What keeps a player's body: body+297 is set by a grab, and by three things a player does with its hands while it walks on as it likes. AI.exe:
// EAB7A0 ACT_SECONDARY_RELOAD_FP (26BAD0; 2.67 s, an emptied revolver 3.35 s), EACD30 ACT_PLAYER_ACTIVATE_READY_ITEM (273450; a medkit 3.7 s, a flare is
// lit) and EACDA8 ACT_PLAYER_PLACE_READY_ITEM (2727A0) set it when they begin and clear it when they are destroyed (24E020, 25AB30, 25AC80); every other
// writer is the attacker of a grab. Retail reads it for the pickup prompt, the save dialogue and one script node, never for walking. The mod took it for
// a grab and let go of the copy: it stood through every reload while its owner ran on, up to 13 m.
// Pure, tested offline (tools/test_full_player_remote.cpp).
namespace aimp::copy_hands {
constexpr uint32_t kReload=0xEAB7A0,kUse=0xEACD30,kPlace=0xEACDA8;
constexpr uint32_t kStands=0xEADC18,kWalks=0xEAC9D0;        // the legs' own actions, body+36C
constexpr uint32_t kActions=0x36C,kActionsEnd=0x3A0;        // the running actions, the legs' first
enum class Act : uint8_t { None, Reload, Use, Place };
// word(address): a dword of the game, 0 when unreadable. Works also while the action is marked finished: the byte goes with its destructor.
template<class Word> Act Running(uint32_t base,uint32_t body,Word word){
    for(uint32_t at=body+kActions+4;at<body+kActionsEnd;at+=4){const uint32_t action=word(at);if(!action||word(action+4)!=body)continue;
        const uint32_t kind=word(action)-base;
        if(kind==kReload)return Act::Reload;if(kind==kUse)return Act::Use;if(kind==kPlace)return Act::Place;}
    return Act::None;
}
// The byte is up because of the hands alone: the legs stand or walk by their own action. Anything else in the legs (a grab's victim, a break-out, a
// stagger, a fall, a death) holds the body as before.
template<class Word> bool HandsOnly(uint32_t base,uint32_t body,Word word){
    if(!(word(body+0x294)>>24))return false;
    const uint32_t legs=word(body+kActions),kind=legs?word(legs)-base:0;
    return (kind==kStands||kind==kWalks)&&Running(base,body,word)!=Act::None;
}
// Something has the body: it takes no steps of its own. follows: [net] copy_follows_busy.
template<class Word> bool Held(uint32_t base,uint32_t body,Word word,bool follows){
    return (word(body+0x294)>>24)!=0&&!(follows&&HandsOnly(base,body,word));
}
}