// A host reference store must invalidate guest exclusives just like STR Xn.
#include "../../runtime/runtime.h"
#include <cassert>

namespace {
alignas(4096) uint64_t words[1024]{};
constexpr addr_t test = 0x1000, callback = 0x2000;
recomp::Runtime runtime;

Memory *exercise(State &state, addr_t, Memory *memory) {
    const auto address = reinterpret_cast<addr_t>(&words[1]);
    constexpr uint64_t sentinel = 0x5555555555555555;
    words[0] = words[2] = sentinel;
    auto **field = reinterpret_cast<void **>(&words[1]);
    auto *value = &words[3];
    recomp::WriteGuestReference(field, value);
    assert(words[1] == reinterpret_cast<uintptr_t>(value));
    assert(words[0] == sentinel && words[2] == sentinel);

    // Storing the same bits still breaks a reservation. A store to another
    // granule on the same page leaves it intact.
    __remill_aarch64_load_exclusive(state, address, 8, 0);
    recomp::WriteGuestReference(field, value);
    assert(__remill_aarch64_store_exclusive(state, address, 0, 8, 0) == 1);
    __remill_aarch64_load_exclusive(state, address, 8, 0);
    recomp::WriteGuestReference(reinterpret_cast<void **>(&words[16]), value);
    assert(__remill_aarch64_store_exclusive(state, address, 0, 8, 0) == 0);
    assert(words[1] == 0);

    // Only the second page of this unaligned guest store is reserved.
    const auto second = reinterpret_cast<addr_t>(&words[512]);
    __remill_aarch64_load_exclusive(state, second, 8, 0);
    recomp::WriteGuestReference(reinterpret_cast<void **>(second - 4), nullptr);
    assert(__remill_aarch64_store_exclusive(state, second, 1, 8, 0) == 1);

    // An import may itself reserve memory. It must neither inherit the
    // caller's reservation nor leak its own back to the translated caller.
    __remill_aarch64_load_exclusive(state, address, 8, 0);
    runtime.Dispatch(state, callback, memory);
    assert(__remill_aarch64_store_exclusive(state, address, 1, 8, 0) == 1);
    state.gpr.pc.qword = state.gpr.x30.qword;
    return memory;
}
}

int main() {
    const recomp::Trace entry{test, exercise};
    runtime.AddTraces(&entry, 1);
    runtime.AddImport(callback, [](State &state) {
        const auto address = reinterpret_cast<addr_t>(&words[1]);
        assert(__remill_aarch64_store_exclusive(state, address, 1, 8, 0) == 1);
        __remill_aarch64_load_exclusive(state, address, 8, 0);
    });
    State state{};
    runtime.Run(state, test);
}
