// The Windows player's story and menu adaptations (native_player/bunker-events.h),
// on Linux: the same header, given the Linux player's calls into the game, its
// IL2CPP exports, Unity's main thread, a clock and Bunker's roulette code.
#include <cfenv> // glibc declares its exception flags before Remill adds ARM flag macros.
#include "runtime.h"
#include "bunker_events.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>
#include <fstream>
#include <string>
#include "../../host/real_time_controls.h"
#include "../../host/mod_tactics.h"
#include "../native_player/external-mods.h"
#include <unistd.h>
#include <vector>

extern "C" {
#include "roulette_ads.h"
}
void *linuxBunkerResolve(const char *name); // play_core.cpp: the IL2CPP API for Bunker's modules

extern "C" void DesktopBattleSelection(int);
void RealTimeBattleFrame(const bunker::battle::Display *,bunker::battle::Input *);
void RealTimeBattleHud(const bunker::battle::Display *,bunker::battle::MotionSample *);

namespace linux_events {
namespace {
const std::atomic<uint64_t> *mainThread=nullptr;
LinuxGameCall call;
LinuxGameSymbol symbol;

struct { operator uint64_t() const { return mainThread?mainThread->load(std::memory_order_relaxed):0; } } owner;
uint64_t GetCurrentThreadId() { return uint64_t(gettid()); }
uint64_t GetTickCount64() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC,&now);
    return uint64_t(now.tv_sec)*1000+uint64_t(now.tv_nsec)/1000000;
}
struct Threads { uint64_t Run(addr_t pc,const std::vector<addr_t> &args={}) const { return call(pc,args); } } threadsValue;
const Threads *threads=&threadsValue;
struct Modules { addr_t Symbol(addr_t,const char *name) const { return symbol(name); } } modulesValue;
const Modules *modules=&modulesValue;
constexpr addr_t handle=0;

// As the Windows player's BunkerShowRoulette: Bunker's roulette_ads.c plays the
// video's reward and close events (there is no ironSource on desktop).
void say(const char *line) { std::fprintf(stderr,"%s\n",line); }
bool showBunkerRoulette(void *object,void *method) {
    static const bool ready=roulette_ads_init(linuxBunkerResolve,say,nullptr)==0;
    if (ready) roulette_ads_show(object,method);
    return ready;
}

#include "../native_player/field-metadata.h"
#include "../native_player/bunker-events.h"
#include "../native_player/real-time-battle.h"
}

void install(LinuxGameCall run,LinuxGameSymbol find,const std::atomic<uint64_t> &unityThread) {
    call=std::move(run); symbol=std::move(find); mainThread=&unityThread;
    bunker_events::install();
    real_time_battle::install();
    for (const auto &a:adaptations())
        std::fprintf(stderr,"Linux GameAssembly: Bunker adaptation %s at %#llx (%s)\n",a.name,
                     (unsigned long long)a.address,a.probe?"probe":"entry");
}

std::vector<Installed> adaptations() {
    std::vector<Installed> list;
    for (const auto &a:bunker_events::adaptations) list.push_back({a.address,a.name,a.probe!=nullptr});
    for (const auto &a:real_time_battle::adaptations) list.push_back({a.address,a.name,a.probe!=nullptr});
    return list;
}
}
