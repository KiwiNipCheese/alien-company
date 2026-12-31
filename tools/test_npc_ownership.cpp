// The production hold (src/game/npc_ownership.cpp) over a fixture body: what one AI phase of an address does whose memory the engine has given to
// a new character. The engine schedules the behaviour tree right after this hook if spec+1F is set.
#include "../src/game/npc_ownership.cpp"
#include <cassert>
#include <cstdlib>
namespace {
uint32_t generation=2;bool cutscene=false;
struct Body {unsigned char character[0x5000]{},spec[0x40]{},component[0x200]{};};
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,unsigned at,uint32_t v){std::memcpy(static_cast<unsigned char*>(p)+at,&v,4);}
void Birth(Body& b,unsigned char* spec,uint32_t id,uint32_t kind,uint32_t parent){
    std::memset(b.character,0,sizeof(b.character));std::memset(spec,0,0x40);
    W(b.character,0,uint32_t(P(GetModuleHandleW(nullptr))+0xEF5D80));W(b.character,0x50,id);W(b.character,0x54,0xB360341C);W(b.character,0x58,parent);
    W(b.character,0x64,uint32_t(P(spec)));W(b.character,0x33C,6400);W(spec,4,kind);spec[0x1F]=1;b.character[0x2FA]=1;W(b.component,0xF8,1);}
// One AI phase; true when the engine would run the behaviour tree afterwards.
bool Phase(Body& b,const unsigned char* spec){aimp::NpcOwnershipAiPhase(P(b.component),P(b.character));return spec[0x1F]!=0;}
}
namespace aimp {
Config& Config::Get(){static Config config;return config;}
void LogWrite(const char*,const char*,...){}
uint32_t CharacterSpawnGeneration(){return generation;}
bool NpcReplicaBootstrapClient(){return true;}
NpcReplicaBootstrapSnapshot NpcReplicaBootstrapRead(){return {};}
NpcReplicaGateSnapshot NpcReplicaGateRead(uintptr_t){return {};}
bool NpcCutsceneActor(uintptr_t){return cutscene;}
namespace twin {int NpcOwnershipCensusSeconds(){return 0;}}
bool ReadWatchArm(uintptr_t,unsigned,const char*,volatile long*){return false;}
void ReadWatchDisarm(){}
bool ReadWatchActive(){return false;}
size_t ReadWatchSites(ReadWatchSite*,size_t,ReadWatchSummary*){return 0;}
}
int main(){
    using namespace aimp;Config::Get().npcPassiveReplicas=true;
    static Body a,b,c;static unsigned char spec[4][0x40];
    // Two scene people, held; their memory then belongs to two new Joes, in the same frame. No tree frame for either.
    Birth(a,spec[0],9,6,1);Birth(b,spec[1],10,6,2);assert(!Phase(a,spec[0])&&!Phase(b,spec[1])&&holds==2);
    Birth(a,spec[2],26,2,0xDE5526BB);Birth(b,spec[3],27,2,0x8C32ECA4);
    assert(!Phase(a,spec[2])&&!Phase(b,spec[3]));assert(holds==4&&forgets==2&&reused==2);
    assert(NpcOwnershipHeld(P(a.character))&&NpcOwnershipBodyRead(P(a.character)).flag==0);
    assert(!Phase(a,spec[2])&&holds==4);                                   // and it stays so
    // One frame later, with a phase of others in between: the same.
    Birth(c,spec[0],30,2,3);assert(!Phase(c,spec[0]));for(int i=0;i<3;++i)assert(!Phase(a,spec[2]));
    Birth(c,spec[1],31,3,4);assert(!Phase(c,spec[1])&&reused==3);
    // The new one is a player, or a character of a scene that its own script drives: forgotten, nothing written.
    Birth(c,spec[0],32,2,5);spec[0][0x1C]=1;assert(Phase(c,spec[0])&&!NpcOwnershipHeld(P(c.character)));
    Birth(b,spec[1],33,3,6);cutscene=true;assert(Phase(b,spec[1])&&!NpcOwnershipHeld(P(b.character)));cutscene=false;
    // Another world: an address of the last one is held anew at once.
    ++generation;Birth(a,spec[2],40,2,7);assert(!Phase(a,spec[2])&&NpcOwnershipHeld(P(a.character)));
    // The switch off: restored in its own phase.
    Config::Get().npcPassiveReplicas=false;Sleep(150);assert(Phase(a,spec[2])&&!NpcOwnershipHeld(P(a.character)));
    std::puts("npc_ownership: a body in reused memory is held in its first AI phase PASS");return 0;
}
