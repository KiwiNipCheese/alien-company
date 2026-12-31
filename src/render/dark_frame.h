#pragma once
#include <string>
struct IDXGISwapChain; struct ID3D11DeviceContext;
namespace aimp {
// Present thread, before the mod draws anything: watches the frame for 30 s after this player has come in (dark_frame_policy.h).
void DarkFrameRender(IDXGISwapChain* swap, ID3D11DeviceContext* context);
std::string DarkFrameJson();
}
