#include "game/d3d11_hooks.h"

#include "core/window_watch.h"
#include "core/hooks.h"
#include "core/twin.h"
#include "game/copy_steps.h"
#include "game/alien_steps.h"
#include "game/engine_clock.h"
#include "core/frame_cost.h"
#include "core/config.h"
#include "core/hotkeys.h"
#include "core/log.h"
#include "game/bone_scan.h"
#include "game/constant_buffers.h"
#include "game/depth_capture.h"
#include "game/depth_probe.h"
#include "game/entity_probe.h"
#include "game/character_spawn_trace.h"
#include "game/character_spawn.h"
#include "game/agent_control.h"
#include "game/game_state.h"
#include "game/gbuffer_dump.h"
#include "game/occlusion_report.h"
#include "game/save_probe.h"
#include "game/skin_probe.h"
#include "game/write_watch.h"
#include "game/full_player_ownership.h"
#include "net/session.h"
#include "net/ping.h"
#include "game/player_keys.h"
#include "render/debug_renderer.h"
#include "render/dark_frame.h"
#include "render/hud_notice.h"

#include <windows.h>
#include "core/startup_trace.h"
#include <d3d11.h>
#include <dxgi.h>
#include <glm/glm.hpp>
#include <atomic>
#include <mutex>

namespace aimp {
namespace {

// --- vtable slots, confirmed against Alias Isolation vtables.h -------------
constexpr int kSwapChain_Present       = 8;
constexpr int kSwapChain_ResizeBuffers = 13;
constexpr int kContext_Map             = 14;
constexpr int kContext_Unmap           = 15;
constexpr int kContext_OMSetRenderTargets = 33;
constexpr int kContext_UpdateSubresource  = 48;
constexpr int kContext_DrawIndexed        = 12;

using PFN_D3D11CreateDeviceAndSwapChain = HRESULT(WINAPI*)(
    IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
    const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*,
    ID3D11DeviceContext**);

using PFN_Present       = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using PFN_ResizeBuffers = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using PFN_Map           = HRESULT(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT,
                                                      D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE*);
using PFN_Unmap         = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT);
using PFN_OMSetRenderTargets = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT,
                                                        ID3D11RenderTargetView* const*,
                                                        ID3D11DepthStencilView*);
using PFN_UpdateSubresource = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*,
                                                       UINT, const D3D11_BOX*, const void*,
                                                       UINT, UINT);
using PFN_DrawIndexed = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);

PFN_D3D11CreateDeviceAndSwapChain g_origCreate  = nullptr;
PFN_Present                       g_origPresent = nullptr;
PFN_ResizeBuffers                 g_origResize  = nullptr;
PFN_Map                           g_origMap     = nullptr;
PFN_Unmap                         g_origUnmap   = nullptr;
PFN_OMSetRenderTargets            g_origOMSetRT = nullptr;
PFN_UpdateSubresource             g_origUpdateSub = nullptr;
PFN_DrawIndexed                   g_origDrawIndexed = nullptr;

// Whether the geometry pass is currently bound. Character skinning happens
// there, so it is the only place worth inspecting vertex-stage bindings.
bool g_inGBufferPass = false;

ID3D11Device*        g_device  = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain*      g_swap    = nullptr;
HWND                 g_hwnd    = nullptr;
std::atomic<bool>    g_hooked{false};
std::mutex g_attachMutex;
bool g_attachAttempted=false;
void HookDeviceObjects(IDXGISwapChain*,ID3D11Device*,ID3D11DeviceContext*);

// The candidate CbDefaultXSC mapping for the current Map/Unmap pair. The game
// maps this buffer many times per frame (main view, shadow views, reflections),
// so we validate on Unmap rather than trusting the first one we see.
ID3D11Resource* g_mappedResource = nullptr;
void*           g_mappedData     = nullptr;

// Any buffer currently mapped, with its size -- so the skinning probe can read
// what the game writes without copying anything.
// A single slot lost most writes: the game maps several buffers at once from
// more than one thread, and whichever Map came last won. Eight slots keyed by
// resource is enough to see every write through to its Unmap.
struct MappedSlot { ID3D11Resource* res; void* data; uint32_t size; };
MappedSlot g_mappedSlots[8] = {};

// CbDefaultPSC. Identified from the packoffsets in Alias Isolation's decompiled
// shaders: HDR_EncodeScale sits at register c40 and Spotlight0_ReverseZPerspective
// at c69, so the buffer runs to at least c72 -- which makes it the 1328-byte one.
// It carries the two constants we need: how the game encodes HDR colour (our
// characters currently bloom yellow because we write plain linear colour into an
// RGBM target) and whether its depth range is reversed.
constexpr uint32_t kPscByteWidth       = 1328;
constexpr uint32_t kPscHdrEncodeScale  = 40 * 16;   // c40
constexpr uint32_t kPscReverseZ        = 69 * 16;   // c69
ID3D11Resource* g_pscResource = nullptr;
void*           g_pscData     = nullptr;
float g_hdrEncodeScale[4] = {0, 0, 0, 0};
float g_reverseZ[4]       = {0, 0, 0, 0};
bool  g_pscSeen = false;

// The game's own depth buffer for the main view, so remote players can be
// occluded by real geometry instead of floating over everything.
ID3D11DepthStencilView* g_gameDSV = nullptr;
UINT g_backBufferW = 0, g_backBufferH = 0;

// The colour+depth pair the game uses for its main scene pass. Remembered so we
// can draw into it at the moment the game moves on to post-processing, while
// the depth buffer still holds the scene.
ID3D11RenderTargetView* g_sceneRTV = nullptr;
ID3D11DepthStencilView* g_sceneDSV = nullptr;

// Whatever is bound right now, so we can draw into it just before the game
// swaps it out -- at that instant its depth buffer is still populated.
//
// These MUST hold references. The game creates and destroys views constantly;
// keeping raw pointers means that by the time we draw, the view may already be
// freed. Sweeping injection points with unreferenced pointers crashed the game
// at whichever index happened to land on a released view.
ID3D11RenderTargetView* g_curRTV = nullptr;
ID3D11DepthStencilView* g_curDSV = nullptr;

