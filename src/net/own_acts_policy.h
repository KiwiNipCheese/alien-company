#pragma once
#include "net/own_acts_wire.h"

// What the copy does with its owner's word about a throw or a shot, and with the hidden bit. Pure; tools/test_own_acts.cpp.
namespace aimp::own_acts {
using own_acts_wire::Act;

// Every throw of the owner is made here once, with the owner's start, speed and burn time, and nothing else is thrown.
// The word (its item left the hand over there) and the copy's own hand (the replayed press reaches the same native throw) come in either order:
//   the word first     the copy's hand has kHandMs to throw it itself, so that the item leaves the hand that is seen to throw; then it is made without.
//   the hand first     nothing leaves it yet; the word makes it at once.
//   a hand late        its throw was made already: nothing leaves it.
//   a hand alone       its owner's screen showed no throw (a grab, a hit): nothing is thrown.
// Matched by the item alone: a flare the owner threw can fall out of the copy's hand by a blow.
class Throws {
public:
    static constexpr unsigned kMost = 16;
    static constexpr uint32_t kHandMs = 400, kGiveUpMs = 3000, kKeepMs = 5000, kAloneMs = 1500;
    enum class Hand : uint8_t { Make, Keep, Nothing };   // throw this one now / hold it for the word / it is out already

