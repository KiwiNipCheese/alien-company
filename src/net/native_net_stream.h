#pragma once
// The retail engine's own message layer: static facts of AI.exe sha256 DDE66521...
// and the pure stream parsing / aggregation used by the twin-only capture in
// game/native_net_capture.cpp. No Windows, no process access: unit-tested by
// tools/test_native_net_stream.cpp.
//
// Two lists of messages. A buffer is [u16 id][payload]... with the payload size
// fixed per id, except the pellet pair A24/B26 (RecordPayload); id FFFF is a
// 4-byte marker the receive loop 62A520 skips (inserted by a transport, never
// by a sender).
//   Request (list A, owner [17E1BC8]): NetSend 62A290 appends; once per frame
//     62A3F0 hands the buffer to transport->vt[+4](buffer) and dispatches it
//     locally when that returns true (or when no transport is attached).
//   Apply (list B, owner [17E1BD4]): relay 62A810 appends and applies locally at
//     once when transport->vt[+4]() says "host" (or no transport); once per frame
//     62A5C0 sends the buffer (vt[+8](buffer), vt[+10](count)) on a host, or
//     dispatches it locally on a client.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp::native_net {

enum : uint8_t { Request = 0, Apply = 1 };
inline const char* ListName(uint8_t list) { return list == Request ? "A" : "B"; }

constexpr unsigned kMaxIds = 64;          // retail: 44 request ids, 47 apply ids
constexpr unsigned kMaxPayload = 0x138;   // largest fixed payload (312 bytes)
constexpr uint16_t kMarkerId = 0xFFFF;
constexpr unsigned kMarkerBytes = 4;

// One message type. `pair` is the apply descriptor a request relays to (the
// receive function reads the apply id through request descriptor +0x10).
struct Descriptor { uint32_t rva; uint8_t list; uint16_t payload; uint32_t receive; uint32_t pair; };

