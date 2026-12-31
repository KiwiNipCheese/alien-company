#pragma once
// The friend's things go back to the save too ([net] friend_items_with_save, host).
//
// A host that loads a save has what it had at that save; the friend joined that world with its NEWEST bag (game/rejoin_inventory.h), so
// whatever it had used since was gone for good, at every game over. Now the host keeps the
// friend's bag, its loaded rounds and its health with each save and gives them back when that save is loaded.
//
// Every save of the game is one call, 530A50 in the frame's pass (second_alien.h); it writes the world into the image in memory
// ([134EF84]). Every load of a save, from a file or from that image, ends in 385630. So the bag is taken at the one, and given back at the
// other. A save is known by a hash over the image's body (+18 .. +18+1C): the header is stamped later (534330: slot, time, hash), the body
// is what a file holds, so an overwritten, copied or older save finds its own entry or none. The bag is the newest one the host has, not a
// later one that was already on its way: what the friend picks up reaches the host's world and its copy's bag together, and a bag that is
// newer than the world in the save would double it.
//
// Entries lie beside the mod's files, in aimp-friend-items, one small text each, MostKept at most; never in the save, never in the Steam
// Cloud. Every friend is in it under its own account, so nobody gets a stranger's things.
//   - A friend that joins a world whose save knows nothing of it (made alone, or by an older version): what it had when it came in is kept
//     with that save, once it has been in for JoinSettleMs. A game over then takes it back to that.
//   - No entry at all: the friend gets what the host had at that save, as whoever joins for the first time. Not its newest bag: that is the
//     drain, and it would double what the load has put back into the world.
//   - No load (the friend's crash, joining again, a level change): the newest bag, as before.
#include "game/full_player_equipment.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>

