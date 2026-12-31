#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// The player's own help keys ([debug] player_keys; game/player_keys.h): the rules, without a native call. Tested by tools/test_player_keys.cpp.
namespace aimp::player_keys {
enum class Key : uint8_t {GoTo,Bring,Fly,Back,Heal,Count};      // Ctrl+F5 .. Ctrl+F9, in this order
constexpr unsigned kKeys=unsigned(Key::Count);
inline const char* Name(Key k){constexpr const char* n[]={"teleport","bring","fly","back","heal"};return unsigned(k)<kKeys?n[unsigned(k)]:"none";}
inline int Find(const char* name){for(unsigned i=0;i<kKeys;++i)if(name&&!std::strcmp(name,Name(Key(i))))return int(i);return -1;}

// A press counts on the key's way down, with Ctrl held and the game in front. What is held while the game comes to the front was never pressed in it.
struct Edges {
    bool down[kKeys]{true,true,true,true,true};
    uint32_t Step(bool front,bool ctrl,bool alt,const bool (&now)[kKeys]){
        uint32_t fired=0;
        for(unsigned i=0;i<kKeys;++i){if(front&&ctrl&&!alt&&now[i]&&!down[i])fired|=1u<<i;down[i]=!front||now[i];}
        return fired;}
};

inline bool Point(const float p[3]){for(unsigned i=0;i<3;++i)if(!std::isfinite(p[i])||std::fabs(p[i])>90000.f)return false;return true;}
inline float Flat(const float a[3],const float b[3]){return std::hypot(a[0]-b[0],a[2]-b[2]);}
inline float Apart(const float a[3],const float b[3]){const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}

// --- where the player stood quietly --------------------------------------------------------------
// Calm for kCalmMs and at one height: on a floor, not falling and not on a stair's edge.
struct Quiet {
    static constexpr uint32_t kCalmMs=300,kEveryMs=1000;static constexpr float kLevelM=.08f;
    uint32_t since=0,noted=0;float height=0;bool any=false,ever=false;
    // True: note this place now.
    bool Step(bool calm,const float at[3],uint32_t now){
        if(!calm||!Point(at)){any=false;return false;}
        if(!any||std::fabs(at[1]-height)>kLevelM){any=true;since=now;height=at[1];return false;}
        if(uint32_t(now-since)<kCalmMs||(ever&&uint32_t(now-noted)<kEveryMs))return false;
        noted=now;ever=true;return true;}
};
struct Place {float at[3]{};uint32_t ms=0,number=0;bool mesh=false;};        // mesh: on the level's walkable floor; outside the walls there is none
struct Places {
    static constexpr unsigned kMany=64;static constexpr float kApartM=1.f,kAwayM=1.5f,kFurtherM=3.f;
    static constexpr uint32_t kAgainMs=8000,kMeshMs=120000;
    Place p[kMany];unsigned count=0,next=0;uint32_t numbers=0;
    bool going=false;Place last;uint32_t pressed=0;       // the press before: the next one within kAgainMs goes further back
    void Reset(){count=next=0;going=false;}
    const Place& Newest(unsigned age) const {return p[(next+kMany-1-age)%kMany];}      // age < count
    void Note(const float at[3],bool mesh,uint32_t now){
        if(!Point(at))return;
        if(count){auto& n=p[(next+kMany-1)%kMany];if(Apart(n.at,at)<kApartM&&n.mesh==mesh){n.ms=now;n.number=++numbers;std::memcpy(n.at,at,12);return;}}
        auto& n=p[next];std::memcpy(n.at,at,12);n.ms=now;n.number=++numbers;n.mesh=mesh;next=(next+1)%kMany;if(count<kMany)++count;}
    // Where this press goes from `here`. False: nowhere.
    // The first one: the newest place that is not where the player is anyway. One off the walkable floor may be the wrong side of a wall: a place on it
    // of the last two minutes is taken instead. The ones after it: each time an older place, some metres on.
    bool Go(const float here[3],uint32_t now,Place& out){
        const bool again=going&&uint32_t(now-pressed)<=kAgainMs;int found=-1;
        for(unsigned a=0;a<count;++a){const Place& c=Newest(a);
            if(again?int32_t(c.number-last.number)>=0||Apart(c.at,last.at)<kFurtherM:Apart(c.at,here)<kAwayM)continue;
            if(c.mesh){if(found<0||uint32_t(now-c.ms)<=kMeshMs)found=int(a);break;}
            if(found<0)found=int(a);}
        if(found<0&&!again&&count)found=0;
        if(found<0)return false;
        out=last=Newest(unsigned(found));going=true;pressed=now;return true;}
    // The newest one on the walkable floor that is no older than this; mesh false: any.
    bool Latest(uint32_t now,uint32_t maxMs,bool mesh,Place& out) const {
        for(unsigned a=0;a<count;++a){const Place& c=Newest(a);if((mesh&&!c.mesh)||uint32_t(now-c.ms)>maxMs)continue;out=c;return true;}
        return false;}
};

// --- flying through walls ------------------------------------------------------------------------
constexpr float kFlyMps=5.f,kFastMps=16.f,kLowestM=-450.f;      // the engine takes a body away at -500 (4031B0)
struct Move {float right=0,up=0,forward=0;bool fast=false;};    // each -1..1
// The view: (sin yaw cos pitch, sin pitch, cos yaw cos pitch). Up and down are the world's.
inline void Velocity(const Move& m,float yaw,float pitch,float v[3]){
    v[0]=v[1]=v[2]=0;
    if(!std::isfinite(m.right)||!std::isfinite(m.up)||!std::isfinite(m.forward)||!std::isfinite(yaw)||!std::isfinite(pitch))return;
    const float s=std::sin(yaw),c=std::cos(yaw),f=std::cos(pitch);
    v[0]=m.forward*s*f+m.right*c;v[1]=m.forward*std::sin(pitch)+m.up;v[2]=m.forward*c*f-m.right*s;
    const float n=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]),k=(m.fast?kFastMps:kFlyMps)/(n>1?n:1.f);for(unsigned i=0;i<3;++i)v[i]*=k;}