// Descriptor = {+0 next, +4 receive(ctx,payload), +8 handler ctx, +C u16 id}.
// Ids are assigned at runtime in list order (62A2B0 / 62A620); the comments give
// the ids measured in a connected host dump, but the capture reads them live.
inline constexpr Descriptor kDescriptors[] = {
    {0x1236190, Request, 240, 0x014AF0, 0x12361A4},  // retail id A43
    {0x12361B4, Request,   4, 0x014C00, 0x12361C8},  // retail id A42
    {0x12361D8, Request, 304, 0x014D10, 0x12361EC},  // retail id A41
    {0x12361FC, Request,   8, 0x014E30, 0x1236210},  // retail id A40
    {0x1236220, Request,  24, 0x014F50, 0x1236234},  // retail id A39
    {0x1236520, Request,  20, 0x018A10, 0x1236534},  // retail id A38
    {0x1236544, Request,   8, 0x018B40, 0x1236558},  // retail id A37
    {0x1236568, Request,  88, 0x018C50, 0x123657C},  // retail id A36
    {0x123658C, Request,   8, 0x018D60, 0x12365A0},  // retail id A35
    {0x12365B0, Request,  16, 0x018E70, 0x12365C4},  // retail id A34
    {0x12365D4, Request,  16, 0x018FA0, 0x12365E8},  // retail id A33
    {0x12365F8, Request,   8, 0x0190C0, 0x123660C},  // retail id A32
    {0x12366F4, Request,   0, 0x038870, 0x1236708},  // retail id A31
    {0x1236718, Request,  24, 0x0389D0, 0x123672C},  // retail id A30
    {0x1237B68, Request,  96, 0x08A250, 0x1237B7C},  // retail id A29
    {0x1237B8C, Request,  24, 0x08A370, 0x1237BA0},  // retail id A28
    {0x1237BB0, Request,  36, 0x08A490, 0x1237BC4},  // retail id A27
    {0x1237BD4, Request,  20, 0x08A5B0, 0x1237BE8},  // retail id A26
    {0x1237BF8, Request,  16, 0x08A6E0, 0x1237C0C},  // retail id A25
    {0x1237C1C, Request, 312, 0x08A780, 0x1237C30},  // retail id A24
    {0x1237C40, Request,  60, 0x08A8B0, 0x1237C54},  // retail id A23
    {0x1237C64, Request,  36, 0x08AA40, 0x1237C78},  // retail id A22
    {0x1237C88, Request,  36, 0x08AB50, 0x1237C9C},  // retail id A21
    {0x1237CAC, Request,  20, 0x08AC70, 0x1237CC0},  // retail id A20
    {0x1237CD0, Request,  20, 0x08ADB0, 0x1237CE4},  // retail id A19
    {0x1237CF4, Request,  20, 0x08AEF0, 0x1237D08},  // retail id A18
    {0x1237D18, Request,  24, 0x08AFA0, 0x1237D2C},  // retail id A17
    {0x1237D3C, Request,   8, 0x08B150, 0x1237D50},  // retail id A16
    {0x1237D60, Request,   8, 0x08B260, 0x1237D74},  // retail id A15
    {0x1237D84, Request,   8, 0x08B370, 0x1237D98},  // retail id A14
    {0x1237DA8, Request,   8, 0x08B480, 0x1237DBC},  // retail id A13
    {0x1237DCC, Request,  16, 0x08B590, 0x1237DE0},  // retail id A12
    {0x1237DF0, Request,  32, 0x08B7C0, 0x1237E04},  // retail id A11
    {0x1237E14, Request,  20, 0x08B8E0, 0x1237E28},  // retail id A10
    {0x1237E38, Request,  32, 0x08BA10, 0x1237E4C},  // retail id A9
    {0x1237E5C, Request,  40, 0x08BB20, 0x1237E70},  // retail id A8
    {0x1237E80, Request,  20, 0x08BC40, 0x1237E94},  // retail id A7
    {0x1237EA4, Request,  32, 0x08BD70, 0x1237EB8},  // retail id A6
    {0x1237EC8, Request,  32, 0x08BE80, 0x1237EDC},  // retail id A5
    {0x1237EEC, Request,  12, 0x08BF90, 0x1237F00},  // retail id A4
    {0x1237F10, Request,  32, 0x08C0B0, 0x1237F24},  // retail id A3
    {0x1237F34, Request,  56, 0x08C1C0, 0x1237F48},  // retail id A2
    {0x1237F68, Request,   8, 0x08C350, 0x1237F7C},  // retail id A1
    {0x1237F9C, Request,   4, 0x08C4D0, 0x1237FB0},  // retail id A0
    {0x12361A4, Apply, 240, 0x014A70, 0},  // retail id B46
    {0x12361C8, Apply,   4, 0x014B90, 0},  // retail id B45
    {0x12361EC, Apply, 304, 0x014C90, 0},  // retail id B44
    {0x1236210, Apply,   8, 0x014DB0, 0},  // retail id B43
    {0x1236234, Apply,  24, 0x014EC0, 0},  // retail id B42
    {0x1236534, Apply,  20, 0x018980, 0},  // retail id B41
    {0x1236558, Apply,   8, 0x018AC0, 0},  // retail id B40
    {0x123657C, Apply,  88, 0x018BD0, 0},  // retail id B39
    {0x12365A0, Apply,   8, 0x018CE0, 0},  // retail id B38
    {0x12365C4, Apply,  16, 0x018DF0, 0},  // retail id B37
    {0x12365E8, Apply,  16, 0x018F10, 0},  // retail id B36
    {0x123660C, Apply,   8, 0x019040, 0},  // retail id B35
    {0x123661C, Apply,  96, 0x019150, 0},  // retail id B34 (host-only sender 396140)
    {0x1236708, Apply,   0, 0x0388E0, 0},  // retail id B33
    {0x123672C, Apply,  24, 0x038940, 0},  // retail id B32
    {0x1237B7C, Apply,  96, 0x08A1D0, 0},  // retail id B31
    {0x1237BA0, Apply,  24, 0x08A2E0, 0},  // retail id B30
    {0x1237BC4, Apply,  36, 0x08A410, 0},  // retail id B29
    {0x1237BE8, Apply,  20, 0x08A520, 0},  // retail id B28
    {0x1237C0C, Apply,  16, 0x08A660, 0},  // retail id B27
    {0x1237C30, Apply, 312, 0x08A820, 0},  // retail id B26
    {0x1237C54, Apply,  60, 0x08A940, 0},  // retail id B25
    {0x1237C78, Apply,  36, 0x08A9C0, 0},  // retail id B24
    {0x1237C9C, Apply,  36, 0x08AAD0, 0},  // retail id B23
    {0x1237CC0, Apply,  20, 0x08ABE0, 0},  // retail id B22
    {0x1237CE4, Apply,  20, 0x08AD20, 0},  // retail id B21
    {0x1237D08, Apply,  20, 0x08AE60, 0},  // retail id B20
    {0x1237D2C, Apply,  24, 0x08B040, 0},  // retail id B19
    {0x1237D50, Apply,   8, 0x08B0D0, 0},  // retail id B18
    {0x1237D74, Apply,   8, 0x08B1E0, 0},  // retail id B17
    {0x1237D98, Apply,   8, 0x08B2F0, 0},  // retail id B16
    {0x1237DBC, Apply,   8, 0x08B400, 0},  // retail id B15
    {0x1237DE0, Apply,  16, 0x08B510, 0},  // retail id B14
    {0x1237E04, Apply,  32, 0x08B740, 0},  // retail id B13
    {0x1237E28, Apply,  20, 0x08B850, 0},  // retail id B12
    {0x1237E4C, Apply,  32, 0x08B990, 0},  // retail id B11
    {0x1237E70, Apply,  40, 0x08BAA0, 0},  // retail id B10
    {0x1237E94, Apply,  20, 0x08BBB0, 0},  // retail id B9
    {0x1237EB8, Apply,  32, 0x08BCF0, 0},  // retail id B8 (host-only sender 3E14B0)
    {0x1237EDC, Apply,  32, 0x08BE00, 0},  // retail id B7 (host-only sender 3E1540)
    {0x1237F00, Apply,  12, 0x08BF10, 0},  // retail id B6
    {0x1237F24, Apply,  32, 0x08C030, 0},  // retail id B5
    {0x1237F48, Apply,  56, 0x08C140, 0},  // retail id B4
    {0x1237F58, Apply,  60, 0x08C250, 0},  // retail id B3
    {0x1237F7C, Apply,   8, 0x08C2D0, 0},  // retail id B2
    {0x1237F8C, Apply,   8, 0x08C3E0, 0},  // retail id B1
    {0x1237FB0, Apply,   4, 0x08C460, 0},  // retail id B0
};
constexpr unsigned kDescriptorCount = sizeof(kDescriptors) / sizeof(kDescriptors[0]);
constexpr unsigned kListCount[2] = {44, 47};

