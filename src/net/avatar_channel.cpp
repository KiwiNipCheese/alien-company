#include "net/avatar_channel.h"
#include "net/transport.h"
#include "game/clone_pose.h"
#include "core/log.h"
#include <windows.h>

namespace aimp {namespace {
constexpr unsigned MaxPeers=4;
SRWLOCK channelLock=SRWLOCK_INIT;
struct Peer {uint64_t id=0;avatar::Receiver receiver;uint32_t sentSequence=0,sentGeneration=0,helloAt=0;};
Peer peers[MaxPeers];uint64_t localStream=0;uint32_t localGeneration=0,completed=0,rejected=0,sent=0,lastReport=0;
bool Contains(const uint64_t* ids,unsigned n,uint64_t id){for(unsigned i=0;i<n;++i)if(ids[i]==id)return true;return false;}
}
void AvatarChannelReset(){
    AcquireSRWLockExclusive(&channelLock);for(auto& p:peers){p.id=0;p.receiver.Reset();p.sentSequence=p.sentGeneration=p.helloAt=0;}
    localStream=0;localGeneration=0;ReleaseSRWLockExclusive(&channelLock);ClonePoseStreamEnable(false);
}
bool AvatarChannelLocalIdentity(uint64_t& stream,uint32_t& generation){stream=localStream;generation=localGeneration;return stream&&generation;}
void AvatarChannelRemove(uint64_t id){AcquireSRWLockExclusive(&channelLock);for(auto& p:peers)if(p.id==id){p.id=0;p.receiver.Reset();}ReleaseSRWLockExclusive(&channelLock);}
bool AvatarChannelRead(uint64_t id,avatar::Frame& out,uint64_t& stream,uint32_t& generation,uint32_t* receivedAt){
    bool ok=false;stream=0;generation=0;if(!id)return false;AcquireSRWLockShared(&channelLock);
    for(const auto& p:peers)if(p.id==id){stream=p.receiver.stream;generation=p.receiver.generation;
        if(p.receiver.Fresh(GetTickCount())){out=p.receiver.latest;if(receivedAt)*receivedAt=p.receiver.completedAt;ok=true;}break;}
    ReleaseSRWLockShared(&channelLock);return ok;
}
void AvatarChannelReceive(uint64_t sender,const uint8_t* data,uint32_t size){
    if(!sender||!data)return;
    AcquireSRWLockExclusive(&channelLock);
    for(auto& p:peers)if(p.id==sender){
        if(size>=8&&data[6]==avatar::HelloType){
            const auto old=p.receiver.stream;const auto gen=p.receiver.generation;
            if(!p.receiver.Announce(data,size))++rejected;
            else if(old!=p.receiver.stream||gen!=p.receiver.generation)
                AIMP_INFO("avatar stream: peer=%llu stream=%llu generation=%u announced; observed state only",sender,p.receiver.stream,p.receiver.generation);
        }else{
            const auto result=p.receiver.Accept(data,size,GetTickCount());
            if(result==avatar::Result::Complete)++completed;
            else if(result==avatar::Result::Rejected)++rejected;
        }break;
    }
    ReleaseSRWLockExclusive(&channelLock);
}
void AvatarChannelTick(const uint64_t* allowed,unsigned count){
    count=(std::min)(count,MaxPeers);
    AcquireSRWLockExclusive(&channelLock);
    for(auto& p:peers)if(p.id&&!Contains(allowed,count,p.id)){p.id=0;p.receiver.Reset();}
    for(unsigned i=0;i<count;++i){
        if(!allowed[i])continue;bool exists=false;for(const auto& p:peers)exists|=p.id==allowed[i];
        if(!exists)for(auto& p:peers)if(!p.id){p.id=allowed[i];p.receiver.Reset();p.sentSequence=p.sentGeneration=p.helloAt=0;break;}
    }
    ReleaseSRWLockExclusive(&channelLock);
    ClonePoseStreamEnable(count!=0);
    avatar::Frame frame;uint32_t generation=0;
    if(!count||!ClonePoseStreamRead(frame,generation))return;
    localGeneration=generation;
    const auto now=GetTickCount();bool needed=false;
    for(const auto& p:peers)if(p.id&&(p.sentSequence!=frame.bones.sequence||p.sentGeneration!=generation||!p.helloAt||now-p.helloAt>=1000)){needed=true;break;}
    if(!needed)return;
    uint8_t encoded[avatar::MaxBytes],packet[avatar::MaxPacket];const auto bytes=avatar::Encode(frame,encoded,sizeof(encoded));if(!bytes)return;
    if(!localStream){LARGE_INTEGER t;QueryPerformanceCounter(&t);localStream=uint64_t(t.QuadPart)^(uint64_t(GetCurrentProcessId())<<32);if(!localStream)localStream=1;}
    // Tick and Receive share Session's owner thread; no network callback holds
    // this lock or invokes an engine method. Rendering only copies completed data.
    for(auto& p:peers)if(p.id){
        if(p.sentGeneration!=generation||!p.helloAt||now-p.helloAt>=1000){
            auto n=avatar::Hello(localStream,generation,packet);
            if(!SteamTransport::Get().Send(p.id,packet,uint32_t(n),P2PSend::Reliable))continue;
            p.helloAt=now;p.sentGeneration=generation;p.sentSequence=0;
        }
        if(p.sentSequence==frame.bones.sequence)continue;
        const auto chunks=unsigned((bytes+avatar::ChunkBytes-1)/avatar::ChunkBytes);
        for(unsigned i=0;i<chunks;++i){auto n=avatar::Chunk(encoded,bytes,localStream,generation,frame.bones.sequence,i,packet);
            if(SteamTransport::Get().Send(p.id,packet,uint32_t(n),P2PSend::UnreliableNoDelay))++sent;}
        p.sentSequence=frame.bones.sequence;
    }
    if(now-lastReport>=2000){lastReport=now;AIMP_INFO("avatar stream: sentChunks=%u completedFrames=%u rejectedChunks=%u bones=%u bytes/frame=%u; no damage/door writes",
        sent,completed,rejected,frame.bones.count,unsigned(bytes));}
}
}
