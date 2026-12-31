#include "game/level_package.h"
#include "game/level_overlay.h"
#include "game/level_package_policy.h"
#include "core/config.h"
#include "core/file_digest.h"
#include "core/log.h"
#include <windows.h>
#include <fstream>
#include <iterator>
#include <map>

namespace aimp { namespace {
using namespace level_package;
struct Level {bool served=false;std::string directory,reason;Package package;HANDLE held[Files.size()]{};};
SRWLOCK g_lock=SRWLOCK_INIT;
std::map<std::string,Level> g_levels;   // verdict per level, for the life of the process
std::string g_last;uint32_t g_redirects=0;

std::string Overlay(){const auto c=LevelOverlayRead();return "{\"opened\":"+std::to_string(c.opened)+",\"live\":"+std::to_string(c.live)+",\"reads\":"+std::to_string(c.reads)+
    ",\"asyncReads\":"+std::to_string(c.asyncReads)+",\"failed\":"+std::to_string(c.failed)+",\"mb\":"+std::to_string(c.bytes>>20)+",\"slowestMs\":"+std::to_string(c.slowestMs)+"}";}
bool FromGame(const void* caller){
    static const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    static const auto size=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew)->OptionalHeader.SizeOfImage;
    return reinterpret_cast<uintptr_t>(caller)-base<size;
}
std::string Root(){
    const std::string& configured=Config::Get().levelPackages;
    if(!_stricmp(configured.c_str(),"off"))return {};
    return configured.empty()?ModuleDir()+"\\aimp-packages":configured;
}
bool Matches(const std::string& path,const std::string& sha256,uint64_t bytes){
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExA(path.c_str(),GetFileExInfoStandard,&info)||
       ((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow)!=bytes)return false;
    file_digest::Digest digest{};if(!file_digest::Sha256(path,digest,1ull<<31))return false;
    constexpr char hex[]="0123456789abcdef";
    for(unsigned i=0;i<32;++i)if(sha256[i*2]!=hex[digest[i]>>4]||sha256[i*2+1]!=hex[digest[i]&15])return false;
    return true;
}
// Everything or nothing: a level must never load half stock, half packaged.
Level Verify(const std::string& level){
    Level v;const auto root=Root();if(root.empty()){v.reason="off";return v;}
    v.directory=root+"\\"+level;
    std::ifstream file(v.directory+"\\package.txt",std::ios::binary);
    if(!file){v.reason="no_package";return v;}
    const std::string text((std::istreambuf_iterator<char>(file)),{});
    if(!ParseManifest(text,level,v.package)){v.reason="manifest_invalid";return v;}
    if(v.package.overlays&&!LevelOverlayInstall()){v.reason="overlay_hooks_missing";return v;}
    const auto started=GetTickCount64();const auto installed=ModuleDir()+"\\DATA\\ENV\\PRODUCTION\\"+level+"\\";
    for(size_t i=0;i<Files.size()&&v.reason.empty();++i){
        const auto& e=v.package.files[i];const std::string name(Files[i]);
        // The installed file must be the one this package was made from: the two installations then hold the same level.
        if(!Matches(installed+name,e.stockSha256,e.stockBytes)){v.reason="installed_file_differs: "+name;break;}
        if(!e.changed())continue;
        const auto path=v.directory+"\\"+name+(v.package.overlays?".ovl":"");
        v.held[i]=CreateFileA(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(v.held[i]==INVALID_HANDLE_VALUE){v.held[i]=nullptr;v.reason="packaged_file_unreadable: "+name;break;}
        if(v.package.overlays?!Matches(path,e.overlaySha256,e.overlayBytes):!Matches(path,e.sha256,e.bytes))v.reason="packaged_file_differs: "+name;
    }
    v.served=v.reason.empty();
    if(!v.served)for(auto& h:v.held)if(h){CloseHandle(h);h=nullptr;}
    AIMP_INFO("level package: %s %s%s in %llu ms (%s)",level.c_str(),v.served?"verified and served":"refused, the installed level is used: ",
        v.reason.c_str(),static_cast<unsigned long long>(GetTickCount64()-started),v.directory.c_str());
    return v;
}
// Under g_lock. The first question about a level decides it for the process.
const Level& Verdict(const std::string& level){
    auto found=g_levels.find(level);
    if(found==g_levels.end())found=g_levels.emplace(level,Verify(level)).first;
    return found->second;
}
}
bool LevelPackagesConfigured(){return !Root().empty();}
bool LevelPackageRedirect(const char* path,uint32_t access,uint32_t disposition,const void* caller,std::string& packaged,std::string& installed){
    std::string level;int file=-1;installed.clear();
    if(!path||!ReadOnlyOpen(access,disposition)||!FromGame(caller)||!Parse(path,ModuleDir(),level,file))return false;
    AcquireSRWLockExclusive(&g_lock);
    const auto& v=Verdict(level);const bool redirect=v.served&&v.package.files[file].changed();
    if(redirect){packaged=v.directory+"\\"+std::string(Files[file]);
        if(v.package.overlays){packaged+=".ovl";installed=ModuleDir()+"\\DATA\\ENV\\PRODUCTION\\"+level+"\\"+std::string(Files[file]);}++g_redirects;g_last=packaged;}
    const auto count=g_redirects;ReleaseSRWLockExclusive(&g_lock);
    if(redirect&&count<=64)AIMP_INFO("level package: AI.exe opens %s -> %s",path,packaged.c_str());
    return redirect;
}
bool LevelPackageServed(const char* level){
    if(!level)return false;
    const auto key=Canonical(level);if(!ValidLevel(key))return false;
    AcquireSRWLockExclusive(&g_lock);const bool served=Verdict(key).served;ReleaseSRWLockExclusive(&g_lock);return served;
}
std::vector<std::string> LevelPackageFiles(const char* name){
    std::vector<std::string> out;if(!name)return out;
    const auto level=Canonical(name),root=Root();if(root.empty()||!ValidLevel(level))return out;
    AcquireSRWLockShared(&g_lock);const bool known=g_levels.count(level)!=0;ReleaseSRWLockShared(&g_lock);if(known)return out;
    const auto directory=root+"\\"+level;std::ifstream file(directory+"\\package.txt",std::ios::binary);if(!file)return out;
    const std::string text((std::istreambuf_iterator<char>(file)),{});Package package;if(!ParseManifest(text,level,package))return out;
    for(size_t i=0;i<Files.size();++i){
        out.push_back(ModuleDir()+"\\DATA\\ENV\\PRODUCTION\\"+level+"\\"+std::string(Files[i]));      // the very spelling Verify asks with
        if(package.files[i].changed())out.push_back(directory+"\\"+std::string(Files[i])+(package.overlays?".ovl":""));}
    return out;
}
std::string LevelPackageStatusJson(){
    const auto escape=[](const std::string& s){std::string r;for(char c:s){if(c=='\\'||c=='"')r+='\\';r+=c;}return r;};
    AcquireSRWLockShared(&g_lock);
    std::string served,refused;
    for(const auto& [level,v]:g_levels){
        if(v.served)served+=(served.empty()?"\"":",\"")+level+"\"";
        else if(v.reason!="no_package"&&v.reason!="off")refused+=(refused.empty()?"\"":",\"")+level+": "+escape(v.reason)+"\"";
    }
    const auto json="{\"directory\":\""+escape(Root())+"\",\"served\":["+served+"],\"refused\":["+refused+"],\"redirects\":"+
        std::to_string(g_redirects)+",\"overlay\":"+Overlay()+",\"last\":\""+escape(g_last)+"\"}";
    ReleaseSRWLockShared(&g_lock);return json;
}
}
