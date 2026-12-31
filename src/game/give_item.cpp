#include "game/give_item.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/game_state.h"
#include "game/npc_position_native.h"
#include "game/spectate.h"
#include "net/give_item_wire.h"
#include "net/transport.h"
#include "render/hud_notice_policy.h"
#include "core/config.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <xinput.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace gi = give_item;
// RVAs as in twin_items.cpp and full_player_equipment.cpp (retail SHA256 dde66521...): 3AA4E0 grant (inventory, item, n), 38DEA0 debit of one
// (inventory, item, flag), 38E580 rounds of a weapon and kind (inventory, weapon, n, kind, consume), 3D7860 slot select (controller, slot, draw, 0).
constexpr uint32_t kWorld = 0x12F0C88, kGrant = 0x3AA4E0, kDebit = 0x38DEA0, kRounds = 0x38E580, kSlot = 0x3D7860, kPlayerVt = 0xEF5D80, kAmmoVt = 0xEF40B0, kCatalogVt = 0xEF3EA4;
constexpr uint32_t kInput = 0x1359B44, kMovesOn = 0x48 + 0x294E, kAuthoredAction = 0xEADB58, kHolster = 10, kHeldSlot = 9;
using GrantFn = bool(__thiscall*)(void*, uintptr_t, uint32_t); using DebitFn = uint32_t(__thiscall*)(void*, uintptr_t, unsigned);
using RoundsFn = uint32_t(__thiscall*)(void*, uintptr_t, uint32_t, uint32_t, unsigned); using SlotFn = void(__thiscall*)(void*, unsigned, unsigned, unsigned);
uintptr_t base = 0; int fits = -1;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Copy(uintptr_t at, void* out, size_t n) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }

gi::Open open; gi::Known known; gi::Message inbox[8]; unsigned inCount = 0; gi::Message outbox[8]; unsigned outCount = 0;      // under `lock`
uint64_t peer = 0, authority = 0; bool live = false, hosts = false; uint32_t serial = 0, owed = 0, generation = 0; uint8_t owedItem = 0;
std::atomic<bool> asked{false}, promptUsed{false}; std::string said; uint32_t saidAt = 0;
struct Stats { uint32_t offered = 0, given = 0, back = 0, received = 0, refused = 0, late = 0, again = 0, rejected = 0, lostBack = 0; const char* last = "idle"; } stats;

