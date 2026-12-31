#pragma once
#include "net/feature_recovery.h"
#include "net/drain_policy.h"
#include "net/local_swap.h"
#include "net/joinable_policy.h"
#include "net/exit_alone.h"
#include "net/friend_out.h"
#include <cstdint>
#include <vector>
#include <string>
#include "net/gameplay_admission.h"
#include "net/link_probe.h"
#include "net/peer_latch.h"

namespace aimp {

// ---------------------------------------------------------------------------
// Wire format. Fixed-layout, little-endian, no padding surprises -- both ends
// are the same 32-bit MSVC build, but the static_asserts keep it honest.
// ---------------------------------------------------------------------------
constexpr uint32_t kProtocolMagic   = 0x504D4941; // 'AIMP'
constexpr uint16_t kProtocolVersion = 1;

enum class MsgType : uint8_t
{
    Hello = 1,
    Pose  = 2,
    Bye   = 3,
    AvatarHello = 4,
    AvatarChunk = 5,
    // Link round trip and clock offset (net/link_probe.h): Probe once a
    // second, answered at once by ProbeEcho. Unreliable. An older build
    // ignores both (unknown type), which only leaves its peer without an RTT.
    Probe = 6,
    ProbeEcho = 7,
};

#pragma pack(push, 1)
struct MsgHeader
{
    uint32_t magic;
    uint16_t version;
    uint8_t  type;
    uint8_t  reserved;
};

struct MsgHello
{
    MsgHeader header;
    char      name[24];
};

struct MsgPose
{
    MsgHeader header;
    uint32_t  tick;
    float     x, y, z;
    float     yaw, pitch;
};

struct MsgProbe
{
    MsgHeader header;     // Probe or ProbeEcho
    uint32_t  sequence;   // the prober's probe number (never 0)
    uint32_t  echoTick;   // the answerer's GetTickCount when it echoed (0 in a Probe)
    uint64_t  originUs;   // the prober's monotonic clock when it sent the Probe
    uint64_t  echoUs;     // the answerer's monotonic clock when it echoed (0 in a Probe)
};
#pragma pack(pop)

static_assert(sizeof(MsgHeader) == 8, "MsgHeader must be 8 bytes on the wire");
static_assert(sizeof(MsgHello) == 32, "MsgHello must be 32 bytes on the wire");
static_assert(sizeof(MsgPose) == 32, "MsgPose must be 32 bytes on the wire");
static_assert(sizeof(MsgProbe) == 32, "MsgProbe must be 32 bytes on the wire");

// ---------------------------------------------------------------------------
// Drives replication. Tick() is called once per presented frame from the
// render thread -- the same thread the game pumps SteamAPI_RunCallbacks on --
// and internally rate-limits outbound traffic to Config::sendRateHz.
// ---------------------------------------------------------------------------
const char* SessionTwinDrainHold(const char* ms);   // twin only: this machine's next drain is kept busy for so long
const char* SessionTwinExitAtOnce();      // twin-exit-at-once
class Session
{
public:
    static Session& Get();

    void Start();
    void Tick();
    void Stop();

