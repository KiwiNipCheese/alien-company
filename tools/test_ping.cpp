// "Look there" (src/net/ping.h): the message, what the ray meets, the keys.
#include "net/ping.h"
#include <cassert>
#include <cstdio>
using namespace aimp::ping;
int main(){
    Mark m,o;m.sequence=7;m.at[0]=1.5f;m.at[1]=-2;m.at[2]=300;m.name[0]=0xB360341C;m.name[1]=5;uint8_t b[64]{};
    assert(Encode(m,b,sizeof(b))==kBytes&&Is(b,kBytes)&&Decode(b,kBytes,o)&&o.sequence==7&&o.at[2]==300&&o.name[0]==0xB360341C&&o.name[1]==5);
    assert(!Decode(b,kBytes-1,o)&&!Decode(b,kBytes+1,o)&&!Encode(m,b,kBytes-1)&&!Is(b,3)&&!Is(nullptr,40));
    b[4]=2;assert(Is(b,kBytes)&&!Decode(b,kBytes,o));b[4]=1;b[39]=1;assert(!Decode(b,kBytes,o));b[39]=0;b[0]='X';assert(!Is(b,kBytes));
    m.at[0]=NAN;assert(!Encode(m,b,sizeof(b)));m.at[0]=200000;assert(!Encode(m,b,sizeof(b)));m.at[0]=0;m.sequence=0;assert(!Encode(m,b,sizeof(b)));
    const float eye[3]={0,1.6f,0},dir[3]={0,0,1},on[3]={0,0,10},beside[3]={0.3f,0,10},off[3]={1,0,10},behind[3]={0,0,-3},below[3]={0,-3,10};
    assert(std::fabs(Passes(eye,dir,on,20)-10)<0.01f&&Passes(eye,dir,beside,20)>9&&Passes(eye,dir,off,20)<0&&Passes(eye,dir,behind,20)<0&&Passes(eye,dir,below,20)<0);
    assert(Passes(eye,dir,on,9)<0);                       // a wall in front of it
    assert(Alpha(0)==1&&Alpha(5000)==1&&std::fabs(Alpha(5500)-0.5f)<1e-4f&&Alpha(6000)==0&&Alpha(0xFFFFFFF0u)==0);
    uint32_t k[4]{};assert(Keys("t, mouse3",k)==2&&k[0]=='T'&&k[1]==4&&Keys("f5",k)==1&&k[0]==0x74&&Keys("F12,5",k)==2&&k[0]==0x7B&&k[1]=='5'&&Keys("",k)==0&&Keys("0x1,f13,banana",k)==0&&Keys("a,b,c,d,e",k)==4);
    assert(Pad("dpad_up")==1&&Pad("rstick")==0x80&&Pad("")==0&&Pad("nothing")==0);
    assert(Segments(8)==0x7F&&Segments(1)==0x24&&Segments(10)==0);
    std::puts("ping: ok");
    return 0;
}
