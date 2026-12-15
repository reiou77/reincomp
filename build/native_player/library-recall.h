#include "../../game/guest.h"
// Recollection closes the Library and rebuilds its history on return. The
// rebuilt Library entry has the right screen but lacks the tab and season
// parameter that an ordinary Back receives.
namespace library_recall {
using field_metadata::read;
static uint32_t savedTransition;

static addr_t topTransition() {
    const auto stack = threads->Run(GAME_PC(82aab838), {0}); // TransitionStack.get__transitionStack
    if (!stack) return 0;
    const auto entries = read<addr_t>(stack + 0x10);
    const auto count = read<int32_t>(stack + 0x18);
    if (!entries || count < 1 || static_cast<uint32_t>(count) > read<uintptr_t>(entries + 0x18)) return 0;
    return read<addr_t>(entries + 0x20 + (count - 1) * sizeof(addr_t));
}

static void release() {
    if (savedTransition) {
        threads->Run(modules->Symbol(handle, "il2cpp_gchandle_free"), {savedTransition});
        savedTransition = 0;
    }
}

extern "C" Memory *GAME_REAL(82aadaa0)(State &, addr_t, Memory *);
extern "C" Memory *GAME_WRAP(82aadaa0)(State &s, addr_t pc, Memory *memory) {
    // Calls from the event and main story readers' OnTapRecollectionButton.
    if (s.gpr.x30.qword == GAME_PC(828bc1f4) || s.gpr.x30.qword == GAME_PC(82dc268c)) {
        release();
        const auto entry = topTransition();
        if (entry && read<addr_t>(entry + 0x20))
            savedTransition = threads->Run(modules->Symbol(handle, "il2cpp_gchandle_new"), {entry, 0});
    }
    return GAME_REAL(82aadaa0)(s, pc, memory);
}

extern "C" Memory *GAME_REAL(82b7b294)(State &, addr_t, Memory *);
extern "C" Memory *GAME_WRAP(82b7b294)(State &s, addr_t pc, Memory *memory) {
    const auto caller = s.gpr.x30.qword;
    const auto sp = s.gpr.sp.qword;
    memory = GAME_REAL(82b7b294)(s, pc, memory); // SetupLibraryJumpHistory
    if (!savedTransition) return memory;
    if (s.gpr.pc.qword == caller && s.gpr.sp.qword == sp) {
        const auto entry = topTransition();
        const auto saved = threads->Run(modules->Symbol(handle, "il2cpp_gchandle_get_target"), {savedTransition});
        if (entry && saved && !read<addr_t>(entry + 0x20) &&
            read<addr_t>(entry + 0x10) == read<addr_t>(saved + 0x10)) {
            threads->Run(modules->Symbol(handle, "il2cpp_gc_wbarrier_set_field"),
                         {entry, entry + 0x20, read<addr_t>(saved + 0x20)});
        }
    }
    release();
    return memory;
}
} // namespace library_recall
