// The Linux player's controller during play, without the game: joystick
// records through a pipe standing in for /dev/input/js0, and the per-frame
// rules (play_controller.h) against a stand-in for Bunker's controller code.
//   tests/run.sh BUNKER    (Linux; BUNKER is a Bunker checkout with controller_rules.c)
#include "../play_controller.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using play_controller::CoreState;
std::vector<int> requests;
std::vector<float> scrolls, across;
unsigned backCount=0;
CoreState shown;
std::string settingsText;
// The core answers a host's Back at once: one more handled, and whether it closed a pop-up.
void request(int button) {
    requests.push_back(button);
    if (button&desktop_pad::HostBack) backCount=(backCount&~1u)+2+(shown.popover ? 1 : 0);
}
unsigned backs() { return backCount; }
void state(CoreState *out) { *out=shown; }
void scroll(float,float,float right,float down) { across.push_back(right); scrolls.push_back(down); }
void settings(const char *text,float *out) {
    settingsText=text;
    PadSettings s;
    pad_settings_parse(text,&s);
    const float values[]={s.cursor_speed,s.dead_zone,float(s.direct_buttons),float(s.walk_toggle),float(s.touchpad),float(s.ring_fade)};
    std::memcpy(out,values,sizeof values);
}
int failures=0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); ++failures; } } while (0)

std::set<int> keys;
struct Rig {
    play_controller::Controller c;
    play_controller::Frame f;
    linux_pad::State pad;
    Rig() {
        c.core={request,state,scroll,settings,nullptr,backs};
        f.w=1280; f.h=720; f.focused=true; f.dt=.016f; f.now=100;
        f.mouse={640,360};
        f.key=[](int code){ return keys.count(code)!=0; };
        pad.connected=true;
    }
    play_controller::Output step(double seconds=.016) {
        f.now+=seconds;
        ++f.frame;
        return c.frame(f,pad);
    }
};
bool asked(int button) {
    for (int r:requests) if (r==button) return true;
    return false;
}

void wheel() {
    Rig r;
    shown={};shown.screen=desktop_pad::Menus;
    scrolls.clear();across.clear();
    // X11 wheel buttons produce half a Unity unit per click. Even a quick
    // sequence must clear the snap list's threshold for a discrete step.
    r.f.wheel=-.5f;r.f.mouseUsed=true;
    for(int i=0;i<5;++i)r.step();
    CHECK(scrolls==std::vector<float>(5,.25f));
    // Three detents delivered in one frame must result in three banner moves.
    r.f.wheel=1.5f;r.step();r.f.wheel=0;r.f.mouseUsed=false;
    r.step();r.step();r.step();
    CHECK(scrolls.size()==8 && scrolls[5]==-.25f && scrolls[6]==-.25f && scrolls[7]==-.25f);
    r.f.wheel=2;r.step();r.f.wheel=-.5f;r.step();r.f.wheel=0;r.step();
    CHECK(scrolls.size()==10 && scrolls.back()==.25f);
    r.f.wheel=2;r.step();r.f.covered=true;r.step();
    r.f.covered=false;r.f.wheel=0;r.step();r.step();
    CHECK(scrolls.size()==11);
    r.f.focused=false;r.f.wheel=-.5f;r.step();r.f.focused=true;r.f.flying=true;r.step();
    r.f.wheel=0;r.f.flying=false;r.step();
    CHECK(scrolls.size()==11);
    scrolls.clear();across.clear();
}

