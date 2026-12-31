#include "game/game_state.h"
#include "game/peer_puppet_policy.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aimp {

GameState& GameState::Get()
{
    static GameState s;
    return s;
}

void BasisToYawPitch(const glm::mat3& basis, float& yaw, float& pitch)
{
    // Column 2 of the view->world basis is the camera forward vector.
    const glm::vec3 fwd = glm::normalize(basis[2]);
    // CATHODE is Y-up; yaw is measured in the XZ plane.
    yaw   = std::atan2(fwd.x, fwd.z);
    pitch = std::asin(std::clamp(fwd.y, -1.0f, 1.0f));
}

void GameState::SetLocalCamera(const glm::vec3& worldPos, const glm::mat3& basis,
                               const glm::mat4& viewProj, float gameTime)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_local.position = worldPos;
    BasisToYawPitch(basis, m_local.yaw, m_local.pitch);
    m_local.tick    = static_cast<uint32_t>(m_cameraUpdates);
    m_basis         = basis;
    m_viewProj      = viewProj;
    m_gameTime      = gameTime;
    m_cameraValid   = true;
    ++m_cameraUpdates;
}

PlayerPose GameState::LocalPose() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_local;
}

glm::mat4 GameState::ViewProj() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_viewProj;
}

bool GameState::CameraValid() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_cameraValid;
}

uint64_t GameState::CameraUpdateCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_cameraUpdates;
}

void GameState::UpsertRemote(uint64_t id, const char* name, const PlayerPose& pose, double now, bool hasPose)
{
    if (!id || !std::isfinite(now) || (hasPose &&
        !ValidNetworkPose(pose.position.x,pose.position.y,pose.position.z,pose.yaw,pose.pitch))) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = std::find_if(m_remotes.begin(), m_remotes.end(),
                           [id](const RemotePlayer& r) { return r.id == id; });
    if (it == m_remotes.end())
    {
        if(m_remotes.size()>=32)return;
        m_remotes.push_back(RemotePlayer{});
        it = m_remotes.end() - 1;
        it->id           = id;
        it->prevPose     = pose;
        it->prevRecvTime = now;
    }
    else if(hasPose && it->hasPose)
    {
        if((!it->synthetic && !NewerPoseTick(pose.tick,it->pose.tick)) || now<it->recvTime)return;
        it->prevPose     = it->pose;
        it->prevRecvTime = it->recvTime;
    }
    if(hasPose) {
        if(!it->hasPose){it->prevPose=pose;it->prevRecvTime=now;}
        it->pose=pose;it->recvTime=now;it->hasPose=true;
    } else if(!it->hasPose) {it->recvTime=now;}
    it->active   = true;
    if (name)
    {
        strncpy(it->name, name, sizeof(it->name) - 1);
        it->name[sizeof(it->name) - 1] = '\0';
    }
    else if (it->name[0] == '\0')
    {
        strncpy(it->name, "player", sizeof(it->name) - 1);
    }
}

void GameState::UpsertSynthetic(uint64_t id, const char* name, const PlayerPose& pose, double now)
{
    PlayerPose normalized=pose;
    normalized.yaw=std::remainder(normalized.yaw,6.283185307f);
    UpsertRemote(id, name, normalized, now);
    std::lock_guard<std::mutex> lock(m_mutex);
    for (RemotePlayer& r : m_remotes)
        if (r.id == id) r.synthetic = true;
}

void GameState::RemoveRemote(uint64_t id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_remotes.erase(std::remove_if(m_remotes.begin(), m_remotes.end(),
                                   [id](const RemotePlayer& r) { return r.id == id; }),
                    m_remotes.end());
}

void GameState::RemoveSynthetic(uint64_t id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_remotes.erase(std::remove_if(m_remotes.begin(), m_remotes.end(),
        [id](const RemotePlayer& r) { return r.id == id && r.synthetic; }), m_remotes.end());
}

void GameState::RemoveNpcMarkers()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_remotes.erase(std::remove_if(m_remotes.begin(), m_remotes.end(),
        [](const RemotePlayer& r) { return r.IsNpcMarker(); }), m_remotes.end());
}

void GameState::ExpireRemotes(double now, double timeout)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_remotes.erase(std::remove_if(m_remotes.begin(), m_remotes.end(),
                                   [now, timeout](const RemotePlayer& r) {
                                       return !r.synthetic && (now - r.recvTime) > timeout;
                                   }),
                    m_remotes.end());
}

std::vector<RemotePlayer> GameState::Remotes() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_remotes;
}

namespace {

// Shortest-arc interpolation, so a peer turning past +/-pi does not whip all
// the way around the other way.
float LerpAngle(float a, float b, float t)
{
    float d = b - a;
    while (d >  3.14159265f) d -= 6.28318531f;
    while (d < -3.14159265f) d += 6.28318531f;
    return a + d * t;
}

} // namespace

std::vector<RemotePlayer> GameState::RemotesInterpolated(double now, double delay) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<RemotePlayer> out = m_remotes;

    const double renderTime = now - delay;
    for (RemotePlayer& r : out)
    {
        const double span = r.recvTime - r.prevRecvTime;
        if (span <= 0.0)
            continue;   // only one sample so far -- nothing to blend

        double t = (renderTime - r.prevRecvTime) / span;
        if (t < 0.0) t = 0.0;
        // Allow a little extrapolation past the newest sample so a single
        // dropped packet does not freeze the peer in place.
        if (t > 2.0) t = 2.0;
        const float ft = static_cast<float>(t);

        PlayerPose blended;
        blended.position = r.prevPose.position + (r.pose.position - r.prevPose.position) * ft;
        blended.yaw      = LerpAngle(r.prevPose.yaw,   r.pose.yaw,   ft);
        blended.pitch    = LerpAngle(r.prevPose.pitch, r.pose.pitch, ft);
        blended.tick     = r.pose.tick;
        r.pose = blended;
    }
    return out;
}

} // namespace aimp
