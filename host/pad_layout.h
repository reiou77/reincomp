#pragma once
// An RGH4 game program's controller layout (sdk/field/game.h) as the input side
// follows it. The Unity thread publishes it and each player asks for it once a
// controller frame. Nothing here touches Unity or a device.
#include "../sdk/field/game.h"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace reincomp::game {
// What one controller frame follows.
struct PadNow {
    int context=-1;     // the PadContext the program maps, or -1 for Bunker's own layout
    uint32_t sticks=0;  // the PadStick bits Bunker leaves alone
    uint8_t map[padButtonCount]{};
    PadChord chord;
};
// Whether a question, dialog or conversation is over the field (desktop-focus.h,
// fieldPaused). The player sets it; without it the field always counts as walked.
inline std::atomic<bool (*)()> fieldCovered{nullptr};

class SharedPad {
    std::mutex lock;
    PadLayout layout{};
    bool walking=false;
public:
    void publish(const PadLayout &next,bool walk) {std::lock_guard<std::mutex> hold(lock);layout=next;walking=walk;}
    // The program stopped. Its layout stays.
    void stop() {std::lock_guard<std::mutex> hold(lock);walking=false;}
    PadLayout load() {std::lock_guard<std::mutex> hold(lock);return layout;}
    // screen: Bunker's controller scope, which PadContext numbers the same way.
    // 4, the free camera, is never laid out.
    PadNow now(int screen) {
        std::lock_guard<std::mutex> hold(lock);
        PadNow out;
        if(screen<0 || screen>=int(padContexts))return out;
        // A field no program walks is a cutscene or a menu to the layout.
        if(screen==PadWalking) {
            if(walking)out.sticks=layout.sticks;
            else screen=PadMenus;
        }
        if(!(layout.maps & (1u<<screen)))return out;
        out.context=screen;
        std::copy(layout.map[screen],layout.map[screen]+padButtonCount,out.map);
        out.chord=layout.chords[screen];
        // Never lock the player out of Bunker.
        if(std::find(out.map+1,out.map+padButtonCount,uint8_t(PadView))==out.map+padButtonCount)
            out.map[PadView]=PadView;
        return out;
    }
};
inline SharedPad &sharedPad() {static SharedPad pad;return pad;}

// Moves one frame's buttons to their jobs. values is indexed by PadButton and
// full is a whole press. A button held while the layout under it changes does
// nothing until it is released, so the press that opened a conversation cannot
// also cancel it. A chord's two buttons (PadChord) are read here, so every
// player fires them alike: a job done on release is down for one frame.
struct PadRemap {
    PadNow last{};
    uint32_t down=0, blocked=0;
    bool first=false, second=false, both=false;  // the chord's buttons
    // True when the program's layout applied: the player's Bunker bindings then do not.
    bool apply(const PadNow &now,float (&values)[padButtonCount],float full=1) {
        if(now.context!=last.context || !std::equal(now.map,now.map+padButtonCount,last.map) ||
           now.chord.first!=last.chord.first || now.chord.second!=last.chord.second || now.chord.job!=last.chord.job) {
            blocked=down;
            first=second=both=false;
        }
        last=now;
        down=0;
        for(unsigned i=1;i<padButtonCount;i++)if(values[i]>=full*.25f)down|=1u<<i;
        blocked&=down;
        for(unsigned i=1;i<padButtonCount;i++)if(blocked & (1u<<i))values[i]=0;
        if(now.context<0)return false;
        float jobs[padButtonCount]{};
        auto give=[&](unsigned button,float value) {
            const unsigned job=now.map[button];
            if(job && job<padButtonCount)jobs[job]=std::max(jobs[job],value);
        };
        const auto &chord=now.chord;
        const bool chorded=chord.job && chord.job<padButtonCount && chord.first && chord.first<padButtonCount &&
                           chord.second && chord.second<padButtonCount && chord.first!=chord.second;
        for(unsigned i=1;i<padButtonCount;i++)
            if(!chorded || (i!=chord.first && i!=chord.second))give(i,values[i]);
        if(chorded) {
            const bool a=values[chord.first]>=full*.5f, b=values[chord.second]>=full*.5f;
            if(a && b) {both=true;jobs[chord.job]=full;}
            else if(!both) {
                if(first && !a)give(chord.first,full);
                if(second && !b)give(chord.second,full);
            }
            if(!a && !b)both=false;
            first=a;second=b;
        }
        std::copy(jobs,jobs+padButtonCount,values);
        return true;
    }
};
} // namespace reincomp::game
