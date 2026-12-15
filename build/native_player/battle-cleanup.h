#include "../../game/guest.h"
namespace battle_cleanup {
extern "C" Memory *GAME_SUB(8327d014)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82f90584)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82800f78)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832d2738)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832d2c8c)(State &,addr_t,Memory *);

constexpr addr_t cleanAsync = GAME_PC(82800f78);
constexpr addr_t forgetTask = GAME_PC(8410cf30);
constexpr addr_t afterWaveDispose = GAME_PC(832d29d8);
constexpr addr_t afterLoadingDispose = GAME_PC(830700dc);
// The original Big Hunt loader requests a global unused-asset scan after each wave.
static bool inBigHunt;
static unsigned deferredScans;
static ULONGLONG exitDeadline;

static thread_local unsigned disposingHudPools;

static Memory *disposeHudPool(State &state, addr_t pc, Memory *memory) {
    struct DisposalScope {
        DisposalScope() { ++disposingHudPools; }
        ~DisposalScope() { --disposingHudPools; }
    } scope;
    return GAME_SUB(8327d014)(state, pc, memory);
}

static Memory *completeBattleProgressAnimation(State &state, addr_t pc, Memory *memory) {
    if (disposingHudPools) {
        // Returning a pooled player can fire WithoutWinTurnBattleProgressUI's
        // completion after the battle configuration is gone. Advancing the old
        // wave here faults ReleaseSceneAsync and strands the field transition.
        state.gpr.pc.qword = state.gpr.x30.qword;
        return memory;
    }
    return GAME_SUB(82f90584)(state, pc, memory);
}

static void trace(const char *event) {
    static const bool enabled = std::getenv("REINCOMP_TRACE_BATTLE_CLEANUP") != nullptr;
    if (enabled) {
        if (auto log = std::fopen("battle-cleanup.log", "a")) {
            std::fprintf(log, "%llu %s %u\n", GetTickCount64(), event, deferredScans);
            std::fclose(log);
        }
    }
}

static void flush() {
    trace("flush");
    exitDeadline = 0;
    deferredScans = 0;
    const auto task = threads->Run(cleanAsync, {0, 0});
    threads->Run(forgetTask, {task, 0});
}

extern "C" __declspec(dllexport) void ServiceBattleCleanup() {
    if (GetCurrentThreadId() == owner && exitDeadline && GetTickCount64() >= exitDeadline) flush();
}

static Memory *clean(State &state, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner)
        return GAME_SUB(82800f78)(state, pc, memory);

    const addr_t caller = state.gpr.x30.qword;
    if (inBigHunt && deferredScans < 3 && (caller == afterWaveDispose || caller == afterLoadingDispose)) {
        MEMORYSTATUSEX status{sizeof(status)};
        constexpr uint64_t reserve = 4ull << 30;
        if (GlobalMemoryStatusEx(&status) && status.ullAvailPhys > reserve && status.ullAvailPageFile > reserve) {
            ++deferredScans;
            trace("defer");
            // Both callers discard this UniTask. A null awaiter encodes CompletedTask.
            state.gpr.x0.qword = 0;
            state.gpr.pc.qword = caller;
            return memory;
        }
    }
    if (deferredScans) trace("collected-by-game");
    exitDeadline = 0;
    deferredScans = 0;
    return GAME_SUB(82800f78)(state, pc, memory);
}

template<recomp::Entry dispose>
static Memory *finish(State &state, addr_t pc, Memory *memory) {
    if (GetCurrentThreadId() != owner)
        return dispose(state, pc, memory);

    const auto caller = state.gpr.x30.qword;
    const auto stack = state.gpr.sp.qword;
    inBigHunt = false;
    auto result = dispose(state, pc, memory);
    if (deferredScans && !exitDeadline && state.gpr.pc.qword == caller && state.gpr.sp.qword == stack) {
        // Returning to quests requests a scan as part of scene teardown.
        // Let that scan collect the outgoing waves. Other exit paths get a
        // bounded fallback from the player's main-thread maintenance tick.
        trace("exit");
        exitDeadline = GetTickCount64() + 1000;
    }
    return result;
}

static void install() {
    recomp::AddGuestDirectEntry(GAME_PC(8327d014), disposeHudPool);
    recomp::AddGuestDirectEntry(GAME_PC(82f90584), completeBattleProgressAnimation);
    // BigHunt.OnInitialize, pre-initialize asset load, and next-wave asset load.
    for (addr_t pc : {GAME_PC64(832d2bec), GAME_PC64(832d2688), GAME_PC64(832d25c8)})
        recomp::AddGuestProbe(pc, [](State &) {
            if (GetCurrentThreadId() != owner) return;
            if (exitDeadline) flush();
            inBigHunt = true;
        });
    recomp::AddGuestDirectEntry(cleanAsync, clean);
    recomp::AddGuestDirectEntry(GAME_PC(832d2738), finish<GAME_SUB(832d2738)>); // TerminateBattle
    recomp::AddGuestDirectEntry(GAME_PC(832d2c8c), finish<GAME_SUB(832d2c8c)>); // OnDispose
}
}
