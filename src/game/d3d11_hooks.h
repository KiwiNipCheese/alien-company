#pragma once
#include <cstdint>

// Declared at global scope on purpose. Inside namespace aimp this would
// introduce a distinct aimp::ID3D11DepthStencilView that does not match the
// real D3D type, and every call taking one would fail to compile.
struct ID3D11DepthStencilView;

namespace aimp {

// Installs a hook on d3d11!D3D11CreateDeviceAndSwapChain. Everything else
// (swap chain + immediate context vtables) is hooked from inside that callback,
// once the game hands us real COM objects.
bool InstallD3D11Hooks();
void InstallD3D11LateAttach(); // Startup-race recovery using shared Present discovery.

uint64_t D3D11FrameCount();

// How many times the game changed render targets last frame, and a request
// to log the full sequence for the next one. Used to locate the right
// injection point by inspection rather than guesswork.
int  D3D11RenderTargetChangesLastFrame();
void D3D11DumpNextFrameTargets();

// Reports HDR_EncodeScale and the reverse-Z flag read out of CbDefaultPSC.
void  D3D11LogSceneConstants();
float D3D11HdrEncodeScale();

// The game's depth buffer for the main view, captured from OMSetRenderTargets.
// Null until the game has drawn a frame. Used to occlude remote players against
// real geometry instead of drawing them over everything.
ID3D11DepthStencilView* GameDepthStencilView();

} // namespace aimp
