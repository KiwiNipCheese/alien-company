#include "game/own_acts.h"
#include "core/config.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/character_spawn.h"
#include "game/evaluated_pose_rig.h"
#include "game/full_player_copy.h"
#include "game/full_player_thrown.h"
#include "game/npc_hearing.h"
#include "game/sight_points.h"
#include "net/hiding_channel.h"
#include "net/transport.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp { namespace {
namespace oa = own_acts; namespace ow = own_acts_wire;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };

// Under the lock.
bool armed = false, host = false;
uint64_t peer = 0, stream = 0;
uint32_t generation = 0, sequence = 0, hiddenSince = 0;
std::atomic<uint32_t> serials{0};
struct Out { ow::Act act; uint32_t at = 0; };
Out outbox[32]; unsigned outCount = 0;
ow::Receiver receiver;
oa::Throws throws; oa::Shots shots;
uint32_t lastShotAt = 0, lastShotToldAt = 0;
// Where the partner saw its item go off and draw NPCs, and where this game's own one went off before that was known.
struct Place { uint32_t serial = 0, ammo = 0; bool blast = false, rest = false, here = false, hereRest = false; float at[3]{}, lies[3]{}, went[3]{}, lay[3]{}; };
Place places[16]; unsigned placeNext = 0;
struct Counts { uint32_t sent = 0, unsent = 0, lost = 0, received = 0, rejected = 0, twice = 0, refused = 0, blastMoved = 0, blastLate = 0, restMoved = 0, clear = 0, wall = 0, unknown = 0; } n;
float blastApart = -1, blastMost = 0, restApart = -1, restMost = 0;
const char* lastWhy = "none";
// The last throws of both, for the scenarios.
struct Row { uint32_t serial = 0, item = 0, tick = 0; uint8_t way = 0; bool own = false; const char* by = ""; float from[3]{}, velocity[3]{}, amount = 0; bool blast = false, rest = false; float went[3]{}, lies[3]{}, lay[3]{}; oa::Falls falls; };   // lay: where the partner's item itself lies here, now
Row rows[12]; unsigned rowNext = 0;
struct Seen { bool used = false; float gun[3]{}, points[2][3]{}; uint32_t shooter = 0, ammo = 0; };
Seen struck[8]; unsigned struckCount = 0;
std::atomic<bool> noHand{false}, mute{false}; std::atomic<float> shift{0.f};   // twin only

float Apart(const float a[3], const float b[3]) { const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return std::sqrt(x * x + y * y + z * z); }
bool Good(const float at[3]) { return ow::Within(at, 3, 100000.f); }
void Say(ow::Act a) {   // under the lock
    if (!armed) return;
    if (outCount == std::size(outbox)) { std::memmove(outbox, outbox + 1, sizeof(Out) * (std::size(outbox) - 1)); --outCount; ++n.lost; }
    outbox[outCount++] = {a, GetTickCount()};
}
Place& PlaceOf(uint32_t serial) {
    for (auto& p : places) if (p.serial == serial) return p;
    auto& p = places[placeNext++ % std::size(places)]; p = {}; p.serial = serial; return p;
}
Row* RowOf(uint32_t serial, bool own) { for (auto& r : rows) if (r.serial == serial && r.own == own) return &r; return nullptr; }
void Remember(const ow::Act& a, bool own, const char* by) {
    auto& r = rows[rowNext++ % std::size(rows)]; r = {};
    r.serial = a.serial; r.item = a.item; r.tick = GetTickCount(); r.way = a.way; r.own = own; r.by = by; r.amount = a.amount;
    for (unsigned i = 0; i < 3; ++i) { r.from[i] = a.place[3 + 4 * i]; r.velocity[i] = a.velocity[i]; }
}
void Drop() { armed = false; outCount = 0; peer = 0; throws.Clear(); shots.Clear(); receiver = {}; for (auto& p : places) p = {}; struckCount = 0; hiddenSince = 0; }

