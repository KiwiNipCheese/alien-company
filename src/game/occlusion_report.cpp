#include "game/occlusion_report.h"

#include "core/config.h"
#include "core/log.h"
#include "game/depth_probe.h"
#include "game/game_state.h"

#include <windows.h>
#include <d3d11.h>
#include <glm/gtc/matrix_transform.hpp>

namespace aimp {
namespace {

// Two-stage arming, for the third time in this file set: a hotkey read at the
// top of Present sets the request, and the frame it wants to observe has not
// started yet. Clearing in the same call means never observing anything.
bool g_pending = false;
bool g_active  = false;
bool g_reportedThisFrame = false;

// Reproduces `mul(float4(world, 1.0f), gViewProj)` from the vertex shader.
//
// That is HLSL's row-vector product, and the matrix reaches the shader as a
// raw glm::mat4 memcpy into a cbuffer, which HLSL reads column-major. The two
// conventions compose to a transpose, so the CPU-side equivalent of what the
// GPU computes is transpose(M) * v. Getting this wrong would make the report
// disagree with the picture on screen, which is worse than no report at all.
glm::vec4 ShaderTransform(const glm::mat4& viewProj, const glm::vec3& world)
{
    return glm::transpose(viewProj) * glm::vec4(world, 1.0f);
}

} // namespace

void OcclusionReportRequest() { g_pending = true; }
bool OcclusionReportPending() { return g_active; }
void OcclusionReportEndFrame()
{
    if (g_active) { g_active = false; g_reportedThisFrame = false; }
    else if (g_pending) { g_pending = false; g_active = true; g_reportedThisFrame = false; }
}

void OcclusionReportMissed(bool sceneRenderEnabled, bool cameraValid,
                           bool haveSceneTargets, bool drewInScene)
{
    if (!g_active || g_reportedThisFrame) return;
    g_reportedThisFrame = true;

    AIMP_WARN("=== occlusion report: the scene-pass draw did NOT run this frame ===");
    AIMP_WARN("  scene_render=%d  camera_valid=%d  scene targets captured=%d  drew in scene=%d",
              sceneRenderEnabled, cameraValid, haveSceneTargets, drewInScene);
    AIMP_WARN("  so players were drawn at Present, against no depth buffer at all.");
    AIMP_WARN("  That draws over everything by construction -- no depth_func can fix it.");
}

void OcclusionReportRun(ID3D11Device* device, ID3D11DeviceContext* ctx,
                        ID3D11DepthStencilView* dsv, int changeIndex,
                        bool viewsCompatible)
{
    if (!g_active || g_reportedThisFrame) return;
    if (!device || !ctx) return;
    g_reportedThisFrame = true;

    const Config& cfg = Config::Get();
    AIMP_INFO("=== occlusion report: scene pass, RT change %d ===", changeIndex);
    AIMP_INFO("  occlude=%d  depth_func=%s  views_compatible=%d  dsv=%p",
              cfg.occlude, cfg.depthFunc.c_str(), viewsCompatible, dsv);

    if (!dsv)
    {
        AIMP_WARN("  no depth buffer at the injection point -- nothing to test against.");
        return;
    }

    // --- read back the depth surface -------------------------------------
    ID3D11Resource* res = nullptr;
    dsv->GetResource(&res);
    if (!res) { AIMP_ERR("  DSV has no resource"); return; }

    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) { res->Release(); return; }

    ID3D11Texture2D* tex = static_cast<ID3D11Texture2D*>(res);
    D3D11_TEXTURE2D_DESC desc = {};
    tex->GetDesc(&desc);
    if (desc.SampleDesc.Count > 1)
    {
        AIMP_WARN("  depth target is multisampled -- cannot read back directly");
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
        staging->Release(); res->Release();
        return;
    }

    const int      bpp  = DepthBytesPerPixel(desc.Format);
    const uint8_t* base = static_cast<const uint8_t*>(m.pData);
    auto depthAt = [&](int x, int y) -> float {
        if (x < 0 || y < 0 || x >= (int)desc.Width || y >= (int)desc.Height) return -1.0f;
        return DepthDecode(desc.Format, base + y * m.RowPitch + x * bpp);
    };

    // --- where would we put each character, and how deep? -----------------
    glm::mat4 viewProj = GameState::Get().ViewProj();
    if (cfg.transposeViewProj) viewProj = glm::transpose(viewProj);

    const PlayerPose local = GameState::Get().LocalPose();
    AIMP_INFO("  camera at (%.1f %.1f %.1f)  depth target %ux%u",
              local.position.x, local.position.y, local.position.z,
              desc.Width, desc.Height);

    auto describe = [&](const char* who, const glm::vec3& world) {
        const glm::vec4 clip = ShaderTransform(viewProj, world);
        if (clip.w <= 0.0f)
        {
            AIMP_WARN("  %-10s at (%.1f %.1f %.1f): w=%.3f <= 0, behind the camera",
                      who, world.x, world.y, world.z, clip.w);
            return;
        }
        const float ndcX = clip.x / clip.w;
        const float ndcY = clip.y / clip.w;
        const float ourZ = clip.z / clip.w;
        const int   px   = (int)((ndcX * 0.5f + 0.5f) * desc.Width);
        const int   py   = (int)((1.0f - (ndcY * 0.5f + 0.5f)) * desc.Height);
        const float game = depthAt(px, py);

        AIMP_INFO("  %-10s world (%.1f %.1f %.1f)  screen (%d,%d)  our z %.5f  game z %.5f",
                  who, world.x, world.y, world.z, px, py, ourZ, game);

        if (game < 0.0f)
        {
            AIMP_WARN("    off-screen or undecodable depth -- no verdict");
            return;
        }
        // The whole question in one line: with LESS we are visible when our z
        // is smaller, with GREATER when it is larger. Reporting both removes
        // the guesswork about which setting would have worked.
        AIMP_INFO("    LESS would %s   GREATER would %s   (configured: %s)",
                  ourZ < game ? "DRAW" : "hide",
                  ourZ > game ? "DRAW" : "hide",
                  cfg.depthFunc.c_str());
        // If our z is nowhere near the range the game writes, the comparison is
        // meaningless whichever way round it goes.
        if (ourZ < 0.0f || ourZ > 1.0f)
            AIMP_ERR("    our z is OUTSIDE [0,1] -- it would be clipped, not tested. "
                     "The ViewProj we lifted does not share the game's depth mapping.");
    };

    // The dummy is the useful subject: it stands at a known distance directly
    // ahead, so a wall between it and the camera is easy to arrange on purpose.
    const auto remotes = GameState::Get().Remotes();
    if (remotes.empty())
        AIMP_WARN("  no characters present -- enable the dummy (F10) and report again");
    for (const auto& r : remotes)
        describe(r.synthetic ? "dummy" : r.name, r.pose.position);

    // A reference point straight ahead at the dummy distance, independent of
    // the replication path, so a bad pose cannot masquerade as a depth problem.
    // Dummy now sits to the right, away from the engine-spawn comparison.
    const glm::vec3 fwd{ sinf(local.yaw), 0.0f, cosf(local.yaw) };
    const glm::vec3 right{ cosf(local.yaw), 0.0f, -sinf(local.yaw) };
    describe("ref-ahead", local.position + fwd * cfg.dummyDistance);
    describe("ref-dummy", local.position + fwd * cfg.dummyDistance + right * cfg.dummySideOffset);

    const float centre = depthAt(desc.Width / 2, desc.Height / 2);
    AIMP_INFO("  depth at screen centre: %.5f", centre);

    ctx->Unmap(staging, 0);
    staging->Release();
    res->Release();
}

} // namespace aimp
