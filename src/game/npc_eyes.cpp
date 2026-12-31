#include "game/npc_eyes.h"
#include "game/npc_eyes_policy.h"
#include "game/npc_position_native.h"
#include "core/config.h"
#include "core/log.h"
#include "game/beat_relay.h"
#include "game/npc_tension.h"
#include <Windows.h>
#include <cstring>

namespace aimp {
namespace {
constexpr unsigned kRows = 32;
struct Row {uintptr_t body = 0; uint32_t id = 0, generation = 0, leaf = 0, parent = 0, gate = 0; bool here = false; npc_eyes::Eyes eyes;};
Row rows[kRows];
SRWLOCK lock = SRWLOCK_INIT;
bool client = false;
uint32_t turned = 0, refused = 0; const char* lastRefusal = "none";
struct Lock {Lock() {AcquireSRWLockExclusive(&lock);} ~Lock() {ReleaseSRWLockExclusive(&lock);}};
uint32_t Word(uintptr_t at) {
    uint32_t v = 0; if (!at) return 0;
    __try {v = *reinterpret_cast<const uint32_t*>(at);} __except (EXCEPTION_EXECUTE_HANDLER) {v = 0;}
    return v;
}
}

void NpcEyesObserveRoster(const NpcPositionActor* actors, unsigned count, bool host) {
    Lock l; client = !host && actors && count;
    for (auto& r : rows) r.here = false;
    if (!client) {for (auto& r : rows) r = {}; return;}
    for (unsigned i = 0; i < count; ++i) {
        const auto& a = actors[i]; if (!a.body || (a.kind != 2 && a.kind != 7)) continue;
        Row* at = nullptr;
        for (auto& r : rows) if (r.body == a.body && r.id == a.id && r.generation == a.generation) at = &r;
        if (!at) for (auto& r : rows) if (!r.body) {at = &r; at->body = a.body; at->id = a.id; at->generation = a.generation; at->leaf = a.leaf; at->parent = a.parent;
            // The pair the engine gave the Character proves that the path is read the right way round.
            at->gate = door_binding::ParentHash(a.path) == a.parent ? npc_eyes::GateParent(a.path) : 0; break;}
        if (at) at->here = true;
    }
    for (auto& r : rows) if (!r.here) r = {};
}

void NpcEyesPhase(uintptr_t base, void* manager) {
    if (!base || !manager || !Config::Get().ownershipNpcEyes) return;
    const auto now = GetTickCount();
    for (unsigned i = 0; i < kRows; ++i) {
        Row r; {Lock l; if (!client) return; r = rows[i];}
        if (!r.body || !r.gate) continue;
        // The body is still that Character (vtable, id, script pair).
        if (Word(r.body) != base + 0xEF5D80 || Word(r.body + 0x50) != r.id || Word(r.body + 0x54) != r.leaf || Word(r.body + 0x58) != r.parent) continue;
        const auto alert = Word(r.body + 0x34CC); const auto level = alert ? Word(alert + 8) : 0xFFu;
        const bool alive = (Word(r.body + 0x33C) & 0xffff) != 0;
        const bool due = r.eyes.Due(NpcTensionHostAlert(r.leaf, r.parent), level < 0xFF ? uint8_t(level) : npc_eyes::kUnknown, alive, now);
        const char* refusal = due ? BeatRelayCallPin(manager, npc_eyes::kGate, r.gate, npc_eyes::kTrigger) : nullptr;
        if (due) {
            r.eyes.Turned(!refusal);
            if (!refusal || r.eyes.tries == 1 || r.eyes.tries == npc_eyes::Eyes::kTries)
                AIMP_INFO("npc eyes: %08X:%08X id=%u is aggressive on the host: its eyes %s%s", r.leaf, r.parent, r.id, refusal ? "could not be turned red: " : "turn red here", refusal ? refusal : "");
        }
        Lock l; if (rows[i].body != r.body || rows[i].id != r.id || rows[i].generation != r.generation) continue;
        rows[i].eyes = r.eyes; if (due) {if (refusal) {++refused; lastRefusal = refusal;} else ++turned;}
    }
}

std::string NpcEyesJson() {
    Lock l; unsigned known = 0, red = 0; for (const auto& r : rows) {known += r.body && r.gate; red += r.body && r.eyes.red;}
    return std::string("{\"client\":") + (client ? "true" : "false") + ",\"known\":" + std::to_string(known) + ",\"red\":" + std::to_string(red) + ",\"turned\":" + std::to_string(turned) +
        ",\"refused\":" + std::to_string(refused) + ",\"lastRefusal\":\"" + lastRefusal + "\"}";
}
}
