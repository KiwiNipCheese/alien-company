#pragma once
#include <cstdint>

// Authored animations of the other player on its copy that are no traversal (full_player_traversal.h): keypads, the hacking
// tool, save terminals, levers, rewire boxes, story pickups. The level's own CMD_PlayAnimation of the same script pair is
// started on the copy; nothing is catalogued. The decisions, without the engine.
namespace aimp::world_animation {

// Leaves another system plays on both bodies: hiding (Enter/Idle/Exit: player_hiding_native.cpp), and every kill, grab and
// egg attack (the paired channels, HKL1). Ids are per composite definition, the same in every level.
constexpr uint32_t kOwnedElsewhere[] = {
    0x99446DBBu, 0x63C31255u, 0x4B140314u,                                                         // Hiding_logic intro / Idle / outro
    0x3CF6B536u, 0x63765EF9u, 0xB46BA55Cu, 0x8DDA548Au, 0x0860D7B8u, 0x90B415FFu, 0xC26471EAu, 0xCFA0720Cu,
    0x99F69EF1u, 0xB5B56238u,                                                                      // Hiding_logic kills, android drag-out
    0x504DBF4Du, 0x646B9D77u, 0xE9BC8D6Fu, 0xC2CEA2E9u, 0xAE164014u, 0x59AA0C1Au,                  // vent_y075 grabs
    0x089233D8u, 0xE972E05Eu,                                                                      // floor vent grab
    0x1E890FBBu, 0x463BBFB7u, 0x65BFCC17u, 0xDC01DAF5u, 0x938F3D12u, 0x1B3765A3u, 0x664B2A51u, 0x20320A6Bu,   // vent kill traps
    0xEEEB92F1u, 0x030332CDu, 0x7E38D57Du, 0x8D551350u, 0x10D6CCB1u, 0x2CE4BBD5u,                  // eggs, epilogue
};
inline bool OwnedElsewhere(uint32_t leaf);
// Does what a body plays keep it out of reach of an ordinary death: a hiding place (its climb in and out too), or a kill the level's script plays itself?
// Not the animation of a device: until 0.10.23 any command counted, and a lethal blow to a player with its card in a save station was a real death.
// request +34: two script pairs, command and actor.
// Nor, since 0.10.28, a kill whose script plays to its end and then deals the blow with a CMD_Die of its own: the ceiling vent's trap (the friend
// died for real under Ceiling_W_Vent_3 while its partner was up), the grabs out of a vent and a floor hatch, an egg. Nothing holds their victim afterwards but
// that very command (LetsGoAfterDeath). What stays: a hiding place, and the epilogue, whose story is that death.
constexpr unsigned kHidingLeaves = 13;                 // the first ones of kOwnedElsewhere
constexpr uint32_t kEpilogue[] = {0x10D6CCB1u, 0x2CE4BBD5u, 0x3D5A4178u};      // M34_Pt01: two kills, CMD_Die
constexpr uint32_t kHidingDeaths[] = {0x3A674AF9u, 0x2EE4981Bu};               // Hiding_logic CMD_Die_1 / _2
inline bool StaysADeath(uint32_t leaf) {
    for (unsigned i = 0; i < kHidingLeaves; ++i) if (kOwnedElsewhere[i] == leaf) return true;
    for (const uint32_t l : kEpilogue) if (l == leaf) return true;
    for (const uint32_t l : kHidingDeaths) if (l == leaf) return true;
    return false;
}
// CMD_Die of those kills: VentTraversalMarker, _6M, _9m, _Backstage; vent_y075 (three); Door_floor_vent_logic; Alien_egg_logic.
constexpr uint32_t kScriptDeaths[] = {0x5FCE904Au, 0x359366C9u, 0xE543F675u, 0x26EC2174u, 0x2D930FE2u, 0x82E41E6Fu, 0x13549841u, 0x13AF0FAEu, 0x1576AAF9u};
inline bool ScriptDeath(uint32_t leaf) { for (const uint32_t l : kScriptDeaths) if (l == leaf) return true; return false; }
inline bool ScriptKill(uint32_t leaf) { return ScriptDeath(leaf) || (OwnedElsewhere(leaf) && !StaysADeath(leaf)); }
template<class ReadWord> bool PlaysHidingOrKill(uintptr_t body, ReadWord word) {
    for (unsigned i = 0; i < 2; ++i)
        if (const auto request = body ? word(body + 0x3570 + 4 * i) : 0) if (StaysADeath(word(request + 0x34)) || StaysADeath(word(request + 0x3C))) return true;
    return false;
}
// The request of such a kill in the body's hands (current first); 0: none.
template<class ReadWord> uintptr_t PlaysScriptKill(uintptr_t body, ReadWord word) {
    for (unsigned i = 0; i < 2; ++i)
        if (const uintptr_t request = body ? word(body + 0x3570 + 4 * i) : 0) if (ScriptKill(word(request + 0x34)) || ScriptKill(word(request + 0x3C))) return request;
    return 0;
}
inline bool OwnedElsewhere(uint32_t leaf) {
    for (const uint32_t l : kOwnedElsewhere) if (l == leaf) return true;
    return false;
}

// The source: when the animation its player was given is over. The player's current action is the authored one while it
// plays; an intro and the loop behind it can leave one update between them.
// The command processor of a character lies in its body (+3570): the request it plays now, the next one, ..., its body at +34 (277990,
// 279150). Only that last word names it. Until 0.10.10 the first words of the two bodies had to be equal too, taken for a vtable: they
// are both 0 while neither plays anything, so every ladder step and animation of the partner was refused ("copy_identity_unbound")
// while this machine's own player was in one of its own (HAB_AIRPORT ladder 4 with both on it).
// 0: `own` is not the processor of `local`, or the copy has none there.
template<class ReadWord> uintptr_t ProcessorOnCopy(uintptr_t local, uintptr_t own, uintptr_t copy, ReadWord word) {
    if (!local || !copy || own <= local || own - local > 0x8000 || word(own + 0x34) != local) return 0;
    const uintptr_t on = copy + (own - local);
    return word(on + 0x34) == copy ? on : 0;
}
// The processor a command for the copy is always sent to. A command can carry a player of its own (its interface's +4C: the generator
// cranks, whose animation a scene plays) and then ignores the actor its message names (130340), so naming the copy's own script identity
// is not enough: in the four levels that have one, the friend's crank pulled the host's player 20 m to the generator and held it
// there (ENG_REACTORCORE). `identity`: what that identity resolves to, 0 without one; `own`: this player's. 0: skip.
template<class ReadWord> uintptr_t ProcessorForCopy(uintptr_t local, uintptr_t own, uintptr_t copy, uintptr_t identity, ReadWord word) {
    if (identity && copy && copy != local && word(identity + 0x34) == copy) return identity;
    return ProcessorOnCopy(local, own, copy, word);
}
// The command requests of a body: the one it plays (+3570) and the next (+3574), each with the two script pairs it was made for
// (request +34: command and actor). Read before and after a start for the copy, on the one thread that makes it.
struct Requests { uintptr_t at[2]{}; uint32_t pairs[2][4]{}; };
template<class ReadWord> Requests RequestsOf(uintptr_t body, ReadWord word) {
    Requests r;
    for (unsigned i = 0; i < 2; ++i) if ((r.at[i] = body ? word(body + 0x3570 + 4 * i) : 0) != 0)
        for (unsigned k = 0; k < 4; ++k) r.pairs[i][k] = word(r.at[i] + 0x34 + 4 * k);
    return r;
}
// The request that start left on this machine's own player: new in its slot and made for that very command. 0: none. One the player had
// before, or one for anything else, is its own and never touched.
inline uintptr_t Strayed(const Requests& before, const Requests& after, uint32_t leaf, uint32_t parent) {
    for (unsigned i = 0; i < 2; ++i) {
        const auto* p = after.pairs[i];
        if (!after.at[i] || !((p[0] == leaf && p[1] == parent) || (p[2] == leaf && p[3] == parent))) continue;
        bool had = false;
        for (unsigned k = 0; k < 2; ++k) {
            bool same = before.at[k] == after.at[i];
            for (unsigned n = 0; n < 4; ++n) same = same && before.pairs[k][n] == p[n];
            had = had || same;
        }
        if (!had) return after.at[i];
    }
    return 0;
}
// One command of the level, two bodies on it: the copy plays it (its outputs are muted here) and this machine's own player starts the same
// one. From then on the outputs must count, for this player: but the copy's request ends too, and its end ran this player's script (camera
// off, "level_is_pulled") while its own animation was still going. A request says everything through 530640, with pointers into itself:
// its command (+3C, the receiver) and its actor (+34; 277AD0, 277B00, 277BB0, 277A90, 286010), so its events are told from the own player's
// even where the copy has no script identity and both name the same actor. Every event of the copy's request is dropped from the moment the
// own player starts the command. Its last one (4 ended, 9 dropped from the queue) also takes the actor off the command's list (12C5C0: vt+98,
// one entry per start), or the command counted as in use for good: that one entry is taken back when the copy is through (Release).
constexpr uint32_t kRequestCommand = 0x3C;
inline bool EndsRequest(uint32_t type) { return (type & 0x100000u) && (uint16_t(type) == 4 || uint16_t(type) == 9); }
struct TakenCommand {
    uintptr_t request = 0; uint32_t leaf = 0, parent = 0; bool ended = false; uint32_t taken = 0, dropped = 0;
    void Take(uintptr_t r, uint32_t l, uint32_t p) { if (!r || (request == r && leaf == l && parent == p)) return; request = r; leaf = l; parent = p; ended = false; ++taken; }
    // `receiver`: the address the event was posted with, `pair` what stands there (the slot is used again by the body's next request).
    bool Drops(uintptr_t receiver, const uint32_t pair[2], uint32_t type) {
        if (!request || receiver != request + kRequestCommand || pair[0] != leaf || pair[1] != parent) return false;
        ended = ended || EndsRequest(type); ++dropped; return true;
    }
    bool Release() { const bool unbind = request && ended; request = 0; leaf = parent = 0; ended = false; return unbind; }      // true: take the copy's entry off
};
// The other way round, own player first: the copy is left standing (own_player_uses_it) wherever that is safe. Not in SCI_ANDROIDLAB's lift
// shaft (M21_Pt01/CMD_PlayAnimation_35, tools/trigger-manifest/together.py): the scene takes the ladder both hang on, so a copy without the animation
// fell down the shaft, and the host decides its owner's death. There the copy joins the command: what its request says
// is dropped from its first event on, in the start already, when only the body's two request places are known (body+3580/+36D0).
constexpr bool PlaysForBoth(uint32_t leaf, uint32_t parent) { return leaf == 0x08842F08u && parent == 0x30B2F915u; }
// Host first, the friend's machine had it over after 16 ms, before its own player was in the scene, and the copy hung over the shaft: begun again while its owner is still in it.
constexpr uint32_t kBeginAgainMs = 300, kEndedEarlyMs = 1500; constexpr unsigned kBeginAgainMost = 6, kZoneAgainMost = 16;
// An animation in a Zone of the level that only its user's press (or the scene the press begins) loads: on the other machine it is not in memory. The engine takes the
// command, ends it after some 100 ms and calls that finished; the partner stood there with its arms down (mission 6: revolver, hacking tool).
// The Zone is asked for here with the partner's cue, by the level's own pin, and let go with its end; what it says ("loaded" binds this machine's player and begins the
// scene) stays unsaid. 17A4F0, which loads one animation, refuses these ("already has a secondary zone").
// These are the ones a player is in alone; the others are asked for by boxes that fire for both, or belong to scenes both are in.
// unloads: its script takes back an unload before it asks, and asks for one at the end.
struct SceneZone { uint32_t command, zone; bool unloads = false; };
constexpr SceneZone kSceneZones[] = {{0xD774342Eu, 0x54F15958u, true}, {0x2D6DB9DAu, 0x4D7B3A36u},      // mission 6: the revolver, the hacking tool repaired at the workbench
    {0x54A93D11u, 0x5345D470u}, {0x699E1CA0u, 0x77294361u}, {0x162181D9u, 0x8D00965Bu}};           // the cutting tool (mission 12) and its two canisters (14, 25)
constexpr uint32_t ZoneOf(uint32_t command) { for (const auto& z : kSceneZones) if (command && z.command == command) return z.zone; return 0; }
constexpr bool ZoneUnloads(uint32_t zone) { for (const auto& z : kSceneZones) if (z.zone == zone) return z.unloads; return false; }
constexpr uint32_t kPinZoneLoad = 0x7A82F2D5u, kPinZoneLetGo = 0x041C84A8u, kPinZoneUnload = 0x47FA07E5u, kPinZoneKeep = 0x164615C7u;
constexpr uint32_t kZoneWaitMs = 150, kZoneQuietMs = 15000, kZoneOverMs = 1000;      // before the first start; its words are kept back so long; after the animation's end
struct BeginAgain {
    uint32_t at = 0; unsigned tries = 0; uint16_t serial = 0;
    void Ended(uint16_t of, uint32_t playedMs, uint32_t now, unsigned most = kBeginAgainMost) { if (of != serial) { serial = of; tries = 0; } at = playedMs < kEndedEarlyMs && tries < most ? now | 1u : 0; }
    // True once per try: `of`, its owner's animation, is still going on.
    bool Due(uint16_t of, uint32_t now) { if (!at || of != serial || uint32_t(now - at) < kBeginAgainMs) return false; at = 0; ++tries; return true; }
};
constexpr uint32_t kRequestPlaces[2] = {0x3580, 0x36D0};
inline bool JoinDrops(uintptr_t body, uintptr_t receiver) {
    return body && (receiver == body + kRequestPlaces[0] + kRequestCommand || receiver == body + kRequestPlaces[1] + kRequestCommand); }
// How long a cue the copy cannot start yet is kept. A vent's climb (enter_vent) keeps its command for about 2.3 s: a partner close behind
// this machine's own player waits for that, and drops the cue by itself when its owner is through (a newer one stands there).
constexpr uint32_t kEnterVent = 0xBB66ADCCu, kCueWaitMs = 1500, kVentWaitMs = 3000;
inline uint32_t CueWaitMs(uint32_t leaf, bool ownPlayerUsesIt) { return ownPlayerUsesIt && leaf == kEnterVent ? kVentWaitMs : kCueWaitMs; }

constexpr uint32_t kGapMs = 150, kNeverSeenMs = 2500;
struct Playing {
    bool active = false, seen = false; uint32_t startedAt = 0, lastSeen = 0;
    void Start(uint32_t now) { *this = {true, false, now, now}; }
    // True once, when it is over.
    bool Step(bool authoredAction, uint32_t now) {
        if (!active) return false;
        if (authoredAction) { seen = true; lastSeen = now; return false; }
        if (seen ? uint32_t(now - lastSeen) < kGapMs : uint32_t(now - startedAt) < kNeverSeenMs) return false;
        active = false; return true;
    }
};

// The receiver: where the copy's animation stands. Its owner says where its own does (TraversalCue::time, with every movement
// sample): a lever follows the stick, a save terminal its script, a cutscene track its scene, and none of that runs here. The
// copy goes on at the owner's pace between two samples; a jump (a new loop, a late start) is taken at once.
constexpr uint32_t kFollowAheadMs = 250;
constexpr float kFollowJumpS = .6f, kFollowBackS = .3f, kFollowRateMax = 3.f, kFollowOwnClockS = .45f;
struct Follow {
    bool any = false; uint32_t sequence = 0, at = 0; float time = 0, rate = 0, shown = 0;
    void Reset() { *this = {}; }
    void Sample(uint32_t seq, float t, uint32_t now) {
        if (t < 0 || (any && seq == sequence)) return;
        if (!any) { any = true; shown = t; rate = 1; }
        else {
            const uint32_t dt = now - at; const float r = dt ? (t - time) * 1000.f / float(dt) : rate;
            rate = r < -kFollowRateMax || r > kFollowRateMax ? 0 : rate + (r - rate) * .5f;
        }
        sequence = seq; time = t; at = now;
    }
    float Show(uint32_t now) {
        const uint32_t age = now - at; const float target = time + rate * float(age < kFollowAheadMs ? age : kFollowAheadMs) / 1000.f;
        const float off = target - shown;
        shown = off > kFollowJumpS || off < -kFollowBackS ? target : shown + off * .5f;
        if (shown < 0) shown = 0;
        return shown;
    }
};

// The device's tool in the copy's hand. A keycard, the hacking device or the cutting torch is no equipment: the device's own
// script attaches a prop to "the player" (a CharacterAttachmentNode whose character is a VariableThePlayer of that instance)
// and shows it, for that one use. On the other machine only the animation played. The archetypes that do it in every level
// (exports of all session levels); ids are per composite definition, the same in every level, and the node, its
// player and its prop sit in the same instance as the animation, so the cue's parent names them.
constexpr uint32_t kPinAttach = 0xF4938B08u, kPinDetach = 0xE68672EBu, kPinShow = 0xED66A970u, kPinHide = 0x463C7758u;
constexpr uint32_t kOutAttached = 0x7A72FE57u, kOutDetached = 0xEFF5E3C1u, kOutHidden = 0xD35FCA90u;
// soundIn, soundOut: the device's own Sound entities for the tool going in and coming out (3D; device_stages.h Sound says why they are
// started here). A save terminal's card: its script starts them from the card's "shown" (muted here) and from the end of the save.
// inAt, outAt: an item that lies somewhere until the hand has it (the flamethrower on its stand), and is let go of before the animation is over: seconds of the
// user's animation (the scene's own times, read from the level); 0: with its start, with its end.
struct PropDevice { const char* name; uint32_t node, character, prop; uint32_t commands[8]; uint32_t soundIn, soundOut; float inAt = 0, outAt = 0; };
constexpr PropDevice kPropDevices[] = {
    {"save_terminal", 0x80DB5E5Au, 0xBE7F21DAu, 0x378A8350u, {0x49F62ECFu}, 0xA93F82BEu, 0xC052AB65u},
    {"keycard_lock", 0xCCBA444Cu, 0x2183521Eu, 0x28FBE98Au, {0x0FFB5016u, 0xA7DE8870u, 0x8F8ED13Du}},
    {"hacking_keypad", 0xDFF3D18Eu, 0x29CD3590u, 0x928A3A9Fu, {0xD1714F82u, 0x73132EE7u, 0xB4675989u, 0xAF2CBF6Fu, 0x4B986D79u, 0xF5EA1020u, 0x4E8A8BECu, 0xCD3366D8u}},
    {"cutting", 0x366DD8EFu, 0xEC00C75Fu, 0x3C2372D0u, {0xB0C7D177u, 0x4CA55259u, 0xB6049D5Du, 0x917763E9u, 0xFFE80D97u}},
    {"door_brace", 0xF6AA10AEu, 0xF94B5036u, 0x4B26C122u, {0xC1480202u}},
    {"fuse_box", 0xB9892BC0u, 0x78188750u, 0x8C84432Bu, {}},      // its animation is every lever's: device_stages.h names it
    {"flamethrower", 0xEEA9A6E8u, 0x64FC2139u, 0xF8E378BAu, {0x7DEB00C2u, 0x830A9A37u, 0x00E55E25u}, 0, 0, 0.60f, 5.48f},      // Flamethrower_stand: PickupAnimation.swap_thrower; its script takes it away as the animation (5.57 s) is over
    // The other weapons that are taken in a scene (Shotgun_Corpse_Pickup, Cattleprod_Door_Pickup; not the boltgun: walking up to it starts the scene for both players, parts_boltgun): the scene's own `attach`; its end hides them, and so does an interruption of it.
    {"shotgun", 0x5CBD3781u, 0x3F2F70A8u, 0xF42127FCu, {0x3CA297CBu}, 0, 0, 0.53f, 5.57f},
    {"cattleprod", 0x8BBBB08Bu, 0x8D2D9FC9u, 0xAF4FADFAu, {0xEF1E4FF9u}, 0, 0, 3.67f, 7.90f},
    // The first motion tracker (mission 7): its model alone, neither made nor given (device_stages.h shows it): the scene's user gets the real one, the other player its own by the shared gear.
    {"motion_tracker", 0xC791B2FCu, 0xFD32F4C7u, 0x06504DADu, {0xBC53D71Bu}, 0, 0, 0.87f, 7.47f},
    // Mission 6 (TECH_HUB, M06_Pt02): the revolver off the table (CAGEAnimation_1: `attach` at 0.833 s, over at 5.667 s) and the hacking tool that is repaired at the
    // workbench (its scene begins with the tool in the hand).
    {"revolver", 0x12451645u, 0xBA637DFBu, 0xEC77BC96u, {0xD774342Eu}, 0, 0, 0.83f, 5.60f},
    {"hacking_tool_repair", 0xE46F084Eu, 0x7D21AAACu, 0xB2C0128Au, {0x2D6DB9DAu}, 0, 0, 0.05f},
    // The hacking tool's other two parts (SCI_HOSPITALLOWER, SCI_ANDROIDLAB) and the cutting tool off its table (SCI_HUB). NOT the cutting tool that gets a new canister (TECH_RND node 02128811,
    // ENG_REACTORCORE 8A57BC89): attached and shown, awake and with the same state words as on its user's machine, it is not in the hand. Tried without success: shown
    // later, woken first (BB1480C4), attached after that. Their zones are the only ones here with suspend_on_unload that hold the tool itself.
    {"hacking_tool_part_3", 0x247A9715u, 0x68CA3F7Fu, 0xC4E201FAu, {0x22157505u}, 0, 0, 0.05f},
    {"hacking_tool_part_2", 0x1E7BEC03u, 0x7879CEA0u, 0x88691B12u, {0x3702D892u}, 0, 0, 0.05f},
    {"cutting_tool", 0x60A46C18u, 0x6CBD97ADu, 0x2AB4F7F8u, {0x54A93D11u}, 0, 0, 1.0f},
};
inline const PropDevice* PropFor(uint32_t commandLeaf) {
    for (const auto& d : kPropDevices) for (const uint32_t c : d.commands) if (c && c == commandLeaf) return &d;
    return nullptr;
}
inline bool IsTool(uint32_t leaf) {            // the tool entity itself: ids are per composite definition, the same in every level
    for (const auto& d : kPropDevices) if (leaf && d.prop == leaf) return true;
    return false;
}
inline const PropDevice* PropOfNode(uint32_t node) {
    for (const auto& d : kPropDevices) if (node && d.node == node) return &d;
    return nullptr;
}
// One device's prop on the copy. A device plays several animations in a row (a keypad's intro, loop, twists, out): the prop stays
// while the next one of the same instance comes within kPropEndMs. The player's answer is given for kPropAnswerMs after each
// attach or detach is queued (the node reads its character when the queued pin runs). Nothing waits longer than that.
constexpr uint32_t kPropEndMs = 900, kPropAnswerMs = 1500;
// The tail behind a detach. The node reads its player when the queued pin runs, and what it and the prop then say is swallowed; both are over
// with the node's "detached" and the prop's "hidden", at most kPropAnswerMs later. As long as they last the device is not free for this
// machine's own player: its script asks the same VariableThePlayer (the copy would be told to put its weapon away) and waits for the same
// "shown" and "attached". So its press on the device ends them at once.
struct PropTail {
    uintptr_t node = 0, prop = 0; uint32_t parent = 0, at = 0;
    void Begin(uintptr_t n, uintptr_t p, uint32_t of, uint32_t now) { node = n; prop = p; parent = of; at = now; }
    bool Lasts(uint32_t now) const { return node && now - at < kPropAnswerMs; }
    // The queued detach has run by then (it is queued for the next pass): nobody waits for its "detached" any more.
    bool Ran(uint32_t now) const { return now - at >= 250; }
};
// The tool given back at such a press says "detached" and "hidden" once more, for the partner's use. To the script these are the END of a use: a save
// station and a card reader stop their interaction with it, and the reader even unlocks. Swallowed once each, for this long: no use of one's own is
// that short.
constexpr uint32_t kReturnMs = 600;
struct PropHold {
    const PropDevice* device = nullptr; uint32_t parent = 0, endAt = 0; bool in = false;      // in: its way in was heard, its way out not yet
    bool done = false;      // the device was worked to its end (device_stages.h EndOf): no further animation comes that would need the tool
    bool Holds(const PropDevice* d, uint32_t p) const { return device && device == d && parent == p; }
    void Begin(const PropDevice* d, uint32_t p) { device = d; parent = p; endAt = 0; }
    void Next() { endAt = 0; done = false; }
    void Ended(uint32_t now, bool complete = false) { if (device && !endAt) { endAt = now ? now : 1; done = complete; } }
    // With its work done the tool goes at once: it stands still where the animation left it while its user walks away (fuse box).
    bool Due(uint32_t now) const { return device && endAt && (done || int32_t(now - endAt) >= int32_t(kPropEndMs)); }
    void Clear() { *this = {}; }
    // Each way sounds once and they take turns: nothing comes out that did not go in. 0: nothing to start.
    uint32_t SoundIn() { if (!device || in || !device->soundIn) return 0; in = true; return device->soundIn; }
    uint32_t SoundOut() { if (!device || !in) return 0; in = false; return device->soundOut; }
};

// Devices that make their sound with one animation of their user: the animation, and the Sound beside it in the same instance. Their scripts
// start it from the user's own press or screen, which this machine never sees.
struct CueSound { uint32_t command, sound; };
constexpr CueSound kCueSounds[] = {
    {0xC23091D5u, 0x3765714Cu}, {0xD450D3A0u, 0x1A33A734u},      // Terminal_Interaction: ..._boot_up, ..._boot_down
    {0xC5CAB4ACu, 0x0CC16A54u},                                  // Use_Keyboard: Play_Interact_Keyboard
    {0xABCDC492u, 0x271D4F65u},                                  // TinyButton: play_button_push_01
};
inline uint32_t SoundOfCue(uint32_t command) { for (const auto& c : kCueSounds) if (command && c.command == command) return c.sound; return 0; }

// The receiver: what to do with the copy's command after its stop was sent. Retail's smooth stop (285F30 with argument 1) only
// marks the request "ending" (+2C = 3), and 27FC40 then waits for the character's action to report its end. A lever's, a save
// terminal's or any other animation whose time its script drives (ExternalTime) has nobody to drive it on the copy: it never
// ended, its control request kept the body in mode 5 and the copy took no input again (frozen until the
// other player pulled the same lever, which ran the shared time on). State 4 is what the engine itself writes to retire one
// (279150): the queue's next step cancels the action and releases the control (278E90 -> 277310 -> 285FC0).
// A ladder is climbed rung by rung, each its own animation, with a pause between two that its owner reports as an end. The copy
// lets go only when no further one came for kClimbEndMs; stopped at every pause it fell off (ladder_hub).
constexpr uint32_t kClimbEndMs = 900;
struct ClimbEnd {
    uint32_t at = 0;
    void Ended(uint32_t now) { at = now ? now : 1; }
    void Next() { at = 0; }
    bool Due(uint32_t now) { if (!at || int32_t(now - at) < int32_t(kClimbEndMs)) return false; at = 0; return true; }
};
constexpr uint32_t kStopGraceMs = 350, kStopAgainMs = 1000, kRequestEnded = 4;
enum class StopStep : uint8_t { Wait, Retire, SendAgain };
inline StopStep AfterStop(uint32_t sinceStopMs, bool current, uint32_t requestState) {
    if (current) return requestState != kRequestEnded && sinceStopMs >= kStopGraceMs ? StopStep::Retire : StopStep::Wait;
    return sinceStopMs >= kStopAgainMs ? StopStep::SendAgain : StopStep::Wait;   // still queued behind another one
}
// A ladder's script (PCA_Looping) plays a rest as soon as a step is over: `finished` -> start_idle_left or _right, on the marker the step stood on. The owner's
// own rest comes 0.1 to 0.8 s later over the network, and until then nothing held the copy: it fell up to 2 m between two rungs.
// So the copy goes from its step into the same rest by itself. Not after the way on from the top (another marker), nor after a way off.
constexpr uint32_t kRestLeft = 0x3D475EB0u, kRestRight = 0xC866C5C1u;
constexpr bool Rests(uint32_t leaf) { return leaf == kRestLeft || leaf == kRestRight; }
constexpr uint32_t RestAfter(uint32_t step) {
    return step == 0xC1126A4Bu || step == 0x7B080F53u || step == 0x55FE09AEu ? kRestLeft :      // intro_1, FORWARDS_LOOP_B_1, BACKWARDS_LOOP_B_5
        step == 0x49B55D80u || step == 0xEE7C3C52u ? kRestRight : 0;                            // up_right, BACKWARDS_LOOP_A_1
}
}  // namespace aimp::world_animation
