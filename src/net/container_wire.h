#pragma once
#include <cstdint>
#include <cstring>

// Loot containers (Archetypes/Gameplay/Container_SCRIPT inside a cupboard, box or drawer): the partner's door moves here too, nothing else.
// Loot is each player's own: its prompt, its items and its "emptied" stay on its machine. What travels is what the container told its
// housing for its own player's use: opened, closed again (something was left in it), emptied (it stays as it is for good).
//   CNT1  either player -> the other, reliable. A container by its script pair, the same on both machines. Repeating one changes nothing;
//         a partner that does not know CNT1 drops it (session.cpp: no magic of its own).
namespace aimp::container_doors {
constexpr uint32_t Magic = 0x31544E43u;      // "CNT1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 20;
enum class Event : uint8_t { Opened = 1, Closed = 2, Emptied = 3 };
struct Key {
    uint32_t leaf = 0, parent = 0;
    bool operator==(const Key& o) const { return leaf == o.leaf && parent == o.parent; }
};

// The housings that move (exports of all 17 session levels: 386 of 510 containers; the others are corpses and piles without a door).
// Ids are per composite definition. `script`: its Container_SCRIPT; `usable`: the VariableBool its own "emptied" sets false (its door never
// moves again); its two sounds, in the child `inside` (0: beside the container).
struct Housing { const char* name; uint32_t script, usable, inside, openSound, closeSound; };
constexpr Housing kHousings[] = {
    {"Upper_S_2", 0x799824AAu, 0x16A4FB53u, 0, 0xC04BF1FFu, 0x26B25ACBu},
    {"PackagingBox_INT", 0xE0BCEFBCu, 0xFBB3006Bu, 0, 0x354E249Eu, 0xD886F80Cu},
    {"Middle_S", 0x627633DFu, 0x90A6C5F4u, 0, 0xDFC7E21Cu, 0x5F6C44D2u},
    {"PackagingBoxLRG_INT", 0xA2D96B3Cu, 0x1B1FB3A7u, 0, 0xDC2F65FCu, 0xB0107276u},
    {"Cupboard_01_INT", 0x77A328B4u, 0xAF0C4F6Du, 0, 0x76856AFAu, 0xB3BE41EBu},
    {"Cupboard_02_INT", 0x9CB9091Eu, 0x9F60AE2Fu, 0, 0x42628A6Fu, 0x2CD5D248u},
    {"Wall_StorageUnit", 0x4A3A85F6u, 0xB358C755u, 0, 0x638E0766u, 0x7BAAA58Cu},
    {"Cupboard", 0xDCB70343u, 0x0A22A1DDu, 0, 0x65EAF57Bu, 0xF197CB0Eu},
    {"Middle_S_Scripted", 0xAFBFA597u, 0xDE95358Bu, 0x82C6DF4Eu, 0xDFC7E21Cu, 0x5F6C44D2u},
    {"ToolBox_B_INT", 0x147983BCu, 0xAFF0C1CDu, 0, 0xB9D93AECu, 0xB11D6BCCu},
    {"audio_recorder", 0x759E7F55u, 0, 0, 0, 0},
};
// A recorder on a table (Archetypes/Gameplay/Pickups/Logs/AudioLog_Recorder, 27 in 13 levels): its two spools turn while it plays. No housing: its script
// starts and stops them from the ends of two delays without a length, START_SpoolAnim and STOP_SpoolAnim, side by side. The first names it here. Nothing else
// hangs on them: its tape, its sounds and the archive stay its own player's (what is spoken goes with REC1).
constexpr uint32_t kSpoolsStart = 0x759E7F55u, kSpoolsStop = 0xB02DD15Du, kDelayFinished = 0x1C80983Au;
inline bool SpoolsOf(uint32_t leaf) { return leaf == kSpoolsStart || leaf == kSpoolsStop; }
inline const Housing* HousingOf(uint32_t script) { for (const auto& h : kHousings) if (script && h.script == script) return &h; return nullptr; }
// Outputs of a Container_SCRIPT, and its prompt.
constexpr uint32_t kOpened = 0x24466A0Au, kClosed = 0x42EA7E45u, kEmptied = 0x5D29C014u, kPrompt = 0xBB79D1EEu, kPress = 0x830C2104u;
inline bool EventOf(uint32_t key, Event& e) {
    if (key == kOpened) e = Event::Opened; else if (key == kClosed) e = Event::Closed; else if (key == kEmptied) e = Event::Emptied; else return false;
    return true;
}

struct Message { Event event = Event::Opened; Key key; uint32_t serial = 0; };
inline bool Valid(const Message& m) { return m.event >= Event::Opened && m.event <= Event::Emptied && m.serial && m.key.parent && HousingOf(m.key.leaf); }
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return 0;
    const uint32_t words[5] = {Magic, uint32_t(Version) | uint32_t(m.event) << 8, m.serial, m.key.leaf, m.key.parent};
    std::memcpy(out, words, Bytes); return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    uint32_t w[5]; out = {};
    if (!in || size != Bytes) return false;
    std::memcpy(w, in, Bytes); if (w[0] != Magic || (w[1] & 0xFF) != Version || (w[1] >> 16)) return false;
    Message m; m.event = Event(uint8_t(w[1] >> 8)); m.serial = w[2]; m.key = {w[3], w[4]};
    if (!Valid(m)) return false;
    out = m; return true;
}

