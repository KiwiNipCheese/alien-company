#pragma once
#include <cstdint>
#include <cstring>

// Cutscene movies watched together ([net] movie_relay, game/movie_relay.h has the native side).
//
// MOV1: each machine's whole movie state, both ways, reliable: on every change, every RefreshMs while a movie is
// pending or playing, and at once to a partner that joins. A state, not an event, so a late or repeated message is
// harmless. The host's state is the decision, the client's is its request and its report:
//   start   the host's own script starts a movie (Phase Head: the chain's head fired; Playing: the MoviePlayer runs)
//           and the client starts its own chain at the same head. A client whose own script reaches the head keeps it
//           back and asks (Asked); the host fires its head for it. A host that has already played it answers Done:
//           the client then runs its own chain and cuts its movie at once, so its script catches up.
//   skip    either player's skip ends it for both. The host decides: a client's skip press is held back and sent as
//           a wish, so a machine never takes the skipped output alone.
//   end     both machines fire the same outputs once: end, or (skip) skipped and end, as retail does after a skip.
//           When one machine's movie is over (its playback ran ahead, or its file did not open) the other's is cut
//           after EndGraceMs without a skipped output, so nobody stays at a movie while the partner plays on.
// All times are real time (GetTickCount64): the session clock stands still while a movie plays (a movie halts the
// native world as a pause menu does), see Output::freeze and core/session_clock.h.
namespace aimp::movie_sync {

constexpr uint32_t Magic = 0x31564F4D;      // "MOV1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 40;
constexpr uint32_t RefreshMs = 500;
constexpr uint32_t SettleMs = 5000;         // keep refreshing this long after Done
constexpr uint32_t ApplyRetryMs = 1000;     // spacing of native start attempts
constexpr uint32_t MovieAfterMs = 10000;    // our chain has not reached its movie this long after its head (2 s fade, in game time): start the movie itself
constexpr uint32_t StartGiveUpMs = 30000;   // our own movie never started: report it over
constexpr uint32_t EndGraceMs = 1000;       // the partner's movie ended first: cut ours after this
constexpr uint32_t CutRetryMs = 1000;       // a cut that left the movie running is repeated
constexpr uint32_t AskTimeoutMs = 60000;    // an unanswered request (session_timeouts.h kNativeApplicationMs): run our own
constexpr uint32_t WishSilenceMs = 5000;    // a wish while the host says nothing for this long: skip alone, report it
constexpr uint32_t PeerFreshMs = 60000;     // a partner's Playing holds our clock this long after its last word
constexpr uint32_t LostPlayerMs = 5000;     // Playing but the native player is idle this long: over

enum class Phase : uint8_t { Idle = 0, Asked = 1, Head = 2, Playing = 3, Done = 4 };
enum class Outcome : uint8_t { None = 0, End = 1, Skipped = 2 };
inline const char* Name(Phase p) { static const char* n[] = {"idle", "asked", "head", "playing", "done"}; return uint8_t(p) < 5 ? n[uint8_t(p)] : "?"; }
inline const char* Name(Outcome o) { static const char* n[] = {"none", "end", "skipped"}; return uint8_t(o) < 3 ? n[uint8_t(o)] : "?"; }

struct Pair {
    uint32_t leaf = 0, parent = 0;
    bool operator==(const Pair& o) const { return leaf == o.leaf && parent == o.parent; }
    explicit operator bool() const { return leaf && parent; }
};

struct State {
    uint64_t stream = 0;       // the sender's stream (random per process, nonzero)
    uint32_t sequence = 0;     // 1, 2, ... per stream
    uint32_t run = 0;          // the host's run number (0: the client's own, not adopted yet)
    Pair movie;
    Phase phase = Phase::Idle;
    Outcome outcome = Outcome::None;   // host: the decision (set while still playing for a skip); client: what it fired
    bool wish = false;         // client: its player pressed skip
    uint32_t elapsedMs = 0;    // since the phase began (diagnostic)
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const State& s) {
    if (!s.stream || !s.sequence || uint8_t(s.phase) > 4 || uint8_t(s.outcome) > 2) return false;
    if (s.phase == Phase::Idle) return !s.run && !s.wish && s.outcome == Outcome::None;
    return bool(s.movie) && (s.phase != Phase::Done || s.outcome != Outcome::None);
}
inline unsigned Encode(const State& s, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(s)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = Version; out[5] = uint8_t(s.phase); out[6] = uint8_t(s.outcome); out[7] = s.wish ? 1 : 0;
    Put(out + 8, s.stream, 8); Put(out + 16, s.sequence, 4); Put(out + 20, s.run, 4);
    Put(out + 24, s.movie.leaf, 4); Put(out + 28, s.movie.parent, 4); Put(out + 32, s.elapsedMs, 4);
    return Bytes;
}
inline bool IsState(const uint8_t* in, unsigned size) { return in && size >= 5 && Get(in, 4) == Magic; }
inline bool Decode(const uint8_t* in, unsigned size, State& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != Version || in[5] > 4 || in[6] > 2 || in[7] > 1 || Get(in + 36, 4)) return false;
    State s; s.phase = Phase(in[5]); s.outcome = Outcome(in[6]); s.wish = in[7] != 0;
    s.stream = Get(in + 8, 8); s.sequence = uint32_t(Get(in + 16, 4)); s.run = uint32_t(Get(in + 20, 4));
    s.movie = {uint32_t(Get(in + 24, 4)), uint32_t(Get(in + 28, 4))}; s.elapsedMs = uint32_t(Get(in + 32, 4));
    if (!Valid(s)) return false;
    out = s; return true;
}

