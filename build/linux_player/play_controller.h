#pragma once
// What the controller and the keys do during play on Linux, once a frame: the
// Windows player's rules (build/native_player/desktop-input.h) over the Linux
// joystick (linux_pad.h). The right stick moves a ring and A taps there; with
// the ring at rest A confirms; B is the game's Back; the left stick and the
// D-pad move; the other buttons and their keys go to Bunker's controller code
// (controller_actions.c), which decides what each means on the screen shown.
// Nothing here touches Unity, a device or a window, so tests drive it whole.
#include "../native_player/desktop-pad.h"
#include "../native_player/control_latch.h"
#include "../native_player/desktop-touch.h"
#include "../native_player/pad-native.h"
#include "linux_pad.h"
#include "../../host/pad_layout.h"
#include "../../host/real_time_controls.h"
extern "C" {
#include "controller_rules.h"
}
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <sys/stat.h>

namespace play_controller {
using bunker::desktop_touch::Point;

// Bunker's PadState, as the core publishes it.
struct CoreState { int screen=0, park=0, walking=0; float park_x=0, park_y=0; int confirm=0, popover=0; };
// The core's entries (controller_actions.h), or a test's.
struct Core {
    void (*request)(int)=nullptr;
    void (*state)(CoreState *)=nullptr;
    // Scrolls the list under x,y (shares from the bottom left) by shares of what it shows, right and down positive.
    void (*scroll)(float,float,float,float)=nullptr;
    // controller.conf's text; out: the six settings in the file's order. Also hands them to the core.
    void (*settings)(const char *,float *)=nullptr;
    // A walking push is held on the movement stick (bunker_pad_walk).
    void (*walk)(int)=nullptr;
    // How the Backs sent with HostBack went (bunker_pad_host_backs): twice their number, plus 1 when the last closed a pop-up.
    unsigned (*backs)()=nullptr;
    // The game side of the native focus and movement (pad-native.h, pad_native.cpp).
    const pad_native::Game *native=nullptr;
    // Unity's Application.runInBackground: on while the controller plays behind other windows.
    void (*background)(bool)=nullptr;
    // A game program's controller layout for a scope (host/pad_layout.h).
    void (*padNow)(int,reincomp::game::PadNow *)=nullptr;
};

// Unity's key codes: letters and digits are their ASCII values.
enum Key { Return=13, Escape=27, KeypadEnter=271, PageUp=280, PageDown=281, RightAlt=307, LeftAlt=308 };

struct Frame {
    double now=0;            // seconds, steady
    int frame=0;             // Unity's frame count
    float dt=0;              // Unity's unscaled frame time
    int w=1, h=1;            // Unity's screen
    bool focused=false, flying=false;      // the game's window has the keyboard
    bool covered=false;      // the Bunker pane or one of the game's pages lies over the game
    Point mouse;             // Unity's mouse position, from the bottom left
    bool mouseUsed=false;    // the mouse moved, pressed or scrolled
    unsigned battleButtons=0; // mouse presses captured in the real-time arena
    float wheel=0;           // Unity's mouseScrollDelta.y
    std::function<bool(int)> key;  // a Unity key held, or pressed during this frame
    bool pageEscape=false;   // Escape pressed in one of the game's pages, which gave the keyboard back (Unity never saw it)
    bool touching=false;     // a real touch is down
    bool moveKeys=false;     // a movement key (WASD, the arrows) is held
};

struct Output {
    bool tap=false, cancelTap=false;  // A as a finger at `at`; cancel what it held
    Point at;                         // Unity pixels from the bottom left
    bool back=false;                  // B: Escape held for the game
    Point stick;                      // the left stick for movement, -1..1, up positive
    bool up=false, down=false, left=false, right=false;  // the D-pad for movement
    bool walking=false;               // movement is a walk (L3 switched it on)
    int ringX=0, ringY=0, ringAlpha=0;  // the ring, Unity pixels from the top left; 0: hidden
    bool bunker=false;                // the Bunker button is held (Options, View)
    bool coreCovered=true;            // what the core is told: nothing for the game this frame
    bool battleStick=false;           // the stick went to the battle's own pan listener: it steers, but makes no finger
};

// A button held while focus returns or a controller reconnects is not a new press.
struct Shortcut {
    bool keyReady=false, padReady=false;
    bool sample(bool game,bool connected,bool key,bool button) {
        const bool pressed=game && ((key && keyReady) || (connected && button && padReady));
        keyReady=game && !key;
        padReady=game && connected && !button;
        return pressed;
    }
};

// Escape is the game's Back. With the pop-up over an item open it closes only the pop-up: each press goes
// first to the game side (B with HostBack), which closes the pop-up if one is open and says whether it did.
// The game hears of the press once that is known (in the same frame, as a rule: the game side runs right
// after the input), as a Back of its own, and not at all when it closed the pop-up. An answer that does not
// come within 100 ms (the game side was covered) lets the press through. As on Windows.
struct EscapeKey {
    enum Phase { Idle, Asking, Withheld, Passing } phase=Idle;
    unsigned ticket=0;
    double askedAt=0, quietUntil=0;
    int downFrame=-1, upFrame=-1;
    bool wasPressed=false;
    void decide(const Core &core,int frame,double now) {
        if (phase!=Asking) return;
        const unsigned answer=core.backs ? core.backs() : ticket;
        if ((answer>>1)!=(ticket>>1)) phase=(answer&1) ? Withheld : Passing;
        else if (now-askedAt>=.1) phase=Passing;
        if (phase==Passing) downFrame=frame;
    }
    // Once a frame. pressed: Escape is down and the game has the keyboard.
    void sample(const Core &core,bool pressed,int frame,double now) {
        const bool began=pressed && !wasPressed;
        wasPressed=pressed;
        if (began && phase==Idle && core.request && core.backs) {
            ticket=core.backs();
            core.request(desktop_pad::B|desktop_pad::HostBack);
            phase=Asking; askedAt=now; downFrame=upFrame=-1;
        }
        decide(core,frame,now);
        if (pressed) return;
        // Unity can report a press after it has ended: for a moment its own reports are not another press.
        if (phase==Withheld) { phase=Idle; quietUntil=now+.25; }
        else if (phase==Passing && upFrame<0) upFrame=std::max(frame,downFrame+1);
        else if (phase==Passing && frame>upFrame) { phase=Idle; quietUntil=now+.25; }
    }
    // What the game is told of Escape for edge (0 held, 1 pressed, 2 released): 0 or 1, or -1 for Unity's own answer.
    int report(const Core &core,int edge,int frame,double now) {
        decide(core,frame,now);
        switch (phase) {
        case Idle: return now<quietUntil ? 0 : -1;
        case Asking: case Withheld: return 0;
        case Passing:
            if (edge==1) return frame==downFrame;
            if (edge==2) return frame==upFrame;
            return frame>=downFrame && (upFrame<0 || frame<upFrame);
        }
        return -1;
    }
};

// Where the controller points, as shares of the screen from the top left.
struct Cursor {
    Point at;
    bool positioned=false, showing=false, waitForStick=false;
    double lastAim=-1e9;