void Say(const char* text) { Lock l; said = text; saidAt = GetTickCount() | 1; AIMP_INFO("give item: %s", text); }
bool Fits() {
    if (fits >= 0) return fits != 0;
    const uint8_t grant[] = {0x8B, 0x44, 0x24, 0x04, 0x85, 0xC0, 0x75, 0x05, 0x32, 0xC0, 0xC2, 0x08, 0x00}, slot[] = {0x53, 0x8A, 0x5C, 0x24, 0x10, 0x56, 0x57}; uint8_t a[13]{}, b[7]{}, c = 0, d = 0;
    // The debit is a function this mod hooks: its first byte is retail's or our jump.
    fits = Copy(base + kGrant, a, 13) && !std::memcmp(a, grant, 13) && Copy(base + kSlot, b, 7) && !std::memcmp(b, slot, 7) && Copy(base + kDebit, &c, 1) && (c == 0x53 || c == 0xE9) && Copy(base + kRounds, &d, 1);
    if (!fits) AIMP_WARN("give item: the game's inventory functions are not where they should be; off");
    return fits != 0;
}
bool NameOf(uintptr_t item, char* out, size_t n) {
    out[0] = 0; const auto text = Word(item + 8); if (!text) return false;
    for (size_t i = 0; i + 1 < n; ++i) { if (!Copy(text + i, out + i, 1)) return false; if (!out[i]) return true; }
    out[n - 1] = 0; return false;
}
struct Side { uintptr_t inventory = 0, body = 0, controller = 0; };
bool OwnSide(Side& s) {
    const auto world = Word(base + kWorld); s.inventory = world ? Word(world + 0x44) : 0; s.body = s.inventory ? Word(s.inventory + 0x3BC0) : 0;
    if (!s.body || s.body != npc_position_native::NativePlayer(base, Read) || Word(s.body) != base + kPlayerVt || !(Word(s.body + 0x33C) & 0xFFFF)) return false;
    s.controller = Word(s.body + 0x1100); return s.controller && Word(s.controller + 0x1528) == s.body;
}
uintptr_t RowOf(uintptr_t inventory, const char* name, uint32_t* have) {
    if (have) *have = 0;
    for (unsigned i = 0; i < 34; ++i) { char text[32]; const auto item = Word(inventory + 0x68 + 20 * i);
        if (item && NameOf(item, text, sizeof(text)) && !std::strcmp(text, name)) { if (have) *have = Word(inventory + 0x70 + 20 * i); return item; } }
    return 0;
}
uintptr_t InCatalog(const char* name) {
    const auto world = Word(base + kWorld), catalog = world ? Word(world + 0x40) : 0; if (!catalog || Word(catalog) != base + kCatalogVt) return 0;
    uintptr_t node = Word(catalog + 4); for (unsigned n = 0; node && n < 4096; ++n, node = Word(node + 8)) { char text[32]; const auto item = Word(node); if (item && NameOf(item, text, sizeof(text)) && !std::strcmp(text, name)) return item; }
    return 0;
}
uint32_t Have(const Side& s, unsigned item) { uint32_t n = 0; RowOf(s.inventory, gi::Items[item].name, &n); return n <= 100000 ? n : 0; }
// How many really came in: the game stops at the item's own limit.
uint32_t Grant(const Side& s, unsigned item, uint32_t count) {
    const auto entry = InCatalog(gi::Items[item].name); if (!entry || !count) return 0;
    const auto before = Have(s, item); reinterpret_cast<GrantFn>(base + kGrant)(reinterpret_cast<void*>(s.inventory), entry, count); const auto after = Have(s, item);
    return after > before ? after - before : 0;
}
uint32_t Take(const Side& s, unsigned item, uint32_t count) {
    uint32_t have = 0; const auto entry = RowOf(s.inventory, gi::Items[item].name, &have); if (!entry || have < count || !count) return 0;
    auto* const inventory = reinterpret_cast<void*>(s.inventory);
    if (gi::Items[item].sort == gi::Sort::Ammo) { if (Word(entry) == base + kAmmoVt) reinterpret_cast<RoundsFn>(base + kRounds)(inventory, Word(entry + 0x50), count, Word(entry + 0x54), 1); }
    else {
        // The last one of what is in the hand: the hand is emptied first, as by the item menu, or it holds what is no longer there.
        if (have == count && Word(s.controller + 0x150C) == kHeldSlot) reinterpret_cast<SlotFn>(base + kSlot)(reinterpret_cast<void*>(s.controller), kHolster, 0, 0);
        for (uint32_t i = 0; i < count; ++i) reinterpret_cast<DebitFn>(base + kDebit)(inventory, entry, 1);
    }
    const auto after = Have(s, item); return have > after ? have - after : 0;
}
void StockOf(const Side& s, gi::Stock& out) {
    for (unsigned i = 0; i < 34; ++i) { char text[32]; const auto item = Word(s.inventory + 0x68 + 20 * i); int k;
        if (item && NameOf(item, text, sizeof(text)) && (k = gi::Find(text)) >= 0) { out.have[k] = Word(s.inventory + 0x70 + 20 * i); out.limit[k] = Word(item + 0x1C); } }
    if (FullPlayerNativeContext c; FullPlayerCopyContext(c, true) && c.inventory) for (unsigned i = 0; i < 34; ++i) { char text[32]; const auto item = Word(c.inventory + 0x68 + 20 * i); int k;
        if (item && NameOf(item, text, sizeof(text)) && (k = gi::Find(text)) >= 0) out.friendHas[k] = Word(c.inventory + 0x70 + 20 * i); }
    const auto slot = Word(s.controller + 0x150C); char text[32];
    if (slot == kHeldSlot) { const auto runtime = Word(s.controller + 4 * kHeldSlot), item = runtime ? Word(runtime + 0x44) : 0; if (item && NameOf(item, text, sizeof(text))) { const int k = gi::Find(text); if (k >= 0 && gi::Items[k].sort == gi::Sort::Held) out.held = k; } }
    else if (slot < 7 && slot != 6) if (const auto gun = Word(s.controller + 4 * slot)) {
        const auto weapon = Word(gun + 0x44), kind = Word(gun + 0xD0);
        for (unsigned i = 0; i < 34; ++i) { const auto item = Word(s.inventory + 0x68 + 20 * i); if (item && Word(item) == base + kAmmoVt && Word(item + 0x50) == weapon) { out.gun = true; if (Word(item + 0x54) == kind && NameOf(item, text, sizeof(text))) out.ammo = gi::Find(text); } }
        if (slot != 2) out.gun = true;
    }
}
// In metres to the partner's body here; -1: there is none. `looks`: the camera is on it.
float Partner(const Side& s, bool& looks) {
    looks = false; FullPlayerNativeContext c; float a[3]{}, b[3]{}; if (!FullPlayerCopyContext(c, true) || !c.body || !Copy(s.body + 0x70, a, 12) || !Copy(c.body + 0x70, b, 12)) return -1;
    const float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2], flat = std::sqrt(x * x + z * z); const auto view = GameState::Get().LocalPose();
    looks = flat < .3f || (std::sin(view.yaw) * x + std::cos(view.yaw) * z) / flat >= gi::kLookCos;
    return std::sqrt(flat * flat + y * y);
}
bool Free(const Side& s) { return Word(Word(s.body + 0x36C)) != base + kAuthoredAction && !Word(s.body + 0x427C) && !(Word(s.body + 0x294) >> 24); }
void Send(const gi::Message& m) { Lock l; if (outCount < std::size(outbox)) outbox[outCount++] = m; }