inline int FindDescriptor(uint32_t rva)
{
    for (unsigned i = 0; i < kDescriptorCount; ++i)
        if (kDescriptors[i].rva == rva) return int(i);
    return -1;
}

// The pellet pair (request A24, apply B26) is the one variable-size message:
// its receives (08A780, 08A820) copy count * 16 + 0x28 bytes (375D70 / 385360,
// count at +24) into a 0x138-byte stack buffer and return that size. Every
// other receive returns its fixed size. kDescriptors[].payload holds the
// maximum (17 pellets) for these two.
constexpr uint32_t kPelletRequestRva = 0x1237C1C, kPelletApplyRva = 0x1237C30;
constexpr uint32_t kPelletHead = 0x28, kPelletBytes = 16, kPelletCountOffset = 0x24;
constexpr uint32_t kMaxPellets = (kMaxPayload - kPelletHead) / kPelletBytes;   // 17
inline bool VariableSize(const Descriptor& d) { return d.rva == kPelletRequestRva || d.rva == kPelletApplyRva; }

// Bytes one record of `d` occupies after its id: the fixed size, or the pellet
// head plus `count` pellets. -1 when `available` does not hold the pellet head
// or the count could not fit the receive's stack buffer.
inline int RecordPayload(const Descriptor& d, const uint8_t* payload, uint32_t available)
{
    if (!VariableSize(d)) return d.payload;
    if (!payload || available < kPelletHead) return -1;
    uint32_t count = 0;
    memcpy(&count, payload + kPelletCountOffset, 4);
    if (count > kMaxPellets) return -1;
    return int(kPelletHead + count * kPelletBytes);
}

