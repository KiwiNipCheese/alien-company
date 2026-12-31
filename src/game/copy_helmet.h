#pragma once
#include "game/copy_pose.h"

// The partner in the space suit: its helmet is part of the chest, her head is not. Crouched the body leans 50 degrees and more while the face looks ahead: the back of her head
// stood out of the helmet behind (suit_crouch_back). So the crouched torso comes up, as one does who sees through a helmet, and in every pose the head
// stays where the helmet has room for it: turned back 8 degrees the cap shows in the opening behind, 20 aside and 11 forward nothing does (the packed mesh drawn from behind
// and beside, offline), and its joint stays at its place in the suit. The suited body alone, drawn alone.
namespace aimp::copy_helmet {
namespace cp=copy_pose;using bones::Trs;
constexpr float kLean=0.15f,kRaise=0.95f;               // how far the crouched chest may lean, and the most it is raised by
struct Room {float free,more;};                         // as it is up to `free`, then less and less, never past free+more; radians
constexpr Room kBack{0.045f,0.045f},kAhead{0.13f,0.07f},kAside{0.24f,0.12f},kTilt{0.09f,0.06f};
inline float Within(const Room& r,float v){const float a=std::fabs(v);return a<=r.free?v:std::copysign(r.free+r.more*(1-std::exp(-(a-r.free)/r.more)),v);}
struct Rig {
    int chest=-1,neck=-1,head=-1,spine[3]={-1,-1,-1};float up[3]{},side[3]{},ahead[3]{};Trs neckOn,headOn;bool ok=false;      // the chest's own axes that point up, to the side (x) and ahead, standing; the two joints seen from the chest
    void Make(unsigned count,const int16_t* parents,const Trs* reference,int chest_,int neck_,int head_,const int spine_[3]){
        ok=false;chest=chest_;neck=neck_;head=head_;for(unsigned i=0;i<3;++i)spine[i]=spine_[i];
        const auto in=[&](int b){return b>=0&&unsigned(b)<count;};if(!in(chest)||!in(neck)||!in(head)||!in(spine[0])||!in(spine[1])||!in(spine[2]))return;
        const auto from=[&](int bone,Trs& out){int chain[16];unsigned n=0;for(int b=bone;b!=chest;b=parents[b]){if(b<0||n==16)return false;chain[n++]=b;}out=reference[chain[--n]];while(n)out=bones::Compose(out,reference[chain[--n]]);return bones::Valid(out);};
        if(!from(neck,neckOn)||!from(head,headOn))return;
        float turn[4]={0,0,0,1};int chain[32];unsigned n=0;for(int b=chest;b>=0&&n<32;b=parents[b])chain[n++]=b;while(n){float t[4];bones::Mul(turn,reference[chain[--n]].q,t);for(unsigned j=0;j<4;++j)turn[j]=t[j];}
        float undo[4];cp::Inverse(turn,undo);const float x[3]={-1,0,0},y[3]={0,1,0},z[3]={0,0,1};bones::Rotate(undo,x,side);bones::Rotate(undo,z,up);bones::Rotate(undo,y,ahead);ok=true;      // the skeleton's own pose has z up and looks along y (copy_pose.h ChestAhead)
    }
};
// How far the chest leans forward, radians.
inline float Lean(const Rig& r,const Trs* pose){float v[3];bones::Rotate(pose[r.chest].q,r.up,v);return std::atan2(v[2],v[1]);}
// The torso of a crouched body. weight 0: not a bit changes.
inline void Raise(const Rig& r,Trs* pose,unsigned count,const int16_t* parents,float weight){
    if(!r.ok||!(weight>0))return;const float by=cp::Clamp(Lean(r,pose)-kLean,0,kRaise)*cp::Clamp(weight,0,1);if(!(by>0.001f))return;
    float q[4];cp::AxisQuat(0,-by/3,q);for(const int b:r.spine)cp::Turn(pose,count,parents,b,q);
}
// How far the head is turned out of the helmet, radians.
inline float Off(const Rig& r,const Trs* pose,float turn[4]){
    const auto fixed=bones::Compose(pose[r.chest],r.headOn);float undo[4];cp::Inverse(fixed.q,undo);bones::Mul(pose[r.head].q,undo,turn);if(turn[3]<0)for(unsigned j=0;j<4;++j)turn[j]=-turn[j];
    return 2*std::acos(cp::Clamp(turn[3],0,1));
}
// Last of all: the head stays in the helmet. By the chest's own axes, so it is the same however the body leans.
inline void Keep(const Rig& r,Trs* pose,unsigned count,const int16_t* parents){
    if(!r.ok)return;float turn[4];const float off=Off(r,pose,turn),s=std::sin(off*0.5f);float way[3]{};if(s>1e-5f)for(unsigned j=0;j<3;++j)way[j]=turn[j]/s*off;
    float x[3],y[3],z[3];bones::Rotate(pose[r.chest].q,r.side,x);bones::Rotate(pose[r.chest].q,r.up,y);bones::Rotate(pose[r.chest].q,r.ahead,z);const auto along=[&](const float a[3]){return way[0]*a[0]+way[1]*a[1]+way[2]*a[2];};
    const float nod=along(x),kept[3]={Within(nod<0?kBack:kAhead,nod),Within(kAside,along(y)),Within(kTilt,along(z))};float to[3];for(unsigned j=0;j<3;++j)to[j]=x[j]*kept[0]+y[j]*kept[1]+z[j]*kept[2];      // about x: ahead and down is more, back is less
    const auto part=[&](float share,float out[4]){const float a=cp::Length(to)*share,n=a>1e-6f?std::sin(a*0.5f)/cp::Length(to):0;for(unsigned j=0;j<3;++j)out[j]=to[j]*n;out[3]=std::cos(a*0.5f);};
    const auto bring=[&](int bone,const float want[4],const float at[3]){      // the bone and all below it
        const float d[3]={at[0]-pose[bone].t[0],at[1]-pose[bone].t[1],at[2]-pose[bone].t[2]};float undo[4],by[4];cp::Inverse(pose[bone].q,undo);bones::Mul(want,undo,by);cp::Turn(pose,count,parents,bone,by);
        bool below[bones::MaxBones]{};for(unsigned i=unsigned(bone);i<count;++i){below[i]=int(i)==bone||(parents[i]>=0&&below[parents[i]]);if(below[i])for(unsigned j=0;j<3;++j)pose[i].t[j]+=d[j];}};
    const auto neck=bones::Compose(pose[r.chest],r.neckOn),head=bones::Compose(pose[r.chest],r.headOn);float some[4],want[4],d[3],on[3],at[3];
    part(0.45f,some);bones::Mul(some,neck.q,want);bring(r.neck,want,neck.t);for(unsigned j=0;j<3;++j)d[j]=head.t[j]-neck.t[j];bones::Rotate(some,d,on);for(unsigned j=0;j<3;++j)at[j]=neck.t[j]+on[j];
    part(1,some);bones::Mul(some,head.q,want);bring(r.head,want,at);
}
}
