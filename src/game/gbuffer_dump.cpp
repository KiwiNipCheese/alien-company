#include "game/gbuffer_dump.h"

#include "core/log.h"

#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <vector>

namespace aimp {
namespace {

bool g_pending = false;

// Writes a bottom-up 32bpp BMP. BGRA8 is already the byte order BMP wants, so
// the pixels go out untouched -- no library, no conversion, nothing that could
// misrepresent what the buffer actually holds.
bool WriteBmp(const char* path, const uint8_t* pixels, uint32_t w, uint32_t h, uint32_t pitch)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;

    const uint32_t imageBytes = w * h * 4;
    const uint32_t fileBytes = 14 + 40 + imageBytes;

    uint8_t fileHeader[14] = {};
    fileHeader[0] = 'B'; fileHeader[1] = 'M';
    *reinterpret_cast<uint32_t*>(fileHeader + 2)  = fileBytes;
    *reinterpret_cast<uint32_t*>(fileHeader + 10) = 14 + 40;

    uint8_t infoHeader[40] = {};
    *reinterpret_cast<uint32_t*>(infoHeader + 0)  = 40;
    *reinterpret_cast<int32_t*>(infoHeader + 4)   = static_cast<int32_t>(w);
    *reinterpret_cast<int32_t*>(infoHeader + 8)   = static_cast<int32_t>(h);
    *reinterpret_cast<uint16_t*>(infoHeader + 12) = 1;
    *reinterpret_cast<uint16_t*>(infoHeader + 14) = 32;
    *reinterpret_cast<uint32_t*>(infoHeader + 20) = imageBytes;

    fwrite(fileHeader, 1, sizeof(fileHeader), f);
    fwrite(infoHeader, 1, sizeof(infoHeader), f);

    // BMP rows run bottom to top.
    for (int y = static_cast<int>(h) - 1; y >= 0; --y)
        fwrite(pixels + static_cast<size_t>(y) * pitch, 1, w * 4, f);

    fclose(f);
    return true;
}

const char* FormatName(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:  return "BGRA8_TYPELESS";
    case DXGI_FORMAT_B8G8R8A8_UNORM:     return "BGRA8_UNORM";
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:  return "RGBA8_TYPELESS";
    case DXGI_FORMAT_R8G8B8A8_UNORM:     return "RGBA8_UNORM";
    case DXGI_FORMAT_R11G11B10_FLOAT:    return "R11G11B10F";
    case DXGI_FORMAT_R10G10B10A2_UNORM:  return "RGB10A2";
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return "RGBA16F";
    default:                             return "other";
    }
}

} // namespace

void GBufferDumpRequest() { g_pending = true; }
bool GBufferDumpPending() { return g_pending; }

void GBufferDumpRun(ID3D11Device* device, ID3D11DeviceContext* ctx,
                    ID3D11RenderTargetView* const* rtvs, unsigned count)
{
    if (!g_pending || !device || !ctx || !rtvs) return;
    g_pending = false;

    char dir[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    if (char* slash = strrchr(dir, '\\')) *(slash + 1) = 0;

    AIMP_INFO("=== G-buffer dump: %u target(s) ===", count);

    for (unsigned i = 0; i < count && i < 8; ++i)
    {
        if (!rtvs[i]) { AIMP_INFO("  rt%u: (empty slot)", i); continue; }

        ID3D11Resource* res = nullptr;
        rtvs[i]->GetResource(&res);
        if (!res) continue;

        D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
        res->GetType(&dim);
        if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) { res->Release(); continue; }

        ID3D11Texture2D* tex = static_cast<ID3D11Texture2D*>(res);
        D3D11_TEXTURE2D_DESC td = {};
        tex->GetDesc(&td);

        // Only the 8-bit four-channel targets go out as images; anything else
        // would need a conversion whose correctness we cannot check by eye,
        // which defeats the point of looking.
        const bool eightBit =
            td.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS ||
            td.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
            td.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ||
            td.Format == DXGI_FORMAT_R8G8B8A8_UNORM;

        AIMP_INFO("  rt%u: %ux%u %s%s", i, td.Width, td.Height,
                  FormatName(td.Format), eightBit ? "" : "  (not dumped)");

        if (!eightBit || td.SampleDesc.Count > 1) { res->Release(); continue; }

        D3D11_TEXTURE2D_DESC sd = td;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.MiscFlags = 0;
        // A typeless staging texture cannot be mapped meaningfully; pick the
        // matching UNORM interpretation, which is what the game renders with.
        if (sd.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS) sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        if (sd.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS) sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;

        ID3D11Texture2D* staging = nullptr;
        if (FAILED(device->CreateTexture2D(&sd, nullptr, &staging)) || !staging)
        {
            AIMP_ERR("    staging texture failed");
            res->Release();
            continue;
        }

        ctx->CopyResource(staging, tex);

        D3D11_MAPPED_SUBRESOURCE m = {};
        if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m)))
        {
            char path[MAX_PATH];
            _snprintf_s(path, sizeof(path), _TRUNCATE, "%saimp_gbuffer%u.bmp", dir, i);
            const bool ok = WriteBmp(path, static_cast<const uint8_t*>(m.pData),
                                     td.Width, td.Height, m.RowPitch);
            ctx->Unmap(staging, 0);
            AIMP_INFO("    -> %s%s", path, ok ? "" : "  (WRITE FAILED)");
        }
        else
        {
            AIMP_ERR("    could not map staging copy");
        }

        staging->Release();
        res->Release();
    }

    AIMP_INFO("  albedo looks like the room; normals are lilac; roughness/AO are "
              "greyscale; a motion target is flat grey until the camera moves.");
}

} // namespace aimp
