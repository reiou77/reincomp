// Test guest for the RGH3 controller input (game-hooks.cpp). One label shows
// what the host gives it: the sticks and triggers in hundredths, the new
// buttons it holds, then "p" when the Pad capability is set. Built for RGH4 it
// also lays out the controller, and the label adds View, Start and the touchpad
// click, then how many frames its store says it has run.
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
#ifdef REINCOMP_GAME_V4
    // Circle confirms in menus. On the field Cross and the right stick are the
    // program's, and Circle does what Cross did.
    command.pad=PadLayout{};
    command.pad.set(PadMenus,PadA,PadB);
    command.pad.set(PadMenus,PadB,PadA);
    command.pad.set(PadWalking,PadA,PadNone);
    command.pad.set(PadWalking,PadB,PadA);
    command.pad.sticks=PadRightStick;
    command.pad.chord(PadWalking,PadLB,PadRB,PadRT);
    command.pad.store[0]=uint8_t(sample.store[0]+1);
    command.pad.store[1]=uint8_t(sample.covered);
    *p++=' ';
    p=put(p,int(sample.held>>24));
    p=put(p,sample.store[0]);
#endif
    *p=0;
    return uint32_t(uintptr_t(&command));
}
