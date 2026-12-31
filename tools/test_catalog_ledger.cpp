// The watch over catalog allocations (src/game/catalog_lifetime_ledger.h) nearly full (15392 of 16384 rows, a miss walked 4962 of them, in every
// PoolFree of the game): a miss is cheap at any fill, and rows nobody needs make room, so that a long session never fills it.
#include "game/catalog_lifetime_ledger.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>
using namespace aimp::catalog_lifetime;
namespace {
constexpr uintptr_t kPool = 0x66C4E54, kStatic = 0x7000;
double Ns(Ledger& l, const std::vector<uintptr_t>& strangers) {
    unsigned found = 0; const auto t0 = std::chrono::steady_clock::now();
    for (const auto p : strangers) found += l.Find(p) != nullptr;
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / double(strangers.size());
    assert(!found); return ns;
}
// A catalog with `rows` allocations, loaded and retained, as CatalogLoad leaves it.
uint64_t Load(Ledger& l, uintptr_t header, uintptr_t first, unsigned rows, unsigned step = 0x40) {
    const auto token = l.CatalogConstructed(header, 1); assert(token && l.PinRoot(token, kStatic) && l.BeginLoad(token));
    for (unsigned i = 0; i < rows; ++i) { const auto t = l.Begin(kPool, Operation::Allocate); assert(l.End(t)); if (!l.ObserveAllocation(t, first + i * step, 0x30, token)) break; }
    l.EndLoad(token, true); return token;
}
void Free(Ledger& l, uintptr_t p) { const auto t = l.Begin(kPool, Operation::Free, p); assert(l.End(t)); }
}
int main() {
    auto l = std::make_unique<Ledger>();
    assert(l->End(l->Begin(kPool, Operation::Construct)));
    std::vector<uintptr_t> strangers; uint32_t x = 7;
    for (unsigned i = 0; i < 20000; ++i) { x = x * 1664525u + 1013904223u; strangers.push_back(0x20000000u + (x & 0x03FFFFFCu)); }
    const double empty = Ns(*l, strangers);

    // Two full catalogs, as in every game with a partner.
    const auto shared = Load(*l, 0x1000, 0x0D000000, 7710), own = Load(*l, 0x2000, 0x0E000000, 7682);
    assert(!l->failed && l->TranscriptCurrent(shared) && l->TranscriptCurrent(own));
    const double live = Ns(*l, strangers);
    // How far a miss walks: rows looked at, not time, so that a busy PC does not matter.
    double walked = 0; unsigned most = 0;
    for (const auto p : strangers) { unsigned n = 0; for (unsigned r = l->heads[Ledger::Chain(p)]; r; r = l->next[r - 1]) ++n; walked += n; if (n > most) most = n; }
    walked /= double(strangers.size());
    printf("a miss: %.1f ns empty, %.1f ns with 15392 rows; rows walked %.2f on average, %u at most\n", empty, live, walked, most);
    assert(walked < 3 && most < 40);

    // What the loader takes and gives back leaves nothing behind, however often.
    for (unsigned i = 0; i < 200000; ++i) {
        const auto p = 0x30000000u + (i % 9000) * 0x20; const auto t = l->Begin(kPool, Operation::Allocate); assert(l->End(t) && l->ObserveAllocation(t, p, 16, 0)); Free(*l, p); assert(!l->Find(p));
    }
    assert(!l->failed && l->used == 15392 && l->TranscriptCurrent(shared) && l->TranscriptCurrent(own));
    // Every row is still found, with its own serial, and a row used again never matches an old pin.
    for (unsigned i = 0; i < 7710; ++i) { const auto* a = l->Find(0x0D000000 + i * 0x40); assert(a && a->catalog == shared && l->Matches(*a)); }

    // A long session: partners that come and go, each with a catalog of its own that is abandoned.
    uint64_t last = own; unsigned header = 0;
    for (unsigned n = 0; n < 200; ++n) {
        const auto pin = *l->Find(n ? 0x10000000u : 0x0E000000u);
        l->Abandon(last); assert(!l->Matches(pin) && !l->TranscriptCurrent(last) && l->used == 7710);
        header = 0x2000 + ((n % 30) + 1) * 0x100; last = Load(*l, header, 0x10000000, 7682); assert(l->TranscriptCurrent(last) && !l->failed);
    }
    // Somebody forgets to: failed catalogs make room by themselves before the table is full for good, the good ones stay whole.
    l->CatalogFail(last, "test");
    for (unsigned n = 0; n < 12; ++n) { const auto t = Load(*l, 0x9000 + n * 0x100, 0x40000000u + n * 0x01000000u, 7682); assert(!l->failed); l->CatalogFail(t, "test"); }
    assert(l->purges && !l->failed && l->TranscriptCurrent(shared));
    printf("200 partners and %u purges later: %u rows in use, a miss %.1f ns\n", l->purges, l->used, Ns(*l, strangers));

    // Safety as before: a retained allocation that is given back ends its catalog's proof; a pool reset ends all of them and empties the rows.
    const auto pin = *l->Find(0x0D000000); Free(*l, 0x0D000000);
    assert(!l->Matches(pin) && !l->TranscriptCurrent(shared) && l->FindCatalog(shared)->failed && !l->ResetRetired(pin));
    assert(l->End(l->Begin(kPool, Operation::Reset))); assert(l->used == 0 && l->ResetRetired(pin) && !l->Find(0x0D000040));
    for (unsigned h = 0; h < MaxAllocations; ++h) assert(!l->heads[h]);
    // Really full, with nothing to give away: it says so once and for all, as before.
    Load(*l, 0x1000, 0x0D000000, MaxAllocations + 5); assert(l->failed);
    puts("catalog ledger ok"); return 0;
}
