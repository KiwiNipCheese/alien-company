// The active level's generated parity data (level_scripts.h).
#include "game/level_scripts.h"
#include "game/active_level.h"
#include "core/config.h"
#include <atomic>

namespace aimp::level_scripts {
namespace {
constexpr trigger_catalog::Table kNoTriggers{"", "", nullptr, 0};
constexpr story_gate_catalog::Table kNoGates{"", "", nullptr, 0};
constexpr lift_catalog::Table kNoLifts{"", "", nullptr, 0};
constexpr scene_catalog::Table kNoScenes{"", "", nullptr, 0};
constexpr beat_catalog::Table kNoBeats{"", "", nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0};
constexpr movie_catalog::Table kNoMovies{"", "", nullptr, 0};
constexpr way_catalog::Table kNoWays{"", "", nullptr, 0};
// One selection per active manifest (activations are rare; views are never freed, active_level.h).
struct Selection { const level_manifest::Manifest* manifest = nullptr; const trigger_catalog::Table* triggers = &kNoTriggers;
                   const story_gate_catalog::Table* gates = &kNoGates; const lift_catalog::Table* lifts = &kNoLifts;
                   const scene_catalog::Table* scenes = &kNoScenes; const beat_catalog::Table* beats = &kNoBeats; const movie_catalog::Table* movies = &kNoMovies; const way_catalog::Table* ways = &kNoWays; bool active = false; };
std::atomic<const Selection*> current{nullptr};
const Selection& Current() {
    const auto& m = active_level::Manifest();
    const auto* s = current.load(std::memory_order_acquire);
    if (s && s->manifest == &m) return *s;
    const bool parity = Config::Get().levelParity;
    auto* next = new Selection;   // a few per process (one per activated level); never freed, like the views
    next->manifest = &m;
    next->active = Applies(m, parity);
    if (const auto* t = Select(m, trigger_catalog::Tables, trigger_catalog::TableCount, parity)) next->triggers = t;
    if (const auto* t = Select(m, story_gate_catalog::Tables, story_gate_catalog::TableCount, parity)) next->gates = t;
    if (const auto* t = Select(m, lift_catalog::Tables, lift_catalog::TableCount, parity)) next->lifts = t;
    if (const auto* t = Select(m, scene_catalog::Tables, scene_catalog::TableCount, parity)) next->scenes = t;
    if (const auto* t = Select(m, beat_catalog::Tables, beat_catalog::TableCount, parity)) next->beats = t;
    if (const auto* t = Select(m, movie_catalog::Tables, movie_catalog::TableCount, parity)) next->movies = t;
    if (const auto* t = Select(m, way_catalog::Tables, way_catalog::TableCount, parity)) next->ways = t;
    current.store(next, std::memory_order_release);
    return *next;
}
}  // namespace

const trigger_catalog::Table& Triggers() { return *Current().triggers; }
const story_gate_catalog::Table& Gates() { return *Current().gates; }
const lift_catalog::Table& Lifts() { return *Current().lifts; }
const scene_catalog::Table& Scenes() { return *Current().scenes; }
const beat_catalog::Table& Beats() { return *Current().beats; }
const movie_catalog::Table& Movies() { return *Current().movies; }
const way_catalog::Table& Ways() { return *Current().ways; }
bool Active() { return Current().active; }
}  // namespace aimp::level_scripts
