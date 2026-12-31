#pragma once
// The last scene of the campaign for two (BSP_TORRENS, M34_Pt01_1; [net] ending_together). Both players' scripts play it at the same time, each for its own player: the Alien
// walks the player backwards through the ship, and each step waits for a press (three times back, left, right, and the button at last). Two clocks run in it, the Alien's
// and the player's; the player's stands still at an open prompt. Behind by 2 to 6 s it is over, and the button has 3 s:
//   up to 16 s     the scene is given up, and its player stands there free, with the Alien, while the partner's goes on to the film (twin end_client_misses)
//   later          the Alien kills "the player", the screen fades to black, CMD_Die. The friend's own kill has no effect, for its health is the host's; the black stays
// So with two players:
//   - a prompt that one of them has passed is passed for the other too: its own controller is given the press.
//   - whoever is late waits for the partner's press instead of failing. Both late at the same prompt: that is the game's own end of it, the host says so for both, both see the
//     Alien's kill, and then it is the game over of both ([net] host_death_rejoin): the host's last save, the start of this short mission.
//   - alone, or when the partner's game is gone, it is the game's own scene.
//   END1  either player -> the other, reliable: how far its scene is. A state, sent when it changes.
// Then come the end film and the credits. The credits set the state of a game over (session +8 = 5), and until 0.10.37 the host's mod took them for its player's death: three
// seconds into the credits it loaded the last save, with the friend, for everybody who had [net] spectate on (the same twin). Credits() is what it asks now.
// No engine here. Unit test: tools/test_ending.cpp.
#include <cstdint>
#include <cstring>

namespace aimp::ending {
constexpr uint32_t kParent = 0xC50AA89Bu;                        // M34_Pt01_1
constexpr uint32_t kScene = 0xF63A571Eu;                         // ANIM_PlayerFinalScene
constexpr uint32_t kStarted = 0xFBB3171Du;
enum class Hand : uint8_t { None = 0, Down, Left, Right, Use };
struct Prompt { uint32_t key; Hand hand; };                      // outputs of the scene that open a prompt: d2, d4, d5, l1, r1, button_pressed
constexpr Prompt kPrompts[] = {{0xD6D447C4u, Hand::Down}, {0x911EF57Au, Hand::Down}, {0xC460F051u, Hand::Down}, {0x77C0AE1Fu, Hand::Left}, {0xA3E52435u, Hand::Right}, {0xDA2C2A4Fu, Hand::Use}};
constexpr unsigned kCount = sizeof(kPrompts) / sizeof(kPrompts[0]);
inline Hand HandOf(uint32_t key) { for (const auto& p : kPrompts) if (p.key == key) return p.hand; return Hand::None; }
// The two prompt controllers (PCA_Multitrack_Controller): the one of the whole scene and "final button press". Inside each: `resume`.triggered is a prompt that has been passed.
constexpr uint32_t kControllers[2] = {0xCAEBA17Du, 0xC006343Eu};
constexpr uint32_t kResume = 0x3EA0D65Fu, kTriggered = 0x0FF02876u;
constexpr uint32_t kSetTrue = 0x5EB0E648u, kSetFalse = 0xD2B3CC2Bu, kPin2 = 0x79062CEBu, kAll = 0xBB997FA7u;      // LogicAll_3.Pin2: the button
// LogicSwitch_5 / _6 / _4: true while the stick is held that way.
inline uint32_t SwitchOf(Hand h) { return h == Hand::Down ? 0x37B5363Fu : h == Hand::Left ? 0xA5DBEB9Eu : h == Hand::Right ? 0xD287B853u : 0u; }
// Late: FloatGreaterThanOrEqual_1.on_true, with every look of the Alien's clock; TriggerDelay_1.delayed_trigger, once, 3 s after the button's prompt.
constexpr uint32_t kBehind = 0x74EDD6D1u, kOnTrue = 0x91D86A0Du, kButtonLate = 0xD7022774u, kDelayed = 0x3BC00EC4u;
// The kill's animation of the player is over (kill_fp_front_1.finished): black for good, and CMD_Die.
constexpr uint32_t kKill = 0x2CE4BBD5u, kFinished = 0xFE677987u;
constexpr uint32_t kFilm = 0xAFD50BF8u, kFilmEnd = 0x49B5096Du;  // MoviePlyr_EndCutscene.end: the credits begin
inline bool Candidate(uint32_t leaf, uint32_t key) {
    switch (leaf) {
    case kScene: return key == kStarted || HandOf(key) != Hand::None;
    case kResume: return key == kTriggered;
    case kBehind: return key == kOnTrue;
    case kButtonLate: return key == kDelayed;
    case kKill: return key == kFinished;
    case kFilm: return key == kFilmEnd;
    default: return false; } }

constexpr uint32_t Magic = 0x31444E45u;      // "END1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 12;
struct State {
    bool running = false, late = false, over = false;      // in the scene; late at its open prompt; over: the host's word that both are
    uint8_t opened = 0, passed = 0;                       // prompts of this scene
    bool operator==(const State& o) const { return running == o.running && late == o.late && over == o.over && opened == o.opened && passed == o.passed; } };
inline unsigned Encode(const State& s, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes) return 0;
    const uint32_t words[3] = {Magic, uint32_t(Version) | uint32_t(s.running) << 8 | uint32_t(s.late) << 9 | uint32_t(s.over) << 10, uint32_t(s.opened) | uint32_t(s.passed) << 8};
    std::memcpy(out, words, Bytes); return Bytes; }
