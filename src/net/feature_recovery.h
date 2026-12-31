#pragma once
// One failing feature never ends the session (a small desync is fine, being thrown out is not).
// Once gameplay is admitted, a feature whose channel or native half fails is taken down alone on both machines, waits, and
// comes up again by its own ordinary handshake. The players stay connected; meanwhile that feature is simply not synchronised.
// Every packet of these features travels in the one reliable, ordered stream, so "reset" and its acknowledgement also prove
// that nothing from before the reset can arrive after it. feature_recovery.cpp is the runtime; this is the policy and FRS1.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
namespace aimp::feature_recovery {
enum class Feature : uint8_t { Hiding = 1, HidingKill, Tools, Pickups, Npc, Alien, Thrown, Explosion, Doors };
constexpr unsigned kFeatures = 9;
inline const char* Name(Feature f) {
    static const char* const names[] = {"none", "hiding", "hiding_kill", "tools", "pickups", "npc", "alien", "thrown", "explosion", "doors"};
    const auto i = unsigned(f); return names[i <= kFeatures ? i : 0];
}
inline Feature Parse(const std::string& name) {
    for (unsigned i = 1; i <= kFeatures; ++i) if (name == Name(Feature(i))) return Feature(i);
    return Feature(0);
}
// Both machines hold half of a protocol (transactions, revisions): both start again. The others are this machine's own.
inline bool Shared(Feature f) { return f >= Feature::Hiding && f <= Feature::Npc; }

constexpr uint32_t kQuietMs = 300000;    // this long without a failure: the next one is a first one again
constexpr uint32_t kResumeMs = 20000;    // a feature that does not come up in this time failed again
constexpr uint32_t kIdleMs = 15000;      // its native rest that is still not gone then no longer holds the others up
constexpr uint32_t kResendMs = 1000;
// Never given up for good: a level or a moment later it can work again, and a try costs nothing anybody notices.
inline uint32_t BackoffMs(unsigned failures) {
    constexpr uint32_t ms[] = {500, 2000, 8000, 30000, 60000};
    return ms[(std::min)(failures ? failures : 1u, 5u) - 1];
}

enum class Phase : uint8_t { Running, Stopped, Resuming };
struct Machine {
    Phase phase = Phase::Running;
    unsigned failures = 0;                                  // within kQuietMs of each other
    uint32_t failedAt = 0, resumeAt = 0, resumingAt = 0, sentAt = 0;
    uint32_t round = 0, peerRound = 0;                      // resets asked of the peer / asked by it
    bool acked = true;
    uint32_t total = 0, peerTotal = 0, recovered = 0;

