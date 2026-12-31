#include "game/copy_item_look.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include "game/full_player_held.h"
#include "game/full_player_traversal.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace aimp { namespace {
namespace il = item_look;
constexpr uint32_t kManager = 0x134EF40, kSection = 0x134EF48;
constexpr uint32_t kMaterials = 0x1359B88, kMaterialCount = 0x1359B8C;                  // the level's materials, kMaterialBytes each
constexpr uint32_t kFixedConstants = 0x1359B54, kBuckets = 0x1359B94;                     // by material index (+B8): three words, one byte
constexpr uint32_t kRequirements = 0x1427A74, kShaderCount = 0x1427A78, kRecords = 0x15D27B8;   // by shader index
constexpr uint32_t kTemporaryVt = 0xFC8024, kCompositeVt = 0xFE1D2C, kModelVt = 0xEA5928, kResourceVt = 0xDC7748;
constexpr unsigned kMaterialBytes = 0xC8, kRecordBytes = 0x68, kDefinitionBytes = 0x60, kElements = 64, kMaxShaders = 4000, kMaxMaterials = 30000;
constexpr unsigned kRoots = 20, kDeep = 12, kEntities = 1500;
constexpr DWORD kWalkMs = 100;
struct Material { uint32_t original = 0; uint16_t index = 0; il::Choice choice; uint32_t record = 0, variants[2]{}; alignas(16) uint8_t bytes[kMaterialBytes]{}; uint8_t ownRecord[kRecordBytes]{}, definition[kDefinitionBytes]{}; };
struct Row { uint32_t instance = 0, original = 0; unsigned count = 0; std::vector<uint32_t> words; std::vector<Material*> materials; };
// Nothing of these is freed while the process runs: a frame that is being drawn may still read a row or a material that was just given back.
std::vector<std::unique_ptr<Row>> rows, retired; std::unordered_map<uint32_t, std::unique_ptr<Material>> materials; std::vector<std::unique_ptr<Material>> oldMaterials;
std::vector<il::Shader> shaders; uint32_t world[4]{};
std::vector<uint8_t> buckets; std::vector<uint16_t> freeIndex[256]; unsigned nextFree[256]{};     // of the level's materials; the indices without fixed constants, by bucket
uintptr_t base = 0; bool tried = false, ready = false; std::atomic<bool> twinOff{false};
uint32_t lastRoots[kRoots]{}; unsigned lastCount = 0; DWORD walkedAt = 0;
struct Counts { unsigned walks = 0, given = 0, back = 0, left = 0, parts = 0, twins = 0, records = 0; float walkUs = 0, peakUs = 0; const char* reason = "not_seen"; } counts;
SRWLOCK lock = SRWLOCK_INIT;      // rows and counts against the status thread

