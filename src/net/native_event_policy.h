#pragma once
// Native event relay: which retail F2 apply messages the host forwards to its
// client, where their script pairs sit, how player pairs map between the two
// machines, and the host/client decisions. Pure (no Windows, no process
// access); unit-tested by tools/test_native_event_policy.cpp. Design, evidence
// and limits:
//
// F2 messages are apply messages
// addressed by a script pair to one network proxy per character (registry at
// world+00, lookup 3B4E40). Every F2 apply is
//     target = registry(payload pair); if (!target->filter(id)) target->slot(payload)
// and on a character proxy every damage/kill path tests spec+1F ("locally
// owned"): on a passive replica (spec+1F = 0) the same message plays only its
// presentation (impact effect 3B47D0, reaction slot +54, logic messages).
#include <cstdint>
#include <cstring>

namespace aimp::native_event {

// ---------------------------------------------------------------------------
// Script pairs and roles
// ---------------------------------------------------------------------------
struct Pair {
    uint32_t leaf = 0, parent = 0;   // body+54 / body+58, in payload byte order
    bool Valid() const { return leaf || parent; }
    bool operator==(const Pair& o) const { return leaf == o.leaf && parent == o.parent; }
    bool operator!=(const Pair& o) const { return !(*this == o); }
};
inline Pair ReadPair(const uint8_t* p) { Pair r; memcpy(&r.leaf, p, 4); memcpy(&r.parent, p + 4, 4); return r; }
inline void WritePair(uint8_t* p, const Pair& v) { memcpy(p, &v.leaf, 4); memcpy(p + 4, &v.parent, 4); }

// Players are the only characters whose pairs differ between the machines:
// both load the same authored local player (B222F72F:<authored parent>), and
// each builds its copy of the peer under a synthetic pair (character_spawn.cpp:
// parent 0xA1A00000 | per-process id). Authored NPCs and level entities share
// their pair. So a pair travels as a role plus, for Shared, the pair itself.
enum class Role : uint8_t { Shared = 0, HostPlayer = 1, ClientPlayer = 2 };
constexpr uint8_t kRoleCount = 3;
inline const char* RoleName(Role r) { return r == Role::HostPlayer ? "host_player" : r == Role::ClientPlayer ? "client_player" : "shared"; }
struct Players { Pair local, copy; };   // this machine's own player, its native copy of the peer

inline Role RoleOnHost(const Pair& p, const Players& host)
{
    if (host.local.Valid() && p == host.local) return Role::HostPlayer;
    if (host.copy.Valid() && p == host.copy) return Role::ClientPlayer;
    return Role::Shared;
}
// The client's pair for a role: the host player is the client's copy of the
// host; the client player is the client's own player. False when that body
// is not known here (no copy yet).
inline bool PairOnClient(Role role, const Pair& wire, const Players& client, Pair& out)
{
    switch (role) {
    case Role::Shared: out = wire; return wire.Valid();
    case Role::HostPlayer: out = client.copy; return client.copy.Valid();
    case Role::ClientPlayer: out = client.local; return client.local.Valid();
    }
    return false;
}

// ---------------------------------------------------------------------------
// The F2 policy: retail apply ids B14..B31 (list order; native_net_stream.h).
// target/source/extra: payload offsets of 8-byte script pairs (-1: none).
// The 8-byte messages B15..B18 hold only the target pair, at +0 (their applies
// 3970B0.. read payload+0); every other F2 apply reads the target at +8.
// ---------------------------------------------------------------------------
enum class Rule : uint8_t { Skip, Relay };
struct Policy {
    uint8_t id;
    Rule rule;
    int8_t target, source, extra;
    uint16_t bytes;              // fixed payload size; B26: maximum (variable)
    const char* name;
    const char* reason;
};
inline constexpr Policy kPolicy[] = {
    {14, Rule::Skip,  8,  0, -1,  16, "struggle",       "paired-action mash (2D90F0): no-op on characters, forwarded by paired-action proxies; the paired lane runs the action natively on both machines"},
    {15, Rule::Skip,  0, -1, -1,   8, "health_depleted","kill when a health component drains (39F880): every machine's own health component emits it; health and death travel on the host outcome lane"},
    {16, Rule::Skip,  0, -1, -1,   8, "unused_16",      "no producer in retail"},
    {17, Rule::Skip,  0, -1, -1,   8, "unused_17",      "no producer in retail"},
    {18, Rule::Skip,  0, -1, -1,   8, "mash",           "paired-action mash (2D9060): no-op on characters"},
    {19, Rule::Relay, 8,  0, -1,  24, "area_kill",      "area/grab kill and area damage (091C00): passive target records the attacker and gets the logic message; the kill itself is owned-only and arrives as host health"},
    {20, Rule::Relay, 8,  0, -1,  20, "logic",          "logic message from an attacker's action (254430) into the target's logic mailbox"},
    {21, Rule::Relay, 8,  0, -1,  20, "logic_notify",   "attacker notification (254380) to the target's +34B4 component"},
    {22, Rule::Skip,  8,  0, -1,  20, "logic_event",    "no producer in retail"},
    {23, Rule::Relay, 8,  0, -1,  36, "melee_hit",      "melee hit (2542E0): attacker record, reaction and logic message; damage owned-only"},
    {24, Rule::Relay, 8,  0, -1,  36, "melee_hit_b",    "melee hit (254240): as B23"},
    {25, Rule::Relay, 8,  0, 16,  60, "bullet_hit",     "bullet hit (094BD0, shoot_character): impact effect and reaction; damage owned-only"},
    {26, Rule::Relay, 8,  0, 16, 312, "pellet_hits",    "pellet hits (094B30, shoot): per-pellet effects and reaction; damage owned-only; variable size"},
    {27, Rule::Skip,  8,  0, -1,  16, "paired_27",      "paired action (accept 3A5E70): reaches only a paired-action proxy; the paired lane begins the same action on the client"},
    {28, Rule::Skip,  8,  0, -1,  20, "paired_28",      "paired action (grab hold, 1 Hz): as B27"},
    {29, Rule::Skip,  8,  0, -1,  36, "paired_29",      "paired action (grab kill): as B27; the kill arrives as host health"},
    {30, Rule::Skip,  8,  0, -1,  24, "damage",         "no producer in retail (plain damage, owned-only)"},
    {31, Rule::Skip,  8,  0, -1,  96, "logic_mailbox",  "no producer in retail (character_send_message_to_logic)"},
};
constexpr unsigned kPolicyCount = sizeof(kPolicy) / sizeof(kPolicy[0]);
constexpr uint8_t kPelletId = 26;
constexpr uint32_t kPelletHead = 0x28, kPelletBytes = 16, kPelletCountOffset = 0x24, kMaxPellets = 17;
constexpr uint32_t kMaxPayload = 312;

inline const Policy* Find(uint8_t id)
{
    for (const Policy& p : kPolicy) if (p.id == id) return &p;
    return nullptr;
}
inline bool Relayed(uint8_t id) { const Policy* p = Find(id); return p && p->rule == Rule::Relay; }

// The exact payload size of a relayed record: fixed, or for B26 the pellet head
// plus count * 16 (the receive copies that many bytes into a 0x138 buffer, so
// count <= 17). -1 when unknown or impossible.
inline int PayloadBytes(uint8_t id, const uint8_t* payload, uint32_t available)
{
    const Policy* p = Find(id);
    if (!p) return -1;
    if (id != kPelletId) return p->bytes;
    if (!payload || available < kPelletHead) return -1;
    uint32_t count = 0;
    memcpy(&count, payload + kPelletCountOffset, 4);
    return count > kMaxPellets ? -1 : int(kPelletHead + count * kPelletBytes);
}

// ---------------------------------------------------------------------------
// Host: what its registry says about a message's target, and the verdict.
// ---------------------------------------------------------------------------
struct HostTarget {
    bool registered = false;   // the target pair is in world+00
    bool character = false;    // its proxy is a character proxy (not a paired action)
    bool player = false;       // spec+1C
    bool hostLocal = false;    // the host's own player
    bool hostCopy = false;     // the host's native copy of the client
};
enum class HostVerdict : uint8_t { Relay, Unregistered, PairedAction, ClientOwned, UnknownPlayer, Count };
inline const char* HostVerdictName(HostVerdict v)
{
    switch (v) {
    case HostVerdict::Relay: return "relay";
    case HostVerdict::Unregistered: return "unregistered_target";
    case HostVerdict::PairedAction: return "paired_action_target";
    case HostVerdict::ClientOwned: return "client_owned_target";
    case HostVerdict::UnknownPlayer: return "unknown_player_target";
    default: return "?";
    }
}
// The client's own player is locally owned there (spec+1F = 1): a replay would
// apply damage that the player health lane already carries, so its events stay
// on the host. Paired-action targets belong to the paired lane. That includes
// B19 aimed at the host's copy of the client: the Alien's grab
// kills through 3D0C10 at its own three sites, never through B19, and reaches
// the client as the replicated grab (paired lane) plus host HP0 (player
// health lane); the producers that do emit B19 (Android grab kill 25E470, area
// damage 3AAF40) have the same two lanes. The client would refuse it anyway
// (DecideOnClient: the client's own role is LocallyOwned).
// One exception, `shown` (HitShown, a source that is no player): a shot or blast that struck the copy goes to the client for its own
// player's reaction. The client takes no health from it (NativeHealthPresentHit); for a while its health fell and nothing showed.
inline bool HitShown(uint8_t id) { return id == 25 || id == 26; }
inline HostVerdict DecideOnHost(const HostTarget& t, Role& role, bool shown = false)
{
    role = Role::Shared;
    if (!t.registered) return HostVerdict::Unregistered;
    if (!t.character) return HostVerdict::PairedAction;
    if (t.hostCopy && shown) { role = Role::ClientPlayer; return HostVerdict::Relay; }
    if (t.hostCopy) return HostVerdict::ClientOwned;
    if (t.hostLocal) { role = Role::HostPlayer; return HostVerdict::Relay; }
    if (t.player) return HostVerdict::UnknownPlayer;
    return HostVerdict::Relay;
}

// ---------------------------------------------------------------------------
// Client: what its registry says about the mapped target, and the verdict.
// Applied only through a passive character proxy whose body matches the pair.
// ---------------------------------------------------------------------------
struct ClientTarget {
    bool mapped = false;          // the role resolved to a pair on this machine
    bool registered = false, character = false;
    bool bodyMatches = false;     // Character vtable, body+54/58 == the pair
    bool player = false;          // spec+1C
    bool passive = false;         // spec+1F == 0
    bool isCopy = false;          // this machine's copy of the host
    bool isLocal = false;         // this machine's own player
    bool paired = false;          // body+297: inside a paired action
    bool ownershipWindow = false; // full-player ownership window open (the copy's byte may read 1)
};
enum class ClientVerdict : uint8_t {
    Apply, RoleUnmapped, Unregistered, PairedAction, BodyMismatch, LocallyOwned, PlayerAsShared, CopyExpected,
    Paired, OwnershipWindow, OwnAttack, Count
};
inline const char* ClientVerdictName(ClientVerdict v)
{
    switch (v) {
    case ClientVerdict::Apply: return "apply";
    case ClientVerdict::RoleUnmapped: return "role_unmapped";
    case ClientVerdict::Unregistered: return "unregistered_target";
    case ClientVerdict::PairedAction: return "paired_action_target";
    case ClientVerdict::BodyMismatch: return "body_mismatch";
    case ClientVerdict::LocallyOwned: return "target_locally_owned";
    case ClientVerdict::PlayerAsShared: return "shared_pair_is_player";
    case ClientVerdict::CopyExpected: return "host_player_not_copy";
    case ClientVerdict::Paired: return "target_paired";
    case ClientVerdict::OwnershipWindow: return "copy_ownership_window_open";
    case ClientVerdict::OwnAttack: return "own_attack_presented_locally";
    default: return "?";
    }
}
// `source` is the attacker's role. Both players' weapons and melee run natively
// on both machines (the local player, and the copy from replicated input), so
// who presents a player's attack is a rule, not a race:
//   the client's own attack   the client engine presented it when it happened;
//                             the host's version (from its copy of the client)
//                             is skipped here (OwnAttack).
//   the host player's attack  the host is authoritative: the client drops its
//                             copy's own hit requests (SuppressedLocalRequest)
//                             and applies the host's event.
//   an NPC's attack           never simulated on the client: applied.
inline ClientVerdict DecideOnClient(Role role, Role source, const ClientTarget& t, bool shown = false)
{
    if (source == Role::ClientPlayer) return ClientVerdict::OwnAttack;
    if (!t.mapped) return ClientVerdict::RoleUnmapped;
    if (!t.registered) return ClientVerdict::Unregistered;
    if (!t.character) return ClientVerdict::PairedAction;
    if (!t.bodyMatches) return ClientVerdict::BodyMismatch;
    if (role == Role::ClientPlayer && shown && t.player && t.isLocal) return t.paired ? ClientVerdict::Paired : ClientVerdict::Apply;
    if (!t.passive) return ClientVerdict::LocallyOwned;
    if (role == Role::Shared && t.player) return ClientVerdict::PlayerAsShared;
    if (role == Role::HostPlayer && !t.isCopy) return ClientVerdict::CopyExpected;
    if (role == Role::ClientPlayer) return ClientVerdict::LocallyOwned;
    if (t.paired) return ClientVerdict::Paired;
    if (t.isCopy && t.ownershipWindow) return ClientVerdict::OwnershipWindow;
    return ClientVerdict::Apply;
}

// ---------------------------------------------------------------------------
// Damage a script does (CHR_TakeDamage, 94C70: steam, fire, electricity, falls the level stages) is a B25 or B26 whose source and
// target are the victim itself. The B25 has byte +1C = 1; a blast's (3A1230) has 0 there. The scripts run on each player's own
// machine, but the client's health belongs to the host, so the client's was lost. The client asks the host for it.
// ---------------------------------------------------------------------------
inline uint32_t HitAmount(uint8_t id, const uint8_t* payload, uint32_t size)
{
    if (!payload || PayloadBytes(id, payload, size) != int(size)) return 0;
    if (id == 25) { int16_t v = 0; memcpy(&v, payload + 0x38, 2); return v > 0 ? uint32_t(v) : 0; }
    if (id != kPelletId) return 0;
    uint32_t count = 0, sum = 0;
    memcpy(&count, payload + kPelletCountOffset, 4);
    for (uint32_t i = 0; i < count; ++i) { int16_t v = 0; memcpy(&v, payload + kPelletHead + i * kPelletBytes + 0xC, 2); if (v > 0) sum += uint32_t(v); }
    return sum > 0x7FFF ? 0 : sum;
}
inline bool ScriptHit(uint8_t id, const uint8_t* payload, uint32_t size, const Pair& own)
{
    return HitShown(id) && own.Valid() && HitAmount(id, payload, size) && ReadPair(payload) == own && ReadPair(payload + 8) == own &&
           (id != 25 || payload[0x1C] == 1);
}
// ---------------------------------------------------------------------------
// The friend's own blast (a molotov, a pipe bomb: 3A1230) that struck an NPC on its screen. The host runs the same throw through its copy 100 to 200 ms later,
// and its NPC is already further on its way: a running Alien 1.8 m (2.7 m from the fire there, 4.5 m here, and it reaches
// 4 m). So what the friend's screen shows struck is asked of the host, which does it unless its own copy's blast did.
// ---------------------------------------------------------------------------
constexpr uint16_t kAmmoKinds = 45;
// Blasts that hurt nobody by the game's own table and do something all the same: EMP (20 21 30 31), flashbang (23 36 37), smoke (24). 3A1230 sends its B25 whatever
// the damage is, and the receiver 3CE020 gives it to the reaction (+54) and, with no damage, to the Alien's retreat gauge: that is the whole way of a stun.
inline bool StillBlast(uint16_t ammo) { return ammo == 20 || ammo == 21 || ammo == 30 || ammo == 31 || ammo == 23 || ammo == 36 || ammo == 37 || ammo == 24; }
inline bool BlastShape(uint8_t id, const uint8_t* payload, uint32_t size)
{
    if (id != 25 || !payload || size != 60 || payload[0x1C] != 0) return false;
    uint16_t ammo = 0; float at[3];
    memcpy(&ammo, payload + 0x18, 2); memcpy(at, payload + 0x20, 12);
    if (!HitAmount(id, payload, size) && !StillBlast(ammo)) return false;
    const int8_t row = int8_t(payload[0x1A]);
    for (float v : at) if (!(v > -100000.f && v < 100000.f)) return false;
    return ammo < kAmmoKinds && row >= 0 && row < 8;
}
inline bool BlastHit(uint8_t id, const uint8_t* payload, uint32_t size, const Players& mine)
{
    if (!BlastShape(id, payload, size) || !mine.local.Valid() || ReadPair(payload) != mine.local) return false;
    const Pair target = ReadPair(payload + 8);
    return target.Valid() && target != mine.local && target != mine.copy;
}
// ---------------------------------------------------------------------------
// The friend's own shot. Until 0.10.33 only the shot of its copy on the host counted: fired from
// replayed input, one way later, at NPCs the friend sees up to 100 ms late, and not fired at all while the copy had no weapon drawn (23 shots,
// 8 on the host). Now the friend tells what its shots struck on its screen, the host does that and nothing else: the copy still fires (muzzle, noise, holes),
// but its hits on NPCs are dropped. Blows at people too; at Joes with friend_blows (below).
// ---------------------------------------------------------------------------
constexpr uint32_t kNpcLeaf = 0xB360341C;   // the Character entity every authored NPC is made from
// Revolver 0 1 25, shotgun 4 5 9, bolt gun 27, flamethrower 6. Not BlowAmmo.
inline bool FriendGun(uint16_t ammo) { return ammo == 0 || ammo == 1 || ammo == 25 || ammo == 4 || ammo == 5 || ammo == 9 || ammo == 27 || ammo == 6; }
inline uint16_t HitAmmo(const uint8_t* payload, uint32_t size) { uint16_t ammo = 0xFFFF; if (payload && size >= 0x1A) memcpy(&ammo, payload + 0x18, 2); return ammo; }
// ---------------------------------------------------------------------------
// The friend's own blows, at Joes too ([net] friend_blows; two live evenings: it saw 32 land, the host counted 19, a Joe caught 4, 9 met somebody else or
// nobody). A swing is two words of the friend: its start with the target (B21; the finishing blow has a B20 with the word 9 instead) and its impact (B24).
// The host's Joe is asked at the start, by its own rule (2E5A90), whether it catches the swing; that rule holds no dice, it reads the Joe's own state (it
// hunts this player, is aggressive, aware enough of it and faces it, over 20 % health, not staggering, not in a grab). A caught swing never lands. Any other lands
// once, by the friend's impact alone. The copy's swing is a picture: it goes for the told target and strikes nobody. The Alien is left out: as before.
// ---------------------------------------------------------------------------
constexpr uint8_t kSwingId = 21, kWordId = 20, kBlowId = 24;
constexpr uint32_t kCaughtWord = 8, kFinishWord = 9;     // B20 +10: the Joe catches the swing (27BB9E); a player's finishing blow begins (27053F)
// B26 of what strikes at arm's length: 22 an impact, 26 the jack, 29 the stun baton. No Joe catches these (2E5A90 is asked by a swing alone).
inline bool BlowAmmo(uint16_t ammo) { return ammo == 22 || ammo == 26 || ammo == 29; }
inline uint32_t LogicWord(const uint8_t* payload, uint32_t size) { uint32_t w = 0; if (payload && size == 20) memcpy(&w, payload + 0x10, 4); return w; }
inline bool SwingShape(uint8_t id, const uint8_t* payload, uint32_t size)
{
    return payload && size == 20 && (id == kSwingId || (id == kWordId && LogicWord(payload, size) == kFinishWord));
}
// A shot worth nothing is told as well: the bolt gun and the shotgun drive the Alien back without harming it (3CDCF0, the ammo table's gauge).
inline bool FriendHitShape(uint8_t id, const uint8_t* payload, uint32_t size)
{
    if (!payload || PayloadBytes(id, payload, size) != int(size)) return false;
    if (id == kPelletId) return size > kPelletHead && (FriendGun(HitAmmo(payload, size)) || BlowAmmo(HitAmmo(payload, size)));
    return id == kBlowId || SwingShape(id, payload, size);
}
// Who is struck. npc: no player and no thing of the level; person: no android and not the Alien.
struct Struck { bool npc = false, person = false, alien = false; };
// Does the friend's word decide this one, or its copy on the host? Asked on both machines, of the id the friend's engine applied.
inline bool FriendDecides(uint8_t id, uint16_t ammo, const Struck& at, bool blows)
{
    if (!at.npc) return false;
    if (id == kPelletId && !BlowAmmo(ammo)) return FriendGun(ammo);
    if (id == kBlowId && at.person) return true;
    return blows && !at.alien && (id == kPelletId || id == kBlowId || id == kSwingId || id == kWordId);
}
// Client: a hit of its own player, or the start of a swing, that the host is told.
inline bool FriendHit(uint8_t id, const uint8_t* payload, uint32_t size, const Players& mine, const Struck& at, bool blows)
{
    if (!FriendHitShape(id, payload, size) || !mine.local.Valid() || ReadPair(payload) != mine.local || !FriendDecides(id, HitAmmo(payload, size), at, blows)) return false;
    const Pair target = ReadPair(payload + 8);
    return target.Valid() && target != mine.local && target != mine.copy;
}
// Host: a request of the friend's copy that the friend itself decides (A19 -> B21, A22 -> B24, A24 -> B26). A18 stays: the copy's own finishing blow kills.
inline bool CopyHitYields(uint8_t retailRequestId, const uint8_t* payload, uint32_t size, const Players& mine, const Struck& at, bool blows)
{
    if (!payload || size < 16 || !mine.copy.Valid() || ReadPair(payload) != mine.copy || ReadPair(payload + 8) == mine.local) return false;
    return (retailRequestId == 19 || retailRequestId == 22 || retailRequestId == 24) && FriendDecides(uint8_t(retailRequestId + 2), HitAmmo(payload, size), at, blows);
}
// Host: the friend's swings, one at a time; its words come in their order (one reliable stream).
struct SwingLedger {
    static constexpr uint32_t kCopyMs = 1000;      // so long after the word the copy's swing may still begin
    static constexpr uint32_t kBlindMs = 300;      // a swing of the copy that began so long before the word was this one
    static constexpr uint32_t kFinishMs = 400;     // so long the copy has for a finishing blow of its own
    static constexpr uint32_t kTwiceMs = 250;      // no two swings land so close to each other
    static constexpr uint32_t kNoticeMs = 1200, kAfterMs = 350;   // the struck one holds its own attack back (selector +824) from the start of a swing to its end
    enum class Impact : uint8_t { Strike, Caught, Twice };
    enum class Copy : uint8_t { Own, Told, Nobody };
    Pair target, lastTarget, finished, noticed;
    uint32_t at = 0, lastAt = 0, copyAt = 0, finishedAt = 0, noticeUntil = 0;
    bool open = false, finish = false, caught = false, copySwung = false, copySeen = false, lastSeen = false, finishSeen = false;
    void Begin(const Pair& t, bool finishing, uint32_t now)
    {
        target = t; at = now; finish = finishing; caught = false;
        copySwung = copySeen && now - copyAt <= kBlindMs;
        open = !(finishing && finishSeen && finished == t && now - finishedAt <= kFinishMs);     // the copy was first
    }
    void Catch() { caught = open; }
    void Notice(uint32_t now) { noticed = target; noticeUntil = now + kNoticeMs; }
    // The copy begins a swing: at whom? Own: no word of the friend yet.
    Copy CopySwing(uint32_t now)
    {
        const bool told = open && !copySwung && now - at <= kCopyMs;
        copyAt = now; copySeen = true;
        if (!told) return Copy::Own;
        copySwung = true;
        return caught ? Copy::Nobody : Copy::Told;
    }
    void CopyFinishes(const Pair& t, uint32_t now) { finished = t; finishedAt = now; finishSeen = true; if (open && finish && target == t) open = false; }
    Impact Land(const Pair& t, uint32_t now)
    {
        const bool own = open && !finish && target == t;
        if (own) open = false;
        if (own && caught) return Impact::Caught;
        if (!own && lastSeen && lastTarget == t && now - lastAt <= kTwiceMs) return Impact::Twice;
        lastTarget = t; lastAt = now; lastSeen = true;
        if (noticed == t && noticeUntil) noticeUntil = now + kAfterMs;
        return Impact::Strike;
    }
    // The friend's finishing blow that the copy did not do in time: an ordinary blow, of a Joe that has less left than one takes.
    bool FinishDue(uint32_t now, Pair& t)
    {
        if (!open || !finish || now - at < kFinishMs) return false;
        open = false; t = target; return true;
    }
    // The swing is over for the one that was told of it. `next`: another one begins, so it is.
    bool NoticeOver(uint32_t now, Pair& t, bool next = false)
    {
        if (!noticeUntil || (!next && int32_t(now - noticeUntil) < 0)) return false;
        noticeUntil = 0; t = noticed; return true;
    }
};
// How far from the fire the host's NPC may be by now: the 4 m it reaches (5 to 7 for a bomb) and what one runs in half a second. An EMP reaches 15 m, a flash 20.
constexpr float kBlastReachM = 11.f;
inline float BlastReachM(uint16_t ammo) { return ammo == 23 || ammo == 36 || ammo == 37 ? 27.f : StillBlast(ammo) && ammo != 24 ? 22.f : kBlastReachM; }
// Each blast strikes an NPC once: by the friend's word or by the host's own copy, whichever is first. The other one of the pair is used up by it.
struct BlastLedger {
    struct Row { Pair target; uint16_t ammo = 0; uint32_t ms = 0; bool friends = false, used = false; };
    static constexpr unsigned kRows = 48;            // a flash reaches everybody within 20 m, on both machines
    Row rows[kRows];
    unsigned next = 0;
    static constexpr uint32_t kWindowMs = 3000;      // the friend's word, the copy's throw and its wave are apart by less; no two throws are as close
    bool First(const Pair& target, uint16_t ammo, bool friends, uint32_t now)
    {
        for (Row& r : rows)
            if (r.used && r.target == target && r.ammo == ammo && r.friends != friends && now - r.ms <= kWindowMs) { r.used = false; return false; }
        rows[next] = Row{target, ammo, now, friends, true}; next = (next + 1) % kRows;
        return true;
    }
    // The other one of the pair, within a moment: used up. The copy's shot frees the held player, and the friend's word of the same shot finds a Joe that
    // holds nobody any more (shot_frees_client: 775 twice).
    static constexpr uint32_t kSameShotMs = 700;
    bool Spent(const Pair& target, uint16_t ammo, bool friends, uint32_t now)
    {
        for (Row& r : rows)
            if (r.used && r.target == target && r.ammo == ammo && r.friends != friends && now - r.ms <= kSameShotMs) { r.used = false; return true; }
        return false;
    }
};
// The same hit counted by a script on the host for the copy: ammo and amount, for Recent.
inline Pair HitKey(uint8_t id, const uint8_t* payload, uint32_t size)
{
    uint16_t ammo = 0;
    if (payload && size >= 0x1A) memcpy(&ammo, payload + 0x18, 2);
    return {uint32_t(ammo) + 1, HitAmount(id, payload, size)};
}

// ---------------------------------------------------------------------------
// The client's copy of the host fires and strikes natively (its weapon runs
// from replicated input), so the client engine queues its own hit requests for
// the host player's attacks. The host is authoritative for those and relays
// its hit; the client's request transport drops the copy's version before the
// engine dispatches it (native_event_relay.cpp). A request is the copy's when
// its source pair (payload +0; for pellets the weapon owner, 3BBA60) is the
// copy's pair. Retail request ids (list A): A21/A22 melee, A23 bullet impact,
// A24 pellets; their applies are B23..B26. A23's producer 3A1230 names the
// first local player as its source, so it never matches (a documented limit).
// ---------------------------------------------------------------------------
inline bool SuppressedLocalRequest(uint8_t retailRequestId, const uint8_t* payload, uint32_t size, const Players& client)
{
    if (retailRequestId < 21 || retailRequestId > 24 || !client.copy.Valid() || !payload || size < 8) return false;
    return ReadPair(payload) == client.copy;
}

// One request buffer ([u16 id][payload]...) rewritten in place without the
// records `drop(id, payload, bytes)` selects; the engine dispatches what is
// left (62A220 rereads the size each record). All or nothing: a buffer that
// does not parse to its end, or a scratch too small, is left untouched.
struct FilterResult { uint32_t size = 0; unsigned kept = 0, dropped = 0; bool parsed = false; };
template <class Map, class Parse, class Drop>
FilterResult FilterBuffer(uint8_t* data, uint32_t size, const Map& map, Parse&& parse, uint8_t* scratch, uint32_t capacity, Drop&& drop)
{
    FilterResult r;
    r.size = size;
    if (!data || !size || !scratch || capacity < size) return r;
    uint32_t out = 0;
    const auto result = parse(data, size, map, [&](uint16_t id, const uint8_t* payload, uint32_t bytes) {
        if (drop(id, payload, bytes)) { ++r.dropped; return; }
        memcpy(scratch + out, &id, 2);
        memcpy(scratch + out + 2, payload, bytes);
        out += 2 + bytes;
        ++r.kept;
    });
    if (result.error || result.consumed != size || result.markers) { r.dropped = 0; r.kept = 0; return r; }
    r.parsed = true;
    if (r.dropped) { memcpy(data, scratch, out); r.size = out; }
    return r;
}

// ---------------------------------------------------------------------------
// Passive-replica health guard. A relayed hit's reaction (Android 3CA580 for
// weapon flag 0x10000 -> 390CA0) arms the health component's damage-over-time
// block at component+34 (body+354): +34 armed byte, +38 remaining, +3C tick
// timer, +40 tick amount. Its tick 39F880 runs in the pre-update of every body
// and writes HP directly, bypassing the 3B4AD0 commit the host lane owns. A
// relayed apply that armed it is undone, so the replica's HP moves only by the
// host outcome lane.
// ---------------------------------------------------------------------------
constexpr uint32_t kDotOffset = 0x354, kDotBytes = 16;
inline bool DotArmedByApply(const uint8_t before[kDotBytes], const uint8_t after[kDotBytes])
{
    return before[0] == 0 && after[0] != 0;
}

// ---------------------------------------------------------------------------
// Recently seen events, by id and target pair (the client's own engine may
// present the same hit natively, e.g. through the copy's replicated weapon).
// ---------------------------------------------------------------------------
template <unsigned N> struct Recent {
    struct Row { uint8_t id = 0; Pair target; uint32_t ms = 0; bool used = false; };
    Row rows[N];
    unsigned next = 0;
    void Add(uint8_t id, const Pair& target, uint32_t ms) { rows[next] = Row{id, target, ms, true}; next = (next + 1) % N; }
    bool Near(uint8_t id, const Pair& target, uint32_t ms, uint32_t windowMs) const
    {
        for (const Row& r : rows)
            if (r.used && r.id == id && r.target == target && (ms >= r.ms ? ms - r.ms : r.ms - ms) <= windowMs) return true;
        return false;
    }
};

} // namespace aimp::native_event
