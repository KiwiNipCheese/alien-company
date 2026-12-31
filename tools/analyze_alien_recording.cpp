// Read-only ALR1 evidence decoder using production wire/pose codecs.
// No DLL loading, process access, packet injection or native calls.
// Build after the complete batch; run:
// analyze_alien_recording alien-recording.bin [--samples] [--require-present]
#include "net/alien_recording.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
namespace aw=aimp::alien_wire;
namespace np=aimp::npc_position;
namespace ns=aimp::npc_snapshot;
namespace pair=aimp::npc_paired;
namespace traversal=aimp::alien_traversal;
namespace drive=aimp::alien_drive;
namespace relocation=aimp::alien_relocation;
constexpr uint32_t RecordMagic=0x31524C41,RecordLimit=100000;
constexpr uint64_t DecoderHost=1; // Offline reassembler identity, never a peer.
void Need(bool valid,const char* reason){if(!valid)throw std::runtime_error(reason);}
void Vector(std::ostream& out,const float* v){out<<'['<<v[0]<<','<<v[1]<<','<<v[2]<<']';}
struct Motion {uint32_t at=0,mode=0;np::State state;aimp::alien_activity::Sample activity;uint32_t driveSequence=0,driveSegment=0;};
struct Health {uint32_t at=0;np::State state;};
struct Pose {uint32_t at=0,incarnation=0,sequence=0,mode=0,health=0,bones=0;uint64_t tick=0,rig=0;float root[3]{},yaw=0;};
struct Pair {uint32_t at=0;pair::Event event;};
struct Traversal {uint32_t at=0,incarnation=0;bool heartbeat=false;traversal::Event event;};
struct Drive {uint32_t at=0,incarnation=0;drive::Sample sample;};
struct Relocation {uint32_t at=0,incarnation=0;relocation::Event event;};
struct Lifetime {
    uint64_t revision=0,rig=0;uint32_t incarnation=0,beginAt=0,endAt=0;
    bool present=false;unsigned motions=0,poses=0,healthPackets=0,pairs=0,traversals=0,heartbeats=0,drives=0,relocations=0;
    uint32_t motionGap=0,poseGap=0,lastMotion=0,lastMotionSequence=0,lastPose=0,motionRegressions=0,duplicateMotionTimes=0;
    uint32_t firstHealth=0,lastHealth=0;bool healthSeen=false,rootSeen=false;
    float rootPhysicsMax=0,travel=0,firstRoot[3]{},lastRoot[3]{};
    std::map<uint32_t,unsigned> modes,actions;
    unsigned hiddenSamples=0,hidden77Samples=0;
};
struct Evidence {
    uint32_t pid=0,generation=0,source=0,duration=0,records=0,index=0,loadSequence=0;
    np::Epoch epoch;std::array<unsigned,18> kinds{};
    std::vector<Lifetime> lifetimes;std::vector<Motion> motion;std::vector<Pose> poses;std::vector<Health> health;
    std::vector<Pair> pairs;std::vector<Traversal> traversals;
    std::vector<Drive> drives;std::vector<Relocation> relocations;
    bool complete=false;std::string error;
};
bool RecordingKind(aw::Kind k){return k==aw::Kind::Lifecycle||k==aw::Kind::Motion||k==aw::Kind::Pose||
    k==aw::Kind::Health||k==aw::Kind::Pair||k==aw::Kind::Traversal||k==aw::Kind::TraversalHeartbeat||k==aw::Kind::Drive||k==aw::Kind::Relocation;}
