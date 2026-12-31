#pragma once
#include <cstdint>
#include <cstring>
#include "game/full_body_request.h"   // AppearanceHash (FNV-1a, the request's asset-name hash)
#include "game/tech_comms_scope.h"    // ArchiveKind (remote_appearance = auto)

namespace aimp {
// ---------------------------------------------------------------------------
// Appearance of a full native THE_PLAYER copy (spawn-player-copy and the
// admitted remote player). Retail AI.exe SHA256 dde66521..., addresses are
// RVA / preferred VA (base 00400000).
//
// Why the old Taylor triplet crashed: a THE_PLAYER body that
// runs as locally owned (spec+1C and spec+1F; window-mode ownership sets +1F
// inside the clone's action/actor updates) gets the first-person persistent
// acts. Act updates 272B30/00672B30 (aim) and 2742B0/006742B0 (gun layer) pick
// PERSISTENT_ACT_AIM_STANDARD_FP / _GUN_LAYER_FP(_ACTIVATED) exactly when
// spec+1C && spec+1F; act manager 272940/00672940 retypes the look-at slot
// into the FP class 26BA50/0066BA50 (PERSISTENT_ACT_LOOK_AT_FP/_CROUCHED_FP).
// Those HUMANOID trees (4167367810_ANIM_TREE_DB.BIN) contain
// ANIM_2DParametric nodes (deserializer type 4, payload vtable 013E8D80) with
// blend sets visorSway / held_sway / aim_sway. The node's instantiate method
// 6504E0/00A504E0 resolves node+10 through 2A1B90/006A1B90 ->
// 636760/00A36760: context+AC -> +338 holds the three pushed anim-set context
// layers (class 62DB80: CROUCHED/INJURED_*/WEAPON_* contexts), then the
// character's own anim set table, then the global blend-set record
// (+34 -> +78/+7C, 0x110 bytes). It
// passes the record to 2A7530/006A7530 unchecked, which reads record+39.
// Only the 1ST_PERSON anim-set family defines those three blend sets (and the
// fp_* clips of ACT_PLAYER_LOCO etc.); TAYLOR does not, so the result was null.
//
// Therefore an appearance NEVER changes request+14 (anim_set) or +18
// (anim_tree_set). It swaps only the display template (RequestCreate entityId)
// and the reference skeleton set (+20/+24). The retained 1ST_PERSON clips are
// bound to FEMALEFP; the native per-clip binder 2A4320/006A4320 asks the
// skeleton manager 6456D0/00A456D0 for the clip->target mapper on demand and
// tolerates a missing/unloaded mapper (null hkaSkeletonMapper). Whether that
// retargeting looks right on a full-body rig is a live visual question.
// ---------------------------------------------------------------------------
// Auto is a config choice, never a request: ResolveFullPlayerAppearanceAuto
// turns it into one of the concrete appearances before any request.
enum class FullPlayerAppearance : uint8_t { FirstPerson = 0, Taylor = 1, Ricardo = 2, Auto = 3, Kuhlman = 4,
                                            Samuels = 5, Axel = 6, SpacesuitHeyst = 7, SpacesuitMeeks = 8, SpacesuitFoster = 9,
                                            SuitTaylorWhite = 10, SuitTaylorYellow = 11 };

struct FullPlayerAppearanceAssets {
    const char* name;          // config spelling
    uint32_t displayTemplate;  // RequestCreate entityId; 0 = keep the captured player's
    uint32_t skeleton;         // request+20/+24;        0 = keep the captured player's
};
// Every concrete appearance; the full bodies in the order auto tries them. Display = the level's DisplayModel:<NAME>
// composite, skeleton = the reference_skeleton the game's own Character of that model carries (FNV-1a). All are
// complete shipped humans with a low MALE or FEMALENPC skeleton set (FEMALEFP clips retarget through the on-demand
// FEMALEFP->MALE/FEMALENPC mapper) and cover every player act with 1ST_PERSON and 1ST_PERSON_SPACESUIT:
// tools/audit_player_anim_coverage.py --anim-set 1ST_PERSON --skeleton <NAME>.
struct FullPlayerAppearanceRow { FullPlayerAppearance appearance; FullPlayerAppearanceAssets assets; };
inline constexpr FullPlayerAppearanceRow kFullPlayerAppearances[] = {
    {FullPlayerAppearance::FirstPerson, {"first_person", 0, 0}},
    // TAYLOR ships in BSP_TORRENS, SOLACE, SCI_HUB, HAB_SHOPPINGCENTRE; elsewhere only where tools/character-assets
    // put her (TECH_COMMS install, or a level package: game/level_package.h). Not the distinct TAYLOR_GP rig.
    {FullPlayerAppearance::Taylor,  {"taylor", 0x6D1DCF62u, AppearanceHash("TAYLOR")}},
    // TECH_COMMS, TECH_HUB, SCI_HUB, HAB_SHOPPINGCENTRE.
    {FullPlayerAppearance::Ricardo, {"ricardo", 0x43CE0A75u, AppearanceHash("RICARDO")}},
    // SCI_HOSPITALUPPER (M09_Pt02 NPC_Dr_Khulman; DRKHULMAN is the game's own spelling).
    {FullPlayerAppearance::Kuhlman, {"kuhlman", 0x9F0D98F5u, AppearanceHash("DRKHULMAN")}},
    // SCI_ANDROIDLAB (also BSP_TORRENS, SCI_HUB, HAB_SHOPPINGCENTRE). His gameplay rig SAMUELS_GP: the skeleton set of
    // the cutscene one (DisplayModel:SAMUELS C03257C5) switches every persistent act layer but the first off, and the
    // player's update 27C130 reads the gun layer (body+370 slot 3) unchecked: both games faulted at 27C155. The audit tool refuses such a set.
    {FullPlayerAppearance::Samuels, {"samuels", 0xC1EE6634u, AppearanceHash("SAMUELS_GP")}},
    // HAB_AIRPORT (also SOLACE).
    {FullPlayerAppearance::Axel,    {"axel", 0x6B02F8D6u, AppearanceHash("AXEL")}},
    // BSP_LV426_PT01/PT02: everyone there wears a suit, the player too. Meeks (yellow trousers) first: Heyst walks right behind
    // the players and lifts them, and would lift a double. A suit named in the ini counts where the level has it, else auto does.
    {FullPlayerAppearance::SpacesuitMeeks, {"spacesuit_meeks", 0x2E66A1C7u, AppearanceHash("SPACESUIT_MEEKS")}},
    {FullPlayerAppearance::SpacesuitHeyst, {"spacesuit_heyst", 0x50346FFAu, AppearanceHash("SPACESUIT_HEYST")}},
    {FullPlayerAppearance::SpacesuitFoster, {"spacesuit_foster", 0x9791508Au, AppearanceHash("SPACESUIT_FOSTER_GP")}},
    // Taylor in the space suit the player wears: only out of a level package (tools/character-assets/SuitPort.cs), never by name in the
    // ini, only through FullPlayerSuited. The skeleton set ships with the game, unused.
    {FullPlayerAppearance::SuitTaylorWhite, {"suit_taylor", 0xA1405501u, AppearanceHash("SPACESUIT_TAYLOR")}},
    {FullPlayerAppearance::SuitTaylorYellow, {"suit_taylor_y", 0xA1405502u, AppearanceHash("SPACESUIT_TAYLOR")}},
};
inline bool FullPlayerAppearanceIsSuitTaylor(FullPlayerAppearance a) { return a == FullPlayerAppearance::SuitTaylorWhite || a == FullPlayerAppearance::SuitTaylorYellow; }

inline bool GetFullPlayerAppearanceAssets(FullPlayerAppearance appearance, FullPlayerAppearanceAssets& out) {
    for (const auto& row : kFullPlayerAppearances)
        if (row.appearance == appearance) { out = row.assets; return true; }
    return false;
}

inline const char* FullPlayerAppearanceName(FullPlayerAppearance appearance) {
    if (appearance == FullPlayerAppearance::Auto) return "auto";
    FullPlayerAppearanceAssets assets{};
    return GetFullPlayerAppearanceAssets(appearance, assets) ? assets.name : "unknown";
}

// Case-insensitive config value. Empty/"default" keeps the safe original recipe.
inline bool ParseFullPlayerAppearance(const char* text, FullPlayerAppearance& out) {
    if (!text) return false;
    char v[32] = {};
    size_t n = 0;
    while (text[n] && n + 1 < sizeof(v)) {
        const char c = text[n];
        v[n++] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : (c == '-' ? '_' : c);
    }
    if (text[n]) return false;   // longer than any accepted spelling
    if (!*v || !std::strcmp(v, "fp") || !std::strcmp(v, "original") || !std::strcmp(v, "default")) {
        out = FullPlayerAppearance::FirstPerson; return true;
    }
    if (!std::strcmp(v, "auto")) { out = FullPlayerAppearance::Auto; return true; }
    for (const auto& row : kFullPlayerAppearances)
        if (!FullPlayerAppearanceIsSuitTaylor(row.appearance) && !std::strcmp(v, row.assets.name)) { out = row.appearance; return true; }
    return false;
}

// [spawn] remote_appearance = auto (the shipped default). Each PC decides how
// it draws the OTHER player from its own data; nothing goes on the wire.
//  * Taylor wherever her display is registered: levels that ship her, and levels with a verified package
//    (game/level_package.h). In TECH_COMMS without such a package only with the verified Taylor-appended COMMANDS.PAK
//    (tech_comms_scope::TaylorArchive), which the friend kit does not have (`taylorTrusted`).
//  * Otherwise the first registered of the rows after her, Ricardo first: stock game data.
//  * Otherwise the original first-person recipe, a partner of arms and legs (no torso, no head).
struct FullPlayerAutoAppearance {
    FullPlayerAppearance appearance = FullPlayerAppearance::FirstPerson;
    const char* reason = "";
};
inline bool FullPlayerAppearanceIsSuit(FullPlayerAppearance a) {
    return a == FullPlayerAppearance::SpacesuitHeyst || a == FullPlayerAppearance::SpacesuitMeeks || a == FullPlayerAppearance::SpacesuitFoster;
}
template<class Registered>
FullPlayerAutoAppearance ResolveFullPlayerAppearanceAuto(tech_comms_scope::ArchiveKind archive,
        bool taylorTrusted, Registered&& registered) {
    using tech_comms_scope::ArchiveKind;
    for (const auto& row : kFullPlayerAppearances) {
        if (row.appearance == FullPlayerAppearance::FirstPerson || FullPlayerAppearanceIsSuitTaylor(row.appearance) || !registered(row.assets.displayTemplate)) continue;
        switch (row.appearance) {
        case FullPlayerAppearance::Taylor:
            if (!taylorTrusted) continue;
            return {row.appearance, archive == ArchiveKind::Taylor ? "taylor_archive" : "taylor_registered"};
        case FullPlayerAppearance::Ricardo:
            return {row.appearance, archive == ArchiveKind::Taylor ? "taylor_display_not_registered" :
                                    archive == ArchiveKind::Stock ? "stock_archive" : "archive_not_verified"};
        default:
            return {row.appearance, "level_without_taylor_or_ricardo"};
        }
    }
    return {FullPlayerAppearance::FirstPerson, "no_full_body_display_registered"};
}

// The only recipes whose player act coverage was verified offline: the captured
// FP player request (anim_set 1ST_PERSON, tree HUMANOID, skeleton FEMALEFP,
// is_player, THE_PLAYER profile) and the same player in her spacesuit (HAB_AIRPORT, ENG_TOWPLATFORM,
// BSP_TORRENS, BSP_LV426: 1ST_PERSON_SPACESUIT with SPACESUITFP, the same blend sets and player acts).
inline bool FullPlayerRecipeIsFirstPerson(const uint8_t (&request)[0xF0]) {
    uint32_t anim = 0, tree = 0, low = 0, high = 0;
    std::memcpy(&anim, request + 0x14, 4); std::memcpy(&tree, request + 0x18, 4);
    std::memcpy(&low, request + 0x20, 4);  std::memcpy(&high, request + 0x24, 4);
    const bool plain = anim == AppearanceHash("1ST_PERSON") && low == AppearanceHash("FEMALEFP"),
               suit = anim == AppearanceHash("1ST_PERSON_SPACESUIT") && low == AppearanceHash("SPACESUITFP");
    return request[0x4C] == 1 && !std::memcmp(request + 0xA4, "THE_PLAYER\0", 11) &&
        tree == AppearanceHash("HUMANOID") && high == low && (plain || suit);
}
// The player of this request wears the space suit.
inline bool FullPlayerRecipeIsSuit(const uint8_t (&request)[0xF0]) {
    uint32_t anim = 0; std::memcpy(&anim, request + 0x14, 4);
    return FullPlayerRecipeIsFirstPerson(request) && anim == AppearanceHash("1ST_PERSON_SPACESUIT");
}
// Taylor, but in the suit ([spawn] remote_suit). Both games run the same change of clothes before a copy is made again (net/local_swap.h), so
// this PC's own captured player says what the partner wears. Her jumpsuit whenever anything is missing. ownDisplay: the captured player's model,
// SPACESUIT_YELLOW_RIPLEY_FP is the yellow one. flashback: the suits there belong to the story.
inline constexpr uint32_t kYellowSuitDisplay = 0x0AB26154u;
template<class Registered>
FullPlayerAppearance FullPlayerSuited(FullPlayerAppearance chosen, bool wanted, bool wearsSuit, uint32_t ownDisplay, bool flashback, Registered&& registered) {
    if (chosen != FullPlayerAppearance::Taylor || !wanted || !wearsSuit || flashback) return chosen;
    FullPlayerAppearanceAssets assets{};
    if (ownDisplay == kYellowSuitDisplay && GetFullPlayerAppearanceAssets(FullPlayerAppearance::SuitTaylorYellow, assets) && registered(assets.displayTemplate)) return FullPlayerAppearance::SuitTaylorYellow;
    return GetFullPlayerAppearanceAssets(FullPlayerAppearance::SuitTaylorWhite, assets) && registered(assets.displayTemplate) ? FullPlayerAppearance::SuitTaylorWhite : chosen;
}
// Native-registry availability decides whether a non-default appearance can be
// used. The remote receiver falls back to the original recipe (the remote
// player must still exist); explicit local experiments refuse instead.
struct FullPlayerAppearanceChoice {
    FullPlayerAppearance appearance = FullPlayerAppearance::FirstPerson;
    bool refused = false, fellBack = false;
    const char* reason = "";
};
inline FullPlayerAppearanceChoice ChooseFullPlayerAppearance(FullPlayerAppearance requested,
        bool recipeIsFirstPerson, bool displayRegistered, bool allowFallback) {
    FullPlayerAppearanceAssets assets{};
    if (!GetFullPlayerAppearanceAssets(requested, assets))
        return {FullPlayerAppearance::FirstPerson, !allowFallback, allowFallback, "unknown_appearance"};
    if (requested == FullPlayerAppearance::FirstPerson)
        return {requested, false, false, "configured_first_person"};
    const char* problem = !recipeIsFirstPerson ? "captured_recipe_not_first_person"
                        : !displayRegistered ? "display_template_not_registered" : nullptr;
    if (!problem) return {requested, false, false, "display_template_registered"};
    return {FullPlayerAppearance::FirstPerson, !allowFallback, allowFallback, problem};
}

// Applies an appearance to a request already prepared from `source` by
// PrepareFullPlayerCopy[At]. Writes only +20/+24; the caller submits entityId.
// first_person passes the captured entity through exactly as before.
// Refuses without writing if the asset fields were changed by someone else.
inline bool ApplyFullPlayerAppearance(const uint8_t (&source)[0xF0], uint8_t (&request)[0xF0],
        FullPlayerAppearance appearance, uint32_t capturedEntity, uint32_t& entityId) {
    FullPlayerAppearanceAssets assets{};
    if (!GetFullPlayerAppearanceAssets(appearance, assets) ||
        std::memcmp(request + 0x14, source + 0x14, 8) || std::memcmp(request + 0x20, source + 0x20, 8))
        return false;
    if (appearance == FullPlayerAppearance::FirstPerson) { entityId = capturedEntity; return true; }
    if (!FullPlayerRecipeIsFirstPerson(source) || !assets.displayTemplate || !assets.skeleton) return false;
    std::memcpy(request + 0x20, &assets.skeleton, 4);
    std::memcpy(request + 0x24, &assets.skeleton, 4);
    entityId = assets.displayTemplate;
    return true;
}
}
