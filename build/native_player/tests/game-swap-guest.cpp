// Test guest for the actor swap (game-hooks.cpp). It asks for the costume id
// held in the upper half of the button mask, or, while bit 15 is held, for the
// ActorId in the pointer's X. One label shows what the host reports:
// "S<state> <request>", then "c" when the Swap capability is set.
#include "../../../sdk/field/game.h"
using namespace reincomp::game;
static Input sample;
static Output command;

static char *put(char *p,uint32_t v) {
    char digits[10];
    int n=0;
    do {digits[n++]=char('0'+v%10);v/=10;} while(v);
    while(n)*p++=digits[--n];
    return p;
}

extern "C" uint32_t field(int op) {
    if(op==0)return uint32_t(uintptr_t(&sample));
    if(op==1)return 0;
    if(sample.abi!=version)return 0;
    command.swap=(sample.held&0x8000)?swapActor|uint32_t(sample.pointerX):sample.held>>16;
    command.count=1;
    char *p=command.widgets[0].label;
    *p++='S';
    p=put(p,uint32_t(sample.swapState));
    *p++=' ';
    p=put(p,sample.swap);
    *p++=(sample.capabilities&Swap)?'c':'-';
    *p=0;
    return uint32_t(uintptr_t(&command));
}
