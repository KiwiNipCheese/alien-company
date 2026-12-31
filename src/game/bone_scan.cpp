#include "game/bone_scan.h"

#include "core/config.h"
#include "core/log.h"

#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <cstdio>

namespace aimp {
namespace {

// A candidate interpretation of a constant buffer as a matrix palette.
struct Fit
{
    int   offset = 0;      // bytes skipped before the first entry (header)
    int   stride = 0;      // bytes per bone
    int   count  = 0;      // entries that fit
    int   pct    = -1;     // percent that pass the structural test
    bool  rowMajor = true;
    const char* kind = "matrix";   // "matrix" or "quat+trans"
};

struct SizeStat
{
    uint64_t seen = 0;
    uint64_t analysed = 0;
    Fit      best;                 // best fit ever seen for this size
    bool     everNonZero = false;
    uint32_t bindFlags = 0;
    int      sources = 0;          // bitmask: 1 = Map, 2 = UpdateSubresource
    float    sample[16] = {};      // the winning first matrix, for eyeballing
};

std::mutex                   g_mutex;
std::map<uint32_t, SizeStat> g_sizes;
uint64_t                     g_offered = 0;

bool Finite(float v) { return v == v && std::fabs(v) < 1.0e6f; }

// Fraction of matrices whose 3x3 part is orthonormal, as a percentage.
// Checked both row-major and column-major, because a transposed palette is a
// completely different set of numbers but an equally valid layout.
// Only a sample of entries is inspected. A percentage over 64 entries is
// statistically identical to one over 8192, and testing every entry of every
// candidate layout cost seconds per frame.
constexpr int kMaxTested = 64;

int OrthonormalPercent(const float* f, int count, int strideFloats, bool rowMajor)
{
    int good = 0, tested = 0;
    const int limit = count < kMaxTested ? count : kMaxTested;

    for (int m = 0; m < limit; ++m)
    {
        const float* mat = f + m * strideFloats;

        float basis[3][3];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
            {
                // Row-major 3x4/4x4: element (r,c) is at r*4 + c.
                const float v = rowMajor ? mat[r * 4 + c] : mat[c * 4 + r];
                if (!Finite(v)) return 0;
                basis[r][c] = v;
            }

        auto len = [](const float* v) {
            return std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
        };
        const float l0 = len(basis[0]), l1 = len(basis[1]), l2 = len(basis[2]);
        const float d01 = basis[0][0]*basis[1][0] + basis[0][1]*basis[1][1] + basis[0][2]*basis[1][2];

        ++tested;
        // Allow generous scale: skinning matrices can carry non-uniform scale.
        const bool unitish = (l0 > 0.5f && l0 < 2.0f) &&
                             (l1 > 0.5f && l1 < 2.0f) &&
                             (l2 > 0.5f && l2 < 2.0f);
        if (unitish && std::fabs(d01) < 0.25f)
            ++good;
    }
    return tested ? (good * 100 / tested) : 0;
}

// Havok's native bone transform is hkQsTransform: a quaternion, a translation
// and a scale -- not a matrix. A palette stored that way is invisible to an
// orthonormality test, so look for unit quaternions directly.
int UnitQuaternionPercent(const float* f, int count, int strideFloats, int quatOffset)
{
    int good = 0, tested = 0;
    const int limit = count < kMaxTested ? count : kMaxTested;
    for (int i = 0; i < limit; ++i)
    {
        const float* q = f + i * strideFloats + quatOffset;
        for (int k = 0; k < 4; ++k)
            if (!Finite(q[k])) return 0;

        const float len2 = q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3];
        ++tested;
        if (len2 > 0.95f && len2 < 1.05f) ++good;
    }
    return tested ? (good * 100 / tested) : 0;
}

} // namespace

