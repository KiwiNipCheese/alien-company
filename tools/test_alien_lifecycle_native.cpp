// The real lifecycle/3D3B50 wrapper, with explicit native factory and owner
// boundaries. This proves admission/callback bookkeeping, not engine physics.
#include <windows.h>
DWORD LifecycleTestNow();
#define GetTickCount LifecycleTestNow
#include "game/alien_lifecycle_native.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <crtdbg.h>

namespace {
alignas(16) unsigned char fixtureImage[0x1360000],world[32],characterManager[0x100],manager[0x100],pool[32];
alignas(16) unsigned char pathEntities[6][0x100],pathAllocations[6][32],lookupOwner[16],container[32],indexRows[16],children[32],childRows[16];
alignas(16) unsigned char body[0x4400],physical[0x250],physicalOther[0x250],record[0x1D0],action[0x100],executor[32],bodyLink[32];
alignas(16) unsigned char privateGraphAllocation[32],privateGraphEntity[0x60];
alignas(16) unsigned char request[0xF0],seenRequest[0xF0];
uint32_t clockMs=10000,generation=2;
bool sectionInitialized=false,ownerBound=false,ownerAvailable=true,ownerValid=true,captureValid=true,submitWorks=true;
bool validPhysicalReplacement=false,physicsAvailable=true;
unsigned originalCalls=0,submitted=0,phaseCalls=0,mutation=0;
uint32_t submittedActionRevision=0;uint8_t submittedActionType=0;
bool omitCallback=false,badProfile=false,wrongCallback=false,nestedForeign=false;
bool mutationBeforeCallback=false,publishDuringFactory=false,phaseAfterFactoryCallback=false;
unsigned spawnBoundaryCalls=0,triggerCreations=0,triggerReleases=0,handleReleases=0;
unsigned outerReentryStage=0,outerMutation=0;
bool spawnBoundaryAccepts=true;
uintptr_t seenPointer=0;bool seenAligned=false;
aimp::NpcPositionActor capturedActor;
aimp::AlienReplicaBirth submittedBirth;
aimp::AlienReplicaOwnerBinding submittedBinding;
constexpr uintptr_t OriginalResult=0x12345678;
void PublishedPhase();
void PublishNativeCache();
void ControllerPhase();
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,size_t at,uintptr_t value){const auto word=uint32_t(value);std::memcpy(static_cast<unsigned char*>(p)+at,&word,4);}
void F(void* p,size_t at,float value){std::memcpy(static_cast<unsigned char*>(p)+at,&value,4);}
uint32_t U(const void* p,size_t at){uint32_t v;std::memcpy(&v,static_cast<const unsigned char*>(p)+at,4);return v;}
void MutateActor(){
    switch(mutation){
    case 1:capturedActor.physical=P(physicalOther);break;
    case 2:W(fixtureImage,0x1307A48,0);capturedActor.entry+=0xB0;W(fixtureImage,0x1307A48+0xB0,P(body));break;
    case 3:++capturedActor.path.ids[3];W(pathEntities[3],12,capturedActor.path.ids[3]);break;
    case 4:++generation;capturedActor.generation=generation;break;
    case 5:++capturedActor.id;W(body,0x50,capturedActor.id);break;
    case 6:aimp::AlienLifecycleNativeReset();break;
    case 7:assert(aimp::AlienLifecycleNativeSubmit(11,aimp::state.view.epoch,1,2,false));break;
    case 8:assert(aimp::AlienLifecycleNativeSubmit(11,aimp::state.view.epoch,2,2,true));break;
    default:break;
    }
}
uintptr_t __fastcall OriginalCreate(void* nativeManager,void*,const void* input){
    using namespace aimp;
    ++originalCalls;assert(P(nativeManager)==P(characterManager)+4);
    seenPointer=P(input);seenAligned=(P(input)&15)==0;std::memcpy(seenRequest,input,sizeof(seenRequest));
    // Native creation is independent of the adapter's admission result. The
    // v172 failure forwarded an authentic request, created this body, and lost
    // its receipt because the fixture had incorrectly skipped this boundary
    // whenever the adapter failed to establish its permit.
    if(U(input,0x28)!=authored_alien::Candidate().leaf||U(input,0x2C)!=authored_alien::Candidate().parent)return OriginalResult;
    assert(seenAligned);
    if(nestedForeign){
        nestedForeign=false;alignas(16) unsigned char other[0xF0];std::memcpy(other,input,sizeof(other));
        W(other,0x28,0xABCDEF01);assert(ObserveAuthoredCreate(nativeManager,nullptr,other)==OriginalResult);
        assert(!birthFactoryPermit.descriptor||birthFactoryPermit.descriptor==P(input));
        seenPointer=P(input);seenAligned=true;std::memcpy(seenRequest,input,sizeof(seenRequest));
    }
    // Boundary double for371DE0's persistent profile copy, then3D0470's
    // completed factory return. The production callback validates this memory.
    std::memcpy(record+0x50,static_cast<const unsigned char*>(input)+0x50,16);
    std::memcpy(record+0x60,static_cast<const unsigned char*>(input)+0x60,4);
    W(record,0x34,badProfile?2:U(input,0x30));W(record,0x16C,P(privateGraphAllocation));
    W(body,0,aimp::image+0xEF5D80);W(body,0x50,U(input,0));W(body,0x64,P(record)+0x30);
    W(body,0x54,authored_alien::Candidate().leaf);W(body,0x58,authored_alien::Candidate().parent);
    W(fixtureImage,0x1307A48,P(body)); //3CEC20 ->3EE330 publishes only the body
    fixtureImage[0x1307A48+0xA8]=physicsAvailable?1:0; // later3FEEE0 phase marker
    W(body,0x34D8,P(executor));W(executor,0,image+0xEEDF24);W(executor,12,P(body));W(executor,16,U(input,0));
    W(body,0x7C8,P(bodyLink));W(body,0x2CD0,P(body));
    W(pathEntities[5],0xD4,U(input,0)); // native3D3B50 resolves/publishes this id
    std::memcpy(capturedActor.root,record+0x50,12);std::memcpy(capturedActor.physics,record+0x50,12);
    std::memcpy(body+0x70,record+0x50,12);std::memcpy(physical+0x120,record+0x50,12);
    if(mutationBeforeCallback)MutateActor();
    if(publishDuringFactory){
        PublishNativeCache();PublishedPhase();
        // Native callbacks may observe the new cache before3D0470 has returned.
        assert(!state.view.failed&&!state.binding.actor.body&&!state.view.appliedRevision);
    }
    if(!omitCallback)AlienLifecycleNativeFactoryReturned(P(characterManager),P(record),P(input)+(wrongCallback?16:0),P(body));
    if(phaseAfterFactoryCallback){
        assert(state.factoryActive&&state.view.creationReturned);
        AlienLifecycleNativeBirthActorPhase(P(body));PublishNativeCache();PublishedPhase();
        assert(!AlienLifecycleNativeBirthControllerPending(capturedActor.entry));ControllerPhase();
        assert(!submitted&&!state.view.birthSubmitted&&!state.binding.actor.body&&!state.view.appliedRevision);
    }
    W(record,0x160,P(body)); // original parent stores EAX after the inner return
    if(!mutationBeforeCallback)MutateActor();return OriginalResult;
}
uintptr_t __fastcall OriginalIdle(void* nativeAction,void*){
    assert(P(nativeAction)==P(action));++action[0x19];action[0x1A]=1;
    W(action,0,aimp::image+0xEAD858);return P(action);
}
uintptr_t __fastcall OriginalHidden(void* nativeAction,void*,uint32_t type,void*,void*){
    assert(P(nativeAction)==P(action)&&type==77);++action[0x19];action[0x1A]=77;
    W(action,0,aimp::image+0xDBB1B8);body[0x2D9]=body[0x2DA]=1;return P(action);
}
void Setup(){
    using namespace aimp;
    if(sectionInitialized)DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(fixtureImage+0x134EF48));
    std::memset(fixtureImage,0,sizeof(fixtureImage));std::memset(pathEntities,0,sizeof(pathEntities));
    std::memset(pathAllocations,0,sizeof(pathAllocations));std::memset(body,0,sizeof(body));
    std::memset(record,0,sizeof(record));std::memset(action,0,sizeof(action));
    std::memset(executor,0,sizeof(executor));std::memset(bodyLink,0,sizeof(bodyLink));
    std::memset(privateGraphAllocation,0,sizeof(privateGraphAllocation));std::memset(privateGraphEntity,0,sizeof(privateGraphEntity));
    std::memset(request,0,sizeof(request));std::memset(seenRequest,0,sizeof(seenRequest));
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(fixtureImage+0x134EF48));sectionInitialized=true;
    aimp::image=P(fixtureImage);installed=attempted=true;state={};actionJournal={};constructorsActive=0;
    birthFactoryPermit={};spawnPermit={};originalCreateAuthored=reinterpret_cast<CreateAuthored>(&OriginalCreate);
    originalIdleConstructor=reinterpret_cast<Action0>(&OriginalIdle);
    originalActionConstructor=reinterpret_cast<ActionConstructor>(&OriginalHidden);
    clockMs=10000;generation=2;ownerBound=false;ownerAvailable=ownerValid=captureValid=submitWorks=true;
    validPhysicalReplacement=false;physicsAvailable=true;
    originalCalls=submitted=phaseCalls=mutation=0;omitCallback=badProfile=wrongCallback=nestedForeign=false;
    submittedActionRevision=0;submittedActionType=0;
    mutationBeforeCallback=publishDuringFactory=phaseAfterFactoryCallback=false;
    spawnBoundaryCalls=triggerCreations=triggerReleases=handleReleases=outerReentryStage=outerMutation=0;
    spawnBoundaryAccepts=true;
    submittedBirth={};submittedBinding={};seenPointer=0;seenAligned=false;
    W(fixtureImage,0x134EF40,P(manager));W(fixtureImage,0x134EF3C,P(pool));W(pool,4,1);
    W(fixtureImage,0x12F0C88,P(world));W(world,8,P(characterManager));
    W(fixtureImage,0x1354678,P(lookupOwner));W(lookupOwner,0,P(container));
    W(container,8,1);W(container,12,P(indexRows));W(indexRows,0,P(pathAllocations[4]));
    W(indexRows,4,authored_alien::Candidate().parent);
    for(unsigned i=0;i<6;++i){
        W(pathAllocations[i],12,P(pathEntities[i]));W(pathEntities[i],0,image+0xFE1D2C);
        W(pathEntities[i],12,authored_alien::Candidate().path.ids[i]);
        W(pathEntities[i],8,i?P(pathAllocations[i-1]):0);
    }
    W(fixtureImage,0xFE1D2C+12,image+0x561EF0);W(pathEntities[4],0x2C,P(children));
    W(children,8,1);W(children,12,P(childRows));W(childRows,0,P(pathAllocations[5]));
    W(pathEntities[5],0,image+0xDD08D8);W(pathEntities[5],0x14,image+0xDD0540);W(pathEntities[5],0xF0,5);
    // Actual native3B7A10 creates a separate TemporaryEntity through530950
    // when request+0C/+10 are zero. Its runtime pair is not the authored pair.
    W(privateGraphAllocation,4,1);W(privateGraphAllocation,12,P(privateGraphEntity));
    W(privateGraphEntity,0,image+0xFC8024);W(privateGraphEntity,12,0x22378A02);
    W(privateGraphEntity,16,0x19F8F6F6);W(privateGraphEntity,0x2C,0x405);
    W(body,0x36C,P(action));W(action,0,image+0xEAD858);W(action,4,P(body));action[0x19]=1;action[0x1A]=1;
    W(body,0x2CF0,1);
    capturedActor={};capturedActor.path=authored_alien::Candidate().path;capturedActor.id=21;capturedActor.generation=generation;
    capturedActor.body=P(body);capturedActor.entry=image+0x1307A48;capturedActor.physical=P(physical);
    capturedActor.health=capturedActor.maxHealth=16000;capturedActor.yawValid=true;
    // Exercise production full-path binding and absent native baseline.
    const npc_position::Epoch epoch{33,44,1,2};assert(AlienLifecycleNativeBegin(11,22,epoch,generation));
    assert(AlienLifecycleNativeSubmit(11,epoch,1,1,true));
    // Native trace/aimp.log descriptor000..030.
    // Do not replace the absent optional handle with the authored allocation.
    W(request,0,21);W(request,0xC,0);W(request,0x10,0x19000100);W(request,0x30,1);W(request,0x34,3);
    W(request,0x28,authored_alien::Candidate().leaf);W(request,0x2C,authored_alien::Candidate().parent);
    F(request,0x50,-10);F(request,0x54,-20);F(request,0x58,-30);F(request,0x5C,37.25f);F(request,0x60,-.5f);
    W(request,0x70,0xABCDEF01);std::memcpy(request+0xA4,"ALIEN\0",6);
}
aimp::npc_position::State Source(){
    aimp::npc_position::State s;s.epoch={33,44,1,2};s.sequence=7;s.incarnation=1;s.path=aimp::authored_alien::Candidate().path;
    s.sampleTimeMs=500;s.health=16000;s.yawValid=true;s.yaw=1.25f;
    s.root[0]=s.physics[0]=4;s.root[1]=s.physics[1]=18;s.root[2]=s.physics[2]=-9;return s;
}
aimp::alien_activity::Sample Activity(){return {500,1,false,false,false,7};}
aimp::alien_drive::Sample Drive(){return {8,2,500,true,false,2.,.1};}
bool Supply(uint32_t at=10000){return aimp::AlienLifecycleNativeSupplyBirth(11,1,Source(),Activity(),1,Drive(),at);}
void ArmFactory(){
    // Native on_spawn/5389C0 enqueue is an external producer boundary here.
    // The tested consumer below remains the actual production3D3B50 wrapper.
    aimp::state.spawnIssued=true;aimp::state.spawnIncarnation=1;W(pathEntities[5],0xD4,21);
}
uintptr_t Invoke(){return aimp::ObserveAuthoredCreate(characterManager+4,nullptr,request);}
void ControllerPhase(){aimp::AlienLifecycleNativeBirthControllerPhase(capturedActor.entry);}
void ShadowAndNativeReturn(){
    Setup();assert(Supply());ArmFactory();unsigned char before[sizeof(request)];std::memcpy(before,request,sizeof(before));
    assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted&&phaseCalls==1);
    assert(aimp::state.view.birthReturned&&!aimp::state.view.birthSubmitted);
    ControllerPhase();assert(submitted==1);
    assert(seenPointer!=P(request)&&seenAligned&&!std::memcmp(request,before,sizeof(before)));
    auto expected=Source();std::memcpy(before+0x50,expected.root,12);std::memcpy(before+0x60,&expected.yaw,4);
    assert(!std::memcmp(before,seenRequest,sizeof(before)));assert(U(record,0x5C)==U(request,0x5C));
    assert(submittedBirth.source.sequence==7&&submittedBirth.receivedAt==10000&&submittedBirth.factoryAt==10000);
    assert(submittedBinding.actor.physical==P(physical)&&submittedBirth.factoryBody==P(body));
    const auto view=aimp::AlienLifecycleNativeRead();
    assert(view.birthClaimed&&view.birthReturned&&view.birthSubmitted&&!view.birthFailed);
    assert(view.creationReturned&&view.creationBody==P(body)&&view.creationId==21&&view.creationGraph==P(privateGraphAllocation));
    assert(aimp::state.spawnActor.body==P(body)&&U(record,0x16C)!=P(pathAllocations[5]));
    assert(view.pending&&!view.appliedRevision); // birth is not a lifecycle or physics ACK
    aimp::AlienLifecycleNativeBirthActorPhase(P(body));assert(submitted==1);
    Setup();assert(Supply());ArmFactory();nestedForeign=true;assert(Invoke()==OriginalResult);
    assert(originalCalls==2&&!submitted&&!aimp::birthFactoryPermit.descriptor);ControllerPhase();assert(submitted==1);
    Setup();assert(Supply());ArmFactory();W(pathEntities[5],0xD4,0);assert(Invoke()==OriginalResult);
    // Native90E30 assigns D4 before enqueue. The later3D3B50 store cannot
    // retroactively authorize a factory operation that lacked that identity.
    assert(!submitted&&!aimp::state.spawnActor.body&&!aimp::state.view.creationReturned);
    assert(aimp::state.view.birthFailed&&seenPointer==P(request));
    Setup();assert(Supply());ArmFactory();publishDuringFactory=true;assert(Invoke()==OriginalResult);
    assert(!submitted&&!aimp::state.view.failed);PublishedPhase();assert(!aimp::state.view.appliedRevision);
    ControllerPhase();PublishedPhase();
    assert(aimp::state.view.appliedRevision==1);
    Setup();assert(Supply());ArmFactory();phaseAfterFactoryCallback=true;assert(Invoke()==OriginalResult);
    assert(!submitted&&!aimp::state.view.failed);PublishedPhase();assert(!aimp::state.view.appliedRevision);
    ControllerPhase();PublishedPhase();
    assert(aimp::state.view.appliedRevision==1);
}
void GenuineSourceAndImmutableLease(){
    Setup();auto source=Source();auto activity=Activity();auto drive=Drive();
    assert(!aimp::AlienLifecycleNativeSupplyBirth(12,1,source,activity,1,drive,clockMs));
    assert(!aimp::AlienLifecycleNativeSupplyBirth(11,2,source,activity,1,drive,clockMs));
    assert(!aimp::AlienLifecycleNativeSupplyBirth(11,1,source,activity,1,{},clockMs));
    drive.ordinary=false;drive.displacement=drive.simulationSeconds=0;
    assert(!aimp::AlienLifecycleNativeSupplyBirth(11,1,source,activity,1,drive,clockMs));
    drive=Drive();source.physics[1]+=.11f;assert(!aimp::AlienLifecycleNativeSupplyBirth(11,1,source,activity,1,drive,clockMs));
    source=Source();source.epoch.hostNonce++;assert(!aimp::AlienLifecycleNativeSupplyBirth(11,1,source,activity,1,drive,clockMs));
    assert(!Supply(clockMs-251));assert(Supply(clockMs-100));
    drive.sequence++;clockMs+=50;
    assert(!aimp::AlienLifecycleNativeSupplyBirth(11,1,Source(),Activity(),1,drive,clockMs));
    drive=Drive();assert(aimp::AlienLifecycleNativeSupplyBirth(11,1,Source(),Activity(),1,drive,clockMs));
    assert(aimp::state.birth.drive.sequence==drive.sequence&&aimp::state.birth.receivedAt==9900);
    source=Source();source.root[0]+=.01f;source.physics[0]=source.root[0];
    assert(!aimp::AlienLifecycleNativeSupplyBirth(11,1,source,Activity(),1,drive,clockMs));
    assert(aimp::state.birth.receivedAt==9900);
}
void PassThroughAndRefusal(){
    for(unsigned scenario=0;scenario<4;++scenario){
        Setup();assert(Supply());ArmFactory();
        switch(scenario){
        case 0:W(request,0x28,0x1234);break; // unrelated authored request
        case 1:aimp::state.view.authority=aimp::state.view.self;break;
        case 2:++generation;break;
        case 3:W(request,0,22);break; // foreign id while native logical D4 is21
        }
        unsigned char before[sizeof(request)];std::memcpy(before,request,sizeof(before));
        assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted&&seenPointer==P(request));
        assert(!std::memcmp(before,request,sizeof(before))&&!std::memcmp(before,seenRequest,sizeof(before)));
        assert(!aimp::state.view.birthClaimed);
        assert(!aimp::state.spawnActor.body);
    }
}
void RefusedSourceStillOwnsNativeCreation(){
    for(unsigned scenario=0;scenario<4;++scenario){
        Setup();if(scenario!=1)assert(Supply());ArmFactory();
        if(scenario==0)clockMs+=251; // placement lease expires before native resources complete
        if(scenario==2){W(request,0xC,P(pathAllocations[3]));request[0x10]=1;} // unsupported external handle
        if(scenario==3)aimp::AlienLifecycleNativeReset();
        unsigned char before[sizeof(request)];std::memcpy(before,request,sizeof(before));
        assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted&&seenPointer==P(request));
        assert(!std::memcmp(before,request,sizeof(before))&&!std::memcmp(before,seenRequest,sizeof(before)));
        assert(aimp::state.spawnActor.body==P(body)&&aimp::state.spawnActor.id==21);
        assert(aimp::state.view.creationReturned&&aimp::state.view.creationGraph==P(privateGraphAllocation));
        assert(!aimp::state.view.birthClaimed&&!aimp::state.view.birthSubmitted&&!aimp::state.view.appliedRevision);
        PublishNativeCache();PublishedPhase();
        assert(aimp::state.binding.actor.body==P(body)&&aimp::state.binding.incarnation==1);
        assert(aimp::state.view.pending&&!aimp::state.view.appliedRevision&&!aimp::state.view.failed);
        aimp::AlienLifecycleNativeReset();
        assert(aimp::state.view.cleaning&&aimp::state.binding.actor.body==P(body)&&!aimp::AlienLifecycleNativeQuiescent());
    }
}
void ExactCallbackAndLifetime(){
    for(unsigned scenario=0;scenario<5;++scenario){
        Setup();assert(Supply());ArmFactory();
        omitCallback=scenario==0;wrongCallback=scenario==1;badProfile=scenario==2;
        captureValid=scenario!=3;submitWorks=scenario!=4;
        assert(Invoke()==OriginalResult&&originalCalls==1);
        if(scenario==4){assert(!submitted&&!aimp::state.view.birthFailed);ControllerPhase();}
        if(scenario==3){
            // The original Character receipt is valid even when a later
            // controller prerequisite is unavailable. It is pending, never
            // an application ACK, until the unchanged transaction deadline.
            assert(aimp::state.view.creationReturned&&!aimp::state.view.creationPhysicalReady);
            assert(!aimp::state.view.birthFailed&&!aimp::state.view.birthSubmitted);
            PublishNativeCache();clockMs+=aimp::TransactionMs;PublishedPhase();
            assert(aimp::state.view.failed&&!aimp::state.view.appliedRevision);
        }else assert(aimp::state.view.birthFailed&&!aimp::state.view.birthSubmitted);
        assert(submitted==(scenario==4?1u:0u));
    }
    for(mutation=1;mutation<=6;){
        const auto selected=mutation;Setup();mutation=selected;assert(Supply());ArmFactory();
        assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted&&!aimp::state.view.birthSubmitted);
        if(selected==1){
            assert(aimp::state.view.creationReturned&&!aimp::state.view.creationPhysicalReady&&!aimp::state.view.birthFailed);
        }else if(selected!=4&&selected!=6)assert(aimp::state.view.birthFailed);
        mutation=selected+1;
    }
    Setup();assert(Supply());ArmFactory();
    // A callback without the original outer permit can never become a receipt.
    aimp::AlienLifecycleNativeFactoryReturned(P(characterManager),P(record),P(request),P(body));
    assert(!aimp::state.view.birthReturned&&!submitted);
}
void RevocationInsideNativeFactory(){
    for(unsigned scenario=6;scenario<=8;++scenario){
        Setup();assert(Supply());ArmFactory();mutation=scenario;mutationBeforeCallback=true;
        assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted);
        assert(aimp::state.spawnActor.body==P(body)&&aimp::state.spawnActor.id==21);
        assert(aimp::state.view.creationReturned&&aimp::state.view.creationId==21);
        assert(!aimp::state.view.birthSubmitted&&!aimp::state.view.appliedRevision);
        PublishNativeCache();PublishedPhase();
        assert(!aimp::state.view.failed&&aimp::state.binding.actor.body==P(body)&&aimp::state.binding.incarnation==1);
        assert(aimp::state.view.pending&&!aimp::state.view.appliedRevision);
        if(scenario==6)assert(aimp::state.view.cleaning&&!aimp::state.view.admitted);
        if(scenario==8)assert(aimp::state.view.incarnation==2); // never adopt old body as the new incarnation
    }
    for(unsigned changed=1;changed<=5;++changed){
        Setup();assert(Supply());ArmFactory();mutation=changed;mutationBeforeCallback=true;
        assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted);
        assert(!aimp::state.spawnActor.body&&!aimp::state.view.appliedRevision);
    }
}
void* __fastcall UnusedAssign(void*,void*,const void*){assert(false);return nullptr;}
void* __fastcall UnusedCallback(void*,void*,unsigned*,const unsigned*,unsigned,unsigned,const void*){assert(false);return nullptr;}
void PublishedPhase(){
    aimp::AlienLifecycleNativeTriggerPhase(manager,0,aimp::image,
        reinterpret_cast<aimp::AuthoredAssignFn>(&UnusedAssign),reinterpret_cast<aimp::AuthoredAssignFn>(&UnusedAssign),
        reinterpret_cast<aimp::AuthoredCallbackFn>(&UnusedCallback));
}
void PublishNativeCache(){
    W(pathEntities[5],0xE4,P(body));W(pathEntities[5],0xE8,21);
    W(pathEntities[5],4,2);W(pathEntities[5],0xF0,4);
}
void FactoryReturnBeforeRevocation(){
    for(unsigned scenario=0;scenario<3;++scenario){
        Setup();assert(Supply());ArmFactory();assert(Invoke()==OriginalResult);
        assert(!aimp::state.binding.actor.body); // original factory preceded logical-cache adoption
        if(scenario==0)aimp::AlienLifecycleNativeReset();
        else assert(aimp::AlienLifecycleNativeSubmit(11,aimp::state.view.epoch,scenario==1?1:2,2,scenario==2));
        PublishNativeCache();PublishedPhase();
        const auto view=aimp::AlienLifecycleNativeRead();
        assert(aimp::state.binding.actor.body==P(body)&&aimp::state.binding.incarnation==1);
        assert(view.pending&&!view.appliedRevision&&!aimp::AlienLifecycleNativeQuiescent());
        if(scenario==0)assert(view.cleaning&&!view.admitted);
        // No synthetic native stop/despawn receipt is supplied here. The next
        // real trigger phase must drain this retained, exact old incarnation.
    }
    Setup();assert(Supply());ArmFactory();assert(Invoke()==OriginalResult);ControllerPhase();PublishNativeCache();PublishedPhase();
    assert(!aimp::state.view.pending&&aimp::state.view.appliedRevision==1&&aimp::state.view.registered);
    Setup();assert(Supply());ArmFactory();assert(Invoke()==OriginalResult);
    capturedActor.physical=P(physicalOther);PublishNativeCache();PublishedPhase();
    // An unavailable exact owner capture is a pending native publication,
    // not a proven replacement. It never authorizes adoption or renews the
    // fixed lifecycle deadline.
    assert(!aimp::state.view.failed&&aimp::state.view.pending&&!aimp::state.binding.actor.body&&!aimp::state.view.appliedRevision);
    clockMs+=aimp::TransactionMs;PublishedPhase();
    assert(aimp::state.view.failed&&!std::strcmp(aimp::state.view.reason,"alien_native_lifecycle_timeout_restart_required"));
    assert(!aimp::state.view.appliedRevision&&!aimp::state.binding.actor.body);
    // Separately model a successful exact native capture of a changed
    // physical identity. SameActor must reject this real replacement against
    // the factory receipt immediately, rather than adopting the new object.
    Setup();assert(Supply());ArmFactory();assert(Invoke()==OriginalResult);
    validPhysicalReplacement=true;capturedActor.physical=P(physicalOther);PublishNativeCache();PublishedPhase();
    assert(aimp::state.view.failed&&!aimp::state.view.appliedRevision&&!aimp::state.binding.actor.body);
}
void DelayedNativePhysics(){
    using namespace aimp;
    for(unsigned phase=0;phase<2;++phase){
        Setup();assert(Supply());ArmFactory();physicsAvailable=false;
        assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted&&!phaseCalls);
        assert(state.view.creationReturned&&!state.view.creationPhysicalReady&&!state.view.birthFailed);
        assert(state.factoryActor.body==P(body)&&state.factoryActor.entry==image+0x1307A48&&!state.factoryActor.physical);
        assert(!state.spawnActor.body&&!state.view.birthReturned&&!state.view.birthSubmitted&&!state.view.appliedRevision);
        const auto receipt=state.birth.receivedAt;const auto factoryAt=state.birth.factoryAt;const auto startedAt=state.startedAt;
        PublishNativeCache();clockMs+=50;PublishedPhase();
        assert(!state.view.failed&&!state.view.birthFailed&&state.view.pending&&!submitted&&!state.binding.actor.body);
        assert(state.birth.receivedAt==receipt&&state.birth.factoryAt==factoryAt&&state.startedAt==startedAt);
        // Native4008C0 ->3FEEE0 ->3FDEC0 publishes the physical wrapper.
        // Both admitted continuation phases use the same immutable receipt.
        physicsAvailable=true;AlienLifecycleNativeBirthActorPhase(P(body));
        assert(!submitted&&!state.view.creationPhysicalReady); // wrapper exists before initialized A8
        fixtureImage[0x1307A48+0xA8]=1;clockMs+=25;
        if(phase==0)AlienLifecycleNativeBirthActorPhase(P(body));else PublishedPhase();
        assert(state.view.creationPhysicalReady&&state.view.birthReturned&&!state.view.birthSubmitted&&!submitted&&!state.view.appliedRevision);
        ControllerPhase();assert(state.view.birthSubmitted&&submitted==1);
        assert(submittedBirth.receivedAt==receipt&&submittedBirth.factoryAt==factoryAt);
        assert(!std::memcmp(submittedBirth.factoryRoot,Source().root,12)&&!std::memcmp(submittedBirth.factoryPhysics,Source().physics,12));
        PublishedPhase();assert(state.view.appliedRevision==1&&!state.view.pending);
        AlienLifecycleNativeBirthActorPhase(P(body));assert(submitted==1&&originalCalls==1);
    }
    Setup();assert(Supply());ArmFactory();physicsAvailable=false;assert(Invoke()==OriginalResult);
    clockMs+=251;physicsAvailable=true;fixtureImage[0x1307A48+0xA8]=1;AlienLifecycleNativeBirthActorPhase(P(body));
    assert(state.view.creationPhysicalReady&&state.spawnActor.body==P(body));
    assert(state.view.birthFailed&&!state.view.birthSubmitted&&!state.view.appliedRevision&&!submitted);
    assert(state.birth.receivedAt==10000&&state.birth.factoryAt==10000); // readiness is not a new lease
    // Source admission may fail independently of a genuine original body.
    // The latter remains retained until native physics permits exact cleanup.
    Setup();assert(Supply());ArmFactory();clockMs+=251;physicsAvailable=false;
    assert(Invoke()==OriginalResult&&state.view.creationReturned&&state.view.birthFailed&&!submitted);
    PublishNativeCache();PublishedPhase();
    assert(state.view.pending&&!state.view.failed&&!state.binding.actor.body&&!state.view.appliedRevision);
    AlienLifecycleNativeReset();physicsAvailable=true;fixtureImage[0x1307A48+0xA8]=1;PublishedPhase();
    assert(state.view.creationPhysicalReady&&state.binding.actor.body==P(body)&&state.binding.incarnation==1);
    assert(state.view.cleaning&&state.view.pending&&!state.view.birthSubmitted&&!state.view.appliedRevision&&!submitted);
    // Missing physical publication cannot keep extending the admission clock.
    Setup();assert(Supply());ArmFactory();physicsAvailable=false;assert(Invoke()==OriginalResult);PublishNativeCache();
    const auto startedAt=state.startedAt;clockMs=startedAt+TransactionMs-1;PublishedPhase();
    assert(!state.view.failed&&!state.view.appliedRevision&&!submitted&&state.startedAt==startedAt);
    ++clockMs;PublishedPhase();
    assert(state.view.failed&&!std::strcmp(state.view.reason,"alien_native_lifecycle_timeout_restart_required"));
    assert(state.view.creationReturned&&!state.view.creationPhysicalReady&&!state.view.appliedRevision&&!submitted);
}
void DelayedFactoryReplacementRefused(){
    using namespace aimp;
    for(unsigned changed=0;changed<7;++changed){
        Setup();assert(Supply());ArmFactory();physicsAvailable=false;assert(Invoke()==OriginalResult);
        assert(state.view.creationReturned&&!state.view.creationPhysicalReady);
        switch(changed){
        case 0:W(body,0x50,22);break;
        case 1:W(fixtureImage,0x1307A48,0);W(fixtureImage,0x1307A48+0xB0,P(body));break;
        case 2:W(body,0x64,P(record)+0x34);break;
        case 3:W(world,8,P(characterManager)+4);break;
        case 4:++generation;break;
        case 5:W(fixtureImage,0x1307A48+0xB0,P(body));break; // ambiguous registry alias
        case 6:W(body,0x34D8,0);break;
        }
        physicsAvailable=true;fixtureImage[0x1307A48+0xA8]=1;AlienLifecycleNativeBirthActorPhase(P(body));
        assert(!state.view.creationPhysicalReady&&!state.spawnActor.body&&!state.view.birthSubmitted&&!submitted);
        assert(state.view.creationReturned&&!state.view.appliedRevision);
        if(changed!=4)assert(state.view.birthFailed);
    }
}
void FactoryWaitActionIsNotBirthOwnership(){
    using namespace aimp;
    Setup();assert(Supply());ArmFactory();W(action,0,image+0xEABA40);action[0x1A]=3;
    assert(Invoke()==OriginalResult&&originalCalls==1&&!submitted);
    assert(state.view.creationPhysicalReady&&state.view.birthReturned&&!state.view.birthFailed&&!state.view.birthSubmitted);
    PublishNativeCache();PublishedPhase();
    assert(state.view.pending&&!state.view.appliedRevision&&!state.view.birthFailed&&!submitted);
    ControllerPhase();assert(!submitted&&!state.view.birthFailed&&!state.view.appliedRevision);
    const auto factoryAt=state.birth.factoryAt;const auto receivedAt=state.birth.receivedAt;
    // Native idle transition is a new constructor receipt, not a test-only
    // pointer/type overwrite accepted as the old action incarnation.
    clockMs+=40;ObserveIdleConstructor(action,nullptr);AlienLifecycleNativeBirthActorPhase(P(body));
    assert(!submitted&&!state.view.birthSubmitted);ControllerPhase();
    assert(submitted==1&&state.view.birthSubmitted&&!state.view.birthFailed);
    assert(state.birth.factoryAt==factoryAt&&state.birth.receivedAt==receivedAt);
    PublishedPhase();assert(state.view.appliedRevision==1&&!state.view.pending);
    Setup();assert(Supply());ArmFactory();W(action,0,image+0xEABA40);action[0x1A]=3;
    assert(Invoke()==OriginalResult&&!submitted);clockMs+=251;AlienLifecycleNativeBirthActorPhase(P(body));
    assert(state.view.birthFailed&&!state.view.birthSubmitted&&!state.view.appliedRevision&&!submitted);
    Setup();assert(Supply());ArmFactory();W(action,0,image+0xEABA40);action[0x1A]=93;
    assert(Invoke()==OriginalResult&&!state.view.birthFailed&&!submitted);ControllerPhase();
    assert(state.view.birthFailed&&!state.view.birthSubmitted&&!submitted);
}
void ControllerBoundaryPinsFinalIncarnation(){
    using namespace aimp;
    Setup();assert(!AlienLifecycleNativeBirthControllerPending(capturedActor.entry));ControllerPhase();assert(!submitted);
    assert(Supply());ArmFactory();assert(Invoke()==OriginalResult&&!submitted);
    const auto receivedAt=state.birth.receivedAt,factoryAt=state.birth.factoryAt;
    PublishNativeCache();PublishedPhase();
    assert(!submitted&&!state.view.birthSubmitted&&!state.view.appliedRevision);
    alien_activity::Sample before;assert(CaptureActivity(capturedActor,clockMs,before)&&before.actionType==1);
    assert(AlienLifecycleNativeBirthControllerPending(capturedActor.entry));
    assert(!AlienLifecycleNativeBirthControllerPending(capturedActor.entry+0xB0));
    AlienLifecycleNativeBirthControllerPhase(capturedActor.entry+0xB0);assert(!submitted);
    clockMs+=10;ObserveActionConstructor(action,nullptr,77,nullptr,nullptr);
    AlienLifecycleNativeBirthActorPhase(P(body));PublishedPhase();
    assert(!submitted&&!state.view.birthSubmitted&&!state.view.appliedRevision);
    ControllerPhase();assert(submitted==1&&submittedActionType==77&&submittedActionRevision>before.actionRevision);
    assert(state.birth.receivedAt==receivedAt&&state.birth.factoryAt==factoryAt);
    assert(!AlienLifecycleNativeBirthControllerPending(capturedActor.entry));
    const auto pinned=submittedActionRevision;
    ObserveIdleConstructor(action,nullptr);AlienLifecycleNativeBirthActorPhase(P(body));ControllerPhase();
    assert(submitted==1&&submittedActionRevision==pinned); // no replacement-token renewal after submission
    Setup();assert(Supply());ArmFactory();assert(Invoke()==OriginalResult&&!submitted);
    AlienLifecycleNativeReset();assert(!AlienLifecycleNativeBirthControllerPending(capturedActor.entry));ControllerPhase();assert(!submitted);
}
// Execute the actual TriggerPhase -> Spawn -> native5389C0 call site. Only
// that external native boundary is redirected, inside this executable's own
// fixture image; no production code or game process is patched by this test.
void OuterReentry(unsigned stage){
    if(outerReentryStage!=stage)return;
    outerReentryStage=0;const auto prior=mutation;mutation=outerMutation;MutateActor();mutation=prior;
}
void* __fastcall OuterAssignHandle(void* destination,void*,const void* source){
    const uint32_t value=U(source,0);W(destination,0,value);
    if(!value){++handleReleases;OuterReentry(3);}return destination;
}
void* __fastcall OuterAssignTrigger(void* destination,void*,const void* source){
    const uint32_t value=U(source,0);W(destination,0,value);
    if(!value){++triggerReleases;OuterReentry(2);}return destination;
}
void* __fastcall OuterCreateTrigger(void* nativeManager,void*,unsigned* trigger,const unsigned* handle,
    unsigned event,unsigned extra,const void* data){
    assert(P(nativeManager)==P(manager)&&*handle==P(pathAllocations[5]));
    assert(event==0x4000000&&!extra&&!data);++triggerCreations;*trigger=0x1234;
    OuterReentry(1);return trigger;
}
unsigned __fastcall OuterNativeSpawn(void* subject,void*,void* handle,void* trigger){
    ++spawnBoundaryCalls;assert(P(subject)==P(pathEntities[5])+4&&U(handle,0)==P(pathAllocations[5])&&U(trigger,0)==0x1234);
    assert(aimp::state.spawnIssued&&aimp::state.spawnIncarnation==1);
    if(!spawnBoundaryAccepts)return 0;
    // Native90E30 publishes D4 before requesting creation. Resource readiness
    // completes synchronously here to exercise nested original-return state.
    W(pathEntities[5],0xD4,U(request,0));assert(Invoke()==OriginalResult);
    PublishNativeCache();return 1;
}
struct LocalSpawnBoundary {
    DWORD protection=0;unsigned char previous[5]{};unsigned char* entry=fixtureImage+0x5389C0;
    LocalSpawnBoundary(){
        static_assert(sizeof(uintptr_t)==4,"The native ABI fixture requires x86");
        std::memcpy(previous,entry,sizeof(previous));
        assert(VirtualProtect(entry,sizeof(previous),PAGE_EXECUTE_READWRITE,&protection));
        entry[0]=0xE9;const uint32_t relative=uint32_t(P(reinterpret_cast<const void*>(&OuterNativeSpawn))-P(entry+5));
        std::memcpy(entry+1,&relative,4);assert(FlushInstructionCache(GetCurrentProcess(),entry,sizeof(previous)));
    }
    ~LocalSpawnBoundary(){
        std::memcpy(entry,previous,sizeof(previous));assert(FlushInstructionCache(GetCurrentProcess(),entry,sizeof(previous)));
        DWORD ignored=0;assert(VirtualProtect(entry,sizeof(previous),protection,&ignored));
    }
};
void OuterSpawnPhase(){
    aimp::AlienLifecycleNativeTriggerPhase(manager,0,aimp::image,
        reinterpret_cast<aimp::AuthoredAssignFn>(&OuterAssignHandle),reinterpret_cast<aimp::AuthoredAssignFn>(&OuterAssignTrigger),
        reinterpret_cast<aimp::AuthoredCallbackFn>(&OuterCreateTrigger));
}
void OuterSpawnPreservesNestedState(){
    for(unsigned scenario=0;scenario<6;++scenario){
        Setup();assert(Supply());W(fixtureImage,0x134F7C4,2);
        assert(!aimp::state.spawnIssued&&!U(pathEntities[5],0xD4));
        if(scenario==1){outerReentryStage=2;outerMutation=6;} // trigger release revokes after completed factory
        if(scenario==2){outerReentryStage=3;outerMutation=6;} // handle release revokes after completed factory
        if(scenario==3){outerReentryStage=3;outerMutation=8;} // handle release supersedes the incarnation
        if(scenario==4){outerReentryStage=1;outerMutation=6;} // trigger creation revokes before native dispatch
        if(scenario==5){spawnBoundaryAccepts=false;outerReentryStage=3;outerMutation=8;}
        LocalSpawnBoundary boundary;OuterSpawnPhase();
        assert(triggerCreations==1&&triggerReleases==1&&handleReleases==1&&!outerReentryStage);
        assert(spawnBoundaryCalls==(scenario==4?0u:1u));
        assert(originalCalls==(scenario>=4?0u:1u));
        assert(!aimp::state.view.failed&&!aimp::state.view.appliedRevision);
        if(scenario==4){
            assert(aimp::state.reset&&aimp::state.view.cleaning&&!aimp::state.spawnIssued&&!aimp::state.view.creationReturned);
        }else if(scenario==5){
            assert(aimp::state.view.revision==2&&aimp::state.view.incarnation==2&&!aimp::state.view.creationReturned);
        }else{
            assert(aimp::state.view.creationReturned&&aimp::state.spawnActor.body==P(body)&&!submitted);
            if(scenario==3){assert(aimp::state.view.incarnation==2&&aimp::state.view.revision==2&&!aimp::state.view.birthSubmitted);}
            else assert(aimp::state.view.birthReturned&&!aimp::state.view.birthSubmitted);
            if(scenario==1||scenario==2)assert(aimp::state.reset&&aimp::state.view.cleaning&&!aimp::state.view.admitted);
            if(scenario==0)ControllerPhase();
            PublishedPhase();
            assert(aimp::state.binding.actor.body==P(body)&&aimp::state.binding.incarnation==1);
            assert(aimp::state.view.appliedRevision==(scenario==0?1u:0u));
        }
    }
}
}
void LifecycleIdentitySurvivesRetiredMotionRequest(){
    using namespace aimp;Setup();assert(Supply());ArmFactory();assert(Invoke()==OriginalResult);
    PublishNativeCache();ControllerPhase();PublishedPhase();
    assert(state.binding.actor.body==P(body));
    W(body,0x2CF0,5);W(body,0x2CD8,0); // native stop has removed the request, mode update is still pending
    AlienLifecycleCapture source,cleanup;
    assert(!Raw(source)); // no valid source activity/request receipt
    assert(Raw(cleanup,false)&&cleanup.present&&SameActor(cleanup.actor,state.binding.actor));
    W(pathEntities[5],0xE8,22);assert(Raw(cleanup,false)&&!cleanup.present&&cleanup.pending); // no replacement cleanup actor
}
DWORD LifecycleTestNow(){return clockMs;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return generation;}
bool NpcPositionScopeMatches(){return true;}
bool HookFunction(void*,void*,void**){return false;} // installation is not simulated
bool AuthoredAlienBusy(){return false;}
bool AlienReplicaNativeBusy(){return false;}
void AlienReplicaNativeReset(){}
bool AlienReplicaNativeCaptureDrive(const NpcPositionActor&,alien_drive::Sample& out,bool* failed){
    out={};if(failed)*failed=false;return false; // no source controller receipt is fabricated
}
bool AlienReplicaNativeCaptureDriveAtRoot(const NpcPositionActor& actor,alien_drive::Sample& out,bool* failed){
    return AlienReplicaNativeCaptureDrive(actor,out,failed);
}
bool AlienReplicaNativeSubmitBirth(const AlienReplicaOwnerBinding& b,const AlienReplicaBirth& birth){
    ++submitted;submittedBinding=b;submittedBirth=birth;
    assert(AlienLifecycleNativeActionRevision(b.actor,U(body,0x36C),submittedActionRevision));
    submittedActionType=action[0x1A];
    return submitWorks&&uint32_t(clockMs-birth.receivedAt)<=250;
}
bool AlienReplicaOwnerCaptureBody(uintptr_t nativeBody,NpcPositionActor& out){
    out={};if(!captureValid||!physicsAvailable||nativeBody!=capturedActor.body||
        (capturedActor.physical!=P(physical)&&!(validPhysicalReplacement&&capturedActor.physical==P(physicalOther)))||
        capturedActor.entry!=image+0x1307A48||capturedActor.id!=U(body,0x50)||capturedActor.generation!=generation||
        !npc_position_native::SamePath(capturedActor.path,authored_alien::Candidate().path))return false;
    out=capturedActor;return true;
}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){return AlienReplicaOwnerCaptureBody(P(body),out);}
void AlienReplicaOwnerActorPhase(uintptr_t nativeBody){assert(nativeBody==P(body));++phaseCalls;ownerBound=true;}
bool AlienReplicaOwnerMatches(const AlienReplicaOwnerBinding& b){return ownerValid&&ownerBound&&b.authority==11&&b.self==22&&
    b.epoch==npc_position::Epoch{33,44,1,2}&&b.incarnation==1&&SameActor(b.actor,capturedActor);}
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding& b,bool){return AlienReplicaOwnerMatches(b);}
bool AlienReplicaOwnerPrime(uint64_t,uint64_t,const npc_position::Epoch&,uint32_t,uint32_t){return true;}
bool AlienReplicaOwnerBootstrapPrime(uint64_t,uint32_t){return false;}
bool AlienReplicaOwnerBootstrapBind(uint64_t,const npc_position::Epoch&,uint32_t){return false;}
bool AlienReplicaOwnerBootstrapRelease(uint64_t,const npc_position::Epoch&,uint32_t){return false;}
bool AlienReplicaOwnerBootstrapCancel(uint64_t,uint32_t){return false;}
void AlienReplicaOwnerClear(){ownerBound=false;}
AlienReplicaOwnerSnapshot AlienReplicaOwnerRead(){AlienReplicaOwnerSnapshot s;s.available=ownerAvailable;
    s.registered=s.identityValid=s.requestsQuiet=ownerBound;return s;}