    bool     Active() const { return m_active; }
    bool     NetworkEnabled() const { return m_netEnabled; }
    bool GameplayReady() const {return m_gameplayReady;}
    // core/relaunch.cpp: whether admission failed and who was admitted (the
    // key and peer survive a failure until ResetGameplayAdmission).
    bool GameplayAdmissionFailed() const {return m_bootstrapFailed;}
    const char* GameplayAdmissionState() const {return m_bootstrapState;}
    uint64_t AdmissionHost() const {return m_bootstrapKey.host;}
    uint64_t AdmissionPeer() const {return m_bootstrapPeer;}
    bool HostsThisGame() const;   // this game is the session's host (its world is the one both play in)
    // Client on its way in, for its screen: what it waits for and since when ("" when it plays, hosts or has nobody to ask).
    const char* JoinWait(uint32_t& ms) const;
    uint8_t JoinClicked() const;   // Join Game was clicked while this game runs (net/role_policy.h): 0 nothing to say, else hud_notice::Input::joinClicked
    const friend_out::Out& FriendOut() const {return m_out;}   // this player has left co-op by the main menu
    bool BeginGameplayBootstrap(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint32_t expectedGeneration);
    std::string GameplayAdmissionJson() const;
    std::string PlayerRoundJson() const;
    uint64_t PacketsSent() const { return m_sent; }
    uint64_t PacketsRecv() const { return m_recv; }
    // The link to the admitted peer as the 1 Hz probe measures it (status window).
    const link_probe::Estimator& LinkProbe() const { return m_probe; }
    uint64_t LinkProbePeer() const { return m_probePeer; }
    const peer_latch::Latch& PeerLatch() const { return m_latch; }

private:
    void SendPose();
    void HandlePacket(uint64_t sender, const uint8_t* data, uint32_t size);
    bool HandleLinkProbe(uint64_t sender, const uint8_t* data, uint32_t size);
    void TickLink(uint32_t now);
    void LogLinkStats(uint32_t now);
    void ApplyPeerLatch(uint64_t& authority, uint32_t now);
    bool HandleGameplayAdmission(uint64_t sender,const uint8_t* data,uint32_t size);
    void TickGameplayAdmission(uint64_t authority);
    bool SendGameplayAdmission(gameplay_admission::Kind kind);
    void ResetGameplayAdmission();
    void FailGameplayAdmission(const char* reason);
    // A host that keeps its world retired its peer (LoadChannelSnapshot::suspended):
    // end this admission's channels and holds without ending the session, so a
    // rejoining client can be admitted into the same world.
    void TickPeerSuspension();
    void TickHostKeep();
    // Nothing of the last friend's session keeps the next one out (net/joinable_policy.h). Every tick; `blocker` names what is not done
    // (NativeOwnersBusy). True: it is not waited for any longer.
    bool TickPartnerRest(const char* blocker);
    void TickHeldNpcs();
    void TickDrain(const char* busy);       // nothing holds a level change for longer than some seconds (net/drain_policy.h)
    void SayWhoWaits();                     // host: a friend has waited for 5 s, for what: once per cause
    // The admission goes on without this feature (feature_recovery.h).
    void LeaveOut(feature_recovery::Feature feature,const char* why);
    // Level exits and client checkpoint saves (game/session_guards.h).
    void TickSessionGuards();
    void TickPlayerSwap(bool host);
    void TickFriendOut(bool friendHere);
    // The own player is replaced, on either machine, and nothing else of the session stops (net/local_swap.h): the partner's copy and what
    // hangs on the link between the players goes, each game runs its own script, and the players are linked again.
    bool PlayerRoundAble() const;
    void TickPlayerRound();
    void RetireForPlayerRound();
    bool OpenPlayerLink();
    void SendPlayerRound();
    bool HandlePlayerRound(uint64_t sender,const uint8_t* data,uint32_t size);
    bool WorldReady() const {return m_gameplayReady||m_relink;}   // everything that does not hang on that link goes on
    // A carried level transition drains the admitted cycle (net/load_channel.cpp Draining):
    // every gameplay channel and the copy retire without a failure or a restart.
    void RetireForLevelTransition();

