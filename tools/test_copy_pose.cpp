// game/copy_pose.h (the partner's look, lean and fall), game/world_animation.h (when its owner's animation is over).
#include <cstring>
#include "game/copy_pose.h"
#include "game/full_player_equipment.h"
#include "game/inventory_held.h"
#include "game/world_animation.h"
#include "game/device_stages.h"
#include "game/own_interaction.h"
#include <array>
#include <cassert>
#include <cstdio>
using namespace aimp;
namespace cp=copy_pose;namespace wa=world_animation;
namespace {
// root, hips, spine, head, hand (child of the spine), weapon bone (child of the hand), thigh, calf
constexpr unsigned N=8;const int16_t parents[N]={-1,0,1,2,2,4,1,6};
void Body(bones::Trs* b){const float at[N][3]={{0,0,0},{0,0.9f,0},{0,1.1f,0},{0,1.6f,0},{0.3f,1.0f,0.2f},{0.3f,1.0f,0.3f},{0.1f,0.9f,0},{0.1f,0.45f,0}};
    for(unsigned i=0;i<N;++i){b[i]=bones::Trs{};for(unsigned j=0;j<3;++j)b[i].t[j]=at[i][j];}}
bool Near(float a,float b,float e=1e-3f){return std::fabs(a-b)<e;}
void Forward(const bones::Trs& t,float out[3]){const float z[3]={0,0,1};bones::Rotate(t.q,z,out);}
void Look(){
    bones::Trs b[N];float f[3];const cp::Pivot head[]={{3,1.f,0}};
    Body(b);cp::Bend(b,N,parents,head,1,0.6f,0);Forward(b[3],f);
    assert(f[1]>0.5f&&Near(f[0],0)&&f[2]>0.7f);                       // up is up, and never sideways (the bug)
    Body(b);cp::Bend(b,N,parents,head,1,-0.6f,0);Forward(b[3],f);assert(f[1]<-0.5f&&Near(f[0],0));
    Forward(b[2],f);assert(Near(f[2],1));                              // nothing below the pivot's own chain moves
}
void Lean(){
    bones::Trs b[N];const cp::Pivot spine[]={{2,0,1.f},{3,0,-0.5f}};
    Body(b);cp::Bend(b,N,parents,spine,2,0,cp::kLean);
    assert(std::fabs(b[3].t[0])>0.1f&&Near(b[3].t[2],0)&&Near(b[1].t[0],0)&&Near(b[7].t[1],0.45f));   // the legs stay
    const float right=b[3].t[0];Body(b);cp::Bend(b,N,parents,spine,2,0,-cp::kLean);assert(Near(b[3].t[0],-right));
    for(const auto& t:b)assert(bones::Valid(t));
}
void Falls(){
    cp::Limbs limbs;limbs.thigh[0]=6;limbs.calf[0]=7;bones::Trs b[N];
    Body(b);cp::Fall(b,N,parents,limbs,0,1.f);assert(Near(b[3].t[1],1.6f)&&Near(b[3].t[0],0));
    Body(b);cp::Fall(b,N,parents,limbs,1,0);
    assert(b[3].t[1]<0.45f&&b[3].t[1]>0&&b[3].t[2]<-1.4f&&Near(b[3].t[0],0));      // on its back
    Body(b);cp::Fall(b,N,parents,limbs,1,3.14159265f);assert(b[3].t[2]>1.4f);        // turned: the other way
    float last=2;for(int i=0;i<=20;++i){Body(b);cp::Fall(b,N,parents,limbs,float(i)/20,0);assert(b[3].t[1]<=last+1e-3f);last=b[3].t[1];}
    for(const auto& t:b)assert(bones::Valid(t));
}
void Carried(){
    // An item tied to the weapon bone stays tied to it, whatever the heading of the body.
    for(const float yaw:{0.f,1.1f,3.14159265f}){
        bones::Trs before[N],after[N];Body(before);Body(after);const cp::Pivot spine[]={{2,0.2f,1.f}};cp::Bend(after,N,parents,spine,1,0.3f,cp::kLean);
        const float root[3]={-22,12.75f,-40},q[4]={0,std::sin(yaw/2),0,std::cos(yaw/2)};
        auto world=[&](const bones::Trs& t,float m[16]){for(unsigned r=0;r<3;++r){float a[3]={r==0,r==1,r==2},b[3],c[3];bones::Rotate(t.q,a,b);bones::Rotate(q,b,c);
                for(unsigned j=0;j<3;++j)m[r*4+j]=c[j];m[r*4+3]=0;}
            float p[3];bones::Rotate(q,t.t,p);for(unsigned j=0;j<3;++j)m[12+j]=p[j]+root[j];m[15]=1;};
        float m[16],want[16];world(before[5],m);world(after[5],want);cp::Carry(before[5],after[5],root,yaw,m);
        for(unsigned i=0;i<16;++i)assert(Near(m[i],want[i]));
        cp::Carry(after[5],after[5],root,yaw,m);for(unsigned i=0;i<16;++i)assert(Near(m[i],want[i]));
    }
}
// Under a table: root, hips, spine, neck, head, left thigh/calf/foot/toe, right ones, as TAYLOR crouches (metres).
constexpr unsigned L=13;const int16_t kneels[L]={-1,0,1,2,3,1,5,6,7,1,9,10,11};
void Crouched(bones::Trs* b,float step=0){
    const float at[L][3]={{0,0,0},{0,0.37f,-0.55f},{0,0.40f,-0.53f},{0,0.72f,-0.20f},{0,0.78f,-0.127f},
        {-0.09f,0.36f,-0.55f},{-0.15f,0.45f,-0.11f},{-0.12f,0.06f,-0.27f+step},{-0.12f,0.01f,-0.12f+step},{0.09f,0.36f,-0.55f},{0.15f,0.45f,-0.11f},{0.12f,0.06f,-0.27f-step},{0.12f,0.01f,-0.12f-step}};
    for(unsigned i=0;i<L;++i){b[i]=bones::Trs{};for(unsigned j=0;j<3;++j)b[i].t[j]=at[i][j];}}
void Ducks(){
    cp::Limbs l;l.thigh[0]=5;l.calf[0]=6;l.thigh[1]=9;l.calf[1]=10;const cp::Low low{1,2,3,4,{7,11},{8,12}};assert(low.Whole(l)&&!cp::Low{}.Whole(l));
    bones::Trs clip[L],b[L];Crouched(clip);Crouched(b);cp::Duck(b,L,kneels,l,low,0.80f);
    for(unsigned i=0;i<L;++i)for(unsigned j=0;j<3;++j)assert(b[i].t[j]==clip[i].t[j]);              // its owner is no lower: nothing moves
    float last=1;
    for(int i=0;i<=45;++i){const float head=0.76f-0.01f*float(i);Crouched(b);cp::Duck(b,L,kneels,l,low,head);
        assert(std::fabs(b[4].t[1]-head)<0.012f&&b[4].t[1]<last+0.012f&&Near(b[4].t[0],0));last=b[4].t[1];
        for(unsigned k=1;k<L;++k){assert(bones::Valid(b[k])&&b[k].t[1]>-0.06f&&b[k].t[1]<0.80f);      // nothing through the floor
            float d[3],e[3];for(unsigned j=0;j<3;++j){d[j]=b[k].t[j]-b[kneels[k]].t[j];e[j]=clip[k].t[j]-clip[kneels[k]].t[j];}
            if(k>1)assert(Near(cp::Length(d),cp::Length(e),2e-3f));}                                 // no bone longer or shorter (the stretched neck)
        float f[3];Forward(b[4],f);assert(f[2]>0.85f&&Near(f[0],0));}                                // it looks ahead
    // All the way down: everything of it under half a metre, its head over its feet as its owner's eye, the knees on the floor.
    for(unsigned k=1;k<L;++k)assert(b[k].t[1]<0.42f);
    assert(b[4].t[2]>-0.25f&&b[4].t[2]<0.25f&&b[6].t[1]<0.12f&&b[10].t[1]<0.12f&&b[7].t[2]<b[6].t[2]&&b[6].t[0]<b[10].t[0]);
    // The steps of a crouched walk lift the knees, the one whose foot is ahead.
    bones::Trs a[L];Crouched(a,0.12f);cp::Duck(a,L,kneels,l,low,0.31f);assert(a[6].t[1]-b[6].t[1]>0.03f&&Near(a[10].t[1],b[10].t[1],5e-3f));
    Crouched(b);cp::Duck(b,L,kneels,l,low,NAN);assert(b[4].t[1]==clip[4].t[1]);
}
// root, hips, chest, neck, left shoulder/arm/forearm/hand, right shoulder/arm/forearm/hand/weapon, feet
constexpr unsigned A=15;const int16_t up[A]={-1,0,1,2,2,4,5,6,2,8,9,10,11,0,0};
void Rig(bones::Trs* model,bones::Trs* local){
    const float at[A][3]={{0,0,0},{0,0.9f,0},{0,1.3f,0},{0,1.45f,0},{-0.05f,1.4f,0},{-0.16f,1.4f,0},{-0.18f,1.12f,0},{-0.2f,0.87f,0},
        {0.05f,1.4f,0},{0.16f,1.4f,0},{0.18f,1.12f,0},{0.2f,0.87f,0},{0.2f,0.80f,0.04f},{-0.1f,0.05f,0},{0.1f,0.05f,0}};
    for(unsigned i=0;i<A;++i){model[i]=bones::Trs{};for(unsigned j=0;j<3;++j)model[i].t[j]=at[i][j];local[i]=up[i]<0?model[i]:bones::Relative(model[up[i]],model[i]);}
}
const cp::Arm arms[2]={{4,5,6,7,-1},{8,9,10,11,12}};
cp::Rest MakeRest(){cp::Rest r;r.hips=1;r.neck=3;r.foot[0]=13;r.foot[1]=14;r.ahead[1]=0;r.ahead[2]=1;return r;}   // this rig stands in its own pose
float Worst(const bones::Trs* p,const bones::Trs* local){float g[4],w=0;for(const auto& a:arms){cp::Gaps(p,up,local,a,g);for(float v:g)w=v>w?v:w;}return w;}
// The hands where a clip puts them: with their arms, as any clip does.
void Reaching(bones::Trs* p,const float l[3],const float r[3],const float* lTurn=nullptr){const float none[4]={0,0,0,1};
    for(unsigned s=0;s<2;++s){const auto& a=arms[s];const float elbow[3]={p[a.arm].t[0],p[a.arm].t[1]-0.3f,p[a.arm].t[2]+0.1f};cp::Solve(p,A,up,a,s?r:l,elbow,s||!lTurn?none:lTurn);}}
void Pinned(){
    bones::Trs rig[A],local[A],p[A];Rig(rig,local);const auto rest=MakeRest();const float free_[2]={0,0},both[2]={1,1};
    // What is in order stays as it is.
    for(unsigned i=0;i<A;++i)p[i]=rig[i];cp::Pin(p,A,up,local,arms,free_,rest);
    for(unsigned i=0;i<A;++i)for(unsigned j=0;j<3;++j)assert(Near(p[i].t[j],rig[i].t[j]));
    // The crouch clip: arms 8 and 20 cm off their joints.
    auto torn=[&](bones::Trs* q){for(unsigned i=0;i<A;++i)q[i]=rig[i];for(unsigned i=4;i<13;++i){q[i].t[1]+=0.08f;q[i].t[2]-=i!=4&&i!=8?0.2f:0;}};
    torn(p);assert(Worst(p,local)>0.15f);cp::Pin(p,A,up,local,arms,free_,rest);assert(Worst(p,local)<1e-3f);
    for(const auto& t:p)assert(bones::Valid(t));
    // A hand that works stays where the clip has it when the arm is long enough, and the item in it with it.
    torn(p);for(unsigned i=11;i<13;++i){p[i].t[1]=1.25f+(i-11)*-0.05f;p[i].t[2]=0.35f;}p[7].t[1]=1.25f;p[7].t[2]=0.35f;bones::Trs clip[A];for(unsigned i=0;i<A;++i)clip[i]=p[i];
    cp::Pin(p,A,up,local,arms,both,rest);assert(Worst(p,local)<1e-3f);
    for(unsigned h:{7u,11u})for(unsigned j=0;j<3;++j)assert(Near(p[h].t[j],clip[h].t[j],2e-3f));
    float d[3];for(unsigned j=0;j<3;++j)d[j]=p[12].t[j]-p[11].t[j];assert(Near(cp::Length(d),cp::Length(std::array<float,3>{clip[12].t[0]-clip[11].t[0],clip[12].t[1]-clip[11].t[1],clip[12].t[2]-clip[11].t[2]}.data())));
    // Out of reach: both hands move by the same amount, so what they hold together is not torn apart.
    torn(p);p[7].t[2]=p[11].t[2]=1.2f;p[7].t[1]=p[11].t[1]=1.3f;p[7].t[0]=0.14f;for(unsigned i=0;i<A;++i)clip[i]=p[i];cp::Pin(p,A,up,local,arms,both,rest);assert(Worst(p,local)<1e-3f);
    for(unsigned j=0;j<3;++j)assert(Near(p[7].t[j]-p[11].t[j],clip[7].t[j]-clip[11].t[j],6e-3f));
}
void Crouched(){
    bones::Trs rig[A],local[A],p[A];Rig(rig,local);const auto rest=MakeRest();const float free_[2]={0,0},both[2]={1,1};
    float bend[4];cp::AxisQuat(0,1.0f,bend);                                // the torso 57 degrees forward
    auto crouch=[&]{for(unsigned i=0;i<A;++i)p[i]=rig[i];for(unsigned i=13;i<15;++i)p[i].t[1]=0.05f;cp::Turn(p,A,up,1,bend);};
    crouch();assert(p[7].t[2]<p[5].t[2]-0.2f);                              // carried up behind the back
    cp::Pin(p,A,up,local,arms,free_,rest);assert(Worst(p,local)<1e-3f);
    for(unsigned s:{5u,9u}){const unsigned h=s+2;assert(p[h].t[1]<p[s].t[1]-0.3f&&p[h].t[2]>p[s].t[2]);}   // they hang, a little ahead
    // An item held straight ahead by an upright torso is straight ahead of a bent one.
    for(unsigned i=0;i<A;++i)p[i]=rig[i];{const float l[3]={-0.02f,1.4f,0.42f},r[3]={0.02f,1.4f,0.42f};Reaching(p,l,r);}
    cp::Turn(p,A,up,1,bend);float ahead[3];Forward(p[11],ahead);assert(ahead[1]<-0.8f);
    cp::Pin(p,A,up,local,arms,both,rest,1.f);Forward(p[11],ahead);assert(std::fabs(ahead[1])<0.03f&&ahead[2]>0.99f&&Worst(p,local)<1e-3f);
    assert(std::fabs(p[11].t[1]+cp::kLowHold-p[9].t[1])<0.06f&&p[11].t[2]>p[9].t[2]+0.3f);
}
float Apart(const float a[4],const float b[4]){float d=0;for(unsigned j=0;j<4;++j)d+=a[j]*b[j];d=std::fabs(d);return d>=1?0:2*std::acos(d)*57.29578f;}
void Held(){
    // Both hands on one item: wherever the body's shape lets it go, easing included, the second hand keeps its place on the first.
    bones::Trs rig[A],local[A],p[A],clip[A];Rig(rig,local);const auto rest=MakeRest();float bend[4];cp::AxisQuat(0,1.0f,bend);
    for(const bool low:{false,true})for(const float eased:{0.35f,0.7f,1.f}){
        for(unsigned i=0;i<A;++i)p[i]=rig[i];const float l[3]={-0.03f,1.35f,0.40f},r[3]={0.03f,1.35f,0.40f};float turn[4];cp::AxisQuat(1,0.3f,turn);Reaching(p,l,r,turn);
        for(unsigned i=0;i<A;++i)clip[i]=p[i];const auto want=bones::Relative(clip[11],clip[7]),item=bones::Relative(clip[11],clip[12]);
        if(low)cp::Turn(p,A,up,1,bend);const float reach[2]={eased,eased};cp::Pin(p,A,up,local,arms,reach,rest,1.f);
        const auto got=bones::Relative(p[11],p[7]),on=bones::Relative(p[11],p[12]);
        for(unsigned j=0;j<3;++j)assert(Near(got.t[j],want.t[j],8e-3f)&&Near(on.t[j],item.t[j],2e-3f));assert(Apart(got.q,want.q)<1.f&&Apart(on.q,item.q)<0.5f&&Worst(p,local)<2e-3f);
    }
    // The tracker is in the left hand: that one leads.
    for(unsigned i=0;i<A;++i)p[i]=rig[i];{const float l[3]={-0.15f,1.3f,0.35f},r[3]={0.2f,0.87f,0.02f};Reaching(p,l,r);}const auto other=p[11];const float left[2]={1,0};const auto at=p[7];cp::Pin(p,A,up,local,arms,left,rest,0,false);
    for(unsigned j=0;j<3;++j)assert(Near(p[7].t[j],at.t[j],3e-3f));assert(Near(p[11].t[1],other.t[1],1e-3f));
    // The hold is taken for the known one when it is nearly that, and stays the clip's otherwise.
    auto turned=cp::kRevolverHold;turned.t[1]+=0.01f;assert(Near(cp::SameHold(turned,cp::kRevolverHold),1));turned.t[1]+=0.2f;assert(Near(cp::SameHold(turned,cp::kRevolverHold),0));
}
void Steadied(){
    bones::Trs rig[A],local[A],p[A];Rig(rig,local);float bend[4];cp::AxisQuat(0,0.8f,bend);const auto& a=arms[1];cp::Steady s;
    auto frame=[&](bool pulled){for(unsigned i=0;i<A;++i)p[i]=rig[i];cp::Turn(p,A,up,1,bend);if(pulled){const float goal[3]={0.2f,p[9].t[1]-0.1f,p[9].t[2]+0.3f},elbow[3]={0.3f,p[9].t[1]-0.3f,p[9].t[2]};const float none[4]={0,0,0,1};cp::Solve(p,A,up,a,goal,elbow,none);}};
    frame(false);const auto own=p[11],item=p[12];uint32_t t=1000;
    for(unsigned i=0;i<12;++i,t+=30){frame(i%2);const bool far=std::fabs(p[11].t[2]-own.t[2])>0.1f;assert(far==bool(i%2));s.Step(p,A,up,a,1,false,t);
        if(i>=3)for(unsigned j=0;j<3;++j)assert(Near(p[11].t[j],own.t[j],1e-3f)&&Near(p[12].t[j],item.t[j],1e-3f));}
    for(unsigned i=0;i<12;++i,t+=15){frame((i/2)%2);s.Step(p,A,up,a,1,false,t);assert(Near(p[11].t[2],own.t[2],1e-3f));}                        // each update drawn twice
    const bool skips[]={1,1,0,1,0,0,1,1,1,0,1,0,0,0,1,0};for(bool pulled:skips){frame(pulled);s.Step(p,A,up,a,1,false,t+=30);assert(Near(p[11].t[2],own.t[2],1e-3f));}   // updates the screen skipped
    const auto held=s.held;assert(held>=4);
    for(unsigned i=0;i<40;++i,t+=30){frame(true);s.Step(p,A,up,a,1,false,t);}assert(std::fabs(p[11].t[2]-own.t[2])>0.1f&&s.held<=held+15);      // pulled for good: left alone after 12 frames
    // The engine's loop: it pulls after a frame drawn with the clip's arm. With the item up the arm stays for good.
    cp::Steady loop;bool drawnOwn=true;unsigned jumps=0;for(unsigned i=0;i<200;++i,t+=30){frame(drawnOwn);loop.Step(p,A,up,a,1,true,t);const bool now=std::fabs(p[11].t[2]-own.t[2])<1e-3f;if(i>4&&!now)++jumps;drawnOwn=now;}assert(!jumps);
    cp::Steady upright;for(unsigned i=0;i<12;++i,t+=30){frame(i%2);upright.Step(p,A,up,a,0,true,t);}assert(!upright.held);
}
void Fingers(){
    // A hand with one finger of two bones and a thumb, rolled 90 degrees about their own axis against Ripley's, as full bodies have them.
    constexpr unsigned F=5;const int16_t chain[F]={-1,0,1,2,1};const uint32_t names[F]={1,0x8CACA9E0,21,22,31};
    const float s=std::sin(0.7853981634f);bones::Trs own[F],body[F];
    own[2].t[0]=0.09f;own[3].t[0]=0.03f;own[4].t[0]=0.03f;cp::AxisQuat(1,0.12f,own[2].q);cp::AxisQuat(2,-0.1f,own[3].q);cp::AxisQuat(0,0.5f,own[4].q);
    for(unsigned i=0;i<F;++i)body[i]=own[i];
    const float roll[4]={-s,0,0,s};float back[4];cp::Inverse(roll,back);
    // the finger's bones rolled in place: the first takes the roll, the second trades its parent's for its own
    bones::Mul(own[2].q,roll,body[2].q);{float a[4];bones::Mul(back,own[3].q,a);bones::Mul(a,roll,body[3].q);}
    cp::Hand h;cp::Fingers(h,1,F,chain,names,body,F,chain,names,own);assert(h.count==3&&h.fingers[0].base&&!h.fingers[1].base&&h.fingers[2].base);
    cp::Hand none;cp::Fingers(none,1,F,chain,names,own,F,chain,names,own);assert(!none.count);              // Ripley's own rig: nothing to do
    float curl[2][4];cp::AxisQuat(2,-0.9f,curl[0]);cp::AxisQuat(2,-1.1f,curl[1]);
    for(const bool held:{false,true}){
        bones::Trs ripley[F],drawn[F],clip[F];for(unsigned i=0;i<F;++i){ripley[i]=own[i];clip[i]=body[i];}
        for(unsigned k=0;k<2;++k){const unsigned i=2+k;bones::Mul(own[i].q,curl[k],ripley[i].q);
            float change[4];for(unsigned j=0;j<4;++j)change[j]=curl[k][j];
            if(held){float x[4],y[4],u[4];cp::Inverse(body[i].q,u);bones::Mul(own[i].q,u,x);cp::Inverse(x,u);bones::Mul(u,change,y);bones::Mul(y,x,change);}   // what the engine does with a held clip
            bones::Mul(body[i].q,change,clip[i].q);}
        for(unsigned i=1;i<F;++i){ripley[i]=bones::Compose(ripley[chain[i]],ripley[i]);clip[i]=bones::Compose(clip[chain[i]],clip[i]);}
        assert(cp::Carried(h,clip,chain)==(held?1:0));
        for(unsigned i=0;i<F;++i)drawn[i]=clip[i];cp::Straighten(drawn,chain,clip,h,held?1.f:0.f);
        for(unsigned i=2;i<F;++i)for(unsigned j=0;j<3;++j)assert(Near(drawn[i].t[j],ripley[i].t[j],1e-3f));        // the joints lie where Ripley's do
        float want[4];bones::Mul(ripley[3].q,roll,want);assert(Apart(drawn[3].q,want)<0.5f&&Apart(drawn[4].q,ripley[4].q)<0.5f);
        const float off=std::fabs(clip[3].t[1]-ripley[3].t[1])+std::fabs(clip[3].t[2]-ripley[3].t[2]);if(held)assert(off>0.01f);   // and did not before
    }
    assert(cp::Carried(h,body,chain)==-1);
}
void ReachesFor(){
    // The partner's hand goes to its owner's (World cue): all the way at full weight, part of it on the way, never to a far goal.
    const float hand[3]={0.2f,1.3f,0.4f},goal[3]={0.18f,1.23f,0.41f};float at[3];
    assert(cp::ReachFor(hand,goal,1.f,at)&&Near(at[0],0.18f,1e-5f)&&Near(at[1],1.23f,1e-5f)&&Near(at[2],0.41f,1e-5f));
    assert(cp::ReachFor(hand,goal,0.5f,at)&&Near(at[1],1.265f,1e-5f));
    assert(!cp::ReachFor(hand,goal,0.f,at)&&!cp::ReachFor(hand,hand,1.f,at));                    // no weight, already there
    const float far_[3]={0.2f,1.3f+cp::kReachForM+0.01f,0.4f};assert(!cp::ReachFor(hand,far_,1.f,at));   // another pose: left alone
    float last=0;for(int i=0;i<=60;++i){const float l=0.005f*float(i)+0.002f,to[3]={hand[0],hand[1]+l,hand[2]};float moved[3]={hand[0],hand[1],hand[2]};cp::ReachFor(hand,to,1.f,moved);const float by=moved[1]-hand[1];assert(std::fabs(by-last)<0.02f&&by<0.16f);last=by;}assert(last<0.01f);      // no edge: the pull ends as softly as it begins
    {const float moved[3]={0.05f,-0.12f,-0.2f},low[3]={hand[0]+0.05f,hand[1]-0.12f,hand[2]-0.2f};float up[3];assert(cp::ReachFor(low,goal,1.f,up,moved)&&Near(up[1],goal[1],1e-5f));}      // a body set down: its hand still goes where the owner's is
    const float bad[3]={0.2f,std::numeric_limits<float>::quiet_NaN(),0.4f};assert(!cp::ReachFor(hand,bad,1.f,at));
    // Solved onto a two-bone arm the hand ends at the goal and keeps its rotation.
    constexpr unsigned F=5;const int16_t chain[F]={-1,0,1,2,3};bones::Trs pose[F];
    pose[1].t[0]=0.0f;pose[1].t[1]=1.4f;pose[2].t[0]=0.2f;pose[2].t[1]=1.4f;pose[3].t[0]=0.2f;pose[3].t[1]=1.12f;pose[3].t[2]=0.05f;pose[4].t[0]=0.25f;pose[4].t[1]=0.9f;pose[4].t[2]=0.2f;
    cp::Arm a{1,2,3,4,-1};const float want[3]={0.27f,0.95f,0.22f};float turn[4];for(unsigned j=0;j<4;++j)turn[j]=pose[4].q[j];
    float elbow[3]={pose[3].t[0],pose[3].t[1],pose[3].t[2]};
    assert(cp::ReachFor(pose[4].t,want,1.f,at));cp::Solve(pose,F,chain,a,at,elbow,turn);
    for(unsigned j=0;j<3;++j)assert(Near(pose[4].t[j],want[j],2e-3f));assert(Apart(pose[4].q,turn)<0.5f);
}
void Passed(){
    assert(!FullPlayerEquipmentPass(true,true,kEquipmentPassMs-1)&&FullPlayerEquipmentPass(true,true,kEquipmentPassMs));
    assert(!FullPlayerEquipmentPass(true,false,kEquipmentPassMs)&&FullPlayerEquipmentPass(true,false,kEquipmentGiveUpMs));
    assert(!FullPlayerEquipmentPass(false,true,60000));                     // counts are never passed over
    // Only a mark differs (a used medkit, a flare the copy alone has lit): the next look does not wait for it.
    assert(FullPlayerEquipmentPass(true,true,kEquipmentMarkPassMs,true)&&!FullPlayerEquipmentPass(true,true,kEquipmentMarkPassMs-1,true)&&
           !FullPlayerEquipmentPass(true,false,kEquipmentPassMs,true)&&!FullPlayerEquipmentPass(false,true,60000,true));
    {   // The newest look is given again for as long as the copy shows another one, less and less often; a newer look starts afresh.
        FullPlayerLookWatch watch;using W=FullPlayerLookWatch;uint32_t at=1000;
        assert(!watch.Due(true,5,at)&&!watch.Due(true,5,at+W::kFirstMs-1)&&watch.Due(true,5,at+=W::kFirstMs)&&watch.repairs==1);
        assert(!watch.Due(true,5,at)&&!watch.Due(true,5,at+W::kFirstMs)&&watch.Due(true,5,at+=2*W::kFirstMs));
        assert(!watch.Due(false,5,at)&&!watch.since&&watch.repairs==2);     // shown
        for(unsigned i=0;i<20;++i){assert(!watch.Due(true,5,at)&&watch.Due(true,5,at+=W::kMostMs));}
        assert(!watch.Due(true,6,at)&&watch.repairs==0&&watch.Due(true,6,at+W::kFirstMs));
        assert(W::Wait(0,W::kDrawnMs)==3000&&W::Wait(9,W::kDrawnMs)==W::kMostMs);
    }
}
void OwnActions(){
    FullPlayerOwnAction a;assert(!a.Waits(false,1000));
    assert(a.Waits(true,2000)&&a.Waits(true,2000+kOwnActionMs-1)&&!a.Waits(false,2100));             // its shot came: the round is taken now
    assert(a.Waits(true,3000)&&!a.Waits(true,3000+kOwnActionMs)&&a.gaveUp==1);                      // none came
    for(unsigned n=0;n<20;++n)assert(!a.Waits(true,3000+kOwnActionMs+n*50));                        // a missed burst: no queue behind it
    assert(a.Waits(true,3000+kOwnActionMs+kOwnActionPauseMs)&&a.waited==3);
    FullPlayerOwnAction zero;assert(zero.Waits(true,0)&&zero.Waits(true,1));
    assert(full_player_held::ThrowDue(1,0,false,false)&&!full_player_held::ThrowDue(1,1,false,false)&&!full_player_held::ThrowDue(0,0,true,true)&&full_player_held::ThrowDue(0,0,true,false));
    assert(inventory_held::Throwable(0)&&inventory_held::Throwable(3)&&inventory_held::Throwable(7)&&!inventory_held::Throwable(1)&&!inventory_held::Throwable(9)&&!inventory_held::Throwable(12));
}
void SlotRequests(){
    assert(SlotRequest(1,9,9)==kNoSlot);                                // the throw's end asked for the pistol, both hold a flare
    assert(SlotRequest(9,9,9)==9&&SlotRequest(kNoSlot,9,9)==kNoSlot);
    assert(SlotRequest(2,1,1)==2&&SlotRequest(1,1,9)==1);               // a swing's own weapon; the copy has not drawn the item yet
    assert(SlotRequest(1,9,1)==1&&SlotRequest(1,kNoSlot,kNoSlot)==1);   // its owner put it away or threw it: the game's own way back
    assert(SlotRequest(1,9,kOwnerSlotUnknown)==1);                      // no word from its owner yet
}
void Playing(){
    wa::Playing p;assert(!p.Step(true,10));                             // nothing started
    p.Start(1000);assert(!p.Step(false,1100)&&!p.Step(true,1200)&&!p.Step(true,9000));
    assert(!p.Step(false,9010)&&!p.Step(true,9100));                    // one frame between two clips is not the end
    assert(!p.Step(false,9150)&&p.Step(false,9150+wa::kGapMs+200)&&!p.Step(false,20000)&&!p.active);
    p.Start(30000);assert(!p.Step(false,30000+wa::kNeverSeenMs-1)&&p.Step(false,30000+wa::kNeverSeenMs+1));
    assert(wa::OwnedElsewhere(wa::kOwnedElsewhere[0])&&!wa::OwnedElsewhere(0xD1714F82));
    // A stopped command that its own action never ends (a lever, a save terminal: their script drives the time) is ended for it.
    {   // Follow: the owner's time every 30 ms, shown at 60 fps
     wa::Follow f;float last=0;uint32_t seq=0;
     for(uint32_t t=0;t<2000;t+=16){if(t/30!=(t-16)/30||!t)f.Sample(++seq,float(t)/1000,1000+t);const float s=f.Show(1000+t);assert(s>=last-.001f&&std::fabs(s-float(t)/1000)<.08f);last=s;}
     for(uint32_t t=2000;t<6000;t+=16)last=f.Show(1000+t);assert(last<2.35f);                        // no more samples: it stops, not runs on
     f.Sample(++seq,.1f,8000);assert(f.Show(8000)==.1f);                                               // a new loop: at once
     for(int i=0;i<40;++i){f.Sample(++seq,.1f,8030+30*i);last=f.Show(8030+30*i);}assert(std::fabs(last-.1f)<.02f);   // a lever held still
     wa::Follow n;n.Sample(1,-1,5);assert(!n.any);}                                                    // the owner does not know
    {   // the moving parts of the device its owner works on (device_stages.h)
        namespace ds=device_stages;
        const uint32_t brace[]={1257266174u,0x11111111u,0x22222222u,0x659B0FDFu,ds::kMain},intro[]={1257266174u,0x11111111u,0x22222222u,0xC1480202u};
        const uint32_t quit[]={1257266174u,0x11111111u,0x22222222u,0x659B0FDFu,ds::kQuit},other[]={1257266174u,0x11111111u,0x33333333u,ds::kMain};
        const auto m=ds::Find(brace,5),i=ds::Find(intro,4),q=ds::Find(quit,5);
        assert(m.device&&m.stage==ds::Stage::Pull&&m.depth==3&&i.device==m.device&&i.stage==ds::Stage::Intro&&i.depth==3&&q.stage==ds::Stage::Quit&&q.device==m.device);
        assert(!ds::Find(other,4).device&&!ds::Find(brace,2).device&&!ds::Find(nullptr,5).device);
        uint32_t a[2],b[2];                                 // the jack is one device through all its stages: same instance, same tool
        assert(ds::PairAt(brace,m.depth,0,m.device->intro,a)&&ds::PairAt(intro,i.depth,0,m.device->intro,b)&&a[0]==b[0]&&a[1]==b[1]);
        uint32_t whole[2];assert(trigger_policy::PathPair(intro,4,whole)&&whole[0]==a[0]&&whole[1]==a[1]);
        assert(world_animation::PropOfNode(m.device->propNode)==world_animation::PropFor(0xC1480202u)&&!world_animation::PropOfNode(0)&&!world_animation::PropFor(ds::kMain)&&!world_animation::PropFor(0));
        {const uint32_t cut[]={1,2,0xC10C7D76u,0x961BC928u,0x917763E9u},vent[]={1,2,3,0x961BC928u,0x917763E9u};                                       // parts by one animation
         const auto* panel=ds::PartsOf(cut,5);assert(panel&&panel->done&&panel->begin[11].up==2);assert(ds::PartsOf(vent,5)&&!ds::PartsOf(vent,5)->done);  // a vent cover's own way is a beat
         assert(!ds::PartsOf(cut,1)&&!ds::PartsOf(nullptr,5));
    {   // the self-destruct module: the lid and its lamps in their order, a rod with each arm, and a rod raised here is not raised again by the beat
     const uint32_t lid[3]={0x3B41266Bu,0x59A677FFu,0xDE8F2077u},arm[3]={0x3B41266Bu,0x59A677FFu,0x50F19E3Eu};const auto* l=ds::PartsOf(lid,3);const auto* a=ds::PartsOf(arm,3);assert(l&&a&&l->since&&a->since);
     float last=0;unsigned lamps=0;for(const auto& p:l->begin)if(p.leaf){assert(p.at>=last&&p.at>0);last=p.at;lamps+=p.pin==ds::kPinLightOn;}assert(lamps==8&&last<=10.f&&ds::SceneInstead(0xDE8F2077u)&&ds::SceneInstead(0xDE8F2077u)->quietMs>12000&&!ds::SceneInstead(0x50F19E3Eu)&&!ds::SceneInstead(0));
     assert(a->begin[0].pin==ds::kPinPlay&&!a->begin[0].at&&a->begin[1].quietMs&&a->begin[1].at>14);      // the lower rod's release unlocks a prompt: not here
     static ds::Raised up;assert(!up.Has(0x822C31F2u,1)&&!up.Has(0,0));up.Add(0x822C31F2u,1);up.Add(0x822C31F2u,1);assert(up.Has(0x822C31F2u,1)&&!up.Has(0x822C31F2u,2)&&up.next==1);
     for(uint32_t i=0;i<ds::Raised::kMost;++i)up.Add(9+i,1);assert(!up.Has(0x822C31F2u,1));up.Clear();assert(!up.Has(9,1));
    }
         for(const auto& c:ds::kCueParts){assert(c.command&&(c.begin[0].leaf||c.step)&&!world_animation::OwnedElsewhere(c.command));
            for(const auto& p:c.begin)assert(!p.leaf||(p.pin&&!(p.leaf==ds::kTorch&&p.pin==ds::kPinPlay)));for(const auto& p:c.end)assert(!p.leaf||p.pin);}}
        {const auto* box=ds::OpeningOf(0x93C659D8u);assert(box&&box==ds::OpeningOf(0xD6692E2Bu)&&!ds::OpeningOf(0)&&!ds::OpeningOf(0xDD86638Cu));   // the Rewire box
         for(const auto& o:ds::kOpenings)assert(o.open&&o.use&&o.part&&o.opened&&o.heard&&!world_animation::OwnedElsewhere(o.open)&&!world_animation::OwnedElsewhere(o.use));
         for(const auto& h:ds::kHeard)assert(h.command&&h.event&&ds::HeardOf(h.command)==h.event&&!ds::OpeningOf(h.command));assert(!ds::HeardOf(0)&&!ds::HeardOf(0x3E26C592u));
         const auto* cover=ds::OpeningOf(0x3E26C592u);const uint32_t in[]={0x2A690B1Cu,0xD8A40C3Bu,0x60B1FD03u,0x3E26C592u};uint32_t node[2],known[2]; // a vent cover
         const uint32_t part[]={0x2A690B1Cu,0xD8A40C3Bu,0x60B1FD03u,0x9FF492C7u};assert(cover&&cover!=box&&!cover->inside&&trigger_policy::PathPair(part,4,known));
         assert(ds::PairAt(in,3,cover->inside,cover->part,node)&&node[0]==known[0]&&node[1]==known[1]&&ds::PartsOf(in,4)&&!ds::PartsOf(in,4)->done);
         assert(ds::OpenHere(false,-1,false)==ds::Open::Start&&ds::OpenHere(false,-1,true)==ds::Open::Own);                                                  // shut: opens, unless its own script does
         assert(ds::OpenHere(false,0,false)==ds::Open::Already&&ds::OpenHere(true,-1,true)==ds::Open::Already);}                                          // never a second time
        for(const auto& d:ds::kDevices)assert(d.start<d.commit&&d.commit<d.final&&d.part&&(!d.propNode||world_animation::PropOfNode(d.propNode)));
        ds::Hold h;h.Begin(m.device,7,ds::Stage::Intro);h.prepared=true;h.Ended(1001);assert(!h.Due(1001+ds::kEndMs-1)&&h.Due(1001+ds::kEndMs)&&!h.Timed());
        h.Begin(m.device,7,ds::Stage::Pull);assert(h.prepared&&!h.Due(9000)&&h.Timed());                // the next stage of the same jack
        h.last=4.2f;assert(!h.Commit()&&ds::EndOf(h.stage,*h.device,h.last)==ds::End::Rest);              // let go: back to rest
        h.last=5.f;assert(h.Commit()&&!h.Commit()&&ds::EndOf(h.stage,*h.device,h.last)==ds::End::Complete&&ds::EndOf(ds::Stage::Quit,*h.device,h.last)==ds::End::Rest);
        h.Begin(m.device,8,ds::Stage::Pull);assert(!h.prepared&&!h.committed&&h.last<0);                 // another one
        const uint32_t crank[]={1257266174u,0x44444444u,0xE0DE15EBu,ds::kCrankBody};const auto c=ds::Find(crank,4);
        assert(c.stage==ds::Stage::Crank&&c.depth==3&&ds::LightsOf(crank[c.depth-1])&&!ds::LightsOf(0x87408619u));
        {const ds::Device* l=nullptr;for(const auto& d:ds::kDevices)if(d.grab==0xE8E0C3A7u)l=&d;                    // a lever's last .9 s
         assert(ds::RunOn(*l,ds::Stage::Pull,2.f,0)==2.f&&ds::RunOn(*l,ds::Stage::Pull,2.f,500)==2.5f&&ds::RunOn(*l,ds::Stage::Pull,2.f,1000)<0);
         assert(ds::RunOn(*l,ds::Stage::Pull,.5f,100)<0&&ds::RunOn(*l,ds::Stage::Quit,2.f,100)<0&&ds::RunOn(*l,ds::Stage::Crank,2.f,100)<0&&ds::RunOn(*m.device,ds::Stage::Pull,11.f,100)<0);
         assert(ds::RunOn(ds::kDevices[3],ds::Stage::Pull,2.f,ds::kRunOnMs)<0);}                                       // never longer than this
        {ds::OwnUse o;assert(!o.Uses(0));o.Press(7,1000);o.Step(false,1000+ds::kOwnStartMs-1);assert(o.Uses(7)&&!o.Uses(8));       // the prompt pressed: holstering
         o.Step(false,1000+ds::kOwnStartMs);assert(!o.Uses(7));                                                       // nothing followed
         o.Press(7,20000);o.Step(true,21000);o.Step(false,21000+ds::kOwnGapMs-1);assert(o.Uses(7));o.Step(true,22500);  // from one animation to the next
         o.Step(false,22500+ds::kOwnGapMs);assert(!o.Uses(7));}
        {   // One prompt for both sides of a door: its keypad, lever and card reader lie in the mechanisms (door 7, TECH_HUB).
            const uint32_t icon[]={0xA0B5789A,0xE8CC8AEE,0x56778EB9,ds::kPanelIcon,ds::kUseIcon};
            const uint32_t keypad[]={0xA0B5789A,0xE8CC8AEE,0x56778EB9,0x22032089,0x97A08BEC},other[]={0xA0B5789A,0xE8CC8AEE,0xB4A90731,0x22032089,0x97A08BEC};
            ds::OwnUse o;o.Scope(icon,5);assert(!o.Covers(keypad,5));o.Press(7,1000);assert(!o.Covers(keypad,5));o.Scope(icon,5);
            assert(o.Covers(keypad,5)&&!o.Covers(other,5)&&!o.Covers(keypad,2)&&!o.Covers(nullptr,5)&&!o.Uses(8));
            const uint32_t box[]={1,2,3,0xA48A9389},in[]={1,2,3,0x9C8B0808},deep[]={1,2,3,4,5};      // a hack box: its keypad one level below, no further
            o.Press(8,1000);assert(!o.Covers(keypad,5));o.Scope(box,4);assert(o.Covers(in,4)&&o.Covers(in,3)&&!o.Covers(deep,5));
            const uint32_t use[]={1,2,9,ds::kUseIcon};o.Press(9,1000);o.Scope(use,4);assert(!o.Covers(in,4));      // some other prompt of the same room
            o.Step(true,2000);o.Step(false,2000+ds::kOwnGapMs);assert(!o.Covers(use,3));}
        {   // A Gameplay/Use lies one level below its device (the save station pressed while the partner's card was in it): that very device only.
            const uint32_t icon[]={1,2,0x7C1C2C1C,0x6F060BF7,ds::kUseIcon},station[]={1,2,0x7C1C2C1C},other[]={1,2,0x7C1C2C1D},room[]={1,2},in[]={1,2,0x7C1C2C1C,9};
            ds::OwnUse o;o.Press(7,1000);o.Scope(icon,5);assert(o.Covers(station,3)&&!o.Covers(other,3)&&!o.Covers(room,2)&&!o.Covers(in,4));
            const uint32_t loose[]={1,2,3,ds::kUseIcon},beside[]={1,2,4};o.Press(8,1000);o.Scope(loose,4);assert(!o.Covers(beside,3)&&!o.Covers(station,3));   // a button in the same room
            const uint32_t wall[]={1,5,0xA4126B28u},hack[]={1,5,6,7},deep[]={1,5,6,7,8};o.Press(9,1000);o.Scope(wall,3);assert(o.Covers(hack,4)&&!o.Covers(deep,5)&&!o.Covers(station,3));
            const uint32_t gen[]={1,4,0x65FD8C1Cu,ds::kUseIcon},lever[]={1,4,3},far[]={1,3,3};o.Press(10,1000);o.Scope(gen,4);assert(o.Covers(lever,3)&&!o.Covers(far,3));
            o.Scope(icon,2);assert(!o.Covers(station,3));}        {   // The tool has just left the partner's copy, and this player presses the same prompt 0.6 s later (TECH_COMMS).
            namespace wa=world_animation;wa::PropTail tail;assert(!tail.Lasts(5));tail.Begin(11,12,7,0xFFFFFF00u);
            assert(tail.Lasts(0xFFFFFF00u+619)&&tail.Ran(0xFFFFFF00u+619)&&!tail.Ran(0xFFFFFF00u+30)&&!tail.Lasts(0xFFFFFF00u+wa::kPropAnswerMs));}
        {   // A device that never began gives its user's controls back; one in use, and a screen that stands open, are left alone.
            namespace oi=own_interaction;oi::Watch w;const uint32_t t=0xFFFFF000u;unsigned freed=0;
            assert(w.See(oi::kHacking,7,false,t)==oi::Step::None);
            for(uint32_t i=0;i<=oi::kStuckMs;i+=100)freed+=w.See(oi::kHacking,7,false,t+i)==oi::Step::Free;
            assert(freed==1&&w.See(oi::kHacking,7,false,t+oi::kStuckMs+100)==oi::Step::None&&w.See(oi::kHacking,7,false,t+2*oi::kStuckMs)==oi::Step::Free);
            w={};for(uint32_t i=0;i<60000;i+=100)assert(w.See(oi::kHacking,7,(i/100)%20!=0,i+1)==oi::Step::None);               // a gap between two of its animations
            w={};unsigned told=0;for(uint32_t i=0;i<60000;i+=100){const auto s=w.See(0x93F931EAu,7,false,i+1);assert(s!=oi::Step::Free);told+=s==oi::Step::Tell;}assert(told==1);
            w={};for(uint32_t i=0;i<60000;i+=100)assert(w.See(oi::kHacking,7+(i/5000),false,i+1)==oi::Step::None);               // another device each time
            w={};for(uint32_t i=0;i<60000;i+=100)assert(w.See(0,0,false,i+1)==oi::Step::None);
            // A save station whose Checkpoint never answers holds its user in the middle of the animation: 20 s, no other device, and not an ordinary use.
            w={};unsigned late=0;for(uint32_t i=0;i<=45000;i+=100)late+=w.See(oi::kStation,7,true,t+i)==oi::Step::Late;assert(late==2);
            w={};for(uint32_t i=0;i<oi::kStationMs;i+=100)assert(w.See(oi::kStation,7,true,t+i)==oi::Step::None);
            w={};for(uint32_t i=0;i<120000;i+=100)assert(w.See(oi::kStation,i%8000<6300?7u:0u,i%8000<6300,t+i)==oi::Step::None);       // used again and again
            w={};for(uint32_t i=0;i<60000;i+=100)assert(w.See(oi::kHacking,7,true,t+i)==oi::Step::None);
            for(const auto& x:oi::kWaysOut)assert(oi::Device(x.interaction)&&x.leaf&&x.pin);}
        ds::Pulls p;unsigned lit=0;float t=0;                // three pulls, .75 -> 1.35 and back, then on to the end
        auto go=[&](float to){while(t<to-.001f||t>to+.001f){t+=t<to?.025f:-.025f;if(p.Step(t))++lit;}};
        go(.75f);assert(lit==0);go(1.35f);assert(lit==1&&p.count==1);go(.75f);go(1.1f);go(.75f);assert(lit==1);go(1.35f);go(.75f);go(1.35f);assert(lit==3);go(2.45f);go(.5f);go(1.35f);assert(lit==3);
        assert(ds::EndOf(ds::Stage::Crank,*c.device,1.35f)==ds::End::Rest&&ds::EndOf(ds::Stage::Crank,*c.device,2.4f)==ds::End::Complete);
    }
    {   // the device's own sounds: once each, at their moment of the use
        namespace ds=device_stages;
        const auto& jack=ds::kDevices[0];const auto& lever=ds::kDevices[1];
        ds::Hold h;assert(!h.SoundDue());
        h.Begin(&jack,7,ds::Stage::Intro);assert(h.SoundDue()==0x0F17616Eu&&!h.SoundDue());h.last=9;assert(!h.SoundDue());       // the pull's time says nothing before the pull
        h.Begin(&jack,7,ds::Stage::Pull);assert(!h.SoundDue());                                                                // the next stage of the same use: not again
        unsigned n=0;for(float t=3;t<15;t+=.03f){h.last=t;while(const auto s=h.SoundDue()){assert(s==0x4D1DF80Bu&&t>=4.61f&&t<4.65f);++n;}}assert(n==1);
        h.last=3.5f;assert(!h.SoundDue());h.last=6;assert(!h.SoundDue());                                                      // eased back and pulled on
        h.Begin(&jack,8,ds::Stage::Intro);assert(h.SoundDue()==0x0F17616Eu);                                                   // another jack
        h={};h.Begin(&jack,7,ds::Stage::Intro);assert(h.SoundDue()==0x0F17616Eu);                                              // the same one, a new use
        h={};h.Begin(&lever,7,ds::Stage::Pull);assert(!h.SoundDue());h.last=.6f;assert(!h.SoundDue());h.last=2.f;assert(h.SoundDue()==0x174CE850u&&!h.SoundDue());   // a late sample skips the moment, not the sound
        h={};h.Begin(&lever,7,ds::Stage::Quit);h.last=2;assert(!h.SoundDue());
        h={};h.Begin(&ds::kDevices[2],7,ds::Stage::Crank);h.last=2;assert(!h.SoundDue());                                       // a crank's go by its pulls
        for(const auto& d:ds::kDevices)for(const auto& x:d.sounds)assert(!x.leaf||x.at<d.final);
        for(const auto& l:ds::kLights)for(unsigned i=0;i<3;++i)assert(l.sound[i]&&l.sound[i]!=l.light[i]&&l.sound[i]!=l.sound[(i+1)%3]);
        // Two players at one device: the own player's use has it to itself, and what the partner's had started is not this one's to stop later.
        ds::OwnUse own;ds::Playing p;assert(p.Start(5,7,own)&&!p.Start(0,7,own)&&!p.Start(5,0,own)&&!p.Cut(8)&&p.Cut(7)==5&&!p.Cut(7));   // cut short: stopped once
        own.Press(7,1000);assert(!p.Start(5,7,own)&&!p.leaf&&p.Start(6,8,own));                                                // at another device it goes on
        p={5,7};assert(p.Cut(7)==5);p={5,7};p.Forget(8);assert(p.leaf==5);p.Forget(7);assert(!p.Cut(7));
        own.Step(true,2000);own.Step(false,2000+ds::kOwnGapMs);assert(p.Start(5,7,own));                                       // it is done with it
    }
    {   // the device's tool: which animation brings which prop, and how long it stays
     const auto* s=wa::PropFor(0x49F62ECFu);assert(s&&!std::strcmp(s->name,"save_terminal")&&s->prop==0x378A8350u);
     assert(wa::PropFor(0xD1714F82u)==wa::PropFor(0xCD3366D8u)&&!std::strcmp(wa::PropFor(0xD1714F82u)->name,"hacking_keypad"));
     assert(!wa::PropFor(0)&&!wa::PropFor(0xDEA3FE2Fu));                       // the crank has no tool
     for(const auto& d:wa::kPropDevices)for(const auto& e:wa::kPropDevices)if(&d!=&e)for(uint32_t c:d.commands)if(c)for(uint32_t x:e.commands)assert(c!=x);
         assert(device_stages::LateMs(0x7DA25CE5u,0x463C7758u)>800&&!device_stages::LateMs(0x7DA25CE5u,0x300D495Eu)&&!device_stages::LateMs(0,0x463C7758u));
    {   // mission 6: the table lets go of the revolver when the hand takes it, and later if nobody sees the hand
        const uint32_t at[]={0x7145F9D6u,0x2A51375Du,0xD774342Eu};const auto* row=device_stages::PartsOf(at,3);const auto* gun=wa::PropFor(0xD774342Eu);
        assert(row&&gun&&row->since&&row->begin[0].leaf==0x23C95415u&&row->begin[0].at<gun->inAt&&gun->inAt-row->begin[0].at<wa::kZoneWaitMs/1000.f+0.01f&&device_stages::LateMs(0x23C95415u,0x463C7758u)>uint32_t(gun->inAt*1000)+500);
        const auto* tool=wa::PropFor(0x2D6DB9DAu);assert(tool&&tool->inAt>0&&tool->inAt<0.2f&&!tool->outAt&&wa::PropOfNode(0xE46F084Eu)==tool);}
    {   // an animation whose Zone only its user loads: it is asked for once more for a while, and nothing else is
        for(const auto& z:wa::kSceneZones){assert(z.command&&z.zone&&wa::ZoneOf(z.command)==z.zone);if(const auto* t=wa::PropFor(z.command))assert(t->inAt>0);for(const auto& o:wa::kSceneZones)assert(&z==&o||(z.command!=o.command&&z.zone!=o.zone));}
        assert(!wa::ZoneOf(0)&&!wa::ZoneOf(0x49F62ECFu)&&!wa::ZoneOf(0x3702D892u)&&!wa::PlaysForBoth(0x2D6DB9DAu,0x1B12AF8Cu));
        wa::BeginAgain b;unsigned n=0;uint32_t t=1000;for(;n<100;++n){b.Ended(7,110,t,wa::kZoneAgainMost);t+=wa::kBeginAgainMs+1;if(!b.Due(7,t))break;}assert(n==wa::kZoneAgainMost);
        b={};n=0;for(;n<100;++n){b.Ended(7,16,t);t+=wa::kBeginAgainMs+1;if(!b.Due(7,t))break;}assert(n==wa::kBeginAgainMost);
        b={};b.Ended(7,4000,t,wa::kZoneAgainMost);assert(!b.Due(7,t+9000));                                  // it played: over is over
        assert(device_stages::LateMs(0x2AB4F7F8u,0x463C7758u)>8000);}
    {const auto* m=wa::PropFor(0xBC53D71Bu);assert(m&&m->inAt==0.87f&&m->outAt==7.47f);}
    for(const uint32_t gun:{0x3CA297CBu,0xEF1E4FF9u,0xD774342Eu}){const auto* g=wa::PropFor(gun);assert(g&&g->inAt>0.5f&&g->outAt>g->inAt+1&&!g->soundIn&&wa::PropOfNode(g->node)==g);}
    const auto* fire=wa::PropFor(0x830A9A37u);assert(fire&&fire->inAt>0.5f&&fire->inAt<0.7f&&!s->inAt&&!s->outAt);      // it lies on its stand until the hand has it
     wa::PropHold h;assert(!h.Due(5));h.Begin(s,0x1F318D6Cu);assert(h.Holds(s,0x1F318D6Cu)&&!h.Holds(s,1)&&!h.Due(10));
     h.Ended(1001);assert(!h.Due(1001+wa::kPropEndMs-1)&&h.Due(1001+wa::kPropEndMs));
     h.Next();assert(!h.Due(9001));h.Ended(9001);h.Ended(9501);assert(h.Due(9001+wa::kPropEndMs));   // a second end does not postpone it
    {wa::PropHold w;w.Begin(s,7);w.Ended(100,true);assert(w.Due(100));w.Next();assert(!w.Due(9000));w.Ended(9000);assert(!w.Due(9001)&&w.Due(9000+wa::kPropEndMs));}   // its work done: at once; let go half way: later
     h.Clear();assert(!h.device&&!h.Due(20000)&&!h.SoundIn()&&!h.SoundOut());
     h.Begin(s,1);assert(!h.SoundOut()&&h.SoundIn()==0xA93F82BEu&&!h.SoundIn()&&h.SoundOut()==0xC052AB65u&&!h.SoundOut());      // in, out, each once
     h.Next();assert(h.SoundIn()==0xA93F82BEu);                                                       // the next save within the prop's stay
     h.Begin(wa::PropFor(0xD1714F82u),1);h.in=false;assert(!h.SoundIn()&&!h.SoundOut());              // a tool without sounds
     assert(wa::SoundOfCue(0xC23091D5u)==0x3765714Cu&&wa::SoundOfCue(0xABCDC492u)==0x271D4F65u&&!wa::SoundOfCue(0)&&!wa::SoundOfCue(0x49F62ECFu));}
    {wa::ClimbEnd e;assert(!e.Due(5));e.Ended(1000);assert(!e.Due(1200));e.Next();assert(!e.Due(9000));   // the next rung came
     e.Ended(9000);assert(!e.Due(9000+wa::kClimbEndMs-1)&&e.Due(9001+wa::kClimbEndMs)&&!e.Due(20000));}
    {using S=wa::StopStep;assert(wa::AfterStop(0,true,3)==S::Wait&&wa::AfterStop(349,true,3)==S::Wait&&wa::AfterStop(350,true,3)==S::Retire&&wa::AfterStop(9000,true,0)==S::Retire);
     assert(wa::AfterStop(9000,true,wa::kRequestEnded)==S::Wait);                                    // once is enough
     assert(wa::AfterStop(999,false,0)==S::Wait&&wa::AfterStop(1000,false,0)==S::SendAgain);}        // queued: its stop is sent again
}
}
static void TestToolMark(){           // prompt_mark.cpp
    namespace w=aimp::world_animation;assert(w::IsTool(0x928A3A9Fu)&&w::IsTool(0x28FBE98Au)&&!w::IsTool(0)&&!w::IsTool(0x45F7A014u)&&!w::IsTool(0xDFF3D18Eu));   // the hacking tool and the keycard; not the wall unit beside them, not the node
}
int main(){TestToolMark();Look();Lean();Falls();Ducks();Carried();Pinned();Crouched();Held();Steadied();Fingers();ReachesFor();Passed();OwnActions();SlotRequests();Playing();std::puts("copy_pose ok");return 0;}
