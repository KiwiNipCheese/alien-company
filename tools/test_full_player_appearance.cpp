#include "game/full_player_appearance.h"
#include "game/full_player_copy.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
using namespace aimp;

static int checks = 0;
static void Check(bool ok, const char* what) {
    ++checks;
    if (!ok) { std::printf("FAIL full player appearance: %s\n", what); std::exit(1); }
}
static uint32_t Read(const uint8_t* p, int off) { uint32_t v; std::memcpy(&v, p + off, 4); return v; }
static void Put(uint8_t* p, int off, uint32_t v) { std::memcpy(p + off, &v, 4); }

// Synthetic copy of the captured native player recipe (v148 trace #1 values).
static void PlayerRecipe(uint8_t (&r)[0xF0]) {
    for (unsigned i = 0; i < sizeof(r); ++i) r[i] = uint8_t(i ^ 0x5A);
    Put(r, 0x00, 1);                                  // native player request id
    Put(r, 0x14, AppearanceHash("1ST_PERSON"));       // F859E989
    Put(r, 0x18, AppearanceHash("HUMANOID"));         // F864FC82
    Put(r, 0x20, AppearanceHash("FEMALEFP"));         // B116D6A7
    Put(r, 0x24, AppearanceHash("FEMALEFP"));
    Put(r, 0x2C, 0x84F4DFF8u);
    r[0x4C] = 1;
    std::memset(r + 0xA4, 0, 64); std::memcpy(r + 0xA4, "THE_PLAYER", 11);
}