void joystick() {
    using namespace linux_pad;
    auto xbox=layout("Microsoft X-Box 360 pad"), sony=layout("Sony Interactive Entertainment DualSense Wireless Controller");
    CHECK(!xbox.sony && xbox.number[A]==0 && xbox.number[B]==1 && xbox.number[X]==2 && xbox.number[Y]==3 &&
          xbox.number[Bunker]==6 && xbox.number[Menu]==7 && xbox.number[L3]==9 && xbox.number[R3]==10);
    CHECK(sony.sony && sony.number[A]==0 && sony.number[B]==1 && sony.number[X]==3 && sony.number[Y]==2 &&
          sony.number[Bunker]==9 && sony.number[Menu]==8 && sony.number[L3]==11 && sony.number[R3]==12);
    CHECK(layout("Wireless Controller").sony);

    char folder[]="/tmp/play-pad-XXXXXX";
    CHECK(mkdtemp(folder));
    const std::string path=std::string(folder)+"/js0";
    CHECK(mkfifo(path.c_str(),0600)==0);
    const int writer=open(path.c_str(),O_RDWR|O_NONBLOCK);  // a reader and writer both: open never waits
    auto send=[&](int type,int number,int value){
        js_event e{0,short(value),uint8_t(type),uint8_t(number)};
        CHECK(write(writer,&e,sizeof e)==sizeof e);
    };
    for (const char *name:{"Microsoft X-Box 360 pad","Sony Interactive Entertainment DualSense Wireless Controller"}) {
        const bool isSony=layout(name).sony;
        Joystick stick(path,name);
        auto s=stick.read(0);
        CHECK(s.connected && !s.held[X] && s.lt==0 && s.rt==0);
        send(JS_EVENT_BUTTON,2,1);   // Xbox X, Sony Triangle
        send(JS_EVENT_BUTTON,isSony ? 9 : 6,1);  // the Bunker button: Options, View
        send(JS_EVENT_AXIS,3,20000);
        send(JS_EVENT_AXIS,4,-32767);
        send(JS_EVENT_AXIS,5,32767);
        send(JS_EVENT_AXIS,7,-32767);  // hat up
        send(JS_EVENT_AXIS,6,32767);   // hat right
        s=stick.read(1);
        CHECK(s.held[isSony ? Y : X] && !s.held[isSony ? X : Y] && s.held[Bunker] && !s.held[Menu]);
        CHECK(s.rx==20000 && s.ry==-32767 && s.rt>.99f && s.lt==0 && s.up && s.right && !s.down && !s.left);
        send(JS_EVENT_BUTTON,2,0);
        send(JS_EVENT_BUTTON,isSony ? 9 : 6,0);
        send(JS_EVENT_BUTTON,isSony ? 8 : 7,1);  // the menu button: Create, Menu
        send(JS_EVENT_BUTTON,isSony ? 11 : 9,1);  // L3
        s=stick.read(2);
        CHECK(!s.held[X] && !s.held[Y] && !s.held[Bunker] && s.held[Menu] && s.held[L3] && !s.held[R3]);
        send(JS_EVENT_BUTTON,isSony ? 8 : 7,0);
        send(JS_EVENT_BUTTON,isSony ? 11 : 9,0);
        send(JS_EVENT_AXIS,3,0); send(JS_EVENT_AXIS,4,0); send(JS_EVENT_AXIS,5,-32767); send(JS_EVENT_AXIS,6,0); send(JS_EVENT_AXIS,7,0);
        stick.read(3);
    }
    // A sensor's unipolar axes can be parked at -32767 at startup. It
    // must not impersonate a controller. Validate button and axis codes.
    PadDevice d{};
    unsigned char axes[]={ABS_RY,ABS_X,ABS_HAT0Y,ABS_Z,ABS_Y,ABS_RX,ABS_RZ,ABS_HAT0X};
    unsigned short codes[]={BTN_SOUTH,BTN_EAST,BTN_START,BTN_SELECT,BTN_DPAD_UP};
    CHECK(!pad_layout(&d, axes,8,codes,0));
    CHECK(!pad_layout(&d, axes,3,codes,5));
    CHECK(pad_layout(&d,axes,8,codes,5));
    CHECK(d.axes[0]==4 && d.axes[4]==1 && d.axes[5]==3 && d.axes[7]==6);
    CHECK(d.buttons[3]==6 && d.buttons[4]==13);
    unsigned short analog[]={BTN_SOUTH,BTN_EAST,BTN_TL2,BTN_TR2};
    CHECK(pad_layout(&d,axes,8,analog,4) && d.buttons[2]<0 && d.buttons[3]<0);
    unsigned char minimal[]={ABS_X,ABS_Y};
    CHECK(pad_layout(&d,minimal,2,analog,4) && d.buttons[2]==8 && d.buttons[3]==15);
    CHECK(!pad_device_event(&d,{0,6100,JS_EVENT_AXIS,0}));
    CHECK(pad_device_event(&d,{0,9000,JS_EVENT_AXIS,0}));
    {
        Joystick stick(path,"Xbox");
        for (int axis:{0,1,3,4}) send(JS_EVENT_INIT|JS_EVENT_AXIS,axis,-32767);
        auto neutral=stick.read(0);
        CHECK(neutral.connected && !neutral.lx && !neutral.ly && !neutral.rx && !neutral.ry);
        // Closing Ctrl+B, restoring focus and changing screens must not
        // turn a hardware snapshot into a walk, ring motion or scrolling.
        Rig rig;
        shown={}; shown.screen=desktop_pad::Field;
        rig.pad=neutral;
        scrolls.clear();
        for (int step=0; step<6; ++step) {
            rig.f.covered=step==1;
            rig.f.focused=step!=3;
            if (step==5) shown.screen=desktop_pad::Menus;
            auto out=rig.step();
            CHECK(!out.stick.x && !out.stick.y && !out.ringAlpha);
        }
        CHECK(scrolls.empty());
        shown={};
        send(JS_EVENT_AXIS,0,-32000); CHECK(!stick.read(1).lx);
        send(JS_EVENT_AXIS,0,0); send(JS_EVENT_AXIS,0,32000); CHECK(stick.read(2).lx==32000);
        CHECK(!stick.read(3,false).connected && !stick.read(4).lx);
    }
    {
        const std::string other=std::string(folder)+"/js2";
        CHECK(mkfifo(other.c_str(),0600)==0);
        int extra=open(other.c_str(),O_RDWR|O_NONBLOCK);
        CHECK(extra>=0);
        setenv("REINCOMP_PAD_DIR",folder,1);
        Joystick many;
        CHECK(many.read(0).connected);
        send(JS_EVENT_AXIS,0,27000); CHECK(many.read(1).lx==27000);
        js_event e{0,1,JS_EVENT_BUTTON,0};
        CHECK(write(extra,&e,sizeof e)==sizeof e);
        auto s=many.read(2);
        CHECK(s.held[A] && !s.lx);
        send(JS_EVENT_BUTTON,1,1); s=many.read(3);
        CHECK(s.held[B] && !s.held[A] && s.lx==27000);
        close(extra); unlink(other.c_str());
        unsetenv("REINCOMP_PAD_DIR");
    }
    Joystick missing(std::string(folder)+"/js9");
    CHECK(!missing.read(0).connected);
    close(writer);
    unlink(path.c_str());
    rmdir(folder);
}

