#pragma once
#include <cstdint>
#include <cstring>
#include "net/session_timeouts.h"

// Co-op pause: the retail pause menu, the Steam overlay and a fullscreen focus loss
// while connected ([net] pause_sync, game/pause_native.h, net/pause_channel.h).
//
// Retail (AI.exe dde66521..., RVAs): the Steam GameOverlayActivated handler 6542B0
// posts event (active ? 1: 2) to the application event queue 1358298 (58FB90:
// append under its lock, dispatch at once). Listener 3867B0 turns event 1 into
// 3821C0 on the pause controller [12F194C]; listener 386810 does the same for
// events 3 and 4 (4 = the WndProc's fullscreen focus loss, 612924). 3821C0 finds
// the UI screen "pause_menu" (410420 on [134A78C]) and opens it (405FA0: screen
// +0C active, +30 = 1); the menu's resume (406F50 -> 405FE0) closes it (+30 = 0)
// and flags the controller to resume (374860: +0D |= 2). While the controller's
// applied mask (+4 & 179FF) is set, the world update stops: every character update
// halts while rendering, Present and so the mod's Session::Tick continue.
//
// v1 policy, mirrored pause: either player's pause pauses both games.
//   * The side whose player opened the menu (the OWNER) sends PSE1 paused=1, and
//     refreshes it every RefreshMs while the menu stays open; paused=0 when it closes.
//   * The other side opens its own native pause menu through the same event the
//     overlay posts (a MIRRORED menu); if its player dismisses it while the owner
//     is still paused, it is opened again after ReopenMs ("partner paused").
//     When the owner resumes, the mirrored menu is closed through the menu's own
//     resume (405FE0). Both players paused at once: each stays paused until both
//     resumed.
//   * While either game is paused (a local menu, or a fresh peer notice), the mod's
//     session clock is frozen on BOTH sides: every freshness, receipt, lease and
//     native-application deadline (session_timeouts.h users; the mod's GetTickCount
//     import, core/session_clock.h) excludes the paused span, so a pause of any
//     length neither ends nor corrupts the session. Host authority is unchanged: the
//     host still owns every NPC and decision; a pause only halts both worlds.
//   * A peer that stops refreshing its notice for PeerLapseMs (real time; the
//     session's peer-silence bound) no longer holds anything here: the mirrored menu
//     closes, the clock thaws and the ordinary silence bounds judge the peer.
// Windowed alt-tab does not pause retail (event 4 is posted only for fullscreen):
// nothing to mirror, the game only zeroes its input without focus.
namespace aimp::pause_sync {

// --- PSE1 wire ---------------------------------------------------------------
constexpr uint32_t Magic = 0x31455350;      // "PSE1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 24;
constexpr uint32_t RefreshMs = 1000;        // an owner pause is re-announced this often (real time)
constexpr uint32_t PeerLapseMs = session_timeouts::kPeerSilenceMs;
constexpr uint32_t OpenConfirmMs = 2000;    // an open we requested must show the menu within this
constexpr uint32_t ReopenMs = 2000;         // spacing of mirrored opens (a dismissed partner pause, a refused open)
constexpr uint32_t CloseConfirmMs = 2000;   // a close we requested must hide the menu within this

enum class Reason : uint8_t { None = 0, Menu = 1, Script = 2, Count = 3 };

struct Notice {
    uint64_t stream = 0;      // the sender's notice stream (random per process, nonzero)
    uint32_t sequence = 0;    // 1, 2, ... per stream
    bool paused = false;
    Reason reason = Reason::None;
    uint32_t heldMs = 0;      // how long the sender's owner pause has lasted (real time; diagnostics)
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const Notice& n) { return n.stream && n.sequence && uint8_t(n.reason) < uint8_t(Reason::Count) && (n.paused || n.reason == Reason::None); }
inline unsigned Encode(const Notice& n, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(n)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = Version; out[5] = n.paused ? 1 : 0; out[6] = uint8_t(n.reason);
    Put(out + 8, n.stream, 8); Put(out + 16, n.sequence, 4); Put(out + 20, n.heldMs, 4);
    return Bytes;
}
// True for a PSE1 datagram of any version (the caller counts what it cannot use).
inline bool IsNotice(const uint8_t* in, unsigned size) { return in && size >= 5 && Get(in, 4) == Magic; }
inline bool Decode(const uint8_t* in, unsigned size, Notice& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != Version || in[5] > 1 || in[7]) return false;
    Notice n; n.paused = in[5] != 0; n.reason = Reason(in[6]);
    n.stream = Get(in + 8, 8); n.sequence = uint32_t(Get(in + 16, 4)); n.heldMs = uint32_t(Get(in + 20, 4));
    if (!Valid(n)) return false;
    out = n; return true;
}

