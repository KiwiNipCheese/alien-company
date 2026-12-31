#pragma once
// Channel-absent boundary for unrelated source fixtures. The combined replay
// fixture supplies its own coordinated lifecycle doubles instead of this file.
#include "net/hiding_kill_channel.h"
namespace aimp {
inline bool HidingKillChannelPrepare(uint64_t,const uint64_t*,unsigned){return false;}
inline void HidingKillChannelTick(uint64_t,const uint64_t*,unsigned){}
inline bool HidingKillChannelReceive(uint64_t,const uint8_t*,unsigned){return false;}
inline void HidingKillChannelReset(){}
inline bool HidingKillChannelRetireReady(){return true;}
inline HidingKillChannelSnapshot HidingKillChannelRead(){return {};}
inline void HidingKillChannelCollectSource(){}
inline bool HidingKillChannelSourceRetired(){return true;}
inline std::string HidingKillChannelJson(){return "{}";}
inline const char* HidingKillChannelRecordStartAt(uint32_t){return "hiding_kill_channel_absent";}
inline const char* HidingKillChannelRecordStop(){return "not_recording";}
inline bool HidingKillChannelRecordingSource(uint32_t& source){source=0;return false;}
inline const char* HidingKillChannelReplayPrepare(){return "hiding_kill_channel_absent";}
inline const char* HidingKillChannelReplayRunAt(uint32_t){return "hiding_kill_channel_absent";}
inline void HidingKillChannelReplayStop(){}
inline void HidingKillChannelLocalTick(){}
inline HidingKillReplaySnapshot HidingKillChannelReplayRead(){return {};}
}
