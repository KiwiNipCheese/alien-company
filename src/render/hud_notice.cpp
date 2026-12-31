#include "render/hud_notice.h"
#include "net/arrival_cover.h"
#include "net/load_wait.h"
#include "net/share_channel.h"
#include "game/character_spawn.h"
#include "game/save_guard.h"
#include "net/load_wire.h"
#include "render/hud_notice_policy.h"
#include "game/together.h"
#include "core/config.h"
#include "core/log.h"
#include "game/spectate.h"
#include "game/beat_relay.h"
#include "game/device_in_use.h"
#include "game/ending.h"
#include "game/give_item.h"
#include "game/pause_native.h"
#include "game/player_keys.h"
#include "net/load_channel.h"
#include "net/feature_recovery.h"
#include "net/friend_out.h"
#include "net/alive_beat.h"
#include "net/session.h"
#include <algorithm>
#include <windows.h>
#include <d3d11.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace aimp { namespace {
struct Strip {std::string text;int screenHeight=0,order=0,width=0,height=0;std::vector<uint8_t> pixels;};
Strip strip;                         // Present thread only
std::string shown;unsigned frames=0,changes=0,refusedFormat=0;const char* state="idle";
bool coverShown=false;unsigned coverFrames=0,coverFailures=0;

// White text on near black, 32 bit, in the back buffer's byte order.
bool Build(const std::string& text,int screenHeight,int order){
    strip=Strip{};
    const int fontHeight=hud_notice::FontHeight(screenHeight),padX=fontHeight,padY=fontHeight/3;
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return false;
    HFONT font=CreateFontA(-fontHeight,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,DEFAULT_PITCH|FF_SWISS,"Segoe UI");
    const HGDIOBJ oldFont=font?SelectObject(dc,font):nullptr;
    SIZE size{};bool ok=font&&GetTextExtentPoint32A(dc,text.c_str(),int(text.size()),&size)&&size.cx>0&&size.cy>0;
    HBITMAP bitmap=nullptr;void* bits=nullptr;const int width=int(size.cx)+2*padX,height=int(size.cy)+2*padY;
    if(ok){
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(info.bmiHeader);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);ok=bitmap&&bits;
    }
    if(ok){
        const HGDIOBJ oldBitmap=SelectObject(dc,bitmap);
        RECT all{0,0,width,height};HBRUSH back=CreateSolidBrush(RGB(10,12,12));FillRect(dc,&all,back);DeleteObject(back);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(214,226,216));
        ok=TextOutA(dc,padX,padY,text.c_str(),int(text.size()))!=0;GdiFlush();
        if(ok){
            strip.pixels.resize(size_t(width)*height*4);std::memcpy(strip.pixels.data(),bits,strip.pixels.size());
            for(size_t i=0;i<strip.pixels.size();i+=4){   // GDI wrote B, G, R
                const uint32_t pixel=hud_notice::Pixel(order,strip.pixels[i+2],strip.pixels[i+1],strip.pixels[i]);std::memcpy(&strip.pixels[i],&pixel,4);}
            strip.text=text;strip.screenHeight=screenHeight;strip.order=order;strip.width=width;strip.height=height;
        }
        SelectObject(dc,oldBitmap);
    }
    if(bitmap)DeleteObject(bitmap);if(oldFont)SelectObject(dc,oldFont);if(font)DeleteObject(font);DeleteDC(dc);
    return ok;
}
std::string Compose(){
    if(Config::Get().endingTogether&&EndingCredits()&&(PauseNativeRead().applied&2))return {};      // the campaign's credits: no line of this mod runs across them
    hud_notice::Input in;SpectateHud(in);
    const auto load=LoadChannelRead();
    in.waitsForFriend=LoadWaitMs()>=hud_notice::kShortWaitMs;in.followsHost=load.enabled&&load.transitionImageWait&&!load.restartRequired&&std::strcmp(load.transitionMode,"retry");
    const bool told=load.enabled&&load.hostBusyAt&&uint32_t(GetTickCount()-load.hostBusyAt)<5000&&!load.gameplayReady&&!load.restartRequired;
    in.hostNeedsLoad=told&&(load.hostBusyWhy==load_wire::BusyNeedsLoad||load.hostBusyWhy==load_wire::BusyForGood);in.hostClearsUp=told&&load.hostBusyWhy==load_wire::BusyClearing;
    in.grabHoldsChange=load.enabled&&load.grabHolds;
    in.hostElsewhere=told&&load.hostBusyWhy==load_wire::BusyElsewhere;
    in.versionDiffers=(told&&load.hostBusyWhy==load_wire::BusyVersion)||(load.enabled&&load.versionDiffersAt&&uint32_t(GetTickCount()-load.versionDiffersAt)<10000&&!load.gameplayReady);
    in.hostSilent=load.enabled&&load.host&&!load.gameplayReady&&!load.restartRequired&&!Session::Get().HostsThisGame()&&!AliveBeatThere(load.host);
    in.hostWatches=told&&load.hostBusyWhy==load_wire::BusyFilm;in.hostPaused=told&&load.hostBusyWhy==load_wire::BusyPaused;
    in.hostSaves=told&&load.hostBusyWhy==load_wire::BusySaveQuestion;in.hostDead=told&&load.hostBusyWhy==load_wire::BusyDown;in.notSaved=save_guard::NotSavedNow();
    in.hostOpening=told&&load.hostBusyWhy==load_wire::BusyOpening;
    // Said once, not through the whole film.
    in.friendAwaitsOpening=load.enabled&&load.openingAskedAt&&uint32_t(GetTickCount()-load.openingAskedAt)<8000&&!load.gameplayReady&&!load.restartRequired;
    // Not for ever on the screen of a player who just plays on.
    static uint32_t needsSince=0;if(!load.needsLoad)needsSince=0;else if(!needsSince)needsSince=std::max<uint32_t>(GetTickCount(),1);
    in.needsLoad=needsSince&&uint32_t(GetTickCount()-needsSince)<30000;
    in.joinWait=Session::Get().JoinWait(in.joinWaitMs);
    in.host=Session::Get().HostsThisGame();
    in.reloads=load.enabled&&load.transitionReload&&(load.transitioning||load.transitionImageWait)&&!load.restartRequired;
    in.changesPlayer=load.enabled&&load.transitionSwap&&!load.restartRequired&&!Session::Get().GameplayReady();
    // Co-op ended at a level exit: nobody reconnects then. Said for a while, not through the whole part.
    const bool pauses=!Session::Get().GameplayReady()&&(!std::strcmp(load.suspendReason,"level_exit_reached")||!std::strcmp(load.state,"peer_concluded_session_no_relaunch"));
    static uint32_t pausesSince=0;if(!pauses)pausesSince=0;else if(!pausesSince)pausesSince=std::max<uint32_t>(GetTickCount(),1);
    in.coopPauses=pauses&&uint32_t(GetTickCount()-pausesSince)<15000;
    // In the main menu nobody reconnects either, until this player has loaded a world (game/own_load.h). Said for a while, then the menu is left alone.
    const bool titled=!Session::Get().GameplayReady()&&!std::strcmp(load.suspendReason,"host_goes_to_the_title");
    static uint32_t titledSince=0,titledWorld=0;if(!titled)titledSince=0;else if(!titledSince){titledSince=std::max<uint32_t>(GetTickCount(),1);titledWorld=CharacterSpawnGeneration();}
    const bool menu=titled&&titledWorld==CharacterSpawnGeneration();in.atTheTitle=menu&&uint32_t(GetTickCount()-titledSince)<15000;
    // A friend that wanted out does not reconnect: said for a while, then nothing, until one comes.
    uint32_t leftMs=0;const bool left=FeatureRecoveryPeerLeft(&leftMs)&&!Session::Get().GameplayReady();in.friendLeft=left&&leftMs<friend_out::kSayMs;
    {const auto& out=Session::Get().FriendOut();const auto now=GetTickCount64();in.leavesCoop=out.Waits(now);in.outOfCoop=out.SaysOut(now);in.outUnsafe=out.SaysUnsafe(now);
     in.titleRefused=out.SaysStuck(now)||(load.titleRefusedAt&&uint32_t(GetTickCount()-load.titleRefusedAt)<friend_out::kSayMs);
     // Between its word and the menu none of the lines about joining or waiting is true any more.
     if(out.Left()&&!in.leavesCoop&&!in.titleRefused&&!in.outOfCoop&&!in.outUnsafe)return in.notSaved?hud_notice::Text(in):std::string();}
    in.partnerReconnects=load.enabled&&!Session::Get().GameplayReady()&&(load.suspended||load.rearms)&&!load.restartRequired&&!pauses&&!menu&&!left;
    in.broughtAlong=TogetherCoverShown();in.arriving=coverShown&&ArrivalCoverMs()>=hud_notice::kShortWaitMs;in.joinClicked=Session::Get().JoinClicked();in.sharesLogs=ShareNotice();in.gift=GiveItemNotice();in.keys=PlayerKeysNotice();in.flies=PlayerKeysFlies();in.deviceTaken=DeviceInUseNotice();
    in.clockAgain=BeatRelayClockSaid()&&uint32_t(GetTickCount()-BeatRelayClockSaid())<8000;
    return hud_notice::Text(in);
}
}
void HudCoverRender(IDXGISwapChain* swap,ID3D11DeviceContext* context){
    coverShown=false;if(!swap||!context||!(ArrivalCoverShown()||TogetherCoverShown()))return;
    ID3D11Texture2D* back=nullptr;ID3D11Device* device=nullptr;ID3D11RenderTargetView* view=nullptr;
    HRESULT result=swap->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&back));
    if(SUCCEEDED(result)&&back){
        context->GetDevice(&device);
        result=device?device->CreateRenderTargetView(back,nullptr,&view):E_FAIL;
        if(SUCCEEDED(result)&&view){const float black[4]={0.f,0.f,0.f,1.f};context->ClearRenderTargetView(view,black);coverShown=true;++coverFrames;}
    }
    if(!coverShown&&!coverFailures++)AIMP_WARN("arrival: the picture cannot be covered (%08lX)",static_cast<unsigned long>(result));
    if(view)view->Release();if(device)device->Release();if(back)back->Release();
}
void HudNoticeRender(IDXGISwapChain* swap,ID3D11DeviceContext* context){
    if(!swap||!context||!Config::Get().hudNotices)return;
    const auto text=Compose();
    const bool changed=text!=shown;if(changed){shown=text;++changes;}
    if(text.empty()){state="nothing_to_say";return;}
    ID3D11Texture2D* back=nullptr;
    if(FAILED(swap->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&back)))||!back){state="no_back_buffer";return;}
    D3D11_TEXTURE2D_DESC desc{};back->GetDesc(&desc);
    const int order=desc.SampleDesc.Count==1&&desc.Usage==D3D11_USAGE_DEFAULT?hud_notice::ByteOrder(unsigned(desc.Format)):0;
    if(!order){if(!refusedFormat++)AIMP_WARN("hud notice: back buffer format %u, %u samples, usage %u cannot be written; no text on screen",
        unsigned(desc.Format),desc.SampleDesc.Count,unsigned(desc.Usage));state="back_buffer_format";back->Release();return;}
    if((strip.text!=text||strip.screenHeight!=int(desc.Height)||strip.order!=order)&&!Build(text,int(desc.Height),order)){state="text_not_drawn";back->Release();return;}
    const auto box=hud_notice::Place(int(desc.Width),int(desc.Height),strip.width,strip.height);
    if(box.width){
        const D3D11_BOX target{UINT(box.left),UINT(box.top),0,UINT(box.left+box.width),UINT(box.top+box.height),1};
        context->UpdateSubresource(back,0,&target,strip.pixels.data(),UINT(strip.width*4),0);++frames;state="shown";
        if(changed)AIMP_INFO("hud notice on screen: %s",text.c_str());
    }else state="picture_too_small";
    back->Release();
}
std::string HudNoticeJson(){
    char out[400];_snprintf_s(out,sizeof(out),_TRUNCATE,"{\"enabled\":%s,\"state\":\"%s\",\"text\":\"%s\",\"frames\":%u,\"changes\":%u,\"refusedFormat\":%u,\"covered\":%s,\"coverFrames\":%u,\"coverFailures\":%u}",
        Config::Get().hudNotices?"true":"false",state,shown.c_str(),frames,changes,refusedFormat,coverShown?"true":"false",coverFrames,coverFailures);return out;
}
}