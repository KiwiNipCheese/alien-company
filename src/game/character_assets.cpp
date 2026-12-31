#include "game/character_assets.h"
#include "game/character_asset_policy.h"
#include "game/level_package.h"
#include "core/file_digest.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <fstream>
#include <vector>
#include <cstring>

namespace aimp { namespace {
using VerifyFn=unsigned char(__cdecl*)(const char*,const void*,unsigned);
VerifyFn original=nullptr;
uintptr_t base=0;
// Shared per-process digest cache (core/file_digest.h): the boot-time AI.exe
// check seeds the entry the load identity and TECH_COMMS scope reuse.
bool HashMatches(const std::string& path,const std::string& expected){
    if(!assets::ValidHash(expected))return false;
    file_digest::Digest digest{};if(!file_digest::Sha256(path,digest))return false;
    constexpr char hex[]="0123456789abcdef";bool ok=true;
    for(unsigned i=0;i<32&&ok;++i)ok=expected[i*2]==hex[digest[i]>>4]&&expected[i*2+1]==hex[digest[i]&15];
    return ok;
}
bool CopyPath(const char* source,char (&out)[241]){
    if(!source)return false;
    __try {for(unsigned i=0;i<sizeof(out);++i){out[i]=source[i];if(!out[i])return true;}}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return false;
}
unsigned char __cdecl Verify(const char* path,const void* table,unsigned count){
    // Retail loader caller RVA3DBFA9; cdecl stack cleanup verified in its assembly.
    // Original verification can request process exit before returning false, so
    // approved mod bytes must be checked BEFORE that call, not after it.
    char safe[241]{};std::string level;
    if(reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x3DBFA9&&count==34&&
       CopyPath(path,safe)&&assets::LevelFromModelPath(safe,level)){
        // A level package was verified whole (exact SHA-256 of every file) and its files are held open without write
        // sharing; AI.exe reads the packaged metadata through the same redirect. Any other level: the installed file.
        if(LevelPackageServed(level.c_str())){
            AIMP_INFO("character assets: approved the verified package's model metadata level=%s callerRva=3DBFA9 thread=%lu",level.c_str(),GetCurrentThreadId());
            return 1;
        }
        const auto root=ModuleDir();std::ifstream manifest(root+"\\aimp-assets\\"+level+".sha256");
        std::string expected,extra;
        if(std::getline(manifest,expected)&&assets::ValidHash(expected)&&!std::getline(manifest,extra)&&
           HashMatches(root+"\\DATA\\ENV\\PRODUCTION\\"+level+"\\RENDERABLE\\MODELS_LEVEL.BIN",expected)){
            AIMP_INFO("character assets: approved exact model metadata level=%s sha256=%s callerRva=3DBFA9 thread=%lu",level.c_str(),expected.c_str(),GetCurrentThreadId());
            return 1;
        }
    }
    return original(path,table,count);
}
}
void InstallCharacterAssets(){
    if(original)return;
    if(!HashMatches(ModuleDir()+"\\AI.exe","dde66521798aae8c39ed4e7a3400f561fcecfff83619d1426b9e0cedf5819a90")){
        AIMP_WARN("character assets: unsupported executable; no hook");return;
    }
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // PUSH -1; PUSH relocated exception handler preferredVA0112D32B.
    const auto target=reinterpret_cast<const unsigned char*>(base+0x374CA0);
    uint32_t handler=0;std::memcpy(&handler,target+3,4);
    if(target[0]!=0x6a||target[1]!=0xff||target[2]!=0x68||handler!=base+0xD2D32B){
        AIMP_WARN("character assets: integrity function signature mismatch");return;
    }
    bool ok=HookFunction(const_cast<unsigned char*>(target),reinterpret_cast<void*>(&Verify),reinterpret_cast<void**>(&original));
    AIMP_INFO("character assets: scoped metadata hook=%d RVA=374CA0 preferredVA=00774CA0 liveVA=%08X; unlisted files retain native checks",ok,static_cast<unsigned>(base+0x374CA0));
}
}
