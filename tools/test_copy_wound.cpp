// game/copy_wound.h: which meshes of a partner's body are wounds of the story. The names are the ones in the game's own MODELS_LEVEL.BIN files.
#undef NDEBUG
#include "game/copy_wound.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using aimp::copy_wound::Part;
int main() {
    assert(!std::strcmp(Part("WOUND"), "WOUND") && !std::strcmp(Part("wound"), "WOUND") && !std::strcmp(Part("GORE2"), "GORE") && !std::strcmp(Part("GOO"), "GOO"));
    for (const char* whole : {"JACKET", "BOOTS", "HEAD", "MOUTH", "FEMALE_ARMS", "TROUSERS", "HAIR_TIED_LOOSE", "SCRUNCHIE", "PONYTAIL_LOOSE", "EYE_SHADOW", "COL_FEMALE", "T_Shirt", "HOLSTER",
            "DogTag", "HANDS", "BADGE", "SHAVED", "JACKET_MEDICAL", "SPACEHAT", "SPACESUIT_CLOTH", "GORY_HOLE", "FP_ARMS_INTERACT", "SMART_BROWN", "GO", "WOUN", ""})
        assert(!Part(whole));
    assert(!Part(nullptr));
    std::puts("copy_wound: ok"); return 0;
}