// Connected-client image of the host CHSV01: identity override, one exact
// native read substitution, WorldReady proof and release (pure state machine).
#include "game/transferred_checkpoint.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace aimp;
using transferred_checkpoint::Image;
namespace {
load_wire::Identity Host(){load_wire::Identity id;id.executable.fill(1);id.module.fill(2);id.archive.fill(3);id.checkpoint.fill(7);return id;}
std::vector<uint8_t> Save(uint8_t tail,size_t size=2097152){std::vector<uint8_t> data(size);std::memcpy(data.data(),"IAAC",4);
    load_wire::Put(data.data()+4,18,4);std::memcpy(data.data()+32,"Production\\Tech_Comms",22);data.back()=tail;return data;}
Image Staged(uint8_t tail=91){Image s;const auto id=Host();assert(s.Stage(id,Save(tail),id.checkpoint,42));return s;}
}
int main(){
    const auto id=Host();const auto digest=id.checkpoint;
    load_wire::Identity build=id;build.checkpoint.fill(88); // this process's build with its own (different) save
    load_wire::Identity out;
    {   // Stage refuses anything the native loader must never see.
        Image s;auto wrong=digest;wrong[0]^=1;auto header=Save(1);header[32]='x';auto none=id;none.checkpoint={};
        assert(!s.Stage(id,Save(1),digest,0)&&!s.Stage(id,Save(1),wrong,42)&&!s.Stage(id,header,digest,42));
        assert(!s.Stage(none,Save(1),none.checkpoint,42)&&!s.Stage(id,{},digest,42)&&!s.staged&&s.IdentityFor(42,build,out)==nullptr);
    }
    auto s=Staged();assert(s.staged&&s.size==2097152&&!s.armed);
    {   // Identity reads report the host checkpoint for this process and build only.
        assert(!std::strcmp(s.IdentityFor(42,build,out),"verified")&&out==id);
        assert(!std::strcmp(s.IdentityFor(43,build,out),"transferred_checkpoint_unavailable"));
        auto other=build;other.module[0]^=1;assert(!std::strcmp(s.IdentityFor(42,other,out),"transferred_checkpoint_build_mismatch"));
    }
    std::vector<uint8_t> buffer(2097152,0xEE);const int cap=int(buffer.size());int result=0;
    // Staged but not armed: the game's own loads read the account's save untouched.
    assert(!s.Read(true,true,42,3,1000,buffer.data(),cap,cap,result)&&result==cap&&buffer.back()==0xEE&&!s.reads);
    assert(!s.Arm(43,3,4,1000)&&!s.Arm(42,3,5,1000)&&!s.Arm(42,0,2,1000)&&!s.Arm(42,UINT32_MAX,0,1000));
    assert(s.Arm(42,3,4,1000)&&!s.Arm(42,3,4,1000)&&!s.Stage(id,Save(1),digest,42));
    // Identity-reader calls (other return site) and other files are never consumed.
    assert(!s.Read(false,true,42,3,1001,buffer.data(),cap,cap,result)&&result==cap&&buffer.back()==0xEE&&!s.reads);
    assert(!s.Read(true,false,42,3,1001,buffer.data(),cap,cap,result)&&result==cap&&!s.reads);
    assert(!s.Finish(42,4)); // WorldReady before the read is not proof.
    // The exact read of an account without CHSV01 (original 0) gets the host bytes.
    assert(s.Read(true,true,42,3,1002,buffer.data(),cap,0,result)&&result==2097152&&buffer.back()==91);
    assert(!std::memcmp(buffer.data(),"IAAC",4)&&s.delivered&&s.reads==1&&!s.original&&s.capacity==cap&&s.readAt==1002);
    assert(!s.Finish(42,3)&&!s.Finish(43,4)&&s.Finish(42,4)&&s.finished&&!s.staged&&!s.armed&&s.bytes.empty()&&s.Finish(42,4));
    // Disarmed: identity returns to the local save, later reads are not substituted.
    assert(s.IdentityFor(42,build,out)==nullptr);
    std::fill(buffer.begin(),buffer.end(),uint8_t(0xEE));
    assert(!s.Read(true,true,42,4,1003,buffer.data(),cap,cap,result)&&result==cap&&buffer.back()==0xEE);
    s.Release("load_cycle_cleared");assert(s.finished&&!s.failed&&!std::strcmp(s.reason,"native_world_ready_with_host_checkpoint"));
    {   // A larger native buffer never exposes this account's own bytes past the count.
        Image t;auto small=Save(5,1048576);assert(t.Stage(id,small,digest,42)&&t.Arm(42,3,4,1000));
        std::vector<uint8_t> big(2097152,0xEE);
        assert(t.Read(true,true,42,4,1001,big.data(),int(big.size()),int(big.size()),result)&&result==1048576);
        assert(big[1048575]==5&&big[1048576]==0&&big.back()==0&&t.Finish(42,4));
    }
    {   // Too small a buffer fails that read; a failed image answers no identity read.
        Image t=Staged(5);assert(t.Arm(42,3,4,1000));std::vector<uint8_t> tiny(1024,0xEE);
        assert(t.Read(true,true,42,3,1001,tiny.data(),1024,1024,result)&&result==-1&&t.failed&&tiny[0]==0xEE&&!t.Finish(42,4));
        assert(!std::strcmp(t.IdentityFor(42,build,out),"transferred_checkpoint_unavailable"));
    }
    for(unsigned fault=0;fault<5;++fault){ // owner, generation, deadline, null buffer, duplicate read
        Image t=Staged();assert(t.Arm(42,3,4,1000));std::fill(buffer.begin(),buffer.end(),uint8_t(0xEE));
        const uint32_t pid=fault==0?43:42,gen=fault==1?5:3,now=fault==2?1000+transferred_checkpoint::ReadDeadlineMs+1:1001;
        if(fault==4){assert(t.Read(true,true,42,3,1001,buffer.data(),cap,cap,result)&&result==2097152);
            std::fill(buffer.begin(),buffer.end(),uint8_t(0xEE));}
        assert(t.Read(true,true,pid,gen,now,fault==3?nullptr:buffer.data(),cap,cap,result)&&result==-1);
        assert(t.failed&&buffer.back()==0xEE&&!t.Finish(42,4)&&!t.Finish(42,3));
    }
    {   // Regression: the coordinated load starts at the main
        // menu, generation 0. Arming there must work, and the read at 0 or 1 is served.
        Image t=Staged();assert(t.Arm(42,0,1,1000)&&t.Read(true,true,42,1,1001,buffer.data(),cap,cap,result)&&result==2097152&&t.Finish(42,1));
        Image u=Staged();assert(u.Arm(42,0,1,1000)&&u.Read(true,true,42,0,1001,buffer.data(),cap,cap,result)&&result==2097152&&u.Finish(42,1));
    }
    {   // Next generation is accepted (the loader may already have advanced it).
        Image t=Staged();assert(t.Arm(42,3,4,1000)&&t.Read(true,true,42,4,1001,buffer.data(),cap,cap,result)&&result==2097152&&t.Finish(42,4));
    }
    {   // Dispatch refused before any read: the lease can be re-armed.
        Image t=Staged();assert(t.Arm(42,3,4,1000));t.CancelBeforeDispatch();assert(!t.armed&&t.staged&&!t.failed&&t.Arm(42,3,4,1100));
        assert(t.Read(true,true,42,3,1101,buffer.data(),cap,cap,result));t.CancelBeforeDispatch();assert(t.armed); // consumed
    }
    {   // Release after a failure/reset: identity and native substitution both revoked.
        Image t=Staged();assert(t.Arm(42,3,4,1000));t.Release("peer_left_restart_required");
        assert(!t.staged&&!t.armed&&t.failed&&t.bytes.empty()&&t.IdentityFor(42,build,out)==nullptr);
        std::fill(buffer.begin(),buffer.end(),uint8_t(0xEE));
        assert(!t.Read(true,true,42,3,1001,buffer.data(),cap,cap,result)&&result==cap&&buffer.back()==0xEE&&!t.Finish(42,4));
        Image u=Staged();u.Release("load_channel_rearmed");assert(!u.staged&&!u.failed&&!std::strcmp(u.reason,"load_channel_rearmed"));
        Image v=Staged();assert(v.Arm(42,3,4,1000)&&v.Read(true,true,42,3,1001,buffer.data(),cap,cap,result));
        v.Release("peer_left_restart_required");assert(v.delivered&&!v.failed&&!v.armed&&!v.Finish(42,4)); // served read stays historical
        Image empty;empty.Release("nothing");assert(!std::strcmp(empty.reason,"empty"));
    }
    std::puts("transferred checkpoint: identity override, exact single native read, zeroed tail, WorldReady proof, release PASS");
}
