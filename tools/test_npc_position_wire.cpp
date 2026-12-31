#include "net/npc_position_wire.h"
#include <cassert>
#include <iostream>
#include <limits>

using namespace aimp::npc_position;
using Path=aimp::entity_path::Path;
namespace {
State Sample(){State s;s.epoch={0x0102030405060708ull,0x1112131415161718ull,2,3};s.sequence=17;s.incarnation=9;
    s.path.count=6;s.path.ids={0x4AF05BFE,0x7560F209,0x6B437243,0xCBB09D48,0x1571CE30,0xB360341C};
    s.root[0]=-13.5f;s.root[1]=7.25f;s.root[2]=-65.25f;
    for(unsigned i=0;i<3;++i)s.physics[i]=s.root[i];s.yaw=1.5f;s.yawValid=true;s.sampleTimeMs=0x12345678;s.health=6400;s.paired=true;return s;}
bool Equal(const State& a,const State& b){
    if(!(a.epoch==b.epoch)||a.sequence!=b.sequence||a.incarnation!=b.incarnation||!SamePath(a.path,b.path)||a.health!=b.health||a.paired!=b.paired||a.yaw!=b.yaw||a.yawValid!=b.yawValid||a.sampleTimeMs!=b.sampleTimeMs||a.hidden!=b.hidden)return false;
    for(unsigned i=0;i<3;++i)if(a.root[i]!=b.root[i]||a.physics[i]!=b.physics[i])return false;return true;
}
void Handshakes(){
    std::array<uint8_t,HandshakeBytes+1> bytes{};Handshake ready{9,{0,123,0,4}},ack{9,Sample().epoch},decoded;
    for(bool isAck:{false,true}){const auto& h=isAck?ack:ready;
        assert(EncodeHandshake(isAck,h,bytes.data(),HandshakeBytes)==HandshakeBytes);
        assert(bytes[0]==0x4E&&bytes[1]==0x52&&bytes[2]==(isAck?0x41:0x51)&&bytes[3]==0x31);
        assert(bytes[4]==3);for(uint8_t version:{uint8_t(1),uint8_t(2)}){auto legacy=bytes;legacy[4]=version;assert(!DecodeHandshake(isAck,legacy.data(),HandshakeBytes,decoded));}
        assert(DecodeHandshake(isAck,bytes.data(),HandshakeBytes,decoded)&&decoded.challenge==h.challenge&&decoded.epoch==h.epoch);
        assert(!DecodeHandshake(!isAck,bytes.data(),HandshakeBytes,decoded));
        for(size_t n=0;n<HandshakeBytes;++n)assert(!DecodeHandshake(isAck,bytes.data(),n,decoded));
        assert(!DecodeHandshake(isAck,bytes.data(),HandshakeBytes+1,decoded));
        for(unsigned offset:{0u,1u,2u,3u,4u,5u,6u,7u}){auto bad=bytes;bad[offset]^=2;assert(!DecodeHandshake(isAck,bad.data(),HandshakeBytes,decoded));}
        for(unsigned i=0;i<32;++i){auto bad=bytes;bad[40+i]^=1;assert(!DecodeHandshake(isAck,bad.data(),HandshakeBytes,decoded));}
        auto bad=bytes;for(unsigned i=8;i<16;++i)bad[i]=0;assert(!DecodeHandshake(isAck,bad.data(),HandshakeBytes,decoded));
        assert(!EncodeHandshake(isAck,h,nullptr,HandshakeBytes));
        assert(!EncodeHandshake(isAck,h,bytes.data(),HandshakeBytes-1));
    }
    auto badReady=ready;badReady.epoch.hostNonce=1;assert(!EncodeHandshake(false,badReady,bytes.data(),bytes.size()));
    badReady=ready;badReady.epoch.hostGeneration=1;assert(!EncodeHandshake(false,badReady,bytes.data(),bytes.size()));
    badReady=ready;badReady.epoch.clientNonce=0;assert(!EncodeHandshake(false,badReady,bytes.data(),bytes.size()));
    badReady=ready;badReady.epoch.clientGeneration=0;assert(!EncodeHandshake(false,badReady,bytes.data(),bytes.size()));
    assert(!EncodeHandshake(true,ready,bytes.data(),bytes.size()));assert(!EncodeHandshake(false,ack,bytes.data(),bytes.size()));
    assert(!DecodeHandshake(false,nullptr,HandshakeBytes,decoded));
}
void Codecs(){
    std::array<uint8_t,MaxBytes+1> bytes{};State s=Sample(),decoded;
    for(bool feedback:{false,true}){
        const auto n=Encode(feedback,s,bytes.data(),bytes.size());assert(n==HeaderBytes+24&&n==136);
        assert(bytes[0]==0x4E&&bytes[1]==0x50&&bytes[2]==(feedback?0x46:0x53)&&bytes[3]==0x31);
        assert(bytes[8]==8&&bytes[15]==1&&bytes[16]==0x18&&bytes[23]==0x11);
        assert(bytes[24]==2&&bytes[28]==3&&bytes[32]==17&&bytes[36]==9);
        assert(bytes[HeaderBytes]==0xFE&&bytes[HeaderBytes+1]==0x5B&&bytes[HeaderBytes+2]==0xF0&&bytes[HeaderBytes+3]==0x4A);
        assert(bytes[4]==2&&bytes[104]==0x78&&bytes[107]==0x12&&bytes[108]==1);
        assert(Decode(feedback,bytes.data(),n,decoded)&&Equal(decoded,s));
        assert(!Decode(!feedback,bytes.data(),n,decoded));
        for(size_t shortN=0;shortN<n;++shortN)assert(!Decode(feedback,bytes.data(),shortN,decoded));
        assert(!Decode(feedback,bytes.data(),n+1,decoded));assert(!Decode(feedback,nullptr,n,decoded));
        for(unsigned offset:{0u,1u,2u,3u,4u,7u,110u,111u}){auto bad=bytes;bad[offset]^=1;assert(!Decode(feedback,bad.data(),n,decoded));}
        // Byte 109: the body's native visibility (the Alien's backstage hide), a strict bool.
        assert(bytes[109]==0&&!decoded.hidden);
        {auto hidden=s;hidden.hidden=true;assert(Encode(feedback,hidden,bytes.data(),bytes.size())==n&&bytes[109]==1);
            assert(Decode(feedback,bytes.data(),n,decoded)&&decoded.hidden&&Equal(decoded,hidden));
            for(unsigned flag:{2u,128u,255u}){auto bad=bytes;bad[109]=uint8_t(flag);assert(!Decode(feedback,bad.data(),n,decoded));}
            assert(Encode(feedback,s,bytes.data(),bytes.size())==n);}
        for(unsigned flag:{2u,128u,255u}){auto bad=bytes;bad[108]=uint8_t(flag);assert(!Decode(feedback,bad.data(),n,decoded));}
        auto legacy=bytes;legacy[4]=1;assert(!Decode(feedback,legacy.data(),n,decoded));
        for(unsigned boolByte:{2u,128u,255u}){auto bad=bytes;bad[6]=uint8_t(boolByte);assert(!Decode(feedback,bad.data(),n,decoded));}
        for(unsigned i=0;i<32;++i){auto bad=bytes;bad[40+i]^=1;assert(!Decode(feedback,bad.data(),n,decoded));}
        for(unsigned offset:{8u,16u,24u,28u,36u}){auto bad=bytes;const unsigned width=offset==8||offset==16?8:4;
            for(unsigned i=0;i<width;++i)bad[offset+i]=0;assert(!Decode(feedback,bad.data(),n,decoded));}
        for(unsigned offset=72;offset<=96;offset+=4)for(uint32_t bits:{0x7FC00000u,0x7F800000u,0xFF800000u,0x7F7FFFFFu}){
            auto bad=bytes;Put(bad.data()+offset,bits,4);assert(!Decode(feedback,bad.data(),n,decoded));}
        auto bad=bytes;Put(bad.data()+100,65536,4);assert(!Decode(feedback,bad.data(),n,decoded));
        bad=bytes;Put(bad.data()+HeaderBytes,1,4);assert(!Decode(feedback,bad.data(),n,decoded));
        bad=bytes;Put(bad.data()+HeaderBytes+4,0,4);assert(!Decode(feedback,bad.data(),n,decoded));
        for(unsigned count:{0u,1u,65u,255u}){bad=bytes;bad[5]=uint8_t(count);assert(!Decode(feedback,bad.data(),n,decoded));}
        bytes.fill(0xAB);assert(!Encode(feedback,s,bytes.data(),n-1));for(auto b:bytes)assert(b==0xAB);
        assert(!Encode(feedback,s,nullptr,n));
    }
    s.path.count=64;for(unsigned i=1;i<64;++i)s.path.ids[i]=i;s.health=65535;s.sequence=0;s.paired=false;
    s.root[0]=CoordinateLimit;s.physics[2]=-CoordinateLimit;s.yaw=YawLimit;
    assert(Encode(false,s,bytes.data(),MaxBytes)==MaxBytes);assert(Decode(false,bytes.data(),MaxBytes,decoded)&&Equal(s,decoded));
    assert(!Decode(false,bytes.data(),MaxBytes+1,decoded));
    s.path.count=2;assert(Encode(false,s,bytes.data(),bytes.size())==HeaderBytes+8);
    auto invalid=s;invalid.path.count=65;assert(!Encode(false,invalid,bytes.data(),bytes.size()));assert(!SamePath(invalid.path,invalid.path));
    for(unsigned dimension=0;dimension<3;++dimension){invalid=s;invalid.root[dimension]=100001;assert(!Valid(invalid));invalid=s;invalid.physics[dimension]=-100001;assert(!Valid(invalid));}
    invalid=s;invalid.yaw=std::numeric_limits<float>::quiet_NaN();assert(!Valid(invalid));
    invalid=s;invalid.yaw=YawLimit+.001f;assert(!Valid(invalid));invalid=s;invalid.yawValid=false;assert(!Valid(invalid));
    invalid=s;invalid.yawValid=false;invalid.yaw=-0.0f;assert(!Valid(invalid));invalid.yaw=0;
    assert(Valid(invalid));assert(Encode(false,invalid,bytes.data(),bytes.size())==HeaderBytes+8);
    assert(Decode(false,bytes.data(),HeaderBytes+8,decoded)&&!decoded.yawValid&&decoded.yaw==0);
    invalid=s;invalid.health=65536;assert(!Valid(invalid));invalid=s;invalid.incarnation=0;assert(!Valid(invalid));
    invalid=s;invalid.path.ids[0]=5;assert(!Valid(invalid));invalid=s;invalid.path.ids[1]=0;assert(!Valid(invalid));
    // Mutation corpus checks every byte and every bit. Any accepted mutation
    // must remain a canonical, identically re-encodable semantic state.
    s=Sample();const auto n=Encode(false,s,bytes.data(),bytes.size());
    for(size_t i=0;i<n;++i)for(unsigned bit=0;bit<8;++bit){auto mutated=bytes;mutated[i]^=uint8_t(1u<<bit);
        if(Decode(false,mutated.data(),n,decoded)){std::array<uint8_t,MaxBytes> encoded{};assert(Valid(decoded));assert(Encode(false,decoded,encoded.data(),encoded.size())==n);for(size_t j=0;j<n;++j)assert(encoded[j]==mutated[j]);}}
}
void Ordering(){
    Receiver r;State s=Sample(),out;uint32_t time=123;
    assert(!r.Accept(7,s,100));assert(!r.Read(s.path,100,out));
    assert(!r.Begin(0,s.epoch));assert(!r.Begin(7,{}));assert(r.Begin(7,s.epoch));
    assert(!r.Accept(8,s,100));auto wrong=s;++wrong.epoch.hostNonce;assert(!r.Accept(7,wrong,100));
    wrong=s;++wrong.epoch.clientNonce;assert(!r.Accept(7,wrong,100));wrong=s;++wrong.epoch.hostGeneration;assert(!r.Accept(7,wrong,100));
    wrong=s;++wrong.epoch.clientGeneration;assert(!r.Accept(7,wrong,100));wrong=s;wrong.root[0]=std::numeric_limits<float>::infinity();assert(!r.Accept(7,wrong,100));
    assert(r.Accept(7,s,100));assert(r.Read(s.path,100,out,&time)&&time==100&&Equal(s,out));
    assert(!r.Accept(7,s,499));assert(r.Read(s.path,599,out,&time)&&time==100);assert(!r.Read(s.path,600,out,&time)&&time==0);
    wrong=s;wrong.root[0]+=1;assert(!r.Accept(7,wrong,601));--wrong.sequence;assert(!r.Accept(7,wrong,601));
    ++s.sequence;assert(!r.Accept(7,s,99));assert(r.Accept(7,s,601));assert(!r.Read(s.path,600,out));assert(r.Read(s.path,601,out));
    wrong=s;wrong.sequence+=0x80000000u;assert(!r.Accept(7,wrong,602));
    // A newer lifetime may reset its sequence, but expiration cannot revive an
    // older lifetime, even with a higher sequence or a newer receipt time.
    const State old=s;++s.incarnation;s.sequence=0;assert(r.Accept(7,s,602));
    wrong=old;wrong.sequence=2000;assert(!r.Accept(7,wrong,2000));assert(!r.Read(s.path,2000,out));
    assert(!r.Accept(7,old,2001));s.sequence=1;assert(r.Accept(7,s,2001));
    auto newEpoch=s.epoch;++newEpoch.clientGeneration;assert(r.Begin(7,newEpoch));assert(!r.Read(s.path,2001,out));assert(!r.Accept(7,s,2002));
    s.epoch=newEpoch;s.incarnation=1;s.sequence=0;assert(r.Accept(7,s,2002));
    assert(r.Begin(8,newEpoch));assert(!r.Accept(7,s,2003));assert(r.Accept(8,s,2003));r.Clear();assert(!r.Read(s.path,2003,out));
    assert(r.Begin(7,s.epoch));s.sequence=0xFFFFFFFE;assert(r.Accept(7,s,0xFFFFFFF0));++s.sequence;assert(r.Accept(7,s,0xFFFFFFF1));
    ++s.sequence;assert(s.sequence==0&&r.Accept(7,s,10));assert(r.Read(s.path,509,out));assert(!r.Read(s.path,510,out));
    wrong=s;wrong.sequence=0xFFFFFFFF;assert(!r.Accept(7,wrong,511));
    assert(Newer(0,0xFFFFFFFF)&&!Newer(0xFFFFFFFF,0)&&!Newer(8,8)&&!Newer(0x80000008,8));
}
void CapacityAndIdentity(){
    Receiver r;auto s=Sample();assert(r.Begin(1,s.epoch));State out;const auto original=s.path;
    for(unsigned i=0;i<Receiver::Capacity;++i){s.path.ids[3]=i+1;assert(r.Accept(1,s,100+i));}
    auto fresh=s;fresh.path.ids[3]=999;assert(!r.Accept(1,fresh,200));assert(!r.Accept(1,fresh,10000));
    // Existing entries remain updatable when full, and same leaf/different
    // parent paths retain independent order and measurements.
    s.path.ids[3]=1;++s.sequence;s.root[0]=45;assert(r.Accept(1,s,201));assert(r.Read(s.path,201,out)&&out.root[0]==45);
    auto second=s.path;second.ids[3]=2;assert(r.Read(second,201,out)&&out.root[0]!=45);assert(!SamePath(second,s.path));
    assert(!r.Read(original,201,out));auto malformed=s.path;malformed.count=65;assert(!r.Read(malformed,201,out));
    // The entry silent for longest makes room after RetireMs; one that still speaks never does.
    for(unsigned i=1;i<Receiver::Capacity;++i){s.path.ids[3]=i+1;++s.sequence;assert(r.Accept(1,s,300+i));}
    auto spoken=s;spoken.path.ids[3]=1;assert(!r.Accept(1,fresh,201+Receiver::RetireMs-1));
    assert(r.Accept(1,fresh,201+Receiver::RetireMs)&&r.Read(fresh.path,201+Receiver::RetireMs,out)&&!r.Read(spoken.path,201+Receiver::RetireMs,out));
    r.Clear();assert(r.Begin(1,s.epoch));assert(r.Accept(1,fresh,0));
}
void SourceClock(){
    auto s=Sample();Receiver r;assert(r.Begin(7,s.epoch));s.sampleTimeMs=0xFFFFFFF0;
    std::array<uint8_t,MaxBytes> bytes{};State decoded;
    assert(Encode(false,s,bytes.data(),bytes.size()));assert(Decode(false,bytes.data(),HeaderBytes+24,decoded)&&decoded.sampleTimeMs==s.sampleTimeMs);
    assert(r.Accept(7,s,100));++s.sequence;s.sampleTimeMs=0;
    assert(Encode(false,s,bytes.data(),bytes.size()));assert(Decode(false,bytes.data(),HeaderBytes+24,decoded)&&decoded.sampleTimeMs==0);
    assert(r.Accept(7,s,110));++s.sequence;s.sampleTimeMs=16;assert(r.Accept(7,s,120));
    ++s.sequence;s.sampleTimeMs=15;assert(!r.Accept(7,s,130));s.sampleTimeMs=16;assert(r.Accept(7,s,130));
    ++s.sequence;s.sampleTimeMs=0x80000010;assert(!r.Accept(7,s,140));
    ++s.incarnation;s.sequence=0;s.sampleTimeMs=0;assert(r.Accept(7,s,140));
    // Source clock is used only for timeline differences, never local age.
    assert(r.Read(s.path,639,decoded)&&!r.Read(s.path,640,decoded));
}
void Measurements(){
    auto s=Sample();for(unsigned i=0;i<3;++i)s.root[i]=s.physics[i]=0;
    float root[3]={3,12,4},physics[3]={3,14,4};Drift d;
    assert(Measure(s,root,physics,d)&&d.horizontal==5&&d.vertical==12&&d.distance==13&&d.rootPhysicsError==2);
    s.physics[0]=7;assert(Measure(s,root,physics,d)&&d.rootPhysicsError==7);
    root[0]=std::numeric_limits<float>::quiet_NaN();assert(!Measure(s,root,physics,d)&&d.distance==0);
    root[0]=3;physics[0]=100001;assert(!Measure(s,root,physics,d));assert(!Measure(s,nullptr,physics,d));
    s.root[0]=CoordinateLimit;s.root[1]=CoordinateLimit;s.root[2]=CoordinateLimit;
    for(unsigned i=0;i<3;++i)root[i]=physics[i]=-CoordinateLimit;
    assert(Measure(s,root,physics,d)&&std::isfinite(d.distance));
}
}
int main(){Handshakes();Codecs();Ordering();CapacityAndIdentity();SourceClock();Measurements();std::cout<<"npc_position_wire v2: codec, handshake, identity, lifetime, source time/wrap, yaw validity, freshness, capacity and drift checks passed\n";return 0;}
