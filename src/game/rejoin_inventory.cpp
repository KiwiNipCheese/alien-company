// The friend's own inventory kept on the host for its next fresh image (game/rejoin_inventory.h).
#include "game/rejoin_inventory.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>

namespace aimp { namespace {
SRWLOCK lock=SRWLOCK_INIT;
struct Kept {uint64_t peer=0;FullPlayerEquipmentState state{};uint32_t at=0,notes=0;};
Kept kept;
}
void RejoinInventoryNote(uint64_t peer,const FullPlayerEquipmentState& state){
    if(!peer||!FullPlayerEquipmentValid(state))return;
    AcquireSRWLockExclusive(&lock);
    const bool first=kept.peer!=peer;
    // Latest wins: Submit accepts only newer revisions of one source (or the same one again).
    kept.peer=peer;kept.state=state;kept.at=GetTickCount();++kept.notes;
    ReleaseSRWLockExclusive(&lock);
    if(first)AIMP_INFO("rejoin inventory: keeping peer %llu's own inventory (equipment revision %u) for its next fresh image",
        static_cast<unsigned long long>(peer),state.revision);
}
bool RejoinInventoryFor(uint64_t peer,FullPlayerEquipmentState& out){
    AcquireSRWLockShared(&lock);const bool ok=peer&&kept.peer==peer&&kept.state.revision;if(ok)out=kept.state;ReleaseSRWLockShared(&lock);
    return ok;
}
std::string RejoinInventoryJson(){
    AcquireSRWLockShared(&lock);const auto k=kept;ReleaseSRWLockShared(&lock);
    char out[256];
    std::snprintf(out,sizeof(out),"{\"peer\":\"%llu\",\"revision\":%u,\"notes\":%u,\"ageMs\":%d,\"items\":%u}",
        static_cast<unsigned long long>(k.peer),k.state.revision,k.notes,k.peer?int(GetTickCount()-k.at):-1,
        unsigned(k.state.reserveCount+k.state.materialCount+k.state.held.count));
    return out;
}
}
