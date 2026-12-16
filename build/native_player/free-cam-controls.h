// The free camera's controls on the desktop players: what the keys, the mouse and the controller ask of
// Bunker's free_cam.c each frame. The Windows player (desktop-input.h) and the Linux player
// (linux_player/desktop_input.h) read their own devices and hand the readings here, so both fly alike.
//
// F6, or both sticks pressed together, switches the camera. While it is on: W A S D move, E or Space rise,
// Q or Ctrl sink, Shift is fast, the mouse looks while its right button is held, the wheel changes the speed
// and Alt with the wheel the field of view. On a controller the left stick moves, the right stick looks, the
// triggers sink and rise and A is fast. F7 follows the character's turns and F8 follows at a fixed world angle.
// X and Y do the same while flying. Shift+F7 or RB selects the pack's TRAIL
// camera when present. Both sticks detach to fly again.
#pragma once
#include <algorithm>

namespace free_cam_controls {
struct Keys {
    bool toggle=false;                                   // F6
    bool left=false,right=false,up=false,down=false,forward=false,back=false;
    bool fast=false;                                     // Shift
    bool zoom=false;                                     // Alt: the wheel changes the field of view
    bool relative=false,fixed=false;                     // F7, F8
};
// Sticks from -1 to 1 past their dead zone, up and right positive; triggers 0 to 1.
struct Pad {
    bool connected=false;
    bool sticks=false;                                   // both sticks pressed
    bool fast=false;                                     // A
    float lx=0,ly=0,rx=0,ry=0,lt=0,rt=0;
    bool x=false,y=false,rb=false;
};
// Unity's mouse position (counts upward), its right button and the wheel's steps this frame.
struct Mouse { float x=0,y=0; bool look=false; float wheel=0; };

// free_cam.h's FreeCamInput in order: move x y z, look yaw pitch, speed steps, zoom, fast.
enum { MoveX, MoveY, MoveZ, Yaw, Pitch, Speed, Zoom, Fast, Values };
// Preserve the desktop bridge's existing 0/1 commands for TURN and FIXED.
enum class Follow { None=-1, Relative=0, Fixed=1, Recenter=2, Profile=3 };

class Controls {
    bool keyReady=false,padReady=false,looking=false;
    bool turnReady=false,fixedReady=false,xReady=false,yReady=false,rbReady=false;
    bool usedX=false,usedY=false,usedRB=false,centerReady=false;
    float lastX=0,lastY=0;
public:
    // True on the frame the switch is pressed: each press counts once, and one held while the game gets the
    // keyboard back does not count. `game` is whether the game has the keyboard.
    bool toggled(bool game,const Keys &keys,const Pad &pad) {
        const bool pressed=game && ((keys.toggle && keyReady) || (pad.connected && pad.sticks && padReady));
        keyReady=game && !keys.toggle;
        padReady=game && pad.connected && !pad.sticks;
        return pressed;
    }
    // Keyboard shortcuts can also switch modes or detach. The face buttons
    // belong to the game again after attachment, once physically released.
    Follow follow(bool game,bool flying,const Keys &keys,const Pad &pad) {
        const bool turn=game && ((keys.relative && turnReady) || (flying && pad.connected && pad.x && xReady));
        const bool fixed=game && ((keys.fixed && fixedReady) || (flying && pad.connected && pad.y && yReady));
        const bool profile=game && ((keys.relative && keys.fast && turnReady) || (flying && pad.connected && pad.rb && rbReady));
        turnReady=game && !keys.relative;
        fixedReady=game && !keys.fixed;
        xReady=game && pad.connected && !pad.x;
        yReady=game && pad.connected && !pad.y;
        rbReady=game && pad.connected && !pad.rb;
        usedX=pad.connected && pad.x && (flying || usedX);
        usedY=pad.connected && pad.y && (flying || usedY);
        usedRB=pad.connected && pad.rb && (flying || usedRB);
        if (profile) return Follow::Profile;
        return turn ? Follow::Relative : fixed ? Follow::Fixed : Follow::None;
    }
    // HOME and R3 are presses, not per-frame requests. The inertial
    // controller lets a distinct second press cancel the pending recenter.
    bool recenter(bool game,bool held) {
        const bool pressed=game && held && centerReady;
        centerReady=game && !held;
        return pressed;
    }
    bool consumeX() const { return usedX; }
    bool consumeY() const { return usedY; }
    bool consumeRB() const { return usedRB; }
    // The camera is not flown: the next look starts from where the mouse is then.
    void rest() { looking=false; }
    // This frame's input for free_cam_input, while the camera is flown.
    void read(bool game,const Keys &keys,const Pad &pad,const Mouse &mouse,float dt,float *out) {
        std::fill(out,out+Values,0.f);
        if (game) {
            out[MoveX]=float(keys.right)-float(keys.left);
            out[MoveY]=float(keys.up)-float(keys.down);
            out[MoveZ]=float(keys.forward)-float(keys.back);
            out[Fast]=keys.fast;
            if (mouse.look && looking) {
                // A tenth of a degree for each pixel.
                out[Yaw]+=(mouse.x-lastX)*.1f;
                out[Pitch]-=(mouse.y-lastY)*.1f;
            }
            looking=mouse.look;
            lastX=mouse.x; lastY=mouse.y;
            if (keys.zoom) out[Zoom]=-mouse.wheel*2.f;
            else out[Speed]=mouse.wheel;
        } else looking=false;
        if (pad.connected) {
            const float seconds=std::clamp(dt,0.f,.05f);
            out[MoveX]+=pad.lx; out[MoveZ]+=pad.ly;
            out[MoveY]+=pad.rt-pad.lt;
            out[Yaw]+=pad.rx*120.f*seconds; out[Pitch]-=pad.ry*90.f*seconds;
            if (pad.fast) out[Fast]=1;
        }
    }
};
}
