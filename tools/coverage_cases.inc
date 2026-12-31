// Behavioral coverage for the portable snapshot codec and admitted receiver.
// Included after Fixture/Pack/Feed in test_npc_snapshot.cpp.
#include <algorithm>
#include <random>
namespace {
using namespace aimp;
using Bytes=std::vector<uint8_t>;
Bytes Encoded(const Frame& f){Bytes b(MaxBytes);auto n=Encode(f,b.data(),b.size());assert(n);b.resize(n);return b;}
void Same(const Frame& a,const Frame& b){assert(Encoded(a)==Encoded(b));}
void InvalidFrame(const Frame& f){assert(!Valid(f));Bytes b(MaxBytes);assert(!Encode(f,b.data(),b.size()));}
void FieldCoverage(){
    auto base=Fixture(1,1);
    for(auto member:{&Binding::session,&Binding::load,&Binding::object,&Binding::templateKey,&Binding::rigKey}){
        auto f=base;f.binding.*member=0;InvalidFrame(f);
    }
    auto f=base;f.binding.incarnation=0;InvalidFrame(f);
    f=base;f.binding.manifest={};InvalidFrame(f);
    f=base;f.presentation.bones.sequence=0;InvalidFrame(f);
    for(uint32_t health:{0u,65536u}){f=base;f.maxHealth=health;InvalidFrame(f);}
    f=base;f.presentation.health=1001;InvalidFrame(f);
    f=base;f.action.kind=Activity(7);InvalidFrame(f);
    f=base;f.action.phase=65536;InvalidFrame(f);
    f=base;f.action.elapsedMs=3600001;InvalidFrame(f);
    f=base;f.action.target=1;InvalidFrame(f);
    f=base;f.action.targetIncarnation=1;InvalidFrame(f);
    for(unsigned axis=0;axis<3;++axis)for(float value:{1000.01f,-1000.01f,
        std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN()}){f=base;f.velocity[axis]=value;InvalidFrame(f);}
    f=base;f.action={};assert(Valid(f));
    auto unknown=f;f.action.revision=1;InvalidFrame(f);
    f=unknown;f.action.target=1;f.action.targetIncarnation=1;InvalidFrame(f);
    f=unknown;f.action.phase=1;InvalidFrame(f);
    f=unknown;f.action.elapsedMs=1;InvalidFrame(f);
    f=base;f.action.revision=0;InvalidFrame(f);
    f=base;f.action.kind=Activity::Dead;InvalidFrame(f);
    for(unsigned kind=0;kind<=6;++kind){f=base;f.action.kind=Activity(kind);
        if(!kind)f.action={};if(kind==6)f.presentation.health=0;assert(Valid(f));}
    f=base;f.maxHealth=f.presentation.health=65535;f.action.phase=65535;f.action.elapsedMs=3600000;
    f.velocity[0]=-1000;f.velocity[1]=1000;assert(Valid(f));
    // Every field carries a non-default value; byte equality also checks pose and sight data.
    f.binding.session=0xfedcba9876543210ULL;f.binding.load=0x8765432101234567ULL;
    f.binding.object=0x123456789abcdef0ULL;f.binding.templateKey=0xffffeeee11112222ULL;
    f.binding.rigKey=0x88889999aaaabbbbULL;f.binding.incarnation=0xfedcba98;
    for(unsigned i=0;i<32;++i)f.binding.manifest[i]=uint8_t(i+1);
    f.hostTick=0x1234567812345678ULL;f.presentation.bones.sequence=0xfedcba98;
    f.action.revision=0xabcdef0123456789ULL;f.action.target=0x9876543210abcdefULL;
    f.action.targetIncarnation=0x76543210;f.action.kind=Activity::Interaction;
    f.presentation.root[0]=-123.5f;f.presentation.root[1]=55.25f;f.presentation.root[2]=200;
    f.presentation.yaw=-1.75f;f.presentation.mode=255;f.presentation.posture=7;
    f.presentation.sight.valid=1;f.presentation.sight.upper.x=1;f.presentation.sight.lower.z=-2;
    f.presentation.bones.model[0].t[1]=3.5f;f.presentation.bones.model[0].s[2]=2;
    f.presentation.bones.model[0].q[2]=1;f.presentation.bones.model[0].q[3]=0;
    Frame out;auto bytes=Encoded(f);assert(Decode(bytes.data(),bytes.size(),out));Same(f,out);
    assert(bones::Get(bytes.data()+32)==0xfedcba98 && avatar::Get64(bytes.data()+8)==f.binding.session);
    assert(Checksum(reinterpret_cast<const uint8_t*>("123456789"),9)==0xcbf43926u);
    assert(Checksum(nullptr,0)==0);
}
void CodecCoverage(){
    auto f=Fixture(1,1);auto bytes=Encoded(f);Frame out;Bytes buffer(MaxBytes+1,0xa5);
    assert(!Encode(f,nullptr,MaxBytes));assert(!Encode(f,buffer.data(),MetaBytes-1));
    for(size_t n=MetaBytes;n<bytes.size();++n)assert(!Encode(f,buffer.data(),n));
    assert(Encode(f,buffer.data(),bytes.size())==bytes.size());assert(buffer[bytes.size()]==0xa5);
    assert(!Decode(nullptr,bytes.size(),out));assert(!Decode(buffer.data(),MaxBytes+1,out));
    for(size_t n=0;n<bytes.size();++n){out=f;assert(!Decode(bytes.data(),n,out));assert(!out.binding.Valid());}
    for(unsigned offset:{0u,4u,144u,148u,36u,108u}){
        auto bad=bytes;bad[offset]^=1;if(offset==108)bones::Put(bad.data()+offset,0);
        out=f;assert(!Decode(bad.data(),bad.size(),out));assert(!out.binding.Valid());
    }
    auto extra=bytes;extra.push_back(0);assert(!Decode(extra.data(),extra.size(),out));
    assert(!Chunk(f,nullptr,bytes.size(),0,buffer.data()));assert(!Chunk(f,bytes.data(),bytes.size(),0,nullptr));
    auto bad=f;bad.maxHealth=0;assert(!Chunk(bad,bytes.data(),bytes.size(),0,buffer.data()));
    assert(!Chunk(f,bytes.data(),0,0,buffer.data()));assert(!Chunk(f,bytes.data(),MaxBytes+1,0,buffer.data()));
    assert(!Chunk(f,bytes.data(),bytes.size(),1,buffer.data()));
}
void HeaderCoverage(){
    auto f=Fixture();auto packets=Pack(f);auto p=packets[0];Receiver r;Frame out=Fixture(77);
    assert(!r.Read(0,out)&&out.presentation.bones.sequence==77);
    assert(r.Accept(9,p.data(),p.size(),100)==Result::Rejected);
    auto binding=f.binding;binding.rigKey=0;assert(!r.Begin(9,binding));
    assert(r.Begin(9,f.binding));
    assert(r.Accept(9,nullptr,p.size(),100)==Result::Rejected);
    assert(r.Accept(9,p.data(),HeaderBytes-1,100)==Result::Rejected);
    assert(r.Accept(9,p.data(),MaxPacket+1,100)==Result::Rejected);
    for(unsigned offset:{0u,4u,8u,16u,24u,32u,40u,71u}){auto bad=p;bad[offset]^=1;
        assert(r.Accept(9,bad.data(),bad.size(),100)==Result::Rejected);}
    for(auto [offset,value]:std::vector<std::pair<unsigned,uint32_t>>{
        {36,0},{72,0},{72,uint32_t(MaxBytes+1)},{80,0},{80,MaxChunks+1},
        {80,1},{76,99},{84,0}}){auto bad=p;bones::Put(bad.data()+offset,value);
        assert(r.Accept(9,bad.data(),bad.size(),100)==Result::Rejected);}
    assert(r.Accept(9,p.data(),p.size()-1,100)==Result::Rejected);
    assert(Feed(r,f,100)==Result::Complete);assert(r.Read(100,out));Same(out,f);
    assert(!r.Read(351,out));Same(out,f);
    assert(Feed(r,Fixture(2),99)==Result::Rejected);
    assert(r.Begin(9,f.binding));assert(r.Accept(9,p.data(),p.size(),100)==Result::Partial);
    assert(r.Accept(9,packets[1].data(),packets[1].size(),99)==Result::Rejected);
    // Deadline is inclusive and duplicate arrivals do not move it.
    assert(r.Accept(9,p.data(),p.size(),349)==Result::Duplicate);
    for(size_t i=1;i<packets.size();++i)assert(r.Accept(9,packets[i].data(),packets[i].size(),350)==
        (i+1==packets.size()?Result::Complete:Result::Partial));
    auto old=Fixture(1);old.presentation.bones.sequence=0x80000001;
    assert(Feed(r,old,351)==Result::Rejected); // ambiguous half-range
    old.presentation.bones.sequence=0xffffffff;
    assert(Feed(r,old,351)==Result::Rejected); // old sequence
    assert(r.Begin(9,f.binding));assert(r.Accept(9,p.data(),p.size(),100)==Result::Partial);
    assert(Feed(r,Fixture(2),101)==Result::Complete); // newer sequence preempts incomplete old
    assert(r.Begin(9,f.binding));assert(r.Accept(9,p.data(),p.size(),100)==Result::Partial);
    auto fewer=Pack(Fixture(1,127));assert(r.Accept(9,fewer[0].data(),fewer[0].size(),101)==Result::Rejected);
}
void TransitionCoverage(){
    auto base=Fixture(10,1);base.action.target=42;base.action.targetIncarnation=2;base.action.phase=1;
    auto reject=[&](Frame next){Receiver r;Frame out;assert(r.Begin(9,base.binding));
        assert(Feed(r,base,100)==Result::Complete);assert(Feed(r,next,101)==Result::Rejected);
        assert(r.Read(101,out));Same(base,out);assert(!r.Fresh(351));};
    auto next=base;next.presentation.bones.sequence++;next.hostTick--;reject(next);
    next=base;next.presentation.bones.sequence++;next.action.revision--;next.action.kind=Activity::Unknown;
    next.action.target=0;next.action.targetIncarnation=0;next.action.phase=next.action.elapsedMs=0;reject(next);
    for(unsigned field=0;field<5;++field){next=base;next.presentation.bones.sequence++;
        switch(field){case 0:next.action.target++;break;case 1:next.action.targetIncarnation++;break;
        case 2:next.action.phase++;break;case 3:next.action.kind=Activity::Attack;break;case 4:next.action.elapsedMs--;break;}
        reject(next);
    }
    auto action=base.action;action.revision++;assert(!action.SameTransition(base.action));
    Receiver r;assert(r.Begin(9,base.binding));assert(Feed(r,base,100)==Result::Complete);
    next=base;next.presentation.bones.sequence++;next.action.revision++;next.action.elapsedMs=0;next.action.kind=Activity::Attack;
    assert(Feed(r,next,101)==Result::Complete);
    next.presentation.bones.sequence++;next.presentation.health=0;assert(Feed(r,next,102)==Result::Complete);
    next.presentation.bones.sequence++;assert(Feed(r,next,103)==Result::Complete); // dead remains dead
    // Recompute CRC after tampering so semantic validation, not CRC, rejects the payload.
    auto forged=[&](unsigned offset,uint32_t value){auto bytes=Encoded(base);bones::Put(bytes.data()+offset,value);
        Bytes packet(MaxPacket);auto n=Chunk(base,bytes.data(),bytes.size(),0,packet.data());assert(n);
        Receiver rr;assert(rr.Begin(9,base.binding));assert(rr.Accept(9,packet.data(),n,100)==Result::Rejected);};
    forged(144,1);forged(80,99);forged(36,11);
    for(unsigned offset:{8u,16u,24u,32u,48u})forged(offset,99);
    // Both payload sequence copies agree, but disagree with the chunk envelope.
    auto bytes=Encoded(base);bones::Put(bytes.data()+36,11);
    bones::Put(bytes.data()+MetaBytes+avatar::MetaBytes+8,11);
    Bytes packet(MaxPacket);auto n=Chunk(base,bytes.data(),bytes.size(),0,packet.data());
    assert(r.Begin(9,base.binding));assert(r.Accept(9,packet.data(),n,104)==Result::Rejected);
}
void RandomCoverage(){
    std::mt19937 rng(0x4e504331);Receiver r;Frame out;
    // Exhaust every supported bone count and resulting fragment boundary with shuffled delivery.
    for(unsigned count=1;count<=256;++count){auto f=Fixture(count,count);f.presentation.root[0]=float(int(rng()%2000)-1000);
        auto bytes=Encoded(f);assert(Decode(bytes.data(),bytes.size(),out));Same(f,out);
        auto packets=Pack(f);std::shuffle(packets.begin(),packets.end(),rng);assert(r.Begin(9,f.binding));
        for(size_t i=0;i<packets.size();++i){auto& p=packets[i];auto result=r.Accept(9,p.data(),p.size(),100+i);
            assert(result==(i+1==packets.size()?Result::Complete:Result::Partial));
            if(result==Result::Partial)assert(r.Accept(9,p.data(),p.size(),100+i)==Result::Duplicate);}
        assert(r.Read(120,out));Same(f,out);
    }
    // Single-bit damage anywhere in a complete encoded snapshot must not publish.
    auto f=Fixture(2,32);auto good=Pack(f);size_t bytes=Encoded(f).size();
    for(size_t byte=0;byte<bytes;++byte){assert(r.Begin(9,f.binding));auto prior=Fixture(1,32);
        assert(Feed(r,prior,100)==Result::Complete);auto packets=good;
        packets[byte/ChunkBytes][HeaderBytes+byte%ChunkBytes]^=uint8_t(1u<<(rng()%8));
        for(size_t i=0;i<packets.size();++i){auto& p=packets[i];assert(r.Accept(9,p.data(),p.size(),101)==
            (i+1==packets.size()?Result::Rejected:Result::Partial));}
        assert(r.Read(101,out));Same(out,prior);assert(!r.Fresh(351));
    }
    // Arbitrary and structured malformed buffers: every accepted decode must re-encode canonically.
    auto original=Encoded(Fixture(1,1));
    for(unsigned trial=0;trial<10000;++trial){Bytes bytes;
        if(trial%2){bytes=original;for(unsigned j=0;j<1+trial%5;++j)bytes[rng()%bytes.size()]^=uint8_t(1+rng()%255);}
        else {bytes.resize(rng()%(MaxPacket+32));for(auto& v:bytes)v=uint8_t(rng());}
        if(Decode(bytes.data(),bytes.size(),out)){auto canonical=Encoded(out);Frame twice;
            assert(Decode(canonical.data(),canonical.size(),twice));Same(out,twice);}
        assert(r.Begin(9,f.binding));assert(r.Accept(9,bytes.data(),bytes.size(),100)==Result::Rejected);
    }
}
void CoverageCases(){FieldCoverage();CodecCoverage();HeaderCoverage();TransitionCoverage();RandomCoverage();}
}
