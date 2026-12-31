#include "net/steam_lobby.h"

#include "core/log.h"
#include "net/transport.h"

#include <windows.h>
#include <atomic>
#include <cstring>

namespace aimp {
namespace {

// --- ISteamMatchmaking (SteamMatchMaking009) vtable slots ------------------
constexpr int kMM_GetFavoriteGameCount = 0;
constexpr int kMM_CreateLobby          = 13;
constexpr int kMM_JoinLobby            = 14;
constexpr int kMM_LeaveLobby           = 15;
constexpr int kMM_InviteUserToLobby    = 16;
constexpr int kMM_GetNumLobbyMembers   = 17;
constexpr int kMM_GetLobbyMemberByIndex = 18;
constexpr int kMM_GetLobbyData         = 19;
constexpr int kMM_SetLobbyData         = 20;
constexpr int kMM_SetLobbyMemberLimit  = 31;
constexpr int kMM_SetLobbyType         = 33;
constexpr int kMM_SetLobbyJoinable     = 34;

// --- ISteamUtils (SteamUtils006) vtable slots -----------------------------
// Indices 0..20 are identical across SteamUtils006/007; everything we use is
// inside that range.
constexpr int kUT_GetAppID              = 9;
constexpr int kUT_IsAPICallCompleted    = 11;
constexpr int kUT_GetAPICallResult      = 13;

constexpr uint32_t kAlienIsolationAppId = 214490;

// LobbyCreated_t: k_iSteamMatchmakingCallbacks (500) + 13
constexpr int kLobbyCreatedCallbackId = 513;
constexpr int kEResultOK = 1;

#pragma pack(push, 8)
struct LobbyCreated_t
{
    int32_t  m_eResult;
    uint64_t m_ulSteamIDLobby;
};
#pragma pack(pop)

// CSteamID is passed by value as a plain 8-byte quantity on the x86 stack, so
// uint64_t matches the ABI exactly. Return-by-value CSteamID is deliberately
// avoided everywhere below -- that one *does* use a hidden return pointer.
using GetFavoriteGameCount_t = int(__thiscall*)(void*);
using CreateLobby_t          = uint64_t(__thiscall*)(void*, int lobbyType, int maxMembers);
using JoinLobby_t            = uint64_t(__thiscall*)(void*, uint64_t lobby);
using GetLobbyData_t         = const char*(__thiscall*)(void*, uint64_t lobby, const char* key);
using LeaveLobby_t           = void(__thiscall*)(void*, uint64_t lobby);
using InviteUserToLobby_t    = bool(__thiscall*)(void*, uint64_t lobby, uint64_t invitee);
using SetLobbyData_t         = bool(__thiscall*)(void*, uint64_t lobby, const char* k, const char* v);
using SetLobbyMemberLimit_t  = bool(__thiscall*)(void*, uint64_t lobby, int maxMembers);
using SetLobbyType_t         = bool(__thiscall*)(void*, uint64_t lobby, int lobbyType);
using SetLobbyJoinable_t     = bool(__thiscall*)(void*, uint64_t lobby, bool joinable);

using GetAppID_t             = uint32_t(__thiscall*)(void*);
using IsAPICallCompleted_t   = bool(__thiscall*)(void*, uint64_t call, bool* failed);
using GetAPICallResult_t     = bool(__thiscall*)(void*, uint64_t call, void* out, int cb,
                                                 int expectedCallbackId, bool* failed);

template <typename Fn>
Fn VCall(void* iface, int index)
{
    void** vtbl = *reinterpret_cast<void***>(iface);
    return reinterpret_cast<Fn>(vtbl[index]);
}

using Accessor_t = void*(__cdecl*)();

void* GetSteamInterface(const char* exportName)
{
    HMODULE steamApi = GetModuleHandleA("steam_api.dll");
    if (!steamApi) return nullptr;
    auto accessor = reinterpret_cast<Accessor_t>(GetProcAddress(steamApi, exportName));
    if (!accessor) return nullptr;

    void* iface = accessor();
    if (!iface) return nullptr;
    if (IsBadReadPtr(iface, sizeof(void*))) return nullptr;

    void** vtbl = *reinterpret_cast<void***>(iface);
    if (IsBadReadPtr(vtbl, sizeof(void*) * 40)) return nullptr;
    return iface;
}

} // namespace

SteamLobby& SteamLobby::Get()
{
    static SteamLobby s;
    return s;
}

bool SteamLobby::Validate()
{
    if (m_validated) return true;
    if (!m_utils) return false;

    // If our vtable indexing were wrong, this would not come back as the
    // game's real AppID. Cheap, side-effect-free, and decisive.
    const uint32_t appId = VCall<GetAppID_t>(m_utils, kUT_GetAppID)(m_utils);
    if (appId != kAlienIsolationAppId)
    {
        AIMP_ERR("ISteamUtils::GetAppID returned %u, expected %u -- vtable layout "
                 "does not match SteamUtils006; refusing to use Steam interfaces",
                 appId, kAlienIsolationAppId);
        m_utils = nullptr;
        m_matchmaking = nullptr;
        return false;
    }

    AIMP_INFO("Steam interface validation OK (GetAppID -> %u)", appId);
    m_validated = true;
    return true;
}

bool SteamLobby::Init()
{
    if (m_matchmaking) return true;

    m_utils = GetSteamInterface("SteamUtils");
    if (!m_utils)
    {
        AIMP_ERR("SteamUtils() unavailable");
        return false;
    }
    if (!Validate()) return false;

    m_matchmaking = GetSteamInterface("SteamMatchmaking");
    if (!m_matchmaking)
    {
        AIMP_ERR("SteamMatchmaking() unavailable");
        return false;
    }

    // Harmless sanity call against slot 0 of the matchmaking interface.
    const int favourites = VCall<GetFavoriteGameCount_t>(m_matchmaking, kMM_GetFavoriteGameCount)(m_matchmaking);
    AIMP_INFO("ISteamMatchmaking ready (%p), GetFavoriteGameCount -> %d", m_matchmaking, favourites);
    return true;
}

bool SteamLobby::Create(LobbyType type, int maxMembers)
{
    if (!m_matchmaking || m_pendingCall || m_lobbyId) return false;
    if (maxMembers < 2) maxMembers = 2;
    if (maxMembers > 32) maxMembers = 32;

    m_pendingCall = VCall<CreateLobby_t>(m_matchmaking, kMM_CreateLobby)(
        m_matchmaking, static_cast<int>(type), maxMembers);

    if (!m_pendingCall)
    {
        AIMP_ERR("CreateLobby returned a null API call handle");
        return false;
    }
    AIMP_INFO("CreateLobby(type=%d, max=%d) issued, call handle %llu",
              static_cast<int>(type), maxMembers,
              static_cast<unsigned long long>(m_pendingCall));
    return true;
}

uint64_t ParseConnectLobbyFromCommandLine()
{
    const char* cmd = GetCommandLineA();
    if (!cmd) return 0;

    const char* key = "+connect_lobby";
    const size_t keyLen = lstrlenA(key);

    for (const char* p = cmd; *p; ++p)
    {
        if (_strnicmp(p, key, keyLen) != 0) continue;
        p += keyLen;
        while (*p == ' ' || *p == '\t') ++p;

        uint64_t id = 0;
        bool any = false;
        for (; *p >= '0' && *p <= '9'; ++p)
        {
            id = id * 10 + static_cast<uint64_t>(*p - '0');
            any = true;
        }
        return any ? id : 0;
    }
    return 0;
}

// The SDK's CCallbackBase, member for member: the compiler lays its table out as steam_api.dll expects it (the two Run in the order this compiler gives overloads).
namespace {
constexpr int kLobbyJoinRequestedCallbackId = 333;   // k_iSteamFriendsCallbacks (300) + 33: { CSteamID lobby; CSteamID friend; }
std::atomic<uint64_t> g_joinRequested{0};
class CallbackBase
{
public:
    virtual void Run(void* param) = 0;
    virtual void Run(void* param, bool ioFailure, uint64_t call) = 0;
    virtual int GetCallbackSizeBytes() = 0;
protected:
    uint8_t m_nCallbackFlags = 0;
    int     m_iCallback = 0;
};
class JoinRequested final : public CallbackBase
{
public:
    void Run(void* param) override
    {
        uint64_t lobby = 0;
        if (param) memcpy(&lobby, param, sizeof(lobby));
        if (lobby) g_joinRequested.store(lobby);
    }
    void Run(void* param, bool ioFailure, uint64_t) override { if (!ioFailure) Run(param); }
    int GetCallbackSizeBytes() override { return 16; }
};
}

void SteamLobby::ListenForJoin()
{
    static bool asked = false;
    if (asked) return;
    asked = true;
    using Register = void(__cdecl*)(CallbackBase*, int);
    const HMODULE steamApi = GetModuleHandleA("steam_api.dll");
    const auto add = steamApi ? reinterpret_cast<Register>(GetProcAddress(steamApi, "SteamAPI_RegisterCallback")) : nullptr;
    if (!add) { AIMP_WARN("steam: a click on Join Game while the game runs cannot be heard"); return; }
    static JoinRequested heard;        // for the life of the process
    add(&heard, kLobbyJoinRequestedCallbackId);
}

uint64_t SteamLobby::TakeJoinRequest() { return g_joinRequested.exchange(0); }

bool SteamLobby::Join(uint64_t lobbyId)
{
    if (!m_matchmaking || !lobbyId || m_lobbyId || m_joinCall) return false;

    m_joinCall = VCall<JoinLobby_t>(m_matchmaking, kMM_JoinLobby)(m_matchmaking, lobbyId);
    if (!m_joinCall)
    {
        AIMP_ERR("JoinLobby(%llu) returned a null API call handle",
                 static_cast<unsigned long long>(lobbyId));
        return false;
    }
    m_joinLobbyId = lobbyId;
    AIMP_INFO("JoinLobby(%llu) issued, call handle %llu",
              static_cast<unsigned long long>(lobbyId),
              static_cast<unsigned long long>(m_joinCall));
    return true;
}

namespace {

using GetNumLobbyMembers_t = int(__thiscall*)(void*, uint64_t lobby);

// GetLobbyMemberByIndex returns CSteamID BY VALUE. CSteamID has user-declared
// constructors, so MSVC x86 does not return it in EDX:EAX -- it returns it
// through a hidden pointer passed as the first stack argument, ahead of the
// declared ones, with `this` still in ECX. Getting that wrong yields plausible
// looking garbage rather than an obvious crash, which is why the result is
// validated below rather than trusted.
using GetLobbyMemberByIndex_t = uint64_t*(__thiscall*)(void*, uint64_t* sret,
                                                       uint64_t lobby, int index);

// A real individual SteamID is universe=Public(1), type=Individual(1),
// instance=Desktop(1), with a non-zero account id. If our ABI assumption were
// wrong the value would almost certainly fail this.
bool LooksLikeIndividualSteamId(uint64_t id)
{
    const uint32_t accountId = static_cast<uint32_t>(id & 0xFFFFFFFFull);
    const uint32_t instance  = static_cast<uint32_t>((id >> 32) & 0xFFFFF);
    const uint32_t type      = static_cast<uint32_t>((id >> 52) & 0xF);
    const uint32_t universe  = static_cast<uint32_t>((id >> 56) & 0xFF);
    return accountId != 0 && instance == 1 && type == 1 && universe == 1;
}

} // namespace

std::vector<uint64_t> SteamLobby::Members(bool* selfListed) const
{
    std::vector<uint64_t> out;
    if (selfListed) *selfListed = false;
    if (!m_matchmaking || !m_lobbyId) return out;

    const int count = VCall<GetNumLobbyMembers_t>(m_matchmaking, kMM_GetNumLobbyMembers)(
        m_matchmaking, m_lobbyId);
    if (count <= 0 || count > 64) return out;

    auto byIndex = VCall<GetLobbyMemberByIndex_t>(m_matchmaking, kMM_GetLobbyMemberByIndex);
    const uint64_t self = SteamTransport::Get().SelfSteamId();

    for (int i = 0; i < count; ++i)
    {
        uint64_t id = 0;
        byIndex(m_matchmaking, &id, m_lobbyId, i);

        if (!LooksLikeIndividualSteamId(id))
        {
            static bool warned = false;
            if (!warned)
            {
                warned = true;
                AIMP_ERR("GetLobbyMemberByIndex(%d) returned %llu, which is not a valid "
                         "individual SteamID -- ignoring the member list", i,
                         static_cast<unsigned long long>(id));
            }
            if (selfListed) *selfListed = false;
            return std::vector<uint64_t>();
        }
        if (id != self)
            out.push_back(id);
        else if (selfListed)
            *selfListed = true;
    }
    return out;
}

const char* SteamLobby::GetData(const char* key) const
{
    if (!m_matchmaking || !m_lobbyId) return nullptr;
    return VCall<GetLobbyData_t>(m_matchmaking, kMM_GetLobbyData)(m_matchmaking, m_lobbyId, key);
}

void SteamLobby::Tick(double now)
{
    PollCreate(now);
    PollJoin(now);
}

void SteamLobby::PollJoin(double now)
{
    if (!m_utils || !m_matchmaking) return;

    if (m_joinCall)
    {
        bool failed = false;
        if (!VCall<IsAPICallCompleted_t>(m_utils, kUT_IsAPICallCompleted)(m_utils, m_joinCall, &failed))
            return; // still in flight

        // We deliberately do not decode LobbyEnter_t. Its exact packed layout
        // is another chance to get an ABI detail wrong, and we do not need it:
        // once the call has completed, lobby metadata becomes readable, and
        // reading the host key is itself the success test.
        m_joinCall = 0;
        m_lobbyId  = m_joinLobbyId;
        m_isHost   = false;
        m_joinDeadline = now + 10.0;
        AIMP_INFO("joined lobby %llu, waiting for host metadata",
                  static_cast<unsigned long long>(m_lobbyId));
    }

    if (m_isHost || !m_lobbyId || m_discoveredHost || m_joinDeadline == 0.0)
        return;

    if (const char* host = GetData("host"))
    {
        if (host[0])
        {
            m_discoveredHost = _strtoui64(host, nullptr, 10);
            m_joinDeadline = 0.0;
            AIMP_INFO("lobby host is %llu", static_cast<unsigned long long>(m_discoveredHost));
            return;
        }
    }

    if (now > m_joinDeadline)
    {
        m_joinDeadline = 0.0;
        AIMP_WARN("joined lobby %llu but no 'host' metadata appeared -- is the host "
                  "running this mod?", static_cast<unsigned long long>(m_lobbyId));
    }
}

void SteamLobby::PollCreate(double now)
{
    (void)now;
    if (!m_pendingCall || !m_utils) return;

    bool failed = false;
    if (!VCall<IsAPICallCompleted_t>(m_utils, kUT_IsAPICallCompleted)(m_utils, m_pendingCall, &failed))
        return; // still in flight

    LobbyCreated_t result = {};
    const bool got = VCall<GetAPICallResult_t>(m_utils, kUT_GetAPICallResult)(
        m_utils, m_pendingCall, &result, static_cast<int>(sizeof(result)),
        kLobbyCreatedCallbackId, &failed);

    m_pendingCall = 0;

    if (!got || failed)
    {
        AIMP_ERR("CreateLobby call result unavailable (got=%d failed=%d)", got, failed);
        return;
    }
    if (result.m_eResult != kEResultOK)
    {
        AIMP_ERR("CreateLobby failed, EResult=%d", result.m_eResult);
        return;
    }

    m_lobbyId = result.m_ulSteamIDLobby;
    m_isHost  = true;
    AIMP_INFO("=== LOBBY CREATED: %llu ===", static_cast<unsigned long long>(m_lobbyId));

    // Advertise it so friends see a joinable session, and stamp it with our
    // own protocol marker so we can tell our lobbies apart from anyone else's.
    VCall<SetLobbyJoinable_t>(m_matchmaking, kMM_SetLobbyJoinable)(m_matchmaking, m_lobbyId, true);
    SetData("aimp", "1");
    SetData("name", "Alien: Isolation Multiplayer");

    // Publish the host SteamID so joiners can open a P2P session to us without
    // anyone typing an ID into a config file.
    char hostId[32];
    wsprintfA(hostId, "%I64u", SteamTransport::Get().SelfSteamId());
    SetData("host", hostId);

    if (m_pendingInvite)
    {
        Invite(m_pendingInvite);
        m_pendingInvite = 0;
    }
}

bool SteamLobby::SetData(const char* key, const char* value)
{
    if (!m_matchmaking || !m_lobbyId) return false;
    return VCall<SetLobbyData_t>(m_matchmaking, kMM_SetLobbyData)(m_matchmaking, m_lobbyId, key, value);
}

bool SteamLobby::Invite(uint64_t friendSteamId)
{
    if (!friendSteamId) return false;
    if (!m_matchmaking) return false;

    if (!m_lobbyId)
    {
        // Lobby is still being created -- send the invite as soon as it lands.
        m_pendingInvite = friendSteamId;
        AIMP_INFO("invite to %llu queued until the lobby exists",
                  static_cast<unsigned long long>(friendSteamId));
        return true;
    }

    const bool ok = VCall<InviteUserToLobby_t>(m_matchmaking, kMM_InviteUserToLobby)(
        m_matchmaking, m_lobbyId, friendSteamId);
    AIMP_INFO("InviteUserToLobby(lobby=%llu, friend=%llu) -> %d",
              static_cast<unsigned long long>(m_lobbyId),
              static_cast<unsigned long long>(friendSteamId), ok);
    return ok;
}

void SteamLobby::Shutdown()
{
    if (m_matchmaking && m_lobbyId)
        VCall<LeaveLobby_t>(m_matchmaking, kMM_LeaveLobby)(m_matchmaking, m_lobbyId);
    m_lobbyId = 0;
    m_matchmaking = nullptr;
    m_utils = nullptr;
}

} // namespace aimp
