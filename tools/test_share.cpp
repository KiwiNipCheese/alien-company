// Offline: copies of logs and saves for the partner's PC (net/share_wire.h, net/share_engine.*): the wire against anything, the rate cap, two engines
// over a bad link, a host that dies and comes back, and what may be deleted.
#include "net/share_engine.cpp"
#include <cassert>
#include <functional>
#include <random>
#include <set>

using namespace aimp::share;
using Bytes = std::vector<uint8_t>;
namespace {
std::string root;
std::mt19937 dice(7);
void Put(const std::string& path, const Bytes& b) { File f(path, GENERIC_WRITE, OPEN_ALWAYS); assert(f); SetEndOfFile(f.h); DWORD n = 0; assert(WriteFile(f.h, b.data(), DWORD(b.size()), &n, nullptr) && n == b.size()); }
void Put(const std::string& path, const std::string& s) { DeleteFileA(path.c_str()); Put(path, Bytes(s.begin(), s.end())); }
void Append(const std::string& path, const std::string& s) { File f(path, FILE_APPEND_DATA, OPEN_ALWAYS); DWORD n = 0; assert(f && WriteFile(f.h, s.data(), DWORD(s.size()), &n, nullptr)); }
Bytes Get(const std::string& path) { File f(path, GENERIC_READ, OPEN_EXISTING); if (!f) return {}; Bytes b(size_t(SizeOf(f.h))); if (!b.empty()) assert(ReadAt(f.h, 0, b.data(), uint32_t(b.size()))); return b; }
void Wipe(const std::string& folder) { for (const auto& e : List(folder)) { const auto p = folder + "\\" + e.name; if (e.folder && !e.link) Wipe(p); if (e.folder) RemoveDirectoryA(p.c_str()); else DeleteFileA(p.c_str()); } RemoveDirectoryA(folder.c_str()); }
std::string Lines(unsigned n, unsigned seed) { std::string s; char b[160]; for (unsigned i = 0; i < n; ++i) { std::snprintf(b, sizeof(b), "23:12:%02u.%03u t=%u [aimp][INFO][24920] line %u of seed %u, value %u\r\n", i / 60 % 60, i % 1000, 615249765 + i * 17, i, seed, unsigned(dice())); s += b; } return s; }
std::string Header(const char* time, unsigned pid) { return std::string("=== Alien: Isolation Multiplayer -- session ") + time + " (pid " + std::to_string(pid) + ", tick 1; each line) ===\r\n"; }
Bytes Save(unsigned seed, const char* level = "Production\\Tech_Comms") {
    Bytes b(2 * 1024 * 1024); std::mt19937 r(seed); std::memcpy(b.data(), "IAAC", 4); b[4] = 18; std::memcpy(b.data() + 32, level, std::strlen(level) + 1);
    for (size_t i = 200; i < 300000; ++i) b[i] = uint8_t(r() % 3 ? 0 : r()); return b;
}
Stamp At(int minute, int second) { Stamp s; s.year = 2026; s.month = 1; s.day = 15; s.hour = 1; s.minute = uint8_t(minute); s.second = uint8_t(second); return s; }
struct Pc {
    std::string game; Options o; std::unique_ptr<Engine> e; std::vector<std::string> said;
    Pc(const std::string& name, unsigned pid) : game(root + "\\" + name) { CreateDirectoryA(game.c_str(), nullptr); o.logFolder = game; o.folder = game + "\\aimp-share"; o.pid = pid; o.context = this;
        o.say = [](void* c, bool, const char* t) { static_cast<Pc*>(c)->said.push_back(t); }; }
    Engine& Start() { e = std::make_unique<Engine>(o); return *e; }
    std::vector<std::string> Saves() const { std::vector<std::string> v; for (const auto& x : List(o.folder + "\\saves")) v.push_back(x.name); std::sort(v.begin(), v.end()); return v; }
};
// Time in steps of 20 ms, the rate cap on both ways, loss, repeats and swapped order.
struct Link {
    uint64_t now = 1000000; Pace pace[2]; unsigned lossPct = 0; uint64_t bytes = 0; unsigned packets = 0;
    struct Fly { uint64_t at; int to; Packet p; }; std::vector<Fly> air;
    void Run(Engine* a, Engine* b, uint64_t ms, const std::function<void()>& each = {}) {
        Engine* e[2] = {a, b};
        for (const uint64_t end = now + ms; now < end; now += 20) {
            if (each) each();
            for (int i = 0; i < 2; ++i) if (e[i]) {
                e[i]->Step(now, !held[i]);
                Packet p; if (!held[i] && e[i]->Next(p)) { waiting[i] = p; held[i] = true; }
                if (held[i] && pace[i].Take(waiting[i].size, now)) { held[i] = false; bytes += waiting[i].size; ++packets;
                    if (dice() % 100 >= lossPct) { air.push_back({now + 50 + dice() % (lossPct ? 60 : 1), 1 - i, waiting[i]}); if (lossPct && dice() % 20 == 0) air.push_back({now + 200, 1 - i, waiting[i]}); } } }
            for (size_t i = 0; i < air.size();) if (air[i].at <= now) { const auto f = air[i]; air.erase(air.begin() + i); if (e[f.to]) e[f.to]->Receive(f.p.bytes, f.p.size, now); } else ++i;
        }
    }
    Packet waiting[2]; bool held[2]{};
};

void Wire() {
    std::vector<Message> all; Bytes piece(PieceBytes, 7);
    Message m; m.id = 5; m.epoch = 9; m.what = What::Log; m.live = true; m.stamp = At(1, 2); all.push_back(m);
    m.live = false; m.size = 1234; m.sha[3] = 4; all.push_back(m); m.what = What::Save; std::strcpy(m.level, "TECH_COMMS"); m.kind = SaveKind::Join; all.push_back(m);
    Message a; a.type = Type::Answer; a.id = 5; a.epoch = 9; a.reply = Reply::Want; a.offset = 77; all.push_back(a);
    Message d; d.type = Type::Data; d.id = 5; d.epoch = 9; d.offset = 32768; d.raw = 32768; d.packed = 2500; d.crc = 1; d.index = 2; d.count = 3; d.length = 500; d.piece = piece.data(); all.push_back(d);
    Message k; k.type = Type::Ack; k.id = 5; k.epoch = 9; k.offset = 65536; k.pieces = 0x8000000000000001ull; all.push_back(k);
    for (const auto& in : all) {
        uint8_t b[MaxPacket]{}; const unsigned n = Encode(in, b); assert(n && n <= 1200);
        Message out; assert(Decode(b, n, out)); uint8_t again[MaxPacket]{}; assert(Encode(out, again) == n && !std::memcmp(b, again, n));
        for (unsigned cut = 0; cut < n; ++cut) assert(!Decode(b, cut, out));
        uint8_t longer[MaxPacket + 8]{}; std::memcpy(longer, b, n); assert(!Decode(longer, n + 1, out));
        for (unsigned i = 0; i < n; ++i) for (int bit = 0; bit < 8; ++bit) { uint8_t bad[MaxPacket]; std::memcpy(bad, b, n); bad[i] ^= uint8_t(1 << bit); Message x; if (Decode(bad, n, x)) assert(Valid(x)); }
    }
    uint8_t b[MaxPacket]; m = all[2]; std::strcpy(m.level, "..\\..\\x"); assert(!Encode(m, b)); std::strcpy(m.level, "a b"); assert(!Encode(m, b));
    m = all[2]; m.size = MaxSaveBytes + 1; assert(!Encode(m, b)); m = all[1]; m.size = MaxFileBytes + 1; assert(!Encode(m, b)); m.size = 0; assert(!Encode(m, b));
    m = all[1]; m.stamp.month = 13; assert(!Encode(m, b)); m = all[1]; m.what = What(5); assert(!Encode(m, b)); m = all[1]; m.id = 0; assert(!Encode(m, b));
    d = all[4]; d.count = 4; assert(!Encode(d, b)); d = all[4]; d.index = 3; assert(!Encode(d, b)); d = all[4]; d.length = 499; assert(!Encode(d, b));
    d = all[4]; d.raw = BlockBytes + 1; assert(!Encode(d, b)); d = all[4]; d.packed = d.raw + 1; assert(!Encode(d, b));
    for (int i = 0; i < 20000; ++i) { uint8_t junk[MaxPacket]; const unsigned n = dice() % (MaxPacket + 1); for (unsigned j = 0; j < n; ++j) junk[j] = uint8_t(dice()); const uint32_t magic = Magic; if (n >= 6) { std::memcpy(junk, &magic, 4); junk[4] = Version; junk[5] = uint8_t(dice() % 6); } Message x; if (Decode(junk, n, x)) assert(Valid(x)); }

    SaveName n; assert(Parse("20260114-201530_TECH_COMMS_station_host.ais", n) && n.host && n.kind == SaveKind::Station && !std::strcmp(n.level, "TECH_COMMS") && Text(n) == "20260114-201530_TECH_COMMS_station_host.ais");
    assert(Parse("20260114-201530_BSP_LV426_PT01_join_friend.ais", n) && !n.host && n.kind == SaveKind::Join);
    for (const char* no : {"CHSV01.ais", "20260114-201530_TECH_COMMS_station_host.ais.bak", "20260114-201530__station_host.ais", "20260132-201530_X_station_host.ais", "20260114-201530_x_station_host.ais", "20260114_201530_X_station_host.ais",
        "20260114-201530_X_manual_host.ais", "20260114-201530_X_station_me.ais", "a20260114-201530_X_station_host.ais", ""}) assert(!Parse(no, n));
    Stamp s; unsigned long pid = 0; assert(ParseLogHeader(Header("2026-01-14 20:15:30", 22868), s, &pid) && pid == 22868 && Text(s) == "20260114-201530");
    assert(!ParseLogHeader("hello", s, &pid) && !ParseLogHeader("=== x -- session 2026-13-14 20:15:30 (pid 4", s, &pid));
    const char abc[] = "abc"; assert(Hex(aimp::sha256::Of(reinterpret_cast<const uint8_t*>(abc), 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    assert(Crc32(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u);
    const auto save = Save(1); assert(LevelOf(save.data(), save.size()) == "TECH_COMMS" && LevelOf(save.data(), 10) == "UNKNOWN");
}
void Rate() {
    for (const unsigned frame : {4u, 16u, 33u, 200u}) {
        Pace p; uint64_t bytes = 0, now = 5000; const uint64_t end = now + 60000;
        for (; now < end; now += frame) if (p.Take(1032, now)) bytes += 1032;
        assert(bytes <= uint64_t(RateBytes) * 60 + BurstBytes); if (frame <= 33) assert(bytes >= uint64_t(RateBytes) * 57);
    }
    Pace p; assert(!p.Busy(0, 90, 80, 1000) && p.Busy(8193, 90, 80, 1000) && !p.Busy(8000, 90, 80, 999 + BacklogPauseMs + 1)); assert(p.Busy(9000, 90, 80, 2000) && p.Busy(0, 90, 80, 1999 + BacklogPauseMs) && !p.Busy(0, 90, 80, 2000 + BacklogPauseMs) && p.Busy(0, 400, 80, 3000) && !p.Busy(0, 400, 0, 9000));
}
// The host's logs and saves over a bad link; it dies; its next start sends only what is missing.
void Session(unsigned loss) {
    Wipe(root); CreateDirectoryA(root.c_str(), nullptr);
    Pc host("host", 100), guest("guest", 200); const auto G = [&](const char* n) { return host.game + "\\" + n; };
    std::string own = Header("2026-01-15 01:00:00", 100) + Lines(3000, 1);
    Put(G("aimp.log"), own); Put(G("aimp.1.log"), Header("2026-01-14 23:00:00", 90) + Lines(900, 2)); Put(G("aimp.2.log"), Header("2026-01-14 22:00:00", 80) + Lines(700, 3)); Put(G("aimp.3.log"), "an older version's log without a time\r\n");
    Put(G("aimp-startup.log"), Lines(50, 4)); Put(guest.game + "\\aimp.log", Header("2026-01-15 01:00:05", 200) + Lines(200, 5));
    Put(G("aimp-secret.txt"), "never named, never sent");
    auto& h = host.Start(); auto& g = guest.Start(); Link link; link.lossPct = loss;
    const auto image = Save(10); const auto a = h.KeepSave(image.data(), image.size(), SaveKind::Join, At(0, 1), true, true), b = g.KeepSave(image.data(), image.size(), SaveKind::Join, At(0, 3), false, false);
    assert(a == "20260115-010001_TECH_COMMS_join_host.ais" && b == "20260115-010003_TECH_COMMS_join_friend.ais");
    h.Connect(1000, link.now); g.Connect(500, link.now);
    unsigned grown = 0; const auto grow = [&] { if (++grown % 50 == 0) { const auto more = Lines(20, grown); own += more; Append(G("aimp.log"), more); } };   // 1.5 KB/s
    link.Run(&h, &g, 40000, grow);
    const auto station = Save(11); const auto s = h.KeepSave(station.data(), station.size(), SaveKind::Station, At(3, 0), true, true);
    const auto second = h.KeepSave(station.data(), station.size(), SaveKind::Join, At(3, 5), true, true); assert(second == s);   // the same bytes: one copy
    link.Run(&h, &g, loss ? 240000 : 90000, grow);
    const std::string logs = guest.o.folder + "\\partner-logs\\";
    assert(Get(logs + "20260114-230000\\aimp.log") == Get(G("aimp.1.log")) && Get(logs + "20260114-220000\\aimp.log") == Get(G("aimp.2.log")));
    assert(Get(logs + "20260115-010000\\aimp-startup.log") == Get(G("aimp-startup.log")) && !FileThere(logs + "20260115-010000\\aimp-crash.txt"));
    assert(guest.Saves() == (std::vector<std::string>{"20260115-010001_TECH_COMMS_join_friend.ais", "20260115-010300_TECH_COMMS_station_friend.ais"}));   // its own copy took the host's time
    assert(Get(guest.o.folder + "\\saves\\20260115-010300_TECH_COMMS_station_friend.ais") == station && Get(host.o.folder + "\\saves\\" + s) == station);
    assert(h.Read().savesDelivered == 2 && !h.Read().waiting && h.Read().rejected == 0);
    // The other way: the guest's own log.
    assert(Get(host.o.folder + "\\partner-logs\\20260115-010005\\aimp.log") == Get(guest.game + "\\aimp.log"));
    // The host is gone in the middle of it.
    auto got = Get(logs + "20260115-010000\\aimp.log"); const std::string there(got.begin(), got.end());
    assert(own.compare(0, there.size(), there) == 0 && own.size() - there.size() < (loss ? 20000u : 8000u));
    std::printf("  loss %u%%: %u KB in %u packets, %llu KB of files packed to %llu KB, %u repairs; the dead host's log lacks %u bytes\n", loss, unsigned(link.bytes / 1024), link.packets, h.Read().rawSent / 1024, h.Read().packedSent / 1024, h.Read().resent, unsigned(own.size() - there.size()));
    host.e.reset(); link.air.clear(); link.held[0] = false; g.Disconnect();
    // Its next process moved the logs on by one.
    DeleteFileA(G("aimp.3.log").c_str()); MoveFileA(G("aimp.2.log").c_str(), G("aimp.3.log").c_str()); MoveFileA(G("aimp.1.log").c_str(), G("aimp.2.log").c_str()); MoveFileA(G("aimp.log").c_str(), G("aimp.1.log").c_str()); Put(G("aimp.log"), Header("2026-01-15 02:00:00", 101) + Lines(10, 9)); Put(G("aimp-crash.txt"), "it died\r\n");
    Pc back("host", 101); auto& h2 = back.Start(); h2.Connect(2000, link.now); g.Connect(2500, link.now); link.Run(&h2, &g, loss ? 60000 : 30000);
    got = Get(logs + "20260115-010000\\aimp.log"); assert(std::string(got.begin(), got.end()) == own);
    assert(Get(logs + "20260115-020000\\aimp.log") == Get(G("aimp.log")) && Get(logs + "20260115-020000\\aimp-crash.txt") == Get(G("aimp-crash.txt")));
    assert(!FileThere(logs + "20260115-020000\\aimp-startup.log"));   // the same one as before
    assert(h2.Read().rawSent < 45000);                                 // only what was missing
    // Nothing else, and no name of anybody else's.
    std::set<std::string> names; for (const auto& f : List(logs.substr(0, logs.size() - 1))) for (const auto& x : List(logs + f.name)) names.insert(x.name);
    assert(names == (std::set<std::string>{"aimp.log", "aimp-startup.log", "aimp-crash.txt"}));
}
void Switches() {
    Wipe(root); CreateDirectoryA(root.c_str(), nullptr); Pc host("host", 100), guest("guest", 200);
    Put(host.game + "\\aimp.log", Header("2026-01-15 01:00:00", 100) + Lines(100, 1)); Put(guest.game + "\\aimp.log", Header("2026-01-15 01:00:05", 200) + Lines(100, 1));
    host.o.logs = false; guest.o.saves = false; auto& h = host.Start(); auto& g = guest.Start(); Link link; const auto save = Save(3);
    assert(!h.KeepSave(save.data(), save.size(), SaveKind::Station, At(1, 1), true, true).empty() && g.KeepSave(save.data(), save.size(), SaveKind::Join, At(1, 1), false, false).empty());
    h.Connect(5, link.now); g.Connect(5, link.now); link.Run(&h, &g, 20000);
    assert(guest.Saves().empty() && !FileThere(guest.o.folder + "\\partner-logs") && FileThere(host.o.folder + "\\partner-logs\\20260115-010005\\aimp.log") && !h.Read().waiting);
    // Nobody answers: a few offers, then next to nothing.
    guest.e.reset(); h.Disconnect(); h.KeepSave(Save(4).data(), save.size(), SaveKind::Station, At(2, 1), true, true); host.o.logs = true; auto& alone = host.Start(); alone.Connect(9, link.now);
    link.air.clear(); link.packets = 0; link.Run(&alone, nullptr, 600000); assert(alone.Read().silent && link.packets < 60); unsigned lines = 0; for (const auto& t : host.said) lines += t.find("does not answer") != std::string::npos; assert(lines == 1);
}
void Foreign() {
    Wipe(root); CreateDirectoryA(root.c_str(), nullptr); Pc pc("pc", 1); const std::string saves = pc.o.folder + "\\saves", logs = pc.o.folder + "\\partner-logs", outside = root + "\\outside";
    for (const auto& f : {pc.o.folder, saves, logs, outside}) CreateDirectoryA(f.c_str(), nullptr);
    const std::vector<std::string> foreign = {saves + "\\CHSV01.ais", saves + "\\my save.ais", saves + "\\20200101-000000_TECH_COMMS_station_host.ais.bak", saves + "\\20200101-000000_tech_station_host.ais", saves + "\\notes.ais.part", outside + "\\aimp.log"};
    for (const auto& f : foreign) Put(f, "not ours"); CreateDirectoryA((saves + "\\20200101-000000_TECH_COMMS_station_host.ais").c_str(), nullptr);
    Put(saves + "\\20200101-000000_TECH_COMMS_join_host.ais.part", "left behind by a crash");
    auto& e = pc.Start(); std::vector<std::string> made;
    for (int i = 0; i < 25; ++i) { const auto b = Save(100 + i); made.push_back(e.KeepSave(b.data(), b.size(), i / 2 % 2 ? SaveKind::Checkpoint : SaveKind::Station, i < 2 ? At(7, 7) : At(8, i), true, false)); assert(!made.back().empty()); }
    assert(made[1] == "20260115-010708_TECH_COMMS_station_host.ais");   // two in one second
    unsigned own = 0; SaveName n; for (const auto& x : List(saves)) own += !x.folder && Parse(x.name, n); assert(own == 20 && FileThere(saves + "\\" + made.back()) && !FileThere(saves + "\\" + made.front()));
    for (const auto& f : foreign) assert(FileThere(f)); assert(FileThere(saves + "\\20200101-000000_TECH_COMMS_station_host.ais") && !FileThere(saves + "\\20200101-000000_TECH_COMMS_join_host.ais.part"));
    const auto last = Save(124); assert(e.KeepSave(last.data(), last.size(), SaveKind::Join, At(9, 9), true, false) == made.back());
    auto& later = pc.Start(); assert(later.KeepSave(last.data(), last.size(), SaveKind::Join, At(9, 9), true, false) == made.back());   // found again by the next process
    // The partner's logs: 100 KB in all here. Somebody's own file and folder stay, a link is not followed.
    pc.o.keepLogBytes = 100000; auto& r = pc.Start(); r.Connect(1, 1);
    CreateDirectoryA((logs + "\\20200101-000000").c_str(), nullptr); Put(logs + "\\20200101-000000\\aimp.log", Bytes(60000, 'x')); Put(logs + "\\20200101-000000\\mine.txt", "mine");
    CreateDirectoryA((logs + "\\my logs").c_str(), nullptr); Put(logs + "\\my logs\\aimp.log", Bytes(500000, 'x')); Put(logs + "\\aimp.log", "mine");
    const std::string link = logs + "\\20200102-000000"; std::system(("mklink /J \"" + link + "\" \"" + outside + "\" >nul").c_str()); assert(FileThere(link));
    const auto deliver = [&](uint16_t id, const Stamp& at, unsigned blocks) { Message o; o.id = id; o.epoch = 3; o.what = What::Log; o.live = true; o.stamp = at; uint8_t b[MaxPacket]; r.Receive(b, Encode(o, b), 1);
        for (unsigned i = 0; i < blocks; ++i) { Bytes raw(BlockBytes); for (auto& c : raw) c = uint8_t(dice()); Message d; d.type = Type::Data; d.id = id; d.epoch = 3; d.offset = i * BlockBytes; d.raw = d.packed = BlockBytes; d.crc = Crc32(raw.data(), raw.size()); d.count = uint8_t(PieceCount(d.packed));
            for (unsigned k = 0; k < d.count; ++k) { d.index = uint8_t(k); d.length = uint16_t(PieceLength(d.packed, k)); d.piece = raw.data() + k * PieceBytes; r.Receive(b, Encode(d, b), 1); } } };
    deliver(1, At(1, 0), 1); deliver(2, At(2, 0), 2); assert(!FileThere(logs + "\\20200101-000000\\aimp.log") && FileThere(logs + "\\20200101-000000\\mine.txt"));
    deliver(3, At(3, 0), 9); assert(FileBytes(logs + "\\20260115-010300\\aimp.log") <= 100000 && !FileThere(logs + "\\20260115-010100") && r.Read().refused);
    assert(FileThere(outside + "\\aimp.log") && FileThere(logs + "\\my logs\\aimp.log") && FileThere(logs + "\\aimp.log"));
    deliver(4, [] { Stamp s; s.year = 2020; s.month = 1; s.day = 2; return s; }(), 1); assert(Get(outside + "\\aimp.log").size() == 8);   // not into the linked folder
    RemoveDirectoryA(link.c_str());
}
void Hostile() {
    Wipe(root); CreateDirectoryA(root.c_str(), nullptr); Pc pc("pc", 1); auto& e = pc.Start(); e.Connect(1, 1); uint8_t b[MaxPacket]; Packet p;
    const auto send = [&](const Message& m) { const unsigned n = Encode(m, b); assert(n); e.Receive(b, n, 1); };
    const auto reply = [&](Message& out) { bool any = false; while (e.Next(p)) any = Decode(p.bytes, p.size, out); return any; };
    Bytes raw(1500, 'a'); Message d; d.type = Type::Data; d.id = 1; d.epoch = 3; d.raw = d.packed = 1500; d.crc = Crc32(raw.data(), raw.size()); d.count = 2;
    const auto piece = [&](unsigned i) { d.index = uint8_t(i); d.length = uint16_t(PieceLength(d.packed, i)); d.piece = raw.data() + i * PieceBytes; send(d); };
    Message r; piece(0); assert(!reply(r)); piece(1); assert(reply(r) && r.reply == Reply::Unknown);                        // never offered
    Message o; o.id = 1; o.epoch = 3; o.what = What::Crash; o.stamp = At(1, 1); o.size = 1500; o.sha = aimp::sha256::Of(raw.data(), raw.size()); send(o); assert(reply(r) && r.reply == Reply::Want && !r.offset);
    const std::string file = pc.o.folder + "\\partner-logs\\20260115-010101\\aimp-crash.txt";
    piece(1); assert(reply(r) && r.type == Type::Ack && !r.offset && r.pieces == 2); piece(1); piece(1); reply(r); assert(r.pieces == 2 && !FileThere(file));   // a missing piece, repeats
    d.crc ^= 1; piece(0); piece(1); assert(reply(r) && r.type == Type::Ack && !r.pieces && !FileThere(file)); d.crc ^= 1;                  // not what it says it is
    d.offset = 400; piece(0); piece(1); assert(reply(r) && r.type == Type::Ack && !r.offset); d.offset = 0;                                  // a gap
    raw.push_back('b'); d.raw = d.packed = 1501; d.crc = Crc32(raw.data(), raw.size()); piece(0); piece(1); assert(!FileThere(file)); raw.pop_back(); d.raw = d.packed = 1500; d.crc = Crc32(raw.data(), raw.size());   // more than offered
    piece(0); piece(1); assert(reply(r) && r.reply == Reply::Have && Get(file) == raw);
    piece(1); assert(reply(r) && r.reply == Reply::Have); o.epoch = 2; send(o); assert(!reply(r));                                           // a repeat, an older connection
    // Packed bytes that unpack to something else, and pieces of nonsense.
    o.epoch = 4; o.id = 2; o.stamp = At(2, 2); o.what = What::Startup; o.sha[0] ^= 1; send(o); reply(r); assert(r.reply == Reply::Want);
    for (int i = 0; i < 3000; ++i) { Bytes junk(1 + dice() % 900); for (auto& c : junk) c = uint8_t(dice()); Message x; x.type = Type::Data; x.id = 2; x.epoch = 4; x.raw = uint32_t(junk.size()) + 1 + dice() % 500; x.packed = uint32_t(junk.size()); x.crc = dice(); x.count = 1; x.length = uint16_t(junk.size()); x.piece = junk.data(); send(x); while (e.Next(p)) {} }
    d.id = 2; d.epoch = 4; piece(0); piece(1); assert(reply(r) && r.type == Type::Answer && r.reply == Reply::Want && !r.offset);            // the whole has another hash: once more ...
    piece(0); piece(1); assert(reply(r) && r.reply == Reply::Refuse && !FileThere(pc.o.folder + "\\partner-logs\\20260115-010202\\aimp-startup.log"));   // ... then never
    for (unsigned i = 0; i < 500; ++i) { o.id = uint16_t(10 + i); o.sha[1] = uint8_t(i); o.stamp = At(int(i / 60), int(i % 60)); send(o); while (e.Next(p)) {} }
    assert(List(pc.o.folder + "\\partner-logs").size() <= 101);
    for (int i = 0; i < 20000; ++i) { uint8_t junk[MaxPacket]; const unsigned n = dice() % MaxPacket; for (unsigned j = 0; j < n; ++j) junk[j] = uint8_t(dice()); e.Receive(junk, n, 1); }
    for (int i = 0; i < 5000; ++i) { o.id = uint16_t(1 + i % 60000); send(o); } unsigned replies = 0; while (e.Next(p)) ++replies; assert(replies <= 256);   // a flood while nothing may leave
    // Answers nobody asked for.
    Message a; a.type = Type::Ack; a.id = 7; a.epoch = 1; a.offset = 5; send(a); a.type = Type::Answer; send(a);
    for (const auto& x : List(pc.game)) assert(x.name == "aimp-share"); for (const auto& x : List(pc.o.folder)) assert(x.name == "partner-logs");
}
}  // namespace
int main() {
    char temp[MAX_PATH]; GetTempPathA(MAX_PATH, temp); root = std::string(temp) + "aimp-test-share-" + std::to_string(GetCurrentProcessId());
    Wire(); std::puts("wire PASS"); Rate(); std::puts("rate cap PASS"); Session(0); Session(20); std::puts("two PCs PASS"); Switches(); std::puts("switches PASS"); Foreign(); std::puts("limits and foreign files PASS"); Hostile(); std::puts("hostile partner PASS");
    Wipe(root); return 0;
}
