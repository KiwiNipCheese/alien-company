// Session guards: pure policy behind the save/load distinction, the newest
// checkpoint slot, level exits while connected and the client no-save path
// (game/checkpoint_state.h, checkpoint_slot.h, level_exit_policy.h,
// checkpoint_save_policy.h). The native hooks themselves need a game process.
#include "game/checkpoint_state.h"
#include "game/checkpoint_slot.h"
#include "game/level_exit_policy.h"
#include "game/checkpoint_save_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace aimp;

namespace {
void SaveManagerStates(){
    namespace cs=checkpoint_state;using A=cs::Activity;cs::Raw r;
    assert(cs::Classify(r)==A::Idle&&!cs::Busy(r));
    // The only native load state (78C910) is the only load.
    r.state=cs::kLoad;assert(cs::Classify(r)==A::Load&&cs::Busy(r)&&cs::LoadInFlight(r));
    // Every write state and every save request is a save, and busy natively (77B630).
    for(uint32_t s:{cs::kCheckpointWrite,cs::kProgressionWrite,cs::kProgressionWrite2,cs::kSettingsWrite,cs::kMissionResave}){
        r={};r.state=s;assert(cs::Classify(r)==A::Save&&cs::Busy(r)&&!cs::LoadInFlight(r));}
    r={};r.saveRequest=1;assert(cs::Classify(r)==A::Save&&cs::Busy(r));
    r={};r.progressionRequest=1;assert(cs::Classify(r)==A::Save&&cs::Busy(r));
    r={};r.progressionStatsRequest=1;assert(cs::Classify(r)==A::Save&&cs::Busy(r));
    r={};r.settingsRequest=1;assert(cs::Classify(r)==A::Save&&cs::Busy(r));
    // The confirm byte alone requests nothing (native 77B630 ignores +AC1).
    r={};r.saveConfirm=1;assert(cs::Classify(r)==A::Idle&&!cs::Busy(r));
    // A load the native refused (+0x404C) replaces no world: not busy, not a load.
    r={};r.refusedLoad=1;assert(cs::Classify(r)==A::Idle&&!cs::Busy(r)&&!cs::LoadInFlight(r));
    // A load in flight wins over a stale save request byte.
    r={};r.state=cs::kLoad;r.saveRequest=1;assert(cs::Classify(r)==A::Load);
    for(uint32_t s=1;s<=6;++s){r={};r.state=s;assert(cs::Classify(r)==A::Storage&&cs::Busy(r));}
    for(uint32_t s:{7u,8u,0xAu,0xFu,0x14u,0x18u,0x1Au,0x1Bu,0x1Cu,0x1Du,0x1Fu,0x20u,0x21u}){
        r={};r.state=s;assert(cs::Classify(r)==A::Dialog&&cs::Busy(r)&&!cs::LoadInFlight(r));}
    assert(!std::strcmp(cs::Name(A::Load),"load")&&!std::strcmp(cs::Name(A::Save),"save")&&!std::strcmp(cs::Name(A::Dialog),"dialog"));
    // One save that stays in flight for many frames counts once; the next counts again.
    cs::SaveCounter counter;
    for(A a:{A::Idle,A::Save,A::Save,A::Save,A::Dialog,A::Save,A::Idle,A::Load,A::Load,A::Idle,A::Save})counter.Observe(a);
    assert(counter.saves==3&&counter.loads==1&&counter.last==A::Save);
}

void Slots(){
    namespace sl=checkpoint_slot;sl::Policy p;
    assert(sl::Parse("auto",p)&&p==sl::Policy::Auto&&sl::Parse("",p)&&p==sl::Policy::Auto);
    assert(sl::Parse("0",p)&&p==sl::Policy::Slot0&&sl::Parse("CHSV00",p)&&p==sl::Policy::Slot0);
    assert(sl::Parse("1",p)&&p==sl::Policy::Slot1&&sl::Parse("chsv01",p)&&p==sl::Policy::Slot1);
    assert(!sl::Parse("2",p)&&!sl::Parse("CHSV02",p));
    // Mission-start saves ([net] checkpoint = MSSVnn): always the CHSV01
    // slot load, never a wait, never the native current slot or a captured slot.
    unsigned mission=0;
    assert(sl::Parse("MSSV04",p,mission)&&p==sl::Policy::Mission&&mission==4);
    assert(sl::Parse("mssv16",p,mission)&&mission==16&&sl::Parse("MSSV16.ais",p,mission)&&mission==16&&sl::Parse("MSSV4",p,mission)&&mission==4);
    assert(!sl::Parse("MSSV",p,mission)&&!sl::Parse("MSSV100",p,mission)&&!sl::Parse("MSSV1a",p,mission)&&!sl::Parse("XSSV04",p,mission));
    assert(sl::MissionFileName(4)=="MSSV04.ais"&&sl::MissionFileName(16)=="MSSV16.ais"&&!std::strcmp(sl::PolicyName(sl::Policy::Mission),"mission_save"));
    auto m=sl::Choose(sl::Policy::Mission,false,false,0,0);assert(m.ready&&m.slot==1&&!std::strcmp(m.why,"configured_mission_save"));
    m=sl::Choose(sl::Policy::Mission,true,true,0,0);assert(m.ready&&m.slot==1);
    // auto: the native current slot once the catalog is ready (0 after the
    // session's first terminal save, 1 after the coordinated CHSV01 load).
    auto c=sl::Choose(sl::Policy::Auto,true,true,0,0);assert(c.ready&&c.slot==0&&!std::strcmp(c.why,"native_current_slot"));
    c=sl::Choose(sl::Policy::Auto,true,true,1,0);assert(c.ready&&c.slot==1);
    // Unknown slot (frontend before its Continue menu, catalog not ready): wait, bounded.
    c=sl::Choose(sl::Policy::Auto,true,true,-1,0);assert(!c.ready);
    c=sl::Choose(sl::Policy::Auto,true,false,0,sl::kCatalogWaitMs-1);assert(!c.ready&&!std::strcmp(c.why,"waiting_for_native_save_catalog"));
    c=sl::Choose(sl::Policy::Auto,false,false,-1,sl::kCatalogWaitMs);assert(c.ready&&c.slot==1&&!std::strcmp(c.why,"native_slot_unknown_fell_back_to_chsv01"));
    c=sl::Choose(sl::Policy::Auto,true,true,5,sl::kCatalogWaitMs);assert(c.ready&&c.slot==1); // never an unsupported slot
    // A pinned slot never waits and ignores the native current slot.
    c=sl::Choose(sl::Policy::Slot1,false,false,0,0);assert(c.ready&&c.slot==1&&!std::strcmp(c.why,"configured_chsv01"));
    c=sl::Choose(sl::Policy::Slot0,true,true,1,0);assert(c.ready&&c.slot==0);
    assert(!std::strcmp(sl::FileName(0),"CHSV00.ais")&&!std::strcmp(sl::FileName(1),"CHSV01.ais"));
    assert(sl::IsSlotFile("CHSV00.ais",0)&&!sl::IsSlotFile("CHSV00.ais",1)&&!sl::IsSlotFile(nullptr,1)&&!sl::IsSlotFile("PROGRESSION.ais",1));
}

void LevelExits(){
    namespace le=level_exit;
    assert(le::Classify(0x1993A0)==le::Caller::SwitchLevel&&le::Classify(0x405577)==le::Caller::MenuFrontend);
    assert(le::Classify(0x10FDD1)==le::Caller::FrontendEntity&&le::Classify(0x1993A1)==le::Caller::Other&&le::Classify(0)==le::Caller::Other);
    le::Policy p;
    assert(le::Parse("end_session",p)&&p==le::Policy::EndSession&&le::Parse("",p)&&p==le::Policy::EndSession);
    assert(le::Parse("hold",p)&&p==le::Policy::Hold&&le::Parse("allow",p)&&p==le::Policy::Allow&&!le::Parse("loop",p));
    // Only a scripted level switch while connected, and never with allow.
    for(auto caller:{le::Caller::SwitchLevel,le::Caller::MenuFrontend,le::Caller::FrontendEntity,le::Caller::Other})
        for(auto policy:{le::Policy::EndSession,le::Policy::Hold,le::Policy::Allow})
            for(bool connected:{false,true})
                assert(le::Refuse(policy,caller,connected)==(connected&&caller==le::Caller::SwitchLevel&&policy!=le::Policy::Allow));
    assert(le::EndsSession(le::Policy::EndSession)&&!le::EndsSession(le::Policy::Hold)&&!le::EndsSession(le::Policy::Allow));
    // The queue_level ring has 16 entries: undo the last push, wrapping.
    assert(le::RolledBackWrite(5)==4&&le::RolledBackWrite(0)==15&&le::RolledBackWrite(15)==14);
    assert(!std::strcmp(le::CallerName(le::Caller::SwitchLevel),"switch_level")&&!std::strcmp(le::PolicyName(le::Policy::Hold),"hold"));
    // [net] level_transition: end (default) keeps the level_exit policy; carry holds every
    // connected SwitchLevel (even with level_exit = allow) and carries it on the host only.
    le::Transition t;
    assert(le::ParseTransition("",t)&&t==le::Transition::End&&le::ParseTransition("end",t)&&t==le::Transition::End);
    assert(le::ParseTransition("carry",t)&&t==le::Transition::Carry&&!le::ParseTransition("relaunch",t));
    assert(!std::strcmp(le::TransitionName(le::Transition::Carry),"carry")&&!std::strcmp(le::TransitionName(le::Transition::End),"end"));
    // image (carry by image): held and carried exactly like carry; only the load channel differs.
    assert(le::ParseTransition("image",t)&&t==le::Transition::Image&&!std::strcmp(le::TransitionName(le::Transition::Image),"image"));
    for(auto caller:{le::Caller::SwitchLevel,le::Caller::MenuFrontend,le::Caller::FrontendEntity,le::Caller::Other})
        for(auto policy:{le::Policy::EndSession,le::Policy::Hold,le::Policy::Allow})
            for(bool connected:{false,true}){
                assert(le::Holds(policy,le::Transition::End,caller,connected)==le::Refuse(policy,caller,connected));
                assert(le::Holds(policy,le::Transition::Carry,caller,connected)==(connected&&caller==le::Caller::SwitchLevel));
                assert(le::Holds(policy,le::Transition::Image,caller,connected)==(connected&&caller==le::Caller::SwitchLevel));
            }
    assert(le::Carries(le::Transition::Carry,true)&&!le::Carries(le::Transition::Carry,false)&&!le::Carries(le::Transition::End,true));
    assert(le::Carries(le::Transition::Image,true)&&!le::Carries(le::Transition::Image,false));
}

void ClientSaves(){
    namespace sp=checkpoint_save_policy;
    // Only the Checkpoint handler's own save decision, and only on a co-op client.
    assert(sp::ForceNoSavePath(sp::kCheckpointSaveDecisionReturnRva,true));
    assert(!sp::ForceNoSavePath(sp::kCheckpointSaveDecisionReturnRva,false));
    assert(!sp::ForceNoSavePath(0x1A27DD,true)); // the same handler's dialog decision stays native
    assert(!sp::ForceNoSavePath(0x1A2D16,true)&&!sp::ForceNoSavePath(0x38C771,true));
    assert(sp::kCheckpointSaveDecisionReturnRva==sp::kCheckpointSaveDecisionCallRva+5);
}
} // namespace

int main(){
    SaveManagerStates();
    Slots();
    LevelExits();
    ClientSaves();
    std::puts("session guards: save-manager states, newest checkpoint slot, level exits while connected, client no-save path PASS");
    return 0;
}
