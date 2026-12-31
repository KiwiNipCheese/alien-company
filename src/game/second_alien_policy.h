#pragma once
#include <cstdint>

// The second Alien ([spawn] second_alien) and the user's saves (game/second_alien.h). Pure rules, tests\second_alien_policy.
//
// It is a character the level's mission holds but never spawns, whose outputs lead nowhere.
// The game saves every authored character with its place, and nothing in the campaign ever removes this one: saved once, it would roam in
// that campaign for good, also without the mod.
namespace aimp::second_alien {
struct Spare {uint32_t leaf=0,parent=0;const char* level="";};
constexpr Spare kSpares[]={
    {0xB360341Cu,0xB64CF528u,"TECH_HUB"},           // 6.2  Xenomorph_ReturnForPlayer
    {0xB360341Cu,0x183B2F86u,"TECH_COMMS"},         // 7.1  Xenomorph_NPC_1
    {0xB360341Cu,0xF314C745u,"SCI_HOSPITALLOWER"},  // 10.1 Xenomorph_NPC_M_1 (only ever made by [spawn] alien = 1)
    {0xB360341Cu,0x49E62EFEu,"SCI_HOSPITALLOWER"},  // 10.1 Xenomorph_[M10]_1, authored for the vents
};
// Where the option brings one: the mission's spare beside the mission's own Alien, and only while that one lives. Every other mission is out:
// 4.1 (the campaign's first Alien), 7.2, 9.2, 11.1, 14.x, 25.x, 27.x, 30.1, 32.1 hold no spare a running mission can spawn; 33.1 has two already.
struct Mission {uint32_t spare=0,story=0;const char* name="";};
constexpr Mission kMissions[]={{0xB64CF528u,0x19D0FF24u,"6.2"},{0x183B2F86u,0x137AE874u,"7.1"},{0x49E62EFEu,0x53F20C5Eu,"10.1"}};
constexpr uint32_t kAlienLeaf=0xB360341Cu;

// [spawn] alien_everywhere: an Alien where the story has none at the moment. Nearly every level holds one for the vents in its script of "ambient"
// visits (AMB..., BackstagePlayerDetection), which the level suspends while a mission of its own runs. Ours is that one, woken for as long as it is
// ours (npc_lifecycle_native.h Wake). `at`: where its script stands (level exports).
struct Everywhere {uint32_t parent=0;const char* level="";float at[3]{};};
constexpr Everywhere kEverywhere[]={
    {0xBC7F8B23u,"ENG_REACTORCORE",{0.14f,7.52f,-1.69f}},{0xA715BB4Au,"HAB_CORPORATEPENT",{68.54f,-20.96f,-15.40f}},
    {0xEDEE9A4Bu,"HAB_SHOPPINGCENTRE",{18.94f,13.16f,-23.08f}},{0x5B848A6Bu,"SCI_ANDROIDLAB",{-44.41f,5.38f,47.06f}},
    {0xC712B92Cu,"SCI_HOSPITALLOWER",{55.74f,6.50f,-21.30f}},{0x4D840EFBu,"SCI_HOSPITALUPPER",{42.06f,10.01f,-7.40f}},
    {0xE8084DF4u,"SCI_HUB",{-31.54f,11.01f,47.23f}},{0x93563791u,"TECH_COMMS",{-12.61f,14.23f,-49.21f}},
    {0xC60DA509u,"TECH_HUB",{4.50f,16.61f,33.49f}},{0xF14791A2u,"TECH_MUTHRCORE",{16.96f,9.41f,0.06f}},
    {0xEE1001AAu,"TECH_RND",{-3.87f,5.05f,14.03f}},{0x40245AADu,"TECH_RND_HZDLAB",{8.45f,29.50f,5.30f}}};
// More places in the vents of the same levels: where the scripts of their other missions keep an Alien (BackstagePlayerDetection, spawns_backstage).
struct VentPlace {uint32_t parent=0;float at[3]{};};
constexpr VentPlace kVentPlaces[]={
    {0x5B848A6Bu,{-21.01f,-9.10f,27.29f}},{0xC712B92Cu,{7.98f,6.50f,-8.37f}},{0xC712B92Cu,{62.22f,2.83f,-25.48f}},{0xC712B92Cu,{20.59f,6.57f,-30.46f}},
    {0xA715BB4Au,{51.24f,40.15f,-6.45f}},{0xE8084DF4u,{11.28f,2.96f,41.52f}},{0x93563791u,{66.00f,33.25f,29.75f}},{0x93563791u,{-5.74f,35.48f,53.12f}},
    {0xC60DA509u,{49.40f,25.06f,-30.13f}},{0xEE1001AAu,{8.61f,7.73f,29.02f}},{0x40245AADu,{-14.88f,29.50f,-1.67f}}};
constexpr unsigned kEverywhereCount=sizeof(kEverywhere)/sizeof(kEverywhere[0]);
// Script missions (tenths) in which the story has an Alien of its own: there it does nothing, not even before that one appears. And nothing before
// the campaign has shown its first one (4.1).
constexpr int kStoryAlien[]={41,62,71,72,92,101,105,111,142,143,144,252,271,272,301,321,331,341};
constexpr bool EverywhereMission(int tenths){
    if(tenths<50||tenths>400)return false;
    for(const int m:kStoryAlien)if(m==tenths)return false;
    return true;}
constexpr uint32_t kSuspended=0x80000u,kInherited=0x780000u;   // entity+4: what it has from its script (suspended, disabled, hidden, ...)
// The save stations of these three levels (Save_Terminal, level exports). The game refuses to save with an enemy near, so ours keeps away.
constexpr uint32_t kStationLeaf=0x7FD2B983u;   // Save_Terminal/Checkpoint_1: a save the player asked for
constexpr float kStationM=1.8f;constexpr uint32_t kStationUseMs=1000;   // at it, not on the way past it
struct Station {uint32_t story=0;float at[3]{};};
constexpr Station kStations[]={
    {0x137AE874u,{-7.89f,25.49f,17.29f}},{0x137AE874u,{-27.99f,16.47f,49.12f}},{0x137AE874u,{-22.39f,12.76f,-43.17f}},{0x137AE874u,{76.72f,23.75f,27.36f}},
    {0x19D0FF24u,{86.01f,18.60f,-28.63f}},{0x19D0FF24u,{4.49f,13.25f,32.27f}},{0x19D0FF24u,{34.77f,15.69f,-44.45f}},
    {0x53F20C5Eu,{-5.94f,-12.39f,-5.08f}},{0x53F20C5Eu,{61.02f,0.49f,17.15f}},{0x53F20C5Eu,{3.17f,0.52f,-28.02f}},
    // alien_everywhere, by the parent of its Alien (generated from the exports; those in turned sections are left out)
    {0xBC7F8B23u,{0.13f,4.53f,-35.23f}}, {0xBC7F8B23u,{-28.64f,19.23f,-33.74f}}, {0xBC7F8B23u,{-4.86f,19.20f,-38.30f}},
    {0xBC7F8B23u,{6.11f,19.21f,-58.88f}}, {0xBC7F8B23u,{33.48f,4.50f,17.60f}}, {0xA715BB4Au,{121.05f,33.46f,-31.35f}},
    {0xA715BB4Au,{136.79f,32.44f,-10.93f}}, {0xA715BB4Au,{-2.51f,-21.06f,-57.92f}}, {0xA715BB4Au,{-29.08f,-19.95f,-31.22f}},
    {0xA715BB4Au,{12.51f,-21.06f,-30.07f}}, {0xEDEE9A4Bu,{39.03f,14.44f,-19.65f}}, {0xEDEE9A4Bu,{14.09f,18.22f,63.65f}},
    {0xEDEE9A4Bu,{-39.67f,20.50f,55.48f}}, {0xEDEE9A4Bu,{-69.15f,20.50f,6.05f}}, {0xEDEE9A4Bu,{-107.89f,21.39f,-37.04f}},
    {0x5B848A6Bu,{-72.56f,17.24f,51.89f}}, {0x5B848A6Bu,{-35.81f,18.85f,-8.66f}}, {0x5B848A6Bu,{-23.05f,19.34f,43.72f}},
    {0x5B848A6Bu,{68.30f,6.96f,7.79f}}, {0x5B848A6Bu,{-19.74f,-2.85f,-7.28f}}, {0x5B848A6Bu,{7.65f,-12.04f,-1.18f}},
    {0x5B848A6Bu,{-20.62f,-15.06f,56.05f}}, {0x5B848A6Bu,{-40.21f,-12.10f,20.74f}}, {0x5B848A6Bu,{17.55f,-15.10f,35.61f}},
    {0x5B848A6Bu,{8.83f,1.19f,48.80f}}, {0x5B848A6Bu,{-6.96f,6.88f,20.89f}}, {0xC712B92Cu,{-5.94f,-12.39f,-5.08f}},
    {0xC712B92Cu,{61.02f,0.49f,17.15f}}, {0xC712B92Cu,{3.17f,0.52f,-28.02f}}, {0x4D840EFBu,{35.97f,6.84f,-3.80f}},
    {0x4D840EFBu,{28.31f,6.00f,-77.21f}}, {0x4D840EFBu,{15.37f,6.69f,-24.82f}}, {0xE8084DF4u,{13.24f,-4.03f,45.41f}},
    {0xE8084DF4u,{45.61f,8.45f,77.24f}}, {0x93563791u,{-7.89f,25.49f,17.29f}}, {0x93563791u,{-27.99f,16.47f,49.12f}},
    {0x93563791u,{-22.39f,12.76f,-43.17f}}, {0x93563791u,{76.72f,23.75f,27.36f}}, {0xC60DA509u,{86.01f,18.60f,-28.63f}},
    {0xC60DA509u,{4.49f,13.25f,32.27f}}, {0xC60DA509u,{34.77f,15.69f,-44.45f}}, {0xF14791A2u,{-9.58f,0.19f,-2.31f}},
    {0xF14791A2u,{-18.47f,0.16f,1.76f}}, {0xF14791A2u,{24.26f,0.15f,-5.45f}}, {0xF14791A2u,{17.48f,3.18f,0.01f}}, {0xEE1001AAu,{1.99f,-1.03f,15.23f}},
    {0xEE1001AAu,{-13.25f,-0.02f,85.84f}}, {0x40245AADu,{-3.28f,17.00f,-21.63f}}, {0x40245AADu,{-13.63f,26.97f,18.26f}}};
// A save the player asked for waits this long for the spare to reach a vent, when somebody may be looking at it; then it goes as it is.
constexpr uint32_t kSaveVentMs=5000;
constexpr unsigned kSpareCount=sizeof(kSpares)/sizeof(kSpares[0]);
// The index of a script pair that only the mod ever spawns, or -1.
constexpr int SpareIndex(uint32_t leaf,uint32_t parent){
    for(unsigned i=0;i<kSpareCount;++i)if(kSpares[i].leaf==leaf&&kSpares[i].parent==parent)return int(i);
    return -1;
}

// A save waits at the game's own gate (375DF0) until no spare is in the world. It takes some frames; an Alien that has a player in its
// hands is let finish. A save is never lost over it: after kMaxHoldMs it is made as the world is, and the next load takes the spare out.
constexpr uint32_t kMaxHoldMs=20000;
enum class Save {Go,Wait,GaveUp};
struct SaveHold {
    uint32_t since=0;bool holding=false;
    Save Ask(uint32_t now,bool spareInWorld){
        if(!spareInWorld){holding=false;return Save::Go;}
        if(!holding){holding=true;since=now;}
        if(uint32_t(now-since)<kMaxHoldMs)return Save::Wait;
        holding=false;return Save::GaveUp;
    }
};

// A spare this game did not spawn since its last load came out of a save. In the host's world a guest's spare is the host's (`hosts`: the
// host streams it and this one is its replica, or the friend does not play yet and nobody can say). Both can have loaded the same old save:
// the host has taken its own out before it told of it, and the friend's would hunt the friend alone.
constexpr uint32_t kSettleMs=500;      // from the first sight of it: its entity and body are complete by then
constexpr uint32_t kGuestSettleMs=6000;// a replica takes 3 to 4 s to bind. Wrongly taken out, the host's stream makes it again
constexpr uint32_t kRetryMs=1000;      // between two attempts to remove one
struct Leftover {
    uint32_t generation=0,seenAt=0;bool seen=false;
    bool Due(uint32_t now,uint32_t world,bool present,bool mine,bool hosts,uint32_t settleMs=kSettleMs){
        if(world!=generation){generation=world;seen=false;}
        if(!world||!present||mine||hosts){seen=false;return false;}
        if(!seen){seen=true;seenAt=now;}
        return uint32_t(now-seenAt)>=settleMs;
    }
};
// Taken out for a save: when it may come back.
constexpr uint32_t kComebackMs=3000;
}
