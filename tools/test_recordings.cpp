// The shared recordings: the message, the catalog, where the voice is put, and what wins (src/net/recording_wire.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <limits>
#include "net/recording_wire.h"
using namespace aimp::recordings;
int main() {
    const uint32_t hug = Hash("AI_UI_HUG_7468"), ver = Hash("ai_ui_ver_6814"); assert(Find(hug) >= 0 && Find(ver) >= 0 && hug != ver);
    for (unsigned i = 0; i < Count; ++i) { assert(Find(kIds.level[i]) == int(i) && Archive(kIds.archive[i]) && !Archive(kIds.level[i]) && Find(kIds.archive[i]) < 0); for (unsigned k = 0; k < i; ++k) assert(kIds.level[k] != kIds.level[i]); }
    assert(Hash("AI_UI_HUG_7468_MENU") == kIds.archive[Find(hug)] && Find(0) < 0 && !Archive(0) && Find(Hash("AI_UI_SGF_6737")) < 0);      // announcements of the station are no recordings
    uint8_t b[32]{}; Message m, out; m.kind = Kind::Begin; m.serial = 7; m.event = hug; m.rank = 3; m.at[0] = -12.5f; m.at[2] = 40.f;
    assert(Encode(m, b, sizeof b) == Bytes && Decode(b, Bytes, out) && out.event == hug && out.serial == 7 && out.rank == 3 && out.at[0] == -12.5f && out.at[2] == 40.f);
    assert(!Decode(b, Bytes - 1, out) && !Encode(m, b, Bytes - 1) && !Decode(nullptr, Bytes, out));
    b[4] = 2; assert(!Decode(b, Bytes, out)); b[4] = 1; b[0] ^= 1; assert(!Decode(b, Bytes, out)); b[0] ^= 1; b[5] = 3; assert(!Decode(b, Bytes, out));
    Message bad = m; bad.event = 0x12345678; assert(!Encode(bad, b, sizeof b)); bad = m; bad.serial = 0; assert(!Encode(bad, b, sizeof b)); bad = m; bad.rank = 7; assert(!Encode(bad, b, sizeof b));
    bad = m; bad.at[1] = std::numeric_limits<float>::quiet_NaN(); assert(!Encode(bad, b, sizeof b));
    {   // at the terminal when close, else 2 m off on its side; no known place: at the listener
        const float ear[3] = {10, 1, 10}, near_[3] = {11, 1, 10}, far_[3] = {10, 1, 110}, none[3] = {0, 0, 0}; float p[3];
        Place(ear, near_, p); assert(p[0] == 11 && p[2] == 10); Place(ear, far_, p); assert(p[0] == 10 && std::fabs(p[2] - 12) < 1e-4f); Place(ear, none, p); assert(p[0] == 10 && p[1] == 1 && p[2] == 10);
    }
    using Do = Partner::Do; Partner p; Message end = m; end.kind = Kind::End;
    assert(p.Take(end, false, false, 5) == Do::Nothing && !p.on && !p.Stop(true, true, 5));                         // an end without a beginning
    assert(p.Take(m, true, false, 10) == Do::KeepOwn && !p.on); assert(p.Take(m, false, true, 10) == Do::KeepOwn && !p.on);
    assert(p.Take(end, false, false, 11) == Do::Nothing && !p.on);                                                  // its end does not start it either
    assert(p.Take(m, false, false, 100) == Do::Play && p.on && !p.Stop(false, false, 100));
    assert(!std::strcmp(p.Stop(true, false, 101), "own") && !std::strcmp(p.Stop(false, true, 101), "film"));
    end.serial = 6; p.Take(end, false, false, 200); assert(!p.ending); end.serial = 7; p.Take(end, false, false, 200); assert(p.ending && !p.Stop(false, false, 200 + kTailMs - 1) && !std::strcmp(p.Stop(false, false, 200 + kTailMs), "ended_there"));
    p.Take(end, false, false, 500); assert(p.endAt == 200 + kTailMs);                                               // told twice: the first counts
    Message next = m; next.serial = 8; next.event = ver; assert(p.Take(next, false, false, 300) == Do::StopThenPlay && p.event == ver && !p.ending);
    p.Take(end, false, false, 310); assert(!p.ending);                                                              // the end of the one before
    assert(!std::strcmp(p.Stop(false, false, 300 + kLongestMs + 1), "too_long")); p.Over(); assert(!p.on && !p.Stop(true, true, 1));
    std::puts("recordings: ok"); return 0;
}
