#pragma once
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11DepthStencilView;
struct ID3D11ShaderResourceView;

namespace aimp {

// ---------------------------------------------------------------------------
// Keep a private copy of the game's scene depth buffer.
//
// Why not just draw inside the scene pass and use the game's depth directly?
// Because doing that drags in everything else about that stage of the frame:
//
//   * the colour target there is RGBM encoded, so our colours have to be
//     encoded to match and any blending is meaningless
//   * the game runs temporal AA, jittering its projection each frame and
//     accumulating history through a velocity buffer we do not write. Our
//     geometry therefore gets blended against frames it was never in, which
//     shows up as ghosting, see-through characters, and an image that differs
//     between what the eye averages and what a screenshot catches
//   * the exact render-target change to inject at moves around, and every
//     index in the post-processing chain fails a different way
//
// None of that is really about occlusion. Occlusion needs one thing: the depth
// of the nearest geometry at each pixel. So take a copy of that while it is
// available, then draw over the finished frame at Present -- a plain LDR back
// buffer, after TAA, with no engine conventions to match -- and do the depth
// comparison in our own pixel shader.
// ---------------------------------------------------------------------------

// Copy the depth surface behind `dsv`. Cheap to call repeatedly; the
// destination texture is created once and reused until the size changes.
void DepthCaptureGrab(ID3D11Device* device, ID3D11DeviceContext* ctx,
                      ID3D11DepthStencilView* dsv);

// The captured depth, as something a shader can sample. Null until a grab has
// succeeded. Not reference-counted for the caller: valid until the next resize
// or shutdown, both of which happen on the render thread.
ID3D11ShaderResourceView* DepthCaptureSRV();

// Dimensions of that copy, so a pixel shader can map its own screen position
// onto it when the back buffer is a different size.
uint32_t DepthCaptureWidth();
uint32_t DepthCaptureHeight();

// True if a grab has landed since the last frame boundary -- lets the draw
// fall back to no occlusion rather than testing against a stale frame.
bool DepthCaptureFresh();
void DepthCaptureEndFrame();

void DepthCaptureShutdown();

} // namespace aimp