namespace aimp::friend_saves {
constexpr unsigned MostFriends=4,MostKept=256;
constexpr uint32_t JoinSettleMs=3000,LoadGuardMs=120000;
// Which save: a hash over the image's body, and its length.
struct Key {uint64_t hash=0;uint32_t used=0;
    explicit operator bool()const{return used!=0;}
    bool operator==(const Key& o)const{return hash==o.hash&&used==o.used;}};
constexpr uint32_t BodyAt=0x11DFC,ImageBytes=0x100000;
inline Key KeyOf(const uint8_t* image,size_t size){
    Key k;uint32_t at=0,used=0;
    if(!image||size<BodyAt+8||std::memcmp(image,"IAAC",4))return k;
    std::memcpy(&at,image+0x18,4);std::memcpy(&used,image+0x1C,4);
    if(at!=BodyAt||!used||used>ImageBytes-BodyAt||size_t(BodyAt)+used>size)return k;
    const uint8_t* p=image+BodyAt;uint64_t h=1469598103934665603ULL;uint32_t i=0;
    for(;i+8<=used;i+=8){uint64_t w;std::memcpy(&w,p+i,8);h=(h^w)*1099511628211ULL;h^=h>>32;}
    for(;i<used;++i)h=(h^p[i])*1099511628211ULL;
    k.hash=h;k.used=used;return k;
}
struct Friend {uint64_t peer=0;FullPlayerEquipmentState bag{};uint32_t health=0,maximum=0;};   // maximum 0: its health is not known
struct Entry {
    Key key;unsigned count=0;Friend friends[MostFriends]{};
    const Friend* Find(uint64_t peer)const{if(peer)for(unsigned i=0;i<count;++i)if(friends[i].peer==peer)return friends+i;return nullptr;}
    Friend* Find(uint64_t peer){return const_cast<Friend*>(static_cast<const Entry*>(this)->Find(peer));}
    // A fifth friend takes the place of the one that has been in it longest.
    Friend& Put(uint64_t peer){
        if(auto* f=Find(peer))return *f;
        if(count==MostFriends){for(unsigned i=1;i<count;++i)friends[i-1]=friends[i];--count;}
        friends[count]=Friend{};friends[count].peer=peer;return friends[count++];}
};
// What of a bag is kept: everything but what is in the hand (a held item is drawn again by its player).
inline FullPlayerEquipmentState Kept(FullPlayerEquipmentState s){
    s.revision=1;s.capturedMs=s.afterTransitionRevision=s.afterMedicalRevision=0;s.selected=10;s.enabled=0;
    s.held.flags=0;s.held.itemKey=0;s.held.remainingSeconds=0;return s;
}
inline std::string Write(const Entry& e){
    std::string out;char line[160];
    const auto say=[&](const char* format,auto... values){std::snprintf(line,sizeof(line),format,values...);out+=line;out+='\n';};
    say("aimp friend items 1");
    say("save %016llX %X",static_cast<unsigned long long>(e.key.hash),e.key.used);
    for(unsigned i=0;i<e.count;++i){const auto& f=e.friends[i];const auto& s=f.bag;
        say("friend %llu",static_cast<unsigned long long>(f.peer));
        if(f.maximum)say("health %u %u",f.health,f.maximum);
        for(unsigned w=0;w<7;++w)if(s.presentMask&(1u<<w))say("weapon %u %u %u",w,s.ammo[w],s.ammoKind[w]);
        for(unsigned r=0;r<s.reserveCount;++r)say("ammo %u %u %u %u",s.reserves[r].itemKey,s.reserves[r].weaponKey,s.reserves[r].kind,s.reserves[r].count);
        for(unsigned m=0;m<s.materialCount;++m)say("part %u %u",s.materials[m].itemKey,s.materials[m].count);
        for(unsigned h=0;h<s.held.count;++h)say("item %u %u",s.held.items[h].key,s.held.items[h].count);
        for(unsigned t=0;t<8;++t)if((s.gatingToolMask>>t&1)||s.gatingToolLevel[t])say("tool %u %u %u",t,unsigned(s.gatingToolMask>>t&1),s.gatingToolLevel[t]);
    }
    say("end");return out;
}
// Anything it does not understand, a half written file included, is no entry.
inline bool Read(const std::string& text,Entry& out){
    out=Entry{};Entry e;std::istringstream in(text);std::string line;unsigned long long a=0;unsigned v[4]{};bool ended=false;Friend* f=nullptr;
    const auto next=[&]{if(!std::getline(in,line))return false;if(!line.empty()&&line.back()=='\r')line.pop_back();return true;};
    if(!next()||line!="aimp friend items 1"||!next()||sscanf_s(line.c_str(),"save %llX %X",&a,&v[0])!=2||!v[0])return false;
    e.key.hash=a;e.key.used=v[0];
    while(!ended&&next()){const char* c=line.c_str();
        if(line=="end"){ended=true;continue;}
        if(sscanf_s(c,"friend %llu",&a)==1){if(!a||e.count==MostFriends||e.Find(a))return false;f=&e.Put(a);f->bag=Kept(f->bag);continue;}
        if(!f)return false;
        auto& s=f->bag;
        if(sscanf_s(c,"health %u %u",&v[0],&v[1])==2){if(!v[1]||v[1]>65535||v[0]>v[1])return false;f->health=v[0];f->maximum=v[1];}
        else if(sscanf_s(c,"weapon %u %u %u",&v[0],&v[1],&v[2])==3){if(v[0]>6)return false;s.presentMask|=uint8_t(1u<<v[0]);s.ammo[v[0]]=v[1];s.ammoKind[v[0]]=v[2];}
        else if(sscanf_s(c,"ammo %u %u %u %u",&v[0],&v[1],&v[2],&v[3])==4){if(s.reserveCount==FullPlayerEquipmentReserveKinds)return false;s.reserves[s.reserveCount++]={v[0],v[1],v[2],v[3]};}
        else if(sscanf_s(c,"part %u %u",&v[0],&v[1])==2){if(s.materialCount==FullPlayerEquipmentMaterialKinds)return false;s.materials[s.materialCount].itemKey=v[0];s.materials[s.materialCount++].count=v[1];}
        else if(sscanf_s(c,"item %u %u",&v[0],&v[1])==2){if(s.held.count>=FullPlayerHeldKinds)return false;auto& h=s.held.items[s.held.count++];h.key=v[0];h.count=static_cast<decltype(h.count)>(v[1]);if(h.count!=v[1])return false;}
        else if(sscanf_s(c,"tool %u %u %u",&v[0],&v[1],&v[2])==3){if(v[0]>7||v[1]>1)return false;s.gatingToolMask|=uint8_t(v[1]<<v[0]);s.gatingToolLevel[v[0]]=v[2];}
        // A later version may keep more: what is not known here is passed over.
    }
    if(!ended||!e.count)return false;
    for(unsigned i=0;i<e.count;++i)if(!FullPlayerEquipmentValid(e.friends[i].bag))return false;
    out=e;return true;
}
enum class Source : uint8_t {None,Newest,Save};
// What the host knows of its friends in the world it plays now, and which save that world stands on.
struct Timeline {
    Key key;Entry here,saved;bool fresh[MostFriends]{};
    uint64_t joining=0;uint32_t joinedAt=0;
    bool loading=false;uint32_t loadGeneration=0,loadAt=0;
    // A save is being loaded: the world of `generation` ends. `entry`: what was kept with it (null: nothing).
    void Load(const Key& k,const Entry* entry,uint32_t generation,uint32_t now){
        key=k;saved=entry?*entry:Entry{};saved.key=k;here=saved;for(auto& f:fresh)f=false;joining=0;
        loading=true;loadGeneration=generation;loadAt=now;}
    // Late words of the world that ends say nothing about the loaded one.
    bool Open(uint32_t generation,uint32_t now){if(loading&&(generation!=loadGeneration||uint32_t(now-loadAt)>LoadGuardMs))loading=false;return !loading;}
    void Note(uint64_t peer,const FullPlayerEquipmentState& bag,uint32_t generation,uint32_t now){
        if(!peer||!FullPlayerEquipmentValid(bag)||!Open(generation,now))return;
        const bool full=!here.Find(peer)&&here.count==MostFriends;auto& f=here.Put(peer);
        if(full)for(unsigned i=1;i<MostFriends;++i)fresh[i-1]=fresh[i];
        f.bag=Kept(bag);fresh[&f-here.friends]=true;
        if(key&&!saved.Find(peer)&&joining!=peer){joining=peer;joinedAt=now;}}
    // Its health, by the host's copy of it. True: `out` is the save's entry with a friend it did not know before (to be written).
    bool Health(uint64_t peer,uint32_t health,uint32_t maximum,uint32_t generation,uint32_t now,Entry& out){
        if(!health||!maximum||health>maximum||!Open(generation,now))return false;
        auto* f=here.Find(peer);if(!f||!fresh[f-here.friends])return false;
        f->health=health;f->maximum=maximum;
        if(joining!=peer||uint32_t(now-joinedAt)<JoinSettleMs)return false;
        joining=0;if(!key||saved.Find(peer))return false;
        saved.Put(peer)=*f;out=saved;return true;}
    // The game has made a save. False: nobody to keep anything of.
    bool Save(const Key& k,Entry& out){
        key=k;saved=here;saved.key=k;joining=0;out=saved;return k&&saved.count;}
    Source For(uint64_t peer,Friend& out)const{
        const auto* f=here.Find(peer);if(!f)return Source::None;out=*f;return fresh[f-here.friends]?Source::Newest:Source::Save;}
};
// The health in the image: that of the save, on the scale of the player that carries it. One that was down has half, as it stands up with.
inline uint32_t HealthOf(uint32_t health,uint32_t maximum,uint32_t scale){
    if(!maximum||!scale)return 0;
    if(!health)return scale/2?scale/2:1;
    const uint32_t v=uint32_t(uint64_t(health)*scale/maximum);return v?v<scale?v:scale:1;
}
}

namespace aimp {
void FriendSavesInstall(uintptr_t base);
bool FriendSavesOn();      // the option is on and both functions of the game are the known ones; else everything goes as before
// Host: the friend's accepted equipment state, and its copy's health (player_channel.cpp).
void FriendSavesNote(uint64_t peer,const FullPlayerEquipmentState& bag);
void FriendSavesHealth(uint64_t peer,uint32_t health,uint32_t maximum);
// Host: what the friend's next image carries, and whether it is a save's.
friend_saves::Source FriendSavesFor(uint64_t peer,friend_saves::Friend& out);
// Host at the title: this save knows this friend (peer 0: any). Such a save is loaded by the host first, and the friend joins its world.
bool FriendSavesHolds(const uint8_t* save,size_t size,uint64_t peer);
std::string FriendSavesJson();
}
