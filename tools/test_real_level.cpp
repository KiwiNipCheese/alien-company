// net/real_level.h: which level both games are really in.
#include "net/real_level.h"
#include "game/level_exit_policy.h"
#include "net/level_transition_wire.h"
#include <cassert>
#include <cstdio>
using namespace aimp::real_level;
int main(){
    const uint32_t hub=Id("TECH_HUB"),comms=Id("TECH_COMMS");
    assert(hub&&comms&&hub!=comms&&Id("tech_hub")==hub&&!Id("")&&!Id(nullptr));
    assert(!Apart({hub,hub},{hub,hub})&&Apart({comms,comms},{hub,hub})&&Apart({comms,hub},{comms,comms})&&Apart({hub,hub},{hub,comms}));
    assert(!Apart({0,hub},{hub,hub})&&!Apart({comms,comms},{0,hub}));                 // not known: says nothing
    Watch w;
    assert(!w.Heard({comms,comms},{hub,hub},1000)&&!w.Heard({hub,hub},{hub,hub},2000)&&!w.Heard({comms,comms},{hub,hub},3000)&&w.Heard({comms,comms},{hub,hub},4000));
    assert(w.Repair(4000)&&!w.apart);
    assert(!w.Heard({comms,comms},{hub,hub},5000)&&!w.Heard({comms,comms},{hub,hub},5000+FreshMs+1));   // a gap: counted anew
    assert(w.Repair(6000)&&w.Repair(7000)&&!w.Repair(8000)&&w.Repair(4000+RepairsWithinMs+1));   // never for ever
    // One change = one exit.
    namespace le=aimp::level_exit;namespace tw=aimp::level_transition_wire;
    assert(le::StillMeant(7,7)&&!le::StillMeant(7,8)&&!le::StillMeant(0,0));
    assert(le::RequestFits(hub,hub,comms)&&le::RequestFits(0,hub,comms)&&le::RequestFits(hub,0,comms)&&!le::RequestFits(comms,hub,hub)&&!le::RequestFits(hub,hub,hub)&&!le::RequestFits(comms,hub,comms));
    tw::Message m;m.kind=tw::Kind::Request;m.hostNonce=m.clientNonce=1;m.sequence=2;m.request=3;m.world=hub;assert(tw::SetName(m,"Production\\TECH_Comms"));
    uint8_t b[tw::Bytes];tw::Message back;assert(tw::Encode(m,b,sizeof(b))&&tw::Decode(b,sizeof(b),back)&&back.world==hub&&back.request==3);
    b[130]=1;assert(!tw::Decode(b,sizeof(b),back));
    m.kind=tw::Kind::Announce;m.request=0;m.archive[0]=1;assert(!tw::Encode(m,b,sizeof(b)));m.world=0;assert(tw::Encode(m,b,sizeof(b)));
    std::puts("real_level ok");
}
