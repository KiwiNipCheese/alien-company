#include "game/level_state_native.h"
#include "game/mission_picture.h"
#include "game/arrival_numbers.h"
#include "game/level_registry.h"
#include "core/config.h"
#include "core/code_signature.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/character_spawn.h"
#include "game/fresh_checkpoint_image.h"
#include "game/loot_seed_policy.h"
#include "game/npc_position_native.h"
#include <windows.h>

namespace aimp::level_state { namespace {
namespace fci=fresh_checkpoint_image;
namespace ls=loot_seed;
uintptr_t image=0;int available=-1;
enum class Order:uint8_t {None,Capture,Apply};
SRWLOCK lock=SRWLOCK_INIT;            // everything below
Order order=Order::None;Frozen toApply,captured;bool haveCaptured=false;const char* state="idle";
bool faulted=false;                   // a native call threw once: never again in this process

constexpr uintptr_t kWorld=0x12F0C88,kStore=0x1354674,kManager=0x134EF40,kHeader=0x134EF84,kBuffer=0x134EF80,kUsedWord=0x134EF88,kContext=0x134EF90;
constexpr size_t kContextBytes=0x820;         // 134EF90 .. 134F7B0: the writer's and the reader's bookkeeping (5338D0, 533890)
constexpr uint32_t kContextBase=0x804;        // ... its base pointer, 134F794: the image buffer
constexpr uint32_t kTableCount=0x11940,kBodyWord=0x18,kFlags=0x298;
constexpr uint32_t kSave=0x78,kCampaign=0xC30,kMissionSave=0xB38,kPoolTuning=0x558C;
constexpr uintptr_t kPoolName=0xE54760,kCampaignName=0xE54708;

bool Copy(uintptr_t p,void* o,size_t n){if(!p)return false;__try{std::memcpy(o,reinterpret_cast<const void*>(p),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Put(uintptr_t p,const void* v,size_t n){if(!p)return false;__try{std::memcpy(reinterpret_cast<void*>(p),v,n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t p){uint32_t v=0;Copy(p,&v,4);return v;}

// Entry bytes of every function called; +5338D0 and 533760 keep a relocated operand after their first nine.
struct Signature {uint32_t rva;uint8_t bytes[8];};
constexpr Signature kSignatures[]={
    {0x533760,{0x55,0x8B,0xEC,0x81,0xEC,0xC4,0x02,0x00}},{0x5338D0,{0x55,0x8B,0xEC,0x81,0xEC,0xC4,0x02,0x00}},
    {0x4BF7F0,{0x55,0x8B,0xEC,0x8B,0x45,0x08,0x83,0xEC}},{0x5343B0,{0x55,0x8B,0xEC,0x8B,0x45,0x10,0x8B,0x55}},
    {0x534410,{0x0F,0xB6,0x41,0x04,0x8B,0x09,0x50,0xE8}},{0x3A4800,{0x83,0xEC,0x08,0x56,0x8B,0xF1,0x68,0x9C}},
    {0x38D1A0,{0x83,0xEC,0x08,0x56,0x57,0x8B,0xF1,0x8B}},{0x560470,{0x55,0x8B,0xEC,0x56,0x57,0x8B,0x7D,0x08}},
    {0x534500,{0x55,0x8B,0xEC,0x8B,0x45,0x08,0x56,0x8B}},{0x533AA0,{0x80,0x79,0x05,0x00,0x74,0x23,0x8B,0x01}},
    {0x3A4910,{0x51,0x56,0x8B,0xF1,0xE8,0x87,0xFD,0xFF}},{0x38D330,{0x51,0x56,0x8B,0xF1,0xE8,0x87,0x66,0x1A}},
    {0x561310,{0x55,0x8B,0xEC,0x83,0xEC,0x1C,0x53,0x8B}}};
bool Verify(uintptr_t base){
    if(available>=0)return available==1;
    image=base;bool ok=base!=0;
    for(const auto& s:kSignatures){uint8_t expected[8],bytes[8]{};std::memcpy(expected,s.bytes,8);
        if(s.rva==0x3A4800){ok=ok&&Copy(base+s.rva,bytes,7)&&!std::memcmp(bytes,expected,7);continue;}   // push of a relocated address
        ok=ok&&Copy(base+s.rva,bytes,8)&&code_signature::MatchesHere(bytes,expected,8,base+s.rva);}
    // 533970: mov eax,[134EF84]; mov ecx,[134EF88]. 533890: mov eax,[134F794]. 5338C0: mov dword [134F7A4],0.
    ok=ok&&Word(base+0x533971)==base+kHeader&&Word(base+0x533977)==base+kUsedWord&&Word(base+0x533891)==base+kContext+kContextBase&&Word(base+0x5338C2)==base+kContext+0x814;
    char name[28]{};ok=ok&&Copy(base+kPoolName,name,27)&&!std::strcmp(name,"global_container_item_pool");
    std::memset(name,0,sizeof(name));ok=ok&&Copy(base+kCampaignName,name,14)&&!std::strcmp(name,"CampaignStats");
    available=ok?1:0;
    if(!ok)AIMP_WARN("level state: the game's save functions are not the known ones; no shadow run");
    return ok;
}
// Native calls only, no unwinding in these frames. 0 = returned.
using Plain=void(__cdecl*)();
using WithToken=void(__cdecl*)(uint32_t*);
using MakeName=void*(__thiscall*)(void*,const char*);
using Open=void(__thiscall*)(void*,void*,uint32_t,void*);
using Close=void(__thiscall*)(void*);
using Section=void(__thiscall*)(void*);
using Table=void(__thiscall*)(void*,void*);
int CallCapture(uintptr_t header,uintptr_t store,uintptr_t pool,uintptr_t campaign,uint32_t* token){
    __try{
        reinterpret_cast<Plain>(image+0x533760)();
        reinterpret_cast<WithToken>(image+0x5338D0)(token);
        uint32_t name[4]{},scope[8]{};
        reinterpret_cast<MakeName>(image+0x4BF7F0)(name,reinterpret_cast<const char*>(image+0xE54760));
        scope[0]=uint32_t(image+kContext);reinterpret_cast<Open>(image+0x5343B0)(scope,name,0,nullptr);
        reinterpret_cast<Section>(image+0x3A4800)(reinterpret_cast<void*>(pool));
        reinterpret_cast<Close>(image+0x534410)(scope);
        uint32_t name2[4]{},scope2[8]{};
        reinterpret_cast<MakeName>(image+0x4BF7F0)(name2,reinterpret_cast<const char*>(image+0xE54708));
        scope2[0]=uint32_t(image+kContext);reinterpret_cast<Open>(image+0x5343B0)(scope2,name2,0,nullptr);
        reinterpret_cast<Section>(image+0x38D1A0)(reinterpret_cast<void*>(campaign));
        reinterpret_cast<Close>(image+0x534410)(scope2);
        reinterpret_cast<Table>(image+0x560470)(reinterpret_cast<void*>(store),reinterpret_cast<void*>(header+HeaderBytes));
        reinterpret_cast<Plain>(image+0x533970)();
        return 0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return 1;}
}
int CallApply(uintptr_t header,uintptr_t store,uintptr_t pool,uintptr_t campaign){
    __try{
        reinterpret_cast<Plain>(image+0x533890)();
        uint32_t name[4]{},scope[8]{};
        reinterpret_cast<MakeName>(image+0x4BF7F0)(name,reinterpret_cast<const char*>(image+0xE54760));
        scope[0]=uint32_t(image+kContext);reinterpret_cast<Open>(image+0x534500)(scope,name,0,nullptr);
        reinterpret_cast<Section>(image+0x3A4910)(reinterpret_cast<void*>(pool));
        reinterpret_cast<Close>(image+0x533AA0)(scope);
        uint32_t name2[4]{},scope2[8]{};
        reinterpret_cast<MakeName>(image+0x4BF7F0)(name2,reinterpret_cast<const char*>(image+0xE54708));
        scope2[0]=uint32_t(image+kContext);reinterpret_cast<Open>(image+0x534500)(scope2,name2,0,nullptr);
        reinterpret_cast<Section>(image+0x38D330)(reinterpret_cast<void*>(campaign));
        reinterpret_cast<Close>(image+0x533AA0)(scope2);
        reinterpret_cast<Table>(image+0x561310)(reinterpret_cast<void*>(store),reinterpret_cast<void*>(header+HeaderBytes));
        reinterpret_cast<Plain>(image+0x5338C0)();
        return 0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return 1;}
}
struct Places {uintptr_t header=0,store=0,pool=0,campaign=0,save=0;};
bool Find(Places& p){
    const auto world=Word(image+kWorld);if(!world)return false;
    p.save=Word(world+kSave);p.pool=Word(world+ls::WorldPool);p.store=Word(image+kStore);p.header=Word(image+kHeader);
    if(!p.save||!p.pool||!p.store)return false;p.campaign=p.save+kCampaign;return true;
}
bool ReadTable(uintptr_t store,std::vector<Record>& out){
    const auto begin=Word(store),end=Word(store+4);const auto bytes=end-begin;out.clear();
    if(end<begin||bytes%sizeof(Record)||bytes/sizeof(Record)>RecordMax)return false;
    out.resize(bytes/sizeof(Record));return out.empty()||Copy(begin,out.data(),bytes);
}
bool ReadRows(uintptr_t pool,uint32_t at,uint32_t countAt,uint32_t most,uint32_t size,std::vector<uint8_t>& out){
    const auto rows=Word(pool+at),count=Word(pool+countAt);out.clear();if(count>most)return false;
    out.resize(size_t(count)*size);return out.empty()||Copy(rows,out.data(),out.size());
}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool ReadPlaces(const Places& p,Raw& r){
    r=Raw{};r.rng=Word(p.pool+ls::PoolRng);r.counter=Word(image+ls::ModeCounter);r.generation=CharacterSpawnGeneration();
    if(!Copy(p.save+kMissionSave,r.missionSave,8)||!ReadTable(p.store,r.table)||!Copy(p.campaign,r.campaign,sizeof(r.campaign))||!Copy(p.pool+kPoolTuning,r.tuning,sizeof(r.tuning))||
       !ReadRows(p.pool,ls::PoolBag,ls::PoolBagCount,BagMax,ls::BagBytes,r.bag)||!ReadRows(p.pool,ls::PoolWorldItems,ls::PoolWorldItemCount,ItemMax,ls::WorldItemBytes,r.items)||
       !ReadRows(p.pool,ls::PoolCollected,ls::PoolCollectedCount,CollectedMax,ls::CollectedBytes,r.collected))return false;
    return true;
}
// What may not be going on in the save manager's image while its buffer is borrowed (fresh_checkpoint_image.h Blocked).
const char* Busy(const Places& p){
    const auto mgr=Word(image+kManager);if(!mgr)return "no_snapshot_manager";
    fci::ManagerState m;m.mode=Word(mgr+0xA4);m.world=Word(mgr+0xB8);m.token[0]=Word(mgr+0x80);m.token[1]=Word(mgr+0x84);
    if(const char* blocked=fci::Blocked(m))return blocked;
    char magic[4]{};
    if(!p.header||p.header!=Word(image+kBuffer)||!Copy(p.header,magic,4)||std::memcmp(magic,"IAAC",4)||Word(image+kContext+kContextBase)!=p.header)return "image_buffer_unreadable";
    return nullptr;
}
// The buffer and the bookkeeping around it, as they were.
struct Borrow {
    std::vector<uint8_t> bytes,context;uint32_t used=0;uintptr_t header=0;bool taken=false;
    bool Take(uintptr_t h){header=h;bytes.resize(fci::ImageBytes);context.resize(kContextBytes);
        return taken=Copy(h,bytes.data(),bytes.size())&&Copy(image+kContext,context.data(),context.size())&&Copy(image+kUsedWord,&used,4);}
    ~Borrow(){if(!taken)return;Put(header,bytes.data(),bytes.size());Put(image+kContext,context.data(),context.size());Put(image+kUsedWord,&used,4);}
};
// 38CAE0, in the load of the entered level: the mission level save is restored when the level's name (hashed by 4BF7F0) is the active
// mission level's (+C44) and there is a save (+B38/+B3C).
uint32_t CallName(const char* name){__try{uint32_t id[4]{};reinterpret_cast<MakeName>(image+0x4BF7F0)(id,name);return id[0];}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}}
const char* Capture(Frozen& out,const char* destination){
    Places p;if(!Find(p))return "no_world";if(const char* busy=Busy(p))return busy;
    Raw before;if(!ReadPlaces(p,before))return "own_state_unreadable";
    Borrow borrow;if(!borrow.Take(p.header))return "image_backup_failed";
    uint32_t token[2]={fci::Token[0],fci::Token[1]};uint8_t campaign[CampaignBytes];if(!Copy(p.campaign,campaign,sizeof(campaign)))return "own_state_unreadable";
    const int fault=CallCapture(p.header,p.store,p.pool,p.campaign,token);
    Put(p.campaign+CampaignSaveCounter,campaign+CampaignSaveCounter,4);   // a save counts itself; this one is none
    if(fault){faulted=true;return "save_functions_faulted";}
    const auto used=Word(p.header+fci::UsedOffset),count=Word(p.header+HeaderBytes+kTableCount);
    if(Word(p.header+kBodyWord)!=fci::BodyOffset||!used||used>StreamMax||count>RecordMax||count!=before.table.size())return "saved_state_not_understood";
    out=Frozen{};out.header.resize(HeaderBytes);out.stream.resize(used);out.table.resize(count);
    if(!Copy(p.header,out.header.data(),HeaderBytes)||!Copy(p.header+fci::BodyOffset,out.stream.data(),used)||(count&&!Copy(p.header+HeaderBytes,out.table.data(),count*sizeof(Record))))
        return "saved_state_unreadable";
    out.rng=before.rng;out.counter=before.counter;
    const uint32_t mission=Word(p.save+0xC44),entered=destination&&*destination?CallName(destination):0;
    if((before.missionSave[0]||before.missionSave[1])&&mission&&(!entered||entered==mission)){out.missionSave[0]=before.missionSave[0];out.missionSave[1]=before.missionSave[1];}
    AIMP_INFO("level state: mission level save %08X:%08X of level %08X, entering %08X ('%s'): %s",before.missionSave[0],before.missionSave[1],mission,entered,destination?destination:"",
        out.missionSave[0]||out.missionSave[1]?"restored there":"not used there");
    Digests(before,out.digest);
    return nullptr;
}
const char* Apply(const Frozen& in){
    Places p;if(!Find(p))return "no_world";if(const char* busy=Busy(p))return busy;
    if(in.header.size()!=HeaderBytes||in.stream.empty()||in.stream.size()>StreamMax||in.table.size()>RecordMax||std::memcmp(in.header.data(),"IAAC",4))return "host_state_not_understood";
    uint32_t body=0;std::memcpy(&body,in.header.data()+kBodyWord,4);if(body!=fci::BodyOffset)return "host_state_not_understood";
    Borrow borrow;if(!borrow.Take(p.header))return "image_backup_failed";
    std::vector<uint8_t> buffer(fci::BodyOffset+in.stream.size()+64,0);
    std::memcpy(buffer.data(),in.header.data(),HeaderBytes);std::memset(buffer.data()+kFlags,0,3);
    if(!in.table.empty())std::memcpy(buffer.data()+HeaderBytes,in.table.data(),in.table.size()*sizeof(Record));
    const uint32_t count=uint32_t(in.table.size());std::memcpy(buffer.data()+HeaderBytes+kTableCount,&count,4);
    std::memcpy(buffer.data()+fci::BodyOffset,in.stream.data(),in.stream.size());
    if(!Put(p.header,buffer.data(),buffer.size()))return "image_buffer_not_writable";
    if(CallApply(p.header,p.store,p.pool,p.campaign)){faulted=true;return "load_functions_faulted";}
    Put(p.pool+ls::PoolRng,&in.rng,4);Put(image+ls::ModeCounter,&in.counter,4);
    // A mission level save of its own (38CAE0 would restore the level from it instead of starting it): the host's story is what counts.
    const uint32_t none[2]{};uint32_t own[2]{};if(Copy(p.save+kMissionSave,own,8)&&(own[0]||own[1])){Put(p.save+kMissionSave,none,8);AIMP_INFO("level state: this game's own mission level save %08X:%08X is not used",own[0],own[1]);}
    Raw after;if(!ReadPlaces(p,after))return "own_state_unreadable";
    uint32_t digest[5];Digests(after,digest);std::string differs;
    for(unsigned i=0;i<5;++i)if(digest[i]!=in.digest[i])differs+=std::string(" ")+PartName(i);
    if(!differs.empty()){AIMP_WARN("level state: taken over, but not equal to the host's:%s",differs.c_str());return "applied_but_differs";}
    return nullptr;
}
}

// --- the picture of the last visit (mission_picture.h) ---
namespace {
constexpr uintptr_t kFiles=0x17E4684,kPictureName=0x125F688,kSaveSection=0x12F1910;constexpr uint32_t kFilesOffset=0x4F8,kReadSlot=0x34,kMarked=0x29A,kLevelName=0x20,kActiveMission=0xC44;
struct PictureSeen {const char* verdict="none";char shows[64]{},entered[64]{};uint32_t dropped=0,restores=0,judged=0;} seen;
void LevelText(const uint8_t* header,char (&out)[64]){size_t n=0;for(;n<63&&header[kLevelName+n]>=0x20&&header[kLevelName+n]<0x7F;++n)out[n]=char(header[kLevelName+n]);out[n]=0;}
// As 38CBC3..38CBE4 reads the file, into a buffer of ours. Bytes read.
uint32_t CallReadPicture(uintptr_t files,void* buffer,uint32_t size,const char* name){
    using Read=uint32_t(__thiscall*)(void*,void*,uint32_t,const char*);
    __try{const auto vt=*reinterpret_cast<uintptr_t*>(files);return (*reinterpret_cast<Read*>(vt+kReadSlot))(reinterpret_cast<void*>(files),buffer,size,name);}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
// The level in the file, if it is the one +B38/+B3C names.
bool KeptLevel(const uint32_t hash[2],char (&out)[64]){
    out[0]=0;const uint8_t getter[]={0x8B,0x80,0xF8,0x04,0x00,0x00,0xC3};uint8_t bytes[7]{};char name[16]{};
    if(!Copy(image+0x655045,bytes,7)||std::memcmp(bytes,getter,7)||Word(image+0x655041)!=image+kFiles||!Copy(Word(image+kPictureName),name,11)||std::strcmp(name,"AI_MLS.TMP"))return false;
    const auto files=Word(Word(image+kFiles)+kFilesOffset);if(!files)return false;
    std::vector<uint8_t> bytesRead(fci::ImageBytes);
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(image+kSaveSection);EnterCriticalSection(section);
    const auto got=CallReadPicture(files,bytesRead.data(),uint32_t(bytesRead.size()),reinterpret_cast<const char*>(uintptr_t(Word(image+kPictureName))));
    LeaveCriticalSection(section);
    uint32_t own[2]{};std::memcpy(own,bytesRead.data()+8,8);
    if(got!=bytesRead.size()||std::memcmp(bytesRead.data(),"IAAC",4)||own[0]!=hash[0]||own[1]!=hash[1])return false;
    LevelText(bytesRead.data(),out);return out[0]!=0;
}
}
void PictureAtSwitch(uintptr_t base,const char* destination){
    if(!destination||!*destination||!Verify(base)||faulted)return;
    Places p;if(!Find(p))return;
    mission_picture::Facts f;f.entered=destination;char marked[64]{},kept[64]{};uint8_t header[0x2B0]{};uint32_t hash[2]{};const uint32_t active=Word(p.save+kActiveMission);
    f.aimed=active&&active==CallName(destination);
    if(p.header&&Copy(p.header,header,sizeof(header))&&!std::memcmp(header,"IAAC",4)&&header[kMarked]){f.marked=true;LevelText(header,marked);}
    f.markedLevel=marked;f.kept=Copy(p.save+kMissionSave,hash,8)&&(hash[0]||hash[1]);
    if(f.aimed&&f.kept&&!f.marked)KeptLevel(hash,kept);
    f.keptLevel=kept;const auto verdict=mission_picture::Judge(f);const char* shows=f.marked?marked:kept;
    AIMP_INFO("mission picture: entering '%s' (%s the active mission level %08X): kept %08X:%08X '%s', marked save '%s': %s",destination,f.aimed?"it is":"not",active,hash[0],hash[1],kept,marked,mission_picture::Name(verdict));
    if(twin::Active()){                                               // tests: the story as it leaves this level, variable by variable (scenarios exit_story_*)
        static unsigned number=0;char path[MAX_PATH];_snprintf_s(path,sizeof(path),_TRUNCATE,"%s\\aimp-agent\\story-at-switch-%u.txt",twin::ModuleDirectory(),++number);
        Raw r;FILE* out=nullptr;if(ReadPlaces(p,r)&&!fopen_s(&out,path,"w")&&out){
            std::fprintf(out,"# %s active %08X kept %s marked %s\n",destination,active,kept,marked);
            for(const auto& v:r.table)if(!NeverTheSame(v.entity))std::fprintf(out,"%08X:%08X %08X %s\n",v.entity,v.parent,v.value,VariableOf(v.entity));
            std::fclose(out);}}
    const bool drop=mission_picture::Drops(verdict)&&Config::Get().pictureCheck;
    if(drop){const uint32_t none[2]{};
        Put(p.save+kMissionSave,none,8);Put(p.save+kActiveMission,none,4);
        AIMP_WARN("mission picture: %s '%s' is not restored into '%s'; the level starts as at any visit",verdict==mission_picture::Verdict::Foreign?"the kept picture of":"a picture that cannot be read",shows,destination);}
    AcquireSRWLockExclusive(&lock);++seen.judged;seen.verdict=mission_picture::Name(verdict);strcpy_s(seen.shows,shows);strncpy_s(seen.entered,destination,_TRUNCATE);
    if(drop)++seen.dropped;if(verdict==mission_picture::Verdict::Restores)++seen.restores;ReleaseSRWLockExclusive(&lock);
}
bool TakesOverState(){AcquireSRWLockShared(&lock);const bool yes=order==Order::Apply;ReleaseSRWLockShared(&lock);return yes;}
void ArrivalByName(uintptr_t base,const char* from,const char* destination){
    constexpr uint32_t kNumber=0x549CE13B,kGlobal=0xE5CE2E1D;      // Global/SpawnPositionNumber (level_state_names.h), one for all levels
    if(!Verify(base))return;const auto* a=level_registry::FindByNativeName(from?from:"");const auto* b=level_registry::FindByNativeName(destination?destination:"");
    bool known=false;const uint32_t number=arrival_numbers::For(a?a->level:nullptr,b?b->level:nullptr,known);
    if(!known){AIMP_WARN("arrival number: none is known for '%s'; the one of the last arrival stays",destination?destination:"");return;}
    const auto store=Word(image+kStore);const auto begin=Word(store),end=Word(store+4);
    if(!store||end<begin||(end-begin)%sizeof(Record)||(end-begin)/sizeof(Record)>RecordMax)return;
    for(auto at=begin;at<end;at+=sizeof(Record)){Record r;if(!Copy(at,&r,sizeof(r))||r.entity!=kNumber||r.parent!=kGlobal)continue;
        const bool ok=r.value==number||Put(at+offsetof(Record,value),&number,4);
        AIMP_INFO("arrival number: '%s' -> '%s' without the exit's own script: %u (was %u)%s",from?from:"",destination,number,r.value,ok?"":" NOT WRITTEN");return;}
    AIMP_INFO("arrival number: never written in this game, so 0 (wanted %u for '%s')",number,destination);
}
std::string PictureJson(){
    AcquireSRWLockShared(&lock);const auto v=seen;ReleaseSRWLockShared(&lock);std::string shows=v.shows,entered=v.entered;
    for(auto* s:{&shows,&entered})for(auto& c:*s)if(c=='\\')c='/';
    char out[320];_snprintf_s(out,sizeof(out),_TRUNCATE,"{\"check\":%s,\"judged\":%u,\"last\":\"%s\",\"shows\":\"%s\",\"entered\":\"%s\",\"dropped\":%u,\"restores\":%u}",
        Config::Get().pictureCheck?"true":"false",v.judged,v.verdict,shows.c_str(),entered.c_str(),v.dropped,v.restores);return out;
}
bool NativeAvailable(){return Verify(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)))&&!faulted;}
void ArmCapture(){AcquireSRWLockExclusive(&lock);order=Order::Capture;haveCaptured=false;captured={};state="armed";ReleaseSRWLockExclusive(&lock);}
void ArmApply(Frozen&& f){AcquireSRWLockExclusive(&lock);order=Order::Apply;toApply=std::move(f);state="armed";ReleaseSRWLockExclusive(&lock);}
void Disarm(){AcquireSRWLockExclusive(&lock);order=Order::None;toApply={};captured={};haveCaptured=false;if(!std::strcmp(state,"armed"))state="idle";ReleaseSRWLockExclusive(&lock);}
void AtSwitch(uintptr_t base,const char* destination){
    AcquireSRWLockExclusive(&lock);const auto what=order;order=Order::None;Frozen in=std::move(toApply);toApply={};ReleaseSRWLockExclusive(&lock);
    if(what==Order::None)return;
    const char* result=nullptr;Frozen out;const auto began=GetTickCount64();
    if(!Verify(base))result="unknown_save_functions";
    else if(faulted)result="faulted_before";
    else result=what==Order::Capture?Capture(out,destination):Apply(in);
    AcquireSRWLockExclusive(&lock);
    if(what==Order::Capture&&!result){captured=std::move(out);haveCaptured=true;}
    state=result?result:what==Order::Capture?"captured":"applied";
    ReleaseSRWLockExclusive(&lock);
    if(result)AIMP_WARN("level state: %s at the switch: %s",what==Order::Capture?"not written":"not taken over cleanly",result);
    else AIMP_INFO("level state: %s at the switch in %llu ms",what==Order::Capture?"written":"the host's taken over, equal in all parts",GetTickCount64()-began);
}
bool TakeCaptured(Frozen& out){
    AcquireSRWLockExclusive(&lock);const bool ok=haveCaptured;if(ok){out=std::move(captured);captured={};haveCaptured=false;}ReleaseSRWLockExclusive(&lock);return ok;}
const char* NativeState(){AcquireSRWLockShared(&lock);const char* s=state;ReleaseSRWLockShared(&lock);return s;}
bool ReadRaw(Raw& out){
    if(!NativeAvailable())return false;Places p;if(!Find(p)||!ReadPlaces(p,out))return false;
    NpcPositionActor actors[RosterMax];const auto count=NpcPositionCapture(actors,RosterMax);
    for(unsigned i=0;i<count&&i<RosterMax;++i)out.roster.push_back({actors[i].leaf,actors[i].parent});
    return true;
}
}