void Decode(const char* path,Evidence& e){
    std::ifstream file(path,std::ios::binary);std::array<uint8_t,32> h{};
    Need(bool(file.read(reinterpret_cast<char*>(h.data()),h.size())),"recording_header_unreadable");
    Need(np::Get(h.data(),4)==RecordMagic&&h[4]==1&&!h[5]&&!h[6]&&!h[7]&&
         np::Get(h.data()+28,4)==ns::Checksum(h.data(),28),"recording_header_invalid");
    e.pid=uint32_t(np::Get(h.data()+8,4));e.generation=uint32_t(np::Get(h.data()+12,4));
    e.source=uint32_t(np::Get(h.data()+16,4));e.duration=uint32_t(np::Get(h.data()+20,4));e.records=uint32_t(np::Get(h.data()+24,4));
    Need(e.pid&&e.generation&&e.source&&e.records&&e.records<=RecordLimit&&e.duration<=120000,"recording_header_bounds");
    uint32_t previous=0,incarnation=0;uint64_t revision=0;bool present=false;
    pair::Event lastPair;traversal::Event lastTraversal;std::unique_ptr<ns::Receiver> receiver;
    drive::Buffer driveBuffer;drive::Sample lastDrive;relocation::Event lastRelocation;
    using RelocationKey=std::tuple<uint64_t,uint32_t,uint64_t>;
    std::set<RelocationKey> referencedRelocations,recordedRelocations;
    unsigned ordinaryDrives=0;
    const auto ended=[&]{return (!lastPair.actionRevision||lastPair.phase==pair::Phase::Ended)&&
        (!lastTraversal.revision||lastTraversal.phase==traversal::Phase::Ended);};
    const auto close=[&](uint32_t at){if(e.lifetimes.empty())return;auto& life=e.lifetimes.back();life.endAt=at;
        Need(ended(),"lifecycle_with_unfinished_action");
        Need(!life.present||(life.motions&&life.poses&&life.healthPackets&&ordinaryDrives),"present_lifetime_missing_motion_pose_health_or_drive");
        Need(!life.duplicateMotionTimes&&!life.motionRegressions,"motion_timeline_not_strictly_ordered");};
    for(e.index=0;e.index<e.records;++e.index){
        std::array<uint8_t,12> prefix{};Need(bool(file.read(reinterpret_cast<char*>(prefix.data()),prefix.size())),"record_prefix_truncated");
        const auto at=uint32_t(np::Get(prefix.data(),4)),size=uint32_t(np::Get(prefix.data()+4,4));
        Need(at>=previous&&at<=e.duration&&size>=aw::HeaderBytes&&size<=aw::MaxBytes,"record_order_or_size_invalid");
        std::array<uint8_t,aw::MaxBytes> bytes{};Need(bool(file.read(reinterpret_cast<char*>(bytes.data()),size)),"record_payload_truncated");
        Need(np::Get(prefix.data()+8,4)==ns::Checksum(bytes.data(),size),"record_checksum_invalid");
        aw::Packet p;Need(aw::Decode(bytes.data(),size,p)&&RecordingKind(p.kind),"production_wire_decode_refused");
        Need(p.epoch.hostGeneration==e.generation&&p.epoch.clientGeneration==e.generation,"record_generation_mismatch");
        if(!e.epoch.Valid()){e.epoch=p.epoch;e.loadSequence=p.loadSequence;}
        Need(e.epoch==p.epoch&&e.loadSequence==p.loadSequence,"record_epoch_changed");
        if(p.relocationRevision)referencedRelocations.emplace(p.revision,p.incarnation,p.relocationRevision);
        ++e.kinds[unsigned(p.kind)];previous=at;
        if(p.kind==aw::Kind::Lifecycle){
            Need(p.revision>=revision&&p.incarnation>=incarnation&&
                (p.revision!=revision||(p.present==present&&p.incarnation==incarnation)),"lifecycle_revision_regressed_or_changed");
            if(p.revision!=revision){
                close(at);receiver.reset();lastPair={};lastTraversal={};driveBuffer.Clear();lastDrive={};lastRelocation={};ordinaryDrives=0;
                revision=p.revision;incarnation=p.incarnation;present=p.present;
                Lifetime life;life.revision=revision;life.incarnation=incarnation;life.present=present;life.beginAt=at;e.lifetimes.push_back(life);
            }
        }else Need(revision&&p.revision==revision&&p.incarnation==incarnation&&present,"payload_without_current_present_lifetime");
        Need(!e.lifetimes.empty(),"initial_lifecycle_missing");auto& life=e.lifetimes.back();
        if(p.kind==aw::Kind::Drive){drive::Sample sample;
            Need(drive::Decode(p.payload,p.size,sample)&&driveBuffer.Push(sample),"native_drive_timeline_refused");
            Need(!lastDrive.sequence||np::Newer(sample.sequence,lastDrive.sequence),"native_drive_sequence_not_newer");
            const auto age=int32_t(e.source+at-sample.sourceMs);Need(age>=-50&&age<=250&&int32_t(sample.sourceMs-e.source)>=0,"native_drive_outside_source_lease");
            lastDrive=sample;if(sample.ordinary)++ordinaryDrives;
            ++life.drives;e.drives.push_back({at,incarnation,sample});
        }
        if(p.kind==aw::Kind::Relocation){relocation::Event event;
            Need(relocation::Decode(p.payload,p.size,event)&&event.revision>lastRelocation.revision,"native_relocation_revision_refused");
            Need(int32_t(event.beganMs-e.source)>=0&&uint32_t(e.source+at-event.sourceMs)<=250,"native_relocation_outside_source_lease");
            Need(!lastRelocation.revision||int32_t(event.beganMs-lastRelocation.sourceMs)>=0,"native_relocation_clock_regressed");
            recordedRelocations.emplace(p.revision,p.incarnation,event.revision);
            lastRelocation=event;++life.relocations;e.relocations.push_back({at,incarnation,event});
        }
        if(p.kind==aw::Kind::Motion||p.kind==aw::Kind::Health){
            np::State state;Need(np::Decode(false,p.payload,p.size,state),"native_position_payload_refused");
            if(p.kind==aw::Kind::Motion){
                const auto age=int32_t(e.source+at-state.sampleTimeMs);
                Need(age>=-50&&age<=250&&int32_t(state.sampleTimeMs-e.source)>=0,"native_motion_outside_source_lease");
                Need(!life.motions||np::Newer(state.sequence,life.lastMotionSequence),"native_motion_sequence_not_newer");
                if(life.motions){const auto delta=uint32_t(state.sampleTimeMs-life.lastMotion);
                    if(!delta)++life.duplicateMotionTimes;else if(delta>=0x80000000u)++life.motionRegressions;
                    else life.motionGap=(std::max)(life.motionGap,delta);}
                life.lastMotion=state.sampleTimeMs;life.lastMotionSequence=state.sequence;++life.motions;++life.modes[p.sourceMode];
                ++life.actions[p.activity.actionType];life.hiddenSamples+=p.activity.hiddenBody||p.activity.hiddenMode;
                life.hidden77Samples+=p.activity.hidden77;
                life.rootPhysicsMax=(std::max)(life.rootPhysicsMax,np::Distance(state.root,state.physics));
                if(life.rootSeen)life.travel+=np::Distance(state.root,life.lastRoot);
                else {memcpy(life.firstRoot,state.root,12);life.rootSeen=true;}
                memcpy(life.lastRoot,state.root,12);e.motion.push_back({at,p.sourceMode,state,p.activity,p.driveSequence,p.driveSegment});
            }else {++life.healthPackets;if(!life.healthSeen){life.firstHealth=state.health;life.healthSeen=true;}life.lastHealth=state.health;e.health.push_back({at,state});}
        }
        if(p.kind==aw::Kind::Pair){
            pair::Packet decoded;Need(pair::Decode(p.payload,p.size,decoded),"native_pair_payload_refused");const auto& v=decoded.event;
            if(pair::SameAction(lastPair,v))Need(np::Newer(v.eventSequence,lastPair.eventSequence)&&unsigned(v.phase)>unsigned(lastPair.phase),"pair_phase_or_sequence_regressed");
            else Need((!lastPair.actionRevision||(v.actionRevision>lastPair.actionRevision&&lastPair.phase==pair::Phase::Ended))&&v.phase!=pair::Phase::Ended,"pair_begin_missing_or_overlapping");
            if(v.phase!=pair::Phase::Ended){const auto age=int32_t(e.source+at-v.sampleTimeMs);Need(age>=-50&&age<=250,"pair_begin_outside_source_lease");}
            lastPair=v;++life.pairs;e.pairs.push_back({at,v});
        }
        if(p.kind==aw::Kind::Traversal||p.kind==aw::Kind::TraversalHeartbeat){
            traversal::Event v;Need(traversal::Decode(p.payload,p.size,v),"native_traversal_payload_refused");
            const bool heartbeat=p.kind==aw::Kind::TraversalHeartbeat;
            if(!heartbeat){
                if(traversal::SameAction(lastTraversal,v))Need(np::Newer(v.sequence,lastTraversal.sequence)&&lastTraversal.phase==traversal::Phase::Running&&v.phase==traversal::Phase::Ended,"traversal_phase_or_sequence_regressed");
                else {Need((!lastTraversal.revision||(v.revision>lastTraversal.revision&&lastTraversal.phase==traversal::Phase::Ended))&&v.phase==traversal::Phase::Running,"traversal_begin_missing_or_overlapping");
                    const auto age=int32_t(e.source+at-v.beganMs);Need(age>=-50&&age<=250&&int32_t(v.beganMs-e.source)>=0,"traversal_began_before_recording_or_expired");}
                lastTraversal=v;++life.traversals;
            }else ++life.heartbeats; // Source may emit heartbeat before reliable Begin in this file.
            e.traversals.push_back({at,incarnation,heartbeat,v});
        }
        if(p.kind==aw::Kind::Pose){
            if(!receiver){receiver=std::make_unique<ns::Receiver>();life.rig=p.rig;
                const ns::Binding binding{e.epoch.hostNonce,e.epoch.hostGeneration,aimp::npc_pose_wire::PathKey(aimp::authored_alien::Candidate().path),1,life.rig,incarnation,np::Manifest};
                Need(receiver->Begin(DecoderHost,binding),"pose_binding_refused");}
            Need(life.rig==p.rig,"pose_rig_changed_in_incarnation");
            const auto result=receiver->Accept(DecoderHost,p.payload,p.size,at);Need(result!=ns::Result::Rejected,"production_pose_reassembly_refused");
            if(result==ns::Result::Complete){
                auto frame=std::make_unique<ns::Frame>();Need(receiver->Read(at,*frame),"complete_pose_unreadable");
                Need(frame->hostTick<=UINT32_MAX,"pose_clock_outside_native_u32");const auto tick=uint32_t(frame->hostTick);
                if(life.poses&&np::Newer(tick,life.lastPose))life.poseGap=(std::max)(life.poseGap,tick-life.lastPose);
                life.lastPose=tick;++life.poses;Pose pose;pose.at=at;pose.incarnation=incarnation;pose.tick=frame->hostTick;
                pose.sequence=frame->presentation.bones.sequence;pose.mode=frame->presentation.mode;pose.health=frame->presentation.health;
                pose.bones=frame->presentation.bones.count;pose.rig=life.rig;pose.yaw=frame->presentation.yaw;memcpy(pose.root,frame->presentation.root,12);e.poses.push_back(pose);
            }
        }
    }
    Need(file.peek()==std::char_traits<char>::eof()&&!file.bad(),"recording_trailing_bytes_or_io_failure");
    for(const auto& dependency:referencedRelocations)
        Need(recordedRelocations.count(dependency)!=0,"native_relocation_dependency_missing_or_wrong_lifetime");
    Need(revision,"lifecycle_missing");close(e.duration);
    // The evidence decoder can impose extra coverage requirements, but never
    // admit a sealed file refused by the actual replay preflight. In particular
    // the native Motion/Drive dependency is order-independent and lifetime-
    // scoped; a timestamp-nearest cursor is not an equivalent receipt.
    file.clear();file.seekg(0);Need(bool(file),"production_reader_seek_failed");
    std::vector<aimp::alien_recording::Recorded> admitted;uint32_t source=0,generation=0,duration=0;
    Need(aimp::alien_recording::Read(file,e.pid,e.generation,admitted,source,generation,duration)&&
        source==e.source&&generation==e.generation&&duration==e.duration,"production_sealed_reader_refused");
    e.complete=true;
}
void Print(const Evidence& e,bool samples,bool requirePresent){
    auto& out=std::cout;out<<std::setprecision(9);bool present=false;for(const auto& life:e.lifetimes)present|=life.present;
    out<<"{\"schema\":1,\"wireAndRecordingValid\":"<<(e.complete?"true":"false")<<",\"alienPresent\":"<<(present?"true":"false")
       <<",\"requiresPresent\":"<<(requirePresent?"true":"false")<<",\"coverageAccepted\":"<<(e.complete&&(!requirePresent||present)?"true":"false")
       <<",\"nativeApplicationValidated\":false,\"twoPcValidated\":false,\"wireVersion\":"<<unsigned(aw::Version)<<",\"drivePayloadVersion\":"<<unsigned(drive::Version)
       <<",\"driveSemantics\":\"native_final_velocity_y_times_physics_dt\",\"physicalMotionReadbackSeparate\":true"
       <<",\"pid\":"<<e.pid<<",\"generation\":"<<e.generation
       <<",\"sourceStartMs\":"<<e.source<<",\"durationMs\":"<<e.duration<<",\"recordCount\":"<<e.records<<",\"recordsDecoded\":"<<e.index
       <<",\"error\":\""<<e.error<<"\",\"path\":\"4AF05BFE/7560F209/6B437243/0E1D6202/DD350CAA/B360341C\",\"loadSequence\":"<<e.loadSequence
       <<",\"epoch\":{\"hostNonce\":\""<<e.epoch.hostNonce<<"\",\"clientNonce\":\""<<e.epoch.clientNonce
       <<"\",\"hostGeneration\":"<<e.epoch.hostGeneration<<",\"clientGeneration\":"<<e.epoch.clientGeneration<<"},\"packetKinds\":{";
    bool comma=false;for(unsigned i=0;i<e.kinds.size();++i)if(e.kinds[i]){if(comma)out<<',';comma=true;out<<'"'<<i<<"\":"<<e.kinds[i];}out<<"},\"lifetimes\":[";
    comma=false;for(const auto& v:e.lifetimes){if(comma)out<<',';comma=true;
        out<<"{\"revision\":\""<<v.revision<<"\",\"incarnation\":"<<v.incarnation<<",\"present\":"<<(v.present?"true":"false")
           <<",\"beginAtMs\":"<<v.beginAt<<",\"endAtMs\":"<<v.endAt<<",\"motions\":"<<v.motions<<",\"completePoses\":"<<v.poses
           <<",\"rigKey\":\""<<v.rig<<"\",\"healthPackets\":"<<v.healthPackets<<",\"pairEvents\":"<<v.pairs
           <<",\"traversalEvents\":"<<v.traversals<<",\"traversalHeartbeats\":"<<v.heartbeats<<",\"nativeDriveSamples\":"<<v.drives
           <<",\"nativeRelocations\":"<<v.relocations<<",\"maximumMotionGapMs\":"<<v.motionGap
           <<",\"maximumPoseGapMs\":"<<v.poseGap<<",\"motionClockRegressions\":"<<v.motionRegressions<<",\"duplicateMotionTimes\":"<<v.duplicateMotionTimes
           <<",\"rootPhysicsMaximumMetres\":"<<v.rootPhysicsMax<<",\"travelMetres\":"<<v.travel<<",\"firstHealth\":"<<v.firstHealth<<",\"lastHealth\":"<<v.lastHealth<<",\"firstRoot\":";
        Vector(out,v.firstRoot);out<<",\"lastRoot\":";Vector(out,v.lastRoot);out<<",\"modes\":{";bool sep=false;
        for(const auto& mode:v.modes){if(sep)out<<',';sep=true;out<<'"'<<mode.first<<"\":"<<mode.second;}
        out<<"},\"hiddenSamples\":"<<v.hiddenSamples<<",\"hidden77Samples\":"<<v.hidden77Samples<<",\"actions\":{";sep=false;
        for(const auto& action:v.actions){if(sep)out<<',';sep=true;out<<'"'<<action.first<<"\":"<<action.second;}out<<"}}";}
    out<<"],\"healthEvents\":[";comma=false;for(const auto& item:e.health){if(comma)out<<',';comma=true;const auto& v=item.state;
        out<<"{\"atMs\":"<<item.at<<",\"sourceMs\":"<<v.sampleTimeMs<<",\"incarnation\":"<<v.incarnation<<",\"sequence\":"<<v.sequence<<",\"health\":"<<v.health<<'}';}
    out<<"],\"pairEvents\":[";comma=false;for(const auto& item:e.pairs){if(comma)out<<',';comma=true;const auto& v=item.event;
        out<<"{\"atMs\":"<<item.at<<",\"sourceMs\":"<<v.sampleTimeMs<<",\"incarnation\":"<<v.incarnation<<",\"revision\":\""<<v.actionRevision
           <<"\",\"sequence\":"<<v.eventSequence<<",\"phase\":"<<unsigned(v.phase)<<",\"end\":"<<unsigned(v.end)<<",\"victim\":"<<unsigned(v.victim)
           <<",\"descriptorIndex\":"<<v.descriptorIndex<<",\"descriptorKey\":\""<<v.descriptorKey<<"\"}";}
    out<<"],\"traversalEvents\":[";comma=false;for(const auto& item:e.traversals){if(item.heartbeat&&!samples)continue;if(comma)out<<',';comma=true;const auto& v=item.event;
        out<<"{\"atMs\":"<<item.at<<",\"incarnation\":"<<item.incarnation<<",\"heartbeat\":"<<(item.heartbeat?"true":"false")<<",\"revision\":\""<<v.revision
           <<"\",\"sequence\":"<<v.sequence<<",\"sourceMs\":"<<v.sourceMs<<",\"beganMs\":"<<v.beganMs<<",\"phase\":"<<unsigned(v.phase)
           <<",\"variant\":"<<unsigned(v.variant)<<",\"end\":"<<unsigned(v.end)<<",\"origin\":";Vector(out,v.origin);out<<",\"goal\":";Vector(out,v.goal);out<<'}';}
    out<<"],\"relocationEvents\":[";comma=false;for(const auto& item:e.relocations){if(comma)out<<',';comma=true;const auto& v=item.event;
        out<<"{\"atMs\":"<<item.at<<",\"incarnation\":"<<item.incarnation<<",\"revision\":\""<<v.revision<<"\",\"sourceMs\":"<<v.sourceMs
           <<",\"beganMs\":"<<v.beganMs<<",\"producer\":"<<unsigned(v.producer)<<",\"origin\":";Vector(out,v.origin);out<<",\"target\":";Vector(out,v.target);out<<'}';}
    out<<']';if(samples){out<<",\"driveSamples\":[";comma=false;for(const auto& item:e.drives){if(comma)out<<',';comma=true;const auto& v=item.sample;
        out<<"{\"atMs\":"<<item.at<<",\"incarnation\":"<<item.incarnation<<",\"sourceMs\":"<<v.sourceMs<<",\"sequence\":"<<v.sequence
           <<",\"segment\":"<<v.segment<<",\"ordinary\":"<<(v.ordinary?"true":"false")<<",\"gravity\":"<<(v.gravity?"true":"false")
           <<",\"displacement\":"<<v.displacement<<",\"simulationSeconds\":"<<v.simulationSeconds<<'}';}
        out<<"],\"motionSamples\":[";comma=false;for(const auto& item:e.motion){if(comma)out<<',';comma=true;const auto& v=item.state;
        out<<"{\"atMs\":"<<item.at<<",\"sourceMs\":"<<v.sampleTimeMs<<",\"incarnation\":"<<v.incarnation<<",\"sequence\":"<<v.sequence<<",\"mode\":"<<item.mode
           <<",\"driveSequence\":"<<item.driveSequence<<",\"driveSegment\":"<<item.driveSegment
           <<",\"actionType\":"<<unsigned(item.activity.actionType)<<",\"hiddenBody\":"<<(item.activity.hiddenBody?"true":"false")
           <<",\"hiddenMode\":"<<(item.activity.hiddenMode?"true":"false")<<",\"hidden77\":"<<(item.activity.hidden77?"true":"false")
           <<",\"actionRevision\":"<<item.activity.actionRevision<<",\"speedIndex\":"<<item.activity.speedIndex<<",\"activityTarget\":";
        Vector(out,item.activity.target);out<<",\"descriptorCaptured\":"<<(item.activity.descriptor.captured?"true":"false")<<",\"descriptorPaths\":[";
        for(unsigned i=0;i<4;++i){if(i)out<<',';out<<'[';const auto& path=item.activity.descriptor.references[i];
            for(unsigned j=0;j<path.count;++j){if(j)out<<',';out<<path.ids[j];}out<<']';}out<<']'
           <<",\"health\":"<<v.health<<",\"paired\":"<<(v.paired?"true":"false")<<",\"yawValid\":"<<(v.yawValid?"true":"false")<<",\"yaw\":"<<v.yaw<<",\"root\":";
        Vector(out,v.root);out<<",\"physics\":";Vector(out,v.physics);out<<'}';}
        out<<"],\"poseSamples\":[";comma=false;for(const auto& v:e.poses){if(comma)out<<',';comma=true;
            out<<"{\"atMs\":"<<v.at<<",\"hostTick\":"<<v.tick<<",\"incarnation\":"<<v.incarnation<<",\"sequence\":"<<v.sequence<<",\"mode\":"<<v.mode
               <<",\"health\":"<<v.health<<",\"bones\":"<<v.bones<<",\"rigKey\":\""<<v.rig<<"\",\"yaw\":"<<v.yaw<<",\"root\":";Vector(out,v.root);out<<'}';}out<<']';}
    out<<"}\n";
}
}
int main(int argc,char** argv){
    if(argc<2){std::cerr<<"Usage: analyze_alien_recording RECORDING [--samples] [--require-present]\n";return 2;}
    bool samples=false,requirePresent=false;for(int i=2;i<argc;++i){const std::string option=argv[i];
        if(option=="--samples")samples=true;else if(option=="--require-present")requirePresent=true;else {std::cerr<<"Unknown option\n";return 2;}}
    Evidence evidence;try{Decode(argv[1],evidence);}catch(const std::runtime_error& error){evidence.error=error.what();}
    Print(evidence,samples,requirePresent);bool present=false;for(const auto& life:evidence.lifetimes)present|=life.present;
    return evidence.complete&&(!requirePresent||present)?0:2;
}
