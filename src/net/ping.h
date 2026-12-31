#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
// "Look there" ([net] ping): one key marks what a player looks at, for both players, for six seconds: a place, or an enemy, which the mark then follows.
//   press       Present thread, only with the game in front (PingPoll): [net] ping_key and [net] ping_pad
//   aim         game thread, 52CE20 frame pass (PingPhase): a ray of the engine (3EBAB0) from the camera; a character close to it and in front of the wall wins
//   to partner  PNG1, reliable; a partner without it drops the message (session.cpp, unknown header)
//   shown       over the finished picture, through walls (render/debug_renderer.cpp), and as a cross on each player's motion tracker (tracker_partner.cpp)
//   heard       a sound of the menus, on both PCs: no stimulus, no NPC hears it
// One mark per player, the newest. The host's are amber, the friend's blue, on both PCs. Nothing of it touches the world.
namespace aimp { namespace ping {
constexpr uint32_t kMagic=0x31474E50,kBytes=40;           // "PNG1"
constexpr uint32_t kShownMs=6000,kFadeMs=1000,kGapMs=250; // one press each kGapMs at most, on either side
constexpr float kReachM=60.f,kBesideM=0.45f,kBehindM=0.6f,kMaxCoordinate=100000.f;
constexpr uint32_t kHostColor=0xFFB040,kFriendColor=0x40B0FF;
struct Mark {uint32_t sequence=0;float at[3]{};uint32_t name[2]{};};   // name: the character's script pair, the same on both PCs; 0,0 = a place
inline bool Valid(const Mark& m){for(const float v:m.at)if(!std::isfinite(v)||std::fabs(v)>kMaxCoordinate)return false;return m.sequence!=0;}
inline unsigned Encode(const Mark& m,uint8_t* out,unsigned capacity){
    if(!out||capacity<kBytes||!Valid(m))return 0;
    std::memset(out,0,kBytes);const uint32_t head[2]={kMagic,1};std::memcpy(out,head,8);
    std::memcpy(out+8,&m.sequence,4);std::memcpy(out+12,m.at,12);std::memcpy(out+24,m.name,8);return kBytes;}
inline bool Is(const uint8_t* in,unsigned size){return in&&size>=4&&!std::memcmp(in,"PNG1",4);}
inline bool Decode(const uint8_t* in,unsigned size,Mark& out){
    uint32_t version=0,rest[2]{};if(!Is(in,size)||size!=kBytes)return false;
    std::memcpy(&version,in+4,4);std::memcpy(rest,in+32,8);if(version!=1||rest[0]||rest[1])return false;
    Mark m;std::memcpy(&m.sequence,in+8,4);std::memcpy(m.at,in+12,12);std::memcpy(m.name,in+24,8);if(!Valid(m))return false;out=m;return true;}
// How far along the ray (unit direction) it passes a body standing at `root`, if within kBesideM of it; negative: it does not.
inline float Passes(const float eye[3],const float dir[3],const float root[3],float limit){
    float best=-1,bestBeside=kBesideM;
    for(float up=0.2f;up<=1.8f;up+=0.2f){
        const float d[3]={root[0]-eye[0],root[1]+up-eye[1],root[2]-eye[2]};const float along=d[0]*dir[0]+d[1]*dir[1]+d[2]*dir[2];
        if(!(along>0.3f)||along>limit)continue;
        const float beside2=d[0]*d[0]+d[1]*d[1]+d[2]*d[2]-along*along,beside=beside2>0?std::sqrt(beside2):0;
        if(beside<bestBeside){bestBeside=beside;best=along;}}
    return best;}
inline float Alpha(uint32_t ageMs){return ageMs>=kShownMs?0.f:ageMs>kShownMs-kFadeMs?float(kShownMs-ageMs)/kFadeMs:1.f;}
// Keys: a letter or digit, or mouse3, mouse4, mouse5, f1..f12; several with commas. 0: none.
inline uint32_t Key(const std::string& k){
    if(k.size()==1){const char c=k[0];if(c>='a'&&c<='z')return uint32_t(c-'a'+'A');if((c>='A'&&c<='Z')||(c>='0'&&c<='9'))return uint32_t(c);return 0;}
    if(k=="mouse3")return 4;if(k=="mouse4")return 5;if(k=="mouse5")return 6;
    if((k.size()==2||k.size()==3)&&(k[0]=='f'||k[0]=='F')){unsigned n=0;for(size_t i=1;i<k.size();++i){if(k[i]<'0'||k[i]>'9')return 0;n=n*10+unsigned(k[i]-'0');}return n>=1&&n<=12?0x6F+n:0;}
    return 0;}
inline unsigned Keys(const std::string& list,uint32_t out[4]){
    unsigned n=0;std::string k;for(size_t i=0;i<=list.size();++i){const char c=i<list.size()?list[i]:',';if(c==' ')continue;
        if(c!=','){k+=c;continue;}if(const auto v=Key(k);v&&n<4)out[n++]=v;k.clear();}
    return n;}
// XInput's button bits. 0: none.
inline uint16_t Pad(const std::string& k){
    struct Row {const char* name;uint16_t bit;};static constexpr Row rows[]={{"dpad_up",1},{"dpad_down",2},{"dpad_left",4},{"dpad_right",8},{"lstick",0x40},{"rstick",0x80},{"lb",0x100},{"rb",0x200},{"a",0x1000},{"b",0x2000},{"x",0x4000},{"y",0x8000}};
    for(const auto& r:rows)if(k==r.name)return r.bit;return 0;}
// Seven segments of a digit: top, upper left, upper right, middle, lower left, lower right, bottom.
inline uint8_t Segments(unsigned digit){constexpr uint8_t s[]={0x77,0x24,0x5D,0x6D,0x2E,0x6B,0x7B,0x25,0x7F,0x6F};return digit<10?s[digit]:0;}
struct Shown {bool host=false,enemy=false;float at[3]{},alpha=0;uint32_t color=0;};
}
void PingInstall(uintptr_t base);
void PingPoll();                                                              // Present thread, every frame
void PingPhase(uintptr_t base,void* manager,unsigned mode);                   // game thread, frame pass
void PingTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool ready);   // Session tick
bool PingReceive(uint64_t sender,const uint8_t* data,unsigned size);
unsigned PingShown(ping::Shown out[2]);                                       // any thread: what is marked now
bool PingScreenOpen();                                                        // a screen has this player's buttons: the map, a menu, a device's own screen
void PingTwinPress();                                                         // twin only: twin-mark
std::string PingJson();
}
