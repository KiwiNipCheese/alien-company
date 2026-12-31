#pragma once
// The retail objective state, the mission number, and the host -> client reconcile decision
// ([net] objective_mirror, OBJ1 net/objective_wire.h, runtime game/objective_mirror.cpp). Pure.
//
// Where retail keeps it (AI.exe dde66521, verified by disassembly):
//   PS = [[12F0C88]+0x44], the local player's inventory/progress object (also keycards, logs; saved
//   with the checkpoint as "m_objectives", 38DF40/3C2DC0). Every CATHODE objective entity writes it:
//     SetPrimaryObjective    handler 10A3A0 -> 38EE10(PS, Primary*, bool announce)       ret 8
//     SetSubObjective        handler 10AA10 -> 38EF70(PS, Sub*, slot, bool announce)     ret C
//     ClearSubObjective      handler 10B020 -> 38F020(PS, slot, bool refresh)            ret 8
//     ClearPrimaryObjective  handler 10AE50 -> 39CD70(PS, bool refresh, unused)          ret 8 (also clears every sub)
//     UpdatePrimaryObjective handler 10B1F0 -> 3AA7F0 (sets completed +2F34, optional clear)
//     UpdateSubObjective     handler 10B3D0 -> 39CE60 (sets completed +114, optional 38F020)
//     AddExitObjective       handler 10A690 -> 38EEE0 (exit slot +3A28, flag +3B44; not mirrored)
//   Layout: primary at +2DB4 {id char[80], info char[100], completed +180, shown +181} (= +2F34/+2F35);
//   ten subs at +2F38 + i*118 {id char[80], info char[80], marker xyz f32 +100, an entity int parameter
//   +10C (4F6F10; 3 in the CHSV01 dump), a ShortGuid +110 (38BC20: a hashed name from [world+3C]),
//   completed +114, shown +115, has-marker +116}. Snapshot evidence: tools/snapshot/objective_mirror_check.py
//   runs the four setters below on a dumped block. +3B40 the ShortGuid of the last announced objective, +3B48 a dirty byte.
//   The setters notify the HUD themselves (UI manager [174A78C] = RVA 134A78C, movie "hub" 410420, objective
//   popup 4271F0/427290, list refresh 4270E0, all guarded by the UI-enabled byte [1640F27] = RVA 1240F27; the
//   bracketed values are absolute operands at the preferred base 00400000, e.g. 38EE87 cmp byte [1640F27],0 /
//   38EE90 mov ecx,[174A78C]: the loader relocates them, so code reads base + RVA and compares base + RVA).
//   Mission number: float [[12F0C88]+0x78]+0xC3C (CATHODE MissionNumber getter 1A4D20 fld; its setter
//   1A4D60 writes it and fires its own output; GCIP pickups compare against it).
#include <cstdint>
#include <cstring>

