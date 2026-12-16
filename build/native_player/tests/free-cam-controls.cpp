// The free camera's controls (free-cam-controls.h), as both desktop players use them.
#include "../free-cam-controls.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace free_cam_controls;
static void expect(bool ok,const char *what) {
    if (ok) return;
    std::fprintf(stderr,"FAIL free camera controls: %s\n",what);
    std::exit(1);
}
static bool near(float a,float b) { return std::fabs(a-b)<1e-4f; }

int main() {
    Controls c;
    expect(!c.recenter(true,false) && c.recenter(true,true) && !c.recenter(true,true),
           "a held Home or R3 is a single press");
    expect(!c.recenter(true,false) && c.recenter(true,true),"a distinct second press reaches the camera");
    expect(!c.recenter(false,false) && !c.recenter(true,true),"ignore a held key on return");
    Keys none,f6; f6.toggle=true;
    Pad off,pad,chord; pad.connected=chord.connected=true; chord.sticks=true;
    // A press counts once; a key already held when the game gets the keyboard does not count.
    expect(!c.toggled(true,f6,off),"a key held from before is not a press");
    expect(!c.toggled(true,f6,off),"a held key does not repeat");
    expect(!c.toggled(true,none,off) && c.toggled(true,f6,off),"F6 pressed after a release switches");
    expect(!c.toggled(true,f6,off),"F6 still held does not switch again");
    expect(!c.toggled(false,none,off) && !c.toggled(false,f6,off) && !c.toggled(true,f6,off),"a press elsewhere is not the game's");
    expect(!c.toggled(true,none,pad) && c.toggled(true,none,chord) && !c.toggled(true,none,chord),"both sticks switch once");
    Pad one=pad; one.sticks=false;
    expect(!c.toggled(true,none,one),"one stick does not switch");

    Keys f7,f8; f7.relative=true; f8.fixed=true;
    Pad x=pad,y=pad; x.x=true; y.y=true;
    expect(c.follow(true,true,f7,x)==Follow::None,"a button held on connect cannot attach");
    c.follow(true,true,none,pad);
    expect(c.follow(true,true,f7,pad)==Follow::Relative && c.follow(true,false,f7,pad)==Follow::None,
           "F7 attaches once");
    expect(c.follow(true,false,f8,pad)==Follow::Fixed,"F8 can switch a running shot to fixed");
    c.follow(false,true,none,pad);
    expect(c.follow(true,true,f7,pad)==Follow::None,"a key held across focus changes does not attach");
    expect(c.follow(true,true,none,x)==Follow::Relative && c.consumeX() && !c.consumeY(),"X while flying");
    expect(c.follow(true,false,none,x)==Follow::None && c.consumeX(),"the attach press cannot also trigger gameplay");
    c.follow(true,false,none,pad);
    expect(c.follow(true,false,none,x)==Follow::None && !c.consumeX(),"X belongs to the character again after release");
    expect(c.follow(true,true,none,y)==Follow::Fixed && c.consumeY(),"Y while flying");
    expect(c.follow(true,false,none,off)==Follow::None && !c.consumeY(),"disconnect clears a consumed button");
    Keys shifted=f7; shifted.fast=true;
    expect(c.follow(true,true,shifted,pad)==Follow::Profile && c.follow(true,false,f7,pad)==Follow::None,
           "Shift+F7 selects the profile without switching to TURN when Shift is released");
    Pad rb=pad; rb.rb=true;
    expect(c.follow(true,true,none,rb)==Follow::Profile && c.consumeRB(),"RB while flying attaches a pack profile");
    expect(c.follow(true,false,none,rb)==Follow::None && c.consumeRB(),"the same press cannot trigger gameplay");
    c.follow(true,false,none,pad);
    expect(c.follow(true,false,none,rb)==Follow::None && !c.consumeRB(),"RB returns to gameplay after release");

    float v[Values];
    Keys keys; keys.right=keys.up=keys.forward=keys.fast=true;
    c.read(true,keys,off,{100,100,false,1},.016f,v);
    expect(v[MoveX]==1 && v[MoveY]==1 && v[MoveZ]==1 && v[Fast]==1,"keys move and are fast");
    expect(v[Speed]==1 && v[Zoom]==0 && v[Yaw]==0 && v[Pitch]==0,"the wheel is the speed; no look without the button");
    Keys opposite; opposite.left=opposite.right=opposite.down=opposite.back=true;
    c.read(true,opposite,off,{100,100,true,0},.016f,v);
    expect(v[MoveX]==0 && v[MoveY]==-1 && v[MoveZ]==-1,"opposite keys cancel");
    expect(v[Yaw]==0 && v[Pitch]==0,"the look starts where the button went down");
    c.read(true,none,off,{130,90,true,0},.016f,v);
    expect(near(v[Yaw],3) && near(v[Pitch],1),"a tenth of a degree for each pixel; the mouse's y counts upward");
    c.rest();
    c.read(true,none,off,{500,500,true,0},.016f,v);
    expect(v[Yaw]==0 && v[Pitch]==0,"no jump after the camera was off");
    Keys alt; alt.zoom=true;
    c.read(true,alt,off,{500,500,false,1},.016f,v);
    expect(v[Speed]==0 && near(v[Zoom],-2),"Alt and the wheel change the field of view");
    // Without the keyboard only the controller flies.
    Pad fly=pad; fly.lx=.5f; fly.ly=-1; fly.rx=1; fly.ry=1; fly.rt=1; fly.lt=.25f; fly.fast=true;
    c.read(false,keys,fly,{0,0,true,3},.5f,v);
    expect(near(v[MoveX],.5f) && near(v[MoveZ],-1) && near(v[MoveY],.75f) && v[Fast]==1,"sticks and triggers move");
    expect(near(v[Yaw],6) && near(v[Pitch],-4.5f) && v[Speed]==0,"the right stick looks, at most a twentieth of a second a frame");
    std::puts("PASS free camera controls");
}