// The whole currently bound colour set. A deferred G-buffer binds four or five
// targets at once, and dumping it means holding on to all of them until the
// moment they are swapped out -- at which point they hold a finished pass.
constexpr int kMaxBoundRTVs = 8;
ID3D11RenderTargetView* g_curRTVs[kMaxBoundRTVs] = {};
unsigned g_curRTVCount = 0;

template <typename T>
void Retain(T*& slot, T* value)
{
    if (slot == value) return;
    if (value) value->AddRef();
    if (slot) slot->Release();
    slot = value;
}

// A render target and depth buffer can only be used together if their
// dimensions agree; mismatched ones are a device error, not a draw.
bool ViewsCompatible(ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv)
{
    if (!rtv || !dsv) return false;

    auto extent = [](ID3D11View* v, UINT& w, UINT& h) -> bool {
        ID3D11Resource* r = nullptr;
        v->GetResource(&r);
        if (!r) return false;
        D3D11_RESOURCE_DIMENSION d = D3D11_RESOURCE_DIMENSION_UNKNOWN;
        r->GetType(&d);
        bool ok = false;
        if (d == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
        {
            D3D11_TEXTURE2D_DESC td = {};
            static_cast<ID3D11Texture2D*>(r)->GetDesc(&td);
            w = td.Width; h = td.Height; ok = true;
        }
        r->Release();
        return ok;
    };

    UINT rw = 0, rh = 0, dw = 0, dh = 0;
    if (!extent(rtv, rw, rh) || !extent(dsv, dw, dh)) return false;
    return rw == dw && rh == dh;
}

// Render-target changes within the current frame. The injection point is
// chosen by index, because which one is correct is engine-specific and can
// only really be found by trying them.
int g_rtChange = 0;
int g_rtChangesLastFrame = 0;
// Two-stage: F4 sets 'pending', the next frame promotes it to 'active'.
// Setting and clearing one flag inside the same Present call meant the
// dump never survived to see a single render-target change.
ID3D11DepthStencilView* g_probed[16] = {};
int  g_probedCount = 0;

// Auto injection point. g_lastLeaveEdge accumulates during the frame;
// g_autoInjectIndex is what that measured on the frame before, and is the
// index actually used. -1 means "not measured yet, take the first edge".
int  g_lastLeaveEdge   = -1;
int  g_autoInjectIndex = -1;
// One depth grab per frame, at the chosen injection point.
bool g_grabbedThisFrame = false;
// One deferred draw per frame. The G-buffer pass is entered and left several
// times; drawing on each would stamp the character repeatedly.
bool g_drewGBufferThisFrame = false;
bool g_dumpPending = false;
bool g_dumpActive  = false;

// Our own draws call OMSetRenderTargets (directly and via the state guard),
// which would re-enter this hook and recurse.
thread_local bool t_inOurRender = false;

uint64_t g_frameCount   = 0;
uint64_t g_cameraHits   = 0;

// ---------------------------------------------------------------------------
// Pull the camera out of a mapped CbDefaultXSC, rejecting shadow/reflection
// passes.
//
// Ground truth (Alias Isolation, taa.cpp): CameraPosition is only kept in sync
// with ViewMatrix for main-viewport rendering; for shadow views the game leaves
// it stale. Reconstructing the camera position from the view matrix and
// comparing it against CameraPosition therefore identifies the real player view.
// ---------------------------------------------------------------------------
void TryExtractCamera(const CbDefaultXSC* xsc)
{
    // Planar reflections render with an identity SecondaryProj -- skip them.
    if (glm::mat3(xsc->SecondaryProj) == glm::mat3(1.0f))
        return;

    const glm::mat3 basis = glm::mat3(xsc->ViewMatrix);
    const glm::vec3 reconstructed =
        basis * glm::vec3(-xsc->ViewMatrix[0][3], -xsc->ViewMatrix[1][3], -xsc->ViewMatrix[2][3]);

    const glm::vec3 cameraPos = glm::vec3(xsc->CameraPosition);
    if (glm::length(reconstructed - cameraPos) >= 0.01f)
        return; // shadow / secondary view

    ++g_cameraHits;
    GameState::Get().SetLocalCamera(cameraPos, basis, xsc->ViewProj, xsc->Time.x);
}

HRESULT STDMETHODCALLTYPE Map_hook(ID3D11DeviceContext* ctx, ID3D11Resource* res, UINT sub,
                                   D3D11_MAP mapType, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped)
{
    const HRESULT hr = g_origMap(ctx, res, sub, mapType, flags, mapped);
    if (FAILED(hr) || !mapped || !res)
        return hr;

    // Only constant buffers exactly the size of CbDefaultXSC are candidates.
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim == D3D11_RESOURCE_DIMENSION_BUFFER)
    {
        D3D11_BUFFER_DESC desc = {};
        static_cast<ID3D11Buffer*>(res)->GetDesc(&desc);
        if ((desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) &&
            desc.ByteWidth == sizeof(CbDefaultXSC))
        {
            g_mappedResource = res;
            g_mappedData     = mapped->pData;
        }

        // Offer EVERY buffer, not only constant buffers. Skinning palettes are
        // commonly structured / shader-resource buffers, and restricting the
        // scan to constant buffers is why 18 million samples found nothing.
        if ((desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) &&
            desc.ByteWidth == kPscByteWidth)
        {
            g_pscResource = res;
            g_pscData     = mapped->pData;
        }

        // Remember whatever was just mapped, so the skinning probe can read the
        // game's own write at Unmap instead of trying to copy a bound buffer
        // mid-draw. Only one is tracked at a time, which is fine: maps are
        // short-lived and the probe matches on size anyway.
        if (SkinProbePending())
        {
            for (auto& m : g_mappedSlots)
                if (!m.res) { m = { res, mapped->pData, desc.ByteWidth }; break; }
        }

        BoneScanOnBufferMapped(desc.ByteWidth, mapped->pData, desc.BindFlags, 1);
    }
    return hr;
}

