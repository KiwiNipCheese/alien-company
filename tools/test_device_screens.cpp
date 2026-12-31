#undef NDEBUG
#include <cassert>
#include <vector>
#include "net/device_screen_wire.h"
using namespace aimp::device_screens;
using Messages = std::vector<std::vector<uint8_t>>;
static Messages Pack(const Header& h, Values& told, const Values& now, bool all) {
    Messages out; const auto n = EncodeChanges(h, told, now, all, [&](const uint8_t* b, unsigned s) { assert(s > kHeader && s <= kMost); out.emplace_back(b, b + s); }); assert(n == out.size()); return out; }
static unsigned At(unsigned movie, const char* name, unsigned nth = 0) { for (unsigned n = 0; n < kMovies[movie].count; ++n) if (!std::strcmp(kMovies[movie].nodes[n].name, name) && !nth--) return n; assert(false); return 0; }
static void SetText(Values& v, unsigned n, uint8_t prop, std::string t) { v.rows[n].text = std::move(t); v.rows[n].known |= prop; }
static void SetFrame(Values& v, unsigned n, uint16_t f) { v.rows[n].frame = f; v.rows[n].known |= Frame; }
int main() {
    // the catalog: parents before children, names, one use a movie
    for (const auto& m : kMovies) { assert(m.count && m.count < kNodesMost && Followed(m.use)); for (unsigned n = 1; n < m.count; ++n) assert(m.nodes[n].parent < n && m.nodes[n].name[0]); assert(m.nodes[0].props == Frame); }
    static Values now, told, there; uint8_t dirty[kNodesMost]{}; unsigned open = 0;
    // a hack: the first message names what is known, the next only what changed
    const unsigned dial = At(0, "tuning_indicator_mc"), symbol = At(0, "symbol_mc", 3), time = At(0, "txt_time");
    SetFrame(now, 0, 41); SetFrame(now, symbol, 4); SetText(now, time, Text, "00:12:50"); now.rows[dial].known |= Rotation | Visible; now.rows[dial].rotation = -170;
    Header h; h.movie = 0; h.use = 7; auto sent = Pack(h, told, now, true); assert(sent.size() == 1);
    Header got; assert(GetHeader(sent[0].data(), unsigned(sent[0].size()), got) && got.use == 7 && got.movie == 0 && got.kind == Kind::State);
    assert(DecodeChanges(sent[0].data(), unsigned(sent[0].size()), got, there, dirty, open) && !open);
    assert(there.rows[0].frame == 41 && there.rows[symbol].frame == 4 && there.rows[time].text == "00:12:50" && there.rows[dial].rotation == -170 && there.rows[dial].visible && dirty[dial] == (Rotation | Visible));
    assert(Pack(h, told, now, false).empty());
    now.rows[dial].rotation = -171; assert(Pack(h, told, now, false).empty()); now.rows[dial].rotation = -166; assert(Pack(h, told, now, false).size() == 1);      // a dial that trembles is no news
    now.rows[time].known = 0; assert(Pack(h, told, now, false).empty());                                                                   // its clip shows another frame
    now.rows[symbol].frame = 9; sent = Pack(h, told, now, false); assert(sent.size() == 1 && sent[0].size() == kHeader + 4);
    // a page that is turned takes its text along (Turned): another symbol, or something that comes; not a clock, not the dial
    { static Values a, b; SetFrame(a, symbol, 4); SetText(a, time, Text, "00:09:50"); a.rows[dial].known |= Rotation; b = a; assert(!Turned(kMovies[0], a, b));
      b.rows[time].text = "00:09:49"; b.rows[dial].rotation = 40; assert(!Turned(kMovies[0], a, b)); b.rows[symbol].known = 0; assert(!Turned(kMovies[0], a, b)); SetFrame(b, symbol, 5); assert(Turned(kMovies[0], a, b)); }
    // somebody comes in the middle: everything again
    assert(Pack(h, told, now, true)[0].size() > kHeader + 12);
    // a terminal's page of several messages arrives whole, and only then is it set
    told.Clear(); now.Clear(); there.Clear(); std::memset(dirty, 0, sizeof(dirty)); const unsigned page = At(5, "txt_description_text"), folder = At(5, "txt_foldername", 1); std::string words; while (words.size() < 3500) words += "SEVASTOPOL LOG ";
    SetText(now, page, Html, words); SetText(now, folder, Text, "PERSONAL"); h.movie = 5; h.glass = 0xABCD1234u; sent = Pack(h, told, now, true); assert(sent.size() == 4);
    for (size_t i = 0; i < sent.size(); ++i) {
        assert(GetHeader(sent[i].data(), unsigned(sent[i].size()), got) && got.glass == h.glass && DecodeChanges(sent[i].data(), unsigned(sent[i].size()), got, there, dirty, open));
        assert(!(dirty[page] & Html) == (i + 1 < sent.size())); }
    assert(there.rows[page].text == words && there.rows[folder].text == "PERSONAL" && !open);
    SetText(now, page, Html, ""); sent = Pack(h, told, now, false); assert(sent.size() == 1 && DecodeChanges(sent[0].data(), unsigned(sent[0].size()), h, there, dirty, open) && there.rows[page].text.empty());
    SetText(now, page, Html, std::string(9000, 'x')); std::string back; for (const auto& m : Pack(h, told, now, false)) assert(DecodeChanges(m.data(), unsigned(m.size()), h, there, dirty, open)); assert(there.rows[page].text.size() == kTextMost);
    // nothing of a wrong message is taken
    std::vector<uint8_t> bad(kHeader + 8); PutHeader(h, bad.data()); bad[kHeader] = 0; bad[kHeader + 1] = Frame; bad[kHeader + 2] = 5; bad[kHeader + 4] = 200; bad[kHeader + 5] = Frame; there.Clear();
    assert(!DecodeChanges(bad.data(), unsigned(bad.size()), h, there, dirty, open) && !there.rows[0].known); bad.resize(kHeader + 3); assert(!DecodeChanges(bad.data(), unsigned(bad.size()), h, there, dirty, open));
    bad.assign(kHeader + 4, 0); PutHeader(h, bad.data()); bad[kHeader] = uint8_t(folder); bad[kHeader + 1] = Text; bad[kHeader + 2] = 9; assert(!DecodeChanges(bad.data(), unsigned(bad.size()), h, there, dirty, open));   // longer than it is
    uint8_t head[kHeader]; PutHeader(h, head); assert(GetHeader(head, kHeader, got) && !GetHeader(head, kHeader - 1, got)); head[4] = Version + 1; assert(!GetHeader(head, kHeader, got)); head[4] = Version; head[6] = kMovieCount; assert(!GetHeader(head, kHeader, got));
    head[6] = 0; head[5] = 3; assert(!GetHeader(head, kHeader, got)); head[5] = 2; assert(GetHeader(head, kHeader, got) && got.kind == Kind::End); head[0] ^= 1; assert(!GetHeader(head, kHeader, got));
    // the frames that call the game are never shown: a code that is right or wrong here opens nothing there, "Close" closes nothing
    for (unsigned i = 0; i < kMovieCount; ++i) for (unsigned n = 1; n < kMovies[i].count; ++n) for (const auto c : kMovies[i].nodes[n].out) for (unsigned f = 1; c && f < 100; ++f) assert(FrameToShow(kMovies[i], uint8_t(n), uint16_t(f)) != c);
    for (unsigned i = 0; i < kMovieCount; ++i) for (unsigned f = 1; f < 400; ++f) { const auto s = FrameToShow(kMovies[i], 0, uint16_t(f)); for (const auto c : kMovies[i].calls) assert(!c || s != c); assert(!kMovies[i].last || s < kMovies[i].last); }
    assert(FrameToShow(kMovies[3], 0, 77) == 78 && FrameToShow(kMovies[3], 0, 76) == 75 && FrameToShow(kMovies[3], 0, 60) == 60 && FrameToShow(kMovies[5], 0, 95) == 90 && FrameToShow(kMovies[5], 3, 95) == 95);
    assert(Settled(kMovies[0], 0, 43) == 41 && Settled(kMovies[0], 0, 45) == 45 && Settled(kMovies[0], 5, 43) == 43 && Settled(kMovies[1], 0, 180) == 1 && Settled(kMovies[1], 0, 181) == 181 && Settled(kMovies[5], 0, 90) == 90);
    // whose glass it is
    assert(SameGlass(6, 1) && SameGlass(1, 6) && SameGlass(7, 1) && SameGlass(5, 5) && !SameGlass(5, 1) && !SameGlass(0, 1) && !SameGlass(4, 6) && !SameGlass(3, 1) && SameGlass(3, 3) && !SameGlass(6, 3));
    assert(!Followed(0) && Followed(3) && !Followed(4) && Followed(6) && Followed(5) && !Followed(7));
    // the Rewire box: rooms, systems, cursor and power go over, the cursor blinks by itself on both sides and is one frame on the wire
    {
        const unsigned box = 6, first = At(box, "text_mc", 0), third = At(box, "text_mc", 2), room = At(box, "text_mc", 4), left = At(box, "connections_available_txt"), used = At(box, "network_capacity_number_txt"), map = At(box, "map_component_mc");
        const auto& m = kMovies[box]; assert(!std::strcmp(m.name, "rewire") && m.use == 3 && m.load && m.once && m.count == 61);
        for (unsigned i = 0; i < kMovieCount; ++i) assert(kMovies[i].once == (i == box));
        assert(!std::strcmp(m.nodes[m.nodes[third].parent].name, "system_2_mc") && !std::strcmp(m.nodes[m.nodes[room].parent].name, "location_0_mc"));
        for (unsigned f = 1; f <= 11; ++f) {
            const auto s = Settled(m, uint8_t(first), uint16_t(f)); assert(s == (f >= 3 && f <= 5 ? 3 : f >= 8 ? 9 : f)); assert(Plays(m, uint8_t(first), s) == (s == 3 || s == 9)); assert(FrameToShow(m, uint8_t(first), s) == s);
            assert(Settled(m, uint8_t(room), uint16_t(f)) == (f >= 3 && f <= 5 ? 3 : f)); }
        // off and standing (2, 2, 2) or off and under the cursor (2, 4, 2, 4, 3): the first frame alone does not say it
        const auto look = [&](std::initializer_list<int> frames) { uint16_t was = 0, raw = 0; for (const int f : frames) { was = Settled(m, uint8_t(first), uint16_t(f), was, raw); raw = uint16_t(f); } return was; };
        assert(look({2, 2, 2}) == 2 && look({2, 4}) == 3 && look({2, 4, 2}) == 3 && look({2, 4, 2, 4, 3, 2}) == 3 && look({4, 2, 2}) == 2 && look({6, 2}) == 2 && look({8, 10, 8}) == 9 && look({3, 9, 6}) == 6 && look({9, 2}) == 2 && look({8, 8, 8}) == 9);
        { static Values v; SetFrame(v, first, 3); v.rows[first].raw = 4; assert(!Unsure(m, v)); v.rows[first].raw = 2; assert(Unsure(m, v)); v.rows[first].known = 0; assert(!Unsure(m, v)); }
        assert(!Plays(m, uint8_t(left), 1) && !Plays(m, 0, 141) && !Plays(m, uint8_t(first), 0) && !Plays(kMovies[0], 0, 41));
        // "its cursor begins", "Close", and the way out of its map, which shuts the box of the level: never shown
        assert(FrameToShow(m, 0, 132) == 131 && FrameToShow(m, 0, 150) == 149 && FrameToShow(m, 0, 141) == 141 && FrameToShow(m, uint8_t(map), 46) == 45 && FrameToShow(m, uint8_t(map), 9) == 8 && FrameToShow(m, uint8_t(map), 10) == 10);
        static Values user, sentTo, seen; uint8_t todo[kNodesMost]{}; unsigned more = 0; Header r; r.movie = uint8_t(box); r.use = 44;
        SetFrame(user, 0, 141); SetFrame(user, first, 9); SetFrame(user, third, 6); SetFrame(user, room, 6); SetText(user, left, Text, "0"); SetText(user, used, Text, "9/14");
        for (const auto& p : Pack(r, sentTo, user, true)) assert(GetHeader(p.data(), unsigned(p.size()), got) && got.movie == box && DecodeChanges(p.data(), unsigned(p.size()), got, seen, todo, more));
        assert(seen.rows[first].frame == 9 && seen.rows[third].frame == 6 && seen.rows[used].text == "9/14" && Pack(r, sentTo, user, false).empty());
        SetFrame(user, first, 3); SetText(user, left, Text, "2"); SetText(user, used, Text, "7/14"); assert(Turned(m, sentTo, user)); std::memset(todo, 0, sizeof(todo));       // the system under the cursor goes off
        const auto step = Pack(r, sentTo, user, false); assert(step.size() == 1 && DecodeChanges(step[0].data(), unsigned(step[0].size()), r, seen, todo, more));
        assert(seen.rows[first].frame == 3 && seen.rows[left].text == "2" && todo[first] == Frame && todo[left] == Text && !todo[third] && !todo[0]);
    }
    // whose load the Rewire movie is: good for one use, so nobody ever gets it used, and each load of ours is given back once
    {
        using Do = OnceMovie::Do; OnceMovie o;
        assert(o.Step(false, false, false, 1000) == Do::Nothing && o.Step(true, false, false, 1000) == Do::Load && o.asked);
        assert(o.Step(true, false, false, 1100) == Do::Nothing && o.Step(true, true, false, 1200) == Do::Nothing);                               // on its way, there
        assert(o.Step(false, true, false, 5000) == Do::Unload && !o.asked && o.Step(false, true, false, 5001) == Do::Nothing);
        assert(o.Step(true, true, false, 5002) == Do::Nothing && o.Step(true, false, false, 5100) == Do::Load);                                  // on its way out: only when it is gone
        assert(o.HandOver(true) && !o.asked && !o.HandOver(true));                                                                               // this machine's own box: ours is theirs
        assert(o.Step(true, true, true, 6000) == Do::Nothing && o.Step(true, true, false, 9000) == Do::Nothing && o.Step(true, false, false, 9100) == Do::Load);       // used: not shown again before it is gone
        assert(!o.HandOver(false) && o.owed && !o.asked && o.Step(true, true, true, 9200) == Do::Nothing);                                       // ours was still on its way: theirs goes out too
        assert(o.Step(true, true, false, 20000) == Do::Unload && !o.owed && o.Step(true, true, false, 20001) == Do::Nothing && o.Step(true, false, false, 20100) == Do::Load);
        assert(o.Step(true, false, false, 30200) == Do::Nothing && !o.asked && o.Step(true, false, false, 30201) == Do::Load);                   // a level change threw it out
        assert(o.Step(false, false, false, 30300) == Do::Nothing && o.asked && o.Step(false, true, false, 30400) == Do::Unload);                 // the partner left before it was there
    }
    {   // the terminal movie here for the partner alone (this player's raised tracker stays up): was, held by the mirror, own player at a terminal, the movie runs
        assert(!PartnersAlone(false, false, false, false) && !PartnersAlone(false, false, false, true));      // nobody's, or a level's own: retail
        assert(PartnersAlone(false, true, false, false) && PartnersAlone(true, true, false, true));           // from the asking on, not from the first picture on
        assert(PartnersAlone(true, false, false, true) && !PartnersAlone(true, false, false, false));         // given back: until it is gone
        assert(!PartnersAlone(true, true, true, true) && !PartnersAlone(true, false, true, true));            // the own player reads: retail
        assert(!PartnersAlone(false, false, false, true));                                                    // and what runs on for a moment after its own use is its own
    }
    {   // a keypad given back stands where its movie comes to rest by itself, never on a frame it only passes; the others as they were
        const auto &display = kMovies[3], &keys = kMovies[4]; assert(!std::strcmp(display.name, "keypad_display") && !std::strcmp(keys.name, "keypad_control") && display.load && keys.load && display.use == kKeypad);
        const uint16_t rests[] = {2, 3, 18, 33, 34, 49, 109, 110, 119, 153, 154};
        for (unsigned f = 1; f <= 154; ++f) { const auto r = Rest(display, uint16_t(f)); assert(std::find(std::begin(rests), std::end(rests), r) != std::end(rests) && Rest(display, r) == r && FrameToShow(display, 0, r) == r); }
        for (unsigned f = 1; f <= 20; ++f) { const auto r = Rest(keys, uint16_t(f)); assert((r == 1 || r == 2) && Rest(keys, r) == r); }
        assert(Rest(display, 60) == 119 && Rest(display, 130) == 153 && Rest(keys, 5) == 1 && Rest(keys, 12) == 2 && Rest(kMovies[0], 60) == 60);
        // what its own script asked meanwhile: in order, the same thing in a row once, a long list loses its oldest
        HeldCalls h; h.Add({"EnterCode", {}}); h.Add({"EnterCode", {}}); h.Add({"SetCodeDigit0", {{4, 7.0, ""}}}); h.Add({"SetCodeDigit0", {{4, 8.0, ""}}}); h.Add({"AccessGranted", {}});
        assert(h.calls.size() == 4 && h.calls[0].name == "EnterCode" && h.calls[2].args[0].number == 8.0 && h.calls[3].name == "AccessGranted");
        for (int i = 0; i < 200; ++i) h.Add({"SetCodeDigit0", {{4, double(i), ""}}}); assert(h.calls.size() == 64 && h.calls.back().args[0].number == 199.0);
    }
    {   // the Rewire map
        const auto op = [](MapFn f, float x = 0, float y = 0, std::string a = "", std::string b = "", int kind = 0) { MapOp o; o.fn = f; o.n[0] = x; o.n[1] = y; o.a = std::move(a); o.b = std::move(b); o.kind = int16_t(kind); return o; };
        assert(MapFnOf("Map_LoadMap") == MapFn::Load && MapFnOf("Map_switch_on_visible_location") == MapFn::RoomOn && MapFnOf("Map_highlight_off_visible_location") == MapFn::RoomOff && MapFnOf("Map_highlight_on_visible_system") == MapFn::LitOn &&
            MapFnOf("Map_transition_in") == MapFn::None && MapFnOf("Map_trans_out") == MapFn::None && MapFnOf("Map_switch_on_visible_system") == MapFn::None && MapFnOf("Map_set_map_focus") == MapFn::Focus);
        for (unsigned i = 1; i < unsigned(MapFn::Count); ++i) assert(MapFnOf(kMapCalls[i].name) == MapFn(i));
        MapOps m; assert(!m.HasMap() && m.Add(op(MapFn::Load, 0, 0, "Tech_Comms_1")) && m.HasMap());
        assert(m.Add(op(MapFn::Element, 0, 0, "Reception", "RECEPTION")) && !m.Add(op(MapFn::Element, 0, 0, "Reception", "RECEPTION")) && m.Add(op(MapFn::Element, 0, 0, "Server", "SERVER ROOM")));
        assert(m.Add(op(MapFn::System, .1f, .2f, "AI_CAMERA", "", 3)) && m.Add(op(MapFn::System, .1f, .2f, "AI_CAMERA", "", 3)) && m.Add(op(MapFn::System, .3f, .2f, "AI_DOOR", "", 1)));       // two alike are two: the chosen one is a number
        assert(m.Add(op(MapFn::Player, .5f, .5f)) && !m.Add(op(MapFn::Player, .5001f, .5f)) && m.Add(op(MapFn::Player, .52f, .5f)));
        assert(m.Add(op(MapFn::RoomOn, 0, 0, "Reception")) && !m.Add(op(MapFn::RoomOn, 0, 0, "Reception")) && m.Add(op(MapFn::RoomOff, 0, 0, "Reception")) && m.Add(op(MapFn::RoomOn, 0, 0, "Server")));
        assert(m.Add(op(MapFn::LitOn, 0)) && !m.Add(op(MapFn::LitOn, 0)) && m.Add(op(MapFn::LitOff, 0, 0, "x", "AI_CAMERA")) && !m.Add(op(MapFn::LitOff, 0, 0, "x", "AI_CAMERA")) && m.Add(op(MapFn::LitOn, 0)) && m.Add(op(MapFn::LitOn, 2)));
        const auto count = [&](MapFn f) { return std::count_if(m.ops.begin(), m.ops.end(), [&](const MapOp& o) { return o.fn == f; }); };
        assert(count(MapFn::LitOn) == 1 && !count(MapFn::LitOff) && m.ops.back().n[0] == 2 && count(MapFn::Player) == 1 && count(MapFn::System) == 3 && count(MapFn::RoomOff) == 1 && count(MapFn::RoomOn) == 1);
        assert(m.Add(op(MapFn::Element, 0, 0, "Server", "SERVER ROOM")) && !count(MapFn::RoomOn));        // named again: dim again
        // over the wire: all of it, in order, in messages that fit; who hears it ends with the same list
        for (int i = 0; i < 60; ++i) m.Add(op(MapFn::Element, 0, 0, "Room_" + std::to_string(i), std::string(40, char('A' + i % 26))));
        Header h; h.movie = 6; h.use = 9; Messages sent; EncodeMap(h, m.ops, [&](const uint8_t* b, unsigned s) { assert(s <= kMost); sent.emplace_back(b, b + s); }); assert(sent.size() > 1);
        MapOps there; Header got; for (const auto& p : sent) { std::vector<MapOp> ops; assert(GetHeader(p.data(), unsigned(p.size()), got) && got.kind == Kind::Map && DecodeMap(p.data(), unsigned(p.size()), ops)); for (const auto& o : ops) assert(there.Add(o)); }
        assert(there.ops == m.ops);
        assert(there.Add(op(MapFn::Load, 0, 0, "Tech_Comms_2")) && there.ops.size() == 1);                 // another map: everything of the one before is gone
        // a file of the game and nothing else; nothing of a wrong message is taken
        assert(MapNameGood("SCI_HOSPITALUPPER_1") && !MapNameGood("") && !MapNameGood("../x") && !MapNameGood("a.swf") && !MapNameGood(std::string(61, 'a')));
        std::vector<MapOp> none; Messages bad; EncodeMap(h, {op(MapFn::Load, 0, 0, "..")}, [&](const uint8_t* b, unsigned s) { bad.emplace_back(b, b + s); }); assert(!DecodeMap(bad[0].data(), unsigned(bad[0].size()), none) && none.empty());
        auto cut = sent[0]; cut.pop_back(); assert(!DecodeMap(cut.data(), unsigned(cut.size()), none) && none.empty()); cut = sent[0]; cut[kHeader] = 99; assert(!DecodeMap(cut.data(), unsigned(cut.size()), none));
        uint8_t head[kHeader]; h.kind = Kind::Map; PutHeader(h, head); assert(GetHeader(head, kHeader, got)); h.movie = 5; PutHeader(h, head); assert(!GetHeader(head, kHeader, got));                   // only a Rewire box has one
        for (int i = 0; i < 2000; ++i) there.Add(op(MapFn::Point, float(i), 0)); assert(there.ops.size() == kMapOpsMost);
    }
    return 0;
}