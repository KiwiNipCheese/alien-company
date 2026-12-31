// Two races of the engine that end the game, beside retail's own order of steps: the loading screen's thread at a user interface that is destroyed
// (game/ui_thread.h, AI.exe+41F7CF) and an attack whose victim is gone (game/grab_partner.h, AI.exe+263A3E). Each fails without its repair.
#include "game/grab_partner.h"
#include "game/ui_thread.h"
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
namespace {
namespace ut = aimp::ui_thread;
namespace gp = aimp::grab_partner;
uint32_t Now() { return uint32_t(GetTickCount64()); }

// 43AF50 and its main thread. The interface is a number here: 0 = there is none; what the thread took at the start of its work must still stand at the end.
struct Engine {
    ut::Gate gate; std::atomic<uint32_t> state{4}, interface_{1}; std::atomic<bool> quit{false}, ended{false};
    std::atomic<unsigned> used{0}, turns{0}, passes{0}; bool repair; DWORD work;
    Engine(bool r, DWORD w) : repair(r), work(w) {}
    void Use(DWORD ms) { const auto mine = interface_.load(); if (!mine) { ++used; return; } if (ms) Sleep(ms); else std::this_thread::yield(); if (interface_.load() != mine) ++used; }
    void Loop() {
        while (!quit) {
            const uint32_t s = repair ? gate.Turn([&] { return state.load(); }, [&] { return interface_.load() != 0; }) : state.load();
            ++turns;
            if (s == 4) { Use(work); ++passes; if (repair) gate.Out(); Sleep(0); }          // 41F750, then it waits to be woken
            else if (s == 3) { Use(work); uint32_t drawing = 3; if (turns % 3 == 0) { if (repair) state = 2; else state.compare_exchange_strong(drawing, 2); } }
            else if (s == 2) state = 4;
            else if (s == 1) state = 3;
            else std::this_thread::yield();
        }
        ended = true;
    }
    ut::Result Rest() {                                                                   // 404F50
        state = 0; if (!repair) return {};
        return gate.Stop([&] { state = 0; }, [&] { return state.load(); }, [&] { return ended.load(); }, Now, [] { Sleep(1); });
    }
};
void InterfaceGoes() {
    for (const DWORD work : {0ul, 3ul}) for (const bool repair : {true, false}) {
        Engine e(repair, work); std::thread thread(&Engine::Loop, &e); unsigned waited = 0;
        const unsigned rounds = work ? 60 : 900;
        for (unsigned i = 0; i < rounds; ++i) {
            const auto r = e.Rest(); assert(r.inTime); waited += r.rests != 0;
            if (repair) assert(e.state == 0);                                              // `inside` may flicker: it looks at the state and rests
            e.interface_ = 0;                                                             // 40F900
            if (i % 7 == 0) std::this_thread::yield();
            e.interface_ = i + 2; e.state = i & 1 ? 4u : 1u;                              // 404FF0 or 4091E0
            const auto from = e.passes.load(); for (int k = 0; k < 2000 && e.passes == from; ++k) { if (work) Sleep(0); else std::this_thread::yield(); }
        }
        e.quit = true; thread.join();
        std::printf("interface: work %lu ms, repair %d: %u rounds, waited in %u, used one that was gone %u times\n", work, int(repair), rounds, waited, e.used.load());
        if (repair) assert(!e.used); else if (work) assert(e.used);
        if (repair && work) assert(waited);
    }
}
// The thread never leaves: the main thread goes on after the limit, and the next stop works again. A thread that has ended holds nobody up.
void NeverForEver() {
    ut::Gate g; uint32_t state = 4, clock = 0; bool gone = false;
    const auto stop = [&] { return g.Stop([&] { state = 0; }, [&] { return state; }, [&] { return gone; }, [&] { return clock; }, [&] { clock += 10; }); };
    assert(g.Turn([&] { return state; }, [] { return true; }) == 4 && g.inside);
    auto r = stop(); assert(!r.inTime && r.waitedMs == ut::kLimitMs && r.overwritten && state == 0 && !g.stop);
    gone = true; r = stop(); assert(r.inTime && !r.waitedMs && !r.overwritten);
    gone = false; g.Out(); r = stop(); assert(r.inTime && !r.rests);
    // While it is held the thread rests; without an interface it neither draws nor clears; a beginning (1) is the game's own business.
    g.stop = true; state = 3; assert(g.Turn([&] { return state; }, [] { return true; }) == 0 && !g.inside); g.stop = false;
    for (const uint32_t s : {3u, 4u}) { state = s; assert(g.Turn([&] { return state; }, [] { return false; }) == 0 && !g.inside); }
    state = 1; assert(g.Turn([&] { return state; }, [] { return false; }) == 1);
}
// A Joe's grab from its begin to its destructor, in retail's order of steps. false: it read or wrote through 0.
enum class Fate { Stays, GoneAtBegin, MayNot, GoneLater, BodyReused };
bool Grab(bool repair, Fate fate, uint32_t vt, unsigned& turns) {
    gp::Action a{vt, 0, 0, 0x27}; gp::Body copy{gp::kCharacterVt, 10};
    a.flags &= 0xF9;                                                                       // 25FB88
    if (fate != Fate::GoneAtBegin) { a.victim = 0x2000; a.victimId = copy.id; }              // 25FB9D, 25FBAF
    const bool begun = fate != Fate::GoneAtBegin && fate != Fate::MayNot; if (fate == Fate::MayNot) a.flags |= gp::kRefused;      // 25FC72
    const bool ours = repair && gp::RefuseBegin(begun, a); assert(ours == (repair && fate == Fate::GoneAtBegin));
    if (vt != gp::kGrabVt) return true;                                                      // they look their victim up on every turn
    for (turns = 0; turns < 50;) {
        if (turns == 5 && fate == Fate::GoneLater) copy = {0, 0};
        if (turns == 5 && fate == Fate::BodyReused) copy.id = 11;
        ++turns;                                                                              // the turn that follows the begin comes even if it was refused
        const auto there = a.victim ? copy : gp::Body{};
        if (repair && !gp::Has(a, there)) a.flags |= gp::kOver;
        else {
            if (!a.victim) return false;                                                      // 263A3E
            if (copy.id != a.victimId) a.victim = 0;                                          // 24ED4C
        }
        if (a.flags & 4) break;                                                               // the manager 272940 puts the next one in its place
    }
    if (repair && !gp::Has(a, a.victim ? copy : gp::Body{})) a.victim = 0x1000;               // the Joe itself
    return a.victim != 0;                                                                     // 25E30E
}
void NobodyToGrab() {
    unsigned turns = 0;
    for (const auto fate : {Fate::Stays, Fate::GoneAtBegin, Fate::MayNot, Fate::GoneLater, Fate::BodyReused}) for (const uint32_t vt : {gp::kGrabVt, gp::kHitVt, gp::kCounterVt}) {
        assert(Grab(true, fate, vt, turns));
        if (vt == gp::kGrabVt) assert(turns == (fate == Fate::Stays ? 50u : fate == Fate::GoneAtBegin || fate == Fate::MayNot ? 1u : 6u));
    }
    assert(Grab(false, Fate::Stays, gp::kGrabVt, turns) && Grab(false, Fate::MayNot, gp::kGrabVt, turns));
    for (const auto fate : {Fate::GoneAtBegin, Fate::GoneLater, Fate::BodyReused}) assert(!Grab(false, fate, gp::kGrabVt, turns));   // the crash
    gp::Action alien{0xEAE5D0, 0, 0, 0x20}; assert(!gp::RefuseBegin(false, alien) && alien.flags == 0x20);
}
// 43B2D0 / 43AF53: the thread leaves at once if it is not yet marked as running.
bool ThreadStays(bool markFirst) {
    std::atomic<bool> marked{false}, left{false}; std::thread worker;
    ut::Start(markFirst, [&] { worker = std::thread([&] { if (!marked.load()) left = true; }); }, [&] { marked = true; }, [&] { std::this_thread::sleep_for(std::chrono::milliseconds(60)); });
    worker.join(); return !left;
}
}
int main() { assert(ThreadStays(true) && !ThreadStays(false)); InterfaceGoes(); NeverForEver(); NobodyToGrab(); std::puts("engine guards: ok"); }