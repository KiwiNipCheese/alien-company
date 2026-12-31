// Reuse owned-memory fixtures and run legacy single-target tests too.
#define main LegacyTargetTests
#include "test_npc_target.cpp"
#undef main
namespace {
unsigned char player[0x4000],secondRec[0x500],playerRec[0x500];
int allowedCalls=0,resets=0;bool resetChangesIdentity=false;
void __fastcall PairReset(void* pool,void*,bool limiters){
    assert(!limiters);const int i=reinterpret_cast<uintptr_t>(pool)==400?0:1;assert(reinterpret_cast<uintptr_t>(pool)==400+i);
    assert(!aimp::Word(P(i?vs:as)+0xC));++resets;
    if(resetChangesIdentity)W(i?v:a,0x54,999);
}

void __fastcall PairSet(void* system,void*,void* target){
    assert((system==as&&target==v)||(system==vs&&target==a));++starts;
    auto r=system==as?rec:secondRec;auto b=system==as?v:a;
    W(system,0xC,P(r));W(r,0x42C,P(b));W(r,0x430,system==as?7:6);W(r,0x14,4);
}
void __fastcall PairClear(void* system,void*){assert(system==as||system==vs);++clears;W(system,0xC,0);}
void __fastcall PairAlert(void* component,void*,uint32_t value){assert(component==aa||component==va);++alerts;W(component,8,value);}
void* __fastcall Get(void* system,void*){return reinterpret_cast<void*>(aimp::Word(aimp::Word(P(system)+0x10)+0x42C));}
bool __fastcall Allowed(void* node,void*,void* body,void* arg){assert(node==ap&&arg==vp&&(body==a||body==v));++allowedCalls;return true;}
void Fixture(){
    aimp::duel={};Setup();resets=0;resetChangesIdentity=false;aimp::resetSenses=reinterpret_cast<aimp::ResetSensesFn>(&PairReset);aimp::duelHooks=true;aimp::duelCancel=false;aimp::mutualSince=0;
    memset(player,0,sizeof(player));memset(secondRec,0,sizeof(secondRec));memset(playerRec,0,sizeof(playerRec));allowedCalls=0;
    W(table,0,P(player));W(player,0,aimp::base+0xEF5D80);W(player,0x50,1);W(player,0x54,1000);W(player,0x58,1001);W(player,0x7C8,1002);W(player,0x33C,1000);
    W(playerRec,0x42C,P(player));W(playerRec,0x430,1);W(as,0x10,P(playerRec));W(vs,0x10,P(playerRec));W(as,0x14,P(playerRec));W(vs,0x14,P(playerRec));
    aimp::setTarget=reinterpret_cast<aimp::SetFn>(&PairSet);aimp::clearTarget=reinterpret_cast<aimp::ClearFn>(&PairClear);aimp::setAlert=reinterpret_cast<aimp::AlertFn>(&PairAlert);
    aimp::originalGet=reinterpret_cast<aimp::TargetGetFn>(&Get);aimp::originalAllowed=reinterpret_cast<aimp::AllowedFn>(&Allowed);
}
void Arm(){assert(!strcmp(aimp::NpcDuelQueue(P(a),6,7,P(player),1),"queued"));}
void Tick(int i){aimp::NpcTargetVisit(P(i?ve:ae),1);}
void Commit(){Tick(0);Tick(1);W(as,0x10,P(rec));W(as,0x14,P(rec));W(vs,0x10,P(secondRec));W(vs,0x14,P(secondRec));Tick(0);Tick(1);}
void Attack(){aimp::mutualSince=GetTickCount64()-1001;assert(!strcmp(aimp::NpcDuelAttack(),"armed"));Tick(0);Tick(1);}
void ReleaseBoth(){aimp::NpcDuelCancel();Tick(0);assert(aimp::duel.active);Tick(1);assert(!aimp::duel.active);}
}
int main(){
    LegacyTargetTests();
    Fixture();Arm();assert(starts==0);aimp::NpcTargetVisit(P(ae),0);assert(starts==0);
    assert(aimp::DuelRelation(a+0x280,player,true)==0&&aimp::DuelRelation(v+0x280,player,false)==0);
    assert(aimp::DuelRelation(a+0x280,v,true)==1&&aimp::DuelRelation(v+0x280,a,false)==1);
    assert(aimp::DuelRelation(player+0x280,a,true)==-1&&aimp::DuelRelation(a+0x280,a,true)==-1);
    assert(!aimp::DuelGet(as,nullptr)&&!aimp::DuelGet(vs,nullptr));
    assert(!aimp::DuelAllowed(ap,nullptr,a,vp)&&!allowedCalls);
    assert(strcmp(aimp::NpcDuelAttack(),"armed"));
    Commit();assert(starts==2&&clears==0);assert(aimp::DuelGet(as,nullptr)==v&&aimp::DuelGet(vs,nullptr)==a);
    assert(!aimp::DuelAllowed(ap,nullptr,a,vp));Attack();assert(alerts==2);
    assert(aimp::DuelAllowed(ap,nullptr,a,vp)&&aimp::DuelAllowed(ap,nullptr,v,vp)&&allowedCalls==2);
    assert(!strcmp(aimp::NpcTargetQueue(P(a),6,7,1),"target_trial_active"));
    ReleaseBoth();assert(clears==2&&alerts==4&&aimp::duel.sides[0].cleanupOk&&aimp::duel.sides[1].cleanupOk);Tick(0);Tick(1);assert(clears==2);
    Fixture();Arm();aimp::NpcDuelCancel();Tick(0);Tick(1);assert(!starts&&!clears&&!aimp::duel.active);
    Fixture();Arm();Commit();Attack();W(vs,0x10,P(playerRec));assert(!aimp::DuelAllowed(ap,nullptr,a,vp));Tick(0);Tick(1);Tick(0);assert(!aimp::duel.active&&clears==2);
    Fixture();Arm();Commit();W(vs,0xC,P(foreign));ReleaseBoth();assert(clears==1&&!aimp::duel.sides[1].cleanupOk);
    Fixture();Arm();Tick(0);aimp::NpcDuelCancel();Tick(0);Tick(1);assert(starts==1&&clears==1&&!aimp::duel.active);
    Fixture();Arm();Commit();aimp::generation=2;Tick(0);assert(!aimp::duel.active&&!clears);
    Fixture();Arm();Commit();W(v,0x54,999);Tick(0);assert(!aimp::duel.active&&clears==1);
    Fixture();Arm();Commit();aimp::duelDeadline=0;Tick(0);Tick(1);assert(!aimp::duel.active&&clears==2);
    Fixture();Arm();Commit();W(player,0x54,777);Tick(0);Tick(1);assert(!aimp::duel.active&&clears==2);
    Fixture();W(vs,0xC,P(foreign));assert(!strcmp(aimp::NpcDuelQueue(P(a),6,7,P(player),1),"existing_forced_target_refused"));assert(!starts);
    Fixture();Arm();Commit();Attack();W(va,8,0);ReleaseBoth();assert(alerts==3); // Preserve a newer native alert value.
    Fixture();Arm();Commit();W(va,8,2);Attack();assert(alerts==1&&aimp::duel.sides[1].aggressionReady&&aimp::duel.sides[1].alertCalls==0);
    ReleaseBoth();assert(alerts==2&&aimp::Word(P(va)+8)==2); // A native reaction is not our owned alert write.
    Fixture();W(player,0x50,10);W(playerRec,0x430,10);Arm();assert(aimp::duelPlayerId==10);Commit();assert(aimp::DuelRelation(a+0x280,player,true)==0);ReleaseBoth();assert(clears==2);
    Fixture();W(player,0x50,10);Arm();Commit();W(player,0x50,19);Tick(0);Tick(1);assert(!aimp::duel.active&&clears==2);
    Fixture();W(table,0,0);W(table,9*0xB0,P(player));W(player,0x50,10);Arm();Commit();assert(aimp::DuelRelation(a+0x280,player,true)==0);ReleaseBoth();assert(clears==2);
    Fixture();W(table,0,0);W(table,9*0xB0,P(player));Arm();Commit();W(table,9*0xB0,0);Tick(0);Tick(1);assert(!aimp::duel.active&&clears==2);
    Fixture();W(table,9*0xB0,P(player));assert(!strcmp(aimp::NpcDuelQueue(P(a),6,7,P(player),1),"duel_player_refused"));assert(!starts);
    Fixture();Arm();Commit();Attack();assert(!strcmp(aimp::NpcDuelCalm(),"cancel_queued"));Tick(0);Tick(1);
    assert(!aimp::duel.active&&clears==2&&resets==2&&alerts==4&&aimp::Word(P(aa)+8)==0&&aimp::Word(P(va)+8)==0);
    assert(aimp::duel.sides[0].cleanupOk&&aimp::duel.sides[1].cleanupOk&&aimp::duel.sides[0].memoryResetCalls==1&&aimp::duel.sides[1].calmAlertCalls==1);Tick(0);Tick(1);assert(resets==2);
    Fixture();Arm();Commit();aimp::resetSenses=nullptr;assert(!strcmp(aimp::NpcDuelCalm(),"calm_api_unavailable"));ReleaseBoth();assert(!resets);
    Fixture();Arm();Commit();assert(!strcmp(aimp::NpcDuelCalm(),"cancel_queued"));W(vs,0xC,P(foreign));Tick(0);Tick(1);assert(resets==1&&!aimp::duel.sides[1].cleanupOk);
    Fixture();Arm();Commit();assert(!strcmp(aimp::NpcDuelCalm(),"cancel_queued"));aimp::generation=2;Tick(0);assert(!clears&&!resets);
    Fixture();Arm();Commit();assert(!strcmp(aimp::NpcDuelCalm(),"cancel_queued"));resetChangesIdentity=true;Tick(0);Tick(1);assert(!alerts&&!aimp::duel.sides[0].cleanupOk);
    puts("reciprocal target ownership, player exclusion, mutual selection gating and two-sided cleanup passed");
}

#include "npc_replica_test_stubs.h"