void refocus() {
    using namespace linux_pad;
    Rig r;
    requests.clear();
    // Held when the controller connects: not a press until let go.
    r.pad.held[Y]=true;
    r.step(); r.step();
    CHECK(requests.empty());
    r.pad.held[Y]=false; r.step();
    r.pad.held[Y]=true; r.step();
    CHECK(requests==std::vector<int>{desktop_pad::Y});
    // Held while focus goes and comes back: not a new press.
    requests.clear();
    r.f.focused=false; r.step();
    r.f.focused=true; r.step(); r.step();
    CHECK(requests.empty());
    r.pad.held[Y]=false; r.step();
    r.pad.held[X]=true; r.step();
    r.pad.held[X]=false; r.pad.held[L3]=true; r.step();
    CHECK((requests==std::vector<int>{desktop_pad::X,desktop_pad::L3}));
    r.pad.held[L3]=false;
    // A key held while focus returns is not a press either.
    requests.clear();
    r.f.focused=false; keys.insert('q'); r.step();
    r.f.focused=true; r.step();
    CHECK(requests.empty());
    keys.clear(); r.step();
    keys.insert('q'); r.step(); r.step();
    CHECK(requests==std::vector<int>{desktop_pad::LB|desktop_pad::Key});
    keys.clear();
}

void triggers() {
    Rig r;
    requests.clear();
    // Down when the controller is first read: not a press.
    r.pad.rt=1; r.step();
    CHECK(requests.empty());
    r.pad.rt=.1f; r.step();
    r.pad.rt=.6f; r.step(); r.step();
    CHECK(requests==std::vector<int>{desktop_pad::RT});
    // Between a quarter and a half nothing re-arms it.
    r.pad.rt=.4f; r.step(); r.pad.rt=.7f; r.step();
    CHECK(requests.size()==1);
    r.pad.rt=.2f; r.step(); r.pad.rt=.5f; r.step();
    CHECK((requests==std::vector<int>{desktop_pad::RT,desktop_pad::RT}));
    // Held while focus goes and comes back: armed again only below a quarter.
    r.f.focused=false; r.step(); r.f.focused=true; r.step();
    CHECK(requests.size()==2);
    // Let go while away: back at rest when focus returned, so the next pull counts.
    r.pad.rt=0; r.pad.lt=.9f; r.step(); r.pad.lt=0; r.step(); r.pad.lt=.9f; r.step();
    CHECK((requests==std::vector<int>{desktop_pad::RT,desktop_pad::RT,desktop_pad::LT,desktop_pad::LT}));
    r.pad.lt=0;
    // The 3 and 4 keys stand for them.
    requests.clear();
    r.step(); keys.insert('3'); r.step(); keys.clear(); keys.insert('4'); r.step(); keys.clear();
    CHECK((requests==std::vector<int>{desktop_pad::RT|desktop_pad::Key,desktop_pad::LT|desktop_pad::Key}));
}

void confirm() {
    using namespace linux_pad;
    Rig r;
    shown={};
    shown.confirm=1;
    requests.clear();
    r.step();
    // The ring has never moved: A is the game side's.
    r.pad.held[A]=true;
    auto out=r.step();
    CHECK(requests==std::vector<int>{desktop_pad::A} && !out.tap);
    r.pad.held[A]=false; r.step();
    // The ring was just moved: A taps where it is.
    requests.clear();
    r.pad.rx=32000; out=r.step(.1); r.pad.rx=0;
    CHECK(out.ringAlpha==255 && out.ringX>640);
    r.step(.2);
    r.pad.held[A]=true; out=r.step();
    CHECK(requests.empty() && out.tap && out.at.x>640);
    r.pad.held[A]=false; out=r.step();
    CHECK(!out.tap);
    // A second later the ring has faded and A confirms again.
    out=r.step(1.1);
    CHECK(out.ringAlpha==0);
    r.pad.held[A]=true; out=r.step();
    CHECK(requests==std::vector<int>{desktop_pad::A} && !out.tap);
    r.pad.held[A]=false; r.step();
    // Nothing to confirm: A taps where the ring was left.
    requests.clear();
    shown.confirm=0;
    r.pad.held[A]=true; out=r.step();
    CHECK(requests.empty() && out.tap);
    r.pad.held[A]=false; r.step();
    // Enter confirms as a key; not with Alt (Alt+Enter is the window's).
    keys.insert(play_controller::Return); r.step(); keys.clear(); r.step();
    keys.insert(play_controller::Return); keys.insert(play_controller::LeftAlt); r.step(); keys.clear();
    CHECK(requests==std::vector<int>{desktop_pad::A|desktop_pad::Key});
    // The mouse hides the ring at once.
    r.pad.rx=32000; out=r.step(); r.pad.rx=0;
    CHECK(out.ringAlpha==255);
    r.f.mouse={10,10}; out=r.step();
    CHECK(out.ringAlpha==0);
}

