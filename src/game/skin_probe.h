#pragma once
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Resource;

namespace aimp {

// ---------------------------------------------------------------------------
// Capture the bone palette the game skins its characters with.
//
// Where it lives is no longer a guess. The compiled shaders in
// DATA/SHADERS/UBERSHADER/REQUIREDSHADERS_DX11_BIN.PAK carry reflection data,
// and every vertex shader that consumes BLENDINDICES/BLENDWEIGHT reads its
// bones from a Buffer<float4> shader resource named CurrBonesBuf bound at
// vertex-stage slot t2 (PrevBonesBuf at t3 for motion vectors). It is NOT a
// constant buffer, which is why scanning constant-buffer uploads never found
// it. The disassembly of that shader shows the addressing:
//
//     idx  = BLENDINDICES + cbBoneIndexOffsetVSC.BoneIndexOffset.x   (cb13)
//     row0 = CurrBonesBuf[idx * 3 + 0]
//     row1 = CurrBonesBuf[idx * 3 + 1]
//     row2 = CurrBonesBuf[idx * 3 + 2]
//
// so each bone is three float4s (48 bytes), and all characters share one big
// buffer, each draw offsetting into it. BoneIndexOffset.y is the previous
// frame's offset.
//
// So the probe does: on the armed frame, at any draw with a buffer SRV in
// VS t2, remember that resource (and the cb13 buffer). At the end of the
// frame copy it to a staging buffer -- outside any draw, so no re-entrant
// GPU work -- and read it back one frame later. If the game maps or updates
// the buffer directly in the meantime, that write is analysed too.
// ---------------------------------------------------------------------------

void SkinProbeRequest();
bool SkinProbePending();     // true while any stage of a capture is in flight

// From the DrawIndexed hook.
void SkinProbeOnDraw(ID3D11DeviceContext* ctx, uint32_t indexCount, bool inGBuffer);

// From the Unmap / UpdateSubresource hooks: a buffer was just written by the
// game. `res` lets the probe match the bones buffer and cb13 by identity.
void SkinProbeOnUnmap(ID3D11Resource* res, const void* data, uint32_t byteWidth);

// From Present: advances the capture (copy, then read back) and clears the
// one-shot request.
void SkinProbeEndFrame(ID3D11Device* device, ID3D11DeviceContext* ctx);

} // namespace aimp
