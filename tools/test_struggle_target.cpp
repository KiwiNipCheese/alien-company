#include "game/struggle_target.h"
#include <unordered_map>
#include <cstdio>
#define CHECK(x) do { if(!(x)){std::printf("FAIL line %d\n",__LINE__);return 1;} }while(0)
int main(){
 using namespace aimp;
 const uintptr_t base=0x400000,body=0x200000,player=0x210000,attacker=0x220000,manager=0x230000,action=0x240000;
 std::unordered_map<uintptr_t,uint32_t> m;
 auto r=[&](uintptr_t at,uint32_t* n){auto it=m.find(at);if(it==m.end())return false;*n=it->second;return true;};
 for(auto p:{body,player,attacker})m[p]=base+0xEF5D80;
 m[body+0x50]=10;m[player+0x50]=1;m[attacker+0x50]=8;
 m[body+0x7C8]=0x280000;m[player+0x7C8]=0x290000;m[body+0x33C]=1000;
 for(unsigned i=0;i<18;i++)m[base+0x1307A48+i*0xB0]=0;
 m[base+0x1307A48]=player;m[base+0x1307A48+0xB0]=body;
 m[body+0x54]=100;m[body+0x58]=200;m[base+0x12F0C88]=0x260000;m[0x260000]=manager;
 m[manager+0x68]=base+0xEF5100;m[manager+0x418]=1;
 m[manager+0x41C]=100;m[manager+0x420]=200;m[manager+0x424]=2;m[manager+0x320]=action+0x60;
 m[action+0x60]=base+0xEAE168;m[base+0xEAE180]=base+0x2600D0;
 m[action]=base+0xEAE1B8;m[action+4]=attacker;m[action+0x44]=body;
 m[action+0xBC]=0x01000000;m[action+0xC0]=2;m[action+0x138]=123;
 m[action+0xD8]=100;m[action+0xDC]=200;m[attacker+0x1154]=0x270000;m[0x2702C4]=12;
 StruggleTarget t;auto valid=[&](){return FindCloneStruggle(base,body,10,player,1,r,t);};
 CHECK(valid());CHECK(t.action==action && t.threshold==12 && t.counter==2);
 StruggleTarget first=t;CHECK(first.SameLifetime(t));m[action+0x138]=124;CHECK(valid());CHECK(!first.SameLifetime(t));
 for(auto at:{body+0x50,body+0x33C,body+0x7C8,action+0x44,action+0xBC,manager+0x418,action+0xD8}){
  const auto old=m[at];m[at]=0;CHECK(!valid());m[at]=old;
 }
 m[manager+0x424]=64;CHECK(!valid());m[manager+0x424]=2;
 m[manager+0x418]=65;CHECK(!valid());m[manager+0x418]=1;
 m[action+4]=player;CHECK(!valid());m[action+4]=attacker;
 m[action+0xC0]=12;CHECK(!valid());m[action+0xC0]=2;
 m[0x2702C4]=0xffff;CHECK(!valid());m[0x2702C4]=12;
 m[base+0x1307A48+2*0xB0]=body;CHECK(!valid());m[base+0x1307A48+2*0xB0]=0;
 m[body+0x7C8]=m[player+0x7C8];CHECK(!valid());m[body+0x7C8]=0x280000;
 CHECK(!FindCloneStruggle(base,player,1,player,1,r,t));CHECK(valid());
 unsigned reads=0;auto race=[&](uintptr_t at,uint32_t* n){bool ok=r(at,n);if(at==action+0x138)*n+=++reads;return ok;};
 CHECK(!FindCloneStruggle(base,body,10,player,1,race,t));
 std::puts("struggle target PASS: identity, ownership, window, threshold, stale lifetime, bounds; no native calls");return 0;
}
