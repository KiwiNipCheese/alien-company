#include "render/debug_renderer.h"

#include "core/config.h"
#include "core/log.h"
#include "game/d3d11_hooks.h"
#include "game/depth_capture.h"
#include "game/game_state.h"
#include "game/character_spawn.h"
#include "game/occlusion_report.h"
#include "net/session.h"
#include "net/player_channel.h"
#include "render/mesh.h"
#include "render/partner_marker.h"
#include "net/ping.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <vector>
#include <cmath>
#include <mutex>
#include <sstream>

namespace aimp {
namespace {

// [render] partner_marker counters (PartnerMarkerJson). Written at Present,
// read by the status writer; a plain mutex, once per frame.
struct PartnerMarkerStats {
    uint32_t evaluated = 0, drawn = 0, nearSkips = 0, noPartner = 0, noCamera = 0, unavailable = 0;
    uint64_t boundPeer = 0, markedPeer = 0;
    float lastDistance = -1.0f, lastAlpha = 0.0f, lastHalf = 0.0f;
    const char* last = "disabled";
};
std::mutex g_partnerMutex;
PartnerMarkerStats g_partner;

void PartnerRecord(partner_marker::Skip skip, uint64_t bound, uint64_t marked, float distance,
                   const partner_marker::Decision* decision)
{
    std::lock_guard<std::mutex> lock(g_partnerMutex);
    PartnerMarkerStats& s = g_partner;
    ++s.evaluated;
    s.boundPeer = bound;
    s.last = partner_marker::SkipName(skip);
    if (distance >= 0.0f) s.lastDistance = distance;
    switch (skip)
    {
    case partner_marker::Skip::None:
        ++s.drawn; s.markedPeer = marked;
        if (decision) { s.lastAlpha = decision->alpha; s.lastHalf = decision->halfM; }
        break;
    case partner_marker::Skip::Near:      ++s.nearSkips; break;
    case partner_marker::Skip::NoPartner: ++s.noPartner; break;
    case partner_marker::Skip::NoCamera:  ++s.noCamera; break;
    default:                              ++s.unavailable; break;
    }
}

// Solid-colour box drawn at an arbitrary world position. gOrigin.w is the
// half-extent, so one static cube mesh serves every marker size.
const char kShaderSrc[] = R"(
cbuffer AimpCb : register(b0)
{
    float4x4 gViewProj;
    float4x4 gModel;
    float4   gColor;
    float4   gHdr;      // x = RGBM range, y = encode on/off,
                        // z = manual depth test on/off, w = 1 if reversed-Z
    float4   gDepthSize; // xy = captured depth size, zw = render target size
    float4   gMaterial;      // straight into rt3
    float4   gGBufNormal;    // x = normal.a, y = albedo.a, w = 1 for view space
    float4   gGBufEmissiveA; // x = emissive alpha
};

// A copy of the game's scene depth, taken at the end of its geometry pass.
Texture2D<float> gSceneDepth : register(t0);

struct VSOut { float4 pos : SV_POSITION; float3 nrm : NORMAL; };

// Note the two different mul orders. gModel is built with glm, whose
// convention is column-vector maths, so it is applied as mul(M, v). gViewProj
// is lifted verbatim out of the game's own constant buffer and is applied the
// way the game applies it, mul(v, M). Mixing these up puts geometry nowhere.
VSOut vs_main(float3 p : POSITION, float3 n : NORMAL)
{
    VSOut o;
    float3 world = mul(gModel, float4(p, 1.0f)).xyz;
    o.pos = mul(float4(world, 1.0f), gViewProj);
    o.nrm = mul(gModel, float4(n, 0.0f)).xyz;
    return o;
}

float4 ps_main(VSOut i) : SV_TARGET
{
    // Occlusion, done here rather than by the output-merger.
    //
    // The hardware depth test only works if we draw while the game's depth
    // buffer is still bound, which forces us into the middle of its frame --
    // and that stage brings RGBM colour encoding and temporal AA with it. Doing
    // the comparison by hand against a copy lets us draw over the finished
    // frame instead, where a colour is just a colour.
    //
    // i.pos.xy is the pixel centre and i.pos.z is the same depth the hardware
    // would have tested, so this is the identical comparison, just later.
    if (gHdr.z > 0.5f)
    {
        int2 px = int2(i.pos.xy * (gDepthSize.xy / max(gDepthSize.zw, 1.0f)));
        px = clamp(px, int2(0, 0), int2(gDepthSize.xy) - 1);
        float sceneZ = gSceneDepth.Load(int3(px, 0));
        bool hidden = (gHdr.w > 0.5f) ? (i.pos.z < sceneZ) : (i.pos.z > sceneZ);
        if (hidden) discard;
    }

    // Cheap directional shading so the box reads as a solid volume.
    // gHdr.y = -1: a sign, not a solid (a player's mark): its colour as it is.
    float l = gHdr.y < -0.5f ? 1.0f : saturate(dot(normalize(i.nrm), normalize(float3(0.4f, 0.8f, 0.3f)))) * 0.5f + 0.5f;
    float3 c = gColor.rgb * l;

    // Drawing over the finished frame: an ordinary colour, alpha is opacity.
    if (gHdr.y < 0.5f)
        return float4(c, gColor.a);

    // Drawing INTO the scene pass, whose colour target is RGBM-encoded: the
    // decoder recovers rgb * range * alpha, so alpha is a BRIGHTNESS
    // MULTIPLIER, not opacity. Writing (1, 0.55, 0.1, 0.85) straight into it
    // therefore does not make a translucent orange figure -- it asks for a
    // colour about 4.5x over white, which is why remote players came out as
    // blown-out glowing blobs. Encode properly instead.
    float range = max(gHdr.x, 1e-4f);
    float m = saturate(max(max(c.r, c.g), c.b) / range);
    m = max(ceil(m * 255.0f) / 255.0f, 1.0f / 255.0f);
    return float4(c / (range * m), m);
}

// ---------------------------------------------------------------------------
// G-buffer output. CATHODE is a deferred renderer: its geometry pass fills four
// BGRA8 targets and a later pass lights them. Writing a character into those
// targets means the game lights it with its own code -- real shadows, real
// spotlights, fog, tonemapping and temporal AA all apply, because at that point
// we are indistinguishable from the room's own geometry.
//
// Layout read off a captured frame (tools note: press End in game):
//   rt0 emissive  -- 98% pure black, colour only at light strips
//   rt1 normals   -- world space, n * 0.5 + 0.5 (floor reads green, so +Y up)
//   rt2 albedo    -- flat unlit base colour
//   rt3 material  -- R specular, G roughness, B constant 1, A ~0.22
// ---------------------------------------------------------------------------
struct GBufOut
{
    float4 emissive : SV_Target0;
    float4 normal   : SV_Target1;
    float4 albedo   : SV_Target2;
    float4 material : SV_Target3;
};

GBufOut ps_gbuffer(VSOut i)
{
    GBufOut o;
    float3 n = normalize(i.nrm);
    if (gGBufNormal.w > 0.5f)                 // view space, if world looks wrong
        n = normalize(mul(n, (float3x3)gViewProj));
    o.emissive = float4(0.0f, 0.0f, 0.0f, gGBufEmissiveA.x);
    o.normal   = float4(n * 0.5f + 0.5f, gGBufNormal.x);
    o.albedo   = float4(gColor.rgb, gGBufNormal.y);
    o.material = gMaterial;
    return o;
}
)";

// D3DCompile is resolved lazily rather than statically imported. Our DLL is a
// static import of AI.exe and therefore loads during early process
// initialisation; a hard dependency on d3dcompiler_*.dll at that point would
// mean a missing shader compiler stops the game from launching at all, rather
// than merely disabling our overlay.
using PFN_D3DCompile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                                        ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT,
                                        ID3DBlob**, ID3DBlob**);

