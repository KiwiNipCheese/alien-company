#pragma once
#include <cstdint>
#include <string>
// Whose hands an action works on. Retail AI.exe dde66521..., RVAs.
//
// Three calls of a player's actions mean "the player" and take players[0], this machine's own one, without asking who acts:
//   3D8790  the jack comes out for a swing (3D7930 on the weapon controller, body+1100). The swing in the air 27B720, a hit 268670 and
//           268AF0, the takedowns 26DF00, 270410, 270C30, a breakout 26E3F0.
//   3D5C10  a grab puts the weapon away (3D4E40): 26F7F0, 275560, 275F10.
//   3D8920  what was out before a grab or a swing comes back (3D7B10): 24A420, 259320, 259490, 25F800.
// The partner's copy runs the same actions here. Every swing of the partner therefore swapped this player's own weapon for the jack and put
// it away a quarter of a second later, and the copy struck with nothing: its jack came by the
// equipment lane afterwards, whose select (3D7860 -> 3C3980) asks the arms for "holster" (43A850(10)). That broke the swing off after 0.9 s
// of its 2 s, and the jack hung at the copy's hip instead of being held up (arms state 1 idle, its owner's 13 meleeing, then 4 holding).
// Now a swing of the copy takes the copy's own jack out, as 3D8790 does it for the player, and the two others leave this player alone.
namespace aimp { namespace copy_weapon {
constexpr uint32_t SwingReturn=0x27BA3B;     // 27B720: ESI is its target there, EDI the input service of the one who strikes (+24 = body)
// The one who acts is the copy. At every other caller ESI is the action (+4 = body), at 26F8F3 the body itself.
template<class Read32> bool AskedByCopy(uintptr_t copy,uint32_t returnRva,uintptr_t esi,uintptr_t edi,Read32 word){
    if(!copy)return false;
    if(returnRva==SwingReturn)return edi&&word(edi+0x24)==copy;
    return esi&&(esi==copy||word(esi+4)==copy);
}
// 38EAF0: which weapon is remembered to come back after the jack: a firearm, and only while none is remembered.
inline bool Remembers(int32_t remembered,uint32_t slot){return remembered<0&&(slot==0||slot==1||slot==4||slot==5);}
}
void CopyWeaponGateInstall(uintptr_t base);
std::string CopyWeaponGateJson();
}
