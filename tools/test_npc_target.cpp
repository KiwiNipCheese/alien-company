// Production lease logic against owned x86 memory; native effects are doubled.
#include "game/npc_target.cpp"
#include <cassert>
#include <cstdio>
namespace aimp {void LogWrite(const char*,const char*,...){} bool HookFunction(void*,void*,void**){return false;} uint32_t generation=1;uint32_t CharacterSpawnGeneration(){return generation;}
void AlienHidingProbeVisit(uintptr_t,uint32_t){}}
namespace {
alignas(16) unsigned char table[18*0xB0],a[0x4300],v[0x4300],ap[8],vp[8],as[0x200],vs[0x200],ae[0x100],ve[0x100],aa[0x80],va[0x80],rec[0x500],foreign[0x500];
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,size_t off,uint32_t n){memcpy(static_cast<unsigned char*>(p)+off,&n,4);}
int starts=0,clears=0,alerts=0;
void __fastcall Set(void* system,void*,void* target){assert(system==as&&target==v);++starts;W(as,0xC,P(rec));W(rec,0x42C,P(v));W(rec,0x430,7);W(rec,0x14,2);}
void __fastcall Clear(void* system,void*){assert(system==as);++clears;W(as,0xC,0);}
void __fastcall Alert(void* system,void*,uint32_t value){assert(system==aa);++alerts;W(aa,8,value);}
void Setup(){
    memset(table,0,sizeof(table));memset(a,0,sizeof(a));memset(v,0,sizeof(v));memset(as,0,sizeof(as));memset(vs,0,sizeof(vs));
    aimp::base=P(table)-0x1307A48;aimp::installed=true;aimp::relationInstalled=true;aimp::state={};aimp::generation=1;starts=clears=alerts=0;
    for(int i=0;i<2;++i){auto b=i?v:a;auto p=i?vp:ap;auto s=i?vs:as;auto e=i?ve:ae;auto alert=i?va:aa;
        W(table,(i+1)*0xB0,P(b));W(b,0,aimp::base+0xEF5D80);W(b,0x50,6+i);W(b,0x54,100+i);W(b,0x58,200+i);W(b,0x7C8,300+i);
        W(b,0x64,P(p));W(p,4,2);W(b,0x33C,1000);W(b,0x34D8,P(e));W(b,0x34A8,P(s));W(b,0x34D4,400+i);
        W(s,4,P(b)+0x33E0);W(e,0,aimp::base+0xEEDF24);W(e,0xC,P(b));W(e,0x10,6+i);
        W(b,0x34CC,P(alert));W(alert,4,P(b)+0x33E0);W(alert,8,1);
    }
    aimp::setTarget=reinterpret_cast<aimp::SetFn>(&Set);aimp::clearTarget=reinterpret_cast<aimp::ClearFn>(&Clear);
    aimp::setAlert=reinterpret_cast<aimp::AlertFn>(&Alert);
}
void Queue(){assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1),"queued"));assert(starts==0);}
void Visit(){aimp::NpcTargetVisit(P(ae),1);}
void Start(){Queue();Visit();assert(starts==1&&aimp::state.active);}
}
int main(){
    static_assert(sizeof(uintptr_t)==4);
    Setup();Queue();aimp::NpcTargetVisit(P(ve),1);aimp::NpcTargetVisit(P(ae),0);assert(!starts);
    Visit();assert(starts==1);Visit();assert(starts==1);aimp::NpcTargetCancel();assert(!clears);Visit();assert(clears==1&&!aimp::state.active);Visit();assert(clears==1);
    Setup();Queue();aimp::NpcTargetCancel();Visit();assert(!starts&&!clears&&!aimp::state.active);
    Setup();Start();aimp::deadline=0;Visit();assert(clears==1&&!aimp::state.active);
    Setup();Start();aimp::generation=2;Visit();assert(!clears&&!aimp::state.active);
    Setup();Start();W(a,0x54,999);Visit();assert(!clears&&!aimp::state.active);
    Setup();Start();W(v,0x33C,0);Visit();assert(clears==1&&!aimp::state.active);
    Setup();Start();W(as,0xC,P(foreign));Visit();assert(!clears&&!aimp::state.active);
    Setup();W(as,0xC,P(foreign));assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1),"existing_forced_target_refused"));assert(!starts);
    Setup();Queue();W(as,0xC,P(foreign));Visit();assert(!starts&&!clears&&!aimp::state.active);
    Setup();assert(!strcmp(aimp::NpcTargetQueue(P(a),6,6,1),"target_identity_refused"));
    W(table,3*0xB0,P(v));assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1),"target_identity_refused"));
    Setup();W(vp,4,1);assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1),"target_identity_refused"));
    Setup();Start();assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1),"target_trial_active"));
    Setup();assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1,true),"queued"));
    assert(aimp::PairRelation(a+0x280,v,true));assert(aimp::PairRelation(a+0x280,v,false));
    assert(!aimp::PairRelation(v+0x280,a,true));assert(!aimp::PairRelation(a+0x280,a,true));
    assert(!aimp::PairRelation(a,v,true));assert(aimp::state.candidateHits==1&&aimp::state.enemyHits==1);
    aimp::generation=2;assert(!aimp::PairRelation(a+0x280,v,true));aimp::generation=1;
    aimp::deadline=0;assert(!aimp::PairRelation(a+0x280,v,true));
    Setup();Queue();assert(!aimp::PairRelation(a+0x280,v,true));
    Setup();aimp::relationInstalled=false;assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1,true),"target_relation_hooks_unavailable"));
    Setup();assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1,true,true),"queued"));Visit();assert(!alerts);
    W(as,0x10,P(rec));Visit();assert(alerts==1&&aimp::Word(P(aa)+8)==2);Visit();assert(alerts==1);
    aimp::NpcTargetCancel();Visit();assert(alerts==2&&aimp::Word(P(aa)+8)==1&&clears==1&&aimp::state.alertRestores==1);
    Setup();assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1,true,true),"queued"));Visit();W(as,0x10,P(rec));Visit();
    W(as,0xC,P(foreign));Visit();assert(alerts==2&&clears==0&&!aimp::state.active); // Restore own alert even if a script replaces target.
    Setup();assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1,true,true),"queued"));Visit();W(as,0x10,P(rec));Visit();
    W(aa,8,0);aimp::NpcTargetCancel();Visit();assert(alerts==1&&aimp::Word(P(aa)+8)==0); // Do not overwrite a newer state.
    puts("npc target ownership, scheduling, cancellation, expiry and replacement guards passed");
    { // Provoke lever: one native SetAlertness(2) per Android whose OWN selection names the player body.
        alignas(16) static unsigned char player[0x400];
        const auto Arm=[&](){Setup();aimp::provoke={};memset(player,0,sizeof(player));
            W(player,0,aimp::base+0xEF5D80);W(player,0x50,13);W(player,0x33C,500);
            assert(!strcmp(aimp::NpcProvokeRemoteQueue(P(player),13,1,30),"armed"));};
        const auto Select=[&](){W(rec,0x42C,P(player));W(rec,0x430,13);W(rec,0x14,2);W(as,0x10,P(rec));};
        Arm();Visit();assert(!alerts&&!aimp::provoke.matches);        // nothing selected the player yet
        W(rec,0x42C,P(v));W(rec,0x430,7);W(rec,0x14,2);W(as,0x10,P(rec));Visit();assert(!alerts); // another target: no write
        Select();aimp::NpcTargetVisit(P(ae),0);assert(!alerts);        // argument 0 never writes
        Visit();assert(alerts==1&&aimp::Word(P(aa)+8)==2&&aimp::provoke.calls==1&&aimp::provoke.count==1);
        Visit();assert(alerts==1&&aimp::provoke.matches==2);           // once per actor, never repeated
        assert(!strcmp(aimp::NpcProvokeRemoteQueue(P(player),13,1,30),"provoke_already_active"));
        aimp::NpcProvokeCancel();assert(!aimp::provoke.active);Visit();assert(alerts==1);
        Arm();Select();W(aa,8,2);Visit();assert(!alerts&&aimp::provoke.count==1); // already AGGRESSIVE: recorded, no call
        Arm();Select();aimp::generation=2;Visit();assert(!alerts&&!aimp::provoke.active);
        Arm();Select();W(player,0x33C,0);Visit();assert(!alerts&&!aimp::provoke.active);  // dead/replaced player body
        Arm();Select();aimp::provokeDeadline=0;Visit();assert(!alerts&&!aimp::provoke.active&&!strcmp(aimp::provoke.state,"lease_expired"));
        Arm();Select();W(table,0xB0,0);Visit();assert(!alerts);                  // actor left the native registry: no write
        Setup();aimp::provoke={};
        assert(!strcmp(aimp::NpcProvokeRemoteQueue(P(player),13,1,0),"provoke_identity_refused"));
        assert(!strcmp(aimp::NpcProvokeRemoteQueue(P(player),14,1,30),"provoke_identity_refused"));
        assert(!strcmp(aimp::NpcProvokeRemoteQueue(P(player),13,2,30),"provoke_identity_refused"));
        aimp::setAlert=nullptr;assert(!strcmp(aimp::NpcProvokeRemoteQueue(P(player),13,1,30),"alert_api_unavailable"));
        puts("npc provoke: own-selection scope, once per actor, lease/generation/identity guards passed");
    }
    { // Alien grab lever (alien-grab-remote): never begun while the Alien runs action18 or a backstage family.
        static_assert(aimp::AlienGrabLeverDefers(0xEADB58)&&aimp::AlienGrabLeverDefers(0xDBB2A0)&&
                      aimp::AlienGrabLeverDefers(0xDBB360)&&aimp::AlienGrabLeverDefers(0xDBB1B8));
        static_assert(!aimp::AlienGrabLeverDefers(0xEABF80)&&!aimp::AlienGrabLeverDefers(0xEABE00)&&
                      !aimp::AlienGrabLeverDefers(0xEAD858)&&!aimp::AlienGrabLeverDefers(0xEAE5D0)&&!aimp::AlienGrabLeverDefers(0));
        alignas(16) static unsigned char player[0x400],action[0x40];
        struct Flags{static void __fastcall Set(void*,void*,uint32_t,uint32_t){}};
        const auto Arm=[&](uint32_t actionRva){Setup();aimp::alienProvoke={};memset(player,0,sizeof(player));memset(action,0,sizeof(action));
            aimp::setFlag=reinterpret_cast<aimp::FlagFn>(&Flags::Set);
            W(ap,4,1);                                                     // the Alien's profile
            W(player,0,aimp::base+0xEF5D80);W(player,0x50,13);W(player,0x33C,500);
            W(rec,0x42C,P(player));W(rec,0x430,13);W(as,0x10,P(rec));     // its own selection is the copy, 0 m away
            W(action,0,aimp::base+actionRva);W(action,4,P(a));W(a,0x36C,P(action));
            assert(!strcmp(aimp::NpcAlienProvokeQueue(P(player),13,1,30,true),"armed"));};
        Arm(0xEADB58);Visit();                                             // vent exit (action18): wait
        assert(aimp::alienProvoke.inRange==1&&aimp::alienProvoke.grabDeferred==1&&aimp::alienProvoke.grabCalls==0);
        assert(aimp::alienProvoke.grabDeferredAction==0xEADB58&&!*aimp::alienProvoke.grabResult);
        W(action,0,aimp::base+0xDBB1B8);Visit();assert(aimp::alienProvoke.grabDeferred==2&&aimp::alienProvoke.grabCalls==0);
        W(action,0,aimp::base+0xEABF80);Visit();                           // ordinary locomotion: the lever's native begin runs
        assert(aimp::alienProvoke.grabCalls==1&&!strcmp(aimp::alienProvoke.grabResult,"grab_api_unavailable"));
        Visit();assert(aimp::alienProvoke.grabCalls==1);                  // still at most once a second
        Arm(0xEABF80);W(a,0x36C,0);Visit();assert(aimp::alienProvoke.grabCalls==1&&!aimp::alienProvoke.grabDeferred); // no action read: unchanged
        aimp::setFlag=nullptr;aimp::alienProvoke={};
        puts("alien grab lever: deferred during action18/backstage actions, begun from ordinary actions");
    }
    return 0;
}


#include "npc_replica_test_stubs.h"
#include "npc_tension_test_stubs.h"
namespace aimp { Config& Config::Get(){static Config config;return config;} }
