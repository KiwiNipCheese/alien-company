#include "game/skin_probe.h"

#include "core/log.h"
#include "game/entity_probe.h"
#include "game/game_state.h"

#include <windows.h>
#include <d3d11.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp {
namespace {

enum class Stage { Idle, Requested, Armed, CopyIssued };

Stage g_stage = Stage::Idle;

// What the armed frame found.
ID3D11Buffer*     g_bonesBuf  = nullptr;   // CurrBonesBuf resource (AddRef'd)
ID3D11Buffer*     g_staging   = nullptr;
D3D11_BUFFER_DESC g_bonesDesc = {};
int               g_drawsSeen = 0;
int               g_otherLogged = 0;
bool              g_writeSeen = false;

// The most recent 16-byte write to each small constant buffer, so a draw can
// be paired with the BoneIndexOffset that was current for it. The game may
// rotate through several cb13 buffers, hence a table rather than one pointer.
struct CbWrite { ID3D11Resource* res; float v[4]; };
CbWrite g_cbWrites[32] = {};
int     g_cbWriteNext = 0;

// One record per draw that used the bones buffer: enough to say which slot
// range each character occupies once matched against their positions.
struct DrawRec { uint32_t indices; float offX, offY; bool gbuffer; bool haveOffset; uint32_t firstElem, numElem; };
DrawRec g_draws[2048];
int     g_drawCount = 0;

constexpr int kBoneStride = 48;   // three float4 rows per bone, from the disassembly

void ReleaseAll()
{
    if (g_bonesBuf) { g_bonesBuf->Release(); g_bonesBuf = nullptr; }
    if (g_staging)  { g_staging->Release();  g_staging  = nullptr; }
}

const char* UsageName(D3D11_USAGE u)
{
    switch (u)
    {
    case D3D11_USAGE_DEFAULT:   return "DEFAULT";
    case D3D11_USAGE_IMMUTABLE: return "IMMUTABLE";
    case D3D11_USAGE_DYNAMIC:   return "DYNAMIC";
    case D3D11_USAGE_STAGING:   return "STAGING";
    }
    return "?";
}

bool UnitLength(const float* v)
{
    const float len = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    return len > 0.9f && len < 1.1f;
}

std::string OurDir()
{
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&OurDir), &self);
    char path[MAX_PATH] = {};
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string s(path);
    const size_t slash = s.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : s.substr(0, slash);
}

// Write the raw palette plus everything needed to interpret it offline.
void DumpToFiles(const uint8_t* bytes, uint32_t byteWidth)
{
    const std::string dir = OurDir();

    FILE* f = fopen((dir + "\\aimp_bones.bin").c_str(), "wb");
    if (f) { fwrite(bytes, 1, byteWidth, f); fclose(f); }

    FILE* t = fopen((dir + "\\aimp_bones.txt").c_str(), "w");
    if (!t) return;
    fprintf(t, "# CurrBonesBuf capture: %u bytes, %u bone slots of 48 bytes\n",
            byteWidth, byteWidth / kBoneStride);

    const PlayerPose me = GameState::Get().LocalPose();
    fprintf(t, "# camera %.3f %.3f %.3f\n", me.position.x, me.position.y, me.position.z);

    static char chars[8192];
    const float pp[3] = { me.position.x, me.position.y, me.position.z };
    const int n = EntitySnapshot(pp, chars, sizeof(chars));
    fprintf(t, "# %d characters (addr name x y z):\n%s", n, chars);

    fprintf(t, "# %d draws (index_count offset_x offset_y srv_first_slot srv_num_slots pass):\n",
            g_drawCount);
    for (int i = 0; i < g_drawCount; ++i)
        fprintf(t, "%6u %8.0f %8.0f %7u %7u %s%s\n", g_draws[i].indices, g_draws[i].offX,
                g_draws[i].offY, g_draws[i].firstElem / 3, g_draws[i].numElem / 3,
                g_draws[i].gbuffer ? "gbuffer" : "other",
                g_draws[i].haveOffset ? "" : "  (no cb13 write seen)");
    fclose(t);
    AIMP_INFO("    wrote aimp_bones.bin and aimp_bones.txt next to the DLL");
}

