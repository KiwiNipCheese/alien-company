#pragma once
#include "net/share_wire.h"
#include <windows.h>
#include <deque>
#include <map>
#include <string>
#include <vector>

// The whole of net/share_channel.h except the thread, the locks and the link: what is offered, what is taken, the files and their limits.
// One thread only (the worker of share_channel.cpp; the offline test drives two of them against each other over a bad link).
//
//   <folder>\saves\<date-time>_<LEVEL>_<station|checkpoint|join>_<host|friend>.ais      the newest `keepSaves`
//   <folder>\partner-logs\<date-time the partner's game started>\aimp.log ...            `keepLogBytes` in all, the oldest go first
//
// Deleted are only files whose names this makes itself, in these two folders, and never through a link to another folder.
namespace aimp::share {
struct Options {
    std::string logFolder;          // where this game's aimp.log is
    std::string folder;             // aimp-share
    unsigned long pid = 0;          // this process: its own aimp.log has it in the first line
    bool logs = true, saves = true; // [share] logs: send ours. [share] saves: keep copies here, and send them
    unsigned keepSaves = 20, keepLogFolders = 100;
    uint64_t keepLogBytes = 200ull * 1024 * 1024;
    void (*say)(void* context, bool warning, const char* text) = nullptr;
    void* context = nullptr;
};
struct Packet { uint16_t size = 0; uint8_t bytes[MaxPacket]; };
struct Stats {
    uint32_t savesKept = 0, savesKnown = 0, savesFailed = 0, savesDelivered = 0, savesReceived = 0, savesPruned = 0;
    uint32_t liveSize = 0, liveSent = 0, filesDelivered = 0, filesReceived = 0, blocksSent = 0, blocksReceived = 0, resent = 0, rejected = 0, refused = 0, foldersPruned = 0;
    uint32_t partnerLive = 0;       // bytes of the partner's running log on this disk
    uint64_t rawSent = 0, packedSent = 0, rawReceived = 0;
    unsigned waiting = 0;           // files not delivered yet
    bool connected = false, silent = false;
    std::string partnerFolder, lastSave, lastSha;
};

class Engine {
public:
    explicit Engine(const Options& options);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    void Connect(uint32_t epoch, uint64_t now);   // larger than the last one this PC used
    void Disconnect();
    // A copy of a save, checked by reading it back. offer: the partner gets it too. Returns its name, "" when it could not be made.
    std::string KeepSave(const uint8_t* bytes, size_t size, SaveKind kind, const Stamp& stamp, bool host, bool offer);
    void Receive(const uint8_t* data, size_t size, uint64_t now);
    // linkEmpty: everything Next() gave out has left.
    void Step(uint64_t now, bool linkEmpty);
    bool Next(Packet& out);
    const Stats& Read() const { return stats; }

private:
    struct Item {
        enum class State : uint8_t { New, Offered, Sending, Done } state = State::New;
        Message offer; std::string path; uint32_t at = 0; uint64_t offeredAt = 0; unsigned tries = 0, order = 0; DWORD fileHigh = 0, fileLow = 0;
    };
    struct Block { bool active = false; uint16_t id = 0; uint32_t offset = 0, raw = 0, crc = 0; std::vector<uint8_t> packed; uint64_t sentAt = 0, repairedAt = 0; unsigned tries = 0; };
    struct Incoming {
        enum class State : uint8_t { Want, Have, Refuse } state = State::Refuse;
        Message offer; std::string path, target; uint32_t at = 0; bool again = false; unsigned failures = 0;
    };
    struct Assembly { bool active = false; uint16_t id = 0; uint32_t offset = 0, raw = 0, packed = 0, crc = 0; uint64_t pieces = 0; std::vector<uint8_t> bytes; };
    struct Pending { std::string name; Digest sha{}; uint32_t size = 0; };

    void Say(bool warning, const char* format, ...);
    void SayOnce(const char* key, const char* format, ...);
    void Send(const Message& m);
    void Answer(uint16_t id, Reply reply, uint32_t offset);
    void Offer(Item& item, uint64_t now);
    bool Prepare(Item& item);
    bool MakeBlock(Item& item);
    void SendPieces(uint64_t have);
    Item* Find(uint16_t id);
    void Finish(Item& item, bool delivered);
    void AddItem(What what, unsigned order, const std::string& path, const Stamp& stamp);
    void AddSave(const Pending& save);
    void OpenLive();
    void OnOffer(const Message& m);
    void Judge(Incoming& in);
    void OnData(const Message& m);
    void Finalize(Incoming& in);
    bool LogFolder(const Stamp& stamp, std::string& out);
    void PruneLogs(const std::string& keep, uint32_t room = 0);
    void PruneSaves(const std::string& keep);
    std::string SaveFolder();
    std::string FreeName(const std::string& folder, SaveName name);
    std::string FindSame(const std::string& folder, const uint8_t* bytes, uint32_t size, const Digest& sha);

    Options options;
    Stats stats;
    std::deque<Packet> out;
    // Sending
    uint32_t epoch = 0; uint16_t nextId = 0; bool connected = false, answered = false; uint64_t liveBlockAt = 0;
    std::vector<Item> items; Block block; std::deque<Pending> pending;
    HANDLE live = INVALID_HANDLE_VALUE; Stamp liveStamp;
    // Taking
    uint32_t peerEpoch = 0; std::map<uint16_t, Incoming> incoming; Assembly assembly; std::string partnerFolder;
    uint64_t logBytes = 0; bool logBytesKnown = false, partsCleared = false;
    std::map<std::string, Digest> known;   // copies made or taken by this process, by name
    std::map<std::string, bool> said;
};
} // namespace aimp::share
