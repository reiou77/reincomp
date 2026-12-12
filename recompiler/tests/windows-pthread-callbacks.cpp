// The native player repeatedly enters guest code on a registered thread.
#include "../../host/pthread_host.h"
#include <cassert>
#include <thread>

using namespace bunker::windows;
namespace {
constexpr addr_t outer = 0x1000, nested = 0x2000;
Pthreads *threads;

Memory *callback(State &s, addr_t pc, Memory *memory) {
    const auto sp = s.gpr.sp.qword;
    if (pc == outer) {
        AndroidThreadAttr attr{};
        assert(threads->GetAttr(threads->Self(), &attr) == 0);
        assert(sp == attr.stack_base + attr.stack_size);
        assert(s.gpr.x19.qword == 0 && s.sr.tpidr_el0.qword);
        s.gpr.x19.qword = 42;
        s.gpr.sp.qword -= 64;
        assert(threads->Run(nested, {sp, s.sr.tpidr_el0.qword}) == 43);
        assert(s.gpr.x19.qword == 42 && s.gpr.sp.qword == sp - 64);
        s.gpr.sp.qword = sp;
        s.gpr.x0.qword = sp;
    } else {
        assert(s.gpr.x0.qword == sp + 64 && s.gpr.x1.qword == s.sr.tpidr_el0.qword);
        assert(threads->ReleaseCurrent() != 0);
        s.gpr.x0.qword = ++s.gpr.x19.qword;
    }
    s.gpr.pc.qword = s.gpr.x30.qword;
    return memory;
}
}

int main() {
    recomp::Runtime runtime;
    const recomp::Trace entries[]{{outer, callback}, {nested, callback}};
    runtime.AddTraces(entries, 2);
    Pthreads host(runtime, [](addr_t pc) { return pc == outer || pc == nested; });
    threads = &host;
    auto first = host.Run(outer);
    assert(first && host.Run(outer) == first);
    // Populate the local cache, then let another thread destroy and reuse
    // this address. The replacement has different recursive-lock semantics.
    constexpr int busy = 16, invalid = 22, permission = 1;
    alignas(8) uint32_t mutex[10]{0x4000};
    assert(host.MutexLock(mutex) == 0 && host.MutexLock(mutex, true) == 0);
    assert(host.MutexDestroy(mutex) == busy);
    std::thread contender([&] {
        assert(host.MutexLock(mutex, true) == busy);
        assert(host.MutexUnlock(mutex) == permission);
        assert(host.ReleaseCurrent() == 0);
    });
    contender.join();
    assert(host.MutexUnlock(mutex) == 0 && host.MutexUnlock(mutex) == 0);
    std::thread replace([&] {
        assert(host.MutexDestroy(mutex) == 0);
        assert(host.MutexInit(mutex, nullptr) == 0);
    });
    replace.join();
    assert(host.MutexLock(mutex) == 0 && host.MutexLock(mutex, true) == busy);
    assert(host.MutexUnlock(mutex) == 0 && host.MutexDestroy(mutex) == 0);
    assert(host.MutexLock(mutex) == invalid);

    alignas(16) unsigned char stack[16384];
    host.AttachCurrentStack(stack, sizeof(stack));
    auto top = reinterpret_cast<addr_t>(stack + sizeof(stack));
    assert(host.Run(outer) == top);
    uint64_t worker = 0, workerTop = 0;
    assert(host.Create(&worker, nullptr, outer, 0) == 0);
    assert(host.Join(worker, &workerTop) == 0);
    assert(workerTop && workerTop != top && host.Run(outer) == top);
    assert(host.ReleaseCurrent() == 0);
    assert(host.Run(outer) != top);
    assert(host.ReleaseCurrent() == 0);
}
