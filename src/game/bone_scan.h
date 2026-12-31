#pragma once
#include <cstdint>

namespace aimp {

// ---------------------------------------------------------------------------
// Finds the skinning bone-matrix palette by watching what the game uploads.
//
// Why runtime rather than reading the files: the skeletons and animations live
// in DATA/GLOBAL/ANIMATION.PAK, which is 452 MB of Havok -- 1,297 root level
// containers, ~24,000 hkaSplineCompressedAnimation blobs. CathodeLib locates
// them but deliberately does not parse them; a spline-compressed Havok decoder
// is a project in its own right. The game, meanwhile, hands the finished bone
// matrices to the GPU every single frame, and we already sit on Map/Unmap.
//
// A palette is recognised by shape, not by guesswork: interpret the buffer as
// an array of 3x4 or 4x4 matrices and require the 3x3 part of most entries to
// be orthonormal (row lengths ~1, rows mutually perpendicular) with plausible
// translations. Random constant data essentially never satisfies that.
// ---------------------------------------------------------------------------

// Offered every constant buffer the game maps. Cheap when scanning is off.
// `source` is 1 for Map/Unmap, 2 for UpdateSubresource. `bindFlags` is the
// D3D11_BIND_* mask, so the report can say whether a promising buffer is a
// constant buffer or a structured/shader-resource one.
void BoneScanOnBufferMapped(uint32_t byteWidth, const void* data,
                            uint32_t bindFlags, int source);

// Dump what has been learned so far to the log.
void BoneScanReport();

// Number of distinct buffer sizes that looked like a matrix palette.
int BoneScanCandidateCount();

} // namespace aimp
