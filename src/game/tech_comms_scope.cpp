#include "game/tech_comms_scope.h"
#include "core/file_digest.h"
#include <windows.h>

namespace aimp::level_scope {
// AI.exe + COMMANDS.PAK (~28 MB) were read and hashed on every scope check
// (door enable, player/hiding/world record scopes). Each file version is now
// hashed once per process and shared with the load identity (file_digest.h).
bool MatchesInstalled(const std::string& directory){
    return Verify(active_level::Manifest(),[&](const char* relative,Digest& digest){return file_digest::Sha256(directory+"\\"+relative,digest);});
}
}
namespace aimp::tech_comms_scope {
ArchiveKind InstalledArchive(const std::string& directory){
    // The archive cannot change under a running level; classify it once (the
    // ~6 MB digest is the same cached one the load identity uses, file_digest.h).
    static SRWLOCK lock=SRWLOCK_INIT;static bool known=false;static ArchiveKind kind=ArchiveKind::Unreadable;
    AcquireSRWLockExclusive(&lock);
    if(!known){Digest digest{};kind=file_digest::Sha256(directory+"\\"+ArchivePath,digest)?ClassifyArchive(digest):ArchiveKind::Unreadable;known=true;}
    const auto result=kind;ReleaseSRWLockExclusive(&lock);return result;
}
}
