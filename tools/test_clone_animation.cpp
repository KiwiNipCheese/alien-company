// Regression: the failed live animation experiment must remain inert.
#include "game/clone_animation.cpp"
#include <cassert>
#include <cstdio>
namespace { int logs = 0; }
namespace aimp {
void LogWrite(const char*, const char*, ...) { ++logs; }
// No HookFunction/native-call mocks: accidentally reinstating a hook must fail
// linking. Invalid sentinel addresses also catch accidental body dereferences.
}
int main() {
    aimp::CloneAnimationInstall();
    assert(logs == 1);
    for (int i = 0; i < 100; ++i) {
        aimp::CloneAnimationBegin(1, 1, 10, 2);
        aimp::CloneAnimationPoll();
        aimp::CloneAnimationEnd();
        aimp::CloneAnimationInvalidate();
        aimp::CloneAnimationBegin(0, 0, 0, 0);
    }
    assert(logs == 1);
    puts("clone animation quarantine: no hooks, memory access, or native selection PASS");
}
