#pragma once
#include "game/player_npc_request.h"

namespace aimp {
enum class FullBodyAppearance { Ellen, Samuels, Ricardo, Taylor, Automatic };
struct FullBodyAssets { const char* name; uint32_t displayTemplate; uint32_t animation; uint32_t skeleton; };
constexpr uint32_t AppearanceHash(const char* s) {
    uint32_t h=2166136261u;
    while(*s) h=(h^static_cast<uint8_t>(*s++))*16777619u;
    return h;
}
inline bool GetFullBodyAssets(FullBodyAppearance appearance, FullBodyAssets& assets) {
    switch(appearance) {
    case FullBodyAppearance::Ellen:
        assets={"E_RIPLEY",0xD9A16D5B,AppearanceHash("E_RIPLEY"),AppearanceHash("E_RIPLEY")};return true;
    case FullBodyAppearance::Samuels:
        assets={"SAMUELS",0xC03257C5,AppearanceHash("SAMUELS"),AppearanceHash("SAMUELS")};return true;
    case FullBodyAppearance::Ricardo:
        assets={"RICARDO",0x43CE0A75,AppearanceHash("RICARDO"),AppearanceHash("RICARDO")};return true;
    case FullBodyAppearance::Taylor:
        // BSP_TORRENS DisplayModel:TAYLOR, not the distinct TAYLOR_GP rig.
        assets={"TAYLOR",0x6D1DCF62,AppearanceHash("TAYLOR"),AppearanceHash("TAYLOR")};return true;
    default:return false;
    }
}
// Pre-spawn request values, never live asset/animation pointers. The caller must
// resolve assets.displayTemplate in the CURRENT registry before submitting it as
// RequestCreate's entityId. Native instantiation owns loading and acknowledgement.
// Missing resources are NOT repaired by changing model indices from another level.
inline bool PrepareFullBodyRequest(const uint8_t (&source)[0xF0], uint8_t (&output)[0xF0],
                                  uint32_t id, FullBodyAppearance appearance,
                                  bool templateAvailable) {
    FullBodyAssets assets{};
    uint32_t anim=0,tree=0,low=0,high=0;
    memcpy(&anim,source+0x14,4);memcpy(&tree,source+0x18,4);
    memcpy(&low,source+0x20,4);memcpy(&high,source+0x24,4);
    if(!id || !templateAvailable || !GetFullBodyAssets(appearance,assets) ||
       !source[0x4C] || anim!=AppearanceHash("1ST_PERSON") ||
       tree!=AppearanceHash("HUMANOID") || low!=AppearanceHash("FEMALEFP") ||
       high!=AppearanceHash("FEMALEFP"))return false;
    PreparePlayerNpcRequest(source,output,id);
    memcpy(output+0x14,&assets.animation,4);
    memcpy(output+0x20,&assets.skeleton,4);
    memcpy(output+0x24,&assets.skeleton,4);
    return true;
}
}
