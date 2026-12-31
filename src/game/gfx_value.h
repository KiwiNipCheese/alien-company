#pragma once
#include <cstdint>
#include <cstring>

// The UI library's own values (Scaleform GFx 4), as game/tracker_partner.cpp found them: interface, type, value. Interface: +08 release, +10 get, +14 set, +18 invoke.
// No destructors: a fault inside the library ends in the caller's __except.
namespace aimp::gfx {
struct alignas(8) Value { uintptr_t api = 0; uint32_t type = 0; union { double number; uint32_t word; const char* text; const char* const* managed; } v{0}; uint32_t aux[2]{}; };
static_assert(sizeof(Value) == 0x18);
constexpr uint32_t kManaged = 0x40, kKind = 0x8F, kBool = 2, kInt = 3, kUInt = 4, kNumber = 5, kString = 6, kDisplay = 10;
template <class F> F Slot(const Value& o, uint32_t at) { return *reinterpret_cast<F*>(*reinterpret_cast<uintptr_t*>(o.api) + at); }
inline bool Object(const Value& o) { return o.api && (o.type & kManaged) && (o.type & kKind) != kString; }
inline bool Display(const Value& o) { return (o.type & kKind) == kDisplay; }
inline void Drop(Value& o) { if (o.api && (o.type & kManaged)) Slot<void(__thiscall*)(uintptr_t, Value*, uint32_t)>(o, 8)(o.api, &o, o.v.word); o = Value{}; }
inline bool Get(const Value& o, const char* name, Value& out) {
    Drop(out); return Object(o) && Slot<bool(__thiscall*)(uintptr_t, uint32_t, const char*, Value*, bool)>(o, 0x10)(o.api, o.v.word, name, &out, Display(o)); }
inline bool Set(const Value& o, const char* name, const Value& x) {
    return Object(o) && Slot<bool(__thiscall*)(uintptr_t, uint32_t, const char*, const Value*, bool)>(o, 0x14)(o.api, o.v.word, name, &x, Display(o)); }
inline bool Call(const Value& o, const char* name, const Value* args, uint32_t n, Value& out) {
    Drop(out); return Object(o) && Slot<bool(__thiscall*)(uintptr_t, uint32_t, Value*, const char*, const Value*, uint32_t, bool)>(o, 0x18)(o.api, o.v.word, &out, name, args, n, Display(o)); }
inline Value Number(double x) { Value v; v.type = kNumber; v.v.number = x; return v; }
inline Value Flag(bool x) { Value v; v.type = kBool; v.v.word = x; return v; }
inline Value Text(const char* x) { Value v; v.type = kString; v.v.text = x; return v; }
inline const char* String(const Value& x) { return (x.type & kKind) != kString ? nullptr : x.type & kManaged ? *x.v.managed : x.v.text; }
inline bool Numeric(const Value& x, double& out) {
    switch (x.type & kKind) {
    case kInt: out = int32_t(x.v.word); return true;
    case kUInt: out = x.v.word; return true;
    case kNumber: out = x.v.number; return true;
    default: return false;
    }
}
}  // namespace aimp::gfx
