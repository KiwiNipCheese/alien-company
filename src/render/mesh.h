#pragma once
#include <glm/glm.hpp>
#include <string>

struct ID3D11Device;
struct ID3D11Buffer;

namespace aimp {

// ---------------------------------------------------------------------------
// A mesh extracted from the game's own model data by tools/cathode_extract.py.
//
// File layout (.aimpmesh, little-endian):
//     'AIMM', u32 version, u32 vertexCount, u32 indexCount,
//     float3 boundsMin, float3 boundsMax,
//     vertexCount * { float3 position, float3 normal },
//     indexCount  * u32
//
// Geometry is in CATHODE character space: feet at y = 0, head around y = 1.75,
// facing +z, in metres. That matches the units we read out of the game's own
// camera constant buffer, so no rescaling is needed.
// ---------------------------------------------------------------------------
class MeshAsset
{
public:
    bool Load(ID3D11Device* device, const std::string& path);
    void Release();

    bool Valid() const { return m_vb != nullptr && m_ib != nullptr; }
    ID3D11Buffer* VertexBuffer() const { return m_vb; }
    ID3D11Buffer* IndexBuffer()  const { return m_ib; }
    unsigned IndexCount()        const { return m_indexCount; }

    const glm::vec3& BoundsMin() const { return m_boundsMin; }
    const glm::vec3& BoundsMax() const { return m_boundsMax; }
    float EyeHeight() const { return m_boundsMax.y * 0.96f; }

private:
    ID3D11Buffer* m_vb = nullptr;
    ID3D11Buffer* m_ib = nullptr;
    unsigned      m_vertexCount = 0;
    unsigned      m_indexCount  = 0;
    glm::vec3     m_boundsMin{0.0f};
    glm::vec3     m_boundsMax{0.0f};
};

} // namespace aimp
