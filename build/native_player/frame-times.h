// A running record of frame times, for finding frame and FPS drops after the
// fact. frame-state.log keeps its 5-second summaries (tests read them); this
// log adds a line each second and a line for every frame that took too long,
// each stamped with the wall clock so "it stuttered at 9:41" can be matched.
// The last run is kept beside it as frame-times.prev.log.
//
//   scene   <utc> scene=<id> <name>
//   second  <utc> scene=<id> fps=<n> worst=<ms> late=<n>
//   drop    <utc> scene=<id> frame=<n> ms=<interval> expected=<ms>
#pragma once
#include <algorithm>
#include <cstdio>
#include <windows.h>

namespace frame_times {

// A frame is late when it takes more than twice its expected time and at
// least 25 ms (40 FPS): a 60 FPS game that misses one frame shows 33 ms.
inline bool late(double ms,double expected){
    return ms>std::max(2*expected,25.0);
}

// Expected frame time for the game's target rate; the game's 0 or -1 means
// "as fast as it can", for which 60 FPS is the yardstick.
inline double expected(int targetFps){
    return 1000.0/(targetFps>0 ? std::min(targetFps,1000) : 60);
}

struct Second {
    double start=-1, worst=0;
    unsigned frames=0, late=0;
    // Adds a frame ending at now (ms); true once a whole second is counted.
    bool add(double now,double ms,bool wasLate){
        if(start<0)start=now-ms;
        ++frames; worst=std::max(worst,ms); late+=wasLate;
        return now-start>=1000.0;
    }
    double fps(double now) const { return now>start ? 1000.0*frames/(now-start) : 0; }
    void reset(double now){ start=now; worst=0; frames=0; late=0; }
};

// A log past this size stops growing; a long session keeps its first hours.
constexpr long kLimit=32l<<20;

class Log {
    FILE *file=nullptr;
    Second second;
    int scene=0;
    static void stamp(char (&out)[32]){
        SYSTEMTIME t; GetSystemTime(&t);
        std::snprintf(out,sizeof out,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
            t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    }
    bool room(){
        if(file && std::ftell(file)>kLimit){std::fclose(file);file=nullptr;}
        return file!=nullptr;
    }
public:
    explicit Log(const char *path="frame-times.log",const char *previous="frame-times.prev.log"){
        MoveFileExA(path,previous,MOVEFILE_REPLACE_EXISTING);
        file=std::fopen(path,"w");
    }
    ~Log(){ if(file)std::fclose(file); }
    Log(const Log &)=delete;
    Log &operator=(const Log &)=delete;
    // A scene change; the frame across it is not counted (loading is not a drop).
    void enterScene(int id,const wchar_t *name,int size){
        scene=id;
        second.start=-1; second.worst=0; second.frames=0; second.late=0;
        if(!room())return;
        char at[32]; stamp(at);
        std::fprintf(file,"scene %s scene=%d %.*ls\n",at,id,size,name?name:L"");
        std::fflush(file);
    }
    // One finished frame: its interval and the clock now, in ms.
    void frame(int id,double ms,double now,int targetFps){
        const double want=expected(targetFps);
        const bool slow=late(ms,want);
        if(!room())return;
        if(slow){
            char at[32]; stamp(at);
            std::fprintf(file,"drop %s scene=%d frame=%d ms=%.1f expected=%.1f\n",at,scene,id,ms,want);
        }
        if(second.add(now,ms,slow)){
            char at[32]; stamp(at);
            std::fprintf(file,"second %s scene=%d fps=%.1f worst=%.1f late=%u\n",at,scene,second.fps(now),second.worst,second.late);
            std::fflush(file);
            second.reset(now);
        }
    }
};

}
