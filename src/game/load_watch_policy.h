#pragma once
#include <cstdint>

// A level is there, its characters have been asked for, and no body comes (once in some 5900 first loads: nothing in the log said what
// was missing). Pure (tools/test_load_watch.cpp); load_watch.cpp reads the engine.
//
// The engine makes a body in two steps. Every frame its poller (3A76E0) looks at each request's record: model set and animation set named, both loaded, the shared
// animations there, its script object ready; then it takes the record's flag back and sends an acknowledgement. When there are as many of those as players (3D3A80:
// exactly as many), the body is made. A record that has no body says at which of these it stands.
namespace aimp::load_watch {
enum class Waits : uint8_t { NothingNamed, Model, Animations, SharedAnimations, ScriptObject, Acknowledgement, TooManyAcknowledgements, Body, Unread };
inline const char* Name(Waits w) {
    switch (w) {
    case Waits::NothingNamed: return "no model or animation set named yet"; case Waits::Model: return "its model set to load"; case Waits::Animations: return "its animation set to load";
    case Waits::SharedAnimations: return "the shared animations to load"; case Waits::ScriptObject: return "its script object"; case Waits::Acknowledgement: return "the acknowledgement";
    case Waits::TooManyAcknowledgements: return "nothing any more: more acknowledgements than players"; case Waits::Body: return "its body to be made"; default: return "(not readable)"; } }
struct Record {
    bool flag = false, named = false, model = false, animations = false, shared = false;    // flag: the record's own +14, taken back when all of it is there
    uint32_t acknowledged = 0, players = 0; };
inline Waits Reason(const Record& r) {
    if (r.flag) return !r.named ? Waits::NothingNamed : !r.model ? Waits::Model : !r.animations ? Waits::Animations : !r.shared ? Waits::SharedAnimations : Waits::ScriptObject;
    return r.acknowledged < r.players ? Waits::Acknowledgement : r.acknowledged > r.players ? Waits::TooManyAcknowledgements : Waits::Body; }

// When it speaks: characters asked for and not one body in this level, for 30, 60 and 100 s (the longest that ended by itself took 22.5 s; the mod gives up at 120 s).
// Once a level has its first body this is over: a single character that takes its time is ordinary.
struct Watch {
    static constexpr uint64_t kAt[3] = {30000, 60000, 100000};
    uint32_t generation = 0; uint64_t since = 0; unsigned told = 0; bool over = false;
    // True: say it now.
    bool Step(uint32_t world, unsigned requests, unsigned bodies, uint64_t now) {
        if (world != generation) { generation = world; since = 0; told = 0; over = false; }
        if (over) return false;
        if (bodies) { over = true; since = 0; return false; }
        if (!requests) { since = 0; return false; }
        if (!since) { since = now ? now : 1; told = 0; }
        if (told >= 3 || now < since + kAt[told]) return false;
        while (told < 3 && now >= since + kAt[told]) ++told;
        return true; }
    uint64_t Ms(uint64_t now) const { return since && now > since ? now - since : 0; }
};
}  // namespace aimp::load_watch
