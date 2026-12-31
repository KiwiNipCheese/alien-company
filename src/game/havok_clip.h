#pragma once
#include "net/bone_pose.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// The game's own clips read from its ANIMATION.PAK: Havok 2012.2 packfiles (32 bit) with an hkaSplineCompressedAnimation, and the
// reference skeletons they are made for. Bytes in, bone transforms out; nothing of the engine is used or touched. Every read is
// checked against the file: a damaged or modded one is refused (Valid false), never followed.
// Checked against a second reader on the installed file.
namespace aimp::havok_clip {
using bones::Trs;

struct Bytes {
    const uint8_t* data = nullptr; size_t size = 0; mutable bool ok = true;
    bool Has(size_t at, size_t n) const { if (at <= size && n <= size - at) return true; ok = false; return false; }
    template<class T> T Get(size_t at) const { T v{}; if (Has(at, sizeof(T))) std::memcpy(&v, data + at, sizeof(T)); return v; }
};

// A packfile: three sections; pointers are the fixups of __data__, objects its virtual fixups.
struct Pack {
    Bytes b; uint32_t base = 0; struct Link { uint32_t from, to; }; std::vector<Link> links; bool ok = false;
    struct Object { uint32_t at; char name[40]; }; std::vector<Object> objects;
    bool Open(const uint8_t* data, size_t size) {
        *this = {}; b.data = data; b.size = size;
        if (size < 64 + 3 * 48 || b.Get<uint32_t>(0) != 0x57E0E057u || b.Get<uint32_t>(4) != 0x10C0C010u || b.Get<uint8_t>(16) != 4 || b.Get<uint32_t>(20) != 3) return false;
        uint32_t names = 0, d[7]{};
        for (unsigned s = 0; s < 3; ++s) {
            char tag[20]{}; std::memcpy(tag, data + 64 + 48 * s, 19);
            if (!std::strcmp(tag, "__classnames__")) names = b.Get<uint32_t>(64 + 48 * s + 20);
            if (!std::strcmp(tag, "__data__")) for (unsigned k = 0; k < 7; ++k) d[k] = b.Get<uint32_t>(64 + 48 * s + 20 + 4 * k);
        }
        base = d[0]; if (!names || !base || base > size) return false;
        for (unsigned k = 1; k < 5; ++k) if (d[k] > size - base || (k > 1 && d[k] < d[k - 1])) return false;
        for (uint32_t o = d[1]; o + 8 <= d[2]; o += 8) { const auto x = b.Get<uint32_t>(base + o); if (x != 0xFFFFFFFFu) links.push_back({x, b.Get<uint32_t>(base + o + 4)}); }
        for (uint32_t o = d[2]; o + 12 <= d[3]; o += 12) { const auto x = b.Get<uint32_t>(base + o); if (x != 0xFFFFFFFFu) links.push_back({x, b.Get<uint32_t>(base + o + 8)}); }
        for (uint32_t o = d[3]; o + 12 <= d[4]; o += 12) {
            const auto x = b.Get<uint32_t>(base + o); if (x == 0xFFFFFFFFu) continue;
            Object e{x, {}}; const size_t at = size_t(names) + b.Get<uint32_t>(base + o + 8);
            for (unsigned k = 0; k < sizeof(e.name) - 1 && at + k < size && data[at + k]; ++k) e.name[k] = char(data[at + k]);
            objects.push_back(e);
        }
        std::stable_sort(links.begin(), links.end(), [](const Link& x, const Link& y) { return x.from < y.from; });
        return ok = b.ok;
    }
    template<class T> T Get(uint32_t at) const { return b.Get<T>(size_t(base) + at); }
    bool Pointer(uint32_t at, uint32_t& to) const { const auto l = std::lower_bound(links.begin(), links.end(), at, [](const Link& x, uint32_t v) { return x.from < v; }); if (l == links.end() || l->from != at) return false; to = l->to; return true; }
    // An hkArray: pointer, size, capacity. `each`: bytes of one element, all of them inside the file.
    bool Array(uint32_t at, unsigned each, uint32_t& to, uint32_t& count) const {
        count = Get<uint32_t>(at + 4); to = 0; if (!count) return true;
        return count < 1u << 20 && Pointer(at, to) && b.Has(size_t(base) + to, size_t(count) * each);
    }
    bool Find(const char* cls, uint32_t& at) const { for (const auto& o : objects) if (!std::strcmp(o.name, cls)) { at = o.at; return true; } return false; }
};

// SKELE\SK\<fnv of its name>: length, packfile, then two tables of name hashes. The second one has the hashes that are alike in every human
// skeleton (evaluated_pose_rig.h): bone count twice, {hash, entry} per bone, bone index per entry.
struct Skeleton {
    unsigned count = 0; int16_t parents[bones::MaxBones]{}; uint32_t hashes[bones::MaxBones]{}; Trs rest[bones::MaxBones];
    bool Read(const std::vector<uint8_t>& file) {
        count = 0; Bytes f{file.data(), file.size()}; const auto length = f.Get<uint32_t>(0); Pack p; uint32_t at = 0, to = 0, n = 0;
        if (!f.ok || !f.Has(4, length) || !p.Open(file.data() + 4, length) || !p.Find("hkaSkeleton", at)) return false;
        if (!p.Array(at + 12, 2, to, n) || !n || n > bones::MaxBones) return false;
        for (uint32_t i = 0; i < n; ++i) { parents[i] = p.Get<int16_t>(to + 2 * i); if (parents[i] < -1 || parents[i] >= int(i)) return false; }
        uint32_t m = 0; if (!p.Array(at + 36, sizeof(Trs), to, m) || m != n) return false;
        for (uint32_t i = 0; i < n; ++i) { rest[i] = p.Get<Trs>(to + uint32_t(sizeof(Trs)) * i); if (!bones::Valid(rest[i])) return false; }
        size_t table = 4 + size_t(length); if (f.Get<uint32_t>(table) != n) return false;
        table += 8 + 12 * size_t(n); if (f.Get<uint32_t>(table) != n || !f.Has(table, 8 + 12 * size_t(n))) return false;
        for (uint32_t i = 0; i < n; ++i) hashes[i] = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const auto hash = f.Get<uint32_t>(table + 8 + 8 * i), entry = f.Get<uint32_t>(table + 12 + 8 * i); if (entry >= n) return false;
            const auto bone = f.Get<uint32_t>(table + 8 + 8 * size_t(n) + 4 * entry); if (bone >= n || hashes[bone] || !hash) return false;
            hashes[bone] = hash;
        }
        count = f.ok ? n : 0; return count != 0;
    }
    int Bone(uint32_t hash) const { for (unsigned i = 0; i < count; ++i) if (hashes[i] == hash) return int(i); return -1; }
};

