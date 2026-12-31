// Prepared production-adapter boundary fixture. Native collection/packet
// operations are doubles; no retail visibility ray or health commit is proven.
#include "../src/game/full_player_explosion.cpp"
#include <cassert>
#include <cstdio>
namespace fixture {
alignas(16) unsigned char image[0x134EF48+sizeof(CRITICAL_SECTION)],bodies[3][0x1200],inventory[0x3D24],world[128],slots[8][0x34];
alignas(16) unsigned char vector[20],rows[96];
aimp::FullPlayerNativeContext context;aimp::FullPlayerRemoteSnapshot admitted;
uint32_t generation=7;bool known=false,revoked=false,initialized=false,expectBypass=false;
bool told=false;unsigned asked=0;unsigned packets=0,damage=0,appends=0;uint32_t packetCopy[15]{};
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,uint32_t value){std::memcpy(reinterpret_cast<void*>(p),&value,4);}
const float* __fastcall Origin(void* body,void*,float* out){std::memcpy(out,reinterpret_cast<void*>(P(body)+0x70),12);return out;}
uintptr_t __fastcall Append(void* output,void*,const uintptr_t* body){assert(P(output)==P(vector));++appends;
    const auto count=aimp::Word(P(vector)+12);assert(count<8);const auto row=P(rows)+count*12;
    W(row,uint32_t(aimp::base+0xEF7228));W(row+4,uint32_t(*body));W(row+8,aimp::Word(*body+0x50));W(P(vector)+12,count+1);return row;}
void __fastcall Packet(void*,void*,const void* packet,unsigned flags){assert(!flags);++packets;std::memcpy(packetCopy,packet,60);
    const auto* d=aimp::dispatch;assert(d);
    assert(aimp::FullPlayerExplosionUnattributedDamage(d->victim+0x320,context.local)==expectBypass);
    assert(!aimp::FullPlayerExplosionUnattributedDamage(P(bodies[2])+0x320,context.local));}
void __fastcall Damage(void* slot,void*,uintptr_t victim,float){++damage;uint32_t words[15]{};
    words[0]=aimp::Word(context.local+0x54);words[1]=aimp::Word(context.local+0x58);
    words[2]=aimp::Word(victim+0x54);words[3]=aimp::Word(victim+0x58);
    words[4]=aimp::Word(P(slot)+0x18);words[5]=aimp::Word(P(slot)+0x1C);
    aimp::DispatchPacket(nullptr,words,0,aimp::base+0x3A13EC);}
void Setup(bool playerSource){using namespace aimp;
    std::memset(bodies,0,sizeof(bodies));std::memset(slots,0,sizeof(slots));std::memset(vector,0,sizeof(vector));std::memset(rows,0,sizeof(rows));
    base=P(image);installed=true;stats={};stats.installed=true;polling=false;collecting=nullptr;dispatch=nullptr;packetDispatch=false;
    for(auto& l:leases)l={};generation=7;known=playerSource;revoked=expectBypass=false;packets=damage=appends=0;
    if(!initialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));initialized=true;}
    W(base+0x134EF40,uint32_t(P(image)));W(base+0x134EF3C,uint32_t(P(image)+16));W(base+0x12F0C88,uint32_t(P(world)));W(base+0x12F0C84,uint32_t(P(slots)));
    context={base,P(bodies[0]),P(bodies[1]),P(inventory),7,91,92};
    for(unsigned i=0;i<3;++i){W(P(bodies[i]),uint32_t(base+0xEF5D80));W(P(bodies[i])+0x50,91+i);W(P(bodies[i])+0x54,100+i);W(P(bodies[i])+0x58,200+i);W(P(bodies[i])+0x33C,100);}
    W(base+0xEF5D80+0x48,uint32_t(reinterpret_cast<uintptr_t>(&fixture::Origin)));W(P(vector)+8,uint32_t(P(rows)));
    admitted={};admitted.active=admitted.bound=admitted.baseline=true;admitted.verified=1;admitted.peerId=11;admitted.epoch=22;admitted.generation=7;
    append=reinterpret_cast<aimp::Append>(&fixture::Append);originalDamage=reinterpret_cast<aimp::Damage>(&fixture::Damage);originalPacket=reinterpret_cast<aimp::Packet>(&fixture::Packet);
    auto& l=leases[0];assert(Pin(l,P(slots[0]),300,400,3));W(l.slot,1);W(l.slot+0x10,1);W(l.slot+0x18,300);W(l.slot+0x1C,400);W(l.slot+0x2C,3);l.busy=false;
}
void EnvironmentAndRetirement(){Setup(false);auto& l=aimp::leases[0];aimp::collecting=&l;
    aimp::AppendCandidate(vector,0,0,0,10);assert(appends==1&&aimp::stats.collected==1);
    aimp::AppendCandidate(vector,0,0,0,10);assert(appends==1);aimp::collecting=nullptr;
    expectBypass=true;aimp::Outcome(slots[0],nullptr,context.body,0);assert(packets==1&&packetCopy[0]==100&&packetCopy[1]==200&&!aimp::stats.attributed); // the victim itself, as retail names its one player
    expectBypass=false;aimp::Outcome(slots[0],nullptr,P(bodies[2]),0);assert(packets==2&&packetCopy[0]==101&&packetCopy[1]==201);packets=1;
    assert(!aimp::FullPlayerExplosionUnattributedDamage(context.body+0x320,context.local));
    aimp::FullPlayerExplosionClear();aimp::Outcome(slots[0],nullptr,context.body,0);assert(packets==1&&!aimp::FullPlayerExplosionRetireReady());
    W(P(slots[0]),0);W(P(slots[0])+0x10,0);assert(aimp::FullPlayerExplosionRetireReady()&&aimp::stats.retired==1);
}
void FriendsWord(){Setup(true);told=false;asked=0;   // the friend's screen told already that its fire struck this NPC: the copy's fire leaves it alone, once
    aimp::Outcome(slots[0],nullptr,P(bodies[2]),1);assert(packets==1&&asked==1);
    told=true;aimp::Outcome(slots[0],nullptr,P(bodies[2]),1);assert(packets==1&&asked==2);
    aimp::Outcome(slots[0],nullptr,context.body,1);assert(packets==2&&asked==3);told=false;}
