#include "game/tracker_partner.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/full_player_copy.h"
#include "game/spectate_gate.h"
#include "net/ping.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
namespace aimp { namespace {
namespace tp=tracker_partner;
constexpr uintptr_t kScan=0x431E40,kUi=0x134A78C,kCapture=0x8E5B30,kMore=0x12423D8;
constexpr int kChild=39,kChildren=48;          // 39 the partner, 38 and 37 what the players marked (net/ping.h)
constexpr const char* kDone[]={"aimp_plain","aimp_ring","aimp_blip","aimp_cross"};      // the element's name says how it was made up; a new movie has new elements
using Scan=uint8_t(__fastcall*)(uint8_t*,void*);
uintptr_t image=0;Scan original=nullptr;bool installed=false;
std::atomic<uint32_t> mode{0},look{0},color{0x00C830};
struct Sign {int child=kChild;bool show=false;unsigned how=0;uint32_t rgb=0;tp::Spot spot;};
struct State {
    uint32_t pings=0;bool pingShown=false;
    uint32_t scans=0,contact=0,left=0,drawn=0,hidden=0,sounded=0,failed=0,at=0;bool up=false,down=false,shown=false,inRange=false,any=false;tp::Spot spot;char how[16]{};
    uint32_t others=0,movedAt=0;float othersM=0,speed=0;bool vent=false;char text[16]{},beat[16]{};      // twins only: the other contacts in range, the number on the screen, the loop that beeps
} state;
SRWLOCK lock=SRWLOCK_INIT;
template<class T> T Read(uintptr_t at,T none={}){T v=none;__try{v=*reinterpret_cast<const volatile T*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){v=none;}return v;}

// The UI library's own values (Scaleform GFx 4): interface, type, value. Interface: +08 release, +10 get, +14 set, +18 invoke.
struct alignas(8) Value {uintptr_t api=0;uint32_t type=0;union{double number;uint32_t word;const char* text;const char* const* managed;}v{0};uint32_t aux[2]{};};
static_assert(sizeof(Value)==0x18);
constexpr uint32_t kManaged=0x40,kKind=0x8F,kBool=2,kInt=3,kUInt=4,kNumber=5,kString=6,kDisplay=10;
template<class F> F Slot(const Value& o,uint32_t at){return *reinterpret_cast<F*>(*reinterpret_cast<uintptr_t*>(o.api)+at);}
bool Object(const Value& o){return o.api&&(o.type&kManaged);}
bool Display(const Value& o){return (o.type&kKind)==kDisplay;}
void Drop(Value& o){if(Object(o))Slot<void(__thiscall*)(uintptr_t,Value*,uint32_t)>(o,8)(o.api,&o,o.v.word);o=Value{};}
bool Get(const Value& o,const char* name,Value& out){Drop(out);return Object(o)&&Slot<bool(__thiscall*)(uintptr_t,uint32_t,const char*,Value*,bool)>(o,0x10)(o.api,o.v.word,name,&out,Display(o));}
bool Set(const Value& o,const char* name,const Value& x){return Object(o)&&Slot<bool(__thiscall*)(uintptr_t,uint32_t,const char*,const Value*,bool)>(o,0x14)(o.api,o.v.word,name,&x,Display(o));}
bool Call(const Value& o,const char* name,const Value* args,uint32_t n,Value& out){Drop(out);
    return Object(o)&&Slot<bool(__thiscall*)(uintptr_t,uint32_t,Value*,const char*,const Value*,uint32_t,bool)>(o,0x18)(o.api,o.v.word,&out,name,args,n,Display(o));}
Value Number(double x){Value v;v.type=kNumber;v.v.number=x;return v;}
Value Flag(bool x){Value v;v.type=kBool;v.v.word=x;return v;}
Value Text(const char* x){Value v;v.type=kString;v.v.text=x;return v;}
const char* String(const Value& x){return (x.type&kKind)!=kString?"":x.type&kManaged?*x.v.managed:x.v.text;}

struct Parts {Value mc,holder,count,element,name,inner,x,made;};
void DropAll(Parts& p){Drop(p.made);Drop(p.x);Drop(p.inner);Drop(p.name);Drop(p.element);Drop(p.count);Drop(p.holder);Drop(p.mc);}
void Tint(Parts& p,uint32_t rgb,bool white){
    if(Get(p.element,"transform",p.x)&&Get(p.x,"colorTransform",p.made)){
        Set(p.made,"redMultiplier",Number(white?1:((rgb>>16)&255)/255.));Set(p.made,"greenMultiplier",Number(white?1:((rgb>>8)&255)/255.));Set(p.made,"blueMultiplier",Number(white?1:(rgb&255)/255.));
        Set(p.x,"colorTransform",p.made);}
}
void MakeUp(Parts& p,unsigned how,uint32_t rgb){
    const Value first=Number(0);
    if(Call(p.element,"getChildAt",&first,1,p.inner)){
        Set(p.inner,"visible",Flag(how==0||how==2));
        const Value label=Text("20frame");if(how==0||how==2)Call(p.inner,"gotoAndPlay",&label,1,p.made);}
    if(Get(p.element,"graphics",p.x)){
        Call(p.x,"clear",nullptr,0,p.made);
        if(how==1){
            // On a dark ground of its own: a green ring is read over the green lines, and beside an enemy's dot, by its shape.
            const Value edge[]={Number(8),Number(0x000800),Number(0.8)},line[]={Number(4),Number(rgb),Number(1)},ring[]={Number(0),Number(0),Number(10)},
                dark[]={Number(0x000800),Number(0.55)},fill[]={Number(rgb),Number(1)},dot[]={Number(0),Number(0),Number(2.5)};
            Call(p.x,"beginFill",dark,2,p.made);Call(p.x,"lineStyle",edge,3,p.made);Call(p.x,"drawCircle",ring,3,p.made);Call(p.x,"endFill",nullptr,0,p.made);
            Call(p.x,"lineStyle",line,3,p.made);Call(p.x,"drawCircle",ring,3,p.made);
            Call(p.x,"beginFill",fill,2,p.made);Call(p.x,"drawCircle",dot,3,p.made);Call(p.x,"endFill",nullptr,0,p.made);}
        if(how==3){
            const Value line[]={Number(3),Number(rgb),Number(1)};Call(p.x,"lineStyle",line,3,p.made);
            for(const double s:{1.,-1.}){const Value from[]={Number(-7),Number(-7*s)},to[]={Number(7),Number(7*s)};Call(p.x,"moveTo",from,2,p.made);Call(p.x,"lineTo",to,2,p.made);}}}
    Tint(p,rgb,how!=2);
    Set(p.element,"name",Text(kDone[how]));
}
// Nothing here has a destructor: a fault inside the UI library ends in the __except of Draw.
bool Work(uint8_t* t,Parts& p,const Sign& sign,State& seen,bool measure){
    const bool show=sign.show;const unsigned how=sign.how;const uint32_t rgb=sign.rgb;const auto& s=sign.spot;
    const Value root=*reinterpret_cast<const Value*>(*reinterpret_cast<uintptr_t*>(t+tp::kRoot));
    if(measure){
        if(Get(root,"txt_distance",p.x)&&Get(p.x,"text",p.made))strncpy_s(seen.text,String(p.made),_TRUNCATE);
        if(Get(root,"mc_audioblip",p.x)&&Get(p.x,"currentLabel",p.made))strncpy_s(seen.beat,String(p.made),_TRUNCATE);}
    if(!Get(root,"mc",p.mc)||!Get(p.mc,"blip_holder_mc",p.holder)||!Get(p.holder,"numChildren",p.count)||(p.count.type&kKind)!=kInt||p.count.v.word!=kChildren)return false;
    const Value index=Number(sign.child);if(!Call(p.holder,"getChildAt",&index,1,p.element)||!Object(p.element))return false;
    if(!show)return Set(p.element,"visible",Flag(false));
    Get(p.element,"name",p.name);
    char want[32];_snprintf_s(want,sizeof(want),_TRUNCATE,"%s",kDone[how]);
    static uint32_t lastRgb[3]{};auto& last=lastRgb[(kChild-sign.child)%3];
    if(std::strcmp(String(p.name),want)||rgb!=last){MakeUp(p,how,rgb);last=rgb;}
    const bool drawn=how==1||how==3;const double size=drawn?1:1.177*s.strength;                // the game's own blip is that much larger than this element
    Set(p.element,"x",Number(s.x*tp::kHalfPixels));Set(p.element,"y",Number(s.y*tp::kHalfPixels));
    Set(p.element,"scaleX",Number(size));Set(p.element,"scaleY",Number(size));
    Set(p.element,"alpha",Number(drawn?0.35+0.65*s.strength:s.strength));
    return Set(p.element,"visible",Flag(true));
}
bool Draw(uint8_t* t,const Sign& sign,State& seen,bool measure){
    const auto ui=Read<uintptr_t>(image+kUi),movie=Read<uintptr_t>(uintptr_t(t)+tp::kMovie);if(!ui||!movie||!Read<uint32_t>(uintptr_t(t)+tp::kRoot))return false;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(ui+4);Parts parts;bool ok=false;
    EnterCriticalSection(section);
    __try{
        // As every call of the game into a movie begins (134610): this thread is the one that works on it.
        const auto table=*reinterpret_cast<uintptr_t*>(movie);
        (*reinterpret_cast<void(__thiscall**)(uintptr_t,uint32_t)>(table+0x6C))(movie,GetCurrentThreadId());
        const auto owner=(*reinterpret_cast<uintptr_t(__thiscall**)(uintptr_t)>(table+0xC0))(movie);
        reinterpret_cast<void(__thiscall*)(uintptr_t)>(image+kCapture)(owner);
        ok=Work(t,parts,sign,seen,measure);DropAll(parts);
    }__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    LeaveCriticalSection(section);
    return ok;
}
uint8_t* Row(uint8_t* t,uintptr_t body){
    const auto a=Read<uint32_t>(body+0x54),b=Read<uint32_t>(body+0x58);if(!a&&!b)return nullptr;
    for(unsigned i=0;i<tp::kRows;++i){auto* row=t+tp::kContacts+i*tp::kStride;if(Read<uint32_t>(uintptr_t(row)+tp::kName)==a&&Read<uint32_t>(uintptr_t(row)+tp::kName+4)==b)return row;}
    return nullptr;
}
uint8_t __fastcall Detour(uint8_t* t,void* edx){
    const auto m=tp::Mode(mode.load(std::memory_order_relaxed));const bool twins=twin::Active();
    FullPlayerNativeContext copy;const bool have=FullPlayerCopyContext(copy,false)&&copy.base==image;
    State now;AcquireSRWLockShared(&lock);now=state;ReleaseSRWLockShared(&lock);
    ping::Shown marks[2];const unsigned marked=PingShown(marks);
    if(!have&&!now.shown&&!twins&&!marked&&!now.pingShown)return original(t,edx);
    auto* row=have?Row(t,copy.body):nullptr;const bool active=row&&row[tp::kActive]!=0;
    now.at=GetTickCount();++now.scans;now.contact+=active;now.down=have&&spectate_gate::Shielded(copy.body);now.inRange=false;
    if(active)now.movedAt=now.at?now.at:1;const bool recent=row&&(active||tp::Held(now.movedAt,now.at));
    if(row&&m!=tp::Mode::Show){row[tp::kActive]=row[tp::kEntered]=row[tp::kLeft]=row[tp::kInRange]=0;now.left+=active;}
    static float lastPause=0;const float pause=row?*reinterpret_cast<float*>(row+tp::kSoundPause):0;    // set to 10 when "something came into range" sounds for it
    now.sounded+=pause>lastPause+0.01f;lastPause=pause;
    const auto any=original(t,edx);
    if(row&&m!=tp::Mode::Show)row[tp::kActive]=active;
    now.any=any!=0;now.up=t[tp::kUp]!=0;
    tp::View v;
    if(recent||twins||marked){std::memcpy(v.at,t+tp::kAt,12);std::memcpy(v.ahead,t+tp::kAhead,12);
        v.range=*reinterpret_cast<float*>(t+tp::kRange);v.fadeFrom=*reinterpret_cast<float*>(t+tp::kFadeFrom);v.allFade=*reinterpret_cast<float*>(t+tp::kAllFade);
        v.more=Read<int32_t>(image+kMore);v.turned=t[tp::kTurned]!=0;v.fades=t[tp::kFades]!=0;
        if(twins&&row){float steps[12],times[3];std::memcpy(steps,row+tp::kSteps,48);std::memcpy(times,row+tp::kTimes,12);now.speed=tp::Speed(steps,times);now.vent=row[tp::kVent]!=0;}
        if(recent)now.inRange=tp::Place(v,reinterpret_cast<float*>(row),*reinterpret_cast<float*>(row+tp::kRowFade),now.spot);
        now.others=0;now.othersM=0;tp::Spot s;
        if(twins)for(unsigned i=0;i<tp::kRows;++i){auto* o=t+tp::kContacts+i*tp::kStride;if(o==row||!o[tp::kActive])continue;
            float at[3];std::memcpy(at,o,12);if(o[tp::kAlien])at[1]=v.at[1];
            if(tp::Place(v,at,0,s)){now.othersM=now.others?(std::min)(now.othersM,s.metres):s.metres;++now.others;}}}
    const bool show=now.inRange&&now.up&&!now.down&&(m==tp::Mode::Mark||m==tp::Mode::Quiet);
    if(show||now.shown||twins){
        const unsigned how=m==tp::Mode::Quiet?0u:tp::Look(look.load())==tp::Look::Ring?1u:2u;
        const bool ok=Draw(t,{kChild,show,how,color.load(),now.spot},now,twins);
        now.failed+=!ok;now.shown=show&&ok;strncpy_s(now.how,now.shown?kDone[how]:"",_TRUNCATE);
        if(show){now.drawn+=ok;if(ok&&now.drawn==1)AIMP_INFO("tracker: the partner is on the screen as %s, %.1f m; it never beeps; first of this process",kDone[how],now.spot.metres);
            if(!ok&&now.failed==1)AIMP_WARN("tracker: the partner cannot be drawn on this screen; it is left out and does not beep");}
        else ++now.hidden;}
    if(marked||now.pingShown){
        now.pingShown=false;
        for(unsigned i=0;i<2;++i){Sign sign;sign.child=kChild-1-int(i);sign.how=3;      // the host's 38, the friend's 37
            for(unsigned k=0;k<marked;++k)if(marks[k].host==(i==0)){sign.rgb=marks[k].color;sign.show=now.up&&tp::Place(v,marks[k].at,1-marks[k].alpha,sign.spot);}
            if(Draw(t,sign,now,false)&&sign.show){now.pingShown=true;++now.pings;}}}
    AcquireSRWLockExclusive(&lock);state=now;ReleaseSRWLockExclusive(&lock);
    return any;
}
}
void TrackerPartnerInstall(uintptr_t base){
    if(installed)return;
    image=base;const auto& c=Config::Get();tp::Mode m{};tp::Look l{};
    if(!tp::ParseMode(c.trackerPartner.c_str(),m))AIMP_WARN("config: unknown [spawn] tracker_partner '%s'; using mark",c.trackerPartner.c_str());
    if(!tp::ParseLook(c.trackerPartnerLook.c_str(),l))AIMP_WARN("config: unknown [spawn] tracker_partner_look '%s'; using ring",c.trackerPartnerLook.c_str());
    uint32_t rgb=color;if(!tp::ParseColor(c.trackerPartnerColor.c_str(),rgb))AIMP_WARN("config: unknown [spawn] tracker_partner_color '%s'; using 00C830",c.trackerPartnerColor.c_str());
    mode=uint32_t(m);look=uint32_t(l);color=rgb;
    const uint8_t entry[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68},capture[]={0x56,0x8B,0xF1,0xFF,0x15};
    bool ok=false;__try{ok=!std::memcmp(reinterpret_cast<const void*>(base+kScan),entry,sizeof(entry))&&!std::memcmp(reinterpret_cast<const void*>(base+kCapture),capture,sizeof(capture));}__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    installed=ok&&HookFunction(reinterpret_cast<void*>(base+kScan),reinterpret_cast<void*>(&Detour),reinterpret_cast<void**>(&original));
    if(!installed)AIMP_WARN("tracker: native signature mismatch at 431E40; the partner beeps like an enemy");
    else AIMP_INFO("tracker: the partner on the motion tracker: %s, %s",tp::kModes[mode.load()],tp::kLooks[look.load()]);
}
const char* TrackerPartnerTwinCommand(const std::string& command){
    if(!installed)return "tracker_not_installed";
    auto rest=command.substr(command.find(':')+1);std::string part[3];for(auto& p:part){const auto cut=rest.find(',');p=rest.substr(0,cut);rest=cut==std::string::npos?"":rest.substr(cut+1);}
    tp::Mode m{};tp::Look l=tp::Look(look.load());if(!tp::ParseMode(part[0].c_str(),m)||(!part[1].empty()&&!tp::ParseLook(part[1].c_str(),l)))return "tracker_bad_argument";
    uint32_t rgb=color;if(!part[2].empty()&&!tp::ParseColor(part[2].c_str(),rgb))return "tracker_bad_argument";color=rgb;
    mode=uint32_t(m);look=uint32_t(l);return "tracker_set";
}
std::string TrackerPartnerJson(){
    State s;AcquireSRWLockShared(&lock);s=state;ReleaseSRWLockShared(&lock);char row[800];
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"mode\":\"%s\",\"look\":\"%s\",\"scans\":%u,\"ageMs\":%u,\"up\":%s,\"contact\":%u,\"leftOut\":%u,\"inRange\":%s,\"partnerM\":%.2f,\"x\":%.3f,\"y\":%.3f,\"strength\":%.3f,"
        "\"down\":%s,\"shown\":\"%s\",\"drawn\":%u,\"hidden\":%u,\"failed\":%u,\"partnerSounded\":%u,\"anyInRange\":%s,\"others\":%u,\"othersM\":%.2f,\"screenDistance\":\"%s\",\"beat\":\"%s\",\"speed\":%.3f,\"vent\":%s,\"pings\":%u}",
        installed?"true":"false",tp::kModes[mode.load()&3],tp::kLooks[look.load()&1],s.scans,s.at?GetTickCount()-s.at:0,s.up?"true":"false",s.contact,s.left,s.inRange?"true":"false",s.spot.metres,s.spot.x,s.spot.y,s.spot.strength,
        s.down?"true":"false",s.how,s.drawn,s.hidden,s.failed,s.sounded,s.any?"true":"false",s.others,s.othersM,s.text,s.beat,s.speed,s.vent?"true":"false",s.pings);
    return row;
}
}