inline bool Decode(const uint8_t* in, unsigned size, State& out) {
    uint32_t w[3]; if (!in || size != Bytes) return false;
    std::memcpy(w, in, Bytes); if (w[0] != Magic || (w[1] & 0xFF) != Version || w[1] >> 11 || w[2] >> 16) return false;
    State s; s.running = w[1] >> 8 & 1; s.late = w[1] >> 9 & 1; s.over = w[1] >> 10 & 1; s.opened = uint8_t(w[2]); s.passed = uint8_t(w[2] >> 8);
    if (s.passed > s.opened || s.opened > kCount) return false;
    out = s; return true; }

// kPatienceMs: a prompt waits so long before its player counts as late. The two clocks' distance alone is no measure for two: it stays after a prompt somebody else has passed,
// and the next one would be late as it opens. kEverMs: the Alien's clock stands still after 32 s and asks no more.
constexpr uint32_t kPressEveryMs = 200, kLetGoMs = 350, kPatienceMs = 5000, kEverMs = 12000;
struct Policy {
    enum class Do : uint8_t { None, Press, LetGo, Over };
    State own, mate; Hand hands[kCount]{}; bool button = false; uint32_t openedAt = 0, pressedAt = 0, passedAt = 0; Hand held = Hand::None;      // held: the switch this mod has set
    uint32_t helped = 0, waited = 0; bool credits = false, told = false;
    void NewLoad() { *this = {}; }
    void Begin() { own = {}; own.running = true; button = told = false; pressedAt = 0; }
    void Open(Hand h, uint32_t now) { if (!own.running || own.opened >= kCount) return; hands[own.opened++] = h; own.late = false; pressedAt = 0; openedAt = now; }
    void Passed(uint32_t now) { if (!own.running || own.passed == own.opened) return; own.passed = own.opened; own.late = false; button = false; passedAt = now ? now : 1; }
    Hand Waits() const { return own.running && own.passed < own.opened ? hands[own.opened - 1] : Hand::None; }
    // The game's own word that this player is too late. True: it runs. once: the button's clock, which does not ask again.
    bool Late(bool together, bool once, uint32_t now) {
        if (!together || own.over) return true;
        if (Waits() == Hand::None || (!once && uint32_t(now - openedAt) < kPatienceMs)) return false;
        if (!own.late) { own.late = true; ++waited; }
        button |= once; return false; }
    // The own player's kill is over. together: nobody dies of it, the host makes the game over of both.
    bool Dies(bool together) const { return !together || !own.over; }
    // Every frame. hand: for Press and LetGo.
    Do Step(bool together, bool host, uint32_t now, Hand& hand) {
        hand = Hand::None;
        if (held != Hand::None && passedAt && uint32_t(now - passedAt) >= kLetGoMs) { hand = held; held = Hand::None; return Do::LetGo; }
        if (!own.running) return Do::None;
        const Hand open = Waits();
        if (own.over) { if (told) return Do::None; told = true; return Do::Over; }
        if (open == Hand::None) return Do::None;
        if (!together) {                                  // the partner's game is gone: what was kept back of the script's own runs now
            if (!button) return Do::None;
            button = false; own.over = told = true; return Do::Over; }
        if (!own.late && uint32_t(now - openedAt) >= kEverMs) { own.late = true; ++waited; }
        // The partner has passed it, or is not in this scene at all (nobody is there to save this player): the press is given.
        if (mate.passed >= own.opened || (own.late && !mate.running)) {
            if (pressedAt && uint32_t(now - pressedAt) < kPressEveryMs) return Do::None;
            if (!pressedAt) ++helped;
            pressedAt = now ? now : 1; if (open != Hand::Use) held = open;
            hand = open; return Do::Press; }
        if (host && own.late && mate.late && mate.opened == own.opened) { own.over = told = true; return Do::Over; }
        return Do::None; }
    void Hear(const State& s, bool host) { mate = s; if (!host && s.over && own.running) own.over = true; } };
}  // namespace aimp::ending