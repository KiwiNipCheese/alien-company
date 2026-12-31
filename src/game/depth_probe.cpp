#include "game/depth_probe.h"

#include "core/log.h"

#include <windows.h>
#include <d3d11.h>
#include <cmath>

namespace aimp {
namespace {

bool g_pending = false;
// Two-stage, for the same reason F4's dump needed it: the request is made
// from PollDebugHotkeys at the top of Present, and end-of-frame cleanup runs
// a few lines later in that SAME call. A single flag is set and cleared
// before a single render-target change is ever seen.
bool g_pendingAll = false;   // armed by F2
bool g_activeAll  = false;   // the frame that actually probes

// Depth surfaces are usually created typeless and viewed as D24S8 or D32F.
// The staging copy has to use the resource's own format, so read it back
// according to what the texture actually is.
float DecodeDepth(DXGI_FORMAT fmt, const uint8_t* px)
{
    switch (fmt)
    {
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_R32_TYPELESS:
        return *reinterpret_cast<const float*>(px);

    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
    {
        const uint32_t v = *reinterpret_cast<const uint32_t*>(px);
        return static_cast<float>(v & 0x00FFFFFFu) / 16777215.0f;
    }
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32G8X24_TYPELESS:
        return *reinterpret_cast<const float*>(px);

    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_TYPELESS:
        return static_cast<float>(*reinterpret_cast<const uint16_t*>(px)) / 65535.0f;

    default:
        return -1.0f;
    }
}

int BytesPerPixel(DXGI_FORMAT fmt)
{
    switch (fmt)
    {
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_TYPELESS:            return 2;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32G8X24_TYPELESS:       return 8;
    default:                                  return 4;
    }
}

const char* FormatName(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_D32_FLOAT:              return "D32_FLOAT";
    case DXGI_FORMAT_R32_TYPELESS:           return "R32_TYPELESS";
    case DXGI_FORMAT_D24_UNORM_S8_UINT:      return "D24_UNORM_S8";
    case DXGI_FORMAT_R24G8_TYPELESS:         return "R24G8_TYPELESS";
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:   return "D32F_S8X24";
    case DXGI_FORMAT_R32G8X24_TYPELESS:      return "R32G8X24_TYPELESS";
    case DXGI_FORMAT_D16_UNORM:              return "D16_UNORM";
    default:                                 return "other";
    }
}

} // namespace

// Shared with the occlusion report so both read a depth surface identically.
// Duplicating the format switch would let the two drift apart, and then a
// disagreement between them would be a bug in the tooling rather than a fact
// about the game -- exactly the kind of false lead this whole exercise has
// already produced once.
float DepthDecode(unsigned fmt, const void* px)
{
    return DecodeDepth(static_cast<DXGI_FORMAT>(fmt), static_cast<const uint8_t*>(px));
}
int DepthBytesPerPixel(unsigned fmt)
{
    return BytesPerPixel(static_cast<DXGI_FORMAT>(fmt));
}

void DepthProbeRequest() { g_pending = true; }
bool DepthProbePending() { return g_pending; }
void DepthProbeRequestAll() { g_pendingAll = true; }
void DepthProbeEndFrame()
{
    if (g_activeAll)       g_activeAll = false;      // sweep just finished
    else if (g_pendingAll) { g_pendingAll = false; g_activeAll = true; }
}
// Deliberately reports the ACTIVE flag, not the pending one. Returning
// g_pendingAll here would probe during the same Present call that armed it,
// which is before any render-target change happens -- i.e. never.
bool DepthProbeAllPending() { return g_activeAll; }

