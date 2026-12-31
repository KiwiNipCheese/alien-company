// Whose word a Joe's stagger is on the friend's machine (src/game/npc_stagger_preview.h).
#include "game/npc_stagger_preview.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
int main(){
    using namespace aimp::npc_stagger;
    for(const uint32_t start:{1000u,0u,0xFFFFFE00u}){
        const Host near_{true,false,.3f},far_{true,false,1.4f},grabs{true,true,.3f},unknown{};
        Preview p;uint32_t t=start;
        assert(p.Allow(near_,t)&&!p.Ends(near_,t+PreviewMs));            // the first blow staggers it at once
        assert(p.Ends(near_,t+PreviewMs+1));                             // short, as long as the host has not said a word
        assert(!p.Allow(near_,t+600)&&!p.Allow(near_,t+AgainMs-1));      // the friend goes on striking: nothing starts anew
        p.Counted();assert(!p.Ends(near_,t+2000));                       // the host counted the blow: its Joe staggers too, this one runs on
        assert(p.Allow(near_,t+900)&&!p.Allow(near_,t+1500));            // and the next blow may show again, once
        assert(p.Allow(near_,t+900+AgainMs));                            // without a word for long: a preview again
        assert(p.Ends(far_,t+901+AgainMs)&&p.Ends(grabs,t+901+AgainMs)); // the host's Joe is elsewhere, or grabs
        assert(!p.Allow(far_,t+9000)&&!p.Allow(grabs,t+9000)&&p.Allow(unknown,t+9000));
        // The host's own hit: its stagger plays wherever the replica stands, in full, but not during a grab.
        Preview h;h.Struck(t);assert(h.Allow(far_,t+HostMs)&&!h.Ends(far_,t+5000)&&h.Ends(grabs,t+HostMs+1));
        h.Struck(t+6000);assert(!h.Allow(grabs,t+6001)&&h.Allow(near_,t+6100));
        // A blow the host's Joe caught staggers nobody, and ends the stagger it began; the next blow that counts may show again.
        Preview c;c.Caught(t);assert(!c.Allow(near_,t+200)&&!c.Allow(near_,t+CaughtMs)&&c.Allow(near_,t+CaughtMs+2));   // 0 is kept as 1
        c.Caught(t+3000);assert(c.Ends(near_,t+3001));c.Counted();assert(!c.Ends(near_,t+3002)&&c.Allow(near_,t+3003));
        Preview late;late.Struck(t);assert(!late.Allow(far_,t+HostMs+2));
    }
    std::puts("npc_stagger_preview: one short preview, the host's word, a grab and the distance end it PASS");
}