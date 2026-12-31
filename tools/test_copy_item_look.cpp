// The partner's items as things of the world (src/game/copy_item_look.h): which shader takes the place of a first-person one.
#include "game/copy_item_look.h"
#include <cassert>
#include <cstdio>
using namespace aimp::item_look;
int main(){
    // TECH_COMMS, read from the game's files: the revolver's shader 139 and its twin 200, the hacking device's without one.
    const uint64_t pistol=0x0200790080440404ull,plain=0x0000790080440404ull,needs=0x0038000000401084ull,plainNeeds=0x0018000000401084ull;
    assert((pistol&~kNoClip)==plain&&(needs&~kNoClipPasses)==plainNeeds);
    Shader all[8];
    all[0]={pistol,needs,kEnvironment,0x3C7,0x352,0x17,0x1000};
    all[1]={plain,plainNeeds,kEnvironment,0x3D2,0x352,0x15,0x2000};
    assert(NoClip(all[0])&&!NoClip(all[1])&&!NoClip(Shader{}));
    {const auto c=Choose(all,2,0);assert(c.Found()&&c.twin==1&&c.route==1&&c.depth==kNone);}
    assert(!Choose(all,2,1).Found()&&!Choose(all,2,2).Found());      // a thing of the world stays; no such index
    {auto other=all[1];all[1].pixel=0x353;assert(Twin(all,2,all[0])<0);all[1]=other;all[1].kind=0x14;assert(Twin(all,2,all[0])<0);all[1]=other;}
    // No twin: the pair above names the plain vertex shader of 3C7 and the state without the mark for 17. The other passes follow the nearest shader that a material uses.
    all[2]={pistol|1,needs,kEnvironment,0x3C7,0x400,0x17,0x3000};
    all[3]={plain|0x10,plainNeeds,kEnvironment,0x500,0x401,0x15,0x4000};
    {const auto c=Choose(all,4,2);assert(c.Found()&&c.twin<0&&c.vertex==0x3D2&&c.depth==0x15&&c.route==1);}
    // A vertex shader that no pair names stays (both projections are the same); a depth state that no pair names is never guessed.
    all[4]={pistol|2,needs,kEnvironment,0x3C8,0x400,0x17,0x5000};{const auto c=Choose(all,5,4);assert(c.Found()&&c.vertex==0x3C8&&c.depth==0x15);}
    all[4].depth=0x18;assert(!Choose(all,5,4).Found());
    // The nearest passes come first, a shader without a material knows no variants, and requirements far apart are none.
    all[1].material=0;{const auto c=Choose(all,4,0);assert(c.Found()&&c.twin==1&&c.route==3);}
    all[3].requirements^=1;{const auto c=Choose(all,4,0);assert(c.Found()&&c.route==3);}
    all[3].requirements^=6;assert(!Choose(all,4,0).Found());
    // First-person shaders are never the way of the other passes.
    all[3]={plain,plainNeeds|kNoClipPasses,kEnvironment,0x500,0x401,0x15,0x4000};assert(!Choose(all,4,0).Found());
    std::puts("copy item look: ok");
}
