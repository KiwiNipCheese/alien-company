#pragma once
#include <cstdint>
#include <string>
// Level exits while connected. Pure; tools/test_level_exit_policy.cpp.
//
// Every level change asks the level manager ([world+0x3C]) for the next
// level through request_next_level 39A650(mgr, bool) (retail RVAs below are
// image-relative, preferred VA = RVA + 0x400000). It sets mgr+0x2DC; the
// in-game update 390000 (check at 3904D3) then leaves gameplay and the loader
// switches to the queued entry. Direct callers: these three, and four of the menus (406070, 4139C0, 413EE0, 423D50: challenge
// maps and survivor levels). "Quit to Main Menu" is none of them: 393880 (game/own_load.cpp).
//   SwitchLevel.trigger 199320  (CATHODE SwitchLevel: scripted level exits,
//                                e.g. the reception lift that ends M07); it
//                                first queues its target with queue_level
//                                37B320 (ring at mgr+0x00..0x3C, write index
//                                mgr+0x48), then calls 39A650(1) at 199399.
//   405510 (GAME_MENU)          queues the FRONTEND entry (mgr+0x40), 39A650(0)
//   10FD70 (CATHODE interface)  queues the FRONTEND entry, 39A650(0)
// The SwitchLevel archetype has already locked the player (CMD_Idle), faded
// to black and written its BeforeSwitchToAmbient checkpoint (type 3) when the
// request arrives. A co-op session cannot follow a level change yet, so the
// request is refused while connected: no generation change, no uncoordinated
// load, no relaunch loop. Quitting to the main menu is never touched.
namespace aimp::level_exit {

constexpr uintptr_t kRequestNextLevelRva=0x39A650;
constexpr uintptr_t kSwitchLevelReturnRva=0x1993A0;   // after call 39A650 at 19939B
constexpr uintptr_t kMenuFrontendReturnRva=0x405577;  // after call 39A650 at 405572
constexpr uintptr_t kFrontendEntityReturnRva=0x10FDD1;// after call 39A650 at 10FDCC
constexpr uint32_t kQueueWriteOffset=0x48,kQueueCurrentOffset=0x44,kRequestedOffset=0x2DC;

enum class Caller : uint8_t { SwitchLevel, MenuFrontend, FrontendEntity, Other };
inline Caller Classify(uintptr_t returnRva){
    if(returnRva==kSwitchLevelReturnRva)return Caller::SwitchLevel;
    if(returnRva==kMenuFrontendReturnRva)return Caller::MenuFrontend;
    if(returnRva==kFrontendEntityReturnRva)return Caller::FrontendEntity;
    return Caller::Other;
}
inline const char* CallerName(Caller c){
    switch(c){
    case Caller::SwitchLevel:return "switch_level";
    case Caller::MenuFrontend:return "menu_frontend";
    case Caller::FrontendEntity:return "frontend_entity";
    default:return "other";
    }
}

// [net] level_exit (core/config.h).
enum class Policy : uint8_t { EndSession, Hold, Allow };
inline bool Parse(const std::string& text,Policy& out){
    if(text.empty()||text=="end_session"){out=Policy::EndSession;return true;}
    if(text=="hold"){out=Policy::Hold;return true;}
    if(text=="allow"){out=Policy::Allow;return true;}
    return false;
}
inline const char* PolicyName(Policy p){return p==Policy::Hold?"hold":p==Policy::Allow?"allow":"end_session";}

// connected: an admitted co-op load cycle exists (nonces exchanged, not yet
// failed), from the load barrier to the end of play.
inline bool Refuse(Policy policy,Caller caller,bool connected){
    return connected&&caller==Caller::SwitchLevel&&policy!=Policy::Allow;
}
// SwitchLevel pushed its target right before the request; refusing the
// request undoes exactly that push, so a later legitimate request (quit to
// the main menu) cannot pick the stale level up.
inline uint32_t RolledBackWrite(uint32_t write){return (write+15)&15;}
// The session ends (Conclude) only with end_session.
inline bool EndsSession(Policy policy){return policy==Policy::EndSession;}

// [net] level_transition (core/config.h): what a connected host's level exit does.
//   end   (default): the level_exit policy above (end_session concludes both sessions).
//   carry: the host's SwitchLevel is held at 39A650 (rolled back exactly like a refusal), the
//          destination is announced to the client, both drain their admission (the copy and every
//          channel retire), and a second load barrier (sequence+1) commits a native switch to the
//          same level on both endpoints, then re-admits (net/load_channel.cpp, level_transition_wire.h).
//          A client's own SwitchLevel is always refused while connected: the host decides.
//          A destination that is not a registered session level, or a session not Playing, falls
//          back to `end`.
//   image: carry by image. The host's SwitchLevel is held and announced as with carry and both drain,
//          but then only the host switches (natively, its own exit, its own mission state); once its
//          new world is ready it keeps it and serves the client a fresh in-memory image of it
//          (load_wire HostStays, game/fresh_checkpoint.h, the rejoin path). The client never runs a
//          transition of its own: it loads that image, so its mission state is the host's, and
//          JoinArrival places it beside the host. Needs [net] join_image = auto (with `file` it
//          carries as `carry` does).
//   state: one load. Both switch together as with carry, the friend with the host's remembered script state, campaign and loot
//          pool (net/level_state.h). Only for levels where the shadow run found both worlds alike (OneLoadLevel); every other
//          level, and a friend whose world came out different, goes by image.
enum class Transition : uint8_t { End, Carry, Image, State };
inline bool ParseTransition(const std::string& text,Transition& out){
    if(text.empty()||text=="end"){out=Transition::End;return true;}
    if(text=="carry"){out=Transition::Carry;return true;}
    if(text=="image"){out=Transition::Image;return true;}
    if(text=="state"){out=Transition::State;return true;}
    return false;
}
inline const char* TransitionName(Transition t){return t==Transition::Carry?"carry":t==Transition::Image?"image":t==Transition::State?"state":"end";}
// The hook holds (refuses) a connected SwitchLevel under carry/image even when level_exit = allow: an
// uncoordinated load would end the session anyway.
inline bool Holds(Policy policy,Transition transition,Caller caller,bool connected){
    return connected&&caller==Caller::SwitchLevel&&(policy!=Policy::Allow||transition!=Transition::End);
}
// A held SwitchLevel becomes a carried transition on the host only; a client's is just refused.
inline bool Carries(Transition transition,bool host){return transition!=Transition::End&&host;}

// One change = one exit (both players in the lift): whatever either of them pressed until both stand in the next level belongs to
// that one change. An exit still waiting to be carried out here (the friend's, or the level asked for by name because its script did not run)
// is meant for the world it was made in, by this game's spawn generation; in any other world it is dropped, or it would send both back.
inline bool StillMeant(uint32_t madeIn,uint32_t generation){return madeIn&&madeIn==generation;}
// The friend's request names the level it was made in (real_level.h Id; 0: an older build, or not known). Another one than the host is in, or a
// destination that is where the host already is: that change is over, or the two are apart (load_channel.cpp WorldTick puts that right).
inline bool RequestFits(uint32_t madeIn,uint32_t hostIn,uint32_t destination){
    return !(madeIn&&hostIn&&madeIn!=hostIn)&&!(destination&&hostIn&&destination==hostIn);}

} // namespace aimp::level_exit
