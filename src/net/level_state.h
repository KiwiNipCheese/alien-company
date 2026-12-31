#pragma once
// One load instead of two at a level change: the SHADOW RUN ([net] level_state = shadow; default in twin runs, off for players).
//
// What a level takes over from the last one is small: the table of script variables marked is_persistent, the mission's CampaignStats
// and the pool of loot. In the frame of its own switch the host writes the three with the game's own save functions and sends them
// (Frozen); the friend takes them over in the frame of its own switch, right before its first load. That load is thrown away today
// anyway, a moment later the host's image replaces its world. After both loads the host sends what it has then (Raw); the friend
// compares it with its own and writes every difference to the log. Nothing is decided by it: the image way stays as it is.
//
// Pure: the wire (LST1) and the comparison. Native side: game/level_state_native.h. Tests: tools/test_level_state.cpp.
#include "game/level_state_names.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aimp::level_state {
constexpr uint32_t Magic=0x3154534C;                 // LST1
constexpr uint32_t HeaderBytes=0x4B8;                // the image's header, up to its script table (560470 writes the table there)
constexpr uint32_t RecordMax=0x11940/12;             // records the table has room for in an image
constexpr uint32_t StreamMax=0x8000;                 // the two sections: 1.4 KB in the dumps
constexpr uint32_t CampaignBytes=0x28,CampaignSaveCounter=0x10,TuningBytes=0x44;   // +10 is counted up by every save, nothing reads it here
constexpr uint32_t BagMax=200,ItemMax=512,CollectedMax=512,RosterMax=18;           // game/loot_seed_policy.h; npc_position_native.h
constexpr uint32_t MessageMax=192*1024;
// Verdict: friend -> host, only when its world came out different (or the host's state never came): both go on by image.
// ... or host -> friend: the host's own game came out in another level than the one both went to. World: real_level.h, both ways while playing.
enum class Kind:uint8_t {Frozen=1,Raw=2,Verdict=3,World=4};
struct Record {uint32_t entity=0,parent=0,value=0;};
inline bool operator==(const Record& a,const Record& b){return a.entity==b.entity&&a.parent==b.parent&&a.value==b.value;}
inline bool SameKey(const Record& a,const Record& b){return a.entity==b.entity&&a.parent==b.parent;}
inline bool Before(const Record& a,const Record& b){return a.entity!=b.entity?a.entity<b.entity:a.parent<b.parent;}

// As read out of a running game, without a native call.
struct Raw {
    std::vector<Record> table;                                    // [1354674]
    uint8_t campaign[CampaignBytes]{};                            // CampaignStats: [[12F0C88]+78]+C30
    std::vector<uint8_t> bag,items,collected;                     // 8, 14 and 8 bytes a row
    uint8_t tuning[TuningBytes]{};
    uint32_t rng=0,counter=0;                                     // the pool's random numbers and the mode-3 counter
    uint32_t missionSave[2]{};                                    // +B38/+B3C: a mission level save would be restored instead of the level started
    std::vector<std::pair<uint32_t,uint32_t>> roster;             // the script pairs of the level's NPCs
    uint32_t generation=0;
};
// The game's own saved form.
struct Frozen {
    std::vector<uint8_t> header;                                  // HeaderBytes
    std::vector<Record> table;
    std::vector<uint8_t> stream;                                  // the sections global_container_item_pool and CampaignStats
    uint32_t rng=0,counter=0;
    uint32_t missionSave[2]{};                                    // only when the switch restores it: the level entered is that mission's (38CAE0)
    uint32_t digest[5]{};                                         // of the host's Raw at that moment (Digests)
};
struct Message {Kind kind=Kind::Frozen;uint64_t hostNonce=0,clientNonce=0;uint32_t sequence=0;Frozen frozen;Raw raw;uint32_t world=0,active=0,generation=0;};

