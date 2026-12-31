#include "game/game_state.h"
#include <cstdio>
int main() {
    auto& state = aimp::GameState::Get();
    aimp::PlayerPose pose;
    state.UpsertSynthetic(2, "dummy", pose, 0);
    state.UpsertSynthetic(1, "ghost", pose, 0);
    state.UpsertRemote(99, "real", pose, 0);
    state.RemoveSynthetic(2);
    auto remotes = state.Remotes();
    if (remotes.size() != 2) return 1;
    for (const auto& r : remotes) if (r.id == 2) return 2;
    state.RemoveSynthetic(99);
    if (state.Remotes().size() != 2) return 3;
    state.RemoveSynthetic(2); // Idempotent off state.
    if (state.Remotes().size() != 2) return 4;
    state.RemoveSynthetic(1);
    if (state.Remotes().size() != 1) return 5;
    state.UpsertSynthetic(2, "dummy", pose, 0);
    state.UpsertSynthetic(0x9000, "npc", pose, 0);
    state.UpsertSynthetic(0x900F, "npc last slot", pose, 0);
    state.UpsertRemote(0x9001, "real in reserved range", pose, 0);
    int markers = 0;
    for (const auto& r : state.Remotes()) if (r.IsNpcMarker()) ++markers;
    if (markers != 2) return 6;
    state.RemoveNpcMarkers();
    if (state.Remotes().size() != 3) return 7;
    for (const auto& r : state.Remotes()) if (r.IsNpcMarker()) return 8;
    state.RemoveNpcMarkers();
    if (state.Remotes().size() != 3) return 9;
    puts("PASS: dummy/ghost/markers removed independently; real peers preserved; repeated removal safe");
}
