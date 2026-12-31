#pragma once
#include <string>
// Twin only: what this game sends to the sound device, as a WAV file. Taken from the buffers it hands to WASAPI (IAudioRenderClient), which is before the
// session's volume: the twin stays muted (twin.cpp MuteThread) and nothing is heard on this PC. Other programs' sound never passes here.
//   twin-audio-tap:start           records from now, kSeconds at most
//   twin-audio-tap:stop:<label>    writes aimp-agent\audio-<label>.wav (stereo, 16 bit) and .txt (first sample's time in us, the clock of move_trace.cpp)
namespace aimp { const char* AudioTapCommand(const std::string& command); }