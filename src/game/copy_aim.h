#pragma once
#include "game/copy_pose.h"
#include <cstring>

// The partner's gun points where its owner aims ([spawn] remote_aim_follow, default 1; 0: as before).
// Until 0.10.34 the look was bent into the neck and the head (copy_pose.cpp kShares: 0.85 of 0.65 of it) and the arms, which hang on the
// chest, got 0.15 of 0.65: a tenth. A gun aimed 60 degrees up stood 6 degrees up, and never went past 7 up and 6 down. Nothing else turns it:
// the copy's tree gets no look (copy_pose.h, first lines), and the clip holds a gun level (the bone it hangs on, +x, 0.6 degrees down
// standing and 2.2 up crouched, 4 degrees inwards; the owner's own hands 1 up and 3 inwards; partner_grip).
// While a gun is up: the owner's camera carries both its arms with it, all the way. So here both hands and the gun go round the middle of
// the shoulders by the whole look, as one piece; the trunk gives part of it (it bows and stretches, so that a gun aimed at its own feet is
// before its body and not in it), the arms and wrists the rest, and the face looks along the gun.
// The drawn pose alone, like the rest of copy_pose: no shot, no sight point, no camera, nothing on the wire. The item, its flash and its flame hang
// on the drawn weapon bone (CopyPoseItem); the torch shines from the owner's own eye along its look as before (full_player_torch.cpp).
namespace aimp::copy_pose {
constexpr float kLookMost=1.335f;                       // a player looks 76.5 degrees up and down (partner_look, twin.camera.pitch)
constexpr float kTwistMost=0.8f;                        // a look beside the body's own heading; standing it is 0 (the copy turns with its owner)
constexpr float kNeckMost=1.0f,kNeckShare=0.45f;        // neck and head against the chest, together; the neck's part
constexpr float kAimRate=18.f,kAimUpS=0.22f,kAimDownS=0.30f;
// The bones that bend, by their name hash (alike in every human skeleton set): spine, its three segments, neck, head. pitch, lean: shares with no gun
// up (the head stays level in a lean); aim: shares of what the trunk gives with one up.
constexpr struct {uint32_t hash;float pitch,lean,aim;} kShares[MaxPivots]={
    {0x6B234594,0,0.35f,0.20f},{0x4D86A2BF,0,0.35f,0.25f},{0x4E86A452,0.05f,0.30f,0.30f},{0x4F86A5E5,0.10f,0,0.25f},{0x4F002112,0.35f,-0.25f,0},{0x305A7FC3,0.50f,-0.25f,0}};
// EQUIPMENT_SLOT: shotgun 0, revolver 1, flamethrower 4, bolt gun 5. Not the jack, the baton, the tracker or what is thrown.
inline bool Gun(uint32_t slot){return slot==0||slot==1||slot==4||slot==5;}
// Where the second hand is on each gun, seen from the hand that holds it: the owner's own hands, the same standing, crouched and at every look (aim_hold_client).
// The copy's clip has that hand turned right but in the wrong place: the engine draws it after the gun as it is DRAWN, so with the gun along
// the look it went twice as far (16 cm at 40 degrees); and crouched it was off every gun before that too (revolver 12 cm, the long ones 45 to 64).
struct Grip {uint32_t slot;bones::Trs hold;};
inline const Grip kGrips[]={{0,{{0.26089f,-0.04010f,-0.04512f},{0.72920f,0.23761f,0.24054f,0.59495f},{1,1,1}}},{1,kRevolverHold},
    {4,{{0.24610f,-0.07587f,-0.05618f},{-0.01442f,-0.00662f,0.23308f,0.97233f},{1,1,1}}},{5,{{0.36965f,-0.15060f,-0.02513f},{-0.64668f,-0.20963f,-0.14462f,0.71900f},{1,1,1}}}};
inline const bones::Trs* GripOf(uint32_t slot){for(const auto& g:kGrips)if(g.slot==slot)return &g.hold;return nullptr;}
inline float Ease(float x){x=Clamp(x,0,1);return x*x*(3-2*x);}
// How much of the look the trunk gives. One that already leans far (crouched, hang 1) bows less further and has more to stretch.
inline float Trunk(float pitch,float hang){return pitch*(pitch<0?0.42f*(1-0.65f*hang):0.30f+0.20f*hang);}
// How far the arms swing with the gun; the wrists give the rest. All the way down the hands were in the belly, crouched in the thighs.
inline float Swing(float pitch,float hang){return pitch*(pitch<0?0.75f-0.25f*hang:0.85f);}
struct Aiming {
    float pitch=0,yaw=0,up=0;                            // smoothed: the look, beside the body's heading; 0 .. 1 how far the gun is up
    bool level=false;                                    // the space suit: its aiming clip lies 25 (shotgun) to 30 degrees (revolver) low on her body (suit_weapons)
    float Weight() const {return Ease(up);}
    // Once per published frame. yaw: its owner's look against the heading of this body.
    void Step(bool on,float lookPitch,float lookYaw,float dt){
        dt=Clamp(dt,0,0.1f);const float p=Clamp(lookPitch,-kLookMost,kLookMost),y=Clamp(lookYaw,-kTwistMost,kTwistMost);
        if(!std::isfinite(p)||!std::isfinite(y))on=false;
        else if(!(up>0)){pitch=p;yaw=y;}                 // not up yet: it begins with the look of now
        else{const float k=1-std::exp(-dt*kAimRate);pitch+=(p-pitch)*k;yaw+=(y-yaw)*k;}
        up=Clamp(up+(on?dt/kAimUpS:-dt/kAimDownS),0,1);
    }
};
// The direction of a look in model space: x to the right, y up, z ahead.
inline void LookTurn(float pitch,float yaw,float q[4]){float a[4],b[4];AxisQuat(0,-pitch,a);AxisQuat(1,yaw,b);bones::Mul(b,a,q);}
// Up and beside, radians, of a direction in model space.
inline void Angles(const float d[3],float out[2]){out[0]=std::atan2(d[1],std::sqrt(d[0]*d[0]+d[2]*d[2]));out[1]=std::atan2(d[0],d[2]);}
// The barrel lies along +x of the weapon bone, for all four guns (aim_follow_guns_client). Guessed from the pose it came out wrong
// while the gun went down, and a gun that pointed right was read as held across the body.
constexpr int kBarrel=0;
// Which axis of a bone looks ahead: 0..2, +3 when it points backwards. -1: none is near ahead.
inline int BarrelAxis(const float q[4]){
    int best=-1;float most=0.80f;for(int i=0;i<3;++i){const float e[3]={i==0?1.f:0.f,i==1?1.f:0.f,i==2?1.f:0.f};float v[3];bones::Rotate(q,e,v);
        if(std::fabs(v[2])>most){most=std::fabs(v[2]);best=v[2]>0?i:i+3;}}return best;}
inline void AxisOf(const float q[4],int axis,float out[3]){const float s=axis>2?-1.f:1.f;const int i=axis%3;const float e[3]={i==0?s:0.f,i==1?s:0.f,i==2?s:0.f};bones::Rotate(q,e,out);}

// What turns a gun that the clip holds low to where the clip of the jumpsuit has it, 1 degree down and 3 inwards. Nothing while it is still on its way up (more than 65 degrees off).
constexpr float kLevelUp=-0.017f,kLevelIn=-0.052f,kLevelMost=1.13f;
inline void Level(const float weapon[4],float out[4]){
    const float none[4]={0,0,0,1},to[3]={std::cos(kLevelUp)*std::sin(kLevelIn),std::sin(kLevelUp),std::cos(kLevelUp)*std::cos(kLevelIn)};float barrel[3],whole[4];AxisOf(weapon,kBarrel,barrel);
    Between(barrel,to,whole);const float off=2*std::acos(Clamp(std::fabs(whole[3]),0,1));Blend(none,whole,1-Ease((off-kLevelMost*0.75f)/(kLevelMost*0.25f)),out);
}
// In the place of Bend. pitch, lean: what Bend gets; weight 0: Bend itself, to the bit. ahead: the axis of the head bone that looks forward.
inline void AimBend(bones::Trs* out,unsigned count,const int16_t* parents,const Pivot* pivots,unsigned pivotCount,float pitch,float lean,
                    const Arm arms[2],bool holder,int neck,int head,const float ahead[3],float hang,const Aiming& aim,float share=1){
    const float w=aim.Weight()*Clamp(share,0,1);
    if(!(w>0.001f)||!arms[0].Whole()||!arms[1].Whole()||head<0||neck<0||count>bones::MaxBones){Bend(out,count,parents,pivots,pivotCount,pitch,lean);return;}
    const int chest=parents[arms[0].shoulder];if(chest<0){Bend(out,count,parents,pivots,pivotCount,pitch,lean);return;}
    const float trunk=Trunk(aim.pitch,hang)*w;
    // Where the arms are, from the middle of the shoulders.
    struct Side {float hand[3],elbow[3],turn[4];} at[2];float mid[3],was[4];
    for(unsigned j=0;j<3;++j)mid[j]=(out[arms[0].arm].t[j]+out[arms[1].arm].t[j])*0.5f;
    for(unsigned s=0;s<2;++s){for(unsigned j=0;j<3;++j){at[s].hand[j]=out[arms[s].hand].t[j]-mid[j];at[s].elbow[j]=out[arms[s].fore].t[j]-mid[j];}
        for(unsigned j=0;j<4;++j)at[s].turn[j]=out[arms[s].hand].q[j];}
    Inverse(out[chest].q,was);float lies[4]={0,0,0,1};if(const int gun=arms[holder?1:0].weapon;aim.level&&gun>=0)std::memcpy(lies,out[gun].q,sizeof lies);
    // The trunk. What Bend gives neck and head goes as the gun comes up.
    float roll=0;
    for(unsigned p=0;p<pivotCount;++p){const auto& v=pivots[p];float nod[4],side[4],twist[4],a[4],q[4];
        AxisQuat(0,-(pitch*v.pitch*(1-w)+trunk*v.aim),nod);AxisQuat(2,-lean*v.lean,side);AxisQuat(1,aim.yaw*w*v.aim,twist);
        bones::Mul(side,nod,a);bones::Mul(twist,a,q);Turn(out,count,parents,v.bone,q);if(v.aim>0)roll+=lean*v.lean;}
    // The arms: from where the chest took them to the whole look. An arm that hangs (the gun is only being drawn) or holds the gun low is not swung round.
    // In the space suit it is judged as the gun will lie once it is level: its clip holds the long guns so low that a crouched one counted as hanging, and the bolt gun stayed
    // 23 degrees down (suit_crouch_back). One that is only being drawn points at the floor, is not levelled (Level) and hangs as before.
    const unsigned h=holder?1:0,o=1-h;float low[4]={0,0,0,1},held[3]={at[h].hand[0],at[h].hand[1],at[h].hand[2]};const bool level=aim.level&&arms[h].weapon>=0;if(level){Level(lies,low);bones::Rotate(low,at[h].hand,held);}
    const float far_=Length(at[h].hand),ready=far_>1e-3f?Ease((held[2]/far_-0.25f)/0.35f):0,k=w*ready;
    if(k>0.001f){
        float by[4],full[4],tilt[4],look[4],q[4],arm[4],goal[2][3],elbow[2][3],turn[2][4],now[3];
        const auto up_=[&](float full_[4]){if(!level)return;float t[4];bones::Mul(full_,low,t);std::memcpy(full_,t,sizeof t);};
        bones::Mul(out[chest].q,was,by);LookTurn(aim.pitch,aim.yaw,look);AxisQuat(2,-roll,tilt);bones::Mul(look,tilt,full);up_(full);Blend(by,full,k,q);
        LookTurn(Swing(aim.pitch,hang),aim.yaw,look);bones::Mul(look,tilt,full);up_(full);Blend(by,full,k,arm);
        for(unsigned j=0;j<3;++j)now[j]=(out[arms[0].arm].t[j]+out[arms[1].arm].t[j])*0.5f;
        // The second hand goes along when it is on the gun or works at it, not when it hangs beside the body.
        float between[3];for(unsigned j=0;j<3;++j)between[j]=at[0].hand[j]-at[1].hand[j];const float helps=1-Ease((Length(between)-0.50f)/0.15f);
        for(unsigned s=0;s<2;++s){float d[3];bones::Rotate(arm,at[s].elbow,d);bones::Mul(q,at[s].turn,turn[s]);for(unsigned j=0;j<3;++j)elbow[s][j]=now[j]+d[j];}
        {float d[3],e[3],apart[3];bones::Rotate(arm,at[h].hand,d);for(unsigned j=0;j<3;++j)apart[j]=at[o].hand[j]-at[h].hand[j];bones::Rotate(q,apart,e);      // the second hand: where it is on the gun
         for(unsigned j=0;j<3;++j){goal[h][j]=now[j]+d[j];goal[o][j]=goal[h][j]+e[j];}}
        // Out of reach of an arm: both come nearer together, so that the hold stays what it is.
        for(unsigned round=0;round<12;++round){bool good=true;for(const unsigned s:{h,o}){if(s==o&&helps<0.5f)continue;float d[3];for(unsigned j=0;j<3;++j)d[j]=goal[s][j]-out[arms[s].arm].t[j];
                const float l=Length(d),most=Reach(out,arms[s]);if(l<=most+1e-4f)continue;good=false;for(unsigned j=0;j<3;++j){const float back=d[j]*(1-most/l);goal[0][j]-=back;goal[1][j]-=back;}}if(good)break;}
        if(helps<1)for(unsigned j=0;j<3;++j){goal[o][j]=out[arms[o].hand].t[j]+(goal[o][j]-out[arms[o].hand].t[j])*helps;elbow[o][j]=out[arms[o].fore].t[j]+(elbow[o][j]-out[arms[o].fore].t[j])*helps;}
        if(helps<1){float t[4];Blend(out[arms[o].hand].q,turn[o],helps,t);std::memcpy(turn[o],t,sizeof t);}
        Solve(out,count,parents,arms[h],goal[h],elbow[h],turn[h]);
        if(helps>0.001f)Solve(out,count,parents,arms[o],goal[o],elbow[o],turn[o]);
    }
    // The face along the gun, as far as a neck goes.
    {float look[4],to[3],face[3],full[4],part[4];const float z[3]={0,0,1},none[4]={0,0,0,1};LookTurn(aim.pitch,aim.yaw,look);bones::Rotate(look,z,to);bones::Rotate(out[head].q,ahead,face);
     Between(face,to,full);const float angle=2*std::acos(Clamp(std::fabs(full[3]),0,1)),most=angle>kNeckMost?kNeckMost/angle:1.f;
     const auto some=[&](float by){float s=std::sin(angle*0.5f);if(s<1e-4f){std::memcpy(part,none,sizeof none);return;}const float n=std::sin(angle*by*0.5f)/s*(full[3]<0?-1.f:1.f);for(unsigned j=0;j<3;++j)part[j]=full[j]*n;part[3]=std::cos(angle*by*0.5f);};
     some(w*most*kNeckShare);Turn(out,count,parents,neck,part);some(w*most*(1-kNeckShare));Turn(out,count,parents,head,part);}
}
}
