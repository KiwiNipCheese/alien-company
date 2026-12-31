#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
// The partner on this player's motion tracker ([spawn] tracker_partner, tracker_partner_look). Retail AI.exe dde66521..., RVAs.
//
// The tracker is the UI screen "SCANNER" (T, vtable EFC910). Every frame 43D0B0 gathers its contacts: every character that moves, the partner's
// copy like any enemy. While the tracker is up 431E40 draws them and takes the NEAREST OF ALL for the number on the screen, the beep, the distance and
// direction the sound engine is told, and "something came into range" (431D90). The beep comes back from the screen's own script (4467D0) and is what
// the NPCs hear. So the partner's row is not active while 431E40 runs: all of that follows the others, and with nobody else there is no beep and no noise.
// Then the row is active again and the partner is drawn by this module, on one of the 40 elements of the screen the game made for a trail it
// never shows (mc.blip_holder_mc, children 0..39 "mcMinorBlip"; 40..47 are its eight blips). No game file is changed.
namespace aimp { namespace tracker_partner {
enum class Mode:uint32_t{Mark,Quiet,Show,Hide};      // mark: seen as the partner, never beeps; quiet: looks like any contact, never beeps; show: as in retail; hide: not on it
enum class Look:uint32_t{Ring,Blip};                 // of mark: a ring that stands still, or the game's own dot in another colour
constexpr const char* kModes[]={"mark","quiet","show","hide"},*const kLooks[]={"ring","blip"};
inline bool ParseMode(const char* text,Mode& out){for(uint32_t i=0;i<4;++i)if(!std::strcmp(text,kModes[i])){out=Mode(i);return true;}return false;}
inline bool ParseColor(const char* text,uint32_t& out){uint32_t v=0;unsigned n=0;for(;text[n];++n){const char c=text[n];const int d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;if(d<0||n>5)return false;v=v*16+uint32_t(d);}if(n!=6)return false;out=v;return true;}
inline bool ParseLook(const char* text,Look& out){for(uint32_t i=0;i<2;++i)if(!std::strcmp(text,kLooks[i])){out=Look(i);return true;}return false;}
// T
constexpr uint32_t kMovie=0x8,kRoot=0x68,kAt=0xD0,kAhead=0xF0,kAllFade=0x100,kTurned=0x10B,kFades=0x10E,kRange=0x11C,kFadeFrom=0x120,kContacts=0x170,kUp=0x1378;
constexpr unsigned kRows=36,kStride=0x80;
// a row
constexpr uint32_t kName=0x20,kSteps=0x30,kTimes=0x60,kRowFade=0x6C,kAlien=0x70,kActive=0x71,kEntered=0x72,kLeft=0x73,kInRange=0x74,kVent=0x76,kSoundPause=0x78;
constexpr uint32_t kHoldMs=700;                      // a partner that just stopped stays on the screen that long: no flicker around the 0.04 m/s of the game
constexpr float kLevelM=9.f,kHalfPixels=123.f;       // DC7280; the screen's X_WIDTH / 2
struct View {float at[3]{},ahead[3]{},range=0,fadeFrom=0,allFade=0;int32_t more=0;bool turned=false,fades=false;};   // more: [12423D8]
struct Spot {float x=0,y=0,strength=0,metres=0;};    // x, y: -1..1, right and down
// movedAt: 0 = never; it may be a millisecond ahead of now.
inline bool Held(uint32_t movedAt,uint32_t now){return movedAt&&(now-movedAt<=kHoldMs||movedAt-now<=1);}
// How fast the game takes this row to be (43D0B0: the last three steps over their times; a contact from 0.04 m/s on).
inline float Speed(const float steps[12],const float times[3]){
    float sum[3]{},time=times[0]+times[1]+times[2];for(unsigned i=0;i<3;++i)sum[i]=steps[i]+steps[4+i]+steps[8+i];
    return time>0?std::sqrt(sum[0]*sum[0]+sum[1]*sum[1]+sum[2]*sum[2])/time:0;}
// Where 431E40 would put it; false: not in range.
inline bool Place(const View& v,const float where[3],float rowFade,Spot& out){
    float d[3];for(unsigned i=0;i<3;++i){d[i]=where[i]-v.at[i];if(!std::isfinite(d[i])||!std::isfinite(v.ahead[i]))return false;}
    out={};out.metres=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
    if(!(v.range>0)||out.metres>v.range+float(v.more)||std::fabs(d[1])>kLevelM)return false;
    float fade=rowFade+v.allFade;
    if(out.metres>=v.range)fade=1;else if(out.metres>v.fadeFrom)fade+=(out.metres-v.fadeFrom)/(v.range-v.fadeFrom);
    if(!v.fades)fade=0;
    out.strength=1-fade;if(!(out.strength>0))out.strength=0;
    out.x=(v.turned?d[0]:v.ahead[2]*d[0]-v.ahead[0]*d[2])/v.range;
    out.y=-(v.turned?d[2]:v.ahead[0]*d[0]+v.ahead[1]*d[1]+v.ahead[2]*d[2])/v.range;
    return out.x>=-1&&out.x<=1&&out.y>=-1&&out.y<=1;
}
}
void TrackerPartnerInstall(uintptr_t base);
std::string TrackerPartnerJson();
// Twin only: twin-tracker:<mark|quiet|show|hide>[,<ring|blip>[,<RRGGBB>]]
const char* TrackerPartnerTwinCommand(const std::string& command);
}
