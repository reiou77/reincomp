#pragma once
// Supersampling's rules, apart from the engine (supersample.cpp): tests/test_supersample.cpp.
#include <string>
#include <string_view>

namespace linux_supersample {
// Display's Supersampling: the scene at one and a half or two times the window. Anything else is off.
inline int percent(int value) { return value==150 || value==200 ? value : 0; }

// Whether a pass's name holds a word, whatever its case (the names are ASCII).
inline bool holds(std::u16string_view name,std::string_view word) {
    if (word.empty() || name.size()<word.size()) return false;
    auto lower=[](char16_t c) { return c>=u'A' && c<=u'Z' ? char16_t(c+32) : c; };
    for (size_t at=0; at+word.size()<=name.size(); ++at) {
        size_t i=0;
        while (i<word.size() && lower(name[at+i])==char16_t(word[i])) ++i;
        if (i==word.size()) return true;
    }
    return false;
}
// The post-processing stack's command buffers ("Render PostProcessing Effects", "UI PostProcessing").
inline bool postProcessing(std::u16string_view name) { return holds(name,"postprocessing"); }
// LWRP's last pass, which draws the camera's colour texture into the window ("Final Blit Pass").
inline bool finalBlit(std::u16string_view name) { return holds(name,"final") && holds(name,"blit"); }

// LWRP makes the camera's colour texture int(size*scale) pixels; the stack's picture, at the camera's own
// size, fills this part of it.
inline float corner(int size,int percent) { return size/float(int(size*(percent/100.f))); }

// The stack's command buffer while the game records it. Its draws name it (the name is asked once for a run
// of draws on one buffer); when it runs, its picture is copied: once, and only if the stack drew.
struct Stack {
    const void *buffer=nullptr, *named=nullptr;
    int draws=0;
    bool isStack=false;
    template<class Name> void draw(const void *cmd,Name name) {
        if (cmd!=named) {
            named=cmd;
            isStack=postProcessing(name());
            if (isStack) { buffer=cmd; draws=0; }
        }
        if (isStack && cmd==buffer) ++draws;
    }
    bool executed(const void *cmd) {
        const bool ran=cmd && cmd==buffer && draws>0;
        if (cmd==buffer) { buffer=nullptr; draws=0; }
        named=nullptr;
        return ran;
    }
};
}