void backgroundGamepad() {
    using namespace linux_pad;
    char folder[]="/tmp/play-background-XXXXXX";
    CHECK(mkdtemp(folder));
    Rig r;
    shown={}; requests.clear(); scrolls.clear(); across.clear(); keys.clear();
    r.c.settingsPath=std::string(folder)+"/controller.conf";
    r.f.focused=false; r.pad.lx=32767; r.pad.rx=32767; r.pad.held[A]=true;
    auto out=r.step();
    CHECK(!r.c.settings().background && out.cancelTap && !out.tap && !out.stick.x && out.coreCovered);
    auto save=[&](const char *text){
        auto file=std::fopen(r.c.settingsPath.c_str(),"w");
        CHECK(file);
        if(file){std::fputs(text,file);std::fclose(file);}
        return r.step(1.1);
    };
    CHECK(save("background_gamepad=only\n").coreCovered);
    r.pad.held[A]=false;
    r.f.mouse={-800,300}; r.f.mouseUsed=true; r.f.wheel=1; r.f.pageEscape=true;
    r.f.key=[](int){ CHECK(false); return true; };
    out=save("background_gamepad=on\r\n");
    CHECK(r.c.settings().background && !out.coreCovered && out.stick.x>0 && out.ringX>640 && out.ringAlpha);
    int x=out.ringX;
    r.f.mouse={-700,500}; r.pad.held[A]=r.pad.held[B]=r.pad.held[Bunker]=true;
    out=r.step();
    CHECK(out.tap && out.back && !out.bunker && out.ringX>x && out.at.x>640);
    CHECK(scrolls.empty() && requests.empty());
    r.pad.held[LB]=true; r.step();
    CHECK(requests==std::vector<int>{desktop_pad::LB});
    shown.screen=desktop_pad::Menus; r.pad.ly=-32767; out=r.step();
    CHECK(!out.stick.x && !scrolls.empty() && scrolls.back()<0);
    r.f.covered=true; out=r.step();
    CHECK(out.coreCovered && out.cancelTap && !out.back && !out.tap && !out.ringAlpha);
    r.f.covered=false; r.pad.connected=false; CHECK(r.step().coreCovered);
    r.pad.connected=true; shown={}; CHECK(!r.step().coreCovered);
    out=save("gamepad=off\nbackground_gamepad=on\n");
    CHECK(!r.c.settings().enabled && out.coreCovered && out.cancelTap && !out.stick.x);
    out=save("background_gamepad=off\r\n");
    CHECK(out.coreCovered && out.cancelTap && !out.tap && !out.stick.x && !out.ringAlpha);
    CHECK(unlink(r.c.settingsPath.c_str())==0 && rmdir(folder)==0);
    requests.clear(); scrolls.clear(); across.clear();
}

void fadeOff() {
    using namespace linux_pad;
    char folder[]="/tmp/play-conf-XXXXXX";
    CHECK(mkdtemp(folder));
    Rig r;
    r.c.settingsPath=std::string(folder)+"/controller.conf";
    if (auto file=std::fopen(r.c.settingsPath.c_str(),"w")) { std::fputs("ring_fade=off\ncursor_speed=fast\n",file); std::fclose(file); }
    shown={}; shown.confirm=1;
    requests.clear();
    r.step();
    CHECK(settingsText.find("ring_fade=off")!=std::string::npos && !r.c.settings().fade && r.c.settings().cursor>1.5f);
    r.pad.rx=32000; r.step(); r.pad.rx=0;
    auto out=r.step(5);
    CHECK(out.ringAlpha==255);
    // A ring that never fades is always where A taps.
    r.pad.held[A]=true; out=r.step();
    CHECK(requests.empty() && out.tap);
    r.pad.held[A]=false;
    // A change to the file applies within a second.
    if (auto file=std::fopen(r.c.settingsPath.c_str(),"w")) { std::fputs("ring_fade=hidden\n",file); std::fclose(file); }
    out=r.step(1.5);
    CHECK(!out.ringAlpha && r.c.settings().hidden && r.c.settings().fade);
    r.pad.rx=32000; out=r.step(.1); r.pad.rx=0;
    CHECK(!out.ringAlpha);
    r.pad.held[A]=true; out=r.step();
    CHECK(out.tap && out.at.x>640 && !out.ringAlpha);
    r.pad.held[A]=false; r.step(1.1);
    r.pad.held[A]=true; out=r.step();
    CHECK(!out.tap && requests==std::vector<int>{desktop_pad::A});
    r.pad.held[A]=false;
    shown.screen=desktop_pad::Battle; shown.park=1; shown.park_x=.5f; shown.park_y=.2f;
    CHECK(!r.step().ringAlpha);
    if (auto file=std::fopen(r.c.settingsPath.c_str(),"w")) { std::fputs("ring_fade=on\n",file); std::fclose(file); }
    r.step(1.5);
    CHECK(r.c.settings().fade && !r.c.settings().hidden);
    unlink(r.c.settingsPath.c_str());
    rmdir(folder);
}