    void reset() { *this={}; }
    // The ring has faded: A may then mean a dialog's button or the field's prompt.
    // A ring that never fades (the setting) is always where A taps.
    bool atRest(double now,bool fade) const { return !positioned || (fade && now-lastAim>=1); }
    void park(Point place,double now) {
        at=place; positioned=showing=true; waitForStick=false; lastAim=now;
    }
    // Returns where A taps, in Unity pixels from the bottom left; alpha: the ring's.
    Point update(Point axes,bool mouseInput,bool press,const Frame &f,bool fade,int &alpha) {
        const float w=float(std::max(f.w,1)), h=float(std::max(f.h,1));
        const Point mouse=f.focused ? Point{f.mouse.x/w,1-f.mouse.y/h} : Point{.5f,.5f};
        const bool inside=mouse.x>=0 && mouse.y>=0 && mouse.x<1 && mouse.y<1;
        const bool stick=axes.x || axes.y;
        if (!stick) waitForStick=false;
        else if (mouseInput) waitForStick=true;
        const bool aiming=!mouseInput && stick && !waitForStick;
        if (!positioned) {
            at=aiming && !inside ? Point{.5f,.5f} : mouse;
            positioned=aiming || (press && inside);
        }
        if (aiming) {
            const float seconds=std::clamp(f.dt,0.f,.05f);
            // The full height of the screen in a second, at the same speed sideways.
            at.x+=axes.x*seconds*h/w;
            at.y-=axes.y*seconds;
            lastAim=f.now;
        }
        if (positioned) {
            at.x=std::clamp(at.x,0.f,(w-1)/w);
            at.y=std::clamp(at.y,0.f,(h-1)/h);
        }
        alpha=0;
        if (aiming || showing) {
            alpha=mouseInput ? 0 : int(std::lround(pad_ring_opacity(float(f.now-lastAim),fade)*255));
            showing=alpha>0;
        }
        if (!positioned) return f.focused ? f.mouse : Point{w/2,h/2};
        return {std::round(at.x*w),h-1-std::round(at.y*h)};
    }
};

inline void remap(linux_pad::State &pad,const ControlBindings &bindings,int scope,ControlLatch *latch=nullptr) {
    using namespace linux_pad;
    if (!bindings.active || scope<0 || scope>=CB_COUNT) return;
    constexpr int slots[Count]={13,3,1,2,4,5,0,10,8,9};
    float v[CB_PAD_END]{};
    for(int i=0;i<Count;++i) if(slots[i]) v[slots[i]]=pad.held[i];
    v[6]=pad.lt; v[7]=pad.rt; v[11]=pad.up; v[12]=pad.right; v[14]=pad.left; v[15]=pad.down;
    if (latch) latch->filter(v,.25f);
    cb_buttons(&bindings,scope,v);
    for(int i=0;i<Count;++i) if(slots[i]) pad.held[i]=v[slots[i]]>=.5f;
    pad.lt=v[6]; pad.rt=v[7]; pad.up=v[11]>=.5f; pad.right=v[12]>=.5f;
    pad.left=v[14]>=.5f; pad.down=v[15]>=.5f;
}
// A game program's layout in place of the bindings. True when it applied.
inline bool layOut(linux_pad::State &pad,const reincomp::game::PadNow &now,reincomp::game::PadRemap &state) {
    using namespace linux_pad;
    constexpr int slots[Count]={13,3,1,2,4,5,16,10,8,9};  // PadButton, with Options or View as PadView
    float v[reincomp::game::padButtonCount]{};
    for(int i=0;i<Count;++i) v[slots[i]]=pad.held[i];
    v[6]=pad.lt; v[7]=pad.rt; v[11]=pad.up; v[12]=pad.right; v[14]=pad.left; v[15]=pad.down;
    const bool mapped=state.apply(now,v);
    for(int i=0;i<Count;++i) pad.held[i]=v[slots[i]]>=.5f;
    pad.lt=v[6]; pad.rt=v[7]; pad.up=v[11]>=.5f; pad.right=v[12]>=.5f;
    pad.left=v[14]>=.5f; pad.down=v[15]>=.5f;
    return mapped;
}
class Controller {
    Cursor cursor;
    bunker::desktop_touch::ListWheel listWheel;
    desktop_pad::Tuning tuning;
    Shortcut skip, autoRun, walkToggle, enterKey, pageUp, pageDown, leftSkill;
    pad_native::Router native;
    bool backgroundSet=false;
    unsigned consumedKeys=0, consumedPad=0;
    bool padHints=false;
    reincomp::game::PadRemap laid;
    EscapeKey escapeKey;
    struct Direct { int key; int button; int pad; int trigger; Shortcut keyPress{}, padPress{}; int armed=0; };
    Direct direct[10]={
        {'q',desktop_pad::LB,linux_pad::LB,0},{'e',desktop_pad::RB,linux_pad::RB,0},
        {'4',desktop_pad::LT,-1,1},{'3',desktop_pad::RT,-1,2},{'t',desktop_pad::R3,linux_pad::R3,0},
        {'m',desktop_pad::Menu,linux_pad::Menu,0},{'f',desktop_pad::DpadUp,-1,3},{'g',desktop_pad::DpadRight,-1,4},
        {'1',desktop_pad::X,-1,0},{'2',desktop_pad::Y,-1,0}};
    bool popoverBack=false, confirming=false, lastConfirm=false, outsidePress=false, tapping=false;
    Point parked{-1,-1}, lastMouse{-1,-1};
    // The settings file: looked at once a second, read when it changes.
    double nextSettings=0;
    bool hadSettings=false;
    struct timespec seenSettings{};

