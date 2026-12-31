#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>

// The host's image as paced datagrams with their own acknowledgements ([net] image_datagrams, default 1; load_channel.cpp). Pure.
//
// Why: Steam's reliable channel (ISteamNetworking, the only one the game's Steam has) keeps about 9 KB on the way, whatever the distance: 36 live
// transfers of the same 250 KB took 27 to 30 round trips each, 0.9 s at 25 ms, 1.1 at 43, 2.4 at 90, 5.0 to 7.1 at 165.
//
//   Want  friend -> host reliable, ahead of its Fetch: "I take datagrams". An older host does not know the frame and serves as ever; an older friend
//                         never sends it and is served as ever.
//   Part  host -> friend one piece of the packed chunk frames (checkpoint_transfer.h), at most kPartBytes, unreliable.
//   Ack   friend -> host the first piece missing and which of the next 512 are there, every kAckMs while pieces come, unreliable.
//
// Nothing of the transfer's checks changes: the pieces put together are the very frames of the reliable way, bound to the offered identity, and the
// image's SHA-256 decides. No progress for TransferStallMs: the friend fetches again, and every attempt after the first goes the reliable way.
//
// The pace: what may be on the way at once (`window`) starts at kStartParts and grows by every piece that arrives, so it doubles per round trip. The
// first piece that took kQueueMs (and what both games' frames may add) longer than the best one ends that: there is a queue somewhere, and the game's own packets stand in it too. Then,
// and whenever a round was like that, the window becomes what the way really carried in one best round trip; a round that lost three pieces and more
// than one in ten takes a third off it (one lost piece says nothing: the first rounds are small). From then on it grows by a quarter a round. Never more than kMaxRate (3 Mbit/s). The friend is on a loading screen or in the dark meanwhile.
namespace aimp::image_stream {
constexpr uint32_t Magic = 0x31444341;   // "ACD1"
constexpr unsigned HeaderBytes = 36, kPartBytes = 1120, kMapParts = 512, AckBytes = HeaderBytes + kMapParts / 8;   // a datagram stays below Steam's 1200
constexpr uint32_t kStartRate = 160 * 1024, kMaxRate = 384 * 1024, kStartParts = 16, kLeastParts = 6;               // bytes a second; pieces on the way
constexpr uint32_t kAckMs = 20, kQueueMs = 40, kDeadMs = 3000, kBurstBytes = 16 * 1024, kFirstRttMs = 300;
constexpr uint32_t kReorder = 6;         // a piece is lost when that many sent after it have arrived
constexpr uint32_t kMaxBlob = 5u * 1024 * 1024;
// A way that lets some of the large packets through and swallows the rest: every word of the friend's starts kDeadMs anew, and its own stall watch sees
// progress. Without this the pieces crawled on until the whole transfer's limit (120 s), and that ends the session. From kJudgeMs on the sender asks
// whether the reliable way, from its beginning, would be there sooner: about kReliableWindow a round trip (36 live transfers).
constexpr uint32_t kJudgeMs = 4000, kReliableWindow = 9 * 1024, kSlowSlackMs = 2000;
enum class Kind : uint8_t { Want = 1, Part, Ack };
struct Frame {
    Kind kind = Kind::Want;
    uint64_t client = 0;                 // the friend's nonce of this attempt
    uint32_t tag = 0, total = 0;         // the image (first word of its SHA-256), the bytes of all pieces together
    uint32_t index = 0, count = 0;       // Part: which of how many; Ack: the first one missing (count: none)
    uint32_t sent = 0;                   // Part: the sender's clock and the number of this sending; Ack: those of the newest piece, sent back
    uint32_t serial = 0;
    const uint8_t* payload = nullptr; uint32_t length = 0;   // Part: the piece; Ack: the map, bit 0 = index + 1
};
inline uint32_t PartCount(uint32_t total) { return (total + kPartBytes - 1) / kPartBytes; }
inline uint32_t PartLength(uint32_t total, uint32_t index) { return index + 1 < PartCount(total) ? kPartBytes : total - index * kPartBytes; }
inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }
inline bool Is(const uint8_t* in, unsigned size) { return in && size >= 4 && Get(in, 4) == Magic; }
inline bool Valid(const Frame& f) {
    if (!f.client) return false;
    switch (f.kind) {
    case Kind::Want: return !f.length && !f.total && !f.count;
    case Kind::Part: return f.payload && f.total && f.total <= kMaxBlob && f.count == PartCount(f.total) && f.index < f.count && f.length == PartLength(f.total, f.index);
    case Kind::Ack: return f.payload && f.length == kMapParts / 8 && f.total && f.total <= kMaxBlob && f.count == PartCount(f.total) && f.index <= f.count;
    }
    return false;
}
inline std::vector<uint8_t> Encode(const Frame& f) {
    std::vector<uint8_t> out; if (!Valid(f)) return out;
    out.resize(HeaderBytes + f.length); auto* p = out.data();
    Put(p, Magic, 4); p[4] = uint8_t(f.kind); p[5] = 1; Put(p + 6, 0, 2); Put(p + 8, f.client, 8); Put(p + 16, f.tag, 4); Put(p + 20, f.total, 4);
    Put(p + 24, f.index, 2); Put(p + 26, f.count, 2); Put(p + 28, f.sent, 4); Put(p + 32, f.serial, 4);
    if (f.length) std::memcpy(p + HeaderBytes, f.payload, f.length);
    return out;
}
inline bool Decode(const uint8_t* in, unsigned size, Frame& out) {      // the payload points into `in`
    if (!Is(in, size) || size < HeaderBytes || in[5] != 1) return false;
    Frame f; f.kind = Kind(in[4]); f.client = Get(in + 8, 8); f.tag = uint32_t(Get(in + 16, 4)); f.total = uint32_t(Get(in + 20, 4));
    f.index = uint32_t(Get(in + 24, 2)); f.count = uint32_t(Get(in + 26, 2)); f.sent = uint32_t(Get(in + 28, 4)); f.serial = uint32_t(Get(in + 32, 4));
    f.length = size - HeaderBytes; f.payload = f.length ? in + HeaderBytes : nullptr;
    if (!Valid(f)) return false;
    out = f; return true;
}

