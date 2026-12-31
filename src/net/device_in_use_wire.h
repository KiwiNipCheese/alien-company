#pragma once
#include <cstdint>
#include <cstring>

// One player at a device at a time ([net] device_in_use). While a save station, terminal, keypad, Rewire box, lever, crank, ... holds one
// player, the other one's press on its prompt is refused as the game refuses a full inventory (game/device_in_use.cpp). Pure: no native call.
//   DIU1  either player -> the other: the prompt whose device holds this machine's player, by script pair, the same on both machines. Said
//         again every kSayMs while it does (unreliable) and at every change (reliable). A partner that does not know it drops it
//         (session.cpp: no magic of its own); one that has it switched off says nothing, and then nothing is refused here either.
// It is a statement about now, never a lock: silence for kSilentMs, a use longer than any (kMaxMs), a partner that is down, grabbed or gone
// end it. Both pressing within the link's delay is not decided here: both are in it then, as before, and nobody is thrown out.
namespace aimp::device_in_use {
constexpr uint32_t Magic = 0x31554944u;      // "DIU1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 24;
constexpr uint32_t kSayMs = 250, kSilentMs = 2000;
constexpr uint32_t kBeginMs = 2500;          // from the press to the device's hold on the player: the weapon is put away first
constexpr uint32_t kWaitMs = 10000;          // a prompt that is not known to hold its user: it may still do so this long after the press
constexpr uint32_t kGapMs = 500;             // between two holds of one use (keypad: card, then code)
constexpr uint32_t kStillMs = 3000;          // held by a device that always moves its user, and nothing moves: it is not in use
constexpr uint32_t kDeviceMs = 60000, kScreenMs = 180000;      // the longest use: of a device with animations; of one with a screen to read
constexpr uint32_t kMaxMs = kScreenMs + 5000;                  // the hearer's own end, should the sayer's fail
constexpr float kLeftM = 4.f;                // so far from where it began: the body is no longer at it
struct Key {
    uint32_t leaf = 0, parent = 0;
    bool operator==(const Key& o) const { return leaf == o.leaf && parent == o.parent; }
    explicit operator bool() const { return leaf && parent; }
};
enum class State : uint8_t { Free = 0, Pressed = 1, Held = 2 };
struct Message { State state = State::Free; uint32_t sequence = 0; Key icon; uint32_t ageMs = 0; };
inline bool Valid(const Message& m) { return m.sequence && uint8_t(m.state) <= 2 && (m.state == State::Free || bool(m.icon)); }
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return 0;
    const uint32_t w[6] = {Magic, uint32_t(Version) | uint32_t(m.state) << 8, m.sequence, m.icon.leaf, m.icon.parent, m.ageMs};
    std::memcpy(out, w, Bytes); return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    uint32_t w[6]; out = {}; if (!in || size != Bytes) return false;
    std::memcpy(w, in, Bytes); if (w[0] != Magic || (w[1] & 0xFF) != Version || (w[1] >> 16)) return false;
    Message m; m.state = State(uint8_t(w[1] >> 8)); m.sequence = w[2]; m.icon = {w[3], w[4]}; m.ageMs = w[5];
    if (!Valid(m)) return false;
    out = m; return true;
}

// What this machine's own player is held by.
struct Now {
    bool able = false;            // there, alive, up, and with a partner in the session
    uint32_t interaction = 0;     // the leaf of the Interaction that has its controls (body+427C), 0: none
    bool device = false;          // ... one whose user is always animated (own_interaction.h Device)
    bool authored = false;        // it plays a device's animation
    bool animated = false;        // ... or any command
    float at[3]{};
};
struct Own {
    Key icon; State state = State::Free; uint8_t hold = 0; uint32_t pressedAt = 0, heldAt = 0, onAt = 0, movedAt = 0; float from[3]{}; const char* last = "idle";
    void Clear(const char* why) { const auto w = why; *this = {}; last = w; }
    // `kind`: device_catalog.h hold: 0 left alone, 1 only when the player is seen to be held, 2 its press starts an Interaction.
    void Press(const Key& k, uint8_t kind, uint32_t now) {
        if (!k || !kind) return;
        *this = {}; icon = k; hold = kind; state = State::Pressed; pressedAt = now; last = "pressed";
    }
    void Step(const Now& n, uint32_t now) {
        if (state == State::Free) return;
        if (!n.able) { Clear("not_able"); return; }
        const bool on = n.interaction || n.authored;
        if (state == State::Pressed) {
            if (on) { state = State::Held; heldAt = onAt = movedAt = now; std::memcpy(from, n.at, sizeof(from)); last = "held"; }
            else if (now - pressedAt > kWaitMs) Clear("never_held");
            return;
        }
        if (on) onAt = now; else if (now - onAt > kGapMs) { Clear("let_go"); return; }
        if (n.animated || n.authored || !n.interaction || !n.device) movedAt = now; else if (now - movedAt > kStillMs) { Clear("nothing_moves"); return; }
        const float x = n.at[0] - from[0], y = n.at[1] - from[1], z = n.at[2] - from[2];
        if (x * x + y * y + z * z > kLeftM * kLeftM) { Clear("walked_away"); return; }
        if (now - heldAt > (n.device ? kDeviceMs : kScreenMs)) Clear("too_long");
    }
    // Is this said to the partner?
    State Says(uint32_t now) const { return state == State::Held ? state : state == State::Pressed && hold == 2 && now - pressedAt <= kBeginMs ? state : State::Free; }
};

// What the partner says about itself.
struct Partner {
    Key icon, spent; State state = State::Free; uint32_t sequence = 0, heardAt = 0, since = 0; bool any = false; const char* last = "idle";
    void Free(const char* why) { state = State::Free; icon = {}; last = why; }
    bool Hear(const Message& m, uint32_t now) {      // false: older than what is known
        if (any && int32_t(m.sequence - sequence) <= 0) return false;
        any = true; sequence = m.sequence; heardAt = now;
        if (m.state == State::Free) { spent = {}; Free("let_go"); return true; }
        if (m.icon == spent) return true;
        spent = {}; if (state == State::Free || !(icon == m.icon)) { since = now; icon = m.icon; }
        state = m.state; last = "uses"; return true;
    }
    // `there`: it is in the session, up, and not in a grab.
    void Step(bool there, uint32_t now) {
        if (state == State::Free) return;
        // Its own game may not know yet that it is down and says "at the box" once more: that word does not count until it has said "free" .
        if (!there) { const Key k = icon; Free("not_there"); spent = k; }
        else if (now - heardAt > kSilentMs) Free("silent");
        else if (now - since > kMaxMs) { const Key k = icon; Free("too_long"); spent = k; }
    }
    // Prompts of one device lie in one composite instance (a terminal: read, hack; both sides of a door: one prompt).
    bool At(const Key& k) const { return state != State::Free && k.parent && k.parent == icon.parent; }
};
// This player's press on `k`: refused while the partner is at that device, unless this player is in it already.
inline bool Refuses(const Partner& p, const Own& own, const Key& k, uint8_t kind, uint32_t now) {
    return kind && p.At(k) && !(own.Says(now) != State::Free && own.icon.parent == k.parent);
}
}  // namespace aimp::device_in_use
