#include "game/alien_lifecycle_policy.h"
#include <cassert>
#include <cstdio>
using namespace aimp::alien_lifecycle_policy;
int main(){
    // A client must not trigger activation indirectly through another flag.
    assert(Classify(1,2,true,3,0x100)==Mutation::Spawn);
    assert(Classify(2,1,true,3,0x100)==Mutation::Spawn);
    assert(Classify(3,1,false,3,0x100)==Mutation::Despawn);
    assert(Classify(3,0x100,true,3,0x100)==Mutation::Despawn);
    assert(Classify(0x103,0x100,false,3,0x100)==Mutation::Spawn);
    assert(Classify(0,2,true,3,0x100)==Mutation::Spawn); // latent spawn bit
    assert(Classify(3,2,true,3,0x100)==Mutation::Other); // duplicate, no native callback
    assert(Classify(1,3,true,3,0x100)==Mutation::Other); // native test-before-OR
    assert(Classify(1,0x40,true,3,0x100)==Mutation::Other);
    assert(AdmitRevision(0,0,false,1,0,false)); // absent before first incarnation
    assert(!AdmitRevision(0,0,false,1,0,true));
    assert(!AdmitRevision(0,0,false,0,0,false));
    assert(AdmitRevision(2,4,true,2,4,true)); // exact retry
    assert(!AdmitRevision(2,4,true,2,4,false)); // same revision equivocation
    assert(!AdmitRevision(2,4,true,2,5,true));
    assert(!AdmitRevision(2,4,true,1,4,true));
    assert(!AdmitRevision(2,4,true,3,3,true)); // incarnation cannot rewind
    assert(AdmitRevision(2,4,true,3,4,false));
    assert(AdmitRevision(2,4,true,3,5,true)); // native old-body drain still required
    assert(RetiredReadback(true,false,0,1,5));
    assert(!RetiredReadback(false,false,0,1,5)); // queued event is not destruction
    assert(!RetiredReadback(true,true,0,1,5));
    assert(!RetiredReadback(true,false,10,1,5));
    assert(!RetiredReadback(true,false,0,3,5));
    assert(!RetiredReadback(true,false,0,1,6)); // native inactive is not despawn ack
    std::puts("Alien lifecycle admission, flags and exact retirement policy; no native execution.");
}
