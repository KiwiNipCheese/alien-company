#pragma once
#include <cstdint>
#include <cstring>

// Twin testbed only: admission skew between two endpoints.
//
// The twins load in near lockstep (host and client admit ~30 ms apart); real
// players are two PCs, one of which can be seconds slower. [debug]
// admission_ready_delay_ms = N holds THIS endpoint at one admission point for
// N ms after it would otherwise pass it, so every admission-time exchange can
// be exercised with deterministic skew in either direction:
//
//   [debug] admission_ready_delay_stage =
//     native   (default) this endpoint's player admission readiness
//              (PlayerChannelAdmissionRead().ready): every admission-time
//              channel Prepare (pickup, tool, Alien, hiding, hiding-kill)
//              and the gameplay Ready/Commit/Ack/Active exchange start late
//     ingress  the session's connected ingress after the load barrier:
//              player handshake/baseline/equipment/health, NPC bootstrap and
//              roster, Alien lifecycle start late (packets meanwhile dropped,
//              as after a stall at the end of the barrier)
//     load     this endpoint's Loaded report in the load barrier (a slower
//              level load)
//
// Session::Tick configures it only while the twin runtime is active
// (AIMP_TWIN), so a shipped install can never hold anything: every Gate()
// returns its input unchanged while the stage is Off.
namespace aimp::admission_skew {
enum class Stage:uint8_t {Off=0,Load=1,Ingress=2,Native=3};
inline const char* StageName(Stage s){
    switch(s){case Stage::Load:return "load";case Stage::Ingress:return "ingress";case Stage::Native:return "native";default:return "off";}
}
inline Stage ParseStage(const char* text){
    if(!text||!*text||!std::strcmp(text,"native"))return Stage::Native;
    if(!std::strcmp(text,"ingress"))return Stage::Ingress;
    if(!std::strcmp(text,"load"))return Stage::Load;
    return Stage::Off;
}
// One-shot hold per admission identity (key): the clock starts the first time
// the endpoint would be ready under that key; it then reports not-ready until
// delayMs have elapsed, and ready (whenever the input is) afterwards. A new key
// (a new load/epoch) restarts it. Readiness that drops meanwhile does not
// restart the clock.
struct Hold {
    uint64_t key=0;uint32_t since=0,releasedAt=0;bool armed=false,released=false;
    bool Pass(bool ready,uint64_t k,uint32_t now,uint32_t delayMs){
        if(!ready)return false;
        if(!armed||k!=key){key=k;since=now;releasedAt=0;armed=true;released=false;}
        if(released)return true;
        if(uint32_t(now-since)<delayMs)return false;
        released=true;releasedAt=now;return true;
    }
};
struct State {Stage stage=Stage::Off;uint32_t delayMs=0;Hold hold;};
inline State& Current(){static State state;return state;}
// Only Session (twin runtime active) sets a non-Off stage. A changed setting
// restarts the hold; the same setting keeps it.
inline void Configure(Stage stage,uint32_t delayMs){
    auto& s=Current();if(!delayMs)stage=Stage::Off;
    if(s.stage!=stage||s.delayMs!=delayMs){s={};s.stage=stage;s.delayMs=stage==Stage::Off?0:delayMs;}
}
// Inert (returns ready) unless the configured stage is `at`.
inline bool Gate(Stage at,bool ready,uint64_t key,uint32_t now){
    auto& s=Current();if(s.stage==Stage::Off||s.stage!=at||!s.delayMs)return ready;
    return s.hold.Pass(ready,key,now,s.delayMs);
}
// Twin testbed fault, [debug] hiding_baseline_refusals = N: this endpoint
// refuses the first N peer hiding baselines exactly as if a stall had aged them
// past the ordered-event window, so the Refused/re-capture path
// (hiding_channel.cpp) runs live. Session sets it once per process, and only
// while AIMP_TWIN is set; zero (the default) never refuses anything.
struct Faults {bool configured=false;uint32_t baselineRefusals=0,baselineRefused=0;};
inline Faults& CurrentFaults(){static Faults faults;return faults;}
inline void ConfigureFaults(uint32_t baselineRefusals){
    auto& f=CurrentFaults();if(f.configured)return;f.configured=true;f.baselineRefusals=baselineRefusals;
}
inline bool TakeBaselineRefusal(){
    auto& f=CurrentFaults();if(f.baselineRefused>=f.baselineRefusals)return false;++f.baselineRefused;return true;
}
}
