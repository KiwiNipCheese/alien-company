#pragma once

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11DepthStencilView;

namespace aimp {

// ---------------------------------------------------------------------------
// One readout that separates every remaining reason occlusion can fail.
//
// The hunt so far has tested one hypothesis per build -- wrong injection point,
// wrong depth buffer, wrong bit layout, wrong comparison -- and each round cost
// a rebuild, a relaunch and a walk back to the same door. The failures are also
// indistinguishable from outside: "drawn over everything" is what you see when
// the depth test is inverted, when the buffer is empty, when our z is on a
// different scale, AND when the scene-pass draw never happened and we quietly
// fell back to drawing at Present.
//
// So this reports all of them together, for a real character at a real
// position, at the exact instant we would draw it:
//
//   * which path drew this frame -- scene pass (and at which change) or the
//     Present-time fallback, which cannot occlude by construction
//   * the character's world position, and its clip-space coordinates under the
//     SAME matrix convention the vertex shader uses
//   * the NDC depth we would write, and the game's own depth at that very pixel
//   * which comparison would let it through, and which one is configured
//
// If our z and the game's z are not on the same scale, that shows up here as
// two numbers that cannot be compared -- and no amount of flipping the
// comparison function would ever have fixed it.
// ---------------------------------------------------------------------------
void OcclusionReportRequest();      // arm (F3)
bool OcclusionReportPending();
void OcclusionReportEndFrame();

// Called at the injection point, with the targets we would actually draw into.
void OcclusionReportRun(ID3D11Device* device, ID3D11DeviceContext* ctx,
                        ID3D11DepthStencilView* dsv, int changeIndex,
                        bool viewsCompatible);

// Called from Present when the scene-pass draw did not happen, so the report
// can say so instead of silently producing nothing.
void OcclusionReportMissed(bool sceneRenderEnabled, bool cameraValid,
                           bool haveSceneTargets, bool drewInScene);

} // namespace aimp
