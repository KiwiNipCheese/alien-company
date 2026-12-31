#pragma once
#include "net/alien_wire.h"
#include <istream>
#include <memory>
#include <set>
#include <map>
#include <tuple>
#include <vector>

namespace aimp::alien_recording {
// Sealed replay admission, shared by the production file entrypoint and offline
// fixtures. OS identity is supplied by the caller, never inferred from the file.
namespace aw=alien_wire;namespace np=npc_position;
constexpr uint32_t RecordMagic=0x31524C41,RecordLimit=100000;
constexpr uint64_t ReplayHost=0xfffffffffffffffeULL;
struct Recorded {uint32_t at=0;std::vector<uint8_t> bytes;std::unique_ptr<npc_snapshot::Frame> pose;};
inline bool RecordingKind(aw::Kind kind){return kind==aw::Kind::Lifecycle||kind==aw::Kind::Motion||kind==aw::Kind::Pose||kind==aw::Kind::Health||kind==aw::Kind::Pair||
    kind==aw::Kind::Traversal||kind==aw::Kind::TraversalHeartbeat||kind==aw::Kind::Drive||kind==aw::Kind::Relocation;}
inline bool Read(std::istream& file,uint32_t pid,uint32_t current,std::vector<Recorded>& records,uint32_t& source,uint32_t& generation,uint32_t& duration){
    records.clear();source=generation=duration=0;uint8_t h[32]{};
    if(!file.read(reinterpret_cast<char*>(h),sizeof(h))||np::Get(h,4)!=RecordMagic||h[4]!=1||h[5]||h[6]||h[7]||
       np::Get(h+8,4)!=pid||np::Get(h+28,4)!=npc_snapshot::Checksum(h,28))return false;
    generation=uint32_t(np::Get(h+12,4));source=uint32_t(np::Get(h+16,4));duration=uint32_t(np::Get(h+20,4));
    const auto count=uint32_t(np::Get(h+24,4));
    if(!generation||!source||!count||count>RecordLimit||duration>120000||
       (generation!=current&&(generation==UINT32_MAX||generation+1!=current)))return false;
    np::Epoch epoch;uint32_t sequence=0,previous=0,incarnation=0,motions=0,poses=0,drives=0;uint64_t revision=0;
    alien_drive::Buffer driveBuffer;alien_drive::Sample lastDrive;
    np::State lastMotion;
    alien_activity::Sample lastActivity;
    alien_relocation::Event lastRelocation;
    using RelocationKey=std::tuple<uint64_t,uint32_t,uint64_t>;
    std::set<RelocationKey> referencedRelocations,recordedRelocations;
    using DriveKey=std::tuple<uint64_t,uint32_t,uint32_t,uint32_t>;
    struct DriveReference {DriveKey key;uint32_t motionMs;};
    std::vector<DriveReference> referencedDrives;
    std::map<DriveKey,uint32_t> recordedDrives;
    bool present=false;std::unique_ptr<npc_snapshot::Receiver> receiver;uint64_t rig=0,poseDependency=0;uint32_t poseSequence=0;
    npc_paired::Event lastPair;alien_traversal::Event lastTraversal;
    const auto actionsEnded=[&]{return (!lastPair.actionRevision||lastPair.phase==npc_paired::Phase::Ended)&&
        (!lastTraversal.revision||lastTraversal.phase==alien_traversal::Phase::Ended);};
    for(uint32_t i=0;i<count;++i){
        uint8_t prefix[12]{};if(!file.read(reinterpret_cast<char*>(prefix),12))return false;
        Recorded record;record.at=uint32_t(np::Get(prefix,4));const auto size=uint32_t(np::Get(prefix+4,4));
        if(record.at<previous||record.at>duration||size<aw::HeaderBytes||size>aw::MaxBytes)return false;
        record.bytes.resize(size);if(!file.read(reinterpret_cast<char*>(record.bytes.data()),size)||
           npc_snapshot::Checksum(record.bytes.data(),size)!=np::Get(prefix+8,4))return false;
        aw::Packet p;if(!aw::Decode(record.bytes.data(),size,p)||!RecordingKind(p.kind)||
           p.epoch.hostGeneration!=generation||p.epoch.clientGeneration!=generation)return false;
        if(!epoch.Valid()){epoch=p.epoch;sequence=p.loadSequence;}
        if(!(epoch==p.epoch)||sequence!=p.loadSequence)return false;
        if(p.relocationRevision)referencedRelocations.emplace(p.revision,p.incarnation,p.relocationRevision);
        previous=record.at;
        if(p.kind==aw::Kind::Lifecycle){
            if(p.revision<revision||p.incarnation<incarnation||
               (p.revision==revision&&(p.present!=present||p.incarnation!=incarnation)))return false;
            if(p.revision!=revision){
                if(!actionsEnded()||(present&&(!motions||!poses||!drives)))return false;
                receiver.reset();rig=0;motions=poses=drives=0;driveBuffer.Clear();lastDrive={};lastMotion={};lastActivity={};lastRelocation={};
                poseDependency=0;poseSequence=0;
                lastPair={};lastTraversal={};
                revision=p.revision;incarnation=p.incarnation;present=p.present;
            }
        }else if(!revision||p.revision!=revision||p.incarnation!=incarnation||!present)return false;
        if(p.kind==aw::Kind::Motion){
            np::State motion;if(!np::Decode(false,p.payload,p.size,motion))return false;
            if(p.driveSequence)referencedDrives.push_back({{p.revision,p.incarnation,p.driveSequence,p.driveSegment},motion.sampleTimeMs});
            const auto age=int32_t(source+record.at-motion.sampleTimeMs);
            if(age< -50||age>250||int32_t(motion.sampleTimeMs-source)<0||
               (motions&&(!np::Newer(motion.sequence,lastMotion.sequence)||!np::Newer(motion.sampleTimeMs,lastMotion.sampleTimeMs))))return false;
            // The raw native action has a separate incarnation from motion.
            // Hidden flags can change before that action retires, but its
            // typed goal/speed/descriptor cannot change under the same revision.
            if(lastActivity.actionRevision&&(p.activity.actionRevision<lastActivity.actionRevision||
               (p.activity.actionRevision==lastActivity.actionRevision&&!alien_activity::SameAction(p.activity,lastActivity))))return false;
            lastMotion=motion;lastActivity=p.activity;++motions;
        }
        if(p.kind==aw::Kind::Relocation){
            alien_relocation::Event event;if(!alien_relocation::Decode(p.payload,p.size,event)||event.revision<=lastRelocation.revision||
               int32_t(event.beganMs-source)<0||uint32_t(source+record.at-event.sourceMs)>250||
               (lastRelocation.revision&&int32_t(event.beganMs-lastRelocation.sourceMs)<0))return false;
            lastRelocation=event;
            recordedRelocations.emplace(p.revision,p.incarnation,event.revision);
        }
        if(p.kind==aw::Kind::Drive){
            alien_drive::Sample sample;if(!alien_drive::Decode(p.payload,p.size,sample))return false;
            const auto age=int32_t(source+record.at-sample.sourceMs);if(age< -50||age>250||int32_t(sample.sourceMs-source)<0)return false;
            // Share the actual receiver timeline law, including v2 gravity
            // continuity and the native per-interval displacement bound.
            if((lastDrive.sequence&&!np::Newer(sample.sequence,lastDrive.sequence))||!driveBuffer.Push(sample))return false;
            if(!recordedDrives.emplace(DriveKey{p.revision,p.incarnation,sample.sequence,sample.segment},sample.sourceMs).second)return false;
            lastDrive=sample;if(sample.ordinary)++drives;
        }
        if(p.kind==aw::Kind::Pair){
            npc_paired::Packet pair;if(!npc_paired::Decode(p.payload,p.size,pair))return false;const auto& e=pair.event;
            if(npc_paired::SameAction(lastPair,e)){
                if(!np::Newer(e.eventSequence,lastPair.eventSequence)||uint8_t(e.phase)<=uint8_t(lastPair.phase))return false;
            }else if((lastPair.actionRevision&&(e.actionRevision<=lastPair.actionRevision||lastPair.phase!=npc_paired::Phase::Ended))||
                e.phase==npc_paired::Phase::Ended)return false;
            if(e.phase!=npc_paired::Phase::Ended){const auto age=int32_t(source+record.at-e.sampleTimeMs);if(age< -50||age>250)return false;}
            lastPair=e;
        }
        if(p.kind==aw::Kind::Traversal){
            alien_traversal::Event e;if(!alien_traversal::Decode(p.payload,p.size,e))return false;
            if(alien_traversal::SameAction(lastTraversal,e)){
                if(!np::Newer(e.sequence,lastTraversal.sequence)||lastTraversal.phase!=alien_traversal::Phase::Running||e.phase!=alien_traversal::Phase::Ended)return false;
            }else{
                if((lastTraversal.revision&&(e.revision<=lastTraversal.revision||lastTraversal.phase!=alien_traversal::Phase::Ended))||e.phase!=alien_traversal::Phase::Running)return false;
                const auto age=int32_t(source+record.at-e.beganMs);if(age< -50||age>250||int32_t(e.beganMs-source)<0)return false;
            }
            lastTraversal=e;
        }
        if(p.kind==aw::Kind::Pose){
            if(!receiver){receiver=std::make_unique<npc_snapshot::Receiver>();rig=p.rig;
                npc_snapshot::Binding binding{epoch.hostNonce,epoch.hostGeneration,npc_pose_wire::PathKey(authored_alien::Candidate().path),1,rig,incarnation,np::Manifest};
                if(!receiver->Begin(ReplayHost,binding))return false;}
            if(rig!=p.rig)return false;
            const auto frameSequence=bones::Get(p.payload+36);
            if(frameSequence==poseSequence&&poseDependency!=p.relocationRevision)return false;
            const auto result=receiver->Accept(ReplayHost,p.payload,p.size,record.at);
            if(result==npc_snapshot::Result::Rejected)return false;
            poseSequence=frameSequence;poseDependency=p.relocationRevision;
            if(result!=npc_snapshot::Result::Complete)continue;
            record.pose=std::make_unique<npc_snapshot::Frame>();if(!receiver->Read(record.at,*record.pose))return false;++poses;
        }
        records.push_back(std::move(record));
    }
    // The native reset can complete between Present's event collection and
    // kinematic capture, so its dependent sample may precede the journal row.
    // Validate the complete sealed file, never infer the missing native event
    // from a root jump or accept a reference to another incarnation.
    for(const auto& dependency:referencedRelocations)if(!recordedRelocations.count(dependency))return false;
    // Root capture pins an exact cumulative command cursor. A nearby Drive
    // timestamp is not a replacement for a lost packet or another segment.
    // Validate after the whole file so recording order cannot synthesize the
    // dependency or reject a genuine later-delivered matching native receipt.
    for(const auto& dependency:referencedDrives){const auto found=recordedDrives.find(dependency.key);
        if(found==recordedDrives.end()||int32_t(dependency.motionMs-found->second)<0||
           uint32_t(dependency.motionMs-found->second)>250)return false;}
    return file.peek()==std::char_traits<char>::eof()&&!file.bad()&&revision&&actionsEnded()&&(!present||(motions&&poses&&drives));
}
}
