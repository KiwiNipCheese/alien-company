#pragma once
#include "net/door_wire.h"
#include <cstring>
namespace aimp::door_request {
constexpr uint32_t Magic=0x31514944; // DIQ1: client intent, never an unlock command.
constexpr unsigned HeaderBytes=128,MaxBytes=HeaderBytes+4*entity_path::Path::Capacity;
enum class Kind:uint8_t {Request=1,Outcome=2};
enum class Result:uint8_t {Pending=0,Applied=1,Denied=2,Stale=3,Expired=4,Fault=5};
inline const char* ResultName(Result r){switch(r){case Result::Pending:return "pending";case Result::Applied:return "opened";case Result::Denied:return "denied";
    case Result::Stale:return "stale";case Result::Expired:return "expired";case Result::Fault:return "fault";}return "?";}
// Why the host did not open the door (byte 120 of an outcome): both logs name it.
enum class Reason:uint8_t {None=0,Locked=1,AlreadyOpen=2,Moving=3,Busy=4,TooFar=5,CopyBusy=6,Late=7,NotReadable=8,NotRequestable=9,Refused=10,NoResult=11,TwinFault=12,Count=13};
inline const char* ReasonName(Reason r){switch(r){case Reason::None:return "no reason given";case Reason::Locked:return "its door is locked";case Reason::AlreadyOpen:return "its door is open already";
    case Reason::Moving:return "its door is moving";case Reason::Busy:return "it was working another door";case Reason::TooFar:return "the friend is too far from the door there";
    case Reason::CopyBusy:return "the friend's copy was held by an animation or a grab";case Reason::Late:return "the request came late";case Reason::NotReadable:return "the door cannot be read there";
    case Reason::NotRequestable:return "a door only the story or a lift moves";case Reason::Refused:return "the game refused the open";case Reason::NoResult:return "the door was asked and did not open in time";
    case Reason::TwinFault:return "twin fault";case Reason::Count:break;}return "?";}
struct Packet {
    Kind kind=Kind::Request;Result result=Result::Pending;Reason reason=Reason::None;bool close=false,force=false; // force: a friend's force_open (brace, floor vent)
    door_wire::Epoch epoch;uint64_t id=0,expectedRevision=0,playerEpoch=0,hostLoadNonce=0,clientLoadNonce=0,resultRevision=0;
    uint32_t loadSequence=0,sourceGeneration=0,capturedMs=0;uint16_t ageMs=0;entity_path::Path path;
};
inline bool Valid(const Packet& p){
    if(p.close||!p.epoch.Valid()||!p.id||!p.expectedRevision||!p.playerEpoch||!p.hostLoadNonce||!p.clientLoadNonce||
       !p.loadSequence||!p.sourceGeneration||p.ageMs>250||p.path.count<2||p.path.count>p.path.Capacity||p.path.ids[0]!=0x4AF05BFE)return false;
    for(unsigned i=0;i<p.path.count;++i)if(!p.path.ids[i])return false;
    if(p.reason>=Reason::Count)return false;
    if(p.kind==Kind::Request)return p.result==Result::Pending&&!p.resultRevision&&p.reason==Reason::None;
    return p.kind==Kind::Outcome&&p.result>=Result::Applied&&p.result<=Result::Fault&&
        (p.result!=Result::Applied||p.resultRevision!=0);
}
inline bool SameIntent(const Packet& a,const Packet& b){
    return a.id==b.id&&a.epoch==b.epoch&&a.expectedRevision==b.expectedRevision&&a.playerEpoch==b.playerEpoch&&
        a.hostLoadNonce==b.hostLoadNonce&&a.clientLoadNonce==b.clientLoadNonce&&a.loadSequence==b.loadSequence&&
        a.sourceGeneration==b.sourceGeneration&&a.capturedMs==b.capturedMs&&a.close==b.close&&a.force==b.force&&door_wire::SamePath(a.path,b.path);
}
inline unsigned Encode(const Packet& p,uint8_t* out,unsigned capacity){
    const unsigned size=HeaderBytes+4*p.path.count;if(!out||capacity<size||!Valid(p))return 0;
    std::memset(out,0,size);using door_wire::Put;Put(out,Magic,4);out[4]=1;out[5]=uint8_t(p.kind);out[6]=p.close;out[7]=uint8_t(p.result);
    Put(out+8,p.epoch.session,8);Put(out+16,p.epoch.load,8);Put(out+24,p.id,8);Put(out+32,p.expectedRevision,8);Put(out+40,p.playerEpoch,8);
    Put(out+48,p.hostLoadNonce,8);Put(out+56,p.clientLoadNonce,8);Put(out+64,p.loadSequence,4);Put(out+68,p.sourceGeneration,4);
    Put(out+72,p.capturedMs,4);Put(out+76,p.ageMs,2);out[78]=uint8_t(p.path.count);out[79]=p.force?1:0;std::memcpy(out+80,p.epoch.manifest.data(),32);
    Put(out+112,p.resultRevision,8);out[120]=uint8_t(p.reason);for(unsigned i=0;i<p.path.count;++i)Put(out+HeaderBytes+4*i,p.path.ids[i],4);return size;
}
inline bool Decode(const uint8_t* in,unsigned size,Packet& out){
    out={};using door_wire::Get;
    if(!in||size<HeaderBytes||size>MaxBytes||Get(in,4)!=Magic||in[4]!=1||in[6]>1||in[79]>1||Get(in+121,7)||size!=HeaderBytes+4*in[78])return false;
    Packet p;p.kind=Kind(in[5]);p.close=in[6]!=0;p.force=in[79]!=0;p.result=Result(in[7]);p.reason=Reason(in[120]);p.epoch.session=Get(in+8,8);p.epoch.load=Get(in+16,8);
    p.id=Get(in+24,8);p.expectedRevision=Get(in+32,8);p.playerEpoch=Get(in+40,8);p.hostLoadNonce=Get(in+48,8);p.clientLoadNonce=Get(in+56,8);
    p.loadSequence=uint32_t(Get(in+64,4));p.sourceGeneration=uint32_t(Get(in+68,4));p.capturedMs=uint32_t(Get(in+72,4));p.ageMs=uint16_t(Get(in+76,2));
    p.path.count=in[78];if(p.path.count>p.path.Capacity)return false;std::memcpy(p.epoch.manifest.data(),in+80,32);p.resultRevision=Get(in+112,8);
    for(unsigned i=0;i<p.path.count;++i)p.path.ids[i]=uint32_t(Get(in+HeaderBytes+4*i,4));if(!Valid(p))return false;out=p;return true;
}
// Done for the friend as soon as the door moves: waiting for its whole animation held the friend's one request for
// 1.7 s (a TECH_HUB door 6 s), and every other door it ran to waited behind it.
inline bool Begun(uint32_t flags){return (flags&0x10000)||(!(flags&0x30000)&&(flags&0x60)==0x20);}
inline bool SettledUnlocked(uint32_t flags){return !(flags&0x30200)&&((flags&0x60)==0x20||(flags&0x60)==0x40);}
inline bool Matches(bool close,uint32_t flags){return SettledUnlocked(flags)&&(flags&0x60)==(close?0x40u:0x20u);}
// A forced open may leave the door locked (a brace door): settled open is the result.
inline bool MatchesOutcome(const Packet& p,uint32_t flags){return p.force?(!(flags&0x30000)&&(flags&0x60)==0x20):Matches(p.close,flags);}
}
