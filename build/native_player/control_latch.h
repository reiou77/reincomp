#pragma once
#include "control_bindings.h"

// A button held through a context switch must be released before it
// acquires another meaning. Track physical inputs before translating them.
struct ControlLatch {
    int scope=-1;
    unsigned previous=0, blocked=0;
    bool down[CB_SIZE]{}, ignored[CB_SIZE]{};

    template<typename Read>
    void begin(const ControlBindings &bindings, int next, Read physical) {
        if (!bindings.active) { scope=-1; return; }
        for (int i=0; i<CB_SIZE; ++i) {
            if (scope<0) ignored[i]=false;
            else if (scope!=next && down[i]) ignored[i]=true;
            if (ignored[i] && !physical(i)) ignored[i]=false;
            down[i]=false;
        }
        if (scope<0) previous=blocked=0;
        else if (scope!=next) blocked=previous;
        scope=next;
    }
    bool key(int code,bool held) {
        if (scope<0 || code<0 || code>=CB_SIZE) return held;
        down[code]=held;
        return held && !ignored[code];
    }
    void filter(float *values,float threshold) {
        if (scope<0) return;
        previous=0;
        for (int i=1;i<CB_PAD_END;++i) {
            if (values[i]>=threshold) previous|=1u<<i;
            if (blocked&(1u<<i)) values[i]=0;
        }
        blocked&=previous;
    }
};
