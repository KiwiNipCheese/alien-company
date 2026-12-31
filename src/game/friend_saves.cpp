// The friend's things go back to the save too: when, and where they are kept (game/friend_saves.h).
#include "game/friend_saves.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/character_spawn.h"
#include "game/fresh_checkpoint_image.h"
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <vector>

namespace aimp { namespace {
namespace fs=friend_saves;
constexpr uint32_t kSerialize=0x530A50,kRestore=0x385630,kImage=0x134EF84;
constexpr uint32_t kLevelStore=0x38CC2F;     // 38CAE0 brings back a level's own state at a level change: no load of a save
using SerializeFn=void(__thiscall*)(void*,uint32_t*);
using RestoreFn=void(__thiscall*)(void*);
SerializeFn serializeOriginal=nullptr;RestoreFn restoreOriginal=nullptr;
uintptr_t base=0;std::atomic<bool> on{false};bool tried=false;
SRWLOCK lock=SRWLOCK_INIT;
fs::Timeline line;std::deque<fs::Entry> recent;     // the newest entries, those not on the disk yet included
std::string folder;const char* last="none";
unsigned saves=0,loads=0,joins=0,found=0,missed=0,written=0,failed=0,levelStores=0;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
fs::Key KeyAt(uintptr_t image){fs::Key k;__try{k=fs::KeyOf(reinterpret_cast<const uint8_t*>(image),fs::ImageBytes);}__except(EXCEPTION_EXECUTE_HANDLER){k.used=0;}return k;}
fs::Key KeyNow(){uint32_t image=0;return Copy(base+kImage,&image,4)&&image?KeyAt(image):fs::Key{};}
std::string PathOf(const fs::Key& k){char name[64];_snprintf_s(name,sizeof(name),_TRUNCATE,"\\%016llX-%X.txt",static_cast<unsigned long long>(k.hash),k.used);return folder+name;}
std::string Folder(){
    char path[MAX_PATH]{};HMODULE self=nullptr;
    if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCSTR>(&Folder),&self)||
       !GetModuleFileNameA(self,path,sizeof(path)))return {};
    std::string s=path;const auto cut=s.find_last_of('\\');return cut==std::string::npos?std::string{}:s.substr(0,cut)+"\\aimp-friend-items";}
void Prune(size_t most){
    struct Old {uint64_t at;std::string name;};std::vector<Old> all;WIN32_FIND_DATAA d{};
    const HANDLE h=FindFirstFileA((folder+"\\*.txt").c_str(),&d);if(h==INVALID_HANDLE_VALUE)return;
    do if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))all.push_back({uint64_t(d.ftLastWriteTime.dwHighDateTime)<<32|d.ftLastWriteTime.dwLowDateTime,d.cFileName});
    while(FindNextFileA(h,&d));
    FindClose(h);if(all.size()<=most)return;
    std::sort(all.begin(),all.end(),[](const Old& a,const Old& b){return a.at<b.at;});
    for(size_t i=0;i+most<all.size();++i)DeleteFileA((folder+"\\"+all[i].name).c_str());}
struct Job {std::string path,text;};
SRWLOCK diskLock=SRWLOCK_INIT;
void CALLBACK Store(PTP_CALLBACK_INSTANCE,void* raw){
    Job* job=static_cast<Job*>(raw);AcquireSRWLockExclusive(&diskLock);
    CreateDirectoryA(folder.c_str(),nullptr);const std::string temporary=job->path+".tmp";DWORD done=0,error=0;bool ok=false;
    const HANDLE f=CreateFileA(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f!=INVALID_HANDLE_VALUE){ok=WriteFile(f,job->text.data(),DWORD(job->text.size()),&done,nullptr)&&done==job->text.size();error=GetLastError();CloseHandle(f);
        ok=ok&&MoveFileExA(temporary.c_str(),job->path.c_str(),MOVEFILE_REPLACE_EXISTING);if(!ok)error=GetLastError();}
    else error=GetLastError();
    if(ok)Prune(fs::MostKept);
    ReleaseSRWLockExclusive(&diskLock);
    {Lock l;++(ok?written:failed);}
    if(!ok)AIMP_WARN("friend items: not written beside the mod (%lu); they are kept until this game ends",error);
    delete job;}
// Under `lock`.
void Keep(const fs::Entry& e){
    for(auto it=recent.begin();it!=recent.end();++it)if(it->key==e.key){recent.erase(it);break;}
    recent.push_back(e);if(recent.size()>24)recent.pop_front();
    if(folder.empty())return;
    auto* job=new Job{PathOf(e.key),fs::Write(e)};if(!TrySubmitThreadpoolCallback(&Store,job,nullptr)){delete job;++failed;}}