void STDMETHODCALLTYPE Unmap_hook(ID3D11DeviceContext* ctx, ID3D11Resource* res, UINT sub)
{
    // Read the buffer while it is still mapped -- after Unmap the pointer dies.
    if (res && res == g_mappedResource && g_mappedData)
    {
        TryExtractCamera(static_cast<const CbDefaultXSC*>(g_mappedData));
        g_mappedResource = nullptr;
        g_mappedData     = nullptr;
    }

    for (auto& m : g_mappedSlots)
        if (res && m.res == res)
        {
            SkinProbeOnUnmap(m.res, m.data, m.size);
            m = {};
            break;
        }

    if (res && res == g_pscResource && g_pscData)
    {
        const uint8_t* b = static_cast<const uint8_t*>(g_pscData);
        memcpy(g_hdrEncodeScale, b + kPscHdrEncodeScale, sizeof(g_hdrEncodeScale));
        memcpy(g_reverseZ,       b + kPscReverseZ,       sizeof(g_reverseZ));
        g_pscSeen = true;
        g_pscResource = nullptr;
        g_pscData     = nullptr;
    }
    g_origUnmap(ctx, res, sub);
}

// True for the formats the game uses when a depth surface must also be
// readable as a shader resource.
//
// This is the discriminator for the real scene depth. Matching the back buffer's
// resolution is NOT enough: the game keeps TWO 1920x1080 depth buffers, and a
// readback (F2) showed the D24_UNORM_S8 one is never written -- entirely zero --
// while the R24G8_TYPELESS one holds the actual scene. The scene depth is
// typeless precisely because SSAO and fog need to sample it, so the format is
// what tells them apart.
bool IsReadableDepthFormat(DXGI_FORMAT f)
{
    return f == DXGI_FORMAT_R24G8_TYPELESS ||
           f == DXGI_FORMAT_R32_TYPELESS   ||
           f == DXGI_FORMAT_R32G8X24_TYPELESS ||
           f == DXGI_FORMAT_R16_TYPELESS;
}