void covered() {
    using namespace linux_pad;
    Rig r;
    shown={}; shown.confirm=1; shown.screen=desktop_pad::Battle; shown.park=1; shown.park_x=.5f; shown.park_y=.2f;
    requests.clear(); scrolls.clear();
    r.step();
    r.f.covered=true;
    play_controller::Output out;
    for (int i=0; i<Count; ++i) {
        r.pad.held[i]=true; out=r.step();
        CHECK(!out.tap && out.cancelTap && !out.back && out.ringAlpha==0 && !out.stick.x && !out.stick.y && out.coreCovered);
        r.pad.held[i]=false; r.step();
    }
    r.pad.lx=30000; r.pad.up=true; r.pad.rt=1; r.pad.rx=30000; r.f.wheel=1;
    out=r.step();
    CHECK(!out.up && !out.stick.x && out.ringAlpha==0);
    for (int code:std::initializer_list<int>{'q','e','1','2','3','4','t','m','f','g',play_controller::Return,play_controller::Escape,play_controller::PageDown}) {
        keys.insert(code); r.step(); keys.clear(); r.step();
    }
    CHECK(requests.empty() && scrolls.empty());
    // Uncovered, what is still held is not a press.
    r.f.covered=false; r.pad.lx=0; r.pad.rx=0; r.pad.up=false; r.f.wheel=0;
    r.pad.held[RB]=true; out=r.step();
    CHECK(requests.empty() && !out.coreCovered);
    r.pad.held[RB]=false; r.step(); r.pad.held[RB]=true; r.step(); r.pad.held[RB]=false;
    CHECK(requests==std::vector<int>{desktop_pad::RB});
}

void realTime() {
    using namespace linux_pad;
    using namespace bunker::battle;
    keys.clear();
    shown={};
    shown.screen=desktop_pad::Battle;
    Rig r;
    Controls controls;
    r.c.combat=&controls;
    Display d;
    d.wave=1; d.player=17; d.slot=1;
    Input input;
    auto tick=[&] {
        controls.frame(&d,&input,uint64_t(r.f.now*1000));
        return r.step();
    };
    tick(); tick();
    requests.clear();
    keys={'j','k','e','t'};
    tick(); tick();
    CHECK(input.attack && input.held && input.dodge && input.cycle && input.change==1 && !input.pad);
    CHECK(requests.empty());
    tick();
    CHECK(input.held && !input.attack && !input.dodge && !input.cycle && !input.change);
    keys.clear();
    tick(); tick();
    r.pad.held[X]=r.pad.held[B]=r.pad.held[LB]=r.pad.held[R3]=true;
    auto out=tick(); tick();
    CHECK(input.attack && input.held && input.dodge && input.change==-1 && input.cycle && input.pad);
    CHECK(requests.empty() && !out.back);
    d.dashLeft=5;
    CHECK(tick().stick.y==0); // Native backstep owns a neutral dodge.
    r.pad.lx=32767;
    CHECK(tick().stick.x>.9f);
    r.pad.lx=0;
    r.f.covered=true;
    tick(); tick();
    CHECK(input.cancel && !input.held);
    r.f.covered=false;
    tick(); tick();
    CHECK(!input.attack && !input.dodge && !input.held);
    controls.frame(nullptr,nullptr,uint64_t(r.f.now*1000));
    out=r.step();
    CHECK(!out.back && requests.empty());
    r.pad.held[X]=r.pad.held[B]=r.pad.held[LB]=r.pad.held[R3]=false;
    r.step();
    r.pad.held[X]=true;
    r.step();
    CHECK(asked(desktop_pad::X));
    requests.clear();
}

