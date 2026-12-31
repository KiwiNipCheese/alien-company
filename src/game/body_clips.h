#pragma once
#include "game/copy_body.h"
#include <string>

// The clips of copy_body.h, read once from DATA\GLOBAL\ANIMATION.PAK of the running game by a thread of its own. The file is only read, by
// its own handle; nothing is unpacked to disk and nothing of it ships with the mod. Missing, changed or damaged: no library, and the
// partner looks as without [spawn] remote_device_body.
namespace aimp {
const copy_body::Library* BodyClips();        // any thread; null until they are all there. Starts the reading with its first call.
std::string BodyClipsJson();
const char* BodyClipsRead(const wchar_t* pak, copy_body::Library& out);      // the reading itself; null: all of them, else why not
}