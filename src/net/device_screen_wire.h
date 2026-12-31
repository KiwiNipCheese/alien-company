#pragma once
#include "net/device_screen_catalog.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// What the partner sees on the device its hands are at (game/device_screens.h; [spawn] remote_device_screens): the state of the movie the game draws that screen with, element
// by element, never a picture of it.
//   DSC1  either player -> the other, reliable and in order. A message names the use (a serial of its own), the movie and the elements that changed; the first ones of a use, and
//         the first ones for a partner who has just come, name them all. End: the player has left the device. At least one a second while it is at one: silence ends it too.
//         A partner that does not know DSC1 drops it (session.cpp: no magic of its own).
//         Map: the level's map on the right glass of a Rewire box (MapOps below). A partner that does not know this kind drops it (GetHeader).
namespace aimp::device_screens {
constexpr uint32_t Magic = 0x31435344u;      // "DSC1"
constexpr uint8_t Version = 1;
constexpr unsigned kHeader = 16, kMost = 1100, kTextMost = 6000;
constexpr uint32_t kSampleMs = 66, kUnsureMs = 40, kAliveMs = 1000, kSilentMs = 6000;
enum class Kind : uint8_t { State = 1, End = 2, Map = 3 };

struct Values {                               // of one movie
    struct Row { uint8_t known = 0; bool visible = true; uint16_t frame = 0, raw = 0; int16_t rotation = 0, y = 0, width = 0; std::string text; };       // raw: the frame as it was read (Settled); not told
    Row rows[kNodesMost];
    void Clear() { for (auto& r : rows) r = {}; }
};
inline bool HasText(uint8_t prop) { return (prop & (Text | Html)) != 0; }
inline int16_t& Number(Values::Row& r, uint8_t prop) { return prop == Rotation ? r.rotation : prop == Y ? r.y : r.width; }
inline int16_t Number(const Values::Row& r, uint8_t prop) { return prop == Rotation ? r.rotation : prop == Y ? r.y : r.width; }
// Is it worth a message? The dial and the bar move a little all the time.
inline bool Differs(const Values::Row& a, const Values::Row& b, uint8_t prop) {
    if (!(a.known & prop)) return (b.known & prop) != 0;
    if (!(b.known & prop)) return false;     // an element that is not there at the moment (its clip shows another frame): nothing to say
    if (HasText(prop)) return a.text != b.text;
    if (prop == Frame) return a.frame != b.frame;
    if (prop == Visible) return a.visible != b.visible;
    const int d = Number(a, prop) - Number(b, prop); return d > 1 || d < -1;
}
// A page was turned or another line chosen: something shows another frame, or came or went. Marked-up text is dear to read and is asked for only now and then; what belongs
// to such a step is read with it, or the old text stands beside the new choice for a third of a second.
inline bool Turned(const Movie& m, const Values& told, const Values& now) {
    for (unsigned n = 0; n < m.count; ++n) for (const uint8_t prop : {uint8_t(Frame), uint8_t(Visible)})
        if ((m.nodes[n].props & prop) && (now.rows[n].known & prop) && Differs(told.rows[n], now.rows[n], prop)) return true;
    return false;
}
inline void Take(Values::Row& to, const Values::Row& from, uint8_t prop) {
    to.known |= prop;
    if (HasText(prop)) to.text = from.text; else if (prop == Frame) to.frame = from.frame; else if (prop == Visible) to.visible = from.visible; else Number(to, prop) = Number(from, prop);
}

struct Header { Kind kind = Kind::State; uint8_t movie = 0; uint32_t use = 0, glass = 0; };      // glass: the terminal's own display, the parent of its script pair (0: none)
inline void PutHeader(const Header& h, uint8_t* out) {
    const uint32_t w[4] = {Magic, uint32_t(Version) | uint32_t(h.kind) << 8 | uint32_t(h.movie) << 16, h.use, h.glass}; std::memcpy(out, w, kHeader);
}
inline bool GetHeader(const uint8_t* in, unsigned size, Header& h) {
    uint32_t w[4]; if (!in || size < kHeader || size > kMost) return false; std::memcpy(w, in, kHeader);
    if (w[0] != Magic || (w[1] & 0xFF) != Version || (w[1] >> 24) || !w[2]) return false;
    h.kind = Kind(uint8_t(w[1] >> 8)); h.movie = uint8_t(w[1] >> 16); h.use = w[2]; h.glass = w[3];
    return (h.kind == Kind::State || h.kind == Kind::End || h.kind == Kind::Map) && h.movie < kMovieCount && (h.kind != Kind::End || size == kHeader) && (h.kind != Kind::Map || kMovies[h.movie].once);
}

// One element: node, prop, then 2 bytes, and for a text that many bytes (bit 15: it goes on in the next element). `send(bytes, size)` is called for every full message.
template <class Send> unsigned EncodeChanges(const Header& h, Values& told, const Values& now, bool all, Send&& send) {
    const auto& movie = kMovies[h.movie]; uint8_t out[kMost]; unsigned at = kHeader, sent = 0; PutHeader(h, out);
    const auto flush = [&] { if (at > kHeader) { send(out, at); ++sent; } at = kHeader; };
    const auto put = [&](uint8_t node, uint8_t prop, uint16_t v) { out[at++] = node; out[at++] = prop; std::memcpy(out + at, &v, 2); at += 2; };
    for (uint8_t n = 0; n < movie.count; ++n) for (unsigned bit = 0; bit < 7; ++bit) {
        const auto prop = uint8_t(1u << bit); const auto& r = now.rows[n];
        if (!(movie.nodes[n].props & prop) || !(r.known & prop) || !(all || Differs(told.rows[n], r, prop))) continue;
        Take(told.rows[n], r, prop);
        if (!HasText(prop)) {
            if (at + 4 > kMost) flush();
            put(n, prop, prop == Frame ? r.frame : prop == Visible ? uint16_t(r.visible) : uint16_t(Number(r, prop))); continue; }
        const auto size = r.text.size() < kTextMost ? unsigned(r.text.size()) : kTextMost; unsigned done = 0;
        do {
            if (at + 5 > kMost) flush();
            const unsigned room = kMost - at - 4, part = size - done < room ? size - done : room;
            put(n, prop, uint16_t(part | (done + part < size ? 0x8000u : 0))); std::memcpy(out + at, r.text.data() + done, part); at += part; done += part;
        } while (done < size);
    }
    flush(); return sent;
}
// Everything is checked before anything is taken. `dirty`: the props that have to be set, by node. `open`: a text that goes on (node + 1).
inline bool DecodeChanges(const uint8_t* in, unsigned size, const Header& h, Values& values, uint8_t* dirty, unsigned& open) {
    const auto& movie = kMovies[h.movie];
    for (int pass = 0; pass < 2; ++pass) for (unsigned at = kHeader; at < size;) {
        if (at + 4 > size) return false;
        const uint8_t node = in[at], prop = in[at + 1]; uint16_t v; std::memcpy(&v, in + at + 2, 2); at += 4;
        if (node >= movie.count || !prop || (prop & (prop - 1)) || !(movie.nodes[node].props & prop)) return false;
        const unsigned part = HasText(prop) ? v & 0x7FFF : 0; if (at + part > size || (prop == Visible && v > 1)) return false;
        if (pass) {
            auto& r = values.rows[node];
            if (HasText(prop)) {
                if (open != unsigned(node) + 1) r.text.clear();
                if (r.text.size() + part <= kTextMost) r.text.append(reinterpret_cast<const char*>(in + at), part);
                open = v & 0x8000 ? unsigned(node) + 1 : 0; r.known |= prop; if (!open) dirty[node] |= prop;
            } else {
                if (prop == Frame) r.frame = v; else if (prop == Visible) r.visible = v != 0; else Number(r, prop) = int16_t(v);
                r.known |= prop; dirty[node] |= prop; }
        }
        at += part;
    }
    return true;
}
// Frames a movie goes round in while nothing happens are one.
// A clip (Node::round) can go round, or stand on the first of these frames: in the Rewire box a system that is off stands there, and under the cursor it blinks. Standing is told as
// the first frame, going round as the second. One look at the first frame does not tell which it is: `was`, `raw`: what was told and what was read the last time, less than a round
// before (Unsure; at 30 fps two looks 100 ms apart are one round apart and see the same frame for ever). The second range is only ever gone round in.
inline uint16_t Settled(const Movie& m, uint8_t node, uint16_t frame, uint16_t was = 0, uint16_t raw = 0) {
    if (!node && m.loop[0] && frame >= m.loop[0] && frame <= m.loop[1]) return m.loop[0];
    const auto* r = m.nodes[node].round;
    for (unsigned k = 0; k < 4; k += 2) if (r[k] && frame >= r[k] && frame <= r[k + 1]) return k || frame > r[k] || (was == r[k] + 1 && raw != frame) ? uint16_t(r[k] + 1) : r[k];
    return frame;
}
// Something was read on such a first frame: the next look comes sooner.
inline bool Unsure(const Movie& m, const Values& now) {
    for (unsigned n = 0; n < m.count; ++n) if (m.nodes[n].round[0] && (now.rows[n].known & Frame) && now.rows[n].raw == m.nodes[n].round[0]) return true;
    return false;
}
// It is played here and not stopped.
inline bool Plays(const Movie& m, uint8_t node, uint16_t frame) { const auto* r = m.nodes[node].round; return (r[0] && frame == r[0] + 1) || (r[2] && frame == r[2] + 1); }
// The frame this machine's movie is put on: never one behind which the game is called (a code that is right or wrong, "Close", the Rewire box that is shut).
inline uint16_t FrameToShow(const Movie& m, uint8_t node, uint16_t frame) {
    if (node) { for (const auto c : m.nodes[node].out) if (c && frame == c) return uint16_t(frame - 1); return frame; }
    if (!frame) return frame;
    if (m.last && frame >= m.last) return uint16_t(m.last - 1);
    for (const auto c : m.calls) if (c && frame == c) return FrameToShow(m, node, uint16_t(frame + (c == 77 ? 1 : -1)));
    return frame;
}
// Devices that share one texture: terminal, hacking device, reaction game, tuner (1, 2, 6, 7); a keypad has its own two, the Rewire box one for both its glasses (3).
inline bool SameGlass(uint32_t ownUse, uint8_t partnerUse) {
    const auto shared = [](uint32_t u) { return u == 1 || u == 2 || u == 6 || u == 7; };
    return ownUse && (ownUse == partnerUse || (shared(ownUse) && shared(partnerUse)));
}
inline bool Followed(uint32_t use) { return use == 1 || use == 2 || use == 3 || use == 5 || use == 6; }
// A keypad's movies are there all the time near a keypad, and this machine's own script goes on driving them while they show the partner's ("enter code", "access granted" once the
// door is open here too). What it asks of them meanwhile is kept (HeldCalls) and done after they were given back: then they show what they would without the partner.
// The user's hands may be gone before the display has said right or wrong (a second each). So the use goes on for a moment.
constexpr uint8_t kKeypad = 5;
constexpr uint32_t kKeypadAfterMs = 2500;
// Where a keypad's movie comes to rest by itself: given back it stands there, not in the middle of an animation. (KEYPAD_DISPLAY: locked, low power, the three ways it greets who
// comes near, wrong, right, unlocked, enter code, access granted, dark; KEYPAD_CONTROL: keys shown, hidden.)
inline uint16_t Rest(const Movie& m, uint16_t frame) {
    struct Range { uint16_t from, to, rest; };
    constexpr Range display[] = {{1, 1, 3}, {4, 18, 18}, {19, 33, 33}, {35, 49, 49}, {50, 76, 119}, {77, 109, 109}, {111, 119, 119}, {120, 153, 153}}, control[] = {{3, 10, 1}, {11, 20, 2}};
    const auto in = [&](const Range* r, size_t n) { for (size_t i = 0; i < n; ++i) if (frame >= r[i].from && frame <= r[i].to) return r[i].rest; return frame; };
    if (!std::strcmp(m.name, "keypad_display")) return in(display, sizeof(display) / sizeof(*display));
    if (!std::strcmp(m.name, "keypad_control")) return in(control, sizeof(control) / sizeof(*control));
    return frame;
}
struct Argument { uint8_t kind = 0; double number = 0; std::string text; bool operator==(const Argument& o) const { return kind == o.kind && number == o.number && text == o.text; } };      // kind: the library's (2 yes or no, 3 to 5 numbers, 6 text)
struct HeldCall { std::string name; std::vector<Argument> args; bool operator==(const HeldCall& o) const { return name == o.name && args == o.args; } };
struct HeldCalls {
    std::vector<HeldCall> calls;
    void Add(HeldCall c) { if (!calls.empty() && calls.back() == c) return; if (calls.size() >= 64) calls.erase(calls.begin()); calls.push_back(std::move(c)); }
};

// A movie runs here for the partner's device alone. Some of the game's own questions about this machine's player are answered by "does that movie run" (2807D0, the terminal's: the
// raised tracker and the aimed weapon go down). From before it is asked for (`held`: the mirror asked for it or shows it) until it runs no more: the game takes it out a moment
// after it was given back. Never while this machine's own player is at such a device.
inline bool PartnersAlone(bool was, bool held, bool own, bool runs) { return !own && (held || (was && runs)); }

// A movie that is good for one use a load (Movie::once: rooms and systems are added to it, nothing takes them out again) and is there only for the mirror. Whoever asks for it
// next gets it as it is; it is given back or asked for again only when it is gone.
struct OnceMovie {
    enum class Do : uint8_t { Nothing, Load, Unload };
    bool asked = false;                          // this machine's mirror holds it: one load of the game's count is ours
    bool owed = false;                           // ours was still on its way when this machine's own player asked: it is taken back after them
    uint32_t askedAt = 0;
    // `loaded`: the game has it, whoever asked. `mine`: this machine's own player is at such a device, or about to be.
    Do Step(bool want, bool loaded, bool mine, uint32_t now) {
        const bool late = now - askedAt > 10000;
        if (owed && !mine) { owed = false; return Do::Unload; }                // one too many does nothing (42C8DB)
        if (asked) {
            if (!loaded && late) asked = false;  // the game threw it out meanwhile (a level change)
            else if (loaded && !want && !mine) { asked = false; return Do::Unload; }
            return Do::Nothing;
        }
        if (!want || mine || loaded) return Do::Nothing;       // loaded: somebody else's, used, on its way out
        asked = true; askedAt = now; return Do::Load;
    }
    // This machine's own player's device asks for it. true: it is there already, and our load is theirs now: theirs is not needed.
    bool HandOver(bool loaded) { const bool had = asked; asked = false; if (had && !loaded) owed = true; return had && loaded; }
};

// The map on the right glass of a Rewire box. It is a second movie, loaded by name into the first ("maps/<name>.swf"), and the game fills it by calls: the rooms this player knows,
// the systems, the boxes, where the player stands, which room and which system are chosen. Its clips have no fixed names to follow, so what goes over is those calls: each is told
// as it is made, and who comes in the middle gets the ones that still count (Add). Calls made before the map is there do nothing in the game (its script asks for the map first)
// and are left out.
enum class MapFn : uint8_t { None, Load, Element, System, Point, OwnPoint, Player, RoomOn, RoomOff, LitOn, LitOff, Zoom, Focus, Count };
struct MapCall { const char* name; const char* args; };                 // n: number, i: whole number, s: text
inline constexpr MapCall kMapCalls[] = {{"", ""}, {"Map_LoadMap", "s"}, {"Map_display_map_element", "ss"}, {"Map_AddSystem", "nnis"}, {"Map_SetAccessPointPos", "nn"}, {"Map_SetPrimaryAccessPointPos", "nn"},
    {"Map_SetPlayerPos", "nn"}, {"Map_highlight_on_visible_location", "s"}, {"Map_highlight_off_visible_location", "s"}, {"Map_highlight_on_visible_system", "n"}, {"Map_highlight_off_visible_system", "ss"},
    {"Map_set_map_zoom", "n"}, {"Map_set_map_focus", "nn"}};
static_assert(sizeof(kMapCalls) / sizeof(*kMapCalls) == unsigned(MapFn::Count));
inline MapFn MapFnOf(const char* name) {
    if (!std::strcmp(name, "Map_switch_on_visible_location")) return MapFn::RoomOn;              // the movie does the same for both names
    if (!std::strcmp(name, "Map_switch_off_visible_location")) return MapFn::RoomOff;
    for (unsigned i = 1; i < unsigned(MapFn::Count); ++i) if (!std::strcmp(name, kMapCalls[i].name)) return MapFn(i);
    return MapFn::None;                      // its coming and going is a frame (map_component_mc); the other two pairs of names do nothing
}
struct MapOp {
    MapFn fn = MapFn::None; float n[2]{}; int16_t kind = 0; std::string a, b;
    bool operator==(const MapOp& o) const { return fn == o.fn && n[0] == o.n[0] && n[1] == o.n[1] && kind == o.kind && a == o.a && b == o.b; }
};
constexpr size_t kMapOpsMost = 600, kMapTextMost = 200;
struct MapOps {
    std::vector<MapOp> ops;
    bool HasMap() const { return !ops.empty() && ops.front().fn == MapFn::Load; }
    template <class P> void Drop(P&& p) { ops.erase(std::remove_if(ops.begin(), ops.end(), p), ops.end()); }
    const MapOp* Last(MapFn a, MapFn b) const { for (size_t i = ops.size(); i-- > 0;) if (ops[i].fn == a || ops[i].fn == b) return &ops[i]; return nullptr; }
    // false: nothing new. Calls that only add (systems, boxes) stay in their order: the chosen system is a number in it.
    bool Add(const MapOp& o) {
        const auto same = [&](const MapOp& x) { return x.fn == o.fn && std::fabs(x.n[0] - o.n[0]) < 0.0005f && std::fabs(x.n[1] - o.n[1]) < 0.0005f; };
        switch (o.fn) {
        case MapFn::Load: ops.clear(); break;
        case MapFn::Player: case MapFn::Zoom: case MapFn::Focus:
            for (const auto& x : ops) if (same(x)) return false;
            Drop([&](const MapOp& x) { return x.fn == o.fn; }); break;
        case MapFn::Element:                 // a room that is named again is dim again
            for (size_t i = 0; i < ops.size(); ++i) if (ops[i] == o) {
                bool lit = false; for (size_t k = i + 1; k < ops.size(); ++k) lit |= ops[k].fn == MapFn::RoomOn && ops[k].a == o.a;
                if (!lit) return false; }
            Drop([&](const MapOp& x) { return (x.fn == MapFn::Element || x.fn == MapFn::RoomOn || x.fn == MapFn::RoomOff) && x.a == o.a; }); break;
        case MapFn::RoomOn: case MapFn::RoomOff:
            for (const auto& x : ops) if (x.fn == o.fn && x.a == o.a) return false;
            Drop([&](const MapOp& x) { return (x.fn == MapFn::RoomOn || x.fn == MapFn::RoomOff) && x.a == o.a; }); break;
        case MapFn::LitOn:                   // only one is chosen at a time
            if (const auto* x = Last(MapFn::LitOn, MapFn::LitOff); x && same(*x)) return false;
            Drop([](const MapOp& x) { return x.fn == MapFn::LitOn || x.fn == MapFn::LitOff; }); break;
        case MapFn::LitOff:
            for (size_t i = ops.size(); i-- > 0 && ops[i].fn != MapFn::LitOn;) if (ops[i] == o) return false;
            break;
        case MapFn::System: case MapFn::Point: case MapFn::OwnPoint: break;
        default: return false;
        }
        if (ops.size() >= kMapOpsMost) return false;
        ops.push_back(o); return true;
    }
};
// A file of the game by name: nothing but the name.
inline bool MapNameGood(const std::string& s) {
    if (s.empty() || s.size() > 60) return false;
    for (const char c : s) if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}
template <class Send> unsigned EncodeMap(Header h, const std::vector<MapOp>& ops, Send&& send) {
    h.kind = Kind::Map; uint8_t out[kMost]; unsigned at = kHeader, sent = 0; PutHeader(h, out);
    const auto flush = [&] { if (at > kHeader) { send(out, at); ++sent; } at = kHeader; };
    for (const auto& o : ops) {
        if (at + 1 + 4 + 4 + 2 + 2 * (1 + kMapTextMost) > kMost) flush();
        out[at++] = uint8_t(o.fn); unsigned n = 0, s = 0;
        for (const char* t = kMapCalls[unsigned(o.fn)].args; *t; ++t) {
            if (*t == 'n') { std::memcpy(out + at, &o.n[n++], 4); at += 4; }
            else if (*t == 'i') { std::memcpy(out + at, &o.kind, 2); at += 2; }
            else { const auto& x = s++ ? o.b : o.a; const auto size = unsigned(x.size() < kMapTextMost ? x.size() : kMapTextMost); out[at++] = uint8_t(size); std::memcpy(out + at, x.data(), size); at += size; } }
    }
    flush(); return sent;
}
// All of it or nothing.
inline bool DecodeMap(const uint8_t* in, unsigned size, std::vector<MapOp>& out) {
    std::vector<MapOp> got;
    for (unsigned at = kHeader; at < size;) {
        MapOp o; const uint8_t fn = in[at++]; if (!fn || fn >= uint8_t(MapFn::Count)) return false;
        o.fn = MapFn(fn); unsigned n = 0, s = 0;
        for (const char* t = kMapCalls[fn].args; *t; ++t) {
            if (*t == 'n') { if (at + 4 > size) return false; float v; std::memcpy(&v, in + at, 4); at += 4; if (!(v > -1e6f && v < 1e6f)) return false; o.n[n++] = v; }
            else if (*t == 'i') { if (at + 2 > size) return false; std::memcpy(&o.kind, in + at, 2); at += 2; }
            else { if (at + 1 > size) return false; const unsigned len = in[at++]; if (len > kMapTextMost || at + len > size) return false; (s++ ? o.b : o.a).assign(reinterpret_cast<const char*>(in + at), len); at += len; } }
        if (o.fn == MapFn::Load && !MapNameGood(o.a)) return false;
        got.push_back(std::move(o));
    }
    out = std::move(got); return true;
}
}  // namespace aimp::device_screens
