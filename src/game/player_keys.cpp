#include "game/player_keys.h"
#include "game/player_keys_gate.h"
#include "game/player_keys_policy.h"
#include "game/burning.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include "game/game_state.h"
#include "game/join_arrival.h"
#include "game/join_arrival_policy.h"
#include "game/native_health_sync.h"
#include "game/npc_position_native.h"
#include "game/player_teleport.h"
#include "game/spectate.h"
#include "game/spectate_gate.h"
#include "game/together.h"
#include "net/arrival_cover.h"
#include "net/ping.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <xinput.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace aimp { namespace {
namespace pk=player_keys;namespace gate=player_keys_gate;using pk::Key;using pk::Why;
// Retail dde66521..., RVAs.
constexpr uintptr_t kRay=0x3EBAB0,kRayWorld=0x130791C,kReset=0x3ECCA0,kTable=0x1307A48,kCharacterVt=0xEF5D80,kPhysicalVt=0x1013974;
constexpr uint32_t kRayFilter=0xA,kFalling=0xEAC1C0,kAuthored=0xEADB58,kDying=0xEAC340;     // the ray as in ping.cpp; actions
constexpr float kDownM=60.f,kNearM=4.f,kNearRiseM=2.f;constexpr uint32_t kMeshMs=60000,kHealWaitMs=40000,kLiveMs=3000;
uintptr_t image=0;bool rayOk=false;

bool Copy(uintptr_t at,void* out,size_t n){if(at<0x10000)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Root(uintptr_t body,float out[3]){return Copy(body+0x70,out,12)&&pk::Point(out);}
double QpcMs(){static LARGE_INTEGER second{};if(!second.QuadPart)QueryPerformanceFrequency(&second);LARGE_INTEGER n;QueryPerformanceCounter(&n);return double(n.QuadPart)*1000.0/double(second.QuadPart);}
// True: something is in the way, `part` of the way along.
bool Ray(const float a[3],const float b[3],float& part){
    alignas(16) const float from[4]={a[0],a[1],a[2],0},to[4]={b[0],b[1],b[2],0};alignas(16) float normal[4]{};part=1;if(!rayOk)return false;
    __try{return reinterpret_cast<bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t)>(image+kRay)(from,to,&part,normal,kRayFilter)&&part>=0&&part<=1;}
    __except(EXCEPTION_EXECUTE_HANDLER){rayOk=false;return false;}}
bool FloorBelow(const float at[3],float up,float down,float& y){
    const float top[3]={at[0],at[1]+up,at[2]},low[3]={at[0],at[1]-down,at[2]};float part=1;if(!Ray(top,low,part))return false;y=top[1]+(low[1]-top[1])*part;return true;}
uint32_t Action(uintptr_t body){const auto a=Word(body+0x36C),vt=a?Word(a):0;return vt?vt-uint32_t(image):0;}
bool Falls(uintptr_t body){return Action(body)==kFalling;}

// --- the controller, asked for anew at every step ------------------------------------------------
struct Controller {uintptr_t entry=0;};
// nullptr: the body is free and its controller can be set down somewhere.
const char* Controls(uintptr_t body,Controller& c){
    if(!body||npc_position_native::NativePlayer(image,Read)!=body||Word(body)!=image+kCharacterVt||Word(body+0x344)!=body)return "no_player";
    if(!(Word(body+0x33C)&0xFFFF)||spectate_gate::InputHeld(body)||Action(body)==kDying)return "down";
    if(Byte(body+0x297))return "grab";
    const auto mode=Word(body+0x2CF0);if(((mode==5||mode==9)&&!Falls(body))||Word(body+0x3570)||Word(body+0x3574)||Action(body)==kAuthored)return "scene";
    unsigned found=0;for(unsigned i=0;i<18;++i){const auto e=image+kTable+i*0xB0;if(Word(e)==body){++found;c.entry=e;}}
    if(found!=1||!Byte(c.entry+0xA8))return "controller";
    const uintptr_t physical=Word(Word(c.entry+0xC)+0x10),aux=Word(c.entry+0x44);if(!physical||!aux||Word(physical)!=image+kPhysicalVt)return "controller";
    for(unsigned i=0;i<14;++i){const uintptr_t o=i==0?physical:i==1?aux:uintptr_t(Word(c.entry+0x14+(i-2)*4));if(!o)continue;      // every shape the reset touches
        const auto vt=Word(o+0xE0);if(!Word(o+8)||!vt||!Word(vt+0x30)||!Word(vt+0x40))return "controller";}
    return nullptr;}