void AttributionAndNoPvp(){Setup(true);aimp::Outcome(slots[0],nullptr,context.local,1);assert(!damage&&aimp::stats.excluded==1);
    aimp::Outcome(slots[0],nullptr,context.body,1);assert(packets==1&&packetCopy[0]==100&&packetCopy[1]==200);
    aimp::Outcome(slots[0],nullptr,P(bodies[2]),1);assert(packets==2&&packetCopy[0]==100&&packetCopy[1]==200);
    W(context.body+0x50,900);aimp::Outcome(slots[0],nullptr,context.body,1);assert(packets==2);W(context.body+0x50,91);
    W(P(slots[0])+0x1C,401);aimp::Outcome(slots[0],nullptr,context.body,1);assert(packets==2&&aimp::stats.failed); // Never falls back to original local attribution.
    Setup(true);revoked=true;aimp::Lease other;assert(!aimp::Pin(other,P(slots[1]),300,400,3));
    // A query slow to retire (load hitch) stops attributing and keeps waiting
    // for its slot; it is not a session fault. A changed slot still faults.
    Setup(false);aimp::leases[0].started=GetTickCount()-5001;aimp::Sweep();
    assert(!aimp::stats.failed&&aimp::leases[0].closing&&!aimp::FullPlayerExplosionRetireReady());
    W(P(slots[0]),0);W(P(slots[0])+0x10,0);assert(aimp::FullPlayerExplosionRetireReady()&&!aimp::stats.failed&&aimp::stats.retired==1);
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=fixture::context;return out.generation==fixture::generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::admitted;}
bool FullPlayerThrownSourcePair(uint32_t,uint32_t,FullPlayerNativeContext& out,uintptr_t& source){out=fixture::context;source=fixture::revoked?0:out.body;return fixture::known;}
uint32_t FullPlayerThrownSerial(uint32_t,uint32_t,bool& remote){remote=false;return 0;}
void OwnActsWentOff(uint32_t,uint32_t,const float*){assert(false);}
bool OwnActsBlastPlace(uint32_t,uint32_t,float*){assert(false);return false;}
bool HookFunction(void*,void*,void**){return false;}
bool NativeEventRelayCopyBlastStrikes(uint32_t leaf,uint32_t parent,uint32_t ammo){assert(leaf&&parent&&ammo==3);++fixture::asked;return !fixture::told||leaf==100;}
void LogWrite(const char*,const char*,...){}
}
int main(){fixture::EnvironmentAndRetirement();fixture::AttributionAndNoPvp();fixture::FriendsWord();std::puts("full_player_explosion adapter fixture PASS");}
