#pragma once
#include <windows.h>
#include <new>

namespace aimp {
// A per-thread scope stack allocated on the thread's first use.
//
// A `thread_local T frames[N]` in this DLL is part of its static TLS template,
// which the loader allocates and copies for EVERY thread of the process when
// the thread starts (AI.exe statically imports the proxy): 88 threads in a
// connected host. Only the few game threads that run the hook
// need the stack. Declare `thread_local LazyScopeStack<T,N> name;` (constant-
// initialized: no TLS constructor, destructor or guard) and call Ensure() where
// a scope begins. size() is N once allocated and 0 before, so the callers'
// existing `depth>std::size(name)` checks treat an allocation failure exactly
// like overflow: the original native call runs without a scope.
//
// The block is released by a fiber-local-storage callback when its thread
// exits. FLS follows fibers, not threads: this is only valid on threads that
// never switch fibers (retail AI.exe imports no fiber API: no CreateFiber,
// ConvertThreadToFiber or SwitchToFiber; checked).
template<class T,unsigned N> struct LazyScopeStack {
    T* frames=nullptr;
    unsigned size() const {return frames?N:0u;}
    T& operator[](unsigned i) const {return frames[i];}
    T* begin() const {return frames;}
    T* end() const {return frames?frames+N:frames;}
    bool Ensure(){
        if(frames)return true;
        static const DWORD slot=FlsAlloc(&Release);
        void* block=HeapAlloc(GetProcessHeap(),0,sizeof(T)*N);if(!block)return false;
        T* typed=static_cast<T*>(block);
        for(unsigned i=0;i<N;++i)new(typed+i) T();
        if(slot!=FLS_OUT_OF_INDEXES)FlsSetValue(slot,typed);
        frames=typed;return true;
    }
private:
    static void WINAPI Release(void* block){
        if(!block)return;T* typed=static_cast<T*>(block);
        for(unsigned i=0;i<N;++i)typed[i].~T();
        HeapFree(GetProcessHeap(),0,block);
    }
};
}
