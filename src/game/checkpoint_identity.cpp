#include "game/checkpoint_identity.h"
#include "game/checkpoint_slot.h"
#include "game/copy_overlap.h"
#include "game/save_guard.h"
#include "game/level_scope.h"
#include "game/level_registry.h"
#include "game/recorded_checkpoint.h"
#include "game/transferred_checkpoint.h"
#include "game/character_spawn.h"
#include "core/config.h"
#include "core/twin.h"
#include "core/file_digest.h"
#include "core/log.h"
#include <windows.h>
#include <bcrypt.h>
#include <climits>
#include <fstream>
#include <vector>
#include <sstream>

namespace aimp {namespace {
using Digest=load_wire::Digest;
SRWLOCK replayLock=SRWLOCK_INIT;
recorded_checkpoint::Snapshot replayCheckpoint;
transferred_checkpoint::Image transferImage;
bool replayReadHook=false;
// The load cycle's checkpoint file (game/checkpoint_slot.h). Read by every
// identity/image read; the transferred image is served only for the file the
// armed native load reads. Both under replayLock.
unsigned sessionSlot=1,transferSlot=1;
// The cycle's source when it is not the slot file itself (game/checkpoint_slot.h):
// a mission save read through Steam ("MSSV04.ais"), or a twin captured file on
// disk ([twin] checkpoint_file). Empty: the slot file. Under replayLock.
std::string sourceName,sourcePath;
struct ReplayGuard{ReplayGuard(){AcquireSRWLockExclusive(&replayLock);}~ReplayGuard(){ReleaseSRWLockExclusive(&replayLock);}};
bool Hash(const uint8_t* bytes,size_t size,Digest& out){
    out={};if(!bytes||!size||size>ULONG_MAX)return false;
    const auto lib=LoadLibraryExW(L"bcrypt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!lib)return false;
    auto open=reinterpret_cast<decltype(&BCryptOpenAlgorithmProvider)>(GetProcAddress(lib,"BCryptOpenAlgorithmProvider"));
    auto hash=reinterpret_cast<decltype(&BCryptHash)>(GetProcAddress(lib,"BCryptHash"));
    auto close=reinterpret_cast<decltype(&BCryptCloseAlgorithmProvider)>(GetProcAddress(lib,"BCryptCloseAlgorithmProvider"));
    BCRYPT_ALG_HANDLE algorithm=nullptr;bool ok=false;
    if(open&&hash&&close&&open(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0){
        ok=hash(algorithm,nullptr,0,const_cast<PUCHAR>(bytes),static_cast<ULONG>(size),out.data(),32)>=0;
        close(algorithm,0);
    }
    FreeLibrary(lib);return ok;
}
bool Hash(const std::vector<uint8_t>& bytes,Digest& out){return Hash(bytes.data(),bytes.size(),out);}
std::string Hex(const Digest& d){
    static const char digits[]="0123456789abcdef";std::string s(64,'0');
    for(size_t i=0;i<d.size();++i){s[2*i]=digits[d[i]>>4];s[2*i+1]=digits[d[i]&15];}
    return s;
}
// The installed build files cannot change under a running process (AI.exe and
// this DLL are mapped; the PAK is re-keyed by size, times and file id): each
// file version is hashed once per process (core/file_digest.h), not per check.
// Four identity checks per load used to read and hash ~38 MB each here.
bool HashFile(const std::string& path,Digest& out){return file_digest::Sha256(path,out);}
unsigned SessionSlot(){ReplayGuard guard;return sessionSlot;}
struct Source{std::string name,path;bool substituted=false;};
Source SessionSource(){ReplayGuard guard;Source s;
    s.substituted=!sourceName.empty()||!sourcePath.empty();
    s.name=!sourceName.empty()?sourceName:std::string(checkpoint_slot::FileName(sessionSlot));s.path=sourcePath;return s;}
int ReadSave(const char* name,uint8_t* bytes,int capacity){
    // Slots 0/1 are FileWrite/FileRead in both shipped v012/v013 interfaces.
    // This is the same verified accessor/ABI used by save_probe.cpp.
    __try {
        const auto api=GetModuleHandleA("steam_api.dll");if(!api)return -1;
        using Accessor=void*(*)();
        const auto accessor=reinterpret_cast<Accessor>(GetProcAddress(api,"SteamRemoteStorage"));
        if(!accessor)return -1;void* storage=accessor();if(!storage)return -1;
        const auto table=*reinterpret_cast<void***>(storage);if(!table||!table[1])return -1;
        using FileRead=int32_t(__thiscall*)(void*,const char*,void*,int32_t);
        return reinterpret_cast<FileRead>(table[1])(storage,name,bytes,capacity);
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
const char* BuildIdentityFor(const level_manifest::Manifest& level,load_wire::Identity& identity){
    identity={};load_wire::Identity result;
    char exe[MAX_PATH]{},module[MAX_PATH]{};HMODULE own=nullptr;
    if(!GetModuleFileNameA(nullptr,exe,MAX_PATH)||
       !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&CheckpointIdentityRead),&own)||!GetModuleFileNameA(own,module,MAX_PATH))return "build_path_unavailable";
    if(!HashFile(exe,result.executable)||result.executable!=level_scope::RetailExecutable)return "unsupported_executable";
    if(!HashFile(module,result.module))return "module_hash_unavailable";
    if(twin::Active()&&Config::Get().debugFakeVersion)result.module[0]^=0x5A;
    Digest canonical;
    // The level's installed archive, mapped to the canonical digest of its generated manifest.
    if(!HashFile(ModuleDir()+"\\"+level_scope::ArchivePath(level),result.archive)||
       !level_scope::Canonical(level,result.archive,canonical))return "unsupported_tech_comms_archive";
    // The identity carries the canonical manifest, not the file hash: the
    // append-only Taylor package keeps every authored payload, so a host with it
    // and a friend with stock data run the same world (load_wire::SameBuild
    // compares identities). Before this, a Taylor host and a stock friend were
    // refused at the load barrier (peer_build_assets_or_checkpoint_mismatch).
    result.archive=canonical;
    identity=result;return "verified";
}
// The active level's archive (game/active_level.h; TECH_COMMS unless a verified CHSV or a carried
// level transition activated another session level).
const char* BuildIdentity(load_wire::Identity& identity){return BuildIdentityFor(active_level::Manifest(),identity);}
// Twin testbed only: a captured save file on disk ([twin] checkpoint_file).
// 0 = absent or empty (Missing), -1 = unreadable.
int ReadDisk(const std::string& path,uint8_t* bytes,int capacity){
    const HANDLE f=CreateFileA(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_NOT_FOUND||GetLastError()==ERROR_PATH_NOT_FOUND?0:-1;
    DWORD read=0;const BOOL ok=ReadFile(f,bytes,DWORD(capacity),&read,nullptr);CloseHandle(f);
    return ok?int(read):-1;
}
enum class LocalSave { Verified,Unavailable,Missing,Unsupported,Changed,HashFailed };
const char* LocalSaveText(LocalSave s,bool substituted){
    switch(s){
    case LocalSave::Verified:return "verified";
    case LocalSave::Changed:return "checkpoint_changed_during_read";
    case LocalSave::HashFailed:return "checkpoint_hash_failed";
    // A configured mission save / captured file is refused by name, never
    // replaced by another save.
    case LocalSave::Missing:return substituted?"configured_checkpoint_missing":"unsupported_or_missing_tech_comms_CHSV01";
    case LocalSave::Unsupported:return substituted?"configured_checkpoint_not_tech_comms":"unsupported_or_missing_tech_comms_CHSV01";
    default:return "unsupported_or_missing_tech_comms_CHSV01";
    }
}
// The account's own CHSV01, read twice through RemoteStorage FileRead. One
// sentinel byte beyond the supported limit detects truncation by the FileRead
// capacity argument instead of hashing an oversized save prefix. `keep`
// receives the exact verified bytes. [debug] fake_checkpoint_mismatch affects
// identity copies only: never `keep`, never the native loader's buffer.
// What a read may do with the save's level. Identity reads (arming, a loading endpoint's re-check)
// activate it: the save is the world this endpoint is about to load. A host serving bytes never
// changes its level (its world is already running), and the fresh image's tail may come from a file
// of another level than the live world (a carried level transition left the file behind).
enum class SaveLevel { Activate,Keep,AnyLevel };
LocalSave ReadLocal(Digest& digest,std::vector<uint8_t>* keep,bool identityCopy,SaveLevel mode=SaveLevel::Activate){
    digest={};
    std::vector<uint8_t> first(4*1024*1024+1),second(first.size());
    // Twin save capture (game/save_guard.h) answers here too, also before the
    // FileRead probe (save_probe.cpp) is installed; idempotent after it.
    const Source source=SessionSource();const char* name=source.name.c_str();
    const auto read=[&](std::vector<uint8_t>& into){const int capacity=static_cast<int>(into.size());
        return source.path.empty()?save_guard::CapturedRead(name,into.data(),capacity,ReadSave(name,into.data(),capacity)):
            ReadDisk(source.path,into.data(),capacity);};
    int n=read(first);
    if(n<0)return LocalSave::Unavailable;
    const int fake=identityCopy?Config::Get().debugFakeCheckpointMismatch:0;
    static bool loggedFake=false;
    if(fake&&!loggedFake){loggedFake=true;
        AIMP_WARN("debug fake_checkpoint_mismatch=%d: this instance's %s identity copy is %s; native load bytes are untouched",
            fake,name,fake==2?"treated as absent":"perturbed (one byte flipped before hashing)");}
    if(fake==2)n=0;
    if(n==0)return LocalSave::Missing;
    if(n>int(first.size()))return LocalSave::Unsupported;
    // The save's level becomes the active level when it is a registered session level
    // (game/level_registry.h); otherwise the active level stays and the save is unsupported.
    if(mode==SaveLevel::Activate)level_registry::ActivateForCheckpoint(first.data(),unsigned(n));
    if(mode==SaveLevel::AnyLevel){char level[load_wire::CheckpointLevelBytes]{};
        if(!load_wire::CheckpointLevel(first.data(),unsigned(n),level))return LocalSave::Unsupported;}
    else if(!load_wire::SupportedCheckpoint(first.data(),unsigned(n)))return LocalSave::Unsupported;
    const int again=read(second);
    if(n!=again||std::memcmp(first.data(),second.data(),n))return LocalSave::Changed;
    first.resize(n);
    if(fake==1){auto copy=first;copy[copy.size()/2]^=0x5A;if(!Hash(copy,digest))return LocalSave::HashFailed;}
    else if(!Hash(first,digest))return LocalSave::HashFailed;
    if(keep)*keep=std::move(first);
    return LocalSave::Verified;
}
// Present thread. nullptr when nothing is staged (read the account's save).
const char* StagedIdentity(const load_wire::Identity& build,load_wire::Identity& identity){
    ReplayGuard guard;load_wire::Identity staged;
    const char* state=transferImage.IdentityFor(GetCurrentProcessId(),build,staged);
    if(state&&!std::strcmp(state,"verified"))identity=staged;
    return state;
}
}
const char* CheckpointIdentityRead(load_wire::Identity& identity,bool retainForReplay){
    identity={};load_wire::Identity result;const auto built=BuildIdentity(result);if(std::strcmp(built,"verified"))return built;
    // Recorded replay is offline-only and keeps the account's own capture.
    if(!retainForReplay)if(const char* staged=StagedIdentity(result,identity))return staged;
    std::vector<uint8_t> bytes;
    const auto* level=&active_level::Manifest();
    const auto local=ReadLocal(result.checkpoint,retainForReplay?&bytes:nullptr,!retainForReplay);
    if(local!=LocalSave::Verified)return LocalSaveText(local,SessionSource().substituted);
    if(level!=&active_level::Manifest()){const auto checkpoint=result.checkpoint;
        if(const auto rebuilt=BuildIdentity(result);std::strcmp(rebuilt,"verified"))return rebuilt;result.checkpoint=checkpoint;}
    if(retainForReplay){ReplayGuard guard;
        if(!replayReadHook||!replayCheckpoint.Capture(result,std::move(bytes),GetCurrentProcessId(),CharacterSpawnGeneration()))return "recorded_checkpoint_capture_refused";}
    identity=result;return "verified";
}
const char* CheckpointJoinIdentityRead(load_wire::Identity& identity){
    identity={};load_wire::Identity result;const auto built=BuildIdentity(result);if(std::strcmp(built,"verified"))return built;
    if(const char* staged=StagedIdentity(result,identity))return staged;
    const auto* level=&active_level::Manifest();
    const auto local=ReadLocal(result.checkpoint,nullptr,true);
    if(level!=&active_level::Manifest()){const auto checkpoint=result.checkpoint;
        if(const auto rebuilt=BuildIdentity(result);std::strcmp(rebuilt,"verified"))return rebuilt;result.checkpoint=checkpoint;}
    if(local==LocalSave::Missing||local==LocalSave::Unsupported){
        result.checkpoint={};identity=result;return "verified_without_checkpoint";}
    if(local!=LocalSave::Verified)return LocalSaveText(local,SessionSource().substituted);
    identity=result;return "verified";
}
const char* CheckpointTransitionIdentityRead(const level_manifest::Manifest& level,load_wire::Identity& identity){
    identity={};load_wire::Identity result;
    if(!level.session||(!Config::Get().flashback&&copy_overlap::Level(level.level)))return "level_transition_destination_not_a_session_level";
    const auto built=BuildIdentityFor(level,result);
    if(std::strcmp(built,"verified"))return !std::strcmp(built,"unsupported_tech_comms_archive")?"level_transition_destination_archive_unsupported":built;
    // No checkpoint is loaded: the level itself is the world both endpoints enter. Its "checkpoint"
    // digest names the level and its canonical archive, never a CHSV (load_wire::Valid needs it nonzero).
    std::vector<uint8_t> seed;const char tag[]="AIMP level transition v1";
    seed.insert(seed.end(),tag,tag+sizeof(tag));
    seed.insert(seed.end(),level.level,level.level+std::strlen(level.level)+1);
    seed.insert(seed.end(),level.canonical.begin(),level.canonical.end());
    if(!Hash(seed,result.checkpoint))return "level_transition_identity_hash_failed";
    identity=result;return "verified";
}
const char* CheckpointLevelIdentityRead(const load_wire::Digest& canonical,load_wire::Identity& identity){
    identity={};
    const auto* level=level_registry::FindByCanonical(canonical);
    if(!level)return "host_level_not_registered";
    if(!level->session)return "host_level_not_a_session_level";
    const char* built=BuildIdentityFor(*level,identity);
    if(!std::strcmp(built,"unsupported_tech_comms_archive"))return "host_level_archive_unsupported_here";
    return built;
}
const char* CheckpointServedLevelActivate(const uint8_t* bytes,unsigned count){
    char name[load_wire::CheckpointLevelBytes]{};
    if(!load_wire::CheckpointLevel(bytes,count,name))return "host_world_image_level_unreadable";
    const auto* level=level_registry::FindByNativeName(name);
    if(!level)return "host_world_level_not_registered";
    if(!level->session)return "host_world_level_not_a_session_level";
    if(level==&active_level::Manifest())return "verified";
    // The same check a loading endpoint's own save passes before its level becomes active: the retail
    // executable and this installation's archive of that level, accepted by its generated manifest.
    load_wire::Identity build;const char* built=BuildIdentityFor(*level,build);
    if(std::strcmp(built,"verified"))return !std::strcmp(built,"unsupported_tech_comms_archive")?"host_world_level_archive_unsupported":built;
    const auto* before=&active_level::Manifest();
    if(!level_registry::ActivateForCheckpoint(bytes,count))return "host_world_level_activation_refused";
    AIMP_WARN("checkpoint identity: the host's live world is %s (%s), not the active level %s (its session checkpoint file's); "
        "%s is now the active level: the level this host serves and plays",level->level,name,before->level,level->level);
    return "verified";
}
const char* CheckpointImageRead(std::vector<uint8_t>& bytes,load_wire::Digest& digest){
    bytes.clear();const auto local=ReadLocal(digest,&bytes,false,SaveLevel::Keep);
    if(local!=LocalSave::Verified){bytes.clear();digest={};}
    return LocalSaveText(local,SessionSource().substituted);
}
const char* CheckpointFileTailRead(std::vector<uint8_t>& bytes){
    bytes.clear();Digest digest{};const auto local=ReadLocal(digest,&bytes,false,SaveLevel::AnyLevel);
    if(local!=LocalSave::Verified)bytes.clear();
    return LocalSaveText(local,SessionSource().substituted);
}
const char* CheckpointBuildIdentityRead(load_wire::Identity& identity){return BuildIdentity(identity);}
bool CheckpointSha256(const uint8_t* bytes,size_t size,load_wire::Digest& digest){return Hash(bytes,size,digest);}
const char* CheckpointTransferStage(const load_wire::Identity& host,std::vector<uint8_t> bytes){
    // The load channel already verified these bytes; the owner of the native
    // substitution verifies what it will feed the loader once more.
    Digest digest;if(!Hash(bytes,digest))return "transferred_checkpoint_hash_failed";
    if(digest!=host.checkpoint)return "transferred_checkpoint_hash_mismatch";
    // The image names its level; it must be the session level whose canonical archive the host
    // announced, and this installation's archive of that level must be one its manifest accepts,
    // before that level becomes the active level here (a client adopting a host in another level).
    const auto* level=level_registry::ForCheckpoint(bytes.data(),unsigned(bytes.size()));
    if(!level||!level->session)return "transferred_checkpoint_unsupported";
    if(level->canonical!=host.archive)return "transferred_checkpoint_level_differs_from_host_archive";
    load_wire::Identity local;
    if(std::strcmp(BuildIdentityFor(*level,local),"verified")||!load_wire::SameBuild(local,host))
        return "transferred_checkpoint_level_archive_unsupported_here";
    if(!level_registry::ActivateForCheckpoint(bytes.data(),unsigned(bytes.size())))return "transferred_checkpoint_level_activation_refused";
    if(!load_wire::SupportedCheckpoint(bytes.data(),unsigned(bytes.size())))return "transferred_checkpoint_unsupported";
    ReplayGuard guard;
    return transferImage.Stage(host,std::move(bytes),digest,GetCurrentProcessId())?"staged":"transferred_checkpoint_stage_refused";
}
bool CheckpointTransferArmLoad(uint32_t generation,uint32_t nextGeneration,unsigned slot){ReplayGuard guard;
    if(slot>1)return false;
    transferSlot=slot;
    return replayReadHook&&transferImage.Arm(GetCurrentProcessId(),generation,nextGeneration,GetTickCount());}
void CheckpointSessionSlotSet(unsigned slot){ReplayGuard guard;sessionSlot=slot>1?1:slot;sourceName.clear();sourcePath.clear();}
void CheckpointSessionSourceSet(const std::string& steamName,const std::string& diskPath){ReplayGuard guard;
    sourceName=diskPath.empty()?steamName:std::string();sourcePath=diskPath;}
std::string CheckpointSessionSourceGet(){const auto s=SessionSource();return s.path.empty()?s.name:s.path;}
bool CheckpointSessionSourceSubstituted(){return SessionSource().substituted;}
unsigned CheckpointSessionSlotGet(){return SessionSlot();}
bool CheckpointTransferLoadFinish(uint32_t generation){ReplayGuard guard;return transferImage.Finish(GetCurrentProcessId(),generation);}
void CheckpointTransferRelease(const char* reason){ReplayGuard guard;transferImage.Release(reason);}
std::string CheckpointTransferJson(){ReplayGuard guard;const auto& t=transferImage;std::ostringstream o;
    o<<"{\"staged\":"<<(t.staged?"true":"false")<<",\"armed\":"<<(t.armed?"true":"false")
     <<",\"delivered\":"<<(t.delivered?"true":"false")<<",\"finished\":"<<(t.finished?"true":"false")
     <<",\"failed\":"<<(t.failed?"true":"false")<<",\"size\":"<<t.size<<",\"reads\":"<<t.reads
     <<",\"capacity\":"<<t.capacity<<",\"original\":"<<t.original<<",\"generation\":"<<t.generation
     <<",\"nextGeneration\":"<<t.nextGeneration<<",\"sha256\":\""<<(load_wire::HasCheckpoint(t.identity)?Hex(t.identity.checkpoint):"")
     <<"\",\"reason\":\""<<t.reason<<"\"}";return o.str();
}
bool CheckpointReplayBindSource(uint32_t start,uint32_t gen){ReplayGuard guard;return replayCheckpoint.Bind(start,gen);}
bool CheckpointReplaySealSource(uint32_t start){ReplayGuard guard;
    if(!replayCheckpoint.Seal(start))return false;
    const auto path=ModuleDir()+"\\aimp-agent\\multiplayer-recording.checkpoint";
    std::ofstream file(path+".tmp",std::ios::binary|std::ios::trunc);
    file.write(reinterpret_cast<const char*>(replayCheckpoint.bytes.data()),replayCheckpoint.bytes.size());file.close();
    return bool(file)&&MoveFileExA((path+".tmp").c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
const char* CheckpointReplayIdentityRead(load_wire::Identity& identity){
    identity={};load_wire::Identity build;const auto result=BuildIdentity(build);if(std::strcmp(result,"verified"))return result;
    ReplayGuard guard;return replayCheckpoint.Identity(GetCurrentProcessId(),CharacterSpawnGeneration(),build,identity)?"verified":"recorded_checkpoint_identity_unavailable";
}
bool CheckpointReplayLoadArm(uint32_t start,uint32_t gen,uint32_t next){ReplayGuard guard;return replayReadHook&&
    replayCheckpoint.Arm(GetCurrentProcessId(),gen,start,next,GetTickCount());}
void CheckpointReplayCancelBeforeDispatch(){ReplayGuard guard;replayCheckpoint.CancelBeforeDispatch();}
void CheckpointReplayAbandonLoad(){ReplayGuard guard;replayCheckpoint.Abandon();}
bool CheckpointReplayLoadFinish(uint32_t start,uint32_t gen){ReplayGuard guard;return replayCheckpoint.Finish(GetCurrentProcessId(),gen,start,GetTickCount());}
bool CheckpointReplayLoadReady(uint32_t start,uint32_t gen){ReplayGuard guard;return replayCheckpoint.Ready(GetCurrentProcessId(),gen,start);}
void CheckpointReplaySetReadHook(bool value){ReplayGuard guard;replayReadHook=value;}
int CheckpointReplayReadResult(uintptr_t caller,const char* file,void* data,int capacity,int original){
    // AI.exe654C66 is the observed native full-checkpoint FileRead return site;
    // identity-reader calls and unrelated slots cannot consume this lease.
    // Static audit (retail AI.exe): the save worker (RVA 6644F0, op 2) calls
    // RVA 654C10, which calls only ISteamRemoteStorage::FileRead. AI.exe's 21
    // SteamRemoteStorage() call sites use slots 0/1/2/3/15/16/17/21/24 only:
    // no FileExists (10) or GetFileSize (12). The catalog header read (RVA
    // 659490, return 6594B7) is deliberately not substituted.
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const bool exact=caller==base+0x654C66;
    if(!exact||!file)return original;
    // The transferred image answers only the file its armed load reads (the
    // load cycle's checkpoint slot); the offline recorded replay stays CHSV01.
    bool transfer=false,transferFile=false,replayFile=!std::strcmp(file,"CHSV01.ais");
    {ReplayGuard guard;transfer=transferImage.armed&&!transferImage.delivered;transferFile=checkpoint_slot::IsSlotFile(file,transferSlot);}
    if(transfer&&!transferFile)return original;
    if(!transfer&&!replayFile)return original;
    // Evidence only: what this account's own Steam read returned.
    Digest own{};
    const bool ownHashed=transfer&&data&&original>0&&original<=capacity&&Hash(static_cast<const uint8_t*>(data),size_t(original),own);
    int result=original;bool served=false;Digest expected{};const char* reason="";uint32_t reads=0;
    {ReplayGuard guard;
        transfer=transferImage.Read(exact,true,GetCurrentProcessId(),CharacterSpawnGeneration(),GetTickCount(),data,capacity,original,result);
        if(transfer){served=transferImage.delivered&&result>0&&result==int(transferImage.size);
            expected=transferImage.identity.checkpoint;reason=transferImage.reason;reads=transferImage.reads;}
        else replayCheckpoint.Read(exact,true,GetCurrentProcessId(),CharacterSpawnGeneration(),GetTickCount(),data,capacity,original,result);
    }
    if(transfer){
        Digest delivered{};
        const bool verified=served&&Hash(static_cast<const uint8_t*>(data),size_t(result),delivered)&&delivered==expected;
        if(verified)
            AIMP_INFO("checkpoint transfer: native %s FileRead at RVA 654C66 (preferred 00A54C66, live %08X) served %d "
                "transferred host bytes sha256=%s; capacity %d; this account's own read returned %d bytes%s%s; memory only, no Steam write",
                file,unsigned(caller),result,Hex(delivered).c_str(),capacity,original,ownHashed?" sha256=":"",ownHashed?Hex(own).c_str():"");
        else
            AIMP_ERR("checkpoint transfer: native %s FileRead at RVA 654C66 (live %08X) read %u NOT served (%s): "
                "capacity %d, original %d, result %d",file,unsigned(caller),reads,reason,capacity,original,result);
    }
    return result;
}
std::string CheckpointReplayJson(){ReplayGuard guard;const auto& r=replayCheckpoint;std::ostringstream o;
    o<<"{\"captured\":"<<(r.captured?"true":"false")<<",\"sealed\":"<<(r.sealed?"true":"false")
     <<",\"requested\":"<<(r.requested?"true":"false")<<",\"delivered\":"<<(r.delivered?"true":"false")
     <<",\"finished\":"<<(r.finished?"true":"false")<<",\"failed\":"<<(r.failed?"true":"false")
     <<",\"process\":"<<r.process<<",\"sourceGeneration\":"<<r.generation<<",\"nextGeneration\":"<<r.nextGeneration
     <<",\"sourceStartMs\":"<<r.sourceStartMs<<",\"beganAt\":"<<r.beganAt<<",\"readAt\":"<<r.readAt
     <<",\"reads\":"<<r.reads<<",\"bytes\":"<<r.bytes.size()<<",\"reason\":\""<<r.reason<<"\"}";return o.str();
}
}
