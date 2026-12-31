// The other player's copy as a sound source: the real adapter (full_player_audio.cpp)
// against an image/body fixture and native doubles. No game process, no sound engine.
// The retail behaviour it reproduces (391030's PLAYER2 stores and SetSwitch loop) is
// emulated separately by tools/test_native_copy_audio.py.
#include "../src/game/full_player_audio.cpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace fixture { uintptr_t liveBody = 0, privateEntity = 0, killEntity = 0, weaponEntity = 0; }
namespace aimp {
Config& Config::Get() { static Config config; return config; }
void LogWrite(const char*, const char*, ...) {}
bool HookFunctionBatch(const FunctionHook*, std::size_t) { return true; }
bool FullPlayerCopyOwnsBody(uintptr_t actor) { return actor && actor == ::fixture::liveBody; }
bool PlayerHidingNativePrivateEntity(uintptr_t entity) { return entity && entity == ::fixture::privateEntity; }
bool PlayerHidingKillNativePrivate(uintptr_t entity) { return entity && entity == ::fixture::killEntity; }
bool FullPlayerEquipmentOwnsEntity(uintptr_t entity) { return entity && entity == ::fixture::weaponEntity; }
}
// copy_steps.cpp is not part of this test: what the hook hands it is.
namespace fixture { uintptr_t ownObject = 0; std::vector<uint32_t> dropped, partnerSteps, ownSteps; const void* replaced = nullptr; }
namespace aimp {
void CopyStepsInstall(uintptr_t) {}
const void* CopyStepsArguments(uint32_t, const void* params, void*) { return ::fixture::replaced ? ::fixture::replaced : params; }
bool CopyStepsOwn(uintptr_t object) { return object && object == ::fixture::ownObject; }
void AfterKillPosted(uint32_t) {}
void AlienStepsInstall(uintptr_t) {}
void AlienStepsPosted(uint32_t, uintptr_t, uint32_t, uintptr_t) {}
void SharedRecordingsBefore(uint32_t) {}
void SharedRecordingsPosted(uint32_t, uint32_t) {}
void CopyStepsPosted(bool partner, uint32_t event, const void*, uint32_t) { (partner ? ::fixture::partnerSteps : ::fixture::ownSteps).push_back(event); }
void CopyStepsDropped(uint32_t event) { ::fixture::dropped.push_back(event); }
std::string CopyStepsJson() { return "{}"; }
}