// A door stands open as long as one of the two has it open, and for good where one emptied it open. Each machine works that out for itself:
// its own container's outputs run natively, unless they would shut a door the partner holds open, or open one again that stands open.
enum class Move : uint8_t { None, Open, Close };
struct Door { Key key; bool ownOpen = false, ownUsed = false, partnerOpen = false, partnerEmptied = false; uint32_t pressedAt = 0, at = 0; };
constexpr uint32_t kPressMs = 10000;         // from the press to "opened": the items are drawn first
constexpr unsigned kDoors = 128;             // one level has 78 at most
struct Doors {
    Door rows[kDoors]; unsigned count = 0; uint32_t clock = 0;
    Door* Find(const Key& k) { for (unsigned i = 0; i < count; ++i) if (rows[i].key == k) return &rows[i]; return nullptr; }
    Door& Take(const Key& k) {
        if (auto* d = Find(k)) { d->at = ++clock; return *d; }
        Door* d = count < kDoors ? &rows[count++] : &rows[0];
        if (count == kDoors && d->key.leaf) for (auto& r : rows) if (r.at < d->at) d = &r;          // full: the one longest untouched
        *d = {}; d->key = k; d->at = ++clock; return *d;
    }
    void Press(const Key& k, uint32_t now) { Take(k).pressedAt = now ? now : 1; }
    // An output of this machine's own container. `tell`: it goes to the partner. True: it is dropped here.
    // Without a press before it (a container that starts empty, a save that is loaded) it is the level's own business.
    bool Own(const Key& k, Event e, uint32_t now, bool& tell) {
        tell = false; auto* d = Find(k); if (!d) return false;
        switch (e) {
        case Event::Opened:
            if (!d->pressedAt || now - d->pressedAt > kPressMs) return false;
            d->pressedAt = 0; d->ownOpen = d->ownUsed = tell = true; d->at = ++clock; return d->partnerOpen;
        case Event::Closed:
            if (!d->ownOpen) return false;
            d->ownOpen = false; tell = true; return d->partnerOpen;
        case Event::Emptied: tell = d->ownUsed; return false;
        }
        return false;
    }
    // What the partner's container said. `ownEmptied`: this player emptied it, its door stays as it is.
    Move Partner(const Key& k, Event e, bool ownEmptied) {
        auto& d = Take(k); const bool was = d.partnerOpen, free = !d.ownOpen && !ownEmptied;
        switch (e) {
        case Event::Opened: d.partnerOpen = true; return !was && free ? Move::Open : Move::None;
        case Event::Closed: if (d.partnerEmptied) return Move::None; d.partnerOpen = false; return was && free ? Move::Close : Move::None;
        case Event::Emptied: d.partnerEmptied = true; return Move::None;
        }
        return Move::None;
    }
    // The partner is gone: the next door it left open with something in it; false: none.
    bool Left(Key& k, bool& ownOpen) {
        for (unsigned i = 0; i < count; ++i) if (rows[i].partnerOpen && !rows[i].partnerEmptied) { rows[i].partnerOpen = false; k = rows[i].key; ownOpen = rows[i].ownOpen; return true; }
        return false;
    }
    void Clear() { *this = {}; }
};
}  // namespace aimp::container_doors