// The actual test. Bones are 48-byte records; a live one has three rows
// whose xyz parts are (near) unit length, with the translation in .w.
void AnalyseBones(const char* how, const uint8_t* bytes, uint32_t byteWidth)
{
    const uint32_t bones = byteWidth / kBoneStride;
    int live = 0, unit = 0, firstLive = -1, lastLive = -1;
    for (uint32_t b = 0; b < bones; ++b)
    {
        const float* m = reinterpret_cast<const float*>(bytes + b * kBoneStride);
        bool nonzero = false;
        for (int i = 0; i < 12; ++i) if (m[i] != 0.0f) { nonzero = true; break; }
        if (!nonzero) continue;
        ++live;
        if (firstLive < 0) firstLive = (int)b;
        lastLive = (int)b;
        if (UnitLength(m) && UnitLength(m + 4) && UnitLength(m + 8)) ++unit;
    }

    AIMP_INFO("skin probe: CurrBonesBuf via %s -- %u bytes = %u bone slots; %d live "
              "(first %d, last %d), %d of those have three unit-length rows",
              how, byteWidth, bones, live, firstLive, lastLive, unit);
    if (live == 0)
    {
        AIMP_INFO("    all zero -- the copy did not land or the buffer is not in use");
        return;
    }
    AIMP_INFO("    VERDICT: %s",
              (unit * 4 >= live * 3) ? "THIS IS THE BONE PALETTE"
                                     : "live data but not rotation rows -- check stride");

    {
        uint32_t fe[96]; int feN = 0;
        for (int i = 0; i < g_drawCount; ++i)
        {
            bool dup = false;
            for (int k = 0; k < feN; ++k) if (fe[k] == g_draws[i].firstElem) { dup = true; break; }
            if (!dup && feN < 96) fe[feN++] = g_draws[i].firstElem;
        }
        char l2[1024]; int n2 = 0;
        for (int k = 0; k < feN && n2 < (int)sizeof(l2) - 16; ++k)
            n2 += snprintf(l2 + n2, sizeof(l2) - n2, "%s%u", k ? ", " : "", fe[k] / 3);
        AIMP_INFO("    %d distinct SRV FirstElement values (as bone slots): %s", feN, l2);
    }

    // Distinct offsets seen across the frame's draws, in order of appearance.
    float seen[64]; int seenN = 0; int withOffset = 0;
    for (int i = 0; i < g_drawCount; ++i)
    {
        if (!g_draws[i].haveOffset) continue;
        ++withOffset;
        bool dup = false;
        for (int k = 0; k < seenN; ++k) if (seen[k] == g_draws[i].offX) { dup = true; break; }
        if (!dup && seenN < 64) seen[seenN++] = g_draws[i].offX;
    }
    char line[768]; int len = 0;
    for (int k = 0; k < seenN && len < (int)sizeof(line) - 16; ++k)
        len += snprintf(line + len, sizeof(line) - len, "%s%.0f", k ? ", " : "", seen[k]);
    AIMP_INFO("    %d draws, %d with a known BoneIndexOffset; %d distinct offsets: %s",
              g_drawCount, withOffset, seenN, line);

    // Root translation of the first bone at each offset -- world positions if
    // the palette is in world space, which the draw's lack of a model matrix
    // implies.
    for (int k = 0; k < seenN && k < 12; ++k)
    {
        const uint32_t b = (uint32_t)seen[k];
        if (b >= bones) continue;
        const float* m = reinterpret_cast<const float*>(bytes + b * kBoneStride);
        AIMP_INFO("    offset %5u: bone0 translation (%8.3f %8.3f %8.3f)", b, m[3], m[7], m[11]);
    }

    DumpToFiles(bytes, byteWidth);
}

} // namespace

void SkinProbeRequest() { if (g_stage == Stage::Idle) g_stage = Stage::Requested; }
bool SkinProbePending() { return g_stage != Stage::Idle; }