// Remembers the depth buffer the game uses for its main view.
//
// The game binds many depth targets per frame -- shadow cascades, reflections,
// downsampled buffers. The main one is full resolution AND typeless.
void STDMETHODCALLTYPE OMSetRenderTargets_hook(ID3D11DeviceContext* ctx, UINT numViews,
                                               ID3D11RenderTargetView* const* rtvs,
                                               ID3D11DepthStencilView* dsv)
{
    ID3D11RenderTargetView* newRtv = (numViews > 0 && rtvs) ? rtvs[0] : nullptr;

    const int thisChange = t_inOurRender ? -1 : g_rtChange;
    if (!t_inOurRender)
    {
        ++g_rtChange;

        if (g_dumpActive)
        {
            // Describes EVERY bound target, not just the first.
            //
            // The count is the whole question when asking how to light our
            // characters with the game's own shading: one colour target means
            // forward rendering, where lighting happens inline per draw and
            // there is nothing to slot into. Three or four of matching size
            // means a deferred G-buffer -- and then we can write a character
            // into it and let the engine light it with its own code, shadows,
            // fog and tonemapping included. Recording only rtvs[0] meant we
            // could never tell which of those two worlds we were in.
            auto describe = [](ID3D11View* v, char* out, size_t cap) {
                if (!v) { _snprintf_s(out, cap, _TRUNCATE, "-"); return; }
                ID3D11Resource* r = nullptr;
                v->GetResource(&r);
                if (!r) { _snprintf_s(out, cap, _TRUNCATE, "%p(?)", v); return; }
                D3D11_RESOURCE_DIMENSION d = D3D11_RESOURCE_DIMENSION_UNKNOWN;
                r->GetType(&d);
                if (d == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
                {
                    D3D11_TEXTURE2D_DESC td = {};
                    static_cast<ID3D11Texture2D*>(r)->GetDesc(&td);
                    _snprintf_s(out, cap, _TRUNCATE, "%p %ux%u f%d",
                                v, td.Width, td.Height, static_cast<int>(td.Format));
                }
                else
                {
                    _snprintf_s(out, cap, _TRUNCATE, "%p (not 2D)", v);
                }
                r->Release();
            };

            char line[512] = {};
            int used = _snprintf_s(line, sizeof(line), _TRUNCATE,
                                   "  RT change %3d: %u target(s)", thisChange, numViews);
            for (UINT i = 0; i < numViews && i < 8; ++i)
            {
                char one[128] = {};
                describe(rtvs ? rtvs[i] : nullptr, one, sizeof(one));
                used += _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE,
                                    " | rt%u %s", i, one);
            }
            char dsvDesc[128] = {};
            describe(dsv, dsvDesc, sizeof(dsvDesc));
            _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " || ds %s", dsvDesc);
            AIMP_INFO("%s", line);
        }
    }

    // Draw into the targets that are about to be replaced: at this instant the
    // depth buffer they carry is still the one the game just rendered into.
    const int wanted = Config::Get().sceneInjectIndex;

    // Auto mode fires on the edge where the game LEAVES its scene pass, which
    // needs both halves of that test: that the scene pair is bound right now,
    // and that it is being replaced. Asking only "the new targets differ from
    // the scene pair" -- which is what this used to do -- is trivially true at
    // the very first bind of every frame, so we injected at RT change 0: into
    // last frame's buffers, against last frame's depth, before this frame had
    // drawn anything, and the game then painted the whole scene over the top.
    // g_curRTV/g_curDSV still hold the currently bound pair at this point;
    // they are not updated until the tail of this function.
    const bool inScenePass = (g_curRTV == g_sceneRTV && g_curDSV == g_sceneDSV);
    const bool leavingScenePass =
        g_sceneRTV && g_sceneDSV && inScenePass &&
        (newRtv != g_sceneRTV || dsv != g_sceneDSV);

    // The game binds and unbinds the scene pair several times a frame, so
    // "leaving the scene pass" happens repeatedly and the FIRST one is too
    // early -- geometry is still to come, and the depth buffer it tests
    // against is only partly filled. The one we want is the LAST, where the
    // scene is complete and post-processing takes over.
    //
    // Which one is last cannot be known until the frame is over, so auto mode
    // uses the index measured on the PREVIOUS frame. Frame structure is stable
    // from one frame to the next, so this locks on immediately and re-locks by
    // itself if the structure changes (a cutscene, a menu, a resolution
    // change) instead of needing the scrubber.
    if (leavingScenePass) g_lastLeaveEdge = thisChange;

    const bool atChosenIndex =
        (wanted >= 0) ? (thisChange == wanted)
                      : (g_autoInjectIndex >= 0 ? (leavingScenePass && thisChange == g_autoInjectIndex)
                                                : leavingScenePass);

    // A multi-target pass is being replaced: this is the G-buffer, complete.
    //
    // Count targets that are actually BOUND, not slots offered. The game calls
    // OMSetRenderTargets(5, ...) even for its single-target passes, leaving
    // slots 1..4 null -- so a test on numViews matches almost every bind in the
    // frame and the dump fired on the swap-chain target instead.
    if (!t_inOurRender && GBufferDumpPending())
    {
        unsigned bound = 0;
        for (unsigned i = 0; i < g_curRTVCount; ++i)
            if (g_curRTVs[i]) ++bound;
        if (bound >= 3 && newRtv != g_curRTVs[0])
            GBufferDumpRun(g_device, ctx, g_curRTVs, g_curRTVCount);
    }

    // Copy the depth on EVERY leave-edge, letting the last one of the frame
    // win, rather than trying to predict which edge is last.
    //
    // Predicting it flickered: the index was carried over from the previous
    // frame, but frame structure shifts by an edge or two as shadow casters
    // and particles come and go. On a frame where it shifted, the match failed,
    // no copy was taken, and the draw fell back to no occlusion at all -- so
    // remote players popped in front of walls for isolated frames. Copying
    // unconditionally needs no prediction and is always the final scene depth.
    //
    // The copy's only reader is the developer marker renderer (DrawPlayers,
    // manual occlusion), which returns at once without [render] draw_markers.
    // The shipped and twin INIs set draw_markers=0: skip the full-resolution
    // depth CopyResource (8.3 MB per copy at 1080p, every leave-edge of every
    // frame) and its texture.
    if (!t_inOurRender && leavingScenePass && g_sceneDSV && Config::Get().drawMarkers && Config::Get().occlude &&
        GameState::Get().CameraValid())
    {
        DepthCaptureGrab(g_device, ctx, g_sceneDSV);
        g_grabbedThisFrame = true;
    }

    if (!t_inOurRender && atChosenIndex && GameState::Get().CameraValid() &&
        !DebugRenderer::Get().DrewThisFrame())
    {
        ID3D11RenderTargetView* useRtv = (wanted >= 0) ? g_curRTV : g_sceneRTV;
        ID3D11DepthStencilView* useDsv = (wanted >= 0) ? g_curDSV : g_sceneDSV;

        // Probe the very buffer we are about to test against, at the exact
        // moment we would test against it.
        if (DepthProbePending() && useDsv)
            DepthProbeRun(g_device, ctx, useDsv, "injection point");

        const bool compat = ViewsCompatible(useRtv, useDsv);

        // Reported here rather than after the draw: this is the one place that
        // knows the targets we actually chose, the change index we chose them
        // at, and whether they were usable -- and it runs whether or not the
        // draw goes ahead, so a rejected pair is visible instead of silent.
        if (OcclusionReportPending())
            OcclusionReportRun(g_device, ctx, useDsv, thisChange, compat);

        if (compat && Config::Get().sceneRender)
        {
            t_inOurRender = true;
            // Sweeping injection points means deliberately trying targets that
            // may be unusable. A bad one should skip a frame, not take the game
            // down, so the draw is contained.
            __try
            {
                DebugRenderer::Get().RenderScene(g_device, ctx, useRtv, useDsv);
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                AIMP_ERR("injection point %d faulted -- disabling scene draw. "
                         "Use PgUp/PgDn to pick a different one.", wanted);
                Config::Get().sceneRender = false;
            }
            t_inOurRender = false;
        }
    }

    // Sweep: probe every distinct depth buffer this frame, so the populated
    // one identifies itself instead of us guessing which is "the" scene depth.
    if (!t_inOurRender && dsv && DepthProbeAllPending())
    {
        // NOTE: reset from Present, not here -- g_rtChange is incremented
        // before this point so it is never 0 inside the hook.
        static int probedCount = 0;
        probedCount = g_probedCount;
        bool already = false;
        for (int i = 0; i < probedCount; ++i)
            if (g_probed[i] == dsv) { already = true; break; }
        if (!already && probedCount < 16)
        {
            g_probed[probedCount++] = dsv;
            char label[64];
            _snprintf_s(label, sizeof(label), _TRUNCATE, "dsv %p @ change %d", dsv, g_rtChange);
            DepthProbeRun(g_device, ctx, dsv, label);
        }
        g_probedCount = probedCount;
    }

    if (dsv && dsv != g_gameDSV && g_backBufferW && g_backBufferH)
    {
        ID3D11Resource* res = nullptr;
        dsv->GetResource(&res);
        if (res)
        {
            D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
            res->GetType(&dim);
            if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
            {
                D3D11_TEXTURE2D_DESC td = {};
                static_cast<ID3D11Texture2D*>(res)->GetDesc(&td);
                if (td.Width == g_backBufferW && td.Height == g_backBufferH &&
                    IsReadableDepthFormat(td.Format))
                {
                    if (g_gameDSV) g_gameDSV->Release();
                    g_gameDSV = dsv;
                    g_gameDSV->AddRef();

                    // A full-resolution, readable colour+depth pair is the scene pass.
                    if (newRtv)
                    {
                        if (g_sceneDSV != dsv)
                            AIMP_INFO("scene depth selected: dsv=%p fmt=%d %ux%u @ change %d",
                                      dsv, (int)td.Format, td.Width, td.Height, g_rtChange);
                        Retain(g_sceneRTV, newRtv);
                        Retain(g_sceneDSV, dsv);
                    }
                }
            }
            res->Release();
        }
    }
    g_origOMSetRT(ctx, numViews, rtvs, dsv);

    // Track whether the geometry pass is bound, independent of whether we draw
    // into it. Character skinning happens here, so this is the window in which
    // vertex-stage bindings are worth inspecting.
    if (!t_inOurRender)
    {
        unsigned boundNow = 0;
        for (unsigned i = 0; i < numViews && i < kMaxBoundRTVs; ++i)
            if (rtvs && rtvs[i]) ++boundNow;
        g_inGBufferPass = (boundNow >= 3 && dsv != nullptr);
    }

    // Add our characters to the G-buffer the moment the game binds it, rather
    // than trying to catch the moment it lets go.
    //
    // Two things made the leave-edge approach wrong. A frame containing
    // refractive glass fills the G-buffer in TWO runs -- changes 31..43 and
    // 89..109, same targets, same depth -- and drawing only at the first edge
    // put the character in a version of the frame that is not what ends up on
    // screen, so it vanished whenever that glass was anywhere in view. And the
    // game drives OMSetRenderTargets from two threads (166 binds from one, 89
    // from the other in a captured frame), so the "previously bound targets"
    // this relied on could be overwritten by the other thread in between.
    //
    // Looking only at the arguments we were just handed needs no history, no
    // prediction, and no cross-thread state. Drawing on every G-buffer bind is
    // cheap and self-correcting: repeats are idempotent because the depth test
    // is LESS_EQUAL against depth we wrote ourselves, and if one draw is wiped
    // by a clear that follows it, the next bind puts it back.
    // RenderGBuffer draws nothing without draw_markers; skip the per-bind view
    // and texture-description queries that only feed it.
    if (!t_inOurRender && Config::Get().gbufferRender && Config::Get().drawMarkers && rtvs && dsv &&
        GameState::Get().CameraValid())
    {
        unsigned bound = 0;
        for (unsigned i = 0; i < numViews && i < kMaxBoundRTVs; ++i)
            if (rtvs[i]) ++bound;

        if (bound >= 3 && ViewsCompatible(rtvs[0], dsv))
        {
            UINT w = 0, h = 0;
            ID3D11Resource* r = nullptr;
            rtvs[0]->GetResource(&r);
            if (r)
            {
                D3D11_RESOURCE_DIMENSION d = D3D11_RESOURCE_DIMENSION_UNKNOWN;
                r->GetType(&d);
                if (d == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
                {
                    D3D11_TEXTURE2D_DESC td = {};
                    static_cast<ID3D11Texture2D*>(r)->GetDesc(&td);
                    w = td.Width; h = td.Height;
                }
                r->Release();
            }

            if (w == g_backBufferW && h == g_backBufferH)
            {
                t_inOurRender = true;
                __try
                {
                    DebugRenderer::Get().RenderGBuffer(g_device, ctx, rtvs, bound, dsv);
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    AIMP_ERR("G-buffer draw faulted -- falling back to the overlay path");
                    Config::Get().gbufferRender = false;
                }
                t_inOurRender = false;
            }
        }
    }

    if (!t_inOurRender)
    {
        Retain(g_curRTV, newRtv);
        Retain(g_curDSV, dsv);
        for (unsigned i = 0; i < kMaxBoundRTVs; ++i)
            Retain(g_curRTVs[i], (rtvs && i < numViews) ? rtvs[i] : nullptr);
        g_curRTVCount = (numViews < kMaxBoundRTVs) ? numViews : kMaxBoundRTVs;
    }
}

