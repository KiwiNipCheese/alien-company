#pragma once
#include <cstdint>
#include <string>

// The partner without the wounds of the story ([spawn] remote_clean). Nina Taylor's model carries them as parts of their own, in every level's files and
// in both of her displays (TAYLOR, TAYLOR_GP): four meshes named WOUND at the left of her waist, a blood stain, the torn cloth and a bloody tape. Drawn
// is the default; the one script that wants her whole takes them off by name (BSP_TORRENS M01_Pt01: finished_spawning -> CHR_SetSubModelVisibility,
// matching WOUND, is_visible 0). A partner's copy has no such script, so it wore them everywhere. Axel's (GORE, GOO) are the same thing.
// Here the same native call does it for the copy alone, 298FC0(body+3F0, name); Taylor and Axel as persons of the story keep theirs. Whoever shows all
// meshes of a body again (298E60 without a name) shows these too, so their flags are looked at every frame.
namespace aimp {
namespace copy_wound {
constexpr const char* kParts[] = {"WOUND", "GORE", "GOO"};
constexpr uint8_t kDrawn = 0x0B;   // of a mesh's flag byte +7: 5B0240 sets 1, 2 and 8 to show it and clears the byte to hide it; 4 is the first-person view's own
// As the engine compares (51E130): a part of the name, upper or lower case.
inline const char* Part(const char* mesh) {
    const auto up = [](char c) { return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c; };
    if (mesh) for (const char* part : kParts) for (const char* at = mesh; *at; ++at) {
        unsigned n = 0; while (part[n] && up(at[n]) == part[n]) ++n;
        if (!part[n]) return part;
    }
    return nullptr;
}
}
// 52CE20 (door_trace.cpp), where the script's own call would run.
void CopyWoundPhase(uintptr_t base, void* manager, unsigned mode);
// Twin only: twin-wound:0 leaves the parts drawn (what it was before), 1 takes them off again.
const char* CopyWoundTwinCommand(const std::string& command);
std::string CopyWoundJson();
}