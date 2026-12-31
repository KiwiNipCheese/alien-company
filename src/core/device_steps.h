#pragma once
#include <cctype>
#include <string>
// At which devices the other player steps up, bends its knees and uses its free arm ([spawn] remote_device_steps, src/game/copy_work.h): names, each
// switched on once its film was approved.
namespace aimp::device_steps {
enum Part : unsigned { None = 0, Levers = 1, HighLevers = 2, Cranks = 4, Braces = 8, Fuses = 16, Rewire = 32, Buttons = 64, Keypads = 128, Handwork = 256, Suit = 512, All = 1023 };
constexpr struct { const char* name; unsigned part; } kNames[] = {{"levers", Levers}, {"highlevers", HighLevers}, {"cranks", Cranks}, {"braces", Braces}, {"fuses", Fuses}, {"rewire", Rewire}, {"buttons", Buttons}, {"keypads", Keypads}, {"handwork", Handwork}, {"suit", Suit},
    {"all", All}, {"1", All}, {"true", All}, {"yes", All}, {"on", All}};
// "levers, cranks" -> both; 0, off, nothing or an unknown name -> none of it.
inline unsigned Of(const std::string& text) {
    unsigned parts = None; std::string word;
    for (size_t i = 0; i <= text.size(); ++i) { const char c = i < text.size() ? text[i] : ' '; if (std::isalnum(static_cast<unsigned char>(c))) { word += char(std::tolower(static_cast<unsigned char>(c))); continue; }
        for (const auto& n : kNames) if (word == n.name) parts |= n.part; word.clear(); }
    return parts; }
}