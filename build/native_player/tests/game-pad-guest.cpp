// Test guest for the RGH3 controller input (game-hooks.cpp). One label shows
// what the host gives it: the sticks and triggers in hundredths, the new
// buttons it holds, then "p" when the Pad capability is set.
#include "../../../sdk/field/game.h"
using namespace reincomp::game;
static Input sample;
static Output command;

static char *put(char *p,int v) {
    if(v<0){*p++='-';v=-v;}
    char digits[10];
    int n=0;
    do {digits[n++]=char('0'+v%10);v/=10;} while(v);
    while(n)*p++=digits[--n];
    *p++=' ';
    return p;
}

extern "C" uint32_t field(int op) {
    if(op==0)return uint32_t(uintptr_t(&sample));
    if(op==1)return 0;
    if(sample.abi!=version)return 0;
    command.count=1;
    command.widgets[0].button=RT;
    char *p=command.widgets[0].label;
    const float axes[]={sample.leftX,sample.leftY,sample.rightX,sample.rightY,sample.leftTrigger,sample.rightTrigger};
    for(float v:axes)
        p=put(p,int(v*100+(v<0?-.5f:.5f)));
    p=put(p,int((sample.held&(LT|RT|LS|RS))/LT));
    *p++=(sample.capabilities&Pad)?'p':'-';
    *p=0;
    return uint32_t(uintptr_t(&command));
}
