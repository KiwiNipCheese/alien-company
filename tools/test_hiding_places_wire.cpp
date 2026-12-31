// Every hiding place of every session level, written and read again: the hiding packet and the hiding kill's, which carries one.
// For a while the packet took 8 ids. 60 of the 356 places have more, so none of their states ever went out, and no test said so: they
// used TECH_COMMS, whose longest has 8.
#include "../src/net/hiding_kill_wire.h"
#include "../src/game/level_registry.h"
#include "../src/game/player_hiding_match.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
using namespace aimp;
namespace hw = hiding_wire; namespace kw = hiding_kill_wire; namespace hm = player_hiding_match;

int main() {
    unsigned places = 0, paths = 0, beyond = 0, longest = 0, levels = 0; std::map<std::string, unsigned> old;
    for (const auto* m : level_registry::All()) {
        if (!m->session) continue;
        assert(active_level::Activate(*m)); ++levels;
        for (const auto& path : player_hiding_catalog::Paths()) {
            ++paths; if (path.count > longest) longest = path.count;
            const bool place = hm::OwnerOf(path, path.ids[path.count - 1]) != nullptr;          // the branch this owner is started for
            if (place) { ++places; if (path.count > hw::OldMaxPath) { ++beyond; ++old[m->directory]; } }
            hw::Packet p; p.load = {1, 2, 3, 4}; p.source = {5, 6}; p.target = {7, 8};
            p.state.revision = 2; p.state.sourceMs = 100; p.state.path = path; p.state.invisible = true; p.state.flags = 1u << 13;
            p.state.matrix[0] = p.state.matrix[5] = p.state.matrix[10] = 1; p.state.matrix[3] = 12;
            for (const auto phase : {PlayerHidingPhase::Enter, PlayerHidingPhase::Idle, PlayerHidingPhase::Exit}) {
                p.state.phase = phase; uint8_t b[hw::MaxBytes]; hw::Packet q; const auto n = hw::Encode(p, b, sizeof(b));
                assert(n == hw::Header + 4 * path.count && hw::Decode(b, n, q) && hw::Same(p, q) && player_hiding_catalog::Same(q.state.path, path));
            }
            // The same place inside the packet of a drag-out, with the longest attacker it takes.
            kw::Packet k; k.load = p.load; k.source = p.source; k.target = p.target; auto& e = k.event; e.revision = e.sequence = 1; e.sourceMs = 100;
            e.variant = hiding_kill::PulloutVariant; e.alienIncarnation = 1; e.hiding = p.state; e.hiding.phase = PlayerHidingPhase::Idle; e.hidingRevision = 2;
            e.alienPath.count = hiding_kill::MaxAttackerPath; for (unsigned i = 0; i < e.alienPath.count; ++i) e.alienPath.ids[i] = i + 1;
            uint8_t b[kw::MaxBytes]; kw::Packet q; const auto n = kw::Encode(k, b, sizeof(b));
            assert(n && kw::Decode(b, n, q) && kw::Same(k, q) && player_hiding_catalog::Same(q.event.hiding.path, path));
        }
        for (const auto& c : m->characters) assert(c.path.count <= hiding_kill::MaxAttackerPath);          // a Joe that drags somebody out fits, too
    }
    assert(levels == 19 && places == 356 && longest == 11 && longest <= hw::MaxPath && beyond == 60);
    assert(old.size() == 3 && old["BSP_TORRENS"] == 4 && old["TECH_RND"] == 38 && old["TECH_RND_HZDLAB"] == 18);
    std::printf("hiding places wire PASS: %u places (%u paths) of %u levels written and read, %u of them beyond the old 8 ids\n", places, paths, levels, beyond);
    return 0;
}