bool Copy(uintptr_t at, void* out, size_t size) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), size); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
// A bone of the pose a character is drawn with, in the world; the first of the two that its skeleton has.
bool BoneAt(uintptr_t base, uintptr_t body, uint32_t first, uint32_t second, float out[3]) {
    static evaluated_pose::Rig rig;
    float root[3]{}, yaw = 0;
    if (!Copy(body + 0x70, root, 12) || !Copy(body + 0x174, &yaw, 4) || !std::isfinite(yaw) || !Good(root) || !evaluated_pose::Read(base, body, rig, Word, Copy)) return false;
    for (const uint32_t hash : {first, second}) for (unsigned i = 0; i < rig.count; ++i) if (rig.hashes[i] == hash) {
        float t[3]{}; if (!Copy(rig.model + i * sizeof(bones::Trs), t, 12) || !ow::Within(t, 3, 10.f)) return false;
        const auto at = sight::Map({t[0], t[1], t[2]}, {}, {{root[0], root[1], root[2]}, yaw});
        out[0] = at.x; out[1] = at.y; out[2] = at.z; return Good(out);
    }
    return false;
}
bool Height(uintptr_t body, float up, float out[3]) { if (!Copy(body + 0x70, out, 12)) return false; out[1] += up; return Good(out); }
// 3EBAB0, cdecl (from, to, &part, normal, filter): the closest hit of the line-of-sight filter. Both ends aligned (spectate.cpp).
float Ray(uintptr_t base, const float a[3], const float b[3]) {
    const uint8_t want[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x8B, 0x0D}; uint8_t got[8]{};
    if (!Copy(base + 0x3EBAB0, got, 8) || std::memcmp(got, want, 8) || !Word(base + 0x130791C)) return -1;
    alignas(16) float from[4] = {a[0], a[1], a[2], 0}, to[4] = {b[0], b[1], b[2], 0}, normal[4]{}; float part = 1;
    using Fn = bool(__cdecl*)(const float*, const float*, float*, float*, uint32_t);
    __try { return reinterpret_cast<Fn>(base + 0x3EBAB0)(from, to, &part, normal, 0xA) && part >= 0 && part < 1 ? part : 1.f; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
}  // namespace

void OwnActsReset() { Lock l; Drop(); FullPlayerSourceHiddenBit(false); }

void OwnActsTick(uint64_t authority, const uint64_t* admitted, unsigned count) {
    const auto self = SteamTransport::Get().SelfSteamId(); const auto r = FullPlayerRemoteGetSnapshot(); const auto now = GetTickCount();
    bool in = false; for (unsigned i = 0; i < count; ++i) in |= admitted && admitted[i] && admitted[i] == r.peerId;
    const bool bound = authority && self && r.active && r.bound && !r.restartRequired && in && r.generation == CharacterSpawnGeneration();
    // The own sample goes on from inside a cupboard while the partner has not confirmed what the hiding channel says of it.
    const bool untold = bound && !HidingChannelTold();
    Out send[8]; unsigned sending = 0; uint64_t to = 0;
    {
        Lock l;
        if (!bound) { if (armed) Drop(); FullPlayerSourceHiddenBit(false); return; }
        if (!armed || peer != r.peerId || generation != r.generation) {
            Drop(); armed = true; peer = r.peerId; generation = r.generation;
            if (!stream) { LARGE_INTEGER c{}; QueryPerformanceCounter(&c); stream = ((uint64_t(GetCurrentProcessId()) << 32) ^ uint64_t(c.QuadPart)) | 1; }
        }
        host = authority == self; to = peer;
        if (!untold) hiddenSince = 0; else if (!hiddenSince) hiddenSince = now ? now : 1;
        FullPlayerSourceHiddenBit(hiddenSince && now - hiddenSince >= 500);
        while (outCount && now - outbox[0].at > ow::MaxAgeMs) { std::memmove(outbox, outbox + 1, sizeof(Out) * --outCount); ++n.lost; }
        for (; sending < outCount && sending < std::size(send); ++sending) send[sending] = outbox[sending];
    }
    unsigned sent = 0;
    for (; sent < sending; ++sent) {
        auto a = send[sent].act; a.stream = stream; a.sequence = sequence + 1; a.ageMs = uint16_t(now - send[sent].at);
        uint8_t bytes[ow::Bytes]; const auto size = ow::Encode(a, bytes, sizeof(bytes));
        if (!size) { Lock l; ++n.unsent; ++sequence; continue; }
        if (!SteamTransport::Get().Send(to, bytes, size, P2PSend::Reliable)) break;    // it stays and goes out with the next tick
        ++sequence;
    }
    if (sent) { Lock l; n.sent += sent; const unsigned drop = sent < outCount ? sent : outCount; std::memmove(outbox, outbox + drop, sizeof(Out) * (outCount - drop)); outCount -= drop; }
}

bool OwnActsReceive(uint64_t sender, const uint8_t* data, unsigned size) {
    if (!data || size < 4 || ow::Get(data, 4) != ow::Magic) return false;
    ow::Act a; const bool decoded = ow::Decode(data, size, a); const auto now = GetTickCount(); float late = -1;
    {
        Lock l; ++n.received;
        if (!decoded || !armed || sender != peer) { ++n.rejected; return true; }
        if (!receiver.Admit(a)) { ++n.twice; return true; }
        if (a.kind == ow::Kind::Throw) { if (Config::Get().friendThrows) throws.Told(a, now); }
        else if (a.kind == ow::Kind::Shot) { if (host && Config::Get().friendShotNoise) shots.Told(a, now); else ++n.rejected; }
        else {
            auto& p = PlaceOf(a.serial); const bool blast = a.kind == ow::Kind::Blast;
            std::memcpy(blast ? p.at : p.lies, a.place, 12); (blast ? p.blast : p.rest) = true; if (blast) p.ammo = a.item;
            if (blast && p.here) { late = blastApart = Apart(p.at, p.went); if (late > blastMost) blastMost = late; ++n.blastLate; }
        }
    }
    if (a.kind == ow::Kind::Throw)
        AIMP_INFO("own acts: the partner threw #%u (item %08X, way %u) from %.2f,%.2f,%.2f at %.1f m/s, told %u ms after it left the hand", a.serial, a.item, a.way,
            a.place[3], a.place[7], a.place[11], std::sqrt(a.velocity[0] * a.velocity[0] + a.velocity[1] * a.velocity[1] + a.velocity[2] * a.velocity[2]), a.ageMs);
    if (late >= 0) AIMP_INFO("own acts: the partner's item #%u had gone off here already, %.2f m from where its owner saw it", a.serial, late);
    return true;
}

uint32_t OwnActsSerial() { uint32_t s = ++serials; return s ? s : ++serials; }
void OwnActsThrew(uint32_t serial, uint32_t item, ow::Way way, const float matrix[12], const float velocity[3], float remaining) {
    ow::Act a; a.kind = ow::Kind::Throw; a.serial = serial; a.item = item; a.way = uint8_t(way); std::memcpy(a.place, matrix, sizeof(a.place));
    if (velocity) std::memcpy(a.velocity, velocity, sizeof(a.velocity));
    a.amount = std::isfinite(remaining) && remaining > 0 && remaining <= 3600.f ? remaining : 0;     // only a burning flare has one
    Lock l; Remember(a, true, "own"); Say(a);
}
bool OwnActsFollows() { if (!Config::Get().friendThrows) return false; Lock l; return armed; }
oa::Throws::Hand OwnActsHand(uint32_t item, ow::Act& out) {
    Lock l; const auto hand = throws.Own(item, GetTickCount(), out);
    if (hand == oa::Throws::Hand::Make) Remember(out, false, "hand");
    return hand;
}
void OwnActsHandFailed(uint32_t serial) { Lock l; throws.Failed(serial, GetTickCount()); if (auto* r = RowOf(serial, false)) *r = {}; }
bool OwnActsTwinNoHand() { return noHand.load(); }
float OwnActsTwinShift() { return shift.load(); }

void OwnActsWentOff(uint32_t serial, uint32_t ammo, const float at[3]) {
    if (!serial || !Good(at)) return;
    ow::Act a; a.kind = ow::Kind::Blast; a.serial = serial; a.item = ammo; std::memcpy(a.place, at, 12);
    Lock l; Say(a); if (auto* r = RowOf(serial, true)) { r->blast = true; std::memcpy(r->went, at, 12); }
}
bool OwnActsBlastPlace(uint32_t serial, uint32_t ammo, float at[3]) {
    float apart = -1; bool told = false;
    {
        Lock l; auto& p = PlaceOf(serial);
        if (Config::Get().friendThrows && armed && p.blast && p.ammo == ammo) {
            told = true; apart = blastApart = Apart(p.at, at); if (apart > blastMost) blastMost = apart; ++n.blastMoved; std::memcpy(at, p.at, 12);
        } else { p.here = true; std::memcpy(p.went, at, 12); }
        if (auto* r = RowOf(serial, false)) { r->blast = true; std::memcpy(r->went, at, 12); }
    }
    if (told) AIMP_INFO("own acts: the partner's item #%u goes off where its owner saw it, %.2f m from where it lay here", serial, apart);
    return told;
}
void OwnActsRests(uint32_t serial, const float at[3]) {
    if (!serial || !Good(at)) return;
    ow::Act a; a.kind = ow::Kind::Rest; a.serial = serial; std::memcpy(a.place, at, 12);
    Lock l; auto* r = RowOf(serial, true);
    if (r && r->falls.Step(at[1], GetTickCount())) return;             // out of the level, or on its way down
    if (r && r->rest && Apart(r->lies, at) < 0.25f) return;            // it still rolls: again only when it has gone on
    if (r) { r->rest = true; std::memcpy(r->lies, at, 12); }
    Say(a);
}
bool OwnActsRestPlace(uint32_t serial, float at[3]) {
    float apart = -1; bool told = false; const float lay[3] = {at[0], at[1], at[2]};
    {
        Lock l; auto& p = PlaceOf(serial);
        if (Config::Get().friendThrows && armed && p.rest) {
            const float d = Apart(p.lies, at); told = d > 0.02f;
            if (!p.hereRest || Apart(p.lay, at) > 0.25f) { apart = d; restApart = d; if (d > restMost) restMost = d; ++n.restMoved; p.hereRest = true; std::memcpy(p.lay, at, 12); }
            std::memcpy(at, p.lies, 12);
        }
        if (auto* r = RowOf(serial, false)) { r->rest = true; std::memcpy(r->lies, at, 12); std::memcpy(r->lay, lay, 12); }
    }
    if (apart >= 0) AIMP_INFO("own acts: the partner's item #%u draws them to where its owner sees it, %.2f m from where it lies here", serial, apart);
    return told;
}

bool OwnActsShotHeard(bool copy, uint32_t slot, float loudness, const float at[3]) {
    const auto now = GetTickCount();
    if (copy) {
        if (mute.load()) return false;                                 // twin: as if its gun never fired
        if (!Config::Get().friendShotNoise) return true;
        Lock l; return !armed || !host || shots.Copies(now);
    }
    if (!std::isfinite(loudness) || loudness <= 0 || loudness > 4.f || !Good(at)) return true;
    Lock l; if (!armed || host) return true;
    const bool again = lastShotAt && now - lastShotAt < oa::kBurstMs; lastShotAt = now ? now : 1;
    if (again && now - lastShotToldAt < 150) return true;              // a flame makes one every few frames
    lastShotToldAt = now;
    ow::Act a; a.kind = ow::Kind::Shot; a.item = slot <= 10 ? slot : 10; a.again = again; a.amount = loudness; std::memcpy(a.place, at, 12); Say(a);
    return true;
}

void OwnActsStruck(uintptr_t shooter, uintptr_t body, uint32_t shooterId, uint32_t ammo) {
    if (!shooter || !body) return;
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    Seen s; s.used = true; s.shooter = shooterId; s.ammo = ammo;
    // The weapon's bone, else the right hand (copy_pose.cpp), else shoulder height. The own head and spine, else about there.
    if (!BoneAt(base, shooter, 0xB57D09B3u, 0x8CACA9E0u, s.gun) && !Height(shooter, 1.35f, s.gun)) return;
    const bool low = (Word(body + 0x2AF) & 255) != 0;
    if (!BoneAt(base, body, 0x305A7FC3u, 0x4F002112u, s.points[0]) && !Height(body, low ? 0.95f : 1.55f, s.points[0])) return;
    if (!BoneAt(base, body, 0x6B234594u, 0x9000B1D7u, s.points[1]) && !Height(body, low ? 0.6f : 1.1f, s.points[1])) return;
    Lock l; if (!armed || host || struckCount == std::size(struck)) return;
    struck[struckCount++] = s;
}

void OwnActsPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base || Word(base + 0x134EF40) != reinterpret_cast<uintptr_t>(manager)) return;
    // Throws of the partner that its copy's hand did not make.
    for (unsigned i = 0; i < 4; ++i) {
        ow::Act a; bool hand = false; { Lock l; if (!armed || !Config::Get().friendThrows || !throws.Due(GetTickCount(), a, &hand)) break; }
        const char* why = "unknown"; const bool done = FullPlayerThrownMake(a, why);
        { Lock l; throws.Made(a.serial, done, GetTickCount()); if (done) Remember(a, false, hand ? "hand" : "word"); else { ++n.refused; lastWhy = why; } }
        static uint32_t told = 0;
        if (done && hand) AIMP_INFO("own acts: the copy's hand was ahead of the word for #%u; it leaves now", a.serial);
        else if (done) AIMP_INFO("own acts: the copy's hand did not throw #%u in %u ms; it leaves from its owner's hand without", a.serial, oa::Throws::kHandMs);
        else { if (told != a.serial) { told = a.serial; AIMP_WARN("own acts: the partner's throw #%u cannot be made here yet: %s", a.serial, why); } break; }
    }
    ow::Act shot; bool due = false;
    { Lock l; due = armed && host && Config::Get().friendShotNoise && shots.Due(GetTickCount(), shot); }
    if (due) {
        const char* why = NpcHearingPublishShot(shot.place, shot.amount);
        if (why) { Lock l; lastWhy = why; ++n.refused; }
        AIMP_INFO("own acts: the friend fired weapon slot %u and its copy did not; heard in its name at %.2f,%.2f,%.2f%s%s", shot.item, shot.place[0], shot.place[1], shot.place[2], why ? ": NOT, " : "", why ? why : "");
    }
    Seen seen[8]; unsigned looked = 0; { Lock l; looked = struckCount; std::memcpy(seen, struck, sizeof(Seen) * looked); struckCount = 0; }
    for (unsigned i = 0; i < looked; ++i) {
        auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
        const auto c = oa::SeeCover(seen[i].gun, seen[i].points, 2, [&](const float* a, const float* b) { return Ray(base, a, b); });
        LeaveCriticalSection(section);
        uint32_t total = 0;
        { Lock l; ++(!c.known ? n.unknown : c.clear ? n.clear : n.wall); total = n.clear + n.wall + n.unknown; }
        if (total > 400 && total % 20) continue;
        if (!c.known) AIMP_INFO("shot at this player: id %u, ammo %u: no ray", seen[i].shooter, seen[i].ammo);
        else if (c.clear) AIMP_INFO("shot at this player: id %u, ammo %u: clear, %.1f m, %s seen from the gun", seen[i].shooter, seen[i].ammo, c.metres, c.point ? "the body" : "the head");
        else AIMP_INFO("shot at this player: id %u, ammo %u: wall between, %.1f m, the wall at %.1f m", seen[i].shooter, seen[i].ammo, c.metres, c.wallAt);
    }
}