void Give(const Side& s, bool pad) {
    hud_notice::Input state; SpectateHud(state); if (state.down || state.partnerDown || state.gameOver) { stats.last = "down"; return; }
    { Lock l; if (open.on) { stats.last = "one_is_on_its_way"; return; } }
    bool looks = false; const float away = Partner(s, looks);
    if (away < 0 || away > gi::kReachM || !looks) { stats.last = away < 0 ? "no_partner" : looks ? "too_far" : "not_looking"; if (!pad && away >= 0 && away < 6) Say("Go close to your friend and look at them to give something."); return; }
    if (!Free(s)) { stats.last = "busy"; return; }
    gi::Stock stock; StockOf(s, stock); const auto c = gi::Choose(stock);
    if (c.item < 0) { stats.last = "nothing_to_give"; Say(stock.gun ? "You have no spare ammunition for this weapon to give." : "You have nothing in your hand to give."); return; }
    const uint32_t taken = Take(s, unsigned(c.item), c.count); if (!taken) { stats.last = "not_taken"; return; }
    gi::Message m; { Lock l; if (!++serial) ++serial; m.serial = serial; m.item = uint8_t(c.item); m.count = taken; open.Begin(m.serial, m.item, taken, GetTickCount()); ++stats.offered; stats.last = "offered"; } Send(m);
    AIMP_INFO("give item: %u of %s offered (%u left)", taken, gi::Items[c.item].name, Have(s, unsigned(c.item)));
}
void Back(const Side& s, uint8_t item, uint32_t count) { const auto got = Grant(s, item, count); Lock l; stats.back += got; stats.lostBack += count - got; }
void Handle(const Side& s, const gi::Message& m) {
    char amount[64], text[96];
    if (m.kind == gi::Kind::Offer) {
        gi::Message answer; bool again = false; { Lock l; if (const auto* a = known.Of(m.serial)) { answer = *a; again = true; ++stats.again; } }
        if (!again) {
            bool looks = false; bool isHost; { Lock l; isHost = hosts; } hud_notice::Input state; SpectateHud(state); const float away = Partner(s, looks);
            answer.kind = gi::Kind::Answer; answer.serial = m.serial; answer.item = m.item;
            if (state.down || state.gameOver) answer.why = gi::Why::NotNow;
            else if (isHost && (away < 0 || away > gi::kReachHostM)) answer.why = gi::Why::TooFar;
            else { answer.count = Grant(s, m.item, m.count); if (!answer.count) answer.why = gi::Why::Full; }
            { Lock l; known.Keep(answer); if (answer.count) stats.received += answer.count; else ++stats.refused; stats.last = answer.count ? "received" : "could_not_take"; }
            gi::Amount(amount, sizeof(amount), m.item, answer.count ? answer.count : m.count);
            if (answer.count) std::snprintf(text, sizeof(text), "Your friend gave you %s.", amount); else std::snprintf(text, sizeof(text), "Your friend offers %s. You cannot carry more.", amount);
            if (answer.why == gi::Why::Taken || answer.why == gi::Why::Full) Say(text);
        }
        Send(answer); return;
    }
    int back; { Lock l; back = open.Answer(m); if (back >= 0) { stats.given += m.count; stats.last = m.count ? "given" : "came_back"; } }
    if (back < 0) return;
    if (back) Back(s, m.item, uint32_t(back));
    gi::Amount(amount, sizeof(amount), m.item, m.count);
    if (m.count) std::snprintf(text, sizeof(text), "You gave your friend %s.", amount);
    else std::snprintf(text, sizeof(text), "%s", m.why == gi::Why::Full ? "Your friend cannot carry more of that." : "Your friend cannot take that now.");
    Say(text);
}
// The key's way down, or the pad's use button held; with the game in front.
enum class Press { None, Key, Pad };
Press Pressed() {
    if (asked.exchange(false)) return Press::Key;
    static bool was = true; static uint32_t lastAt = 0, padAgain = 0; static gi::Hold hold; const auto now = GetTickCount();
    if (twin::Active()) return Press::None;
    if (promptUsed.exchange(false)) hold.Prompt();
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); if (pid != GetCurrentProcessId()) { was = true; hold = {}; return Press::None; }
    const int key = Config::Get().giveKey; const bool down = key > 0 && key < 256 && (GetAsyncKeyState(key) & 0x8000);
    const bool edge = down && !was && now - lastAt >= gi::kPressMs; was = down; if (edge) { lastAt = now; return Press::Key; }
    using GetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    static const auto get = [] { const auto dll = LoadLibraryW(L"xinput1_4.dll"); return dll ? reinterpret_cast<GetState>(GetProcAddress(dll, "XInputGetState")) : nullptr; }();
    if (!Config::Get().givePad || !get || (padAgain && int32_t(now - padAgain) < 0)) return Press::None;      // asking for a pad that is not there is slow
    XINPUT_STATE pad{}; if (get(0, &pad) != ERROR_SUCCESS) { padAgain = (now + 10000) | 1; hold = {}; return Press::None; }
    padAgain = 0; return hold.Step((pad.Gamepad.wButtons & XINPUT_GAMEPAD_A) != 0, now) ? Press::Pad : Press::None;
}
}  // namespace

