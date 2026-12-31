// Lifecycle decisions of the remote copy's private CATHODE Character identity
// (src/game/full_player_identity_policy.h). Pure: no engine access. The native
// side (530950/524B60 instantiation of Ripley_3P_v4, the D5E00-style binding
// and the 5236A0/4B4810/4B4760 readback) was checked offline against the
// connected host dump and live on the twins.
#include "../src/game/full_player_identity_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
namespace fi=aimp::full_player_identity;

int main(){
    {   // The spawn gate waits for one native pass, then takes the identity's pair.
        fi::Shared s;
        assert(!fi::Request(s,7,1000)&&s.state==fi::State::Requested&&s.generation==7);
        assert(!fi::PairAvailable(s,7));
        assert(!fi::Request(s,7,1500)&&s.state==fi::State::Requested); // still pending
        s.state=fi::State::Ready;                                       // the native pass made it
        assert(fi::Request(s,7,1600)&&fi::PairAvailable(s,7)&&!fi::PairAvailable(s,8));
        s.state=fi::State::Bound;                                       // its pair is now taken
        assert(fi::Request(s,7,1700)&&!fi::PairAvailable(s,7));
    }
    {   // No native pass within kResolveMs: the copy is built with its synthetic pair.
        fi::Shared s;
        assert(!fi::Request(s,7,1000));
        assert(!fi::Request(s,7,1000+fi::kResolveMs));
        assert(fi::Request(s,7,1001+fi::kResolveMs)&&s.state==fi::State::Failed&&
               !std::strcmp(s.reason,"identity_native_phase_timeout"));
        assert(!fi::PairAvailable(s,7)&&fi::Request(s,7,99999));        // stays resolved, never blocks again
    }
    {   // Busy retirement never blocks the spawn; a retired identity can be made again.
        fi::Shared s;s.generation=7;s.state=fi::State::Retiring;
        assert(fi::Request(s,7,10)&&!fi::PairAvailable(s,7));
        s.state=fi::State::Unbinding;assert(fi::Request(s,7,10));
        s.state=fi::State::Retired;assert(!fi::Request(s,7,20)&&s.state==fi::State::Requested&&s.requestedAt==20);
    }
    {   // A new load: a retained identity of the old one cannot be retired across it.
        fi::Shared s;s.generation=7;s.state=fi::State::Bound;
        assert(fi::Request(s,8,10)&&s.state==fi::State::Failed&&s.generation==8&&
               !std::strcmp(s.reason,"identity_previous_generation_retained"));
        fi::Shared r;r.generation=7;r.state=fi::State::Retired;
        assert(!fi::Request(r,8,10)&&r.state==fi::State::Requested&&r.generation==8);
        fi::Shared f;f.generation=7;f.state=fi::State::Failed;
        assert(!fi::Request(f,8,10)&&f.state==fi::State::Requested);
        assert(fi::Request(f,0,10)); // no generation: nothing to wait for
    }
    {   // Ready: bind to a copy with our pair; abandon on another pair or a teardown before the copy.
        assert(fi::OnReady(fi::Observed::SamePair,false)==fi::State::Bound);
        assert(fi::OnReady(fi::Observed::SamePair,true)==fi::State::Bound);
        assert(fi::OnReady(fi::Observed::OtherPair,false)==fi::State::Retiring);
        assert(fi::OnReady(fi::Observed::NoCopy,true)==fi::State::Retiring);
        assert(fi::OnReady(fi::Observed::NoCopy,false)==fi::State::Ready);
    }
    {   // Bound: follows its body, released only when that body is gone or the binding changed.
        assert(fi::OnBound(true,true)==fi::State::Bound);
        assert(fi::OnBound(false,true)==fi::State::Unbinding);
        assert(fi::OnBound(true,false)==fi::State::Unbinding);
    }
    const fi::State all[]={fi::State::Idle,fi::State::Requested,fi::State::Ready,fi::State::Bound,fi::State::Unbinding,
                           fi::State::Retiring,fi::State::Retired,fi::State::Failed};
    for(auto s:all)assert(std::strcmp(fi::Name(s),"unknown"));
    std::puts("full_player_identity: policy ok");
    return 0;
}
