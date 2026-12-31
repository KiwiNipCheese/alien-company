// game/level_package.h: the manifest and path policy, and the redirect against real files (a small installation made
// next to this test). A level is served whole or not at all; only reads by the game's own module are redirected.
#include "game/level_package.h"
#include "game/level_package_policy.h"
#include "core/config.h"
#include "core/file_digest.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
using namespace aimp;
namespace lp=aimp::level_package;
namespace fs=std::filesystem;

Config& Config::Get(){static Config config;return config;}
namespace aimp {bool HookFunctionBatch(const FunctionHook* h,size_t n){for(size_t i=0;i<n;++i)*h[i].original=h[i].target;return true;}}

static std::string Hex(const std::string& path){
    file_digest::Digest d{};assert(file_digest::Sha256(path,d));std::string s;char b[3];
    for(uint8_t v:d){sprintf_s(b,"%02x",v);s+=b;}return s;
}
static void WriteText(const fs::path& path,const std::string& text){
    fs::create_directories(path.parent_path());std::ofstream(path,std::ios::binary)<<text;
}
static std::string Slash(std::string s){for(char& c:s)if(c=='\\')c='/';return s;}

// An installed level and its package; the last two files are the ones Taylor's append leaves alone (not stored).
static std::string Make(const std::string& level,const std::function<void(const fs::path&)>& damage=[](const fs::path&){}){
    const fs::path installed=fs::path(ModuleDir())/"DATA/ENV/PRODUCTION"/level,package=fs::path(ModuleDir())/"test-packages"/level;
    std::error_code ignored;fs::remove_all(installed,ignored);fs::remove_all(package,ignored);
    std::string text="aimp-level-package 1\nlevel "+level+"\ndisplay TAYLOR 6D1DCF62\n";
    for(size_t i=0;i<lp::Files.size();++i){
        const std::string name(lp::Files[i]);const bool changed=i<14;
        WriteText(installed/name,"installed "+name);if(changed)WriteText(package/name,"packaged "+level+" "+name);
        const auto stock=(installed/name).string(),now=changed?(package/name).string():stock;
        text+="file "+Slash(name)+" "+Hex(now)+" "+std::to_string(fs::file_size(now))+" "+Hex(stock)+" "+std::to_string(fs::file_size(stock))+"\n";
    }
    WriteText(package/"package.txt",text+"end\n");damage(package);return text;
}
static bool Opens(const std::string& path,std::string& out,const void* caller=reinterpret_cast<const void*>(&Make)){
    out.clear();std::string installed;return LevelPackageRedirect(path.c_str(),GENERIC_READ,OPEN_EXISTING,caller,out,installed)&&installed.empty();
}