inline void Fly(float at[3],const float v[3],float seconds){
    if(!(seconds>0))return;if(seconds>.1f)seconds=.1f;
    float to[3];for(unsigned i=0;i<3;++i)to[i]=at[i]+v[i]*seconds;
    if(to[1]<kLowestM&&to[1]<at[1])to[1]=at[1]<kLowestM?at[1]:kLowestM;if(Point(to))std::memcpy(at,to,12);}

// The partner's body after its owner who flies: no walk, no floor, no wall. Its owner's samples come 40 times a second, the frames more often.
inline void Follow(const float from[3],const float owner[3],float seconds,float out[3]){
    float k=seconds>0?seconds*14.f:0.f;if(k>1||Apart(from,owner)>6.f)k=1;for(unsigned i=0;i<3;++i)out[i]=from[i]+(owner[i]-from[i])*k;}

// --- setting a player down -----------------------------------------------------------------------
// It hangs at the place until a floor is seen there (a part of the level that still loads has none), then it is let go and watched for a moment.
struct Setting {
    enum class Is : uint8_t {Idle,Holds,Watches,Stands,Fell};
    static constexpr uint32_t kLeastMs=250,kMostMs=4000,kWatchMs=900;static constexpr float kFellM=1.25f;
    Is is=Is::Idle;float to[3]{};uint32_t at=0;
    void Begin(const float place[3],uint32_t now){std::memcpy(to,place,12);at=now;is=Is::Holds;}
    Is Step(const float root[3],bool floor,uint32_t now){
        const uint32_t spent=now-at;
        if(is==Is::Holds&&((floor&&spent>=kLeastMs)||spent>=kMostMs)){is=Is::Watches;at=now;}
        else if(is==Is::Watches){if(root[1]<to[1]-kFellM)is=Is::Fell;else if(spent>=kWatchMs)is=Is::Stands;}
        return is;}
    bool Busy() const {return is==Is::Holds||is==Is::Watches;}
};
// Room to stand beside a body without the walkable floor's help: nothing between the two at the knee and at the chest, and a floor there.
// ray(from, to, part): true with `part` (0..1) when something is in the way.
template<class Ray> bool Beside(const float body[3],float yaw,Ray ray,float out[3]){
    for(const float radius:{1.3f,.9f})for(unsigned k=0;k<8;++k){
        const float a=yaw+3.14159265f+float((k+1)/2)*(k&1?1.f:-1.f)*.78539816f,x=body[0]+std::sin(a)*radius,z=body[2]+std::cos(a)*radius;float part=1;bool free=true;
        for(const float up:{.45f,1.2f}){const float from[3]={body[0],body[1]+up,body[2]},to[3]={x,body[1]+up,z};if(ray(from,to,part))free=false;}
        if(!free)continue;
        const float top[3]={x,body[1]+1.2f,z},low[3]={x,body[1]-.8f,z};if(!ray(top,low,part))continue;
        const float y=top[1]+(low[1]-top[1])*part;if(y-body[1]>.6f)continue;
        out[0]=x;out[1]=y;out[2]=z;return true;}
    return false;}