// What the native side does next. Head/Movie: trigger that entity (repeated until the policy sees it start). Skip:
// the native skip (skipped, then end). Cut: the native cancel without the skipped output (end). LateSkipped: our
// movie had ended by itself when the host's was skipped: fire the skipped output our script still lacks.
enum class Act : uint8_t { None = 0, Head = 1, Movie = 2, Skip = 3, Cut = 4, LateSkipped = 5 };
inline const char* Name(Act a) { static const char* n[] = {"none", "head", "movie", "skip", "cut", "late_skipped"}; return uint8_t(a) < 6 ? n[uint8_t(a)] : "?"; }

struct Input {
    uint64_t nowMs = 0;
    bool host = false;
    bool live = false;           // [net] movie_relay and an admitted partner in gameplay
    bool playerActive = false;   // the native movie player runs our movie
};
struct Output {
    Act act = Act::None; Pair movie;   // act's movie
    bool send = false;                 // send Current() now
    bool freeze = false;               // the session clock stands still
};
struct Counters {
    uint32_t runs = 0, asks = 0, duplicatesHeld = 0, skipsHeld = 0, catchUps = 0, ownRuns = 0, refusals = 0, cuts = 0, skips = 0, lateSkipped = 0,
             startGiveUps = 0, movieStarts = 0, lostPlayer = 0, received = 0, stale = 0, sent = 0;
};

class Policy {
public:
    // The local script triggers the head of `movie`. replayed: by our own Head act. Returns whether it may run.
    bool LocalHead(Pair movie, bool replayed, uint64_t now) {
        if (replayed && movie_ == movie && !(live_ && host_)) { Enter(Phase::Head, now); return true; }   // a host's answer to a request is a new run
        const bool active = movie_ == movie && (phase_ == Phase::Asked || phase_ == Phase::Head || phase_ == Phase::Playing);
        if (live_ && !host_) {
            if (active) { ++counters_.duplicatesHeld; return false; }
            Begin(movie, 0); Enter(Phase::Asked, now); ++counters_.asks;
            return false;
        }
        if (active && phase_ != Phase::Asked) return true;   // a second native trigger: the LogicOnce itself refuses it
        Begin(movie, live_ && host_ ? ++lastRun_ : 0); Enter(Phase::Head, now); ++counters_.runs;
        return true;
    }
    // The local MoviePlayer's own trigger ran (its chain, or our Movie act).
    // False: a second trigger of a movie we started past a slow chain; it may not run again.
    bool LocalMovie(Pair movie, uint64_t now) {
        if (movie_ == movie && (phase_ == Phase::Playing || (phase_ == Phase::Done && direct_))) { ++counters_.duplicatesHeld; return false; }
        if (!(movie_ == movie) || phase_ == Phase::Idle || phase_ == Phase::Done) { Begin(movie, live_ && host_ ? ++lastRun_ : 0); ++counters_.runs; }
        Enter(Phase::Playing, now); activeAt_ = now;
        return true;
    }
    // The local MoviePlayer fired its end (skipped: after a skipped output).
    void LocalEnd(Pair movie, bool skipped, uint64_t now) {
        if (!(movie_ == movie) || phase_ != Phase::Playing) return;
        fired_ = skipped ? Outcome::Skipped : Outcome::End;
        if (outcome_ == Outcome::None || !host_) outcome_ = fired_;   // a host's decision stands (LateSkipped below)
        Enter(Phase::Done, now);
    }
    // The local player pressed skip. True: let the native skip run now.
    bool LocalSkip(uint64_t now) {
        if (phase_ != Phase::Playing || !live_ || host_) { if (phase_ == Phase::Playing && outcome_ == Outcome::None) { outcome_ = Outcome::Skipped; changed_ = true; } return true; }
        if (!wish_) { wish_ = true; wishAt_ = now; changed_ = true; ++counters_.skipsHeld; }
        return false;
    }
    void Receive(const State& s, uint64_t now) {
        ++counters_.received;
        if (s.stream != peerStream_) { peerStream_ = s.stream; peerSequence_ = 0; peerHave_ = false; }
        if (peerSequence_ && int32_t(s.sequence - peerSequence_) <= 0) { ++counters_.stale; return; }
        if (!peerHave_ || peer_.phase != s.phase || peer_.run != s.run || !(peer_.movie == s.movie)) peerSince_ = now;
        peerSequence_ = s.sequence; peer_ = s; peerAt_ = now; peerHave_ = true;
    }