    void request(int button) const { if (core.request) core.request(button); }
    void loadSettings(double now) {
        if (now<nextSettings || !core.settings || settingsPath.empty()) return;
        nextSettings=now+1;
        struct stat info{};
        const bool exists=::stat(settingsPath.c_str(),&info)==0;
        if (exists==hadSettings && (!exists || (info.st_mtim.tv_sec==seenSettings.tv_sec && info.st_mtim.tv_nsec==seenSettings.tv_nsec &&
                                                 info.st_size==settingsSize))) return;
        hadSettings=exists;
        seenSettings=info.st_mtim;
        settingsSize=info.st_size;
        ++settingsRevision;
        std::string text;
        // Read it whole: a custom pointer image is one line of tens of kilobytes, and the settings after it count too.
        if (exists) if (auto file=std::fopen(settingsPath.c_str(),"rb")) {
            char buffer[16384];
            for (size_t got; (got=std::fread(buffer,1,sizeof buffer,file))>0;) text.append(buffer,got);
            std::fclose(file);
        }
        float values[6]{1,1,1,1,1,1};
        cb_parse(&bindings,text.c_str());
        core.settings(text.c_str(),values);
        tuning=desktop_pad::settings(values,text);
        // background_gamepad=on: Unity otherwise stops or slows its frames behind other windows, and short presses fall between them.
        const bool background=tuning.enabled && tuning.background;
        if (core.background && background!=backgroundSet) core.background(background);
        backgroundSet=background;
    }
    off_t settingsSize=0;
public:
    Core core;
    ControlBindings bindings{};
    ControlLatch latch;
    int scope=CB_FIELD;
    int keyCode(int code) const { return cb_key(&bindings,scope,code); }
    bunker::battle::Controls *combat=nullptr;
    std::string settingsPath;  // <player data>/pods/controller.conf, which Pod Programs' Controller page writes
    unsigned settingsRevision=0;