namespace aimp::objective_state {
constexpr uint32_t kWorld = 0x12F0C88, kProgressOffset = 0x44, kMissionOwnerOffset = 0x78, kMissionOffset = 0xC3C;
constexpr uint32_t kPrimary = 0x2DB4, kPrimaryCompleted = 0x2F34, kPrimaryShown = 0x2F35;
constexpr uint32_t kSubs = 0x2F38, kSubStride = 0x118, kExit = 0x3A28, kExitFlag = 0x3B44;
constexpr unsigned kSubCount = 10;
constexpr unsigned kIdBytes = 0x80, kPrimaryInfoBytes = 0x100, kSubInfoBytes = 0x80;
constexpr uint32_t kSetPrimary = 0x38EE10, kSetSub = 0x38EF70, kClearSub = 0x38F020, kClearPrimary = 0x39CD70;
// RVAs (base + value). kUiManager / kUiEnabled were once the preferred VAs 174A78C / 1640F27, which read
// unrelated .data at base + 174A78C on every image (tools/snapshot/native_paths_check.py objective).
constexpr uint32_t kHubRefresh = 0x4270E0, kFindMovie = 0x410420, kUiManager = 0x134A78C, kUiEnabled = 0x1240F27;
// The setter 38EE10's own HUD notify: 38EE87 cmp byte [kUiEnabled],0 (80 3D imm32 00) and 38EE90 mov ecx,[kUiManager]
// (8B 0D imm32), the operands relocated with the image (objective_mirror.cpp Verify compares base + RVA there).
constexpr uint32_t kUiEnabledRead = 0x38EE87, kUiManagerRead = 0x38EE90;
constexpr uint32_t kPreferredBase = 0x400000;
constexpr uint32_t kMissionGetter = 0x1A4D20;

struct Primary {
    char id[kIdBytes]{};
    char info[kPrimaryInfoBytes]{};
    uint8_t completed = 0, shown = 0;
};
struct Sub {
    char id[kIdBytes]{};
    char info[kSubInfoBytes]{};
    float marker[3]{};
    uint32_t kind = 0;    // +10C
    uint32_t level = 0;   // +110 (a ShortGuid)
    uint8_t completed = 0, shown = 0, hasMarker = 0;
};
struct State {
    bool missionValid = false;
    float mission = 0.f;
    Primary primary;
    Sub subs[kSubCount];
};

// Bounded C-string length (the native buffers are fixed and normally NUL-terminated).
inline unsigned Len(const char* s, unsigned cap) { unsigned n = 0; while (n < cap && s[n]) ++n; return n; }
inline bool SameText(const char* a, const char* b, unsigned cap) {
    const unsigned n = Len(a, cap), m = Len(b, cap);
    return n == m && !std::memcmp(a, b, n);
}
inline void SetText(char* out, unsigned cap, const char* in, unsigned n) {
    if (n >= cap) n = cap - 1;
    std::memset(out, 0, cap); if (n) std::memcpy(out, in, n);
}
inline bool Empty(const Primary& p) { return !p.id[0]; }
inline bool Empty(const Sub& s) { return !s.id[0]; }

// Two slots agree when both are empty or every mirrored field is equal (floats bitwise).
inline bool Same(const Primary& a, const Primary& b) {
    if (Empty(a) || Empty(b)) return Empty(a) == Empty(b);
    return SameText(a.id, b.id, kIdBytes) && SameText(a.info, b.info, kPrimaryInfoBytes) &&
           a.completed == b.completed && a.shown == b.shown;
}
inline bool Same(const Sub& a, const Sub& b) {
    if (Empty(a) || Empty(b)) return Empty(a) == Empty(b);
    return SameText(a.id, b.id, kIdBytes) && SameText(a.info, b.info, kSubInfoBytes) &&
           !std::memcmp(a.marker, b.marker, sizeof(a.marker)) && a.level == b.level && a.kind == b.kind &&
           a.completed == b.completed && a.shown == b.shown && a.hasMarker == b.hasMarker;
}
inline bool SameMission(const State& a, const State& b) {
    if (!a.missionValid || !b.missionValid) return true;   // nothing to mirror while either is unreadable
    return !std::memcmp(&a.mission, &b.mission, 4);
}
inline bool Same(const State& a, const State& b) {
    if (!SameMission(a, b) || !Same(a.primary, b.primary)) return false;
    for (unsigned i = 0; i < kSubCount; ++i) if (!Same(a.subs[i], b.subs[i])) return false;
    return true;
}

// Read the native state through a bounded reader (reader(address, out, bytes) -> bool).
template <class Reader> bool ReadProgress(uintptr_t progress, Reader read, State& out) {
    State s;
    uint8_t buf[kSubStride]{};
    if (!progress || !read(progress + kPrimary, buf, kIdBytes)) return false;
    SetText(s.primary.id, kIdBytes, reinterpret_cast<const char*>(buf), Len(reinterpret_cast<const char*>(buf), kIdBytes));
    uint8_t info[kPrimaryInfoBytes]{};
    if (!read(progress + kPrimary + kIdBytes, info, kPrimaryInfoBytes)) return false;
    SetText(s.primary.info, kPrimaryInfoBytes, reinterpret_cast<const char*>(info), Len(reinterpret_cast<const char*>(info), kPrimaryInfoBytes));
    uint8_t flags[2]{};
    if (!read(progress + kPrimaryCompleted, flags, 2)) return false;
    s.primary.completed = flags[0]; s.primary.shown = flags[1];
    for (unsigned i = 0; i < kSubCount; ++i) {
        if (!read(progress + kSubs + i * kSubStride, buf, kSubStride)) return false;
        auto& sub = s.subs[i];
        const char* c = reinterpret_cast<const char*>(buf);
        SetText(sub.id, kIdBytes, c, Len(c, kIdBytes));
        SetText(sub.info, kSubInfoBytes, c + 0x80, Len(c + 0x80, kSubInfoBytes));
        std::memcpy(sub.marker, buf + 0x100, 12);
        std::memcpy(&sub.kind, buf + 0x10C, 4); std::memcpy(&sub.level, buf + 0x110, 4);
        sub.completed = buf[0x114]; sub.shown = buf[0x115]; sub.hasMarker = buf[0x116];
    }
    out = s; return true;
}

// The source images the native setters copy from (38DCB0 for a sub, 38EE10's own copy for the primary).
inline void PrimaryImage(const Primary& p, uint8_t out[0x182]) {
    std::memset(out, 0, 0x182);
    std::memcpy(out, p.id, kIdBytes); out[kIdBytes - 1] = 0;
    std::memcpy(out + 0x80, p.info, kPrimaryInfoBytes); out[0x17F] = 0;
    out[0x180] = p.completed; out[0x181] = p.shown;
}
inline void SubImage(const Sub& s, uint8_t out[kSubStride]) {
    std::memset(out, 0, kSubStride);
    std::memcpy(out, s.id, kIdBytes); out[kIdBytes - 1] = 0;
    std::memcpy(out + 0x80, s.info, kSubInfoBytes); out[0xFF] = 0;
    std::memcpy(out + 0x100, s.marker, 12);
    std::memcpy(out + 0x10C, &s.kind, 4); std::memcpy(out + 0x110, &s.level, 4);
    out[0x114] = s.completed; out[0x115] = s.shown; out[0x116] = s.hasMarker;
}

// The client's next native call to move its own state toward the host's (one at a time: the caller
// re-reads its state after each, so a ClearPrimary that also clears the subs is accounted for).
enum class Op : uint8_t { None, Mission, ClearPrimary, SetPrimary, ClearSub, SetSub, Count };
inline const char* OpName(Op op) {
    static const char* names[] = {"none", "mission", "clear_primary", "set_primary", "clear_sub", "set_sub"};
    return unsigned(op) < unsigned(Op::Count) ? names[unsigned(op)] : "?";
}
struct Action { Op op = Op::None; unsigned index = 0; };
inline Action Next(const State& host, const State& local) {
    if (host.missionValid && local.missionValid && !SameMission(host, local)) return {Op::Mission, 0};
    if (!Same(host.primary, local.primary)) return {Empty(host.primary) ? Op::ClearPrimary : Op::SetPrimary, 0};
    for (unsigned i = 0; i < kSubCount; ++i)
        if (!Same(host.subs[i], local.subs[i])) return {Empty(host.subs[i]) ? Op::ClearSub : Op::SetSub, i};
    return {};
}
inline unsigned SubsPresent(const State& s) { unsigned n = 0; for (const auto& sub : s.subs) n += !Empty(sub); return n; }
}  // namespace aimp::objective_state
