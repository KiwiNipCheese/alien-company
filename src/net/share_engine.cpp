#include "net/share_engine.h"
#include "net/block_pack.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace aimp::share {
namespace {
constexpr uint32_t kOfferAgainMs = 2000, kSilentAgainMs = 60000, kProbeMs = 1000, kRepairMs = 250, kLiveMs = 2000, kLiveBytes = 8 * 1024;
constexpr unsigned kSilentAfter = 10, kProbesToOffer = 60, kPendingSaves = 8, kPendingAlone = 4, kIncoming = 64, kWriteFailures = 20, kWaiting = 256;
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

struct File {
    HANDLE h = INVALID_HANDLE_VALUE;
    File(const std::string& path, DWORD access, DWORD create) { h = CreateFileA(path.c_str(), access, kShareAll, nullptr, create, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr); }
    ~File() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};
uint64_t SizeOf(HANDLE h) { LARGE_INTEGER n{}; return GetFileSizeEx(h, &n) ? uint64_t(n.QuadPart) : 0; }
bool ReadAt(HANDLE h, uint64_t offset, uint8_t* to, uint32_t size) {
    OVERLAPPED at{}; at.Offset = DWORD(offset); at.OffsetHigh = DWORD(offset >> 32);
    DWORD got = 0; return ReadFile(h, to, size, &got, &at) && got == size;
}
bool Plain(const std::string& folder) {   // a real folder, not a link to another place
    const DWORD a = GetFileAttributesA(folder.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}
bool MakeFolder(const std::string& folder) { CreateDirectoryA(folder.c_str(), nullptr); return Plain(folder); }
bool FileThere(const std::string& path) { return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
// A plain file's size, 0 when there is none.
uint64_t FileBytes(const std::string& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &d) || (d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return 0;
    return uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
}
bool HashHandle(HANDLE h, uint64_t size, Digest& out) {
    std::vector<uint8_t> buffer(64 * 1024); sha256::Hash hash;
    for (uint64_t at = 0; at < size;) {
        const uint32_t n = uint32_t((std::min<uint64_t>)(buffer.size(), size - at));
        if (!ReadAt(h, at, buffer.data(), n)) return false;
        hash.Add(buffer.data(), n); at += n;
    }
    out = hash.End(); return true;
}
bool HashFile(const std::string& path, uint64_t size, Digest& out) {
    File f(path, GENERIC_READ, OPEN_EXISTING); return f && SizeOf(f.h) == size && HashHandle(f.h, size, out);
}
bool WriteWhole(const std::string& path, const uint8_t* bytes, uint32_t size) {
    DeleteFileA(path.c_str()); File f(path, GENERIC_WRITE, CREATE_NEW); DWORD written = 0;
    return f && WriteFile(f.h, bytes, size, &written, nullptr) && written == size && FlushFileBuffers(f.h);
}
std::string Hex(const Digest& d) { std::string s; char b[3]; for (const auto v : d) { std::snprintf(b, sizeof(b), "%02x", v); s += b; } return s; }
struct Entry { std::string name; uint64_t written = 0, size = 0; bool folder = false, link = false; };
std::vector<Entry> List(const std::string& folder) {
    std::vector<Entry> out; WIN32_FIND_DATAA d{};
    const HANDLE h = FindFirstFileA((folder + "\\*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        Entry e; e.name = d.cFileName; if (e.name == "." || e.name == "..") continue;
        e.written = uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime; e.size = uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
        e.folder = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0; e.link = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0; out.push_back(e);
    } while (FindNextFileA(h, &d));
    FindClose(h); return out;
}
const char kPart[] = ".part";
bool PartOfSave(const std::string& name) {
    SaveName n; const size_t cut = sizeof(kPart) - 1;
    return name.size() > cut && !name.compare(name.size() - cut, cut, kPart) && Parse(name.substr(0, name.size() - cut), n);
}
bool OwnLogName(const std::string& name) {
    for (const auto w : {What::Log, What::Startup, What::Crash}) if (name == LogName(w) || name == std::string(LogName(w)) + kPart) return true;
    return false;
}
bool OwnLogFolder(const Entry& e) { Stamp s; return e.folder && !e.link && e.name.size() == StampChars && ParseStamp(e.name.c_str(), s); }
Stamp Later(const Stamp& s) {
    SYSTEMTIME t{}; t.wYear = s.year; t.wMonth = s.month; t.wDay = s.day; t.wHour = s.hour; t.wMinute = s.minute; t.wSecond = s.second;
    FILETIME f{}; if (!SystemTimeToFileTime(&t, &f)) return s;
    ULARGE_INTEGER v; v.LowPart = f.dwLowDateTime; v.HighPart = f.dwHighDateTime; v.QuadPart += 10000000; f.dwLowDateTime = v.LowPart; f.dwHighDateTime = v.HighPart;
    FileTimeToSystemTime(&f, &t);
    Stamp out; out.year = t.wYear; out.month = uint8_t(t.wMonth); out.day = uint8_t(t.wDay); out.hour = uint8_t(t.wHour); out.minute = uint8_t(t.wMinute); out.second = uint8_t(t.wSecond);
    return out;
}
bool LogHeader(HANDLE h, Stamp& stamp, unsigned long* pid) {
    char head[320]{}; const uint64_t size = SizeOf(h);
    return size && ReadAt(h, 0, reinterpret_cast<uint8_t*>(head), uint32_t((std::min<uint64_t>)(size, sizeof(head) - 1))) && ParseLogHeader(head, stamp, pid);
}
} // namespace

Engine::Engine(const Options& o) : options(o) {}
Engine::~Engine() { if (live != INVALID_HANDLE_VALUE) CloseHandle(live); }

void Engine::Say(bool warning, const char* format, ...) {
    if (!options.say) return;
    char text[600]; va_list args; va_start(args, format); _vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args); va_end(args);
    options.say(options.context, warning, text);
}
void Engine::SayOnce(const char* key, const char* format, ...) {
    if (said[key] || !options.say) return;
    said[key] = true;
    char text[600]; va_list args; va_start(args, format); _vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args); va_end(args);
    options.say(options.context, true, text);
}

// --- Saves on this disk -----------------------------------------------------------------------------------------------------------------------
std::string Engine::SaveFolder() {
    const std::string folder = options.folder + "\\saves";
    if (!MakeFolder(options.folder) || !MakeFolder(folder)) { SayOnce("saves-folder", "the folder %s cannot be used (error %lu); no save copies", folder.c_str(), GetLastError()); return {}; }
    if (!partsCleared) {   // what a game that ended in the middle of a copy left behind
        partsCleared = true;
        for (const auto& e : List(folder)) if (!e.folder && !e.link && PartOfSave(e.name)) DeleteFileA((folder + "\\" + e.name).c_str());
    }
    return folder;
}
std::string Engine::FreeName(const std::string& folder, SaveName name) {   // two saves within one second: the second one's name is a second later
    for (int i = 0; i < 60; ++i, name.stamp = Later(name.stamp)) if (!FileThere(folder + "\\" + Text(name))) return Text(name);
    return {};
}
std::string Engine::FindSame(const std::string& folder, const uint8_t* bytes, uint32_t size, const Digest& sha) {
    for (const auto& [name, digest] : known) if (digest == sha && FileThere(folder + "\\" + name)) return name;
    // Copies of earlier runs: two samples decide for nearly all of them, without reading 40 MB.
    for (const auto& e : List(folder)) {
        SaveName n; if (e.folder || e.link || e.size != size || known.count(e.name) || !Parse(e.name, n)) continue;
        uint8_t sample[4096]; const uint32_t part = (std::min<uint32_t>)(size, sizeof(sample)); bool same = true;
        { File f(folder + "\\" + e.name, GENERIC_READ, OPEN_EXISTING);
          for (const uint32_t at : {0u, (size - part) / 4}) same = same && f && ReadAt(f.h, at, sample, part) && !std::memcmp(sample, bytes + at, part); }
        Digest d; if (same && HashFile(folder + "\\" + e.name, size, d)) { known[e.name] = d; if (d == sha) return e.name; }
    }
    return {};
}
void Engine::PruneSaves(const std::string& keep) {
    const std::string folder = options.folder + "\\saves"; if (!Plain(options.folder) || !Plain(folder)) return;
    std::vector<Entry> own; SaveName n;
    for (const auto& e : List(folder)) if (!e.folder && !e.link && Parse(e.name, n)) own.push_back(e);
    std::sort(own.begin(), own.end(), [&](const Entry& a, const Entry& b) {
        if ((a.name == keep) != (b.name == keep)) return a.name == keep;
        return a.written != b.written ? a.written > b.written : a.name > b.name; });
    for (size_t i = options.keepSaves; i < own.size(); ++i) if (DeleteFileA((folder + "\\" + own[i].name).c_str())) { known.erase(own[i].name); ++stats.savesPruned; }
}
std::string Engine::KeepSave(const uint8_t* bytes, size_t size, SaveKind kind, const Stamp& stamp, bool host, bool offer) {
    if (!options.saves || !bytes || !size || !Valid(stamp)) return {};
    if (size > MaxSaveBytes) { ++stats.savesFailed; SayOnce("save-size", "a save of %u bytes is too large to copy", unsigned(size)); return {}; }
    const std::string folder = SaveFolder(); if (folder.empty()) { ++stats.savesFailed; return {}; }
    const Digest sha = sha256::Of(bytes, size);
    std::string name = FindSame(folder, bytes, uint32_t(size), sha);
    if (!name.empty()) { ++stats.savesKnown; Say(false, "save copy: this %s is already kept as %s", KindText(kind), name.c_str()); }
    else {
        SaveName n; n.stamp = stamp; n.kind = kind; n.host = host; const std::string level = LevelOf(bytes, size); std::memcpy(n.level, level.c_str(), level.size() + 1);
        name = FreeName(folder, n); const std::string path = folder + "\\" + name, part = path + kPart; Digest back;
        if (name.empty() || !WriteWhole(part, bytes, uint32_t(size)) || !HashFile(part, size, back) || back != sha || !MoveFileExA(part.c_str(), path.c_str(), 0)) {
            const DWORD error = GetLastError(); DeleteFileA(part.c_str()); ++stats.savesFailed;
            SayOnce("save-write", "a save copy could not be written to %s (error %lu)", folder.c_str(), error); return {}; }
        known[name] = sha; ++stats.savesKept;
        Say(false, "save copy: %s, %u bytes, sha256 %s", name.c_str(), unsigned(size), Hex(sha).c_str());
        PruneSaves(name);
    }
    stats.lastSave = name; stats.lastSha = Hex(sha);
    if (offer) {
        for (const auto& p : pending) if (p.name == name) return name;
        Pending p; p.name = name; p.sha = sha; p.size = uint32_t(size); pending.push_back(p);
        while (pending.size() > (connected ? kPendingSaves : kPendingAlone)) pending.pop_front();
        if (connected) AddSave(p);
    }
    return name;
}

// --- Sending ---------------------------------------------------------------------------------------------------------------------------------
void Engine::Send(const Message& m) { if (out.size() >= kWaiting) return; Packet p; p.size = uint16_t(Encode(m, p.bytes)); if (p.size) out.push_back(p); }
bool Engine::Next(Packet& p) { if (out.empty()) return false; p = out.front(); out.pop_front(); return true; }
Engine::Item* Engine::Find(uint16_t id) { for (auto& i : items) if (i.offer.id == id) return &i; return nullptr; }

void Engine::OpenLive() {
    if (live != INVALID_HANDLE_VALUE) return;
    // This process's own log, under whatever name it is now (another start of the game moves it).
    for (int n = 0; n <= 5; ++n) {
        const std::string path = options.logFolder + (n ? "\\aimp." + std::to_string(n) + ".log" : std::string("\\aimp.log"));
        const HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        unsigned long pid = 0;
        if (LogHeader(h, liveStamp, &pid) && pid == options.pid) { live = h; return; }
        CloseHandle(h);
    }
    SayOnce("own-log", "this game's own aimp.log was not found; it is not shared");
}
void Engine::AddItem(What what, unsigned order, const std::string& path, const Stamp& stamp) {
    Item i; if (!++nextId) ++nextId;
    i.offer.id = nextId; i.offer.epoch = epoch; i.offer.what = what; i.offer.stamp = stamp; i.path = path; i.order = order;
    items.push_back(i);
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.order < b.order; });
}
void Engine::AddSave(const Pending& save) {
    SaveName n; if (!Parse(save.name, n)) return;
    AddItem(What::Save, 3, options.folder + "\\saves\\" + save.name, n.stamp);
    Item* i = Find(nextId); i->offer.kind = n.kind; std::memcpy(i->offer.level, n.level, sizeof(n.level)); i->offer.size = save.size; i->offer.sha = save.sha;
}
void Engine::Connect(uint32_t wanted, uint64_t now) {
    Disconnect();
    epoch = (std::max)(epoch + 1, wanted); connected = stats.connected = true; answered = false; stats.silent = false; liveBlockAt = now;
    if (options.logs) {
        OpenLive();
        if (live != INVALID_HANDLE_VALUE) {
            AddItem(What::Log, 0, {}, liveStamp); items.front().offer.live = true;
            AddItem(What::Crash, 1, options.logFolder + "\\aimp-crash.txt", liveStamp);
            AddItem(What::Startup, 2, options.logFolder + "\\aimp-startup.log", liveStamp);
        }
        for (int n = 1; n <= 5; ++n) {
            const std::string path = options.logFolder + "\\aimp." + std::to_string(n) + ".log"; Stamp stamp;
            { File f(path, GENERIC_READ, OPEN_EXISTING); if (!f || !LogHeader(f.h, stamp, nullptr)) continue; }
            if (live == INVALID_HANDLE_VALUE || !(stamp == liveStamp)) AddItem(What::Log, 3 + unsigned(n), path, stamp);
        }
    }
    if (options.saves) for (const auto& p : pending) AddSave(p);
}
void Engine::Disconnect() {
    connected = stats.connected = false; items.clear(); block = {}; out.clear(); incoming.clear(); assembly = {}; peerEpoch = 0; stats.waiting = 0;
    while (pending.size() > kPendingAlone) pending.pop_front();
}
// Its size, hash and identity, read when its turn comes. False: there is nothing to send.
bool Engine::Prepare(Item& item) {
    if (item.offer.live) return true;
    File f(item.path, GENERIC_READ, OPEN_EXISTING); if (!f) return false;
    BY_HANDLE_FILE_INFORMATION info{}; if (!GetFileInformationByHandle(f.h, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return false;
    item.fileHigh = info.nFileIndexHigh; item.fileLow = info.nFileIndexLow;
    const uint64_t size = SizeOf(f.h);
    if (item.offer.what == What::Save) return size == item.offer.size;
    item.offer.size = uint32_t((std::min<uint64_t>)(size, MaxFileBytes));
    return item.offer.size && HashHandle(f.h, item.offer.size, item.offer.sha);
}
void Engine::Offer(Item& item, uint64_t now) { Send(item.offer); item.offeredAt = now; ++item.tries; }
void Engine::Finish(Item& item, bool delivered) {
    if (block.active && block.id == item.offer.id) block = {};
    item.state = Item::State::Done;
    if (item.offer.what == What::Save) {
        const std::string name = item.path.substr(item.path.find_last_of('\\') + 1);
        pending.erase(std::remove_if(pending.begin(), pending.end(), [&](const Pending& p) { return p.name == name; }), pending.end());
        if (delivered) { ++stats.savesDelivered; Say(false, "save copy: the friend's PC has %s too", name.c_str()); }
    } else if (delivered) ++stats.filesDelivered;
}
bool Engine::MakeBlock(Item& item) {
    std::vector<uint8_t> raw; uint32_t size = 0;
    if (item.offer.live) {
        const uint64_t all = SizeOf(live); if (all <= item.at) return false;
        if (item.at >= MaxFileBytes) { SayOnce("live-cap", "this log has reached %u MB; the rest is not shared", MaxFileBytes >> 20); return false; }
        size = uint32_t((std::min<uint64_t>)({all - item.at, BlockBytes, MaxFileBytes - item.at})); raw.resize(size);
        if (!ReadAt(live, item.at, raw.data(), size)) return false;
    } else {
        File f(item.path, GENERIC_READ, OPEN_EXISTING); BY_HANDLE_FILE_INFORMATION info{};
        size = (std::min)(item.offer.size - item.at, BlockBytes); raw.resize(size);
        if (!f || !GetFileInformationByHandle(f.h, &info) || info.nFileIndexHigh != item.fileHigh || info.nFileIndexLow != item.fileLow || !ReadAt(f.h, item.at, raw.data(), size)) {
            Finish(item, false); return false; }   // moved or gone meanwhile: the next connection offers what is there then
    }
    block = {}; block.active = true; block.id = item.offer.id; block.offset = item.at; block.raw = size; block.crc = Crc32(raw.data(), size);
    block.packed = block_pack::Pack(raw.data(), size); if (block.packed.empty() || block.packed.size() >= size) block.packed = std::move(raw);
    ++stats.blocksSent; stats.rawSent += size; stats.packedSent += block.packed.size();
    SendPieces(0); return true;
}
void Engine::SendPieces(uint64_t have) {
    Message m; m.type = Type::Data; m.id = block.id; m.epoch = epoch; m.offset = block.offset; m.raw = block.raw; m.packed = uint32_t(block.packed.size()); m.crc = block.crc;
    m.count = uint8_t(PieceCount(m.packed));
    for (unsigned i = 0; i < m.count; ++i) if (!(have >> i & 1)) {
        m.index = uint8_t(i); m.length = uint16_t(PieceLength(m.packed, i)); m.piece = block.packed.data() + i * PieceBytes; Send(m); }
    block.sentAt = 0;
}
void Engine::Step(uint64_t now, bool linkEmpty) {
    if (!connected) return;
    stats.waiting = 0; for (const auto& i : items) stats.waiting += i.state != Item::State::Done && !i.offer.live;
    if (live != INVALID_HANDLE_VALUE) stats.liveSize = uint32_t((std::min<uint64_t>)(SizeOf(live), UINT32_MAX));
    linkEmpty = linkEmpty && out.empty();
    if (block.active) {
        if (!linkEmpty) return;
        if (!block.sentAt) { block.sentAt = now; return; }
        if (now - block.sentAt < kProbeMs) return;
        // No word of it: its last piece again asks for an Ack that names what is missing.
        if (++block.tries >= kProbesToOffer) { if (Item* i = Find(block.id)) { i->state = Item::State::New; i->tries = 0; } block = {}; return; }
        ++stats.resent; SendPieces(~(1ull << (PieceCount(uint32_t(block.packed.size())) - 1))); return;
    }
    const auto turn = [&](Item& i) {   // true: it had something to do
        const uint32_t again = stats.silent ? kSilentAgainMs : kOfferAgainMs;
        if (i.state == Item::State::New) { if (!Prepare(i)) { Finish(i, false); return false; } i.state = Item::State::Offered; i.tries = 0; Offer(i, now); return true; }
        if (i.state == Item::State::Offered) {
            if (now - i.offeredAt < again) return false;
            if (!answered && !stats.silent && i.tries >= kSilentAfter) { stats.silent = true; Say(false, "the other game does not answer about copies of logs and saves (another version, or a bad link)"); }
            Offer(i, now); return true; }
        return i.state == Item::State::Sending && MakeBlock(i);
    };
    for (auto& i : items) if (i.offer.live) {
        const uint64_t fresh = stats.liveSize > i.at ? stats.liveSize - i.at : 0;
        if (i.state != Item::State::Sending || fresh >= kLiveBytes || (fresh && now - liveBlockAt >= kLiveMs)) { if (turn(i) && block.active) { liveBlockAt = now; return; } }
        break;
    }
    for (auto& i : items) if (!i.offer.live && i.state != Item::State::Done) { turn(i); if (i.state != Item::State::Done) break; }
}

// --- Taking ----------------------------------------------------------------------------------------------------------------------------------
void Engine::Answer(uint16_t id, Reply reply, uint32_t offset) { Message m; m.type = Type::Answer; m.id = id; m.epoch = peerEpoch; m.reply = reply; m.offset = offset; Send(m); }

void Engine::PruneLogs(const std::string& keep, uint32_t room) {
    const std::string root = options.folder + "\\partner-logs"; if (!Plain(options.folder) || !Plain(root)) return;
    struct Row { std::string path; uint64_t written = 0, size = 0; }; std::vector<Row> rows; uint64_t total = 0;
    for (const auto& e : List(root)) if (OwnLogFolder(e)) {
        Row r; r.path = root + "\\" + e.name; r.written = e.written;
        for (const auto& f : List(r.path)) if (!f.folder && !f.link && OwnLogName(f.name)) { r.size += f.size; r.written = (std::max)(r.written, f.written); }
        total += r.size; rows.push_back(r);
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.written != b.written ? a.written < b.written : a.path < b.path; });
    size_t left = rows.size();
    for (const auto& r : rows) {
        if (total + room <= options.keepLogBytes && left <= options.keepLogFolders) break;
        if (r.path == keep || r.path == partnerFolder) continue;
        for (const auto& f : List(r.path)) if (!f.folder && !f.link && OwnLogName(f.name) && DeleteFileA((r.path + "\\" + f.name).c_str())) total -= f.size;
        RemoveDirectoryA(r.path.c_str());   // refuses while somebody else's file is in it
        --left; ++stats.foldersPruned;
    }
    logBytes = total; logBytesKnown = true;
}
bool Engine::LogFolder(const Stamp& stamp, std::string& out) {
    const std::string root = options.folder + "\\partner-logs"; out = root + "\\" + Text(stamp);
    if (!MakeFolder(options.folder) || !MakeFolder(root)) return false;
    const bool there = FileThere(out);
    if (!MakeFolder(out)) return false;
    if (!there || !logBytesKnown) PruneLogs(out);
    return true;
}
// What becomes of an offered file: state, path and where to begin.
void Engine::Judge(Incoming& in) {
    const Message& m = in.offer; in.state = Incoming::State::Refuse;
    if (m.what == What::Save) {
        if (!options.saves) return;
        const std::string folder = SaveFolder(); if (folder.empty()) return;
        SaveName n; n.stamp = m.stamp; n.kind = m.kind; std::memcpy(n.level, m.level, sizeof(n.level));
        for (const auto& [name, sha] : known) if (sha == m.sha && FileThere(folder + "\\" + name)) {
            // The image it joined with: it takes the host's name for it, so that both PCs' copies are easy to match.
            in.state = Incoming::State::Have; const std::string better = Text(n), old = name; const Digest digest = sha;
            if (better != old && MoveFileExA((folder + "\\" + old).c_str(), (folder + "\\" + better).c_str(), 0)) { known.erase(old); known[better] = digest; stats.lastSave = better; }
            return; }
        const std::string name = FreeName(folder, n); if (name.empty()) return;
        in.target = folder + "\\" + name; in.path = in.target + kPart; DeleteFileA(in.path.c_str()); in.state = Incoming::State::Want; return;
    }
    std::string folder; if (!LogFolder(m.stamp, folder)) { SayOnce("logs-folder", "the folder %s cannot be used (error %lu); the partner's logs are not kept", folder.c_str(), GetLastError()); return; }
    if (m.live) { partnerFolder = folder; stats.partnerFolder = folder; }
    const std::string path = folder + "\\" + LogName(m.what); Digest sha;
    if (m.what == What::Log) {
        // A log only grows: what is here of it, from the running game or before, is its beginning.
        const uint64_t have = FileBytes(path); in.path = in.target = path;
        if (m.live) { if (have > MaxFileBytes) return; in.at = uint32_t(have); in.state = Incoming::State::Want; stats.partnerLive = in.at; return; }
        if (have > m.size || (have == m.size && HashFile(path, have, sha) && sha == m.sha)) { in.state = Incoming::State::Have; return; }
        in.at = have < m.size ? uint32_t(have) : 0; in.state = Incoming::State::Want; return;
    }
    // The same file as at an earlier meeting: once is enough.
    const std::string root = options.folder + "\\partner-logs";
    for (const auto& e : List(root)) if (OwnLogFolder(e)) {
        const std::string other = root + "\\" + e.name + "\\" + LogName(m.what);
        if (FileBytes(other) == m.size && HashFile(other, m.size, sha) && sha == m.sha) { in.state = Incoming::State::Have; return; } }
    in.target = path; in.path = path + kPart; DeleteFileA(in.path.c_str()); in.state = Incoming::State::Want;
}
void Engine::OnOffer(const Message& m) {
    if (m.epoch < peerEpoch) return;
    if (m.epoch > peerEpoch) { peerEpoch = m.epoch; incoming.clear(); assembly = {}; }
    auto at = incoming.find(m.id);
    if (at != incoming.end() && at->second.offer.sha == m.sha && at->second.offer.what == m.what && at->second.offer.size == m.size) {
        const auto& in = at->second;
        Answer(m.id, in.state == Incoming::State::Want ? Reply::Want : in.state == Incoming::State::Have ? Reply::Have : Reply::Refuse, in.state == Incoming::State::Want ? in.at : 0); return; }
    if (at == incoming.end() && incoming.size() >= kIncoming)
        for (auto i = incoming.begin(); i != incoming.end(); ++i) if (i->second.state != Incoming::State::Want) { incoming.erase(i); break; }
    if (at == incoming.end() && incoming.size() >= kIncoming) { ++stats.rejected; return; }
    Incoming in; in.offer = m; Judge(in); if (in.state == Incoming::State::Refuse) ++stats.refused;
    incoming[m.id] = in; OnOffer(m);
}
void Engine::Finalize(Incoming& in) {
    const Message& m = in.offer; Digest sha;
    if (!HashFile(in.path, m.size, sha) || sha != m.sha) {
        assembly = {}; ++stats.rejected;
        if (in.again) { if (in.path != in.target) DeleteFileA(in.path.c_str()); in.state = Incoming::State::Refuse; Answer(m.id, Reply::Refuse, 0); return; }
        in.again = true; in.at = 0; { File f(in.path, GENERIC_WRITE, TRUNCATE_EXISTING); } Answer(m.id, Reply::Want, 0); return;
    }
    bool ok = true; std::string name = in.target.substr(in.target.find_last_of('\\') + 1);
    if (m.what == What::Save) {
        const std::string folder = in.target.substr(0, in.target.find_last_of('\\')); std::vector<uint8_t> bytes(m.size); std::string same;
        { File f(in.path, GENERIC_READ, OPEN_EXISTING); if (f && ReadAt(f.h, 0, bytes.data(), m.size)) same = FindSame(folder, bytes.data(), m.size, m.sha); }
        if (!same.empty()) { DeleteFileA(in.path.c_str()); name = same; ++stats.savesKnown; }
        else {
            if (FileThere(in.target)) { SaveName n; if (Parse(name, n) && !(name = FreeName(folder, n)).empty()) in.target = folder + "\\" + name; }
            ok = MoveFileExA(in.path.c_str(), in.target.c_str(), 0) != 0; }
        if (ok) { known[name] = m.sha; ++stats.savesReceived; stats.lastSave = name; stats.lastSha = Hex(m.sha);
            Say(false, "save copy: %s of the host's game, %u bytes, sha256 %s", name.c_str(), m.size, Hex(m.sha).c_str()); PruneSaves(name); }
    } else if (in.path != in.target) ok = MoveFileExA(in.path.c_str(), in.target.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) SayOnce("finish", "%s could not be put in its place (error %lu)", name.c_str(), GetLastError());
    if (ok && m.what != What::Save) ++stats.filesReceived;
    in.state = ok ? Incoming::State::Have : Incoming::State::Refuse; Answer(m.id, ok ? Reply::Have : Reply::Refuse, 0);
}
void Engine::OnData(const Message& m) {
    const bool last = m.index + 1 == m.count; const auto ack = [&](uint32_t at, uint64_t pieces) { Message a; a.type = Type::Ack; a.id = m.id; a.epoch = peerEpoch; a.offset = at; a.pieces = pieces; Send(a); };
    if (m.epoch < peerEpoch) return;
    const auto found = incoming.find(m.id);
    if (m.epoch != peerEpoch || found == incoming.end()) { if (last) { Message a; a.type = Type::Answer; a.id = m.id; a.epoch = m.epoch; a.reply = Reply::Unknown; Send(a); } return; }
    Incoming& in = found->second; const uint32_t end = in.offer.live ? MaxFileBytes : in.offer.size;
    if (in.state != Incoming::State::Want) { if (last) Answer(m.id, in.state == Incoming::State::Have ? Reply::Have : Reply::Refuse, 0); return; }
    if (m.offset != in.at) { if (last) ack(in.at, 0); return; }
    if (uint64_t(m.offset) + m.raw > end) { ++stats.rejected; return; }
    auto& a = assembly;
    if (!a.active || a.id != m.id || a.offset != m.offset || a.raw != m.raw || a.packed != m.packed || a.crc != m.crc) {
        a.active = true; a.id = m.id; a.offset = m.offset; a.raw = m.raw; a.packed = m.packed; a.crc = m.crc; a.pieces = 0; a.bytes.assign(m.packed, 0); }
    std::memcpy(a.bytes.data() + size_t(m.index) * PieceBytes, m.piece, m.length); a.pieces |= 1ull << m.index;
    if (a.pieces != (m.count == 64 ? ~0ull : (1ull << m.count) - 1)) { if (last) ack(in.at, a.pieces); return; }
    std::vector<uint8_t> raw(m.raw);
    const bool whole = m.packed == m.raw ? (raw = a.bytes, true) : block_pack::Unpack(a.bytes.data(), m.packed, raw.data(), m.raw);
    a.active = false;
    if (!whole || Crc32(raw.data(), raw.size()) != m.crc) { ++stats.rejected; ack(in.at, 0); return; }
    if (in.offer.what != What::Save && logBytes + m.raw > options.keepLogBytes) {
        PruneLogs(in.target.substr(0, in.target.find_last_of('\\')), m.raw);
        if (logBytes + m.raw > options.keepLogBytes) { in.state = Incoming::State::Refuse; ++stats.refused; SayOnce("logs-full", "the partner's logs have reached their limit; the rest is not kept"); Answer(m.id, Reply::Refuse, 0); return; } }
    bool written = false;
    { File f(in.path, GENERIC_WRITE, OPEN_ALWAYS); BY_HANDLE_FILE_INFORMATION info{};
      if (f && GetFileInformationByHandle(f.h, &info) && !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) && info.nNumberOfLinks == 1 && SizeOf(f.h) == in.at) {
          OVERLAPPED at{}; at.Offset = in.at; DWORD n = 0; written = WriteFile(f.h, raw.data(), m.raw, &n, &at) && n == m.raw; } }
    if (!written) {   // somebody has it open, or the disk is full: the sender asks again in a moment
        if (++in.failures < kWriteFailures) return;
        in.state = Incoming::State::Refuse; ++stats.refused; SayOnce("write", "%s cannot be written (error %lu); it is not kept", in.path.c_str(), GetLastError()); Answer(m.id, Reply::Refuse, 0); return; }
    in.failures = 0; in.at += m.raw; ++stats.blocksReceived; stats.rawReceived += m.raw; if (in.offer.what != What::Save) logBytes += m.raw;
    if (in.offer.live) stats.partnerLive = in.at;
    ack(in.at, 0);
    if (!in.offer.live && in.at == in.offer.size) Finalize(in);
}
void Engine::Receive(const uint8_t* data, size_t size, uint64_t now) {
    Message m; if (!connected) return;
    if (!Decode(data, size, m)) { ++stats.rejected; return; }
    if (m.type == Type::Offer) { OnOffer(m); return; }
    if (m.type == Type::Data) { OnData(m); return; }
    if (m.epoch != epoch) return;
    answered = true; stats.silent = false;
    Item* i = Find(m.id); if (!i || i->state == Item::State::Done) return;
    const uint32_t size_ = i->offer.live ? stats.liveSize : i->offer.size;
    if (m.type == Type::Answer) {
        const bool current = block.active && block.id == m.id;
        if (m.reply == Reply::Have) { if (!i->offer.live) Finish(*i, true); return; }
        if (m.reply == Reply::Refuse) { Finish(*i, false); return; }
        if (current) block = {};
        if (m.reply == Reply::Unknown) { i->state = Item::State::New; return; }
        if (i->state == Item::State::Sending && !current) return;   // an answer to a repeated offer
        if (m.offset > MaxFileBytes || (!i->offer.live && m.offset >= i->offer.size)) { Finish(*i, false); return; }
        i->at = m.offset; i->state = Item::State::Sending; if (i->offer.live) stats.liveSent = i->at; return;
    }
    if (!block.active || block.id != m.id) return;
    if (m.offset == block.offset) {
        // Pieces are missing. Not again while the last repair is still on its way.
        if (now - block.repairedAt >= kRepairMs) { block.repairedAt = now; ++stats.resent; SendPieces(m.pieces); }
        return; }
    if (m.offset > size_) return;
    i->at = m.offset; block = {}; if (i->offer.live) stats.liveSent = i->at;
    if (!i->offer.live && i->at == i->offer.size) { i->state = Item::State::Offered; i->offeredAt = now; i->tries = 0; }   // until "have it"
}
} // namespace aimp::share
