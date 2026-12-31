#pragma once
#include <cctype>
#include <string>
// Where the other player is drawn with a whole-body animation ([spawn] remote_device_body): names, each switched on once its film was approved.
namespace aimp::body_parts {
enum Part : unsigned { None = 0, Terminals = 1, Panels = 2, Vents = 4, Ladders = 8, Levers = 16, Cupboards = 32, VentOut = 64, Crawl = 128, Hatches = 256, All = 511 };      // Vents: into a wall vent
constexpr struct { const char* name; unsigned part; } kNames[] = {{"terminals", Terminals}, {"panels", Panels}, {"vents", Vents}, {"ladders", Ladders}, {"levers", Levers}, {"cupboards", Cupboards}, {"ventout", VentOut}, {"crawl", Crawl}, {"hatches", Hatches},
    {"all", All}, {"1", All}, {"true", All}, {"yes", All}, {"on", All}};
// "terminals, vents" -> both; 0, off, nothing or an unknown name -> none of it.
inline unsigned Of(const std::string& text) {
    unsigned parts = None; std::string word;
    for (size_t i = 0; i <= text.size(); ++i) { const char c = i < text.size() ? text[i] : ' '; if (std::isalnum(static_cast<unsigned char>(c))) { word += char(std::tolower(static_cast<unsigned char>(c))); continue; }
        for (const auto& n : kNames) if (word == n.name) parts |= n.part; word.clear(); }
    return parts; }
}
