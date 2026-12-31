// Production cleanup with a native reference-assignment double. This proves
// adapter ordering/identity checks, not the retail destructor or authored tool.
#include "../src/game/tool_native.cpp"
namespace aimp {bool AccessNativeSwitchGate(void*,void*,void*,bool){return false;}}
#include <cassert>
#include <cstdio>
namespace aimp {void LogWrite(const char*,const char*,...){}}

namespace {
alignas(16) unsigned char image[0x1350000]{},manager[16]{},pool[16]{},world[16]{};
uint32_t generation=7;unsigned releases=0;bool criticalReady=false;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t value){std::memcpy(reinterpret_cast<void*>(at),&value,4);}
void* __fastcall ReleaseDouble(void* target,void*,const void* source){
    const auto* section=reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48);
    assert(P(section->OwningThread)==GetCurrentThreadId()&&section->RecursionCount>0);
    assert(!*static_cast<const uint32_t*>(source));
    // Even a destructor callback cannot report idle before its native return.
    assert(!aimp::ToolNativeRetireReady());
    *static_cast<uint32_t*>(target)=0;++releases;return target;
}
void Setup(){
    aimp::base=P(image);aimp::installed=true;generation=7;releases=0;
    if(!criticalReady){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));criticalReady=true;}
    W(aimp::base+0x134EF40,uint32_t(P(manager)));W(aimp::base+0x134EF3C,uint32_t(P(pool)));
    W(aimp::base+0x12F0C88,uint32_t(P(world)));
    aimp::state={};aimp::state.installed=aimp::state.armed=aimp::state.open=true;aimp::state.generation=generation;
    aimp::state.reason="ready";aimp::player={};aimp::player.manager=uint32_t(P(manager));
    aimp::player.pool=uint32_t(P(pool));aimp::player.world=uint32_t(P(world));
    for(auto& source:aimp::sources)source={};aimp::revoked.store(false);
    aimp::assignTrigger=reinterpret_cast<aimp::Assign>(&ReleaseDouble);
}
void Retained(){aimp::sources[0].win=true;aimp::sources[0].message=0x1234;}
void Phase(){aimp::ToolNativePhase(aimp::base,manager,0);}
void IdleAndPhaseDrain(){using namespace aimp;
    Setup();ToolNativeClear();auto s=ToolNativeRead();
    assert(!s.armed&&!s.open&&!s.retiring&&!s.failed&&!strcmp(s.reason,"idle")&&ToolNativeRetireReady());
    ToolNativeClear();Phase();assert(!releases&&!strcmp(ToolNativeRead().reason,"idle"));
    Setup();Retained();ToolNativeClear();s=ToolNativeRead();
    assert(!s.armed&&!s.open&&s.retiring&&!strcmp(s.reason,"retiring")&&!ToolNativeRetireReady()&&!releases);
    ToolNativeClear();assert(!releases&&!ToolNativeRetireReady()); // Clear never runs the destructor.
    Phase();s=ToolNativeRead();assert(releases==1&&!s.retiring&&!s.failed&&!strcmp(s.reason,"idle")&&ToolNativeRetireReady());
    Phase();ToolNativeClear();assert(releases==1&&ToolNativeRetireReady());
}
void ReplacementQuarantine(){using namespace aimp;
    for(unsigned changed=0;changed<3;++changed){
        Setup();Retained();ToolNativeClear();
        if(changed==0)++generation;else if(changed==1)W(base+0x134EF3C,uint32_t(P(pool)+4));else W(base+0x12F0C88,uint32_t(P(world)+4));
        Phase();const auto s=ToolNativeRead();
        // Never given back through the new pool, only forgotten: kept, it held the host's session open for good.
        assert(!s.failed&&!s.retiring&&!releases&&ToolNativeRetireReady());ToolNativeClear();Phase();assert(ToolNativeRetireReady()&&!releases);
    }
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return generation;}
bool NpcPositionScopeMatches(){return true;}
bool DoorPathRead(const entity_path::Path&,DoorPathSnapshot&){return false;}
bool FullPlayerCopyContext(FullPlayerNativeContext&,bool){return false;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return {};}
bool FullPlayerCopyPresentedInput(uintptr_t,full_player_input::Frame&){return false;}
bool FullPlayerBootstrapInputHeld(uintptr_t){return false;}
bool HookFunction(void*,void*,void**){return false;}
}
int main(){IdleAndPhaseDrain();ReplacementQuarantine();
    std::puts("tool native cleanup: idle labels, phase-owned reference drain and replacement quarantine PASS (native boundary double)");}
