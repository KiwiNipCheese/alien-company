// Generated level manifests (tools/level-manifest -> src/game/levels/*.inc):
// 1. TECH_COMMS equivalence: the generated TECH_COMMS manifest, materialized by active_level::Build,
//    reproduces every hand-pinned TECH_COMMS table it replaced byte for byte and in order (doors,
//    pickups incl. GCIP spawn sources, door hack stations, hiding paths, the Android roster with its
//    script pairs, the Alien candidate and the reception entry, the canonical and Taylor digests).
//    The frozen copies live in tools/pinned_tech_comms/.
// 2. The runtime views (door/pickup/tool/hiding catalogs, roster, authored Alien, scope, load gate)
//    read the active level, TECH_COMMS by default.
// 3. Every registered level materializes inside the fixed capacities with rooted paths, and the
//    registry and checkpoint activation select levels by name, archive digest and session flag.
// 4. The pickup census per level (static pickup_common + GCIP rows), the typed non-door hack stations
//    with their outputs, and the scored Alien choice per level (frozen).
// 5. Per-level parity data: traversal instances (TECH_COMMS = the old hand-pinned eight), the identity
//    composite per level, and the per-level trigger/gate/lift tables with their selection (level_scripts.h).
#include "game/active_level.h"
#include "game/level_registry.h"
#include "game/level_scope.h"
#include "game/tech_comms_scope.h"
#include "game/door_catalog.h"
#include "game/pickup_catalog.h"
#include "game/tool_catalog.h"
#include "game/player_hiding_catalog.h"
#include "game/npc_position_roster.h"
#include "game/authored_alien_policy.h"
#include "game/level_scripts.h"
#include "net/load_wire.h"
#include "pinned_tech_comms/door_catalog_pinned.h"
#include "pinned_tech_comms/pickup_catalog_pinned.h"
#include "pinned_tech_comms/tool_catalog_pinned.h"
#include "pinned_tech_comms/player_hiding_catalog_pinned.h"
#include "pinned_tech_comms/npc_position_roster_pinned.h"
#include "pinned_tech_comms/authored_alien_pinned.h"
#include "pinned_tech_comms/tech_comms_scope_pinned.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

using namespace aimp;
namespace lm=aimp::level_manifest;
static int failures=0,checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x);++failures;}}while(0)

static bool Bytes(const entity_path::Path& a,const entity_path::Path& b){return std::memcmp(&a,&b,sizeof(a))==0;}
static bool Bytes(const npc_position_native::Authored& a,const npc_position_native::Authored& b){
    return a.leaf==b.leaf&&a.parent==b.parent&&Bytes(a.path,b.path);
}
static std::vector<uint8_t> Chsv(const char* level){
    std::vector<uint8_t> b(648,0);std::memcpy(b.data(),"IAAC",4);b[4]=18;
    std::memcpy(b.data()+32,level,std::strlen(level)+1);return b;
}

static void TechCommsEquivalence(){
    static active_level::View v;
    CHECK(active_level::Build(lm::gen_TECH_COMMS::Value,v)&&v.complete);
    // Doors: tools/door-manifest's authored order.
    CHECK(v.doorCount==std::size(pinned::door_catalog::Paths)&&v.doorCount==96);
    for(unsigned i=0;i<v.doorCount&&i<std::size(pinned::door_catalog::Paths);++i)CHECK(Bytes(v.doors[i],pinned::door_catalog::Paths[i]));
    // Pickups: 62 GCIP spawners + 1 pickup_common, spawner flag included.
    CHECK(v.pickupCount==pinned::pickup_catalog::Count&&v.pickupCount==63);
    for(unsigned i=0;i<v.pickupCount&&i<pinned::pickup_catalog::Count;++i)
        CHECK(Bytes(v.pickups[i].path,pinned::pickup_catalog::Entries[i].path)&&v.pickups[i].spawner==pinned::pickup_catalog::Entries[i].spawner);
    // Door hack stations: package path and mechanism side, and every derived node path.
    CHECK(v.toolCount==pinned::tool_catalog::Count);
    for(unsigned i=0;i<v.toolCount&&i<pinned::tool_catalog::Count;++i)
        CHECK(Bytes(v.tools[i].package,pinned::tool_catalog::Entries[i].package)&&v.tools[i].side==pinned::tool_catalog::Entries[i].side);
    // Hiding paths.
    CHECK(v.hidingCount==pinned::player_hiding_catalog::Count&&v.hidingCount==100);
    for(unsigned i=0;i<v.hidingCount&&i<pinned::player_hiding_catalog::Count;++i)CHECK(Bytes(v.hiding[i],pinned::player_hiding_catalog::Paths[i]));
    // Android roster: leaf, script pair, path, order.
    CHECK(v.rosterCount==std::size(pinned::roster::Roster)&&v.rosterCount==27);
    for(unsigned i=0;i<v.rosterCount&&i<std::size(pinned::roster::Roster);++i)CHECK(Bytes(v.roster[i],pinned::roster::Roster[i]));
    // Alien candidate (M07 Xenomorph_NPC_1, pair 183B2F86) and the reception entry (bit-exact floats).
    CHECK(v.hasAlien&&Bytes(v.alien,pinned::authored_alien::Candidate));
    CHECK(v.hasAlienEntry&&std::memcmp(v.alienEntry,pinned::authored_alien::ReceptionEntry,sizeof(v.alienEntry))==0);
    // Digests: canonical = retail, accepted = retail + the append-only Taylor package.
    const auto& m=lm::gen_TECH_COMMS::Value;
    CHECK(m.canonical==pinned::tech_comms_scope::Manifest&&m.session);
    CHECK(m.accepted.count==2&&lm::Accepts(m,pinned::tech_comms_scope::Manifest)&&lm::Accepts(m,pinned::tech_comms_scope::TaylorArchive));
    CHECK(level_scope::ArchivePath(m)==pinned::tech_comms_scope::ArchivePath);
    CHECK(tech_comms_scope::Manifest==pinned::tech_comms_scope::Manifest&&tech_comms_scope::TaylorArchive==pinned::tech_comms_scope::TaylorArchive);
    CHECK(std::strcmp(tech_comms_scope::ArchivePath,pinned::tech_comms_scope::ArchivePath)==0);
}