PFN_D3DCompile ResolveD3DCompile()
{
    static PFN_D3DCompile fn = nullptr;
    static bool tried = false;
    if (tried) return fn;
    tried = true;

    for (const char* name : {"d3dcompiler_47.dll", "d3dcompiler_46.dll", "d3dcompiler_43.dll"})
    {
        if (HMODULE m = LoadLibraryA(name))
        {
            fn = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(m, "D3DCompile"));
            if (fn)
            {
                AIMP_INFO("shader compiler: %s", name);
                return fn;
            }
        }
    }
    AIMP_ERR("no d3dcompiler DLL found -- remote player markers disabled");
    return nullptr;
}

struct Vertex { float x, y, z; float nx, ny, nz; };

struct CbAimp
{
    glm::mat4 viewProj;
    glm::mat4 model;
    glm::vec4 color;
    glm::vec4 hdr;        // x = RGBM range, y = encode, z = manual depth, w = reversed
    glm::vec4 depthSize;  // xy = captured depth size, zw = render target size
    glm::vec4 material;      // rt3, from the modal values measured in a real frame
    glm::vec4 gbufNormal;    // x = normal.a, y = albedo.a, w = view-space flag
    glm::vec4 gbufEmissiveA; // x = emissive alpha
};
static_assert(sizeof(CbAimp) % 16 == 0, "constant buffers must be 16-byte aligned");

void AppendFace(std::vector<Vertex>& v, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 n)
{
    const Vertex va{a.x, a.y, a.z, n.x, n.y, n.z};
    const Vertex vb{b.x, b.y, b.z, n.x, n.y, n.z};
    const Vertex vc{c.x, c.y, c.z, n.x, n.y, n.z};
    const Vertex vd{d.x, d.y, d.z, n.x, n.y, n.z};
    v.push_back(va); v.push_back(vb); v.push_back(vc);
    v.push_back(va); v.push_back(vc); v.push_back(vd);
}

std::vector<Vertex> BuildCube()
{
    std::vector<Vertex> v;
    v.reserve(36);
    const glm::vec3 p000{-1, -1, -1}, p001{-1, -1, 1}, p010{-1, 1, -1}, p011{-1, 1, 1};
    const glm::vec3 p100{1, -1, -1},  p101{1, -1, 1},  p110{1, 1, -1},  p111{1, 1, 1};
    AppendFace(v, p001, p101, p111, p011, {0, 0, 1});
    AppendFace(v, p100, p000, p010, p110, {0, 0, -1});
    AppendFace(v, p100, p101, p001, p000, {0, -1, 0});
    AppendFace(v, p010, p011, p111, p110, {0, 1, 0});
    AppendFace(v, p101, p100, p110, p111, {1, 0, 0});
    AppendFace(v, p000, p001, p011, p010, {-1, 0, 0});
    return v;
}

