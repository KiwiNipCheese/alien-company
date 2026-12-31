#include "game/full_player_copy.h"
#include "game/full_player_recognition.h"
#include "game/full_player_input.h"
#include "game/full_player_equipment.h"
#include "game/full_player_paired.h"
#include "game/full_player_damage.h"
#include "net/session_timeouts.h"
#include <map>
#include <limits>
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp;
int main(){
    {
        uint8_t input[0x2950]{};full_player_input::Neutral(input);assert(full_player_input::IsNeutral(input));
        for(unsigned i=0;i<41;++i){input[i*0x40+0x3C]=0x11;assert(!full_player_input::IsNeutral(input));input[i*0x40+0x3C]=0x10;}
        for(unsigned offset:{0xA7Cu,0xAC0u,0x2944u}){
            full_player_input::StoreFloat(input,offset,std::numeric_limits<float>::quiet_NaN());assert(!full_player_input::IsNeutral(input));
            full_player_input::StoreFloat(input,offset,0.5f);assert(!full_player_input::IsNeutral(input));
            full_player_input::StoreFloat(input,offset,0);
        }
        input[0x294D]=1;assert(!full_player_input::IsNeutral(input));input[0x294D]=0;
        input[0x105C]=0;assert(!full_player_input::IsNeutral(input));input[0x105C]=1;
        assert(full_player_input::IsNeutral(input));
    }
    {
        using namespace full_player_input;
        PairedInbox<uint32_t,2> inbox;
        PairedInbox<uint32_t,2>::Event event;
        Frame f;f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.generation=7;f.sequence=1;f.capturedMs=1000;f.enabled=1;f.actions[12]=1;
        f.lease=2;assert(CurrentLease(f,2));assert(!CurrentLease(f,3));assert(!CurrentLease(f,0));
        assert(!inbox.Push(f,10,7,1000,false)); // Outside-window sample is discarded.
        assert(!inbox.Push(f,10,7,1000,true));
        ++f.sequence;assert(inbox.Push(f,10,7,1000,true));
        ++f.sequence;f.actions[12]=0;
        assert(!inbox.Push(f,10,7,1001,true)); // Later neutral does not erase event.
        assert(inbox.Pop(7,1002,true,event));assert(event.frame.sequence==2&&event.target==10);
        assert(!inbox.Pop(7,1002,true,event));
        f.actions[12]=1;++f.sequence;assert(inbox.Push(f,11,7,1002,true));
        ++f.sequence;assert(inbox.Push(f,12,7,1002,true));
        ++f.sequence;assert(!inbox.Push(f,13,7,1002,true));assert(inbox.dropped==1);
        assert(inbox.Pop(7,1002,true,event)&&event.target==11);
        assert(inbox.Pop(7,1002,true,event)&&event.target==12);
        ++f.sequence;assert(inbox.Push(f,14,7,1002,true));
        assert(!inbox.Pop(7,1251,true,event));assert(inbox.count==0);
        f.capturedMs=1300;++f.sequence;assert(inbox.Push(f,15,7,1300,true));
        assert(!inbox.Pop(7,1301,false,event));assert(!inbox.Pop(7,1301,true,event));
        assert(!inbox.Push(f,15,7,1301,true)); // Clear retains dedup watermark.
        ++f.sequence;assert(inbox.Push(f,16,7,1301,true));
        assert(!inbox.Pop(8,1302,true,event)); // Wrong-generation event never delivered.
        ++f.sequence;assert(inbox.Push(f,17,7,1301,true));
        ++f.sequence;f.enabled=0;assert(!inbox.Push(f,17,7,1301,true));
        assert(inbox.count==0);
    }
    {
        using namespace full_player_input;
        PairedInbox<uint32_t,2> inbox;
        PairedInbox<uint32_t,2>::Event event;
        Frame f;f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.generation=7;f.sequence=1;f.capturedMs=1000;f.enabled=1;f.actions[12]=1;
        assert(inbox.Push(f,10,7,1000,true));
        ++f.sequence;assert(inbox.Push(f,11,7,1000,true));
        // No native consumer ran for 251ms. Expired entries cannot force the
        // first fresh sample to wait for another capture/producer round.
        ++f.sequence;f.capturedMs=1251;assert(inbox.Push(f,12,7,1251,true));
        assert(inbox.count==1&&inbox.dropped==2);
        assert(inbox.Pop(7,1251,true,event)&&event.target==12);
        assert(!inbox.Push(f,12,7,1251,true)); // Expiry retains the watermark.
        // Pruning a wrapped queue preserves surviving events and their order.
        ++f.sequence;f.capturedMs=1252;assert(inbox.Push(f,13,7,1252,true));
        ++f.sequence;f.capturedMs=1400;assert(inbox.Push(f,14,7,1400,true));
        ++f.sequence;f.capturedMs=1503;assert(inbox.Push(f,15,7,1503,true));
        assert(inbox.dropped==3);
        assert(inbox.Pop(7,1503,true,event)&&event.target==14);
        assert(inbox.Pop(7,1503,true,event)&&event.target==15);
        // Native bit0 is sampled exactly. Do not invent held/pressed meanings
        // for the other bits or merge multiple admitted samples into one edge.
        for(uint8_t flags:{uint8_t(0x10),uint8_t(0x12),uint8_t(0xD2),uint8_t(0x93),uint8_t(0x11)}){
            ++f.sequence;f.actions[12]=flags;
            const bool expected=(flags&1)!=0;
            assert(inbox.Push(f,16,7,1503,true)==expected);
            assert(inbox.Pop(7,1503,true,event)==expected);
            if(expected)assert(event.frame.actions[12]==flags);
        }
    }
    {
        const uintptr_t base=0x400000,clone=0x100000,local=0x200000;
        std::map<uintptr_t,uint32_t> m{{clone,base+0xEF5D80},{clone+0x50,10},
            {local,base+0xEF5D80},{local+0x50,1},{clone+0x344,clone},{local+0x344,local}};
        auto read=[&](uintptr_t at,uint32_t* out){auto it=m.find(at);if(it==m.end())return false;*out=it->second;return true;};
        auto block=[&](uintptr_t component,uintptr_t cause,uint32_t amount=37){return FullPlayerFriendlyDamage(base,clone,10,local,1,component,cause,amount,read);};
        assert(block(clone+0x320,local));assert(block(local+0x320,clone));
        assert(!block(clone+0x320,local,0));assert(!block(clone+0x320,local,0xFFFF));
        assert(!block(clone+0x320,clone));assert(!block(local+0x320,local));
        assert(!block(clone+0x320,0));assert(!block(clone+0x320,0x300000));
        assert(!block(0x300320,local));assert(!block(clone+0x324,local));
        m[clone+0x344]=local;assert(!block(clone+0x320,local));m[clone+0x344]=clone;
        m[clone+0x50]=11;assert(!block(clone+0x320,local));m[clone+0x50]=10;
        m[local+0x50]=2;assert(!block(local+0x320,clone));m[local+0x50]=1;
        m.erase(local);assert(!block(clone+0x320,local));
    }
    {
        const uintptr_t base=0x400000,clone=0x100000,local=0x200000,joe=0x300000;
        const uintptr_t victim=0x40000,attacker=0x50000,profile=0x60000;
        std::map<uintptr_t,uint32_t> m{{clone,base+0xEF5D80},{clone+0x50,10},
            {clone+0x54,11},{clone+0x58,12},{clone+0x36C,victim},
            {joe,base+0xEF5D80},{joe+0x50,3},{joe+0x64,profile},{profile+4,2},
            {joe+0x36C,attacker},{joe+0x54,21},{joe+0x58,22},
            {victim,base+0xEAE278},{victim+4,clone},{victim+0xD0,joe},
            {victim+0xD4,3},{victim+0xB8,attacker},{victim+8,0},
            {victim+0xA8,21},{victim+0xAC,22},{victim+0x18,0x470100},
            {attacker,base+0xEAE1B8},{attacker+4,joe},{attacker+0x44,clone},
            {attacker+0x48,10},{attacker+0xD8,11},{attacker+0xDC,12},{attacker+0x18,0x460200}};
        auto read=[&](uintptr_t at,uint32_t* v){auto it=m.find(at);if(it==m.end())return false;*v=it->second;return true;};
        assert(FullPlayerPairedAction(base,clone,10,local,victim,0,read));
        assert(FullPlayerPairedAction(base,clone,10,local,attacker,1,read));
        assert(!FullPlayerPairedAction(base,clone,10,local,attacker,0,read));
        FullPlayerPairedInputTarget target;
        target.action=attacker;target.receiver=attacker+0x60;
        target.attacker=joe;target.attackerId=3;target.stamp=123;
        target.link=0x70000;target.pair[0]=11;target.pair[1]=12;
        auto bind=[&](){return BindFullPlayerPairedInput(base,clone,10,read,target);};
        assert(bind()&&target.victimAction==victim);
        const auto first=target;
        m[victim+8]=2;assert(!bind()&&target.victimAction==0);m[victim+8]=0;
        m[victim+0xB8]=attacker+4;assert(!bind());m[victim+0xB8]=attacker;
        m[victim+0xD0]=local;assert(!bind());m[victim+0xD0]=joe;
        m[victim+0xD4]=4;assert(!bind());m[victim+0xD4]=3;
        m[victim+0xAC]=23;assert(!bind());m[victim+0xAC]=22;
        m[joe+0x36C]=attacker+4;assert(!bind());m[joe+0x36C]=attacker;
        m[attacker+0x48]=11;assert(!bind());m[attacker+0x48]=10;
        const auto replacement=victim+0x1000;
        for(unsigned offset:{0u,4u,8u,0x18u,0xA8u,0xACu,0xB8u,0xD0u,0xD4u})m[replacement+offset]=m[victim+offset];
        m[clone+0x36C]=replacement;
        assert(bind()&&!first.SameLifetime(target)); // Same recipient, different victim action.
        m[clone+0x36C]=victim;assert(bind()&&first.SameLifetime(target));
        m[victim+0x18]+=0x100;
        assert(bind()&&!first.SameLifetime(target)); // Same reused storage, new victim incarnation.
        m[victim+0x18]-=0x100;m[attacker+0x18]+=0x100;
        assert(bind()&&!first.SameLifetime(target)); // New attacker incarnation, same pointers/key.
        m[attacker+0x18]-=0x100;assert(bind()&&first.SameLifetime(target));
        ++target.stamp;assert(!first.SameLifetime(target)); // Existing timestamp guard retained.
        target=first;
        unsigned currentReads=0;
        auto changed=[&](uintptr_t at,uint32_t* value){
            const bool ok=read(at,value);
            if(at==clone+0x36C&&++currentReads==2)*value=replacement;
            return ok;
        };
        assert(!BindFullPlayerPairedInput(base,clone,10,changed,target));
        assert(target.victimAction==0);
        m.erase(victim+8);assert(!bind());m[victim+8]=0;
        m[profile+4]=1;assert(!FullPlayerPairedAction(base,clone,10,local,victim,0,read));m[profile+4]=2;
        m[attacker+0x44]=local;assert(!FullPlayerPairedAction(base,clone,10,local,victim,0,read));m[attacker+0x44]=clone;
        m[clone+0x50]=11;assert(!FullPlayerPairedAction(base,clone,10,local,victim,0,read));m[clone+0x50]=10;
        m[clone+0x36C]=0;assert(!FullPlayerPairedAction(base,clone,10,local,victim,0,read));m[clone+0x36C]=victim;
        m[victim]=base+0xEAE4B8;m[victim+0x78]=1;m[victim+0x80]=0;
        m[victim+0x6C]=21;m[victim+0x70]=22;
        for(unsigned i=0;i<18;++i)m[base+0x1307A48+i*0xB0]=0;
        m[base+0x1307A48+17*0xB0]=joe;
        assert(FullPlayerPairedAction(base,clone,10,local,victim,2,read));
        m[victim+0x80]=1;assert(FullPlayerPairedAction(base,clone,10,local,victim,2,read));m[victim+0x80]=0;
        m[base+0x1307A48+16*0xB0]=joe;assert(!FullPlayerPairedAction(base,clone,10,local,victim,2,read));
        m[attacker]=base+0xEAE4B8;m[attacker+0x78]=0;m[attacker+0x80]=0;
        m[attacker+0x6C]=11;m[attacker+0x70]=12;
        assert(FullPlayerPairedAction(base,clone,10,local,attacker,2,read));
        m[attacker+0x70]=13;assert(!FullPlayerPairedAction(base,clone,10,local,attacker,2,read));
    }
    {
        std::map<uintptr_t,uint32_t> memory{{0x1004,2},{0x100C,0x2000},{0x200C,44},
            {0x3008,0x4000},{0x4004,1},{0x400C,0x2000}};
        auto read=[&](uintptr_t at,uint32_t* out){auto it=memory.find(at);if(it==memory.end())return false;*out=it->second;return true;};
        full_player_equipment::Root root{0x1000,0x2000,44};
        assert(full_player_equipment::Contains(root,0x3000,read));
        assert(!full_player_equipment::Contains(root,0x5000,read));
        memory[0x200C]=45;assert(!full_player_equipment::Contains(root,0x3000,read));memory[0x200C]=44;
        memory[0x1004]=0;assert(!full_player_equipment::Contains(root,0x3000,read));memory[0x1004]=2;
        memory[0x400C]=0x3000;assert(!full_player_equipment::Contains(root,0x3000,read));
        memory[0x400C]=0x2000;memory[0x4004]=0;assert(!full_player_equipment::Contains(root,0x3000,read));
    }
    {
        using namespace full_player_input;
        uint8_t native[0x2950],before[0x2950];std::memset(native,0xA5,sizeof(native));
        std::memcpy(before,native,sizeof(native));
        Frame f;f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.generation=7;f.sequence=1;f.capturedMs=1000;f.enabled=1;f.direction=1;
        f.forward=1;f.magnitude=1;f.heading=0.5f;std::fill_n(f.actions,41,0xD2);
        Consumer receiver;assert(receiver.ApplyNew(native,f,7,1001,true));
        for(unsigned i=0;i<sizeof(native);++i){
            bool field=(i>=0xA7C&&i<0xA80)||(i>=0xAC0&&i<0xAC4)||
                (i>=0x2944&&i<0x2948)||i==0x294D||i==0x105C;
            for(unsigned a=0;a<41;++a)field=field||i==a*0x40+0x3C;
            if(!field)assert(native[i]==before[i]);
        }
        native[0x3C]=0x10; // Native consumer cleared the press; duplicate cannot resurrect it.
        assert(!receiver.ApplyNew(native,f,7,1002,true));assert(native[0x3C]==0x10);
        f.sequence=2;assert(receiver.ApplyNew(native,f,7,1003,true));assert(native[0x3C]==0xD2);
        f.sequence=1;assert(!receiver.ApplyNew(native,f,7,1004,true));
        assert(!receiver.ApplyNew(native,f,7,1251,true));assert(native[0x294D]==0&&native[0x105C]==1);
        for(unsigned i=0;i<41;++i)assert(native[i*0x40+0x3C]==0x10);
        f.sequence=3;assert(!receiver.ApplyNew(native,f,8,1005,true));
        assert(!receiver.ApplyNew(native,f,7,1005,false));
        f.forward=0;assert(!Valid(f,7,1005));f.forward=std::numeric_limits<float>::quiet_NaN();
        assert(!Valid(f,7,1005));f.forward=1;f.lateral=2;assert(!Valid(f,7,1005));f.lateral=0;
        f.capturedMs=0xFFFFFFF0;assert(Valid(f,7,10)); // Tick rollover, not signed future acceptance.
        f.capturedMs=1100;assert(!Valid(f,7,1000));
        f.capturedMs=1000;f.enabled=0;assert(receiver.ApplyNew(native,f,7,1005,true));
        assert(native[0x294D]==0&&native[0x3C]==0x10);
        f.enabled=1;f.sequence=4;f.actions[15]=0x93;
        assert(receiver.ApplyNew(native,f,7,1006,true));assert(native[0x3FC]==0x10);
    }
    {
        using namespace full_player_input;
        uint8_t native[0x2950]{};
        Frame f;f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.generation=1;f.sequence=10;f.capturedMs=1000;
        f.enabled=1;f.direction=1;f.forward=1;f.magnitude=1;
        Consumer receiver;assert(receiver.ApplyNew(native,f,1,1000,true));
        f.capturedMs=1250; // Rejected duplicate must not refresh accepted age.
        assert(!receiver.ApplyNew(native,f,1,1250,true));assert(native[0x294D]==1);
        f.capturedMs=1251;
        assert(!receiver.ApplyNew(native,f,1,1251,true));assert(native[0x294D]==0);
        f.sequence=9;f.capturedMs=1252;
        assert(!receiver.ApplyNew(native,f,1,1252,true));assert(native[0x294D]==0);
        f.sequence=11;
        assert(receiver.ApplyNew(native,f,1,1252,true));assert(native[0x294D]==1);
    }
    {
        using namespace full_player_input;
        uint8_t native[0x2950]{};
        Frame f;f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.generation=1;f.sequence=10;f.capturedMs=1000;
        f.enabled=1;f.heading=0.5f;
        Consumer receiver;assert(receiver.ApplyNew(native,f,1,1000,true));
        assert(receiver.presenting&&receiver.heading==0.5f);
        f.heading=2.0f;f.capturedMs=1200;
        assert(!receiver.ApplyNew(native,f,1,1200,true));
        assert(receiver.presenting&&receiver.heading==0.5f); // Rejected angle.
        f.sequence=9;
        assert(!receiver.ApplyNew(native,f,1,1201,true));
        assert(receiver.presenting&&receiver.heading==0.5f);
        f.capturedMs=1251;
        assert(!receiver.ApplyNew(native,f,1,1251,true));assert(!receiver.presenting);
        f.sequence=11;
        assert(receiver.ApplyNew(native,f,1,1251,true));assert(receiver.presenting);
        assert(!receiver.ApplyNew(native,f,1,1252,false));assert(!receiver.presenting);
        assert(!receiver.ApplyNew(native,f,1,1253,true));assert(!receiver.presenting);
        f.sequence=12;f.enabled=0;
        assert(receiver.ApplyNew(native,f,1,1254,true));assert(!receiver.presenting);
        f.sequence=13;f.enabled=1;
        assert(receiver.ApplyNew(native,f,1,1255,true));assert(receiver.presenting);
        f.sequence=14;f.heading=std::numeric_limits<float>::quiet_NaN();
        assert(!receiver.ApplyNew(native,f,1,1256,true));assert(!receiver.presenting);
    }
    {
        using namespace full_player_input;
        uint8_t native[0x2950]{};Consumer receiver;
        Frame f;f.generation=1;f.sequence=1;f.capturedMs=1000;f.enabled=1;
        f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.actions[0]=0x11;
        assert(receiver.ApplyNew(native,f,1,1000,true)&&receiver.presenting);
        auto malformed=f;malformed.sequence=2;malformed.aim.valid=0;
        assert(!receiver.ApplyNew(native,malformed,1,1001,true));
        assert(!receiver.presenting&&native[0x3C]==0x10&&receiver.sequence==1);
        malformed=f;malformed.sequence=2;malformed.aim.direction[2]=0;
        assert(!receiver.ApplyNew(native,malformed,1,1002,true));
        malformed=f;malformed.sequence=2;malformed.aim.bodyYaw=std::numeric_limits<float>::infinity();
        assert(!receiver.ApplyNew(native,malformed,1,1002,true));
        f.sequence=2;f.capturedMs=1003;
        assert(receiver.ApplyNew(native,f,1,1003,true)&&receiver.presenting);
        // Aim shares the original source clock; it cannot prolong an expired
        // input merely because a rejected duplicate carries a fresh timestamp.
        f.capturedMs=1254;f.aim.headPitch=0.8f;
        assert(!receiver.ApplyNew(native,f,1,1254,true));
        assert(!receiver.presenting&&receiver.acceptedMs==1003&&native[0x3C]==0x10);
    }
    {
        // An ordered action edge may be applied up to the ordered-event window
        // after capture (10-15 fps); movement keeps the 250 ms lease. A late
        // edge's held state gets the ordinary 250 ms duplicate grace from its
        // application, so the next duplicate update cannot release it at once.
        using namespace full_player_input;
        const uint32_t window=session_timeouts::kOrderedEventMaxAgeMs;
        uint8_t native[0x2950]{};Consumer receiver;
        Frame f;f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;f.generation=1;f.sequence=1;f.capturedMs=1000;
        f.enabled=1;f.actions[0]=0x11;
        assert(!Valid(f,1,1400)&&Valid(f,1,1400,window)&&Valid(f,1,1000+window,window)&&!Valid(f,1,1000+window+1,window));
        assert(!receiver.ApplyNew(native,f,1,1400,true)&&native[0x3C]==0x10); // movement lease
        f.sequence=2;assert(receiver.ApplyNew(native,f,1,1400,true,window)&&native[0x3C]==0x11&&receiver.presenting);
        assert(!receiver.ApplyNew(native,f,1,1650,true,window)&&native[0x3C]==0x11&&receiver.presenting);
        assert(!receiver.ApplyNew(native,f,1,1651,true,window)&&native[0x3C]==0x10&&!receiver.presenting);
        f.sequence=3;assert(!receiver.ApplyNew(native,f,1,1000+window+1,true,window)&&!receiver.presenting);
        // Movement frames keep capture-based duplicate aging.
        f.sequence=4;f.capturedMs=5000;assert(receiver.ApplyNew(native,f,1,5100,true)&&receiver.acceptedMs==5000);
    }
    assert(FullPlayerMeleePair(0x27B881,0x2084,0x3000,0x1000,0x2000,0x3000,0x4000,true));
    assert(FullPlayerMeleePair(0x27B881,0x4084,0x1000,0x1000,0x2000,0x3000,0x4000,true));
    assert(!FullPlayerMeleePair(0x27B881,0x2084,0x5000,0x1000,0x2000,0x3000,0x4000,true));
    assert(!FullPlayerMeleePair(0x27B882,0x2084,0x3000,0x1000,0x2000,0x3000,0x4000,true));
    assert(!FullPlayerMeleePair(0x27B881,0x5084,0x3000,0x1000,0x2000,0x3000,0x4000,true));
    assert(!FullPlayerMeleePair(0x27B881,0x2084,0x3000,0x1000,0x2000,0x3000,0x4000,false));
    assert(!FullPlayerMeleePair(0x27B881,0x2084,0x3000,0x1000,0x2000,0x3000,0x2000,true));
    uint8_t source[0xF0],out[0xF0],saved[0xF0];
    for(unsigned i=0;i<sizeof(source);++i)source[i]=static_cast<uint8_t>(i^0x69);
    uint32_t id=1;std::memcpy(source,&id,4);source[0x4C]=1;
    std::memset(source+0xA4,0,64);std::memcpy(source+0xA4,"THE_PLAYER",11);
    std::memcpy(saved,source,sizeof(source));assert(PrepareFullPlayerCopy(source,out,42));
    assert(!std::memcmp(source,saved,sizeof(source)));
    for(unsigned i=0;i<sizeof(source);++i)
        if(!(i<4 || (i>=0x0C&&i<=0x10) || (i>=0x2C&&i<0x30)))assert(out[i]==source[i]);
    assert(out[0x4C]==1 && !std::strcmp(reinterpret_cast<char*>(out+0xA4),"THE_PLAYER"));
    {
        uint8_t baseline[0xF0];std::memcpy(baseline,out,sizeof(baseline));
        const float root[]={-7.25f,14.125f,22.5f},yaw=-1.375f;
        assert(PrepareFullPlayerCopyAt(source,out,42,root,yaw));
        assert(!std::memcmp(out+0x50,root,12));assert(!std::memcmp(out+0x60,&yaw,4));
        const uint32_t zero=0;assert(!std::memcmp(out+0x5C,&zero,4));
        for(unsigned i=0;i<sizeof(out);++i)if(i<0x50||i>=0x64)assert(out[i]==baseline[i]);
        assert(!std::memcmp(source,saved,sizeof(source)));
        std::memcpy(baseline,out,sizeof(baseline));
        assert(!PrepareFullPlayerCopyAt(source,out,42,nullptr,yaw));
        assert(!PrepareFullPlayerCopyAt(source,out,42,root,std::numeric_limits<float>::quiet_NaN()));
        assert(!PrepareFullPlayerCopyAt(source,out,42,root,1000.f));
        float invalid[]={0,0,0};
        for(unsigned i=0;i<3;++i){
            invalid[i]=std::numeric_limits<float>::infinity();
            assert(!PrepareFullPlayerCopyAt(source,out,42,invalid,yaw));invalid[i]=0;
        }
        invalid[1]=100001.f;assert(!PrepareFullPlayerCopyAt(source,out,42,invalid,yaw));
        // Invalid placement never partially rewrites identity/request fields.
        assert(!std::memcmp(out,baseline,sizeof(out)));
    }
    assert(!PrepareFullPlayerCopy(source,out,1));assert(!PrepareFullPlayerCopy(source,out,0));
    source[0x4C]=0;assert(!PrepareFullPlayerCopy(source,out,42));source[0x4C]=1;
    source[0xA4]='X';assert(!PrepareFullPlayerCopy(source,out,42));
    for(uint32_t base : {0x400000u,0xA0000u,0x12000000u}){
        uint8_t native[0xD8],code[0xD8];full_player_recognition::Expected(native,base);
        assert(full_player_recognition::Make(native,code,base,0x31000000,0x31010000));
        for(unsigned i=0;i<sizeof(native);++i)
            if(!(i>=0x0E&&i<0x16)&&!(i>=0x7C&&i<0x85)&&!(i>=0x9B&&i<0xA4))assert(code[i]==native[i]);
        for(unsigned i=0;i<sizeof(native);++i){native[i]^=1;
            assert(!full_player_recognition::Make(native,code,base,0x31000000,0x31010000));native[i]^=1;}
        assert(!full_player_recognition::Make(native,code,base,0,0x31010000));
        assert(!full_player_recognition::Make(native,code,base,0x31000000,0x31000000));
    }
    std::puts("full player recipe and complete native relocation guards pass; native gameplay not exercised");
}