// The frames of the reliable way, one behind the other with their lengths.
inline void Append(std::vector<uint8_t>& blob, const std::vector<uint8_t>& frame) {
    uint8_t n[4]; Put(n, frame.size(), 4); blob.insert(blob.end(), n, n + 4); blob.insert(blob.end(), frame.begin(), frame.end());
}
template<class F> bool Each(const std::vector<uint8_t>& blob, F&& frame) {
    size_t at = 0;
    while (at < blob.size()) {
        if (blob.size() - at < 4) return false;
        const auto n = size_t(Get(blob.data() + at, 4)); at += 4;
        if (!n || n > blob.size() - at) return false;
        frame(blob.data() + at, unsigned(n)); at += n;
    }
    return true;
}

struct Sender {
    struct State { uint32_t serial = 0, at = 0; bool sent = false, there = false; };
    std::vector<uint8_t> blob; std::vector<State> parts; std::deque<uint32_t> again;
    uint64_t client = 0; uint32_t tag = 0;
    uint32_t fresh = 0, arrived = 0, way = 0, serial = 0, newest = 0, began = 0, heard = 0, last = 0;
    double credit = 0, srtt = 0, frame = 0, window = kStartParts; bool doubling = true, queued = false; uint32_t best = 0, sends = 0, repeats = 0, topRate = 0, longest = 0;
    uint32_t roundAt = 0, roundLost = 0, roundThere = 0, roundEnd = 0;
    bool active = false, done = false, dead = false, slow = false;      // slow: dead because the other way is quicker

    void Begin(std::vector<uint8_t> bytes, uint64_t forClient, uint32_t image, uint32_t now) {
        *this = {}; if (bytes.empty() || bytes.size() > kMaxBlob) return;
        blob = std::move(bytes); parts.resize(PartCount(uint32_t(blob.size()))); client = forClient; tag = image;
        began = heard = last = roundAt = now; active = true;
    }
    uint32_t Rtt() const { return srtt > 0 ? uint32_t(srtt) : kFirstRttMs; }
    bool TooSlow(uint32_t now) const {
        if (uint32_t(now - began) <= kJudgeMs) return false;
        const double left = arrived ? double(uint32_t(now - began)) * double(parts.size() - arrived) / arrived : 1e9;
        return left > double(blob.size()) / kReliableWindow * Rtt() + kSlowSlackMs;
    }
    uint32_t OnWay() const { return way; }                                  // pieces sent and not known to be there or lost
    // A piece waits for the friend's next frame, its answer for the next one here: that is no queue.
    uint32_t Slack() const { return kQueueMs + uint32_t((std::min)(frame, 250.0) * 3); }
    // Bytes a second: a little faster than the window alone would give, so that it is the window that decides.
    double Rate() const { return best ? (std::min)(double(kMaxRate), window * kPartBytes * 1250.0 / Rtt()) : double(kStartRate); }
    void Lost(uint32_t i) { if (parts[i].sent && !parts[i].there) { parts[i].sent = false; --way; again.push_back(i); ++roundLost; } }

