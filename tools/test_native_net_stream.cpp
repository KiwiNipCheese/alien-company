#include "net/native_net_stream.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace aimp::native_net;

namespace {

constexpr uint32_t kImage = 0x00760000;   // a rebased image, as in the connected host dump

// The handler table the engine builds: entry[id] = image + descriptor + 4, ids
// in list order (the last-initialised descriptor, highest RVA, is id 0).
std::vector<uint32_t> RetailTable(uint8_t list)
{
    std::vector<uint32_t> table;
    for (int i = int(kDescriptorCount) - 1; i >= 0; --i)
        if (kDescriptors[i].list == list) table.push_back(kImage + kDescriptors[i].rva + 4);
    return table;
}

void Put(std::vector<uint8_t>& out, uint16_t id, const std::vector<uint8_t>& payload)
{
    out.push_back(uint8_t(id)); out.push_back(uint8_t(id >> 8));
    out.insert(out.end(), payload.begin(), payload.end());
}

int IdOf(uint8_t list, uint32_t rva)
{
    const auto table = RetailTable(list);
    for (size_t id = 0; id < table.size(); ++id)
        if (table[id] == kImage + rva + 4) return int(id);
    return -1;
}

void TestDescriptorTable()
{
    unsigned counts[2] = {};
    for (unsigned i = 0; i < kDescriptorCount; ++i)
    {
        const Descriptor& d = kDescriptors[i];
        assert(d.list <= Apply && d.payload <= kMaxPayload && d.receive);
        ++counts[d.list];
        for (unsigned j = i + 1; j < kDescriptorCount; ++j) assert(kDescriptors[j].rva != d.rva);
        if (d.list == Request)
        {
            const int pair = FindDescriptor(d.pair);
            // Every request relays to an apply descriptor with the same payload size.
            assert(pair >= 0 && kDescriptors[pair].list == Apply && kDescriptors[pair].payload == d.payload);
        }
        else assert(d.pair == 0);
    }
    assert(counts[Request] == 44 && counts[Apply] == 47);
    assert(counts[Request] == kListCount[Request] && counts[Apply] == kListCount[Apply]);
    // Ids measured in the connected host dump.
    assert(IdOf(Request, 0x1236520) == 38 && IdOf(Apply, 0x1236534) == 41);
    assert(IdOf(Request, 0x1237F9C) == 0 && IdOf(Apply, 0x12361A4) == 46 && IdOf(Apply, 0x123661C) == 34);
}

void TestIdMap()
{
    auto a = RetailTable(Request), b = RetailTable(Apply);
    const IdMap ma = BuildIdMap(Request, a.data(), unsigned(a.size()), kImage);
    const IdMap mb = BuildIdMap(Apply, b.data(), unsigned(b.size()), kImage);
    assert(ma.ready && ma.count == 44 && mb.ready && mb.count == 47);
    assert(ma.Payload(38) == 20 && ma.Find(38)->rva == 0x1236520 && ma.Find(38)->receive == 0x018A10);
    assert(mb.Payload(41) == 20 && mb.Payload(33) == 0 && mb.Payload(34) == 96);
    assert(ma.Payload(44) == -1 && mb.Payload(47) == -1 && ma.Payload(100) == -1 && ma.Find(63) == nullptr);

    // Not ready: wrong count, a descriptor of the other list, a duplicate, a foreign pointer, no table.
    assert(!BuildIdMap(Request, a.data(), 43, kImage).ready);
    assert(!BuildIdMap(Apply, a.data(), unsigned(a.size()), kImage).ready);
    auto dup = a; dup[5] = dup[6];
    assert(!BuildIdMap(Request, dup.data(), unsigned(dup.size()), kImage).ready);
    auto foreign = a; foreign[0] = 0x12345678;
    assert(!BuildIdMap(Request, foreign.data(), unsigned(foreign.size()), kImage).ready);
    assert(!BuildIdMap(Request, a.data(), unsigned(a.size()), kImage + 0x1000).ready);
    assert(!BuildIdMap(Request, nullptr, 44, kImage).ready);
    assert(!BuildIdMap(2, a.data(), unsigned(a.size()), kImage).ready);
}

void TestParse()
{
    auto b = RetailTable(Apply);
    const IdMap mb = BuildIdMap(Apply, b.data(), unsigned(b.size()), kImage);
    std::vector<uint8_t> buffer;
    Put(buffer, 41, std::vector<uint8_t>(20, 0x11));
    Put(buffer, 33, {});                                        // zero-size message
    Put(buffer, kMarkerId, {1, 2, 3, 4});                       // transport marker, skipped
    Put(buffer, 34, std::vector<uint8_t>(96, 0x22));
    Put(buffer, 41, std::vector<uint8_t>(20, 0x33));
    std::vector<std::pair<uint16_t, uint32_t>> seen;
    ParseResult r = Parse(buffer.data(), uint32_t(buffer.size()), mb, [&](uint16_t id, const uint8_t* p, uint32_t size) {
        if (size) assert(p[0] == (id == 34 ? 0x22 : (seen.empty() ? 0x11 : 0x33)));
        seen.push_back({id, size});
    });
    assert(!r.error && r.messages == 4 && r.markers == 1 && r.consumed == buffer.size());
    assert(seen.size() == 4 && seen[0].first == 41 && seen[1].first == 33 && seen[1].second == 0 && seen[2].second == 96);

    // A zero-size message may end the buffer exactly (62A220 passes no payload then).
    std::vector<uint8_t> tail;
    Put(tail, 33, {});
    r = Parse(tail.data(), uint32_t(tail.size()), mb, [](uint16_t, const uint8_t*, uint32_t) {});
    assert(!r.error && r.messages == 1 && r.consumed == 2);

    unsigned calls = 0;
    auto count = [&](uint16_t, const uint8_t*, uint32_t) { ++calls; };
    r = Parse(buffer.data(), uint32_t(buffer.size() - 1), mb, count);
    assert(r.error && !strcmp(r.error, "truncated_payload") && r.messages == 3 && r.consumed == buffer.size() - 22);
    std::vector<uint8_t> odd(buffer.begin(), buffer.begin() + 23);
    r = Parse(odd.data(), uint32_t(odd.size()), mb, count);
    assert(r.error && !strcmp(r.error, "truncated_id") && r.messages == 1);
    std::vector<uint8_t> marker;
    Put(marker, kMarkerId, {1, 2});
    r = Parse(marker.data(), uint32_t(marker.size()), mb, count);
    assert(r.error && !strcmp(r.error, "truncated_marker"));
    std::vector<uint8_t> unknown;
    Put(unknown, 47, std::vector<uint8_t>(8, 0));
    r = Parse(unknown.data(), uint32_t(unknown.size()), mb, count);
    assert(r.error && !strcmp(r.error, "unknown_id") && r.messages == 0 && r.consumed == 0);
    r = Parse(nullptr, 4, mb, count);
    assert(r.error && !strcmp(r.error, "null_buffer"));
    r = Parse(nullptr, 0, mb, count);
    assert(!r.error && r.messages == 0);
    // An empty map knows no id at all.
    r = Parse(buffer.data(), uint32_t(buffer.size()), IdMap{}, count);
    assert(r.error && !strcmp(r.error, "unknown_id"));
}

// The pellet pair (A24/B26) is variable: 0x28 head + 16 bytes per pellet, count
// at +24 (375D70), at most 17 (the receive's 0x138-byte stack buffer).
std::vector<uint8_t> Pellets(uint32_t count, uint8_t fill)
{
    std::vector<uint8_t> p(kPelletHead + count * kPelletBytes, fill);
    memcpy(p.data() + kPelletCountOffset, &count, 4);
    return p;
}

void TestPellets()
{
    auto b = RetailTable(Apply), a = RetailTable(Request);
    const IdMap mb = BuildIdMap(Apply, b.data(), unsigned(b.size()), kImage);
    const IdMap ma = BuildIdMap(Request, a.data(), unsigned(a.size()), kImage);
    assert(kMaxPellets == 17 && IdOf(Apply, kPelletApplyRva) == 26 && IdOf(Request, kPelletRequestRva) == 24);
    const Descriptor& b26 = *mb.Find(26);
    const Descriptor& a24 = *ma.Find(24);
    assert(VariableSize(b26) && VariableSize(a24) && !VariableSize(*mb.Find(25)));
    auto three = Pellets(3, 0x44);
    assert(RecordPayload(b26, three.data(), uint32_t(three.size())) == 0x28 + 48);
    assert(RecordPayload(a24, three.data(), uint32_t(three.size())) == 0x28 + 48);
    auto none = Pellets(0, 0x45);
    assert(RecordPayload(b26, none.data(), uint32_t(none.size())) == 0x28);
    auto full = Pellets(17, 0x46);
    assert(RecordPayload(b26, full.data(), uint32_t(full.size())) == 312);
    auto bad = Pellets(17, 0x47);
    const uint32_t eighteen = 18;
    memcpy(bad.data() + kPelletCountOffset, &eighteen, 4);
    assert(RecordPayload(b26, bad.data(), uint32_t(bad.size())) == -1);
    assert(RecordPayload(b26, three.data(), kPelletHead - 1) == -1 && RecordPayload(b26, nullptr, 100) == -1);
    assert(RecordPayload(*mb.Find(25), nullptr, 0) == 60);

    // A short pellet record does not swallow the next message.
    std::vector<uint8_t> buffer;
    Put(buffer, 26, three);
    Put(buffer, 25, std::vector<uint8_t>(60, 0x55));
    Put(buffer, 26, none);
    std::vector<std::pair<uint16_t, uint32_t>> seen;
    ParseResult r = Parse(buffer.data(), uint32_t(buffer.size()), mb, [&](uint16_t id, const uint8_t* p, uint32_t size) {
        assert(p[0] == (id == 25 ? 0x55 : seen.empty() ? 0x44 : 0x45));
        seen.push_back({id, size});
    });
    assert(!r.error && r.messages == 3 && r.consumed == buffer.size());
    assert(seen[0].second == 0x58 && seen[1].first == 25 && seen[2].second == 0x28);

    std::vector<uint8_t> broken;
    Put(broken, 26, bad);
    r = Parse(broken.data(), uint32_t(broken.size()), mb, [](uint16_t, const uint8_t*, uint32_t) {});
    assert(r.error && !strcmp(r.error, "bad_pellet_count") && r.messages == 0);
    std::vector<uint8_t> cut;
    Put(cut, 26, std::vector<uint8_t>(three.begin(), three.begin() + 20));
    r = Parse(cut.data(), uint32_t(cut.size()), mb, [](uint16_t, const uint8_t*, uint32_t) {});
    assert(r.error && !strcmp(r.error, "truncated_payload"));
    std::vector<uint8_t> shortTail;
    Put(shortTail, 26, std::vector<uint8_t>(three.begin(), three.end() - 1));
    r = Parse(shortTail.data(), uint32_t(shortTail.size()), mb, [](uint16_t, const uint8_t*, uint32_t) {});
    assert(r.error && !strcmp(r.error, "truncated_payload"));

    // The inject command takes a pellet message at its own length.
    ApplyRequest req;
    std::string hex;
    AppendHex(hex, three.data(), uint32_t(three.size()));
    assert(ParseApplyRequest("B26:" + hex, mb, req) == nullptr && req.id == 26 && req.size == 0x58 && req.bytes[0] == 0x44);
    assert(!strcmp(ParseApplyRequest("B26:" + hex + "00", mb, req), "native_apply_bad_size"));
    std::string fullHex;
    AppendHex(fullHex, full.data(), uint32_t(full.size()));
    assert(ParseApplyRequest("B26:" + fullHex, mb, req) == nullptr && req.size == 312);
    assert(!strcmp(ParseApplyRequest("B26:" + fullHex + "0000", mb, req), "native_apply_bad_size"));
}

void TestApplyRequest()
{
    auto b = RetailTable(Apply);
    const IdMap mb = BuildIdMap(Apply, b.data(), unsigned(b.size()), kImage);
    ApplyRequest r;
    // B35: 8 bytes; B33: zero-size; B44: 304 bytes.
    assert(ParseApplyRequest("B35:01000000ff60E700", mb, r) == nullptr && r.id == 35 && r.size == 8);
    assert(r.bytes[0] == 1 && r.bytes[4] == 0xFF && r.bytes[5] == 0x60 && r.bytes[6] == 0xE7 && r.bytes[7] == 0);
    assert(ParseApplyRequest("b33:", mb, r) == nullptr && r.id == 33 && r.size == 0);
    assert(ParseApplyRequest("B44:" + std::string(608, 'a'), mb, r) == nullptr && r.size == 304 && r.bytes[303] == 0xAA);
    assert(!strcmp(ParseApplyRequest("B35:01000000ff60e7", mb, r), "native_apply_bad_size"));
    assert(!strcmp(ParseApplyRequest("B35:01000000ff60e7zz", mb, r), "native_apply_bad_hex"));
    assert(!strcmp(ParseApplyRequest("B47:00000000", mb, r), "native_apply_unknown_id"));
    assert(!strcmp(ParseApplyRequest("A38:0000", mb, r), "native_apply_bad_format"));
    assert(!strcmp(ParseApplyRequest("B:00", mb, r), "native_apply_bad_format"));
    assert(!strcmp(ParseApplyRequest("B3x:00", mb, r), "native_apply_bad_format"));
    assert(!strcmp(ParseApplyRequest("B1234:00", mb, r), "native_apply_bad_format"));
    assert(!strcmp(ParseApplyRequest("B35", mb, r), "native_apply_bad_format"));
    assert(!strcmp(ParseApplyRequest("B35:01000000ff60e700", IdMap{}, r), "native_apply_map_not_ready"));
    // A refused request leaves the output untouched.
    r = ApplyRequest{};
    assert(ParseApplyRequest("B35:01000000ff60e7", mb, r) && r.id == 0 && r.size == 0);
}

void TestRecorder()
{
    auto rec = std::make_unique<Recorder>();
    auto a = RetailTable(Request), b = RetailTable(Apply);
    const IdMap maps[2] = {BuildIdMap(Request, a.data(), unsigned(a.size()), kImage), BuildIdMap(Apply, b.data(), unsigned(b.size()), kImage)};

    uint8_t payload[20] = {};
    for (uint32_t i = 0; i < 10; ++i)
    {
        payload[0] = uint8_t(i);
        rec->Hooked(Request, 38, payload, 20, i < 8 ? 0x395D75 + (i % 2) : 0x111111 * (i - 7), 1000 + i * 100);
    }
    const IdStats& s = rec->lists[Request].ids[38];
    assert(s.hooked == 10 && s.hookedBytes == 200 && s.firstMs == 1000 && s.lastMs == 1900 && !s.sizeMismatch);
    assert(s.firstCount == 3 && s.first[0].bytes[0] == 0 && s.first[2].bytes[0] == 2);
    assert(s.latestCount == 3);
    assert(s.senders[0].rva == 0x395D75 && s.senders[0].count == 4 && s.senders[1].count == 4);
    assert(s.senders[2].rva == 0x111111 && s.senders[3].rva == 0x222222 && s.otherSenders == 0);
    assert(s.perSecond[1] == 10);
    for (uint32_t i = 0; i < 6; ++i) rec->Hooked(Request, 38, payload, 20, 0x900000 + i, 2500);
    assert(rec->lists[Request].ids[38].otherSenders == 4);   // 6 sender slots, then counted as other
    rec->Hooked(Request, 38, payload, 8, 0x395D75, 2600);
    assert(rec->lists[Request].ids[38].sizeMismatch);
    rec->Hooked(Request, 70, payload, 4, 0, 3000);              // impossible id
    assert(rec->lists[Request].badIds == 1);
    rec->Hooked(Apply, 33, nullptr, 0, 0x0388B6, 5000);          // zero-size relay
    assert(rec->lists[Apply].ids[33].hooked == 1 && rec->lists[Apply].ids[33].first[0].size == 0);
    rec->Hooked(Apply, 34, payload, 20, 0x396192, (kTimelineSeconds + 5) * 1000);   // beyond the timeline: counted, not binned
    assert(rec->lists[Apply].ids[34].hooked == 1);

    // Latest samples keep the newest three, oldest first in the JSON.
    for (uint32_t i = 0; i < 5; ++i) { payload[0] = uint8_t(0xA0 + i); rec->Hooked(Apply, 41, payload, 20, 0x018A84, 6000 + i); }
    const std::string json = rec->Json(maps, 10000);
    const size_t at41 = json.find("\"id\":41,");
    assert(at41 != std::string::npos);
    const size_t latest = json.find("\"latest\":[", at41);
    assert(json.find("a2", latest) < json.find("a3", latest) && json.find("a3", latest) < json.find("a4", latest));
    assert(json.find("\"descriptor\":\"1236534\"") != std::string::npos);
    assert(json.find("\"descriptor\":\"1236520\",\"receive\":\"018A10\",\"pair\":\"1236534\",\"staticSize\":20") != std::string::npos);
    assert(json.find("[\"395D75\",") != std::string::npos);
    assert(json.find("\"timeline\":[[1,10],[2,7]]") != std::string::npos);

    // Wire buffers: per-frame counts.
    std::vector<uint8_t> frame;
    Put(frame, 41, std::vector<uint8_t>(20, 1));
    Put(frame, 41, std::vector<uint8_t>(20, 2));
    Put(frame, 34, std::vector<uint8_t>(96, 3));
    ParseResult r = rec->Wire(Apply, frame.data(), uint32_t(frame.size()), maps[Apply], 7000);
    assert(!r.error && r.messages == 3);
    r = rec->Wire(Apply, frame.data(), 22, maps[Apply], 7033);
    assert(!r.error && r.messages == 1);
    rec->Wire(Apply, frame.data(), 0, maps[Apply], 7066);
    const ListStats& l = rec->lists[Apply];
    assert(l.wire == 4 && l.buffers == 2 && l.emptyBuffers == 1 && l.maxMessagesPerBuffer == 3 && l.maxBuffer == frame.size());
    assert(l.ids[41].wire == 3 && l.ids[41].framesSeen == 2 && l.ids[41].maxPerFrame == 2 && l.ids[34].maxPerFrame == 1);
    assert(l.bufferSamples == 2 && l.bufferSampleList[0].messages == 3);
    r = rec->Wire(Apply, frame.data(), uint32_t(frame.size()), IdMap{}, 7100);
    assert(r.error && rec->lists[Apply].parseErrors == 1 && !strcmp(rec->lists[Apply].lastError, "unknown_id"));

    const std::string brief = rec->Brief();
    assert(brief.find("\"A\":{\"hooked\":17") != std::string::npos);
    assert(brief.find("38:17") != std::string::npos && brief.find("41:5") != std::string::npos);
    assert(brief.find("\"parseErrors\":1,\"lastError\":\"unknown_id\"") != std::string::npos);

    // Copyable for the writer's snapshot.
    auto copy = std::make_unique<Recorder>(*rec);
    assert(copy->lists[Request].ids[38].hooked == 17 && copy->Json(maps, 10000) == rec->Json(maps, 10000));
}

} // namespace

int main()
{
    TestDescriptorTable();
    TestIdMap();
    TestParse();
    TestPellets();
    TestApplyRequest();
    TestRecorder();
    return 0;
}
