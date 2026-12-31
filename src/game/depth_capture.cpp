#include "game/depth_capture.h"

#include "core/log.h"

#include <windows.h>
#include <d3d11.h>

namespace aimp {
namespace {

ID3D11Texture2D*          g_tex = nullptr;
ID3D11ShaderResourceView* g_srv = nullptr;
uint32_t g_width = 0, g_height = 0;
DXGI_FORMAT g_format = DXGI_FORMAT_UNKNOWN;
// Frames since the last successful copy. Occlusion tolerates a couple of
// stale frames rather than switching itself off the instant one is missed --
// switching off means players pop through walls for that frame, which reads as
// flicker and is far worse than testing against depth one frame old, since the
// camera barely moves in 16 ms. It is still bounded, so a menu or a cutscene
// cannot leave us testing against depth from a completely different place.
int  g_framesSinceGrab = 999;
bool g_warned = false;
constexpr int kMaxStaleFrames = 2;

// A depth texture is created typeless so it can be viewed both as a depth
// target and as a shader resource. Reading it back needs the matching
// single-channel view format -- the stencil half, where there is one, is not
// part of the depth value.
DXGI_FORMAT DepthSrvFormat(DXGI_FORMAT texFormat)
{
    switch (texFormat)
    {
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
        return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
        return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D16_UNORM:
        return DXGI_FORMAT_R16_UNORM;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

// The copy has to be created typeless too. Creating it with the SRV format
// directly would make CopyResource fail, because copies require the two
// resources to share a format family.
DXGI_FORMAT TypelessFor(DXGI_FORMAT texFormat)
{
    switch (texFormat)
    {
    case DXGI_FORMAT_D24_UNORM_S8_UINT:      return DXGI_FORMAT_R24G8_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT:              return DXGI_FORMAT_R32_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:   return DXGI_FORMAT_R32G8X24_TYPELESS;
    case DXGI_FORMAT_D16_UNORM:              return DXGI_FORMAT_R16_TYPELESS;
    default:                                 return texFormat;   // already typeless
    }
}

void Release()
{
    if (g_srv) { g_srv->Release(); g_srv = nullptr; }
    if (g_tex) { g_tex->Release(); g_tex = nullptr; }
    g_width = g_height = 0;
    g_format = DXGI_FORMAT_UNKNOWN;
}

} // namespace

void DepthCaptureGrab(ID3D11Device* device, ID3D11DeviceContext* ctx,
                      ID3D11DepthStencilView* dsv)
{
    if (!device || !ctx || !dsv) return;

    ID3D11Resource* res = nullptr;
    dsv->GetResource(&res);
    if (!res) return;

    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) { res->Release(); return; }

    ID3D11Texture2D* src = static_cast<ID3D11Texture2D*>(res);
    D3D11_TEXTURE2D_DESC sd = {};
    src->GetDesc(&sd);

    // Multisampled depth cannot be copied into a plain texture, and resolving
    // it is not meaningful for depth anyway. The game's main depth target is
    // single-sampled, so this only guards the odd shadow or reflection pass.
    if (sd.SampleDesc.Count > 1) { res->Release(); return; }

    const DXGI_FORMAT typeless = TypelessFor(sd.Format);
    const DXGI_FORMAT srvFmt   = DepthSrvFormat(sd.Format);
    if (srvFmt == DXGI_FORMAT_UNKNOWN)
    {
        if (!g_warned)
        {
            g_warned = true;
            AIMP_WARN("depth capture: format %d has no readable view, occlusion disabled",
                      static_cast<int>(sd.Format));
        }
        res->Release();
        return;
    }

    if (!g_tex || g_width != sd.Width || g_height != sd.Height || g_format != typeless)
    {
        Release();

        D3D11_TEXTURE2D_DESC td = {};
        td.Width = sd.Width;
        td.Height = sd.Height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = typeless;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device->CreateTexture2D(&td, nullptr, &g_tex)) || !g_tex)
        {
            AIMP_ERR("depth capture: could not create %ux%u copy", sd.Width, sd.Height);
            res->Release();
            return;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC vd = {};
        vd.Format = srvFmt;
        vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateShaderResourceView(g_tex, &vd, &g_srv)) || !g_srv)
        {
            AIMP_ERR("depth capture: could not create shader view");
            Release();
            res->Release();
            return;
        }

        g_width = sd.Width;
        g_height = sd.Height;
        g_format = typeless;
        AIMP_INFO("depth capture: %ux%u copy ready (fmt %d -> srv %d)",
                  g_width, g_height, static_cast<int>(typeless), static_cast<int>(srvFmt));
    }

    ctx->CopyResource(g_tex, src);
    g_framesSinceGrab = 0;
    res->Release();
}

ID3D11ShaderResourceView* DepthCaptureSRV() { return g_srv; }
uint32_t DepthCaptureWidth()  { return g_width; }
uint32_t DepthCaptureHeight() { return g_height; }
bool DepthCaptureFresh()      { return g_srv != nullptr && g_framesSinceGrab <= kMaxStaleFrames; }
void DepthCaptureEndFrame()   { if (g_framesSinceGrab < 999) ++g_framesSinceGrab; }
void DepthCaptureShutdown()   { Release(); g_framesSinceGrab = 999; }

} // namespace aimp