// id -> descriptor index for one list, read from the owner's handler table
// (owner+8 data, owner+C count). Each entry is image + descriptor RVA + 4.
struct IdMap
{
    int16_t index[kMaxIds];
    unsigned count = 0;
    bool ready = false;
    IdMap() { for (auto& i : index) i = -1; }
    int Payload(uint32_t id) const
    {
        if (id >= kMaxIds || index[id] < 0) return -1;
        return kDescriptors[index[id]].payload;
    }
    const Descriptor* Find(uint32_t id) const { return id < kMaxIds && index[id] >= 0 ? &kDescriptors[index[id]] : nullptr; }
};

// Ready only when the table has exactly the retail count for that list and
// every entry is one of that list's descriptors, each at most once.
inline IdMap BuildIdMap(uint8_t list, const uint32_t* entries, unsigned count, uint32_t image)
{
    IdMap map;
    if (!entries || list > Apply || count != kListCount[list] || count > kMaxIds) return map;
    bool used[kDescriptorCount] = {};
    for (unsigned id = 0; id < count; ++id)
    {
        const int at = entries[id] >= image + 4 ? FindDescriptor(entries[id] - image - 4) : -1;
        if (at < 0 || kDescriptors[at].list != list || used[at]) return IdMap{};
        used[at] = true;
        map.index[id] = int16_t(at);
    }
    map.count = count;
    map.ready = true;
    return map;
}

struct ParseResult { unsigned messages = 0, markers = 0; uint32_t consumed = 0; const char* error = nullptr; };

// Walks one native buffer exactly as the receive loops do; stops at the first
// id the map does not know or a truncated record. fn(id, payload, size).
template <class Fn>
ParseResult Parse(const uint8_t* data, uint32_t size, const IdMap& map, Fn&& fn)
{
    ParseResult r;
    uint32_t at = 0;
    if (!data && size) { r.error = "null_buffer"; return r; }
    while (at < size)
    {
        if (size - at < 2) { r.error = "truncated_id"; break; }
        uint16_t id = 0;
        memcpy(&id, data + at, 2);
        if (id == kMarkerId)
        {
            if (size - at - 2 < kMarkerBytes) { r.error = "truncated_marker"; break; }
            at += 2 + kMarkerBytes;
            ++r.markers;
            continue;
        }
        const Descriptor* d = map.Find(id);
        if (!d) { r.error = "unknown_id"; break; }
        const int payload = RecordPayload(*d, data + at + 2, size - at - 2);
        if (payload < 0) { r.error = size - at - 2 < kPelletHead ? "truncated_payload" : "bad_pellet_count"; break; }
        if (size - at - 2 < uint32_t(payload)) { r.error = "truncated_payload"; break; }
        fn(id, data + at + 2, uint32_t(payload));
        at += 2 + uint32_t(payload);
        ++r.messages;
    }
    r.consumed = at;
    return r;
}

