// What the bottom-of-screen notice says and where it goes (src/render/hud_notice_policy.h).
#include "render/hud_notice_policy.h"
#include <cassert>
#include <cstdio>
using namespace aimp::hud_notice;
int main(){
    Input in;assert(Text(in).empty());
    {Input alone;alone.gameOver=alone.alone=true;assert(Text(alone).find("last save")!=std::string::npos&&Text(alone).find("friend")==std::string::npos);}
    {Input a;a.gameOver=a.timeOut=true;assert(Text(a).find("time ran out")!=std::string::npos);a.waitsForFriend=true;assert(Text(a).find("time ran out")==std::string::npos);
     Input b;b.clockAgain=true;assert(Text(b).find("takes you both")!=std::string::npos);b.down=b.noTimer=true;assert(Text(b).find("takes you both")==std::string::npos);}
    {Input a;a.gameOver=a.innocent=true;assert(Text(a).find("friendly person was killed")!=std::string::npos&&Text(a).find("your friend comes with you")!=std::string::npos);a.alone=true;assert(Text(a).find("friendly person was killed")!=std::string::npos&&Text(a).find("your friend")==std::string::npos);a.waitsForFriend=true;assert(Text(a).find("Waiting")==0);}
{Input over;over.gameOver=over.down=true;assert(Text(over).find("Loading your last save")!=std::string::npos);
     over={};over.reloads=true;assert(Text(over).find("you join them there")!=std::string::npos);over.changesPlayer=over.followsHost=true;assert(Text(over).find("last save")!=std::string::npos);
     over.host=true;assert(Text(over).find("your friend comes with you")!=std::string::npos);over.waitsForFriend=true;assert(Text(over).find("Press Enter")!=std::string::npos);}
    in.down=true;in.returnInMs=15000;assert(Text(in)=="You are down. Back in 15 seconds.");
    in.returnInMs=14001;assert(Text(in)=="You are down. Back in 15 seconds.");in.returnInMs=1000;assert(Text(in)=="You are down. Back in 1 second.");
    in.station=true;in.returnInMs=154200;assert(Text(in)=="You are down. Your friend can bring you back at a save station. (2:35)");in.station=false;
    in.returnInMs=0;assert(Text(in)=="You are down.");
    // No timer: how it gets up, and never a countdown.
    in.noTimer=in.station=in.helpKey=true;assert(Text(in)=="You are down. Your friend can bring you back at a save station. Ctrl+F9: get up now.");
    in.helpKey=false;assert(Text(in)=="You are down. Your friend can bring you back at a save station.");in.station=false;assert(Text(in)=="You are down.");
    in.helpKey=true;assert(Text(in)=="You are down. Ctrl+F9 gets you up.");in.station=true;in.view=2;assert(Text(in).find("Back in")==std::string::npos&&Text(in).find("Space: look around")!=std::string::npos);
    in.noTimer=in.station=in.helpKey=false;in.view=0;
    in.waitsForSpot=true;assert(Text(in).find("Waiting for room")!=std::string::npos);
    in.returning=true;assert(Text(in)=="Getting back up...");
    in.partnerReconnects=in.partnerDown=true;assert(Text(in)=="Getting back up...");      // one's own state comes first
    in=Input{};in.partnerDown=true;assert(Text(in).find("friend is down")!=std::string::npos);
    in.station=true;assert(Text(in)=="Your friend is down. Use a save station to bring them back.");
    in.partnerReconnects=true;assert(Text(in)=="Your friend is reconnecting...");
    in.atTheTitle=true;assert(Text(in)=="Load your save, then your friend can join.");in.atTheTitle=false;
    in.friendLeft=true;assert(Text(in)=="Your friend has left the game.");in.friendLeft=false;
    in.outOfCoop=in.partnerReconnects=true;assert(Text(in)=="Co-op is over for you. To join again, close the game and use Join Game in Steam.");in.outOfCoop=in.partnerReconnects=false;
    in.outUnsafe=true;assert(Text(in).find("Close the game before you play on your own")!=std::string::npos);in.outUnsafe=false;
    in=Input{};in.coopPauses=in.host=true;assert(Text(in)=="Co-op pauses here. Your friend can join you again after this part.");in.host=false;assert(Text(in).find("plays this part alone")!=std::string::npos);
    // On the way in: every wait of more than a few seconds says for what, in words; an unknown name still says something.
    in=Input{};in.joinWait="player_equipment_peer";in.joinWaitMs=kJoinWaitSayMs-1;assert(Text(in).empty());in.arriving=true;assert(Text(in)=="Joining your friend...");
    in.joinWaitMs=12400;assert(Text(in)=="Joining your friend: waiting for your equipment on your friend's side... (12 s)");
    for(const char* name:{"the_hosts_answer","the_hosts_game","receiving_the_world","loading","clearing_up","player_bound","player_physical","player_health","outcomes",
        "player_equipment_local","npc","npc_position","pickups","tools","alien","hiding","hiding_kill","something_new"}){
        in.joinWait=name;in.joinWaitMs=999000;const auto text=Text(in);assert(text.size()<120&&text.find("(999 s)")!=std::string::npos&&text.find('_')==std::string::npos);}
    in=Input{};in.versionDiffers=true;in.joinWait="the_hosts_answer";in.joinWaitMs=90000;in.host=true;assert(Text(in).find("different versions of the mod")!=std::string::npos);
    in.versionDiffers=in.host=false;in.joinWaitMs=kNoAnswerMs-1;assert(Text(in).find("to answer")!=std::string::npos);in.joinWaitMs=kNoAnswerMs;assert(Text(in).find("same version of the mod")!=std::string::npos);
    in=Input{};in.hostSaves=true;assert(Text(in).find("asks about a save")!=std::string::npos);in=Input{};in.hostDead=true;assert(Text(in).find("loads a save")!=std::string::npos);
    in=Input{};in.notSaved=in.sharesLogs=true;assert(Text(in).find("Not saved: your own campaign")==0);
    in=Input{};in.grabHoldsChange=in.followsHost=true;assert(Text(in)=="The level change is put off until the grab is over...");
    in=Input{};in.hostElsewhere=true;assert(Text(in).find("cannot be shared")!=std::string::npos);
    in=Input{};in.hostSilent=in.followsHost=in.arriving=true;in.joinWait="the_hosts_answer";in.joinWaitMs=90000;assert(Text(in).find("Nothing is heard")!=std::string::npos);
    // Nobody is told to start a game again.
    in=Input{};in.hostNeedsLoad=true;assert(Text(in).find("save load or level")!=std::string::npos&&Text(in).find("restart")==std::string::npos);
    in=Input{};in.needsLoad=true;assert(Text(in).find("next level")!=std::string::npos&&Text(in).find("estart")==std::string::npos);
    in=Input{};in.sharesLogs=true;assert(Text(in)=="Logs are shared with your friend to find bugs. Off: [share] logs = 0");in.partnerDown=true;assert(Text(in).find("down")!=std::string::npos);
    in=Input{};in.deviceTaken=true;assert(Text(in)=="Your friend is using this.");in.down=true;in.returnInMs=1000;assert(Text(in).find("down")!=std::string::npos);
    auto b=Place(1920,1080,600,50);assert(b.left==660&&b.top==900&&b.width==600&&b.height==50);
    b=Place(640,360,700,20);assert(!b.width);b=Place(640,360,600,355);assert(b.width&&b.top>=0&&b.top+b.height<=360);
    assert(!Place(0,0,1,1).width);
    assert(FontHeight(1080)==33&&FontHeight(200)==12&&FontHeight(4320)==64);
    assert(ByteOrder(28)==1&&ByteOrder(29)==1&&ByteOrder(87)==2&&ByteOrder(91)==2&&ByteOrder(24)==3&&!ByteOrder(10));
    assert(Pixel(1,1,2,3)==0xFF030201u&&Pixel(2,1,2,3)==0xFF010203u);
    assert(Pixel(3,255,0,0)==(0xC0000000u|1023u)&&Pixel(3,0,255,0)==(0xC0000000u|1023u<<10)&&Pixel(3,0,0,255)==(0xC0000000u|1023u<<20)&&Pixel(3,0,0,0)==0xC0000000u);
    // The help keys: a press is answered before anything but a game over; the reminder of a flight gives way to all else.
    {Input k;k.flies=true;assert(Text(k).find("Ctrl+F7")!=std::string::npos);k.partnerDown=true;assert(Text(k).find("friend is down")!=std::string::npos);k.keys="Full health.";k.down=true;assert(Text(k)==k.keys);k.gameOver=true;assert(Text(k)!=k.keys);}
    std::puts("hud notice: texts, placement and formats PASS");return 0;
}