void BoneScanOnBufferMapped(uint32_t byteWidth, const void* data,
                            uint32_t bindFlags, int source)
{
    if (!Config::Get().scanBoneBuffers || !data) return;
    if (byteWidth < 256 || byteWidth > 128 * 1024 || (byteWidth % 16) != 0) return;

    std::lock_guard<std::mutex> lock(g_mutex);
    ++g_offered;
    SizeStat& st = g_sizes[byteWidth];
    ++st.seen;
    st.bindFlags |= bindFlags;
    st.sources |= source;

    // Searching every buffer would cost more than the game's own frame. One in
    // 512 is plenty to characterise a size that appears hundreds of thousands
    // of times.
    if ((st.seen % 4096) != 0) return;
    ++st.analysed;

    const float* base = static_cast<const float*>(data);

    // Is there anything here at all? An all-zero buffer cannot be identified.
    bool nonZero = false;
    const uint32_t zeroScan = (byteWidth / 4) < 1024 ? (byteWidth / 4) : 1024;
    for (uint32_t i = 0; i < zeroScan && !nonZero; ++i)
        if (base[i] != 0.0f && Finite(base[i])) nonZero = true;
    if (!nonZero) return;
    st.everNonZero = true;

    // Search over plausible header sizes and both matrix layouts. A palette is
    // frequently preceded by a header, which is why testing only offset 0
    // finds nothing.
    for (int offset = 0; offset <= 512 && offset + 64 <= static_cast<int>(byteWidth); offset += 16)
    {
        const int remaining = static_cast<int>(byteWidth) - offset;
        // Quaternion-based layouts: quat+trans (32B), quat+trans+scale (48B),
        // and the same with the translation first.
        for (int qstride : {32, 48})
        {
            const int qcount = remaining / qstride;
            if (qcount >= 8 && qcount <= 8192)
            {
                const int qstrideFloats = qstride / 4;
                const float* qf = base + offset / 4;
                for (int qoff : {0, 4})
                {
                    const int pct = UnitQuaternionPercent(qf, qcount, qstrideFloats, qoff);
                    if (pct > st.best.pct)
                    {
                        st.best.pct    = pct;
                        st.best.offset = offset;
                        st.best.stride = qstride;
                        st.best.count  = qcount;
                        st.best.kind   = (qoff == 0) ? "quat+trans" : "trans+quat";
                        std::memcpy(st.sample, qf, sizeof(st.sample));
                    }
                }
            }
        }

        for (int stride : {64, 48})
        {
            // The cap used to be 1024, which silently skipped the largest
            // buffers entirely -- they were reported as "no fit found" when in
            // truth they had never been tested.
            const int count = remaining / stride;
            if (count < 8 || count > 8192) continue;

            const int strideFloats = stride / 4;
            const float* f = base + offset / 4;

            for (int rm = 0; rm < 2; ++rm)
            {
                const int pct = OrthonormalPercent(f, count, strideFloats, rm == 0);
                if (pct > st.best.pct)
                {
                    st.best.pct      = pct;
                    st.best.offset   = offset;
                    st.best.stride   = stride;
                    st.best.count    = count;
                    st.best.rowMajor = (rm == 0);
                    st.best.kind     = "matrix";
                    std::memcpy(st.sample, f, sizeof(st.sample));
                }
            }
        }
    }
}

int BoneScanCandidateCount()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    int n = 0;
    for (const auto& kv : g_sizes)
        if (kv.second.best.pct >= 70) ++n;
    return n;
}

void BoneScanReport()
{
    std::lock_guard<std::mutex> lock(g_mutex);

    AIMP_INFO("=== bone palette scan: %llu buffers, %zu sizes ===",
              static_cast<unsigned long long>(g_offered), g_sizes.size());

    for (const auto& kv : g_sizes)
    {
        const SizeStat& st = kv.second;
        const Fit& b = st.best;

        char kind[64];
        _snprintf_s(kind, sizeof(kind), _TRUNCATE, "%s%s%s%s",
                    (st.bindFlags & 0x4) ? "CB " : "",       // CONSTANT_BUFFER
                    (st.bindFlags & 0x8) ? "SRV " : "",      // SHADER_RESOURCE
                    (st.sources & 1) ? "map " : "",
                    (st.sources & 2) ? "update" : "");

        if (b.pct < 0)
        {
            AIMP_INFO("  %6u bytes  seen %-9llu [%s] %s", kv.first,
                      static_cast<unsigned long long>(st.seen), kind,
                      st.everNonZero ? "no fit found" : "always zero");
            continue;
        }

        const char* verdict = b.pct >= 85 ? "STRONG MATCH"
                            : b.pct >= 60 ? "possible"
                                          : "unlikely";
        AIMP_INFO("  %6u bytes  seen %-9llu [%s] %-12s %3d%% pass  "
                  "%d x %dB as %s, header %dB",
                  kv.first, static_cast<unsigned long long>(st.seen), kind, verdict,
                  b.pct, b.count, b.stride, b.kind, b.offset);

        if (b.pct >= 60)
        {
            AIMP_INFO("      first matrix rows: [%.3f %.3f %.3f %.3f] [%.3f %.3f %.3f %.3f]",
                      st.sample[0], st.sample[1], st.sample[2], st.sample[3],
                      st.sample[4], st.sample[5], st.sample[6], st.sample[7]);
            AIMP_INFO("                         [%.3f %.3f %.3f %.3f] [%.3f %.3f %.3f %.3f]",
                      st.sample[8], st.sample[9], st.sample[10], st.sample[11],
                      st.sample[12], st.sample[13], st.sample[14], st.sample[15]);
        }
    }
}

} // namespace aimp
