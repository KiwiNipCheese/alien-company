#pragma once
#include <cstdint>

// Whose word a Joe's stagger is on the friend's machine. The host decides what a Joe does; the friend's own blow still staggers its replica at once,
// because hitting has to feel direct, but as a preview only: one, short, and gone when the host's Joe grabs or stands elsewhere. The next one waits until
// the host has counted a blow. Before this every own blow started the stagger anew: the Joe staggered on for as long as the friend struck it, while the
// host's had the host in its hands, and the friend struck at a body metres from the real one. Sound, spark and the swing itself
// are not touched: only the reaction of the whole body (378940) asks here. Pure, tested offline.
namespace aimp::npc_stagger {
constexpr float ApartM=1.0f;                // further from the host's place than this, no preview
constexpr uint32_t PreviewMs=700;           // an unconfirmed one is ended after this
constexpr uint32_t AgainMs=3000;            // without any word from the host, not sooner than this again
constexpr uint32_t CaughtMs=1200;           // the host's Joe has caught this blow (B20): it does not stagger, it strikes or grabs next
constexpr uint32_t HostMs=400;              // from the host's hit event, applied here, to the reaction it causes
struct Host {bool known=false,paired=false;float apart=0;};     // its latest sample of this Joe
struct Preview {
    uint32_t playedAt=0,hostAt=0,caughtAt=0;bool played=false,confirmed=true,fromHost=false;
    void Struck(uint32_t now){hostAt=now?now:1;}                // a hit of the host's was played on the replica
    void Counted(){confirmed=true;caughtAt=0;}                  // the host counted a blow of this machine's player
    void Caught(uint32_t now){caughtAt=now?now:1;}              // the host's Joe caught it: no damage, by the game's own rule (27B720)
    bool Allow(const Host& h,uint32_t now){
        if(h.known&&h.paired)return false;
        fromHost=hostAt&&uint32_t(now-hostAt)<=HostMs;hostAt=0;
        if(!fromHost){
            if(h.known&&h.apart>ApartM)return false;
            if(caughtAt&&uint32_t(now-caughtAt)<=CaughtMs)return false;
            if(played&&!confirmed&&uint32_t(now-playedAt)<AgainMs)return false;
        }
        played=true;playedAt=now;confirmed=fromHost;return true;
    }
    // The stagger that runs now: does it end here?
    bool Ends(const Host& h,uint32_t now)const{
        if(h.known&&h.paired)return true;
        if(fromHost)return false;
        return (h.known&&h.apart>ApartM)||(caughtAt&&uint32_t(now-caughtAt)<=CaughtMs)||(!confirmed&&played&&uint32_t(now-playedAt)>PreviewMs);
    }
};
}