// --- the words -----------------------------------------------------------------------------------
enum class Why : uint8_t {Ok,NoPartner,NoPlayer,Down,Scene,Held,Hidden,Screen,Busy,NoFloor,Off,NoPlace,Loading,GameOver,Failed,Count};
// To this player about itself.
inline const char* Said(Why w){switch(w){
    case Why::NoPartner:return "Your friend is not here.";case Why::NoPlayer:return "There is no player to move yet.";case Why::Down:return "You are down. Ctrl+F9 gets you up.";
    case Why::Scene:return "You are in a scene. Try again when it is over.";case Why::Held:return "Something holds you. Try again when it lets go.";
    case Why::Hidden:return "Leave your hiding place first.";case Why::Screen:return "Close the menu first.";case Why::Busy:return "Not now. Try again in a moment.";
    case Why::NoFloor:return "There is no floor where your friend is.";case Why::Off:return "Your friend has these keys switched off.";
    case Why::NoPlace:return "No older safe place is known.";case Why::Loading:return "The level is loading. Try again in a moment.";
    case Why::GameOver:return "Game over: the last save loads.";case Why::Failed:return "That did not work. Try again.";default:return "";}}
// To the one who asked, about the partner.
inline const char* Answered(Why w){switch(w){
    case Why::Ok:return "Your friend comes to you.";case Why::Down:return "Your friend is down. Ctrl+F9 gets them up.";case Why::Scene:return "Your friend is in a scene. Try again when it is over.";
    case Why::Held:return "Something holds your friend. Try again when it lets go.";case Why::Hidden:return "Your friend hides. They have to come out first.";
    case Why::Screen:return "Your friend has a menu open.";case Why::NoFloor:return "There is no floor beside you for your friend.";case Why::Off:return "Your friend has these keys switched off.";
    case Why::GameOver:return "Game over: the last save loads.";default:return "Your friend's game cannot do that now. Try again.";}}

// --- the message ---------------------------------------------------------------------------------
// PKY1, reliable. Each game moves only its own player; health and who is down are the host's.
constexpr uint32_t kMagic=0x31594B50;constexpr unsigned kBytes=16;        // "PKY1"
constexpr uint32_t kAnswerMs=4000,kFliesEveryMs=1000,kFliesMs=3500,kLandsMs=700,kSayMs=4000;
enum class Kind : uint8_t {Bring=1,Heal=2,Answer=3,Flies=4};
struct Message {Kind kind=Kind::Bring;Why why=Why::Ok;Kind of=Kind::Bring;bool on=false;uint32_t serial=0;};
inline bool Valid(const Message& m){
    if(!m.serial||unsigned(m.kind)<1||unsigned(m.kind)>4||unsigned(m.why)>=unsigned(Why::Count))return false;
    if(m.kind==Kind::Answer)return (m.of==Kind::Bring||m.of==Kind::Heal)&&!m.on;
    return m.why==Why::Ok&&m.of==Kind::Bring&&(m.kind==Kind::Flies||!m.on);}
inline unsigned Encode(const Message& m,uint8_t* out,unsigned capacity){
    if(!out||capacity<kBytes||!Valid(m))return 0;
    std::memset(out,0,kBytes);std::memcpy(out,&kMagic,4);out[4]=1;out[5]=uint8_t(m.kind);out[6]=uint8_t(m.why);out[7]=uint8_t(uint8_t(m.of)|(m.on?0x80:0));
    std::memcpy(out+8,&m.serial,4);return kBytes;}
inline bool Is(const uint8_t* in,unsigned size){return in&&size>=4&&!std::memcmp(in,"PKY1",4);}
inline bool Decode(const uint8_t* in,unsigned size,Message& out){
    if(!Is(in,size)||size!=kBytes||in[4]!=1||in[12]||in[13]||in[14]||in[15])return false;
    Message m;m.kind=Kind(in[5]);m.why=Why(in[6]);m.of=Kind(in[7]&0x7F);m.on=(in[7]&0x80)!=0;std::memcpy(&m.serial,in+8,4);
    if(!Valid(m))return false;out=m;return true;}
}