void STDMETHODCALLTYPE DrawIndexed_hook(ID3D11DeviceContext* ctx, UINT indexCount,
                                        UINT startIndex, INT baseVertex)
{
    if (!t_inOurRender && SkinProbePending())
        SkinProbeOnDraw(ctx, indexCount, g_inGBufferPass);
    g_origDrawIndexed(ctx, indexCount, startIndex, baseVertex);
}

void STDMETHODCALLTYPE UpdateSubresource_hook(ID3D11DeviceContext* ctx, ID3D11Resource* res,
                                              UINT sub, const D3D11_BOX* box, const void* src,
                                              UINT rowPitch, UINT depthPitch)
{
    // Anything uploaded this way never passes through Map, so without this
    // hook an entire upload path is invisible to the scan.
    if (res && src && Config::Get().scanBoneBuffers)
    {
        D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
        res->GetType(&dim);
        if (dim == D3D11_RESOURCE_DIMENSION_BUFFER)
        {
            D3D11_BUFFER_DESC bd = {};
            static_cast<ID3D11Buffer*>(res)->GetDesc(&bd);
            BoneScanOnBufferMapped(bd.ByteWidth, src, bd.BindFlags, 2);
        }
    }
    // A palette held in a DEFAULT-usage buffer is filled here, not through
    // Map/Unmap, so it would never show up in the mapped-buffer path at all.
    if (SkinProbePending() && src && res && !box)
    {
        D3D11_RESOURCE_DIMENSION rd = D3D11_RESOURCE_DIMENSION_UNKNOWN;
        res->GetType(&rd);
        if (rd == D3D11_RESOURCE_DIMENSION_BUFFER)
        {
            D3D11_BUFFER_DESC bd = {};
            static_cast<ID3D11Buffer*>(res)->GetDesc(&bd);
            SkinProbeOnUnmap(res, src, bd.ByteWidth);
        }
    }

    g_origUpdateSub(ctx, res, sub, box, src, rowPitch, depthPitch);
}

