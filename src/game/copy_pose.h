#pragma once
#include "net/bone_pose.h"
#include <cstdint>
#include <string>

// The partner's look and lean on a full body (full_player_appearance.h), bent into the finished pose just before it is
// drawn (clone_pose.cpp ProcessPose). Retail shows a player's look through PERSISTENT_ACT_LOOK_AT_FP, whose "pitch" and
// "roll" inputs (humanoid +1C4/+1C8, degrees) move the first-person arm rig; retargeted to a full human skeleton "pitch"
// shakes the head and "roll" stretches the neck (twin partner_head_probe), and a lean is a
// camera only. So the copy's tree gets neither, and here the neck and head nod and the spine bends sideways.
namespace aimp {
struct CopyPoseTargets {float pitch=0,lean=0;bool leaning=false;bool pin=true;bool hands[2]={false,false};bool item=false;bool leftHolds=false;uintptr_t own=0;bool kept=false;float duck=0;bool inVent=false,crouched=false,grabbed=false,free=false;bool gun=false;uint32_t slot=0;float beside=0;};   // pitch: radians, up positive; lean: -1 left .. 1 right;
                                        // inVent, crouched: its owner's (copy_body.h Crawler);
                                        // duck: metres its owner's eye is lower than crouched (copy_duck.h);
                                        // gun: a gun is up, slot: which (copy_aim.h); beside: the look against its owner's own heading, radians;
                                        // pin: arms at their joints; hands: the left/right hand holds or works something
// Game thread, once per update of the copy's head phase. False: this body has no such skeleton (leave the tree's inputs).
bool CopyPosePublish(uintptr_t base,uintptr_t body,const CopyPoseTargets& targets,uint32_t now);
void CopyPoseForget();
// The partner went down ([net] spectate): its body falls on its back and stays there until `down` is false. `spin`: how far it
// turns on the way (radians), so that it falls where there is room. Nothing native dies: retail's death would end the copy.
void CopyPoseFall(uintptr_t body,bool down,float spin,uint32_t now);
// Render pose consumer (any animation worker; branch: which of its two fetches): the bent pose, or `array` itself.
uintptr_t CopyPoseProcess(uintptr_t pose,uintptr_t array,unsigned branch);
// The animation channel an item in this body's hand is placed by (3B4E0B): the drawn body's for the partner's full body.
int CopyPoseItemChannel(uintptr_t body,int channel);
// ... and that bone's world matrix (rows: axes, position) moved along with the bend, lean or fall of the drawn pose. Only to place the
// item: the gun layer asks for the same matrix as the goal of the hands, and with the bend in it they sank a little more every frame.
void CopyPoseItem(uintptr_t body,int bone,float matrix[16]);
// The chest bone as drawn last, in the body's own space: only while the partner wears the space suit (copy_visor.h).
bool CopyPoseTorso(uintptr_t body,float t[3],float q[4],float head[3],uint32_t& age);      // head: that joint, to say how far the glass is from it
std::string CopyPoseJson();
// The owner's hands as its own body draws them (model space: left x y z, right x y z). Any thread; false: not readable.
bool CopyPoseOwnHands(uintptr_t base,uintptr_t own,float hands[6]);
// Game thread, every step of an authored animation on the partner: its owner's hands (null: none), held for a moment.
void CopyPoseOwnerHands(uintptr_t body,const float* hands,uint32_t now);
// The whole body for a device, a vent, a cupboard ([spawn] remote_device_body, copy_body.h). The authored animation the partner is in: its
// command, time and length in seconds, every update of it (any thread).
void CopyBodyClip(uintptr_t body,uint32_t leaf,uint32_t grab,float time,float length,uint32_t now);      // grab: the part of the script the animation belongs to
// Its owner opened a container, or is through with it (container_doors.cpp).
void CopyBodySearch(uintptr_t body,bool open,bool emptied,uint32_t now);
// When the partner's feet come down, for whoever makes something of it (footstep sounds). Worked out on the game thread once per frame from
// the pose the engine has for it, drawn or not, and whatever [spawn] remote_life says. count: footfalls so far, left and right; atMs: the last one's
// time by QueryPerformanceCounter, milliseconds; world: where; speed: of the body then, m/s; standing: the body stood (a settling foot, no
// step). turns: steps on the spot of a turning body, only while they are drawn (remote_life has 2). Any thread.
struct CopyFootPlants {uint32_t count[2]{},turns[2]{};double atMs[2]{};float world[2][3]{};float speed[2]{};bool standing[2]{},crouched=false;uintptr_t body=0;};
CopyFootPlants CopyPoseFootPlants();
void CopyGaitForce(int on);           // twin only (twin-animate:gait0|1): copy_gait.h off, on; 2: its last steps to a file; -1: the setting
void CopyPoseLog();
void CopyPoseTape(bool on);           // twin only (twin-animate:tape1|0): copy_tape.h
void CopyWorkForce(int on);            // twin only (twin-animate:work<0|1>): [spawn] remote_device_steps (copy_work.h)
bool CopyWorkKnows(uint32_t leaf);          // an animation whose legs and free arm are remade by its own name (copy_work.h)
void CopyFeetForce(int on);            // twin only (twin-animate:feet<0|1>): [spawn] remote_device_feet
void CopyAimForce(int on);             // twin only (twin-animate:aim<0|1>): [spawn] remote_aim_follow (copy_aim.h); -1: the setting
void CopyLifeForce(int parts);         // twin only (twin-animate:life<n>): this sum of copy_life.h's parts; -1: the setting
// Twin only (twin-animate:body0|body1|body2): off, on, on and crawling wherever its owner crouches. For pictures side by side.
void CopyBodyForce(int mode);
// Twin only: the skeletons of the own player and the copy (rest pose, clip, as drawn) to the log; the grip peaks from zero.
void CopyPoseDump(uintptr_t base,uintptr_t own);
void CopyPoseGripReset();

namespace copy_pose {
constexpr unsigned MaxPivots=6;
struct Pivot {int bone=-1;float pitch=0,lean=0,aim=0;};     // shares of the whole angle; aim: of what the trunk gives while a gun is up (copy_aim.h)
// Angles the neck can make: a player looks 76 degrees up and down.
constexpr uint32_t kFallMs=850,kLieMs=2600;           // the fall; from the blow until the body is taken away
struct Limbs {int thigh[2]={-1,-1},calf[2]={-1,-1},arm[2]={-1,-1};};
// A world matrix rigidly tied to a bone, after that bone went from `before` to `after` in model space.
inline void Carry(const bones::Trs& before,const bones::Trs& after,const float root[3],float yaw,float m[16]){
    const float out[4]={0,std::sin(yaw*0.5f),0,std::cos(yaw*0.5f)},in[4]={0,-out[1],0,out[3]},undo[4]={-before.q[0],-before.q[1],-before.q[2],before.q[3]};
    float turn[4];bones::Mul(after.q,undo,turn);
    for(unsigned row=0;row<4;++row){
        float v[3]={m[row*4],m[row*4+1],m[row*4+2]},a[3],b[3];
        if(row==3)for(unsigned j=0;j<3;++j)v[j]-=root[j];
        bones::Rotate(in,v,a);if(row==3)for(unsigned j=0;j<3;++j)a[j]-=before.t[j];
        bones::Rotate(turn,a,b);if(row==3)for(unsigned j=0;j<3;++j)b[j]+=after.t[j];
        bones::Rotate(out,b,v);for(unsigned j=0;j<3;++j)m[row*4+j]=v[j]+(row==3?root[j]:0.f);
    }
}
constexpr float kLowHold=0.06f,kFarHold=0.09f;          // an item before a leaning body: this much lower and farther than before an upright one
constexpr float kPitchShare=0.65f,kPitchUp=0.85f,kPitchDown=0.75f,kLean=0.38f;
inline float Clamp(float v,float low,float high){return v<low?low:v>high?high:v;}
inline void AxisQuat(unsigned axis,float angle,float q[4]){q[0]=q[1]=q[2]=0;q[axis]=std::sin(angle*0.5f);q[3]=std::cos(angle*0.5f);}
inline void Turn(bones::Trs* out,unsigned count,const int16_t* parents,int at,const float q[4]){
    if(at<0||unsigned(at)>=count)return;
    const float origin[3]={out[at].t[0],out[at].t[1],out[at].t[2]};bool below[bones::MaxBones]{};
    for(unsigned i=unsigned(at);i<count;++i){
        below[i]=i==unsigned(at)||(parents[i]>=0&&below[parents[i]]);if(!below[i])continue;
        float d[3],r[3],turned[4];for(unsigned j=0;j<3;++j)d[j]=out[i].t[j]-origin[j];
        bones::Rotate(q,d,r);bones::Mul(q,out[i].q,turned);
        for(unsigned j=0;j<3;++j)out[i].t[j]=origin[j]+r[j];
        for(unsigned j=0;j<4;++j)out[i].q[j]=turned[j];
    }
}
// 0 standing .. 1 on its back: the knees give first, then the whole body goes over its heels like a pole let go.
inline void Fall(bones::Trs* out,unsigned count,const int16_t* parents,const Limbs& limbs,float progress,float spin){
    const float p=Clamp(progress,0,1),knees=Clamp(p*2.2f,0,1),over=p*p,tilt=-1.50f*over;float q[4];
    for(unsigned s=0;s<2;++s){const float bend=s?0.75f:1.f;
        AxisQuat(0,-0.55f*knees*bend,q);Turn(out,count,parents,limbs.thigh[s],q);
        AxisQuat(0,0.95f*knees*bend,q);Turn(out,count,parents,limbs.calf[s],q);
        AxisQuat(2,(s?1.f:-1.f)*0.45f*over,q);Turn(out,count,parents,limbs.arm[s],q);}
    float tip[4],turn[4],all[4];AxisQuat(0,tilt,tip);AxisQuat(1,spin*Clamp(p*1.5f,0,1),turn);bones::Mul(turn,tip,all);
    const float drop=0.10f*knees*(1-over),lift=0.16f*over;
    for(unsigned i=0;i<count;++i){float r[3],t[4];bones::Rotate(all,out[i].t,r);bones::Mul(all,out[i].q,t);
        for(unsigned j=0;j<3;++j)out[i].t[j]=r[j];out[i].t[1]+=lift-drop;
        for(unsigned j=0;j<4;++j)out[i].q[j]=t[j];}
}
// Under a low table (copy_duck.h): it kneels down, sits on its heels and bows until its head joint is `headY` above the floor (a
// player's eye and a full body's head joint are at the same height in every stance, within 6 cm), looking ahead. The feet's steps in
// the clip lift the knees. Model space, metres: x lateral, y up, z forward.
constexpr float kSitM=0.21f,kKneeM=0.07f,kAnkleM=0.08f,kKneelM=0.30f,kDuckHeadM=0.02f;   // hips, knees, ankles above the floor; this much of a bow for all of it
struct Low {int hips=-1,spine=-1,neck=-1,head=-1,foot[2]={-1,-1},toe[2]={-1,-1};
    bool Whole(const Limbs& l) const {return hips>=0&&spine>hips&&neck>spine&&head>neck&&l.thigh[0]>hips&&l.thigh[1]>hips&&l.calf[0]>l.thigh[0]&&l.calf[1]>l.thigh[1]&&foot[0]>l.calf[0]&&foot[1]>l.calf[1]&&toe[0]>foot[0]&&toe[1]>foot[1];}};
inline float Length(const float v[3]){return std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);}
inline void Between(const float a[3],const float b[3],float q[4]);
inline void PointAt(bones::Trs* out,unsigned count,const int16_t* parents,int at,int child,const float to[3]){      // the bone turned so that its child lies towards `to`
    float now[3],want[3],q[4];for(unsigned j=0;j<3;++j){now[j]=out[child].t[j]-out[at].t[j];want[j]=to[j]-out[at].t[j];}
    Between(now,want,q);Turn(out,count,parents,at,q);
}
inline void Duck(bones::Trs* out,unsigned count,const int16_t* parents,const Limbs& l,const Low& b,float headY){
    if(!b.Whole(l)||!std::isfinite(headY))return;const float over=out[b.head].t[1]-headY;if(over<0.01f)return;
    float k=Clamp(over/kKneelM,0,1);k=k*k*(3-2*k);
    float knee[2][3],ankle[2][3],toe[2][3];
    for(unsigned s=0;s<2;++s)for(unsigned j=0;j<3;++j){knee[s][j]=out[l.calf[s]].t[j];ankle[s][j]=out[b.foot[s]].t[j];toe[s][j]=out[b.toe[s]].t[j];}
    const float sit=Clamp(out[b.hips].t[1]-kSitM,0,1)*k;bool below[bones::MaxBones]{};
    for(unsigned i=unsigned(b.hips);i<count;++i){below[i]=i==unsigned(b.hips)||(parents[i]>=0&&below[parents[i]]);if(below[i])out[i].t[1]-=sit;}
    // The bow, from the hips and the waist; neck and head give most of it back, so that it looks ahead. Each round corrects the last.
    for(unsigned round=0;round<6;++round){
        const float* p=out[b.spine].t;const float up=out[b.head].t[1]-p[1],ahead=out[b.head].t[2]-p[2],r=std::sqrt(up*up+ahead*ahead);if(r<0.1f)break;
        const float bow=std::acos(Clamp((headY-p[1])/r,-0.98f,0.98f))-std::atan2(ahead,up);if(std::fabs(bow)<0.004f)break;
        float q[4];AxisQuat(0,bow*0.35f,q);Turn(out,count,parents,b.hips,q);AxisQuat(0,bow*0.65f,q);Turn(out,count,parents,b.spine,q);
        AxisQuat(0,-bow*0.35f,q);Turn(out,count,parents,b.neck,q);AxisQuat(0,-bow*0.45f,q);Turn(out,count,parents,b.head,q);
    }
    const float middle=(ankle[0][2]+ankle[1][2])*0.5f;
    for(unsigned s=0;s<2;++s){
        const float side=out[l.thigh[s]].t[0]<out[l.thigh[1-s]].t[0]?-1.f:1.f;const float* h=out[l.thigh[s]].t;float t[3],c[3],to[3];
        for(unsigned j=0;j<3;++j){t[j]=out[l.calf[s]].t[j]-h[j];c[j]=out[b.foot[s]].t[j]-out[l.calf[s]].t[j];}
        const float thigh=Length(t),calf=Length(c),down=h[1]-kKneeM,step=Clamp((ankle[s][2]-middle)*0.5f,-0.12f,0.12f);
        const float lift=step>0?step*0.9f:0;                       // it crawls: the knee whose foot steps ahead comes off the floor
        const float on[3]={h[0]+side*0.07f,kKneeM+lift,h[2]+std::sqrt(Clamp(thigh*thigh-(down-lift)*(down-lift),0.01f,1))};
        for(unsigned j=0;j<3;++j)to[j]=knee[s][j]+(on[j]-knee[s][j])*k;PointAt(out,count,parents,l.thigh[s],l.calf[s],to);
        const float* n=out[l.calf[s]].t;const float back[3]={n[0]-side*0.03f,kAnkleM,n[2]-calf};
        for(unsigned j=0;j<3;++j)to[j]=ankle[s][j]+(back[j]-ankle[s][j])*k;PointAt(out,count,parents,l.calf[s],b.foot[s],to);
        const float* f=out[b.foot[s]].t;const float tip[3]={f[0],f[1]-0.04f,f[2]-0.16f},clip[3]={f[0]+toe[s][0]-ankle[s][0],f[1]+toe[s][1]-ankle[s][1],f[2]+toe[s][2]-ankle[s][2]};
        // Half way the foot would stand on its toes in the floor: it turns over sideways above it.
        float d[3];for(unsigned j=0;j<3;++j)d[j]=clip[j]+(tip[j]-clip[j])*k-f[j];const float sole=Length(d),least=0.01f-f[1];float full[3];for(unsigned j=0;j<3;++j)full[j]=out[b.toe[s]].t[j]-f[j];
        const float foot=Length(full);if(sole>1e-3f)for(auto& v:d)v*=foot/sole;
        if(d[1]<least){d[1]=least<0?least:0;const float flat=std::sqrt(Clamp(foot*foot-d[1]*d[1],0,1)),is=std::sqrt(d[0]*d[0]+d[2]*d[2]);
            if(is>0.02f){d[0]*=flat/is;d[2]*=flat/is;}else{d[0]=side*flat;d[2]=0;}}
        for(unsigned j=0;j<3;++j)to[j]=f[j]+d[j];PointAt(out,count,parents,b.foot[s],b.toe[s],to);
    }
}
// The fingers. Ripley's finger bones and a full body's lie in the same places at rest but are rolled 90 degrees against each other
// about their own axis. The engine carries a finger's change from rest over, and for the clips that hold something about the
// wrong axis: with ro/rc a bone's rest under its parent on Ripley's and on this skeleton, d the change it makes of it here
// (rc^-1 * now), the change of Ripley's is X d X^-1 with X = ro rc^-1; for the empty hand's clips it is d itself. Measured on the
// owner's own hands at the same moment, 168 joints, 0.2 degrees (twin partner_hands).
// Ripley's finger is then this one's: Dp^-1 * (ro * change) * Db, D = the two rests against each other in the hand's frame.
struct Finger {int bone=-1;bool base=false;float ro[4]{},rc[4]{},dp[4]{},db[4]{};};
constexpr unsigned MaxFingers=15;
struct Hand {Finger fingers[MaxFingers];unsigned count=0;};
inline void Inverse(const float q[4],float out[4]){for(unsigned j=0;j<3;++j)out[j]=-q[j];out[3]=q[3];}
inline void Blend(const float a[4],const float b[4],float w,float out[4]){
    float dot=0;for(unsigned j=0;j<4;++j)dot+=a[j]*b[j];const float s=dot<0?-1.f:1.f;float n=0;
    for(unsigned j=0;j<4;++j){out[j]=a[j]*(1-w)+s*b[j]*w;n+=out[j]*out[j];}n=std::sqrt(n);for(unsigned j=0;j<4;++j)out[j]=n>1e-6f?out[j]/n:(j==3?1.f:0.f);
}
// Pairs the bones under this skeleton's hand with Ripley's by name; empty when nothing is rolled (a first-person body).
inline void Fingers(Hand& out,int hand,unsigned count,const int16_t* parents,const uint32_t* names,const bones::Trs* rest,
                    unsigned ownCount,const int16_t* ownParents,const uint32_t* ownNames,const bones::Trs* ownRest){
    out={};if(hand<0)return;const auto own=[&](uint32_t name){for(unsigned i=0;i<ownCount;++i)if(ownNames[i]==name)return int(i);return -1;};
    static thread_local float here[bones::MaxBones][4],there[bones::MaxBones][4];static thread_local bool known[bones::MaxBones];
    for(auto& k:known)k=false;known[hand]=true;for(unsigned j=0;j<4;++j)here[hand][j]=there[hand][j]=j==3;
    bool rolled=false;
    for(unsigned i=unsigned(hand)+1;i<count&&out.count<MaxFingers;++i){
        const int p=parents[i];if(p<0||!known[p])continue;const int o=own(names[i]);
        if(o<0||ownParents[o]<0||ownNames[ownParents[o]]!=names[p]||!bones::Valid(rest[i])||!bones::Valid(ownRest[o]))continue;
        known[i]=true;bones::Mul(here[p],rest[i].q,here[i]);bones::Mul(there[p],ownRest[o].q,there[i]);
        auto& f=out.fingers[out.count++];f.bone=int(i);f.base=p==hand;for(unsigned j=0;j<4;++j){f.ro[j]=ownRest[o].q[j];f.rc[j]=rest[i].q[j];}
        float u[4];Inverse(there[p],u);bones::Mul(u,here[p],f.dp);Inverse(there[i],u);bones::Mul(u,here[i],f.db);
        if(std::fabs(f.db[3])<0.9f)rolled=true;
    }
    if(!rolled)out.count=0;
}
// Which way the engine carried this hand's pose over: 1 as for a held item, 0 as for an empty hand, -1 the pose does not say.
// Finger bases bend about z on Ripley's; turned over by the held conversion it is y.
inline int Carried(const Hand& h,const bones::Trs* pose,const int16_t* parents){
    float y=0,z=0;for(unsigned k=0;k<h.count;++k){const auto& f=h.fingers[k];if(!f.base||std::fabs(f.db[3])>0.9f)continue;
        const auto l=bones::Relative(pose[parents[f.bone]],pose[f.bone]);float u[4],d[4];Inverse(f.rc,u);bones::Mul(u,l.q,d);y+=std::fabs(d[1]);z+=std::fabs(d[2]);}
    if(y+z<0.05f)return -1;const float share=y/(y+z);return share>0.6f?1:share<0.35f?0:-1;
}
// held: 0 .. 1, the conversion to undo.
inline void Straighten(bones::Trs* out,const int16_t* parents,const bones::Trs* clip,const Hand& h,float held){
    for(unsigned k=0;k<h.count;++k){const auto& f=h.fingers[k];const int p=parents[f.bone];
        auto l=bones::Relative(clip[p],clip[f.bone]);float u[4],d[4],x[4],a[4],b[4],change[4],e[4];
        Inverse(f.rc,u);bones::Mul(u,l.q,d);bones::Mul(f.ro,u,x);bones::Mul(x,d,a);Inverse(x,b);bones::Mul(a,b,e);Blend(d,e,held,change);
        bones::Mul(f.ro,change,a);Inverse(f.dp,u);bones::Mul(u,a,b);bones::Mul(b,f.db,l.q);out[f.bone]=bones::Compose(out[p],l);}
}
// The arms. The first-person clips are made for a rig whose whole arm set hangs under the camera: played on a full body they
// move its arm bones off the joints. Pin puts every bone of an arm back at its joint (the skeleton's own offset from its
// parent) and keeps the clip's rotations; `reach` (0..1) then bends shoulder and elbow so that the hand goes where the clip
// has it, as far as the arm is long: for a hand that holds or works something.
struct Arm {int shoulder=-1,arm=-1,fore=-1,hand=-1,weapon=-1;bool Whole() const {return shoulder>=0&&arm>shoulder&&fore>arm&&hand>fore;}};
inline void Between(const float a[3],const float b[3],float q[4]){     // the rotation that takes direction a to direction b
    const float la=Length(a),lb=Length(b);q[0]=q[1]=q[2]=0;q[3]=1;if(la<1e-5f||lb<1e-5f)return;
    const float dot=(a[0]*b[0]+a[1]*b[1]+a[2]*b[2])/(la*lb);
    if(dot<-0.9999f){const float x=std::fabs(a[0])/la<0.8f?1.f:0.f,axis[3]={x,1-x,0};
        float c[3]={a[1]*axis[2]-a[2]*axis[1],a[2]*axis[0]-a[0]*axis[2],a[0]*axis[1]-a[1]*axis[0]};const float n=Length(c);for(unsigned j=0;j<3;++j)q[j]=c[j]/n;q[3]=0;return;}
    q[0]=(a[1]*b[2]-a[2]*b[1])/(la*lb);q[1]=(a[2]*b[0]-a[0]*b[2])/(la*lb);q[2]=(a[0]*b[1]-a[1]*b[0])/(la*lb);q[3]=1+dot;
    const float n=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);for(unsigned j=0;j<4;++j)q[j]/=n;
}
// How far two bones that belong together are from their relation in the clip: metres and degrees, in the frame of `a`.
inline void Parted(const bones::Trs& a,const bones::Trs& b,const bones::Trs& clipA,const bones::Trs& clipB,float out[2]){
    const auto now=bones::Relative(a,b),want=bones::Relative(clipA,clipB);float d[3],dot=0;
    for(unsigned j=0;j<3;++j)d[j]=now.t[j]-want.t[j];for(unsigned j=0;j<4;++j)dot+=now.q[j]*want.q[j];
    out[0]=Length(d);dot=std::fabs(dot);out[1]=dot>=1?0:2*std::acos(dot)*57.29578f;
}
// Distance of each joint of an arm (shoulder, arm, forearm, hand) from where the skeleton has it under its parent.
inline void Gaps(const bones::Trs* pose,const int16_t* parents,const bones::Trs* reference,const Arm& a,float out[4]){
    const int at[4]={a.shoulder,a.arm,a.fore,a.hand};
    for(unsigned j=0;j<4;++j){out[j]=0;if(!a.Whole())continue;const auto want=bones::Compose(pose[parents[at[j]]],reference[at[j]]);
        float d[3];for(unsigned k=0;k<3;++k)d[k]=pose[at[j]].t[k]-want.t[k];out[j]=Length(d);}
}
// All arms at their joints, rotations of the clip.
inline void Attach(bones::Trs* out,unsigned count,const int16_t* parents,const bones::Trs* reference,const Arm& a,const bones::Trs* clip){
    if(!a.Whole())return;bool below[bones::MaxBones]{};
    for(unsigned i=unsigned(a.shoulder);i<count;++i){
        below[i]=i==unsigned(a.shoulder)||(parents[i]>=0&&below[parents[i]]);if(!below[i])continue;
        if(!bones::Valid(clip[i])||!bones::Valid(clip[parents[i]]))continue;
        auto local=bones::Relative(clip[parents[i]],clip[i]);
        if(int(i)!=a.weapon&&bones::Valid(reference[i]))for(unsigned j=0;j<3;++j)local.t[j]=reference[i].t[j];   // how an item lies in the hand is the clip's
        out[i]=bones::Compose(out[parents[i]],local);
    }
}
inline float Reach(const bones::Trs* out,const Arm& a){float u[3],f[3];for(unsigned j=0;j<3;++j){u[j]=out[a.fore].t[j]-out[a.arm].t[j];f[j]=out[a.hand].t[j]-out[a.fore].t[j];}
    return (Length(u)+Length(f))*0.985f;}
