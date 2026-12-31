#pragma once
#include <atomic>
#include <string>

struct IDXGISwapChain;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;

namespace aimp {

// Draws remote players into the game's own view, using the ViewProj matrix we
// lift out of CbDefaultXSC. Created lazily on the render thread, because that
// is the only thread allowed to touch the immediate context.
class DebugRenderer
{
public:
    static DebugRenderer& Get();

    // Present-time path: draws over the finished frame. Correct occlusion is
    // impossible here -- by Present the game has composited and the scene depth
    // buffer has been cleared, so every fragment of ours is behind everything.
    void Render(IDXGISwapChain* swap, ID3D11Device* device, ID3D11DeviceContext* context);

    // Mid-frame path: draws into the game's own scene target while its depth
    // buffer is still populated, which is the only place real occlusion can
    // happen. Called from the render-target hook at the moment the game
    // finishes its main geometry pass.
    void RenderScene(ID3D11Device* device, ID3D11DeviceContext* context,
                     ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv);

    void BeginFrame();          // resets the once-per-frame guard
    bool DrewThisFrame() const { return m_drewThisFrame; }

    // Deferred path: write remote players into the game's own G-buffer so its
    // lighting pass shades them. `rtvs` are the targets the geometry pass has
    // bound (albedo, normals, emissive, material) and `dsv` its depth buffer.
    void RenderGBuffer(ID3D11Device* device, ID3D11DeviceContext* ctx,
                       ID3D11RenderTargetView* const* rtvs, unsigned count,
                       ID3D11DepthStencilView* dsv);

    void OnResize();
    void Shutdown();

private:
    bool EnsureResources(ID3D11Device* device);
    void ReleaseResources();
    // Shared drawing core used by both paths.
    // hdrTarget: the scene-pass colour buffer is RGBM encoded, the back
    // buffer is not. The pixel shader has to know which it is writing to.
    // players: the developer figures ([render] draw_markers); partner: the
    // bound partner's locator ([render] partner_marker, Present only).
    void DrawPlayers(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv,
                     ID3D11DepthStencilView* dsv, bool hdrTarget,
                     bool players = true, bool partner = false);
    void DrawPlayersGBuffer(ID3D11DeviceContext* ctx,
                            ID3D11RenderTargetView* const* rtvs, unsigned count,
                            ID3D11DepthStencilView* dsv);

    struct Impl;
    Impl* m_impl = nullptr;
    bool  m_failed = false;
    // Set on the game's render thread by RenderScene, read on the thread that
    // calls Present -- the game drives OMSetRenderTargets from more than one
    // thread, so these are genuinely different threads and a plain bool is not
    // guaranteed to be seen across them.
    std::atomic<bool> m_drewThisFrame{false};
};

// [render] partner_marker status (status.json "partnerMarker"): per Present
// decision counters, the bound peer and the last peer marked.
std::string PartnerMarkerJson();

} // namespace aimp
