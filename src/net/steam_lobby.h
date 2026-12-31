#pragma once
#include <cstdint>
#include <vector>

namespace aimp {

// ---------------------------------------------------------------------------
// Steam lobby support, built on the interfaces the game's own steam_api.dll
// already negotiates: SteamMatchMaking009 and SteamUtils006.
//
// A real lobby is what makes the session visible to friends: Steam shows
// "Join Game" next to your name, and InviteUserToLobby sends a proper invite.
// It is also how peers discover each other's SteamIDs without anyone editing
// an INI file by hand.
//
// Vtable indices come from the Steamworks header for SteamMatchMaking009, the
// exact version this build of steam_api.dll requests. Before any of them are
// used, Validate() calls ISteamUtils::GetAppID and checks it returns 214490 --
// if our indexing were wrong that call would return garbage, so it is a cheap
// proof that the layout assumption holds on this machine.
// ---------------------------------------------------------------------------

enum class LobbyType : int
{
    Private     = 0,
    FriendsOnly = 1,
    Public      = 2,
    Invisible   = 3,
};

class SteamLobby
{
public:
    static SteamLobby& Get();

    bool Init();
    void Tick(double now);             // drives pending CreateLobby / JoinLobby calls
    void Shutdown();
    // Steam names the lobby behind a click on "Join Game" to a game that runs already (GameLobbyJoinRequested_t); it is started with +connect_lobby only when it is closed.
    // Idempotent; the thread that pumps SteamAPI_RunCallbacks. TakeJoinRequest: the newest unread one, 0 = none.
    void ListenForJoin();
    static uint64_t TakeJoinRequest();

    bool Create(LobbyType type, int maxMembers);
    bool Join(uint64_t lobbyId);
    bool Invite(uint64_t friendSteamId);
    bool SetData(const char* key, const char* value);
    const char* GetData(const char* key) const;

    bool     Ready()   const { return m_matchmaking != nullptr; }
    uint64_t LobbyId() const { return m_lobbyId; }
    bool     Pending() const { return m_pendingCall != 0 || m_joinCall != 0; }

    // Non-zero once we have joined someone else's lobby and read the host's
    // SteamID out of its metadata. Consumed by Session to open a P2P session.
    uint64_t DiscoveredHost() const { return m_discoveredHost; }
    void     ClearDiscoveredHost() { m_discoveredHost = 0; }

    // Every member of the lobby we are in, ourselves excluded.
    //
    // This is how a HOST learns who has joined. It matters because Steam holds
    // packets from a peer we have not accepted -- they are never delivered, so
    // a host cannot discover a joiner just by listening. Somebody has to name
    // them first, and the lobby member list is the only place that name exists.
    // selfListed: whether the lobby shows this machine too. One that does not says nothing about anybody else (our own connection is down).
    std::vector<uint64_t> Members(bool* selfListed = nullptr) const;

private:
    bool Validate();
    void PollCreate(double now);
    void PollJoin(double now);

    void*    m_matchmaking = nullptr;  // ISteamMatchmaking (SteamMatchMaking009)
    void*    m_utils       = nullptr;  // ISteamUtils       (SteamUtils006)
    uint64_t m_pendingCall = 0;        // SteamAPICall_t from CreateLobby
    uint64_t m_joinCall    = 0;        // SteamAPICall_t from JoinLobby
    uint64_t m_joinLobbyId = 0;        // lobby we are joining
    uint64_t m_lobbyId     = 0;        // lobby we are in (created or joined)
    uint64_t m_pendingInvite = 0;      // invite queued until the lobby exists
    uint64_t m_discoveredHost = 0;
    double   m_joinDeadline = 0.0;
    bool     m_isHost      = false;
    bool     m_validated   = false;
};

// Steam launches a game from a "Join Game" click with "+connect_lobby <id>" on
// the command line. Returns 0 when we were not launched from an invite.
uint64_t ParseConnectLobbyFromCommandLine();

} // namespace aimp