// Saves the slice of pipeline state we touch, so the game's renderer is
// returned exactly as we found it.
struct StateGuard
{
    ID3D11DeviceContext* ctx;
    // All eight colour slots, not just the first. The deferred path binds four
    // at once, and restoring only slot 0 would silently leave the game's next
    // pass writing to a single target.
    static const int kRtvSlots = 8;
    ID3D11RenderTargetView* rtvs[kRtvSlots] = {};
    ID3D11RenderTargetView* rtv = nullptr;      // alias for rtvs[0]
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11InputLayout* layout = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11GeometryShader* gs = nullptr;
    ID3D11Buffer* vb = nullptr;
    UINT vbStride = 0, vbOffset = 0;
    ID3D11Buffer* ib = nullptr;
    DXGI_FORMAT ibFormat = DXGI_FORMAT_UNKNOWN;
    UINT ibOffset = 0;
    // Constant buffers must be saved for BOTH stages. Ours is bound to the
    // pixel shader too, and slot 0 there holds the game's lighting constants --
    // overwriting them without restoring turns the lights off across the level.
    ID3D11Buffer* vsCb = nullptr;
    ID3D11Buffer* psCb = nullptr;
    ID3D11BlendState* blend = nullptr;
    FLOAT blendFactor[4] = {};
    UINT sampleMask = 0;
    ID3D11DepthStencilState* depth = nullptr;
    UINT stencilRef = 0;
    ID3D11RasterizerState* raster = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    UINT numViewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};

    // By the time the scene pass ends, the game has the depth buffer bound as a
    // SHADER RESOURCE -- post-processing reads it for fog, SSAO and depth of
    // field. D3D11 refuses to have one resource bound as an SRV and a DSV at
    // the same time and resolves the conflict by silently dropping one of them,
    // with no error anywhere the game can see. That is how our depth test can
    // be computed perfectly and still never be applied: the readback says the
    // remote player SHOULD be hidden, and it is drawn anyway, because there was
    // no depth buffer attached when the draw went through.
    static const int kSrvSlots = 16;
    ID3D11ShaderResourceView* psSrv[kSrvSlots] = {};

    explicit StateGuard(ID3D11DeviceContext* c) : ctx(c)
    {
        ctx->PSGetShaderResources(0, kSrvSlots, psSrv);
        ctx->OMGetRenderTargets(kRtvSlots, rtvs, &dsv);
        rtv = rtvs[0];
        ctx->IAGetInputLayout(&layout);
        ctx->IAGetPrimitiveTopology(&topology);
        ctx->IAGetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
        ctx->IAGetIndexBuffer(&ib, &ibFormat, &ibOffset);
        ctx->VSGetShader(&vs, nullptr, nullptr);
        ctx->PSGetShader(&ps, nullptr, nullptr);
        ctx->GSGetShader(&gs, nullptr, nullptr);
        ctx->VSGetConstantBuffers(0, 1, &vsCb);
        ctx->PSGetConstantBuffers(0, 1, &psCb);
        ctx->OMGetBlendState(&blend, blendFactor, &sampleMask);
        ctx->OMGetDepthStencilState(&depth, &stencilRef);
        ctx->RSGetState(&raster);
        ctx->RSGetViewports(&numViewports, viewports);
    }

    ~StateGuard()
    {
        ctx->PSSetShaderResources(0, kSrvSlots, psSrv);
        for (int i = 0; i < kSrvSlots; ++i)
            if (psSrv[i]) psSrv[i]->Release();
        ctx->OMSetRenderTargets(kRtvSlots, rtvs, dsv);
        ctx->IASetInputLayout(layout);
        ctx->IASetPrimitiveTopology(topology);
        ctx->IASetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
        ctx->IASetIndexBuffer(ib, ibFormat, ibOffset);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->GSSetShader(gs, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &vsCb);
        ctx->PSSetConstantBuffers(0, 1, &psCb);
        ctx->OMSetBlendState(blend, blendFactor, sampleMask);
        ctx->OMSetDepthStencilState(depth, stencilRef);
        ctx->RSSetState(raster);
        if (numViewports) ctx->RSSetViewports(numViewports, viewports);

        for (int i = 0; i < kRtvSlots; ++i)
            if (rtvs[i]) rtvs[i]->Release();
        rtv = nullptr;
        if (dsv) dsv->Release();
        if (layout) layout->Release();
        if (vb) vb->Release();
        if (ib) ib->Release();
        if (vs) vs->Release();
        if (ps) ps->Release();
        if (gs) gs->Release();
        if (vsCb) vsCb->Release();
        if (psCb) psCb->Release();
        if (blend) blend->Release();
        if (depth) depth->Release();
        if (raster) raster->Release();
    }
};

} // namespace

struct DebugRenderer::Impl
{
    ID3D11VertexShader*      vs      = nullptr;
    ID3D11PixelShader*       ps      = nullptr;
    ID3D11PixelShader*       psGBuffer = nullptr;
    ID3D11DepthStencilState* depthWrite = nullptr;   // deferred: test AND write
    ID3D11InputLayout*       layout  = nullptr;
    ID3D11Buffer*            vb      = nullptr;
    ID3D11Buffer*            cb      = nullptr;
    ID3D11RenderTargetView*  rtv     = nullptr;
    ID3D11Texture2D*         depthTex = nullptr;
    ID3D11DepthStencilView*  dsv     = nullptr;
    ID3D11DepthStencilState* noDepth = nullptr;
    ID3D11DepthStencilState* depthOn = nullptr;
    ID3D11DepthStencilState* depthOnReversed = nullptr;
    ID3D11RasterizerState*   raster  = nullptr;
    ID3D11BlendState*        blend   = nullptr;
    ID3D11BlendState*        blendOpaque = nullptr;
    UINT                     vertexCount = 0;
    MeshAsset                playerMesh;
};

DebugRenderer& DebugRenderer::Get()
{
    static DebugRenderer s;
    return s;
}

