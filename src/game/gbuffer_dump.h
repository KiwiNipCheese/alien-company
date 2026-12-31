#pragma once

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

namespace aimp {

// ---------------------------------------------------------------------------
// Save every G-buffer target to a .bmp so its layout can simply be looked at.
//
// The frame dump proves CATHODE is deferred -- changes 35..55 bind four or five
// 1920x1080 BGRA8 targets together with the scene depth -- which means a
// character written into those targets gets lit by the game's own lighting
// pass, with its shadows, fog and tonemapping, instead of us imitating any of
// it. What that needs is the channel layout: which target is albedo, which
// holds normals, where roughness and motion live.
//
// Guessing that from formats alone is hopeless, because all of them are BGRA8.
// Looking at them is trivial: albedo reads as a photograph of the room, a
// normal buffer is unmistakably lilac, roughness is greyscale, and a motion
// vector target is flat until the camera moves. One keypress and the answer is
// sitting in the game folder as images.
// ---------------------------------------------------------------------------
void GBufferDumpRequest();
bool GBufferDumpPending();

// Called with the targets that are about to be unbound, at which point they
// hold a complete geometry pass.
void GBufferDumpRun(ID3D11Device* device, ID3D11DeviceContext* ctx,
                    ID3D11RenderTargetView* const* rtvs, unsigned count);

} // namespace aimp