void screens() {
    using namespace linux_pad;
    Rig r;
    requests.clear(); scrolls.clear();
    // The field: the D-pad moves, and its press is the core's too (it means nothing there).
    shown={};
    r.pad.up=true; auto out=r.step();
    CHECK(out.up && requests.empty());
    r.pad.up=false; r.step(); r.pad.up=true; out=r.step();
    CHECK(out.up && requests==std::vector<int>{desktop_pad::DpadUp});
    r.pad.up=false; r.step();
    r.pad.lx=32767; out=r.step(); r.pad.lx=0;
    CHECK(out.stick.x>.9f && scrolls.empty());
    // A battle: the D-pad does not move, and the ring rests on the selected character.
    requests.clear();
    shown.screen=desktop_pad::Battle; shown.park=1; shown.park_x=.25f; shown.park_y=.1f;
    r.pad.right=true; out=r.step();
    CHECK(!out.right && !out.up);
    CHECK(out.ringAlpha==255 && out.ringX==320 && out.ringY==648);
    CHECK(requests==std::vector<int>{desktop_pad::DpadRight});
    r.pad.right=false; r.step();
    // The menus: the left stick and the D-pad scroll, and do not move.
    requests.clear();
    shown={}; shown.screen=desktop_pad::Menus;
    r.pad.ly=-32767; out=r.step(.05); r.pad.ly=0;
    CHECK(scrolls.size()==1 && scrolls[0]<0 && !out.stick.y);
    r.pad.down=true; out=r.step(.05); r.pad.down=false;
    CHECK(scrolls.size()==2 && scrolls[1]>0 && !out.down);
    // Sideways with the D-pad or the stick: a list that runs across takes it.
    r.pad.right=true; out=r.step(.05); r.pad.right=false;
    CHECK(scrolls.size()==3 && across[2]>0 && scrolls[2]==0 && !out.right);
    scrolls.pop_back(); across.pop_back();
    // The wheel and Page Down anywhere.
    r.f.wheel=-1; r.step(); r.f.wheel=0;
    keys.insert(play_controller::PageDown); r.step(); keys.clear();
    CHECK(scrolls.size()==4 && scrolls[2]>0 && scrolls[3]>.8f);
    // B is Escape for the game; with an item's pop-up open it closes the pop-up instead.
    CHECK(requests==std::vector<int>{desktop_pad::DpadRight});  // the D-pad's own press, which means nothing here
    requests.clear();
    r.pad.held[B]=true; out=r.step();
    CHECK(out.back && requests.empty());
    r.pad.held[B]=false; r.step();
    shown.popover=1;
    r.pad.held[B]=true; out=r.step(); out=r.step();
    CHECK(!out.back && requests==std::vector<int>{desktop_pad::B|desktop_pad::HostBack});
    r.pad.held[B]=false; r.step();
    // Escape: the game hears of it only when the game side did not close a pop-up with it.
    keys.insert(play_controller::Escape); r.step();
    CHECK(requests.size()==2 && requests[1]==(desktop_pad::B|desktop_pad::HostBack));
    CHECK(r.c.escape(1,r.f.frame,r.f.now)==0 && r.c.escape(0,r.f.frame,r.f.now)==0);
    keys.clear(); r.step();
    CHECK(r.c.escape(2,r.f.frame,r.f.now)==0);
    r.step(.3);
    CHECK(r.c.escape(1,r.f.frame,r.f.now)==-1);
    shown.popover=0;
    keys.insert(play_controller::Escape); r.step();
    CHECK(requests.size()==3 && r.c.escape(1,r.f.frame,r.f.now)==1 && r.c.escape(0,r.f.frame,r.f.now)==1);
    r.step();
    CHECK(r.c.escape(1,r.f.frame,r.f.now)==0 && r.c.escape(0,r.f.frame,r.f.now)==1);
    keys.clear(); r.step();
    CHECK(r.c.escape(2,r.f.frame,r.f.now)==1 && r.c.escape(0,r.f.frame,r.f.now)==0);
    r.step(.3); r.step(.3);
    CHECK(r.c.escape(0,r.f.frame,r.f.now)==-1);
    // Escape pressed in one of the game's pages, which lies over the game and had the keyboard (the window's
    // `escape`): Unity never saw the key, and a tap shorter than a frame is still one Back.
    r.f.covered=true; r.f.pageEscape=true; r.step(); r.f.pageEscape=false;
    CHECK(requests.size()==4 && r.c.escape(1,r.f.frame,r.f.now)==1 && r.c.escape(0,r.f.frame,r.f.now)==1);
    r.step();
    CHECK(r.c.escape(2,r.f.frame,r.f.now)==1 && r.c.escape(0,r.f.frame,r.f.now)==0 && r.c.escape(1,r.f.frame,r.f.now)==0);
    r.step(.3); r.step(.3); r.f.covered=false; r.step();
    CHECK(r.c.escape(0,r.f.frame,r.f.now)==-1 && requests.size()==4);
    // Each key of the direct buttons.
    requests.clear(); shown={};
    const int expect[][2]={{'q',desktop_pad::LB},{'e',desktop_pad::RB},{'1',desktop_pad::X},{'2',desktop_pad::Y},{'3',desktop_pad::RT},
                           {'4',desktop_pad::LT},{'t',desktop_pad::R3},{'m',desktop_pad::Menu},{'f',desktop_pad::DpadUp},{'g',desktop_pad::DpadRight}};
    for (auto &e:expect) { keys.insert(e[0]); r.step(); keys.clear(); r.step(); }
    CHECK(requests.size()==10);
    for (auto &e:expect) CHECK(asked(e[1]|desktop_pad::Key));
    // And each button.
    requests.clear();
    for (int b:{LB,RB,R3,Menu,X,Y,L3}) { r.pad.held[b]=true; r.step(); r.pad.held[b]=false; r.step(); }
    CHECK((requests==std::vector<int>{desktop_pad::LB,desktop_pad::RB,desktop_pad::R3,desktop_pad::Menu,desktop_pad::X,desktop_pad::Y,desktop_pad::L3}));
    // Walking, as the core reports it.
    shown.walking=1; out=r.step();
    CHECK(out.walking);
}
}

