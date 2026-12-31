#include "game/character_spawn_trace.h"
#include "game/clone_runtime.h"
#include "game/full_player_copy.h"
#include "game/alien_lifecycle_native.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <intrin.h>

namespace aimp {
namespace {
// Verified x86 ABI: ECX=manager, two stack pointers, EAX=body, ret 8.
using CreateBody = uintptr_t (__thiscall*)(void*, void*, void*);
CreateBody original = nullptr;
struct Record {
    uintptr_t manager, owner, descriptor, body, caller;
    DWORD thread;
    uint32_t request[41]; // Known prefix. Trailing strings read separately.
    char resourceName[51]; // Creation looks up the string at descriptor+0xA4.
    uintptr_t callers[12];
    USHORT callerCount;
    bool resourceNameValid;
    uint32_t ownerData[20];
    uint32_t bodyVtable;
    bool requestValid, ownerValid, bodyValid;
    // The record's entity (record+0x16C -> wrapper -> +0xC inner) and the
    // body's entity link (body+0x3F0+0x3D8). Shows what each body binds to.
    uint32_t entityWrapper, entityInner, entityVTable, entityPair0, entityPair1;
    uint32_t entityFlags, entityProxy, entityHandle, entityRequestId;
    uint32_t bodyLink, bodyLinkVTable;
    bool entityValid;
    uint32_t innerWords[16];     // the whole 0x40-byte CATHODE::TemporaryEntity
    uint32_t refWords[64];       // 0x100 bytes of the composite object at inner+0x24
    uint32_t refInner;
    uint32_t pendWords[16];      // 0x40 bytes at whatever inner+0x18 points to
    bool innerValid, refValid, pendValid;
};
Record records[32] = {};
volatile LONG count = 0, lock = 0;
int reported = 0;
bool enabled = false;

bool Copy(const void* from, void* to, size_t bytes) {
    __try { memcpy(to, from, bytes); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool CopyString(const char* from, char* to, size_t capacity) {
    __try {
        for (size_t i=0; i+1<capacity; ++i) {
            to[i] = from[i];
            if (!to[i]) return true;
        }
        to[capacity-1] = 0;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { to[0]=0; return false; }
}

// AI.exe omits frame pointers, so CaptureStackBackTrace stops inside our
// detour. These are filtered raw-stack candidates, NOT an unwound call stack.
USHORT CaptureCandidates(const uintptr_t* stack, uintptr_t* output, USHORT capacity) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const auto tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    const uintptr_t limit = reinterpret_cast<uintptr_t>(tib->StackBase);
    USHORT found = 0;
    __try {
        for (unsigned i = 0; i < 256 && found < capacity; ++i) {
            const uintptr_t slot = reinterpret_cast<uintptr_t>(stack + i);
            if (slot >= limit || limit - slot < sizeof(uintptr_t)) break;
            const uintptr_t value = stack[i];
            // Exact verified build's executable .text section only.
            if (value < base + 0x1006 || value >= base + 0xD9F000) continue;
            const auto p = reinterpret_cast<const unsigned char*>(value);
            const bool call = p[-5] == 0xE8 ||
                (p[-6] == 0xFF && p[-5] == 0x15) ||
                (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0) ||
                (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50) ||
                (p[-6] == 0xFF && (p[-5] & 0xF8) == 0x90);
            if (!call) continue;
            bool duplicate = false;
            for (USHORT j = 0; j < found; ++j) duplicate |= output[j] == value;
            if (!duplicate) output[found++] = value;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { /* Keep candidates already read. */ }
    return found;
}

uintptr_t __fastcall Trace(void* manager, void*, void* owner, void* descriptor) {
    Record r = {};
    const bool capture = InterlockedCompareExchange(&count, 0, 0) < 32;
    if (capture) {
        r.manager = reinterpret_cast<uintptr_t>(manager);
        r.owner = reinterpret_cast<uintptr_t>(owner);
        r.descriptor = reinterpret_cast<uintptr_t>(descriptor);
        r.caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
        r.thread = GetCurrentThreadId();
        r.requestValid = Copy(descriptor, r.request, sizeof(r.request));
        r.ownerValid = Copy(owner, r.ownerData, sizeof(r.ownerData));
        r.resourceNameValid = CopyString(static_cast<const char*>(descriptor)+0xA4,
            r.resourceName, sizeof(r.resourceName));
        r.callerCount = CaptureCandidates(
            static_cast<const uintptr_t*>(_AddressOfReturnAddress()), r.callers, 12);
    }
    // Call exactly once with unchanged arguments, on the original game thread.
    FullPlayerCopyFactoryEnter(descriptor);
    const uintptr_t body = original(manager, owner, descriptor);
    AlienLifecycleNativeFactoryReturned(reinterpret_cast<uintptr_t>(manager),
        reinterpret_cast<uintptr_t>(owner),reinterpret_cast<uintptr_t>(descriptor),body);
    FullPlayerCopyFactoryExit(body);
    if (capture && r.requestValid) CloneRuntimeCreated(r.request[0], body);
    if (capture) {
        r.body = body;
        r.bodyValid = body && Copy(reinterpret_cast<void*>(body), &r.bodyVtable, 4);
        const uintptr_t o = reinterpret_cast<uintptr_t>(owner);
        r.entityValid = Copy(reinterpret_cast<void*>(o + 0x16C), &r.entityWrapper, 4) && r.entityWrapper &&
            Copy(reinterpret_cast<void*>(r.entityWrapper + 0xC), &r.entityInner, 4) && r.entityInner &&
            Copy(reinterpret_cast<void*>(r.entityInner), &r.entityVTable, 4) &&
            Copy(reinterpret_cast<void*>(r.entityInner + 0x0C), &r.entityPair0, 4) &&
            Copy(reinterpret_cast<void*>(r.entityInner + 0x10), &r.entityPair1, 4) &&
            Copy(reinterpret_cast<void*>(r.entityInner + 0x2C), &r.entityFlags, 4) &&
            Copy(reinterpret_cast<void*>(r.entityInner + 0x98), &r.entityProxy, 4) &&
            Copy(reinterpret_cast<void*>(r.entityInner + 0x9C), &r.entityHandle, 4) &&
            Copy(reinterpret_cast<void*>(r.entityInner + 0xD4), &r.entityRequestId, 4);
        if (r.bodyValid && Copy(reinterpret_cast<void*>(body + 0x3F0 + 0x3D8), &r.bodyLink, 4) && r.bodyLink)
            Copy(reinterpret_cast<void*>(r.bodyLink), &r.bodyLinkVTable, 4);
        r.innerValid = r.entityInner && Copy(reinterpret_cast<void*>(r.entityInner), r.innerWords, sizeof(r.innerWords));
        if (r.innerValid && r.innerWords[9]) {   // inner+0x24: reference wrapper
            r.refValid = Copy(reinterpret_cast<void*>(r.innerWords[9] + 0xC), &r.refInner, 4) && r.refInner &&
                Copy(reinterpret_cast<void*>(r.refInner), r.refWords, sizeof(r.refWords));
        }
        if (r.innerValid && r.innerWords[6])     // inner+0x18: only the clone has one
            r.pendValid = Copy(reinterpret_cast<void*>(r.innerWords[6]), r.pendWords, sizeof(r.pendWords));
        if (InterlockedCompareExchange(&lock, 1, 0) == 0) {
            const LONG index = count;
            if (index < 32) {
                records[index] = r;
                InterlockedExchange(&count, index + 1);
            }
            InterlockedExchange(&lock, 0);
        }
    }
    return body;
}
}

void CharacterSpawnTraceEnable() {
    if (enabled) { AIMP_INFO("spawn trace: already enabled; reload a level to capture creation"); return; }
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    // Relocated operands are constructed from the loaded image base. Verify
    // entry, constructor call and stack cleanup before installing the hook.
    const uint8_t call[] = {0xE8,0xF1,0xE6,0xFF,0xFF};
    const uint8_t cleanup[] = {0xC2,0x08,0x00};
    uint8_t entry[7] = {0x6A,0xFF,0x68};
    const uint32_t seh = static_cast<uint32_t>(base + 0xD2FC73);
    memcpy(entry + 3, &seh, 4);
    uint8_t actual[7] = {};
    if (!Copy(reinterpret_cast<void*>(base+0x3D0470), actual, 7) || memcmp(actual,entry,7) ||
        !Copy(reinterpret_cast<void*>(base+0x3D052A), actual, 5) || memcmp(actual,call,5) ||
        !Copy(reinterpret_cast<void*>(base+0x3D0852), actual, 3) || memcmp(actual,cleanup,3)) {
        AIMP_WARN("spawn trace: executable signature mismatch; hook not installed"); return;
    }
    enabled = HookFunction(reinterpret_cast<void*>(base+0x3D0470),
        reinterpret_cast<void*>(&Trace), reinterpret_cast<void**>(&original));
    if (enabled) AIMP_INFO("spawn trace: capturing next 32 engine creations; reload a level. This does not spawn an extra NPC.");
}

void CharacterSpawnTraceRearm() {
    InterlockedExchange(&count, 0);
    reported = 0;
    AIMP_INFO("spawn trace: re-armed; the next engine creation is recorded as #1");
}

uintptr_t CharacterSpawnTraceBodyForId(uint32_t id) {
    const LONG n = InterlockedCompareExchange(&count, 0, 0);
    for (LONG i = 0; i < n && i < 32; ++i)
        if (records[i].requestValid && records[i].request[0] == id && records[i].bodyValid)
            return records[i].body;
    return 0;
}

void CharacterSpawnTracePoll() {
    FullPlayerCopyPoll();
    const LONG ready = InterlockedCompareExchange(&count, 0, 0);
    // Avoid dumping a whole level's verbose records in one Present.
    const LONG end = (ready - reported > 2) ? reported + 2 : ready;
    while (reported < end) {
        const Record& r = records[reported++];
        AIMP_INFO("spawn trace #%d: manager=%08X owner=%08X descriptor=%08X body=%08X vtable=%08X thread=%lu caller=%08X valid=%d/%d/%d",
            reported, r.manager, r.owner, r.descriptor, r.body, r.bodyVtable,
            r.thread, r.caller, r.requestValid, r.ownerValid, r.bodyValid);
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        AIMP_INFO("  resource string +0A4: %s (readable=%d)",
            r.resourceNameValid ? r.resourceName : "<unreadable>", r.resourceNameValid);
        if (r.requestValid) {
            float xyz[3] = {}; memcpy(xyz, &r.request[0x50/4], sizeof(xyz));
            AIMP_INFO("  request id=%u script=%08X/%08X position=(%.3f,%.3f,%.3f)",
                r.request[0],r.request[10],r.request[11],xyz[0],xyz[1],xyz[2]);
        }
        if (r.entityValid)
            AIMP_INFO("  entity: wrapper=%08X inner=%08X vtable=AI.exe+%08X pair=%08X/%08X flags=%08X proxy=%08X handle=%08X reqid=%u",
                r.entityWrapper, r.entityInner,
                r.entityVTable >= base ? r.entityVTable - base : r.entityVTable,
                r.entityPair0, r.entityPair1, r.entityFlags, r.entityProxy, r.entityHandle, r.entityRequestId);
        else
            AIMP_INFO("  entity: unreadable (wrapper=%08X inner=%08X)", r.entityWrapper, r.entityInner);
        AIMP_INFO("  body link +7C8: %08X (vtable AI.exe+%08X)", r.bodyLink,
            r.bodyLinkVTable >= base ? r.bodyLinkVTable - base : r.bodyLinkVTable);
        if (r.innerValid) {
            AIMP_INFO("  handle +00: %08X %08X %08X %08X %08X %08X %08X %08X", r.innerWords[0], r.innerWords[1], r.innerWords[2], r.innerWords[3],
                r.innerWords[4], r.innerWords[5], r.innerWords[6], r.innerWords[7]);
            AIMP_INFO("  handle +20: %08X %08X %08X %08X %08X %08X %08X %08X", r.innerWords[8], r.innerWords[9], r.innerWords[10], r.innerWords[11],
                r.innerWords[12], r.innerWords[13], r.innerWords[14], r.innerWords[15]);
            if (r.refValid) {
                AIMP_INFO("  handle+24 -> composite %08X (vtable AI.exe+%08X):", r.refInner,
                    r.refWords[0] >= base ? r.refWords[0] - base : r.refWords[0]);
                for (int i = 0; i < 64; i += 8)
                    AIMP_INFO("    +%02X: %08X %08X %08X %08X %08X %08X %08X %08X", i * 4,
                        r.refWords[i], r.refWords[i+1], r.refWords[i+2], r.refWords[i+3],
                        r.refWords[i+4], r.refWords[i+5], r.refWords[i+6], r.refWords[i+7]);
            }
            if (r.pendValid) {
                AIMP_INFO("  handle+18 -> %08X:", r.innerWords[6]);
                for (int i = 0; i < 16; i += 8)
                    AIMP_INFO("    +%02X: %08X %08X %08X %08X %08X %08X %08X %08X", i * 4,
                        r.pendWords[i], r.pendWords[i+1], r.pendWords[i+2], r.pendWords[i+3],
                        r.pendWords[i+4], r.pendWords[i+5], r.pendWords[i+6], r.pendWords[i+7]);
            }
        }
        for (USHORT i=0; i<r.callerCount; ++i) {
            if (r.callers[i]>=base && r.callers[i]-base<0x1F81000)
                AIMP_INFO("  stack candidate[%u] AI.exe+%08X (not verified unwind)",i,r.callers[i]-base);
        }
        for (int i=0; r.requestValid && i<41; i+=4) {
            char line[128] = {}; int used=0;
            for (int j=i; j<i+4 && j<41; ++j)
                used += _snprintf_s(line+used,sizeof(line)-used,_TRUNCATE,"%08X ",r.request[j]);
            AIMP_INFO("  descriptor +%03X: %s",i*4,line);
        }
        for (int i=0; r.ownerValid && i<20; i+=4)
            AIMP_INFO("  owner +%03X: %08X %08X %08X %08X",i*4,
                r.ownerData[i],r.ownerData[i+1],r.ownerData[i+2],r.ownerData[i+3]);
    }
}
}
