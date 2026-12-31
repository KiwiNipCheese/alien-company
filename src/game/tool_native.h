#pragma once
#include "net/tool_wire.h"
#include <string>
namespace aimp {
struct ToolNativeSnapshot {bool installed=false,armed=false,open=false,request=false,pending=false,applied=false,failed=false,retiring=false;
    // dropped: the host's queued commit lost its source before dispatch and was refused instead of
    // failing the channel (recoverable refusals only); droppedCommit is the refused transaction.
    bool dropped=false;
    uint32_t generation=0,observed=0,refused=0;const char* reason="idle";const char* lastRefusal="none";
    tool_wire::Packet local,commit,droppedCommit;};
bool ToolNativeInstall(uintptr_t base);
bool ToolNativeAvailable();
// [net] tool_refusal_recover (session.cpp): a refused completion (the host's Reject, a stale or busy
// local source, a host dispatch whose source expired) refuses that one action and keeps the channel.
// Off: the historic hard fail. Lifetime/identity faults are fatal either way.
void ToolNativeConfigure(bool recoverRefusals);
// The unhooked LogicSwitch set_false (1B4D60) for host-owned door access writes.
bool ToolNativeCallOriginalSetFalse(void* self,void* handle,void* trigger);
void ToolNativePhase(uintptr_t base,void* manager,unsigned mode);
bool ToolNativeArm(const tool_wire::LoadKey&,const tool_wire::Epoch& local,const tool_wire::Epoch& peer,uint64_t peerId);
bool ToolNativeOpen();
ToolNativeSnapshot ToolNativeRead();
// Queues the completed hack for the native phase. checkSource: the player must still stand at the station with a fresh
// presented frame (a recording's replay); a won hack is not judged again. why: what is in the way when it says no.
bool ToolNativeSubmit(const tool_wire::Packet&,bool checkSource,bool remoteSource,uint32_t remainingSourceMs,const char** why=nullptr);
bool ToolNativeFinish(const tool_wire::Packet&);
// The host refused our completion `p` (or ours expired before the host took it). true: it was ours.
// *recovered: the action was dropped and the channel continues; false: the native side failed.
bool ToolNativeReject(const tool_wire::Packet& p,bool* recovered=nullptr);
// Host: the channel answered a dropped commit (ToolNativeSnapshot::dropped) with its Reject.
bool ToolNativeDropAnswered(const tool_wire::Packet&);
void ToolNativeClear();
bool ToolNativeRetireReady();
void ToolNativeForget();   // game/partner_leftovers.h
// Close source admission under its native execution fence only when no source
// callback or result is outstanding. Used before sealing a local recording.
bool ToolNativeCloseIdleSource();
// Twin-only (twin.cpp): "twin-tool-hack:<station>" completes the station's minigame on this machine
// through the engine's own handlers; "twin-tool-watch:<id>.<id>..."
// watches an authored LogicOnce (fired byte) by full path. Status: ToolNativeStationsJson.
const char* ToolTwinCommand(const std::string& command);
// {"stations":[...],"lever":{...},"watch":[...]} (no leading brace; appended to the tools status).
std::string ToolNativeStationsJson();
}