    // The host's start attempt for a request found its own head fired already: answer Done.
    void HeadRefused(Pair movie, uint64_t now) {
        ++counters_.refusals;
        if (host_) { Begin(movie, ++lastRun_); outcome_ = fired_ = Outcome::End; Enter(Phase::Done, now); }
        else headGone_ = true;                       // our own head fired earlier: only the movie itself is left
    }

    // headFired(movie): our own head has fired (1), has not or keeps no flag (0), cannot be read (-1).
    template<class HeadFired> Output Update(const Input& in, HeadFired headFired) {
        Output out; const uint64_t now = in.nowMs;
        host_ = in.host;
        if (in.live && !live_) { changed_ = phase_ != Phase::Idle; caughtUp_ = false; }
        if (!in.live && live_) { peerHave_ = false; }
        live_ = in.live;
        if (live_ && host_ && !run_ && phase_ != Phase::Idle) { run_ = ++lastRun_; changed_ = true; }   // began before the partner was here
        if (phase_ == Phase::Playing) {
            if (in.playerActive) activeAt_ = now;
            else if (now - activeAt_ >= LostPlayerMs) { ++counters_.lostPlayer; fired_ = Outcome::End; if (outcome_ == Outcome::None) outcome_ = Outcome::End; Enter(Phase::Done, now); }
        }
        const bool mine = peerHave_ && peer_.movie == movie_ && run_ && peer_.run == run_;
        if (live_ && !host_ && mine && phase_ == Phase::Done && peer_.outcome == Outcome::Skipped) outcome_ = Outcome::Skipped;
        // Ended by itself just as the skip was decided: the script still lacks the skipped output.
        if (phase_ == Phase::Done && outcome_ == Outcome::Skipped && fired_ == Outcome::End && !lateDone_) {
            lateDone_ = true; fired_ = Outcome::Skipped; changed_ = true; ++counters_.lateSkipped;
            out.act = Act::LateSkipped; actMovie_ = {};
        }
        if (live_ && host_) HostUpdate(out, mine, now, headFired);
        else if (live_) ClientUpdate(out, now, headFired);
        else Alone(out, now);
        out.movie = movie_;
        if (out.act == Act::Head && actMovie_) { out.movie = actMovie_; }
        const bool active = phase_ == Phase::Asked || phase_ == Phase::Head || phase_ == Phase::Playing;
        out.freeze = live_ && (phase_ == Phase::Playing || (peerHave_ && peer_.phase == Phase::Playing && now - peerAt_ < PeerFreshMs));
        if (live_ && phase_ != Phase::Idle &&
            (changed_ || ((active || now - since_ < SettleMs) && now - sentAt_ >= RefreshMs))) { out.send = true; changed_ = false; sentAt_ = now; ++counters_.sent; }
        return out;
    }

    State Current(uint64_t stream, uint64_t now) {
        State s; s.stream = stream; s.sequence = ++sequence_; s.run = run_; s.movie = movie_; s.phase = phase_; s.wish = wish_ && phase_ != Phase::Done;
        s.outcome = phase_ == Phase::Done && outcome_ == Outcome::None ? Outcome::End : outcome_; s.elapsedMs = uint32_t(now - since_);
        return s;
    }
    // A new world generation: nothing of the old level's movies is left.
    void Clear() { const auto c = counters_; const auto run = lastRun_, seq = sequence_; *this = {}; counters_ = c; lastRun_ = run; sequence_ = seq; }

