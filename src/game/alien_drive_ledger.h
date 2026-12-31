#pragma once
#include "net/alien_drive.h"

namespace aimp {
// Source intervals and native accepted commands are different receipts. The
// native solver/coupled norm limit may accept only part of an offered step.
// Preserve that unaccepted suffix in source order, with one immutable250ms
// deadline per interval. This ledger never measures or claims world travel.
struct AlienDriveLedger : alien_drive::Cursor {
    static constexpr double CommandEpsilon=0.0000001; // float velocity*dt roundoff, metres
    struct Interval {double remaining=0;uint32_t sourceMs=0,queuedAt=0;bool attempted=false;uint32_t firstAttemptedAt=0;};
    std::array<Interval,64> pending{};
    unsigned count=0;
    uint32_t selectedSequence=0;
    uint32_t returned=0,limited=0;
    double credited=0,lastAccepted=0;
    bool failed=false;
    const char* reason="idle";
    void Reset(){*this={};}
    bool Spend(const alien_drive::Selected& selected,double& metres){
        metres=0;
        if(primed&&selected.valid&&!selected.interpolated&&alien_drive::Valid(selected.sample)&&
           selected.time==time&&selected.sample.sourceMs==selected.time&&selected.sample.segment==segment&&
           selectedSequence&&npc_position::Newer(selected.sample.sequence,selectedSequence)){
            metres=selected.sample.displacement-displacement;displacement=selected.sample.displacement;
            selectedSequence=selected.sample.sequence;return std::isfinite(metres);
        }
        const auto priorTime=time;const bool prior=primed;
        const bool spent=alien_drive::Cursor::Spend(selected,metres);
        if(!primed)selectedSequence=0;
        else if(!prior||time!=priorTime)selectedSequence=selected.sample.sequence;
        return spent;
    }
    double Debt()const{double sum=0;for(unsigned i=0;i<count;++i)sum+=pending[i].remaining;return sum;}
    bool Check(uint32_t now){
        if(failed)return false;
        if(count&&uint32_t(now-pending[0].queuedAt)>250){failed=true;reason="native_drive_debt_expired";}
        return !failed;
    }
    bool Offer(const alien_drive::Selected& selected,uint32_t now,double& metres){
        metres=0;if(!Check(now))return false;
        if(!selected.valid||!alien_drive::Valid(selected.sample)){
            if(count){failed=true;reason="native_drive_debt_source_lost";}
            return false;
        }
        const bool discontinuity=primed&&(selected.sample.segment!=segment||
            (int32_t(selected.time-time)>0&&uint32_t(selected.time-time)>250));
        if(discontinuity&&count){failed=true;reason="native_drive_debt_crosses_discontinuity";return false;}
        double delta=0;
        if(Spend(selected,delta)&&std::fabs(delta)>CommandEpsilon){
            if(count==pending.size()){failed=true;reason="native_drive_debt_overflow";return false;}
            pending[count++]={delta,selected.time,now};
        }
        // Coalesce only adjacent commands with the same sign. A reversal is
        // not permission to erase an earlier unaccepted native command.
        if(count){const bool positive=pending[0].remaining>0;
            for(unsigned i=0;i<count&&(pending[i].remaining>0)==positive;++i)metres+=pending[i].remaining;
        }
        reason=count?"awaiting_native_command_receipt":"native_commands_retired";
        return count!=0;
    }
    bool Accept(double offered,double nativeMetres,uint32_t now){
        if(!Check(now)||!std::isfinite(offered)||!std::isfinite(nativeMetres))return false;
        ++returned;lastAccepted=nativeMetres;
        // Only an actual final native return marks an interval attempted.
        // Queueing/selection alone cannot give a first command precedence
        // over planar input. This receipt grants no displacement credit and
        // never changes its original queuedAt/deadline.
        double attempted=std::fabs(offered);
        for(unsigned i=0;i<count&&attempted>0&&pending[i].remaining*offered>0;++i){
            auto& interval=pending[i];
            if(!interval.attempted){interval.attempted=true;interval.firstAttemptedAt=now;}
            attempted-=(std::min)(attempted,std::fabs(interval.remaining));
        }
        // Contact can oppose the requested direction, or native support can
        // contribute more than the requested step. Neither invents credit.
        double credit=offered*nativeMetres>0?(std::min)(std::fabs(offered),std::fabs(nativeMetres)):0;
        if(credit+1e-6<std::fabs(offered))++limited;
        while(count&&credit>0&&pending[0].remaining*offered>0){
            const double amount=(std::min)(credit,std::fabs(pending[0].remaining));
            const double sign=pending[0].remaining>0?1.:-1.;
            pending[0].remaining-=sign*amount;credited+=sign*amount;credit-=amount;
            if(std::fabs(pending[0].remaining)<=CommandEpsilon){
                std::move(pending.begin()+1,pending.begin()+count,pending.begin());--count;
            }else break;
        }
        reason=count?"native_command_partially_accepted":"native_commands_retired";
        return true;
    }
};
}
