#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

// What the one-line notice at the bottom of the screen says (render/hud_notice.h). Pure: no native call.
namespace aimp::hud_notice {
struct Input {
    bool down=false;             // this player is down and watches (or is about to)
    bool returning=false;        // ... and is being placed beside the partner
    bool waitsForSpot=false;     // ... its time is up, but there is no room beside the partner yet
    uint32_t returnInMs=0;       // ... until it stands up again
    bool noTimer=false;          // ... it does not get up by itself ([net] spectate_return_s = 0)
    bool helpKey=false;          // Ctrl+F9 gets whoever is down up again ([debug] player_keys)
    uint8_t view=0;              // ... 1: it turns the view itself, 2: it sees through its partner's eyes; 0: neither is offered
    float stationM=-1;           // ... metres from its partner to the nearest save station; < 0: none known
    bool canRevive=false;        // the partner is down and this player may help it up with a medkit ([net] revive_medkit)
    int medkits=0;uint32_t reviveLeftMs=0;   // ... with these; and is at it: so much longer
    bool stoodInside=false;      // this player has just stood up where it fell, behind a locked door; partnerInside: its partner has
    bool partnerInside=false;
    bool station=false;          // a save station brings a downed player back ([net] spectate_station)
    bool partnerDown=false;      // the partner is down and will come back
    uint32_t partnerForMs=0;     // how long it has been down
    bool partnerReconnects=false;// host: its friend's game restarts and joins again
    bool atTheTitle=false;       // host: it has just gone to the main menu; the friend can come once a world is loaded
    bool friendLeft=false;       // host: its friend has left for its main menu; nobody reconnects
    bool leavesCoop=false;       // friend: it has asked for the main menu, which waits for the partner's copy
    bool outOfCoop=false;        // ... it is there: co-op is over for this process (net/friend_out.h)
    bool outUnsafe=false;        // ... and its own saves could not be made safe: they stay blocked
    bool titleRefused=false;     // the main menu was asked for and not entered: the partner's copy never went
    bool coopPauses=false;       // co-op has just ended at a level exit (Marlow's story): said once, in both games
    bool waitsForFriend=false;   // host: its world stands still until the friend has loaded the level (net/load_wait.h)
    bool followsHost=false;      // client: the host is already entering the next level, its image is on the way
    bool hostClearsUp=false;     // client at the menu: the host still removes the copy of the last game (load_wire Busy)
    bool hostWatches=false;      // ... watches a film, or has paused its game: no image of a world that stands still
    bool hostPaused=false;
    bool hostSaves=false;        // ... saves, or stands at a question of its save menu
    bool hostDead=false;         // ... is dead and loads a save next
    bool notSaved=false;         // this game has just dropped a save: a campaign's slots are not touched while another world is played (game/save_guard.h)
    bool hostOpening=false;      // ... is in a mission's opening, or loads it (net/opening_policy.h)
    bool friendAwaitsOpening=false; // host: the same, said to its own player when the friend asks
    bool versionDiffers=false;   // the two PCs have different versions of the mod (both are told)
    bool grabHoldsChange=false;  // the level change waits until the partner's copy is out of a grab
    bool hostNeedsLoad=false;    // ... has a body the engine does not let go of: its next save or level load clears it
    bool hostElsewhere=false;    // ... is in a level that is not a session level
    bool hostSilent=false;       // ... says nothing at all any more: its process has ended or hangs (net/alive_beat.h)
    bool host=false;             // this game hosts
    bool needsLoad=false;        // host: the same, said to its own player
    bool gameOver=false;         // host: both are down (or it died where nobody can help); its last save is about to load
    bool alone=false;            // ... while its friend is away
    bool innocent=false;         // ... because a friendly person was killed: the level's own game over
    bool timeOut=false;          // ... because a clock of the level has run out (game/death_clock.h)
    bool clockAgain=false;       // ... it has begun again, because the two were apart: said for a while
    bool olderSave=false;        // ... and the last save has killed both twice in a row: the one before it loads (game/spectate_policy.h SaveLoop)
    bool reloads=false;          // the host's last save loads, the friend follows into it (LoadChannelReloadBegin)
    bool changesPlayer=false;    // ... in this level, with another player body (clothes, a space suit; game/player_swap.h)
    const char* joinWait="";     // client on its way in: what it waits for (Session::JoinWait), and for how long already
    uint32_t joinWaitMs=0;
    bool deviceTaken=false;      // the partner is at the device this player looks at or has just pressed (game/device_in_use.h)
    std::string keys;            // what a help key has just done, or why not (game/player_keys.h)
    bool flies=false;            // this player flies through walls until it presses the key again
    std::string gift;            // what was just handed over between the two (game/give_item.h)
    uint8_t joinClicked=0;       // Join Game was clicked in Steam while this game runs (net/role_policy.h): 1 nobody is with this player, 2 a partner is
    bool sharesLogs=false;       // at the first connection of this game: its logs go to the partner's PC (net/share_channel.h)
    bool broughtAlong=false;     // the partner set off a scene that goes one way only: this player is carried there (game/together.h)
    bool arriving=false;         // client: the picture is covered until it stands beside the host (net/arrival_cover.h)
};
constexpr uint32_t kShortWaitMs=3000;     // one player waits for the other at a level's start: no words before this
constexpr uint32_t kJoinWaitSayMs=4000;   // a wait shorter than this needs no words
constexpr uint32_t kNoAnswerMs=30000;     // the friend's game lives and says nothing for this long: a version that does not know what to answer
// What a friend that is not in yet waits for, in the words of its player. Every name of Session's gate; an unknown one is still said.
inline const char* JoinWaitText(const char* name){
    struct Row {const char* name;const char* text;};
    static constexpr Row rows[]={
        {"the_hosts_answer","your friend's game to answer"},{"the_hosts_game","your friend's game to get ready"},{"receiving_the_world","your friend's world to arrive"},
        {"loading","the world to load"},{"clearing_up","this game to clear up before it tries again"},{"player_bound","the connection to your friend's player"},
        {"player_physical","your friend's body"},{"player_health","your friend's health"},{"outcomes","your own health"},
        {"player_equipment_local","your friend's equipment"},{"player_equipment_peer","your equipment on your friend's side"},
        {"npc","the people and androids of this level"},{"npc_position","the people and androids of this level"},{"pickups","the things to pick up"},{"tools","the locks and terminals"},
        {"alien","the Alien"},{"hiding","the hiding places"},{"hiding_kill","the hiding places"}};
    for(const auto& row:rows){const char *a=row.name,*b=name;while(*a&&*a==*b){++a;++b;}if(!*a&&!*b)return row.text;}
    return "your friend's game";
}
// Empty: nothing is drawn.
inline std::string Text(const Input& in){
    char out[192]{};
    // The loaded save may begin with films: then the reason for the wait is said, as for any friend who waits.
    if(in.gameOver&&in.innocent&&!in.waitsForFriend)return in.alone?"Game over: a friendly person was killed. Loading your last save...":
        "Game over: a friendly person was killed. Loading your last save, your friend comes with you...";
    if(in.gameOver&&in.timeOut&&!in.waitsForFriend)return "Game over: the time ran out. Loading your last save, your friend comes with you...";
    if(in.gameOver&&in.olderSave&&!in.waitsForFriend)return in.alone?"Game over. Your last save kills you again and again: loading the one before it...":
        "Game over. Your last save kills you again and again: loading the one before it, your friend comes with you...";
    if(in.gameOver||(in.reloads&&!in.hostWatches&&!in.hostOpening&&!in.hostPaused))return in.waitsForFriend?"Waiting for your friend to load... Press Enter to go on without them.":
        in.gameOver&&in.alone?"Game over. Loading your last save...":in.host||in.gameOver?"Game over. Loading your last save, your friend comes with you...":"Game over. Your friend loads the last save, you join them there...";
    if(!in.keys.empty())return in.keys;
    if(in.down){
        if(in.returning)return "Getting back up...";
        if(in.waitsForSpot)return "You are down. Waiting for room beside your friend...";
        if(in.noTimer){
            const char* key=in.helpKey?in.station?" Ctrl+F9: get up now.":" Ctrl+F9 gets you up.":"";
            if(in.view){std::snprintf(out,sizeof(out),"You are down.%s%s Space: %s",in.station?" Your friend can bring you back at a save station.":"",key,in.view==2?"look around":"your friend's eyes");return out;}
            std::snprintf(out,sizeof(out),"You are down.%s%s",in.station?" Your friend can bring you back at a save station.":"",key);return out;}
        const unsigned s=(in.returnInMs+999)/1000;
        if(!s)return "You are down.";
        if(in.view){
            char where[48]{};
            if(in.station&&in.stationM>=0)std::snprintf(where,sizeof(where),", or at a save station (%u m from your friend)",unsigned(in.stationM+.5f));
            else if(in.station)std::snprintf(where,sizeof(where),", or at a save station");
            std::snprintf(out,sizeof(out),"You are down. Back in %u:%02u%s. Space: %s",s/60,s%60,where,in.view==2?"look around":"your friend's eyes");return out;}
        if(in.station){std::snprintf(out,sizeof(out),"You are down. Your friend can bring you back at a save station. (%u:%02u)",s/60,s%60);return out;}
        std::snprintf(out,sizeof(out),"You are down. Back in %u second%s.",s,s==1?"":"s");return out;
    }
    if(in.stoodInside)return "You are up where you fell: a locked door keeps your friend out.";
    if(in.partnerInside)return "Your friend is up where they fell: a locked door is between you.";
    if(in.outUnsafe)return "Co-op is over for you. Close the game before you play on your own: nothing is saved until then.";
    if(in.outOfCoop)return "Co-op is over for you. To join again, close the game and use Join Game in Steam.";
    if(in.leavesCoop)return "Going to the main menu...";
    if(in.titleRefused)return in.host?"The main menu cannot be reached right now. Load a save, or close the game.":"The main menu cannot be reached right now. Close the game with Quit Game instead.";
    if(in.grabHoldsChange)return "The level change is put off until the grab is over...";
    if(in.waitsForFriend)return "Waiting for your friend to load... Press Enter to go on without them.";
    if(in.notSaved)return "Not saved: your own campaign's saves stay as they are. To go on with your campaign, start the game again.";
    if(in.joinClicked)return in.joinClicked==2?"Your co-op game goes on. To join somebody else, close this game first, then click Join Game in Steam.":
        "To join your friend, close this game first. Then click Join Game in Steam again.";
    if(in.versionDiffers)return "You and your friend have different versions of the mod. Install the same one on both PCs.";
    if(in.hostSilent)return "Nothing is heard from your friend's game. You join again as soon as it answers.";
    if(in.hostNeedsLoad)return "Your friend's game takes you in after their next save load or level. You stay in line...";
    if(in.hostElsewhere)return "Your friend is in a part of the game that cannot be shared. You join as soon as they leave it...";
    if(in.hostClearsUp)return "Your friend's game is still getting ready. You join in a moment...";
    if(in.hostWatches)return "Your friend is watching a film. You join when it is over...";
    if(in.hostOpening)return "Your friend is at the beginning of the mission. You join as soon as they can move...";
    if(in.hostPaused)return "Your friend has paused the game. You join when they go on...";
    if(in.hostSaves)return "Your friend's game is saving or asks about a save. You join when that is done...";
    if(in.hostDead)return "Your friend is down and loads a save. You join them there...";
    if(in.needsLoad)return "Your friend can join again after you load a save or reach the next level.";
    if(in.friendAwaitsOpening)return "Your friend is waiting and joins you as soon as you can walk.";
    if(in.changesPlayer)return "Changing clothes. Your friend is back in a moment...";
    if(in.followsHost)return "Your friend is entering the next level. You follow in a moment...";
    if(in.joinWaitMs>=kNoAnswerMs&&std::string(in.joinWait)=="the_hosts_answer"){
        std::snprintf(out,sizeof(out),"Your friend's game does not answer. Do both PCs have the same version of the mod? (%u s)",in.joinWaitMs/1000);return out;}
    if(in.joinWaitMs>=kJoinWaitSayMs&&*in.joinWait){
        std::snprintf(out,sizeof(out),"Joining your friend: waiting for %s... (%u s)",JoinWaitText(in.joinWait),in.joinWaitMs/1000);return out;}
    if(in.broughtAlong)return "Your friend has gone ahead. You are taken along...";
    if(in.arriving)return "Joining your friend...";
    if(in.coopPauses)return in.host?"Co-op pauses here. Your friend can join you again after this part.":"Co-op pauses here. Your friend plays this part alone. Join again after it.";
    if(in.atTheTitle)return "Load your save, then your friend can join.";
    if(in.friendLeft)return "Your friend has left the game.";
    if(in.partnerReconnects)return "Your friend is reconnecting...";
    if(in.reviveLeftMs){std::snprintf(out,sizeof(out),"Helping your friend up... %u",(in.reviveLeftMs+999)/1000);return out;}
    if(in.partnerDown&&in.canRevive){
        std::snprintf(out,sizeof(out),in.medkits>0?"Your friend is down. Hold E beside them (6 s, one medkit)%s.":"Your friend is down. You have no medkit to help them up%s.",in.station?", or use a save station":"");return out;}
    if(in.clockAgain)return "Do not wait for each other: whoever takes the shuttle takes you both.";
    if(in.deviceTaken)return "Your friend is using this.";
    if(!in.gift.empty())return in.gift;
    if(in.partnerDown&&in.station)return "Your friend is down. Use a save station to bring them back.";
    if(in.partnerDown)return "Your friend is down. Stay alive until they are back.";
    if(in.flies)return "Flying. Ctrl+F7: back on your feet.";
    if(in.sharesLogs)return "Logs are shared with your friend to find bugs. Off: [share] logs = 0";
    return {};
}
// The strip for a back buffer of this size: centred, its lower edge at 88 % of the height, inside the picture.
struct Box {int left=0,top=0,width=0,height=0;};
inline Box Place(int screenWidth,int screenHeight,int width,int height){
    Box b;if(screenWidth<=0||screenHeight<=0||width<=0||height<=0||width>screenWidth||height>screenHeight)return b;
    b.width=width;b.height=height;b.left=(screenWidth-width)/2;b.top=screenHeight*88/100-height;if(b.top<0)b.top=0;
    if(b.top+height>screenHeight)b.top=screenHeight-height;
    return b;
}
inline int FontHeight(int screenHeight){const int h=screenHeight/32;return h<12?12:h>64?64:h;}
// Pixel layout of a 32-bit back buffer (DXGI_FORMAT): 1 RGBA8, 2 BGRA8, 3 RGB10A2 (the retail game's), 0 none this can write.
inline int ByteOrder(unsigned format){return format==27||format==28||format==29?1:format==87||format==90||format==91?2:format==23||format==24?3:0;}
// One opaque pixel in that layout.
inline uint32_t Pixel(int order,uint32_t r,uint32_t g,uint32_t b){
    if(order==3){const auto wide=[](uint32_t v){return (v<<2)|(v>>6);};return wide(r)|wide(g)<<10|wide(b)<<20|3u<<30;}
    return order==1?r|g<<8|b<<16|255u<<24:b|g<<8|r<<16|255u<<24;
}
}