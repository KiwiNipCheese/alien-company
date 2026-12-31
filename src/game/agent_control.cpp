#include "game/coop_difficulty.h"
#include "game/script_lock_guard.h"
#include "game/load_watch.h"
#include "game/second_alien.h"
#include "game/agent_control.h"
#include "game/alert_trace.h"
#include "game/suspicious_items.h"
#include "game/player_hiding_kill_native.h"
#include "core/twin.h"
#include "core/relaunch.h"
#include "core/frame_cost.h"
#include "game/npc_pose_native.h"
#include "game/native_net_capture.h"
#include "game/npc_hearing.h"
#include "game/own_acts.h"
#include "game/copy_hidden.h"
#include "game/copy_wound.h"
#include "game/alien_hiding_probe.h"
#include "game/npc_voice.h"
#include "game/npc_tension.h"
#include "game/npc_eyes.h"
#include "game/npc_notice.h"
#include "game/npc_chatter.h"
#include "game/copy_camera_gate.h"
#include "game/copy_weapon_gate.h"
#include "game/holder_swing.h"
#include "game/tracker_partner.h"
#include "net/ping.h"
#include "game/player_keys.h"
#include "game/engine_clock.h"
#include "game/ragdoll_pose.h"
#include "game/story_gates.h"
#include "game/npc_native_action.h"
#include "game/story_triggers.h"
#include "game/lift_rides.h"
#include "game/scene_relay.h"
#include "game/beat_relay.h"
#include "game/movie_relay.h"
#include "game/rewire_relay.h"
#include "game/container_doors.h"
#include "game/ending.h"
#include "game/own_death.h"
#include "game/device_screens.h"
#include "game/container_doors.h"
#include "game/vent_ambush.h"
#include "game/device_in_use.h"
#include "game/give_item.h"
#include "game/shared_recordings.h"
#include "game/spectate.h"
#include "game/after_kill.h"
#include "game/burning.h"
#include "game/restore_wait.h"
#include "game/npc_held.h"
#include "game/spawn_guard.h"
#include "net/load_wait.h"
#include "net/share_channel.h"
#include "net/arrival_cover.h"
#include "game/objective_mirror.h"
#include "game/world_activity.h"
#include "game/full_player_copy.h"
#include "game/full_player_retirement.h"
#include "game/catalog_lifetime_diagnostics.h"
#include "game/full_player_equipment.h"
#include "game/full_player_ownership.h"
#include "game/authored_alien.h"
#include "game/authored_alien_policy.h"
#include "game/npc_lifecycle_native.h"
#include "game/full_body_request.h"
#include "game/full_player_appearance.h"
#include "game/level_package.h"
#include "game/full_player_audio.h"
#include "game/own_equipment.h"
#include "game/copy_item_look.h"
#include "render/dark_frame.h"
#include "game/full_player_torch.h"
#include "game/copy_visor.h"
#include "render/debug_renderer.h"
#include "game/full_player_protection.h"
#include "game/full_player_traversal.h"
#include "game/copy_pose.h"
#include "game/copy_smooth.h"
#include "game/copy_sight.h"
#include "game/copy_duck.h"
#include "game/copy_shape.h"
#include "game/door_trace.h"
#include "game/pickup_native.h"
#include "game/loot_seed.h"
#include "net/door_channel.h"
#include "net/npc_position_channel.h"
#include "net/player_channel.h"
#include "net/multiplayer_replay.h"
#include "net/world_channel_replay.h"
#include "net/load_channel.h"
#include "game/active_level.h"
#include "net/native_event_channel.h"
#include "net/session.h"
#include "net/feature_recovery.h"
#include "core/config.h"
#include "core/file_digest.h"
#include "game/npc_replica_native.h"
#include "game/npc_replica_ai.h"
#include "game/npc_ownership.h"
#include "game/npc_kind.h"
#include "game/agent_control_model.h"
#include "game/character_spawn.h"
#include "game/clone_walk.h"
#include "game/clone_pose.h"
#include "game/clone_sight.h"
#include "game/game_state.h"
#include "game/checkpoint_control.h"
#include "game/fresh_checkpoint.h"
#include "game/join_arrival.h"
#include "game/rejoin_inventory.h"
#include "game/friend_saves.h"
#include "game/checkpoint_identity.h"
#include "game/player_swap.h"
#include "game/own_load.h"
#include "game/own_profile.h"
#include "game/loading_screen.h"
#include "game/ui_thread.h"
#include "game/grab_partner.h"
#include "game/session_guards.h"
#include "game/test_lease.h"
#include "game/player_baseline.h"
#include "render/hud_notice.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/version.h"
#include <windows.h>
#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include "game/gamepad_demo.h"
#include "game/npc_live.h"
#include "game/npc_target.h"
#include "game/npc_attack_pacing.h"
#include "game/fair_grab.h"
#include "game/npc_weapon_relay.h"
#include "game/nearest_joe.h"
#include "game/player_teleport.h"
#include "game/native_health_sync.h"
#include "game/npc_position_native.h"
#include "game/alert_trace.h"
#include "game/player_hiding_native.h"
#include "net/access_channel.h"
#include "net/pause_channel.h"
#include "game/running_screens.h"
#include "game/twin_items.h"