bool Look(const fs::Key& k,fs::Entry& out){
    {Lock l;for(const auto& e:recent)if(e.key==k){out=e;return true;}}
    if(folder.empty())return false;
    const HANDLE f=CreateFileA(PathOf(k).c_str(),GENERIC_READ|FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    char text[32768];DWORD n=0;const bool read=ReadFile(f,text,sizeof(text),&n,nullptr)&&n&&n<sizeof(text);
    if(read){FILETIME now;GetSystemTimeAsFileTime(&now);SetFileTime(f,nullptr,nullptr,&now);}     // one that is played stays
    CloseHandle(f);
    if(read&&fs::Read(std::string(text,n),out)&&out.key==k)return true;
    AIMP_WARN("friend items: the entry of this save cannot be read; it counts as none");out={};return false;}
void Saved(){
    const auto key=KeyNow();if(!key){AIMP_WARN("friend items: a save was made, and its image cannot be read; nothing is kept with it");return;}
    fs::Entry e;bool any;{Lock l;++saves;any=line.Save(key,e);if(any)Keep(e);last="saved";}
    if(any)AIMP_INFO("friend items: a save was made (%016llX, %u bytes); the things of %u friend(s) are kept with it",static_cast<unsigned long long>(key.hash),key.used,e.count);}
void Loaded(uint32_t from){
    if(from==kLevelStore){Lock l;++levelStores;return;}
    const auto key=KeyNow();if(!key)return;
    fs::Entry e;const bool have=Look(key,e);const auto generation=CharacterSpawnGeneration();
    {Lock l;++loads;++(have?found:missed);line.Load(key,have?&e:nullptr,generation==UINT32_MAX?0:generation,GetTickCount());last=have?"loaded":"loaded_without_entry";}
    AIMP_INFO("friend items: a save is loaded (%016llX, %u bytes, from %06X): %s",static_cast<unsigned long long>(key.hash),key.used,from,
        have?"the friend's things of then are kept with it":"nothing is kept with it");}
void __fastcall Serialize_hook(void* self,void*,uint32_t* token){
    // The image made for a friend that joins is no save (fresh_checkpoint.cpp).
    uint32_t t[2]{};const bool ours=Copy(reinterpret_cast<uintptr_t>(token),t,8)&&t[0]==fresh_checkpoint_image::Token[0]&&t[1]==fresh_checkpoint_image::Token[1];
    serializeOriginal(self,token);
    if(!ours&&on)Saved();}
void __fastcall Restore_hook(void* self,void*){
    const auto from=uint32_t(reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
    if(on)Loaded(from);
    restoreOriginal(self);}
}
void FriendSavesInstall(uintptr_t module){
    if(tried)return;tried=true;base=module;
    if(!Config::Get().friendItemsWithSave||!Config::Get().rejoinInventory){AIMP_INFO("friend items: off ([net] friend_items_with_save, rejoin_inventory); a joining friend has its newest things");return;}
    folder=Folder();
    if(twin::Active()&&!twin::KeepsFriendItems())Prune(0);      // a test starts with none
    // push ebp; mov ebp,esp; push -1; push handler  /  push ebx; push esi; push edi; mov ebx,ecx; mov ecx,[manager]; push 1
    const uint8_t serialize[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68},restore[]={0x53,0x56,0x57,0x8B,0xD9,0x8B,0x0D};uint8_t a[sizeof(serialize)]{},b[sizeof(restore)]{},c=0;
    const bool known=Copy(base+kSerialize,a,sizeof(a))&&!std::memcmp(a,serialize,sizeof(a))&&Copy(base+kRestore,b,sizeof(b))&&!std::memcmp(b,restore,sizeof(b))&&Copy(base+kRestore+0xB,&c,1)&&c==0x6A;
    if(known&&HookFunction(reinterpret_cast<void*>(base+kSerialize),reinterpret_cast<void*>(&Serialize_hook),reinterpret_cast<void**>(&serializeOriginal))&&
       HookFunction(reinterpret_cast<void*>(base+kRestore),reinterpret_cast<void*>(&Restore_hook),reinterpret_cast<void**>(&restoreOriginal)))on=true;
    if(on)AIMP_INFO("friend items: the friend's things are kept with each save of this host");
    else AIMP_WARN("friend items: the game's save functions are not the known ones; a joining friend has its newest things, as before");}
bool FriendSavesOn(){return on;}
void FriendSavesNote(uint64_t peer,const FullPlayerEquipmentState& bag){
    if(!on)return;const auto generation=CharacterSpawnGeneration();Lock l;line.Note(peer,bag,generation==UINT32_MAX?0:generation,GetTickCount());}
void FriendSavesHealth(uint64_t peer,uint32_t health,uint32_t maximum){
    if(!on)return;const auto generation=CharacterSpawnGeneration();fs::Entry e;bool joined;
    {Lock l;joined=line.Health(peer,health,maximum,generation==UINT32_MAX?0:generation,GetTickCount(),e);if(joined){++joins;Keep(e);last="joined";}}
    if(joined)AIMP_INFO("friend items: this world's save (%016llX) knew nothing of the friend; what it has now is kept with it",static_cast<unsigned long long>(e.key.hash));}
fs::Source FriendSavesFor(uint64_t peer,fs::Friend& out){Lock l;return line.For(peer,out);}
bool FriendSavesHolds(const uint8_t* save,size_t size,uint64_t peer){
    if(!on)return false;
    const auto key=fs::KeyOf(save,size);fs::Entry e;return key&&Look(key,e)&&(peer?e.Find(peer)!=nullptr:e.count!=0);}
std::string FriendSavesJson(){
    Lock l;char out[420];
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"on\":%s,\"save\":\"%016llX-%X\",\"last\":\"%s\",\"friendsHere\":%u,\"friendsInSave\":%u,\"saves\":%u,\"loads\":%u,\"found\":%u,"
        "\"missed\":%u,\"joins\":%u,\"levelStores\":%u,\"written\":%u,\"failed\":%u}",on?"true":"false",static_cast<unsigned long long>(line.key.hash),line.key.used,last,
        line.here.count,line.saved.count,saves,loads,found,missed,joins,levelStores,written,failed);
    return out;}
}
