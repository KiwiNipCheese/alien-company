// game/mission_picture.h: the picture of the last visit, restored only into the level it shows.
#include "game/mission_picture.h"
#include "game/arrival_numbers.h"
#include <cassert>
#include <cstdio>
using namespace aimp::mission_picture;
int main(){
    assert(SameLevel("Production\\Tech_Hub","Production/TECH_HUB")&&SameLevel("TECH_HUB","Production\\Tech_Hub")&&!SameLevel("Production\\Tech_Hub","Production\\Tech_Comms")&&!SameLevel("","TECH_HUB"));
    Facts f;f.entered="Production\\Tech_Hub";
    assert(Judge(f)==Verdict::None);
    f.kept=true;f.keptLevel="Production\\Tech_Comms";assert(Judge(f)==Verdict::None);              // not the active mission level: never restored
    f.aimed=true;assert(Judge(f)==Verdict::Foreign);                                               // the wrong level
    f.keptLevel="Production\\TECH_HUB";assert(Judge(f)==Verdict::Restores);                        // a real return
    f.marked=true;f.markedLevel="Production\\Tech_Comms";assert(Judge(f)==Verdict::Foreign);       // the save in the buffer becomes the picture first
    f.markedLevel="Production\\Tech_Hub";f.keptLevel="Production\\Tech_Comms";assert(Judge(f)==Verdict::Restores);
    f.marked=false;f.keptLevel="";assert(Judge(f)==Verdict::Unreadable);
    assert(Drops(Verdict::Foreign)&&Drops(Verdict::Unreadable)&&!Drops(Verdict::None)&&!Drops(Verdict::Restores));
    // game/arrival_numbers.h: a level asked for by name is entered at a place it has.
    namespace an=aimp::arrival_numbers;bool known=false;
    assert(an::For("TECH_HUB","TECH_COMMS",known)==0&&known&&an::For("TECH_COMMS","TECH_HUB",known)==3&&known&&an::For("HAB_SHOPPINGCENTRE","TECH_HUB",known)==5&&known);
    assert(an::For("SOLACE","TECH_HUB",known)==0&&known&&an::For(nullptr,"HAB_SHOPPINGCENTRE",known)==1&&known);     // no way of its own: the safe one
    assert(an::For("HAB_SHOPPINGCENTRE","BSP_LV426_PT01",known)==0&&known&&an::For("BSP_LV426_PT02","HAB_SHOPPINGCENTRE",known)==8&&known);
    an::For("TECH_HUB","FRONTEND",known);assert(!known);an::For("TECH_HUB",nullptr,known);assert(!known);
    for(const auto& w:an::Ways)assert(w.number<100);
    std::puts("mission_picture ok");
}