    const desktop_pad::Tuning &settings() const { return tuning; }
    // The buttons under the layout of the last frame, for what Bunker reads before frame():
    // the button that opens it and the free camera's two sticks.
    linux_pad::State underLayout(linux_pad::State pad) const {
        auto state=laid;
        layOut(pad,laid.last,state);
        return pad;
    }
    // The input shim also needs this snapshot for stories and the camera before frame().
    bool backgroundInput(double now,bool focused) {
        loadSettings(now);
        return !focused && tuning.enabled && tuning.background;
    }
    // What the game is told of Escape for edge (0 held, 1 pressed, 2 released): 0 or 1, or -1 for Unity's own answer.
    int escape(int edge,int frame,double now) { return escapeKey.report(core,edge,frame,now); }

    Output frame(const Frame &f,linux_pad::State pad) {
        using namespace linux_pad;
        Output out;
        const bool background=backgroundInput(f.now,f.focused);
        const bool connected=tuning.enabled && pad.connected && (f.focused || background);
        const bool game=(f.focused || connected) && !f.covered;
        out.coreCovered=!game;
        CoreState state;
        if (game && core.state && (connected || bindings.active || (f.key && (f.key('r') || f.key(9) || f.key(32))))) core.state(&state);
        const int screen=state.screen;
        scope=combat && combat->active(uint64_t(f.now*1000)) ? CB_REALTIME : screen;
        latch.begin(bindings,!game ? CB_COUNT : f.flying ? CB_CAMERA : scope,
                    [&](int code){ return f.focused && f.key && (f.key(code) || (code==304 && f.key(303))); });
        // A game program's layout, where it has one, else the player's bindings.
        reincomp::game::PadNow now;
        if (game && !f.flying && core.padNow) core.padNow(scope,&now);
        if (!layOut(pad,now,laid) && game && !f.flying) remap(pad,bindings,scope,&latch);
        if (now.sticks & reincomp::game::PadLeftStick) pad.lx=pad.ly=0;
        if (now.sticks & reincomp::game::PadRightStick) pad.rx=pad.ry=0;
        auto read=[&](int code){
            const int physical=keyCode(code);
            if (!f.focused || !f.key || physical<0) return false;
            if (physical==Return && (f.key(LeftAlt) || f.key(RightAlt))) return false;
            if (physical=='b' && (f.key(305) || f.key(306))) return false;
            return latch.key(physical,f.key(physical) || (physical==304 && f.key(303)));
        };
        bool held[Count];
        for (int i=0; i<Count; ++i) held[i]=connected && pad.held[i];
        bool up=connected && game && pad.up, down=connected && game && pad.down, left=connected && game && pad.left, right=connected && game && pad.right;
        bool playing=false;
        using Actions=bunker::battle::Controls;
        if (combat) {
            const auto now=uint64_t(f.now*1000);
            unsigned keys=f.focused ? f.battleButtons : 0,buttons=0;
            for (int i=0;i<4;++i) if (combat->state.bar.slots[i].label[0] && read('5'+i))
                keys|=bunker::battle::QuickBar::key(i);
            const struct { int key,button; unsigned bit; } bindings[]={
                {'j',X,Actions::Attack},{'k',B,Actions::Dodge},{'q',LB,Actions::Previous},
                {'e',RB,Actions::Next},{'t',R3,Actions::Target}};
            for (auto b:bindings) {
                if (read(b.key)) keys|=b.bit;
                if (held[b.button]) buttons|=b.bit;
            }
            playing=combat->sample(now,game && !f.flying,keys,connected,buttons);
            if (!connected || keys) padHints=false;
            else if (!combat->active(now) || buttons || std::abs(int(pad.lx))>7849 ||
                     std::abs(int(pad.ly))>7849) padHints=true;
            combat->pending.pad=padHints;
            if (leftSkill.sample(playing,connected,false,left)) request(desktop_pad::X|desktop_pad::Key);
            if (playing) left=false;
            // Require release before a held dodge can become Back, or a
            // held attack can turn on Auto Run when the wave ends.
            consumedKeys=playing ? keys : consumedKeys&keys;
            consumedPad=playing ? buttons : consumedPad&buttons;
            for (auto b:bindings) if (consumedPad&b.bit) held[b.button]=false;
        }
        const auto key=[&](int code){
            if ((code=='q' && (consumedKeys&Actions::Previous)) || (code=='e' && (consumedKeys&Actions::Next)) ||
                (code=='t' && (consumedKeys&Actions::Target))) return false;
            return read(code);
        };
        out.bunker=f.focused && held[Bunker];

        // Native UI focus (pad-native.h, as on Windows): on menu screens the D-pad moves a focus between the
        // game's own controls and A and B press through their own handlers; the ring marks the focused
        // control. The right stick, the mouse or a touch give A back to the ring.
        if (core.native) {
            pad_native::Input in;
            in.ms=uint64_t(f.now*1000); in.connected=connected; in.covered=!game; in.flying=f.flying;
            in.screen=screen; in.playing=combat && combat->active(in.ms);
            const Point aimed=connected && game ? bunker::desktop_touch::thumb(pad.rx,up_positive(pad.ry),8689*tuning.dead) : Point{};
            in.aiming=aimed.x || aimed.y;
            in.pointer=f.touching || (f.focused && (f.mouseUsed || (lastMouse.x>=0 && (f.mouse.x!=lastMouse.x || f.mouse.y!=lastMouse.y))));
            in.buttons=buttonsOf(held,up,down,left,right);
            in.ringX=cursor.positioned ? cursor.at.x : .5f; in.ringY=cursor.positioned ? 1-cursor.at.y : .5f;
            unsigned buttons=in.buttons;
            pad_native::Output o;
            native.focus(*core.native,in,buttons,o);
            if (o.park) cursor.park({o.parkX,1-o.parkY},f.now);
            take(buttons,held,up,down,left,right);
        }

        // Which screen the game shows decides what the D-pad and the sticks do; a battle rests the ring on the selected character.
        // The pop-up over an item has no Back of its own: B closes it, and is not also the game's Back.
        if (held[B] && !popoverBack && state.popover && game) request(desktop_pad::B|desktop_pad::HostBack);
        if (held[B] && (state.popover || popoverBack)) { popoverBack=true; held[B]=false; }
        else popoverBack=false;
        if (!connected || !game) cursor.reset();
        if (screen!=desktop_pad::Battle || !game) parked={-1,-1};
        else if (state.park && (state.park_x!=parked.x || state.park_y!=parked.y)) {
            cursor.park({state.park_x,1-state.park_y},f.now);
            parked={state.park_x,state.park_y};
        }

        // The ring: the right stick moves it, the mouse hides it.
        const bool mouseInput=f.focused && (f.mouseUsed || (lastMouse.x>=0 && (f.mouse.x!=lastMouse.x || f.mouse.y!=lastMouse.y)));
        lastMouse=f.focused ? f.mouse : Point{-1,-1};
        auto aim=connected && game ? bunker::desktop_touch::thumb(pad.rx,up_positive(pad.ry),8689*tuning.dead) : Point{};
        aim.x*=tuning.cursor; aim.y*=tuning.cursor;
        int alpha=0;
        const Point at=connected && game ? cursor.update(aim,mouseInput,held[A],f,tuning.fade,alpha) : f.mouse;
        if (alpha && !tuning.hidden) {
            out.ringX=int(std::lround(cursor.at.x*f.w));
            out.ringY=int(std::lround(cursor.at.y*f.h));
            out.ringAlpha=alpha;
        }
        out.back=game && held[B];

        // With the ring at rest, A belongs to a dialog's button or to the field's prompt when the game has one.
        if (held[A] && !lastConfirm) {
            confirming=game && state.confirm && cursor.atRest(f.now,tuning.fade) && core.request;
            if (confirming) request(desktop_pad::A);
        }
        if (!held[A]) confirming=false;
        lastConfirm=held[A];
        const bool tapHeld=held[A] && !confirming;
        if (!tapHeld) outsidePress=false;
        else if (!tapping && (at.x<0 || at.y<0 || at.x>=f.w || at.y>=f.h)) outsidePress=true;
        out.tap=game && tapHeld && !outsidePress;
        out.cancelTap=!connected || !game;
        out.at=at;
        tapping=out.tap;

        // X, Y and L3 are the core's in the field too: auto-run, skip and walking.
        if (skip.sample(game,connected,screen!=desktop_pad::Battle && read(32),held[Y])) request(desktop_pad::Y);
        if (autoRun.sample(game,connected,screen==desktop_pad::Field && read('r'),held[X])) request(desktop_pad::X);
        if (walkToggle.sample(game,connected,screen==desktop_pad::Field && read(9),tuning.walk && held[L3])) request(desktop_pad::L3);
        // The buttons that act straight on a battle or a menu, each with its key.
        for (auto &d:direct) {
            const bool keyPressed=d.keyPress.sample(game,false,key(d.key),false);
            bool padPressed;
            if (d.trigger==1 || d.trigger==2) {
                // Half travel presses; the trigger must come back below a quarter first, also after focus returns.
                const float value=d.trigger==1 ? pad.lt : pad.rt;
                padPressed=connected && game ? pad_trigger(&d.armed,value)!=0 : (d.armed=0,false);
            } else {
                const bool button=d.pad>=0 ? held[d.pad] : d.trigger==3 ? up : d.trigger==4 && right;
                padPressed=d.padPress.sample(game,connected,false,button);
            }
            if (keyPressed) request(d.button|desktop_pad::Key);
            if (padPressed) request(d.button);
        }
        // Enter confirms as A does (not with Alt: Alt+Enter is the window's), and Esc also closes an item's pop-up.
        if (enterKey.sample(game,false,(key(Return) || key(KeypadEnter)) && !key(LeftAlt) && !key(RightAlt),false))
            request(desktop_pad::A|desktop_pad::Key);
        escapeKey.sample(core,(game && key(Escape)) || (f.focused && f.pageEscape),f.frame,f.now);

        // Lists: the left stick and the D-pad in the menus, the mouse wheel and Page Up and Page Down anywhere.
        Point left_stick=connected && game ? bunker::desktop_touch::thumb(pad.lx,up_positive(pad.ly),7849*tuning.dead) : Point{};
        // Both ways go to the game side, which uses the one the list scrolls along (a list that scrolls only
        // sideways takes an amount down when there is none to the right, so the wheel and Page keys move it too).
        {
            float across=0, downward=0;
            Point place=f.focused ? Point{f.mouse.x/std::max(f.w,1),f.mouse.y/std::max(f.h,1)} : Point{.5f,.5f};
            if (pageDown.sample(game,false,key(PageDown),false)) downward+=.9f;
            if (pageUp.sample(game,false,key(PageUp),false)) downward-=.9f;
            // This Unity Linux player reports half a unit per wheel notch.
            // Passing it through unchanged makes a quick spin look like a held stick.
            const bool wheelEnabled=f.focused && game && !f.flying && !downward && (!f.mouseUsed || f.wheel);
            downward+=listWheel.sample(wheelEnabled,f.wheel*2.f,place);
            if (game && screen==desktop_pad::Menus) {
                Point axis=left_stick;
                if (up) axis.y=1;
                if (down) axis.y=-1;
                if (left) axis.x=-1;
                if (right) axis.x=1;
                if (axis.x || axis.y) {
                    const float seconds=std::clamp(f.dt,0.f,.05f);
                    across+=axis.x*1.6f*seconds;
                    downward-=axis.y*1.6f*seconds;
                    if (cursor.positioned) place={cursor.at.x,1-cursor.at.y};
                }
                // The stick scrolls there; it does not also move.
                left_stick={};
                up=down=left=right=false;
            }
            if ((across || downward) && core.scroll) core.scroll(place.x,place.y,across,downward);
        }
        // In a battle the D-pad switches Auto and double speed; it does not also move.
        if (screen==desktop_pad::Battle) up=down=left=right=false;
        out.walking=game && (state.walking || (scope==CB_FIELD && read(304)));
        // Native movement (pad-native.h; native_movement=on): the stick, and on the field the D-pad, go to the
        // game's own pan listener, with no finger. In a real-time battle the stick still steers the battle.
        if (core.native) {
            pad_native::Input in;
            in.ms=uint64_t(f.now*1000); in.connected=connected && game; in.flying=f.flying; in.screen=screen;
            in.playing=playing; in.otherFinger=f.touching || f.moveKeys; in.walk=out.walking;
            in.x=left_stick.x; in.y=left_stick.y;
            in.buttons=buttonsOf(held,up,down,left,right);
            unsigned buttons=in.buttons;
            pad_native::Output o;
            native.move(*core.native,in,buttons,o);
            take(buttons,held,up,down,left,right);
            if (o.stickTaken) left_stick={};
            out.battleStick=o.battleStick;
        }
        out.stick=left_stick;
        out.up=up; out.down=down; out.left=left; out.right=right;
        return out;
    }
    static unsigned buttonsOf(const bool *held,bool up,bool down,bool left,bool right) {
        using namespace linux_pad;
        return (held[A]?pad_native::A:0u)|(held[linux_pad::B]?pad_native::B:0u)|(up?pad_native::Up:0u)|
               (down?pad_native::Down:0u)|(left?pad_native::Left:0u)|(right?pad_native::Right:0u);
    }
    // What the game side handled is not also the player's.
    static void take(unsigned buttons,bool *held,bool &up,bool &down,bool &left,bool &right) {
        using namespace linux_pad;
        held[A]=held[A] && (buttons&pad_native::A);
        held[linux_pad::B]=held[linux_pad::B] && (buttons&pad_native::B);
        up=up && (buttons&pad_native::Up); down=down && (buttons&pad_native::Down);
        left=left && (buttons&pad_native::Left); right=right && (buttons&pad_native::Right);
    }
    static short up_positive(short y) { return y==-32768 ? 32767 : short(-y); }
};
}