inline uint32_t Fnv(uint32_t h,const void* data,size_t n){const auto p=static_cast<const uint8_t*>(data);for(size_t i=0;i<n;++i){h^=p[i];h*=16777619u;}return h;}
constexpr uint32_t FnvBasis=2166136261u;
// Rows in any order.
inline std::vector<std::string> Rows(const std::vector<uint8_t>& bytes,unsigned size){
    std::vector<std::string> out;for(size_t i=0;i+size<=bytes.size();i+=size)out.emplace_back(reinterpret_cast<const char*>(bytes.data()+i),size);
    std::sort(out.begin(),out.end());return out;}
enum Part {Table,Campaign,Bag,Items,Collected};
inline const char* PartName(unsigned p){static const char* const names[]={"table","campaign","bag","items","collected"};return p<5?names[p]:"?";}
inline void Digests(const Raw& r,uint32_t (&out)[5]){
    out[Table]=Fnv(FnvBasis,r.table.data(),r.table.size()*sizeof(Record));
    uint8_t c[CampaignBytes];std::memcpy(c,r.campaign,sizeof(c));std::memset(c+CampaignSaveCounter,0,4);out[Campaign]=Fnv(FnvBasis,c,sizeof(c));
    const std::vector<uint8_t>* lists[]={&r.bag,&r.items,&r.collected};const unsigned sizes[]={8,14,8};
    for(unsigned i=0;i<3;++i){uint32_t h=FnvBasis;for(const auto& row:Rows(*lists[i],sizes[i]))h=Fnv(h,row.data(),row.size());out[Bag+i]=h;}
}

// --- wire ---------------------------------------------------------------------------------------------------------------
struct Writer {std::vector<uint8_t> out;
    void U32(uint32_t v){for(int i=0;i<4;++i)out.push_back(uint8_t(v>>(8*i)));}void U64(uint64_t v){U32(uint32_t(v));U32(uint32_t(v>>32));}
    void Bytes(const void* p,size_t n){const auto b=static_cast<const uint8_t*>(p);out.insert(out.end(),b,b+n);}
    void Block(const std::vector<uint8_t>& b){U32(uint32_t(b.size()));Bytes(b.data(),b.size());}
    void Records(const std::vector<Record>& t){U32(uint32_t(t.size()));for(const auto& r:t){U32(r.entity);U32(r.parent);U32(r.value);}}};
struct Reader {const uint8_t* p;size_t left;bool ok=true;
    uint32_t U32(){if(left<4){ok=false;return 0;}const uint32_t v=uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;p+=4;left-=4;return v;}
    uint64_t U64(){const uint64_t a=U32();return a|uint64_t(U32())<<32;}
    void Bytes(void* o,size_t n){if(left<n){ok=false;return;}std::memcpy(o,p,n);p+=n;left-=n;}
    void Block(std::vector<uint8_t>& b,size_t most,unsigned row){const auto n=U32();if(!ok||n>most||n%row||n>left){ok=false;return;}b.assign(p,p+n);p+=n;left-=n;}
    void Records(std::vector<Record>& t){const auto n=U32();if(!ok||n>RecordMax||size_t(n)*12>left){ok=false;return;}t.resize(n);for(auto& r:t){r.entity=U32();r.parent=U32();r.value=U32();}}};
