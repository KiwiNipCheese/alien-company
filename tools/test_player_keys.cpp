// The help keys (src/game/player_keys_policy.h): presses, safe places, flying, setting down, the message.
#include "game/player_keys_gate.h"
#include "game/player_keys_policy.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <string>
using namespace aimp::player_keys;
static bool Near(float a,float b,float by=.01f){return std::fabs(a-b)<by;}
int main(){
    {   // keys
        Edges e;bool k[kKeys]{};assert(!e.Step(true,true,false,k));k[2]=true;
        assert(e.Step(true,true,false,k)==4&&!e.Step(true,true,false,k));k[2]=false;assert(!e.Step(true,true,false,k));
        k[2]=true;assert(!e.Step(true,false,false,k)&&!e.Step(true,true,false,k));                  // the key first, Ctrl after it: no press
        k[2]=false;e.Step(true,true,false,k);k[2]=true;assert(!e.Step(true,true,true,k));             // with Alt it is somebody else's
        k[2]=false;e.Step(true,true,false,k);k[2]=true;assert(!e.Step(false,true,false,k)&&!e.Step(true,true,false,k));   // pressed in another window, held into this one
        Edges held;assert(!held.Step(true,true,false,k));                                              // held since before the first look
        k[2]=false;e.Step(true,true,false,k);k[0]=k[4]=true;assert(e.Step(true,true,false,k)==0x11);
        assert(Find("teleport")==0&&Find("heal")==4&&Find("nothing")<0&&!std::strcmp(Name(Key::Fly),"fly"));
    }
    {   // quiet
        Quiet q;float at[3]={0,1,0};assert(!q.Step(true,at,1000)&&!q.Step(true,at,1200)&&q.Step(true,at,1300)&&!q.Step(true,at,1800)&&q.Step(true,at,2300));
        at[1]=.5f;assert(!q.Step(true,at,3400)&&!q.Step(true,at,3500)&&q.Step(true,at,3700));assert(!q.Step(false,at,5000)&&!q.Step(true,at,5001));
        at[0]=NAN;assert(!q.Step(true,at,6000));
        Quiet wrap;at[0]=0;assert(!wrap.Step(true,at,0xFFFFFF80u)&&wrap.Step(true,at,0x100));
    }
    {   // places
        Places p;Place o;const float here[3]={50,0,0};assert(!p.Go(here,0,o));
        for(int i=0;i<10;++i){const float at[3]={float(i)*2,0,0};p.Note(at,true,1000+i*1000);}
        const float same[3]={18.3f,0,0};p.Note(same,true,12000);assert(p.count==10&&Near(p.Newest(0).at[0],18.3f));      // beside the newest: the same place
        assert(p.Go(here,13000,o)&&Near(o.at[0],18.3f));assert(p.Go(o.at,15000,o)&&Near(o.at[0],14));                      // again: some metres further back
        const float back[3]={14,0,0};p.Note(back,true,16000);assert(p.Go(back,17000,o)&&Near(o.at[0],10));                // the place it was brought to is not a new one
        assert(p.Go(back,18000,o)&&o.at[0]<8);while(p.Go(back,18000,o)){}assert(o.at[0]<4);
        assert(p.Go(back,40000,o)&&Near(o.at[0],18.3f));                                                                    // later: from the newest again, but not where it stands
        Places out;for(int i=0;i<5;++i){const float at[3]={float(i)*2,0,0};out.Note(at,true,1000+i*1000);}
        for(int i=0;i<5;++i){const float at[3]={100+float(i)*2,-3,0};out.Note(at,false,10000+i*1000);}
        const float fell[3]={110,-3,0};assert(out.Go(fell,16000,o)&&o.mesh&&Near(o.at[0],8));                              // outside the walls: the last place inside
        Places far;const float a[3]={0,0,0},b[3]={9,0,0};far.Note(a,true,1000);far.Note(b,false,400000);assert(far.Go(here,401000,o)&&!o.mesh);   // too long ago
        Places one;one.Note(a,true,1);assert(one.Go(a,2,o)&&!one.Go(a,3,o));
        assert(out.Latest(16000,60000,true,o)&&o.mesh&&!out.Latest(90000,60000,true,o)&&out.Latest(90000,0xFFFFFFFFu,false,o)&&!o.mesh);
        for(int i=0;i<300;++i){const float at[3]={0,0,float(i)*2};p.Note(at,true,50000+i);}assert(p.count==Places::kMany&&p.Go(here,60000,o)&&Near(o.at[2],598));
        p.Reset();assert(!p.Go(here,60001,o));
    }
    {   // flying
        float v[3];Move m;Velocity(m,1,1,v);assert(v[0]==0&&v[1]==0&&v[2]==0);
        m.forward=1;Velocity(m,0,0,v);assert(Near(v[2],kFlyMps)&&Near(v[0],0)&&Near(v[1],0));Velocity(m,1.5707963f,0,v);assert(Near(v[0],kFlyMps)&&Near(v[2],0));
        Velocity(m,0,1.0f,v);assert(v[1]>4&&v[2]>2);Velocity(m,0,-1.0f,v);assert(v[1]<-4);
        m={};m.right=1;Velocity(m,0,.7f,v);assert(Near(v[0],kFlyMps)&&Near(v[1],0));Velocity(m,1.5707963f,0,v);assert(Near(v[2],-kFlyMps));
        m={};m.up=1;m.fast=true;Velocity(m,2,-1,v);assert(Near(v[1],kFastMps)&&Near(v[0],0));
        m.right=m.forward=1;Velocity(m,0,0,v);assert(Near(std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]),kFastMps));m.right=.5f;m.up=m.forward=0;m.fast=false;Velocity(m,0,0,v);assert(Near(v[0],kFlyMps*.5f));
        Velocity(m,NAN,0,v);assert(v[0]==0);
        float at[3]={0,0,0};const float up[3]={0,5,0},down[3]={0,-5000,0};Fly(at,up,.02f);assert(Near(at[1],.1f));Fly(at,up,3.f);assert(Near(at[1],.6f));Fly(at,up,-1);Fly(at,up,NAN);assert(Near(at[1],.6f));
        for(int i=0;i<10;++i)Fly(at,down,.1f);assert(Near(at[1],kLowestM));at[1]=-470;Fly(at,down,.1f);assert(Near(at[1],-470));Fly(at,up,.1f);assert(at[1]>-470);
        float o[3];const float from[3]={0,0,0},owner[3]={1,1,0},far[3]={20,0,0};Follow(from,owner,.016f,o);assert(o[0]>.1f&&o[0]<.4f&&Near(o[0],o[1]));Follow(from,owner,1,o);assert(Near(o[0],1));
        Follow(from,far,.016f,o);assert(Near(o[0],20));Follow(from,owner,0,o);assert(o[0]==0);
    }
    {   // setting down
        using Is=Setting::Is;Setting s;const float to[3]={0,10,0},low[3]={0,8.5f,0};s.Begin(to,1000);assert(s.Busy()&&s.Step(to,true,1100)==Is::Holds&&s.Step(to,true,1250)==Is::Watches&&s.Step(to,true,1300)==Is::Watches&&s.Step(to,false,2150)==Is::Stands&&!s.Busy());
        s.Begin(to,1000);assert(s.Step(to,false,4900)==Is::Holds&&s.Step(to,false,5000)==Is::Watches&&s.Step(low,false,5100)==Is::Fell);
    }
    {   // room beside the partner: a wall at x = 0.5, a floor at 0 for z < 1
        const auto ray=[](const float a[3],const float b[3],float& part){
            if((a[0]<.5f)!=(b[0]<.5f)){part=(.5f-a[0])/(b[0]-a[0]);return true;}
            if(a[1]>0&&b[1]<=0&&a[2]<1){part=a[1]/(a[1]-b[1]);return true;}
            return false;};
        const float body[3]={0,0,0};float out[3];
        for(const float yaw:{0.f,1.f,2.f,3.f,-2.f}){assert(Beside(body,yaw,ray,out)&&out[0]<.5f&&out[2]<1&&Near(out[1],0)&&Near(std::hypot(out[0],out[2]),1.3f));}
        assert(!Beside(body,0,[](const float*,const float*,float&){return false;},out)&&!Beside(body,0,[](const float*,const float*,float& p){p=.1f;return true;},out));
    }
    {   // the message
        uint8_t b[32];Message m,o;assert(!Encode(m,b,sizeof(b)));m.serial=7;assert(Encode(m,b,sizeof(b))==kBytes&&Is(b,kBytes)&&Decode(b,kBytes,o)&&o.kind==Kind::Bring&&o.serial==7&&!o.on);
        assert(!Decode(b,kBytes-1,o)&&!Decode(b,kBytes+1,o)&&!Encode(m,b,kBytes-1)&&!Is(b,3)&&!Is(nullptr,16));
        for(const unsigned at:{4u,12u,15u}){const auto was=b[at];b[at]=9;assert(!Decode(b,kBytes,o));b[at]=was;}b[5]=5;assert(!Decode(b,kBytes,o));b[5]=0;assert(!Decode(b,kBytes,o));
        m.kind=Kind::Flies;m.on=true;assert(Encode(m,b,sizeof(b))&&Decode(b,kBytes,o)&&o.on&&o.kind==Kind::Flies);m.why=Why::Down;assert(!Encode(m,b,sizeof(b)));
        m={};m.serial=9;m.on=true;assert(!Encode(m,b,sizeof(b)));
        m={};m.serial=9;m.kind=Kind::Answer;m.of=Kind::Heal;m.why=Why::Scene;assert(Encode(m,b,sizeof(b))&&Decode(b,kBytes,o)&&o.of==Kind::Heal&&o.why==Why::Scene&&o.serial==9);
        m.of=Kind::Flies;assert(!Encode(m,b,sizeof(b)));m.of=Kind::Bring;m.why=Why::Count;assert(!Encode(m,b,sizeof(b)));
        for(unsigned w=1;w<unsigned(Why::Count);++w)assert(*Said(Why(w))&&*Answered(Why(w))&&std::string(Said(Why(w))).size()<90);
    }
    {   // the partner flies: until its word is too old, and a moment after it has landed
        namespace g=aimp::player_keys_gate;assert(!g::PartnerFlies(5000)&&!g::InputHeld(0));g::flies=true;g::fliesAt=5001;assert(g::PartnerFlies(5000)&&g::PartnerFlies(8000)&&!g::PartnerFlies(8600));
        g::flies=false;assert(g::PartnerFlies(5600)&&!g::PartnerFlies(5800));g::held=0x1234;assert(g::InputHeld(0x1234)&&!g::InputHeld(0x1235)&&!g::InputHeld(0));
    }
    std::puts("player_keys: ok");
    return 0;
}
