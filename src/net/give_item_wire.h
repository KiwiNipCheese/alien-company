#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

// One player hands the other an item ([net] give_items; game/give_item.cpp). Pure: no native call.
//   GIV1  Offer   giver -> receiver: one serial, an item of the table below, how many. The giver has taken them out of its own inventory already.
//         Answer  receiver -> giver: how many it could carry (its own limits), or why none. The rest goes back into the giver's inventory.
// Both reliable. An offer is said again every kAgainMs until it is answered; the receiver answers a serial it knows without taking it twice. No answer
// within kAnswerMs (a partner without GIV1, one that has it off, one that is gone): everything goes back. So nothing is ever lost.
// The host has its word in both directions: it is the giver, or it is the receiver and asks for its own view of the distance.
namespace aimp::give_item {
constexpr uint32_t Magic = 0x31564947u;      // "GIV1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 20;
constexpr float kReachM = 2.5f, kReachHostM = 4.5f;      // the giver's own measure; the host's, whose copy of the friend is late
constexpr float kLookCos = .80f;                         // the partner is within about 37 degrees of the view
constexpr uint32_t kAgainMs = 1000, kAnswerMs = 4000, kSayMs = 3500, kPressMs = 400, kHoldMs = 600;
enum class Sort : uint8_t { Held, Ammo, Part };
struct Item { const char* name; const char* one; const char* many; uint32_t amount; Sort sort; };
// The catalog names of DATA/GBL_ITEM.BML (game/inventory_held.h, inventory_material.h). The order is
// on the wire: only ever add at the end. `amount`: what one press hands over.
constexpr Item Items[] = {
    {"small_medikit", "medkit", "medkits", 1, Sort::Held}, {"flare", "flare", "flares", 1, Sort::Held}, {"pipe_bomb", "pipe bomb", "pipe bombs", 1, Sort::Held},
    {"molotov_cocktail", "Molotov", "Molotovs", 1, Sort::Held}, {"emp_mine", "EMP mine", "EMP mines", 1, Sort::Held}, {"smoke_bomb", "smoke bomb", "smoke bombs", 1, Sort::Held},
    {"flashbang", "flashbang", "flashbangs", 1, Sort::Held}, {"noisemaker", "noisemaker", "noisemakers", 1, Sort::Held},
    {"9mm_pistol_ammo", "revolver round", "revolver rounds", 6, Sort::Ammo}, {"dum_dum_pistol_mag", "revolver round", "revolver rounds", 6, Sort::Ammo},
    {"tazer_pistol_ammo", "revolver round", "revolver rounds", 6, Sort::Ammo}, {"shotgun_shells", "shotgun shell", "shotgun shells", 4, Sort::Ammo},
    {"shotgun_solid_slug_shells", "shotgun shell", "shotgun shells", 4, Sort::Ammo}, {"shotgun_incendiary_shells", "shotgun shell", "shotgun shells", 4, Sort::Ammo},
    {"flamer_fuel", "unit of fuel", "units of fuel", 100, Sort::Ammo}, {"bolt", "bolt", "bolts", 2, Sort::Ammo}, {"charge", "stun baton charge", "stun baton charges", 2, Sort::Ammo},
    {"gasoline", "crafting part", "crafting parts", 1, Sort::Part}, {"high_voltage_battery", "crafting part", "crafting parts", 1, Sort::Part}, {"explosive", "crafting part", "crafting parts", 1, Sort::Part},
    {"pipe", "crafting part", "crafting parts", 1, Sort::Part}, {"sharp_blade", "crafting part", "crafting parts", 1, Sort::Part}, {"gel", "crafting part", "crafting parts", 1, Sort::Part},
    {"adhesive", "crafting part", "crafting parts", 1, Sort::Part}, {"scrap", "scrap", "scrap", 10, Sort::Part},
};
constexpr unsigned Count = sizeof(Items) / sizeof(Items[0]);
inline int Find(const char* name) { for (unsigned i = 0; i < Count; ++i) if (name && !std::strcmp(Items[i].name, name)) return int(i); return -1; }

enum class Kind : uint8_t { Offer = 1, Answer = 2 };
enum class Why : uint8_t { Taken = 0, Full = 1, TooFar = 2, NotNow = 3 };
struct Message { Kind kind = Kind::Offer; Why why = Why::Taken; uint8_t item = 0; uint32_t serial = 0, count = 0; };
inline bool Valid(const Message& m) {
    if (!m.serial || m.item >= Count || (m.kind != Kind::Offer && m.kind != Kind::Answer) || uint8_t(m.why) > 3 || m.count > Items[m.item].amount) return false;
    return m.kind == Kind::Offer ? m.count && m.why == Why::Taken : (m.count != 0) == (m.why == Why::Taken);
}
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return 0;
    const uint32_t w[5] = {Magic, uint32_t(Version) | uint32_t(m.kind) << 8 | uint32_t(m.why) << 16, m.serial, m.item, m.count};
    std::memcpy(out, w, Bytes); return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    uint32_t w[5]; out = {}; if (!in || size != Bytes) return false;
    std::memcpy(w, in, Bytes); if (w[0] != Magic || (w[1] & 0xFF) != Version || (w[1] >> 24) || w[3] >= Count) return false;
    Message m; m.kind = Kind(uint8_t(w[1] >> 8)); m.why = Why(uint8_t(w[1] >> 16)); m.serial = w[2]; m.item = uint8_t(w[3]); m.count = w[4];
    if (!Valid(m)) return false;
    out = m; return true;
}

