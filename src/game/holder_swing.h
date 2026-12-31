#pragma once
#include <cstdint>
#include <string>
// A blow at a Joe that holds the partner. Retail AI.exe dde66521..., RVAs.
//
// A melee swing starts in 27B720: it picks the target in front (27A290), and when that is an android (384D0: class 2 or 7) it asks the target's action
// (slot +70: only the Joe's grab EAE1B8 is one) whether it is holding somebody. If so it leaves at 27BA02 -> 27BC83: no jack, no swing, no sound. The stun
// baton's own action asks the same at 26B6A6 and gives up. With one player that is always this player's own grab. With two, the free one could shoot the
// Joe that held its friend but not strike it.
// Now the two questions "is it an android" are answered with no for a Joe whose victim is the OTHER player: the swing starts and is a hit like any other.
// The Joe does not counter it (2E5A90, npc_paired_native.cpp): it has its hands full.
namespace aimp { namespace holder_swing {
constexpr uint32_t kAsk=0x384D0,kGrab=0xEAE1B8;
constexpr uint32_t kSwingReturn=0x27B8E5;    // 27B720: esi the target, edi the input service of the one who strikes (+24 its body)
constexpr uint32_t kBatonReturn=0x26B6AB;    // 26B4A0: edi the target, esi the action (+4 its body)
// The body this Joe holds, 0: none.
template<class Read32> uint32_t Holds(uint32_t base,uint32_t joe,Read32 word){
    const uint32_t action=joe?word(joe+0x36C):0u;
    return action&&word(action)==base+kGrab&&word(action+4)==joe?word(action+0x44):0u;
}
// The question is asked for one player's swing at a Joe that holds the other one.
inline bool HoldsPartner(uint32_t held,uint32_t striker,uint32_t own,uint32_t copy){
    return held&&striker&&own&&copy&&held!=striker&&(striker==own||striker==copy)&&(held==own||held==copy);
}
// The partner is never a target (full_player_copy.cpp). It used to be found all the same when it was the nearest, and then the swing met nobody, a Joe in reach
// or not: beside a grab that is the usual case. So it is left out of the 18 places the choice goes through (27A290: container +4, 2C apart) and asked again.
constexpr unsigned kPlaces=18,kPlaceSize=0x2C;
template<class Read32,class Write32> unsigned Hide(uintptr_t container,uint32_t body,bool (&hidden)[kPlaces],Read32 word,Write32 put){
    unsigned n=0;
    for(unsigned i=0;i<kPlaces;++i){const uintptr_t at=container+4+i*kPlaceSize;hidden[i]=body&&word(at)==body;if(hidden[i]){put(at,0u);++n;}}
    return n;
}
template<class Read32,class Write32> void Show(uintptr_t container,uint32_t body,const bool (&hidden)[kPlaces],Read32 word,Write32 put){
    for(unsigned i=0;i<kPlaces;++i){const uintptr_t at=container+4+i*kPlaceSize;if(hidden[i]&&!word(at))put(at,body);}
}
// A gunshot at that Joe ([ownership] shot_frees_partner). A blow's receiver 3CD8A0 posts
// message 4 to the struck body (3A5AD0: {who struck, 0}), and its answer 378940 breaks off the action and staggers. While a grab lasts the two of it are registered
// under the grab itself (EAE1B8, receivers EAE168 at +60). A swing at it, B21, reaches 25EAB0: the held one is let go; the blow then lands and message 4 staggers
// the Joe. A bullet or pellets, B25 and B26, reach 25E470: the Joe's health, and it lets go when it dies, when the held player itself fired, or when a stunning
// weapon struck it. For the free player's gun the host takes the two steps of the blow after it: one way out.
constexpr uint32_t kMessage=0x3760C0,kMessageWords=20,kStaggerMessage=4;     // thiscall(body, 50 bytes; the kind at +40), ret 4
constexpr uint32_t kStagger=0x3A5AD0,kGrabTable=0xEAE168,kGrabSwing=0x25EAB0,kGrabHit=0x25E470;
// Ammunition of the revolver, the shotgun and the bolt gun (hit event +18). Not 6 the flamethrower, 22 a blow, 29 the baton, nor what is thrown.
inline bool Gun(uint16_t ammo){return ammo==0||ammo==1||ammo==25||ammo==4||ammo==5||ammo==9||ammo==27;}
enum class Shot:uint8_t {No,Dead,Stagger};
// before, after: the Joe's health around the shot's own receiver. holds: it still holds the partner now.
inline Shot AfterShot(uint16_t before,uint16_t after,bool holds){return after>=before?Shot::No:!after?Shot::Dead:holds?Shot::Stagger:Shot::No;}
}
void HolderSwingInstall(uintptr_t base);
bool HolderSwingHoldsPartner(uintptr_t joe,uintptr_t striker);      // with the option on
std::string HolderSwingJson();
}