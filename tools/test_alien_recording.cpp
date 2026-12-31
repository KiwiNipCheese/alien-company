// The same sealed-reader function used by AlienChannelRecordingSource and
// ReplayPrepare. No game, transport or native adapter is substituted here.
#include "net/alien_recording.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <utility>

namespace {
namespace ar=aimp::alien_recording;namespace aw=aimp::alien_wire;
namespace np=aimp::npc_position;namespace ns=aimp::npc_snapshot;
constexpr uint32_t Pid=77260,Generation=1,Source=485514093;
// Exact v167 native DRV2 payloads:
// record15078/seq330 -> record15157/seq332, same segment2, gravity0 -> 1.
constexpr uint8_t First[]={0x44,0x52,0x56,0x31,0x02,0x01,0x00,0x00,0x4a,0x01,0x00,0x00,0x02,0x00,0x00,0x00,0x44,0x96,0xf0,0x1c,0x00,0x00,0x00,0x00,0x06,0xae,0x5a,0x48,0xa0,0xa9,0x22,0x40,0x00,0x00,0xc0,0xd4,0xc0,0xa5,0xed,0x3f};
constexpr uint8_t Second[]={0x44,0x52,0x56,0x31,0x02,0x01,0x01,0x00,0x4c,0x01,0x00,0x00,0x02,0x00,0x00,0x00,0xa2,0x96,0xf0,0x1c,0x00,0x00,0x00,0x00,0x06,0xae,0x5a,0x48,0xa0,0xa9,0x22,0x40,0x00,0x00,0x40,0x26,0xf1,0xd7,0xed,0x3f};
struct Row {uint32_t at;std::vector<uint8_t> bytes;};
struct Fixture {
    std::vector<Row> rows;aw::Packet packet;
    Fixture(uint32_t incarnation=1,uint64_t revision=2){packet.epoch={11,22,Generation,Generation};packet.loadSequence=1;
        packet.incarnation=incarnation;packet.revision=revision;packet.present=true;packet.sourceMs=Source;
        Add(aw::Kind::Lifecycle,0,nullptr,0);
        np::State state;state.epoch=packet.epoch;state.path=aimp::authored_alien::Candidate().path;
        state.incarnation=incarnation;state.sequence=1;state.sampleTimeMs=Source+15000;state.health=100;
        uint8_t stateBytes[np::MaxBytes];auto size=np::Encode(false,state,stateBytes,sizeof(stateBytes));assert(size);
        packet.sourceMode=2;Add(aw::Kind::Motion,15000,stateBytes,size);packet.sourceMode=0;
        ns::Frame frame;frame.binding={11,Generation,aimp::npc_pose_wire::PathKey(state.path),1,7,incarnation,np::Manifest};
        frame.hostTick=state.sampleTimeMs;frame.maxHealth=frame.presentation.health=100;
        frame.presentation.bones.sequence=1;frame.presentation.bones.count=1;frame.presentation.bones.hash[0]=123;
        std::vector<uint8_t> encoded(ns::MaxBytes);size=ns::Encode(frame,encoded.data(),encoded.size());assert(size);
        packet.rig=7;uint8_t chunk[ns::MaxPacket];
        for(unsigned i=0;i<(size+ns::ChunkBytes-1)/ns::ChunkBytes;++i){
            const auto n=ns::Chunk(frame,encoded.data(),size,i,chunk);assert(n);Add(aw::Kind::Pose,15000,chunk,n);}
        packet.rig=0;Add(aw::Kind::Drive,15078,First,sizeof(First));Add(aw::Kind::Drive,15157,Second,sizeof(Second));
    }
    void Add(aw::Kind kind,uint32_t at,const uint8_t* payload,size_t size){
        packet.kind=kind;packet.payload=payload;packet.size=size;packet.sourceMs=Source+at;
        packet.activity={};if(kind==aw::Kind::Motion){np::State state;assert(np::Decode(false,payload,size,state));
            packet.activity={state.sampleTimeMs,9,false,false,false,7};}
        Row row{at,std::vector<uint8_t>(aw::MaxBytes)};const auto n=aw::Encode(packet,row.bytes.data(),row.bytes.size());assert(n);
        row.bytes.resize(n);rows.push_back(std::move(row));
    }
    size_t DriveIndex(uint32_t sequence)const{
        for(size_t i=0;i<rows.size();++i){aw::Packet p;assert(aw::Decode(rows[i].bytes.data(),rows[i].bytes.size(),p));
            if(p.kind==aw::Kind::Drive){aimp::alien_drive::Sample sample;assert(aimp::alien_drive::Decode(p.payload,p.size,sample));
                if(sample.sequence==sequence)return i;}}
        assert(false);return rows.size();
    }
    void ReplaceDriveAt(size_t index,const aimp::alien_drive::Sample& value){
        auto& row=rows[index];aw::Packet p;assert(aw::Decode(row.bytes.data(),row.bytes.size(),p));
        uint8_t bytes[aimp::alien_drive::Bytes];const auto n=aimp::alien_drive::Encode(value,bytes,sizeof(bytes));assert(n);
        p.payload=bytes;p.size=n;assert(aw::Encode(p,row.bytes.data(),row.bytes.size()));
    }
    void ReplaceDrive(uint32_t sequence,const aimp::alien_drive::Sample& value){ReplaceDriveAt(DriveIndex(sequence),value);}
    void ReplaceSecond(const aimp::alien_drive::Sample& value){ReplaceDriveAt(rows.size()-1,value);}
    void ReplaceMotion(const np::State& state,const aimp::alien_activity::Sample& activity,uint32_t driveSequence=0,uint32_t driveSegment=0){
        aw::Packet p;assert(aw::Decode(rows[1].bytes.data(),rows[1].bytes.size(),p)&&p.kind==aw::Kind::Motion);
        uint8_t bytes[np::MaxBytes];const auto n=np::Encode(false,state,bytes,sizeof(bytes));assert(n);
        p.payload=bytes;p.size=n;p.activity=activity;p.driveSequence=driveSequence;p.driveSegment=driveSegment;
        p.sourceMode=activity.actionType==76?5:(activity.actionType==77?1:(activity.actionType==18?3:2));
        std::vector<uint8_t> encoded(aw::MaxBytes);const auto size=aw::Encode(p,encoded.data(),encoded.size());assert(size);
        encoded.resize(size);rows[1].bytes=std::move(encoded);
    }
    void InsertMotion(const np::State& state,const aimp::alien_activity::Sample& activity,uint32_t at,uint32_t driveSequence=0,uint32_t driveSegment=0){
        aw::Packet p;assert(aw::Decode(rows[1].bytes.data(),rows[1].bytes.size(),p));
        uint8_t bytes[np::MaxBytes];p.payload=bytes;p.size=np::Encode(false,state,bytes,sizeof(bytes));p.activity=activity;p.sourceMs=Source+at;
        p.driveSequence=driveSequence;p.driveSegment=driveSegment;
        p.sourceMode=activity.actionType==76?5:(activity.actionType==77?1:(activity.actionType==18?3:2));
        Row row{at,std::vector<uint8_t>(aw::MaxBytes)};const auto n=aw::Encode(p,row.bytes.data(),row.bytes.size());assert(n);row.bytes.resize(n);
        const auto where=std::upper_bound(rows.begin(),rows.end(),at,[](uint32_t tick,const Row& old){return tick<old.at;});
        rows.insert(where,std::move(row));
    }
    std::string Seal()const{
        std::ostringstream file(std::ios::binary);uint8_t h[32]{};np::Put(h,ar::RecordMagic,4);h[4]=1;
        np::Put(h+8,Pid,4);np::Put(h+12,Generation,4);np::Put(h+16,Source,4);
        np::Put(h+20,15157,4);np::Put(h+24,rows.size(),4);np::Put(h+28,ns::Checksum(h,28),4);
        file.write(reinterpret_cast<char*>(h),sizeof(h));
        for(const auto& row:rows){uint8_t prefix[12]{};np::Put(prefix,row.at,4);np::Put(prefix+4,row.bytes.size(),4);
            np::Put(prefix+8,ns::Checksum(row.bytes.data(),row.bytes.size()),4);
            file.write(reinterpret_cast<char*>(prefix),sizeof(prefix));file.write(reinterpret_cast<const char*>(row.bytes.data()),row.bytes.size());}
        return file.str();
    }
};
bool Read(const std::string& bytes,uint32_t pid=Pid,uint32_t generation=Generation){
    std::istringstream file(bytes,std::ios::binary);std::vector<ar::Recorded> records;uint32_t source=0,recordGeneration=0,duration=0;
    const bool accepted=ar::Read(file,pid,generation,records,source,recordGeneration,duration);
    if(accepted){assert(source==Source&&recordGeneration==Generation&&duration==15157);bool pose=false,first=false,second=false;
        for(const auto& r:records){pose|=bool(r.pose);aw::Packet p;assert(aw::Decode(r.bytes.data(),r.bytes.size(),p));
            if(p.kind==aw::Kind::Drive){aimp::alien_drive::Sample d;assert(aimp::alien_drive::Decode(p.payload,p.size,d));first|=d.sequence==330;second|=d.sequence==332;}}
        assert(pose&&first&&second);}
    return accepted;
}
void GravityContinuityAndGuards(){
    Fixture fixture;const auto sealed=fixture.Seal();assert(Read(sealed)&&Read(sealed,Pid,Generation+1));
    assert(!Read(sealed,Pid+1)&&!Read(sealed,Pid,Generation+2));
    assert(!Read(sealed.substr(0,sealed.size()-1))&&!Read(sealed+"x"));
    aimp::alien_drive::Sample before,after;assert(aimp::alien_drive::Decode(First,sizeof(First),before));
    assert(aimp::alien_drive::Decode(Second,sizeof(Second),after));
    assert(before.segment==after.segment&&!before.gravity&&after.gravity);
    auto duplicate=after;duplicate.sequence=before.sequence;fixture.ReplaceSecond(duplicate);assert(!Read(fixture.Seal()));
    auto regressed=after;regressed.sourceMs=before.sourceMs-1;fixture.ReplaceSecond(regressed);assert(!Read(fixture.Seal()));
    auto excess=after;excess.displacement=before.displacement+1;assert(aimp::alien_drive::Valid(excess));
    fixture.ReplaceSecond(excess);assert(!Read(fixture.Seal())); // per-interval native100m/s bound
    auto expired=after;expired.sourceMs=Source+15157-251;fixture.ReplaceSecond(expired);assert(!Read(fixture.Seal()));
    fixture=Fixture{};fixture.rows.back().bytes[aw::HeaderBytes+4]=1;assert(!Read(fixture.Seal()));
}
void NativeActivityAndSourceLease(){
    Fixture fixture;aw::Packet p;assert(aw::Decode(fixture.rows[1].bytes.data(),fixture.rows[1].bytes.size(),p));
    np::State source;assert(np::Decode(false,p.payload,p.size,source)&&source.sampleTimeMs==Source+15000);
    assert(p.activity.sourceMs==source.sampleTimeMs&&p.activity.actionType==9&&!p.activity.hidden77);
    // Legitimate unhide transition: flags may clear before the native action77
    // lifetime retires. The envelope preserves these independent observations.
    fixture.ReplaceMotion(source,{source.sampleTimeMs,77,false,false,true,18});assert(Read(fixture.Seal()));
    fixture.rows[1].bytes[83]=0;assert(!Read(fixture.Seal()));
    fixture=Fixture{};np::Put(fixture.rows[1].bytes.data()+76,Source+14999,4);assert(!Read(fixture.Seal()));
    for(unsigned offset:{81u,82u,83u}){fixture=Fixture{};fixture.rows[1].bytes[offset]=2;assert(!Read(fixture.Seal()));}
    fixture=Fixture{};fixture.rows.front().bytes[76]=1;assert(!Read(fixture.Seal())); // Non-motion activity forbidden.
    for(uint32_t tick:{Source-1,Source+15000-251,Source+15000+51}){
        fixture=Fixture{};auto stale=source;stale.sampleTimeMs=tick;
        fixture.ReplaceMotion(stale,{tick,9,false,false,false,7});assert(!Read(fixture.Seal()));}
    fixture=Fixture{};auto edge=source;edge.sampleTimeMs=Source+15000-250;
    fixture.ReplaceMotion(edge,{edge.sampleTimeMs,9,false,false,false,7});assert(Read(fixture.Seal()));
    // A later row must not reopen an old clock or sequence just because it has
    // a correctly paired activity timestamp.
    fixture=Fixture{};fixture.rows.insert(fixture.rows.begin()+2,fixture.rows[1]);assert(!Read(fixture.Seal()));
    fixture=Fixture{};edge=source;++edge.sequence;edge.sampleTimeMs=source.sampleTimeMs-1;
    fixture.ReplaceMotion(edge,{edge.sampleTimeMs,9,false,false,false,7});
    auto old=fixture.rows[1];fixture=Fixture{};fixture.rows.insert(fixture.rows.begin()+2,old);assert(!Read(fixture.Seal()));
    // Preserve old recordings as historical evidence; never silently synthesize
    // the native activity that a genuine v2/76-byte envelope did not capture.
    for(const auto old:{std::pair<unsigned,uint8_t>{104,4},{84,3},{76,2}}){
        fixture=Fixture{};for(auto& row:fixture.rows){
            row.bytes.erase(row.bytes.begin()+old.first,row.bytes.begin()+aw::HeaderBytes);row.bytes[4]=old.second;}
        assert(!Read(fixture.Seal()));
    }
}
void NativeActionRevisions(){
    Fixture seed;aw::Packet packet;assert(aw::Decode(seed.rows[1].bytes.data(),seed.rows[1].bytes.size(),packet));
    np::State first;assert(np::Decode(false,packet.payload,packet.size,first));
    aimp::alien_activity::Sample action{first.sampleTimeMs,76,true,true,false,18};
    action.target[0]=12;action.target[1]=7.7f;action.target[2]=-4;action.speedIndex=2;
    seed.ReplaceMotion(first,action);assert(Read(seed.Seal()));
    auto second=first;++second.sequence;second.sampleTimeMs+=25;
    auto later=action;later.sourceMs=second.sampleTimeMs;later.hiddenBody=later.hiddenMode=false;
    auto fixture=seed;fixture.InsertMotion(second,later,15025);assert(Read(fixture.Seal())); // Flags are native observations, not new action identity.
    fixture=seed;auto changed=later;changed.target[0]+=.01f;fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    fixture=seed;changed=later;changed.speedIndex=1;fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    fixture=seed;changed=later;changed.actionType=75;changed.speedIndex=0;fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    fixture=seed;changed=later;changed.actionRevision=17;fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    fixture=seed;changed=later;++changed.actionRevision;changed.target[0]+=3;changed.speedIndex=0;
    fixture.InsertMotion(second,changed,15025);assert(Read(fixture.Seal())); // New exact native action may change inputs.
    fixture=seed;np::Put(fixture.rows[1].bytes.data()+84,0,4);assert(!Read(fixture.Seal()));
    fixture=seed;np::Put(fixture.rows[1].bytes.data()+100,3,4);assert(!Read(fixture.Seal()));
    fixture=seed;np::Put(fixture.rows[1].bytes.data()+88,0x7fc00000u,4);assert(!Read(fixture.Seal()));
    // Revision ordering is per native actor lifecycle, not a file-global counter.
    // A later absent lifecycle has no activity and cannot retain old action data.
    fixture=seed;aw::Packet absent;absent.kind=aw::Kind::Lifecycle;absent.epoch=packet.epoch;
    absent.loadSequence=packet.loadSequence;absent.incarnation=packet.incarnation;absent.revision=packet.revision+1;
    absent.sourceMs=Source+15157;Row end{15157,std::vector<uint8_t>(aw::MaxBytes)};
    const auto n=aw::Encode(absent,end.bytes.data(),end.bytes.size());assert(n);end.bytes.resize(n);fixture.rows.push_back(end);
    assert(Read(fixture.Seal()));
}
void AnimationDescriptorRevision(){
    Fixture seed;aw::Packet packet;assert(aw::Decode(seed.rows[1].bytes.data(),seed.rows[1].bytes.size(),packet));
    np::State first;assert(np::Decode(false,packet.payload,packet.size,first));
    aimp::alien_activity::Sample action{first.sampleTimeMs,18,true,true,false,27};
    action.descriptor.captured=true;action.descriptor.references[0]=aimp::authored_alien::Candidate().path;
    action.descriptor.keys[0]=0x1234;action.descriptor.scalar20=.25f;
    seed.ReplaceMotion(first,action);assert(Read(seed.Seal()));
    auto second=first;++second.sequence;second.sampleTimeMs+=25;
    auto later=action;later.sourceMs=second.sampleTimeMs;later.hiddenBody=later.hiddenMode=false;
    auto fixture=seed;fixture.InsertMotion(second,later,15025);assert(Read(fixture.Seal())); // Same native18, independently changed flags.
    fixture=seed;auto changed=later;++changed.descriptor.keys[0];fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    fixture=seed;changed=later;changed.descriptor.scalar20=.5f;fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    fixture=seed;changed=later;++changed.descriptor.references[0].ids[changed.descriptor.references[0].count-1];
    fixture.InsertMotion(second,changed,15025);assert(!Read(fixture.Seal()));
    ++changed.actionRevision;fixture=seed;fixture.InsertMotion(second,changed,15025);assert(Read(fixture.Seal()));
    fixture=seed;fixture.rows[1].bytes[aw::HeaderBytes]=1;assert(!Read(fixture.Seal()));
    fixture=seed;fixture.rows[1].bytes.erase(fixture.rows[1].bytes.begin()+aw::HeaderBytes);assert(!Read(fixture.Seal()));
}
void ExactMotionDriveDependencies(){
    Fixture seed;aw::Packet p;assert(aw::Decode(seed.rows[1].bytes.data(),seed.rows[1].bytes.size(),p));
    np::State motion;assert(np::Decode(false,p.payload,p.size,motion));++motion.sequence;
    aimp::alien_drive::Sample first,second;assert(aimp::alien_drive::Decode(First,sizeof(First),first));
    assert(aimp::alien_drive::Decode(Second,sizeof(Second),second));
    motion.sampleTimeMs=first.sourceMs+1;
    const aimp::alien_activity::Sample activity{motion.sampleTimeMs,9,false,false,false,7};
    auto fixture=seed;fixture.InsertMotion(motion,activity,15079,first.sequence,first.segment);assert(Read(fixture.Seal()));
    // The exact source cursor may reach the recorder after its root snapshot.
    // Both arrivals remain authentic; a whole-file dependency releases neither
    // lifetime nor freshness checks merely because transport order differs.
    auto delayed=fixture.rows[fixture.DriveIndex(first.sequence)];
    fixture.rows.erase(fixture.rows.begin()+fixture.DriveIndex(first.sequence));delayed.at=15079;
    fixture.rows.insert(fixture.rows.begin()+fixture.DriveIndex(second.sequence),delayed);assert(Read(fixture.Seal()));
    fixture=seed;fixture.InsertMotion(motion,activity,15079,first.sequence+1,first.segment);assert(!Read(fixture.Seal()));
    fixture=seed;fixture.InsertMotion(motion,activity,15079,first.sequence,first.segment+1);assert(!Read(fixture.Seal()));
    fixture=seed;fixture.InsertMotion(motion,activity,15079,second.sequence,second.segment);assert(!Read(fixture.Seal())); // Future command is not this root's cursor.
    // Per-packet leases are still fresh at both sides of the exact dependency
    // age boundary. Only the relationship between the two samples expires.
    auto old=first;old.sourceMs=Source+15157-250;motion.sampleTimeMs=Source+15157;
    auto later=activity;later.sourceMs=motion.sampleTimeMs;
    fixture=seed;fixture.ReplaceDrive(first.sequence,old);fixture.InsertMotion(motion,later,15157,first.sequence,first.segment);
    assert(Read(fixture.Seal()));--old.sourceMs;fixture.ReplaceDrive(first.sequence,old);assert(!Read(fixture.Seal()));
    // Two genuine native calls may complete in one millisecond. Their sequence
    // identities remain distinct; nearest-timestamp matching is forbidden.
    auto sameTick=second;sameTick.sourceMs=first.sourceMs;
    fixture=seed;fixture.ReplaceSecond(sameTick);motion.sampleTimeMs=first.sourceMs+1;later.sourceMs=motion.sampleTimeMs;
    fixture.InsertMotion(motion,later,15079,first.sequence,first.segment);assert(Read(fixture.Seal()));
    fixture=seed;fixture.ReplaceSecond(sameTick);fixture.InsertMotion(motion,later,15079,first.sequence+1,first.segment);assert(!Read(fixture.Seal()));
    // A numerically identical cursor from a prior incarnation cannot authorize
    // the new native body. The control has the exact same cursor in both lives.
    Fixture next(2,3);assert(aw::Decode(next.rows[1].bytes.data(),next.rows[1].bytes.size(),p));
    np::State nextMotion;assert(np::Decode(false,p.payload,p.size,nextMotion));nextMotion.sampleTimeMs=first.sourceMs+1;
    next.ReplaceMotion(nextMotion,later,first.sequence,first.segment);for(auto& row:next.rows)row.at=15157;
    fixture=seed;fixture.rows.insert(fixture.rows.end(),next.rows.begin(),next.rows.end());assert(Read(fixture.Seal()));
    next.rows.erase(next.rows.begin()+next.DriveIndex(first.sequence));fixture=seed;
    fixture.rows.insert(fixture.rows.end(),next.rows.begin(),next.rows.end());assert(!Read(fixture.Seal()));
    assert(Read(seed.Seal())); // Paired zero is a legitimate non-birth source observation.
}
}
int main(int argc,char** argv){
    GravityContinuityAndGuards();NativeActivityAndSourceLease();NativeActionRevisions();AnimationDescriptorRevision();ExactMotionDriveDependencies();
    // Optional exact retained v167 recording demonstrates explicit old-wire
    // refusal. Its preserved former decoder remains beside the build artifact.
    if(argc==2){std::ifstream file(argv[1],std::ios::binary);assert(file.is_open());
        uint8_t header[32]{},prefix[12]{},envelope[76]{};
        assert(file.read(reinterpret_cast<char*>(header),sizeof(header))&&np::Get(header,4)==ar::RecordMagic&&
            np::Get(header+8,4)==Pid&&np::Get(header+12,4)==Generation&&np::Get(header+16,4)==Source&&np::Get(header+20,4)==60297);
        assert(file.read(reinterpret_cast<char*>(prefix),sizeof(prefix))&&np::Get(prefix+4,4)>=76&&
            file.read(reinterpret_cast<char*>(envelope),sizeof(envelope))&&np::Get(envelope,4)==aw::Magic&&envelope[4]==2);
        file.clear();file.seekg(0);std::vector<ar::Recorded> records;uint32_t source=0,generation=0,duration=0;
        assert(!ar::Read(file,Pid,Generation,records,source,generation,duration));
        std::puts("retained native ALR1/v2: explicitly refused without captured native activity");}
    std::puts("alien_recording: production sealed reader, native activity clocks, old-wire refusal and DRV2 continuity guards PASS");
}
