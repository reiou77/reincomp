#pragma once
#include "../../game/guest.h"
#include "../../host/mod_story_input.h"
#include "../native_player/desktop-touch.h"
#include "../native_player/battle-mouse.h"
#include "../native_player/free-cam-controls.h"
#include "bunker_view_link.h"
#include "keyboard_touch.h"
#include "automation_pointer.h"
#include "play_controller.h"
#include "runtime.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <linux/joystick.h>
#include <sys/ioctl.h>

class LinuxDesktopInput {
    using Contact=bunker::desktop_touch::Contact;
    using Point=bunker::desktop_touch::Point;
    using Touch=bunker::desktop_touch::Touch;
    int (*frame)()=nullptr,(*count)()=nullptr,(*width)()=nullptr,(*height)()=nullptr;
    float (*delta)()=nullptr,(*dpi)()=nullptr;
    void (*position)(float *)=nullptr,(*touch)(int,Touch *)=nullptr,(*scrollDelta)(float *)=nullptr;
    uint8_t (*held)(int)=nullptr,(*down)(int)=nullptr,(*up)(int)=nullptr,(*key)(int)=nullptr,(*keyDown)(int)=nullptr,(*keyUp)(int)=nullptr;
    uint8_t (*focus)()=nullptr;
    int lastFrame=-1,physical=0,previousWidth=0,previousHeight=0;
    bool mirroredMouse=false,backgroundInput=false;
    // The mouse, the controller's A at its ring, and the movement stick (keys, left stick, D-pad).
    Contact pointer,padPointer,movement;
    // Ctrl and the wheel: two fingers that pinch (desktop-touch.h).
    bunker::desktop_touch::Pinch pinch;
    bool wasFlying=false;
    bunker::desktop_touch::BattleMouse battleMouse;
    bunker::desktop_touch::BattleRing battleRing;
    BunkerViewPort *view=nullptr;
    bool chordHeld=false,covered=false,storyCovered=false;
    reincomp::stories::Controller storyController;
    int screenSent=0;
    unsigned cursorRevision=0;
    bool remoteProfile=false;
    bool padBack=false,lastBack=false,walkTurn=false;
    int ring[3]{-1,-1,0};
    free_cam_controls::Controls camera;
    const bool trace=std::getenv("REINCOMP_TRACE_DESKTOP_INPUT")!=nullptr;
    const bool automated=std::getenv("REINCOMP_AUTOMATION")!=nullptr;  // test only: automation_pointer.h

