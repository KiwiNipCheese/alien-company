#pragma once
#include <cstdint>

// Lifecycle decisions of the remote copy's private CATHODE Character identity
// (full_player_identity.cpp). Pure: no engine access, offline-tested
// (tools/test_full_player_identity.cpp).
//
//   Idle/Retired --Request--> Requested --native phase--> Ready | Failed
//   Ready --the copy appears with the identity's script pair--> Bound
//   Ready --the copy appears with another pair / teardown before it--> Retiring
//   Bound --the copy's body is gone or replaced--> Unbinding --> Retiring
//   Retiring --private lease retired--> Retired
//
// The copy's create request carries the identity's script pair only while the
// state is Ready, so the identity exists before the body and the engine
// registers the body under it (world+00 network registry, contact table).
namespace aimp::full_player_identity {
enum class State : uint8_t {Idle,Requested,Ready,Bound,Unbinding,Retiring,Retired,Failed};

// One native frame pass normally creates the identity. Begin (the copy's spawn
// gate) waits this long for it, then spawns with the synthetic pair: the copy
// then hides by concealment only, as before the identity existed.
constexpr uint32_t kResolveMs=3000;

struct Shared {
    State state=State::Idle;
    uint32_t generation=0,requestedAt=0;
    const char* reason="idle";
};

inline const char* Name(State s){
    switch(s){
    case State::Idle:return "idle";case State::Requested:return "requested";case State::Ready:return "ready";
    case State::Bound:return "bound";case State::Unbinding:return "unbinding";case State::Retiring:return "retiring";
    case State::Retired:return "retired";case State::Failed:return "failed";}
    return "unknown";
}

// The copy's spawn gate asks: may the copy be built now? True once the
// identity is ready (the request then carries its pair) or definitively
// unavailable (the synthetic pair); false while its native creation is pending.
inline bool Request(Shared& s,uint32_t generation,uint32_t now){
    if(!generation)return true;
    if(s.generation!=generation){
        // A retained identity of an earlier load cannot be retired across it.
        if(s.state!=State::Idle&&s.state!=State::Retired&&s.state!=State::Failed){
            s.state=State::Failed;s.generation=generation;s.reason="identity_previous_generation_retained";return true;}
        s.state=State::Requested;s.generation=generation;s.requestedAt=now;s.reason="requested";return false;
    }
    switch(s.state){
    case State::Idle:case State::Retired:
        s.state=State::Requested;s.requestedAt=now;s.reason="requested";return false;
    case State::Requested:
        if(now-s.requestedAt>kResolveMs){s.state=State::Failed;s.reason="identity_native_phase_timeout";return true;}
        return false;
    default:return true; // Ready/Bound: its pair; Failed/Unbinding/Retiring: the synthetic pair
    }
}

// The pair a copy's create request may carry: only a ready, unbound identity
// of this exact load.
inline bool PairAvailable(const Shared& s,uint32_t generation){
    return generation&&s.generation==generation&&s.state==State::Ready;
}

// What a native pass does with a Ready identity once the copy's body exists.
enum class Observed : uint8_t {NoCopy,SamePair,OtherPair};
inline State OnReady(Observed copy,bool teardown){
    if(copy==Observed::SamePair)return State::Bound;
    if(copy==Observed::OtherPair||teardown)return State::Retiring;
    return State::Ready;
}

// A bound identity follows its body: it is released only when that body is
// gone, replaced, or its binding was changed by someone else. A teardown
// request alone keeps a living copy's identity (its hiding commands use it).
inline State OnBound(bool sameBody,bool bindingIntact){
    return sameBody&&bindingIntact?State::Bound:State::Unbinding;
}
}