int main(){
    // --- paths --------------------------------------------------------------
    std::string level;int file=-1;
    assert(lp::Parse("data/ENV/Production/Tech_RnD/World/commands.pak","",level,file)&&level=="TECH_RND"&&file==13);
    assert(lp::Parse("E:\\Game\\DATA\\ENV\\PRODUCTION\\ENG_ALIEN_NEST\\RENDERABLE\\MODELS_LEVEL.BIN","e:/game",level,file)&&
           level=="ENG_ALIEN_NEST"&&file==lp::MetadataFile);
    for(const char* path:{"","DATA\\ENV\\PRODUCTION\\TECH_RND\\WORLD\\LIGHTS.BIN","DATA\\ENV\\PRODUCTION\\..\\WORLD\\COMMANDS.PAK",
        "DATA\\ENV\\GLOBAL\\WORLD\\COMMANDS.PAK","DATA\\ENV\\PRODUCTION\\TECH_RND\\..\\TECH_HUB\\WORLD\\COMMANDS.PAK",
        "D:\\Other\\DATA\\ENV\\PRODUCTION\\TECH_RND\\WORLD\\COMMANDS.PAK","DATA\\ENV\\PRODUCTION\\WORLD\\COMMANDS.PAK",
        "DATA\\ENV\\PRODUCTION\\TECH_RND\\WORLD\\COMMANDS.PAK.bak"})assert(!lp::Parse(path,"E:\\Game",level,file));
    assert(lp::ReadOnlyOpen(GENERIC_READ,OPEN_EXISTING)&&!lp::ReadOnlyOpen(GENERIC_READ|GENERIC_WRITE,OPEN_EXISTING)&&
           !lp::ReadOnlyOpen(GENERIC_READ,CREATE_ALWAYS)&&!lp::ReadOnlyOpen(GENERIC_READ,OPEN_ALWAYS)&&
           !lp::ReadOnlyOpen(FILE_READ_DATA|FILE_APPEND_DATA,OPEN_EXISTING)&&!lp::ReadOnlyOpen(GENERIC_READ|DELETE,OPEN_EXISTING)&&
           !lp::ReadOnlyOpen(0,OPEN_EXISTING));

    // --- manifest -----------------------------------------------------------
    Config::Get().levelPackages=ModuleDir()+"\\test-packages";
    const std::string good=Make("PKG_GOOD");lp::Package package;
    assert(lp::ParseManifest(good+"end\n","PKG_GOOD",package)&&package.files[13].changed()&&!package.files[14].changed());
    assert(lp::ParseManifest(good+"end","PKG_GOOD",package));
    assert(!lp::ParseManifest(good,"PKG_GOOD",package));                                 // written only in part
    assert(!lp::ParseManifest(good+"end\n","PKG_OTHER",package));                        // another level's package
    assert(!lp::ParseManifest(good+"end\nfile x\n","PKG_GOOD",package));
    const auto at=good.find("file ");const auto line=good.substr(at,good.find('\n',at)-at+1);
    assert(!lp::ParseManifest(good+line+"end\n","PKG_GOOD",package));                    // a file twice
    {std::string less=good;less.erase(at,line.size());assert(!lp::ParseManifest(less+"end\n","PKG_GOOD",package));}
    {std::string other=good;other.replace(other.find("WORLD/REDS.BIN"),14,"WORLD/REDZ.BIN");assert(!lp::ParseManifest(other+"end\n","PKG_GOOD",package));}
    {std::string wrong=good;wrong.replace(wrong.find("6D1DCF62"),8,"5B283D7F");assert(!lp::ParseManifest(wrong+"end\n","PKG_GOOD",package));}

    // --- served ---------------------------------------------------------------
    std::string out;const std::string commands="DATA\\ENV\\PRODUCTION\\PKG_GOOD\\WORLD\\COMMANDS.PAK";
    const std::string packaged=ModuleDir()+"\\test-packages\\PKG_GOOD\\WORLD\\COMMANDS.PAK";
    const void* foreign=reinterpret_cast<const void*>(GetProcAddress(GetModuleHandleA("kernel32.dll"),"CreateFileA"));
    assert(!Opens(commands,out,foreign));                                                 // not the game's own code
    {std::string installed;assert(!LevelPackageRedirect(commands.c_str(),GENERIC_READ|GENERIC_WRITE,OPEN_EXISTING,reinterpret_cast<const void*>(&Make),out,installed));}
    assert(Opens(commands,out)&&out==packaged);
    assert(Opens(ModuleDir()+"/data/env/production/pkg_good/renderable/level_textures.all.pak",out));
    assert(!Opens("DATA\\ENV\\PRODUCTION\\PKG_GOOD\\WORLD\\COLLISION.MAP",out)&&out.empty());     // unchanged: installed file
    assert(LevelPackageServed("PKG_GOOD")&&LevelPackageServed("pkg_good")&&!LevelPackageServed("..\\x")&&!LevelPackageServed(nullptr));
    assert(!DeleteFileA(packaged.c_str()));                                               // cannot be swapped under the process
    // AI.exe opens with FILE_SHARE_READ only (4627E0): the held handle must not refuse that.
    {const HANDLE h=CreateFileA(packaged.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
     assert(h!=INVALID_HANDLE_VALUE);CloseHandle(h);}

    // --- all or nothing --------------------------------------------------------
    const auto refused=[&](const std::string& name,const std::function<void(const fs::path&)>& damage){
        Make(name,damage);
        for(const auto f:lp::Files)assert(!Opens("DATA\\ENV\\PRODUCTION\\"+name+"\\"+std::string(f),out));
        assert(!LevelPackageServed(name.c_str()));};
    refused("PKG_NONE",[](const fs::path& p){fs::remove_all(p);});
    refused("PKG_PARTIAL",[](const fs::path& p){fs::remove(p/"package.txt");});
    refused("PKG_MISSING",[](const fs::path& p){fs::remove(p/"RENDERABLE/LEVEL_MODELS.PAK");});
    refused("PKG_FLIPPED",[](const fs::path& p){std::fstream f(p/"WORLD/REDS.BIN",std::ios::in|std::ios::out|std::ios::binary);f.put('X');});
    refused("PKG_UPDATED",[](const fs::path&){WriteText(fs::path(ModuleDir())/"DATA/ENV/PRODUCTION/PKG_UPDATED/WORLD/COMMANDS.PAK","another install");});
    const auto json=LevelPackageStatusJson();
    assert(json.find("\"served\":[\"PKG_GOOD\"]")!=std::string::npos&&json.find("PKG_UPDATED: installed_file_differs: WORLD")!=std::string::npos);

    Config::Get().levelPackages="off";Make("PKG_OFF");
    assert(!LevelPackagesConfigured()&&!Opens("DATA\\ENV\\PRODUCTION\\PKG_OFF\\WORLD\\COMMANDS.PAK",out));
    std::puts("level package PASS: exact manifest, whole-level verdict, game-module reads only, held files");
}