AlienReplicaLifecyclePermit::AlienReplicaLifecyclePermit(const AlienReplicaOwnerBinding&,uint64_t){}
AlienReplicaLifecyclePermit::~AlienReplicaLifecyclePermit(){}
bool AlienActivityDescriptorCapture(const NpcPositionActor&,AlienActivityDescriptor&){return false;}
void AlienActivityDescriptorObserved(uintptr_t,uintptr_t,const void*,uint32_t){}
void NpcNativeActionObserved(uintptr_t,uintptr_t,const void*,uint32_t){}
bool NpcPairedNativeOwned(const NpcPositionActor&,uint64_t){return false;}
void NpcPairedNativeRemove(const entity_path::Path&,uint64_t){}
void NpcPoseResetAlien(){}
void PlayerHidingKillNativeClear(bool){}
bool PlayerHidingKillNativeRetireReady(){return true;}
}
int main(){
    _set_error_mode(_OUT_TO_STDERR);
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    ShadowAndNativeReturn();GenuineSourceAndImmutableLease();PassThroughAndRefusal();RefusedSourceStillOwnsNativeCreation();
    ExactCallbackAndLifetime();RevocationInsideNativeFactory();FactoryReturnBeforeRevocation();
    DelayedNativePhysics();DelayedFactoryReplacementRefused();FactoryWaitActionIsNotBirthOwnership();
    ControllerBoundaryPinsFinalIncarnation();
    OuterSpawnPreservesNestedState();
    LifecycleIdentitySurvivesRetiredMotionRequest();
    DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(fixtureImage+0x134EF48));
    std::puts("alien_lifecycle_native: authentic optional graph request, birth placement, original creation receipt and revoked-lifetime cleanup PASS (native boundaries doubled)");
}