inline std::vector<uint8_t> Encode(const Message& m){
    Writer w;w.U32(Magic);w.U32(1u|uint32_t(m.kind)<<16);w.U64(m.hostNonce);w.U64(m.clientNonce);w.U32(m.sequence);w.U32(0);
    if(m.kind==Kind::Frozen){const auto& f=m.frozen;
        w.Block(f.header);w.Records(f.table);w.Block(f.stream);w.U32(f.rng);w.U32(f.counter);w.U32(f.missionSave[0]);w.U32(f.missionSave[1]);for(auto d:f.digest)w.U32(d);
    }else if(m.kind==Kind::Raw){const auto& r=m.raw;
        w.Records(r.table);w.Bytes(r.campaign,sizeof(r.campaign));w.Block(r.bag);w.Block(r.items);w.Block(r.collected);w.Bytes(r.tuning,sizeof(r.tuning));
        w.U32(r.rng);w.U32(r.counter);w.U32(r.missionSave[0]);w.U32(r.missionSave[1]);w.U32(r.generation);
        w.U32(uint32_t(r.roster.size()));for(const auto& a:r.roster){w.U32(a.first);w.U32(a.second);}
    }else if(m.kind==Kind::World){w.U32(m.world);w.U32(m.active);w.U32(m.generation);}
    const auto sum=Fnv(FnvBasis,w.out.data()+32,w.out.size()-32);for(int i=0;i<4;++i)w.out[28+i]=uint8_t(sum>>(8*i));
    if(w.out.size()>MessageMax)w.out.clear();
    return w.out;
}
inline bool Decode(const uint8_t* bytes,unsigned size,Message& out){
    if(!bytes||size<32||size>MessageMax)return false;
    Reader r{bytes,size};Message m;if(r.U32()!=Magic)return false;const auto word=r.U32();
    if((word&0xffff)!=1||(word>>16)<1||(word>>16)>4)return false;m.kind=Kind(word>>16);
    m.hostNonce=r.U64();m.clientNonce=r.U64();m.sequence=r.U32();const auto sum=r.U32();
    if(!m.hostNonce||!m.clientNonce||!m.sequence||sum!=Fnv(FnvBasis,bytes+32,size-32))return false;
    if(m.kind==Kind::Frozen){auto& f=m.frozen;
        r.Block(f.header,HeaderBytes,1);r.Records(f.table);r.Block(f.stream,StreamMax,1);f.rng=r.U32();f.counter=r.U32();f.missionSave[0]=r.U32();f.missionSave[1]=r.U32();
        for(auto& d:f.digest)d=r.U32();
        if(f.header.size()!=HeaderBytes||f.stream.empty())return false;
    }else if(m.kind==Kind::Raw){auto& w=m.raw;
        r.Records(w.table);r.Bytes(w.campaign,sizeof(w.campaign));r.Block(w.bag,BagMax*8,8);r.Block(w.items,ItemMax*14,14);r.Block(w.collected,CollectedMax*8,8);
        r.Bytes(w.tuning,sizeof(w.tuning));w.rng=r.U32();w.counter=r.U32();w.missionSave[0]=r.U32();w.missionSave[1]=r.U32();w.generation=r.U32();
        const auto n=r.U32();if(n>RosterMax)return false;for(uint32_t i=0;i<n&&r.ok;++i){const auto a=r.U32();w.roster.push_back({a,r.U32()});}
    }else if(m.kind==Kind::World){m.world=r.U32();m.active=r.U32();m.generation=r.U32();}
    if(!r.ok||r.left)return false;out=std::move(m);return true;
}

// --- where one load is enough ---------------------------------------------------------------------------------------------
// Destinations whose worlds came out alike in the shadow runs. Any other level goes by image
// unless [net] one_load_levels = all. The comparison after both loads stands behind this list, too. Left out although their worlds agreed:
// HAB_AIRPORT (mission 2 begins with the player held: the two stood in each other and could not walk apart) and TECH_RND (mission 14's
// start is not clear).
constexpr const char* kOneLoadLevels[]={"TECH_COMMS","TECH_HUB","TECH_RND_HZDLAB","TECH_MUTHRCORE","SCI_HUB","SCI_HOSPITALUPPER","SCI_HOSPITALLOWER",
    "SCI_ANDROIDLAB","HAB_CORPORATEPENT","HAB_SHOPPINGCENTRE","ENG_REACTORCORE","ENG_ALIEN_NEST","ENG_TOWPLATFORM","BSP_TORRENS",
    // The flashback: no arrivals, no loot, no doors; the level's own script makes the player on both.
    "BSP_LV426_PT01","BSP_LV426_PT02",
    // Its opening scene holds the player: the friend plays it on the host's own spot. By image it came in after 95 to 112 s,
    // locked in the scene its image was made in, also before this work.
    "SOLACE"};
