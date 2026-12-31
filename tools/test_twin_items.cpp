#include "game/twin_items_model.h"
#include <cassert>
#include <cstring>
using namespace aimp::twin_items;
int main(){
    Op op;
    assert(!Parse("twin-give:noisemaker",op)&&op.kind==Kind::Give&&!std::strcmp(op.name,"noisemaker")&&op.count==1);
    assert(!Parse("twin-give:small_medikit:3",op)&&op.kind==Kind::Give&&!std::strcmp(op.name,"small_medikit")&&op.count==3);
    assert(!Parse("twin-give:flare:10",op)&&op.count==10);
    assert(!Parse("twin-give:flamer_fuel:99",op)&&op.count==99);
    assert(!Parse("twin-ammo:9",op)&&op.kind==Kind::Ammo&&op.count==9&&Describe(op)=="ammo:9"&&Owns("twin-ammo:9"));
    for(const char* bad:{"twin-ammo:","twin-ammo:39","twin-ammo:x"})assert(Parse(bad,op)&&!std::strcmp(Parse(bad,op),"item_bad_ammo"));
    for(const char* bad:{"twin-give:flare:0","twin-give:flare:","twin-give:flare:x","twin-give:flare:100"})
        assert(Parse(bad,op)&&!std::strcmp(Parse(bad,op),"item_bad_count"));
    for(const char* bad:{"twin-give:","twin-give:Flare","twin-give:a b","twin-give:../x","twin-give:0123456789012345678901234567890123"})
        assert(Parse(bad,op)&&!std::strcmp(Parse(bad,op),"item_bad_name"));
    assert(!Parse("twin-select:noisemaker",op)&&op.kind==Kind::SelectItem&&!std::strcmp(op.name,"noisemaker"));
    assert(!Parse("twin-select:slot2",op)&&op.kind==Kind::SelectSlot&&op.slot==2);
    assert(!Parse("twin-select:slot0",op)&&op.slot==0);
    assert(!Parse("twin-select:slot10",op)&&op.slot==HolsterSlot);
    for(const char* bad:{"twin-select:slot7","twin-select:slot9","twin-select:slot11","twin-select:slotx","twin-select:slot123"})
        assert(Parse(bad,op)&&!std::strcmp(Parse(bad,op),"item_bad_slot"));
    // "slot" alone is a (nonexistent) item name, not a slot.
    assert(!Parse("twin-select:slot",op)&&op.kind==Kind::SelectItem);
    assert(Parse("twin-select:",op)&&!std::strcmp(Parse("twin-select:",op),"item_bad_name"));
    assert(!Parse("twin-use",op)&&op.kind==Kind::Use);
    assert(!Parse("twin-use:activate",op)&&op.kind==Kind::Activate);
    assert(Parse("twin-use:other",op)&&!std::strcmp(Parse("twin-use:other",op),"item_bad_use"));
    assert(!Parse("twin-throw",op)&&op.kind==Kind::Throw);
    assert(Parse("twin-throw:5",op)&&!std::strcmp(Parse("twin-throw:5",op),"unknown_twin_command"));
    for(const char* owned:{"twin-give:flare","twin-select:slot2","twin-use","twin-use:activate","twin-throw"})assert(Owns(owned));
    for(const char* other:{"twin-ping","twin-face:1,2,3","twin-thrower","twin-user","twin-input:x"})assert(!Owns(other));
    Parse("twin-give:noisemaker:2",op);assert(Describe(op)=="give:noisemaker:2");
    Parse("twin-select:slot2",op);assert(Describe(op)=="select:slot2");
    Parse("twin-use:activate",op);assert(Describe(op)=="use:activate");
    Parse("twin-throw",op);assert(Describe(op)=="throw");
    return 0;
}
