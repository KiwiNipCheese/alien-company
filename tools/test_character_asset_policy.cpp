#include "game/character_asset_policy.h"
#include <cassert>
int main(){
    using namespace aimp::assets;std::string level;
    assert(LevelFromModelPath("data/ENV/Production/Tech_Comms/Renderable/models_level.bin",level)&&level=="TECH_COMMS");
    assert(LevelFromModelPath("DATA\\ENV\\PRODUCTION\\SCI_ANDROIDLAB\\RENDERABLE\\MODELS_LEVEL.BIN",level)&&level=="SCI_ANDROIDLAB");
    for(const char* path:{"C:/DATA/ENV/PRODUCTION/TECH_COMMS/RENDERABLE/MODELS_LEVEL.BIN",
      "DATA/ENV/PRODUCTION/../RENDERABLE/MODELS_LEVEL.BIN",
      "DATA/ENV/PRODUCTION/TECH_COMMS/../../RENDERABLE/MODELS_LEVEL.BIN",
      "DATA/ENV/GLOBAL/WORLD/MODELS_GLOBAL.BIN",
      "DATA/ENV/PRODUCTION/TECH_COMMS/WORLD/COMMANDS.PAK",
      "DATA/ENV/PRODUCTION/TECH_COMMS/RENDERABLE/MODELS_LEVEL.BIN.extra",
      "DATA/ENV/PRODUCTION//RENDERABLE/MODELS_LEVEL.BIN"})assert(!LevelFromModelPath(path,level));
    assert(ValidHash(std::string(64,'a')));
    assert(!ValidHash(std::string(63,'a'))&&!ValidHash(std::string(64,'G')));
}