int main() {
    // Hash identities documented in the request audit and the crash trace.
    Check(AppearanceHash("1ST_PERSON") == 0xF859E989u && AppearanceHash("HUMANOID") == 0xF864FC82u &&
          AppearanceHash("FEMALEFP") == 0xB116D6A7u && AppearanceHash("TAYLOR") == 0x07E3DBD2u &&
          AppearanceHash("RICARDO") == 0xA55793BFu, "asset name hashes");

    // --- parsing / names -----------------------------------------------------
    struct { const char* text; FullPlayerAppearance want; } good[] = {
        {"first_person", FullPlayerAppearance::FirstPerson}, {"FIRST-PERSON", FullPlayerAppearance::FirstPerson},
        {"fp", FullPlayerAppearance::FirstPerson}, {"original", FullPlayerAppearance::FirstPerson},
        {"default", FullPlayerAppearance::FirstPerson}, {"", FullPlayerAppearance::FirstPerson},
        {"taylor", FullPlayerAppearance::Taylor}, {"Taylor", FullPlayerAppearance::Taylor},
        {"TAYLOR", FullPlayerAppearance::Taylor}, {"ricardo", FullPlayerAppearance::Ricardo},
    };
    for (const auto& g : good) {
        FullPlayerAppearance a = FullPlayerAppearance::Ricardo;
        if (g.want == FullPlayerAppearance::Ricardo) a = FullPlayerAppearance::FirstPerson;
        Check(ParseFullPlayerAppearance(g.text, a) && a == g.want, g.text);
        FullPlayerAppearance again{};
        Check(ParseFullPlayerAppearance(FullPlayerAppearanceName(a), again) && again == a, "name round trip");
    }
    for (const char* bad : {"ellen", "taylor_gp", "spacesuit", "taylor ", "1", "first_person_extra_long_spelling_x"}) {
        FullPlayerAppearance a = FullPlayerAppearance::Taylor;
        Check(!ParseFullPlayerAppearance(bad, a) && a == FullPlayerAppearance::Taylor, bad);
    }
    {FullPlayerAppearance a{}; Check(!ParseFullPlayerAppearance(nullptr, a), "null text");}
    // --- Taylor in the space suit: only her, only with the switch, the suit on and the packed model, never in the flashback --------------
    {
        using A = FullPlayerAppearance; const uint32_t white = 0xD91CB25Du, yellow = kYellowSuitDisplay;
        const auto all = [](uint32_t) { return true; }; const auto none = [](uint32_t) { return false; };
        const auto whiteOnly = [](uint32_t id) { return id == 0xA1405501u; };
        Check(FullPlayerSuited(A::Taylor, true, true, white, false, all) == A::SuitTaylorWhite, "white suit");
        Check(FullPlayerSuited(A::Taylor, true, true, yellow, false, all) == A::SuitTaylorYellow, "yellow suit");
        Check(FullPlayerSuited(A::Taylor, true, true, yellow, false, whiteOnly) == A::SuitTaylorWhite, "yellow worn, only the white one packed");
        Check(FullPlayerSuited(A::Taylor, true, true, white, false, none) == A::Taylor, "no package: her jumpsuit");
        Check(FullPlayerSuited(A::Taylor, false, true, white, false, all) == A::Taylor, "switched off");
        Check(FullPlayerSuited(A::Taylor, true, false, white, false, all) == A::Taylor, "the suit is off");
        Check(FullPlayerSuited(A::Taylor, true, true, white, true, all) == A::Taylor, "flashback");
        for (const A other : {A::Ricardo, A::SpacesuitMeeks, A::FirstPerson}) Check(FullPlayerSuited(other, true, true, white, false, all) == other, "somebody else stays");
        uint8_t r[0xF0]; PlayerRecipe(r); Check(!FullPlayerRecipeIsSuit(r), "plain player");
        Put(r, 0x14, AppearanceHash("1ST_PERSON_SPACESUIT")); Check(!FullPlayerRecipeIsSuit(r), "half a suit");
        Put(r, 0x20, AppearanceHash("SPACESUITFP")); Put(r, 0x24, AppearanceHash("SPACESUITFP")); Check(FullPlayerRecipeIsSuit(r), "suited player");
        uint8_t q[0xF0]; std::memcpy(q, r, sizeof(q)); uint32_t entity = 0;
        Check(ApplyFullPlayerAppearance(r, q, A::SuitTaylorWhite, white, entity) && entity == 0xA1405501u && Read(q, 0x20) == AppearanceHash("SPACESUIT_TAYLOR") &&
              Read(q, 0x14) == AppearanceHash("1ST_PERSON_SPACESUIT"), "suited request keeps the player's animations");
        A a = A::Ricardo; Check(!ParseFullPlayerAppearance("suit_taylor", a) && !ParseFullPlayerAppearance("suit_taylor_y", a) && a == A::Ricardo, "not a name for the ini");
        Check(ResolveFullPlayerAppearanceAuto(tech_comms_scope::ArchiveKind::Stock, false, [](uint32_t id) { return id >= 0xA1405501u && id <= 0xA1405502u; }).appearance == A::FirstPerson, "auto never takes it by itself");
    }
    Check(!std::strcmp(FullPlayerAppearanceName(FullPlayerAppearance(99)), "unknown"), "unknown name");

    // --- remote_appearance = auto (the dist default) ---------------------------
    for (const char* spelling : {"auto", "AUTO", "Auto"}) {
        FullPlayerAppearance a = FullPlayerAppearance::Taylor;
        Check(ParseFullPlayerAppearance(spelling, a) && a == FullPlayerAppearance::Auto, spelling);
    }
    Check(!std::strcmp(FullPlayerAppearanceName(FullPlayerAppearance::Auto), "auto"), "auto name");
    {FullPlayerAppearance again{}; Check(ParseFullPlayerAppearance(FullPlayerAppearanceName(FullPlayerAppearance::Auto), again) &&
                                         again == FullPlayerAppearance::Auto, "auto name round trip");}
    for (const char* bad : {"automatic", "auto_taylor", "autox"}) {
        FullPlayerAppearance a = FullPlayerAppearance::Ricardo;
        Check(!ParseFullPlayerAppearance(bad, a) && a == FullPlayerAppearance::Ricardo, bad);
    }
    {FullPlayerAppearanceAssets none{}; Check(!GetFullPlayerAppearanceAssets(FullPlayerAppearance::Auto, none),
                                              "auto is a choice, never a request asset set");}
    // An unresolved auto reaching the request path is refused / falls back like an unknown value.
    {const auto c = ChooseFullPlayerAppearance(FullPlayerAppearance::Auto, true, true, true);
     Check(c.appearance == FullPlayerAppearance::FirstPerson && c.fellBack && !std::strcmp(c.reason, "unknown_appearance"),
           "unresolved auto falls back to the original recipe");}
    {const auto c = ChooseFullPlayerAppearance(FullPlayerAppearance::Auto, true, true, false);
     Check(c.refused, "unresolved auto refused for explicit experiments");}
    {
        using tech_comms_scope::ArchiveKind;
        struct Row { ArchiveKind archive; bool taylor, ricardo; FullPlayerAppearance want; const char* reason; } rows[] = {
            // A PC with a Taylor-appended archive, both displays registered.
            {ArchiveKind::Taylor, true, true, FullPlayerAppearance::Taylor, "taylor_archive"},
            {ArchiveKind::Taylor, true, false, FullPlayerAppearance::Taylor, "taylor_archive"},
            // Taylor archive but her models were not registered (partial install): stock Ricardo.
            {ArchiveKind::Taylor, false, true, FullPlayerAppearance::Ricardo, "taylor_display_not_registered"},
            {ArchiveKind::Taylor, false, false, FullPlayerAppearance::FirstPerson, "no_full_body_display_registered"},
            // A stock archive. A registered Taylor (another level) never wins without her archive.
            {ArchiveKind::Stock, false, true, FullPlayerAppearance::Ricardo, "stock_archive"},
            {ArchiveKind::Stock, true, true, FullPlayerAppearance::Ricardo, "stock_archive"},
            {ArchiveKind::Stock, false, false, FullPlayerAppearance::FirstPerson, "no_full_body_display_registered"},
            {ArchiveKind::Unknown, true, true, FullPlayerAppearance::Ricardo, "archive_not_verified"},
            {ArchiveKind::Unreadable, false, true, FullPlayerAppearance::Ricardo, "archive_not_verified"},
            {ArchiveKind::Unreadable, true, false, FullPlayerAppearance::FirstPerson, "no_full_body_display_registered"},
        };
        // Every session level: the human displays its archive registers (read from the 19 COMMANDS.PAK files) and who
        // the partner is there. The eight with none need a level package (game/level_package.h), which registers Taylor.
        constexpr uint32_t T = 0x6D1DCF62u, R = 0x43CE0A75u, K = 0x9F0D98F5u, S = 0xC1EE6634u, A = 0x6B02F8D6u, H = 0x50346FFAu, M = 0x2E66A1C7u, F = 0x9791508Au;
        using L = FullPlayerAppearance;
        struct LevelRow { const char* level; std::initializer_list<uint32_t> displays; L stock; };
        const LevelRow levels[] = {
            {"TECH_HUB", {R}, L::Ricardo}, {"SCI_HUB", {R, T, S}, L::Taylor}, {"SCI_HOSPITALUPPER", {K}, L::Kuhlman},
            {"TECH_RND", {}, L::FirstPerson}, {"TECH_RND_HZDLAB", {}, L::FirstPerson}, {"TECH_MUTHRCORE", {}, L::FirstPerson},
            {"HAB_AIRPORT", {A}, L::Axel}, {"HAB_CORPORATEPENT", {}, L::FirstPerson}, {"HAB_SHOPPINGCENTRE", {R, T, S}, L::Taylor},
            {"SCI_HOSPITALLOWER", {}, L::FirstPerson}, {"SCI_ANDROIDLAB", {S}, L::Samuels}, {"ENG_REACTORCORE", {}, L::FirstPerson},
            {"ENG_ALIEN_NEST", {}, L::FirstPerson}, {"ENG_TOWPLATFORM", {}, L::FirstPerson}, {"SOLACE", {T, A}, L::Taylor},
            {"BSP_TORRENS", {T, S}, L::Taylor}, {"BSP_LV426_PT01", {H, M, F}, L::SpacesuitMeeks}, {"BSP_LV426_PT02", {H, M, F}, L::SpacesuitMeeks},
        };
        for (const auto& l : levels) for (auto archive : {ArchiveKind::Taylor, ArchiveKind::Stock}) {
            const auto has = [&](uint32_t id) { for (uint32_t d : l.displays) if (d == id) return true; return false; };
            Check(ResolveFullPlayerAppearanceAuto(archive, true, has).appearance == l.stock, l.level);
            Check(ResolveFullPlayerAppearanceAuto(archive, true, [&](uint32_t id) { return id == T || has(id); }).appearance ==
                  L::Taylor, l.level);
        }
        {FullPlayerAppearanceAssets k{}; FullPlayerAppearance a{};
         Check(GetFullPlayerAppearanceAssets(FullPlayerAppearance::Kuhlman, k) && k.displayTemplate == 0x9F0D98F5u &&
               k.skeleton == AppearanceHash("DRKHULMAN") && ParseFullPlayerAppearance("kuhlman", a) &&
               a == FullPlayerAppearance::Kuhlman, "kuhlman assets and spelling");}
        for (const auto& r : rows) {
            // TECH_COMMS: she is trusted there only with her archive (or a verified package).
            const auto pick = ResolveFullPlayerAppearanceAuto(r.archive, r.archive == ArchiveKind::Taylor,
                [&](uint32_t id) { return id == 0x6D1DCF62u ? r.taylor : id == 0x43CE0A75u && r.ricardo; });
            Check(pick.appearance == r.want && !std::strcmp(pick.reason, r.reason), r.reason);
            // The resolved value is always a concrete appearance the request path accepts.
            FullPlayerAppearanceAssets assets{};
            Check(GetFullPlayerAppearanceAssets(pick.appearance, assets), "auto resolves to a concrete appearance");
            const auto choice = ChooseFullPlayerAppearance(pick.appearance, true,
                pick.appearance == FullPlayerAppearance::Taylor ? r.taylor : r.ricardo, true);
            Check(choice.appearance == pick.appearance && !choice.fellBack && !choice.refused,
                  "a resolved auto choice passes the existing preflight unchanged");
        }
    }

    // --- asset table -----------------------------------------------------------
    FullPlayerAppearanceAssets fp{}, taylor{}, ricardo{}, none{};
    Check(GetFullPlayerAppearanceAssets(FullPlayerAppearance::FirstPerson, fp) && !fp.displayTemplate && !fp.skeleton, "fp keeps captured assets");
    Check(GetFullPlayerAppearanceAssets(FullPlayerAppearance::Taylor, taylor) &&
          taylor.displayTemplate == 0x6D1DCF62u && taylor.skeleton == 0x07E3DBD2u, "taylor assets");
    Check(GetFullPlayerAppearanceAssets(FullPlayerAppearance::Ricardo, ricardo) &&
          ricardo.displayTemplate == 0x43CE0A75u && ricardo.skeleton == 0xA55793BFu, "ricardo assets");
    Check(!GetFullPlayerAppearanceAssets(FullPlayerAppearance(99), none), "unknown assets");

    // --- recipe recognition --------------------------------------------------
    uint8_t source[0xF0], saved[0xF0];
    PlayerRecipe(source); std::memcpy(saved, source, sizeof(source));
    Check(FullPlayerRecipeIsFirstPerson(source), "player recipe recognized");
    for (int off : {0x14, 0x18, 0x20, 0x24, 0xA4, 0xAA}) {
        source[off] ^= 1; Check(!FullPlayerRecipeIsFirstPerson(source), "mutated recipe rejected"); source[off] ^= 1;
    }
    source[0x4C] = 0; Check(!FullPlayerRecipeIsFirstPerson(source), "is_player required"); source[0x4C] = 1;
    Check(!std::memcmp(source, saved, sizeof(source)), "recognition is read-only");

    // --- application to a prepared full-player request ---------------------------
    const uint32_t capturedEntity = 0xA9B8BAD9u;   // DisplayModel:RIPLEY_FP
    uint8_t prepared[0xF0], out[0xF0];
    Check(PrepareFullPlayerCopy(source, prepared, 42), "prepare");
    for (const auto& row : kFullPlayerAppearances) {
        const auto look = row.appearance;
        FullPlayerAppearanceAssets a{}; GetFullPlayerAppearanceAssets(look, a);
        std::memcpy(out, prepared, sizeof(out));
        uint32_t entity = 0;
        Check(ApplyFullPlayerAppearance(source, out, look, capturedEntity, entity), "apply");
        Check(!std::memcmp(source, saved, sizeof(source)), "source untouched");
        // The v148 regression: the player anim set and tree set are never swapped.
        Check(Read(out, 0x14) == AppearanceHash("1ST_PERSON") && Read(out, 0x18) == AppearanceHash("HUMANOID"),
              "player anim_set/anim_tree_set kept");
        Check(Read(out, 0x14) != AppearanceHash("TAYLOR") && Read(out, 0x14) != AppearanceHash("RICARDO"), "no NPC anim set");
        const uint32_t skeleton = a.skeleton ? a.skeleton : AppearanceHash("FEMALEFP");
        Check(Read(out, 0x20) == skeleton && Read(out, 0x24) == skeleton, "reference skeleton");
        Check(entity == (a.displayTemplate ? a.displayTemplate : capturedEntity), "display template");
        for (int i = 0; i < 0xF0; ++i)
            if (i < 0x20 || i >= 0x28) Check(out[i] == prepared[i], "only +20..+27 may change");
        // Identity, handle, pair, profile and placement come from PrepareFullPlayerCopy.
        Check(Read(out, 0) == 42 && Read(out, 0x0C) == 0 && out[0x10] == 0 && out[0x4C] == 1 &&
              !std::memcmp(out + 0xA4, "THE_PLAYER", 11), "full-player recipe preserved");
    }
    // The old NPC triplet (anim_set swapped after preparation) is refused untouched.
    std::memcpy(out, prepared, sizeof(out));
    Put(out, 0x14, AppearanceHash("TAYLOR"));
    uint8_t before[0xF0]; std::memcpy(before, out, sizeof(out));
    {uint32_t e = 7; Check(!ApplyFullPlayerAppearance(source, out, FullPlayerAppearance::Taylor, capturedEntity, e) && e == 7,
                           "pre-swapped anim set refused");}
    {uint32_t e = 7; Check(!ApplyFullPlayerAppearance(source, out, FullPlayerAppearance::FirstPerson, capturedEntity, e) && e == 7,
                           "pre-swapped anim set refused for fp too");}
    Check(!std::memcmp(before, out, sizeof(out)), "refusal writes nothing");
    std::memcpy(out, prepared, sizeof(out));
    Put(out, 0x24, AppearanceHash("TAYLOR"));
    {uint32_t e = 7; Check(!ApplyFullPlayerAppearance(source, out, FullPlayerAppearance::Ricardo, capturedEntity, e) && e == 7,
                           "pre-swapped skeleton refused");}
    std::memcpy(out, prepared, sizeof(out));
    {uint32_t e = 7; Check(!ApplyFullPlayerAppearance(source, out, FullPlayerAppearance(99), capturedEntity, e) && e == 7,
                           "unknown appearance refused");}
    Check(!std::memcmp(prepared, out, sizeof(out)), "refusals write nothing");
    // first_person is the pre-existing behavior for any captured entity id.
    {uint32_t e = 7; Check(ApplyFullPlayerAppearance(source, out, FullPlayerAppearance::FirstPerson, 0, e) && e == 0 &&
                           !std::memcmp(prepared, out, sizeof(out)), "first person passes the captured entity through");}
    {uint32_t e = 7; Check(ApplyFullPlayerAppearance(source, out, FullPlayerAppearance::Taylor, 0, e) && e == 0x6D1DCF62u,
                           "taylor does not depend on the captured entity");}
    // A captured recipe that is not the verified FP recipe keeps working as itself
    // but cannot take a full-body appearance (its act coverage is unverified).
    uint8_t other[0xF0]; std::memcpy(other, source, sizeof(other));
    Put(other, 0x14, AppearanceHash("1ST_PERSON_SPACESUIT"));
    {   // The player in her own spacesuit (both hashes) does take a body; her anim set stays the suit's.
        uint8_t suit[0xF0], suitOut[0xF0]; std::memcpy(suit, other, sizeof(suit));
        Put(suit, 0x20, AppearanceHash("SPACESUITFP")); Put(suit, 0x24, AppearanceHash("SPACESUITFP"));
        uint32_t e = 0;
        Check(FullPlayerRecipeIsFirstPerson(suit) && PrepareFullPlayerCopy(suit, suitOut, 44) &&
              ApplyFullPlayerAppearance(suit, suitOut, FullPlayerAppearance::SpacesuitHeyst, 0x0AB26154u, e) && e == 0x50346FFAu &&
              Read(suitOut, 0x14) == AppearanceHash("1ST_PERSON_SPACESUIT") &&
              Read(suitOut, 0x20) == AppearanceHash("SPACESUIT_HEYST"), "spacesuit recipe");
        Put(suit, 0x24, AppearanceHash("FEMALEFP"));
        Check(!FullPlayerRecipeIsFirstPerson(suit) && !FullPlayerRecipeIsFirstPerson(other), "mixed recipe refused");
    }
    Check(PrepareFullPlayerCopy(other, prepared, 43), "prepare other recipe");
    std::memcpy(out, prepared, sizeof(out));
    {uint32_t e = 0; Check(ApplyFullPlayerAppearance(other, out, FullPlayerAppearance::FirstPerson, capturedEntity, e) &&
                           e == capturedEntity && !std::memcmp(out, prepared, sizeof(out)), "other recipe as itself");}
    {uint32_t e = 7; Check(!ApplyFullPlayerAppearance(other, out, FullPlayerAppearance::Taylor, capturedEntity, e) && e == 7 &&
                           !std::memcmp(out, prepared, sizeof(out)), "other recipe refuses taylor");}

    // --- a recorded request -----------
    // Trace #1 descriptor of the native player request (id 1) and of the crashing
    // full-player Taylor request (id 10), dwords +000..+0A0 as logged.
    static const uint32_t kPlayer[41] = {
        0x00000001,0x22378631,0x22378632,0x22378630, 0x00000001,0xF859E989,0xF864FC82,0x00000000,
        0xB116D6A7,0xB116D6A7,0xB222F72F,0x84F4DFF8, 0x00000000,0x00000001,0x00000000,0xA21D4E0B,
        0x5E5739EA,0xA6CB83CF,0x00000000,0xCD000001, 0xC1B29880,0x4151FFE1,0xC2276728,0x00000000,
        0xC0490FD3,0x3E560D00,0x00000000,0x00000000, 0x007CEFEC,0x019F4E78,0xFFFFFFFF,0x007CEFD0,
        0x0117D2A5,0x18AD4DA8,0x00AD4E68,0x02012BAC, 0x01226910,0x00000000,0x02012BAC,0x0CF3A9A8,
        0x007CEFF8};
    static const uint32_t kCrashedTaylor[12] = {   // +000..+02C of request id 10
        0x0000000A,0x22378631,0x22378632,0x00000000, 0x00000000,0x07E3DBD2,0xF864FC82,0x00000000,
        0x07E3DBD2,0x07E3DBD2,0xB222F72F,0xA1A0000A};
    uint8_t real[0xF0] = {}, realOut[0xF0];
    std::memcpy(real, kPlayer, sizeof(kPlayer));
    std::memcpy(real + 0xA4, "THE_PLAYER", 11);
    Check(FullPlayerRecipeIsFirstPerson(real), "logged v148 player recipe recognized");
    Check(PrepareFullPlayerCopy(real, realOut, 10), "logged recipe prepares as id 10");
    {uint32_t e = 0; Check(ApplyFullPlayerAppearance(real, realOut, FullPlayerAppearance::Taylor, 0xA9B8BAD9u, e) &&
                           e == 0x6D1DCF62u, "taylor applies to logged recipe");}
    for (int dword = 0; dword < 12; ++dword) {
        const uint32_t now = Read(realOut, dword * 4), then = kCrashedTaylor[dword];
        // The only difference from the crashing request: anim_set stays 1ST_PERSON.
        if (dword == 5) Check(now == 0xF859E989u && then == 0x07E3DBD2u, "+14: 1ST_PERSON now, TAYLOR in the crash");
        else Check(now == then, "id/handle/pair/tree/skeleton identical to v148 request 10");
    }

    // --- selection / fallback ---------------------------------------------------
    for (bool recipe : {false, true}) for (bool registered : {false, true}) for (bool fallback : {false, true}) {
        const auto c = ChooseFullPlayerAppearance(FullPlayerAppearance::FirstPerson, recipe, registered, fallback);
        Check(c.appearance == FullPlayerAppearance::FirstPerson && !c.refused && !c.fellBack, "fp always allowed");
        for (auto look : {FullPlayerAppearance::Taylor, FullPlayerAppearance::Ricardo}) {
            const auto t = ChooseFullPlayerAppearance(look, recipe, registered, fallback);
            if (recipe && registered) {
                Check(t.appearance == look && !t.refused && !t.fellBack, "available appearance chosen");
            } else {
                Check(t.appearance == FullPlayerAppearance::FirstPerson, "unavailable -> first person");
                Check(t.refused == !fallback && t.fellBack == fallback, "remote falls back, explicit refuses");
                Check(!std::strcmp(t.reason, recipe ? "display_template_not_registered" : "captured_recipe_not_first_person"),
                      "fallback reason");
            }
        }
        const auto u = ChooseFullPlayerAppearance(FullPlayerAppearance(99), recipe, registered, fallback);
        Check(u.appearance == FullPlayerAppearance::FirstPerson && u.refused == !fallback && u.fellBack == fallback &&
              !std::strcmp(u.reason, "unknown_appearance"), "unknown appearance");
    }

    // Auto never reaches ApplyFullPlayerAppearance unresolved: refused without writing.
    std::memcpy(out, prepared, sizeof(out));
    {uint32_t e = 7; Check(!ApplyFullPlayerAppearance(source, out, FullPlayerAppearance::Auto, capturedEntity, e) && e == 7 &&
                           !std::memcmp(out, prepared, sizeof(out)), "unresolved auto writes nothing");}

    std::printf("full-player appearance PASS (%d checks): player anim set/tree kept, display+skeleton only, "
                "fallback/refusal policy, auto = Taylor archive/stock Ricardo/first_person; no native execution\n", checks);
    return 0;
}