    static double seconds() {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC,&t);
        return double(t.tv_sec)+t.tv_nsec/1e9;
    }
    void log(const char *format,...) const __attribute__((format(printf,2,3))) {
        if (!trace) return;
        if (auto file=std::fopen("desktop-input.log","a")) {
            va_list args;
            va_start(args,format);
            std::fprintf(file,"frame=%d ",lastFrame);
            std::vfprintf(file,format,args);
            std::fputc('\n',file);
            va_end(args);
            std::fclose(file);
        }
    }

    // Ctrl+B, Xbox View and PlayStation Options open the Bunker over the game,
    // as on Windows. The window answers whether it now covers the game.
    void bunker(int w,int h,bool focused,bool padHeld) {
        if (!view) return;
        const bool was=covered;
        covered=view->poll();
        if (!was && covered && onBunkerOpen) onBunkerOpen();
        // The press that closed the pane from inside it is still down when the
        // game gets its keys back; it must be released before it counts again.
        if (was && !covered) chordHeld=true;
        const int padButton=joystick.launcherButton();
        // A press shorter than a frame never shows as held, so the press itself counts too.
        auto pressed=[this](int code){ return keyDown && keyDown(code); };
        const bool control=focused && (key(306) || key(305) || pressed(306) || pressed(305));
        // While the pane shows, the window reads the controller and closes the pane itself.
        const bool chord=(control && (key('b') || pressed('b'))) ||
                         (focused && padButton>=0 && (key(330+padButton) || pressed(330+padButton))) || (padHeld && !covered);
        if (focused && chord && !chordHeld) view->send("toggle");
        if (!(was && !covered)) chordHeld=chord;
        // The window places the pane and the game's pages by Unity's size; it
        // may have started after the last change.
        if (--screenSent<0 || w!=previousWidth || h!=previousHeight) {
            screenSent=120;
            view->send("screen "+std::to_string(w)+" "+std::to_string(h));
        }
    }
    // The controller's ring over the game, drawn by the window: Unity pixels from the top left.
    void showRing(const play_controller::Output &out) {
        // The GTK helper owns both the X11 pointer and the pane's own ring.
        // Send a revision, never a file path or an image over the view socket.
        if (view && (cursorRevision!=play.settingsRevision || screenSent==120)) {
            const auto &t=play.settings();
            const std::string mode=t.hidden ? "hidden" : t.fade ? "auto" : "always";
            if (view->send("cursor "+std::to_string(play.settingsRevision)+(remoteProfile ? " remote " : " local ")+mode+(t.enabled ? "" : " disabled")))
                cursorRevision=play.settingsRevision;
        }
        const int next[3]{out.ringX,out.ringY,out.ringAlpha};
        if (!view || (next[2]==0 && ring[2]==0) || (next[0]==ring[0] && next[1]==ring[1] && next[2]==ring[2])) return;
        if (view->send("ring "+std::to_string(next[0])+" "+std::to_string(next[1])+" "+std::to_string(next[2])))
            std::copy(next,next+3,ring);
    }
    // The finger number for a contact that begins now: the lowest one the others leave free.
    static int fingerFor(const Contact &c,std::initializer_list<const Contact *> others) {
        if (c.held) return c.touch.id;
        for (int id=0;; ++id) {
            bool used=false;
            for (auto o:others) used|=(o->held || o->visible) && o->touch.id==id;
            if (!used) return id;
        }
    }

    // The free camera (Bunker's free_cam.c), when Pod Programs > Mods allows it. True while the camera is flown:
    // the keys, the wheel and the controller fly it then and are not the game's (free-cam-controls.h says
    // which). The left mouse button still presses the game's buttons.
    bool fly(bool game,linux_pad::State &pad,Point mouse,bool look,float *wheel,float dt) {
        if (!freeCam.toggle || !freeCam.active || !freeCam.input) return false;
        const auto pressed=[&](int code){
            const int physical=cb_key(&play.bindings,CB_CAMERA,code);
            return game && !backgroundInput && physical>=0 && (key(physical) || (physical==304 && key(303)));
        };
        auto cameraPad=pad;
        play_controller::remap(cameraPad,play.bindings,CB_CAMERA);
        free_cam_controls::Keys keys;
        keys.toggle=pressed(287);  // F6
        keys.relative=pressed(288); keys.fixed=pressed(289);  // F7, F8
        keys.left=pressed('a'); keys.right=pressed('d'); keys.forward=pressed('w'); keys.back=pressed('s');
        keys.up=pressed('e') || pressed(' '); keys.down=pressed('q') || pressed(306) || pressed(305);
        keys.fast=pressed(304); keys.zoom=pressed(308) || pressed(307);
        free_cam_controls::Pad stick;
        if (pad.connected) {
            const auto up=[](short y){ return y==-32768 ? short(32767) : short(-y); };
            const float dead=play.settings().dead;
            const auto move=bunker::desktop_touch::thumb(pad.lx,up(pad.ly),7849*dead);
            const auto aim=bunker::desktop_touch::thumb(pad.rx,up(pad.ry),8689*dead);
            stick.connected=true;
            const auto chord=play.underLayout(pad);
            stick.sticks=chord.held[linux_pad::L3] && chord.held[linux_pad::R3];
            stick.fast=cameraPad.held[linux_pad::A];
            stick.x=cameraPad.held[linux_pad::X]; stick.y=cameraPad.held[linux_pad::Y];
            stick.rb=pad.held[linux_pad::RB];
            stick.lx=move.x; stick.ly=move.y; stick.rx=aim.x; stick.ry=aim.y;
            stick.lt=cameraPad.lt; stick.rt=cameraPad.rt;
        }
        const bool switched=camera.toggled(game,keys,stick);
        if (switched) freeCam.toggle();
        const int cameraMode=freeCam.active();
        const bool flying=cameraMode==1;
        const auto choice=camera.follow(game,flying,keys,stick);
        if (!switched && freeCam.follow && choice!=free_cam_controls::Follow::None)
            freeCam.follow(static_cast<int>(choice));
        if (camera.consumeX()) pad.held[linux_pad::X]=false;
        if (camera.consumeY()) pad.held[linux_pad::Y]=false;
        if (camera.consumeRB()) pad.held[linux_pad::RB]=false;
        const bool center=camera.recenter(game && cameraMode==2 && !switched,pressed(278) || pad.held[linux_pad::R3]);
        if (!flying && cameraMode!=2) { camera.rest(); return false; }
        if (cameraMode==2 && freeCam.profilePad) {
            const float raw=game && pad.connected ? 1.f/32767 : 0.f;
            if (freeCam.profilePad(pad.lx*raw,-pad.ly*raw,pad.rx*raw,-pad.ry*raw)) stick.rx=stick.ry=0;
        }
        float values[free_cam_controls::Values];
        camera.read(game,keys,stick,{mouse.x,mouse.y,look,wheel[1]},dt,values);
        if (cameraMode==2) {
            if (center && freeCam.follow)
                freeCam.follow(static_cast<int>(free_cam_controls::Follow::Recenter));  // Home or R3
            pad.rx=pad.ry=0;
            if (!stick.sticks) pad.held[linux_pad::R3]=false;
            if (game) freeCam.input(values);
            return false;
        }
        // The Bunker's button was read before this.
        pad={};
        pad.connected=stick.connected;
        wheel[0]=wheel[1]=0;
        freeCam.input(values);
        return true;
    }

    void sample() {
        if (!frame || !count || !width || !height || !delta || !position || !held || !down || !up || !key) return;
        int current=frame();
        if (current==lastFrame) return;
        lastFrame=current;
        const double now=seconds();
        // The pane and the game's pages are in the game's window. The gamepad
        // preference must never grant keyboard or pointer focus to the game.
        const bool focused=!focus || focus() || (view && view->hasKeys());
        backgroundInput=play.backgroundInput(now,focused);
        physical=backgroundInput ? 0 : count();
        bool pressed=down(0),button=held(0),released=up(0);
        if (physical) mirroredMouse=true;
        else if (!button && !released) mirroredMouse=false;
        float pos[3]{},wheel[2]{};
        position(pos);
        if (focused && scrollDelta) scrollDelta(wheel);
        // Test only: the automation hook's mouse and keys (automation_pointer.h) stand in for the real ones.
        bool injected=false;
        if (automated) automation_pointer::keyFrame();
        if (automation_pointer::Pointer asked; automated && automation_pointer::take(asked)) {
            injected=true;
            pressed=asked.down; button=asked.held; released=asked.up;
            pos[0]=asked.x*float(width()); pos[1]=(1-asked.y)*float(height());
            wheel[1]+=asked.wheel;
        }
        const Point at{pos[0],pos[1]};
        const float dt=delta();
        int w=width(),h=height();
        auto pad=joystick.read(now,play.settings().enabled);
        bunker(w,h,focused,pad.connected && play.underLayout(pad).held[linux_pad::Bunker]);
        if (onFrame) onFrame();
        const bool page=pageCovers && pageCovers(w,h);
        const bool backgroundPad=backgroundInput && pad.connected && !page && !covered;
        // A pane over the game takes the pointer and the keys the game would read.
        if (onStory) {
            auto edge=[this](int code){ return keyDown && keyDown(code); };
            auto keys=reincomp::stories::sample(w,h,at.x,at.y,dt,focused && !covered,pressed,edge,key);
            keys.release=focused && !covered && released;
            if (backgroundPad) keys.inactive=false;
            const bool use=pad.connected && ((focused && !covered) || backgroundPad);
            storyController.update(keys,use?pad.lx:0,use?-int(pad.ly):0,use && pad.held[linux_pad::A],
                                   use && pad.held[linux_pad::B],use && pad.held[linux_pad::X]);
            if(use)keys.gameButtons|=(pad.held[linux_pad::Y]?8u:0u)|(pad.held[linux_pad::LB]?16u:0u)|
                                      (pad.held[linux_pad::RB]?32u:0u)|(pad.up?64u:0u)|(pad.down?128u:0u)|
                                      (pad.left?256u:0u)|(pad.right?512u:0u)|
                                      (pad.held[linux_pad::L3]?8192u:0u)|(pad.held[linux_pad::R3]?16384u:0u)|
                                      (pad.held[linux_pad::Bunker]?uint32_t(reincomp::game::View):0u)|
                                      (pad.held[linux_pad::Menu]?uint32_t(reincomp::game::Start):0u);
            if(use) {
                keys.pad=true;
                keys.padLX=pad.lx/32767.f; keys.padLY=-pad.ly/32767.f;
                keys.padRX=pad.rx/32767.f; keys.padRY=-pad.ry/32767.f;
                keys.padLT=pad.lt; keys.padRT=pad.rt;
                keys.padDead=play.settings().dead;
            }
            keys.pointerHeld=focused && !covered && button;
            storyCovered=onStory(keys);
        }
        const bool inactive=(!focused && !backgroundPad) || covered || storyCovered;
        // Ctrl and the wheel pinch where the game zooms with two fingers (the character and costume
        // viewers, pictures). Free flight keeps Ctrl to sink.
        {
            const bool ready=focused && !inactive && !wasFlying && !mirroredMouse;
            const bool ctrlWheel=ready && (key(305) || key(306));
            const std::initializer_list<const Contact *> others{&pointer,&padPointer,&movement};
            const int first=fingerFor(pinch.first,others);
            int second=pinch.second.held ? pinch.second.touch.id : 0;
            if (!pinch.second.held)
                while (second==first || std::any_of(others.begin(),others.end(),[&](const Contact *o){
                           return (o->held || o->visible) && o->touch.id==second; })) ++second;
            pinch.sample(ready,ctrlWheel ? wheel[1] : 0,at,float(std::max(std::min(w,h),1)),dt,first,second);
            if (ctrlWheel) wheel[0]=wheel[1]=0;
        }
        const bool flying=fly(!inactive,pad,at,focused && held(1)!=0,wheel,dt);
        wasFlying=flying;

        play_controller::Frame f;
        f.flying=flying;
        f.now=now; f.frame=current; f.dt=dt; f.w=w; f.h=h; f.focused=focused;
        // A page of the game's own (a notice) also lies over it: the controller is not for the game under it.
        f.covered=covered || storyCovered || page;
        f.mouse=at; f.wheel=wheel[1];
        f.mouseUsed=pressed || button || released || down(1) || held(1) || up(1) || wheel[0] || wheel[1] || pinch.visible();
        const int mouseId=fingerFor(pointer,{&padPointer,&movement,&pinch.first,&pinch.second});
        // The automation hook's mouse is taken whatever the focus. Unity's own UI still ignores a touch
        // while the game's window is not in front.
        pointer.sample(mouseId,pressed,button,released,
                       injected ? covered || storyCovered : !focused || inactive || mirroredMouse,at,at,dt);
        if (injected) log("automation mouse down=%d held=%d up=%d at=%.0f,%.0f visible=%d phase=%d id=%d",pressed,button,released,
                          at.x,at.y,pointer.visible,int(pointer.touch.phase),mouseId);
        const bool battle=play.combat && play.combat->active(uint64_t(now*1000)) && !play.combat->state.cleared;
        f.battleButtons=battleMouse.sample(battle && focused && !f.covered && !flying && !mirroredMouse,
                                           pointer,at,w,h,down(1),held(1),battle?&play.combat->state.bar:nullptr);
        f.key=[this,flying](int code){
            return !flying && (key(code) || (keyDown && keyDown(code)) || (automated && automation_pointer::keyRead(code,0)));
        };
        f.pageEscape=view && view->takeEscape();
        f.touching=physical>0;
        f.moveKeys=focused && !flying && [&]{
            for (int arrow:{273,274,275,276}) if (key(arrow)) return true;
            for (int letter:{'w','a','s','d'}) { const int code=play.keyCode(letter); if (code>=0 && key(code)) return true; }
            return false;
        }();
        const auto out=play.frame(f,pad);
        lastBack=padBack; padBack=out.back;
        showRing(out);

        const int padId=fingerFor(padPointer,{&pointer,&movement,&pinch.first,&pinch.second});
        padPointer.sample(padId,false,out.tap,false,out.cancelTap || physical,out.at,out.at,dt);
        battleRing.sample(play.combat,battle && !out.coreCovered && !flying && pad.connected && !physical,
                          padPointer,w,h);
        if (padPointer.visible && padPointer.touch.phase!=bunker::desktop_touch::Stationary)
            log("controller phase=%d position=%.1f,%.1f surface=%d,%d",int(padPointer.touch.phase),out.at.x,out.at.y,w,h);

        bunker::windows::keyboard_touch::Stick stick;
        const auto walk=[&](int letter,int arrow){
            const int code=play.keyCode(letter);
            return focused && !flying && (key(arrow) || (code>=0 && !(code=='b' && (key(305)||key(306))) &&
                !(code==13 && (key(307)||key(308))) && play.latch.key(code,key(code) || (code==304 && key(303)))));
        };
        stick.Set('W',walk('w',273) || out.up); stick.Set('S',walk('s',274) || out.down);
        stick.Set('A',walk('a',276) || out.left); stick.Set('D',walk('d',275) || out.right);
        auto target=stick.Target(w,h);
        Point origin{target.origin_x,h-target.origin_y};
        const float radius=std::fmin(w,h)*.15f;
        Point to=target.active ? Point{target.x,h-target.y} : Point{origin.x+out.stick.x*radius,origin.y+out.stick.y*radius};
        // A stick the battle's own pan listener took (native movement) steers the battle but makes no finger.
        const bool moving=target.active || ((out.stick.x || out.stick.y) && !out.battleStick);
        // Walking (L3): the push stays short enough for the game to read a walk.
        const bool walking=out.walking && (to.x!=origin.x || to.y!=origin.y);
        // Latch dodge direction once, after combining keys and analog input.
        if (battle && !inactive && !f.covered && !flying && !play.combat->pending.cancel)
            play.combat->steer(to.x-origin.x,to.y-origin.y,walking);
        if (walking) pad_walk_limit(origin.x,origin.y,&to.x,&to.y,pad_walk_radius(dpi ? dpi() : 0.f));
        // Reverse immediately in combat instead of crossing the stick's
        // dead zone over several frames. Walking keeps its usual ramp.
        if (movement.held && moving && (!battle || walking)) {
            auto next=bunker::windows::keyboard_touch::Step(movement.touch.position.x,movement.touch.position.y,
                                                          to.x,to.y,h*std::fmin(dt,.05f)*2.4f);
            to={next.first,next.second};
        }
        bool resized=previousWidth!=w || previousHeight!=h;
        previousWidth=w; previousHeight=h;
        const int stickId=fingerFor(movement,{&pointer,&padPointer,&pinch.first,&pinch.second});
        movement.sample(stickId,false,moving,false,inactive || physical || resized,origin,to,dt);
        if (movement.visible && movement.touch.phase!=bunker::desktop_touch::Stationary && movement.touch.phase!=bunker::desktop_touch::Moved)
            log("movement phase=%d position=%.0f,%.0f",int(movement.touch.phase),movement.touch.position.x,movement.touch.position.y);
        // Walking keeps a change of direction at walking pace, while only the movement finger is down.
        const bool turn=walking && movement.held && !physical && !pointer.held && !padPointer.held;
        if (turn!=walkTurn && play.core.walk) play.core.walk(turn);
        walkTurn=turn;
        if (onPadFrame) onPadFrame(out.coreCovered);
    }
    std::function<void(State &)> button(uint8_t (*&read)(int)) {
        return [this,&read](State &s){
            sample();
            const int button=static_cast<int32_t>(s.gpr.x0.dword);
            s.gpr.x0.qword=backgroundInput || covered || storyCovered || battleMouse.consumes(button) ? 0 : read(button);
        };
    }
    // B is the game's Back, as Escape is: held, pressed this frame or let go this frame.
    std::function<void(State &)> escape(uint8_t (*&read)(int),int edge) {
        return [this,&read,edge](State &s){
            sample();
            const int code=static_cast<int32_t>(s.gpr.x0.dword);
            if (storyCovered) { s.gpr.x0.qword=0; return; }
            if (automated && automation_pointer::keyRead(code,edge)) { s.gpr.x0.qword=1; return; }
            if (code==27) {
                const bool pad=edge==0 ? padBack : edge==1 ? padBack && !lastBack : !padBack && lastBack;
                // The Escape key is held from the game until the game side says whether it closed an item's pop-up.
                const int key=play.escape(edge,lastFrame,seconds());
                if (pad || key>=0) {
                    s.gpr.x0.qword=pad || key>0;
                    return;
                }
            }
            s.gpr.x0.qword=!backgroundInput && read ? read(code) : 0;
        };
    }