struct Root { float t[3]{}, yaw = 0; };       // the extracted motion of a clip: where its root has gone, model space

// One clip of STREAMED\ANIM_CLIP_DB_SEC_<n>.BIN: {count, skeletons}, length, packfile. Each track is translation, rotation, scale; each of
// them constant or a B-spline over the frames of its block. Unpacked once, sampled by any thread.
class Clip {
public:
    float length = 0; unsigned tracks = 0; std::vector<int16_t> bone;      // bone: of the clip's skeleton, per track
    bool Read(const std::vector<uint8_t>& file) {
        Pack p; uint32_t a = 0, binding = 0; *this = {};
        return Open(file, p) && p.Find("hkaSplineCompressedAnimation", a) && p.Find("hkaAnimationBinding", binding) && Read(p, a, binding);
    }
    // RESIDENT\ANIM_CLIP_DB_SEC_<n>.BIN: the same around many clips. `p`: opened once for all of them; `index`: which binding.
    static bool Open(const std::vector<uint8_t>& file, Pack& p) {
        Bytes f{file.data(), file.size()}; const auto skeletons = f.Get<uint32_t>(0); if (!f.ok || skeletons > 64) return false;
        const auto size = f.Get<uint32_t>(4 + 4 * size_t(skeletons)); const size_t start = 8 + 4 * size_t(skeletons);
        return f.Has(start, size) && p.Open(file.data() + start, size);
    }
    bool Read(const Pack& p, uint32_t index) {
        *this = {}; uint32_t c = 0, to = 0, n = 0, binding = 0, a = 0;
        return p.Find("hkaAnimationContainer", c) && p.Array(c + 32, 4, to, n) && index < n && p.Pointer(to + 4 * index, binding) && p.Pointer(binding + 12, a) && Read(p, a, binding);
    }
    bool Read(const Pack& p, uint32_t a, uint32_t binding) {
        uint32_t to = 0, n = 0;
        const float total = p.Get<float>(a + 0x0C); tracks = p.Get<uint32_t>(a + 0x10); const auto floats = p.Get<uint32_t>(a + 0x14), blockCount = p.Get<uint32_t>(a + 0x2C);
        blockTime = p.Get<float>(a + 0x38); frameTime = p.Get<float>(a + 0x40);
        if (!(total > 0 && total < 600) || !tracks || tracks > bones::MaxBones || floats > 256 || !blockCount || blockCount > 64 || !(frameTime > 0) || !(blockTime > 0)) return Fail();
        std::vector<uint32_t> offsets(blockCount);
        if (!p.Array(a + 0x44, 4, to, n) || n != blockCount) return Fail();
        for (uint32_t i = 0; i < n; ++i) offsets[i] = p.Get<uint32_t>(to + 4 * i);
        if (!p.Array(a + 0x74, 1, to, n) || !n) return Fail();
        Bytes d{p.b.data + p.base + to, n};
        blocks.resize(size_t(blockCount) * tracks);
        for (uint32_t i = 0; i < blockCount; ++i) if (!Unpack(d, offsets[i], floats, &blocks[size_t(i) * tracks])) return Fail();
        if (!p.Array(binding + 16, 2, to, n)) return Fail();
        bone.resize(tracks); for (unsigned i = 0; i < tracks; ++i) { bone[i] = n ? (i < n ? p.Get<int16_t>(to + 2 * i) : int16_t(-1)) : int16_t(i); if (bone[i] >= int(bones::MaxBones)) return Fail(); }
        uint32_t motion = 0;
        if (p.Pointer(a + 0x18, motion) && p.Array(motion + 0x34, 16, to, n) && n) { path.resize(n); for (uint32_t i = 0; i < n; ++i) path[i] = p.Get<Four>(to + 16 * i); pathTime = p.Get<float>(motion + 0x30); }
        if (!p.b.ok || !d.ok) return Fail();
        for (const auto& v : path) for (const float x : v.v) if (!std::isfinite(x)) return Fail();
        length = total; return true;
    }
    bool Whole() const { return length > 0; }
    // The transforms of all tracks at `time`, under their parents. `out` holds `tracks` of them.
    void Sample(float time, Trs* out) const {
        if (!Whole()) return;
        const float t = time > 0 ? (time < length ? time : length) : 0; const size_t count = blocks.size() / tracks;
        size_t block = size_t(t / blockTime); if (block >= count) block = count - 1;
        const float frame = (t - float(block) * blockTime) / frameTime;
        for (unsigned i = 0; i < tracks; ++i) {
            const auto& track = blocks[block * tracks + i]; float v[4];
            track.part[0].At(frame, v); for (unsigned j = 0; j < 3; ++j) out[i].t[j] = v[j]; out[i].t[3] = 0;
            track.part[1].At(frame, v); float q = 0; for (const float x : v) q += x * x; q = std::sqrt(q);
            for (unsigned j = 0; j < 4; ++j) out[i].q[j] = q > 1e-6f ? v[j] / q : (j == 3 ? 1.f : 0.f);
            track.part[2].At(frame, v); for (unsigned j = 0; j < 3; ++j) out[i].s[j] = v[j]; out[i].s[3] = 0;
        }
    }
    Root RootAt(float time) const {
        Root r; if (path.empty() || !(pathTime > 0)) return r;
        const float at = (time > 0 ? (time < pathTime ? time / pathTime : 1.f) : 0.f) * float(path.size() - 1); size_t i = size_t(at); if (i + 1 >= path.size()) i = path.size() > 1 ? path.size() - 2 : 0;
        const auto &a = path[i], &b = path[i + 1 < path.size() ? i + 1 : i]; const float w = at - float(i);
        for (unsigned j = 0; j < 3; ++j) r.t[j] = a.v[j] + (b.v[j] - a.v[j]) * w; r.yaw = a.v[3] + (b.v[3] - a.v[3]) * w; return r;
    }
private:
    struct Four { float v[4]; };
    struct Spline {
        std::vector<uint8_t> knots; std::vector<Four> points; unsigned degree = 0;      // no knots: one constant point
        void At(float frame, float out[4]) const {
            if (knots.empty()) { for (unsigned j = 0; j < 4; ++j) out[j] = points.empty() ? 0 : points[0].v[j]; return; }
            const unsigned last = unsigned(points.size()) - 1; const float end = float(knots[last + 1]); if (frame > end) frame = end; if (!(frame > float(knots[0]))) frame = float(knots[0]);
            unsigned span = degree; while (span < last && frame >= float(knots[span + 1])) ++span;
            float n[4] = {1, 0, 0, 0};
            for (unsigned i = 1; i <= degree; ++i) { float saved = 0;
                for (unsigned r = 0; r < i; ++r) { const float right = float(knots[span + r + 1]) - frame, left = frame - float(knots[span + 1 + r - i]), den = right + left, part = den > 0 ? n[r] / den : 0;
                    n[r] = saved + right * part; saved = left * part; }
                n[i] = saved; }
            for (unsigned j = 0; j < 4; ++j) { out[j] = 0; for (unsigned i = 0; i <= degree; ++i) out[j] += n[i] * points[span - degree + i].v[j]; }
        }
    };
    struct Track { Spline part[3]; };
    std::vector<Track> blocks; std::vector<Four> path; float blockTime = 0, frameTime = 0, pathTime = 0;
    bool Fail() { *this = {}; return false; }
    // 40 bits: three components of 12, the index of the left-out one, its sign.
    static bool Quat(const Bytes& d, size_t& at, unsigned type, Four& out) {
        float c[3]; unsigned gap = 0; bool minus = false;
        if (type == 1) { uint64_t v = 0; if (!d.Has(at, 5)) return false; std::memcpy(&v, d.data + at, 5); at += 5;
            for (unsigned i = 0; i < 3; ++i) c[i] = float(int((v >> (12 * i)) & 0xFFF) - 2049) * 0.000345436f; gap = unsigned(v >> 36) & 3; minus = (v >> 38) & 1; }
        else if (type == 2) { uint16_t w[3]; for (auto& x : w) { x = d.Get<uint16_t>(at); at += 2; } if (!d.ok) return false;
            for (unsigned i = 0; i < 3; ++i) c[i] = float(int(w[i] & 0x7FFF) - 16383) * 0.000043161f; gap = ((w[1] >> 14) & 2) | ((w[0] >> 15) & 1); minus = (w[2] >> 15) != 0; }
        else if (type == 5) { out = d.Get<Four>(at); at += 16; return d.ok; }
        else return false;                                       // the other packings do not occur in the clips that are used
        const float rest = 1 - c[0] * c[0] - c[1] * c[1] - c[2] * c[2]; unsigned k = 0;
        for (unsigned j = 0; j < 4; ++j) out.v[j] = j == gap ? (rest > 0 ? std::sqrt(rest) : 0) * (minus ? -1.f : 1.f) : c[k++];
        return true;
    }
    static bool Knots(const Bytes& d, size_t& at, Spline& s, unsigned& last) {
        last = d.Get<uint16_t>(at); s.degree = d.Get<uint8_t>(at + 2); at += 3; const size_t n = size_t(last) + s.degree + 2;
        if (!d.ok || !s.degree || s.degree > 3 || last < s.degree || last > 4096 || !d.Has(at, n)) return false;
        s.knots.assign(d.data + at, d.data + at + n); at += n; return true;
    }
    static bool Vector(const Bytes& d, size_t base, size_t& at, unsigned flags, unsigned quant, float identity, Spline& s) {
        const auto align = [&] { at = base + ((at - base + 3) & ~size_t(3)); };
        if (!(flags & 0x70)) { Four v{{identity, identity, identity, 0}}; for (unsigned i = 0; i < 3; ++i) if (flags & (1u << i)) { v.v[i] = d.Get<float>(at); at += 4; } s.points.assign(1, v); align(); return d.ok; }
        unsigned last = 0; if (quant > 1 || !Knots(d, at, s, last)) return false; align();
        float low[3], high[3]; bool moves[3];
        for (unsigned i = 0; i < 3; ++i) { moves[i] = (flags & (0x10u << i)) != 0; low[i] = high[i] = identity;
            if (moves[i]) { low[i] = d.Get<float>(at); high[i] = d.Get<float>(at + 4); at += 8; } else if (flags & (1u << i)) { low[i] = high[i] = d.Get<float>(at); at += 4; } }
        s.points.resize(size_t(last) + 1);
        for (auto& p : s.points) { p.v[3] = 0; for (unsigned i = 0; i < 3; ++i) { float w = 0;
            if (moves[i] && quant) { w = float(d.Get<uint16_t>(at)) / 65535.f; at += 2; } else if (moves[i]) { w = float(d.Get<uint8_t>(at)) / 255.f; ++at; }
            p.v[i] = low[i] + (high[i] - low[i]) * w; } if (!d.ok) return false; }
        align(); return d.ok;
    }
    static bool Rotation(const Bytes& d, size_t base, size_t& at, unsigned flags, unsigned type, Spline& s) {
        const size_t unit = type == 1 ? 1 : type == 2 ? 2 : 4; const auto align = [&](size_t n) { at = base + (at - base + n - 1) / n * n; };
        if (flags & 0xF0) { unsigned last = 0; if (!Knots(d, at, s, last)) return false; align(unit); s.points.resize(size_t(last) + 1); for (auto& p : s.points) if (!Quat(d, at, type, p)) return false;
            // One sign along the curve: q and -q are the same turn, and a sum of both is none.
            for (size_t i = 1; i < s.points.size(); ++i) { float dot = 0; for (unsigned j = 0; j < 4; ++j) dot += s.points[i].v[j] * s.points[i - 1].v[j]; if (dot < 0) for (auto& x : s.points[i].v) x = -x; } }
        else if (flags & 0x0F) { align(unit); s.points.resize(1); if (!Quat(d, at, type, s.points[0])) return false; }
        else s.points.assign(1, Four{{0, 0, 0, 1}});
        align(4); return d.ok;
    }
    bool Unpack(const Bytes& d, size_t base, unsigned floats, Track* out) const {
        if (!d.Has(base, size_t(tracks) * 4 + floats)) return false;
        size_t at = base + ((size_t(tracks) * 4 + floats + 3) & ~size_t(3));
        for (unsigned i = 0; i < tracks; ++i) { const uint8_t* m = d.data + base + 4 * size_t(i);
            if (!Vector(d, base, at, m[1], m[0] & 3u, 0, out[i].part[0]) || !Rotation(d, base, at, m[2], (m[0] >> 2) & 15u, out[i].part[1]) || !Vector(d, base, at, m[3], (m[0] >> 6) & 3u, 1, out[i].part[2])) return false; }
        return true;
    }
};
}  // namespace aimp::havok_clip