// Two-bone: upper arm and forearm turned so that the hand is at `goal` with the rotation `turn`; the elbow stays on the side of `elbow`.
inline void Solve(bones::Trs* out,unsigned count,const int16_t* parents,const Arm& a,const float goal[3],const float elbow[3],const float handTurn[4]){
    const float* s=out[a.arm].t;float u[3],f[3],d[3],p[3];
    for(unsigned j=0;j<3;++j){u[j]=out[a.fore].t[j]-s[j];f[j]=out[a.hand].t[j]-out[a.fore].t[j];d[j]=goal[j]-s[j];p[j]=elbow[j]-s[j];}
    const float lu=Length(u),lf=Length(f);float l=Length(d);if(lu<1e-4f||lf<1e-4f||l<1e-4f)return;
    const float far_=(lu+lf)*0.999f,near_=std::fabs(lu-lf)*1.02f+0.01f,dist=Clamp(l,near_,far_);for(auto& v:d)v/=l;
    const float along=(lu*lu-lf*lf+dist*dist)/(2*dist),off=std::sqrt(Clamp(lu*lu-along*along,0,1));
    const float dot=p[0]*d[0]+p[1]*d[1]+p[2]*d[2];for(unsigned j=0;j<3;++j)p[j]-=dot*d[j];
    float n=Length(p);if(n<1e-3f){p[0]=-d[0]*d[1];p[1]=1-d[1]*d[1];p[2]=-d[2]*d[1];for(auto& v:p)v=-v;n=Length(p);}   // no side: down
    float e[3],q[4];for(unsigned j=0;j<3;++j)e[j]=along*d[j]+off*(n>1e-5f?p[j]/n:0);
    Between(u,e,q);Turn(out,count,parents,a.arm,q);
    float f2[3],g[3];for(unsigned j=0;j<3;++j){f2[j]=out[a.hand].t[j]-out[a.fore].t[j];g[j]=out[a.arm].t[j]+d[j]*dist-out[a.fore].t[j];}
    Between(f2,g,q);Turn(out,count,parents,a.fore,q);
    if(!handTurn)return;                       // the hand keeps its angle to the forearm
    const float undo[4]={-out[a.hand].q[0],-out[a.hand].q[1],-out[a.hand].q[2],out[a.hand].q[3]};bones::Mul(handTurn,undo,q);Turn(out,count,parents,a.hand,q);
}
// The hand of an authored animation goes where its owner's is (the hand as its owner's own body draws it, sent with the World
// cue): the first-person clip on the partner's full body puts it 6-9 cm elsewhere (twin device_hands_terminal: the right hand 7 cm higher at the save terminal's card slot). A goal further than kReachForM from the drawn hand is a
// different pose, not the same one on another body: left alone, and less and less from half of that on (a hard edge pulled a hand that swung back past
// an old goal 27 cm for one frame, after two of four uses of a terminal). weight: 0..1. False: nothing to do.
constexpr float kReachForM=0.30f,kReachFullM=0.15f;
inline bool ReachFor(const float hand[3],const float goal[3],float weight,float out[3],const float* moved=nullptr){       // moved: the body was drawn so far from its clip's place, the goal was not
    if(!(weight>0.01f))return false;float d[3];for(unsigned j=0;j<3;++j){if(!std::isfinite(goal[j]))return false;d[j]=goal[j]-hand[j];}
    const float was[3]={d[0]+(moved?moved[0]:0),d[1]+(moved?moved[1]:0),d[2]+(moved?moved[2]:0)},l=Length(was);if(l>kReachForM||Length(d)<0.002f)return false;
    const float k=Clamp((kReachForM-l)/(kReachForM-kReachFullM),0,1),w=Clamp(weight,0,1)*k*k;for(unsigned j=0;j<3;++j)out[j]=hand[j]+d[j]*w;return true;
}
// A free arm hangs by its weight, not by the torso: the first-person rig stays upright when it crouches, a full body bends
// forward and would carry the arms up behind its back. How far an arm is let go, by the lean of the torso (neck over hips).
inline float Hang(const bones::Trs* pose,int hips,int neck){
    if(hips<0||neck<0)return 0;float d[3];for(unsigned j=0;j<3;++j)d[j]=pose[neck].t[j]-pose[hips].t[j];const float l=Length(d);
    if(l<0.05f)return 0;const float w=Clamp((0.95f-d[1]/l)/0.20f,0,1);return w*w*(3-2*w);      // none up to 18 degrees, all from 41
}
// Where it hangs: below and a little before the shoulder, swinging with the other leg. side: -1 left, 1 right (model x).
inline void HangGoal(const bones::Trs* pose,const Arm& a,float side,float reach,float swing,float goal[3],float elbow[3]){
    const float* s=pose[a.arm].t;goal[0]=s[0]+side*0.05f;goal[1]=s[1]-reach*0.80f;goal[2]=s[2]+reach*0.30f+swing;
    if(goal[1]<0.10f)goal[1]=0.10f;
    elbow[0]=s[0]+side*0.14f;elbow[1]=s[1]-reach*0.40f;elbow[2]=s[2]-reach*0.25f;
}
struct Rest {int hips=-1,neck=-1,foot[2]={-1,-1};float ahead[3]={0,1,0};};   // ahead: the axis of the chest (the shoulders' parent) that looks forward, standing
// That axis: up in the skeleton's own pose, which is laid on its back (z up); +z in the game's.
inline void ChestAhead(const int16_t* parents,const bones::Trs* reference,int chest,float ahead[3]){
    ahead[0]=ahead[2]=0;ahead[1]=1;if(chest<0)return;float turn[4]={0,0,0,1};
    int chain[32];unsigned n=0;for(int i=chest;i>=0&&n<32;i=parents[i])chain[n++]=i;
    while(n){float t[4];bones::Mul(turn,reference[chain[--n]].q,t);for(unsigned j=0;j<4;++j)turn[j]=t[j];}
    const float undo[4]={-turn[0],-turn[1],-turn[2],turn[3]},y[3]={0,1,0};bones::Rotate(undo,y,ahead);
}
// Crouched with a tracker, a flare or a medikit up, the engine's pose alternates from one frame to the next: the clip's own arm
// (Ripley's rotations to 0.0 degrees), then that arm pulled forward to where an upright Ripley has the hand. Levelled against
// the lean like the first, the second stood 27 cm higher and the item flew over the fist (twin partner_hands).
// The two feed each other: the item is put where the hand is drawn, and after a frame drawn with the
// clip's arm the engine pulls, after a pulled one it does not. So once it alternates the clip's arm (the hand farther back) is
// kept for as long as the item is up and the pulled arm stays where it is. A pose that does not alternate is left alone.
struct Steady {
    struct Arm3 {float q[3][4];float turn[4];float z=0;bool set=false;};
    Arm3 last,own,pulled;uint32_t at=0;unsigned left=0;uint32_t held=0;      // own: the clip's arm; left: frames it still counts as alternating
    static float Apart(const float a[4],const float b[4]){float d=0;for(unsigned j=0;j<4;++j)d+=a[j]*b[j];return 2*std::acos(Clamp(std::fabs(d),0,1))*57.29578f;}
    void Step(bones::Trs* out,unsigned count,const int16_t* parents,const Arm& arm,float lean,bool up,uint32_t now){
        if(!arm.Whole()||lean<0.01f||now-at>3000){last.set=own.set=pulled.set=false;left=0;}
        at=now;if(!arm.Whole()||lean<0.01f)return;
        const int bone[3]={arm.arm,arm.fore,arm.hand};Arm3 is;is.set=true;is.z=out[arm.hand].t[2];
        for(unsigned j=0;j<4;++j)is.turn[j]=out[arm.hand].q[j];
        for(unsigned k=0;k<3;++k){const auto l=bones::Relative(out[parents[bone[k]]],out[bone[k]]);for(unsigned j=0;j<4;++j)is.q[k][j]=l.q[j];}
        // A jump of the hand from one frame to the next, and back: the two kinds. Of a pair the one farther back is the clip's.
        if(last.set&&Apart(is.turn,last.turn)>3){const Arm3& back=is.z<last.z?is:last;
            if(own.set&&Apart(back.turn,own.turn)<3)left=12;
            own=back;pulled=is.z<last.z?last:is;
        }else if(left&&!(up&&pulled.set&&Apart(is.turn,pulled.turn)<12))--left;
        last=is;
        if(!left||!own.set)return;
        if(Apart(is.turn,own.turn)<=3){own=is;return;}                   // its own, as it moves on
        if(is.z<=own.z+0.005f)return;
        static thread_local bones::Trs local[bones::MaxBones];static thread_local bool under[bones::MaxBones];
        for(unsigned i=unsigned(arm.arm);i<count;++i){under[i]=i==unsigned(arm.arm)||(parents[i]>=int(arm.arm)&&under[parents[i]]);if(under[i])local[i]=bones::Relative(out[parents[i]],out[i]);}
        for(unsigned k=0;k<3;++k)for(unsigned j=0;j<4;++j)local[bone[k]].q[j]=own.q[k][j];
        for(unsigned i=unsigned(arm.arm);i<count;++i)if(under[i])out[i]=bones::Compose(out[parents[i]],local[i]);
        ++held;
    }
};
// The second hand on a revolver, seen from the hand that holds it: the owner's own hands, every stance.
inline const bones::Trs kRevolverHold={{0.00309f,-0.05967f,-0.00835f},{0.09184f,0.05624f,-0.00795f,0.99415f},{1,1,1}};
// Upright, the engine brings the second hand to the first exactly. Bent over it plays the arms as they are, and on a body whose
// shoulders rest otherwise than Ripley's (Ricardo, 10 degrees) the hold comes out turned. `known` is the hold seen upright
// last: where the clip's is nearly that one it is meant to be that one; any other (a reload) stays the clip's.
inline float SameHold(const bones::Trs& clip,const bones::Trs& known){
    float d[3],dot=0;for(unsigned j=0;j<3;++j)d[j]=clip.t[j]-known.t[j];for(unsigned j=0;j<4;++j)dot+=clip.q[j]*known.q[j];
    const float turn=2*std::acos(Clamp(std::fabs(dot),0,1))*57.29578f;return Clamp((0.08f-Length(d))/0.03f,0,1)*Clamp((30-turn)/8,0,1);
}
// The second hand is on the gun as far as it is turned as it is there; where it is says nothing (copy_aim.h kGrips).
inline float OnGun(const bones::Trs& clip,const bones::Trs& grip){
    float dot=0;for(unsigned j=0;j<4;++j)dot+=clip.q[j]*grip.q[j];const float turn=2*std::acos(Clamp(std::fabs(dot),0,1))*57.29578f;return Clamp((35-turn)/15,0,1)*Clamp((0.90f-Length(clip.t))/0.15f,0,1);
}
inline void Pin(bones::Trs* out,unsigned count,const int16_t* parents,const bones::Trs* reference,const Arm arms[2],const float reach[2],const Rest& rest,float upright=0,bool holder=true,const bones::Trs* known=nullptr,const bones::Trs* onGun=nullptr,float onGunShare=0){   // holder: the right hand holds the item, else the left; onGun: where the second hand is on this gun (copy_aim.h)
    static thread_local bones::Trs clip[bones::MaxBones];for(unsigned i=0;i<count;++i)clip[i]=out[i];
    for(unsigned s=0;s<2;++s)Attach(out,count,parents,reference,arms[s],clip);
    if(!arms[0].Whole()||!arms[1].Whole())return;
    const float hang=Hang(out,rest.hips,rest.neck);
    // How the two hands lie to each other: upright, the clip as carried over has it right; bent over, the engine leaves the arms
    // where it put the shoulders, 8 cm too far apart, and the hold is right once they are back at their joints (the owner's own
    // hands 6.0 cm apart, the clip's 14.3, at the joints 5.8; twin partner_grip).
    bones::Trs hands[2];const float level=hang*Clamp(upright,0,1);
    for(unsigned s=0;s<2;++s){hands[s]=clip[arms[s].hand];for(unsigned j=0;j<3;++j)hands[s].t[j]+=(out[arms[s].hand].t[j]-hands[s].t[j])*level;}
    for(unsigned s=0;s<2;++s){const bool helps=s!=(holder?1u:0u);const float w=hang*(1-(helps?reach[s]*(1-Clamp(upright,0,1)):reach[s]));if(w<0.01f)continue;const auto& a=arms[s];
        const int opposite=rest.foot[1-s];const float swing=opposite>=0?Clamp(0.30f*(out[opposite].t[2]-out[rest.hips].t[2]),-0.12f,0.12f):0;
        float goal[3],elbow[3];HangGoal(out,a,s?1.f:-1.f,Reach(out,a),swing,goal,elbow);
        for(unsigned j=0;j<3;++j){goal[j]=out[a.hand].t[j]+(goal[j]-out[a.hand].t[j])*w;elbow[j]=out[a.fore].t[j]+(elbow[j]-out[a.fore].t[j])*w;}
        Solve(out,count,parents,a,goal,elbow,nullptr);}
    const unsigned h=holder?1:0,o=1-h;const float w=reach[h];
    if(w<0.01f&&reach[o]<0.01f)return;
    const auto& hold=arms[h];const auto& help=arms[o];
    // The hand that holds, as the clip has it.
    float at[3],turn[4];for(unsigned j=0;j<3;++j)at[j]=hands[h].t[j];for(unsigned j=0;j<4;++j)turn[j]=hands[h].q[j];
    float q[4]={0,0,0,1},mid[3]{};
    if(level>0.01f){
        // An item is held up before an upright torso; this one leans. The hold turns back by the lean, and goes on
        // past the head, which a leaning body carries before its shoulders.
        float spine[3],straight[3];
        for(unsigned j=0;j<3;++j)mid[j]=(out[arms[0].arm].t[j]+out[arms[1].arm].t[j])*0.5f;
        bones::Rotate(out[parents[arms[0].shoulder]].q,rest.ahead,spine);
        const float l=Length(spine);for(unsigned j=0;j<3;++j)straight[j]=spine[j]/l*(1-level)+(j==2?level:0);
        Between(spine,straight,q);
        const auto upright_=[&](float p[3],float r[4]){float d[3],e[3],f[4];for(unsigned j=0;j<3;++j)d[j]=p[j]-mid[j];
            bones::Rotate(q,d,e);bones::Mul(q,r,f);for(unsigned j=0;j<3;++j)p[j]=mid[j]+e[j];p[1]-=kLowHold*level;p[2]+=kFarHold*level;for(unsigned j=0;j<4;++j)r[j]=f[j];};
        upright_(at,turn);
    }
    // Eased as a whole: where the hand goes and how it is turned.
    float goal[3],grip[4];for(unsigned j=0;j<3;++j)goal[j]=out[hold.hand].t[j]+(at[j]-out[hold.hand].t[j])*w;Blend(out[hold.hand].q,turn,w,grip);
    // The other hand is on the item when the clip has the two together: then it goes where it is on it, seen from the hand that
    // holds, whatever became of that one. Else it works by itself, and beside a leaning body it hangs.
    auto between=bones::Relative(hands[h],hands[o]);
    if(level>0.01f&&h==1)for(const bones::Trs* k:{known,&kRevolverHold}){if(!k||!bones::Valid(*k))continue;const float same=SameHold(between,*k)*level;if(same<=0)continue;
        for(unsigned j=0;j<3;++j)between.t[j]+=(k->t[j]-between.t[j])*same;float q2[4];Blend(between.q,k->q,same,q2);for(unsigned j=0;j<4;++j)between.q[j]=q2[j];break;}
    const float fixed=onGun&&h==1?OnGun(between,*onGun)*Clamp(onGunShare,0,1):0;
    if(fixed>0){for(unsigned j=0;j<3;++j)between.t[j]+=(onGun->t[j]-between.t[j])*fixed;float q2[4];Blend(between.q,onGun->q,fixed,q2);for(unsigned j=0;j<4;++j)between.q[j]=q2[j];}
    const float together=std::fmax(Clamp((0.30f-Length(between.t))/0.08f,0,1),fixed)*Clamp(w/0.3f,0,1),alone=reach[o]*(1-level);
    const auto second=[&](float p[3],float r[4]){
        bones::Trs a=hands[h];for(unsigned j=0;j<3;++j)a.t[j]=goal[j];for(unsigned j=0;j<4;++j)a.q[j]=grip[j];const auto on=bones::Compose(a,between);
        float self[4];Blend(out[help.hand].q,clip[help.hand].q,alone,self);
        for(unsigned j=0;j<3;++j){const float by=out[help.hand].t[j]+(clip[help.hand].t[j]-out[help.hand].t[j])*alone;p[j]=by+(on.t[j]-by)*together;}
        Blend(self,on.q,together,r);};
    float p2[3],r2[4];
    // Hold and help in reach of both arms: the hold gives way.
    for(unsigned round=0;round<12;++round){
        float d[3];for(unsigned j=0;j<3;++j)d[j]=goal[j]-out[hold.arm].t[j];float l=Length(d),most=Reach(out,hold);if(l>most)for(unsigned j=0;j<3;++j)goal[j]-=d[j]*(1-most/l);
        if(together<0.01f)break;second(p2,r2);
        for(unsigned j=0;j<3;++j)d[j]=p2[j]-out[help.arm].t[j];l=Length(d);most=Reach(out,help);if(l<=most)break;for(unsigned j=0;j<3;++j)goal[j]-=d[j]*(1-most/l);
    }
    second(p2,r2);
    float elbow[3],elbow2[3];for(unsigned j=0;j<3;++j){elbow[j]=out[hold.fore].t[j];elbow2[j]=out[help.fore].t[j];}elbow[1]-=0.25f*level;elbow2[1]-=0.25f*level*together;
    if(w>=0.01f)Solve(out,count,parents,hold,goal,elbow,grip);
    if(together>0.01f||alone>0.01f)Solve(out,count,parents,help,p2,elbow2,r2);
}
// Rotates each pivot's subtree about it, root first, in model space (x lateral, y up, z forward).
inline void Bend(bones::Trs* out,unsigned count,const int16_t* parents,const Pivot* pivots,unsigned pivotCount,float pitch,float lean){
    for(unsigned p=0;p<pivotCount;++p){
        const int at=pivots[p].bone;if(at<0||unsigned(at)>=count)continue;
        float nod[4],side[4],q[4];AxisQuat(0,-pitch*pivots[p].pitch,nod);AxisQuat(2,-lean*pivots[p].lean,side);bones::Mul(side,nod,q);
        const float origin[3]={out[at].t[0],out[at].t[1],out[at].t[2]};
        bool below[bones::MaxBones]{};below[at]=true;
        for(unsigned i=unsigned(at);i<count;++i){
            if(i!=unsigned(at))below[i]=parents[i]>=0&&below[parents[i]];
            if(!below[i])continue;
            float d[3],r[3],turned[4];for(unsigned j=0;j<3;++j)d[j]=out[i].t[j]-origin[j];
            bones::Rotate(q,d,r);bones::Mul(q,out[i].q,turned);
            for(unsigned j=0;j<3;++j)out[i].t[j]=origin[j]+r[j];
            for(unsigned j=0;j<4;++j)out[i].q[j]=turned[j];
        }
    }
}
}
}