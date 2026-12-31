#pragma once
#include <cstdint>

namespace aimp {
struct CloneBinding {
    uint32_t id = 0;
    uint32_t pair[2] = {};
    uintptr_t body = 0;

    // Existing engine resolutions always win. Never alias a different key or
    // reuse a body slot whose vtable/request ID no longer describes our clone.
    bool CanResolve(uintptr_t nativeResult, const uint32_t key[2],
                    uintptr_t actualVtable, uintptr_t expectedVtable,
                    uint32_t actualId) const {
        return !nativeResult && id && body && key[0] == pair[0] && key[1] == pair[1] &&
               actualVtable == expectedVtable && actualId == id;
    }

    // CHARACTER is the base view, LOGIC_CHARACTER the concrete view. Only the
    // verified paired-target setup consumer is enabled for the base lookup.
    // Its virtual +1C conversion must be the retail identity getter.
    bool CanResolvePairedCharacter(uintptr_t nativeResult, const uint32_t key[2],
                    uintptr_t actualVtable, uintptr_t expectedVtable,
                    uint32_t actualId, uintptr_t caller, uintptr_t expectedCaller,
                    uintptr_t conversion, uintptr_t expectedConversion) const {
        return caller == expectedCaller && conversion == expectedConversion &&
            CanResolve(nativeResult, key, actualVtable, expectedVtable, actualId);
    }
};
}
