#pragma once
#include <cstdint>
#include <string>

// Steps of the partner and of this machine's own player ([spawn] remote_steps, default 1; copy_steps_policy.h): their banks stay loaded, the partner's 2D
// steps and body sounds get a positioned one, and both are counted. Called by full_player_audio.cpp alone.
namespace aimp {
void CopyStepsInstall(uintptr_t base);
void CopyStepsFrame();       // Present, once per frame (d3d11_hooks.cpp)
// A step about to be posted for the partner: its arguments, changed ones in `room` (C4 bytes, aligned like the caller's).
const void* CopyStepsArguments(uint32_t event, const void* params, void* room);
// This object is the BODY object of this machine's own player.
bool CopyStepsOwn(uintptr_t object);
void CopyStepsPosted(bool partner, uint32_t event, const void* params, uint32_t playing);
// A 2D event of the partner's body was dropped (any thread): its stand-in plays with the next frame.
void CopyStepsDropped(uint32_t event);
std::string CopyStepsJson();
// Every game value the engine sends to the sound engine (455810, npc_tension.cpp SetRtpc): kept for the two bodies only while a twin traces steps.
void CopyStepsValue(uintptr_t pair, float value, uintptr_t object);
const char* CopyStepsTraceCommand(const std::string& command);   // twin-step-trace:start | twin-step-trace:stop:<label> (aimp-agent\step-trace-<label>.csv)
const char* CopyStepsCrowdCommand();     // twin-step-crowd: other people's shoes on every ground, one a frame, as after a long walk through a level (remote_steps = 0 too)
const char* CopyStepsLoseBankCommand();  // twin-step-bank-lost: the bank of the partner's ground as a failed load leaves it (status copyAudio.steps.lostByTwin)
// full_player_audio.cpp: the live copy whose objects carry PLAYER2, else 0; one positioned event on its BODY object, `record` staying valid.
uintptr_t FullPlayerAudioPositionedCopy();
uint32_t FullPlayerAudioPostRecord(const uint32_t* record);
}