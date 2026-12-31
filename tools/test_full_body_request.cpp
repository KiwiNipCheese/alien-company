#include "game/full_body_request.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using namespace aimp;
static void Check(bool ok){if(!ok){std::puts("FAIL full body request");std::exit(1);}}
static uint32_t Read(const uint8_t* p,int off){uint32_t v;memcpy(&v,p+off,4);return v;}
int main(){
    uint8_t source[0xF0]={},saved[0xF0],out[0xF0],legacy[0xF0];
    for(unsigned i=0;i<sizeof(source);++i)source[i]=uint8_t(i^0x59);
    const uint32_t anim=AppearanceHash("1ST_PERSON"),tree=AppearanceHash("HUMANOID"),skel=AppearanceHash("FEMALEFP");
    memcpy(source+0x14,&anim,4);memcpy(source+0x18,&tree,4);
    memcpy(source+0x20,&skel,4);memcpy(source+0x24,&skel,4);source[0x4C]=1;
    memcpy(saved,source,sizeof(source));
    for(auto appearance:{FullBodyAppearance::Ellen,FullBodyAppearance::Samuels,FullBodyAppearance::Ricardo,FullBodyAppearance::Taylor}){
        FullBodyAssets a{};Check(GetFullBodyAssets(appearance,a));
        Check(PrepareFullBodyRequest(source,out,42,appearance,true));
        PreparePlayerNpcRequest(source,legacy,42);
        Check(!memcmp(source,saved,sizeof(source)));
        Check(Read(out,0x14)==a.animation && Read(out,0x20)==a.skeleton && Read(out,0x24)==a.skeleton);
        for(int i=0;i<0xF0;++i)
            if(!(i>=0x14&&i<0x18) && !(i>=0x20&&i<0x28))Check(out[i]==legacy[i]);
        memcpy(legacy,out,sizeof(out));
        Check(!PrepareFullBodyRequest(source,out,42,appearance,false));
        Check(!memcmp(legacy,out,sizeof(out)));
        Check(!PrepareFullBodyRequest(source,out,0,appearance,true));
        source[0x4C]=0;Check(!PrepareFullBodyRequest(source,out,42,appearance,true));source[0x4C]=1;
        for(int offset:{0x14,0x18,0x20,0x24}){
            source[offset]^=1;Check(!PrepareFullBodyRequest(source,out,42,appearance,true));source[offset]^=1;
            Check(!memcmp(legacy,out,sizeof(out)));
        }
    }
    Check(!PrepareFullBodyRequest(source,out,42,FullBodyAppearance(99),true));
    Check(!PrepareFullBodyRequest(source,out,42,FullBodyAppearance::Automatic,true));
    FullBodyAssets taylor{};Check(GetFullBodyAssets(FullBodyAppearance::Taylor,taylor));
    Check(taylor.displayTemplate==0x6D1DCF62&&taylor.animation==AppearanceHash("TAYLOR")&&taylor.skeleton==AppearanceHash("TAYLOR"));
    Check(AppearanceHash("E_RIPLEY")==0x21F92DEA && AppearanceHash("SAMUELS")==0xBF9B7F73);
    std::puts("full-body request PASS: matched assets, availability/source guards, no unrelated changes; no native execution");
}
