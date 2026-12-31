#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
namespace aimp::twin_items {
// Twin testbed item levers (game/twin_items.h): the radial menu is not scriptable,
// so a scenario selects, grants and uses items through the retail functions the
// radial menu and the held graphs call. Pure parsing, tested offline.
//   twin-give:<item>[:<n>]   3AA4E0 grant (n 1..99, default 1: ammunition comes in boxes) to the local inventory
//   twin-ammo:<kind>         3AD7E0(weapon,kind): the selected weapon's ammunition type, as the radial menu picks it
//   twin-select:<item>       3D4520(inventory,row): the radial pick of that inventory row
//   twin-select:slot<N>      3D7860(controller,N,draw,0): weapon slot N (0..6), 10 holsters
//   twin-use                 38EB50: the selected item's use (medkit heal, then one debit)
//   twin-use:activate        39CB30: the held graph's OnActivate (what activate_item reaches)
//   twin-throw               3D4830: throw the selected held item along the camera
enum class Kind : uint8_t { None, Give, SelectItem, SelectSlot, Use, Activate, Throw, Ammo };
struct Op {
    Kind kind=Kind::None;
    char name[32]{};
    uint32_t slot=0,count=0;
};
constexpr uint32_t MaxGive=99;
constexpr uint32_t MaxAmmoKind=38;
constexpr uint32_t HolsterSlot=10;
// A catalog item name (DATA\GBL_ITEM.BML keys are lower-case with digits and '_').
inline bool ValidName(const char* text,size_t n){
    if(!n||n>=sizeof(Op::name))return false;
    for(size_t i=0;i<n;++i){const char c=text[i];if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'))return false;}
    return true;
}
inline bool Digits(const char* text,size_t n,uint32_t& out){
    if(!n||n>2)return false;out=0;
    for(size_t i=0;i<n;++i){if(text[i]<'0'||text[i]>'9')return false;out=out*10+uint32_t(text[i]-'0');}
    return true;
}
// Commands this module owns (twin.cpp routes them before its own table).
inline bool Owns(const std::string& c){
    return c.rfind("twin-give:",0)==0||c.rfind("twin-select:",0)==0||c=="twin-use"||c.rfind("twin-use:",0)==0||c=="twin-throw"||c.rfind("twin-ammo:",0)==0;
}
// nullptr on success, else the mailbox refusal.
inline const char* Parse(const std::string& c,Op& out){
    out={};
    if(c.rfind("twin-give:",0)==0){
        const char* arg=c.c_str()+10;const char* colon=std::strchr(arg,':');
        const size_t n=colon?size_t(colon-arg):std::strlen(arg);
        if(!ValidName(arg,n))return "item_bad_name";
        uint32_t count=1;
        if(colon&&(!Digits(colon+1,std::strlen(colon+1),count)||!count||count>MaxGive))return "item_bad_count";
        out.kind=Kind::Give;std::memcpy(out.name,arg,n);out.count=count;return nullptr;
    }
    if(c.rfind("twin-select:",0)==0){
        const char* arg=c.c_str()+12;const size_t n=std::strlen(arg);
        if(n>4&&!std::strncmp(arg,"slot",4)){
            uint32_t slot=0;
            if(!Digits(arg+4,n-4,slot)||(slot>6&&slot!=HolsterSlot))return "item_bad_slot";
            out.kind=Kind::SelectSlot;out.slot=slot;return nullptr;
        }
        if(!ValidName(arg,n))return "item_bad_name";
        out.kind=Kind::SelectItem;std::memcpy(out.name,arg,n);return nullptr;
    }
    if(c=="twin-use"){out.kind=Kind::Use;return nullptr;}
    if(c=="twin-use:activate"){out.kind=Kind::Activate;return nullptr;}
    if(c.rfind("twin-use:",0)==0)return "item_bad_use";
    if(c=="twin-throw"){out.kind=Kind::Throw;return nullptr;}
    if(c.rfind("twin-ammo:",0)==0){
        uint32_t kind=0;if(!Digits(c.c_str()+10,c.size()-10,kind)||kind>MaxAmmoKind)return "item_bad_ammo";
        out.kind=Kind::Ammo;out.count=kind;return nullptr;
    }
    return "unknown_twin_command";
}
// The op as the status ring reports it (bounded).
inline std::string Describe(const Op& op){
    char text[64];
    switch(op.kind){
    case Kind::Give: std::snprintf(text,sizeof(text),"give:%s:%u",op.name,op.count);break;
    case Kind::SelectItem: std::snprintf(text,sizeof(text),"select:%s",op.name);break;
    case Kind::SelectSlot: std::snprintf(text,sizeof(text),"select:slot%u",op.slot);break;
    case Kind::Use: std::snprintf(text,sizeof(text),"use");break;
    case Kind::Activate: std::snprintf(text,sizeof(text),"use:activate");break;
    case Kind::Throw: std::snprintf(text,sizeof(text),"throw");break;
    case Kind::Ammo: std::snprintf(text,sizeof(text),"ammo:%u",op.count);break;
    default: std::snprintf(text,sizeof(text),"none");break;
    }
    return text;
}
}