void SkinProbeOnDraw(ID3D11DeviceContext* ctx, uint32_t indexCount, bool inGBuffer)
{
    if (g_stage != Stage::Armed || !ctx) return;

    ID3D11ShaderResourceView* srv = nullptr;
    ctx->VSGetShaderResources(2, 1, &srv);
    if (!srv) return;

    ID3D11Resource* res = nullptr;
    srv->GetResource(&res);
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    srv->GetDesc(&sd);
    srv->Release();
    if (!res) return;

    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim != D3D11_RESOURCE_DIMENSION_BUFFER) { res->Release(); return; }

    ID3D11Buffer* buf = static_cast<ID3D11Buffer*>(res);
    ++g_drawsSeen;

    if (!g_bonesBuf)
    {
        g_bonesBuf = buf;                 // keep the reference from GetResource
        buf->GetDesc(&g_bonesDesc);
        AIMP_INFO("skin probe: vertex-stage t2 is a buffer SRV on a %u-index draw (%s) -- "
                  "%u bytes, usage %s, bind 0x%X; view fmt %d, elements %u..%u  "
                  "(%u bone slots at 48 bytes)",
                  indexCount, inGBuffer ? "G-buffer pass" : "other pass",
                  g_bonesDesc.ByteWidth, UsageName(g_bonesDesc.Usage), g_bonesDesc.BindFlags,
                  (int)sd.Format, sd.Buffer.FirstElement,
                  sd.Buffer.FirstElement + sd.Buffer.NumElements,
                  g_bonesDesc.ByteWidth / kBoneStride);
    }
    else
    {
        if (buf != g_bonesBuf && g_otherLogged < 4)
        {
            D3D11_BUFFER_DESC d = {};
            buf->GetDesc(&d);
            AIMP_INFO("skin probe: a DIFFERENT t2 buffer on a %u-index draw: %u bytes %s",
                      indexCount, d.ByteWidth, UsageName(d.Usage));
            ++g_otherLogged;
        }
        buf->Release();
    }

    // Pair this draw with the BoneIndexOffset most recently written to
    // whatever buffer is bound at cb13 right now.
    DrawRec rec = { indexCount, 0.0f, 0.0f, inGBuffer, false, sd.Buffer.FirstElement, sd.Buffer.NumElements };
    ID3D11Buffer* cb = nullptr;
    ctx->VSGetConstantBuffers(13, 1, &cb);
    if (cb)
    {
        for (const auto& w : g_cbWrites)
            if (w.res == cb) { rec.offX = w.v[0]; rec.offY = w.v[1]; rec.haveOffset = true; break; }
        cb->Release();
    }
    if (g_drawCount < 2048) g_draws[g_drawCount++] = rec;
}

void SkinProbeOnUnmap(ID3D11Resource* res, const void* data, uint32_t byteWidth)
{
    if (g_stage == Stage::Idle || !res || !data) return;

    if (byteWidth == 16)
    {
        // Overwrite an existing entry for this buffer, else take the next slot.
        CbWrite* slot = nullptr;
        for (auto& w : g_cbWrites) if (w.res == res) { slot = &w; break; }
        if (!slot) { slot = &g_cbWrites[g_cbWriteNext]; g_cbWriteNext = (g_cbWriteNext + 1) % 32; }
        slot->res = res;
        memcpy(slot->v, data, 16);
        return;
    }

    if (res == g_bonesBuf && !g_writeSeen)
    {
        g_writeSeen = true;
        AIMP_INFO("skin probe: the game wrote CurrBonesBuf directly (%u bytes)", byteWidth);
    }
}

void SkinProbeEndFrame(ID3D11Device* device, ID3D11DeviceContext* ctx)
{
    switch (g_stage)
    {
    case Stage::Idle:
        return;

    case Stage::Requested:
        // Two-stage like every one-shot here: the request comes from the hotkey
        // poll at the top of Present, so the frame to watch is the NEXT one.
        ReleaseAll();
        g_drawsSeen = 0; g_otherLogged = 0; g_writeSeen = false; g_drawCount = 0;
        memset(g_cbWrites, 0, sizeof(g_cbWrites));
        g_stage = Stage::Armed;
        return;

    case Stage::Armed:
        if (!g_bonesBuf)
        {
            AIMP_INFO("skin probe: no draw this frame had a buffer SRV in VS t2 -- no "
                      "skinned character was drawn (look at one and press the key again)");
            ReleaseAll();
            g_stage = Stage::Idle;
            return;
        }
        AIMP_INFO("skin probe: %d draws used the bones buffer this frame; copying it "
                  "for read-back", g_drawsSeen);
        if (device && ctx)
        {
            D3D11_BUFFER_DESC sd = {};
            sd.ByteWidth      = g_bonesDesc.ByteWidth;
            sd.Usage          = D3D11_USAGE_STAGING;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (SUCCEEDED(device->CreateBuffer(&sd, nullptr, &g_staging)) && g_staging)
            {
                ctx->CopyResource(g_staging, g_bonesBuf);
                g_stage = Stage::CopyIssued;
                return;
            }
            AIMP_WARN("skin probe: could not create a %u-byte staging buffer", sd.ByteWidth);
        }
        ReleaseAll();
        g_stage = Stage::Idle;
        return;

    case Stage::CopyIssued:
    {
        // One frame later the copy has certainly executed; mapping a staging
        // buffer here blocks only for whatever is still in flight.
        D3D11_MAPPED_SUBRESOURCE m = {};
        if (ctx && g_staging && SUCCEEDED(ctx->Map(g_staging, 0, D3D11_MAP_READ, 0, &m)) && m.pData)
        {
            AnalyseBones("staging copy at Present", static_cast<const uint8_t*>(m.pData),
                         g_bonesDesc.ByteWidth);
            ctx->Unmap(g_staging, 0);
        }
        else
            AIMP_WARN("skin probe: Map(READ) of the staging copy failed");
        ReleaseAll();
        g_stage = Stage::Idle;
        return;
    }
    }
}

} // namespace aimp
