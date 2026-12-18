#pragma once
// Asset cleanup already pauses rendering for Unity's liveness walks. Reclaim
// temporary managed objects at that boundary if little space remains for play.
#include "desktop_pacing.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>

namespace load_gc {
constexpr int64_t MiB=1024*1024;
constexpr int64_t deckHeap=416*MiB;
constexpr int64_t movementSpace=160*MiB;

// Boehm reads this before the game loads its graphics preset. The Deck
// profile at 120 FPS used about 240 MiB after loading, then about 5 MiB
// per minute of sustained movement. Leave room for a half-hour session
// and fragmentation. The collector can still run and grow the heap.
inline std::map<std::string,std::string> environment(bool deck,int launchFps) {
    if (!deck || launchFps!=120) return {};
    return {{"GC_INITIAL_HEAP_SIZE",std::to_string(deckHeap)}};
}

inline bool needsCollection(int64_t used,int64_t heap,bool deck120) {
    if (used<=0 || heap<used) return false;
    const auto remaining=heap-used;
    if (deck120 && heap>=deckHeap) return remaining<=movementSpace;
    return remaining<=24*MiB && remaining<=heap/8;
}

struct Api {
    bool (*disabled)();
    bool (*incremental)();
    int64_t (*used)();
    int64_t (*heap)();
    void (*collect)(int);
};

struct Policy {
    using Clock=std::chrono::steady_clock;
    std::atomic<bool> pending{false};
    Clock::time_point next{};

    // Unity can run several walks in one unload. Never enter the collector
    // from a walk, while its lock or a suspended thread may still be held.
    void finishedWalk() { pending.store(true,std::memory_order_relaxed); }

    // On the main thread only. Consume the opportunity even if skipped:
    // no delayed collection in gameplay, no polling the heap per frame.
    void frame(int fps,bool (*reducedGraphics)(),const Api &api) {
        if (!pending.load(std::memory_order_relaxed) ||
            !pending.exchange(false,std::memory_order_relaxed)) return;
        if (fps<60 || !reducedGraphics || !reducedGraphics()) return;
        auto now=Clock::now();
        if (now<next || api.disabled() || api.incremental()) return;
        const auto used=api.used(),heap=api.heap();
        if (!needsCollection(used,heap,fps==120 && desktop_pacing::deck())) return;
        next=now+std::chrono::minutes(1);
        api.collect(2);
        std::fprintf(stderr,"Load GC: %lld KiB used of %lld KiB, reclaimed %lld KiB in %.1f ms\n",
            (long long)(used/1024),(long long)(heap/1024),(long long)((used-api.used())/1024),
            std::chrono::duration<double,std::milli>(Clock::now()-now).count());
    }
};
inline Policy policy;
} // namespace load_gc