namespace fixture {
using namespace aimp::full_player_audio;
alignas(16) unsigned char image[0x12B1760];
alignas(16) unsigned char bodies[2][ComponentOffset + 0x200], soundSystem[0x100], manager[0x100];
alignas(16) unsigned char objects[4][0x40], entities[4][0x40];
struct Switch { uintptr_t manager, object; uint32_t group, state; };
std::vector<Switch> switches;
struct Post { uint32_t event = 0; uintptr_t object = 0; const void* params = nullptr; };
std::vector<Post> posts;
unsigned plays = 0, stops = 0, states = 0, rtpcs = 0;
uintptr_t P(const void* p) { return reinterpret_cast<uintptr_t>(p); }
void W(uintptr_t at, uint32_t v) { std::memcpy(reinterpret_cast<void*>(at), &v, 4); }
uint32_t R(uintptr_t at) { uint32_t v = 0; std::memcpy(&v, reinterpret_cast<const void*>(at), 4); return v; }

void __fastcall SetSwitch(void* m, void*, uintptr_t object, uint32_t group, uint32_t state) {
    switches.push_back({P(m), object, group, state});
}
uint32_t __fastcall PostDouble(void*, void*, const uint32_t* record, const void* params, uintptr_t object, const void*, uint32_t) {
    posts.push_back({*record, object, params}); return 0x1234;
}
// The engine path the CATHODE::Sound methods take: their own post through 456580.
uint32_t PostThroughHook(uint32_t event, uintptr_t object) {
    const uint32_t record[2] = {event, 0};
    return aimp::PostHook(nullptr, nullptr, record, nullptr, object, nullptr, 0);
}
// Event ids of the fixture entities live at +3C (play) / +38 (stop), clear of the
// interface fields the SoundSetRTPC double reads (+14+20 = +34).
bool __fastcall PlayDouble(void* entity, void*, void*, void*) { ++plays; return PostThroughHook(R(P(entity) + 0x3C), P(objects[3])) != 0; }
bool __fastcall StopDouble(void* entity, void*, void*, void*) { ++stops; return PostThroughHook(R(P(entity) + 0x38), P(objects[3])) != 0; }
bool __fastcall StateDouble(void*, void*, void*, void*) { ++states; return true; }
bool __fastcall RtpcDouble(void*, void*, void*, void*) { ++rtpcs; return true; }

// One copy body as 391030 leaves it: PLAYER1 (factory-time spec+1F), HEAD and BODY objects.
void Body(unsigned i) {
    std::memset(bodies[i], 0, sizeof(bodies[i]));
    const uintptr_t body = P(bodies[i]), c = body + ComponentOffset;
    W(c, uint32_t(body)); W(c + TypeName, uint32_t(P(image) + 0xEB43A8)); W(c + TypeId, Player1);
    W(c + Objects, uint32_t(P(objects[0]))); W(c + Objects + 4, uint32_t(P(objects[1])));
    W(c + Group, CharacterTypeGroup); W(c + State, Player1);
}
void Setup() {
    using namespace aimp;
    base = P(image); installed = true; positionalMode = true; attempted = true;
    nativeSetSwitch = reinterpret_cast<SetSwitchFn>(&SetSwitch);
    originalPost = reinterpret_cast<PostFn>(&PostDouble);
    originalPlay = reinterpret_cast<MethodFn>(&PlayDouble); originalStop = reinterpret_cast<MethodFn>(&StopDouble);
    originalSetState = reinterpret_cast<MethodFn>(&StateDouble); originalSetRtpc = reinterpret_cast<MethodFn>(&RtpcDouble);
    W(P(image) + TableEntry1Name, uint32_t(P(image) + Player2NameString)); W(P(image) + TableEntry1Id, Player2);
    W(P(image) + kSoundSystem, uint32_t(P(soundSystem))); W(P(soundSystem) + 0xC0, uint32_t(P(manager)));
    Config::Get().remoteSound = "positional";
    switches.clear(); posts.clear(); plays = stops = states = rtpcs = 0;
}
}