    // This machine's half failed: the caller resets it now.
    void Fail(uint32_t now, bool shared) {
        if (failures && now - failedAt > kQuietMs) failures = 0;
        ++failures; ++total; failedAt = now; phase = Phase::Stopped; resumeAt = now + BackoffMs(failures);
        if (shared) { ++round; acked = false; sentAt = 0; }
    }
    uint32_t WaitMs(uint32_t now) const { return int32_t(resumeAt - now) > 0 ? resumeAt - now : 0; }
    // The peer's half failed. True: this half is up (or coming up) and has to be reset by the caller.
    bool PeerReset(uint32_t now, uint32_t value, uint32_t waitMs) {
        if (!value || value == peerRound) return false;     // a repeated request only wants its acknowledgement
        peerRound = value; ++peerTotal;
        const auto at = now + (std::min)(waitMs, 60000u);
        const bool up = phase != Phase::Stopped;
        if (up || int32_t(at - resumeAt) > 0) resumeAt = at;
        phase = Phase::Stopped; return up;
    }
    bool PeerAck(uint32_t value) { if (acked || value != round) return false; acked = true; return true; }
    bool WantsSend(uint32_t now) const { return !acked && (!sentAt || now - sentAt >= kResendMs); }
    void Sent(uint32_t now) { sentAt = now ? now : 1; }
    // idle: nothing native is left of the stopped half.
    bool Resume(uint32_t now, bool idle) {
        if (phase != Phase::Stopped || !acked || !idle || int32_t(now - resumeAt) < 0) return false;
        phase = Phase::Resuming; resumingAt = now; return true;
    }
    void Up() { if (phase == Phase::Resuming) { phase = Phase::Running; ++recovered; } }
    bool ResumeExpired(uint32_t now) const { return phase == Phase::Resuming && now - resumingAt > kResumeMs; }
};
inline const char* PhaseName(Phase p) { return p == Phase::Running ? "running" : p == Phase::Stopped ? "stopped" : "resuming"; }

// FRS1: magic 4, kind 1, feature 1, reason length 1, 0, load key 8, round 4, wait 4, reason.
// Stopping: why the sender ends the session (load barrier Abort, admission failure); the receiver only logs and shows it.
constexpr uint32_t Magic = 0x31535246;
constexpr unsigned Header = 24, MaxReason = 120, MaxBytes = Header + MaxReason;
enum class Kind : uint8_t { Reset = 1, Ack, Stopping };
struct Packet { Kind kind = Kind::Reset; Feature feature = Feature(0); uint64_t key = 0; uint32_t round = 0, waitMs = 0; std::string reason; };
inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }
inline bool Valid(const Packet& p) {
    if (p.kind == Kind::Stopping) return !uint8_t(p.feature) && !p.round;
    return (p.kind == Kind::Reset || p.kind == Kind::Ack) && Shared(p.feature) && p.round && p.key;
}
// A reason is a name of this program's own, printed in a log and a JSON string: nothing else is let through.
inline std::string Clean(const char* text) {
    std::string out; for (const char* c = text ? text : ""; *c && out.size() < MaxReason; ++c)
        out += (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || std::strchr("_:.-", *c) ? *c : '_';
    return out;
}
inline unsigned Encode(const Packet& p, uint8_t* out, unsigned capacity) {
    const auto reason = Clean(p.reason.c_str()); const auto n = unsigned(Header + reason.size());
    if (!out || capacity < n || !Valid(p)) return 0;
    std::memset(out, 0, n); Put(out, Magic, 4); out[4] = uint8_t(p.kind); out[5] = uint8_t(p.feature); out[6] = uint8_t(reason.size());
    Put(out + 8, p.key, 8); Put(out + 16, p.round, 4); Put(out + 20, p.waitMs, 4); std::memcpy(out + Header, reason.data(), reason.size()); return n;
}
inline bool Decode(const uint8_t* b, unsigned n, Packet& out) {
    out = {}; if (!b || n < Header || Get(b, 4) != Magic || b[7] || b[6] > MaxReason || n != Header + b[6]) return false;
    Packet p; p.kind = Kind(b[4]); p.feature = Feature(b[5]); p.key = Get(b + 8, 8); p.round = uint32_t(Get(b + 16, 4)); p.waitMs = uint32_t(Get(b + 20, 4));
    p.reason = Clean(std::string(reinterpret_cast<const char*>(b + Header), b[6]).c_str());
    if (!Valid(p) || p.reason.size() != b[6]) return false;
    out = p; return true;
}
}  // namespace aimp::feature_recovery

namespace aimp {
// Runtime (feature_recovery.cpp), driven by Session.
void FeatureRecoveryReset();                                          // a new or ended admission
void FeatureRecoveryTick(uint64_t host, const uint64_t* admitted, unsigned count);   // while gameplay is admitted
bool FeatureRecoveryRunning(feature_recovery::Feature feature);       // its channel may tick
// During an admission: this feature does not keep the friend out. It is taken down as after a failure and comes up again by itself.
void FeatureRecoveryLeaveOut(feature_recovery::Feature feature, const char* why);
unsigned FeatureRecoveryLeftOut();
bool FeatureRecoveryTwinHolds(feature_recovery::Feature feature);     // twin only: admission_<feature>: it never gets ready
bool FeatureRecoveryReceive(uint64_t sender, const uint8_t* data, unsigned size, bool gameplay);
inline constexpr char kLeftByHand[] = "left_for_the_main_menu";       // the friend's word for "I want out" (net/friend_out.h)
bool FeatureRecoveryPeerLeft(uint32_t* agoMs = nullptr);             // the last friend said that; until the next one is in
void FeatureRecoveryPeerIsIn();
void FeatureRecoverySendStopping(uint64_t peer, const char* reason);  // before an Abort: why
const char* FeatureRecoveryPeerReason();                              // the partner's, "" when none
const char* FeatureRecoveryTwinCommand(const std::string& command);   // twin-feature-fail:<feature>|equipment|medical|npc_actor|session|load|copy_held
bool FeatureRecoveryTwinAttemptFault();                               // one "attempt" fault, taken by Session during an admission
bool FeatureRecoveryTwinSessionFault();                               // one "session" fault, taken by Session
std::string FeatureRecoveryJson();
}  // namespace aimp