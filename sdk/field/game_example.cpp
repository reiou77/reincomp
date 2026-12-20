// Example game guest. No Unity headers, imports or file access.
// Without REINCOMP_GAME_V1 the pack declares "abi": 2. Without CONTROLS_ONLY
// it also lists one overlay image, drawn on the first button, and LB + Down
// makes room in the game's own HUD.
#include "game.h"
using namespace reincomp::game;
static Input sample;
static Output command;
#ifndef CONTROLS_ONLY
static bool alternate=false, emote=false;
#endif
#if !defined(CONTROLS_ONLY) && !defined(REINCOMP_GAME_V1)
static bool room=false;
#endif

static void control(unsigned i,float x,uint32_t key,const char *label,bool active) {
    Widget &item=command.widgets[i];
    item.x=x;item.y=-292;item.width=202;item.height=72;
    item.color=active?0x477460ff:0x252720ee;
    item.button=key;
    unsigned j=0;
    for(;label[j] && j+1<sizeof item.label;j++)item.label[j]=label[j];
    item.label[j]=0;
}

extern "C" uint32_t field(int op) {
    if(op==0)return uint32_t(uintptr_t(&sample));
    if(op==1)return 0;
    if(sample.abi!=version)return 0;
    const bool modifier=sample.held&LB;
#ifndef CONTROLS_ONLY
    if(sample.chord(LB|X))alternate=!alternate;
    if(sample.chord(LB|Y))emote=!emote;
    if(sample.pressed&B)alternate=emote=false;
    command.costume=alternate?1:0;
    command.animation=emote?1:0;
#endif
    command.drive=Drive::Stock;
    if(modifier && (sample.held&Up) && (sample.capabilities&Movement)) {
        command.drive=Drive::Move;
        command.level=2;
        command.x=0;command.z=1;
    }
#ifndef REINCOMP_GAME_V1
    // Hold RB while moving to run at 7.5 m/s. The host applies it only while
    // the actor moves and returns to the clip's own speed when it is zero.
    command.speed=(sample.held&RB) && (sample.capabilities&Speed)?7.5f:0;
#endif
#ifdef CONTROLS_ONLY
    command.count=2;
#else
    command.count=4;
#endif
    control(0,-390,LB,"Hold LB",modifier);
    control(1,-130,Up,"Forward",command.drive==Drive::Move);
#if !defined(CONTROLS_ONLY) && !defined(REINCOMP_GAME_V1)
    command.widgets[0].image=1;
    // Hide the touch interact button and raise the Mama button by a fifth of
    // the screen. Stock hands both back to the game.
    if(sample.chord(LB|Down))room=!room;
    const bool layout=room && (sample.capabilities&HudLayout);
    command.hud[AccessButton].placement=layout?Placement::Hide:Placement::Stock;
    command.hud[MamaButton].placement=layout?Placement::Offset:Placement::Stock;
    command.hud[MamaButton].y=layout?.2f:0;
#endif
#ifndef CONTROLS_ONLY
    control(2,130,X,(sample.unavailable&Costume)?"No outfit":"Outfit",alternate);
    control(3,390,Y,(sample.unavailable&Animation)?"No clip":"Animation",emote);
#endif
    return uint32_t(uintptr_t(&command));
}
