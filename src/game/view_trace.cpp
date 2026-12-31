#include "game/view_trace.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/full_player_ownership.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
namespace aimp { namespace {
constexpr uintptr_t kLink = 0x5271C0, kPair = 0x4C3360;
struct Class { uint32_t vt; const char* name; };
constexpr Class kClasses[] = {      // vtables by RTTI
    {0xF1647C, "CameraShake"}, {0xFA8C0C, "ScreenFadeOutToBlackTimed"}, {0xFA9A8C, "ScreenFadeInTimed"}, {0xFA7D8C, "FullScreenOverlay"}, {0xFA1BAC, "ColourSettings"},
    {0xFA2A2C, "VignetteSettings"}, {0xFA812C, "DepthOfFieldSettings"}, {0xFA180C, "BloomSettings"}, {0xFA268C, "FilmGrainSettings"}, {0xFA2DCC, "DistortionSettings"},
    {0xFA764C, "FullScreenBlurSettings"}, {0xFA84CC, "ChromaticAberrations"}, {0xFA9E2C, "LowResFrameCapture"}, {0xFAA1CC, "BlendLowResFrame"},
    {0xF2BA6C, "PlayerCameraMonitor"}, {0xF2BE14, "ScreenEffectEventMonitor"}, {0xFBE8B4, "CameraResource"}, {0xF1731C, "ControllableRange"},
};
uintptr_t image = 0;
bool installed = false, attempted = false;
SRWLOCK lock = SRWLOCK_INIT;
struct Command { const char* type; uint32_t leaf, parent, pin, fromLeaf, fromParent, key; uint32_t at, count; bool window; };
Command commands[96];
unsigned commandCount = 0, commandsLost = 0;
char label[48] = "";
bool on = false, rest = false;
uint32_t since = 0;
// One object of the camera, word by word.
constexpr unsigned kWords = 160, kObjects = 18;
struct Object { uintptr_t at; uint32_t vt; char name[20]; unsigned words; uint32_t first[kWords]; float low[kWords], high[kWords]; uint16_t changes[kWords]; uint32_t last[kWords]; bool gone; };
Object objects[kObjects];
unsigned objectCount = 0, frames = 0, cameraChanges = 0, joined = 0;
uintptr_t shown = 0;

uint32_t Word(uintptr_t at) {
    uint32_t v = 0;
    __try { v = *reinterpret_cast<const uint32_t*>(at); } __except (EXCEPTION_EXECUTE_HANDLER) { v = 0; }
    return v;
}
bool Read(uintptr_t at, void* out, size_t n) {
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool PairOf(uintptr_t entity, uint32_t (&pair)[2]) {
    using Fn = uint32_t*(__thiscall*)(void*, uint32_t*);
    __try { reinterpret_cast<Fn>(image + kPair)(reinterpret_cast<void*>(entity), pair); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { pair[0] = pair[1] = 0; return false; }
}
const char* ClassOf(uintptr_t entity) {
    const uint32_t vt = Word(entity) - uint32_t(image);
    for (const auto& c : kClasses) if (c.vt == vt) return c.name;
    return nullptr;
}
struct Link { uint32_t pin; float delay; uintptr_t target; uint32_t next; };
using LinkFn = void(__thiscall*)(void*, const uintptr_t*, const uint32_t*, const Link*, uintptr_t, double, uint32_t);
LinkFn originalLink = nullptr;
void Note(const uintptr_t* source, const uint32_t* key, const Link* link) {
    Link l{};
    if (!link || !Read(reinterpret_cast<uintptr_t>(link), &l, sizeof(l)) || !l.target) return;
    const auto entity = Word(l.target + 0xC);
    const char* type = entity ? ClassOf(entity) : nullptr;
    if (!type) return;
    uint32_t to[2]{}, from[2]{};
    PairOf(entity, to);
    const auto handle = source ? Word(reinterpret_cast<uintptr_t>(source)) : 0;
    if (const auto e = handle ? Word(handle + 0xC) : 0) PairOf(e, from);
    const uint32_t out = key ? Word(reinterpret_cast<uintptr_t>(key)) : 0;
    const bool window = g_ownershipWindowDepth > 0;
    AcquireSRWLockExclusive(&lock);
    bool fresh = on;
    if (on) {
        for (unsigned i = 0; i < commandCount; ++i) {
            auto& c = commands[i];
            if (c.type == type && c.leaf == to[0] && c.parent == to[1] && c.pin == l.pin && c.fromLeaf == from[0] && c.fromParent == from[1] && c.key == out) { ++c.count; fresh = false; break; }
        }
        if (fresh) {
            if (commandCount < 96) commands[commandCount++] = {type, to[0], to[1], l.pin, from[0], from[1], out, uint32_t(GetTickCount() - since), 1, window};
            else ++commandsLost;
        }
    }
    ReleaseSRWLockExclusive(&lock);
    if (fresh) AIMP_INFO("view trace [%s]: %s %08X:%08X pin %08X, from %08X:%08X output %08X%s", label, type, to[0], to[1], l.pin, from[0], from[1], out, window ? ", while the copy acts" : "");
}
void __fastcall LinkHook(void* self, void*, const uintptr_t* source, const uint32_t* key, const Link* link, uintptr_t message, double delay, uint32_t flags) {
    if (on) Note(source, key, link);
    originalLink(self, source, key, link, message, delay, flags);
}

uintptr_t Shown(uintptr_t manager) {
    uint8_t blending = 0;
    const auto now = Word(manager + 0x1D8), blend = Word(manager + 0x1EC);
    if (blend) Read(blend + 0x78, &blending, 1);
    return blend && blending && now == Word(manager + 0x1E4) && Word(blend + 0x30) ? Word(blend + 0x30) : now;
}
Object* Find(uintptr_t at) { for (unsigned i = 0; i < objectCount; ++i) if (objects[i].at == at) return &objects[i]; return nullptr; }
void Follow(uintptr_t at, const char* name, unsigned words) {
    if (!at) return;
    words = (std::min)(words, kWords);
    uint32_t v[kWords];
    if (!Read(at, v, words * 4)) return;
    auto* o = Find(at);
    if (!o) {
        if (objectCount == kObjects) return;
        o = &objects[objectCount++];
        std::memset(o, 0, sizeof(*o));
        o->at = at; o->vt = v[0] - uint32_t(image); o->words = words;
        strncpy_s(o->name, name, _TRUNCATE);
        for (char& c : o->name) if (c && (c < 32 || c > 126 || c == '"' || c == '\\')) c = '?';
        std::memcpy(o->first, v, words * 4); std::memcpy(o->last, v, words * 4);
        for (unsigned i = 0; i < words; ++i) { float f; std::memcpy(&f, &v[i], 4); o->low[i] = o->high[i] = f; }
        if (rest) { ++joined; o->gone = false; o->changes[0] = 0xFFFF; }       // not there at rest
        return;
    }
    for (unsigned i = 0; i < words; ++i) {
        if (v[i] == o->last[i]) continue;
        o->last[i] = v[i];
        if (o->changes[i] < 0xFFFE) ++o->changes[i];
        float f; std::memcpy(&f, &v[i], 4);
        if (std::isfinite(f)) { if (f < o->low[i]) o->low[i] = f; if (f > o->high[i]) o->high[i] = f; }
    }
}
void Start(const char* name) {
    AcquireSRWLockExclusive(&lock);
    strncpy_s(label, name, _TRUNCATE);
    for (char& c : label) if (c && (c < 33 || c > 126 || c == '"' || c == '\\')) c = '_';
    commandCount = commandsLost = 0; objectCount = frames = cameraChanges = joined = 0; shown = 0; rest = false; since = GetTickCount(); on = true;
    ReleaseSRWLockExclusive(&lock);
}
}

void ViewTraceFrame() {
    if (!on || !installed) return;
    AcquireSRWLockExclusive(&lock);
    if (on) {
        const auto manager = Word(Word(image + 0x12F0C88) + 0x58);
        if (manager) {
            const auto camera = Shown(manager);
            if (shown && camera != shown) ++cameraChanges;
            shown = camera; ++frames;
            Follow(manager, "manager", 140);
            char name[24]{};
            if (camera) { Read(camera + 0xEC, name, 19); Follow(camera, name, 90); }
            const auto list = Word(camera + 0xBC), n = Word(camera + 0xC0);
            for (unsigned i = 0; camera && list && i < n && i < 16; ++i) if (const auto b = Word(list + i * 4)) { std::memset(name, 0, sizeof(name)); Read(b + 0x38, name, 19); Follow(b, name, 155); }
            rest = true;
        }
    }
    ReleaseSRWLockExclusive(&lock);
}
void ViewTraceInstall(uintptr_t base) {
    image = base;
}
namespace {
void Hook() {
    if (attempted || !image) return;
    attempted = true;
    const auto base = image;
    const uint8_t clock[] = {0x55, 0x8B, 0xEC};
    uint8_t is[3]{};
    installed = Read(base + kLink, is, 3) && !std::memcmp(is, clock, 3) && HookFunction(reinterpret_cast<void*>(base + kLink), reinterpret_cast<void*>(&LinkHook), reinterpret_cast<void**>(&originalLink));
    if (installed) AIMP_INFO("view trace: ready (5271C0)"); else AIMP_WARN("view trace: native signature mismatch at 5271C0 (%02X %02X %02X)", is[0], is[1], is[2]);
}
}
const char* ViewTraceTwinCommand(const std::string& command) {
    if (!twin::Active()) return "twin_only";
    const auto what = command.substr(command.find(':') + 1);
    if (what != "off") Hook();
    if (!installed) return "view_trace_not_installed";
    if (what.empty()) return "view_trace_bad_argument";
    if (what == "off") { on = false; return "view_trace_off"; }
    Start(what.c_str());
    return "view_trace_on";
}
std::string ViewTraceJson() {
    char row[256];
    AcquireSRWLockShared(&lock);
    _snprintf_s(row, sizeof(row), _TRUNCATE, "{\"installed\":%s,\"label\":\"%s\",\"on\":%s,\"ms\":%u,\"frames\":%u,\"cameraChanges\":%u,\"joined\":%u,\"lost\":%u,\"commands\":[", installed ? "true" : "false", label,
                on ? "true" : "false", since ? uint32_t(GetTickCount() - since) : 0, frames, cameraChanges, joined, commandsLost);
    std::string out = row;
    for (unsigned i = 0; i < commandCount; ++i) {
        const auto& c = commands[i];
        _snprintf_s(row, sizeof(row), _TRUNCATE, "%s[%u,\"%s\",\"%08X:%08X\",\"%08X\",\"%08X:%08X\",\"%08X\",%u,%d]", i ? "," : "", c.at, c.type, c.leaf, c.parent, c.pin, c.fromLeaf, c.fromParent, c.key, c.count, int(c.window));
        out += row;
    }
    out += "],\"objects\":["; bool first = true;
    for (unsigned k = 0; k < objectCount; ++k) {
        const auto& o = objects[k];
        _snprintf_s(row, sizeof(row), _TRUNCATE, "%s{\"name\":\"%s\",\"vt\":\"%06X\",\"new\":%s,\"changed\":{", first ? "" : ",", o.name, o.vt, o.changes[0] == 0xFFFF ? "true" : "false");
        out += row; first = false; bool f = true;
        for (unsigned i = 1; i < o.words; ++i) if (o.changes[i]) {
            _snprintf_s(row, sizeof(row), _TRUNCATE, "%s\"%03X\":[%u,\"%08X\",%.5g,%.5g]", f ? "" : ",", i * 4, unsigned(o.changes[i]), o.last[i], double(o.low[i]), double(o.high[i]));
            out += row; f = false;
        }
        out += "}}";
    }
    ReleaseSRWLockShared(&lock);
    return out + "]}";
}
}