HRESULT STDMETHODCALLTYPE Present_hook(IDXGISwapChain* swap, UINT sync, UINT flags)
{
    // Twin testbed only: frame cap, focus keep-alive, Steam save block. Inert
    // (returns at once) unless the launcher set AIMP_TWIN.
    {frame_cost::Scope cap(frame_cost::Part::Cap);twin::BeforePresent(swap);}
    if(!g_hooked.load()) {
        DXGI_SWAP_CHAIN_DESC desc={};DWORD pid=0;
        if(FAILED(swap->GetDesc(&desc)) || !desc.OutputWindow ||
           !GetWindowThreadProcessId(desc.OutputWindow,&pid) || pid!=GetCurrentProcessId() ||
           desc.BufferDesc.Width<320 || desc.BufferDesc.Height<200)
            return g_origPresent(swap,sync,flags);
        ID3D11Device* device=nullptr;
        if(SUCCEEDED(swap->GetDevice(__uuidof(ID3D11Device),reinterpret_cast<void**>(&device))) && device){
            HookDeviceObjects(swap,device,nullptr);device->Release();
        }
        if(!g_hooked.load())return g_origPresent(swap,sync,flags);
    }
    if(swap!=g_swap)return g_origPresent(swap,sync,flags);
    // A frame is measured from here to here (core/frame_cost.h).
    frame_cost::Times finished;
    const bool measured = frame_cost::FrameEnds(finished);
    frame_cost::Scope cost(frame_cost::Part::Other);
    if (measured)
    {
        static frame_cost::SlowGate gate;
        uint32_t before = 0;
        const double ms = frame_cost::Ms(finished.Sum());
        if (gate.Take(ms, GetTickCount(), before))
            AIMP_INFO("slow frame: %.1f ms, most of it %s (%.1f ms); %s; %u more over %.0f ms since the last such line", ms, frame_cost::Words(finished.Biggest()),
                      frame_cost::Ms(finished.part[finished.Biggest()]), frame_cost::Text(finished, 1).c_str(), before, frame_cost::kSlowFrameMs);
    }
    const bool firstFrame = (++g_frameCount == 1);
    if (firstFrame) StartupTrace("first_present_enter");

    // Lazy hook installers run in this tick (save probe, Session::Tick,
    // AgentControlPoll, FullPlayerCopyInstall, ...). Each activation suspends
    // every game thread and waits for each to stop: under CPU load 0.2-0.9 s,
    // ~100 of them in a row after a relaunch. Queue them and activate once,
    // before the engine runs again (Commit below). Code that needs a hook live
    // earlier in the tick commits itself (core/hooks.h).
    HookActivationBatch frameHooks;

    PollDebugHotkeys();
    PingPoll();
    PlayerKeysPoll();

    // The frame the report was watching has just ended. If the scene-pass draw
    // never ran, nothing above will have reported anything, and "no output" is
    // the least useful possible answer -- so say so explicitly. This has to
    // read DrewThisFrame() before BeginFrame() resets it.
    if (OcclusionReportPending())
        OcclusionReportMissed(Config::Get().sceneRender,
                              GameState::Get().CameraValid(),
                              g_sceneRTV != nullptr && g_sceneDSV != nullptr,
                              DebugRenderer::Get().DrewThisFrame());

    // Watch the game's own save traffic. Deferred and retried because
    // ISteamRemoteStorage does not exist until SteamAPI_Init has run, which is
    // well after our DLL is loaded.
    static bool s_saveProbeOn = false;
    static int  s_saveProbeTries = 0;
    if (!s_saveProbeOn && s_saveProbeTries < 40 && (g_frameCount % 120) == 1)
    {
        ++s_saveProbeTries;
        s_saveProbeOn = SaveProbeInstall();
    }

    // NOT BeginFrame() here. The scene-pass draw happens during the frame and
    // sets the "already drawn" flag; clearing it at the top of Present wipes
    // that record a few lines before Render() consults it, so the Present-time
    // fallback fired every single frame on top of the properly occluded draw.
    // Two draws per frame: one correctly hidden behind geometry, one painted
    // over everything -- which is exactly "it never occludes, and it looks
    // slightly transparent". The reset now runs after Render(), below.
    g_probedCount = 0;
    DepthProbeEndFrame();
    OcclusionReportEndFrame();
    g_rtChangesLastFrame = g_rtChange;
    g_rtChange = 0;
    g_autoInjectIndex = g_lastLeaveEdge;
    g_lastLeaveEdge = -1;
    g_grabbedThisFrame = false;
    g_drewGBufferThisFrame = false;
    if (g_dumpActive)
    {
        g_dumpActive = false;
        AIMP_INFO("  --- end of frame, %d render-target changes ---", g_rtChangesLastFrame);
    }
    else if (g_dumpPending)
    {
        g_dumpPending = false;
        g_dumpActive  = true;
        AIMP_INFO("  --- logging render-target changes for one frame ---");
    }

    // While scanning, report periodically so the log alone is enough to
    // diagnose -- no need to be at the keyboard when a character walks past.
    if (Config::Get().scanBoneBuffers && (g_frameCount % 1800) == 0)
        BoneScanReport();

    // Replication runs on this thread on purpose: it is the same thread the
    // game pumps SteamAPI_RunCallbacks on, which keeps us clear of Steam's
    // threading rules entirely.
    {frame_cost::Scope cap(frame_cost::Part::Cap);EngineClockFrame();}      // it sleeps during a film
    EngineFaultsFrame();
    CopyStepsFrame();
    AlienStepsFrame();
    Session::Get().Tick();

    // Runs here because the camera pose for this frame is settled and we are
    // on a thread that is not inside a D3D call.
    {
        const PlayerPose lp = GameState::Get().LocalPose();
        const float p[3] = { lp.position.x, lp.position.y, lp.position.z };
        if (GameState::Get().CameraValid()) EntityProbeTick(p);
        if (GameState::Get().CameraValid()) EntityListTick(p);
        if (GameState::Get().CameraValid()) EntityPoolTick(p);
        if (GameState::Get().CameraValid()) EntitySpawnWatchTick(p);
        if (GameState::Get().CameraValid()) EntityMoveTick(p, lp.yaw);
        if (GameState::Get().CameraValid()) EntityDiffTick(p);
        if (GameState::Get().CameraValid()) EntityPokeTick(p);
        if (GameState::Get().CameraValid()) EntityRefsTick(p);
        if (GameState::Get().CameraValid()) EntityBlackboardTick(p);
        if (GameState::Get().CameraValid()) EntityNearbyTick(p);
        if (GameState::Get().CameraValid()) EntityDragTick(p);
        if (GameState::Get().CameraValid()) EntityTrackTick(p);
        WriteWatchPoll();
        FullPlayerOwnershipPoll();
        CharacterSpawnTracePoll();
        CharacterSpawnPoll();
        {frame_cost::Scope status(frame_cost::Part::Status);AgentControlPoll();}
        CharacterSpawnPuppetTick();
    }
    // Every hook queued by this tick goes live here, in one freeze.
    frameHooks.Commit();

    cost.To(frame_cost::Part::Overlay);
    DarkFrameRender(swap, g_context);   // the game's own frame, before anything of the mod's is drawn on it
    DebugRenderer::Get().Render(swap, g_device, g_context);
    HudCoverRender(swap, g_context);
    HudNoticeRender(swap, g_context);
    twin::AfterOverlay(swap);

    // Arm the next frame only once the fallback has had its chance to see
    // whether this one already drew in-scene.
    DebugRenderer::Get().BeginFrame();
    DepthCaptureEndFrame();
    SkinProbeEndFrame(g_device, g_context);

    // Cheap, zero-risk proof of life while the overlay renderer is coming up:
    // report our status in the game window title a few times a second.
    if (g_hwnd && (g_frameCount % 30) == 0)
    {
        const PlayerPose p  = GameState::Get().LocalPose();
        const bool valid    = GameState::Get().CameraValid();
        char title[256];
        _snprintf_s(title, sizeof(title), _TRUNCATE,
                    "Alien: Isolation  |  AIMP  f%llu  cam:%s  pos %.1f %.1f %.1f  yaw %.0f  peers %zu  tx%llu rx%llu",
                    static_cast<unsigned long long>(g_frameCount), valid ? "OK" : "--",
                    p.position.x, p.position.y, p.position.z,
                    p.yaw * 57.2957795f, GameState::Get().Remotes().size(),
                    static_cast<unsigned long long>(Session::Get().PacketsSent()),
                    static_cast<unsigned long long>(Session::Get().PacketsRecv()));
        SetWindowTextA(g_hwnd, title);
    }

    cost.To(frame_cost::Part::Picture);
    HRESULT result = g_origPresent(swap, sync, flags);
    cost.To(frame_cost::Part::Other);
    if (firstFrame) StartupTrace("first_present_return");
    // A hidden twin window reports itself occluded; the engine must keep
    // simulating as if it had presented.
    if (result == DXGI_STATUS_OCCLUDED && twin::Headless()) result = S_OK;
    return result;
}

