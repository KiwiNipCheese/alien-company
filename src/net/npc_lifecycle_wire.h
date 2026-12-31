#pragma once
#include "net/npc_position_wire.h"

namespace aimp::npc_lifecycle {
// This is the identity of a completed native authored despawn, not a native
// pointer or an absence inference. Application and its receipt belong to the
// native consumer; accepting this packet alone does not prove destruction.
inline constexpr uint32_t Magic=0x31434C4E;
inline constexpr uint8_t Version=1;
inline constexpr size_t HeaderBytes=80,MaxBytes=HeaderBytes+4*entity_path::Path::Capacity;
static_assert(MaxBytes==336);
enum class Kind:uint8_t {Despawn=0,Applied=1};
struct Event {
    entity_path::Path path{};
    uint32_t incarnation=0;
    uint64_t revision=0;
    uint32_t sourceMs=0;
};
struct Packet {Kind kind=Kind::Despawn;npc_position::Epoch epoch{};Event event{};};
struct Binding {entity_path::Path path{};uint32_t incarnation=0;};
inline bool Valid(const Binding& b){return b.incarnation&&npc_position::ValidPath(b.path);}
inline bool Valid(const Event& e){return e.revision&&e.incarnation&&npc_position::ValidPath(e.path);}
inline bool Valid(const Packet& p){return (p.kind==Kind::Despawn||p.kind==Kind::Applied)&&p.epoch.Valid()&&Valid(p.event);}
inline bool SameEvent(const Event& a,const Event& b){
    return Valid(a)&&Valid(b)&&a.incarnation==b.incarnation&&a.revision==b.revision&&a.sourceMs==b.sourceMs&&
        npc_position::SamePath(a.path,b.path);
}
inline size_t Encode(const Packet& p,uint8_t* out,size_t capacity){
    if(!out||!Valid(p))return 0;
    const size_t n=HeaderBytes+4*p.event.path.count;if(capacity<n)return 0;
    std::memset(out,0,n);npc_position::Put(out,Magic,4);out[4]=Version;out[5]=uint8_t(p.kind);out[6]=uint8_t(p.event.path.count);
    npc_position::PutEpoch(out+8,p.epoch);npc_position::Put(out+32,p.event.revision,8);
    npc_position::Put(out+40,p.event.incarnation,4);npc_position::Put(out+44,p.event.sourceMs,4);
    std::memcpy(out+48,npc_position::Manifest.data(),npc_position::Manifest.size());
    for(unsigned i=0;i<p.event.path.count;++i)npc_position::Put(out+HeaderBytes+4*i,p.event.path.ids[i],4);
    return n;
}
inline bool Decode(const uint8_t* in,size_t n,Packet& out){
    out={};
    if(!in||n<HeaderBytes||n>MaxBytes||npc_position::Get(in,4)!=Magic||in[4]!=Version||in[5]>uint8_t(Kind::Applied)||
        in[6]<2||in[6]>entity_path::Path::Capacity||in[7]||n!=HeaderBytes+4*size_t(in[6])||!npc_position::HashMatches(in+48))return false;
    Packet p;p.kind=Kind(in[5]);p.epoch=npc_position::GetEpoch(in+8);p.event.revision=npc_position::Get(in+32,8);
    p.event.incarnation=uint32_t(npc_position::Get(in+40,4));p.event.sourceMs=uint32_t(npc_position::Get(in+44,4));p.event.path.count=in[6];
    for(unsigned i=0;i<p.event.path.count;++i)p.event.path.ids[i]=uint32_t(npc_position::Get(in+HeaderBytes+4*i,4));
    if(!Valid(p))return false;out=p;return true;
}

enum class Result {Rejected,New,Duplicate};
class Receiver {
    struct Entry {Binding binding{};Event event{};bool terminal=false;};
    std::array<Entry,18> entries_{};
    unsigned count_=0;
    uint64_t peer_=0;
    npc_position::Epoch epoch_{};
public:
    static constexpr unsigned Capacity=18;
    void Clear(){entries_={};count_=0;peer_=0;epoch_={};}
    // Bind is an explicit new authority session. No packet can add a lifetime.
    bool Bind(uint64_t peer,const npc_position::Epoch& epoch,const Binding* bindings,unsigned count){
        Clear();if(!peer||!epoch.Valid()||count>Capacity||(!bindings&&count))return false;
        for(unsigned i=0;i<count;++i){
            if(!Valid(bindings[i]))return false;
            for(unsigned j=0;j<i;++j)if(npc_position::SamePath(bindings[i].path,bindings[j].path))return false;
        }
        peer_=peer;epoch_=epoch;count_=count;
        for(unsigned i=0;i<count;++i)entries_[i].binding=bindings[i];
        return true;
    }
    // A level removes a character and makes it again from the same script pair (M07 replaces its two dead Joes after Cutscene_15): the
    // host's next actor of that path is a life of its own. Only a later life is taken up (the host's ids grow), so a delayed row of
    // the old one never comes back; and with every entry used, the first one whose life is over makes room.
    bool Admits(const Binding& binding)const{
        if(!peer_||!Valid(binding))return false;
        for(unsigned i=0;i<count_;++i)if(npc_position::SamePath(entries_[i].binding.path,binding.path))
            return binding.incarnation>=entries_[i].binding.incarnation;
        if(count_<Capacity)return true;
        for(unsigned i=0;i<count_;++i)if(entries_[i].terminal)return true;
        return false;
    }
    // The caller enrolls after accepting the corresponding exact native/motion
    // binding. Repeated enrollment never clears a terminal receipt.
    bool Enroll(const Binding& binding){
        if(!Admits(binding))return false;
        for(unsigned i=0;i<count_;++i)if(npc_position::SamePath(entries_[i].binding.path,binding.path)){
            if(entries_[i].binding.incarnation!=binding.incarnation){entries_[i]={};entries_[i].binding=binding;}
            return true;
        }
        unsigned slot=count_;
        if(slot<Capacity)++count_;
        else for(slot=0;!entries_[slot].terminal;)++slot;
        entries_[slot]={};entries_[slot].binding=binding;return true;
    }
    // Every entry used and none of them over: lives the host does not name any more (the news of their end never came) make room.
    template<class Named> void Expire(Named named){
        if(count_<Capacity)return;
        for(auto& entry:entries_)if(!entry.terminal&&!named(entry.binding.path))entry.terminal=true;
    }
    // The channel separately maps source time and admits the native lease.
    // A duplicate here cannot grant a fresh application or receipt deadline.
    Result Accept(uint64_t peer,const Packet& p){
        if(!peer_||peer!=peer_||p.kind!=Kind::Despawn||!Valid(p)||!(p.epoch==epoch_))return Result::Rejected;
        for(unsigned i=0;i<count_;++i){auto& entry=entries_[i];
            if(!npc_position::SamePath(entry.binding.path,p.event.path))continue;
            if(entry.binding.incarnation!=p.event.incarnation)return Result::Rejected;
            if(entry.terminal)return SameEvent(entry.event,p.event)?Result::Duplicate:Result::Rejected;
            // Independent actors may complete or retry out of revision order.
            // Each exact lifetime has one terminal event, retained indefinitely.
            entry.event=p.event;entry.terminal=true;return Result::New;
        }
        return Result::Rejected;
    }
    bool Read(const Binding& binding,Event& out)const{
        out={};if(!peer_||!Valid(binding))return false;
        for(unsigned i=0;i<count_;++i){const auto& entry=entries_[i];
            if(entry.terminal&&entry.binding.incarnation==binding.incarnation&&npc_position::SamePath(entry.binding.path,binding.path)){
                out=entry.event;return true;
            }
        }
        return false;
    }
};
}
