#pragma once
#include <glm/glm.hpp>

namespace aimp {

// ---------------------------------------------------------------------------
// CATHODE's global "default" shader constant buffer, bound at vertex-shader
// constant slot 0. Layout reverse-engineered by the Alias Isolation project
// (github.com/aliasIsolation/aliasIsolation, src/dll/constantBuffers.h) and
// used here as ground truth.
//
// This is the single most valuable structure in the game for multiplayer:
// CameraPosition is the local player's eye position in world space, and
// ViewProj is the exact world->clip transform we need in order to draw remote
// players into the game's own view.
// ---------------------------------------------------------------------------
struct CbDefaultXSC
{
    glm::mat4 ViewProj;
    glm::mat4 ViewMatrix;
    glm::mat4 SecondaryProj;
    glm::mat4 SecondaryViewProj;
    glm::mat4 SecondaryInvViewProj;
    glm::vec4 ConstantColour;
    glm::vec4 Time;
    glm::vec4 CameraPosition;
    glm::vec4 InvProjectionParams;
    glm::vec4 SecondaryInvProjectionParams;
    glm::vec4 ShaderDebugParams;
    glm::vec4 ToneMappingDebugParams;
    glm::vec4 HDR_EncodeScale2;
    glm::vec4 EmissiveSurfaceMultiplier;
    glm::vec4 AlphaLight_OffsetScale;
    glm::vec4 TessellationScaleFactor;
    glm::vec4 FogNearColour;
    glm::vec4 FogFarColour;
    glm::vec4 FogParams;
    glm::vec4 AdvanceEnvironmentShaderDebugParams;
    glm::vec4 SMAA_RTMetrics;
};

// 5 mat4 (320B) + 16 vec4 (256B). We identify the buffer partly by byte width,
// so a layout drift must fail the build rather than silently mis-scan memory.
static_assert(sizeof(CbDefaultXSC) == 576, "CbDefaultXSC layout drifted from the RE'd game layout");

} // namespace aimp
