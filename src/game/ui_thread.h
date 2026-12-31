#pragma once
#include <atomic>
#include <cstdint>
#include <string>

// The loading screen's thread and the user interface it draws with (AI.exe+41F7CF: the game died while it loaded a level).
//
// Retail AI.exe dde66521..., RVAs. The thread 43AF50 runs a loop over one state, [134A4C8]: 0 rest (33 ms), 1 begin, 2 done, 3 draw the loading screen,
// 4 idle: clear away what the user interface ([134A78C]) has thrown out (41F750), then wait to be woken, which the main thread's frame does.
// Three places of the main thread destroy that interface when a level goes (10D3A3, 39F4D8, 3DA025: 40F900). Before each stands
//     404F50: state = 0        404F60: is the state 0? else sleep 10 ms and ask again
// The question is answered by its own write: nothing ever waits for the thread, which can still be inside 41F750 (or in the middle of a drawing) with the
// interface in its hands. In the record it stood in EnterCriticalSection on the interface's lock, which had been deleted meanwhile. Only the end
// of the game does it right (404F90, 404F80: it waits until the thread has gone, [1242074]).
// Here: 404F50 returns when the thread has left; so does 40F900 before it destroys anything. The thread cannot start anew meanwhile.
// The wait has an end (kLimitMs): should the thread itself wait for the main thread, the game goes on as retail does.
//
// Its start has a race too (AI.exe+409289: a game that hung before its first picture). 43B2D0 gives the thread's work to a waiting worker
// (4038D0) and only THEN marks it as running ([134A795] = 1). A worker that is quicker reads 0 at 43AF53 and leaves at once; the main thread sets state 1 (4091E0) and
// waits for a 3 that nobody writes. In the dump: order given, fetched and done (1 / 1 / 0 open), [1242074] = 1, the mark 1, the state 1. Here the mark comes first.
namespace aimp {
namespace ui_thread {
// `give` orders the work, `mark` says that the thread runs, `between` is what may pass in the middle.
template <class Give, class Mark, class Between> void Start(bool markFirst, Give give, Mark mark, Between between) {
    if (markFirst) { mark(); between(); give(); } else { give(); between(); mark(); }
}
constexpr uint32_t kLimitMs = 4000;
struct Result { uint32_t waitedMs = 0, rests = 0; bool inTime = true, overwritten = false; };
struct Gate {
    std::atomic<bool> inside{false}, stop{false};
    // The thread, at the top of its loop: the state it is to run now. `state` reads the engine's variable, `interface_` whether there is one.
    template <class State, class Interface> uint32_t Turn(State state, Interface interface_) {
        inside.store(true);
        if (stop.load()) { inside.store(false); return 0; }
        const uint32_t s = state();
        if (s == 0 || ((s == 3 || s == 4) && !interface_())) { inside.store(false); return 0; }
        return s;
    }
    // The thread, when it touches nothing of the interface any more until its next turn (before it waits to be woken).
    void Out() { inside.store(false); }
    // The main thread. `clear` writes state 0, `state` reads it (a drawing that ended meanwhile writes 2 over it), `ended`: the thread is no more.
    template <class Clear, class State, class Ended, class Now, class Rest>
    Result Stop(Clear clear, State state, Ended ended, Now now, Rest rest, uint32_t limit = kLimitMs) {
        Result r; const uint32_t from = now();
        stop.store(true);
        while (inside.load() && !ended()) {
            if (now() - from >= limit) { r.inTime = false; break; }
            rest(); ++r.rests;
        }
        r.waitedMs = now() - from; r.overwritten = state() != 0;
        clear(); stop.store(false);
        return r;
    }
};
}
void UiThreadInstall();
std::string UiThreadJson();              // status.json "uiThread"
}