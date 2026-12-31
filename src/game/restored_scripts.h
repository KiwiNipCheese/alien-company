#pragma once
#include <atomic>
#include <cstdint>

// A level tells its scripts that a save was restored: CheckpointRestoredNotify.restored, fired by 1A3400 at the end of the native
// load (its interface's on_finished_restore, +274). Behind it retail sets a scene up again that a save cuts in half: the
// self-destruct console's lid and rods are rewound (ENG_TOWPLATFORM), Kuhlman's door and its boxes are put back (mission 9), a
// latch of mission 7 opens a barrier. A friend who joins loads an image of a world that goes on: the host never ran any of it, and
// what the friend's scripts set back stays wrong for it alone. beat_catalog.h Restored lists those outputs (beats.py restored);
// they are dropped while a client loads its host's image. What only puts a look back (cut panels, eggs) is not in the list.
namespace aimp::restored_scripts {
inline std::atomic<bool> joining{false};                 // load_channel.cpp: this client loads the image of its host's running world
template<class Row> bool Drops(const Row* rows, unsigned count, bool join, uint32_t leaf, uint32_t parent, uint32_t key) {
    for (unsigned i = 0; join && i < count; ++i) if (rows[i].leaf == leaf && rows[i].parent == parent && rows[i].key == key) return true;
    return false;
}
}  // namespace aimp::restored_scripts
