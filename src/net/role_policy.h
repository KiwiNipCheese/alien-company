#pragma once
#include <cstdint>
#include <string>

// Who this game is in co-op, decided once per process, with no choice to make beforehand ([net] mode = auto). Pure, tested offline
// (tools/test_role.cpp).
//
// Steam's "Join Game" starts the game with "+connect_lobby <id>": that game is the friend. Every other start is a host with a friends-only lobby. Nothing is
// remembered from one start to the next: who joined yesterday and starts the game normally today is a host. The one exception is this mod's own relaunch, whose
// command line has lost the lobby (core/relaunch_model.h StripConnectLobby): its record says which side it was.
// host, client and off in an aimp.ini of before mean what they always did, but for one case: "off" (Play alone) and a click on Join Game. That click is the later word:
// until 0.10.31 it switched only half of co-op on, without the guard that keeps this player's own saves from being written.
namespace aimp::role {
struct Start {
    std::string mode;                 // [net] mode as written
    bool alpha=false,lobby=false;     // [net] multiplayer_alpha, [lobby] enabled
    uint64_t peer=0;                  // [net] peer_steamid
    bool steam=true;                  // [net] transport = steam: only there an invite means anything
    bool joinWord=false;              // "+connect_lobby" stands on the command line, with a readable id or not
    std::string relaunchedAs;         // "host" | "client": the record of this mod's own relaunch, else empty
};
struct Role {
    std::string mode;bool alpha=false,lobby=false;uint64_t peer=0;
    const char* why="as_written";
};
inline Role Resolve(const Start& s){
    Role r{s.mode,s.alpha,s.lobby,s.peer};
    const auto client=[&](const char* why){r.mode="client";r.alpha=true;r.lobby=false;r.why=why;};
    const auto host=[&](const char* why){r.mode="host";r.alpha=true;r.lobby=true;r.why=why;};
    const bool joins=s.steam&&s.joinWord,relaunched=s.relaunchedAs=="client"||s.relaunchedAs=="host";
    if(s.mode=="off"){if(joins&&!relaunched){client("join_game_over_play_alone");r.peer=0;}return r;}
    if(s.mode!="auto")return r;
    if(relaunched){s.relaunchedAs=="client"?client("relaunched_friend"):host("relaunched_host");return r;}   // before the command line: what is left on it belongs to an old lobby
    if(s.steam)r.peer=0;
    // An id that cannot be read is still somebody who wanted to join: better a friend that finds nobody than a host on top of its own saves.
    joins?client("join_game"):host("started_normally");
    return r;
}
// Steam tells a game that already runs about a click on Join Game (GameLobbyJoinRequested_t) instead of starting it. Nothing is ended for that: the player is told what to do.
struct Clicked {
    static constexpr uint32_t kSayMs=20000;
    enum class Say : uint8_t { Nothing, CloseAndJoin, HasCompany };
    // sameLobby: it is in that lobby already (a second click on the same friend). company: a partner is in this game.
    static Say What(uint64_t lobby,bool sameLobby,bool company){return !lobby||sameLobby?Say::Nothing:company?Say::HasCompany:Say::CloseAndJoin;}
};
}