    void Clear() { *this = Throws{}; }
    // The owner's word.
    void Told(const Act& a, uint32_t now) {
        Sweep(now);
        Row* r = Free();
        *r = Row{}; r->used = true; r->act = a; r->at = now; r->order = ++order_; r->due = now + kHandMs;
        if (Alone* h = OldestAlone(a.item)) { *h = Alone{}; r->hand = true; r->due = now; ++handFirst; }
        ++told;
    }
    // The copy's own hand throws `item`. Make: `out` is the owner's word for it.
    Hand Own(uint32_t item, uint32_t now, Act& out) {
        Sweep(now);
        Row* best = nullptr;
        for (auto& r : rows_) if (r.used && !r.hand && r.act.item == item && (!best || int32_t(r.order - best->order) < 0)) best = &r;
        if (best) {
            best->hand = true;
            if (best->made) { ++late; return Hand::Nothing; }
            best->made = true; best->byHand = true; out = best->act; ++made; return Hand::Make;
        }
        Alone* free = nullptr;
        for (auto& a : alone_) if (!a.item) { free = &a; break; }
        if (!free) { free = &alone_[0]; for (auto& a : alone_) if (int32_t(a.at - free->at) < 0) free = &a; ++alone; }
        free->item = item; free->at = now;
        return Hand::Keep;
    }
    // Native refused it: again, without the hand.
    void Failed(uint32_t serial, uint32_t now) {
        for (auto& r : rows_) if (r.used && r.act.serial == serial && r.made) { r.made = r.byHand = false; r.hand = true; r.due = now; --made; return; }
    }
    // The next one that waited long enough for a hand. hand: the copy's had thrown already, a moment before the word.
    bool Due(uint32_t now, Act& out, bool* hand = nullptr) {
        Sweep(now);
        Row* best = nullptr;
        for (auto& r : rows_) if (r.used && !r.made && int32_t(now - r.due) >= 0 && (!best || int32_t(r.order - best->order) < 0)) best = &r;
        if (!best) return false;
        out = best->act; if (hand) *hand = best->hand;
        return true;
    }
    // Made without the hand. False: not this time, asked again until kGiveUpMs.
    void Made(uint32_t serial, bool done, uint32_t now) {
        for (auto& r : rows_) if (r.used && !r.made && r.act.serial == serial) {
            if (done) { r.made = true; ++made; if (!r.hand) ++without; } else r.due = now + 50;
            return;
        }
    }
    uint32_t told = 0, made = 0, without = 0, handFirst = 0, late = 0, alone = 0, givenUp = 0;

private:
    struct Row { bool used = false, hand = false, made = false, byHand = false; uint32_t at = 0, due = 0, order = 0; Act act; };
    struct Alone { uint32_t item = 0, at = 0; };
    Row rows_[kMost]{};
    Alone alone_[8]{};
    uint32_t order_ = 0;
    Row* Free() {
        Row* oldest = &rows_[0];
        for (auto& r : rows_) { if (!r.used) return &r; if (int32_t(r.order - oldest->order) < 0) oldest = &r; }
        if (!oldest->made) ++givenUp;
        return oldest;
    }
    Alone* OldestAlone(uint32_t item) {
        Alone* best = nullptr;
        for (auto& a : alone_) if (a.item == item && item && (!best || int32_t(a.at - best->at) < 0)) best = &a;
        return best;
    }
    void Sweep(uint32_t now) {
        for (auto& r : rows_) if (r.used) {
            if (!r.made && now - r.at > kGiveUpMs) { ++givenUp; r = Row{}; }
            else if (r.made && (r.hand || now - r.at > kKeepMs)) { if (now - r.at > 1000) r = Row{}; }
        }
        for (auto& a : alone_) if (a.item && now - a.at > kAloneMs) { a = Alone{}; ++alone; }
    }
};

// A lit flare can go through a floor and fall for good (Monitoring room, on either machine; 254 m down in). While an item
// falls it draws nobody to where it is: the partner is told only of places it does not fall through, and keeps the last one.
struct Falls {
    static constexpr float kFastMps = 3.f;
    float y = 0; uint32_t at = 0;
    bool Step(float now_y, uint32_t now) {      // true: it falls
        const uint32_t ms = now - at; const bool known = at != 0;
        if (known && ms < 20) return falling;   // too short to tell
        falling = known && ms < 2000 && (y - now_y) * 1000.f > kFastMps * float(ms);
        y = now_y; at = now ? now : 1; return falling;
    }
    bool falling = false;
};

// Every shot of the owner is heard here once: the copy's own (its gun fires), or kCopyMs after the word one in its name.
constexpr uint32_t kBurstMs = 250;      // fire that goes on: the two machines do not count its noises alike
class Shots {
public:
    static constexpr unsigned kMost = 24;
    static constexpr uint32_t kCopyMs = 400, kBeforeMs = 800, kLateMs = 2000;
    void Clear() { *this = Shots{}; }
    void Told(const Act& a, uint32_t now) {
        ++told;
        // The copy was first.
        for (auto& c : copies_) if (c.used && now - c.at > kBeforeMs) c = Copy{};
        Copy* first = nullptr;
        for (auto& c : copies_) if (c.used && (!c.taken || a.again) && (!first || int32_t(c.at - first->at) < 0)) first = &c;
        if (first) { first->taken = true; ++byCopy; return; }
        Row* free = nullptr;
        for (auto& r : rows_) if (!r.used) { free = &r; break; }
        if (!free) return;
        *free = Row{}; free->used = true; free->act = a; free->at = now; free->order = ++order_;
    }
    // The copy's own gun is heard. False: this shot was published in its name already, it must stay silent.
    bool Copies(uint32_t now) {
        Row* wait = nullptr;
        for (auto& r : rows_) if (r.used && !r.published && (!wait || int32_t(r.order - wait->order) < 0)) wait = &r;
        if (wait) {
            const bool burst = wait->act.again;
            *wait = Row{}; ++byCopy;
            if (burst) for (auto& r : rows_) if (r.used && !r.published && r.act.again) { r = Row{}; ++byCopy; }   // one sound of a long burst speaks for those told so far
            Remember(now, true);
            return true;
        }
        for (auto& r : rows_) if (r.used && r.published) {
            const bool in = now - r.at <= kLateMs; r = Row{};
            if (in) { ++silenced; return false; }
        }
        Remember(now, false);
        return true;
    }
    bool Due(uint32_t now, Act& out) {
        for (auto& r : rows_) if (r.used && r.published && now - r.at > kLateMs) r = Row{};
        Row* best = nullptr;
        for (auto& r : rows_) if (r.used && !r.published && now - r.at >= kCopyMs && (!best || int32_t(r.order - best->order) < 0)) best = &r;
        if (!best) return false;
        best->published = true; best->at = now; out = best->act; ++published;
        return true;
    }
    uint32_t told = 0, byCopy = 0, published = 0, silenced = 0;

private:
    struct Row { bool used = false, published = false; uint32_t at = 0, order = 0; Act act; };
    struct Copy { bool used = false, taken = false; uint32_t at = 0; };
    Row rows_[kMost]{};
    Copy copies_[8]{};
    uint32_t order_ = 0;
    void Remember(uint32_t now, bool taken) {
        Copy* at = &copies_[0];
        for (auto& c : copies_) { if (!c.used) { at = &c; break; } if (int32_t(c.at - at->at) < 0) at = &c; }
        *at = Copy{true, taken, now};
    }
};

// The hidden bit of every movement sample (full_player_input.h Frame::hidden). The hiding channel tells the place, its door and its animation; this
// alone answers the NPCs while that channel is down, or says nothing although the owner's screen shows it hidden.
constexpr uint8_t kHidden = 1, kInvisible = 32, kHiddenMost = 63;
constexpr unsigned kFlagBits[4] = {13, 14, 21, 31};           // body+423C+n, bits 1 to 4 of the byte
inline uint8_t PackHidden(uint32_t flags, bool invisible) {   // flags: 1 << n of kFlagBits
    if (!(flags & (1u << 13)) || !invisible) return 0;        // both, as the game's own cupboards and tables set them
    uint8_t v = kHidden | kInvisible;
    for (unsigned i = 0; i < 4; ++i) if (flags & (1u << kFlagBits[i])) v |= uint8_t(2u << i);
    return v;
}
inline uint32_t HiddenFlags(uint8_t v) { uint32_t f = 0; for (unsigned i = 0; i < 4; ++i) if (v & (2u << i)) f |= 1u << kFlagBits[i]; return f; }
inline bool HiddenValid(uint8_t v, uint8_t spot) { return v <= kHiddenMost && (v ? (v & kHidden) && (v & kInvisible) : !spot); }

struct HiddenInput {
    uintptr_t body = 0;
    bool enabled = false, stream = false, fresh = false;
    uint8_t told = 0;
    bool channel = false;       // the hiding channel is up and has its baseline
    bool channelHolds = false;  // and it hides the copy, or is about to, or a drag-out has it
};
struct Hidden {
    enum class Do : uint8_t { Nothing, Hide, Show };
    static constexpr uint32_t kDownMs = 150, kSilentMs = 1000;
    uintptr_t body = 0; bool on = false; uint32_t since = 0;
    // Hide is asked for again and again: the setters do nothing when the flags stand.
    Do Step(const HiddenInput& i, uint32_t now) {
        if (i.body != body) { body = i.body; on = false; since = 0; }
        if (!body) return Do::Nothing;
        if (i.channelHolds) { on = false; since = 0; return Do::Nothing; }      // in better hands; it also lets go of it
        const bool told = i.enabled && i.stream && (i.told & kHidden);
        if (!told) { since = 0; const bool was = on; on = false; return was ? Do::Show : Do::Nothing; }
        if (!on) {
            if (i.channel && !i.fresh) { since = 0; return Do::Nothing; }       // the last sample from before it went out again
            if (!since) since = now ? now : 1;
            if (now - since < (i.channel ? kSilentMs : kDownMs)) return Do::Nothing;
            on = true;
        }
        return Do::Hide;
    }
};

// A bullet of the host's NPC that struck this player: was a wall between the gun and the body on this screen? Measured only.
struct Cover { bool clear = false, known = false; int point = -1; float metres = 0, wallAt = 0; };
// ray: the part of the way at which something is in it, 1 = nothing, < 0 = no answer. Clear when one point of the body can be seen.
template <class Ray> Cover SeeCover(const float gun[3], const float (*points)[3], unsigned count, Ray ray) {
    Cover c;
    for (unsigned i = 0; i < count; ++i) {
        float d[3], squared = 0;
        for (unsigned k = 0; k < 3; ++k) { d[k] = points[i][k] - gun[k]; squared += d[k] * d[k]; }
        const float length = std::sqrt(squared);
        if (!std::isfinite(length) || length < 0.05f) continue;
        const float part = ray(gun, points[i]);
        if (part < 0) continue;
        if (!c.known || part >= 1.f) { c.known = true; c.metres = length; c.wallAt = part * length; c.point = int(i); }
        if (part >= 1.f) { c.clear = true; return c; }
    }
    return c;
}
}  // namespace aimp::own_acts