// One sender stream at a time (a relaunched peer starts a new one); an older or
// repeated sequence of the current stream is ignored.
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; bool started = false;
    bool Admit(const Notice& n) {
        if (!started || n.stream != stream) { stream = n.stream; high = n.sequence; started = true; return true; }
        if (int32_t(n.sequence - high) <= 0) return false;
        high = n.sequence; return true;
    }
    void Reset() { *this = {}; }
};

// --- the session clock ---------------------------------------------------------
// The mod's GetTickCount (base, wrapping 32-bit ms) minus every span frozen while a
// game was paused. Continuous at both edges: Map(base) at the freeze equals the
// value before it, and stays there until the thaw; after the thaw it advances with
// base again. Freshness windows judged on this clock never count a pause.
struct Clock {
    uint32_t offset = 0;      // total frozen ms (mod 2^32)
    uint32_t frozenAt = 0;    // base at the current freeze
    bool frozen = false;
    uint32_t Map(uint32_t base) const { return (frozen ? frozenAt : base) - offset; }
    void Freeze(uint32_t base) { if (!frozen) { frozen = true; frozenAt = base; } }
    // Returns the span just thawed.
    uint32_t Thaw(uint32_t base) { if (!frozen) return 0; const uint32_t span = base - frozenAt; offset += span; frozen = false; return span; }
    uint32_t FrozenFor(uint32_t base) const { return frozen ? base - frozenAt : 0; }
};

// --- the pause policy (pure; real-time ms) -------------------------------------
enum class Action : uint8_t { None = 0, Open = 1, Close = 2 };
inline const char* ActionName(Action a) { return a == Action::Open ? "open" : a == Action::Close ? "close" : "none"; }

struct Input {
    uint64_t nowMs = 0;       // real monotonic ms (GetTickCount64), never the session clock
    bool enabled = false;     // [net] pause_sync
    bool connected = false;   // an admitted load cycle with the peer
    bool menuOpen = false;    // this game's pause menu is up (pause_native.h)
};
struct Output {
    bool advertise = false;   // our owner pause: what PSE1 says
    bool freeze = false;      // the session clock stands still
    bool send = false;        // send a notice now
    Action action = Action::None;   // a native menu operation to queue
};
struct Counters {
    uint32_t ownerPauses = 0, mirrorOpens = 0, mirrorCloses = 0, mirrorRefused = 0, dismissed = 0, reasserts = 0;
    uint32_t scriptOpens = 0, scriptCloses = 0, closeRefused = 0, lapses = 0, received = 0, stale = 0, sent = 0;
};

class Policy {
public:
    // The harness's twin-pause:1|0: an owner pause / resume of this game's menu, as its player would.
    void ScriptOpen() { scriptOpen_ = true; scriptClose_ = false; }
    void ScriptClose() { scriptClose_ = true; scriptOpen_ = false; }

    // A PSE1 notice from the admitted peer (decoded). False when it was stale.
    bool Receive(const Notice& n, uint64_t nowMs) {
        if (!receiver_.Admit(n)) { ++counters_.stale; return false; }
        ++counters_.received;
        peerPaused_ = n.paused; peerHeardAt_ = nowMs; peerReason_ = n.reason; peerHeldMs_ = n.heldMs;
        return true;
    }