void customBindings() {
    using namespace linux_pad;
    Rig r;
    shown={}; requests.clear(); keys.clear();
    cb_parse(&r.c.bindings,"bind.0.1=13\nbind.0.13=1\nbind.0.146=138\nbind.0.151=137\n");
    r.step();
    CHECK(r.c.keyCode('w')=='i');
    r.pad.held[A]=true;
    CHECK(!r.step().tap && asked(desktop_pad::X));
    shown.screen=desktop_pad::Battle;
    CHECK(!r.step().tap); // same physical press cannot fire on the next screen
    r.pad.held[A]=false; r.step();
    r.pad.held[A]=true; CHECK(r.step().tap);
    r.pad.held[A]=false; shown={}; r.step();
    keys.insert('j'); requests.clear(); r.step(); CHECK(asked(desktop_pad::X));
    keys.clear(); r.step(); keys.insert('r'); requests.clear(); r.step(); CHECK(requests.empty());
    keys.clear(); requests.clear();
}

// The native focus and movement (pad-native.h) through the core's game side, as on Windows.
int focusAnswer=0, focusDirection=-1, focusConfirm=0, moveTaken=1;
float movedX=0, movedY=0;
bool nativeMoving=true;
int nativeFocus(int direction,int confirm,int,const float *,float *out) {
    focusDirection=direction; focusConfirm=confirm;
    out[0]=.25f; out[1]=.75f;
    return focusAnswer;
}
int nativeMove(float x,float y,int) { movedX=x; movedY=y; return moveTaken; }
void native() {
    using namespace linux_pad;
    pad_native::Game game;
    game.focus=nativeFocus; game.move=nativeMove; game.moving=[]{ return nativeMoving; };
    Rig r;
    r.c.core.native=&game;
    shown={}; shown.screen=desktop_pad::Menus;
    scrolls.clear(); across.clear(); requests.clear();
    // Menus: the D-pad moves the focus and does not also scroll the list; the ring stands on the control.
    focusAnswer=1;
    r.pad.down=true; auto out=r.step();
    CHECK(focusDirection==2 && scrolls.empty() && out.ringAlpha>0);
    CHECK(out.ringX==320 && out.ringY==180);  // (.25, .75 from the bottom) in pixels from the top left
    r.pad.down=false; r.step();
    // A on the focused control is the game side's: no tap of the ring.
    focusAnswer=3; r.pad.held[A]=true; out=r.step();
    CHECK(focusConfirm==1 && !out.tap);
    r.pad.held[A]=false; focusAnswer=1; r.step();
    // B on a page: the header's back arrow (4); not also the game's Back, until let go.
    focusAnswer=4; r.pad.held[B]=true; out=r.step();
    CHECK(focusConfirm==2 && !out.back);
    focusAnswer=0; out=r.step(); CHECK(!out.back);
    r.pad.held[B]=false; r.step();
    // The field with native movement: the stick goes to the game's pan, no finger; after the hold on connect.
    shown={}; shown.screen=desktop_pad::Field; focusAnswer=0;
    r.pad.lx=32000; r.step(); r.step(); out=r.step();
    CHECK(movedX>.9f && out.stick.x==0 && out.stick.y==0);
    // The D-pad walks there too, and is no movement key.
    r.pad.lx=0; r.pad.up=true; out=r.step();
    CHECK(movedY==1 && !out.up);
    r.pad.up=false;
    // A real touch: the stick yields to the finger.
    r.pad.lx=32000; r.f.touching=true; out=r.step(); CHECK(movedX==0);
    r.f.touching=false;
    // The game side did not take the stick: it is the movement finger as before.
    moveTaken=0; r.step(); r.step(); out=r.step(); CHECK(out.stick.x>.9f);
    moveTaken=1; r.pad.lx=0;
    // No native game side: unchanged rules (the other tests).
    requests.clear(); scrolls.clear(); across.clear(); shown={};
}