void GiveItemPhase(uintptr_t image, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !image || !Config::Get().giveItems) return;
    base = image; bool on; { Lock l; on = live; if (!on && !owed) { inCount = 0; return; } }
    const auto press = on ? Pressed() : Press::None; gi::Message in[std::size(inbox)]; unsigned n = 0; bool late = false; uint32_t back = 0; uint8_t backItem = 0; gi::Message again; bool say = false;
    const auto now = GetTickCount();
    {
        Lock l;
        // Another world (a level, a save): the inventory that comes with it is the one of before or after; what is still out goes into it.
        if (const auto g = CharacterSpawnGeneration(); g != generation) { generation = g; inCount = 0; known = {}; }
        if (on && open.Late(now)) { late = true; ++stats.late; stats.last = "no_answer"; owedItem = open.item; owed += open.GiveUp(); }
        else if (on && open.Again(now)) { say = true; again.serial = open.serial; again.item = open.item; again.count = open.count; }
        if (press == Press::None && !inCount && !owed && !say) return;
    }
    Side s; if (!Fits() || !OwnSide(s)) return;                      // asked again next frame; nothing is dropped
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
    if (Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager)) {
        { Lock l; n = inCount; std::memcpy(in, inbox, sizeof(gi::Message) * n); inCount = 0; back = owed; backItem = owedItem; owed = 0; }
        if (back) Back(s, backItem, back);
        if (late) Say("Your friend's game did not answer. You keep it.");
        if (say) Send(again);
        for (unsigned i = 0; i < n; ++i) Handle(s, in[i]);
        uint8_t moves = 0; const auto input = Word(base + kInput);
        if (press != Press::None && (!input || !Copy(input + kMovesOn, &moves, 1) || moves || twin::Active())) Give(s, press == Press::Pad);      // not while a screen has the directions
    }
    LeaveCriticalSection(section);
}
void GiveItemPromptUsed() { promptUsed = true; }
// The session is over or the friend is gone: what was still out comes back at the next frame with a player.
void GiveItemReset() { Lock l; if (open.on) { owedItem = open.item; owed += open.GiveUp(); } live = false; peer = 0; inCount = outCount = 0; known = {}; asked = false; }
void GiveItemTick(uint64_t auth, const uint64_t* admitted, unsigned count, bool gameplay) {
    const auto self = SteamTransport::Get().SelfSteamId(); gi::Message send[std::size(outbox)]; unsigned n = 0; uint64_t to = 0;
    {
        Lock l; to = 0; if (auth && self && gameplay && Config::Get().giveItems) { if (auth != self) to = auth; else for (unsigned i = 0; i < count && !to; ++i) if (admitted && admitted[i] && admitted[i] != self) to = admitted[i]; }
        if (peer != to) { if (open.on) { owedItem = open.item; owed += open.GiveUp(); } known = {}; inCount = 0; if (!serial) serial = GetTickCount() | 1; }
        peer = to; live = to != 0; hosts = auth == self; authority = auth; if (!live) { outCount = 0; return; }
        n = outCount; std::memcpy(send, outbox, sizeof(gi::Message) * n); outCount = 0;
    }
    for (unsigned i = 0; i < n; ++i) { uint8_t bytes[gi::Bytes]; if (const auto size = gi::Encode(send[i], bytes, sizeof(bytes))) SteamTransport::Get().Send(to, bytes, size, P2PSend::Reliable); }
}
bool GiveItemReceive(uint64_t, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != gi::Magic) return false;
    gi::Message m; const bool ok = gi::Decode(data, size, m); Lock l; if (!ok || !live || inCount >= std::size(inbox)) { ++stats.rejected; return true; }
    inbox[inCount++] = m; return true;
}
std::string GiveItemNotice() { Lock l; if (saidAt && GetTickCount() - saidAt < gi::kSayMs) return said; saidAt = 0; return {}; }
const char* GiveItemTwinCommand() { if (!Config::Get().giveItems) return "give_items_off"; asked = true; return "give_queued"; }
std::string GiveItemJson() {
    Lock l; char out[420]; std::snprintf(out, sizeof(out), "{\"enabled\":%s,\"live\":%s,\"open\":%s,\"owed\":%u,\"offered\":%u,\"given\":%u,\"back\":%u,\"lostBack\":%u,\"received\":%u,\"refused\":%u,\"late\":%u,\"again\":%u,\"rejected\":%u,\"last\":\"%s\"}",
        Config::Get().giveItems ? "true" : "false", live ? "true" : "false", open.on ? "true" : "false", owed, stats.offered, stats.given, stats.back, stats.lostBack, stats.received, stats.refused, stats.late, stats.again, stats.rejected, stats.last);
    return out;
}
}  // namespace aimp