    // send(const std::vector<uint8_t>&) -> whether it was taken.
    template<class S> void Step(uint32_t now, S&& send) {
        if (!active || done || dead) return;
        if (uint32_t(now - heard) > kDeadMs) { dead = true; return; }
        if (TooSlow(now)) { dead = slow = true; return; }
        const double rate = Rate(); frame = frame > 0 ? frame * 0.9 + uint32_t(now - last) * 0.1 : uint32_t(now - last);
        credit = (std::min)(credit + rate * uint32_t(now - last) / 1000.0, (std::max)(rate * (std::max)(0.25, uint32_t(now - last) * 0.0015), double(kBurstBytes))); last = now;
        const uint32_t late = (std::max)(300u, 2 * Rtt() + 100);
        for (uint32_t i = 0; i < fresh; ++i) if (parts[i].sent && !parts[i].there && uint32_t(now - parts[i].at) > late) Lost(i);
        while (credit >= kPartBytes) {
            uint32_t i;
            while (!again.empty() && parts[again.front()].there) again.pop_front();
            if (OnWay() >= uint32_t(window)) break;
            if (!again.empty()) i = again.front(); else if (fresh < parts.size()) i = fresh; else break;
            Frame f; f.kind = Kind::Part; f.client = client; f.tag = tag; f.total = uint32_t(blob.size()); f.count = uint32_t(parts.size()); f.index = i;
            f.length = PartLength(f.total, i); f.payload = blob.data() + size_t(i) * kPartBytes; f.sent = now; f.serial = serial + 1;
            if (!send(Encode(f))) break;
            if (!again.empty()) { again.pop_front(); ++repeats; } else ++fresh;
            parts[i].serial = ++serial; parts[i].at = now; parts[i].sent = true; ++way; ++sends; credit -= HeaderBytes + f.length;
        }
    }
    void There(uint32_t i) { if (!parts[i].there) { parts[i].there = true; if (parts[i].sent) --way; ++arrived; ++roundThere; } }
    void OnAck(const Frame& f, uint32_t now) {
        if (!active || done || f.kind != Kind::Ack || f.client != client || f.tag != tag || f.total != blob.size() || f.index > fresh) return;
        heard = now; const uint32_t before = arrived;
        for (uint32_t i = 0; i < f.index; ++i) There(i);
        for (uint32_t b = 0; b < kMapParts; ++b) if (f.payload[b / 8] >> (b % 8) & 1) if (const uint32_t i = f.index + 1 + b; i < fresh) There(i);
        if (f.serial && f.serial <= serial) {
            const uint32_t rtt = now - f.sent;
            if (rtt < 10000) { srtt = srtt > 0 ? srtt * 0.8 + rtt * 0.2 : rtt; if (!best || rtt < best) best = (std::max)(rtt, 1u); longest = (std::max)(longest, rtt);
                if (rtt > best + Slack()) { queued = true; doubling = false; } }
            newest = (std::max)(newest, f.serial);
        }
        for (uint32_t i = f.index; i < fresh; ++i) if (parts[i].sent && !parts[i].there && parts[i].serial + kReorder < newest) Lost(i);
        if (arrived == parts.size()) { done = true; return; }
        if (doubling) window += arrived - before;
        if (f.serial >= roundEnd && roundThere + roundLost) {                   // what was on the way when this round began has been answered
            if (queued) { window = (std::min)(window, double(roundThere) * best / (std::max)(uint32_t(now - roundAt), best)); doubling = false; }
            else if (roundLost >= 3 && roundLost * 10 > roundThere + roundLost) { window *= 0.7; doubling = false; }
            else if (!doubling) window += window / 4;
            window = (std::max)(window, double(kLeastParts));
            roundAt = now; roundEnd = serial + 1; roundLost = roundThere = 0; queued = false;
        }
        window = (std::min)(window, (std::max)(double(kMaxRate) * (Rtt() + 3 * kAckMs) / 1000.0 / kPartBytes, double(kStartParts)));
        topRate = (std::max)(topRate, uint32_t(Rate()));
    }
};

struct Receiver {
    std::vector<uint8_t> blob, have; uint64_t client = 0; uint32_t tag = 0, total = 0, arrived = 0, missing = 0, duplicates = 0;
    uint32_t newestSent = 0, newestSerial = 0, newestAt = 0, ackAt = 0; bool active = false, complete = false, owe = false;

    void Begin(uint64_t nonce, uint32_t image) { *this = {}; client = nonce; tag = image; active = true; }
    // True: a new piece.
    bool OnPart(const Frame& f, uint32_t now) {
        if (!active || f.kind != Kind::Part || f.client != client || f.tag != tag || (total && f.total != total)) return false;
        if (!total) { total = f.total; blob.assign(total, 0); have.assign(f.count, 0); }
        if (int32_t(f.serial - newestSerial) > 0) { newestSerial = f.serial; newestSent = f.sent; newestAt = now; }
        owe = true;
        if (have[f.index]) { ++duplicates; return false; }
        have[f.index] = 1; ++arrived; if (!complete) std::memcpy(blob.data() + size_t(f.index) * kPartBytes, f.payload, f.length);
        while (missing < have.size() && have[missing]) ++missing;
        if (arrived == have.size()) complete = true;
        return true;
    }
    // The frame to send now, empty: none. The time a piece waited here is taken out of its round trip.
    std::vector<uint8_t> Ack(uint32_t now) {
        if (!owe || !total || (!complete && ackAt && uint32_t(now - ackAt) < kAckMs)) return {};
        owe = false; ackAt = now ? now : 1; uint8_t map[kMapParts / 8]{};
        for (uint32_t b = 0; b < kMapParts; ++b) if (const uint32_t i = missing + 1 + b; i < have.size() && have[i]) map[b / 8] |= uint8_t(1u << (b % 8));
        Frame f; f.kind = Kind::Ack; f.client = client; f.tag = tag; f.total = total; f.count = uint32_t(have.size()); f.index = missing;
        f.sent = newestSent + (now - newestAt); f.serial = newestSerial; f.payload = map; f.length = sizeof(map); return Encode(f);
    }
};
}  // namespace aimp::image_stream
