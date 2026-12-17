// Exercise the native suspension boundary against a real worker and process heap.
#include "../gc-suspension.h"
#include "../../../host/filesystem.h"
#include <cassert>
#include <cstdio>

struct Worker {
    HANDLE inside = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    volatile LONG released = 0;
    std::recursive_mutex *fileTable = nullptr;
};

static DWORD WINAPI allocate(void *data) {
    auto &worker = *static_cast<Worker *>(data);
    HANDLE heap = GetProcessHeap();
    if (worker.fileTable) worker.fileTable->lock();
    else if (!HeapLock(heap)) return 1;
    SetEvent(worker.inside);
    Sleep(40);
    InterlockedExchange(&worker.released, 1);
    if (worker.fileTable) worker.fileTable->unlock();
    else if (!HeapUnlock(heap)) return 2;
    return WaitForSingleObject(worker.done, 5000) == WAIT_OBJECT_0 ? 0 : 3;
}

int main() {
    bunker::windows::FileSystem files;
    auto descriptors = files.DescriptorTable();
    for (int i = 0; i < 40; ++i) {
        Worker worker;
        if (i % 2) worker.fileTable = &descriptors->mutex;
        HANDLE thread = CreateThread(nullptr, 0, allocate, &worker, 0, nullptr);
        assert(thread && WaitForSingleObject(worker.inside, 5000) == WAIT_OBJECT_0);
        CONTEXT context{};
        bool paused = false;
        const char *error;
        {
            auto locks = files.LockForThreadSuspension();
            error = native_gc::suspendExternal(thread, context, paused);
        }
        // Always release the worker before invoking the CRT (even on failure).
        const LONG released = InterlockedCompareExchange(&worker.released, 0, 0);
        const DWORD previous = paused ? ResumeThread(thread) : 0;
        SetEvent(worker.done);
        assert(!error && paused && previous == 1 && context.Rsp && released == 1);
        assert(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
        DWORD code = 1;
        assert(GetExitCodeThread(thread, &code) && !code);
        CloseHandle(thread);
        CloseHandle(worker.inside);
        CloseHandle(worker.done);
    }
    std::puts("40 heap and descriptor contention cycles passed");
}