bool Copy(uintptr_t at, void* out, size_t n) {
    if (at < 0x10000) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Write(uintptr_t at, uint32_t value) {
    __try { *reinterpret_cast<volatile uint32_t*>(at) = value; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
uint16_t Half(const uint8_t* at) { uint16_t v; std::memcpy(&v, at, 2); return v; }
uint32_t Dword(const uint8_t* at) { uint32_t v; std::memcpy(&v, at, 4); return v; }
bool Same(uint32_t rva, const uint8_t* want, size_t n) { uint8_t got[24]{}; return n <= sizeof(got) && Copy(base + rva, got, n) && !std::memcmp(got, want, n); }
bool Install(uintptr_t image) {
    if (tried) return ready && image == base;
    tried = true; base = image;
    // What says where everything lies: 5B22E0 reads an instance's row (+3C, +38) and a material's index (+B6), 5A9CB0 binds a material
    // (+8, +10, +18), DC7748's "instance" 336740 is what 22EA10 asks a model entity's resource (+2C) for.
    const uint8_t elements[] = {0x83, 0xEC, 0x0C, 0x8A, 0x41, 0x3C, 0x53, 0x32, 0xDB, 0x56}, row[] = {0x8B, 0x71, 0x38, 0x8B, 0x15},
        index[] = {0x0F, 0xBF, 0x80, 0xB6, 0x00, 0x00, 0x00, 0x03, 0xC0}, bind[] = {0x8B, 0x46, 0x18}, bindFirst[] = {0x8B, 0x4E, 0x08}, model[] = {0x8B, 0x4D, 0x2C, 0x8D, 0x45, 0x2C};
    ready = Same(0x5B22E0, elements, sizeof(elements)) && Same(0x5B22F2, row, sizeof(row)) && Word(base + 0x5B22F7) == base + kRequirements && Same(0x5B2322, index, sizeof(index)) &&
        Same(0x5A9D03, bind, sizeof(bind)) && Same(0x5A9CDA, bindFirst, sizeof(bindFirst)) && Same(0x22EA2D, model, sizeof(model)) && Word(base + kResourceVt + 0x8C) == base + 0x336740;
    counts.reason = ready ? "ready" : "signatures";
    AIMP_INFO("copy item look: installed=%d (rows 5B22E0, bind 5A9CB0); remote_item_look=%d", int(ready), int(Config::Get().remoteItemLook));
    return ready;
}
void GiveBack(Row& r) {
    if (Word(r.instance + 0x38) == uint32_t(uintptr_t(r.words.data())) && Write(r.instance + 0x38, r.original)) ++counts.back;
}
void AllBack() {
    for (auto& r : rows) { GiveBack(*r); retired.push_back(std::move(r)); }
    rows.clear(); lastCount = 0; walkedAt = 0;
}
// The level's shaders and who uses them. Once per level: about 2600 shaders, 11000 materials.
bool Level() {
    const uint32_t now[4] = {Word(base + kMaterials), Word(base + kRequirements), Word(base + kRecords), CharacterSpawnGeneration()};
    if (!std::memcmp(now, world, sizeof(now))) return !shaders.empty();
    AllBack(); for (auto& m : materials) oldMaterials.push_back(std::move(m.second));
    materials.clear(); shaders.clear(); counts.left = counts.twins = counts.records = 0; std::memcpy(world, now, sizeof(now));
    const auto count = Word(base + kShaderCount), used = Word(base + kMaterialCount);
    if (!now[0] || !now[1] || !now[2] || !count || count > kMaxShaders || !used || used > kMaxMaterials) { counts.reason = "no_level"; return false; }
    shaders.resize(count);
    for (unsigned i = 0; i < count; ++i) {
        uint8_t d[kDefinitionBytes]; const auto record = Word(now[2] + 4 * i), definition = record ? Word(record + 0x1C) : 0u; auto& s = shaders[i];
        if (!definition || !Copy(definition, d, sizeof(d)) || !Copy(now[1] + 16 * i, &s.requirements, 8)) continue;
        std::memcpy(&s.features, d, 8); s.depth = Half(d + 0x1A); s.kind = Half(d + 0x1E); s.vertex = Half(d + 0x2C); s.pixel = Half(d + 0x2E);
    }
    for (unsigned i = 0; i < used; ++i) { const auto at = now[0] + kMaterialBytes * i; uint16_t index = 0;
        if (Copy(at + 0xB6, &index, 2) && index < count && !shaders[index].material && Word(at + 8) == Word(now[2] + 4 * index)) shaders[index].material = at; }
    buckets.assign(used, 0); for (auto& f : freeIndex) f.clear(); std::memset(nextFree, 0, sizeof(nextFree));
    std::vector<uint16_t> fixed(3 * used); const auto at = Word(base + kBuckets), words = Word(base + kFixedConstants);
    if (!at || !words || !Copy(at, buckets.data(), used) || !Copy(words, fixed.data(), 6 * used)) { shaders.clear(); counts.reason = "no_buckets"; return false; }
    for (unsigned i = 0; i < used; ++i) if (!fixed[3 * i] && !fixed[3 * i + 1] && !fixed[3 * i + 2]) freeIndex[buckets[i]].push_back(uint16_t(i));
    counts.reason = "ready"; return true;
}
// The material as it is now, with the other shader named in it.
void Fill(Material& m) {
    uint8_t now[kMaterialBytes]; if (!Copy(m.original, now, sizeof(now))) return;
    const auto put = [&](unsigned at, uint32_t v) { std::memcpy(now + at, &v, 4); };
    put(0, Dword(now)); put(4, Dword(now + 4) & ~uint32_t(il::kNoClip >> 32)); put(8, m.record); put(0x10, m.variants[0]); put(0x18, m.variants[1]);
    const auto index = uint16_t(m.choice.route); std::memcpy(now + 0xB6, &index, 2); std::memcpy(now + 0xB8, &m.index, 2);
    if (std::memcmp(now, m.bytes, sizeof(now))) std::memcpy(m.bytes, now, sizeof(now));
}
Material* MaterialFor(uint32_t original) {
    uint16_t index = 0; if (!original || !Copy(original + 0xB6, &index, 2) || index >= shaders.size() || !il::NoClip(shaders[index])) return nullptr;
    if (const auto known = materials.find(original); known != materials.end()) return known->second.get();
    auto& slot = materials[original];
    const auto choice = il::Choose(shaders.data(), unsigned(shaders.size()), index);
    const auto own = Word(world[2] + 4 * index);
    if (!choice.Found() || !own || Word(original + 8) != own) { ++counts.left; AIMP_INFO("copy item look: shader %u stays (features %016llX): no loaded one for a thing of the world", index, static_cast<unsigned long long>(shaders[index].features)); return nullptr; }
    auto m = std::make_unique<Material>(); m->original = original; m->choice = choice;
    const auto route = shaders[choice.route].material; m->variants[0] = Word(route + 0x10); m->variants[1] = Word(route + 0x18);
    const auto place = (route - world[0]) / kMaterialBytes; if (place >= buckets.size()) { ++counts.left; return nullptr; }
    auto& open = freeIndex[buckets[place]];
    if (open.empty()) { ++counts.left; AIMP_INFO("copy item look: shader %u stays: no free material index in bucket %u", index, unsigned(buckets[place])); return nullptr; }
    m->index = open[nextFree[buckets[place]]++ % open.size()];
    if (choice.twin >= 0) { m->record = Word(world[2] + 4 * choice.twin); ++counts.twins; }
    else {
        if (!Copy(own, m->ownRecord, kRecordBytes) || !Copy(Dword(m->ownRecord + 0x1C), m->definition, kDefinitionBytes)) { ++counts.left; return nullptr; }
        const uint64_t features = shaders[index].features & ~il::kNoClip, requirements = shaders[index].requirements & ~il::kNoClipPasses;
        std::memcpy(m->definition, &features, 8); std::memcpy(m->definition + 8, &requirements, 8); std::memcpy(m->definition + 0x1A, &choice.depth, 2); std::memcpy(m->definition + 0x2C, &choice.vertex, 2);
        const auto definition = uint32_t(uintptr_t(m->definition)); std::memcpy(m->ownRecord + 0x1C, &definition, 4);
        m->record = uint32_t(uintptr_t(m->ownRecord)); ++counts.records;
    }
    if (!m->record) { ++counts.left; return nullptr; }
    Fill(*m); slot = std::move(m); return slot.get();
}
struct Walk { std::vector<uint32_t> instances; unsigned entities = 0; };
void Visit(Walk& w, uint32_t entity, unsigned deep) {
    if (!entity || deep > kDeep || ++w.entities > kEntities) return;
    const auto type = Word(entity) - uint32_t(base);
    if (type == kModelVt) {
        const auto handle = Word(entity + 0x2C), resource = handle ? Word(handle + 0xC) : 0u;
        if (resource && Word(resource) == base + kResourceVt) if (const auto instance = Word(resource + 4)) w.instances.push_back(instance);
    } else if (type == kTemporaryVt) { const auto handle = Word(entity + 0x24); if (handle) Visit(w, Word(handle + 0xC), deep + 1); }
    else if (type == kCompositeVt) {
        const auto children = Word(entity + 0x2C), count = children ? Word(children + 8) : 0u, items = children ? Word(children + 0xC) : 0u;
        if (count > kEntities || !items) return;
        for (unsigned i = 0; i < count; ++i) if (const auto handle = Word(items + 4 * i)) Visit(w, Word(handle + 0xC), deep + 1);
    }
}
void Give(uint32_t instance) {
    for (const auto& r : rows) if (r->instance == instance) {
        if (Word(instance + 0x38) == uint32_t(uintptr_t(r->words.data()))) return;      // still ours
        break;
    }
    uint8_t count = 0; const auto original = Word(instance + 0x38); if (!original || !Copy(instance + 0x3C, &count, 1) || !count || count > kElements) return;
    auto r = std::make_unique<Row>(); r->instance = instance; r->original = original; r->count = count; r->words.resize(4 * count);
    if (!Copy(original, r->words.data(), 16 * count)) return;
    for (unsigned i = 0; i < count; ++i) if (auto* m = MaterialFor(r->words[4 * i + 1])) { r->words[4 * i + 1] = uint32_t(uintptr_t(m->bytes)); r->materials.push_back(m); }
    if (r->materials.empty() || !Write(instance + 0x38, uint32_t(uintptr_t(r->words.data())))) return;
    ++counts.given;
    for (auto& old : rows) if (old->instance == instance) { retired.push_back(std::move(old)); old = std::move(r); return; }
    rows.push_back(std::move(r));
}
}
void CopyItemLookPhase(uintptr_t image, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !image || !Install(image) || Word(base + kManager) != reinterpret_cast<uintptr_t>(manager)) return;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection);
    struct Native { CRITICAL_SECTION* s; explicit Native(CRITICAL_SECTION* c) : s(c) { EnterCriticalSection(s); } ~Native() { LeaveCriticalSection(s); } } native(section);
    struct Guard { Guard() { AcquireSRWLockExclusive(&lock); } ~Guard() { ReleaseSRWLockExclusive(&lock); } } guard;
    FullPlayerNativeContext copy;
    if (!Config::Get().remoteItemLook || twinOff || !FullPlayerCopyContext(copy, false)) { if (!rows.empty()) AllBack(); return; }
    uint32_t roots[kRoots]{}; unsigned count = FullPlayerEquipmentGraphs(roots, 7);
    count += FullPlayerHeldGraphs(roots + count, kRoots - 1 - count);
    if (const auto tool = FullPlayerTraversalPropInHand()) roots[count++] = uint32_t(tool);
    const auto now = GetTickCount();
    if (count == lastCount && !std::memcmp(roots, lastRoots, 4 * count) && now - walkedAt < kWalkMs) return;
    if (!count && rows.empty()) return;
    LARGE_INTEGER from, to, rate; QueryPerformanceCounter(&from);
    if (!Level()) return;
    std::memcpy(lastRoots, roots, sizeof(roots)); lastCount = count; walkedAt = now;
    Walk walk; for (unsigned i = 0; i < count; ++i) Visit(walk, roots[i], 0);
    for (size_t i = 0; i < rows.size();) {
        bool held = false; for (const auto instance : walk.instances) held |= instance == rows[i]->instance;
        if (held) { ++i; continue; }
        GiveBack(*rows[i]); retired.push_back(std::move(rows[i])); rows.erase(rows.begin() + i);
    }
    for (const auto instance : walk.instances) Give(instance);
    counts.parts = 0; for (const auto& r : rows) { counts.parts += unsigned(r->materials.size()); for (auto* m : r->materials) Fill(*m); }
    QueryPerformanceCounter(&to); QueryPerformanceFrequency(&rate);
    counts.walkUs = float(double(to.QuadPart - from.QuadPart) * 1e6 / double(rate.QuadPart)); if (counts.walkUs > counts.peakUs) counts.peakUs = counts.walkUs;
    if (++counts.walks == 1 || (counts.given && counts.walks % 6000 == 0))
        AIMP_INFO("copy item look: %u graphs, %u entities, %u instances with %u parts drawn as things of the world (%u by a loaded twin, %u by an own record, %u left), %.0f us",
            count, walk.entities, unsigned(rows.size()), counts.parts, counts.twins, counts.records, counts.left, counts.walkUs);
}
std::string CopyItemLookJson() {
    AcquireSRWLockShared(&lock); const auto c = counts; const auto held = unsigned(rows.size()); ReleaseSRWLockShared(&lock);
    char text[400];
    std::snprintf(text, sizeof(text), "{\"enabled\":%s,\"reason\":\"%s\",\"instances\":%u,\"parts\":%u,\"given\":%u,\"back\":%u,\"twins\":%u,\"records\":%u,\"left\":%u,\"walks\":%u,\"walkUs\":%.1f,\"peakUs\":%.1f}",
        Config::Get().remoteItemLook && !twinOff ? "true" : "false", c.reason, held, c.parts, c.given, c.back, c.twins, c.records, c.left, c.walks, c.walkUs, c.peakUs);
    return text;
}
void CopyItemLookTwin(bool on) { twinOff = !on; }
}
