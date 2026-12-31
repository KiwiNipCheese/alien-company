#pragma once
#include "game/player_hiding_catalog.h"
#include <cmath>
#include <cstring>
namespace aimp {
enum class PlayerHidingPhase : uint8_t {Outside=0,Enter=1,Idle=2,Exit=3};
// Authored identity and values only. Native animation descriptors contain local
// entity pairs and are reconstructed from an independent native graph.
struct PlayerHidingState {
    uint32_t revision=0,sourceMs=0,afterTransitionRevision=0;
    entity_path::Path path;
    PlayerHidingPhase phase=PlayerHidingPhase::Outside;
    uint8_t alienVariant=0; // Native authored variant0..3 encoded1..4; zero is not yet selected.
    uint32_t flags=0;
    bool invisible=false,nearestValid=false;
    // The hidden player's own authored Hiding_logic verdicts (its branch's
    // VariableBools): was_player_seen_hiding (2D88A3AF; BustPlayer, set when the
    // player tries to leave with an enemy right outside) and MT_Active (231C1C27;
    // the motion tracker raised while hiding). The kill volume needs one of them.
    bool seen=false,motionTracker=false;
    float matrix[12]{},nearest[3]{};
};
inline bool PlayerHidingStateValid(const PlayerHidingState& s){
    if(!s.revision||uint8_t(s.phase)>3||s.alienVariant>4||(s.flags&~player_hiding_catalog::FlagMask))return false;
    if(s.phase==PlayerHidingPhase::Outside){
        if(s.invisible||s.flags||s.nearestValid||s.seen||s.motionTracker||s.path.count||s.alienVariant)return false;
        for(auto id:s.path.ids)if(id)return false;
        for(float v:s.matrix)if(v!=0.f)return false;
        for(float v:s.nearest)if(v!=0.f)return false;
    }else if(!player_hiding_catalog::Known(s.path))return false;
    for(float v:s.matrix)if(!std::isfinite(v)||std::fabs(v)>100000.f)return false;
    for(float v:s.nearest)if(!std::isfinite(v)||std::fabs(v)>100000.f)return false;
    if(s.phase!=PlayerHidingPhase::Outside){
        // The native marker is an affine rigid transform, not an arbitrary
        // scale/shear supplied by the wire. The engine owns its application.
        for(unsigned row=0;row<3;++row){float n=0;for(unsigned col=0;col<3;++col)n+=s.matrix[row*4+col]*s.matrix[row*4+col];
            if(std::fabs(n-1.f)>.02f)return false;}
        for(unsigned a=0;a<3;++a)for(unsigned b=a+1;b<3;++b){float dot=0;
            for(unsigned c=0;c<3;++c)dot+=s.matrix[a*4+c]*s.matrix[b*4+c];if(std::fabs(dot)>.02f)return false;}
    }
    if(s.phase!=PlayerHidingPhase::Outside){
        const auto* m=s.matrix;const float determinant=m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8]);
        if(std::fabs(determinant-1.f)>.03f)return false;
    }
    return true;
}
inline bool PlayerHidingStateFollows(const PlayerHidingState& previous,const PlayerHidingState& next){
    if(!PlayerHidingStateValid(next)||next.revision!=previous.revision+1||
       (previous.revision&&(int32_t(next.sourceMs-previous.sourceMs)<0||int32_t(next.afterTransitionRevision-previous.afterTransitionRevision)<0)))return false;
    if(!previous.revision)return next.phase==PlayerHidingPhase::Outside;
    if(previous.phase==PlayerHidingPhase::Outside)return next.phase==PlayerHidingPhase::Outside||next.phase==PlayerHidingPhase::Enter;
    if(next.phase==PlayerHidingPhase::Outside)return true;
    if(!player_hiding_catalog::Same(previous.path,next.path))return false;
    if(next.phase==previous.phase)return std::memcmp(next.matrix,previous.matrix,sizeof(next.matrix))==0;
    if(previous.phase==PlayerHidingPhase::Enter)return next.phase==PlayerHidingPhase::Idle||next.phase==PlayerHidingPhase::Exit;
    return previous.phase==PlayerHidingPhase::Idle&&next.phase==PlayerHidingPhase::Exit;
}
inline bool PlayerHidingStateSame(const PlayerHidingState& a,const PlayerHidingState& b){
    return a.revision==b.revision&&a.sourceMs==b.sourceMs&&a.afterTransitionRevision==b.afterTransitionRevision&&
        player_hiding_catalog::Same(a.path,b.path)&&a.phase==b.phase&&a.alienVariant==b.alienVariant&&a.flags==b.flags&&a.invisible==b.invisible&&
        a.nearestValid==b.nearestValid&&a.seen==b.seen&&a.motionTracker==b.motionTracker&&
        !std::memcmp(a.matrix,b.matrix,sizeof(a.matrix))&&!std::memcmp(a.nearest,b.nearest,sizeof(a.nearest));
}
}
