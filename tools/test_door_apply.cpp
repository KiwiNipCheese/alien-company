#include "net/door_apply.h"
#include "game/tech_comms_scope.h"
#include "game/door_catalog.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
struct Native {
    bool available=true,queued=false,cancelable=true;
    uint32_t flags=0x40;unsigned calls=0,cancels=0;
    door_apply::Submit result=door_apply::Submit::Queued;
    bool Cancel(){++cancels;if(!cancelable)return false;queued=false;return true;}
    bool Flags(const entity_path::Path&,uint32_t& out){out=flags;return available;}
    bool Queued(){return queued;}
    door_apply::Submit Apply(uint32_t,const entity_path::Path&,DoorOperation){++calls;queued=result==door_apply::Submit::Queued;return result;}
};
door_wire::State State(){
    door_wire::State s;s.epoch={1,2,tech_comms_scope::Manifest};s.revision=1;s.open=true;
    s.path.count=2;s.path.ids={0x4AF05BFE,1};return s;
}
void MultipleDoors(){
    using R=door_wire::Result;using S=door_apply::Step;
    struct MultipleNative {
        uint32_t flags[2]={0x240,0x20};unsigned calls=0,cancels=0;bool queued=false;
        bool Cancel(){++cancels;queued=false;return true;}
        bool Flags(const entity_path::Path& path,uint32_t& out){out=flags[path.ids[1]-1];return true;}
        bool Queued(){return queued;}
        door_apply::Submit Apply(uint32_t,const entity_path::Path& path,DoorOperation op){
            auto& f=flags[path.ids[1]-1];assert(DoorOperationNeeded(op,f));++calls;queued=true;
            if(op==DoorOperation::Open)f=(f&~0x60)|0x20;
            if(op==DoorOperation::Close)f=(f&~0x60)|0x40;
            if(op==DoorOperation::Lock)f|=0x200;
            if(op==DoorOperation::Unlock)f&=~0x200;
            return door_apply::Submit::Queued;
        }
    } native;
    door_apply::Consumer c;auto first=State(),second=first;first.locked=true;
    second.path.ids[1]=2;second.open=false;second.locked=true;
    assert(c.Begin(8,first.epoch,9));assert(c.Accept(8,first,9,0)==R::Accepted);
    assert(c.Accept(8,second,9,0)==R::Accepted);assert(c.PendingCount()==2);
    // First door must unlock, open and relock; second must close and lock.
    for(unsigned i=0;i<16&&c.Pending();++i)c.Tick(i,9,native);
    assert(!c.Pending()&&native.flags[0]==0x220&&native.flags[1]==0x240&&native.calls==5);
    assert(c.AppliedRevision(first.path)==1&&c.AppliedRevision(second.path)==1);
    assert(c.Accept(8,first,9,20000)==R::Duplicate&&c.Accept(8,second,9,20000)==R::Duplicate);
    assert(c.Tick(20000,9,native)==S::Idle&&native.calls==5);
    // A same-revision lock conflict cannot change the confirmed aperture.
    first.locked=false;assert(c.Accept(8,first,9,20001)==R::Conflict);
    for(unsigned i=0;i<door_catalog::Count();++i){assert(door_catalog::Index(door_catalog::Paths()[i])==int(i));
        auto unknown=door_catalog::Paths()[i];unknown.ids[unknown.count-1]^=1;assert(door_catalog::Index(unknown)<0);}
}
// Door 59 of the upper hospital: request_open on an automatic door with a ZoneLink asks for the zone behind it
// (flags 9D8045C1 -> 9D8445C5) and answers 1; the door's own update opens it later. The same request 158 times opened nothing.
void ZoneDoor(){
    using C=door_apply::Consumer;using S=door_apply::Step;
    struct Zone {uint32_t flags=0x9D8045C1;unsigned open=0,now=0,lock=0,unlock=0,closeCalls=0;bool helperWorks=true;
        bool Cancel(){return true;}bool Queued(){return false;}
        bool Flags(const entity_path::Path&,uint32_t& out){out=flags;return true;}
        door_apply::Submit Apply(uint32_t,const entity_path::Path&,DoorOperation op){assert(DoorOperationNeeded(op,flags));
            if(op==DoorOperation::Open){++open;flags|=0x40004;}
            if(op==DoorOperation::OpenNow){++now;if(helperWorks)flags=(flags&~0x60u)|0x10000;}
            if(op==DoorOperation::Lock){++lock;flags|=0x200;}if(op==DoorOperation::Unlock){++unlock;flags&=~0x200u;}
            if(op==DoorOperation::Close)++closeCalls;
            return door_apply::Submit::Queued;}
    };
    auto wanted=State();wanted.locked=true;   // force_open: open, and locked so
    for(unsigned kind=0;kind<3;++kind){   // 0 its update opens it after 1.5 s; 1 it never does; 2 not even the helper works
        C c;Zone n;n.helperWorks=kind!=2;assert(c.Begin(8,wanted.epoch,9));c.Accept(8,wanted,9,0);
        n.flags|=0x200;                      // locked by its own script first, as in the log
        uint32_t opened=0;bool applied=false;
        for(uint32_t t=0;t<39000;t+=10){
            if(t%2000==0)c.Accept(8,wanted,9,t);   // the host's refresh
            if(kind==0&&t==1500)n.flags=(n.flags&~0x40u)|0x10000;
            if((n.flags&0x10000)&&!opened)opened=t+2000;
            if(opened&&t==opened)n.flags=(n.flags&~0x10000u)|0x20;
            applied|=c.Tick(t,9,n)==S::Applied;}
        assert(n.unlock==1&&!n.closeCalls);
        if(kind==0)assert(applied&&n.open==1&&!n.now&&n.lock==1&&(n.flags&0x220)==0x220&&!c.Forced());
        if(kind==1)assert(applied&&n.open==1&&n.now==1&&n.lock==1&&(n.flags&0x220)==0x220&&c.Forced()==1&&opened>=C::OpenNowMs+2000&&opened<=C::OpenNowMs+2100);
        if(kind==2)assert(!applied&&n.open==1&&n.now>=30&&n.now<=39&&!n.lock);   // one a second, never a flood
        // Shut again by the host, then open again: a new revision starts its own ladder.
        if(kind==0){auto shut=wanted;shut.revision=2;shut.open=shut.locked=false;assert(c.Accept(8,shut,9,40000)==door_wire::Result::Accepted);
            n.flags=0x9D8045C1;assert(c.Tick(40000,9,n)==S::Applied);auto again=wanted;again.revision=3;c.Accept(8,again,9,41000);
            c.Tick(41000,9,n);assert(n.open==2);for(uint32_t t=41010;t<41000+C::OpenNowMs;t+=10)c.Tick(t,9,n);assert(n.open==2&&!n.now);}
    }
    assert(DoorWaitsForZone(0x9D8445C5)&&!DoorWaitsForZone(0x9D8045C1)&&!DoorWaitsForZone(0x9D8445A5)&&!DoorWaitsForZone(0x9D854585));
    std::puts("door apply: a door that waits for the zone behind it is asked once, opened by its helper after 4 s, then one try a second PASS");
}
int main(){
    ZoneDoor();
    using C=door_apply::Consumer;using S=door_apply::Step;using R=door_wire::Result;
    const auto state=State();C c;Native n;
    assert(c.Begin(8,state.epoch,9));assert(c.Accept(8,state,9,100)==R::Accepted);
    assert(c.Tick(100,9,n,false)==S::Waiting&&n.calls==0); // Readback pass cannot submit obsolete work.
    assert(c.ReceivedRevision()==1&&!c.AppliedRevision());
    assert(c.Tick(100,9,n)==S::Waiting&&n.calls==1);
    // Native submission is not application; a later distance refusal retries.
    n.queued=false;assert(c.Tick(101,9,n)==S::Refused&&c.Pending());
    assert(c.Accept(8,state,9,200)==R::Duplicate);
    assert(c.Tick(350,9,n)==S::Waiting&&n.calls==1);
    assert(c.Tick(351,9,n)==S::Waiting&&n.calls==2);
    n.flags=0x10020;assert(c.Tick(352,9,n)==S::Waiting&&!c.AppliedRevision());
    n.flags=0x20;n.cancelable=false;
    assert(c.Tick(353,9,n,false)==S::Waiting&&!c.AppliedRevision());
    n.cancelable=true;assert(c.Tick(354,9,n,false)==S::Applied&&c.AppliedRevision()==1);
    assert(c.Accept(8,state,9,20000)==R::Duplicate);
    assert(c.Tick(20000,9,n)==S::Idle&&n.calls==2); // No duplicate reapplication.
    n.flags=0x40;assert(c.Tick(20001,9,n)==S::Idle&&n.calls==2); // No stale autonomous reapply.
    assert(c.Accept(8,state,9,20002)==R::Duplicate);
    assert(c.Tick(20002,9,n)==S::Waiting&&n.calls==3); // Current host refresh repairs native auto-close drift.
    n.flags=0x20;assert(c.Tick(20003,9,n)==S::Applied);

    // Active duplicate traffic cannot prolong the fixed window. Once expired,
    // no autonomous retries occur until fresh, current authority retransmits.
    assert(c.Begin(8,state.epoch,9));n={};n.result=door_apply::Submit::Refused;
    assert(c.Accept(8,state,9,100)==R::Accepted);assert(c.Tick(100,9,n)==S::Refused);
    assert(c.Accept(8,state,9,10099)==R::Duplicate);
    assert(c.Tick(10100,9,n)==S::Expired&&!c.Pending());
    assert(c.Tick(30000,9,n)==S::Idle&&n.calls==1);
    auto wrong=state;wrong.epoch.load++;
    assert(c.Accept(8,wrong,9,30000)==R::WrongEpoch);
    assert(c.Accept(7,state,9,30000)==R::WrongHost);
    assert(!c.Pending());assert(c.Accept(8,state,9,30000)==R::Duplicate);
    n.flags=0x20;assert(c.Tick(30000,9,n)==S::Applied&&n.calls==1);

    // Preserve cancellation ownership across replacement authority, including a
    // callback already in flight. No new submission until cancellation drains.
    assert(c.Begin(8,state.epoch,9));n={};assert(c.Accept(8,state,9,0)==R::Accepted);
    c.Tick(0,9,n);n.cancelable=false;auto epoch=state.epoch;epoch.session++;
    assert(c.Begin(7,epoch,9));wrong=state;wrong.epoch=epoch;
    assert(c.Accept(8,state,9,1)==R::WrongHost);
    assert(c.Accept(7,wrong,9,1)==R::Accepted);
    assert(c.Tick(1,9,n)==S::Waiting&&n.calls==1);
    n.cancelable=true;assert(c.Tick(2,9,n)==S::Waiting&&n.calls==2);
    assert(c.Tick(3,10,n)==S::Idle&&!c.Pending()&&!c.ReceivedRevision());
    assert(c.Accept(7,wrong,10,4)==R::Inactive);assert(c.Tick(4,10,n)==S::Idle&&n.calls==2);

    // A binding disappearing after submission cancels its exact queued work;
    // another authored door must not wait behind the vanished allocation.
    assert(c.Begin(8,state.epoch,9));n={};assert(c.Accept(8,state,9,0)==R::Accepted);
    assert(c.Tick(0,9,n)==S::Waiting&&n.queued);n.available=false;
    assert(c.Tick(1,9,n)==S::Refused&&!n.queued&&n.cancels==1&&c.Pending());
    n.available=true;n.flags=0x20;assert(c.Tick(2,9,n)==S::Applied);

    // Tick wrap does not produce an immediate expiry or an unbounded window.
    assert(c.Begin(8,state.epoch,9));n={};n.available=false;
    const uint32_t start=0xfffffff0u;assert(c.Accept(8,state,9,start)==R::Accepted);
    assert(c.Tick(start+9999u,9,n)==S::Waiting&&n.calls==0);
    assert(c.Tick(start+10000u,9,n)==S::Expired);
    // New desired close can arrive while the original open is still animating.
    // Its completion belongs to open, not close; cancellation drains before
    // that receipt, then only the newest desired revision may submit.
    assert(c.Begin(8,state.epoch,9));n={};assert(c.Accept(8,state,9,100)==R::Accepted);
    assert(c.Tick(100,9,n)==S::Waiting);n.flags=0x10000;
    auto close=state;close.revision=2;close.open=false;
    assert(c.Accept(8,close,9,200)==R::Accepted);
    assert(c.Tick(200,9,n)==S::Waiting&&n.calls==1&&n.cancels==0);
    n.flags=0x20;n.cancelable=false;assert(c.Tick(300,9,n)==S::Waiting);
    door_wire::State completion;uint32_t flags=0;assert(!c.Completion(completion,flags));
    n.cancelable=true;assert(c.Tick(301,9,n,false)==S::Applied&&c.Pending()&&!c.AppliedRevision());
    assert(c.Completion(completion,flags)&&completion.revision==1&&completion.open&&flags==0x20);
    assert(c.Tick(302,9,n)==S::Waiting&&n.calls==2);
    n.flags=0x40;assert(c.Tick(400,9,n)==S::Applied&&c.AppliedRevision()==2);
    assert(c.Completion(completion,flags)&&completion.revision==2&&!completion.open);
    // Replacement authority cannot extend an already issued native deadline.
    assert(c.Begin(8,state.epoch,9));n={};c.Accept(8,state,9,100);c.Tick(100,9,n);
    n.flags=0x10000;c.Accept(8,close,9,10099);
    assert(c.Tick(10100,9,n)==S::Expired&&!c.Completion(completion,flags));
    MultipleDoors();
    std::puts("door apply: delayed/refused recovery, readback, duplicate suppression, bounded retry, authority/load cancellation and tick wrap PASS");
}