// "B<id>:<hex>" (the text after twin-native-apply:) -> one apply message whose
// payload has exactly that id's fixed size. Returns nullptr when valid, else
// the mailbox result string.
struct ApplyRequest { uint16_t id = 0, size = 0; uint8_t bytes[kMaxPayload] = {}; };
inline const char* ParseApplyRequest(const std::string& text, const IdMap& applyMap, ApplyRequest& out)
{
    const size_t colon = text.find(':');
    if (text.size() < 3 || (text[0] != 'B' && text[0] != 'b') || colon == std::string::npos || colon < 2 || colon > 3)
        return "native_apply_bad_format";
    unsigned id = 0;
    for (size_t i = 1; i < colon; ++i)
    {
        if (text[i] < '0' || text[i] > '9') return "native_apply_bad_format";
        id = id * 10 + unsigned(text[i] - '0');
    }
    if (!applyMap.ready) return "native_apply_map_not_ready";
    const Descriptor* d = applyMap.Find(id);
    if (!d || d->list != Apply) return "native_apply_unknown_id";
    const size_t hexLength = text.size() - colon - 1;
    if (VariableSize(*d) ? (hexLength % 2 || hexLength > size_t(d->payload) * 2) : hexLength != size_t(d->payload) * 2)
        return "native_apply_bad_size";
    auto nibble = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    ApplyRequest r;
    r.id = uint16_t(id);
    r.size = uint16_t(hexLength / 2);
    for (size_t i = 0; i < hexLength; i += 2)
    {
        const int hi = nibble(text[colon + 1 + i]), lo = nibble(text[colon + 2 + i]);
        if (hi < 0 || lo < 0) return "native_apply_bad_hex";
        r.bytes[i / 2] = uint8_t(hi << 4 | lo);
    }
    // A pellet message must be exactly as long as its own count says.
    if (VariableSize(*d) && RecordPayload(*d, r.bytes, r.size) != int(r.size)) return "native_apply_bad_size";
    out = r;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Aggregation. Not thread-safe: the capture serialises every call.
// ---------------------------------------------------------------------------
constexpr unsigned kSamples = 3, kSenders = 6, kTimelineSeconds = 1800, kBufferSamples = 12, kBufferSampleBytes = 2048;

struct Sample { uint32_t ms = 0; uint16_t size = 0; uint8_t bytes[kMaxPayload] = {}; };
struct SenderTally { uint32_t rva = 0, count = 0; };

struct IdStats
{
    uint64_t hooked = 0, hookedBytes = 0;   // seen entering NetSend / relay
    uint64_t wire = 0;                      // seen in a buffer handed to the transport
    uint32_t firstMs = 0, lastMs = 0, framesSeen = 0, maxPerFrame = 0;
    uint32_t sizeSeen = 0;
    bool sizeMismatch = false;
    SenderTally senders[kSenders];
    uint32_t otherSenders = 0;
    Sample first[kSamples], latest[kSamples];
    uint8_t firstCount = 0, latestCount = 0, latestNext = 0;
    uint16_t perSecond[kTimelineSeconds] = {};
};

struct BufferSample { uint32_t ms = 0, size = 0, messages = 0; uint8_t bytes[kBufferSampleBytes] = {}; };

struct ListStats
{
    uint64_t hooked = 0, hookedBytes = 0, wire = 0, wireBytes = 0, buffers = 0, emptyBuffers = 0, parseErrors = 0;
    uint32_t maxBuffer = 0, maxMessagesPerBuffer = 0, badIds = 0, markers = 0;
    const char* lastError = "";
    IdStats ids[kMaxIds];
    BufferSample bufferSampleList[kBufferSamples];
    uint32_t bufferSamples = 0;
};

inline void AppendHex(std::string& out, const uint8_t* bytes, uint32_t size)
{
    static const char digits[] = "0123456789abcdef";
    out.reserve(out.size() + size * 2);
    for (uint32_t i = 0; i < size; ++i) { out += digits[bytes[i] >> 4]; out += digits[bytes[i] & 15]; }
}

class Recorder
{
public:
    ListStats lists[2];

    // One message entering NetSend (Request) or the relay (Apply).
    void Hooked(uint8_t list, uint32_t id, const uint8_t* payload, uint32_t size, uint32_t sender, uint32_t ms)
    {
        if (list > Apply) return;
        ListStats& l = lists[list];
        if (id >= kMaxIds) { ++l.badIds; return; }
        IdStats& s = l.ids[id];
        ++l.hooked; l.hookedBytes += size;
        if (!s.hooked) { s.firstMs = ms; s.sizeSeen = size; }
        else if (s.sizeSeen != size) s.sizeMismatch = true;
        ++s.hooked; s.hookedBytes += size; s.lastMs = ms;
        if (ms / 1000 < kTimelineSeconds && s.perSecond[ms / 1000] < 0xFFFF) ++s.perSecond[ms / 1000];
        Tally(s, sender);
        const uint32_t kept = size < kMaxPayload ? size : kMaxPayload;
        if (s.firstCount < kSamples) Keep(s.first[s.firstCount++], payload, kept, ms);
        Keep(s.latest[s.latestNext], payload, kept, ms);
        s.latestNext = uint8_t((s.latestNext + 1) % kSamples);
        if (s.latestCount < kSamples) ++s.latestCount;
    }

    // One buffer handed to the transport (one frame of one list).
    ParseResult Wire(uint8_t list, const uint8_t* data, uint32_t size, const IdMap& map, uint32_t ms)
    {
        ParseResult r;
        if (list > Apply) return r;
        ListStats& l = lists[list];
        if (!size) { ++l.emptyBuffers; return r; }
        uint32_t perFrame[kMaxIds] = {};
        r = Parse(data, size, map, [&](uint16_t id, const uint8_t*, uint32_t bytes) {
            ++perFrame[id]; ++l.wire; l.wireBytes += bytes + 2;
        });
        ++l.buffers;
        l.markers += r.markers;
        if (size > l.maxBuffer) l.maxBuffer = size;
        if (r.messages > l.maxMessagesPerBuffer) l.maxMessagesPerBuffer = r.messages;
        if (r.error) { ++l.parseErrors; l.lastError = r.error; }
        for (unsigned id = 0; id < kMaxIds; ++id)
            if (perFrame[id])
            {
                IdStats& s = l.ids[id];
                s.wire += perFrame[id]; ++s.framesSeen;
                if (perFrame[id] > s.maxPerFrame) s.maxPerFrame = perFrame[id];
            }
        if (l.bufferSamples < kBufferSamples)
        {
            BufferSample& b = l.bufferSampleList[l.bufferSamples++];
            b.ms = ms; b.size = size; b.messages = r.messages;
            memcpy(b.bytes, data, size < kBufferSampleBytes ? size : kBufferSampleBytes);
        }
        return r;
    }

    // Per-list totals and "id:count" for status.json.
    std::string Brief() const
    {
        std::string out = "{";
        for (uint8_t list = 0; list < 2; ++list)
        {
            const ListStats& l = lists[list];
            char head[256];
            snprintf(head, sizeof(head), "%s\"%s\":{\"hooked\":%llu,\"wire\":%llu,\"buffers\":%llu,\"parseErrors\":%llu,\"lastError\":\"%s\",\"ids\":\"",
                     list ? "," : "", ListName(list), static_cast<unsigned long long>(l.hooked), static_cast<unsigned long long>(l.wire),
                     static_cast<unsigned long long>(l.buffers), static_cast<unsigned long long>(l.parseErrors), l.lastError);
            out += head;
            bool first = true;
            for (unsigned id = 0; id < kMaxIds; ++id)
            {
                const IdStats& s = l.ids[id];
                if (!s.hooked && !s.wire) continue;
                char item[48];
                snprintf(item, sizeof(item), "%s%u:%llu", first ? "" : " ", id, static_cast<unsigned long long>(s.hooked ? s.hooked : s.wire));
                out += item;
                first = false;
            }
            out += "\"}";
        }
        return out + "}";
    }

    // Full per-id detail for native-net.json. `nowMs` closes open rates.
    std::string Json(const IdMap maps[2], uint32_t nowMs) const
    {
        std::string out = "{";
        for (uint8_t list = 0; list < 2; ++list)
        {
            const ListStats& l = lists[list];
            char head[512];
            snprintf(head, sizeof(head),
                     "%s\"%s\":{\"hooked\":%llu,\"hookedBytes\":%llu,\"wire\":%llu,\"wireBytes\":%llu,\"buffers\":%llu,\"emptyBuffers\":%llu,"
                     "\"maxBuffer\":%u,\"maxMessagesPerBuffer\":%u,\"markers\":%u,\"parseErrors\":%llu,\"lastError\":\"%s\",\"badIds\":%u,\"ids\":[",
                     list ? "," : "", ListName(list), static_cast<unsigned long long>(l.hooked), static_cast<unsigned long long>(l.hookedBytes),
                     static_cast<unsigned long long>(l.wire), static_cast<unsigned long long>(l.wireBytes), static_cast<unsigned long long>(l.buffers),
                     static_cast<unsigned long long>(l.emptyBuffers), l.maxBuffer, l.maxMessagesPerBuffer, l.markers,
                     static_cast<unsigned long long>(l.parseErrors), l.lastError, l.badIds);
            out += head;
            bool firstId = true;
            for (unsigned id = 0; id < kMaxIds; ++id)
            {
                const IdStats& s = l.ids[id];
                if (!s.hooked && !s.wire) continue;
                const Descriptor* d = maps[list].Find(id);
                const double span = s.hooked > 1 ? (s.lastMs - s.firstMs) / 1000.0 : 0.0;
                char row[640];
                snprintf(row, sizeof(row),
                         "%s{\"id\":%u,\"descriptor\":\"%07X\",\"receive\":\"%06X\",\"pair\":\"%07X\",\"staticSize\":%d,\"sizeSeen\":%u,\"sizeMismatch\":%s,"
                         "\"hooked\":%llu,\"hookedBytes\":%llu,\"wire\":%llu,\"firstMs\":%u,\"lastMs\":%u,\"activeRatePerS\":%.3f,\"overallRatePerS\":%.3f,"
                         "\"framesSeen\":%u,\"maxPerFrame\":%u,\"otherSenders\":%u,\"senders\":[",
                         firstId ? "" : ",", id, d ? d->rva : 0, d ? d->receive : 0, d ? d->pair : 0, d ? int(d->payload) : -1, s.sizeSeen,
                         s.sizeMismatch ? "true" : "false", static_cast<unsigned long long>(s.hooked), static_cast<unsigned long long>(s.hookedBytes),
                         static_cast<unsigned long long>(s.wire), s.firstMs, s.lastMs, span > 0 ? (s.hooked - 1) / span : 0.0,
                         nowMs ? s.hooked * 1000.0 / nowMs : 0.0, s.framesSeen, s.maxPerFrame, s.otherSenders);
                out += row;
                firstId = false;
                bool firstSender = true;
                for (const auto& t : s.senders)
                {
                    if (!t.count) continue;
                    char item[48];
                    snprintf(item, sizeof(item), "%s[\"%06X\",%u]", firstSender ? "" : ",", t.rva, t.count);
                    out += item;
                    firstSender = false;
                }
                out += "],\"first\":[";
                for (unsigned i = 0; i < s.firstCount; ++i) AppendSample(out, s.first[i], i == 0);
                out += "],\"latest\":[";
                for (unsigned i = 0; i < s.latestCount; ++i)
                {
                    // Oldest first.
                    const unsigned at = (s.latestNext + kSamples - s.latestCount + i) % kSamples;
                    AppendSample(out, s.latest[at], i == 0);
                }
                out += "],\"timeline\":[";
                bool firstSecond = true;
                for (unsigned t = 0; t < kTimelineSeconds; ++t)
                {
                    if (!s.perSecond[t]) continue;
                    char item[32];
                    snprintf(item, sizeof(item), "%s[%u,%u]", firstSecond ? "" : ",", t, s.perSecond[t]);
                    out += item;
                    firstSecond = false;
                }
                out += "]}";
            }
            out += "],\"bufferSamples\":[";
            for (uint32_t i = 0; i < l.bufferSamples; ++i)
            {
                const BufferSample& b = l.bufferSampleList[i];
                char item[96];
                snprintf(item, sizeof(item), "%s{\"ms\":%u,\"size\":%u,\"messages\":%u,\"hex\":\"", i ? "," : "", b.ms, b.size, b.messages);
                out += item;
                AppendHex(out, b.bytes, b.size < kBufferSampleBytes ? b.size : kBufferSampleBytes);
                out += "\"}";
            }
            out += "]}";
        }
        return out + "}";
    }

private:
    static void Keep(Sample& sample, const uint8_t* payload, uint32_t size, uint32_t ms)
    {
        sample.ms = ms;
        sample.size = uint16_t(size);
        if (payload && size) memcpy(sample.bytes, payload, size);
    }
    static void Tally(IdStats& s, uint32_t sender)
    {
        for (auto& t : s.senders)
            if (t.count && t.rva == sender) { ++t.count; return; }
        for (auto& t : s.senders)
            if (!t.count) { t.rva = sender; t.count = 1; return; }
        ++s.otherSenders;
    }
    static void AppendSample(std::string& out, const Sample& sample, bool first)
    {
        char head[48];
        snprintf(head, sizeof(head), "%s{\"ms\":%u,\"hex\":\"", first ? "" : ",", sample.ms);
        out += head;
        AppendHex(out, sample.bytes, sample.size);
        out += "\"}";
    }
};

} // namespace aimp::native_net