inline bool OneLoadLevel(const char* level){for(const char* l:kOneLoadLevels)if(level&&!std::strcmp(l,level))return true;return false;}
// --- comparison ---------------------------------------------------------------------------------------------------------
struct Difference {uint32_t entity=0,parent=0,host=0,here=0;bool atHost=false,atHere=false,passed=false;};
struct PartResult {uint32_t host=0,here=0,missing=0,extra=0,differ=0;bool Same()const{return !missing&&!extra&&!differ;}};
// Variables that count seconds (ambient levels' load times and timeouts, the Alien's): never equal on two machines, and nothing hangs on
// the difference of a second or two. By the end of their name.
inline const VariableName* Variable(uint32_t entity);
inline const char* VariableOf(uint32_t entity);
inline bool Counts(const char* n){
    const auto ends=[n](const char* e){const size_t a=std::strlen(n),b=std::strlen(e);return a>=b&&!std::strcmp(n+a-b,e);};
    return ends("_AmbientScriptLoad")||ends("AmbLevelTimeout")||ends("/TimeTillAlien")||ends("/DLC_Time1")||ends("/DLC_Time2")||ends("/DLC_Time3");}
// What a random number wrote and nothing but a text hangs on: which of its texts a terminal shows.
inline bool OnlyText(const char* n){return !std::strncmp(n,"Terminal_Random_Content/",24);}
// Doors: from its first frame on the friend's game leaves them to the host (game/door_trace.cpp, the bootstrap of the door channel), so its
// own level's start cannot turn them; the whole door state comes as soon as both play.
inline bool ByDoors(const char* n){return !std::strncmp(n,"Door_Package/",13);}
// The level's encounters, chosen by its dice (AmbientEncounterGrouper and kin): the friend's own rolls are held, the host's come with its
// beats as soon as both play.
inline bool ByDice(const char* n){return std::strstr(n,"_random_encounter/")||!std::strncmp(n,"AmbientEncounterGrouper/",24)||std::strstr(n,"/current_no_");}
inline bool ComesLater(const char* n){return ByDoors(n)||ByDice(n);}
inline bool NeverTheSame(uint32_t entity){const auto* v=Variable(entity);return v&&(v->own||Counts(v->name)||OnlyText(v->name));}
struct Report {
    bool passed[5]{};                                             // Trace: this game's part was equal to the host's at some moment
    PartResult parts[5];                                          // Part
    std::vector<Difference> table;                                // every record that differs
    std::vector<std::string> rows;                                // rows of the pool only one side has, as text
    uint32_t campaignWords=0;                                     // bit per word that differs (the save counter left out)
    PartResult roster;std::vector<Difference> people;             // host/here unused
    bool rng=false,counter=false,tuning=false,missionSave=false;  // these differ / the host's change must go by image
    // Would one load have been right, as far as this can tell. The random numbers and the pool's clock are named, not judged: they
    // say how many rolls there were, and what was rolled is in the lists.
    bool Same()const{for(const auto& p:parts)if(!p.Same())return false;return roster.Same();}
    // May the friend stay in the world it loaded by itself? The clocks do not count, and neither do the NPCs: what the level's dice
    // made of them on the host comes with its beats, the friend's own dice are held (game/beat_relay.h).
    uint32_t clocks=0;                                            // records of `table` that do not count: clocks, a player's own things, texts, passed
    bool OneLoad()const{for(unsigned i=1;i<5;++i)if(!parts[i].Same()&&!passed[i])return false;return parts[Table].missing+parts[Table].extra+parts[Table].differ==clocks;}
};
inline PartResult CompareRows(const std::vector<uint8_t>& host,const std::vector<uint8_t>& here,unsigned size,const char* name,std::vector<std::string>& rows){
    const auto a=Rows(host,size),b=Rows(here,size);PartResult p;p.host=uint32_t(a.size());p.here=uint32_t(b.size());
    const auto text=[&](const std::string& r,const char* who){std::string t=std::string(name)+" only "+who+":";char x[4];
        for(unsigned char c:r){std::snprintf(x,sizeof(x),"%02X",c);t+=x;}rows.push_back(t);};
    std::vector<std::string> only;
    std::set_difference(a.begin(),a.end(),b.begin(),b.end(),std::back_inserter(only));p.missing=uint32_t(only.size());for(const auto& r:only)text(r,"host");only.clear();
    std::set_difference(b.begin(),b.end(),a.begin(),a.end(),std::back_inserter(only));p.extra=uint32_t(only.size());for(const auto& r:only)text(r,"here");
    return p;
}
inline Report Compare(const Raw& host,const Raw& here){
    Report r;auto a=host.table,b=here.table;std::sort(a.begin(),a.end(),Before);std::sort(b.begin(),b.end(),Before);
    auto& t=r.parts[Table];t.host=uint32_t(a.size());t.here=uint32_t(b.size());size_t i=0,j=0;
    while(i<a.size()||j<b.size()){
        if(j>=b.size()||(i<a.size()&&Before(a[i],b[j]))){++t.missing;r.table.push_back({a[i].entity,a[i].parent,a[i].value,0,true,false});++i;}
        else if(i>=a.size()||Before(b[j],a[i])){++t.extra;r.table.push_back({b[j].entity,b[j].parent,0,b[j].value,false,true});++j;}
        else{if(a[i].value!=b[j].value){++t.differ;r.table.push_back({a[i].entity,a[i].parent,a[i].value,b[j].value,true,true});}++i;++j;}
    }
    for(const auto& d:r.table){const auto* v=Variable(d.entity);if(NeverTheSame(d.entity)||(v&&ComesLater(v->name)))++r.clocks;}
    auto& c=r.parts[Campaign];c.host=c.here=CampaignBytes/4;
    for(unsigned w=0;w<CampaignBytes/4;++w)if(w!=CampaignSaveCounter/4&&std::memcmp(host.campaign+4*w,here.campaign+4*w,4)){++c.differ;r.campaignWords|=1u<<w;}
    r.parts[Bag]=CompareRows(host.bag,here.bag,8,"bag",r.rows);
    r.parts[Items]=CompareRows(host.items,here.items,14,"items",r.rows);
    r.parts[Collected]=CompareRows(host.collected,here.collected,8,"collected",r.rows);
    auto p=host.roster,q=here.roster;std::sort(p.begin(),p.end());std::sort(q.begin(),q.end());r.roster.host=uint32_t(p.size());r.roster.here=uint32_t(q.size());
    std::vector<std::pair<uint32_t,uint32_t>> only;
    std::set_difference(p.begin(),p.end(),q.begin(),q.end(),std::back_inserter(only));r.roster.missing=uint32_t(only.size());for(const auto& x:only)r.people.push_back({x.first,x.second,0,0,true,false});only.clear();
    std::set_difference(q.begin(),q.end(),p.begin(),p.end(),std::back_inserter(only));r.roster.extra=uint32_t(only.size());for(const auto& x:only)r.people.push_back({x.first,x.second,0,0,false,true});
    r.rng=host.rng!=here.rng;r.counter=host.counter!=here.counter;r.tuning=std::memcmp(host.tuning,here.tuning,TuningBytes)!=0;
    r.missionSave=host.missionSave[0]||host.missionSave[1];
    return r;
}
// The host's state is one moment of its new world, and the level's own start is under way in both: doors open, a mission resets its
// flags, zones load. At any one moment the friend is a little behind or ahead (into TECH_COMMS: twelve doors and flags and ten NPCs). So every value this game had since the switch counts: a record is all right once it had the host's value, whenever.
struct Trace {
    struct Seen {std::vector<uint32_t> values;uint32_t in=0;};
    std::map<std::pair<uint32_t,uint32_t>,Seen> records;uint32_t snapshots=0;
    std::vector<uint32_t> digests[5];                             // Part: campaign and the three lists, every state they had
    Raw last;
    static void Once(std::vector<uint32_t>& v,uint32_t x){if(std::find(v.begin(),v.end(),x)==v.end()&&v.size()<64)v.push_back(x);}
    void Table(const std::vector<Record>& t){++snapshots;for(const auto& r:t){auto& s=records[{r.entity,r.parent}];++s.in;Once(s.values,r.value);}}
    void Add(Raw&& r){Table(r.table);uint32_t d[5];Digests(r,d);for(unsigned i=1;i<5;++i)Once(digests[i],d[i]);last=std::move(r);}
    bool Had(const Difference& d)const{
        const auto it=records.find({d.entity,d.parent});
        if(d.atHost)return it!=records.end()&&std::find(it->second.values.begin(),it->second.values.end(),d.host)!=it->second.values.end();
        return it==records.end()||it->second.in<snapshots;}       // the host does not have it (yet): neither had this game once
    Report Judge(const Raw& host)const{
        auto r=Compare(host,last);uint32_t d[5];Digests(host,d);
        for(unsigned i=1;i<5;++i)r.passed[i]=std::find(digests[i].begin(),digests[i].end(),d[i])!=digests[i].end();
        for(auto& x:r.table){const auto* v=Variable(x.entity);if(NeverTheSame(x.entity)||(v&&ComesLater(v->name)))continue;
            if(Had(x)){x.passed=true;++r.clocks;}}
        return r;}
};
inline const VariableName* Variable(uint32_t entity){
    size_t lo=0,hi=sizeof(kVariableNames)/sizeof(kVariableNames[0]);
    while(lo<hi){const auto mid=(lo+hi)/2;if(kVariableNames[mid].entity<entity)lo=mid+1;else hi=mid;}
    return lo<sizeof(kVariableNames)/sizeof(kVariableNames[0])&&kVariableNames[lo].entity==entity?&kVariableNames[lo]:nullptr;
}
inline const char* VariableOf(uint32_t entity){const auto* v=Variable(entity);return v?v->name:"";}
// The report as log lines: one line of numbers, then every difference (at most `most`).
inline std::vector<std::string> Lines(const Report& r,size_t most=60){
    std::vector<std::string> out;char b[400];const auto& p=r.parts;
    const auto part=[](const PartResult& x){char t[80];if(x.Same())std::snprintf(t,sizeof(t),"%u the same",x.host);
        else std::snprintf(t,sizeof(t),"host %u, here %u: %u missing, %u extra, %u differ",x.host,x.here,x.missing,x.extra,x.differ);return std::string(t);};
    std::snprintf(b,sizeof(b),"%s | table %s | campaign %s",r.Same()?"ALIKE":r.OneLoad()?"ALIKE but for clocks, own things, NPCs and what came at another moment":"DIFFERENT",part(p[Table]).c_str(),p[Campaign].Same()?"the same":"differs");out.push_back(b);
    std::snprintf(b,sizeof(b),"bag %s | items %s | collected %s",part(p[Bag]).c_str(),part(p[Items]).c_str(),part(p[Collected]).c_str());out.push_back(b);
    std::snprintf(b,sizeof(b),"NPCs %s | random numbers %s, mode-3 counter %s, pool tuning %s%s",part(r.roster).c_str(),r.rng?"differ":"the same",r.counter?"differs":"the same",
        r.tuning?"differs":"the same",r.missionSave?" | the host has a mission level save (it counts only when that level is entered again)":"");out.push_back(b);
    size_t shown=0;const auto add=[&](const std::string& s){if(shown++<most)out.push_back(s);};
    for(unsigned w=0;w<CampaignBytes/4;++w)if(r.campaignWords>>w&1){std::snprintf(b,sizeof(b),"campaign +%02X differs",4*w);add(b);}
    for(const auto& d:r.table){const char* n=VariableOf(d.entity);char h[12]="-",e[12]="-";
        if(d.atHost)std::snprintf(h,sizeof(h),"%08X",d.host);if(d.atHere)std::snprintf(e,sizeof(e),"%08X",d.here);
        std::snprintf(b,sizeof(b),"table %08X:%08X host %s here %s %s%s",d.entity,d.parent,h,e,*n?n:"(no name)",Counts(n)?" (a clock)":Variable(d.entity)&&Variable(d.entity)->own?" (a player's own)":OnlyText(n)?" (a terminal's text)":ByDoors(n)?" (the door channel's)":ByDice(n)?" (the host's dice)":d.passed?" (had the host's value)":"");add(b);}
    for(const auto& s:r.rows)add(s);
    for(const auto& d:r.people){std::snprintf(b,sizeof(b),"NPC %08X:%08X only %s",d.entity,d.parent,d.atHost?"at the host":"here");add(b);}
    if(shown>most){std::snprintf(b,sizeof(b),"... and %u more",unsigned(shown-most));out.push_back(b);}
    return out;
}
}