    Output Update(const Input& in) {
        Output out;
        const bool live = in.enabled && in.connected;
        if (!live) { if (peerPaused_ || receiver_.started) ResetPeer(); }
        // The peer's pause holds while its notices are fresh (real time).
        if (peerPaused_ && in.nowMs - peerHeardAt_ >= PeerLapseMs) { ++counters_.lapses; peerPaused_ = false; }
        const bool peerHolds = live && peerPaused_;
        // Edges of our own menu: who opened it.
        if (in.menuOpen && !menuOpen_) {
            const bool ours = openAt_ && in.nowMs - openAt_ <= OpenConfirmMs;
            if (ours && !openForOwner_) { mirrored_ = true; owner_ = false; ++counters_.mirrorOpens; }
            else { owner_ = true; mirrored_ = false; ownerScript_ = ours; ++counters_.ownerPauses; ownerSince_ = in.nowMs; }
            openAt_ = 0; openForOwner_ = false;
        } else if (!in.menuOpen && menuOpen_) {
            const bool ours = closeAt_ && in.nowMs - closeAt_ <= CloseConfirmMs;
            if (mirrored_ && !ours && peerHolds) { ++counters_.dismissed; dismissedPending_ = true; }
            if (mirrored_ && ours) ++counters_.mirrorCloses;
            owner_ = mirrored_ = false; closeAt_ = 0;
        }
        menuOpen_ = in.menuOpen;
        if (openAt_ && in.nowMs - openAt_ > OpenConfirmMs) { openAt_ = 0; if (!openForOwner_) ++counters_.mirrorRefused; openForOwner_ = false; }
        if (closeAt_ && in.nowMs - closeAt_ > CloseConfirmMs) { closeAt_ = 0; ++counters_.closeRefused; }

        // One native operation at a time.
        if (!openAt_ && !closeAt_) {
            if (scriptClose_) {
                scriptClose_ = false;
                if (menuOpen_) { out.action = Action::Close; closeAt_ = in.nowMs; ++counters_.scriptCloses; }
            } else if (scriptOpen_) {
                scriptOpen_ = false;
                if (!menuOpen_) { out.action = Action::Open; openAt_ = lastOpenAt_ = in.nowMs; openForOwner_ = true; ++counters_.scriptOpens; }
                // Already paused for the partner: the menu becomes this player's own pause too.
                else if (mirrored_) { mirrored_ = false; owner_ = true; ownerScript_ = true; ++counters_.ownerPauses; ownerSince_ = in.nowMs; }
            } else if (peerHolds && !menuOpen_ && (!lastOpenAt_ || in.nowMs - lastOpenAt_ >= ReopenMs)) {
                if (dismissedPending_) { ++counters_.reasserts; dismissedPending_ = false; }
                out.action = Action::Open; openAt_ = lastOpenAt_ = in.nowMs; openForOwner_ = false;
            } else if (mirrored_ && menuOpen_ && !peerHolds) {
                out.action = Action::Close; closeAt_ = in.nowMs;
            }
        }
        if (!peerHolds) dismissedPending_ = false;

        const bool advertise = live && owner_ && menuOpen_;
        out.advertise = advertise;
        out.freeze = live && (menuOpen_ || peerHolds);
        // Announce every change at once, an owner pause every RefreshMs, and our state
        // once on (re)connection so a peer that joined mid-pause learns it.
        if (live && (advertise != advertised_ || !announced_ || (advertise && in.nowMs - sentAt_ >= RefreshMs))) {
            out.send = true; sentAt_ = in.nowMs; announced_ = true; ++counters_.sent;
        }
        if (!live) announced_ = false;
        advertised_ = advertise;
        return out;
    }

    // What the next notice says (after Update returned send).
    Notice Next(uint64_t stream, uint64_t nowMs) {
        Notice n; n.stream = stream; n.sequence = ++sequence_; n.paused = advertised_;
        n.reason = advertised_ ? (ownerScript_ ? Reason::Script : Reason::Menu) : Reason::None;
        n.heldMs = advertised_ ? uint32_t(nowMs - ownerSince_) : 0;
        return n;
    }

    bool Owner() const { return owner_ && menuOpen_; }
    bool Mirrored() const { return mirrored_ && menuOpen_; }
    bool PeerPaused() const { return peerPaused_; }
    uint64_t PeerHeardAt() const { return peerHeardAt_; }
    Reason PeerReason() const { return peerReason_; }
    uint32_t PeerHeldMs() const { return peerHeldMs_; }
    uint64_t PeerStream() const { return receiver_.stream; }
    uint32_t Sequence() const { return sequence_; }
    bool OpenPending() const { return openAt_ != 0; }
    bool ClosePending() const { return closeAt_ != 0; }
    const Counters& Stats() const { return counters_; }

private:
    void ResetPeer() { peerPaused_ = false; peerHeardAt_ = 0; peerReason_ = Reason::None; peerHeldMs_ = 0; receiver_.Reset(); }

    Receiver receiver_;
    bool peerPaused_ = false; uint64_t peerHeardAt_ = 0; Reason peerReason_ = Reason::None; uint32_t peerHeldMs_ = 0;
    bool menuOpen_ = false, owner_ = false, mirrored_ = false, dismissedPending_ = false, ownerScript_ = false;
    bool scriptOpen_ = false, scriptClose_ = false, openForOwner_ = false;
    uint64_t openAt_ = 0, closeAt_ = 0, lastOpenAt_ = 0, ownerSince_ = 0, sentAt_ = 0;
    bool advertised_ = false, announced_ = false;
    uint32_t sequence_ = 0;
    Counters counters_;
};

} // namespace aimp::pause_sync
