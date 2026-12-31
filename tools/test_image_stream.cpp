#undef NDEBUG
// The image as paced datagrams (net/image_stream.h) over simulated ways: how long, how much twice, and what the game's own packets notice of it.
#include "net/image_stream.h"
#include <cassert>
#include <cstdio>
#include <map>
using namespace aimp::image_stream;
namespace {
struct Way { uint32_t oneWay, jitter, lossPpm, rate /* bytes a second, 0: no limit */, tick /* ms a frame */; bool reorder = false; uint32_t swallowPpm = 0 /* of the large ones */; };
uint32_t seed = 1; uint32_t Rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
struct Result { bool done; uint32_t ms, sends, repeats, game /* longest a packet of the game's was held up behind ours */, top; bool dead, slow; uint32_t ended; };
struct Pipe {     // one direction: a queue that drains at `rate`, then the way
    const Way& w; double freeAt = 0; std::multimap<uint32_t, std::vector<uint8_t>> air; uint32_t last = 0;
    explicit Pipe(const Way& way) : w(way) {}
    uint32_t Queue(uint32_t now, size_t bytes) { const double start = freeAt > now ? freeAt : now; freeAt = start + (w.rate ? bytes * 1000.0 / w.rate : 0); return uint32_t(freeAt) - now; }
    void Send(uint32_t now, const std::vector<uint8_t>& b) {
        const uint32_t q = Queue(now, b.size() + 28); if (Rnd() % 1000000 < w.lossPpm || (b.size() > 600 && Rnd() % 1000000 < w.swallowPpm)) return;
        uint32_t at = now + q + w.oneWay + (w.jitter ? Rnd() % (w.jitter + 1) : 0); if (!w.reorder && at < last) at = last; last = at; air.emplace(at, b); }
};
Result Run(const Way& w, size_t size, uint32_t limit = 60000) {
    std::vector<uint8_t> blob(size); for (auto& b : blob) b = uint8_t(Rnd());
    Sender s; Receiver r; Pipe down(w), up(w); uint32_t t = 0xFFFFF000u; const uint32_t start = t;            // the clock wraps on the way
    Way same = w; (void)same; s.Begin(blob, 77, 0xABCD, t); r.Begin(77, 0xABCD); Result out{};
    const uint32_t base = 1000; uint32_t now = base;                                                            // the pipes' own clock
    for (; now - base < limit; ++now, ++t) {
        for (auto* p : {&down, &up}) while (!p->air.empty() && p->air.begin()->first <= now) {
            const auto b = p->air.begin()->second; p->air.erase(p->air.begin()); Frame f; assert(Decode(b.data(), unsigned(b.size()), f));
            if (p == &down) r.OnPart(f, t); else s.OnAck(f, t); }
        if ((now - base) % w.tick) continue;
        s.Step(t, [&](const std::vector<uint8_t>& b) { assert(b.size() <= 1200); down.Send(now, b); return true; });
        if (const auto a = r.Ack(t); !a.empty()) up.Send(now, a);
        out.game = (std::max)(out.game, down.Queue(now, 120));                                                  // a packet of the game's, every frame
        if (r.complete && !out.ms) { out.ms = now - base; assert(r.blob == blob); }
        if (s.done || s.dead) break;
    }
    out.done = r.complete && s.done; out.sends = s.sends; out.repeats = s.repeats; out.top = s.topRate; out.dead = s.dead; out.slow = s.slow; out.ended = now - base; (void)start; return out;
}
}
int main() {
    // Frames.
    Frame f, g; f.client = 5; auto b = Encode(f); assert(b.size() == HeaderBytes && Decode(b.data(), unsigned(b.size()), g) && g.kind == Kind::Want && g.client == 5);
    std::vector<uint8_t> piece(kPartBytes, 3); f.kind = Kind::Part; f.total = kPartBytes + 1; f.count = 2; f.index = 0; f.payload = piece.data(); f.length = kPartBytes;
    b = Encode(f); assert(b.size() == HeaderBytes + kPartBytes && b.size() <= 1200 && Decode(b.data(), unsigned(b.size()), g) && g.length == kPartBytes && g.payload[7] == 3);
    assert(!Decode(b.data(), unsigned(b.size() - 1), g)); b[5] = 2; assert(!Decode(b.data(), unsigned(b.size()), g)); f.index = 1; assert(Encode(f).empty()); f.length = 1; assert(!Encode(f).empty());
    f.total = kMaxBlob + 1; assert(Encode(f).empty());
    // The blob of frames.
    std::vector<uint8_t> blob; Append(blob, {1, 2, 3}); Append(blob, {9}); unsigned n = 0, bytes = 0;
    assert(Each(blob, [&](const uint8_t*, unsigned size) { ++n; bytes += size; }) && n == 2 && bytes == 4); blob.pop_back(); assert(!Each(blob, [](const uint8_t*, unsigned) {}));

    // 250 KB, the packed size of a level's image. The live ways: 1.1 s at 43 ms round trip, 2.4 at 90, 5.0 to 7.1 at 165 to 210 with the reliable channel.
    struct Case { const char* name; Way w; uint32_t most, game; } cases[] = {
        {"43 ms round trip", {21, 4, 2000, 0, 8}, 1300, 30},
        {"165 ms", {82, 8, 2000, 0, 8}, 1700, 30},
        {"210 ms, 0.2 % lost", {105, 8, 2000, 0, 16}, 2000, 30},
        {"210 ms, 2 % lost, out of order", {105, 20, 20000, 0, 16, true}, 3000, 30},
        {"210 ms, 5 frames a second", {105, 8, 2000, 0, 200}, 4500, 30},
        {"210 ms, a way of 256 KB/s", {105, 8, 2000, 256 * 1024, 16}, 3000, 350},
        {"210 ms, a way of 64 KB/s", {105, 8, 2000, 64 * 1024, 16}, 8000, 400},
    };
    bool good = true;
    for (const auto& c : cases) {
        uint32_t ms = 0, game = 0, repeats = 0, sends = 0; const unsigned tries = 20;
        for (unsigned i = 0; i < tries; ++i) { seed = 1000 + i * 7919; const auto r = Run(c.w, 250 * 1024); assert(r.done); ms = (std::max)(ms, r.ms); game = (std::max)(game, r.game); repeats = (std::max)(repeats, r.repeats); sends = (std::max)(sends, r.sends); }
        std::printf("%-34s slowest %4u ms, %u of %u twice, the game's packets wait %u ms at most\n", c.name, ms, repeats, sends, game);
        std::fflush(stdout); good = good && ms <= c.most && game <= c.game;
    }
    assert(good);
    // The way is cut: the sender gives up, and nothing is sent for ever.
    { const auto r = Run({105, 0, 1000000, 0, 16}, 250 * 1024); assert(!r.done && !r.ms && r.dead && !r.slow); }
    // Only the large packets are lost, the answers come through: all of them, most of them, half of them. Never more than 6 s before the reliable way
    // begins, and no 120 s of crawling (what ended the session).
    for (const uint32_t size : {250u * 1024, 620u * 1024}) for (const uint32_t swallow : {1000000u, 900000u, 750000u, 500000u, 200000u}) for (unsigned i = 0; i < 10; ++i) {
        seed = 500 + i * 7919; const auto r = Run({105, 8, 2000, 0, 16, false, swallow}, size, 130000);
        if (!i) std::printf("%4u KB, %3u %% of the large ones swallowed: %s after %u ms\n", size / 1024, swallow / 10000, r.done ? "there" : r.slow ? "too slow, the other way" : r.dead ? "no word, the other way" : "NEITHER", r.ended);
        assert(r.done || r.dead); if (swallow == 1000000) assert(r.dead && !r.slow && r.ended <= 3100); if (swallow >= 750000) assert(r.dead && r.ended <= 6000); if (r.done) assert(r.ended <= 30000); }
    // Two frames' worth, and one byte.
    assert(Run({20, 0, 0, 0, 8}, 1).done && Run({20, 0, 0, 0, 8}, kPartBytes + 1).done);
    // Another image's pieces, another friend's, and pieces after the end.
    { Receiver r; r.Begin(1, 2); Frame p; p.kind = Kind::Part; p.client = 1; p.tag = 3; p.total = 1; p.count = 1; p.payload = piece.data(); p.length = 1; assert(!r.OnPart(p, 1)); p.tag = 2; p.client = 9; assert(!r.OnPart(p, 1));
      p.client = 1; p.serial = 1; assert(r.OnPart(p, 1) && r.complete && !r.Ack(1).empty() && r.Ack(1).empty()); assert(!r.OnPart(p, 2) && !r.Ack(2).empty()); }
    std::puts("image stream PASS");
}
