#pragma once
#include <string>

// Twin only: a test game's achievements and statistics never reach the account it runs under. The save guard keeps the Cloud's files, but the end of a mission
// and the end of the game are told to ISteamUserStats (M34: the film's start -> ProgressionAchievements.EndOfGame). Never in a player's game.
namespace aimp::stats_guard {
bool Install(void* stats = nullptr);      // every frame until it is true; `stats` overrides the SteamUserStats() lookup (tests)
std::string Json();
}