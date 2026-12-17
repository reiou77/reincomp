#pragma once
#include <windows.h>

namespace native_gc {
// Only protect the transition into the stopped state. The collector itself
// allocates memory, and other workers still need the heap to reach a poll.
inline const char *suspendExternal(HANDLE thread, CONTEXT &context, bool &suspended) {
    context = {};
    context.ContextFlags = CONTEXT_FULL | CONTEXT_FLOATING_POINT;
    HANDLE heap = GetProcessHeap();
    if (!HeapLock(heap)) return "cannot lock the process heap for suspension";
    suspended = SuspendThread(thread) != DWORD(-1);
    // SuspendThread is asynchronous. Confirm the stop before releasing locks.
    const bool captured = suspended && GetThreadContext(thread, &context);
    if (!HeapUnlock(heap)) return "cannot unlock the process heap after suspension";
    if (!suspended) return "cannot suspend external native thread";
    return captured ? nullptr : "cannot read stopped native thread";
}
}
