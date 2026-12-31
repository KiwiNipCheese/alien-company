#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <mutex>
#include <vector>

namespace aimp {

// A player's replicated pose. Positions are in CATHODE world space, exactly as
// read out of / written into the game's constant buffer.
struct PlayerPose
{
    glm::vec3 position{0.0f};
    float     yaw   = 0.0f;   // radians, around the world up axis
    float     pitch = 0.0f;   // radians
    uint32_t  tick  = 0;
};

struct RemotePlayer
{
    uint64_t   id = 0;
    char       name[24] = {};
    PlayerPose pose;          // most recently received
    PlayerPose prevPose;      // the one before it
    double     recvTime = 0.0;      // when `pose` arrived
    double     prevRecvTime = 0.0;  // when `prevPose` arrived
    bool       active = false;
    bool       hasPose = false; // Hello/name packets cannot drive a native body.
    bool       synthetic = false;   // debug ghost, not a real peer
    bool IsNpcMarker() const { return synthetic && id >= 0x9000u && id < 0x9010u; }
};

// ---------------------------------------------------------------------------
// Shared state between the render thread (which reads the camera out of D3D11
// constant buffers) and the network thread (which replicates it). All access
// goes through the mutex; these are not hot paths.
// ---------------------------------------------------------------------------
class GameState
{
public:
    static GameState& Get();

    // --- written by the render thread -------------------------------------
    void SetLocalCamera(const glm::vec3& worldPos, const glm::mat3& basis,
                        const glm::mat4& viewProj, float gameTime);
    // --- read by anyone ----------------------------------------------------
    PlayerPose LocalPose() const;
    glm::mat4  ViewProj()  const;
    bool       CameraValid() const;
    uint64_t   CameraUpdateCount() const;

    // --- remote players ----------------------------------------------------
    // `now` is the monotonic session clock (net/session.h NowSeconds), recorded
    // so poses can be interpolated rather than snapped.
    void UpsertRemote(uint64_t id, const char* name, const PlayerPose& pose, double now, bool hasPose = true);
    void RemoveRemote(uint64_t id);
    void RemoveSynthetic(uint64_t id);
    void RemoveNpcMarkers();
    void UpsertSynthetic(uint64_t id, const char* name, const PlayerPose& pose, double now);
    std::vector<RemotePlayer> Remotes() const;

    // Poses resampled for smooth playback. Snapshots arrive at send_rate_hz
    // (20 by default) but we render at hundreds of frames per second, so we
    // replay the timeline `delay` seconds in the past and interpolate between
    // the two snapshots that bracket it. One send interval of delay is enough
    // to always have a newer sample to aim at.
    std::vector<RemotePlayer> RemotesInterpolated(double now, double delay) const;

    // Drops peers that have stopped sending.
    void ExpireRemotes(double now, double timeout);

private:
    mutable std::mutex        m_mutex;
    PlayerPose                m_local;
    glm::mat4                 m_viewProj{1.0f};
    glm::mat3                 m_basis{1.0f};
    float                     m_gameTime = 0.0f;
    bool                      m_cameraValid = false;
    uint64_t                  m_cameraUpdates = 0;
    std::vector<RemotePlayer> m_remotes;
};

// Convert a camera basis (view->world rotation) into yaw/pitch and back.
void  BasisToYawPitch(const glm::mat3& basis, float& yaw, float& pitch);

} // namespace aimp
