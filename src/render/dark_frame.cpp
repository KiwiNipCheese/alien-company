#include "render/dark_frame.h"
#include "game/together.h"
#include "render/dark_frame_policy.h"
#include "render/hud_notice_policy.h"
#include "core/log.h"
#include "game/character_spawn.h"
#include "game/movie_relay.h"
#include "game/pause_native.h"
#include "game/player_swap.h"
#include "game/spectate.h"
#include "game/world_activity.h"
#include "net/arrival_cover.h"
#include "net/session.h"
#include <d3d11.h>
#include <cstdio>

namespace aimp { namespace {
namespace df = dark_frame;
df::Watch watch; ID3D11Texture2D* read = nullptr; UINT readFormat = 0; bool copied = false, wasIn = false; uint32_t generation = 0;
unsigned found = 0, repaired = 0, lastBright = 0; const char* state = "off";
bool Sample(IDXGISwapChain* swap, ID3D11DeviceContext* context, unsigned& bright) {
    ID3D11Texture2D* back = nullptr; if (FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back) return false;
    D3D11_TEXTURE2D_DESC d{}; back->GetDesc(&d); const int order = d.SampleDesc.Count == 1 ? hud_notice::ByteOrder(unsigned(d.Format)) : 0; bool got = false;
    if (order && d.Width >= 64 && d.Height >= 64) {
        if (read && readFormat != UINT(d.Format)) { read->Release(); read = nullptr; copied = false; }
        if (!read) {
            D3D11_TEXTURE2D_DESC r{}; r.Width = df::kPoints; r.Height = 1; r.MipLevels = r.ArraySize = 1; r.Format = d.Format; r.SampleDesc.Count = 1; r.Usage = D3D11_USAGE_STAGING; r.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ID3D11Device* device = nullptr; context->GetDevice(&device); if (device) { device->CreateTexture2D(&r, nullptr, &read); device->Release(); } readFormat = UINT(d.Format); copied = false;
        }
        if (read) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (copied && SUCCEEDED(context->Map(read, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) {   // the one of a quarter of a second ago: nothing waits for the graphics card
                bright = 0; for (unsigned i = 0; i < df::kPoints; ++i) bright += df::Brightest(static_cast<const uint32_t*>(m.pData)[i], order) > df::kBlack;
                context->Unmap(read, 0); got = true;
            }
            for (unsigned y = 0; y < df::kRows; ++y) for (unsigned x = 0; x < df::kColumns; ++x) {
                const UINT px = (2 * x + 1) * d.Width / (2 * df::kColumns), py = (2 * y + 1) * d.Height / (2 * df::kRows); const D3D11_BOX box{px, py, 0, px + 1, py + 1, 1};
                context->CopySubresourceRegion(read, 0, y * df::kColumns + x, 0, 0, back, 0, &box);
            }
            copied = true;
        }
    }
    back->Release(); return got;
}
}
void DarkFrameRender(IDXGISwapChain* swap, ID3D11DeviceContext* context) {
    if (!swap || !context) return;
    const auto now = GetTickCount(); const bool in = Session::Get().GameplayReady(); const auto world = CharacterSpawnGeneration();
    if (in && (!wasIn || world != generation)) { watch.Begin(now); copied = false; }
    wasIn = in; generation = world; state = !in ? "off" : watch.on ? "watching" : "seen_enough";
    if (!in || !watch.Wants(now)) return;
    unsigned bright = 0; if (!Sample(swap, context, bright)) { watch.next = now + df::kEveryMs; return; }
    lastBright = bright;
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); const auto halt = PauseNativeApplied(base);
    hud_notice::Input spectate; SpectateHud(spectate);
    const bool excused = ArrivalCoverShown() || TogetherCoverShown() || MovieRelayHoldsImage() || halt || spectate.down || spectate.gameOver;
    const auto fade = PlayerSwapFade();
    if (!watch.Sample(bright, excused, now)) return;
    ++found; const auto zones = WorldActivityJson();
    AIMP_WARN("dark picture: this player has come in and its finished frame has been black for %u ms (generation %u, screen fade %u, %u of %u points lit); zones: %.420s",
        df::kDarkMs, world, fade, bright, df::kPoints, zones.c_str());
    if (PlayerSwapEndFade("the finished picture was black")) ++repaired;
    else AIMP_WARN("dark picture: no screen fade stands; nothing to repair is known (a dark place, or its zone is not drawn)");
    watch.told = fade == 0; watch.dark = 0;   // after a repair it may say so again
}
std::string DarkFrameJson() {
    char out[260]; std::snprintf(out, sizeof(out), "{\"state\":\"%s\",\"samples\":%u,\"black\":%u,\"lit\":%u,\"points\":%u,\"found\":%u,\"repaired\":%u}", state, watch.samples, watch.blackSamples, lastBright, df::kPoints, found, repaired);
    return out;
}
}
