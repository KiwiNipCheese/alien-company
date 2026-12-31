#pragma once
#include "game/copy_body.h"
#include <cstdio>
#include <memory>
#include <string>

// Twin only: the partner's drawn poses, whole, frame by frame, for working on copy_work.h without the game (tools/steps_lab.cpp plays them again).
// twin-animate:tape1 begins, tape0 writes aimp-agent\pose-tape.bin. The file holds poses of the game's own skeleton: it stays on this PC.
namespace aimp::copy_tape {
using bones::Trs;
constexpr unsigned kRays = 20, kRows = 5, kColumns = 4;                        // how far the thing before the body is: heights above the floor, to the left and right
constexpr float kRayUp[kRows] = {0.15f, 0.45f, 0.75f, 1.05f, 1.35f}, kRaySide[kColumns] = {-0.35f, -0.13f, 0.13f, 0.35f}, kRayM = 1.4f;
struct Seen { uint32_t at = 0; float from[3]{}, yaw = 0, floor = 0, ahead[kRays]{}; };      // from: on the floor under the body; ahead: metres, kRayM: nothing there
struct Frame {
    double at = 0; float m[16]{}; uint32_t leaf = 0; float time = 0, length = 0; uint32_t clipAt = 0, tick = 0;      // clipAt: ms since the last update of the animation
    uint8_t hands[2]{}, item = 0, left = 0, crouched = 0, free = 0, cut = 0, on = 0; float level = 0, ground = 0, goal = 0; Seen seen;
};
struct Tape {
    static constexpr unsigned kMost = 2600; unsigned bones = 0, count = 0; bool on = false; std::unique_ptr<Frame[]> rows; std::unique_ptr<float[]> poses;      // per bone x y z qx qy qz qw, before and after copy_work
    void Begin(unsigned n) { on = false; count = 0; bones = n; rows.reset(new Frame[kMost]); poses.reset(new float[size_t(kMost) * n * 14]); on = true; }
    void Add(const Frame& f, const Trs* before, const Trs* after) {
        if (!on || count >= kMost) return; rows[count] = f; float* p = poses.get() + size_t(count) * bones * 14; ++count;
        for (const Trs* pose : {before, after}) for (unsigned i = 0; i < bones; ++i) { for (unsigned j = 0; j < 3; ++j) *p++ = pose[i].t[j]; for (unsigned j = 0; j < 4; ++j) *p++ = pose[i].q[j]; } }
    bool Write(const std::string& path, const copy_body::Rig& r, const uint32_t* hashes) {
        on = false; if (!count) return false; FILE* f = nullptr; if (fopen_s(&f, path.c_str(), "wb") || !f) return false;
        const uint32_t head[4] = {0x45504154u, bones, count, uint32_t(sizeof(Frame))}; fwrite(head, 4, 4, f); fwrite(r.parents, 2, bones, f); fwrite(hashes, 4, bones, f); fwrite(r.reference, sizeof(Trs), bones, f);
        fwrite(&r.limbs, sizeof(r.limbs), 1, f); fwrite(&r.low, sizeof(r.low), 1, f); fwrite(r.arms, sizeof(r.arms), 1, f);
        fwrite(rows.get(), sizeof(Frame), count, f); const size_t want = size_t(count) * bones * 14; const bool ok = fwrite(poses.get(), 4, want, f) == want; fclose(f); return ok; }
};
}  // namespace aimp::copy_tape