    bool     m_active   = false;
    bool     m_started  = false;
    double   m_nextSend = 0.0;
    uint64_t m_sent     = 0;
    uint64_t m_recv     = 0;
    uint32_t m_tick     = 0;
    double   m_lastRetry = 0.0;
    double   m_nextFakeUpdate = 0.0;
    bool     m_netEnabled = false;   // config mode, or joined via a Steam invite
    uint8_t m_joinClicked = 0;uint64_t m_joinClickedAt = 0;
    uint64_t m_connectLobby = 0;     // non-zero when launched from +connect_lobby
    size_t   m_lastPeerCount = 0;    // to greet peers that appear mid-session
    double   m_nextDiag = 0.0;       // periodic P2P session-state report
    double   m_nextMemberPoll = 0.0; // lobby membership sweep
    std::vector<uint64_t> m_avatarPeers; // Explicit config/lobby admission only.
    // What the last membership sweep really showed. m_avatarPeers begins as a copy of it in every tick: the latch adds a peer the lobby lost, and
    // read back as the lobby's own word that ended every cover after one tick.
    std::vector<uint64_t> m_memberView;bool m_lobbySound=false;uint32_t m_latchRearms=0;
    bool m_alphaInitialized=false,m_gameplayReady=false,m_playedTogether=false;   // m_playedTogether: once in this process
    bool m_ingressReady=false,m_bootstrapArmed=false,m_bootstrapFailed=false,m_nativeReady=false;
    bool m_peerReady=false,m_commitSent=false,m_commitReceived=false,m_ackReceived=false,m_activeReceived=false,m_nativeCommitted=false;
    gameplay_admission::Key m_bootstrapKey{};
    uint64_t m_bootstrapPeer=0;
    uint32_t m_bootstrapStarted=0,m_bootstrapWorldAt=0,m_nextBootstrapSend=0;
    uint8_t m_bootstrapSaid=0;   // the last word of the handshake that was sent (gameplay_admission::Kind)
    // Load barrier ready but the native roster still changing (mission-start
    // saves): first tick of the bounded wait, 0 when not waiting.
    uint32_t m_worldSettleSince=0;
    // The admission's gate (net/joinable_policy.h): what it waits for now, since when; what this one goes without.
    const char* m_blocking="";uint32_t m_blockingSince=0;bool m_blockingTold=false,m_npcOut=false;
    joinable::Owners m_owners;joinable::Said m_waits;drain_policy::Drain m_drain;
    uint32_t m_restSince=0,m_allowedAt=0,m_refusedSince=0;
    // a friend that came in without the NPCs: its own stand still until the host's take them over
        uint32_t m_npcHeldSince=0;const char* m_restRefused="";bool m_waiveTold=false;
    static constexpr uint32_t kWorldSettleMs=20000;
    const char* m_bootstrapState="idle";
    double m_nextDoorArm=0,m_nextLoadArm=0;
    // Link probe (net/link_probe.h) and the periodic "link:" log line.
    link_probe::Estimator m_probe;
    uint64_t m_probePeer=0;
    uint32_t m_nextProbe=0,m_nextLinkStats=0,m_linkStatsAt=0;
    uint64_t m_linkSentMsgs=0,m_linkSentBytes=0,m_linkSendFailures=0,m_linkRecvMsgs=0,m_linkRecvBytes=0;
    // The admitted pair, independent of the Steam lobby (net/peer_latch.h).
    peer_latch::Latch m_latch;
    peer_latch::Result m_latchResult=peer_latch::Result::Idle;
    uint32_t m_lobbyDropAt=0; // twin knob [debug] lobby_drop_ms: start of the simulated drop
    // m_relink: from the first step of a round until the partner plays again. m_roundOut: this one goes the image way.
    local_swap::Round m_round;bool m_relink=false,m_roundOut=false;uint32_t m_relinkAt=0,m_roundsDone=0,m_roundsBack=0;
    uint32_t m_swapRequestsSeen=0;bool m_swapAsked=false;
    uint32_t m_levelExitsSeen=0,m_levelExitsCarriedSeen=0,m_exitRequestsSeen=0;
    friend_out::Out m_out;uint32_t m_menuQuitsSeen=0;bool m_wasReady=false;
    exit_alone::Pending m_exitAlone;      // the held exit this game takes alone, once the partner's copy is gone
    bool m_transitionRetired=false;
    uint32_t m_suspensionsSeen=0,m_hostKeepSince=0;
    bool m_bootstrapFaultSeen=false;
    bool m_playerResetPending=false; // the copy's native death settles first
};

// Monotonic seconds since the mod loaded.
double NowSeconds();

} // namespace aimp
