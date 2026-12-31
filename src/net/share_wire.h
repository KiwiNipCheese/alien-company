#pragma once
#include "core/sha256.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// "ASH1": copies of the logs and of the host's saves for the other player's PC (net/share_channel.h). Pure; tools/test_share.cpp.
//
//   Offer  sender -> receiver  one file by what it is (a fixed list), the time of the process or save it belongs to, size and SHA-256
//   Answer receiver -> sender  want from this offset | have it | not taken | unknown (offer it again)
//   Data   sender -> receiver  one piece of one block (a block: up to 32 KiB of the file, packed with net/block_pack.h)
//   Ack    receiver -> sender  how much of the file is on the disk, and which pieces of the next block are here
//
// Every message is one unreliable datagram: a lost one is asked for again, and nothing of it ever stands in front of the game's own ordered
// messages. No name and no path is ever on the wire: the receiver makes both from checked numbers and one level name of letters, digits and _.
// A game that does not know the magic ignores it (session.cpp HandlePacket).
namespace aimp::share {
using sha256::Digest;
constexpr uint32_t Magic = 0x31485341;   // "ASH1"
constexpr uint8_t Version = 1;
constexpr unsigned Header = 12, PieceBytes = 1000, MaxPacket = Header + 20 + PieceBytes;
constexpr uint32_t BlockBytes = 32 * 1024, MaxPieces = (BlockBytes + PieceBytes - 1) / PieceBytes;
constexpr uint32_t MaxFileBytes = 20u * 1024 * 1024, MaxSaveBytes = 4u * 1024 * 1024;
static_assert(MaxPieces <= 64, "an Ack names the pieces in 64 bits");

enum class Type : uint8_t { Offer = 1, Answer, Data, Ack };
enum class What : uint8_t { Log = 1, Startup, Crash, Save };
enum class SaveKind : uint8_t { Station = 1, Checkpoint, Join };
enum class Reply : uint8_t { Want = 1, Have, Refuse, Unknown };

struct Stamp {
    uint16_t year = 0; uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;
    bool operator==(const Stamp&) const = default;
};
inline bool Valid(const Stamp& s) {
    return s.year >= 2020 && s.year <= 2099 && s.month >= 1 && s.month <= 12 && s.day >= 1 && s.day <= 31 && s.hour < 24 && s.minute < 60 && s.second < 61;
}
inline std::string Text(const Stamp& s) {
    char out[32]; std::snprintf(out, sizeof(out), "%04u%02u%02u-%02u%02u%02u", s.year, s.month, s.day, s.hour, s.minute, s.second); return out;
}
constexpr unsigned StampChars = 15;
// Exactly "20260114-201530".
inline bool ParseStamp(const char* text, Stamp& out) {
    unsigned v[14];
    for (unsigned i = 0, n = 0; i < StampChars; ++i) {
        if (i == 8) { if (text[i] != '-') return false; continue; }
        if (text[i] < '0' || text[i] > '9') return false;
        v[n++] = unsigned(text[i] - '0');
    }
    Stamp s; s.year = uint16_t(v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3]);
    s.month = uint8_t(v[4] * 10 + v[5]); s.day = uint8_t(v[6] * 10 + v[7]); s.hour = uint8_t(v[8] * 10 + v[9]);
    s.minute = uint8_t(v[10] * 10 + v[11]); s.second = uint8_t(v[12] * 10 + v[13]);
    if (!Valid(s)) return false;
    out = s; return true;
}
// The first line of an aimp.log: "=== Alien: Isolation Multiplayer -- session <date> (pid 22868, ...".
inline bool ParseLogHeader(const std::string& text, Stamp& stamp, unsigned long* pid = nullptr) {
    const char* key = "-- session "; const auto at = text.find(key);
    if (at == std::string::npos || at > 200) return false;
    unsigned y, mo, d, h, mi, s; unsigned long p = 0;
    if (std::sscanf(text.c_str() + at + std::strlen(key), "%4u-%2u-%2u %2u:%2u:%2u (pid %lu", &y, &mo, &d, &h, &mi, &s, &p) != 7) return false;
    Stamp out; out.year = uint16_t(y); out.month = uint8_t(mo); out.day = uint8_t(d); out.hour = uint8_t(h); out.minute = uint8_t(mi); out.second = uint8_t(s);
    if (!Valid(out)) return false;
    stamp = out; if (pid) *pid = p; return true;
}