const char* OwnActsTwinCommand(const std::string& command) {
    if (!twin::Active()) return "own_acts_twin_only";
    const auto a = command.find(':'), b = a == std::string::npos ? a : command.find(':', a + 1); if (b == std::string::npos) return "own_acts_bad_command";
    const auto what = command.substr(a + 1, b - a - 1); const float value = float(std::atof(command.c_str() + b + 1));
    if (!std::isfinite(value) || std::fabs(value) > 10.f) return "own_acts_bad_command";
    if (what == "nohand") noHand = value != 0; else if (what == "mute") mute = value != 0; else if (what == "shift") shift = value; else return "own_acts_bad_command";
    return "own_acts_set";
}

std::string OwnActsJson() {
    Lock l; char b[640]; const auto now = GetTickCount(); const auto& c = Config::Get();
    _snprintf_s(b, sizeof(b), _TRUNCATE, "{\"throws\":%s,\"shotNoise\":%s,\"armed\":%s,\"host\":%s,\"sent\":%u,\"unsent\":%u,\"lost\":%u,\"received\":%u,\"rejected\":%u,\"twice\":%u,\"refused\":%u,\"lastWhy\":\"%s\","
        "\"throw\":{\"told\":%u,\"made\":%u,\"without\":%u,\"handFirst\":%u,\"handLate\":%u,\"handAlone\":%u,\"givenUp\":%u},",
        c.friendThrows ? "true" : "false", c.friendShotNoise ? "true" : "false", armed ? "true" : "false", host ? "true" : "false", n.sent, n.unsent, n.lost, n.received, n.rejected, n.twice, n.refused, lastWhy,
        throws.told, throws.made, throws.without, throws.handFirst, throws.late, throws.alone, throws.givenUp);
    std::string out = b;
    _snprintf_s(b, sizeof(b), _TRUNCATE, "\"shot\":{\"told\":%u,\"byCopy\":%u,\"published\":%u,\"silenced\":%u},\"blast\":{\"moved\":%u,\"late\":%u,\"apart\":%.3f,\"most\":%.3f},\"rest\":{\"moved\":%u,\"apart\":%.3f,\"most\":%.3f},"
        "\"cover\":{\"clear\":%u,\"wall\":%u,\"unknown\":%u},\"rows\":[", shots.told, shots.byCopy, shots.published, shots.silenced, n.blastMoved, n.blastLate, blastApart, blastMost, n.restMoved, restApart, restMost, n.clear, n.wall, n.unknown);
    out += b; bool first = true; const unsigned most = unsigned(std::size(rows));
    for (unsigned i = 0; i < most; ++i) {
        const auto& r = rows[(rowNext + i) % most]; if (!r.serial) continue;
        _snprintf_s(b, sizeof(b), _TRUNCATE, "%s{\"serial\":%u,\"own\":%s,\"by\":\"%s\",\"item\":\"%08X\",\"way\":%u,\"ageMs\":%u,\"from\":[%.3f,%.3f,%.3f],\"velocity\":[%.3f,%.3f,%.3f],\"left\":%.2f",
            first ? "" : ",", r.serial, r.own ? "true" : "false", r.by, r.item, r.way, unsigned(now - r.tick), r.from[0], r.from[1], r.from[2], r.velocity[0], r.velocity[1], r.velocity[2], r.amount);
        out += b; first = false;
        if (r.blast) { _snprintf_s(b, sizeof(b), _TRUNCATE, ",\"blast\":[%.3f,%.3f,%.3f]", r.went[0], r.went[1], r.went[2]); out += b; }
        if (r.rest) { _snprintf_s(b, sizeof(b), _TRUNCATE, ",\"rest\":[%.3f,%.3f,%.3f]", r.lies[0], r.lies[1], r.lies[2]); out += b; }
        if (r.rest && !r.own) { _snprintf_s(b, sizeof(b), _TRUNCATE, ",\"lay\":[%.3f,%.3f,%.3f]", r.lay[0], r.lay[1], r.lay[2]); out += b; }
        out += "}";
    }
    return out + "]}";
}
}  // namespace aimp
