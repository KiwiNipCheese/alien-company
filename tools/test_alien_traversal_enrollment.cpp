// Genuine production post-producer/terminal journal code with native memory
// and callback doubles. No game process or installed hook is used.
#include <windows.h>
DWORD TraversalTestNow();
#define GetTickCount TraversalTestNow
#include "../src/game/alien_traversal_native.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
namespace {
uint32_t testNow=1000,generation=7;bool ownerHeld=false,insideTerminalRejected=false;
unsigned nativeTerminals=0;
unsigned char body[0x3000]{},entry[16]{},node[16]{},context[64]{},control[0xC0]{};
aimp::NpcPositionActor actor;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,unsigned offset,uint32_t v){memcpy(reinterpret_cast<void*>(p+offset),&v,4);}
void __fastcall Terminal(void* request,void*,uintptr_t nativeBody,uint32_t oldState,uint32_t newState){
    assert(nativeBody==actor.body&&oldState==1&&newState==3);++nativeTerminals;
    // The journal cannot be enrolled while the actual native terminal callback
    // is in flight, even if someone observes a temporarily quiet request list.
    insideTerminalRejected=!aimp::AlienTraversalNativeEnrollSource(actor);
    W(P(request),12,newState);
}
void Setup(){
    using namespace aimp;source={};for(auto& s:history)s={};historyOverflow=false;nextRevision=nextSequence=0;
    installed=true;image=0x400000;testNow=1000;generation=7;ownerHeld=false;nativeTerminals=0;insideTerminalRejected=false;
    memset(body,0,sizeof(body));memset(control,0,sizeof(control));memset(context,0,sizeof(context));
    actor={};actor.body=P(body);actor.entry=P(entry);actor.id=42;actor.generation=generation;
    actor.path.count=6;actor.path.ids={0x4AF05BFE,0x7560F209,0x6B437243,0x0E1D6202,0xDD350CAA,0xB360341C};
    W(actor.body,0x50,actor.id);W(actor.entry,0,uint32_t(actor.body));
    W(P(node),0,uint32_t(image+0xDBC8E0));W(P(node),8,3); // Verified front producer.
    const auto req=P(control)+12;W(P(control),0,uint32_t(image+0xEC23C0));W(P(control),4,1);
    W(req,0,uint32_t(image+0xEB1A70));W(req,12,1);W(req,16,1);W(req,20,uint32_t(actor.body+0x2CD0));W(req,0x78,4);
    W(P(context),0x2C,uint32_t(req));W(P(context),0x30,uint32_t(P(control)));
    originalState=reinterpret_cast<StateChange>(&Terminal);
}
void CaptureThenEnroll(){
    using namespace aimp;Setup();Observe(P(node),actor.body,P(context),0);
    alien_traversal::Event first;assert(AlienTraversalNativeCapture(actor,first)&&first.beganMs==1000&&first.sourceMs==1000);
    testNow=1300;Observe(P(node),actor.body,P(context),0);
    alien_traversal::Event heartbeat;assert(AlienTraversalNativeCapture(actor,heartbeat));
    assert(heartbeat.beganMs==1000&&heartbeat.sourceMs==1300&&heartbeat.sequence>first.sequence);
    assert(!AlienTraversalNativeSourceIdle(actor)&&!AlienTraversalNativeEnrollSource(actor));
    assert(source.count==1&&source.current.beganMs==1000); // A late begin is never retimestamped.
    testNow=1400;State(reinterpret_cast<void*>(P(control)+12),nullptr,actor.body,1,3);
    assert(nativeTerminals==1&&insideTerminalRejected&&source.count==2);
    assert(source.current.phase==alien_traversal::Phase::Ended&&source.current.beganMs==1000);
    const auto sequence=nextSequence;assert(AlienTraversalNativeSourceIdle(actor)&&AlienTraversalNativeEnrollSource(actor));
    assert(!source.actor.body&&!source.count&&nextSequence==sequence&&nextRevision==first.revision);
    // Only a later actual producer creates a new native begin after enrollment.
    W(P(control)+12,12,1);testNow=2000;Observe(P(node),actor.body,P(context),0);
    alien_traversal::Event next;assert(AlienTraversalNativeCapture(actor,next)&&next.beganMs==2000&&next.revision>first.revision);
}
void RetainedFaults(){
    using namespace aimp;
    for(unsigned which=0;which<4;++which){
        Setup();Observe(P(node),actor.body,P(context),0);State(reinterpret_cast<void*>(P(control)+12),nullptr,actor.body,1,3);
        if(which==0)source.failed=true;if(which==1)source.lost=true;if(which==2)source.terminalInFlight=true;if(which==3)historyOverflow=true;
        const auto revision=source.current.revision;const auto sequence=source.current.sequence;
        assert(!AlienTraversalNativeSourceIdle(actor)&&!AlienTraversalNativeEnrollSource(actor));
        assert(source.count==2&&source.current.revision==revision&&source.current.sequence==sequence);
    }
    Setup();Observe(P(node),actor.body,P(context),0);State(reinterpret_cast<void*>(P(control)+12),nullptr,actor.body,1,3);
    auto foreign=actor;++foreign.id;assert(AlienTraversalNativeEnrollSource(foreign)&&source.count==2);
    history[0]=source;source={};assert(AlienTraversalNativeEnrollSource(actor)&&!history[0].actor.body);
    Setup();ownerHeld=true;Observe(P(node),actor.body,P(context),0);assert(!source.current.revision);
}
}
DWORD TraversalTestNow(){return testNow;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return generation;}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){out=actor;return true;}
bool AlienReplicaOwnerOwns(uintptr_t){return ownerHeld;}
bool HookFunction(void*,void*,void**){assert(false&&"No hook installation in journal fixture");return false;}
}
int main(){
    static_assert(sizeof(void*)==4,"Native pointer graph requires x86");
    CaptureThenEnroll();RetainedFaults();
    std::puts("Alien traversal enrollment: immutable live begin, real terminal callback, completed history and fault retention PASS (native doubles)");
}