bool DebugRenderer::EnsureResources(ID3D11Device* device)
{
    if (m_impl) return true;
    if (m_failed || !device) return false;

    PFN_D3DCompile compile = ResolveD3DCompile();
    if (!compile) { m_failed = true; return false; }

    Impl* impl = new Impl();

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    ID3DBlob* err    = nullptr;

    const UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = compile(kShaderSrc, sizeof(kShaderSrc) - 1, "aimp_debug", nullptr, nullptr,
                         "vs_main", "vs_4_0", flags, 0, &vsBlob, &err);
    if (FAILED(hr))
    {
        AIMP_ERR("VS compile failed 0x%08X: %s", hr,
                 err ? static_cast<const char*>(err->GetBufferPointer()) : "(no message)");
        if (err) err->Release();
        delete impl; m_failed = true; return false;
    }
    if (err) { err->Release(); err = nullptr; }

    hr = compile(kShaderSrc, sizeof(kShaderSrc) - 1, "aimp_debug", nullptr, nullptr,
                 "ps_main", "ps_4_0", flags, 0, &psBlob, &err);
    if (FAILED(hr))
    {
        AIMP_ERR("PS compile failed 0x%08X: %s", hr,
                 err ? static_cast<const char*>(err->GetBufferPointer()) : "(no message)");
        if (err) err->Release();
        vsBlob->Release(); delete impl; m_failed = true; return false;
    }
    if (err) { err->Release(); err = nullptr; }

    // The deferred path needs its own pixel shader: four outputs instead of
    // one. A failure here is not fatal -- the overlay path still works -- so it
    // warns and carries on rather than disabling remote players entirely.
    ID3DBlob* gbufBlob = nullptr;
    hr = compile(kShaderSrc, sizeof(kShaderSrc) - 1, "aimp_debug", nullptr, nullptr,
                 "ps_gbuffer", "ps_4_0", flags, 0, &gbufBlob, &err);
    if (FAILED(hr))
    {
        AIMP_WARN("G-buffer PS compile failed 0x%08X: %s -- deferred path disabled", hr,
                  err ? static_cast<const char*>(err->GetBufferPointer()) : "(no message)");
        if (gbufBlob) { gbufBlob->Release(); gbufBlob = nullptr; }
    }
    if (err) { err->Release(); err = nullptr; }

    device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &impl->vs);
    device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &impl->ps);
    if (gbufBlob)
    {
        device->CreatePixelShader(gbufBlob->GetBufferPointer(), gbufBlob->GetBufferSize(),
                                  nullptr, &impl->psGBuffer);
        gbufBlob->Release();
    }

    const D3D11_INPUT_ELEMENT_DESC elems[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    device->CreateInputLayout(elems, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &impl->layout);
    vsBlob->Release();
    psBlob->Release();

    const std::vector<Vertex> cube = BuildCube();
    impl->vertexCount = static_cast<UINT>(cube.size());

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(cube.size() * sizeof(Vertex));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = cube.data();
    device->CreateBuffer(&bd, &init, &impl->vb);

    D3D11_BUFFER_DESC cbd = {};
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.ByteWidth = sizeof(CbAimp);
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&cbd, nullptr, &impl->cb);

    // Markers ignore the depth buffer: seeing a team-mate through geometry is
    // the whole point while we are still validating replication.
    D3D11_DEPTH_STENCIL_DESC dsd = {};
    dsd.DepthEnable = FALSE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    device->CreateDepthStencilState(&dsd, &impl->noDepth);

    // Characters are solid geometry and must occlude themselves, otherwise
    // back faces overwrite front faces and the model looks shattered. They
    // still ignore the GAME's depth buffer -- we keep our own -- so remote
    // players stay visible through walls while rendering correctly.
    // Depth WRITE is deliberately off: we are testing against the game's own
    // depth buffer at the end of its frame, and must not scribble on it.
    D3D11_DEPTH_STENCIL_DESC dsdOn = {};
    dsdOn.DepthEnable = TRUE;
    dsdOn.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsdOn.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device->CreateDepthStencilState(&dsdOn, &impl->depthOn);

    dsdOn.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    device->CreateDepthStencilState(&dsdOn, &impl->depthOnReversed);

    // Deferred rendering needs depth WRITE as well as test. The lighting pass
    // reconstructs world position from the depth buffer, so geometry that only
    // tests would be shaded as though it were the wall behind it.
    D3D11_DEPTH_STENCIL_DESC dsdW = {};
    dsdW.DepthEnable = TRUE;
    dsdW.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsdW.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device->CreateDepthStencilState(&dsdW, &impl->depthWrite);

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    device->CreateRasterizerState(&rd, &impl->raster);

    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&bl, &impl->blend);

    // Opaque counterpart, used whenever we write RGBM. Blending an RGBM value
    // against an RGBM background is meaningless -- the two share no scale --
    // and SRC_ALPHA blending would additionally read the mantissa as coverage.
    bl.RenderTarget[0].BlendEnable = FALSE;
    device->CreateBlendState(&bl, &impl->blendOpaque);

    if (!impl->vs || !impl->ps || !impl->layout || !impl->vb || !impl->cb)
    {
        AIMP_ERR("Debug renderer resource creation failed");
        delete impl;
        m_failed = true;
        return false;
    }

    // Optional: a character model extracted from the game's own data.
    // Absence is not an error -- we fall back to box figures.
    impl->playerMesh.Load(device, ModuleDir() + "\\" + Config::Get().playerModel);

    m_impl = impl;
    AIMP_INFO("Debug renderer initialised (%u verts)", impl->vertexCount);
    return true;
}

void DebugRenderer::ReleaseResources()
{
    if (!m_impl) return;
    if (m_impl->vs) m_impl->vs->Release();
    if (m_impl->ps) m_impl->ps->Release();
    if (m_impl->layout) m_impl->layout->Release();
    if (m_impl->vb) m_impl->vb->Release();
    if (m_impl->cb) m_impl->cb->Release();
    if (m_impl->rtv) m_impl->rtv->Release();
    if (m_impl->dsv) m_impl->dsv->Release();
    if (m_impl->depthTex) m_impl->depthTex->Release();
    if (m_impl->noDepth) m_impl->noDepth->Release();
    if (m_impl->depthOn) m_impl->depthOn->Release();
    if (m_impl->depthOnReversed) m_impl->depthOnReversed->Release();
    if (m_impl->raster) m_impl->raster->Release();
    if (m_impl->blend) m_impl->blend->Release();
    if (m_impl->blendOpaque) m_impl->blendOpaque->Release();
    if (m_impl->psGBuffer) m_impl->psGBuffer->Release();
    if (m_impl->depthWrite) m_impl->depthWrite->Release();
    m_impl->playerMesh.Release();
    delete m_impl;
    m_impl = nullptr;
}

void DebugRenderer::OnResize()
{
    if (!m_impl) return;
    if (m_impl->rtv)      { m_impl->rtv->Release();      m_impl->rtv = nullptr; }
    if (m_impl->dsv)      { m_impl->dsv->Release();      m_impl->dsv = nullptr; }
    if (m_impl->depthTex) { m_impl->depthTex->Release(); m_impl->depthTex = nullptr; }
}

void DebugRenderer::Shutdown()
{
    ReleaseResources();
}

void DebugRenderer::BeginFrame()
{
    m_drewThisFrame = false;
}

// Deferred path. Binds the game's own G-buffer targets and writes our
// characters into them as ordinary geometry, so its lighting pass shades them.
void DebugRenderer::RenderGBuffer(ID3D11Device* device, ID3D11DeviceContext* ctx,
                                  ID3D11RenderTargetView* const* rtvs, unsigned count,
                                  ID3D11DepthStencilView* dsv)
{
    if (!device || !ctx || !rtvs || count < 3 || !dsv) return;
    if (!Config::Get().drawMarkers) return;
    if (!GameState::Get().CameraValid()) return;
    if (!EnsureResources(device)) return;
    if (!m_impl->psGBuffer) return;

    DrawPlayersGBuffer(ctx, rtvs, count, dsv);
    m_drewThisFrame = true;
}

// Mid-frame path. The game's scene colour and depth targets are still bound and
// its depth buffer is still populated, so this is the only place a depth test
// against real geometry can succeed.
void DebugRenderer::RenderScene(ID3D11Device* device, ID3D11DeviceContext* ctx,
                                ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv)
{
    if (!device || !ctx || !rtv || !dsv) return;
    if (!Config::Get().drawMarkers) return;
    if (!GameState::Get().CameraValid()) return;
    if (!EnsureResources(device)) return;

    DrawPlayers(ctx, rtv, dsv, /*hdrTarget=*/true);
    m_drewThisFrame = true;
}

