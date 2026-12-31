#include "net/npc_lifecycle_wire.h"
#include <cassert>
#include <iostream>
#include <limits>

using namespace aimp::npc_lifecycle;
namespace np=aimp::npc_position;
namespace {
Packet Sample(){
    Packet p;p.epoch={0x0102030405060708ull,0x1112131415161718ull,2,3};
    p.event.path={6,{0x4AF05BFE,0x7560F209,0x6B437243,0x096D32DA,0x1571CE30,0xB360341C}};
    p.event.incarnation=7;p.event.revision=0x2122232425262728ull;p.event.sourceMs=0x31323334;return p;
}
Binding Bound(const Packet& p){return {p.event.path,p.event.incarnation};}
void Codec(){
    static_assert(HeaderBytes==80&&MaxBytes==336);
    std::array<uint8_t,MaxBytes+1> bytes{};Packet decoded;
    for(Kind kind:{Kind::Despawn,Kind::Applied}){
        auto p=Sample();p.kind=kind;const auto n=Encode(p,bytes.data(),bytes.size());
        assert(n==104&&bytes[0]=='N'&&bytes[1]=='L'&&bytes[2]=='C'&&bytes[3]=='1');
        assert(bytes[4]==1&&bytes[5]==uint8_t(kind)&&bytes[6]==6&&!bytes[7]);
        assert(bytes[8]==8&&bytes[15]==1&&bytes[16]==0x18&&bytes[23]==0x11&&bytes[24]==2&&bytes[28]==3);
        assert(bytes[32]==0x28&&bytes[39]==0x21&&bytes[40]==7&&bytes[44]==0x34&&bytes[47]==0x31);
        assert(np::HashMatches(bytes.data()+48)&&np::Get(bytes.data()+80,4)==0x4AF05BFE);
        assert(Decode(bytes.data(),n,decoded)&&decoded.kind==kind&&decoded.epoch==p.epoch&&SameEvent(decoded.event,p.event));
        for(size_t length=0;length<n;++length){decoded=p;assert(!Decode(bytes.data(),length,decoded));assert(!decoded.event.revision&&!decoded.epoch.Valid());}
        assert(!Decode(bytes.data(),n+1,decoded)&&!Decode(nullptr,n,decoded));
        for(unsigned offset:{0u,1u,2u,3u,4u,7u}){auto bad=bytes;bad[offset]^=1;assert(!Decode(bad.data(),n,decoded));}
        for(unsigned value:{2u,127u,255u}){auto bad=bytes;bad[5]=uint8_t(value);assert(!Decode(bad.data(),n,decoded));}
        for(unsigned count:{0u,1u,65u,255u}){auto bad=bytes;bad[6]=uint8_t(count);assert(!Decode(bad.data(),n,decoded));}
        for(unsigned i=0;i<32;++i){auto bad=bytes;bad[48+i]^=1;assert(!Decode(bad.data(),n,decoded));}
        for(unsigned offset:{8u,16u,24u,28u,32u,40u}){
            auto bad=bytes;np::Put(bad.data()+offset,0,(offset==8||offset==16||offset==32)?8:4);assert(!Decode(bad.data(),n,decoded));
        }
        for(unsigned i=0;i<p.event.path.count;++i){auto bad=bytes;np::Put(bad.data()+HeaderBytes+4*i,0,4);assert(!Decode(bad.data(),n,decoded));}
        auto wrongRoot=bytes;np::Put(wrongRoot.data()+HeaderBytes,0x12345678,4);assert(!Decode(wrongRoot.data(),n,decoded));
        bytes.fill(0xAB);assert(!Encode(p,bytes.data(),n-1));for(auto b:bytes)assert(b==0xAB);
        assert(!Encode(p,nullptr,n));
    }
    auto p=Sample();p.event.path.count=64;
    for(unsigned i=1;i<64;++i)p.event.path.ids[i]=i;
    p.event.revision=std::numeric_limits<uint64_t>::max();p.event.incarnation=std::numeric_limits<uint32_t>::max();
    for(uint32_t source:{0u,0xFFFFFFFFu}){
        p.event.sourceMs=source;assert(Encode(p,bytes.data(),MaxBytes)==MaxBytes);
        assert(Decode(bytes.data(),MaxBytes,decoded)&&SameEvent(decoded.event,p.event));
    }
    assert(!Decode(bytes.data(),MaxBytes+1,decoded));
    p.event.path.count=2;assert(Encode(p,bytes.data(),bytes.size())==HeaderBytes+8);
    auto bad=p;bad.kind=Kind(2);assert(!Valid(bad)&&!Encode(bad,bytes.data(),bytes.size()));
    bad=p;bad.event.revision=0;assert(!Valid(bad)&&!SameEvent(bad.event,bad.event));
    bad=p;bad.event.incarnation=0;assert(!Valid(bad));
    bad=p;bad.event.path.count=65;assert(!Valid(bad));
    bad=p;bad.event.path.ids[1]=0;assert(!Valid(bad));
    bad=p;bad.event.path.ids[0]=1;assert(!Valid(bad));
    bad=p;bad.epoch={};assert(!Valid(bad));
    // Accepted mutations must still be canonical packets, without ignored or
    // implicitly normalised wire bytes that could conceal equivocation.
    p=Sample();const auto n=Encode(p,bytes.data(),bytes.size());
    for(size_t i=0;i<n;++i)for(unsigned bit=0;bit<8;++bit){auto mutated=bytes;mutated[i]^=uint8_t(1u<<bit);
        if(Decode(mutated.data(),n,decoded)){
            std::array<uint8_t,MaxBytes> encoded{};assert(Valid(decoded)&&Encode(decoded,encoded.data(),encoded.size())==n);
            for(size_t j=0;j<n;++j)assert(mutated[j]==encoded[j]);
        }
    }
}
void ExplicitLifetime(){
    Receiver receiver;auto p=Sample();Event out;const auto binding=Bound(p);
    assert(receiver.Accept(7,p)==Result::Rejected&&!receiver.Enroll(binding));
    assert(!receiver.Bind(0,p.epoch,nullptr,0)&&!receiver.Bind(7,{},nullptr,0));
    assert(!receiver.Bind(7,p.epoch,nullptr,1));
    assert(receiver.Bind(7,p.epoch,nullptr,0));
    assert(receiver.Accept(7,p)==Result::Rejected&&!receiver.Read(binding,out));
    assert(receiver.Enroll(binding)&&receiver.Enroll(binding));
    assert(receiver.Accept(8,p)==Result::Rejected);
    for(unsigned field=0;field<4;++field){auto wrong=p;
        if(field==0)++wrong.epoch.hostNonce;if(field==1)++wrong.epoch.clientNonce;
        if(field==2)++wrong.epoch.hostGeneration;if(field==3)++wrong.epoch.clientGeneration;
        assert(receiver.Accept(7,wrong)==Result::Rejected);
    }
    auto wrong=p;wrong.kind=Kind::Applied;assert(receiver.Accept(7,wrong)==Result::Rejected);
    wrong=p;++wrong.event.incarnation;assert(receiver.Accept(7,wrong)==Result::Rejected&&receiver.Admits(Bound(wrong)));
    wrong=p;--wrong.event.incarnation;assert(receiver.Accept(7,wrong)==Result::Rejected&&!receiver.Admits(Bound(wrong))&&!receiver.Enroll(Bound(wrong)));
    wrong=p;wrong.event.revision=0;assert(receiver.Accept(7,wrong)==Result::Rejected);
    assert(receiver.Accept(7,p)==Result::New&&receiver.Read(binding,out)&&SameEvent(out,p.event));
    assert(receiver.Accept(7,p)==Result::Duplicate);
    assert(receiver.Enroll(binding)&&receiver.Accept(7,p)==Result::Duplicate); // Never clears the tombstone.
    for(int delta:{-1,1}){wrong=p;wrong.event.revision+=delta;assert(receiver.Accept(7,wrong)==Result::Rejected);}
    wrong=p;++wrong.event.sourceMs;assert(receiver.Accept(7,wrong)==Result::Rejected);
    assert(receiver.Read(binding,out)&&SameEvent(out,p.event));
    // There is no timestamp expiry which permits a different terminal event or
    // a replacement incarnation to inherit this path's earlier admission.
    wrong=p;wrong.event.sourceMs=0;assert(receiver.Accept(7,wrong)==Result::Rejected);
    ++wrong.event.incarnation;assert(receiver.Accept(7,wrong)==Result::Rejected&&!receiver.Read(Bound(wrong),out));
    receiver.Clear();assert(!receiver.Read(binding,out)&&receiver.Accept(7,p)==Result::Rejected);
    // A new lifetime requires an explicit authority/binding operation.
    ++p.epoch.clientGeneration;++p.event.incarnation;p.event.revision=1;p.event.sourceMs=0;
    const auto next=Bound(p);assert(receiver.Bind(7,p.epoch,&next,1));
    assert(receiver.Accept(7,Sample())==Result::Rejected&&receiver.Accept(7,p)==Result::New);
}
// The level removes a character and makes it again from the same script pair: the next life is enrolled, ended and followed like the
// first, and nothing of an earlier one comes back.
void SecondLife(){
    Receiver receiver;auto first=Sample();Event out;assert(receiver.Bind(7,first.epoch,nullptr,0)&&receiver.Enroll(Bound(first)));
    assert(receiver.Accept(7,first)==Result::New);
    auto second=first;second.event.incarnation+=5;++second.event.revision;
    assert(receiver.Accept(7,second)==Result::Rejected&&receiver.Admits(Bound(second))&&receiver.Enroll(Bound(second)));
    assert(!receiver.Read(Bound(second),out)&&!receiver.Admits(Bound(first))&&!receiver.Enroll(Bound(first))&&receiver.Accept(7,first)==Result::Rejected);
    assert(receiver.Enroll(Bound(second))&&receiver.Accept(7,second)==Result::New&&receiver.Read(Bound(second),out)&&SameEvent(out,second.event));
    auto third=second;third.event.incarnation+=1;assert(receiver.Enroll(Bound(third))&&!receiver.Read(Bound(second),out));
}
void IndependentActorsAndCapacity(){
    // The actual initial eight TECH_COMMS Android paths share their leaf and
    // intermediate graph IDs. The entire ordered path must remain the key.
    constexpr uint32_t parents[]={0x03B98110,0x096D32DA,0x1D1C6D44,0x399F51C0,0x4A1A783D,0xA401A2F7,0xCBB09D48,0xFA736757};
    std::array<Binding,8> bindings{};auto p=Sample();
    for(unsigned i=0;i<bindings.size();++i){bindings[i]=Bound(p);bindings[i].path.ids[3]=parents[i];bindings[i].incarnation=i+1;}
    Receiver receiver;assert(receiver.Bind(7,p.epoch,bindings.data(),unsigned(bindings.size())));
    for(unsigned i=0;i<bindings.size();++i){
        p.event.path=bindings[i].path;p.event.incarnation=bindings[i].incarnation;
        p.event.revision=100-i;p.event.sourceMs=uint32_t(0xFFFFFFFCu+i);
        assert(receiver.Accept(7,p)==Result::New&&receiver.Accept(7,p)==Result::Duplicate);
    }
    for(unsigned i=0;i<bindings.size();++i){Event out;assert(receiver.Read(bindings[i],out)&&out.revision==100-i);}
    p.event.path=bindings[0].path;p.event.incarnation=bindings[0].incarnation;p.event.revision=100;p.event.sourceMs=0xFFFFFFFC;
    assert(receiver.Accept(7,p)==Result::Duplicate); // Old global revision remains an exact retry after other actors.
    auto unknown=p;unknown.event.path.ids[2]^=1;assert(receiver.Accept(7,unknown)==Result::Rejected);
    auto duplicate=bindings;duplicate[1]=duplicate[0];assert(!receiver.Bind(7,p.epoch,duplicate.data(),unsigned(duplicate.size())));
    assert(receiver.Accept(7,p)==Result::Rejected); // Failed bind is closed, with no partially accepted roster.
    duplicate=bindings;duplicate[1].incarnation=0;assert(!receiver.Bind(7,p.epoch,duplicate.data(),unsigned(duplicate.size())));
    assert(receiver.Bind(7,p.epoch,nullptr,0));
    std::array<Binding,Receiver::Capacity> full{};
    for(unsigned i=0;i<full.size();++i){full[i]=Bound(p);full[i].path.ids[3]=i+1;assert(receiver.Enroll(full[i]));}
    auto extra=Bound(p);extra.path.ids[3]=999;assert(!receiver.Enroll(extra));
    assert(receiver.Enroll(full[0]));
    // A level has more characters than entries: the first ended life makes room for another path, a live one never does.
    auto ended=p;ended.event.path=full[3].path;ended.event.incarnation=full[3].incarnation;Event gone;
    assert(!receiver.Admits(extra)&&receiver.Accept(7,ended)==Result::New&&receiver.Admits(extra)&&receiver.Enroll(extra));
    assert(!receiver.Read(full[3],gone)&&receiver.Enroll(full[2])&&receiver.Enroll(full[4])&&!receiver.Admits(full[3]));
    assert(receiver.Bind(7,p.epoch,full.data(),unsigned(full.size())));
    assert(!receiver.Bind(7,p.epoch,full.data(),Receiver::Capacity+1));
}
}
int main(){Codec();ExplicitLifetime();SecondLife();IndependentActorsAndCapacity();std::cout<<"NPC lifecycle wire checks passed\n";}
