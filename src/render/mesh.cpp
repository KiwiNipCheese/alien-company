#include "render/mesh.h"
#include "core/log.h"

#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <vector>

namespace aimp {
namespace {

#pragma pack(push, 1)
struct FileHeader
{
    char     magic[4];
    uint32_t version;
    uint32_t vertexCount;
    uint32_t indexCount;
    float    boundsMin[3];
    float    boundsMax[3];
};
#pragma pack(pop)
static_assert(sizeof(FileHeader) == 40, "aimpmesh header must be 40 bytes");

struct MeshVertex { float px, py, pz, nx, ny, nz; };
static_assert(sizeof(MeshVertex) == 24, "vertex must match the writer");

} // namespace

bool MeshAsset::Load(ID3D11Device* device, const std::string& path)
{
    if (!device) return false;
    Release();

    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
    {
        AIMP_WARN("no player model at %s -- remote players stay as boxes", path.c_str());
        return false;
    }

    FileHeader h = {};
    if (fread(&h, sizeof(h), 1, f) != 1 ||
        h.magic[0] != 'A' || h.magic[1] != 'I' || h.magic[2] != 'M' || h.magic[3] != 'M')
    {
        AIMP_ERR("%s is not an aimpmesh file", path.c_str());
        fclose(f);
        return false;
    }
    if (h.version != 1)
    {
        AIMP_ERR("%s is version %u, this build understands 1", path.c_str(), h.version);
        fclose(f);
        return false;
    }
    // Sanity-bound the counts before allocating from a file on disk.
    if (h.vertexCount == 0 || h.vertexCount > 4000000 ||
        h.indexCount == 0  || h.indexCount  > 12000000 || (h.indexCount % 3) != 0)
    {
        AIMP_ERR("%s has implausible counts (%u verts, %u indices)",
                 path.c_str(), h.vertexCount, h.indexCount);
        fclose(f);
        return false;
    }

    std::vector<MeshVertex> verts(h.vertexCount);
    std::vector<uint32_t>   indices(h.indexCount);
    const bool readOk =
        fread(verts.data(), sizeof(MeshVertex), h.vertexCount, f) == h.vertexCount &&
        fread(indices.data(), sizeof(uint32_t), h.indexCount, f) == h.indexCount;
    fclose(f);

    if (!readOk)
    {
        AIMP_ERR("%s is truncated", path.c_str());
        return false;
    }

    // Reject out-of-range indices rather than letting the GPU read past the
    // vertex buffer.
    for (uint32_t i : indices)
    {
        if (i >= h.vertexCount)
        {
            AIMP_ERR("%s has an out-of-range index (%u >= %u)", path.c_str(), i, h.vertexCount);
            return false;
        }
    }

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(MeshVertex));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = verts.data();
    if (FAILED(device->CreateBuffer(&bd, &init, &m_vb)))
    {
        AIMP_ERR("failed to create vertex buffer for %s", path.c_str());
        Release();
        return false;
    }

    bd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = indices.data();
    if (FAILED(device->CreateBuffer(&bd, &init, &m_ib)))
    {
        AIMP_ERR("failed to create index buffer for %s", path.c_str());
        Release();
        return false;
    }

    m_vertexCount = h.vertexCount;
    m_indexCount  = h.indexCount;
    m_boundsMin   = glm::vec3(h.boundsMin[0], h.boundsMin[1], h.boundsMin[2]);
    m_boundsMax   = glm::vec3(h.boundsMax[0], h.boundsMax[1], h.boundsMax[2]);

    AIMP_INFO("loaded player model %s: %u verts, %u tris, height %.2fm",
              path.c_str(), m_vertexCount, m_indexCount / 3, m_boundsMax.y);
    return true;
}

void MeshAsset::Release()
{
    if (m_vb) { m_vb->Release(); m_vb = nullptr; }
    if (m_ib) { m_ib->Release(); m_ib = nullptr; }
    m_vertexCount = m_indexCount = 0;
}

} // namespace aimp
