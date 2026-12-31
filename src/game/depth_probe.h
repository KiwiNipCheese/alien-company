#pragma once

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11DepthStencilView;

namespace aimp {

// ---------------------------------------------------------------------------
// Reads the game's depth buffer back to the CPU and reports what is actually
// in it.
//
// Every occlusion attempt so far has been an assumption: that the buffer is
// populated when we draw, that it uses a standard 0=near range, that our
// computed depth is on the same scale. Sweeping injection points tests those
// assumptions only indirectly -- a failure could mean any of them is wrong, and
// they are indistinguishable from the outside.
//
// So instead of guessing again: copy the depth surface to a staging texture,
// map it, and print real numbers. Whether it is populated, its range, and
// whether near geometry reads low (standard) or high (reversed) all fall out
// immediately.
// ---------------------------------------------------------------------------
// Decode one depth pixel. `fmt` is a DXGI_FORMAT, passed as unsigned so this
// header stays free of d3d11.h. Returns -1 for formats it does not understand.
float DepthDecode(unsigned fmt, const void* pixel);
int   DepthBytesPerPixel(unsigned fmt);

void DepthProbeRequest();       // arm a one-shot probe (F3)

// Arms a sweep that probes EVERY distinct depth buffer bound during the next
// frame. Probing only the one at our injection point cannot distinguish
// "wrong moment" from "wrong buffer"; this reports all of them so the
// populated one is simply visible.
void DepthProbeRequestAll();
bool DepthProbeAllPending();
// Clears the sweep at end of frame so F2 is repeatable. Without this the
// flag stayed set and the dedup list stayed full, so a second press did
// nothing at all.
void DepthProbeEndFrame();
void DepthProbeRun(ID3D11Device* device, ID3D11DeviceContext* ctx,
                   ID3D11DepthStencilView* dsv, const char* label);
bool DepthProbePending();

} // namespace aimp