namespace aimp {
namespace {
std::atomic<uint64_t> healthUntil{0};
struct Health { uintptr_t body=0;uint32_t id=0;uint16_t current=0,maximum=0;bool valid=false; };
bool HealthWord(uintptr_t address,uintptr_t* value) {
    __try {*value=*reinterpret_cast<uintptr_t*>(address);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Character root position (body+0x70, the same field the full-player capture
// transmits). Guarded: the body can be torn down between frames.
bool ReadBodyRoot(uintptr_t body,float out[3]) {
    __try {
        std::memcpy(out,reinterpret_cast<const void*>(body+0x70),12);
        return std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadHealth(Health& h,uint32_t expectedPlayerId,bool restore=false) {
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    __try {
        const unsigned char signature[]={0x0F,0xB7,0x86,0x3E,0x03,0x00,0x00};
        if(memcmp(reinterpret_cast<void*>(base+0x93FC5),signature,sizeof(signature)))return false;
        const auto body=player_baseline::Resolve(base,expectedPlayerId,HealthWord,true);
        if(!body || *reinterpret_cast<uintptr_t*>(body)!=base+0xEF5D80)return false;
        const auto id=*reinterpret_cast<uint32_t*>(body+0x50);
        if(!id || id!=expectedPlayerId || (restore && (body!=h.body || id!=h.id)))return false;
        const auto current=*reinterpret_cast<uint16_t*>(body+0x33C);
        const auto maximum=*reinterpret_cast<uint16_t*>(body+0x33E);
        const auto scale=*reinterpret_cast<float*>(body+0x340);
        uint16_t target=0;
        if(!agent_control::HealthTarget(current,maximum,scale,target))return false;
        if(body!=player_baseline::Resolve(base,expectedPlayerId,HealthWord,true) || id!=*reinterpret_cast<uint32_t*>(body+0x50))return false;
        h.body=body;h.id=id;h.current=current;h.maximum=target;h.valid=true;
        if(restore) {
            *reinterpret_cast<uint16_t*>(body+0x33C)=target;
            h.current=*reinterpret_cast<uint16_t*>(body+0x33C);
            return h.current==target;
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
uint32_t TwinWord(uintptr_t at){uintptr_t v=0;return at&&HealthWord(at,&v)?uint32_t(v):0u;}
uint8_t TwinByte(uintptr_t at){
    __try {return at?*reinterpret_cast<const uint8_t*>(at):uint8_t(0);}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
// Twin testbed combat view for the attack scenario, read-only: each player
// body this process owns natively (its own player and the remote copy) with
// HP, root, paired byte and current action; both health-authority lanes; every
// registered Android with its HP, distances, current action, selected target
// and alertness. Action values are vtable RVAs (Character+36C).
std::string TwinCombatJson(){
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const auto local=npc_position_native::NativePlayer(base,[](uintptr_t at,uint32_t* out){*out=TwinWord(at);return *out!=0;});
    FullPlayerNativeContext c;const uintptr_t remote=FullPlayerCopyContext(c,false)&&c.generation==CharacterSpawnGeneration()?c.body:0;
    float localRoot[3]{},remoteRoot[3]{};
    const bool localValid=local&&TwinWord(local)==base+0xEF5D80&&ReadBodyRoot(local,localRoot);
    const bool remoteValid=remote&&TwinWord(remote)==base+0xEF5D80&&ReadBodyRoot(remote,remoteRoot);
    const auto action=[&](uintptr_t body){const auto a=TwinWord(body+0x36C);const auto vt=a?TwinWord(a):0;return vt>base?vt-uint32_t(base):0u;};
    const auto body=[&](const char* name,uintptr_t b,bool valid,const float* root){
        char out[320];const auto packed=valid?TwinWord(b+0x33C):0;
        _snprintf_s(out,sizeof(out),_TRUNCATE,"\"%s\":{\"valid\":%s,\"body\":\"%08X\",\"id\":%u,\"current\":%u,\"maximum\":%u,\"root\":[%.3f,%.3f,%.3f],\"paired\":%u,\"action\":\"%06X\"}",
            name,valid?"true":"false",unsigned(b),valid?TwinWord(b+0x50):0u,packed&65535,packed>>16,root[0],root[1],root[2],valid?TwinByte(b+0x297):0u,valid?action(b):0u);
        return std::string(out);
    };
    const auto lane=[](const char* name,const NativePlayerHealthSnapshot& s){
        char out[320];
        _snprintf_s(out,sizeof(out),_TRUNCATE,"\"%s\":{\"active\":%s,\"pending\":%s,\"failed\":%s,\"deathRequested\":%s,\"revision\":%u,\"appliedRevision\":%u,\"current\":%u,\"maximum\":%u,\"reason\":\"%s\"}",
            name,s.active?"true":"false",s.pending?"true":"false",s.failed?"true":"false",s.deathRequested?"true":"false",s.revision,s.appliedRevision,s.current,s.maximum,s.reason?s.reason:"");
        return std::string(out);
    };
    // Androids (kind 2, the heavy ones 7) as before; the Alien (kind 1, scenario `alien`) in its
    // own list with the same fields: target is its selected AI record's body id
    // (system+10 -> record+430, the record alien_perception.cpp reads back).
    std::string joes,aliens;
    for(unsigned i=0;i<18;++i){
        const auto b=TwinWord(base+0x1307A48+i*0xB0);
        if(!b||b==local||b==remote||TwinWord(b)!=base+0xEF5D80)continue;
        const auto profile=TwinWord(b+0x64);const auto kind=profile?TwinWord(profile+4):0u;if(!profile||(kind!=2&&kind!=1&&kind!=7))continue;
        float root[3]{};if(!ReadBodyRoot(b,root))continue;
        const auto distance=[&](bool valid,const float* other){if(!valid)return -1.f;float n=0;for(int k=0;k<3;++k){const float d=root[k]-other[k];n+=d*d;}return std::sqrt(n);};
        const auto system=TwinWord(b+0x34A8),selected=system?TwinWord(system+0x10):0,alert=TwinWord(b+0x34CC);
        // An Android grapple attacker (EAE1B8): the victim's struggle progress
        // as retail 25F300 keeps it (C0 presses toward the attributes+2C4
        // threshold; BF is the mash window its can_start_breakout event opens).
        const auto current=TwinWord(b+0x36C);const bool grapple=current&&TwinWord(current)==base+0xEAE1B8&&TwinWord(current+4)==b;
        const auto attributes=grapple?TwinWord(b+0x1154):0u;
        // Android attack selector (ECC390) mode +81C: 1 hit, 2 grapple, 3 kill (npc_copy_kill.h).
        const auto selector=kind!=1?TwinWord(b+0x34B4):0u;const auto attackMode=selector&&TwinWord(selector)==base+0xECC390?TwinWord(selector+0x81C):0u;
        // gravity/charHidden: the Character's +263 / +266 (3C0070 clears gravity
        // and sets +266 while it travels hidden; 3C0220 restores both).
        auto& list=kind==1?aliens:joes;char row[720];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"id\":%u,\"hp\":%u,\"root\":[%.3f,%.3f,%.3f],\"dLocal\":%.3f,\"dRemote\":%.3f,\"action\":\"%06X\",\"paired\":%u,\"target\":%u,\"alert\":%u,\"held\":%s,\"mode\":%u,\"hidden\":%u,"
            "\"parent\":\"%08X\",\"floor\":%u,\"gravity\":%u,\"charHidden\":%u,\"mashCounter\":%d,\"mashThreshold\":%d,\"mashWindow\":%u,\"attackMode\":%u,\"seen\":%.2f,\"retreat\":%.0f,\"retreatLevel\":%u}",
            list.empty()?"":",",TwinWord(b+0x50),TwinWord(b+0x33C)&65535,root[0],root[1],root[2],distance(localValid,localRoot),distance(remoteValid,remoteRoot),
            action(b),TwinByte(b+0x297),selected?TwinWord(selected+0x430):0u,alert?TwinWord(alert+8):0u,NpcOwnershipHeld(b)?"true":"false",TwinWord(b+0x2CF0),TwinByte(b+0x2D9),
            TwinWord(b+0x58),TwinByte(b+0x424C),   // floor: the Joe is a corpse trap (390DF0)
            TwinByte(b+0x263),TwinByte(b+0x266),
            grapple?int(TwinWord(current+0xC0)):-1,attributes?int(int16_t(TwinWord(attributes+0x2C4)&0xffff)):-1,grapple?TwinByte(current+0xBF):0u,attackMode,[&]{float v=0;const auto w=selected?TwinWord(selected+0x474):0u;std::memcpy(&v,&w,4);return std::isfinite(v)?v:0.f;}(),   // seen: the visibility of its selected target (record +474)
            [&]{float v=0;const auto g=TwinWord(b+0x4234);const auto w=g?TwinWord(g+0x68):0u;std::memcpy(&v,&w,4);return std::isfinite(v)?v:0.f;}(),[&]{const auto g=TwinWord(b+0x4234);return g?TwinWord(g+0x74):0u;}());   // retreat: what fire has done to it (3C44F0 adds, 2D98E0 takes in; from 3000, level 3, it runs into its vents)
        list+=row;
    }
    // Humans (kinds 3..9; twin scenarios human_*): selected target, alertness and
    // the weapon controller (body+1100: slot +150C, drawn +1510, slot item ->
    // weapon entity pair +14/+18, clip +E0), on either process.
    std::string humans;
    for(unsigned i=0;i<18;++i){
        const auto b=TwinWord(base+0x1307A48+i*0xB0);
        if(!b||b==local||b==remote||TwinWord(b)!=base+0xEF5D80)continue;
        const auto profile=TwinWord(b+0x64);const auto kind=profile?TwinWord(profile+4):0u;if(!profile||kind<3||kind>9)continue;
        float root[3]{};if(!ReadBodyRoot(b,root))continue;
        const auto distance=[&](bool valid,const float* other){if(!valid)return -1.f;float n=0;for(int k=0;k<3;++k){const float d=root[k]-other[k];n+=d*d;}return std::sqrt(n);};
        const auto system=TwinWord(b+0x34A8),selected=system?TwinWord(system+0x10):0,alert=TwinWord(b+0x34CC);
        const auto controller=TwinWord(b+0x1100),slot=controller?TwinWord(controller+0x150C):0xFFFFFFFFu;
        const auto item=controller&&slot<11?TwinWord(controller+slot*4):0u;
        char row[520];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"id\":%u,\"kind\":%u,\"pair\":\"%08X:%08X\",\"hp\":%u,\"root\":[%.3f,%.3f,%.3f],\"dLocal\":%.3f,\"dRemote\":%.3f,\"action\":\"%06X\","
            "\"owned\":%u,\"target\":%u,\"alert\":%u,\"weapon\":{\"slot\":%d,\"drawn\":%u,\"item\":\"%08X\",\"pair\":\"%08X:%08X\",\"clip\":%d}}",
            humans.empty()?"":",",TwinWord(b+0x50),kind,TwinWord(b+0x54),TwinWord(b+0x58),TwinWord(b+0x33C)&65535,root[0],root[1],root[2],
            distance(localValid,localRoot),distance(remoteValid,remoteRoot),action(b),TwinByte(profile+0x1F),
            selected?TwinWord(selected+0x430):0u,alert?TwinWord(alert+8):0u,controller?int(slot):-1,controller?TwinByte(controller+0x1510):0u,
            item,item?TwinWord(item+0x14):0u,item?TwinWord(item+0x18):0u,item?int(TwinWord(item+0xE0)):-1);
        humans+=row;
    }
    const auto hh=NpcHumanHostileRead();char hostile[480];
    _snprintf_s(hostile,sizeof(hostile),_TRUNCATE,"\"humanHostile\":{\"active\":%s,\"state\":\"%s\",\"remoteId\":%u,\"actorId\":%u,\"visits\":%u,\"matches\":%u,"
        "\"forces\":%u,\"forcedRecord\":\"%08X\",\"selectedId\":%u,\"alertCalls\":%u,\"currentAlert\":%u,\"relationHits\":%u,\"released\":%u,\"remainingMs\":%u}",
        hh.active?"true":"false",hh.state,hh.remoteId,hh.actorId,hh.visits,hh.matches,hh.forces,hh.forcedRecord,hh.selectedId,hh.alertCalls,
        hh.currentAlert,hh.relationHits,hh.released,hh.remainingMs);
    // Every registered Character (18 native slots), any species: the shared
    // script pair, the kind, the ownership byte spec+1F, the creation bit +307,
    // the faction (body+2E4) and its enemy mask ([world+34][faction], the bit
    // 37A790 tests for "is enemy of").
    std::string registry;const auto factionMasks=TwinWord(TwinWord(base+0x12F0C88)+0x34);
    for(unsigned i=0;i<18;++i){
        const auto b=TwinWord(base+0x1307A48+i*0xB0);
        if(!b||TwinWord(b)!=base+0xEF5D80)continue;
        const auto spec=TwinWord(b+0x64);float root[3]{};const bool rooted=ReadBodyRoot(b,root);
        // Why the generic binder does or does not capture this body: the
        // executor/physical classes it requires and the script-pair binding.
        const auto entry=base+0x1307A48+i*0xB0,executor=TwinWord(b+0x34D8),wrapper=TwinWord(entry+12),physical=wrapper?TwinWord(wrapper+16):0u;
        const auto rva=[&](uint32_t object){const auto vt=object?TwinWord(object):0u;return vt>base?vt-uint32_t(base):0u;};
        const auto read=[](uintptr_t at,uint32_t* out){uintptr_t v=0;if(!at||!HealthWord(at,&v))return false;*out=uint32_t(v);return true;};
        entity_path::Path bound;const bool pairBound=npc_position_native::BindPair(base,TwinWord(b+0x54),TwinWord(b+0x58),read,bound);
        const char* capture=npc_position_native::CaptureRefusal(base,entry,CharacterSpawnGeneration(),read);
        const bool captured=!std::strcmp(capture,"captured");
        const auto faction=TwinWord(b+0x2E4);const auto enemies=factionMasks&&faction<32?TwinWord(factionMasks+faction*4):0u;
        char row[660];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"slot\":%u,\"body\":\"%08X\",\"id\":%u,\"kind\":%u,\"species\":\"%s\",\"pair\":\"%08X:%08X\",\"player\":%u,\"owned\":%u,\"created307\":%u,\"faction\":%u,\"enemies\":\"%08X\","
            "\"hp\":%u,\"root\":[%.3f,%.3f,%.3f],\"rooted\":%s,\"action\":\"%06X\",\"held\":%s,\"local\":%s,\"remote\":%s,"
            "\"executorVt\":\"%06X\",\"physicalVt\":\"%06X\",\"executorOwner\":%s,\"pairBound\":%s,\"pathLength\":%u,\"captured\":%s,\"capture\":\"%s\"}",
            registry.empty()?"":",",i,unsigned(b),TwinWord(b+0x50),spec?TwinWord(spec+4):0u,npc_kind::Name(spec?TwinWord(spec+4):99u),
            TwinWord(b+0x54),TwinWord(b+0x58),spec?TwinByte(spec+0x1C):0u,spec?TwinByte(spec+0x1F):0u,TwinByte(b+0x307),faction,enemies,
            TwinWord(b+0x33C)&65535,root[0],root[1],root[2],rooted?"true":"false",action(b),NpcOwnershipHeld(b)?"true":"false",
            b==local?"true":"false",b==remote?"true":"false",rva(executor),rva(physical),
            executor&&TwinWord(executor+12)==b&&TwinWord(executor+16)==TwinWord(b+0x50)?"true":"false",
            pairBound?"true":"false",bound.count,captured?"true":"false",capture);
        registry+=row;
    }
    const auto p=NpcProvokeRead();const auto ap=NpcAlienProvokeRead();char provoke[1024];
    _snprintf_s(provoke,sizeof(provoke),_TRUNCATE,"\"provoke\":{\"active\":%s,\"state\":\"%s\",\"remoteId\":%u,\"visits\":%u,\"matches\":%u,\"calls\":%u,\"count\":%u,\"remainingMs\":%u},"
        "\"alienProvoke\":{\"active\":%s,\"state\":\"%s\",\"remoteId\":%u,\"visits\":%u,\"matches\":%u,\"inRange\":%u,\"calls\":%u,\"remainingMs\":%u,\"lastActor\":%u,\"lastDistance\":%.2f,"
        "\"melee\":{\"available\":%u,\"inRangeAvailable\":%u,\"entries\":%u,\"matchBits\":%u,\"clearBits\":%u,\"bothBits\":%u,\"alienBusy\":%u,\"alienLow\":%u,\"targetLow\":%u,\"targetSpecial\":%u,\"targetLocal\":%u},"
        "\"grab\":%s,\"grabCalls\":%u,\"grabBegun\":%u,\"grabResult\":\"%s\",\"grabDeferred\":%u,\"grabDeferredAction\":\"%06X\"}",
        p.active?"true":"false",p.state,p.remoteId,p.visits,p.matches,p.calls,p.count,p.remainingMs,
        ap.active?"true":"false",ap.state,ap.remoteId,ap.visits,ap.matches,ap.inRange,ap.calls,ap.remainingMs,ap.lastActor,ap.lastDistance,
        ap.available,ap.inRangeAvailable,ap.entries,ap.matchBits,ap.clearBits,ap.bothBits,unsigned(ap.alienBusy),unsigned(ap.alienLow),unsigned(ap.targetLow),
        unsigned(ap.targetSpecial),unsigned(ap.targetLocal),ap.grab?"true":"false",ap.grabCalls,ap.grabBegun,ap.grabResult,
        ap.grabDeferred,ap.grabDeferredAction);
    const auto ad=NpcAlienDecisionRead();char decision[1600];
    _snprintf_s(decision,sizeof(decision),_TRUNCATE,
        "\"alienDecision\":{\"visits\":%u,\"actor\":%u,\"targetId\":%u,\"targetKind\":%u,\"route\":%d,\"routeQuery\":%s,\"routeDistance\":%.2f,"
        "\"queryVisits\":%u,\"queryDone\":%u,\"queryResult\":%d,\"queryTarget\":[%.2f,%.2f,%.2f],\"queryObserver\":[%.2f,%.2f,%.2f],"
        "\"routeResultsCopy\":[%u,%u,%u,%u,%u,%u,%u,%u],\"routeResultsLocal\":[%u,%u,%u,%u,%u,%u,%u,%u],\"routeEnd\":[%.2f,%.2f,%.2f],"
        "\"motivations\":\"%llX\",\"permissions\":\"%llX\",\"level\":[%d,%d,%d,%d,%d,%d,%d,%d],\"triggered\":%u,\"timers\":%u,\"flags\":\"%08X\",\"targetFlags\":\"%08X\","
        "\"haveTarget\":%u,\"selfInVent\":%u,\"targetInVent\":%u,\"targetBusy\":%u,\"enemy\":%u,"
        "\"localVisits\":%u,\"copyVisits\":%u,\"attackLocal\":%u,\"attackCopy\":%u,\"visualLocal\":%u,\"visualCopy\":%u,\"routeLocal\":%u,\"routeCopy\":%u}",
        ad.visits,ad.actor,ad.targetId,ad.targetKind,int(ad.route),ad.routeQuery?"true":"false",ad.routeDistance,
        ad.queryVisits,ad.queryDone,int(ad.queryResult),ad.queryTarget[0],ad.queryTarget[1],ad.queryTarget[2],
        ad.queryObserver[0],ad.queryObserver[1],ad.queryObserver[2],
        ad.routeResultCopy[0],ad.routeResultCopy[1],ad.routeResultCopy[2],ad.routeResultCopy[3],ad.routeResultCopy[4],ad.routeResultCopy[5],
        ad.routeResultCopy[6],ad.routeResultCopy[7],ad.routeResultLocal[0],ad.routeResultLocal[1],ad.routeResultLocal[2],ad.routeResultLocal[3],
        ad.routeResultLocal[4],ad.routeResultLocal[5],ad.routeResultLocal[6],ad.routeResultLocal[7],ad.routeEnd[0],ad.routeEnd[1],ad.routeEnd[2],
        static_cast<unsigned long long>(ad.motivations),static_cast<unsigned long long>(ad.permissions),
        ad.level[0],ad.level[1],ad.level[2],ad.level[3],ad.level[4],ad.level[5],ad.level[6],ad.level[7],ad.triggered,ad.timers,ad.flags,ad.targetFlags,
        unsigned(ad.haveTarget),unsigned(ad.selfInVent),unsigned(ad.targetInVent),unsigned(ad.targetBusy),unsigned(ad.enemy),
        ad.localVisits,ad.copyVisits,ad.attackLocal,ad.attackCopy,ad.visualLocal,ad.visualCopy,ad.routeLocal,ad.routeCopy);
    std::string census="\"senseCensus\":[";{const auto sc=NpcSenseCensusRead();bool first=true;
        for(unsigned k=1;k<10;++k){const auto& r=sc.kinds[k];if(!r.visits&&!r.route[0]&&!r.route[1]&&!r.route[2]&&!r.route[7])continue;
            char row[1024];_snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"kind\":%u,\"visits\":%u,\"visualPresent\":%u,\"visualMax\":%u,\"route\":[%u,%u,%u,%u,%u,%u,%u,%u],"
                "\"hidden\":%u,\"backstage\":%u,\"backstage2\":%u,\"visualLimited\":%u,\"allLimited\":%u,\"timeLimited\":%u,\"limiterBits\":\"%04X\",\"limiterUntil\":%.2f,\"clock\":%.2f,"
                "\"registered\":%u,\"lifeBlocked\":%u,\"stateBlocked\":%u,\"sensingSet\":%d,\"viewcone\":%d,\"viewcones\":%u,\"viewRange\":%.2f,\"recordVisible\":%u,\"senses\":[",
                first?"":",",k,r.visits,r.visualPresent,r.visualMax,r.route[0],r.route[1],r.route[2],r.route[3],r.route[4],r.route[5],r.route[6],r.route[7],
                r.hidden,r.backstage,r.backstage2,r.visualLimited,r.allLimited,r.timeLimited,r.limiterBits,r.limiterUntil,r.clock,
                r.registered,r.lifeBlocked,r.stateBlocked,int(r.sensingSet),int(r.viewcone),r.viewcones,r.viewRange,r.recordVisible);
            census+=row;first=false;
            for(unsigned s=0;s<8;++s){const auto& u=r.senses[s];
                _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"calls\":%u,\"ok\":%u,\"modes\":[%u,%u,%u,%u,%u,%u],\"maxStrength\":%.3f,\"maxValue\":%.3f,\"maxLevel\":%d}",
                    s?",":"",u.calls,u.ok,u.modes[0],u.modes[1],u.modes[2],u.modes[3],u.modes[4],u.modes[5],u.maxStrength,u.maxValue,u.maxLevel);
                census+=row;}
            census+="]}";}}
    census+="]";
    // The alertness lever (npc-alert:<id>:<level>; npc_target.h NpcAlertQueue).
    std::string alertLever;{const auto a=NpcAlertRead();char row[256];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"\"alertLever\":{\"active\":%s,\"state\":\"%s\",\"count\":%u,\"applied\":%u,\"remainingMs\":%u,\"rows\":[",
            a.active?"true":"false",a.state,a.count,a.applied,a.remainingMs);alertLever=row;
        for(uint32_t i=0;i<a.count&&i<8;++i){const auto& r=a.rows[i];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"id\":%u,\"kind\":%u,\"level\":%u,\"before\":%u,\"after\":%u,\"applied\":%s}",
                i?",":"",r.id,r.kind,r.level,r.before,r.after,r.applied?"true":"false");alertLever+=row;}
        alertLever+="]}";}
    // The last native alertness transitions (alert_trace.cpp, twin only): caller 3233E9 is the
    // suspicious-item reaction (a camera alarm), 321225 ActionMakeAggressive, 320307 the squad.
    std::string alertTrace="\"alertTrace\":[";{AlertTraceRow rows[32];const auto n=AlertTraceRead(rows,32);const auto now=GetTickCount();
        for(unsigned i=0;i<n;++i){char row[128];_snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"actor\":%u,\"before\":%u,\"after\":%u,\"caller\":\"%06X\",\"ageMs\":%u}",
            i?",":"",rows[i].actor,rows[i].before,rows[i].after,rows[i].caller,unsigned(now-rows[i].tick));alertTrace+=row;}}
    alertTrace+="]";
    return "{"+body("local",local,localValid,localRoot)+","+body("remote",remote,remoteValid,remoteRoot)+","+census+","+alertTrace+","+
        lane("localLane",NativePlayerHealthRead(false))+","+lane("remoteLane",NativePlayerHealthRead(true))+","+provoke+","+hostile+","+alertLever+","+decision+",\"fairGrab\":"+FairGrabJson()+",\"attackPacing\":"+NpcAttackPacingJson()+",\"joes\":["+joes+"],\"aliens\":["+aliens+"],\"humans\":["+humans+"],\"registry\":["+registry+"]}";
}
bool ReadRequest(const std::string& path,std::string& output) {
    const HANDLE f=CreateFileA(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    char data[512];DWORD count=0;
    const bool ok=GetFileSize(f,nullptr)<sizeof(data) && ReadFile(f,data,sizeof(data),&count,nullptr);
    CloseHandle(f);
    if(ok)output.assign(data,count);
    return ok;
}
void Publish(const std::string& path,const char* text) {
    const std::string temporary=path+".tmp";
    const HANDLE f=CreateFileA(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return;
    DWORD written=0;const auto size=static_cast<DWORD>(strlen(text));
    const bool ok=WriteFile(f,text,size,&written,nullptr)&&written==size;
    CloseHandle(f);
    if(ok)MoveFileExA(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
}
}

bool AgentControlHealthHoldActive(){const auto until=healthUntil.load();return until&&GetTickCount64()<until;}

void AgentControlPoll() {
    static volatile LONG busy=0;
    if(InterlockedCompareExchange(&busy,1,0))return;
    struct Unlock { volatile LONG* flag;~Unlock(){InterlockedExchange(flag,0);} } unlock{&busy};
    static std::string directory,session,lastId,lastCommand,lastResult="none";
    static uint64_t next=0;
    static uint32_t healthGeneration=0;
    static Health held{};
    const uint64_t now=GetTickCount64();
    if(now<next)return;next=now+100;
    // The mailbox (request.txt commands, status.json) is a developer and twin
    // testbed interface: [debug] agent=1 or AIMP_TWIN (Config::agentFiles).
    // A player build keeps every install/poll below and skips only the file
    // I/O and the ~30-60 KB status document built for it.
    const bool mailbox=Config::Get().agentFiles;
    if(mailbox&&directory.empty()) {
        directory=ModuleDir()+"\\aimp-agent";CreateDirectoryA(directory.c_str(),nullptr);
        LARGE_INTEGER counter{};QueryPerformanceCounter(&counter);
        session=std::to_string(GetCurrentProcessId())+"-"+std::to_string(counter.QuadPart);
        AIMP_INFO("agent: local command mailbox %s; session=%s",directory.c_str(),session.c_str());
    }
    NpcLiveInstall();
    NpcTargetInstall();
    AlertTraceInstall();   // twin testbed only
    SuspiciousItemsInstall();   // twin testbed only
    NpcLivePoll();
    PlayerTeleportInstall();
    NpcReplicaGateSetDecisionHooks(NpcIdleRead().available && NpcDuelRead().available);
    NpcReplicaGateInstall();
    if(PlayerTeleportAvailable())NpcReplicaNativeInstall();
    // The installers above queue into the Present tick's batch (core/hooks.h).
    // Levers below call native code through those sites: make them live first.
    // One freeze in the frame that installs them, none afterwards.
    HookActivationFlush();
    PlayerTeleportPoll();
    DWORD f10Owner=0;GetWindowThreadProcessId(GetForegroundWindow(),&f10Owner);
    // In normal play F10 only cancels an automatic restart that is counting down; it never ends a running session.
    if(f10Owner==GetCurrentProcessId()&&(GetAsyncKeyState(VK_F10)&0x8000)&&(Config::Get().debugHotkeys||relaunch::Pending())){MultiplayerReplayStop();PlayerTeleportCancel();NpcPositionChannelEnable(false);PlayerChannelReset();LoadChannelStop();DoorChannelReset();Config::Get().multiplayerAlpha=false;}
    GamepadDemoPoll();
    DoorTracePoll();
    auto spawn=CharacterSpawnGetSnapshot();
    if(TestLeasePoll(spawn.generation)){CloneSightClear();ClonePoseClear();}
    Health health{};ReadHealth(health,spawn.playerId);
    if(healthUntil && (now>=healthUntil || spawn.generation!=healthGeneration || !ReadHealth(held,spawn.playerId,true))) {
        healthUntil=0;held={};AIMP_INFO("agent: health hold expired or actor changed/dead; stopped");
    }
    if(!mailbox){
        // The status document's only stateful read: it expires a timed-out or
        // stale-level door open attempt. Keep that cadence without the mailbox.
        DoorOpenRead(spawn.generation);
        return;
    }
    const std::string requestPath=directory+"\\request.txt";
    const std::string processingPath=directory+"\\processing.txt";
    // A request another process holds open for a moment (a virus scanner on the renamed file) is read again on the
    // next polls, not dropped: a dropped one only shows as its caller's timeout.
    static unsigned unread=0;
    if(unread||MoveFileExA(requestPath.c_str(),processingPath.c_str(),MOVEFILE_REPLACE_EXISTING)) {
        std::string text;agent_control::Request request{};
        const bool read=ReadRequest(processingPath,text);
        if(!read&&++unread<=20){if(unread==1)AIMP_WARN("agent: request file not readable (error %lu); retrying",GetLastError());return;}
        unread=0;
        const bool parsed=read&&agent_control::Parse(text,request);
        if(!parsed)AIMP_WARN("agent: request dropped (%s, %u bytes)",read?"unparseable":"unreadable",unsigned(text.size()));
        DeleteFileA(processingPath.c_str());
        if(parsed && request.id!=lastId) {
            lastId=request.id;lastCommand=request.command;lastResult="refused";
            const auto coordinated=MultiplayerReplayRead();
            if(!agent_control::Valid(request,session,spawn.generation,now))lastResult="stale_session_level_or_deadline";
            // Twin testbed commands (scripted pad input, liveness) are dispatched
            // before every gameplay refusal below: they never touch game state.
            // Co-op pause by script (net/pause_channel.h): this player opens (1) or resumes (0) its own
            // pause menu, as its player would. Twin testbed only, like every twin- command.
            else if(request.command.rfind("twin-hub:",0)==0)lastResult=RunningScreensTwinCommand(request.command);
            else if(request.command=="twin-pause:1"||request.command=="twin-pause:0")
                lastResult=twin::Active()?PauseChannelScript(request.command.back()=='1'):"twin_inactive";
            // twin-draw-checks:<0|1|2>: the check of drawn replicas (npc_pose_native.h), switched at one spot to measure it. Scenario frame_cost_*.
            else if(request.command.rfind("twin-draw-checks:",0)==0){
                if(!twin::Active())lastResult="twin_inactive";
                else{NpcPoseSetDrawChecks(atoi(request.command.c_str()+17));lastResult="draw_checks_set";}}
            // twin-item-look:<0|1>: the partner's items drawn like the own hands, as until 0.10.31, or like things of the world (copy_item_look.h).
            else if(request.command.rfind("twin-item-look:",0)==0){
                if(!twin::Active())lastResult="twin_inactive";
                else{CopyItemLookTwin(request.command.back()!='0');lastResult="item_look_set";}}
            else if(request.command=="twin-npc-fail"){
                if(twin::Active())NpcPositionChannelFail("twin_npc_failure_restart_required");
                lastResult=!twin::Active()?"twin_inactive":NpcPositionChannelRead().failed?"npc_channel_failed":"npc_channel_not_running";}
            // This player loads a save (0/1: the current/previous checkpoint), as its menu does (39AED0): game/own_load.h.
            // twin-load:last: the menus' own request (3A8F60), which mostly restores the save image in memory.
            else if(request.command=="twin-load:last")lastResult=twin::Active()?CheckpointLoadCurrent():"twin_inactive";
            else if(request.command=="twin-load:0"||request.command=="twin-load:1")
                lastResult=twin::Active()?CheckpointLoadSlot(request.command.back()=='1'?1:0):"twin_inactive";
            // Cutscene movies (game/movie_relay.h): twin-movie:start triggers the level's movie chain at its head,
            // twin-movie:skip presses this player's skip.
            else if(request.command.rfind("twin-movie:",0)==0)
                lastResult=twin::Active()?MovieRelayScript(request.command.c_str()+11):"twin_inactive";
            else if(const char* twinResult=twin::Command(request.command))lastResult=twinResult;
            else if(AuthoredAlienBusy()&&!(coordinated.recording&&coordinated.alienSpawnObserved&&agent_control::RecordedWorldCommand(request.command))&&request.command.rfind("load-",0)!=0&&request.command!="authored-alien-stop"&&
                    request.command!="npc-sync-off"&&request.command!="door-sync-off"&&request.command!="door-cancel"&&request.command!="door-replay-stop"&&request.command!="multiplayer-stop"&&request.command!="multiplayer-record-stop"&&request.command!="multiplayer-replay-stop"&&request.command!="player-replay-stop"&&request.command!="player-record-stop")lastResult="authored_alien_attempt_busy";
            else if((coordinated.pending||coordinated.recording||coordinated.preparing||coordinated.replaying||coordinated.cleaning||coordinated.sourceAdmission||coordinated.reloading||coordinated.loadReady||NpcPositionReplayBootstrapActive())&&
                    !agent_control::CoordinatedCommandAllowed(request.command,coordinated.recording,coordinated.loadReady))lastResult="coordinated_multiplayer_trial_busy";
            else if(request.command=="multiplayer-record-start")lastResult=MultiplayerRecordStart();
            else if(request.command=="multiplayer-record-alien-start")lastResult=MultiplayerRecordStart(true);
            else if(request.command=="multiplayer-record-stop")lastResult=MultiplayerRecordStop();
            else if(request.command=="npc-source-despawn-front-desk")lastResult=coordinated.recording?NpcPositionExerciseSourceDespawn():"requires_coordinated_source_recording";
            else if(request.command=="multiplayer-replay-start"||request.command=="multiplayer-replay-faults")lastResult=MultiplayerReplayStart(request.command=="multiplayer-replay-faults");
            else if(request.command=="multiplayer-replay-load")lastResult=MultiplayerReplayLoadCheckpoint();
            else if(request.command=="multiplayer-replay-load-room")lastResult=MultiplayerReplayLoadCheckpoint(true);
            else if(request.command=="multiplayer-replay-stop")lastResult=MultiplayerReplayStop();
            else if(request.command=="test-begin") {
                if(spawn.generation && health.valid && !spawn.poisoned){TestLeaseBegin(spawn.generation);lastResult="armed";}
                else lastResult="requires_loaded_living_player";
            }
            else if(request.command=="npc-sync-on")lastResult=NpcPositionChannelEnable(true);
            else if(request.command=="multiplayer-stop"){MultiplayerReplayStop();NpcPositionChannelEnable(false);PlayerChannelReset();LoadChannelStop();DoorChannelReset();Config::Get().multiplayerAlpha=false;lastResult="stopped_restart_required_if_context_consumed";}
            else if(request.command=="multiplayer-start"){
                if(Config::Get().mode=="off"&&!Config::Get().lobbyEnabled)lastResult="configure_network_and_restart_required";
                else {Config::Get().multiplayerAlpha=true;lastResult=LoadChannelRead().enabled?LoadChannelStart():LoadChannelEnable(true);}
            }
            // Twin scenarios `death`, `attack_after_heal`: kill-player:<local|remote>,
            // copy-health:<N> (host only; core/relaunch.h).
            else if(const char* relaunchResult=relaunch::Command(request.command))lastResult=relaunchResult;
            else if(request.command=="load-replay-stop")lastResult=LoadChannelReplayStop();
            else if(request.command=="load-replay-start"){
                if(Session::Get().NetworkEnabled())lastResult="requires_offline_session";
                else if(healthUntil||TestLeaseActive()||DoorChannelRead().replayActive||NpcReplicaNativeRead().bound||spawn.requestedId||FullPlayerRemoteGetSnapshot().constructionAttempted)lastResult="active_trial_or_consumed_context_requires_cleanup";
                else lastResult=LoadChannelReplayStart();
            }
            else if(request.command=="player-record-start")lastResult=PlayerChannelRecordStart();
            else if(request.command=="player-record-stop")lastResult=PlayerChannelRecordStop();
            else if(request.command=="door-replay-stop")lastResult=DoorChannelReplayStop();
            else if(request.command=="door-replay-start"){
                const auto teleport=PlayerTeleportRead();
                if(Session::Get().NetworkEnabled())lastResult="requires_offline_session";
                else if(NpcReplicaNativeRead().bound||NpcDuelRead().active||NpcIdleRead().active||NpcTargetRead().active||NpcLiveRead().active||CloneWalkBusy()||GamepadDemoBusy()||ClonePoseActive()||CloneSightActive()||spawn.requestedId||FullPlayerRemoteGetSnapshot().active||LoadChannelRead().enabled||teleport.state==PlayerTeleportState::Queued||teleport.state==PlayerTeleportState::Verifying)lastResult="active_trial_requires_cleanup";
                else lastResult=DoorChannelReplayStart();
            }
            else if(request.command=="player-replay-stop")lastResult=PlayerChannelReplayStop();
            else if(request.command=="player-replay-start"||request.command=="player-replay-faults"||request.command=="player-replay-perception"){
                if(Session::Get().NetworkEnabled())lastResult="requires_offline_session";
                else if(DoorChannelRead().replayActive||NpcReplicaNativeRead().bound||NpcDuelRead().active||NpcIdleRead().active||NpcTargetRead().active||NpcLiveRead().active||CloneWalkBusy()||GamepadDemoBusy()||ClonePoseActive()||CloneSightActive()||LoadChannelRead().enabled)lastResult="active_trial_requires_cleanup";
                else lastResult=request.command=="player-replay-perception"?PlayerChannelPerceptionReplayStart():PlayerChannelReplayStart(request.command=="player-replay-faults");
            }
            else if(request.command=="npc-sync-off")lastResult=NpcPositionChannelEnable(false);
            else if(request.command=="npc-replay-stop")lastResult=NpcPositionReplayStop();
            else if(request.command=="npc-record-stop")lastResult=NpcPositionRecordStop();
            else if(request.command=="authored-alien-stop")lastResult=AuthoredAlienCancelObservation()?"observation_stopped_checkpoint_recovery_required":"native_phase_busy";
            else if(request.command=="npc-record-start"||request.command=="npc-replay-start"||request.command=="npc-replay-faults"){
                if(Session::Get().NetworkEnabled()&&request.command!="npc-record-start")lastResult="requires_offline_session";
                else if(LoadChannelRead().enabled||DoorChannelRead().replayActive||NpcReplicaNativeRead().bound||NpcDuelRead().active||NpcIdleRead().active||NpcTargetRead().active||NpcLiveRead().active||CloneWalkBusy()||GamepadDemoBusy()||ClonePoseActive()||CloneSightActive()||spawn.requestedId||PlayerTeleportRead().state==PlayerTeleportState::Queued||PlayerTeleportRead().state==PlayerTeleportState::Verifying)lastResult="active_trial_requires_cleanup";
                else lastResult=request.command=="npc-record-start"?NpcPositionRecordStart():NpcPositionReplayStart(request.command=="npc-replay-faults");
            }
            else if(request.command=="npc-provoke-off"){NpcProvokeCancel();NpcAlienProvokeCancel();NpcHumanHostileCancel();lastResult="stopped";}
            else if(request.command=="human-hostile-off"){NpcHumanHostileCancel();lastResult="cancel_queued";}
            else if(request.command.rfind("npc-alert:",0)==0){
                // Host only, twin scenarios joe_notice_client / human_notice_client
                // (npc_target.h NpcAlertQueue): npc-alert:<id>:<level>, the authored
                // NPC_SetAlertness on one NPC; no target, relation or player.
                unsigned id=0,level=0;
                if(!twin::Active())lastResult="twin_only";
                else if(Config::Get().mode!="host"||NpcReplicaNativeRead().bound)lastResult="host_only";
                else if(std::sscanf(request.command.c_str()+10,"%u:%u",&id,&level)!=2)lastResult="invalid_alert";
                else lastResult=NpcAlertQueue(id,level,spawn.generation,30);
            }
            else if(request.command=="human-hostile-remote"||request.command.rfind("human-hostile-remote:",0)==0){
                // Host only, twin scenarios human_shoots_client / human_fire_presentation
                // (npc_target.h NpcHumanHostileQueue): a simulated human, optionally
                // the one of script pair LEAF:PARENT, turns hostile to the client's copy.
                FullPlayerNativeContext c;const auto remote=FullPlayerRemoteGetSnapshot();
                unsigned leaf=0,parent=0;
                const bool parsed=request.command.size()==20||std::sscanf(request.command.c_str()+21,"%8x:%8x",&leaf,&parent)==2;
                if(!twin::Active())lastResult="twin_only";
                else if(Config::Get().mode!="host"||NpcReplicaNativeRead().bound)lastResult="host_only";
                else if(!parsed)lastResult="invalid_pair";
                else if(!FullPlayerCopyContext(c,false)||!remote.active||!remote.bound||!remote.verified||
                        c.generation!=spawn.generation||remote.actorId!=c.id)lastResult="no_native_remote_player";
                else lastResult=NpcHumanHostileQueue(c.body,c.id,spawn.generation,300,leaf,parent);
            }
            else if(request.command.rfind("hide-search-arm:",0)==0){
                // Host only, twin scenarios alien_hide_qte*: the next hunting Alien
                // within <m> of the hidden client's copy searches its cupboard and the
                // client's breath-hold QTE decides (player_hiding_kill_native.h).
                const float radius=static_cast<float>(std::atof(request.command.c_str()+16));
                if(!twin::Active())lastResult="twin_only";
                else if(Config::Get().mode!="host"||NpcReplicaNativeRead().bound)lastResult="host_only";
                else lastResult=PlayerHidingKillNativeSearchArm(radius);
            }
            else if(request.command=="alien-provoke-remote"||request.command=="alien-grab-remote"){
                // Host only, twin scenario alien_kill (npc_target.h): an Alien that
                // already selected the client's copy and stands within reach gets
                // SHOULD_ATTACK, the flag its own tree sets to enter ActionMeleeAttack,
                // or (grab) begins its native grab of the copy (npc_paired_native.h).
                FullPlayerNativeContext c;const auto remote=FullPlayerRemoteGetSnapshot();
                if(Config::Get().mode!="host"||NpcReplicaNativeRead().bound)lastResult="host_only";
                else if(!FullPlayerCopyContext(c,false)||!remote.active||!remote.bound||!remote.verified||
                        c.generation!=spawn.generation||remote.actorId!=c.id)lastResult="no_native_remote_player";
                else lastResult=NpcAlienProvokeQueue(c.body,c.id,spawn.generation,240,request.command=="alien-grab-remote");
            }
            else if(request.command=="npc-provoke-remote"||request.command=="npc-provoke-local"){
                // Host only: the client's NPCs are replicas and never decide.
                FullPlayerNativeContext c;const auto remote=FullPlayerRemoteGetSnapshot();
                if(NpcReplicaNativeRead().bound)lastResult="host_only";
                else if(request.command=="npc-provoke-local")
                    lastResult=health.valid&&!spawn.poisoned?NpcProvokeRemoteQueue(health.body,health.id,spawn.generation,60):"no_verified_living_player";
                else if(!FullPlayerCopyContext(c,false)||!remote.active||!remote.bound||!remote.verified||
                        c.generation!=spawn.generation||remote.actorId!=c.id)lastResult="no_native_remote_player";
                else lastResult=NpcProvokeRemoteQueue(c.body,c.id,spawn.generation,60);
            }
            else if(request.command.rfind("alien-spawn:",0)==0){
                // Host, twin scenarios second_alien_m06: the authored Alien of this parent, as its mission's own script would.
                const auto npc=NpcPositionChannelRead();const auto parent=uint32_t(std::strtoul(request.command.c_str()+12,nullptr,16));
                lastResult=Config::Get().mode!="host"||NpcReplicaNativeRead().bound?"host_only":!parent||!spawn.generation?"no_verified_living_player":
                    NpcLifecycleNativeRequestSpawn(npc.host?npc.host:1,0xB360341Cu,parent)?"alien_spawn_queued":"alien_spawn_refused";
            }
            else if(request.command=="alien-spawn"){
                // Twin scenario `alien`: the host fires the authored M07
                // Xenomorph's own CATHODE spawn flag (5389C0, what its script's
                // spawn_npc input reaches) through the generic host-driven spawn
                // (npc_lifecycle_native.cpp, guarded by the native on_spawn
                // predicate). Host only: a client's Alien is the host's replica,
                // created by the same path when the host streams it.
                const auto& alien=authored_alien::Candidate();const auto npc=NpcPositionChannelRead();
                if(Config::Get().mode!="host"||NpcReplicaNativeRead().bound)lastResult="host_only";
                else if(!health.valid||spawn.poisoned||!spawn.generation)lastResult="no_verified_living_player";
                else lastResult=NpcLifecycleNativeRequestSpawn(npc.host?npc.host:1,alien.leaf,alien.parent)?"alien_spawn_queued":"alien_spawn_refused";
            }
            else if(NpcReplicaNativeRead().bound)lastResult="release_npc_replica_before_manual_trial";
            else if(request.command=="gamepad-off") {GamepadDemoStop();lastResult="stopped";}
            else if(request.command=="npc-test-end") {NpcTargetCancel();NpcLiveStop();lastResult="stopped";}
            else if(request.command=="npc-idle-off") {NpcIdleStop();lastResult="stopped";}
            else if(request.command=="npc-target-off") {NpcTargetCancel();lastResult="cancel_queued";}
            else if(request.command=="npc-duel-off") {NpcDuelCancel();lastResult="cancel_queued";}
            else if(request.command=="npc-duel-calm")lastResult=NpcDuelCalm();
            else if(request.command=="npc-duel-attack")lastResult=NpcDuelAttack();
            else if(request.command.rfind("npc-duel:",0)==0){
                const auto observed=NpcLiveRead();uint32_t victim=0;
                if(!agent_control::NpcTargetId("npc-test-id:"+request.command.substr(9),victim))lastResult="invalid_victim_id";
                else if(!health.valid||spawn.poisoned||!observed.active||observed.generation!=spawn.generation)lastResult="requires_current_npc_observer";
                else if(NpcIdleRead().active||CloneWalkBusy()||GamepadDemoBusy()||ClonePoseActive()||CloneSightActive()||PlayerTeleportRead().state==PlayerTeleportState::Queued||PlayerTeleportRead().state==PlayerTeleportState::Verifying)lastResult="active_trial_requires_cleanup";
                else lastResult=NpcDuelQueue(observed.body,observed.id,victim,health.body,spawn.generation);
            }
            else if(NpcDuelRead().active)lastResult="release_npc_duel_first";
            else if(request.command.rfind("npc-target:",0)==0||request.command.rfind("npc-target-hostile:",0)==0||request.command.rfind("npc-target-attack:",0)==0) {
                const auto observed=NpcLiveRead();uint32_t victim=0;
                const bool attack=request.command.rfind("npc-target-attack:",0)==0;
                const bool hostile=attack||request.command.rfind("npc-target-hostile:",0)==0;
                if(!agent_control::NpcTargetId("npc-test-id:"+request.command.substr(attack?18:hostile?19:11),victim))lastResult="invalid_victim_id";
                else if(!health.valid||spawn.poisoned||!observed.active||observed.generation!=spawn.generation)lastResult="requires_current_npc_observer";
                else if(NpcIdleRead().active||CloneWalkBusy()||GamepadDemoBusy()||ClonePoseActive()||CloneSightActive())lastResult="active_trial_requires_cleanup";
                else lastResult=NpcTargetQueue(observed.body,observed.id,victim,spawn.generation,hostile,attack);
            }
            else if(NpcTargetRead().active && request.command!="npc-target-off")lastResult="release_npc_target_first";
            else if(request.command=="npc-step-off") {NpcStepCancel();lastResult="cancel_queued";}
            else if(request.command=="npc-drive-begin" || request.command.rfind("npc-drive:",0)==0) {
                const auto observed=NpcLiveRead();int yaw=0,distance=0;
                if(!health.valid || spawn.poisoned || !observed.active || observed.generation!=spawn.generation)lastResult="requires_current_npc_observer";
                else if(GamepadDemoBusy() || ClonePoseActive() || CloneSightActive())lastResult="active_trial_requires_cleanup";
                else if(request.command=="npc-drive-begin")lastResult=NpcDriveBegin(observed.id,observed.body,observed.generation);
                else if(!agent_control::NpcStepArguments("npc-step:"+request.command.substr(10)+":800",yaw,distance))lastResult="invalid_drive_heading";
                else lastResult=NpcDriveUpdate(observed.id,observed.body,observed.generation,yaw/1000.0f)?"updated":"drive_expired_or_not_owned";
            }
            else if(request.command=="npc-step-observed" || request.command.rfind("npc-step:",0)==0) {
                const auto observed=NpcLiveRead();
                int yaw=0,distance=800;const bool directed=request.command!="npc-step-observed";
                if(directed && !agent_control::NpcStepArguments(request.command,yaw,distance))lastResult="invalid_step_arguments";
                else if(!health.valid || spawn.poisoned || !observed.active || observed.generation!=spawn.generation)lastResult="requires_current_npc_observer";
                else if(GamepadDemoBusy() || ClonePoseActive() || CloneSightActive())lastResult="active_trial_requires_cleanup";
                else lastResult=NpcStepQueue(observed.id,observed.body,observed.generation,directed,yaw/1000.0f,distance/1000.0f);
            }
            else if(request.command=="npc-idle-observed") {
                const auto observed=NpcLiveRead();
                if(!health.valid || spawn.poisoned || !observed.active || observed.generation!=spawn.generation)lastResult="requires_current_npc_observer";
                else if(CloneWalkBusy() || ClonePoseActive() || CloneSightActive())lastResult="active_trial_requires_cleanup";
                else lastResult=NpcIdleBegin(observed.body,observed.id,observed.generation);
            }
            else if(request.command.rfind("npc-test-id:",0)==0) {
                uint32_t id=0;uintptr_t target=0;unsigned matches=0;
                const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
                if(!agent_control::NpcTargetId(request.command,id))lastResult="invalid_actor_id";
                else if(!health.valid || !spawn.generation || spawn.poisoned)lastResult="requires_loaded_living_player";
                else {
                    for(unsigned i=0;i<18;++i){uintptr_t body=0,vt=0,bodyId=0,profile=0,kind=0,hp=0;
                        if(HealthWord(base+0x1307A48+i*0xB0,&body) && body && body!=health.body &&
                           HealthWord(body,&vt) && vt==base+0xEF5D80 && HealthWord(body+0x50,&bodyId) && bodyId==id &&
                           HealthWord(body+0x64,&profile) && profile && HealthWord(profile+4,&kind) && kind==2 &&
                           HealthWord(body+0x33C,&hp) && (hp&0xffff)){target=body;++matches;}
                    }
                    lastResult=matches==1?NpcLiveBegin(target,id,spawn.generation):"actor_id_absent_or_ambiguous";
                }
            }
            else if(request.command=="npc-idle-nearest") {
                JoeTarget target;
                const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
                if(!health.valid || !spawn.generation || spawn.poisoned)lastResult="requires_loaded_living_player";
                else if(CloneWalkBusy() || ClonePoseActive() || CloneSightActive())lastResult="active_trial_requires_cleanup";
                else if(!FindNearestJoe(base,health.body,HealthWord,target))lastResult="no_loaded_living_joe";
                else lastResult=NpcIdleBegin(target.body,target.id,spawn.generation);
            }
            else if(request.command=="teleport-cancel") {PlayerTeleportCancel();lastResult="stopped";}
            else if(NpcIdleRead().active && (request.command=="teleport-nearest-joe" ||
                request.command=="walk-step" || request.command=="sight-on" ||
                request.command=="despawn" || request.command.rfind("pose-",0)==0))lastResult="release_npc_idle_first";
            else if(request.command=="teleport-nearest-joe" || request.command=="teleport-observed" || request.command=="teleport-self") {
                JoeTarget target;
                const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
                if(!health.valid || !spawn.generation || spawn.poisoned)lastResult="requires_loaded_living_player";
                else if(NpcIdleRead().active||CloneWalkBusy()||GamepadDemoBusy()||ClonePoseActive()||CloneSightActive())lastResult="active_trial_requires_cleanup";
                else {
                    const auto observed=NpcLiveRead();
                    if(request.command=="teleport-observed") {
                        if(observed.active&&observed.generation==spawn.generation){target.body=observed.body;target.id=observed.id;}
                    } else FindNearestJoe(base,health.body,HealthWord,target);
                    lastResult=target.body? (PlayerTeleportQueue(health.body,health.id,target.body,target.id,spawn.generation,request.command=="teleport-self")?"queued":"teleport_guard_refused"):"no_matching_joe";
                }
            }
            else if(request.command=="npc-test-begin") {
                JoeTarget target;
                const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
                if(!health.valid || !spawn.generation || spawn.poisoned)lastResult="requires_loaded_living_player";
                else if(!FindNearestJoe(base,health.body,HealthWord,target))lastResult="no_loaded_living_joe";
                else lastResult=NpcLiveBegin(target.body,target.id,spawn.generation);
            }
            else if(request.command=="gamepad-on")lastResult=(CloneWalkBusy() || ClonePoseActive() || CloneSightActive())?"active_trial_requires_cleanup":GamepadDemoStart(spawn);
            else if(GamepadDemoBusy() && (request.command=="despawn" || request.command.rfind("load-",0)==0 || request.command=="walk-step" || request.command=="sight-on" || request.command.rfind("pose-",0)==0))lastResult="release_gamepad_first";
            else if(request.command=="door-sync-on")lastResult=health.valid?DoorChannelEnable(true):"no_verified_living_player";
            else if(request.command=="door-sync-off")lastResult=DoorChannelEnable(false);
            else if(request.command.rfind("pickup-collect:",0)==0){
                entity_path::Path path;const auto world=WorldChannelReplayRead();const auto source=PlayerChannelReplayRead();
                if(!agent_control::PickupSourcePath(request.command,path))lastResult="pickup_path_not_in_catalog";
                else if(!coordinated.recording||coordinated.failed||!world.recording||world.failed||
                    !source.recording||source.failed||source.terminalRecorded||source.sourceStartMs!=world.sourceStartMs||
                    Session::Get().NetworkEnabled()||Config::Get().multiplayerAlpha||FullPlayerRemoteGetSnapshot().active)
                    lastResult="pickup_requires_coordinated_offline_source";
                else lastResult=PickupNativeQueueSource(path,spawn.generation,world.sourceStartMs);
            }
            else if(request.command=="door-cancel")lastResult=DoorChannelRead().enabled?"disable_door_sync_for_local_trial":(DoorCancelPending()?"cancelled":"native_door_busy");
            else if(request.command.rfind("door-",0)==0 && request.command!="door-trace-end" && DoorChannelRead().enabled &&
                    (!DoorChannelAllowsLocalControl() || request.command=="door-trace-begin" || request.command=="door-echo-begin"))
                lastResult="disable_door_sync_for_local_trial";
            else if(request.command=="door-trace-begin")lastResult=DoorTraceBegin()?"armed":"unavailable_or_active";
            else if(request.command=="door-echo-begin")lastResult=DoorTraceBegin(true)?"armed":"unavailable_or_active";
            else if(request.command=="door-trace-end")lastResult=DoorTraceEnd()?"saved":"trace_write_failed";
            else if(request.command=="door-open-nearest")lastResult=health.valid?DoorOpenNearest(spawn.generation,health.body):"no_verified_living_player";
            else if(request.command=="door-close-nearest")lastResult=health.valid?DoorOpenNearest(spawn.generation,health.body,true):"no_verified_living_player";
            else if(request.command=="door-open-checkpoint" || request.command=="door-close-checkpoint"){
                entity_path::Path path;path.count=6;
                path.ids={0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xEFB85693,0xB4A90731,0x11C160BD};
                lastResult=health.valid?DoorRequestPath(spawn.generation,health.body,path,request.command=="door-close-checkpoint"):"no_verified_living_player";
            }
            else if(request.command.rfind("ownership-",0)==0){const char* reply=FullPlayerOwnershipCommand(request.command);lastResult=reply?reply:"unknown_ownership_command";}
            else if(request.command=="player-copy-equipment")lastResult=FullPlayerEquipmentRequest();
            else if(request.command=="player-copy-loopback-on" || request.command=="player-copy-loopback-off")
                lastResult=FullPlayerCopyLoopback(request.command=="player-copy-loopback-on");
            else if(request.command=="test-end") {PlayerChannelReplayStop();FullPlayerCopyLoopback(false);CloneSightClear();ClonePoseClear();TestLeaseEnd();lastResult="stopped";}
            else if(request.command=="load-current" || request.command=="load-checkpoint-00" || request.command=="load-checkpoint-01") {
                if(Config::Get().multiplayerAlpha||LoadChannelRead().enabled)lastResult="coordinated_multiplayer_load_required";
                else if(FullPlayerRetirementRead().consumedSerial)lastResult="retained_player_catalog_requires_multiplayer_replay_load";
                else if(spawn.requestedId || CloneWalkBusy() || ClonePoseActive() || CloneSightActive() || healthUntil || !DoorCancelPending() || !AuthoredAlienCancelObservation())
                    lastResult="active_trial_requires_cleanup";
                else {NpcIdleStop();PlayerTeleportCancel();NpcLiveStop();DoorChannelReset();TestLeaseEnd();lastResult=request.command=="load-current"?CheckpointLoadCurrent():
                    CheckpointLoadSlot(request.command=="load-checkpoint-01"?1:0);}
            }
            else if(request.command=="health-off") {healthUntil=0;held={};lastResult="stopped";}
            else if(request.command=="heal" || request.command=="health-hold") {
                held=health;
                if(health.valid && ReadHealth(held,spawn.playerId,true)) {
                    healthGeneration=spawn.generation;healthUntil=request.command=="health-hold"?now+30000:0;
                    lastResult="health_written_and_read_back";
                } else lastResult="no_verified_living_player";
            } else if(request.command=="teleport")lastResult="unavailable_native_teleport_not_verified";
            else if(request.command=="authored-alien-spawn")lastResult=health.valid?AuthoredAlienRequest(spawn.generation,health.body):"no_verified_living_player";
            else if(request.command=="spawn-joe" || request.command=="spawn-alien" || request.command=="spawn-fullbody" || request.command=="spawn-taylor" || request.command=="spawn-ellen" || request.command=="spawn-player-copy" || request.command=="spawn-player-taylor" || request.command=="spawn-player-ricardo") {
                if(spawn.requestedId)lastResult="clone_already_outstanding";
                else {
                    // spawn-player-copy follows [spawn] remote_appearance; the
                    // named variants force that appearance. All keep the player
                    // anim set and refuse (no fallback) when it is unavailable.
                    if(request.command=="spawn-player-copy")CharacterSpawnFullPlayerCopyConfigured();
                    else if(request.command=="spawn-player-taylor")CharacterSpawnFullPlayerCopy(FullPlayerAppearance::Taylor);
                    else if(request.command=="spawn-player-ricardo")CharacterSpawnFullPlayerCopy(FullPlayerAppearance::Ricardo);
                    else if(request.command=="spawn-taylor")CharacterSpawnFullBody(FullBodyAppearance::Taylor);
                    else if(request.command=="spawn-ellen")CharacterSpawnFullBody(FullBodyAppearance::Ellen);
                    else if(request.command=="spawn-fullbody")CharacterSpawnRequest(true,true);
                    else CharacterSpawnRequest(false,false,request.command=="spawn-joe"?"ANDROID":"ALIEN");
                    auto after=CharacterSpawnGetSnapshot();
                    lastResult=after.requestedId?"request_accepted":"refused_check_aimp_log_and_templates";
                }
            } else if(request.command=="despawn") {
                CharacterSpawnDespawn();
                lastResult=CharacterSpawnGetSnapshot().requestedId?"pending_or_refused_check_aimp_log":"tracking_cleared";
            } else if(request.command=="walk-step") {
                if(CloneWalkBusy())lastResult="walk_already_busy";
                else {CharacterSpawnWalkToggle();lastResult=CloneWalkBusy()?"queued":"refused_check_aimp_log";}
            } else if(request.command=="walk-cancel") {CloneWalkCancel();lastResult="cancellation_queued";}
            else if(request.command=="pose-off") {CloneSightClear();ClonePoseClear();lastResult="stopped";}
            else if(request.command=="sight-off") {CloneSightClear();lastResult="stopped";}
            else if(request.command=="sight-on") {
                if(!CloneSightActive())CharacterSpawnSightToggle();
                lastResult=CloneSightActive()?"armed":"refused_check_aimp_log";
            } else if(request.command=="pose-local-on" || request.command=="pose-peer-on") {
                const bool local=request.command=="pose-local-on";
                if(ClonePoseActive() && ClonePoseLocalActive()!=local)lastResult="different_pose_source_active_use_pose_off";
                else {
                    if(!ClonePoseActive()) {if(local)CharacterSpawnPoseToggle();else CharacterSpawnPeerPoseToggle();}
                    lastResult=ClonePoseActive()?"armed":"refused_check_aimp_log";
                }
            }
            else lastResult="unknown_command";
            AIMP_INFO("agent: id=%s command=%s result=%s",lastId.c_str(),lastCommand.c_str(),lastResult.c_str());
        }
    }
    spawn=CharacterSpawnGetSnapshot();health={};ReadHealth(health,spawn.playerId);
    DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    const auto sight=CloneSightGetSnapshot();
    const auto checkpoint=CheckpointRead();
    const auto doorOpen=DoorOpenRead(spawn.generation);
    char doorPath[entity_path::Path::Capacity*9]={};size_t doorPathSize=0;
    for(unsigned i=0;i<doorOpen.path.count&&i<entity_path::Path::Capacity;++i)
        doorPathSize+=snprintf(doorPath+doorPathSize,sizeof(doorPath)-doorPathSize,"%s%08X",i?"/":"",doorOpen.path.ids[i]);
    const auto authoredAlien=AuthoredAlienJson();
    const auto doorSync=DoorChannelRead();
    const auto npcSync=NpcPositionChannelRead();
    const auto gamepad=GamepadDemoRead();
    const auto npc=NpcLiveRead();
    const auto npcIdle=NpcIdleRead();
    const auto npcStep=NpcStepRead();
    const auto target=NpcTargetRead();
    const auto duel=NpcDuelRead();char duelSides[2048]{};size_t used=0;
    for(unsigned i=0;i<2;++i){const auto& d=duel.sides[i];
        used+=snprintf(duelSides+used,sizeof(duelSides)-used,
            "%s{\"id\":%u,\"body\":\"%08X\",\"record\":\"%08X\",\"selectedId\":%u,\"pendingId\":%u,\"starts\":%u,\"releases\":%u,\"visits\":%u,\"originalAlert\":%u,\"currentAlert\":%u,\"alertCalls\":%u,\"alertRestores\":%u,\"playerRejected\":%u,\"pairAccepted\":%u,\"getRejected\":%u,\"attackRejected\":%u,\"attackChecked\":%u,\"finished\":%s,\"cleanupOk\":%s,\"aggressionReady\":%s,\"memoryResetCalls\":%u,\"calmAlertCalls\":%u}",
            i?",":"",d.id,d.body,d.record,d.selectedId,d.pendingId,d.starts,d.releases,d.visits,d.originalAlert,d.currentAlert,d.alertCalls,d.alertRestores,d.playerRejected,d.pairAccepted,d.getRejected,d.attackRejected,d.attackChecked,d.finished?"true":"false",d.cleanupOk?"true":"false",d.aggressionReady?"true":"false",d.memoryResetCalls,d.calmAlertCalls);
    }
    const auto teleport=PlayerTeleportRead();
    const char* teleportState="unavailable";
    switch(teleport.state){
        case PlayerTeleportState::Ready:teleportState="ready";break;
        case PlayerTeleportState::Queued:teleportState="queued";break;
        case PlayerTeleportState::Verifying:teleportState="verifying";break;
        case PlayerTeleportState::Verified:teleportState="verified";break;
        case PlayerTeleportState::Failed:teleportState="failed";break;
        default:break;
    }
    JoeTarget nearest;
    if(health.valid)FindNearestJoe(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),health.body,HealthWord,nearest);
    const std::string ownership=FullPlayerOwnershipJson();
    const auto playerSync=PlayerChannelJson();const auto multiplayerReplay=MultiplayerReplayJson();const auto load=LoadChannelRead();
    const auto pickupSource=PickupNativeSourceJson();
    const auto gameplayAdmission=Session::Get().GameplayAdmissionJson();
    const auto catalogLifetime=CatalogLifetimeDiagnostics(FullPlayerCatalogLifetimeRead());
    const auto transferImage=CheckpointTransferJson();
    const auto sessionGuards=SessionGuardsJson();
    const auto loot=LootSeedJson();
    const auto fresh=FreshCheckpointJson();const auto joinArrival=JoinArrivalJson();const auto rejoinInventory=RejoinInventoryJson();const auto friendSaves=FriendSavesJson();
    std::string sourceJson; // a twin checkpoint_file path: JSON-escaped backslashes
    for(const char* c=load.checkpointSource;*c;++c){if(*c=='\\'||*c=='"')sourceJson+='\\';sourceJson+=*c;}
    // A carried level transition (net/load_channel.cpp); native level names use backslashes.
    std::string transitionLevel;for(const char* c=load.transitionLevel;*c;++c)transitionLevel+=(*c=='\\'||*c=='"')?'/':*c;
    // The world's current mission number ([[12F0C88]+0x78]+0xC3C, the value GCIP pickups compare their
    // MissionNumber against:  4), as evidence that a client carried by image runs the
    // host's mission state. raw: its bits; valid: a readable, finite, non-negative float below 1000.
    uint32_t missionBits=0;bool missionRead=false;
    {const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uintptr_t world=0,state=0,value=0;
     missionRead=HealthWord(base+0x12F0C88,&world)&&world&&HealthWord(world+0x78,&state)&&state&&HealthWord(state+0xC3C,&value);
     missionBits=uint32_t(value);}
    float missionNumber=0.f;std::memcpy(&missionNumber,&missionBits,4);
    const bool missionValid=missionRead&&missionNumber==missionNumber&&missionNumber>=0.f&&missionNumber<1000.f;
    char transitionJson[1024];snprintf(transitionJson,sizeof(transitionJson),
        "{\"transitioning\":%s,\"cycle\":%s,\"state\":\"%s\",\"level\":\"%s\",\"target\":\"%s\",\"activeLevel\":\"%s\",\"count\":%u,"
        "\"fromSequence\":%u,\"fromGeneration\":%u,\"drainMs\":%u,\"switchMs\":%u,\"totalMs\":%u,\"announces\":%u,\"received\":%u,\"rejected\":%u,"
        "\"mode\":\"%s\",\"imageWait\":%s,\"together\":%s,\"imageCarries\":%u,\"mission\":{\"valid\":%s,\"number\":%.3f,\"raw\":\"%08X\"}}",
        load.transitioning?"true":"false",load.transitionCycle?"true":"false",load.transitionState,transitionLevel.c_str(),load.transitionTarget,
        active_level::Manifest().level,load.transitions,load.transitionFromSequence,load.transitionFromGeneration,load.transitionDrainMs,
        load.transitionSwitchMs,load.transitionTotalMs,load.transitionAnnounces,load.transitionReceived,load.transitionRejected,
        load.transitionMode,load.transitionImageWait?"true":"false",Config::Get().levelTogether?"true":"false",load.imageCarries,missionValid?"true":"false",
        missionValid?double(missionNumber):0.0,missionBits);
    static char loadJson[16384];snprintf(loadJson,sizeof(loadJson),"{\"enabled\":%s,\"gameplayReady\":%s,\"restartRequired\":%s,\"state\":\"%s\",\"host\":\"%llu\",\"peer\":\"%llu\",\"generation\":%u,\"sent\":%u,\"received\":%u,\"rejected\":%u,\"lootSeed\":%u,\"lootSeedArmed\":%s,\"lootSeedApplied\":%s,\"replayActive\":%s,\"replayState\":\"%s\",\"replayFromGeneration\":%u,\"replayLoadedGeneration\":%u,\"replayElapsedMs\":%u,\"replayInjected\":%u,\"replayNativeRequested\":%s,\"replayWorldReady\":%s,\"replayBarrierComplete\":%s,\"nativeLoadCount\":%u,\"catalogRetirementSerial\":%llu,\"catalogReserved\":%s,\"catalogCommitted\":%s,\"catalogReady\":%s,\"catalogLifetime\":%s,"
        "\"checkpointTransfer\":{\"role\":\"%s\",\"state\":\"%s\",\"bytes\":%u,\"chunks\":%u,\"chunksDone\":%u,\"duplicates\":%u,\"rejected\":%u,\"late\":%u,\"attempts\":%u,\"elapsedMs\":%u,\"verified\":%s,\"nativeServed\":%s,\"sha256\":\"%s\",\"localSha256\":\"%s\",\"fakeMismatch\":%d,\"image\":%s},"
        "\"checkpointSlot\":%u,\"slotReason\":\"%s\",\"checkpointSource\":\"%s\",\"sourceState\":\"%s\",\"sourceServed\":%s,\"sourceSavesBlocked\":%s,\"nativeSavesSeen\":%u,\"nativeLoadsSeen\":%u,\"saveActivity\":\"%s\",\"concluded\":%s,\"concludeReason\":\"%s\",\"sessionGuards\":%s,"
        "\"rejoin\":{\"hostStays\":%s,\"joinImage\":\"%s\",\"admissions\":%u,\"freshBuilds\":%u,\"freshFailures\":%u,\"freshGeneration\":%u,\"freshBuildMs\":%u,\"freshState\":\"%s\",\"suspended\":%s,\"suspensions\":%u,\"rearms\":%u,\"suspendedMs\":%u,\"suspendReason\":\"%s\",\"deathRejoin\":%s,\"rejoinInventory\":%s,\"inventory\":%s,\"friendSaves\":%s,\"spread\":%s,\"arrivalSpread\":%s,\"image\":%s,\"arrivalsSent\":%u,\"arrivalsReceived\":%u,\"arrival\":%s},\"sequence\":%u,\"transition\":%s}",
        load.enabled?"true":"false",load.gameplayReady?"true":"false",load.restartRequired?"true":"false",load.state,load.host,load.peer,load.generation,load.sent,load.received,load.rejected,
        load.lootSeed,load.lootSeedArmed?"true":"false",load.lootSeedApplied?"true":"false",
        load.replayActive?"true":"false",load.replayState,load.replayFromGeneration,load.replayLoadedGeneration,load.replayElapsedMs,load.replayInjected,
        load.replayNativeRequested?"true":"false",load.replayWorldReady?"true":"false",load.replayBarrierComplete?"true":"false",
        load.nativeLoadCount,load.catalogRetirementSerial,load.catalogReserved?"true":"false",load.catalogCommitted?"true":"false",load.catalogReady?"true":"false",catalogLifetime.c_str(),
        load.transferRole,load.transferState,load.transferBytes,load.transferChunks,load.transferChunksDone,load.transferDuplicates,load.transferRejected,load.transferLate,
        load.transferAttempts,load.transferElapsedMs,load.transferVerified?"true":"false",load.transferNativeServed?"true":"false",
        load.transferSha256,load.transferLocalSha256,Config::Get().debugFakeCheckpointMismatch,transferImage.c_str(),
        load.checkpointSlot,load.slotReason,sourceJson.c_str(),load.sourceState,load.sourceServed?"true":"false",load.sourceSavesBlocked?"true":"false",load.nativeSavesSeen,load.nativeLoadsSeen,load.saveActivity,
        load.concluded?"true":"false",load.concludeReason,sessionGuards.c_str(),
        load.hostStays?"true":"false",load.joinImage,load.admissions,load.freshBuilds,load.freshFailures,load.freshGeneration,load.freshBuildMs,load.freshState,
        load.suspended?"true":"false",load.suspensions,load.rearms,load.suspendedMs,load.suspendReason,Config::Get().deathRejoin?"true":"false",
        Config::Get().rejoinInventory?"true":"false",rejoinInventory.c_str(),friendSaves.c_str(),load.spread?"true":"false",Config::Get().arrivalSpread?"true":"false",fresh.c_str(),load.arrivalsSent,load.arrivalsReceived,joinArrival.c_str(),
        load.sequence,transitionJson);
    // Poll's interlocked owner serializes this buffer. Keep the expanded
    // connected diagnostics off the native worker stack and never publish
    // a truncated JSON document as a valid status snapshot.
    // Full authored pickup roster, retained receiver receipts and native
    // failure identities can exceed64KiB. Keep publication bounded and atomic.
    static char json[131072];
    // Every hook activation freezes the game (core/hooks.h): process totals.
    const auto hookFreezes=HookFreezeTotals();
    const int jsonLength=snprintf(json,sizeof(json),
        "{\"schema\":1,\"version\":\"%s\",\"pid\":%lu,\"session\":\"%s\",\"tickMs\":%llu,\"generation\":%u,"
        "\"hookFreezes\":{\"count\":%u,\"totalMs\":%u,\"maxMs\":%u,\"overOneSecond\":%u,\"batchFailures\":%u},"
        "\"cameraValid\":%s,\"foreground\":%s,\"templates\":\"%s\",\"spawnId\":%u,\"body\":\"%08X\",\"bodyVerified\":%s,\"poisoned\":%s,\"walkBusy\":%s,"
        "\"bodyProfileValid\":%s,\"bodyProfileKind\":%u,"
        "\"playerHealth\":{\"valid\":%s,\"id\":%u,\"current\":%u,\"maximum\":%u,\"holdRemainingMs\":%llu},"
        "\"checkpoint\":{\"valid\":%s,\"busy\":%s,\"catalogReady\":%s,\"pending\":%s,\"currentSlot\":%d,\"previousSlot\":%d,\"activity\":\"%s\",\"state\":%u,\"saveRequest\":%u},"
        "\"testLeaseActive\":%s,"
        "\"npcSync\":{\"enabled\":%s,\"scopeReady\":%s,\"state\":\"%s\",\"host\":\"%llu\",\"localActors\":%u,\"peers\":%u,\"boundPeers\":%u,\"sent\":%u,\"received\":%u,\"rejected\":%u,\"matched\":%u,\"drifting\":%u,\"stale\":%u,\"maxDistance\":%.4f,\"rmsDistance\":%.4f,\"correctionAvailable\":%s,\"corrected\":%u},"
        "\"doorSync\":{\"enabled\":%s,\"host\":\"%llu\",\"sent\":%u,\"received\":%u,\"applied\":%u,\"rejected\":%u,\"observed\":%u,\"pending\":%u,\"requestsCaptured\":%u,\"requestsSent\":%u,\"requestsReceived\":%u,\"requestsApplied\":%u,\"requestsDenied\":%u,\"requestRetries\":%u,\"retriesArmed\":%u,\"twinRefused\":%u,\"animatingReleased\":%u,\"openedByForce\":%u,\"requestsWaited\":%u,\"requestsByPosition\":%u,\"keptOpen\":%u,\"predicted\":%u,\"predictionsLost\":%u,\"lastReason\":\"%s\",\"requestPending\":%s,\"requestState\":\"%s\",\"replayActive\":%s,\"replayOppositeObserved\":%s,\"replayRestored\":%s,\"replayState\":\"%s\",\"replayGeneration\":%u,\"replayEntity\":%u,\"replayAllocation\":%u,\"replayOriginalFlags\":%u,\"replayCurrentFlags\":%u,\"replayElapsedMs\":%u},\"doorOpen\":{\"state\":\"%s\",\"entity\":\"%08X\",\"generation\":%u,\"allocation\":\"%08X\",\"path\":\"%s\",\"bindingValid\":%s,\"pending\":%s,\"applying\":%s,\"referencesIdle\":%s,\"referencesFailed\":%s,\"distance\":%.3f,\"before\":%u,\"after\":%u,\"current\":%u,\"result\":%u,\"visits\":%u,\"opened\":%s,\"closed\":%s,\"close\":%s},"
        "\"poseActive\":%s,\"poseLocal\":%s,\"sight\":{\"active\":%s,\"peer\":%s,\"applied\":%u,\"rejected\":%u,\"captured\":%u,\"captureRejected\":%u,\"sourceAgeMs\":%u},"
        "\"gamepadDemo\":{\"active\":%s,\"pending\":%s,\"state\":\"%s\",\"id\":%u,\"branches\":%u,\"actions\":%u,\"remainingMs\":%u,\"distance\":%.3f},"
        "\"npcTest\":{\"installed\":%s,\"active\":%s,\"state\":\"%s\",\"body\":\"%08X\",\"id\":%u,\"generation\":%u,\"remainingMs\":%u,\"schedulerCalls\":%llu,\"arg0\":%llu,\"arg1\":%llu,\"samples\":%llu,\"readFailures\":%llu,\"changes\":%llu,\"contexts\":[%u,%u,%u],\"queues\":[%u,%u],\"idleRequests\":%u,\"movementRequests\":%u,\"barriers\":%u},"
        "\"nearestJoe\":{\"body\":\"%08X\",\"id\":%u,\"distance\":%.3f,\"position\":[%.3f,%.3f,%.3f]},"
        "\"npcIdle\":{\"available\":%s,\"active\":%s,\"state\":\"%s\",\"body\":\"%08X\",\"id\":%u,\"generation\":%u,\"remainingMs\":%u,\"branchHits\":%u},"
        "\"npcStep\":{\"available\":%s,\"active\":%s,\"state\":\"%s\",\"body\":\"%08X\",\"id\":%u,\"generation\":%u,\"creates\":%u,\"submits\":%u,\"stops\":%u,\"releases\":%u,\"visits\":%u,\"requestState\":%u,\"horizontal\":%.4f,\"yaw\":%.4f,\"distance\":%.3f},"
        "\"npcTarget\":{\"available\":%s,\"active\":%s,\"state\":\"%s\",\"actorId\":%u,\"victimId\":%u,\"generation\":%u,\"actor\":\"%08X\",\"victim\":\"%08X\",\"forcedRecord\":\"%08X\",\"selectedId\":%u,\"starts\":%u,\"releases\":%u,\"visits\":%u,\"remainingMs\":%u,\"scopedHostility\":%s,\"candidateHits\":%u,\"enemyHits\":%u,\"attackTrial\":%s,\"originalAlert\":%u,\"currentAlert\":%u,\"alertCalls\":%u,\"alertRestores\":%u},"
        "\"npcDuel\":{\"available\":%s,\"active\":%s,\"attack\":%s,\"calmAvailable\":%s,\"calmRequested\":%s,\"state\":\"%s\",\"stopReason\":\"%s\",\"generation\":%u,\"remainingMs\":%u,\"stableMs\":%u,\"sides\":[%s]},"
        "\"capabilities\":{\"teleportNearestJoe\":%s,\"npcTargetSelection\":true,\"npcContinuousDrive\":true},"
        "\"teleport\":{\"state\":\"%s\",\"reason\":\"%s\",\"playerId\":%u,\"joeId\":%u,\"generation\":%u,\"calls\":%u,\"verificationTicks\":%u,\"elapsedMs\":%u,\"recoveryCalls\":%u,\"resetReturned\":%s,\"armedAtMs\":%llu,\"calledAtMs\":%llu,\"returnedAtMs\":%llu,\"target\":[%.3f,%.3f,%.3f],\"root\":[%.3f,%.3f,%.3f],\"physical\":[%.3f,%.3f,%.3f]},"
        "\"playerAppearance\":{\"configured\":\"%s\",\"requested\":\"%s\",\"applied\":\"%s\",\"reason\":\"%s\",\"fallback\":%s,\"refused\":%s,\"display\":\"%08X\",\"skeleton\":\"%08X\",\"animSet\":\"%08X\",\"autoArchive\":\"%s\",\"autoChoice\":\"%s\"},"
        "\"playerSync\":%s,\"multiplayerReplay\":%s,\"pickupSource\":%s,\"loot\":%s,\"loadSync\":%s,\"gameplayAdmission\":%s,\"ownership\":%s,\"authoredAlien\":%s,\"lastCommand\":{\"id\":\"%s\",\"command\":\"%s\",\"result\":\"%s\"}}\n",
        AIMP_VERSION_STRING,GetCurrentProcessId(),session.c_str(),now,spawn.generation,
        hookFreezes.count,hookFreezes.totalMs,hookFreezes.maxMs,hookFreezes.overOneSecond,HookActivationBatchFailures(),
        GameState::Get().CameraValid()?"true":"false",foreground==GetCurrentProcessId()?"true":"false",spawn.templates,
        spawn.requestedId,static_cast<unsigned>(spawn.body),spawn.verified?"true":"false",spawn.poisoned?"true":"false",CloneWalkBusy()?"true":"false",
        spawn.profileValid?"true":"false",spawn.profileKind,
        health.valid?"true":"false",health.id,health.current,health.maximum,healthUntil>now?healthUntil-now:0,
        checkpoint.valid?"true":"false",checkpoint.busy?"true":"false",checkpoint.catalogReady?"true":"false",checkpoint.pending?"true":"false",checkpoint.currentSlot,
        checkpoint.previousSlot,checkpoint_state::Name(checkpoint.activity),checkpoint.raw.state,unsigned(checkpoint.raw.saveRequest),
        TestLeaseActive()?"true":"false",
        npcSync.enabled?"true":"false",npcSync.scopeReady?"true":"false",npcSync.state,npcSync.host,npcSync.localActors,npcSync.peers,npcSync.boundPeers,npcSync.sent,npcSync.received,npcSync.rejected,npcSync.matched,npcSync.drifting,npcSync.stale,npcSync.maxDistance,npcSync.rmsDistance,npcSync.correctionAvailable?"true":"false",npcSync.corrected,
        doorSync.enabled?"true":"false",doorSync.host,doorSync.sent,doorSync.received,doorSync.applied,doorSync.rejected,doorSync.observed,doorSync.pending,
        doorSync.requestsCaptured,doorSync.requestsSent,doorSync.requestsReceived,doorSync.requestsApplied,doorSync.requestsDenied,doorSync.requestRetries,doorSync.retriesArmed,doorSync.twinRefused,doorSync.animatingReleased,doorSync.openedByForce,doorSync.requestsWaited,doorSync.requestsByPosition,doorSync.keptOpen,doorSync.predicted,doorSync.predictionsLost,doorSync.lastReason,doorSync.requestPending?"true":"false",doorSync.requestState,
        doorSync.replayActive?"true":"false",doorSync.replayOppositeObserved?"true":"false",doorSync.replayRestored?"true":"false",doorSync.replayState,
        doorSync.replayGeneration,doorSync.replayEntity,doorSync.replayAllocation,doorSync.replayOriginalFlags,doorSync.replayCurrentFlags,doorSync.replayElapsedMs,
        doorOpen.state,doorOpen.entity,doorOpen.generation,doorOpen.allocation,doorPath,doorOpen.bindingValid?"true":"false",doorOpen.pending?"true":"false",doorOpen.applying?"true":"false",doorOpen.referencesIdle?"true":"false",doorOpen.referencesFailed?"true":"false",doorOpen.distance,doorOpen.before,doorOpen.after,doorOpen.current,doorOpen.result,doorOpen.visits,doorOpen.opened?"true":"false",doorOpen.closed?"true":"false",doorOpen.close?"true":"false",
        ClonePoseActive()?"true":"false",ClonePoseLocalActive()?"true":"false",sight.active?"true":"false",sight.peer?"true":"false",
        sight.applied,sight.rejected,sight.captured,sight.captureRejected,sight.sourceAgeMs,
        gamepad.active?"true":"false",gamepad.pending?"true":"false",gamepad.state,gamepad.id,gamepad.branches,gamepad.actions,gamepad.remainingMs,gamepad.distance,
        npc.installed?"true":"false",npc.active?"true":"false",npc.state,static_cast<unsigned>(npc.body),npc.id,npc.generation,npc.remainingMs,
        npc.schedulerCalls,npc.arg0,npc.arg1,npc.contextSamples,npc.readFailures,npc.changes,
        npc.after.contexts[0],npc.after.contexts[1],npc.after.contexts[2],npc.after.requests[0],npc.after.requests[1],npc.after.idleRequests,npc.after.movementRequests,npc.after.barriers,
        static_cast<unsigned>(nearest.body),nearest.id,nearest.distance,nearest.position[0],nearest.position[1],nearest.position[2],
        npcIdle.available?"true":"false",npcIdle.active?"true":"false",npcIdle.state,static_cast<unsigned>(npcIdle.body),npcIdle.id,npcIdle.generation,npcIdle.remainingMs,npcIdle.branchHits,
        npcStep.available?"true":"false",npcStep.active?"true":"false",npcStep.state,static_cast<unsigned>(npcStep.body),npcStep.id,npcStep.generation,
        npcStep.creates,npcStep.submits,npcStep.stops,npcStep.releases,npcStep.visits,npcStep.requestState,npcStep.horizontal,npcStep.yaw,npcStep.distance,
        target.available?"true":"false",target.active?"true":"false",target.state,target.actorId,target.victimId,target.generation,target.actor,target.victim,target.forcedRecord,target.selectedId,target.starts,target.releases,target.visits,target.remainingMs,target.hostile?"true":"false",target.candidateHits,target.enemyHits,target.attack?"true":"false",target.originalAlert,target.currentAlert,target.alertCalls,target.alertRestores,
        duel.available?"true":"false",duel.active?"true":"false",duel.attack?"true":"false",duel.calmAvailable?"true":"false",duel.calmRequested?"true":"false",duel.state,duel.stopReason,duel.generation,duel.remainingMs,duel.stableMs,duelSides,
        PlayerTeleportAvailable()?"true":"false",teleportState,teleport.reason,teleport.playerId,teleport.joeId,teleport.generation,teleport.calls,teleport.verificationTicks,teleport.elapsedMs,teleport.recoveryCalls,
        teleport.resetReturned?"true":"false",static_cast<unsigned long long>(teleport.armedAtMs),static_cast<unsigned long long>(teleport.calledAtMs),static_cast<unsigned long long>(teleport.returnedAtMs),
        teleport.target[0],teleport.target[1],teleport.target[2],teleport.root[0],teleport.root[1],teleport.root[2],teleport.physical[0],teleport.physical[1],teleport.physical[2],
        Config::Get().remoteAppearance.c_str(),spawn.appearanceRequested,spawn.appearanceApplied,spawn.appearanceReason,
        spawn.appearanceFallback?"true":"false",spawn.appearanceRefused?"true":"false",
        spawn.appearanceDisplay,spawn.appearanceSkeleton,spawn.appearanceAnimSet,
        spawn.appearanceAutoArchive,spawn.appearanceAutoChoice,
        playerSync.c_str(),multiplayerReplay.c_str(),pickupSource.c_str(),loot.c_str(),loadJson,gameplayAdmission.c_str(),ownership.c_str(),authoredAlien.c_str(),lastId.c_str(),lastCommand.c_str(),lastResult.c_str());
    if(jsonLength<0||size_t(jsonLength)>=sizeof(json))AIMP_ERR("agent: status document exceeded bounded buffer; prior snapshot retained");
    else if(twin::Active()){
        // Twin testbed: splice the runtime's own block, plus the local player's
        // body root (what the walk scenario compares replicas against), in
        // before the final brace.
        std::string doc(json,size_t(jsonLength));const auto close=doc.rfind('}');
        char local[192]="null";float root[3]={};
        // Combat view for the attack scenarios; the twin block below lands before it.
        if(close!=std::string::npos)doc.insert(close,",\"combat\":"+TwinCombatJson());
        if(health.valid&&health.body&&ReadBodyRoot(health.body,root))
            _snprintf_s(local,sizeof(local),_TRUNCATE,"{\"root\":[%.3f,%.3f,%.3f],\"id\":%u,\"body\":\"%08X\"}",
                        root[0],root[1],root[2],health.id,static_cast<unsigned>(health.body));
        if(close!=std::string::npos)doc.insert(close,",\"twin\":"+twin::StatusJson()+",\"localPlayer\":"+local);
        // Automatic relaunch state; the harness adopts a relaunched child only through relaunch.parentPid.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"relaunch\":"+relaunch::StatusJson());
        // [twin] native_net_capture experiment ("null" unless enabled).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"nativeNet\":"+NativeNetCaptureStatusJson());
        // Crouch/hiding readback of both bodies for the crouch and hide scenarios.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"stance\":"+PlayerHidingStanceJson());
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"nativeEvents\":"+NativeEventChannelJson());
        // NPC weapon event relay (npc_weapon_relay.h): host captures, client replays, twin output census.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"npcWeapons\":"+NpcWeaponRelayJson());
        // NPC hearing of both players (npc_hearing.cpp): census, deliveries, relay.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"hearing\":"+NpcHearingJson()+",\"ownActs\":"+OwnActsJson()+",\"copyHidden\":"+CopyHiddenJson()+",\"copyWound\":"+CopyWoundJson());
        // The hunting Alien's HIDING_PLAYER job, its search tasks and actions (alien_hiding_probe.h).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"alienHiding\":"+AlienHidingProbeJson());
        // Host creatures' vocals and barks on the client's replicas (npc_voice.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"voice\":"+NpcVoiceJson());
        // The friend's tension music: 2BCEA0 census, copy view, NTS1 relay (npc_tension.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"tension\":"+NpcTensionJson()+",\"npcEyes\":"+NpcEyesJson());
        // "First Joe to notice the player" for the friend (npc_notice.cpp): passes, look calls, client looks.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"notice\":"+NpcNoticeJson());
        // Squad idle chatter near the friend (npc_chatter.cpp): who the 2DF340 reads answered, lines said.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"chatter\":"+NpcChatterJson());
        // M07 story gates on VariableThePlayer (story_gates.cpp): per gate, who the provider answered.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"sourceCaptureState\":"+FullPlayerSourceCaptureJson()+",\"copyCamera\":"+CopyCameraGateJson()+",\"copyWeapon\":"+CopyWeaponGateJson()+",\"holderSwing\":"+HolderSwingJson()+",\"tracker\":"+TrackerPartnerJson()+",\"ping\":"+PingJson()+",\"playerKeys\":"+PlayerKeysJson()+",\"engineClock\":"+EngineClockJson()+",\"ragdolls\":"+RagdollPoseJson()+",\"frameCost\":"+frame_cost::Json()+",\"storyGates\":"+StoryGatesJson());
        // Host vent action 18 replayed on the client's Alien replica (npc_native_action.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"nativeAction\":"+NpcNativeActionJson());
        // Host-owned door access: switch values, party keycards/tools, door census (access_channel.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"access\":"+AccessChannelJson());
        // Volume trigger census, policy and TRG1 relay (story_triggers.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"triggers\":"+StoryTriggersJson());
        // Host-owned lift rides: requests, verdicts, rides and their application, catalog geometry (lift_rides.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"liftRides\":"+LiftRidesJson());
        // Host-decided story scenes: CAGEAnimation starts, outputs, camera decision, SCN1 relay (scene_relay.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"scenes\":"+SceneRelayJson());
        // Host-decided story beats no volume starts: outputs fired, relayed, dropped, asked; script latches reached (beat_relay.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"beats\":"+BeatRelayJson());
    // Cutscene movies: each side's state, the native player, the movie's outputs and volumes, MOV1 (movie_relay.cpp).
    if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"movie\":"+MovieRelayJson());
        // Host-owned Rewire toggles: refused/requested/applied toggles, the relayed applies, watched systems (rewire_relay.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"rewire\":"+RewireRelayJson()+",\"containers\":"+ContainerDoorsJson()+",\"ending\":"+EndingJson()+",\"ownDeath\":"+OwnDeathJson()+",\"ventAmbush\":"+VentAmbushJson()+",\"deviceScreens\":"+DeviceScreensJson()+",\"giveItem\":"+GiveItemJson()+",\"recordings\":"+SharedRecordingsJson()+",\"deviceInUse\":"+DeviceInUseJson());
        // Downed players: the host's decision, this player's phase, the spectator camera (spectate.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"loadWait\":"+LoadWaitJson()+",\"arrivalCover\":"+ArrivalCoverJson()+",\"levelState\":"+LevelStateJson()+",\"loadingScreen\":"+LoadingScreenJson()+",\"uiThread\":"+UiThreadJson()+",\"grabPartner\":"+GrabPartnerJson()+",\"engineFaults\":"+EngineFaultsJson()+",\"scriptLock\":"+ScriptLockJson()+",\"loadWatch\":"+LoadWatchJson()+",\"spectate\":"+SpectateJson()+",\"afterKill\":"+AfterKillJson()+",\"burning\":"+BurningJson()+",\"restoreWait\":"+RestoreWaitJson()+",\"npcHeld\":"+NpcHeldJson()+",\"spawnGuard\":"+SpawnGuardJson()+",\"share\":"+ShareJson()+",\"hudNotice\":"+HudNoticeJson());
        // Host-decided objectives and mission number: both sides' own state, OBJ1 and the client's applies (objective_mirror.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"objectives\":"+ObjectiveMirrorJson());
        // Zone activity around both players (world_activity.cpp): the copy's zone as a host activity centre.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"worldActivity\":"+WorldActivityJson());
        // The other player's copy as a sound source (full_player_audio.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"copyAudio\":"+FullPlayerAudioJson());
        // The other player's flashlight on its copy (full_player_torch.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"copyTorch\":"+FullPlayerTorchJson()+",\"copyVisor\":"+CopyVisorJson()+",\"ownEquipment\":"+OwnEquipmentJson()+",\"copyItemLook\":"+CopyItemLookJson()+",\"darkFrame\":"+DarkFrameJson());
        // The bound partner's see-through locator ([render] partner_marker, render/partner_marker.h).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"partnerMarker\":"+PartnerMarkerJson());
        // The other player's scripted protection (a keyboard scene) on its copy (full_player_protection.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"copyProtection\":"+FullPlayerProtectionJson());
        // The other player's ladders, mantles and floor vents on its copy (full_player_traversal.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"copyPose\":"+CopyPoseJson()+",\"copySmooth\":"+CopySmoothJson()+",\"sight\":"+CopySightJson()+",\"copyDuck\":"+CopyDuckJson()+",\"copyShape\":"+CopyShapeJson()+",\"copyTraversal\":"+FullPlayerTraversalJson()+",\"playerSwap\":"+PlayerSwapJson(Session::Get().PlayerRoundJson())+",\"ownLoad\":"+OwnLoadJson()+",\"ownProfile\":"+OwnProfileJson()+",\"friendOut\":\""+friend_out::Name(Session::Get().FriendOut().phase)+"\""+",\"secondAlien\":"+SecondAlienJson()+",\"coopDifficulty\":"+CoopDifficultyJson()+",\"aloneChanges\":"+std::to_string(LoadChannelRead().aloneChanges)+",\"suspend\":{\"blocker\":\""+LoadChannelRead().suspendBlocker+"\",\"needsLoad\":"+(LoadChannelRead().needsLoad?"true":"false")+",\"rest\":\""+FullPlayerCopyRestName()+"\",\"startedOver\":"+std::to_string(FullPlayerCopyStartOvers())+
        ",\"comesBack\":"+(Config::Get().friendComesBack?"true":"false")+",\"comeBacks\":"+std::to_string(LoadChannelRead().comeBacks)+",\"comeBackReason\":\""+LoadChannelRead().comeBackReason+"\""+
        ",\"retries\":"+std::to_string(LoadChannelRead().retries)+",\"retryReason\":\""+LoadChannelRead().retryReason+"\",\"leftOut\":"+std::to_string(FeatureRecoveryLeftOut())+
        ",\"hostBusy\":"+(LoadChannelRead().hostBusyAt?"true":"false")+",\"hostBusyWhy\":"+std::to_string(LoadChannelRead().hostBusyWhy)+"},\"opening\":{\"state\":\""+LoadChannelRead().opening+"\",\"load\":\""+LoadChannelRead().openingLoad+"\",\"held\":"+std::to_string(LoadChannelRead().openingHeld)+"}");
        // Both players' items, the twin item levers' results, thrown census, medical lane (twin_items.cpp).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"items\":"+TwinItemsJson());
        // Thrown noisemakers and flares: which NPCs their NPC_SuspiciousItem reached (suspicious_items.cpp, twin only).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"suspiciousItems\":"+SuspiciousItemsJson());
        // Build-identity digest cache (core/file_digest.h): hits after the boot prefetch.
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"fileDigest\":"+file_digest::StatsJson()+",\"levelPackages\":"+LevelPackageStatusJson());
        // Co-op pause: policy, PSE1 counters, the session clock and the native menu (net/pause_channel.h).
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"pause\":"+PauseChannelJson());
        Publish(directory+"\\status.json",doc.c_str());
    }
    else{
        // Native event relay (production): a separate block, outside the bounded document.
        std::string doc(json,size_t(jsonLength));const auto close=doc.rfind('}');
        if(close!=std::string::npos)doc.insert(close,",\"nativeEvents\":"+NativeEventChannelJson());
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"npcWeapons\":"+NpcWeaponRelayJson());
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"copyAudio\":"+FullPlayerAudioJson());
        if(close!=std::string::npos)doc.insert(doc.rfind('}'),",\"pause\":"+PauseChannelJson());
        Publish(directory+"\\status.json",doc.c_str());
    }
}
}

