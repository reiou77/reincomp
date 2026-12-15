#include "../../game/guest.h"
// The game's return to its title screen on Linux (issue 23).
//
// Dark.StateMachine.Restarter.Start loads the transition scene (dark_restart),
// awaits ApplicationApi.Run and then unloads that scene. Run ends in a direct
// jump to AdjustUtility.Initialize, which keeps the restart coroutine's return
// address. That SDK is absent here and its entry is a no-op
// (host/absent_sdk_overrides.h), but a direct jump from another translated
// object never consults the dispatch table: the original body ran, failed in
// the Android half of the SDK, and the coroutine ended before the unload. The
// title then loaded under the transition scene's black camera: a black screen
// that took no taps while the title music played, until the game was
// restarted. The linker points that reference here (--wrap, CMakeLists.txt),
// as the Windows player does (native_player/runtime-host.cpp).
#include <cfenv> // glibc declares its exception flags before Remill adds ARM flag macros.
#include "runtime.h"
#include <cstdio>

extern "C" {
// Weak: a partial build has no AdjustUtility.Initialize at all.
__attribute__((weak)) Memory *GAME_REAL(836175ec)(State &,addr_t,Memory *);
Memory *GAME_WRAP(836175ec)(State &s,addr_t pc,Memory *memory) {
    constexpr addr_t afterRun=GAME_PC(8279ac04); // in Restarter.<Start>d__3.MoveNext, after ApplicationApi.Run
    if (s.gpr.x30.qword!=afterRun && GAME_REAL(836175ec)) return GAME_REAL(836175ec)(s,pc,memory);
    std::fputs("Absent SDKs: AdjustUtility$$Initialize skipped on the way back to the title\n",stderr);
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}
}
