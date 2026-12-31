#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace aimp::assets {
inline bool LevelFromModelPath(std::string_view path,std::string& level){
    if(path.size()>240)return false;
    std::string key(path);
    for(char& c:key){if(c=='/')c='\\';if(c>='a'&&c<='z')c-=32;}
    constexpr std::string_view prefix="DATA\\ENV\\PRODUCTION\\",suffix="\\RENDERABLE\\MODELS_LEVEL.BIN";
    if(!key.starts_with(prefix)||!key.ends_with(suffix)||key.size()<=prefix.size()+suffix.size())return false;
    auto name=key.substr(prefix.size(),key.size()-prefix.size()-suffix.size());
    if(name.size()>64)return false;
    for(char c:name)if(!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'))return false;
    level=name;return true;
}
inline bool ValidHash(std::string_view value){
    if(value.size()!=64)return false;
    for(char c:value)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
}
