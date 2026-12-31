#include "game/native_event_relay.h"

#include "core/config.h"
#include "core/crash_record.h"
#include "core/log.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include "game/full_player_ownership.h"
#include "game/native_health_sync.h"
#include "game/native_net_capture.h"
#include "game/npc_position_native.h"
#include "game/npc_kind.h"
#include "game/npc_paired_native.h"
#include "net/native_net_stream.h"
#include "net/session_timeouts.h"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#pragma intrinsic(_ReturnAddress)

// Native event relay, game side. Contract and evidence: native_event_relay.h.

namespace aimp {
namespace {
namespace ne = native_event;
namespace nn = native_net;
namespace nw = native_event_wire;

// --- retail AI.exe (sha256 DDE66521...), RVAs ---------------------------------
constexpr uintptr_t kApplyOwnerRva = 0x17E1BD4;      // [VA 01BE1BD4] = world+54
constexpr uintptr_t kRequestOwnerRva = 0x17E1BC8;    // [VA 01BE1BC8] = world+50 (client: drops the copy's hit requests)
constexpr uintptr_t kFrameReturnRva = 0x62A5D0;      // 62A5C0 asks IsHost once per frame
constexpr uintptr_t kEchoReturnRva = 0x62A4DC;       // 62A4C0 "applying a host message on a client"
constexpr uintptr_t kWorldRva = 0x12F0C88;           // world; [world+0] = network-entity registry
constexpr uintptr_t kCharacterVtable = 0xEF5D80;
constexpr uintptr_t kBulletReactionRva = 0x3CE020;   // character proxies' B25 slot (+34)
constexpr uint32_t kOwnerTableData = 0x08, kOwnerTableCount = 0x0C, kOwnerApplied = 0x24, kOwnerApplying = 0x2C;
// Registry layout as 3B4E40 reads it: count +418, sorted 12-byte entries
// {leaf, parent, u16 slot} at +41C, proxies at +318[slot].
constexpr uint32_t kRegCount = 0x418, kRegEntries = 0x41C, kRegProxies = 0x318, kRegStride = 12, kRegMax = 64;
// Character proxy vtables by kind (3CBF40): player, Alien, Android, human kinds.
constexpr uintptr_t kProxyVtables[] = {0xEF5AF0, 0xEF5BB0, 0xEF5B50, 0xEF5A90, 0xEF5C70, 0xEF5C10};
constexpr uint32_t kProxyBody = 0x24, kProxySlotBullet = 0x34, kProxySlotFilter = 0x04;
constexpr uint32_t kBodyId = 0x50, kBodyLeaf = 0x54, kBodyParent = 0x58, kBodySpec = 0x64, kBodyHealth = 0x33C, kBodyPaired = 0x297;
constexpr uint32_t kSpecPlayer = 0x1C, kSpecLocal = 0x1F;
constexpr uintptr_t kCharacterTable = 0x1307A48;     // 18 bodies, B0 apart
// The friend's blows (27B720, what a player's swing does itself): the pair of the two is reserved (2774C0), the Joe is told that it caught the swing (A18, 254430).
constexpr uintptr_t kReserveRva = 0x2774C0, kSendWordRva = 0x254430, kMeleeEventRva = 0x392AB0, kStrikeVtable = 0xEAC4C8;
constexpr uint32_t kBodyMind = 0x34B4, kMindSwungAt = 0x824, kBodyLimits = 0x1154, kLimitsBlow = 0x2B0, kBodyAction = 0x36C;
constexpr uint32_t kStrikeTarget = 0x48, kStrikeDone = 0x54, kStrikeLands = 0x68;   // action 2F: whom it strikes; its impact came; it still may land (265340)
constexpr float kSwingReachM = 5.5f;                 // as far as 27A290 ever looks for a target

struct Signature { uintptr_t rva; uint8_t size; uint8_t bytes[48]; };
const Signature kSignatures[] = {
    {0x62A4A0, 16, {0x8B,0x09,0x85,0xC9,0x75,0x03,0xB0,0x01,0xC3,0x8B,0x01,0x8B,0x50,0x04,0xFF,0xE2}},     // IsHost(owner)
    {0x62A4C5, 27, {0x85,0xC0,0x74,0x1D,0x80,0x78,0x2C,0x00,0x74,0x17,0x8B,0x08,0x85,0xC9,0x74,0x11,
                    0x8B,0x01,0x8B,0x50,0x04,0xFF,0xD2,0x84,0xC0,0x75,0x06}},                               // echo check: +2C && !IsHost
    {0x62A5C0, 24, {0x56,0x8B,0xF1,0x8B,0x0E,0x85,0xC9,0x74,0x13,0x8B,0x01,0x8B,0x50,0x04,0xFF,0xD2,
                    0x84,0xC0,0x75,0x08,0x8B,0xCE,0x5E,0xE9}},                                              // apply update: IsHost
    {0x62A5E2, 30, {0x8B,0x0E,0x85,0xC9,0x74,0x18,0x8B,0x11,0x8D,0x46,0x14,0x50,0x8B,0x42,0x08,0xFF,
                    0xD0,0x8B,0x0E,0x8B,0x11,0x8B,0x46,0x24,0x8B,0x52,0x10,0x50,0xFF,0xD2}},                // vt[+8](&buffer), vt[+10](count)
    {0x62A7CB, 17, {0x8B,0x0E,0x85,0xC9,0x74,0x0B,0x8B,0x11,0x8B,0x42,0x04,0xFF,0xD0,0x84,0xC0,0x74,0x20}}, // relay: local apply when IsHost
    {0x62A435, 18, {0x8B,0x0F,0x85,0xC9,0x74,0x0C,0x8B,0x01,0x8B,0x50,0x04,0x56,0xFF,0xD2,0x84,0xC0,
                    0x74,0x08}},                                                                            // request flush: vt[+4](&buffer) then dispatch
    {0x62A22E, 3, {0x8B,0x48,0x08}},                                                                        // dispatch reads the request size after vt[+4]
    {0x3B4E40, 48, {0x83,0xEC,0x08,0x53,0x8B,0x5C,0x24,0x10,0x55,0x8B,0x6C,0x24,0x18,0x56,0x57,0x8B,
                    0xF9,0x8B,0x87,0x18,0x04,0x00,0x00,0x6A,0x00,0x8D,0x04,0x40,0x8D,0x4C,0x24,0x14,
                    0x51,0x8D,0x84,0x87,0x1C,0x04,0x00,0x00,0x50,0x8D,0x97,0x1C,0x04,0x00,0x00,0x52}},      // registry lookup: +418 / +41C, stride 12
    {0x3B4EBA, 11, {0x0F,0xB7,0xC0,0x8B,0x84,0x87,0x18,0x03,0x00,0x00,0x5F}},                              // slot -> proxies +318
    {0x3969C0, 35, {0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0x57,0x08,0x83,0xEC,0x08,0x8B,0xC4,0x89,0x10,
                    0x8B,0x57,0x0C,0x89,0x50,0x04,0x8B,0x41,0xFC,0x8B,0x50,0x0C,0x83,0xC1,0xFC,0xFF,0xD2,0x8B,0xF0}}, // B25 apply: target pair at +8
    {0x390CA0, 22, {0xF3,0x0F,0x10,0x44,0x24,0x04,0xDB,0x44,0x24,0x08,0x8B,0x44,0x24,0x08,0x56,0x8B,
                    0xF1,0xF3,0x0F,0x11,0x46,0x38}},                                                        // DoT arm: +38 duration
    {0x390CBE, 4, {0xC6,0x46,0x34,0x01}},                                                                   // DoT arm: +34 = 1
    {0x3CE70E, 8, {0x80,0x7E,0x34,0x00,0x74,0x07,0x8B,0xCE}},                                               // pre-update ticks DoT only when +34
    {0x39F8C3, 24, {0x0F,0xB7,0x4E,0x40,0x0F,0xB7,0x46,0x1C,0x57,0x0F,0xBF,0xF9,0x8B,0xD0,0x3B,0xFA,
                    0x5F,0x7D,0x08,0x2B,0xC1,0x66,0x89,0x46}},                                              // DoT tick writes HP +1C directly
};

constexpr unsigned kQueue = 128, kApplyPerFrame = 8, kRecords = 16, kWatch = 8, kScratch = 1 << 16;
constexpr uint32_t kTwinWindowMs = 1500;

struct NativeVector { uint32_t allocator; const uint8_t* data; uint32_t size; uint32_t capacity; };
struct FakeTransport { const void* const* vtable; };

uintptr_t g_base = 0;
bool g_signatureChecked = false, g_signaturesOk = false;

// --- shared state (g_lock). No engine code runs while it is held. -----------
SRWLOCK g_lock = SRWLOCK_INIT;
struct Identity { ne::Players players; uintptr_t localBody = 0, copyBody = 0; uint32_t generation = 0; };
NativeEventRole g_role = NativeEventRole::None;
Identity g_identity;
uintptr_t g_owner = 0, g_requestOwner = 0;
const char* g_transportKind = "none";
const char* g_requestTransportKind = "none";
uint32_t g_attachments = 0, g_foreign = 0;

struct Out { nw::Event event; uint32_t capturedAt = 0; };
Out g_out[kQueue];
unsigned g_outHead = 0, g_outCount = 0;
struct In { nw::Event event; uint32_t sequence = 0, receivedAt = 0, generation = 0; };
In g_in[kQueue];
unsigned g_inHead = 0, g_inCount = 0;
// Script damage to the client's own player: captured there, applied to the copy on the host. One machine uses it one way only.
constexpr unsigned kScript = 32;
In g_script[kScript];
unsigned g_scriptHead = 0, g_scriptCount = 0;
ne::Recent<16> g_copyScript;   // host: what a script here already did to the copy
struct ScriptStats { uint32_t queued = 0, taken = 0, received = 0, applied = 0, refused = 0, already = 0, lastAmount = 0; } g_scriptStats;
bool QueueScript(const nw::Event& event, uint32_t receivedAt, uint32_t generation)   // caller holds g_lock
{
    if (g_scriptCount == kScript) { ++g_scriptStats.refused; return false; }
    In& in = g_script[(g_scriptHead + g_scriptCount++) % kScript];
    in = In{};
    in.event = event; in.receivedAt = receivedAt; in.generation = generation;
    return true;
}

In g_blast[kScript];
unsigned g_blastHead = 0, g_blastCount = 0;
ne::BlastLedger g_blastLedger;   // host
struct BlastStats { uint32_t queued = 0, taken = 0, received = 0, applied = 0, already = 0, refused = 0, copyYielded = 0; } g_blastStats;
bool QueueBlast(const nw::Event& event, uint32_t receivedAt, uint32_t generation)   // caller holds g_lock
{
    if (g_blastCount == kScript) { ++g_blastStats.refused; return false; }
    In& in = g_blast[(g_blastHead + g_blastCount++) % kScript];
    in = In{};
    in.event = event; in.receivedAt = receivedAt; in.generation = generation;
    return true;
}

// What the friend's own shots struck on its screen: queued there, struck here on the host.
constexpr unsigned kFriend = 64;
In g_friend[kFriend];
unsigned g_friendHead = 0, g_friendCount = 0;
bool g_friendTells = false;   // host: this friend tells its hits, those of its copy are dropped
// A Joe that holds this player: the held body stands before it, and what struck the Joe on one screen strikes the held one on the other (shot_frees_client, the bolt gun). There the shot of either counts, once: by the friend's word or by its copy, whichever is first.
ne::BlastLedger g_holderLedger;
bool g_friendBlows = false;   // host: its blows at Joes too ([net] friend_blows of both)
ne::SwingLedger g_swings;     // host
std::atomic<bool> g_blowsMiss{false};   // twin only
// client: starts told, catches that came before the impact and after it; host: starts, what became of them, the copy's swings
struct BlowStats {
    uint32_t starts = 0, inTime = 0, late = 0;
    uint32_t swings = 0, finishes = 0, caught = 0, notified = 0, struck = 0, neverLanded = 0, twice = 0, finishedByCopy = 0, finishedHere = 0, refused = 0;
    uint32_t copyTold = 0, copyOwn = 0, copyNobody = 0, tooFar = 0;     // tooFar: swings that its Joe would have answered with the counter-blow (2E5A90 from 1.45 m on)
} g_blowStats;
struct FriendStats { uint32_t queued = 0, taken = 0, received = 0, applied = 0, refused = 0, copyDropped = 0, damage = 0; } g_friendStats;
bool QueueFriend(const nw::Event& event, uint32_t receivedAt, uint32_t generation)   // caller holds g_lock
{
    if (g_friendCount == kFriend) { ++g_friendStats.refused; return false; }
    In& in = g_friend[(g_friendHead + g_friendCount++) % kFriend];
    in = In{};
    in.event = event; in.receivedAt = receivedAt; in.generation = generation;
    return true;
}

constexpr unsigned kExtraSkips = 6;   // after the ClientVerdict values
enum : unsigned { kSkipStale = unsigned(ne::ClientVerdict::Count), kSkipGeneration, kSkipDescriptor, kSkipPayload, kSkipSource, kSkipFault };
const char* SkipName(unsigned i)
{
    if (i < unsigned(ne::ClientVerdict::Count)) return ne::ClientVerdictName(ne::ClientVerdict(i));
    switch (i) {
    case kSkipStale: return "stale";
    case kSkipGeneration: return "generation_changed";
    case kSkipDescriptor: return "descriptor_refused";
    case kSkipPayload: return "bad_payload";
    case kSkipSource: return "source_unmapped";
    default: return "receive_faulted";
    }
}
struct Stats {
    uint32_t frames = 0, buffers = 0, parseErrors = 0, unexpectedSlots = 0;
    const char* lastParseError = "";
    // host
    uint32_t captured[32] = {}, hostVerdicts[unsigned(ne::HostVerdict::Count)] = {}, queued = 0, taken = 0, dropped = 0;
    // client
    uint32_t submitted = 0, refused = 0, applied[32] = {}, skips[unsigned(ne::ClientVerdict::Count) + kExtraSkips] = {};
    uint32_t appliedTotal = 0, skippedTotal = 0, echoSuppressed = 0, isHostDuringReplay = 0, dotSuppressed = 0;
    uint32_t localHealthWrites = 0, local[32] = {}, doubled = 0, firstApplyThread = 0;
    // client request transport: the copy's own hit requests dropped before dispatch
    uint32_t requestBuffers = 0, requestParseErrors = 0, suppressed[32] = {};
};
Stats g_stats;
struct Record {
    uint32_t ms = 0, sequence = 0, bodyId = 0, returned = 0;
    uint8_t id = 0, verdict = 0;
    bool host = false, applied = false, faulted = false, dot = false, twin = false;
    ne::Role roles[3] = {};
    ne::Pair target, source, extra;
    uint16_t hpBefore = 0, hpAfter = 0, weapon = 0, size = 0;
};
Record g_records[kRecords];
unsigned g_recordNext = 0, g_recordCount = 0;
ne::Pair g_watch[kWatch];
unsigned g_watchNext = 0;
ne::Recent<64> g_localRecent, g_appliedRecent;

// Frame thread only.
thread_local bool t_replaying = false;
uint8_t* g_scratch = nullptr;
uint8_t* g_requestScratch = nullptr;
nn::IdMap g_map, g_requestMap;
uint32_t g_mapTable = 0, g_requestMapTable = 0;
std::atomic<bool> g_mapReady{false};

uint32_t Now() { return GetTickCount(); }
bool Copy(uintptr_t at, void* out, size_t n)
{
    if (!at) return false;
    __try { memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
uint16_t Half(uintptr_t at) { uint16_t v = 0; return Copy(at, &v, 2) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : 0; }
bool ReadFn(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
bool PutBytes(uintptr_t at, const void* in, size_t n)
{
    __try { memcpy(reinterpret_cast<void*>(at), in, n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeCas(uintptr_t at, uint32_t expected, uint32_t desired, uint32_t& previous)
{
    __try { previous = uint32_t(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(at), LONG(desired), LONG(expected))); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SignaturesOk()
{
    if (g_signatureChecked) return g_signaturesOk;
    g_signatureChecked = true;
    if (!g_base) g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    for (const Signature& s : kSignatures) {
        uint8_t actual[48] = {};
        if (!Copy(g_base + s.rva, actual, s.size) || memcmp(actual, s.bytes, s.size)) {
            AIMP_ERR("native events: code at %06X differs from the analysed retail contract; relay stays off", unsigned(s.rva));
            return g_signaturesOk = false;
        }
    }
    // Every character proxy kind routes bullets to the same receiver.
    for (uintptr_t vt : kProxyVtables)
        if (Word(g_base + vt + kProxySlotBullet) != g_base + kBulletReactionRva) {
            AIMP_ERR("native events: proxy vtable %06X slot +34 is not 3CE020; relay stays off", unsigned(vt));
            return g_signaturesOk = false;
        }
    return g_signaturesOk = true;
}

// --- the engine's network-entity registry (world+00) --------------------------
struct Character {
    bool registered = false, character = false, bodyMatches = false, player = false, local = false, paired = false;
    uintptr_t proxy = 0, body = 0;
    uint32_t id = 0, health = 0, kind = 0;   // health packed: current | maximum << 16; kind: npc_kind.h
};
bool IsCharacterProxy(uint32_t vt)
{
    for (uintptr_t v : kProxyVtables) if (vt == g_base + v) return true;
    return false;
}
Character Lookup(const ne::Pair& pair)
{
    Character c;
    const uint32_t world = Word(g_base + kWorldRva), reg = world ? Word(world) : 0;
    const uint32_t count = reg ? Word(reg + kRegCount) : 0;
    if (!reg || count > kRegMax) return c;
    for (uint32_t i = 0; i < count; ++i) {
        const uintptr_t e = reg + kRegEntries + i * kRegStride;
        if (Word(e) != pair.leaf || Word(e + 4) != pair.parent) continue;
        const uint16_t slot = Half(e + 8);
        if (slot >= kRegMax) return c;
        c.proxy = Word(reg + kRegProxies + slot * 4u);
        break;
    }
    c.registered = c.proxy != 0;
    if (!c.registered) return c;
    c.character = IsCharacterProxy(Word(c.proxy));
    if (!c.character) return c;
    c.body = Word(c.proxy + kProxyBody);
    c.bodyMatches = c.body && Word(c.body) == g_base + kCharacterVtable && Word(c.body + kBodyLeaf) == pair.leaf &&
                    Word(c.body + kBodyParent) == pair.parent;
    if (!c.bodyMatches) return c;
    const uint32_t spec = Word(c.body + kBodySpec);
    c.player = spec && Byte(spec + kSpecPlayer);
    c.kind = spec ? Word(spec + 4) : 0;
    c.local = !spec || Byte(spec + kSpecLocal);   // an unreadable spec counts as owned: never applied
    c.paired = Byte(c.body + kBodyPaired) != 0;
    c.id = Word(c.body + kBodyId);
    c.health = Word(c.body + kBodyHealth);
    return c;
}

// The living body of a pair, in a grab or not.
uintptr_t BodyByPair(const ne::Pair& pair)
{
    for (unsigned i = 0; pair.Valid() && i < 18; ++i) {
        const uintptr_t body = Word(g_base + kCharacterTable + i * 0xB0);
        if (body && Word(body) == g_base + kCharacterVtable && Word(body + kBodyLeaf) == pair.leaf && Word(body + kBodyParent) == pair.parent) return body;
    }
    return 0;
}
uint32_t KindOf(uintptr_t body) { const uint32_t spec = body ? Word(body + kBodySpec) : 0; return spec ? Word(spec + 4) : 0; }

// Who a hit is at. In a grab the pair is registered under the grab itself, so the leaf tells an NPC there.
ne::Struck StruckBy(const ne::Pair& target)
{
    const Character c = Lookup(target);
    const bool known = c.character && c.bodyMatches;
    ne::Struck s;
    s.npc = known ? !c.player : c.registered && target.leaf == ne::kNpcLeaf;
    s.person = known && !c.player && c.kind >= 3 && c.kind != npc_kind::HeavyAndroid && npc_kind::Generic(c.kind);
    s.alien = s.npc && (known ? c.kind : KindOf(BodyByPair(target))) == npc_kind::Alien;
    return s;
}

// Static retail id of a descriptor (its list position, as the engine numbers them).
int RetailId(const nn::Descriptor* d)
{
    if (!d) return -1;
    int id = 0;
    for (int i = int(nn::kDescriptorCount) - 1; i >= 0; --i) {
        if (nn::kDescriptors[i].list != d->list) continue;
        if (&nn::kDescriptors[i] == d) return id;
        ++id;
    }
    return -1;
}
int RetailApplyId(const nn::Descriptor* d) { return d && d->list == nn::Apply ? RetailId(d) : -1; }

// Frame thread: an owner's handler table -> id map (cached by table).
bool RefreshMap(uint8_t list, uintptr_t owner, nn::IdMap& map, uint32_t& table)
{
    const uint32_t data = Word(owner + kOwnerTableData), count = Word(owner + kOwnerTableCount);
    if (map.ready && table == data) return true;
    uint32_t entries[nn::kMaxIds] = {};
    if (!data || count > nn::kMaxIds || !Copy(data, entries, count * 4)) return false;
    nn::IdMap fresh = nn::BuildIdMap(list, entries, count, uint32_t(g_base));
    if (!fresh.ready) return false;
    map = fresh; table = data;
    return true;
}
bool RefreshMap(uintptr_t owner)
{
    if (!RefreshMap(nn::Apply, owner, g_map, g_mapTable)) return false;
    g_mapReady.store(true, std::memory_order_release);
    return true;
}

// Caller holds g_lock.
void Remember(const Record& r)
{
    g_records[g_recordNext] = r;
    g_recordNext = (g_recordNext + 1) % kRecords;
    if (g_recordCount < kRecords) ++g_recordCount;
    if (!r.target.Valid()) return;
    for (const ne::Pair& w : g_watch) if (w == r.target) return;
    g_watch[g_watchNext] = r.target;
    g_watchNext = (g_watchNext + 1) % kWatch;
}

// --- host: classify the frame's relayed buffer --------------------------------
void Capture(int id, const uint8_t* payload, uint32_t size, const Identity& identity, uint32_t now)
{
    const ne::Policy* p = ne::Find(uint8_t(id));
    if (!p || p->rule != ne::Rule::Relay || ne::PayloadBytes(uint8_t(id), payload, size) != int(size)) return;
    Record r;
    r.ms = now; r.id = uint8_t(id); r.host = true; r.size = uint16_t(size);
    r.target = ne::ReadPair(payload + p->target);
    if (p->source >= 0) r.source = ne::ReadPair(payload + p->source);
    if (p->extra >= 0) r.extra = ne::ReadPair(payload + p->extra);
    if (id == 25 || id == 26) memcpy(&r.weapon, payload + 0x18, 2);
    const Character c = Lookup(r.target);
    ne::HostTarget t;
    t.registered = c.registered; t.character = c.character && c.bodyMatches; t.player = c.player;
    t.hostLocal = c.body && c.body == identity.localBody; t.hostCopy = c.body && c.body == identity.copyBody;
    ne::Role role = ne::Role::Shared;
    const bool shown = Config::Get().hitFeedback && ne::HitShown(uint8_t(id)) && r.source.Valid() &&
        ne::RoleOnHost(r.source, identity.players) == ne::Role::Shared;
    const ne::HostVerdict verdict = ne::DecideOnHost(t, role, shown);
    r.verdict = uint8_t(verdict); r.bodyId = c.id; r.hpBefore = r.hpAfter = uint16_t(c.health);
    r.roles[0] = role;
    if (p->source >= 0) r.roles[1] = ne::RoleOnHost(r.source, identity.players);
    if (p->extra >= 0) r.roles[2] = ne::RoleOnHost(r.extra, identity.players);
    AcquireSRWLockExclusive(&g_lock);
    ++g_stats.captured[id & 31];
    if (t.hostCopy && ne::ScriptHit(uint8_t(id), payload, size, identity.players.copy))
        g_copyScript.Add(uint8_t(id), ne::HitKey(uint8_t(id), payload, size), now);
    ++g_stats.hostVerdicts[unsigned(verdict)];
    if (verdict == ne::HostVerdict::Relay) {
        if (g_outCount == kQueue) ++g_stats.dropped;
        else {
            Out& o = g_out[(g_outHead + g_outCount++) % kQueue];
            o = Out{};
            o.event.id = uint8_t(id); o.event.size = uint16_t(size);
            for (unsigned i = 0; i < 3; ++i) o.event.roles[i] = r.roles[i];
            memcpy(o.event.payload, payload, size);
            o.capturedAt = now;
            ++g_stats.queued;
            r.applied = true;
        }
    }
    Remember(r);
    const uint32_t seen = g_stats.captured[id & 31];
    ReleaseSRWLockExclusive(&g_lock);
    if (id >= 19 && id <= 24) crash_record::Note("a strike or grab event (id, target)", uint32_t(id), r.target.parent);
    if (seen <= ((id == 20 || id == 21 || id == 24) ? 400u : 20u) || seen % 100 == 0)   // melee: did a blow count (B24) or was it caught (B20)
        AIMP_INFO("native events: host B%d target %08X:%08X (id %u hp %u, %s, role %s) source %08X:%08X %s",
                  id, r.target.leaf, r.target.parent, c.id, c.health & 0xFFFF, ne::HostVerdictName(verdict), ne::RoleName(role),
                  r.source.leaf, r.source.parent, verdict == ne::HostVerdict::Relay ? "queued" : "not relayed");
}

// --- client: one relayed event through its own receive -----------------------
using Receive_t = uint32_t(__cdecl*)(void* ctx, const void* payload);
bool CallReceive(Receive_t receive, void* ctx, const void* payload, uint32_t& returned, uint32_t& code)
{
    __try { returned = receive(ctx, payload); return true; }
    __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The engine's own table entry for a message, exactly what 62A520 would call.
bool FindReceive(uint8_t id, const uint8_t* payload, uint16_t size, uintptr_t owner, uint32_t& receive, uint32_t& ctx)
{
    int runtime = -1;
    for (unsigned i = 0; i < g_map.count && runtime < 0; ++i)
        if (RetailApplyId(g_map.Find(i)) == id) runtime = int(i);
    const nn::Descriptor* d = runtime >= 0 ? g_map.Find(unsigned(runtime)) : nullptr;
    const uint32_t table = Word(owner + kOwnerTableData), entry = table && runtime >= 0 ? Word(table + runtime * 4u) : 0;
    return d && entry == g_base + d->rva + 4 && (receive = Word(entry)) != 0 && receive == g_base + d->receive && (ctx = Word(entry + 4)) != 0 &&
           nn::RecordPayload(*d, payload, size) == int(size);
}

// Host: damage a script did to the friend on its own machine, given to its copy through the copy's own receiver
// (full_player_ownership.cpp Struck: source is the copy itself). The health follows on the player lane.
void ApplyScriptHit(const In& in, const Identity& identity, uintptr_t owner)
{
    const uint32_t now = Now();
    const auto& e = in.event;
    const ne::Pair copy = identity.players.copy;
    const char* why = nullptr;
    uint8_t payload[ne::kMaxPayload] = {};
    memcpy(payload, e.payload, e.size);
    const uint32_t amount = ne::HitAmount(e.id, payload, e.size);
    uint32_t receive = 0, ctx = 0, returned = 0, code = 0;
    Character c;
    if (in.generation != CharacterSpawnGeneration() || identity.generation != in.generation) why = "generation_changed";
    else if (now - in.receivedAt + e.age > session_timeouts::kOrderedEventMaxAgeMs) why = "stale";
    else if (!copy.Valid() || !amount) why = "no_copy";
    else {
        c = Lookup(copy);
        AcquireSRWLockShared(&g_lock);
        const bool already = g_copyScript.Near(e.id, ne::HitKey(e.id, payload, e.size), now, kTwinWindowMs);
        ReleaseSRWLockShared(&g_lock);
        if (already) why = "a_script_here_did_it";
        else if (!c.character || !c.bodyMatches || c.body != identity.copyBody) why = "copy_not_addressable";
        else if (!(c.health & 0xFFFF)) why = "copy_dead";
        else {
            ne::WritePair(payload, copy);
            ne::WritePair(payload + 8, copy);
            ne::WritePair(payload + 16, ne::Pair{});
            if (!FindReceive(e.id, payload, e.size, owner, receive, ctx)) why = "descriptor_refused";
        }
    }
    uint16_t before = uint16_t(c.health), after = before;
    if (!why) {
        auto* applying = reinterpret_cast<volatile uint8_t*>(owner + kOwnerApplying);
        const uint8_t previous = *applying;
        *applying = 1;
        if (!CallReceive(reinterpret_cast<Receive_t>(uintptr_t(receive)), reinterpret_cast<void*>(uintptr_t(ctx)), payload, returned, code)) why = "receive_faulted";
        *applying = previous;
        after = Half(c.body + kBodyHealth);
    }
    AcquireSRWLockExclusive(&g_lock);
    if (!why) { ++g_scriptStats.applied; g_scriptStats.lastAmount = amount; }
    else if (!strcmp(why, "a_script_here_did_it")) ++g_scriptStats.already;
    else ++g_scriptStats.refused;
    const uint32_t n = g_scriptStats.applied + g_scriptStats.already + g_scriptStats.refused;
    ReleaseSRWLockExclusive(&g_lock);
    if (n <= 40 || n % 50 == 0)
        AIMP_INFO("native events: script damage of the friend, B%u worth %u: %s, copy hp %u -> %u, code %08X", e.id, amount, why ? why : "applied", before, after, code);
}

// Host: an NPC the friend's blast struck on its screen, struck here by its copy through the NPC's own receiver (3CE020: damage, stun, the Alien's retreat
// gauge; in a grab the grab's own, 25E470: a stun ends the hold).
void ApplyBlastHit(const In& in, const Identity& identity, uintptr_t owner)
{
    const uint32_t now = Now();
    const auto& e = in.event;
    const ne::Pair copy = identity.players.copy, target = ne::ReadPair(e.payload + 8);
    const char* why = nullptr;
    uint8_t payload[ne::kMaxPayload] = {};
    memcpy(payload, e.payload, e.size);
    uint16_t ammo = 0; float fire[3] = {}, at[3] = {}, apart = -1;
    memcpy(&ammo, payload + 0x18, 2); memcpy(fire, payload + 0x20, 12);
    uint32_t receive = 0, ctx = 0, returned = 0, code = 0;
    Character c;
    uintptr_t body = 0;
    if (in.generation != CharacterSpawnGeneration() || identity.generation != in.generation) why = "generation_changed";
    else if (now - in.receivedAt + e.age > session_timeouts::kOrderedEventMaxAgeMs) why = "stale";
    else if (!copy.Valid()) why = "no_copy";
    else {
        c = Lookup(target);
        const bool grab = c.registered && !c.character && target.leaf == ne::kNpcLeaf;
        body = grab ? BodyByPair(target) : c.character && c.bodyMatches && !c.player && c.local ? c.body : 0;
        if (!body) why = "no_such_npc";
        else if (!Half(body + kBodyHealth)) why = "dead";
        else if (Byte(body + 0x2DA)) why = "out_of_the_world";                       // the Alien, in its vents by now (37A300)
        else if (!Copy(body + 0x70, at, sizeof(at))) why = "no_such_npc";
        else {
            apart = std::sqrt((at[0] - fire[0]) * (at[0] - fire[0]) + (at[1] - fire[1]) * (at[1] - fire[1]) + (at[2] - fire[2]) * (at[2] - fire[2]));
            ne::WritePair(payload, copy);
            ne::WritePair(payload + 16, ne::Pair{});
            if (!(apart <= ne::BlastReachM(ammo))) why = "too_far";
            else if (!FindReceive(e.id, payload, e.size, owner, receive, ctx)) why = "descriptor_refused";
        }
    }
    if (!why) {
        AcquireSRWLockExclusive(&g_lock);
        const bool first = g_blastLedger.First(target, ammo, true, now);
        ReleaseSRWLockExclusive(&g_lock);
        if (!first) why = "the_copy_did_it";
    }
    uint16_t before = body ? Half(body + kBodyHealth) : 0, after = before;
    if (!why) {
        auto* applying = reinterpret_cast<volatile uint8_t*>(owner + kOwnerApplying);
        const uint8_t previous = *applying;
        *applying = 1;
        if (!CallReceive(reinterpret_cast<Receive_t>(uintptr_t(receive)), reinterpret_cast<void*>(uintptr_t(ctx)), payload, returned, code)) why = "receive_faulted";
        *applying = previous;
        after = Half(body + kBodyHealth);
    }
    AcquireSRWLockExclusive(&g_lock);
    if (!why) ++g_blastStats.applied;
    else if (!strcmp(why, "the_copy_did_it")) ++g_blastStats.already;
    else ++g_blastStats.refused;
    const uint32_t n = g_blastStats.applied + g_blastStats.already + g_blastStats.refused;
    ReleaseSRWLockExclusive(&g_lock);
    if (n <= 100 || n % 50 == 0)
        AIMP_INFO("native events: the friend's blast struck id %u on its screen, ammo %u worth %u: %s; %.2f m from the fire here, hp %u -> %u, code %08X",
                  body ? Word(body + kBodyId) : 0, ammo, ne::HitAmount(e.id, payload, e.size), why ? why : "struck here", apart, before, after, code);
}

// --- the friend's blows (native_event_policy.h SwingLedger). The three calls are what 27B720 and 265260 make for a player's own swing.
bool BlowsSupported()
{
    static int ok = -1;
    if (ok < 0) {
        static const uint8_t reserve[] = {0x8B,0x54,0x24,0x1C,0xF3,0x0F,0x7E,0x44,0x24,0x14,0x83,0xEC,0x0C};
        static const uint8_t send[] = {0x55,0x8B,0xEC,0x56,0x57,0x8B,0xF9,0xE8}, event[] = {0x83,0xEC,0x08,0x53,0x55,0x56,0x8B,0x74,0x24,0x18,0x33,0xDB};
        uint8_t actual[16] = {};
        ok = Copy(g_base + kReserveRva, actual, sizeof(reserve)) && !memcmp(actual, reserve, sizeof(reserve)) &&
             Copy(g_base + kSendWordRva, actual, sizeof(send)) && !memcmp(actual, send, sizeof(send)) &&
             Copy(g_base + kMeleeEventRva, actual, sizeof(event)) && !memcmp(actual, event, sizeof(event));
        if (!ok) AIMP_WARN("native events: code at 2774C0/254430/392AB0 differs from the analysed retail contract; the friend's blows at Joes stay with its copy");
    }
    return ok != 0;
}
// A Joe caught the swing of `player` (27BAAF..27BBB0): both are taken for each other, and it is told; its own mind grabs.
bool TellCaught(const ne::Pair& player, const ne::Pair& joe)
{
    using ReserveFn = bool(__thiscall*)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    using SendFn = void(__thiscall*)(uintptr_t, const void*, uint32_t);
    const uint32_t world = Word(g_base + kWorldRva), registry = world ? Word(world) : 0;
    if (!registry) return false;
    __try {
        if (!reinterpret_cast<ReserveFn>(g_base + kReserveRva)(registry, player.leaf, player.parent, joe.leaf, joe.parent, 0, 0, 0)) return false;
        const uint32_t word[5] = {player.leaf, player.parent, joe.leaf, joe.parent, ne::kCaughtWord};
        reinterpret_cast<SendFn>(g_base + kSendWordRva)(registry + 0x58, word, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The event of a blow as 265260 makes it: its worth out of the striker's own table and the standing of the two here, not out of the friend's message.
void BlowEvent(uintptr_t striker, uintptr_t struck, uint8_t* payload)
{
    using EventFn = void*(__thiscall*)(void*, uintptr_t, uintptr_t, uint32_t, const void*);
    uint8_t where[16], made[36] = {};
    memcpy(where, payload + 0x10, sizeof(where));
    __try { reinterpret_cast<EventFn>(g_base + kMeleeEventRva)(made, striker, struck, 0, where); memcpy(payload, made, sizeof(made)); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// Host: the one that was told of a swing may attack again (25C5FF, the end of a strike).
void SwingOver(const ne::Pair& target)
{
    const uintptr_t body = BodyByPair(target), mind = body ? Word(body + kBodyMind) : 0;
    if (!mind || Word(Word(mind) + 0x50) != g_base + 0xA4610) return;
    const uint8_t none = 0;
    PutBytes(mind + kMindSwungAt, &none, 1);
}
// Host: the friend starts a swing at this NPC, or a finishing blow.
void ApplyFriendSwing(const In& in, const Identity& identity, uintptr_t owner)
{
    const uint32_t now = Now();
    const auto& e = in.event;
    const ne::Pair copy = identity.players.copy, target = ne::ReadPair(e.payload + 8);
    const bool finish = e.id == ne::kWordId;
    const char* why = nullptr;
    const char* what = finish ? "a finishing blow" : "it may land";
    uintptr_t body = 0;
    if (in.generation != CharacterSpawnGeneration() || identity.generation != in.generation) why = "generation_changed";
    else if (now - in.receivedAt + e.age > session_timeouts::kOrderedEventMaxAgeMs) why = "stale";
    else if (!copy.Valid() || !identity.copyBody) why = "no_copy";
    else {
        const ne::Struck at = StruckBy(target);
        body = BodyByPair(target);
        if (!at.npc || at.alien || !body) why = "no_such_npc";
    }
    bool caught = false, tooFar = false;
    if (!why) {
        ne::Pair over;
        AcquireSRWLockExclusive(&g_lock);
        const bool ends = g_swings.NoticeOver(now, over, true);
        g_swings.Begin(target, finish, now);
        ReleaseSRWLockExclusive(&g_lock);
        if (ends) SwingOver(over);
        if (!finish) {
            const auto answer = NpcPairedNativeCatches(body, identity.copyBody);
            caught = answer == NpcCatch::Yes && TellCaught(copy, target);
            if (answer == NpcCatch::TooFar) { tooFar = true; what = "it would answer with its counter-blow; it may land"; }
            uint8_t payload[ne::kMaxPayload] = {};
            memcpy(payload, e.payload, e.size);
            ne::WritePair(payload, copy);
            uint32_t receive = 0, ctx = 0, returned = 0, code = 0;
            // One that catches it is told nothing of a swing (27B720 leaves before the strike begins): the word would hold its grab back (2F57D7).
            const bool told = !caught && FindReceive(e.id, payload, e.size, owner, receive, ctx);
            if (told) {
                auto* applying = reinterpret_cast<volatile uint8_t*>(owner + kOwnerApplying);
                const uint8_t previous = *applying;
                *applying = 1;
                if (!CallReceive(reinterpret_cast<Receive_t>(uintptr_t(receive)), reinterpret_cast<void*>(uintptr_t(ctx)), payload, returned, code)) why = "receive_faulted";
                *applying = previous;
            }
            AcquireSRWLockExclusive(&g_lock);
            if (caught) g_swings.Catch();
            else if (told) g_swings.Notice(now);
            ReleaseSRWLockExclusive(&g_lock);
            if (caught) what = "the Joe catches it";
        }
    }
    AcquireSRWLockExclusive(&g_lock);
    if (why) ++g_blowStats.refused;
    else { ++(finish ? g_blowStats.finishes : g_blowStats.swings); if (caught) ++g_blowStats.caught; else if (!finish) ++g_blowStats.notified; g_blowStats.tooFar += tooFar; }
    const uint32_t n = g_blowStats.swings + g_blowStats.finishes + g_blowStats.refused;
    ReleaseSRWLockExclusive(&g_lock);
    if (n <= 400 || n % 50 == 0)
        AIMP_INFO("native events: the friend swings at %08X:%08X (id %u, hp %u): %s", target.leaf, target.parent, body ? Word(body + kBodyId) : 0,
                  body ? Half(body + kBodyHealth) : 0, why ? why : what);
}

// Host: an NPC the friend's own shot or blow struck on its screen, struck here in the name of its copy through the engine's own receiver. The
// friend is told by the ordinary relay afterwards (Capture), as it was when its copy's shot had struck.
void ApplyFriendHit(const In& in, const Identity& identity, uintptr_t owner)
{
    const uint32_t now = Now();
    const auto& e = in.event;
    const ne::Pair copy = identity.players.copy, target = ne::ReadPair(e.payload + 8);
    const char* why = nullptr;
    uint8_t payload[ne::kMaxPayload] = {};
    memcpy(payload, e.payload, e.size);
    uint32_t receive = 0, ctx = 0, returned = 0, code = 0;
    Character c;
    bool grab = false, blows = false, over = false;
    uintptr_t body = 0;
    AcquireSRWLockShared(&g_lock);
    blows = g_friendBlows;
    ReleaseSRWLockShared(&g_lock);
    if (in.generation != CharacterSpawnGeneration() || identity.generation != in.generation) why = "generation_changed";
    else if (now - in.receivedAt + e.age > session_timeouts::kOrderedEventMaxAgeMs) why = "stale";
    else if (!copy.Valid()) why = "no_copy";
    else {
        c = Lookup(target);
        grab = c.registered && !c.character;                                              // the grab's own receiver takes it (25E470, holder_swing.h)
        body = grab ? BodyByPair(target) : c.body;
        const ne::Struck at = StruckBy(target);
        if (!at.npc) why = "no_such_npc";
        else if (!ne::FriendDecides(e.id, ne::HitAmmo(payload, e.size), at, blows)) why = grab ? "in_a_grab" : "its_copy_decides";
        else if (!grab && !c.local) why = "not_simulated_here";
        else if (body && !Half(body + kBodyHealth)) why = "dead";
        else if (!grab && Byte(c.body + 0x2DA)) why = "out_of_the_world";                 // the Alien, in its vents by now (37A300)
        else {
            if (blows && e.id == ne::kBlowId && body && identity.copyBody) BlowEvent(identity.copyBody, body, payload);
            ne::WritePair(payload, copy);
            if (e.id == ne::kPelletId) ne::WritePair(payload + 16, ne::Pair{});              // the weapon: an entity of the friend's machine
            if (!FindReceive(e.id, payload, e.size, owner, receive, ctx)) why = "descriptor_refused";
        }
    }
    if (blows && e.id == ne::kBlowId) {               // a refused one ends its swing too
        AcquireSRWLockExclusive(&g_lock);
        const auto land = g_swings.Land(target, now);
        over = land != ne::SwingLedger::Impact::Strike;
        if (land == ne::SwingLedger::Impact::Caught) { ++g_blowStats.neverLanded; if (!why) why = "the_joe_caught_it"; }
        else if (over) { ++g_blowStats.twice; if (!why) why = "counted_already"; }
        else if (!why) ++g_blowStats.struck;
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (!why && e.id == ne::kPelletId && !ne::BlowAmmo(ne::HitAmmo(payload, e.size))) {
        AcquireSRWLockExclusive(&g_lock);
        const uint16_t kind = ne::HitAmmo(payload, e.size);
        if (grab ? !g_holderLedger.First(target, kind, true, now) : g_holderLedger.Spent(target, kind, true, now)) why = "the_copy_did_it";
        ReleaseSRWLockExclusive(&g_lock);
    }
    uint16_t before = body ? Half(body + kBodyHealth) : 0, after = before;
    if (!why) {
        auto* applying = reinterpret_cast<volatile uint8_t*>(owner + kOwnerApplying);
        const uint8_t previous = *applying;
        *applying = 1;
        if (!CallReceive(reinterpret_cast<Receive_t>(uintptr_t(receive)), reinterpret_cast<void*>(uintptr_t(ctx)), payload, returned, code)) why = "receive_faulted";
        *applying = previous;
        if (body) after = Half(body + kBodyHealth);
    }
    AcquireSRWLockExclusive(&g_lock);
    if (!why) { ++g_friendStats.applied; if (after < before) g_friendStats.damage += before - after; }
    else if (!over) ++g_friendStats.refused;
    const uint32_t n = g_friendStats.applied + g_friendStats.refused;
    ReleaseSRWLockExclusive(&g_lock);
    if (!why) Capture(e.id, payload, e.size, identity, now);
    if (n <= 400 || n % 50 == 0)
        AIMP_INFO("native events: the friend's own hit, B%u ammo %d worth %u on %08X:%08X (id %u%s): %s, hp %u -> %u, code %08X", e.id,
                  e.id == ne::kPelletId ? int(ne::HitAmmo(payload, e.size)) : -1, ne::HitAmount(e.id, payload, e.size), target.leaf, target.parent, c.id, grab ? ", in a grab" : "",
                  why ? why : "struck", before, after, code);
}

// Client: the host's Joe caught the swing that this player still makes. Its impact is taken out (265340 asks for this byte before anything is seen or heard of a
// hit), as the update does when the target has moved away (25C797). False: too late, or it strikes somebody else.
bool SwingNeverLands(uintptr_t player, const ne::Pair& joe)
{
    const uintptr_t strike = player ? Word(player + kBodyAction) : 0;
    if (!strike || Word(strike) != g_base + kStrikeVtable || Word(strike + 4) != player || Word(strike + kStrikeTarget) != joe.leaf ||
        Word(strike + kStrikeTarget + 4) != joe.parent || Word(strike + kStrikeDone)) return false;
    const uint8_t none = 0;
    return PutBytes(strike + kStrikeLands, &none, 1);
}

void ApplyOne(const In& in, const Identity& identity, uintptr_t owner)
{
    const uint32_t now = Now();
    Record r;
    r.ms = now; r.sequence = in.sequence; r.id = in.event.id; r.size = in.event.size;
    for (unsigned i = 0; i < 3; ++i) r.roles[i] = in.event.roles[i];
    const ne::Policy* p = ne::Find(in.event.id);
    unsigned skip = 0xFFFF;
    uint8_t payload[ne::kMaxPayload] = {};
    memcpy(payload, in.event.payload, in.event.size);
    Character c;
    if (!p || p->rule != ne::Rule::Relay || ne::PayloadBytes(in.event.id, payload, in.event.size) != int(in.event.size)) skip = kSkipPayload;
    else if (in.generation != CharacterSpawnGeneration() || identity.generation != in.generation) skip = kSkipGeneration;
    else if (now - in.receivedAt + in.event.age > session_timeouts::kOrderedEventMaxAgeMs) skip = kSkipStale;
    else {
        // Map every pair this message carries to this machine's characters.
        ne::Pair target;
        ne::ClientTarget t;
        t.mapped = ne::PairOnClient(in.event.roles[0], ne::ReadPair(payload + p->target), identity.players, target);
        r.target = target;
        if (t.mapped) {
            c = Lookup(target);
            t.registered = c.registered; t.character = c.character; t.bodyMatches = c.bodyMatches;
            t.player = c.player; t.passive = c.bodyMatches && !c.local; t.paired = c.paired;
            t.isCopy = c.body && c.body == identity.copyBody;
            t.isLocal = c.body && c.body == identity.localBody && (c.health & 0xFFFF);
            t.ownershipWindow = g_ownershipWindowDepth > 0;
        }
        // The attacker's role: the client's own attacks were presented natively here already.
        const ne::ClientVerdict verdict = ne::DecideOnClient(in.event.roles[0], p->source >= 0 ? in.event.roles[1] : ne::Role::Shared, t,
            Config::Get().hitFeedback && ne::HitShown(in.event.id));
        if (verdict != ne::ClientVerdict::Apply) skip = unsigned(verdict);
        else {
            ne::WritePair(payload + p->target, target);
            const int8_t offsets[2] = {p->source, p->extra};
            for (unsigned i = 0; i < 2 && skip == 0xFFFF; ++i) {
                if (offsets[i] < 0) continue;
                const ne::Pair wire = ne::ReadPair(payload + offsets[i]);
                ne::Pair mapped;
                if (!ne::PairOnClient(in.event.roles[1 + i], wire, identity.players, mapped)) {
                    // A source the client cannot name is not nulled: the pellet receiver
                    // 3CDCF0 hands source+0x70 to the reaction unconditionally. An
                    // unmappable entity (+10) is nulled (3B47D0 skips a missing one).
                    if (i == 0 && wire.Valid()) { skip = kSkipSource; break; }
                    mapped = ne::Pair{};
                }
                ne::WritePair(payload + offsets[i], mapped);
                (i ? r.extra : r.source) = mapped;
            }
            // The own player's reaction reads the shooter's place: it has to stand here.
            if (skip == 0xFFFF && in.event.roles[0] == ne::Role::ClientPlayer && !Lookup(r.source).bodyMatches) skip = kSkipSource;
        }
    }
    r.bodyId = c.id;
    if (in.event.id == 25 || in.event.id == 26) memcpy(&r.weapon, payload + 0x18, 2);

    uint32_t receive = 0, ctx = 0;
    if (skip == 0xFFFF && !FindReceive(in.event.id, payload, in.event.size, owner, receive, ctx)) skip = kSkipDescriptor;
    bool faulted = false, dot = false;
    uint32_t returned = 0, code = 0;
    if (skip == 0xFFFF) {
        uint8_t dotBefore[ne::kDotBytes] = {}, dotAfter[ne::kDotBytes] = {};
        Copy(c.body + ne::kDotOffset, dotBefore, sizeof(dotBefore));
        r.hpBefore = Half(c.body + kBodyHealth);
        auto* applying = reinterpret_cast<volatile uint8_t*>(owner + kOwnerApplying);
        const uint8_t previous = *applying;
        const uint32_t appliedCount = Word(owner + kOwnerApplied);
        *applying = 1;
        t_replaying = true;
        // The host has counted this hit on the own player already: only its reaction is wanted here.
        if (in.event.roles[0] == ne::Role::ClientPlayer) NativeHealthPresentHit(c.body);
        const bool ok = CallReceive(reinterpret_cast<Receive_t>(uintptr_t(receive)), reinterpret_cast<void*>(uintptr_t(ctx)), payload, returned, code);
        NativeHealthPresentHit(0);
        t_replaying = false;
        *applying = previous;
        *reinterpret_cast<volatile uint32_t*>(owner + kOwnerApplied) = appliedCount + 1;
        faulted = !ok;
        r.hpAfter = Half(c.body + kBodyHealth);
        // The replica's HP moves only by the host outcome lane: undo a damage-over-time
        // block this replay armed (its tick 39F880 writes HP directly).
        if (ok && Copy(c.body + ne::kDotOffset, dotAfter, sizeof(dotAfter)) && ne::DotArmedByApply(dotBefore, dotAfter))
            dot = PutBytes(c.body + ne::kDotOffset, dotBefore, sizeof(dotBefore));
        if (faulted) skip = kSkipFault;
    }
    r.applied = skip == 0xFFFF;
    r.faulted = faulted; r.dot = dot; r.returned = returned;
    r.verdict = uint8_t(r.applied ? unsigned(ne::ClientVerdict::Apply) : skip);
    // A hit (B23..B26), or a blow its Joe caught (B20): the host's word on the stagger of this Joe's replica (npc_stagger_preview.h).
    const bool own = skip == unsigned(ne::ClientVerdict::OwnAttack);
    if (in.event.id >= 23 && in.event.id <= 26 && in.event.roles[0] != ne::Role::ClientPlayer && (r.applied || own))
        NpcPairedNativeHostStruck(r.target.leaf, r.target.parent, own ? NpcBlowWord::Counted : NpcBlowWord::Hosts);
    else if (in.event.id == 20 && own) {
        NpcPairedNativeHostStruck(r.target.leaf, r.target.parent, NpcBlowWord::Caught);
        if (NativeEventRelayTellsFriendBlows() && ne::LogicWord(payload, in.event.size) == ne::kCaughtWord) {
            const bool inTime = SwingNeverLands(identity.localBody, r.target);
            AcquireSRWLockExclusive(&g_lock);
            const uint32_t n = ++(inTime ? g_blowStats.inTime : g_blowStats.late);
            ReleaseSRWLockExclusive(&g_lock);
            if (n <= 200) AIMP_INFO("native events: the host's Joe %08X:%08X caught this player's swing: %s", r.target.leaf, r.target.parent, inTime ? "it does not land here either" : "its impact was over");
        }
    }
    AcquireSRWLockExclusive(&g_lock);
    if (r.applied) {
        ++g_stats.applied[r.id & 31]; ++g_stats.appliedTotal;
        r.twin = g_localRecent.Near(r.id, r.target, now, kTwinWindowMs);
        if (r.twin) ++g_stats.doubled;
        g_appliedRecent.Add(r.id, r.target, now);
        if (dot) ++g_stats.dotSuppressed;
        if (r.hpAfter != r.hpBefore) ++g_stats.localHealthWrites;
        if (!g_stats.firstApplyThread) g_stats.firstApplyThread = GetCurrentThreadId();
    } else { ++g_stats.skips[skip]; ++g_stats.skippedTotal; }
    Remember(r);
    const uint32_t n = r.applied ? g_stats.applied[r.id & 31] : g_stats.skips[skip];
    ReleaseSRWLockExclusive(&g_lock);
    if (faulted || r.hpAfter != r.hpBefore || n <= 20 || n % 100 == 0)
        AIMP_INFO("native events: client seq %u B%u target %08X:%08X id %u -> %s returned %u code %08X hp %u -> %u%s%s",
                  in.sequence, r.id, r.target.leaf, r.target.parent, c.id, r.applied ? "applied" : SkipName(skip), returned, code,
                  r.hpBefore, r.hpAfter, dot ? " (DoT undone)" : "", r.twin ? " (local twin)" : "");
}

// --- the transport ------------------------------------------------------------
uint32_t __fastcall RelayIsHost(FakeTransport*, void*)
{
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (NativeEventRelayAnswersClient(caller)) return 0;
    if (caller == g_base + kFrameReturnRva) NativeEventRelayFrame();
    return 1;
}
void __fastcall RelaySend(FakeTransport*, void*, const void* buffer) { NativeEventRelayApplyBuffer(buffer); }
void __fastcall RelayCommit(FakeTransport*, void*, uint32_t) {}
void* __fastcall RelaySlot0(FakeTransport* self, void*, uint32_t) { return self; }   // never destroys
uint32_t __fastcall RelayUnknown(FakeTransport*, void*)
{
    AcquireSRWLockExclusive(&g_lock); ++g_stats.unexpectedSlots; ReleaseSRWLockExclusive(&g_lock);
    return 0;
}
const void* const kVtable[8] = {
    reinterpret_cast<const void*>(&RelaySlot0), reinterpret_cast<const void*>(&RelayIsHost),
    reinterpret_cast<const void*>(&RelaySend), reinterpret_cast<const void*>(&RelayUnknown),
    reinterpret_cast<const void*>(&RelayCommit), reinterpret_cast<const void*>(&RelayUnknown),
    reinterpret_cast<const void*>(&RelayUnknown), reinterpret_cast<const void*>(&RelayUnknown),
};
FakeTransport g_transport = {kVtable};   // static: a stale pointer read by any thread stays valid

// Client request transport vt[+4](&buffer): "dispatch locally" (the no-transport
// path), after dropping the copy's own hit requests from the buffer.
uint32_t __fastcall RequestFlush(FakeTransport*, void*, void* buffer) { NativeEventRelayRequestBuffer(buffer); return 1; }
const void* const kRequestVtable[8] = {
    reinterpret_cast<const void*>(&RelaySlot0), reinterpret_cast<const void*>(&RequestFlush),
    reinterpret_cast<const void*>(&RelayUnknown), reinterpret_cast<const void*>(&RelayUnknown),
    reinterpret_cast<const void*>(&RelayUnknown), reinterpret_cast<const void*>(&RelayUnknown),
    reinterpret_cast<const void*>(&RelayUnknown), reinterpret_cast<const void*>(&RelayUnknown),
};
FakeTransport g_requestTransport = {kRequestVtable};

// Session thread. Attach to an owner unless it already has ours, or the twin
// capture's (which forwards here), or anything else (left untouched).
const char* AttachTo(uint8_t list, uintptr_t global, FakeTransport& transport, uintptr_t& ownerOut, const char*& kindOut)
{
    const uint32_t owner = Word(g_base + global);
    if (!owner) return "none";
    const uint32_t ours = uint32_t(reinterpret_cast<uintptr_t>(&transport));
    uint32_t previous = 0;
    if (!SafeCas(owner, 0, ours, previous)) return "none";
    const char* kind = previous == 0 || previous == ours ? "relay" : NativeNetCaptureOwnsTransport(list, owner) ? "capture" : "foreign";
    AcquireSRWLockExclusive(&g_lock);
    const bool changed = ownerOut != owner || strcmp(kindOut, kind);
    ownerOut = owner; kindOut = kind;
    if (changed) { if (!strcmp(kind, "foreign")) ++g_foreign; else ++g_attachments; }
    ReleaseSRWLockExclusive(&g_lock);
    if (changed)
        AIMP_INFO("native events: %s owner %08X transport %s%s", list == nn::Apply ? "apply" : "request", owner, kind,
                  !strcmp(kind, "foreign") ? " (unknown transport, left untouched)" : " (engine stays host)");
    return kind;
}
const char* Attach() { return AttachTo(nn::Apply, kApplyOwnerRva, g_transport, g_owner, g_transportKind); }
const char* AttachRequests() { return AttachTo(nn::Request, kRequestOwnerRva, g_requestTransport, g_requestOwner, g_requestTransportKind); }

} // namespace

void NativeEventRelayConfigure(NativeEventRole role)
{
    if (!g_base) g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    Identity identity;
    if (role != NativeEventRole::None && SignaturesOk()) {
        if (!g_scratch) g_scratch = static_cast<uint8_t*>(VirtualAlloc(nullptr, kScratch, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        identity.generation = CharacterSpawnGeneration();
        identity.localBody = npc_position_native::NativePlayer(g_base, ReadFn);
        if (identity.localBody && Word(identity.localBody) == g_base + kCharacterVtable)
            identity.players.local = ne::Pair{Word(identity.localBody + kBodyLeaf), Word(identity.localBody + kBodyParent)};
        FullPlayerNativeContext copy;
        if (FullPlayerCopyContext(copy, false) && copy.generation == identity.generation) {
            identity.copyBody = copy.body;
            identity.players.copy = ne::Pair{Word(copy.body + kBodyLeaf), Word(copy.body + kBodyParent)};
        }
        if (!g_requestScratch) g_requestScratch = static_cast<uint8_t*>(VirtualAlloc(nullptr, kScratch, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        const char* kind = Attach();
        if (!g_scratch || (strcmp(kind, "relay") && strcmp(kind, "capture"))) role = NativeEventRole::None;
        // The client drops its copy's own hit requests, the host those that its friend tells itself.
        else if (g_requestScratch && (role == NativeEventRole::Client || Config::Get().friendHits)) AttachRequests();
    } else role = NativeEventRole::None;
    AcquireSRWLockExclusive(&g_lock);
    if (role != g_role || role == NativeEventRole::None) { g_outHead = g_outCount = 0; g_inHead = g_inCount = 0; g_scriptHead = g_scriptCount = 0; g_blastHead = g_blastCount = 0; g_blastLedger = {}; g_holderLedger = {}; g_friendHead = g_friendCount = 0; g_friendTells = g_friendBlows = false; g_swings = {}; }
    g_role = role;
    g_identity = identity;
    ReleaseSRWLockExclusive(&g_lock);
}

unsigned NativeEventRelayTake(NativeEventCaptured* out, unsigned capacity)
{
    unsigned n = 0;
    AcquireSRWLockExclusive(&g_lock);
    while (n < capacity && g_outCount) {
        const Out& o = g_out[g_outHead];
        out[n].event = o.event; out[n].capturedAt = o.capturedAt;
        g_outHead = (g_outHead + 1) % kQueue; --g_outCount; ++n;
    }
    g_stats.taken += n;
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}

bool NativeEventRelaySubmit(const nw::Event& event, uint32_t sequence, uint32_t receivedAt)
{
    AcquireSRWLockExclusive(&g_lock);
    const bool ok = g_role == NativeEventRole::Client && g_inCount < kQueue;
    if (ok) {
        In& in = g_in[(g_inHead + g_inCount++) % kQueue];
        in.event = event; in.sequence = sequence; in.receivedAt = receivedAt; in.generation = g_identity.generation;
        ++g_stats.submitted;
    } else ++g_stats.refused;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

bool NativeEventRelayHosts()
{
    AcquireSRWLockShared(&g_lock);
    const bool host = g_role == NativeEventRole::Host;
    ReleaseSRWLockShared(&g_lock);
    return host;
}

unsigned NativeEventRelayTakeScriptHits(nw::Event* out, unsigned capacity)
{
    const uint32_t now = Now();
    unsigned n = 0;
    AcquireSRWLockExclusive(&g_lock);
    while (g_role == NativeEventRole::Client && n < capacity && g_scriptCount) {
        const In& in = g_script[g_scriptHead];
        const uint32_t age = now - in.receivedAt;
        if (age <= session_timeouts::kOrderedEventMaxAgeMs) { out[n] = in.event; out[n++].age = uint16_t(age); }
        g_scriptHead = (g_scriptHead + 1) % kScript; --g_scriptCount;
    }
    g_scriptStats.taken += n;
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}

bool NativeEventRelaySubmitScriptHit(const nw::Event& event, uint32_t receivedAt)
{
    if (!Config::Get().scriptDamage) return false;
    AcquireSRWLockExclusive(&g_lock);
    const bool ok = g_role == NativeEventRole::Host && QueueScript(event, receivedAt, g_identity.generation);
    if (ok) ++g_scriptStats.received;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

unsigned NativeEventRelayTakeBlastHits(nw::Event* out, unsigned capacity)
{
    const uint32_t now = Now();
    unsigned n = 0;
    AcquireSRWLockExclusive(&g_lock);
    while (g_role == NativeEventRole::Client && n < capacity && g_blastCount) {
        const In& in = g_blast[g_blastHead];
        const uint32_t age = now - in.receivedAt;
        if (age <= session_timeouts::kOrderedEventMaxAgeMs) { out[n] = in.event; out[n++].age = uint16_t(age); }
        g_blastHead = (g_blastHead + 1) % kScript; --g_blastCount;
    }
    g_blastStats.taken += n;
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}

bool NativeEventRelaySubmitBlastHit(const nw::Event& event, uint32_t receivedAt)
{
    if (!Config::Get().friendBlastHits) return false;
    AcquireSRWLockExclusive(&g_lock);
    const bool ok = g_role == NativeEventRole::Host && QueueBlast(event, receivedAt, g_identity.generation);
    if (ok) ++g_blastStats.received;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

bool NativeEventRelayTellsFriendHits() { return Config::Get().friendHits; }
bool NativeEventRelayTellsFriendBlows() { return Config::Get().friendHits && Config::Get().friendBlows; }
unsigned NativeEventRelayTakeFriendHits(nw::Event* out, unsigned capacity)
{
    const uint32_t now = Now();
    unsigned n = 0;
    AcquireSRWLockExclusive(&g_lock);
    while (g_role == NativeEventRole::Client && n < capacity && g_friendCount) {
        const In& in = g_friend[g_friendHead];
        const uint32_t age = now - in.receivedAt;
        if (age <= session_timeouts::kOrderedEventMaxAgeMs) { out[n] = in.event; out[n++].age = uint16_t(age); }
        g_friendHead = (g_friendHead + 1) % kFriend; --g_friendCount;
    }
    g_friendStats.taken += n;
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}

void NativeEventRelayFriendTells(bool blows)
{
    if (!Config::Get().friendHits) return;
    blows = blows && NativeEventRelayTellsFriendBlows() && BlowsSupported();
    AcquireSRWLockExclusive(&g_lock);
    const bool first = g_role == NativeEventRole::Host && !g_friendTells;
    if (first) { g_friendTells = true; g_friendBlows = blows; }
    ReleaseSRWLockExclusive(&g_lock);
    if (first) AIMP_INFO("native events: the friend tells what its own shots%s strike; the hits of its copy on NPCs are dropped", blows ? " and blows" : "");
}

bool NativeEventRelayFriendBlows()
{
    AcquireSRWLockShared(&g_lock);
    const bool on = g_role == NativeEventRole::Host && g_friendTells && g_friendBlows;
    ReleaseSRWLockShared(&g_lock);
    return on;
}

void NativeEventRelayTwinBlowsMiss(bool on) { g_blowsMiss = on; }

uintptr_t NativeEventRelayCopySwing(uintptr_t copy, uintptr_t target)
{
    if (g_blowsMiss.load()) return 0;
    using Copy_ = ne::SwingLedger::Copy;
    ne::Pair told;
    auto at = Copy_::Own;
    AcquireSRWLockExclusive(&g_lock);
    const bool on = g_role == NativeEventRole::Host && g_friendTells && g_friendBlows && copy && copy == g_identity.copyBody;
    if (on) { at = g_swings.CopySwing(Now()); told = g_swings.target; }
    ReleaseSRWLockExclusive(&g_lock);
    if (!on) return target;
    uintptr_t out = 0;
    if (at == Copy_::Told) {
        const uintptr_t body = BodyByPair(told);
        float a[3], b[3];
        if (body && Half(body + kBodyHealth) && Copy(body + 0x70, a, sizeof(a)) && Copy(copy + 0x70, b, sizeof(b)) &&
            std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])) <= kSwingReachM) out = body;
    } else if (at == Copy_::Own && target) {
        // No word yet (or none to come): a picture at whoever is in front. Its finishing blow would kill by itself (25FF50): that waits for the friend's.
        const uint32_t kind = KindOf(target);
        const bool android = kind == npc_kind::Android || kind == npc_kind::HeavyAndroid;
        out = android && Half(target + kBodyHealth) <= Half(Word(copy + kBodyLimits) + kLimitsBlow) ? 0 : target;
    }
    AcquireSRWLockExclusive(&g_lock);
    ++(!out ? g_blowStats.copyNobody : at == Copy_::Told ? g_blowStats.copyTold : g_blowStats.copyOwn);
    ReleaseSRWLockExclusive(&g_lock);
    return out;
}

bool NativeEventRelaySubmitFriendHit(const nw::Event& event, uint32_t receivedAt)
{
    AcquireSRWLockExclusive(&g_lock);
    const bool ok = g_role == NativeEventRole::Host && g_friendTells && QueueFriend(event, receivedAt, g_identity.generation);
    if (ok) ++g_friendStats.received;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

bool NativeEventRelayCopyBlastStrikes(uint32_t leaf, uint32_t parent, uint32_t ammo)
{
    if (!Config::Get().friendBlastHits) return true;
    AcquireSRWLockExclusive(&g_lock);
    const bool first = g_role != NativeEventRole::Host || g_blastLedger.First(ne::Pair{leaf, parent}, uint16_t(ammo), false, Now());
    if (!first) ++g_blastStats.copyYielded;
    ReleaseSRWLockExclusive(&g_lock);
    return first;
}

NativeEventRelayTotals NativeEventRelayTotalsRead()
{
    AcquireSRWLockShared(&g_lock);
    const NativeEventRelayTotals t{g_stats.appliedTotal, g_stats.skippedTotal};
    ReleaseSRWLockShared(&g_lock);
    return t;
}

bool NativeEventRelayAnswersClient(uintptr_t caller)
{
    if (!t_replaying) return false;
    AcquireSRWLockExclusive(&g_lock);
    ++g_stats.isHostDuringReplay;
    // 62A4C0 asked: a sender inside the replayed apply now returns without
    // queuing its request (the engine's own client echo suppression).
    if (caller == g_base + kEchoReturnRva) ++g_stats.echoSuppressed;
    ReleaseSRWLockExclusive(&g_lock);
    return true;
}

void NativeEventRelayFrame()
{
    // The apply update's own IsHost call: the engine's client apply point.
    In batch[kApplyPerFrame];
    unsigned n = 0, blastsFrom = 0, friendsFrom = 0;
    Identity identity;
    uintptr_t owner = 0;
    ne::Pair finished, swungAt;
    bool finish = false, swingOver = false;
    AcquireSRWLockExclusive(&g_lock);
    ++g_stats.frames;
    const bool host = g_role == NativeEventRole::Host;
    if (host) {
        if (g_friendBlows) {
            const uint32_t now = Now();
            swingOver = g_swings.NoticeOver(now, swungAt);
            if ((finish = g_swings.FinishDue(now, finished))) ++g_blowStats.finishedHere;
        }
        while (n < kApplyPerFrame && g_scriptCount) {
            batch[n++] = g_script[g_scriptHead];
            g_scriptHead = (g_scriptHead + 1) % kScript; --g_scriptCount;
        }
        blastsFrom = n;
        while (n < kApplyPerFrame && g_blastCount) {
            batch[n++] = g_blast[g_blastHead];
            g_blastHead = (g_blastHead + 1) % kScript; --g_blastCount;
        }
        friendsFrom = n;
        while (n < kApplyPerFrame && g_friendCount) {
            batch[n++] = g_friend[g_friendHead];
            g_friendHead = (g_friendHead + 1) % kFriend; --g_friendCount;
        }
        identity = g_identity;
        owner = g_owner;
    } else if (g_role == NativeEventRole::Client) {
        while (n < kApplyPerFrame && g_inCount) {
            batch[n++] = g_in[g_inHead];
            g_inHead = (g_inHead + 1) % kQueue; --g_inCount;
        }
        identity = g_identity;
        owner = g_owner;
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (swingOver) SwingOver(swungAt);
    if (!n && !finish) return;
    // The owner must still be the one this frame belongs to.
    if (!owner || Word(g_base + kApplyOwnerRva) != owner || !RefreshMap(owner)) {
        AcquireSRWLockExclusive(&g_lock);
        g_stats.skips[kSkipDescriptor] += n; g_stats.skippedTotal += n;
        ReleaseSRWLockExclusive(&g_lock);
        return;
    }
    for (unsigned i = 0; i < n; ++i) {
        if (host && i >= friendsFrom) (ne::SwingShape(batch[i].event.id, batch[i].event.payload, batch[i].event.size) ? ApplyFriendSwing : ApplyFriendHit)(batch[i], identity, owner);
        else if (host && i >= blastsFrom) ApplyBlastHit(batch[i], identity, owner);
        else if (host) ApplyScriptHit(batch[i], identity, owner);
        else ApplyOne(batch[i], identity, owner);
    }
    if (finish) {          // the friend's finishing blow, which its copy has not made
        In blow;
        blow.event.id = ne::kBlowId; blow.event.size = 36; blow.event.roles[1] = ne::Role::ClientPlayer;
        ne::WritePair(blow.event.payload + 8, finished);
        blow.event.payload[0x1E] = blow.event.payload[0x1F] = 0xFF;      // no bone, as 25D6D2
        blow.receivedAt = Now(); blow.generation = identity.generation;
        ApplyFriendHit(blow, identity, owner);
    }
}

void NativeEventRelayApplyBuffer(const void* buffer)
{
    NativeEventRole role;
    Identity identity;
    AcquireSRWLockShared(&g_lock);
    role = g_role; identity = g_identity;
    ReleaseSRWLockShared(&g_lock);
    if (role == NativeEventRole::None || !buffer || !g_scratch) return;
    NativeVector v{};
    if (!Copy(reinterpret_cast<uintptr_t>(buffer), &v, sizeof(v)) || !v.size) return;
    const uint32_t size = v.size < kScratch ? v.size : kScratch;
    const uintptr_t owner = Word(g_base + kApplyOwnerRva);
    if (!Copy(reinterpret_cast<uintptr_t>(v.data), g_scratch, size) || !owner || !RefreshMap(owner)) return;
    const uint32_t now = Now();
    const nn::ParseResult result = nn::Parse(g_scratch, size, g_map, [&](uint16_t runtime, const uint8_t* payload, uint32_t bytes) {
        const int id = RetailApplyId(g_map.Find(runtime));
        if (id < 0 || !ne::Relayed(uint8_t(id))) return;
        if (role == NativeEventRole::Host) Capture(id, payload, bytes, identity, now);
        else {
            // The client engine's own presentation of a relayed-kind event (its own
            // attacks; the copy's hit requests were dropped before dispatch): recorded
            // to measure doubles with relayed events, never acted on.
            const ne::Policy* p = ne::Find(uint8_t(id));
            const ne::Pair target = ne::ReadPair(payload + p->target);
            bool mine = false;
            if (Config::Get().friendHits && ne::FriendHitShape(uint8_t(id), payload, bytes) && ne::ReadPair(payload) == identity.players.local) {
                // A swing's start is told a frame earlier, out of its request (NativeEventRelayRequestBuffer).
                mine = !ne::SwingShape(uint8_t(id), payload, bytes) &&
                       ne::FriendHit(uint8_t(id), payload, bytes, identity.players, StruckBy(target), NativeEventRelayTellsFriendBlows());
            }
            const bool script = Config::Get().scriptDamage && ne::ScriptHit(uint8_t(id), payload, bytes, identity.players.local);
            AcquireSRWLockExclusive(&g_lock);
            if (script) {
                nw::Event e;
                e.id = uint8_t(id); e.size = uint16_t(bytes);
                e.roles[0] = e.roles[1] = ne::Role::ClientPlayer;
                memcpy(e.payload, payload, bytes);
                if (QueueScript(e, now, identity.generation)) { ++g_scriptStats.queued; g_scriptStats.lastAmount = ne::HitAmount(e.id, e.payload, e.size); }
            }
            if (mine) {
                nw::Event e;
                e.id = uint8_t(id); e.size = uint16_t(bytes);
                e.roles[1] = ne::Role::ClientPlayer;
                memcpy(e.payload, payload, bytes);
                if (QueueFriend(e, now, identity.generation)) ++g_friendStats.queued;
            }
            if (ne::BlastHit(uint8_t(id), payload, bytes, identity.players)) {
                nw::Event e;
                e.id = uint8_t(id); e.size = uint16_t(bytes);
                e.roles[1] = ne::Role::ClientPlayer;
                memcpy(e.payload, payload, bytes);
                if (QueueBlast(e, now, identity.generation)) ++g_blastStats.queued;
            }
            ++g_stats.local[id & 31];
            g_localRecent.Add(uint8_t(id), target, now);
            if (g_appliedRecent.Near(uint8_t(id), target, now, kTwinWindowMs)) ++g_stats.doubled;
            const uint32_t n = g_stats.local[id & 31];
            ReleaseSRWLockExclusive(&g_lock);
            // What this player saw itself hit; the host's count of the same blows is its own "host B24" lines.
            if (id == 24 && (n <= 200 || n % 50 == 0)) {
                const ne::Pair source = p->source >= 0 ? ne::ReadPair(payload + p->source) : ne::Pair{};
                AIMP_INFO("native events: client saw B%d target %08X:%08X source %08X:%08X (%u)", id, target.leaf, target.parent, source.leaf, source.parent, n);
            }
        }
    });
    AcquireSRWLockExclusive(&g_lock);
    ++g_stats.buffers;
    if (result.error || size != v.size) { ++g_stats.parseErrors; g_stats.lastParseError = result.error ? result.error : "buffer_truncated"; }
    ReleaseSRWLockExclusive(&g_lock);
}

void NativeEventRelayRequestBuffer(void* buffer)
{
    // Inside 62A3F0 under the request owner's lock, before the engine dispatches
    // the frame's requests locally: drop the copy's own hit requests.
    NativeEventRole role;
    Identity identity;
    AcquireSRWLockShared(&g_lock);
    role = g_role; identity = g_identity;
    const bool tells = role == NativeEventRole::Host && g_friendTells, blows = tells && g_friendBlows;
    ReleaseSRWLockShared(&g_lock);
    if ((role != NativeEventRole::Client && !tells) || !identity.players.copy.Valid() || !buffer || !g_requestScratch) return;
    const uintptr_t at = reinterpret_cast<uintptr_t>(buffer);
    NativeVector v{};
    if (!Copy(at, &v, sizeof(v)) || !v.size || v.size > kScratch || !v.data) return;
    const uintptr_t owner = Word(g_base + kRequestOwnerRva);
    if (!owner || owner + 0x2C != at || !RefreshMap(nn::Request, owner, g_requestMap, g_requestMapTable)) return;
    uint32_t dropped[32] = {};
    const bool tell = role == NativeEventRole::Client && NativeEventRelayTellsFriendBlows();
    struct Start { uint8_t id, payload[20]; } starts[4] = {};      // this player's own swings that begin in this frame
    unsigned started = 0;
    ne::Pair finished;
    bool finishes = false;
    auto parse = [](const uint8_t* data, uint32_t size, const nn::IdMap& map, auto&& fn) { return nn::Parse(data, size, map, fn); };
    ne::FilterResult r;
    __try {
        r = ne::FilterBuffer(const_cast<uint8_t*>(v.data), v.size, g_requestMap, parse, g_requestScratch, kScratch,
            [&](uint16_t runtime, const uint8_t* payload, uint32_t bytes) {
                const int id = RetailId(g_requestMap.Find(runtime));
                bool drop = false;
                if (tells) {
                    if ((id == 19 || id == 22 || id == 24) && bytes >= 16 && ne::ReadPair(payload) == identity.players.copy)
                        drop = ne::CopyHitYields(uint8_t(id), payload, bytes, identity.players, StruckBy(ne::ReadPair(payload + 8)), blows);
                    if (drop && id == 24 && !ne::BlowAmmo(ne::HitAmmo(payload, bytes))) {
                        const ne::Pair at = ne::ReadPair(payload + 8);
                        if (const Character held = Lookup(at); held.registered && !held.character) {
                            AcquireSRWLockExclusive(&g_lock);
                            drop = !g_holderLedger.First(at, ne::HitAmmo(payload, bytes), false, Now());
                            ReleaseSRWLockExclusive(&g_lock);
                        }
                    }
                    if (blows && id == 18 && ne::LogicWord(payload, bytes) == ne::kFinishWord && ne::ReadPair(payload) == identity.players.copy) {
                        finishes = true; finished = ne::ReadPair(payload + 8);
                    }
                } else drop = id >= 0 && ne::SuppressedLocalRequest(uint8_t(id), payload, bytes, identity.players);
                if (tell && (id == 18 || id == 19) && started < 4 && ne::SwingShape(uint8_t(id + 2), payload, bytes) && ne::ReadPair(payload) == identity.players.local &&
                    ne::FriendHit(uint8_t(id + 2), payload, bytes, identity.players, StruckBy(ne::ReadPair(payload + 8)), true)) {
                    starts[started].id = uint8_t(id + 2);
                    memcpy(starts[started++].payload, payload, 20);
                }
                if (drop) ++dropped[id & 31];
                return drop;
            });
    } __except (EXCEPTION_EXECUTE_HANDLER) { r = ne::FilterResult{}; }
    if (r.dropped) *reinterpret_cast<volatile uint32_t*>(at + 8) = r.size;
    AcquireSRWLockExclusive(&g_lock);
    ++g_stats.requestBuffers;
    for (unsigned i = 0; r.parsed && i < started; ++i) {
        nw::Event e;
        e.id = starts[i].id; e.size = 20;
        e.roles[1] = ne::Role::ClientPlayer;
        memcpy(e.payload, starts[i].payload, 20);
        if (QueueFriend(e, Now(), identity.generation)) ++g_blowStats.starts;
    }
    if (r.parsed && finishes) { g_swings.CopyFinishes(finished, Now()); ++g_blowStats.finishedByCopy; }
    if (!r.parsed) ++g_stats.requestParseErrors;
    for (unsigned id = 0; id < 32; ++id) g_stats.suppressed[id] += dropped[id];
    if (tells) g_friendStats.copyDropped += r.dropped;
    const uint32_t total = g_stats.suppressed[21] + g_stats.suppressed[22] + g_stats.suppressed[23] + g_stats.suppressed[24];
    ReleaseSRWLockExclusive(&g_lock);
    if (r.dropped && (total <= 20 || total % 100 == 0))
        AIMP_INFO("native events: %s dropped %u hit request(s) of its copy of the %s (%u left of %u bytes); the %s relays them",
                  tells ? "host" : "client", r.dropped, tells ? "friend" : "host", r.size, v.size, tells ? "friend" : "host");
}

std::string NativeEventRelayJson()
{
    AcquireSRWLockShared(&g_lock);
    const Stats s = g_stats;
    const ScriptStats script = g_scriptStats;
    const BlastStats blast = g_blastStats;
    const FriendStats friends = g_friendStats;
    const BlowStats blows = g_blowStats;
    const bool friendTells = g_friendTells, friendBlows = g_friendBlows;
    const NativeEventRole role = g_role;
    const Identity identity = g_identity;
    const uintptr_t owner = g_owner, requestOwner = g_requestOwner;
    const char* transport = g_transportKind;
    const char* requestTransport = g_requestTransportKind;
    const uint32_t attachments = g_attachments, foreign = g_foreign, outCount = g_outCount, inCount = g_inCount;
    Record records[kRecords];
    const unsigned recordCount = g_recordCount;
    for (unsigned i = 0; i < recordCount; ++i) records[i] = g_records[(g_recordNext + kRecords - recordCount + i) % kRecords];
    ne::Pair watch[kWatch];
    for (unsigned i = 0; i < kWatch; ++i) watch[i] = g_watch[i];
    ReleaseSRWLockShared(&g_lock);

    auto ids = [](const uint32_t* counts) {
        std::string out = "{";
        for (unsigned id = 0; id < 32; ++id) {
            if (!counts[id]) continue;
            char item[24];
            snprintf(item, sizeof(item), "%s\"%u\":%u", out.size() > 1 ? "," : "", id, counts[id]);
            out += item;
        }
        return out + "}";
    };
    char head[1200];
    snprintf(head, sizeof(head),
        "{\"role\":\"%s\",\"transport\":\"%s\",\"owner\":\"%08X\",\"requestTransport\":\"%s\",\"requestOwner\":\"%08X\",\"attachments\":%u,"
        "\"foreign\":%u,\"signatures\":%s,\"mapReady\":%s,"
        "\"generation\":%u,\"localPair\":\"%08X:%08X\",\"copyPair\":\"%08X:%08X\",\"frames\":%u,\"buffers\":%u,\"parseErrors\":%u,"
        "\"lastParseError\":\"%s\",\"unexpectedSlots\":%u,",
        role == NativeEventRole::Host ? "host" : role == NativeEventRole::Client ? "client" : "none", transport, unsigned(owner),
        requestTransport, unsigned(requestOwner), attachments, foreign,
        g_signatureChecked ? (g_signaturesOk ? "true" : "false") : "null", g_mapReady.load() ? "true" : "false",
        identity.generation, identity.players.local.leaf, identity.players.local.parent, identity.players.copy.leaf, identity.players.copy.parent,
        s.frames, s.buffers, s.parseErrors, s.lastParseError, s.unexpectedSlots);
    std::string out = head;
    out += "\"host\":{\"captured\":" + ids(s.captured) + ",\"verdicts\":{";
    for (unsigned v = 0; v < unsigned(ne::HostVerdict::Count); ++v) {
        char item[64];
        snprintf(item, sizeof(item), "%s\"%s\":%u", v ? "," : "", ne::HostVerdictName(ne::HostVerdict(v)), s.hostVerdicts[v]);
        out += item;
    }
    char hostTail[160];
    snprintf(hostTail, sizeof(hostTail), "},\"queued\":%u,\"pending\":%u,\"taken\":%u,\"dropped\":%u},", s.queued, outCount, s.taken, s.dropped);
    out += hostTail;
    out += "\"client\":{\"applied\":" + ids(s.applied) + ",\"local\":" + ids(s.local) + ",\"skips\":{";
    bool first = true;
    for (unsigned i = 0; i < unsigned(ne::ClientVerdict::Count) + kExtraSkips; ++i) {
        if (i == unsigned(ne::ClientVerdict::Apply)) continue;
        char item[64];
        snprintf(item, sizeof(item), "%s\"%s\":%u", first ? "" : ",", SkipName(i), s.skips[i]);
        out += item; first = false;
    }
    char clientTail[480];
    snprintf(clientTail, sizeof(clientTail),
        "},\"submitted\":%u,\"refused\":%u,\"pending\":%u,\"appliedTotal\":%u,\"skippedTotal\":%u,\"isHostDuringReplay\":%u,"
        "\"echoSuppressed\":%u,\"dotSuppressed\":%u,\"localHealthWrites\":%u,\"doubled\":%u,\"applyThread\":%u,"
        "\"requestBuffers\":%u,\"requestParseErrors\":%u,\"copyRequestsDropped\":",
        s.submitted, s.refused, inCount, s.appliedTotal, s.skippedTotal, s.isHostDuringReplay, s.echoSuppressed, s.dotSuppressed,
        s.localHealthWrites, s.doubled, s.firstApplyThread, s.requestBuffers, s.requestParseErrors);
    out += clientTail + ids(s.suppressed) + "},";
    char scriptRow[220];
    snprintf(scriptRow, sizeof(scriptRow),
        "\"scriptDamage\":{\"queued\":%u,\"taken\":%u,\"received\":%u,\"applied\":%u,\"already\":%u,\"refused\":%u,\"lastAmount\":%u},",
        script.queued, script.taken, script.received, script.applied, script.already, script.refused, script.lastAmount);
    out += scriptRow;
    snprintf(scriptRow, sizeof(scriptRow),
        "\"blastHits\":{\"queued\":%u,\"taken\":%u,\"received\":%u,\"applied\":%u,\"already\":%u,\"refused\":%u,\"copyYielded\":%u},",
        blast.queued, blast.taken, blast.received, blast.applied, blast.already, blast.refused, blast.copyYielded);
    out += scriptRow;
    snprintf(scriptRow, sizeof(scriptRow),
        "\"friendHits\":{\"tells\":%s,\"queued\":%u,\"taken\":%u,\"received\":%u,\"applied\":%u,\"refused\":%u,\"copyDropped\":%u,\"damage\":%u},",
        friendTells ? "true" : "false", friends.queued, friends.taken, friends.received, friends.applied, friends.refused, friends.copyDropped, friends.damage);
    out += scriptRow;
    char blowRow[420];
    snprintf(blowRow, sizeof(blowRow),
        "\"friendBlows\":{\"tells\":%s,\"starts\":%u,\"inTime\":%u,\"late\":%u,\"swings\":%u,\"finishes\":%u,\"caught\":%u,\"notified\":%u,\"struck\":%u,\"neverLanded\":%u,"
        "\"twice\":%u,\"finishedByCopy\":%u,\"finishedHere\":%u,\"refused\":%u,\"copyTold\":%u,\"copyOwn\":%u,\"copyNobody\":%u,\"tooFar\":%u},",
        friendBlows ? "true" : "false", blows.starts, blows.inTime, blows.late, blows.swings, blows.finishes, blows.caught, blows.notified, blows.struck, blows.neverLanded,
        blows.twice, blows.finishedByCopy, blows.finishedHere, blows.refused, blows.copyTold, blows.copyOwn, blows.copyNobody, blows.tooFar);
    out += blowRow;
    out += "\"records\":[";
    for (unsigned i = 0; i < recordCount; ++i) {
        const Record& r = records[i];
        char row[600];
        snprintf(row, sizeof(row),
            "%s{\"ms\":%u,\"host\":%s,\"seq\":%u,\"id\":%u,\"verdict\":\"%s\",\"applied\":%s,\"target\":\"%08X:%08X\",\"source\":\"%08X:%08X\","
            "\"extra\":\"%08X:%08X\",\"roles\":[\"%s\",\"%s\",\"%s\"],\"bodyId\":%u,\"hpBefore\":%u,\"hpAfter\":%u,\"returned\":%u,"
            "\"faulted\":%s,\"dotUndone\":%s,\"localTwin\":%s,\"weapon\":%u,\"size\":%u}",
            i ? "," : "", r.ms, r.host ? "true" : "false", r.sequence, r.id,
            r.host ? ne::HostVerdictName(ne::HostVerdict(r.verdict)) : (r.applied ? "apply" : SkipName(r.verdict)), r.applied ? "true" : "false",
            r.target.leaf, r.target.parent, r.source.leaf, r.source.parent, r.extra.leaf, r.extra.parent,
            ne::RoleName(r.roles[0]), ne::RoleName(r.roles[1]), ne::RoleName(r.roles[2]), r.bodyId, r.hpBefore, r.hpAfter, r.returned,
            r.faulted ? "true" : "false", r.dot ? "true" : "false", r.twin ? "true" : "false", r.weapon, r.size);
        out += row;
    }
    out += "],\"watch\":[";
    // The current local view of every recently targeted character: HP, ownership
    // byte and the host outcome lane's row for that body.
    const NativeHealthSyncSnapshot lanes = NativeHealthSyncRead();
    first = true;
    for (const ne::Pair& w : watch) {
        if (!w.Valid() || !g_base) continue;
        const Character c = Lookup(w);
        const NativeHealthSyncRow* lane = nullptr;
        for (const auto& row : lanes.rows) if (row.active && c.id && row.id == c.id) { lane = &row; break; }
        char row[420];
        snprintf(row, sizeof(row),
            "%s{\"pair\":\"%08X:%08X\",\"registered\":%s,\"id\":%u,\"hp\":%u,\"maximum\":%u,\"player\":%s,\"owned\":%s,\"paired\":%s,"
            "\"lane\":{\"active\":%s,\"revision\":%u,\"appliedRevision\":%u,\"applications\":%u,\"desired\":%u,\"reason\":\"%s\"}}",
            first ? "" : ",", w.leaf, w.parent, c.registered ? "true" : "false", c.id, c.health & 0xFFFF, c.health >> 16,
            c.player ? "true" : "false", c.local ? "true" : "false", c.paired ? "true" : "false",
            lane ? "true" : "false", lane ? lane->revision : 0u, lane ? lane->appliedRevision : 0u, lane ? lane->applications : 0u,
            lane ? lane->desired : 0u, lane && lane->reason ? lane->reason : "");
        out += row; first = false;
    }
    return out + "]}";
}

} // namespace aimp
