#pragma once
// il2cpp_gc_wbarrier_set_field as the Linux player exports it. The pinned
// Android export is STR X2,[X1]; RET, and Unity calls it for nearly every
// managed reference it writes: each internal call with a managed argument, each
// list element, each script invocation. About 27,000 calls a frame in the
// field. Through the generic IL2CPP entry (the api.S stub, linux_il2cpp_invoke,
// Assembly::call and the thread lookup) they took several milliseconds a frame.
// A thread the collector already knows stores directly, inside the same
// invocation depth the translated call would hold; any other thread takes the
// translated path once, which registers it.
#include "../native_player/guest-scope.h"

namespace write_barrier {
// The calling thread's invocation depth, set when it is registered with the
// collector (null before).
inline thread_local std::atomic<unsigned> *depth = nullptr;

template <class Store, class Translated>
inline void set(void *object, void **slot, void *value, Store &&store, Translated &&translated) {
    if (auto *d = depth) {
        native_gc::GuestScope scope(*d);
        store(slot, value);
        return;
    }
    translated(object, slot, value);
}
}
