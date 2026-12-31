// Twin testbed admission skew knob (net/admission_skew.h): inert unless a
// stage is configured, a one-shot hold per admission identity, and released
// exactly after the configured delay, across timer wrap.
#include "net/admission_skew.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
int main(){using namespace aimp::admission_skew;
    assert(ParseStage(nullptr)==Stage::Native&&ParseStage("")==Stage::Native&&ParseStage("native")==Stage::Native);
    assert(ParseStage("ingress")==Stage::Ingress&&ParseStage("load")==Stage::Load&&ParseStage("bogus")==Stage::Off);
    assert(!std::strcmp(StageName(Stage::Native),"native")&&!std::strcmp(StageName(Stage::Off),"off"));
    // Production: never configured, every gate passes its input through.
    for(auto stage:{Stage::Load,Stage::Ingress,Stage::Native}){assert(Gate(stage,true,1,0)&&!Gate(stage,false,1,0));}
    assert(!Current().hold.armed);
    // A zero delay is Off whatever the stage.
    Configure(Stage::Native,0);assert(Current().stage==Stage::Off&&Gate(Stage::Native,true,1,0));
    for(const uint32_t start:{1000u,0xfffff000u}){
        Configure(Stage::Off,0);Configure(Stage::Native,8000);
        // Other stages are untouched; not-ready never arms the clock.
        assert(Gate(Stage::Ingress,true,7,start)&&Gate(Stage::Load,true,7,start));
        assert(!Gate(Stage::Native,false,7,start)&&!Current().hold.armed);
        assert(!Gate(Stage::Native,true,7,start+10)&&Current().hold.armed&&Current().hold.since==start+10);
        assert(!Gate(Stage::Native,false,7,start+5000)); // readiness dropping does not restart the clock
        assert(!Gate(Stage::Native,true,7,start+8009));
        assert(Gate(Stage::Native,true,7,start+8010)&&Current().hold.released&&Current().hold.releasedAt==start+8010);
        assert(Gate(Stage::Native,true,7,start+8011)&&!Gate(Stage::Native,false,7,start+8012)); // after release: input passes through
        // A new admission identity holds again; the same setting keeps state.
        Configure(Stage::Native,8000);assert(Current().hold.released);
        assert(!Gate(Stage::Native,true,8,start+9000)&&Gate(Stage::Native,true,8,start+17000));
        // A changed setting restarts.
        Configure(Stage::Ingress,3000);assert(!Current().hold.armed&&Current().stage==Stage::Ingress);
        assert(Gate(Stage::Native,true,9,start)&&!Gate(Stage::Ingress,true,9,start)&&Gate(Stage::Ingress,true,9,start+3000));
    }
    Configure(Stage::Off,8000);assert(Current().stage==Stage::Off&&!Current().delayMs&&Gate(Stage::Native,true,1,0));
    // The hiding baseline fault: never without configuration; configured once; N refusals exactly.
    assert(!TakeBaselineRefusal()&&!TakeBaselineRefusal());
    ConfigureFaults(2);ConfigureFaults(5);assert(CurrentFaults().baselineRefusals==2); // first configuration wins
    assert(TakeBaselineRefusal()&&TakeBaselineRefusal()&&!TakeBaselineRefusal()&&CurrentFaults().baselineRefused==2);
    std::puts("admission skew: inert by default, one-shot hold per identity, exact release, timer wrap, bounded baseline refusals PASS");
}
