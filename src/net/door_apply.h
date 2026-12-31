#pragma once
#include "net/door_wire.h"
#include "game/door_operation.h"

namespace aimp::door_apply {
using Operation=DoorOperation;
enum class Submit {Queued,Busy,Refused};
enum class Step {Idle,Waiting,Refused,Expired,Applied};

// One desired revision per authored door, one native request at a time (the
// slot is held until the request has run, not through the door's animation). The
// engine owns animation and script events; confirmation requires native readback
// of BOTH aperture and lock state. A distant/refused door cannot replace another
// door's intent. All mutation/cancellation runs on the Session/Present owner.
class Consumer {
    struct Entry {
        door_wire::State desired;
        uint32_t deadline=0,retryAt=0,refreshAt=0;
        bool pending=false,applied=false,checkRefresh=false;
        // A released native operation whose door is still animating: its own completion is
        // read back when the door settles, even after a newer revision replaced `desired`.
        door_wire::State inflight;Operation inflightOp=Operation::Open;bool animating=false;
        // Native requests made for this revision, and when its door was first asked to open. The same request
        // over and over never moved a door (door 59: 158 in 39 s): see Next, RetryGap.
        unsigned tries=0;bool asked=false;uint32_t askedAt=0;
    };
    std::array<Entry,128> entries_{};
    door_wire::Epoch epoch_{};
    uint64_t host_=0;
    uint32_t generation_=0;
    unsigned count_=0,cursor_=0,last_=0,released_=0,forced_=0;
    int dispatched_=-1;
    door_wire::State dispatchedState_{},completionState_{},completed_{};
    uint32_t dispatchedDeadline_=0,completedFlags_=0;
    bool completionPending_=false;
    Operation operation_=Operation::Open;
    bool cancel_=false;
    static bool Due(uint32_t now,uint32_t at){return int32_t(now-at)>=0;}
    static void Arm(Entry& e,uint32_t now){e.pending=true;e.deadline=now+WindowMs;e.retryAt=now;}
    static uint32_t RetryGap(const Entry& e){return e.tries<=QuickTries?RetryMs:SlowRetryMs;}
    static void Restart(Entry& e){e.tries=0;e.asked=false;}
    static bool Aperture(const Entry& e,uint32_t flags){return (flags&(e.desired.open?0x20:0x40))!=0;}
    static bool Matches(const door_wire::State& s,uint32_t flags){return !(flags&0x30000)&&(flags&0x60)==(s.open?0x20u:0x40u)&&bool(flags&0x200)==s.locked;}
    static bool Matches(const Entry& e,uint32_t flags){return Matches(e.desired,flags);}
    void Completed(const door_wire::State& state,uint32_t flags){
        completed_=state;completedFlags_=flags;
        for(unsigned i=0;i<count_;++i){auto& e=entries_[i];
            if(door_wire::SamePath(e.desired.path,state.path)&&e.desired.revision==state.revision){e.pending=false;e.applied=true;Restart(e);break;}}
    }
    static bool OperationDone(Operation op,uint32_t flags){
        switch(op){
        case Operation::Open:case Operation::OpenNow:return (flags&0x20)!=0;
        case Operation::Close:return (flags&0x40)!=0;
        case Operation::Lock:return (flags&0x200)!=0;
        case Operation::Unlock:return (flags&0x200)==0;
        }return false;
    }
    // The friend's own open is ahead of the host (door_channel.cpp Predicted): the door is not shut again meanwhile.
    template<class Native> static bool Kept(Native& native,const Entry& e,uint32_t flags){
        if constexpr(requires{native.Keeps(e.desired.path);})return !e.desired.open&&!e.desired.locked&&!(flags&0x40)&&native.Keeps(e.desired.path);
        else return false;
    }
    const Entry* Find(const entity_path::Path& path)const{
        for(unsigned i=0;i<count_;++i)if(door_wire::SamePath(entries_[i].desired.path,path))return &entries_[i];
        return nullptr;
    }
public:
    static constexpr uint32_t WindowMs=10000,RetryMs=250;
    // After a few quick tries one a second. A door still shut OpenNowMs after it was first asked is opened by its
    // aperture helper, whatever it waits for: the host's is open, and its player may be on the other side.
    static constexpr uint32_t SlowRetryMs=1000,OpenNowMs=4000;
    static constexpr unsigned QuickTries=4;
    void Reset(){
        epoch_={};host_=0;generation_=count_=cursor_=last_=0;
        completed_={};completionPending_=false;
        cancel_|=dispatched_>=0;
        // Keep the cancellation barrier when a native callback is in flight.
    }
    bool Begin(uint64_t host,door_wire::Epoch epoch,uint32_t generation){
        Reset();if(!generation||!host||!epoch.Valid())return false;
        generation_=generation;host_=host;epoch_=epoch;return true;
    }
    template<class Native> bool DrainCancel(Native& native){
        if(!cancel_)return true;
        if(!native.Cancel())return false;
        cancel_=false;dispatched_=-1;return true;
    }
    door_wire::Result Accept(uint64_t sender,const door_wire::State& state,uint32_t generation,uint32_t now){
        using R=door_wire::Result;
        if(!generation_||generation!=generation_){Reset();return R::Inactive;}
        if(sender!=host_)return R::WrongHost;
        if(!door_wire::Valid(state))return R::Invalid;
        if(!(state.epoch==epoch_))return R::WrongEpoch;
        unsigned i=0;
        for(;i<count_;++i)if(door_wire::SamePath(entries_[i].desired.path,state.path))break;
        if(i==count_){
            if(count_==entries_.size())return R::Full;
            ++count_;entries_[i]={};
        }else{
            auto& e=entries_[i];
            if(state.revision<e.desired.revision)return R::Stale;
            if(state.revision==e.desired.revision){
                if(state.open!=e.desired.open||state.locked!=e.desired.locked)return R::Conflict;
                if(!e.applied&&(!e.pending||Due(now,e.deadline))){cancel_|=dispatched_==int(i);Arm(e,now);}
                // A fresh authority refresh also checks native drift (e.g. an
                // auto-close callback). Matching state never repeats events.
                if(e.applied){e.checkRefresh=true;e.refreshAt=now;}
                last_=i;return R::Duplicate;
            }
        }
        // Replacing desired state cannot undo an original native animation.
        // Retain its exact intent/deadline until native completion and drain;
        // then apply the newest revision without resubmitting the old one.
        auto& e=entries_[i];e.desired=state;e.applied=false;e.checkRefresh=false;Restart(e);
        Arm(e,now);last_=i;return R::Accepted;
    }
    template<class Native> Step Tick(uint32_t now,uint32_t generation,Native& native,bool allowSubmit=true){
        completed_={};
        if(generation_&&generation!=generation_)Reset();
        if(!DrainCancel(native))return Step::Waiting;
        if(!count_)return Step::Idle;
        if(completionPending_){uint32_t flags=0;completionPending_=false;
            if(native.Flags(completionState_.path,flags)&&Matches(completionState_,flags)){
                Completed(completionState_,flags);return Step::Applied;}}
        for(unsigned i=0;i<count_;++i){auto& e=entries_[i];
            if(!e.applied||!e.checkRefresh)continue;
            if(Due(now,e.refreshAt+WindowMs)){e.checkRefresh=false;continue;}
            uint32_t flags=0;if(!native.Flags(e.desired.path,flags)||(flags&0x30000))continue;
            e.checkRefresh=false;
            if(Kept(native,e,flags)){e.checkRefresh=true;continue;}
            if(!Matches(e,flags)){e.applied=false;Restart(e);Arm(e,e.refreshAt);}
        }
        // Released operations whose animation has settled: their original completion (and receipt),
        // as the owned-operation path below records it.
        for(unsigned i=0;i<count_;++i){auto& e=entries_[i];
            if(!e.animating)continue;uint32_t flags=0;
            if(!native.Flags(e.inflight.path,flags)){e.animating=false;continue;}
            if(flags&0x30000)continue;
            e.animating=false;
            if(OperationDone(e.inflightOp,flags)&&Matches(e.inflight,flags)){Completed(e.inflight,flags);return Step::Applied;}
        }
        // Finish the owned native request before another door can submit.
        if(dispatched_>=0){
            auto& e=entries_[unsigned(dispatched_)];uint32_t flags=0;
            if(Due(now,dispatchedDeadline_)){
                if(e.desired.revision==dispatchedState_.revision)e.pending=false;
                cancel_=true;DrainCancel(native);return Step::Expired;
            }
            if(!native.Flags(e.desired.path,flags)){
                // A streamed-out/replaced binding must not monopolize the one
                // native queue or later fire through its old allocation.
                cancel_=true;DrainCancel(native);e.retryAt=now+RetryGap(e);return Step::Refused;
            }
            if(flags&0x30000){
                // The owned native request has run and its door is animating. Its settled readback
                // belongs to the pending loop below (a moving door is skipped there, never resubmitted),
                // so release the one native slot: a TECH_HUB package door takes ~6.2 s to open or close,
                // and every other door's host change queued behind it (door 26 followed 5-6 s late; shut again before it was applied).
                if(native.Queued())return Step::Waiting;
                cancel_=true;if(!DrainCancel(native))return Step::Waiting;
                e.inflight=dispatchedState_;e.inflightOp=operation_;e.animating=true;
                ++released_;e.retryAt=now+RetryMs;
            }else if(OperationDone(operation_,flags)){
                completionState_=dispatchedState_;completionPending_=Matches(completionState_,flags);
                cancel_=true;if(!DrainCancel(native))return Step::Waiting;
                if(completionPending_){completionPending_=false;
                    if(native.Flags(completionState_.path,flags)&&Matches(completionState_,flags)){
                        Completed(completionState_,flags);return Step::Applied;}}
                // Unlock/open-or-close/relock are separate native operations.
                e.retryAt=now;
            }else{
                const bool superseded=e.desired.revision!=dispatchedState_.revision;
                if(native.Queued()&&!superseded)return Step::Waiting;
                // An obsolete callback still waiting for its native phase can
                // be cancelled. A running animation was handled above and
                // retains its completion until the settled native readback.
                cancel_=true;if(!DrainCancel(native))return Step::Waiting;
                e.retryAt=superseded?now:now+RetryGap(e);
                if(!superseded)return Step::Refused;
            }
        }
        bool waiting=false;
        for(unsigned n=0;n<count_;++n){
            const unsigned i=(cursor_+n)%count_;auto& e=entries_[i];
            if(!e.pending)continue;waiting=true;
            if(Due(now,e.deadline)){e.pending=false;cursor_=(i+1)%count_;return Step::Expired;}
            uint32_t flags=0;if(!native.Flags(e.desired.path,flags)||(flags&0x30000))continue;
            if(Matches(e,flags)){Completed(e.desired,flags);cursor_=(i+1)%count_;return Step::Applied;}
            if(Kept(native,e,flags))continue;
            // Before accepting replacement authority, observe/drain completed
            // native work without starting an obsolete operation.
            if(!allowSubmit)continue;
            if(!Due(now,e.retryAt))continue;
            Operation op;
            if(flags&0x200)op=Operation::Unlock;
            else if(!Aperture(e,flags)){
                op=e.desired.open?Operation::Open:Operation::Close;
                if(op==Operation::Open&&e.asked){
                    if(Due(now,e.askedAt+OpenNowMs))op=Operation::OpenNow;
                    else if(DoorWaitsForZone(flags))continue;   // asked; the door's own update opens it (door_trace.cpp HelperGate)
                }
            }else op=Operation::Lock;
            const auto result=native.Apply(generation_,e.desired.path,op);
            cursor_=(i+1)%count_;
            if(result!=Submit::Busy)++e.tries;
            if(result==Submit::Queued&&op==Operation::Open&&!e.asked){e.asked=true;e.askedAt=now;}
            if(result==Submit::Queued&&op==Operation::OpenNow)++forced_;
            if(result==Submit::Queued){dispatched_=int(i);dispatchedState_=e.desired;dispatchedDeadline_=e.deadline;operation_=op;return Step::Waiting;}
            e.retryAt=now+RetryGap(e);
            return result==Submit::Busy?Step::Waiting:Step::Refused;
        }
        return waiting?Step::Waiting:Step::Idle;
    }
    // The host did not follow the friend's own open: back to the host's state now, not at its next refresh.
    void Recheck(const entity_path::Path& path,uint32_t now){for(unsigned i=0;i<count_;++i){auto& e=entries_[i];
        if(door_wire::SamePath(e.desired.path,path)&&e.applied){e.checkRefresh=true;e.refreshAt=now;}}}
    uint64_t ReceivedRevision()const{return count_?entries_[last_].desired.revision:0;}
    bool Completion(door_wire::State& state,uint32_t& flags)const{state=completed_;flags=completedFlags_;return completed_.revision!=0;}
    uint64_t AppliedRevision()const{return count_&&entries_[last_].applied?entries_[last_].desired.revision:0;}
    uint64_t AppliedRevision(const entity_path::Path& path)const{const auto e=Find(path);return e&&e->applied?e->desired.revision:0;}
    bool Desired(const entity_path::Path& path,door_wire::State& out)const{
        const auto e=Find(path);if(!e)return false;out=e->desired;return true;
    }
    // Native slots released while their door was still animating (diagnostic; never reset).
    unsigned Released()const{return released_;}
    // Doors opened by their aperture helper because the ordinary request never moved them (diagnostic; never reset).
    unsigned Forced()const{return forced_;}
    unsigned PendingCount()const{unsigned n=0;for(unsigned i=0;i<count_;++i)n+=entries_[i].pending;return n;}
    bool Pending()const{return PendingCount()!=0;}
};
}