    Phase GetPhase() const { return phase_; }
    Outcome GetOutcome() const { return outcome_; }
    Outcome Fired() const { return fired_; }
    Pair Movie() const { return movie_; }
    uint32_t Run() const { return run_; }
    bool Wish() const { return wish_; }
    bool CatchingUp() const { return catchUp_; }
    uint64_t Since() const { return since_; }
    bool PeerHave() const { return peerHave_; }
    const State& Peer() const { return peer_; }
    uint64_t PeerAt() const { return peerAt_; }
    const Counters& Stats() const { return counters_; }

private:
    void Begin(Pair movie, uint32_t run) {
        movie_ = movie; run_ = run; phase_ = Phase::Idle; outcome_ = fired_ = Outcome::None;
        wish_ = catchUp_ = headGone_ = lateDone_ = own_ = direct_ = false; attemptAt_ = cutAt_ = 0; changed_ = true;
    }
    void Enter(Phase p, uint64_t now) { if (phase_ != p) changed_ = true; phase_ = p; since_ = now; }
    bool Due(uint64_t& at, uint32_t every, uint64_t now) { if (at && now - at < every) return false; at = now; return true; }
    void Cut(Output& out, bool skipped, uint64_t now) {
        if (!Due(cutAt_, CutRetryMs, now)) return;
        out.act = skipped ? Act::Skip : Act::Cut; ++(skipped ? counters_.skips : counters_.cuts);
    }
    template<class HeadFired> void HostUpdate(Output& out, bool mine, uint64_t now, HeadFired headFired) {
        actMovie_ = {};
        // A request (or a client's movie that ran without one): our own head fires for it.
        const bool asks = peerHave_ && !peer_.run && (peer_.phase == Phase::Asked || peer_.phase == Phase::Head || peer_.phase == Phase::Playing);
        if (!asks) askAt_ = 0;
        else if (!(movie_ == peer_.movie) || phase_ == Phase::Idle) {
            if (phase_ == Phase::Head || phase_ == Phase::Playing) return;      // another movie first
            if (headFired(peer_.movie) > 0) { HeadRefused(peer_.movie, now); return; }
            if (!askAt_) { askAt_ = now; attemptAt_ = 0; }
            if (now - askAt_ >= StartGiveUpMs) { askAt_ = 0; HeadRefused(peer_.movie, now); return; }
            if (Due(attemptAt_, ApplyRetryMs, now)) { out.act = Act::Head; actMovie_ = peer_.movie; }
            return;
        }
        if (phase_ != Phase::Playing) return;
        if (outcome_ == Outcome::None && mine) {
            if (peer_.wish || (peer_.phase == Phase::Done && peer_.outcome == Outcome::Skipped)) { outcome_ = Outcome::Skipped; changed_ = true; }
            else if (peer_.phase == Phase::Done && now - peerSince_ >= EndGraceMs) { outcome_ = Outcome::End; changed_ = true; }
        }
        if (outcome_ != Outcome::None) Cut(out, outcome_ == Outcome::Skipped, now);
    }
    template<class HeadFired> void ClientUpdate(Output& out, uint64_t now, HeadFired headFired) {
        actMovie_ = {};
        const bool hostActive = peerHave_ && peer_.run && (peer_.phase == Phase::Head || peer_.phase == Phase::Playing);
        const bool hostDone = peerHave_ && peer_.run && peer_.phase == Phase::Done;
        const bool same = peerHave_ && peer_.movie == movie_;
        if (hostActive && peer_.run != run_) {
            // A new run of the host's. Our own chain already runs the same movie (no request was possible): adopt it.
            if (same && (phase_ == Phase::Head || phase_ == Phase::Playing)) { run_ = peer_.run; changed_ = true; }
            else { Begin(peer_.movie, peer_.run); startAt_ = now; ++counters_.runs; }
        } else if (hostDone && peer_.run != run_) {
            if (same && phase_ == Phase::Asked) { run_ = peer_.run; catchUp_ = true; startAt_ = now; phase_ = Phase::Idle; changed_ = true; ++counters_.catchUps; }
            else if (!caughtUp_ && (phase_ == Phase::Idle || phase_ == Phase::Done)) {
                // We joined with a script from before a movie the host has finished.
                const int fired = headFired(peer_.movie);
                if (fired < 0) return;       // our script is not readable yet
                if (!fired) { Begin(peer_.movie, peer_.run); catchUp_ = true; startAt_ = now; ++counters_.catchUps; }
            }
            caughtUp_ = true;
        }
        switch (phase_) {
        case Phase::Asked:
            if (now - since_ >= AskTimeoutMs) { own_ = true; startAt_ = now; phase_ = Phase::Idle; ++counters_.ownRuns; }
            break;
        case Phase::Idle:
            if (!run_ && !own_) break;
            Start(out, now);
            break;
        case Phase::Head:
            // Our chain stopped between its head and its movie (a part of it not loaded here).
            if (hostDone && peer_.run == run_ && now - since_ >= MovieAfterMs) { if (Due(attemptAt_, ApplyRetryMs, now)) StartMovie(out, now); }
            else if (hostActive && peer_.run == run_ && peer_.phase == Phase::Playing && now - peerSince_ >= MovieAfterMs && Due(attemptAt_, ApplyRetryMs, now)) StartMovie(out, now);
            else if ((catchUp_ || own_) && now - since_ >= MovieAfterMs && Due(attemptAt_, ApplyRetryMs, now)) StartMovie(out, now);
            break;
        case Phase::Playing: {
            const bool mine = peerHave_ && run_ && peer_.run == run_;
            if (catchUp_) { Cut(out, mine && peer_.outcome == Outcome::Skipped, now); break; }
            if (mine && peer_.outcome == Outcome::Skipped) { outcome_ = Outcome::Skipped; Cut(out, true, now); }
            else if (mine && peer_.phase == Phase::Done && now - peerSince_ >= EndGraceMs) Cut(out, false, now);
            else if (mine && peer_.outcome == Outcome::End && peer_.phase == Phase::Playing) Cut(out, false, now);
            else if (wish_ && now - (peerAt_ > wishAt_ ? peerAt_ : wishAt_) >= WishSilenceMs) Cut(out, true, now);
            break; }
        case Phase::Done: break;
        }
    }
    void Start(Output& out, uint64_t now) {
        if (now - startAt_ >= StartGiveUpMs) { ++counters_.startGiveUps; fired_ = outcome_ = Outcome::End; own_ = false; Enter(Phase::Done, now); return; }
        if (!Due(attemptAt_, ApplyRetryMs, now)) return;
        if (headGone_) StartMovie(out, now); else out.act = Act::Head;
    }
    void StartMovie(Output& out, uint64_t now) {
        if (now - startAt_ >= StartGiveUpMs) { ++counters_.startGiveUps; fired_ = outcome_ = Outcome::End; Enter(Phase::Done, now); return; }
        out.act = Act::Movie; direct_ = true; ++counters_.movieStarts;
    }
    // No partner: whatever this machine held back runs as retail.
    void Alone(Output& out, uint64_t now) {
        actMovie_ = {};
        if (phase_ == Phase::Asked) { own_ = true; startAt_ = now; attemptAt_ = 0; phase_ = Phase::Idle; ++counters_.ownRuns; }
        if (phase_ == Phase::Idle && (own_ || run_) && movie_) Start(out, now);
        if (phase_ == Phase::Playing && (wish_ || outcome_ == Outcome::Skipped || catchUp_)) Cut(out, wish_ || outcome_ == Outcome::Skipped, now);
    }

    bool host_ = false, live_ = false;
    Pair movie_, actMovie_;
    uint32_t run_ = 0, lastRun_ = 0, sequence_ = 0;
    Phase phase_ = Phase::Idle; Outcome outcome_ = Outcome::None, fired_ = Outcome::None;
    bool wish_ = false, catchUp_ = false, headGone_ = false, lateDone_ = false, own_ = false, direct_ = false, changed_ = false, caughtUp_ = false;
    uint64_t since_ = 0, attemptAt_ = 0, cutAt_ = 0, startAt_ = 0, askAt_ = 0, wishAt_ = 0, activeAt_ = 0, sentAt_ = 0;
    State peer_; bool peerHave_ = false; uint64_t peerStream_ = 0, peerAt_ = 0, peerSince_ = 0; uint32_t peerSequence_ = 0;
    Counters counters_;
};

}  // namespace aimp::movie_sync
