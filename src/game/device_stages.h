#pragma once
#include <atomic>
#include <cstdint>
#include "game/trigger_policy.h"

// The moving parts of a device the other player works on: the jack on a door, the lever behind a cut panel, the lever beside a door,
// the hand crank of a generator, the fuse box. The body's animation is replayed (world_animation.h); the device's own animation
// (a PlayEnvironmentAnimation) was not, so a hand turned nothing. Retail plays both by one number: the stick moves
// Grab_and_pull.External_time (a VariableFloat, value at +20), the body and the device's part read it every update. Here the
// owner's time goes into that same variable of this machine's instance, and the part is started by its own pin. Nothing that binds,
// moves or films a player is started. The decisions, without the engine. Ids are per composite definition, the same in every level.
namespace aimp::device_stages {

constexpr uint32_t kMain = 0xB6A1470Cu, kQuit = 0x5B291487u, kExternalTime = 0xEA109F47u;     // Grab_and_pull: Main_anim, exit_blen_anim, External_time
constexpr uint32_t kPinStart = 0x40F9CC50u, kPinStop = 0xBFBB8B7Du, kPinTrigger = 0xD9D0CA29u, kPinLightOn = 0x3641A68Du;
constexpr uint32_t kPinPlay = 0x830C2104u, kPinSilence = 0xCA6F2439u;      // a Sound's start / stop (kPinStart is apply_start, which it does not know)
constexpr uint32_t kPinSetTrue = 0x5EB0E648u;                              // of a LogicSwitch: its value alone, never on_true (1B4D20)
constexpr uint32_t kEndMs = 400, kLatePartMs = 1000;

// A Sound entity of the device's own script. Its script starts it only where the user of the device stands, so the partner's jack,
// lever and crank were silent here. at 0: with the first stage; else when the pull's time passes it (the script's own thresholds).
// Only sounds that are 3D in the banks (full_player_audio_events.h Allowed); none has an output of its own.
struct Sound { uint32_t leaf; float at; };
constexpr unsigned kSounds = 2;

struct Device {
    const char* name; uint32_t grab;          // its Grab_and_pull instance
    uint32_t inside, part;                    // its animation, in this child instance of the device (0: in the device itself)
    uint32_t intro, introPart;                // the body's animation before the pull and its part's (own clock)
    float start, commit, final;               // the pull's time: where it begins, where it can no longer be let go, where it is over
    bool stops;                               // retail stops the part when the player lets go
    uint32_t propNode;                        // world_animation.h PropDevice of this device, by its node
    uint32_t prepare[3], committed;           // triggered at the first stage; triggered at the commit
    Sound sounds[kSounds];
};
constexpr Device kDevices[] = {
    {"door_brace", 0x659B0FDFu, 0xB7D877F1u, 0xB3C2650Du, 0xC1480202u, 0x729FA327u, 3.f, 4.7f, 15.f, false, 0xF6AA10AEu,
        {0x263F50B5u, 0xE55AEDD3u, 0x5449FC2Cu}, 0x371917EEu, {{0x0F17616Eu, 0.f}, {0x4D1DF80Bu, 4.61f}}},    // Play_DoorBrace_01_Start / _03_End
    {"lever", 0xE8E0C3A7u, 0, 0xEE011526u, 0, 0, 0.f, .85f, 2.99f, true, 0, {}, 0, {{0x174CE850u, .611f}}},                // play_lever_pull_01
    {"lever_2", 0x11C0943Fu, 0, 0x7B244326u, 0, 0, 0.f, .85f, 2.99f, true, 0, {}, 0, {{0x949CB035u, .3f}}},                // play_lever_rotate_hand
    {"fuse_box", 0xDDE6C914u, 0, 0x516CD975u, 0, 0, 0.f, 1.5f, 6.1f, true, 0xB9892BC0u, {}, 0, {{0x33AD102Du, 1.261f}}},   // ..._tool_rotate_counterclockwise
};
// The generator's crank is a Lever_2 whose body and part are two tracks of a scene that also holds the camera and the player.
// Only the body's animation reaches this machine; the lever's other animation of the same parts goes by it.
constexpr uint32_t kCrankBody = 0xDEA3FE2Fu; constexpr float kCrankCommit = 1.6f, kCrankFinal = 2.45f;
struct Lights { uint32_t lever, light[3], sound[3]; };          // of the generator that holds this lever: one per completed pull, in this order
constexpr Lights kLights[] = {
    {0xE0DE15EBu, {0x29F70733u, 0x92BB023Du, 0xE20E8FF6u}, {0x8BDCCA49u, 0x80A6A49Cu, 0x98C44387u}},          // play_WallGenerator_Rev01..03
    {0xF451E41Cu, {0x84513509u, 0x70A378C0u, 0xB74D1D9Eu}, {0xB70E03E5u, 0xC819BA70u, 0x8ACF2A00u}}};         // play_GeneratorElectric_HandleRev01..03
inline const Lights* LightsOf(uint32_t lever) { for (const auto& l : kLights) if (l.lever == lever) return &l; return nullptr; }

// A device whose first use opens it for good: the Rewire box (Archetypes/Gameplay/Rewire, one definition in all levels). Its panel is one
// PlayEnvironmentAnimation on its own clock (rewire_box_open_prop, 3.3 s, in the RewireStandAlone inside it), started with its user's first
// animation. The script has a closing one for both and starts neither: IsRewireOpen turns true and every later use skips the opening. So
// there is nothing to take back when its user is let go, killed or gone, and what is open stays open, as on that user's own machine.
// The cover of a vent opened from inside (AYZ/Controls/Cutting_VentDoor) is the same: the press starts the cover (ventdoor_open) and turns
// HasUnlockedFromInside true, its user works the lever for 14.7 s, and only then the beat open_vent_from_inside went to the other machine: there the cover
// stood still in front of the partner's hands and began to move when that one was done.
struct Opening {
    const char* name; uint32_t open, use;      // the body's animations: the first one opens it, the later one needs it open
    uint32_t inside, part, opened;             // the device's animation, in this child instance (0: beside the body's); the switch that remembers it
    uint32_t heard;                            // its sound, of a partner close by. play_rewire_panel_open also sets a mix state (SetState):
};                                             // play_rewire_panel_close is the same recording without it (PREBUFFERED_ENVIRONMENT.BNK)
constexpr Opening kOpenings[] = {
    {"rewire_box", 0x93C659D8u, 0xD6692E2Bu, 0x1DA31868u, 0xD3B9EADDu, 0xB5B7D775u, 0xE6BBAD70u},
    {"vent_cover", 0x3E26C592u, 0x3E26C592u, 0, 0x9FF492C7u, 0xF634D63Bu, 0x3764DB85u}};
constexpr uint32_t kOpeningMs = 6000;          // its outputs are not this machine's: "open_finished" shows the first box's hint
inline const Opening* OpeningOf(uint32_t leaf) { for (const auto& o : kOpenings) if (leaf && (o.open == leaf || o.use == leaf)) return &o; return nullptr; }
// Other recordings of an animation that are 2D in the banks and belong to what a partner close by does, one plain Play each: the cut panel of a vent
// cover pushed in (cut_push_out_vent_panel). An opening has its own (`heard`).
struct Heard { uint32_t command, event; };
constexpr Heard kHeard[] = {{0x4CA55259u, 0x8BFD09CAu}};
inline uint32_t HeardOf(uint32_t leaf) { for (const auto& h : kHeard) if (leaf && h.command == leaf) return h.event; return 0; }
// What the partner's animation at such a device asks for here. `opened`: its switch; `partTime`: where the device's animation stands, < 0 when
// it does not run (also after its end). A device this machine's own player uses is opened by its own script. A friend who joins finds it open:
// the host's image carries panel and switch (stage_rewire_gone_client).
enum class Open : uint8_t { Start, Already, Own };
inline Open OpenHere(bool opened, float partTime, bool ownPlayerUsesIt) { return opened || partTime >= 0 ? Open::Already : ownPlayerUsesIt ? Open::Own : Open::Start; }

// A story step of the relayed press that takes an item off its place. The press is here at once, the partner's hand is there only then: the step waits so long.
struct LateStep { uint32_t leaf, pin; uint16_t ms; };
constexpr LateStep kLateSteps[] = {{0x23C95415u, 0x463C7758u, 3000},      // the revolver on the table (mission 6): the scene takes it (kCueParts); this is for a partner whose scene is not seen here
    {0x2AB4F7F8u, 0x463C7758u, 9000},      // the cutting tool (mission 12) is the thing on the table itself: the hand takes it away and hides it (kPropDevices), and this does if no hand was seen
    {0x7DA25CE5u, 0x463C7758u, 940}};      // the motion tracker on the table (mission 7): bind_to_player at 0.87 s of its scene, which begins 0.1 s after the press
inline uint32_t LateMs(uint32_t leaf, uint32_t pin) { for (const auto& l : kLateSteps) if (leaf && l.leaf == leaf && l.pin == pin) return l.ms; return 0; }

// Parts that go with one animation of the user, by pins of the device's own script: a table row each. The user's script starts them from the
// same press or outcome that starts the animation, which this machine never sees. What makes a 2D sound, shakes the camera or binds a player
// is left out (the torch's `start` holds its loop and a camera shake; its flame, light and glowing trail have pins of their own).
// at: so many seconds after the animation began, by the clock (what the device's own scene does later: such an animation runs by its own clock too); 0: with it.
// quietMs: what the entity says meanwhile stays unsaid here (a scene's "started" that unlocks the next prompt is its user's).
struct PinAt { uint8_t up; uint32_t inside, leaf, pin; float at = 0; uint16_t quietMs = 0; };      // in the animation's own instance (up 0) or so many above it, in this child of it
constexpr unsigned kCueBegins = 12, kCueEnds = 4;
struct CueParts {
    const char* name; uint32_t command, within[2];             // within: the ids just above the animation, nearest first (0: any)
    uint8_t doneUp; uint32_t done;                             // a switch that says it is done already (0: none): then nothing is started
    uint32_t time;                                             // the variable the parts read their time from: the owner's is written there
    PinAt begin[kCueBegins], end[kCueEnds];                    // end: when the animation is over, replaced or its user gone
    bool since = false;                                        // twin-animate:parts0 leaves it out: the films "today" and "new" in one game
    uint32_t step = 0;                                         // a part on its own clock that the relay of the press starts too: kept in step with the hand
};
constexpr uint32_t kTool = 0x928A3A9Fu, kTorch = 0x3C2372D0u, kDish = 0x4CFCC44Bu, kPinShowPart = 0xED66A970u, kPinHidePart = 0x463C7758u, kPinDisable = 0x300D495Eu;
constexpr CueParts kCueParts[] = {
    // KeyPadHacking: the hacking device unfolds, turns its dial, nods and folds up in its user's hands
    {"hacking_tool", 0xB4675989u, {}, 0, 0, 0, {{0, kTool, 0xDD451FD7u, kPinStart}}, {}},
    {"hacking_tool", 0xD1714F82u, {}, 0, 0, 0, {{0, kTool, 0x26258234u, kPinStart}}, {}},
    {"hacking_tool", 0x4B986D79u, {}, 0, 0, 0, {{0, kTool, 0x45585318u, kPinStart}}, {}},
    {"hacking_tool", 0x73132EE7u, {}, 0, 0, 0, {{0, kTool, 0x69AEB855u, kPinStart}}, {}},
    {"hacking_tool", 0x4E8A8BECu, {}, 0, 0, 0, {{0, kTool, 0x89BCA01Du, kPinStart}}, {}},
    {"hacking_tool", 0xF5EA1020u, {}, 0, 0, 0, {{0, kTool, 0x315D7BD3u, kPinStart}}, {}},
    {"hacking_tool", 0xCD3366D8u, {}, 0, 0, 0, {{0, kTool, 0x783A941Cu, kPinStart}}, {}},
    {"hacking_tool", 0xAF2CBF6Fu, {}, 0, 0, 0, {{0, kTool, 0x653DDEC0u, kPinStart}}, {}},
    // Cutting: the torch unfolds (its `spawn` also reads the tool's level, which picks the flame), burns and folds up
    {"torch", 0xB6049D5Du, {}, 0, 0, 0, {{0, 0, kTorch, 0x38BD237Au}}, {}},
    {"torch", 0xB0C7D177u, {}, 0, 0, 0, {{0, 0, kTorch, 0x155B7394u}, {0, 0, kTorch, 0xFEBBF4FAu}, {0, 0, kTorch, 0x3D6EFA58u}},
        {{0, 0, kTorch, 0xE7DFFFC8u}, {0, 0, kTorch, 0xCFAC0442u}, {0, 0, kTorch, 0xDF4A381Fu}, {0, 0, kTorch, 0x2032EDCCu}}},
    {"torch", 0xFFE80D97u, {}, 0, 0, 0, {{0, 0, kTorch, 0x7B1942DDu}}, {}},
    // ... and the cut panel of a door or a wall control falls off as its user puts the torch away: what CuttingPanel_Small does on start_outro, and
    // its Door_Mechanism's IsCuttingCompleted, which makes the lever behind it usable here too. Both switches are kept by a save.
    {"cut_panel", 0x917763E9u, {0x961BC928u, 0xC10C7D76u}, 1, 0x9B437B6Fu, 0, {{0, 0, kTorch, 0x7B1942DDu}, {1, 0, 0xE16259ABu, kPinHidePart}, {1, 0, 0xE16259ABu, kPinDisable},
        {1, 0, 0x85F25469u, kPinHidePart}, {1, 0, 0x1DDB81CBu, kPinShowPart}, {1, 0, 0x5913F0D1u, kPinPlay}, {1, 0, 0x5C86B57Eu, kPinPlay}, {1, 0, 0x215F695Cu, kPinShowPart},
        {1, 0, 0x68DBFFB1u, kPinStart}, {1, 0, 0x9B437B6Fu, kPinSetTrue}, {0, 0, 0x6F06443Du, 0x3FA040ACu}, {2, 0, 0x26DBCE33u, kPinSetTrue}}, {}},
    {"torch", 0x917763E9u, {}, 0, 0, 0, {{0, 0, kTorch, 0x7B1942DDu}}, {}},
    // Cutting_VentDoor from inside: what its press does beside the cover itself (kOpenings): the decals go over to the cover that swings, the prompts
    // and their boxes are done, and the NPCs' way in front of it is shut. Its other barrier opens with the beat, as in retail with the animation.
    {"vent_cover", 0x3E26C592u, {}, 0, 0, 0, {{0, 0, 0x0C03AEF3u, 0xE68672EBu}, {0, 0, 0xA005611Eu, kPinDisable}, {0, 0, 0xF8DF6B3Du, kPinDisable}, {0, 0, 0x0518A9E9u, kPinHidePart},
        {0, 0, 0x0518A9E9u, kPinDisable}, {0, 0, 0x0671BC9Bu, kPinDisable}, {0, 0, 0x42AC701Bu, kPinDisable}, {0, 0, 0x057F3F18u, 0x99DB2B7Au}}, {}},
    // Dial_system: the console of the comms array (mission 17), its covers and its two dials (parts_dials: hand and dial at the same time on both machines)
    {"dish_console", 0x1BA23C1Cu, {}, 0, 0, 0, {{0, 0, kDish, 0xC67D2A32u}}, {}},
    {"dish_console", 0x2067C648u, {}, 0, 0, 0x207CFFB5u, {{0, 0, kDish, 0x2EBF5ED2u}}, {}},
    {"dish_console", 0x8A8EFD9Eu, {}, 0, 0, 0, {{0, 0, kDish, 0x3CDC9F60u}}, {}},
    {"dish_console", 0x408F2DFFu, {}, 0, 0, 0x09DFCAE7u, {{0, 0, kDish, 0x20A518B9u}}, {}},
    {"dish_console", 0xDFDE4C9Eu, {}, 0, 0, 0, {{0, 0, kDish, 0xC0081E29u}}, {}},
    // Dish_PowerUpLevers (mission 17): the shared press starts the levers here as soon as it arrives, half a second before the hand is there.
    {"dish_levers", 0x06322D79u, {}, 0, 0, 0, {}, {}, true, 0x1730171Du},
    // The first motion tracker: its Master shows the model. The radar is drawn by its user's own game: here the screen is lit and empty (no pin turns that part off).
    {"motion_tracker", 0xBC53D71Bu, {}, 0, 0, 0, {{0, 0x06504DADu, 0x327BB6A5u, 0xBB1480C4u, 0.85f}, {0, 0x06504DADu, 0x327BB6A5u, kPinShowPart, 0.87f}, {0, 0x06504DADu, 0xA05A9C70u, 0x6087D8B4u, 0.9f}},
        {{0, 0x06504DADu, 0xA05A9C70u, 0x9295FDCFu}, {0, 0x06504DADu, 0x327BB6A5u, kPinHidePart}, {0, 0x06504DADu, 0x327BB6A5u, 0x9684C5D7u}}, true},
    // The revolver lies on the table until the hand has it (mission 6).
    {"revolver", 0xD774342Eu, {}, 0, 0, 0, {{0, 0, 0x23C95415u, kPinHidePart, 0.68f}}, {}, true},      // 0.83 s of the scene, which begins here kZoneWaitMs later
    // The hacking tool at the workbench (mission 6). The part's animation shows the first cap and hides the others, and tells the hacking game of this machine's player:
    // it says nothing here, the caps have their pins. The same for its second part (SCI_ANDROIDLAB); the third (SCI_HOSPITALLOWER) does it inside.
    {"hacking_tool_repair", 0x2D6DB9DAu, {}, 0, 0, 0, {{0, 0, 0x63E5D16Bu, kPinStart, 0.02f, 15000}, {0, 0xB2C0128Au, 0xC94EA6D7u, kPinShowPart, 0.10f},
        {0, 0xB2C0128Au, 0x13AAE485u, kPinHidePart, 0.10f}, {0, 0xB2C0128Au, 0x6F98A86Au, kPinHidePart, 0.10f}}, {}, true},
    {"hacking_tool_part_2", 0x3702D892u, {}, 0, 0, 0, {{0, 0, 0x31D31FE4u, kPinStart, 0.02f, 15000}}, {}, true},
    {"hacking_tool_part_3", 0x22157505u, {}, 0, 0, 0, {{0, 0, 0xC4E201FAu, 0x5774E256u, 0.02f, 15000}}, {}, true},
    // Self_Destruct_Module_01 (the last mission). The first press unfolds the lid: that scene plays here with the partner's body (kSceneOf) and says nothing here, so its eight
    // lamps are switched on one by one, at the scene's own times. Then a rod is raised with each arm: the rods' scenes hold nothing but the rod (28.7 s) and its lamp. An
    // upper rod done (14.27 s) releases the lower one. The beat of the last arm starts all four for a player who saw nothing: those that went up here are left alone (Raised).
    {"self_destruct", 0xDE8F2077u, {}, 0, 0, 0, {{0, 0, 0x628C7C38u, kPinLightOn, 5.07f}, {0, 0, 0xA1D8E5C2u, kPinLightOn, 5.47f},
        {0, 0, 0x12489E1Au, kPinLightOn, 5.93f}, {0, 0, 0x98AAA6C3u, kPinLightOn, 6.40f}, {0, 0, 0x739B6F76u, kPinLightOn, 6.87f}, {0, 0, 0x226EA07Bu, kPinLightOn, 7.30f}, {0, 0, 0xECBFCC7Bu, kPinLightOn, 7.93f}, {0, 0, 0x13256079u, kPinLightOn, 8.43f},
        {0, 0, 0x17A52A19u, kPinSilence, 10.f, 2000}}, {}, true},
    {"self_destruct", 0x50F19E3Eu, {}, 0, 0, 0, {{0, 0, 0x822C31F2u, kPinPlay}, {0, 0, 0xE7224F08u, kPinPlay, 14.27f, 2000}, {0, 0, 0xA60EDB64u, kPinLightOn, 14.27f}}, {}, true},
    {"self_destruct", 0x18B644E9u, {}, 0, 0, 0, {{0, 0, 0x445A8259u, kPinPlay}, {0, 0, 0xECD964D3u, kPinPlay, 14.27f, 2000}, {0, 0, 0x38B033C7u, kPinLightOn, 14.27f}}, {}, true},
    {"self_destruct", 0x0349DBE1u, {}, 0, 0, 0, {{0, 0, 0xCBDA5D3Bu, kPinPlay}}, {}, true},
    {"self_destruct", 0xCE47AE12u, {}, 0, 0, 0, {{0, 0, 0x480C7570u, kPinPlay}}, {}, true},
};
// Animations that are one track of a scene whose other tracks move the device, bound to it by the scene alone: a part of it started by itself does not move.
// The scene runs here for those tracks. The partner's body plays the animation itself, as every other: given it by the scene it hung upside down and torn. Nothing the scene says reaches this machine's script for so long.
struct SceneOfCommand { uint32_t command, scene, quietMs; };
// The revolver of mission 6 is drawn only while its scene runs: shown and attached by its pins alone the hand stayed empty.
constexpr SceneOfCommand kSceneOf[] = {{0xDE8F2077u, 0x17A52A19u, 12500}, {0xD774342Eu, 0x8DDF41B7u, 8000}};
inline const SceneOfCommand* SceneInstead(uint32_t command) { for (const auto& s : kSceneOf) if (command && s.command == command) return &s; return nullptr; }
// Scenes started here with the partner's animation, for the beat that starts them once more (beat_relay.cpp RunSteps). Read without a lock.
struct Raised {
    static constexpr unsigned kMost = 8; std::atomic<uint64_t> scene[kMost]{}; std::atomic<unsigned> next{0};
    void Add(uint32_t leaf, uint32_t parent) { if (!Has(leaf, parent)) scene[next++ % kMost] = uint64_t(leaf) << 32 | parent; }
    bool Has(uint32_t leaf, uint32_t parent) const { if (!leaf) return false; for (const auto& s : scene) if (s.load() == (uint64_t(leaf) << 32 | parent)) return true; return false; }
    void Clear() { for (auto& s : scene) s = 0; }
};
// The first row for the animation at this path (itself last).
inline const CueParts* PartsOf(const uint32_t* ids, unsigned count) {
    if (!ids || count < 2) return nullptr;
    for (const auto& c : kCueParts) if (c.command == ids[count - 1] && (!c.within[0] || ids[count - 2] == c.within[0]) && (!c.within[1] || (count > 2 && ids[count - 3] == c.within[1]))) return &c;
    return nullptr;
}

enum class Stage : uint8_t { None, Intro, Pull, Crank, Quit };
struct Match { const Device* device = nullptr; Stage stage = Stage::None; unsigned depth = 0; };   // depth: ids of the path that name the device
inline Match Find(const uint32_t* ids, unsigned count) {
    if (!ids || count < 3) return {};
    const uint32_t leaf = ids[count - 1];
    if (leaf == kMain || leaf == kQuit) {
        for (const auto& d : kDevices) if (d.grab == ids[count - 2]) return {&d, leaf == kMain ? Stage::Pull : Stage::Quit, count - 2};
        return {};
    }
    for (const auto& d : kDevices) if (d.intro && d.intro == leaf) return {&d, Stage::Intro, count - 1};
    if (leaf == kCrankBody) for (const auto& d : kDevices) if (d.grab == 0x11C0943Fu) return {&d, Stage::Crank, count - 1};
    return {};
}
// The script pair of an entity `tail` below the first `depth` ids of a path.
inline bool PairAt(const uint32_t* ids, unsigned depth, uint32_t a, uint32_t b, uint32_t pair[2]) {
    uint32_t p[66]; if (!ids || !depth || depth > 64) return false;
    for (unsigned i = 0; i < depth; ++i) p[i] = ids[i];
    unsigned n = depth; if (a) p[n++] = a; p[n++] = b;
    return trigger_policy::PathPair(p, n, pair);
}

// Completed pulls of a crank, read off its time: .75 -> 1.35 is a pull, back to .75, three times; the third goes on to 2.45.
struct Pulls {
    unsigned count = 0; bool armed = true;
    bool Step(float t) {       // true: one more is complete
        if (t <= .95f) armed = true;
        if (!armed || t < 1.25f) return false;
        armed = false; if (count >= 3) return false;
        ++count; return true;
    }
};
// How a stage ended: let go before the commit, everything goes back to rest; else it runs to its end.
enum class End : uint8_t { Rest, Complete };
// A committed lever runs on to its end by its own clock when its user's body is already done with it (.9 s of it); so do its parts here.
constexpr uint32_t kRunOnMs = 1500;
inline float RunOn(const Device& d, Stage s, float last, uint32_t sinceMs) {      // the time to show, < 0: nothing more to show
    if (!d.stops || s != Stage::Pull || last < d.commit || last >= d.final || sinceMs >= kRunOnMs) return -1;
    const float t = last + sinceMs / 1000.f; return t < d.final ? t : -1;
}
inline End EndOf(Stage s, const Device& d, float last) { return s != Stage::Quit && last >= (s == Stage::Crank ? kCrankCommit : d.commit) ? End::Complete : End::Rest; }

// This machine's own player at a device: from its press on the device's prompt until the animations that follow are over. The
// partner's tool and stages stay off that device meanwhile: they would keep the answers this player's script waits for (the
// jack's first animation hangs on its tool's "attached").
constexpr uint32_t kOwnStartMs = 8000, kOwnGapMs = 1200;      // from the press to the first animation; between two of them
// The prompt is not always in the device's own instance. A door package has one prompt for both its sides (USE_PanelIcon) and the keypad, the
// lever and the card reader lie in its mechanisms; a hack box and a terminal carry their keypad a level below their icon. Until 0.10.14 such a
// press was nobody's device: the partner kept the hacking tool, whose "shown" and "attached" the own player's script waits for before its
// first animation, and a press while the partner hacked the same panel held this player in an interaction that never began.
constexpr uint32_t kUseIcon = 0x447656CDu, kPanelIcon = 0x4A4F83D5u;      // UI_Icon_1 of Gameplay/Use; USE_PanelIcon of Door_Package
// ... and a Gameplay/Use is a prompt in a wrapper: it lies one level BELOW its device (save stations, cutting panels, fuse boxes). Until 0.10.23 such a
// press was compared with the wrapper and was nobody's either: the partner's copy kept the keycard, the own script's "attached" was swallowed, and the
// save station stayed off for good on the machine of whoever pressed second. Only that very device:
// a Use that stands in a room serves nothing else of the room. A wall console's prompts serve its mechanisms' devices, a generator's its lever.
constexpr uint32_t kWallIcons[] = {0xA4126B28u, 0xD95EAF5Au}, kGeneratorUses[] = {0x65FD8C1Cu, 0xA887855Fu, 0x5190CE31u};
template<unsigned N> bool AnyOf(const uint32_t (&list)[N], uint32_t id) { for (const uint32_t x : list) if (x == id) return true; return false; }
struct OwnUse {
    uint32_t parent = 0, at = 0; bool played = false;
    uint32_t ids[64]{}; unsigned depth = 0, below = 0;                    // the instance the prompt serves, and how far below it a device may lie
    void Press(uint32_t p, uint32_t now) { parent = p; at = now; played = false; depth = below = 0; }
    // `icon`: the path of the prompt pressed, itself last.
    void Scope(const uint32_t* icon, unsigned count) {
        depth = below = 0; if (count < 3 || count > 64) return;
        const uint32_t leaf = icon[count - 1], wrapper = icon[count - 2]; const bool use = leaf == kUseIcon;
        depth = use ? count - 2 : count - 1;
        below = !use ? AnyOf(kWallIcons, leaf) ? 2 : 1 : wrapper == kPanelIcon ? 3 : AnyOf(kGeneratorUses, wrapper) ? 1 : 0;
        for (unsigned i = 0; i < depth; ++i) ids[i] = icon[i]; }
    // The device instance `d` (its path) is what that prompt is for.
    bool Covers(const uint32_t* d, unsigned n) const {
        if (!parent || !depth || !d || n < depth || n - depth > below) return false;
        for (unsigned i = 0; i < depth; ++i) if (ids[i] != d[i]) return false;
        return true; }
    void Step(bool playing, uint32_t now) {
        if (!parent) return;
        if (playing) { played = true; at = now; }
        else if (int32_t(now - at) >= int32_t(played ? kOwnGapMs : kOwnStartMs)) *this = {};
    }
    bool Uses(uint32_t p) const { return parent && parent == p; }
};
// What may start: never at a device this machine's own player uses (its own script plays the sound), and what was started last, so that a
// use that is cut short ends it.
struct Playing {
    uint32_t leaf = 0, parent = 0;
    bool Start(uint32_t l, uint32_t p, const OwnUse& own) { if (!l || !p || own.Uses(p)) return false; leaf = l; parent = p; return true; }
    uint32_t Cut(uint32_t p) { const uint32_t l = p && parent == p ? leaf : 0; if (l) leaf = parent = 0; return l; }      // the sound to stop
    void Forget(uint32_t p) { if (p && parent == p) leaf = parent = 0; }                                              // it is its new user's
};
struct Hold {
    const Device* device = nullptr; Stage stage = Stage::None; uint32_t parent = 0, endAt = 0; float last = -1; bool prepared = false, committed = false;
    uint8_t sounded = 0;                      // bits of device->sounds: each once from the first stage to the end of the use
    bool On(const Device* d, uint32_t p) const { return device && device == d && parent == p; }
    // A device's next stage follows its last within kEndMs.
    void Begin(const Device* d, uint32_t p, Stage s) { if (!On(d, p)) *this = {}; device = d; parent = p; stage = s; endAt = 0; last = -1; }
    void Ended(uint32_t now) { if (device && !endAt) endAt = now ? now : 1; }
    bool Due(uint32_t now) const { return device && endAt && int32_t(now - endAt) >= int32_t(kEndMs); }
    bool Commit() { if (committed || stage != Stage::Pull || last < device->commit) return false; committed = true; return true; }
    bool Timed() const { return stage == Stage::Pull || stage == Stage::Crank; }
    // The sound that is due now, 0: none (asked until none is left). A crank's hang on its pulls (Lights), not on this. A user who eases
    // the lever back and pulls on hears it once: the bit is set when it is given out.
    uint32_t SoundDue() {
        if (!device || stage == Stage::None || stage == Stage::Crank || stage == Stage::Quit) return 0;
        for (unsigned i = 0; i < kSounds; ++i) {
            const auto& s = device->sounds[i];
            if (!s.leaf || (sounded >> i & 1) || (s.at > 0 && (stage != Stage::Pull || last < s.at))) continue;
            sounded |= uint8_t(1u << i); return s.leaf;
        }
        return 0;
    }
};
}  // namespace aimp::device_stages