HRESULT STDMETHODCALLTYPE ResizeBuffers_hook(IDXGISwapChain* swap, UINT count, UINT w, UINT h,
                                             DXGI_FORMAT fmt, UINT flags)
{
    AIMP_INFO("ResizeBuffers %ux%u -- dropping cached render resources", w, h);
    g_mappedResource = nullptr;
    g_mappedData     = nullptr;
    if (g_gameDSV) { g_gameDSV->Release(); g_gameDSV = nullptr; }
    Retain<ID3D11RenderTargetView>(g_sceneRTV, nullptr);
    Retain<ID3D11DepthStencilView>(g_sceneDSV, nullptr);
    Retain<ID3D11RenderTargetView>(g_curRTV, nullptr);
    Retain<ID3D11DepthStencilView>(g_curDSV, nullptr);
    g_backBufferW = w;
    g_backBufferH = h;
    DebugRenderer::Get().OnResize();
    return g_origResize(swap, count, w, h, fmt, flags);
}

void HookDeviceObjects(IDXGISwapChain* swap, ID3D11Device* device, ID3D11DeviceContext* context)
{
    std::lock_guard<std::mutex> guard(g_attachMutex);
    if (g_hooked || g_attachAttempted || !swap || !device) return;
    g_attachAttempted=true; // Do not retry a partially installed hook set every frame.

    g_swap    = swap;
    g_device  = device;
    g_context = context;

    if (!g_context)
        device->GetImmediateContext(&g_context);

    DXGI_SWAP_CHAIN_DESC desc = {};
    if (SUCCEEDED(swap->GetDesc(&desc)))
    {
        g_hwnd        = desc.OutputWindow;
        g_backBufferW = desc.BufferDesc.Width;
        g_backBufferH = desc.BufferDesc.Height;
    }

    void** swapVtbl = *reinterpret_cast<void***>(swap);
    void** ctxVtbl  = g_context ? *reinterpret_cast<void***>(g_context) : nullptr;

    bool ok = true;
    // One activation for the swap-chain and context hooks (seven freezes before).
    // Committed before g_hooked: Present_hook relies on them from then on.
    HookActivationBatch deviceHooks;
    if(!g_origPresent)ok &= HookVTable(swapVtbl, kSwapChain_Present, &Present_hook,
                     reinterpret_cast<void**>(&g_origPresent));
    ok &= HookVTable(swapVtbl, kSwapChain_ResizeBuffers, &ResizeBuffers_hook,
                     reinterpret_cast<void**>(&g_origResize));
    if (ctxVtbl)
    {
        ok &= HookVTable(ctxVtbl, kContext_Map, &Map_hook,
                         reinterpret_cast<void**>(&g_origMap));
        ok &= HookVTable(ctxVtbl, kContext_Unmap, &Unmap_hook,
                         reinterpret_cast<void**>(&g_origUnmap));
        ok &= HookVTable(ctxVtbl, kContext_OMSetRenderTargets, &OMSetRenderTargets_hook,
                         reinterpret_cast<void**>(&g_origOMSetRT));
        ok &= HookVTable(ctxVtbl, kContext_DrawIndexed, &DrawIndexed_hook,
                         reinterpret_cast<void**>(&g_origDrawIndexed));
        ok &= HookVTable(ctxVtbl, kContext_UpdateSubresource, &UpdateSubresource_hook,
                         reinterpret_cast<void**>(&g_origUpdateSub));
    }

    ok = deviceHooks.Commit() && ok;
    g_hooked = ok;
    WindowWatchInstall(g_hwnd);
    AIMP_INFO("D3D11 object hooks installed: %s (device=%p context=%p swap=%p hwnd=%p)",
              ok ? "OK" : "PARTIAL FAILURE", device, g_context, swap, g_hwnd);
}