// Present-time fallback: draws over the finished frame with no depth test.
// Used when scene-pass rendering is disabled or the scene target was never
// identified this frame.
void DebugRenderer::Render(IDXGISwapChain* swap, ID3D11Device* device, ID3D11DeviceContext* ctx)
{
    if (!swap || !device || !ctx) return;
    // Figures: only when not already drawn properly, in-scene. The partner
    // locator is drawn here only, over the finished frame and through walls,
    // whatever [render] draw_markers says.
    const bool players = Config::Get().drawMarkers && !m_drewThisFrame;
    const bool partner = Config::Get().partnerMarker;
    ping::Shown pings[2];
    if (!players && !partner && !PingShown(pings)) return;
    if (!GameState::Get().CameraValid())
    {
        if (partner) PartnerRecord(partner_marker::Skip::NoCamera, 0, 0, -1.0f, nullptr);
        return;
    }
    if (!EnsureResources(device))
    {
        if (partner) PartnerRecord(partner_marker::Skip::Unavailable, 0, 0, -1.0f, nullptr);
        return;
    }

    if (!m_impl->rtv)
    {
        ID3D11Texture2D* back = nullptr;
        if (FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back)
            return;
        device->CreateRenderTargetView(back, nullptr, &m_impl->rtv);
        back->Release();
        if (!m_impl->rtv) return;
    }

    DrawPlayers(ctx, m_impl->rtv, nullptr, /*hdrTarget=*/false, players, partner);
}

