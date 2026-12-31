#undef NDEBUG
#include "game/level_warm.h"
#include <cassert>
#include <cstdio>
using aimp::level_warm::Next;
int main() {
    using V = std::vector<std::string>;
    assert(Next({}, "TECH_HUB").empty());
    // Each level once, in any spelling, never the one we are in.
    assert((Next({"Production\\TECH_RnD", "Production\\TECH_RnD_HzdLab", "Production\\TECH_Comms", "Production\\TECH_Comms", "Production\\TECH_Hub"}, "TECH_HUB") == V{"TECH_RND", "TECH_RND_HZDLAB", "TECH_COMMS"}));
    assert((Next({"production/sci_hub", "SCI_HUB", ""}, "TECH_HUB") == V{"SCI_HUB"}));
    assert(Next({"a", "b", "c", "d", "e", "f"}, "x").size() == 6);
    std::puts("level warm PASS: the next levels, each once");
}