void DepthProbeRun(ID3D11Device* device, ID3D11DeviceContext* ctx,
                   ID3D11DepthStencilView* dsv, const char* label)
{
    if (!device || !ctx || !dsv) return;
    if (!g_pending && !g_activeAll) return;
    if (!g_activeAll) g_pending = false;

    ID3D11Resource* res = nullptr;
    dsv->GetResource(&res);
    if (!res) { AIMP_ERR("depth probe: DSV has no resource"); return; }

    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
    {
        AIMP_ERR("depth probe: not a 2D texture");
        res->Release();
        return;
    }

    ID3D11Texture2D* tex = static_cast<ID3D11Texture2D*>(res);
    D3D11_TEXTURE2D_DESC desc = {};
    tex->GetDesc(&desc);

    AIMP_INFO("depth probe [%s]: %ux%u fmt=%s samples=%u",
              label, desc.Width, desc.Height, FormatName(desc.Format), desc.SampleDesc.Count);

    if (desc.SampleDesc.Count > 1)
    {
        AIMP_WARN("  multisampled -- cannot stage directly, skipping readback");
        res->Release();
        return;
    }

    D3D11_TEXTURE2D_DESC sd = desc;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;

    ID3D11Texture2D* staging = nullptr;
    if (FAILED(device->CreateTexture2D(&sd, nullptr, &staging)) || !staging)
    {
        AIMP_ERR("  could not create staging texture");
        res->Release();
        return;
    }

    ctx->CopyResource(staging, tex);

    D3D11_MAPPED_SUBRESOURCE m = {};
    if (FAILED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m)))
    {
        AIMP_ERR("  could not map staging texture");
        staging->Release();
        res->Release();
        return;
    }

    const int bpp = BytesPerPixel(desc.Format);
    const uint8_t* base = static_cast<const uint8_t*>(m.pData);

    // Sample a grid rather than the whole surface: enough to characterise the
    // range without copying a megabyte of numbers into the log.
    float lo = 1e30f, hi = -1e30f, sum = 0.0f;
    int   n = 0, zero = 0, one = 0;
    for (int gy = 0; gy < 32; ++gy)
    {
        const uint32_t y = desc.Height * gy / 32;
        const uint8_t* row = base + y * m.RowPitch;
        for (int gx = 0; gx < 32; ++gx)
        {
            const uint32_t x = desc.Width * gx / 32;
            const float d = DecodeDepth(desc.Format, row + x * bpp);
            if (d < 0.0f) continue;
            lo = d < lo ? d : lo;
            hi = d > hi ? d : hi;
            sum += d; ++n;
            if (d <= 0.0001f) ++zero;
            if (d >= 0.9999f) ++one;
        }
    }

    const float centre = DecodeDepth(desc.Format,
        base + (desc.Height / 2) * m.RowPitch + (desc.Width / 2) * bpp);

    ctx->Unmap(staging, 0);
    staging->Release();
    res->Release();

    if (n == 0)
    {
        AIMP_ERR("  format not decodable -- no samples read");
        return;
    }

    // Raw bits alongside the decode. A 24-bit depth can sit in the low or the
    // high 24 bits of each dword depending on how the surface is laid out, and
    // reading the wrong half yields plausible-looking but meaningless floats --
    // which is exactly what a suspiciously narrow range would look like.
    {
        const uint8_t* row = base + (desc.Height / 2) * m.RowPitch;
        char hex[256] = {};
        int  used = 0;
        for (int i = 0; i < 6; ++i)
        {
            const uint32_t x = desc.Width * (i + 1) / 8;
            const uint32_t raw = *reinterpret_cast<const uint32_t*>(row + x * bpp);
            used += _snprintf_s(hex + used, sizeof(hex) - used, _TRUNCATE,
                                "%08X ", raw);
        }
        AIMP_INFO("  raw dwords across the middle row: %s", hex);

        const uint32_t c = *reinterpret_cast<const uint32_t*>(
            row + (desc.Width / 2) * bpp);
        AIMP_INFO("  centre raw %08X -> low24 %.5f  high24 %.5f  asfloat %.5f",
                  c,
                  (float)(c & 0x00FFFFFFu) / 16777215.0f,
                  (float)((c >> 8) & 0x00FFFFFFu) / 16777215.0f,
                  *reinterpret_cast<const float*>(&c));
    }

    if (zero == n)
    {
        AIMP_WARN("  ENTIRELY ZERO -- nothing has been rendered into this buffer yet");
        return;
    }
    if (one == n)
    {
        AIMP_WARN("  ENTIRELY ONE -- cleared to far, still empty");
        return;
    }

    // Which convention is in use cannot be read off "is the centre high or
    // low" -- that inference is what sent us the wrong way once already. Depth
    // is hyperbolic, so under a STANDARD range a wall one metre away already
    // reads ~0.9, the same neighbourhood a reversed range would put close
    // geometry in. The two are told apart by what the number MEANS:
    // linearise it both ways and see which distance is physically sensible.
    const float kNear = 0.1f;   // assumed; only used to make the readout legible
    auto standard = [&](float d) { return d >= 0.99999f ? 1e9f : kNear / (1.0f - d); };
    auto reversed = [&](float d) { return d <= 0.00001f ? 1e9f : kNear / d; };

    AIMP_INFO("  min %.5f  max %.5f  mean %.5f  centre %.5f", lo, hi, sum / n, centre);
    AIMP_INFO("  %d/%d samples at 0.0, %d/%d at 1.0", zero, n, one, n);
    AIMP_INFO("  centre as STANDARD z (near=0): %.2f m     as REVERSED z (near=1): %.3f m",
              standard(centre), reversed(centre));
    AIMP_INFO("  whole-screen span, standard: %.2f m .. %.2f m", standard(lo), standard(hi));

    // Express both readings as a MULTIPLE of the near plane. That is the one
    // framing which needs no guess about the projection: under a reversed
    // range z = n/d, so any d near 1 means the surface is sitting practically
    // on the near plane, whatever n happens to be. Under a standard range the
    // same d means z = n/(1-d), which is far out. So the two hypotheses make
    // wildly different physical claims about the SAME frame, and only one of
    // them can describe a player walking around a corridor.
    const float stdNear = (hi >= 0.99999f) ? 1e9f : 1.0f / (1.0f - hi);   // furthest
    const float stdFar  = (lo >= 0.99999f) ? 1e9f : 1.0f / (1.0f - lo);
    const float revNear = (hi <= 0.00001f) ? 1e9f : 1.0f / hi;
    const float revFar  = (lo <= 0.00001f) ? 1e9f : 1.0f / lo;
    AIMP_INFO("  as multiples of the near plane -- standard: %.1fx .. %.1fx    reversed: %.2fx .. %.2fx",
              stdNear, stdFar, revNear, revFar);

    if (one > 0)
        AIMP_INFO("  %d samples saturate at 1.0 -> far plane is 1 -> STANDARD range, test 'less'.",
                  one);
    else if (zero > 0)
        AIMP_INFO("  %d samples saturate at 0.0 -> far plane is 0 -> REVERSED range, test 'greater'.",
                  zero);
    else if (revFar < 1.25f)
        AIMP_INFO("  reversed would put the ENTIRE screen within %.2fx the near plane, which no "
                  "real view does -> STANDARD range, test 'less'.", revFar);
    else if (stdFar < 1.25f)
        AIMP_INFO("  standard would put the ENTIRE screen within %.2fx the near plane, which no "
                  "real view does -> REVERSED range, test 'greater'.", stdFar);
    else
        AIMP_WARN("  both readings are physically plausible for this frame. "
                  "Look down a corridor or at the sky and probe again.");
}

} // namespace aimp