bool Reset(uintptr_t entry,const float at[3]){
    alignas(16) const float to[4]={at[0],at[1],at[2],0};
    __try{reinterpret_cast<void(__thiscall*)(void*,const float*)>(image+kReset)(reinterpret_cast<void*>(entry),to);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// A fall under way is counted from here on.
void FallFromHere(uintptr_t body,float y){const auto a=Word(body+0x36C);if(!a||Word(a)!=image+kFalling||Word(a+4)!=body)return;
    __try{*reinterpret_cast<volatile float*>(uintptr_t(a)+0x98)=y;}__except(EXCEPTION_EXECUTE_HANDLER){}}

// --- shared by the threads, under `lock` ---------------------------------------------------------
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
enum class Mode : uint8_t {None,Fly,Set};
struct Motion {Mode mode=Mode::None;uintptr_t body=0;float at[3]{},v[3]{};bool hangs=false;double qpc=0;const char* lost=nullptr;} motion;   // hangs: put there each step
pk::Message inbox[8],outbox[8];unsigned inCount=0,outCount=0;
bool hosts=false;uint64_t peer=0;uint32_t tickAt=0,serial=0;bool saidFlies=false;uint32_t saidFliesAt=0;
std::string said;uint32_t saidAt=0;
struct Stats {uint32_t presses=0,sent=0,sendFailed=0,received=0,rejected=0,steps=0,set=0,fell=0,refused=0;const char* last="none";const char* why="";} stats;
// Status of the frame pass, for the twin's report.
struct Shown {float at[3]{},from[3]{};unsigned places=0,friendPlaces=0;bool wall=false,mesh=false;Mode mode=Mode::None;} shown;

std::atomic<uint32_t> asked{0};std::atomic<bool> flying{false};
std::atomic<float> goRight{0},goUp{0},goForward{0};std::atomic<bool> goFast{false};std::atomic<uint32_t> twinUntil{0};

// End of the physics phase, native thread. Never waits: a step left out changes nothing (the step after a reset has no velocity).
void Physics(){
    if(!TryAcquireSRWLockExclusive(&lock))return;
    auto& m=motion;
    if(m.mode!=Mode::None&&m.hangs&&!m.lost){
        const double t=QpcMs();const float seconds=m.qpc>0?float((t-m.qpc)*.001):0.f;m.qpc=t;Controller c;
        if(const char* why=Controls(m.body,c))m.lost=why;
        else{if(m.mode==Mode::Fly)pk::Fly(m.at,m.v,seconds);
            FallFromHere(m.body,m.at[1]);if(!Reset(c.entry,m.at))m.lost="native_exception";++stats.steps;}
        if(m.lost)m.hangs=false;}
    ReleaseSRWLockExclusive(&lock);
}

// --- frame pass only -----------------------------------------------------------------------------
enum class Purpose : uint8_t {ToFriend,Brought,Safe,Landing,Return};
struct Frame {
    uint32_t generation=0;uintptr_t body=0;
    pk::Quiet quiet,friendQuiet;pk::Places places,friendPlaces;
    pk::Setting setting;Purpose purpose=Purpose::Return;Key key=Key::GoTo;float from[3]{};unsigned tries=0;
    float flownFrom[3]{};uint32_t wallAt=0;
    uint32_t healSince[2]{},healUpSince[2]{};                       // full health once this player (0) or the friend (1) is up again
    uint32_t waits=0,waitsSince=0;Key waitsFor=Key::Bring;const char* waitsText="";       // the partner's answer
} f;

void Say(const char* text){Lock l;said=text;saidAt=GetTickCount()|1;}
void Note(Key key,const char* result,const float from[3],const float to[3]){
    AIMP_INFO("player keys: %s: %s; from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f)",pk::Name(key),result,from[0],from[1],from[2],to[0],to[1],to[2]);
    Lock l;stats.last=pk::Name(key);stats.why=result;}
bool Live(uint32_t now){Lock l;return peer&&uint32_t(now-tickAt)<kLiveMs;}
bool Hosts(){Lock l;return hosts;}
uint32_t Send(pk::Message m){Lock l;if(!m.serial){if(!++serial)++serial;m.serial=serial;}if(outCount<8)outbox[outCount++]=m;return m.serial;}

// Stands on its feet, held by nothing (as join_arrival.cpp Standing), and does not fall.
bool Stands(uintptr_t body){
    const auto mode=Word(body+0x2CF0);
    if(!(Word(body+0x33C)&0xFFFF)||Byte(body+0x297)||mode==5||mode==9||Byte(body+0x2AF)||Byte(body+0x2B4)||Byte(body+0x2D9)||Byte(body+0x266)||Word(body+0x3570)||Word(body+0x3574)||Falls(body)||Action(body)==kAuthored)return false;
    for(const unsigned bit:{13u,14u,21u,31u})if(Byte(body+0x423C+bit))return false;
    return true;}
Why May(uintptr_t body){
    if(!body)return Why::NoPlayer;if(ArrivalCoverShown()||TogetherCoverShown())return Why::Loading;
    const auto downs=SpectateWhoIsDown();if(downs.gameOver)return Why::GameOver;if(downs.own)return Why::Down;
    if(Byte(body+0x423C+13)||Byte(body+0x423C+31)||Byte(body+0x2D9))return Why::Hidden;
    PlayerTeleportInstall();const auto t=PlayerTeleportRead().state;if(!PlayerTeleportAvailable())return Why::Failed;
    if(t==PlayerTeleportState::Queued||t==PlayerTeleportState::Verifying)return Why::Busy;
    Controller c;const char* why=Controls(body,c);if(!why)return Why::Ok;
    return !std::strcmp(why,"no_player")?Why::NoPlayer:!std::strcmp(why,"down")?Why::Down:!std::strcmp(why,"grab")?Why::Held:!std::strcmp(why,"scene")?Why::Scene:Why::Busy;}

void Stop(){f.setting={};gate::held.store(0,std::memory_order_release);flying=false;Lock l;motion={};}
void Begin(Mode mode,uintptr_t body,const float at[3]){
    gate::held.store(body,std::memory_order_release);
    {Lock l;motion={};motion.mode=mode;motion.body=body;std::memcpy(motion.at,at,12);motion.hangs=true;}}
void BeginFlight(uintptr_t body,const float at[3]){f.setting={};std::memcpy(f.flownFrom,at,12);f.wallAt=0;Begin(Mode::Fly,body,at);flying=true;}
void BeginSet(Purpose purpose,uintptr_t body,const float floor[3],const float from[3],uint32_t now){
    const float to[3]={floor[0],floor[1]+.05f,floor[2]};f.purpose=purpose;std::memcpy(f.from,from,12);f.setting.Begin(to,now);
    Begin(Mode::Set,body,to);flying=purpose==Purpose::Landing;Lock l;++stats.set;}

// Beside the partner's body here. False: no floor for it. A partner who falls, flies or stands beyond the walls: where it last stood inside.
bool Spot(uintptr_t copy,uint32_t now,float out[3]){
    float at[3],yaw=0;if(!Root(copy,at))return false;Copy(copy+0x174,&yaw,4);
    float mesh[3];const bool onMesh=JoinArrivalBesideNow(image,copy,mesh)&&pk::Point(mesh);
    const bool air=Byte(copy+0x266)||Falls(copy)||gate::PartnerFlies(now);
    if(!air&&onMesh&&pk::Flat(mesh,at)<=kNearM&&std::fabs(mesh[1]-at[1])<=kNearRiseM){std::memcpy(out,mesh,12);return true;}
    pk::Place p;if(f.friendPlaces.Latest(now,kMeshMs,true,p)){std::memcpy(out,p.at,12);return true;}
    if(float y;!air&&FloorBelow(at,.6f,1.f,y)&&pk::Beside(at,std::isfinite(yaw)?yaw:0.f,Ray,out))return true;
    if(onMesh){std::memcpy(out,mesh,12);return true;}
    if(f.friendPlaces.Latest(now,0xFFFFFFFFu,false,p)){std::memcpy(out,p.at,12);return true;}
    return false;}
uintptr_t Partner(uint32_t now){FullPlayerNativeContext c;return Live(now)&&FullPlayerCopyContext(c,true)&&c.base==image&&c.body?c.body:0;}
Why GoToFriend(uintptr_t body,bool brought,uint32_t now){
    const auto copy=Partner(now);if(!copy)return Why::NoPartner;
    if(const auto why=May(body);why!=Why::Ok)return why;
    float spot[3],at[3];if(!Root(body,at))return Why::Busy;if(!Spot(copy,now,spot))return Why::NoFloor;
    BeginSet(brought?Purpose::Brought:Purpose::ToFriend,body,spot,at,now);return Why::Ok;}
Why GoBack(uintptr_t body,uint32_t now,bool next){
    if(!next)if(const auto why=May(body);why!=Why::Ok)return why;
    float at[3];if(!Root(body,at))return Why::Busy;pk::Place p;if(!f.places.Go(at,now,p))return Why::NoPlace;
    if(!next){f.tries=0;std::memcpy(f.from,at,12);}
    const float from[3]={f.from[0],f.from[1],f.from[2]};BeginSet(Purpose::Safe,body,p.at,from,now);return Why::Ok;}

// Host: lane 0 its own player, 1 the friend's. Alone it is lane 0 as well.
Why Heal(unsigned lane,uint32_t now,const char*& text){
    const auto downs=SpectateWhoIsDown();if(downs.gameOver)return Why::GameOver;
    const bool mine=lane?downs.partner:downs.own,other=lane?downs.own:downs.partner;
    f.healSince[lane]=now|1;f.healUpSince[lane]=0;text="Full health.";
    if(mine){SpectateHelpUp(lane);text="You get up beside your friend.";}
    else if(other&&SpectateHelpUp(lane^1)){f.healSince[lane^1]=now|1;f.healUpSince[lane^1]=0;text="Your friend gets up beside you.";}
    return Why::Ok;}
// Given once the player stands (a downed one is brought up with half its health) and the one native commit slot is free.
void HealStep(uintptr_t body,uint32_t now){
    if(!f.healSince[0]&&!f.healSince[1])return;
    const auto downs=SpectateWhoIsDown();
    for(unsigned i=0;i<2;++i){auto& since=f.healSince[i];auto& up=f.healUpSince[i];if(!since)continue;
        if(uint32_t(now-since)>kHealWaitMs||downs.gameOver){since=0;continue;}
        if(i?downs.partner:downs.own){up=0;continue;}
        if(!up)up=now|1;
        const auto who=i?Partner(now):body;const auto packed=who?Word(who+0x33C):0u;if(!(packed&0xFFFF)||!(packed>>16))continue;
        if((packed&0xFFFF)==packed>>16){if(uint32_t(now-up)>=1000)since=0;continue;}        // full; for a moment more, a last blow may still come in
        const char* answer=NativePlayerHealthDebugSet(packed>>16,i!=0);
        if(std::strcmp(answer,"queued")&&std::strcmp(answer,"kill_already_queued")){AIMP_WARN("player keys: health not given (%s): %s",i?"friend":"own",answer);since=0;}}}

void Refuse(Key key,Why why,const char* text,const float at[3]){{Lock l;++stats.refused;}Say(text);char row[96];_snprintf_s(row,sizeof(row),_TRUNCATE,"refused (%s)",text);
    AIMP_INFO("player keys: %s: %s; at (%.2f, %.2f, %.2f)",pk::Name(key),row,at[0],at[1],at[2]);Lock l;stats.last=pk::Name(key);stats.why=pk::Said(why);}
void Ask(Key key,pk::Kind kind,const char* text,uint32_t now){pk::Message m;m.kind=kind;f.waits=Send(m);f.waitsSince=now;f.waitsFor=key;f.waitsText=text;}

void Press(Key key,uintptr_t body,uint32_t now){
    float at[3]{};if(body)Root(body,at);{Lock l;++stats.presses;}
    if(PingScreenOpen()){Refuse(key,Why::Screen,pk::Said(Why::Screen),at);return;}
    const bool live=Live(now);Why why=Why::Ok;f.key=key;
    switch(key){
    case Key::GoTo:why=GoToFriend(body,false,now);break;
    case Key::Bring:
        if(!Partner(now)){why=Why::NoPartner;break;}
        Ask(key,pk::Kind::Bring,"",now);Note(key,"asked the partner's game",at,at);Say("Calling your friend...");return;
    case Key::Back:why=GoBack(body,now,false);break;
    case Key::Heal:{
        if(!body){why=Why::NoPlayer;break;}
        FireLetGo();                                                   // a fire that would not go out, on this machine (burning.h)
        if(live&&!Hosts()){const auto downs=SpectateWhoIsDown();
            Ask(key,pk::Kind::Heal,downs.own?"You get up beside your friend.":downs.partner?"Your friend gets up beside you.":"Full health.",now);Note(key,"asked the host",at,at);return;}
        const char* text="";why=Heal(0,now,text);if(why==Why::Ok){Say(text);Note(key,text,at,at);return;}
        break;}
    case Key::Fly:{
        Mode mode;float here[3];{Lock l;mode=motion.mode;std::memcpy(here,motion.at,12);}
        if(mode==Mode::Fly){
            float y;if(!FloorBelow(here,.5f,kDownM,y)){Refuse(key,Why::NoFloor,"There is no floor below you. Fly over one first, or press Ctrl+F8.",here);return;}
            const float floor[3]={here[0],y,here[2]};BeginSet(Purpose::Landing,body,floor,here,now);return;}
        if(mode==Mode::Set&&flying){why=Why::Busy;break;}
        why=May(body);if(why!=Why::Ok)break;
        BeginFlight(body,at);Say("Flying. Move as usual, Space: up, C: down, Shift: fast. Ctrl+F7 again: back on your feet.");Note(key,"flying",at,at);return;}
    default:return;}
    if(why!=Why::Ok)Refuse(key,why,pk::Said(why),at);
}
// How a setting down came out. The words come when the player is let go, the line in the log when it stands.
const char* DoneText(){switch(f.purpose){case Purpose::ToFriend:return "You are beside your friend.";case Purpose::Brought:return "Your friend has brought you here.";
    case Purpose::Safe:return "Back at a safe place. Press Ctrl+F8 again to go further back.";case Purpose::Landing:return "Back on your feet.";default:return nullptr;}}
Key KeyOf(){return f.purpose==Purpose::Safe?Key::Back:f.purpose==Purpose::Landing?Key::Fly:f.purpose==Purpose::Brought?Key::Bring:f.key==Key::Back?Key::Back:Key::GoTo;}
void Fell(uintptr_t body,uint32_t now){
    {Lock l;++stats.fell;}const float from[3]={f.from[0],f.from[1],f.from[2]};float to[3];std::memcpy(to,f.setting.to,12);
    if(f.purpose==Purpose::Safe&&++f.tries<5&&GoBack(body,now,true)==Why::Ok)return;
    Note(KeyOf(),"no floor there, taken back",from,to);
    float y;if(f.purpose!=Purpose::Landing&&f.purpose!=Purpose::Return&&FloorBelow(from,.6f,1.5f,y)){
        const float floor[3]={from[0],from[1]-.05f,from[2]};BeginSet(Purpose::Return,body,floor,from,now);Say("There is no floor there. You are back where you were.");return;}
    // Nothing to stand on here either: it hangs in the air and its player decides.
    BeginFlight(body,from);Say("The floor does not hold you there. You are flying: Ctrl+F7 sets you down, Ctrl+F8 goes to a safe place.");
}
void MoveStep(uintptr_t body,uint32_t now){
    Motion m;{Lock l;m=motion;}if(m.mode==Mode::None)return;
    float at[3]{};Root(body,at);
    if(m.lost||m.body!=body){
        const char* why=m.lost?m.lost:"another_body";char text[96];const bool flew=m.mode==Mode::Fly;Stop();
        _snprintf_s(text,sizeof(text),_TRUNCATE,"%s",!std::strcmp(why,"scene")?"A scene has you: the key has let go of you.":!std::strcmp(why,"grab")?"Something holds you: the key has let go of you.":"The key has let go of you.");
        if(std::strcmp(why,"down"))Say(text);AIMP_INFO("player keys: %s ended by itself (%s) at (%.2f, %.2f, %.2f)",flew?"flying":"setting down",why,at[0],at[1],at[2]);return;}
    if(m.mode==Mode::Fly){
        pk::Move go;if(!PingScreenOpen()&&(!twin::Active()||int32_t(twinUntil.load()-now)>0)){go.right=goRight;go.up=goUp;go.forward=goForward;go.fast=goFast;}
        const auto view=GameState::Get().LocalPose();float v[3];pk::Velocity(go,GameState::Get().CameraValid()?view.yaw:0.f,GameState::Get().CameraValid()?view.pitch:0.f,v);
        {Lock l;if(motion.mode==Mode::Fly)std::memcpy(motion.v,v,12);}
        if(!f.wallAt||uint32_t(now-f.wallAt)>=250){f.wallAt=now|1;const float a[3]={f.flownFrom[0],f.flownFrom[1]+1.f,f.flownFrom[2]},b[3]={m.at[0],m.at[1]+1.f,m.at[2]};float part;
            const bool wall=pk::Apart(a,b)>.2f&&Ray(a,b,part);Lock l;shown.wall=wall;std::memcpy(shown.from,f.flownFrom,12);}
        return;}
    float y;const bool held=f.setting.is==pk::Setting::Is::Holds,floor=held&&FloorBelow(f.setting.to,.6f,1.2f,y);
    auto is=f.setting.Step(at,floor,now);
    if(float low;is==pk::Setting::Is::Fell&&!Falls(body)&&!Byte(body+0x266)&&FloorBelow(at,.6f,.6f,low))is=pk::Setting::Is::Stands;     // it went down some stairs
    if(held&&is==pk::Setting::Is::Watches){{Lock l;motion.hangs=false;}gate::held.store(0,std::memory_order_release);if(const char* text=DoneText())Say(text);}
    else if(is==pk::Setting::Is::Stands){const auto purpose=f.purpose;Stop();if(purpose!=Purpose::Return)Note(KeyOf(),"stands there",f.from,at);}
    else if(is==pk::Setting::Is::Fell)Fell(body,now);
}
void Sample(uintptr_t body,uint32_t now){
    const auto look=[&](uintptr_t who,bool calm,pk::Quiet& quiet,pk::Places& places){
        float at[3]{};const bool there=Root(who,at);if(!quiet.Step(there&&calm&&Stands(who),at,now))return;
        join_arrival::Vec q;const bool mesh=JoinArrivalFloorReady(image)&&JoinArrivalFloor({at[0],at[1],at[2]},{.4f,.6f,.4f},q)&&std::fabs(q.y-at[1])<.6f;
        float y;if(!mesh&&!FloorBelow(at,.6f,.6f,y))return;
        places.Note(at,mesh,now);if(who==body){Lock l;shown.mesh=mesh;}};
    bool still;{Lock l;still=motion.mode==Mode::None;}
    if(body)look(body,still&&!spectate_gate::InputHeld(body),f.quiet,f.places);
    if(const auto copy=Partner(now))look(copy,!gate::PartnerFlies(now)&&!SpectateWhoIsDown().partner,f.friendQuiet,f.friendPlaces);
}
}  // namespace

void PlayerKeysPhase(uintptr_t base,void*,unsigned mode){
    if(mode==1||mode==2||!base)return;
    if(!image){image=base;const uint8_t ray[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D};uint8_t got[sizeof(ray)]{};
        rayOk=Copy(base+kRay,got,sizeof(got))&&!std::memcmp(got,ray,sizeof(ray))&&Word(base+kRay+8)==base+kRayWorld;
        if(!rayOk)AIMP_WARN("player keys: native signature mismatch (ray 3EBAB0); no floor can be seen");
        gate::physics.store(&Physics,std::memory_order_release);}
    const auto now=GetTickCount();const auto generation=CharacterSpawnGeneration();uintptr_t body=generation?npc_position_native::NativePlayer(base,Read):0;
    if(body&&(Word(body)!=base+kCharacterVt||Word(body+0x344)!=body))body=0;
    if(generation!=f.generation){Stop();f=Frame{};f.generation=generation;gate::fliesAt=0;}
    if(body!=f.body){if(f.body)Stop();f.body=body;f.quiet={};}
    uint32_t pressed=asked.exchange(0);pk::Message in[8];unsigned n=0;{Lock l;n=inCount;std::memcpy(in,inbox,sizeof(pk::Message)*n);inCount=0;}
    const bool on=Config::Get().playerKeys;if(!on)pressed=0;
    if(!on&&!n){Mode m;{Lock l;m=motion.mode;}if(m==Mode::None)return;}
    if(body){MoveStep(body,now);if(on)Sample(body,now);HealStep(body,now);}
    for(unsigned i=0;i<n;++i){const auto& m=in[i];
        if(m.kind==pk::Kind::Answer){
            if(!f.waits||m.serial!=f.waits)continue;
            f.waits=0;const char* text=m.of==pk::Kind::Heal&&m.why==Why::Ok?f.waitsText:pk::Answered(m.why);Say(text);
            AIMP_INFO("player keys: %s: the partner's game says: %s",pk::Name(f.waitsFor),text);continue;}
        pk::Message a;a.kind=pk::Kind::Answer;a.of=m.kind;a.serial=m.serial;const char* text="";
        if(!on)a.why=Why::Off;
        else if(m.kind==pk::Kind::Bring)a.why=PingScreenOpen()?Why::Screen:GoToFriend(body,true,now);
        else a.why=Hosts()?Heal(1,now,text):Why::Failed;
        AIMP_INFO("player keys: the partner asks for %s: %s",m.kind==pk::Kind::Bring?"this player":"health",a.why==Why::Ok?"done":pk::Answered(a.why));Send(a);}
    if(f.waits&&uint32_t(now-f.waitsSince)>=pk::kAnswerMs){f.waits=0;Say("Your friend's game did not answer. Do both of you have the same version?");AIMP_WARN("player keys: %s: no answer",pk::Name(f.waitsFor));}
    for(unsigned i=0;i<pk::kKeys;++i)if(pressed&(1u<<i))Press(Key(i),body,now);
    Lock l;shown.places=f.places.count;shown.friendPlaces=f.friendPlaces.count;shown.mode=motion.mode;if(body)Root(body,shown.at);
}
void PlayerKeysPoll(){
    static pk::Edges edges;static uint32_t padAgain=0;
    if(twin::Active()||!Config::Get().playerKeys)return;
    DWORD front=0;GetWindowThreadProcessId(GetForegroundWindow(),&front);const bool here=front==GetCurrentProcessId();
    const auto down=[here](int key){return here&&(GetAsyncKeyState(key)&0x8000)!=0;};
    bool now[pk::kKeys];for(unsigned i=0;i<pk::kKeys;++i)now[i]=down(VK_F5+int(i));
    if(const auto fired=edges.Step(here,down(VK_CONTROL),down(VK_MENU),now))asked.fetch_or(fired);
    if(!flying.load()){goRight=goUp=goForward=0;return;}
    pk::Move m;m.right=float(down('D'))-float(down('A'));m.forward=float(down('W'))-float(down('S'));m.up=float(down(VK_SPACE))-float(down('C'));m.fast=down(VK_SHIFT);
    using GetState=DWORD(WINAPI*)(DWORD,XINPUT_STATE*);
    static const auto get=[]{const auto dll=LoadLibraryExW(L"xinput1_4.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);return dll?reinterpret_cast<GetState>(GetProcAddress(dll,"XInputGetState")):nullptr;}();
    const auto t=GetTickCount();
    if(here&&get&&(!padAgain||int32_t(t-padAgain)>=0)){XINPUT_STATE pad{};padAgain=0;
        if(get(0,&pad)!=ERROR_SUCCESS)padAgain=(t+5000)|1;      // asking for a pad that is not there is slow
        else{const auto& g=pad.Gamepad;const auto stick=[](SHORT v){const float x=float(v)/32767.f;return x>.2f?(x-.2f)/.8f:x<-.2f?(x+.2f)/.8f:0.f;};
            m.right+=stick(g.sThumbLX);m.forward+=stick(g.sThumbLY);m.up+=float((g.wButtons&XINPUT_GAMEPAD_A)!=0)-float((g.wButtons&XINPUT_GAMEPAD_B)!=0);m.fast|=(g.wButtons&XINPUT_GAMEPAD_RIGHT_SHOULDER)!=0;}}
    const auto within=[](float v){return v>1?1.f:v<-1?-1.f:v;};goRight=within(m.right);goUp=within(m.up);goForward=within(m.forward);goFast=m.fast;
}
void PlayerKeysTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay){
    const auto self=SteamTransport::Get().SelfSteamId();uint64_t to=0;const auto now=GetTickCount();
    if(authority&&self&&gameplay)for(unsigned i=0;i<count&&!to;++i)if(admitted&&admitted[i]&&admitted[i]!=self)to=admitted[i];
    pk::Message send[9];unsigned n=0;
    {Lock l;tickAt=now;hosts=authority==self;
        if(to!=peer){peer=to;inCount=outCount=0;saidFlies=false;saidFliesAt=0;gate::fliesAt=0;}
        if(!to)return;
        n=outCount;std::memcpy(send,outbox,sizeof(pk::Message)*n);outCount=0;
        const bool fly=flying.load();
        if(fly!=saidFlies||(fly&&uint32_t(now-saidFliesAt)>=pk::kFliesEveryMs)){saidFlies=fly;saidFliesAt=now;if(!++serial)++serial;pk::Message m;m.kind=pk::Kind::Flies;m.on=fly;m.serial=serial;send[n++]=m;}}
    for(unsigned i=0;i<n;++i){uint8_t bytes[pk::kBytes];const auto size=pk::Encode(send[i],bytes,sizeof(bytes));
        const bool ok=size&&SteamTransport::Get().Send(to,bytes,size,P2PSend::Reliable);Lock l;++(ok?stats.sent:stats.sendFailed);}
}
bool PlayerKeysReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!pk::Is(data,size))return false;
    pk::Message m;const bool ok=pk::Decode(data,size,m);Lock l;++stats.received;
    if(!ok||!peer||sender!=peer){++stats.rejected;return true;}
    if(m.kind==pk::Kind::Flies){gate::flies=m.on;gate::fliesAt=GetTickCount()|1;return true;}
    if(inCount<8)inbox[inCount++]=m;else ++stats.rejected;
    return true;
}
std::string PlayerKeysNotice(){Lock l;if(saidAt&&uint32_t(GetTickCount()-saidAt)<pk::kSayMs)return said;saidAt=0;return {};}
bool PlayerKeysFlies(){Lock l;return motion.mode==Mode::Fly;}
const char* PlayerKeysTwinCommand(const std::string& command){
    const char* what=command.c_str()+9;                                  // behind "twin-key:"
    if(!std::strncmp(what,"move:",5)){float r,u,w;unsigned ms;if(sscanf_s(what+5,"%f,%f,%f,%u",&r,&u,&w,&ms)!=4||!std::isfinite(r)||!std::isfinite(u)||!std::isfinite(w)||ms>10000)return "key_bad_move";
        goRight=r;goUp=u;goForward=w;goFast=false;twinUntil=(GetTickCount()+ms)|1;return "key_moves";}
    const int k=pk::Find(what);if(k<0)return "key_unknown";if(!Config::Get().playerKeys)return "keys_off";
    asked.fetch_or(1u<<k);return "key_pressed";
}
std::string PlayerKeysJson(){
    char out[900];const auto now=GetTickCount();Lock l;const auto& a=shown.at;const auto& b=shown.from;
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"on\":%s,\"live\":%s,\"mode\":\"%s\",\"held\":%s,\"at\":[%.3f,%.3f,%.3f],\"flownFrom\":[%.3f,%.3f,%.3f],\"wallBetween\":%s,\"onMesh\":%s,\"places\":%u,\"friendPlaces\":%u,"
        "\"partnerFlies\":%s,\"presses\":%u,\"refused\":%u,\"last\":\"%s\",\"why\":\"%s\",\"steps\":%u,\"set\":%u,\"fell\":%u,\"sent\":%u,\"sendFailed\":%u,\"received\":%u,\"rejected\":%u}",
        Config::Get().playerKeys?"true":"false",peer&&uint32_t(now-tickAt)<kLiveMs?"true":"false",shown.mode==Mode::Fly?"fly":shown.mode==Mode::Set?"set":"none",gate::held.load()?"true":"false",
        a[0],a[1],a[2],b[0],b[1],b[2],shown.wall?"true":"false",shown.mesh?"true":"false",shown.places,shown.friendPlaces,gate::PartnerFlies(now)?"true":"false",stats.presses,stats.refused,stats.last,stats.why,
        stats.steps,stats.set,stats.fell,stats.sent,stats.sendFailed,stats.received,stats.rejected);
    return out;
}
}
