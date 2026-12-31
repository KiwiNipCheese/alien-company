#pragma once
#include <string>
struct IDXGISwapChain;struct ID3D11DeviceContext;
namespace aimp {
// One line of text at the bottom of the picture ([render] hud_notices): why this player is down and for how long
// ([net] spectate), that the partner is down, that it reconnects. The text is drawn with GDI into memory and copied
// onto the finished frame (UpdateSubresource on a box of the back buffer), so no pipeline state of the game is touched.
// Present thread, after the game's own drawing. A back buffer it cannot write (multisampled, not 8 bit) shows nothing.
void HudNoticeRender(IDXGISwapChain* swap,ID3D11DeviceContext* context);
// Before it: the finished frame made black while this player is on its way into the host's world ([net] arrival_cover,
// net/arrival_cover.h). ClearRenderTargetView on a view of the back buffer: any format, no pipeline state touched.
void HudCoverRender(IDXGISwapChain* swap,ID3D11DeviceContext* context);
std::string HudNoticeJson();
}