void DebugRenderer::DrawPlayers(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv,
                                ID3D11DepthStencilView* dsv, bool hdrTarget,
                                bool players, bool partner)
{
    glm::mat4 viewProj = GameState::Get().ViewProj();
    if (Config::Get().transposeViewProj)
        viewProj = glm::transpose(viewProj);

    StateGuard guard(ctx);

    // A depth buffer is only supplied by the scene-pass path. At Present time
    // the game has already composited and cleared it, which is why testing
    // there could only ever fail everywhere or pass everywhere.
    const bool useDepth = (dsv != nullptr) && Config::Get().occlude;

    // Detach every pixel-shader resource before attaching the depth buffer.
    // One of them is almost certainly that same depth texture, and D3D11 would
    // resolve the aliasing by quietly unbinding our DSV. StateGuard puts them
    // all back afterwards.
    if (useDepth)
    {
        ID3D11ShaderResourceView* none[StateGuard::kSrvSlots] = {};
        ctx->PSSetShaderResources(0, StateGuard::kSrvSlots, none);
    }

    ctx->OMSetRenderTargets(1, &rtv, useDepth ? dsv : nullptr);

    // Verify rather than assume. OMGetRenderTargets reports what the runtime
    // actually kept, so a dropped DSV shows up as a fact instead of being
    // inferred from a player who refuses to hide.
    if (useDepth && OcclusionReportPending())
    {
        ID3D11RenderTargetView* gotRtv = nullptr;
        ID3D11DepthStencilView* gotDsv = nullptr;
        ctx->OMGetRenderTargets(1, &gotRtv, &gotDsv);
        AIMP_INFO("  after binding: rtv=%p (wanted %p)  dsv=%p (wanted %p)%s",
                  gotRtv, rtv, gotDsv, dsv,
                  gotDsv == dsv ? "" : "   <- DEPTH BUFFER WAS REJECTED");
        if (gotRtv) gotRtv->Release();
        if (gotDsv) gotDsv->Release();
    }

    if (useDepth)
        ctx->OMSetDepthStencilState(Config::Get().depthFunc == "greater"
                                        ? m_impl->depthOnReversed : m_impl->depthOn, 0);
    else
        ctx->OMSetDepthStencilState(m_impl->noDepth, 0);
    ctx->RSSetState(m_impl->raster);
    const FLOAT bf[4] = {0, 0, 0, 0};
    ctx->OMSetBlendState(hdrTarget ? m_impl->blendOpaque : m_impl->blend, bf, 0xFFFFFFFF);
    ctx->IASetInputLayout(m_impl->layout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_impl->vs, nullptr, 0);
    ctx->PSSetShader(m_impl->ps, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &m_impl->cb);
    ctx->PSSetConstantBuffers(0, 1, &m_impl->cb);

    const float hdrRange = D3D11HdrEncodeScale();
    const bool  encodeHdr = hdrTarget && Config::Get().hdrEncode && hdrRange > 0.01f;

    // Manual occlusion against our own copy of the scene depth. This is what
    // makes drawing over the finished frame viable: the comparison no longer
    // depends on the game's depth buffer still being bound, so we are free to
    // draw somewhere with no RGBM encoding and no temporal AA.
    const bool manualDepth = !hdrTarget && Config::Get().occlude && DepthCaptureFresh();
    // Per draw: the partner locator never tests the captured depth.
    bool depthTest = manualDepth, plain = false;
    if (manualDepth)
    {
        ID3D11ShaderResourceView* srv = DepthCaptureSRV();
        ctx->PSSetShaderResources(0, 1, &srv);
    }

    // Size of what we are drawing into, so the shader can map its pixel
    // position onto the captured depth if the two differ.
    float targetW = static_cast<float>(DepthCaptureWidth());
    float targetH = static_cast<float>(DepthCaptureHeight());
    {
        ID3D11Resource* r = nullptr;
        if (rtv) rtv->GetResource(&r);
        if (r)
        {
            D3D11_RESOURCE_DIMENSION d = D3D11_RESOURCE_DIMENSION_UNKNOWN;
            r->GetType(&d);
            if (d == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
            {
                D3D11_TEXTURE2D_DESC td = {};
                static_cast<ID3D11Texture2D*>(r)->GetDesc(&td);
                targetW = static_cast<float>(td.Width);
                targetH = static_cast<float>(td.Height);
            }
            r->Release();
        }
    }

    const float reversed = (Config::Get().depthFunc == "greater") ? 1.0f : 0.0f;

    auto setConstants = [&](const glm::mat4& model, const glm::vec4& colour) -> bool {
        D3D11_MAPPED_SUBRESOURCE ms = {};
        if (FAILED(ctx->Map(m_impl->cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        CbAimp* c = static_cast<CbAimp*>(ms.pData);
        c->viewProj = viewProj;
        c->model    = model;
        c->color    = colour;
        c->hdr      = glm::vec4(hdrRange, plain ? -1.0f : encodeHdr ? 1.0f : 0.0f,
                                depthTest ? 1.0f : 0.0f, reversed);
        c->depthSize = glm::vec4(static_cast<float>(DepthCaptureWidth()),
                                 static_cast<float>(DepthCaptureHeight()),
                                 targetW, targetH);
        ctx->Unmap(m_impl->cb, 0);
        return true;
    };

    auto drawBox = [&](const glm::vec3& centre, const glm::vec3& halfExtents,
                       const glm::vec4& colour) {
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), centre) *
                                glm::scale(glm::mat4(1.0f), halfExtents);
        if (!setConstants(model, colour)) return;
        const UINT stride = sizeof(Vertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &m_impl->vb, &stride, &offset);
        ctx->Draw(m_impl->vertexCount, 0);
    };

    // Draws the extracted character model standing at `feet`, turned to `yaw`.
    //
    // The extra half turn is not a fudge. CATHODE authors characters facing
    // -Z -- the face, glasses and eyes all sit at negative Z in the extracted
    // bounds -- while our yaw is measured from +Z, because it comes from
    // atan2(fwd.x, fwd.z) over the camera's forward vector. Without the pi the
    // model stands with its back to whatever the player is looking at.
    constexpr float kModelFacesNegZ = 3.14159265f;
    auto drawCharacter = [&](const glm::vec3& feet, float yaw, const glm::vec4& colour) {
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), feet) *
                                glm::rotate(glm::mat4(1.0f), yaw + kModelFacesNegZ,
                                            glm::vec3(0.0f, 1.0f, 0.0f));
        if (!setConstants(model, colour)) return;
        const UINT stride = sizeof(Vertex), offset = 0;
        ID3D11Buffer* vb = m_impl->playerMesh.VertexBuffer();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(m_impl->playerMesh.IndexBuffer(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(m_impl->playerMesh.IndexCount(), 0, 0);
    };

    // --- calibration marker -------------------------------------------------
    // Drawn 2m in front of the local camera. If the ViewProj convention is
    // right it sits dead centre of the screen; if it is missing or smeared,
    // flip `transpose_viewproj` in aimp.ini. This is how we verify the matrix
    // layout empirically instead of guessing at HLSL packing rules.
    if (players && Config::Get().drawCalibrationMarker)
    {
        const PlayerPose local = GameState::Get().LocalPose();
        const glm::vec3 fwd{ std::sin(local.yaw) * std::cos(local.pitch),
                             std::sin(local.pitch),
                             std::cos(local.yaw) * std::cos(local.pitch) };
        drawBox(local.position + fwd * 2.0f, glm::vec3(0.10f), glm::vec4(1.0f, 0.2f, 0.1f, 0.9f));
    }

    // --- remote players -----------------------------------------------------
    // Replayed slightly in the past and interpolated, so 20 Hz snapshots do not
    // show up as visible stepping at render rate.
    const double now = NowSeconds();
    const std::vector<RemotePlayer> remotes = GameState::Get().RemotesInterpolated(now, Config::Get().interpDelay);
    for (const RemotePlayer& r : remotes)
    {
        if (!players) break;
        if (!r.active || !r.hasPose || (!r.synthetic && (r.id==CharacterSpawnBoundPeer()||r.id==PlayerChannelBoundPeer()))) continue;

        if (r.IsNpcMarker()) {
            if (Config::Get().showCharacters)
                drawBox(r.pose.position + glm::vec3(0.0f, 0.55f, 0.0f),
                        glm::vec3(0.08f), glm::vec4(0.1f, 0.9f, 0.3f, 1.0f));
            continue; // A marker must never masquerade as an engine character.
        }

        // Replicated position is the eye; the model stands on the ground below.
        const glm::vec3 eye = r.pose.position;
        // Alpha is real opacity again now that we draw over the finished frame.
        // While we were writing into the scene pass it was being read as an
        // RGBM brightness multiplier, so these values did something entirely
        // different -- and the residual see-through look was this literal all
        // along, hiding behind that misinterpretation.
        const float alpha = Config::Get().playerAlpha;
        const glm::vec4 bodyColour = r.synthetic ? glm::vec4(1.0f, 0.55f, 0.1f, alpha)
                                                 : glm::vec4(0.55f, 0.80f, 0.95f, alpha);

        if (m_impl->playerMesh.Valid())
        {
            const glm::vec3 feet = eye - glm::vec3(0.0f, m_impl->playerMesh.EyeHeight(), 0.0f);
            drawCharacter(feet, r.pose.yaw, bodyColour);
        }
        else
        {
            // Fallback figure when no model file is installed. Torso and head
            // meet exactly at eye-0.26 so it reads as one piece.
            drawBox(eye - glm::vec3(0.0f, 0.88f, 0.0f), glm::vec3(0.22f, 0.62f, 0.16f), bodyColour);
            drawBox(eye - glm::vec3(0.0f, 0.11f, 0.0f), glm::vec3(0.13f, 0.15f, 0.13f), bodyColour);

            const glm::vec3 fwd{ std::sin(r.pose.yaw) * std::cos(r.pose.pitch),
                                 std::sin(r.pose.pitch),
                                 std::cos(r.pose.yaw) * std::cos(r.pose.pitch) };
            drawBox(eye - glm::vec3(0.0f, 0.11f, 0.0f) + fwd * 0.15f, glm::vec3(0.05f),
                    glm::vec4(1.0f, 1.0f, 1.0f, 0.9f));
        }
    }

    // --- partner locator ([render] partner_marker) ----------------------------
    // The bound partner is the native copy, skipped above. This is only a small,
    // faint diamond above its replicated eye position, facing the camera, drawn
    // without any depth test so it shows through walls (render/partner_marker.h).
    if (partner)
    {
        const uint64_t channelPeer = PlayerChannelBoundPeer(), spawnPeer = CharacterSpawnBoundPeer();
        const uint64_t bound = channelPeer ? channelPeer : spawnPeer;
        const RemotePlayer* mate = nullptr;
        for (const RemotePlayer& r : remotes)
            if (r.active && r.hasPose && !r.synthetic && r.id &&
                (r.id == channelPeer || r.id == spawnPeer)) { mate = &r; break; }
        const PlayerPose local = GameState::Get().LocalPose();
        const float distance = mate ? glm::length(mate->pose.position - local.position) : -1.0f;
        partner_marker::Settings settings;
        settings.enabled = true;
        settings.minM = Config::Get().partnerMarkerMinM;
        settings.alpha = Config::Get().partnerMarkerAlpha;
        const partner_marker::Decision d = partner_marker::Decide(settings, mate != nullptr, true, distance);
        PartnerRecord(d.skip, bound, mate ? mate->id : 0, distance, &d);
        if (d.draw)
        {
            const glm::vec3 at = mate->pose.position + glm::vec3(0.0f, partner_marker::LiftM, 0.0f);
            const float faceYaw = std::atan2(local.position.x - at.x, local.position.z - at.z);
            const glm::mat4 model = glm::translate(glm::mat4(1.0f), at) *
                                    glm::rotate(glm::mat4(1.0f), faceYaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
                                    glm::rotate(glm::mat4(1.0f), 0.78539816f, glm::vec3(0.0f, 0.0f, 1.0f)) *
                                    glm::scale(glm::mat4(1.0f), glm::vec3(d.halfM, d.halfM, d.halfM * 0.25f));
            ctx->OMSetDepthStencilState(m_impl->noDepth, 0);
            ctx->OMSetBlendState(m_impl->blend, bf, 0xFFFFFFFF);
            depthTest = false;
            if (setConstants(model, glm::vec4(0.78f, 0.86f, 0.90f, d.alpha)))
            {
                const UINT stride = sizeof(Vertex), offset = 0;
                ctx->IASetVertexBuffers(0, 1, &m_impl->vb, &stride, &offset);
                ctx->Draw(m_impl->vertexCount, 0);
            }
        }
    }

    // --- what a player marked for both ([net] ping, net/ping.h) ----------------
    // A small diamond at the spot and, under it, how many metres away it is, in seven-segment digits made of the same box; through walls.
    ping::Shown pings[2];
    const unsigned marked = hdrTarget ? 0u : PingShown(pings);
    if (marked)
    {
        const PlayerPose local = GameState::Get().LocalPose();
        ctx->OMSetDepthStencilState(m_impl->noDepth, 0);
        ctx->OMSetBlendState(m_impl->blend, bf, 0xFFFFFFFF);
        depthTest = false; plain = true;
        const UINT stride = sizeof(Vertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &m_impl->vb, &stride, &offset);
        for (unsigned i = 0; i < marked; ++i)
        {
            const ping::Shown& p = pings[i];
            const glm::vec3 at(p.at[0], p.at[1], p.at[2]);
            const float distance = glm::length(at - local.position);
            if (!(distance > 0.2f) || !std::isfinite(distance)) continue;
            const float unit = distance * 0.0135f;          // the same size on the screen near and far
            const glm::vec4 colour(((p.color >> 16) & 255) / 255.0f, ((p.color >> 8) & 255) / 255.0f, (p.color & 255) / 255.0f, 0.92f * p.alpha);
            const glm::mat4 plane = glm::translate(glm::mat4(1.0f), at) *
                                    glm::rotate(glm::mat4(1.0f), std::atan2(at.x - local.position.x, at.z - local.position.z), glm::vec3(0.0f, 1.0f, 0.0f));
            const auto box = [&](float x, float y, float hx, float hy, float turn) {
                const glm::mat4 model = plane * glm::translate(glm::mat4(1.0f), glm::vec3(x * unit, y * unit, 0.0f)) *
                                        glm::rotate(glm::mat4(1.0f), turn, glm::vec3(0.0f, 0.0f, 1.0f)) *
                                        glm::scale(glm::mat4(1.0f), glm::vec3(hx * unit, hy * unit, 0.1f * unit));
                if (setConstants(model, colour)) ctx->Draw(m_impl->vertexCount, 0);
            };
            // An enemy: the outline of a diamond around it; a place: a small full one.
            if (p.enemy)
                for (int side = 0; side < 4; ++side)
                {
                    const float sx = side & 1 ? 1.0f : -1.0f, sy = side & 2 ? 1.0f : -1.0f;
                    box(sx * 1.1f, sy * 1.1f, 1.65f, 0.24f, -sx * sy * 0.78539816f);
                }
            else box(0.0f, 0.0f, 0.75f, 0.75f, 0.78539816f);
            char digits[8];
            const int n = _snprintf_s(digits, sizeof(digits), _TRUNCATE, "%d", static_cast<int>(distance + 0.5f));
            const float step = 1.25f, y0 = -3.9f;
            for (int k = 0; k < n; ++k)
            {
                const uint8_t s = ping::Segments(static_cast<unsigned>(digits[k] - '0'));
                const float x0 = (k - (n - 1) * 0.5f) * step;
                if (s & 1) box(x0, y0 + 0.9f, 0.42f, 0.15f, 0.0f);
                if (s & 2) box(x0 - 0.42f, y0 + 0.45f, 0.15f, 0.42f, 0.0f);
                if (s & 4) box(x0 + 0.42f, y0 + 0.45f, 0.15f, 0.42f, 0.0f);
                if (s & 8) box(x0, y0, 0.42f, 0.15f, 0.0f);
                if (s & 16) box(x0 - 0.42f, y0 - 0.45f, 0.15f, 0.42f, 0.0f);
                if (s & 32) box(x0 + 0.42f, y0 - 0.45f, 0.15f, 0.42f, 0.0f);
                if (s & 64) box(x0, y0 - 0.9f, 0.42f, 0.15f, 0.0f);
            }
        }
    }
}

std::string PartnerMarkerJson()
{
    PartnerMarkerStats s;
    {
        std::lock_guard<std::mutex> lock(g_partnerMutex);
        s = g_partner;
    }
    const Config& c = Config::Get();
    std::ostringstream o;
    o << "{\"enabled\":" << (c.partnerMarker ? "true" : "false")
      << ",\"minM\":" << c.partnerMarkerMinM << ",\"alphaMax\":" << c.partnerMarkerAlpha
      << ",\"evaluated\":" << s.evaluated << ",\"drawn\":" << s.drawn << ",\"near\":" << s.nearSkips
      << ",\"noPartner\":" << s.noPartner << ",\"noCamera\":" << s.noCamera << ",\"unavailable\":" << s.unavailable
      << ",\"boundPeer\":\"" << s.boundPeer << "\",\"markedPeer\":\"" << s.markedPeer << "\""
      << ",\"lastDistanceM\":" << s.lastDistance << ",\"lastAlpha\":" << s.lastAlpha << ",\"lastHalfM\":" << s.lastHalf
      << ",\"last\":\"" << s.last << "\"}";
    return o.str();
}

// ---------------------------------------------------------------------------
// Deferred draw: our characters become part of the game's geometry pass.
//
// Everything that made the in-scene overlay path miserable stops applying here.
// We are not compositing a colour into a finished image, we are describing a
// surface -- albedo, normal, material -- and letting the engine light it. So
// there is no HDR encoding to match, no blending to reason about, and temporal
// AA works FOR us because we write depth like everything else does.
// ---------------------------------------------------------------------------
void DebugRenderer::DrawPlayersGBuffer(ID3D11DeviceContext* ctx,
                                       ID3D11RenderTargetView* const* rtvs, unsigned count,
                                       ID3D11DepthStencilView* dsv)
{
    glm::mat4 viewProj = GameState::Get().ViewProj();
    if (Config::Get().transposeViewProj)
        viewProj = glm::transpose(viewProj);

    StateGuard guard(ctx);

    ctx->OMSetRenderTargets(count, rtvs, dsv);
    ctx->OMSetDepthStencilState(m_impl->depthWrite, 0);
    ctx->RSSetState(m_impl->raster);
    const FLOAT bf[4] = {0, 0, 0, 0};
    ctx->OMSetBlendState(m_impl->blendOpaque, bf, 0xFFFFFFFF);
    ctx->IASetInputLayout(m_impl->layout);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_impl->vs, nullptr, 0);
    ctx->PSSetShader(m_impl->psGBuffer, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &m_impl->cb);
    ctx->PSSetConstantBuffers(0, 1, &m_impl->cb);

    const Config& cfg = Config::Get();

    auto setConstants = [&](const glm::mat4& model, const glm::vec4& colour) -> bool {
        D3D11_MAPPED_SUBRESOURCE ms = {};
        if (FAILED(ctx->Map(m_impl->cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        CbAimp* c = static_cast<CbAimp*>(ms.pData);
        c->viewProj  = viewProj;
        c->model     = model;
        c->color     = colour;
        c->hdr       = glm::vec4(0.0f);
        c->depthSize = glm::vec4(0.0f);
        // Modal values measured from a real frame's rt3, so our surface responds
        // to light the way the room around it does rather than to invented
        // constants. Overridable from the ini while tuning.
        c->material  = glm::vec4(cfg.gbufSpecular, cfg.gbufRoughness, 1.0f, cfg.gbufMatAlpha);
        c->gbufNormal = glm::vec4(1.0f, 1.0f, 0.0f, cfg.gbufViewSpaceNormals ? 1.0f : 0.0f);
        c->gbufEmissiveA = glm::vec4(cfg.gbufEmissiveAlpha, 0.0f, 0.0f, 0.0f);
        ctx->Unmap(m_impl->cb, 0);
        return true;
    };

    constexpr float kModelFacesNegZ = 3.14159265f;
    auto drawCharacter = [&](const glm::vec3& feet, float yaw, const glm::vec4& colour) {
        const glm::mat4 model =
            glm::translate(glm::mat4(1.0f), feet) *
            glm::rotate(glm::mat4(1.0f), yaw + kModelFacesNegZ, glm::vec3(0, 1, 0));
        if (!setConstants(model, colour)) return;
        const UINT stride = sizeof(Vertex), offset = 0;
        ID3D11Buffer* vb = m_impl->playerMesh.VertexBuffer();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(m_impl->playerMesh.IndexBuffer(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(m_impl->playerMesh.IndexCount(), 0, 0);
    };

    auto drawBox = [&](const glm::vec3& centre, const glm::vec3& halfExtents,
                       const glm::vec4& colour) {
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), centre) *
                                glm::scale(glm::mat4(1.0f), halfExtents);
        if (!setConstants(model, colour)) return;
        const UINT stride = sizeof(Vertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &m_impl->vb, &stride, &offset);
        ctx->Draw(m_impl->vertexCount, 0);
    };

    const double now = NowSeconds();
    for (const RemotePlayer& r : GameState::Get().RemotesInterpolated(now, cfg.interpDelay))
    {
        if (!r.active || !r.hasPose || (!r.synthetic && (r.id==CharacterSpawnBoundPeer()||r.id==PlayerChannelBoundPeer()))) continue;
        if (r.IsNpcMarker()) {
            if (cfg.showCharacters)
                drawBox(r.pose.position + glm::vec3(0.0f, 0.55f, 0.0f),
                        glm::vec3(0.08f), glm::vec4(0.1f, 0.9f, 0.3f, 1.0f));
            continue;
        }
        const glm::vec3 eye = r.pose.position;
        // Albedo only -- the lighting pass supplies brightness, so these are
        // base colours, not final ones. Alpha is unused on this path.
        const glm::vec4 bodyColour = r.synthetic ? glm::vec4(0.62f, 0.34f, 0.10f, 1.0f)
                                                 : glm::vec4(0.42f, 0.46f, 0.52f, 1.0f);

        if (m_impl->playerMesh.Valid())
        {
            const glm::vec3 feet = eye - glm::vec3(0.0f, m_impl->playerMesh.EyeHeight(), 0.0f);
            drawCharacter(feet, r.pose.yaw, bodyColour);
        }
        else
        {
            drawBox(eye - glm::vec3(0.0f, 0.88f, 0.0f), glm::vec3(0.22f, 0.62f, 0.16f), bodyColour);
            drawBox(eye - glm::vec3(0.0f, 0.11f, 0.0f), glm::vec3(0.13f, 0.15f, 0.13f), bodyColour);
        }
    }
}

} // namespace aimp