public:
    std::function<void()> onBunkerOpen;
    std::function<void()> onFrame;  // After the window has been polled, once a frame.
    // Once a frame after the input: the core's frame (controller_actions.c), told whether play is covered.
    std::function<void(bool)> onPadFrame;
    std::function<bool(const reincomp::stories::Input &)> onStory;
    // The free camera's switch, whether it is flown, and this frame's input for it (play_core.cpp).
    struct FreeCam {
        void (*toggle)()=nullptr;
        int (*active)()=nullptr;
        void (*input)(const float *)=nullptr;
        void (*follow)(int)=nullptr;
        int (*profilePad)(float,float,float,float)=nullptr;
    } freeCam;
    // Whether one of the game's own pages lies over the middle of a W x H screen.
    std::function<bool(int,int)> pageCovers;
    linux_pad::Joystick joystick;
    play_controller::Controller play;
    LinuxDesktopInput() {
        if (const char *data=std::getenv("REINCOMP_PLAYER_DATA")) play.settingsPath=std::string(data)+"/pods/controller.conf";
        // The launcher names another file with a Bunker server on another computer.
        if (const char *file=std::getenv("REINCOMP_CONTROLLER_CONF")) {
            play.settingsPath=file;
            remoteProfile=true;
        }
    }
    void attach(BunkerViewPort *port) { view=port; }
    bool bunkerCovers() const { return covered; }
    std::function<void(State &)> bind(std::string_view name,void *fn) {
        if (name=="UnityEngine.Time::get_frameCount") frame=reinterpret_cast<decltype(frame)>(fn);
        else if (name=="UnityEngine.Screen::get_width") width=reinterpret_cast<decltype(width)>(fn);
        else if (name=="UnityEngine.Screen::get_height") height=reinterpret_cast<decltype(height)>(fn);
        else if (name=="UnityEngine.Screen::get_dpi") dpi=reinterpret_cast<decltype(dpi)>(fn);
        else if (name=="UnityEngine.Time::get_unscaledDeltaTime") delta=reinterpret_cast<decltype(delta)>(fn);
        else if (name=="UnityEngine.Input::get_mousePosition_Injected") position=reinterpret_cast<decltype(position)>(fn);
        else if (name=="UnityEngine.Input::get_mouseScrollDelta_Injected") scrollDelta=reinterpret_cast<decltype(scrollDelta)>(fn);
        // Unity's own UI reads the mouse directly; under the pane it must see no button.
        else if (name=="UnityEngine.Input::GetMouseButton") { held=reinterpret_cast<decltype(held)>(fn); return button(held); }
        else if (name=="UnityEngine.Input::GetMouseButtonDown") { down=reinterpret_cast<decltype(down)>(fn); return button(down); }
        else if (name=="UnityEngine.Input::GetMouseButtonUp") { up=reinterpret_cast<decltype(up)>(fn); return button(up); }
        else if (name=="UnityEngine.Input::GetKeyInt") { key=reinterpret_cast<decltype(key)>(fn); return escape(key,0); }
        else if (name=="UnityEngine.Input::GetKeyDownInt") { keyDown=reinterpret_cast<decltype(keyDown)>(fn); return escape(keyDown,1); }
        else if (name=="UnityEngine.Input::GetKeyUpInt") { keyUp=reinterpret_cast<decltype(keyUp)>(fn); return escape(keyUp,2); }
        else if (name=="UnityEngine.Application::get_isFocused") focus=reinterpret_cast<decltype(focus)>(fn);
        else if (name=="UnityEngine.Input::get_touchSupported") return [](State &s){s.gpr.x0.qword=1;};
        else if (name=="UnityEngine.Input::get_touchCount") {
            count=reinterpret_cast<decltype(count)>(fn);
            return [this](State &s){
                sample();
                // Only the original field gesture collector should see the stick.
                if (storyCovered) { s.gpr.x0.qword=0; return; }
                bool field=s.gpr.x30.qword==GAME_PC(827da4f0);
                s.gpr.x0.qword=physical+(!physical && pointer.visible)+(!physical && padPointer.visible)+2*(!physical && pinch.visible())+
                               (field && !physical && movement.visible);
            };
        } else if (name=="UnityEngine.Input::GetTouch_Injected") {
            touch=reinterpret_cast<decltype(touch)>(fn);
            return [this](State &s){
                sample();
                int index=static_cast<int32_t>(s.gpr.x0.dword);
                auto out=reinterpret_cast<Touch *>(s.gpr.x1.qword);
                if (!physical && index>=0) {
                    // The movement-only contact is last, so both views give the others the same indices.
                    for (const Contact *c:{&pointer,&padPointer,&pinch.first,&pinch.second,&movement}) {
                        if (c->visible && index--==0) { *out=c->touch; return; }
                    }
                }
                touch(static_cast<int32_t>(s.gpr.x0.dword),out);
            };
        }
        return {};
    }
};
