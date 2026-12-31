#include "game/shared_recordings.h"
#include "game/movie_relay.h"
#include "net/recording_wire.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <iterator>

namespace aimp { namespace {
namespace rec = recordings;
// Retail AI.exe dde66521..., RVAs. The sound engine (Wwise, bank version 88): 82D750 PostEvent, 82D240 ExecuteActionOnEvent, 82BC90 register an object,
// 82C3B0 its place, 82BBB0 how far a playing id is (posted with flag 10000h), its playing manager [17F9698]: 31 chains by id, +20 the id, +34 the next.
// The dialogue manager is system 0Bh of the sound system's list ([12B1758]+D0: node {system, ?, next}, system+4 its number): +130 its records
// ([0]), +134 their count, 110h bytes each: +0 rank 1..6, +4 the event {id, name}, +8 the sound object, +E0 state (2..4 talking), +E8 the playing id.
constexpr uintptr_t kPostEvent = 0x82D750, kActionOnEvent = 0x82D240, kRegister = 0x82BC90, kPosition = 0x82C3B0, kPlayPosition = 0x82BBB0,
    kSubtitleScreen = 0x2B6000, kSubtitleText = 0x406440;
constexpr uintptr_t kSoundSystem = 0x12B1758, kPlayingManager = 0x17F9698;
constexpr uintptr_t kListenerAt = 0xB0, kSystems = 0xD0, kRecords = 0x130, kRecordCount = 0x134, kObjectAt = 0x10;
constexpr uint32_t kRecordBytes = 0x110;
using PostEventFn = uint32_t(__cdecl*)(uint32_t, uint32_t, uint32_t, void*, void*, uint32_t, void*, uint32_t);
using ActionFn = uint32_t(__cdecl*)(uint32_t, uint32_t, uint32_t, int32_t, uint32_t, uint32_t);
using RegisterFn = uint32_t(__cdecl*)(uint32_t, const char*, uint32_t);
using PositionFn = uint32_t(__cdecl*)(uint32_t, const float*);
using PlayPositionFn = uint32_t(__cdecl*)(uint32_t, int32_t*, uint32_t);
using ScreenFn = void*(__cdecl*)();
using TextFn = void(__thiscall*)(void*, const char*, uint32_t, uint32_t);

uintptr_t base = 0; bool checked = false, engineOk = false, textOk = false;
bool Read(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; Read(at, &v, 4); return v; }
bool Same(uintptr_t rva, const char* bytes, size_t n) { char got[16]{}; return n <= sizeof got && Read(base + rva, got, n) && !std::memcmp(got, bytes, n); }
void Check() {
    if (checked) return;
    checked = true; base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    engineOk = Same(kPostEvent, "\x83\xEC\x10\x53\x57\x8B\x7C\x24\x30\x33\xC0\x85\xFF", 13) && Same(kActionOnEvent, "\x83\xEC\x38\x8B\x4C\x24\x3C\x51\x8B\x0D", 10) &&
        Same(kRegister, "\x8B\x44\x24\x04\x83\xEC\x38\x85\xC0\x74\x40", 11) && Same(kPosition, "\x8B\x44\x24\x04\x85\xC0\x75\x06\xB8\x02\x00\x00\x00\xC3", 14) &&
        Same(kPlayPosition, "\x8B\x44\x24\x08\x85\xC0\x75\x06\xB8\x1F\x00\x00\x00\xC3", 14);
    textOk = Same(kSubtitleScreen, "\x80\x3D", 2) && Same(kSubtitleText, "\x83\xEC\x08\x53\x55\x8B\x6C\x24\x14\x8B\xC5\x56\x8B\xF1", 14);
    if (engineOk && textOk) AIMP_INFO("recordings: shared with the partner (%u known)", rec::Count);
    else AIMP_WARN("recordings: not shared, the game's code differs (sound engine %d, subtitles %d)", engineOk, textOk);
}

// ---- the engine ----
uint32_t CallPost(uint32_t event, uint32_t object, void* callback, uint32_t cookie) {      // flags: end 1, markers 4, position 10000h
    __try { return reinterpret_cast<PostEventFn>(base + kPostEvent)(event, object, 0x10005, callback, reinterpret_cast<void*>(uintptr_t(cookie)), 0, nullptr, 0); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
void CallAction(uint32_t event, uint32_t action, uint32_t object, int32_t fade, uint32_t playing) { __try { reinterpret_cast<ActionFn>(base + kActionOnEvent)(event, action, object, fade, 4, playing); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
void CallRegister(uint32_t object) { __try { reinterpret_cast<RegisterFn>(base + kRegister)(object, "AIMP recording", 1); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
void CallPlace(uint32_t object, const float (&at)[6]) { __try { reinterpret_cast<PositionFn>(base + kPosition)(object, at); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
int32_t PlayPosition(uint32_t playing) { int32_t ms = 0; if (!playing || !engineOk) return -1; __try { return reinterpret_cast<PlayPositionFn>(base + kPlayPosition)(playing, &ms, 1) == 1 ? ms : -1; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; } }
void CallText(const char* text, uint32_t object, uint32_t rank) { __try { if (void* screen = reinterpret_cast<ScreenFn>(base + kSubtitleScreen)()) reinterpret_cast<TextFn>(base + kSubtitleText)(screen, text, object, rank); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
bool Playing(uint32_t playing) {      // read only, without the engine's lock: a chain that changes meanwhile gives one wrong answer for one tick
    const uintptr_t manager = Word(base + kPlayingManager); if (!playing || !manager) return false;
    uintptr_t item = Word(manager + 4 * (playing % 31));
    for (unsigned i = 0; item && i < 256; ++i, item = Word(item + 0x34)) if (Word(item + 0x20) == playing) return true;
    return false;
}
bool Vector(uintptr_t at, float (&out)[3]) { return Read(at, out, 12) && std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]); }
bool Listener(float (&out)[3]) { const uintptr_t s = Word(base + kSoundSystem); return s && Vector(s + kListenerAt, out) && (out[0] != 0 || out[1] != 0 || out[2] != 0); }

// ---- what this player plays itself ----
struct Own { uint32_t event = 0, playing = 0, rank = 0; uintptr_t source = 0; uint32_t serial = 0, since = 0; float at[3]{}; };      // serial: told to the partner; 0 not yet
// What already talks when the two are connected is told to nobody: a joining friend's image brings the host's running recording along, and its game plays that
// itself (recordings_rejoin); told, the host would hear it a second time.
constexpr uint32_t kUntold = 0xFFFFFFFFu;
Own own[4]; unsigned ownCount = 0; bool connectedNow = false;
std::atomic<uint32_t> archive{0};
unsigned Talking(Own (&out)[4]) {
    const uintptr_t system = Word(base + kSoundSystem); uintptr_t node = system ? Word(system + kSystems) : 0, manager = 0;
    for (unsigned i = 0; node && !manager && i < 64; ++i, node = Word(node + 8)) if (const uintptr_t s = Word(node); s && Word(s + 4) == 0xB) manager = s;
    const uintptr_t pool = manager ? Word(manager + kRecords) : 0, records = pool ? Word(pool) : 0; const uint32_t count = records ? Word(manager + kRecordCount) : 0;
    unsigned n = 0;
    for (uint32_t i = 0; count <= 256 && i < count && n < std::size(out); ++i) {
        const uintptr_t r = records + i * kRecordBytes; const uint32_t state = Word(r + 0xE0), playing = Word(r + 0xE8);
        if (state < 2 || state > 4 || !playing) continue;
        const uint32_t event = Word(Word(r + 4)); if (rec::Find(event) < 0) continue;
        out[n].event = event; out[n].playing = playing; out[n].rank = Word(r); out[n].source = Word(r + 8); ++n;
    }
    return n;
}

// ---- the partner's, here ----
uint64_t peer = 0; bool live = false; uint32_t serial = 0;
rec::Partner partner; uint32_t object = 0, playing = 0, rank = 0; int32_t ms = -1; float source[3]{}, placed[3]{};
std::atomic<uint32_t> cookie{0}; std::atomic<bool> ended{true};
// The engine lets one recording sound at a time (the mixer all of them hang on, 3672877C in DIALOGUE_GENERIC.BNK): a second one is dropped while the first
// is still there. So the partner's stops before this player's own is posted, and the partner's next one waits until its last is gone.
std::atomic<uint32_t> cutEvent{0}, cutPlaying{0}; std::atomic<bool> cutByOwn{false};
rec::Message waiting; bool waits = false; uint32_t waitUntil = 0;
SRWLOCK textLock = SRWLOCK_INIT; char text[128]{}; bool textFresh = false; uint32_t textRank = 0; std::atomic<bool> shown{false};
rec::Message inbox[8]; unsigned inCount = 0;
struct Stats { uint32_t told = 0, over = 0, received = 0, rejected = 0, begun = 0, keptOwn = 0, refused = 0, subtitles = 0, lastEvent = 0; int32_t lastMs = -1; const char* last = "none"; } stats;
std::atomic<uint32_t> subtitles{0};

void __cdecl Callback(uint32_t type, const uint32_t* info) {      // the sound engine's thread. info: cookie, object, playing id, event; a marker's id, place, label
    if (!info || info[0] != cookie.load()) return;
    if (type == 1) { ended = true; return; }
    const char* label = type == 4 ? reinterpret_cast<const char*>(uintptr_t(info[6])) : nullptr; if (!label) return;
    AcquireSRWLockExclusive(&textLock); strncpy_s(text, label, _TRUNCATE); textFresh = true; ReleaseSRWLockExclusive(&textLock);
}
void ClearText() { AcquireSRWLockExclusive(&textLock); if (shown.load() || textFresh) { text[0] = 0; textFresh = shown.load(); } ReleaseSRWLockExclusive(&textLock); }
void Over(const char* why) {
    AIMP_INFO("recordings: the partner's %s is over here (%s, at %d ms)", rec::Find(partner.event) >= 0 ? rec::kNames[rec::Find(partner.event)] : "?", why, ms);
    cutPlaying = 0; cookie = 0; stats.last = why; stats.lastEvent = partner.event; stats.lastMs = ms; playing = 0; ms = -1; waits = false; partner.Over(); ClearText();
}
void Stop(const char* why, int32_t fade) { if (playing && !ended.load()) CallAction(partner.event, 0, object, fade, playing); Over(why); }
bool PutPlace() {
    float ear[3]; if (!Listener(ear)) return false;
    rec::Place(ear, source, placed); const float at[6] = {placed[0], placed[1], placed[2], 0, -1, 0}; CallPlace(object, at); return true;
}
void Begin(const rec::Message& m) {
    std::memcpy(source, m.at, sizeof source); rank = m.rank; ended = false; ms = -1;
    if (!object) object = uint32_t(reinterpret_cast<uintptr_t>(&object));
    CallRegister(object);      // every time: a level's end may have taken it out of the engine
    static uint32_t next = GetTickCount(); if (!++next) ++next;
    AcquireSRWLockExclusive(&textLock); textRank = rank; ReleaseSRWLockExclusive(&textLock);
    cookie = next; const bool somewhere = PutPlace(); playing = somewhere ? CallPost(m.event, object, reinterpret_cast<void*>(&Callback), next) : 0;
    if (!playing) { ++stats.refused; Over(somewhere ? "not_played" : "no_listener"); return; }
    cutByOwn = false; cutEvent = m.event; cutPlaying = playing;
    ++stats.begun; AIMP_INFO("recordings: the partner plays %s, heard here too", rec::kNames[rec::Find(m.event)]);
}
void Send(const rec::Message& m) { uint8_t bytes[rec::Bytes]; if (const auto n = rec::Encode(m, bytes, sizeof bytes)) SteamTransport::Get().Send(peer, bytes, n, P2PSend::Reliable); }
// What the SUBTITLES screen holds while a recording is heard here (its text +C8, whose it is +14C): the same on both machines. For the status only.
char onScreen[128]{}; uint32_t onScreenObject = 0; std::atomic<bool> hearing{false};
void ReadScreen() {
    char now[sizeof onScreen]{}; uint32_t whose = 0; uintptr_t screen = 0;
    __try { screen = reinterpret_cast<uintptr_t>(reinterpret_cast<ScreenFn>(base + kSubtitleScreen)()); } __except (EXCEPTION_EXECUTE_HANDLER) { screen = 0; }
    if (screen) { Read(screen + 0xC8, now, sizeof now - 1); whose = Word(screen + 0x14C); }
    AcquireSRWLockExclusive(&textLock); std::memcpy(onScreen, now, sizeof onScreen); onScreenObject = whose; ReleaseSRWLockExclusive(&textLock);
}
void OwnTick(uint32_t tick) {
    Own now[4]; const unsigned n = Talking(now);
    for (unsigned i = 0; i < ownCount;) {
        bool still = false; for (unsigned k = 0; k < n; ++k) still |= now[k].playing == own[i].playing;
        if (still) { ++i; continue; }
        if (own[i].serial && own[i].serial != kUntold) { rec::Message m; m.kind = rec::Kind::End; m.serial = own[i].serial; m.event = own[i].event; Send(m); ++stats.over; }
        own[i] = own[--ownCount];
    }
    for (unsigned k = 0; k < n && ownCount < std::size(own); ++k) {
        bool known = false; for (unsigned i = 0; i < ownCount; ++i) known |= own[i].playing == now[k].playing;
        if (known) continue;
        Own& o = own[ownCount++]; o = now[k]; o.since = tick; if (connectedNow) o.serial = kUntold; if (!Vector(o.source + kObjectAt, o.at)) std::memset(o.at, 0, sizeof o.at);
    }
    connectedNow = false;
    for (unsigned i = 0; i < ownCount; ++i) {
        Own& o = own[i]; if (o.serial || (ownCount > 1 && tick - o.since < rec::kSureMs)) continue;
        if (!++serial || serial == kUntold) serial = 1; o.serial = serial;
        rec::Message m; m.event = o.event; m.rank = uint8_t(o.rank <= 6 ? o.rank : 6); m.serial = serial; std::memcpy(m.at, o.at, sizeof m.at); Send(m); ++stats.told;
    }
}
void Quiet(const char* why) { hearing = false; if (partner.on) Stop(why, 200); live = false; peer = 0; ownCount = inCount = 0; }
}  // namespace

void SharedRecordingsBefore(uint32_t event) {
    const uint32_t id = cutPlaying.load(); if (!id || (rec::Find(event) < 0 && !rec::Archive(event))) return;
    if (cutPlaying.exchange(0) == id) { cutByOwn = true; CallAction(cutEvent.load(), 0, uint32_t(reinterpret_cast<uintptr_t>(&object)), 0, id); }
}
void SharedRecordingsPosted(uint32_t event, uint32_t id) { if (rec::Archive(event)) archive = id; }
void SharedRecordingsPhase() {
    if (!textOk) return;
    if (hearing.load()) ReadScreen();
    char line[sizeof text]; bool fresh; uint32_t r;
    AcquireSRWLockExclusive(&textLock); fresh = textFresh; textFresh = false; std::memcpy(line, text, sizeof line); r = textRank; ReleaseSRWLockExclusive(&textLock);
    if (!fresh) return;
    CallText(line, object, r); shown = line[0] != 0; if (line[0]) ++subtitles;
}
void SharedRecordingsTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay) {
    const auto self = SteamTransport::Get().SelfSteamId(); uint64_t to = 0;
    if (Config::Get().shareRecordings && authority && self && gameplay) { if (authority != self) to = authority; else for (unsigned i = 0; i < count && !to; ++i) if (admitted && admitted[i] && admitted[i] != self) to = admitted[i]; }
    if (to) { Check(); if (!engineOk || !textOk) to = 0; }
    if (to != peer) { Quiet("partner_gone"); peer = to; connectedNow = true; if (!serial) serial = GetTickCount() | 1; }
    live = to != 0; if (!live) return;
    const uint32_t now = GetTickCount();
    OwnTick(now);
    if (const uint32_t id = archive.load(); id && !Playing(id)) archive = 0;
    const bool talks = ownCount || archive.load(), film = MovieRelayHoldsClock();
    for (unsigned i = 0; i < inCount; ++i) {
        const uint32_t before = partner.event; const auto what = partner.Take(inbox[i], talks, film, now);
        if (what == rec::Partner::Do::KeepOwn) ++stats.keptOwn;
        else if (what == rec::Partner::Do::Play) Begin(inbox[i]);
        else if (what == rec::Partner::Do::StopThenPlay) { if (playing && !ended.load()) CallAction(before, 0, object, 0, playing); cutPlaying = 0; ClearText(); waiting = inbox[i]; waits = true; waitUntil = now + 500; }
    }
    inCount = 0; hearing = ownCount || partner.on;
    if (!partner.on) return;
    if (cutByOwn.exchange(false)) { Over("own"); return; }
    if (waits) {      // its last one first
        if (const char* why = partner.Stop(talks, film, now)) { Over(why); return; }
        if (!ended.load() && int32_t(now - waitUntil) < 0) return;
        waits = false; Begin(waiting); return;
    }
    if (ended.load()) { Over("finished"); return; }
    if (const char* why = partner.Stop(talks, film, now)) { Stop(why, 150); return; }
    if (const int32_t at = PlayPosition(playing); at >= 0) ms = at;
    PutPlace();
}
bool SharedRecordingsReceive(uint64_t sender, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != rec::Magic) return false;
    rec::Message m; if (!rec::Decode(data, size, m) || !live || sender != peer || inCount >= std::size(inbox)) { ++stats.rejected; return true; }
    ++stats.received; inbox[inCount++] = m; return true;
}
void SharedRecordingsReset() { if (live || peer) Quiet("session"); }
std::string SharedRecordingsJson() {
    char line[25]{}; uint32_t length = 0; bool mine;      // the beginning and a checksum: enough to compare two machines
    AcquireSRWLockShared(&textLock); length = uint32_t(strnlen(onScreen, sizeof onScreen)); const uint32_t sum = rec::Hash(onScreen); mine = object && onScreenObject == object;
    for (unsigned i = 0; i + 1 < sizeof line && i < length; ++i) line[i] = onScreen[i] >= ' ' && onScreen[i] < 127 && onScreen[i] != '"' && onScreen[i] != '\\' ? onScreen[i] : '?'; ReleaseSRWLockShared(&textLock);
    const auto name = [](uint32_t e) { const int i = rec::Find(e); return i < 0 ? "" : rec::kNames[i]; };
    const bool on = partner.on; char out[1100];
    std::snprintf(out, sizeof out, "{\"enabled\":%s,\"live\":%s,\"own\":{\"event\":\"%s\",\"playing\":%u,\"ms\":%d,\"rank\":%u,\"archive\":%s},"
        "\"partner\":{\"event\":\"%s\",\"playing\":%u,\"ms\":%d,\"at\":[%.2f,%.2f,%.2f],\"source\":[%.2f,%.2f,%.2f]},"
        "\"told\":%u,\"over\":%u,\"received\":%u,\"rejected\":%u,\"begun\":%u,\"keptOwn\":%u,\"refused\":%u,\"subtitles\":%u,\"screen\":{\"text\":\"%s\",\"length\":%u,\"sum\":\"%08X\",\"partners\":%s},\"last\":\"%s\",\"lastEvent\":\"%s\",\"lastMs\":%d}",
        Config::Get().shareRecordings ? "true" : "false", live ? "true" : "false", ownCount ? name(own[0].event) : "", ownCount ? own[0].playing : 0, ownCount ? PlayPosition(own[0].playing) : -1,
        ownCount ? own[0].rank : 0, archive.load() ? "true" : "false", on ? name(partner.event) : "", on ? playing : 0, on ? ms : -1, on ? placed[0] : 0.f, on ? placed[1] : 0.f, on ? placed[2] : 0.f,
        on ? source[0] : 0.f, on ? source[1] : 0.f, on ? source[2] : 0.f, stats.told, stats.over, stats.received, stats.rejected, stats.begun, stats.keptOwn, stats.refused, subtitles.load(), line, length, sum, mine ? "true" : "false",
        stats.last, name(stats.lastEvent), stats.lastMs);
    return out;
}
}  // namespace aimp