HRESULT WINAPI CreateDeviceAndSwapChain_hook(
    IDXGIAdapter* adapter, D3D_DRIVER_TYPE driverType, HMODULE software, UINT flags,
    const D3D_FEATURE_LEVEL* featureLevels, UINT numFeatureLevels, UINT sdkVersion,
    const DXGI_SWAP_CHAIN_DESC* swapDesc, IDXGISwapChain** ppSwap, ID3D11Device** ppDevice,
    D3D_FEATURE_LEVEL* pFeatureLevel, ID3D11DeviceContext** ppContext)
{
    const HRESULT hr = g_origCreate(adapter, driverType, software, flags, featureLevels,
                                    numFeatureLevels, sdkVersion, swapDesc, ppSwap, ppDevice,
                                    pFeatureLevel, ppContext);

    AIMP_INFO("D3D11CreateDeviceAndSwapChain -> hr=0x%08X swap=%p device=%p", hr,
              ppSwap ? *ppSwap : nullptr, ppDevice ? *ppDevice : nullptr);

    if (SUCCEEDED(hr) && ppSwap && *ppSwap && ppDevice && *ppDevice)
        HookDeviceObjects(*ppSwap, *ppDevice, ppContext ? *ppContext : nullptr);

    return hr;
}

} // namespace

bool InstallD3D11Hooks()
{
    HMODULE d3d11 = GetModuleHandleA("d3d11.dll");
    if (!d3d11)
    {
        AIMP_ERR("d3d11.dll is not loaded yet");
        return false;
    }

    void* target = reinterpret_cast<void*>(GetProcAddress(d3d11, "D3D11CreateDeviceAndSwapChain"));
    if (!target)
    {
        AIMP_ERR("D3D11CreateDeviceAndSwapChain not found in d3d11.dll");
        return false;
    }

    if (!HookFunction(target, &CreateDeviceAndSwapChain_hook,
                      reinterpret_cast<void**>(&g_origCreate)))
        return false;

    AIMP_INFO("Hooked d3d11!D3D11CreateDeviceAndSwapChain at %p", target);
    return true;
}

uint64_t D3D11FrameCount() { return g_frameCount; }

void InstallD3D11LateAttach() {
    if(g_hooked.load() || !g_origCreate)return;
    // Device creation may precede our asynchronous boot thread. A tiny hidden
    // throwaway swap chain discovers the shared Present implementation. Never
    // retain its device/context as game objects; bind the actual game's swap
    // chain on its next Present. No game-window or graphics-setting changes.
    HWND window=CreateWindowExW(0,L"STATIC",L"AIMP graphics discovery",WS_POPUP,
        0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!window){AIMP_WARN("D3D late attach: hidden window creation failed");return;}
    DXGI_SWAP_CHAIN_DESC desc={};desc.BufferDesc.Width=64;desc.BufferDesc.Height=64;
    desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
    desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=1;
    desc.OutputWindow=window;desc.Windowed=TRUE;desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
    IDXGISwapChain* swap=nullptr;ID3D11Device* device=nullptr;ID3D11DeviceContext* context=nullptr;
    const HRESULT hr=g_origCreate(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,&desc,&swap,&device,nullptr,&context);
    if(SUCCEEDED(hr) && swap){
        std::lock_guard<std::mutex> guard(g_attachMutex);
        if(!g_hooked.load() && !g_origPresent){
            void** vt=*reinterpret_cast<void***>(swap);
            const bool ok=HookVTable(vt,kSwapChain_Present,&Present_hook,reinterpret_cast<void**>(&g_origPresent));
            AIMP_INFO("D3D late attach: shared Present discovery=%d; waiting for real game swap chain",ok);
        }
    } else AIMP_WARN("D3D late attach: discovery device failed hr=%08X",static_cast<unsigned>(hr));
    if(context)context->Release();if(swap)swap->Release();if(device)device->Release();
    DestroyWindow(window);
}

void D3D11LogSceneConstants()
{
    if (!g_pscSeen)
    {
        AIMP_WARN("CbDefaultPSC (%u bytes) has not been seen yet", kPscByteWidth);
        return;
    }
    AIMP_INFO("scene constants from CbDefaultPSC:");
    AIMP_INFO("  HDR_EncodeScale               = %.4f %.4f %.4f %.4f",
              g_hdrEncodeScale[0], g_hdrEncodeScale[1], g_hdrEncodeScale[2], g_hdrEncodeScale[3]);
    AIMP_INFO("  Spotlight0_ReverseZPerspective = %.4f %.4f %.4f %.4f",
              g_reverseZ[0], g_reverseZ[1], g_reverseZ[2], g_reverseZ[3]);
}

float D3D11HdrEncodeScale() { return g_hdrEncodeScale[0]; }

int  D3D11RenderTargetChangesLastFrame() { return g_rtChangesLastFrame; }
void D3D11DumpNextFrameTargets() { g_dumpPending = true; }

ID3D11DepthStencilView* GameDepthStencilView() { return g_gameDSV; }

} // namespace aimp