static void RuntimeViewsDefaultToTechComms(){
    CHECK(&active_level::Manifest()==&lm::gen_TECH_COMMS::Value);
    CHECK(door_catalog::Count()==96&&pickup_catalog::Count()==63&&tool_catalog::Count()==2&&player_hiding_catalog::Count()==100);
    CHECK(npc_position_native::Roster().count==27);
    for(unsigned i=0;i<96;++i)CHECK(door_catalog::Index(pinned::door_catalog::Paths[i])==int(i));
    for(unsigned i=0;i<63;++i)CHECK(pickup_catalog::Index(pinned::pickup_catalog::Entries[i].path)==int(i));
    for(unsigned i=0;i<100;++i)CHECK(player_hiding_catalog::Index(pinned::player_hiding_catalog::Paths[i])==int(i));
    for(unsigned i=0;i<2;++i)for(auto node:{tool_catalog::Node::Door,tool_catalog::Node::PackageLock,tool_catalog::Node::MechanismLock,
                                             tool_catalog::Node::Hacking,tool_catalog::Node::All}){
        const auto a=tool_catalog::Path(i,node);const auto b=pinned::tool_catalog::Path(i,static_cast<pinned::tool_catalog::Node>(static_cast<int>(node)));
        CHECK(Bytes(a,b)&&tool_catalog::Index(a,node)==int(i));
    }
    CHECK(Bytes(tool_catalog::Path(2,tool_catalog::Node::Door),entity_path::Path{}));
    CHECK(authored_alien::HasCandidate()&&Bytes(authored_alien::Candidate(),pinned::authored_alien::Candidate));
    CHECK(authored_alien::HasEntry()&&std::memcmp(authored_alien::Entry(),pinned::authored_alien::ReceptionEntry,16)==0);
    CHECK(level_scope::ActiveCanonical()==pinned::tech_comms_scope::Manifest);
    // Load gate: exactly the TECH_COMMS CHSV, as before (native names fold case and '/').
    auto save=Chsv("Production\\Tech_Comms");CHECK(load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    save=Chsv("production/TECH_COMMS");CHECK(load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    save=Chsv("Production\\Tech_Hub");CHECK(!load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    save=Chsv("Production\\Tech_Comms2");CHECK(!load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    save=Chsv("Tech_Comms");CHECK(!load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    save=Chsv("Production\\Tech_Comms");save[4]=17;CHECK(!load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    save=Chsv("Production\\Tech_Comms");CHECK(!load_wire::SupportedCheckpoint(save.data(),647));
    save.assign(648,'A');std::memcpy(save.data(),"IAAC",4);save[4]=18;save[5]=save[6]=save[7]=0;
    CHECK(!load_wire::SupportedCheckpoint(save.data(),unsigned(save.size()))); // no NUL within 64 bytes
    // Scope: the active level's archive path and accepted digests.
    unsigned reads=0;level_scope::Digest archive=pinned::tech_comms_scope::TaylorArchive;
    const auto read=[&](const char* path,level_scope::Digest& out){++reads;
        if(!std::strcmp(path,"AI.exe")){out=level_scope::RetailExecutable;return true;}
        CHECK(!std::strcmp(path,pinned::tech_comms_scope::ArchivePath));out=archive;return true;};
    CHECK(level_scope::Verify(active_level::Manifest(),read)&&reads==2);
    archive=pinned::tech_comms_scope::Manifest;CHECK(level_scope::Verify(active_level::Manifest(),read));
    archive[5]^=1;CHECK(!level_scope::Verify(active_level::Manifest(),read));
}

static void AllLevels(){
    const auto all=level_registry::All();
    CHECK(all.count==36);
    static active_level::View v;
    unsigned sessions=0;
    for(const auto* m:all){
        const bool ok=active_level::Build(*m,v)&&v.complete;CHECK(ok);
        if(!ok)std::printf("  %s does not fit the runtime capacities\n",m->level);
        sessions+=m->session;
        CHECK(level_registry::FindByLevel(m->level)==m);
        CHECK(level_registry::FindByNativeName((std::string("Production\\")+m->directory).c_str())==m);
        CHECK(level_registry::FindByArchive(m->canonical)==m&&lm::Accepts(*m,m->canonical));
        CHECK(level_registry::FindByCanonical(m->canonical)==m); // a load identity's archive names exactly one level
        const auto rooted=[](const entity_path::Path& p){return p.count>=2&&p.ids[0]==0x4AF05BFEu;};
        for(unsigned i=0;i<v.doorCount;++i)CHECK(rooted(v.doors[i])&&v.doors[i].ids[v.doors[i].count-1]);
        for(unsigned i=0;i<v.pickupCount;++i)CHECK(rooted(v.pickups[i].path));
        for(unsigned i=0;i<v.toolCount;++i)CHECK(rooted(v.tools[i].package)&&v.tools[i].side);
        for(unsigned i=0;i<v.hidingCount;++i){const auto leaf=v.hiding[i].ids[v.hiding[i].count-1];
            CHECK(rooted(v.hiding[i])&&(leaf==0x57E3ABD8u||leaf==0xDEF5FEC9u));}  // LowMoFo / High
        for(unsigned i=0;i<v.rosterCount;++i)CHECK(rooted(v.roster[i].path)&&v.roster[i].leaf==v.roster[i].path.ids[v.roster[i].path.count-1]);
        CHECK(!v.hasAlien||(rooted(v.alien.path)&&m->characters[unsigned(m->alienCandidate)].species==lm::Species::Alien));
        for(const auto& c:m->characters)CHECK(level_manifest::Materialize(*m,c.path).count&&level_manifest::Materialize(*m,c.path).ids[0]==0x4AF05BFEu);
        for(const auto& s:m->switches)CHECK(level_manifest::Materialize(*m,s.path).count>=2);
        std::printf("  %-30s %3u doors %2u pickups %2u hack (+%u other) %3u hiding %2u Androids %3u characters %2u arrivals %2u exits%s%s\n",
            m->level,v.doorCount,v.pickupCount,v.toolCount,m->unsupportedTools,v.hidingCount,v.rosterCount,m->characters.count,
            m->arrivals.count,m->switches.count,v.hasAlien?" alien":"",m->session?" SESSION":"");
    }
    // TECH_COMMS; TECH_HUB (reached by a carried level transition); SCI_HUB (TECH_HUB's exit) and
    // SCI_HOSPITALUPPER (SCI_HUB's): carried instead of ending co-op.
    CHECK(sessions==19);   // the whole campaign, with the LV-426 flashbacks
    for(const char* level:{"SCI_HUB","SCI_HOSPITALUPPER"}){const auto* m=level_registry::FindByLevel(level);
        CHECK(m&&m->session&&active_level::Build(*m,v)&&v.complete);}
    // Reached by the native names the previous level's exit names (TECH_HUB.inc, SCI_HUB.inc level exits).
    CHECK(level_registry::FindByNativeName("Production\\SCI_Hub")==level_registry::FindByLevel("SCI_HUB"));
    CHECK(level_registry::FindByNativeName("Production\\SCI_HospitalUpper")==level_registry::FindByLevel("SCI_HOSPITALUPPER"));
    CHECK(level_registry::FindByLevel("SCI_HUB")->alienCandidate==-1); // backstage-only Aliens: the mod spawns none there
    CHECK(level_registry::FindByNativeName("production/tech_comms")==&lm::gen_TECH_COMMS::Value);
    CHECK(level_registry::FindByNativeName("Production\\DLC\\ChallengeMap1")==level_registry::FindByLevel("DLC_CHALLENGEMAP1"));
    CHECK(!level_registry::FindByNativeName("Production\\ENG_Drydock")&&!level_registry::FindByNativeName(nullptr)&&!level_registry::FindByLevel("X"));
    CHECK(level_registry::FindByArchive(pinned::tech_comms_scope::TaylorArchive)==&lm::gen_TECH_COMMS::Value);
    // TECH_HUB, the next level from CHSV01: a session level since the carried level transition
    // (policy.json; twin scenario level_carry).
    const auto* hub=level_registry::FindByLevel("TECH_HUB");CHECK(hub&&hub->session);
    if(hub){bool fromComms=false;for(const auto& a:hub->arrivals)fromComms|=!std::strcmp(a.name,"Spawn_FromComms");CHECK(fromComms);}
}

// Pickup census (the runtime pickup census's shapes, pickup_native.cpp): every static row is a pickup_common
// AddToInventory (leaf E2835CFB) and every spawner row a GCIP_WorldPickup PickupSpawner_GCIP (EE103184).
// The generator already fails a level whose rows disagree with an independent count of those instances;
// these counts freeze that census (installed archives) so a regenerated table cannot lose a
// world pickup silently. Hack stations: the typed non-door list (Wall_Control_Package, Strongbox).
struct Census {const char* level;unsigned statics,spawners,hacks;};
static constexpr Census CensusRows[]={
    {"BSP_LV426_PT01",0,0,0},{"BSP_LV426_PT02",0,0,0},{"BSP_TORRENS",0,0,0},
    {"DLC_BSPNOSTROMO_RIPLEY",9,0,0},{"DLC_BSPNOSTROMO_RIPLEY_PATCH",9,0,0},{"DLC_BSPNOSTROMO_TWOTEAMS",2,0,0},
    {"DLC_BSPNOSTROMO_TWOTEAMS_PATCH",2,0,0},{"DLC_CHALLENGEMAP1",0,0,0},{"DLC_CHALLENGEMAP11",4,0,0},
    {"DLC_CHALLENGEMAP12",3,0,1},{"DLC_CHALLENGEMAP14",0,0,0},{"DLC_CHALLENGEMAP16",17,0,1},{"DLC_CHALLENGEMAP3",2,0,0},
    {"DLC_CHALLENGEMAP4",0,0,1},{"DLC_CHALLENGEMAP5",0,0,1},{"DLC_CHALLENGEMAP7",0,0,1},{"DLC_CHALLENGEMAP9",8,0,0},
    {"DLC_SALVAGEMODE1",19,0,2},{"DLC_SALVAGEMODE2",0,0,0},{"ENG_ALIEN_NEST",0,0,0},{"ENG_REACTORCORE",0,0,0},
    {"ENG_TOWPLATFORM",6,0,0},{"FRONTEND",0,0,0},{"HAB_AIRPORT",22,0,0},{"HAB_CORPORATEPENT",8,38,0},
    {"HAB_SHOPPINGCENTRE",0,0,0},{"SCI_ANDROIDLAB",32,0,1},{"SCI_HOSPITALLOWER",5,0,0},{"SCI_HOSPITALUPPER",1,19,0},
    {"SCI_HUB",0,0,0},{"SOLACE",0,15,1},{"TECH_COMMS",1,62,0},{"TECH_HUB",8,56,1},{"TECH_MUTHRCORE",0,0,0},
    {"TECH_RND",0,0,0},{"TECH_RND_HZDLAB",2,13,1},
};
static void PickupCensusAndHackStations(){
    CHECK(std::size(CensusRows)==level_registry::All().count);
    unsigned statics=0,hacks=0;
    for(const auto& row:CensusRows){
        const auto* m=level_registry::FindByLevel(row.level);CHECK(m);if(!m)continue;
        unsigned s=0,g=0;
        for(const auto& p:m->pickups){const auto path=lm::Materialize(*m,p.path);
            CHECK(path.count>=3&&path.ids[0]==0x4AF05BFEu&&path.ids[path.count-1]==(p.spawner?0xEE103184u:0xE2835CFBu));
            p.spawner?++g:++s;}
        CHECK(s==row.statics&&g==row.spawners);
        if(s!=row.statics||g!=row.spawners)std::printf("  %s: %u static + %u GCIP pickups, census %u + %u\n",row.level,s,g,row.statics,row.spawners);
        // Typed non-door hack stations: one per counted mechanism, package = the station (Wall_Control_Package)
        // or its child (Strongbox), side = the package's Door_Mechanism_Front (shared definition), so the
        // door hacking nodes (side + 97A08BEC + BD35EB16) fit an entity path.
        CHECK(m->hacks.count==row.hacks&&m->hacks.count==m->unsupportedTools);
        for(const auto& h:m->hacks){
            const auto station=lm::Materialize(*m,h.station),package=lm::Materialize(*m,h.package);
            CHECK(station.count>=2&&station.ids[0]==0x4AF05BFEu&&package.count+3<=entity_path::Path::Capacity);
            CHECK(h.side==0xCBF97570u&&(h.mechanism==5||h.mechanism==8)&&h.kind!=lm::HackKind::Other);
            const unsigned extra=h.kind==lm::HackKind::Strongbox?1u:0u;
            CHECK(package.count==station.count+extra&&std::memcmp(package.ids.data(),station.ids.data(),station.count*sizeof(uint32_t))==0);
            CHECK(unsigned(h.outputOffset)+h.outputCount<=m->hackOutputs.count);
            for(unsigned i=0;i<h.outputCount;++i){const auto& o=m->hackOutputs[h.outputOffset+i];
                CHECK(o.pin&&o.targetPin&&o.label&&(o.target.count==0||lm::Materialize(*m,o.target).ids[0]==0x4AF05BFEu));}
        }
        statics+=s;hacks+=m->hacks.count;
    }
    CHECK(statics==160&&hacks==11);
    // The campaign stations the levels have, with what they unlock.
    const auto outputs=[](const char* level,const char* pin,const char* targetPin){
        const auto* m=level_registry::FindByLevel(level);if(!m||!m->hacks.count)return false;
        const auto& h=m->hacks[0];
        for(unsigned i=0;i<h.outputCount;++i){const auto& o=m->hackOutputs[h.outputOffset+i];
            if(!std::strcmp(o.pin,pin)&&!std::strcmp(o.targetPin,targetPin))return true;}
        return false;};
    const auto kind=[](const char* level){const auto* m=level_registry::FindByLevel(level);return m&&m->hacks.count?m->hacks[0].kind:lm::HackKind::Other;};
    CHECK(kind("TECH_HUB")==lm::HackKind::Strongbox&&outputs("TECH_HUB","Unlocked","trigger"));            // Strongbox_1 opens (OPEN delay)
    CHECK(kind("SCI_ANDROIDLAB")==lm::HackKind::WallControl&&outputs("SCI_ANDROIDLAB","Unlocked","unlock_door")); // Door_SML_C_1
    CHECK(kind("TECH_RND_HZDLAB")==lm::HackKind::WallControl&&outputs("TECH_RND_HZDLAB","Unlocked","switch_on_lift")); // lift power
    CHECK(kind("SOLACE")==lm::HackKind::WallControl&&outputs("SOLACE","Unlocked","use_enable"));             // M27 Electric_Junction proxy
    CHECK(level_registry::FindByLevel("TECH_COMMS")->hacks.count==0);
}

// Alien choice (tools/level-manifest/emit_cpp.py choose_alien; build/alien-choice.txt explains each): the
// front-stage Xenomorph the level's script spawns and hands to the Alien director; cinematic, scripted
// and backstage-only Aliens are never picked. Frozen per level (character index, -1 = none).
struct AlienPick {const char* level;int candidate;};
static constexpr AlienPick AlienPicks[]={
    {"BSP_LV426_PT01",-1},{"BSP_LV426_PT02",-1},{"BSP_TORRENS",-1},{"DLC_BSPNOSTROMO_RIPLEY",1},{"DLC_BSPNOSTROMO_RIPLEY_PATCH",1},
    {"DLC_BSPNOSTROMO_TWOTEAMS",5},{"DLC_BSPNOSTROMO_TWOTEAMS_PATCH",5},{"DLC_CHALLENGEMAP1",0},{"DLC_CHALLENGEMAP11",15},
    {"DLC_CHALLENGEMAP12",0},{"DLC_CHALLENGEMAP14",10},{"DLC_CHALLENGEMAP16",0},{"DLC_CHALLENGEMAP3",-1},{"DLC_CHALLENGEMAP4",14},
    {"DLC_CHALLENGEMAP5",0},{"DLC_CHALLENGEMAP7",0},{"DLC_CHALLENGEMAP9",-1},{"DLC_SALVAGEMODE1",37},{"DLC_SALVAGEMODE2",13},
    {"ENG_ALIEN_NEST",2},{"ENG_REACTORCORE",-1},{"ENG_TOWPLATFORM",14},{"FRONTEND",-1},{"HAB_AIRPORT",-1},{"HAB_CORPORATEPENT",4},
    {"HAB_SHOPPINGCENTRE",-1},{"SCI_ANDROIDLAB",-1},{"SCI_HOSPITALLOWER",9},{"SCI_HOSPITALUPPER",31},{"SCI_HUB",-1},{"SOLACE",-1},
    {"TECH_COMMS",23},{"TECH_HUB",0},{"TECH_MUTHRCORE",-1},{"TECH_RND",-1},{"TECH_RND_HZDLAB",-1},
};
static void AlienChoice(){
    CHECK(std::size(AlienPicks)==level_registry::All().count);
    for(const auto& row:AlienPicks){
        const auto* m=level_registry::FindByLevel(row.level);CHECK(m);if(!m)continue;
        CHECK(m->alienCandidate==row.candidate);
        if(m->alienCandidate!=row.candidate)std::printf("  %s: Alien candidate %d, expected %d\n",row.level,m->alienCandidate,row.candidate);
        if(row.candidate>=0){const auto& c=m->characters[unsigned(row.candidate)];CHECK(c.species==lm::Species::Alien&&!c.backstage);}
        CHECK(m->hasAlienEntry==(row.candidate>=0));
    }
    // The old first-front-stage rule's cutscene picks are gone: HZDLAB Alien_CS (Cutscenes\m14_sc07),
    // TOWPLATFORM ABDUCTION_ALIEN (index 7, hidden from the tracker and cocooned), HOSPITALLOWER SCENE_ALIEN (6).
    CHECK(level_registry::FindByLevel("TECH_RND_HZDLAB")->alienCandidate==-1);
    CHECK(level_registry::FindByLevel("ENG_TOWPLATFORM")->alienCandidate!=7&&level_registry::FindByLevel("SCI_HOSPITALLOWER")->alienCandidate!=6);
    // TECH_HUB: policy override to the M06_AlienReveal_1 Alien at its own spawn point; the scored lobby hunter
    // (index 60) is already live when a carried session arrives (authored_actor_not_inactive).
    const auto* hub=level_registry::FindByLevel("TECH_HUB");
    CHECK(hub->characters[60].pair!=hub->characters[0].pair&&hub->characters[0].species==lm::Species::Alien);
    CHECK(std::memcmp(hub->alienEntry,hub->characters[0].pose,sizeof(hub->alienEntry))==0);
    CHECK(std::fabs(hub->alienEntry[0]-55.69f)<0.01f&&std::fabs(hub->alienEntry[1]-18.54f)<0.01f&&std::fabs(hub->alienEntry[2]+9.39f)<0.01f);
}

static void Activation(){
    // A TECH_COMMS CHSV keeps (re-selects) TECH_COMMS; other levels are refused until they are
    // session levels, so the active level and every table stay TECH_COMMS.
    auto save=Chsv("Production\\Tech_Comms");
    CHECK(level_registry::ForCheckpoint(save.data(),unsigned(save.size()))==&lm::gen_TECH_COMMS::Value);
    CHECK(level_registry::ActivateForCheckpoint(save.data(),unsigned(save.size()))&&&active_level::Manifest()==&lm::gen_TECH_COMMS::Value);
    save=Chsv("Production\\TECH_Hub");
    CHECK(level_registry::ForCheckpoint(save.data(),unsigned(save.size()))==level_registry::FindByLevel("TECH_HUB"));
    // (TECH_HUB is a session level: its CHSV activates it, below.)
    save=Chsv("Production\\Frontend");
    CHECK(level_registry::ForCheckpoint(save.data(),unsigned(save.size()))==level_registry::FindByLevel("FRONTEND"));
    CHECK(!level_registry::ActivateForCheckpoint(save.data(),unsigned(save.size()))&&&active_level::Manifest()==&lm::gen_TECH_COMMS::Value);
    save=Chsv("Production\\ENG_Drydock");CHECK(!level_registry::ActivateForCheckpoint(save.data(),unsigned(save.size())));
    CHECK(door_catalog::Count()==96);
    // Explicit activation (the future transition barrier): every view follows the active level.
    const auto* hub=level_registry::FindByLevel("TECH_HUB");
    const auto& before=active_level::Current();
    CHECK(hub&&active_level::Activate(*hub)&&&active_level::Manifest()==hub);
    CHECK(door_catalog::Count()==hub->doors.count&&pickup_catalog::Count()==hub->pickups.count&&tool_catalog::Count()==hub->tools.count&&
          player_hiding_catalog::Count()==hub->hiding.count);
    CHECK(door_catalog::Index(pinned::door_catalog::Paths[0])<0&&door_catalog::Index(door_catalog::Paths()[3])==3);
    CHECK(level_scope::ActiveCanonical()==hub->canonical&&level_scope::ArchivePath(*hub)=="DATA\\ENV\\PRODUCTION\\TECH_HUB\\WORLD\\COMMANDS.PAK");
    save=Chsv("Production\\TECH_Hub");CHECK(load_wire::SupportedCheckpoint(save.data(),unsigned(save.size()))); // the active session level
    save=Chsv("Production\\Tech_Comms");CHECK(!load_wire::SupportedCheckpoint(save.data(),unsigned(save.size()))); // no longer active
    CHECK(Bytes(before.doors[0],pinned::door_catalog::Paths[0])); // an old view stays readable
    CHECK(active_level::Activate(*hub)&&&active_level::Manifest()==hub); // idempotent, cached
    // A level without a front-stage Xenomorph has no candidate or entry.
    const auto* frontend=level_registry::FindByLevel("FRONTEND");
    CHECK(frontend&&active_level::Activate(*frontend)&&!authored_alien::HasCandidate()&&!authored_alien::HasEntry()&&
          authored_alien::Candidate().path.count==0&&door_catalog::Count()==0&&pickup_catalog::Count()==0);
    // Back to TECH_COMMS: identical tables again.
    CHECK(active_level::Activate(lm::gen_TECH_COMMS::Value)&&&active_level::Current()==&before);
    CHECK(door_catalog::Count()==96&&Bytes(door_catalog::Paths()[0],pinned::door_catalog::Paths[0]));
    save=Chsv("Production\\Tech_Comms");CHECK(load_wire::SupportedCheckpoint(save.data(),unsigned(save.size())));
    // A verified TECH_HUB CHSV now activates TECH_HUB (a session level); a TECH_COMMS one returns.
    save=Chsv("Production\\TECH_Hub");
    CHECK(level_registry::ActivateForCheckpoint(save.data(),unsigned(save.size()))&&&active_level::Manifest()==hub);
    save=Chsv("Production\\Tech_Comms");
    CHECK(level_registry::ActivateForCheckpoint(save.data(),unsigned(save.size()))&&&active_level::Current()==&before);
}

// Per-level parity data: traversal instances and the copy's identity composite from the
// level manifest, trigger/gate/lift tables per session level (tools/trigger-manifest/generate.py), selected for the
// active level (game/level_scripts.h).
static void ParityData(){
    // TECH_COMMS's traversals are exactly the eight instances full_player_traversal.cpp pinned by hand before.
    struct Old {entity_path::Path path;uint32_t composite;};
    const Old old[]={
        {{5,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x8DD4EA30u,0x7AB9A94Du}},0x98A16405u},{{4,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x4994AC18u}},0x98A16405u},
        {{4,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xD660C189u}},0x98A16405u},{{4,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x0E0387CDu}},0x0114A436u},
        {{4,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x4FA27798u}},0x0114A436u},{{4,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0xA207D825u}},0x0114A436u},
        {{5,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xF34AE615u,0x847FE336u}},0x611975AEu},{{5,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xA5E2823Du,0x847FE336u}},0x611975AEu}};
    const auto& comms=active_level::Current();
    CHECK(comms.manifest==&lm::gen_TECH_COMMS::Value&&comms.traversalCount==std::size(old));
    for(const auto& o:old){unsigned hits=0;
        for(unsigned i=0;i<comms.traversalCount;++i)hits+=Bytes(comms.traversals[i].path,o.path)&&comms.traversals[i].composite==o.composite;
        CHECK(hits==1);}
    // Identity: Ripley_3P_v4 / PlayerCharacter1_1 where the archive has it; none in TECH_HUB and SCI_HOSPITALUPPER
    // (only SpawnPositionSelect's is_player Character), so the copy keeps its synthetic pair there.
    const auto identity=[](const char* level,uint32_t composite,uint32_t character){const auto* m=level_registry::FindByLevel(level);
        return m&&m->identityComposite==composite&&m->identityCharacter==character;};
    CHECK(identity("TECH_COMMS",0x8585AE74u,0x5EA80A72u)&&identity("SCI_HUB",0x8585AE74u,0x5EA80A72u));
    CHECK(identity("TECH_HUB",0,0)&&identity("SCI_HOSPITALUPPER",0,0));
    static active_level::View v;
    const auto traversals=[&](const char* level){const auto* m=level_registry::FindByLevel(level);return m&&active_level::Build(*m,v)?v.traversalCount:~0u;};
    CHECK(traversals("TECH_HUB")==0&&traversals("SCI_HUB")==1&&traversals("SCI_HOSPITALUPPER")==7);  // TECH_HUB has no player ladder/mantle/floor vent
    for(const auto* m:level_registry::All()){
        CHECK(active_level::Build(*m,v)&&v.traversalCount==m->traversals.count&&v.traversalCount<=active_level::TraversalCapacity);
        for(unsigned i=0;i<v.traversalCount;++i){const auto& t=v.traversals[i];
            CHECK(t.path.count>=2&&t.path.ids[0]==0x4AF05BFEu&&(t.composite==0x98A16405u||t.composite==0x0114A436u||t.composite==0x611975AEu));}
        CHECK((m->identityComposite==0)==(m->identityCharacter==0));
    }
    // Trigger/gate/lift tables: one per session level (TECH_COMMS first, the compile-time default), each sorted.
    namespace tc=trigger_catalog;namespace gc=story_gate_catalog;namespace lc=lift_catalog;
    CHECK(tc::TableCount==19&&gc::TableCount==19&&lc::TableCount==19);
    CHECK(!std::strcmp(tc::Tables[0].level,"TECH_COMMS")&&tc::Tables[0].rows==tc::Rows&&tc::Tables[0].count==955&&gc::Tables[0].count==6&&lc::Tables[0].count==3);
    for(unsigned t=0;t<tc::TableCount;++t){const auto& table=tc::Tables[t];
        for(unsigned i=1;i<table.count;++i){const auto& a=table.rows[i-1];const auto& b=table.rows[i];CHECK(a.leaf<b.leaf||(a.leaf==b.leaf&&a.parent<b.parent));}
        CHECK(level_registry::FindByLevel(table.level)&&level_registry::FindByLevel(table.level)->session);
        CHECK(!std::strcmp(gc::Tables[t].level,table.level)&&!std::strcmp(lc::Tables[t].level,table.level));
        CHECK(gc::Tables[t].count<=gc::Capacity&&lc::Tables[t].count<=lc::Capacity);
        if(std::strcmp(table.level,"TECH_COMMS")&&std::strcmp(table.level,"HAB_AIRPORT"))CHECK(gc::Tables[t].count==0);   // the story gates are M07's (TECH_COMMS) and Axel's (HAB_AIRPORT)
    }
    // Selection: the active level's table from an accepted archive; another level only with [net] level_parity.
    for(const auto* m:level_registry::All()){
        const auto* off=level_scripts::Select(*m,tc::Tables,tc::TableCount,false);
        const auto* on=level_scripts::Select(*m,tc::Tables,tc::TableCount,true);
        const bool comms=m==&lm::gen_TECH_COMMS::Value;
        CHECK(comms?off==&tc::Tables[0]:off==nullptr);
        CHECK(m->session?(on&&!std::strcmp(on->level,m->level)):on==nullptr);
        CHECK(level_scripts::Applies(*m,false)==comms&&level_scripts::Applies(*m,true));
        if(m->session){CHECK(level_scripts::Select(*m,lc::Tables,lc::TableCount,true)&&level_scripts::Select(*m,gc::Tables,gc::TableCount,true));}
    }
    const auto* hub=level_registry::FindByLevel("TECH_HUB");
    const auto* hubTriggers=level_scripts::Select(*hub,tc::Tables,tc::TableCount,true);
    const auto* hubLifts=level_scripts::Select(*hub,lc::Tables,lc::TableCount,true);
    CHECK(hubTriggers&&hubTriggers->count>0&&hubLifts&&hubLifts->count==3);
    unsigned classified=0;for(unsigned i=0;hubTriggers&&i<hubTriggers->count;++i)classified+=hubTriggers->rows[i].cls!=tc::Class::Native;
    CHECK(classified>0);
    for(unsigned i=0;hubTriggers&&i<hubTriggers->count;++i){const auto c=hubTriggers->rows[i].cls;   // the rules of volumes.py: no hand-reviewed SE/SS
        CHECK(c!=tc::Class::SE&&c!=tc::Class::SS);}
    // Every campaign level's own story volumes are host-decided (mission 2: Axel, the objectives).
    const auto* airport=level_scripts::Select(*level_registry::FindByLevel("HAB_AIRPORT"),tc::Tables,tc::TableCount,true);
    unsigned story=0;for(unsigned i=0;airport&&i<airport->count;++i)story+=airport->rows[i].cls==tc::Class::S;CHECK(story>=50);
    // A table is used only for an archive its level accepts.
    auto other=*hub;static const lm::Digest unknown{};other.accepted={&unknown,1};
    CHECK(!level_scripts::Select(other,tc::Tables,tc::TableCount,true));
    CHECK(level_scripts::SameDigest(tc::Tables[0].archive,pinned::tech_comms_scope::Manifest));
}

int main(){
    TechCommsEquivalence();
    ParityData();
    RuntimeViewsDefaultToTechComms();
    AllLevels();
    PickupCensusAndHackStations();
    AlienChoice();
    Activation();
    std::printf(failures?"level manifest: %d of %d checks FAILED\n":"level manifest: %d failures, %d checks passed\n",failures,checks);
    return failures?1:0;
}
