// Shares the target adapter's lock, validated bindings and native entry points.
NpcDuelSnapshot duel;
Binding combatants[2];
uint32_t duelPlayer=0,duelPlayerId=0,duelPlayerEntry=0,playerA=0,playerB=0,playerLink=0;
uint64_t duelDeadline=0,mutualSince=0;
bool duelCancel=false,duelHooks=false;
using TargetGetFn=void*(__thiscall*)(void*);
using AllowedFn=bool(__thiscall*)(void*,void*,void*);
TargetGetFn originalGet=nullptr;AllowedFn originalAllowed=nullptr;
using ResetSensesFn=void(__thiscall*)(void*,bool);
ResetSensesFn resetSenses=nullptr;
bool DuelResetSenses(const Binding& a){__try{resetSenses(reinterpret_cast<void*>(a.pool),false);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}

bool PlayerSame(){
    return duelPlayer&&duelPlayerEntry&&Word(duelPlayerEntry)==duelPlayer&&Word(duelPlayer)==base+0xEF5D80&&
        duelPlayerId&&Word(duelPlayer+0x50)==duelPlayerId&&Word(duelPlayer+0x54)==playerA&&Word(duelPlayer+0x58)==playerB&&Word(duelPlayer+0x7C8)==playerLink;
}
int DuelIndex(uintptr_t body){for(int i=0;i<2;++i)if(body==combatants[i].body)return i;return -1;}
bool DuelScope(int i){return i>=0&&duel.active&&CharacterSpawnGeneration()==duel.generation&&Same(combatants[i])&&PlayerSame();}
bool DuelRecord(uint32_t record,int i){const auto& v=combatants[1-i];return record&&Word(record+0x42C)==v.body&&Word(record+0x430)==v.id&&Word(record+0x14)>0&&Word(record+0x14)<10000;}
bool Mutual(){
    if(!duel.active||duelCancel||GetTickCount64()>=duelDeadline||CharacterSpawnGeneration()!=duel.generation||!PlayerSame())return false;
    for(int i=0;i<2;++i){const auto& b=combatants[i];const auto& s=duel.sides[i];
        if(!Same(b)||!Living(b)||!s.starts||s.finished||!DuelRecord(s.record,i)||Word(b.system+0xC)!=s.record||
            Word(b.system+0x10)!=s.record||Word(b.system+0x14)!=s.record)return false;
    }
    return true;
}
// -1 delegates to native behavior; 0/1 are explicit scoped answers.
int DuelRelation(void* component,void* target,bool candidate){
    Lock lock;const int i=DuelIndex(reinterpret_cast<uintptr_t>(component)-0x280);
    if(!DuelScope(i))return -1;
    if(reinterpret_cast<uintptr_t>(target)==duelPlayer){++duel.sides[i].playerRejected;return 0;}
    if(reinterpret_cast<uintptr_t>(target)==combatants[1-i].body&&Same(combatants[1-i])&&Living(combatants[1-i])&&!duelCancel&&GetTickCount64()<duelDeadline){++duel.sides[i].pairAccepted;return 1;}
    return -1;
}
void* __fastcall DuelGet(void* system,void*){
    void* result=originalGet(system);
    // The music's read of the local player's hunters (2BCEA0, npc_tension.h).
    if(NpcTensionSelectSite(reinterpret_cast<uintptr_t>(_ReturnAddress())))return NpcTensionSelected(system,result);
    Lock lock;
    for(int i=0;i<2;++i)if(reinterpret_cast<uintptr_t>(system)==combatants[i].system&&DuelScope(i)){
        // A current player/foreign target or a stale forced record is never
        // exposed through this getter during the paired experiment.
        if(duelCancel||GetTickCount64()>=duelDeadline||result!=reinterpret_cast<void*>(combatants[1-i].body)||
           !Same(combatants[1-i])||!DuelRecord(duel.sides[i].record,i)||Word(combatants[i].system+0x10)!=duel.sides[i].record){++duel.sides[i].getRejected;return nullptr;}
    }
    return result;
}
bool __fastcall DuelAllowed(void* node,void*,void* body,void* argument){
    if(NpcReplicaGateAttackBlocked(reinterpret_cast<uintptr_t>(body)))return false;
    {Lock lock;const int i=DuelIndex(reinterpret_cast<uintptr_t>(body));
        if(DuelScope(i)){
            if(!duel.attack||!Mutual()){++duel.sides[i].attackRejected;return false;}
            ++duel.sides[i].attackChecked;
        }
    }
    // Preserve the original attack eligibility; never force a cinematic attack.
    return originalAllowed(node,body,argument);
}
bool DuelSet(const Binding& a,const Binding& v){__try{setTarget(reinterpret_cast<void*>(a.system),reinterpret_cast<void*>(v.body));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool DuelClear(const Binding& a){__try{clearTarget(reinterpret_cast<void*>(a.system));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool DuelAlert(const Binding& a,uint32_t value){__try{setAlert(reinterpret_cast<void*>(a.alert),value);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void DuelFinish(const char* reason){duel.active=false;duel.state=reason;duel.remainingMs=0;mutualSince=0;}
void DuelReleaseSide(int i){
    auto& s=duel.sides[i];const auto& a=combatants[i];
    if(s.finished)return;
    if(!Same(a)){s.finished=true;s.cleanupOk=false;return;}
    bool ok=true;
    if(!duel.calmRequested&&s.alertCalls&&s.originalAlert!=2&&Word(a.alert+8)==2){++s.alertRestores;ok=DuelAlert(a,s.originalAlert);}
    if(CharacterSpawnGeneration()!=duel.generation||!Same(a)){s.finished=true;s.cleanupOk=false;return;}
    s.currentAlert=Word(a.alert+8);
    if(s.starts){
        if(Word(a.system+0xC)==s.record&&DuelRecord(s.record,i)){++s.releases;ok=DuelClear(a)&&ok;ok=!Word(a.system+0xC)&&ok;}
        else ok=false; // Never clear a record installed by somebody else.
    }
    // Explicit reset trial, distinct from restoring our own alert write.
    // Clear our force first: senses reset invalidates candidate records even
    // when another reference keeps their allocation alive. Never retain/reuse it.
    if(duel.calmRequested&&ok&&s.starts==1&&s.releases==1){
        if(CharacterSpawnGeneration()!=duel.generation||!Same(a)||!Living(a)||!PlayerSame()||Word(a.system+0xC)||!resetSenses)ok=false;
        else {
            ++s.memoryResetCalls;ok=DuelResetSenses(a);
            if(CharacterSpawnGeneration()!=duel.generation||!Same(a)||!Living(a)||!PlayerSame()||Word(a.system+0xC))ok=false;
            if(ok){++s.calmAlertCalls;ok=DuelAlert(a,0);}
            if(CharacterSpawnGeneration()!=duel.generation||!Same(a))ok=false;
            else {s.currentAlert=Word(a.alert+8);ok=ok&&s.currentAlert==0;}
        }
    }
    s.cleanupOk=ok;s.finished=true;
}
void DuelVisit(uintptr_t executor,uint32_t argument){
    if(!duel.active||applying)return;
    if(CharacterSpawnGeneration()!=duel.generation){DuelFinish("generation_changed_no_write");return;}
    int i=-1;for(int n=0;n<2;++n)if(executor==combatants[n].executor)i=n;
    if(i<0||argument!=1)return;
    struct Applying{Applying(){applying=true;}~Applying(){applying=false;}} guard;
    auto now=GetTickCount64();auto& s=duel.sides[i];const auto& a=combatants[i];++s.visits;
    if((GetAsyncKeyState(VK_F10)&0x8000)||now>=duelDeadline||!PlayerSame()||!Same(combatants[0])||!Same(combatants[1])||!Living(combatants[0])||!Living(combatants[1]))duelCancel=true;
    if(duelCancel){
        if(strcmp(duel.state,"releasing"))duel.stopReason=duel.state;
        duel.attack=false;duel.state="releasing";DuelReleaseSide(i);
        for(int n=0;n<2;++n)if(!Same(combatants[n])){duel.sides[n].finished=true;duel.sides[n].cleanupOk=false;}
        if(duel.sides[0].finished&&duel.sides[1].finished)DuelFinish(duel.sides[0].cleanupOk&&duel.sides[1].cleanupOk?"released":"released_with_ownership_loss");
        return;
    }
    if(!s.starts){
        if(Word(a.system+0xC)){duelCancel=true;duel.state="existing_force_at_admission";return;}
        ++s.starts;const bool ok=DuelSet(a,combatants[1-i]);s.record=Word(a.system+0xC);
        if(!ok||!DuelRecord(s.record,i)){duelCancel=true;duel.state="native_force_not_verified";return;}
    }else if(Word(a.system+0xC)!=s.record||!DuelRecord(s.record,i)){duelCancel=true;duel.state="force_ownership_lost";return;}
    for(int n=0;n<2;++n){const auto& b=combatants[n];auto& row=duel.sides[n];auto current=Word(b.system+0x10),pending=Word(b.system+0x14);
        row.selectedId=current?Word(current+0x430):0;row.pendingId=pending?Word(pending+0x430):0;row.currentAlert=Word(b.alert+8);
    }
    if(Mutual()){if(!mutualSince)mutualSince=now;duel.stableMs=uint32_t(now-mutualSince);}
    else {mutualSince=0;duel.stableMs=0;if(duel.attack){duelCancel=true;duel.state="mutual_selection_lost";return;}}
    if(duel.attack&&!s.aggressionReady){
        // Both selected+pending targets must still be reciprocal at each call.
        const auto current=Word(a.alert+8);
        if(!Mutual()||(current!=s.originalAlert&&current!=2)){duelCancel=true;duel.state="selection_or_alert_changed";return;}
        // The other Joe's native reaction can already put this one in state2.
        // Observe that state without claiming/restoring an alert write we did not make.
        if(current!=2){
            ++s.alertCalls;
            if(!DuelAlert(a,2)||CharacterSpawnGeneration()!=duel.generation||!Same(a)||Word(a.alert+8)!=2){duelCancel=true;duel.state="native_alert_not_verified";return;}
        }
        s.currentAlert=2;s.aggressionReady=true;
    }
    duel.state=duel.attack?"aggressive":duel.stableMs>=1000?"mutual_ready":"selecting";
    duel.remainingMs=uint32_t(duelDeadline-now);
}
