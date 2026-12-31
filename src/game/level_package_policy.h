#pragma once
// Level packages: the pure part (paths, manifest, when an open may be redirected).
//
// A level package is the complete Nina Taylor model (DisplayModel:TAYLOR 6D1DCF62, meshes, textures, materials,
// shaders, collision and morph rows) appended to one level's files by tools/character-assets, on this PC, from this
// PC's own installed game. Nothing in the game folder is replaced: when AI.exe opens one of the level's files to read
// it, level_package.cpp hands it the packaged file instead (game/intro_skip.cpp owns the CreateFile hooks).
// package.txt (written last by the tool) lists every file with the exact SHA-256 and size of the packaged file and of
// the installed file it was made from; one mismatch and the level stays stock.
#include "game/character_asset_policy.h"
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>
#include <string_view>

namespace aimp::level_package {
// tools/character-assets/Port.cs Files. Exactly these, once each, in any order.
inline constexpr std::array<std::string_view,16> Files={
    "RENDERABLE\\LEVEL_TEXTURES.ALL.PAK","RENDERABLE\\LEVEL_TEXTURE_HEADERS.ALL.BIN","RENDERABLE\\LEVEL_SHADERS_DX11.PAK",
    "RENDERABLE\\LEVEL_SHADERS_DX11_BIN.PAK","RENDERABLE\\LEVEL_SHADERS_DX11_IDX_REMAP.PAK","RENDERABLE\\LEVEL_MODELS.MTL",
    "RENDERABLE\\LEVEL_MODELS.CST","RENDERABLE\\LEVEL_MODELS.PAK","RENDERABLE\\MODELS_LEVEL.BIN","WORLD\\COLLISION.BIN",
    "WORLD\\MORPH_TARGET_DB.BIN","WORLD\\REDS.BIN","WORLD\\ENVIRONMENT_ANIMATION.DAT","WORLD\\COMMANDS.PAK",
    "WORLD\\COLLISION.MAP","WORLD\\MATERIAL_MAPPINGS.PAK"};
inline constexpr int MetadataFile=8;   // RENDERABLE\MODELS_LEVEL.BIN: the one file retail verifies (374CA0)

inline std::string Canonical(std::string_view path){
    std::string key(path);
    for(char& c:key){if(c=='/')c='\\';if(c>='a'&&c<='z')c-=32;}
    return key;
}
inline bool ValidLevel(std::string_view level){
    if(level.empty()||level.size()>64)return false;
    for(char c:level)if(!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'))return false;
    return true;
}
// The level and file index an opened path names, for a path relative to the game folder or below `gameDirectory`.
inline bool Parse(std::string_view path,std::string_view gameDirectory,std::string& level,int& file){
    if(path.empty()||path.size()>400)return false;
    std::string key=Canonical(path);
    if(!gameDirectory.empty()){
        std::string root=Canonical(gameDirectory);if(root.back()!='\\')root+='\\';
        if(key.starts_with(root))key.erase(0,root.size());
    }
    if(key.starts_with(".\\"))key.erase(0,2);
    constexpr std::string_view prefix="DATA\\ENV\\PRODUCTION\\";
    if(!key.starts_with(prefix))return false;
    const auto end=key.find('\\',prefix.size());if(end==std::string::npos)return false;
    const auto name=key.substr(prefix.size(),end-prefix.size()),rest=key.substr(end+1);
    if(!ValidLevel(name))return false;
    for(int i=0;i<int(Files.size());++i)if(rest==Files[i]){level=name;file=i;return true;}
    return false;
}
// Read-only opens of an existing file (GENERIC_READ, OPEN_EXISTING); anything that could write or create is untouched.
inline bool ReadOnlyOpen(uint32_t access,uint32_t disposition){
    constexpr uint32_t GenericRead=0x80000000u,Writes=0x40000000u|0x10000000u|0x00010000u|0x00040000u|0x00080000u|0x2u|0x4u|0x10u|0x100u;
    return disposition==3&&(access&(GenericRead|1u))!=0&&(access&Writes)==0;
}
struct FileEntry {std::string sha256,stockSha256,overlaySha256;uint64_t bytes=0,stockBytes=0,overlayBytes=0;bool listed=false;   // overlay*: version 2
    bool changed() const {return sha256!=stockSha256;}};
struct Package {std::string level;bool overlays=false;std::array<FileEntry,Files.size()> files{};};
// aimp-level-package 1
// level TECH_RND
// display TAYLOR 6D1DCF62
// file WORLD/COMMANDS.PAK <sha256> <bytes> <installed sha256> <installed bytes>     (16 of them)
// end
// Version 2 keeps a changed file as <file>.ovl (level_overlay.h) instead of whole, its row ending in <overlay sha256> <overlay bytes>;
// <sha256> <bytes> are still those of the whole file it stands for.
inline bool ParseManifest(const std::string& text,std::string_view level,Package& out){
    out={};if(text.size()>16384)return false;
    std::istringstream stream(text);std::string line;
    const auto next=[&]{if(!std::getline(stream,line))return false;if(!line.empty()&&line.back()=='\r')line.pop_back();return true;};
    if(!next()||(line!="aimp-level-package 1"&&line!="aimp-level-package 2"))return false;
    out.overlays=line.back()=='2';
    if(!next()||line!="level "+std::string(level)||!ValidLevel(level)||
       !next()||line!="display TAYLOR 6D1DCF62")return false;
    out.level=level;unsigned count=0;
    while(next()&&line!="end"){
        std::istringstream row(line);std::string kind,name,bytes,stockBytes,extra;FileEntry e;
        std::string overlayBytes;
        if(!(row>>kind>>name>>e.sha256>>bytes>>e.stockSha256>>stockBytes)||kind!="file")return false;
        const bool overlay=out.overlays&&e.changed();
        if((overlay&&!(row>>e.overlaySha256>>overlayBytes))||(row>>extra))return false;
        const auto number=[](const std::string& s,uint64_t& v){const auto r=std::from_chars(s.data(),s.data()+s.size(),v);
            return r.ec==std::errc{}&&r.ptr==s.data()+s.size()&&v>0&&v<=(1ull<<31);};
        if(!assets::ValidHash(e.sha256)||!assets::ValidHash(e.stockSha256)||!number(bytes,e.bytes)||!number(stockBytes,e.stockBytes))return false;
        if(overlay&&(!assets::ValidHash(e.overlaySha256)||!number(overlayBytes,e.overlayBytes)))return false;
        if(!e.changed()&&e.bytes!=e.stockBytes)return false;
        const auto key=Canonical(name);int index=-1;
        for(int i=0;i<int(Files.size());++i)if(key==Files[i])index=i;
        if(index<0||out.files[index].listed)return false;
        e.listed=true;out.files[index]=e;++count;
    }
    // "end" proves the file was written whole; metadata and commands always change when Taylor is appended.
    return line=="end"&&!next()&&count==Files.size()&&out.files[MetadataFile].changed()&&out.files[13].changed();
}
}
