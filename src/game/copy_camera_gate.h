#pragma once
#include <cstdint>
#include <string>
// The local camera belongs to the local player.
// Retail AI.exe dde66521..., RVAs.
//
// 33540 (thiscall camera manager [[12F0C88]+58], (mode, flag), RET 8) is how a player's action takes the view: mode 5 starts
// the animated camera, whose rig ([manager+1EC]+78) makes 31CF0 ignore mouse and stick; mode 6 ends it. The 26 retail callers
// are character actions (a jack swing, a takedown, being hit, stunned, grabbed, breaking free ...) and ask "is this the player
// on this machine" through spec+1C && spec+1F. The mod raises spec+1F on the copy inside its ownership window, so every
// action the PARTNER runs there took, and gave back, THIS machine's view. Each caller has its action in ESI (+4 = body) or,
// at three sites (268ADC, 26FFDB, 2703F9), the body itself.
//
// Cameras go by NAME. 32D40 answers a behaviour asked for by type and name with the one there is, 33ED0 / 33100 a camera by name. Every use of the authored
// 1st_person_animated (cupboards, terminals, keypads ...) is thereby one engine camera with one BoneAttached behaviour, whose +E4 is the body the view hangs
// on. A private graph of the partner's copy holds that camera too, and when it was made while this player sat in a cupboard, its parameters (25E50 ->
// 345510, 34A410) hung this player's view on the partner's head until this player left (in every run of hide_two since it exists).
// Now a camera entity of a private graph gets names of its own: kMark in front, kept through every later renaming.
//
// The watch: the shown camera, or a behaviour of it, hangs on the copy for kWatchMs: the engine's own setter 29220 gives it back to this player.
namespace aimp { namespace copy_camera {
constexpr char kMark='~';
constexpr unsigned kNameBytes=32;       // behaviour +38, camera +EC: 31 characters and the end; the setters copy 32 bytes whatever the length
inline bool Marked(const char* name){return name&&name[0]==kMark;}
// `name` as the private graphs have it, in `out`; the empty name stays what it is.
inline const char* PrivateName(char (&out)[kNameBytes],const char* name){
    if(!name||!name[0]||Marked(name))return name;
    for(auto& c:out)c=0;out[0]=kMark;
    for(unsigned i=0;i+2<kNameBytes&&name[i];++i)out[i+1]=name[i];
    return out;
}
constexpr uint32_t kWatchMs=1000;
struct Watch {
    uint32_t since=0;
    // onCopy: the shown view hangs on the copy now. True: give it back (again each kWatchMs while it does not hold).
    bool Due(bool onCopy,uint32_t now){
        if(!onCopy){since=0;return false;}
        if(!since){since=now?now:1;return false;}
        if(uint32_t(now-since)<kWatchMs)return false;
        since=now?now:1;return true;
    }
};
constexpr uint32_t ModeAnimated=5,ModeRelease=6;
// The body whose action asks for the mode is the copy.
template<class Read32> bool AskedByCopy(uintptr_t copy,uintptr_t esi,Read32 word){
    return copy&&esi&&(esi==copy||word(esi+4)==copy);
}
}
void CopyCameraGateInstall(uintptr_t base);
// The game's frame pass, CATHODE section held.
void CopyCameraWatch();
// An output of the level's script, the copy's muted ones left out (CATHODE section held): when the cameras of the devices go on and off, and how this
// player's own animation ends (own_view.h). True: drop it (twin-view:lose-finished only).
bool OwnViewOutput(uintptr_t entity,uint32_t key);
// twin-view:lose-finished: the own player's next climb into a vent ends without its `finished`.
const char* OwnViewTwinCommand(const std::string& command);
std::string CopyCameraGateJson();
}