// A game program's layout (host/pad_layout.h) as the Linux core hands it over.
reincomp::game::SharedPad laidOut;
void padNow(int screen,reincomp::game::PadNow *out) { *out=laidOut.now(screen); }
void layout() {
    using namespace linux_pad;
    using reincomp::game::PadLayout;
    using reincomp::game::PadMenus; using reincomp::game::PadWalking; using reincomp::game::PadRightStick;
    using reincomp::game::PadA; using reincomp::game::PadB; using reincomp::game::PadY;
    using reincomp::game::PadNone; using reincomp::game::PadView;
    PadLayout next;
    next.set(PadMenus,PadA,PadB); next.set(PadMenus,PadB,PadA);
    next.set(PadWalking,PadA,PadNone); next.set(PadWalking,PadY,PadView);
    next.sticks=PadRightStick;
    laidOut.publish(next,true);
    Rig r;
    r.c.core.padNow=padNow;
    shown={}; shown.screen=desktop_pad::Menus; r.step(); r.step();
    // Menus: B taps where A did, and A is Back.
    r.pad.held[B]=true; auto out=r.step(); CHECK(out.tap && !out.back);
    r.pad.held[B]=false; r.step();
    r.pad.held[A]=true; out=r.step(); CHECK(out.back && !out.tap);
    // Held into another layout, it does nothing until it is released.
    shown.screen=desktop_pad::Field; out=r.step(); CHECK(!out.back && !out.tap);
    r.pad.held[A]=false; r.step();
    // The walked field: A is the program's and so is the right stick.
    r.pad.held[A]=true; r.pad.rx=32000; out=r.step(); CHECK(!out.tap && !out.back && out.ringAlpha==0);
    r.pad.held[A]=false; r.pad.rx=0; r.step();
    // Y opens Bunker there, so the Bunker button is its own job's only.
    r.pad.held[Y]=true; requests.clear(); r.step(); CHECK(requests.empty() && r.c.underLayout(r.pad).held[Bunker]);
    r.pad.held[Y]=false; r.step();
    r.pad.held[Bunker]=true; r.step(); CHECK(r.c.underLayout(r.pad).held[Bunker]);  // mapped to itself
    r.pad.held[Bunker]=false; r.step();
    // A chord: LB does its job (here A, a tap) once, when released; both do RB's button's job instead.
    shown.screen=desktop_pad::Menus;
    PadLayout chorded;
    chorded.set(PadMenus,reincomp::game::PadLB,PadA);
    chorded.chord(PadMenus,reincomp::game::PadLB,reincomp::game::PadRB,PadB);
    laidOut.publish(chorded,true); r.step(); r.step();
    r.pad.held[LB]=true; out=r.step(); CHECK(!out.tap);
    r.pad.held[LB]=false; out=r.step(); CHECK(out.tap);
    out=r.step(); CHECK(!out.tap);
    r.pad.held[LB]=true; r.step(); r.pad.held[RB]=true; out=r.step(); CHECK(out.back && !out.tap);
    r.pad.held[LB]=false; r.pad.held[RB]=false; out=r.step(); CHECK(!out.tap && !out.back);
    // No layout: as ever.
    laidOut.publish(PadLayout{},true);
    r.step(); r.pad.held[A]=true; out=r.step(); CHECK(out.tap);
    CHECK(!r.c.underLayout(r.pad).held[Bunker]);
    r.pad.held[A]=false; shown={}; requests.clear();
}

// REINCOMP_VIRTUAL_PAD's file (linux_pad.h), as build/native_player/automate.py writes it.
void virtualPad() {
    const char *path="virtual-pad.test";
    linux_pad::State s;
    assert(!linux_pad::virtualPad(path,s) && !s.connected);
    auto write=[&](const char *text){ if (auto file=std::fopen(path,"w")) { std::fputs(text,file); std::fclose(file); } };
    write("0.5 1 4113 0 1\n");   // A, Start and D-pad up
    assert(linux_pad::virtualPad(path,s) && s.connected && s.held[linux_pad::A] && s.held[linux_pad::Menu] && s.up);
    assert(!s.held[linux_pad::B] && !s.down && s.lx==16384 && s.ly==-32767 && s.lt==0 && s.rt==1);
    write("0 0 0x2200 0 0\n");   // B and RB
    assert(linux_pad::virtualPad(path,s) && s.held[linux_pad::B] && s.held[linux_pad::RB] && !s.held[linux_pad::A] && !s.lx);
    write("off\n");
    assert(!linux_pad::virtualPad(path,s) && !s.connected);
    std::remove(path);
}

int main() {
    virtualPad();
    native();
    layout();
    customBindings();
    joystick();
    refocus();
    backgroundGamepad();
    triggers();
    confirm();
    fadeOff();
    covered();
    screens();
    realTime();
    wheel();
    if (failures) { std::fprintf(stderr,"%d checks failed\n",failures); return 1; }
    std::puts("play controller: all checks passed");
}
