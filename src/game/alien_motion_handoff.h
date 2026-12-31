#pragma once
#include "net/npc_position_wire.h"
#include <algorithm>
#include <cmath>

namespace aimp {
// Native creation or reset is verified against its fixed, observed source point. While
// that proof runs the live source can move past the ordinary .75m correction
// trigger. Give the original type9/controller one bounded opportunity to repay
// only that measured source-time debt. Vertical admission additionally requires
// the exact cumulative native-command segment pinned at the reset. It uses the
// ordinary pre-collision consumer and accepted-command ledger, never a larger
// reset/convergence tolerance or a post-collision position/velocity write.
struct AlienMotionHandoff {
    enum class Decision { Ordinary, Following, Wait, Expired };
    npc_position::State origin{};
    uint32_t generation=0,correctedAt=0,verifiedAt=0,sourceElapsedMs=0;
    uint32_t begun=0,completed=0,expired=0,nativeRequests=0,velocitySelections=0;
    bool pinned=false,verified=false,active=false,used=false,failed=false,birth=false;
    float sourceAdvance=0,error=0;
    const char* state="idle";
    void Cancel(){pinned=verified=active=birth=false;state="cancelled";}
    void Pin(const npc_position::State& source,uint32_t localGeneration,uint32_t now,bool creation=false){
        origin=source;generation=localGeneration;correctedAt=now;verifiedAt=sourceElapsedMs=0;
        pinned=npc_position::Valid(source)&&localGeneration!=0;verified=active=used=failed=false;
        birth=creation;sourceAdvance=error=0;state=creation?"verifying_native_birth_point":"verifying_fixed_native_point";
    }
    void Verified(uint32_t now){if(pinned){verified=true;verifiedAt=now;state=birth?"native_birth_point_verified":"fixed_native_point_verified";}}
    bool DeadlineExpired(uint32_t now){
        if(failed)return true;
        if(pinned&&verified&&(uint32_t(now-verifiedAt)>250||uint32_t(verifiedAt-correctedAt)>250||uint32_t(now-correctedAt)>500)){
            ++expired;failed=true;state="baseline_follow_handoff_expired";active=false;
        }
        return failed;
    }
    float CorrectionGain(uint32_t now)const{
        if(!active||uint32_t(now-verifiedAt)>250)return 3.f;
        const auto remaining=250u-uint32_t(now-verifiedAt);
        // Repay the measured horizontal debt within this one deadline. The
        // caller still applies the unchanged12m/s and native XYZ norm caps.
        // First/duplicate native clock intervals still produce no movement.
        return (std::max)(3.f,1000.f/float((std::max)(remaining,1u)));
    }
    Decision Select(const npc_position::State& source,uint32_t localGeneration,uint32_t now,
        uint32_t receivedAt,bool velocityValid,const float velocity[3],const float root[3],float rootPhysicsError,
        bool verticalReceipt=false,double verticalCommandAdvance=0){
        if(failed)return Decision::Expired;
        if(!pinned||!verified)return Decision::Ordinary;
        error=npc_position::Distance(root,source.root);
        if(source.epoch!=origin.epoch||source.incarnation!=origin.incarnation||localGeneration!=generation||
           !npc_position::SamePath(source.path,origin.path)){Cancel();return Decision::Wait;}
        if(DeadlineExpired(now))return Decision::Expired;
        // Creation admission can precede lifecycle ACK and the first newer
        // motion packet. Re-observing its original point cannot spend the one
        // measured catch-up opportunity before the source clock advances.
        if(birth&&int32_t(source.sampleTimeMs-origin.sampleTimeMs)<=0){
            state="awaiting_post_birth_source_clock";return Decision::Wait;
        }
        // Once the measured body enters the unchanged ordinary envelope, this
        // correction's handoff is spent. Later drift cannot reopen it.
        if(error<=.75f){if(active){++completed;state="entered_ordinary_following_envelope";}else state="ordinary_following_envelope";
            active=false;used=true;pinned=false;return Decision::Ordinary;}
        sourceElapsedMs=uint32_t(source.sampleTimeMs-origin.sampleTimeMs);
        const float horizontalAdvance=std::hypot(source.root[0]-origin.root[0],source.root[2]-origin.root[2]);
        const double verticalAdvance=double(source.root[1])-origin.root[1];
        const bool nativeVertical=verticalReceipt&&std::isfinite(verticalCommandAdvance)&&
            verticalAdvance*verticalCommandAdvance>=0&&std::fabs(verticalAdvance)<=std::fabs(verticalCommandAdvance)+.35;
        sourceAdvance=nativeVertical?std::hypot(horizontalAdvance,static_cast<float>(verticalAdvance)):horizontalAdvance;
        const float horizontal=std::hypot(velocity[0],velocity[2]);
        // The source's original clock and actual positions explain the lag;
        // packet arrival/duplicates cannot refresh either endpoint or deadline.
        // .35 is the existing fixed-point verification bound, 12m/s the
        // existing Alien source envelope. The normal .75/.25 checks are intact.
        if(used||uint32_t(now-receivedAt)>250||!sourceElapsedMs||sourceElapsedMs>500||!velocityValid||
           !npc_position::ValidVector(velocity)||(horizontal<=.05f&&(!nativeVertical||std::fabs(verticalCommandAdvance)<=.05))||
           horizontal>12.f||(!nativeVertical&&std::fabs(velocity[1])>3.f)||
           !source.health||source.paired||!npc_position::ValidVector(root)||!std::isfinite(rootPhysicsError)||rootPhysicsError>.10f||
           (!nativeVertical&&std::fabs(source.root[1]-root[1])>.75f)||error>8.f||
           horizontalAdvance>12.f*(sourceElapsedMs*.001f)+.001f||error>sourceAdvance+.35f){
            state="awaiting_exact_source_handoff";return Decision::Wait;
        }
        if(!active){active=true;++begun;}state="native_follow_handoff";return Decision::Following;
    }
};
}
