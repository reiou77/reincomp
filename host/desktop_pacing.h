#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace desktop_pacing {
inline bool deck() {
    static const bool enabled=[] {
        const char *v=std::getenv("REINCOMP_DECK");
        if(!v || !*v)v=std::getenv("SteamDeck");
        return v && !std::strcmp(v,"1");
    }();
    return enabled;
}

// Let the display clock pace a matching target. Leave the engine's software
// cap in charge for unmatched rates, missing mode information and idle play.
inline int syncCount(bool onDeck,int fps,int hz) {
    return onDeck && fps>30 && fps<=120 && fps==hz ? 1 : 0;
}
using Resolution=void(*)(int *);
inline int sync(int fps, Resolution current) {
    if(!deck() || !current || fps<=30 || fps>120)return 0;
    // Unity 2019.4 Resolution contains width, height and integer refreshRate.
    int mode[3]{};
    current(mode);
    return syncCount(true,fps,mode[2]);
}

// Main-thread time between actual updates, including time spent waiting on
// the renderer. These are not GPU presentation timestamps.
using Clock=std::chrono::steady_clock;
struct Samples {
    std::array<double,600> ms{};
    unsigned count=0;
    double sum=0, peakPad=0;
    int target=0;
    unsigned late=0;
    void add(double elapsed,double pad,int fps,FILE *out) {
        if(target!=fps || elapsed>1000 || elapsed<=0) {
            target=fps;count=late=0;sum=peakPad=0;
            return;
        }
        ms[count++]=elapsed;
        sum+=elapsed;
        if(pad>peakPad)peakPad=pad;
        if(target>0 && elapsed*target>1500)++late;
        if(count!=ms.size())return;
        std::sort(ms.begin(),ms.end());
        if(out) {
            std::fprintf(out,"Frame stats: target=%d updates=%u fps=%.2f p50=%.2f p95=%.2f p99=%.2f worst=%.2f over1.5x=%u padMax=%.2f ms\n",
                         target,count,1000.*count/sum,ms[count/2-1],ms[count*95/100-1],
                         ms[count*99/100-1],ms.back(),late,peakPad);
            std::fflush(out);
        }
        count=late=0;sum=peakPad=0;
    }
};
inline int rate=0;
template<class Work> inline void controller(Work work,FILE *log) {
    static const bool enabled=[]{
        auto v=std::getenv("REINCOMP_FRAME_STATS");
        return v && !std::strcmp(v,"1");
    }();
    if(!enabled){work();return;}
    static Samples stats;
    static auto previous=Clock::now();
    auto start=Clock::now();
    work();
    auto end=Clock::now();
    using Ms=std::chrono::duration<double,std::milli>;
    stats.add(Ms(start-previous).count(),Ms(end-start).count(),rate,log);
    previous=start;
}
} // namespace desktop_pacing