int main() {
    using namespace fixture;
    using namespace aimp::full_player_audio;
    using aimp::full_player_audio_events::Allowed;
    // --- ids: AK GetIDFromString (82C320: lowercase FNV-1) -------------------------
    static_assert(WwiseId("PLAYER2") == 0x8278B62Cu && WwiseId("player2") == 0x8278B62Cu, "PLAYER2");
    static_assert(WwiseId("PLAYER1") == 0x8278B62Fu && WwiseId("Character_Type") == 0x42955D91u, "PLAYER1/group");
    static_assert(WwiseId("FOOTSTEPS") == 0x8E31CC26u && WwiseId("PLAY_PLAYER_FOOTSTEP_TRIGGER") == 0x452CEA57u, "events");

    // --- the generated table --------------------------------------------------------
    assert(std::is_sorted(std::begin(Allowed), std::end(Allowed)) &&
           std::adjacent_find(std::begin(Allowed), std::end(Allowed)) == std::end(Allowed));
    assert(std::size(Allowed) > 1000 && std::size(Allowed) < aimp::full_player_audio_events::EventCount);
    // Positioned at the copy with PLAYER2: footsteps (NPC branch), impacts, its own object stops.
    for (const char* name : {"FOOTSTEPS", "FIRST_FOOTSTEPS", "OBJECT_IMPACT", "STOP_FOLEY_PLAYER_CAMERAMOVEMENT"})
        assert(EventAllowed(WwiseId(name)));
    // The partner's own 2D/listener content.
    for (const char* name : {"PLAY_PLAYER_FOOTSTEP_TRIGGER", "PLAY_FOLEY_PLAYER_CAMERAMOVEMENT", "PLAY_FOLEY_PLAYER_CROUCH",
                             "PLAY_FOLEY_PLAYER_UNCROUCH", "Player_Breath", "Player_HoldBreath_Inhale",
                             "Player_HoldBreath_Exhale", "Player_HoldBreath_Choke_Start", "Player_HoldBreath_Choke_Stop",
                             "Hiding_Cancel_Motiontracker", "Play_Player_Shot_Hidden", "PROJECTILE_IMPACT"})
        assert(!EventAllowed(WwiseId(name)));
    // Music_State=Death and Weapon_Type setters found in the banks.
    for (uint32_t id : {0x00BD2022u, 0x0ADFCE3Au, 0x139CD935u, 0xDB4808C9u, 0x6E7DB0F2u, 0xCAC6D8C0u, 0x19A64EF5u})
        assert(!EventAllowed(id) && !EquipmentEventAllowed(id));
    assert(!EventAllowed(0) && !EquipmentEventAllowed(0));
    // Weapon graphs (Security_Guard objects): an armed NPC's shot passes, the player's
    // 2D reload/shell foley does not. Footsteps stay allowed in both tables.
    using aimp::full_player_audio_events::EquipmentAllowed;
    assert(std::is_sorted(std::begin(EquipmentAllowed), std::end(EquipmentAllowed)) &&
           std::adjacent_find(std::begin(EquipmentAllowed), std::end(EquipmentAllowed)) == std::end(EquipmentAllowed));
    assert(EquipmentEventAllowed(WwiseId("Play_Pistol_Fire")) && !EventAllowed(WwiseId("Play_Pistol_Fire")));
    for (const char* name : {"Play_WPN_Pistol_Reload_Start", "Play_WPN_Pistol_Reload_Bullet", "Play_WPN_Pistol_Reload_End",
                             "Play_Pistol_ShellDrop_Player"})
        assert(!EquipmentEventAllowed(WwiseId(name)) && !EventAllowed(WwiseId(name)));
    assert(EquipmentEventAllowed(WwiseId("FOOTSTEPS")));

    // --- verdicts -----------------------------------------------------------------
    using E = EntityContext;
    assert(Decide({-1, E::None, true}, WwiseId("PLAY_FOLEY_PLAYER_CROUCH")) == Verdict::NotCopy);
    assert(Decide({1, E::None, true}, WwiseId("FOOTSTEPS")) == Verdict::Allowed);
    assert(Decide({1, E::None, true}, WwiseId("PLAY_FOLEY_PLAYER_CROUCH")) == Verdict::BlockedEvent);
    assert(Decide({0, E::None, false}, WwiseId("FOOTSTEPS")) == Verdict::BlockedNotPositional);
    assert(Decide({-1, E::PrivateGraph, true}, WwiseId("FOOTSTEPS")) == Verdict::BlockedPrivateGraph);
    assert(Decide({1, E::PrivateGraph, true}, WwiseId("FOOTSTEPS")) == Verdict::BlockedPrivateGraph);
    assert(Decide({-1, E::Equipment, false}, WwiseId("Play_Pistol_Fire")) == Verdict::Allowed);
    assert(Decide({-1, E::Equipment, true}, WwiseId("Play_WPN_Pistol_Reload_Start")) == Verdict::BlockedEquipmentEvent);
    assert(Decide({-1, E::Equipment, true}, 0x6E7DB0F2u) == Verdict::BlockedEquipmentEvent);   // Weapon_Type=Pistol
    assert(RtpcIsGlobal(0) && !RtpcIsGlobal(0x1000));

    // --- PLAYER2 plan ---------------------------------------------------------------
    const uint32_t img = 0x00400000;
    ComponentWords w{0x2000, img + 0xEB43A8, Player1, CharacterTypeGroup, Player1, {0x3000, 0x3100, 0, 0}};
    const TablePair entry{img + Player2NameString, Player2};
    assert(PlanPlayer2(w, 0x2000, img, entry).plan == TypePlan::Apply);
    assert(PlanPlayer2(w, 0x2004, img, entry).plan == TypePlan::Refuse);
    assert(PlanPlayer2(w, 0x2000, img, {img + Player2NameString, 0}).plan == TypePlan::Refuse);       // sound init not run
    assert(PlanPlayer2(w, 0x2000, img, {img + 0xEB43A8, Player2}).plan == TypePlan::Refuse);          // not the PLAYER2 row
    {auto g = w; g.group = 0; assert(PlanPlayer2(g, 0x2000, img, entry).plan == TypePlan::Refuse);}
    {auto o = w; o.objects[0] = o.objects[1] = 0; assert(PlanPlayer2(o, 0x2000, img, entry).plan == TypePlan::Refuse);}
    {auto a = w; a.typeId = a.state = Player2; a.typeName = entry.name;
     assert(PlanPlayer2(a, 0x2000, img, entry).plan == TypePlan::AlreadyPlayer2);}
    {auto alien = w; alien.typeId = alien.state = WwiseId("ALIEN");
     assert(!std::strcmp(PlanPlayer2(alien, 0x2000, img, entry).reason, "unexpected_character_type"));}

    // --- the adapter: native mode leaves everything ---------------------------------
    Setup(); Body(0); liveBody = P(bodies[0]);
    aimp::Config::Get().remoteSound = "native";
    aimp::FullPlayerAudioCopyCreated(P(bodies[0]));
    assert(switches.empty() && R(P(bodies[0]) + ComponentOffset + TypeId) == Player1 && !aimp::positionalMode.load());
    assert(PostThroughHook(WwiseId("PLAY_FOLEY_PLAYER_CROUCH"), P(objects[1])) == 0x1234 && posts.size() == 1);
    assert(aimp::FullPlayerAudioJson().find("\"state\":\"native\"") != std::string::npos);

    // --- positional: the exact stores and SetSwitch loop of 391030 for index 1 -------------
    Setup(); Body(0); liveBody = P(bodies[0]);
    aimp::FullPlayerAudioCopyCreated(P(bodies[0]));
    const uintptr_t c = P(bodies[0]) + ComponentOffset;
    assert(R(c + TypeName) == uint32_t(P(image) + Player2NameString) && R(c + TypeId) == Player2 && R(c + State) == Player2);
    assert(R(c + Group) == CharacterTypeGroup && R(c) == uint32_t(P(bodies[0])));
    assert(switches.size() == 2);
    for (unsigned i = 0; i < 2; ++i)
        assert(switches[i].manager == P(manager) && switches[i].object == P(objects[i]) &&
               switches[i].group == CharacterTypeGroup && switches[i].state == Player2);
    assert(aimp::player2Body.load() == P(bodies[0]));
    // Allowed 3D content reaches the engine; player 2D/global content returns 0 unposted.
    posts.clear();
    assert(PostThroughHook(WwiseId("FOOTSTEPS"), P(objects[1])) == 0x1234 && posts.size() == 1);
    assert(PostThroughHook(WwiseId("PLAY_PLAYER_FOOTSTEP_TRIGGER"), P(objects[1])) == 0 && posts.size() == 1);
    assert(PostThroughHook(WwiseId("PLAY_FOLEY_PLAYER_CROUCH"), P(objects[1])) == 0 && posts.size() == 1);
    assert(PostThroughHook(WwiseId("Player_Breath"), P(objects[0])) == 0 && posts.size() == 1);
    assert(PostThroughHook(0x00BD2022u, P(objects[1])) == 0 && posts.size() == 1);          // Music_State=Death
    assert(PostThroughHook(0xDEADBEEFu, P(objects[1])) == 0 && posts.size() == 1);          // not in any bank
    // Anyone else's objects, and the null object (a temporary), are untouched.
    assert(PostThroughHook(WwiseId("PLAY_FOLEY_PLAYER_CROUCH"), P(objects[2])) == 0x1234 && posts.size() == 2);
    assert(PostThroughHook(WwiseId("PLAY_FOLEY_PLAYER_CROUCH"), 0) == 0x1234 && posts.size() == 3);
    assert(aimp::postsAllowed.load() == 1 && aimp::postsBlockedEvent.load() == 5);

    // --- private hiding graphs: posts dropped, entity logic still runs --------------------
    privateEntity = P(entities[0]); killEntity = P(entities[1]);
    W(P(entities[0]) + 0x3C, WwiseId("Player_HoldBreath_Inhale")); W(P(entities[0]) + 0x38, WwiseId("Player_HoldBreath_Choke_Stop"));
    W(P(entities[1]) + 0x3C, WwiseId("FOOTSTEPS"));                                        // even allowed ids stay local
    W(P(entities[2]) + 0x3C, WwiseId("Player_HoldBreath_Inhale"));                        // the local player's own graph
    posts.clear(); plays = stops = 0;
    assert(!aimp::SoundPlayHook(entities[0], nullptr, nullptr, nullptr) && plays == 1 && posts.empty());
    assert(!aimp::SoundStopHook(entities[0], nullptr, nullptr, nullptr) && stops == 1 && posts.empty());
    assert(!aimp::SoundPlayHook(entities[1], nullptr, nullptr, nullptr) && plays == 2 && posts.empty());
    assert(aimp::soundEntity == EntityContext::None);
    assert(aimp::SoundPlayHook(entities[2], nullptr, nullptr, nullptr) && plays == 3 && posts.size() == 1);
    assert(aimp::privatePlays.load() == 2 && aimp::privateStops.load() == 1 && aimp::postsBlockedPrivate.load() == 3);
    // A Sound entity of the copy's weapon graph: an NPC-style shot passes, reload foley does not.
    weaponEntity = P(entities[3]); posts.clear();
    W(P(entities[3]) + 0x3C, WwiseId("Play_Pistol_Fire")); W(P(entities[3]) + 0x38, WwiseId("Play_WPN_Pistol_Reload_Start"));
    assert(aimp::SoundPlayHook(entities[3], nullptr, nullptr, nullptr) && posts.size() == 1 && posts[0].event == WwiseId("Play_Pistol_Fire"));
    assert(!aimp::SoundStopHook(entities[3], nullptr, nullptr, nullptr) && posts.size() == 1);
    assert(aimp::equipmentPlays.load() == 1 && aimp::equipmentStops.load() == 1 && aimp::postsBlockedEquipment.load() == 1);
    assert(aimp::soundEntity == EntityContext::None);
    // SoundSetState / listener-wide SoundSetRTPC of a private entity never reach the engine.
    const auto iface = [](unsigned i) { return reinterpret_cast<void*>(P(entities[i]) + 0x14); };
    states = rtpcs = 0;
    assert(aimp::SetStateHook(iface(0), nullptr, nullptr, nullptr) && states == 0);
    assert(aimp::SetStateHook(iface(1), nullptr, nullptr, nullptr) && states == 0);
    assert(aimp::SetStateHook(iface(2), nullptr, nullptr, nullptr) && states == 1);
    W(P(entities[0]) + 0x14 + 0x20, 0);
    assert(aimp::SetRtpcHook(iface(0), nullptr, nullptr, nullptr) && rtpcs == 0);
    W(P(entities[0]) + 0x14 + 0x20, uint32_t(P(objects[3])));                               // object-scoped: harmless
    assert(aimp::SetRtpcHook(iface(0), nullptr, nullptr, nullptr) && rtpcs == 1);
    assert(aimp::SetRtpcHook(iface(2), nullptr, nullptr, nullptr) && rtpcs == 2);
    assert(aimp::statesSuppressed.load() == 2 && aimp::rtpcSuppressed.load() == 1);
    // The copy's weapon graph never sets a listener state either.
    assert(aimp::SetStateHook(iface(3), nullptr, nullptr, nullptr) && states == 1 && aimp::statesSuppressed.load() == 3);

    // --- no live copy: nothing is filtered (single player, after retirement) ------------
    liveBody = 0; posts.clear(); plays = 0;
    assert(PostThroughHook(WwiseId("PLAY_FOLEY_PLAYER_CROUCH"), P(objects[1])) == 0x1234 && posts.size() == 1);
    assert(aimp::SoundPlayHook(entities[0], nullptr, nullptr, nullptr) && posts.size() == 2);
    assert(aimp::SetStateHook(iface(0), nullptr, nullptr, nullptr) && states == 2);

    // --- refusal: an unexpected component keeps the copy's objects silent -----------------
    Setup(); Body(1); W(P(bodies[1]) + ComponentOffset + Group, 0); liveBody = P(bodies[1]);
    aimp::FullPlayerAudioCopyCreated(P(bodies[1]));
    assert(switches.empty() && R(P(bodies[1]) + ComponentOffset + TypeId) == Player1 && aimp::player2Body.load() == 0);
    posts.clear();
    assert(PostThroughHook(WwiseId("FOOTSTEPS"), P(objects[1])) == 0 && posts.empty());
    assert(aimp::postsBlockedNotPositional.load() == 1);
    const auto json = aimp::FullPlayerAudioJson();
    assert(json.find("\"state\":\"refused\"") != std::string::npos &&
           json.find("character_type_group_unset") != std::string::npos &&
           json.find("\"verdict\":\"blocked_not_positional\"") != std::string::npos && json.back() == '}');
    // No sound manager: the stores alone would leave the Wwise switch at PLAYER1, so the
    // filter stays closed (silent) instead of trusting the PLAYER2 table.
    Setup(); Body(1); liveBody = P(bodies[1]); W(P(soundSystem) + 0xC0, 0);
    aimp::FullPlayerAudioCopyCreated(P(bodies[1]));
    assert(switches.empty() && aimp::player2Body.load() == 0 &&
           aimp::FullPlayerAudioJson().find("setswitch_failed") != std::string::npos);
    // A second creation (the next admission) re-arms the filter for the new body only.
    Setup(); Body(0); liveBody = P(bodies[0]);
    aimp::FullPlayerAudioCopyCreated(P(bodies[0]));
    assert(aimp::player2Body.load() == P(bodies[0]) && R(P(bodies[0]) + ComponentOffset + TypeId) == Player2);

    // --- the cupboard's stand-in sounds: positioned events on the copy's BODY object only ---
    posts.clear();
    assert(aimp::FullPlayerAudioPostOnCopy(WwiseId("Play_DOOR_DOOR_SML_C_Latch_Open")) == 0x1234 && posts.size() == 1 &&
           posts[0].event == WwiseId("Play_DOOR_DOOR_SML_C_Latch_Open") && posts[0].object == R(P(bodies[0]) + ComponentOffset + Objects + 4));
    assert(aimp::FullPlayerAudioPostOnCopy(WwiseId("play_hiding_locker_in")) == 0 && posts.size() == 1);     // 2D: never

    // --- steps: the partner's with the arguments copy_steps.cpp gives, the own ones only counted, what is dropped is handed on ---
    posts.clear(); dropped.clear(); partnerSteps.clear(); ownSteps.clear(); ownObject = P(objects[2]);
    static const int changed = 0; replaced = &changed;
    assert(PostThroughHook(WwiseId("FOOTSTEPS"), P(objects[1])) == 0x1234 && posts.size() == 1 && posts[0].params == &changed && partnerSteps.size() == 1);
    assert(PostThroughHook(WwiseId("FIRST_FOOTSTEPS"), P(objects[2])) == 0x1234 && posts.size() == 2 && !posts[1].params && ownSteps.size() == 1);
    assert(PostThroughHook(WwiseId("FOOTSTEPS"), P(objects[3])) == 0x1234 && posts.size() == 3 && ownSteps.size() == 1);        // an NPC's: neither
    assert(PostThroughHook(WwiseId("Play_Pistol_Fire"), P(objects[2])) == 0x1234 && ownSteps.size() == 1);                     // the own player's other sounds
    assert(PostThroughHook(WwiseId("play_ladder_footstep"), P(objects[1])) == 0 && dropped.size() == 1 && dropped[0] == WwiseId("play_ladder_footstep"));
    assert(aimp::FullPlayerAudioPositionedCopy() == P(bodies[0]));
    static const uint32_t clothes[2] = {WwiseId("Play_Foley_NPC_Overalls_Slow"), 0}, flat[2] = {WwiseId("play_ladder_footstep"), 0};
    posts.clear(); assert(aimp::FullPlayerAudioPostRecord(clothes) == 0x1234 && posts.size() == 1 && posts[0].object == P(objects[1]));
    assert(aimp::FullPlayerAudioPostRecord(flat) == 0 && posts.size() == 1);
    replaced = nullptr;
    liveBody = 0; assert(aimp::FullPlayerAudioPostOnCopy(WwiseId("Play_DOOR_DOOR_SML_C_Latch_Open")) == 0 && posts.size() == 1);
    assert(!aimp::FullPlayerAudioPositionedCopy() && !aimp::FullPlayerAudioPostRecord(clothes) && posts.size() == 1);
    std::printf("full-player audio PASS: PLAYER2 stores + SetSwitch as 391030, %u/%u bank events allowed on the copy, "
                "2D/global player events and private hiding-graph sound dropped; offline fixture only\n",
                unsigned(std::size(Allowed)), aimp::full_player_audio_events::EventCount);
    return 0;
}