constexpr unsigned LevelChars = 32;   // with the final NUL
inline bool LevelChar(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
inline bool ValidLevel(const char* level) {
    unsigned n = 0;
    while (n < LevelChars && level[n]) if (!LevelChar(level[n++])) return false;
    return n && n < LevelChars;
}
// The level a save names in its header (+32, "Production\Tech_Comms"), as "TECH_COMMS".
inline std::string LevelOf(const uint8_t* bytes, size_t size) {
    std::string out;
    if (bytes && size >= 96 && !std::memcmp(bytes, "IAAC", 4))
        for (unsigned i = 32; i < 96 && bytes[i]; ++i) {
            char c = char(bytes[i]);
            if (c == '\\' || c == '/') { out.clear(); continue; }
            if (c >= 'a' && c <= 'z') c = char(c - 32);
            if (out.size() + 1 < LevelChars) out += LevelChar(c) ? c : '_';
        }
    return out.empty() ? "UNKNOWN" : out;
}
inline const char* KindText(SaveKind k) { return k == SaveKind::Station ? "station" : k == SaveKind::Checkpoint ? "checkpoint" : "join"; }

// "20260114-201530_TECH_COMMS_station_host.ais"
struct SaveName { Stamp stamp; char level[LevelChars]{}; SaveKind kind = SaveKind::Station; bool host = false; };
inline std::string Text(const SaveName& n) {
    return Text(n.stamp) + "_" + n.level + "_" + KindText(n.kind) + (n.host ? "_host.ais" : "_friend.ais");
}
// Exactly a name Text() makes: nothing else in the folder is this mod's to delete.
inline bool Parse(const std::string& name, SaveName& out) {
    SaveName n;
    if (name.size() < StampChars + 2 || name.size() > 80 || !ParseStamp(name.c_str(), n.stamp) || name[StampChars] != '_') return false;
    for (const bool host : {true, false}) for (const auto kind : {SaveKind::Station, SaveKind::Checkpoint, SaveKind::Join}) {
        const std::string end = std::string("_") + KindText(kind) + (host ? "_host.ais" : "_friend.ais");
        const size_t from = StampChars + 1;
        if (name.size() <= from + end.size() || name.compare(name.size() - end.size(), end.size(), end)) continue;
        const std::string level = name.substr(from, name.size() - end.size() - from);
        if (level.size() >= LevelChars || !ValidLevel(level.c_str())) return false;
        std::memcpy(n.level, level.c_str(), level.size() + 1); n.kind = kind; n.host = host; out = n; return true;
    }
    return false;
}
// The names in a folder of the partner's logs. Never from the wire.
inline const char* LogName(What w) { return w == What::Log ? "aimp.log" : w == What::Startup ? "aimp-startup.log" : w == What::Crash ? "aimp-crash.txt" : ""; }

struct Message {
    Type type = Type::Offer; uint16_t id = 0;
    uint32_t epoch = 0;            // of the side that sends the files: larger at every connection
    // Offer
    What what = What::Log; bool live = false; Stamp stamp; uint32_t size = 0; Digest sha{}; SaveKind kind = SaveKind::Station; char level[LevelChars]{};
    // Answer
    Reply reply = Reply::Want;
    // Answer, Data, Ack
    uint32_t offset = 0;
    // Data
    uint32_t raw = 0, packed = 0, crc = 0; uint8_t index = 0, count = 0; uint16_t length = 0; const uint8_t* piece = nullptr;
    // Ack
    uint64_t pieces = 0;
};
inline uint32_t PieceCount(uint32_t packed) { return (packed + PieceBytes - 1) / PieceBytes; }
inline uint32_t PieceLength(uint32_t packed, uint32_t index) { return index + 1 < PieceCount(packed) ? PieceBytes : packed - index * PieceBytes; }
inline uint32_t Cap(What w) { return w == What::Save ? MaxSaveBytes : MaxFileBytes; }
inline bool Valid(const Message& m) {
    if (!m.epoch || !m.id) return false;
    switch (m.type) {
    case Type::Offer: {
        if (m.what < What::Log || m.what > What::Save || !Valid(m.stamp) || m.size > Cap(m.what)) return false;
        if (m.live) return m.what == What::Log && !m.size;
        if (!m.size) return false;
        return m.what != What::Save || (m.kind >= SaveKind::Station && m.kind <= SaveKind::Join && ValidLevel(m.level));
    }
    case Type::Answer: return m.reply >= Reply::Want && m.reply <= Reply::Unknown && m.offset <= MaxFileBytes;
    case Type::Data:
        return m.raw && m.raw <= BlockBytes && m.packed && m.packed <= m.raw && m.offset <= MaxFileBytes && m.count == PieceCount(m.packed) &&
               m.index < m.count && m.length == PieceLength(m.packed, m.index) && m.piece;
    case Type::Ack: return m.offset <= MaxFileBytes;
    }
    return false;
}
inline void Put(uint8_t*& p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) *p++ = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t*& p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(*p++) << (8 * i); return v; }
constexpr unsigned OfferBytes = Header + 4 + 8 + 4 + 32 + LevelChars, AnswerBytes = Header + 8, DataBytes = Header + 20, AckBytes = Header + 12;
// Bytes written, 0 when the message is not valid.
inline unsigned Encode(const Message& m, uint8_t (&out)[MaxPacket]) {
    if (!Valid(m)) return 0;
    uint8_t* p = out;
    Put(p, Magic, 4); Put(p, Version, 1); Put(p, uint8_t(m.type), 1); Put(p, m.id, 2); Put(p, m.epoch, 4);
    switch (m.type) {
    case Type::Offer: {
        const bool save = m.what == What::Save;
        Put(p, uint8_t(m.what), 1); Put(p, m.live, 1); Put(p, save ? uint8_t(m.kind) : 0, 1); Put(p, 0, 1);
        Put(p, m.stamp.year, 2); Put(p, m.stamp.month, 1); Put(p, m.stamp.day, 1); Put(p, m.stamp.hour, 1); Put(p, m.stamp.minute, 1); Put(p, m.stamp.second, 1); Put(p, 0, 1);
        Put(p, m.size, 4); std::memcpy(p, m.sha.data(), 32); p += 32;
        std::memset(p, 0, LevelChars); if (save) std::memcpy(p, m.level, std::strlen(m.level)); p += LevelChars; break; }
    case Type::Answer: Put(p, uint8_t(m.reply), 4); Put(p, m.offset, 4); break;
    case Type::Data: Put(p, m.offset, 4); Put(p, m.raw, 4); Put(p, m.packed, 4); Put(p, m.crc, 4); Put(p, m.index, 1); Put(p, m.count, 1); Put(p, m.length, 2);
        std::memcpy(p, m.piece, m.length); p += m.length; break;
    case Type::Ack: Put(p, m.offset, 4); Put(p, m.pieces, 8); break;
    }
    return unsigned(p - out);
}
inline bool Is(const uint8_t* data, size_t size) { if (!data || size < Header) return false; const uint8_t* p = data; return Get(p, 4) == Magic; }
// Exact sizes, no unknown value, padding zero. `piece` points into `data`.
inline bool Decode(const uint8_t* data, size_t size, Message& out) {
    if (!Is(data, size) || size > MaxPacket) return false;
    const uint8_t* p = data + 4; Message m;
    if (Get(p, 1) != Version) return false;
    m.type = Type(Get(p, 1)); m.id = uint16_t(Get(p, 2)); m.epoch = uint32_t(Get(p, 4));
    switch (m.type) {
    case Type::Offer: {
        if (size != OfferBytes) return false;
        m.what = What(Get(p, 1)); const auto live = Get(p, 1), kind = Get(p, 1), zero = Get(p, 1);
        m.live = live == 1; m.kind = SaveKind(kind);
        m.stamp.year = uint16_t(Get(p, 2)); m.stamp.month = uint8_t(Get(p, 1)); m.stamp.day = uint8_t(Get(p, 1)); m.stamp.hour = uint8_t(Get(p, 1));
        m.stamp.minute = uint8_t(Get(p, 1)); m.stamp.second = uint8_t(Get(p, 1));
        if (live > 1 || zero || Get(p, 1) || (m.what != What::Save && kind)) return false;
        m.size = uint32_t(Get(p, 4)); std::memcpy(m.sha.data(), p, 32); p += 32; std::memcpy(m.level, p, LevelChars);
        bool end = false; for (const char c : m.level) { if (end && c) return false; end |= !c; }
        if (!end || (m.what != What::Save && m.level[0])) return false;
        break; }
    case Type::Answer: { if (size != AnswerBytes) return false; const auto reply = Get(p, 4); if (reply > 255) return false; m.reply = Reply(reply); m.offset = uint32_t(Get(p, 4)); break; }
    case Type::Data:
        if (size <= DataBytes) return false;
        m.offset = uint32_t(Get(p, 4)); m.raw = uint32_t(Get(p, 4)); m.packed = uint32_t(Get(p, 4)); m.crc = uint32_t(Get(p, 4));
        m.index = uint8_t(Get(p, 1)); m.count = uint8_t(Get(p, 1)); m.length = uint16_t(Get(p, 2)); m.piece = p;
        if (size != DataBytes + size_t(m.length)) return false;
        break;
    case Type::Ack: if (size != AckBytes) return false; m.offset = uint32_t(Get(p, 4)); m.pieces = Get(p, 8); break;
    default: return false;
    }
    if (!Valid(m)) return false;
    out = m; return true;
}
inline uint32_t Crc32(const uint8_t* data, size_t size) {
    uint32_t c = ~0u;
    while (size--) { c ^= *data++; for (int i = 0; i < 8; ++i) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}

// How much may leave: a bucket of bytes, and nothing at all while the game needs the link (Hold).
constexpr uint32_t RateBytes = 16 * 1024, BurstBytes = 2 * MaxPacket, BacklogBytes = 8 * 1024, BacklogPauseMs = 250, SlowRttMs = 250;
struct Pace {
    uint64_t at = 0, heldUntil = 0; double bytes = 0; uint32_t byQueue = 0, byRtt = 0;   // ticks
    // The game's own messages wait in the link, or its round trip has grown: leave it alone for a moment.
    bool Busy(int queued, uint32_t rttMs, uint32_t leastRttMs, uint64_t now) {
        const bool queue = queued > int(BacklogBytes), slow = leastRttMs && rttMs > leastRttMs + SlowRttMs;
        byQueue += queue; byRtt += slow; if (queue || slow) heldUntil = now + BacklogPauseMs;
        return now < heldUntil;
    }
    bool Take(uint32_t size, uint64_t now, uint32_t rate = RateBytes) {
        if (!at) { at = now; bytes = BurstBytes; }
        bytes += double(now - at) * rate / 1000.0; at = now;
        if (bytes > BurstBytes) bytes = BurstBytes;
        if (bytes < size) return false;
        bytes -= size; return true;
    }
};
} // namespace aimp::share