// What this player would hand over: the item in its hand; with a gun in its hand, spare rounds for it; with neither, the parts it has most of among those the friend can still carry (both were full of the same one).
struct Stock { int held = -1, ammo = -1; bool gun = false; uint32_t have[Count]{}, limit[Count]{}, friendHas[Count]{}; };      // friendHas: as its copy here shows it
struct Choice { int item = -1; uint32_t count = 0; };
inline Choice Choose(const Stock& s) {
    Choice c;
    if (s.held >= 0) c.item = s.held;
    else if (s.gun) c.item = s.ammo;
    else {
        float most = 0;
        for (unsigned i = 0; i < Count; ++i) if (Items[i].sort == Sort::Part && s.have[i] && s.limit[i] && s.friendHas[i] < s.limit[i]) {
            const float part = float(s.have[i]) / float(s.limit[i]); if (part > most) { most = part; c.item = int(i); } }
    }
    if (c.item < 0) return {};
    c.count = s.have[c.item] < Items[c.item].amount ? s.have[c.item] : Items[c.item].amount;
    return c.count ? c : Choice{};
}

// The giver's one open offer.
struct Open {
    bool on = false; uint32_t serial = 0, count = 0, at = 0, saidAt = 0; uint8_t item = 0;
    void Begin(uint32_t s, uint8_t i, uint32_t n, uint32_t now) { on = true; serial = s; item = i; count = n; at = saidAt = now; }
    bool Again(uint32_t now) { if (!on || now - saidAt < kAgainMs) return false; saidAt = now; return true; }
    bool Late(uint32_t now) const { return on && now - at >= kAnswerMs; }
    // How many come back; -1: not the answer to this offer.
    int Answer(const Message& m) { if (!on || m.kind != Kind::Answer || m.serial != serial || m.item != item) return -1; on = false; return int(count - (m.count < count ? m.count : count)); }
    uint32_t GiveUp() { const uint32_t n = on ? count : 0; on = false; return n; }
};
// The pad has no free button: its use button held kHoldMs. A short press stays the game's, and so does one that a prompt answered: it is spent
// until the button is let go.
struct Hold {
    uint32_t since = 0; bool down = false, spent = false;
    void Prompt() { spent = true; }
    bool Step(bool is, uint32_t now) {
        if (!is) { down = spent = false; return false; }
        if (!down) { down = true; since = now; }
        if (spent || now - since < kHoldMs) return false;
        spent = true; return true;
    }
};
// The receiver's memory: the same offer said twice is one offer.
struct Known {
    Message answers[8]{}; unsigned next = 0;
    const Message* Of(uint32_t serial) const { for (const auto& a : answers) if (serial && a.serial == serial) return &a; return nullptr; }
    void Keep(const Message& m) { answers[next++ % 8] = m; }
};
inline void Amount(char* out, size_t n, uint8_t item, uint32_t count) { std::snprintf(out, n, "%u %s", count, count == 1 ? Items[item].one : Items[item].many); }
}  // namespace aimp::give_item
